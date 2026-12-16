#!/usr/bin/env python3
"""The games' videos and texts for the menu's sheet (A on a game in the list): ScreenScraper's, made small for the
Saturn and put on the card through the Link, as /SAROO/video/<the game's folder>.ssv and .<language>.txt (pt, en...: one a language ScreenScraper has).

  tools/videos.py                                    every game on the card without a video yet
  tools/videos.py --only "Daytona USA"               one game (again, even with a video)
  tools/videos.py --only "Daytona USA" --file a.mp4  a video of your own for it
  tools/videos.py --check                            the converter, on a test picture, nothing sent

ScreenScraper wants a developer (SS_DEVID, SS_DEVPASS: asked on its forum) and a member (SS_USER, SS_PASS), from
the environment or ~/.saroo-ss.env. Each game is asked once: the answers and the videos stay in
~/.cache/saroo-link. Needs ffmpeg. Nothing is sent to the card while a game runs (the Link refuses).

.ssv, big-endian: "SSV1", width, height, frames a second, frames (u16 each), zeros to 0x20, 256 colours (r, g, b)
to 0x320, then the frames, a byte a pixel. The menu (menu/src/link_menu.c, video_open) reads it a frame at a time.
"""
import argparse, html, json, os, re, struct, subprocess, sys, tempfile, urllib.error, urllib.parse, urllib.request
from pathlib import Path

W, H, FPS, SECONDS = 128, 96, 15, 20  # the cover's box is 128 wide; 4:3 under it. 15 fps: every 4th field
CACHE = Path.home() / ".cache" / "saroo-link"
LINK = os.environ.get("SAROO_LINK", "http://saroolink.local")
API = "https://api.screenscraper.fr/api2/"
SATURN = 22  # ScreenScraper's system id


def env():
    f = Path.home() / ".saroo-ss.env"
    if f.exists():
        for line in f.read_text().splitlines():
            k, _, v = line.partition("=")
            if k.strip() and v and k.strip() not in os.environ:
                os.environ[k.strip()] = v.strip()


