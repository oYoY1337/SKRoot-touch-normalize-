package com.diy.hidcursor;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.view.View;

/** 只在悬浮层上画箭头；触控仍由板端输出。形状和官方 GameCursor 一致，尖端在 (2, 2)。 */
final class CursorView extends View {
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path arrow = new Path();
    private final float size;                 // 箭头 28 个单位对应的像素
    private float px, py;                      // 尖端像素位置
    private boolean visible, pressed;

    CursorView(Context context) {
        super(context);
        size = 28f * context.getResources().getDisplayMetrics().density * 0.85f;
        arrow.moveTo(2, 2);
        arrow.lineTo(22, 15);
        arrow.lineTo(13, 15);
        arrow.lineTo(18, 24);
        arrow.lineTo(14, 26);
        arrow.lineTo(9, 17);
        arrow.lineTo(3, 23);
        arrow.close();
        paint.setStrokeJoin(Paint.Join.ROUND);
        paint.setStrokeWidth(3);
    }

    /** flags：bit0 显示、bit1 按下；x/y 为 0..65535 的屏幕归一化坐标。必须在主线程调用。 */
    void state(int flags, int x, int y) {
        boolean v = (flags & 1) != 0;
        int w = getWidth(), h = getHeight();
        float nx = x / 65535f * Math.max(1, w - 1);
        float ny = y / 65535f * Math.max(1, h - 1);
        boolean p = (flags & 2) != 0;
        if (v == visible && p == pressed && nx == px && ny == py) return;
        visible = v;
        pressed = p;
        px = nx;
        py = ny;
        invalidate();
    }

    void hide() {
        if (visible) { visible = false; invalidate(); }
    }

    @Override protected void onDraw(Canvas canvas) {
        if (!visible) return;
        float w = getWidth(), h = getHeight();
        float s = size / 28f;
        boolean flipX = px + size >= w, flipY = py + size >= h;
        canvas.save();
        canvas.translate(px, py);
        canvas.scale(flipX ? -s : s, flipY ? -s : s);
        paint.setStyle(Paint.Style.STROKE);
        paint.setColor(0xff101820);
        canvas.drawPath(arrow, paint);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(pressed ? 0xff35ffb0 : 0xffffffff);
        canvas.drawPath(arrow, paint);
        canvas.restore();
    }
}
