// The mailbox between the SAROO Link's menu (menu/src/link_menu.c, on the Saturn) and the Link
// (firmware/src/menu_link.cpp, on the ESP32, through the SAROO's monitor: dump/load of the SDRAM).
// Saturn 0x02F40000 (read through the cache: 0x22F40000), MCU 0x61F40000, 40 KB (the soft UART is at 0x02F60000). Every number big-endian, as the
// Saturn has it; the Link writes them with put32. Plain C, the same file on both sides.
#pragma once
#ifdef LINK_MENU  // the Saturn's build has no C library
typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
#else
#include <stdint.h>
#endif

#define MAIL_SS 0x22F40000u   // the Saturn's view, cache-through
#define MAIL_MCU 0x61F40000u  // the SAROO's MCU's (the Link's dump/load)
#define MAIL_MAGIC 0x534C4D4Eu  // "SLMN": the menu is there

// The menu asks (req_seq goes up by one per request), the Link answers (ack_seq = req_seq when done).
enum { REQ_NONE, REQ_WIFI_SCAN, REQ_WIFI_JOIN, REQ_RA_LOGIN, REQ_RA_LOGOUT, REQ_SAVES, REQ_LANG, REQ_DRIVE, REQ_SET, REQ_GAME, REQ_UPDATE, REQ_PLAYED, REQ_CHEATS, REQ_ABOUT, REQ_DISCORD };  // req_arg: the SAROO's lang_id; REQ_DRIVE: req_text[0] connect|disconnect|sync; REQ_DISCORD: connect|disconnect
// REQ_SET: req_text[0] one of SET_KEYS, req_text[1] its new value (a number)
// REQ_GAME: req_text[0] the game's place in the SAROO's list (IMGINFO, decimal), req_text[1] "" (tell), "exmem=<0|1|2>", "cover=0"
// (taken away), "fav=<0|1>" or "remove"; the answer in game
// REQ_PLAYED: the games played, into played (favourites first, then the last started)
// REQ_CHEATS: req_text[0] the game's place, req_text[1] "" (its cheats), "flip=<n>" (one on or off), "find" (lists
// people made, by the game's name: libretro-database's) or "take=<n>" (the found list n, added, all off); in cheats
// REQ_ABOUT: req_text[0] the game's place; what the game is (Wikipedia's summary) into about
// REQ_UPDATE (the Link's own firmware): req_text[0] "check" (ack_result 2: a newer one is out), "install", or "auto"
// (by itself or not: the other way)
// The Link asks (cmd_seq), the menu answers (cmd_done = cmd_seq).
enum { CMD_NONE, CMD_LAUNCH };  // cmd_arg: the game's place in the SAROO's list (IMGINFO)
// What the menu shows, for the Link to know what to keep fresh.
enum { SCREEN_MENU, SCREEN_WIFI, SCREEN_RA, SCREEN_SAVES };
enum { FLAG_WIFI = 1, FLAG_RA = 2, FLAG_AP = 4 };
enum { UPDATE_AUTO = 1, UPDATE_NEWER = 2 };  // update: installs by itself; latest is newer than version
enum { DRIVE_OFF, DRIVE_ASKING, DRIVE_CODE, DRIVE_ON, DRIVE_ERROR };  // drive.cpp's states
enum { DISCORD_OFF, DISCORD_ASKING, DISCORD_CODE, DISCORD_ON, DISCORD_ERROR };  // discord.cpp's
// The card's settings on the Settings tab, as card[] holds them. music, background: 0 none on the card, 1 on, 2
// put aside (the file renamed *.off, so the SAROO does not find it). link_theme: ui.h's theme, a key of saroocfg.txt
// that the SAROO itself does not know.
#define SET_KEYS {"sort_mode", "auto_update", "music", "background", "link_theme"}
enum { SET_SORT, SET_UPDATE, SET_MUSIC, SET_BACKGROUND, SET_THEME, SETS };
enum { MAIL_NETS = 8, MAIL_SAVES = 8, MAIL_GAMES = 2048, MAIL_QR = 2044, MAIL_TR = 0x4000, MAIL_PLAYED = 10, MAIL_CHEATS = 24, MAIL_ABOUT = 0xF00 };
enum { CHEATS_NONE, CHEATS_LIST, CHEATS_FOUND };  // cheats.state: none kept, the game's list, lists found to pick from
enum { ABOUT_ASKING, ABOUT_FOUND, ABOUT_NONE, ABOUT_OFFLINE };

struct mail_net { char ssid[33]; uint8_t level, lock, pad; };              // level 0..4
struct mail_save { char name[12], when[12]; uint32_t blocks; };
struct mail_qr { uint32_t n; uint8_t m[MAIL_QR]; };                         // n*n modules, 1 = dark
// last: when the newest copy went up ("dd/mm HH:MM UTC"); busy: "sending", "listing", "restoring" or ""
// A game of the list, for its Options screen. exmem: 0 none, 1 the 1 MB cartridge, 2 the 4 MB one; cover: 1 it has
// one in cover.bin.
// fav: a favourite; secs: time played; last: when it last started ("" never, as the TV's language writes a date);
// cheats: how many it has kept, on: how many of them are on.
struct mail_game { uint32_t index, known, exmem, cover; char folder[64], gid[20]; uint32_t fav, secs, cheats, on; char last[16]; uint32_t unlocked, total; };  // unlocked, total: its achievements, 0 0 not known
struct mail_played { uint32_t index, fav, secs; char name[48], last[16]; };  // index: its place in the SAROO's list
struct mail_cheat { char name[44]; uint32_t on; };
struct mail_drive { uint32_t state, copies; char code[16], account[48], last[20], busy[12], error[48]; uint32_t saves; };  // saves: in the Link's copy of the card's save file
struct mail_discord { uint32_t state; char code[16], account[48], error[64]; };  // account: the owner's name on Discord

