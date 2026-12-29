//go:build android

package main

/*
#include "callback.h"
*/
import "C"

import (
	"errors"
	"fmt"
	"net"
	"net/netip"
	"runtime"
	"runtime/debug"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"syscall"
	"unsafe"

	"github.com/metacubex/mihomo/component/dialer"
	"github.com/metacubex/mihomo/component/process"
	"github.com/metacubex/mihomo/component/resolver"
	"github.com/metacubex/mihomo/config"
	"github.com/metacubex/mihomo/constant"
	"github.com/metacubex/mihomo/hub"
	"github.com/metacubex/mihomo/hub/executor"
	"github.com/metacubex/mihomo/hub/route"
	"github.com/metacubex/mihomo/tunnel/statistic"
)

const (
	protoTCP = 6
	protoUDP = 17
)

var (
	engineMu      sync.Mutex
	coreRunning   atomic.Bool
	hooksOnce     sync.Once
	callbackMu    sync.RWMutex
	protectFn     C.cclash_protect_fn
	pkgResolverFn C.cclash_pkg_resolver_fn
)

//export MihomoSetProtectCallback
func MihomoSetProtectCallback(cb C.cclash_protect_fn) {
	callbackMu.Lock()
	protectFn = cb
	callbackMu.Unlock()
}

//export MihomoSetPackageResolverCallback
func MihomoSetPackageResolverCallback(cb C.cclash_pkg_resolver_fn) {
	callbackMu.Lock()
	pkgResolverFn = cb
	callbackMu.Unlock()
}

// Only a successful handoff to Mihomo transfers ownership of the incoming fd.
func rejectConfig(tunFD int, err error) *C.char {
	if tunFD > 0 {
		_ = syscall.Close(tunFD)
	}
	return C.CString(err.Error())
}

func hubOptions(raw []byte, controllerAddr, secret string, tunFD int) ([]hub.Option, error) {
	if len(raw) == 0 {
		return nil, errors.New("empty configuration")
	}
	host, port, err := net.SplitHostPort(controllerAddr)
	if err != nil || (host != "127.0.0.1" && host != "::1" && !strings.EqualFold(host, "localhost")) {
		return nil, errors.New("controller must use a loopback address and port")
	}
	if p, err := strconv.ParseUint(port, 10, 16); err != nil || p == 0 {
		return nil, errors.New("invalid controller port")
	}
	opts := []hub.Option{
		hub.WithExternalController(controllerAddr),
		hub.WithSecret(secret),
		// A profile must not open a second controller outside the VPN bridge.
		func(cfg *config.Config) { cfg.Controller.ExternalControllerTLS = "" },
	}
	if tunFD > 0 {
		opts = append(opts, withAndroidTunFD(tunFD))
	}
	return opts, nil
}

//export MihomoStart
func MihomoStart(homeDir, configYaml, controllerAddr, secret *C.char, tunFD C.int) *C.char {
	engineMu.Lock()
	defer engineMu.Unlock()

	debug.SetMemoryLimit(64 << 20)
	debug.SetGCPercent(40)
	raw := []byte(C.GoString(configYaml))
	opts, err := hubOptions(raw, C.GoString(controllerAddr), C.GoString(secret), int(tunFD))
	if err != nil {
		return rejectConfig(int(tunFD), err)
	}
	// JNI has already registered the callbacks for this start. Keep them on restart.
	shutdownLocked()
	if home := C.GoString(homeDir); home != "" {
		constant.SetHomeDir(home)
	}
	installHooksOnce()
	route.SetEmbedMode(false)
	if err := hub.Parse(raw, opts...); err != nil {
		return rejectConfig(int(tunFD), err)
	}
	coreRunning.Store(true)
	return nil
}

