// The SAROO Link's menu on the Saturn (menu/ in this repo) and the Link: a mailbox in the cartridge's SDRAM
// (menu/src/link_mail.h), looked at four times a second through the SAROO's monitor while the menu runs. In go
// the Link's state for the menu's screens (network, RetroAchievements, the QR codes, which games have
// achievements), out come the requests typed on the TV (Wi-Fi, RetroAchievements login, the card's saves), and a
// game asked for on the web page goes in to be started.
#include "menu_link.h"
#include <LittleFS.h>
#include <MD5Builder.h>
#include <Preferences.h>
#include <WiFi.h>
#include <algorithm>
#include <time.h>
#include <vector>
#include "card_path.h"
#include "cart.h"
#include "discord.h"
#include "drive.h"
#include "about_text.h"
#include "cheats.h"
#include "cheats_text.h"
#include "files.h"
#include "fwupdate.h"
#include "games.h"
#include "games_list.h"
#include "json.h"
#include "played.h"
#include "qrcode.h"
#include "ra.h"
#include "saves.h"
#include "saves_format.h"
#include "../../menu/src/link_mail.h"
#include "menu_tr.h"

static volatile bool there, alive;
static const uint32_t IMGINFO = 0x61080000, IMGINFO_BYTES = 0x8000;
#define OFF(f) MAIL_OFF(f)

static bool rd(uint32_t off, void *dst, uint32_t n) {
    if (!cart_take(2000)) return false;
    bool ok = cart_read(MAIL_MCU + off, (uint8_t *)dst, n);
    cart_give();
    return ok;
}

static bool wr(uint32_t off, const void *src, uint32_t n) {
    if (!cart_take(2000)) return false;
    bool ok = cart_write(MAIL_MCU + off, (const uint8_t *)src, n);
    cart_give();
    return ok;
}

static bool wr32(uint32_t off, uint32_t v) {
    uint8_t b[4];
    put32(b, v);
    return wr(off, b, 4);
}

