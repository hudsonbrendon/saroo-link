// What the Saturn is doing, on its owner's Discord profile, with no computer on. See discord.cpp.
#pragma once
#include <Arduino.h>

#include "discord_text.h"

void discord_begin();
void discord_turn();       // the work, on games.cpp's task: call it often (it keeps its own time)
void discord_connect();     // ask Discord for a code; the owner types it at discord.com/activate
void discord_disconnect();  // take the status off and forget the account
// {"state":"off|asking|code|on|error","code","url","expires","account","shown","error"}: code, url and expires
// (seconds left) while the owner has to type the code; shown: the activity last put on Discord ("" none).
String discord_json();

// For the TV's menu (menu_link.cpp): the state as discord_json's names, in their order, and what goes with it.
struct DiscordView {
    int state;
    String code, url, account, error;  // url: Discord's page with the code in it
};
DiscordView discord_view();

// main.cpp: what the Saturn is doing now (also GET /api/now).
LinkNow link_now();
