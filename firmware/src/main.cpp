// SAROO Link firmware: an ESP32-S3 on the SAROO's micro-USB port that puts the cartridge on Wi-Fi.
//
//   Saturn <-> SAROO (stock firmware + fw-link module) <-USB CDC-> ESP32-S3 <-Wi-Fi-> LAN
//
// Same shape as SC64 Link, where the USB host plumbing comes from. The SAROO side is the text monitor of
// fw-link (rd, wr, dump, load, ls, fread, ...); this firmware is its only user, and lends it to the network:
//   - TCP port 9039: the monitor as it is. SAROO_PORT=socket://saroolink.local:9039 tools/saroo.py info
//   - http://saroolink.local/: the page (web/index.html): what is running, the games on the card and which
//     of them RetroAchievements knows, accounts and network
//   - RetroAchievements on the real console (ra.cpp)
//   - a copy of the Saturn's saves (SS_SAVE.BIN) kept on the Link, current and previous
//   - on the TV: the SAROO's menu shows the Link's address on its bottom line
//   - MQTT, announced to Home Assistant (mqtt.cpp)
//   - NetLink, when the SAROO's FPGA has the modem's UART (fpga/): the telephone line is TCP (netlink.h)
//
// WIRING: the board's "USB-OTG" pad stays OPEN, so this port gives no 5 V. The SAROO's USB VBUS feeds the
// cartridge's 5 V rail through a diode: 5 V from here would back-power a Saturn that is switched off.
// The Saturn powers the SAROO; the ESP32 is powered through its other USB port.
#include <Arduino.h>
#include <ArduinoOTA.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <MD5Builder.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>

#include "cart.h"
#include "files.h"
#include "games_list.h"
#include "mqtt.h"
#include "netlink.h"
#include "softuart.h"
#include <esp_heap_caps.h>
#include <mbedtls/platform.h>
#include "popup.h"
#include "saturn.h"
#include "discord.h"
#include "p2_page.h"
#include "menu_link.h"
#include "fwupdate.h"
#include "ra.h"
#include "played.h"
#include "cheats.h"
#include "saves.h"
#include "ui.h"
#include "usb/usb_host.h"
#include "esp_core_dump.h"

const char *const LINK_VERSION = "0.3.1";
static const uint16_t SAROO_VID = 0x1209, SAROO_PID = 0x0001;  // the CDC port of fw-link
static const uint16_t BRIDGE_PORT = 9039;
static const int USB_CHUNK = 4096;  // multiple of the bulk packet size

static WebServer web(80);
static WiFiServer bridge(BRIDGE_PORT);
static String logbuf, cart_info, tv_wanted, tv_told;  // tv_wanted: a line asked for over MQTT, instead of the address
static SemaphoreHandle_t log_lock, xfer_done, cart_lock;
static QueueHandle_t new_devs;
static usb_host_client_handle_t client;
static usb_device_handle_t dev;
static usb_transfer_t *ctl, *bin, *bout;
static volatile bool gone, setup_ap;
volatile bool cart_ready;
static uint8_t ep_in = 0x81, ep_out = 0x02;
static uint8_t rxbuf[USB_CHUNK];
static int rxn, rxp;

void logf(const char *fmt, ...) {
    char line[200];
    va_list args;
    va_start(args, fmt);
    vsnprintf(line, sizeof line, fmt, args);
    va_end(args);
    Serial.println(line);
    xSemaphoreTake(log_lock, portMAX_DELAY);
    if (logbuf.length() > 6000) logbuf.remove(0, 3000);
    logbuf += line;
    logbuf += '\n';
    xSemaphoreGive(log_lock);
}

