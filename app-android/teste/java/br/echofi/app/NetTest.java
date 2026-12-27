package br.echofi.app;

import java.io.InputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.util.Arrays;
import org.json.JSONObject;

/** O pedido HTTP do app contra um servidor que, como o do sensor, lê no máximo 1022 bytes na primeira vez. */
public final class NetTest {
    private static String first;
    private static int total;
    private static byte[] got;

    private static JSONObject talk(String verb, String path, byte[] body, String reply, boolean close, Net.Progress p) throws Exception {
        try (ServerSocket srv = new ServerSocket(0, 1, InetAddress.getByName("127.0.0.1")); Socket s = new Socket()) {
            Thread t = new Thread(() -> {
                try (Socket c = srv.accept()) {
                    InputStream in = c.getInputStream();
                    byte[] buf = new byte[1022];
                    int n = in.read(buf);
                    first = new String(buf, 0, n, "UTF-8");
                    String raw = new String(buf, 0, n, "ISO-8859-1");
                    int at = raw.indexOf("\r\n\r\n") + 4, have = n - at, want = body == null ? 0 : body.length;
                    got = new byte[want];
                    System.arraycopy(buf, at, got, 0, have);
                    while (have < want && (n = in.read(got, have, want - have)) > 0) have += n;
                    total = have;
                    c.getOutputStream().write(reply.getBytes("UTF-8"));
                    c.getOutputStream().flush();
                    if (!close) Thread.sleep(3000); // com Content-Length o app não pode esperar fechar
                } catch (Exception e) {
                    // o app fechou antes
                }
            });
            t.setDaemon(true);
            t.start();
            return Net.exchange(s, "127.0.0.1", srv.getLocalPort(), verb, path, body, 1000, 2000, p);
        }
    }

    /** Aparelho de mentira que responde de outra porta, como os da Samsung. */
    private static String kind(String cbor) throws Exception {
        InetAddress me = InetAddress.getByName("127.0.0.1");
        try (DatagramSocket dev = new DatagramSocket(0, me); DatagramSocket out = new DatagramSocket(0, me); DatagramSocket app = new DatagramSocket(0, me)) {
            Thread t = new Thread(() -> {
                try {
                    DatagramPacket p = new DatagramPacket(new byte[64], 64);
                    dev.receive(p);
                    byte[] q = p.getData();
                    if (cbor == null || p.getLength() != 12 || q[1] != 1) return;
                    byte[] r = new byte[9 + cbor.length() / 2];
                    r[0] = 0x52; r[1] = 0x45; r[2] = 9; r[3] = 9; r[4] = q[4]; r[5] = q[5]; r[6] = (byte) 0xc1; r[7] = 0x3c; r[8] = (byte) 0xff;
                    for (int i = 9; i < r.length; i++) r[i] = (byte) Integer.parseInt(cbor.substring(2 * i - 18, 2 * i - 16), 16);
                    out.send(new DatagramPacket(r, r.length, p.getSocketAddress()));
                } catch (Exception e) {
                    // fechou
                }
            });
            t.setDaemon(true);
            t.start();
            return Net.askKind(app, new InetSocketAddress(me, dev.getLocalPort()), 300);
        }
    }

    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
        System.out.println("ok " + what);
    }

    /** A busca pelos ar-condicionados contra um aparelho falso que só responde à segunda pergunta. */
    private static void search() throws Exception {
        String di = "e296de9c-34bf-e69a-6e16-e728c87fef44";
        try (DatagramSocket air = new DatagramSocket(0, InetAddress.getByName("127.0.0.1")); DatagramSocket app = new DatagramSocket()) {
            Thread t = new Thread(() -> {
                try {
                    DatagramPacket p = new DatagramPacket(new byte[100], 100);
                    air.receive(p);
                    air.receive(p);
                    String reply = new String(p.getData(), 0, 12, "ISO-8859-1") + "\u00ff\u00bfbdix$" + di + "ap\u00bfcsec\u00f5dport\u0019\u00c0\u0002\u00ff\u00ff";
                    byte[] b = reply.getBytes("ISO-8859-1");
                    b[0] = 0x58;
                    b[1] = 0x45;
                    air.send(new DatagramPacket(b, b.length, p.getSocketAddress()));
                } catch (Exception e) {
                    // o teste acabou antes
                }
            });
            t.setDaemon(true);
            t.start();
            org.json.JSONArray found = Net.discover(app, java.util.Collections.singletonList((InetSocketAddress) air.getLocalSocketAddress()), 300);
            JSONObject f = found.length() == 1 ? found.getJSONObject(0) : new JSONObject();
            check(di.equals(f.optString("di")) && f.optInt("port") == 49154 && "127.0.0.1".equals(f.optString("ip")), "busca acha o ar-condicionado, com di e porta");
        }
    }

    public static void main(String[] a) throws Exception {
        String json = "{\"a\":\"São\"}";
        JSONObject r = talk("GET", "/echofi/api/state", null, "HTTP/1.1 200 OK\r\nContent-type: application/json\r\n\r\n" + json, true, null);
        check(r.getInt("status") == 200 && r.getString("body").equals(json), "resposta sem Content-Length, até fechar");

        byte[] cfg = "{\"wait_s\":240}".getBytes("UTF-8");
        long t0 = System.currentTimeMillis();
        r = talk("POST", "/echofi/api/config", cfg, "HTTP/1.1 400 Bad\r\ncontent-length: 2\r\n\r\n{}", false, null);
        check(first.endsWith("\r\n\r\n{\"wait_s\":240}"), "cabeçalho e corpo chegam juntos");
        check(r.getInt("status") == 400 && System.currentTimeMillis() - t0 < 1500, "com Content-Length não espera a conexão fechar");

        byte[] fw = new byte[600000];
        for (int i = 0; i < fw.length; i++) fw[i] = (byte) (i * 31 + (i >> 8));
        int[] last = {0};
        talk("POST", "/api/ota", fw, "HTTP/1.1 200 OK\r\n\r\n{}", true, p -> {
            if (p < last[0]) throw new AssertionError("progresso voltou");
            last[0] = p;
        });
        check(total == fw.length && Arrays.equals(got, fw) && last[0] == 100, "arquivo de 600 KB chega inteiro");

        // respostas reais ao /oic/d, com o identificador trocado
        check(kind("bf62727482686f69632e776b2e64746f69632e642e616972636f6e646974696f6e6572626966826f").equals("oic.d.airconditioner"), "reconhece ar-condicionado");
        check(kind("bf62727482686f69632e776b2e646c6f69632e642e776173686572626966826f").equals("oic.d.washer"), "reconhece lavadora");
        check(kind(null).isEmpty(), "aparelho calado não vira ar-condicionado");

        search();

        try {
            talk("GET", "/", null, "", true, null);
            throw new AssertionError("resposta vazia aceita");
        } catch (java.io.IOException e) {
            check(true, "resposta vazia vira erro");
        }
    }
}
