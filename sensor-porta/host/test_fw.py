#!/usr/bin/env python3
"""Testa a atualização assinada no PC, com o código e o mbedTLS (mesma configuração) do firmware.

  python3 test_fw.py [arquivo.rbl]     (sem arquivo, usa um .rbl de mentira de 300 KB)
Precisa de cc, openssl e das fontes do mbedTLS 2.28.5 (baixadas pelo ../build.sh em
../work/OpenBK7231T_App/output/mbedtls-2.28.5, ou MBEDTLS_SRC=<pasta>). Cria chaves só de teste.
"""
import base64
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
CORE = os.path.join(HERE, "..", "overlay")
SIGNER = os.path.join(HERE, "..", "tools", "assinar.py")
SRC = os.environ.get("MBEDTLS_SRC", os.path.join(HERE, "..", "work", "OpenBK7231T_App", "output", "mbedtls-2.28.5"))
MBED = "asn1parse asn1write bignum constant_time ecdsa ecp ecp_curves hmac_drbg md platform_util sha1 sha256 sha512".split()


def sh(*cmd, **kw):
    return subprocess.run(cmd, check=True, capture_output=True, **kw).stdout


def keypair(tmp, name):
    key, pub = os.path.join(tmp, name + ".key"), os.path.join(tmp, name + ".pub")
    sh("openssl", "ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", key)
    sh("openssl", "ec", "-in", key, "-pubout", "-out", pub)
    raw = os.path.join(tmp, name + ".raw")
    with open(raw, "wb") as f:
        f.write(sh("openssl", "ec", "-in", key, "-pubout", "-outform", "DER")[-65:])
    return key, pub, raw


def fake_rbl(n):
    body = bytes((i * 131 + (i >> 8)) & 255 for i in range(n))
    head = bytearray(96)
    head[:4] = b"RBL\0"
    struct.pack_into("<I", head, 88, len(body))
    return bytes(head) + body


