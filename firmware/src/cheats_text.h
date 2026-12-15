// Action Replay codes as people paste them, into what the agent writes (ss-agent/agent.S, `cheats`). A code is
// 8 hex digits and 4 more, apart by a space, ":" or "+" or nothing: TAAAAAAA VVVV. Type 1 writes 16 bits, type 3
// 8 bits; type 0 (16 bits once, in Yabause's reading, and in libretro-database's lists) is written as a 1. Master codes (F, B) are what a real cartridge needs to find the game, not us: skipped. A conditional
// (D: the next code only while a word holds a value) is not done: it is skipped with the code it guards, and
// said. A line that starts with # is off. Only the Saturn's work RAM is written to, and 16 bits at even places
// only (an odd one stops the console). Plain C++, so tools/cheats_test.cpp runs it on a computer.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

static const int CHEATS_MAX = 319;  // the agent's room: 0xA00 bytes of (code, value) and the 0 that ends them

inline int cheat_hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

// Codes into pairs (code, value); how many there are. note: what was left out, "" if nothing.
inline int cheats_parse(const std::string &text, uint32_t *pairs, std::string &note) {
    int n = 0, skipped = 0, conditional = 0;
    bool skip_next = false;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(at, end - at);
        at = end + 1;
        size_t first = line.find_first_not_of(" \t\r");
        if (first == std::string::npos || line[first] == '#') continue;
        for (size_t i = 0; i + 12 <= line.size(); i++) {
            if (i && cheat_hex(line[i - 1]) >= 0) continue;  // the start of a run of digits only
            uint32_t code = 0, value = 0;
            size_t j = i;
            for (; j < i + 8 && cheat_hex(line[j]) >= 0; j++) code = code << 4 | cheat_hex(line[j]);
            if (j < i + 8) continue;
            while (j < line.size() && (line[j] == ' ' || line[j] == ':' || line[j] == '+')) j++;
            size_t k = j;
            for (; k < j + 4 && k < line.size() && cheat_hex(line[k]) >= 0; k++) value = value << 4 | cheat_hex(line[k]);
            if (k < j + 4 || (k < line.size() && cheat_hex(line[k]) >= 0)) continue;
            i = k - 1;
            uint32_t type = code >> 28, address = code & 0x0FFFFFFF;
            if (skip_next) {
                skip_next = false;
                continue;
            }
            if (type == 0xF || type == 0xB) continue;
            if (type == 0) type = 1, code |= 0x10000000;
            if (type == 0xD) {
                conditional++, skip_next = true;
                continue;
            }
            bool ram = (address >= 0x06000000 && address < 0x06100000) || (address >= 0x00200000 && address < 0x00300000);
            if (!ram || (type != 1 && type != 3) || (type == 1 && address & 1) || n >= CHEATS_MAX) {
                skipped++;
                continue;
            }
            pairs[2 * n] = code, pairs[2 * n + 1] = value;
            n++;
        }
    }
    note.clear();
    if (conditional) note += std::to_string(conditional) + " conditional (D) left out with the code each guards. ";
    if (skipped) note += std::to_string(skipped) + " left out: not a write into work RAM, or one too many.";
    return n;
}

// The cheats as the page and the TV list them: blocks of a name and its codes. One switched off has "# " in front of
// each of its lines; a block is on when any of its codes is (the Link writes the codes, not the names). As
// firmware/web/index.html's cheat_blocks and cheat_text.
struct CheatBlock {
    std::string name;
    std::vector<std::string> lines;
    int codes = 0;
    bool off = true;
};

inline bool cheat_is_code(const std::string &line) {  // /[0-9A-Fa-f]{8}[ :+]?[0-9A-Fa-f]{4}/
    for (size_t i = 0; i + 12 <= line.size(); i++) {
        size_t j = i;
        while (j < i + 8 && cheat_hex(line[j]) >= 0) j++;
        if (j < i + 8) continue;
        if (j < line.size() && (line[j] == ' ' || line[j] == ':' || line[j] == '+')) {
            size_t k = j + 1;
            while (k < j + 5 && k < line.size() && cheat_hex(line[k]) >= 0) k++;
            if (k == j + 5) return true;
        }
        size_t k = j;
        while (k < j + 4 && k < line.size() && cheat_hex(line[k]) >= 0) k++;
        if (k == j + 4) return true;
    }
    return false;
}

