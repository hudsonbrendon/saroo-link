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
    // the wrong pages the TV once showed: a film, a band, another game of the series, a shorter name
    assert(about_pick({"House of the Dead (filme)", "The House of the Dead"}, "House of the Dead") == "The House of the Dead");
    assert(about_pick({"Dead or Alive (banda)", "Dead or Alive (jogo eletr\xc3\xb4nico)"}, "Dead or Alive") == "Dead or Alive (jogo eletr\xc3\xb4nico)");
    assert(about_pick({"Mega Man X", "Mega Man X4"}, "Mega Man X 4") == "Mega Man X4");
    assert(about_pick({"Break Point"}, "Break Point Tennis") == "");
    assert(about_pick({"Nights into Dreams..."}, "NiGHTS Into Dreams") == "Nights into Dreams...");
    for (const char *other : {"Dead or Alive (\xd0\xb8\xd0\xb3\xd1\x80\xd0\xb0)", "Dead or Alive (\xe3\x82\xb2\xe3\x83\xbc\xe3\x83\xa0)",
                              "Dead or Alive (\xe9\x81\x8a\xe6\x88\xb2)", "Dead or Alive (\xe6\xb8\xb8\xe6\x88\x8f)",
                              "Dead or Alive (\xcf\x80\xce\xb1\xce\xb9\xcf\x87\xce\xbd\xce\xaf\xce\xb4\xce\xb9)", "Dead or Alive (gra komputerowa)"})
        assert(!about_other(other));
    assert(about_other("Dead or Alive (programa)") && about_other("Gra (film)"));
    // a page found in English, in the TV's language (a real answer, cut)
    assert(about_langlink("{\"batchcomplete\":true,\"query\":{\"pages\":[{\"pageid\":1,\"ns\":0,\"title\":\"Sonic R\",\"langlinks\":[{\"lang\":\"pt\",\"title\":\"Sonic R (jogo)\"}]}]}}") == "Sonic R (jogo)");
    assert(about_pick({"Mega Man X"}, "Mega Man X 4") == "" && about_pick({"Dragon Force"}, "Dragon Force II") == "");
    assert(about_order({"Sonic R", "Sonic R (video game)"}, "Sonic R").size() == 2);
    // the summary: a game's, not a band's, a list's or a disambiguation page
    assert(about_fits("{\"type\":\"standard\",\"title\":\"Daytona USA\",\"description\":\"jogo eletr\\u00f4nico de 1995\",\"extract\":\"...\"}"));
    assert(about_fits("{\"type\":\"standard\",\"title\":\"Criticom\",\"extract\":\"...\"}"));
    assert(!about_fits("{\"type\":\"standard\",\"title\":\"The Coup\",\"description\":\"American hip-hop group\"}"));
    assert(!about_fits("{\"type\":\"disambiguation\",\"title\":\"Dead or Alive\",\"description\":\"jogo\"}"));
    assert(about_langlink("{\"query\":{\"pages\":[{\"pageid\":1,\"ns\":0,\"title\":\"Criticom\"}]}}") == "");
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