def main():
    fails = 0
    with tempfile.TemporaryDirectory() as tmp:
        exe = os.path.join(tmp, "test_fw")
        sh(os.environ.get("CC", "cc"), "-std=gnu99", "-O1", "-Wall", "-Werror=implicit-function-declaration",
           "-fsanitize=address,undefined", "-o", exe,
           "-DMBEDTLS_CONFIG_FILE=\"echofi_mbedtls_config.h\"", "-I" + CORE, "-I" + os.path.join(SRC, "include"),
           os.path.join(HERE, "test_fw.c"), os.path.join(CORE, "echofi", "echofi_fw.c"),
           *[os.path.join(SRC, "library", m + ".c") for m in MBED])
        key, pub, raw = keypair(tmp, "teste")
        other_key, other_pub, _ = keypair(tmp, "outra")

        def path(name, data):
            p = os.path.join(tmp, name)
            with open(p, "wb") as f:
                f.write(data)
            return p

        rbl = open(sys.argv[1], "rb").read() if len(sys.argv) > 1 else fake_rbl(300000)
        plain = path("fw.rbl", rbl)

        def signed(source, k, p, name):
            out = os.path.join(tmp, name)
            sh(sys.executable, SIGNER, "assinar", source, "--chave", k, "--publica", p, "--saida", out)
            return open(out, "rb").read()

        good = signed(plain, key, pub, "ok.rbl")
        n = len(good)

        def case(label, data, want, *args, k=raw):
            nonlocal fails
            r = subprocess.run([exe, k or "-", path("case.bin", data), *args], capture_output=True, text=True)
            got = r.stdout.strip() or "saiu %d: %s" % (r.returncode, r.stderr.strip()[:600])
            ok = got == want
            fails += not ok
            print("%s %-44s %s" % ("ok  " if ok else "FALHA", label, got))

        def flip(off, mask=1):
            d = bytearray(good)
            d[off] ^= mask
            return bytes(d)

        def refused(code, why):
            return "%d %s applied=0 fs=ok flash=ok" % (code, why)

        yes = "200 ok applied=1 fs=ok flash=ok"
        for chunk in (1, 7, 512, 2048):
            case("imagem válida, pedaços de %d" % chunk, good, yes, "chunk=%d" % chunk)
        for extra in (0, 1, 95, 96, 4095, 4096 - 76 - 96):
            small = signed(path("s.rbl", fake_rbl(8192 - 96 + extra)), key, pub, "s%d.rbl" % extra)
            case("válida, %d bytes" % len(small), small, yes)
        sig = "assinatura nao confere"
        for label, off in (("no cabeçalho", 20), ("no fim do 1º setor", 4095), ("no 2º setor", 4096),
                           ("no meio", n // 2), ("no último byte da imagem", n - 77), ("na assinatura r", n - 64),
                           ("na assinatura s", n - 1)):
            case("alterada " + label, flip(off), refused(403, sig))
        case("alterada no nível (1 -> 3)", flip(n - 72, 2), refused(403, sig))
        case("alterada no tamanho do rodapé", flip(n - 68), refused(403, "arquivo sem assinatura"))
        case("sem a marca RBL", flip(0), refused(403, "nao e um arquivo .rbl"))
        case("sem assinatura", rbl, refused(403, "arquivo sem assinatura"))
        case("assinada por outra chave", signed(plain, other_key, other_pub, "outra.rbl"), refused(403, sig))
        for cut in (n - 1, n - 76, n // 2, 4096, 100):
            case("conexão caiu em %d" % cut, good, refused(403, "envio incompleto"), "cut=%d" % cut)
        case("arquivo truncado (perdeu 1 byte)", good[:-1], refused(403, "arquivo sem assinatura"))
        case("arquivo truncado (metade)", good[:n // 2], refused(403, "arquivo sem assinatura"))
        case("arquivo truncado (50 bytes)", good[:50], refused(403, "nao e um arquivo .rbl"))
        case("bytes a mais depois da assinatura", good + b"x", refused(403, "arquivo sem assinatura"))
        case("maior que a área antes do LittleFS", fake_rbl(679936), refused(413, "tamanho invalido"))
        case("Content-Length gigante", good, refused(413, "tamanho invalido"), "len=900000")
        case("memória grava errado no meio", good, refused(403, sig), "bad=%d" % (n // 2))
        case("memória grava errado no cabeçalho", good, refused(403, "falha na memoria"), "bad=10")
        case("cabeçalho ignorado uma vez: regrava", good, yes, "drop=1")
        case("cabeçalho ignorado duas vezes: regrava", good, yes, "drop=2")
        small = signed(path("d.rbl", fake_rbl(2000)), key, pub, "d-ok.rbl")
        case("cabeçalho ignorado, arquivo de 1 setor", small, yes, "drop=1")
        case("cabeçalho sempre ignorado", good, refused(403, "falha na memoria"), "drop=3")
        case("nível antigo bloqueado", good, refused(403, "versao antiga bloqueada"), "level=2")
        case("outra atualização em curso", good, refused(409, "outra atualizacao em curso ou sem memoria"), "busy=1")
        case("ensaio: válida", good, yes, "trial=1")
        case("ensaio: sem assinatura aplica e avisa", rbl, "200 arquivo sem assinatura applied=1 fs=ok flash=ok", "trial=1")
        case("ensaio: outra chave aplica e avisa", signed(plain, other_key, other_pub, "outra.rbl"),
             "200 " + sig + " applied=1 fs=ok flash=ok", "trial=1")
        case("sem chave no firmware: aceita como antes", rbl, "200 nao verificada applied=1 fs=ok flash=ok", k=None)
        case("sem chave no firmware: conexão caiu", rbl, refused(403, "envio incompleto"), "cut=5000", k=None)

        # baixado pelo próprio sensor: a marca "EFV1" assinada tem de dizer a versão pedida
        marked = signed(path("v.rbl", rbl + b"EFV1" + struct.pack("<I", 7)), key, pub, "v-ok.rbl")
        wrong = "versao diferente da pedida"
        case("versão: a pedida (e o envio pela página aceita a marca)", marked, yes, "ota=7")
        case("versão: envio pela página ignora a marca", marked, yes)
        case("versão: outra", marked, refused(403, wrong), "ota=8")
        case("versão: arquivo sem a marca", good, refused(403, wrong), "ota=7")
        case("versão: no ensaio também não aplica", marked, refused(403, wrong), "ota=8", "trial=1")
        case("versão: sem chave no firmware não aplica", marked, refused(403, sig), "ota=7", k=None)
        case("versão: download cortado", marked, refused(403, "envio incompleto"), "ota=7", "cut=%d" % (len(marked) // 2))

        def signer_refuses(label, *args):
            nonlocal fails
            r = subprocess.run([sys.executable, SIGNER, "assinar", *args], capture_output=True)
            ok = r.returncode != 0
            fails += not ok
            print("%s %s" % ("ok  " if ok else "FALHA", label))

        out = os.path.join(tmp, "no.rbl")
        signer_refuses("assinador recusa chave que não é a do firmware", plain, "--chave", other_key, "--publica", pub, "--saida", out)
        signer_refuses("assinador recusa assinar duas vezes", os.path.join(tmp, "ok.rbl"), "--chave", key, "--publica", pub, "--saida", out)
        signer_refuses("assinador recusa arquivo que não é .rbl", path("x.bin", b"a" * 500), "--chave", key, "--publica", pub, "--saida", out)
        signer_refuses("assinador recusa chave dentro do repositório", plain, "--chave", os.path.join(HERE, "x.key"), "--publica", pub, "--saida", out)
    print("%d falhas" % fails)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