inline std::string cheat_trim(const std::string &s) {
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

inline std::vector<CheatBlock> cheat_blocks(const std::string &text) {
    std::vector<CheatBlock> blocks;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        std::string raw = text.substr(at, end - at), line = cheat_trim(raw);
        at = end + 1;
        if (line.empty()) continue;
        bool off = line[0] == '#';
        if (off) line = cheat_trim(line.substr(1));
        bool code = cheat_is_code(line);
        if (!code || blocks.empty()) blocks.push_back(CheatBlock{line, {}, 0, true});
        CheatBlock &b = blocks.back();
        b.lines.push_back(line);
        b.codes += code;
        if (code) b.off = b.off && off;
    }
    return blocks;
}

inline std::string cheat_text(const std::vector<CheatBlock> &blocks) {
    std::string out;
    for (const CheatBlock &b : blocks)
        for (const std::string &l : b.lines) out += (out.empty() ? "" : "\n") + std::string(b.off ? "# " : "") + l;
    return out;
}

// A name as libretro-database's file names and the card's folders are compared: lower case, without what is in
// brackets, words of letters and digits. As the page's cht_words.
inline std::string cheat_words(const std::string &name) {
    std::string s = name, out;
    if (s.size() > 4 && s.compare(s.size() - 4, 4, ".cht") == 0) s.resize(s.size() - 4);
    int depth = 0;
    for (char c : s) {
        if (c == '(' || c == '[') depth++;
        else if ((c == ')' || c == ']') && depth) depth--;
        else if (depth) continue;
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out += c;
        else if (c >= 'A' && c <= 'Z') out += c - 'A' + 'a';
        else if (!out.empty() && out.back() != ' ') out += ' ';
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

// The lists found for a game, by name: the words of one, whole, among the other's ("D" is not Daytona USA's).
inline bool cheat_match(const std::string &file, const std::string &game) {
    std::string f = " " + cheat_words(file) + " ", g = " " + cheat_words(game) + " ";
    return f.size() > 2 && g.size() > 2 && (f.find(g) != std::string::npos || g.find(f) != std::string::npos);
}

// A libretro-database .cht (cheatN_desc = "...", cheatN_code = "06048072+0005+..."): one block a cheat, all off.
inline std::vector<CheatBlock> cheat_cht(const std::string &cht) {
    std::map<int, std::pair<std::string, std::string>> got;  // desc, code
    size_t at = 0;
    while (at < cht.size()) {
        size_t end = cht.find('\n', at);
        if (end == std::string::npos) end = cht.size();
        std::string line = cht.substr(at, end - at);
        at = end + 1;
        int n;
        char what[8];
        size_t q1 = line.find('"'), q2 = q1 == std::string::npos ? q1 : line.find('"', q1 + 1);
        if (line.compare(0, 5, "cheat") || q2 == std::string::npos || sscanf(line.c_str(), "cheat%d_%4[a-z]", &n, what) != 2) continue;
        std::string v = line.substr(q1 + 1, q2 - q1 - 1);
        if (!strcmp(what, "desc")) got[n].first = v;
        else if (!strcmp(what, "code")) got[n].second = v;
    }
    std::vector<CheatBlock> out;
    for (auto &e : got) {
        if (e.second.second.empty()) continue;
        CheatBlock b;
        b.name = e.second.first.empty() ? "?" : e.second.first;
        b.lines.push_back(b.name);
        const std::string &c = e.second.second;
        for (size_t i = 0; i + 13 <= c.size(); i++) {
            bool ok = (i == 0 || cheat_hex(c[i - 1]) < 0) && c[i + 8] == '+' && (i + 13 == c.size() || cheat_hex(c[i + 13]) < 0);
            for (int k = 0; k < 8 && ok; k++) ok = cheat_hex(c[i + k]) >= 0;
            for (int k = 9; k < 13 && ok; k++) ok = cheat_hex(c[i + k]) >= 0;
            if (ok) b.lines.push_back(c.substr(i, 8) + " " + c.substr(i + 9, 4)), b.codes++, i += 12;
        }
        if (b.codes) out.push_back(b);
    }
    return out;
}
