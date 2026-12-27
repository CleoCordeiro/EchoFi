package br.echofi.app;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.URL;
import java.nio.charset.StandardCharsets;

import javax.net.ssl.HttpsURLConnection;

/** HTTPS com o Firebase, por qualquer rede (Wi-Fi ou dados). Só para os três endereços do projeto. */
final class Cloud {
    private static final String[] ALLOWED = {
            "https://identitytoolkit.googleapis.com/",
            "https://securetoken.googleapis.com/",
            "https://ecofy-479d7-default-rtdb.firebaseio.com/"};
    private static final int MAX_REPLY = 64 * 1024;

    static JSONObject request(String verb, String url, String type, byte[] body) throws IOException, JSONException, Net.Problem {
        boolean ok = false;
        for (String a : ALLOWED) ok |= url.startsWith(a);
        if (!ok) throw new Net.Problem("url");
        HttpsURLConnection c = (HttpsURLConnection) new URL(url).openConnection();
        try {
            c.setRequestMethod(verb);
            c.setConnectTimeout(8000);
            c.setReadTimeout(10000);
            c.setUseCaches(false);
            c.setInstanceFollowRedirects(false);
            if (body != null) {
                c.setDoOutput(true);
                c.setRequestProperty("Content-Type", type);
                try (OutputStream out = c.getOutputStream()) {
                    out.write(body);
                }
            }
            int status = c.getResponseCode();
            ByteArrayOutputStream all = new ByteArrayOutputStream();
            try (InputStream in = status < 400 ? c.getInputStream() : c.getErrorStream()) {
                byte[] buf = new byte[4096];
                for (int n; in != null && (n = in.read(buf)) > 0; ) {
                    all.write(buf, 0, n);
                    if (all.size() > MAX_REPLY) throw new IOException("resposta grande demais");
                }
            }
            return new JSONObject().put("status", status).put("body", new String(all.toByteArray(), StandardCharsets.UTF_8));
        } catch (IOException e) {
            c.disconnect(); // com resposta lida, a conexão fica aberta para a próxima busca
            throw new Net.Problem("offline");
        }
    }
}
