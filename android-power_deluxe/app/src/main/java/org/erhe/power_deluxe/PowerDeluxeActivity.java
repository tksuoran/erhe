package org.erhe.power_deluxe;

import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.graphics.Rect;
import android.Manifest;
import android.media.AudioAttributes;
import android.net.Uri;
import android.net.wifi.WifiManager;
import android.os.Bundle;
import android.os.Build;
import android.os.PowerManager;
import android.os.VibrationAttributes;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.util.Log;
import android.view.DisplayCutout;
import android.view.RoundedCorner;
import android.view.WindowInsets;
import android.widget.Toast;

import java.io.File;
import java.io.IOException;

import org.libsdl.app.ErheActivity;
import org.libsdl.app.SDLSurface;

public class PowerDeluxeActivity extends ErheActivity {
    private static final String TAG                     = "erhe";
    private static final int    NOTIFICATION_REQUEST    = 0x4857; // not one of SDL
    private static final long   BACKGROUND_HOST_TIME_MS = 60 * 60 * 1000;

    private static final long   CLICK_TIME_MS           = 15;
    private static final long   LEAST_PRESS_TIME_MS     = 8;
    private static final long   LONGEST_PRESS_TIME_MS   = 50;

    private boolean               isHosting = false; // of the UI thread, as the next one
    private PowerManager.WakeLock wakeLock  = null;  // held while the host is in the background, so that the game goes on with the screen off

    private WifiManager.MulticastLock multicastLock = null; // held while hosting, for the broadcasts of those who search for a lobby

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        GameFileProvider.removeOldCopies(this);
    }

    @Override
    protected SDLSurface createSDLSurface(Context context) {
        return new PowerDeluxeSurface(context);
    }

    // Any application can start this activity, so only a debug build takes the arguments of an intent
    @Override
    protected String[] getArguments() {
        boolean isDebuggable = (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0;
        return isDebuggable ? super.getArguments() : new String[0];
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

    // The copy that was lent of a deleted game goes with it
    public void removeSharedFile(final String path) {
        runOnUiThread(() -> GameFileProvider.removeCopy(this, new File(path).getName()));
    }

    // A copy in the cache, which GameFileProvider lends to the mail program; the program asks whom it goes to
    public void emailFile(final String path) {
        runOnUiThread(() -> {
            Uri uri;
            try {
                uri = GameFileProvider.share(this, new File(path));
            } catch (IOException e) {
                Log.w(TAG, "The game could not be copied for sending", e);
                return;
            }
            Intent send = new Intent(Intent.ACTION_SEND);
            send.setType("application/octet-stream");
            send.putExtra(Intent.EXTRA_SUBJECT, "Power Deluxe game");
            send.putExtra(Intent.EXTRA_STREAM, uri);
            send.setClipData(ClipData.newRawUri(null, uri));
            send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            send.setSelector(new Intent(Intent.ACTION_SENDTO, Uri.parse("mailto:"))); // mail programs only
            try {
                startActivity(send);
            } catch (ActivityNotFoundException e) {
                Toast.makeText(this, "No mail program is installed", Toast.LENGTH_LONG).show();
            }
        });
    }

    public void showManual(final String path) {
        runOnUiThread(() -> startActivity(new Intent(this, ManualActivity.class).putExtra(ManualActivity.EXTRA_PATH, path)));
    }

    // As the vibration of a game and not as touch feedback: the switch in Settings decides, also where the system has touch feedback turned off
    public void vibrateForPress(final int strengthPercent) {
        runOnUiThread(() -> {
            if (!hasVibrator()) {
                return;
            }
            Vibrator        vibrator = getSystemService(Vibrator.class);
            VibrationEffect effect   = makePressEffect(vibrator, strengthPercent);
            if (Build.VERSION.SDK_INT >= 33) {
                vibrator.vibrate(effect, VibrationAttributes.createForUsage(VibrationAttributes.USAGE_MEDIA));
            } else {
                vibrator.vibrate(effect, new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_GAME).build());
            }
        });
    }

    public boolean hasVibrator() {
        Vibrator vibrator = getSystemService(Vibrator.class);
        return (vibrator != null) && vibrator.hasVibrator();
    }

    private static VibrationEffect makePressEffect(final Vibrator vibrator, final int strengthPercent) {
        if ((Build.VERSION.SDK_INT >= 30) && vibrator.areAllPrimitivesSupported(VibrationEffect.Composition.PRIMITIVE_CLICK)) {
            return VibrationEffect.startComposition().addPrimitive(VibrationEffect.Composition.PRIMITIVE_CLICK, strengthPercent / 100.0f).compose();
        }
        if (vibrator.hasAmplitudeControl()) {
            return VibrationEffect.createOneShot(CLICK_TIME_MS, Math.max(1, (255 * strengthPercent) / 100));
        }
        // A motor that is only on or off: a shorter time is weaker
        return VibrationEffect.createOneShot(LEAST_PRESS_TIME_MS + (((LONGEST_PRESS_TIME_MS - LEAST_PRESS_TIME_MS) * strengthPercent) / 100), VibrationEffect.DEFAULT_AMPLITUDE);
    }

    // Where the hole for the camera begins and ends, and the radius of the corners; null without a hole at the top
    public int[] getTopEdge() {
        WindowInsets  insets = getWindow().getDecorView().getRootWindowInsets();
        DisplayCutout cutout = (insets != null) ? insets.getDisplayCutout() : null;
        if ((cutout == null) || cutout.getBoundingRectTop().isEmpty()) {
            return null;
        }
        int radius = 0;
        if (Build.VERSION.SDK_INT >= 31) {
            for (int position : new int[]{RoundedCorner.POSITION_TOP_LEFT, RoundedCorner.POSITION_TOP_RIGHT}) {
                RoundedCorner corner = insets.getRoundedCorner(position);
                radius = Math.max(radius, (corner != null) ? corner.getRadius() : 0);
            }
        }
        Rect hole = cutout.getBoundingRectTop();
        return new int[]{hole.left, hole.right, radius};
    }

    public void setHosting(final boolean hosting) {
        runOnUiThread(() -> {
            if (isDestroyed()) { // onDestroy() has stopped the service
                return;
            }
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
            multicastLock = ((WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE)).createMulticastLock("power_deluxe:lobby");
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
            wakeLock = getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "power_deluxe:hosting");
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
