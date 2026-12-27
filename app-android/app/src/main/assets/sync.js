// Cópia da casa na conta (users/<uid>/home), para outro celular ver o sensor só entrando.
// Vai só o que não é segredo: id do sensor, nomes, cômodos e o ar-condicionado escolhido.
// Junção de três lados: o que este celular mudou desde a última sincronização sobe; o que falta na conta
// também sobe; o resto vem da conta. Usa store, S, now() e linked() de app.js.
"use strict";
const Home = (() => {
  const UUID = /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/;
  const ALVO = ["di", "wait_s", "retry_s", "max_tries"];
  const state = id => id && store.synced && store.synced.uid === id ? store.synced.f : null; // última versão da conta vista aqui

  function local() {
    const f = {}, rooms = store.rooms.map(r => String(r).slice(0, 24)), name = store.sensor.name;
    f.sensor = store.cloud.id;
    if (name !== "Sensor de porta" || store.sensor.room) { f.name = name.slice(0, 38); f.room = store.sensor.room; }
    if (rooms.length > 1 || rooms[0] !== "Casa") f.rooms = JSON.stringify(rooms);
    const air = (map, key, clip) => {
      for (const di in map) if (UUID.test(di)) f["airs/" + di + "/" + key] = clip ? String(map[di]).slice(0, clip) : map[di];
    };
    air(store.names, "name", 64);
    air(store.seen, "seen", 64);
    air(store.airRoom, "room");
    const c = now(); // só o que o sensor usa; o pedido pendente já está em settings/<id>
    if (UUID.test(c.di)) for (const k of ALVO) f["target/" + k] = c[k];
    return f;
  }

  function flat(casa) {
    const f = {}, c = casa || {};
    for (const k of ["sensor", "name", "room"]) if (c[k] !== undefined) f[k] = c[k];
    if (c.rooms) f.rooms = JSON.stringify(Object.values(c.rooms));
    for (const di in c.airs || {}) for (const k in c.airs[di]) f["airs/" + di + "/" + k] = c.airs[di][k];
    for (const k in c.target || {}) f["target/" + k] = c.target[k];
    return f;
  }

  function apply(f) {
    for (const key in f) {
      const [a, b, c] = key.split("/"), v = f[key];
      if (a === "name") store.sensor.name = String(v);
      else if (a === "room") store.sensor.room = +v || 0;
      else if (a === "rooms") store.rooms = JSON.parse(v);
      else if (a === "target" && store.last && ALVO.includes(b)) store.last[b] = v;
      else if (a === "airs" && UUID.test(b)) (c === "name" ? store.names : c === "seen" ? store.seen : store.airRoom)[b] = v;
    }
  }

  const patch = fields => Object.fromEntries(Object.entries(fields).map(([k, v]) => ["home/" + k, k === "rooms" ? JSON.parse(v) : v]));

  // manda à conta o que mudou aqui. A base só avança quando a gravação é aceita: se falhar, vai na próxima.
  let sending = false, again = false;
  async function send(uid, merged, changed) {
    await Cloud.save(patch(changed));
    if (!store.cloud || store.cloud.id !== merged.sensor) return; // removido enquanto gravava
    store.synced = {uid, f: merged};
    write();
  }

  function forget() {
    delete store.last;
    delete store.cloud;
    delete store.synced;
    store.sensor = {name: "Sensor de porta", room: 0};
  }

  // tira da conta o sensor removido aqui; sem isso ele voltaria na próxima entrada
  async function flushRemoved(uid) {
    const r = store.removed;
    if (!r || r.uid !== uid) return;
    await Cloud.save({["sensors/" + r.id]: null, "home/sensor": ""});
    delete store.removed;
    write();
  }

  // o sensor desta conta que ainda não está neste celular. Devolve se trouxe.
  function restore(uid, casa, sensors) {
    let id = casa && casa.sensor;
    if (id === undefined || id === null) // conta de antes desta versão: o que avisou por último
      id = Object.keys(sensors).filter(k => sensors[k]).sort((a, b) => (sensors[b].seen_at || 0) - (sensors[a].seen_at || 0))[0];
    const data = id && !(store.removed && store.removed.id === id) && sensors[id];
    if (!data) return false;
    Object.assign(store, {names: {}, seen: {}, pending: {}, airRoom: {}, rooms: ["Casa"], sensor: {name: "Sensor de porta", room: 0}});
    store.cloud = {id, owner: uid, registered: uid, data};
    store.last = {ip: data.ip || "", at: data.seen_at || 0, door: data.door === "open" || data.door === "closed" ? data.door : "unknown",
                  door_s: 0, ssid: "", rssi: null, battery_pct: typeof data.battery_pct === "number" ? data.battery_pct : -1, event: "", port: 49154};
    Object.assign(S, {ip: "", cfg: null, live: null, airs: [], wrong: "", filter: 0});
    const f = flat(casa);
    f.sensor = id;
    apply(f);
    store.synced = {uid, f};
    return true;
  }

  // Lê a conta e junta. "ok": o celular tem o sensor; "none": conta sem sensor; "failed": não deu para saber.
  async function read() {
    const me = Cloud.account();
    if (!me) return "failed";
    try {
      await flushRemoved(me.uid).catch(() => {}); // segue: restore() ignora o removido
      const {home: casa, sensors} = await Cloud.home();
      if (!Cloud.account() || Cloud.account().uid !== me.uid) return "failed";
      const foreign = store.cloud && store.cloud.owner && store.cloud.owner !== me.uid;
      if (!paired() || foreign) {
        const found = restore(me.uid, casa, sensors);
        write();
        return found ? "ok" : paired() ? "ok" : "none";
      }
      if (!linked()) return "ok"; // sensor deste celular ainda fora da conta: nada daqui sobe
      const here = local(), there = flat(casa), base = state(me.uid) || {};
      if (there.sensor === "" && base.sensor === undefined) delete there.sensor; // ligado de novo depois de removido
      if (there.sensor === "" && here.sensor === base.sensor) { // removido em outro celular
        forget();
        write();
        return "none";
      }
      // conta sem a anotação deste sensor (ex.: troca dos nomes do banco): anota de novo, sem precisar dele acordado
      if (!(store.cloud.id in sensors)) Cloud.register(store.cloud.id).catch(() => {});
      const merged = Object.assign({}, there), changed = {};
      for (const k in here) {
        if (there[k] === undefined || base[k] !== undefined && here[k] !== base[k]) {
          if (here[k] !== there[k]) changed[k] = merged[k] = here[k];
        }
      }
      if (merged.sensor !== store.cloud.id) store.cloud = {id: merged.sensor, owner: me.uid, registered: me.uid}; // trocado em outro celular
      apply(merged);
      store.synced = {uid: me.uid, f: state(me.uid) || {}};
      write();
      // gravação recusada ou sem resposta não desfaz a leitura: vai na próxima
      if (Object.keys(changed).length) await send(me.uid, merged, changed).catch(() => {});
      else { store.synced.f = merged; write(); }
      return "ok";
    } catch (e) { return "failed"; }
  }

  let reading = null;
  const sync = () => reading || (reading = read().finally(() => { reading = null; }));

  // chamado a cada gravação no celular
  async function push() {
    const me = Cloud.account();
    if (reading || !me) return;
    if (sending) { again = true; return; }
    sending = true;
    try {
      await flushRemoved(me.uid);
      if (linked() && !state(me.uid)) await sync();
      else if (linked()) {
        const base = state(me.uid), here = local(), changed = {};
        for (const k in here) if (here[k] !== base[k]) changed[k] = here[k];
        if (Object.keys(changed).length) await send(me.uid, Object.assign({}, base, changed), changed);
      }
    } catch (e) { /* sem rede: vai na próxima */ }
    sending = false;
    if (again) { again = false; later(); }
  }

  const write = () => localStorage.setItem("echofi", JSON.stringify(store));
  let timer;
  function later() { clearTimeout(timer); timer = setTimeout(push, 100); }
  return {sync, forget, later};
})();
