"""Serves the Link's page with a fake API, to look at it without the hardware.

    python3 tools/dev_server.py [port]     then open http://localhost:8766
The SAROO's card and its options: tools/dev_card.py.
"""
import http.server
import json
import os
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
sys.path.insert(0, os.path.join(ROOT, "scripts"))
import ui_page  # noqa: E402
import dev_saves  # noqa: E402
import dev_card  # noqa: E402

RA = {"status": "NiGHTS into Dreams...: 12/48 achievements", "user": "someone", "game": "NiGHTS into Dreams...", "tracking": True, "presence": "Stage 3, Mystic Forest, 2nd lap", "unlocked": 12,
      "total": 48, "points": 95, "unlock": {"event_type": "unlocked", "title": "Sweet Dreams", "description": "Clear Spring Valley", "points": 5, "game": "NiGHTS into Dreams..."}}
STATUS = {"clock": {"offset": -180, "now": "2026-12-15 17:40"}, "update": {"version": "0.3.1", "latest": "0.3.2", "newer": True, "auto": False, "state": ""}, "link": {"version": "0.3.1", "cart": True, "ip": "192.168.1.50", "rssi": -58, "memory": 180, "tv": "SAROO Link  http://192.168.1.50", "ra": RA},
          "ssid": "home", "ap": False, "saves": "327680 bytes copied", "mqtt": "192.168.1.2:1883 connected", "mqtt_host": "192.168.1.2",
          "netlink": {"fpga": False, "state": "idle", "peer": "", "port": 1337},
          "cart_info": "FPGA  : 5253 1205\nlink  : stock v0.9 + module\nagent : in place (1), games started 1, snapshots 5121",
          "log": "SAROO Link 0.3.1\nwifi: home 192.168.1.50\ncart: SAROO connected\nsaves: 327680 bytes copied\nra: logged in as someone\n"}
GAMES = {"scanning": False, "games": [{"name": "NiGHTS Into Dreams", "product": "MK-81020", "id": 14527, "set": True, "gid": "MK-81020  V1.000"}, {"name": "Guardian Heroes", "product": "MK-81035", "id": 14513, "set": True, "gid": "MK-81035  V1.000"},
                                        {"name": "Radiant Silvergun", "product": "T-32902G", "id": 0, "set": False, "gid": "T-32902G  V1.004"}, {"name": "Sonic R", "product": "MK-81800", "id": 14549, "set": True, "gid": "MK-81800  V1.001"},
                                        {"name": "The King of Fighters '95", "product": "", "id": 0, "set": False, "gid": ""}]}
for n, g in enumerate(GAMES["games"][:4]):
    g["md5"] = "%032x" % (n + 1)
PLAYED = {"%032x" % 1: {"secs": 12600, "last": 1781550000, "fav": True}, "%032x" % 4: {"secs": 1500, "last": 1781460000, "fav": False}}


class Handler(http.server.BaseHTTPRequestHandler):
    def send(self, body, kind):
        body = body if isinstance(body, bytes) else body.encode()
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if dev_saves.get(self.path):
            self.send(dev_saves.get(self.path), "application/json")
        elif self.path == "/api/status":
            self.send(json.dumps(STATUS), "application/json")
        elif self.path == "/api/achievements":
            self.send(json.dumps([{"title": "Wake Up", "description": "Finish Spring Valley", "points": 5, "unlocked": True, "progress": "", "percent": 0, "bucket": "Unlocked", "badge": "/api/cover"},
                                  {"title": "Ideya Collector", "description": "Collect 100 blue chips", "points": 10, "unlocked": False, "progress": "62/100", "percent": 62, "bucket": "Almost There", "badge": "/api/cover"}]), "application/json")
        elif self.path.startswith("/api/cheats"):
            self.send("Infinite Night Time\n1602A2B4 0E10\nMax Score\n# 1602A2C0 FFFF\n", "text/plain; charset=utf-8")
        elif self.path.startswith("/lang/"):
            self.send(ui_page.langs(ROOT)[self.path[6:-5]], "application/json; charset=utf-8")
        elif self.path == "/api/played":
            self.send(json.dumps(PLAYED), "application/json")
        elif self.path == "/api/games":
            self.send(json.dumps(GAMES), "application/json")
        elif self.path == "/api/settings":
            self.send(json.dumps({"sort_mode": 1, "auto_update": 0, "music": 1, "background": 2}), "application/json")
        elif self.path.startswith("/api/cover"):  # a made-up picture: 64 shades of a gradient
            palette = b"".join(bytes([n * 4, 80, 255 - n * 4, 0]) for n in range(64)) + bytes(768)
            self.send(bytes([128, 0, 128, 0]) + palette + bytes((x + y) // 4 for y in range(128) for x in range(128)), "application/octet-stream")
        else:  # ?sheet: the first game's sheet open, for a screenshot
            extra = b"<script>setTimeout(() => game_open(GAMES_FAKE[0]), 1500)</script>" if "?sheet" in self.path else b""
            self.send(ui_page.page(ROOT).encode().replace(b"</body>", extra.replace(b"GAMES_FAKE", b"%s" % json.dumps(GAMES["games"]).encode()) + b"</body>"), "text/html; charset=utf-8")

    def do_POST(self):
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        print("POST", self.path, body[:200])
        self.send(dev_saves.post(self.path, body) or "ok", "text/plain")


if __name__ == "__main__":
    port = int(sys.argv[1]) if len(sys.argv) > 1 and sys.argv[1].isdigit() else 8766
    dev_card.install(Handler, STATUS)
    print("http://localhost:%d" % port)
    http.server.ThreadingHTTPServer(("127.0.0.1", port), Handler).serve_forever()