def ssv(src, out, start=0):
    """A video file to .ssv bytes: SECONDS of it from start, W x H, one palette of 256 colours for all of it."""
    scale = f"fps={FPS},scale={W}:{H}:force_original_aspect_ratio=decrease,pad={W}:{H}:(ow-iw)/2:(oh-ih)/2"
    with tempfile.TemporaryDirectory() as d:
        pal, raw = Path(d) / "pal.png", Path(d) / "f.raw"
        cut = ["-ss", str(start), "-t", str(SECONDS), "-i", str(src)]
        run = lambda *a: subprocess.run(["ffmpeg", "-v", "error", "-y", *a], check=True)
        run(*cut, "-vf", scale + ",palettegen=max_colors=256:stats_mode=full", str(pal))
        run(*cut, "-i", str(pal), "-lavfi", scale + "[v];[v][1:v]paletteuse=dither=bayer:bayer_scale=3", "-f", "rawvideo", "-pix_fmt", "pal8", str(raw))
        colours = subprocess.run(["ffmpeg", "-v", "error", "-i", str(pal), "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], check=True, capture_output=True).stdout
        frames = raw.read_bytes()
    colours = colours[:768].ljust(768, b"\0")  # palettegen's 16x16: pixel i is colour i
    step = W * H + 1024 if len(frames) % (W * H + 1024) == 0 else W * H  # pal8 frames may carry their palette after them
    n = len(frames) // step
    assert n, "no frames"
    body = b"".join(frames[i * step:i * step + W * H] for i in range(n))
    data = b"SSV1" + struct.pack(">HHHH", W, H, FPS, n) + bytes(0x20 - 12) + colours + body
    Path(out).write_bytes(data)
    return data


def check():
    """The converter on ffmpeg's test picture: the header and the sizes the menu expects."""
    with tempfile.TemporaryDirectory() as d:
        src, out = Path(d) / "t.mp4", Path(d) / "t.ssv"
        subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc2=size=320x240:rate=30", "-t", "3", str(src)], check=True)
        data = ssv(src, out)
        w, h, fps, n = struct.unpack(">HHHH", data[4:12])
        assert data[:4] == b"SSV1" and (w, h, fps) == (W, H, FPS), (w, h, fps)
        assert n == 3 * FPS, n
        assert len(data) == 0x320 + n * W * H
        assert len(set(data[0x320:0x320 + W * H])) > 16, "one colour: the palette went wrong"
    print("videos: ok")


def get(url, data=None, method=None, timeout=60):
    r = urllib.request.Request(url, data=data, method=method, headers={"User-Agent": "SAROO-Link"})
    with urllib.request.urlopen(r, timeout=timeout) as f:
        return f.read()


def ask_ss(game):
    """ScreenScraper's answer for a game of the card ({name, product, ...}), kept in the cache."""
    key = CACHE / "ss" / (re.sub(r"[^\w.-]", "_", game["name"]) + ".json")
    if key.exists():
        return json.loads(key.read_text())
    need = [k for k in ("SS_DEVID", "SS_DEVPASS", "SS_USER", "SS_PASS") if not os.environ.get(k)]
    if need:
        sys.exit("ScreenScraper: " + ", ".join(need) + " missing (~/.saroo-ss.env). The developer id comes from its forum.")
    q = {"devid": os.environ["SS_DEVID"], "devpassword": os.environ["SS_DEVPASS"], "softname": "SAROO Link",
         "ssid": os.environ["SS_USER"], "sspassword": os.environ["SS_PASS"], "output": "json", "systemeid": SATURN,
         "romtype": "iso", "romnom": game["name"] + ".cue", "serialnum": game.get("product", "")}
    try:
        answer = json.loads(get(API + "jeuInfos.php?" + urllib.parse.urlencode(q)))
    except urllib.error.HTTPError as e:
        if e.code != 404:
            raise
        answer = {}  # not known there: said once, not asked again
    key.parent.mkdir(parents=True, exist_ok=True)
    key.write_text(json.dumps(answer))
    return answer


def media(answer):
    """The video's URL and the text in each language ScreenScraper has it in ({"pt": ..., "en": ...})."""
    jeu = answer.get("response", {}).get("jeu", {})
    video = next((m["url"] for t in ("video-normalized", "video") for m in jeu.get("medias", []) if m.get("type") == t), None)
    texts = {s["langue"]: html.unescape(re.sub(r"\s+", " ", s.get("text", ""))).strip() for s in jeu.get("synopsis", []) if s.get("langue")}
    return video, {lang: text for lang, text in texts.items() if text}


def put(path, data):
    url = LINK + "/card" + urllib.parse.quote(path)
    get(url, data=data, method="PUT", timeout=600)


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    p.add_argument("--only", help="the game's folder on the card")
    p.add_argument("--file", help="a video of your own (with --only)")
    p.add_argument("--start", type=float, default=0, help="seconds into the video to start from")
    p.add_argument("--check", action="store_true")
    a = p.parse_args()
    if a.check:
        return check()
    env()
    games = json.loads(get(LINK + "/api/games"))["games"]
    if a.only:
        games = [g for g in games if g["name"] == a.only]
        if not games:
            sys.exit(f"no {a.only!r} on the card")
    have = set()
    if not a.only:
        try:
            have = {e["name"] for e in json.loads(get(LINK + "/api/ls?dir=/SAROO/video")).get("entries", [])}
        except urllib.error.HTTPError:
            pass  # no folder yet
    try:
        get(LINK + "/api/mkdir?dir=/SAROO/video", data=b"", method="POST")
    except urllib.error.HTTPError:
        pass  # there already
    for g in games:
        name = g["name"]
        if name + ".ssv" in have:
            continue
        out = CACHE / "ssv" / (re.sub(r"[^\w.-]", "_", name) + ".ssv")
        out.parent.mkdir(parents=True, exist_ok=True)
        texts = {}
        if a.file:
            src = Path(a.file)
        else:
            url, texts = media(ask_ss(g))
            if not url:
                print(f"{name}: no video on ScreenScraper")
                continue
            src = CACHE / "mp4" / out.with_suffix(".mp4").name
            if not src.exists():
                src.parent.mkdir(parents=True, exist_ok=True)
                src.write_bytes(get(url, timeout=300))
        data = ssv(src, out, a.start)
        put(f"/SAROO/video/{name}.ssv", data)
        for lang, text in texts.items():  # the menu reads <game>.<its language>.txt, 16 KB at most
            put(f"/SAROO/video/{name}.{lang}.txt", text.encode()[:0x3FFF].decode("utf-8", "ignore").encode())
        print(f"{name}: {len(data) // 1024} KB, texts: {' '.join(sorted(texts)) or 'none'}")


if __name__ == "__main__":
    main()
