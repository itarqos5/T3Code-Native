package main

import (
	"bufio"
	"compress/gzip"
	"context"
	"io"
	"net"
	"net/http"
	"strconv"
	"strings"
	"testing"
)

// One connection carries several questions, and long answers arrive compressed.
func TestRelayKeepsAndPacks(t *testing.T) {
	backend, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer backend.Close()
	long := strings.Repeat("a long chat ", 500)
	heard := make(chan string, 2)
	go func() {
		for {
			conn, err := backend.Accept()
			if err != nil {
				return
			}
			reader := bufio.NewReader(conn)
			first, _ := reader.ReadString('\n')
			request, err := http.ReadRequest(reader)
			if err == nil {
				body, _ := io.ReadAll(request.Body)
				heard <- first + request.URL.Path + " " + string(body)
				io.WriteString(conn, "HTTP/1.1 200 OK\r\nContent-Length: "+strconv.Itoa(len(long))+"\r\nConnection: close\r\n\r\n"+long)
			}
			conn.Close()
		}
	}()

	front, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}
	defer front.Close()
	go serveInbound(front, "token", backend.Addr().String(), func(context.Context, string) (string, error) {
		return "me@example.com", nil
	})

	conn, err := net.Dial("tcp", front.Addr().String())
	if err != nil {
		t.Fatal(err)
	}
	defer conn.Close()
	reader := bufio.NewReader(conn)
	for i := 0; i < 2; i++ {
		io.WriteString(conn, "POST /peer/messages HTTP/1.1\r\nHost: peer\r\nX-Keep: 1\r\nAccept-Encoding: gzip\r\nContent-Length: 2\r\n\r\n{}")
		response, err := http.ReadResponse(reader, nil)
		if err != nil {
			t.Fatal(err)
		}
		if response.Header.Get("Content-Encoding") != "gzip" || response.ContentLength >= int64(len(long)) {
			t.Fatalf("not compressed: %v %d", response.Header, response.ContentLength)
		}
		unpacked, err := gzip.NewReader(response.Body)
		if err != nil {
			t.Fatal(err)
		}
		if got, _ := io.ReadAll(unpacked); string(got) != long {
			t.Fatal("the answer changed on the way")
		}
		response.Body.Close()
		if got := <-heard; got != "token 127.0.0.1 me@example.com\n/peer/messages {}" {
			t.Fatalf("the backend heard %q", got)
		}
	}

	// A caller that doesn't ask to stay is hung up on, as older apps expect.
	old, err := net.Dial("tcp", front.Addr().String())
	if err != nil {
		t.Fatal(err)
	}
	defer old.Close()
	io.WriteString(old, "GET /peer/hello HTTP/1.1\r\nHost: peer\r\n\r\n")
	if got, err := io.ReadAll(old); err != nil || !strings.HasSuffix(string(got), long) {
		t.Fatalf("%v, %d bytes", err, len(got))
	}
}
