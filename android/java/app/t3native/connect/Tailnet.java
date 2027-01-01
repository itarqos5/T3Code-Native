package app.t3native.connect;

import android.content.Context;
import android.os.Build;

import org.json.JSONObject;

import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.security.SecureRandom;

/** Puts the phone on the person's Tailscale network, through the same helper the PC app uses. */
final class Tailnet {
    private static Process process;
    private static OutputStream input;
    private static volatile JSONObject state = new JSONObject();
    private static final String token = randomToken();

    private Tailnet() {}

    static synchronized void start(Context context) {
        if (process != null && process.isAlive()) return;
        String model = Build.MODEL.toLowerCase().replaceAll("[^a-z0-9]+", "-");
        File folder = new File(context.getFilesDir(), "tailscale");
        folder.mkdirs();
        ProcessBuilder builder = new ProcessBuilder(
                context.getApplicationInfo().nativeLibraryDir + "/libt3net.so",
                "-state", folder.getAbsolutePath(), "-hostname", "t3phone-" + model);
        builder.environment().put("HOME", context.getFilesDir().getAbsolutePath());
        builder.environment().put("TMPDIR", context.getCacheDir().getAbsolutePath());
        builder.redirectError(ProcessBuilder.Redirect.to(new File(context.getCacheDir(), "t3net.log")));
        try {
            state = new JSONObject().put("state", "starting");
            Process started = builder.start();
            process = started;
            input = started.getOutputStream();
            input.write((token + "\n").getBytes(StandardCharsets.UTF_8));
            input.flush();
            new Thread(() -> follow(started), "tailnet").start();
        } catch (Exception e) {
            fail("Couldn't start Tailscale: " + e.getMessage());
        }
    }

    private static void follow(Process running) {
        try (BufferedReader lines = new BufferedReader(
                new InputStreamReader(running.getInputStream(), StandardCharsets.UTF_8))) {
            for (String line; (line = lines.readLine()) != null; ) {
                if (line.startsWith("{\"state\"")) state = new JSONObject(line);
            }
        } catch (Exception ignored) {
            // The state below says it ended.
        }
        synchronized (Tailnet.class) {
            if (process == running && !"error".equals(state.optString("state")))
                fail("Tailscale stopped.");
        }
    }

    private static void fail(String why) {
        try {
            state = new JSONObject().put("state", "error").put("error", why);
        } catch (Exception ignored) {
            // Only a null key could fail.
        }
    }

    /** What the helper last said: state, authUrl, user, proxy and peers. */
    static JSONObject state() {
        return state;
    }

    static int proxy() {
        return state.optInt("proxy");
    }

    static String token() {
        return token;
    }

    /** Takes the phone off the account; the next start asks to sign in again. */
    static synchronized void signOut() {
        Process leaving = process;
        if (leaving == null) return;
        try {
            input.write("logout\n".getBytes(StandardCharsets.UTF_8));
            input.flush();
            leaving.waitFor(10, java.util.concurrent.TimeUnit.SECONDS);
        } catch (IOException | InterruptedException ignored) {
            // It is stopped either way.
        }
        leaving.destroy();
        process = null;
        state = new JSONObject();
    }

    private static String randomToken() {
        byte[] bytes = new byte[16];
        new SecureRandom().nextBytes(bytes);
        StringBuilder out = new StringBuilder();
        for (byte b : bytes) out.append(String.format("%02x", b));
        return out.toString();
    }
}
