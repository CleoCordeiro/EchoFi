package br.echofi.app;

import android.Manifest;
import android.app.Activity;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.pm.PackageManager;
import android.database.Cursor;
import android.location.LocationManager;
import android.net.Uri;
import android.net.wifi.ScanResult;
import android.net.wifi.WifiInfo;
import android.net.wifi.WifiManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.provider.OpenableColumns;
import android.provider.Settings;
import android.view.View;
import android.view.Window;
import android.webkit.JavascriptInterface;
import android.webkit.WebView;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Pedidos das telas (assets/device.js) ao Android. Toda resposta volta por Native.reply. */
final class Bridge {
    /** Resposta de um pedido; só a primeira vale. */
    interface Reply {
        void ok(Object value);

        void fail(String code);
    }

    private static final int MAX_FIRMWARE = 2 * 1024 * 1024;
    private final Activity activity;
    private final WebView web;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final ExecutorService pool = Executors.newCachedThreadPool();
    private final Ble ble;
    private final Net net;
    private final Cloud cloud;
    private byte[] firmware;

    private int nextCode = 1;
    private int permissionCode;
    private String[] permissionNames;
    private Runnable permissionThen;
    private Reply permissionReply;
    private int pickCode;
    private boolean pickText;
    private int pickMax;
    private Reply pickReply;

    Bridge(Activity a, WebView w) {
        activity = a;
        web = w;
        ble = new Ble(a, main, this::event);
        net = new Net(a);
        cloud = new Cloud(a, this::event);
    }

    void close() {
        cloud.watch(null);
        ble.scanStop();
        ble.close();
        pool.shutdownNow();
    }

    void event(String name, Object value) {
        js("Native.event(" + JSONObject.quote(name) + "," + literal(value) + ")");
    }

    private void js(String code) {
        main.post(() -> {
            if (!activity.isDestroyed()) web.evaluateJavascript(code, null);
        });
    }

    private static String literal(Object v) {
        return v == null ? "null" : v instanceof String ? JSONObject.quote((String) v) : v.toString();
    }

    @JavascriptInterface
    public void call(int id, String method, String args) {
        Reply r = new Reply() {
            private boolean done;

            private synchronized void send(boolean ok, Object v) {
                if (done) return;
                done = true;
                js("Native.reply(" + id + "," + ok + "," + literal(v) + ")");
            }

            @Override
            public void ok(Object v) {
                send(true, v);
            }

            @Override
            public void fail(String code) {
                send(false, code);
            }
        };
        main.post(() -> {
            try {
                run(method, new JSONObject(args), r);
            } catch (JSONException | RuntimeException e) {
                r.fail(String.valueOf(e.getMessage()));
            }
        });
    }

