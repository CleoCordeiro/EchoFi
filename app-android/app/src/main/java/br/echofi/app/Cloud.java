package br.echofi.app;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;

import com.google.firebase.FirebaseApp;
import com.google.firebase.FirebaseNetworkException;
import com.google.firebase.FirebaseOptions;
import com.google.firebase.FirebaseTooManyRequestsException;
import com.google.firebase.auth.FirebaseAuth;
import com.google.firebase.auth.FirebaseAuthException;
import com.google.firebase.auth.FirebaseUser;
import com.google.firebase.database.DataSnapshot;
import com.google.firebase.database.DatabaseError;
import com.google.firebase.database.DatabaseReference;
import com.google.firebase.database.FirebaseDatabase;
import com.google.firebase.database.ValueEventListener;

import org.json.JSONException;
import org.json.JSONObject;

import java.util.HashMap;
import java.util.Iterator;
import java.util.Map;
import java.util.function.BiConsumer;

/**
 * Conta e estado do sensor pela biblioteca oficial do Firebase. Tudo roda na thread principal.
 * Os valores abaixo são públicos (identificam o projeto Ecofy); quem protege os dados são o login
 * e as regras do banco (firebase/database.rules.json).
 */
final class Cloud {
    private final Handler main = new Handler(Looper.getMainLooper());
    private final FirebaseAuth auth;
    private final FirebaseDatabase db;
    private final BiConsumer<String, Object> events;
    private DatabaseReference watched;
    private ValueEventListener sensorListener;
    private ValueEventListener settingsListener;
    private ValueEventListener linkListener;

    Cloud(Context c, BiConsumer<String, Object> events) {
        this.events = events;
        FirebaseApp app = FirebaseApp.getApps(c).isEmpty()
                ? FirebaseApp.initializeApp(c.getApplicationContext(), new FirebaseOptions.Builder()
                        .setApiKey("AIzaSyCJbMLtzMpw_Pze5DpNT1JiW4LPmh7XfpE")
                        .setApplicationId("1:208968689141:web:c5cbbf4bb1be5f91912cbc")
                        .setProjectId("ecofy-479d7")
                        .setDatabaseUrl("https://ecofy-479d7-default-rtdb.firebaseio.com")
                        .build())
                : FirebaseApp.getInstance();
        auth = FirebaseAuth.getInstance(app);
        db = FirebaseDatabase.getInstance(app);
    }

    /** {email, uid} de quem está na conta, ou null. */
    JSONObject account() throws JSONException {
        FirebaseUser u = auth.getCurrentUser();
        return u == null ? null : new JSONObject().put("email", u.getEmail()).put("uid", u.getUid());
    }

    void enter(boolean create, String email, String password, Bridge.Reply r) {
        (create ? auth.createUserWithEmailAndPassword(email, password) : auth.signInWithEmailAndPassword(email, password))
                .addOnCompleteListener(t -> {
                    if (!t.isSuccessful()) {
                        r.fail(code(t.getException()));
                        return;
                    }
                    try {
                        r.ok(account());
                    } catch (JSONException e) {
                        r.fail("json");
                    }
                });
    }

    /** Manda o link para criar outra senha. Conta inexistente também responde "ok", para não revelar quem tem conta. */
    void reset(String email, Bridge.Reply r) {
        auth.setLanguageCode("pt-BR");
        auth.sendPasswordResetEmail(email).addOnCompleteListener(t -> {
            if (t.isSuccessful()) {
                r.ok(null);
                return;
            }
            String code = code(t.getException());
            if (code.equals("auth:ERROR_USER_NOT_FOUND")) r.ok(null);
            else r.fail(code);
        });
    }

    private static String code(Exception e) {
        if (e instanceof FirebaseNetworkException) return "offline";
        if (e instanceof FirebaseTooManyRequestsException) return "auth:TOO_MANY_ATTEMPTS_TRY_LATER";
        if (e instanceof FirebaseAuthException) return "auth:" + ((FirebaseAuthException) e).getErrorCode();
        return "cloud";
    }

    void signOut() {
        watch(null);
        auth.signOut();
    }

