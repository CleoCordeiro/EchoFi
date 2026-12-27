package br.echofi.app;

import android.content.Context;
import android.net.ConnectivityManager;
import android.net.LinkAddress;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.util.concurrent.CompletionService;
import java.util.concurrent.ExecutionException;
import java.util.concurrent.ExecutorCompletionService;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** HTTP com o sensor e busca dele na rede de casa. Sempre pelo Wi-Fi, mesmo com dados móveis ligados. */
final class Net {
    /** Erro com código que as telas sabem explicar. */
    static final class Problem extends Exception {
        Problem(String code) {
            super(code);
        }
    }

    interface Progress {
        void at(int percent);
    }

    private static final int MAX_REPLY = 64 * 1024;
    private final ConnectivityManager cm;

    Net(Context c) {
        cm = (ConnectivityManager) c.getSystemService(Context.CONNECTIVITY_SERVICE);
    }

    @SuppressWarnings("deprecation")
    private Network wifi() throws Problem {
        for (Network n : cm.getAllNetworks()) {
            NetworkCapabilities k = cm.getNetworkCapabilities(n);
            if (k != null && k.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) return n;
        }
        throw new Problem("no_wifi");
    }

    JSONObject http(String ip, String verb, String path, byte[] body, int timeout, Progress progress)
            throws IOException, JSONException, Problem {
        try (Socket s = wifi().getSocketFactory().createSocket()) {
            return exchange(s, ip, 80, verb, path, body, Math.min(timeout, 5000), timeout, progress);
        }
    }

    /**
     * Um pedido HTTP por conexão. O servidor do sensor lê cabeçalho e corpo de uma vez só, então
     * os dois saem juntos no mesmo envio (HttpURLConnection manda separado e o corpo se perde).
     */
    static JSONObject exchange(Socket s, String ip, int port, String verb, String path, byte[] body, int connectMs, int readMs,
                               Progress progress) throws IOException, JSONException {
        s.connect(new InetSocketAddress(ip, port), connectMs);
        s.setSoTimeout(readMs);
        s.setTcpNoDelay(true);
        int size = body == null ? 0 : body.length;
        byte[] head = (verb + " " + path + " HTTP/1.1\r\nHost: " + ip + "\r\nConnection: close\r\nContent-Length: " + size + "\r\n\r\n")
                .getBytes("UTF-8");
        int first = Math.min(size, Math.max(0, 1000 - head.length)); // o sensor recebe até 1022 bytes de cada vez
        byte[] start = new byte[head.length + first];
        System.arraycopy(head, 0, start, 0, head.length);
        if (first > 0) System.arraycopy(body, 0, start, head.length, first);
        OutputStream out = s.getOutputStream();
        out.write(start);
        for (int off = first, last = -1; off < size; ) {
            int n = Math.min(1024, size - off);
            out.write(body, off, n);
            off += n;
            int p = (int) (100L * off / size);
            if (progress != null && p != last) progress.at(last = p);
        }
        out.flush();

        InputStream in = s.getInputStream();
        ByteArrayOutputStream all = new ByteArrayOutputStream();
        byte[] buf = new byte[4096];
        int bodyAt = -1, length = -1;
        for (int n; (length < 0 || all.size() < bodyAt + length) && (n = in.read(buf)) > 0; ) {
            all.write(buf, 0, n);
            if (all.size() > MAX_REPLY) throw new IOException("resposta grande demais");
            if (bodyAt < 0) {
                String t = all.toString("ISO-8859-1");
                int e = t.indexOf("\r\n\r\n");
                if (e < 0) continue;
                bodyAt = e + 4;
                for (String h : t.substring(0, e).split("\r\n"))
                    if (h.toLowerCase(java.util.Locale.ROOT).startsWith("content-length:")) length = Integer.parseInt(h.substring(15).trim());
            }
        }
        if (bodyAt < 0) throw new IOException("sem resposta");
        String[] line = all.toString("ISO-8859-1").split("\r\n", 2)[0].split(" ");
        byte[] b = all.toByteArray();
        return new JSONObject().put("status", Integer.parseInt(line[1])).put("body", new String(b, bodyAt, b.length - bodyAt, "UTF-8"));
    }

    private LinkAddress address(Network net) {
        LinkProperties lp = cm.getLinkProperties(net);
        if (lp != null) for (LinkAddress a : lp.getLinkAddresses()) if (a.getAddress() instanceof Inet4Address) return a;
        return null;
    }

    /** Endereço deste celular no Wi-Fi. */
    String myIp() throws Problem {
        LinkAddress a = address(wifi());
        if (a == null) throw new Problem("no_wifi");
        return a.getAddress().getHostAddress();
    }

