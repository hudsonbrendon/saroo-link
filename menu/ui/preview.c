// The menu's screens on a computer, from the same drawing code the Saturn runs: one PNG per screen, 3x.
//   cc -O2 -Wall -o build/preview ui/preview.c ui/ui.c ui/screens.c -lz && build/preview <dir> [en]
#include "ui.h"
#include "qr_sample.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static unsigned char fb[UI_W * UI_H], bg[UI_W * UI_H * 3];
static int has_bg;
static unsigned int pal[UI_PALETTE_N];
static int missing;  // letters neither font has

#define T(en, pt) ui_tr(en, pt)

// The SAROO's own fonts, when the menu was built here (they are not kept in this repo): the Latin one compiled in,
// the CJK one read from the build. Without them, a box per letter.
#if __has_include("../build/Firm_Saturn/font_latin.h")
#include "../build/Firm_Saturn/font_latin.h"
#define STOCK_FONT 1
#endif
static unsigned char font_cjk[400000];

static const unsigned char *find_ucs(const unsigned char *f, int ucs)
{
	int n = f[0] << 8 | f[1];
	for (int lo = 0, hi = n - 1; lo <= hi;) {  // five bytes each: the code, then where its glyph is
		int mid = (lo + hi) / 2;
		const unsigned char *e = f + 2 + mid * 5;
		int at = e[0] << 8 | e[1];
		if (at == ucs) return f + (e[2] << 16 | e[3] << 8 | e[4]);
		if (at < ucs) lo = mid + 1; else hi = mid - 1;
	}
	return 0;
}

int ui_wide(int x, int y, int ucs, int c, int draw)  // as link_menu.c's
{
	const unsigned char *f = 0;
#ifdef STOCK_FONT
	f = find_ucs(font_latin, ucs);
#endif
	if (!f && (font_cjk[0] || font_cjk[1])) {
		f = find_ucs(font_cjk, ucs);
		if (!f) f = find_ucs(font_cjk, 0x25a1), missing++;
	}
	if (!f) {
		if (draw) ui_frame(x + 1, y + 4, 8, 10, 0, c, c, 0);
		return 10;
	}
	if (!draw) return f[0];
	int bw = f[1] >> 4, bh = f[1] & 15, bx = f[2] >> 4, by = f[2] & 15, two = bw > 8;
	for (int r = 0; r < bh; r++) {
		int b = two ? f[3 + r * 2] << 8 | f[4 + r * 2] : f[3 + r] << 8;
		for (int i = 0; i < bw; i++)
			if (b & (0x8000 >> i)) ui_rect(x + bx + i, y + 1 + by + r, 1, 1, c);
	}
	return f[0];
}

static void put32(FILE *f, unsigned v) { unsigned char b[4] = {v >> 24 & 255, v >> 16 & 255, v >> 8 & 255, v & 255}; fwrite(b, 1, 4, f); }

static void chunk(FILE *f, const char *kind, const unsigned char *data, unsigned n)
{
	put32(f, n);
	fwrite(kind, 1, 4, f);
	fwrite(data, 1, n, f);
	put32(f, crc32(crc32(0, (const unsigned char *)kind, 4), data, n));
}

// Index 0 (where the cover goes) in a checker so it can be seen.
static void png(const char *path)
{
	enum { S = 3, W = UI_W * S, H = UI_H * S };
	static unsigned char raw[H * (1 + W * 3)], z[H * (1 + W * 3) + 1024];
	unsigned char *p = raw;
	for (int y = 0; y < H; y++) {
		*p++ = 0;
		for (int x = 0; x < W; x++) {
			int c = fb[(y / S) * UI_W + x / S];
			unsigned char *b = bg + ((y / S) * UI_W + x / S) * 3;  // the card's picture, at the 12/32 link_init asks for (CCRNA)
			unsigned v = c ? pal[c] : has_bg ? b[0] * 3 / 8 | b[1] * 3 / 8 << 8 | b[2] * 3 / 8 << 16 : (((x / 12) ^ (y / 12)) & 1 ? 0x505050 : 0x303030);
			*p++ = v & 0xff; *p++ = v >> 8 & 0xff; *p++ = v >> 16 & 0xff;
		}
	}
	uLongf zn = sizeof z;
	compress2(z, &zn, raw, sizeof raw, 9);
	FILE *f = fopen(path, "wb");
	if (!f) { perror(path); return; }
	fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
	unsigned char ihdr[13] = {W >> 24 & 255, W >> 16 & 255, W >> 8 & 255, W & 255, H >> 24 & 255, H >> 16 & 255, H >> 8 & 255, H & 255, 8, 2, 0, 0, 0};
	chunk(f, "IHDR", ihdr, 13);
	chunk(f, "IDAT", z, zn);
	chunk(f, "IEND", 0, 0);
	fclose(f);
}

