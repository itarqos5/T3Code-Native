package app.t3native.connect;

import android.content.Context;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.text.Spannable;
import android.text.SpannableStringBuilder;
import android.text.style.BackgroundColorSpan;
import android.text.style.StyleSpan;
import android.text.style.TypefaceSpan;
import android.view.Gravity;
import android.view.View;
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
    final Typeface regular, bold;

    Ui(Context context) {
        this.context = context;
        Typeface inter = Typeface.createFromAsset(context.getAssets(), "Inter.ttf");
        regular = inter;
        bold = new Typeface.Builder(context.getAssets(), "Inter.ttf")
                .setFontVariationSettings("'wght' 600").build();
    }

    int dp(float value) {
        return Math.round(value * context.getResources().getDisplayMetrics().density);
    }

    TextView text(CharSequence words, float size, int color, boolean strong) {
        TextView view = new TextView(context);
        view.setText(words);
        view.setTextSize(size);
        view.setTextColor(color);
        view.setTypeface(strong ? bold : regular);
        view.setLineSpacing(0, 1.15f);
        return view;
    }

    GradientDrawable box(int fill, int border, float radius) {
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(fill);
        shape.setCornerRadius(dp(radius));
        if (border != 0) shape.setStroke(Math.max(1, dp(1)), border);
        return shape;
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

    /** A tappable button; the filled one is the main action. */
    TextView button(String label, boolean filled, View.OnClickListener action) {
        TextView view = text(label, 15, TEXT, true);
        view.setGravity(Gravity.CENTER);
        view.setBackground(box(filled ? ACCENT : RAISED, 0, 10));
        view.setPadding(dp(16), dp(11), dp(16), dp(11));
        view.setOnClickListener(action);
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

    /** The Markdown that reads badly if left as it is: bold, inline code and headings. */
    CharSequence inline(String source) {
        SpannableStringBuilder out = new SpannableStringBuilder();
        String[] lines = source.split("\n", -1);
        for (int i = 0; i < lines.length; i++) {
            String line = lines[i];
            boolean heading = line.matches("#{1,6} .*");
            if (heading) line = line.substring(line.indexOf(' ') + 1);
            if (line.matches("\\s*[-*] .*")) line = line.replaceFirst("[-*] ", "\u2022 ");
            int from = out.length();
            Matcher marks = MARKS.matcher(line);
            int at = 0;
            while (marks.find()) {
                out.append(line, at, marks.start());
                int start = out.length();
                boolean code = marks.group(2) != null;
                out.append(code ? marks.group(2) : inline(marks.group(1)));  // Code can sit in bold.
                if (code) {
                    out.setSpan(new TypefaceSpan("monospace"), start, out.length(),
                            Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
                    out.setSpan(new BackgroundColorSpan(RAISED), start, out.length(),
                            Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
                } else {
                    out.setSpan(new StyleSpan(Typeface.BOLD), start, out.length(),
                            Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
                }
                at = marks.end();
            }
            out.append(line.substring(at));
            if (heading)
                out.setSpan(new StyleSpan(Typeface.BOLD), from, out.length(),
                        Spannable.SPAN_EXCLUSIVE_EXCLUSIVE);
            if (i + 1 < lines.length) out.append('\n');
        }
        return out;
    }

    /** An assistant's reply: prose as text, fenced code in its own box that scrolls sideways. */
    View reply(String source) {
        LinearLayout all = column();
        String[] parts = source.split("(?m)^\\s*```[^\\n]*\\n?", -1);
        for (int i = 0; i < parts.length; i++) {
            String part = parts[i].replaceAll("^\\n+|\\n+$", "");
            if (part.isEmpty()) continue;
            if (i % 2 == 0) {
                TextView prose = text(inline(part), 15.5f, TEXT, false);
                prose.setTextIsSelectable(true);
                all.addView(prose, wide(dp(4)));
            } else {
                TextView code = text(part, 12.5f, TEXT, false);
                code.setTypeface(Typeface.MONOSPACE);
                code.setTextIsSelectable(true);
                code.setPadding(dp(12), dp(10), dp(12), dp(10));
                code.setHorizontallyScrolling(true);
                android.widget.HorizontalScrollView scroll = new android.widget.HorizontalScrollView(context);
                scroll.addView(code);
                scroll.setBackground(box(CARD, BORDER, 10));
                all.addView(scroll, wide(dp(6)));
            }
        }
        return all;
    }
}
