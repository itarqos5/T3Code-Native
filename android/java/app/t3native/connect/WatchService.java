package app.t3native.connect;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.os.IBinder;
import android.os.PowerManager;

import org.json.JSONArray;
import org.json.JSONObject;

/**
 * Stays connected while the app is closed, and says when the PC finishes a reply or wants an
 * answer. It asks the PC one question that is held until there is something to tell.
 */
public class WatchService extends Service {
    /** The chat on screen right now, which needs no notification. */
    static volatile String looking = "";

    private static final String WATCHING = "watch", REPLIES = "replies";
    private Thread thread;
    private PowerManager.WakeLock awake;  // Without it the phone sleeps through the news.

    static void start(Context context) {
        try {
            context.startForegroundService(new Intent(context, WatchService.class));
        } catch (RuntimeException ignored) {
            // Not allowed from the background; the next time the app is opened it starts.
        }
    }

    static void stop(Context context) {
        context.stopService(new Intent(context, WatchService.class));
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        NotificationManager notices = getSystemService(NotificationManager.class);
        notices.createNotificationChannel(new NotificationChannel(
                WATCHING, "Staying connected", NotificationManager.IMPORTANCE_MIN));
        notices.createNotificationChannel(new NotificationChannel(
                REPLIES, "Replies", NotificationManager.IMPORTANCE_HIGH));
        SharedPreferences saved = getSharedPreferences("connect", MODE_PRIVATE);
        String name = saved.getString("pcName", "your PC");
        startForeground(1, build(WATCHING, "Connected to " + name,
                "Replies show up as notifications of their own.",
                open(new Intent(this, MainActivity.class), 1)));
        if (awake == null) {
            awake = getSystemService(PowerManager.class)
                    .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "t3connect:watch");
            awake.acquire();
        }
        if (thread == null) {
            thread = new Thread(this::watch, "watch");
            thread.start();
        }
        return START_STICKY;
    }

    @Override
    public void onDestroy() {
        if (thread != null) thread.interrupt();
        thread = null;
        if (awake != null) awake.release();
        awake = null;
        super.onDestroy();
    }

    private void watch() {
        SharedPreferences saved = getSharedPreferences("connect", MODE_PRIVATE);
        String pc = saved.getString("watched", "");
        long after = saved.getLong("heard", -1);
        while (!Thread.currentThread().isInterrupted()) {
            String now = saved.getString("pc", null);
            if (now == null) break;
            if (!now.equals(pc)) {
                pc = now;
                after = -1;
            }
            try {
                if (Peer.direct == null) Tailnet.start(this);
                JSONObject ask = new JSONObject().put("after", after).put("wait", 15000);
                JSONObject reply = Peer.call(pc, "POST", "/peer/watch", ask);
                if (!reply.has("last")) {  // A PC too old to tell.
                    Thread.sleep(60000);
                    continue;
                }
                after = reply.optLong("last");
                JSONArray list = reply.optJSONArray("notices");
                for (int i = 0; list != null && i < list.length(); i++) tell(list.optJSONObject(i));
                saved.edit().putString("watched", pc).putLong("heard", after).apply();
                Thread.sleep(300);
            } catch (Peer.Forbidden e) {
                break;
            } catch (InterruptedException e) {
                return;
            } catch (Exception e) {
                try {
                    Thread.sleep(8000);
                } catch (InterruptedException stop) {
                    return;
                }
            }
        }
        stopSelf();
    }

    private void tell(JSONObject notice) {
        String source = notice.optString("source"), id = notice.optString("id");
        if ((source + id).equals(looking)) return;
        int number = id.isEmpty() ? 2 : (source + id).hashCode() | 4;  // One per chat.
        Intent chat = new Intent(this, MainActivity.class)
                .putExtra("source", source)
                .putExtra("id", id);
        getSystemService(NotificationManager.class).notify(number, build(REPLIES,
                notice.optString("title"), notice.optString("text"), open(chat, number)));
    }

    private PendingIntent open(Intent intent, int number) {
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_SINGLE_TOP);
        return PendingIntent.getActivity(this, number, intent,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
    }

    private Notification build(String channel, String title, String text, PendingIntent tap) {
        int icon = getResources().getIdentifier("note", "drawable", getPackageName());
        return new Notification.Builder(this, channel)
                .setSmallIcon(icon)
                .setContentTitle(title)
                .setContentText(text)
                .setStyle(new Notification.BigTextStyle().bigText(text))
                .setColor(Ui.ACCENT)
                .setContentIntent(tap)
                .setAutoCancel(!channel.equals(WATCHING))
                .build();
    }
}
