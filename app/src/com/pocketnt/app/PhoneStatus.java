package com.pocketnt.app;

import android.Manifest;
import android.annotation.SuppressLint;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.media.AudioDeviceInfo;
import android.media.AudioManager;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.NetworkRequest;
import android.net.wifi.WifiInfo;
import android.net.wifi.WifiManager;
import android.nfc.NfcAdapter;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
import android.provider.Settings;
import android.telephony.SignalStrength;
import android.telephony.TelephonyManager;

import java.util.List;

/**
 * Collects live Android device status (Wi-Fi / 4G / 5G / SIM carrier & signal bars, Bluetooth,
 * NFC, Battery Saver, external display, virtual mouse, screen brightness) and forwards it to the
 * Windows shell via {@link Link#phoneStatus}.
 */
final class PhoneStatus {
    static final int FLAG_VALID = 1 << 0;
    static final int FLAG_BT_PRESENT = 1 << 1;
    static final int FLAG_BT_ON = 1 << 2;
    static final int FLAG_BT_CONNECTED = 1 << 3;
    static final int FLAG_NFC_PRESENT = 1 << 4;
    static final int FLAG_NFC_ON = 1 << 5;
    static final int FLAG_BATTERY_SAVER = 1 << 6;
    static final int FLAG_EXTERNAL_CONNECTED = 1 << 7;
    static final int FLAG_EXTERNAL_ACTIVE = 1 << 8;
    static final int FLAG_MOUSE_MODE = 1 << 9;
    static final int FLAG_AWAKE = 1 << 10;
    static final int FLAG_VPN = 1 << 11;
    static final int FLAG_NET_ETH = 1 << 12;
    static final int FLAG_NET_WIFI = 1 << 13;
    static final int FLAG_NET_CELL = 1 << 14;
    static final int FLAG_AUTO_BRIGHTNESS = 1 << 15;
    static final int WIFI_BARS_SHIFT = 16;
    static final int CELL_BARS_SHIFT = 19;

    static final int NET_OFFLINE = 0;
    static final int NET_WIFI = 1;
    static final int NET_CELLULAR = 2;
    static final int NET_ETHERNET = 3;
    static final int NET_VPN_ONLY = 4;

    private static final int POLL_MS = 4000;
    // AOSP BrightnessUtils HLG perceptual curve constants (matches Android Quick Settings slider %).
    private static final double HLG_R = 0.5;
    private static final double HLG_A = 0.17883277;
    private static final double HLG_B = 0.28466892;
    private static final double HLG_C = 0.55991073;

    private final Context app;
    private final Session session;
    private final Handler main = new Handler(Looper.getMainLooper());
    private boolean monitoring;
    private int customBrightness = -1;  // -1 = follow system; 1..100 = user-set perceptual percent
    private float windowBrightness = -1f;  // WindowManager.LayoutParams.BRIGHTNESS_OVERRIDE_NONE (-1) or 0.004..1.0
    private boolean askedWriteSettings;
    private volatile String cachedWifiSsid = "";
    private ConnectivityManager.NetworkCallback netCallback;
    private String lastSent = "";

    private final Runnable poll = new Runnable() {
        @Override
        public void run() {
            if (!monitoring) return;
            push(false);
            main.postDelayed(this, POLL_MS);
        }
    };

    private final BroadcastReceiver receiver = new BroadcastReceiver() {
        @Override
        public void onReceive(Context context, Intent intent) {
            push(false);
        }
    };

    PhoneStatus(Context app, Session session) {
        this.app = app.getApplicationContext();
        this.session = session;
    }

    void startMonitoring() {
        lastSent = "";
        if (!monitoring) {
            monitoring = true;
            IntentFilter f = new IntentFilter();
            f.addAction(PowerManager.ACTION_POWER_SAVE_MODE_CHANGED);
            f.addAction(BluetoothAdapter.ACTION_STATE_CHANGED);
            f.addAction(BluetoothAdapter.ACTION_CONNECTION_STATE_CHANGED);
            f.addAction(NfcAdapter.ACTION_ADAPTER_STATE_CHANGED);
            f.addAction(WifiManager.RSSI_CHANGED_ACTION);
            app.registerReceiver(receiver, f);
            registerNetworkCallback();
            main.postDelayed(poll, POLL_MS);
        }
        push(true);
    }

    void stopMonitoring() {
        if (monitoring) {
            monitoring = false;
            main.removeCallbacks(poll);
            unregisterNetworkCallback();
            try {
                app.unregisterReceiver(receiver);
            } catch (IllegalArgumentException ignored) {
            }
        }
        lastSent = "";
    }

