// The Saturn driven from the Link, with nobody at the console: reset, the SAROO menu's buttons, a game by name.
#pragma once
#include <Arduino.h>

void saturn_begin();
bool saturn_alive();  // false once nothing on the Saturn has moved for 30 s: frozen, or off
// From any task; done in the background, what happened goes to the log. action: "reset", "launch" (arg: part of
// the game's name as the SAROO's list shows it), "press" (arg: the menu's button bits, e.g. 0x0400 for A; 0x0800 START; in Daytona USA too),
// "button" (arg: a URL POSTed to press the console's RESET button when a game freezes; empty: none), "poke" (in a
// game: "at value calls peek", a byte held in its memory for that many hook calls, and a long read back).
// "learn" (arg idle, held, idle2: where the game keeps a pad, see the log) and "p2" (arg "at [push]" or "off": a
// second player from the network at that word).
bool saturn_do(const String &action, const String &arg);
// Player 2's buttons now (pressed = 1, the SMPC's bits: A 0x0400, START 0x0800...). Quick: one write to the card.
bool saturn_p2_buttons(uint16_t pressed);
