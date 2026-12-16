#!/usr/bin/env python3
"""The Saturn's game on Discord: what the SAROO is playing shows on your profile, as a PC game's does.

Discord takes a game's presence only from a program on the computer where Discord is open (its local IPC, as
RetroArch and the MiSTer's do), so this runs there and asks the Link what the Saturn is doing (GET /api/now) every
few seconds. On the profile and in the members list: "Playing <the game>", its RetroAchievements icon, the time
since it started, the game's own line of what is going on (RetroAchievements' rich presence, "Lap 3, 1st place"),
achievements unlocked of all with the points, a new unlock for a minute, and buttons to the game's page and the
player's profile on RetroAchievements. In the SAROO's menu: "In the SAROO's menu". Saturn off, Link away or
Discord closed: nothing shows, and it waits for them.

  tools/discord.py                     run here (Ctrl-C stops)
  tools/discord.py --link 192.168.1.7  the Link at that address (default: saroolink.local, or $SAROO_LINK)
  tools/discord.py --install           start it with the computer (macOS, Linux, Windows); --uninstall undoes it
  tools/discord.py --check             the presence made from known answers, nothing sent

Nothing to sign in to: Discord's open app is who it shows the game for. Only the standard library.
"""
import argparse, json, locale, os, platform, shutil, socket, struct, sys, time, urllib.request, uuid
from pathlib import Path

CLIENT_ID = "1582898179614048408"  # the "SAROO Link" application on Discord (its name and icon; no secret)
ICON = "https://99retro.github.io/saroo-link/icon.png"
SITE = "https://github.com/99retro/saroo-link"
EVERY = 5         # seconds between two questions to the Link
UNLOCK_SHOWN = 60  # seconds a new achievement stays on the presence
TEXTS = {
    "en": {"menu": "In the SAROO's menu", "picking": "Picking a game", "playing": "Sega Saturn",
           "achievements": "{u}/{t} achievements · {p} points", "unlocked": "Unlocked {title} (+{p})",
           "no_set": "Not on RetroAchievements", "game_page": "Game on RetroAchievements", "profile": "{user} on RetroAchievements",
           "site": "SAROO Link", "small": "Sega Saturn · SAROO Link"},
    "pt": {"menu": "No menu do SAROO", "picking": "Escolhendo um jogo", "playing": "Sega Saturn",
           "achievements": "{u}/{t} conquistas · {p} pontos", "unlocked": "Desbloqueou {title} (+{p})",
           "no_set": "Sem conquistas no RetroAchievements", "game_page": "Jogo no RetroAchievements", "profile": "{user} no RetroAchievements",
           "site": "SAROO Link", "small": "Sega Saturn · SAROO Link"},
}


def cut(text, n=128):
    """Discord's limits: 2 to n characters."""
    text = " ".join(str(text).split())
    return (text[: n - 1] + "…" if len(text) > n else text) if len(text) >= 2 else ""


def presence(now, t, started, clock=None):
    """The activity for Discord from the Link's /api/now (None: nothing to show). started: when this game was first
    seen here, for a Link that does not know the time."""
    clock = clock or time.time()
    if now.get("where") == "menu":
        return {"type": 0, "details": t["menu"], "state": t["picking"], "assets": {"large_image": ICON, "large_text": t["small"]},
                "buttons": [{"label": t["site"], "url": SITE}]}
    if now.get("where") != "game":
        return None
    ra, game = now.get("ra", {}), now.get("game") or t["playing"]
    unlock = ra.get("unlock", {})
    if unlock.get("title") and unlock.get("at") and clock - unlock["at"] < UNLOCK_SHOWN:
        state = t["unlocked"].format(title=unlock["title"], p=unlock.get("points", 0))
    elif ra.get("presence"):
        state = ra["presence"]
    elif ra.get("total"):
        state = t["achievements"].format(u=ra["unlocked"], t=ra["total"], p=ra.get("points", 0))
    elif ra.get("id"):
        state = t["no_set"]
    else:
        state = t["playing"]
    assets = {"large_image": ra.get("icon") or ICON, "large_text": cut(game), "small_image": ICON,
              "small_text": cut(t["achievements"].format(u=ra["unlocked"], t=ra["total"], p=ra.get("points", 0))) if ra.get("total") else t["small"]}
    buttons = []
    if ra.get("id"):
        buttons.append({"label": t["game_page"], "url": f"https://retroachievements.org/game/{ra['id']}"})
    if ra.get("user"):
        buttons.append({"label": cut(t["profile"].format(user=ra["user"]), 32), "url": f"https://retroachievements.org/user/{ra['user']}"})
    activity = {"type": 0, "status_display_type": 2,  # the members list shows the game (details), not the app's name
                "details": cut(game), "state": cut(state) or t["playing"], "assets": assets,
                "timestamps": {"start": int((now.get("since") or started) * 1000)}}
    if buttons:
        activity["buttons"] = buttons[:2]
    return activity


