#!/usr/bin/env python3
"""Servidor de desenvolvimento da página de configuração: serve o MESMO
overlay/echofi/web/index.html e imita a API do firmware com dados falsos.
Não fala com nenhum aparelho real.   python3 portal_dev.py [porta]"""
import json, os, sys, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

PAGE = os.path.join(os.path.dirname(__file__), "..", "overlay", "echofi", "web", "index.html")
state = {
    "cfg": {"di": "", "ip": "", "port": 49154, "wait_s": 180, "retry_s": 60, "max_tries": 3},
    "cert": {"pem": False, "key": False}, "test": {"state": "idle", "text": ""},
    "opened": time.time() - 80, "ssid": "minhaRede", "saved": 0, "posts": [],
}
AIRS = [
    {"di": "225bf7d8-fa3e-d7e1-51a1-00b959ff9d22", "ip": "192.168.1.106", "port": 49154, "name": "Suíte"},
    {"di": "e296de9c-34bf-e69a-6e16-e728c87fef44", "ip": "192.168.1.124", "port": 49154, "name": "Escritório"},
]
WIFI_HTML = ("<html><body><table><tr><th>SSID</th><th>Channel</th><th>Signal</th><th>Security</th></tr>"
             "<tr><td>minhaRede</td><td>6</td><td>-58</td><td>WPA2</td></tr>"
             "<tr><td>minhaRede_Visita</td><td>11</td><td>-71</td><td>WPA2</td></tr>"
             "<tr><td>&lt;img src=x onerror=alert(1)&gt;</td><td>1</td><td>-80</td><td>WPA2</td></tr></table></body></html>")

class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def send(self, code, body, ctype="application/json"):
        b = body if isinstance(body, bytes) else body.encode()
        self.send_response(code); self.send_header("Content-Type", ctype + "; charset=utf-8")
        self.send_header("Content-Length", str(len(b))); self.end_headers(); self.wfile.write(b)
    def do_GET(self):
        u = urlparse(self.path)
        if u.path in ("/", "/echofi"): return self.send(200, open(PAGE, "rb").read(), "text/html")
        if u.path == "/echofi/api/state":
            return self.send(200, json.dumps({
                "door": "open", "door_s": int(time.time() - state["opened"]), "battery_mv": -1,
                "last": "", "heap": 151552, "heap_min": 123904,
                "wifi": {"ssid": state["ssid"], "ip": "192.168.1.52", "rssi": -58, "ok": True},
                "cfg": state["cfg"], "cert": state["cert"], "test": state["test"]}))
        if u.path == "/echofi/api/air/scan":
            time.sleep(0.3); return self.send(200, json.dumps({"found": AIRS}))
        if u.path == "/cfg_wifi": return self.send(200, WIFI_HTML, "text/html")
        if u.path == "/cfg_wifi_set":
            q = parse_qs(u.query); state["ssid"] = q.get("ssid", [state["ssid"]])[0]; return self.send(200, "ok", "text/html")
        self.send(404, "{}")
    def do_POST(self):
        u = urlparse(self.path); n = int(self.headers.get("Content-Length", 0)); body = self.rfile.read(n).decode()
        state["posts"].append(u.path)
        if u.path == "/echofi/api/config":
            try:
                c = json.loads(body); assert 30 <= c["wait_s"] <= 3600 and 1 <= c["max_tries"] <= 10 and 10 <= c["retry_s"] <= 600
            except Exception: return self.send(400, "{}")
            state["cfg"] = c; return self.send(200, "{}")
        if u.path in ("/api/lfs/echofi/client.pem", "/api/lfs/echofi/client.key"):
            state["cert"]["pem" if u.path.endswith("pem") else "key"] = True; state["certlen"] = len(body)
            return self.send(200, "{}")
        if u.path == "/echofi/api/air/test":
            state["test"] = {"state": "done", "text": "handshake ok · di confere · ar ligado"}; return self.send(200, "{}")
        if u.path == "/echofi/api/save": state["saved"] += 1; return self.send(200, "{}")
        self.send(404, "{}")

if __name__ == "__main__":
    ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1]) if len(sys.argv) > 1 else 8080), H).serve_forever()