// A text for the TV, in the SAROO's language there: Portuguese and English as written here, the other twelve from
// menu_tr.h (menu/tr/build.py), the tables the menu itself looks its texts up in (menu/ui/ui.c: ui_tr).
static uint32_t tv_lang = 1;
static const char *T(const char *en, const char *pt) {
    if (tv_lang == 2) return pt;
    const uint8_t *t = tv_lang < 14 ? menu_tr[tv_lang] : nullptr;
    if (!t) return en;
    uint32_t h = 2166136261u;
    for (const char *p = en; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    h *= 16777619u;
    for (const char *p = pt; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
    for (int lo = 0, hi = (int)be32(t + 8) - 1; lo <= hi;) {
        int mid = (lo + hi) / 2;
        uint32_t at = be32(t + 12 + mid * 8);
        if (at == h) return (const char *)t + be32(t + 16 + mid * 8);
        if (at < h) lo = mid + 1;
        else hi = mid - 1;
    }
    return en;
}

const char *menu_text(const char *en, const char *pt) { return T(en, pt); }

static String with(const char *text, ...) {
    char out[sizeof(mail::ack_text)];
    va_list args;
    va_start(args, text);
    vsnprintf(out, sizeof out, text, args);
    va_end(args);
    return out;
}

// The menu's texts in the language the TV is in (lang, written by the menu): the whole table, its language last,
// so the menu never reads half of one.
static void put_tr(uint32_t lang, bool force) {
    static uint32_t sent = ~0u;
    if (force) sent = ~0u;
    if (lang == sent || lang >= 14 || !menu_tr[lang]) return;
    std::vector<uint8_t> t(menu_tr[lang], menu_tr[lang] + menu_tr_size[lang]);
    put32(&t[4], ~0u);
    if (wr(OFF(tr), t.data(), t.size()) && wr32(OFF(tr) + 4, lang)) sent = lang, logf("menu: its texts in language %lu sent", (unsigned long)lang);
}

// The Link's heartbeat: the menu takes it for gone when this stops moving for 10 s.
static void beat() {
    static uint32_t n;
    wr32(OFF(beat), ++n);
}

// Waits, still beating (the menu waits for the answer).
static void wait(uint32_t ms) {
    for (uint32_t t = millis(); millis() - t < ms; delay(250)) beat();
}

// ---------------------------------------------------------------- what the menu shows

static uint8_t qr_buf[sizeof(mail_qr)];

static void grab(esp_qrcode_handle_t q) {
    int n = esp_qrcode_get_size(q);
    if (n * n > MAIL_QR) n = 0;
    put32(qr_buf, n);
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) qr_buf[4 + y * n + x] = esp_qrcode_get_module(q, x, y);
}

static bool put_qr(uint32_t off, const String &text) {
    memset(qr_buf, 0, sizeof qr_buf);
    esp_qrcode_config_t cfg = ESP_QRCODE_CONFIG_DEFAULT();
    cfg.display_func = grab;
    cfg.max_qrcode_version = 6;  // 41 modules: what the panel holds at 2 pixels each
    if (text.length()) esp_qrcode_generate(&cfg, text.c_str());
    uint32_t n = be32(qr_buf);
    return wr(off, qr_buf, 4 + n * n);
}

static void put_state(bool force) {
    static uint8_t last[0x9C];
    static String last_url = "-", last_user = "-";
    uint8_t s[0x9C] = {};
    auto at = [&](uint32_t off) { return s + off - OFF(flags); };
    RaState ra = ra_state();
    bool wifi = WiFi.status() == WL_CONNECTED, ap = WiFi.getMode() & WIFI_AP;
    int with = 0, total = 0;
    games_count(with, total);
    String ip = wifi ? WiFi.localIP().toString() : ap ? WiFi.softAPIP().toString() : "";
    put32(at(OFF(flags)), (wifi ? FLAG_WIFI : 0) | (ra.user.length() ? FLAG_RA : 0) | (ap ? FLAG_AP : 0));
    put32(at(OFF(rssi)), wifi ? (uint32_t)WiFi.RSSI() : 0);
    put32(at(OFF(ra_points)), ra.score);
    put32(at(OFF(ra_games)), with);
    put32(at(OFF(games_total)), total);
    strlcpy((char *)at(OFF(version)), LINK_VERSION, 16);
    strlcpy((char *)at(OFF(ssid)), wifi ? WiFi.SSID().c_str() : "", 36);
    strlcpy((char *)at(OFF(ip)), ip.c_str(), 16);
    strlcpy((char *)at(OFF(ra_user)), ra.user.c_str(), 32);
    struct tm t;
    if (link_time(t)) {
        auto bcd = [](int v) { return (uint8_t)((v / 10) << 4 | v % 10); };
        int year = t.tm_year + 1900;
        uint8_t now[8] = {bcd(year / 100), bcd(year % 100), (uint8_t)(t.tm_wday << 4 | (t.tm_mon + 1)), bcd(t.tm_mday), bcd(t.tm_hour), bcd(t.tm_min), bcd(t.tm_sec), 1};
        memcpy(at(OFF(now)), now, sizeof now);
        strftime((char *)at(OFF(clock)), 8, "%H:%M", &t);
    }
    UpdateView up = update_view();
    strlcpy((char *)at(OFF(latest)), up.latest.c_str(), 16);
    put32(at(OFF(update)), (up.automatic ? UPDATE_AUTO : 0) | (up.newer ? UPDATE_NEWER : 0));
    if (force || memcmp(s, last, sizeof s)) {
        if (wr(OFF(flags), s, sizeof s)) memcpy(last, s, sizeof s);
    }
    String url = ip.length() ? "http://" + ip + "/" : "";
    if (force || url != last_url) {
        if (put_qr(OFF(web), url)) last_url = url;
    }
    if (force || ra.user != last_user) {
        if (put_qr(OFF(profile), ra.user.length() ? "https://retroachievements.org/user/" + ra.user : "")) last_user = ra.user;
    }
}

// How many saves the Link's copy of the card's save file holds: what a copy in the Drive holds.
static uint32_t saves_count() {
    static String of = "-";
    static uint32_t n;
    String md5 = saves_md5();
    uint8_t *data;
    size_t size;
    if (md5 == of || !saves_copy(data, size)) return n;
    static SsSave got[64];
    n = 0;
    for (int g = 1, games = ss_games(data, size); g <= games; g++) n += min(ss_list(data + g * SS_AREA, got, 64), 64);
    free(data);
    of = md5;
    return n;
}

// Google Drive for its tab: the state, and the sign-in page as a QR while a code waits to be typed.
static void put_drive(bool force) {
    static mail_drive last;
    static String qr_shown = "-";
    mail_drive d = {};
    DriveView v = drive_view();
    put32((uint8_t *)&d.state, v.state);
    put32((uint8_t *)&d.copies, v.copies);
    put32((uint8_t *)&d.saves, saves_count());
    strlcpy(d.code, v.code.c_str(), sizeof d.code);
    strlcpy(d.account, v.account.c_str(), sizeof d.account);
    strlcpy(d.busy, v.busy.c_str(), sizeof d.busy);
    strlcpy(d.error, v.error.c_str(), sizeof d.error);
    if (v.last.length() >= 10)  // Google's "2026-12-14T15:04:05.000Z": the day only (the Link keeps no time zone, a UTC hour misleads)
        snprintf(d.last, sizeof d.last, "%s/%s", v.last.substring(8, 10).c_str(), v.last.substring(5, 7).c_str());
    if ((force || memcmp(&d, &last, sizeof d)) && wr(OFF(drive), &d, sizeof d)) last = d;
    // the page where the code is typed; once linked, the folder the copies are in
    String url = v.state == DRIVE_CODE ? "https://www.google.com/device" : v.folder.length() ? "https://drive.google.com/drive/folders/" + v.folder : "";
    if ((force || url != qr_shown) && put_qr(OFF(drive_qr), url)) qr_shown = url;
}

// Discord for its tab: the state, and Discord's page with the code in it as a QR while the code waits.
static void put_discord(bool force) {
    static mail_discord last;
    static String qr_shown = "-";
    mail_discord d = {};
    DiscordView v = discord_view();
    put32((uint8_t *)&d.state, v.state);
    strlcpy(d.code, v.code.c_str(), sizeof d.code);
    strlcpy(d.account, v.account.c_str(), sizeof d.account);
    strlcpy(d.error, v.error.c_str(), sizeof d.error);
    if ((force || memcmp(&d, &last, sizeof d)) && wr(OFF(discord), &d, sizeof d)) last = d;
    String url = v.state == DISCORD_CODE ? (v.url.length() ? v.url : String("https://discord.com/activate")) : "";
    if ((force || url != qr_shown) && put_qr(OFF(discord_qr), url)) qr_shown = url;
}

// The card's settings for the Settings tab: two numbers of saroocfg.txt, and whether the menu's music and picture
// are there, put aside (*.off: the SAROO does not look for those names) or missing.
static const char *const MUSIC[] = {"/SAROO/bgsound.pcm", "/SAROO/bgsound_r.pcm"}, *const PICTURE[] = {"/SAROO/mainmenu_bg.gif"};
static const char *const SET_NAMES[] = SET_KEYS;

static uint32_t aside(const char *const *files, int n, const String &listing) {
    uint32_t v = 0;
    for (int i = 0; i < n; i++) {
        String name = String(files[i]).substring(7);
        const char *at = listing.c_str(), *entry;
        bool dir;
        uint32_t size;
        for (size_t k; ls_entry(at, dir, size, entry, k);) {
            String e(entry, k);
            if (!dir && e.equalsIgnoreCase(name)) v = 1;
            if (!dir && e.equalsIgnoreCase(name + ".off") && !v) v = 2;
        }
    }
    return v;
}

static bool read_card(uint32_t v[SETS]) {
    String listing;
    if (!cart_files_ok() || !cart_take(5000)) return false;
    bool ok = cart_cmd("ls /SAROO", &listing, 3000);
    cart_give();
    if (!ok) return false;
    v[SET_SORT] = config_value("sort_mode", 0);
    v[SET_UPDATE] = config_value("auto_update", 0);
    v[SET_MUSIC] = aside(MUSIC, 2, listing);
    v[SET_BACKGROUND] = aside(PICTURE, 1, listing);
    v[SET_THEME] = config_value("link_theme", 0);
    return true;
}

static void put_card() {
    uint32_t got[SETS], v[1 + SETS];
    if (!there || !read_card(got)) return;
    put32((uint8_t *)&v[0], 1);
    for (int i = 0; i < SETS; i++) put32((uint8_t *)&v[1 + i], got[i]);
    wr(OFF(card_known), v, sizeof v);
}

// music, background: 1 back where the SAROO looks, 2 put aside. ok: it was done.
static String set_card(const char *key, int value, bool *done = nullptr) {
    int which = -1, err = 0;
    for (int i = 0; i < SETS; i++)
        if (!strcmp(key, SET_NAMES[i])) which = i;
    if (which == SET_SORT && value >= 0 && value <= 2) err = config_set("sort_mode", String(value)) ? 0 : 99;
    else if (which == SET_UPDATE && (value == 0 || value == 1)) err = config_set("auto_update", String(value)) ? 0 : 99;
    else if (which == SET_THEME && value >= 0 && value < 64) err = config_set("link_theme", String(value)) ? 0 : 99;
    else if ((which == SET_MUSIC || which == SET_BACKGROUND) && (value == 1 || value == 2)) {
        const char *const *files = which == SET_MUSIC ? MUSIC : PICTURE;
        String listing;
        if (!cart_take(5000)) return T("The SAROO is busy.", "O SAROO está ocupado.");
        cart_cmd("ls /SAROO", &listing, 3000);
        cart_give();
        for (int i = 0; i < (which == SET_MUSIC ? 2 : 1) && !err; i++) {
            const char *one[] = {files[i]};
            uint32_t now = aside(one, 1, listing);
            if (value == 2 && now == 1) err = card_move(files[i], String(files[i]) + ".off");
            if (value == 1 && now == 2) err = card_move(String(files[i]) + ".off", files[i]);
        }
    } else err = 400;
    logf("menu: %s = %d: %d", key, value, err);
    put_card();
    if (done) *done = !err;
    if (err == -4) return T("That file is too big to move this way.", "Arquivo grande demais pra mover assim.");
    if (err) return T("Could not change it.", "Não deu pra mudar.");
    if (which == SET_SORT || which == SET_UPDATE) return T("Saved. Counts from the next power-on.", "Salvo. Vale quando ligar de novo.");
    return T("Saved on the card.", "Salvo no cartão.");
}

// An entry of IMGINFO as a folder of /SAROO/ISO: the SAROO's menu at 594a15e lists the folders themselves; an older one
// had "folder/image" there.
static String folder_of(const String &entry) {
    int slash = entry.indexOf('/');
    return slash > 0 ? entry.substring(0, slash) : entry;
}

// The folder (under /SAROO/ISO) of the game at a place of the SAROO's list (IMGINFO: the category on the TV), "" none.
// ponytail: the folder is taken from /SAROO/ISO; a card with categories (folders of folders) is not handled.
static String folder_at(uint32_t index) {
    uint8_t *info = (uint8_t *)ps_malloc(IMGINFO_BYTES);
    String folder;
    bool ok = info && cart_take(3000);
    if (ok) ok = cart_read(IMGINFO, info, IMGINFO_BYTES), cart_give();
    uint32_t count = ok ? info[0] | info[1] << 8 | info[2] << 16 | info[3] << 24 : 0;
    if (index < count && 8 + 4 * count <= IMGINFO_BYTES) {
        const uint8_t *p = info + 4 + 4 * index;
        uint32_t at = p[0] | p[1] << 8 | p[2] << 16 | p[3] << 24;
        if (at < IMGINFO_BYTES) folder = folder_of(String((const char *)info + at).substring(0, 160));
    }
    free(info);
    return folder;
}

// The places of the SAROO's list of the folders asked for (-1: not on it).
static std::vector<int> places_of(const std::vector<String> &folders) {
    std::vector<int> out(folders.size(), -1);
    uint8_t *info = (uint8_t *)ps_malloc(IMGINFO_BYTES);
    bool ok = info && cart_take(3000);
    if (ok) ok = cart_read(IMGINFO, info, IMGINFO_BYTES), cart_give();
    uint32_t count = ok ? info[0] | info[1] << 8 | info[2] << 16 | info[3] << 24 : 0;
    if (count > MAIL_GAMES || 8 + 4 * count > IMGINFO_BYTES) count = 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *p = info + 4 + 4 * i;
        uint32_t at = p[0] | p[1] << 8 | p[2] << 16 | p[3] << 24;
        String folder = folder_of(at < IMGINFO_BYTES ? String((const char *)info + at).substring(0, 160) : "");
        for (size_t k = 0; k < folders.size(); k++)
            if (folder.length() && out[k] < 0 && folder == folders[k]) out[k] = i;
    }
    free(info);
    return out;
}

