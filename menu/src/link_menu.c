// The SAROO Link's menu, built into the SAROO's own (tpunix/SAROO Firm_Saturn, fetched and patched by
// menu/Makefile; none of its code is kept here). What it adds:
//   - the SAROO's lists (main menu, categories, games) drawn in the Link's look (menu/ui), with the game's cover
//     and its RetroAchievements beside the list;
//   - the Link's screens behind START: status and a QR of the web page, Wi-Fi (scan, password on the TV),
//     RetroAchievements (login on the TV, logout), the card's saves (copied to the Link);
//   - what the Link used to patch into ssfirm v0.9 behind its back, done here instead: the agent at game start
//     (RetroAchievements, pop-ups), the Link's buttons and reset in the menu (control.S's place), a game started
//     by name from the web page.
// The Link talks to it through the mailbox in link_mail.h.
#include "main.h"
#include "vdp2.h"
#include "smpc.h"
#include "ui.h"
#include "link_mail.h"
#include "agent_blob.h"
#include "control_blob.h"

extern MENU_DESC main_menu, sel_menu, category_menu;
extern int sel_mode, page, total_page;
extern int CHEAT_ADDRES;
void RUN_CHEAT(void);
void CHEAT_patch(void);
void patch_game(char *id);
u8 *find_font(int ucs);
int pad_read_raw(void);
int bios_cd_cmd(int type);
void lang_next(void);
extern char *menu_str[], *update_str;
extern int menu_str_nr, update_index;

// The SAROO's languages, in its lang_id order (language.c's lang_list), each named in itself.
static const char *const lang_names[] = {"简体中文", "English", "Português (Brasil)", "日本語", "Français", "Русский", "繁體中文",
                                         "Deutsch", "Español", "Italiano", "Polski", "Svenska", "Ελληνικά", "Română"};
#define LANGS ((int)(sizeof lang_names / sizeof *lang_names))

static struct mail *const mb = (struct mail *)MAIL_SS;
#define RD(f) (*(volatile uint32_t *)&mb->f)
#define WR(f, v) (*(volatile uint32_t *)&mb->f = (v))

// ss-agent's blocks, at the addresses the Link's tools know them by (read through the cache: | 0x20000000)
#define AGENT 0x02F00000
#define AGENT_ENABLED (*(volatile u32 *)0x22F0041C)
#define CONTROL ((volatile u32 *)0x22F20000)
#define BUTTONS CONTROL[0x100 / 4]
#define VCALLS CONTROL[0x104 / 4]

static struct ui_state st;
_Static_assert(SETS <= sizeof st.card / sizeof *st.card, "ui_state.card holds every setting");
static int screen = -1;     // on the TV: UI_LIST or UI_GAMES (a menu), or one of the Link's screens
static MENU_DESC *shown;    // the menu on the TV
static int first;           // the menu's first row on the TV (a list longer than the screen)
static char title[64], status[160], ack[160];  // a text in Cyrillic or in kanji takes two or three bytes a letter
static int inited, agent_ok, alive;
static u32 last_beat, quiet = 1000, every, last_sum, pending, pending_for;
static int saved_lang, built_lang;  // the lang_id on the card, the one main_menu's texts are in
static int theme, saved_theme, theme_known;  // ui.h's theme on the TV, the one on the card, and whether that was read
static int applying = -1, apply_to;  // the card's setting (SET_*) asked of the Link, to count at once when it is done
static int picture_off;              // the card's picture was put aside since power on: the SAROO may still hold it
static u32 last_tr;
static int texts, lang_wait;         // texts: the language of the Link's texts changed, every screen is to be drawn again
static u16 layers = 0x0003;          // BGON as gif_timer left it (the register does not read back)

#define T(en, pt) ((char *)ui_tr(en, pt))  // the SAROO's snprintf takes its text without const

static void copy(char *d, const char *s, int n)
{
	while (--n > 0 && *s) *d++ = *s++;
	*d = 0;
}

static int len(const char *s)
{
	int n = 0;
	while (s[n]) n++;
	return n;
}

// ---------------------------------------------------------------- the Saturn side of the Link

// ss-agent's blob was made for ssfirm v0.9's addresses: those four literals become this menu's.
static int put_agent(void)
{
	static const u32 v09[4] = {0x020073cc, 0x020065d8, 0x0201731c, 0x020065c4};
	const u32 ours[4] = {(u32)patch_game, (u32)CHEAT_patch, (u32)&CHEAT_ADDRES, (u32)RUN_CHEAT + 0x1c};
	volatile u32 *dst = (volatile u32 *)(AGENT | 0x20000000);
	int hits = 0;
	for (unsigned i = 0; i < sizeof agent_blob; i += 4) {
		u32 w = agent_blob[i] << 24 | agent_blob[i + 1] << 16 | agent_blob[i + 2] << 8 | agent_blob[i + 3];
		for (int k = 0; k < 4; k++)
			if (w == v09[k]) w = ours[k], hits++;
		dst[i / 4] = w;
	}
	dst[0x1000 / 4] = dst[0x1004 / 4] = 0;  // the watch list: empty
	AGENT_ENABLED = 0;
	// The agent finds its way back by RUN_CHEAT's frame: pr pushed first, the call to it at +0x18 (built the
	// same as v0.9's by this compiler; menu/Makefile checks it too).
	const u16 *rc = (const u16 *)RUN_CHEAT;
	return hits == 4 && rc[0] == 0x4f22 && (rc[0x18 / 2] & 0xf0ff) == 0x400b;
}

static void set_theme(int n)
{
	unsigned int pal[UI_PALETTE_N];
	volatile u32 *cram = (volatile u32 *)VDP2_CRAM;
	ui_theme(n, pal);
	for (int i = 0; i < UI_PALETTE_N; i++) cram[i] = pal[i];
	theme = n;
	st.theme_name = ui_theme_name(n);
}

static void link_init(void)
{
	set_theme(0);
	ui_fb = (u8 *)VDP2_VRAM;
	ui_pitch = 512;
	if (RD(magic) != MAIL_MAGIC) memset(mb, 0, sizeof *mb);  // power on: whatever the SDRAM held
	last_beat = RD(beat);  // the Link's last beat before this boot is no sign of it: only a new one is (tick)
	WR(frames, 0);
	WR(cmd_done, RD(cmd_seq));  // nothing asked before this boot is done now
	WR(screen, SCREEN_MENU);
	WR(lang, lang_id);  // before the magic: the Link sends this language's texts as soon as it sees the menu
	ui_tr_table = mb->tr;
	WR(magic, MAIL_MAGIC);
	for (unsigned i = 0; i < sizeof control_blob; i += 4)
		CONTROL[i / 4] = control_blob[i] << 24 | control_blob[i + 1] << 16 | control_blob[i + 2] << 8 | control_blob[i + 3];
	for (int i = 0x100; i < 0x140; i += 4) CONTROL[i / 4] = 0;
	agent_ok = put_agent();
	saved_lang = built_lang = ui_lang = lang_id;  // the SAROO read it from the card at power on
	inited = 1;
}

// The console's clock from the Link's (NTP), once per power on: SMPC SETTIME. Only between two readings of the
// pad: pad_read_raw has the SMPC busy with INTBACK from VBlank in until a reading comes back, and it starts the
// next one at the next VBlank in. Out of VBlank after a reading, the SMPC is ours.
static int clock_set, pad_got;

static void set_clock(void)
{
	volatile u8 *n = (volatile u8 *)mb->now;
	u8 t[7];
	for (int i = 0; i < 7; i++) t[i] = n[i];
	while (SF & 1);
	SF = 1;
	IREG0 = t[0], IREG1 = t[1], IREG2 = t[2], IREG3 = t[3], IREG4 = t[4], IREG5 = t[5], IREG6 = t[6];
	COMREG = 0x16;  // SETTIME
	while (SF & 1);
	clock_set = 1;
}