// ESP-IDF's errors go to UART0, which nobody reads on a board in its case: keep them in the page's log too.
static int idf_log(const char *fmt, va_list args) {
    char line[200];
    int n = vsnprintf(line, sizeof line, fmt, args);
    while (n > 0 && n < (int)sizeof line && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
    if (n > 0 && xPortInIsrContext() == 0) logf("%s", line);
    return n;
}

// The board restarts by itself after a panic and the reason is gone with it. ESP-IDF keeps the last one in flash:
// say where it was, once (addresses for addr2line against the build named by "elf").
static void last_crash() {
    esp_core_dump_summary_t *s = (esp_core_dump_summary_t *)malloc(sizeof *s);
    if (s && esp_core_dump_image_check() == ESP_OK && esp_core_dump_get_summary(s) == ESP_OK) {
        String bt;
        for (uint32_t i = 0; i < s->exc_bt_info.depth && i < 12; i++) bt += " " + String(s->exc_bt_info.bt[i], HEX);
        logf("crash dump in flash: task %s pc %08x cause %u vaddr %08x elf %.9s bt%s", s->exc_task, (unsigned)s->exc_pc,
             (unsigned)s->ex_info.exc_cause, (unsigned)s->ex_info.exc_vaddr, (const char *)s->app_elf_sha256, bt.c_str());
        esp_core_dump_image_erase();  // said once: the next boot's log is about the next boot
    }
    free(s);
}

// Kept across restarts (not across power-off): how many boots since power-on and why the last one was asked for.
RTC_NOINIT_ATTR static uint32_t boots;
RTC_NOINIT_ATTR static char last_words[40];

static void restart(const char *why) {
    logf("%s, restarting", why);
    strlcpy(last_words, why, sizeof last_words);
    delay(400);
    ESP.restart();
}

// ---------------------------------------------------------------- USB transport

static void xfer_cb(usb_transfer_t *) { xSemaphoreGive(xfer_done); }

// Submit a transfer and wait for it. A bulk transfer that times out is cancelled so its buffer can be reused.
// quiet: a timeout is expected (nothing to read) and not worth a log line.
static bool run(usb_transfer_t *t, bool control, uint32_t ms, bool quiet = false) {
    t->device_handle = dev;
    t->callback = xfer_cb;
    esp_err_t err = control ? usb_host_transfer_submit_control(client, t) : usb_host_transfer_submit(t);
    if (err != ESP_OK) {
        logf("usb: submit failed 0x%x", err);
        return false;
    }
    if (xSemaphoreTake(xfer_done, pdMS_TO_TICKS(ms))) return t->status == USB_TRANSFER_STATUS_COMPLETED;
    if (!quiet) logf("usb: transfer timeout (ep 0x%02x)", t->bEndpointAddress);
    if (!control) {
        usb_host_endpoint_halt(dev, t->bEndpointAddress);
        usb_host_endpoint_flush(dev, t->bEndpointAddress);
        xSemaphoreTake(xfer_done, pdMS_TO_TICKS(1000));
        usb_host_endpoint_clear(dev, t->bEndpointAddress);
    }
    return false;
}

// One bulk IN transfer into rxbuf. False when nothing came within ms.
static bool fill(uint32_t ms, bool quiet = false) {
    bin->num_bytes = USB_CHUNK;
    bin->bEndpointAddress = ep_in;
    rxn = rxp = 0;
    if (!run(bin, false, ms, quiet)) return false;
    rxn = bin->actual_num_bytes;
    memcpy(rxbuf, bin->data_buffer, rxn);
    return true;
}

// Read exactly n bytes (dst may be null to discard); ms is the idle limit.
static bool get(uint8_t *dst, uint32_t n, uint32_t ms) {
    while (n) {
        if (rxp == rxn) {
            if (!fill(ms)) return false;
            continue;
        }
        uint32_t k = min(n, (uint32_t)(rxn - rxp));
        if (dst) {
            memcpy(dst, rxbuf + rxp, k);
            dst += k;
        }
        rxp += k;
        n -= k;
    }
    return true;
}

static bool put(const uint8_t *src, uint32_t n) {
    while (n) {
        uint32_t k = min(n, (uint32_t)USB_CHUNK);
        memcpy(bout->data_buffer, src, k);
        bout->num_bytes = k;
        bout->bEndpointAddress = ep_out;
        if (!run(bout, false, 2000)) return false;
        src += k;
        n -= k;
    }
    return true;
}

#include "monitor_proto.h"  // until(), cart_cmd(), cart_read(), cart_write(), cart_snap(), cart_file() on top of get()/put()

bool cart_take(uint32_t wait_ms) { return cart_ready && xSemaphoreTake(cart_lock, pdMS_TO_TICKS(wait_ms)); }
void cart_give() { xSemaphoreGive(cart_lock); }

// ---------------------------------------------------------------- saves

// The Saturn's internal saves, all games in one file on the SD card. A copy is kept here, with the one before
// it, whenever it has changed. Taken when the SAROO shows up and when asked on the page, not on a timer: reading
// the card competes with the game's own disc reads.
static String saves_note = "no copy yet";

struct SaveCopy {
    File out;
    MD5Builder md5;
};

static bool save_chunk(const uint8_t *data, uint32_t n, void *ctx) {
    SaveCopy *copy = (SaveCopy *)ctx;
    copy->md5.add(data, n);
    return copy->out.write(data, n) == n;
}

static void copy_saves() {
    if (!cart_files_ok()) return;
    uint32_t bytes = 0;
    SaveCopy copy;
    copy.md5.begin();
    if (!cart_take(5000)) return;
    copy.out = LittleFS.open("/saves/new", "w");
    bool ok = copy.out && cart_file("/SAROO/SS_SAVE.BIN", save_chunk, &copy, bytes) && bytes >= 16;
    copy.out.close();
    cart_give();
    copy.md5.calculate();
    String md5 = copy.md5.toString();
    Preferences prefs;
    prefs.begin("saves");
    if (!ok) {
        saves_note = "copy failed";
    } else if (prefs.getString("md5") == md5) {
        saves_note = "unchanged since the last copy";
    } else {
        LittleFS.remove("/saves/previous.bin");
        LittleFS.rename("/saves/SS_SAVE.BIN", "/saves/previous.bin");
        LittleFS.rename("/saves/new", "/saves/SS_SAVE.BIN");
        prefs.putString("md5", md5);
        saves_note = String(bytes) + " bytes copied";
    }
    LittleFS.remove("/saves/new");
    logf("saves: %s", saves_note.c_str());
}

static void attach(uint8_t addr) {
    usb_device_handle_t h;
    if (usb_host_device_open(client, addr, &h) != ESP_OK) return logf("usb: device_open failed");
    const usb_device_desc_t *desc;
    usb_host_get_device_descriptor(h, &desc);
    if (desc->idVendor != SAROO_VID || desc->idProduct != SAROO_PID) {  // a hub, something else on it...
        logf("usb: ignoring device %04x:%04x", desc->idVendor, desc->idProduct);
        usb_host_device_close(client, h);
        return;
    }
    dev = h;
    const usb_config_desc_t *config;
    usb_host_get_active_config_descriptor(dev, &config);
    int offset = 0, data_interface = 1;
    const usb_standard_desc_t *d = (const usb_standard_desc_t *)config;
    // CDC ACM: interface 0 is control (an interrupt endpoint), the data interface has the two bulk endpoints.
    while ((d = usb_parse_next_descriptor(d, config->wTotalLength, &offset))) {
        if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_INTERFACE) {
            const usb_intf_desc_t *intf = (const usb_intf_desc_t *)d;
            if (intf->bInterfaceClass == 0x0A) data_interface = intf->bInterfaceNumber;
        } else if (d->bDescriptorType == USB_B_DESCRIPTOR_TYPE_ENDPOINT) {
            const usb_ep_desc_t *ep = (const usb_ep_desc_t *)d;
            if ((ep->bmAttributes & 3) != 2) continue;
            (ep->bEndpointAddress & 0x80 ? ep_in : ep_out) = ep->bEndpointAddress;
        }
    }
    if (usb_host_interface_claim(client, dev, data_interface, 0) != ESP_OK) return logf("usb: interface_claim failed");
    // SET_CONTROL_LINE_STATE with DTR: the monitor only talks to a port that someone has opened.
    usb_setup_packet_t *setup = (usb_setup_packet_t *)ctl->data_buffer;
    setup->bmRequestType = 0x21;
    setup->bRequest = 0x22;
    setup->wValue = 3;
    setup->wIndex = 0;
    setup->wLength = 0;
    ctl->num_bytes = sizeof(usb_setup_packet_t);
    ctl->bEndpointAddress = 0;
    if (!run(ctl, true, 1000)) return logf("usb: could not open the SAROO's serial port");

    xSemaphoreTake(cart_lock, portMAX_DELAY);
    String info;
    until(PROMPT, nullptr, 1500);  // the greeting, when there is one
    bool ok = cart_cmd("", nullptr, 1500) && cart_cmd("info", &info);
    xSemaphoreGive(cart_lock);
    if (!ok) return logf("cart: the SAROO's monitor is not answering");
    cart_info = info;
    cart_ready = true;
    logf("cart: SAROO connected");
}

