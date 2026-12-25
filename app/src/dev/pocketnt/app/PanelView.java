package dev.pocketnt.app;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Rect;
import android.graphics.RectF;
import android.text.InputType;
import android.view.HapticFeedbackConstants;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.WindowInsets;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;

/**
 * Shows the Windows desktop the session host composes and turns touches and keys into
 * its input events. The desktop is letterboxed into the view; touch coordinates are mapped
 * back into desktop pixels. A tap clicks, a long press is the right button, a drag drags,
 * and two fingers scroll. Text an input method is still composing is drawn at the caret.
 */
final class PanelView extends View {
    private Link link;
    private Runnable touched = () -> { };
    private final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG);
    private final Paint textPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF dst = new RectF();
    private final int slop;
    private volatile Bitmap shown;
    private final Rect caret = new Rect();
    private String composing = "";

    // Gesture state, in desktop pixels.
    private float downX, downY, lastX, lastY;
    private boolean dragging, twoFinger, longPressed;
    private final Runnable longPress = this::onLongPress;
    private float wheelAccum;

    PanelView(Context ctx) {
        super(ctx);
        slop = ViewConfiguration.get(ctx).getScaledTouchSlop();
        setFocusable(true);
        setFocusableInTouchMode(true);
        setBackgroundColor(Color.BLACK);
    }

    /** Input goes to this link from now on. */
    void attach(Link l) {
        link = l;
    }

    /** Runs on each touch of the desktop. */
    void onTouched(Runnable r) {
        touched = r;
    }

    /** Shows this frame; called from the link's thread each time a part of it changed. */
    void show(Bitmap b) {
        shown = b;
        postInvalidateOnAnimation();
    }

    void setCaret(Rect r) {
        caret.set(r);
        invalidate();
    }

    @Override
    public WindowInsets onApplyWindowInsets(WindowInsets insets) {
        keyboardHeight = insets.getInsets(WindowInsets.Type.ime()).bottom;
        if (keyboardWanted && shownKeyboard && keyboardHeight == 0) keyboardWanted = false;  // swiped away
        shownKeyboard = keyboardHeight > 0;
        invalidate();
        return insets;
    }

    private void setComposing(String s) {
        composing = s;
        invalidate();
    }

    @Override
    protected void onDraw(Canvas canvas) {
        Bitmap b = shown;
        if (b == null) return;
        float scale = Math.min(getWidth() / (float) b.getWidth(), getHeight() / (float) b.getHeight());
        float w = b.getWidth() * scale, h = b.getHeight() * scale;
        float left = (getWidth() - w) / 2f, top = (getHeight() - h) / 2f;
        // Above the soft keyboard, enough of the desktop slides up to keep the caret in sight.
        float below = top + (caret.isEmpty() ? 0 : caret.bottom + 24) * scale - (getHeight() - keyboardHeight);
        if (keyboardHeight > 0 && below > 0) top -= below;
        dst.set(left, top, left + w, top + h);
        synchronized (b) {
            canvas.drawBitmap(b, null, dst, paint);
        }
        if (!composing.isEmpty()) drawComposing(canvas, scale);
    }

    /** What the input method composes, underlined at the caret, as Windows shows it inline. */
    private void drawComposing(Canvas canvas, float scale) {
        Rect at = caret.isEmpty() ? new Rect(0, 0, 1, 20) : caret;
        textPaint.setTextSize(at.height() * 0.8f * scale);
        Paint.FontMetrics m = textPaint.getFontMetrics();
        float w = textPaint.measureText(composing);
        float x = Math.max(dst.left, Math.min(dst.left + at.left * scale, dst.right - w));
        float top = dst.top + at.top * scale, bottom = dst.top + at.bottom * scale;
        textPaint.setColor(Color.WHITE);
        canvas.drawRect(x, top, x + w, bottom, textPaint);
        textPaint.setColor(Color.BLACK);
        canvas.drawText(composing, x, (top + bottom - m.ascent - m.descent) / 2f, textPaint);
        canvas.drawRect(x, bottom - Math.max(1, scale), x + w, bottom, textPaint);
    }

    private float toDesktopX(float x) {
        Bitmap b = shown;
        if (b == null || dst.width() == 0) return x;
        return (x - dst.left) * b.getWidth() / dst.width();
    }

    private float toDesktopY(float y) {
        Bitmap b = shown;
        if (b == null || dst.height() == 0) return y;
        return (y - dst.top) * b.getHeight() / dst.height();
    }

    private void onLongPress() {
        if (dragging || twoFinger || link == null) return;
        longPressed = true;
        performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);
        link.click((int) downX, (int) downY, 2);
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (link == null) return true;
        float x = toDesktopX(e.getX()), y = toDesktopY(e.getY());
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                requestFocus();
                touched.run();
                downX = lastX = x;
                downY = lastY = y;
                dragging = false;
                twoFinger = false;
                longPressed = false;
                postDelayed(longPress, ViewConfiguration.getLongPressTimeout());
                return true;
            case MotionEvent.ACTION_POINTER_DOWN:
                twoFinger = true;
                removeCallbacks(longPress);
                if (dragging) link.pointer((int) lastX, (int) lastY, 0);
                dragging = false;
                wheelAccum = 0;
                lastY = toDesktopY(avgY(e));
                return true;
            case MotionEvent.ACTION_MOVE:
                if (longPressed) return true;
                if (twoFinger) {
                    float ay = toDesktopY(avgY(e));
                    wheelAccum += ay - lastY;
                    lastY = ay;
                    // One notch per 40 desktop pixels; finger up scrolls content down.
                    while (Math.abs(wheelAccum) >= 40) {
                        // Fingers moving down pull the content down: the wheel turned away.
                        link.wheel(wheelAccum > 0 ? 120 : -120);
                        wheelAccum -= Math.signum(wheelAccum) * 40;
                    }
                } else if (!dragging && Math.hypot(e.getX() - screenX(downX), e.getY() - screenY(downY)) > slop) {
                    // A drag: press where the finger went down, then follow it.
                    dragging = true;
                    removeCallbacks(longPress);
                    link.pointer((int) downX, (int) downY, 0);
                    link.pointer((int) downX, (int) downY, 1);
                } else if (dragging) {
                    link.pointer((int) x, (int) y, 1);
                }
                lastX = x;
                if (!twoFinger) lastY = y;
                return true;
            case MotionEvent.ACTION_UP:
                removeCallbacks(longPress);
                if (twoFinger || longPressed) return true;
                if (dragging) {
                    link.pointer((int) x, (int) y, 1);
                    link.pointer((int) x, (int) y, 0);
                } else {
                    link.click((int) x, (int) y, 1);
                }
                return true;
            case MotionEvent.ACTION_CANCEL:
                removeCallbacks(longPress);
                if (dragging) link.pointer((int) lastX, (int) lastY, 0);
                dragging = false;
                return true;
            default:
                return true;
        }
    }

    private static float avgY(MotionEvent e) {
        float s = 0;
        for (int i = 0; i < e.getPointerCount(); i++) s += e.getY(i);
        return s / e.getPointerCount();
    }

    private float screenX(float dx) {
        Bitmap b = shown;
        return b == null ? dx : dst.left + dx * dst.width() / b.getWidth();
    }

    private float screenY(float dy) {
        Bitmap b = shown;
        return b == null ? dy : dst.top + dy * dst.height() / b.getHeight();
    }

    // ---- Keyboard ----

    private boolean keyboardWanted, shownKeyboard;
    private int keyboardHeight;

    void toggleKeyboard() {
        InputMethodManager imm = getContext().getSystemService(InputMethodManager.class);
        keyboardWanted = !keyboardWanted;
        if (keyboardWanted) {
            requestFocus();
            imm.restartInput(this);
            imm.showSoftInput(this, 0);
        } else {
            imm.hideSoftInputFromWindow(getWindowToken(), 0);
        }
    }

    /** Only the keyboard button brings the IME up; a tap on the desktop is a click. */
    @Override
    public boolean onCheckIsTextEditor() {
        return keyboardWanted;
    }

    @Override
    public InputConnection onCreateInputConnection(EditorInfo out) {
        if (!keyboardWanted) return null;
        out.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE
                | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS;
        out.imeOptions = EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_FLAG_NO_EXTRACT_UI
                | EditorInfo.IME_ACTION_NONE;
        return new BaseInputConnection(this, false) {
            // What the keyboard composes (pinyin, word suggestions) is drawn at the caret
            // and sent once the keyboard commits it.
            @Override
            public boolean setComposingText(CharSequence text, int newCursorPosition) {
                setComposing(text.toString());
                return true;
            }

            @Override
            public boolean finishComposingText() {
                String s = composing;
                setComposing("");
                if (!s.isEmpty()) send(s);
                return true;
            }

            @Override
            public boolean commitText(CharSequence text, int newCursorPosition) {
                setComposing("");
                send(text.toString());
                return true;
            }

            private void send(String s) {
                // Return arrives as "\n" from some keyboards; Windows edits want a key press.
                String[] lines = s.split("\n", -1);
                for (int i = 0; i < lines.length; i++) {
                    if (!lines[i].isEmpty()) link.text(lines[i]);
                    if (i < lines.length - 1) link.press(13);
                }
            }

            @Override
            public boolean deleteSurroundingText(int before, int after) {
                if (!composing.isEmpty()) {
                    setComposing("");
                    return true;
                }
                for (int i = 0; i < before; i++) link.press(8);
                for (int i = 0; i < after; i++) link.press(46);
                return true;
            }

            @Override
            public boolean sendKeyEvent(KeyEvent event) {
                if (event.getAction() == KeyEvent.ACTION_DOWN) PanelView.this.onKeyDown(event.getKeyCode(), event);
                return true;
            }
        };
    }

    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (link == null) return super.onKeyDown(keyCode, event);
        int vk = virtualKey(keyCode);
        boolean ctrl = event.isCtrlPressed();
        if (vk != 0) {
            link.press(vk);
            return true;
        }
        int ch = event.getUnicodeChar(event.getMetaState() & ~KeyEvent.META_CTRL_MASK);
        if (ch > 0) {
            if (ctrl) {
                // Ctrl+letter: the keys themselves, so accelerators see them.
                link.key(0x11, true);
                link.press(Character.toUpperCase(ch));
                link.key(0x11, false);
            } else {
                link.text(new String(Character.toChars(ch)));
            }
            return true;
        }
        return super.onKeyDown(keyCode, event);
    }

    /** Windows virtual-key codes of the keys that are not characters. */
    private static int virtualKey(int keyCode) {
        switch (keyCode) {
            case KeyEvent.KEYCODE_DEL: return 0x08;
            case KeyEvent.KEYCODE_TAB: return 0x09;
            case KeyEvent.KEYCODE_ENTER: return 0x0D;
            case KeyEvent.KEYCODE_ESCAPE: return 0x1B;
            case KeyEvent.KEYCODE_PAGE_UP: return 0x21;
            case KeyEvent.KEYCODE_PAGE_DOWN: return 0x22;
            case KeyEvent.KEYCODE_MOVE_END: return 0x23;
            case KeyEvent.KEYCODE_MOVE_HOME: return 0x24;
            case KeyEvent.KEYCODE_DPAD_LEFT: return 0x25;
            case KeyEvent.KEYCODE_DPAD_UP: return 0x26;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return 0x27;
            case KeyEvent.KEYCODE_DPAD_DOWN: return 0x28;
            case KeyEvent.KEYCODE_FORWARD_DEL: return 0x2E;
            default: return 0;
        }
    }
}
