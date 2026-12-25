package dev.pocketnt.app;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.graphics.Color;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.util.Log;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileDescriptor;
import java.io.IOException;
import java.io.InputStreamReader;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;
import java.util.function.Consumer;

/**
 * The first screen: makes the Windows files from an image the user has from Microsoft. libpntsetup.so
 * (setup/ in the repository) reads it and unpacks what PocketNT uses.
 */
final class Setup {
    static final int PICK = 2;  // the request code of the file chooser
    private static final String DOWNLOAD = "https://www.microsoft.com/software-download/windows11arm64";

    private final Activity activity;
    private final Kernel kernel;
    private final Runnable done;
    private final Handler main = new Handler(Looper.getMainLooper());

    private TextView status;
    private ProgressBar progress;
    private Button download, choose, cancel, ready;
    private volatile Process process;
    private volatile boolean cancelled, working;

    Setup(Activity activity, Kernel kernel, Runnable done) {
        this.activity = activity;
        this.kernel = kernel;
        this.done = done;
    }

    boolean working() {
        return working;
    }

    View view() {
        LinearLayout col = new LinearLayout(activity);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(dp(32), dp(24), dp(32), dp(24));
        col.setGravity(Gravity.CENTER_VERTICAL);

        col.addView(text("PocketNT", 28, Color.WHITE));
        TextView about = text("Runs Windows on ARM programs on Android. For this it needs Windows 11 for Arm, which is not"
                + " part of the app:\n\n"
                + "1.  Download the ISO file from Microsoft, about 5 GB, with this phone or any other device. Take the"
                + " one for Arm, in the language you want.\n"
                + "2.  Choose the file here. PocketNT takes what it needs, another 5 GB, which is a matter of minutes."
                + " You can delete the ISO file afterwards.\n\n"
                + "Microsoft's license terms apply to Windows.", 15, 0xFFB0BEC5);
        about.setPadding(0, dp(8), 0, dp(16));
        col.addView(about);

        LinearLayout row = new LinearLayout(activity);
        row.addView(download = button("Microsoft's download page", v -> openPage()));
        row.addView(choose = button("Choose the file", v -> pick()));
        row.addView(ready = button("Import rootfs.tar", v -> importTar()));
        row.addView(cancel = button("Cancel", v -> cancel()));
        col.addView(row);

        progress = new ProgressBar(activity, null, android.R.attr.progressBarStyleHorizontal);
        progress.setMax(1000);
        LinearLayout.LayoutParams wide = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        wide.topMargin = dp(12);
        col.addView(progress, wide);
        status = text("", 15, 0xFFF2A541);
        status.setPadding(0, dp(8), 0, 0);
        col.addView(status);
        idle("");

        ScrollView scroll = new ScrollView(activity);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(0xFF101820);
        scroll.setFitsSystemWindows(true);
        scroll.addView(col);
        return scroll;
    }

    private void idle(String message) {
        working = false;
        activity.getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        status.setText(message);
        progress.setVisibility(View.GONE);
        cancel.setVisibility(View.GONE);
        download.setVisibility(View.VISIBLE);
        choose.setVisibility(View.VISIBLE);
        ready.setVisibility(kernel.importTar().isFile() ? View.VISIBLE : View.GONE);
    }

    private void busy(String message) {
        working = true;
        current = this;
        cancelled = false;
        activity.getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        status.setText(message);
        progress.setIndeterminate(true);
        progress.setVisibility(View.VISIBLE);
        cancel.setVisibility(View.VISIBLE);
        download.setVisibility(View.GONE);
        choose.setVisibility(View.GONE);
        ready.setVisibility(View.GONE);
    }

