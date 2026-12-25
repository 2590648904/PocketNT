package dev.pocketnt.app;

import android.content.Context;
import android.util.Log;

import java.io.File;
import java.io.IOException;
import java.util.ArrayList;
import java.util.List;

/**
 * Runs pocketnt, the user-mode NT kernel, as a child of the app.
 *
 * pocketnt ships as lib/arm64-v8a/libpocketnt.so so that Android installs it into the
 * app's native library directory, the one place an app may execute its own files from.
 * What runs here is the session host: one desktop that every program shares, served on an
 * abstract socket that {@link Link} connects to and starts programs through.
 */
final class Kernel {
    static final String TAG = "PocketNT";

    private final Context ctx;
    private Process proc;
    private String socket;

    Kernel(Context ctx) {
        this.ctx = ctx.getApplicationContext();
    }

    File binary() {
        return new File(ctx.getApplicationInfo().nativeLibraryDir, "libpocketnt.so");
    }

    File root() {
        return new File(ctx.getFilesDir(), "rootfs");
    }

    File log() {
        return new File(ctx.getFilesDir(), "pocketnt.log");
    }

    boolean installed() {
        return new File(root(), "Windows/System32/ntdll.dll").isFile();
    }

    synchronized boolean running() {
        return proc != null && proc.isAlive();
    }

    /** The abstract socket the running session is served on. */
    synchronized String socket() {
        return socket;
    }

    /** Starts a session with a display of the given size, ending one that runs. */
    synchronized void start(int width, int height) throws IOException {
        stop();
        log().delete();
        socket = "pocketnt." + android.os.Process.myPid() + "." + System.nanoTime();
        List<String> cmd = new ArrayList<>();
        cmd.add(binary().getAbsolutePath());
        cmd.add("--root");
        cmd.add(root().getAbsolutePath());
        cmd.add("--log");
        cmd.add(log().getAbsolutePath());
        cmd.add("--no-console");
        cmd.add("--session");
        cmd.add(socket);
        ProcessBuilder pb = new ProcessBuilder(cmd)
                .directory(ctx.getFilesDir())
                .redirectErrorStream(true)
                .redirectOutput(ProcessBuilder.Redirect.appendTo(log()));
        pb.environment().put("TMPDIR", ctx.getCacheDir().getAbsolutePath());
        pb.environment().put("POCKETNT_SCREEN_SIZE", width + "x" + height);
        proc = pb.start();
        Log.i(TAG, "started " + cmd);
    }

    /** Waits for a session that is ending by itself, then tidies up. */
    synchronized void finish() {
        try {
            if (proc != null) proc.waitFor(5, java.util.concurrent.TimeUnit.SECONDS);
        } catch (InterruptedException ignored) {
            Thread.currentThread().interrupt();
        }
        stop();
    }

    synchronized void stop() {
        if (proc == null) return;
        proc.destroy();
        try {
            if (!proc.waitFor(2, java.util.concurrent.TimeUnit.SECONDS)) proc.destroyForcibly();
        } catch (InterruptedException ignored) {
            Thread.currentThread().interrupt();
        }
        proc = null;
        killStrays();
    }

    /** Ends kernel processes left behind by an app process that died. */
    void killStrays() {
        String bin = binary().getAbsolutePath();
        File[] procs = new File("/proc").listFiles();
        if (procs == null) return;
        int self = android.os.Process.myPid();
        for (File p : procs) {
            int pid;
            try {
                pid = Integer.parseInt(p.getName());
            } catch (NumberFormatException e) {
                continue;
            }
            if (pid == self) continue;
            try {
                String exe = new File(p, "exe").getCanonicalPath();
                if (exe.equals(bin)) android.os.Process.killProcess(pid);
            } catch (IOException | SecurityException ignored) {
            }
        }
    }
}