// A folder's disc: its header's MD5 (what RetroAchievements, the playtime and the cheats name a game by) and its id.
static bool disc_of(const String &folder, String &md5, String &gid) {
    uint8_t header[512];
    bool ok = cart_files_ok() && cart_take(5000);
    if (ok) ok = game_header(String(GAMES_DIR) + "/" + folder, header), cart_give();
    if (!ok) return false;
    MD5Builder m;
    m.begin();
    m.add(header, sizeof header);
    m.calculate();
    md5 = m.toString();
    gid = String((const char *)header + 0x20, 16);
    return true;
}

// Text cut to fit n bytes with its zero, never in the middle of a character.
static void put_text(char *dst, const String &text, size_t n) {
    size_t k = text.length() < n ? text.length() : n - 1;
    while (k && k < text.length() && ((uint8_t)text[k] & 0xC0) == 0x80) k--;
    memcpy(dst, text.c_str(), k);
    dst[k] = 0;
}

// When a game last started, as the TV's language writes a date; "" never.
static String when(uint32_t unix_time) {
    if (!unix_time) return "";
    time_t t = unix_time + (link_offset() == CLOCK_UNSET ? 0 : (time_t)link_offset() * 60);
    struct tm tm;
    char out[16];
    gmtime_r(&t, &tm);
    strftime(out, sizeof out, tv_lang == 1 ? "%d %b %Y" : tv_lang == 0 || tv_lang == 3 || tv_lang == 6 ? "%Y-%m-%d" : tv_lang == 5 || tv_lang == 7 || tv_lang == 10 || tv_lang == 13 ? "%d.%m.%Y" : "%d/%m/%Y", &tm);
    return out;
}

