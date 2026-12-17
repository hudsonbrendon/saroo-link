#!/usr/bin/env python3
"""The Link's own texts on the TV, in the SAROO's other languages.

The menu's code holds every text in English and in Portuguese: T("en", "pt"), TR2("en", "pt"), hint(..., "en", "pt").
The other twelve languages of the SAROO are in menu/tr/<code>.json ({"English text": "translation"}; where one
English text has two Portuguese ones, by gender, the key is "English text [Portuguese text]"). This makes, per
language, the table ui_tr() looks a text up in (ui.h):
    "LTR1", lang_id, count, count x (hash, offset), the texts (UTF-8, each ending in a zero); numbers big-endian
The hash is FNV-1a of the English text, a zero and the Portuguese one.

    build.py              firmware/src/menu_tr.h (kept in the repo) and menu/build/tr/<lang_id>.bin (for the preview)
    build.py --template   the keys a language file needs, as JSON
    build.py --check de   what is missing, cannot be drawn or does not fit the screen in that language
"""
import json, re, struct, sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
SOURCES = ["menu/src/link_menu.c", "menu/ui/screens.c", "firmware/src/menu_link.cpp"]
LANGS = {0: "zh", 3: "ja", 4: "fr", 5: "ru", 6: "zh-Hant", 7: "de", 8: "es", 9: "it", 10: "pl", 11: "sv", 12: "el", 13: "ro"}  # the SAROO's lang_id
LIMIT = 0x4000  # ui.h's UI_TR_MAX, link_mail.h's MAIL_TR
LIT = r'"((?:[^"\\]|\\.)*)"'


def unescape(s):
    assert not re.search(r'\\[^"\\]', s), f"an escape this does not read: {s}"
    return s.replace('\\"', '"').replace("\\\\", "\\")


def pairs():
    """Every (English, Portuguese) of the sources, in the order met."""
    found = {}
    for path in SOURCES:
        text = (ROOT / path).read_text(encoding="utf-8")
        text = re.sub(r"//[^\n]*", "", text)
        for m in re.finditer(r"\b(?:T|TR2)\(\s*" + LIT + r"\s*,\s*" + LIT + r"\s*\)", text):
            found[(unescape(m.group(1)), unescape(m.group(2)))] = 1
        for m in re.finditer(r"\bhint\(([^;{]*)\);", text):
            lits = re.findall(LIT, m.group(1))
            if len(lits) >= 2:
                found[(unescape(lits[-2]), unescape(lits[-1]))] = 1
    return list(found)


def keys(all_pairs):
    """The key of each pair in a language file."""
    count = {}
    for en, _ in all_pairs:
        count[en] = count.get(en, 0) + 1
    return {(en, pt): en if count[en] == 1 else f"{en} [{pt}]" for en, pt in all_pairs}


def fnv(en, pt):
    h = 2166136261
    for part in (en.encode(), b"\0", pt.encode()):
        for b in part:
            h = ((h ^ b) * 16777619) & 0xFFFFFFFF
    return h


def specs(s):
    return re.findall(r"%[-0-9.]*[a-zA-Z%]", s)


# ---- how wide a text is on the TV: ui.c's glyph() (Jersey 10 for Latin-1, the SAROO's fonts for the rest)

def fonts():
    art = (ROOT / "menu/ui/art.h").read_text()
    jersey = {0x20 + i: int(x) for i, x in enumerate(re.search(r"font_w\[\d+\] = \{([^}]*)\}", art).group(1).split(","))}
    for i, x in enumerate(re.search(r"font_extra\[FONT_EXTRA\] = \{([^}]*)\}", art).group(1).split(",")):
        jersey[int(x, 16)] = jersey.pop(0x100 + i)
    stock = {}
    build = ROOT / "menu/build/Firm_Saturn"
    try:
        latin = bytes(int(x, 16) for x in re.findall(r"0x[0-9a-fA-F]{2}", (build / "font_latin.h").read_text().split("{", 1)[1]))
        for blob in ((build / "font_cjk.bin").read_bytes(), latin):  # the Latin one is looked in first
            for i in range(struct.unpack(">H", blob[:2])[0]):
                code, hi, lo = struct.unpack(">HBH", blob[2 + i * 5:7 + i * 5])
                stock[code] = blob[hi << 16 | lo]
    except FileNotFoundError:
        return jersey, None  # the menu was not built here: the SAROO's fonts are not in this repo
    return jersey, stock


def width(s, jersey, stock):
    w, missing = 0, []
    for ch in s:
        c = ord(ch)
        if c in jersey:
            w += jersey[c]
        elif c in stock:
            w += stock[c]
        else:
            w += stock.get(0x25A1, 10)
            missing.append(ch)
    return w, missing


