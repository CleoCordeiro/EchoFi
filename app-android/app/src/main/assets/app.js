"use strict";
// Telas do Ecofy. Só mostram dado real do sensor; o que o firmware ainda não faz aparece como indisponível.
const $ = id => document.getElementById(id);
const esc = s => String(s).replace(/[&<>"']/g, c => "&#" + c.charCodeAt(0) + ";");
const sleep = ms => new Promise(r => setTimeout(r, ms));
const fmt = s => s < 60 ? s + " s" : Math.floor(s / 60) + " min" + (s % 60 ? " " + s % 60 + " s" : "");
const HOME = 0, SENSOR = 1, HIST = 2, SETTINGS = 3, AIR = 4, AUTOS = 5, EDIT = 6, TRIGGER = 7, ACTION = 8, MORE = 9,
      LOG = 10, PAIR = 11, WIFI = 12, FINISH = 13, ACCOUNT = 14, UPDATE = 15,
      START = 16, WELCOME = 17, SIGNUP = 18, LOGIN = 19, RESET = 20;
const LIMITS = {wait_s: [30, 3600, 30], max_tries: [1, 10, 1], retry_s: [10, 600, 10]};
const NAMES = {wait_s: "tempo", max_tries: "tentativas", retry_s: "intervalo"};
const CFG_KEYS = ["di", "ip", "port", "wait_s", "retry_s", "max_tries"];
const DEFAULT_CFG = {di: "", ip: "", port: 49154, wait_s: 180, retry_s: 60, max_tries: 3};
const MAX_RBL = 679936; // no BK7238, depois disso começa o LittleFS com os ajustes

// guardado no celular: último sensor e leitura, nome e cômodo do sensor, cômodos, nomes dos ar-condicionados, tema
const store = JSON.parse(localStorage.getItem("echofi") || "{}");
if (store.schema !== 2) { // o banco passou a usar nomes em inglês: a cópia antiga não vale, vem de novo dele
  delete store.synced;
  if (store.cloud) for (const k of ["data", "ajustes", "feito"]) delete store.cloud[k];
  store.schema = 2;
  localStorage.setItem("echofi", JSON.stringify(store));
}
store.names = store.names || {}; // dados pela pessoa: valem mais. Cópia do que está no sensor
store.pending = store.pending || (store.last ? Object.assign({}, store.names) : {}); // dados aqui e ainda não gravados no sensor
store.seen = store.seen || {};   // nomes que a busca antiga (do sensor) trouxe
store.sensor = Object.assign({name: "Sensor de porta", room: 0}, store.sensor);
store.rooms = store.rooms && store.rooms.length ? store.rooms : ["Casa"];
store.airRoom = store.airRoom || {};
store.addr = store.addr || {};   // endereço em que o celular achou cada ar-condicionado
store.theme = store.theme || 0;
const persist = () => { localStorage.setItem("echofi", JSON.stringify(store)); Home.later(); }; // sync.js leva à conta

const S = {i: START, busy: "", err: "", linkMail: "", ip: "", live: null, cfg: null, airs: [], nets: null, net: "", netNote: "",
           found: [], pick: null, ble: null, account: "", mail: "", firm: null, progress: -1, test: "", filter: 0, draft: null, airFrom: SENSOR, firstSetup: false};
let misses = 0, liveAt = 0; // consultas seguidas sem resposta e hora da última leitura do sensor
const fresh = () => !!S.live && Date.now() - liveAt < 7000; // leitura velha não vale como estado da porta atual
// ligado: o sensor já recebeu o dono desta conta e tem identidade na nuvem. No dia a dia o app lê só o Firebase.
const linked = () => !!Cloud.account() && !!store.cloud && !!store.cloud.id && store.cloud.owner === Cloud.account().uid;
const seenCloud = () => linked() && store.cloud.data || null; // último aviso do sensor guardado no celular
const paired = () => !!store.last;
// Ajustes pela nuvem: o app grava settings/<id> e o sensor confirma em `applied` quando a porta mudar.
const CLOUD_KEYS = ["di", "wait_s", "retry_s", "max_tries"];
// settings/<id> pode ter só o pedido de atualização, sem ajuste nenhum
const wanted = () => linked() && store.cloud.ajustes && store.cloud.ajustes.version ? store.cloud.ajustes : null;
// O que o sensor usa de verdade (now) é diferente do que foi pedido (cfg) enquanto ele não confirmar.
// `feito` é a versão dos ajustes que o sensor já recebeu, direto ou avisando em `applied`.
function settle() {
  const w = wanted(), d = w && store.cloud.data;
  if (!d || d.applied !== w.version || store.cloud.feito === w.version) return;
  for (const c of [store.last, S.cfg]) {
    if (!c) continue;
    if (w.di && w.di !== c.di) Object.assign(c, {ip: "", port: 49154});
    for (const k of CLOUD_KEYS) if (w[k]) c[k] = w[k];
    if (w.ip) Object.assign(c, {ip: w.ip, port: w.port || 49154});
  }
  store.cloud.feito = w.version;
}
// ajustes do sensor conectado ou a cópia da última leitura
function now() {
  settle();
  return Object.assign({}, S.cfg || Object.assign({}, DEFAULT_CFG, store.last && Object.fromEntries(CFG_KEYS.filter(k => store.last[k] !== undefined).map(k => [k, store.last[k]]))));
}
const pendingCfg = () => {
  const c = now(), w = wanted();
  return !!w && store.cloud.feito !== w.version && CLOUD_KEYS.some(k => w[k] && w[k] !== c[k]);
};
// por cima do que vale, o que está pedido: é o que as telas de edição mostram e gravam
function cfg() {
  const c = now(), w = wanted();
  if (!pendingCfg()) return c;
  if (w.di && w.di !== c.di) Object.assign(c, {ip: "", port: 49154});
  for (const k of CLOUD_KEYS) if (w[k]) c[k] = w[k];
  if (w.ip) Object.assign(c, {ip: w.ip, port: w.port || 49154});
  return c;
}
// Só o firmware que lê ajustes pela nuvem manda `wakeups` ou `applied`; o anterior nunca aplica.
const applies = () => { const d = seenCloud(); return !!d && (d.wakeups !== undefined || d.applied !== undefined); };
const pendingText = () => applies() ? "Será aplicado na próxima vez que a porta abrir ou fechar."
  : "Este firmware do sensor não aplica ajustes pela nuvem. Para valer agora, segure o botão do sensor por 5 segundos e salve de novo.";
const airSwap = () => pendingCfg() && !!wanted().di && wanted().di !== now().di;
const nowName = () => now().di ? airName(now().di) : "não confirmado";
// ar-condicionado desligado hoje e, se houver, o pedido que ainda não vale
const airText = () => airSwap() ? `Agora: ${esc(nowName())} · Pendente: ${esc(airName(wanted().di))}` : esc(airName(cfg().di));
function appliedNote() {
  if (!wanted()) return "";
  if (!pendingCfg()) {
    const d = store.cloud.data;
    return d && d.applied === wanted().version && d.applied_at ? "Ajuste aplicado " + when(d.applied_at) + "." : "";
  }
  const c = now(), w = wanted();
  const what = airSwap() ? `O sensor ainda desliga o ar-condicionado ${now().di ? "“" + esc(nowName()) + "”" : "anterior"}. Troca pendente para “${esc(airName(w.di))}”. ` : "";
  const rest = CLOUD_KEYS.some(k => k !== "di" && w[k] && w[k] !== c[k]) ? `Ainda vale: porta aberta por ${fmt(c.wait_s)}. ` : "";
  return what + rest + pendingText();
}
const cfgHintPending = () => pendingCfg() ? cfgHint() : "";
const cfgHint = () => { const t = appliedNote(); return t ? `<div role="status">${hint(t, pendingCfg() ? "timer" : "check", pendingCfg() ? "warn" : "")}</div>` : ""; };
const airName = di => store.names[di] || store.seen[di] || "Ar-condicionado sem nome";
const airRoom = di => Math.min(store.rooms.length - 1, store.airRoom[di] === undefined ? store.sensor.room : store.airRoom[di]);
const airOk = () => !!cfg().di && cfg().di !== S.wrong; // S.wrong: alvo salvo que não é ar-condicionado (lavadora, por exemplo)
const hasKeys = () => !S.live || !!(S.live.cert.pem && S.live.cert.key);
const knownAirs = () => [...new Set([now().di, cfg().di, ...Object.keys(store.names), ...Object.keys(store.seen)].filter(Boolean))].filter(di => di !== S.wrong);

/* ---- pedaços das telas ---- */
const btn = (html, act, v = "", cls = "link", off = false, extra = "") =>
  `<button type="button" class="${cls}" data-a="${act}" data-v="${esc(v)}" ${off ? "disabled" : ""} ${extra}>${html}</button>`;
const circle = (k, label, act, v = "", cls = "") => btn(ic(k), act, v, "circle " + cls, false, `aria-label="${label}"`);
const sym = (k, c = "") => `<span class="icon ${c}">${ic(k, 22)}</span>`;
const desc = (t, d = "") => `<span class="grow"><b>${t}</b>${d ? "<small>" + d + "</small>" : ""}</span>`;
const item = (k, t, d, act = "", v = "", c = "", end = "", off = false) => act
  ? btn((k ? sym(k, c) : "") + desc(t, d) + (end || ic("next", 16)), act, v, "item", off)
  : `<div class="item">${k ? sym(k, c) : ""}${desc(t, d)}${end}</div>`;
const group = s => `<div class="card group">${s}</div>`;
const head = (t, r = "") => `<div class="spread section"><h3>${t}</h3>${r}</div>`;
const hint = (s, k = "info", cls = "") => `<div class="hint ${cls}">${ic(k, 18)}<span>${s}</span></div>`;
const tabs = (arr, on, act, off = []) => `<div class="tabs">${arr.map((t, i) => btn(esc(t), act, i, i === on ? "on" : "", off.includes(i), `aria-pressed="${i === on}"`)).join("")}</div>`;
const option = (t, d, on, act, v, off = false) => btn('<span class="radio"></span>' + desc(t, d), act, v, "option card " + (on ? "on" : ""), off, `aria-pressed="${!!on}"`);
const soon = "Ainda não disponível";
const spinner = () => ic("refresh", 18, "spin");
const problem = () => S.err ? `<p class="bad center" role="alert" style="margin:0 0 8px">${esc(S.err)}</p>` : "";
const foot = (html, act, v = "", off = false) => `<footer>${problem()}${btn(html, act, v, "primary", off || !!S.busy)}</footer>`;
const bar = (t, right = "") => `<div class="top">${circle("back", "Voltar", "back")}<h2>${esc(t)}</h2>${right || "<i></i>"}</div>`;
const nav = i => `<div class="nav">${[[HOME, "home", "Casa"], [AUTOS, "bolt", "Automações"], [MORE, "more", "Mais"]]
  .map(([to, k, t]) => btn(`<span>${ic(k, 21)}</span>${t}`, "go", to, i === to ? "on" : "")).join("")}</div>`;
const wrap = (h, s, f = "") => `${h}<div class="scroll">${s}</div>${f}`;
const counter = (key, text) => {
  const [min, max, d] = LIMITS[key], v = S.draft[key];
  const b = n => btn(ic(n < 0 ? "minus" : "plus", 17), "step", `${key}:${n * d}`, "", v + n * d < min || v + n * d > max, `aria-label="${n < 0 ? "Diminuir" : "Aumentar"} ${NAMES[key]}"`);
  return `<div class="counter">${b(-1)}<span>${text}</span>${b(1)}</div>`;
};
const field = (label, id, value, attrs = "") => `<label class="label" for="${id}">${label}</label><input id="${id}" maxlength="38" value="${esc(value)}" ${attrs}>`;
const progress = n => `<b class="sub">Etapa ${n} de 3</b><div class="progress">${[1, 2, 3].map(k => `<i class="${k <= n ? "on" : ""}"></i>`).join("")}</div>`;

function ago(ms) {
  const m = Math.floor((Date.now() - ms) / 60000);
  return m < 1 ? "agora" : m < 60 ? "há " + m + " min" : m < 1440 ? "há " + Math.floor(m / 60) + " h" : "há " + Math.floor(m / 1440) + " dias";
}
function clock(ms) {
  const d = new Date(ms), t = d.toLocaleTimeString("pt-BR", {hour: "2-digit", minute: "2-digit"});
  return d.toDateString() === new Date().toDateString() ? t : d.toLocaleDateString("pt-BR") + " " + t;
}
const when = ms => clock(ms) + " · " + ago(ms);
const cloudDoor = c => c.door === "open" || c.door === "closed" ? c.door : "unknown";
const doorWord = d => d === "open" ? "Aberta" : d === "closed" ? "Fechada" : "Sem leitura";
const battery = () => {
  const c = seenCloud(), p = c ? c.battery_pct : store.last && store.last.battery_pct;
  return p >= 0 ? p + "%" : "—";
};
const signal = r => r === undefined || r === null ? "—" : r > -65 ? "Bom" : r > -78 ? "Médio" : "Fraco";
const ruleText = () => `Porta aberta por ${fmt(now().wait_s)}`;

/* ---- telas ---- */
const googleBtn = () => btn(S.busy === "google" ? spinner() + "Abrindo o Google…" : '<span class="g" aria-hidden="true">G</span>Continuar com Google', "google", "", "secondary google", !!S.busy);
const orGoogle = () => `<p class="center sub" style="margin:14px 0 10px">ou</p>${googleBtn()}`;
const mailField = () => `<label class="label" for="mail">E-mail</label><input id="mail" type="email" maxlength="100" autocapitalize="off" spellcheck="false" placeholder="voce@exemplo.com" data-in="mail" value="${esc(S.mail)}">`;
const passField = (label, placeholder) => `<label class="label" for="pw">${label}</label><div class="password"><input id="pw" type="password" autocomplete="off" autocapitalize="off" spellcheck="false" maxlength="100" placeholder="${placeholder}">${btn(ic("eye"), "eye", "", "", false, 'aria-label="Mostrar ou ocultar senha"')}</div>`;

const VIEWS = {
  [START]() { return wrap(`<div class="top">${brand}</div>`, ""); },
  [WELCOME]() {
    return wrap(`<div class="top">${brand}</div>`, `<div class="hero welcome">${art()}<h1>A porta ficou aberta? O ar desliga sozinho.</h1></div><p style="margin-top:16px">${paired() ? "Entre na sua conta. O sensor já configurado continua neste celular." : "Crie sua conta e instale o sensor em poucos minutos."}</p>`,
      `<footer>${problem()}${googleBtn()}<div style="margin-top:10px">${btn("Criar conta com e-mail", "go", SIGNUP, "primary", !!S.busy)}</div><div class="center" style="margin-top:8px">${btn("Já tenho conta. Entrar", "go", LOGIN)}</div></footer>`);
  },
  [SIGNUP]() {
    return wrap(bar("Criar conta"), mailField() + passField("Senha", "Mínimo de 6 caracteres") + orGoogle(),
      foot(S.busy === "signUp" ? spinner() + "Criando…" : "Criar conta", "signUp"));
  },
  [LOGIN]() {
    return wrap(bar("Entrar"), mailField() + passField("Senha", "Sua senha") + btn("Esqueci a senha", "go", RESET, "link", !!S.busy)
        + (S.linkMail && S.linkMail === S.mail.trim() ? hint("Este e-mail já tem uma conta com senha. Digite a senha uma vez para juntar o Google a ela. O sensor continua na mesma conta.") : orGoogle()),
      foot(S.busy === "signIn" ? spinner() + "Entrando…" : "Entrar", "signIn"));
  },
  [RESET]() {
    return wrap(bar("Recuperar senha"), `<p>Digite o e-mail da conta. Enviamos um link para você criar outra senha.</p>${mailField()}
${S.sent ? `<div role="status">${hint("Se houver uma conta com este e-mail, o link chega em instantes. Confira também o spam.", "check")}</div>` : ""}`,
      foot(S.busy === "reset" ? spinner() + "Enviando…" : "Enviar link", "reset"));
  },
  [HOME]() {
    const top = `<div class="top">${brand}${circle("plus", "Adicionar dispositivo", "addMenu", "", "solid")}</div>`;
    if (!paired() && S.account === "loading") return wrap(top, `<div class="card center" style="padding:36px 16px" role="status">${spinner()}<p style="margin-top:12px">Procurando o sensor da sua conta…</p></div>`, nav(HOME));
    if (!paired() && S.account === "failed") return wrap(top, `<div class="card center" style="padding:28px 16px" role="status"><h3 style="margin:0 0 6px">Sem resposta da sua conta</h3><p>Não deu para ver se ela já tem um sensor. Confira a internet.</p></div>
<div style="margin-top:14px">${btn("Tentar de novo", "retryAccount", "", "primary")}</div><div class="center" style="margin-top:8px">${btn("Configurar um sensor", "pairScreen")}</div>`, nav(HOME));
    if (!paired()) return wrap(top, `<div class="hero" style="min-height:190px">${art()}<h1 style="font-size:26px">Vamos começar</h1><p style="max-width:62%">Coloque o sensor na porta e configure uma vez. Depois ele trabalha sozinho.</p></div>
<div style="margin-top:18px">${btn("Configurar o sensor " + ic("arrow"), "pairScreen", "", "primary")}</div><div class="center" style="margin-top:8px">${btn(S.busy ? spinner() + "Procurando…" : "Já está configurado", "find", "", "link", !!S.busy)}</div>${problem()}`, nav(HOME));
    const l = store.last, airs = knownAirs(), rooms = store.rooms;
    const body = rooms.map((r, i) => {
      if (S.filter && i + 1 !== S.filter) return "";
      const sensor = store.sensor.room === i || (i === 0 && store.sensor.room >= rooms.length)
        ? item("door", esc(store.sensor.name), linked() ? (seenCloud() ? `${doorWord(cloudDoor(seenCloud()))} · aviso ${clock(seenCloud().seen_at)}` : "Sem aviso do sensor ainda")
                 : `${doorWord(l.door)} · leitura ${fresh() ? "agora" : "às " + clock(l.at)}`, "openSensor", "", "",
               `<span class="row green" style="gap:4px;font-size:13px">${ic("battery", 18)}${battery()}</span>${ic("next", 16)}`) : "";
      const list = airs.filter(di => airRoom(di) === i).map(di => item("air", esc(airName(di)), di === now().di ? "Vinculado ao sensor" : airSwap() && di === wanted().di ? "Troca pendente: ainda não é desligado" : "Sem sensor de porta", "go", AIR, "sky")).join("");
      return sensor || list ? head(esc(r)) + group(sensor + list) : "";
    }).join("");
    return wrap(top, `<div class="hero" style="min-height:151px">${art()}<h1 style="font-size:26px;margin:0 0 8px">Minha casa</h1><p>${pendingCfg() ? "Ajuste pendente no sensor" : linked() && airOk() ? "Tudo pronto" : `${1 + airs.length} dispositivo${airs.length ? "s" : ""}`}</p><div class="pill" style="margin-top:18px">${airOk() ? "1 automação ativa" : "Nenhuma automação ativa"}</div></div>
${linked() && S.offline ? `<p class="center sub" role="status" style="margin-top:10px">${OFFLINE}</p>` : ""}${rooms.length > 1 ? tabs(["Todos", ...rooms], S.filter, "filter") : ""}${body || '<p class="center" style="padding:20px 0">Nada neste cômodo.</p>'}
${head("Automações", btn("Ver todas", "go", AUTOS))}${group(airOk() ? item("bolt", "Porta aberta, desliga o ar", "Ativa · " + ruleText() + " · " + airText(), "edit", "", "orange") : item("bolt", "Escolha o ar-condicionado", "Para a regra de desligar valer", "go", AIR, "orange"))}
${cfgHintPending()}${linked() ? hint("Sensor ligado à sua conta. Você vê a porta também fora de casa.") : Cloud.account() ? hint("O sensor ainda não está ligado à sua conta.", "warn", "warn") + `<div class="center">${btn("Ligar o sensor à conta", "go", ACCOUNT)}</div>` : ""}`, nav(HOME));
  },
  [SENSOR]() {
    if (linked()) return cloudSensor();
    const live = fresh(), l = store.last, door = l.door, open = door === "open", c = cfg();
    const sub = !live ? `${clock(l.at)} · ${ago(l.at)}` : open ? "Há " + fmt(S.live.door_s) : "Agora";
    const missing = [live && door === "unknown" && "o sensor ler o ímã", !airOk() && "escolher o ar-condicionado", !hasKeys() && "enviar a chave de acesso"].filter(Boolean);
    return wrap(bar(store.sensor.name, circle("settings", "Ajustes do sensor", "go", SETTINGS)), `<div class="hero" style="min-height:173px">${art(true, open)}<div class="pill">${live ? "Ao vivo" : "Última leitura"}</div><h1 style="margin:15px 0 4px">${doorWord(door)}</h1><p>${sub}</p></div>
${live && open ? `<div class="track"><div style="width:${Math.min(100, 100 * S.live.door_s / c.wait_s)}%"></div></div>${airOk() ? hint(S.live.door_s < c.wait_s ? "O ar-condicionado desliga após " + fmt(c.wait_s) + " com a porta aberta." : "Tempo de espera atingido.", "timer") : ""}` : ""}
<div class="card row" style="padding:15px 5px">${[["battery", battery(), "Bateria"], ["wifi", signal(l.rssi), "Wi-Fi"], ["open", "—", "Aberturas hoje"]].map(([k, v, t]) => `<div class="stat">${ic(k, 23)}<b>${v}</b>${t}</div>`).join("")}</div>
${missing.length ? hint("Falta " + missing.join(", ") + ".", "warn", "warn") : ""}
<div style="margin:18px 0 8px">${btn(S.busy === "find" ? spinner() + "Procurando…" : ic("refresh", 19) + "Atualizar leitura", "find", "", "secondary", !!S.busy)}</div>${problem()}
<p class="center sub">O sensor dorme para poupar bateria. Segure o botão dele por 5 segundos antes de atualizar.</p>
${head("Histórico", btn("Ver " + ic("next", 14), "go", HIST))}${group(l.event ? item("clock", "Último evento", esc(l.event)) : item("clock", soon, "O sensor ainda não guarda as aberturas"))}`);
  },
  [HIST]() {
    return wrap(bar("Histórico da porta"), `${tabs(["Hoje", "7 dias", "30 dias"], -1, "go", [0, 1, 2])}<div class="card center" style="padding:36px 16px"><div style="display:inline-flex">${sym("clock")}</div><h3 style="margin:12px 0 6px">${soon}</h3><p>O sensor ainda não guarda o histórico de aberturas. Ele vem numa próxima versão.</p></div>`);
  },
  [SETTINGS]() {
    const l = store.last, d = S.draft;
    return wrap(bar("Ajustes do sensor"), `${field("Nome do sensor", "sn", d.name, 'data-in="name"')}
<label class="label" for="room">Cômodo</label><select id="room" data-in="room">${store.rooms.map((r, i) => `<option value="${i}" ${i === d.room ? "selected" : ""}>${esc(r)}</option>`).join("")}</select>
${head("Ar-condicionado")}${group(item("air", airOk() ? airText() : "Escolher", "Desligado quando a porta fica aberta", "go", AIR, "sky"))}
${cfgHint()}${linked() ? hint((applies() ? "Ar-condicionado e automação podem ser trocados com o sensor dormindo." : "Para trocar o ar-condicionado ou a automação, segure o botão do sensor por 5 segundos.") + " " + (typeof (seenCloud() || {}).fw === "number" ? "Para o Wi-Fi, também é preciso o botão." : "Para Wi-Fi e firmware, também é preciso o botão.")) : ""}
${head("Conexão e bateria")}${group(item("wifi", "Wi-Fi", esc(l.ssid || "—") + " · sinal " + signal(l.rssi).toLowerCase(), "wifiScreen", "", "", "Trocar") +
  item("upload", "Firmware", "Atualizar pelo Wi-Fi", "go", UPDATE, "sky") + item("battery", "Bateria " + battery(), battery() === "—" ? "O sensor ainda não mede" : "Na última leitura"))}
${head("Avançado")}${group(item("bluetooth", "Senha do Bluetooth", "Só para um novo pareamento", "btInfo", "", "sky"))}
<div class="center">${btn("Remover sensor", "remove", "", "link bad")}</div>`, foot("Salvar ajustes", "saveSettings"));
  },
  [AIR]() {
    const c = cfg(), list = S.airs.slice();
    for (const di of knownAirs()) if (!list.some(a => a.di === di)) list.push(di === c.di ? {di, ip: c.ip, port: c.port} : {di});
    return wrap(bar("Ar-condicionado"), `<p>Qual ar-condicionado o sensor deve desligar? Ele continua achando o aparelho, mesmo se o endereço mudar.</p>
${list.map(a => `<div class="row" style="gap:6px">${option(esc(airName(a.di)), (!airSwap() ? "" : a.di === now().di ? "Desligado agora · " : a.di === wanted().di ? "Troca pendente · " : "") + esc(store.rooms[airRoom(a.di)]) + " · " + (a.ip ? esc(a.ip) + " · " : "") + "final " + esc(a.di.slice(-4)), a.di === c.di && airOk(), "air", a.di, !!S.busy)}${circle("edit", "Editar " + airName(a.di), "editAir", a.di)}</div>`).join("") || '<p class="center" style="padding:18px 0">Nenhum ar-condicionado ainda.</p>'}
${problem()}${cfgHint()}${hasKeys() ? "" : `<div class="card"><div class="spread"><h3>Chave de acesso</h3><span class="sub" style="color:var(--orange)">Falta enviar</span></div><p style="margin:5px 0">client.pem e client.key</p>${btn(ic("key", 17) + (S.busy === "keys" ? "Enviando…" : "Escolher arquivos"), "keys", "", "link", !!S.busy)}</div>`}
<div style="margin-top:14px">${btn(S.busy === "air" ? spinner() + "Procurando…" : ic("refresh") + "Procurar ar-condicionado", "scanAir", "", "secondary", !!S.busy)}</div>
<div style="margin-top:10px">${btn(S.busy === "test" ? spinner() + "Testando…" : ic("wifi") + "Testar conexão com o ar", "test", "", "secondary", !!S.busy || !airOk())}</div>
<p class="center sub" role="status" style="margin-top:8px">${esc(S.test || "O teste não liga nem desliga o aparelho.")}</p>`, foot("Pronto", "back"));
  },
  [AUTOS]() {
    const ok = airOk();
    return wrap(`<div class="top"><h1>Automações</h1>${circle("plus", "Criar automação", "soonNote", "", "solid")}</div>`, `<div class="row card" style="margin:0">${sym("moon", "sky")}${desc("Modo férias", soon)}<button type="button" class="switch" role="switch" aria-checked="false" aria-label="Modo férias" disabled><i></i></button></div>
${head("Minhas automações")}${paired() ? `<div class="card"><div class="spread">${btn("Porta aberta, desliga o ar " + ic("edit", 16), "edit", "", "grow", false, 'style="justify-content:flex-start;font-size:16px"')}<button type="button" class="switch" role="switch" aria-checked="${ok}" aria-label="Porta aberta, desliga o ar" disabled><i></i></button></div>
<div style="margin:8px 0"><div class="rule"><strong>SE</strong><span>${ruleText()}</span></div><div class="rule"><strong>ENTÃO</strong><span>Desligar · ${ok ? airText() : "escolha o ar-condicionado"}</span></div></div><div class="sub">${!ok ? "Falta escolher o ar-condicionado" : pendingCfg() ? (applies() ? "Aguardando o sensor" : "Pedido não aplicado pelo sensor") : "Ativa · guardada no sensor"}</div></div>${cfgHint()}` : group(item("door", "Adicione o sensor", "A regra fica guardada nele", "pairScreen"))}
${head("Modelos prontos")}${group(item("refresh", "Fechou, religa", soon) + item("battery", "Alerta de bateria fraca", soon, "", "", "orange"))}`, nav(AUTOS));
  },
  [EDIT]() {
    const d = S.draft;
    return wrap(bar("Editar automação"), `${head("Se acontecer")}${group(item("timer", "Porta aberta por " + fmt(d.wait_s), esc(store.sensor.name), "go", TRIGGER))}
${head("Condições")}${hint("Outras condições ainda não estão disponíveis.")}
${head("Quando vale")}${tabs(["Sempre", "Definir horário"], 0, "keep", [1])}
${head("Então")}${group(item("air", "Desligar", airOk() ? airText() : "Escolha o ar-condicionado", "go", ACTION, "sky"))}
${head("Se o ar não responder")}<div class="card"><div class="spread"><b>Tentativas</b>${counter("max_tries", d.max_tries)}</div><div class="spread" style="margin-top:12px"><b>Intervalo</b>${counter("retry_s", fmt(d.retry_s))}</div></div>
${linked() ? (applies() ? hint("Salve a qualquer hora. O sensor aplica na próxima vez que a porta abrir ou fechar.") : pendingCfg() ? "" : hint(pendingText(), "warn", "warn")) + cfgHint() : hint("O sensor precisa estar acordado para receber: segure o botão dele por 5 segundos.")}`, foot(S.busy === "save" ? spinner() + "Salvando…" : "Salvar automação", "saveRule"));
  },
  [TRIGGER]() {
    const t = (name, d = soon) => option(name, d, false, "keep", "", true);
    return wrap(bar("Escolher gatilho"), `${head("O que dispara a automação?")}${t("Porta abriu")}${t("Porta fechou")}${option("Porta aberta por um tempo", "Confere se a porta continua aberta", true, "keep", "")}
<div class="spread card"><b>Tempo</b>${counter("wait_s", fmt(S.draft.wait_s))}</div>
<div class="tabs">${[1, 3, 5, 10].map(n => btn(n + " min", "preset", n * 60, S.draft.wait_s === n * 60 ? "on" : "")).join("")}</div>${t("Bateria abaixo do limite")}${t("Horário fixo")}`, foot("Confirmar", "back"));
  },
  [ACTION]() {
    const t = name => option(name, soon, false, "keep", "", true);
    return wrap(bar("Escolher ação"), `${head("Ar-condicionado")}${group(item("air", airOk() ? airText() : "Escolher", "Toque para trocar", "go", AIR, "sky"))}
${head("O que fazer?")}${option("Desligar", "Quando o tempo com a porta aberta passar", true, "keep", "")}${t("Ligar")}${t("Mudar temperatura")}${t("Mudar modo")}${t("Avisar no celular")}`, foot("Confirmar", "back"));
  },
  [MORE]() {
    return wrap('<div class="top"><h1>Mais</h1></div>', `${group(item("clock", "Registro de ações", "Veja o que o Ecofy fez", "go", LOG) + item("air", "Ar-condicionado", "Nomes e cômodos", "go", AIR, "sky", "", !paired()) + item("home", "Cômodos", store.rooms.map(esc).join(", "), "roomsMenu"))}
${head("Aparência")}${tabs(["Claro", "Escuro", "Do celular"], store.theme, "theme")}
${head("Configurações")}${group(item("phone", "Transferir para outro celular", soon) + item("hub", "Conta Ecofy", "Ver a porta fora de casa", "go", ACCOUNT, "orange") + item("info", "Sobre o Ecofy", "Versão e ajuda", "about"))}`, nav(MORE));
  },
  [LOG]() {
    const l = store.last;
    return wrap(bar("Registro de ações"), `${l && l.event ? group(item("clock", "Último evento do sensor", esc(l.event) + " · lido " + ago(l.at))) : ""}<div class="card center" style="padding:36px 16px"><div style="display:inline-flex">${sym("clock")}</div><h3 style="margin:12px 0 6px">${soon}</h3><p>O sensor ainda não guarda o registro do que fez.</p></div>`);
  },
  [PAIR]() {
    const found = S.found.length > 0;
    return wrap(bar("Adicionar sensor"), `${progress(1)}<div class="center">${sensorArt()}<h2 style="font-size:24px;margin:12px 18px 10px">Segure o botão por 5 segundos</h2><p>Deixe o celular por perto. Quando o sensor aparecer, o app segue sozinho.</p></div>
<div style="margin-top:14px" role="status">${S.found.map(d => option("Sensor encontrado", esc(d.name) + " · Bluetooth", S.pick === d.addr, "pick", d.addr, !!S.busy)).join("") || group(item("bluetooth", "Procurando o sensor…", "Nenhum sensor por perto ainda", "", "", "sky"))}</div>`,
      `<footer>${problem()}${found ? btn(S.busy ? spinner() + "Pareando…" : "Continuar " + ic("arrow"), "pair", "", "primary", !!S.busy || !S.pick) : ""}<div class="center">${btn("Fazer depois", "later", "", "link", !!S.busy)}</div></footer>`);
  },
  [WIFI]() {
    const nets = S.nets || [], listed = nets.some(n => n.ssid === S.net);
    const sub = n => n.freq >= 3000 ? "5 GHz · incompatível" : "2,4 GHz · sinal " + signal(n.rssi).toLowerCase();
    // na primeira configuração, com a rede do celular já marcada, só falta a senha
    const short = S.firstSetup && !S.allNets && !!S.net;
    const list = short ? option(esc(S.net), S.net === S.phoneNet ? "A rede em que o celular está" : "Escolhida por você", true, "net", S.net)
      : `${nets.map(n => option(esc(n.ssid), sub(n), S.net === n.ssid, "net", n.ssid, n.freq >= 3000)).join("")}
${S.net && !listed ? option(esc(S.net), "Digitada por você ou em uso agora", true, "net", S.net) : ""}`;
    const search = `<div class="spread">${btn((S.busy === "nets" ? spinner() + "Procurando…" : ic("refresh", 16) + "Procurar de novo"), "scanNets", "", "link", !!S.busy)}${btn(ic("plus", 17) + "Digitar nome da rede", "typeNet")}</div>`;
    return wrap(bar("Wi-Fi da casa"), `${S.firstSetup ? progress(2) : ""}<h2>${short ? "Digite a senha do Wi-Fi" : "Escolha a rede Wi-Fi"}</h2>${short ? "" : '<p style="margin:8px 0 10px">O sensor usa redes de 2,4 GHz. Depois de configurado, ele se comunica pelo Wi-Fi.</p>'}
${list}
${short ? "" : search}
${S.netNote ? hint(esc(S.netNote), "warn", "warn") : ""}
${S.locationOff ? `<div style="margin-top:12px">${btn("Ligar a localização do celular", "openLocation", "", "secondary")}</div>` : ""}
<label class="label" for="pw">Senha do Wi-Fi</label><div class="password"><input id="pw" type="password" autocomplete="off" autocapitalize="off" spellcheck="false" maxlength="63" placeholder="Digite a senha">${btn(ic("eye"), "eye", "", "", false, 'aria-label="Mostrar ou ocultar senha"')}</div>
${short ? btn("Usar outra rede", "otherNet", "", "link", S.busy === "join") : ""}
${S.firstSetup ? "" : hint("Deixe a senha em branco para manter a atual.")}`, foot(S.busy === "join" ? spinner() + "Conectando…" : "Conectar", "sendWifi"));
  },
  [FINISH]() {
    const d = S.draft, list = S.airs, chosen = list.find(a => a.di === d.di);
    const unnamed = a => !store.names[a.di] && !store.seen[a.di];
    return wrap(bar("Quase pronto"), `${progress(3)}<h2>Qual ar-condicionado desligar?</h2>
${list.map(a => option(esc(airName(a.di)), "Encontrado na rede" + (unnamed(a) ? " · final " + esc(a.di.slice(-4)) : ""), d.di === a.di, "pickAir", a.di, !!S.busy)).join("") || `<p class="center" style="padding:18px 0">${S.busy === "air" ? "Procurando na rede…" : "Nenhum ar-condicionado encontrado ainda."}</p>`}
<div class="spread">${btn(S.busy === "air" ? spinner() + "Procurando…" : ic("refresh", 16) + "Procurar de novo", "scanAir", "", "link", !!S.busy)}${chosen ? btn(ic("edit", 15) + "Dar nome", "editAir", d.di, "link", !!S.busy) : ""}</div>
${hasKeys() ? "" : `<div class="card"><h3>Chave de acesso</h3><p style="margin:5px 0">Falta enviar client.pem e client.key</p>${btn(ic("key", 17) + (S.busy === "keys" ? "Enviando…" : "Escolher arquivos"), "keys", "", "link", !!S.busy)}</div>`}
${group(item("door", esc(d.name) + " · " + esc(store.rooms[d.room]), "Desliga após " + fmt(d.wait_s) + " com a porta aberta", "", "", "", btn(d.open ? "Pronto" : "Mudar", "details")))}
${d.open ? `${field("Nome do sensor", "ns", d.name, 'data-in="name"')}
${head("Cômodo", btn("+ Novo", "newRoom"))}${tabs(store.rooms, d.room, "pickRoom")}
<div class="spread card"><b>Tempo de espera</b>${counter("wait_s", fmt(d.wait_s))}</div>` : ""}`,
      foot(S.busy === "save" ? spinner() + "Salvando…" : S.busy === "link" ? spinner() + "Ligando à conta…" : "Concluir", "complete"));
  },
  [ACCOUNT]() {
    const me = Cloud.account();
    const how = `${head("Como funciona")}${hint("O sensor envia cada abertura ao Firebase. O app busca o último estado quando você abre.")}${hint("Com o app fechado não há aviso. O ar-condicionado continua sendo desligado pelo sensor, na rede de casa.", "warn", "warn")}`;
    if (!me) return wrap(bar("Conta Ecofy"), "");
    const c = seenCloud(), link = linked()
      ? item("door", esc(store.sensor.name), c ? `${doorWord(cloudDoor(c))} · aviso ${clock(c.seen_at)}` : "Ligado à conta. Aguardando o primeiro aviso")
      : paired() ? item("door", esc(store.sensor.name), "Ainda não ligado a esta conta") : item("door", "Nenhum sensor", "Adicione o sensor para ligar à conta", "pairScreen");
    return wrap(bar("Conta Ecofy"), `${group(item("check", esc(me.email), "Conta conectada") + link)}
${paired() && !linked() ? `${hint("Segure o botão do sensor por 5 segundos, espere uns 10 e toque em Ligar o sensor à conta.")}<div style="margin-top:12px">${btn(S.busy === "link" ? spinner() + "Ligando…" : "Ligar o sensor à conta", "link", "", "secondary", !!S.busy)}</div>` : ""}
${how}<div class="center">${btn("Sair da conta", "signOut", "", "link bad")}</div>`,
      (linked() && S.offline ? `<p class="center sub" role="status">${OFFLINE}</p>` : "") + problem());
  },
  [UPDATE]() {
    const d = !S.manual && seenCloud();
    if (d && typeof d.fw === "number") return updateScreen(d); // sensor que baixa a atualização sozinho
    const f = S.firm;
    return wrap(bar("Atualizar o sensor"), `<div class="center" style="margin:20px 0"><div style="display:inline-flex">${sym("upload", "sky")}</div><h2 style="margin:14px 0 8px">Atualização via Wi-Fi</h2><p>Envie a nova versão para o sensor sem usar cabos nem abrir a caixa.</p></div>
<div class="card"><div class="row">${sym("file")}${desc(f ? esc(f.name) : "Nenhum arquivo", f ? Math.ceil(f.size / 1024) + " KB" : "O arquivo de atualização termina em .rbl")}</div><div class="center">${btn(f ? "Escolher outro arquivo" : "Escolher arquivo", "firm", "", "link", !!S.busy)}</div></div>
${hint("Deixe o sensor quieto durante o envio. Ele reinicia sozinho e mantém seus ajustes.", "warn", "warn")}
${S.progress >= 0 ? `<div class="track up"><div style="width:${S.progress}%"></div></div>` : ""}`,
      foot(S.busy ? spinner() + (S.progress < 100 ? "Enviando " + Math.max(0, S.progress) + "%" : "Reiniciando o sensor…") : ic("upload") + "Enviar para o sensor", "send", "", !f));
  }
};

/* ---- atualização pela internet (sensor-porta/docs/atualizacao-pela-internet.md) ----
 * O app só deixa o pedido (update, update_id) em settings/<id>; o sensor vê ao acordar e diz em que pé
 * está em fw, fw_req e fw_state. */
const STALE_MS = 10 * 60000; // "baixando" sem notícia há mais que isto: o sensor dormiu sem terminar
const WHY = {
  rede: "A internet caiu durante o download", "envio incompleto": "O download não chegou inteiro",
  "falha na memoria": "O sensor não conseguiu gravar o arquivo", "falta de memoria": "Faltou memória no sensor",
  "assinatura nao confere": "O arquivo não passou na conferência de segurança",
  "versao diferente da pedida": "O arquivo publicado não é da versão pedida"
};
function updateScreen(d) {
  const w = linked() && store.cloud.ajustes || {}, asked = w.update > 0 && w.update_id > 0 ? w : null;
  const latest = S.latest, mine = asked && d.fw_req === asked.update_id ? d.fw_state : "";
  const head = (k, t, text, c = "sky") => `<div class="center" style="margin:28px 0 22px"><div style="display:inline-flex">${sym(k, c)}</div><h2 style="margin:14px 0 8px">${t}</h2><p>${text}</p></div>`;
  const card = (k, t, text) => `<div class="card"><div class="row">${sym(k)}${desc(t, text)}</div></div>`;
  const local = `<p class="center" style="margin-top:18px">${btn("Enviar um arquivo pela rede local", "manual")}</p>`;
  const screen = (body, f = "") => wrap(bar("Atualizar o sensor"), body, f);
  const done = head("check", "Sensor atualizado", `Ele está na versão ${d.fw}.`);
  if (asked && d.fw >= asked.update) return screen(done, foot("Pronto", "updateDone"));
  if (asked && mine === "failed") return screen(
    head("warn", "Não deu para atualizar", `O sensor tentou 3 vezes e continua na versão ${d.fw}, funcionando normalmente.`, "orange") +
    card("info", "Motivo", esc(WHY[d.fw_err] || d.fw_err || "Não informado")) +
    hint("Com pilha fraca, a tela avisa para trocar as pilhas e a atualização espera."), foot("Tentar de novo", "update"));
  if (asked && mine === "battery") return screen(
    head("battery", "Pilhas fracas", "Troque as pilhas do sensor. A atualização espera.", "orange"), foot("Cancelar atualização", "updateCancel"));
  if (asked && mine === "downloading" && Date.now() - d.seen_at < STALE_MS) return screen(
    head("refresh", "Atualizando o sensor", `Ele está baixando a versão ${asked.update}. Leva cerca de um minuto.`) +
    hint("Deixe a porta fechada. Se ela abrir, o sensor para e tenta de novo depois.", "warn", "warn"));
  if (asked) return screen(
    head("timer", "Esperando o sensor acordar", "Ele dorme para poupar pilha e o app não consegue acordá-lo.") +
    card("door", "Para começar agora", "Abra ou feche a porta, ou aperte o botão do sensor") +
    hint("Sem fazer nada, ele confere sozinho em até 12 horas, com a porta fechada. Pode sair desta tela."), foot("Cancelar atualização", "updateCancel"));
  if (!latest) return screen(head("refresh", "Procurando versão nova", `O sensor está na versão ${d.fw}.`) + local);
  if (latest.error) return screen(head("warn", "Não consegui ver se há versão nova", "Confira a internet do celular.", "orange") + local, foot("Tentar de novo", "latest"));
  if (latest.version > d.fw) return screen(
    head("upload", "Versão nova disponível", `Versão ${latest.version} · o sensor está na versão ${d.fw}`) +
    (latest.notes ? card("info", "O que muda", esc(latest.notes)) : "") +
    hint("O sensor baixa sozinho quando acordar. Os ajustes são mantidos.") + local, foot(ic("upload") + "Atualizar sensor", "update"));
  return screen(done + local, foot("Pronto", "back"));
}
// grava (ou apaga, com null) o pedido; a tela muda na hora, sem esperar o banco devolver
async function askUpdate(update, update_id) {
  await Cloud.settings(store.cloud.id, {update, update_id});
  const w = Object.assign({}, store.cloud.ajustes, {update, update_id});
  if (update === null) { delete w.update; delete w.update_id; }
  store.cloud.ajustes = w;
  persist();
}

/* ---- tela do sensor pelo Firebase: a hora fica sempre à vista, para um aviso antigo não parecer atual ---- */
function cloudSensor() {
  const c = seenCloud(), door = c ? cloudDoor(c) : "unknown";
  const off = c && c.air_off
    ? item("air", "Último desligamento", (c.air_off === "ok" ? "Ar desligado" : "Não consegui desligar o ar") + " · " + when(c.air_off_at), "", "", c.air_off === "ok" ? "sky" : "orange")
    : item("air", "Último desligamento", "Nenhum registrado", "", "", "sky");
  return wrap(bar(store.sensor.name, circle("settings", "Ajustes do sensor", "go", SETTINGS)), `<div class="hero" style="min-height:173px">${art(true, door === "open")}<div class="pill">Último aviso</div><h1 style="margin:15px 0 4px">${doorWord(door)}</h1><p>${c ? "Mudou " + when(c.door_at || c.seen_at) : "O sensor ainda não avisou"}</p></div>
<div class="card row" style="padding:15px 5px">${[["battery", battery(), "Bateria"], ["wifi", signal(store.last.rssi), "Wi-Fi"], ["open", "—", "Aberturas hoje"]].map(([k, v, t]) => `<div class="stat">${ic(k, 23)}<b>${v}</b>${t}</div>`).join("")}</div>
${group(off + (airOk() ? item("air", "Ar-condicionado", airText(), "go", AIR, "sky") : ""))}
${airOk() ? "" : hint("Falta escolher o ar-condicionado.", "warn", "warn")}
${cfgHint()}${problem()}<p class="center sub" role="status" style="margin-top:12px">${S.offline ? OFFLINE : (c ? "Último aviso do sensor: " + clock(c.seen_at) + ". " : "") + "A tela se atualiza sozinha."}</p>
${head("Histórico", btn("Ver " + ic("next", 14), "go", HIST))}${group(item("clock", soon, "O sensor ainda não guarda as aberturas"))}`);
}
// O Firebase avisa cada mudança enquanto o app está na tela (ValueEventListener). Não fala com o sensor.
const OFFLINE = "Sem conexão. Mostrando o último aviso guardado.";
let retryTimer, linkTimer, watching = null;
function watchCloud() {
  clearTimeout(retryTimer);
  const id = !hidden && linked() ? store.cloud.id : null;
  if (id !== watching) { // parou ou trocou de sensor: o aviso de conexão começa do zero
    watching = id;
    clearTimeout(linkTimer);
    S.offline = false;
  }
  Cloud.watch(id);
}
Native.on("cloud", ({id, data, denied}) => {
  if (!store.cloud || store.cloud.id !== id || !linked()) return;
  if (data) { store.cloud.data = data; persist(); }
  else if (denied) { Cloud.load().then(() => { if (!Cloud.account()) go(WELCOME); }).catch(() => {}); // a conta pode ter sido encerrada
    // sensor que ainda não gravou nada não tem dono no banco: as regras negam a leitura
    if (store.cloud.data && S.i === SENSOR) S.err = explain({code: "denied"});
    clearTimeout(retryTimer);
    retryTimer = setTimeout(watchCloud, App.retryPause);
  }
  if (data && (S.i === SENSOR || S.i === ACCOUNT) && !S.busy) S.err = "";
  if (!ask.cancel && !hidden) render();
});
// a biblioteca começa "desconectada" e reconecta sozinha: só avisa se demorar
Native.on("cloudSettings", ({id, data}) => {
  if (!store.cloud || store.cloud.id !== id || !linked()) return;
  store.cloud.ajustes = data; // o que está no banco: pode ter vindo de outro celular
  persist();
  if (!ask.cancel && !hidden) render();
});
Native.on("cloudLink", on => {
  clearTimeout(linkTimer);
  const show = v => { if (S.offline === v) return; S.offline = v; if (!ask.cancel && !hidden) render(); };
  if (on) show(false);
  else linkTimer = setTimeout(() => show(true), App.offlineAfter);
});
// Sensor acordado e conta aberta: diz a ele quem é o dono e anota na conta qual é o sensor.
async function claim() {
  const me = Cloud.account(), c = store.cloud;
  if (!me || !c || !S.cfg) return;
  if (c.owner !== me.uid) { await Sensor.config(S.ip, {owner: me.uid}); c.owner = me.uid; delete c.data; delete c.ajustes; persist(); }
  if (c.id && c.registered !== me.uid) { await Cloud.register(c.id); c.registered = me.uid; persist(); }
}
let claiming = Promise.resolve();
const claimLater = () => { claiming = claiming.then(claim).then(() => { if (!ask.cancel) render(); watchCloud(); Home.later(); }).catch(() => {}); }; // falhou: fica para a próxima conexão

/* ---- desenho e navegação ---- */
let shown = "", shownView = -1;
function render() {
  const html = VIEWS[S.i]();
  if (html === shown && shownView === S.i) return; // a consulta de 2 s não deve mexer na tela à toa
  const old = $("pw"), typed = old && old.value, type = old && old.type;
  const focus = document.activeElement && $("tela").contains(document.activeElement) ? document.activeElement.id : "";
  const scroll = shownView === S.i && document.querySelector(".scroll") ? document.querySelector(".scroll").scrollTop : 0;
  $("tela").innerHTML = shown = html;
  shownView = S.i;
  if (typed && $("pw")) { $("pw").value = typed; $("pw").type = type; }
  if (focus && $(focus)) $(focus).focus();
  document.querySelector(".scroll").scrollTop = scroll;
}
const EDITOR = [EDIT, TRIGGER, ACTION];
const ruleDraft = () => { const c = cfg(); return {wait_s: c.wait_s, retry_s: c.retry_s, max_tries: c.max_tries}; };
const PARENT = {[SENSOR]: HOME, [HIST]: SENSOR, [SETTINGS]: SENSOR, [AUTOS]: HOME, [TRIGGER]: EDIT, [ACTION]: EDIT, [MORE]: HOME,
                [LOG]: MORE, [ACCOUNT]: MORE, [UPDATE]: SETTINGS,
                [SIGNUP]: WELCOME, [LOGIN]: WELCOME, [RESET]: LOGIN};
let editFrom = AUTOS;
function go(i) {
  const from = S.i;
  if (from === PAIR && i !== PAIR) Native.call("bleScanStop").catch(() => {});
  if ((from === WIFI || from === SIGNUP || from === LOGIN) && $("pw")) $("pw").value = "";
  if (i === SETTINGS && from !== AIR) S.draft = Object.assign({}, store.sensor);
  if (i === EDIT && !EDITOR.includes(from) && from !== AIR) { editFrom = from; S.draft = ruleDraft(); }
  if (i === AIR && from !== AIR) S.airFrom = from;
  Object.assign(S, {i, err: "", busy: "", test: "", progress: -1, sent: false, manual: false});
  render();
  if (i === UPDATE) ACTIONS.latest();
  if (i === SENSOR) poll();
  watchCloud();
  if (i === AIR && !S.airs.length) ACTIONS.scanAir();
}
let toastTimer;
function toast(msg) {
  $("aviso").innerHTML = `<div class="toast" role="status">${esc(msg)}</div>`;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { $("aviso").innerHTML = ""; }, 3500);
}
// Janelinha. Devolve null se a pessoa desistir; senão o texto digitado (ou {text, room} quando pede o cômodo).
function ask({title, text = "", value = "", ok = "Pronto", cancel = "Cancelar", password = false, max = 40, input = true, room = null, rows = ""}) {
  return new Promise(done => {
    $("folha").innerHTML = `<div class="veil"><form class="sheet" role="dialog" aria-modal="true" aria-label="${esc(title)}"><h2>${esc(title)}</h2>${text ? `<p>${esc(text)}</p>` : ""}${rows}
${input ? `<input id="resp" aria-label="${esc(title)}" autocomplete="off" autocapitalize="${password ? "off" : "sentences"}" type="${password ? "password" : "text"}" maxlength="${max}" value="${esc(value)}">` : ""}
${room === null ? "" : `<select id="resproom" aria-label="Cômodo">${store.rooms.map((r, i) => `<option value="${i}" ${i === room ? "selected" : ""}>${esc(r)}</option>`).join("")}</select>`}
${ok ? `<button class="primary" type="submit">${esc(ok)}</button>` : ""}<button class="link" type="button" id="nao">${esc(cancel)}</button></form></div>`;
    const end = v => { $("folha").innerHTML = ""; ask.cancel = null; done(v); };
    ask.cancel = () => end(null);
    $("nao").onclick = ask.cancel;
    $("folha").querySelector("form").onsubmit = e => {
      e.preventDefault();
      const t = input ? $("resp").value.trim() : "";
      end(room === null ? t : {text: t, room: +$("resproom").value});
    };
    if ($("resp")) $("resp").focus();
  });
}
const notice = (title, text) => ask({title, text, input: false, ok: "", cancel: "Entendi"});
const MSG = {
  no_wifi: "Conecte o celular ao Wi-Fi de casa e tente de novo.",
  not_found: "Não achei o sensor. Segure o botão dele por 5 segundos, espere uns 10 e confira se o celular está no mesmo Wi-Fi.",
  permission: "O app precisa dessa permissão para continuar. Você pode liberar nas configurações do Android.",
  bt_off: "Ligue o Bluetooth do celular e tente de novo.",
  location_off: "A permissão está certa, mas a localização do celular está desligada. Sem ela, o Android não mostra as redes.",
  wifi_permission: "Sem a permissão de localização, o Android não mostra as redes. Digite o nome da rede ou libere nas configurações do Android.",
  location_exact: "O Android só lista as redes com a localização Exata. Toque em Procurar de novo e escolha Exata, ou digite o nome da rede.",
  closed: "O sensor encerrou o Bluetooth. Segure o botão dele por 5 segundos e pareie de novo.",
  timeout: "O sensor não respondeu. Chegue mais perto e segure o botão dele por 5 segundos.",
  connect: "Não consegui falar com o sensor. Ele pode estar dormindo: segure o botão dele por 5 segundos e tente de novo.",
  no_cloud: "Este sensor ainda não envia para a nuvem. Atualize o firmware dele.",
  offline: "Sem internet. Tente de novo quando voltar.",
  cloud: "O Firebase não respondeu direito. Tente de novo.",
  denied: "Esta conta não pode ver o sensor. Ligue o sensor à conta de novo.",
  settings_denied: "A conta recusou o ajuste. Nada mudou no sensor.",
  signed_out: "Entre na sua conta de novo.",
  "auth:ERROR_EMAIL_ALREADY_IN_USE": "Já existe uma conta com este e-mail. Toque em Entrar ou use Continuar com Google.",
  "auth:ERROR_INVALID_CREDENTIAL": "E-mail ou senha errados. Se a conta é do Google, use Continuar com Google.",
  "auth:ERROR_WRONG_PASSWORD": "E-mail ou senha errados.",
  "auth:ERROR_USER_NOT_FOUND": "E-mail ou senha errados.",
  "auth:ERROR_INVALID_EMAIL": "Digite um e-mail válido.",
  "auth:ERROR_WEAK_PASSWORD": "A senha precisa de 6 caracteres ou mais.",
  "auth:ERROR_OPERATION_NOT_ALLOWED": "Este jeito de entrar ainda não está ligado no Firebase.",
  google_none: "Não há conta Google neste celular. Adicione uma nas configurações do Android ou entre com e-mail.",
  google: "Não consegui entrar com o Google. Tente de novo ou entre com e-mail.",
  "auth:TOO_MANY_ATTEMPTS_TRY_LATER": "Muitas tentativas. Espere alguns minutos.",
  old_firmware: "Este sensor não informa os pinos do ímã. Atualize o firmware dele antes de configurar."
};
const explain = e => MSG[e.code] || (String(e.code).startsWith("auth:") ? "A conta recusou o pedido (" + e.code.slice(5) + ")."
  : e.code === "no_id" ? "O sensor ainda não conseguiu falar com o Firebase" + (e.detail ? " (" + e.detail + ")" : "") + ". Tente de novo."
  : e.code === "http" ? "O sensor recusou o pedido (" + e.status + (e.why ? ": " + e.why : "") + ")." : "Algo deu errado: " + (e.code || e.message));
// Roda uma ação longa mostrando o estado; se a pessoa saiu da tela, não mexe nela.
async function run(busy, fn) {
  const at = S.i;
  S.busy = busy; S.err = ""; render();
  try { await fn(() => S.i === at); }
  catch (e) { if (S.i === at) S.err = explain(e); }
  if (S.i === at) { S.busy = ""; render(); }
}

/* ---- conta ---- */
const badMail = () => /.+@.+\..+/.test(S.mail.trim()) ? "" : "Digite um e-mail válido.";
function enter(how) {
  const pass = $("pw").value;
  S.err = badMail() || (pass.length < 6 ? "A senha precisa de 6 caracteres ou mais." : "");
  if (S.err) return render();
  run(how, async still => {
    await Cloud[how](S.mail.trim(), pass);
    if (still()) await entered();
  });
}
async function entered() {
  S.linkMail = "";
  if ($("pw")) $("pw").value = "";
  claimLater(); // se o sensor está acordado, já fica sabendo quem é o dono
  // quem já tem o sensor neste celular ou na conta vai para a Casa; conta sem sensor segue para a configuração
  const had = paired();
  go(HOME);
  if (had) peek();
  if (await openAccount() === "none" && !had && S.i === HOME) await ACTIONS.pairScreen();
}
// Junta o celular com a conta: num celular novo traz o sensor, nos outros leva o que falta.
async function openAccount() {
  if (!Cloud.account() || [PAIR, WIFI, FINISH].includes(S.i)) return ""; // no meio da configuração não troca nada
  if (!paired()) { S.account = "loading"; if (S.i === HOME) render(); }
  const r = await Home.sync();
  S.account = r === "failed" ? "failed" : "";
  watchCloud();
  if (!ask.cancel && !hidden) render();
  return r;
}
// Liga o sensor acordado à conta: manda o dono, espera a identidade dele na nuvem e anota na conta.
async function linkSensor(still) {
  await connect();
  if (!S.live.cloud) throw {code: "no_cloud"};
  await claiming;
  await claim();
  for (let k = 0; k < 30 && still() && !(store.cloud.id && store.cloud.registered); k++) { // a identidade nasce no primeiro envio
    await sleep(App.cloudPause);
    reading(await Sensor.state(S.ip));
    await claim();
  }
  if (!store.cloud.id) throw {code: "no_id", detail: store.cloud.err};
}

/* ---- Wi-Fi: sensor já configurado ---- */
function remember() {
  const l = S.live, c = S.cfg;
  store.last = Object.assign({ip: S.ip, at: liveAt, door: l.door, door_s: l.door_s, ssid: l.wifi.ssid, rssi: l.wifi.rssi,
    battery_pct: typeof l.battery_pct === "number" ? l.battery_pct : -1, event: l.last || ""}, c);
  persist();
}
function reading(state) {
  S.live = state; liveAt = Date.now(); misses = 0;
  const k = state.cloud; // firmware sem nuvem não manda o campo
  if (!k) delete store.cloud;
  else {
    const old = store.cloud && store.cloud.id === k.id && store.cloud.owner === k.owner ? store.cloud : {};
    store.cloud = Object.assign(old, {id: k.id, owner: k.owner, err: k.err});
  }
  remember();
}
function adopt(ip, state) {
  Object.assign(S, {ip, wrong: "", cfg: Object.fromEntries(CFG_KEYS.map(k => [k, state.cfg[k]]))});
  reading(state);
  syncNames();
  claimLater();
}
// Fala com o sensor acordado: confere o último endereço e, se precisar, procura na rede.
async function connect() {
  const ip = S.ip || (store.last && store.last.ip) || "";
  const r = await Sensor.find(ip);
  if (S.ip !== r.ip || !S.cfg) adopt(r.ip, r.state);
  else { reading(r.state); claimLater(); }
}
async function sendCfg(next) {
  await connect();
  await Sensor.config(S.ip, next);
  S.cfg = next;
  remember();
}
// Grava os ajustes. Ligado à conta, vai para o Firebase e não acorda nem segura o sensor; se ele já está
// conectado (ou na primeira configuração), vai também direto. Devolve o aviso a mostrar.
async function saveCfg(patch) {
  if (!linked()) { // sem conta: só a conexão direta
    await connect();
    await sendCfg(Object.assign({}, cfg(), patch));
    return "";
  }
  const next = Object.assign({}, cfg(), patch), was = wanted(), before = store.cloud.ajustes || null;
  const values = {version: Math.max(Math.floor(Date.now() / 1000), was ? was.version + 1 : 0)};
  for (const k of CLOUD_KEYS) if (next[k]) values[k] = next[k];
  // o endereço vai junto para o sensor mandar direto; só procura se o ar tiver mudado de lugar
  const at = store.addr[next.di] || (next.ip && next.di === cfg().di ? {ip: next.ip, port: next.port} : null);
  if (at) Object.assign(next, at);
  values.ip = at ? at.ip : null; // null apaga o endereço de outro aparelho
  values.port = at ? at.port : null;
  let direct = false;
  // firmware que não lê a nuvem só muda direto: tenta sempre, caso o botão tenha sido segurado
  if (fresh() || S.i === FINISH || !applies()) {
    try { await sendCfg(next); direct = true; } catch (e) { /* dormiu: fica pela nuvem */ }
  }
  store.cloud.ajustes = Object.assign({}, before, values); // a escuta confirma; assim a tela já mostra o que foi pedido
  if (direct) store.cloud.feito = values.version;
  persist();
  try { await Cloud.settings(store.cloud.id, values); }
  catch (e) {
    if (e.code === "offline") { if (!direct) return "Sem internet. O ajuste segue quando a conexão voltar, com o app aberto."; }
    else {
      store.cloud.ajustes = before; persist();
      if (!direct) throw e.code === "denied" ? {code: "settings_denied"} : e;
    }
  }
  return direct ? "" : pendingCfg() ? "Pedido salvo, mas ainda não vale no sensor." : "Ajuste salvo.";
}
// Ao abrir o app com o sensor já acordado, já mostra o estado atual da porta.
async function peek() {
  const ip = !linked() && store.last && store.last.ip;
  for (let k = 0; ip && k < 3 && !hidden && !fresh() && (S.i === HOME || S.i === SENSOR); k++) {
    const l = await Sensor.state(ip).catch(() => null);
    if (l && l.door && l.cfg && !hidden) { adopt(ip, l); return render(); }
    await sleep(1500);
  }
}
let hidden = false, asking = false;
// Uma consulta de cada vez (o sensor atende um pedido por vez), só com a tela do sensor aberta: cada uma o mantém acordado.
async function poll() {
  if (asking || hidden || S.i !== SENSOR || S.busy || !S.cfg || linked()) return; // ligado à conta: não segura o sensor acordado
  asking = true;
  const ip = S.ip, on = () => S.i === SENSOR && !S.busy && S.ip === ip;
  try {
    const l = await Sensor.state(ip);
    if (on()) reading(l);
  } catch (e) {
    if (on() && ++misses >= 6) S.cfg = S.live = null; // parou de responder: dormiu
  } finally { asking = false; }
  if (S.i === SENSOR) render();
}
setInterval(poll, 2000);
setInterval(() => { if (!hidden && !S.busy && (S.i === HOME || S.i === SENSOR)) render(); }, 5000); // "agora" e "há 3 min" envelhecem
// o sensor fecha o Bluetooth após 5 min sem conversa: não deixa cair enquanto a pessoa digita a senha
setInterval(() => { if (!hidden && S.i === WIFI && S.firstSetup && S.ble && !S.busy) S.ble.get().catch(() => {}); }, 60000);
async function waitOnLan(seconds, still, lastIp) {
  for (const end = Date.now() + seconds * 1000; Date.now() < end && still();) {
    try { return await Sensor.find(lastIp); } catch (e) { if (e.code === "no_wifi" || e.code === "permission") throw e; }
    await sleep(2000);
  }
  throw {code: "not_found"};
}

/* ---- ar-condicionado ---- */
async function findAirs() {
  const me = await Native.call("myIp").catch(() => ""); // o celular Samsung também responde à busca
  const all = (await Native.call("airs")).found.filter(a => a.ip !== me);
  // a busca é feita pelo celular e traz qualquer aparelho Samsung; só entra na lista quem declara ser ar-condicionado
  await Promise.all(all.map(async a => { a.kind = await Native.call("kind", {ip: a.ip}).catch(() => ""); }));
  S.airs = all.filter(a => a.kind === "oic.d.airconditioner");
  for (const a of S.airs) store.addr[a.di] = {ip: a.ip, port: a.port};
  persist();
  const silent = all.filter(a => !a.kind).length, saved = all.find(a => a.di === cfg().di);
  S.wrong = saved && saved.kind && !S.airs.includes(saved) ? saved.di : "";
  if (S.cfg) syncNames(); // os nomes estão no sensor; sem ele, valem os guardados no celular
  if (S.wrong) S.err = "O aparelho salvo no sensor não é um ar-condicionado. Escolha o certo na lista.";
  else if (silent) S.err = (silent > 1 ? silent + " aparelhos não confirmaram" : "Um aparelho não confirmou") + " ser ar-condicionado e ficou de fora. Procure de novo se faltar algum.";
}
// O sensor é a fonte dos nomes: lê os dele, junta os que ainda faltam gravar e guarda uma cópia no celular.
let naming = Promise.resolve();
function syncNames() {
  const ip = S.ip;
  return naming = naming.then(async () => {
    const mine = Object.assign({}, store.pending), names = Object.assign(await Sensor.names(ip), mine);
    if (Object.keys(mine).length) await Sensor.file(ip, "nomes.json", JSON.stringify(names));
    for (const di in mine) if (store.pending[di] === mine[di]) delete store.pending[di];
    store.names = Object.assign(names, store.pending);
    persist();
    if (!ask.cancel) render();
    return true;
  }).catch(() => false); // sem conexão: fica pendente até a próxima
}

/* ---- Bluetooth: primeira configuração ---- */
function dropBle() { const b = S.ble; S.ble = null; if (b) Native.call("bleClose").catch(() => {}); }
async function login(c) {
  for (const p of new Set([store.blePass, Proto.DEFAULT_PASS].filter(Boolean)))
    try { return await c.login(p); } catch (e) { if (e.code !== "auth") throw e; }
  for (let k = 0; k < 3; k++) { // o sensor encerra na 5ª senha errada
    const p = await ask({title: "Senha do sensor", text: "Este sensor já tem uma senha do Bluetooth.", password: true, max: 31});
    if (!p) throw {code: "closed"};
    try { const r = await c.login(p); store.blePass = p; persist(); return r; } catch (e) { if (e.code !== "auth") throw e; toast("Senha errada."); }
  }
  throw {code: "closed"};
}
function checkWifi(needPass) {
  const pass = $("pw").value;
  if (!S.net) return "Escolha uma rede.";
  if (Proto.utf8(S.net).length > 32) return "O nome da rede é grande demais.";
  const n = Proto.utf8(pass).length;
  if (n ? n < 8 || n > 63 : needPass) return "A senha do Wi-Fi tem de 8 a 63 caracteres.";
  return "";
}
const isOpen = ssid => (S.nets || []).some(n => n.ssid === ssid && n.open);
function startFinish() {
  S.firstSetup = false;
  S.draft = {open: false, name: store.sensor.name === "Sensor de porta" ? "Porta" : store.sensor.name, room: Math.min(store.sensor.room, store.rooms.length - 1),
             di: cfg().di, wait_s: cfg().wait_s};
  go(FINISH);
  ACTIONS.scanAir();
}
function addRoom(name) {
  if (!name) return -1;
  let i = store.rooms.findIndex(r => r.toLowerCase() === name.toLowerCase());
  if (i < 0) { i = store.rooms.push(name) - 1; persist(); }
  return i;
}

const ACTIONS = {
  go(v) { go(+v); },
  back() { App.back(); },
  keep() {},
  filter(v) { S.filter = +v; render(); },
  retryAccount() { openAccount(); },
  openSensor() { go(SENSOR); if (!fresh()) peek(); },
  signIn() { enter("signIn"); },
  signUp() { enter("signUp"); },
  google() {
    run("google", async still => {
      let link;
      try { link = await Cloud.google(); }
      catch (e) { if (e.code === "cancelled") return; throw e; }
      if (!still()) return;
      if (!link) return entered();
      S.mail = S.linkMail = link;
      go(LOGIN);
    });
  },
  reset() {
    S.err = badMail(); S.sent = false;
    if (S.err) return render();
    run("reset", async still => {
      await Cloud.reset(S.mail.trim());
      if (still()) S.sent = true;
    });
  },
  async signOut() {
    if (await ask({title: "Sair da conta?", text: "Este celular deixa de ver a porta fora de casa. O sensor continua funcionando.", input: false, ok: "Sair"}) === null) return;
    await Cloud.signOut();
    watchCloud();
    if (store.cloud) { delete store.cloud.data; delete store.cloud.ajustes; delete store.cloud.checked; delete store.cloud.registered; persist(); }
    S.mail = S.linkMail = S.account = "";
    go(WELCOME);
  },
  link() {
    run("link", async still => {
      await linkSensor(still);
      if (still()) toast("Sensor ligado à conta.");
    }).then(watchCloud);
  },
  soonNote() { notice("Ainda não disponível", "Por enquanto o sensor só tem a regra de desligar o ar-condicionado com a porta aberta."); },
  about() { notice("Ecofy", "Sensor de porta que desliga o ar-condicionado. Versão 0.20."); },
  btInfo() { notice("Senha do Bluetooth", "Só é pedida se este sensor já tiver uma senha. O app guarda a que foi digitada neste celular."); },
  async addMenu() {
    const choice = await ask({title: "Adicionar", input: false, ok: "", rows:
      group(item("door", "Sensor de porta", "Configurar pelo Bluetooth", "menuSensor") + item("air", "Ar-condicionado", "Buscar na rede Wi-Fi", "menuAir", "", "sky", "", !paired()))});
    return choice;
  },
  async menuSensor() {
    ask.cancel();
    if (paired() && await ask({title: "Trocar de sensor?", text: "O app controla um sensor por vez. Configurar outro substitui o atual neste celular.", input: false, ok: "Continuar"}) === null) return;
    ACTIONS.pairScreen();
  },
  menuAir() { ask.cancel(); go(AIR); },
  async roomsMenu() {
    const n = await ask({title: "Cômodos", text: store.rooms.join(", "), max: 24, ok: "Adicionar cômodo", cancel: "Fechar"});
    if (n) { addRoom(n); render(); }
  },
  theme(v) { store.theme = +v; persist(); applyTheme(); render(); },
  eye() { const p = $("pw"); p.type = p.type === "password" ? "text" : "password"; },
  find() {
    run("find", async still => {
      await connect();
      if (still() && S.i === HOME) go(SENSOR);
    });
  },
  step(v) { const [k, d] = v.split(":"), [a, b] = LIMITS[k]; S.draft[k] = Math.min(b, Math.max(a, S.draft[k] + +d)); render(); },
  preset(v) { S.draft.wait_s = +v; render(); },
  edit() { go(EDIT); },
  saveRule() {
    run("save", async still => {
      const note = await saveCfg(S.draft);
      if (still()) { go(AUTOS); toast(note || "Automação salva no sensor."); }
    });
  },
  saveSettings() {
    const name = S.draft.name.trim();
    if (!name) { S.err = "Informe o nome do sensor."; return render(); }
    store.sensor = {name, room: +S.draft.room};
    persist();
    go(SENSOR);
    toast("Ajustes salvos.");
  },
  async remove() {
    if (await ask({title: "Remover sensor?", text: (linked() ? "Sua conta esquece este sensor, em todos os celulares." : "O app esquece este sensor.") + " O sensor continua com a configuração dele e segue funcionando.", input: false, ok: "Remover"}) === null) return;
    if (linked()) store.removed = {uid: Cloud.account().uid, id: store.cloud.id};
    Home.forget();
    persist();
    Object.assign(S, {ip: "", cfg: null, live: null, airs: [], wrong: "", filter: 0});
    go(HOME);
  },
  air(di) {
    const found = S.airs.find(x => x.di === di);
    run("save", async still => {
      const note = await saveCfg(found ? {di, ip: found.ip, port: found.port} : {di, ip: "", port: 49154});
      S.wrong = ""; S.test = "";
      if (!still()) return;
      toast(note || "Ar-condicionado salvo no sensor.");
      if (!store.names[di] && !store.seen[di]) ACTIONS.editAir(di);
    });
  },
  scanAir() {
    run("air", async () => {
      await findAirs();
      if (!S.airs.length && !S.err) S.err = "Nenhum ar-condicionado respondeu na rede.";
      if (S.i === FINISH && S.airs.length === 1 && !S.airs.some(a => a.di === S.draft.di)) S.draft.di = S.airs[0].di;
    });
  },
  async editAir(di) {
    const r = await ask({title: "Nome do ar-condicionado", text: `Aparelho de final ${di.slice(-4)}. O nome fica gravado no sensor.`,
                         value: store.names[di] || store.seen[di] || "", max: 24, room: airRoom(di)});
    if (!r) return render();
    store.airRoom[di] = r.room;
    persist();
    if (!r.text) return render();
    const twin = Object.keys(store.names).find(k => k !== di && store.names[k].toLowerCase() === r.text.toLowerCase());
    if (twin) { render(); return toast(`"${r.text}" já é o nome do aparelho de final ${twin.slice(-4)}. Use outro.`); }
    if (store.names[di] === r.text) return render();
    store.names[di] = store.pending[di] = r.text; persist(); render();
    if (!S.cfg || !await syncNames()) toast("Nome guardado só no celular. Gravo no sensor na próxima conexão.");
  },
  keys() {
    run("keys", async () => {
      const f = await Native.call("pickText", {max: 4000});
      if (!f.length) return;
      const pem = f.find(x => /-----BEGIN CERTIFICATE-----/.test(x.text)), key = f.find(x => /-----BEGIN [A-Z ]*PRIVATE KEY-----/.test(x.text));
      if (!pem || !key) { S.err = "Escolha os dois arquivos juntos: client.pem e client.key."; return; }
      await connect();
      await Sensor.file(S.ip, "client.pem", pem.text);
      await Sensor.file(S.ip, "client.key", key.text);
      reading(await Sensor.state(S.ip));
      if (!hasKeys()) S.err = "O sensor não guardou os arquivos. Tente de novo.";
      else toast("Chave de acesso enviada.");
    });
  },
  test() {
    S.test = "";
    run("test", async still => {
      await connect();
      await Sensor.testAir(S.ip); // o sensor testa o ar que está guardado nele
      for (let k = 0; k < 25 && still(); k++) {
        await sleep(1500);
        const t = (await Sensor.state(S.ip)).test;
        if (t.state !== "done") continue;
        S.test = /di diferente/.test(t.text) ? "Quem respondeu foi outro aparelho. Procure de novo e escolha o certo."
          : /ar ligado/.test(t.text) ? "O ar respondeu. Está ligado." : /ar desligado/.test(t.text) ? "O ar respondeu. Está desligado." : "Não deu certo: " + t.text;
        return;
      }
      if (still()) S.err = "O teste demorou demais. Tente de novo.";
    });
  },
  /* primeira configuração */
  async pairScreen() {
    dropBle();
    clearTimeout(pairTimer);
    Object.assign(S, {found: [], pick: null, firstSetup: true, autoTried: false});
    go(PAIR);
    try { await Native.call("bleScan"); } catch (e) { if (S.i === PAIR) { S.err = explain(e); render(); } }
  },
  pick(v) { S.pick = v; S.autoTried = true; render(); },
  later() { dropBle(); go(HOME); },
  pair() {
    clearTimeout(pairTimer);
    S.autoTried = true;
    run("pair", async still => {
      await Native.call("bleScanStop");
      const c = new Proto.Client({write: b => Native.call("bleWrite", {hex: Proto.hex(b)})});
      S.ble = c;
      try {
        await Native.call("bleConnect", {addr: S.pick});
        await login(c);
        if (!still()) return dropBle();
        const pins = (await c.get()).pins;
        if (!still()) return dropBle();
        if (!pins || !(pins.door >= 0)) throw {code: "old_firmware"}; // ímã e botão vêm prontos no firmware
        S.net = ""; S.netNote = ""; S.allNets = false;
        go(WIFI);
        ACTIONS.scanNets();
      } catch (e) { dropBle(); Native.call("bleScan").catch(() => {}); throw e; }
    });
  },
  /* Wi-Fi */
  wifiScreen() {
    S.firstSetup = false;
    S.net = (store.last && store.last.ssid) || ""; S.netNote = "";
    go(WIFI);
    ACTIONS.scanNets();
  },
  net(v) { S.net = v; S.err = ""; render(); },
  scanNets() {
    run("nets", async still => {
      S.netNote = "";
      let list;
      try { list = await Native.call("wifiScan"); }
      catch (e) {
        S.locationOff = e.code === "location_off";
        if (still()) S.netNote = explain(e.code === "permission" ? {code: "wifi_permission"} : e);
        return;
      }
      S.locationOff = false;
      if (!still()) return;
      const best = {};
      for (const n of list) if (n.ssid && (!best[n.ssid] || (n.freq < 3000 && best[n.ssid].freq >= 3000) || ((n.freq < 3000) === (best[n.ssid].freq < 3000) && best[n.ssid].rssi < n.rssi))) best[n.ssid] = n;
      S.phoneNet = (list.find(n => n.current && n.ssid) || {}).ssid || "";
      const mine = n => n.ssid === S.phoneNet;
      S.nets = Object.values(best).sort((a, b) => (a.freq >= 3000) - (b.freq >= 3000) || mine(b) - mine(a) || b.rssi - a.rssi).slice(0, 12);
      if (!S.nets.length) S.netNote = "Nenhuma rede apareceu. Você pode digitar o nome.";
      if (S.firstSetup && !S.net && S.phoneNet) {
        if (best[S.phoneNet].freq < 3000) S.net = S.phoneNet;
        else S.netNote = "O celular está numa rede de 5 GHz. Escolha uma de 2,4 GHz.";
      }
    });
  },
  openLocation() { Native.call("openLocation").catch(e => toast(explain(e))); },
  otherNet() { S.allNets = true; render(); },
  async typeNet() { const n = await ask({title: "Nome da rede Wi-Fi", value: S.net, max: 32}); if (n) S.net = n; render(); },
  sendWifi() {
    const current = (store.last && store.last.ssid) || "";
    S.err = checkWifi(!isOpen(S.net) && (S.firstSetup || S.net !== current));
    if (S.err) return render();
    const pass = $("pw").value, ssid = S.net;
    run("join", async still => {
      if (S.firstSetup) {
        const c = S.ble;
        if (!c) throw {code: "closed"};
        await c.wifi(ssid, pass);
        await c.save(); // reinicia: o Bluetooth cai e o sensor entra no Wi-Fi
        dropBle();
      } else {
        if (ssid === current && !pass) return go(SETTINGS);
        await connect();
        await Sensor.wifi(S.ip, ssid, pass || (isOpen(ssid) ? "" : null));
      }
      await sleep(App.rebootPause);
      let r;
      try { r = await waitOnLan(75, still, ""); }
      catch (e) {
        if (e.code !== "not_found" || !still()) throw e;
        if (!S.firstSetup) { S.cfg = S.live = null; throw e; }
        await ACTIONS.pairScreen();
        S.autoTried = true; // o aviso fica na tela até a pessoa continuar
        S.err = "O sensor não apareceu no Wi-Fi. Confira a senha, veja se o celular está na mesma rede e pareie de novo.";
        return render();
      }
      if (!still()) return;
      adopt(r.ip, r.state);
      S.airs = [];
      if (S.firstSetup) startFinish();
      else { go(SETTINGS); toast("O sensor entrou na rede " + ssid + "."); }
    });
  },
  /* fim da configuração */
  details() { S.draft.open = !S.draft.open; render(); },
  pickRoom(v) { S.draft.room = +v; render(); },
  async newRoom() {
    const i = addRoom(await ask({title: "Novo cômodo", max: 24, ok: "Adicionar"}));
    if (i >= 0) S.draft.room = i;
    render();
  },
  pickAir(di) { S.draft.di = di; S.err = ""; render(); if (!store.names[di] && !store.seen[di]) ACTIONS.editAir(di); },
  complete() {
    const d = S.draft, name = d.name.trim(), a = S.airs.find(x => x.di === d.di);
    if (!name) { S.err = "Informe um nome para o sensor."; return render(); }
    if (d.di === S.wrong && d.di) { S.err = "Escolha um ar-condicionado antes de concluir."; return render(); }
    store.sensor = {name, room: d.room};
    if (d.di && store.airRoom[d.di] === undefined) store.airRoom[d.di] = d.room;
    persist();
    run("save", async still => {
      let note = await saveCfg(Object.assign({wait_s: d.wait_s}, a ? {di: a.di, ip: a.ip, port: a.port} : {}));
      // o sensor ainda está acordado: liga à conta agora, sem outro passo
      if (Cloud.account() && S.live && S.live.cloud && still()) {
        S.busy = "link"; render();
        try { await linkSensor(still); }
        catch (e) { note = "Sensor configurado, mas ainda não ligado à conta."; }
      }
      if (still()) { go(HOME); toast(note || "Sensor configurado."); }
    });
  },
  /* atualização */
  manual() { S.manual = true; render(); },
  latest() {
    S.latest = null; render();
    Cloud.latestFirmware().then(v => { S.latest = v; }, () => { S.latest = {error: true}; }).then(() => { if (S.i === UPDATE) render(); });
  },
  update() {
    const v = Math.max(S.latest && S.latest.version || 0, (store.cloud.ajustes || {}).update || 0);
    if (v) run("update", () => askUpdate(v, Math.floor(Date.now() / 1000)));
  },
  updateCancel() { run("update", () => askUpdate(null, null)); },
  updateDone() { run("update", async still => { await askUpdate(null, null); if (still()) go(SETTINGS); }); },
  firm() {
    run("pick", async () => {
      const f = await Native.call("pickFirmware");
      if (!f) return;
      if (f.magic !== "52424c00") { S.err = "Este não é um arquivo de atualização. Escolha o que termina em .rbl."; return; }
      if (f.size > MAX_RBL) { S.err = "Este arquivo é grande demais para o sensor."; return; }
      S.firm = f;
    });
  },
  send() {
    run("send", async still => {
      await connect();
      S.progress = 0;
      const r = await Native.call("sendFirmware", {ip: S.ip, path: "/api/ota"});
      if (r.status !== 200) throw {code: "http", status: r.status};
      S.progress = 100; render();
      await Sensor.http(S.ip, "POST", "/api/reboot", "").catch(() => {}); // pode reiniciar antes de responder
      await sleep(App.rebootPause);
      const n = await waitOnLan(120, still, S.ip);
      if (still()) { S.firm = null; adopt(n.ip, n.state); go(SENSOR); toast("O sensor voltou depois da atualização."); }
    });
  }
};

const dark = matchMedia("(prefers-color-scheme: dark)");
function applyTheme() {
  const on = store.theme === 1 || (store.theme === 2 && dark.matches);
  document.documentElement.classList.toggle("dark", on);
  Native.call("bars", {dark: on}).catch(() => {});
}
dark.addEventListener("change", applyTheme);

const App = {
  rebootPause: 6000, // os testes encurtam
  pairDelay: 3000, // tempo para aparecer um segundo sensor antes de seguir sozinho
  cloudPause: 2000,
  retryPause: 5000,
  offlineAfter: 4000,
  back() { // true = tratado aqui; false = o Android fecha o app
    if (ask.cancel) { ask.cancel(); return true; }
    if ([HOME, WELCOME, START].includes(S.i)) return false;
    if (["send", "join", "signIn", "signUp", "link"].includes(S.busy) || S.i === FINISH && S.busy === "save") { toast("Espere terminar."); return true; }
    if (S.i === PAIR) { dropBle(); go(HOME); }
    else if (S.i === WIFI) { if (S.firstSetup) ACTIONS.pairScreen().then(() => { S.autoTried = true; }); else go(SETTINGS); }
    else if (S.i === FINISH) go(HOME);
    else if (S.i === AIR) go(S.airFrom);
    else if (S.i === EDIT) go(editFrom);
    else go(PARENT[S.i] === undefined ? HOME : PARENT[S.i]);
    return true;
  },
  visible(on) {
    hidden = !on;
    if (!on) return watchCloud(); // segundo plano: desconecta
    render(); // o que estava na tela já pode estar velho
    openAccount(); // pode ter mudado em outro celular
    poll();
    peek();
    watchCloud(); // app aberto de novo: conecta e recebe o último estado
    if (S.locationOff && !S.busy && S.i === WIFI) ACTIONS.scanNets(); // voltou de ligar a localização
  }
};
let pairTimer;
Native.on("found", d => {
  if (S.i !== PAIR || S.found.some(x => x.addr === d.addr)) return;
  S.found.push(d);
  if (!S.pick) S.pick = d.addr;
  render();
  // um só sensor por perto: segue sozinho
  if (S.found.length === 1 && !S.autoTried) pairTimer = setTimeout(() => {
    if (S.i === PAIR && !S.busy && !S.autoTried && S.found.length === 1 && !ask.cancel && !hidden) ACTIONS.pair();
  }, App.pairDelay);
});
Native.on("data", h => { if (S.ble) S.ble.feed(Proto.unhex(h)); });
Native.on("closed", () => {
  const c = S.ble;
  if (!c) return;
  S.ble = null; c.closed();
  if (S.i === WIFI && S.firstSetup && !S.busy) { S.err = MSG.closed; render(); }
});
Native.on("progress", p => { S.progress = Math.min(99, p); if (S.i === UPDATE) render(); });
document.addEventListener("click", e => {
  const b = e.target.closest("[data-a]");
  if (b && !b.disabled) ACTIONS[b.dataset.a](b.dataset.v);
});
document.addEventListener("input", e => {
  const k = e.target.dataset.in;
  if (k === "mail") S.mail = e.target.value;
  else if (k && S.draft) S.draft[k] = k === "room" ? +e.target.value : e.target.value;
});
applyTheme();
render();
// só depois de saber a conta: com o sensor ligado a ela, o app não o consulta direto
Cloud.load().catch(() => {}).then(() => { go(Cloud.account() ? HOME : WELCOME); peek(); openAccount(); });
