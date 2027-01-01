package app.t3native.connect;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.ImageDecoder;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.os.SystemClock;
import android.provider.Settings;
import android.text.Editable;
import android.text.InputType;
import android.util.Base64;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * T3 Native Connect: the chats on your PC, from your phone. No agent runs here; everything is
 * asked of T3 Code Native over Tailscale. One screen at a time: sign in, your PCs, a PC's chats,
 * one chat, or a new one.
 */
public class MainActivity extends Activity {
    private enum Screen { SIGN_IN, PCS, PAIRING, CHATS, CHAT, NEW }

    private static final Object TICK = new Object();  // Marks the queued next round.
    private static final String[] ACCESS = {"Restricted", "Edit files", "Full access"};
    private static final int PAGE = 40;  // Messages asked for at first.

    private Ui ui;
    private Store store;
    private SharedPreferences saved;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final ExecutorService network = Executors.newCachedThreadPool();
    private FrameLayout root;
    private Screen screen;
    private int visit;          // Goes up with every screen, so late answers are dropped.
    private boolean visible;
    private boolean asking;     // A regular question is on its way; don't pile up more.
    private String pc, pcName;  // The PC in use: its address and name.
    private String shown = "";  // What the screen was last built from, to redraw only on news.
    private JSONObject library = new JSONObject();

    // The list of chats.
    private LinearLayout list;
    private TextView status;
    private String search = "";

    // The open chat.
    private String source = "", chatId = "", title = "", project = "", have = "", run = "", prompt = "";
    private boolean inTerminal, sending, more, loaded;
    // What the terminal is showing while it works, ahead of the history.
    private String terminalStatus = "", terminalText = "", terminalDoing = "";
    private int limit = PAGE;
    private JSONArray history = new JSONArray();
    private final List<JSONObject> events = new ArrayList<>();
    private final List<JSONObject> asks = new ArrayList<>();
    private final java.util.Set<String> opened = new java.util.HashSet<>();  // Expanded step groups.
    private LinearLayout messages, below;
    private ScrollView scroll;
    private EditText input;
    private ImageView action;
    private String draft = "";

    // A new chat being written.
    private String newProject = "", newAgent = "claude";

    /** A picture going with the next message; path is set once the PC has it. */
    private static final class Photo {
        Bitmap thumb;
        String path;
    }

