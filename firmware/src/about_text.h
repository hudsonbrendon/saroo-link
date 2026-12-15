// What a game is, for the TV: Wikipedia's summary of it, found as the page finds it (firmware/web/index.html's
// about_show): a search in the TV's language and in English, the page whose title is the game's name, else the
// first whose title starts with the name's first two words. Plain C++, so tools/about_test.cpp runs it on a computer.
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

// Of the titles found (in the order searched), the one for the game; "" none.
inline std::string about_pick(const std::vector<std::string> &titles, const std::string &game) {
    std::string want = cheat_words(game), start = want.substr(0, want.find(' ', want.find(' ') + 1));
    for (const std::string &t : titles)
        if (cheat_words(t) == want) return t;
    for (const std::string &t : titles)
        if (!start.empty() && cheat_words(t).compare(0, start.size(), start) == 0) return t;
    return "";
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