static void client_cb(const usb_host_client_event_msg_t *msg, void *) {
    if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
        uint8_t addr = msg->new_dev.address;
        xQueueSend(new_devs, &addr, 0);
    } else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE && msg->dev_gone.dev_hdl == dev) {
        gone = true;  // ponytail: no teardown path, loop() restarts the board (the Saturn was switched off)
    }
}

static void usb_lib_task(void *) {
    for (;;) {
        uint32_t flags;
        usb_host_lib_handle_events(portMAX_DELAY, &flags);
    }
}

static void usb_client_task(void *) {
    for (;;) usb_host_client_handle_events(client, portMAX_DELAY);
}

// The card's files are ours in the SAROO's menu and left alone with a game running.
// In the menu the SAROO's own firmware walks the card outside its file lock, and its FatFs keeps one long-name
// buffer for every caller: a read of ours in the middle made a game fail to start ("Erro ao inicializar o jogo!
// 65531", 13/12/2026). The module on the card now takes turns with it (fw-link: gate; its info says "gate"), which
// makes the menu safe; a module without it gets no file work at all.
// With a game running every call of ours would hold the game's next CD command back for as long as the card
// takes, and the one game left running through two rounds of card reading was found frozen (Daytona USA, same
// night, cause not established). Nothing here is worth a frozen game: saves are copied when the menu is back.
// Running = the agent's count of calls moves (a game's interrupts call it some 400 times a second; the menu never
// does, even after a game: ss-agent CALLS).
// A game being loaded calls nothing yet (the agent goes in after its first file), and that is when our calls did
// the harm: twice a Coup started while the saves were copied and the games listed (right after a game, right
// after the Link started again) was dead on arrival, its interrupts never set (15/12/2026; how the load breaks,
// not established). So with our own menu on the TV the card is ours only while its frames are seen to move, and
// who starts a game says so first (cart_files_pause).
// ponytail: the menu's frames are looked at every quarter second: a call of ours can still fall in the first
// second of a game started with the controller. If one more freezes so, the menu asks first (a word in the mailbox).
static volatile int8_t playing = -1;  // -1 not known yet (or our menu's frames are still), 0 menu, 1 game
static volatile uint32_t files_back_at;
bool cart_gated;

