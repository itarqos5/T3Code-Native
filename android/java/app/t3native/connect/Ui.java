package app.t3native.connect;

import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.text.Spannable;
import android.text.SpannableStringBuilder;
import android.text.TextUtils;
import android.text.style.ForegroundColorSpan;
import android.text.style.LeadingMarginSpan;
import android.text.style.RelativeSizeSpan;
import android.text.style.StyleSpan;
import android.text.style.TypefaceSpan;
import android.view.Gravity;
import android.view.View;
import android.widget.HorizontalScrollView;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** The PC app's look, in Android views: the T3 Code theme's dark colours and Inter. */
final class Ui {
    static final int BACKGROUND = 0xFF000000, CARD = 0xFF0E0E0E, BORDER = 0xFF1F1F1F,
            RAISED = 0xFF181818, TEXT = 0xFFF5F5F5, MUTED = 0xFF9A9A9A, DIM = 0xFF6E6E6E,
            ACCENT = 0xFF346BF1, SUCCESS = 0xFF34D399, WARNING = 0xFFF59E0B, ERROR = 0xFFF87171;

    private final Context context;
    final Typeface regular, medium, bold;

    Ui(Context context) {
        this.context = context;
        regular = Typeface.createFromAsset(context.getAssets(), "Inter.ttf");
        medium = weight(500);
        bold = weight(600);
    }

    private Typeface weight(int weight) {
        return new Typeface.Builder(context.getAssets(), "Inter.ttf")
                .setFontVariationSettings("'wght' " + weight).build();
    }

    int dp(float value) {
        return Math.round(value * context.getResources().getDisplayMetrics().density);
    }

    TextView text(CharSequence words, float size, int color, Typeface face) {
        TextView view = new TextView(context);
        view.setText(words);
        view.setTextSize(size);
        view.setTextColor(color);
        view.setTypeface(face);
        view.setIncludeFontPadding(false);
        view.setLineSpacing(dp(3), 1f);
        return view;
    }

    TextView line(CharSequence words, float size, int color, Typeface face) {
        TextView view = text(words, size, color, face);
        view.setSingleLine();
        view.setEllipsize(TextUtils.TruncateAt.END);
        return view;
    }

    GradientDrawable box(int fill, int border, float radius) {
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(fill);
        shape.setCornerRadius(dp(radius));
        if (border != 0) shape.setStroke(Math.max(1, dp(1)), border);
        return shape;
    }

    /** A box that ripples where it is touched. */
    Drawable press(int fill, int border, float radius) {
        return new RippleDrawable(ColorStateList.valueOf(0x28FFFFFF), box(fill, border, radius),
                box(0xFFFFFFFF, 0, radius));
    }

    LinearLayout column() {
        LinearLayout layout = new LinearLayout(context);
        layout.setOrientation(LinearLayout.VERTICAL);
        return layout;
    }

    LinearLayout row() {
        LinearLayout layout = new LinearLayout(context);
        layout.setOrientation(LinearLayout.HORIZONTAL);
        layout.setGravity(Gravity.CENTER_VERTICAL);
        return layout;
    }

    TextView button(String label, boolean filled, View.OnClickListener action) {
        TextView view = text(label, 15, TEXT, bold);
        view.setGravity(Gravity.CENTER);
        view.setBackground(press(filled ? ACCENT : RAISED, 0, 12));
        view.setPadding(dp(18), dp(13), dp(18), dp(13));
        view.setOnClickListener(action);
        return view;
    }

    /** A square or round button holding one icon. */
    ImageView iconButton(Icon.Kind kind, int color, int fill, float size, String says,
                         View.OnClickListener action) {
        ImageView view = new ImageView(context);
        view.setImageDrawable(new Icon(kind, color, dp(22)));
        view.setScaleType(ImageView.ScaleType.CENTER);
        view.setBackground(press(fill, 0, size / 2));
        view.setContentDescription(says);
        view.setOnClickListener(action);
        view.setLayoutParams(new LinearLayout.LayoutParams(dp(size), dp(size)));
        return view;
    }

    static LinearLayout.LayoutParams wide(int top) {
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(-1, -2);
        params.topMargin = top;
        return params;
    }

