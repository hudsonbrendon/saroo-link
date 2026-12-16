// The Saturn driven from the Link (ss-agent/control.S at Saturn 0x02F20000):
//   reset: in a game, the agent's hook runs control's reset in the game's interrupt (SMPC SYSRES, the reset
//     button's own); in the SAROO's menu, the bit 31 of the virtual controller does the same.
//   the menu's buttons: ssfirm v0.9 reads the pad through the literal at 0x0200301C; pointed at control's vpad,
//     the menu also sees the bits we write. The Saturn caches the literal: it takes hold at the next reset.
//   a game by name: its place in the SAROO's list (IMGINFO, written by the SAROO), then reset, A, the page and
//     the row, A.
// A game that froze with its interrupts off cannot be reached: only the console's own button brings it back.
#include "saturn.h"
#include "cart.h"
#include "control_blob.h"
#include "menu_link.h"
#include "ra.h"
#include <HTTPClient.h>
#include <Preferences.h>

static const uint32_t CONTROL_MCU = 0x61F20000, CONTROL_SS = 0x02F20000, VPAD = CONTROL_SS + 0x40, BUTTONS = CONTROL_MCU + 0x100, VCALLS = CONTROL_MCU + 0x104;
static const uint32_t POKE = CONTROL_SS + 0x80, POKE_AT = CONTROL_MCU + 0x108, PEEK_AT = CONTROL_MCU + 0x114, PEEK_VAL = CONTROL_MCU + 0x118;
static const uint32_t PAD_LITERAL = 0x6100301C, PAD_READ = 0x020010E2;
static const uint32_t PLONG = CONTROL_SS + 0xB0, GPAD = CONTROL_SS + 0xC8, GPAD_REAL = CONTROL_MCU + 0x11C, PLONG_AT = CONTROL_MCU + 0x120;
// Daytona USA reads its pad through SGL's getter, called by way of this literal; control's gpad stands in for it.
static const uint32_t GAME_PAD_LITERAL = 0x06005224, GAME_PAD_GETTER = 0x06039808;
// pad2: a second player from the network, written by control's pad2 at the game's own word (see learn()).
static const uint32_t PAD2 = CONTROL_SS + 0x140, P2_AT = CONTROL_MCU + 0x128, P2_VAL = CONTROL_MCU + 0x12C, P2_PUSH_AT = CONTROL_MCU + 0x130;
static const uint32_t AGENT_RUNNING = 0x61F00438, AGENT_ENDS = 0x61F0044C, AGENT_CALLS = 0x61F0042C, AGENT_LAUNCHES = 0x61F00414, AGENT_HOOK_ON = 0x61F00430, AGENT_HOOK = 0x61F00434;
static const uint32_t IMGINFO = 0x61080000, IMGINFO_BYTES = 0x8000;
// ssfirm v0.9's menus in the SDRAM (MENU_DESC: num +0, current +4, handle +0x4CC). The SH-2's cache writes
// through, so what the menu writes is there to read: every step is checked, nothing is pressed blind.
static const uint32_t MAIN_MENU = 0x61016968, SEL_MENU = 0x61016E40, SEL_PAGE = 0x61011768, HANDLE = 0x4CC, SEL_HANDLE = 0x02001C04;
static const uint32_t PAD_A = 1 << 10, PAD_UP = 1 << 12, PAD_DOWN = 1 << 13, PAD_RT = 1 << 7, PAD_LT = 1 << 3, RESET_BIT = 0x80000000;
static const int ROWS = 12;  // the SAROO's list: 12 games a page

struct Job {
    char action[8], arg[160];
};
static QueueHandle_t jobs;

static bool rd32(uint32_t address, uint32_t &v) {
    uint8_t b[4];
    if (!cart_take(3000)) return false;
    bool ok = cart_read(address, b, 4);
    cart_give();
    v = be32(b);
    return ok;
}

static bool wr32(uint32_t address, uint32_t v) {
    uint8_t b[4];
    put32(b, v);
    if (!cart_take(3000)) return false;
    bool ok = cart_write(address, b, 4);
    cart_give();
    return ok;
}

