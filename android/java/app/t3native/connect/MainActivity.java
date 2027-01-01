package app.t3native.connect;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.ApplicationInfo;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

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
        again(0);
    }

    @Override
    protected void onPause() {
        visible = false;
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
        limit = PAGE;
        history = new JSONArray();
        events.clear();
        asks.clear();
        opened.clear();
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

        LinearLayout composer = ui.column();
        composer.setBackground(ui.box(Ui.CARD, Ui.BORDER, 24));
        composer.setPadding(ui.dp(14), ui.dp(4), ui.dp(8), ui.dp(8));
        input = field(inTerminal ? "Type into the terminal" : "Ask anything");
        input.setText(draft);
        composer.addView(input);
        LinearLayout under = ui.row();
        if (!inTerminal) under.addView(accessChip(), new LinearLayout.LayoutParams(-2, -2));
        under.addView(new View(this), new LinearLayout.LayoutParams(0, 1, 1));
        action = ui.iconButton(Icon.Kind.SEND, Ui.TEXT, Ui.ACCENT, 40, "Send", v -> sendOrStop());
        under.addView(action);
        composer.addView(under, Ui.wide(ui.dp(2)));
        LinearLayout.LayoutParams around = Ui.wide(ui.dp(8));
        around.setMargins(ui.dp(10), ui.dp(8), ui.dp(10), ui.dp(10));
        all.addView(composer, around);
        root.addView(all);
        draw();
        toEnd();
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
        return json("source", source, "id", chatId, "have", have, "limit", limit);
    }

    private void tookMessages(JSONObject reply) {
        boolean first = !loaded;
        loaded = true;
        if (reply.optBoolean("same")) {
            if (first) draw();
            return;
        }
        have = reply.optString("have");
        history = reply.optJSONArray("messages");
        if (history == null) history = new JSONArray();
        more = reply.optBoolean("more");
        if (limit == PAGE) store.write(chatKey(), reply);
        draw();
    }

    private void loadHistory() {
        if (chatId.isEmpty()) return;
        ask("POST", "/peer/messages", wantedMessages(), this::tookMessages, null);
    }

    private void loadMessages() {
        if (chatId.isEmpty()) return;
        poll("POST", "/peer/messages", wantedMessages(), 2000, this::tookMessages, failed -> {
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
        if (!run.isEmpty() && asks.isEmpty()) out.add(new Item("typing", "", null, "typing"));
        if (out.isEmpty()) {
            out.add(loaded || chatId.isEmpty() ? new Item("none", "", null, "none")
                    : new Item("loading", "", null, "loading"));
        }
        return out;
    }

    private View view(Item item) {
        switch (item.role) {
            case "user": {
                int files = item.text.indexOf("\n\nAttached files:\n");
                TextView bubble = ui.text(files < 0 ? item.text : item.text.substring(0, files),
                        15.5f, Ui.TEXT, ui.regular);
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
        if (inTerminal) {
            JSONArray sessions = library.optJSONArray("sessions");
            for (int i = 0; sessions != null && i < sessions.length(); i++) {
                JSONObject session = sessions.optJSONObject(i);
                if (session.optString("id").equals(chatId) && session.optString("status").equals("waiting"))
                    below.addView(ui.text("It is asking something in the terminal. Answer it on the PC.",
                            13, Ui.WARNING, ui.regular));
            }
        }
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
        if (words.isEmpty() || sending) return;
        sending = true;
        input.setText("");
        if (inTerminal) {
            ask("POST", "/peer/type", json("id", chatId, "text", words), reply -> {
                sending = false;
                have = "";
                hideKeyboard();
                again(0);
            }, failed -> unsent(words, failed));
            return;
        }
        prompt = words;
        events.clear();
        draw();
        toEnd();
        ask("POST", "/peer/send", json("source", source, "id", chatId, "project", project,
                "provider", source, "prompt", words, "access", saved.getInt("access", 0)), reply -> {
            sending = false;
            run = reply.optString("run");
            draw();
            hideKeyboard();
            visit++;  // Drop the slower round that was on its way and follow the reply.
            asking = false;
            again(0);
        }, failed -> unsent(words, failed));
    }

    private void unsent(String words, JSONObject failed) {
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
                who.setText(agentName(newAgent));
            }).show();
        }), Ui.wide(ui.dp(8)));

        input = field("What should it do?");
        input.setText(draft);
        input.setMinLines(5);
        input.setGravity(Gravity.TOP);
        input.setBackground(ui.box(Ui.CARD, Ui.BORDER, 18));
        input.setPadding(ui.dp(16), ui.dp(14), ui.dp(16), ui.dp(14));
        inside.addView(input, Ui.wide(ui.dp(14)));

        LinearLayout under = ui.row();
        under.addView(accessChip(), new LinearLayout.LayoutParams(-2, -2));
        under.addView(new View(this), new LinearLayout.LayoutParams(0, 1, 1));
        under.addView(ui.button("Start", true, v -> {
            String words = input.getText().toString().trim();
            if (words.isEmpty()) return;
            openChat(newAgent, "", words.length() > 80 ? words.substring(0, 80) : words, newProject, false);
            input.setText(words);
            sendOrStop();
        }));
        inside.addView(under, Ui.wide(ui.dp(14)));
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
