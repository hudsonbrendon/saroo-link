// The SAROO menu's look. See ui.h.
#include "ui.h"

unsigned char *ui_fb;
int ui_pitch = UI_W;

void ui_rect(int x, int y, int w, int h, int c)
{
	if (x < 0) w += x, x = 0;
	if (y < 0) h += y, y = 0;
	if (x + w > UI_W) w = UI_W - x;
	if (y + h > UI_H) h = UI_H - y;
	for (int j = 0; j < h; j++) {
		unsigned char *p = ui_fb + (y + j) * ui_pitch + x;
		for (int i = 0; i < w; i++) p[i] = c;
	}
}

void ui_frame(int x, int y, int w, int h, int fill, int hi, int lo, int deep)
{
	ui_rect(x + 1, y, w - 2, h, P_INK);
	ui_rect(x, y + 1, w, h - 2, P_INK);
	ui_rect(x + 1, y + 1, w - 2, h - 2, fill);
	ui_rect(x + 1, y + 1, w - 2, 1, hi);
	ui_rect(x + 1, y + 1, 1, h - 2, hi);
	ui_rect(x + 2, y + h - 1 - deep, w - 3, deep, lo);
	ui_rect(x + w - 2, y + 2, 1, h - 3, lo);
}

void ui_plastic(int x, int y, int w, int h) { ui_frame(x, y, w, h, P_K3, P_K1, P_K5, 1); }
void ui_screen(int x, int y, int w, int h) { ui_frame(x, y, w, h, P_SCREEN, P_BLACK, P_SCREEN_LO, 1); }
void ui_key(int x, int y, int w, int h, int down)
{
	if (down) ui_frame(x, y, w, h, P_SEL, P_SEL_LO, P_SEL_HI, 1);
	else ui_frame(x, y, w, h, P_K1, P_K0, P_K4, 2);
}

int ui_sky_clear;

// Rows y0 to y1 (not included) of the backdrop.
void ui_sky_rows(int y0, int y1)
{
	static const unsigned char bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
	if (ui_sky_clear) { ui_rect(0, y0, UI_W, y1 - y0, 0); return; }
	for (int j = y0; j < y1; j++) {
		int at16 = j * (P_SKY_N - 1) * 16 / UI_H;  // position between two steps, in sixteenths
		unsigned char *p = ui_fb + j * ui_pitch;
		for (int i = 0; i < UI_W; i++) {
			int k = at16 / 16 + ((at16 & 15) > bayer[j & 3][i & 3]);
			p[i] = P_SKY + (k < P_SKY_N ? k : P_SKY_N - 1);
		}
	}
}

void ui_sky(void) { ui_sky_rows(0, UI_H); }

void ui_sprite(int id, int x, int y)
{
	const unsigned char *s = ui_sprites[id].px;
	for (int j = 0; j < ui_sprites[id].h; j++)
		for (int i = 0; i < ui_sprites[id].w; i++, s++)
			if (*s && x + i >= 0 && x + i < UI_W && y + j >= 0 && y + j < UI_H)
				ui_fb[(y + j) * ui_pitch + x + i] = *s;
}

// UTF-8 to a code point (up to 0xFFFF); broken sequences are '?'.
static int next_char(const char **s)
{
	const unsigned char *p = (const unsigned char *)*s;
	int c = *p++;
	if (c >= 0x80) {
		if ((c & 0xe0) == 0xc0 && (p[0] & 0xc0) == 0x80) c = ((c & 0x1f) << 6) | (*p++ & 0x3f);
		else if ((c & 0xf0) == 0xe0 && (p[0] & 0xc0) == 0x80 && (p[1] & 0xc0) == 0x80)
			c = ((c & 0x0f) << 12) | ((p[0] & 0x3f) << 6) | (p[1] & 0x3f), p += 2;
		else { while ((*p & 0xc0) == 0x80) p++; c = '?'; }
	}
	*s = (const char *)p;
	return (c < 0x20 || (c >= 0x7f && c < 0xa0)) ? '?' : c;
}