    private void run(String method, JSONObject a, Reply r) throws JSONException {
        switch (method) {
            case "bleScan":
                withPermissions(blePermissions(), r, () -> {
                    if (Build.VERSION.SDK_INT < 31 && !locationOn()) r.fail("location_off");
                    else ble.scan(r);
                });
                break;
            case "bleScanStop":
                ble.scanStop();
                r.ok(null);
                break;
            case "bleConnect":
                ble.connect(a.getString("addr"), r);
                break;
            case "bleWrite":
                ble.write(a.getString("hex"), r);
                break;
            case "bleClose":
                ble.close();
                r.ok(null);
                break;
            case "wifiScan":
                withPermissions(new String[]{Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.ACCESS_FINE_LOCATION}, r, () -> {
                    if (locationOn()) wifiScan(r);
                    else r.fail("location_off");
                });
                break;
            case "openLocation":
                activity.startActivity(new Intent(Settings.ACTION_LOCATION_SOURCE_SETTINGS));
                r.ok(null);
                break;
            case "bars":
                bars(a.getBoolean("dark"));
                r.ok(null);
                break;
            case "http": {
                String ip = a.getString("ip"), verb = a.getString("method"), path = a.getString("path");
                byte[] body = a.isNull("body") ? null : a.getString("body").getBytes(StandardCharsets.UTF_8);
                int timeout = a.getInt("timeout");
                work(r, () -> net.http(ip, verb, path, body, timeout, null));
                break;
            }
            case "cloudAccount":
                r.ok(cloud.account());
                break;
            case "cloudEnter":
                cloud.enter(a.getBoolean("create"), a.getString("email"), a.getString("password"), r);
                break;
            case "cloudGoogle":
                cloud.google(activity, r);
                break;
            case "cloudReset":
                cloud.reset(a.getString("email"), r);
                break;
            case "cloudSignOut":
                cloud.signOut();
                r.ok(null);
                break;
            case "cloudRegister":
                cloud.register(a.getString("sensor"), r);
                break;
            case "firmwareLatest":
                work(r, net::latestFirmware);
                break;
            case "cloudSettings":
                cloud.settings(a.getString("sensor"), a.getJSONObject("values"), r);
                break;
            case "cloudHome":
                cloud.home(r);
                break;
            case "cloudSave":
                cloud.save(a.getJSONObject("values"), r);
                break;
            case "cloudWatch":
                cloud.watch(a.isNull("sensor") ? null : a.getString("sensor"));
                r.ok(null);
                break;
            case "find": {
                String last = a.getString("lastIp");
                work(r, () -> net.find(last));
                break;
            }
            case "kind": {
                String ip = a.getString("ip");
                work(r, () -> net.kind(ip));
                break;
            }
            case "airs":
                work(r, net::airs);
                break;
            case "myIp":
                work(r, net::myIp);
                break;
            case "pickText":
                pick(true, a.getInt("max"), r);
                break;
            case "pickFirmware":
                pick(false, MAX_FIRMWARE, r);
                break;
            case "sendFirmware": {
                byte[] f = firmware;
                String ip = a.getString("ip"), path = a.getString("path");
                if (f == null) r.fail("no_file");
                else work(r, () -> net.http(ip, "POST", path, f, 90000, p -> event("progress", p)));
                break;
            }
            default:
                r.fail("method");
        }
    }

    /** Cor das barras do Android acompanhando o tema escolhido no app. */
    @SuppressWarnings("deprecation")
    private void bars(boolean dark) {
        int color = dark ? 0xFF12241F : 0xFFF5F7F3;
        Window w = activity.getWindow();
        w.setStatusBarColor(color);
        w.setNavigationBarColor(color);
        View d = w.getDecorView();
        int light = View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
        d.setSystemUiVisibility(dark ? d.getSystemUiVisibility() & ~light : d.getSystemUiVisibility() | light);
        web.setBackgroundColor(color);
    }

    private interface Job {
        Object run() throws Exception;
    }

    private void work(Reply r, Job j) {
        pool.execute(() -> {
            try {
                r.ok(j.run());
            } catch (Net.Problem e) {
                r.fail(e.getMessage());
            } catch (IOException e) {
                r.fail("connect");
            } catch (Exception e) {
                r.fail(String.valueOf(e.getMessage()));
            }
        });
    }

    /* ---- permissões ---- */
    private static String[] blePermissions() {
        return Build.VERSION.SDK_INT >= 31
                ? new String[]{Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT}
                : new String[]{Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.ACCESS_FINE_LOCATION};
    }

    private boolean granted(String[] names) {
        for (String n : names) if (activity.checkSelfPermission(n) != PackageManager.PERMISSION_GRANTED) return false;
        return true;
    }

    private void withPermissions(String[] names, Reply r, Runnable then) {
        if (granted(names)) {
            then.run();
            return;
        }
        if (permissionReply != null) permissionReply.fail("permission");
        permissionNames = names;
        permissionThen = then;
        permissionReply = r;
        permissionCode = nextCode++;
        activity.requestPermissions(names, permissionCode);
    }

    void onPermissions(int code) {
        if (code != permissionCode || permissionReply == null) return;
        Reply r = permissionReply;
        permissionReply = null;
        if (granted(permissionNames)) permissionThen.run();
        else r.fail(granted(new String[]{Manifest.permission.ACCESS_COARSE_LOCATION})
                && Arrays.asList(permissionNames).contains(Manifest.permission.ACCESS_FINE_LOCATION) ? "location_exact" : "permission");
    }

