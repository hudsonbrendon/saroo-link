#!/usr/bin/env python3
"""The page's own logic for the card (the /*<pure>*/ part of firmware/web/index.html), run in node and checked:
saroocfg.txt goes back byte for byte and changes only where asked, the GIF of the menu's background reads the same
in Pillow and in a port of the SAROO's decoder (Firm_MCU/Saturn/tinygif.c), the music is CD audio.

    uv run --with pillow tools/ui_test.py
"""
import io, json, pathlib, re, struct, subprocess, sys, tempfile

from PIL import Image

here = pathlib.Path(__file__).resolve().parent
page = (here / "../firmware/web/index.html").read_text(encoding="utf-8")
pure = re.search(r"/\*<pure>\*/(.*?)/\*</pure>\*/", page, re.S).group(1)

CONFIG = ("# SAROO config file\r\n#   lang_id=x  菜单语言\r\n\r\n[global]\r\nlang_id = 0\r\nmystery_key=1\r\n\r\n\r\n# Final Fight Revenge\r\n[T-1248G   V1.004]\r\n"
          "sector_delay = 2000\r\n\r\n\r\n# DAYTONA USA (E)\r\n[MK_8120050V1.000]\r\nsector_delay=500\r\n\r\n# Virtual Fighter (JP)\r\n[GS-9001  V1.000]\r\nsector_delay = 1000")