// The SAROO's pad, and the Link's buttons on top (control.S's vpad, the same words): bit 31 resets.
int pad_read(void)
{
	if (inited && alive && pad_got && !clock_set && mb->now_ok == 1 && !(TVSTAT & 0x0008)) set_clock();
	int bits = pad_read_raw();
	if (!inited) return bits;
	VCALLS = VCALLS + 1;  // the Link sees the menu alive
	if (bits == -1) return -1;
	pad_got = 1;
	u32 b = BUTTONS;
	if (b & 0x80000000) {
		BUTTONS = 0;
		while (SF & 1);
		SF = 1;
		COMREG = 0x0d;  // SYSRES: as the console's reset button
		while (1);
	}
	return bits | (b & 0xffff);
}

// read_1st's call: the agent when it is in place (it calls patch_game itself and adds its hook).
void link_patch_game(char *id)
{
	if (!inited || !agent_ok) {
		patch_game(id);
		return;
	}
	AGENT_ENABLED = alive;           // no Link: the agent is exactly the stock call
	*(volatile u8 *)0xfffffe92 |= 0x10;  // CCR: purge the cache, the agent was written behind it
	((void (*)(char *))AGENT)(id);
}

// The MCU's cover, into the box beside the list (gif_timer, main.c). Covers are 128 wide; taller ones are cut.
void link_cover(int flag, int *w, int *h, int *x, int *y)
{
	int clear = flag < 3 && !picture_off;  // the card's background picture is in the layer: our backdrop makes way for it
	layers = flag == 3 ? 0x0203 : 0x0003;
	if (clear != ui_sky_clear) {
		ui_sky_clear = clear;
		if (shown) ui_draw(screen, &st);
	}
	if (clear) {
		CCRNA = 0x1300;  // the picture at 12/32 (the SAROO's own menu: 24/32): the header's and the footer's texts sit right on it
		return;
	}
	if (*h > UI_COVER_H) *h = UI_COVER_H;
	*x = UI_COVER_X + (UI_COVER_W - *w) / 2;
	*y = UI_COVER_Y + (UI_COVER_H - *h) / 2;
	int cover = flag == 3;
	if (cover != st.cover) {
		st.cover = cover;
		if (screen == UI_GAMES) ui_draw_rows(UI_GAMES, &st);
	}
}

static void cover_below(void)  // the cover's layer back under ours (cover_top in main.c puts it over)
{
	vdp2_win0(-1, 0, 0, 0, 0, 0);
	PRINA = 0x0707;
}

static void launch(int index)
{
	char b[120];
	copy(status, T("Starting the game...", "Iniciando o jogo..."), sizeof status);
	st.status = status;
	if (screen >= 0) ui_draw_footer(&st);
	SS_ARG = index;
	SS_CMD = SSCMD_LOADDISC;
	while (SS_CMD);
	int r = SS_ARG;
	if (!r) r = bios_cd_cmd(0);  // returns only when the game did not start
	snprintf(b, sizeof b, T("Could not start it (%d)", "Não iniciou (%d)"), r);
	copy(status, b, sizeof status);
	if (screen >= 0) ui_draw_footer(&st);
}

// ---------------------------------------------------------------- the mailbox

static int vblank(void)
{
	static int was;
	int now = TVSTAT & 8, edge = now && !was;
	was = now;
	return edge;
}

// A game of the SAROO's list marked a favourite (the Link's stars, link_mail.h: fav).
static int fav(int index) { return index < MAIL_GAMES && alive && (((volatile u8 *)mb->fav)[index / 8] >> (index & 7) & 1); }

static int bars(int rssi) { return rssi > -60 ? 4 : rssi > -70 ? 3 : 2; }

static void fill_link(void)
{
	st.link = alive;
	st.lang_name = lang_id < LANGS ? lang_names[lang_id] : "?";
	st.version = st.ssid = st.ip = st.clock = st.ra_user = 0;
	if (!alive) return;
	mb->version[15] = mb->ssid[35] = mb->ip[15] = mb->clock[7] = mb->ra_user[31] = 0;
	u32 f = RD(flags);
	st.version = mb->version;
	if (f & FLAG_WIFI) st.ssid = mb->ssid;
	if (mb->ip[0]) st.ip = mb->ip;
	if (mb->clock[0]) st.clock = mb->clock;
	if (f & FLAG_RA) st.ra_user = mb->ra_user;
	st.rssi = (int)RD(rssi);
	st.ra_points = RD(ra_points);
	st.ra_games = RD(ra_games);
	st.games_total = RD(games_total);
	mb->latest[15] = 0;
	st.latest = mb->latest;
	st.update = RD(update);
}

// Once a frame: the menu alive for the Link, the Link alive for the menu, its commands. Every half second: true
// when what the screens show of the Link changed.
static int tick(void)
{
	WR(frames, RD(frames) + 1);
	u32 b = RD(beat);
	if (b != last_beat) last_beat = b, quiet = 0;
	else if (quiet < 1000) quiet++;
	alive = quiet < 600;  // the Link looks every quarter second, and beats while it works on a request: 10 s, gone
	// The language of the texts: the SAROO's, once the Link has sent that language's (it is told which here). Until
	// then the one before stays on the screen, so a change in Settings is one redraw, not English in between.
	WR(lang, lang_id);
	ui_tr_table = mb->tr;
	u32 tr = *(volatile u32 *)(mb->tr + 4);
	if (tr != last_tr) last_tr = tr, texts = 1;
	if (ui_lang != lang_id && (lang_id == 1 || lang_id == 2 || tr == (u32)lang_id || !alive || ++lang_wait > 90))
		ui_lang = lang_id, lang_wait = 0, texts = 1;
	u32 seq = RD(cmd_seq);
	if (seq != RD(cmd_done)) {
		u32 cmd = RD(cmd), arg = RD(cmd_arg);
		WR(cmd_done, seq);
		if (cmd == CMD_LAUNCH && arg < MAIL_GAMES) launch(arg);
	}
	if (pending && RD(ack_seq) == pending) {
		pending = 0;
		mb->ack_text[sizeof mb->ack_text - 1] = 0;
		copy(ack, mb->ack_text, sizeof ack);
		st.status = ack[0] ? ack : 0;
		return 2;
	}
	if (pending && ++pending_for > 60 * 30) {
		pending = 0;
		st.status = (char *)T("The Link did not answer.", "O Link não respondeu.");
		return 2;
	}
	if (++every < 30) return 0;
	every = 0;
	fill_link();
	if (!theme_known && alive && RD(card_known)) {  // the theme chosen before this power on
		theme_known = 1;
		saved_theme = RD(card[SET_THEME]) < UI_THEMES ? RD(card[SET_THEME]) : 0;
		if (saved_theme != theme) set_theme(saved_theme);
	}
	u32 sum = alive + bars(st.rssi) * 7, *p = (u32 *)&mb->flags;
	for (int i = 0; i < 0x94 / 4; i++)
		if (i != 1) sum = sum * 31 + p[i];  // all but the signal (it moves all the time; its bars count)
	for (u32 *q = (u32 *)&mb->drive; q < (u32 *)(&mb->drive + 1); q++) sum = sum * 31 + *q;
	for (u32 *q = (u32 *)&mb->discord; q < (u32 *)(&mb->discord + 1); q++) sum = sum * 31 + *q;
	for (int i = 0; i <= SETS; i++) sum = sum * 31 + (&mb->card_known)[i];
	if (screen == UI_GAMES)
		for (int i = 0; i < st.n; i++) sum = sum * 31 + mb->games[page * PAGE_ITEMS + first + i] + fav(page * PAGE_ITEMS + first + i) * 7;
	if (sum == last_sum) return 0;
	last_sum = sum;
	return 1;
}