// Is this counter moving (the code that bumps it running)?
static bool moving(uint32_t counter) {
    uint32_t a, b;
    if (!rd32(counter, a)) return false;
    delay(300);
    return rd32(counter, b) && a != b;
}

// control.S in place, and the menu's literal pointed at it (only over stock ssfirm v0.9's own value).
static bool place() {
    uint8_t have[sizeof control_blob];
    if (!cart_take(3000)) return false;
    bool ok = cart_read(CONTROL_MCU, have, sizeof have) && (!memcmp(have, control_blob, sizeof have) || cart_write(CONTROL_MCU, control_blob, sizeof control_blob));
    uint8_t have2[sizeof control_blob2];
    ok = ok && cart_read(CONTROL_MCU + 0x140, have2, sizeof have2) &&
         (!memcmp(have2, control_blob2, sizeof have2) || cart_write(CONTROL_MCU + 0x140, control_blob2, sizeof control_blob2));
    cart_give();
    uint32_t literal;
    if (ok && menu_link_there()) return true;  // the SAROO Link's menu reads control's buttons by itself
    if (!ok || !rd32(PAD_LITERAL, literal)) return false;
    if (literal == PAD_READ) {
        ok = wr32(PAD_LITERAL, VPAD);
        logf("saturn: menu's controller pointed at the Link (from the next reset)");
    } else if (literal != VPAD) {
        logf("saturn: menu's pad literal is %08lx, not ssfirm v0.9's: no buttons from the Link", (unsigned long)literal);
    }
    return ok;
}

static bool wait_for(uint32_t counter, uint32_t ms) {
    for (uint32_t t = millis(); millis() - t < ms;)
        if (moving(counter)) return true;
    return false;
}

// POSTs the URL set with action=button (a button pusher on the console's RESET, through Home Assistant or the
// like). False when none is set or it did not answer 2xx.
static bool button() {
    Preferences prefs;
    prefs.begin("saturn", true);
    String url = prefs.getString("button");
    prefs.end();
    if (!url.length()) return false;
    HTTPClient http;
    http.begin(url);
    int code = http.POST("");
    http.end();
    logf("saturn: asked for the RESET button: HTTP %d", code);
    return code >= 200 && code < 300;
}

static bool reset() {
    if (!place()) return false;
    if (moving(VCALLS)) {
        wr32(BUTTONS, RESET_BIT);
    } else if (moving(AGENT_CALLS)) {
        wr32(AGENT_HOOK, CONTROL_SS);  // ponytail: a pop-up shown right now would put its painter back; reset wins next time
        wr32(AGENT_HOOK_ON, 1);
    } else if (!button()) {
        logf("saturn: frozen with its interrupts off (or off): only the console's reset button brings it back");
        return false;
    }
    delay(1500);  // the BIOS logo, then the SAROO's menu
    if (!wait_for(VCALLS, 30000)) {  // a pusher on the button takes a few seconds more
        logf("saturn: reset sent, the menu does not answer (not ssfirm v0.9, or a game started by itself?)");
        return false;
    }
    logf("saturn: reset, in the SAROO's menu");
    return true;
}

// In a game: hold the byte `value` at `at` for `calls` of the agent's hook (a button in the game's own controller
// variable), and report the long at `peek` (the game's state) before and after. arg: "at value calls peek", hex but
// calls. ponytail: shares the agent's single hook with the pop-up; the last one placed wins.
static bool poke(const char *arg) {
    unsigned long at, value, calls, peek;
    uint32_t before, left = 1, after;
    if (sscanf(arg, "%lx %lx %lu %lx", &at, &value, &calls, &peek) != 4) return logf("saturn: poke wants \"at value calls peek\""), false;
    if (peek & 3) return logf("saturn: poke: peek %08lx is not a long's address (the SH-2 would stop on it)", peek), false;
    if (!place() || !moving(AGENT_CALLS)) return logf("saturn: poke: no game running"), false;
    bool ok = wr32(PEEK_AT, peek) && wr32(POKE_AT + 4, value) && wr32(POKE_AT + 8, 0) && wr32(POKE_AT, at) &&
              wr32(AGENT_HOOK, POKE) && wr32(AGENT_HOOK_ON, 1);
    delay(100);
    ok = ok && rd32(PEEK_VAL, before) && wr32(POKE_AT + 8, calls);
    for (uint32_t t = millis(); ok && left && millis() - t < 10000; delay(20)) ok = rd32(POKE_AT + 8, left);
    delay(500);
    ok = ok && rd32(PEEK_VAL, after);
    wr32(AGENT_HOOK_ON, 0);
    logf("saturn: poke %08lx=%02lx x%lu: %08lx was %08lx, now %08lx%s", at, value, calls, peek, (unsigned long)before, (unsigned long)after, ok && !left ? "" : " (not done)");
    return ok && !left;
}

