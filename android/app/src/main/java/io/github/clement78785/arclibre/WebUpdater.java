package io.github.clement78785.arclibre;

import android.content.Context;
import android.content.res.AssetManager;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Mise a jour a distance de l'application web (index.html, app.js, app.css...), sans reinstaller l'APK.
 *
 * La version embarquee dans l'APK fonctionne hors ligne. Quand Internet est disponible, sw.js est lu
 * sur GitHub Pages : si sa constante VERSION est plus recente, tous les fichiers de sa liste FILES
 * sont telecharges dans un dossier a part. Ils ne sont utilises qu'une fois tous recus et verifies,
 * et seulement au prochain chargement de la page (jamais pendant une decoupe).
 */
final class WebUpdater {
    private static final Pattern VERSION = Pattern.compile("const VERSION = '([^']+)'");
    private static final Pattern FILES = Pattern.compile("const FILES = \\[([^\\]]*)\\]");
    private static final Pattern ITEM = Pattern.compile("'([^']+)'");
    private static final String DONE = ".complete";

    private final Context ctx;
    private final File root;
    private final String bundled;
    private volatile String active;
    private volatile File activeDir;

    WebUpdater(Context ctx) {
        this.ctx = ctx.getApplicationContext();
        this.root = new File(ctx.getFilesDir(), "web");
        this.bundled = readBundledVersion(ctx.getAssets());
        selectNewest();
    }

    String bundledVersion() {
        return bundled;
    }

    String activeVersion() {
        return active;
    }

    /** Dossier des fichiers telecharges actifs, ou null pour ceux de l'APK. */
    File activeDir() {
        return activeDir;
    }

    /** Version telechargee prete et plus recente que celle affichee, ou null. */
    String pendingVersion() {
        String v = newestReady();
        return v != null && compare(v, active) > 0 ? v : null;
    }

    /** Passe a la version telechargee la plus recente (a appeler juste avant de recharger la page). */
    void selectNewest() {
        String v = newestReady();
        if (v != null && compare(v, bundled) > 0) {
            active = v;
            activeDir = new File(root, v);
        } else {
            active = bundled;
            activeDir = null;
        }
        cleanup();
    }

    /** Revient aux fichiers de l'APK et efface les telechargements (secours). */
    void reset() {
        deleteTree(root);
        active = bundled;
        activeDir = null;
    }

    private String newestReady() {
        String best = null;
        File[] dirs = root.listFiles();
        if (dirs == null) return null;
        for (File d : dirs) {
            if (!d.isDirectory() || !new File(d, DONE).exists()) continue;
            if (best == null || compare(d.getName(), best) > 0) best = d.getName();
        }
        return best;
    }

    /** Efface les versions anterieures a celle affichee et les telechargements interrompus. */
    private void cleanup() {
        File[] dirs = root.listFiles();
        if (dirs == null) return;
        for (File d : dirs) {
            if (d.getName().endsWith(".part")) continue; // telechargement peut-etre en cours
            boolean complete = new File(d, DONE).exists();
            if (!complete || compare(d.getName(), active) < 0) deleteTree(d);
        }
    }