static void ask(int req, const char *a, const char *b, const char *say)
{
	if (!alive) {
		st.status = (char *)T("The Link is not answering.", "O Link não está respondendo.");
		return;
	}
	copy(mb->req_text[0], a ? a : "", 64);
	copy(mb->req_text[1], b ? b : "", 64);
	WR(req, req);
	WR(req_arg, lang_id);
	pending = RD(req_seq) + 1;
	if (!pending) pending = 1;
	pending_for = 0;
	WR(req_seq, pending);  // last: the Link reads the rest when this moves
	copy(status, say, sizeof status);
	st.status = status;
}

// ---------------------------------------------------------------- the SAROO's menus, drawn

static int mark(int index, int *achievements)
{
	int v = index < MAIL_GAMES && alive ? mb->games[index] : 0;
	if (achievements) *achievements = v >= 2 ? v - 2 : 0;
	return v >= 2 ? 2 : v;  // 2 trophy, 1 disc: not on RetroAchievements
}

static void hint(int i, int button, const char *key, const char *en, const char *pt)
{
	st.hints[i].button = button;
	st.hints[i].key = key;
	st.hints[i].text = T(en, pt);
}

static void fill_menu(MENU_DESC *m)
{
	int games = screen == UI_GAMES;
	// "Select game(1/4)": the page goes to the right
	copy(title, m->title, sizeof title);
	st.title = title;
	st.right = 0;
	for (int i = len(title) - 1; i > 0; i--)
		if (title[i] == '(' && title[len(title) - 1] == ')') {
			title[len(title) - 1] = title[i] = 0;
			st.right = title + i + 1;
			break;
		}
	st.note = m == &main_menu ? m->version : 0;
	st.icon = games ? S_DISC : m == &main_menu ? S_CART : S_SYSTEM;
	if (m->current < first) first = m->current;
	if (m->current >= first + UI_ROWS) first = m->current - UI_ROWS + 1;
	st.n = m->num - first < UI_ROWS ? m->num - first : UI_ROWS;
	st.cur = m->current - first;
	for (int i = 0; i < st.n; i++) {
		const char *item = m->items[first + i];
		if (m == &sel_menu) {  // "12: Name": the number goes
			const char *p = item;
			while (*p == ' ' || (*p >= '0' && *p <= '9')) p++;
			if (p[0] == ':' && p[1] == ' ') item = p + 2;
		}
		st.items[i] = item;
		st.marks[i] = games ? mark(page * PAGE_ITEMS + first + i, 0) : 0;
		st.stars[i] = games && fav(page * PAGE_ITEMS + first + i);
	}
	st.achievements = 0;
	st.serial = 0;
	if (games && st.n) mark(page * PAGE_ITEMS + m->current, &st.achievements);
	for (int i = 0; i < 4; i++) st.hints[i].button = 0;
	if (m == &main_menu) {
		hint(0, H_A, 0, "Enter", "Entrar");
		hint(1, H_KEY, "START", "Settings", "Ajustes");
	} else if (games) {
		hint(0, H_A, 0, "Open", "Abrir");  // its sheet (game_sheet), where A plays
		hint(1, H_C, 0, "Back", "Voltar");
		hint(2, H_KEY, "L R", "Page", "Página");
		hint(3, H_KEY, "X", "Options", "Opções");  // START still opens the Link
	} else {
		hint(0, H_A, 0, "Open", "Abrir");
		hint(1, H_C, 0, "Back", "Voltar");
		hint(2, H_KEY, "START", "Settings", "Ajustes");
	}
}

// main_menu's texts in the language now in use (menu_init made them in the one before).
static void retranslate(void)
{
	if (built_lang == lang_id) return;
	built_lang = lang_id;
	copy(main_menu.title, TT((char *)"SAROO Boot Menu"), sizeof main_menu.title);
	for (int i = 0; i < menu_str_nr; i++) copy(main_menu.items[i], TT(menu_str[i]), sizeof main_menu.items[i]);
	if (main_menu.num > menu_str_nr) copy(main_menu.items[update_index], TT(update_str), sizeof main_menu.items[0]);
}

// A language chosen in Settings goes to the card, for the next power on.
static int save_lang(void)
{
	if (lang_id == saved_lang || !alive || pending) return 0;
	saved_lang = lang_id;
	ask(REQ_LANG, 0, 0, T("Saving the language...", "Salvando o idioma..."));
	return 1;
}

// So does a theme, once the pad rests on one.
static int save_theme(void)
{
	static const char *const keys[] = SET_KEYS;
	static char v[4];
	if (theme == saved_theme || !theme_known || !alive || pending) return 0;
	saved_theme = theme;
	snprintf(v, sizeof v, "%d", theme);
	ask(REQ_SET, keys[SET_THEME], v, T("Saving the theme...", "Salvando o tema..."));
	return 1;
}

// A setting of the card's that the Link has just changed counts at once: the SAROO reads the card's music and
// picture only when told to. True: the backdrop changed, the whole screen is to be drawn again.
static int apply(void)
{
	int set = applying;
	applying = -1;
	if (set < 0 || (int)RD(card[set]) != apply_to) return 0;
	if (set == SET_MUSIC && apply_to == 1) {
		SS_ARG = 0, SS_CMD = SSCMD_STARTUP;  // as at power on and at every RESET: the music opened again and played
	} else if (set == SET_MUSIC) {
		CDCMD c = {0x11ff, 0xffff, 0, 0}, r;  // Seek to nowhere: a pause
		cdc_cmd(0, &c, &r, "pause");
	} else if (apply_to == 1) {
		picture_off = 0;
		SS_ARG = 0xc000, SS_CMD = SSCMD_SELECT;  // as when the list of games closes: the picture decoded again
	} else {
		picture_off = 1, ui_sky_clear = 0;
		return 1;
	}
	return 0;
}

void draw_menu_frame(MENU_DESC *m)
{
	if (!inited) link_init();
	if (m == &main_menu) retranslate();
	else built_lang = -1;  // main_menu is made again (menu_init) or retranslated when it comes back
	shown = m;
	screen = m == &sel_menu && sel_mode == 0 ? UI_GAMES : UI_LIST;
	if (screen != UI_GAMES) cover_below(), st.cover = 0;
	first = 0;
	st.status = 0;
	fill_link();
	fill_menu(m);
	ui_draw(screen, &st);
}

void menu_update(MENU_DESC *m, int new)
{
	if (new >= 0) m->current = new;
	if (m != shown || screen > UI_GAMES) {
		draw_menu_frame(m);
		return;
	}
	fill_menu(m);
	ui_draw_rows(screen, &st);
	if (st.status) {
		st.status = 0;
		ui_draw_footer(&st);
	}
}

void menu_status(MENU_DESC *m, char *s)
{
	if (s && s == m->version) return;  // drawn as the note
	if (!s && !st.status) return;
	if (s) copy(status, s, sizeof status);
	st.status = s ? status : 0;
	ui_draw_footer(&st);
}

// Called by menu_run whenever no key is down.
void menu_timer(MENU_DESC *m)
{
	if (!vblank()) return;
	int changed = tick();
	if (changed == 2 && applying >= 0) apply(), draw_menu_frame(m);  // asked in Settings, answered after it closed
	if (texts) texts = 0, draw_menu_frame(m);
	if (changed == 2 || save_lang() || save_theme()) ui_draw_footer(&st);
	if (changed == 1 && m == shown) {
		ui_draw_header(&st);
		if (screen == UI_GAMES) fill_menu(m), ui_draw_rows(screen, &st);
	}
}

// ---------------------------------------------------------------- the Link's screens

static const int down_to[UI_KEY_COLS] = {0, 0, 0, 1, 1, 1, 2, 2, 3, 3}, up_to[4] = {1, 4, 7, 9};

