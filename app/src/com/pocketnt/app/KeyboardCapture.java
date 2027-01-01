package com.pocketnt.app;

import android.accessibilityservice.AccessibilityService;
import android.accessibilityservice.AccessibilityServiceInfo;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.provider.Settings;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityManager;

import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.Map;

/** Before Android 17, a user-enabled input filter can receive shortcuts before Android's policy does. */
public final class KeyboardCapture extends AccessibilityService {
    private static final String PREF = "keyboard capture";
    private static final ArrayList<WeakReference<View>> views = new ArrayList<>();
    private final Map<Long, Press> pressed = new HashMap<>();
    private final Handler main = new Handler(Looper.getMainLooper());

    private final class Press {
        final WeakReference<View> view;
        KeyEvent down;
        int repeats;
        final Runnable repeat = this::repeat;

        Press(View view, KeyEvent event) {
            this.view = new WeakReference<>(view);
            down = new KeyEvent(event);
            if (!KeyEvent.isModifierKey(event.getKeyCode()))
                main.postDelayed(repeat, ViewConfiguration.getKeyRepeatTimeout());
        }

        void repeat() {
            View target = view.get();
            if (!getSharedPreferences("app", MODE_PRIVATE).getBoolean(PREF, true) || !ready(target)) {
                if (target != null) ((Target) target).releaseCapturedKeys();
                stop();
                return;
            }
            // Consumed keys never reach InputDispatcher, where Android would normally generate repeats.
            KeyEvent event = KeyEvent.changeTimeRepeat(down, SystemClock.uptimeMillis(), ++repeats);
            ((Target) target).capturedKey(event);
            main.postDelayed(repeat, ViewConfiguration.getKeyRepeatDelay());
        }

        void stop() {
            main.removeCallbacks(repeat);
            down = null;
            view.clear();
        }
    }
    private static WeakReference<KeyboardCapture> service = new WeakReference<>(null);

    interface Target {
        boolean acceptsCapturedKeys();
        boolean capturedKey(KeyEvent event);
        void releaseCapturedKeys();
    }

    static void watch(View view) {
        views.removeIf(ref -> ref.get() == null);
        views.add(new WeakReference<>(view));
    }

    private static boolean ready(View view) {
        return view != null && view.isShown() && view.hasWindowFocus()
                && ((Target) view).acceptsCapturedKeys();
    }

    @Override
    protected void onServiceConnected() {
        service = new WeakReference<>(this);
    }

    @Override
    protected boolean onKeyEvent(KeyEvent event) {
        long key = ((long) event.getDeviceId() << 32) | (event.getKeyCode() & 0xffffffffL);
        Press previous = pressed.get(key);
        // Finish a consumed press even after focus or the preference changed. Android must not see an orphan release.
        if (previous != null) {
            View view = previous.view.get();
            if (getSharedPreferences("app", MODE_PRIVATE).getBoolean(PREF, true) && ready(view)) ((Target) view).capturedKey(event);
            else if (view != null) ((Target) view).releaseCapturedKeys();
            if (event.getAction() == KeyEvent.ACTION_UP) {
                pressed.remove(key);
                previous.stop();
            }
            return true;
        }
        if (Build.VERSION.SDK_INT >= 37 || event.getAction() != KeyEvent.ACTION_DOWN
                || !PanelView.fromKeyboard(event) || !getSharedPreferences("app", MODE_PRIVATE).getBoolean(PREF, true)) return false;
        for (int i = views.size() - 1; i >= 0; --i) {
            View view = views.get(i).get();
            if (view == null) views.remove(i);
            else if (ready(view) && ((Target) view).capturedKey(event)) {
                pressed.put(key, new Press(view, event));
                return true;
            }
        }
        return false;
    }

    @Override
    public void onAccessibilityEvent(AccessibilityEvent event) { }

    @Override
    public void onInterrupt() {
        release();
    }

    @Override
    public boolean onUnbind(Intent intent) {
        release();
        pressed.clear();
        if (service.get() == this) service.clear();
        return super.onUnbind(intent);
    }

    private void release() {
        for (Press press : pressed.values()) {
            View view = press.view.get();
            if (view != null) ((Target) view).releaseCapturedKeys();
            press.stop();
        }
    }

    private static boolean enabled(Context context) {
        AccessibilityManager manager = context.getSystemService(AccessibilityManager.class);
        ComponentName ours = new ComponentName(context, KeyboardCapture.class);
        for (AccessibilityServiceInfo info : manager.getEnabledAccessibilityServiceList(AccessibilityServiceInfo.FEEDBACK_ALL_MASK)) {
            android.content.pm.ServiceInfo s = info.getResolveInfo().serviceInfo;
            if (ours.equals(new ComponentName(s.packageName, s.name))) return true;
        }
        return false;
    }

    static void show(Activity activity) {
        boolean enabled = enabled(activity);
        boolean on = enabled && activity.getSharedPreferences("app", MODE_PRIVATE).getBoolean(PREF, true);
        new AlertDialog.Builder(activity).setTitle(R.string.bar_capture_keyboard)
                .setMessage(on ? R.string.keyboard_capture_enabled : R.string.keyboard_capture_description)
                .setNegativeButton(R.string.cancel, null)
                .setPositiveButton(on ? R.string.keyboard_capture_disable : R.string.keyboard_capture_enable, (d, which) -> {
                    activity.getSharedPreferences("app", MODE_PRIVATE).edit().putBoolean(PREF, !on).apply();
                    KeyboardCapture current = service.get();
                    if (on && current != null) current.release();
                    if (!on && !enabled) activity.startActivity(new Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS));
                }).show();
    }
}
