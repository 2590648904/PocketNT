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
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.PointerIcon;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.WindowInsets;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;

import java.util.Map;
import java.util.TreeMap;

/**
 * Shows the Windows desktop the session host composes and turns touches and keys into
 * its input events. The desktop is letterboxed into the view; touch coordinates are mapped
 * back into desktop pixels. A tap clicks, a long press is the right button, a drag drags,
 * and two fingers scroll. A mouse and a keyboard work as on a PC. Text an input method is still composing is drawn at the caret.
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
        if (e.isFromSource(InputDevice.SOURCE_MOUSE)) return onMouse(e);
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

    /** A mouse: its buttons are the desktop's, and it is followed while none is down too. */
    private boolean onMouse(MotionEvent e) {
        if (link == null) return true;
        int action = e.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            requestFocus();
            touched.run();
        }
        if (action == MotionEvent.ACTION_SCROLL) {
            link.wheel(Math.round(e.getAxisValue(MotionEvent.AXIS_VSCROLL) * 120));
            return true;
        }
        int pressed = e.getButtonState(), buttons = 0;
        if ((pressed & MotionEvent.BUTTON_PRIMARY) != 0) buttons |= 1;
        if ((pressed & MotionEvent.BUTTON_SECONDARY) != 0) buttons |= 2;
        if ((pressed & MotionEvent.BUTTON_TERTIARY) != 0) buttons |= 4;
        if (action == MotionEvent.ACTION_CANCEL) buttons = 0;
        link.pointer((int) toDesktopX(e.getX()), (int) toDesktopY(e.getY()), buttons);
        return true;
    }

    @Override
    public boolean onGenericMotionEvent(MotionEvent e) {
        return e.isFromSource(InputDevice.SOURCE_MOUSE) ? onMouse(e) : super.onGenericMotionEvent(e);
    }

    /** The desktop has no pointer of its own, so Android's stays visible. */
    @Override
    public PointerIcon onResolvePointerIcon(MotionEvent e, int index) {
        return PointerIcon.getSystemIcon(getContext(), PointerIcon.TYPE_ARROW);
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
                if (event.getAction() == KeyEvent.ACTION_UP) PanelView.this.onKeyUp(event.getKeyCode(), event);
                return true;
            }
        };
    }

    private final Map<Integer, Integer> held = new TreeMap<>();  // Android's code and the key that is down

    /**
     * Keys go down and up as they are, so shortcuts and games see them. Windows has a US layout
     * here: a character that layout does not give the key is sent as text.
     */
    @Override
    public boolean onKeyDown(int keyCode, KeyEvent event) {
        if (link == null) return super.onKeyDown(keyCode, event);
        int vk = virtualKey(keyCode), plain = usCharacter(keyCode, false);
        boolean command = event.isCtrlPressed() || event.isMetaPressed()
                || (event.getMetaState() & KeyEvent.META_ALT_LEFT_ON) != 0;
        int ch = event.getUnicodeChar();
        if (ch > 0 && !command && (vk == 0 || plain != 0) && ch != usCharacter(keyCode, event.isShiftPressed())) {
            link.text(new String(Character.toChars(ch)));
            return true;
        }
        if (vk == 0) return super.onKeyDown(keyCode, event);
        held.put(keyCode, vk);
        link.key(vk, true);
        return true;
    }

    @Override
    public boolean onKeyUp(int keyCode, KeyEvent event) {
        Integer vk = held.remove(keyCode);
        if (vk == null || link == null) return super.onKeyUp(keyCode, event);
        link.key(vk, false);
        return true;
    }

    /** The window lost the focus: what was held will not be seen going up. */
    void releaseKeys() {
        for (int vk : held.values()) link.key(vk, false);
        held.clear();
    }

    private static final String PLAIN = ",./;'[]\\-=`", SHIFTED = "<>?:\"{}|_+~";
    private static final int[] MARKS = {
        KeyEvent.KEYCODE_COMMA, KeyEvent.KEYCODE_PERIOD, KeyEvent.KEYCODE_SLASH, KeyEvent.KEYCODE_SEMICOLON,
        KeyEvent.KEYCODE_APOSTROPHE, KeyEvent.KEYCODE_LEFT_BRACKET, KeyEvent.KEYCODE_RIGHT_BRACKET,
        KeyEvent.KEYCODE_BACKSLASH, KeyEvent.KEYCODE_MINUS, KeyEvent.KEYCODE_EQUALS, KeyEvent.KEYCODE_GRAVE,
    };
    private static final int[] MARK_KEYS = {0xBC, 0xBE, 0xBF, 0xBA, 0xDE, 0xDB, 0xDD, 0xDC, 0xBD, 0xBB, 0xC0};

    /** What a key types on a US keyboard, 0 for keys that are not characters. */
    private static int usCharacter(int keyCode, boolean shift) {
        if (keyCode >= KeyEvent.KEYCODE_A && keyCode <= KeyEvent.KEYCODE_Z)
            return (shift ? 'A' : 'a') + keyCode - KeyEvent.KEYCODE_A;
        if (keyCode >= KeyEvent.KEYCODE_0 && keyCode <= KeyEvent.KEYCODE_9)
            return (shift ? ")!@#$%^&*(" : "0123456789").charAt(keyCode - KeyEvent.KEYCODE_0);
        if (keyCode == KeyEvent.KEYCODE_SPACE) return ' ';
        for (int i = 0; i < MARKS.length; i++)
            if (MARKS[i] == keyCode) return (shift ? SHIFTED : PLAIN).charAt(i);
        return 0;
    }

    /** Windows' code of a key, 0 if it has none here. */
    private static int virtualKey(int keyCode) {
        if (keyCode >= KeyEvent.KEYCODE_A && keyCode <= KeyEvent.KEYCODE_Z) return 'A' + keyCode - KeyEvent.KEYCODE_A;
        if (keyCode >= KeyEvent.KEYCODE_0 && keyCode <= KeyEvent.KEYCODE_9) return '0' + keyCode - KeyEvent.KEYCODE_0;
        if (keyCode >= KeyEvent.KEYCODE_F1 && keyCode <= KeyEvent.KEYCODE_F12) return 0x70 + keyCode - KeyEvent.KEYCODE_F1;
        for (int i = 0; i < MARKS.length; i++)
            if (MARKS[i] == keyCode) return MARK_KEYS[i];
        switch (keyCode) {
            case KeyEvent.KEYCODE_DEL: return 0x08;
            case KeyEvent.KEYCODE_TAB: return 0x09;
            case KeyEvent.KEYCODE_NUMPAD_ENTER:
            case KeyEvent.KEYCODE_ENTER: return 0x0D;
            case KeyEvent.KEYCODE_SHIFT_LEFT:
            case KeyEvent.KEYCODE_SHIFT_RIGHT: return 0x10;
            case KeyEvent.KEYCODE_CTRL_LEFT:
            case KeyEvent.KEYCODE_CTRL_RIGHT: return 0x11;
            case KeyEvent.KEYCODE_ALT_LEFT: return 0x12;  // the right one types characters on many layouts
            case KeyEvent.KEYCODE_BREAK: return 0x13;
            case KeyEvent.KEYCODE_ESCAPE: return 0x1B;
            case KeyEvent.KEYCODE_SPACE: return 0x20;
            case KeyEvent.KEYCODE_PAGE_UP: return 0x21;
            case KeyEvent.KEYCODE_PAGE_DOWN: return 0x22;
            case KeyEvent.KEYCODE_MOVE_END: return 0x23;
            case KeyEvent.KEYCODE_MOVE_HOME: return 0x24;
            case KeyEvent.KEYCODE_DPAD_LEFT: return 0x25;
            case KeyEvent.KEYCODE_DPAD_UP: return 0x26;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return 0x27;
            case KeyEvent.KEYCODE_DPAD_DOWN: return 0x28;
            case KeyEvent.KEYCODE_SYSRQ: return 0x2C;
            case KeyEvent.KEYCODE_INSERT: return 0x2D;
            case KeyEvent.KEYCODE_FORWARD_DEL: return 0x2E;
            case KeyEvent.KEYCODE_META_LEFT:
            case KeyEvent.KEYCODE_META_RIGHT: return 0x5B;
            case KeyEvent.KEYCODE_MENU: return 0x5D;
            default: return 0;
        }
    }
}
