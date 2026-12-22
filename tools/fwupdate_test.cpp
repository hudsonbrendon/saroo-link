// The text side of the Link's updates (firmware/src/fwupdate_text.h), run on a computer.
//   c++ -std=c++17 -o tools/ra/build/fwupdate_test tools/fwupdate_test.cpp && tools/ra/build/fwupdate_test
#include <cstdio>
#include <string>

struct String : std::string {  // the little of Arduino's String fwupdate_text.h uses
    using std::string::string;
    String(const std::string &s) : std::string(s) {}
    int indexOf(const char *p) const { return (int)find(p); }
    String substring(int from, int to) const { return String(substr(from, to - from)); }
};

#include "../firmware/src/fwupdate_text.h"

#define CHECK(x) \
    do { \
        if (!(x)) { \
            printf("FAILED line %d: %s\n", __LINE__, #x); \
            return 1; \
        } \
    } while (0)

int main() {
    // as github.com answered on 15/12/2026 (Location of .../releases/latest)
    CHECK(update_tag("https://github.com/hudsonbrendon/saroo-link/releases/tag/v0.1.0") == "v0.1.0");
    CHECK(update_tag("https://github.com/hudsonbrendon/saroo-link/releases") == "");  // no release yet
    CHECK(update_tag("https://example.com/releases/tag/v1/../../x") == "");
    CHECK(update_tag("") == "");
    CHECK(update_version("v0.2.0") == "0.2.0" && update_version("0.2.0") == "0.2.0" && update_version("") == "");
    CHECK(update_newer("v0.2.0", "0.1.0"));
    CHECK(!update_newer("v0.1.0", "0.1.0"));
    CHECK(!update_newer("0.1.0", "0.2.0"));
    CHECK(update_newer("0.10.0", "0.9.1"));  // numbers, not letters
    CHECK(update_newer("1.0", "0.99.99"));
    CHECK(update_newer("0.2.1", "0.2") && !update_newer("0.2", "0.2.1"));
    CHECK(!update_newer("0.2", "0.2.0") && !update_newer("0.2.0", "0.2"));
    CHECK(!update_newer("0.2.0-rc1", "0.2.0"));
    CHECK(!update_newer("", "0.1.0") && !update_newer("junk", "0.1.0"));
    printf("update: ok\n");
    return 0;
}