void cart_files_pause(uint32_t ms) { files_back_at = millis() + ms; }
bool cart_files_ok() {
    return cart_ready && cart_gated && playing == 0 && (int32_t)(millis() - files_back_at) >= 0 && (!menu_link_there() || menu_link_alive());
}

static void attach_task(void *) {
    uint8_t addr;
    while (!cart_ready) {
        if (xQueueReceive(new_devs, &addr, portMAX_DELAY)) attach(addr);
    }
    cart_gated = cart_info.indexOf("gate  :") >= 0;
    if (!cart_gated) logf("cart: the module on the card is an older one, files are left alone (install the new mculink.bin)");
    uint32_t calls = 0;
    for (int seen = 0;; delay(2000)) {
        uint8_t raw[4];
        if (!cart_take(2000)) continue;
        bool there = cart_read(0x61F0042C, raw, 4);
        cart_give();
        if (!there) continue;
        bool moved = be32(raw) != calls;
        calls = be32(raw);
        if (!seen++) continue;  // the first reading is only something to compare with
        int8_t before = playing;
        playing = moved ? 1 : menu_link_there() && !menu_link_alive() ? -1 : 0;
        played_tick(playing == 1);
        if (playing == 0 && before != 0 && cart_gated) {  // the menu: when we arrive and after every game
            copy_saves();
            games_scan();
        }
    }
}

// ---------------------------------------------------------------- network

// The monitor, as it is, for one TCP client at a time (tools/saroo.py over Wi-Fi). While someone is
// connected the monitor is theirs: RetroAchievements waits.
static void bridge_task(void *) {
    static uint8_t buffer[USB_CHUNK];
    for (;;) {
        WiFiClient peer = bridge.accept();
        if (!peer || !cart_take(3000)) {
            if (peer) peer.stop();
            delay(50);
            continue;
        }
        logf("bridge: %s connected", peer.remoteIP().toString().c_str());
        peer.setNoDelay(true);
        while (peer.connected() && !gone) {
            int n = peer.available() ? peer.read(buffer, sizeof buffer) : 0;
            if (n > 0 && !put(buffer, n)) break;
            // More on its way (a load: the monitor says nothing until the last byte): no stop to listen in between.
            // Stopping 200 ms per piece made 20 KB take 5 s, the host tool gave up at 3 and left the monitor
            // waiting for the rest, deaf to everything (13/12/2026).
            if (n > 0 && peer.available()) continue;
            if (fill(n > 0 ? 200 : 20, true)) peer.write(rxbuf, rxn);
        }
        rxn = rxp = 0;
        cart_cmd("", nullptr, 1000);  // whatever was left half typed: back to a prompt
        cart_give();
        logf("bridge: closed");
    }
}

// The NetLink modem's line. With a bitstream that has the UART, any NetLink game; with the stock one, which answers
// "no netlink", the UART is a block of the SDRAM (softuart.h) and the games are the ones built for it. A visit is
// one or two commands to the monitor: with RetroAchievements reading the game's memory on the same cable, they
// take turns.
static NetLink phone;
static volatile int phone_fpga = -1;  // -1 not asked yet, 0 the FPGA has no NetLink, 1 it has
static volatile bool phone_settings = true;
static SoftUart phone_soft = {[](uint32_t at, uint8_t *dst, uint32_t n) { return cart_read(SOFT_MCU + at, dst, n); },
                              [](uint32_t at, const uint8_t *src, uint32_t n) { return cart_write(SOFT_MCU + at, src, n); }};

static bool phone_visit(uint8_t lines, const uint8_t *out, size_t n, size_t &taken, uint8_t &mcr, uint8_t *in, size_t &in_n, void *) {
    if (!cart_take(100)) return false;
    bool ok = phone_fpga ? cart_net(lines, out, n, taken, mcr, in, in_n) : soft_visit(phone_soft, lines, out, n, taken, mcr, in, in_n);
    cart_give();
    return ok;
}

// The telephone book is the community tunnel's, read where it is kept each time a number is dialled: a server
// added there is one we can call, and nothing of it is ours to keep.
static bool phone_book(const char *number, char *host, size_t host_size, uint16_t &port, char *secret, size_t secret_size) {
    String book;
    bool found = ra_http_get("https://raw.githubusercontent.com/eaudunord/Netlink/main/tunnel/netlink_config.ini", book) &&
                 netlink_book_find(book.c_str(), number, host, host_size, port, secret, secret_size);
    logf(found ? "netlink: %s is %s:%u" : "netlink: %s is not in the telephone book", number, host, port);
    return found;
}

