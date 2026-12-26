package com.pocketnt.app;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.net.Uri;
import android.widget.Toast;

/** Where users find the project and each other. */
final class Help {
    private static final String DISCORD = "https://discord.gg/GJquA7AbEs";
    private static final String TELEGRAM = "https://t.me/pocketnt";

    private Help() { }

    static void show(Activity a) {
        CharSequence[] names = {a.getString(R.string.help_report), a.getString(R.string.help_updates, Updates.version(a)),
                a.getString(R.string.help_discord), a.getString(R.string.help_telegram)};
        Runnable[] does = {() -> Report.show(a), () -> Updates.lookNow(a), () -> open(a, DISCORD), () -> open(a, TELEGRAM)};
        new AlertDialog.Builder(a).setTitle(R.string.help)
                .setItems(names, (d, i) -> does[i].run())
                .setNegativeButton(R.string.close, null).show();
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