// Jersey 10 draws Latin-1 and font_extra; anything else (Cyrillic, Greek, kana, hanzi...) goes to ui_wide, which the menu
// answers with the SAROO's own fonts. y is the top of the line's box (FONT_H tall).
static int glyph(int x, int y, int ch, int c, int draw)
{
	if (ch > 0xff) {
		int i = 0;
		while (i < FONT_EXTRA && font_extra[i] != ch) i++;
		if (i == FONT_EXTRA) return ui_wide(x, y, ch, c, draw);
		ch = 0x100 + i;
	}
	const unsigned short *rows = font_rows[ch - 0x20];
	if (draw)
		for (int j = 0; j < FONT_H; j++)
			for (int i = 0; i < 16 && (unsigned short)(rows[j] << i); i++)
				if (rows[j] & (0x8000 >> i)) ui_rect(x + i, y + j, 1, 1, c);
	return font_w[ch - 0x20];
}

int ui_text(int x, int y, const char *s, int c)
{
	while (*s) x += glyph(x, y, next_char(&s), c, 1);
	return x;
}

int ui_text_w(const char *s)
{
	int w = 0;
	while (*s) w += glyph(0, 0, next_char(&s), 0, 0);
	return w;
}

int ui_text_fit(int x, int y, const char *s, int c, int max_w)
{
	if (ui_text_w(s) <= max_w) return ui_text(x, y, s, c);
	int end = x + max_w - ui_text_w("...");
	while (*s) {
		const char *at = s;
		int ch = next_char(&s), w = glyph(0, 0, ch, 0, 0);
		if (x + w > end) { s = at; break; }
		x += glyph(x, y, ch, c, 1);
	}
	return ui_text(x, y, "...", c);
}

void ui_text_right(int right, int y, const char *s, int c) { ui_text(right - ui_text_w(s), y, s, c); }

int ui_wrap(int x, int y, int w, int lh, const char *s, int c, int skip, int rows)
{
	int n = 0;
	while (*s) {
		const char *p = s, *space = 0, *end, *next;
		int width = 0;
		while (*p && *p != '\n') {
			const char *at = p;
			int ch = next_char(&p), gw = glyph(0, 0, ch, 0, 0);
			if (width + gw > w && at != s) { p = at; break; }
			if (ch == ' ') space = at;
			width += gw;
		}
		end = next = p;
		if (*p == '\n') next = p + 1;
		else if (*p && space) end = space, next = space + 1;
		if (n >= skip && n < skip + rows)
			for (int tx = x; s < end;) tx += glyph(tx, y + (n - skip) * lh, next_char(&s), c, 1);
		n++;
		s = next;
	}
	return n;
}

void ui_qr(int x, int y, const unsigned char *m, int n, int scale)
{
	ui_rect(x, y, (n + 4) * scale, (n + 4) * scale, P_PALE);  // the quiet zone, two modules
	for (int j = 0; j < n; j++)
		for (int i = 0; i < n; i++)
			if (m[j * n + i]) ui_rect(x + (i + 2) * scale, y + (j + 2) * scale, scale, scale, P_INK);
}

// ---------------------------------------------------------------- texts

int ui_lang = 1;
const unsigned char *ui_tr_table;

