// Package routelog writes one info line per routed connection: who opened it, where it goes and through
// which outbound. sing-box spreads that over several lines (inbound from, inbound to, process lookup,
// outbound dial) and the outbound line is missing for some protocols (SSH, groups), so the app's log view
// hides those and shows this line instead.
package routelog

import (
	"context"
	"net"
	"path/filepath"
	"strconv"
	"strings"

	"github.com/sagernet/sing-box/adapter"
	"github.com/sagernet/sing-box/log"
	tun "github.com/sagernet/sing-tun"
	N "github.com/sagernet/sing/common/network"
	"github.com/sagernet/sing/service"
)

// Prefix starts every message, after the logger's "route: " tag; the app matches on both.
const Prefix = "connection "

type tracker struct {
	logger log.ContextLogger
}

// Register hooks the box's router; call between box.New and Start. A box without a router or a log factory is left alone.
func Register(ctx context.Context) {
	router := service.FromContext[adapter.Router](ctx)
	factory := service.FromContext[log.Factory](ctx)
	if router == nil || factory == nil {
		return
	}
	router.AppendTracker(&tracker{logger: factory.NewLogger("route")})
}

func (t *tracker) RoutedConnection(ctx context.Context, conn net.Conn, metadata adapter.InboundContext, _ adapter.Rule, outbound adapter.Outbound) net.Conn {
	t.logger.InfoContext(ctx, Line(metadata, outboundTag(outbound)))
	return conn
}

func (t *tracker) RoutedPacketConnection(ctx context.Context, conn N.PacketConn, metadata adapter.InboundContext, _ adapter.Rule, outbound adapter.Outbound) N.PacketConn {
	t.logger.InfoContext(ctx, Line(metadata, outboundTag(outbound)))
	return conn
}

// Pre-matched Tun flows already get sing-box's own one-line "pre-match: forward" entry.
func (t *tracker) RoutedFlow(context.Context, adapter.InboundContext, adapter.Rule, adapter.Outbound) tun.FlowTracker {
	return nil
}

func outboundTag(outbound adapter.Outbound) string {
	if outbound == nil {
		return ""
	}
	return outbound.Tag()
}

// Line is the message, e.g. `connection Google Chrome 127.0.0.1:52144 → chatgpt.com:443 tcp via proxy on mixed-in`.
// The process is left out when unknown; the source and the destination are always there.
func Line(metadata adapter.InboundContext, outbound string) string {
	var b strings.Builder
	b.WriteString(Prefix)
	if name := ProcessName(metadata.ProcessInfo); name != "" {
		b.WriteString(name)
		b.WriteByte(' ')
	}
	if metadata.Source.IsValid() {
		b.WriteString(metadata.Source.String())
	} else {
		b.WriteByte('?')
	}
	b.WriteString(" → ")
	b.WriteString(destination(metadata))
	if metadata.Network != "" {
		b.WriteByte(' ')
		b.WriteString(metadata.Network)
	}
	if outbound != "" {
		b.WriteString(" via ")
		b.WriteString(outbound)
	}
	if metadata.Inbound != "" {
		b.WriteString(" on ")
		b.WriteString(metadata.Inbound)
	}
	return b.String()
}

// A sniffed or requested domain reads better than the address it resolved to.
func destination(metadata adapter.InboundContext) string {
	dest := metadata.Destination
	if metadata.Domain != "" && !dest.IsFqdn() {
		return net.JoinHostPort(metadata.Domain, strconv.Itoa(int(dest.Port)))
	}
	return dest.String()
}

// ProcessName is the app behind a connection: the .app bundle name on macOS, else the executable's name, else the
// Android package. Empty when the process lookup is off or failed.
func ProcessName(owner *adapter.ConnectionOwner) string {
	if owner == nil {
		return ""
	}
	if len(owner.ProcessPaths) > 0 && owner.ProcessPaths[0] != "" {
		path := owner.ProcessPaths[0]
		if i := strings.Index(path, ".app/"); i > 0 {
			return filepath.Base(path[:i])
		}
		return filepath.Base(path)
	}
	if len(owner.PackageNames) > 0 {
		return owner.PackageNames[0]
	}
	return ""
}
