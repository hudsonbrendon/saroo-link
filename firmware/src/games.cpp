// Which of the games on the SAROO's card RetroAchievements knows, for the page.
// Each game's header is read once from the card (games.h) and its hash asked of the server once: the answers
// are kept in /games.tsv ("md5<TAB>id" per line), so a card that has not changed costs no requests.
#include <LittleFS.h>
#include <MD5Builder.h>
#include <WiFi.h>
#include <vector>

#include "cart.h"
#include "fwupdate.h"
#include "discord.h"
#include "games.h"
#include "games_list.h"
#include "json.h"
#include "ra.h"

struct Game {
    String name, product, md5;
    int32_t id;  // -1: not asked yet
    bool set;    // the server has published achievements for it. Knowing the hash is not that: KOF '97 loads as 0/0
    String gid;  // product number and version as on the disc, 16 characters: what saroocfg.txt names a game by
};

static std::vector<Game> games;
static SemaphoreHandle_t lock, wake;
static volatile bool scanning;

static int32_t cached(const String &md5) {
    File file = LittleFS.open("/games.tsv", "r");
    while (file && file.available()) {
        String line = file.readStringUntil('\n');
        if (line.startsWith(md5 + "\t")) return line.substring(md5.length() + 1).toInt();
    }
    return -1;
}

// RetroAchievements' client API answers this one without an account: {"Success":true,"GameID":14527} (0: unknown).
static int32_t ask(const String &md5) {
    String body;
    if (!ra_http_get("https://retroachievements.org/dorequest.php?r=gameid&m=" + md5, body)) return -1;
    int at = body.indexOf("\"GameID\":");
    return at < 0 ? -1 : body.substring(at + 9).toInt();
}

static void scan() {
    String listing, name;
    std::vector<Game> found;
    if (!cart_files_ok() || !cart_take(5000)) return;
    bool ok = cart_cmd(String("ls ") + GAMES_DIR, &listing, 3000);
    cart_give();
    if (!ok) return;
    bool dir;
    for (const char *at = listing.c_str(); ls_next(at, dir, name);) {
        if (!dir) continue;
        uint8_t header[512];
        Game game = {name, "", "", 0, false};
        if (!cart_files_ok()) return;  // a game was started meanwhile: the list as it was stays, the next menu scans again
        if (!cart_take(5000)) return;  // one game at a time: the monitor is lent to others in between
        bool disc = game_header(String(GAMES_DIR) + "/" + name, header);
        cart_give();
        if (disc) {
            MD5Builder md5;
            md5.begin();
            md5.add(header, sizeof header);
            md5.calculate();
            game.md5 = md5.toString();
            game.product = String((const char *)header + 0x20, 10);
            game.product.trim();
            game.gid = String((const char *)header + 0x20, 16);
            game.id = cached(game.md5);
        }
        found.push_back(game);
    }
    xSemaphoreTake(lock, portMAX_DELAY);
    games = found;
    xSemaphoreGive(lock);
    logf("games: %u folders on the card", (unsigned)found.size());
    // Then the ones never asked about. ponytail: a game the server did not know is not asked again until
    // /games.tsv is deleted; ask again after some days if sets for new games matter.
    for (size_t i = 0; i < found.size() && WiFi.status() == WL_CONNECTED; i++) {
        if (found[i].id >= 0) continue;
        int32_t id = ask(found[i].md5);
        if (id < 0) break;  // no answer: the next scan tries again
        File file = LittleFS.open("/games.tsv", "a");
        file.printf("%s\t%ld\n", found[i].md5.c_str(), (long)id);
        file.close();
        found[i].id = id;
        xSemaphoreTake(lock, portMAX_DELAY);
        if (i < games.size()) games[i].id = id;
        xSemaphoreGive(lock);
    }
    // One more question per scan: which Saturn games have a published set ({"Response":{"14555":"Daytona USA",...}}, 7 KB).
    // ponytail: not kept on flash; without an answer every known game counts as having one, as before.
    String official;
    bool answered = WiFi.status() == WL_CONNECTED && ra_http_get("https://retroachievements.org/dorequest.php?r=officialgameslist&c=39", official);
    xSemaphoreTake(lock, portMAX_DELAY);
    for (size_t i = 0; i < games.size() && i < found.size(); i++)
        games[i].set = found[i].id > 0 && (!answered || official.indexOf(String("\"") + found[i].id + "\":") >= 0);
    xSemaphoreGive(lock);
    scanning = false;
    File file = LittleFS.open("/games.json", "w");  // for the next boot, until its own scan is done
    file.print(games_json());
    file.close();
}

