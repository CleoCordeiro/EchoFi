// Protocolo Bluetooth do sensor (sensor-porta/docs/ble-gatt.md). Sem acesso ao aparelho:
// recebe um transporte {write(bytes)}, e quem escuta o Bluetooth chama feed(bytes).
"use strict";
(function (root) {
const OP = {HELLO: 1, GET: 2, WIFI: 3, CFG: 4, FILE_BEGIN: 5, FILE_DATA: 6, FILE_END: 7, SCAN: 8, TEST: 9,
            SAVE: 10, EXIT: 11, AUTH: 12, SETPASS: 13, PINS: 14};
const DEFAULT_PASS = "echofi", CHUNK = 19, FILE_DATA_MAX = 400, FILE_MAX = 3072;
const utf8 = s => new TextEncoder().encode(s);
const hex = b => Array.from(b, x => x.toString(16).padStart(2, "0")).join("");
const unhex = s => Uint8Array.from(s.match(/../g) || [], x => parseInt(x, 16));
const cat = (...a) => Uint8Array.from(a.flatMap(x => Array.from(x)));

// O WebView não oferece crypto.subtle fora de https, por isso o SHA-256 vai aqui.
const K = [], H0 = [];
for (let n = 2; K.length < 64; n++) {
  let prime = true;
  for (let d = 2; d * d <= n; d++) if (n % d === 0) prime = false;
  if (!prime) continue;
  const frac = x => ((x - Math.floor(x)) * 4294967296) | 0;
  if (H0.length < 8) H0.push(frac(Math.sqrt(n)));
  K.push(frac(Math.cbrt(n)));
}
function sha256(msg) {
  const h = H0.slice(), len = msg.length, m = new Uint8Array(((len + 8) >> 6) * 64 + 64);
  m.set(msg); m[len] = 0x80;
  const dv = new DataView(m.buffer);
  dv.setUint32(m.length - 4, len * 8);
  const ror = (x, n) => (x >>> n) | (x << (32 - n)), w = new Int32Array(64);
  for (let o = 0; o < m.length; o += 64) {
    for (let i = 0; i < 16; i++) w[i] = dv.getInt32(o + i * 4);
    for (let i = 16; i < 64; i++) {
      const a = w[i - 15], b = w[i - 2];
      w[i] = w[i - 16] + (ror(a, 7) ^ ror(a, 18) ^ (a >>> 3)) + w[i - 7] + (ror(b, 17) ^ ror(b, 19) ^ (b >>> 10));
    }
    let [a, b, c, d, e, f, g, q] = h;
    for (let i = 0; i < 64; i++) {
      const t1 = (q + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i]) | 0;
      const t2 = ((ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c))) | 0;
      q = g; g = f; f = e; e = (d + t1) | 0; d = c; c = b; b = a; a = (t1 + t2) | 0;
    }
    [a, b, c, d, e, f, g, q].forEach((x, i) => { h[i] = (h[i] + x) | 0; });
  }
  const out = new DataView(new ArrayBuffer(32));
  h.forEach((x, i) => out.setInt32(i * 4, x));
  return new Uint8Array(out.buffer);
}
function hmac(key, msg) {
  const k = new Uint8Array(64);
  k.set(key.length > 64 ? sha256(key) : key);
  return sha256(cat(k.map(x => x ^ 0x5c), sha256(cat(k.map(x => x ^ 0x36), msg))));
}
function crc32(d) {
  let c = -1;
  for (const b of d) { c ^= b; for (let k = 0; k < 8; k++) c = (c >>> 1) ^ (0xEDB88320 & -(c & 1)); }
  return ~c >>> 0;
}
function chunks(op, payload) {
  const f = cat([op], payload), n = Math.ceil(f.length / CHUNK), out = [];
  for (let i = 0; i < n; i++)
    out.push(cat([(i ? 0 : 0x80) | (i === n - 1 ? 0x40 : 0) | (i & 0x3F)], f.subarray(i * CHUNK, (i + 1) * CHUNK)));
  return out;
}

class ProtoError extends Error { constructor(code, reply) { super(code); this.code = code; this.reply = reply; } }

