package com.pocketnt.app;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.app.ApplicationExitInfo;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.util.DisplayMetrics;
import android.util.TypedValue;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;
import java.io.PrintWriter;
import java.io.StringWriter;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.LinkedHashMap;
import java.util.Locale;
import java.util.Map;

/**
 * What somebody else needs to know to find a mistake on this phone: the phone, its GPU, how Windows started and ended, and
 * the log. The user sees all of it before it goes anywhere, and is the one who sends it. Names of the user's files and
 * web addresses are taken out.
 */
final class Report {
    private static final String NEW_ISSUE = "https://github.com/everettjf/PocketNT/issues/new";
    private static final int HEAD = 6000, KEY = 12000, TAIL = 14000;  // of the log; GitHub takes 65536 characters
    private static final int MAX_KEY_ENTRIES = 256;

    private Report() { }

    static void show(Activity a) {
        Gpu.ask(a, () -> {
            if (!a.isDestroyed()) show(a, text(a));
        });
    }

    private static void show(Activity a, String report) {
        TextView t = new TextView(a);
        t.setText(report);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        t.setTypeface(Typeface.MONOSPACE);
        t.setTextColor(0xFFCFD8DC);
        t.setTextIsSelectable(true);
        int pad = Math.round(16 * a.getResources().getDisplayMetrics().density);
        t.setPadding(pad, pad / 2, pad, pad / 2);
        ScrollView s = new ScrollView(a);
        s.setBackgroundColor(0xFF0A1530);
        s.addView(t);
        new AlertDialog.Builder(a).setTitle(R.string.report_title).setView(s)
                .setPositiveButton(R.string.report_github, (d, w) -> {
                    a.getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText("PocketNT", "```\n" + report + "\n```"));
                    Toast.makeText(a, R.string.report_copied, Toast.LENGTH_LONG).show();
                    Help.open(a, form(a));
                })
                .setNeutralButton(R.string.report_share, (d, w) -> a.startActivity(Intent.createChooser(
                        new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_SUBJECT, "PocketNT")
                                .putExtra(Intent.EXTRA_TEXT, report), null)))
                .setNegativeButton(R.string.close, null).show();
    }

    /** The project's form for a phone, with the lines about the phone filled in. */
    private static String form(Context ctx) {
        return Uri.parse(NEW_ISSUE).buildUpon().appendQueryParameter("template", "device.yml")
                .appendQueryParameter("phone", phone() + ", Android " + Build.VERSION.RELEASE)
                .appendQueryParameter("chip", chip() + ", " + Gpu.name())
                .appendQueryParameter("version", Updates.version(ctx)).build().toString();
    }

    private static String phone() {
        return Build.MODEL.toLowerCase(Locale.ROOT).startsWith(Build.MANUFACTURER.toLowerCase(Locale.ROOT))
                ? Build.MODEL : Build.MANUFACTURER + " " + Build.MODEL;
    }

    private static String chip() {
        return Build.SOC_MANUFACTURER + " " + Build.SOC_MODEL;
    }

    private static String text(Activity a) {
        Session session = Session.get(a);
        Kernel kernel = session.kernel;
        ActivityManager am = a.getSystemService(ActivityManager.class);
        ActivityManager.MemoryInfo memory = new ActivityManager.MemoryInfo();
        am.getMemoryInfo(memory);
        SharedPreferences prefs = a.getSharedPreferences("app", Context.MODE_PRIVATE);  // no version: PocketNT 0.1.2 or older installed it
        DisplayMetrics m = a.getResources().getDisplayMetrics();
        StringBuilder b = new StringBuilder();
        line(b, "PocketNT", Updates.version(a) + ", in " + a.getResources().getConfiguration().getLocales().get(0).toLanguageTag());
        line(b, "Phone", phone() + ", " + chip());
        line(b, "Android", Build.VERSION.RELEASE + " (" + Build.VERSION.SDK_INT + "), patch " + Build.VERSION.SECURITY_PATCH + ", " + Build.DISPLAY);
        line(b, "Linux", System.getProperty("os.version") + ", pages of " + Kernel.pageSize());
        line(b, "Memory", gb(memory.availMem) + " free of " + gb(memory.totalMem) + (memory.lowMemory ? ", low" : ""));
        line(b, "Storage", gb(a.getFilesDir().getUsableSpace()) + " free");
        line(b, "Screen", m.widthPixels + " x " + m.heightPixels + ", " + m.densityDpi + " dpi");
        line(b, "Windows", !kernel.installed() ? "not installed" : prefs.getString("windows version", "24H2") + ", "
                + prefs.getString("windows language", "?")
                + (kernel.hasDriveD() ? ", with drive D:" : ""));
        line(b, "Session", kernel.story());
        b.append("\nGraphics\n").append(Gpu.text()).append('\n');
        String ends = ends(a, am);
        if (!ends.isEmpty()) b.append("\nThe app ended before\n").append(ends);
        String log = log(kernel.log());
        if (!log.isEmpty()) b.append("\nLog\n").append(log);
        return clean(b.toString().trim());
    }

    private static void line(StringBuilder b, String name, String what) {
        b.append(String.format("%-9s", name)).append(what).append('\n');
    }

    private static String gb(long bytes) {
        return String.format(Locale.ROOT, "%.1f GB", bytes / 1e9);
    }

    /** How the app's own processes ended, but for those the user closed. */
    private static String ends(Context ctx, ActivityManager am) {
        StringBuilder b = new StringBuilder();
        for (ApplicationExitInfo e : am.getHistoricalProcessExitReasons(ctx.getPackageName(), 0, 8)) {
            switch (e.getReason()) {
                case ApplicationExitInfo.REASON_USER_REQUESTED: case ApplicationExitInfo.REASON_USER_STOPPED:
                case ApplicationExitInfo.REASON_EXIT_SELF: case ApplicationExitInfo.REASON_PERMISSION_CHANGE:
                    continue;
                default:
            }
            b.append(new java.util.Date(e.getTimestamp()).toInstant()).append(" reason ").append(e.getReason())
                    .append(", status ").append(e.getStatus()).append(", ").append(e.getDescription()).append('\n');
        }
        try {
            b.append(new String(Files.readAllBytes(crashFile(ctx).toPath()), StandardCharsets.UTF_8));
        } catch (IOException ignored) {
            // it never crashed
        }
        return b.toString();
    }

    private static String log(File f) {
        try (RandomAccessFile in = new RandomAccessFile(f, "r")) {
            long size = in.length();
            if (size <= HEAD + TAIL) return new String(readBytes(in, 0, (int) size), StandardCharsets.UTF_8);

            // Slice on raw '\n' byte boundaries so multi-byte UTF-8 characters are never split.
            byte[] headRaw = readBytes(in, 0, HEAD);
            int headEnd = lastNewline(headRaw);
            if (headEnd <= 0) headEnd = headRaw.length;

            int tailMax = (int) Math.min(TAIL, size - headEnd);
            long tailRawStart = size - tailMax;
            byte[] tailRaw = readBytes(in, tailRawStart, tailMax);
            int tailSkip = firstNewline(tailRaw);
            long tailStart = tailSkip >= 0 && tailSkip + 1 < tailRaw.length ? tailRawStart + tailSkip + 1 : tailRawStart;
            int tailOffset = (int) (tailStart - tailRawStart);

            String head = new String(headRaw, 0, headEnd, StandardCharsets.UTF_8);
            String tail = new String(tailRaw, tailOffset, tailRaw.length - tailOffset, StandardCharsets.UTF_8);
            long skipped = Math.max(0, tailStart - headEnd);
            String key = extractKeyLines(in, headEnd, tailStart, KEY);

            StringBuilder out = new StringBuilder(head.length() + key.length() + tail.length() + 128);
            out.append(head);
            if (!head.endsWith("\n")) out.append('\n');
            out.append("... ").append(skipped).append(" bytes omitted");
            if (!key.isEmpty()) out.append(" (key lines below) ...\n").append(key).append("\n... tail ...\n");
            else out.append(" ...\n");
            out.append(tail);
            return out.toString();
        } catch (IOException e) {
            return "";
        }
    }

    private static byte[] readBytes(RandomAccessFile in, long at, int n) throws IOException {
        byte[] b = new byte[n];
        in.seek(at);
        in.readFully(b);
        return b;
    }

    private static int lastNewline(byte[] b) {
        for (int i = b.length - 1; i >= 0; i--) if (b[i] == '\n') return i + 1;
        return -1;
    }

    private static int firstNewline(byte[] b) {
        for (int i = 0; i < b.length; i++) if (b[i] == '\n') return i;
        return -1;
    }

    private static String stripPidPrefix(String line) {
        if (line.length() < 4 || line.charAt(0) != '<') return line;
        int i = 1;
        while (i < line.length() && line.charAt(i) >= '0' && line.charAt(i) <= '9') i++;
        if (i == 1 || i >= line.length() || line.charAt(i) != '>') return line;
        i++;
        while (i < line.length() && line.charAt(i) == ' ') i++;
        return line.substring(i);
    }

    private static String normalizeKey(String line) {
        String s = stripPidPrefix(line);
        // Group unimplemented syscall lines by name+id so varying pointer/handle args do not eat the cap.
        int impl = s.indexOf(" is not implemented (");
        if (impl > 0) return s.substring(0, impl + " is not implemented".length());
        return s;
    }

    /** Whether a line in the skipped middle should be kept in a report. */
    static boolean isKeyLine(String line) {
        if (line.isEmpty()) return false;
        if (line.contains("[exception]") || line.contains("[crash]") || line.contains("[fastfail]")
                || line.contains("terminating with") || line.contains("[gpu]")
                || line.contains("[log] detail limit reached")
                || line.contains("is not implemented") || line.contains("not supported")
                || line.contains("Permission denied") || line.contains("access denied")
                || line.contains("[process] started ")) {
            return true;
        }
        int exit = line.indexOf("exit status ");
        if (exit >= 0 && !line.endsWith("0x0") && !line.endsWith(" 0")) return true;
        int exited = line.indexOf("exited with ");
        return exited >= 0 && !line.endsWith("0x0") && !line.endsWith(" 0");
    }

    /** Streams the omitted range and keeps deduplicated key lines with repeat counts. */
    static String extractKeyLines(RandomAccessFile in, long from, long to, int maxBytes) throws IOException {
        if (to <= from || maxBytes <= 0) return "";
        Map<String, Integer> counts = new LinkedHashMap<>();
        boolean capped = false;
        byte[] chunk = new byte[16384];
        byte[] lineBuf = new byte[512];
        int lineLen = 0;
        in.seek(from);
        long left = to - from;
        while (left > 0) {
            int n = in.read(chunk, 0, (int) Math.min(chunk.length, left));
            if (n <= 0) break;
            left -= n;
            for (int i = 0; i < n; i++) {
                byte b = chunk[i];
                if (b == '\n') {
                    if (lineLen > 0) {
                        String line = new String(lineBuf, 0, lineLen, StandardCharsets.UTF_8);
                        lineLen = 0;
                        if (isKeyLine(line)) {
                            String norm = normalizeKey(line);
                            Integer prev = counts.get(norm);
                            if (prev != null) counts.put(norm, prev + 1);
                            else if (counts.size() < MAX_KEY_ENTRIES) counts.put(norm, 1);
                            else capped = true;
                        }
                    }
                } else if (b != '\r' && lineLen < lineBuf.length) {
                    lineBuf[lineLen++] = b;
                }
            }
        }
        if (lineLen > 0) {
            String line = new String(lineBuf, 0, lineLen, StandardCharsets.UTF_8);
            if (isKeyLine(line)) {
                String norm = stripPidPrefix(line);
                Integer prev = counts.get(norm);
                if (prev != null) counts.put(norm, prev + 1);
                else if (counts.size() < MAX_KEY_ENTRIES) counts.put(norm, 1);
                else capped = true;
            }
        }
        if (counts.isEmpty()) return "";
        StringBuilder out = new StringBuilder();
        int used = 0;
        for (Map.Entry<String, Integer> e : counts.entrySet()) {
            String row = e.getValue() > 1 ? e.getKey() + " (x" + e.getValue() + ")\n" : e.getKey() + "\n";
            int len = row.getBytes(StandardCharsets.UTF_8).length;
            if (used + len > maxBytes) {
                capped = true;
                break;
            }
            out.append(row);
            used += len;
        }
        if (capped) out.append("... (more key lines omitted)\n");
        return out.toString().trim();
    }

    /** Without the names of the user's files, web addresses and mail addresses. */
    static String clean(String s) {
        String rest = "[^\"'<>|\\r\\n]*";
        return s.replaceAll("(?i)(https?|ftp)://[^\\s\"'<>]*", "$1://...")
                .replaceAll("[\\w.+-]+@[\\w-]+\\.[\\w.-]+", "...@...")
                .replaceAll("(?i)(Users[\\\\/]+user[\\\\/]+(?:Desktop|Documents|Downloads|Pictures|Music|Videos))[\\\\/]" + rest, "$1/...")
                .replaceAll("(?i)\\bD:[\\\\/]" + rest, "D:/...")
                .replaceAll("(/storage/emulated/\\d+|/sdcard)/" + rest, "$1/...");
    }

    // ---- The app's own mistakes ----

    private static File crashFile(Context ctx) {
        return new File(ctx.getFilesDir(), "crash.txt");
    }

    /** Keeps what the app stumbled over for the next report. */
    static void keepCrashes(Context ctx) {
        File to = crashFile(ctx);
        Thread.UncaughtExceptionHandler before = Thread.getDefaultUncaughtExceptionHandler();
        String version = Updates.version(ctx);
        Thread.setDefaultUncaughtExceptionHandler((thread, e) -> {
            StringWriter w = new StringWriter();
            e.printStackTrace(new PrintWriter(w));
            String s = version + ", " + thread.getName() + ": " + w;
            try {
                Files.write(to.toPath(), s.substring(0, Math.min(s.length(), 6000)).getBytes(StandardCharsets.UTF_8));
            } catch (IOException ignored) {
                // then not
            }
            if (before != null) before.uncaughtException(thread, e);
        });
    }
}
