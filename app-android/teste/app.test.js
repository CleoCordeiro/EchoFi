// Percorre as telas de verdade num navegador, com a ponte do Android trocada pelo sensor simulado.
// node app.test.js [pasta-para-fotos]   (precisa de playwright e do host/ble_sim)
"use strict";
const {chromium} = require("playwright"), http = require("http"), fs = require("fs"), path = require("path"), assert = require("assert");
const {BleSim, SensorHttp} = require("./sensor_falso.js");
const {Firebase} = require("./firebase_falso.js");
const ASSETS = path.join(__dirname, "../app/src/main/assets"), FOTOS = process.argv[2];
const TYPE = {html: "text/html", js: "text/javascript", css: "text/css", woff2: "font/woff2"};

(async () => {
  const srv = http.createServer((q, r) => {
    const f = path.join(ASSETS, path.basename(q.url));
    if (!fs.existsSync(f)) return r.writeHead(404).end();
    r.writeHead(200, {"Content-Type": TYPE[f.split(".").pop()]}).end(fs.readFileSync(f));
  }).listen(0, "127.0.0.1");
  await new Promise(r => srv.on("listening", r));
  const browser = await chromium.launch(), errors = [];
  const page = await browser.newPage({viewport: {width: 384, height: 832}, deviceScaleFactor: FOTOS ? 2 : 1});
  page.setDefaultTimeout(8000);
  page.on("pageerror", e => errors.push(e.message));
  page.on("console", m => m.type() === "error" && errors.push(m.text()));

  const sensor = new SensorHttp(), fb = new Firebase((n, v) => event(n, v));
  let latest = null, sim = null, semRede, ima, onLan = false, calado = "", answers = {}, bleLog = "";
  const event = (n, v) => page.evaluate(([n, v]) => Native.event(n, v), [n, v]).catch(() => {});
  const HANDLERS = {
    bleScan() { setTimeout(() => event("found", {addr: "AA:BB", name: "Ecofy-SIM1", rssi: -50}), 100); return null; },
    bleScanStop: () => null,
    kind: ({ip}) => ip === "192.168.1.248" ? "oic.d.washer" : calado === ip ? "" : "oic.d.airconditioner",
    cloudAccount: () => fb.account,
    cloudEnter: a => fb.enter(a), cloudGoogle: () => fb.google(), cloudReset: a => fb.reset(a.email), cloudSignOut: () => fb.signOut(), cloudRegister: a => fb.register(a.sensor),
    cloudWatch: a => fb.watch(a.sensor),
    firmwareLatest: () => { if (!latest) throw "offline"; return latest; },
    cloudHome: () => fb.home(), cloudSave: a => fb.save(a.values),
    cloudSettings: a => fb.settings(a.sensor, a.values),
    airs: () => ({found: [ // a busca do celular: só di, endereço e porta
      {di: "225bf7d8-fa3e-d7e1-51a1-00b959ff9d22", ip: "192.168.1.106", port: 49154},
      {di: "00000000-0000-0000-0000-000000009d94", ip: "192.168.1.176", port: 49154}, // o próprio celular
      {di: "b8436cc3-0000-0000-0000-000000004b4a", ip: "192.168.1.248", port: 49154}, // lavadora
      {di: "e296de9c-34bf-e69a-6e16-e728c87fef44", ip: "192.168.1.124", port: 49154}]}),
    openLocation: () => null, bars: () => null, myIp: () => "192.168.1.176",
    bleConnect() { const s = sim = new BleSim(h => event("data", h), () => { bleLog += s.log; event("closed", null); }, "", ima); return null; },
    bleWrite({hex}) { sim.write(hex); return null; },
    bleClose() { if (sim) sim.close(); return null; },
    wifiScan: () => { if (semRede) throw semRede; return [{ssid: "minhaRede", rssi: -50, freq: 2437, open: false, current: true}, {ssid: "minhaRede", rssi: -70, freq: 2412, open: false, current: true},
                     {ssid: "Rede5G", rssi: -40, freq: 5180, open: false}, {ssid: '<img src=x onerror="alert(1)">', rssi: -80, freq: 2412, open: true}]; },
    find() { if (!onLan) throw "not_found"; return {ip: "192.168.1.52", state: sensor.state()}; },
    http: ({method, path, body}) => { if (!onLan) throw "connect"; return sensor.request(method, path, body); },
    pickText: () => answers.text, pickFirmware: () => answers.firm,
    sendFirmware({path}) { event("progress", 50); return sensor.request("POST", path, ""); }
  };
  await page.exposeFunction("ponte", (m, a) => { try { return {ok: true, v: HANDLERS[m](JSON.parse(a))}; } catch (e) { return {ok: false, v: String(e)}; } });
  await page.addInitScript(() => {
    window.Android = {call: (id, m, a) => { ponte(m, a).then(r => Native.reply(id, r.ok, r.v)); }};
  });
  const url = `http://127.0.0.1:${srv.address().port}/index.html`;
  await page.goto(url);
  // sem a espera pelo reinício do sensor
  const fast = () => page.evaluate(() => Object.assign(App, {rebootPause: 50, pairDelay: 300, cloudPause: 50}));
  await fast();
  let n = 0;
  const see = t => page.getByText(t).first().waitFor({timeout: 8000}), tap = async t => {
    const sheet = page.locator("#folha .veil");       // com a janelinha aberta, o toque é nela
    await (await sheet.count() ? sheet : page).getByRole("button", {name: t}).first().click();
  };
  const foto = async nome => {
    const over = await page.evaluate(() => document.documentElement.scrollWidth - innerWidth);
    assert.ok(over <= 0, nome + " passa da largura da tela");
    if (FOTOS) await page.screenshot({path: path.join(FOTOS, `${String(++n).padStart(2, "0")}-${nome}.png`), fullPage: true});
  };

  const back = () => page.evaluate(() => Native.back());
  const falta = async t => assert.equal(await page.getByText(t).count(), 0, "não devia mostrar: " + t);
  const corpo = () => page.locator("#tela").innerText();

  // primeira abertura: a conta vem primeiro, com o Google na frente
  await see("A porta ficou aberta?"); await foto("boas-vindas");
  assert.equal(await back(), false);
  await see("Continuar com Google");
  await tap("Continuar com Google"); // fechar a escolha de conta não é erro
  await see("A porta ficou aberta?"); assert.equal(await page.locator('[role="alert"]').count(), 0);
  for (const t of ["82%", "Porta da suíte", "Ar da suíte", "Vamos começar"]) await falta(t);

  // entrar, senha esquecida
  await tap("Já tenho conta"); await see("Esqueci a senha"); await foto("entrar");
  await tap("Entrar"); await see("Digite um e-mail válido.");
  await page.fill("#mail", "cleo@exemplo.com"); await page.fill("#pw", "123456"); await tap("Entrar"); await see("E-mail ou senha errados.");
  await tap("Esqueci a senha"); await see("Enviamos um link");
  assert.equal(await page.inputValue("#mail"), "cleo@exemplo.com");
  await tap("Enviar link"); await see("o link chega"); await foto("recuperar-senha");
  assert.deepEqual(fb.resets, ["cleo@exemplo.com"]);
  await back(); await see("Esqueci a senha"); assert.equal(await page.inputValue("#pw"), "");
  await back(); await see("A porta ficou aberta?");

  // criar conta leva direto ao sensor; um só por perto segue sozinho
  await tap("Criar conta com e-mail"); await page.fill("#mail", "cleo@exemplo.com"); await foto("criar-conta");
  await page.fill("#pw", "123"); await tap("Criar conta"); await see("6 caracteres ou mais");
  await page.fill("#pw", "segredo9");
  // firmware sem os pinos prontos: o app não pede para reconhecer ímã, avisa
  await tap("Criar conta"); await see("Etapa 1 de 3");
  await see("não informa os pinos");
  await see("Ecofy-SIM1"); await foto("parear");
  assert.ok(!JSON.stringify(await page.evaluate(() => Object.assign({}, localStorage))).includes("segredo9"), "a senha não é guardada");
  await tap("Fazer depois"); await see("Vamos começar"); await foto("casa-sem-sensor");

  // sensor com os pinos: segue sozinho até a senha do Wi-Fi, sem pedir senha do sensor
  ima = 8;
  await tap("Configurar o sensor"); await see("Digite a senha do Wi-Fi"); await see("A rede em que o celular está"); await foto("wifi-da-casa");
  await falta("Crie uma senha"); await falta("Rede5G");
  await tap("Usar outra rede"); await see("sinal bom"); await see("5 GHz · incompatível");
  assert.ok(await page.getByRole("button", {name: /Rede5G/}).isDisabled());
  assert.equal(await page.locator("img").count(), 0, "nome de rede não vira HTML");
  for (const [erro, aviso] of [["location_exact", "localização Exata"], ["permission", "Digite o nome da rede ou libere"]]) {
    semRede = erro; await tap("Procurar de novo"); await see(aviso);
  }
  semRede = "location_off"; await tap("Procurar de novo"); await see("A permissão está certa");
  semRede = null; await tap("Ligar a localização do celular");
  await page.evaluate(() => { Native.visible(false); Native.visible(true); });
  await page.getByText("Ligar a localização").waitFor({state: "detached"}); await see("sinal bom");
  await tap(/^minhaRede/); await tap("Conectar"); await see("8 a 63 caracteres");
  await page.fill("#pw", "senha12345");
  onLan = true;
  await tap("Conectar");

  // ar-condicionado; nome, cômodo e tempo ficam em "Mudar"
  await see("Quase pronto"); await see("final ef44");
  await falta("192.168.1.176"); // o celular não aparece como ar
  assert.match(bleLog, /SAVE ssid=minhaRede/);
  assert.ok(!/SENHA trocada/.test(bleLog));
  answers.text = [{name: "a", text: "-----BEGIN CERTIFICATE-----\nx"}];
  await tap("Escolher arquivos"); await see("Escolha os dois arquivos juntos");
  answers.text.push({name: "b", text: "-----BEGIN RSA PRIVATE KEY-----\ny"});
  await tap("Escolher arquivos"); await see("Chave de acesso enviada.");
  await tap(/final ef44/); await see("Nome do ar-condicionado"); await page.fill("#resp", "Escritório"); await tap("Pronto"); await see("Escritório");
  await falta("client.pem");
  await tap("Mudar"); await page.fill("#ns", "Porta do escritório");
  await tap("+ Novo"); await page.fill("#resp", "Escritório"); await tap("Adicionar");
  await tap(/final 9d22/); await see("Nome do ar-condicionado"); await foto("dar-nome");
  await page.fill("#resp", "Ar da suíte"); await tap("Pronto"); await see("Ar da suíte");
  await tap(/^Escritório Encontrado/); await tap("Aumentar tempo"); await foto("quase-pronto");
  await tap("Concluir"); await see("Minha casa"); await see("1 automação ativa"); await see("Porta do escritório"); await see("ainda não está ligado"); await foto("casa");
  assert.deepEqual([sensor.cfg.wait_s, sensor.cfg.di.slice(-4)], [210, "ef44"]);
  assert.ok(!sensor.log.some(l => l.includes("/air/scan")), "quem procura é o celular");
  assert.equal(JSON.parse(sensor.files["nomes.json"])["225bf7d8-fa3e-d7e1-51a1-00b959ff9d22"], "Ar da suíte");

  // tela do sensor: ao vivo; sem bateria no firmware, mostra traço
  await tap(/^Porta do escritório/); await see("Ao vivo"); await see("Aberta"); await see("—"); await foto("sensor-aberta");
  sensor.door = "closed"; await see("Fechada");
  const state = sensor.state;
  sensor.state = () => Object.assign(state.call(sensor), {battery_pct: 57, battery_mv: 2690});
  await see("57%"); await foto("sensor-fechada");
  onLan = false; await page.getByText("Última leitura").waitFor({timeout: 11000}); await foto("sensor-dormindo");
  await falta("Ao vivo");
  await tap("Atualizar leitura"); await see("Não achei o sensor"); onLan = true;
  await tap("Atualizar leitura"); await see("Ao vivo");

  // telas sem suporte do firmware dizem isso
  await tap("Ver"); await see("ainda não guarda o histórico"); await foto("historico"); await back();
  await back(); await tap("Automações"); await see("Ativa · guardada no sensor"); await foto("automacoes");
  assert.ok(await page.getByRole("switch", {name: "Modo férias"}).isDisabled());

  // a automação de verdade: tempo, tentativas e intervalo vão para o sensor, sem reiniciar
  await tap(/^Porta aberta, desliga o ar/); await see("Editar automação"); await foto("editar");
  await tap(/^Porta aberta por/); await tap("5 min"); await tap("Aumentar tempo");
  assert.ok(await page.getByRole("button", {name: /Horário fixo/}).isDisabled()); await foto("gatilho");
  await tap("Confirmar"); await see("5 min 30 s"); await tap("Aumentar tentativas"); await tap("Aumentar intervalo");
  await tap(/^Desligar/); await see("Avisar no celular"); await foto("acao"); await tap("Confirmar");
  await tap("Salvar automação"); await see("Automação salva no sensor.");
  assert.deepEqual([sensor.cfg.wait_s, sensor.cfg.max_tries, sensor.cfg.retry_s], [330, 4, 70]);
  assert.ok(!sensor.log.includes("POST /echofi/api/save"));

  await tap("Mais"); await see("Registro de ações"); await foto("mais");
  await tap("Escuro"); assert.ok(await page.evaluate(() => document.documentElement.classList.contains("dark"))); await foto("mais-escuro");
  await tap("Claro");
  await tap("Registro de ações"); await foto("registro"); await back();

  // ar-condicionado: teste, nome repetido, falha ao gravar o nome é refeita na conexão seguinte
  await tap(/^Ar-condicionado/); await see("final ef44"); await tap("Testar conexão"); await see("O ar respondeu. Está ligado."); await foto("ar");
  await tap(/^Editar Escritório/); await page.fill("#resp", "ar da SUÍTE"); await tap("Pronto"); await see("já é o nome do aparelho de final 9d22");
  const post = sensor.request; sensor.request = (m, u, b) => u.endsWith("nomes.json") && m === "POST" ? {status: 500, body: "{}"} : post.call(sensor, m, u, b);
  await tap(/^Editar Escritório/); await page.fill("#resp", "Meu escritório"); await tap("Pronto"); await see("Nome guardado só no celular");
  sensor.request = post; await page.reload(); await fast(); await see("leitura agora");
  for (let k = 0; k < 40 && !/Meu escritório/.test(sensor.files["nomes.json"]); k++) await new Promise(r => setTimeout(r, 100));
  assert.match(sensor.files["nomes.json"], /Meu escritório/);

  // a lavadora salva por engano é recusada, e quem não responde não entra na lista
  sensor.cfg = Object.assign({}, sensor.cfg, {di: "b8436cc3-0000-0000-0000-000000004b4a", ip: "192.168.1.248"});
  await page.reload(); await fast(); await see("leitura agora");
  calado = "192.168.1.106";
  await tap("Mais"); await tap(/^Ar-condicionado/); await see("não é um ar-condicionado"); await foto("lavadora");
  await falta("192.168.1.248");
  calado = ""; await tap("Procurar ar-condicionado"); await see("192.168.1.106");
  await tap(/192\.168\.1\.124/); await see("Ar-condicionado salvo no sensor.");
  assert.equal(sensor.cfg.di.slice(-4), "ef44");
  await tap("Pronto");

  // ajustes do sensor, Wi-Fi e atualização
  await tap(/^Casa$/); await tap(/^Porta do escritório/); await tap("Ajustes do sensor"); await page.fill("#sn", "Porta <b>"); await foto("ajustes");
  await tap(/^Wi-Fi/); await see("sinal bom"); await tap("Digitar nome da rede"); await page.fill("#resp", "Outra & rede"); await tap("Pronto");
  await tap("Conectar"); await see("8 a 63 caracteres");
  await page.fill("#pw", "abc def&12"); await tap("Conectar"); await see("O sensor entrou na rede Outra & rede.");
  assert.deepEqual([sensor.wifi, sensor.pass], ["Outra & rede", "abc def&12"]);
  await tap(/^Firmware/);
  answers.firm = {name: "OpenBK7238_UA_lean.bin", size: 5, magic: "00000000"};
  await tap("Escolher arquivo"); await see("Este não é um arquivo de atualização");
  answers.firm = {name: "OpenBK7238_full.rbl", size: 679937, magic: "52424c00"};
  await tap("Escolher arquivo"); await see("grande demais para o sensor");
  answers.firm = {name: "OpenBK7238_lean.rbl", size: 554336, magic: "52424c00"};
  await tap("Escolher arquivo"); await see("OpenBK7238_lean.rbl"); await foto("atualizar");
  await tap("Enviar para o sensor"); await see("O sensor voltou depois da atualização.");
  assert.ok(sensor.log.includes("POST /api/ota") && sensor.log.includes("POST /api/reboot"));

  // nuvem: firmware sem ela avisa; com ela, o app diz ao sensor quem é o dono e passa a ler só o Firebase
  await back(); await tap(/^Casa$/); await tap("Ligar o sensor à conta"); await see("Conta conectada");
  await see("Ainda não ligado"); await tap("Ligar o sensor à conta"); await see("Atualize o firmware");
  sensor.withCloud(fb);
  sensor.semEspaco = true;
  await tap("Ligar o sensor à conta"); await see("O sensor recusou o pedido (500: sem espaço na memória do sensor).");
  sensor.semEspaco = false;
  await tap("Ligar o sensor à conta"); await see("Sensor ligado à conta."); await foto("conta-ligada");
  assert.equal(fb.db.users[sensor.owner].sensors.SENSOR1, true);
  await back(); await tap(/^Casa$/); await tap(/^Todos$/); await tap(/^Porta do escritório|^Porta <b>/); await see("Último aviso"); await see("Nenhum registrado"); await see("61%");
  // o sensor dorme; o que mudar chega pelo Firebase, sem o app falar com ele
  onLan = false;
  const asked = sensor.log.length;
  await page.evaluate(() => Object.assign(App, {offlineAfter: 200, retryPause: 100}));
  assert.equal(await page.getByRole("button", {name: /Atualizar/}).count(), 0, "sem botão de atualizar");
  assert.equal(fb.watching, "SENSOR1", "escuta com o app na tela");
  fb.set({door: "open", door_at: Date.now() - 3 * 3600000, seen_at: Date.now() - 3 * 3600000, air_off: "ok", air_off_at: Date.now() - 3600000, battery_pct: 40});
  await see("Aberta"); await see("há 3 h"); await see("Ar desligado"); await see("40%"); await foto("sensor-nuvem"); // chega sozinho
  await page.waitForTimeout(4500);
  assert.equal(sensor.log.length, asked, "no dia a dia o app não consulta o sensor");
  // atualização pela internet: o app deixa o pedido e acompanha o que o sensor avisa
  const tela = async () => { await tap("Ajustes do sensor"); await tap(/^Firmware/); };
  latest = {version: 2, notes: "Correções <b>"};
  fb.set({fw: 1, seen_at: Date.now()});
  await tela(); await see("Versão nova disponível"); await see("Correções <b>"); await foto("versao-nova");
  await tap("Atualizar sensor"); await see("Esperando o sensor acordar"); await foto("esperando");
  const req = () => fb.db.settings.SENSOR1;
  assert.equal(req().update, 2); assert.ok(req().update_id > 0);
  const id = req().update_id;
  fb.set({fw_req: id, fw_state: "downloading", seen_at: Date.now()}); await see("Atualizando o sensor"); await foto("baixando");
  fb.set({seen_at: Date.now() - 3600000}); await see("Esperando o sensor acordar"); // sem notícia: dormiu
  fb.set({fw_state: "battery"}); await see("Pilhas fracas");
  fb.set({fw_state: "failed", fw_err: "rede"}); await see("A internet caiu durante o download"); await foto("falhou");
  await page.waitForTimeout(1100);
  await tap("Tentar de novo"); await see("Esperando o sensor acordar"); assert.ok(req().update_id > id, "pedido novo");
  await tap("Cancelar atualização"); await see("Versão nova disponível"); assert.equal("update" in req(), false);
  await tap("Atualizar sensor"); await see("Esperando o sensor acordar");
  fb.set({fw: 2, fw_state: "", fw_req: 0}); await see("Ele está na versão 2."); await foto("atualizado");
  await tap("Pronto"); await see("Salvar ajustes"); assert.equal("update" in req(), false);
  latest = null; await tap(/^Firmware/); await see("Não consegui ver se há versão nova");
  await tap("Enviar um arquivo pela rede local"); await see("Escolher arquivo");
  await back(); await back();
  delete fb.db.sensors.SENSOR1.fw; fb.set({door: "open"}); await see("Aberta");
  // ajuste com o sensor dormindo: vai para o Firebase e fica pendente até o sensor confirmar
  // firmware que não lê a nuvem (não manda despertares): nada de prometer, e o ar que vale fica à vista
  onLan = false;
  await back(); await tap(/^Casa$/); await tap(/^Todos$/); await tap(/^Porta do escritório|^Porta <b>/); await tap("Ajustes do sensor");
  await tap(/^ar-condicionado|Desligado quando/i); await page.locator('[data-a="air"]:not([data-v$="ef44"])').first().click(); await see("Pedido salvo, mas ainda não vale no sensor.");
  await see("Troca pendente para"); await see("não aplica ajustes pela nuvem"); await see("Desligado agora"); await foto("troca-firmware-antigo");
  assert.equal((await corpo()).includes("Será aplicado"), false);
  await tap("Pronto"); await see(/Agora: .* Pendente:/); await back(); await back(); await tap(/^Casa$/);
  await see("Ajuste pendente no sensor"); await see("Troca pendente: ainda não é desligado"); await tap(/^Todos$/); await see("Vinculado ao sensor"); await foto("casa-troca-pendente");
  assert.equal((await corpo()).includes("Tudo pronto"), false);
  assert.equal((await page.evaluate(() => JSON.parse(localStorage.getItem("echofi")))).last.di.slice(-4), "ef44", "o que vale não muda sem confirmação");
  // escrita recusada: nada muda, e o app diz
  fb.denySettings = true;
  await tap("Automações"); await tap("Porta aberta, desliga o ar"); await tap("Aumentar tentativas"); await tap("Salvar automação");
  await see("A conta recusou o ajuste."); fb.denySettings = false;
  // escolher de novo o ar atual cancela a troca
  await back(); await tap(/^Casa$/); await tap(/^Porta do escritório|^Porta <b>/); await tap("Ajustes do sensor");
  await tap(/Desligado quando/); await page.locator('[data-a="air"][data-v$="ef44"]').click(); await see("Ajuste salvo."); await tap("Pronto");
  assert.equal(fb.db.settings.SENSOR1.di.slice(-4), "ef44");
  assert.equal(fb.db.settings.SENSOR1.ip, "192.168.1.124", "o endereço achado pelo celular vai junto");
  await back(); await back(); await tap(/^Casa$/); assert.equal((await corpo()).includes("pendente"), false);
  fb.set({wakeups: 1});
  await back(); await tap(/^Casa$/); await tap("Automações"); await tap("Porta aberta, desliga o ar");
  await tap("Aumentar tentativas"); await tap("Salvar automação"); await see("Será aplicado na próxima vez que a porta abrir ou fechar.");
  await see("Aguardando o sensor"); await foto("ajuste-pendente");
  const pedido = fb.db.settings.SENSOR1;
  assert.ok(pedido.version > 1700000000 && pedido.max_tries >= 2 && pedido.wait_s >= 30 && pedido.di.length === 36);
  assert.ok(Object.keys(pedido).every(k => ["version", "di", "ip", "port", "wait_s", "retry_s", "max_tries"].includes(k)), "só os campos das regras");
  assert.equal(sensor.log.length, asked, "salvar não fala com o sensor");
  fb.set({applied: pedido.version, applied_at: Date.now()}); await see("Ajuste aplicado"); await see("guardada no sensor"); await foto("ajuste-aplicado");
  await back(); await tap(/^Casa$/); await tap(/^Todos$/); await tap(/^Porta do escritório|^Porta <b>/); await see("Ajuste aplicado");
  fb.link(false); await see("Sem conexão"); await see("há 3 h");
  fb.link(true); await page.getByText("Sem conexão").waitFor({state: "detached"});
  await page.evaluate(() => Native.visible(false));
  await page.waitForTimeout(300);
  assert.equal(fb.watching, null, "em segundo plano desconecta");
  fb.set({door: "closed"});
  await page.evaluate(() => Native.visible(true)); await see("Fechada"); // voltar ao app traz o último estado
  await page.reload(); await fast(); await see("aviso "); await foto("casa-nuvem");
  // sair volta às boas-vindas sem perder o sensor; quem já o tinha entra e cai na Casa (atualização por cima)
  await tap("Mais"); await tap("Conta Ecofy"); await tap("Sair da conta"); await tap(/^Sair$/); await see("sensor já configurado continua"); await foto("boas-vindas-com-sensor");
  assert.equal(fb.watching, null);
  await tap("Já tenho conta"); await page.fill("#mail", "cleo@exemplo.com"); await page.fill("#pw", "segredo9"); await tap("Entrar");
  await see("Minha casa"); await see("Porta");
  onLan = true; await tap(/^Porta do escritório|^Porta <b>/); await see(/Último aviso/);

  // Google com e-mail que já tem senha: pede a senha uma vez, junta, e o sensor continua (mesmo uid)
  const uid = fb.account.uid;
  await back(); await see("Minha casa");
  const sair = async () => { await tap("Mais"); await tap("Conta Ecofy"); await tap("Sair da conta"); await tap(/^Sair$/); await see("sensor já configurado continua"); };
  await sair(); fb.googleEmail = "cleo@exemplo.com";
  await tap("Continuar com Google"); await see("juntar o Google"); await foto("juntar-google");
  assert.equal(await page.inputValue("#mail"), "cleo@exemplo.com");
  await page.fill("#pw", "segredo9"); await tap("Entrar"); await see("Minha casa");
  assert.equal(fb.account.uid, uid); assert.ok(fb.users["cleo@exemplo.com"].google);
  // @gmail.com: o Google entra direto
  await sair(); fb.googleEmail = "cleo@gmail.com";
  fb.users["cleo@gmail.com"] = {password: "segredo9", uid};
  await tap("Continuar com Google"); await see("Minha casa");
  assert.equal(fb.account.uid, uid);
  await sair(); await tap("Já tenho conta"); await see("Continuar com Google"); await page.fill("#mail", "cleo@exemplo.com"); await page.fill("#pw", "segredo9"); await tap("Entrar"); await see("Minha casa");
  await tap(/^Porta do escritório|^Porta <b>/); await see(/Último aviso/);

  // remover e botão Voltar
  await tap("Ajustes do sensor"); await tap("Remover sensor"); await tap("Remover"); await see("Vamos começar");
  assert.equal(await back(), false);
  await tap("Já está configurado"); await see(/Ao vivo|Último aviso/);
  assert.ok((await corpo()).includes("Sensor de porta"));

  // primeira configuração com nuvem: liga à conta sozinho no Concluir
  await page.evaluate(() => localStorage.clear()); fb.signOut(); fb.db = {sensors: {}, users: {}, settings: {}};
  sensor.withCloud(fb); sensor.cfg = Object.assign({}, sensor.cfg, {di: "", ip: ""}); onLan = false;
  await page.reload(); await fast();
  await tap("Criar conta com e-mail"); await page.fill("#mail", "novo@exemplo.com"); await page.fill("#pw", "segredo9"); await tap("Criar conta");
  await see("Digite a senha do Wi-Fi"); await page.fill("#pw", "senha12345"); onLan = true; await tap("Conectar");
  await see("Quase pronto"); await tap(/escritório Encontrado/); await tap("Concluir");
  await see("Sensor ligado à sua conta. Você vê a porta também fora de casa."); await see("Tudo pronto"); await foto("casa-ligada");
  assert.equal(fb.db.users[fb.account.uid].sensors.SENSOR1, true);

  // outro celular: entrar na conta traz o sensor, os nomes e o estado, sem o sensor acordado
  const me = () => fb.db.users[fb.account.uid];
  const guardado = () => page.evaluate(() => JSON.parse(localStorage.getItem("echofi")));
  const esperar = async (fn, o) => { for (let k = 0; k < 100; k++) { if (fn()) return; await page.waitForTimeout(50); } assert.fail(o); };
  await esperar(() => me().home && me().home.target, "a casa sobe para a conta");
  await tap("Ajustes do sensor").catch(async () => { await tap(/^Porta/); await tap("Ajustes do sensor"); });
  await page.fill("#sn", "Porta da sala"); await tap("Salvar ajustes");
  await esperar(() => me().home.name === "Porta da sala", "nome novo sobe");
  assert.ok(!JSON.stringify(me()).match(/senha|minhaRede|PRIVATE|segredo/i), "nada sensível na conta");
  const conta = JSON.parse(JSON.stringify(me())), antes = await guardado();
  const outroCelular = async () => {
    fb.signOut(); onLan = false;
    await page.evaluate(() => localStorage.clear()); await page.reload(); await fast();
    await tap("Já tenho conta"); await page.fill("#mail", "novo@exemplo.com"); await page.fill("#pw", "segredo9"); await tap("Entrar");
  };
  const falados = sensor.log.length;
  fb.set({door: "open"});
  await outroCelular();
  await see("Porta da sala"); await see(/Aberta · aviso/); await see("Tudo pronto"); await foto("outro-celular");
  const novo = await guardado();
  assert.equal(novo.cloud.id, "SENSOR1"); assert.deepEqual(novo.names, antes.names); assert.deepEqual(novo.rooms, antes.rooms);
  assert.equal(novo.last.di, antes.last.di);
  assert.equal(sensor.log.length, falados, "não precisa do sensor acordado");
  await page.waitForTimeout(400);
  assert.deepEqual(me(), conta, "o celular novo não sobrescreve a conta");

  // quem já usava antes desta versão: o que falta na conta sobe sozinho ao abrir
  delete me().home;
  await page.evaluate(() => { const s = JSON.parse(localStorage.getItem("echofi")); delete s.synced; localStorage.setItem("echofi", JSON.stringify(s)); });
  await page.reload(); await fast(); await see("Porta da sala");
  await esperar(() => me().home && me().home.name === "Porta da sala" && me().home.sensor === "SENSOR1", "sobe sozinho");
  assert.deepEqual(me().home.airs, conta.home.airs);

  // conta sem a anotação do sensor (troca dos nomes do banco): abrir o app anota de novo
  delete me().sensors.SENSOR1;
  await page.reload(); await fast();
  await esperar(() => me().sensors.SENSOR1 === true, "anota o sensor de novo");

  // mudança feita em outro celular chega; conta de antes, sem casa, ainda traz o sensor e o estado
  me().home.name = "Porta nova";
  await page.evaluate(() => Native.visible(true)); await see("Porta nova");
  delete me().home;
  await outroCelular(); await see("Sensor de porta"); await see(/aviso/);
  await page.waitForTimeout(400); assert.equal(me().home && me().home.name, undefined, "padrão não sobe");

  // sem resposta da conta não começa a configuração do zero
  fb.offline = true; await outroCelular(); await see("Sem resposta da sua conta"); await foto("sem-resposta");
  fb.offline = false; await tap("Tentar de novo"); await see("Sensor de porta"); await see(/aviso/);

  // remover vale para a conta: não volta na próxima entrada
  await tap(/^Sensor de porta/); await tap("Ajustes do sensor"); await tap("Remover sensor"); await see("em todos os celulares"); await tap("Remover");
  await esperar(() => !me().sensors.SENSOR1, "sai da conta");
  await outroCelular(); await see("Etapa 1 de 3");

  assert.deepEqual(errors, []);
  assert.ok(!sensor.log.some(l => /power|off/.test(l)), "nenhum comando ao ar");
  console.log("ok: percurso completo pelas telas");
  await browser.close(); srv.close();
})().catch(e => { console.error(e); process.exit(1); });
