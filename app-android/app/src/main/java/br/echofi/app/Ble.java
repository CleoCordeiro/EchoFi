package br.echofi.app;

import android.annotation.SuppressLint;
import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.bluetooth.le.BluetoothLeScanner;
import android.bluetooth.le.ScanCallback;
import android.bluetooth.le.ScanResult;
import android.bluetooth.le.ScanSettings;
import android.content.Context;
import android.os.Handler;
import android.os.ParcelUuid;

import org.json.JSONException;
import org.json.JSONObject;

import java.util.UUID;

/** Bluetooth LE com o sensor: acha, conecta, escreve pedaços e entrega as notificações.
 *  Os quadros e a senha ficam em assets/proto.js. Tudo aqui roda na thread principal. */
@SuppressLint("MissingPermission") // Bridge pede as permissões antes de scan(), e nada acontece sem ele
@SuppressWarnings("deprecation") // as chamadas novas só existem a partir do Android 13
final class Ble {
    interface Events {
        void event(String name, Object value);
    }

    private static final UUID SERVICE = UUID.fromString("e5c0f100-7b0e-4f6c-9a3d-0e6b3e8d1f00");
    private static final UUID RX = UUID.fromString("e5c0f101-7b0e-4f6c-9a3d-0e6b3e8d1f00");
    private static final UUID TX = UUID.fromString("e5c0f102-7b0e-4f6c-9a3d-0e6b3e8d1f00");
    private static final UUID CCCD = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");

    private final Context context;
    private final Handler main;
    private final Events events;
    private final BluetoothAdapter adapter;
    private ScanCallback scan;
    private BluetoothGatt gatt;
    private BluetoothGattCharacteristic rx;
    private Bridge.Reply connecting;
    private Bridge.Reply writing;

    Ble(Context c, Handler main, Events e) {
        context = c;
        this.main = main;
        events = e;
        adapter = ((BluetoothManager) c.getSystemService(Context.BLUETOOTH_SERVICE)).getAdapter();
    }

    void scan(Bridge.Reply r) {
        scanStop();
        BluetoothLeScanner s = adapter == null || !adapter.isEnabled() ? null : adapter.getBluetoothLeScanner();
        if (s == null) {
            r.fail("bt_off");
            return;
        }
        scan = new ScanCallback() {
            @Override
            public void onScanResult(int type, ScanResult d) {
                String name = d.getScanRecord() == null ? null : d.getScanRecord().getDeviceName();
                boolean ours = name != null && (name.startsWith("Ecofy-") || name.startsWith("EchoFi-"))
                        || d.getScanRecord() != null && d.getScanRecord().getServiceUuids() != null
                        && d.getScanRecord().getServiceUuids().contains(new ParcelUuid(SERVICE));
                if (!ours) return;
                try {
                    events.event("found", new JSONObject().put("addr", d.getDevice().getAddress())
                            .put("name", name == null ? "Ecofy" : name).put("rssi", d.getRssi()));
                } catch (JSONException ignored) {
                    // só textos e números: não acontece
                }
            }
        };
        s.startScan(null, new ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build(), scan);
        r.ok(null);
    }

    void scanStop() {
        if (scan == null) return;
        BluetoothLeScanner s = adapter.isEnabled() ? adapter.getBluetoothLeScanner() : null;
        if (s != null) s.stopScan(scan);
        scan = null;
    }

    void connect(String addr, Bridge.Reply r) {
        close();
        if (adapter == null || !adapter.isEnabled()) {
            r.fail("bt_off");
            return;
        }
        connecting = r;
        BluetoothGatt g = adapter.getRemoteDevice(addr).connectGatt(context, false, callback, BluetoothDevice.TRANSPORT_LE);
        gatt = g;
        main.postDelayed(() -> {
            if (gatt == g && connecting != null) drop("timeout");
        }, 20000);
    }

    void write(String hex, Bridge.Reply r) {
        if (gatt == null || rx == null) {
            r.fail("closed");
            return;
        }
        byte[] b = new byte[hex.length() / 2];
        for (int i = 0; i < b.length; i++) b[i] = (byte) Integer.parseInt(hex.substring(2 * i, 2 * i + 2), 16);
        rx.setWriteType(BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE);
        rx.setValue(b);
        writing = r;
        if (!gatt.writeCharacteristic(rx)) {
            writing = null;
            r.fail("write");
        }
    }

    /** Encerra sem avisar as telas (foram elas que pediram). */
    void close() {
        BluetoothGatt g = gatt;
        gatt = null;
        rx = null;
        if (connecting != null) connecting.fail("closed");
        if (writing != null) writing.fail("closed");
        connecting = null;
        writing = null;
        if (g != null) {
            g.disconnect();
            g.close();
        }
    }

    private void drop(String why) {
        boolean wasOpen = connecting == null;
        if (connecting != null) connecting.fail(why);
        connecting = null;
        close();
        if (wasOpen) events.event("closed", null);
    }

    private final BluetoothGattCallback callback = new BluetoothGattCallback() {
        private void on(BluetoothGatt g, Runnable r) { // ignora avisos de uma conexão que já foi trocada
            main.post(() -> {
                if (g == gatt) r.run();
            });
        }

        @Override
        public void onConnectionStateChange(BluetoothGatt g, int status, int state) {
            on(g, () -> {
                if (state == BluetoothProfile.STATE_CONNECTED && status == BluetoothGatt.GATT_SUCCESS) g.discoverServices();
                else if (state == BluetoothProfile.STATE_DISCONNECTED) drop("closed");
            });
        }

        @Override
        public void onServicesDiscovered(BluetoothGatt g, int status) {
            on(g, () -> {
                BluetoothGattService s = g.getService(SERVICE);
                BluetoothGattCharacteristic tx = s == null ? null : s.getCharacteristic(TX);
                BluetoothGattDescriptor d = tx == null ? null : tx.getDescriptor(CCCD);
                rx = s == null ? null : s.getCharacteristic(RX);
                if (rx == null || d == null || !g.setCharacteristicNotification(tx, true)) {
                    drop("bluetooth do sensor incompleto");
                    return;
                }
                d.setValue(BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE);
                if (!g.writeDescriptor(d)) drop("write");
            });
        }

        @Override
        public void onDescriptorWrite(BluetoothGatt g, BluetoothGattDescriptor d, int status) {
            on(g, () -> {
                if (connecting == null) return;
                if (status != BluetoothGatt.GATT_SUCCESS) {
                    drop("write");
                    return;
                }
                Bridge.Reply r = connecting;
                connecting = null;
                r.ok(null);
            });
        }

        @Override
        public void onCharacteristicWrite(BluetoothGatt g, BluetoothGattCharacteristic c, int status) {
            on(g, () -> {
                Bridge.Reply r = writing;
                writing = null;
                if (r == null) return;
                if (status == BluetoothGatt.GATT_SUCCESS) r.ok(null);
                else r.fail("write");
            });
        }

        @Override
        public void onCharacteristicChanged(BluetoothGatt g, BluetoothGattCharacteristic c) {
            StringBuilder s = new StringBuilder(); // copia já: o valor é reaproveitado na próxima notificação
            for (byte b : c.getValue()) s.append(String.format("%02x", b & 0xFF));
            String hex = s.toString();
            on(g, () -> events.event("data", hex));
        }
    };
}
