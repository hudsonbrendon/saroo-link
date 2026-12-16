// The menu's screens, drawn from a ui_state. Layout for 320 by 240; the TV shows a little less at the edges,
// so nothing that matters sits within 8 pixels of them.
#include "ui.h"
#include <stdio.h>

#define T(en, pt) ((char *)ui_tr(en, pt))  // the SAROO's snprintf takes its text without const
#define TR2(en, pt) {en, pt}  // a text in a table: English, Portuguese (menu/tr/build.py reads these and T)

#define PANEL_Y 44
#define PANEL_H 166
#define ROW 14
#define LIST_Y (PANEL_Y + 28)  // the first row of a list
#define TAB_Y (PANEL_Y + 18)   // the Link's screens: a row of tabs above their panel
#define TAB_H (PANEL_H - 18)
#define FOOT_Y 219

static int differ(const char *a, const char *b)
{
	while (*a && *a == *b) a++, b++;
	return *a != *b;
}

static void header(const struct ui_state *st)
{
	ui_sprite(S_LOGO, 10, 6);
	ui_sprite(S_WORDMARK, 48, 8);
	int online = st->link && st->ssid;  // the Link on the Wi-Fi: the games' pages, achievements and saves reach the internet
	ui_text(50, 24, online ? T("Connected", "Conectado") : T("Disconnected", "Desconectado"), online ? P_GOLD : P_SOFT);
	int x = 310;
	if (st->clock) { ui_text_right(x, 4, st->clock, P_PALE); x -= ui_text_w(st->clock) + 8; }
	if (st->link) {
		ui_sprite(st->ra_user ? S_TROPHY : S_DISC, x - 16, 4);
		x -= 22;
		ui_sprite(!st->ssid ? S_BARS0 : st->rssi > -60 ? S_BARS4 : st->rssi > -70 ? S_BARS3 : S_BARS2, x - 11, 8);
		if (st->ip) ui_text_right(310, 22, st->ip, P_SOFT);
	}
}

// A panel with its title bar: icon, title, something on the right, and the pad's three colours.
static void panel(int y, int h, int icon, const char *title, const char *right)
{
	ui_plastic(8, y, 304, h);
	ui_rect(12, y + 4, 296, 20, P_BLACK);
	ui_sprite(icon, 16, y + 6);
	ui_text_fit(38, y + 5, title, P_PALE, right ? 240 - ui_text_w(right) : 240);
	ui_rect(288, y + 12, 5, 4, P_A); ui_rect(294, y + 12, 5, 4, P_B); ui_rect(300, y + 12, 5, 4, P_C);
	if (right) ui_text_right(282, y + 5, right, P_SOFT);
}

void ui_draw_footer(const struct ui_state *st)
{
	ui_sky_rows(FOOT_Y - 2, UI_H);
	if (st->status) { ui_text_fit(12, FOOT_Y, st->status, P_GOLD, 296); return; }
	int x = 10, right = 310;
	for (int i = 0; i < 4 && st->hints[i].button; i++) {
		const struct ui_hint *h = &st->hints[i];
		if (h->button == H_KEY) {  // a named key goes to the right
			int kw = ui_text_w(h->key) + 8, tw = ui_text_w(h->text);
			right -= kw + 6 + tw;
			ui_key(right, FOOT_Y, kw, 17, 0);
			ui_text(right + 4, FOOT_Y, h->key, P_PALE);
			ui_text(right + kw + 6, FOOT_Y, h->text, P_PALE);
			right -= 10;
		} else {
			ui_sprite(h->button == H_A ? S_A : h->button == H_B ? S_B : S_C, x, FOOT_Y + 1);
			x = ui_text(x + 18, FOOT_Y, h->text, P_PALE) + 12;
		}
	}
}

static void row_sel(int x, int y, int w)
{
	ui_frame(x, y - 1, w, ROW + 1, P_SEL, P_SEL_HI, P_SEL_LO, 1);
	ui_sprite(S_ARROW, x + 3, y + 3);
}

// The rows of a list in a box from x, w wide: what moves with the cursor.
static void rows(const struct ui_state *st, int x, int w)
{
	ui_rect(x, LIST_Y - 2, w, UI_ROWS * ROW + 3, P_SCREEN);
	for (int i = 0; i < st->n; i++) {
		int y = LIST_Y + i * ROW, tx = x + 12;
		if (i == st->cur) row_sel(x, y, w);
		if (st->marks[i]) { ui_sprite(st->marks[i] == 2 ? S_TROPHY8 : S_DISC8, tx, y + 4); tx += 12; }
		if (st->stars[i]) { ui_sprite(S_STAR8, tx, y + 4); tx += 12; }
		ui_text_fit(tx, y, st->items[i], i == st->cur ? P_GOLD : P_PALE, x + w - tx - 4);
	}
}

