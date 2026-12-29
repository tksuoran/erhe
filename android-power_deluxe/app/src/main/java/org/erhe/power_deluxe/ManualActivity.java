package org.erhe.power_deluxe;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.Insets;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.util.Log;
import android.view.View;
import android.view.WindowInsets;
import android.webkit.WebResourceRequest;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;

import java.io.File;

// The manual, a file of the program that no browser can read (doc/android.md "The manual"). In a process of its own, whose memory goes with it.
public class ManualActivity extends Activity {
    static final String EXTRA_PATH = "path";

    private WebView view;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        view = new WebView(this);
        view.setBackgroundColor(Color.TRANSPARENT); // the window has the color of the theme until the page is there
        WebSettings settings = view.getSettings();
        settings.setJavaScriptEnabled(true); // chooses the pictures for the screen
        settings.setAllowFileAccess(true);
        settings.setUseWideViewPort(true);
        settings.setBuiltInZoomControls(true);
        settings.setDisplayZoomControls(false);
        view.setWebViewClient(new WebViewClient() {
            @Override
            public boolean shouldOverrideUrlLoading(WebView webView, WebResourceRequest request) {
                if ("file".equals(request.getUrl().getScheme())) {
                    return false;
                }
                openInBrowser(request.getUrl());
                return true;
            }
        });
        FrameLayout frame = new FrameLayout(this); // a WebView has no padding of its own
        frame.addView(view);
        frame.setOnApplyWindowInsetsListener(ManualActivity::keepFree);
        setContentView(frame);
        if ((savedInstanceState == null) || (view.restoreState(savedInstanceState) == null)) {
            view.loadUrl(Uri.fromFile(new File(getIntent().getStringExtra(EXTRA_PATH))).toString());
        }
    }

    private void openInBrowser(Uri address) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, address));
        } catch (ActivityNotFoundException exception) {
            Log.e("erhe", "No program opens " + address, exception);
        }
    }

    // The bars of the system and the hole for the camera
    private static WindowInsets keepFree(View padded, WindowInsets insets) {
        if (Build.VERSION.SDK_INT >= 30) {
            Insets bars = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            padded.setPadding(bars.left, bars.top, bars.right, bars.bottom);
        } else {
            padded.setPadding(insets.getSystemWindowInsetLeft(), insets.getSystemWindowInsetTop(), insets.getSystemWindowInsetRight(), insets.getSystemWindowInsetBottom());
        }
        return insets;
    }

    @Override
    protected void onSaveInstanceState(Bundle state) {
        super.onSaveInstanceState(state);
        view.saveState(state);
    }

    @Override
    protected void onDestroy() {
        view.destroy();
        super.onDestroy();
    }
}
