package org.erhe.hextiles;

import android.Manifest;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.PowerManager;
import android.util.Log;
import android.view.HapticFeedbackConstants;

import org.libsdl.app.ErheActivity;
import org.libsdl.app.SDLSurface;

public class HextilesActivity extends ErheActivity {
    private static final String TAG                     = "erhe";
    private static final int    NOTIFICATION_REQUEST    = 0x4857; // not one of SDL
    private static final long   BACKGROUND_HOST_TIME_MS = 60 * 60 * 1000;

    private boolean               isHosting = false; // of the UI thread, as the next one
    private PowerManager.WakeLock wakeLock  = null;  // held while the host is in the background, so that the game goes on with the screen off

    private WifiManager.MulticastLock multicastLock = null; // held while hosting, for the broadcasts of those who search for a lobby

    @Override
    protected SDLSurface createSDLSurface(Context context) {
        return new HextilesSurface(context);
    }

    // Called by android_activity.cpp from the thread of the game, as the next ones
    public void shareText(final String text) {
        runOnUiThread(() -> {
            Intent send = new Intent(Intent.ACTION_SEND);
            send.setType("text/plain");
            send.putExtra(Intent.EXTRA_TEXT, text);
            startActivity(Intent.createChooser(send, null));
        });
    }

    public void vibrateForPress() {
        runOnUiThread(() -> getWindow().getDecorView().performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP));
    }

    public void setHosting(final boolean hosting) {
        runOnUiThread(() -> {
            isHosting = hosting;
            if (hosting) {
                startHostService();
            } else {
                stopHostService();
            }
        });
    }

    private void startHostService() {
        // The service runs without the permission too, but then its notification is not shown
        if ((Build.VERSION.SDK_INT >= 33) && (checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED)) {
            requestPermissions(new String[]{Manifest.permission.POST_NOTIFICATIONS}, NOTIFICATION_REQUEST);
        }
        if (multicastLock == null) {
            multicastLock = ((WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE)).createMulticastLock("hextiles:lobby");
            multicastLock.setReferenceCounted(false);
        }
        multicastLock.acquire();
        try {
            startService(new Intent(this, HostService.class));
        } catch (IllegalStateException exception) { // the program has left the front since
            Log.e(TAG, "The service for hosting does not start", exception);
        }
    }

    private void stopHostService() {
        releaseWakeLock();
        if (multicastLock != null) {
            multicastLock.release();
        }
        stopService(new Intent(this, HostService.class));
    }

    private void releaseWakeLock() {
        if ((wakeLock != null) && wakeLock.isHeld()) {
            wakeLock.release();
        }
        wakeLock = null;
    }

    @Override
    protected void onStop() {
        super.onStop();
        if (isHosting && (wakeLock == null)) {
            wakeLock = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "hextiles:hosting");
            wakeLock.acquire(BACKGROUND_HOST_TIME_MS);
        }
    }

    @Override
    protected void onStart() {
        super.onStart();
        releaseWakeLock();
    }

    @Override
    protected void onDestroy() {
        isHosting = false;
        stopHostService();
        super.onDestroy();
    }
}