// Text typed on the TV. True: OK, out holds it. False: C, nothing changed.
static int keyboard(const char *label, char *out, int max, int secret)
{
	char text[64], seen[64];
	int n = 0;
	copy(text, out, sizeof text);
	n = len(text);
	if (max > (int)sizeof text) max = sizeof text;
	st.field_label = label;
	st.field = seen;
	st.key_row = 1, st.key_col = 0, st.shift = 0;
	for (int i = 0; i < 4; i++) st.hints[i].button = 0;
	hint(0, H_A, 0, "Type", "Digitar");
	hint(1, H_B, 0, "Delete", "Apagar");
	hint(2, H_C, 0, "Back", "Voltar");
	hint(3, H_KEY, "START", "OK", "OK");
	st.status = 0;
	for (int draw = 2;;) {
		if (draw) {
			for (int i = 0; i < n; i++) seen[i] = secret ? '*' : text[i];
			seen[n] = 0;
			if (draw == 2) screen = UI_KEYBOARD, ui_draw(UI_KEYBOARD, &st);
			else ui_draw_rows(UI_KEYBOARD, &st);
			draw = 0;
		}
		u32 c = conio_getc();
		if (!c) {
			if (vblank()) tick();
			continue;
		}
		int r = st.key_row, k = st.key_col;
		if (BUTTON_DOWN(c, PAD_UP)) {
			if (r == 4) k = up_to[k];
			r = r ? r - 1 : 4;
			if (r == 4) k = down_to[k];
		} else if (BUTTON_DOWN(c, PAD_DOWN)) {
			if (r == 4) k = up_to[k];
			r = r == 4 ? 0 : r + 1;
			if (r == 4) k = down_to[k];
		} else if (BUTTON_DOWN(c, PAD_LEFT)) {
			k = k ? k - 1 : (r == 4 ? 3 : UI_KEY_COLS - 1);
		} else if (BUTTON_DOWN(c, PAD_RIGHT)) {
			k = k < (r == 4 ? 3 : UI_KEY_COLS - 1) ? k + 1 : 0;
		} else if (BUTTON_DOWN(c, PAD_B)) {
			if (n) n--;
		} else if (BUTTON_DOWN(c, PAD_C)) {
			return 0;
		} else if (BUTTON_DOWN(c, PAD_START) || (BUTTON_DOWN(c, PAD_A) && r == 4 && k == 3)) {
			text[n] = 0;
			copy(out, text, max);
			return 1;
		} else if (BUTTON_DOWN(c, PAD_A)) {
			if (r < 4 && n < max - 1) text[n++] = ui_keys[st.shift][r][k];
			else if (r == 4 && k == 0) st.shift ^= 1;
			else if (r == 4 && k == 1 && n < max - 1) text[n++] = ' ';
			else if (r == 4 && k == 2 && n) n--;
		} else continue;
		st.key_row = r, st.key_col = k;
		draw = 1;
	}
}

enum { TAB_LINK, TAB_WIFI, TAB_RA, TAB_SAVES, TAB_DRIVE, TAB_DISCORD, TAB_SETTINGS, TABS };  // screens.c's tabs(), in its order
static const int tab_screen[TABS] = {UI_LINK, UI_WIFI, UI_RA, UI_SAVES, UI_DRIVE, UI_DISCORD, UI_SETTINGS};
static const int tab_mail[TABS] = {SCREEN_MENU, SCREEN_WIFI, SCREEN_RA, SCREEN_SAVES, SCREEN_MENU, SCREEN_MENU, SCREEN_MENU};

// The cursor of a list n long, rows of it on the screen from top: one step (dir), round at the ends.
static void step(int *cur, int *top, int n, int rows, int dir)
{
	if (!n) return;
	*cur = (*cur + n + dir) % n;
	if (*cur < *top) *top = *cur;
	if (*cur >= *top + rows) *top = *cur - rows + 1;
}

static void fill_tab(int tab)
{
	st.qr_n = 0;
	st.drive_state = alive ? (int)RD(drive.state) : DRIVE_OFF;
	int drive_on = st.drive_state == DRIVE_ON, drive_off = st.drive_state == DRIVE_OFF || st.drive_state == DRIVE_ERROR;
	st.discord_state = alive ? (int)RD(discord.state) : DISCORD_OFF;
	int discord_on = st.discord_state == DISCORD_ON, discord_off = st.discord_state == DISCORD_OFF || st.discord_state == DISCORD_ERROR;
	// Signed out of RetroAchievements, the Drive or Discord: the Link's page, where a phone does it. Then the profile,
	// Google's page, Discord's with the code in it.
	struct mail_qr *q = tab == TAB_LINK || (tab == TAB_RA && !st.ra_user) || (tab == TAB_DRIVE && drive_off) || (tab == TAB_DISCORD && discord_off) ? &mb->web
	                  : tab == TAB_RA ? &mb->profile : tab == TAB_DRIVE && (st.drive_state == DRIVE_CODE || drive_on) ? &mb->drive_qr
	                  : tab == TAB_DISCORD && st.discord_state == DISCORD_CODE ? &mb->discord_qr : 0;
	u32 qn = alive && q ? *(volatile u32 *)&q->n : 0;
	if (qn && qn * qn <= MAIL_QR) st.qr = q->m, st.qr_n = qn;
	st.nnets = alive ? RD(nnets) : 0;
	if (st.nnets > MAIL_NETS) st.nnets = MAIL_NETS;
	for (int i = 0; i < st.nnets; i++) {
		mb->nets[i].ssid[32] = 0;
		st.nets[i].ssid = mb->nets[i].ssid;
		st.nets[i].level = mb->nets[i].level > 4 ? 4 : mb->nets[i].level;
		st.nets[i].lock = mb->nets[i].lock;
	}
	st.nsaves = alive ? RD(nsaves) : 0;
	if (st.nsaves > MAIL_SAVES) st.nsaves = MAIL_SAVES;
	st.save_bytes = alive ? RD(save_bytes) : 0;
	for (int i = 0; i < st.nsaves; i++) {
		mb->saves[i].name[11] = mb->saves[i].when[11] = 0;
		st.saves[i].name = mb->saves[i].name;
		st.saves[i].when = mb->saves[i].when;
		st.saves[i].blocks = mb->saves[i].blocks;
	}
	struct mail_drive *d = &mb->drive;
	d->code[15] = d->account[47] = d->last[19] = d->busy[11] = d->error[47] = 0;
	st.drive_copies = RD(drive.copies), st.drive_saves = RD(drive.saves);
	st.drive_code = d->code, st.drive_account = d->account, st.drive_last = d->last, st.drive_busy = d->busy, st.drive_error = d->error;
	struct mail_discord *dc = &mb->discord;
	dc->code[15] = dc->account[47] = dc->error[63] = 0;
	st.discord_code = dc->code, st.discord_account = dc->account, st.discord_error = dc->error;
	st.card_known = alive && RD(card_known);
	for (int i = 0; i < SETS; i++) st.card[i] = RD(card[i]);
	int n = tab == TAB_WIFI ? st.nnets : tab == TAB_SAVES ? st.nsaves : tab == TAB_SETTINGS ? SETS + 1 : 0;
	if (st.cur >= n) st.cur = n ? n - 1 : 0;
	if (st.top > st.cur) st.top = st.cur;
	for (int i = 0; i < 4; i++) st.hints[i].button = 0;
	if (tab == TAB_LINK) hint(0, H_A, 0, "Update", "Atualizar");
	if (tab == TAB_LINK) hint(3, H_KEY, "X", "Auto", "Auto");
	if (tab == TAB_WIFI) hint(0, H_A, 0, "Connect", "Conectar");
	if (tab == TAB_RA && st.ra_user) hint(0, H_A, 0, "Sign out", "Sair");
	else if (tab == TAB_RA) hint(0, H_A, 0, "Sign in", "Entrar");
	if (tab == TAB_SAVES) hint(0, H_A, 0, "Back up", "Copiar");
	if (tab == TAB_SAVES && st.nsaves) hint(3, H_KEY, "X", "Delete", "Apagar");
	if (tab == TAB_SETTINGS) hint(0, H_A, 0, "Change", "Trocar");
	if (tab == TAB_DRIVE && drive_on) hint(0, H_A, 0, "Sync now", "Sincronizar");
	if (tab == TAB_DRIVE && drive_off) hint(0, H_A, 0, "Connect", "Conectar");
	if (tab == TAB_DISCORD && discord_off) hint(0, H_A, 0, "Connect", "Conectar");
	int first = (tab == TAB_DRIVE && !drive_on && !drive_off) || (tab == TAB_DISCORD && !discord_off) ? 0 : 1;
	hint(first, H_C, 0, "Back", "Voltar");
	hint(first + 1, H_KEY, "L R", "Tab", "Aba");
	if ((tab == TAB_DRIVE && drive_on) || (tab == TAB_DISCORD && discord_on)) hint(first + 2, H_KEY, "X", "Unlink", "Sair");
}

