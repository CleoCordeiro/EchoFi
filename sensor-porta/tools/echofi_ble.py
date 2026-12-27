#!/usr/bin/env python3
"""Ferramenta de teste (PC) do Bluetooth LE de configuração do sensor Ecofy.
Protocolo: docs/ble-gatt.md. Dois modos:

  --sim   fala com o simulador host/ble_sim (mesmo código do firmware, sem rádio).
          Precisa só de Python 3: `make -C host ble_sim` antes.
  (padrão) fala com o sensor de verdade pelo Bluetooth do PC: pip install bleak.
          Antes, segure o botão do sensor por 5 s (o Bluetooth fica ativo por alguns minutos).

Exemplos:
  echofi_ble.py scan                         lista sensores Ecofy por perto
  echofi_ble.py hello                        versão do protocolo e tempo restante
  echofi_ble.py get                          estado (Wi-Fi, regra, certificado, teste)
  echofi_ble.py wifi MinhaRede senha12345    guarda o Wi-Fi (só vale no `save`)
  echofi_ble.py cfg '{"di":"<uuid>","wait_s":180}'
  echofi_ble.py cert client.pem client.key   envia o certificado e a chave
  echofi_ble.py air-scan                     procura ares na rede (o sensor precisa estar no Wi-Fi)
  echofi_ble.py test                         leitura do ar (só lê; não manda comando)
  echofi_ble.py save                         aplica o Wi-Fi e reinicia o sensor
  echofi_ble.py passwd NOVA                  troca a senha do Bluetooth (de fábrica: echofi; use --password se já trocou)
Vários comandos em sequência (uma sessão só): echofi_ble.py run "hello" "get" "wifi X Y" "save"
"""
import argparse
import asyncio
import hmac
import hashlib
import json
import os
import struct
import subprocess
import sys
import time
import zlib

SERVICE = "e5c0f100-7b0e-4f6c-9a3d-0e6b3e8d1f00"
RX_CHAR = "e5c0f101-7b0e-4f6c-9a3d-0e6b3e8d1f00"  # escrever (app -> sensor)
TX_CHAR = "e5c0f102-7b0e-4f6c-9a3d-0e6b3e8d1f00"  # notificar (sensor -> app)
NAME_PREFIX = ("Ecofy-", "EchoFi-")  # o segundo é o firmware anterior
CHUNK = 20
FILE_DATA_MAX = 400

OPS = {"hello": 1, "get": 2, "wifi": 3, "cfg": 4, "file_begin": 5, "file_data": 6,
       "file_end": 7, "scan": 8, "test": 9, "save": 10, "exit": 11, "auth": 12, "setpass": 13, "pins": 14}
DEFAULT_PASS = "echofi"


def to_chunks(op: int, payload: bytes, mtu_data: int = CHUNK - 1):
    frame = bytes([op]) + payload
    out = []
    n = (len(frame) + mtu_data - 1) // mtu_data
    for i in range(n):
        flags = (0x80 if i == 0 else 0) | (0x40 if i == n - 1 else 0) | (i & 0x3F)
        out.append(bytes([flags]) + frame[i * mtu_data:(i + 1) * mtu_data])
    return out


class Assembler:
    def __init__(self):
        self.buf = bytearray()
        self.seq = None

    def feed(self, chunk: bytes):
        """Devolve (op, payload) quando o quadro fecha; senão None."""
        flags = chunk[0]
        if flags & 0x80:
            self.buf = bytearray()
        elif self.seq is not None and (flags & 0x3F) != (self.seq + 1) & 0x3F:
            raise IOError("pedaço perdido na resposta")
        self.seq = flags & 0x3F
        self.buf += chunk[1:]
        if flags & 0x40:
            frame, self.buf = bytes(self.buf), bytearray()
            return frame[0], frame[1:]
        return None


