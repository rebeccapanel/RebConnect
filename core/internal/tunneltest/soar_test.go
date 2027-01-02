package tunneltest

import (
	"context"
	"crypto/ed25519"
	"crypto/rand"
	"encoding/base64"
	"net"
	"testing"

	"github.com/getlantern/soar"
)

func TestSoar(t *testing.T) {
	public, private, err := ed25519.GenerateKey(rand.Reader)
	if err != nil {
		t.Fatal(err)
	}
	packetConn, err := net.ListenPacket("udp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	ctx, cancel := context.WithCancel(context.Background())
	t.Cleanup(cancel)
	dialer := &net.Dialer{}
	go func() {
		_ = soar.Serve(ctx, packetConn, soar.ServerConfig{Zone: "t.example.com", PrivateKey: private, Dial: dialer.DialContext})
	}()
	browse(t, map[string]any{
		"type":       "soar",
		"tag":        "proxy",
		"zone":       "t.example.com",
		"public_key": base64.StdEncoding.EncodeToString(public),
		"resolvers":  []string{packetConn.LocalAddr().String()},
	})
}
