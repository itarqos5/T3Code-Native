package app.t3native.connect;

import android.content.Context;

import org.json.JSONObject;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * What the PC said last, kept in the app's private folder, so a screen opens with its contents
 * at once and is brought up to date afterwards.
 */
final class Store {
    private static final ExecutorService writer = Executors.newSingleThreadExecutor();
    private final File folder;

    Store(Context context) {
        folder = new File(context.getFilesDir(), "seen");
        folder.mkdirs();
    }

    private File file(String key) {
        return new File(folder, key.replaceAll("[^A-Za-z0-9._-]", "_") + ".json");
    }

    JSONObject read(String key) {
        File from = file(key);
        try (FileInputStream in = new FileInputStream(from)) {
            byte[] data = new byte[(int) from.length()];
            for (int got = 0, n; got < data.length; got += n)
                if ((n = in.read(data, got, data.length - got)) < 0) return null;
            return new JSONObject(new String(data, StandardCharsets.UTF_8));
        } catch (IOException | org.json.JSONException e) {
            return null;
        }
    }

    void write(String key, JSONObject value) {
        writer.execute(() -> {
            File to = file(key), part = new File(folder, "part");
            try (FileOutputStream out = new FileOutputStream(part)) {
                out.write(value.toString().getBytes(StandardCharsets.UTF_8));
            } catch (IOException e) {
                return;
            }
            part.renameTo(to);
            File[] all = folder.listFiles();
            if (all == null || all.length <= 60) return;
            Arrays.sort(all, (a, b) -> Long.compare(a.lastModified(), b.lastModified()));
            for (int i = 0; i < all.length - 60; i++) all[i].delete();
        });
    }

    void clear() {
        writer.execute(() -> {
            File[] all = folder.listFiles();
            if (all != null) for (File one : all) one.delete();
        });
    }
}