static void enter_tab(int tab)
{
	WR(screen, tab_mail[tab]);
	st.cur = st.top = 0;
	if (tab == TAB_WIFI) ask(REQ_WIFI_SCAN, 0, 0, T("Looking for networks...", "Procurando redes..."));
	if (tab == TAB_SAVES) ask(REQ_SAVES, 0, 0, T("Reading the card's saves...", "Lendo os saves do cartão..."));
}

static void act(int tab)
{
	static char a[64], b[64];
	char label[128];
	if (tab == TAB_WIFI && st.nnets) {
		copy(a, st.nets[st.cur].ssid, sizeof a);
		b[0] = 0;
		snprintf(label, sizeof label, T("Password for %s", "Senha de %s"), a);
		if (st.nets[st.cur].lock && !keyboard(label, b, sizeof b, 1)) return;
		ask(REQ_WIFI_JOIN, a, b, T("Connecting: the Link restarts...", "Conectando: o Link reinicia..."));
	} else if (tab == TAB_RA && st.ra_user) {
		ask(REQ_RA_LOGOUT, 0, 0, T("Signing out...", "Saindo..."));
	} else if (tab == TAB_RA) {
		if (!keyboard(T("RetroAchievements user", "Usuário do RetroAchievements"), a, 33, 0)) return;
		b[0] = 0;
		if (!keyboard(T("RetroAchievements password", "Senha do RetroAchievements"), b, sizeof b, 1)) return;
		ask(REQ_RA_LOGIN, a, b, T("Signing in...", "Entrando..."));
		for (unsigned i = 0; i < sizeof b; i++) b[i] = 0;  // the password stays only in the mailbox, until the Link takes it
	} else if (tab == TAB_SAVES) {
		ask(REQ_SAVES, 0, 0, T("Copying the saves...", "Copiando os saves..."));
	} else if (tab == TAB_DRIVE && st.drive_state == DRIVE_ON) {
		ask(REQ_DRIVE, "sync", 0, T("Sending the saves to the Drive...", "Copiando os saves pro Drive..."));
	} else if (tab == TAB_DRIVE && (st.drive_state == DRIVE_OFF || st.drive_state == DRIVE_ERROR)) {
		ask(REQ_DRIVE, "connect", 0, T("Asking Google for a code...", "Pedindo um código ao Google..."));
	} else if (tab == TAB_DISCORD && (st.discord_state == DISCORD_OFF || st.discord_state == DISCORD_ERROR)) {
		ask(REQ_DISCORD, "connect", 0, T("Asking Discord for a code...", "Pedindo um código ao Discord..."));
	} else if (tab == TAB_LINK && (st.update & UPDATE_NEWER)) {
		ask(REQ_UPDATE, "install", 0, T("Asking the Link...", "Perguntando ao Link..."));
	} else if (tab == TAB_LINK) {
		ask(REQ_UPDATE, "check", 0, T("Looking for a new version...", "Procurando versão nova..."));
	}
}

// A row of Settings one step on (dir 1) or back (-1). Row 0, the language, is the SAROO's own and counts at once;
// the others are the card's, written by the Link.
static void change(int row, int dir)
{
	static const char *const keys[] = SET_KEYS;
	static char v[4];
	st.status = 0;
	if (!row) {
		for (int k = dir < 0 ? LANGS - 1 : 1; k; k--) lang_next();  // lang_next goes round
		return;
	}
	if (row == 1) {  // on the TV now; to the card when the pad rests (save_theme)
		set_theme((theme + UI_THEMES + dir) % UI_THEMES);
		theme_known = 1;
		return;
	}
	if (!st.card_known) {
		st.status = (char *)T("The Link has not read the card yet.", "O Link ainda não leu o cartão.");
		return;
	}
	if (pending) return;  // one at a time: the answer says which to make count (apply)
	static const int row_set[] = {SET_SORT, SET_MUSIC, SET_BACKGROUND, SET_UPDATE};  // the rows as screens.c draws them
	int set = row_set[row - 2], now = st.card[set], next;
	if (set == SET_SORT) next = (now + 3 + dir) % 3;
	else if (set == SET_UPDATE) next = !now;
	else if (now == 0) {
		st.status = (char *)(set == SET_MUSIC ? T("No music on the card: send one by the page.", "Sem música no cartão: mande pela página.")
		                                      : T("No picture on the card: send it by the page.", "Sem fundo no cartão: mande pela página."));
		return;
	} else next = now == 1 ? 2 : 1;
	v[0] = '0' + next, v[1] = 0;
	applying = set, apply_to = next;
	ask(REQ_SET, keys[set], v, T("Saving on the card...", "Salvando no cartão..."));
}

