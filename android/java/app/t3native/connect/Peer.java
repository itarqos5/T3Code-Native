package app.t3native.connect;

import android.os.Build;

import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.charset.StandardCharsets;

/** One request to a PC running T3 Code Native. */
final class Peer {
    /** A test build can talk to a stand-in on a plain host:port instead of through Tailscale. */
    static String direct;

    private Peer() {}

    static JSONObject call(String address, String method, String path, JSONObject body)
            throws IOException {
        try (Socket socket = open(address)) {
            byte[] data = body == null ? new byte[0] : body.toString().getBytes(StandardCharsets.UTF_8);
            String head = method + " " + path + " HTTP/1.1\r\nHost: peer\r\nX-Computer: "
                    + Build.MODEL.replaceAll("[^\\x20-\\x7e]", "") + "\r\nContent-Length: "
                    + data.length + "\r\nConnection: close\r\n\r\n";
            OutputStream out = socket.getOutputStream();
            out.write(head.getBytes(StandardCharsets.US_ASCII));
            out.write(data);
            out.flush();

            ByteArrayOutputStream received = new ByteArrayOutputStream();
            InputStream in = socket.getInputStream();
            byte[] buffer = new byte[16384];
            for (int n; received.size() < 16 << 20 && (n = in.read(buffer)) > 0; )
                received.write(buffer, 0, n);
            String response = received.toString("UTF-8");
            int start = response.indexOf("\r\n\r\n");
            if (response.startsWith("HTTP/1.1 403"))
                throw new IOException("This PC no longer allows the phone. Connect again.");
            if (!response.startsWith("HTTP/1.1 200") || start < 0)
                throw new IOException("The PC didn't answer. Is T3 Code Native open there?");
            int declared = response.indexOf("Content-Length: ");
            if (declared > 0 && declared < start && received.size() - start - 4
                    < Integer.parseInt(response.substring(declared + 16, response.indexOf('\r', declared))))
                throw new IOException("The connection to the PC dropped partway. Trying again\u2026");
            try {
                return new JSONObject(response.substring(start + 4));
            } catch (org.json.JSONException e) {
                int at = response.indexOf("Content-Length: ");
                throw new IOException("The PC's answer couldn't be read.");
            }
        }
    }

    private static Socket open(String address) throws IOException {
        Socket socket = new Socket();
        try {
            socket.setSoTimeout(20000);
            if (direct != null) {
                int colon = direct.lastIndexOf(':');
                socket.connect(new InetSocketAddress(direct.substring(0, colon),
                        Integer.parseInt(direct.substring(colon + 1))), 8000);
                return socket;
            }
            int proxy = Tailnet.proxy();
            if (proxy == 0) throw new IOException("Tailscale isn't ready yet.");
            socket.connect(new InetSocketAddress("127.0.0.1", proxy), 5000);
            String target = (address.contains(":") ? "[" + address + "]" : address) + ":3091";
            socket.getOutputStream().write(
                    (Tailnet.token() + " " + target + "\n").getBytes(StandardCharsets.US_ASCII));
            StringBuilder line = new StringBuilder();
            for (int c; line.length() < 500 && (c = socket.getInputStream().read()) >= 0 && c != '\n'; )
                line.append((char) c);
            if (!"OK".contentEquals(line))
                throw new IOException("Couldn't reach the PC. Is it on, with T3 Connect turned on?");
            return socket;
        } catch (IOException e) {
            socket.close();
            throw e;
        }
    }
}
