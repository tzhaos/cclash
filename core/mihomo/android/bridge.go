//go:build android && with_gvisor

package main

/*
#include "callback.h"
*/
import "C"

import (
	"bytes"
	"encoding/json"
	"errors"
	"fmt"
	"net"
	"net/http"
	"net/netip"
	"reflect"
	"runtime"
	"runtime/debug"
	"slices"
	"strconv"
	"strings"
	"sync"
	"syscall"
	"time"
	"unsafe"

	"github.com/metacubex/mihomo/adapter"
	"github.com/metacubex/mihomo/component/dialer"
	"github.com/metacubex/mihomo/component/process"
	"github.com/metacubex/mihomo/component/resolver"
	"github.com/metacubex/mihomo/config"
	"github.com/metacubex/mihomo/constant"
	"github.com/metacubex/mihomo/dns"
	"github.com/metacubex/mihomo/hub"
	"github.com/metacubex/mihomo/hub/executor"
	"github.com/metacubex/mihomo/hub/route"
	"github.com/metacubex/mihomo/listener"
	LC "github.com/metacubex/mihomo/listener/config"
	"github.com/metacubex/mihomo/log"
	"github.com/metacubex/mihomo/ntp/ntp"
	R "github.com/metacubex/mihomo/rules"
	RC "github.com/metacubex/mihomo/rules/common"
	RW "github.com/metacubex/mihomo/rules/wrapper"
	"github.com/metacubex/mihomo/tunnel"
	"github.com/metacubex/mihomo/tunnel/statistic"
)

const (
	protoTCP = 6
	protoUDP = 17
)

type androidConfig struct {
	input  []byte
	core   *config.Config
	tun    LC.Tun
	update func()
}

// VpnService serializes every lifecycle call on its process-wide worker.
var (
	applied, prepared *androidConfig
	device            *vpnDevice
	hooksOnce         sync.Once
)

func parseConfig(input []byte, controllerAddr, secret string) (*androidConfig, error) {
	host, port, err := net.SplitHostPort(controllerAddr)
	if err != nil || (host != "127.0.0.1" && host != "::1" && !strings.EqualFold(host, "localhost")) {
		return nil, errors.New("controller must use a loopback address and port")
	}
	if p, err := strconv.ParseUint(port, 10, 16); err != nil || p == 0 {
		return nil, errors.New("invalid controller port")
	}
	if applied != nil {
		if applied.core.Controller.ExternalController != controllerAddr || applied.core.Controller.Secret != secret {
			return nil, errors.New("VPN session changed")
		}
		if bytes.Equal(input, applied.input) {
			return applied, nil
		}
	}
	raw, err := config.UnmarshalRawConfig(input)
	if err != nil {
		return nil, err
	}
	// Android owns routes and package selection. The listener receives only
	// the stack options that take effect when attached to a VpnService fd.
	next := &androidConfig{input: input, tun: LC.Tun{
		Enable:       true,
		Stack:        raw.Tun.Stack,
		MTU:          raw.Tun.MTU,
		Inet4Address: []netip.Prefix{netip.MustParsePrefix("198.18.0.1/30")},
	}}
	if raw.DNS.Enable {
		next.tun.DNSHijack = []string{"any:53", "tcp://any:53"}
	}
	if raw.IPv6 {
		next.tun.Inet6Address = []netip.Prefix{netip.MustParsePrefix("fdfe:dcba:9876::1/126")}
	}
	if applied != nil {
		// ParseRawConfig consumes and mutates provider data. Compare inputs
		// before constructing any providers or changing global core settings.
		previous, err := config.UnmarshalRawConfig(applied.input)
		if err != nil {
			return nil, err
		}
		if canUpdateLive(previous, raw) {
			next.core = applied.core
			next.update, err = prepareUpdate(next.core, raw, !slices.Equal(previous.Rule, raw.Rule))
			return next, err
		}
	}
	raw.ExternalController = controllerAddr
	raw.Secret = secret
	raw.ExternalControllerTLS = ""
	raw.ExternalControllerUnix = ""
	raw.ExternalControllerPipe = ""
	next.core, err = config.ParseRawConfig(raw)
	return next, err
}

// All other fields must be identical. A provider, proxy or DNS graph change
// belongs to the full executor and cannot safely reuse the existing graph.
func canUpdateLive(previous, next *config.RawConfig) bool {
	old := *previous
	old.Tun = next.Tun
	old.Mode = next.Mode
	old.LogLevel = next.LogLevel
	old.TCPConcurrent = next.TCPConcurrent
	old.UnifiedDelay = next.UnifiedDelay
	old.FindProcessMode = next.FindProcessMode
	old.Rule = next.Rule
	return reflect.DeepEqual(&old, next)
}