static void game_info(const struct ui_state *st)
{
	ui_screen(UI_COVER_X - 2, UI_COVER_Y - 2, UI_COVER_W + 4, UI_COVER_H + 4);
	if (st->cover) ui_rect(UI_COVER_X, UI_COVER_Y, UI_COVER_W, UI_COVER_H, 0);  // the layer below shows the cover
	else if (st->n) {
		ui_sprite(S_DISC, UI_COVER_X + UI_COVER_W / 2 - 8, UI_COVER_Y + UI_COVER_H / 2 - 16);
		const char *t = T("no cover", "sem capa");
		ui_text(UI_COVER_X + (UI_COVER_W - ui_text_w(t)) / 2, UI_COVER_Y + UI_COVER_H / 2 + 4, t, P_K0);
	}
	// under the list: the selected game's achievements and serial
	int y = LIST_Y + UI_ROWS * ROW + 2, x = 14;
	ui_rect(12, y, 164, 18, P_K3);
	if (st->achievements) {
		char t[24];
		snprintf(t, sizeof t, "%d", st->achievements);
		ui_sprite(S_TROPHY8, x, y + 4);
		ui_text(x + 12, y, t, P_GOLD);
	} else if (st->n && st->marks[st->cur] == 2) {  // a set, how many not known
		ui_sprite(S_TROPHY8, x, y + 4);
		ui_text(x + 12, y, "RetroAchievements", P_GOLD);
	} else if (st->link && st->n && st->marks[st->cur] == 1) ui_text(x, y, T("no achievements", "sem conquistas"), P_K0);
	if (st->serial) ui_text_right(174, y, st->serial, P_SOFT);
}

// The Link's screens share a row of tabs: L and R go from one to the next.
static void tabs(int on)
{
	static const char *const name[6][2] = {TR2("Link", "Link"), TR2("Wi-Fi", "Wi-Fi"), TR2("Trophies", "Conquistas"), TR2("Saves", "Saves"), TR2("Drive", "Drive"), TR2("Settings", "Ajustes")};
	int x = 8;
	for (int i = 0; i < 6; i++) {
		const char *t = ui_tr(name[i][0], name[i][1]);
		int w = ui_text_w(t) + 8;
		ui_key(x, PANEL_Y - 2, w, 17, i == on);
		ui_text(x + 7, PANEL_Y - 2, t, i == on ? P_GOLD : P_PALE);
		x += w + 2;
	}
}

static void line_w(int y, const char *name, const char *value, int c, int w)
{
	ui_text(18, y, name, P_SOFT);
	ui_text_fit(96, y, value, c, w);
}

static void line(int y, const char *name, const char *value, int c) { line_w(y, name, value, c, 112); }  // room for a QR

// A QR at the panel's right, with a line under it centred on it but never past the panel's edge.
static void qr(const struct ui_state *st, const char *caption)
{
	if (!st->qr_n) return;
	int s = (st->qr_n + 4) * 3 > 100 ? 2 : 3, q = (st->qr_n + 4) * s;
	ui_qr(306 - q, TAB_Y + 28, st->qr, st->qr_n, s);
	int w = ui_text_w(caption), x = 306 - q / 2 - w / 2;
	ui_text(x + w > 304 ? 304 - w : x, TAB_Y + 30 + q, caption, P_SOFT);
}

static void link_screen(const struct ui_state *st)
{
	tabs(0);
	panel(TAB_Y, TAB_H, S_CART, "SAROO Link", st->version);
	char sig[24], up[64];
	const char *u = st->update & 1 ? T("automatic", "automática") : T("by hand", "manual");
	if (st->update & 2) snprintf(up, sizeof up, T("%s is out", "%s disponível"), st->latest ? st->latest : ""), u = up;
	snprintf(sig, sizeof sig, "%d dBm", st->rssi);
	int y = TAB_Y + 30;
	line(y, T("Status", "Estado"), st->link ? T("connected", "conectado") : T("not answering", "sem resposta"), st->link ? P_A : P_BAD); y += ROW + 3;
	line(y, T("Network", "Rede"), st->ssid ? st->ssid : "-", P_PALE); y += ROW + 3;
	line(y, T("Address", "Endereço"), st->ip ? st->ip : "-", P_PALE); y += ROW + 3;
	if (st->ssid) {
		line(y, T("Signal", "Sinal"), sig, P_PALE);
		ui_sprite(st->rssi > -60 ? S_BARS4 : st->rssi > -70 ? S_BARS3 : S_BARS2, 96 + ui_text_w(sig) + 6, y + 4);
	} else line(y, T("Signal", "Sinal"), "-", P_PALE);
	y += ROW + 3;
	line(y, T("Updates", "Atualiz."), u, st->update & 2 ? P_GOLD : P_PALE); y += ROW + 3;
	line(y, T("Account", "Conta"), st->ra_user ? st->ra_user : T("signed out", "sem login"), st->ra_user ? P_GOLD : P_K0);
	qr(st, T("open on a phone", "abra no celular"));
}