static std::vector<CheatBlock> blocks_of(const String &md5) {
    std::vector<CheatBlock> all = cheat_blocks(cheats_get(md5).c_str()), out;
    for (CheatBlock &b : all)
        if (b.codes) out.push_back(b);
    return out;
}

// A game of the SAROO's list for its Options screen on the TV: what it is, its expansion memory, a favourite, or gone.
static String game_request(const char *place, const char *what) {
    mail_game g = {};
    uint32_t index = atoi(place);
    String folder = folder_at(index), said;
    if (!folder.length()) return T("That game was not found.", "Não achei esse jogo.");
    String dir = String(GAMES_DIR) + "/" + folder, gid, md5;
    disc_of(folder, md5, gid);
    String w = what;
    if (w.startsWith("exmem=") && gid.length()) {
        int n = w.substring(6).toInt();
        bool done = config_game_set(gid, "exmem_", n == 1 ? "exmem_1M" : n == 2 ? "exmem_4M" : "");
        said = done ? T("Saved. Counts when the game starts.", "Salvo. Vale quando o jogo abrir.") : T("Could not save it.", "Não deu pra salvar.");
    } else if (w.startsWith("exmem=")) {
        said = T("This disc has no id the SAROO reads.", "Esse disco não tem um id que o SAROO leia.");
    } else if (w.startsWith("fav=")) {
        bool on = w.substring(4).toInt();
        said = !played_fav(md5, on) ? T("Could not save it.", "Não deu pra salvar.") : on ? T("A favourite now.", "Agora é favorito.") : T("Not a favourite any more.", "Não é mais favorito.");
    } else if (w == "cover=0") {
        bool done = !cover_of(folder, true);
        said = done ? T("Cover removed. Gone at the next power-on.", "Capa tirada. Some quando ligar de novo.") : T("Could not take the cover away.", "Não deu pra tirar a capa.");
    } else if (w == "remove") {
        int err = card_rmdir(dir);
        logf("menu: %s removed from the TV: %d", dir.c_str(), err);
        games_scan();
        said = err ? T("Could not remove all of it.", "Não deu pra apagar tudo.") : T("Removed. Off the list at the next power-on.", "Apagado. Sai da lista quando ligar de novo.");
        if (!err) folder = "";
    }
    String section = gid.length() ? config_game(gid) : "";
    Played p = played_get(md5);
    std::vector<CheatBlock> cheats = blocks_of(md5);
    uint32_t on = 0;
    for (const CheatBlock &b : cheats) on += !b.off;
    put32((uint8_t *)&g.index, index);
    put32((uint8_t *)&g.known, 1);
    put32((uint8_t *)&g.cover, folder.length() && cover_of(folder, false) == 1);
    put32((uint8_t *)&g.exmem, section.indexOf("exmem_4M") >= 0 ? 2 : section.indexOf("exmem_1M") >= 0 ? 1 : 0);
    put32((uint8_t *)&g.fav, p.fav);
    put32((uint8_t *)&g.secs, p.secs);
    put32((uint8_t *)&g.cheats, cheats.size());
    put32((uint8_t *)&g.on, on);
    put32((uint8_t *)&g.unlocked, p.unlocked);
    put32((uint8_t *)&g.total, p.total);
    put_text(g.last, when(p.last), sizeof g.last);
    strlcpy(g.folder, folder.c_str(), sizeof g.folder);
    strlcpy(g.gid, gid.c_str(), sizeof g.gid);
    wr(OFF(game), &g, sizeof g);
    return said;
}

// The games played, for the TV's Played tab: favourites first, then the last started.
static String played_request() {
    PlayedMap all = played_all();
    std::vector<std::pair<std::string, Played>> list;
    for (auto &e : all)
        if (e.second.fav || e.second.secs) list.push_back(e);
    std::sort(list.begin(), list.end(), [](const std::pair<std::string, Played> &a, const std::pair<std::string, Played> &b) {
        return a.second.fav != b.second.fav ? a.second.fav > b.second.fav : a.second.last > b.second.last;
    });
    std::vector<String> folders;
    std::vector<const Played *> of;
    for (auto &e : list) {
        String folder = games_folder(e.first.c_str());
        if (folder.length() && folders.size() < MAIL_PLAYED) folders.push_back(folder), of.push_back(&e.second);
    }
    std::vector<int> places = places_of(folders);
    uint8_t buf[4 + MAIL_PLAYED * sizeof(mail_played)] = {};
    uint32_t n = 0;
    for (size_t i = 0; i < folders.size(); i++) {
        if (places[i] < 0) continue;
        mail_played *m = (mail_played *)(buf + 4 + n++ * sizeof(mail_played));
        put32((uint8_t *)&m->index, places[i]);
        put32((uint8_t *)&m->fav, of[i]->fav);
        put32((uint8_t *)&m->secs, of[i]->secs);
        put_text(m->name, folders[i], sizeof m->name);
        put_text(m->last, when(of[i]->last), sizeof m->last);
    }
    put32(buf, n);
    wr(OFF(nplayed), buf, sizeof buf);
    return "";  // none: the tab says so
}

// libretro-database's cheat lists (CC-BY-SA 4.0), as the page finds them.
static const char CHT_TREE[] = "https://api.github.com/repos/libretro/libretro-database/git/trees/master:cht%2FSega%20-%20Saturn";
static const char CHT_RAW[] = "https://raw.githubusercontent.com/libretro/libretro-database/master/cht/Sega%20-%20Saturn/";
static std::vector<String> found;  // the lists found by the last "find", for "take"