# The room each text has on the 320-pixel screen (screens.c), by its English: what is not here has the footer's line.
ROOM = {
    58: "Status|Network|Signal|Updates|Account|Points|Games|Copied|Saves|Copies|Now",  # line_w(): the value starts at SX + 70
    9999: "Unlocks show over the game,|on the TV.|Scan to sign in on the|Link's page, from a phone.|Or press A and type here."
          "|On a phone, open|and type this code:|Waiting for Google...|A copy goes up by itself|when a game starts."
          "|Your saves, copied by|themselves to your Drive.|Scan to link the account"
          "|on the Link's page.|Or press A: a code here.|Something went wrong.|No saves on the card yet."
          "|Asking Google for a code...|Asking Discord for a code...|Waiting for Discord..."
          "|What the Saturn plays, on your Discord profile."
          "|Your profile shows the game, the time played and the achievements, as a console does."
          "|Only the status: not your messages, friends or servers.",  # para(): in lines, as wide as there is room
    180: "open on a phone|your profile|scan to open|open the folder",  # under a QR: up to three lines of 60
    400: "Applies now, and is saved on the card.|Saved on the card, for the next power-on.",  # Settings' foot: two lines
    120: "Connected|Disconnected",  # header(): under the wordmark, left of the address
    78: "%s is out|by hand|connected|offline|signed out|%d of %d|%d copied|%d in Drive|sending|listing|restoring",  # line_w()'s value, beside a QR
    150: "Remove from the card|Cover|Expansion RAM|no achievements|Favourite|Cheats|About the game"
         "|Wi-Fi networks|Saves on the card|Settings|Searching...|on your profile",
    126: "original|A to Z|Z to A|on|off|automatic|none|on the card|options"
         "|yes|no|%d of %d on|cheats|lists found|about",
    284: "The folder and every file in it."
         "|A removes it. A new one: by the web page.|The RAM cartridge the game wants.|Gone at the next power-on."
         "|Counts from its next start.|A marks it with a star in the list."
         "|Action Replay codes, written into the game|while it runs. Its achievements wait.|What Wikipedia says of it."
         "|No cheats kept for this game yet.|Press X to look them up in|libretro-database's lists, or type|them on the Link's page."
         "|On ones go into the game as it runs.|Looking it up on Wikipedia...|Wikipedia has nothing on it."
         "|Wikipedia did not answer.",
    240: "A adds it, every cheat off.",
    64: "in use|block|blocks|no cover|linked",
    48: "Shift|Space|Delete|OK",  # the keyboard's keys
}
# Settings' rows (screens.c settings_rows()): the name and its widest value share 164 pixels, the value at most 126.
SETTINGS = [(("Game order", "Ordem dos jogos"), [("original", "original"), ("A to Z", "A a Z"), ("Z to A", "Z a A")]),
            (("Menu music", "Música do menu"), [("none", "nenhuma"), ("on", "ligada"), ("off", "desligada")]),
            (("Menu picture", "Fundo do menu"), [("none", "nenhum"), ("on", "ligado"), ("off", "desligado")]),
            (("Firmware", "Atualização"), [("automatic", "automática"), ("off", "desligada")])]
TABS = ["Link", "Wi-Fi", "Trophies", "Saves", "Drive", "Discord", "Settings"]  # tabs(): a column, 60 pixels of text each
# The footer's hints that show together (link_menu.c): the pad's buttons from the left, the named keys from the right.
FOOTERS = [("Enter", "START:Link"), ("Play", "Back", "L R:Page", "X:Options"), ("Open", "Back", "START:Link"),
           ("Type", "Delete", "Back", "START:OK"), ("Connect", "Back", "L R:Tab"), ("Sign out", "Back", "L R:Tab"),
           ("Sign in", "Back", "L R:Tab"), ("Back up", "Back", "L R:Tab", "X:Delete"), ("Change", "Back", "L R:Tab"),
           ("Sync now", "Back", "L R:Tab", "X:Unlink"), ("Back", "L R:Tab", "X:Unlink"), ("Update", "Back", "L R:Tab", "X:Auto"),
           ("Play", "Back", "L R:Game", "X:Options"), ("On/off", "Back", "X:Look up"), ("Add", "Back"), ("Back", "UP DOWN:Scroll"), ("Open", "Back")]


def fits(texts, key_of, jersey, stock):
    """What does not fit the screen, as lines of text."""
    said = []
    by_en = {en: t for (en, _), t in texts.items()}
    w = lambda t: width(re.sub(r"%d", "00", t).replace("%s", "0.10.0"), jersey, stock)[0]  # %s: a version, mostly
    room = {en: px for px, names in ROOM.items() for en in names.split("|")}
    assert not set(room) - set(by_en), set(room) - set(by_en)
    for pair, t in texts.items():
        px = room.get(pair[0], 296)
        if w(t) > px:
            said.append(f"{key_of[pair]!r}: {t!r} is {w(t)} pixels wide, of {px}")
    for name, values in SETTINGS:
        if name in texts:
            v = max(min(w(texts[x]), 126) for x in values)
            if w(texts[name]) > 164 - v:
                said.append(f"the setting {texts[name]!r} is {w(texts[name])} pixels wide, of {164 - v} beside its values")
    for n in TABS:
        if w(by_en[n]) > 60:
            said.append(f"the tab {by_en[n]!r} is {w(by_en[n])} pixels wide, of 60")
    for hints in FOOTERS:
        left, right = 10, 310
        for h in hints:
            key, _, en = h.rpartition(":")
            if key:
                right -= w(key) + 8 + 6 + w(by_en[en]) + 10
            else:
                left += 18 + w(by_en[en]) + 12
        if left - 12 > right + 6:
            said.append(f"the hints {' / '.join(by_en[h.rpartition(':')[2]] for h in hints)} are {left - 12 - right - 6} pixels too wide together")
    return said


