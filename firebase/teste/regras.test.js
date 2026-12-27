// Regras do banco no emulador do Firebase: cada conta só lê e altera o que é dela. npm test (precisa de Java).
"use strict";
const {test, before, after, beforeEach} = require("node:test"), assert = require("node:assert"), fs = require("node:fs");
const {initializeTestEnvironment, assertFails, assertSucceeds} = require("@firebase/rules-unit-testing");
const {ref, get, set, update, remove} = require("firebase/database");

const DI = "e296de9c-34bf-e69a-6e16-e728c87fef44";
const CASA = {
  "casa/sensor": "SENSOR1", "casa/nome": "Porta do escritório", "casa/comodo": 1, "casa/comodos": ["Casa", "Escritório"],
  ["casa/ares/" + DI + "/nome"]: "Ar do escritório", ["casa/ares/" + DI + "/visto"]: "Escritório", ["casa/ares/" + DI + "/comodo"]: 1,
  "casa/alvo/di": DI, "casa/alvo/wait_s": 180, "casa/alvo/retry_s": 60, "casa/alvo/max_tries": 3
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
  await assertSucceeds(set(ref(db("SENSOR1"), "sensores/SENSOR1"), {v: 1, dono: "cleo", porta: "fechada", visto_em: 1}));
  await assertSucceeds(set(ref(db("cleo"), "usuarios/cleo/sensores/SENSOR1"), true));
  await assertSucceeds(update(ref(db("cleo"), "usuarios/cleo"), CASA));
});

test("a dona da conta lê a casa e o sensor, sem o sensor acordado", async () => {
  const u = (await assertSucceeds(get(ref(db("cleo"), "usuarios/cleo")))).val();
  assert.equal(u.casa.nome, "Porta do escritório");
  assert.deepEqual(u.casa.comodos, ["Casa", "Escritório"]);
  assert.equal((await assertSucceeds(get(ref(db("cleo"), "sensores/SENSOR1")))).val().porta, "fechada");
});

test("outra conta e quem não entrou não leem nem alteram nada", async () => {
  for (const uid of ["outra", null]) {
    const d = db(uid);
    for (const path of ["usuarios/cleo", "usuarios/cleo/casa", "sensores/SENSOR1", "ajustes/SENSOR1", "usuarios", "sensores"])
      await assertFails(get(ref(d, path)));
    await assertFails(update(ref(d, "usuarios/cleo"), {"casa/nome": "invadido"}));
    await assertFails(remove(ref(d, "usuarios/cleo/sensores/SENSOR1")));
    await assertFails(remove(ref(d, "usuarios/cleo/casa")));
    await assertFails(set(ref(d, "sensores/SENSOR1/dono"), "outra"));
    await assertFails(set(ref(d, "ajustes/SENSOR1"), {versao: 1, wait_s: 30}));
  }
});

test("anotar o sensor de outra pessoa na própria conta não dá acesso a ele", async () => {
  await assertSucceeds(set(ref(db("outra"), "usuarios/outra/sensores/SENSOR1"), true));
  await assertSucceeds(update(ref(db("outra"), "usuarios/outra"), {"casa/sensor": "SENSOR1"}));
  await assertFails(get(ref(db("outra"), "sensores/SENSOR1")));
});

test("a casa só aceita os campos previstos: nada de senha ou chave", async () => {
  const d = ref(db("cleo"), "usuarios/cleo");
  for (const [path, value] of [["casa/senha", "x"], ["casa/ssid", "rede"], ["casa/ares/" + DI + "/chave", "x"], ["casa/ares/outro/nome", "x"],
      ["casa/alvo/pem", "x"], ["casa/nome", "x".repeat(39)], ["casa/comodos", ["x".repeat(25)]], ["casa/alvo/wait_s", 1], ["casa/comodo", "1"], ["senha", "x"]])
    await assertFails(update(d, {[path]: value}));
});

test("remover o sensor apaga a anotação e marca a casa sem sensor", async () => {
  await assertSucceeds(update(ref(db("cleo"), "usuarios/cleo"), {"sensores/SENSOR1": null, "casa/sensor": ""}));
});

test("o campo aplicado_em continua aceito do sensor", async () => {
  await assertSucceeds(update(ref(db("SENSOR1"), "sensores/SENSOR1"), {aplicado: 1, aplicado_em: 2}));
});
