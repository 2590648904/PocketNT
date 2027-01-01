package com.pocketnt.app;

import android.content.Context;
import android.os.Build;
import android.view.InputDevice;
import android.view.View;

/** One explicit mouse setting is shared by the phone panel and the external Windows view. */
final class MouseCapture {
    static final String PREF = "capture";

    static final String SPEED_PREF = "pointer speed";
    static final int MIN_SPEED = 25, MAX_SPEED = 300, DEFAULT_SPEED = 100;

    static int speedPercent(Context context) {
        int percent = context.getSharedPreferences("app", Context.MODE_PRIVATE).getInt(SPEED_PREF, DEFAULT_SPEED);
        return Math.max(MIN_SPEED, Math.min(MAX_SPEED, percent));
    }

    static float speed(Context context) {
        return speedPercent(context) / 100f;
    }

    private MouseCapture() { }

    static boolean hasMouse() {
        for (int id : InputDevice.getDeviceIds()) {
            InputDevice device = InputDevice.getDevice(id);
            if (device != null && !device.isVirtual() && (device.supportsSource(InputDevice.SOURCE_MOUSE)
                    || device.supportsSource(InputDevice.SOURCE_MOUSE_RELATIVE) || device.supportsSource(InputDevice.SOURCE_TOUCHPAD))) return true;
        }
        return false;
    }

    static void match(View view, boolean enabled) {
        if (view == null) return;
        boolean capture = enabled && view.isShown() && view.hasWindowFocus() && hasMouse();
        if (capture && !view.hasPointerCapture()) {
            view.requestFocus();
            // Android 17 can preserve trackpad fingers instead of converting them to a relative mouse.
            if (Build.VERSION.SDK_INT >= 37) view.requestPointerCapture(View.POINTER_CAPTURE_MODE_ABSOLUTE);
            else view.requestPointerCapture();
        } else if (!capture && view.hasPointerCapture()) view.releasePointerCapture();
    }
}