# ---------------------------------------------------------------- Discord's local IPC

def ipc_paths():
    if platform.system() == "Windows":
        return [rf"\\?\pipe\discord-ipc-{i}" for i in range(10)]
    dirs = [os.environ.get(k) for k in ("XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP")] + ["/tmp"]
    dirs = [d for d in dirs if d]
    dirs += [os.path.join(d, sub) for d in list(dirs) for sub in ("app/com.discordapp.Discord", "snap.discord", ".flatpak/dev.vencord.Vesktop/xdg-run")]
    return [os.path.join(d, f"discord-ipc-{i}") for d in dirs for i in range(10)]


class Discord:
    """One connection to the Discord app: frames are op (u32 LE), length (u32 LE), JSON."""

    def __init__(self, client_id):
        self.client_id, self.pipe, self.sock = client_id, None, None

    def open(self):
        for path in ipc_paths():
            try:
                if platform.system() == "Windows":
                    self.pipe = open(path, "r+b", buffering=0)
                else:
                    s = socket.socket(socket.AF_UNIX)
                    s.settimeout(5)
                    s.connect(path)
                    self.sock = s
            except OSError:
                continue
            try:
                self.send(0, {"v": 1, "client_id": self.client_id})
                op, answer = self.read()
                if op == 1 and answer.get("evt") == "READY":
                    return True
            except (OSError, ValueError):
                pass
            self.close()
        return False

    def send(self, op, data):
        body = json.dumps(data).encode()
        frame = struct.pack("<II", op, len(body)) + body
        self.pipe.write(frame) if self.pipe else self.sock.sendall(frame)

    def _read(self, n):
        out = b""
        while len(out) < n:
            part = self.pipe.read(n - len(out)) if self.pipe else self.sock.recv(n - len(out))
            if not part:
                raise OSError("Discord closed the connection")
            out += part
        return out

    def read(self):
        op, n = struct.unpack("<II", self._read(8))
        return op, json.loads(self._read(n))

    def activity(self, activity):
        """Show it (None: show nothing). Discord's error comes back as an exception."""
        self.send(1, {"cmd": "SET_ACTIVITY", "args": {"pid": os.getpid(), "activity": activity}, "nonce": str(uuid.uuid4())})
        while True:
            op, answer = self.read()
            if op == 2:
                raise OSError(answer.get("message", "Discord closed the connection"))
            if answer.get("cmd") == "SET_ACTIVITY":
                if answer.get("evt") == "ERROR":
                    raise ValueError(answer.get("data", {}).get("message", "refused"))
                return

    def close(self):
        for f in (self.pipe, self.sock):
            try:
                f and f.close()
            except OSError:
                pass
        self.pipe = self.sock = None


# ---------------------------------------------------------------- the loop

def ask(link):
    with urllib.request.urlopen(link.rstrip("/") + "/api/now", timeout=4) as r:
        return json.loads(r.read())


