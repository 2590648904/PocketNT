package dev.pocketnt.app;

import android.Manifest;
import android.app.Activity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.Color;
import android.graphics.Rect;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.InsetDrawable;
import android.media.AudioManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.window.OnBackInvokedDispatcher;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.util.concurrent.Executors;

public final class MainActivity extends Activity implements Link.Listener {
    private Kernel kernel;
    private Link link;
    private PanelView panel;
    private View bar;
    private TextView status;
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
        boolean reimport = getIntent().getBooleanExtra("import", false) && importTar().isFile();
        if (kernel.installed() && !reimport) {
            showPanel();
        } else {
            kernel.killStrays();
            showSetup();
            if (reimport) runImport();
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (clipboard != null) sendClipboard();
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
        kernel.stop();
    }

    // ---- Setup: import a prepared Windows root ----

    private File importTar() {
        return new File(getExternalFilesDir(null), "rootfs.tar");
    }

    private void showSetup() {
        LinearLayout col = new LinearLayout(this);
        col.setOrientation(LinearLayout.VERTICAL);
        int pad = dp(24);
        col.setPadding(pad, pad, pad, pad);
        col.setBackgroundColor(0xFF101820);

        TextView title = text("PocketNT", 28, Color.WHITE);
        col.addView(title);
        col.addView(text("Runs Windows on ARM programs natively on Android. "
                + "No virtual machine, no instruction translation.", 15, 0xFFB0BEC5));

        status = text("", 14, 0xFFF2A541);
        status.setPadding(0, dp(16), 0, dp(16));
        col.addView(status);
        updateSetupStatus();

        Button imp = button("Import Windows files");
        imp.setOnClickListener(v -> runImport());
        col.addView(imp, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(0xFF101820);
        scroll.addView(col);
        setContentView(scroll);
    }

    private void updateSetupStatus() {
        File tar = importTar();
        if (tar.isFile()) {
            status.setText("Found " + tar.getAbsolutePath() + " (" + (tar.length() >> 20) + " MB), ready to import.");
        } else {
            status.setText("There are no Windows files yet. Make them with scripts/make_rootfs.py from Microsoft's"
                    + " Windows 11 ARM64 image, pack them as a tar file, and push it to:\n" + tar.getAbsolutePath());
        }
    }

    private void runImport() {
        File tar = importTar();
        if (!tar.isFile()) {
            updateSetupStatus();
            return;
        }
        status.setText("Importing (unpacking into the app's private files)…");
        Executors.newSingleThreadExecutor().execute(() -> {
            String err = null;
            try {
                File root = kernel.root();
                File tmp = new File(getFilesDir(), "rootfs.importing");
                deleteTree(tmp);
                if (!tmp.mkdirs()) throw new IOException("mkdir " + tmp);
                Process p = new ProcessBuilder("/system/bin/tar", "-xf", tar.getAbsolutePath(),
                        "-C", tmp.getAbsolutePath()).redirectErrorStream(true).start();
                String out = Link.readAll(p.getInputStream());
                if (p.waitFor() != 0) throw new IOException("tar: " + out);
                deleteTree(root);
                if (!tmp.renameTo(root)) throw new IOException("rename " + tmp);
                if (!tar.delete()) tar.deleteOnExit();
            } catch (IOException | InterruptedException e) {
                err = e.getMessage();
            }
            String fail = err;
            main.post(() -> {
                if (fail == null && kernel.installed()) showPanel();
                else status.setText("Import failed: " + fail);
            });
        });
    }

    private static void deleteTree(File f) {
        if (!java.nio.file.Files.isSymbolicLink(f.toPath())) {
            File[] kids = f.listFiles();
            if (kids != null) for (File k : kids) deleteTree(k);
        }
        f.delete();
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
        String first = getIntent().getStringExtra("run");
        panel.post(() -> launch(first != null ? first : desktop()));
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
            new android.app.AlertDialog.Builder(this).setTitle("Windows stopped")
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
        new android.app.AlertDialog.Builder(this).setTitle("pocketnt log").setView(s)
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

    private Button button(String label) {
        Button b = new Button(this);
        b.setText(label);
        b.setAllCaps(false);
        return b;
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
