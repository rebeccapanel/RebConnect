package soartunnel

import (
	"context"
	"crypto/ed25519"
	"encoding/base64"
	"net"
	"net/netip"
	"os"
	"strings"
	"sync"
	"time"

	"github.com/getlantern/soar"
	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/adapter/outbound"
	"github.com/sagernet/sing-box/common/dialer"
	"github.com/sagernet/sing-box/log"
	"github.com/sagernet/sing-box/option"
	E "github.com/sagernet/sing/common/exceptions"
	"github.com/sagernet/sing/common/json/badoption"
	"github.com/sagernet/sing/common/logger"
	M "github.com/sagernet/sing/common/metadata"
	N "github.com/sagernet/sing/common/network"
)

const Type = "soar"

type Options struct {
	option.DialerOptions
	Zone          string                     `json:"zone,omitempty"`
	PublicKey     string                     `json:"public_key,omitempty"`
	Resolvers     badoption.Listable[string] `json:"resolvers,omitempty"`
	TCP           string                     `json:"tcp,omitempty"`
	Discovery     bool                       `json:"discovery,omitempty"`
	Country       string                     `json:"country,omitempty"`
	SafeQName     int                        `json:"safe_qname,omitempty"`
	MaxQName      int                        `json:"max_qname,omitempty"`
	Hold          badoption.Duration         `json:"hold,omitempty"`
	MaxInflight   int                        `json:"max_inflight,omitempty"`
	MaxPathWindow int                        `json:"max_path_window,omitempty"`
	MaxAnswer     int                        `json:"max_answer,omitempty"`
	MaxStreams    int                        `json:"max_streams,omitempty"`
}

func RegisterOutbound(registry *outbound.Registry) {
	outbound.Register[Options](registry, Type, NewOutbound)
}

var _ adapter.InterfaceUpdateListener = (*Outbound)(nil)

type Outbound struct {
	outbound.Adapter
	logger logger.ContextLogger
	dialer N.Dialer
	config soar.Config

	access sync.Mutex
	client *soar.Client
	closed bool
}

func resolverAddress(text string) (string, error) {
	text = strings.TrimSpace(text)
	if address, err := netip.ParseAddr(strings.Trim(text, "[]")); err == nil {
		return netip.AddrPortFrom(address, 53).String(), nil
	}
	address, err := netip.ParseAddrPort(text)
	if err != nil {
		return "", E.New("resolver must be an IP address with an optional port: ", text)
	}
	return address.String(), nil
}

func newConfig(options Options) (soar.Config, error) {
	key, err := base64.StdEncoding.DecodeString(strings.TrimSpace(options.PublicKey))
	if err != nil {
		key, err = base64.RawURLEncoding.DecodeString(strings.TrimRight(strings.TrimSpace(options.PublicKey), "="))
	}
	if err != nil || len(key) != ed25519.PublicKeySize {
		return soar.Config{}, E.New("public_key must be a base64 Ed25519 public key")
	}
	if strings.TrimSpace(options.Zone) == "" {
		return soar.Config{}, E.New("missing zone")
	}
	switch options.TCP {
	case "", "auto", "on", "only", "off":
	default:
		return soar.Config{}, E.New("unknown tcp mode: ", options.TCP)
	}
	var resolvers []string
	for _, line := range options.Resolvers {
		address, err := resolverAddress(line)
		if err != nil {
			return soar.Config{}, err
		}
		resolvers = append(resolvers, address)
	}
	if len(resolvers) == 0 && !options.Discovery {
		return soar.Config{}, E.New("no resolvers and discovery is off")
	}
	return soar.Config{
		Zone:          strings.TrimSpace(options.Zone),
		ServerKey:     ed25519.PublicKey(key),
		Resolvers:     resolvers,
		Discovery:     soar.Discovery{Enabled: options.Discovery, Country: options.Country},
		SafeQName:     options.SafeQName,
		MaxQName:      options.MaxQName,
		Hold:          time.Duration(options.Hold),
		MaxInflight:   options.MaxInflight,
		MaxPathWindow: options.MaxPathWindow,
		MaxAnswer:     options.MaxAnswer,
		MaxStreams:    options.MaxStreams,
		TCP:           options.TCP,
	}, nil
}

func NewOutbound(ctx context.Context, _ adapter.Router, logger log.ContextLogger, tag string, options Options) (adapter.Outbound, error) {
	config, err := newConfig(options)
	if err != nil {
		return nil, err
	}
	outboundDialer, err := dialer.New(ctx, options.DialerOptions, false)
	if err != nil {
		return nil, err
	}
	first := M.Socksaddr{Addr: netip.IPv4Unspecified()}
	if len(config.Resolvers) > 0 {
		first = M.ParseSocksaddr(config.Resolvers[0])
	}
	config.ListenPacket = func(ctx context.Context, _ string, _ string) (net.PacketConn, error) {
		return outboundDialer.ListenPacket(ctx, first)
	}
	config.DialTCP = func(ctx context.Context, network string, address string) (net.Conn, error) {
		return outboundDialer.DialContext(ctx, network, M.ParseSocksaddr(address))
	}
	return &Outbound{
		Adapter: outbound.NewAdapterWithDialerOptions(Type, tag, []string{N.NetworkTCP}, options.DialerOptions),
		logger:  logger,
		dialer:  outboundDialer,
		config:  config,
	}, nil
}

func (h *Outbound) Start(stage adapter.StartStage, scope *adapter.Scope) error {
	if stage == adapter.StartStateInitialize {
		scope.Add(h.close)
	}
	return nil
}

func (h *Outbound) tunnel() (*soar.Client, error) {
	h.access.Lock()
	defer h.access.Unlock()
	if h.closed {
		return nil, net.ErrClosed
	}
	if h.client == nil {
		client, err := soar.NewClient(h.config)
		if err != nil {
			return nil, err
		}
		h.client = client
	}
	return h.client, nil
}

func (h *Outbound) reset(closed bool) error {
	h.access.Lock()
	client := h.client
	h.client = nil
	h.closed = h.closed || closed
	h.access.Unlock()
	if client == nil {
		return nil
	}
	return client.Close()
}

func (h *Outbound) close() error {
	return h.reset(true)
}

func (h *Outbound) InterfaceUpdated(context.Context) {
	_ = h.reset(false)
}

func (h *Outbound) DialContext(ctx context.Context, network string, destination M.Socksaddr) (net.Conn, error) {
	if N.NetworkName(network) != N.NetworkTCP {
		return nil, E.Extend(N.ErrUnknownNetwork, network)
	}
	ctx, metadata := adapter.ExtendContext(ctx)
	metadata.Outbound = h.Tag()
	metadata.Destination = destination
	h.logger.InfoContext(ctx, "outbound connection to ", destination)
	client, err := h.tunnel()
	if err != nil {
		return nil, err
	}
	return client.DialContext(ctx, N.NetworkTCP, destination.String())
}

func (h *Outbound) ListenPacket(context.Context, M.Socksaddr) (net.PacketConn, error) {
	return nil, os.ErrInvalid
}
