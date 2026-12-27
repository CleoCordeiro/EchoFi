package br.echofi.app;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebView;
import android.webkit.WebViewClient;

import java.io.ByteArrayInputStream;
import java.io.IOException;

/** Mostra as telas (assets/) num WebView que só enxerga os arquivos do próprio app. */
public class MainActivity extends Activity {
    private static final String ORIGIN = "https://appassets.androidplatform.net/";
    private WebView web;
    private Bridge bridge;

    @SuppressLint({"SetJavaScriptEnabled", "AddJavascriptInterface"})
    @Override
    protected void onCreate(Bundle saved) {
        super.onCreate(saved);
        web = new WebView(this);
        web.setBackgroundColor(getColor(R.color.fundo));
        web.getSettings().setJavaScriptEnabled(true);
        web.getSettings().setDomStorageEnabled(true);
        web.getSettings().setAllowFileAccess(false);
        web.getSettings().setAllowContentAccess(false);
        web.setWebViewClient(new WebViewClient() {
            @Override
            public WebResourceResponse shouldInterceptRequest(WebView v, WebResourceRequest r) {
                return asset(r.getUrl().toString());
            }

            @Override
            public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest r) {
                return true; // nenhuma navegação para fora
            }
        });
        bridge = new Bridge(this, web);
        web.addJavascriptInterface(bridge, "Android");
        setContentView(web);
        web.loadUrl(ORIGIN + "index.html");
    }

    private WebResourceResponse asset(String url) {
        if (url.startsWith(ORIGIN)) {
            String name = url.substring(ORIGIN.length());
            String type = name.endsWith(".html") ? "text/html" : name.endsWith(".js") ? "text/javascript"
                    : name.endsWith(".css") ? "text/css" : name.endsWith(".woff2") ? "font/woff2" : null;
            if (type != null) {
                try {
                    return new WebResourceResponse(type, "utf-8", getAssets().open(name));
                } catch (IOException ignored) {
                    // cai no 404
                }
            }
        }
        return new WebResourceResponse("text/plain", "utf-8", 404, "Not Found", null, new ByteArrayInputStream(new byte[0]));
    }

    @SuppressWarnings("deprecation")
    @Override
    public void onBackPressed() {
        web.evaluateJavascript("Native.back()", v -> {
            if (!"true".equals(v)) finish();
        });
    }

    @Override
    protected void onResume() {
        super.onResume();
        visible(true);
    }

    @Override
    protected void onPause() {
        visible(false);
        super.onPause();
    }

    private void visible(boolean on) {
        web.evaluateJavascript("window.Native && Native.visible(" + on + ")", null);
    }

    @Override
    protected void onDestroy() {
        bridge.close();
        web.destroy();
        super.onDestroy();
    }

    @Override
    public void onRequestPermissionsResult(int code, String[] names, int[] results) {
        bridge.onPermissions(code);
    }

    @Override
    protected void onActivityResult(int code, int result, Intent data) {
        bridge.onPicked(code, result == RESULT_OK ? data : null);
    }
}