// HTTPS asked by another task (menu_link.cpp: Wikipedia, libretro-database), done on this one's stack, the one with
// room for TLS. One at a time; what an asker that gave up waiting left keeps fetch_state at 1 until it is done.
static String fetch_url, fetched;
static volatile int fetch_state;  // 0 none, 1 asked, 2 answered, 3 failed

bool games_fetch(const String &url, String &out, void (*waiting)(uint32_t ms)) {
    if (fetch_state == 1) return false;
    fetch_url = url;
    fetch_state = 1;
    for (int i = 0; i < 48 && fetch_state == 1; i++) waiting(250);  // 12 s: the TV waits 30 for its answer
    if (fetch_state == 1) return false;
    bool ok = fetch_state == 2;
    if (ok) out = fetched;
    fetched = "";
    fetch_state = 0;
    return ok;
}

static void games_task(void *) {
    for (;;) {
        if (fetch_state == 1) {
            String got;
            bool ok = WiFi.status() == WL_CONNECTED && ra_http_get(fetch_url, got);
            fetched = ok ? got : "";
            fetch_state = ok ? 2 : 3;
        }
        if (xSemaphoreTake(wake, pdMS_TO_TICKS(250))) {
            scanning = true;
            scan();
            scanning = false;
        }
        update_turn();  // the Link's own updates, on this task's stack (fwupdate.h)
        discord_turn();  // the owner's Discord status (discord.cpp)
    }
}

void games_begin() {
    lock = xSemaphoreCreateMutex();
    wake = xSemaphoreCreateBinary();
    xTaskCreate(games_task, "games", 12288, nullptr, 1, nullptr);
}

void games_scan() { xSemaphoreGive(wake); }

String games_json() {
    if (games.empty() && !scanning) {  // not read yet in this boot: the list as it was the last time
        File file = LittleFS.open("/games.json", "r");
        if (file && file.size()) return file.readString();
    }
    String out = String("{\"scanning\":") + json((bool)scanning) + ",\"games\":[";
    xSemaphoreTake(lock, portMAX_DELAY);
    for (size_t i = 0; i < games.size(); i++) {
        out += String(i ? "," : "") + "{\"name\":" + json(games[i].name) + ",\"product\":" + json(games[i].product) + ",\"id\":" +
               (games[i].id < 0 ? String("null") : String(games[i].id)) + ",\"set\":" + json(games[i].set) + ",\"gid\":" + json(games[i].gid) + ",\"md5\":" + json(games[i].md5) + "}";
    }
    xSemaphoreGive(lock);
    return out + "]}";
}

int games_ra(const String &folder) {
    xSemaphoreTake(lock, portMAX_DELAY);
    int v = 0;
    for (const Game &g : games)
        if (g.name == folder) v = g.id < 0 ? 0 : g.set ? 2 : 1;
    xSemaphoreGive(lock);
    return v;
}

void games_count(int &with, int &total) {
    xSemaphoreTake(lock, portMAX_DELAY);
    with = 0, total = games.size();
    for (const Game &g : games) with += g.set;
    xSemaphoreGive(lock);
}

String games_md5(const String &folder) {
    xSemaphoreTake(lock, portMAX_DELAY);
    String md5;
    for (const Game &g : games)
        if (g.name == folder) md5 = g.md5;
    xSemaphoreGive(lock);
    return md5;
}

String games_folder(const String &md5) {
    xSemaphoreTake(lock, portMAX_DELAY);
    String folder;
    for (const Game &g : games)
        if (g.md5.length() && g.md5 == md5) folder = g.name;
    xSemaphoreGive(lock);
    return folder;
}