DRIVER = r"""
const fs = require("fs"), assert = require("assert");
const [config, out] = [fs.readFileSync(process.argv[2]), process.argv[3]];

// cheats: a name and its codes make a block; off is "# " on each of its lines; text with neither comes back as it was
const cheats = "Master Code\nF6000914 C305\nInfinite Time\n# 1607EAAE 0318\nLaps\n0604805A 0010\n";
const blocks = cheat_blocks(cheats);
assert.deepEqual(blocks.map(b => [b.name, b.codes, b.off]), [["Master Code", 1, false], ["Infinite Time", 1, true], ["Laps", 1, false]]);
blocks[2].off = true;
assert.equal(cheat_text(blocks), "Master Code\nF6000914 C305\n# Infinite Time\n# 1607EAAE 0318\n# Laps\n# 0604805A 0010");
assert(cheat_blocks("# Laps\n# 0604805A 0010")[0].off);

// an emulator's backup memory: one save over three blocks, plain and with the data on the odd bytes (Yabause)
const bkr = new Uint8Array(0x8000);
bkr.set([..."BackUpRam FormatBackUpRam FormatBackUpRam FormatBackUpRam Format"].map(c => c.charCodeAt(0)));
const first = 2 * 64;
bkr.set([0x80, 0, 0, 0, ..."NIGHTS_0001"].map(c => typeof c == "string" ? c.charCodeAt(0) : c), first);
bkr[first + 0xf] = 1;
bkr.set([..."Dreams    "].map(c => c.charCodeAt(0)), first + 0x10);
bkr.set([0x00, 0x7f, 0x00, 0x10, 0, 0, 0, 100, 0, 3, 0, 4, 0, 0], first + 0x1a);  // date, 100 bytes, blocks 3 and 4, end
const data = Array.from({length: 100}, (_, i) => i + 1);
bkr.set(data.slice(0, 24), first + 0x28);
bkr.set(data.slice(24, 84), 3 * 64 + 4);
bkr.set(data.slice(84), 4 * 64 + 4);
const odd = new Uint8Array(0x10000).fill(0xff);
bkr.forEach((c, i) => odd[2 * i + 1] = c);
for (const image of [bkr, odd]) {
  const found = bkr_saves(image);
  assert.equal(found.length, 1);
  assert.equal(found[0].text, "NIGHTS_0001");
  assert.deepEqual(Array.from(found[0].data), data);
  const bup = bup_of(found[0]);
  assert.equal(Buffer.from(bup.subarray(0, 4)).toString(), "Vmem");
  assert.equal(Buffer.from(bup.subarray(0x10, 0x1b)).toString(), "NIGHTS_0001");
  assert.equal(Buffer.from(bup.subarray(0x1c, 0x26)).toString(), "Dreams    ");
  assert.deepEqual([bup[0x27], new DataView(bup.buffer).getUint32(0x28), new DataView(bup.buffer).getUint32(0x2c)], [1, 0x007f0010, 100]);
  assert.deepEqual(Array.from(bup.subarray(64)), data);
}
assert.equal(bkr_saves(new Uint8Array(100)), null);

// saroocfg.txt: there and back
const [text, utf8] = text_of(config);
let lines = cfg_split(text);
assert(utf8 && Buffer.from(bytes_of(lines.join(""), utf8)).equals(config), "round trip");
const latin = Buffer.from([0x5b, 0x67, 0xe7, 0xff, 0x0a]), [t2, u2] = text_of(latin);
assert(!u2 && Buffer.from(bytes_of(t2, u2)).equals(latin), "round trip of bytes that are not UTF-8");
const global = () => cfg_section(lines, null);
assert.equal(cfg_get(lines, global(), "lang_id"), "0");
assert.equal(cfg_get(lines, global(), "sort_mode"), null);
assert.deepEqual(cfg_sections(lines).map(s => s.name), ["global", "T-1248G   V1.004", "MK_8120050V1.000", "GS-9001  V1.000"]);
// the SAROO's gameid_match
assert(gid_match("T-1248G   V1.004", "T-1248G   V1.004") && gid_match("T-1248G V1.004", "T-1248G   V1.004"));
assert(gid_match("MK_8120050V1.000", "MK_8120050V1.000") && !gid_match("T-1248G", "T-1248G   V1.004") && !gid_match("T-1248G   V1.004", "T-1248G   V1.005"));
assert.equal(cfg_get(lines, cfg_section(lines, "GS-9001   V1.000"), "sector_delay"), "1000");
assert.equal(cfg_section(lines, "T-0000G   V1.000"), null);
// nothing to change, nothing changed
assert.equal(cfg_set(lines, global(), "lang_id", "0", "0"), lines);
assert.equal(cfg_set(lines, global(), "sort_mode", "0", "0"), lines);
assert.equal(cfg_set(lines, cfg_section(lines, "MK_8120050V1.000"), "sector_delay", "500", ""), lines);
// one key changed: one line differs, in place
let next = cfg_set(lines, global(), "lang_id", "2", "0");
assert.equal(next.join(""), text.replace("lang_id = 0", "lang_id = 2"));
// a new key lands in [global], before the next game's heading
next = cfg_set(next, cfg_section(next, null), "sort_mode", "1", "0");
assert.equal(next.join(""), text.replace("lang_id = 0", "lang_id = 2").replace("mystery_key=1\r\n", "mystery_key=1\r\nsort_mode = 1\r\n"));
next = cfg_put(next, cfg_section(next, null), "category", ['category="Action"', 'category="RPG"']);
assert.deepEqual(cfg_all(next, cfg_section(next, null), "category"), ['category="Action"', 'category="RPG"']);
assert.equal(cfg_get(next, cfg_section(next, null), "category"), "RPG");
// a key taken out, a game that had no section, the last line that had no end
next = cfg_set(next, cfg_section(next, "T-1248G   V1.004"), "sector_delay", "", "");
assert(!next.join("").includes("sector_delay = 2000") && next.join("").includes("# Final Fight Revenge\r\n[T-1248G   V1.004]\r\n"));
next = cfg_add(next, "MK-81020  V1.000", "NiGHTS");
next = cfg_put(next, cfg_section(next, "MK-81020  V1.000"), "exmem_", ["exmem_1M"]);
next = cfg_set(next, cfg_section(next, "MK-81020  V1.000"), "multi_disc", "Disc ", "");
assert(next.join("").endsWith('sector_delay = 1000\r\n\r\n# NiGHTS\r\n[MK-81020  V1.000]\r\nexmem_1M\r\nmulti_disc="Disc "\r\n'));
assert.equal(cfg_get(next, cfg_section(next, "MK-81020  V1.000"), "multi_disc"), "Disc ");
assert.deepEqual(cfg_warnings(next.join("")), []);
assert.deepEqual(cfg_warnings("# x\n[T-1 V1]\n"), ["cfg-no-global"]);
assert.deepEqual(cfg_warnings("﻿[global]\n"), ["cfg-no-global"]);
assert.deepEqual(cfg_warnings("[global]\ndebug = 40000003\n[broken\n"), ["cfg-open", "cfg-memtest", "cfg-shell"]);
assert(kept("/SAROO/ssfirm.bin") && kept("/SAROO/SS_SAVE.BIN") && kept("/SAROO/update/x") && !kept("/SAROO/saroocfg.txt"));
assert.equal(size_text(734003200), "734 MB");

// the background: a picture with far more than 255 colours, and one flat colour (the longest runs LZW gets)
const pictures = {};
for (const [name, colour] of [["many", (x, y) => [x * 255 / 319, y * 255 / 239, (x * 7 + y * 13) & 255]], ["flat", () => [200, 30, 30]], ["noise", (x, y) => [(x * 7919 + y * 104729) % 256, (x * 31 + y * 17) % 256, (x ^ y) & 255]]]) {
  const rgba = new Uint8ClampedArray(320 * 240 * 4);
  for (let y = 0; y < 240; y++) for (let x = 0; x < 320; x++) rgba.set([...colour(x, y), 255], (y * 320 + x) * 4);
  const q = quantize(rgba, 255, 1), gif = gif_encode(320, 240, q.palette, q.index);
  assert(!q.index.includes(0), "colour 0 is never used");
  fs.writeFileSync(out + "/" + name + ".gif", gif);
  let worst = 0;
  for (let i = 0; i < q.index.length; i++) for (let c = 0; c < 3; c++) worst = Math.max(worst, Math.abs(q.palette[q.index[i] * 3 + c] - rgba[i * 4 + c]));
  pictures[name] = {index: Buffer.from(q.index).toString("base64"), palette: Buffer.from(q.palette).toString("base64"), worst};
}
assert(pictures.flat.worst == 0 && pictures.many.worst < 48, "colours close to the picture's: " + pictures.many.worst);

// the music: 1000 frames of a known wave
const left = Float32Array.from({length: 1000}, (_, i) => Math.sin(i / 10)), right = Float32Array.from({length: 1000}, (_, i) => i % 2 ? 2 : -2);
const pcm = pcm_encode(left, right);
fs.writeFileSync(out + "/music.pcm", pcm);
fs.writeFileSync(out + "/music.wav", Buffer.concat([wav_header(pcm.length), pcm]));
console.log(JSON.stringify(pictures));
"""