    /** Anota na conta qual é o sensor. Sem rede a biblioteca guarda e envia depois: não dá para esperar para sempre. */
    void register(String sensor, Bridge.Reply r) {
        FirebaseUser u = auth.getCurrentUser();
        if (u == null) {
            r.fail("signed_out");
            return;
        }
        db.goOnline();
        db.getReference("usuarios").child(u.getUid()).child("sensores").child(sensor).setValue(true, (e, ref) -> {
            if (e == null) r.ok(null);
            else r.fail("cloud");
        });
        main.postDelayed(() -> r.fail("offline"), 10000); // só vale se a resposta não veio antes
    }

    /** Grava ajustes/<id>, que o sensor lê quando a porta mudar. Sem rede a biblioteca guarda e envia depois. */
    void settings(String sensor, JSONObject values, Bridge.Reply r) throws JSONException {
        if (auth.getCurrentUser() == null) {
            r.fail("signed_out");
            return;
        }
        Map<String, Object> map = new HashMap<>();
        for (Iterator<String> i = values.keys(); i.hasNext(); ) {
            String k = i.next();
            map.put(k, values.get(k));
        }
        db.goOnline();
        db.getReference("ajustes").child(sensor).setValue(map, (e, ref) -> {
            if (e == null) r.ok(null);
            else r.fail(e.getCode() == DatabaseError.PERMISSION_DENIED ? "denied" : "cloud");
        });
        main.postDelayed(() -> r.fail("offline"), 10000); // só vale se a resposta não veio antes
    }

    /** Escuta o estado do sensor; null desconecta (app em segundo plano ou sem conta). Repetir não faz nada. */
    void watch(String sensor) {
        if (sensor != null && watched != null && sensor.equals(watched.getKey())) return;
        if (watched != null) {
            watched.removeEventListener(sensorListener);
            db.getReference("ajustes").child(watched.getKey()).removeEventListener(settingsListener);
            db.getReference(".info/connected").removeEventListener(linkListener);
            watched = null;
        }
        if (sensor == null || auth.getCurrentUser() == null) {
            db.goOffline();
            return;
        }
        db.goOnline();
        watched = db.getReference("sensores").child(sensor);
        linkListener = new ValueEventListener() {
            @Override
            public void onDataChange(DataSnapshot s) {
                events.accept("cloudLink", Boolean.TRUE.equals(s.getValue(Boolean.class)));
            }

            @Override
            public void onCancelled(DatabaseError e) {
                // .info não é barrado por regras
            }
        };
        sensorListener = new ValueEventListener() {
            @Override
            public void onDataChange(DataSnapshot s) {
                Object v = s.getValue();
                send(sensor, v instanceof Map ? new JSONObject((Map<?, ?>) v) : JSONObject.NULL, false);
            }

            @Override
            public void onCancelled(DatabaseError e) {
                // a escuta acabou; as telas pedem de novo depois de um tempo
                if (watched != null && sensor.equals(watched.getKey())) watched = null;
                db.getReference(".info/connected").removeEventListener(linkListener);
                db.getReference("ajustes").child(sensor).removeEventListener(settingsListener);
                send(sensor, JSONObject.NULL, e.getCode() == DatabaseError.PERMISSION_DENIED);
            }
        };
        settingsListener = new ValueEventListener() {
            @Override
            public void onDataChange(DataSnapshot s) {
                Object v = s.getValue();
                if (!(v instanceof Map)) return;
                try {
                    events.accept("cloudSettings", new JSONObject().put("id", sensor).put("data", new JSONObject((Map<?, ?>) v)));
                } catch (JSONException e) {
                    // não acontece: só texto e número
                }
            }

            @Override
            public void onCancelled(DatabaseError e) {
                // sem dono no banco ainda: a escuta do estado já cuida de tentar de novo
            }
        };
        db.getReference(".info/connected").addValueEventListener(linkListener);
        watched.addValueEventListener(sensorListener);
        db.getReference("ajustes").child(sensor).addValueEventListener(settingsListener);
    }

    private void send(String sensor, Object data, boolean denied) {
        try {
            events.accept("cloud", new JSONObject().put("id", sensor).put("data", data).put("denied", denied));
        } catch (JSONException e) {
            // não acontece: só texto, número e sim/não
        }
    }
}
