// What a game is, for the TV: Wikipedia's summary of it, found as the page finds it (firmware/web/index.html's
// about_show): a search in the TV's language and in English, the page for the game's name (about_pick); one found
// only in English is followed to its page in the TV's language when there is one. Plain C++, so tools/about_test.cpp runs it on a computer.
#pragma once
#include <string>
#include <vector>

#include "cheats_text.h"  // cheat_words: names compared by their words

// The Wikipedia of each of the SAROO's languages (its lang_id order: language.c's lang_list).
inline const char *about_site(unsigned lang) {
    static const char *const site[] = {"zh", "en", "pt", "ja", "fr", "ru", "zh", "de", "es", "it", "pl", "sv", "el", "ro"};
    return lang < sizeof site / sizeof *site ? site[lang] : "en";
}

// The string after "key": from at on, unescaped (UTF-8); at moves past it. False when there is none.
inline bool about_field(const std::string &body, const char *key, size_t &at, std::string &out) {
    std::string k = std::string("\"") + key + "\":";
    size_t p = body.find(k, at);
    if (p == std::string::npos) return false;
    p += k.size();
    while (p < body.size() && body[p] == ' ') p++;
    if (p >= body.size() || body[p] != '"') return false;
    out.clear();
    auto put = [&](unsigned c) {
        if (c < 0x80) out += (char)c;
        else if (c < 0x800) out += (char)(0xC0 | c >> 6), out += (char)(0x80 | (c & 0x3F));
        else if (c < 0x10000) out += (char)(0xE0 | c >> 12), out += (char)(0x80 | (c >> 6 & 0x3F)), out += (char)(0x80 | (c & 0x3F));
        else out += (char)(0xF0 | c >> 18), out += (char)(0x80 | (c >> 12 & 0x3F)), out += (char)(0x80 | (c >> 6 & 0x3F)), out += (char)(0x80 | (c & 0x3F));
    };
    auto hex4 = [&](size_t i) {
        unsigned v = 0;
        for (size_t k = i; k < i + 4 && k < body.size(); k++) v = v << 4 | (unsigned)cheat_hex(body[k]);
        return v;
    };
    for (p++; p < body.size() && body[p] != '"'; p++) {
        if (body[p] != '\\') {
            out += body[p];
            continue;
        }
        char c = ++p < body.size() ? body[p] : 0;
        if (c == 'n') out += '\n';
        else if (c == 't') out += ' ';
        else if (c == 'u' && p + 4 < body.size()) {
            unsigned u = hex4(p + 1);
            p += 4;
            if (u >= 0xD800 && u < 0xDC00 && p + 6 < body.size() && body[p + 1] == '\\' && body[p + 2] == 'u') {
                unsigned lo = hex4(p + 3);
                if (lo >= 0xDC00 && lo < 0xE000) u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00), p += 6;
            }
            put(u);
        } else if (c) out += c;  // \" \\ \/
    }
    at = p + 1;
    return true;
}

// The titles of a search's answer (action=query&list=search).
inline std::vector<std::string> about_titles(const std::string &body) {
    std::vector<std::string> out;
    std::string t;
    for (size_t at = body.find("\"search\":"); at != std::string::npos && about_field(body, "title", at, t);) out.push_back(t);
    return out;
}

// A title's words without a leading "the": "The House of the Dead" is House of the Dead's page.
inline std::string about_words(const std::string &s) {
    std::string w = cheat_words(s);
    return w.compare(0, 4, "the ") == 0 ? w.substr(4) : w;
}

// The same words, spaces left out: "Mega Man X 4" is "Mega Man X4".
inline std::string about_key(const std::string &s) {
    std::string out;
    for (char c : about_words(s))
        if (c != ' ') out += c;
    return out;
}