static void link_screens(void)
{
	BGON = ui_sky_clear ? 0x0003 : 0x0001;  // a cover's layer off: inside its window it sits over everything
	int tab = TAB_LINK, draw = 2, erase = 0, sure = 0;  // erase: the save (place + 1) X was pressed on once; sure: so was a sign out
	st.status = 0;
	pending = 0;
	enter_tab(tab);
	for (;;) {
		if (draw) {
			fill_link();
			fill_tab(tab);
			if (draw == 2) screen = tab_screen[tab], ui_draw(screen, &st);
			else ui_draw_rows(screen, &st);
			ui_draw_footer(&st);
			draw = 0;
		}
		u32 c = conio_getc();
		if (!c) {
			if (!vblank()) continue;
			gif_timer();  // the card's picture, when Settings brings it back
			int changed = tick();
			int whole = changed == 2 && apply();
			if (texts) texts = 0, whole = changed = 1;
			if (changed == 2 && tab == TAB_LINK && RD(ack_result) == 2) sure = 1;  // a newer firmware was found: the next A installs it
			if ((save_lang() || save_theme()) && !changed) changed = 2;  // Settings' language goes to the card here, not only back in the SAROO's menus
			if (changed) draw = whole ? 2 : tab == TAB_WIFI || tab == TAB_SAVES || tab == TAB_SETTINGS ? 1 : 2;
			if (changed == 1 && draw == 1) fill_link(), ui_draw_header(&st);
			continue;
		}
		if (BUTTON_DOWN(c, PAD_C)) break;
		if (BUTTON_DOWN(c, PAD_LT) || BUTTON_DOWN(c, PAD_RT)) {
			tab = (tab + (BUTTON_DOWN(c, PAD_RT) ? 1 : TABS - 1)) % TABS;
			st.status = 0, sure = 0;
			enter_tab(tab);
			draw = 2;
		} else if (tab == TAB_SETTINGS && (BUTTON_DOWN(c, PAD_LEFT) || BUTTON_DOWN(c, PAD_RIGHT) || BUTTON_DOWN(c, PAD_A))) {
			change(st.cur, BUTTON_DOWN(c, PAD_LEFT) ? -1 : 1);
			draw = 1;  // its row; a new language's texts come from the Link a moment later (tick: texts)
		} else if (BUTTON_DOWN(c, PAD_UP) || BUTTON_DOWN(c, PAD_DOWN)) {
			int n = tab == TAB_WIFI ? st.nnets : tab == TAB_SAVES ? st.nsaves : tab == TAB_SETTINGS ? SETS + 1 : 0;
			if (!n) continue;
			step(&st.cur, &st.top, n, n, BUTTON_DOWN(c, PAD_DOWN) ? 1 : -1);
			erase = 0;
			ui_draw_rows(screen, &st);
		} else if (BUTTON_DOWN(c, PAD_A)) {
			if (tab == TAB_RA && st.ra_user && !sure) sure = 1, st.status = (char *)T("Press A again to sign out.", "Aperte A de novo pra sair da conta.");
			else if (tab == TAB_LINK && (st.update & UPDATE_NEWER) && !sure && !pending)
				sure = 1, snprintf(status, sizeof status, T("%s is out. Press A to install it.", "Saiu a %s. Aperte A pra instalar."), st.latest), st.status = status;
			else act(tab), sure = 0;
			draw = 2;
		} else if (tab == TAB_LINK && BUTTON_DOWN(c, PAD_X) && !pending) {
			ask(REQ_UPDATE, "auto", 0, T("Asking the Link...", "Perguntando ao Link..."));
			draw = 2;
		} else if (tab == TAB_SAVES && BUTTON_DOWN(c, PAD_X) && st.nsaves && !pending) {
			static char which[4];
			if (erase != st.cur + 1) {
				erase = st.cur + 1;
				st.status = (char *)T("Press X again to delete this save.", "Aperte X de novo pra apagar este save.");
			} else {
				snprintf(which, sizeof which, "%d", st.cur);
				ask(REQ_SAVES, "delete", which, T("Deleting...", "Apagando..."));
				erase = 0;
			}
			draw = 1;
		} else if (tab == TAB_DRIVE && BUTTON_DOWN(c, PAD_X) && st.drive_state == DRIVE_ON && !sure) {
			sure = 1, st.status = (char *)T("Press X again to unlink the Drive.", "Aperte X de novo pra desvincular o Drive.");
			draw = 2;
		} else if (tab == TAB_DRIVE && BUTTON_DOWN(c, PAD_X) && st.drive_state == DRIVE_ON) {
			sure = 0;
			ask(REQ_DRIVE, "disconnect", 0, T("Disconnecting the Drive...", "Desconectando o Drive..."));
			draw = 2;
		} else if (tab == TAB_DISCORD && BUTTON_DOWN(c, PAD_X) && st.discord_state == DISCORD_ON && !sure) {
			sure = 1, st.status = (char *)T("Press X again to unlink Discord.", "Aperte X de novo pra desvincular o Discord.");
			draw = 2;
		} else if (tab == TAB_DISCORD && BUTTON_DOWN(c, PAD_X) && st.discord_state == DISCORD_ON) {
			sure = 0;
			ask(REQ_DISCORD, "disconnect", 0, T("Unlinking Discord...", "Desvinculando o Discord..."));
			draw = 2;
		}
	}
	WR(screen, SCREEN_MENU);
	BGON = layers;
}

// A game's cheats (link_mail.h: REQ_CHEATS): switched on and off here, kept by the Link; X looks lists up.
static void cheats_screen(const char *place, int index)
{
	static char arg[12];
	int draw = 2;
	st.cur = st.top = st.ncheats = 0, st.cheats_state = -1, st.status = 0;
	ask(REQ_CHEATS, place, "", T("Asking the Link...", "Perguntando ao Link..."));
	for (;;) {
		if (draw) {
			fill_link();
			if (RD(cheats_index) == (u32)index && !pending) {
				st.cheats_state = RD(cheats_state);
				st.ncheats = RD(ncheats) < MAIL_CHEATS ? RD(ncheats) : MAIL_CHEATS;
				for (int i = 0; i < st.ncheats; i++) {
					mb->cheats[i].name[43] = 0;
					st.cheats[i].name = mb->cheats[i].name, st.cheats[i].on = RD(cheats[i].on);
				}
			}
			if (st.cur >= st.ncheats) st.cur = st.top = 0;
			for (int i = 0; i < 4; i++) st.hints[i].button = 0;
			int h = 0;
			if (st.cheats_state == CHEATS_LIST) hint(h++, H_A, 0, "On/off", "Liga/desliga");
			if (st.cheats_state == CHEATS_FOUND) hint(h++, H_A, 0, "Add", "Adicionar");
			hint(h++, H_C, 0, "Back", "Voltar");
			if (st.cheats_state != CHEATS_FOUND) hint(h++, H_KEY, "X", "Look up", "Procurar");
			if (draw == 2) screen = UI_CHEATS, ui_draw(screen, &st);
			else ui_draw_rows(screen, &st), ui_draw_footer(&st);
			draw = 0;
		}
		u32 c = conio_getc();
		if (!c) {
			if (!vblank()) continue;
			if (tick() == 2) draw = 2;  // the answer: the list, and its hints
			continue;
		}
		if (BUTTON_DOWN(c, PAD_C)) break;
		if (pending) continue;
		if (BUTTON_DOWN(c, PAD_UP) || BUTTON_DOWN(c, PAD_DOWN)) {
			step(&st.cur, &st.top, st.ncheats, 8, BUTTON_DOWN(c, PAD_DOWN) ? 1 : -1);
			st.status = 0;
			draw = 1;
		} else if (BUTTON_DOWN(c, PAD_A) && st.ncheats && st.cheats_state == CHEATS_LIST) {
			snprintf(arg, sizeof arg, "flip=%d", st.cur);
			ask(REQ_CHEATS, place, arg, T("Saving...", "Salvando..."));
			draw = 1;
		} else if (BUTTON_DOWN(c, PAD_A) && st.ncheats && st.cheats_state == CHEATS_FOUND) {
			snprintf(arg, sizeof arg, "take=%d", st.cur);
			ask(REQ_CHEATS, place, arg, T("Fetching the list...", "Baixando a lista..."));
			st.cur = st.top = 0;
			draw = 1;
		} else if (BUTTON_DOWN(c, PAD_X) && st.cheats_state != CHEATS_FOUND) {
			ask(REQ_CHEATS, place, "find", T("Looking them up...", "Procurando..."));
			st.cur = st.top = 0;
			draw = 1;
		}
	}
	st.status = 0;
}

// What the game is (link_mail.h: REQ_ABOUT), a page at a time.
static void about_screen(const char *place, int index)
{
	enum { ROWS = 7 };  // screens.c's ABOUT_ROWS
	int draw = 2, lines = 0;
	st.top = 0, st.about_state = ABOUT_ASKING, st.status = 0;
	for (int i = 0; i < 4; i++) st.hints[i].button = 0;
	hint(0, H_C, 0, "Back", "Voltar");
	ask(REQ_ABOUT, place, 0, T("Looking it up on Wikipedia...", "Procurando na Wikipedia..."));
	for (;;) {
		if (draw) {
			fill_link();
			if (RD(about_index) == (u32)index && !pending) {
				st.about_state = RD(about_state);
				mb->about_title[63] = mb->about_text[MAIL_ABOUT - 1] = 0;
				st.about_title = mb->about_title, st.about_text = mb->about_text;
				lines = st.about_state == ABOUT_FOUND ? ui_wrap(0, 0, 284, 0, st.about_text, 0, 0, 0) : 0;
				st.hints[1].button = 0;
				if (lines > ROWS) hint(1, H_KEY, "UP DOWN", "Scroll", "Rolar");
			}
			if (draw == 2) screen = UI_ABOUT, ui_draw(screen, &st);
			else ui_draw_rows(screen, &st), ui_draw_footer(&st);
			draw = 0;
		}
		u32 c = conio_getc();
		if (!c) {
			if (!vblank()) continue;
			if (tick() == 2) draw = 2;
			continue;
		}
		if (BUTTON_DOWN(c, PAD_C)) break;
		int was = st.top;
		if (BUTTON_DOWN(c, PAD_DOWN) && st.top + ROWS < lines) st.top += ROWS;
		if (BUTTON_DOWN(c, PAD_UP) && st.top) st.top -= ROWS;
		if (st.top != was) draw = 1;
	}
	st.status = 0;
}

