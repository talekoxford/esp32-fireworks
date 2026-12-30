import http.server, json, sys
armed = sys.argv[1] == "armed"
port = int(sys.argv[2])
html = open("/workspace/esp32-fireworks/src/index.html","rb").read()
fired = {2, 5} if armed else set()
def state():
    return {"armed": armed, "master": armed, "firing": 0, "pulse_ms": 1500, "disarm_in_s": 272 if armed else 0, "hb_timeout_s": 10,
      "channels": [{"n": i+1, "gpio": [16,17,18,19,21,22,23,25,27,32][i], "on": False, "fired": (i+1) in fired} for i in range(10)],
      "sta_connected": True, "rssi": -58, "ssid": "BlueBear", "sta_ip": "192.168.0.215", "ap_clients": 1, "ap_ip": "192.168.4.1",
      "uptime_s": 4985, "active_low": True, "fw": "1.0.0"}
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def _j(self, o, code=200):
        b = json.dumps(o).encode(); self.send_response(code); self.send_header("Content-Type","application/json"); self.end_headers(); self.wfile.write(b)
    def do_GET(self):
        if self.path.startswith("/api/state"): return self._j(state())
        self.send_response(200); self.send_header("Content-Type","text/html"); self.end_headers(); self.wfile.write(html)
    def do_POST(self):
        self._j({"ok": True, "state": state()})
http.server.ThreadingHTTPServer(("127.0.0.1", port), H).serve_forever()
