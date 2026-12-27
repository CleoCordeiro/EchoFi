package br.echofi.app;

import android.app.Activity;
import android.content.Context;
import android.os.CancellationSignal;
import android.os.Handler;
import android.os.Looper;

import androidx.credentials.ClearCredentialStateRequest;
import androidx.credentials.Credential;
import androidx.credentials.CredentialManager;
import androidx.credentials.CredentialManagerCallback;
import androidx.credentials.CustomCredential;
import androidx.credentials.GetCredentialRequest;
import androidx.credentials.GetCredentialResponse;
import androidx.credentials.exceptions.ClearCredentialException;
import androidx.credentials.exceptions.GetCredentialCancellationException;
import androidx.credentials.exceptions.GetCredentialException;
import androidx.credentials.exceptions.NoCredentialException;

import com.google.android.libraries.identity.googleid.GetSignInWithGoogleOption;
import com.google.android.libraries.identity.googleid.GoogleIdTokenCredential;

import com.google.firebase.FirebaseApp;
import com.google.firebase.FirebaseNetworkException;
import com.google.firebase.FirebaseOptions;
import com.google.firebase.FirebaseTooManyRequestsException;
import com.google.firebase.auth.FirebaseAuth;
import com.google.firebase.auth.AuthCredential;
import com.google.firebase.auth.FirebaseAuthException;
import com.google.firebase.auth.FirebaseAuthUserCollisionException;
import com.google.firebase.auth.FirebaseUser;
import com.google.firebase.auth.GoogleAuthProvider;
import com.google.firebase.database.DataSnapshot;
import com.google.firebase.database.DatabaseError;
import com.google.firebase.database.DatabaseReference;
import com.google.firebase.database.FirebaseDatabase;
import com.google.firebase.database.ValueEventListener;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.Iterator;
import java.util.List;
import java.util.Map;
import java.util.function.BiConsumer;

/**
 * Conta e estado do sensor pela biblioteca oficial do Firebase. Tudo roda na thread principal.
 * Os valores abaixo são públicos (identificam o projeto Ecofy); quem protege os dados são o login
 * e as regras do banco (firebase/database.rules.json).
 */