def run(link, t):
    discord, shown, started, last_md5, away_since, plain = Discord(CLIENT_ID), "", time.time(), "", None, False
    while True:
        try:
            now = ask(link)
            away_since = None
        except (OSError, ValueError):
            now = {"where": "off"}
            away_since = away_since or time.time()
            if time.time() - away_since < 30:  # the Link restarting (an update): what is shown stays a little
                time.sleep(EVERY)
                continue
        if now.get("md5") != last_md5:
            last_md5, started = now.get("md5"), time.time()
        activity = presence(now, t, started)
        if activity and plain:
            activity.pop("status_display_type", None)
        wanted = json.dumps(activity, sort_keys=True)
        if wanted != shown:
            try:
                if not discord.sock and not discord.pipe and not discord.open():
                    raise OSError("Discord is not open")
                discord.activity(activity)
                shown = wanted
                print(time.strftime("%H:%M:%S"), activity and f"{activity['details']} · {activity['state']}" or "(nothing)", flush=True)
            except ValueError as e:  # an older Discord that does not know status_display_type: without it
                if not plain and activity and "status_display_type" in activity:
                    plain = True
                    continue
                print("Discord refused it:", e, flush=True)
                shown = wanted
            except OSError:
                discord.close()
                shown = ""
                time.sleep(15)  # Discord closed: look again in a while
                continue
        time.sleep(EVERY)


# ---------------------------------------------------------------- starting with the computer

def install(link, lang, undo):
    # the python3 on the PATH (Homebrew's /opt/homebrew/bin/python3): a newer Python behind the same name keeps working
    me, py = Path(__file__).resolve(), Path(shutil.which("python3") or sys.executable)
    args = [str(py), str(me), "--link", link, "--lang", lang]  # a service has no LANG: the language goes with it
    system = platform.system()
    if system == "Darwin":
        plist = Path.home() / "Library/LaunchAgents/io.github.99retro.saroo-discord.plist"
        os.system(f"launchctl unload '{plist}' 2>/dev/null")
        if undo:
            plist.unlink(missing_ok=True)
            return print("removed:", plist)
        items = "".join(f"<string>{a}</string>" for a in args)
        log = Path.home() / "Library/Logs/saroo-discord.log"
        plist.write_text(f'<?xml version="1.0" encoding="UTF-8"?>\n<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" '
                         f'"http://www.apple.com/DTDs/PropertyList-1.0.dtd">\n<plist version="1.0"><dict><key>Label</key>'
                         f'<string>io.github.99retro.saroo-discord</string><key>ProgramArguments</key><array>{items}</array>'
                         f'<key>RunAtLoad</key><true/><key>KeepAlive</key><true/><key>StandardOutPath</key><string>{log}</string>'
                         f'<key>StandardErrorPath</key><string>{log}</string></dict></plist>\n')
        os.system(f"launchctl load '{plist}'")
        print("installed:", plist, "· log:", log)
    elif system == "Linux":
        unit = Path.home() / ".config/systemd/user/saroo-discord.service"
        if undo:
            os.system("systemctl --user disable --now saroo-discord.service")
            unit.unlink(missing_ok=True)
            return print("removed:", unit)
        unit.parent.mkdir(parents=True, exist_ok=True)
        unit.write_text("[Unit]\nDescription=SAROO Link on Discord\n\n[Service]\nExecStart=" + " ".join(f'"{a}"' for a in args) +
                        "\nRestart=always\nRestartSec=10\n\n[Install]\nWantedBy=default.target\n")
        os.system("systemctl --user daemon-reload && systemctl --user enable --now saroo-discord.service")
        print("installed:", unit)
    elif system == "Windows":
        start = Path(os.environ["APPDATA"]) / "Microsoft/Windows/Start Menu/Programs/Startup/saroo-discord.cmd"
        if undo:
            start.unlink(missing_ok=True)
            return print("removed:", start)
        pyw = py.with_name("pythonw.exe") if py.with_name("pythonw.exe").exists() else py
        start.write_text(f'@start "" "{pyw}" "{me}" --link {link} --lang {lang}\r\n')
        os.startfile(start)
        print("installed:", start)
    else:
        sys.exit(f"--install does not know {system}: run it by hand")


