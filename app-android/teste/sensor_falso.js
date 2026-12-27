// Sensor simulado para os testes: a API HTTP em memória e o Bluetooth pelo host/ble_sim
// (o mesmo código do firmware). Não fala com nenhum aparelho.
"use strict";
const {spawn} = require("child_process"), fs = require("fs"), os = require("os"), path = require("path");
const SIM = path.join(__dirname, "../../sensor-porta/host/ble_sim");

class BleSim {
  constructor(onData, onClose, senha, ima) { // ima: pino que o sensor já conhece
    this.dir = fs.mkdtempSync(path.join(os.tmpdir(), "echofi-"));
    this.p = spawn(SIM, [this.dir, senha || ""].concat(ima === undefined ? [] : [String(ima)]));
    this.log = "";
    this.p.stderr.on("data", d => { this.log += d; });
    let rest = "";
    this.p.stdout.on("data", d => {
      const lines = (rest + d).split("\n");
      rest = lines.pop();
      lines.forEach(onData);
    });
    this.p.on("close", onClose);
  }
  write(hex) { this.p.stdin.write(hex + "\n"); }
  close() { this.p.stdin.end(); }
}

class SensorHttp {
  constructor() {
    this.log = [];
    this.files = {};
    this.wifi = "minhaRede";
    this.opened = Date.now() - 80000;
    this.door = "open";
    this.test = {state: "idle", text: ""};
    this.cfg = {di: "", ip: "", port: 49154, wait_s: 180, retry_s: 60, max_tries: 3, door_inv: 0};
  }
  state() {
    return Object.assign(this.cloud(), {door: this.door, door_s: Math.round((Date.now() - this.opened) / 1000), battery_mv: -1, last: "", heap: 9e4, heap_min: 8e4,
            wifi: {ssid: this.wifi, ip: "192.168.1.52", rssi: -58, ok: true}, cfg: this.cfg,
            cert: {pem: !!this.files["client.pem"], key: !!this.files["client.key"]}, test: this.test});
  }
  cloud() {
    if (!this.fb) return {};
    const cloud = {id: this.cloudId, owner: this.owner, err: ""};
    if (this.owner && !this.cloudId) {
      this.cloudId = "SENSOR1";
      this.fb.db.sensores.SENSOR1 = {v: 1, dono: this.owner, porta: "fechada", porta_em: Date.now(), visto_em: Date.now(), bateria_pct: 61};
    }
    return {cloud};
  }
  withCloud(fb) { // firmware com nuvem: a identidade nasce no primeiro envio, depois que o dono chega
    this.fb = fb; this.owner = ""; this.cloudId = "";
  }
  request(method, url, body) {
    this.log.push(method + " " + url);
    const ok = o => ({status: 200, body: typeof o === "string" ? o : JSON.stringify(o)}), u = new URL("http://x" + url);
    if (url === "/echofi/api/state") return ok(this.state());
    const nome = n => this.files["client.key"] ? n : "Ar-condicionado"; // sem a chave o sensor não lê o nome
    if (url === "/echofi/api/air/scan") return ok({found: [
      {di: "225bf7d8-fa3e-d7e1-51a1-00b959ff9d22", ip: "192.168.1.106", port: 49154, name: nome("Samsung-Room-Air-Conditioner")},
      {di: "00000000-0000-0000-0000-000000009d94", ip: "192.168.1.176", port: 49154, name: "Ar-condicionado"}, // o próprio celular
      {di: "b8436cc3-0000-0000-0000-000000004b4a", ip: "192.168.1.248", port: 49154, name: "Ar-condicionado"}, // lavadora
      {di: "e296de9c-34bf-e69a-6e16-e728c87fef44", ip: "192.168.1.124", port: 49154, name: nome("Escritório")}]});
    if (method === "GET" && url.startsWith("/api/lfs/echofi/")) { const f = this.files[url.slice(16)]; return f === undefined ? {status: 404, body: "{}"} : ok(f); }
    if (method === "GET" && u.pathname === "/cfg_wifi_set") {
      this.wifi = u.searchParams.get("ssid"); this.pass = u.searchParams.get("pass");
      return ok("<html>");
    }
    if (method !== "POST") return {status: 404, body: "{}"};
    if (url === "/echofi/api/config") {
      const c = JSON.parse(body);
      if (c.owner !== undefined && this.fb) { // mesmas recusas do firmware
        if (!/^[A-Za-z0-9]{0,128}$/.test(c.owner)) return {status: 400, body: '{"err":"ajuste inválido"}'};
        if (this.semEspaco) return {status: 500, body: '{"err":"sem espaço na memória do sensor"}'};
        this.owner = c.owner; delete c.owner;
      }
      const t = Object.assign({}, this.cfg, c);
      if (body.length > 255 || t.wait_s < 30 || t.wait_s > 3600 || t.retry_s < 10 || t.retry_s > 600 || t.max_tries < 1 || t.max_tries > 10) return {status: 400, body: "{}"};
      this.cfg = t;
      return ok({});
    }
    if (url === "/echofi/api/air/test") { this.test = {state: "done", text: "handshake 900 ms · di confere · ar ligado"}; return ok({}); }
    if (url === "/echofi/api/save" || url === "/api/reboot" || url === "/api/ota") return ok({});
    if (url.startsWith("/api/lfs/echofi/")) { this.files[url.slice(16)] = body; return ok({}); }
    return {status: 404, body: "{}"};
  }
}
module.exports = {BleSim, SensorHttp};
