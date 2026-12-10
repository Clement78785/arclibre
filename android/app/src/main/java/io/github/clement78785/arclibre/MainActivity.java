package io.github.clement78785.arclibre;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.content.SharedPreferences;
import android.hardware.usb.UsbManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.MediaStore;
import android.provider.Settings;
import android.view.WindowManager;
import android.webkit.JavascriptInterface;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Toast;

import androidx.core.content.FileProvider;
import androidx.webkit.WebViewAssetLoader;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.HashMap;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Coquille Android d'ArcLibre : affiche l'application web (embarquee, donc hors ligne) dans une
 * WebView et lui fournit ce que le navigateur fait mal sous Android : la liaison serie USB,
 * l'ecran maintenu allume, l'enregistrement de fichiers et les mises a jour a distance.
 */
public class MainActivity extends Activity {
    private static final String HOST = "appassets.androidplatform.net";
    private static final String START_URL = "https://" + HOST + "/index.html";
    private static final int REQ_FILE = 1, REQ_SAVE = 2;
    private static final long CHECK_EVERY_MS = 30 * 60 * 1000L;
    private static final long READY_TIMEOUT_MS = 20000L;

    private final Handler ui = new Handler(Looper.getMainLooper());
    private final ExecutorService bg = Executors.newSingleThreadExecutor();

    private WebView web;
    private SerialBridge serial;
    private WifiBridge wifi;
    private WebUpdater updater;
    private SharedPreferences prefs;

    private ValueCallback<Uri[]> fileCallback;
    private Uri photoUri;
    private byte[] pendingSave;
    private String pendingSaveName;

    private volatile boolean jobRunning;
    private boolean pageReady;
    private long lastCheck;
    private ApkUpdater.Release apkOffer;
    private File apkFile;
    private boolean apkDialogShown;
    private boolean pendingAttach;

    @SuppressLint("SetJavaScriptEnabled")
    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        prefs = getSharedPreferences("arclibre", MODE_PRIVATE);
        updater = new WebUpdater(this);
        serial = new SerialBridge(this, this::emit);
        serial.start();
        wifi = new WifiBridge(this, this::emit);

        if (BuildConfig.DEBUG) WebView.setWebContentsDebuggingEnabled(true);
        web = new WebView(this);
        web.setBackgroundColor(0xFF1B2128);
        setContentView(web);

        WebSettings s = web.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setDatabaseEnabled(true);
        s.setAllowFileAccess(false);
        s.setAllowContentAccess(true);
        s.setMediaPlaybackRequiresUserGesture(false);
        s.setSupportZoom(false);
        s.setTextZoom(100);
        s.setCacheMode(WebSettings.LOAD_NO_CACHE);

        WebViewAssetLoader loader = new WebViewAssetLoader.Builder()
                .setDomain(HOST)
                .addPathHandler("/", this::serveWeb)
                .build();