// Words that say a text is about a game, in the SAROO's languages ("jogo eletrônico de 1995", "1995 video game").
inline bool about_game(const std::string &text) {
    std::string in = " " + text + " ";
    for (char &c : in)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    static const char *const game[] = {"game", "jogo", " jeu ", "spiel", "juego", "gioco", " gra ", " joc ", "spel", "saturn",
                                       "\xd0\xb8\xd0\xb3\xd1\x80\xd0\xb0" /* игра */, "\xe3\x82\xb2\xe3\x83\xbc\xe3\x83\xa0" /* ゲーム */,
                                       "\xe9\x81\x8a\xe6\x88\xb2" /* 遊戲 */, "\xe6\xb8\xb8\xe6\x88\x8f" /* 游戏 */,
                                       "\xcf\x80\xce\xb1\xce\xb9\xcf\x87\xce\xbd\xce\xaf\xce\xb4\xce\xb9" /* παιχνίδι */};
    for (const char *g : game)
        if (in.find(g) != std::string::npos) return true;
    return false;
}

// A title whose brackets name something else than a game: "House of the Dead (filme)", "Dead or Alive (banda)".
inline bool about_other(const std::string &title) {
    size_t a = title.find('('), b = title.find(')', a);
    return a != std::string::npos && b != std::string::npos && !about_game(title.substr(a + 1, b - a - 1));
}

// Of the titles found (in the order searched), the ones that may be the game's page, best first: its name (spaces
// aside), then one name starting with the other's words when the shorter has three at least ("Sega Rally
// Championship" for "Sega Rally Championship Plus"; not "Break Point" for "Break Point Tennis", nor "Mega Man X" for
// "Mega Man X 4": a number after it is another game); never a film or a band of that name.
inline std::vector<size_t> about_order(const std::vector<std::string> &titles, const std::string &game) {
    std::vector<size_t> out;
    std::string want = about_key(game), g = about_words(game);
    for (size_t i = 0; i < titles.size(); i++)
        if (!about_other(titles[i]) && about_key(titles[i]) == want) out.push_back(i);
    for (size_t i = 0; i < titles.size(); i++) {
        std::string w = about_words(titles[i]), s = w.size() < g.size() ? w : g, l = w.size() < g.size() ? g : w;
        size_t spaces = 0;
        for (char c : s) spaces += c == ' ';
        if (about_other(titles[i]) || spaces < 2 || l.compare(0, s.size() + 1, s + " ") != 0 || about_key(titles[i]) == want) continue;
        std::string next = l.substr(s.size() + 1, l.find(' ', s.size() + 1) - s.size() - 1);
        if (next.find_first_not_of("0123456789") == std::string::npos || next.find_first_not_of("ivx") == std::string::npos) continue;
        out.push_back(i);
    }
    return out;
}

inline std::string about_pick(const std::vector<std::string> &titles, const std::string &game) {
    std::vector<size_t> order = about_order(titles, game);
    return order.empty() ? "" : titles[order[0]];
}

// A summary (api/rest_v1/page/summary) that is a game's: not a disambiguation page, and its short description, when
// it has one, says game ("American hip-hop group" is not Coup's, "artigo de lista" not Sonic R's).
inline bool about_fits(const std::string &body) {
    std::string type, description;
    size_t at = 0;
    if (about_field(body, "type", at, type) && type == "disambiguation") return false;
    at = 0;
    return !about_field(body, "description", at, description) || about_game(description);
}

// The title of the page in another language that a page links to (action=query&prop=langlinks&lllang=..); "" none.
inline std::string about_langlink(const std::string &body) {
    std::string t;
    size_t at = body.find("\"langlinks\":");
    return at != std::string::npos && about_field(body, "title", at, t) ? t : "";
}

// A title as the summary's address wants it: spaces as _, the rest %-escaped but for letters and digits.
inline std::string about_path(const std::string &title) {
    std::string out;
    static const char hex[] = "0123456789ABCDEF";
    for (unsigned char c : title) {
        if (c == ' ') out += '_';
        else if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') out += (char)c;
        else out += '%', out += hex[c >> 4], out += hex[c & 15];
    }
    return out;
}
