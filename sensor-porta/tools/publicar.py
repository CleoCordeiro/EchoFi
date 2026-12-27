#!/usr/bin/env python3
"""Publica uma versão do firmware para o sensor baixar pela internet (Firebase Hosting, grátis).

  publicar.py <número da execução da CI> --chave <echofi-firmware.key> [--notas "texto"] [--sem-enviar]

O arquivo vem SEMPRE da CI (gh run download), nunca de um build do seu PC: a CI não tem a chave do
ar-condicionado, então o que vai para a internet não pode contê-la. Precisa do gh (logado) e do
Firebase CLI (npm install -g firebase-tools; firebase login). Ver docs/atualizacao-pela-internet.md.
"""
import argparse
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import assinar  # noqa: E402

REPO = "CleoCordeiro/EchoFi"
PROJECT = "ecofy-479d7"
SITE = "https://%s.web.app" % PROJECT
FIREBASE = os.path.join(assinar.REPO, "firebase")


def fail(msg):
    sys.exit("publicar: " + msg)


def version_of(data):
    """A marca "EFV1" que o build.sh põe no fim do .rbl."""
    if len(data) < 104 or data[-8:-4] != b"EFV1":
        fail("este firmware é antigo: não tem a marca de versão")
    return struct.unpack("<I", data[-4:])[0]


def published():
    try:
        with urllib.request.urlopen(SITE + "/fw/bk7238.json", timeout=20) as r:
            return int(json.load(r)["version"])
    except urllib.error.HTTPError as e:
        if e.code == 404:
            return 0
        fail("não consegui ver o que está publicado (%s)" % e)
    except (OSError, ValueError, KeyError) as e:
        fail("não consegui ver o que está publicado (%s)" % e)


def program(name):
    return shutil.which(name) or fail("%s não encontrado" % name)


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("execucao", help="número da execução do workflow sensor-porta")
    p.add_argument("--chave", required=True)
    p.add_argument("--notas", default="")
    p.add_argument("--sem-enviar", action="store_true", help="prepara firebase/public e não publica")
    a = p.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run([program("gh"), "run", "download", a.execucao, "-R", REPO, "-n", "firmware-bk7238-lean",
                        "-D", tmp], check=True)
        found = [os.path.join(d, f) for d, _, files in os.walk(tmp) for f in files if f.endswith(".rbl")]
        if len(found) != 1:
            fail("esperava um .rbl na execução, achei %d" % len(found))
        with open(found[0], "rb") as f:
            data = f.read()
    version, current = version_of(data), published()
    if version <= current:
        fail("a versão %d não é maior que a publicada (%d): suba ECHOFI_FW_VERSION em pins.env" % (version, current))
    signed, der, message = assinar.sign(data, assinar.outside_repo(a.chave), assinar.pinned_level())
    assinar.check(der, message, assinar.PUB)

    public = os.path.join(FIREBASE, "public")
    shutil.rmtree(public, ignore_errors=True)
    os.makedirs(os.path.join(public, "fw"))
    name = "bk7238-%d.rbl" % version
    with open(os.path.join(public, "fw", name), "wb") as f:
        f.write(signed)
    with open(os.path.join(public, "fw", "bk7238.json"), "w", encoding="utf-8") as f:
        json.dump({"version": version, "file": name, "size": len(signed), "notes": a.notas}, f, ensure_ascii=False)
    if a.sem_enviar:
        print("preparado em %s (nada publicado)" % public)
        return
    subprocess.run([program("firebase"), "deploy", "--only", "hosting", "--project", PROJECT], cwd=FIREBASE, check=True)
    print("publicada a versão %d (%d bytes)" % (version, len(signed)))


if __name__ == "__main__":
    main()