// Resolve the entire rule list against the live immutable graph before
// publishing it. Mihomo swaps this list under the tunnel configuration lock.
func prepareUpdate(core *config.Config, raw *config.RawConfig, rulesChanged bool) (func(), error) {
	var preparedRules []constant.Rule
	if rulesChanged {
		preparedRules = make([]constant.Rule, 0, len(raw.Rule))
		for i, line := range raw.Rule {
			kind, payload, target, params := RC.ParseRulePayload(line, true)
			_, proxy := core.Proxies[target]
			_, sub := core.SubRules[target]
			if target == "" || (!proxy && !(kind == "SUB-RULE" && sub)) {
				return nil, fmt.Errorf("rules[%d]: unknown policy %q", i, target)
			}
			rule, err := R.ParseRule(kind, payload, target, params, core.SubRules)
			if err != nil {
				return nil, fmt.Errorf("rules[%d]: %w", i, err)
			}
			for _, provider := range rule.ProviderNames() {
				if _, ok := core.RuleProviders[provider]; !ok {
					return nil, fmt.Errorf("rules[%d]: unknown rule provider %q", i, provider)
				}
			}
			preparedRules = append(preparedRules, RW.NewRuleWrapper(rule))
		}
	}
	return func() {
		if rulesChanged {
			tunnel.UpdateRules(preparedRules, core.SubRules, core.RuleProviders)
			core.Rules = preparedRules
		}
		if tunnel.Mode() != raw.Mode {
			tunnel.SetMode(raw.Mode)
		}
		if log.Level() != raw.LogLevel {
			log.SetLevel(raw.LogLevel)
		}
		tunnel.SetFindProcessMode(raw.FindProcessMode)
		dialer.SetTcpConcurrent(raw.TCPConcurrent)
		adapter.UnifiedDelay.Store(raw.UnifiedDelay)
	}, nil
}

//export MihomoPrepare
func MihomoPrepare(homeDir, configYaml, controllerAddr, secret *C.char) *C.char {
	hooksOnce.Do(func() {
		debug.SetMemoryLimit(64 << 20)
		debug.SetGCPercent(40)
		constant.SetHomeDir(C.GoString(homeDir))
		route.SetEmbedMode(true)
		dialer.DefaultSocketHook = androidSocketProtectHook
		process.DefaultPackageNameResolver = androidPackageNameResolver
	})
	cfg, err := parseConfig([]byte(C.GoString(configYaml)), C.GoString(controllerAddr), C.GoString(secret))
	if err != nil {
		return C.CString(err.Error())
	}
	prepared = cfg
	return nil
}

func checkListeners(cfg *config.Config) error {
	// ApplyConfig logs listener failures without returning them to its caller.
	ports := listener.GetPorts()
	if ports.MixedPort != cfg.General.MixedPort || ports.Port != cfg.General.Port || ports.SocksPort != cfg.General.SocksPort {
		return errors.New("Mihomo could not bind the configured proxy ports")
	}
	// If the UDP bind failed, ReCreateMixed leaves the closed TCP listener
	// in GetPorts. A reported port alone does not confirm that it accepts traffic.
	if ports.MixedPort != 0 {
		conn, err := net.DialTimeout("tcp", "127.0.0.1:"+strconv.Itoa(ports.MixedPort), 200*time.Millisecond)
		if err != nil {
			return fmt.Errorf("Mihomo mixed port is unavailable: %w", err)
		}
		_ = conn.Close()
	}
	return nil
}

// The controller starts asynchronously. A successful TCP connection alone
// cannot confirm that the expected API is serving this session.
func awaitController(cfg *config.Controller) error {
	req, err := http.NewRequest(http.MethodGet, "http://"+cfg.ExternalController+"/version", nil)
	if err != nil {
		return err
	}
	req.Header.Set("Authorization", "Bearer "+cfg.Secret)
	client := http.Client{
		Transport:     &http.Transport{DisableKeepAlives: true},
		Timeout:       250 * time.Millisecond,
		CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse },
	}
	deadline := time.Now().Add(2 * time.Second)
	for {
		resp, err := client.Do(req)
		if err == nil {
			defer resp.Body.Close()
			var reply struct{ Version string }
			if resp.StatusCode != http.StatusOK || json.NewDecoder(resp.Body).Decode(&reply) != nil || reply.Version != constant.Version {
				return errors.New("unexpected Mihomo controller response")
			}
			return nil
		}
		if time.Now().After(deadline) {
			return fmt.Errorf("Mihomo controller did not start: %w", err)
		}
		time.Sleep(25 * time.Millisecond)
	}
}

//export MihomoApplyPrepared
func MihomoApplyPrepared() *C.char {
	next := prepared
	prepared = nil
	if next == nil {
		return C.CString("missing prepared VPN configuration")
	}
	// The service owns the Android interface independently of the proxy
	// listeners. A core reload must never create or destroy the Android stack.
	cfg := next.core
	if applied == nil {
		cfg.General.Tun = LC.Tun{}
		hub.ApplyConfig(cfg)
	} else if next.update != nil {
		next.update()
		next.update = nil
	} else if cfg != applied.core {
		cfg.General.Tun = LC.Tun{}
		executor.ApplyConfig(cfg, true)
	}
	// This is what the executor now owns, including when a port failed to
	// bind. A subsequent restore must compare against this input.
	applied = next
	if err := awaitController(cfg.Controller); err != nil {
		return C.CString(err.Error())
	}
	if err := checkListeners(cfg); err != nil {
		return C.CString(err.Error())
	}
	return nil
}