static void netlink_task(void *) {
    uint32_t moved_ms = 0;
    phone.visit = phone_visit;
    phone.book = phone_book;
    netlink_begin(phone);
    for (;;) {
        if (phone_settings) {  // at start, and when the page changed them: the call in course ends
            phone_settings = false;
            netlink_end(phone);
            Preferences prefs;
            prefs.begin("netlink", true);
            snprintf(phone.peer, sizeof phone.peer, "%s", prefs.getString("peer").c_str());
            phone.port = prefs.getUShort("port", 1337);
        }
        if (phone_fpga < 0 && cart_take(1000)) {
            uint8_t in[255], mcr;
            size_t taken, in_n;
            phone_fpga = cart_net(phone.lines, nullptr, 0, taken, mcr, in, in_n);
            cart_give();
            logf(phone_fpga ? "netlink: modem ready, answering on port %u" : "netlink: no modem in the FPGA (stock bitstream): a software one for homebrew, answering on port %u", phone.port);
        }
        if (phone_fpga < 0 || !cart_ready || WiFi.status() != WL_CONNECTED) {
            delay(1000);
            continue;
        }
        // The software modem costs the cable a dump a visit: unhurried until a game speaks to it.
        bool moved = netlink_step(phone, millis());
        if (moved) moved_ms = millis();
        delay(moved ? 1 : phone_fpga || phone.modem.state != Modem::COMMAND || millis() - moved_ms < 2000 ? 4 : 100);
    }
}

static String netlink_json() {
    return "{\"fpga\":" + String(phone_fpga < 0 ? "null" : phone_fpga ? "true" : "false") + ",\"state\":" + json(netlink_state(phone)) + ",\"peer\":" + json(phone.peer) +
           ",\"port\":" + String(phone.port) + "}";
}

// The page (web/index.html, packed by scripts/embed_ui.py) and what it asks for.
// The browser keeps it and asks again with its ETag; the same firmware answers 304, a few bytes instead of 130 KB.
static void send_kept(const char *type, const uint8_t *data, uint32_t size, const char *etag) {
    web.sendHeader("ETag", etag);
    web.sendHeader("Cache-Control", "no-cache");
    if (web.header("If-None-Match") == etag) {
        web.send(304);
        return;
    }
    web.sendHeader("Content-Encoding", "gzip");
    web.send_P(200, type, (const char *)data, size);
}
static void page_home() { send_kept("text/html; charset=utf-8", UI, UI_SIZE, UI_ETAG); }

static String link_state() {
    return link_state_json(LINK_VERSION, cart_ready, WiFi.localIP().toString(), setup_ap ? String("null") : String(WiFi.RSSI()), ESP.getFreeHeap() / 1024, tv_told,
                           ra_state_json(ra_state()));
}

// What the host port sees, for a board that says "no cartridge": D+ (GPIO20) high is a full-speed device pulling
// the line (the SAROO), both low is nothing on the cable.
static String usb_json() {
#ifdef LINK_NO_USB_HOST
    return "null";
#else
    usb_host_lib_info_t info = {};
    usb_host_lib_info(&info);
    return "{\"dp\":" + String(gpio_get_level(GPIO_NUM_20)) + ",\"dm\":" + String(gpio_get_level(GPIO_NUM_19)) + ",\"devices\":" + String(info.num_devices) + "}";
#endif
}

static String clock_json();
static void api_status() {
    xSemaphoreTake(log_lock, portMAX_DELAY);
    String log = logbuf;
    xSemaphoreGive(log_lock);
    web.send(200, "application/json", "{\"link\":" + link_state() + ",\"ssid\":" + json(WiFi.SSID()) + ",\"ap\":" + json((bool)setup_ap) + ",\"saves\":" + json(saves_note) +
                                          ",\"mqtt\":" + json(mqtt_status()) + ",\"mqtt_host\":" + json(mqtt_host()) + ",\"files\":" + json((bool)cart_files_ok()) + ",\"uptime\":" + String(millis() / 1000) + ",\"update\":" + update_json() + ",\"clock\":" + clock_json() + ",\"usb\":" + usb_json() + ",\"netlink\":" + netlink_json() + ",\"cart_info\":" + json(cart_info) + ",\"log\":" + json(log) + "}");
}

// What the Saturn is doing now (discord.h's LinkNow): where it is (off, menu or game), the game (RetroAchievements'
// title, else its folder on the card), since when (Unix time, 0 not known), its time played in all, and
// RetroAchievements' part: the game's id and icon, its own line of what is going on, the achievements, and the last
// one unlocked (at: Unix time, 0 not known; badge: its image; unlocks: since power on). Discord's status
// (discord.cpp) is made of it; GET /api/now gives it to anything else.
LinkNow link_now() {
    LinkNow n;
    Played p;
    n.md5 = playing == 1 ? played_now(p) : "";
    RaState ra = ra_state();
    n.game = ra.tracking ? ra.game : n.md5.length() ? games_folder(n.md5) : "";
    n.where = !cart_ready || playing < 0 || !saturn_alive() ? "off" : playing == 1 ? "game" : "menu";
    n.since = p.last, n.secs = p.secs;
    n.user = ra.user, n.icon = ra.icon, n.presence = ra.presence;
    n.game_id = ra.game_id, n.unlocked = ra.unlocked, n.total = ra.total, n.points = ra.points, n.unlocks = ra.unlocks;
    if (ra.unlocks) n.unlock_title = ra.unlock_title, n.unlock_badge = ra.unlock_badge, n.unlock_points = ra.unlock_points, n.unlock_at = ra.unlock_at;
    return n;
}

