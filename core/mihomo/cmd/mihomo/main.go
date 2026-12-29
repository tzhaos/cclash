package main

import (
	"flag"
	"fmt"
	"net"
	"os"
	"os/signal"
	"runtime"
	"runtime/debug"
	"strings"
	"syscall"

	"github.com/metacubex/mihomo/config"
	"github.com/metacubex/mihomo/constant"
	"github.com/metacubex/mihomo/hub"
	"github.com/metacubex/mihomo/hub/executor"
	"github.com/metacubex/mihomo/hub/route"
)

func fatal(err error) {
	fmt.Fprintf(os.Stderr, "level=fatal msg=%q\n", err.Error())
	os.Exit(1)
}

// Check the parsed endpoints before hub opens either HTTP listener.
func requireLoopback(cfg *config.Config) {
	for _, addr := range []string{cfg.Controller.ExternalController, cfg.Controller.ExternalControllerTLS} {
		if addr == "" {
			continue
		}
		host, _, err := net.SplitHostPort(addr)
		if err != nil || (host != "127.0.0.1" && host != "::1" && !strings.EqualFold(host, "localhost")) {
			fatal(fmt.Errorf("controller must use a loopback address: %q", addr))
		}
	}
}

func main() {
	version := flag.Bool("v", false, "print version")
	homeDir := flag.String("d", "", "home directory")
	configPath := flag.String("f", "", "configuration file")
	test := flag.Bool("t", false, "validate configuration and exit")
	flag.Parse()

	if *version {
		fmt.Printf("Mihomo Meta %s %s/%s %s\n", constant.Version, runtime.GOOS, runtime.GOARCH, runtime.Version())
		return
	}
	if *homeDir != "" {
		constant.SetHomeDir(*homeDir)
	}
	constant.SetConfig(*configPath)
	if !*test {
		debug.SetMemoryLimit(256 << 20)
		debug.SetGCPercent(100)
		route.SetEmbedMode(false)
	}

	raw, err := os.ReadFile(*configPath)
	if err != nil {
		fatal(err)
	}
	if *test {
		cfg, err := executor.ParseWithBytes(raw)
		if err != nil {
			fatal(err)
		}
		requireLoopback(cfg)
		fmt.Printf("configuration file %s test is successful\n", *configPath)
		return
	}

	stop := make(chan os.Signal, 1)
	signal.Notify(stop, os.Interrupt, syscall.SIGTERM)
	defer signal.Stop(stop)
	if err := hub.Parse(raw, requireLoopback); err != nil {
		fatal(err)
	}
	<-stop
	executor.Shutdown()
}
