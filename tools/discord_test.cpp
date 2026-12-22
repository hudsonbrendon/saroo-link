// The text side of the Link's Discord status (firmware/src/discord_text.h), run on a computer: the activity made of
// each state of the Saturn, and the values read out of Discord's answers (a device code, recorded from the real one).
//   c++ -std=c++17 -o tools/ra/build/discord_test tools/discord_test.cpp && tools/ra/build/discord_test
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

struct String : std::string {  // the little of Arduino's String discord_text.h uses
    using std::string::string;
    String() {}
    String(const char *s) : std::string(s) {}
    String(const std::string &s) : std::string(s) {}
    explicit String(uint32_t n) : std::string(std::to_string(n)) {}
    int indexOf(const String &p, int from = 0) const { return (int)find(p, from); }
    int indexOf(char c, int from = 0) const { return (int)find(c, from); }
    String substring(int from, int to) const { return String(substr(from, to - from)); }
    long toInt() const { return atol(c_str()); }
};
static String operator+(const String &a, const String &b) { return String((const std::string &)a + (const std::string &)b); }
static String operator+(const String &a, const char *b) { return String((const std::string &)a + b); }
static String operator+(const char *a, const String &b) { return String(a + (const std::string &)b); }

#include "../firmware/src/discord_text.h"

#define CHECK(x) \
    do { \
        if (!(x)) { \
            printf("FAILED line %d: %s\n", __LINE__, #x); \
            return 1; \
        } \
    } while (0)

static const char *pt(const char *, const char *p) { return p; }
static const char *en(const char *e, const char *) { return e; }
static bool has(const String &text, const char *part) { return text.find(part) != std::string::npos; }

int main() {
    const uint32_t at = 1781600000;
    LinkNow n;
    CHECK(discord_activity(n, pt, at, at) == "");  // off: nothing

    n.where = "menu";
    String a = discord_activity(n, pt, at, at);
    CHECK(has(a, "\"name\":\"Sega Saturn\"") && has(a, "\"details\":\"No menu do SAROO\"") && has(a, "\"state\":\"Escolhendo um jogo\""));
    CHECK(has(a, "\"application_id\":\"1582898179614048408\"") && !has(a, "timestamps") && !has(a, "buttons"));
    CHECK(has(discord_activity(n, en, at, at), "In the SAROO's menu"));

    n.where = "game", n.game = "Daytona USA", n.md5 = "x", n.since = at - 60, n.user = "hudsonbrendon";
    n.icon = "https://media.retroachievements.org/Images/107479.png", n.game_id = 14555, n.unlocked = 12, n.total = 41, n.points = 230;
    a = discord_activity(n, pt, at, at);
    CHECK(has(a, "\"name\":\"Daytona USA\"") && has(a, "\"details\":\"Sega Saturn\"") && has(a, "\"state\":\"12/41 conquistas · 230 pontos\""));
    CHECK(has(a, "\"timestamps\":{\"start\":1781599940000}"));
    CHECK(has(a, "\"large_image\":\"https://media.retroachievements.org/Images/107479.png\"") && has(a, "\"small_image\":\"https://hudsonbrendon.github.io/saroo-link/icon.png\""));
    CHECK(has(a, "{\"label\":\"Conquistas\",\"url\":\"https://retroachievements.org/game/14555\"}"));
    CHECK(has(a, "{\"label\":\"Perfil: hudsonbrendon\",\"url\":\"https://retroachievements.org/user/hudsonbrendon\"}"));

    n.presence = "Lap 3, 1st place";
    CHECK(has(discord_activity(n, pt, at, at), "\"details\":\"Lap 3, 1st place\""));
    n.unlock_title = "Pole \"Position\"", n.unlock_points = 10, n.unlock_at = at - 5, n.unlocks = 1;
    CHECK(has(discord_activity(n, pt, at, at), "\"details\":\"Desbloqueou Pole \\\"Position\\\" (+10)\""));
    CHECK(has(discord_activity(n, pt, at + 120, at), "\"details\":\"Lap 3, 1st place\""));  // a minute later, back to the game's line
    CHECK(has(discord_activity(n, pt, 0, at), "\"details\":\"Lap 3, 1st place\""));  // no clock: an unlock is not known to be new

    LinkNow plain;  // a game RetroAchievements does not know, on a Link with no clock yet
    plain.where = "game", plain.game = "Coup", plain.md5 = "y";
    a = discord_activity(plain, pt, 0, 0);
    CHECK(has(a, "\"name\":\"Coup\"") && has(a, "\"state\":\"Sega Saturn · SAROO\"") && !has(a, "timestamps") && !has(a, "buttons") && !has(a, "small_image"));
    CHECK(has(discord_activity(plain, pt, at, at), "\"start\":1781600000000"));  // first seen, when the game does not say
    plain.game_id = 9;
    CHECK(has(discord_activity(plain, pt, at, at), "Sem conquistas para este jogo ainda"));

    CHECK(discord_cut(String(std::string(300, 'x'))).length() == 128 && discord_cut("a") == "");
    CHECK(discord_cut("aaaé", 4) == "aaa");  // é is two bytes: not cut in half

    String code = "{\"device_code\": \"FNlSlnczN4HysOhp8B0OONUWYb2t4sj0CPxLO8Q17v\", \"user_code\": \"P2A5BP9B\", \"verification_uri\": \"https://discord.com/activate\", "
                  "\"verification_uri_complete\": \"https://discord.com/activate?user_code=P2A5BP9B\", \"expires_in\": 300, \"interval\": 5}";
    CHECK(discord_value(code, "user_code") == "P2A5BP9B" && discord_value(code, "interval").toInt() == 5);
    CHECK(discord_value(code, "verification_uri_complete") == "https://discord.com/activate?user_code=P2A5BP9B");
    CHECK(discord_value("{\"global_name\": null, \"username\": \"x\"}", "global_name") == "");
    printf("discord: ok\n");
    return 0;
}
