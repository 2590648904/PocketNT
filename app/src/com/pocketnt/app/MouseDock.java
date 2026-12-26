package com.pocketnt.app;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;

/**
 * The dock of the virtual mouse: the left and the right button, with the wheel between them.
 * Pressing a button presses it at the pointer; sliding while it is held drags, as a mouse does.
 * Dragging the wheel scrolls, and holding it there goes on scrolling; a tap is the middle button.
 */
final class MouseDock extends View {
    private final PanelView panel;
    private final float density;
    private final int touchSlop;
    private final String leftLabel, rightLabel;
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint line = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF bg = new RectF(), leftRect = new RectF(), rightRect = new RectF(), wheelRect = new RectF();
    private final Path clip = new Path();

    private int activeId = -1;
    private int buttonBit;                 // the button a finger holds, 0 for none
    private int held;                      // buttons shown held: 1 left, 2 right
    private boolean dragging;
    private float downX, downY, lastX, lastY;

    private boolean onWheel;
    private boolean wheelScrolling;
    private float wheelStartY, wheelCurY, wheelLastY;
    private long wheelLastEventAt, wheelLastMoveAt, wheelLastTickAt;
    private float wheelVelEma, wheelOffset;

    MouseDock(Context ctx, PanelView panel) {
        super(ctx);
        this.panel = panel;
        density = ctx.getResources().getDisplayMetrics().density;
        touchSlop = ViewConfiguration.get(ctx).getScaledTouchSlop();
        leftLabel = ctx.getString(R.string.mouse_left);
        rightLabel = ctx.getString(R.string.mouse_right);
        fill.setStyle(Paint.Style.FILL);
        line.setStyle(Paint.Style.STROKE);
        line.setStrokeJoin(Paint.Join.ROUND);
        text.setTextAlign(Paint.Align.CENTER);
        text.setTextSize(13 * ctx.getResources().getDisplayMetrics().scaledDensity);
        setFocusable(false);
        setFocusableInTouchMode(false);
        setContentDescription(ctx.getString(R.string.mouse_dock));
    }

    @Override
    protected void onMeasure(int widthSpec, int heightSpec) {
        setMeasuredDimension(resolveSize(Math.round(dp(196)), widthSpec), resolveSize(Math.round(dp(84)), heightSpec));
    }

    private void layout() {
        bg.set(0, 0, getWidth(), getHeight());
        float pad = dp(10), gap = dp(6), wheelW = dp(26), top = dp(12);
        float side = Math.max(0, (getWidth() - 2 * pad - wheelW - 2 * gap) / 2);
        float bottom = getHeight() - top;
        leftRect.set(pad, top, pad + side, bottom);
        wheelRect.set(leftRect.right + gap, top + dp(6), leftRect.right + gap + wheelW, bottom - dp(6));
        rightRect.set(wheelRect.right + gap, top, wheelRect.right + gap + side, bottom);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        layout();
        float round = dp(26);
        fill.setColor(0xD015161B);
        canvas.drawRoundRect(bg, round, round, fill);
        line.setColor(0x40FFFFFF);
        line.setStrokeWidth(dp(1));
        canvas.drawRoundRect(bg, round, round, line);
        drawButton(canvas, leftRect, leftLabel, (held & 1) != 0);
        drawButton(canvas, rightRect, rightLabel, (held & 2) != 0);
        drawWheel(canvas);
    }

    private void drawButton(Canvas canvas, RectF r, String label, boolean down) {
        float round = dp(18);
        fill.setColor(down ? 0x663B82F6 : 0x33101014);
        canvas.drawRoundRect(r, round, round, fill);
        line.setColor(down ? 0xAA60A5FA : 0x40FFFFFF);
        line.setStrokeWidth(dp(1));
        canvas.drawRoundRect(r, round, round, line);
        text.setColor(0xFFF4F4F5);
        Paint.FontMetrics fm = text.getFontMetrics();
        canvas.drawText(label, r.centerX(), r.centerY() - (fm.ascent + fm.descent) / 2f, text);
    }