static void wifi_rows(const struct ui_state *st)
{
	ui_rect(14, TAB_Y + 28, 292, TAB_H - 34, P_SCREEN);
	if (!st->nnets) ui_text(24, TAB_Y + 32, T("Searching...", "Procurando..."), P_K0);
	for (int i = 0; i < st->nnets; i++) {
		int y = TAB_Y + 30 + i * ROW;
		if (i == st->cur) row_sel(14, y, 292);
		ui_sprite(S_BARS0 + st->nets[i].level, 28, y + 3);
		ui_text_fit(46, y, st->nets[i].ssid, i == st->cur ? P_GOLD : P_PALE, 200);
		if (st->ssid && !differ(st->nets[i].ssid, st->ssid)) ui_text_right(282, y, T("in use", "em uso"), P_A);
		if (st->nets[i].lock) ui_sprite(S_LOCK8, 292, y + 4);
	}
}

static void wifi_screen(const struct ui_state *st)
{
	tabs(1);
	panel(TAB_Y, TAB_H, S_NET, T("Wi-Fi networks", "Redes Wi-Fi"), st->ssid);
	ui_screen(12, TAB_Y + 26, 296, TAB_H - 30);
	wifi_rows(st);
}

const char *const ui_keys[2][4] = {{"1234567890", "qwertyuiop", "asdfghjkl@", "zxcvbnm.-_"},
                                   {"!#$%&*()+=", "QWERTYUIOP", "ASDFGHJKL?", "ZXCVBNM,:/"}};

static void keyboard_rows(const struct ui_state *st)
{
	static const int spec_w[] = {64, 92, 64, 40};
	static const char *const name[4][2] = {TR2("Shift", "Maiúsc."), TR2("Space", "Espaço"), TR2("Delete", "Apagar"), TR2("OK", "OK")};
	ui_frame(14, PANEL_Y + 28, 292, 20, P_FIELD, P_BLACK, P_K1, 1);
	int x = ui_text_fit(20, PANEL_Y + 30, st->field, P_PALE, 270);
	ui_rect(x + 1, PANEL_Y + 33, 2, 12, P_GOLD);  // the cursor
	for (int r = 0; r < 4; r++)
		for (int k = 0; k < UI_KEY_COLS; k++) {
			int kx = 24 + k * 28, ky = PANEL_Y + 54 + r * 22, on = r == st->key_row && k == st->key_col;
			char ch[2] = {ui_keys[st->shift][r][k], 0};
			ui_key(kx, ky, 26, 20, on);
			ui_text(kx + 13 - ui_text_w(ch) / 2, ky + 1, ch, on ? P_GOLD : P_PALE);
		}
	int kx = 24, ky = PANEL_Y + 54 + 4 * 22;
	for (int i = 0; i < 4; i++) {
		int on = st->key_row == 4 && st->key_col == i;
		const char *t = ui_tr(name[i][0], name[i][1]);
		ui_key(kx, ky, spec_w[i], 20, on || (i == 0 && st->shift));
		ui_text(kx + spec_w[i] / 2 - ui_text_w(t) / 2, ky + 1, t, on ? P_GOLD : i == 3 ? P_A : P_PALE);
		kx += spec_w[i] + 6;
	}
}

static void ra_screen(const struct ui_state *st)
{
	tabs(2);
	panel(TAB_Y, TAB_H, S_TROPHY, "RetroAchievements", "softcore");
	char pts[16], games[40];
	snprintf(pts, sizeof pts, "%d", st->ra_points);
	snprintf(games, sizeof games, T("%d of %d", "%d de %d"), st->ra_games, st->games_total);
	int y = TAB_Y + 30;
	line(y, T("Account", "Conta"), st->ra_user ? st->ra_user : T("signed out", "sem login"), st->ra_user ? P_GOLD : P_K0); y += ROW + 3;
	if (st->ra_user) { line(y, T("Points", "Pontos"), pts, P_PALE); y += ROW + 3; }
	if (st->games_total) { line(y, T("Games", "Jogos"), games, P_PALE); y += ROW + 3; }
	if (st->ra_user) {
		ui_text(18, y + 4, T("Unlocks show over the game,", "As conquistas aparecem por"), P_K0); y += ROW;
		ui_text(18, y + 4, T("on the TV.", "cima do jogo, na TV."), P_K0);
	} else {  // the QR is the Link's page: signing in there needs no typing on the TV
		ui_text(18, y + 4, T("Scan to sign in on the", "Aponte a câmera e entre"), P_PALE); y += ROW;
		ui_text(18, y + 4, T("Link's page, from a phone.", "pela página do Link."), P_PALE); y += ROW + 4;
		ui_text(18, y + 4, T("Or press A and type here.", "Ou aperte A e digite aqui."), P_K0);
	}
	qr(st, st->ra_user ? T("your profile", "seu perfil") : T("sign in by phone", "entre pelo celular"));
}

