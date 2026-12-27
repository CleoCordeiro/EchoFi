// Ponte com o Android (Bridge.java) e a API HTTP do sensor (/echofi/api, /cfg_wifi_set, /api/lfs, /api/ota).
"use strict";
const Native = (() => {
  let n = 0;
  const waiting = new Map(), handlers = {};
  return {
    call(method, args = {}) {
      return new Promise((ok, no) => {
        const id = ++n;
        waiting.set(id, {ok, no});
        window.Android.call(id, method, JSON.stringify(args));
      });
    },
    reply(id, ok, value) { // chamado pelo Android
      const w = waiting.get(id);
      waiting.delete(id);
      if (w) ok ? w.ok(value) : w.no(Object.assign(new Error(value), {code: value}));
    },
    on(event, fn) { handlers[event] = fn; },
    event(name, value) { if (handlers[name]) handlers[name](value); }, // chamado pelo Android
    back() { return App.back(); },
    visible(on) { App.visible(on); }
  };
})();
window.Native = Native;

const Sensor = {
  async http(ip, method, path, body, timeout = 6000) {
    const r = await Native.call("http", {ip, method, path, body: body === undefined ? null : body, timeout});
    if (r.status !== 200) {
      let why = ""; // o sensor diz o motivo em {"err": "..."}
      try { why = String(JSON.parse(r.body).err || ""); } catch (e) { /* sem motivo */ }
      throw Object.assign(new Error("HTTP " + r.status), {code: "http", status: r.status, why});
    }
    return r.body;
  },
  async json(...a) { return JSON.parse(await this.http(...a)); },
  state(ip) { return this.json(ip, "GET", "/echofi/api/state", undefined, 4000); },
  scanAir(ip) { return this.json(ip, "GET", "/echofi/api/air/scan", undefined, 40000); },
  config(ip, cfg) { return this.http(ip, "POST", "/echofi/api/config", JSON.stringify(cfg)); },
  testAir(ip) { return this.http(ip, "POST", "/echofi/api/air/test", ""); },
  restart(ip) { return this.http(ip, "POST", "/echofi/api/save", ""); },
  // o OpenBeken só aceita o Wi-Fi na URL; ele guarda e reinicia sozinho em ~3 s
  wifi(ip, ssid, pass) {
    return this.http(ip, "GET", "/cfg_wifi_set?ssid=" + encodeURIComponent(ssid) + (pass === null ? "" : "&pass=" + encodeURIComponent(pass)));
  },
  // {di: nome} dos ares; fica no sensor para valer em outro celular ou depois de reinstalar o app
  async names(ip) {
    let t;
    try { t = await this.http(ip, "GET", "/api/lfs/echofi/nomes.json"); } catch (e) { if (e.status === 404) return {}; throw e; }
    try {
      const o = JSON.parse(t);
      return Object.fromEntries(Object.entries(o && typeof o === "object" ? o : {}).filter(([k, v]) => k.length === 36 && typeof v === "string" && v));
    } catch (e) { return {}; } // gravação interrompida: começa de novo
  },
  file(ip, name, text) { return this.http(ip, "POST", "/api/lfs/echofi/" + name, text, 15000); },
  find(lastIp) { return Native.call("find", {lastIp: lastIp || ""}); }
};
