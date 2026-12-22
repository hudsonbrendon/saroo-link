#!/bin/sh
# Regenerates what this site copies from the rest of the repository. Run it from anywhere.
#
#   docs/update.sh firmware   the web installer's image (docs/firmware/), from firmware/.pio/build/saroolink
#                             after `cd firmware && pio run`: bootloader.bin at 0x0, partitions.bin at 0x8000,
#                             boot_app0.bin (from the Arduino core) at 0xe000 and firmware.bin at 0x10000,
#                             merged into one file for a 16 MB flash; the version comes from firmware/src/main.cpp
#   docs/update.sh sprites    the pixel art in docs/page.css, from firmware/web/index.html
#                             (after tools/pixel_art.py; the two pages must wear the same kit)
#   docs/update.sh shots      the pictures of the Link's own page (docs/img/), from firmware/tools/dev_server.py
#                             with its fake data; needs Chrome, node 22 or newer and cwebp
#   docs/update.sh check      after changing texts: every translated text has its Portuguese, every link and
#                             file of the pages exists, and nothing of one's own house (addresses, paths) is in them
#   docs/update.sh            all four
set -e
cd "$(dirname "$0")/.."

firmware() {
  build=firmware/.pio/build/saroolink
  out=docs/firmware/saroolink.bin
  version=$(sed -n 's/.*LINK_VERSION = "\(.*\)".*/\1/p' firmware/src/main.cpp)
  [ -n "$version" ] || { echo "no LINK_VERSION in firmware/src/main.cpp"; exit 1; }
  boot_app0=$HOME/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin
  # "keep": the bootloader's header stays as PlatformIO built it, as the siblings' separate parts are flashed.
  "$HOME/.platformio/penv/bin/esptool" --chip esp32s3 merge-bin -o $out --flash-mode keep --flash-freq keep --flash-size keep \
    0x0 $build/bootloader.bin 0x8000 $build/partitions.bin 0xe000 "$boot_app0" 0x10000 $build/firmware.bin
  # The check: each part sits, whole, where the installer must write it.
  python3 - $out $build/bootloader.bin 0 $build/partitions.bin 32768 "$boot_app0" 57344 $build/firmware.bin 65536 <<'PY'
import sys
merged = open(sys.argv[1], "rb").read()
for path, offset in zip(sys.argv[2::2], sys.argv[3::2]):
    part = open(path, "rb").read()
    assert merged[int(offset):int(offset) + len(part)] == part, path + " is not at " + offset
assert len(merged) == 65536 + len(part), "the image does not end with the app"
PY
  printf '{\n  "name": "SAROO Link",\n  "version": "%s",\n  "new_install_prompt_erase": true,\n  "builds": [\n    {\n      "chipFamily": "ESP32-S3",\n      "parts": [\n        { "path": "saroolink.bin", "offset": 0 }\n      ]\n    }\n  ]\n}\n' "$version" > docs/firmware/manifest.json
  echo "docs/firmware: SAROO Link $version, $(wc -c < $out | tr -d ' ') bytes"
}

sprites() {
  python3 - <<'PY'
import re
block = re.search(r"/\*<sprites>\*/.*?/\*</sprites>\*/", open("firmware/web/index.html", encoding="utf-8").read(), re.S).group(0)
css = open("docs/page.css", encoding="utf-8").read()
new, count = re.subn(r"/\*<sprites>\*/.*?/\*</sprites>\*/", lambda _: block, css, count=1, flags=re.S)
assert count == 1, "docs/page.css needs a /*<sprites>*//*</sprites>*/ block"
open("docs/page.css", "w", encoding="utf-8").write(new)
print("docs/page.css:", len(block), "bytes of sprites")
PY
}