//export MihomoUsesDNS
func MihomoUsesDNS() C.int {
	if applied.core.DNS.Enable {
		return 1
	}
	return 0
}

//export MihomoAttach
func MihomoAttach(tunFD C.int, newInterface C.int) *C.char {
	if device != nil && device.config.Equal(applied.tun) {
		if newInterface != 0 {
			if err := device.replace(int(tunFD)); err != nil {
				return C.CString(err.Error())
			}
		}
		return nil
	}
	// A stack change on the same Android descriptor cannot have two readers.
	// For a new descriptor, start its reader before retiring the old stack.
	if device != nil && newInterface == 0 {
		device.stop()
		device = nil
	}
	next, err := startDevice(int(tunFD), applied.tun)
	if err != nil {
		return C.CString(err.Error())
	}
	if device != nil {
		device.stop()
	}
	device = next
	return nil
}

//export MihomoStop
func MihomoStop() {
	prepared = nil
	if device != nil {
		device.stop()
		device = nil
	}
	if applied != nil {
		applied = nil
		route.ReCreateServer(&route.Config{})
		// The Android process can stay bound after stop. executor.Shutdown
		// alone leaves the proxy and DNS sockets accepting new traffic.
		listener.ReCreateMixed(0, tunnel.Tunnel)
		listener.ReCreateSocks(0, tunnel.Tunnel)
		listener.ReCreateHTTP(0, tunnel.Tunnel)
		listener.ReCreateRedir(0, tunnel.Tunnel)
		listener.ReCreateTProxy(0, tunnel.Tunnel)
		listener.ReCreateShadowSocks("", tunnel.Tunnel)
		listener.ReCreateVmess("", tunnel.Tunnel)
		listener.ReCreateTuic(LC.TuicServer{}, tunnel.Tunnel)
		listener.PatchInboundListeners(nil, tunnel.Tunnel, true)
		listener.PatchTunnel(nil, tunnel.Tunnel)
		dns.ReCreateServer("", nil, nil)
		ntp.ReCreateNTPService("", 0, "", nil, false)
		closeActiveConnections()
		executor.Shutdown()
	}
}

//export MihomoNotifyNetworkChanged
func MihomoNotifyNetworkChanged() {
	if applied != nil {
		resolver.ClearCache()
		resolver.ResetConnection()
	}
}

//export MihomoVersion
func MihomoVersion() *C.char {
	return C.CString("Mihomo " + constant.Version)
}

//export MihomoFreeString
func MihomoFreeString(s *C.char) {
	C.free(unsafe.Pointer(s))
}

func androidSocketProtectHook(_ string, _ string, conn syscall.RawConn) error {
	var protectErr error
	ctrlErr := conn.Control(func(fd uintptr) {
		// Lock OS thread so thread-local JNIEnv stays bound for the call duration.
		runtime.LockOSThread()
		defer runtime.UnlockOSThread()

		if C.cclash_call_protect(C.int(fd)) == 0 {
			protectErr = fmt.Errorf("android-bridge: protect(%d) returned false", fd)
		}
	})
	if ctrlErr != nil {
		return ctrlErr
	}
	return protectErr
}

func androidPackageNameResolver(metadata *constant.Metadata) (string, error) {
	if metadata == nil || !metadata.SrcIP.IsValid() || !metadata.DstIP.IsValid() {
		return "", process.ErrNotFound
	}
	proto := protoTCP
	if metadata.NetWork == constant.UDP {
		proto = protoUDP
	}

	cSrc := C.CString(metadata.SrcIP.String())
	cDst := C.CString(metadata.DstIP.String())
	defer C.free(unsafe.Pointer(cSrc))
	defer C.free(unsafe.Pointer(cDst))

	runtime.LockOSThread()
	defer runtime.UnlockOSThread()
	cPkg := C.cclash_call_pkg_resolver(
		C.int(proto),
		cSrc,
		C.int(metadata.SrcPort),
		cDst,
		C.int(metadata.DstPort),
		C.int(metadata.Uid),
	)

	if cPkg == nil {
		return "", process.ErrNotFound
	}
	defer C.free(unsafe.Pointer(cPkg))

	pkg := C.GoString(cPkg)
	if pkg == "" {
		return "", process.ErrNotFound
	}
	return pkg, nil
}

func closeActiveConnections() {
	if statistic.DefaultManager == nil {
		return
	}
	statistic.DefaultManager.Range(func(c statistic.Tracker) bool {
		_ = c.Close()
		return true
	})
}

func main() {}