static void saves_rows(const struct ui_state *st)
{
	ui_rect(14, TAB_Y + 28, 292, TAB_H - 34, P_SCREEN);
	if (!st->nsaves) ui_text(24, TAB_Y + 32, T("No saves on the card yet.", "Nenhum save no cartão ainda."), P_K0);
	for (int i = 0; i < st->nsaves; i++) {
		int y = TAB_Y + 30 + i * ROW;
		char b[48];
		if (i == st->cur) row_sel(14, y, 292);
		ui_text_fit(28, y, st->saves[i].name, i == st->cur ? P_GOLD : P_PALE, 118);
		snprintf(b, sizeof b, "%d %s", st->saves[i].blocks, st->saves[i].blocks == 1 ? T("block", "bloco") : T("blocks", "blocos"));
		ui_text_right(214, y, b, P_SOFT);
		if (st->saves[i].when) ui_text_right(302, y, st->saves[i].when, P_K0);
	}
}

static void saves_screen(const struct ui_state *st)
{
	char right[32];
	snprintf(right, sizeof right, "%d KB", st->save_bytes / 1024);
	tabs(3);
	panel(TAB_Y, TAB_H, S_SAVE, T("Saves on the card", "Saves do cartão"), st->save_bytes ? right : 0);
	ui_screen(12, TAB_Y + 26, 296, TAB_H - 30);
	saves_rows(st);
}

// Settings: one row per setting, < value > on the right; Language counts at once, the rest from the next power-on.
static void settings_rows(const struct ui_state *st)
{
	static const char *const name[6][2] = {TR2("Language", "Idioma"), TR2("Theme", "Tema"), TR2("Game order", "Ordem dos jogos"),
	                                       TR2("Menu music", "Música do menu"), TR2("Menu picture", "Fundo do menu"), TR2("Firmware updates", "Atualização")};
	const char *v[6] = {st->lang_name, st->theme_name ? st->theme_name : "Saturn", "-", "-", "-", "-"};
	if (st->card_known) {
		// the music is "ligada", the picture "ligado": a text each (ui_tr looks a pair up), though English says both the same
		static const char *const order[3][2] = {TR2("as on the card", "como no cartão"), TR2("A to Z", "A a Z"), TR2("Z to A", "Z a A")};
		static const char *const file[3][2] = {TR2("none on the card", "nenhuma no cartão"), TR2("on", "ligada"), TR2("off", "desligada")};
		static const char *const pic[3][2] = {TR2("none on the card", "nenhum no cartão"), TR2("on", "ligado"), TR2("off", "desligado")};
		const char *const *o = order[st->card[0] > 2 ? 2 : st->card[0]], *const *f = file[st->card[2] > 2 ? 0 : st->card[2]], *const *p = pic[st->card[3] > 2 ? 0 : st->card[3]];
		v[2] = ui_tr(o[0], o[1]);
		v[3] = ui_tr(f[0], f[1]);
		v[4] = ui_tr(p[0], p[1]);
		v[5] = st->card[1] ? T("automatic", "automática") : T("off", "desligada");
	}
	ui_rect(14, TAB_Y + 28, 292, TAB_H - 34, P_SCREEN);
	for (int i = 0; i < 6; i++) {
		int y = TAB_Y + 29 + i * (ROW + 2), w = ui_text_w(v[i]), on = i == st->cur;
		if (on) row_sel(14, y, 292);
		ui_text(28, y, ui_tr(name[i][0], name[i][1]), on ? P_GOLD : P_SOFT);
		if (on) ui_text(290 - w - 14, y, "<", P_SOFT);
		ui_text(290 - w, y, v[i], on ? P_PALE : P_SOFT);
		if (on) ui_text(294, y, ">", P_SOFT);
	}
	int y = TAB_Y + 29 + 6 * (ROW + 2) + 2;  // the order and the updates are read by the SAROO only as it powers on
	ui_text_fit(18, y, st->cur != 2 && st->cur != 5 ? T("Applies now, and is saved on the card.", "Vale na hora e fica salvo no cartão.")
	                                : T("Saved on the card, for the next power-on.", "Fica no cartão; vale quando ligar de novo."), P_K0, 284);
}

static void settings_screen(const struct ui_state *st)
{
	tabs(5);
	panel(TAB_Y, TAB_H, S_SYSTEM, T("Settings", "Ajustes"), 0);
	ui_screen(12, TAB_Y + 26, 296, TAB_H - 30);
	settings_rows(st);
}