struct mail {
	// 0x000 the menu's
	uint32_t magic, frames, screen, req_seq, req, req_arg;
	char req_text[2][64];
	uint32_t cmd_done, lang;  // lang: the SAROO's lang_id on the TV now (the Link sends that language's texts)
	uint8_t pad0[0x100 - 0xA0];
	// 0x100 the Link's
	uint32_t beat, ack_seq, ack_result, cmd_seq, cmd, cmd_arg;
	char ack_text[160];
	uint8_t pad1[0x200 - 0x1B8];
	// 0x200 the Link's state
	uint32_t flags, rssi, ra_points, ra_games, games_total;
	char version[16], ssid[36], ip[16], clock[8], ra_user[32], latest[16];  // latest: the newest release, "" if not known
	uint32_t update;
	// 0x294 the time, for the console's clock (SMPC SETTIME's seven bytes: year in BCD as two, weekday << 4 | month,
	// day, hour, minute, second in BCD) and now_ok = 1 once the Link knows it. Outside the sum that redraws.
	uint8_t now[7], now_ok;
	uint8_t pad2[0x400 - 0x29C];
	// 0x400 networks found by the last scan
	uint32_t nnets;
	struct mail_net nets[MAIL_NETS];
	uint8_t pad3[0x800 - 0x524];
	// 0x800 per game of the SAROO's list: 0 not known yet, 1 none on RetroAchievements, 2 + n: n achievements
	uint16_t games[MAIL_GAMES];
	// 0x1800 the web page's address, 0x2000 the RetroAchievements profile's, as QR codes
	struct mail_qr web, profile;
	// 0x2800 the card's saves, newest first
	uint32_t nsaves, save_bytes;
	struct mail_save saves[MAIL_SAVES];
	uint8_t pad4[0x2A00 - 0x28E8];
	// 0x2A00 the copies of the saves in Google Drive, and the sign-in page's address as a QR code
	struct mail_drive drive;
	uint8_t pad5[0x2B00 - 0x2A9C];
	// 0x2B00 Discord, where the Saturn's game shows on its owner's profile; its QR is at 0x3800
	struct mail_discord discord;
	uint8_t pad5b[0x2C00 - 0x2B00 - sizeof(struct mail_discord)];
	struct mail_qr drive_qr;
	// 0x3400 the card's settings (SET_*), and whether the Link has read them (0: not yet)
	uint32_t card_known, card[SETS];
	uint8_t pad6[0x3480 - 0x3404 - 4 * SETS];
	// 0x3480 the game of REQ_GAME
	struct mail_game game;
	uint8_t pad7[0x3800 - 0x3480 - sizeof(struct mail_game)];
	// 0x3800 Discord's page with the code in it, as a QR code, while the code waits to be typed
	struct mail_qr discord_qr;
	// 0x4000 the Link's own texts in the language of lang (ui.h: ui_tr), when it is not English or Portuguese
	uint8_t tr[MAIL_TR];
	// 0x8000 per game of the SAROO's list, a favourite: bit (i & 7) of fav[i / 8]
	uint8_t fav[MAIL_GAMES / 8];
	uint8_t pad8[0x8200 - 0x8100];
	// 0x8200 REQ_PLAYED's answer
	uint32_t nplayed;
	struct mail_played played[MAIL_PLAYED];
	uint8_t pad9[0x8800 - 0x8204 - MAIL_PLAYED * sizeof(struct mail_played)];
	// 0x8800 REQ_CHEATS' answer: the game (its place), CHEATS_*, the names
	uint32_t cheats_index, cheats_state, ncheats;
	struct mail_cheat cheats[MAIL_CHEATS];
	uint8_t pad10[0x9000 - 0x880C - MAIL_CHEATS * sizeof(struct mail_cheat)];
	// 0x9000 REQ_ABOUT's answer: the game (its place), ABOUT_*, the page's title and its first lines
	uint32_t about_index, about_state;
	char about_title[64], about_text[MAIL_ABOUT];
	uint8_t pad11[0xA000 - 0x9048 - MAIL_ABOUT];
};

#define MAIL_OFF(field) ((uint32_t)__builtin_offsetof(struct mail, field))
#ifdef __cplusplus
#define _Static_assert static_assert
#endif
_Static_assert(__builtin_offsetof(struct mail, beat) == 0x100, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, flags) == 0x200, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, nnets) == 0x400, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, games) == 0x800, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, web) == 0x1800, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, profile) == 0x2000, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, nsaves) == 0x2800, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, drive) == 0x2A00, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, drive_qr) == 0x2C00, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, discord) == 0x2B00, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, discord_qr) == 0x3800, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, card_known) == 0x3400, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, game) == 0x3480, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, tr) == 0x4000, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, lang) == 0x9C, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, fav) == 0x8000, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, nplayed) == 0x8200, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, cheats_index) == 0x8800, "mail layout");
_Static_assert(__builtin_offsetof(struct mail, about_index) == 0x9000, "mail layout");
_Static_assert(sizeof(struct mail) == 0xA000, "mail layout");
