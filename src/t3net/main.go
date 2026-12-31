// t3net puts T3 Code Native on the person's Tailscale network, without a Tailscale install,
// admin rights or a network driver. The C++ backend runs it and talks to it over pipes.
//
//	stdin   the first line is a secret token; end of input means stop
//	stdout  one JSON object per line, sent whenever the state changes
//
// Reaching another PC: connect to 127.0.0.1:<proxy>, send "<token> <host:port>\n" and read
// "OK\n" (or "ERR <why>\n"). From then on the connection is that PC's.
//
// Being reached: connections to this PC's tailnet port are passed to -peer on loopback, after
// the line "<token> <their address> <their login>\n". They never go to the app's own port.
package main

import (
	"bufio"
	"context"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"io"
	"net"
	"os"
	"runtime"
	"runtime/debug"
	"sort"
	"strings"
	"time"

	"tailscale.com/envknob"
	"tailscale.com/ipn/ipnstate"
	"tailscale.com/tsnet"
)

// Port is where T3 Code Native listens on the tailnet.
const Port = "3091"

type peer struct {
	Name   string `json:"name"`
	DNS    string `json:"dns"`
	IP     string `json:"ip"`
	User   string `json:"user"`
	Online bool   `json:"online"`
}

type state struct {
	State   string `json:"state"` // starting, needs-login, running, stopped or error
	AuthURL string `json:"authUrl,omitempty"`
	Name    string `json:"name,omitempty"`
	IP      string `json:"ip,omitempty"`
	User    string `json:"user,omitempty"`
	Proxy   int    `json:"proxy,omitempty"`
	Error   string `json:"error,omitempty"`
	Peers   []peer `json:"peers"`
}

func login(s *ipnstate.Status, p *ipnstate.PeerStatus) string {
	return s.User[p.UserID].LoginName
}

// describe turns Tailscale's status into what the app shows.
func describe(s *ipnstate.Status, proxy int) state {
	out := state{State: "starting", Proxy: proxy, Peers: []peer{}}
	switch s.BackendState {
	case "NeedsLogin", "NeedsMachineAuth":
		out.State, out.AuthURL = "needs-login", s.AuthURL
		return out
	case "Running":
		out.State = "running"
	case "Stopped":
		out.State = "stopped"
	}
	if s.Self != nil {
		out.Name = strings.TrimSuffix(s.Self.DNSName, ".")
		out.User = login(s, s.Self)
		if len(s.Self.TailscaleIPs) > 0 {
			out.IP = s.Self.TailscaleIPs[0].String()
		}
	}
	for _, p := range s.Peer {
		if len(p.TailscaleIPs) == 0 || p.Expired { // Expired: signed out or left.
			continue
		}
		out.Peers = append(out.Peers, peer{
			Name:   p.HostName,
			DNS:    strings.TrimSuffix(p.DNSName, "."),
			IP:     p.TailscaleIPs[0].String(),
			User:   login(s, p),
			Online: p.Online,
		})
	}
	sort.Slice(out.Peers, func(a, b int) bool { return out.Peers[a].DNS < out.Peers[b].DNS })
	return out
}

// pipe copies both ways until either side is done. `from` may hold bytes already read from a.
func pipe(a net.Conn, from io.Reader, b net.Conn) {
	done := make(chan struct{}, 2)
	go func() { io.Copy(b, from); done <- struct{}{} }()
	go func() { io.Copy(a, b); done <- struct{}{} }()
	<-done
	a.Close()
	b.Close()
}

type dialer func(ctx context.Context, network, address string) (net.Conn, error)

// serveProxy lets the backend reach other PCs. Only a caller that knows the token gets
// through, since any program on this PC can connect to a loopback port.
func serveProxy(listener net.Listener, token string, dial dialer) {
	for {
		conn, err := listener.Accept()
		if err != nil {
			return
		}
		go func() {
			conn.SetReadDeadline(time.Now().Add(5 * time.Second))
			reader := bufio.NewReaderSize(conn, 512)
			line, err := reader.ReadSlice('\n')
			words := strings.Fields(string(line))
			if err != nil || len(words) != 2 || words[0] != token {
				conn.Close()
				return
			}
			conn.SetReadDeadline(time.Time{})
			ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
			defer cancel()
			remote, err := dial(ctx, "tcp", words[1])
			if err != nil {
				fmt.Fprintf(conn, "ERR %s\n", strings.ReplaceAll(err.Error(), "\n", " "))
				conn.Close()
				return
			}
			io.WriteString(conn, "OK\n")
			pipe(conn, reader, remote)
		}()
	}
}