// Runs control's routine at `hook` in the game (the agent's hook) until the word at `flag` reads 0.
static bool hook_until(uint32_t hook, uint32_t flag) {
    uint32_t left = 1;
    bool ok = wr32(AGENT_HOOK, hook) && wr32(AGENT_HOOK_ON, 1);
    for (uint32_t t = millis(); ok && left && millis() - t < 5000; delay(20)) ok = rd32(flag, left);
    wr32(AGENT_HOOK_ON, 0);
    return ok && !left;
}

// The long at a game's address, read by the SH-2 itself (control's poke, nothing written).
static bool peek(uint32_t at, uint32_t &v) {
    const uint32_t none = 0xA5A5A5A5;
    bool ok = wr32(POKE_AT + 8, 0) && wr32(PEEK_AT, at) && wr32(PEEK_VAL, none) && wr32(AGENT_HOOK, POKE) && wr32(AGENT_HOOK_ON, 1);
    v = none;
    for (uint32_t t = millis(); ok && v == none && millis() - t < 3000; delay(20)) ok = rd32(PEEK_VAL, v);
    wr32(AGENT_HOOK_ON, 0);
    return ok && v != none;
}

// The game's controller pointed at control's gpad, so `buttons` reaches it (only Daytona USA's is known).
static bool game_pad() {
    uint32_t lit;
    if (!peek(GAME_PAD_LITERAL, lit)) return logf("saturn: the game does not answer"), false;
    if (lit == GPAD) return true;
    if (lit != GAME_PAD_GETTER) return logf("saturn: this game's controller is not one the Link knows"), false;
    bool ok = wr32(GPAD_REAL, GAME_PAD_GETTER) && wr32(PLONG_AT + 4, GPAD) && wr32(PLONG_AT, GAME_PAD_LITERAL) && hook_until(PLONG, PLONG_AT);
    logf("saturn: the game's controller %s", ok ? "takes the Link's buttons" : "could not be pointed at the Link");
    return ok;
}

static bool press(uint32_t bits) {
    bool ok = wr32(BUTTONS, bits);
    delay(120);  // the menu takes a key held for ~3 frames
    ok = wr32(BUTTONS, 0) && ok;
    delay(180);
    return ok;
}

// The game's place in the SAROO's list: an exact name first, else the first that contains name (case ignored).
static int find(const String &name, String &found) {
    uint8_t *info = (uint8_t *)ps_malloc(IMGINFO_BYTES);
    if (!info) return -1;
    bool ok = cart_take(3000);
    if (ok) {
        ok = cart_read(IMGINFO, info, IMGINFO_BYTES);
        cart_give();
    }
    int count = ok ? (int)(info[0] | info[1] << 8 | info[2] << 16 | info[3] << 24) : 0;  // the SAROO writes it little-endian
    String want = name;
    want.toLowerCase();
    int index = -1;
    for (int i = 0; i < count && i < 1000 && 8 + 4 * i <= (int)IMGINFO_BYTES; i++) {
        const uint8_t *p = info + 4 + 4 * i;
        uint32_t at = p[0] | p[1] << 8 | p[2] << 16 | p[3] << 24;
        if (at >= IMGINFO_BYTES) break;
        String game = String((const char *)info + at).substring(0, 128), low = game;
        low.toLowerCase();
        if (low == want || (index < 0 && low.indexOf(want) >= 0)) index = i, found = game;
        if (low == want) break;
    }
    free(info);
    return index;
}

