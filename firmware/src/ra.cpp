// RetroAchievements on the Link.
//
// The Saturn's RAM never appears on the cartridge bus, so an agent on the Saturn (ss-agent/agent.S) copies the
// ranges named in a list into a snapshot, both kept in the cartridge's SDRAM, whenever asked. The SAROO's own
// module (fw-link) puts that agent there and asks it (its "snap" command). This module is the other half, the
// same thing tools/ra.py does on a computer: it runs rcheevos' rc_client, lets it tell us which bytes it reads,
// writes that list, pulls the snapshot through the SAROO's USB port and evaluates the achievements on it.
//
// Agent block at SDRAM 0x61F00000 (Saturn 0x02F00000), big-endian:
//   +0x400   "SLAG", REQ, DONE, BUSY, OLD, LAUNCHES, COPIES
//   +0x1000  list: (address, length) pairs, length 0 ends
//   +0x2000  snapshot: the ranges back to back, in list order
//
// Softcore only: we see most frames, not all of them. What it must never do is unlock something that did not
// happen, hence the rule that a frame is only evaluated on a snapshot holding everything that frame reads.
#include <Arduino.h>
#include <MD5Builder.h>
#include <esp_heap_caps.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_crt_bundle.h>
#include <esp_http_client.h>
#include <setjmp.h>

#include "cart.h"
#include "popup.h"
#include "ra.h"
#include "played.h"
#include "cheats.h"
#include "menu_link.h"
#include "rc_client.h"

static const uint32_t AGENT_SS = 0x02F00000, AGENT_MCU = 0x61F00000;
static const uint32_t SS_LITERAL = 0x61006344;  // stock ssfirm v0.9: where the SAROO's module hooks the agent in
static const uint32_t CTL = 0x400, CTL_LAUNCHES = 0x414, LIST = 0x1000;
static const uint32_t RAM = 0x200000, BLOCK = 16;
// Blocks rc_client may ask for: the agent copies them inside an interrupt of the game, a byte at a time.
// Measured on the console (12/12/2026, Daytona USA): about 3 us per byte, so 4 KiB costs most of a video field
// and 32 KiB at once froze the game. The SAROO's module refuses a list over 4 KiB.
// ponytail: byte copy; copy words when a game's set needs the whole 4 KiB every frame.
static const uint32_t MAX_BLOCKS = 256;

static rc_client_t *rc;
static SemaphoreHandle_t state_lock;  // guards status and the login request
static String want_user, want_password;
static RaState pub;  // what the page and MQTT show
static volatile bool want_login, want_logout;

static uint8_t *mem, *state;  // the Saturn's work RAM as RetroAchievements addresses it; per block: 0, 1 wanted, 2 mirrored
static uint8_t list[(MAX_BLOCKS + 1) * 8], snapshot[MAX_BLOCKS * BLOCK];
static struct {
    uint32_t address, length;  // RetroAchievements address space
} ranges[MAX_BLOCKS];
static uint32_t wanted, range_count, snapshot_bytes, frames, aborted_frames;
static bool list_changed, list_dirty, full, in_frame, game_loaded;
static SemaphoreHandle_t agent_lock;  // the agent's list is one: ra_ram borrows it between two of our snapshots
static jmp_buf frame_abort;

static void set_status(const String &text) {
    xSemaphoreTake(state_lock, portMAX_DELAY);
    if (pub.status != text) logf("ra: %s", text.c_str());
    pub.status = text;
    xSemaphoreGive(state_lock);
}

// ---------------------------------------------------------------- memory for rc_client

