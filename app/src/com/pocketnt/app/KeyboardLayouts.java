package com.pocketnt.app;

import android.app.AlertDialog;
import android.content.Context;
import android.content.SharedPreferences;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/** Adds keyboards from System32 without replacing the user's Windows preload list. */
final class KeyboardLayouts {
    private static final String PREF = "extra keyboards";
    private static final String CTRL_SHIFT = "ctrl shift switches keyboards";
    private static final String[][] LAYOUTS = {
        {"00000409", "English (US)"},
        {"00020409", "English (US International)"},
        {"0000040D", "Hebrew (עברית)"},
        {"0002040D", "Hebrew Standard (עברית)"},
        {"0003040D", "Hebrew Standard 2018 (עברית)"},
        {"00000401", "العربية"},
        {"00000405", "Čeština"},
        {"00000407", "Deutsch"},
        {"0000040A", "Español"},
        {"0000040C", "Français"},
        {"00000410", "Italiano"},
        {"00000415", "Polski"},
        {"00000416", "Português (Brasil)"},
        {"00010418", "Română"},
        {"00000419", "Русский"},
        {"0000041E", "ไทย"},
        {"0000041F", "Türkçe"},
        {"00020422", "Українська"},
    };

    private static SharedPreferences prefs(Context ctx) {
        return ctx.getSharedPreferences("app", Context.MODE_PRIVATE);
    }

    static String setting(Context ctx) {
        return prefs(ctx).getString(PREF, "");
    }

    static boolean switchWithCtrlShift(Context ctx) {
        return prefs(ctx).getBoolean(CTRL_SHIFT, false);
    }

    static String name(int klid) {
        String id = String.format(java.util.Locale.ROOT, "%08X", klid);
        for (String[] layout : LAYOUTS)
            if (layout[0].equals(id)) return layout[1];
        return id;
    }

    static void show(MainActivity a) {
        List<String> before = Arrays.asList(setting(a).split(","));
        String[] names = new String[LAYOUTS.length + 1];
        boolean[] checked = new boolean[names.length];
        names[0] = a.getString(R.string.keyboard_ctrl_shift);
        checked[0] = switchWithCtrlShift(a);
        for (int i = 0; i < LAYOUTS.length; ++i) {
            names[i + 1] = LAYOUTS[i][1];
            checked[i + 1] = before.contains(LAYOUTS[i][0]);
        }
        new AlertDialog.Builder(a).setTitle(R.string.keyboard_layouts)
                .setMultiChoiceItems(names, checked, (d, i, on) -> checked[i] = on)
                .setNegativeButton(R.string.cancel, null)
                .setPositiveButton(R.string.features_keep, (d, w) -> {
                    List<String> selected = new ArrayList<>();
                    for (int i = 0; i < LAYOUTS.length; ++i)
                        if (checked[i + 1]) selected.add(LAYOUTS[i][0]);
                    String value = String.join(",", selected);
                    if (value.equals(setting(a)) && checked[0] == switchWithCtrlShift(a)) return;
                    prefs(a).edit().putString(PREF, value).putBoolean(CTRL_SHIFT, checked[0]).apply();
                    new AlertDialog.Builder(a).setMessage(R.string.keyboard_layouts_restart)
                            .setPositiveButton(R.string.drive_restart, (dialog, which) -> a.restart())
                            .setNegativeButton(R.string.later, null).show();
                }).show();
    }
}