// Time played: "3 h 05 min", "12 min"
static void played_time(char *out, int n, int secs)
{
	if (secs >= 3600) snprintf(out, n, "%d h %02d min", secs / 3600, secs / 60 % 60);
	else snprintf(out, n, "%d min", secs / 60);
}

// One game of the list: a favourite, its expansion memory, its cover, its cheats, what it is, taking it off the card.
#define GAME_ROWS 6
static void game_rows(const struct ui_state *st)
{
	static const char *const ram[3] = {0, "1 MB", "4 MB"};
	static const char *const name[GAME_ROWS][2] = {TR2("Favourite", "Favorito"), TR2("Expansion RAM", "Memória extra"), TR2("Cover", "Capa"),
	                                               TR2("Cheats", "Trapaças"), TR2("About the game", "Sobre o jogo"), TR2("Remove from the card", "Apagar do cartão")};
	static const char *const help[GAME_ROWS][2][2] = {
		{TR2("A marks it with a star in the list.", "A marca com uma estrela na lista."), {0, 0}},
		{TR2("The RAM cartridge the game wants.", "O cartucho de RAM que o jogo pede."), TR2("Counts from its next start.", "Vale da próxima vez que abrir.")},
		{TR2("A removes it. A new one: by the web page.", "A tira. Uma nova: pela página web."), TR2("Gone at the next power-on.", "Some quando ligar de novo.")},
		{TR2("Action Replay codes, written into the game", "Códigos Action Replay, escritos no jogo"), TR2("while it runs. Its achievements wait.", "enquanto ele roda. As conquistas esperam.")},
		{TR2("What Wikipedia says of it.", "O que a Wikipedia diz dele."), {0, 0}},
		{TR2("The folder and every file in it.", "A pasta e todos os arquivos dela."), {0, 0}},
	};
	char cheats[32], t[48], when[64];
	const char *v[GAME_ROWS];
	v[0] = !st->game_known ? "-" : st->game_fav ? T("yes", "sim") : T("no", "não");
	v[1] = !st->game_known ? "-" : st->game_exmem == 1 || st->game_exmem == 2 ? ram[st->game_exmem] : T("none", "nenhuma");
	v[2] = !st->game_known ? "-" : st->game_cover ? T("on the card", "no cartão") : T("none", "nenhuma");
	if (st->game_cheats) snprintf(cheats, sizeof cheats, T("%d of %d on", "%d de %d ligadas"), st->game_on, st->game_cheats);
	v[3] = !st->game_known ? "-" : st->game_cheats ? cheats : T("none", "nenhuma");
	v[4] = "Wikipedia";
	v[5] = 0;
	ui_rect(14, PANEL_Y + 30, 292, PANEL_H - 36, P_SCREEN);
	int y = PANEL_Y + 32;
	if (st->game_gid && st->game_gid[0]) ui_text(18, y, st->game_gid, P_SOFT);
	if (st->game_known) {  // time played, when it last started
		played_time(t, sizeof t, st->game_secs);
		if (!st->game_secs && !(st->game_last && st->game_last[0])) snprintf(when, sizeof when, "%s", T("never played", "nunca jogado"));
		else if (st->game_last && st->game_last[0]) snprintf(when, sizeof when, "%s, %s", t, st->game_last);
		else snprintf(when, sizeof when, "%s", t);
		ui_text_right(302, y, when, P_SOFT);
	}
	y += ROW + 2;
	for (int i = 0; i < GAME_ROWS; i++, y += ROW) {
		int on = i == st->cur, tx = 28;
		if (on) row_sel(14, y, 292);
		if (i == 0 && st->game_fav) ui_sprite(S_STAR8, tx, y + 4), tx += 12;
		ui_text(tx, y, ui_tr(name[i][0], name[i][1]), on ? (i == 5 ? P_B : P_GOLD) : P_SOFT);
		if (!v[i]) continue;
		int w = ui_text_w(v[i]), arrows = on && i == 1;
		if (arrows) ui_text(290 - w - 14, y, "<", P_SOFT);
		ui_text(290 - w, y, v[i], on ? P_PALE : P_SOFT);
		if (arrows || (on && (i == 3 || i == 4))) ui_text(294, y, ">", P_SOFT);
	}
	y += 2;
	int r = st->cur < GAME_ROWS ? st->cur : 0;
	ui_text_fit(18, y, ui_tr(help[r][0][0], help[r][0][1]), P_K0, 284);
	if (help[r][1][0]) ui_text_fit(18, y + ROW, ui_tr(help[r][1][0], help[r][1][1]), P_K0, 284);
}

