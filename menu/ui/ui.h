// The SAROO menu's look: drawing on the menu's 8-bit layer (NBG0) in the SAROO Link kit.
// Plain C, no library: the same files build for the Saturn and, for the preview, on a computer.
#pragma once
#include "art.h"

#define UI_W 320
#define UI_H 240

extern unsigned char *ui_fb;  // UI_W wide, ui_pitch bytes from one row to the next
extern int ui_pitch;

void ui_rect(int x, int y, int w, int h, int c);
// A panel's frame as the page draws it: outline with the corners cut, a lit edge top and left, a shaded one.
void ui_frame(int x, int y, int w, int h, int fill, int hi, int lo, int deep);
void ui_plastic(int x, int y, int w, int h);  // the console's black plastic
void ui_screen(int x, int y, int w, int h);   // a dark screen sunk into it
void ui_key(int x, int y, int w, int h, int down);
// The backdrop, blue to black through violet; transparent when ui_sky_clear (the card's own background shows).
void ui_sky(void);
void ui_sky_rows(int y0, int y1);
extern int ui_sky_clear;
// The Link's own texts are written in English and in Portuguese; the other languages of the SAROO come from the
// Link, as a table (menu/tr/build.py makes them: "LTR1", the lang_id, a count, then pairs of a hash and an offset
// sorted by hash, then the texts; all big-endian). ui_tr gives the text for ui_lang, the SAROO's lang_id: English
// while there is no table for it.
extern int ui_lang;
extern const unsigned char *ui_tr_table;
#define UI_TR_MAX 0x4000
const char *ui_tr(const char *en, const char *pt);
// The themes: the palette (UI_PALETTE_N colours, as the menu's CRAM wants them) of theme n, 0 the menu's own.
#define UI_THEMES 13
void ui_theme(int n, unsigned int *out);
const char *ui_theme_name(int n);
void ui_sprite(int id, int x, int y);
// Text in Jersey 10, UTF-8. Returns the x after it. y is the top of a FONT_H line.
int ui_text(int x, int y, const char *s, int c);
int ui_text_w(const char *s);
// A code point Jersey 10 does not have: draws it (when draw) and returns its advance. The menu's own version uses
// the SAROO's fonts; the preview's draws a box.
int ui_wide(int x, int y, int ucs, int c, int draw);
// Text cut to fit max_w, ending in "..." when it does not.
int ui_text_fit(int x, int y, const char *s, int c, int max_w);
void ui_text_right(int right, int y, const char *s, int c);
// Text in lines at most w wide, broken at spaces (inside a word too long for a line, and in Chinese and Japanese,
// which have none, anywhere) and at newlines: lines skip to skip + rows - 1 drawn, lh apart. Returns how many in all.
int ui_wrap(int x, int y, int w, int lh, const char *s, int c, int skip, int rows);
void ui_qr(int x, int y, const unsigned char *m, int n, int scale);  // m: n*n, 1 = dark

// What the screens show. The menu fills it from its own menus and from the Link.
#define UI_ROWS 8
enum { UI_LIST, UI_GAMES, UI_LINK, UI_WIFI, UI_RA, UI_SAVES, UI_KEYBOARD, UI_SETTINGS, UI_DRIVE, UI_GAME, UI_PLAYED, UI_CHEATS, UI_ABOUT, UI_SHEET, UI_DISCORD, UI_SCREENS };
enum { H_A = 1, H_B, H_C, H_KEY };  // a footer hint: one of the pad's buttons, or a key with its name (START, L/R)
struct ui_hint { int button; const char *key, *text; };
struct ui_net { const char *ssid; int level; int lock; };
struct ui_save { const char *name; int blocks; const char *when; };
struct ui_played { const char *name, *last; int secs, fav; };
struct ui_cheat { const char *name; int on; };
#define UI_PLAYED_N 10
#define UI_CHEATS_N 24
struct ui_state {
	int link;                 // the Link answers in the mailbox
	const char *version, *ssid, *ip, *clock, *ra_user;
	int rssi, ra_points, ra_games, games_total;
	// lists (the SAROO's menus, the games)
	const char *title, *right, *note; int icon;  // note: a small line at the panel's foot (the versions)
	const char *items[UI_ROWS]; int marks[UI_ROWS], stars[UI_ROWS]; int n, cur;  // marks: 0 none, 1 disc, 2 trophy; stars: a favourite
	const char *serial; int achievements; int cover;  // the selected game; cover: the MCU sent its picture
	struct ui_net nets[8]; int nnets;
	const char *field_label, *field; int key_row, key_col, shift;
	struct ui_save saves[8]; int nsaves, save_bytes;
	const unsigned char *qr; int qr_n;
	struct ui_hint hints[4]; const char *status;  // the footer; status (when there is one) takes its place
	const char *lang_name;    // the SAROO's language, in itself
	const char *latest;       // the Link's newest release
	int update;               // 1: a newer one is installed by itself, 2: latest is newer than version
	// Google Drive: state as link_mail.h's DRIVE_*; code while one waits to be typed (the QR is the page's)
	int game_known, game_exmem, game_cover; const char *game_name, *game_gid;  // UI_GAME: one game's options
	int game_fav, game_secs, game_cheats, game_on, game_unlocked, game_total; const char *game_last;   // time played, last start ("" never), cheats kept, on
	int top;  // the first row on the screen of a list longer than it (UI_PLAYED, UI_CHEATS), the first line (UI_ABOUT)
	struct ui_played played[UI_PLAYED_N]; int nplayed;
	struct ui_cheat cheats[UI_CHEATS_N]; int ncheats, cheats_state;  // link_mail.h's CHEATS_*
	int media; const char *sheet_pos, *about_source;  // a game's sheet: 1 its cover or 2 its video in the box, "3/36", ScreenScraper or not
	int about_state; const char *about_title, *about_text;            // link_mail.h's ABOUT_*
	int card_known, card[8];  // the card's settings (link_mail.h: SET_*); known: the Link has read them
	const char *theme_name;
	int drive_state, drive_copies, drive_saves; const char *drive_code, *drive_account, *drive_last, *drive_busy, *drive_error;
	int discord_state; const char *discord_code, *discord_account, *discord_error;  // Discord: link_mail.h's DISCORD_*, as the Drive's
};

void ui_draw(int screen, const struct ui_state *st);       // the whole screen
void ui_draw_rows(int screen, const struct ui_state *st);  // only what moves with the cursor
void ui_draw_footer(const struct ui_state *st);
void ui_draw_header(const struct ui_state *st);
// The keyboard: its keys, for the menu to type them.
extern const char *const ui_keys[2][4];
#define UI_KEY_COLS 10
#define UI_KEY_ROWS 5  // four of characters and one of Shift, Space, Delete, OK
// Where the cover goes (the MCU draws it on the layer below; this layer leaves the place transparent).
#define UI_COVER_X 180  // the MCU's covers are 128 wide (taller ones are cut at 128)
#define UI_COVER_Y 70
#define UI_COVER_W 128
#define UI_COVER_H 128
