// QarchCore for macOS. Protocol implementations are provided by sing-box (GPL-3.0-or-later).
package main

import (
	"context"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"io"
	"os"
	"os/signal"
	"syscall"
	"time"

	box "github.com/sagernet/sing-box"
	"github.com/sagernet/sing-box/include"
	"github.com/sagernet/sing-box/option"
	SJSON "github.com/sagernet/sing/common/json"
)

var version = "1.1.1-macos.1"

func decode(ctx context.Context, data []byte) (option.Options, error) {
	return SJSON.UnmarshalExtendedContext[option.Options](ctx, data)
}

func execute(ctx context.Context, args []string, input io.Reader, output io.Writer) error {
	if len(args) == 1 && args[0] == "--version" {
		_, err := fmt.Fprintln(output, "QarchCore "+version+" (sing-box 1.14.12)")
		return err
	}
	if len(args) == 0 || (args[0] != "check" && args[0] != "run") {
		return errors.New("usage: QarchCore <check|run> --config <path> [--parent-stdin]")
	}
	flags := flag.NewFlagSet(args[0], flag.ContinueOnError)
	config := flags.String("config", "", "configuration JSON path")
	parent := flags.Bool("parent-stdin", false, "stop when the application closes stdin")
	if err := flags.Parse(args[1:]); err != nil {
		return err
	}
	if *config == "" || flags.NArg() != 0 {
		return errors.New("a configuration path is required")
	}
	data, err := os.ReadFile(*config)
	if err != nil {
		return fmt.Errorf("read configuration: %w", err)
	}
	ctx, cancel := context.WithCancel(include.Context(ctx))
	defer cancel()
	opts, err := decode(ctx, data)
	if err != nil {
		return fmt.Errorf("invalid configuration: %w", err)
	}
	instance, err := box.New(box.Options{Context: ctx, Options: opts})
	if err != nil {
		return fmt.Errorf("create core: %w", err)
	}
	defer func() {
		// Bound shutdown even if an upstream protocol stalls.
		timer := time.AfterFunc(8*time.Second, func() { os.Exit(2) })
		defer timer.Stop()
		instance.Close()
	}()
	if args[0] == "check" {
		return nil
	}
	if *parent {
		go func() { io.Copy(io.Discard, input); cancel() }()
	}
	if err := instance.Start(); err != nil {
		return fmt.Errorf("start core: %w", err)
	}
	if err := json.NewEncoder(output).Encode(map[string]string{"event": "ready", "version": version}); err != nil {
		return err
	}
	<-ctx.Done()
	return nil
}

func main() {
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	if err := execute(ctx, os.Args[1:], os.Stdin, os.Stdout); err != nil {
		// Do not echo configuration contents or credentials.
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
}