def tinygif(data):
    """Firm_MCU/Saturn/tinygif.c, as it reads the file: its own bit buffer, its table without a bound, colour
    0 never drawn. Returns the 512-wide buffer it fills and the palette; fails where the SAROO would go wrong."""
    assert data[:4] == b"GIF8"
    p = 6
    width, height, flags = data[p] | data[p + 1] << 8, data[p + 2] | data[p + 3] << 8, data[p + 4]
    palette = data[p + 7:p + 7 + 3 * (1 << ((flags & 7) + 1))] if flags & 0x80 else b""
    p += 7 + len(palette)
    assert data[p] == 0x2c, "no extension blocks: trans_color stays 0"
    lx, ly, lw, lh, lflag = struct.unpack_from("<HHHHB", data, p + 1)
    assert not lflag & 0xc0, "no local palette, not interlaced"
    p += 10
    code_size = data[p]
    lpos = p + 1
    clear, eoi = 1 << code_size, (1 << code_size) + 1
    table = {i: (0, i, i, 1) for i in range(clear)}  # prefix, last, current, length
    buf, buf_size, buf_bits, buf_pos = bytearray(0x1000), 0, 0, 0  # bbuf: the 4 KB under its table
    screen = bytearray(512 * 240)
    x = y = 0
    code = last = clear
    while True:
        if code == clear:
            top, code_len, level = eoi, code_size + 1, clear << 1
        if code_len > buf_bits:  # get_code: the next block, the last two bytes of the one before kept in front
            buf[1], buf[0] = buf[buf_size + 1], buf[buf_size]
            buf_pos = 16 - buf_bits
            buf_size = data[lpos]
            assert buf_size, "ran out of data before the end code"
            buf[2:2 + buf_size] = data[lpos + 1:lpos + 1 + buf_size]
            lpos += buf_size + 1
            buf_bits += buf_size * 8
        byte, bit = buf_pos >> 3, buf_pos & 7
        code = ((buf[byte + 2] << 16 | buf[byte + 1] << 8 | buf[byte]) >> bit) & ((1 << code_len) - 1)
        buf_pos += code_len
        buf_bits -= code_len
        if code == clear:
            continue
        if code == eoi:
            break
        assert top < 4096, "the SAROO's table has 4096 entries and no check"
        assert code <= top, "a code the table does not have"
        prefix, first = last, table[last][1] if last in table else 0
        table[top] = (prefix, first, first if code >= top else table[code][1], (table[last][3] if last in table else 0) + 1)
        top += 1
        if top == level and code_len < 12:
            code_len, level = code_len + 1, level << 1
        last = code
        length, walk = table[code][3], code
        for i in range(length):
            px, py, value = x + length - 1 - i, y, table[walk][2]
            walk = table[walk][0]
            if value == 0:
                continue  # trans_color
            while px >= lw:
                px, py = px - lw, py + 1
            screen[(py + ly) * 512 + px + lx] = value
        x += length
        while x > lw:
            x, y = x - lw, y + 1
    while data[lpos]:
        lpos += data[lpos] + 1
    assert data[lpos + 1] == 0x3b and lpos + 2 == len(data), "one picture, then the end"
    return width, height, screen, palette


