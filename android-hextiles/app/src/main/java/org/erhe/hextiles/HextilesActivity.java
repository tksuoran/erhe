package org.erhe.hextiles;

import android.content.Context;
import android.content.Intent;

import org.libsdl.app.ErheActivity;
import org.libsdl.app.SDLSurface;

public class HextilesActivity extends ErheActivity {
    @Override
    protected SDLSurface createSDLSurface(Context context) {
        return new HextilesSurface(context);
    }

    // Called by share_text.cpp from the thread of the game
    public void shareText(final String text) {
        runOnUiThread(() -> {
            Intent send = new Intent(Intent.ACTION_SEND);
            send.setType("text/plain");
            send.putExtra(Intent.EXTRA_TEXT, text);
            startActivity(Intent.createChooser(send, null));
        });
    }
}