        web.setWebViewClient(new WebViewClient() {
            @Override
            public WebResourceResponse shouldInterceptRequest(WebView view, WebResourceRequest req) {
                return loader.shouldInterceptRequest(req.getUrl());
            }

            @Override
            public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest req) {
                Uri u = req.getUrl();
                if (HOST.equals(u.getHost())) return false;
                // Liens externes : ouverts dans le navigateur du telephone.
                try {
                    startActivity(new Intent(Intent.ACTION_VIEW, u));
                } catch (ActivityNotFoundException ignored) {
                }
                return true;
            }

            @Override
            public void onPageStarted(WebView view, String url, android.graphics.Bitmap favicon) {
                // Nouvelle page : l'ancienne liaison serie n'a plus de proprietaire.
                serial.close();
                wifi.close();
                setKeepScreenOn(false);
                pageReady = false;
                ui.removeCallbacks(readyWatchdog);
                if (updater.activeDir() != null) ui.postDelayed(readyWatchdog, READY_TIMEOUT_MS);
            }
        });
        web.setWebChromeClient(new WebChromeClient() {
            @Override
            public boolean onShowFileChooser(WebView view, ValueCallback<Uri[]> cb, FileChooserParams p) {
                return openFileChooser(cb, p);
            }
        });
        web.addJavascriptInterface(new Bridge(), "ArcLibreAndroid");
        web.loadUrl(START_URL);
        handleUsbIntent(getIntent());
    }

    // ---------------------------------------------------------------- fichiers de l'appli web

    private WebResourceResponse serveWeb(String path) {
        if (path.isEmpty() || path.endsWith("/")) path += "index.html";
        if (path.contains("..")) return null;
        InputStream in = null;
        File dir = updater.activeDir();
        if (dir != null) {
            File f = new File(dir, path);
            if (f.isFile()) {
                try {
                    in = new FileInputStream(f);
                } catch (IOException ignored) {
                }
            }
        }
        if (in == null) {
            try {
                in = getAssets().open("www/" + path);
            } catch (IOException e) {
                return null;
            }
        }
        WebResourceResponse r = new WebResourceResponse(mime(path), null, in);
        Map<String, String> h = new HashMap<>();
        h.put("Cache-Control", "no-store");
        r.setResponseHeaders(h);
        return r;
    }

    private static String mime(String path) {
        String ext = path.substring(path.lastIndexOf('.') + 1).toLowerCase(Locale.ROOT);
        switch (ext) {
            case "html": return "text/html";
            case "js": return "text/javascript";
            case "css": return "text/css";
            case "json": case "webmanifest": return "application/json";
            case "png": return "image/png";
            case "jpg": case "jpeg": return "image/jpeg";
            case "svg": return "image/svg+xml";
            case "woff2": return "font/woff2";
            case "woff": return "font/woff";
            default: return "application/octet-stream";
        }
    }

    /** La page n'a pas signale son demarrage : la version telechargee est defectueuse, retour a celle de l'APK. */
    private final Runnable readyWatchdog = () -> {
        if (pageReady || updater.activeDir() == null) return;
        prefs.edit().putString("bad_web_version", updater.activeVersion()).apply();
        updater.reset();
        Toast.makeText(this, "La nouvelle version ne démarre pas : retour à la version intégrée.", Toast.LENGTH_LONG).show();
        web.reload();
    };

    // ---------------------------------------------------------------- evenements vers la page

    private long lastAttach;

    private void emit(String type, String jsonPayload) {
        if ("attached".equals(type)) {
            ui.post(this::attached);
            return;
        }
        String js = "window.__arcNative&&window.__arcNative.emit(" + JSONObject.quote(type) + "," + jsonPayload + ")";
        ui.post(() -> {
            if (web != null) web.evaluateJavascript(js, null);
        });
    }

    private void setKeepScreenOn(boolean on) {
        if (on) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    private final class Bridge {
        @JavascriptInterface
        public String info() {
            JSONObject o = new JSONObject();
            try {
                o.put("app", BuildConfig.VERSION_NAME)
                        .put("build", BuildConfig.VERSION_CODE)
                        .put("web", updater.activeVersion())
                        .put("bundled", updater.bundledVersion())
                        .put("downloaded", updater.activeDir() != null);
            } catch (JSONException ignored) {
            }
            return o.toString();
        }

        /** Appele par la page une fois demarree (sinon retour automatique a la version de l'APK). */
        @JavascriptInterface
        public void ready() {
            ui.post(() -> {
                pageReady = true;
                ui.removeCallbacks(readyWatchdog);
                if (updater.pendingVersion() != null) announceWebUpdate(updater.pendingVersion());
                if (pendingAttach) {
                    pendingAttach = false;
                    emit("attached", "{}");
                }
                checkUpdates(false);
            });
        }

        @JavascriptInterface
        public void open(int baud) {
            wifi.close();
            serial.open(baud);
        }

        /** Liaison WiFi vers le pont ESP32 de la carte (adresse IP ou nom, port TCP). */
        @JavascriptInterface
        public void openWifi(String host, int port) {
            serial.close();
            wifi.open(host, port);
        }

        @JavascriptInterface
        public void write(String base64) {
            if (wifi.isOpen()) wifi.write(base64);
            else serial.write(base64);
        }

        @JavascriptInterface
        public void close() {
            serial.close();
            wifi.close();
        }

        @JavascriptInterface
        public String devices() {
            return serial.list();
        }

        @JavascriptInterface
        public String usbReport() {
            return serial.report();
        }

        /** Decoupe en cours : ecran allume, et aucune mise a jour proposee pendant ce temps. */
        @JavascriptInterface
        public void job(boolean running) {
            jobRunning = running;
            ui.post(() -> {
                setKeepScreenOn(running);
                if (!running) offerApkIfAny();
            });
        }

        /** Recharge la page sur la nouvelle version telechargee. */
        @JavascriptInterface
        public void applyUpdate() {
            ui.post(() -> {
                if (jobRunning) return;
                updater.selectNewest();
                web.reload();
            });
        }

        @JavascriptInterface
        public void checkNow() {
            ui.post(() -> checkUpdates(true));
        }

        @JavascriptInterface
        public void saveFile(String name, String mime, String text) {
            ui.post(() -> startSave(name, mime, text.getBytes(StandardCharsets.UTF_8)));
        }
    }

    // ---------------------------------------------------------------- mises a jour

    private void checkUpdates(boolean manual) {
        long now = System.currentTimeMillis();
        if (!manual && now - lastCheck < CHECK_EVERY_MS) return;
        lastCheck = now;
        bg.execute(() -> {
            String webMsg;
            try {
                String bad = prefs.getString("bad_web_version", "");
                String v = updater.check(bad);
                if (v != null) {
                    ui.post(() -> announceWebUpdate(v));
                    webMsg = null;
                } else {
                    webMsg = "Appli à jour (" + updater.activeVersion() + ").";
                }
            } catch (Exception e) {
                webMsg = "Mise à jour impossible (" + e.getMessage() + "). Elle sera retentée plus tard.";
            }
            ApkUpdater.Release rel = null;
            try {
                rel = ApkUpdater.check();
            } catch (Exception ignored) {
            }
            final ApkUpdater.Release found = rel;
            final String msg = webMsg;
            ui.post(() -> {
                if (found != null) {
                    apkOffer = found;
                    if (manual) apkDialogShown = false;
                    offerApkIfAny();
                } else if (manual && msg != null) {
                    Toast.makeText(this, msg, Toast.LENGTH_LONG).show();
                }
            });
        });
    }

    private void announceWebUpdate(String version) {
        emit("update", "{\"version\":" + JSONObject.quote(version) + "}");
    }

    private void offerApkIfAny() {
        if (apkOffer == null || jobRunning || apkDialogShown || isFinishing()) return;
        apkDialogShown = true;
        ApkUpdater.Release r = apkOffer;
        new AlertDialog.Builder(this)
                .setTitle("Nouvelle version d’ArcLibre")
                .setMessage(r.name + "\n\nCette mise à jour concerne l’application Android elle-même. "
                        + "Les réglages et matériaux sont conservés.")
                .setPositiveButton("Installer", (d, w) -> downloadApk(r))
                .setNegativeButton("Plus tard", null)
                .show();
    }

    private void downloadApk(ApkUpdater.Release r) {
        Toast.makeText(this, "Téléchargement de la mise à jour…", Toast.LENGTH_SHORT).show();
        bg.execute(() -> {
            try {
                File f = ApkUpdater.download(this, r);
                ui.post(() -> {
                    apkFile = f;
                    installApk();
                });
            } catch (Exception e) {
                ui.post(() -> Toast.makeText(this, "Téléchargement impossible : " + e.getMessage(), Toast.LENGTH_LONG).show());
            }
        });
    }

    private void installApk() {
        if (apkFile == null || jobRunning) return;
        if (Build.VERSION.SDK_INT >= 26 && !getPackageManager().canRequestPackageInstalls()) {
            new AlertDialog.Builder(this)
                    .setTitle("Autorisation nécessaire")
                    .setMessage("Pour installer la mise à jour, autorisez ArcLibre à installer des applications "
                            + "(une seule fois), puis revenez dans l’appli.")
                    .setPositiveButton("Ouvrir les réglages", (d, w) -> startActivity(new Intent(
                            Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, Uri.parse("package:" + getPackageName()))))
                    .setNegativeButton("Annuler", (d, w) -> apkFile = null)
                    .show();
            return;
        }
        File f = apkFile;
        apkFile = null;
        try {
            startActivity(ApkUpdater.installIntent(this, f));
        } catch (ActivityNotFoundException e) {
            Toast.makeText(this, "Installation impossible sur cet appareil.", Toast.LENGTH_LONG).show();
        }
    }

    // ---------------------------------------------------------------- fichiers

    private boolean openFileChooser(ValueCallback<Uri[]> cb, WebChromeClient.FileChooserParams p) {
        if (fileCallback != null) fileCallback.onReceiveValue(null);
        fileCallback = cb;
        String[] accept = p.getAcceptTypes();
        boolean image = accept != null && accept.length > 0 && accept[0] != null && accept[0].startsWith("image");
        Intent intent;
        photoUri = null;
        if (image && p.isCaptureEnabled()) {
            try {
                File dir = new File(getCacheDir(), "photos");
                WebUpdater.deleteTree(dir);
                //noinspection ResultOfMethodCallIgnored
                dir.mkdirs();
                File f = new File(dir, "croquis-" + System.currentTimeMillis() + ".jpg");
                photoUri = FileProvider.getUriForFile(this, BuildConfig.APPLICATION_ID + ".files", f);
                intent = new Intent(MediaStore.ACTION_IMAGE_CAPTURE)
                        .putExtra(MediaStore.EXTRA_OUTPUT, photoUri)
                        .addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION | Intent.FLAG_GRANT_READ_URI_PERMISSION);
            } catch (IllegalArgumentException e) {
                intent = null;
            }
        } else {
            intent = null;
        }
        if (intent == null) {
            photoUri = null;
            intent = new Intent(Intent.ACTION_GET_CONTENT)
                    .addCategory(Intent.CATEGORY_OPENABLE)
                    .setType(image ? "image/*" : "*/*");
            if (p.getMode() == WebChromeClient.FileChooserParams.MODE_OPEN_MULTIPLE)
                intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        }
        try {
            startActivityForResult(intent, REQ_FILE);
            return true;
        } catch (ActivityNotFoundException e) {
            fileCallback = null;
            Toast.makeText(this, "Aucune application pour choisir le fichier.", Toast.LENGTH_LONG).show();
            return false;
        }
    }

    private void startSave(String name, String mime, byte[] data) {
        pendingSave = data;
        pendingSaveName = name;
        Intent i = new Intent(Intent.ACTION_CREATE_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE)
                .setType(mime == null || mime.isEmpty() ? "application/octet-stream" : mime)
                .putExtra(Intent.EXTRA_TITLE, name);
        try {
            startActivityForResult(i, REQ_SAVE);
        } catch (ActivityNotFoundException e) {
            pendingSave = null;
            Toast.makeText(this, "Enregistrement impossible sur cet appareil.", Toast.LENGTH_LONG).show();
        }
    }

    @Override
    protected void onActivityResult(int req, int result, Intent data) {
        super.onActivityResult(req, result, data);
        if (req == REQ_FILE) {
            ValueCallback<Uri[]> cb = fileCallback;
            fileCallback = null;
            if (cb == null) return;
            Uri[] uris = null;
            if (result == RESULT_OK) {
                if (photoUri != null) uris = new Uri[]{photoUri};
                else if (data != null && data.getClipData() != null) {
                    int n = data.getClipData().getItemCount();
                    uris = new Uri[n];
                    for (int i = 0; i < n; i++) uris[i] = data.getClipData().getItemAt(i).getUri();
                } else if (data != null && data.getData() != null) uris = new Uri[]{data.getData()};
            }
            cb.onReceiveValue(uris);
        } else if (req == REQ_SAVE) {
            byte[] bytes = pendingSave;
            String name = pendingSaveName;
            pendingSave = null;
            if (result != RESULT_OK || data == null || data.getData() == null || bytes == null) return;
            try (OutputStream os = getContentResolver().openOutputStream(data.getData(), "wt")) {
                if (os == null) throw new IOException("flux indisponible");
                os.write(bytes);
                Toast.makeText(this, name + " enregistré.", Toast.LENGTH_SHORT).show();
            } catch (IOException e) {
                Toast.makeText(this, "Enregistrement impossible : " + e.getMessage(), Toast.LENGTH_LONG).show();
            }
        }
    }

    // ---------------------------------------------------------------- cycle de vie

    private void handleUsbIntent(Intent i) {
        if (i != null && UsbManager.ACTION_USB_DEVICE_ATTACHED.equals(i.getAction())) ui.post(this::attached);
    }

    /** Machine branchee : la page se connecte d'elle-meme (une seule fois par branchement). */
    private void attached() {
        if (!pageReady) {
            pendingAttach = true;
            return;
        }
        // Un branchement arrive a la fois par l'intent et par la diffusion : un seul suffit.
        long now = android.os.SystemClock.elapsedRealtime();
        if (now - lastAttach < 3000) return;
        lastAttach = now;
        if (web != null) web.evaluateJavascript("window.__arcNative&&window.__arcNative.emit(\"attached\",{})", null);
    }

    @Override
    protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        handleUsbIntent(intent);
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (apkFile != null) installApk();
        else if (pageReady) checkUpdates(false);
    }

    @Override
    public void onBackPressed() {
        // Pas de fermeture accidentelle (surtout pendant une decoupe) : l'appli passe en arriere-plan.
        moveTaskToBack(true);
    }

    @Override
    protected void onDestroy() {
        ui.removeCallbacksAndMessages(null);
        serial.stop();
        wifi.stop();
        if (web != null) {
            web.destroy();
            web = null;
        }
        bg.shutdownNow();
        super.onDestroy();
    }
}
