package app.t3native.connect;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.os.SystemClock;
import android.view.View;

/** Three dots that take turns brightening while a reply is on its way. */
final class Dots extends View {
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final float unit;

    Dots(Context context) {
        super(context);
        unit = context.getResources().getDisplayMetrics().density;
    }

    @Override
    protected void onMeasure(int width, int height) {
        setMeasuredDimension((int) (40 * unit), (int) (18 * unit));
    }

    @Override
    protected void onDraw(Canvas canvas) {
        float turn = (SystemClock.uptimeMillis() % 1200) / 1200f;
        for (int i = 0; i < 3; i++) {
            float wave = (float) Math.sin((turn - i * 0.18f) * 2 * Math.PI);
            paint.setColor(Ui.TEXT);
            paint.setAlpha((int) (70 + 150 * Math.max(0, wave)));
            canvas.drawCircle((5 + i * 11) * unit, 9 * unit, 3 * unit, paint);
        }
        postInvalidateDelayed(40);
    }
}