static void api_now() {
    LinkNow n = link_now();
    web.send(200, "application/json",
             String("{\"where\":\"") + n.where + "\",\"game\":" + json(n.game) + ",\"md5\":" + json(n.md5) + ",\"since\":" + String(n.since) + ",\"secs\":" + String(n.secs) +
                 ",\"ra\":{\"user\":" + json(n.user) + ",\"id\":" + String(n.game_id) + ",\"icon\":" + json(n.icon) + ",\"presence\":" + json(n.presence) +
                 ",\"unlocked\":" + String(n.unlocked) + ",\"total\":" + String(n.total) + ",\"points\":" + String(n.points) + ",\"unlock\":{\"title\":" +
                 json(n.unlock_title) + ",\"points\":" + String(n.unlock_points) + ",\"at\":" + String(n.unlock_at) + ",\"badge\":" + json(n.unlock_badge) +
                 ",\"n\":" + String(n.unlocks) + "}},\"discord\":" + discord_json() + "}");
}

// GET /api/discord: the state. POST do=connect|disconnect.
static void api_discord() {
    String what = web.arg("do");
    if (what == "connect") discord_connect();
    else if (what == "disconnect") discord_disconnect();
    web.send(200, "application/json", discord_json());
}

// ---------------------------------------------------------------- the clock
static void done();
static String clock_json();
static int clock_offset = CLOCK_UNSET;

int link_offset() { return clock_offset; }

bool link_time(struct tm &out) {
    time_t now = time(nullptr);
    if (now < 1700000000 || clock_offset == CLOCK_UNSET) return false;  // NTP has not answered yet, or no zone
    now += (time_t)clock_offset * 60;
    gmtime_r(&now, &out);
    return true;
}

static String clock_json() {
    struct tm t;
    char now[24] = "";
    if (link_time(t)) strftime(now, sizeof now, "%Y-%m-%d %H:%M", &t);
    return "{\"offset\":" + (clock_offset == CLOCK_UNSET ? String("null") : String(clock_offset)) + ",\"now\":" + json(now) + "}";
}

static void page_clock() {  // offset: minutes east of UTC, as the browser that sends it sees its own zone
    int offset = web.arg("offset").toInt();
    if (!web.hasArg("offset") || offset < -14 * 60 || offset > 14 * 60) return web.send(400, "text/plain", "offset: minutes east of UTC");
    clock_offset = offset;
    Preferences prefs;
    prefs.begin("clock");
    prefs.putInt("offset", offset);
    prefs.end();
    logf("clock: UTC%+d:%02d", offset / 60, abs(offset) % 60);
    done();
}

static void api_games() { web.send(200, "application/json", games_json()); }

static void done() { web.send(200, "text/plain", "ok"); }

static void page_wifi() {
    Preferences prefs;
    prefs.begin("wifi");
    prefs.putString("ssid", web.arg("ssid"));
    prefs.putString("password", web.arg("password"));
    prefs.end();
    done();
    restart("wifi: new network saved");
}

static void page_ra() {
    if (web.hasArg("logout")) ra_logout();
    else ra_login(web.arg("user"), web.arg("password"));
    done();
}

static void page_mqtt() {
    mqtt_configure(web.arg("host"), web.arg("port").toInt(), web.arg("user"), web.arg("password"));
    done();
}

static void page_netlink() {
    Preferences prefs;
    prefs.begin("netlink");
    prefs.putString("peer", web.arg("peer"));
    prefs.putUShort("port", web.arg("port").toInt() ? web.arg("port").toInt() : 1337);
    prefs.end();
    phone_settings = true;
    done();
}

static void page_popup() {  // the box over the game, to try it without waiting for an achievement
    popup_show(web.arg("headline").length() ? web.arg("headline") : String("SAROO LINK"),
               web.arg("text").length() ? web.arg("text") : String("pop-up test"), web.arg("description"), web.arg("image"));
    done();
}

static void page_saturn() {  // POST action=reset | launch&name=Daytona | press&buttons=0x0400 | button&name=<url>
    if (!saturn_do(web.arg("action"), web.arg("action") == "press" ? web.arg("buttons") : web.arg("name"))) {
        web.send(400, "text/plain", "action: reset, launch (name), press (buttons), button (name: URL that presses RESET), learn (name: idle, held, idle2) or p2 (name: at [push], or off)");
        return;
    }
    done();
}

// A second player from elsewhere: their page, and their buttons (b: hex, pressed = 1). The game's word must have
// been set first (POST /saturn action=p2&name=<at> [push]).
static void page_p2() { web.send(200, "text/html", P2_PAGE); }
static void api_p2() {
    if (!saturn_p2_buttons(strtoul(web.arg("b").c_str(), nullptr, 16) & 0xFFFF)) return (void)web.send(503, "text/plain", "the SAROO is busy");
    done();
}

