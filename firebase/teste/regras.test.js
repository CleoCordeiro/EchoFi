// Regras do banco no emulador do Firebase: cada conta só lê e altera o que é dela. npm test (precisa de Java).
"use strict";
const {test, before, after, beforeEach} = require("node:test"), assert = require("node:assert"), fs = require("node:fs");
const {initializeTestEnvironment, assertFails, assertSucceeds} = require("@firebase/rules-unit-testing");
const {ref, get, set, update, remove} = require("firebase/database");

const DI = "e296de9c-34bf-e69a-6e16-e728c87fef44";
const HOME = {
  "home/sensor": "SENSOR1", "home/name": "Porta do escritório", "home/room": 1, "home/rooms": ["Casa", "Escritório"],
  ["home/airs/" + DI + "/name"]: "Ar do escritório", ["home/airs/" + DI + "/seen"]: "Escritório", ["home/airs/" + DI + "/room"]: 1,
  "home/target/di": DI, "home/target/wait_s": 180, "home/target/retry_s": 60, "home/target/max_tries": 3
};
let env;
const db = uid => (uid ? env.authenticatedContext(uid) : env.unauthenticatedContext()).database();

before(async () => {
  env = await initializeTestEnvironment({projectId: "demo-ecofy",
    database: {host: "127.0.0.1", port: 9099, rules: fs.readFileSync(__dirname + "/../database.rules.json", "utf8")}});
});
after(() => env.cleanup());
beforeEach(async () => {
  await env.clearDatabase();
  await assertSucceeds(set(ref(db("SENSOR1"), "sensors/SENSOR1"), {v: 1, owner: "cleo", door: "closed", seen_at: 1}));
  await assertSucceeds(set(ref(db("cleo"), "users/cleo/sensors/SENSOR1"), true));
  await assertSucceeds(update(ref(db("cleo"), "users/cleo"), HOME));
});

test("a dona da conta lê a casa e o sensor, sem o sensor acordado", async () => {
  const u = (await assertSucceeds(get(ref(db("cleo"), "users/cleo")))).val();
  assert.equal(u.home.name, "Porta do escritório");
  assert.deepEqual(u.home.rooms, ["Casa", "Escritório"]);
  assert.equal((await assertSucceeds(get(ref(db("cleo"), "sensors/SENSOR1")))).val().door, "closed");
});

test("outra conta e quem não entrou não leem nem alteram nada", async () => {
  for (const uid of ["outra", null]) {
    const d = db(uid);
    for (const path of ["users/cleo", "users/cleo/home", "sensors/SENSOR1", "settings/SENSOR1", "users", "sensors"])
      await assertFails(get(ref(d, path)));
    await assertFails(update(ref(d, "users/cleo"), {"home/name": "invadido"}));
    await assertFails(remove(ref(d, "users/cleo/sensors/SENSOR1")));
    await assertFails(remove(ref(d, "users/cleo/home")));
    await assertFails(set(ref(d, "sensors/SENSOR1/owner"), "outra"));
    await assertFails(set(ref(d, "settings/SENSOR1"), {version: 1, wait_s: 30}));
  }
});

test("anotar o sensor de outra pessoa na própria conta não dá acesso a ele", async () => {
  await assertSucceeds(set(ref(db("outra"), "users/outra/sensors/SENSOR1"), true));
  await assertSucceeds(update(ref(db("outra"), "users/outra"), {"home/sensor": "SENSOR1"}));
  await assertFails(get(ref(db("outra"), "sensors/SENSOR1")));
});

test("a casa só aceita os campos previstos: nada de senha ou chave", async () => {
  const d = ref(db("cleo"), "users/cleo");
  for (const [path, value] of [["home/password", "x"], ["home/ssid", "rede"], ["home/airs/" + DI + "/key", "x"], ["home/airs/outro/nome", "x"],
      ["home/target/pem", "x"], ["home/name", "x".repeat(39)], ["home/rooms", ["x".repeat(25)]], ["home/target/wait_s", 1], ["home/room", "1"], ["password", "x"]])
    await assertFails(update(d, {[path]: value}));
});

test("remover o sensor apaga a anotação e marca a casa sem sensor", async () => {
  await assertSucceeds(update(ref(db("cleo"), "users/cleo"), {"sensors/SENSOR1": null, "home/sensor": ""}));
});

test("o campo applied_at continua aceito do sensor", async () => {
  await assertSucceeds(update(ref(db("SENSOR1"), "sensors/SENSOR1"), {applied: 1, applied_at: 2}));
});

test("os nomes antigos continuam valendo até o sensor e o app serem atualizados", async () => {
  await assertSucceeds(set(ref(db("SENSOR2"), "sensores/SENSOR2"), {v: 1, dono: "cleo", porta: "aberta", visto_em: 1}));
  await assertSucceeds(set(ref(db("cleo"), "ajustes/SENSOR2"), {versao: 1, wait_s: 60}));
  await assertSucceeds(update(ref(db("cleo"), "usuarios/cleo"), {"casa/nome": "Porta", "sensores/SENSOR2": true}));
});

test("atualização: o dono pede uma versão e só o sensor diz em que pé está", async () => {
  await assertSucceeds(update(ref(db("cleo"), "settings/SENSOR1"), {update: 2, update_id: 1800000000}));
  await assertFails(update(ref(db("cleo"), "settings/SENSOR1"), {update: true}));
  await assertFails(update(ref(db("outra"), "settings/SENSOR1"), {update: 2, update_id: 1800000001}));
  await assertSucceeds(update(ref(db("SENSOR1"), "sensors/SENSOR1"), {fw: 1, fw_req: 1800000000, fw_state: "downloading", fw_err: ""}));
  await assertFails(update(ref(db("cleo"), "sensors/SENSOR1"), {fw: 3}));
});