final class Cloud {
    /** ID do cliente OAuth do tipo "Web" do projeto (é público), criado pelo console ao ligar o método Google. */
    private static final String WEB_CLIENT_ID = "208968689141-i2h20aas9lfquecrkjg5nnsetc64np3a.apps.googleusercontent.com";
    private AuthCredential pendingGoogle; // Google esperando a senha da conta que já existia com o mesmo e-mail
    private String pendingEmail;
    private final Context context;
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
        context = c.getApplicationContext();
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
                    FirebaseUser u = auth.getCurrentUser();
                    if (!create && pendingGoogle != null && u != null && email.equalsIgnoreCase(pendingEmail)) {
                        // mesma conta (mesmo uid), agora também com Google; se não juntar, a entrada vale do mesmo jeito
                        u.linkWithCredential(pendingGoogle).addOnCompleteListener(l -> done(r));
                        pendingGoogle = null;
                        return;
                    }
                    pendingGoogle = null;
                    done(r);
                });
    }

    private void done(Bridge.Reply r) {
        try {
            r.ok(account());
        } catch (JSONException e) {
            r.fail("json");
        }
    }

    /**
     * Abre a escolha de conta do Google e entra no Firebase com ela. Responde a conta, ou {link: e-mail} quando já
     * existe uma conta com senha que o Google não pode assumir: aí o app pede a senha uma vez e junta as duas.
     */
    void google(Activity activity, Bridge.Reply r) {
        pendingGoogle = null;
        GetCredentialRequest request = new GetCredentialRequest.Builder()
                .addCredentialOption(new GetSignInWithGoogleOption.Builder(WEB_CLIENT_ID).build())
                .build();
        CredentialManager.create(activity).getCredentialAsync(activity, request, new CancellationSignal(), main::post,
                new CredentialManagerCallback<GetCredentialResponse, GetCredentialException>() {
                    @Override
                    public void onResult(GetCredentialResponse result) {
                        Credential c = result.getCredential();
                        if (!(c instanceof CustomCredential)
                                || !GoogleIdTokenCredential.TYPE_GOOGLE_ID_TOKEN_CREDENTIAL.equals(c.getType())) {
                            r.fail("google");
                            return;
                        }
                        try {
                            String token = GoogleIdTokenCredential.createFrom(((CustomCredential) c).getData()).getIdToken();
                            googleToken(GoogleAuthProvider.getCredential(token, null), r);
                        } catch (RuntimeException e) {
                            r.fail("google");
                        }
                    }

                    @Override
                    public void onError(GetCredentialException e) {
                        String why = String.valueOf(e.getMessage());
                        // "[16]" vem como cancelamento, mas é o Google recusando o app (assinatura não cadastrada)
                        if (e instanceof GetCredentialCancellationException && !why.contains("[16]")) r.fail("cancelled");
                        else if (e instanceof NoCredentialException) r.fail("google_none");
                        else r.fail("google");
                    }
                });
    }

    private void googleToken(AuthCredential credential, Bridge.Reply r) {
        auth.signInWithCredential(credential).addOnCompleteListener(t -> {
            if (t.isSuccessful()) {
                done(r);
                return;
            }
            Exception e = t.getException();
            String email = e instanceof FirebaseAuthUserCollisionException
                    ? ((FirebaseAuthUserCollisionException) e).getEmail() : null;
            if (email == null) {
                r.fail(code(e));
                return;
            }
            pendingGoogle = credential;
            pendingEmail = email;
            try {
                r.ok(new JSONObject().put("link", email));
            } catch (JSONException x) {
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
        pendingGoogle = null;
        // para a próxima entrada perguntar de novo qual conta do Google
        CredentialManager.create(context).clearCredentialStateAsync(new ClearCredentialStateRequest(), null, main::post,
                new CredentialManagerCallback<Void, ClearCredentialException>() {
                    @Override
                    public void onResult(Void v) {
                    }

                    @Override
                    public void onError(ClearCredentialException e) {
                        // a saída do Firebase já valeu
                    }
                });
    }

    /** Anota na conta qual é o sensor. Sem rede a biblioteca guarda e envia depois: não dá para esperar para sempre. */
    void register(String sensor, Bridge.Reply r) {
        FirebaseUser u = auth.getCurrentUser();
        if (u == null) {
            r.fail("signed_out");
            return;
        }
        db.goOnline();
        db.getReference("users").child(u.getUid()).child("sensors").child(sensor).setValue(true, (e, ref) -> {
            if (e == null) r.ok(null);
            else r.fail("cloud");
        });
        main.postDelayed(() -> r.fail("offline"), 10000); // só vale se a resposta não veio antes
    }

    /** Grava settings/<id>, que o sensor lê quando a porta mudar. Sem rede a biblioteca guarda e envia depois. */
    void settings(String sensor, JSONObject values, Bridge.Reply r) throws JSONException {
        if (auth.getCurrentUser() == null) {
            r.fail("signed_out");
            return;
        }
        Map<String, Object> map = new HashMap<>();
        for (Iterator<String> i = values.keys(); i.hasNext(); ) {
            String k = i.next();
            map.put(k, values.isNull(k) ? null : values.get(k)); // null apaga o campo
        }
        db.goOnline();
        // só os campos mandados: salvar um ajuste não pode apagar um pedido de atualização, e vice-versa
        db.getReference("settings").child(sensor).updateChildren(map, (e, ref) -> {
            if (e == null) r.ok(null);
            else r.fail(e.getCode() == DatabaseError.PERMISSION_DENIED ? "denied" : "cloud");
        });
        main.postDelayed(() -> r.fail("offline"), 10000); // só vale se a resposta não veio antes
    }

    private int pending; // leituras e gravações da conta em curso: não desconectar no meio

    private Runnable online() {
        pending++;
        db.goOnline();
        boolean[] done = {false};
        return () -> {
            if (done[0]) return;
            done[0] = true;
            if (--pending == 0 && watched == null) db.goOffline();
        };
    }

    /** {home, sensors: {id: estado, ou null se esta conta já não pode ler}} de quem está na conta. */
    void home(Bridge.Reply r) {
        FirebaseUser u = auth.getCurrentUser();
        if (u == null) {
            r.fail("signed_out");
            return;
        }
        Runnable done = online();
        Runnable offline = () -> {
            done.run();
            r.fail("offline");
        };
        main.postDelayed(offline, 10000);
        Runnable stop = () -> main.removeCallbacks(offline);
        JSONObject out = new JSONObject(), sensors = new JSONObject();
        int[] left = {1};
        Runnable next = () -> {
            if (--left[0] > 0) return;
            stop.run();
            done.run();
            r.ok(out);
        };
        Runnable failed = () -> {
            stop.run();
            done.run();
            r.fail("cloud");
        };
        read(db.getReference("users").child(u.getUid()), (user, error) -> {
            if (error != null) {
                failed.run();
                return;
            }
            try {
                Object casa = user.child("home").getValue();
                out.put("home", casa == null ? JSONObject.NULL : JSONObject.wrap(casa)).put("sensors", sensors);
            } catch (JSONException e) {
                // não acontece: só texto, número e sim/não
            }
            for (DataSnapshot child : user.child("sensors").getChildren()) {
                String id = child.getKey();
                left[0]++;
                read(db.getReference("sensors").child(id), (state, refused) -> {
                    // só a recusa das regras diz que o sensor já não é desta conta; outra falha não diz nada
                    if (refused != null && refused.getCode() != DatabaseError.PERMISSION_DENIED) {
                        failed.run();
                        return;
                    }
                    Object v = state == null ? null : state.getValue();
                    try {
                        sensors.put(id, v == null ? JSONObject.NULL : JSONObject.wrap(v));
                    } catch (JSONException e) {
                        // não acontece
                    }
                    next.run();
                });
            }
            next.run();
        });
    }

    private static void read(DatabaseReference at, BiConsumer<DataSnapshot, DatabaseError> then) {
        at.addListenerForSingleValueEvent(new ValueEventListener() {
            @Override
            public void onDataChange(DataSnapshot s) {
                then.accept(s, null);
            }

            @Override
            public void onCancelled(DatabaseError e) {
                then.accept(null, e);
            }
        });
    }

    /** Grava campos dentro de users/<uid>; a chave é o caminho ("home/name") e null apaga. */
    void save(JSONObject values, Bridge.Reply r) throws JSONException {
        FirebaseUser u = auth.getCurrentUser();
        if (u == null) {
            r.fail("signed_out");
            return;
        }
        Map<String, Object> map = new HashMap<>();
        for (Iterator<String> i = values.keys(); i.hasNext(); ) {
            String k = i.next();
            Object v = values.get(k);
            if (v instanceof JSONArray) {
                List<Object> list = new ArrayList<>();
                for (int n = 0; n < ((JSONArray) v).length(); n++) list.add(((JSONArray) v).get(n));
                v = list;
            }
            map.put(k, v == JSONObject.NULL ? null : v);
        }
        Runnable done = online();
        db.getReference("users").child(u.getUid()).updateChildren(map, (e, ref) -> {
            done.run();
            if (e == null) r.ok(null);
            else r.fail(e.getCode() == DatabaseError.PERMISSION_DENIED ? "denied" : "cloud");
        });
        main.postDelayed(() -> { // só vale se a resposta não veio antes
            done.run();
            r.fail("offline");
        }, 10000);
    }

    /** Escuta o estado do sensor; null desconecta (app em segundo plano ou sem conta). Repetir não faz nada. */
    void watch(String sensor) {
        if (sensor != null && watched != null && sensor.equals(watched.getKey())) return;
        if (watched != null) {
            watched.removeEventListener(sensorListener);
            db.getReference("settings").child(watched.getKey()).removeEventListener(settingsListener);
            db.getReference(".info/connected").removeEventListener(linkListener);
            watched = null;
        }
        if (sensor == null || auth.getCurrentUser() == null) {
            if (pending == 0) db.goOffline();
            return;
        }
        db.goOnline();
        watched = db.getReference("sensors").child(sensor);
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
                db.getReference("settings").child(sensor).removeEventListener(settingsListener);
                send(sensor, JSONObject.NULL, e.getCode() == DatabaseError.PERMISSION_DENIED);
            }
        };
        settingsListener = new ValueEventListener() {
            @Override
            public void onDataChange(DataSnapshot s) {
                Object v = s.getValue();
                try {
                    events.accept("cloudSettings", new JSONObject().put("id", sensor)
                            .put("data", v instanceof Map ? new JSONObject((Map<?, ?>) v) : new JSONObject()));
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
        db.getReference("settings").child(sensor).addValueEventListener(settingsListener);
    }

    private void send(String sensor, Object data, boolean denied) {
        try {
            events.accept("cloud", new JSONObject().put("id", sensor).put("data", data).put("denied", denied));
        } catch (JSONException e) {
            // não acontece: só texto, número e sim/não
        }
    }
}
