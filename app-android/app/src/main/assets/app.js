"use strict";
const $ = id => document.getElementById(id);
const esc = s => String(s).replace(/[&<>"']/g, c => "&#" + c.charCodeAt(0) + ";");
const sleep = ms => new Promise(r => setTimeout(r, ms));
const fmt = s => s < 60 ? s + " s" : Math.floor(s / 60) + " min" + (s % 60 ? " " + s % 60 + " s" : "");
const HOME = 0, WAKE = 1, LIVE = 2, WAIT = 3, AIR = 4, WIFI = 5, UPDATE = 6, PAIR = 7, DOOR = 8, FIRST = 9;
const TITLES = ["", "Acordar o sensor", "", "Tempo de espera", "Ar-condicionado", "Wi-Fi do sensor", "Atualizar o sensor",
                "Primeira configuração", "Reconhecer a porta", "Wi-Fi da casa"];
const LIMITS = {wait_s: [30, 3600, 30], max_tries: [1, 10, 1], retry_s: [10, 600, 10]};
const NAMES = {wait_s: "tempo", max_tries: "tentativas", retry_s: "intervalo"};
const CFG_KEYS = ["di", "ip", "port", "wait_s", "retry_s", "max_tries"];
const MAX_RBL = 679936; // no BK7238, depois disso começa o LittleFS com os ajustes

// guardado no celular: último sensor, nomes dados aos ares, senha do Bluetooth
const store = JSON.parse(localStorage.getItem("echofi") || "{}");
store.names = store.names || {}; // dados pela pessoa: valem mais. Cópia do que está no sensor
store.pending = store.pending || (store.last ? Object.assign({}, store.names) : {}); // dados aqui e ainda não gravados no sensor
store.seen = store.seen || {};   // informados pelo próprio ar
const persist = () => localStorage.setItem("echofi", JSON.stringify(store));

const S = {i: HOME, busy: "", err: "", ip: "", live: null, cfg: null, wifi: null, airs: [], nets: null, net: "",
           found: [], pick: null, ble: null, door: null, button: null, firm: null, progress: -1, test: ""};
let misses = 0, liveAt = 0; // consultas seguidas sem resposta e hora da última leitura do sensor
const stale = () => !S.busy && Date.now() - liveAt > 7000; // leitura velha não vale como estado da porta

const btn = (html, act, cls = "primary", v = "", off = false) =>
  `<button class="${cls}" data-a="${act}" data-v="${esc(v)}" ${off ? "disabled" : ""}>${html}</button>`;
async function findAirs() {
  const me = await Native.call("myIp").catch(() => ""); // o celular Samsung também responde à busca
  const all = (await Sensor.scanAir(S.ip)).found.filter(a => a.ip !== me);
  // a busca do sensor traz qualquer aparelho Samsung; só entra na lista quem declara ser ar-condicionado
  await Promise.all(all.map(async a => { a.kind = await Native.call("kind", {ip: a.ip}).catch(() => ""); }));
  S.airs = all.filter(a => a.kind === "oic.d.airconditioner");
  const silent = all.filter(a => !a.kind).length, saved = all.find(a => a.di === S.cfg.di);
  S.wrong = saved && saved.kind && !S.airs.includes(saved) ? saved.di : "";
  learnNames(S.airs);
  if (S.wrong) S.err = "O aparelho salvo no sensor não é um ar-condicionado. Escolha o certo na lista.";
  else if (silent) S.err = (silent > 1 ? silent + " aparelhos não confirmaram" : "Um aparelho não confirmou") + " ser ar-condicionado e ficou de fora. Procure de novo se faltar algum.";
}
// nome que o próprio ar informou; genérico ou repetido não ajuda a distinguir
function learnNames(airs) {
  for (const a of airs) {
    if (a.name && !/^ar-condicionado$|air.?conditioner/i.test(a.name) && airs.filter(b => b.name === a.name).length === 1) store.seen[a.di] = a.name;
  }
  persist();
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
    if ((S.i === LIVE || S.i === AIR) && !ask.cancel) render();
    return true;
  }).catch(() => false); // sem conexão: fica pendente até a próxima
}
const airOk = () => !!S.cfg.di && S.cfg.di !== S.wrong; // S.wrong: alvo salvo que não é ar-condicionado (lavadora, por exemplo)
const airName = di => store.names[di] || store.seen[di] || "Ar-condicionado sem nome";
const spinner = (w = 18) => ic("refresh", w, "spin");
const problem = () => S.err ? `<p class="fine bad center" role="alert">${esc(S.err)}</p>` : "";
const steps = list => `<div class="steps" style="gap:20px">${list.map(([a, b], j) => `<div class="row"><div class="icon">${j + 1}</div><div><h3>${a}</h3><p>${b}</p></div></div>`).join("")}</div>`;
const choice = (on, act, v, i, title, sub) =>
  `<button class="row card choice ${on ? "selected" : ""}" aria-pressed="${on}" data-a="${act}" data-v="${esc(v)}">${icon(i)}<span>${esc(title)}<small>${esc(sub)}</small></span>${on ? ic("check", 22) : '<span class="circle"></span>'}</button>`;

