// What the Link remembers of the games played (firmware/src/played_text.h), run on a computer.
//   c++ -std=c++17 -o tools/ra/build/played_test tools/played_test.cpp && tools/ra/build/played_test
#include <cassert>
#include "../firmware/src/played_text.h"

int main() {
    const std::string a = "0123456789abcdef0123456789abcdef", b = "ffffffffffffffffffffffffffffffff";
    assert(played_key(a) && !played_key("x") && !played_key("0123456789ABCDEF0123456789ABCDEF"));
    PlayedMap m;
    m[a].secs = 3725, m[a].last = 1781550000, m[a].fav = 1;
    m[a].unlocked = 12, m[a].total = 45;
    m[b].secs = 5;
    PlayedMap back = played_parse(played_format(m) + "junk line\n\t\t\n");
    assert(back.size() == 2 && back[a].secs == 3725 && back[a].last == 1781550000 && back[a].fav == 1 && back[b].fav == 0);
    assert(back[a].unlocked == 12 && back[a].total == 45 && back[b].total == 0);
    assert(played_json(back) == "{\"" + a + "\":{\"secs\":3725,\"last\":1781550000,\"fav\":true,\"unlocked\":12,\"total\":45},\"" + b +
                                    "\":{\"secs\":5,\"last\":0,\"fav\":false,\"unlocked\":0,\"total\":0}}");
    PlayedMap old = played_parse(a + "\t60\t0\t1\n");  // 0.3.1's lines: no achievements yet
    assert(old[a].secs == 60 && old[a].fav == 1 && old[a].total == 0);
    assert(played_json(PlayedMap()) == "{}" && played_parse("").empty());
    puts("played: ok");
}