// rc_client reads game memory through here, and that is also how we learn which bytes it needs. All reads of a
// frame happen before any achievement is tested, so when a read lands on memory that is not mirrored yet the
// frame is abandoned. Outside a frame (load-time validation) the answer only has to be "this address exists".
static uint32_t read_memory(uint32_t address, uint8_t *buffer, uint32_t n, rc_client_t *) {
    if (!n || address >= RAM || n > RAM - address) return 0;
    bool missing = false;
    for (uint32_t b = address / BLOCK; b <= (address + n - 1) / BLOCK; b++) {
        if (!state[b]) {
            if (wanted == MAX_BLOCKS) {
                if (!full) logf("ra: this set reads more memory than the %lu blocks allowed, some achievements are off", (unsigned long)MAX_BLOCKS);
                full = true;
                return 0;  // rc_client disables what needs it
            }
            state[b] = 1;
            wanted++;
            list_changed = true;
        }
        missing = missing || state[b] != 2;
    }
    if (missing) {
        if (in_frame) longjmp(frame_abort, 1);
        memset(buffer, 0, n);
        return n;
    }
    memcpy(buffer, mem + address, n);
    return n;
}

static void forget_memory() {
    memset(state, 0, RAM / BLOCK);
    wanted = range_count = snapshot_bytes = 0;
    list_changed = full = false;
}

// ---------------------------------------------------------------- server calls (as in SC64 Link)

struct Body {
    char *data;
    size_t length;
};

static esp_err_t on_http(esp_http_client_event_t *event) {
    if (event->event_id != HTTP_EVENT_ON_DATA) return ESP_OK;
    Body *body = (Body *)event->user_data;
    char *grown = (char *)realloc(body->data, body->length + event->data_len + 1);
    if (!grown) return ESP_FAIL;
    memcpy(grown + body->length, event->data, event->data_len);
    body->data = grown;
    body->length += event->data_len;
    body->data[body->length] = 0;
    return ESP_OK;
}

// Blocking HTTPS request (certificates checked against the built-in bundle). rc_client is only ever driven
// from the RA task, so blocking it here is fine.
static void server_call(const rc_api_request_t *request, rc_client_server_callback_t callback, void *callback_data, rc_client_t *client) {
    char agent[160];
    int n = snprintf(agent, sizeof agent, "SarooLink/%s (ESP32-S3; SAROO) ", LINK_VERSION);
    rc_client_get_user_agent_clause(client, agent + n, sizeof agent - n);
    Body body = {};
    esp_http_client_config_t config = {};
    config.url = request->url;
    config.user_agent = agent;
    config.timeout_ms = 30000;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.event_handler = on_http;
    config.user_data = &body;
    esp_http_client_handle_t http = esp_http_client_init(&config);
    if (request->post_data) {
        esp_http_client_set_method(http, HTTP_METHOD_POST);
        esp_http_client_set_header(http, "Content-Type", request->content_type ? request->content_type : "application/x-www-form-urlencoded");
        esp_http_client_set_post_field(http, request->post_data, strlen(request->post_data));
    }
    rc_api_server_response_t response = {};
    response.http_status_code = esp_http_client_perform(http) == ESP_OK ? esp_http_client_get_status_code(http) : RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
    response.body = body.data ? body.data : "";
    response.body_length = body.length;
    callback(&response, callback_data);
    esp_http_client_cleanup(http);
    free(body.data);
}

bool ra_http_get(const String &url, String &out) {
    char agent[96];  // Wikipedia wants a way to reach whoever asks, or it soon answers 429
    snprintf(agent, sizeof agent, "SarooLink/%s (https://github.com/hudsonbrendon/saroo-link; ESP32-S3)", LINK_VERSION);
    Body body = {};
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.user_agent = agent;
    config.timeout_ms = 15000;
    config.crt_bundle_attach = esp_crt_bundle_attach;
    config.event_handler = on_http;
    config.user_data = &body;
    esp_http_client_handle_t http = esp_http_client_init(&config);
    bool ok = esp_http_client_perform(http) == ESP_OK && esp_http_client_get_status_code(http) == 200;
    esp_http_client_cleanup(http);
    out = body.data ? body.data : "";
    free(body.data);
    return ok;
}

static void on_done(int result, const char *error_message, rc_client_t *, void *userdata) {
    *(int *)userdata = result;
    if (result != RC_OK) logf("ra: %s", error_message ? error_message : "request failed");
}