    /** Tipo que o aparelho declara na rede, como "oic.d.airconditioner" ou "oic.d.washer"; "" se não respondeu. Só lê. */
    String kind(String ip) throws IOException, Problem {
        try (DatagramSocket s = new DatagramSocket()) {
            wifi().bindSocket(s);
            return askKind(s, new InetSocketAddress(InetAddress.getByName(ip), 5683), 1500);
        }
    }

    /** CoAP GET /oic/d sem segurança. A resposta pode sair de outra porta do mesmo aparelho. */
    static String askKind(DatagramSocket s, InetSocketAddress to, int waitMs) throws IOException {
        byte[] buf = new byte[1500];
        for (int k = 1; k <= 3; k++) {
            byte[] ask = {0x52, 0x01, 0x45, (byte) k, 0x45, 0x46, (byte) 0xb3, 'o', 'i', 'c', 0x01, 'd'};
            s.send(new DatagramPacket(ask, ask.length, to));
            long end = System.nanoTime() + waitMs * 1000000L;
            for (long left; (left = (end - System.nanoTime()) / 1000000L) > 0; ) {
                DatagramPacket p = new DatagramPacket(buf, buf.length);
                s.setSoTimeout((int) left);
                try {
                    s.receive(p);
                } catch (java.net.SocketTimeoutException e) {
                    break;
                }
                if (!p.getAddress().equals(to.getAddress()) || p.getLength() < 6 || (buf[0] & 0xCF) != 0x42
                        || buf[1] != 0x45 || buf[4] != 0x45 || buf[5] != 0x46) continue;
                String kind = deviceType(new String(buf, 0, p.getLength(), "ISO-8859-1"));
                if (!kind.isEmpty()) return kind;
            }
        }
        return "";
    }

    /** Acha "oic.d.xxx" no CBOR: o byte anterior a um texto curto diz o tamanho dele (0x60 + n, ou 0x78 e n). */
    private static String deviceType(String t) {
        int i = t.indexOf("oic.d.");
        if (i < 1) return "";
        int n = t.charAt(i - 1);
        if (n > 0x60 && n < 0x78) n -= 0x60;
        else if (i < 2 || t.charAt(i - 2) != 0x78) return "";
        return i + n <= t.length() ? t.substring(i, i + n) : "";
    }

    /** O sensor não se anuncia na rede: tenta o último endereço e depois todos os da rede do Wi-Fi. */
    JSONObject find(String last) throws Problem, InterruptedException {
        Network net = wifi();
        if (!last.isEmpty()) {
            JSONObject r = probe(net, last, 1500);
            if (r != null) return r;
        }
        int me = 0, prefix = 24;
        LinkAddress own = address(net);
        if (own != null) {
            for (byte b : own.getAddress().getAddress()) me = me << 8 | (b & 0xFF);
            prefix = Math.min(30, Math.max(22, own.getPrefixLength())); // no máximo 1022 endereços
        }
        if (me == 0) throw new Problem("no_wifi");
        int hosts = (1 << (32 - prefix)) - 1, base = me & ~hosts, asked = 0;
        ExecutorService pool = Executors.newFixedThreadPool(48);
        try {
            CompletionService<JSONObject> jobs = new ExecutorCompletionService<>(pool);
            for (int i = 1; i < hosts; i++) {
                int ip = base + i;
                if (ip == me) continue;
                String text = (ip >>> 24) + "." + (ip >> 16 & 255) + "." + (ip >> 8 & 255) + "." + (ip & 255);
                jobs.submit(() -> probe(net, text, 900));
                asked++;
            }
            while (asked-- > 0) {
                try {
                    JSONObject r = jobs.take().get();
                    if (r != null) return r;
                } catch (ExecutionException ignored) {
                    // um endereço com problema não para a busca
                }
            }
        } finally {
            pool.shutdownNow();
        }
        throw new Problem("not_found");
    }

    private static JSONObject probe(Network net, String ip, int connectMs) {
        try (Socket s = net.getSocketFactory().createSocket()) {
            JSONObject r = exchange(s, ip, 80, "GET", "/echofi/api/state", null, connectMs, 3000, null);
            if (r.getInt("status") != 200) return null;
            JSONObject state = new JSONObject(r.getString("body"));
            if (!state.has("door") || !state.getJSONObject("cfg").has("wait_s")) return null; // outro aparelho
            return new JSONObject().put("ip", ip).put("state", state);
        } catch (IOException | JSONException | RuntimeException e) {
            return null;
        }
    }
}
