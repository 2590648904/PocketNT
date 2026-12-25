package dev.pocketnt.app;

import android.graphics.Bitmap;
import android.graphics.Rect;
import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;

import java.io.ByteArrayOutputStream;
import java.io.FileDescriptor;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.ByteOrder;
import java.nio.IntBuffer;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * The app's end of the session host's socket (kernel/src/win32k/host.cpp describes the
 * protocol): the frame is shared memory the host composes into, told apart by dirty
 * rectangles; input, clipboard text and programs to start go back as lines.
 */
final class Link {
    interface Listener {
        /** Called on the link's thread: a part of the frame changed, or the frame is new. */
        void onFrame(Bitmap frame);

        /** Where the caret is on the desktop; empty when there is none. */
        void onCaret(Rect caret);

        void onClipboard(String text);

        void onWindows(int count);

        /** A program records sound. */
        void onRecording();

        /** The user wants a file, or a web address, opened or shared by an app. */
        void onHandOver(String verb, String what);

        /** Windows was shut down, or is to start again. */
        void onEnded(boolean restart);

        /** The session closed the connection without saying so. */
        void onLost();
    }

    private final String name;
    private final Listener listener;
    // Lines go out in order on one thread, so a drag never overtakes the tap before it.
    private final ExecutorService out = Executors.newSingleThreadExecutor();
    private volatile boolean open = true;
    private volatile boolean ended;
    private volatile LocalSocket socket;
    private final Object connected = new Object();

    private IntBuffer shared;
    private Bitmap frame;
    private int stride;
    private int[] row = new int[0];

    Link(String name, Listener listener) {
        this.name = name;
        this.listener = listener;
        new Thread(this::run, "pocketnt-link").start();
    }

    void close() {
        open = false;
        LocalSocket s = socket;
        try {
            if (s != null) s.close();
        } catch (IOException ignored) {
        }
        synchronized (connected) {
            connected.notifyAll();
        }
        out.shutdownNow();
    }

    private void run() {
        while (open) {
            LocalSocket s = new LocalSocket(LocalSocket.SOCKET_STREAM);
            try {
                s.connect(new LocalSocketAddress(name, LocalSocketAddress.Namespace.ABSTRACT));
                read(s);
            } catch (IOException | RuntimeException e) {
                if (socket != null) Log.i(Kernel.TAG, "link: " + e);
            }
            boolean lost = socket != null && open && !ended;
            socket = null;
            if (lost) listener.onLost();
            try {
                s.close();
                Thread.sleep(50);  // the host is still starting, or has just ended
            } catch (IOException | InterruptedException ignored) {
            }
        }
    }

    private void read(LocalSocket s) throws IOException {
        InputStream in = s.getInputStream();
        ByteArrayOutputStream line = new ByteArrayOutputStream();
        byte[] buf = new byte[8192];
        FileDescriptor fd = null;
        for (int n; open && (n = in.read(buf)) > 0; ) {
            FileDescriptor[] got = s.getAncillaryFileDescriptors();
            if (got != null && got.length > 0) fd = got[0];
            for (int i = 0; i < n; i++) {
                if (buf[i] != '\n') {
                    line.write(buf[i]);
                    continue;
                }
                String text = line.toString(StandardCharsets.UTF_8.name());
                line.reset();
                if (text.startsWith("f ")) {
                    map(text, fd);
                    fd = null;
                    synchronized (connected) {
                        socket = s;
                        connected.notifyAll();
                    }
                } else {
                    take(text);
                }
            }
        }
    }

    private static int[] numbers(String line) {
        String[] f = line.substring(2).split(" ");
        int[] v = new int[f.length];
        for (int i = 0; i < f.length; i++) v[i] = Integer.parseInt(f[i]);
        return v;
    }

