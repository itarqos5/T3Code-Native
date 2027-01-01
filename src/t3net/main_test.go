package main

import (
	"bufio"
	"context"
	"fmt"
	"io"
	"net"
	"net/http/httptest"
	"strings"
	"testing"
	"time"

	"tailscale.com/net/netns"
	"tailscale.com/tsnet"
	"tailscale.com/tstest/integration"
	"tailscale.com/tstest/integration/testcontrol"
	"tailscale.com/types/logger"
)

// Two PCs on a private Tailscale network that exists only for this test: one reaches the
// other through its proxy, and the other's backend hears who called.
func TestTwoPCs(t *testing.T) {
	netns.SetEnabled(false)
	control := &testcontrol.Server{
		DERPMap: integration.RunDERPAndSTUN(t, logger.Discard, "127.0.0.1"),
		Logf:    logger.Discard,
	}
	control.HTTPTestServer = httptest.NewServer(control)
	defer control.HTTPTestServer.Close()

	backend, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer backend.Close()
	heard := make(chan string, 1)
	go func() {
		conn, err := backend.Accept()
		if err != nil {
			return
		}
		defer conn.Close()
		reader := bufio.NewReader(conn)
		first, _ := reader.ReadString('\n')
		second, _ := reader.ReadString('\n')
		heard <- first + second
		io.WriteString(conn, "HTTP/1.1 200 OK\r\nContent-Length: 7\r\n\r\nwelcome")
		for line := ""; line != "\r\n" && err == nil; {
			line, err = reader.ReadString('\n') // The rest of the question.
		}
	}()

	ctx, stop := context.WithTimeout(context.Background(), 90*time.Second)
	defer stop()
	start := func(name, token, target string) chan state {
		changes := make(chan state, 100)
		server := &tsnet.Server{
			Dir: t.TempDir(), Hostname: name, ControlURL: control.HTTPTestServer.URL,
			Ephemeral: true, Logf: logger.Discard, UserLogf: logger.Discard,
		}
		done := make(chan struct{})
		go func() {
			defer close(done)
			if err := run(ctx, server, token, target, nil, func(s state) { changes <- s }); err != nil {
				t.Log(err)
			}
		}()
		t.Cleanup(func() { stop(); <-done })
		return changes
	}
	const tokenA, tokenB = "aaaaaaaaaaaaaaaaaaaa", "bbbbbbbbbbbbbbbbbbbb"
	a := start("pc-a", tokenA, "")
	b := start("pc-b", tokenB, backend.Addr().String())

	await := func(changes chan state, ready func(state) bool) state {
		for {
			select {
			case s := <-changes:
				if ready(s) {
					return s
				}
			case <-ctx.Done():
				t.Fatal("timed out")
			}
		}
	}
	other := await(b, func(s state) bool { return s.State == "running" && s.IP != "" })
	mine := await(a, func(s state) bool {
		return s.State == "running" && len(s.Peers) == 1 && s.Peers[0].IP == other.IP
	})
	proxy := fmt.Sprintf("127.0.0.1:%d", mine.Proxy)

	// Without the token, the proxy says nothing and hangs up.
	stranger, err := net.Dial("tcp", proxy)
	if err != nil {
		t.Fatal(err)
	}
	fmt.Fprintf(stranger, "wrong %s:%s\n", other.IP, Port)
	if answer, _ := io.ReadAll(stranger); len(answer) != 0 {
		t.Fatalf("a caller without the token got %q", answer)
	}

	// The other side starts listening just after it reports running.
	var reader *bufio.Reader
	var conn net.Conn
	for {
		conn, err = net.Dial("tcp", proxy)
		if err != nil {
			t.Fatal(err)
		}
		fmt.Fprintf(conn, "%s %s:%s\nGET /peer/hello HTTP/1.1\r\nHost: peer\r\n\r\n", tokenA, other.IP, Port)
		reader = bufio.NewReader(conn)
		if line, _ := reader.ReadString('\n'); line == "OK\n" {
			break
		}
		conn.Close()
		if ctx.Err() != nil {
			t.Fatal("never reached the other PC")
		}
		time.Sleep(500 * time.Millisecond)
	}
	defer conn.Close()

	select {
	case got := <-heard:
		lines := strings.SplitN(got, "\n", 2)
		words := strings.Fields(lines[0])
		if len(words) != 3 || words[0] != tokenB || words[1] != mine.IP || lines[1] != "GET /peer/hello HTTP/1.1\r\n" {
			t.Fatalf("the backend heard %q", got)
		}
	case <-ctx.Done():
		t.Fatal("the backend heard nothing")
	}
	// An older app reads to the end, which only works if the connection closes by itself.
	if answer, _ := io.ReadAll(reader); !strings.HasSuffix(string(answer), "welcome") {
		t.Fatalf("the answer was %q", answer)
	}
}

// A PC that hasn't signed in yet reports the address to do it at.
func TestNeedsLogin(t *testing.T) {
	netns.SetEnabled(false)
	control := &testcontrol.Server{
		DERPMap:     integration.RunDERPAndSTUN(t, logger.Discard, "127.0.0.1"),
		Logf:        logger.Discard,
		RequireAuth: true,
	}
	control.HTTPTestServer = httptest.NewServer(control)
	defer control.HTTPTestServer.Close()

	ctx, stop := context.WithTimeout(context.Background(), 30*time.Second)
	defer stop()
	changes := make(chan state, 100)
	server := &tsnet.Server{
		Dir: t.TempDir(), Hostname: "pc", ControlURL: control.HTTPTestServer.URL,
		Logf: logger.Discard, UserLogf: logger.Discard,
	}
	done := make(chan struct{})
	go func() {
		defer close(done)
		run(ctx, server, "aaaaaaaaaaaaaaaaaaaa", "", nil, func(s state) { changes <- s })
	}()
	defer func() { stop(); <-done }()
	for {
		select {
		case s := <-changes:
			if s.State == "needs-login" && strings.HasPrefix(s.AuthURL, "http") {
				return
			}
		case <-ctx.Done():
			t.Fatal("no sign-in address")
		}
	}
}

// Signing out takes the PC off the account and ends the helper's work.
func TestSignOut(t *testing.T) {
	netns.SetEnabled(false)
	control := &testcontrol.Server{DERPMap: integration.RunDERPAndSTUN(t, logger.Discard, "127.0.0.1"), Logf: logger.Discard}
	control.HTTPTestServer = httptest.NewServer(control)
	defer control.HTTPTestServer.Close()

	ctx, stop := context.WithTimeout(context.Background(), 60*time.Second)
	defer stop()
	changes := make(chan state, 100)
	leave := make(chan struct{}, 1)
	server := &tsnet.Server{
		Dir: t.TempDir(), Hostname: "pc", ControlURL: control.HTTPTestServer.URL,
		Logf: logger.Discard, UserLogf: logger.Discard,
	}
	done := make(chan error, 1)
	go func() {
		done <- run(ctx, server, "aaaaaaaaaaaaaaaaaaaa", "", leave, func(s state) { changes <- s })
	}()
	for s := (state{}); s.State != "running"; {
		select {
		case s = <-changes:
		case <-ctx.Done():
			t.Fatal("never signed in")
		}
	}
	leave <- struct{}{}
	select {
	case err := <-done:
		if err != nil {
			t.Fatal(err)
		}
	case <-ctx.Done():
		t.Fatal("never left")
	}
}