static const char *const lang_names[14] = {"简体中文", "English", "Português (Brasil)", "日本語", "Français", "Русский", "繁體中文", "Deutsch",
                                            "Español", "Italiano", "Polski", "Svenska", "Ελληνικά", "Română"};

int main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : ".";
	// the language: the SAROO's lang_id (1 English, 2 Portuguese...), with its texts from build/tr/<id>.bin
	int lang = argc > 2 ? !strcmp(argv[2], "en") ? 1 : !strcmp(argv[2], "pt") ? 2 : atoi(argv[2]) : 2, pt = lang == 2;
	static unsigned char table[UI_TR_MAX];
	char name[64];
	snprintf(name, sizeof name, "build/tr/%d.bin", lang);
	FILE *in = fopen(name, "rb");
	if (in) fread(table, 1, sizeof table, in), fclose(in), ui_tr_table = table;
	if ((in = fopen("build/Firm_Saturn/font_cjk.bin", "rb"))) fread(font_cjk, 1, sizeof font_cjk, in), fclose(in);
	ui_lang = lang;
	ui_fb = fb;
	ui_theme(0, pal);
	FILE *pic = argc > 3 ? fopen(argv[3], "rb") : 0;  // 320x240 RGB: the screens as with a picture on the card
	if (pic) has_bg = ui_sky_clear = fread(bg, 1, sizeof bg, pic) == sizeof bg, fclose(pic);
	struct ui_state st = {
		.link = 1, .version = "0.2.0", .ssid = "Casa", .ip = "192.168.1.50", .clock = "14:32", .ra_user = "someone",
		.rssi = -52, .ra_points = 1234, .ra_games = 19, .games_total = 35, .lang_name = lang_names[lang],
		.game_known = 1, .game_exmem = 2, .game_cover = 1, .game_name = "X-Men vs. Street Fighter", .game_gid = "T-1226G   V1.002", .card_known = 1, .card = {1, 1, 1, 2}, .drive_state = 2, .drive_code = "FTZ-SQQ-WKQF", .drive_account = "someone@gmail.com", .drive_last = "14/12", .drive_copies = 7, .drive_saves = 6, .drive_busy = "", .discord_state = 2, .discord_code = "K7QD-M2XP", .discord_account = "99hud",
		.game_fav = 1, .game_secs = 11100, .game_cheats = 5, .game_on = 2, .game_last = "15/12/2026",
		.played = {{"Daytona USA", "15/12/2026", 11100, 1}, {"Panzer Dragoon Saga", "14/12/2026", 46800, 1}, {"Guardian Heroes", "15/12/2026", 1500, 0},
		           {"NiGHTS into Dreams...", "13/12/2026", 3720, 0}, {"Sega Rally Championship", "11/12/2026", 600, 0}}, .nplayed = 5,
		.cheats = {{"Infinite Time", 1}, {"Always Place 1st", 0}, {"Max Speed", 1}, {"Unlock All Cars", 0}, {"Unlock Horse", 0}}, .ncheats = 5, .cheats_state = 1,
		.about_state = 1, .about_title = "Daytona USA",
		.about_text = "Daytona USA is a 1994 racing arcade game developed by Sega AM2 and published by Sega. It was released for the "
		              "Sega Saturn in 1995. It is set on the fictional Daytona International Speedway and other tracks, and is "
		              "known for its fast pace, its music, and the linked cabinets of up to eight players.\nThe Saturn version "
		              "was rushed for the console's American launch, with a lower frame rate and pop-in, yet it sold well.",
		.nets = {{"Casa", 4, 1}, {"Casa_5G", 3, 1}, {"Vizinho", 2, 1}, {"Café Wi-Fi", 2, 0}, {"Escritório", 1, 1}}, .nnets = 5,
		.field_label = T("Password for Casa", "Senha de Casa"), .field = "********", .key_row = 1, .key_col = 4,
		.saves = {{"DAYTONA", 2, "14/12 10:12"}, {"GUARDIAN", 4, "13/12 22:40"}, {"NIGHTS", 3, "13/12 21:05"},
		          {"PANZER SAGA", 9, "11/12 19:30"}, {"SEGARALLY", 2, "09/12 18:02"}, {"KOF97", 1, "13/12 20:15"}},
		.nsaves = 6, .save_bytes = 327680, .qr = qr_sample, .qr_n = QR_SAMPLE_N,
	};
	static const char *const games[] = {"Daytona USA", "Guardian Heroes", "NiGHTS into Dreams...", "Panzer Dragoon Saga",
	                                    "Radiant Silvergun", "Sega Rally Championship", "Sonic R", "The King of Fighters '97", "Virtua Fighter 2"};
	static const char *const main_pt[] = {"Escolher jogo", "Tocador de CD", "Rodar CD do drive", "Rodar binário", "Console serial"};
	static const char *const main_en[] = {"Select game", "CD player", "Run CD from drive", "Run binary", "Serial console"};
	struct ui_hint list_hints[4] = {{H_A, 0, T("Enter", "Entrar")}, {H_KEY, "START", T("Settings", "Ajustes")}};
	struct ui_hint game_hints[4] = {{H_A, 0, T("Play", "Jogar")}, {H_C, 0, T("Back", "Voltar")}, {H_KEY, "L R", T("Page", "Página")}, {H_KEY, "X", T("Options", "Opções")}};
	struct ui_hint link_hints[4] = {{H_A, 0, T("Change", "Trocar")}, {H_C, 0, T("Back", "Voltar")}, {H_KEY, "L R", T("Tab", "Aba")}};  // Settings'
	struct ui_hint key_hints[4] = {{H_A, 0, T("Type", "Digitar")}, {H_B, 0, T("Delete", "Apagar")}, {H_C, 0, T("Back", "Voltar")}, {H_KEY, "START", "OK"}};
	static const char *const names[UI_SCREENS] = {"0-menu", "1-games", "2-link", "3-wifi", "4-retroachievements", "5-saves", "6-keyboard", "7-settings", "8-drive", "9-game", "10-played", "11-cheats", "12-about", "13-sheet", "14-discord"};
	for (int s = 0; s < UI_SCREENS; s++) {
		char path[512];
		if (s == UI_PLAYED) continue;  // drawn by no tab now
		memset(fb, 0, sizeof fb);
		st.cur = 0;
		if (s == UI_LIST) {
			st.title = "SAROO", st.right = "v0.9", st.icon = S_CART, st.n = 5;
			for (int i = 0; i < 5; i++) st.items[i] = pt ? main_pt[i] : main_en[i], st.marks[i] = 0, st.stars[i] = 0;
			memcpy(st.hints, list_hints, sizeof st.hints);
		} else if (s == UI_GAMES) {
			st.title = T("Games on the card", "Jogos no cartão"), st.right = "1/4", st.icon = S_DISC, st.n = 8;
			st.serial = "MK-81005", st.achievements = 12, st.cover = 1;
			for (int i = 0; i < 8; i++) st.items[i] = games[i], st.marks[i] = i == 4 ? 1 : 2, st.stars[i] = i == 0 || i == 3;
			memcpy(st.hints, game_hints, sizeof st.hints);
		} else if (s == UI_SAVES) {
			struct ui_hint h[4] = {{H_A, 0, T("Back up", "Copiar")}, {H_C, 0, T("Back", "Voltar")}, {H_KEY, "L R", T("Tab", "Aba")}, {H_KEY, "X", T("Delete", "Apagar")}};
			memcpy(st.hints, h, sizeof st.hints);
		} else if (s == UI_GAME) {
			struct ui_hint h[4] = {{H_A, 0, T("Change", "Trocar")}, {H_C, 0, T("Back", "Voltar")}};
			memcpy(st.hints, h, sizeof st.hints);
		} else if (s == UI_PLAYED) {
			struct ui_hint h[4] = {{H_A, 0, T("Play", "Jogar")}, {H_C, 0, T("Back", "Voltar")}, {H_KEY, "L R", T("Tab", "Aba")}};
			memcpy(st.hints, h, sizeof st.hints);
		} else if (s == UI_SHEET) {
			struct ui_hint h[4] = {{H_A, 0, T("Play", "Jogar")}, {H_C, 0, T("Back", "Voltar")}, {H_KEY, "L R", T("Game", "Jogo")}, {H_KEY, "X", T("Options", "Opções")}};
			memcpy(st.hints, h, sizeof st.hints);
			st.game_name = "Daytona USA", st.sheet_pos = "6/36", st.media = 2, st.game_known = 1, st.game_secs = 7860, st.achievements = 45, st.game_unlocked = 12, st.game_total = 45, st.top = 0;
		} else if (s == UI_CHEATS) {
			struct ui_hint h[4] = {{H_A, 0, T("On/off", "Liga/desliga")}, {H_C, 0, T("Back", "Voltar")}, {H_KEY, "X", T("Look up", "Procurar")}};
			memcpy(st.hints, h, sizeof st.hints);
		} else if (s == UI_ABOUT) {
			struct ui_hint h[4] = {{H_C, 0, T("Back", "Voltar")}, {H_KEY, "UP DOWN", T("Scroll", "Rolar")}};
			memcpy(st.hints, h, sizeof st.hints);
		} else if (s == UI_DRIVE || s == UI_DISCORD) {
			struct ui_hint h[4] = {{H_C, 0, T("Back", "Voltar")}, {H_KEY, "L R", T("Tab", "Aba")}};
			memcpy(st.hints, h, sizeof st.hints);
		} else if (s == UI_LINK) {
			struct ui_hint h[4] = {{H_A, 0, T("Update", "Atualizar")}, {H_C, 0, T("Back", "Voltar")}, {H_KEY, "L R", T("Tab", "Aba")}, {H_KEY, "X", "Auto"}};
			memcpy(st.hints, h, sizeof st.hints);
		} else if (s == UI_WIFI || s == UI_RA) {
			struct ui_hint h[4] = {{H_A, 0, s == UI_WIFI ? T("Connect", "Conectar") : T("Sign out", "Sair")}, {H_C, 0, T("Back", "Voltar")}, {H_KEY, "L R", T("Tab", "Aba")}};
			memcpy(st.hints, h, sizeof st.hints);
		} else memcpy(st.hints, s == UI_KEYBOARD ? key_hints : link_hints, sizeof st.hints);
		ui_draw(s, &st);
		if (s == UI_SHEET) {  // the video plays in the cover's box, 128x96
			const char *t = T("the game's video", "vídeo do jogo");
			ui_text(UI_COVER_X + (UI_COVER_W - ui_text_w(t)) / 2, UI_COVER_Y + UI_COVER_H / 2 - 8, t, P_SOFT);
		}
		if (s == UI_GAMES) {
			const char *t = T("the game's cover", "capa do jogo");
			ui_text(UI_COVER_X + (UI_COVER_W - ui_text_w(t)) / 2, UI_COVER_Y + UI_COVER_H / 2 - 8, t, P_SOFT);
		}
		snprintf(path, sizeof path, "%s/%s.png", dir, names[s]);
		png(path);
		if (s == UI_GAME) {  // and on the cover's row, and on the cheats'
			st.cur = 2;
			memset(fb, 0, sizeof fb);
			ui_draw(s, &st);
			snprintf(path, sizeof path, "%s/9-game-cover.png", dir);
			png(path);
			st.cur = 3;
			memset(fb, 0, sizeof fb);
			ui_draw(s, &st);
			snprintf(path, sizeof path, "%s/9-game-cheats.png", dir);
			png(path);
		}
		if (s == UI_CHEATS) {  // none kept yet, and lists found
			static const struct ui_cheat found[] = {{"Daytona USA (Europe)", 0}, {"Daytona USA (Japan)", 0}, {"Daytona USA (USA)", 0}};
			struct ui_cheat kept[UI_CHEATS_N];
			memcpy(kept, st.cheats, sizeof kept);
			st.cheats_state = 0;
			memset(fb, 0, sizeof fb), ui_draw(s, &st);
			snprintf(path, sizeof path, "%s/11-cheats-none.png", dir), png(path);
			st.cheats_state = 2, st.ncheats = 3, st.cur = 2;
			memcpy(st.cheats, found, sizeof found);
			memset(fb, 0, sizeof fb), ui_draw(s, &st);
			snprintf(path, sizeof path, "%s/11-cheats-found.png", dir), png(path);
			st.cheats_state = 1, st.ncheats = 5;
			memcpy(st.cheats, kept, sizeof kept);
		}
		if (s == UI_LINK) {  // and with a newer firmware out, and on automatic
			char out[160];
			snprintf(out, sizeof out, T("%s is out. Press A to install it.", "Saiu a %s. Aperte A pra instalar."), "0.3.0");
			st.latest = "0.3.0", st.update = 2, st.status = out;
			memset(fb, 0, sizeof fb);
			ui_draw(s, &st);
			snprintf(path, sizeof path, "%s/2-link-newer.png", dir);
			png(path);
			st.update = 1, st.status = 0;
			memset(fb, 0, sizeof fb);
			ui_draw(s, &st);
			snprintf(path, sizeof path, "%s/2-link-auto.png", dir);
			png(path);
			st.update = 0;
		}
		if (s == UI_SETTINGS) {  // and with a row of the card's chosen
			st.cur = 2;
			memset(fb, 0, sizeof fb);
			ui_draw(s, &st);
			snprintf(path, sizeof path, "%s/7-settings-music.png", dir);
			png(path);
		}
		if (s == UI_RA || s == UI_DRIVE || s == UI_DISCORD) {  // and signed out: the QR is the Link's page
			const char *user = st.ra_user;
			int state = st.drive_state, dstate = st.discord_state;
			struct ui_hint h[4] = {{H_A, 0, s == UI_RA ? T("Sign in", "Entrar") : T("Connect", "Conectar")}, {H_C, 0, T("Back", "Voltar")}, {H_KEY, "L R", T("Tab", "Aba")}};
			memcpy(st.hints, h, sizeof st.hints);
			st.ra_user = 0, st.drive_state = 0, st.discord_state = 0;
			memset(fb, 0, sizeof fb);
			ui_draw(s, &st);
			snprintf(path, sizeof path, "%s/%s-out.png", dir, names[s]);
			png(path);
			st.ra_user = user, st.drive_state = state, st.discord_state = dstate;
		}
		if (s == UI_DISCORD) {  // once linked: no QR, the account
			struct ui_hint h[4] = {{H_C, 0, T("Back", "Voltar")}, {H_KEY, "L R", T("Tab", "Aba")}, {H_KEY, "X", T("Unlink", "Sair")}};
			memcpy(st.hints, h, sizeof st.hints);
			int n = st.qr_n;
			st.discord_state = 3, st.qr_n = 0;
			memset(fb, 0, sizeof fb);
			ui_draw(s, &st);
			snprintf(path, sizeof path, "%s/14-discord-on.png", dir);
			png(path);
			st.discord_state = 2, st.qr_n = n;
		}
		if (s == UI_DRIVE) {  // and once signed in
			st.drive_state = 3;
			struct ui_hint h[4] = {{H_A, 0, T("Sync now", "Sincronizar")}, {H_C, 0, T("Back", "Voltar")}, {H_KEY, "L R", T("Tab", "Aba")}, {H_KEY, "X", T("Unlink", "Sair")}};
			memcpy(st.hints, h, sizeof st.hints);
			memset(fb, 0, sizeof fb);
			ui_draw(s, &st);
			snprintf(path, sizeof path, "%s/8-drive-on.png", dir);
			png(path);
			st.drive_account = "nome.sobrenome.grande@gmail.com";  // a long address: whole, in the title's place
			memset(fb, 0, sizeof fb);
			ui_draw(s, &st);
			snprintf(path, sizeof path, "%s/8-drive-on-long.png", dir);
			png(path);
			st.drive_account = "someone@gmail.com";
		}
	}
	if (missing) printf("lang %d: %d letters in no font\n", lang, missing);
	for (int t = 0; t < UI_THEMES && lang <= 2; t++) {  // every theme, on the main menu and on Settings
		char path[512];
		ui_theme(t, pal);
		st.theme_name = ui_theme_name(t);
		for (int s = 0; s < 2; s++) {
			st.cur = s;
			if (!s) {
				st.title = "SAROO", st.right = "v0.9", st.icon = S_CART, st.n = 5;
				for (int i = 0; i < 5; i++) st.items[i] = pt ? main_pt[i] : main_en[i], st.marks[i] = 0, st.stars[i] = 0;
				memcpy(st.hints, list_hints, sizeof st.hints);
			} else memcpy(st.hints, link_hints, sizeof st.hints);
			memset(fb, 0, sizeof fb);
			ui_draw(s ? UI_SETTINGS : UI_LIST, &st);
			snprintf(path, sizeof path, "%s/theme-%02d-%s-%d.png", dir, t, ui_theme_name(t), s);
			png(path);
		}
	}
	return 0;
}