static void game_screen(const struct ui_state *st)
{
	panel(PANEL_Y, PANEL_H, S_DISC, st->game_name ? st->game_name : "", T("options", "opções"));
	ui_screen(12, PANEL_Y + 28, 296, PANEL_H - 32);
	game_rows(st);
}

// A game's cheats (kept on the Link, switched on and off here), or the lists found for it to pick one from.
#define CHEAT_ROWS 8
static void cheats_rows(const struct ui_state *st)
{
	ui_rect(14, PANEL_Y + 30, 292, PANEL_H - 36, P_SCREEN);
	int y = PANEL_Y + 32;
	if (st->cheats_state == 0) {  // CHEATS_NONE
		ui_text(18, y, T("No cheats kept for this game yet.", "Nenhuma trapaça guardada pra esse jogo."), P_PALE); y += ROW + 6;
		ui_text(18, y, T("Press X to look them up in", "Aperte X pra procurar nas listas"), P_SOFT); y += ROW;
		ui_text(18, y, T("libretro-database's lists, or type", "da libretro-database, ou digite"), P_SOFT); y += ROW;
		ui_text(18, y, T("them on the Link's page.", "os códigos na página do Link."), P_SOFT);
		return;
	}
	for (int i = 0; i < CHEAT_ROWS && st->top + i < st->ncheats; i++, y += ROW) {
		int k = st->top + i, on = k == st->cur;
		if (on) row_sel(14, y, 292);
		if (st->cheats_state == 1) {  // CHEATS_LIST
			const char *v = st->cheats[k].on ? T("on", "ligada") : T("off", "desligada");
			ui_text_fit(28, y, st->cheats[k].name, on ? P_GOLD : P_PALE, 240 - ui_text_w(v));
			ui_text_right(302, y, v, st->cheats[k].on ? P_A : P_K0);
		} else ui_text_fit(28, y, st->cheats[k].name, on ? P_GOLD : P_PALE, 270);
	}
	y = PANEL_Y + 32 + CHEAT_ROWS * ROW + 4;
	if (st->ncheats > CHEAT_ROWS) {
		char n[16];
		snprintf(n, sizeof n, "%d/%d", st->cur + 1, st->ncheats);
		ui_text_right(302, y, n, P_K0);
	}
	ui_text_fit(18, y, st->cheats_state == 1 ? T("On ones go into the game as it runs.", "As ligadas vão pro jogo enquanto ele roda.")
	                                         : T("A adds it, every cheat off.", "A adiciona, todas desligadas."), P_K0, st->ncheats > CHEAT_ROWS ? 240 : 284);
}

static void cheats_screen(const struct ui_state *st)
{
	panel(PANEL_Y, PANEL_H, S_DISC, st->game_name ? st->game_name : "", st->cheats_state == 2 ? T("lists found", "listas achadas") : T("cheats", "trapaças"));
	ui_screen(12, PANEL_Y + 28, 296, PANEL_H - 32);
	cheats_rows(st);
}

// What the game is: Wikipedia's summary, a page at a time.
#define ABOUT_ROWS 7
static void about_rows(const struct ui_state *st)
{
	ui_rect(14, PANEL_Y + 30, 292, PANEL_H - 36, P_SCREEN);
	int y = PANEL_Y + 32;
	if (st->about_state != 1) {  // ABOUT_FOUND
		ui_text(18, y, st->about_state == 0 ? T("Looking it up on Wikipedia...", "Procurando na Wikipedia...") : st->about_state == 2 ? T("Wikipedia has nothing on it.", "A Wikipedia não tem nada sobre ele.") : T("Wikipedia did not answer.", "A Wikipedia não respondeu."), P_K0);
		return;
	}
	ui_text_fit(18, y, st->about_title, P_GOLD, 284);
	int n = ui_wrap(18, y + ROW + 4, 284, ROW, st->about_text, P_PALE, st->top, ABOUT_ROWS);
	y = PANEL_Y + 32 + (ABOUT_ROWS + 1) * ROW + 4;
	if (n > ABOUT_ROWS) {
		char p[16];
		snprintf(p, sizeof p, "%d/%d", st->top / ABOUT_ROWS + 1, (n + ABOUT_ROWS - 1) / ABOUT_ROWS);
		ui_text_right(302, y, p, P_K0);
	}
	ui_text(18, y, "Wikipedia, CC BY-SA 4.0", P_K0);  // the text's licence
}