    private boolean locationOn() {
        LocationManager m = (LocationManager) activity.getSystemService(Context.LOCATION_SERVICE);
        return Build.VERSION.SDK_INT < 28 || m.isLocationEnabled();
    }

    /* ---- redes Wi-Fi por perto ---- */
    @SuppressWarnings({"deprecation", "MissingPermission"})
    private void wifiScan(Reply r) {
        WifiManager wifi = (WifiManager) activity.getApplicationContext().getSystemService(Context.WIFI_SERVICE);
        BroadcastReceiver[] hold = new BroadcastReceiver[1];
        Runnable finish = () -> {
            if (hold[0] == null) return;
            activity.unregisterReceiver(hold[0]);
            hold[0] = null;
            try {
                JSONArray out = new JSONArray();
                // a rede em que o celular está vem marcada, para a pessoa só digitar a senha
                WifiInfo info = wifi.getConnectionInfo();
                String current = info == null || info.getSSID() == null ? "" : info.getSSID().replaceAll("^\"|\"$", "");
                for (ScanResult s : wifi.getScanResults()) {
                    String c = s.capabilities;
                    out.put(new JSONObject().put("ssid", s.SSID).put("rssi", s.level).put("freq", s.frequency)
                            .put("open", !(c.contains("WPA") || c.contains("RSN") || c.contains("SAE") || c.contains("WEP")))
                            .put("current", !current.isEmpty() && current.equals(s.SSID)));
                }
                r.ok(out);
            } catch (JSONException e) {
                r.fail("json");
            }
        };
        hold[0] = new BroadcastReceiver() {
            @Override
            public void onReceive(Context c, Intent i) {
                finish.run();
            }
        };
        activity.registerReceiver(hold[0], new IntentFilter(WifiManager.SCAN_RESULTS_AVAILABLE_ACTION));
        // o Android limita as buscas seguidas: sem busca nova, vale a última lista
        main.postDelayed(finish, wifi.startScan() ? 8000 : 0);
    }

    /* ---- arquivos ---- */
    private void pick(boolean text, int max, Reply r) {
        if (pickReply != null) pickReply.fail("replaced");
        pickText = text;
        pickMax = max;
        pickReply = r;
        pickCode = nextCode++;
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*");
        if (text) i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        activity.startActivityForResult(i, pickCode);
    }

    void onPicked(int code, Intent data) {
        if (code != pickCode || pickReply == null) return;
        Reply r = pickReply;
        pickReply = null;
        List<Uri> uris = new ArrayList<>();
        if (data != null && data.getClipData() != null) {
            for (int i = 0; i < data.getClipData().getItemCount(); i++) uris.add(data.getClipData().getItemAt(i).getUri());
        } else if (data != null && data.getData() != null) {
            uris.add(data.getData());
        }
        boolean text = pickText;
        int max = pickMax;
        work(r, () -> {
            if (text) {
                JSONArray out = new JSONArray();
                for (Uri u : uris) out.put(new JSONObject().put("name", name(u)).put("text", new String(read(u, max), StandardCharsets.UTF_8)));
                return out;
            }
            if (uris.isEmpty()) return null;
            byte[] b = read(uris.get(0), max);
            firmware = b;
            StringBuilder magic = new StringBuilder();
            for (int i = 0; i < 4 && i < b.length; i++) magic.append(String.format("%02x", b[i] & 0xFF));
            return new JSONObject().put("name", name(uris.get(0))).put("size", b.length).put("magic", magic.toString());
        });
    }

    private String name(Uri u) {
        try (Cursor c = activity.getContentResolver().query(u, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (c != null && c.moveToFirst() && c.getString(0) != null) return c.getString(0);
        }
        return "arquivo";
    }

    private byte[] read(Uri u, int max) throws IOException, Net.Problem {
        try (InputStream in = activity.getContentResolver().openInputStream(u)) {
            if (in == null) throw new IOException("open");
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            for (int n; (n = in.read(buf)) > 0; ) {
                out.write(buf, 0, n);
                if (out.size() > max) throw new Net.Problem("arquivo grande demais");
            }
            return out.toByteArray();
        }
    }
}
