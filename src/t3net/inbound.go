// What other devices ask of this PC arrives here and is passed on to the backend.
//
// The devices talk HTTP to this program and it talks to the backend for them. That keeps one
// connection open across a phone's many questions, and compresses the answers: a chat is all
// text, and a phone is often on a slow line.

package main

import (
	"bufio"
	"bytes"
	"compress/gzip"
	"context"
	"fmt"
	"io"
	"net"
	"net/http"
	"strconv"
	"strings"
	"time"
)

type whoIs func(ctx context.Context, address string) (string, error)

// forward asks the backend one thing on a caller's behalf.
func forward(ctx context.Context, token, target, login string, in *http.Request, body []byte) (*http.Response, []byte, error) {
	local, err := (&net.Dialer{Timeout: 5 * time.Second}).DialContext(ctx, "tcp", target)
	if err != nil {
		return nil, nil, err
	}
	defer local.Close()
	local.SetDeadline(time.Now().Add(60 * time.Second))
	address, _, _ := net.SplitHostPort(in.RemoteAddr)
	var request bytes.Buffer
	fmt.Fprintf(&request, "%s %s %s\n", token, address, strings.Join(strings.Fields(login), "_"))
	fmt.Fprintf(&request, "%s %s HTTP/1.1\r\nHost: peer\r\n", in.Method, in.URL.RequestURI())
	if computer := in.Header.Get("X-Computer"); computer != "" {
		fmt.Fprintf(&request, "X-Computer: %s\r\n", computer)
	}
	fmt.Fprintf(&request, "Content-Length: %d\r\n\r\n", len(body))
	request.Write(body)
	if _, err := local.Write(request.Bytes()); err != nil {
		return nil, nil, err
	}
	response, err := http.ReadResponse(bufio.NewReader(local), nil)
	if err != nil {
		return nil, nil, err
	}
	defer response.Body.Close()
	answer, err := io.ReadAll(response.Body)
	return response, answer, err
}

func relay(token, target string, who whoIs) http.Handler {
	return http.HandlerFunc(func(out http.ResponseWriter, in *http.Request) {
		// Older apps read until the connection ends, so it stays open only when asked for.
		if in.Header.Get("X-Keep") == "" {
			out.Header().Set("Connection", "close")
		}
		ctx, cancel := context.WithTimeout(in.Context(), 5*time.Second)
		login, err := who(ctx, in.RemoteAddr)
		cancel()
		if err != nil {
			http.Error(out, "", http.StatusForbidden)
			return
		}
		most := int64(256 << 10)
		if in.URL.Path == "/peer/upload" { // A picture from a phone.
			most = 9 << 20
		}
		body, err := io.ReadAll(http.MaxBytesReader(out, in.Body, most))
		if err != nil {
			http.Error(out, "", http.StatusRequestEntityTooLarge)
			return
		}
		response, answer, err := forward(in.Context(), token, target, login, in, body)
		if err != nil {
			http.Error(out, "", http.StatusBadGateway)
			return
		}
		if len(answer) > 1200 && strings.Contains(in.Header.Get("Accept-Encoding"), "gzip") {
			var small bytes.Buffer
			packer, _ := gzip.NewWriterLevel(&small, gzip.BestSpeed)
			packer.Write(answer)
			packer.Close()
			answer = small.Bytes()
			out.Header().Set("Content-Encoding", "gzip")
		}
		out.Header().Set("Content-Type", "application/json")
		out.Header().Set("Content-Length", strconv.Itoa(len(answer)))
		out.WriteHeader(response.StatusCode)
		out.Write(answer)
	})
}

// serveInbound answers other devices until the listener closes.
func serveInbound(listener net.Listener, token, target string, who whoIs) {
	server := &http.Server{
		Handler:           relay(token, target, who),
		ReadHeaderTimeout: 10 * time.Second,
		IdleTimeout:       2 * time.Minute,
		MaxHeaderBytes:    8 << 10,
	}
	server.Serve(listener)
}
