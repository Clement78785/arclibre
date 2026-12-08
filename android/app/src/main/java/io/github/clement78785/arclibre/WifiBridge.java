package io.github.clement78785.arclibre;

import android.content.Context;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.util.Base64;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.SocketTimeoutException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Liaison WiFi vers la carte (module Wi-Fi ESP32, voir esp32/README.md) : socket TCP brut.
 *
 * Le socket est lie explicitement au reseau WiFi, et seulement lui : le reste de l'appli
 * (mises a jour, WebView) continue d'utiliser le reseau par defaut, donc les donnees mobiles,
 * meme quand le WiFi de la carte n'a pas d'acces a Internet. Sans cela, Android envoie le trafic
 * vers 192.168.4.1 sur le reseau mobile et la connexion echoue.
 */
final class WifiBridge {
    private static final int CONNECT_TIMEOUT_MS = 5000;
    // L'appli interroge GRBL 4 fois par seconde : 6 s sans aucun octet = liaison morte.
    private static final int SILENCE_TIMEOUT_MS = 6000;

    private final Context ctx;
    private final SerialBridge.Events events;
    private final ExecutorService writer = Executors.newSingleThreadExecutor();
    private final ExecutorService connector = Executors.newSingleThreadExecutor();

    private Socket socket;
    private OutputStream out;
    private Thread reader;
    private int generation;

    WifiBridge(Context ctx, SerialBridge.Events events) {
        this.ctx = ctx.getApplicationContext();
        this.events = events;
    }

    boolean isOpen() {
        synchronized (this) {
            return socket != null;
        }
    }

    /** Premier reseau WiFi actif (connecte, meme sans Internet). */
    private Network wifiNetwork() {
        ConnectivityManager cm = (ConnectivityManager) ctx.getSystemService(Context.CONNECTIVITY_SERVICE);
        if (cm == null) return null;
        for (Network n : cm.getAllNetworks()) {
            NetworkCapabilities c = cm.getNetworkCapabilities(n);
            if (c != null && c.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) return n;
        }
        return null;
    }

    void open(final String host, final int port) {
        close();
        final int gen;
        synchronized (this) {
            gen = ++generation;
        }
        connector.execute(() -> connect(host, port, gen));
    }

    private void connect(String host, int port, int gen) {
        // Pas de reseau WiFi client : c'est le cas quand la carte a rejoint le partage de connexion de ce
        // telephone (il est alors le point d'acces). La connexion normale suffit : le sous-reseau est local.
        Network wifi = wifiNetwork();
        Socket s = new Socket();
        try {
            InetAddress addr;
            if (wifi != null) {
                wifi.bindSocket(s);
                try {
                    addr = wifi.getByName(host);
                } catch (IOException e) {
                    addr = InetAddress.getByName(host);
                }
            } else {
                addr = InetAddress.getByName(host);
            }
            s.connect(new InetSocketAddress(addr, port), CONNECT_TIMEOUT_MS);
            s.setTcpNoDelay(true);
            s.setKeepAlive(true);
            s.setSoTimeout(SILENCE_TIMEOUT_MS);
            synchronized (this) {
                if (gen != generation) {
                    closeQuietly(s);
                    return;
                }
                socket = s;
                out = s.getOutputStream();
            }
        } catch (IOException e) {
            closeQuietly(s);
            if (gen == currentGeneration())
                fail("Impossible de joindre la carte à " + host + ":" + port + " (" + e.getMessage() + "). "
                        + (wifi == null ? "Le téléphone n’est connecté à aucun WiFi : rejoignez le réseau de la carte (ArcLibre-…) "
                                + "dans les réglages, en gardant les données mobiles activées. "
                                : "Vérifiez que la carte est allumée, que le téléphone est sur son WiFi (ArcLibre-… ou votre réseau) ")
                        + "et que l’adresse est la bonne.");
            return;
        }
        JSONObject o = new JSONObject();
        try {
            o.put("ok", true).put("label", "WiFi " + host);
        } catch (JSONException ignored) {
        }
        events.emit("open", o.toString());
        startReader(s, gen);
    }

    private synchronized int currentGeneration() {
        return generation;
    }

    private void startReader(final Socket s, final int gen) {
        Thread t = new Thread(() -> {
            byte[] buf = new byte[1024];
            try {
                InputStream in = s.getInputStream();
                for (;;) {
                    int n;
                    try {
                        n = in.read(buf);
                    } catch (SocketTimeoutException e) {
                        break;
                    }
                    if (n < 0) break;
                    if (n > 0) {
                        events.emit("data", JSONObject.quote(
                                Base64.encodeToString(buf, 0, n, Base64.NO_WRAP)));
                    }
                }
            } catch (IOException ignored) {
            }
            lost(gen);
        }, "wifi-reader");
        t.setDaemon(true);
        synchronized (this) {
            reader = t;
        }
        t.start();
    }

    void write(String base64) {
        final byte[] data = Base64.decode(base64, Base64.DEFAULT);
        final int gen = currentGeneration();
        writer.execute(() -> {
            OutputStream o;
            synchronized (this) {
                o = out;
            }
            if (o == null) return;
            try {
                o.write(data);
                o.flush();
            } catch (IOException e) {
                lost(gen);
            }
        });
    }

    /** Fermeture demandee par la page : pas d'evenement "close". */
    void close() {
        Socket s;
        synchronized (this) {
            generation++;
            s = socket;
            socket = null;
            out = null;
            reader = null;
        }
        closeQuietly(s);
    }

    /** Liaison perdue (WiFi coupe, carte eteinte, silence) : la page est prevenue. */
    private void lost(int gen) {
        Socket s;
        synchronized (this) {
            if (gen != generation || socket == null) return;
            s = socket;
            socket = null;
            out = null;
            reader = null;
            generation++;
        }
        closeQuietly(s);
        events.emit("close", "{}");
    }

    private void fail(String message) {
        JSONObject o = new JSONObject();
        try {
            o.put("ok", false).put("error", message).put("cancelled", false);
        } catch (JSONException ignored) {
        }
        events.emit("open", o.toString());
    }

    private static void closeQuietly(Socket s) {
        if (s == null) return;
        try {
            s.close();
        } catch (IOException ignored) {
        }
    }

    void stop() {
        close();
        writer.shutdownNow();
        connector.shutdownNow();
    }
}
