// Simula o que Cloud.java entrega às telas (login por e-mail, escuta do sensor e conexão), com as regras
// essenciais de firebase/database.rules.json. Não fala com a internet; a biblioteca em si não é testada aqui.
"use strict";
class Firebase {
  constructor(event) {
    this.event = event;
    this.users = {}; this.db = {sensors: {}, users: {}, settings: {}};
    this.account = null; this.watching = null; this.resets = [];
  }
  reset(email) { this.resets.push(email); return null; }
  enter({create, email, password}) {
    if (create) {
      if (this.users[email]) throw "auth:ERROR_EMAIL_ALREADY_IN_USE";
      this.users[email] = {password, uid: "uid" + (Object.keys(this.users).length + 1)};
    } else if (!this.users[email] || this.users[email].password !== password) throw "auth:ERROR_INVALID_CREDENTIAL";
    if (!create && this.pending === email) this.users[email].google = true;
    this.pending = null;
    return this.account = {email, uid: this.users[email].uid};
  }
  // como o Firebase: e-mail @gmail.com o Google assume (mesmo uid, a senha sai); outro e-mail com senha pede a senha
  google() {
    const email = this.googleEmail;
    if (!email) throw "cancelled";
    const u = this.users[email];
    if (u && u.password && !email.endsWith("@gmail.com")) { this.pending = email; return {link: email}; }
    if (u) { u.password = null; u.google = true; }
    else this.users[email] = {google: true, uid: "uid" + (Object.keys(this.users).length + 1)};
    return this.account = {email, uid: this.users[email].uid};
  }
  signOut() { this.account = null; this.watching = null; return null; }
  register(sensor) {
    const u = this.db.users[this.account.uid] = this.db.users[this.account.uid] || {sensors: {}};
    u.sensors[sensor] = true;
    return null;
  }
  settings(sensor, values) {
    const s = this.db.sensors[sensor];
    if (this.denySettings || !s || !this.account || s.owner !== this.account.uid) throw "denied";
    const merged = Object.assign({}, this.db.settings[sensor], values); // updateChildren: null apaga
    for (const k in merged) if (merged[k] === null) delete merged[k];
    this.db.settings[sensor] = merged;
    setTimeout(() => this.sendSettings(), 20);
    return null;
  }
  home() {
    const u = this.db.users[this.account.uid] || {};
    if (this.offline) throw "offline";
    const sensors = {};
    for (const id in u.sensors || {}) {
      const s = this.db.sensors[id];
      sensors[id] = s && s.owner === this.account.uid ? s : null;
    }
    return JSON.parse(JSON.stringify({home: u.home || null, sensors}));
  }
  save(values) {
    if (this.offline) throw "offline";
    const u = this.db.users[this.account.uid] = this.db.users[this.account.uid] || {sensors: {}};
    for (const path in values) {
      const keys = path.split("/"), last = keys.pop();
      let o = u;
      for (const k of keys) o = o[k] = o[k] || {};
      if (values[path] === null) delete o[last]; else o[last] = values[path];
    }
    return null;
  }
  sendSettings() {
    const id = this.watching;
    if (id && this.db.settings[id]) this.event("cloudSettings", {id, data: this.db.settings[id]});
  }
  watch(sensor) {
    if (sensor !== this.watching) {
      this.watching = sensor;
      if (sensor) setTimeout(() => { this.send(); this.sendSettings(); }, 20);
    }
    return null;
  }
  send() {
    const id = this.watching, s = id && this.db.sensors[id];
    if (!id) return;
    const ok = !!s && !!this.account && s.owner === this.account.uid;
    if (!ok) this.watching = null; // leitura negada: a escuta acaba
    this.event("cloud", {id, data: ok ? s : null, denied: !ok});
  }
  set(values) { Object.assign(this.db.sensors.SENSOR1, values); this.send(); } // o sensor gravou
  link(on) { this.event("cloudLink", on); }
}
module.exports = {Firebase};
