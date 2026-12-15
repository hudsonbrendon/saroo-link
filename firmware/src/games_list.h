// The list of games on the card for the page (games.cpp).
#pragma once
#include <Arduino.h>

void games_begin();
// Read the card again (when the SAROO shows up). Returns at once; the work is done by a task.
void games_scan();
// {"scanning":bool,"games":[{"name","product","id","set","gid"}]}; id: null not asked yet, 0 not on RetroAchievements.
String games_json();
// For the SAROO Link's menu (menu_link.cpp): a folder of /SAROO/ISO on RetroAchievements (0 not known yet, 1 no
// set, 2 a set), and how many of the card's games have a set.
int games_ra(const String &folder);
void games_count(int &with, int &total);
// A folder's header MD5 as the last scan read it ("" not known), and the other way round.
String games_md5(const String &folder);
String games_folder(const String &md5);
// An HTTPS GET on the games task (the one with room for TLS), for a task without it; waiting(ms) is called while it
// runs (menu_link.cpp: the heartbeat the TV watches). False: no answer in 12 s, or not a 200.
bool games_fetch(const String &url, String &out, void (*waiting)(uint32_t ms));