static String badge(const rc_client_achievement_t *a, bool locked = false) {
    const char *url = locked && a->badge_locked_url ? a->badge_locked_url : a->badge_url;
    return url ? String(url) : String("https://media.retroachievements.org/Badge/") + a->badge_name + (locked ? "_lock.png" : ".png");
}

static String achievements = "[]";  // the game's list for the page (under state_lock), made again after a change

static void make_list() {
    String s;
    s.reserve(24576);  // in one go, from PSRAM: grown piece by piece it stopped at 5.6 KB with internal RAM short
    s = "[";
    rc_client_achievement_list_t *list = rc_client_create_achievement_list(rc, RC_CLIENT_ACHIEVEMENT_CATEGORY_PROMOTED, RC_CLIENT_ACHIEVEMENT_LIST_GROUPING_PROGRESS);
    for (uint32_t b = 0; list && b < list->num_buckets; b++) {
        for (uint32_t i = 0; i < list->buckets[b].num_achievements; i++) {
            const rc_client_achievement_t *a = list->buckets[b].achievements[i];
            if (s.length() > 1) s += ",";
            s += "{\"title\":" + json(a->title) + ",\"description\":" + json(a->description) + ",\"points\":" + String(a->points) +
                 ",\"unlocked\":" + json((bool)a->unlocked) + ",\"progress\":" + json(a->measured_progress) + ",\"percent\":" + String((int)a->measured_percent) +
                 ",\"bucket\":" + json(list->buckets[b].label) + ",\"badge\":" + json(badge(a, !a->unlocked)) + "}";
        }
    }
    if (list) rc_client_destroy_achievement_list(list);
    s += "]";
    xSemaphoreTake(state_lock, portMAX_DELAY);
    achievements = s;
    xSemaphoreGive(state_lock);
}

String ra_achievements() {
    xSemaphoreTake(state_lock, portMAX_DELAY);
    String s = achievements;
    xSemaphoreGive(state_lock);
    return s;
}

static bool list_stale;  // an unlock or a step of progress: the page's list is made again outside the event

