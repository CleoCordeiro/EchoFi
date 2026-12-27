// Percorre as telas de verdade num navegador, com a ponte do Android trocada pelo sensor simulado.
// node app.test.js [pasta-para-fotos]   (precisa de playwright e do host/ble_sim)
"use strict";
const {chromium} = require("playwright"), http = require("http"), fs = require("fs"), path = require("path"), assert = require("assert");
const {BleSim, SensorHttp} = require("./sensor_falso.js");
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

  const sensor = new SensorHttp();
  let sim = null, semRede, ima, onLan = false, calado = "", answers = {}, bleLog = "";
  const event = (n, v) => page.evaluate(([n, v]) => Native.event(n, v), [n, v]).catch(() => {});
  const HANDLERS = {
    bleScan() { setTimeout(() => event("found", {addr: "AA:BB", name: "EchoFi-SIM1", rssi: -50}), 100); return null; },
    bleScanStop: () => null,
    kind: ({ip}) => ip === "192.168.1.248" ? "oic.d.washer" : calado === ip ? "" : "oic.d.airconditioner",
    openLocation: () => null, myIp: () => "192.168.1.176",
    bleConnect() { const s = sim = new BleSim(h => event("data", h), () => { bleLog += s.log; event("closed", null); }, "", ima); return null; },
    bleWrite({hex}) { sim.write(hex); return null; },
    bleClose() { if (sim) sim.close(); return null; },
    wifiScan: () => { if (semRede) throw semRede; return [{ssid: "minhaRede", rssi: -50, freq: 2437, open: false}, {ssid: "minhaRede", rssi: -70, freq: 2412, open: false},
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
  // o pino do simulador muda a cada leitura: encurta os tempos que filtram ruído
  const fast = () => page.evaluate(() => Object.assign(App, {pinTiming: {dwell: 0, settle: 0}, pinPause: 5, rebootPause: 50}));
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

  // primeira configuração por Bluetooth
  await see("Vamos começar"); await foto("inicio-novo");
  // sensor que já sabe os pinos: vai direto ao Wi-Fi
  ima = 8;
  await tap("Configurar o sensor"); await see("EchoFi-SIM1"); await tap("Parear"); await tap("Depois");
  await see("Qual rede o sensor vai usar?"); await see("Sinal bom"); await foto("wifi-direto");
  for (const [erro, aviso] of [["location_exact", "localização Exata"], ["permission", "Digite o nome da rede"]]) {
    semRede = erro; await tap("Procurar de novo"); await see(aviso);
  }
  semRede = "location_off"; await tap("Procurar de novo"); await see("A permissão está certa"); await foto("wifi-sem-localizacao");
  semRede = null; await tap("Ligar a localização do celular"); // abre os ajustes; ao voltar, procura sozinho
  await page.evaluate(() => { Native.visible(false); Native.visible(true); });
  await page.getByText("Ligar a localização").waitFor({state: "detached"}); await see("Sinal bom");
  await tap("Reconhecer o ímã de novo"); await see("Aperte o botão do sensor");
  assert.equal(await page.evaluate(() => Native.back()), true);

  // sensor que ainda não sabe: passa pelo reconhecimento
  ima = undefined;
  await see("EchoFi-SIM1"); await foto("parear");
  await tap("Parear"); await see("Crie uma senha para o sensor"); await foto("senha");
  await page.fill("#resp", "segredo1"); await tap("Criar senha");
  await see("Aperte o botão do sensor"); await foto("ima-achado"); // o simulador só mexe um pino: o do ímã
  // o simulador começa com o ímã longe (nível alto): mesmo assim, ímã perto = porta fechada
  assert.equal(await page.evaluate(async () => (await S.ble.get()).cfg.door_inv), 0);
  await tap("Pular o botão"); await see("Tudo reconhecido"); await tap("Continuar");
  await see("Sinal bom"); await foto("wifi-da-casa");
  assert.equal(await page.getByText("Rede5G").count(), 0, "não mostra redes de 5 GHz");
  assert.equal(await page.locator("img").count(), 0, "nome de rede não vira HTML");
  await tap(/^minhaRede/); await tap("Enviar"); await see("8 a 63 caracteres");
  await page.fill("#pw", "senha12345");
  onLan = true;
  await tap("Enviar");

  // escolher o ar pelo Wi-Fi
  await see("Qual ar você quer desligar?"); await see("192.168.1.124 · final ef44"); await foto("ares");
  assert.equal(await page.getByText("192.168.1.176").count(), 0, "o celular não aparece como ar");
  assert.match(bleLog, /SENHA trocada[\s\S]*SAVE ssid=minhaRede/);
  await see("Terminar depois");
  answers.text = [{name: "a", text: "-----BEGIN CERTIFICATE-----\nx"}];
  await tap("Escolher arquivos"); await see("Escolha os dois arquivos juntos");
  answers.text.push({name: "b", text: "-----BEGIN RSA PRIVATE KEY-----\ny"});
  await tap("Escolher arquivos"); await see("Chave de acesso enviada.");
  await see("Escritório"); await see("192.168.1.106 · final 9d22"); await foto("ares-com-nome"); // o genérico não vale como nome
  assert.equal(await page.getByText("client.pem").count(), 0, "com a chave no sensor, o cartão some"); // nomes vindos do aparelho
  await tap(/192\.168\.1\.106/); await see("Dê um nome a este ar"); await foto("dar-nome"); await page.fill("#resp", "Quarto do casal"); await tap("Pronto");
  await see("Quarto do casal"); await tap(/192\.168\.1\.124/);
  await tap("Testar conexão"); await see("O ar respondeu. Está ligado."); await foto("ar");
  await tap("Pronto"); await see("Porta aberta"); await foto("conectado");

  // o nome fica no sensor, e uma falha na hora de gravar é refeita na conexão seguinte
  assert.deepEqual(JSON.parse(sensor.files["nomes.json"]), {"225bf7d8-fa3e-d7e1-51a1-00b959ff9d22": "Quarto do casal"});

  await tap("Ar-condicionado"); await tap("Dar nome"); await page.fill("#resp", "quarto do CASAL"); await tap("Pronto"); await see("já é o nome do ar de final 9d22");
  await tap("Pronto"); await see("Porta aberta");

  // tempo de espera e salvar
  await tap("Tempo de espera"); await tap("5 min"); await tap("Aumentar tempo"); await tap("Aumentar tentativas"); await foto("tempo");
  await tap("Pronto"); await see("5 min 30 s"); await tap("Salvar no sensor"); await see("Monitoramento ativo"); await foto("inicio");
  assert.deepEqual([sensor.cfg.wait_s, sensor.cfg.max_tries, sensor.cfg.di.slice(0, 8)], [330, 4, "e296de9c"]);
  assert.equal(sensor.log.at(-1), "POST /echofi/api/save");

  // voltar outro dia: o app lembra, procura e troca o Wi-Fi
  await page.reload(); await fast(); await see("Conectado"); await see("Porta aberta"); // sensor acordado: abre direto no estado da porta
  onLan = false; await page.reload(); await fast(); await see("Desligar: Escritório");
  await tap("Conectar para ajustar"); await foto("acordar");
  onLan = false; await tap("Procurar o sensor"); await see("Não achei o sensor"); onLan = true;
  sensor.door = "closed";
  await tap("Procurar o sensor"); await see("Porta fechada"); await foto("conectado-fechada");
  // a tela acompanha o ímã sem toque nenhum e, sem conexão, não mostra a última posição como se fosse a de agora
  sensor.door = "open"; await see("Porta aberta"); sensor.door = "closed"; await see("Porta fechada");
  onLan = false; await page.getByText("Sem leitura").waitFor({timeout: 11000}); await foto("sem-leitura");
  assert.equal(await page.getByText("Porta fechada").count(), 0, "leitura velha não aparece como atual");
  sensor.door = "open"; onLan = true; await see("Porta aberta"); sensor.door = "closed"; await see("Porta fechada");
  await tap(/^Wi-Fi/); await see("Sinal bom"); await foto("wifi");
  await tap("Digitar o nome"); await page.fill("#resp", "Outra & rede"); await tap("Pronto");
  await page.locator("footer").getByRole("button").click(); await see("8 a 63 caracteres");
  await page.fill("#pw", "abc def&12"); await page.locator("footer").getByRole("button").click();
  await see("Outra & rede");

  // app reinstalado: os nomes voltam do sensor
  sensor.files["nomes.json"] = JSON.stringify({"e296de9c-34bf-e69a-6e16-e728c87fef44": "Escritório <b>"});
  await page.evaluate(() => { localStorage.setItem("echofi", JSON.stringify({last: store.last, pending: {}})); });
  await page.reload(); await fast(); await see("Conectado"); await see("Escritório <b>");
  await tap("Ar-condicionado"); await see("final ef44");
  await tap("Dar nome"); await page.fill("#resp", "Escritório");
  const post = sensor.request; sensor.request = (m, u, b) => u.endsWith("nomes.json") && m === "POST" ? {status: 500, body: "{}"} : post.call(sensor, m, u, b);
  await tap("Pronto"); await see("Nome guardado só no celular");
  sensor.request = post; await page.reload(); await fast(); await see("Conectado"); await see("Escritório");
  for (let k = 0; k < 40 && !/"Escritório"/.test(sensor.files["nomes.json"]); k++) await new Promise(r => setTimeout(r, 100));
  assert.deepEqual(JSON.parse(sensor.files["nomes.json"]), {"e296de9c-34bf-e69a-6e16-e728c87fef44": "Escritório"});

  // a lavadora salva por engano é recusada, e quem não responde não entra na lista
  await page.evaluate(() => { S.cfg.di = "b8436cc3-0000-0000-0000-000000004b4a"; S.cfg.ip = "192.168.1.248"; });
  calado = "192.168.1.106";
  await tap("Ar-condicionado"); await see("não é um ar-condicionado"); await foto("lavadora");
  assert.equal(await page.getByText("192.168.1.248").count() + await page.getByText("Quarto do casal").count(), 0);
  await tap("Terminar depois"); await tap("Salvar no sensor"); await see("Escolha um ar-condicionado antes de salvar");
  assert.notEqual(sensor.cfg.di.slice(-4), "4b4a");
  await tap("Ar-condicionado"); await tap("Escritório"); await tap("Procurar ar-condicionado"); await see("não confirmou ser ar-condicionado");
  calado = ""; await tap("Pronto");

  // atualização
  await tap("Atualizar o sensor");
  answers.firm = {name: "OpenBK7238_UA_lean.bin", size: 5, magic: "00000000"};
  await tap("Escolher arquivo"); await see("Este não é um arquivo de atualização");
  answers.firm = {name: "OpenBK7238_full.rbl", size: 679937, magic: "52424c00"};
  await tap("Escolher arquivo"); await see("grande demais para o sensor");
  answers.firm = {name: "OpenBK7238_lean.rbl", size: 554336, magic: "52424c00"};
  await tap("Escolher arquivo"); await see("OpenBK7238_lean.rbl"); await foto("atualizar");
  await tap("Enviar para o sensor"); await see("O sensor voltou depois da atualização.");
  assert.ok(sensor.log.includes("POST /api/ota") && sensor.log.includes("POST /api/reboot"));

  // botão Voltar do Android e sensor que some
  await tap("Ar-condicionado"); assert.equal(await page.evaluate(() => Native.back()), true); await see("Porta fechada");
  await tap(/^Wi-Fi/); await see("Sinal bom"); await tap("Digitar o nome"); await page.fill("#resp", "Outra & rede"); await tap("Pronto");
  await page.fill("#pw", "abc def&12"); await page.locator("footer").getByRole("button").click();
  await tap("Salvar no sensor"); await see("Monitoramento ativo");
  assert.deepEqual([sensor.wifi, sensor.pass], ["Outra & rede", "abc def&12"]);
  assert.equal(await page.evaluate(() => Native.back()), false);
  await tap("Conectar para ajustar"); await tap("Procurar o sensor"); await see("Porta fechada");
  onLan = false; await page.getByText("Sem resposta").waitFor({timeout: 11000}); await page.getByText("Ele pode ter dormido").waitFor({timeout: 15000});

  assert.deepEqual(errors, []);
  assert.ok(!sensor.log.some(l => /power|off/.test(l)), "nenhum comando ao ar");
  console.log("ok: percurso completo pelas telas");
  await browser.close(); srv.close();
})().catch(e => { console.error(e); process.exit(1); });