    private void registerNetworkCallback() {
        ConnectivityManager cm = app.getSystemService(ConnectivityManager.class);
        if (cm == null) return;
        try {
            ConnectivityManager.NetworkCallback cb = Build.VERSION.SDK_INT >= 31
                    ? new ConnectivityManager.NetworkCallback(ConnectivityManager.NetworkCallback.FLAG_INCLUDE_LOCATION_INFO) {
                        @Override public void onAvailable(Network n) { main.post(() -> push(false)); }
                        @Override public void onLost(Network n) { cachedWifiSsid = ""; main.post(() -> push(false)); }
                        @Override public void onCapabilitiesChanged(Network n, NetworkCapabilities caps) {
                            updateCachedSsid(caps);
                            main.post(() -> push(false));
                        }
                    }
                    : new ConnectivityManager.NetworkCallback() {
                        @Override public void onAvailable(Network n) { main.post(() -> push(false)); }
                        @Override public void onLost(Network n) { cachedWifiSsid = ""; main.post(() -> push(false)); }
                        @Override public void onCapabilitiesChanged(Network n, NetworkCapabilities caps) {
                            updateCachedSsid(caps);
                            main.post(() -> push(false));
                        }
                    };
            NetworkRequest req = new NetworkRequest.Builder()
                    .addCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
                    .build();
            cm.registerNetworkCallback(req, cb);
            netCallback = cb;
        } catch (RuntimeException ignored) {
        }
    }

    private void unregisterNetworkCallback() {
        if (netCallback == null) return;
        try {
            ConnectivityManager cm = app.getSystemService(ConnectivityManager.class);
            if (cm != null) cm.unregisterNetworkCallback(netCallback);
        } catch (RuntimeException ignored) {
        }
        netCallback = null;
        cachedWifiSsid = "";
    }

    private void updateCachedSsid(NetworkCapabilities caps) {
        if (caps == null || !caps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) return;
        if (Build.VERSION.SDK_INT >= 29 && caps.getTransportInfo() instanceof WifiInfo) {
            String s = cleanSsid(((WifiInfo) caps.getTransportInfo()).getSSID());
            if (!s.isEmpty()) cachedWifiSsid = s;
        }
    }

    private int maxSystemBrightness() {
        try {
            int id = android.content.res.Resources.getSystem()
                    .getIdentifier("config_screenBrightnessSettingMaximum", "integer", "android");
            if (id != 0) {
                int v = android.content.res.Resources.getSystem().getInteger(id);
                if (v >= 255) return v;
            }
        } catch (RuntimeException ignored) {
        }
        return 255;
    }

    private static int linearToPerceptualPercent(float linear) {
        double v = Math.max(0.0, Math.min(1.0, linear)) * 12.0;
        double g = v <= 1.0 ? HLG_R * Math.sqrt(v) : HLG_A * Math.log(v - HLG_B) + HLG_C;
        return Math.max(1, Math.min(100, (int) Math.round(g * 100.0)));
    }

    private static float perceptualPercentToLinear(int pct) {
        double g = Math.max(0.01, Math.min(1.0, pct / 100.0));
        double v = g <= HLG_R ? (g / HLG_R) * (g / HLG_R) : Math.exp((g - HLG_C) / HLG_A) + HLG_B;
        return (float) Math.max(0.004, Math.min(1.0, v / 12.0));
    }

    int brightnessPercent() {
        if (windowBrightness >= 0f && customBrightness >= 0) return customBrightness;
        try {
            int raw = Settings.System.getInt(app.getContentResolver(), Settings.System.SCREEN_BRIGHTNESS, 128);
            int max = maxSystemBrightness();
            if (raw > max) max = 4095;
            return linearToPerceptualPercent(raw / (float) max);
        } catch (RuntimeException e) {
            return 50;
        }
    }

    boolean hasCustomBrightness() {
        return customBrightness >= 0;
    }

    float windowBrightness() {
        return windowBrightness;
    }

    boolean needsWriteSettingsPermission() {
        if (askedWriteSettings) return false;
        try {
            if (Settings.System.canWrite(app)) return false;
        } catch (RuntimeException ignored) {
            return false;
        }
        askedWriteSettings = true;
        return true;
    }