// Wait until the word at address passes ok (true) or ms go by.
static bool until(uint32_t address, bool (*ok)(uint32_t), uint32_t ms) {
    uint32_t v;
    for (uint32_t t = millis(); millis() - t < ms; delay(100))
        if (rd32(address, v) && ok(v)) return true;
    return false;
}

// The agent counts game starts: the game is running once that moves.
static bool started(const String &game, uint32_t launches) {
    for (uint32_t t = millis(), now; millis() - t < 40000; delay(1000))
        if (rd32(AGENT_LAUNCHES, now) && now != launches) {
            logf("saturn: %s started", game.c_str());
            return true;
        }
    logf("saturn: chose %s, the game did not start within 40 s", game.c_str());
    return false;
}

static bool launch(const String &name) {
    String game;
    int index = find(name, game);
    if (index < 0) {
        logf("saturn: no game \"%s\" in the SAROO's list", name.c_str());
        return false;
    }
    uint32_t launches = 0, page = 0, row = 0;
    rd32(AGENT_LAUNCHES, launches);
    if (menu_link_there()) {  // the SAROO Link's menu: back to it if a game runs, then the game by its place
        cart_files_pause(30000);  // the menu back from a game is when the saves are copied: not under the next one's start
        if (!menu_link_alive() && !reset()) return false;
        for (uint32_t t = millis(); !menu_link_alive() && millis() - t < 15000;) delay(250);
        if (!menu_link_alive() || !menu_link_launch(index)) return logf("saturn: the menu did not take the game"), false;
        return started(game, launches);
    }
    // Marks the menu wipes as it builds itself anew: then what is read below is this boot's, not the last one's.
    wr32(MAIN_MENU, 0);
    wr32(SEL_MENU + HANDLE, 0);
    if (!reset()) return false;
    if (!until(MAIN_MENU, [](uint32_t n) { return n > 0; }, 10000)) return logf("saturn: the SAROO's menu did not come up"), false;
    delay(500);
    for (int i = 0; i < 8 && rd32(MAIN_MENU + 4, row) && row; i++) press(PAD_UP);  // "select game" is the first line
    press(PAD_A);
    // The list is there once select_game() has set its handle and filled it: a DOWN before that turns the page.
    if (!until(SEL_MENU + HANDLE, [](uint32_t h) { return h == SEL_HANDLE; }, 8000) || !until(SEL_MENU, [](uint32_t n) { return n > 0; }, 8000))
        return logf("saturn: the game list did not open (categories on the card?)"), false;
    delay(300);
    // Page and row read before every press: a press the menu takes late can overshoot the last row and turn the
    // page (seen: page 1 row 5 for Daytona USA, row 5 of page 0), so the page is checked again each time.
    const uint32_t want_page = index / ROWS, want_row = index % ROWS;
    // The menu sometimes takes a press late: each press waits for the page or row to change (or 1 s) before the
    // next is chosen, and the place is read again once things settle.
    for (int i = 0; i < 4 * ROWS && rd32(SEL_PAGE, page) && rd32(SEL_MENU + 4, row); i++) {
        if (page == want_page && row == want_row) {
            delay(600);
            uint32_t p2 = 0, r2 = 0;
            if (rd32(SEL_PAGE, p2) && rd32(SEL_MENU + 4, r2) && p2 == want_page && r2 == want_row) break;
            continue;
        }
        press(page != want_page ? (page > want_page ? PAD_LT : PAD_RT) : row < want_row ? PAD_DOWN : PAD_UP);
        for (uint32_t t = millis(), p2, r2; millis() - t < 1000 && rd32(SEL_PAGE, p2) && rd32(SEL_MENU + 4, r2) && p2 == page && r2 == row;) delay(50);
        delay(150);  // the menu redraws a turned page before it reads the pad again
    }
    if (!rd32(SEL_PAGE, page) || !rd32(SEL_MENU + 4, row) || page * ROWS + row != (uint32_t)index)
        return logf("saturn: could not reach %s in the list (page %lu row %lu)", game.c_str(), (unsigned long)page, (unsigned long)row), false;
    press(PAD_A);
    return started(game, launches);
}

