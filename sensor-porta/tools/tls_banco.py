#!/usr/bin/env python3
"""Confere, no PC, o que o banco do Firebase aceita no TLS 1.2 (não envia nenhum dado).

uso: python tls_banco.py
Usa a mesma raiz do firmware (echofi_cloud_cfg.h) e as mesmas suítes e versão.
"""
import os
import re
import socket
import ssl

cfg = open(os.path.join(os.path.dirname(os.path.abspath(__file__)),
                        "..", "overlay", "echofi", "echofi_cloud_cfg.h"), encoding="utf-8").read()
HOST = re.search(r'ECHOFI_FB_DB_HOST "([^"]+)"', cfg).group(1)
ROOT = "".join(l + "\n" for l in re.findall(r'^"(.*)\\n"$', cfg, re.M))

for nome, suites in (("antes (só ECDSA)", "ECDHE-ECDSA-AES128-GCM-SHA256"),
                     ("agora (ECDSA e RSA)", "ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-RSA-AES128-GCM-SHA256")):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)  # confere certificado e nome
    ctx.load_verify_locations(cadata=ROOT)
    ctx.minimum_version = ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.set_ciphers(suites)
    try:
        with socket.create_connection((HOST, 443), 10) as s, ctx.wrap_socket(s, server_hostname=HOST) as t:
            emissor = dict(x[0] for x in t.getpeercert()["issuer"])["commonName"]
            print("%s: OK, %s, emissor %s" % (nome, t.cipher()[0], emissor))
    except OSError as e:
        print("%s: FALHOU: %s" % (nome, e))