type whoIs func(ctx context.Context, address string) (string, error)

// serveInbound passes other PCs' connections to the backend's listener for them.
func serveInbound(listener net.Listener, token, target string, who whoIs) {
	for {
		conn, err := listener.Accept()
		if err != nil {
			return
		}
		go func() {
			ctx, cancel := context.WithTimeout(context.Background(), 5*time.Second)
			defer cancel()
			user, err := who(ctx, conn.RemoteAddr().String())
			if err != nil {
				conn.Close()
				return
			}
			local, err := net.DialTimeout("tcp", target, 5*time.Second)
			if err != nil {
				conn.Close()
				return
			}
			address, _, _ := net.SplitHostPort(conn.RemoteAddr().String())
			fmt.Fprintf(local, "%s %s %s\n", token, address, strings.Join(strings.Fields(user), "_"))
			pipe(conn, conn, local)
		}()
	}
}

// run keeps this PC on the tailnet until ctx ends, reporting each change.
func run(ctx context.Context, server *tsnet.Server, token, target string, leave <-chan struct{}, report func(state)) error {
	if err := server.Start(); err != nil {
		return err
	}
	defer server.Close()
	client, err := server.LocalClient()
	if err != nil {
		return err
	}

	proxy, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		return err
	}
	defer proxy.Close()
	go serveProxy(proxy, token, server.Dial)

	if target != "" {
		// Listen waits until signed in, so it runs beside the reporting below.
		go func() {
			inbound, err := server.Listen("tcp", ":"+Port)
			if err != nil {
				return
			}
			serveInbound(inbound, token, target, func(ctx context.Context, address string) (string, error) {
				who, err := client.WhoIs(ctx, address)
				if err != nil || who.UserProfile == nil {
					return "", errors.New("unknown caller")
				}
				return who.UserProfile.LoginName, nil
			})
		}()
	}

	last := ""
	tick := time.NewTicker(time.Second)
	defer tick.Stop()
	for {
		if status, err := client.Status(ctx); err == nil {
			now := describe(status, proxy.Addr().(*net.TCPAddr).Port)
			if encoded, _ := json.Marshal(now); string(encoded) != last {
				last = string(encoded)
				report(now)
			}
		}
		select {
		case <-ctx.Done():
			return nil
		case <-leave:
			// Takes this PC off the account, so it doesn't linger there.
			out, cancel := context.WithTimeout(ctx, 8*time.Second)
			defer cancel()
			return client.Logout(out)
		case <-tick.C:
		}
	}
}

func main() {
	// It sits idle beside the app: collect often and keep few threads, for a fraction of the memory.
	debug.SetGCPercent(20)
	runtime.GOMAXPROCS(2)
	// Go hands freed memory back to Windows lazily. Starting up leaves a lot of it, so give it back.
	go func() {
		for range time.Tick(30 * time.Second) {
			debug.FreeOSMemory()
		}
	}()

	folder := flag.String("state", "", "where the sign-in is kept")
	name := flag.String("hostname", "t3native", "this PC's name on the tailnet")
	target := flag.String("peer", "", "loopback address that answers other PCs")
	flag.Parse()

	out := json.NewEncoder(os.Stdout)
	report := func(s state) { out.Encode(s) }
	fail := func(why string) {
		report(state{State: "error", Error: why, Peers: []peer{}})
		os.Exit(1)
	}

	input := bufio.NewReader(os.Stdin)
	token, err := input.ReadString('\n')
	token = strings.TrimSpace(token)
	if err != nil || len(token) < 16 || *folder == "" {
		fail("t3net is started by T3 Code Native")
	}
	ctx, stop := context.WithCancel(context.Background())
	// After the token, the only words are "logout". The end of input means leave and exit.
	leave := make(chan struct{}, 1)
	go func() {
		for {
			line, err := input.ReadString('\n')
			if strings.TrimSpace(line) == "logout" {
				leave <- struct{}{}
				return
			}
			if err != nil {
				stop()
				return
			}
		}
	}()

	envknob.SetNoLogsNoSupport() // Nothing is sent to Tailscale's log server.
	server := &tsnet.Server{
		Dir:      *folder,
		Hostname: *name,
		Logf:     func(string, ...any) {},
		UserLogf: func(string, ...any) {}, // The sign-in address arrives as state instead.
	}
	report(state{State: "starting", Peers: []peer{}})
	if err := run(ctx, server, token, *target, leave, report); err != nil {
		fail(err.Error())
	}
}
