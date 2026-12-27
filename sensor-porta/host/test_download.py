#!/usr/bin/env python3
"""Testa o download da atualização no PC: o código e a configuração do mbedTLS do firmware contra um
servidor TLS local. Precisa do mesmo que test_fw.py (fontes do mbedTLS 2.28.5)."""
import http.server
import os
import ssl
import subprocess
import sys
import tempfile
import threading

HERE = os.path.dirname(os.path.abspath(__file__))
CORE = os.path.join(HERE, "..", "overlay")
SRC = os.environ.get("MBEDTLS_SRC", os.path.join(HERE, "..", "work", "OpenBK7231T_App", "output", "mbedtls-2.28.5"))
MBED = ("aes aesni asn1parse asn1write base64 bignum cipher cipher_wrap constant_time ctr_drbg ecdh ecdsa ecp ecp_curves "
        "entropy gcm hmac_drbg md oid pem pk pk_wrap pkparse platform_util rsa rsa_internal sha1 sha256 sha512 "
        "ssl_ciphersuites ssl_cli ssl_msg ssl_tls x509 x509_crt").split()
DATA = bytes((i * 37 + (i >> 9)) & 255 for i in range(300123))


class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def do_GET(self):
        a, b = (int(x) for x in self.headers["Range"].split("=")[1].split("-"))
        body = DATA[a:b + 1]
        if self.path == "/nao":
            self.send_response(404)
            body = b"nao"
        elif self.path == "/inteiro":  # servidor que ignora o Range
            self.send_response(200)
        else:
            self.send_response(206)
            total = len(DATA) if self.path != "/muda" or a == 0 else len(DATA) + 1
            self.send_header("content-range", "bytes %d-%d/%d" % (a, a + len(body) - 1, total))
            self.send_header("x-enchimento", "x" * 900)  # cabeçalhos do tamanho dos de um CDN
        self.send_header("Content-Length", str(len(body)))
        if self.path == "/fecha":  # fecha a cada pedido: tem de reconectar
            self.close_connection = True
        self.end_headers()
        if self.path == "/corta" and a >= 8192:
            body, self.close_connection = body[:100], True
        self.wfile.write(body)


def main():
    with tempfile.TemporaryDirectory() as tmp:
        p = lambda n: os.path.join(tmp, n)
        subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1",
                        "-nodes", "-keyout", p("k.pem"), "-out", p("c.pem"), "-days", "2", "-subj", "/CN=localhost",
                        "-addext", "subjectAltName=DNS:localhost"], check=True, capture_output=True)
        with open(p("ca.h"), "w") as f:
            lines = open(p("c.pem")).read().splitlines()
            f.write("static const char echofi_fb_root_ca[] =\n%s;\n" % "".join('"%s\\n"\n' % l for l in lines))
        subprocess.run([os.environ.get("CC", "cc"), "-std=gnu99", "-O1", "-Wall", "-fsanitize=address,undefined",
                        "-DMBEDTLS_CONFIG_FILE=\"echofi_mbedtls_config.h\"", '-DECHOFI_TEST_ROOT_CA="%s"' % p("ca.h"),
                        "-I" + CORE, "-I" + os.path.join(CORE, "echofi"), "-I" + os.path.join(SRC, "include"),
                        "-o", p("t"), os.path.join(HERE, "test_download.c"), os.path.join(CORE, "echofi", "echofi_cloud.c"),
                        os.path.join(CORE, "echofi", "echofi_json.c"),
                        *[os.path.join(SRC, "library", m + ".c") for m in MBED if m != "base64"],
                        os.path.join(SRC, "library", "base64_mbedtls.c")], check=True)
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        server.handle_error = lambda *a: None
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(p("c.pem"), p("k.pem"))
        server.socket = ctx.wrap_socket(server.socket, server_side=True)
        threading.Thread(target=server.serve_forever, daemon=True).start()
        fails = 0
        for path, ok in (("/ok", True), ("/fecha", True), ("/nao", False), ("/inteiro", False), ("/muda", False),
                         ("/corta", False)):
            r = subprocess.run([p("t"), str(server.server_port), path, p("out")], capture_output=True, text=True,
                               timeout=60)
            got = open(p("out"), "rb").read()
            good = r.returncode == 0 and (r.stdout.startswith("0 ") and got == DATA if ok
                                          else r.stdout.startswith("-1 ") and len(got) < len(DATA))
            fails += not good
            print("%s %-10s %s%s" % ("ok  " if good else "FALHA", path, r.stdout.strip(), r.stderr[:500]))
        server.shutdown()
    print("%d falhas" % fails)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
