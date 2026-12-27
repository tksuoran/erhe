package org.erhe.hextiles;

import android.Manifest;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.media.AudioAttributes;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.PowerManager;
import android.os.VibrationAttributes;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.provider.Settings;
import android.util.Log;

import org.libsdl.app.ErheActivity;
import org.libsdl.app.SDLSurface;

public class HextilesActivity extends ErheActivity {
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

    // As touch feedback, which the system leaves out when its settings turn that off
    public void vibrateForPress(final int strengthPercent) {
        runOnUiThread(() -> {
            Vibrator vibrator = getSystemService(Vibrator.class);
            if ((vibrator == null) || !vibrator.hasVibrator()) {
                return;
            }
            VibrationEffect effect = makePressEffect(vibrator, strengthPercent);
            if (Build.VERSION.SDK_INT >= 33) {
                vibrator.vibrate(effect, VibrationAttributes.createForUsage(VibrationAttributes.USAGE_TOUCH));
            } else {
                vibrator.vibrate(effect, new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_ASSISTANCE_SONIFICATION).build());
            }
        });
    }

    // The values of Device_vibration in android_activity.hpp
    public int getVibrationState() {
        Vibrator vibrator = getSystemService(Vibrator.class);
        if ((vibrator == null) || !vibrator.hasVibrator()) {
            return 2;
        }
        return (isSettingZero(Settings.System.HAPTIC_FEEDBACK_ENABLED) || isSettingZero("haptic_feedback_intensity") || isSettingZero("vibrate_on")) ? 1 : 0;
    }

    // Not every device has each of them, and some let no program read them
    private boolean isSettingZero(final String name) {
        try {
            return Settings.System.getInt(getContentResolver(), name, 1) == 0;
        } catch (RuntimeException exception) {
            return false;
        }
    }

    public void openVibrationSettings() {
        runOnUiThread(() -> {
            try {
                startActivity(new Intent(Settings.ACTION_SOUND_SETTINGS)); // no public action leads to the vibration alone
            } catch (ActivityNotFoundException exception) {
                startActivity(new Intent(Settings.ACTION_SETTINGS));
            }
        });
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
