#!/usr/bin/env python3
"""Gera echofi_cred.h: a chave do ar embutida no firmware (vazia se não houver pasta).

uso: gen_cred.py <pasta com client.pem e client.key, ou ""> <saida.h>
Nunca imprime o conteúdo dos arquivos.
"""
import os
import shutil
import subprocess
import sys


def fail(msg):
    sys.exit("chave embutida: " + msg)


def read(folder, name, marker):
    path = os.path.join(folder, name)
    if not os.path.isfile(path):
        fail("falta %s na pasta de ECHOFI_CERT_DIR" % name)
    with open(path, "rb") as f:
        data = f.read().replace(b"\r\n", b"\n")
    if len(data) > 8192 or b"\0" in data or marker not in data or b"ENCRYPTED" in data:
        fail("%s não é um PEM sem senha" % name)
    return path, data


def pubkey(args):
    r = subprocess.run(["openssl"] + args, capture_output=True, stdin=subprocess.DEVNULL)
    return r.stdout if r.returncode == 0 else None


def array(name, data):
    lines = [",".join(str(b) for b in data[i:i + 24]) + "," for i in range(0, len(data), 24)]
    return "static const char %s[] = {\n%s0};\n" % (name, "".join(l + "\n" for l in lines))


def main():
    folder, out = sys.argv[1], sys.argv[2]
    pem = key = b""
    if folder:
        pem_path, pem = read(folder, "client.pem", b"-----BEGIN CERTIFICATE-----")
        key_path, key = read(folder, "client.key", b"PRIVATE KEY-----")
        if shutil.which("openssl"):
            a = pubkey(["x509", "-in", pem_path, "-pubkey", "-noout"])
            b = pubkey(["pkey", "-in", key_path, "-pubout"])
            if not a or a != b:
                fail("client.pem e client.key não formam um par")
    fd = os.open(out, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        f.write("/* gerado por build.sh (tools/gen_cred.py); NÃO commitar */\n")
        f.write(array("echofi_cred_pem", pem) + array("echofi_cred_key", key))


if __name__ == "__main__":
    main()