static String url_part(const String &s) {
    String out;
    static const char hex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < s.length(); i++) {
        uint8_t c = s[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.') out += (char)c;
        else out += '%', out += hex[c >> 4], out += hex[c & 15];
    }
    return out;
}

static void put_cheats(uint32_t index, uint32_t state, const std::vector<String> &names, const std::vector<bool> &on) {
    uint8_t buf[12 + MAIL_CHEATS * sizeof(mail_cheat)] = {};
    uint32_t n = names.size() < MAIL_CHEATS ? names.size() : MAIL_CHEATS;
    put32(buf, index), put32(buf + 4, state), put32(buf + 8, n);
    for (uint32_t i = 0; i < n; i++) {
        mail_cheat *c = (mail_cheat *)(buf + 12 + i * sizeof(mail_cheat));
        put_text(c->name, names[i], sizeof c->name);
        put32((uint8_t *)&c->on, i < on.size() && on[i]);
    }
    wr(OFF(cheats_index), buf, sizeof buf);
}

static String cheats_request(const char *place, const char *what) {
    uint32_t index = atoi(place);
    String folder = folder_at(index), md5, gid, w = what, said;
    if (!folder.length() || !disc_of(folder, md5, gid)) return T("That game was not found.", "Não achei esse jogo.");
    std::vector<CheatBlock> blocks = blocks_of(md5);
    if (w == "find") {
        String tree;
        if (!games_fetch(CHT_TREE, tree, wait)) return T("GitHub did not answer.", "O GitHub não respondeu.");
        found.clear();
        std::string body = tree.c_str(), path;
        tree = "";
        for (size_t at = 0; found.size() < MAIL_CHEATS && about_field(body, "path", at, path);)
            if (cheat_match(path, folder.c_str())) found.push_back(path.c_str());
        if (!found.empty()) {
            std::vector<String> names;
            for (const String &f : found) names.push_back(f.substring(0, f.length() - 4));
            put_cheats(index, CHEATS_FOUND, names, {});
            return T("Pick the one for your disc's region.", "Escolha a da região do seu disco.");
        }
        said = T("No list found for this game.", "Nenhuma lista achada pra esse jogo.");
    } else if (w.startsWith("take=")) {
        size_t n = w.substring(5).toInt();
        String cht;
        if (n >= found.size()) return T("Look them up again.", "Procure de novo.");
        if (!games_fetch(CHT_RAW + url_part(found[n]), cht, wait)) return T("GitHub did not answer.", "O GitHub não respondeu.");
        std::vector<CheatBlock> got = cheat_cht(cht.c_str());
        String mine = cheats_get(md5);
        mine.trim();
        cheats_set(md5, (mine.length() ? mine + "\n" : "") + cheat_text(got).c_str());
        found.clear();
        blocks = blocks_of(md5);
        said = with(T("%d cheats added, all off.", "%d trapaças adicionadas, todas desligadas."), (int)got.size());
    } else if (w.startsWith("flip=")) {
        size_t n = w.substring(5).toInt();
        if (n < blocks.size()) {
            std::vector<CheatBlock> all = cheat_blocks(cheats_get(md5).c_str());
            for (size_t i = 0, k = 0; i < all.size(); i++)
                if (all[i].codes && k++ == n) all[i].off = !all[i].off;
            cheats_set(md5, cheat_text(all).c_str());
            blocks = blocks_of(md5);
            said = blocks[n].off ? T("Off.", "Desligada.") : T("On: written into the game while it runs.", "Ligada: vai pro jogo enquanto ele roda.");
        }
    }
    std::vector<String> names;
    std::vector<bool> on;
    for (const CheatBlock &b : blocks) names.push_back(b.name.c_str()), on.push_back(!b.off);
    put_cheats(index, blocks.empty() ? CHEATS_NONE : CHEATS_LIST, names, on);
    return said;
}

// What a game is: Wikipedia's summary, in the TV's language when its Wikipedia has the game, else in English; kept on
// the Link's flash (/wiki/<md5>.<site>.txt: the title, a line, the text; nothing found: the file is empty).
static String about_request(const char *place) {
    uint32_t index = atoi(place);
    String folder = folder_at(index), md5, gid, title, text;
    uint8_t head[8];
    uint32_t state = ABOUT_NONE;
    if (!folder.length() || !disc_of(folder, md5, gid)) return T("That game was not found.", "Não achei esse jogo.");
    put32(head, index), put32(head + 4, ABOUT_ASKING);
    wr(OFF(about_index), head, 8);
    const char *site = about_site(tv_lang);
    if (LittleFS.exists("/about")) {  // 0.3.1's, some of them the wrong page (a film, a band): found again
        File dir = LittleFS.open("/about");
        for (String name = dir.getNextFileName(); name.length(); name = dir.getNextFileName()) LittleFS.remove(name);
        dir.close();
        LittleFS.rmdir("/about");
    }
    String path = "/wiki/" + md5 + "." + site + ".txt";
    File cached = LittleFS.open(path, "r");
    if (cached) {
        title = cached.readStringUntil('\n');
        text = cached.readString();
        cached.close();
        state = title.length() ? ABOUT_FOUND : ABOUT_NONE;
    } else {
        std::vector<std::string> titles;
        std::vector<const char *> sites;
        const char *both[] = {site, "en"};
        bool answered = false;
        for (int k = 0; k < (strcmp(site, "en") ? 2 : 1); k++) {
            String body;
            if (!games_fetch(String("https://") + both[k] + ".wikipedia.org/w/api.php?action=query&list=search&srlimit=5&format=json&srsearch=" + url_part(folder), body, wait)) continue;
            answered = true;
            for (const std::string &t : about_titles(body.c_str())) titles.push_back(t), sites.push_back(both[k]);
        }
        // the candidates, best first (about_order), three at most: the first whose summary is a game's (about_fits).
        // One found in English only goes first to its page in the TV's language (the search there may miss it).
        bool asked = false;  // a summary asked and not had: nothing to keep, the next time asks again
        std::vector<size_t> order = about_order(titles, folder.c_str());
        for (size_t n = 0; n < order.size() && n < 3 && state != ABOUT_FOUND; n++) {
            std::vector<std::pair<String, std::string>> pages = {{sites[order[n]], titles[order[n]]}};
            String body;
            if (strcmp(sites[order[n]], site) &&
                games_fetch(String("https://en.wikipedia.org/w/api.php?action=query&prop=langlinks&format=json&formatversion=2&lllang=") + site +
                                "&titles=" + url_part(titles[order[n]].c_str()),
                            body, wait)) {
                std::string there = about_langlink(body.c_str());
                if (there.size()) pages.insert(pages.begin(), {site, there});
            }
            for (auto &page : pages) {
                std::string extract;
                size_t from = 0;
                if (!games_fetch(String("https://") + page.first + ".wikipedia.org/api/rest_v1/page/summary/" + about_path(page.second).c_str(), body, wait)) {
                    asked = true;
                    continue;
                }
                if (about_fits(body.c_str()) && about_field(body.c_str(), "extract", from, extract) && extract.size()) {
                    title = page.second.c_str(), text = extract.c_str(), state = ABOUT_FOUND;
                    break;
                }
            }
        }
        if (state != ABOUT_FOUND && (!answered || asked)) state = ABOUT_OFFLINE;  // not cached: the next time asks again
        if (state != ABOUT_OFFLINE) {
            LittleFS.mkdir("/wiki");
            File f = LittleFS.open(path, "w");
            if (f) f.print(title + "\n" + text), f.close();
        }
    }
    uint8_t *buf = (uint8_t *)calloc(1, 8 + 64 + MAIL_ABOUT);
    if (!buf) return T("Could not save it.", "Não deu pra salvar.");
    put32(buf, index), put32(buf + 4, state);
    put_text((char *)buf + 8, title, 64);
    put_text((char *)buf + 72, text, MAIL_ABOUT);
    wr(OFF(about_index), buf, 8 + 64 + MAIL_ABOUT);
    free(buf);
    return state == ABOUT_OFFLINE ? T("Wikipedia did not answer.", "A Wikipedia não respondeu.") : state == ABOUT_NONE ? T("Wikipedia has nothing on it.", "A Wikipedia não tem nada sobre ele.") : "";
}

