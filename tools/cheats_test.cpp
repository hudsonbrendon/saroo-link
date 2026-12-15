// Action Replay codes into the agent's list (firmware/src/cheats_text.h), run on a computer.
//   c++ -std=c++17 -o tools/ra/build/cheats_test tools/cheats_test.cpp && tools/ra/build/cheats_test
#include <cassert>
#include <cstdio>
#include "../firmware/src/cheats_text.h"

int main() {
    uint32_t p[CHEATS_MAX * 2];
    std::string note;
    // as libretro-database's cht files and saroo-cheat-library write them, a master code, one cheat switched off
    int n = cheats_parse("Master Code\nF6000914+C305 B6002800+0000\nInfinite Time\n1604B3A2 0009\n3604B3A5:0063\n"
                         "# Max Money\n# 1604B3A4 FFFF\n",
                         p, note);
    assert(n == 2 && p[0] == 0x1604B3A2 && p[1] == 0x0009 && p[2] == 0x3604B3A5 && p[3] == 0x63 && note.empty());
    // odd 16-bit place, outside work RAM, a conditional and the code it guards, a 5-digit value, low work RAM
    n = cheats_parse("16000001 0001\n1A000000 0001\nD6001000 0005\n16001002 0001\n16001004 00012\n30200010 0001", p, note);
    assert(n == 1 && p[0] == 0x30200010 && note.find("1 conditional") == 0 && note.find("2 left out") != std::string::npos);
    std::string many;
    for (int i = 0; i < CHEATS_MAX + 3; i++) many += "36000000 0001\n";
    assert(cheats_parse(many, p, note) == CHEATS_MAX);
    assert(cheats_parse("Name 12345678\n", p, note) == 0);
    n = cheats_parse("cheat2_code = \"06048072+0005\"", p, note);  // libretro-database's Daytona USA
    assert(n == 1 && p[0] == 0x16048072 && p[1] == 5);
    // blocks as the page and the TV show them: off when all its codes are; flipping one changes only its lines
    auto b = cheat_blocks("Infinite Time\n1604B3A2 0009\n# Max Money\n# 1604B3A4 FFFF\n\n# Both\n16000000 0001\n# 16000002 0001\n");
    assert(b.size() == 3 && b[0].name == "Infinite Time" && !b[0].off && b[1].off && !b[2].off && b[2].codes == 2);
    b[0].off = true, b[1].off = false;
    assert(cheat_text(b) == "# Infinite Time\n# 1604B3A2 0009\nMax Money\n1604B3A4 FFFF\nBoth\n16000000 0001\n16000002 0001");
    assert(cheat_blocks("16000000 0001").size() == 1 && cheat_is_code("x 06048072+0005") && !cheat_is_code("Name 12345678"));
    // libretro-database: names matched by their words, a .cht into blocks, all off
    assert(cheat_words("Daytona USA (USA) [b].cht") == "daytona usa" && cheat_words("Sega Rally Championship - Plus") == "sega rally championship plus");
    assert(cheat_match("Daytona USA (Europe).cht", "Daytona USA") && !cheat_match("Virtua Cop (USA).cht", "Daytona USA"));
    assert(!cheat_match("D (USA).cht", "Daytona USA") && cheat_match("Daytona USA - Championship Circuit Edition (USA).cht", "Daytona USA"));
    b = cheat_cht("cheats = 2\n\ncheat0_desc = \"Infinite Time\"\ncheat0_code = \"1604B3A2+0009+3604B3A5+0063\"\ncheat0_enable = false\n"
                  "cheat1_desc = \"Nothing\"\ncheat1_code = \"\"\ncheat10_desc = \"Ten\"\ncheat10_code = \"06048072+0005\"\n");
    assert(b.size() == 2 && b[0].off && b[0].codes == 2 && b[0].lines[2] == "3604B3A5 0063" && b[1].name == "Ten");
    assert(cheats_parse(cheat_text(b), p, note) == 0);  // taken in all off
    puts("cheats: ok");
}