// A game that froze with its interrupts off is brought back only by the console's RESET button. The Link watches
// for it (neither the agent nor the menu's controller called for FROZEN_MS) and asks for the button at a URL the
// user set (POST /saturn action=button&name=<url>, e.g. a Home Assistant webhook that runs a button pusher), then
// waits for the menu and starts the game it last started again. Pressed again if nothing comes back, up to 3 times.
static const uint32_t FROZEN_MS = 30000, BACK_MS = 90000;
static String last_game;

static uint32_t presses, still_since = millis();

bool saturn_alive() { return millis() - still_since < FROZEN_MS; }

static void watch() {
    static uint32_t calls, vcalls, pressed_at;
    uint32_t a, v;
    if (!cart_ready || !rd32(AGENT_CALLS, a) || !rd32(VCALLS, v)) return;
    static bool seen;
    if (!seen) return (void)(calls = a, vcalls = v, seen = true);  // a first look: nothing to compare with yet
    if (a != calls || v != vcalls || menu_link_alive()) {  // alive: in a game (agent), the SAROO's menu (its controller) or ours (its frames)
        // A deferral cut off by a freeze leaves the agent's RUNNING set, and a RESET does not reboot the MCU that
        // would clear it: then no RA copy and no pop-up ever run again. A real run lasts milliseconds, so RUNNING
        // still set with ENDS unmoved across two looks 5 s apart, the game alive, is that.
        static uint32_t ends, stuck;
        uint32_t r, e;
        if (a != calls && rd32(AGENT_RUNNING, r) && rd32(AGENT_ENDS, e)) {
            if (r && e == ends && ++stuck >= 2) logf("saturn: the agent's RUNNING was stuck, cleared"), wr32(AGENT_RUNNING, 0), stuck = 0;
            else if (!r || e != ends) stuck = 0;
            ends = e;
        }
        static bool in_game;
        if (in_game && a == calls) logf("saturn: the game left for the SAROO's menu");  // ponytail: logged only, a RESET to pick another game looks the same
        in_game = a != calls;
        calls = a, vcalls = v, still_since = millis();
        if (presses) {
            logf("saturn: back after the RESET button");
            presses = 0;
            if (last_game.length()) launch(last_game);
        }
        return;
    }
    if (millis() - still_since < FROZEN_MS || (presses && millis() - pressed_at < BACK_MS) || presses >= 3) return;
    logf("saturn: frozen for %lu s", (unsigned long)((millis() - still_since) / 1000));
    presses++, pressed_at = millis();
    if (!button()) logf("saturn: no RESET button set (action=button), only someone at the console can help"), presses = 3;
}

// Where a game keeps its controller, found by watching its work RAM-H: a snapshot with nothing pressed ("idle"),
// one with A held ("held") and one released again ("idle2"). A word that flips only A's bit (0x0400, either way
// round) between them and comes back is one; so is a byte that flips 0x04 (the SMPC's first byte). Held on player
// 2's pad, these are player 2's. ponytail: work RAM-H only, 4 KiB a game interrupt (~8 s a snapshot).
static const uint32_t WRAM_H = 0x06000000, WRAM_N = 0x100000;
static uint8_t *learnt[3];