static void on_event(const rc_client_event_t *event, rc_client_t *) {
    static uint32_t progress_at, progress_id;  // a measured achievement may move every frame: one box per 20 s
    const rc_client_leaderboard_t *lb = event->leaderboard;
    switch (event->type) {
        case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED:
            xSemaphoreTake(state_lock, portMAX_DELAY);
            pub.unlock_title = event->achievement->title;
            pub.unlock_description = event->achievement->description;
            pub.unlock_points = event->achievement->points;
            pub.points += event->achievement->points;
            pub.unlocked++;
            pub.unlocks++;
            pub.unlock_at = time(nullptr) > 1700000000 ? (uint32_t)time(nullptr) : 0;
            pub.unlock_badge = badge(event->achievement);
            {
                uint32_t unlocked = pub.unlocked, total = pub.total;
                xSemaphoreGive(state_lock);
                played_ra("", unlocked, total);  // the TV's sheet of the game shows it
            }
            logf("ra: UNLOCKED %s: %s", event->achievement->title, event->achievement->description);
            popup_show(String("CONQUISTA DESBLOQUEADA  +") + event->achievement->points, event->achievement->title,
                       event->achievement->description,
                       event->achievement->badge_url ? String(event->achievement->badge_url)
                                                     : String("https://media.retroachievements.org/Badge/") + event->achievement->badge_name + ".png");
            list_stale = true;
            break;
        case RC_CLIENT_EVENT_ACHIEVEMENT_CHALLENGE_INDICATOR_SHOW:  // what is being tried right now: don't get hit
            popup_show("DESAFIO VALENDO", event->achievement->title, event->achievement->description, badge(event->achievement));
            break;
        case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_SHOW:
        case RC_CLIENT_EVENT_ACHIEVEMENT_PROGRESS_INDICATOR_UPDATE:
            list_stale = true;
            if (event->achievement->id == progress_id && millis() - progress_at < 20000) break;
            progress_id = event->achievement->id, progress_at = millis();
            popup_show(String("PROGRESSO  ") + event->achievement->measured_progress, event->achievement->title, event->achievement->description, badge(event->achievement));
            break;
        case RC_CLIENT_EVENT_LEADERBOARD_STARTED:
            logf("ra: leaderboard %s started", lb->title);
            popup_show("PLACAR VALENDO", lb->title, lb->description);
            break;
        case RC_CLIENT_EVENT_LEADERBOARD_FAILED:
            logf("ra: leaderboard %s failed", lb->title);
            break;  // no box: a race lost is no news on the TV
        case RC_CLIENT_EVENT_LEADERBOARD_SUBMITTED:
            logf("ra: leaderboard %s: %s sent", lb->title, lb->tracker_value);
            break;  // the box comes with the rank (SCOREBOARD), a moment later
        case RC_CLIENT_EVENT_LEADERBOARD_SCOREBOARD: {
            const rc_client_leaderboard_scoreboard_t *sb = event->leaderboard_scoreboard;
            const rc_client_leaderboard_t *info = rc_client_get_leaderboard_info(rc, sb->leaderboard_id);
            logf("ra: leaderboard %lu: %s, rank %lu of %lu", (unsigned long)sb->leaderboard_id, sb->submitted_score, (unsigned long)sb->new_rank, (unsigned long)sb->num_entries);
            popup_show(String("PLACAR  ") + sb->new_rank + "o DE " + sb->num_entries, info ? info->title : "",
                       String("FEZ ") + sb->submitted_score + "  MELHOR " + sb->best_score);
            break;
        }
        case RC_CLIENT_EVENT_GAME_COMPLETED: {
            const rc_client_game_t *game = rc_client_get_game_info(rc);
            logf("ra: game completed");
            popup_show("JOGO COMPLETO", game ? game->title : "", "todas as conquistas", game && game->badge_url ? String(game->badge_url) : String());
            break;
        }
        case RC_CLIENT_EVENT_DISCONNECTED:
            logf("ra: an unlock waits for the network (it goes when it comes back)");
            break;
        case RC_CLIENT_EVENT_RECONNECTED:
            logf("ra: the waiting unlocks went");
            break;
        case RC_CLIENT_EVENT_SERVER_ERROR:
            logf("ra: server error in %s: %s", event->server_error->api, event->server_error->error_message);
            break;
        default:
            break;
    }
}

// ---------------------------------------------------------------- the Saturn side

// The SAROO's module places the agent by itself, a couple of seconds after we show up on its USB port.
// Here: is it there, and how many games has it seen start.
static bool agent_there(uint32_t &launches) {
    uint8_t literal[4], ctl[28];
    if (!cart_take(2000)) return false;
    // ssfirm v0.9: the SAROO points its literal at the agent. The SAROO Link's menu places the agent itself.
    bool ok = cart_read(SS_LITERAL, literal, 4) && (be32(literal) == AGENT_SS || menu_link_there()) && cart_read(AGENT_MCU + CTL, ctl, sizeof ctl) &&
              !memcmp(ctl, "SLAG", 4);
    cart_give();
    if (!ok) set_status("waiting for the SAROO to place its agent (Saturn firmware other than ssfirm v0.9?)");
    launches = ok ? be32(ctl + CTL_LAUNCHES - CTL) : 0;
    return ok;
}

// One snapshot of a list (null: the one already there). A request the Saturn does not answer is withdrawn by
// the SAROO, but a copy may still be walking the old list for a moment: hence the pause before writing a new one.
static bool agent_read(const uint8_t *new_list, uint32_t list_bytes, uint8_t *dst, uint32_t bytes, uint32_t ms) {
    if (!cart_take(2000)) return false;
    bool ok = true;
    if (new_list) {
        delay(10);
        ok = cart_write(AGENT_MCU + LIST, new_list, list_bytes);
    }
    ok = ok && cart_snap(dst, bytes, ms);
    cart_give();
    return ok;
}

// RetroAchievements address -> the Saturn's.
static uint32_t saturn(uint32_t address) { return address < 0x100000 ? 0x00200000 + address : 0x06000000 + address - 0x100000; }

