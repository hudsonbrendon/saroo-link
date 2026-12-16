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
  tools/discord.py --webhook <url>     and tell a channel too: each achievement unlocked, each game played (how long)
  tools/discord.py --install           start it with the computer (macOS, Linux, Windows); --uninstall undoes it
  tools/discord.py --check             the presence made from known answers, nothing sent

Nothing to sign in to: Discord's open app is who it shows the game for. Only the standard library.
"""
import argparse, json, locale, os, platform, plistlib, shlex, shutil, socket, struct, sys, time, urllib.parse, urllib.request, uuid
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
           "site": "SAROO Link", "small": "Sega Saturn · SAROO Link", "someone": "The Saturn",
           "hook_unlock": "🏆 {title}", "hook_unlock_text": "{user} unlocked it in **{game}** · +{p} points · {u}/{t}",
           "hook_session": "🎮 {game}", "hook_session_text": "{user} played for {dur}", "hook_session_more": ", {n} achievements unlocked"},
    "pt": {"menu": "No menu do SAROO", "picking": "Escolhendo um jogo", "playing": "Sega Saturn",
           "achievements": "{u}/{t} conquistas · {p} pontos", "unlocked": "Desbloqueou {title} (+{p})",
           "no_set": "Sem conquistas no RetroAchievements", "game_page": "Jogo no RetroAchievements", "profile": "{user} no RetroAchievements",
           "site": "SAROO Link", "small": "Sega Saturn · SAROO Link", "someone": "O Saturn",
           "hook_unlock": "🏆 {title}", "hook_unlock_text": "{user} desbloqueou em **{game}** · +{p} pontos · {u}/{t}",
           "hook_session": "🎮 {game}", "hook_session_text": "{user} jogou por {dur}", "hook_session_more": ", {n} conquistas desbloqueadas"},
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
        return {"type": 0, "status_display_type": 2, "details": t["menu"], "state": t["picking"], "assets": {"large_image": ICON, "large_text": t["small"]},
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


def duration(secs):
    secs = int(secs)
    return f"{secs // 3600} h {secs // 60 % 60:02d} min" if secs >= 3600 else f"{max(1, secs // 60)} min"


def news(before, now, session, t, clock=None):
    """What a channel hears (webhook embeds) of the change from one answer to the next: an achievement unlocked, a
    game ended (played a minute at least). session: the game that was running, as run() keeps it (start, unlocked)."""
    clock, out = clock or time.time(), []
    ra, was = now.get("ra", {}), before.get("ra", {})
    unlock, user = ra.get("unlock", {}), ra.get("user") or t["someone"]
    if before and unlock.get("title") and unlock.get("n", 0) > was.get("unlock", {}).get("n", 0):  # n: since the Link's power on
        out.append({"title": cut(t["hook_unlock"].format(title=unlock["title"]), 256), "color": 0xF5B301,
                    "description": t["hook_unlock_text"].format(user=user, game=now.get("game") or "?", p=unlock.get("points", 0),
                                                                u=ra.get("unlocked", 0), t=ra.get("total", 0)),
                    "thumbnail": {"url": unlock.get("badge") or ra.get("icon") or ICON}})
    if before.get("where") == "game" and before.get("md5") and now.get("md5") != before.get("md5") and session:
        played = clock - (before.get("since") or session["start"])
        if played >= 60:
            more = before.get("ra", {}).get("unlocked", 0) - session["unlocked"]
            text = t["hook_session_text"].format(user=was.get("user") or t["someone"], dur=duration(played))
            out.append({"title": cut(t["hook_session"].format(game=before.get("game") or "?"), 256), "color": 0x3B4FD8,
                        "description": text + (t["hook_session_more"].format(n=more) if more > 0 else ""),
                        "thumbnail": {"url": was.get("icon") or ICON}})
    return out


def post(webhook, embeds):
    """To a Discord channel's webhook (its URL: the channel's settings, Integrations)."""
    body = json.dumps({"username": "SAROO Link", "avatar_url": ICON, "embeds": embeds}).encode()
    request = urllib.request.Request(webhook, body, {"Content-Type": "application/json", "User-Agent": f"DiscordBot ({SITE}, 1)"})
    urllib.request.urlopen(request, timeout=10).close()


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
    url = urllib.parse.urlsplit(link)
    if url.hostname and url.hostname.endswith(".local"):  # IPv4 only: the AAAA question on .local waits 5 s for nobody
        ip = socket.getaddrinfo(url.hostname, url.port or 80, socket.AF_INET, socket.SOCK_STREAM)[0][4][0]
        link = url._replace(netloc=ip + (f":{url.port}" if url.port else "")).geturl()
    with urllib.request.urlopen(link.rstrip("/") + "/api/now", timeout=4) as r:
        return json.loads(r.read())


def run(link, t, webhook=None):
    discord, shown, started, last_md5, away_since, plain = Discord(CLIENT_ID), "", time.time(), "", None, False
    before, session, failed = {}, None, ""
    while True:
        try:
            now = ask(link)
            away_since = None
        except (OSError, ValueError) as e:
            if not away_since:
                print(time.strftime("%H:%M:%S"), "the Link:", e, flush=True)
            now = {"where": "off"}
            away_since = away_since or time.time()
            if time.time() - away_since < 30:  # the Link restarting (an update): what is shown stays a little
                time.sleep(EVERY)
                continue
        if now.get("md5") != last_md5:
            last_md5, started = now.get("md5"), time.time()
        if webhook:
            for embed in news(before, now, session, t):
                try:
                    post(webhook, [embed])
                except OSError as e:
                    print("the webhook refused it:", e, flush=True)
        if now.get("where") == "game" and (not session or session["md5"] != now.get("md5")):
            session = {"md5": now.get("md5"), "start": time.time(), "unlocked": now.get("ra", {}).get("unlocked", 0)}
        elif now.get("where") != "game":
            session = None
        before = now
        activity = presence(now, t, started)
        if activity and plain:
            activity.pop("status_display_type", None)
        wanted = json.dumps(activity, sort_keys=True)
        if wanted != shown:
            try:
                if not discord.sock and not discord.pipe and not discord.open():
                    raise OSError("Discord is not open")
                discord.activity(activity)
                shown, failed = wanted, ""
                print(time.strftime("%H:%M:%S"), activity and f"{activity['details']} · {activity['state']}" or "(nothing)", flush=True)
            except ValueError as e:  # an older Discord that does not know status_display_type: without it
                if not plain and activity and "status_display_type" in activity:
                    plain = True
                    continue
                print("Discord refused it:", e, flush=True)
                shown = wanted
            except OSError as e:
                if str(e) != failed:
                    failed = str(e)
                    print(time.strftime("%H:%M:%S"), "Discord:", e, flush=True)
                discord.close()
                shown = ""
                time.sleep(15)  # Discord closed: look again in a while
                continue
        time.sleep(EVERY)


# ---------------------------------------------------------------- starting with the computer

def install(link, lang, webhook, undo):
    # the python3 on the PATH (Homebrew's /opt/homebrew/bin/python3): a newer Python behind the same name keeps working
    me, py = Path(__file__).resolve(), Path(shutil.which("python3") or sys.executable)
    args = [str(py), str(me), "--link", link, "--lang", lang]  # a service has no LANG: the language goes with it
    args += ["--webhook", webhook] if webhook else []
    system = platform.system()
    if system == "Darwin":
        plist = Path.home() / "Library/LaunchAgents/io.github.99retro.saroo-discord.plist"
        os.system(f"launchctl unload '{plist}' 2>/dev/null")
        if undo:
            plist.unlink(missing_ok=True)
            return print("removed:", plist)
        # macOS keeps the home network from a python that launchd started (Local Network privacy: "No route to host"),
        # not from its own curl under its own sh: that one fetches /api/now into a folder, the python reads it there
        cache = Path.home() / "Library/Caches/saroo-link/api"
        now, part, q = cache / "now", cache / "now.part", shlex.quote
        args[args.index(link)] = cache.parent.as_uri()
        script = (f"mkdir -p {q(str(cache))}; while :; do /usr/bin/curl -4sfm 4 {q(link + '/api/now')} -o {q(str(part))} && "
                  f"mv {q(str(part))} {q(str(now))} || rm -f {q(str(now))}; sleep 5; done & " + " ".join(map(q, args)))
        log = str(Path.home() / "Library/Logs/saroo-discord.log")
        with plist.open("wb") as f:
            plistlib.dump({"Label": "io.github.99retro.saroo-discord", "ProgramArguments": ["/bin/sh", "-c", script],
                           "RunAtLoad": True, "KeepAlive": True, "StandardOutPath": log, "StandardErrorPath": log}, f)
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
        start.write_text(f'@start "" "{pyw}" "{me}" --link {link} --lang {lang}' + (f' --webhook "{webhook}"' if webhook else '') + '\r\n')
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
    # the channel: an unlock (once), then the game ending after ten minutes with two more achievements
    game["ra"]["unlock"]["n"], game["ra"]["unlock"]["badge"] = 1, "https://x/b.png"
    before = json.loads(json.dumps(game))
    before["ra"]["unlock"] = {"title": "", "points": 0, "at": 0, "n": 0}
    session = {"md5": "x", "start": at - 600, "unlocked": 10}
    e = news(before, game, session, t, clock=at)
    assert len(e) == 1 and e[0]["title"] == "🏆 Pole Position" and "Daytona USA" in e[0]["description"] and e[0]["thumbnail"]["url"] == "https://x/b.png"
    assert news(game, game, session, t, clock=at) == [] and news({}, game, None, t, clock=at) == []  # nothing new; the first answer
    e = news(game, {"where": "menu"}, session, t, clock=at)
    assert len(e) == 1 and e[0]["description"] == "hudsonbrendon jogou por 1 min, 2 conquistas desbloqueadas", e  # since: at - 60
    game["since"] = 0
    assert news(game, {"where": "menu"}, session, t, clock=at)[0]["description"].startswith("hudsonbrendon jogou por 10 min")
    assert news(game, {"where": "menu"}, {"md5": "x", "start": at - 30, "unlocked": 12}, t, clock=at) == []  # under a minute
    assert duration(3900) == "1 h 05 min"
    import http.server, threading
    heard = []

    class Hook(http.server.BaseHTTPRequestHandler):
        def do_POST(self):
            heard.append((self.headers["User-Agent"], json.loads(self.rfile.read(int(self.headers["Content-Length"])))))
            self.send_response(204)
            self.end_headers()

        def log_message(self, *a):
            pass
    hook = http.server.HTTPServer(("127.0.0.1", 0), Hook)
    threading.Thread(target=hook.handle_request, daemon=True).start()
    post(f"http://127.0.0.1:{hook.server_port}/api/webhooks/1/x", e)
    assert heard[0][0].startswith("DiscordBot (") and heard[0][1]["username"] == "SAROO Link" and heard[0][1]["embeds"] == e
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
    p.add_argument("--webhook", default=os.environ.get("SAROO_DISCORD_WEBHOOK"), help="a channel's webhook URL: unlocks and games played go there too")
    p.add_argument("--install", action="store_true")
    p.add_argument("--uninstall", action="store_true")
    p.add_argument("--check", action="store_true")
    a = p.parse_args()
    link = a.link if "://" in a.link else "http://" + a.link
    if a.check:
        return check()
    if a.install or a.uninstall:
        return install(link, a.lang, a.webhook, a.uninstall)
    try:
        run(link, TEXTS.get(a.lang, TEXTS["en"]), a.webhook)
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