    private static final int PICK = 7, MOST_PHOTOS = 6;
    private final List<Photo> photos = new ArrayList<>();
    private LinearLayout strip, suggest;
    private JSONObject options = new JSONObject();    // The models each agent offers.
    private JSONObject completions;                   // The files and commands of one project.
    private String completionsFor = "";

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        ui = new Ui(this);
        store = new Store(this);
        saved = getSharedPreferences("connect", MODE_PRIVATE);
        root = new FrameLayout(this);
        root.setBackgroundColor(Ui.BACKGROUND);
        root.setOnApplyWindowInsetsListener((view, insets) -> {
            if (Build.VERSION.SDK_INT >= 30) {
                android.graphics.Insets used = insets.getInsets(
                        WindowInsets.Type.systemBars() | WindowInsets.Type.ime()
                                | WindowInsets.Type.displayCutout());
                view.setPadding(used.left, used.top, used.right, used.bottom);
            } else {
                view.setPadding(insets.getSystemWindowInsetLeft(), insets.getSystemWindowInsetTop(),
                        insets.getSystemWindowInsetRight(), insets.getSystemWindowInsetBottom());
            }
            return insets;
        });
        setContentView(root);
        readDirect(getIntent());
        pc = saved.getString("pc", null);
        pcName = saved.getString("pcName", "");
        if (pc != null) openChats(); else show(Screen.SIGN_IN);
        openAsked(getIntent());
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        openAsked(intent);
    }

    /** A notification was tapped: to its chat. */
    private void openAsked(Intent intent) {
        String id = intent.getStringExtra("id"), from = intent.getStringExtra("source");
        if (pc == null || id == null || id.isEmpty() || from == null) return;
        intent.removeExtra("id");
        if (screen == Screen.CHAT && id.equals(chatId)) return;
        if (library.length() == 0) {
            JSONObject kept = store.read("library_" + pc);
            if (kept != null) library = kept;
        }
        JSONArray sessions = library.optJSONArray("sessions");
        for (int i = 0; sessions != null && i < sessions.length(); i++) {
            JSONObject one = sessions.optJSONObject(i);
            if (!one.optString("id").equals(id)) continue;
            String cwd = one.optString("cwd");
            openChat("claude", id, one.optString("name").isEmpty() ? folder(cwd) : one.optString("name"),
                    cwd, true);
            return;
        }
        JSONArray threads = library.optJSONArray("threads");
        for (int i = 0; threads != null && i < threads.length(); i++) {
            JSONObject one = threads.optJSONObject(i);
            if (!one.optString("id").equals(id) || !one.optString("source").equals(from)) continue;
            openChat(from, id, one.optString("title"), one.optString("project"), false);
            return;
        }
        openChat(from, id, "Chat", "", false);
    }

    private boolean notifying() {
        return saved.getBoolean("notify", true);
    }

    private void watchForReplies() {
        if (pc == null || saved.getString("pc", null) == null || !notifying()) return;
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission("android.permission.POST_NOTIFICATIONS")
                != PackageManager.PERMISSION_GRANTED && !saved.getBoolean("asked", false)) {
            saved.edit().putBoolean("asked", true).apply();
            requestPermissions(new String[] {"android.permission.POST_NOTIFICATIONS"}, 1);
        }
        WatchService.start(this);
        stayAwake();
    }

    /** Phones freeze apps in the background to save battery; ask once for this one not to be. */
    private void stayAwake() {
        if (saved.getBoolean("awake", false)) return;
        saved.edit().putBoolean("awake", true).apply();
        boolean huawei = Build.MANUFACTURER.equalsIgnoreCase("huawei")
                || Build.MANUFACTURER.equalsIgnoreCase("honor");
        new AlertDialog.Builder(this)
                .setTitle("Let notifications arrive")
                .setMessage(huawei
                        ? "This phone closes apps in the background. Press Continue, allow the "
                                + "battery question, then in the list that opens turn T3 Native "
                                + "Connect off \"Manage automatically\" and switch all three on."
                        : "This phone saves battery by pausing apps. Press Continue and allow the "
                                + "battery question.")
                .setPositiveButton("Continue", (d, w) -> {
                    if (huawei) {
                        open(new Intent().setClassName("com.huawei.systemmanager",
                                "com.huawei.systemmanager.startupmgr.ui.StartupNormalAppListActivity"));
                    }
                    PowerManager power = getSystemService(PowerManager.class);
                    if (!power.isIgnoringBatteryOptimizations(getPackageName())) {
                        open(new Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS,
                                Uri.parse("package:" + getPackageName())));
                    }
                })
                .setNegativeButton("Not now", null)
                .show();
    }

    private void open(Intent settings) {
        try {
            startActivity(settings);
        } catch (RuntimeException ignored) {
            // This phone doesn't have that screen.
        }
    }

    // A debug build can be pointed at a stand-in instead of Tailscale, for testing.
    private void readDirect(Intent intent) {
        if ((getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0
                && intent.getStringExtra("direct") != null) {
            Peer.direct = intent.getStringExtra("direct");
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        visible = true;
        if (Peer.direct == null) Tailnet.start(this);
        watchForReplies();
        if (screen == Screen.CHAT) WatchService.looking = source + chatId;
        again(0);
    }

    @Override
    protected void onPause() {
        visible = false;
        WatchService.looking = "";
        handler.removeCallbacksAndMessages(TICK);
        super.onPause();
    }

    @Override
    public void onBackPressed() {
        if (screen == Screen.CHAT || screen == Screen.NEW) openChats();
        else if (screen == Screen.CHATS || screen == Screen.PAIRING) show(Screen.PCS);
        else super.onBackPressed();
    }

    // ---- Keeping up to date ----

    /** Queues the next round, replacing any already queued. */
    private void again(int after) {
        handler.removeCallbacksAndMessages(TICK);
        final int mine = visit;
        handler.postDelayed(() -> tick(mine), TICK, after);
    }

    private void tick(int mine) {
        if (!visible || mine != visit) return;
        if (screen == Screen.SIGN_IN || screen == Screen.PCS) {
            showNetwork();
            again(300);
            return;
        }
        if (Peer.direct == null && Tailnet.state().optString("state").equals("needs-login")) {
            show(Screen.SIGN_IN);
            return;
        }
        if (asking) return;  // Its answer queues the next round.
        switch (screen) {
            case PAIRING:
                pair();
                break;
            case CHATS:
                loadLibrary();
                break;
            case CHAT:
                if (!run.isEmpty()) loadEvents();
                else loadMessages();
                break;
            default:
                break;
        }
    }

    private interface Answer {
        void got(JSONObject reply);
    }

    /** Asks the PC off the main thread; the answer is dropped if the screen has changed. */
    private void ask(String method, String path, JSONObject body, Answer answer, Answer failed) {
        final int mine = visit;
        final String to = pc;
        network.execute(() -> {
            JSONObject reply;
            boolean ok = true, forbidden = false;
            try {
                reply = Peer.call(to, method, path, body);
                if (reply.has("error") && !path.equals("/peer/library")) ok = false;
            } catch (Peer.Forbidden e) {
                ok = false;
                forbidden = true;
                reply = json("error", e.getMessage());
            } catch (Exception e) {
                ok = false;
                reply = json("error", e.getMessage());
            }
            final JSONObject result = reply;
            final boolean good = ok, out = forbidden;
            handler.post(() -> {
                if (out && to.equals(saved.getString("pc", null))) {
                    // Removed on the PC: nothing of its chats stays here.
                    saved.edit().remove("pc").remove("pcName").apply();
                    WatchService.stop(this);
                    store.clear();
                    library = new JSONObject();
                    toast(result.optString("error"));
                    show(Screen.PCS);
                    return;
                }
                if (mine != visit) return;
                if (good) answer.got(result);
                else if (failed != null) failed.got(result);
            });
        });
    }

    /** A regular question: the next round is queued once it is answered, however it goes. */
    private void poll(String method, String path, JSONObject body, int after, Answer answer,
                      Answer failed) {
        asking = true;
        final long asked = SystemClock.elapsedRealtime();
        ask(method, path, body, reply -> {
            asking = false;
            answer.got(reply);
            // A held request has waited already, so the next can follow at once.
            again((int) Math.max(30, after - (SystemClock.elapsedRealtime() - asked)));
        }, reply -> {
            asking = false;
            if (failed != null) failed.got(reply);
            again(1200);
        });
    }

    private static JSONObject json(Object... pairs) {
        JSONObject out = new JSONObject();
        try {
            for (int i = 0; i + 1 < pairs.length; i += 2) out.put((String) pairs[i], pairs[i + 1]);
        } catch (JSONException ignored) {
            // The keys here are never null.
        }
        return out;
    }

    private void toast(String words) {
        Toast.makeText(this, words, Toast.LENGTH_LONG).show();
    }

    // ---- The frame around a screen ----

    private void show(Screen next) {
        if (input != null) draft = input.getText().toString();
        screen = next;
        WatchService.looking = next == Screen.CHAT ? source + chatId : "";
        strip = null;
        suggest = null;
        visit++;
        asking = false;
        shown = "";
        input = null;
        list = null;
        messages = null;
        status = null;
        hideKeyboard();
        root.removeAllViews();
        switch (next) {
            case SIGN_IN:
            case PCS:
                showNetwork();
                break;
            case PAIRING:
                message("Press Allow on " + pcName, "A card is waiting in T3 Code Native on that PC.");
                waiting();
                break;
            case CHATS:
                buildChats();
                break;
            case CHAT:
                buildChat();
                break;
            case NEW:
                buildNew();
                break;
        }
        root.setAlpha(0.4f);
        root.animate().alpha(1).setDuration(120);
        again(0);
    }

    /** A screen's title bar, with a way back when there is one. */
    private LinearLayout header(String name, String under, boolean back) {
        LinearLayout bar = ui.row();
        bar.setPadding(ui.dp(back ? 6 : 20), ui.dp(10), ui.dp(12), ui.dp(10));
        if (back) {
            ImageView arrow = ui.iconButton(Icon.Kind.BACK, Ui.TEXT, 0, 42, "Back", v -> onBackPressed());
            bar.addView(arrow);
        }
        LinearLayout words = ui.column();
        words.setPadding(ui.dp(back ? 6 : 0), 0, ui.dp(8), 0);
        words.addView(ui.line(name, back ? 17 : 24, Ui.TEXT, ui.bold));
        if (under != null) {
            status = ui.line(under, 12.5f, Ui.MUTED, ui.regular);
            words.addView(status, Ui.wide(ui.dp(4)));
        }
        bar.addView(words, Ui.fill());
        bar.setMinimumHeight(ui.dp(64));
        return bar;
    }

    /** A screen with a title bar and a list that scrolls. Returns the list. */
    private LinearLayout page(LinearLayout bar) {
        root.removeAllViews();
        LinearLayout all = ui.column();
        all.addView(bar);
        ScrollView view = new ScrollView(this);
        LinearLayout inside = ui.column();
        inside.setPadding(ui.dp(14), 0, ui.dp(14), ui.dp(96));
        view.addView(inside);
        all.addView(view, new LinearLayout.LayoutParams(-1, 0, 1));
        root.addView(all);
        return inside;
    }

    private LinearLayout message(String big, String small) {
        root.removeAllViews();
        LinearLayout middle = ui.column();
        middle.setGravity(Gravity.CENTER);
        middle.setPadding(ui.dp(32), ui.dp(32), ui.dp(32), ui.dp(32));
        TextView top = ui.text(big, 21, Ui.TEXT, ui.bold);
        top.setGravity(Gravity.CENTER);
        middle.addView(top);
        TextView under = ui.text(small, 14, Ui.MUTED, ui.regular);
        under.setGravity(Gravity.CENTER);
        middle.addView(under, Ui.wide(ui.dp(10)));
        root.addView(middle, new FrameLayout.LayoutParams(-1, -1));
        return middle;
    }

    private void waiting() {
        LinearLayout middle = (LinearLayout) root.getChildAt(0);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(-2, -2);
        params.topMargin = ui.dp(22);
        middle.addView(new Dots(this), params);
    }

    // ---- Signing in, and the PCs ----

    private void showNetwork() {
        JSONObject net = Tailnet.state();
        String state = Peer.direct != null ? "running" : net.optString("state", "starting");
        String key = net.toString();
        if (key.equals(shown)) return;
        shown = key;
        if (state.equals("running")) {
            screen = Screen.PCS;
            LinearLayout bar = header("Your PCs", net.optString("user", "Tailscale"), false);
            if (Peer.direct == null) {
                TextView out = ui.text("Sign out", 13, Ui.MUTED, ui.medium);
                out.setPadding(ui.dp(10), ui.dp(10), ui.dp(8), ui.dp(10));
                out.setOnClickListener(v -> confirmSignOut());
                bar.addView(out);
            }
            LinearLayout inside = page(bar);
            int found = 0;
            JSONArray peers = net.optJSONArray("peers");
            for (int i = 0; peers != null && i < peers.length(); i++) {
                JSONObject peer = peers.optJSONObject(i);
                String dns = peer.optString("dns");
                // The PC app names its PCs this way.
                if (!dns.startsWith("t3native-")) continue;
                String name = dns.substring(9).split("\\.")[0];
                found++;
                pcRow(inside, name, peer.optBoolean("online"), v -> choose(peer.optString("ip"), name));
            }
            if (Peer.direct != null) {
                found++;
                pcRow(inside, "test-pc", true, v -> choose("test", "test-pc"));
            }
            if (found == 0) {
                TextView none = ui.text("No PCs yet. On your PC, open T3 Code Native, go to T3 Connect, "
                        + "turn it on and sign in to the same account.", 14, Ui.MUTED, ui.regular);
                none.setPadding(ui.dp(6), ui.dp(16), ui.dp(6), 0);
                inside.addView(none);
            }
            return;
        }
        screen = Screen.SIGN_IN;
        LinearLayout middle = message("T3 Native Connect", state.equals("needs-login")
                ? "Sign in with the same Tailscale account as your PC."
                : state.equals("error") ? net.optString("error") : "Starting\u2026");
        String link = net.optString("authUrl");
        if (state.equals("needs-login") && !link.isEmpty()) {
            middle.addView(ui.button("Sign in with Tailscale", true, v -> startActivity(
                    new Intent(Intent.ACTION_VIEW, Uri.parse(link)))), Ui.wide(ui.dp(28)));
        } else if (state.equals("error")) {
            middle.addView(ui.button("Try again", true, v -> Tailnet.start(this)), Ui.wide(ui.dp(28)));
        } else {
            waiting();
        }
    }

    private void pcRow(LinearLayout into, String name, boolean online, View.OnClickListener tap) {
        LinearLayout card = ui.row();
        card.setBackground(ui.press(Ui.CARD, Ui.BORDER, 16));
        card.setPadding(ui.dp(16), ui.dp(16), ui.dp(16), ui.dp(16));
        View dot = new View(this);
        dot.setBackground(ui.box(online ? Ui.SUCCESS : Ui.DIM, 0, 5));
        card.addView(dot, new LinearLayout.LayoutParams(ui.dp(9), ui.dp(9)));
        LinearLayout words = ui.column();
        words.setPadding(ui.dp(14), 0, 0, 0);
        words.addView(ui.line(name, 16, Ui.TEXT, ui.bold));
        words.addView(ui.line(online ? "Online" : "Looks offline", 12.5f, Ui.MUTED, ui.regular),
                Ui.wide(ui.dp(4)));
        card.addView(words, Ui.fill());
        card.setOnClickListener(tap);
        into.addView(card, Ui.wide(ui.dp(10)));
    }

    private void confirmSignOut() {
        new AlertDialog.Builder(this)
                .setTitle("Sign out?")
                .setMessage("This phone leaves your Tailscale account.")
                .setPositiveButton("Sign out", (d, w) -> {
                    saved.edit().clear().apply();
                    WatchService.stop(this);
                    store.clear();
                    library = new JSONObject();
                    pc = null;
                    network.execute(() -> {
                        Peer.forget();
                        Tailnet.signOut();
                        handler.post(() -> {
                            Tailnet.start(this);
                            show(Screen.SIGN_IN);
                        });
                    });
                })
                .setNegativeButton("Cancel", null)
                .show();
    }

    private void choose(String address, String name) {
        if (!address.equals(pc)) library = new JSONObject();
        pc = address;
        pcName = name;
        // A PC this phone is already allowed on opens straight away.
        if (address.equals(saved.getString("pc", null))) openChats();
        else show(Screen.PAIRING);
    }

    private void pair() {
        poll("POST", "/peer/request", json(), 1500, reply -> {
            String status = reply.optString("status");
            if (status.equals("allowed")) {
                saved.edit().putString("pc", pc).putString("pcName", pcName).apply();
                watchForReplies();
                openChats();
            } else if (status.equals("denied")) {
                message("The PC said no", "Go back and try again in a minute.");
            }
        }, failed -> {
            message("Reaching " + pcName, failed.optString("error"));
            waiting();
        });
    }

    // ---- A PC's chats ----

    private void openChats() {
        run = "";
        draft = "";
        input = null;
        show(Screen.CHATS);
    }

    private void buildChats() {
        if (library.length() == 0) {
            JSONObject kept = store.read("library_" + pc);
            if (kept != null) library = kept;
        }
        LinearLayout all = ui.column();
        LinearLayout bar = header(pcName, "Connecting\u2026", true);
        ImageView bell = ui.iconButton(Icon.Kind.BELL, notifying() ? Ui.ACCENT : Ui.DIM, 0, 42,
                "Notifications", null);
        bell.setOnClickListener(v -> {
            boolean on = !notifying();
            saved.edit().putBoolean("notify", on).apply();
            bell.setImageDrawable(new Icon(Icon.Kind.BELL, on ? Ui.ACCENT : Ui.DIM, ui.dp(22)));
            if (on) {
                saved.edit().remove("awake").apply();  // Ask about the battery again.
                watchForReplies();
            } else {
                WatchService.stop(this);
            }
            toast(on ? "Notifications on" : "Notifications off");
        });
        bar.addView(bell);
        all.addView(bar);

        LinearLayout find = ui.row();
        find.setBackground(ui.box(Ui.CARD, Ui.BORDER, 14));
        find.setPadding(ui.dp(14), 0, ui.dp(8), 0);
        ImageView glass = new ImageView(this);
        glass.setImageDrawable(new Icon(Icon.Kind.SEARCH, Ui.DIM, ui.dp(18)));
        find.addView(glass);
        EditText query = new EditText(this);
        query.setHint("Search chats");
        query.setHintTextColor(Ui.DIM);
        query.setTextColor(Ui.TEXT);
        query.setTextSize(15);
        query.setTypeface(ui.regular);
        query.setSingleLine();
        query.setBackground(null);
        query.setText(search);
        query.setPadding(ui.dp(10), ui.dp(12), 0, ui.dp(12));
        query.addTextChangedListener(new TextWatcher() {
            @Override public void beforeTextChanged(CharSequence s, int a, int b, int c) {}
            @Override public void onTextChanged(CharSequence s, int a, int b, int c) {}
            @Override public void afterTextChanged(Editable s) {
                search = s.toString();
                fillChats();
            }
        });
        find.addView(query, Ui.fill());
        LinearLayout.LayoutParams around = Ui.wide(0);
        around.setMargins(ui.dp(14), 0, ui.dp(14), ui.dp(4));
        all.addView(find, around);

        ScrollView view = new ScrollView(this);
        list = ui.column();
        list.setPadding(ui.dp(8), 0, ui.dp(8), ui.dp(96));
        view.addView(list);
        all.addView(view, new LinearLayout.LayoutParams(-1, 0, 1));
        root.addView(all);

        LinearLayout add = ui.row();
        add.setBackground(ui.press(Ui.ACCENT, 0, 28));
        add.setPadding(ui.dp(18), 0, ui.dp(22), 0);
        add.setElevation(ui.dp(6));
        ImageView plus = new ImageView(this);
        plus.setImageDrawable(new Icon(Icon.Kind.PLUS, Ui.TEXT, ui.dp(20)));
        add.addView(plus);
        TextView label = ui.text("New chat", 15, Ui.TEXT, ui.bold);
        label.setPadding(ui.dp(8), 0, 0, 0);
        add.addView(label);
        add.setOnClickListener(v -> openNew());
        FrameLayout.LayoutParams corner =
                new FrameLayout.LayoutParams(-2, ui.dp(54), Gravity.BOTTOM | Gravity.END);
        corner.setMargins(0, 0, ui.dp(18), ui.dp(18));
        root.addView(add, corner);
        fillChats();
        loadOptions();
    }

    private void loadOptions() {
        JSONObject kept = store.read("options_" + pc);
        if (kept != null) options = kept;
        final String of = pc;
        ask("GET", "/peer/options", null, reply -> {
            if (!reply.has("models")) return;
            options = reply;
            store.write("options_" + of, reply);
        }, null);
    }

    private void loadLibrary() {
        String known = library.optString("have");
        poll(known.isEmpty() ? "GET" : "POST", "/peer/library",
                known.isEmpty() ? null : json("have", known), 2500, reply -> {
            status.setText("Connected");
            status.setTextColor(Ui.SUCCESS);
            if (reply.optBoolean("same")) return;
            library = reply;
            store.write("library_" + pc, reply);
            fillChats();
        }, failed -> {
            status.setText("Can't reach the PC. Retrying\u2026");
            status.setTextColor(Ui.WARNING);
        });
    }

    private static String folder(String path) {
        String[] parts = path.split("[\\\\/]+");
        return parts.length == 0 ? path : parts[parts.length - 1];
    }

    private static String agentName(String id) {
        switch (id) {
            case "claude":
            case "claude-app": return "Claude Code";
            case "codex": return "Codex";
            case "opencode": return "OpenCode";
            case "antigravity": return "Antigravity";
            default: return id.equals("t3code") ? "T3 Code" : "Kilo";
        }
    }

    private static String ago(long then) {
        if (then <= 0) return "";
        long seconds = Math.max(0, System.currentTimeMillis() - then) / 1000;
        if (seconds < 60) return "now";
        if (seconds < 3600) return seconds / 60 + "m";
        if (seconds < 86400) return seconds / 3600 + "h";
        return seconds / 86400 + "d";
    }

    private JSONObject runOf(String key) {
        JSONArray running = library.optJSONArray("running");
        for (int i = 0; running != null && i < running.length(); i++) {
            JSONObject one = running.optJSONObject(i);
            if (one.optString("thread").equals(key)) return one;
        }
        return null;
    }

    private boolean wanted(String text) {
        return search.isEmpty()
                || text.toLowerCase(Locale.ROOT).contains(search.trim().toLowerCase(Locale.ROOT));
    }

    private void section(String name) {
        TextView label = ui.text(name, 12.5f, Ui.DIM, ui.bold);
        label.setPadding(ui.dp(10), ui.dp(16), 0, ui.dp(6));
        list.addView(label);
    }

    private void chatRow(String name, String under, String mark, int color, View.OnClickListener tap) {
        LinearLayout row = ui.row();
        row.setBackground(ui.press(Ui.BACKGROUND, 0, 12));
        row.setPadding(ui.dp(10), ui.dp(11), ui.dp(10), ui.dp(11));
        LinearLayout words = ui.column();
        words.addView(ui.line(name, 15.5f, Ui.TEXT, ui.medium));
        words.addView(ui.line(under, 12.5f, Ui.DIM, ui.regular), Ui.wide(ui.dp(5)));
        row.addView(words, Ui.fill());
        if (!mark.isEmpty()) {
            TextView chip = ui.text(mark, 11.5f, color, ui.bold);
            chip.setBackground(ui.box(color & 0x00FFFFFF | 0x22000000, 0, 10));
            chip.setPadding(ui.dp(9), ui.dp(5), ui.dp(9), ui.dp(5));
            LinearLayout.LayoutParams gap = new LinearLayout.LayoutParams(-2, -2);
            gap.leftMargin = ui.dp(10);
            row.addView(chip, gap);
        }
        row.setOnClickListener(tap);
        list.addView(row, Ui.wide(ui.dp(1)));
    }

    private void fillChats() {
        if (list == null) return;
        list.removeAllViews();
        if (library.length() == 0) {
            for (int i = 0; i < 6; i++) {  // Where the chats will be.
                View bone = new View(this);
                bone.setBackground(ui.box(Ui.CARD, 0, 12));
                bone.setAlpha(1 - i * 0.13f);
                LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(-1, ui.dp(54));
                params.setMargins(ui.dp(6), ui.dp(12), ui.dp(6), 0);
                list.addView(bone, params);
            }
            return;
        }
        JSONArray sessions = library.optJSONArray("sessions");
        List<String> open = new ArrayList<>();
        boolean titled = false;
        for (int i = 0; sessions != null && i < sessions.length(); i++) {
            JSONObject session = sessions.optJSONObject(i);
            open.add(session.optString("id"));
            String state = session.optString("status"), cwd = session.optString("cwd");
            String name = session.optString("name").isEmpty() ? folder(cwd) : session.optString("name");
            if (!wanted(name + " " + folder(cwd))) continue;
            if (!titled) section("Open on your PC");
            titled = true;
            boolean waits = state.equals("waiting"), busy = state.equals("busy");
            chatRow(name, folder(cwd) + "  \u00b7  Terminal",
                    waits ? "Needs you" : busy ? "Working" : "Open",
                    waits ? Ui.WARNING : busy ? Ui.ACCENT : Ui.SUCCESS,
                    v -> openChat("claude", session.optString("id"), name, cwd, true));
        }
        JSONArray threads = library.optJSONArray("threads");
        titled = false;
        for (int i = 0, count = 0; threads != null && i < threads.length() && count < 60; i++) {
            JSONObject thread = threads.optJSONObject(i);
            String id = thread.optString("id"), from = thread.optString("source");
            String name = thread.optString("title"), path = thread.optString("project");
            if (open.contains(id) || !wanted(name + " " + folder(path))) continue;
            if (!titled) section("Recent");
            titled = true;
            count++;
            JSONObject going = runOf(from + id);
            boolean needs = going != null && going.optBoolean("asking");
            String age = ago(thread.optLong("updated"));
            chatRow(name, folder(path) + "  \u00b7  " + agentName(from)
                            + (age.isEmpty() ? "" : "  \u00b7  " + age),
                    going == null ? "" : needs ? "Approval" : "Working",
                    needs ? Ui.WARNING : Ui.ACCENT,
                    v -> openChat(from, id, name, path, false));
        }
        if (list.getChildCount() == 0) {
            TextView none = ui.text(search.isEmpty() ? "No chats on that PC yet." : "No chat matches.",
                    14, Ui.MUTED, ui.regular);
            none.setPadding(ui.dp(10), ui.dp(20), 0, 0);
            list.addView(none);
        }
    }

    // ---- One chat ----

    private String chatKey() {
        return "chat_" + source + "_" + chatId;
    }

    private void openChat(String from, String id, String name, String path, boolean terminal) {
        source = from;
        chatId = id;
        title = name;
        project = path;
        inTerminal = terminal;
        have = "";
        sending = false;
        more = false;
        loaded = false;
        terminalStatus = terminalText = terminalDoing = "";
        limit = PAGE;
        history = new JSONArray();
        events.clear();
        asks.clear();
        opened.clear();
        photos.clear();
        if (options.length() == 0) {
            JSONObject known = store.read("options_" + pc);
            if (known != null) options = known;
        }
        JSONObject going = runOf(from + id);
        run = going == null ? "" : going.optString("run");
        prompt = going == null ? "" : going.optString("prompt");
        // What was here last time shows at once.
        JSONObject kept = id.isEmpty() ? null : store.read(chatKey());
        if (kept != null) {
            history = kept.optJSONArray("messages");
            if (history == null) history = new JSONArray();
            have = kept.optString("have");
            more = kept.optBoolean("more");
            loaded = true;
        }
        draft = "";
        input = null;
        show(Screen.CHAT);
        if (!run.isEmpty()) loadHistory();  // What came before the reply that is streaming.
    }

    private void buildChat() {
        LinearLayout all = ui.column();
        all.addView(header(title, folder(project) + (inTerminal ? "  \u00b7  in a terminal on " : "  \u00b7  ")
                + pcName, true));
        View rule = new View(this);
        rule.setBackgroundColor(Ui.BORDER);
        all.addView(rule, new LinearLayout.LayoutParams(-1, Math.max(1, ui.dp(1) / 2)));
        scroll = new ScrollView(this);
        messages = ui.column();
        messages.setPadding(ui.dp(16), ui.dp(4), ui.dp(16), ui.dp(16));
        scroll.addView(messages);
        all.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
        // The newest stays in view when the keyboard or an approval card takes room.
        scroll.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {
            if (b - t < ob - ot) toEnd();
        });
        below = ui.column();
        below.setPadding(ui.dp(10), 0, ui.dp(10), 0);
        all.addView(below);
        suggest = ui.column();
        suggest.setPadding(ui.dp(10), 0, ui.dp(10), 0);
        all.addView(suggest);

        LinearLayout composer = ui.column();
        composer.setBackground(ui.box(Ui.CARD, Ui.BORDER, 24));
        composer.setPadding(ui.dp(14), ui.dp(4), ui.dp(8), ui.dp(8));
        strip = ui.row();
        composer.addView(scrolled(strip));
        input = field(inTerminal ? "Type into the terminal" : "Ask anything");
        input.setText(draft);
        suggesting(input);
        composer.addView(input);
        LinearLayout under = ui.row();
        under.addView(choices(agentOf(source), inTerminal), Ui.fill());
        action = ui.iconButton(Icon.Kind.SEND, Ui.TEXT, Ui.ACCENT, 40, "Send", v -> sendOrStop());
        under.addView(action);
        composer.addView(under, Ui.wide(ui.dp(2)));
        LinearLayout.LayoutParams around = Ui.wide(ui.dp(8));
        around.setMargins(ui.dp(10), ui.dp(8), ui.dp(10), ui.dp(10));
        all.addView(composer, around);
        root.addView(all);
        draw();
        drawPhotos();
        toEnd();
    }

    private HorizontalScrollView scrolled(View inside) {
        HorizontalScrollView view = new HorizontalScrollView(this);
        view.setHorizontalScrollBarEnabled(false);
        view.addView(inside);
        return view;
    }

    // ---- What goes with a message: pictures and choices ----

    private static String agentOf(String from) {
        return from.equals("codex") || from.equals("opencode") || from.equals("antigravity")
                ? from : "claude";
    }

    private JSONArray modelsOf(String agent) {
        JSONObject models = options.optJSONObject("models");
        JSONArray list = models == null ? null : models.optJSONArray(agent);
        return list == null ? new JSONArray() : list;
    }

    private String modelName(String agent) {
        String id = saved.getString("model_" + agent, "");
        JSONArray list = modelsOf(agent);
        for (int i = 0; i < list.length(); i++) {
            JSONObject one = list.optJSONObject(i);
            if (one.optString("id").equals(id)) return one.optString("name");
        }
        return "Default model";
    }

    private TextView chip(String words, boolean arrow) {
        TextView chip = ui.line(words, 12.5f, Ui.MUTED, ui.medium);
        chip.setBackground(ui.press(Ui.RAISED, 0, 14));
        chip.setPadding(ui.dp(12), ui.dp(7), ui.dp(arrow ? 10 : 12), ui.dp(7));
        if (arrow) {
            Icon down = new Icon(Icon.Kind.CHEVRON, Ui.MUTED, ui.dp(14));
            down.setBounds(0, 0, ui.dp(14), ui.dp(14));
            chip.setCompoundDrawablePadding(ui.dp(4));
            chip.setCompoundDrawables(null, null, down, null);
        }
        return chip;
    }

    private static final String[] EFFORTS = {"", "low", "medium", "high", "xhigh", "max"};
    private static final String[] EFFORT_NAMES =
            {"Default effort", "Low", "Medium", "High", "Extra high", "Max"};

    /** The row under the message box. A terminal session is told by typing its commands. */
    private View choices(String agent, boolean terminal) {
        LinearLayout row = ui.row();
        LinearLayout.LayoutParams gap = new LinearLayout.LayoutParams(-2, -2);
        gap.rightMargin = ui.dp(6);
        ImageView picture = ui.iconButton(Icon.Kind.PHOTO, Ui.MUTED, Ui.RAISED, 34, "Add photos",
                v -> pickPhotos());
        row.addView(picture, new LinearLayout.LayoutParams(ui.dp(34), ui.dp(34)));
        ((LinearLayout.LayoutParams) picture.getLayoutParams()).rightMargin = ui.dp(6);

        TextView model = chip(terminal ? "Model" : modelName(agent), true);
        model.setOnClickListener(v -> {
            JSONArray list = modelsOf(agent);
            if (list.length() == 0) {
                toast("Still asking the PC for its models. Try again in a moment.");
                loadOptions();
                return;
            }
            int first = terminal ? 0 : 1;  // "Default" can't be typed into a terminal.
            String[] names = new String[list.length() + first];
            if (first == 1) names[0] = "Default model";
            for (int i = 0; i < list.length(); i++) names[i + first] = list.optJSONObject(i).optString("name");
            new AlertDialog.Builder(this).setTitle("Model").setItems(names, (d, which) -> {
                String id = which < first ? "" : list.optJSONObject(which - first).optString("id");
                if (terminal) {
                    command("/model " + id);
                } else {
                    saved.edit().putString("model_" + agent, id).apply();
                    model.setText(modelName(agent));
                }
            }).show();
        });
        row.addView(model, new LinearLayout.LayoutParams(gap));

        if (agent.equals("claude") || agent.equals("codex")) {
            int now = 0;
            for (int i = 0; i < EFFORTS.length; i++)
                if (EFFORTS[i].equals(saved.getString("effort_" + agent, ""))) now = i;
            TextView effort = chip(terminal ? "Effort" : EFFORT_NAMES[now], true);
            effort.setOnClickListener(v -> {
                int first = terminal ? 1 : 0;
                String[] names = java.util.Arrays.copyOfRange(EFFORT_NAMES, first, EFFORTS.length);
                new AlertDialog.Builder(this).setTitle("Reasoning effort").setItems(names, (d, which) -> {
                    if (terminal) {
                        command("/effort " + EFFORTS[which + first]);
                    } else {
                        saved.edit().putString("effort_" + agent, EFFORTS[which]).apply();
                        effort.setText(EFFORT_NAMES[which]);
                    }
                }).show();
            });
            row.addView(effort, new LinearLayout.LayoutParams(gap));
        }
        if (!terminal) {
            TextView plan = chip(saved.getBoolean("plan", false) ? "Plan" : "Build", false);
            plan.setTextColor(saved.getBoolean("plan", false) ? 0xFF6E95FF : Ui.MUTED);
            plan.setOnClickListener(v -> {
                boolean on = !saved.getBoolean("plan", false);
                saved.edit().putBoolean("plan", on).apply();
                plan.setText(on ? "Plan" : "Build");
                plan.setTextColor(on ? 0xFF6E95FF : Ui.MUTED);
            });
            row.addView(plan, new LinearLayout.LayoutParams(gap));
            row.addView(accessChip(), new LinearLayout.LayoutParams(gap));
        }
        return scrolled(row);
    }

    /** Types a command such as /model into the terminal session. */
    private void command(String words) {
        ask("POST", "/peer/type", json("id", chatId, "text", words),
                reply -> toast("Typed " + words + " on the PC"),
                failed -> toast(failed.optString("error")));
    }

    private void pickPhotos() {
        Intent pick = new Intent(Intent.ACTION_GET_CONTENT)
                .setType("image/*")
                .addCategory(Intent.CATEGORY_OPENABLE)
                .putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        try {
            startActivityForResult(Intent.createChooser(pick, "Add photos"), PICK);
        } catch (RuntimeException e) {
            toast("This phone has no app to pick photos with.");
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK || result != RESULT_OK || data == null) return;
        List<Uri> picked = new ArrayList<>();
        ClipData many = data.getClipData();
        if (many != null) {
            for (int i = 0; i < many.getItemCount(); i++) picked.add(many.getItemAt(i).getUri());
        } else if (data.getData() != null) {
            picked.add(data.getData());
        }
        for (Uri one : picked) {
            if (photos.size() >= MOST_PHOTOS) break;
            upload(one);
        }
        drawPhotos();
    }

    /** Shrinks a picture to what the agent can use and sends it to the PC. */
    private void upload(Uri from) {
        final Photo photo = new Photo();
        final String to = pc;
        photos.add(photo);
        network.execute(() -> {
            try {
                Bitmap full = ImageDecoder.decodeBitmap(
                        ImageDecoder.createSource(getContentResolver(), from), (decoder, info, source) -> {
                            decoder.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE);
                            int side = Math.max(info.getSize().getWidth(), info.getSize().getHeight());
                            if (side > 2000) decoder.setTargetSize(
                                    Math.max(1, info.getSize().getWidth() * 2000 / side),
                                    Math.max(1, info.getSize().getHeight() * 2000 / side));
                        });
                int small = ui.dp(54), side = Math.min(full.getWidth(), full.getHeight());
                Bitmap thumb = Bitmap.createScaledBitmap(Bitmap.createBitmap(full,
                        (full.getWidth() - side) / 2, (full.getHeight() - side) / 2, side, side),
                        small, small, true);
                handler.post(() -> {
                    photo.thumb = thumb;
                    drawPhotos();
                });
                ByteArrayOutputStream jpeg = new ByteArrayOutputStream();
                full.compress(Bitmap.CompressFormat.JPEG, 88, jpeg);
                JSONObject reply = Peer.call(to, "POST", "/peer/upload",
                        json("data", Base64.encodeToString(jpeg.toByteArray(), Base64.NO_WRAP)));
                String path = reply.optString("path");
                if (path.isEmpty()) throw new java.io.IOException(
                        reply.optString("error", "Update T3 Code Native on the PC to send photos."));
                handler.post(() -> {
                    photo.path = path;
                    drawPhotos();
                });
            } catch (Exception e) {
                handler.post(() -> {
                    photos.remove(photo);
                    drawPhotos();
                    toast("Couldn't send that photo. " + e.getMessage());
                });
            }
        });
    }

    private void drawPhotos() {
        if (strip == null) return;
        strip.removeAllViews();
        strip.setPadding(0, photos.isEmpty() ? 0 : ui.dp(8), 0, 0);
        for (Photo photo : photos) {
            ImageView view = new ImageView(this);
            view.setBackground(ui.box(Ui.RAISED, 0, 10));
            view.setClipToOutline(true);
            if (photo.thumb != null) view.setImageBitmap(photo.thumb);
            view.setAlpha(photo.path == null ? 0.4f : 1f);  // Faint while it is on its way.
            view.setContentDescription("Photo. Tap to remove.");
            view.setOnClickListener(v -> {
                photos.remove(photo);
                drawPhotos();
            });
            LinearLayout.LayoutParams size = new LinearLayout.LayoutParams(ui.dp(54), ui.dp(54));
            size.rightMargin = ui.dp(8);
            strip.addView(view, size);
        }
    }

    /** The uploaded files' paths, or null while one is still on its way. */
    private JSONArray attachments() {
        JSONArray out = new JSONArray();
        for (Photo photo : photos) {
            if (photo.path == null) return null;
            out.put(photo.path);
        }
        return out;
    }

    /** Offers files after @, and commands and skills after / or $. */
    private void suggesting(EditText field) {
        field.addTextChangedListener(new TextWatcher() {
            @Override public void beforeTextChanged(CharSequence s, int a, int b, int c) {}
            @Override public void onTextChanged(CharSequence s, int a, int b, int c) {}
            @Override public void afterTextChanged(Editable s) {
                offer(field);
            }
        });
    }

    private void offer(EditText field) {
        if (suggest == null) return;
        suggest.removeAllViews();
        String text = field.getText().toString();
        int from = Math.max(text.lastIndexOf(' '), text.lastIndexOf('\n')) + 1;
        String word = text.substring(from);
        if (word.isEmpty() || "@/$".indexOf(word.charAt(0)) < 0) return;
        if (word.charAt(0) == '/' && from != 0) return;  // A command starts the message.
        String agent = agentOf(screen == Screen.NEW ? newAgent : source);
        String where = screen == Screen.NEW ? newProject : project;
        String key = agent + where;
        if (!key.equals(completionsFor)) {
            completionsFor = key;
            completions = null;
            ask("POST", "/peer/complete", json("project", where, "provider", agent), reply -> {
                if (!key.equals(completionsFor)) return;
                completions = reply;
                offer(field);
            }, failed -> completionsFor = "");
            return;
        }
        if (completions == null) return;
        boolean file = word.charAt(0) == '@';
        JSONArray list = completions.optJSONArray(file ? "files" : "commands");
        String typed = word.substring(1).toLowerCase(Locale.ROOT);
        LinearLayout card = ui.column();
        card.setBackground(ui.box(Ui.CARD, Ui.BORDER, 14));
        for (int i = 0; list != null && i < list.length() && card.getChildCount() < 5; i++) {
            JSONObject command = file ? null : list.optJSONObject(i);
            String name = file ? list.optString(i) : command.optString("name");
            if (!name.toLowerCase(Locale.ROOT).contains(typed)) continue;
            if (word.charAt(0) == '$' && !command.optBoolean("skill")) continue;
            String insert = (file ? "@" : agent.equals("codex") && command.optBoolean("skill") ? "$" : "/")
                    + name;
            TextView row = ui.line(insert, 13.5f, Ui.TEXT, ui.regular);
            row.setBackground(ui.press(Ui.CARD, 0, 14));
            row.setPadding(ui.dp(14), ui.dp(10), ui.dp(14), ui.dp(10));
            row.setOnClickListener(v -> {
                field.setText(text.substring(0, from) + insert + " ");
                field.setSelection(field.getText().length());
            });
            card.addView(row);
        }
        if (card.getChildCount() > 0) suggest.addView(card);
    }

    /** Shows the newest. Not fullScroll, which also takes the typing focus into a message. */
    private void toEnd() {
        final ScrollView view = scroll;
        view.post(() -> view.scrollTo(0, view.getChildAt(0).getHeight()));
    }

    private EditText field(String hint) {
        EditText field = new EditText(this);
        field.setHint(hint);
        field.setHintTextColor(Ui.DIM);
        field.setTextColor(Ui.TEXT);
        field.setTextSize(16);
        field.setTypeface(ui.regular);
        field.setBackground(null);
        field.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE
                | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
        field.setMaxLines(6);
        field.setPadding(ui.dp(2), ui.dp(10), ui.dp(2), ui.dp(8));
        return field;
    }

    /** What the agent may do without asking, for the messages sent from here. */
    private TextView accessChip() {
        TextView chip = ui.text(ACCESS[saved.getInt("access", 0)], 12.5f, Ui.MUTED, ui.medium);
        chip.setBackground(ui.press(Ui.RAISED, 0, 14));
        chip.setPadding(ui.dp(12), ui.dp(7), ui.dp(10), ui.dp(7));
        chip.setCompoundDrawablePadding(ui.dp(4));
        Icon arrow = new Icon(Icon.Kind.CHEVRON, Ui.MUTED, ui.dp(14));
        arrow.setBounds(0, 0, ui.dp(14), ui.dp(14));
        chip.setCompoundDrawables(null, null, arrow, null);
        chip.setOnClickListener(v -> new AlertDialog.Builder(this)
                .setTitle("What may it do on your PC?")
                .setItems(new String[] {
                        "Restricted: asks before commands and edits",
                        "Edit files: changes files, asks before commands",
                        "Full access: never asks"}, (d, which) -> {
                    saved.edit().putInt("access", which).apply();
                    chip.setText(ACCESS[which]);
                })
                .show());
        return chip;
    }

    private JSONObject wantedMessages() {
        return json("source", source, "id", chatId, "have", have, "limit", limit,
                "screen", inTerminal);
    }

    private void tookMessages(JSONObject reply) {
        boolean first = !loaded;
        loaded = true;
        JSONObject seen = reply.optJSONObject("screen");
        String status = reply.optString("status"),
                text = seen == null ? "" : seen.optString("text"),
                doing = seen == null ? "" : seen.optString("activity");
        boolean moved = !status.equals(terminalStatus) || !text.equals(terminalText)
                || !doing.equals(terminalDoing);
        terminalStatus = status;
        terminalText = text;
        terminalDoing = doing;
        if (reply.optBoolean("same")) {
            if (first || moved) draw();
            return;
        }
        have = reply.optString("have");
        history = reply.optJSONArray("messages");
        if (history == null) history = new JSONArray();
        more = reply.optBoolean("more");
        reply.remove("screen");
        reply.remove("status");
        if (limit == PAGE) store.write(chatKey(), reply);
        draw();
    }

    private void loadHistory() {
        if (chatId.isEmpty()) return;
        ask("POST", "/peer/messages", wantedMessages(), this::tookMessages, null);
    }

    private void loadMessages() {
        if (chatId.isEmpty()) return;
        // Quickly while a terminal is working, so its words arrive as they are written.
        int pause = inTerminal && terminalStatus.equals("busy") ? 600 : 2000;
        poll("POST", "/peer/messages", wantedMessages(), pause, this::tookMessages, failed -> {
            // The next round tries again; say so only when there is nothing to show.
            if (!loaded && messages.getChildCount() <= 1) {
                messages.removeAllViews();
                messages.addView(ui.text(failed.optString("error"), 14, Ui.ERROR, ui.regular));
            }
        });
    }

    private void loadEvents() {
        final String reading = run;
        final int from = events.size();
        // Held by the PC until the reply says something, so words arrive as they are written.
        poll("POST", "/peer/events", json("run", reading, "from", from, "wait", 12000), 300, reply -> {
            if (!reading.equals(run) || from != events.size()) return;
            JSONArray fresh = reply.optJSONArray("events");
            for (int i = 0; fresh != null && i < fresh.length(); i++) {
                JSONObject one = fresh.optJSONObject(i);
                events.add(one);
                String type = one.optString("type");
                if (type.equals("ask")) {
                    asks.add(one);
                } else if (type.equals("answered")) {
                    asks.removeIf(a -> a.optString("id").equals(one.optString("id")));
                } else if (type.equals("session") && chatId.isEmpty()) {
                    source = newAgent;  // Now the new chat has its real id.
                    chatId = one.optString("id");
                    WatchService.looking = source + chatId;
                }
            }
            if (reply.optBoolean("done")) finishReply();
            if (fresh != null && fresh.length() > 0 || reply.optBoolean("done")) draw();
        }, failed -> {
            if (failed.optString("error").equals("That reply is gone.")) {
                run = "";
                events.clear();
                have = "";
                draw();
            }
        });
    }

    // The reply is over: its words stay on screen until the history has them.
    private void finishReply() {
        history = conversation();
        events.clear();
        asks.clear();
        run = "";
        prompt = "";
        have = "";
    }

    private static JSONObject line(String role, String text) {
        return json("role", role, "text", text);
    }

    /** What the chat shows: the history, then what the streaming reply has said so far. */
    private JSONArray conversation() {
        JSONArray out = new JSONArray();
        int keep = history.length();
        if (!run.isEmpty() && !prompt.isEmpty()) {
            // The history may already hold the start of this reply; the events have all of it.
            for (int i = history.length() - 1; i >= 0; i--) {
                JSONObject one = history.optJSONObject(i);
                if (one.optString("role").equals("user") && one.optString("text").endsWith(prompt)) {
                    keep = i;
                    break;
                }
            }
        }
        for (int i = 0; i < keep; i++) out.put(history.optJSONObject(i));
        if (!prompt.isEmpty() && (!run.isEmpty() || sending)) out.put(line("user", prompt));
        StringBuilder text = new StringBuilder();
        boolean broke = false;
        for (JSONObject event : events) {
            String type = event.optString("type"), words = event.optString("text");
            if (type.equals("text")) {
                if (broke && text.length() > 0) {
                    out.put(line("assistant", text.toString()));
                    text.setLength(0);
                }
                broke = false;
                text.append(words);
            } else if (type.equals("break")) {
                broke = true;
            } else if (type.equals("tool") || type.equals("error")) {
                if (text.length() > 0) out.put(line("assistant", text.toString()));
                text.setLength(0);
                out.put(line(type, words));
            }
        }
        if (text.length() > 0) out.put(line("assistant", text.toString()));
        return out;
    }

    /** One thing in the chat. The key says when its view has to be made again. */
    private static final class Item {
        final String key, role, text;
        final List<String> steps;

        Item(String role, String text, List<String> steps, String key) {
            this.role = role;
            this.text = text;
            this.steps = steps;
            this.key = key;
        }
    }

    private List<Item> items() {
        List<Item> out = new ArrayList<>();
        if (more) out.add(new Item("earlier", "", null, "earlier"));
        JSONArray all = conversation();
        List<String> steps = new ArrayList<>();
        for (int i = 0; i <= all.length(); i++) {
            JSONObject one = i < all.length() ? all.optJSONObject(i) : null;
            String role = one == null ? "" : one.optString("role");
            if (role.equals("tool") || role.equals("agent")) {
                steps.add(one.optString("text"));
                continue;
            }
            if (!steps.isEmpty()) {
                String group = "g" + out.size();
                out.add(new Item("steps", group, steps,
                        group + opened.contains(group) + steps));
                steps = new ArrayList<>();
            }
            if (one != null)
                out.add(new Item(role, one.optString("text"), null, role + one.optString("text")));
        }
        if (!terminalText.isEmpty() && !written(terminalText))
            out.add(new Item("assistant", terminalText, null, "assistant" + terminalText));
        if (!terminalDoing.isEmpty())
            out.add(new Item("doing", terminalDoing, null, "doing" + terminalDoing));
        if (!run.isEmpty() && asks.isEmpty() || inTerminal && terminalStatus.equals("busy"))
            out.add(new Item("typing", "", null, "typing"));
        if (out.isEmpty()) {
            out.add(loaded || chatId.isEmpty() ? new Item("none", "", null, "none")
                    : new Item("loading", "", null, "loading"));
        }
        return out;
    }

    /** Whether the history already holds what the screen shows, markup and wrapping aside. */
    private boolean written(String shownText) {
        String part = plain(shownText);
        if (part.length() > 60) part = part.substring(0, 60);
        for (int i = history.length() - 1; i >= 0 && i >= history.length() - 8; i--) {
            JSONObject one = history.optJSONObject(i);
            if (one.optString("role").equals("assistant") && plain(one.optString("text")).contains(part))
                return true;
        }
        return false;
    }

    private static String plain(String text) {
        return text.replaceAll("[^\\p{L}\\p{N}]", "");
    }

    private View view(Item item) {
        switch (item.role) {
            case "user": {
                int files = item.text.indexOf("\n\nAttached files:\n");
                TextView bubble = ui.text(files < 0 ? item.text : item.text.substring(0, files),
                        15.5f, Ui.TEXT, ui.regular);
                if (files >= 0) {
                    int count = item.text.substring(files + "\n\nAttached files:\n".length()).split("\n").length;
                    bubble.append("\n" + count + (count == 1 ? " file attached" : " files attached"));
                }
                bubble.setTextIsSelectable(true);
                bubble.setBackground(ui.box(Ui.RAISED, 0, 20));
                bubble.setPadding(ui.dp(15), ui.dp(11), ui.dp(15), ui.dp(11));
                LinearLayout right = ui.row();
                right.setGravity(Gravity.END);
                right.setPadding(ui.dp(44), ui.dp(8), 0, 0);
                right.addView(bubble);
                return right;
            }
            case "assistant":
                return ui.reply(item.text);
            case "steps":
                return steps(item);
            case "error": {
                TextView error = ui.text(item.text, 13, Ui.ERROR, ui.regular);
                error.setBackground(ui.box(0x1AF87171, 0, 12));
                error.setPadding(ui.dp(12), ui.dp(10), ui.dp(12), ui.dp(10));
                return error;
            }
            case "typing":
                return new Dots(this);
            case "doing":
                return ui.line(item.text, 12.5f, Ui.DIM, ui.regular);
            case "earlier": {
                TextView earlier = ui.text("Show earlier messages", 13, Ui.MUTED, ui.medium);
                earlier.setGravity(Gravity.CENTER);
                earlier.setPadding(0, ui.dp(12), 0, ui.dp(8));
                earlier.setOnClickListener(v -> {
                    limit = Math.min(600, limit * 3);
                    have = "";
                    earlier.setText("Loading\u2026");
                    loadHistory();
                });
                return earlier;
            }
            case "loading":
                return new Dots(this);
            default: {
                TextView none = ui.text("Nothing here yet.", 14, Ui.DIM, ui.regular);
                none.setGravity(Gravity.CENTER);
                none.setPadding(0, ui.dp(40), 0, 0);
                return none;
            }
        }
    }

    /** The tools used between two pieces of prose: the last few, the rest folded away. */
    private View steps(Item item) {
        LinearLayout box = ui.column();
        box.setPadding(ui.dp(2), ui.dp(2), 0, ui.dp(2));
        boolean all = opened.contains(item.text);
        int from = all ? 0 : Math.max(0, item.steps.size() - 3);
        if (item.steps.size() > 3) {
            TextView fold = ui.text(all ? "Show fewer steps" : "+ " + from + " earlier steps",
                    12.5f, Ui.MUTED, ui.medium);
            fold.setPadding(ui.dp(14), ui.dp(5), 0, ui.dp(5));
            fold.setOnClickListener(v -> {
                if (!opened.remove(item.text)) opened.add(item.text);
                draw();
            });
            box.addView(fold);
        }
        for (int i = from; i < item.steps.size(); i++) {
            LinearLayout row = ui.row();
            View dot = new View(this);
            dot.setBackground(ui.box(Ui.DIM, 0, 3));
            row.addView(dot, new LinearLayout.LayoutParams(ui.dp(5), ui.dp(5)));
            TextView step = ui.line(item.steps.get(i).replaceAll("\\s+", " "), 12.5f, Ui.DIM, ui.regular);
            step.setPadding(ui.dp(9), ui.dp(5), 0, ui.dp(5));
            row.addView(step, Ui.fill());
            box.addView(row);
        }
        return box;
    }

    /** Brings the chat up to date, keeping the views of everything that hasn't changed. */
    private void draw() {
        if (screen != Screen.CHAT || messages == null) return;
        boolean atEnd = scroll.getScrollY() + scroll.getHeight() >= messages.getHeight() - ui.dp(80);
        List<Item> items = items();
        int same = 0;
        while (same < items.size() && same < messages.getChildCount()
                && items.get(same).key.equals(messages.getChildAt(same).getTag())) same++;
        boolean changed = same < items.size() || same < messages.getChildCount();
        if (same < messages.getChildCount()) messages.removeViews(same, messages.getChildCount() - same);
        for (int i = same; i < items.size(); i++) {
            View view = view(items.get(i));
            view.setTag(items.get(i).key);
            LinearLayout.LayoutParams params = Ui.wide(ui.dp(12));
            if (items.get(i).role.equals("typing")) params.width = -2;
            messages.addView(view, params);
        }
        drawAsk();
        boolean stop = !run.isEmpty();
        action.setImageDrawable(new Icon(stop ? Icon.Kind.STOP : Icon.Kind.SEND, Ui.TEXT, ui.dp(22)));
        action.setBackground(ui.press(stop ? 0xFF2A2A2A : Ui.ACCENT, 0, 20));
        action.setContentDescription(stop ? "Stop" : "Send");
        if (changed && atEnd) toEnd();
    }

    private void drawAsk() {
        below.removeAllViews();
        if (inTerminal && terminalStatus.equals("waiting"))
            below.addView(ui.text("It is asking something in the terminal. Answer it on the PC.",
                    13, Ui.WARNING, ui.regular));
        if (asks.isEmpty()) return;
        JSONObject request = asks.get(0);
        String tool = request.optString("tool"), detail = request.optString("detail");
        boolean plan = tool.equals("ExitPlanMode");
        LinearLayout card = ui.column();
        card.setBackground(ui.box(Ui.CARD, plan ? Ui.ACCENT : Ui.WARNING, 18));
        card.setPadding(ui.dp(16), ui.dp(14), ui.dp(16), ui.dp(14));
        card.addView(ui.text(plan ? "Claude has a plan"
                : tool.equals("Bash") || tool.equals("PowerShell") ? "Run this command?"
                : "Allow " + tool + "?", 15, Ui.TEXT, ui.bold));
        if (!plan) {
            TextView what = ui.text(detail.length() > 500 ? detail.substring(0, 500) + "\u2026" : detail,
                    12, Ui.MUTED, Typeface.MONOSPACE);
            what.setMaxLines(8);
            card.addView(what, Ui.wide(ui.dp(8)));
        }
        LinearLayout buttons = ui.row();
        buttons.addView(ui.button(plan ? "Keep planning" : "Deny", false, v -> answer(request, false)),
                Ui.fill());
        LinearLayout.LayoutParams gap = Ui.fill();
        gap.leftMargin = ui.dp(10);
        buttons.addView(ui.button(plan ? "Build it" : "Allow", true, v -> answer(request, true)), gap);
        card.addView(buttons, Ui.wide(ui.dp(14)));
        below.addView(card);
    }

    private void answer(JSONObject request, boolean allow) {
        asks.remove(request);
        draw();
        ask("POST", "/peer/answer", json("run", run, "id", request.optString("id"), "allow", allow),
                reply -> { }, failed -> {
                    asks.add(0, request);
                    draw();
                    toast(failed.optString("error"));
                });
    }

    private void sendOrStop() {
        if (!run.isEmpty()) {
            ask("POST", "/peer/stop", json("run", run), reply -> { },
                    failed -> toast(failed.optString("error")));
            return;
        }
        String words = input.getText().toString().trim();
        if ((words.isEmpty() && photos.isEmpty()) || sending) return;
        JSONArray files = attachments();
        if (files == null) {
            toast("The photos are still uploading.");
            return;
        }
        sending = true;
        input.setText("");
        final List<Photo> going = new ArrayList<>(photos);
        photos.clear();
        drawPhotos();
        if (inTerminal) {
            ask("POST", "/peer/type", json("id", chatId, "text", words, "attachments", files), reply -> {
                sending = false;
                have = "";
                hideKeyboard();
                again(0);
            }, failed -> unsent(words, going, failed));
            return;
        }
        prompt = words.isEmpty() ? "Look at the attached files." : words;
        events.clear();
        draw();
        toEnd();
        ask("POST", "/peer/send", json("source", source, "id", chatId, "project", project,
                "provider", source, "prompt", words, "access", saved.getInt("access", 0),
                "attachments", files, "model", saved.getString("model_" + agentOf(source), ""),
                "effort", saved.getString("effort_" + agentOf(source), ""),
                "plan", saved.getBoolean("plan", false)), reply -> {
            sending = false;
            run = reply.optString("run");
            draw();
            hideKeyboard();
            visit++;  // Drop the slower round that was on its way and follow the reply.
            asking = false;
            again(0);
        }, failed -> unsent(words, going, failed));
    }

    private void unsent(String words, List<Photo> going, JSONObject failed) {
        photos.addAll(going);
        drawPhotos();
        sending = false;
        prompt = "";
        if (input != null) input.setText(words);
        draw();
        toast(failed.optString("error"));
    }

    // ---- A new chat ----

    private void openNew() {
        JSONArray projects = library.optJSONArray("projects");
        if (projects == null || projects.length() == 0) {
            toast("Add a project folder in T3 Code Native on the PC first.");
            return;
        }
        if (newProject.isEmpty()) newProject = projects.optJSONObject(0).optString("path");
        draft = "";
        input = null;
        photos.clear();
        show(Screen.NEW);
    }

    private View choice(String label, TextView value, View.OnClickListener tap) {
        LinearLayout row = ui.row();
        row.setBackground(ui.press(Ui.CARD, Ui.BORDER, 14));
        row.setPadding(ui.dp(16), ui.dp(15), ui.dp(14), ui.dp(15));
        row.addView(ui.text(label, 14, Ui.MUTED, ui.regular));
        value.setGravity(Gravity.END);
        value.setPadding(ui.dp(12), 0, ui.dp(8), 0);
        row.addView(value, Ui.fill());
        ImageView arrow = new ImageView(this);
        arrow.setImageDrawable(new Icon(Icon.Kind.CHEVRON, Ui.DIM, ui.dp(18)));
        row.addView(arrow);
        row.setOnClickListener(tap);
        return row;
    }

    private void buildNew() {
        LinearLayout inside = page(header("New chat", pcName, true));
        JSONArray projects = library.optJSONArray("projects");
        TextView where = ui.line(folder(newProject), 14.5f, Ui.TEXT, ui.bold);
        inside.addView(choice("Project", where, v -> {
            String[] names = new String[projects.length()];
            for (int i = 0; i < names.length; i++) names[i] = projects.optJSONObject(i).optString("name");
            new AlertDialog.Builder(this).setTitle("Project").setItems(names, (d, which) -> {
                newProject = projects.optJSONObject(which).optString("path");
                where.setText(folder(newProject));
            }).show();
        }), Ui.wide(ui.dp(8)));

        JSONArray agents = library.optJSONArray("agents");
        TextView who = ui.line(agentName(newAgent), 14.5f, Ui.TEXT, ui.bold);
        inside.addView(choice("Agent", who, v -> {
            if (agents == null) return;
            String[] names = new String[agents.length()];
            for (int i = 0; i < names.length; i++) names[i] = agentName(agents.optString(i));
            new AlertDialog.Builder(this).setTitle("Agent").setItems(names, (d, which) -> {
                newAgent = agents.optString(which);
                draft = input.getText().toString();
                input = null;
                show(Screen.NEW);  // Its own models and efforts.
            }).show();
        }), Ui.wide(ui.dp(8)));

        input = field("What should it do?");
        input.setText(draft);
        input.setMinLines(5);
        input.setGravity(Gravity.TOP);
        input.setBackground(ui.box(Ui.CARD, Ui.BORDER, 18));
        input.setPadding(ui.dp(16), ui.dp(14), ui.dp(16), ui.dp(14));
        suggesting(input);
        inside.addView(input, Ui.wide(ui.dp(14)));
        suggest = ui.column();
        inside.addView(suggest);
        strip = ui.row();
        inside.addView(scrolled(strip));
        drawPhotos();

        inside.addView(choices(newAgent, false), Ui.wide(ui.dp(14)));
        inside.addView(ui.button("Start", true, v -> {
            String words = input.getText().toString().trim();
            if (words.isEmpty() && photos.isEmpty()) return;
            if (attachments() == null) {
                toast("The photos are still uploading.");
                return;
            }
            List<Photo> going = new ArrayList<>(photos);
            String name = words.isEmpty() ? "Photos" : words;
            openChat(newAgent, "", name.length() > 80 ? name.substring(0, 80) : name, newProject, false);
            photos.addAll(going);
            input.setText(words);
            sendOrStop();
        }), Ui.wide(ui.dp(14)));
    }

    private void hideKeyboard() {
        View focused = getCurrentFocus();
        if (focused != null) {
            ((InputMethodManager) getSystemService(INPUT_METHOD_SERVICE))
                    .hideSoftInputFromWindow(focused.getWindowToken(), 0);
            focused.clearFocus();
        }
    }
}