shots() {
  chrome="/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
  page=18771 debug=19377 work=$(mktemp -d)
  python3 firmware/tools/dev_server.py $page > /dev/null 2>&1 & server=$!
  # A Chrome of its own (its own profile), not the one that is open on the desk.
  "$chrome" --headless=new --remote-debugging-port=$debug --user-data-dir="$work/profile" --no-first-run --hide-scrollbars about:blank > /dev/null 2>&1 & browser=$!
  trap 'kill $server $browser 2>/dev/null; wait 2>/dev/null; rm -rf "$work"' EXIT
  node --input-type=module - "http://127.0.0.1:$page/" $debug "$work" <<'JS'
import { writeFileSync } from "node:fs";
const [base, debug, work] = process.argv.slice(2);
const sleep = ms => new Promise(done => setTimeout(done, ms));
// What to take. A phone's screen (400 by 800, saved 600 by 1200 as the siblings' are) on a tab of the Link's page
// (its #name, as the page's own menu sets it); and the Home tab as a computer shows it.
const PHONE = [["web-home", "home"], ["web-ra", "ra"], ["web-saves", "saves"], ["web-online", "online"]];
let target;
for (let i = 0; i < 50 && !target; i++)
  try { target = await (await fetch(`http://127.0.0.1:${debug}/json/new?about:blank`, {method: "PUT"})).json(); } catch { await sleep(200); }
const socket = new WebSocket(target.webSocketDebuggerUrl), waiting = new Map();
let id = 0;
await new Promise(done => socket.onopen = done);
socket.onmessage = message => { const m = JSON.parse(message.data); if (m.id) { waiting.get(m.id)(m.result || {}); waiting.delete(m.id); } };
const send = (method, params = {}) => new Promise(done => { waiting.set(++id, done); socket.send(JSON.stringify({id, method, params})); });

async function open(lang, width, height, scale) {
  await send("Emulation.setDeviceMetricsOverride", {width, height, deviceScaleFactor: scale, mobile: width < 600});
  await send("Page.navigate", {url: base});
  await sleep(500);
  await send("Runtime.evaluate", {expression: `localStorage.lang=${JSON.stringify(lang)};location.reload()`});
  await sleep(2500);                                           // the page asks its API, then the fonts settle
}
async function shot(name, tab, width, height) {
  await send("Runtime.evaluate", {expression: `location.hash=${JSON.stringify(tab)};scrollTo(0,0)`});
  await sleep(800);
  const picture = await send("Page.captureScreenshot", {format: "png", clip: {x: 0, y: 0, width, height, scale: 1}});
  writeFileSync(`${work}/${name}.png`, Buffer.from(picture.data, "base64"));
}
for (const [lang, folder] of [["en", ""], ["pt", "pt-"]]) {
  await open(lang, 400, 800, 1.5);
  for (const [name, selector] of PHONE) await shot(folder + name + "-600", selector, 400, 800);
  await open(lang, 1000, 780, 1);
  await shot(folder + "web-desktop", "games", 1000, 780);
}
socket.close();
JS
  for png in "$work"/*.png; do
    name=$(basename "$png" .png)
    case $name in pt-*) to=docs/img/pt/${name#pt-}.webp ;; *) to=docs/img/$name.webp ;; esac
    cwebp -quiet -q 86 "$png" -o "$to"
    echo "$to: $(wc -c < "$to" | tr -d ' ') bytes"
  done
}

check() {
  python3 - <<'PY'
import json, os, re, sys
os.chdir("docs")
wrong = []
texts = json.load(open("lang/pt.json", encoding="utf-8"))
used = {"meta_description", "st_ok", "st_part", "st_built", "st_wip"}
pages = {name: open(name, encoding="utf-8").read() for name in ("index.html", "privacy.html")}
ids = {name: set(re.findall(r'\bid="([^"]+)"', html)) for name, html in pages.items()}
for name, html in pages.items():
    html = re.sub(r"<!--.*?-->", "", html, flags=re.S)
    keys = set(re.findall(r'\bdata-i(?:-alt|-by)?="([^"]+)"', html))
    used |= keys
    wrong += ["%s: no Portuguese for %s" % (name, key) for key in sorted(keys - set(texts))]
    status = re.search(r"var STATUS=\{(.*?)\};", html, re.S)
    if status:
        states = dict(re.findall(r'(\w+):\s*"(\w+)"', status.group(1)))
        marks = set(re.findall(r'data-st="([^"]+)"', html))
        wrong += ["%s: STATUS has no %s" % (name, m) for m in sorted(marks - set(states))]
        wrong += ["%s: STATUS.%s marks nothing" % (name, m) for m in sorted(set(states) - marks)]
        wrong += ["%s: STATUS.%s is %s" % (name, m, v) for m, v in states.items() if v not in ("ok", "part", "built", "wip")]
    links = re.findall(r'\b(?:href|src|manifest)="([^"]+)"', html)
    for text in texts.values():
        links += re.findall(r'\bhref="([^"]+)"', text)
    for link in links:
        if re.match(r"https?:|mailto:", link):
            continue
        path, _, anchor = link.partition("#")
        target = {"": name, "./": "index.html"}.get(path, path)
        if not os.path.exists(target):
            wrong.append("%s: %s does not exist" % (name, link))
        elif anchor and anchor not in ids.get(target, {anchor}):
            wrong.append("%s: no #%s in %s" % (name, anchor, target))
wrong += ["lang/pt.json: %s is not used" % key for key in sorted(set(texts) - used)]
css = open("page.css", encoding="utf-8").read()
wrong += ["page.css: %s does not exist" % u for u in re.findall(r"url\((?!data:)([^)]+)\)", css) if not os.path.exists(u)]
wrong += ["page.css: the sprites are missing (docs/update.sh sprites)"] if "--px-logo:" not in css else []
manifest = json.load(open("firmware/manifest.json"))
wrong += ["firmware/%s does not exist" % part["path"] for build in manifest["builds"] for part in build["parts"] if not os.path.exists("firmware/" + part["path"])]
# Nobody's house in a public page: a network address other than the access point's, a hardware address, a home folder.
for name in ("index.html", "privacy.html", "lang/pt.json", "page.js", "page.css"):
    text = re.sub(r"data:[^)]*", "", open(name, encoding="utf-8").read())
    for found in re.findall(r"\b\d{1,3}(?:\.\d{1,3}){3}\b|(?:[0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}|/Users/\w+|/home/\w+|~/\w+", text):
        if found != "192.168.4.1":
            wrong.append("%s: %s should not be on a public page" % (name, found))
print("\n".join(wrong) or "docs: %d texts in Portuguese, links, files and marks in place" % len(texts))
sys.exit(1 if wrong else 0)
PY
}

case "${1:-all}" in
  firmware) firmware ;;
  sprites) sprites ;;
  shots) shots ;;
  check) check ;;
  all) firmware; sprites; shots; check ;;
  *) sed -n '2,15p' "$0"; exit 1 ;;
esac