// X on a game of the list: its options (link_mail.h: REQ_GAME), the Link doing the work on the card.
static void game_options(int index, const char *game)
{
	enum { ROW_FAV, ROW_RAM, ROW_COVER, ROW_CHEATS, ROW_ABOUT, ROW_REMOVE, ROWS };  // screens.c's GAME_ROWS
	static char place[8], arg[12];
	static char name[64], last[16];
	int confirm = 0, draw = 2;
	BGON = 0x0001;
	snprintf(place, sizeof place, "%d", index);
	copy(name, game, sizeof name);
	st.game_name = name;
	st.game_known = 0, st.game_gid = 0, st.game_last = 0, st.cur = 0, st.status = 0, pending = 0;
	ask(REQ_GAME, place, "", T("Asking the Link...", "Perguntando ao Link..."));
	for (;;) {
		if (draw) {
			fill_link();
			mb->game.folder[63] = mb->game.gid[19] = mb->game.last[15] = 0;
			if (RD(game.known) && RD(game.index) == (u32)index) {
				st.game_known = 1;
				st.game_exmem = RD(game.exmem);
				st.game_cover = RD(game.cover);
				st.game_gid = mb->game.gid;
				st.game_fav = RD(game.fav), st.game_secs = RD(game.secs), st.game_cheats = RD(game.cheats), st.game_on = RD(game.on);
				copy(last, mb->game.last, sizeof last);
				st.game_last = last;
			}
			for (int i = 0; i < 4; i++) st.hints[i].button = 0;
			if (st.cur == ROW_CHEATS || st.cur == ROW_ABOUT) hint(0, H_A, 0, "Open", "Abrir");
			else hint(0, H_A, 0, "Change", "Trocar");
			hint(1, H_C, 0, "Back", "Voltar");
			if (draw == 2) screen = UI_GAME, ui_draw(screen, &st);
			else ui_draw_rows(screen, &st), ui_draw_footer(&st);
			draw = 0;
		}
		u32 c = conio_getc();
		if (!c) {
			if (!vblank()) continue;
			if (tick() == 2) draw = 1;
			continue;
		}
		if (BUTTON_DOWN(c, PAD_C)) break;
		if (pending) continue;
		if (BUTTON_DOWN(c, PAD_UP) || BUTTON_DOWN(c, PAD_DOWN)) {
			st.cur = (st.cur + (BUTTON_DOWN(c, PAD_UP) ? ROWS - 1 : 1)) % ROWS, confirm = 0, st.status = 0;
			draw = 1;
		} else if (st.cur == ROW_FAV && st.game_known && BUTTON_DOWN(c, PAD_A)) {
			snprintf(arg, sizeof arg, "fav=%d", !st.game_fav);
			ask(REQ_GAME, place, arg, T("Saving...", "Salvando..."));
			draw = 1;
		} else if (st.cur == ROW_RAM && st.game_known && (BUTTON_DOWN(c, PAD_LEFT) || BUTTON_DOWN(c, PAD_RIGHT) || BUTTON_DOWN(c, PAD_A))) {
			snprintf(arg, sizeof arg, "exmem=%d", (st.game_exmem + (BUTTON_DOWN(c, PAD_LEFT) ? 2 : 1)) % 3);
			ask(REQ_GAME, place, arg, T("Saving...", "Salvando..."));
			draw = 1;
		} else if (st.cur == ROW_COVER && st.game_cover && BUTTON_DOWN(c, PAD_A)) {
			ask(REQ_GAME, place, "cover=0", T("Taking it away...", "Tirando..."));
			draw = 1;
		} else if ((st.cur == ROW_CHEATS || st.cur == ROW_ABOUT) && (BUTTON_DOWN(c, PAD_A) || BUTTON_DOWN(c, PAD_RIGHT))) {
			int row = st.cur;
			if (row == ROW_CHEATS) cheats_screen(place, index);
			else about_screen(place, index);
			st.cur = row, st.top = 0;
			ask(REQ_GAME, place, "", T("Asking the Link...", "Perguntando ao Link..."));  // how many cheats are on now
			draw = 2;
		} else if (st.cur == ROW_REMOVE && BUTTON_DOWN(c, PAD_A)) {
			if (!confirm++) st.status = (char *)T("Press A again to remove it from the card.", "Aperte A de novo pra apagar do cartão.");
			else ask(REQ_GAME, place, "remove", T("Removing...", "Apagando...")), confirm = 0;
			draw = 1;
		}
	}
	st.status = 0;
	BGON = layers;
}

// ---------------------------------------------------------------- a game's sheet: its video, what it is, A starts it

// A game's video: /SAROO/video/<its folder>.ssv on the card (tools/videos.py makes them), read a frame at a time
// by the MCU into the cartridge's RAM and copied into the cover's layer, in the cover's box. The file, big-endian:
// "SSV1", width, height, frames a second, frames (u16 each), then at 0x20 its 256 colours (r, g, b), then at 0x320
// the frames, a byte a pixel.
#define VIDEO_BUF ((u8 *)0x22F50000)   // free cartridge RAM between the mailbox and the soft UART: 64 KB
#define TEXT_BUF ((char *)0x22F4C000)  // and 16 KB below it: the game's text, when the card has one
static struct { int w, h, every, frames, at, wait, x, y; char path[160]; } video;

// The game's folder in the SAROO's list (IMGINFO: "folder", or "folder/file" on older firmwares).
static void folder_of(int index, char *out, int n)
{
	int *paths = (int *)(IMGINFO_ADDR + 4);
	copy(out, (char *)IMGINFO_ADDR + LE32(&paths[index]), n);
	char *slash = strchr(out, '/');
	if (slash) *slash = 0;
}

static int video_open(const char *folder)
{
	video.frames = 0;
	snprintf(video.path, sizeof video.path, "/SAROO/video/%s.ssv", folder);
	u8 *h = VIDEO_BUF;
	if (read_file(video.path, 0, 0x320, h) != 0x320 || memcmp(h, "SSV1", 4)) return 0;
	int w = h[4] << 8 | h[5], hh = h[6] << 8 | h[7], fps = h[8] << 8 | h[9], frames = h[10] << 8 | h[11];
	if (!w || w > UI_COVER_W || !hh || hh > UI_COVER_H || w * hh > 0x10000 || !fps || !frames) return 0;
	for (int i = 0; i < 256; i++) nbg1_set_cram(i, h[0x20 + i * 3], h[0x21 + i * 3], h[0x22 + i * 3]);
	video.w = w, video.h = hh, video.frames = frames, video.at = 0, video.wait = 0;
	video.every = fps >= 60 ? 1 : 60 / fps;
	video.x = UI_COVER_X + (UI_COVER_W - w) / 2, video.y = UI_COVER_Y + (UI_COVER_H - hh) / 2;
	PRINA = 0x0706, CCCTL = 0x0000, BGON = 0x0203;  // as main.c's gif_timer shows a cover: its layer over ours, in a window
	vdp2_win0(1, 1, video.x, video.y, video.x + w - 1, video.y + hh - 1);
	return 1;
}

static void video_frame(void)  // the next frame, at a vertical blank
{
	if (!video.frames || ++video.wait < video.every) return;
	video.wait = 0;
	int bytes = video.w * video.h;
	if (read_file(video.path, 0x320 + video.at * bytes, bytes, VIDEO_BUF) != bytes) { video.frames = 0; return; }
	u8 *dst = (u8 *)(VDP2_VRAM + 0x20000) + video.y * 512 + video.x, *src = VIDEO_BUF;
	for (int y = 0; y < video.h; y++, dst += 512, src += video.w) scu_dmemcpy(dst, src, video.w, 2);
	video.at = (video.at + 1) % video.frames;
}

