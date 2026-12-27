// node --test   (antes: make -C sensor-porta/host ble_sim)
"use strict";
const test = require("node:test"), assert = require("node:assert"), crypto = require("crypto"), fs = require("fs"), path = require("path");
const P = require("../app/src/main/assets/proto.js"), {BleSim} = require("./sensor_falso.js");

test("SHA-256 e HMAC iguais aos do Node", () => {
  for (const n of [0, 1, 55, 56, 63, 64, 65, 200]) {
    const d = crypto.randomBytes(n), k = crypto.randomBytes(n);
    assert.equal(P.hex(P.sha256(d)), crypto.createHash("sha256").update(d).digest("hex"));
    assert.equal(P.hex(P.hmac(k, d)), crypto.createHmac("sha256", k).update(d).digest("hex"));
  }
});

function connect(senha) {
  const c = new P.Client({write: async b => sim.write(P.hex(b))});
  const sim = new BleSim(h => c.feed(P.unhex(h)), () => c.closed(), senha);
  return {c, sim};
}

test("login, troca de senha, pinos, configuração e Wi-Fi contra o código do firmware", async () => {
  const {c, sim} = connect();
  await assert.rejects(c.get(), {code: "auth"});
  await assert.rejects(c.login("errada"), {code: "auth"});
  const r = await c.login("echofi");
  assert.equal(r.isDefault, true);
  await c.setPass("nova senha 1");
  await c.setPass("outra-2");
  assert.equal((await c.login("outra-2")).isDefault, false);
  assert.ok((await c.pins(1)).mask > 0);
  assert.equal((await c.get()).pins.door, -1);
  await c.cfg({wait_s: 240, door_inv: 1, door_pin: 8, door_pull: 2, btn_pin: 255});
  await assert.rejects(c.cfg({wait_s: 5}), {code: "bad_arg"});
  const g = await c.get();
  assert.equal(g.cfg.wait_s, 240);
  assert.deepEqual([g.pins.door, g.pins.btn, g.pins.pull], [8, -1, 2]);
  await c.wifi("Rede da Avó é longa 2.4", "senha com espaço");
  await c.save();
  await new Promise(r => sim.p.exitCode === null ? sim.p.on("close", r) : r());
  assert.match(sim.log, /SAVE ssid=Rede da Avó é longa 2\.4/);
});

test("conexão que cai solta quem estava esperando", async () => {
  const c = new P.Client({write: async () => {}});
  const p = c.call(P.OP.GET);
  await new Promise(setImmediate);
  c.closed();
  await assert.rejects(p, {code: "closed"});
});

// Simula leituras a cada 100 ms: `at` devolve o nível dos pinos no instante t.
function watch(at, ms, opts) {
  const w = new P.PinWatcher(opts);
  for (let t = 0; t <= ms; t += 100) { const h = w.add(0x15F3C3C3, at(t), t); if (h) return Object.assign(h, {t}); }
  return null;
}
const twice = t => (t >= 1000 && t < 2500) || (t >= 4000 && t < 5500);

test("acha o ímã, com o nível da porta fechada", () => {
  assert.deepEqual(watch(t => twice(t) ? 1 << 8 : 0, 8000), {pin: 8, rest: 0, t: 6100});
  assert.equal(watch(t => twice(t) ? 0 : 1 << 26, 8000).rest, 1);
});
test("ignora pino que pisca sozinho e pino já usado", () => {
  assert.equal(watch(t => (twice(t) ? 1 << 8 : 0) | (t / 100 % 2 ? 1 << 20 : 0), 8000).pin, 8);
  assert.equal(watch(t => twice(t) ? 1 << 8 : 0, 8000, {ignore: [8]}), null);
});
test("não decide com um movimento só, nem com dois pinos juntos", () => {
  assert.equal(watch(t => t >= 1000 && t < 2500 ? 1 << 8 : 0, 8000), null);
  assert.equal(watch(t => twice(t) ? 1 << 8 | 1 << 9 : 0, 8000), null);
});
test("o contrato do firmware continua na versão que o app conhece", () => {
  const h = fs.readFileSync(path.join(__dirname, "../../sensor-porta/overlay/echofi/echofi_ble_proto.h"), "utf8");
  assert.match(h, /EFB_PROTO_VERSION 1\b/);
  for (const [k, v] of Object.entries(P.OP)) assert.match(h, new RegExp(`EFB_OP_${k} = 0x0*${v.toString(16)}\\b`, "i"));
});