void link_restart(const char *why) { restart(why); }
String link_copy_saves() {
    copy_saves();
    return saves_note;
}

static void page_saves() {
    copy_saves();
    done();
}

// TLS in the 8 MB of PSRAM. The framework allocates mbedtls in internal RAM, and with the tasks of saves, Drive,
// files and the pop-up there was no room left for a handshake: RetroAchievements failed with -0x7F00 on
// 13/12/2026 with Daytona running. Internal RAM stays the fallback.
static void *tls_calloc(size_t n, size_t size) {
    void *p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}

void setup() {
    mbedtls_platform_set_calloc_free(tls_calloc, free);  // before any TLS connection
    Serial.begin(115200);
    log_lock = xSemaphoreCreateMutex();
    cart_lock = xSemaphoreCreateMutex();
    xfer_done = xSemaphoreCreateBinary();
    new_devs = xQueueCreate(4, 1);
#ifdef LINK_NO_USB_HOST
    delay(4000);  // time for the Mac to open the port before the first line
#endif
    esp_log_set_vprintf(idf_log);
    if (esp_reset_reason() == ESP_RST_POWERON || boots > 100000) boots = 0, last_words[0] = 0;  // RTC memory starts as noise
    last_words[sizeof last_words - 1] = 0;
    logf("SAROO Link %s, reset reason %d, boot %u since power-on%s%s, PSRAM %u", LINK_VERSION, (int)esp_reset_reason(), (unsigned)++boots,
         last_words[0] ? ", after: " : "", last_words, (unsigned)ESP.getPsramSize());
    last_words[0] = 0;
    last_crash();
    if (!LittleFS.begin(true)) logf("saves: filesystem unavailable");  // true = format on first use
    LittleFS.mkdir("/saves");
    played_begin();

#ifndef LINK_NO_USB_HOST  // env:diag keeps the native port as a serial console instead
    usb_host_config_t host_config = {};
    host_config.intr_flags = ESP_INTR_FLAG_LEVEL1;
    ESP_ERROR_CHECK(usb_host_install(&host_config));
    PIN_INPUT_ENABLE(IO_MUX_GPIO19_REG);  // read-only tap on D-/D+ for usb_json(); the PHY keeps the pads
    PIN_INPUT_ENABLE(IO_MUX_GPIO20_REG);
    usb_host_client_config_t client_config = {};
    client_config.max_num_event_msg = 5;
    client_config.async.client_event_callback = client_cb;
    ESP_ERROR_CHECK(usb_host_client_register(&client_config, &client));
    ESP_ERROR_CHECK(usb_host_transfer_alloc(sizeof(usb_setup_packet_t), 0, &ctl));
    ESP_ERROR_CHECK(usb_host_transfer_alloc(USB_CHUNK, 0, &bin));
    ESP_ERROR_CHECK(usb_host_transfer_alloc(USB_CHUNK, 0, &bout));
    xTaskCreate(usb_lib_task, "usb_lib", 4096, nullptr, 6, nullptr);
    xTaskCreate(usb_client_task, "usb_client", 4096, nullptr, 5, nullptr);
#endif

    // Credentials live in NVS (the form on the page). No network within 20 s: an access point to set it up.
    Preferences prefs;
    prefs.begin("wifi", true);
    String ssid = prefs.getString("ssid"), password = prefs.getString("password");
    prefs.end();
    // The board went quiet on the network for two to four minutes, twice, and came back on a weaker signal
    // (13/12/2026; a mesh with two nodes under one name). Say when the link drops and which node it comes back to.
    WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t info) { logf("wifi: link lost, reason %d", info.wifi_sta_disconnected.reason); },
                 ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
    WiFi.onEvent([](arduino_event_id_t, arduino_event_info_t) {
        logf("wifi: %s node %s channel %d, %d dBm", WiFi.localIP().toString().c_str(), WiFi.BSSIDstr().c_str(), (int)WiFi.channel(), (int)WiFi.RSSI());
    }, ARDUINO_EVENT_WIFI_STA_GOT_IP);
    WiFi.mode(WIFI_STA);
    WiFi.setHostname("saroolink");
    WiFi.setSleep(false);  // mains powered; modem sleep made pings take 150 to 450 ms (same as PS1 Link)
    if (ssid.length()) WiFi.begin(ssid.c_str(), password.c_str());
    for (int i = 0; ssid.length() && i < 200 && WiFi.status() != WL_CONNECTED; i++) delay(100);
    if (WiFi.status() != WL_CONNECTED) {
        setup_ap = true;
        WiFi.mode(WIFI_AP_STA);
        WiFi.softAP("SAROO Link");
        logf("wifi: no network, access point \"SAROO Link\" at 192.168.4.1");
    } else {
        logf("wifi: %s %s", ssid.c_str(), WiFi.localIP().toString().c_str());
    }
    {
        Preferences prefs;
        prefs.begin("clock", true);
        clock_offset = prefs.getInt("offset", CLOCK_UNSET);
        prefs.end();
    }
    configTime(0, 0, "pool.ntp.org", "time.cloudflare.com");  // UTC; the zone is ours (link_time), not the C library's
    MDNS.begin("saroolink");
    MDNS.addService("http", "tcp", 80);
    ArduinoOTA.setHostname("saroolink");
    // 1 s of silence aborted an update (the default): on this board's Wi-Fi a pause of a second or two is common, and
    // with little memory free the uploads broke at a few per cent, many times over (14/12/2026).
    ArduinoOTA.setTimeout(10000);
    ArduinoOTA.begin();
    web.on("/", HTTP_GET, page_home);
    web.on("/api/status", HTTP_GET, api_status);
    web.on("/api/now", HTTP_GET, api_now);
    discord_begin();  // before the page can ask for it
    web.on("/api/discord", HTTP_ANY, api_discord);
    web.on("/api/games", HTTP_GET, api_games);
    web.on("/api/played", HTTP_GET, [] { web.send(200, "application/json", played_json()); });
    web.on("/played", HTTP_POST, [] {
        if (!played_fav(web.arg("md5"), web.arg("fav") == "1")) return web.send(400, "text/plain", "no such game");
        done();
    });
    web.on("/api/cheats", HTTP_GET, [] { web.send(200, "text/plain; charset=utf-8", cheats_get(web.arg("md5"))); });
    web.on("/cheats", HTTP_POST, [] { web.send(200, "text/plain; charset=utf-8", cheats_set(web.arg("md5"), web.arg("codes"))); });
    web.on("/api/achievements", HTTP_GET, [] { web.send(200, "application/json", ra_achievements()); });
    web.on("/wifi", HTTP_POST, page_wifi);
    web.on("/ra", HTTP_POST, page_ra);
    web.on("/mqtt", HTTP_POST, page_mqtt);
    web.on("/netlink", HTTP_POST, page_netlink);
    web.on("/clock", HTTP_POST, page_clock);
    web.on("/saves", HTTP_POST, page_saves);
    web.on("/popup", HTTP_POST, page_popup);
    web.on("/saturn", HTTP_POST, page_saturn);
    web.on("/p2", HTTP_GET, page_p2);
    web.on("/api/p2", HTTP_POST, api_p2);
    web.serveStatic("/saves/", LittleFS, "/saves/");
    saves_begin(web);  // /api/saves, /api/drive (saves.cpp, drive.cpp)
    files_begin(web);
    covers_begin(web);
    menu_link_web(web);
    update_web(web);
    for (const UiLang &l : UI_LANGS)  // the page's other languages, one file each (scripts/embed_ui.py)
        web.on(l.path, HTTP_GET, [&l] { send_kept("application/json", l.data, l.size, l.etag); });
    const char *keep[] = {"If-None-Match"};
    web.collectHeaders(keep, 1);
    web.begin();
    bridge.begin();
    xTaskCreate(bridge_task, "bridge", 8192, nullptr, 3, nullptr);
    xTaskCreate(netlink_task, "netlink", 12288, nullptr, 3, nullptr);  // room for a TLS handshake (the telephone book)
    ra_begin();
    games_begin();
    popup_begin();
    saturn_begin();
    update_begin();
    menu_link_begin();
    char id[7];
    snprintf(id, sizeof id, "%06llx", ESP.getEfuseMac() >> 24);
    mqtt_begin(id);
