package dev.pocketnt.app;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.ComponentName;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.InsetDrawable;
import android.media.AudioManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;
import android.window.OnBackInvokedDispatcher;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.util.ArrayList;
import java.util.List;

public final class MainActivity extends Activity implements Link.Listener {
    private Kernel kernel;
    private Link link;
    private PanelView panel;
    private View bar;
    private final Handler main = new Handler(Looper.getMainLooper());

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        setVolumeControlStream(AudioManager.STREAM_MUSIC);
        kernel = new Kernel(this);
        if (Build.VERSION.SDK_INT >= 33) {
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                    OnBackInvokedDispatcher.PRIORITY_DEFAULT, this::onBackPressed);
        }
        // `adb shell am start -S -n dev.pocketnt.app/.MainActivity --ez import true`
        // (re)imports a pushed rootfs.tar, replacing an installed root.
        boolean reimport = getIntent().getBooleanExtra("import", false) && kernel.importTar().isFile();
        if (kernel.installed() && !reimport) {
            showPanel();
        } else {
            kernel.killStrays();
            showSetup(reimport);
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (clipboard != null) sendClipboard();
        if (askedForStorage) {
            askedForStorage = false;
            if (Environment.isExternalStorageManager() && panel != null && kernel.running() && !kernel.hasDriveD())
                new AlertDialog.Builder(this).setMessage("Drive D: will be there once Windows starts again.")
                        .setPositiveButton("Restart now", (d, w) -> {
                            kernel.stop();
                            launch(desktop());
                        })
                        .setNegativeButton("Later", null).show();
        }
    }

    /** The clipboard may only be read while the window has the focus. */
    @Override
    public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused && clipboard != null) sendClipboard();
        if (!focused && panel != null) panel.releaseKeys();
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        if (clipboard != null) clipboard.removePrimaryClipChangedListener(clipChanged);
        if (link != null) link.close();
        if (setup != null) setup.cancel();
        kernel.stop();
    }

    // ---- Setup ----

    private Setup setup;

    private void showSetup(boolean reimport) {
        setup = new Setup(this, kernel, () -> {
            setup = null;
            showPanel();
            askForStorage();
        });
        setContentView(setup.view());
        if (reimport) setup.importTar();
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == Setup.PICK && result == RESULT_OK && data != null && data.getData() != null && setup != null)
            setup.picked(data.getData());
    }

    // ---- The desktop ----

    private void showPanel() {
        kernel.killStrays();
        FrameLayout frame = new FrameLayout(this);
        frame.setBackgroundColor(Color.BLACK);
        panel = new PanelView(this);
        frame.addView(panel, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT));

        LinearLayout bar = new LinearLayout(this);
        bar.setOrientation(LinearLayout.VERTICAL);
        bar.setPadding(dp(6), dp(6), dp(6), dp(6));
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(0xB0101820);
        bg.setCornerRadius(dp(12));
        bar.setBackground(bg);
        bar.addView(barButton("Desktop", v -> launch(desktop())));
        bar.addView(barButton("Keyboard", v -> panel.toggleKeyboard()));
        View storage = barButton("Phone storage", v -> askForStorage());
        storage.setVisibility(Environment.isExternalStorageManager() ? View.GONE : View.VISIBLE);
        bar.addView(storage);
        bar.addView(barButton("Log", v -> showLog()));
        bar.setVisibility(View.GONE);
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.START | Gravity.CENTER_VERTICAL);
        lp.leftMargin = dp(24);
        frame.addView(bar, lp);
        // The bar would cover a part of the desktop: a handle at the edge shows and hides it.
        GradientDrawable grip = new GradientDrawable();
        grip.setColor(0x80FFFFFF);
        grip.setCornerRadius(dp(2));
        View handle = new View(this);
        handle.setBackground(new InsetDrawable(grip, dp(4), dp(8), dp(12), dp(8)));
        handle.setContentDescription("Show or hide the bar");
        handle.setOnClickListener(v -> bar.setVisibility(bar.getVisibility() == View.VISIBLE ? View.GONE : View.VISIBLE));
        frame.addView(handle, new FrameLayout.LayoutParams(dp(20), dp(80), Gravity.START | Gravity.CENTER_VERTICAL));
        panel.onTouched(() -> bar.setVisibility(View.GONE));
        this.bar = bar;
        getWindow().setDecorFitsSystemWindows(false);
        setContentView(frame);
        hideSystemBars();
        panel.requestFocus();
        clipboard = getSystemService(ClipboardManager.class);
        clipboard.addPrimaryClipChangedListener(clipChanged);
        // Once the view has its size, so the display can match it.
        String first = program(getIntent());
        panel.post(() -> {
            launch(first != null ? first : desktop());
            receive(getIntent());
        });
    }

    // ---- Files from and to other apps ----

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        if (panel == null) return;  // still setting up
        if (program(intent) != null) launch(program(intent));
        receive(intent);
    }

    /** A program to start instead of the desktop: for development, as any app could ask for it. */
    private String program(Intent intent) {
        boolean debug = (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
        return debug ? intent.getStringExtra("run") : null;
    }

    private void receive(Intent intent) {
        if ((intent.getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) != 0) return;  // done before
        String action = String.valueOf(intent.getAction());
        List<Uri> files = new ArrayList<>();
        switch (action) {
            case Intent.ACTION_VIEW:
                if (intent.getData() != null) files.add(intent.getData());
                break;
            case Intent.ACTION_SEND: {
                Uri one = intent.getParcelableExtra(Intent.EXTRA_STREAM);
                CharSequence text = intent.getCharSequenceExtra(Intent.EXTRA_TEXT);
                if (one != null) files.add(one);
                else if (text != null) {
                    link.clipboard(text.toString());
                    Toast.makeText(this, "The text is on Windows' clipboard.", Toast.LENGTH_LONG).show();
                }
                break;
            }
            case Intent.ACTION_SEND_MULTIPLE: {
                List<Uri> some = intent.getParcelableArrayListExtra(Intent.EXTRA_STREAM);
                if (some != null) files.addAll(some);
                break;
            }
            default:
        }
        files.removeIf(java.util.Objects::isNull);
        setIntent(new Intent());
        if (files.isEmpty()) return;
        boolean open = action.equals(Intent.ACTION_VIEW);
        String name = WindowsFiles.nameOf(this, files.get(0));
        if (!open || WindowsFiles.harmless(name)) {
            bring(files, open);
            return;
        }
        // Another app can send a program here without the user's doing.
        new AlertDialog.Builder(this).setTitle("Open " + name + " in Windows?")
                .setMessage("Programs can change and send your files. Open only what you trust.")
                .setPositiveButton("Open", (d, w) -> bring(files, true)).setNegativeButton("Cancel", null).show();
    }

    private void bring(List<Uri> files, boolean open) {
        Link to = link;
        boolean driveD = kernel.hasDriveD();
        new Thread(() -> {
            try {
                String last = null;
                for (Uri f : files) last = WindowsFiles.bring(this, f, driveD);
                to.start("pntshell.exe\t" + (open ? "run" : "show") + "\t" + last);
            } catch (IOException e) {
                main.post(() -> Toast.makeText(this, e.getMessage(), Toast.LENGTH_LONG).show());
            }
        }, "pocketnt-files").start();
    }

    @Override
    public void onHandOver(String verb, String what) {
        Log.i(Kernel.TAG, "to Android: " + verb);
        main.post(() -> {
            try {
                Intent i = WindowsFiles.intent(this, verb, what);
                if (verb.equals("open") && what.startsWith("http")) startActivity(i);
                else startActivity(Intent.createChooser(i, null).putExtra(Intent.EXTRA_EXCLUDE_COMPONENTS,
                        new ComponentName[] {getComponentName()}));
            } catch (IOException | ActivityNotFoundException e) {
                Toast.makeText(this, e.getMessage(), Toast.LENGTH_LONG).show();
            }
        });
    }

    private boolean askedForStorage;

    private void askForStorage() {
        new AlertDialog.Builder(this).setTitle("Phone storage")
                .setMessage("Windows can have the phone's files as drive D:, where every program can read and change them."
                        + " Android calls this \"All files access\".")
                .setPositiveButton("Allow", (d, w) -> {
                    askedForStorage = true;
                    try {
                        startActivity(new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                                Uri.parse("package:" + getPackageName())));
                    } catch (ActivityNotFoundException e) {
                        startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
                    }
                })
                .setNegativeButton("Not now", null).show();
    }

    /** Our shell, or Notepad with a root filesystem that was made without it. */
    private String desktop() {
        return new File(kernel.root(), "Windows/System32/pntshell.exe").isFile() ? "pntshell.exe" : "notepad.exe";
    }

    /**
     * Starts a program on the desktop. The session, a display 1280 pixels wide with the
     * view's aspect ratio, starts with the first one.
     */
    private void launch(String exe) {
        if (!kernel.running()) {
            int vw = Math.max(panel.getWidth(), 1), vh = Math.max(panel.getHeight(), 1);
            int w = 1280;
            int h = Math.max(600, Math.min(1600, Math.round(w * (float) vh / vw)));
            if (link != null) link.close();
            try {
                kernel.start(w, h);
            } catch (IOException e) {
                showError("Could not start pocketnt: " + e.getMessage());
                return;
            }
            link = new Link(kernel.socket(), this);
            panel.attach(link);
            shared = null;
            sendClipboard();
        }
        link.start(exe);
    }

    // ---- What the session tells us (on the link's thread) ----

    @Override
    public void onFrame(Bitmap frame) {
        panel.show(frame);
    }

    @Override
    public void onCaret(Rect caret) {
        main.post(() -> panel.setCaret(caret));
    }

    @Override
    public void onWindows(int count) {
    }

    /** The sound process, which runs as this app, gets the microphone once the user allows it. */
    @Override
    public void onRecording() {
        main.post(() -> {
            if (!isDestroyed() && checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED)
                requestPermissions(new String[] {Manifest.permission.RECORD_AUDIO}, 1);
        });
    }

    @Override
    public void onEnded(boolean restart) {
        kernel.finish();
        main.post(() -> {
            if (isDestroyed()) return;
            if (restart) launch(desktop());
            else finishAndRemoveTask();
        });
    }

    @Override
    public void onLost() {
        main.post(() -> {
            if (isDestroyed() || isFinishing()) return;
            new AlertDialog.Builder(this).setTitle("Windows stopped")
                    .setMessage("The session ended unexpectedly. The log may say why.")
                    .setCancelable(false)
                    .setPositiveButton("Start again", (d, w) -> {
                        kernel.stop();
                        launch(desktop());
                    })
                    .setNeutralButton("Log", (d, w) -> showLog())
                    .setNegativeButton("Close", (d, w) -> finishAndRemoveTask())
                    .show();
        });
    }

    /** Back hides the bar; without it, it leaves the app with Windows still running. */
    @Override
    public void onBackPressed() {
        if (bar != null && bar.getVisibility() == View.VISIBLE) bar.setVisibility(View.GONE);
        else if (setup != null && setup.working()) moveTaskToBack(true);
        else if (kernel.running()) moveTaskToBack(true);
        else finish();
    }

    @Override
    public void onClipboard(String text) {
        main.post(() -> {
            if (text.equals(shared)) return;  // our own, coming back
            shared = text;
            clipboard.setPrimaryClip(ClipData.newPlainText("PocketNT", text));
        });
    }

    private ClipboardManager clipboard;
    private final ClipboardManager.OnPrimaryClipChangedListener clipChanged = this::sendClipboard;
    private String shared;  // what both clipboards hold

    private void sendClipboard() {
        if (link == null || !clipboard.hasPrimaryClip()) return;
        ClipData clip = clipboard.getPrimaryClip();
        if (clip == null || clip.getItemCount() == 0) return;
        CharSequence c = clip.getItemAt(0).coerceToText(this);
        if (c == null || c.length() == 0 || c.length() > 100000) return;
        String text = c.toString().replace("\r", "");
        if (text.equals(shared)) return;
        shared = text;
        link.clipboard(text);
    }

    private void showLog() {
        StringBuilder sb = new StringBuilder();
        File log = kernel.log();
        try (FileInputStream in = new FileInputStream(log)) {
            long skip = Math.max(0, log.length() - 16384);
            in.skip(skip);
            sb.append(Link.readAll(in));
        } catch (IOException e) {
            sb.append(e.getMessage());
        }
        TextView t = text(sb.toString(), 11, 0xFFCFD8DC);
        t.setTypeface(android.graphics.Typeface.MONOSPACE);
        t.setTextIsSelectable(true);
        ScrollView s = new ScrollView(this);
        s.setBackgroundColor(0xFF101820);
        s.addView(t);
        new AlertDialog.Builder(this).setTitle("pocketnt log").setView(s)
                .setPositiveButton("Close", null).show();
    }

    private void showError(String msg) {
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(dp(24), dp(24), dp(24), dp(24));
        col.addView(text(msg, 15, 0xFFFF8A80));
        setContentView(col);
    }

    private void hideSystemBars() {
        WindowInsetsController c = getWindow().getInsetsController();
        if (c == null) return;
        c.hide(WindowInsets.Type.systemBars());
        c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
    }

    // ---- Small view helpers ----

    private TextView text(String s, int sp, int color) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        return t;
    }

    private View barButton(String label, View.OnClickListener l) {
        TextView t = text(label, 13, Color.WHITE);
        t.setPadding(dp(10), dp(8), dp(10), dp(8));
        t.setGravity(Gravity.CENTER);
        t.setOnClickListener(v -> {
            ((View) v.getParent()).setVisibility(View.GONE);
            l.onClick(v);
        });
        t.setFocusable(false);
        return t;
    }

    private int dp(int v) {
        return Math.round(v * getResources().getDisplayMetrics().density);
    }
}
