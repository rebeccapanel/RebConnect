package tunneltest

import (
	"bytes"
	"encoding/json"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"net/url"
	"strconv"
	"testing"
	"time"

	"RebCore/internal/boxmain"
)

func freePort(t *testing.T) int {
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer listener.Close()
	return listener.Addr().(*net.TCPAddr).Port
}

func browse(t *testing.T, outbound map[string]any) {
	t.Helper()
	browseAt(t, "127.0.0.1", outbound)
}

func browseAt(t *testing.T, host string, outbound map[string]any) {
	t.Helper()
	payload := bytes.Repeat([]byte("rebconnect"), 20000)
	site := httptest.NewServer(http.HandlerFunc(func(writer http.ResponseWriter, _ *http.Request) {
		_, _ = writer.Write(payload)
	}))
	t.Cleanup(site.Close)

	port := freePort(t)
	config, err := json.Marshal(map[string]any{
		"log":       map[string]any{"level": "error"},
		"inbounds":  []any{map[string]any{"type": "mixed", "listen": "127.0.0.1", "listen_port": port}},
		"outbounds": []any{outbound},
		"route":     map[string]any{"final": "proxy"},
	})
	if err != nil {
		t.Fatal(err)
	}
	instance, cancel, err := boxmain.Create(config, nil)
	if err != nil {
		t.Fatal(err)
	}
	defer func() {
		cancel()
		_ = instance.Close()
	}()

	proxy, _ := url.Parse("http://127.0.0.1:" + strconv.Itoa(port))
	client := &http.Client{Transport: &http.Transport{Proxy: http.ProxyURL(proxy)}, Timeout: time.Minute}
	started := time.Now()
	response, err := client.Get("http://" + net.JoinHostPort(host, strconv.Itoa(site.Listener.Addr().(*net.TCPAddr).Port)))
	if err != nil {
		t.Fatal(err)
	}
	defer response.Body.Close()
	body, err := io.ReadAll(response.Body)
	if err != nil {
		t.Fatal(err)
	}
	if !bytes.Equal(body, payload) {
		t.Fatalf("got %d bytes through the tunnel, want %d (status %s)", len(body), len(payload), response.Status)
	}
	t.Logf("%d bytes through the tunnel in %s", len(body), time.Since(started).Round(time.Millisecond))
}