class PipeTransport:
    """Simulador host/ble_sim por stdin/stdout (uma linha hex por pedaço)."""

    def __init__(self, sim, outdir, password=None):
        os.makedirs(outdir, exist_ok=True)
        self.p = subprocess.Popen([sim, outdir] + ([password] if password else []), stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    async def write(self, chunk):
        self.p.stdin.write(chunk.hex() + "\n")
        self.p.stdin.flush()

    async def read(self, timeout):
        loop = asyncio.get_running_loop()
        line = await asyncio.wait_for(loop.run_in_executor(None, self.p.stdout.readline), timeout)
        if not line:
            raise IOError("simulador encerrou")
        return bytes.fromhex(line.strip())

    async def close(self):
        try:
            self.p.stdin.close()
        except OSError:
            pass
        self.p.wait(timeout=5)


class BleTransport:
    def __init__(self, address=None):
        self.address = address
        self.q = asyncio.Queue()

    async def open(self):
        from bleak import BleakClient, BleakScanner  # pip install bleak
        dev = self.address
        if not dev:
            found = await find_sensors(5.0)
            if not found:
                raise IOError("nenhum sensor Ecofy por perto (segure o botão por 5 s)")
            dev = found[0][1]
            print(f"conectando em {found[0][0]} ({dev})", file=sys.stderr)
        self.client = BleakClient(dev)
        await self.client.connect()
        await self.client.start_notify(TX_CHAR, lambda _c, data: self.q.put_nowait(bytes(data)))

    async def write(self, chunk):
        await self.client.write_gatt_char(RX_CHAR, chunk, response=False)
        await asyncio.sleep(0.01)

    async def read(self, timeout):
        return await asyncio.wait_for(self.q.get(), timeout)

    async def close(self):
        await self.client.disconnect()


async def find_sensors(seconds):
    from bleak import BleakScanner
    res = []
    for d, adv in (await BleakScanner.discover(timeout=seconds, return_adv=True)).values():
        name = adv.local_name or d.name or ""
        if name.startswith(NAME_PREFIX) or SERVICE in [u.lower() for u in (adv.service_uuids or [])]:
            res.append((name or "?", d.address, adv.rssi))
    return sorted(res, key=lambda r: -r[2])


class Client:
    def __init__(self, transport):
        self.t = transport
        self.asm = Assembler()
        self.n2 = None
        self.password = DEFAULT_PASS

    async def login(self, password):
        """HELLO + AUTH (desafio e resposta: a senha não viaja). Devolve a resposta do AUTH."""
        h = await self.call(OPS["hello"], bytes([1]))
        mac = hmac.new(password.encode(), bytes.fromhex(h["nonce"]), hashlib.sha256).digest()
        r = await self.call(OPS["auth"], mac)
        if r.get("ok"):
            self.n2, self.password = bytes.fromhex(r["n2"]), password
        return r

    async def set_password(self, new):
        """Troca a senha: nova XOR HMAC(senha atual, n2 + 'pw'). Precisa de login antes."""
        ks = hmac.new(self.password.encode(), self.n2 + b"pw", hashlib.sha256).digest()
        nb = new.encode()
        r = await self.call(OPS["setpass"], bytes([len(nb)]) + bytes(a ^ b for a, b in zip(nb, ks)))
        if r.get("ok"):
            self.n2, self.password = bytes.fromhex(r["n2"]), new
        return r

    async def call(self, op, payload=b"", timeout=5.0):
        for c in to_chunks(op, payload):
            await self.t.write(c)
        while True:
            r = self.asm.feed(await self.t.read(timeout))
            if r:
                rop, body = r
                if rop not in (op | 0x80, 0xFF):
                    continue  # lixo de uma resposta antiga
                try:
                    return json.loads(body.decode())
                except ValueError as e:
                    raise IOError(f"resposta inválida: {body!r}") from e

    async def send_file(self, slot, data: bytes):
        crc = zlib.crc32(data) & 0xFFFFFFFF
        r = await self.call(OPS["file_begin"], struct.pack("<BHI", slot, len(data), crc))
        if not r.get("ok"):
            return r
        for off in range(0, len(data), FILE_DATA_MAX):
            r = await self.call(OPS["file_data"], struct.pack("<H", off) + data[off:off + FILE_DATA_MAX])
            if not r.get("ok"):
                return r
        return await self.call(OPS["file_end"])


async def run_command(c: Client, argv):
    cmd, args = argv[0], argv[1:]
    if cmd == "hello":
        return await c.call(OPS["hello"], bytes([1]))
    if cmd == "passwd":
        return await c.set_password(args[0])
    if cmd == "get":
        return await c.call(OPS["get"])
    if cmd == "wifi":
        ssid, pw = args[0], (args[1] if len(args) > 1 else "")
        return await c.call(OPS["wifi"], ssid.encode() + b"\0" + pw.encode())
    if cmd == "cfg":
        return await c.call(OPS["cfg"], args[0].encode())
    if cmd == "pins":  # pins [segundos] [1|2]: mostra os pinos que mudam enquanto você mexe no ímã ou no botão
        secs, pull = float(args[0]) if args else 10.0, bytes([int(args[1])]) if len(args) > 1 else b""
        r = first = await c.call(OPS["pins"], pull)
        moved, end = 0, time.monotonic() + secs
        while r.get("ok") and time.monotonic() < end:
            moved |= r["level"] ^ first["level"]
            await asyncio.sleep(0.2)
            r = await c.call(OPS["pins"], pull)
        return {**r, "changed": [i for i in range(32) if moved >> i & 1]}
    if cmd == "cert":
        r = await c.send_file(1, open(args[0], "rb").read())
        return r if not r.get("ok") else await c.send_file(2, open(args[1], "rb").read())
    if cmd == "air-scan":
        return await c.call(OPS["scan"], timeout=30.0)
    if cmd == "test":
        return await c.call(OPS["test"])
    if cmd == "save":
        return await c.call(OPS["save"])
    if cmd == "exit":
        return await c.call(OPS["exit"])
    raise SystemExit(f"comando desconhecido: {cmd}")


async def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--sim", action="store_true", help="usa o simulador em vez do Bluetooth")
    ap.add_argument("--sim-dir", default="/tmp/echofi-sim", help="onde o simulador guarda os arquivos enviados")
    ap.add_argument("--sim-bin", default=os.path.join(os.path.dirname(__file__), "..", "host", "ble_sim"))
    ap.add_argument("--password", default=DEFAULT_PASS, help="senha do Bluetooth do sensor (de fábrica: echofi)")
    ap.add_argument("--sim-password", help="senha inicial do simulador (senão vale a de fábrica)")
    ap.add_argument("--address", help="endereço do sensor (senão usa o de maior sinal)")
    ap.add_argument("cmd")
    ap.add_argument("args", nargs="*")
    a = ap.parse_args()

    if a.cmd == "scan":
        for name, addr, rssi in await find_sensors(6.0):
            print(f"{name}\t{addr}\t{rssi} dBm")
        return
    if a.sim:
        t = PipeTransport(a.sim_bin, a.sim_dir, a.sim_password)
    else:
        t = BleTransport(a.address)
        await t.open()
    c = Client(t)
    try:
        # em "run" cada argumento é um comando; o texto depois do 1º espaço é o argumento (cfg leva JSON)
        cmds = [s.split(None, 1) if s.startswith("cfg ") else s.split() for s in a.args] if a.cmd == "run" else [[a.cmd] + a.args]
        if cmds[0][0] != "hello":  # entra com a senha antes (hello puro mostra só o desafio)
            r = await c.login(a.password)
            if not r.get("ok"):
                print(json.dumps(r, ensure_ascii=False))
                raise SystemExit("senha recusada")
            if r.get("default"):
                print("aviso: ainda é a senha de fábrica; troque com: passwd <nova senha>", file=sys.stderr)
        for argv in cmds:
            print(json.dumps(await run_command(c, argv), ensure_ascii=False))
    finally:
        await t.close()


if __name__ == "__main__":
    asyncio.run(main())
