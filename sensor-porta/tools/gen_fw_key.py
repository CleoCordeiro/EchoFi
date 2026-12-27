#!/usr/bin/env python3
"""Gera echofi_fw_key.h: a chave PÚBLICA que o firmware exige nas atualizações.

uso: gen_fw_key.py <assinatura.pub ou ""> <nível> <ensaio 0|1> <saida.h>
Sem chave, o firmware aceita qualquer .rbl (como antes).
"""
import base64
import sys

# início fixo do SubjectPublicKeyInfo de uma chave P-256 com ponto não comprimido
SPKI = bytes.fromhex("3059301306072a8648ce3d020106082a8648ce3d030107034200")


def point(path):
    text = open(path, encoding="ascii").read()
    if "PRIVATE" in text:
        sys.exit("atualização assinada: %s é uma chave PRIVADA; aqui vai só a pública" % path)
    der = base64.b64decode("".join(l for l in text.splitlines() if l and not l.startswith("-")))
    if len(der) != 91 or not der.startswith(SPKI) or der[26] != 4:
        sys.exit("atualização assinada: %s não é uma chave pública P-256" % path)
    return der[26:]


if __name__ == "__main__":
    pub, level, trial, out = sys.argv[1:]
    with open(out, "w") as o:
        o.write("/* gerado por build.sh */\n#define ECHOFI_FW_LEVEL %uu\n#define ECHOFI_FW_TRIAL %d\n" % (int(level), int(trial)))
        if pub:
            o.write("static const uint8_t echofi_fw_key[65] = {%s};\n" % ",".join(map(str, point(pub))))
            o.write("#define ECHOFI_FW_KEY echofi_fw_key\n#define ECHOFI_FW_HAS_KEY 1\n")
        else:
            o.write("#define ECHOFI_FW_KEY ((const uint8_t *)0)\n#define ECHOFI_FW_HAS_KEY 0\n")
