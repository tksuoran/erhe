package org.erhe.hextiles;

import android.content.Context;

import org.libsdl.app.ErheActivity;
import org.libsdl.app.SDLSurface;

public class HextilesActivity extends ErheActivity {
    @Override
    protected SDLSurface createSDLSurface(Context context) {
        return new HextilesSurface(context);
    }
}
