// Firebase simulado em memória: login por e-mail e as leituras do banco, com as regras essenciais
// de firebase/database.rules.json. Não fala com a internet.
"use strict";
class Firebase {
  constructor() { this.users = {}; this.db = {sensores: {}, usuarios: {}}; this.offline = false; this.reads = this.renewals = 0; this.expire = false; }
  request({method, url, body}) {
    if (this.offline) throw "offline";
    const u = new URL(url), reply = (status, o) => ({status, body: JSON.stringify(o)});
    const session = (email, uid) => reply(200, {email, localId: uid, idToken: "id:" + uid, refreshToken: "rf:" + uid, expiresIn: "3600"});
    if (u.hostname === "identitytoolkit.googleapis.com") {
      const {email, password} = JSON.parse(body), no = message => reply(400, {error: {message}});
      if (u.pathname.endsWith(":signUp")) {
        if (this.users[email]) return no("EMAIL_EXISTS");
        this.users[email] = {password, uid: "uid" + (Object.keys(this.users).length + 1)};
      } else if (!this.users[email] || this.users[email].password !== password) return no("INVALID_LOGIN_CREDENTIALS");
      return session(email, this.users[email].uid);
    }
    if (u.hostname === "securetoken.googleapis.com") {
      this.renewals++;
      const uid = new URLSearchParams(body).get("refresh_token").slice(3);
      return reply(200, {user_id: uid, id_token: "id:" + uid, refresh_token: "rf:" + uid, expires_in: "3600"});
    }
    const uid = (u.searchParams.get("auth") || "").slice(3), [root, key, ...rest] = u.pathname.slice(1, -5).split("/");
    if (this.expire) { this.expire = false; return reply(401, {error: "Auth token is expired"}); }
    if (root === "sensores" && method === "GET") {
      this.reads++;
      const s = this.db.sensores[key];
      return s && s.dono === uid ? reply(200, s) : reply(401, {error: "Permission denied"});
    }
    if (root === "usuarios" && key === uid && method === "PUT" && rest[0] === "sensores") {
      ((this.db.usuarios[uid] = this.db.usuarios[uid] || {sensores: {}}).sensores)[rest[1]] = JSON.parse(body);
      return reply(200, true);
    }
    return reply(401, {error: "Permission denied"});
  }
}
module.exports = {Firebase};