static unsigned int be32(const unsigned char *p) { return (unsigned int)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

const char *ui_tr(const char *en, const char *pt)
{
	const unsigned char *t = ui_tr_table;
	if (ui_lang == 2) return pt;
	if (ui_lang == 1 || !t || be32(t) != 0x4c545231 || be32(t + 4) != (unsigned int)ui_lang) return en;
	unsigned int h = 2166136261u;  // FNV-1a of the English, a zero, the Portuguese: "on" is "ligada" here and "ligado" there
	for (const char *p = en; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
	h *= 16777619u;
	for (const char *p = pt; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
	int lo = 0, hi = (int)(be32(t + 8) & 0x3ff) - 1;
	while (lo <= hi) {
		int mid = (lo + hi) / 2;
		unsigned int at = be32(t + 12 + mid * 8), off = be32(t + 16 + mid * 8);
		if (at == h) return off < UI_TR_MAX ? (const char *)t + off : en;
		if (at < h) lo = mid + 1;
		else hi = mid - 1;
	}
	return en;
}

// ---------------------------------------------------------------- themes

// A theme is the menu's own palette with six colours of its own (red, green, blue): the backdrop's top and bottom,
// the selection, the accent, the text, and a tint for the panels' greys (128: as they are).
static const struct { const char *name; unsigned char c[6][3]; } themes[UI_THEMES - 1] = {
	{"Neon", {{42, 8, 69}, {10, 0, 20}, {192, 22, 122}, {0, 240, 255}, {245, 235, 255}, {128, 112, 140}}},
	{"Sunset", {{168, 58, 26}, {42, 10, 46}, {184, 67, 31}, {255, 210, 62}, {255, 240, 225}, {140, 120, 112}}},
	{"Forest", {{31, 107, 58}, {6, 24, 14}, {47, 125, 50}, {200, 230, 74}, {236, 245, 230}, {112, 136, 112}}},
	{"Ocean", {{14, 90, 138}, {3, 18, 31}, {15, 111, 168}, {95, 224, 255}, {230, 242, 250}, {108, 124, 144}}},
	{"Cherry", {{138, 18, 48}, {26, 3, 8}, {176, 30, 60}, {255, 176, 192}, {255, 236, 240}, {144, 112, 118}}},
	{"Grape", {{74, 42, 138}, {14, 6, 32}, {106, 63, 192}, {224, 176, 255}, {242, 234, 255}, {124, 112, 148}}},
	{"Amber", {{42, 26, 0}, {5, 3, 0}, {122, 74, 0}, {255, 176, 0}, {255, 200, 96}, {144, 124, 96}}},
	{"Matrix", {{0, 40, 10}, {0, 4, 0}, {0, 96, 32}, {64, 255, 96}, {160, 255, 170}, {104, 140, 108}}},
	{"Mono", {{58, 58, 58}, {10, 10, 10}, {90, 90, 90}, {255, 255, 255}, {240, 240, 240}, {132, 132, 118}}},
	{"Ice", {{64, 128, 176}, {12, 36, 64}, {58, 122, 184}, {255, 255, 255}, {240, 250, 255}, {116, 128, 148}}},
	{"Lava", {{192, 42, 10}, {26, 4, 0}, {208, 74, 16}, {255, 224, 96}, {255, 240, 224}, {148, 116, 104}}},
	{"Pocket", {{48, 98, 48}, {15, 56, 15}, {48, 98, 48}, {155, 188, 15}, {155, 188, 15}, {110, 140, 90}}},
};

const char *ui_theme_name(int n) { return n > 0 && n < UI_THEMES ? themes[n - 1].name : "Saturn"; }

// k/n of the way from a to b, as a CRAM colour.
static unsigned int mix(const unsigned char *a, const unsigned char *b, int k, int n)
{
	unsigned int v = 0;
	for (int i = 2; i >= 0; i--) v = v << 8 | (unsigned char)(a[i] + (b[i] - a[i]) * k / n);
	return v;
}

void ui_theme(int n, unsigned int *out)
{
	static const unsigned char black[3] = {0, 0, 0}, white[3] = {255, 255, 255};
	static const unsigned char grey[] = {P_K0, P_K1, P_K2, P_K3, P_K4, P_K5, P_SCREEN, P_SCREEN_LO, P_FIELD};
	for (int i = 0; i < UI_PALETTE_N; i++) out[i] = ui_palette[i];
	if (n <= 0 || n >= UI_THEMES) return;
	const unsigned char (*c)[3] = themes[n - 1].c;
	for (int k = 0; k < P_SKY_N; k++) out[P_SKY + k] = mix(c[0], c[1], k, P_SKY_N - 1);
	out[P_SEL] = out[P_SEL - 1] = mix(c[2], c[2], 0, 1);
	out[P_SEL_HI] = mix(c[2], white, 1, 4);
	out[P_SEL_LO] = mix(c[2], black, 1, 2);
	out[P_GOLD] = mix(c[3], c[3], 0, 1);
	out[P_GOLD2] = mix(c[3], black, 1, 4);
	out[P_PALE] = mix(c[4], c[4], 0, 1);
	out[P_SOFT] = mix(c[4], black, 1, 4);
	for (unsigned i = 0; i < sizeof grey; i++) {
		unsigned int was = ui_palette[grey[i]], v = 0;
		for (int ch = 2; ch >= 0; ch--) {
			unsigned int x = (was >> (ch * 8) & 255) * c[5][ch] / 128;
			v = v << 8 | (x > 255 ? 255 : x);
		}
		out[grey[i]] = v;
	}
}