// Which games of the SAROO's list (IMGINFO: the category on the TV) have achievements: the folder of each.
static void put_games(bool force) {
    static uint8_t last[64];
    static int last_with = -1, last_total = -1;
    static uint32_t last_changes = ~0u;
    uint8_t head[64];
    int with = 0, total = 0;
    games_count(with, total);
    if (!cart_take(2000)) return;
    bool ok = cart_read(IMGINFO, head, sizeof head);
    cart_give();
    uint32_t changes = played_changes();
    if (!ok || (!force && !memcmp(head, last, sizeof head) && with == last_with && total == last_total && changes == last_changes)) return;
    uint8_t *info = (uint8_t *)ps_malloc(IMGINFO_BYTES), *out = (uint8_t *)ps_malloc(MAIL_GAMES * 2), *fav = (uint8_t *)ps_calloc(1, MAIL_GAMES / 8);
    PlayedMap played = played_all();
    if (info && out && cart_take(3000)) {
        ok = cart_read(IMGINFO, info, IMGINFO_BYTES);
        cart_give();
        uint32_t count = ok ? info[0] | info[1] << 8 | info[2] << 16 | info[3] << 24 : 0;  // little-endian, the SAROO's
        if (count > MAIL_GAMES || 8 + 4 * count > IMGINFO_BYTES) count = 0;
        for (uint32_t i = 0; i < count; i++) {
            const uint8_t *p = info + 4 + 4 * i;
            uint32_t at = p[0] | p[1] << 8 | p[2] << 16 | p[3] << 24;
            String folder = folder_of(at < IMGINFO_BYTES ? String((const char *)info + at).substring(0, 160) : "");
            int v = folder.length() ? games_ra(folder) : 0;
            out[2 * i] = 0, out[2 * i + 1] = v;
            auto pl = folder.length() ? played.find(games_md5(folder).c_str()) : played.end();
            if (pl != played.end() && pl->second.fav) fav[i / 8] |= 1 << (i & 7);
        }
        if (ok && (!count || wr(OFF(games), out, 2 * count)) && wr(OFF(fav), fav, MAIL_GAMES / 8)) {
            memcpy(last, head, sizeof head);
            last_with = with, last_total = total, last_changes = changes;
        }
    }
    free(info);
    free(out);
    free(fav);
}

// ---------------------------------------------------------------- the requests

static String scan_networks() {
    if (WiFi.getMode() == WIFI_AP) WiFi.mode(WIFI_AP_STA);
    WiFi.scanNetworks(true);
    int n;
    for (uint32_t t = millis(); (n = WiFi.scanComplete()) == WIFI_SCAN_RUNNING && millis() - t < 15000;) wait(250);
    if (n < 0) return T("The scan failed.", "A busca falhou.");
    std::vector<int> order;
    for (int i = 0; i < n; i++) order.push_back(i);
    std::sort(order.begin(), order.end(), [](int a, int b) { return WiFi.RSSI(a) > WiFi.RSSI(b); });
    uint8_t buf[4 + MAIL_NETS * sizeof(mail_net)] = {};
    std::vector<String> seen;
    uint32_t k = 0;
    for (int i : order) {
        String ssid = WiFi.SSID(i);
        if (!ssid.length() || std::find(seen.begin(), seen.end(), ssid) != seen.end()) continue;
        seen.push_back(ssid);
        if (k == MAIL_NETS) continue;
        mail_net *net = (mail_net *)(buf + 4 + k++ * sizeof(mail_net));
        strlcpy(net->ssid, ssid.c_str(), sizeof net->ssid);
        int rssi = WiFi.RSSI(i);
        net->level = rssi > -55 ? 4 : rssi > -65 ? 3 : rssi > -75 ? 2 : 1;
        net->lock = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
    }
    WiFi.scanDelete();
    put32(buf, k);
    wr(OFF(nnets), buf, sizeof buf);
    return with(T("%d networks", "%d redes"), (int)seen.size());
}