// The sheet of the game at index (the SAROO's list). Returns the game it ends on, -1 when one was started.
static int game_sheet(int index)
{
	enum { ROWS = 7 };  // screens.c's SHEET_ROWS
	static char name[64], pos[16], place[8], last[16];
	int total = LE32((u8 *)IMGINFO_ADDR), draw = 2, open = 1, about = 0, lines = 0;
	for (;;) {
		if (open) {
			char folder[64];
			open = 0, draw = 2, about = 0, lines = 0;
			folder_of(index, folder, sizeof folder);
			copy(name, folder, sizeof name);
			snprintf(pos, sizeof pos, "%d/%d", index + 1, total);
			snprintf(place, sizeof place, "%d", index);
			st.game_name = name, st.sheet_pos = pos, st.top = 0, st.status = 0;
			st.game_known = 0, st.game_gid = 0, st.game_last = 0, st.game_unlocked = st.game_total = 0;
			mark(index, &st.achievements);
			st.about_state = ABOUT_ASKING, st.about_source = 0;
			// the card's text of the game in the SAROO's language (tools/videos.py: ScreenScraper's), by its video
			static const char *const site[] = {"zh", "en", "pt", "ja", "fr", "ru", "zh", "de", "es", "it", "pl", "sv", "el", "ro"};
			char txt[160];
			snprintf(txt, sizeof txt, "/SAROO/video/%s.%s.txt", folder, lang_id < (int)(sizeof site / sizeof *site) ? site[lang_id] : "en");
			int n = read_file(txt, 0, 0x3FFF, TEXT_BUF);
			if (n > 0) TEXT_BUF[n] = 0, st.about_text = TEXT_BUF, st.about_state = ABOUT_FOUND, st.about_source = "ScreenScraper", about = 2;
			pending = 0;
			ask(REQ_GAME, place, "", "");
			st.status = 0;
			if (video_open(folder)) st.media = 2;
			else {
				cover_below();  // no video's frame left over the box: the cover's window comes back with the cover
				BGON = layers;
				st.media = st.cover;  // the list's cover, of this game or soon of it
				SS_ARG = index, SS_CMD = SSCMD_SELECT;
			}
			screen = UI_SHEET;
		}
		if (draw) {
			fill_link();
			mb->game.gid[19] = mb->game.last[15] = 0;
			if (RD(game.known) && RD(game.index) == (u32)index) {
				st.game_known = 1;
				st.game_gid = mb->game.gid;
				st.game_secs = RD(game.secs);
				st.game_unlocked = RD(game.unlocked), st.game_total = RD(game.total);
				copy(last, mb->game.last, sizeof last);
				st.game_last = last;
			}
			if (about != 2 && st.about_state == ABOUT_ASKING && RD(about_index) == (u32)index && !pending) {  // asked, or before
				st.about_state = RD(about_state);
				mb->about_title[63] = mb->about_text[MAIL_ABOUT - 1] = 0;
				st.about_text = mb->about_text;
			}
			lines = st.about_state == ABOUT_FOUND ? ui_wrap(0, 0, UI_COVER_X - 30, 0, st.about_text, 0, 0, 0) : 0;
			for (int i = 0; i < 4; i++) st.hints[i].button = 0;
			hint(0, H_A, 0, "Play", "Jogar");
			hint(1, H_C, 0, "Back", "Voltar");
			hint(2, H_KEY, "L R", "Game", "Jogo");
			hint(3, H_KEY, "X", "Options", "Opções");
			if (draw == 2) ui_draw(screen, &st);
			else ui_draw_rows(screen, &st), ui_draw_footer(&st);
			draw = 0;
		}
		u32 c = conio_getc();
		if (!c) {
			if (!vblank()) continue;
			video_frame();
			if (st.media != 2) {
				int was = st.cover;
				gif_timer();  // the cover, when the MCU has it
				if (st.cover != was) st.media = st.cover, draw = 2;
			}
			if (tick() == 2) {
				st.status = 0, draw = 1;
				if (!about && st.about_state == ABOUT_ASKING && !pending && RD(about_index) != (u32)index)
					ask(REQ_ABOUT, place, 0, ""), st.status = 0, about = 1;  // the game first, then what it is
			}
			continue;
		}
		if (BUTTON_DOWN(c, PAD_C)) break;
		if (BUTTON_DOWN(c, PAD_A)) {
			video.frames = 0;
			launch(index);
			return -1;
		}
		if (BUTTON_DOWN(c, PAD_X)) {
			video.frames = 0;
			game_options(index, name);
			open = 1;
			continue;
		}
		if ((BUTTON_DOWN(c, PAD_LT) || BUTTON_DOWN(c, PAD_LEFT) || BUTTON_DOWN(c, PAD_RT) || BUTTON_DOWN(c, PAD_RIGHT)) && total > 1) {
			index = (index + (BUTTON_DOWN(c, PAD_LT) || BUTTON_DOWN(c, PAD_LEFT) ? total - 1 : 1)) % total;
			open = 1;
			continue;
		}
		int was = st.top;
		if (BUTTON_DOWN(c, PAD_DOWN) && st.top + ROWS < lines) st.top += ROWS;
		if (BUTTON_DOWN(c, PAD_UP) && st.top) st.top -= ROWS;
		if (st.top != was) draw = 1;
	}
	video.frames = 0;
	cover_below(), st.cover = 0;  // the list asks for its cover again
	st.status = 0;
	return index;
}

// menu_run's keys before the menu's own: START opens the Link's screens. True: the menu is to be drawn again.
int link_key(MENU_DESC *m, u32 ctrl)
{
	if (m == &sel_menu && screen == UI_GAMES && BUTTON_DOWN(ctrl, PAD_X) && m->num) {
		game_options(page * PAGE_ITEMS + m->current, st.items[st.cur] ? st.items[st.cur] : "");
		return 1;
	}
	if (m == &sel_menu && screen == UI_GAMES && BUTTON_DOWN(ctrl, PAD_A) && m->num) {  // the game's sheet; its A starts it
		int to = game_sheet(page * PAGE_ITEMS + m->current);
		if (to < 0) return 1;
		if (to / PAGE_ITEMS != page && total_page > 1) {  // the list on the sheet's game: its page (main.c makes it)...
			page = to / PAGE_ITEMS - 1;
			m->handle((PAD_RT << 16) | PAD_RT);
		}
		m->current = to % PAGE_ITEMS < m->num ? to % PAGE_ITEMS : 0;  // ...and its row, with its cover
		SS_ARG = page * PAGE_ITEMS + m->current, SS_CMD = SSCMD_SELECT;
		return 1;
	}
	if (m == &main_menu && BUTTON_DOWN(ctrl, PAD_LT)) return 1;  // the SAROO's L (next language, not saved): Settings does it
	if (!BUTTON_DOWN(ctrl, PAD_START)) return 0;
	link_screens();
	return 1;
}

// ---------------------------------------------------------------- text the Link's font does not have

int ui_wide(int x, int y, int ucs, int c, int draw)
{
	u8 *f = find_font(ucs);
	if (!draw) return f[0];
	int bw = f[1] >> 4, bh = f[1] & 15, bx = f[2] >> 4, by = f[2] & 15, two = bw > 8;
	for (int r = 0; r < bh; r++) {
		int b = two ? f[3 + r * 2] << 8 | f[4 + r * 2] : f[3 + r] << 8;
		for (int i = 0; i < bw; i++)
			if (b & (0x8000 >> i)) ui_rect(x + bx + i, y + 1 + by + r, 1, 1, c);
	}
	return f[0];
}