//export MihomoReload
func MihomoReload(configYaml, controllerAddr, secret *C.char, tunFD C.int) *C.char {
	engineMu.Lock()
	defer engineMu.Unlock()

	if !coreRunning.Load() {
		return rejectConfig(int(tunFD), errors.New("Mihomo is not running"))
	}
	raw := []byte(C.GoString(configYaml))
	opts, err := hubOptions(raw, C.GoString(controllerAddr), C.GoString(secret), int(tunFD))
	if err != nil {
		return rejectConfig(int(tunFD), err)
	}
	cfg, err := executor.ParseWithBytes(raw)
	if err != nil {
		return rejectConfig(int(tunFD), err)
	}
	for _, opt := range opts {
		opt(cfg)
	}
	// Reapplying through the executor leaves the live HTTP controller intact.
	route.SetEmbedMode(false)
	executor.ApplyConfig(cfg, true)
	return nil
}

//export MihomoTestConfig
func MihomoTestConfig(homeDir, configYaml *C.char) *C.char {
	engineMu.Lock()
	defer engineMu.Unlock()

	if home := C.GoString(homeDir); home != "" {
		defer constant.SetHomeDir(constant.Path.HomeDir())
		constant.SetHomeDir(home)
	}
	yaml := C.GoString(configYaml)
	if yaml == "" {
		return C.CString("empty configuration")
	}
	if _, err := executor.ParseWithBytes([]byte(yaml)); err != nil {
		return C.CString(err.Error())
	}
	return nil
}

func shutdownLocked() {
	if coreRunning.Swap(false) {
		closeActiveConnections()
		route.ReCreateServer(&route.Config{})
		executor.Shutdown()
	}
}

//export MihomoStop
func MihomoStop() {
	engineMu.Lock()
	defer engineMu.Unlock()
	shutdownLocked()
	clearCallbacks()
}

//export MihomoNotifyNetworkChanged
func MihomoNotifyNetworkChanged() {
	engineMu.Lock()
	defer engineMu.Unlock()
	if coreRunning.Load() {
		resolver.ClearCache()
		resolver.ResetConnection()
		closeActiveConnections()
	}
}

//export MihomoIsRunning
func MihomoIsRunning() C.int {
	if coreRunning.Load() {
		return 1
	}
	return 0
}

//export MihomoVersion
func MihomoVersion() *C.char {
	return C.CString("Mihomo " + constant.Version)
}

//export MihomoFreeString
func MihomoFreeString(s *C.char) {
	C.free(unsafe.Pointer(s))
}

func withAndroidTunFD(tunFD int) hub.Option {
	return func(cfg *config.Config) {
		tun := &cfg.General.Tun
		tun.Enable = true
		tun.FileDescriptor = tunFD
		tun.AutoRoute = false
		tun.AutoDetectInterface = false
		tun.Stack = constant.TunGvisor
		tun.Inet4Address = []netip.Prefix{netip.MustParsePrefix("198.18.0.1/30")}
		if cfg.General.IPv6 {
			tun.Inet6Address = []netip.Prefix{netip.MustParsePrefix("fdfe:dcba:9876::1/126")}
		}
		if len(tun.DNSHijack) == 0 {
			tun.DNSHijack = []string{"any:53", "tcp://any:53"}
		}
	}
}

func installHooksOnce() {
	hooksOnce.Do(func() {
		dialer.DefaultSocketHook = androidSocketProtectHook
		process.DefaultPackageNameResolver = androidPackageNameResolver
	})
}

func clearCallbacks() {
	callbackMu.Lock()
	protectFn = nil
	pkgResolverFn = nil
	callbackMu.Unlock()
}

func androidSocketProtectHook(_ string, _ string, conn syscall.RawConn) error {
	callbackMu.RLock()
	fn := protectFn
	callbackMu.RUnlock()
	if fn == nil {
		return nil
	}

	var protectErr error
	ctrlErr := conn.Control(func(fd uintptr) {
		// Lock OS thread so thread-local JNIEnv stays bound for the call duration.
		runtime.LockOSThread()
		defer runtime.UnlockOSThread()

		if C.cclash_call_protect(fn, C.int(fd)) == 0 {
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
	callbackMu.RLock()
	fn := pkgResolverFn
	callbackMu.RUnlock()
	if fn == nil {
		return "", process.ErrPlatformNotSupport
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
		fn,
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
