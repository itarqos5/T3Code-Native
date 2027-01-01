package app.t3native.connect;

import android.os.Build;
import android.os.SystemClock;

import org.json.JSONObject;

import java.io.BufferedInputStream;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.Iterator;
import java.util.zip.GZIPInputStream;

/**
 * Requests to a PC running T3 Code Native. Connections are kept and used again: setting one up
 * across Tailscale costs a round trip or two before anything can be asked.
 */
final class Peer {
    /** A test build can talk to a stand-in on a plain host:port instead of through Tailscale. */
    static String direct;

    /** The PC no longer lets this phone in. */
    static final class Forbidden extends IOException {
        Forbidden() {
            super("This PC no longer allows the phone. Connect again.");
        }
    }

    private static final class Link {
        Socket socket;
        InputStream in;
        String address;
        long used;
    }

    private static final ArrayDeque<Link> idle = new ArrayDeque<>();

    private Peer() {}

    static JSONObject call(String address, String method, String path, JSONObject body)
            throws IOException {
        byte[] data = body == null ? new byte[0] : body.toString().getBytes(StandardCharsets.UTF_8);
        // Asking twice is harmless for these; a message must never be sent twice.
        boolean repeatable = !path.equals("/peer/send") && !path.equals("/peer/type");
        Link link = repeatable ? take(address) : null;
        if (link != null) {
            try {
                return exchange(link, method, path, data);
            } catch (Forbidden e) {
                throw e;
            } catch (IOException e) {
                close(link);  // It had gone stale; a new one follows.
            }
        }
        link = open(address);
        try {
            return exchange(link, method, path, data);
        } catch (IOException e) {
            close(link);
            throw e;
        }
    }

    static synchronized void forget() {
        for (Link link : idle) close(link);
        idle.clear();
    }

    private static synchronized Link take(String address) {
        for (Iterator<Link> all = idle.iterator(); all.hasNext(); ) {
            Link link = all.next();
            if (SystemClock.elapsedRealtime() - link.used > 60000) {
                close(link);
                all.remove();
            } else if (link.address.equals(address)) {
                all.remove();
                return link;
            }
        }
        return null;
    }

    private static synchronized void keep(Link link) {
        link.used = SystemClock.elapsedRealtime();
        idle.addFirst(link);
        while (idle.size() > 4) close(idle.removeLast());
    }

    private static void close(Link link) {
        try {
            link.socket.close();
        } catch (IOException ignored) {
            // Nothing to do about it.
        }
    }

    private static JSONObject exchange(Link link, String method, String path, byte[] data)
            throws IOException {
        byte[] head = (method + " " + path + " HTTP/1.1\r\nHost: peer\r\nX-Keep: 1\r\n"
                + "Accept-Encoding: gzip\r\nX-Computer: "
                + Build.MODEL.replaceAll("[^\\x20-\\x7e]", "") + "\r\nContent-Length: "
                + data.length + "\r\n\r\n").getBytes(StandardCharsets.US_ASCII);
        byte[] request = new byte[head.length + data.length];
        System.arraycopy(head, 0, request, 0, head.length);
        System.arraycopy(data, 0, request, head.length, data.length);
        OutputStream out = link.socket.getOutputStream();
        out.write(request);
        out.flush();

        String status = line(link.in);
        int length = -1;
        boolean packed = false, stays = true;
        for (String header; !(header = line(link.in)).isEmpty(); ) {
            String lower = header.toLowerCase(java.util.Locale.ROOT);
            if (lower.startsWith("content-length:")) length = Integer.parseInt(lower.substring(15).trim());
            else if (lower.startsWith("content-encoding:")) packed = lower.contains("gzip");
            else if (lower.startsWith("connection:")) stays = !lower.contains("close");
        }
        if (status.startsWith("HTTP/1.1 403")) throw new Forbidden();
        if (!status.startsWith("HTTP/1.1 200") || length < 0 || length > 16 << 20)
            throw new IOException("The PC didn't answer. Is T3 Code Native open there?");
        byte[] answer = new byte[length];
        for (int got = 0, n; got < length; got += n) {
            n = link.in.read(answer, got, length - got);
            if (n < 0) throw new IOException("The connection to the PC dropped partway.");
        }
        if (stays) keep(link);
        else close(link);
        if (packed) {
            ByteArrayOutputStream plain = new ByteArrayOutputStream(length * 4);
            try (InputStream unpack = new GZIPInputStream(new ByteArrayInputStream(answer))) {
                byte[] buffer = new byte[16384];
                for (int n; plain.size() < 16 << 20 && (n = unpack.read(buffer)) > 0; )
                    plain.write(buffer, 0, n);
            }
            answer = plain.toByteArray();
        }
        try {
            return new JSONObject(new String(answer, StandardCharsets.UTF_8));
        } catch (org.json.JSONException e) {
            throw new IOException("The PC's answer couldn't be read.");
        }
    }

    private static String line(InputStream in) throws IOException {
        StringBuilder out = new StringBuilder();
        for (int c; (c = in.read()) != '\n'; ) {
            if (c < 0 || out.length() > 2000)
                throw new IOException("The connection to the PC dropped.");
            if (c != '\r') out.append((char) c);
        }
        return out.toString();
    }

    private static Link open(String address) throws IOException {
        // The app may have only just opened: give Tailscale a moment to come up.
        for (int waited = 0; direct == null && Tailnet.proxy() == 0 && waited < 15000; waited += 100)
            SystemClock.sleep(100);
        Socket socket = new Socket();
        try {
            socket.setSoTimeout(25000);
            socket.setTcpNoDelay(true);
            if (direct != null) {
                int colon = direct.lastIndexOf(':');
                socket.connect(new InetSocketAddress(direct.substring(0, colon),
                        Integer.parseInt(direct.substring(colon + 1))), 8000);
            } else {
                int proxy = Tailnet.proxy();
                if (proxy == 0) throw new IOException("Tailscale isn't ready yet.");
                socket.connect(new InetSocketAddress("127.0.0.1", proxy), 5000);
                String target = (address.contains(":") ? "[" + address + "]" : address) + ":3091";
                socket.getOutputStream().write(
                        (Tailnet.token() + " " + target + "\n").getBytes(StandardCharsets.US_ASCII));
            }
            Link link = new Link();
            link.socket = socket;
            link.in = new BufferedInputStream(socket.getInputStream(), 16384);
            link.address = address;
            if (direct == null && !line(link.in).equals("OK"))
                throw new IOException("Couldn't reach the PC. Is it on, with T3 Connect turned on?");
            return link;
        } catch (IOException e) {
            socket.close();
            throw e;
        }
    }
}