// The saves the TV lists, as saves_erase wants them.
struct Shown {
    int slot;
    uint16_t block;
    char name[12];
};
static Shown shown_saves[MAIL_SAVES];

static String list_saves() {
    String note = link_copy_saves();
    std::vector<SsSave> all;
    std::vector<int> slots;
    uint8_t *data;
    size_t size;
    if (saves_copy(data, size)) {
        int games = ss_games(data, size);
        static SsSave got[64];
        for (int g = 1; g <= games; g++) {
            int n = ss_list(data + g * SS_AREA, got, 64);
            for (int i = 0; i < n && i < 64; i++) all.push_back(got[i]), slots.push_back(g);
        }
        free(data);
    }
    std::vector<size_t> order;
    for (size_t i = 0; i < all.size(); i++) order.push_back(i);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return all[a].date > all[b].date; });
    std::vector<SsSave> sorted;
    for (size_t i : order) sorted.push_back(all[i]);
    memset(shown_saves, 0, sizeof shown_saves);
    for (size_t i = 0; i < order.size() && i < MAIL_SAVES; i++)
        shown_saves[i] = {slots[order[i]], all[order[i]].block, {}}, memcpy(shown_saves[i].name, all[order[i]].name, 12);
    all = sorted;
    uint8_t buf[8 + MAIL_SAVES * sizeof(mail_save)] = {};
    uint32_t bytes = 0;
    for (size_t i = 0; i < all.size(); i++) {
        bytes += all[i].size;
        if (i >= MAIL_SAVES) continue;
        mail_save *s = (mail_save *)(buf + 8 + i * sizeof(mail_save));
        strlcpy(s->name, all[i].name, sizeof s->name);
        time_t t = 315532800 + (time_t)all[i].date * 60;  // minutes since 1980, the console's own clock
        struct tm tm;
        gmtime_r(&t, &tm);
        snprintf(s->when, sizeof s->when, "%02d/%02d %02d:%02d", tm.tm_mday, tm.tm_mon + 1, tm.tm_hour, tm.tm_min);
        put32((uint8_t *)&s->blocks, all[i].blocks);
    }
    put32(buf, all.size() < MAIL_SAVES ? all.size() : MAIL_SAVES);
    put32(buf + 4, bytes);
    wr(OFF(nsaves), buf, sizeof buf);
    logf("menu: saves for the TV: %s", note.c_str());
    if (note == "copy failed") return T("Could not read the saves.", "Não deu pra ler os saves.");
    return with(T("%d saves, copied to the Link", "%d saves, copiados pro Link"), (int)all.size());
}

static void answer(uint32_t seq, uint32_t result, const String &text) {
    char t[sizeof(mail::ack_text)] = {};
    strlcpy(t, text.c_str(), sizeof t);
    wr(OFF(ack_text), t, sizeof t);
    wr32(OFF(ack_result), result);
    wr32(OFF(ack_seq), seq);  // last: the menu reads the rest when this moves
}

static void handle(uint32_t seq, uint32_t req, uint32_t lang, const char *a, const char *b) {
    if (lang != tv_lang && lang < 14) {  // kept: a Link that restarts during a game still speaks the TV's language (Discord's status)
        Preferences prefs;
        prefs.begin("menu");
        prefs.putUInt("lang", lang);
    }
    tv_lang = lang;
    if (req == REQ_WIFI_SCAN) {
        answer(seq, 0, scan_networks());
    } else if (req == REQ_WIFI_JOIN) {
        Preferences prefs;
        prefs.begin("wifi");
        prefs.putString("ssid", a);
        prefs.putString("password", b);
        prefs.end();
        answer(seq, 0, T("Network saved: the Link restarts.", "Rede salva: o Link reinicia."));
        link_restart("wifi: new network saved on the TV");
    } else if (req == REQ_RA_LOGIN) {
        String before = ra_state().status;  // a failure already there is not this one's
        ra_login(a, b);
        RaState ra;
        for (int i = 0; i < 80; i++) {
            wait(250);
            ra = ra_state();
            if (ra.user.length() || (ra.status != before && ra.status.indexOf("failed") >= 0)) break;
        }
        if (ra.user.length()) answer(seq, 0, with(T("Signed in as %s", "Conectado como %s"), ra.user.c_str()));
        else answer(seq, 1, T("Sign-in refused.", "Login recusado."));
    } else if (req == REQ_RA_LOGOUT) {
        ra_logout();
        for (int i = 0; i < 20 && ra_state().user.length(); i++) wait(250);
        answer(seq, 0, T("Signed out.", "Saiu da conta."));
    } else if (req == REQ_SAVES && !strcmp(a, "delete")) {
        int i = atoi(b);
        bool ok = i >= 0 && i < MAIL_SAVES && shown_saves[i].slot && saves_erase(shown_saves[i].slot, shown_saves[i].block, shown_saves[i].name);
        logf("menu: save %d deleted from the TV: %s", i, ok ? "ok" : "FAILED");
        list_saves();  // the list on the TV without it
        answer(seq, !ok, ok ? T("Save deleted from the card.", "Save apagado do cartão.") : T("Could not delete it.", "Não deu pra apagar."));
    } else if (req == REQ_SAVES) {
        answer(seq, 0, list_saves());
    } else if (req == REQ_DRIVE) {
        String what = a;
        if (what == "connect") drive_connect();
        else if (what == "disconnect") drive_disconnect();
        else if (what == "sync") link_copy_saves(), drive_sync();  // the card's saves as they are now, then up
        answer(seq, 0, what == "connect" ? T("Asking Google for a code...", "Pedindo um código ao Google...")
                       : what == "disconnect" ? T("Drive disconnected; the copies stay there.", "Drive desconectado; as cópias ficam lá.")
                                              : T("Sending the saves to the Drive...", "Copiando os saves pro Drive..."));
    } else if (req == REQ_DISCORD) {
        String what = a;
        if (what == "connect") discord_connect();
        else if (what == "disconnect") discord_disconnect();
        answer(seq, 0, what == "connect" ? T("Asking Discord for a code...", "Pedindo um código ao Discord...")
                                         : T("Discord unlinked: status removed.", "Discord desvinculado: status removido."));
    } else if (req == REQ_LANG) {
        bool ok = lang < 14 && config_set("lang_id", String(lang));  // language.c has 14
        logf("menu: lang_id %lu %s", (unsigned long)lang, ok ? "saved on the card" : "NOT saved");
        answer(seq, !ok, ok ? T("Language saved on the card.", "Idioma salvo no cartão.") : T("Could not save the language.", "Não deu pra salvar o idioma."));
    } else if (req == REQ_UPDATE) {
        String what = a;
        UpdateView v = update_view();
        if (what == "auto") {
            update_automatic(!v.automatic);
            answer(seq, 0, v.automatic ? T("Automatic updates off.", "Atualização automática desligada.") : T("Automatic updates on.", "Atualização automática ligada."));
        } else if (what == "install" && v.newer) {
            update_install();
            answer(seq, 0, with(T("Installing %s: the Link restarts by itself.", "Instalando a %s: o Link reinicia sozinho."), v.latest.c_str()));
        } else {
            bool ok = update_look();  // up to 10 s
            beat();
            v = update_view();
            if (!ok) answer(seq, 1, T("GitHub did not answer.", "O GitHub não respondeu."));
            else if (v.newer) answer(seq, 2, with(T("%s is out. Press A to install it.", "Saiu a %s. Aperte A pra instalar."), v.latest.c_str()));
            else answer(seq, 0, with(T("Up to date: %s is the newest.", "Atualizado: %s é a mais nova."), LINK_VERSION));
        }
        put_state(false);  // what the Link tab shows of it, now
    } else if (req == REQ_GAME) {
        answer(seq, 0, game_request(a, b));
        if (!strncmp(b, "fav=", 4)) put_games(true);  // its star in the list
    } else if (req == REQ_PLAYED) {
        answer(seq, 0, played_request());
    } else if (req == REQ_CHEATS) {
        answer(seq, 0, cheats_request(a, b));
    } else if (req == REQ_ABOUT) {
        answer(seq, 0, about_request(a));
    } else if (req == REQ_SET) {
        answer(seq, 0, set_card(a, atoi(b)));
    } else {
        answer(seq, 1, "?");
    }
}