    private void map(String line, FileDescriptor fd) throws IOException {
        if (fd == null) throw new IOException("no frame descriptor");
        int[] v = numbers(line);  // width, height, bytes a row, where the pixels start
        try (FileInputStream f = new FileInputStream(fd)) {
            shared = f.getChannel().map(FileChannel.MapMode.READ_ONLY, 0, v[3] + (long) v[2] * v[1])
                    .order(ByteOrder.LITTLE_ENDIAN).position(v[3]).slice()
                    .order(ByteOrder.LITTLE_ENDIAN).asIntBuffer();
        } finally {
            try {
                Os.close(fd);
            } catch (ErrnoException ignored) {
            }
        }
        stride = v[2] / 4;
        frame = Bitmap.createBitmap(v[0], v[1], Bitmap.Config.ARGB_8888);
        frame.setHasAlpha(false);
        copy(0, 0, v[0], v[1]);
    }

    private void take(String line) {
        if (line.length() < 2) return;
        switch (line.charAt(0)) {
            case 'd': {
                int[] v = numbers(line);
                copy(v[0], v[1], v[2], v[3]);
                break;
            }
            case 'i': {
                int[] v = numbers(line);
                listener.onCaret(new Rect(v[0], v[1], v[0] + v[2], v[1] + v[3]));
                break;
            }
            case 'n':
                listener.onWindows(numbers(line)[0]);
                break;
            case 'a':
                listener.onRecording();
                break;
            case 's': {
                int space = line.indexOf(' ', 2);
                if (space > 0) listener.onHandOver(line.substring(2, space), line.substring(space + 1));
                break;
            }
            case 'x':
                ended = true;
                listener.onEnded(numbers(line)[0] != 0);
                break;
            case 'p':
                listener.onClipboard(unescape(line.substring(2)));
                break;
            default:
        }
    }

    /** Copies a part of the shared frame into the bitmap. The view draws under the same lock. */
    private void copy(int x, int y, int w, int h) {
        if (shared == null || w <= 0 || h <= 0) return;
        if (row.length < w * h) row = new int[w * h];
        for (int j = 0; j < h; j++) {
            shared.position((y + j) * stride + x);
            shared.get(row, j * w, w);
        }
        for (int i = 0; i < w * h; i++) row[i] |= 0xFF000000;
        synchronized (frame) {
            frame.setPixels(row, 0, w, x, y, w, h);
        }
        listener.onFrame(frame);
    }

    void pointer(int x, int y, int buttons) {
        send("m " + x + " " + y + " " + buttons);
    }

    void click(int x, int y, int button) {
        pointer(x, y, 0);
        pointer(x, y, button);
        pointer(x, y, 0);
    }

    void wheel(int delta) {
        send("w " + delta);
    }

    void key(int vk, boolean down) {
        send("k " + vk + " " + (down ? 1 : 0));
    }

    void press(int vk) {
        key(vk, true);
        key(vk, false);
    }

    void text(String s) {
        send("t " + s.replace("\n", ""));
    }

    void clipboard(String s) {
        send("p " + s.replace("\\", "\\\\").replace("\r", "").replace("\n", "\\n"));
    }

    /** Starts another program on the same desktop. */
    void start(String program) {
        send("r\t" + program);
    }

    private static String unescape(String s) {
        StringBuilder b = new StringBuilder(s.length());
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (c == '\\' && i + 1 < s.length()) c = s.charAt(++i) == 'n' ? '\n' : s.charAt(i);
            b.append(c);
        }
        return b.toString();
    }

    private void send(String line) {
        if (!open) return;
        out.execute(() -> {
            try {
                synchronized (connected) {
                    while (open && socket == null) connected.wait();
                }
                LocalSocket s = socket;
                if (s == null) return;
                OutputStream o = s.getOutputStream();
                o.write((line + "\n").getBytes(StandardCharsets.UTF_8));
            } catch (IOException e) {
                Log.i(Kernel.TAG, "link: " + e);
            } catch (InterruptedException ignored) {
            }
        });
    }

    static String readAll(InputStream in) throws IOException {
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        byte[] b = new byte[4096];
        int r;
        while ((r = in.read(b)) > 0) out.write(b, 0, r);
        return out.toString(StandardCharsets.UTF_8.name());
    }
}