    /**
     * Verifie en ligne et telecharge une nouvelle version. Appel bloquant (thread de fond).
     *
     * @param skipVersion version deja essayee et qui ne demarrait pas (ignoree)
     * @return la version nouvellement prete, ou null s'il n'y a rien de nouveau.
     */
    synchronized String check(String skipVersion) throws IOException {
        String base = BuildConfig.WEB_BASE;
        String sw = new String(get(base + "sw.js?t=" + System.currentTimeMillis()), StandardCharsets.UTF_8);
        Matcher mv = VERSION.matcher(sw);
        Matcher mf = FILES.matcher(sw);
        if (!mv.find() || !mf.find()) throw new IOException("sw.js illisible");
        String version = mv.group(1);
        if (!version.matches("[0-9A-Za-z._-]+")) throw new IOException("version invalide");
        String newest = newestReady();
        String current = newest != null && compare(newest, active) > 0 ? newest : active;
        if (compare(version, current) <= 0 || version.equals(skipVersion)) return null;

        List<String> files = new ArrayList<>();
        Matcher mi = ITEM.matcher(mf.group(1));
        while (mi.find()) {
            String f = mi.group(1);
            if (f.equals("./") || f.isEmpty()) continue;
            if (f.startsWith("/") || f.contains("..")) throw new IOException("chemin refuse : " + f);
            files.add(f);
        }
        if (!files.contains("index.html") || !files.contains("app.js")) throw new IOException("liste de fichiers incomplete");
        files.add("sw.js");

        File[] old = root.listFiles();
        if (old != null) for (File d : old) if (d.getName().endsWith(".part")) deleteTree(d);
        File tmp = new File(root, version + ".part");
        if (!tmp.mkdirs()) throw new IOException("stockage plein ou inaccessible");
        String bust = "?v=" + version;
        for (String f : files) {
            byte[] data = f.equals("sw.js") ? sw.getBytes(StandardCharsets.UTF_8) : get(base + f + bust);
            File out = new File(tmp, f);
            File parent = out.getParentFile();
            if (parent != null && !parent.isDirectory() && !parent.mkdirs()) throw new IOException("ecriture impossible");
            try (OutputStream os = new FileOutputStream(out)) {
                os.write(data);
            }
        }
        // Controle : app.js doit porter le meme numero que sw.js (sinon GitHub Pages n'est pas a jour partout).
        String app = new String(readFile(new File(tmp, "app.js")), StandardCharsets.UTF_8);
        if (!app.contains("\"" + version + "\"")) {
            deleteTree(tmp);
            throw new IOException("app.js et sw.js ne portent pas la meme version");
        }
        File done = new File(tmp, DONE);
        if (!done.createNewFile()) throw new IOException("ecriture impossible");
        File dest = new File(root, version);
        deleteTree(dest);
        if (!tmp.renameTo(dest)) throw new IOException("ecriture impossible");
        return version;
    }

    private static byte[] get(String url) throws IOException {
        HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
        c.setConnectTimeout(15000);
        c.setReadTimeout(30000);
        c.setUseCaches(false);
        c.setRequestProperty("Cache-Control", "no-cache");
        try {
            int code = c.getResponseCode();
            if (code != 200) throw new IOException("HTTP " + code + " pour " + url);
            long expected = c.getContentLengthLong();
            byte[] data;
            try (InputStream in = c.getInputStream()) {
                data = readAll(in);
            }
            // Avec compression gzip la longueur annoncee est celle du flux compresse : controle seulement sans compression.
            String enc = c.getContentEncoding();
            if (expected >= 0 && (enc == null || enc.equals("identity")) && data.length != expected)
                throw new IOException("telechargement incomplet : " + url);
            if (data.length == 0) throw new IOException("fichier vide : " + url);
            return data;
        } finally {
            c.disconnect();
        }
    }

    static String readBundledVersion(AssetManager am) {
        try (InputStream in = am.open("www/sw.js")) {
            Matcher m = VERSION.matcher(new String(readAll(in), StandardCharsets.UTF_8));
            if (m.find()) return m.group(1);
        } catch (IOException ignored) {
        }
        return "0";
    }

    /** Compare deux numeros de version du type 0.4.3 (les parties numeriques sont comparees en nombres). */
    static int compare(String a, String b) {
        if (a == null) return b == null ? 0 : -1;
        if (b == null) return 1;
        String[] pa = a.split("[.\\-]"), pb = b.split("[.\\-]");
        for (int i = 0; i < Math.max(pa.length, pb.length); i++) {
            String x = i < pa.length ? pa[i] : "0", y = i < pb.length ? pb[i] : "0";
            int c;
            if (x.matches("\\d+") && y.matches("\\d+")) c = Long.compare(Long.parseLong(x), Long.parseLong(y));
            else c = x.compareTo(y);
            if (c != 0) return c;
        }
        return 0;
    }

    static byte[] readAll(InputStream in) throws IOException {
        ByteArrayOutputStream bo = new ByteArrayOutputStream();
        byte[] buf = new byte[16384];
        int n;
        while ((n = in.read(buf)) > 0) bo.write(buf, 0, n);
        return bo.toByteArray();
    }

    private static byte[] readFile(File f) throws IOException {
        try (InputStream in = new java.io.FileInputStream(f)) {
            return readAll(in);
        }
    }

    static void deleteTree(File f) {
        if (f == null || !f.exists()) return;
        File[] kids = f.listFiles();
        if (kids != null) for (File k : kids) deleteTree(k);
        //noinspection ResultOfMethodCallIgnored
        f.delete();
    }
}