class Client {
  constructor(transport) { this.t = transport; this.buf = null; this.wait = null; this.tail = Promise.resolve(); }
  feed(b) {
    if (!b.length) return;
    if (b[0] & 0x80) { this.buf = []; this.seq = b[0] & 0x3F; }
    else if (!this.buf || (b[0] & 0x3F) !== ((this.seq + 1) & 0x3F)) { this.buf = null; return; } // perdeu um pedaço: a espera vence
    else this.seq = b[0] & 0x3F;
    this.buf.push(...b.subarray(1));
    if (!(b[0] & 0x40)) return;
    const f = Uint8Array.from(this.buf), w = this.wait;
    this.buf = null;
    if (!w || (f[0] !== (w.op | 0x80) && f[0] !== 0xFF)) return;
    let j;
    try { j = JSON.parse(new TextDecoder().decode(f.subarray(1))); } catch (e) { return w.done(new ProtoError("json")); }
    w.done(j.ok ? null : new ProtoError(j.err || "fail", j), j);
  }
  closed() { if (this.wait) this.wait.done(new ProtoError("closed")); }
  call(op, payload = [], timeout = 6000) { // um pedido por vez
    const p = this.tail.then(() => new Promise((ok, no) => {
      const timer = setTimeout(() => w.done(new ProtoError("timeout")), timeout);
      const w = this.wait = {op, done: (e, j) => { clearTimeout(timer); if (this.wait === w) this.wait = null; e ? no(e) : ok(j); }};
      (async () => { for (const c of chunks(op, payload)) await this.t.write(c); })().catch(e => w.done(e));
    }));
    this.tail = p.catch(() => {});
    return p;
  }
  async login(pass) { // HELLO só aqui: repeti-lo depois do login recomeça a sessão
    const h = await this.call(OP.HELLO, [1]);
    const r = await this.call(OP.AUTH, hmac(utf8(pass), unhex(h.nonce)));
    this.pass = pass; this.n2 = unhex(r.n2);
    return {id: h.id, isDefault: r.default};
  }
  async setPass(pass) {
    const nb = utf8(pass), ks = hmac(utf8(this.pass), cat(this.n2, utf8("pw")));
    const r = await this.call(OP.SETPASS, cat([nb.length], nb.map((x, i) => x ^ ks[i])));
    this.pass = pass; this.n2 = unhex(r.n2);
  }
  wifi(ssid, pass) { return this.call(OP.WIFI, cat(utf8(ssid), [0], utf8(pass))); }
  cfg(o) { return this.call(OP.CFG, utf8(JSON.stringify(o))); }
  get() { return this.call(OP.GET); }
  pins(pull) { return this.call(OP.PINS, [pull]); }
  save() { return this.call(OP.SAVE); }
}

// Descobre qual pino acompanha a pessoa: ela faz o movimento duas vezes (4 mudanças) e
// volta ao começo. Pino que pisca sozinho muda vezes demais ou não fica parado.
class PinWatcher {
  constructor({ignore = [], dwell = 250, settle = 600} = {}) { Object.assign(this, {ignore, dwell, settle, bits: null}); }
  add(mask, level, now) {
    const bit = i => (level / 2 ** i & 1);
    if (!this.bits) {
      this.bits = [];
      for (let i = 0; i < 32; i++) if ((mask / 2 ** i & 1) && !this.ignore.includes(i)) this.bits.push({i, start: bit(i), cur: bit(i), at: now, n: 0, noisy: false});
      return null;
    }
    for (const b of this.bits) if (bit(b.i) !== b.cur) {
      if (b.n && now - b.at < this.dwell) b.noisy = true;
      b.cur = bit(b.i); b.at = now; b.n++;
    }
    const ok = this.bits.filter(b => !b.noisy && b.n === 4 && b.cur === b.start && now - b.at >= this.settle);
    return ok.length === 1 ? {pin: ok[0].i, rest: ok[0].start} : null;
  }
  get moves() { return this.bits ? Math.max(0, ...this.bits.filter(b => !b.noisy).map(b => b.n)) : 0; }
}

const api = {OP, DEFAULT_PASS, FILE_MAX, utf8, hex, unhex, sha256, hmac, crc32, chunks, Client, ProtoError, PinWatcher};
if (typeof module !== "undefined") module.exports = api; else root.Proto = api;
})(this);