    private void openPage() {
        try {
            activity.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(DOWNLOAD)));
        } catch (ActivityNotFoundException e) {
            status.setText("There is no browser. The page is " + DOWNLOAD);
        }
    }

    private void pick() {
        // Image files have no type of their own that every file manager knows.
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
        try {
            activity.startActivityForResult(i, PICK);
        } catch (ActivityNotFoundException e) {
            status.setText("This phone has no app to choose files with.");
        }
    }

    private static Setup current;

    /** The user closed the app. */
    static void abandon() {
        if (current != null) current.cancel();
    }

    void cancel() {
        cancelled = true;
        Process p = process;
        if (p != null) p.destroy();
    }

    // ---- The image ----

    /** The file the user chose. */
    void picked(Uri file) {
        busy("Looking into the file…");
        inBackground(() -> {
            List<String[]> editions = new ArrayList<>();
            boolean windows = false;
            for (String line : tool(file, null, "list", "-")) {
                String[] f = line.split("\t", -1);  // index, id, name, language, architecture, build, type
                if (f.length < 7 || !f[6].equals("Client")) continue;
                windows = true;
                if (f[4].equals("12")) editions.add(f);
            }
            if (editions.isEmpty()) {
                throw new IOException(windows ? "This Windows is for PCs with Intel or AMD processors. PocketNT needs"
                        + " Windows 11 for Arm." : "There is no Windows 11 in this file.");
            }
            main.post(() -> {
                idle("");
                if (!activity.isFinishing()) ask(file, editions);
            });
        });
    }

    private void ask(Uri file, List<String[]> editions) {
        LinearLayout col = new LinearLayout(activity);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(dp(24), dp(12), dp(24), 0);
        RadioGroup group = new RadioGroup(activity);
        for (int i = 0; i < editions.size(); i++) {
            String[] e = editions.get(i);
            RadioButton b = new RadioButton(activity);
            b.setId(i + 1);
            b.setText(String.format("%s (%s, %s)", e[2], e[3], e[5]));
            group.addView(b);
            if (i == 0 || e[1].equals("Professional")) group.check(i + 1);
        }
        CheckBox edge = new CheckBox(activity);
        edge.setText("With Microsoft Edge, another 0.7 GB");
        edge.setChecked(true);
        col.addView(group);
        col.addView(edge);
        ScrollView scroll = new ScrollView(activity);
        scroll.addView(col);
        new AlertDialog.Builder(activity).setTitle("Which edition?").setView(scroll)
                .setPositiveButton("Install", (d, w) ->
                        install(file, editions.get(Math.max(group.getCheckedRadioButtonId(), 1) - 1)[0], edge.isChecked()))
                .setNegativeButton("Cancel", null).show();
    }

    private void install(Uri file, String edition, boolean edge) {
        busy("Unpacking Windows…");
        SessionService.startSetup(activity);
        inBackground(() -> {
            File tmp = fresh();
            long[] total = {0};
            List<String> args = new ArrayList<>(Arrays.asList("install", "-", edition, tmp.getAbsolutePath()));
            if (edge) args.add("--edge");
            tool(file, line -> {
                if (line.startsWith("total ")) total[0] = Long.parseLong(line.substring(6));
                if (!line.startsWith("done ") || total[0] == 0) return;
                long at = Long.parseLong(line.substring(5));
                main.post(() -> {
                    progress.setIndeterminate(false);
                    progress.setProgress((int) (at * 1000 / total[0]));
                    status.setText(String.format(Locale.ROOT, "Unpacking Windows: %.1f of %.1f GB", at / 1e9, total[0] / 1e9));
                });
            }, args.toArray(new String[0]));
            finish(tmp);
        });
    }

    /** Runs pntsetup with the file as its standard input, and returns the lines it wrote. */
    private List<String> tool(Uri file, Consumer<String> each, String... args) throws IOException, InterruptedException {
        List<String> cmd = new ArrayList<>();
        cmd.add(new File(activity.getApplicationInfo().nativeLibraryDir, "libpntsetup.so").getAbsolutePath());
        cmd.addAll(Arrays.asList(args));
        List<String> lines = new ArrayList<>();
        Process p;
        // The file may be opened by this process only: it hands the descriptor on.
        try (ParcelFileDescriptor f = activity.getContentResolver().openFileDescriptor(file, "r")) {
            if (f == null) throw new IOException("The file cannot be opened.");
            synchronized (Setup.class) {
                FileDescriptor none = null;
                try {
                    Os.dup2(f.getFileDescriptor(), 0);
                    p = new ProcessBuilder(cmd).redirectInput(ProcessBuilder.Redirect.INHERIT).redirectErrorStream(true).start();
                } finally {
                    none = Os.open("/dev/null", OsConstants.O_RDONLY, 0);
                    Os.dup2(none, 0);
                    Os.close(none);
                }
            }
        } catch (ErrnoException | SecurityException e) {
            throw new IOException("The file cannot be opened: " + e.getMessage());
        }
        process = p;
        if (cancelled) p.destroy();
        String error = null;
        try (BufferedReader in = new BufferedReader(new InputStreamReader(p.getInputStream(), StandardCharsets.UTF_8))) {
            for (String line; (line = in.readLine()) != null; ) {
                if (line.startsWith("error ")) error = line.substring(6);
                else if (each != null) each.accept(line);
                else lines.add(line);
            }
        } catch (IOException e) {
            if (!cancelled) throw e;
        }
        int code = p.waitFor();
        process = null;
        if (cancelled) throw new InterruptedException();
        if (error != null) throw new IOException(error);
        if (code != 0) throw new IOException("Unpacking ended with code " + code + ".");
        return lines;
    }

    // ---- A root made on a computer ----

    void importTar() {
        busy("Importing rootfs.tar…");
        SessionService.startSetup(activity);
        inBackground(() -> {
            File tar = kernel.importTar(), tmp = fresh();
            Process p = process = new ProcessBuilder("/system/bin/tar", "-xf", tar.getAbsolutePath(), "-C",
                    tmp.getAbsolutePath()).redirectErrorStream(true).start();
            String out;
            try {
                out = Link.readAll(p.getInputStream());
            } catch (IOException e) {
                out = e.getMessage();
            }
            int code = p.waitFor();
            process = null;
            if (cancelled) throw new InterruptedException();
            if (code != 0) throw new IOException("tar: " + out);
            finish(tmp);
            if (!tar.delete()) tar.deleteOnExit();
        });
    }

    // ---- Both ----

    private File fresh() throws IOException {
        File tmp = kernel.newRoot();
        Kernel.deleteTree(tmp);
        if (!tmp.mkdirs()) throw new IOException("mkdir " + tmp);
        return tmp;
    }

    private void finish(File tmp) throws IOException {
        File root = kernel.root();
        Kernel.deleteTree(root);
        if (!tmp.renameTo(root)) throw new IOException("rename " + tmp);
        if (!kernel.installed()) throw new IOException("These are not the files PocketNT needs.");
        kernel.updatePrograms();
        main.post(() -> {
            idle("");
            if (activity.isDestroyed()) SessionService.stop(activity);
            else done.run();
        });
    }

    private interface Work {
        void run() throws IOException, InterruptedException;
    }

    private void inBackground(Work work) {
        new Thread(() -> {
            String message;
            try {
                work.run();
                return;
            } catch (InterruptedException e) {
                message = "Cancelled.";
            } catch (IOException | RuntimeException e) {
                Log.i(Kernel.TAG, "setup", e);
                message = e.getMessage();
            }
            process = null;
            Kernel.deleteTree(kernel.newRoot());
            String m = message;
            main.post(() -> {
                SessionService.stop(activity);
                idle(m);
            });
        }, "pocketnt-setup").start();
    }

    private TextView text(String s, int sp, int color) {
        TextView t = new TextView(activity);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(color);
        return t;
    }

    private Button button(String label, View.OnClickListener l) {
        Button b = new Button(activity);
        b.setText(label);
        b.setAllCaps(false);
        b.setOnClickListener(l);
        return b;
    }

    private int dp(int v) {
        return Math.round(v * activity.getResources().getDisplayMetrics().density);
    }
}