def check():
    t, at = TEXTS["pt"], 1781600000
    assert presence({"where": "off"}, t, at) is None
    assert presence({"where": "menu"}, t, at)["details"] == "No menu do SAROO"
    game = {"where": "game", "game": "Daytona USA", "md5": "x", "since": at - 60, "ra": {
        "user": "hudsonbrendon", "id": 9, "icon": "https://media.retroachievements.org/Images/1.png", "presence": "",
        "unlocked": 12, "total": 45, "points": 230, "unlock": {"title": "", "points": 0, "at": 0}}}
    a = presence(game, t, at, clock=at)
    assert a["details"] == "Daytona USA" and a["state"] == "12/45 conquistas · 230 pontos", a
    assert a["timestamps"]["start"] == (at - 60) * 1000 and a["assets"]["large_image"].endswith("/1.png")
    assert [b["url"] for b in a["buttons"]] == ["https://retroachievements.org/game/9", "https://retroachievements.org/user/hudsonbrendon"]
    game["ra"]["presence"] = "Lap 3, 1st place"
    assert presence(game, t, at, clock=at)["state"] == "Lap 3, 1st place"
    game["ra"]["unlock"] = {"title": "Pole Position", "points": 10, "at": at - 5}
    assert presence(game, t, at, clock=at)["state"] == "Desbloqueou Pole Position (+10)"
    assert presence(game, t, at, clock=at + 120)["state"] == "Lap 3, 1st place"  # a minute later, back to the game's line
    plain = {"where": "game", "game": "Coup", "md5": "y", "since": 0, "ra": {"id": 0, "total": 0, "user": ""}}
    b = presence(plain, t, at, clock=at)
    assert b["state"] == "Sega Saturn" and "buttons" not in b and b["timestamps"]["start"] == at * 1000
    assert len(cut("x" * 300)) == 128 and cut("a") == ""
    if platform.system() != "Windows":  # the IPC against a Discord of our own: the handshake, an activity, a refusal
        import tempfile, threading
        with tempfile.TemporaryDirectory() as d:
            server = socket.socket(socket.AF_UNIX)
            server.bind(os.path.join(d, "discord-ipc-0"))
            server.listen(1)
            got = []

            def fake():
                c, _ = server.accept()
                f = Discord("")
                f.sock = c
                got.append(f.read())
                f.send(1, {"cmd": "DISPATCH", "evt": "READY", "data": {}})
                for answer in ({"cmd": "SET_ACTIVITY", "evt": None, "data": {}}, {"cmd": "SET_ACTIVITY", "evt": "ERROR", "data": {"message": "no"}}):
                    got.append(f.read())
                    f.send(1, answer)
            threading.Thread(target=fake, daemon=True).start()
            os.environ["XDG_RUNTIME_DIR"] = d
            ipc = Discord(CLIENT_ID)
            assert ipc.open()
            ipc.activity(a)
            try:
                ipc.activity(None)
                raise AssertionError("the refusal was not seen")
            except ValueError as e:
                assert str(e) == "no"
            assert got[0] == (0, {"v": 1, "client_id": CLIENT_ID}) and got[1][1]["args"]["activity"] == a and got[2][1]["args"]["activity"] is None
    print("discord: ok")


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--link", default=os.environ.get("SAROO_LINK", "http://saroolink.local"))
    p.add_argument("--lang", default=(locale.getlocale()[0] or os.environ.get("LANG", "en"))[:2].lower())
    p.add_argument("--install", action="store_true")
    p.add_argument("--uninstall", action="store_true")
    p.add_argument("--check", action="store_true")
    a = p.parse_args()
    link = a.link if "://" in a.link else "http://" + a.link
    if a.check:
        return check()
    if a.install or a.uninstall:
        return install(link, a.lang, a.uninstall)
    try:
        run(link, TEXTS.get(a.lang, TEXTS["en"]))
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