// One snapshot of everything rc_client has asked for, into the mirror.
static bool mirror() {
    if (list_changed) {
        // ponytail: walks the whole map (a few ms); the list only changes when rc_client reads somewhere new
        range_count = snapshot_bytes = 0;
        for (uint32_t b = 0; b < RAM / BLOCK; b++) {
            if (!state[b]) continue;
            uint32_t address = b * BLOCK;
            if (range_count && ranges[range_count - 1].address + ranges[range_count - 1].length == address && address != 0x100000) {
                ranges[range_count - 1].length += BLOCK;
            } else {
                ranges[range_count++] = {address, BLOCK};
            }
            snapshot_bytes += BLOCK;
        }
        for (uint32_t i = 0; i < range_count; i++) {
            put32(list + i * 8, saturn(ranges[i].address));
            put32(list + i * 8 + 4, ranges[i].length);
        }
        memset(list + range_count * 8, 0, 8);
        list_changed = false;
        list_dirty = true;
    }
    if (!range_count) return true;
    xSemaphoreTake(agent_lock, portMAX_DELAY);
    bool got = agent_read(list_dirty ? list : nullptr, (range_count + 1) * 8, snapshot, snapshot_bytes, 200);
    if (got) list_dirty = false;
    xSemaphoreGive(agent_lock);
    if (!got) return false;
    // RetroAchievements addresses Saturn memory the way emulators keep it: 16-bit words in the host's order.
    // The console is big-endian, which puts the byte for address A at A ^ 1. Read in the sources: Beetle Saturn
    // hands out its uint16_t WorkRAM as it is, Yabause/Kronos read bytes as mem[addr ^ 1], and BizHawk, whose
    // memory is in the console's order, XORs Saturn addresses with 1 for RetroAchievements (RE.md).
    const uint8_t *src = snapshot;
    for (uint32_t i = 0; i < range_count; src += ranges[i++].length) {
        for (uint32_t k = 0; k < ranges[i].length; k++) mem[ranges[i].address + k] = src[k ^ 1];
        memset(state + ranges[i].address / BLOCK, 2, ranges[i].length / BLOCK);
    }
    return true;
}

// The game is whatever IP.BIN the BIOS left at 0x06002000: its first 512 bytes are what RetroAchievements hashes.
static bool start_game() {
    uint8_t ip[512], one[16] = {};
    put32(one, 0x06002000);
    put32(one + 4, sizeof ip);
    list_dirty = true;
    if (!agent_read(one, sizeof one, ip, sizeof ip, 1000)) return set_status("a game started, but the agent in it does not answer"), false;
    if (memcmp(ip, "SEGA SEGASATURN ", 16)) return set_status("no Saturn game header in memory"), false;
    MD5Builder md5;
    md5.begin();
    md5.add(ip, sizeof ip);
    md5.calculate();
    int result = RC_NO_RESPONSE;
    rc_client_begin_load_game(rc, md5.toString().c_str(), on_done, &result);
    if (result != RC_OK && result != RC_NO_GAME_LOADED) {  // no answer (network, memory for TLS): the game may be known
        set_status("could not reach RetroAchievements, trying again (internal RAM: largest block " +
                   String(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024) + " KB)");
        delay(5000);
        return false;
    }
    if (result != RC_OK) return set_status("RetroAchievements does not know this game (" + md5.toString() + ")"), true;
    rc_client_user_game_summary_t summary;
    rc_client_get_user_game_summary(rc, &summary);
    xSemaphoreTake(state_lock, portMAX_DELAY);
    const rc_client_game_t *info = rc_client_get_game_info(rc);
    pub.game = info->title;
    pub.game_id = info->id;
    pub.icon = info->badge_url ? String(info->badge_url) : info->badge_name && info->badge_name[0] ? String("https://media.retroachievements.org/Images/") + info->badge_name + ".png" : "";
    pub.tracking = true;
    pub.unlocked = summary.num_unlocked_achievements;
    pub.total = summary.num_promoted_achievements;
    pub.points = summary.points_unlocked;
    String title = pub.game;
    xSemaphoreGive(state_lock);
    game_loaded = true;
    played_ra(md5.toString(), summary.num_unlocked_achievements, summary.num_promoted_achievements);
    make_list();
    set_status(title + ": " + summary.num_unlocked_achievements + "/" + summary.num_promoted_achievements + " achievements");
    return true;
}

