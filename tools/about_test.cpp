// Wikipedia's answers into what the TV shows of a game (firmware/src/about_text.h), run on a computer.
//   c++ -std=c++17 -o tools/ra/build/about_test tools/about_test.cpp && tools/ra/build/about_test
#include <cassert>
#include <cstdio>
#include "../firmware/src/about_text.h"

int main() {
    // a search's answer, cut from a real one (pt.wikipedia.org, srsearch=Daytona USA)
    std::string search = "{\"batchcomplete\":\"\",\"continue\":{\"sroffset\":5},\"query\":{\"searchinfo\":{\"totalhits\":41},\"search\":["
                         "{\"ns\":0,\"title\":\"Daytona USA 2\",\"pageid\":1},{\"ns\":0,\"title\":\"Daytona USA\",\"pageid\":2},"
                         "{\"ns\":0,\"title\":\"Sega Rally Championship\",\"pageid\":3}]}}";
    auto titles = about_titles(search);
    assert(titles.size() == 3 && titles[1] == "Daytona USA");
    assert(about_pick(titles, "Daytona USA (USA)") == "Daytona USA");
    assert(about_pick(titles, "Sega Rally Championship Plus") == "Sega Rally Championship");  // its first two words
    assert(about_pick(titles, "Virtua Cop") == "");
    // the summary: escapes, accents as \u, a character outside the BMP as a pair
    std::string sum = "{\"title\":\"Daytona USA\",\"extract\":\"Daytona USA \\u00e9 um jogo \\\"de corrida\\\"\\nda Sega \\ud83c\\udfce.\"}";
    size_t at = 0;
    std::string text;
    assert(about_field(sum, "extract", at, text) && text == "Daytona USA \xc3\xa9 um jogo \"de corrida\"\nda Sega \xf0\x9f\x8f\x8e.");
    at = 0;
    assert(!about_field(sum, "thumbnail", at, text));
    assert(about_path("Panzer Dragoon II Zwei") == "Panzer_Dragoon_II_Zwei" && about_path("Pok\xc3\xa9mon") == "Pok%C3%A9mon");
    assert(std::string(about_site(2)) == "pt" && std::string(about_site(99)) == "en");
    puts("about: ok");
}
