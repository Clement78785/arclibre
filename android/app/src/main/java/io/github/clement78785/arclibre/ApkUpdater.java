package io.github.clement78785.arclibre;

import android.content.Context;
import android.content.Intent;
import android.net.Uri;

import androidx.core.content.FileProvider;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;

/**
 * Mise a jour de l'application Android elle-meme (partie native : liaison USB, etc.).
 * Les versions sont publiees comme "releases" GitHub dont le nom de tag est android-v<numero>,
 * avec un fichier ArcLibre.apk. Android demande toujours a l'utilisateur de confirmer l'installation.
 */
final class ApkUpdater {
    static final class Release {
        final int code;
        final String name;
        final String url;

        Release(int code, String name, String url) {
            this.code = code;
            this.name = name;
            this.url = url;
        }
    }

    private ApkUpdater() {
    }

    /** Derniere version publiee plus recente que celle installee, ou null. Appel bloquant. */
    static Release check() throws Exception {
        String api = "https://api.github.com/repos/" + BuildConfig.GITHUB_REPO + "/releases?per_page=15";
        HttpURLConnection c = (HttpURLConnection) new URL(api).openConnection();
        c.setConnectTimeout(15000);
        c.setReadTimeout(30000);
        c.setRequestProperty("Accept", "application/vnd.github+json");
        c.setRequestProperty("User-Agent", "ArcLibre-Android");
        String body;
        try {
            if (c.getResponseCode() != 200) return null;
            try (InputStream in = c.getInputStream()) {
                body = new String(WebUpdater.readAll(in), StandardCharsets.UTF_8);
            }
        } finally {
            c.disconnect();
        }
        JSONArray arr = new JSONArray(body);
        Release best = null;
        for (int i = 0; i < arr.length(); i++) {
            JSONObject r = arr.getJSONObject(i);
            if (r.optBoolean("draft") || r.optBoolean("prerelease")) continue;
            String tag = r.optString("tag_name");
            if (!tag.startsWith("android-v")) continue;
            int code;
            try {
                code = Integer.parseInt(tag.substring("android-v".length()));
            } catch (NumberFormatException e) {
                continue;
            }
            JSONArray assets = r.optJSONArray("assets");
            if (assets == null) continue;
            String url = null;
            for (int j = 0; j < assets.length(); j++) {
                JSONObject a = assets.getJSONObject(j);
                if (a.optString("name").endsWith(".apk")) url = a.optString("browser_download_url");
            }
            if (url == null || !url.startsWith("https://github.com/" + BuildConfig.GITHUB_REPO + "/")) continue;
            if (best == null || code > best.code) best = new Release(code, r.optString("name", tag), url);
        }
        return best != null && best.code > BuildConfig.VERSION_CODE ? best : null;
    }

    /** Telecharge l'APK dans le cache de l'appli. Appel bloquant. */
    static File download(Context ctx, Release r) throws IOException {
        File dir = new File(ctx.getCacheDir(), "apk");
        WebUpdater.deleteTree(dir);
        if (!dir.mkdirs()) throw new IOException("stockage inaccessible");
        File out = new File(dir, "ArcLibre-" + r.code + ".apk");
        HttpURLConnection c = (HttpURLConnection) new URL(r.url).openConnection();
        c.setConnectTimeout(15000);
        c.setReadTimeout(60000);
        c.setInstanceFollowRedirects(true);
        c.setRequestProperty("User-Agent", "ArcLibre-Android");
        try {
            if (c.getResponseCode() != 200) throw new IOException("HTTP " + c.getResponseCode());
            try (InputStream in = c.getInputStream(); OutputStream os = new FileOutputStream(out)) {
                byte[] buf = new byte[65536];
                int n;
                while ((n = in.read(buf)) > 0) os.write(buf, 0, n);
            }
        } finally {
            c.disconnect();
        }
        if (out.length() < 100_000) throw new IOException("fichier incomplet");
        return out;
    }

    static Intent installIntent(Context ctx, File apk) {
        Uri uri = FileProvider.getUriForFile(ctx, BuildConfig.APPLICATION_ID + ".files", apk);
        return new Intent(Intent.ACTION_VIEW)
                .setDataAndType(uri, "application/vnd.android.package-archive")
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_ACTIVITY_NEW_TASK);
    }
}
