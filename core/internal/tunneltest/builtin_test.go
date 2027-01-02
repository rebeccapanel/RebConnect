package tunneltest

import (
	"encoding/json"
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"strconv"
	"strings"
	"testing"
	"time"

	"RebCore/internal/boxmain"
)

func serverBinary(t *testing.T, name string) string {
	directory := os.Getenv("REBCONNECT_TUNNEL_SERVERS")
	if directory == "" {
		t.Skip("REBCONNECT_TUNNEL_SERVERS is not set")
	}
	path, err := filepath.Abs(filepath.Join(directory, name))
	if err != nil {
		t.Fatal(err)
	}
	if _, err = os.Stat(path); err != nil {
		t.Fatal(err)
	}
	return path
}

func start(t *testing.T, directory string, path string, arguments ...string) {
	command := exec.Command(path, arguments...)
	command.Dir = directory
	logFile, err := os.Create(filepath.Join(directory, "server.log"))
	if err != nil {
		t.Fatal(err)
	}
	command.Stdout, command.Stderr = logFile, logFile
	if err = command.Start(); err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() {
		_ = command.Process.Kill()
		_, _ = command.Process.Wait()
		_ = logFile.Close()
		if t.Failed() {
			output, _ := os.ReadFile(logFile.Name())
			t.Log(string(output))
		}
	})
	time.Sleep(500 * time.Millisecond)
}

func freeUDPPort(t *testing.T) int {
	connection, err := net.ListenPacket("udp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer connection.Close()
	return connection.LocalAddr().(*net.UDPAddr).Port
}

func socksUpstream(t *testing.T, username string, password string) int {
	port := freePort(t)
	config, err := json.Marshal(map[string]any{
		"log": map[string]any{"level": "error"},
		"inbounds": []any{map[string]any{
			"type": "socks", "listen": "127.0.0.1", "listen_port": port,
			"users": []any{map[string]any{"username": username, "password": password}},
		}},
		"outbounds": []any{map[string]any{"type": "direct", "tag": "direct"}},
		"route": map[string]any{"rules": []any{map[string]any{
			"domain": []string{"site.rebconnect.test"}, "action": "route-options", "override_address": "127.0.0.1",
		}}},
	})
	if err != nil {
		t.Fatal(err)
	}
	instance, cancel, err := boxmain.Create(config, nil)
	if err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() {
		cancel()
		_ = instance.Close()
	})
	return port
}

func dnsttOutbound(mode string, compat bool, publicKey string, port int) map[string]any {
	outbound := map[string]any{
		"type": "dnstt", "tag": "proxy", "mode": mode, "domain": "t.example.com", "public_key": publicKey,
		"resolvers": []any{map[string]any{"type": "udp", "server": "127.0.0.1", "server_port": port}},
		"socks":     map[string]any{"username": "user", "password": "secret"},
	}
	if compat {
		outbound["dnstt_compat"] = true
	}
	return outbound
}

func dnsttKeys(t *testing.T, server string, directory string) (string, string) {
	private := filepath.Join(directory, "server.key")
	public := filepath.Join(directory, "server.pub")
	output, err := exec.Command(server, "-gen-key", "-privkey-file", private, "-pubkey-file", public).CombinedOutput()
	if err != nil {
		t.Fatal(string(output), err)
	}
	content, err := os.ReadFile(public)
	if err != nil {
		t.Fatal(err)
	}
	return private, strings.TrimSpace(string(content))
}

func TestDnstt(t *testing.T) {
	server := serverBinary(t, "dnstt-server.exe")
	directory := t.TempDir()
	private, public := dnsttKeys(t, server, directory)
	upstream := socksUpstream(t, "user", "secret")
	port := freeUDPPort(t)
	start(t, directory, server, "-udp", "127.0.0.1:"+strconv.Itoa(port), "-privkey-file", private,
		"t.example.com", "127.0.0.1:"+strconv.Itoa(upstream))
	browse(t, dnsttOutbound("dnstt", false, public, port))
}

func TestVayDNS(t *testing.T) {
	server := serverBinary(t, "vaydns-server.exe")
	for _, compat := range []bool{false, true} {
		t.Run("compat="+strconv.FormatBool(compat), func(t *testing.T) {
			directory := t.TempDir()
			private, public := dnsttKeys(t, server, directory)
			upstream := socksUpstream(t, "user", "secret")
			port := freeUDPPort(t)
			arguments := []string{"-udp", "127.0.0.1:" + strconv.Itoa(port), "-privkey-file", private,
				"-domain", "t.example.com", "-upstream", "127.0.0.1:" + strconv.Itoa(upstream)}
			if compat {
				arguments = append(arguments, "-dnstt-compat")
			}
			start(t, directory, server, arguments...)
			browse(t, dnsttOutbound("vaydns", compat, public, port))
		})
	}
}

func TestMasterDNS(t *testing.T) {
	testMasterDNSWire(t, "masterdns-server.exe", "mdv-src")
}

func TestCottenDNS(t *testing.T) {
	testMasterDNSWire(t, "cottendns-server.exe", "cotten-src")
}

func testMasterDNSWire(t *testing.T, binary string, source string) {
	server := serverBinary(t, binary)
	sample, err := os.ReadFile(filepath.Join(os.Getenv("REBCONNECT_TUNNEL_SERVERS"), source, "server_config.toml.simple"))
	if err != nil {
		t.Fatal(err)
	}
	methods := []string{"xor", "chacha20", "aes-128-gcm", "aes-192-gcm", "aes-256-gcm"}
	lengths := []int{32, 32, 16, 24, 32}
	for index, method := range methods {
		t.Run(method, func(t *testing.T) {
			directory := t.TempDir()
			port := freeUDPPort(t)
			upstream := socksUpstream(t, "user", "secret")
			key := strings.Repeat("0123456789abcdef", 2)[:lengths[index]]
			config := string(sample)
			for name, value := range map[string]string{
				"DOMAIN": `["t.example.com"]`, "UDP_HOST": `"127.0.0.1"`, "UDP_PORT": strconv.Itoa(port),
				"DATA_ENCRYPTION_METHOD": strconv.Itoa(index + 1), "ENCRYPTION_KEY_FILE": `"encrypt_key.txt"`,
				"USE_EXTERNAL_SOCKS5": "true", "SOCKS5_AUTH": "true", "SOCKS5_USER": `"user"`, "SOCKS5_PASS": `"secret"`,
				"FORWARD_IP": `"127.0.0.1"`, "FORWARD_PORT": strconv.Itoa(upstream),
			} {
				config = regexp.MustCompile(`(?m)^`+name+`\s*=.*$`).ReplaceAllString(config, name+" = "+value)
			}
			path := filepath.Join(directory, "server_config.toml")
			if err := os.WriteFile(path, []byte(config), 0o600); err != nil {
				t.Fatal(err)
			}
			if err := os.WriteFile(filepath.Join(directory, "encrypt_key.txt"), []byte(key), 0o600); err != nil {
				t.Fatal(err)
			}
			start(t, directory, server, "-config", path)
			browseAt(t, "site.rebconnect.test", map[string]any{
				"type": "masterdns", "tag": "proxy", "domain": []string{"t.example.com"},
				"resolvers": []string{"127.0.0.1:" + strconv.Itoa(port)}, "mode": "socks5",
				"encryption_method": method, "encryption_key": key,
			})
		})
	}
}