with tempfile.TemporaryDirectory() as out:
    config = pathlib.Path(out, "saroocfg.txt")
    config.write_bytes(CONFIG.encode("utf-8"))
    script = pathlib.Path(out, "driver.js")
    script.write_text(pure + DRIVER, encoding="utf-8")
    pictures = json.loads(subprocess.run(["node", str(script), str(config), out], check=True, capture_output=True, text=True).stdout)
    import base64
    for name, made in pictures.items():
        data = pathlib.Path(out, name + ".gif").read_bytes()
        index, palette = base64.b64decode(made["index"]), base64.b64decode(made["palette"])
        assert len(data) < 380288, "the SAROO reads the file into the 380 KB it has at 0x24020000"
        image = Image.open(io.BytesIO(data))
        assert image.size == (320, 240) and image.mode == "P" and getattr(image, "n_frames", 1) == 1
        assert image.tobytes() == index, name + ": Pillow reads other pixels"
        assert bytes(image.getpalette()[:768]) == palette and len(set(index)) <= 255
        width, height, screen, saturn_palette = tinygif(data)
        assert (width, height) == (320, 240) and saturn_palette == palette
        assert all(screen[y * 512:y * 512 + 320] == index[y * 320:y * 320 + 320] for y in range(240)), name + ": the SAROO's decoder reads other pixels"
        print("ok   %s.gif: %d bytes, %d colours, the same in Pillow and in tinygif" % (name, len(data), len(set(index))))
    pcm = pathlib.Path(out, "music.pcm").read_bytes()
    assert len(pcm) == 2 * 2352 and pcm[4000:] == bytes(len(pcm) - 4000), "whole sectors, silence after the end"
    assert struct.unpack_from("<4h", pcm) == (0, -32768, round(32767 * 0.09983341664682815), 32767), "16 bits little-endian, left then right, clipped"
    import wave
    with wave.open(str(pathlib.Path(out, "music.wav"))) as wav:
        assert (wav.getnchannels(), wav.getsampwidth(), wav.getframerate(), wav.getnframes()) == (2, 2, 44100, len(pcm) // 4)
    print("ok   music: CD audio, whole sectors")
print("ok   saroocfg.txt: byte for byte when nothing changes, one line per change")

# The languages: each file has English's texts with the same placeholders, the "server" list compiles, and the
# page has a name and a flag for it.
langs = pathlib.Path(here, "..", "firmware", "web", "lang")
page = pathlib.Path(here, "..", "firmware", "web", "index.html").read_text(encoding="utf-8")
en = json.loads((langs / "en.json").read_text(encoding="utf-8"))
holes = lambda s: sorted(re.findall(r"%[sd]|\{\w*\}", s))
for path in sorted(langs.glob("*.json")):
    code, texts = path.stem, json.loads(path.read_text(encoding="utf-8"))
    assert set(texts) - {"server"} == set(en), code + ": not English's keys: %s" % (set(texts) ^ set(en))
    bad = [k for k in en if holes(en[k]) != holes(texts[k])]
    assert not bad, code + ": placeholders differ in " + ", ".join(bad)
    for pattern, _ in texts.get("server", []):
        re.compile(pattern)
    assert re.search(r'\b%s: "' % re.escape(code) if "-" not in code else r'"%s": "' % code, page), code + ": no name in NAMES"
    assert "--px-flag-%s:" % code in page, code + ": no flag (tools/pixel_art.py FLAGS)"
print("ok   languages: %d, English's texts and placeholders in each, a name and a flag" % len(list(langs.glob("*.json"))))
