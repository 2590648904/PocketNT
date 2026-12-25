package dev.pocketnt.app;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.IBinder;

/** Keeps the app, and so Windows, running while the user is elsewhere; its notification leads back. */
public final class SessionService extends Service {
    private static final String CHANNEL = "session", STOP = "dev.pocketnt.app.STOP", SETUP = "dev.pocketnt.app.SETUP";
    private boolean setup;

    static void start(Context ctx) {
        start(ctx, null);
    }

    /** While the Windows files are being made, which takes minutes. */
    static void startSetup(Context ctx) {
        start(ctx, SETUP);
    }

    private static void start(Context ctx, String action) {
        try {
            ctx.startForegroundService(new Intent(ctx, SessionService.class).setAction(action));
        } catch (IllegalStateException e) {  // not while in the background
            android.util.Log.i(Kernel.TAG, "service: " + e);
        }
    }

    static void stop(Context ctx) {
        ctx.stopService(new Intent(ctx, SessionService.class));
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int id) {
        if (intent != null && STOP.equals(intent.getAction())) {
            Session.get(this).stop();
            stopSelf();
            return START_NOT_STICKY;
        }
        setup = intent != null && SETUP.equals(intent.getAction());
        NotificationChannel ch = new NotificationChannel(CHANNEL, "Windows is running", NotificationManager.IMPORTANCE_LOW);
        ch.setShowBadge(false);
        getSystemService(NotificationManager.class).createNotificationChannel(ch);
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, MainActivity.class).setAction(Intent.ACTION_MAIN),
                PendingIntent.FLAG_IMMUTABLE);
        PendingIntent stop = PendingIntent.getService(this, 1, new Intent(this, SessionService.class).setAction(STOP),
                PendingIntent.FLAG_IMMUTABLE);
        Notification.Builder b = new Notification.Builder(this, CHANNEL).setSmallIcon(R.drawable.ic_notification)
                .setContentTitle(setup ? "Setting up Windows" : "Windows is running").setContentIntent(open).setOngoing(true);
        if (!setup) b.addAction(new Notification.Action.Builder(null, "Turn off", stop).build());
        Notification n = b.build();
        if (Build.VERSION.SDK_INT >= 34) startForeground(1, n, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
        else startForeground(1, n);
        return START_NOT_STICKY;
    }

    @Override
    public void onTaskRemoved(Intent intent) {
        if (!setup) return;
        Setup.abandon();
        stopSelf();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }
}