// A game's sheet (A on the list): what it is, beside its video or its cover in the box the list shows covers in.
#define SHEET_ROWS 7
static void sheet_rows(const struct ui_state *st)
{
	int x = 18, w = UI_COVER_X - 12 - x, y = LIST_Y;
	char t[48];
	ui_rect(14, LIST_Y - 2, UI_COVER_X - 20, PANEL_H - 32, P_SCREEN);
	if (st->game_known) {
		played_time(t, sizeof t, st->game_secs);
		ui_text_fit(x, y, st->game_secs || (st->game_last && st->game_last[0]) ? t : T("never played", "nunca jogado"), P_SOFT, w - 40);
	}
	if (st->game_total || st->achievements) {  // unlocked of all once played with the Link, else how many there are
		if (st->game_total) snprintf(t, sizeof t, "%d/%d", st->game_unlocked, st->game_total);
		else snprintf(t, sizeof t, "%d", st->achievements);
		ui_text_right(x + w, y, t, P_GOLD);
		ui_sprite(S_TROPHY8, x + w - ui_text_w(t) - 12, y + 4);
	}
	y += ROW + 4;
	if (st->about_state != 1) {  // ABOUT_FOUND
		ui_wrap(x, y, w, ROW, st->about_state == 0 ? T("Looking it up on Wikipedia...", "Procurando na Wikipedia...") : st->about_state == 2 ? T("Wikipedia has nothing on it.", "A Wikipedia não tem nada sobre ele.") : T("Wikipedia did not answer.", "A Wikipedia não respondeu."), P_K0, 0, SHEET_ROWS);
		return;
	}
	int n = ui_wrap(x, y, w, ROW, st->about_text, P_PALE, st->top, SHEET_ROWS);
	y += SHEET_ROWS * ROW + 2;
	ui_text_fit(x, y, st->about_source ? st->about_source : "Wikipedia, CC BY-SA", P_K0, n > SHEET_ROWS ? w - 30 : w);  // the text's licence
	if (n > SHEET_ROWS) {
		snprintf(t, sizeof t, "%d/%d", st->top / SHEET_ROWS + 1, (n + SHEET_ROWS - 1) / SHEET_ROWS);
		ui_text_right(x + w, y, t, P_K0);
	}
}

static void sheet_screen(const struct ui_state *st)
{
	panel(PANEL_Y, PANEL_H, S_DISC, st->game_name ? st->game_name : "", st->sheet_pos);
	ui_screen(12, LIST_Y - 4, UI_COVER_X - 16, PANEL_H - 28);
	ui_screen(UI_COVER_X - 2, UI_COVER_Y - 2, UI_COVER_W + 4, UI_COVER_H + 4);
	if (st->media) ui_rect(UI_COVER_X, UI_COVER_Y, UI_COVER_W, UI_COVER_H, 0);  // the layer below shows the video or the cover
	else {
		const char *t = T("no cover", "sem capa");
		ui_sprite(S_DISC, UI_COVER_X + UI_COVER_W / 2 - 8, UI_COVER_Y + UI_COVER_H / 2 - 16);
		ui_text(UI_COVER_X + (UI_COVER_W - ui_text_w(t)) / 2, UI_COVER_Y + UI_COVER_H / 2 + 4, t, P_K0);
	}
	sheet_rows(st);
}

static void about_screen(const struct ui_state *st)
{
	panel(PANEL_Y, PANEL_H, S_DISC, st->game_name ? st->game_name : "", T("about", "sobre"));
	ui_screen(12, PANEL_Y + 28, 296, PANEL_H - 32);
	about_rows(st);
}

// Google Drive: sign in with a code typed on a phone (the QR opens the page), then the copies go up by themselves.
// What the Drive is at, as drive.cpp says it.
static const char *busy(const char *s)
{
	return s[0] == 's' ? T("sending", "enviando") : s[0] == 'l' ? T("listing", "listando") : s[0] == 'r' ? T("restoring", "restaurando") : s;
}