static bool learn(const char *step) {
    int i = !strcmp(step, "idle") ? 0 : !strcmp(step, "held") ? 1 : !strcmp(step, "idle2") ? 2 : -1;
    if (i < 0) return logf("saturn: learn wants idle, held or idle2"), false;
    if (!learnt[i] && !(learnt[i] = (uint8_t *)ps_malloc(WRAM_N))) return logf("saturn: learn: no memory"), false;
    uint32_t t = millis();
    for (uint32_t at = 0; at < WRAM_N; at += 4096)
        if (!ra_ram(WRAM_H + at, learnt[i] + at, 4096)) return logf("saturn: learn: the game did not answer at %08lx", (unsigned long)(WRAM_H + at)), false;
    logf("saturn: learn: %s taken in %lu s", step, (unsigned long)((millis() - t) / 1000));
    if (i != 2 || !learnt[0] || !learnt[1]) return true;
    const uint8_t *a = learnt[0], *h = learnt[1], *b = learnt[2];
    int n = 0;
    for (uint32_t at = 0; at < WRAM_N && n < 24; at++) {
        if (a[at] != b[at]) continue;  // the place came back when A was let go
        bool word = !(at & 1) && a[at + 1] == b[at + 1] && a[at + 1] == h[at + 1] && (a[at] ^ h[at]) == 0x04;
        if (word) logf("saturn: learn: word %08lx %04x -> %04x", (unsigned long)(WRAM_H + at), a[at] << 8 | a[at + 1], h[at] << 8 | h[at + 1]), n++;
        else if ((a[at] ^ h[at]) == 0x04) logf("saturn: learn: byte %08lx %02x -> %02x", (unsigned long)(WRAM_H + at), a[at], h[at]), n++;
    }
    logf("saturn: learn: %d place%s for the pad%s", n, n == 1 ? "" : "s", n == 24 ? " (the first 24)" : "");
    return true;
}

// Player 2 from the network at the game's word `at` (and its push word, or 0): "at push", or "off".
static bool p2(const char *arg) {
    unsigned long at = 0, push = 0;
    bool off = !strcmp(arg, "off");
    if (!off && (sscanf(arg, "%lx %lx", &at, &push) < 1 || at & 1 || push & 1 || at < WRAM_H || at >= WRAM_H + WRAM_N))
        return logf("saturn: p2 wants \"at [push]\", even addresses in work RAM-H, or off"), false;
    if (off) {
        bool ok = wr32(AGENT_HOOK_ON, 0) && wr32(P2_AT, 0);
        logf("saturn: player 2 from the network off");
        return ok;
    }
    if (!place() || !moving(AGENT_CALLS)) return logf("saturn: p2: no game running"), false;
    bool ok = wr32(P2_VAL, 0xFFFF) && wr32(P2_PUSH_AT, push) && wr32(P2_AT, at) && wr32(AGENT_HOOK, PAD2) && wr32(AGENT_HOOK_ON, 1);
    logf("saturn: player 2 from the network at %08lx%s (the pop-ups are off meanwhile)", at, ok ? "" : ": could not set it");
    return ok;
}

bool saturn_p2_buttons(uint16_t pressed) { return wr32(P2_VAL, ~pressed & 0xFFFF); }

static void saturn_task(void *) {
    for (Job job;;) {
        if (!xQueueReceive(jobs, &job, pdMS_TO_TICKS(5000))) {
            watch();
            continue;
        }
        if (!strcmp(job.action, "button")) {
            Preferences prefs;
            prefs.begin("saturn");
            prefs.putString("button", job.arg);
            prefs.end();
            logf("saturn: RESET button %s", job.arg[0] ? "set" : "cleared");
            presses = 0;  // try again with it
        } else if (!cart_ready) {
            logf("saturn: no SAROO on the cable");
        } else if (!strcmp(job.action, "reset")) {
            reset();
        } else if (!strcmp(job.action, "launch")) {
            if (launch(job.arg)) last_game = job.arg;
        } else if (!strcmp(job.action, "poke")) {
            poke(job.arg);
        } else if (!strcmp(job.action, "learn")) {
            learn(job.arg);
        } else if (!strcmp(job.action, "p2")) {
            p2(job.arg);
        } else if (!strcmp(job.action, "press")) {
            place() && (!moving(AGENT_CALLS) || game_pad()) && press(strtoul(job.arg, nullptr, 0) & 0xFFFF);
        }
    }
}

void saturn_begin() {
    jobs = xQueueCreate(2, sizeof(Job));
    xTaskCreate(saturn_task, "saturn", 6144, nullptr, 2, nullptr);
}

bool saturn_do(const String &action, const String &arg) {
    if (action != "reset" && action != "launch" && action != "press" && action != "button" && action != "poke" && action != "learn" && action != "p2") return false;
    Job job = {};
    strlcpy(job.action, action.c_str(), sizeof job.action);
    strlcpy(job.arg, arg.c_str(), sizeof job.arg);
    return xQueueSend(jobs, &job, 0) == pdTRUE;
}
