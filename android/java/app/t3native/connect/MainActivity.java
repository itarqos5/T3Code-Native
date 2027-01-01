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
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;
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

    private Ui ui;
    private SharedPreferences saved;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final ExecutorService network = Executors.newFixedThreadPool(3);
    private FrameLayout root;
    private Screen screen;
    private int visit;        // Goes up with every screen, so late answers are dropped.
    private boolean visible;
    private String pc, pcName;  // The PC in use: its address and name.
    private String shown = "";  // What the screen was last built from, to redraw only on news.
    private JSONObject library = new JSONObject();

    // The open chat.
    private String source = "", chatId = "", title = "", project = "", have = "", run = "", prompt = "";
    private boolean inTerminal, sending;
    private JSONArray history = new JSONArray();
    private final List<JSONObject> events = new ArrayList<>();
    private final List<JSONObject> asks = new ArrayList<>();
    private LinearLayout messages, below;
    private ScrollView scroll;
    private EditText input;
    private TextView action;
    private String draft = "";

    // A new chat being written.
    private String newProject = "", newAgent = "claude";

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        ui = new Ui(this);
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
        handler.removeCallbacksAndMessages(TICK);  // One round at a time.
        tick(visit);
    }

    @Override
    protected void onPause() {
        visible = false;
        super.onPause();
    }

    @Override
    public void onBackPressed() {
        if (screen == Screen.CHAT || screen == Screen.NEW) openChats();
        else if (screen == Screen.CHATS || screen == Screen.PAIRING) show(Screen.PCS);
        else super.onBackPressed();
    }

    // ---- Keeping up to date ----

    /** Each screen asks again on its own rhythm while it is in front. */
    private void tick(int mine) {
        if (!visible || mine != visit) return;
        int wait = 1500;
        switch (screen) {
            case SIGN_IN:
            case PCS:
                showNetwork();
                wait = 1000;
                break;
            case PAIRING:
                pair();
                wait = 2000;
                break;
            case CHATS:
                loadLibrary();
                wait = 3000;
                break;
            case CHAT:
                if (!run.isEmpty()) {
                    loadEvents();
                    wait = 700;
                } else {
                    loadMessages();
                    wait = 3000;
                }
                break;
            default:
                return;
        }
        final int after = wait;
        handler.postDelayed(() -> tick(mine), TICK, after);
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
            boolean ok = true;
            try {
                reply = Peer.call(to, method, path, body);
                if (reply.has("error") && !path.equals("/peer/library")) ok = false;
            } catch (Exception e) {
                ok = false;
                reply = json("error", e.getMessage());
            }
            final JSONObject result = reply;
            final boolean good = ok;
            handler.post(() -> {
                if (mine != visit) return;
                if (good) answer.got(result);
                else if (failed != null) failed.got(result);
            });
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
        shown = "";
        input = null;
        hideKeyboard();
        root.removeAllViews();
        switch (next) {
            case SIGN_IN:
            case PCS:
                showNetwork();
                break;
            case PAIRING:
                message("Press Allow on " + pcName, "A card is waiting in T3 Code Native on that PC.");
                break;
            case CHATS:
                message("Loading\u2026", "");
                break;
            case CHAT:
                buildChat();
                break;
            case NEW:
                buildNew();
                break;
        }
        tick(visit);
    }

    /** A screen's title bar, with a way back when there is one. */
    private LinearLayout header(String name, String under, boolean back) {
        LinearLayout bar = ui.row();
        bar.setPadding(ui.dp(back ? 6 : 18), ui.dp(8), ui.dp(12), ui.dp(8));
        if (back) {
            TextView arrow = ui.text("\u2039", 30, Ui.MUTED, false);
            arrow.setPadding(ui.dp(12), 0, ui.dp(16), ui.dp(4));
            arrow.setOnClickListener(v -> onBackPressed());
            bar.addView(arrow);
        }
        LinearLayout words = ui.column();
        TextView top = ui.text(name, 18, Ui.TEXT, true);
        top.setSingleLine();
        top.setEllipsize(android.text.TextUtils.TruncateAt.END);
        words.addView(top);
        if (!under.isEmpty()) {
            TextView small = ui.text(under, 12.5f, Ui.MUTED, false);
            small.setSingleLine();
            words.addView(small);
        }
        bar.addView(words, Ui.fill());
        return bar;
    }

    /** A screen with a title bar and a list that scrolls. Returns the list. */
    private LinearLayout page(LinearLayout bar) {
        root.removeAllViews();
        LinearLayout all = ui.column();
        all.addView(bar);
        ScrollView view = new ScrollView(this);
        LinearLayout list = ui.column();
        list.setPadding(ui.dp(14), 0, ui.dp(14), ui.dp(20));
        view.addView(list);
        all.addView(view, new LinearLayout.LayoutParams(-1, 0, 1));
        root.addView(all);
        return list;
    }

    private void message(String big, String small) {
        root.removeAllViews();
        LinearLayout middle = ui.column();
        middle.setGravity(Gravity.CENTER);
        middle.setPadding(ui.dp(32), ui.dp(32), ui.dp(32), ui.dp(32));
        TextView top = ui.text(big, 20, Ui.TEXT, true);
        top.setGravity(Gravity.CENTER);
        middle.addView(top);
        TextView under = ui.text(small, 14, Ui.MUTED, false);
        under.setGravity(Gravity.CENTER);
        middle.addView(under, Ui.wide(ui.dp(8)));
        root.addView(middle, new FrameLayout.LayoutParams(-1, -1));
    }

    private void card(LinearLayout list, String name, String under, String mark, int markColor,
                      View.OnClickListener tap) {
        LinearLayout card = ui.column();
        card.setBackground(ui.box(Ui.CARD, Ui.BORDER, 12));
        card.setPadding(ui.dp(14), ui.dp(11), ui.dp(14), ui.dp(12));
        LinearLayout top = ui.row();
        TextView first = ui.text(name, 15.5f, Ui.TEXT, true);
        first.setSingleLine();
        first.setEllipsize(android.text.TextUtils.TruncateAt.END);
        top.addView(first, Ui.fill());
        if (!mark.isEmpty()) {
            TextView state = ui.text(mark, 12, markColor, true);
            state.setPadding(ui.dp(10), 0, 0, 0);
            top.addView(state);
        }
        card.addView(top);
        TextView second = ui.text(under, 12.5f, Ui.MUTED, false);
        second.setSingleLine();
        second.setEllipsize(android.text.TextUtils.TruncateAt.END);
        card.addView(second, Ui.wide(ui.dp(2)));
        card.setOnClickListener(tap);
        list.addView(card, Ui.wide(ui.dp(8)));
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
            LinearLayout bar = header("Your PCs", net.optString("user"), false);
            if (Peer.direct == null) {
                TextView out = ui.text("Sign out", 13, Ui.MUTED, true);
                out.setPadding(ui.dp(10), ui.dp(8), ui.dp(6), ui.dp(8));
                out.setOnClickListener(v -> confirmSignOut());
                bar.addView(out);
            }
            LinearLayout list = page(bar);
            int found = 0;
            JSONArray peers = net.optJSONArray("peers");
            for (int i = 0; peers != null && i < peers.length(); i++) {
                JSONObject peer = peers.optJSONObject(i);
                String dns = peer.optString("dns");
                // The PC app names its PCs this way.
                if (!dns.startsWith("t3native-")) continue;
                String name = dns.substring(9).split("\\.")[0];
                boolean online = peer.optBoolean("online");
                found++;
                card(list, name, online ? "Online" : "Looks offline", "", 0,
                        v -> choose(peer.optString("ip"), name));
            }
            if (Peer.direct != null) {
                found++;
                card(list, "test-pc", "Online", "", 0, v -> choose("test", "test-pc"));
            }
            if (found == 0) {
                TextView none = ui.text("No PCs yet. On your PC, open T3 Code Native, go to T3 Connect, "
                        + "turn it on and sign in to the same account.", 14, Ui.MUTED, false);
                none.setPadding(ui.dp(6), ui.dp(16), ui.dp(6), 0);
                list.addView(none);
            }
            return;
        }
        screen = Screen.SIGN_IN;
        message("T3 Native Connect", state.equals("needs-login")
                ? "Sign in with the same Tailscale account as your PC."
                : state.equals("error") ? net.optString("error") : "Starting\u2026");
        LinearLayout middle = (LinearLayout) root.getChildAt(0);
        String link = net.optString("authUrl");
        if (state.equals("needs-login") && !link.isEmpty()) {
            middle.addView(ui.button("Sign in with Tailscale", true, v -> startActivity(
                    new Intent(Intent.ACTION_VIEW, Uri.parse(link)))), Ui.wide(ui.dp(24)));
        } else if (state.equals("error")) {
            middle.addView(ui.button("Try again", true, v -> Tailnet.start(this)), Ui.wide(ui.dp(24)));
        }
    }

    private void confirmSignOut() {
        new AlertDialog.Builder(this)
                .setTitle("Sign out?")
                .setMessage("This phone leaves your Tailscale account.")
                .setPositiveButton("Sign out", (d, w) -> {
                    saved.edit().clear().apply();
                    pc = null;
                    network.execute(() -> {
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
        pc = address;
        pcName = name;
        show(Screen.PAIRING);
    }

    private void pair() {
        ask("POST", "/peer/request", json(), reply -> {
            String status = reply.optString("status");
            if (status.equals("allowed")) {
                saved.edit().putString("pc", pc).putString("pcName", pcName).apply();
                openChats();
            } else if (status.equals("denied")) {
                message("The PC said no", "Go back and try again in a minute.");
            }
        }, failed -> message("Reaching " + pcName, failed.optString("error")));
    }

    // ---- A PC's chats ----

    private void openChats() {
        run = "";
        draft = "";
        input = null;
        show(Screen.CHATS);
    }

    private void loadLibrary() {
        ask("GET", "/peer/library", null, reply -> {
            library = reply;
            String key = reply.toString();
            if (key.equals(shown)) return;
            shown = key;
            drawChats();
        }, failed -> {
            shown = "";
            message(pcName, failed.optString("error"));
            ((LinearLayout) root.getChildAt(0)).addView(
                    ui.button("Your PCs", false, v -> show(Screen.PCS)), Ui.wide(ui.dp(24)));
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

    private JSONObject runOf(String key) {
        JSONArray running = library.optJSONArray("running");
        for (int i = 0; running != null && i < running.length(); i++) {
            JSONObject one = running.optJSONObject(i);
            if (one.optString("thread").equals(key)) return one;
        }
        return null;
    }

    private void drawChats() {
        ScrollView old = root.getChildCount() > 0 && root.getChildAt(0) instanceof LinearLayout
                && ((LinearLayout) root.getChildAt(0)).getChildCount() > 1
                && ((LinearLayout) root.getChildAt(0)).getChildAt(1) instanceof ScrollView
                ? (ScrollView) ((LinearLayout) root.getChildAt(0)).getChildAt(1) : null;
        int at = old == null ? 0 : old.getScrollY();

        LinearLayout bar = header(pcName, "Your chats", true);
        bar.addView(ui.button("New", true, v -> openNew()));
        LinearLayout list = page(bar);

        JSONArray sessions = library.optJSONArray("sessions");
        List<String> open = new ArrayList<>();
        for (int i = 0; sessions != null && i < sessions.length(); i++) {
            JSONObject session = sessions.optJSONObject(i);
            open.add(session.optString("id"));
            String status = session.optString("status");
            boolean waiting = status.equals("waiting");
            String cwd = session.optString("cwd");
            String name = session.optString("name");
            card(list, name.isEmpty() ? folder(cwd) : name, folder(cwd) + " \u00b7 open in a terminal",
                    waiting ? "Needs you" : status.equals("busy") ? "Working" : "Open",
                    waiting ? Ui.WARNING : status.equals("busy") ? Ui.ACCENT : Ui.SUCCESS,
                    v -> openChat("claude", session.optString("id"),
                            name.isEmpty() ? folder(cwd) : name, cwd, true));
        }
        JSONArray threads = library.optJSONArray("threads");
        for (int i = 0; threads != null && i < threads.length() && i < 80; i++) {
            JSONObject thread = threads.optJSONObject(i);
            String id = thread.optString("id"), from = thread.optString("source");
            if (open.contains(id)) continue;
            JSONObject going = runOf(from + id);
            boolean asking = going != null && going.optBoolean("asking");
            card(list, thread.optString("title"),
                    folder(thread.optString("project")) + " \u00b7 " + agentName(from),
                    going == null ? "" : asking ? "Approval" : "Working",
                    asking ? Ui.WARNING : Ui.ACCENT,
                    v -> openChat(from, id, thread.optString("title"), thread.optString("project"), false));
        }
        if (list.getChildCount() == 0) {
            list.addView(ui.text("No chats on that PC yet.", 14, Ui.MUTED, false), Ui.wide(ui.dp(16)));
        }
        View view = (View) list.getParent();
        view.post(() -> view.scrollTo(0, at));
    }

    // ---- One chat ----

    private void openChat(String from, String id, String name, String path, boolean terminal) {
        source = from;
        chatId = id;
        title = name;
        project = path;
        inTerminal = terminal;
        have = "";
        sending = false;
        history = new JSONArray();
        events.clear();
        asks.clear();
        JSONObject going = runOf(from + id);
        run = going == null ? "" : going.optString("run");
        prompt = going == null ? "" : going.optString("prompt");
        draft = "";
        input = null;
        show(Screen.CHAT);
        if (!run.isEmpty()) loadMessages();  // What came before the reply that is streaming.
    }

    private void buildChat() {
        LinearLayout all = ui.column();
        all.addView(header(title, folder(project) + (inTerminal ? " \u00b7 in a terminal on " : " \u00b7 ")
                + pcName, true));
        scroll = new ScrollView(this);
        messages = ui.column();
        messages.setPadding(ui.dp(14), ui.dp(4), ui.dp(14), ui.dp(12));
        scroll.addView(messages);
        all.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1));
        below = ui.column();
        below.setPadding(ui.dp(12), 0, ui.dp(12), 0);
        all.addView(below);

        LinearLayout composer = ui.column();
        composer.setBackground(ui.box(Ui.CARD, Ui.BORDER, 16));
        composer.setPadding(ui.dp(12), ui.dp(4), ui.dp(8), ui.dp(8));
        input = field("Ask anything");
        input.setText(draft);
        composer.addView(input);
        LinearLayout under = ui.row();
        if (!inTerminal) under.addView(accessChip(), new LinearLayout.LayoutParams(-2, -2));
        under.addView(new View(this), new LinearLayout.LayoutParams(0, 1, 1));
        action = ui.button("Send", true, v -> sendOrStop());
        under.addView(action);
        composer.addView(under, Ui.wide(ui.dp(4)));
        LinearLayout.LayoutParams around = Ui.wide(ui.dp(8));
        around.setMargins(ui.dp(10), ui.dp(8), ui.dp(10), ui.dp(10));
        all.addView(composer, around);
        root.addView(all);
        draw();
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
        field.setPadding(ui.dp(2), ui.dp(8), ui.dp(2), ui.dp(8));
        return field;
    }

    /** What the agent may do without asking, for the messages sent from here. */
    private TextView accessChip() {
        TextView chip = ui.text(ACCESS[saved.getInt("access", 0)], 13, Ui.MUTED, true);
        chip.setPadding(ui.dp(4), ui.dp(8), ui.dp(12), ui.dp(8));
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

    private void loadMessages() {
        if (chatId.isEmpty()) return;
        ask("POST", "/peer/messages", json("source", source, "id", chatId, "have", have), reply -> {
            if (reply.optBoolean("same")) return;
            have = reply.optString("have");
            history = reply.optJSONArray("messages");
            if (history == null) history = new JSONArray();
            draw();
        }, failed -> {
            // The next round tries again; say so only when there is nothing to show.
            if (history.length() == 0 && messages.getChildCount() == 0)
                messages.addView(ui.text(failed.optString("error"), 14, Ui.ERROR, false));
        });
    }

    private void loadEvents() {
        final String reading = run;
        final int from = events.size();
        ask("POST", "/peer/events", json("run", reading, "from", from), reply -> {
            if (!reading.equals(run) || from != events.size()) return;  // Asked twice.
            JSONArray more = reply.optJSONArray("events");
            for (int i = 0; more != null && i < more.length(); i++) {
                JSONObject one = more.optJSONObject(i);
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
            if (more != null && more.length() > 0 || reply.optBoolean("done")) draw();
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

    private void draw() {
        if (screen != Screen.CHAT) return;
        boolean atEnd = scroll.getScrollY() + scroll.getHeight() >= messages.getHeight() - ui.dp(60);
        JSONArray all = conversation();
        messages.removeAllViews();
        int from = Math.max(0, all.length() - 120);
        for (int i = from; i < all.length(); i++) {
            JSONObject one = all.optJSONObject(i);
            String role = one.optString("role"), text = one.optString("text");
            if (role.equals("user")) {
                int files = text.indexOf("\n\nAttached files:\n");
                TextView bubble = ui.text(files < 0 ? text : text.substring(0, files), 15.5f, Ui.TEXT, false);
                bubble.setTextIsSelectable(true);
                bubble.setBackground(ui.box(Ui.RAISED, 0, 16));
                bubble.setPadding(ui.dp(14), ui.dp(10), ui.dp(14), ui.dp(10));
                LinearLayout right = ui.row();
                right.setGravity(Gravity.END);
                right.setPadding(ui.dp(40), 0, 0, 0);
                right.addView(bubble);
                messages.addView(right, Ui.wide(ui.dp(14)));
            } else if (role.equals("assistant")) {
                messages.addView(ui.reply(text), Ui.wide(ui.dp(10)));
            } else {
                boolean error = role.equals("error");
                TextView step = ui.text(text, 12.5f, error ? Ui.ERROR : Ui.MUTED, false);
                if (!error) {
                    step.setSingleLine();
                    step.setEllipsize(android.text.TextUtils.TruncateAt.END);
                }
                messages.addView(step, Ui.wide(ui.dp(6)));
            }
        }
        if (!run.isEmpty() && asks.isEmpty())
            messages.addView(ui.text("Working\u2026", 13.5f, Ui.MUTED, false), Ui.wide(ui.dp(12)));
        drawAsk();
        action.setText(run.isEmpty() ? "Send" : "Stop");
        action.setBackground(ui.box(run.isEmpty() ? Ui.ACCENT : Ui.RAISED, 0, 10));
        if (atEnd) scroll.post(() -> scroll.fullScroll(View.FOCUS_DOWN));
    }

    private void drawAsk() {
        below.removeAllViews();
        if (inTerminal) {
            JSONArray sessions = library.optJSONArray("sessions");
            for (int i = 0; sessions != null && i < sessions.length(); i++) {
                JSONObject session = sessions.optJSONObject(i);
                if (session.optString("id").equals(chatId) && session.optString("status").equals("waiting"))
                    below.addView(ui.text("It is asking something in the terminal. Answer it on the PC.",
                            13, Ui.WARNING, false));
            }
        }
        if (asks.isEmpty()) return;
        JSONObject request = asks.get(0);
        String tool = request.optString("tool"), detail = request.optString("detail");
        boolean plan = tool.equals("ExitPlanMode");
        LinearLayout card = ui.column();
        card.setBackground(ui.box(Ui.CARD, plan ? Ui.ACCENT : Ui.WARNING, 14));
        card.setPadding(ui.dp(14), ui.dp(12), ui.dp(14), ui.dp(12));
        card.addView(ui.text(plan ? "Claude has a plan"
                : tool.equals("Bash") || tool.equals("PowerShell") ? "Claude wants to run a command"
                : "Claude wants to use " + tool, 14.5f, Ui.TEXT, true));
        if (!plan) {
            TextView what = ui.text(detail.length() > 500 ? detail.substring(0, 500) + "\u2026" : detail,
                    12, Ui.MUTED, false);
            what.setTypeface(Typeface.MONOSPACE);
            what.setMaxLines(8);
            card.addView(what, Ui.wide(ui.dp(6)));
        }
        LinearLayout buttons = ui.row();
        buttons.setGravity(Gravity.END);
        buttons.addView(ui.button(plan ? "Keep planning" : "Deny", false, v -> answer(request, false)));
        LinearLayout.LayoutParams gap = new LinearLayout.LayoutParams(-2, -2);
        gap.leftMargin = ui.dp(8);
        buttons.addView(ui.button(plan ? "Build it" : "Allow", true, v -> answer(request, true)), gap);
        card.addView(buttons, Ui.wide(ui.dp(10)));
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
            }, failed -> unsent(words, failed));
            return;
        }
        prompt = words;
        events.clear();
        draw();
        ask("POST", "/peer/send", json("source", source, "id", chatId, "project", project,
                "provider", source, "prompt", words, "access", saved.getInt("access", 0)), reply -> {
            sending = false;
            run = reply.optString("run");
            draw();
            hideKeyboard();
            visit++;  // Start asking for the reply's events at their own pace.
            tick(visit);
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

    private void buildNew() {
        LinearLayout list = page(header("New chat", pcName, true));
        JSONArray projects = library.optJSONArray("projects");
        TextView where = ui.button("", false, null);
        where.setText("Project:  " + folder(newProject));
        where.setOnClickListener(v -> {
            String[] names = new String[projects.length()];
            for (int i = 0; i < names.length; i++) names[i] = projects.optJSONObject(i).optString("name");
            new AlertDialog.Builder(this).setTitle("Project").setItems(names, (d, which) -> {
                newProject = projects.optJSONObject(which).optString("path");
                where.setText("Project:  " + folder(newProject));
            }).show();
        });
        list.addView(where, Ui.wide(ui.dp(8)));

        JSONArray agents = library.optJSONArray("agents");
        TextView who = ui.button("Agent:  " + agentName(newAgent), false, null);
        who.setOnClickListener(v -> {
            String[] names = new String[agents.length()];
            for (int i = 0; i < names.length; i++) names[i] = agentName(agents.optString(i));
            new AlertDialog.Builder(this).setTitle("Agent").setItems(names, (d, which) -> {
                newAgent = agents.optString(which);
                who.setText("Agent:  " + agentName(newAgent));
            }).show();
        });
        list.addView(who, Ui.wide(ui.dp(8)));

        input = field("What should it do?");
        input.setText(draft);
        input.setMinLines(4);
        input.setGravity(Gravity.TOP);
        input.setBackground(ui.box(Ui.CARD, Ui.BORDER, 14));
        input.setPadding(ui.dp(14), ui.dp(12), ui.dp(14), ui.dp(12));
        list.addView(input, Ui.wide(ui.dp(12)));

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
        list.addView(under, Ui.wide(ui.dp(12)));
    }

    private void hideKeyboard() {
        View focused = getCurrentFocus();
        if (focused != null) {
            ((InputMethodManager) getSystemService(INPUT_METHOD_SERVICE))
                    .hideSoftInputFromWindow(focused.getWindowToken(), 0);
        }
    }
}
