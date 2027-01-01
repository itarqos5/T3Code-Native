package app.t3native.connect;

import android.graphics.Canvas;
import android.graphics.ColorFilter;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.PixelFormat;
import android.graphics.drawable.Drawable;

/** The few line icons the app uses, drawn on a 24 by 24 grid like the PC app's. */
final class Icon extends Drawable {
    enum Kind { BACK, SEND, STOP, PLUS, SEARCH, CHEVRON, BELL, PHOTO }

    private final Kind kind;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final int size;

    Icon(Kind kind, int color, int size) {
        this.kind = kind;
        this.size = size;
        paint.setColor(color);
        paint.setStyle(kind == Kind.STOP ? Paint.Style.FILL : Paint.Style.STROKE);
        paint.setStrokeWidth(2f);
        paint.setStrokeCap(Paint.Cap.ROUND);
        paint.setStrokeJoin(Paint.Join.ROUND);
    }

    @Override
    public void draw(Canvas canvas) {
        float unit = Math.min(getBounds().width(), getBounds().height()) / 24f;
        canvas.save();
        canvas.translate(getBounds().exactCenterX() - 12 * unit, getBounds().exactCenterY() - 12 * unit);
        canvas.scale(unit, unit);
        Path path = new Path();
        switch (kind) {
            case BACK:
                path.moveTo(15, 5);
                path.lineTo(8, 12);
                path.lineTo(15, 19);
                break;
            case SEND:
                path.moveTo(12, 19);
                path.lineTo(12, 5);
                path.moveTo(6, 11);
                path.lineTo(12, 5);
                path.lineTo(18, 11);
                break;
            case STOP:
                path.addRoundRect(6, 6, 18, 18, 2.5f, 2.5f, Path.Direction.CW);
                break;
            case PLUS:
                path.moveTo(12, 5);
                path.lineTo(12, 19);
                path.moveTo(5, 12);
                path.lineTo(19, 12);
                break;
            case SEARCH:
                path.addCircle(11, 11, 6.5f, Path.Direction.CW);
                path.moveTo(16, 16);
                path.lineTo(20, 20);
                break;
            case BELL:
                path.moveTo(6, 16);
                path.lineTo(6, 11);
                path.cubicTo(6, 3, 18, 3, 18, 11);
                path.lineTo(18, 16);
                path.lineTo(20, 18);
                path.lineTo(4, 18);
                path.close();
                path.moveTo(10, 21);
                path.lineTo(14, 21);
                break;
            case PHOTO:
                path.addRoundRect(3, 4, 21, 20, 3, 3, Path.Direction.CW);
                path.addCircle(8.5f, 9.5f, 1.5f, Path.Direction.CW);
                path.moveTo(5, 19);
                path.lineTo(15, 11);
                path.lineTo(21, 16);
                break;
            case CHEVRON:
                path.moveTo(6, 9);
                path.lineTo(12, 15);
                path.lineTo(18, 9);
                break;
        }
        canvas.drawPath(path, paint);
        canvas.restore();
    }

    @Override
    public int getIntrinsicWidth() {
        return size;
    }

    @Override
    public int getIntrinsicHeight() {
        return size;
    }

    @Override
    public void setAlpha(int alpha) {
        paint.setAlpha(alpha);
    }

    @Override
    public void setColorFilter(ColorFilter filter) {
        paint.setColorFilter(filter);
    }

    @Override
    public int getOpacity() {
        return PixelFormat.TRANSLUCENT;
    }
}