    void setBrightnessPercent(int pct) {
        customBrightness = Math.max(1, Math.min(100, pct));
        float linear = perceptualPercentToLinear(customBrightness);
        boolean wroteSystem = false;
        try {
            if (Settings.System.canWrite(app)) {
                int max = maxSystemBrightness();
                int raw = Math.max(1, Math.min(max, Math.round(linear * max)));
                Settings.System.putInt(app.getContentResolver(),
                        Settings.System.SCREEN_BRIGHTNESS_MODE,
                        Settings.System.SCREEN_BRIGHTNESS_MODE_MANUAL);
                Settings.System.putInt(app.getContentResolver(), Settings.System.SCREEN_BRIGHTNESS, raw);
                wroteSystem = true;
            }
        } catch (RuntimeException ignored) {
        }
        windowBrightness = wroteSystem ? -1f : linear;
        push(true);
    }

    boolean isAutoBrightness() {
        try {
            return Settings.System.getInt(app.getContentResolver(), Settings.System.SCREEN_BRIGHTNESS_MODE,
                    Settings.System.SCREEN_BRIGHTNESS_MODE_MANUAL) == Settings.System.SCREEN_BRIGHTNESS_MODE_AUTOMATIC;
        } catch (RuntimeException e) {
            return false;
        }
    }

    /** Toggles Android system auto-brightness when WRITE_SETTINGS is granted; returns false if permission is needed. */
    boolean toggleAutoBrightness() {
        try {
            if (!Settings.System.canWrite(app)) return false;
            int next = isAutoBrightness()
                    ? Settings.System.SCREEN_BRIGHTNESS_MODE_MANUAL
                    : Settings.System.SCREEN_BRIGHTNESS_MODE_AUTOMATIC;
            Settings.System.putInt(app.getContentResolver(), Settings.System.SCREEN_BRIGHTNESS_MODE, next);
            windowBrightness = -1f;
            customBrightness = -1;
            push(true);
            return true;
        } catch (RuntimeException ignored) {
            return false;
        }
    }

    boolean isBatterySaver() {
        PowerManager pm = app.getSystemService(PowerManager.class);
        return pm != null && pm.isPowerSaveMode();
    }

