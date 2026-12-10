package io.github.clement78785.arclibre;

import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.hardware.usb.UsbConstants;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbInterface;
import android.hardware.usb.UsbManager;
import android.os.Build;
import android.util.Base64;

import androidx.core.content.ContextCompat;

import com.hoho.android.usbserial.driver.CdcAcmSerialDriver;
import com.hoho.android.usbserial.driver.UsbSerialDriver;
import com.hoho.android.usbserial.driver.UsbSerialPort;
import com.hoho.android.usbserial.driver.UsbSerialProber;
import com.hoho.android.usbserial.util.SerialInputOutputManager;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.IOException;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Liaison serie USB native (CH340, CP210x, FTDI, PL2303, CDC : Arduino, STM32, ESP32...).
 * Remplace WebUSB / Web Serial, peu fiables ou absents sous Android.
 * Les evenements sont renvoyes a la page par {@link Events}.
 */
final class SerialBridge {
    interface Events {
        void emit(String type, String jsonPayload);
    }

    private static final String ACTION_PERMISSION = BuildConfig.APPLICATION_ID + ".USB_PERMISSION";
    private static final int WRITE_TIMEOUT_MS = 2000;

    private final Context ctx;
    private final UsbManager usb;
    private final Events events;
    private final ExecutorService writer = Executors.newSingleThreadExecutor();

    private UsbSerialPort port;
    private UsbDevice device;
    private SerialInputOutputManager io;
    private int pendingBaud;
    private UsbSerialDriver pendingDriver;
    private boolean receiversOn;

    SerialBridge(Context ctx, Events events) {
        this.ctx = ctx.getApplicationContext();
        this.usb = (UsbManager) ctx.getSystemService(Context.USB_SERVICE);
        this.events = events;
    }

