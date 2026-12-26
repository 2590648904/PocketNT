package com.pocketnt.app;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.net.Uri;
import android.widget.Toast;

/** Where users find the project and each other. */
final class Help {
    private static final String ISSUES = "https://github.com/everettjf/PocketNT/issues";
    private static final String DISCORD = "https://discord.gg/GJquA7AbEs";
    private static final String TELEGRAM = "https://t.me/pocketnt";

    private Help() { }

    static void show(Activity a) {
        String[] pages = {ISSUES, DISCORD, TELEGRAM};
        CharSequence[] names = {a.getString(R.string.help_report), a.getString(R.string.help_discord), a.getString(R.string.help_telegram)};
        new AlertDialog.Builder(a).setTitle(R.string.help)
                .setItems(names, (d, i) -> open(a, pages[i]))
                .setNegativeButton(R.string.close, null).show();
    }

    static void report(Activity a) {
        open(a, ISSUES);
    }

    /** Opens a web page in the browser, or the app that has it. */
    static void open(Activity a, String page) {
        try {
            a.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(page)));
        } catch (ActivityNotFoundException e) {
            Toast.makeText(a, a.getString(R.string.error_no_browser, page), Toast.LENGTH_LONG).show();
        }
    }
}