    void push(boolean force) {
        Link link = session.link();
        if (link == null) return;

        int flags = FLAG_VALID;
        if (isBatterySaver()) flags |= FLAG_BATTERY_SAVER;
        if (ExternalOutput.externalDisplays(app).length > 0) flags |= FLAG_EXTERNAL_CONNECTED;
        if (session.external().isActive()) flags |= FLAG_EXTERNAL_ACTIVE;
        if (app.getSharedPreferences("app", Context.MODE_PRIVATE).getBoolean("mouse mode", false)) flags |= FLAG_MOUSE_MODE;
        if (session.awake()) flags |= FLAG_AWAKE;
        if (isAutoBrightness()) flags |= FLAG_AUTO_BRIGHTNESS;

        // NFC
        try {
            NfcAdapter nfc = NfcAdapter.getDefaultAdapter(app);
            if (nfc != null) {
                flags |= FLAG_NFC_PRESENT;
                if (nfc.isEnabled()) flags |= FLAG_NFC_ON;
            }
        } catch (RuntimeException ignored) {
        }

        // Bluetooth
        String btDetail = "";
        try {
            BluetoothManager bm = app.getSystemService(BluetoothManager.class);
            BluetoothAdapter bt = bm != null ? bm.getAdapter() : null;
            if (bt != null) {
                flags |= FLAG_BT_PRESENT;
                if (bt.isEnabled()) {
                    flags |= FLAG_BT_ON;
                    btDetail = connectedBtName(bm, bt);
                    if (!btDetail.isEmpty()) flags |= FLAG_BT_CONNECTED;
                }
            }
        } catch (RuntimeException ignored) {
        }

        // Network (LAN / Wi-Fi + SSID / 5G / 4G + SIM / VPN; supports multiple active networks)
        int netType = NET_OFFLINE;
        int netBars = 0;
        int wifiB = 0, cellB = 0;
        boolean hasEth = false, hasWifi = false, hasCell = false;
        String wifiName = "", cellName = "";
        try {
            ConnectivityManager cm = app.getSystemService(ConnectivityManager.class);
            if (cm != null) {
                Network active = cm.getActiveNetwork();
                NetworkCapabilities activeCaps = active != null ? cm.getNetworkCapabilities(active) : null;
                Network[] all = cm.getAllNetworks();
                if (all != null) {
                    for (Network n : all) {
                        NetworkCapabilities c = cm.getNetworkCapabilities(n);
                        if (c == null) continue;
                        if (c.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) flags |= FLAG_VPN;
                        if (!c.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)) continue;
                        if (c.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)) {
                            hasEth = true;
                        }
                        if (c.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) {
                            hasWifi = true;
                            wifiB = Math.max(wifiB, wifiBars(c));
                            if (wifiName.isEmpty()) wifiName = wifiSsid(c);
                        }
                        if (c.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR)) {
                            hasCell = true;
                            cellB = Math.max(cellB, cellularBars());
                            if (cellName.isEmpty()) cellName = cellularDetail();
                        }
                    }
                }
                if (activeCaps != null) {
                    if (activeCaps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) flags |= FLAG_VPN;
                    if (activeCaps.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)) {
                        hasEth = true;
                        netType = NET_ETHERNET;
                        netBars = 4;
                    } else if (activeCaps.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) {
                        hasWifi = true;
                        netType = NET_WIFI;
                        wifiB = Math.max(wifiB, wifiBars(activeCaps));
                        netBars = wifiB;
                        if (wifiName.isEmpty()) wifiName = wifiSsid(activeCaps);
                    } else if (activeCaps.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR)) {
                        hasCell = true;
                        netType = NET_CELLULAR;
                        cellB = Math.max(cellB, cellularBars());
                        netBars = cellB;
                        if (cellName.isEmpty()) cellName = cellularDetail();
                    } else if (activeCaps.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) {
                        netType = NET_VPN_ONLY;
                        netBars = 4;
                    }
                }
            }
        } catch (RuntimeException ignored) {
        }
        if (hasEth) flags |= FLAG_NET_ETH;
        if (hasWifi) {
            flags |= FLAG_NET_WIFI;
            if (wifiB == 0) wifiB = 4;
            flags |= (Math.min(4, wifiB) << WIFI_BARS_SHIFT);
        }
        if (hasCell) {
            flags |= FLAG_NET_CELL;
            flags |= (Math.min(4, cellB) << CELL_BARS_SHIFT);
        }
        if (netType == NET_OFFLINE) {
            if (hasEth) { netType = NET_ETHERNET; netBars = 4; }
            else if (hasWifi) { netType = NET_WIFI; netBars = wifiB; }
            else if (hasCell) { netType = NET_CELLULAR; netBars = cellB; }
        }

        StringBuilder netSb = new StringBuilder();
        int count = (hasEth ? 1 : 0) + (hasWifi ? 1 : 0) + (hasCell ? 1 : 0);
        if (count > 1) {
            if (hasEth) netSb.append("LAN");
            if (hasWifi) {
                if (netSb.length() > 0) netSb.append(" \u00B7 ");
                netSb.append(wifiName.isEmpty() ? "Wi-Fi" : wifiName);
            }
            if (hasCell) {
                if (netSb.length() > 0) netSb.append(" \u00B7 ");
                netSb.append(cellName.isEmpty() ? "4G/5G" : cellName);
            }
        } else if (hasWifi) {
            netSb.append(wifiName);
        } else if (hasCell) {
            netSb.append(cellName);
        }
        String netDetail = netSb.toString();

        int bright = brightnessPercent();
        netDetail = sanitize(netDetail);
        btDetail = sanitize(btDetail);
        String line = flags + " " + netType + " " + netBars + " " + bright + "\t" + netDetail + "\t" + btDetail;
        if (!force && line.equals(lastSent)) return;
        lastSent = line;
        link.phoneStatus(line);
    }

    private static String sanitize(String s) {
        if (s == null) return "";
        String clean = s.replace('\t', ' ').replace('\n', ' ').replace('\r', ' ').trim();
        return clean.length() > 60 ? clean.substring(0, 60) : clean;
    }

    @SuppressWarnings("deprecation")
    private int wifiBars(NetworkCapabilities caps) {
        int rssi = caps.getSignalStrength();
        if (rssi == NetworkCapabilities.SIGNAL_STRENGTH_UNSPECIFIED || rssi < -127) {
            WifiManager wm = app.getSystemService(WifiManager.class);
            WifiInfo info = wm != null ? wm.getConnectionInfo() : null;
            if (info != null) rssi = info.getRssi();
        }
        if (rssi <= -127 || rssi >= 0) return 4;
        return Math.max(1, Math.min(4, WifiManager.calculateSignalLevel(rssi, 5)));
    }

    private static String cleanSsid(String ssid) {
        if (ssid == null || ssid.isEmpty() || "<unknown ssid>".equalsIgnoreCase(ssid)) return "";
        if (ssid.length() >= 2 && ssid.startsWith("\"") && ssid.endsWith("\"")) {
            ssid = ssid.substring(1, ssid.length() - 1);
        }
        return "<unknown ssid>".equalsIgnoreCase(ssid) ? "" : ssid;
    }

    @SuppressWarnings("deprecation")
    private String wifiSsid(NetworkCapabilities caps) {
        if (Build.VERSION.SDK_INT >= 29 && caps != null && caps.getTransportInfo() instanceof WifiInfo) {
            String s = cleanSsid(((WifiInfo) caps.getTransportInfo()).getSSID());
            if (!s.isEmpty()) return s;
        }
        if (!cachedWifiSsid.isEmpty()) return cachedWifiSsid;
        WifiManager wm = app.getSystemService(WifiManager.class);
        WifiInfo info = wm != null ? wm.getConnectionInfo() : null;
        return info != null ? cleanSsid(info.getSSID()) : "";
    }

    private int cellularBars() {
        TelephonyManager tm = app.getSystemService(TelephonyManager.class);
        if (tm == null) return 3;
        try {
            SignalStrength ss = tm.getSignalStrength();
            if (ss != null) return Math.max(0, Math.min(4, ss.getLevel()));
        } catch (SecurityException ignored) {
        }
        return 3;
    }

    @SuppressLint("MissingPermission")
    private String cellularDetail() {
        TelephonyManager tm = app.getSystemService(TelephonyManager.class);
        if (tm == null) return "4G/5G";
        String gen = "";
        if (app.checkSelfPermission(Manifest.permission.READ_PHONE_STATE) == PackageManager.PERMISSION_GRANTED) {
            try {
                gen = generationName(tm.getDataNetworkType());
            } catch (SecurityException ignored) {
            }
        }
        String carrier = "";
        try {
            carrier = tm.getNetworkOperatorName();
            if (carrier == null || carrier.trim().isEmpty()) carrier = tm.getSimOperatorName();
            if (carrier != null) carrier = carrier.trim();
        } catch (SecurityException ignored) {
        }
        if (!gen.isEmpty() && carrier != null && !carrier.isEmpty()) return gen + " \u00B7 " + carrier;
        if (!gen.isEmpty()) return gen;
        return carrier != null ? carrier : "";
    }

    private static String generationName(int type) {
        switch (type) {
            case TelephonyManager.NETWORK_TYPE_NR: return "5G";
            case TelephonyManager.NETWORK_TYPE_LTE: return "4G LTE";
            case TelephonyManager.NETWORK_TYPE_HSPAP:
            case TelephonyManager.NETWORK_TYPE_HSPA:
            case TelephonyManager.NETWORK_TYPE_HSDPA:
            case TelephonyManager.NETWORK_TYPE_HSUPA:
            case TelephonyManager.NETWORK_TYPE_UMTS:
            case TelephonyManager.NETWORK_TYPE_EVDO_0:
            case TelephonyManager.NETWORK_TYPE_EVDO_A:
            case TelephonyManager.NETWORK_TYPE_EVDO_B:
            case TelephonyManager.NETWORK_TYPE_EHRPD: return "3G";
            case TelephonyManager.NETWORK_TYPE_EDGE:
            case TelephonyManager.NETWORK_TYPE_GPRS:
            case TelephonyManager.NETWORK_TYPE_CDMA:
            case TelephonyManager.NETWORK_TYPE_1xRTT: return "2G";
            default: return "";
        }
    }

    @SuppressLint("MissingPermission")
    private String connectedBtName(BluetoothManager bm, BluetoothAdapter bt) {
        // First check active Bluetooth audio output (works without BLUETOOTH_CONNECT).
        AudioManager am = app.getSystemService(AudioManager.class);
        if (am != null) {
            for (AudioDeviceInfo d : am.getDevices(AudioManager.GET_DEVICES_OUTPUTS)) {
                int t = d.getType();
                if (t == AudioDeviceInfo.TYPE_BLUETOOTH_A2DP || t == AudioDeviceInfo.TYPE_BLUETOOTH_SCO
                        || t == 26 || t == 27) {
                    CharSequence pn = d.getProductName();
                    if (pn != null && pn.length() > 0 && !pn.toString().equalsIgnoreCase(Build.MODEL)) {
                        return pn.toString().trim();
                    }
                    return "Audio";
                }
            }
        }
        boolean canConnect = Build.VERSION.SDK_INT < 31
                || app.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED;
        if (!canConnect) return "";
        try {
            int[] profiles = {BluetoothProfile.GATT, BluetoothProfile.GATT_SERVER};
            for (int prof : profiles) {
                List<BluetoothDevice> list = bm.getConnectedDevices(prof);
                if (list != null) {
                    for (BluetoothDevice dev : list) {
                        String n = dev.getName();
                        if (n != null && !n.trim().isEmpty()) return n.trim();
                    }
                }
            }
        } catch (RuntimeException ignored) {
        }
        return "";
    }
}
