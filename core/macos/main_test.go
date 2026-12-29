package main

import (
	"context"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"net/url"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"testing"
	"time"
)

type eventWriter struct {
	once  sync.Once
	ready chan struct{}
}

func (w *eventWriter) Write(p []byte) (int, error) {
	if strings.Contains(string(p), "ready") {
		w.once.Do(func() { close(w.ready) })
	}
	return len(p), nil
}
func TestRejectInvalidArguments(t *testing.T) {
	for _, args := range [][]string{nil, {"bogus"}, {"run"}, {"check", "--config", "missing"}} {
		if execute(context.Background(), args, strings.NewReader(""), io.Discard) == nil {
			t.Fatal("accepted invalid arguments", args)
		}
	}
}
func TestProxyTrafficAndParentShutdown(t *testing.T) {
	target := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) { io.WriteString(w, "Qarch local integration test") }))
	defer target.Close()
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	address := listener.Addr().String()
	listener.Close()
	_, port, _ := net.SplitHostPort(address)
	config := "{\"log\":{\"disabled\":true},\"inbounds\":[{\"type\":\"mixed\",\"listen\":\"127.0.0.1\",\"listen_port\":" + port + "}],\"outbounds\":[{\"type\":\"direct\",\"tag\":\"direct\"}]}"
	path := filepath.Join(t.TempDir(), "config.json")
	if err := os.WriteFile(path, []byte(config), 0600); err != nil {
		t.Fatal(err)
	}
	if err := execute(context.Background(), []string{"check", "--config", path}, strings.NewReader(""), io.Discard); err != nil {
		t.Fatal(err)
	}
	input, parent := io.Pipe()
	defer parent.Close()
	ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
	defer cancel()
	output := &eventWriter{ready: make(chan struct{})}
	done := make(chan error, 1)
	go func() { done <- execute(ctx, []string{"run", "--config", path, "--parent-stdin"}, input, output) }()
	select {
	case <-output.ready:
	case err := <-done:
		t.Fatal("core exited", err)
	case <-ctx.Done():
		t.Fatal("readiness timed out")
	}
	proxy, _ := url.Parse("http://" + address)
	transport := &http.Transport{Proxy: http.ProxyURL(proxy)}
	defer transport.CloseIdleConnections()
	client := &http.Client{Transport: transport, Timeout: 5 * time.Second}
	response, err := client.Get(target.URL)
	if err != nil {
		t.Fatal(err)
	}
	body, err := io.ReadAll(response.Body)
	response.Body.Close()
	if err != nil || string(body) != "Qarch local integration test" {
		t.Fatal("proxy response mismatch", err)
	}
	parent.Close()
	select {
	case err := <-done:
		if err != nil {
			t.Fatal(err)
		}
	case <-time.After(5 * time.Second):
		t.Fatal("parent shutdown stalled")
	}
	connection, err := net.DialTimeout("tcp", address, time.Second)
	if err == nil {
		connection.Close()
		t.Fatal("listener remained open after shutdown")
	}
}