static void drive_screen(const struct ui_state *st)
{
	char n[16], s[64];
	int y = TAB_Y + 30;
	tabs(4);
	int on = st->drive_state == 3;  // the account in the title bar: the QR of its folder takes the panel's right
	const char *who = on && st->drive_account && st->drive_account[0] ? st->drive_account : 0;
	int alone = who && ui_text_w(who) + ui_text_w("Google Drive") > 236;  // a long address: whole, in the title's place
	panel(TAB_Y, TAB_H, S_SAVE, alone ? who : "Google Drive", alone || !on ? 0 : who ? who : T("connected", "conectado"));
	switch (st->drive_state) {
	case 2:  // DRIVE_CODE
		ui_text(18, y, T("On a phone, open", "No celular, abra"), P_SOFT); y += ROW;
		ui_text(18, y, "google.com/device", P_PALE); y += ROW + 4;
		ui_text(18, y, T("and type this code:", "e digite este código:"), P_SOFT); y += ROW + 4;
		ui_frame(16, y, 150, 22, P_FIELD, P_BLACK, P_K1, 1);
		ui_text(24, y + 2, st->drive_code ? st->drive_code : "", P_GOLD); y += 30;
		ui_text(18, y, T("Waiting for Google...", "Esperando o Google..."), P_K0);
		qr(st, T("scan to open", "aponte a câmera"));
		break;
	case 3:  // DRIVE_ON
		snprintf(n, sizeof n, "%d", st->drive_copies);
		qr(st, T("open the folder", "abra a pasta"));
		line(y, T("Last copy", "Atualizado"), st->drive_last && st->drive_last[0] ? st->drive_last : "-", P_PALE); y += ROW + 3;
		snprintf(s, sizeof s, T("%d in the copy", "%d na cópia"), st->drive_saves);
		line(y, T("Saves", "Saves"), s, P_PALE); y += ROW + 3;
		snprintf(s, sizeof s, T("%s in the Drive", "%s no Drive"), n);
		line(y, T("Copies", "Cópias"), s, P_PALE); y += ROW + 3;
		if (st->drive_busy && st->drive_busy[0]) { line(y, T("Now", "Agora"), busy(st->drive_busy), P_A); break; }
		ui_text(18, y + 4, T("A copy goes up by itself", "Uma cópia sobe sozinha"), P_K0); y += ROW;
		ui_text(18, y + 4, T("when a game starts.", "quando um jogo abre."), P_K0);
		break;
	case 1:  // DRIVE_ASKING
		ui_text(18, y, T("Asking Google for a code...", "Pedindo um código ao Google..."), P_PALE);
		break;
	default:  // DRIVE_OFF, DRIVE_ERROR
		if (st->drive_state == 4) { ui_text_fit(18, y, st->drive_error && st->drive_error[0] ? st->drive_error : T("Something went wrong.", "Algo deu errado."), P_BAD, 284); y += ROW + 6; }
		ui_text(18, y, T("Your saves, copied by", "Seus saves, copiados"), P_PALE); y += ROW;
		ui_text(18, y, T("themselves to your Drive.", "sozinhos pro seu Drive."), P_PALE); y += ROW + 6;
		ui_text(18, y, T("Scan to link the account", "Aponte a câmera e vincule"), P_SOFT); y += ROW;
		ui_text(18, y, T("on the Link's page.", "a conta na página do Link."), P_SOFT); y += ROW + 6;
		ui_text(18, y, T("Or press A: a code here.", "Ou aperte A: código aqui."), P_K0);
		qr(st, T("link by phone", "vincule pelo celular"));
	}
}

// Only the header (clock, signal, address): what the Link changes while a screen is up.
void ui_draw_header(const struct ui_state *st)
{
	ui_sky_rows(0, PANEL_Y - 2);
	header(st);
}

void ui_draw_rows(int screen, const struct ui_state *st)
{
	switch (screen) {
	case UI_LIST: rows(st, 12, 296); break;
	case UI_GAMES: rows(st, 12, 164); game_info(st); break;
	case UI_WIFI: wifi_rows(st); break;
	case UI_SAVES: saves_rows(st); break;
	case UI_KEYBOARD: keyboard_rows(st); break;
	case UI_SETTINGS: settings_rows(st); break;
	case UI_GAME: game_rows(st); break;
	case UI_CHEATS: cheats_rows(st); break;
	case UI_ABOUT: about_rows(st); break;
	case UI_SHEET: sheet_rows(st); break;
	default: ui_draw(screen, st); return;
	}
}

void ui_draw(int screen, const struct ui_state *st)
{
	ui_sky();
	header(st);
	switch (screen) {
	case UI_LIST:
		panel(PANEL_Y, PANEL_H, st->icon, st->title, st->right);
		ui_screen(10, LIST_Y - 4, 300, PANEL_H - (LIST_Y - PANEL_Y) + 2);
		rows(st, 12, 296);
		if (st->note) ui_text_fit(16, PANEL_Y + PANEL_H - 22, st->note, P_K0, 288);
		break;
	case UI_GAMES:
		panel(PANEL_Y, PANEL_H, S_DISC, st->title, st->right);
		ui_screen(10, LIST_Y - 4, 168, PANEL_H - (LIST_Y - PANEL_Y) + 2);
		rows(st, 12, 164);
		game_info(st);
		break;
	case UI_LINK: link_screen(st); break;
	case UI_WIFI: wifi_screen(st); break;
	case UI_RA: ra_screen(st); break;
	case UI_SAVES: saves_screen(st); break;
	case UI_SETTINGS: settings_screen(st); break;
	case UI_GAME: game_screen(st); break;
	case UI_CHEATS: cheats_screen(st); break;
	case UI_ABOUT: about_screen(st); break;
	case UI_SHEET: sheet_screen(st); break;
	case UI_DRIVE: drive_screen(st); break;
	case UI_KEYBOARD:
		panel(PANEL_Y, PANEL_H, S_NET, st->field_label, 0);
		keyboard_rows(st);
		break;
	}
	ui_draw_footer(st);
}
