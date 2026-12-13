package routelog

import (
	"testing"

	"github.com/sagernet/sing-box/adapter"
	M "github.com/sagernet/sing/common/metadata"
)

func TestLine(t *testing.T) {
	cases := []struct {
		name     string
		metadata adapter.InboundContext
		outbound string
		want     string
	}{
		{
			name: "macOS app, domain destination",
			metadata: adapter.InboundContext{
				Inbound: "mixed-in", Network: "tcp",
				Source:      M.ParseSocksaddr("127.0.0.1:62925"),
				Destination: M.ParseSocksaddr("chatgpt.com:443"),
				ProcessInfo: &adapter.ConnectionOwner{ProcessPaths: []string{"/Applications/Google Chrome.app/Contents/Frameworks/Helper.app/Contents/MacOS/Helper"}},
			},
			outbound: "proxy",
			want:     "connection Google Chrome 127.0.0.1:62925 → chatgpt.com:443 tcp via proxy on mixed-in",
		},
		{
			name: "sniffed domain over an IP, no process",
			metadata: adapter.InboundContext{
				Inbound: "tun-in", Network: "udp",
				Source:      M.ParseSocksaddr("172.19.0.1:5000"),
				Destination: M.ParseSocksaddr("142.250.1.1:443"),
				Domain:      "youtube.com",
			},
			outbound: "direct",
			want:     "connection 172.19.0.1:5000 → youtube.com:443 udp via direct on tun-in",
		},
		{
			name: "plain executable",
			metadata: adapter.InboundContext{
				Source:      M.ParseSocksaddr("[::1]:7000"),
				Destination: M.ParseSocksaddr("[2001:db8::1]:22"),
				ProcessInfo: &adapter.ConnectionOwner{ProcessPaths: []string{"/usr/bin/ssh"}},
			},
			want: "connection ssh [::1]:7000 → [2001:db8::1]:22",
		},
	}
	for _, c := range cases {
		if got := Line(c.metadata, c.outbound); got != c.want {
			t.Errorf("%s:\n got %q\nwant %q", c.name, got, c.want)
		}
	}
}