    private final BroadcastReceiver receiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context c, Intent intent) {
            String action = intent.getAction();
            if (ACTION_PERMISSION.equals(action)) {
                UsbSerialDriver drv = pendingDriver;
                pendingDriver = null;
                if (drv == null) return;
                if (usb.hasPermission(drv.getDevice())) openDriver(drv, pendingBaud);
                else openResult(false, "Autorisation USB refusée. Touchez Connecter puis acceptez la demande d’Android.", true);
            } else if (UsbManager.ACTION_USB_DEVICE_ATTACHED.equals(action)) {
                // Branchement pendant que l'appli est ouverte : la page se connecte d'elle-meme.
                if (port == null) events.emit("attached", "{}");
            } else if (UsbManager.ACTION_USB_DEVICE_DETACHED.equals(action)) {
                UsbDevice d = intent.getParcelableExtra(UsbManager.EXTRA_DEVICE);
                if (d != null && device != null && d.getDeviceId() == device.getDeviceId()) lost();
            }
        }
    };

    void start() {
        if (receiversOn) return;
        IntentFilter f = new IntentFilter();
        f.addAction(ACTION_PERMISSION);
        f.addAction(UsbManager.ACTION_USB_DEVICE_DETACHED);
        f.addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED);
        ContextCompat.registerReceiver(ctx, receiver, f, ContextCompat.RECEIVER_NOT_EXPORTED);
        receiversOn = true;
    }

    void stop() {
        close();
        if (receiversOn) {
            try {
                ctx.unregisterReceiver(receiver);
            } catch (IllegalArgumentException ignored) {
            }
            receiversOn = false;
        }
    }

    boolean isOpen() {
        return port != null;
    }

    /** Liste des adaptateurs reconnus (pour le diagnostic). */
    String list() {
        StringBuilder sb = new StringBuilder("[");
        for (UsbSerialDriver d : drivers()) {
            if (sb.length() > 1) sb.append(',');
            sb.append(JSONObject.quote(label(d)));
        }
        return sb.append(']').toString();
    }

    /** Tout ce qu'Android voit sur la prise USB (diagnostic). */
    String report() {
        JSONObject o = new JSONObject();
        try {
            o.put("host", ctx.getPackageManager().hasSystemFeature(android.content.pm.PackageManager.FEATURE_USB_HOST));
            o.put("open", port != null);
            List<UsbSerialDriver> drv = drivers();
            org.json.JSONArray arr = new org.json.JSONArray();
            for (UsbDevice dev : usb.getDeviceList().values()) {
                JSONObject d = new JSONObject();
                d.put("id", String.format(Locale.ROOT, "%04x:%04x", dev.getVendorId(), dev.getProductId()));
                String name = null;
                try {
                    name = (dev.getManufacturerName() != null ? dev.getManufacturerName() + " " : "")
                            + (dev.getProductName() != null ? dev.getProductName() : "");
                } catch (SecurityException ignored) {
                }
                d.put("name", name == null || name.trim().isEmpty() ? "?" : name.trim());
                StringBuilder cls = new StringBuilder();
                for (int i = 0; i < dev.getInterfaceCount(); i++) {
                    if (i > 0) cls.append(',');
                    cls.append(dev.getInterface(i).getInterfaceClass());
                }
                d.put("classes", cls.toString());
                d.put("permission", usb.hasPermission(dev));
                String kind = null;
                for (UsbSerialDriver x : drv)
                    if (x.getDevice().getDeviceId() == dev.getDeviceId())
                        kind = x.getClass().getSimpleName().replace("SerialDriver", "");
                d.put("driver", kind == null ? JSONObject.NULL : kind);
                arr.put(d);
            }
            o.put("devices", arr);
        } catch (JSONException ignored) {
        }
        return o.toString();
    }

    private List<UsbSerialDriver> drivers() {
        List<UsbSerialDriver> out = new ArrayList<>(UsbSerialProber.getDefaultProber().findAllDrivers(usb));
        // Cartes CDC inconnues de la table (STM32 grblHAL, ESP32-S3, RP2040...) : pilote CDC generique.
        for (UsbDevice dev : usb.getDeviceList().values()) {
            boolean known = false;
            for (UsbSerialDriver d : out) if (d.getDevice().getDeviceId() == dev.getDeviceId()) known = true;
            if (!known && hasCdcData(dev)) out.add(new CdcAcmSerialDriver(dev));
        }
        return out;
    }

    private static boolean hasCdcData(UsbDevice dev) {
        for (int i = 0; i < dev.getInterfaceCount(); i++) {
            UsbInterface itf = dev.getInterface(i);
            if (itf.getInterfaceClass() == UsbConstants.USB_CLASS_CDC_DATA) return true;
        }
        return false;
    }

    private static String label(UsbSerialDriver d) {
        UsbDevice dev = d.getDevice();
        String kind = d.getClass().getSimpleName().replace("SerialDriver", "");
        String name = Build.VERSION.SDK_INT >= 21 && dev.getProductName() != null ? dev.getProductName() : "USB";
        return String.format(Locale.ROOT, "%s (%s %04x:%04x)", name, kind, dev.getVendorId(), dev.getProductId());
    }

    /** Ouvre le premier adaptateur serie trouve ; demande l'autorisation d'Android si besoin. */
    synchronized void open(int baud) {
        if (port != null) close();
        List<UsbSerialDriver> list = drivers();
        if (list.isEmpty()) {
            boolean any = !usb.getDeviceList().isEmpty();
            openResult(false, any
                    ? "L’appareil USB branché n’est pas reconnu comme une liaison série. Vérifiez qu’il s’agit bien de la carte de la machine."
                    : "Android ne voit aucun appareil sur la prise USB. "
                    + "1) Déverrouillez le téléphone avant de brancher. "
                    + "2) Utilisez un adaptateur OTG (USB-C mâle vers USB-A femelle) avec le câble USB d’origine de la carte : beaucoup de câbles USB-C vers USB-B ne font pas passer le téléphone en mode hôte. "
                    + "3) Essai : branchez une clé USB ou une souris avec le même adaptateur ; si Android ne réagit pas, l’adaptateur ou le câble est en cause. "
                    + "4) Samsung : Paramètres → Sécurité et confidentialité → Blocage automatique, désactivez-le pour essayer. "
                    + "Détails : Paramètres (engrenage) → Appareil → Diagnostic USB.",
                    false);
            return;
        }
        UsbSerialDriver drv = list.get(0);
        if (usb.hasPermission(drv.getDevice())) {
            openDriver(drv, baud);
            return;
        }
        pendingBaud = baud;
        pendingDriver = drv;
        int flags = Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0;
        Intent i = new Intent(ACTION_PERMISSION).setPackage(ctx.getPackageName());
        usb.requestPermission(drv.getDevice(), PendingIntent.getBroadcast(ctx, 0, i, flags));
    }

    private synchronized void openDriver(UsbSerialDriver drv, int baud) {
        UsbDeviceConnection conn = usb.openDevice(drv.getDevice());
        if (conn == null) {
            openResult(false, "Android refuse l’accès à l’adaptateur USB. Débranchez puis rebranchez le câble, puis touchez Connecter.", false);
            return;
        }
        UsbSerialPort p = drv.getPorts().get(0);
        try {
            p.open(conn);
            p.setParameters(baud, 8, UsbSerialPort.STOPBITS_1, UsbSerialPort.PARITY_NONE);
            try {
                // Comme un terminal sur ordinateur : DTR/RTS actifs (les cartes Arduino redemarrent et GRBL s'annonce).
                p.setDTR(true);
                p.setRTS(true);
            } catch (IOException | UnsupportedOperationException ignored) {
            }
        } catch (Exception e) {
            try {
                p.close();
            } catch (IOException ignored) {
            }
            openResult(false, "Impossible d’ouvrir la liaison série (" + e.getMessage() + "). Débranchez puis rebranchez le câble, puis touchez Connecter.", false);
            return;
        }
        port = p;
        device = drv.getDevice();
        io = new SerialInputOutputManager(p, new SerialInputOutputManager.Listener() {
            @Override
            public void onNewData(byte[] data) {
                events.emit("data", JSONObject.quote(Base64.encodeToString(data, Base64.NO_WRAP)));
            }

            @Override
            public void onRunError(Exception e) {
                lost();
            }
        });
        io.start();
        JSONObject o = new JSONObject();
        try {
            o.put("ok", true).put("label", label(drv));
        } catch (JSONException ignored) {
        }
        events.emit("open", o.toString());
    }

    private void openResult(boolean ok, String error, boolean cancelled) {
        JSONObject o = new JSONObject();
        try {
            o.put("ok", ok).put("error", error).put("cancelled", cancelled);
        } catch (JSONException ignored) {
        }
        events.emit("open", o.toString());
    }

    void write(String base64) {
        final byte[] data = Base64.decode(base64, Base64.DEFAULT);
        writer.execute(() -> {
            UsbSerialPort p = port;
            if (p == null) return;
            try {
                p.write(data, WRITE_TIMEOUT_MS);
            } catch (IOException e) {
                lost();
            }
        });
    }

    /** Fermeture demandee par la page : pas d'evenement "close". */
    synchronized void close() {
        shutdown();
    }

    /** Liaison perdue (cable debranche, erreur) : la page est prevenue. */
    private void lost() {
        boolean was;
        synchronized (this) {
            was = port != null;
            shutdown();
        }
        if (was) events.emit("close", "{}");
    }

    private void shutdown() {
        pendingDriver = null;
        if (io != null) {
            io.setListener(null);
            io.stop();
            io = null;
        }
        if (port != null) {
            try {
                port.close();
            } catch (IOException ignored) {
            }
            port = null;
        }
        device = null;
    }
}