    static LinearLayout.LayoutParams fill() {
        return new LinearLayout.LayoutParams(0, -2, 1);
    }

    private static final Pattern MARKS = Pattern.compile("\\*\\*([^*\\n]+)\\*\\*|`([^`\\n]+)`");

    /** The Markdown that reads badly if left as it is: bold, inline code, headings and lists. */
    CharSequence inline(String source) {
        SpannableStringBuilder out = new SpannableStringBuilder();
        String[] lines = source.split("\n", -1);
        for (int i = 0; i < lines.length; i++) {
            String line = lines[i];
            boolean heading = line.matches("#{1,6} .*");
            if (heading) line = line.substring(line.indexOf(' ') + 1);
            boolean listed = line.matches("\\s*([-*]|\\d+\\.) .*");
            if (line.matches("\\s*[-*] .*")) line = line.replaceFirst("[-*] ", "\u2022  ");
            int from = out.length();
            append(out, line);
            if (heading) {
                span(out, new StyleSpan(Typeface.BOLD), from);
                span(out, new RelativeSizeSpan(1.12f), from);
            }
            if (listed) span(out, new LeadingMarginSpan.Standard(0, dp(16)), from);
            if (i + 1 < lines.length) out.append('\n');
        }
        return out;
    }

    private void append(SpannableStringBuilder out, String line) {
        Matcher marks = MARKS.matcher(line);
        int at = 0;
        while (marks.find()) {
            out.append(line, at, marks.start());
            int start = out.length();
            if (marks.group(2) != null) {
                out.append(marks.group(2));
                span(out, new TypefaceSpan("monospace"), start);
                span(out, new ForegroundColorSpan(0xFFA9C1FF), start);
                span(out, new RelativeSizeSpan(0.92f), start);
            } else {
                append(out, marks.group(1));  // Code can sit in bold.
                span(out, new StyleSpan(Typeface.BOLD), start);
            }
            at = marks.end();
        }
        out.append(line.substring(at));
    }

    private static void span(SpannableStringBuilder out, Object what, int from) {
        out.setSpan(what, from, out.length(), Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
    }

    /** An assistant's reply: prose as text, fenced code in its own box with a Copy button. */
    View reply(String source) {
        LinearLayout all = column();
        String[] parts = source.split("(?m)^[ \\t]*```", -1);
        for (int i = 0; i < parts.length; i++) {
            String part = parts[i], language = "";
            if (i % 2 == 1) {
                int end = part.indexOf('\n');
                if (end >= 0) {
                    language = part.substring(0, end).trim();
                    part = part.substring(end + 1);
                }
            }
            part = part.replaceAll("^\\n+|\\s+$", "");
            if (part.isEmpty()) continue;
            if (i % 2 == 0) {
                TextView prose = text(inline(part), 15.5f, TEXT, regular);
                prose.setLineSpacing(dp(5), 1f);
                prose.setTextIsSelectable(true);
                all.addView(prose, wide(all.getChildCount() == 0 ? 0 : dp(10)));
            } else {
                all.addView(code(language, part), wide(all.getChildCount() == 0 ? 0 : dp(10)));
            }
        }
        return all;
    }

    private View code(String language, String source) {
        LinearLayout box = column();
        box.setBackground(box(CARD, BORDER, 12));
        LinearLayout top = row();
        top.setPadding(dp(12), 0, dp(4), 0);
        top.addView(line(language.isEmpty() ? "code" : language, 11.5f, DIM, medium), fill());
        TextView copy = text("Copy", 12, MUTED, medium);
        copy.setPadding(dp(10), dp(9), dp(8), dp(9));
        copy.setOnClickListener(v -> {
            context.getSystemService(ClipboardManager.class)
                    .setPrimaryClip(ClipData.newPlainText("code", source));
            copy.setText("Copied");
        });
        top.addView(copy);
        box.addView(top);
        TextView code = text(source, 12.5f, TEXT, Typeface.MONOSPACE);
        code.setTextIsSelectable(true);
        code.setPadding(dp(12), 0, dp(12), dp(12));
        code.setHorizontallyScrolling(true);
        HorizontalScrollView scroll = new HorizontalScrollView(context);
        scroll.addView(code);
        box.addView(scroll);
        return box;
    }
}