// ---------------------------------------------------------------- task

static bool logged_in() { return rc_client_get_user_info(rc) != nullptr; }

static void do_login(const String &user, const String &password, const String &token) {
    int result = RC_NO_RESPONSE;
    if (password.length()) rc_client_begin_login_with_password(rc, user.c_str(), password.c_str(), on_done, &result);
    else rc_client_begin_login_with_token(rc, user.c_str(), token.c_str(), on_done, &result);
    if (result != RC_OK) return set_status("RetroAchievements login failed");
    const rc_client_user_t *info = rc_client_get_user_info(rc);
    Preferences prefs;
    prefs.begin("ra");
    prefs.putString("user", info->username);
    prefs.putString("token", info->token);
    xSemaphoreTake(state_lock, portMAX_DELAY);
    pub.user = info->display_name;
    pub.score = info->score + info->score_casual;
    xSemaphoreGive(state_lock);
    set_status(String("logged in as ") + info->display_name);
}

static void drop_game() {
    if (game_loaded) rc_client_unload_game(rc);
    game_loaded = false;
    xSemaphoreTake(state_lock, portMAX_DELAY);
    pub.game = pub.icon = "";
    pub.game_id = 0;
    pub.tracking = false;
    pub.presence = "";
    achievements = "[]";
    pub.unlocked = pub.total = pub.points = 0;
    xSemaphoreGive(state_lock);
}

static void frame() {
    in_frame = true;
    if (setjmp(frame_abort) == 0) {
        rc_client_do_frame(rc);
        frames++;
    } else {
        aborted_frames++;  // something was missing: nothing was tested
    }
    in_frame = false;
}

// Every game that starts, logged in or not: its time played and its cheats. Quiet (no status): the agent's
// control block read as it is, and the game's header through it.
static void watch_launch() {
    static uint32_t known = 0xFFFFFFFF;
    uint8_t ctl[28], ip[512];
    if (!cart_ready || !cart_take(2000)) return;
    bool there = cart_read(AGENT_MCU + CTL, ctl, sizeof ctl) && !memcmp(ctl, "SLAG", 4);
    cart_give();
    uint32_t n = be32(ctl + CTL_LAUNCHES - CTL);
    if (!there || n == known) return;
    if (n && !ra_ram(0x06002000, ip, sizeof ip)) return;  // not answering yet: the next time round
    known = n;
    String hash;
    if (n && !memcmp(ip, "SEGA SEGASATURN ", 16)) {
        MD5Builder md5;
        md5.begin();
        md5.add(ip, sizeof ip);
        md5.calculate();
        hash = md5.toString();
        played_start(hash);
    }
    cheats_start(hash);
}

