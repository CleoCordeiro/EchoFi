#!/usr/bin/env python3
"""Assina o firmware do sensor. A chave privada fica só no seu PC.

  assinar.py criar-chave <pasta fora do repositório>
  assinar.py assinar <arquivo.rbl> --chave <echofi-firmware.key> [--saida <arquivo>]

Usa o openssl (o do Git para Windows serve). A senha da chave é pedida pelo
próprio openssl; este programa não a vê nem a guarda.
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
REPO = os.path.dirname(ROOT)
PUB = os.path.join(ROOT, "assinatura.pub")
LIMIT = 0x1D8000 - 0x132000  # depois disso começa o LittleFS do sensor
KEY_NAME = "echofi-firmware.key"


def fail(msg):
    sys.exit("assinar: " + msg)


def openssl():
    found = shutil.which("openssl")
    if found:
        return found
    for base in (os.environ.get("ProgramFiles", ""), os.environ.get("LOCALAPPDATA", "") + "\\Programs"):
        path = os.path.join(base, "Git", "usr", "bin", "openssl.exe")
        if os.path.isfile(path):
            return path
    fail("openssl não encontrado (instale o Git para Windows)")


def run(*args):
    if subprocess.run([openssl()] + list(args)).returncode:
        fail("o openssl recusou (senha errada?)")


def outside_repo(path):
    real = os.path.realpath(path)
    repo = os.path.realpath(REPO)
    if os.path.normcase(real + os.sep).startswith(os.path.normcase(repo + os.sep)):
        fail("a chave privada tem de ficar fora do repositório")
    return real


def pinned_level():
    for line in open(os.path.join(ROOT, "pins.env"), encoding="utf-8"):
        if line.startswith("ECHOFI_FW_LEVEL="):
            return int(line.split("=")[1])
    fail("pins.env sem ECHOFI_FW_LEVEL")


def raw_signature(der):
    """SEQUENCE { INTEGER r, INTEGER s } -> r||s, 32 bytes cada."""
    i, out = 2 if der[1] < 0x80 else 3, b""
    for _ in range(2):
        n = der[i + 1]
        out += int.from_bytes(der[i + 2:i + 2 + n], "big").to_bytes(32, "big")
        i += 2 + n
    return out


def sign(data, key, level):
    """Devolve (arquivo assinado, assinatura DER, bytes assinados)."""
    if len(data) < 96 or data[:4] != b"RBL\0":
        fail("o arquivo não é um .rbl")
    if struct.unpack_from("<I", data, 88)[0] > len(data) - 96:
        fail("o .rbl está incompleto")
    if data[-76:-72] == b"EFS1" and struct.unpack_from("<I", data, len(data) - 68)[0] == len(data) - 76:
        fail("o arquivo já está assinado")
    if len(data) + 76 > LIMIT:
        fail("o firmware é grande demais para o sensor")
    head = b"EFS1" + struct.pack("<II", level, len(data))
    with tempfile.TemporaryDirectory() as tmp:
        msg, sig = os.path.join(tmp, "msg"), os.path.join(tmp, "sig")
        with open(msg, "wb") as f:
            f.write(data + head)
        run("dgst", "-sha256", "-sign", key, "-out", sig, msg)
        with open(sig, "rb") as f:
            der = f.read()
    return data + head + raw_signature(der), der, data + head


def check(der, message, pub):
    """A assinatura tem de conferir com a chave pública que vai no firmware."""
    with tempfile.TemporaryDirectory() as tmp:
        msg, sig = os.path.join(tmp, "msg"), os.path.join(tmp, "sig")
        for path, content in ((msg, message), (sig, der)):
            with open(path, "wb") as f:
                f.write(content)
        r = subprocess.run([openssl(), "dgst", "-sha256", "-verify", pub, "-signature", sig, msg],
                           capture_output=True)
    if r.returncode:
        fail("esta chave não é a do firmware (%s): o sensor recusaria o arquivo" % pub)


def create(folder):
    folder = outside_repo(folder)
    os.makedirs(folder, exist_ok=True)
    key = os.path.join(folder, KEY_NAME)
    if os.path.exists(key) or os.path.exists(PUB):
        fail("já existe uma chave (%s ou %s): não vou sobrescrever" % (key, PUB))
    with tempfile.TemporaryDirectory(dir=folder) as tmp:
        plain = os.path.join(tmp, "k")
        run("ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", plain)
        print("Escolha uma senha para a chave (o openssl vai pedir duas vezes).")
        run("pkcs8", "-topk8", "-v2", "aes-256-cbc", "-in", plain, "-out", key)
        run("ec", "-in", plain, "-pubout", "-out", PUB)
    print("Chave privada: %s  (faça uma cópia fora deste PC)" % key)
    print("Chave pública: %s  (pode ir para o repositório)" % PUB)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("criar-chave").add_argument("pasta")
    s = sub.add_parser("assinar")
    s.add_argument("rbl")
    s.add_argument("--chave", required=True)
    s.add_argument("--saida")
    s.add_argument("--publica", default=PUB, help="chave pública do firmware (padrão: %(default)s)")
    a = p.parse_args()
    if a.cmd == "criar-chave":
        return create(a.pasta)
    if not os.path.isfile(a.publica):
        fail("falta %s" % a.publica)
    with open(a.rbl, "rb") as f:
        data = f.read()
    signed, der, message = sign(data, outside_repo(a.chave), pinned_level())
    check(der, message, a.publica)
    out = a.saida or os.path.splitext(a.rbl)[0] + "-assinado.rbl"
    with open(out, "wb") as f:
        f.write(signed)
    print("assinado: %s (%d bytes)" % (out, len(signed)))


if __name__ == "__main__":
    main()