// ---------------------------------------------------------------- the loop

static void poll() {
    static uint32_t last_frames, still = 99, polls;
    uint8_t head[OFF(cmd_seq)];  // the menu's part, the Link's beat and the answer's number
    if (!rd(0, head, sizeof head)) return;
    if (be32(head + OFF(magic)) != MAIL_MAGIC) {
        there = alive = false;
        return;
    }
    there = true;
    uint32_t frames = be32(head + OFF(frames));
    static bool looked;  // the first look has nothing to compare with: the count of a menu long gone (a game runs) passed for a move
    still = looked && frames != last_frames ? 0 : still + 1;
    looked = true;
    last_frames = frames;
    bool was = alive;
    alive = still < 3;  // the menu counts frames: still for 3 looks, it is in a game
    if (!alive) return;
    beat();
    static bool lang_checked;
    if (!lang_checked) {  // no lang_id: the SAROO starts in Chinese. English, until one is chosen on the TV.
        lang_checked = config_set("lang_id", "1", true);
        if (lang_checked) logf("menu: saroocfg.txt has a lang_id (English put there if it had none)");
    }
    bool fresh = !was;
    put_tr(be32(head + OFF(lang)), fresh);
    if (fresh || polls % 4 == 0) put_state(fresh), put_drive(fresh), put_discord(fresh);
    if (fresh || polls % 8 == 0) put_games(fresh);
    if (fresh || polls % 240 == 0) put_card();  // the page may change them too: every minute
    polls++;
    uint32_t seq = be32(head + OFF(req_seq));
    if (seq == be32(head + OFF(ack_seq))) return;
    char a[64], b[64];
    memcpy(a, head + OFF(req_text), 64);
    memcpy(b, head + OFF(req_text) + 64, 64);
    a[63] = b[63] = 0;
    if (b[0]) {  // a password: taken, and gone from the SDRAM
        char zero[64] = {};
        wr(OFF(req_text) + 64, zero, sizeof zero);
    }
    uint32_t req = be32(head + OFF(req));
    logf("menu: request %lu from the TV", (unsigned long)req);
    handle(seq, req, be32(head + OFF(req_arg)), a, b);
    memset(b, 0, sizeof b);
}

static void task(void *) {
    for (;;) {
        delay(alive ? 250 : 1000);
        if (cart_ready) poll();
        else there = alive = false;
    }
}

void menu_link_web(WebServer &web) {
    web.on("/api/settings", HTTP_ANY, [&web] {
        if (web.method() == HTTP_POST) {
            bool done = false;
            uint32_t tv = tv_lang;
            tv_lang = 1;  // the page is told in English. ponytail: a request from the TV in this moment is answered in English too
            String said = set_card(web.arg("key").c_str(), web.arg("value").toInt(), &done);
            tv_lang = tv;
            return web.send(done ? 200 : 500, "text/plain", said);
        }
        uint32_t v[SETS];
        if (!read_card(v)) return web.send(409, "text/plain", "the card can only be reached in the SAROO's menu, with no game running");
        String out = "{";
        for (int i = 0; i < SETS; i++) out += String(i ? "," : "") + "\"" + SET_NAMES[i] + "\":" + v[i];
        web.send(200, "application/json", out + "}");
    });
}

void menu_link_begin() {
    Preferences prefs;
    prefs.begin("menu", true);
    tv_lang = prefs.getUInt("lang", 1);
    xTaskCreate(task, "menu_link", 8192, nullptr, 2, nullptr);
}
bool menu_link_there() { return there; }
bool menu_link_alive() { return alive; }

bool menu_link_launch(uint32_t index) {
    uint8_t s[4];
    if (!rd(OFF(cmd_seq), s, 4)) return false;
    return wr32(OFF(cmd_arg), index) && wr32(OFF(cmd), CMD_LAUNCH) && wr32(OFF(cmd_seq), be32(s) + 1);
}