static void ra_task(void *) {
    uint32_t launches = 0xFFFFFFFF, seen, next_login = 0;
    for (;;) {
        watch_launch();
        if (want_logout || want_login) {
            xSemaphoreTake(state_lock, portMAX_DELAY);
            String user = want_user, password = want_password;
            bool in = want_login;
            want_login = false;
            want_logout = false;
            want_password = "";
            xSemaphoreGive(state_lock);
            drop_game();
            rc_client_logout(rc);
            xSemaphoreTake(state_lock, portMAX_DELAY);
            pub.user = "";
            pub.score = 0;
            xSemaphoreGive(state_lock);
            launches = 0xFFFFFFFF;
            Preferences prefs;
            prefs.begin("ra");
            prefs.clear();
            prefs.end();
            if (in && WiFi.status() == WL_CONNECTED) do_login(user, password, "");
            else set_status("logged out");
        }
        if (WiFi.status() != WL_CONNECTED) {
            delay(1000);
            continue;
        }
        if (!logged_in()) {
            Preferences prefs;
            prefs.begin("ra", true);
            String user = prefs.getString("user"), token = prefs.getString("token");
            prefs.end();
            if (token.length() && millis() >= next_login) {
                do_login(user, "", token);
                next_login = millis() + 30000;
            } else if (!token.length()) {
                set_status("log in to RetroAchievements on the page");
            }
            delay(1000);
            continue;
        }
        if (!cart_ready || !agent_there(seen)) {
            delay(2000);
            continue;
        }
        if (seen != launches) {  // another game started (or none yet)
            drop_game();
            forget_memory();
            launches = seen;
            if (!launches) set_status("agent in place, waiting for a game to start from the SAROO's menu");
            else if (!start_game()) launches = 0xFFFFFFFF;  // not answering yet: look again
        }
        if (!game_loaded) {
            delay(1000);
            continue;
        }
        for (int i = 0; i < 120 && !want_login && !want_logout; i++) {  // then a look at the agent again
            if (list_stale) list_stale = false, make_list();
            static uint32_t presence_at;
            if (millis() - presence_at > 10000) {  // what the game says the player is doing ("Lap 2 of 3, 4th")
                presence_at = millis();
                char text[128] = "";
                rc_client_get_rich_presence_message(rc, text, sizeof text);
                xSemaphoreTake(state_lock, portMAX_DELAY);
                pub.presence = text;
                xSemaphoreGive(state_lock);
            }
            if (cheats_on()) {  // achievements are not for a game with cheats in it: they wait
                rc_client_idle(rc);
                delay(200);
                break;
            }
            if (mirror()) {
                frame();
            } else {
                rc_client_idle(rc);  // the game is not answering (loading, paused): keep the session alive
                delay(200);
                break;
            }
        }
    }
}

void ra_login(const String &user, const String &password) {
    xSemaphoreTake(state_lock, portMAX_DELAY);
    want_user = user;
    want_password = password;
    want_login = true;
    xSemaphoreGive(state_lock);
}

void ra_logout() { want_logout = true; }

String ra_status() {
    xSemaphoreTake(state_lock, portMAX_DELAY);
    String s = "ra: " + pub.status + "\n";
    if (pub.unlocks) s += "ra: last unlock: " + pub.unlock_title + " (" + pub.unlock_points + ")\n";
    xSemaphoreGive(state_lock);
    if (game_loaded) s += "ra: " + String(frames) + " frames evaluated, " + aborted_frames + " abandoned, " + snapshot_bytes + " bytes watched in " + range_count + " ranges\n";
    return s;
}

RaState ra_state() {
    xSemaphoreTake(state_lock, portMAX_DELAY);
    RaState copy = pub;
    xSemaphoreGive(state_lock);
    return copy;
}

void ra_begin() {
    state_lock = xSemaphoreCreateMutex();
    pub.status = "starting";
    mem = (uint8_t *)ps_malloc(RAM);
    state = (uint8_t *)ps_calloc(RAM / BLOCK, 1);
    if (!mem || !state) return set_status("no PSRAM: RetroAchievements is off");
    rc = rc_client_create(read_memory, server_call);
    rc_client_set_hardcore_enabled(rc, 0);  // softcore only, see the note at the top
    rc_client_set_event_handler(rc, on_event);
    agent_lock = xSemaphoreCreateMutex();
    xTaskCreate(ra_task, "ra", 32768, nullptr, 1, nullptr);
}

bool ra_ram(uint32_t at, uint8_t *dst, uint32_t n) {
    uint8_t one[16] = {};
    put32(one, at);
    put32(one + 4, n);
    if (!agent_lock || n > 4096) return false;
    xSemaphoreTake(agent_lock, portMAX_DELAY);
    bool ok = agent_read(one, sizeof one, dst, n, 300);
    list_dirty = true;  // RetroAchievements writes its own list back before its next snapshot
    xSemaphoreGive(agent_lock);
    return ok;
}
