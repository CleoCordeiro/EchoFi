// Conta Ecofy e leitura do Firebase (formato em sensor-porta/docs/firebase.md). O app só lê o estado do
// sensor e só quando a pessoa abre ou atualiza. A senha nunca é guardada: só o token de renovação.
"use strict";
const Cloud = (() => {
  const KEY = "AIzaSyCJbMLtzMpw_Pze5DpNT1JiW4LPmh7XfpE"; // chave pública: quem protege os dados são o login e as regras
  const DB = "https://ecofy-479d7-default-rtdb.firebaseio.com/";
  let account = JSON.parse(localStorage.getItem("ecofy-conta") || "null"), token = "", expires = 0;

  const fail = code => Object.assign(new Error(code), {code});
  async function send(method, url, body, type = "application/json") {
    const r = await Native.call("cloud", {method, url, type, body: body === undefined ? null : body});
    let json = null;
    try { json = JSON.parse(r.body); } catch (e) { /* resposta sem JSON */ }
    return {status: r.status, json};
  }
  function keep(email, uid, refresh, id, seconds) {
    account = {email, uid, refresh};
    token = id;
    expires = Date.now() + (Number(seconds) - 60) * 1000;
    localStorage.setItem("ecofy-conta", JSON.stringify(account));
  }
  async function enter(op, email, password) {
    const r = await send("POST", `https://identitytoolkit.googleapis.com/v1/accounts:${op}?key=${KEY}`,
                         JSON.stringify({email, password, returnSecureToken: true}));
    if (r.status !== 200) throw fail("auth:" + String(r.json && r.json.error && r.json.error.message || r.status).split(" ")[0]);
    keep(r.json.email || email, r.json.localId, r.json.refreshToken, r.json.idToken, r.json.expiresIn);
  }
  function signOut() {
    account = null; token = ""; expires = 0;
    localStorage.removeItem("ecofy-conta");
  }
  async function idToken(force) {
    if (!account) throw fail("signed_out");
    if (!force && token && Date.now() < expires) return token;
    const r = await send("POST", "https://securetoken.googleapis.com/v1/token?key=" + KEY,
                         "grant_type=refresh_token&refresh_token=" + encodeURIComponent(account.refresh), "application/x-www-form-urlencoded");
    if (r.status === 400) { signOut(); throw fail("signed_out"); } // conta apagada, senha trocada
    if (r.status !== 200) throw fail("cloud");
    keep(account.email, r.json.user_id, r.json.refresh_token, r.json.id_token, r.json.expires_in);
    return token;
  }
  async function db(method, path, value) {
    for (let k = 0; ; k++) {
      const url = DB + path + ".json?auth=" + encodeURIComponent(await idToken(k > 0));
      const r = await send(method, url, value === undefined ? undefined : JSON.stringify(value));
      if (r.status === 200) return r.json;
      if (r.status !== 401 || k) throw fail(r.status === 401 ? "denied" : "cloud");
    }
  }
  return {
    account: () => account,
    signIn: (email, password) => enter("signInWithPassword", email, password),
    signUp: (email, password) => enter("signUp", email, password),
    signOut,
    read: sensor => db("GET", "sensores/" + encodeURIComponent(sensor)),
    register: sensor => db("PUT", `usuarios/${account.uid}/sensores/${encodeURIComponent(sensor)}`, true)
  };
})();
