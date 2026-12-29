package org.erhe.power_deluxe;

import android.content.Context;
import android.graphics.Insets;
import android.os.Build;
import android.view.View;
import android.view.WindowInsets;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLSurface;

// The safe area is what nothing covers (doc/android.md "The whole screen")
public class PowerDeluxeSurface extends SDLSurface {
    protected PowerDeluxeSurface(Context context) {
        super(context);
        setDefaultFocusHighlightEnabled(false); // a key press would frame the whole screen
    }

    @Override
    public WindowInsets onApplyWindowInsets(View view, WindowInsets insets) {
        WindowInsets result = super.onApplyWindowInsets(view, insets); // also follows the on-screen keyboard
        if (Build.VERSION.SDK_INT >= 30) {
            Insets covered = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            SDLActivity.onNativeInsetsChanged(covered.left, covered.right, covered.top, covered.bottom);
        }
        return result;
    }
}