function bar() {
  if (S.i === HOME) return `<div class="bar">${brand}${store.last ? `<span class="badge sleep">${ic("moon", 16)}Dormindo</span>` : ""}</div>`;
  if (S.i === LIVE) return `<div class="bar">${brand}<span class="badge" ${stale() ? 'style="background:#4a3422;color:#ffd090"' : ""}><i></i>${stale() ? (misses ? "Sem resposta" : "Lendo…") : "Conectado"}</span></div>`;
  return `<div class="bar"><button class="back" aria-label="Voltar" data-a="back">${ic("back")}</button><h2>${TITLES[S.i]}</h2><div style="width:44px"></div></div>`;
}

function stepper(key, text, big) {
  const [min, max, d] = LIMITS[key], v = S.cfg[key];
  const b = n => `<button class="round" aria-label="${n < 0 ? "Diminuir" : "Aumentar"} ${NAMES[key]}" data-a="step" data-v="${key}:${n * d}" ${v + n * d < min || v + n * d > max ? "disabled" : ""}>${ic(n < 0 ? "minus" : "plus")}</button>`;
  return `<div class="stepper">${b(-1)}<span style="${big ? "font-size:31px;letter-spacing:-1.5px" : ""}">${text}</span>${b(1)}</div>`;
}

function netList() {
  const nets = S.nets || [];
  return `${nets.map(n => choice(S.net === n.ssid, "net", n.ssid, "wifi", n.ssid, n.rssi > -65 ? "Sinal bom" : n.rssi > -78 ? "Sinal médio" : "Sinal fraco")).join("")}
${S.net && !nets.some(n => n.ssid === S.net) ? choice(true, "net", S.net, "wifi", S.net, "Digitada por você ou em uso agora") : ""}
<div class="between">${btn((S.busy === "nets" ? spinner(16) + "Procurando…" : ic("refresh", 16) + "Procurar de novo"), "scanNets", "link", "", !!S.busy)}${btn("Digitar o nome", "typeNet", "link")}</div>
${S.locationOff ? `<div style="margin-top:12px">${btn(ic("next", 18) + "Ligar a localização do celular", "openLocation", "secondary")}</div>` : ""}
<div style="margin-top:24px"><h3><label for="pw">Senha da rede</label></h3><div class="password"><input id="pw" type="password" autocomplete="off" autocapitalize="off" spellcheck="false" maxlength="63" placeholder="Digite a senha"><button aria-label="Mostrar ou ocultar senha" data-a="eye">${ic("eye")}</button></div></div>`;
}