#ifndef LINK_NO_USB_HOST
    // Last: attaching ends in games_scan() and the like, which need everything above to exist. With the SAROO
    // already on the cable at power-up it used to get there first and the board restarted once (13/12/2026).
    xTaskCreate(attach_task, "attach", 8192, nullptr, 4, nullptr);
#endif
}

// On the TV: the bottom line of the SAROO's menu says where the Link is (fw-link: tv, at most 40 characters).
static void tell_tv() {
    static uint32_t next;
    if (!cart_ready || millis() < next || menu_link_there()) return;  // the SAROO Link's menu shows it on its own
    next = millis() + 5000;
    String text = tv_wanted.length() ? tv_wanted : setup_ap ? String("SAROO Link: join Wi-Fi \"SAROO Link\"") : "SAROO Link  http://" + WiFi.localIP().toString();
    if (text == tv_told || !cart_take(0)) return;
    if (cart_cmd("tv " + text)) tv_told = text;
    cart_give();
}

static void mqtt_turn() {
    static uint32_t next;
    if ((int32_t)(millis() - next) < 0) return;
    next = millis() + 500;
    if (mqtt_tv_requested(tv_wanted)) tv_wanted.replace("\n", " ");  // one line: the monitor's command ends at the line
    if (mqtt_restart_requested()) {
        restart("mqtt: restart asked for");
    }
    mqtt_loop(link_state());
}

void loop() {
    web.handleClient();
    ArduinoOTA.handle();
    tell_tv();
    mqtt_turn();
    if (gone) {
        restart("usb: the SAROO went away");
    }
    delay(2);
}