def load(code, all_pairs, key_of):
    path = HERE / f"{code}.json"
    texts = json.loads(path.read_text(encoding="utf-8"))
    out, errors = {}, []
    for pair in all_pairs:
        k = key_of[pair]
        t = texts.get(k)
        if not isinstance(t, str) or not t:
            errors.append(f"{path.name}: no text for {k!r}")
        elif specs(t) != specs(pair[0]):
            errors.append(f"{path.name}: {k!r}: {t!r} has not the same % marks, in the same order")
        elif any(ord(c) < 0x20 or ord(c) > 0xFFFF for c in t):
            errors.append(f"{path.name}: {k!r}: {t!r} has a letter the menu cannot draw")
        else:
            out[pair] = t
    for k in texts:
        if k not in key_of.values():
            errors.append(f"{path.name}: {k!r} is not a text of the menu any more")
    return out, errors


def table(lang, texts):
    rows = sorted((fnv(en, pt), t) for (en, pt), t in texts.items())
    hashes = [h for h, _ in rows]
    assert len(set(hashes)) == len(hashes), "two texts with one hash: change a letter of one"
    at, blob = {}, b""
    base = 12 + 8 * len(rows)
    for _, t in rows:
        if t not in at:
            at[t] = base + len(blob)
            blob += t.encode() + b"\0"
    out = b"LTR1" + struct.pack(">II", lang, len(rows)) + b"".join(struct.pack(">II", h, at[t]) for h, t in rows) + blob
    assert len(out) <= LIMIT, f"language {lang}: {len(out)} bytes, the mailbox has {LIMIT}"
    return out


def main():
    all_pairs = pairs()
    key_of = keys(all_pairs)
    if "--template" in sys.argv:
        print(json.dumps({key_of[p]: "" for p in all_pairs}, ensure_ascii=False, indent=1))
        return
    jersey, stock = fonts()
    if "--check" in sys.argv:
        code = sys.argv[sys.argv.index("--check") + 1]
        texts, errors = load(code, all_pairs, key_of)
        if not stock:
            sys.exit("build the menu first (make, in menu/): the widths need the SAROO's fonts")
        for pair, t in texts.items():
            missing = width(t, jersey, stock)[1]
            if missing:
                errors.append(f"{key_of[pair]!r}: {t!r}: the SAROO's fonts have no {''.join(missing)}")
        errors += fits(texts, key_of, jersey, stock)
        print("\n".join(errors) if errors else f"{code}: every text is there and fits")
        return
    errors, tables = [], {}
    for lang, code in LANGS.items():
        texts, e = load(code, all_pairs, key_of)
        errors += e
        if stock:
            for pair, t in texts.items():
                missing = width(t, jersey, stock)[1]
                if missing:
                    errors.append(f"{code}.json: {key_of[pair]!r}: the SAROO's fonts have no {''.join(missing)}")
            if not e:
                errors += [f"{code}.json: {x}" for x in fits(texts, key_of, jersey, stock)]
        if not e:
            tables[lang] = table(lang, texts)
    for i, name in enumerate(("English", "Portuguese") if stock else ()):  # the two the code holds
        errors += [f"{name}: {x}" for x in fits({p: p[i] for p in all_pairs}, key_of, jersey, stock)]
    if errors:
        sys.exit("\n".join(errors))
    (ROOT / "menu/build/tr").mkdir(parents=True, exist_ok=True)
    out = ["// Made by menu/tr/build.py from menu/tr/*.json: the menu's texts in the SAROO's other languages, as the menu",
           "// takes them (ui.h: ui_tr). Not to be edited by hand.", "#pragma once", "#include <stdint.h>", ""]
    for lang, blob in tables.items():
        (ROOT / f"menu/build/tr/{lang}.bin").write_bytes(blob)
        out.append(f"static const uint8_t menu_tr_{lang}[] = {{  // {LANGS[lang]}")
        out += ["    " + ",".join(str(b) for b in blob[i:i + 40]) + "," for i in range(0, len(blob), 40)]
        out.append("};")
    out.append("static const uint8_t *const menu_tr[14] = {" + ", ".join(f"menu_tr_{i}" if i in tables else "nullptr" for i in range(14)) + "};")
    out.append("static const uint16_t menu_tr_size[14] = {" + ", ".join(str(len(tables.get(i, b""))) for i in range(14)) + "};")
    (ROOT / "firmware/src/menu_tr.h").write_text("\n".join(out) + "\n")
    print(f"{len(all_pairs)} texts, {len(tables)} languages, the biggest table {max(map(len, tables.values()))} bytes of {LIMIT}")


if __name__ == "__main__":
    main()
