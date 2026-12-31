//go:build android && with_gvisor

package main

import (
	"context"
	"net/netip"
	"os"
	"strings"
	"sync"
	"syscall"

	"github.com/metacubex/gvisor/pkg/tcpip"
	"github.com/metacubex/gvisor/pkg/tcpip/stack"
	"github.com/metacubex/mihomo/adapter/inbound"
	"github.com/metacubex/mihomo/constant"
	LC "github.com/metacubex/mihomo/listener/config"
	"github.com/metacubex/mihomo/listener/sing"
	"github.com/metacubex/mihomo/listener/sing_tun"
	"github.com/metacubex/mihomo/log"
	"github.com/metacubex/mihomo/tunnel"
	tun "github.com/metacubex/sing-tun"
)

// Android changes the VPN file descriptor even for an application list edit.
// Keep the TCP stack and UDP mappings alive across equivalent link changes.
// Only VpnService's worker starts, replaces or closes a device.
type vpnDevice struct {
	config LC.Tun
	stack  tun.Stack
	cancel context.CancelFunc
	link   *vpnLink
	mu     sync.RWMutex
	port   tun.GVisorTun
}

func openPort(fd int, config LC.Tun) (tun.GVisorTun, tun.Options, error) {
	options := tun.Options{
		MTU:          config.MTU,
		Inet4Address: config.Inet4Address,
		Inet6Address: config.Inet6Address,
		DNSMode:      tun.DNSModeDisabled,
	}
	// Kotlin owns the original. NativeTun owns only its duplicate.
	dup, err := syscall.Dup(fd)
	if err != nil {
		return nil, options, err
	}
	syscall.CloseOnExec(dup)
	options.FileDescriptor = dup
	native, err := tun.New(options)
	if err != nil {
		_ = syscall.Close(dup)
		return nil, options, err
	}
	// The Android build uses sing-tun's Linux NativeTun with gVisor enabled.
	return native.(tun.GVisorTun), options, nil
}

func startDevice(fd int, config LC.Tun) (*vpnDevice, error) {
	handler, err := sing.NewListenerHandler(sing.ListenerConfig{
		Tunnel:    tunnel.Tunnel,
		Type:      constant.TUN,
		Additions: []inbound.Addition{inbound.WithInName("DEFAULT-TUN"), inbound.WithSpecialRules("")},
	})
	if err != nil {
		return nil, err
	}
	input := &sing_tun.ListenerHandler{
		ListenerHandler: handler,
		Inet4Address:    config.Inet4Address,
		Inet6Address:    config.Inet6Address,
	}
	if len(config.DNSHijack) != 0 {
		input.DnsAddrPorts = []netip.AddrPort{netip.MustParseAddrPort("0.0.0.0:53")}
	}
	port, options, err := openPort(fd, config)
	if err != nil {
		return nil, err
	}
	ctx, cancel := context.WithCancel(context.Background())
	device := &vpnDevice{config: config, port: port, cancel: cancel}
	device.stack, err = tun.NewStack(strings.ToLower(config.Stack.String()), tun.StackOptions{
		Context:         ctx,
		Tun:             device,
		TunOptions:      options,
		UDPTimeout:      sing.UDPTimeout,
		ICMPTimeout:     sing.ICMPTimeout,
		Handler:         input,
		Logger:          log.SingLogger,
		InterfaceFinder: sing_tun.DefaultInterfaceFinder,
	})
	if err != nil {
		cancel()
		_ = port.Close()
		return nil, err
	}
	if err := device.stack.Start(); err != nil {
		// Mixed starts the System listeners before it builds the UDP stack.
		// Its Close returns early if that second stage was never reached.
		if mixed, ok := device.stack.(*tun.Mixed); ok {
			_ = mixed.System.Close()
		}
		device.stop()
		return nil, err
	}
	return device, nil
}

func (d *vpnDevice) stop() {
	// Stop the TCP NAT expiry loops and wake the mixed UDP queue reader.
	d.cancel()
	_ = d.stack.Close()
	_ = d.Close()
}

func (d *vpnDevice) Close() error {
	d.mu.Lock()
	old := d.port
	d.port = nil
	d.mu.Unlock()
	return old.Close()
}

func (d *vpnDevice) current() tun.GVisorTun {
	d.mu.RLock()
	defer d.mu.RUnlock()
	return d.port
}

// System and mixed stacks read through io.Reader. Closing the retired
// nonblocking os.File wakes its pending read. Do not hold mu across it.
func (d *vpnDevice) Read(p []byte) (int, error) {
	for {
		port := d.current()
		if port == nil {
			return 0, os.ErrClosed
		}
		n, err := port.Read(p)
		if err == nil || n != 0 || port == d.current() {
			return n, err
		}
	}
}

func (d *vpnDevice) Write(p []byte) (int, error) {
	port := d.current()
	if port == nil {
		return 0, os.ErrClosed
	}
	return port.Write(p)
}

// WritePacket and WritePackets use nonblocking raw descriptor writes.
// Finish any such write before the OS can recycle the old descriptor.
func (d *vpnDevice) WritePacket(pkt *stack.PacketBuffer) (int, error) {
	d.mu.RLock()
	defer d.mu.RUnlock()
	if d.port == nil {
		return 0, os.ErrClosed
	}
	return d.port.WritePacket(pkt)
}

// gVisor attaches a dispatcher once per NIC. All replacement links have
// identical MTU, address families and capabilities. Only their I/O changes.
type vpnLink struct {
	stack.LinkEndpoint
	device     *vpnDevice
	active     stack.LinkEndpoint
	dispatcher stack.NetworkDispatcher
}

func (d *vpnDevice) NewEndpoint() (stack.LinkEndpoint, stack.NICOptions, error) {
	ep, opts, err := d.port.NewEndpoint()
	if err != nil {
		return nil, opts, err
	}
	d.link = &vpnLink{LinkEndpoint: ep, active: ep, device: d}
	return d.link, opts, nil
}

func (l *vpnLink) Attach(dispatcher stack.NetworkDispatcher) {
	l.dispatcher = dispatcher
	l.active.Attach(dispatcher)
}

func (l *vpnLink) IsAttached() bool {
	l.device.mu.RLock()
	defer l.device.mu.RUnlock()
	return l.active.IsAttached()
}

func (l *vpnLink) Wait() {
	l.device.mu.RLock()
	ep := l.active
	l.device.mu.RUnlock()
	ep.Wait()
}

func (l *vpnLink) WritePackets(pkts stack.PacketBufferList) (int, tcpip.Error) {
	l.device.mu.RLock()
	defer l.device.mu.RUnlock()
	if l.device.port == nil {
		return 0, &tcpip.ErrClosedForSend{}
	}
	return l.active.WritePackets(pkts)
}

func (d *vpnDevice) replace(fd int) error {
	next, _, err := openPort(fd, d.config)
	if err != nil {
		return err
	}
	var endpoint stack.LinkEndpoint
	if d.link != nil {
		endpoint, _, err = next.NewEndpoint()
		if err != nil {
			_ = next.Close()
			return err
		}
	}
	d.mu.Lock()
	old := d.port
	d.port = next
	var retired stack.LinkEndpoint
	if d.link != nil {
		retired, d.link.active = d.link.active, endpoint
	}
	d.mu.Unlock()
	if endpoint != nil {
		endpoint.Attach(d.link.dispatcher)
		// Detach stops and joins the old FD reader. Dispatch may itself
		// write a response, so the device lock must already be released.
		retired.Attach(nil)
	}
	_ = old.Close()
	return nil
}
