package org.erhe.power_deluxe;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Intent;
import android.os.IBinder;

// Runs while other players depend on the game of this device: a foreground service keeps the network of the process (doc/power_deluxe.md "In the background")
public class HostService extends Service {
    private static final String CHANNEL         = "hosting";
    private static final int    NOTIFICATION_ID = 1;

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        NotificationChannel channel = new NotificationChannel(CHANNEL, getString(R.string.hosting_channel), NotificationManager.IMPORTANCE_LOW);
        getSystemService(NotificationManager.class).createNotificationChannel(channel);
        Intent open = new Intent(this, PowerDeluxeActivity.class).setFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP | Intent.FLAG_ACTIVITY_NEW_TASK);
        Notification notification = new Notification.Builder(this, CHANNEL)
            .setSmallIcon(R.drawable.ic_hosting)
            .setContentTitle(getString(R.string.hosting_title))
            .setContentText(getString(R.string.hosting_text))
            .setContentIntent(PendingIntent.getActivity(this, 0, open, PendingIntent.FLAG_IMMUTABLE))
            .setOngoing(true)
            .build();
        startForeground(NOTIFICATION_ID, notification); // with the type of the manifest
        return START_NOT_STICKY; // without the process there is no game to keep
    }

    @Override
    public void onTaskRemoved(Intent rootIntent) {
        stopSelf(); // the player has closed the program
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }
}