    private void drawWheel(Canvas canvas) {
        float round = wheelRect.width() / 2f;
        fill.setColor(onWheel ? 0x553B82F6 : 0x55101014);
        canvas.drawRoundRect(wheelRect, round, round, fill);
        line.setColor(onWheel ? 0xAA60A5FA : 0x40FFFFFF);
        line.setStrokeWidth(dp(onWheel ? 1.4f : 1f));
        canvas.drawRoundRect(wheelRect, round, round, line);
        // Ridges that move with the scroll.
        canvas.save();
        clip.reset();
        clip.addRoundRect(wheelRect, round, round, Path.Direction.CW);
        canvas.clipPath(clip);
        line.setColor(0x59FFFFFF);
        line.setStrokeWidth(dp(1.2f));
        float step = dp(6), span = dp(24);
        float start = wheelRect.top + ((wheelOffset % span) + span) % span - span;
        for (float y = start; y < wheelRect.bottom; y += step)
            canvas.drawLine(wheelRect.left + dp(4), y, wheelRect.right - dp(4), y, line);
        canvas.restore();
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN: {
                layout();
                float x = e.getX(), y = e.getY();
                if (leftRect.contains(x, y)) pressButton(1, x, y);
                else if (rightRect.contains(x, y)) pressButton(2, x, y);
                else if (wheelRect.contains(x, y)) pressWheel(y);
                else return false;
                activeId = e.getPointerId(0);
                return true;
            }
            case MotionEvent.ACTION_MOVE: {
                int index = activeId >= 0 ? e.findPointerIndex(activeId) : -1;
                if (index < 0) return true;
                float x = e.getX(index), y = e.getY(index);
                if (buttonBit != 0) moveButton(x, y);
                else if (onWheel) moveWheel(y);
                return true;
            }
            case MotionEvent.ACTION_POINTER_UP:
                if (e.getPointerId(e.getActionIndex()) == activeId) finish(true);
                return true;
            case MotionEvent.ACTION_UP:
                finish(true);
                return true;
            case MotionEvent.ACTION_CANCEL:
                finish(false);
                return true;
            default:
                return true;
        }
    }

    private void pressButton(int bit, float x, float y) {
        buttonBit = bit;
        held |= bit;
        dragging = false;
        downX = lastX = x;
        downY = lastY = y;
        panel.mouseButtonDown(bit);
        invalidate();
    }

    private void moveButton(float x, float y) {
        if (!dragging) {
            if (Math.hypot(x - downX, y - downY) < touchSlop) return;
            dragging = true;
            lastX = x;
            lastY = y;
            return;
        }
        float dx = x - lastX, dy = y - lastY;
        lastX = x;
        lastY = y;
        if (dx != 0 || dy != 0) panel.mouseDrag(dx, dy);
    }

    private void pressWheel(float y) {
        onWheel = true;
        wheelScrolling = false;
        wheelStartY = wheelCurY = wheelLastY = y;
        long now = SystemClock.uptimeMillis();
        wheelLastEventAt = wheelLastMoveAt = wheelLastTickAt = now;
        wheelVelEma = 0;
        invalidate();
    }

    private void moveWheel(float y) {
        float dy = y - wheelLastY;
        wheelCurY = y;
        long now = SystemClock.uptimeMillis();
        if (!wheelScrolling) {
            if (Math.abs(y - wheelStartY) < dp(4)) return;
            wheelScrolling = true;
            wheelLastTickAt = now;
            postOnAnimation(wheelAuto);
        }
        long gap = now - wheelLastEventAt;
        wheelLastEventAt = now;
        if (gap > 90) wheelVelEma = 0;
        if (Math.abs(dy) >= 0.5f) {
            wheelLastMoveAt = now;
            float dt = Math.max(4, Math.min(80, gap));
            float inst = Math.abs(dy) / density / dt;
            wheelVelEma = wheelVelEma > 0 ? wheelVelEma * 0.6f + inst * 0.4f : inst;
        }
        wheelLastY = y;
        wheelOffset += dy;
        float dirGain = dy > 0 ? 1.45f : 1f;
        panel.dockWheel(dy * 2.2f * dirGain * wheelAccel(wheelVelEma));
        invalidate();
    }

    private final Runnable wheelAuto = this::autoWheel;

    /** A wheel held past its travel keeps scrolling, the further the faster. */
    private void autoWheel() {
        if (!onWheel || !wheelScrolling || !isAttachedToWindow()) return;
        long now = SystemClock.uptimeMillis();
        float dt = Math.min(0.05f, Math.max(0f, (now - wheelLastTickAt) / 1000f));
        wheelLastTickAt = now;
        float offsetDp = (wheelCurY - wheelStartY) / density;
        float absOffset = Math.abs(offsetDp) * (offsetDp > 0 ? 1.35f : 1f);
        if (absOffset >= 20 && now - wheelLastMoveAt >= 280 && dt > 0) {
            float excess = Math.min(48, absOffset - 20);
            float speed = 110 + excess * 9;  // dp a second
            float step = (float) Math.signum(offsetDp) * speed * dt;
            wheelOffset = (wheelOffset + step * density) % dp(24);
            panel.dockWheel(step * density);
            invalidate();
        }
        postOnAnimation(wheelAuto);
    }

    private static float wheelAccel(float speedDpPerMs) {
        float t = Math.max(0, Math.min(1, (speedDpPerMs - 0.18f) / 1.32f));
        t = t * t * (3 - 2 * t);
        return 1 + 1.4f * t;
    }

    private void finish(boolean up) {
        if (buttonBit != 0) {
            int bit = buttonBit;
            buttonBit = 0;
            held &= ~bit;
            dragging = false;
            panel.mouseButtonUp(bit);
        }
        if (onWheel) {
            boolean tap = up && !wheelScrolling;
            onWheel = false;
            wheelScrolling = false;
            if (tap) panel.clickButton(4);
        }
        activeId = -1;
        invalidate();
    }

    private float dp(float v) {
        return v * density;
    }

    @Override
    protected void onDetachedFromWindow() {
        finish(false);
        super.onDetachedFromWindow();
    }
}