const VIEWS = {
  [HOME]() {
    const l = store.last;
    return `<div class="art">${scene()}</div><div class="center"><h1>${l ? "Monitoramento ativo" : "Vamos começar"}</h1><p style="margin:11px 10px 30px">${l ? "O sensor dorme para poupar as pilhas e acorda quando a porta abre. Conecte para ver se ela está aberta ou fechada." : "Coloque o sensor na porta e configure uma vez. Depois ele trabalha sozinho."}</p></div>
${l ? `<div class="card"><div class="label" style="margin-bottom:14px">Regra automática</div><div class="row">${icon("air")}<div><p>Porta aberta por ${fmt(l.wait_s)}</p><h3 class="mint">Desligar: ${esc(l.di ? airName(l.di) : "nenhum ar escolhido")}</h3></div></div></div>` : ""}
<footer>${l ? `<p>${ic("clock", 16)} Última conexão: ${when(l.at)}</p>${btn("Conectar para ajustar " + ic("arrow"), "go", "primary", WAKE)}` : btn("Configurar o sensor " + ic("arrow"), "pairScreen") + btn("Já está configurado", "go", "link", WAKE)}</footer>`;
  },
  [WAKE]() {
    return `<div class="art">${pairing()}</div><div class="center" style="margin:6px 8px 24px"><h1>Hora de conectar</h1><p style="margin-top:9px">Para ajustar o sensor pelo celular, primeiro você precisa acordá-lo.</p></div>
${steps([["Segure o botão do sensor", "Conte 5 segundos e solte. O sensor fica acordado por cerca de 5 minutos."], ["Conecte-se ao Wi-Fi de casa", "O celular e o sensor precisam estar na mesma rede."], ["Procure o sensor", "Toque no botão abaixo para localizar o sensor na rede."]])}
<footer>${problem()}${btn(S.busy ? spinner() + "Procurando…" : ic("search") + "Procurar o sensor", "find", "primary", "", !!S.busy)}<div class="fine muted">Primeira vez aqui? ${btn("Configurar o sensor", "pairScreen", "link", "", !!S.busy)}</div></footer>`;
  },
  [LIVE]() {
    const old = stale(), l = old ? Object.assign({}, S.live, {door: "old"}) : S.live, c = S.cfg, open = l.door === "open", left = c.wait_s - l.door_s;
    const missing = [l.door === "unknown" && "reconhecer o ímã (Primeira configuração)", !airOk() && "escolher o ar", !(l.cert.pem && l.cert.key) && "enviar a chave de acesso do ar"].filter(Boolean);
    const rows = [["timer", "Tempo de espera", fmt(c.wait_s), WAIT], ["air", "Ar-condicionado", airOk() ? airName(c.di) : "Escolher", AIR], ["wifi", "Wi-Fi", S.wifi ? S.wifi.ssid : l.wifi.ssid, WIFI], ["upload", "Atualizar o sensor", "", UPDATE]];
    return `<div class="row" style="margin:21px 0 13px;gap:0"><div style="line-height:0${old ? ";opacity:.3" : ""}">${scene(open).replace(/width="\d+" height="\d+"/, 'width="184" height="184"')}</div><div><h3 style="color:${open ? "#ffca88" : "#6ff2cd"}">${open ? "Porta aberta" : l.door === "closed" ? "Porta fechada" : "Porta"}</h3><h1 style="margin:5px 0 9px;font-size:${open ? 30 : 24}px">${open ? fmt(l.door_s) : l.door === "closed" ? "Tudo certo" : "Sem leitura"}</h1><p>${open ? (left > 0 ? "O ar desliga após " + fmt(c.wait_s) + "." : "Tempo de espera atingido.") : l.door === "closed" ? "O ar só desliga com a porta aberta." : old ? (misses ? "O sensor não respondeu. Tentando de novo…" : "Lendo o sensor…") : "O ímã ainda não foi reconhecido."}</p><p class="fine" style="margin-top:6px">Última leitura: ${new Date(liveAt).toLocaleTimeString("pt-BR")}</p></div></div>
${open ? `<div class="track"><div style="width:${Math.min(100, 100 * l.door_s / c.wait_s)}%"></div></div>` : ""}
${missing.length ? `<div class="row warn" style="margin-top:18px;align-items:flex-start;gap:10px">${ic("warn")}<b>Falta ${missing.join(", ")}.</b></div>` : ""}
<div class="label" style="margin:28px 0 12px">Ajustes do sensor</div><div class="card settings">${rows.map(([k, t, v, to]) => btn(icon(k) + `<span>${t}</span><small>${esc(v)}</small>` + ic("next", 16), "go", "line", to)).join("")}</div>
${l.last ? `<p class="fine" style="margin-top:14px">Último evento: ${esc(l.last)}</p>` : ""}
<footer>${problem()}<p>${ic("refresh", 15)} O sensor reinicia ao salvar os ajustes.</p>${btn(S.busy ? spinner() + "Salvando…" : "Salvar no sensor", "save", "primary", "", !!S.busy)}</footer>`;
  },
  [WAIT]() {
    const v = S.cfg.wait_s, big = v > 600;
    return `<p class="intro">Por quanto tempo a porta pode ficar aberta antes de desligar o ar?</p>
<div style="position:relative;height:240px;display:grid;place-items:center"><svg width="238" height="238" viewBox="0 0 240 240" aria-hidden="true"><circle cx="120" cy="120" r="108" fill="#112533" stroke="#223b49" stroke-width="5"/><circle cx="120" cy="120" r="108" fill="none" stroke="#54e6c3" stroke-width="5" pathLength="100" stroke-dasharray="${Math.min(v / (big ? 36 : 6), 100)} 100" transform="rotate(-90 120 120)" stroke-linecap="round"/>${Array.from({length: 60}, (_, n) => `<path transform="rotate(${n * 6} 120 120)" d="M120 23v${n % 5 ? 5 : 10}" stroke="${n < v / (big ? 60 : 10) ? "#66e4c6" : "#415865"}" stroke-width="2"/>`).join("")}</svg>
<div style="position:absolute;width:100%">${stepper("wait_s", fmt(v), true)}</div></div>
<div style="margin-top:20px" class="presets">${[1, 3, 5, 10].map(n => btn(n + " min", "preset", v === n * 60 ? "on" : "", n * 60)).join("")}</div>
<h3>Se o ar não responder</h3><div class="card settings" style="margin-top:13px"><div class="line between">Tentativas ${stepper("max_tries", S.cfg.max_tries)}</div><div class="line between">Intervalo ${stepper("retry_s", fmt(S.cfg.retry_s))}</div></div>
<footer>${btn("Pronto", "go", "primary", LIVE)}</footer>`;
  },
  [AIR]() {
    const c = S.cfg, list = S.airs.slice(), keys = S.live.cert.pem && S.live.cert.key;
    if (airOk() && !list.some(a => a.di === c.di)) list.unshift({di: c.di, ip: c.ip, port: c.port});
    return `<div class="intro"><h2>Qual ar você quer desligar?</h2><p>O sensor continua achando o aparelho, mesmo se o endereço IP mudar.</p></div>
${list.map(a => choice(a.di === c.di, "air", a.di, "air", airName(a.di), (a.ip || "sem endereço") + " · final " + a.di.slice(-4))).join("") || '<p class="center" style="padding:14px 0">Nenhum ar escolhido ainda.</p>'}
<div class="between">${btn(S.busy === "air" ? spinner(16) + "Procurando…" : ic("refresh", 16) + "Procurar ar-condicionado", "scanAir", "link", "", !!S.busy)}${airOk() ? btn(ic("pen", 15) + "Dar nome", "nameAir", "link") : ""}</div>
${keys ? '<div style="height:18px"></div>' : `<div class="card" style="margin:18px 0 20px"><div class="between"><h3>Chave de acesso</h3><span class="fine warn">Falta enviar</span></div><p class="fine" style="margin:5px 0">client.pem e client.key</p>${btn(ic("key", 17) + (S.busy === "keys" ? "Enviando…" : "Escolher arquivos"), "keys", "link", "", !!S.busy)}</div>`}
${btn(S.busy === "test" ? spinner() + "Testando…" : ic("wifi") + "Testar conexão com o ar", "test", "secondary", "", !!S.busy || !airOk())}<p class="fine center" role="status" style="margin-top:10px">${esc(S.test || "O teste não liga nem desliga o aparelho.")}</p>
<footer>${problem()}${btn(airOk() && keys ? "Pronto" : "Terminar depois", "go", airOk() && keys ? "primary" : "secondary", LIVE)}</footer>`;
  },
  [WIFI]() {
    return `<div class="intro"><h2>Escolha a rede</h2><p>O sensor usa apenas redes de 2,4 GHz.</p></div>${netList()}<p class="fine">Deixe em branco para manter a senha atual.</p><footer>${problem()}${btn("Pronto", "wifiDone")}</footer>`;
  },
  [UPDATE]() {
    const f = S.firm;
    return `<div style="margin:30px auto 20px;background:radial-gradient(#235753,transparent 69%);padding:26px 80px"><div style="padding:22px;background:#1c4949;border:1px solid #367771;border-radius:30px;color:var(--mint)">${ic("upload", 52)}</div></div><div class="center"><h1>Atualização via Wi-Fi</h1><p style="margin:11px 8px 26px">Envie a nova versão para o sensor sem usar cabos nem abrir a caixa.</p></div>
<div class="card"><div class="row">${icon("file")}<div style="min-width:0"><b style="display:block;overflow:hidden;text-overflow:ellipsis;white-space:nowrap">${f ? esc(f.name) : "Nenhum arquivo"}</b><p class="fine">${f ? Math.ceil(f.size / 1024) + " KB" : "O arquivo de atualização termina em .rbl"}</p></div></div>${btn(f ? "Escolher outro arquivo" : "Escolher arquivo", "firm", "link", "", !!S.busy)}</div>
<div class="row warn" style="margin-top:24px;align-items:flex-start;gap:10px">${ic("warn")}<div><b>Deixe o sensor quieto durante o envio.</b><p style="margin-top:7px">Ele reinicia automaticamente e mantém seus ajustes.</p></div></div>
<footer>${problem()}${S.progress >= 0 ? `<div class="track up" style="width:100%"><div style="width:${S.progress}%"></div></div>` : ""}${btn(S.busy ? spinner() + (S.progress < 100 ? "Enviando " + Math.max(0, S.progress) + "%" : "Reiniciando o sensor…") : ic("upload") + "Enviar para o sensor", "send", "primary", "", !f || !!S.busy)}</footer>`;
  },
  [PAIR]() {
    return `<div class="art">${pairing()}</div><div class="center" style="margin:2px 6px 20px"><h1>Parear por Bluetooth</h1><p style="margin-top:9px">Só na primeira vez, para passar o Wi-Fi da casa ao sensor.</p></div>
${steps([["Segure o botão do sensor", "Conte 5 segundos e solte."], ["Espere uns 10 segundos", "O Bluetooth do sensor liga."], ["Deixe o celular por perto", "O sensor aparece logo abaixo. Se não aparecer, segure o botão de novo."]])}
<div style="margin-top:14px" role="status">${S.found.map(d => choice(S.pick === d.addr, "pick", d.addr, "bt", d.name, "Sensor encontrado")).join("") || `<div class="row card choice">${icon("bt")}<span>Procurando…<small>Nenhum sensor por perto ainda</small></span></div>`}</div>
<footer>${problem()}${btn(S.busy ? spinner() + "Pareando…" : ic("bt") + "Parear", "pair", "primary", "", !S.pick || !!S.busy)}</footer>`;
  },
  [DOOR]() {
    const stage = !S.door ? 0 : S.button === null ? 1 : 2;
    const line = (k, t, on, now) => `<div class="line">${icon(k)}<span>${t}</span><small class="${on ? "mint" : ""}">${on ? "Reconhecido" : now ? "Aguardando…" : stage === 2 ? "Pulado" : "Depois"}</small></div>`;
    return `<div class="art">${scene()}</div><div class="center" style="margin:0 6px 22px"><h1>${["Abra e feche a porta", "Aperte o botão do sensor", "Tudo reconhecido"][stage]}</h1><p style="margin-top:9px">${["Comece com a porta fechada. Abra e feche duas vezes, com calma, para o app achar o ímã.", "Aperte e solte duas vezes, com calma.", "Agora falta só o Wi-Fi da casa."][stage]}</p></div>
<div class="card settings">${line("door", "Ímã da porta", stage > 0, stage === 0)}${line("press", "Botão do sensor", stage === 2 && S.button >= 0, stage === 1)}</div>
<footer>${problem()}${stage < 2 ? `<div class="between" style="width:100%">${btn("Começar de novo", "findPins", "link")}${stage === 1 ? btn("Pular o botão", "skipButton", "link") : ""}</div>` : ""}${btn("Continuar " + ic("arrow"), "firstWifi", "primary", "", stage < 2)}</footer>`;
  },
  [FIRST]() {
    return `<div class="intro"><h2>Qual rede o sensor vai usar?</h2><p>O sensor usa apenas redes de 2,4 GHz.</p></div>${netList()}
<footer>${problem()}<p>${ic("bt", 15)} ${S.busy === "join" ? "Esperando o sensor entrar no Wi-Fi" : "Pareado com EchoFi-" + esc(S.id || "")}</p>${S.pinsKnown && !S.busy ? btn("Reconhecer o ímã de novo", "findPins", "link") : ""}${btn(S.busy === "join" ? spinner() + "Conectando…" : "Enviar e escolher o ar " + ic("arrow"), "sendWifi", "primary", "", !!S.busy)}</footer>`;
  }
};

function when(ms) {
  const d = new Date(ms), day = x => new Date(x).setHours(0, 0, 0, 0), n = Math.round((day(Date.now()) - day(ms)) / 864e5);
  return (n === 0 ? "hoje" : n === 1 ? "ontem" : d.toLocaleDateString("pt-BR")) + " às " + d.toLocaleTimeString("pt-BR", {hour: "2-digit", minute: "2-digit"});
}
function render() {
  const old = $("pw"), typed = old && old.value, type = old && old.type, focus = old && document.activeElement === old; // não perde a senha digitada
  $("tela").innerHTML = bar() + VIEWS[S.i]();
  if (typed && $("pw")) { $("pw").value = typed; $("pw").type = type; }
  if (focus && $("pw")) $("pw").focus();
}
function go(i) {
  if (S.i === PAIR && i !== PAIR) Native.call("bleScanStop").catch(() => {});
  if ((S.i === WIFI || S.i === FIRST) && $("pw")) $("pw").value = "";
  Object.assign(S, {i, err: "", busy: "", test: "", progress: -1});
  render();
  scrollTo(0, 0);
  if (i === LIVE) poll();
}
let toastTimer;
function toast(msg) {
  $("aviso").innerHTML = `<div class="toast" role="status">${esc(msg)}</div>`;
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { $("aviso").innerHTML = ""; }, 3500);
}
// Pergunta um texto; devolve null se a pessoa desistir.
function ask({title, text = "", value = "", ok = "Pronto", cancel = "Cancelar", password = false, max = 40}) {
  return new Promise(done => {
    $("folha").innerHTML = `<div class="veil"><form class="sheet" role="dialog" aria-modal="true" aria-label="${esc(title)}"><h2>${esc(title)}</h2>${text ? `<p>${esc(text)}</p>` : ""}<input id="resp" aria-label="${esc(title)}" autocomplete="off" autocapitalize="${password ? "off" : "words"}" type="${password ? "password" : "text"}" maxlength="${max}" value="${esc(value)}"><button class="primary" type="submit">${esc(ok)}</button><button class="link" type="button" id="nao">${esc(cancel)}</button></form></div>`;
    const end = v => { $("folha").innerHTML = ""; ask.cancel = null; done(v); };
    ask.cancel = () => end(null);
    $("nao").onclick = ask.cancel;
    $("folha").querySelector("form").onsubmit = e => { e.preventDefault(); end($("resp").value.trim()); };
    $("resp").focus();
  });
}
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
  connect: "Não consegui falar com o sensor. Ele pode ter dormido: segure o botão dele por 5 segundos."
};
const explain = e => MSG[e.code] || (e.code === "http" ? "O sensor recusou o pedido (" + e.status + ")." : "Algo deu errado: " + (e.code || e.message));
// Roda uma ação longa mostrando o estado; se a pessoa saiu da tela, não mexe nela.
async function run(busy, fn) {
  const at = S.i;
  S.busy = busy; S.err = ""; render();
  try { await fn(() => S.i === at); }
  catch (e) { if (S.i === at) S.err = explain(e); }
  if (S.i === at) { S.busy = ""; render(); }
}

/* ---- Wi-Fi: sensor já configurado ---- */
function remember() {
  store.last = {ip: S.ip, at: Date.now(), wait_s: S.cfg.wait_s, di: S.cfg.di};
  persist();
}
function adopt(ip, state) {
  Object.assign(S, {ip, live: state, wifi: null, wrong: "", cfg: Object.fromEntries(CFG_KEYS.map(k => [k, state.cfg[k]]))});
  liveAt = Date.now(); misses = 0;
  remember();
  syncNames();
}
// Ao abrir o app com o sensor já acordado, vai direto ao estado da porta, sem passar por "Conectar".
async function peek() {
  const ip = S.i === HOME && store.last && store.last.ip;
  for (let k = 0; ip && k < 3 && S.i === HOME && !hidden; k++) {
    const l = await Sensor.state(ip).catch(() => null);
    if (l && l.door && l.cfg && S.i === HOME && !hidden) { adopt(ip, l); return go(LIVE); }
    await sleep(1500);
  }
}
let hidden = false, asking = false;
// Uma consulta de cada vez (o sensor atende um pedido por vez), só com a tela aberta: cada uma mantém o sensor acordado.
async function poll() {
  if (asking || hidden || S.i !== LIVE || S.busy) return;
  asking = true;
  const ip = S.ip, on = () => S.i === LIVE && !S.busy && S.ip === ip;
  try {
    const l = await Sensor.state(ip);
    if (on()) { S.live = l; liveAt = Date.now(); misses = 0; }
  } catch (e) {
    if (on() && ++misses >= 6) { go(WAKE); S.err = MSG.connect; }
  } finally { asking = false; }
  if (S.i === LIVE || S.i === WAKE && S.err) render();
}
setInterval(poll, 2000);
// o sensor fecha o Bluetooth após 5 min sem conversa: não deixa cair enquanto a pessoa digita a senha
setInterval(() => { if (!hidden && S.i === FIRST && S.ble && !S.busy) S.ble.get().catch(() => {}); }, 60000);
async function waitOnLan(seconds, still, lastIp) {
  for (const end = Date.now() + seconds * 1000; Date.now() < end && still();) {
    try { return await Sensor.find(lastIp); } catch (e) { if (e.code === "no_wifi" || e.code === "permission") throw e; }
    await sleep(2000);
  }
  throw {code: "not_found"};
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
let watchRun = 0;
async function watchPins() {
  const me = ++watchRun, c = S.ble;
  const alive = () => me === watchRun && S.i === DOOR && S.ble === c;
  try {
    while (alive() && (!S.door || S.button === null)) {
      const forDoor = !S.door;
      let hit = null, pull = 1;
      for (; alive() && !hit && S.button === null; pull = 3 - pull) { // sem resultado em 25 s: tenta com a outra puxada
        const w = new Proto.PinWatcher(Object.assign({ignore: forDoor ? [] : [S.door.pin]}, App.pinTiming));
        let end = Date.now() + 25000;
        while (alive() && !hit && Date.now() < end && S.button === null) {
          const before = w.moves, r = await c.pins(pull);
          hit = w.add(r.mask, r.level, Date.now());
          if (w.moves > before) end = Math.max(end, Date.now() + 12000); // a pessoa está mexendo: não corta no meio
          await sleep(App.pinPause);
        }
        if (hit) break;
      }
      if (!alive() || !hit) return;
      if (forDoor) {
        // O ímã perto fecha o contato, que leva o pino para o lado contrário da puxada. Não depende de como a
        // porta estava no começo: quem começa com o ímã longe deixaria aberta e fechada trocadas.
        await c.cfg({door_pin: hit.pin, door_pull: pull, door_inv: pull === 2 ? 1 : 0});
        S.door = {pin: hit.pin};
      } else {
        await c.cfg({btn_pin: hit.pin});
        S.button = hit.pin;
      }
      if (alive()) render();
    }
  } catch (e) { if (alive()) { S.err = explain(e); render(); } }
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

const ACTIONS = {
  go(v) { go(+v); if (+v === WIFI) { S.net = S.wifi ? S.wifi.ssid : S.live.wifi.ssid; ACTIONS.scanNets(); } if (+v === AIR && !S.airs.length) ACTIONS.scanAir(); },
  back() { App.back(); },
  eye() { const p = $("pw"); p.type = p.type === "password" ? "text" : "password"; },
  find() { run("find", async still => { const r = await Sensor.find(store.last && store.last.ip); if (still()) { adopt(r.ip, r.state); go(LIVE); } }); },
  step(v) { const [k, d] = v.split(":"), [a, b] = LIMITS[k]; S.cfg[k] = Math.min(b, Math.max(a, S.cfg[k] + +d)); render(); },
  preset(v) { S.cfg.wait_s = +v; render(); },
  save() {
    if (S.cfg.di && !airOk()) { S.err = "Escolha um ar-condicionado antes de salvar."; return render(); }
    run("save", async still => {
      await Sensor.config(S.ip, S.cfg);
      remember();
      if (S.wifi) await Sensor.wifi(S.ip, S.wifi.ssid, S.wifi.pass);
      else await Sensor.restart(S.ip);
      if (still()) { go(HOME); toast("Ajustes salvos. O sensor está reiniciando."); }
    });
  },
  air(di) { const a = S.airs.find(x => x.di === di); if (a) Object.assign(S.cfg, {di: a.di, ip: a.ip, port: a.port}); S.test = ""; render(); if (!store.names[di] && !store.seen[di]) ACTIONS.nameAir(); },
  scanAir() { run("air", async () => { await findAirs(); if (!S.airs.length && !S.err) S.err = "Nenhum ar-condicionado respondeu na rede."; }); },
  async nameAir() {
    const di = S.cfg.di, n = await ask({title: "Dê um nome a este ar", text: `Aparelho de final ${di.slice(-4)}. Use, por exemplo, o cômodo onde ele fica. O nome fica gravado no sensor.`, value: store.names[di] || store.seen[di] || "", max: 24});
    if (!n) return render();
    const twin = Object.keys(store.names).find(k => k !== di && store.names[k].toLowerCase() === n.toLowerCase());
    if (twin) { render(); return toast(`"${n}" já é o nome do ar de final ${twin.slice(-4)}. Use outro.`); }
    store.names[di] = store.pending[di] = n; persist(); render();
    if (!await syncNames()) toast("Nome guardado só no celular. Gravo no sensor na próxima conexão.");
  },
  keys() {
    run("keys", async () => {
      const f = await Native.call("pickText", {max: 4000});
      if (!f.length) return;
      const pem = f.find(x => /-----BEGIN CERTIFICATE-----/.test(x.text)), key = f.find(x => /-----BEGIN [A-Z ]*PRIVATE KEY-----/.test(x.text));
      if (!pem || !key) { S.err = "Escolha os dois arquivos juntos: client.pem e client.key."; return; }
      await Sensor.file(S.ip, "client.pem", pem.text);
      await Sensor.file(S.ip, "client.key", key.text);
      S.live = await Sensor.state(S.ip);
      if (!(S.live.cert.pem && S.live.cert.key)) S.err = "O sensor não guardou os arquivos. Tente de novo.";
      else toast("Chave de acesso enviada.");
      if (!S.err && S.airs.some(a => !store.names[a.di] && !store.seen[a.di])) await findAirs().catch(() => {}); // com a chave, o sensor consegue ler os nomes
    });
  },
  test() {
    S.test = "";
    run("test", async still => {
      await Sensor.config(S.ip, S.cfg); // o sensor testa o ar que está guardado nele
      await Sensor.testAir(S.ip);
      for (let k = 0; k < 25 && still(); k++) {
        await sleep(1500);
        const t = (await Sensor.state(S.ip)).test;
        if (t.state !== "done") continue;
        S.test = /di diferente/.test(t.text) ? "Quem respondeu foi outro ar. Procure de novo e escolha o certo."
          : /ar ligado/.test(t.text) ? "O ar respondeu. Está ligado." : /ar desligado/.test(t.text) ? "O ar respondeu. Está desligado." : "Não deu certo: " + t.text;
        return;
      }
      if (still()) S.err = "O teste demorou demais. Tente de novo.";
    });
  },
  net(v) { S.net = v; S.err = ""; render(); },
  scanNets() {
    run("nets", async still => {
      const list = await Native.call("wifiScan").catch(e => {
        S.locationOff = e.code === "location_off";
        throw e.code === "permission" ? {code: "wifi_permission"} : e;
      });
      S.locationOff = false;
      if (!still()) return;
      const best = {};
      for (const n of list) if (n.ssid && n.freq < 3000 && (!best[n.ssid] || best[n.ssid].rssi < n.rssi)) best[n.ssid] = n;
      S.nets = Object.values(best).sort((a, b) => b.rssi - a.rssi).slice(0, 12);
      if (!S.nets.length) S.err = "Nenhuma rede de 2,4 GHz apareceu. Você pode digitar o nome.";
    });
  },
  openLocation() { Native.call("openLocation").catch(e => toast(explain(e))); },
  async typeNet() { const n = await ask({title: "Nome da rede Wi-Fi", value: S.net, max: 32}); if (n) S.net = n; render(); },
  wifiDone() {
    const changed = S.net !== S.live.wifi.ssid, pass = $("pw").value;
    S.err = checkWifi(changed && !isOpen(S.net));
    if (S.err) return render();
    S.wifi = changed || pass ? {ssid: S.net, pass: pass || (changed ? "" : null)} : null;
    go(LIVE);
  },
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
      S.progress = 0;
      const r = await Native.call("sendFirmware", {ip: S.ip, path: "/api/ota"});
      if (r.status !== 200) throw {code: "http", status: r.status};
      S.progress = 100; render();
      await Sensor.http(S.ip, "POST", "/api/reboot", "").catch(() => {}); // pode reiniciar antes de responder
      await sleep(App.rebootPause);
      const n = await waitOnLan(120, still, S.ip);
      if (still()) { S.firm = null; adopt(n.ip, n.state); go(LIVE); toast("O sensor voltou depois da atualização."); }
    });
  },
  async pairScreen() {
    dropBle();
    Object.assign(S, {found: [], pick: null});
    go(PAIR);
    try { await Native.call("bleScan"); } catch (e) { if (S.i === PAIR) { S.err = explain(e); render(); } }
  },
  pick(v) { S.pick = v; render(); },
  pair() {
    run("pair", async still => {
      await Native.call("bleScanStop");
      const c = new Proto.Client({write: b => Native.call("bleWrite", {hex: Proto.hex(b)})});
      S.ble = c;
      try {
        await Native.call("bleConnect", {addr: S.pick});
        const r = await login(c);
        S.id = r.id;
        if (r.isDefault) {
          const p = await ask({title: "Crie uma senha para o sensor", text: "De 4 a 31 letras ou números. Ela evita que outra pessoa por perto mude os ajustes.", ok: "Criar senha", cancel: "Depois", password: true, max: 31});
          if (p && /^[\x20-\x7e]{4,31}$/.test(p)) { await c.setPass(p); store.blePass = p; persist(); }
          else if (p) toast("Senha não criada: use de 4 a 31 letras sem acento ou números.");
        }
        if (!still()) return dropBle();
        const pins = (await c.get()).pins;
        if (!still()) return dropBle();
        S.pinsKnown = !!pins && pins.door >= 0; // o firmware já sai com os pinos: não precisa mexer na porta
        if (S.pinsKnown) ACTIONS.firstWifi();
        else ACTIONS.findPins();
      } catch (e) { dropBle(); Native.call("bleScan").catch(() => {}); throw e; }
    });
  },
  findPins() { Object.assign(S, {door: null, button: null}); go(DOOR); watchPins(); },
  skipButton() { S.button = -1; render(); },
  firstWifi() { S.net = ""; go(FIRST); ACTIONS.scanNets(); },
  sendWifi() {
    S.err = checkWifi(!isOpen(S.net));
    if (S.err) return render();
    run("join", async still => {
      const c = S.ble;
      if (!c) throw {code: "closed"};
      await c.wifi(S.net, $("pw").value);
      await c.save(); // reinicia: o Bluetooth cai e o sensor entra no Wi-Fi
      dropBle();
      await sleep(App.rebootPause);
      let r;
      try { r = await waitOnLan(75, still, ""); }
      catch (e) { if (e.code !== "not_found") throw e; if (still()) { await ACTIONS.pairScreen(); S.err = "O sensor não apareceu no Wi-Fi. Confira a senha, veja se o celular está na mesma rede e pareie de novo."; render(); } return; }
      if (!still()) return;
      adopt(r.ip, r.state);
      S.airs = [];
      ACTIONS.go(AIR);
    });
  }
};

const App = {
  pinTiming: {}, pinPause: 60, rebootPause: 6000, // os testes encurtam
  back() { // true = tratado aqui; false = o Android fecha o app
    if (ask.cancel) { ask.cancel(); return true; }
    if (S.i === HOME) return false;
    if (S.busy === "send" || S.busy === "join") { toast("Espere terminar."); return true; }
    if (S.i === PAIR) { dropBle(); go(store.last ? WAKE : HOME); }
    else if (S.i === DOOR) ACTIONS.pairScreen();
    else if (S.i === FIRST) { if (S.ble && !S.pinsKnown) go(DOOR); else ACTIONS.pairScreen(); }
    else if (S.i === WAKE || S.i === LIVE) go(HOME);
    else go(LIVE);
    return true;
  },
  visible(on) {
    hidden = !on;
    if (!on) return;
    if (S.i === LIVE) render(); // o que estava na tela já pode estar velho
    poll();
    peek();
    if (S.locationOff && !S.busy && (S.i === FIRST || S.i === WIFI)) ACTIONS.scanNets(); // voltou de ligar a localização
  }
};
Native.on("found", d => { if (S.i !== PAIR || S.found.some(x => x.addr === d.addr)) return; S.found.push(d); if (!S.pick) S.pick = d.addr; render(); });
Native.on("data", h => { if (S.ble) S.ble.feed(Proto.unhex(h)); });
Native.on("closed", () => {
  const c = S.ble;
  if (!c) return;
  S.ble = null; c.closed();
  if ((S.i === DOOR || S.i === FIRST) && !S.busy) { S.err = MSG.closed; render(); }
});
Native.on("progress", p => { S.progress = Math.min(99, p); if (S.i === UPDATE) render(); });
document.addEventListener("click", e => {
  const b = e.target.closest("[data-a]");
  if (b && !b.disabled) ACTIONS[b.dataset.a](b.dataset.v);
});
render();
peek();
