# SAROO Link

**Beta.** Online play for the Saturn's NetLink games is coming soon.
Project page: **https://hudsonbrendon.github.io/saroo-link/** (English and Portuguese, with the web installer).

Wi-Fi for the [SAROO](https://github.com/tpunix/SAROO), the cartridge that loads Sega Saturn games from an SD card:
RetroAchievements on a real Saturn with the unlock drawn over the game, saves, the card's files and the console
driven from a phone. An ESP32-S3 sits on the SAROO's micro-USB, a port its firmware never used. Nothing is soldered,
the game images are not touched, and the SAROO keeps its firmware and its FPGA: one more file on the SD card and a
132-byte hook, undone by copying the original file back. The Saturn sibling of
[SC64 Link](https://github.com/hudsonbrendon/sc64-link) and [PS1 Link](https://github.com/hudsonbrendon/ps1-link).

```
Saturn <-cartridge slot-> SAROO (firmware 0.9 + module) <-micro-USB-> ESP32-S3 <-Wi-Fi-> LAN (browser, MQTT)
```

![The Link's page on a phone](docs/img/web-home-600.webp)

In beta: everything below runs on a real Saturn, each line saying how far it was checked. Tested on one SAROO V1.37B
(firmware 0.9, stock FPGA), one Saturn and one ESP32-S3 N16R8, so expect rough edges and
[open an issue](https://github.com/hudsonbrendon/saroo-link/issues) when you meet one. The project page lives in
[`docs/`](docs/index.html); the reverse engineering and the lab notes, in Portuguese, in [RE.md](RE.md).

## What you can do

- **RetroAchievements** on the real console (softcore), with the unlock drawn on the TV over the game, leaderboards,
  progress and the game's rich presence.
- **Discord status** as a console's: the game, its icon, the time, RetroAchievements' line. Linked by a code, from the
  page or the TV; no computer stays on.
- **Saves**: copies of `SS_SAVE.BIN` on the Link and in your Google Drive, single saves in and out (`.BUP`, and the
  emulators' backup memory), per game, on the page or the TV.
- **The Link's menu on the TV** (optional): the SAROO's menu with seven tabs of the Link in a column (Link, Wi-Fi,
  Trophies, Saves, Drive, Discord, Settings), a sheet per game (time played, achievements, Wikipedia's summary, a
  video), favourites, cheats, covers, six themes, the SAROO's 14 languages.
- **A page on your phone** (`http://saroolink.local/`) in 14 languages: what is running, the games on the card (add one
  over Wi-Fi, set its cover, its cheats), saves, Discord, the menu's look, the card's files, the Link's updates.
- **Cheats**: Action Replay codes per game, or picked from libretro-database's lists.
- **The console from the page**: reset, open a game by name, press buttons.
- **Updates from the releases**, the Link's firmware and its menu, by themselves when you switch them on.
- **Home Assistant** over MQTT with discovery.
- **Online play: coming soon.** The software modem already takes homebrew made for it online (Coup reached its
  lobby); the NetLink games are next.

## How it works

1. **fw-link** (`fw-link/`): the stock `mcuapp.bin` 0.9 gets a 132-byte hook that loads `/SAROO/mculink.bin` from
   the card. That module brings up a USB serial port in a thread of the stock firmware's own RTX. The SAROO stays the
   SAROO (menu, games, saves) and gains the cable. With nothing on the cable it behaves as it always did.
2. **The agent** (`ss-agent/agent.S`): the Link leaves a small SH-2 agent in the cartridge's SDRAM and hooks it to
   the interrupt hook the stock firmware already has. It copies the memory the achievements read to where the MCU
   can hand it over, and runs the Link's jobs (the pop-up's painter, the remote control) after the interrupt, over
   the game's main code, never inside the interrupt itself.
3. **The Link** (`firmware/`): the ESP32-S3 is the SAROO's USB host. It runs rcheevos on that memory, sends each
   unlock to RetroAchievements and draws it on the TV, serves the page, and keeps the saves.

## What works

Each line says how far it was checked.

- **RetroAchievements**, softcore, with rcheevos. An achievement was earned on a real Saturn on 13/12/2026 (Daytona
  USA) with a computer on the cable running the same client (`tools/ra.py`). The board signs in, recognises the
  game on the console and follows it; its own first unlock is still to come. Around the unlocks: leaderboards
  (started, your place when sent), progress and challenge indicators, the game mastered, the game's rich presence
  ("In Race on Beginner Course", seen on Daytona USA) and its whole list of achievements on the page.
- **The unlock on the TV, over the game**: a navy box with a gold frame, the badge in 16 colours and three lines of
  text, over the HUD through a VDP2 window, painted outside the interrupt. **Seen on the TV in a Daytona USA race
  (14/12/2026)**, fired from the page with a real achievement's text and badge. An unlock calls the same code.
- **The console from the page, nobody at it** (`ss-agent/control.S`, `firmware/src/saturn.cpp`): reset, start a
  game by name from the SAROO's list, press buttons in the menu and in a game. **On 14/12/2026 the Link reset the
  Saturn, opened Daytona USA and went through its menus into a race by itself.** A game frozen with its interrupts
  off cannot be reached from the cartridge: that one needs the console's RESET button (the Link can POST a URL to
  press it, if you have something that does).
- **The games on the card**: the Link reads the game folders and asks RetroAchievements which game each is. On the
  test card: 35 folders, 23 games known, 19 with achievements.
- **Saves**: `SS_SAVE.BIN` (every game's internal saves) copied when the SAROO shows up, current + previous, both
  downloadable; import/export of single `.BUP` saves, patched into the file in place and only in the SAROO's menu.
  Google Drive (narrowest permission, only the files the Link made).
- **The card's files and settings** from the browser: list, upload, download, delete (the SAROO's own files are
  refused), `saroocfg.txt`, the menu's background and music. Checked on the real card through the board.
- **The Link's own menu on the Saturn** (`menu/`): the SAROO's menu with a new look and seven tabs of the Link in a
  column on the left (START, then L and R between them), with the pad. The Link (its state, a QR to the page, its
  firmware update), Wi-Fi (pick a network, type its password), RetroAchievements (sign in by QR or on the TV), the
  saves on the card (back up, delete), Google Drive, Discord (a code and a QR for discord.com/activate) and settings
  (language, six themes, the order of the games, the menu's music and picture). A on a game: its sheet (time played,
  achievements, what it is, a video where the cover goes). X on a game: a favourite (a star in the list), its
  expansion RAM, its cover, its cheats (switched on and off, or looked up in libretro-database's lists and picked by
  region) and what it is (Wikipedia's summary, a page at a time). Its texts
  in the SAROO's 14 languages (12 of them translated by a machine, nobody native read them). Built from the SAROO's
  source (GPL-3.0-only since 594a15e) fetched at build time and patched, and GPL-3.0-only itself (`menu/LICENSE`):
  each release has it, `saroo-link-menu-<version>.bin`. **In use on the test console since 15/12/2026.** Without it
  the stock menu works as before, with the Link's address on its bottom line.
- **The Saturn's clock from the network**: the Link knows the time (NTP, in the zone of the device that opened the
  page) and the menu sets the console's clock with it (SMPC SETTIME) when it starts.
- **Cheats** (`ss-agent/agent.S`, `firmware/src/cheats.cpp`): Action Replay codes per game on its sheet in the
  page, a tick per cheat, written by the agent into the game's work RAM every frame from its start; the lists of
  libretro-database can be looked up from the page or the TV. Achievements wait while cheats are on. **Seen on the console
  with Daytona USA (15/12/2026): the code's value in the game's memory every frame, gone when switched off.**
- **Time played, favourites, played lately**: the Link counts the time each game runs (seen: 80 s of Daytona USA)
  and remembers its last start; the page shows them with a star per game, and so does the TV (a star in the list of games, the time in X's options).
- **What the game is**: its sheet on the page has Wikipedia's summary and picture of it; the TV has the summary
  (in the TV's language when its Wikipedia has the game, else in English; kept on the Link after the first look).
- **Saves from emulators**: "+ .BUP" also takes an emulator's backup memory (Mednafen and Beetle Saturn's `.bkr`,
  Yabause and Kronos's `bkram.bin`, a backup cartridge's `.bcr`); every save in it goes in as a `.BUP`. Checked on a
  computer, not yet with a real emulator's file.
- **Google Drive on the board**: an account linked, copies going up by themselves (15/12/2026).
- **A modem for homebrew, without touching the FPGA** (`firmware/src/softuart.h`, `homebrew/coup.sh`): the NetLink's
  UART as memory the Link serves, for games built to use it. **Coup dialled its server from the console and reached
  the lobby (15/12/2026).** Retail NetLink games do not work this way.
- **Discord**, from the Link itself (`firmware/src/discord.cpp`), with no computer on: the Saturn's game on your
  profile as a console's is. "Playing Daytona USA", the game's RetroAchievements icon, the time since it started, the
  game's own line of what is going on ("Lap 3, 1st place"), achievements and points, a new unlock for a minute,
  buttons to the game and the player on RetroAchievements; "In the SAROO's menu" between games; nothing with the
  Saturn off. Texts in the TV's language. Connect it on the page or on the TV's Discord tab, like the Drive: a code
  typed at discord.com/activate, or its QR (OAuth2's device flow, a public client, no secret). The permission is the status only
  (`sdk.social_layer_presence`). The status is a "headless session" of Discord's Social SDK, the call the SDK makes
  for consoles: not in Discord's documentation (Switch homebrew uses it too), so Discord may change it. **Seen on
  Discord on 16/12/2026: "Playing Daytona USA", RetroAchievements' line, 1/41 achievements, the time.**
- **MQTT** with Home Assistant discovery (`saroolink/state`, `/unlock`, `/set/tv`, `/set/restart`; 15 entities).
  The messages are checked on a computer (`tools/mqtt_test.py`); not seen against a broker yet.
- **The cartridge over the network**: the module's monitor on TCP 9039 for the project's tools
  (`SAROO_PORT=socket://saroolink.local:9039 tools/saroo.py info`).
- **Updates over Wi-Fi** (`pio run -e ota -t upload`), about 50 s each.
- **New versions from the releases on GitHub**: the Link looks at this project's newest release once a day (or when
  asked: A on the menu's Link tab, or the page's "Link firmware" block), downloads its `-ota.bin` and writes it to
  its other program slot. It restarts into it only with no game running. Off by default, switched on the page or with
  X on the Link tab. The menu made for that version follows onto the card (only on a card that has the Link's menu
  already; it starts the next time the console is switched on). The module stays a manual install, and the
  SAROO's own firmware is never touched (the module only accepts 0.9, and its updates rewrite the FPGA and the boot
  loader). **Seen on the board (15/12/2026): a Link on an older version found the release, installed it and restarted
  by itself**; the look from the TV too.
- **Online play for the NetLink games: coming soon.** What exists: the modem's 16550 UART as an FPGA block (`fpga/`), the module's `net` command, the AT
  modem and the line over TCP (`firmware/src/modem.h`, `netlink.h`). Two simulated Saturns call each other through
  that code, and it talks to the Kronos emulator's NetLink both ways. It only runs after a new bitstream is written to
  the SAROO's FPGA, and a bad one only comes back with JTAG: the cartridge owner's decision, not taken here.

## Web interface

`http://saroolink.local/`, in the same pixel art as the project page, in the SAROO's fourteen languages (picked
by the flag under the mark; the browser's own language first): a menu of eight parts, Home (what is running with
its achievements and the last unlock), Games, Trophies, Saves, Online (Discord, NetLink, MQTT), Menu, Card, System.
New texts go in `firmware/web/lang/en.json` and every other file there; `tools/ui_test.py` says what is missing.
`python3 firmware/tools/dev_server.py` serves it with sample data at http://localhost:8766.

| Route | What |
|---|---|
| `GET /api/status` | state, the game, RetroAchievements, log |
| `GET /api/now` | what the Saturn is doing (off, menu, game), since when, its RetroAchievements part, and Discord's state |
| `GET/POST /api/discord` | Discord: the state, or `do=connect` (a code for discord.com/activate) / `do=disconnect` |
| `GET /api/games` | the card's games and which have achievements |
| `POST /ra` | `user`, `password` (only the token is kept), or `logout` |
| `POST /popup` | `headline`, `text`, `description`, `image` (a badge URL): a pop-up on the TV |
| `POST /saturn` | `action=reset`; `action=launch&name=Daytona USA`; `action=press&buttons=0x0800` (START; 0x0400 A); `action=button&name=<url>` |
| `GET /api/saves`, `/api/saves/bup`, `POST /api/saves/upload`, `/delete`, `/restore` | saves |
| `GET /api/ls`, `ANY /card/*`, `GET`/`PUT /api/config` | the card's files and `saroocfg.txt` |
| `POST /wifi`, `/mqtt`, `/netlink`, `/saves` | settings |
| `GET /api/update`, `POST /update` | the Link's firmware: `action=check`, `install` (`url=` for a file elsewhere), `auto&value=1`, `try` (downloads, installs nothing), `menu` (this version's menu onto the card again; `url=` for one built by hand) |

The page has no password and HTTP is not encrypted: keep it on a network you trust.

## Hardware

| Part | What |
|---|---|
| Console | a Sega Saturn |
| Cartridge | a SAROO on firmware 0.9 (tested: V1.37B). Other versions are refused |
| Board | ESP32-S3 N16R8 dev board with two USB-C sockets (the one SC64 Link and PS1 Link use) |
| Cable | USB-C to micro-USB with data, board's **USB** socket → SAROO |
| Power | 5 V charger and a USB-A to USB-C cable on the board's **COM** socket (USB-C↔USB-C did not power the tested board) |

Parts to build your own:

- SAROO V1.37B, the board it was tested on: [AliExpress](https://s.click.aliexpress.com/e/_c4Ec8hIE)
- SAROO, one used unit with the micro-USB socket in the photo: [Mercado Livre](https://www.mercadolivre.com.br/saroo-sega-saturn/up/MLBU6108798043)
- ESP32-S3 N16R8 with two USB-C sockets: [Mercado Livre](https://meli.la/198djZR)
- USB-C to micro-USB cable: [Amazon](https://www.amazon.com.br/dp/B08HNDBQVR)

Check the socket before you buy a SAROO: many come without the micro-USB connector soldered, and the Link has nowhere
to plug in on those.

**Leave the board's USB-OTG pad open** (it comes open). The 5 V of the SAROO's micro-USB goes straight into the
cartridge's 5 V rail through D7: a board that sends 5 V down the cable would feed a Saturn that is switched off.
The Saturn powers the SAROO; the charger powers the board.

**Never leave a cable on the SAROO's micro-USB while it sits in a Saturn that is off.** Saturn on first, then the
cable; the cable out before switching the Saturn off. RESET with the cable in is fine.

Printable cases (ESP32 box and a cartridge shell that leaves the micro-USB open): [`case/`](case/).

## Build and install

```sh
./deps.sh                       # TinyUSB 0.21.0, CMSIS 6.4.0, cmsis_device_h7 1.10.8
make -C fw-link all             # fw-link/build/mculink.bin + hook.bin (Arm GNU 14.3.rel1 in ~/toolchains, or make TC=<prefix>)
make -C ss-agent                # agent, pop-up and remote control + their self-tests on a simulated SH-2 (needs docker)
(cd firmware && pio run -t upload)   # the ESP32-S3 (after make -C ss-agent)
uv run --with pyserial tools/saroo.py                  # the monitor's commands
uv run --with pyserial tools/ra.py test                # RetroAchievements client self-test
c++ -std=c++17 -o tools/ra/build/netlink_test tools/netlink_test.cpp && tools/ra/build/netlink_test   # NetLink
c++ -std=c++17 -o tools/ra/build/fwupdate_test tools/fwupdate_test.cpp && tools/ra/build/fwupdate_test   # release versions
```

### The SAROO's SD card

Only the `mcuapp.bin` of firmware 0.9 (sha256 `5dc0f912…`) is accepted: the hook and the module use addresses
inside it.

- **With a card reader:** keep `/SAROO/mcuapp.bin` as `/SAROO/mcuapp.orig.bin`,
  `tools/saroo.py patch mcuapp.orig.bin mcuapp.bin`, copy the result to `/SAROO/mcuapp.bin` and
  `fw-link/build/mculink.bin` to `/SAROO/mculink.bin`.
- **Over the cable, with the module already running:** `tools/saroo.py install mcuapp.orig.bin`, then
  `tools/saroo.py reboot`.
- **Undo:** copy `mcuapp.orig.bin` over `mcuapp.bin`, or only delete `mculink.bin` (without it the hook does nothing).

A broken `mculink.bin` takes the USB port down and then only a card reader helps. To try a new module without that
risk, go through RAM: `fw-usbtest` running → `saroo.py wdt` → `saroo.py chain mcuapp.orig.bin`; the watchdog boots
the card's SAROO again after 32 s without talk.

**The Link's menu (optional):** take `saroo-link-menu-<version>.bin` from the release, or build it: `make -C menu`
(needs git and Docker; it fetches the SAROO's menu source and patches it) leaves `menu/build/ssfirm.bin`. Keep the
card's `/SAROO/ssfirm.bin` as `/SAROO/ssfirm_v09.bin` and copy the new one in its place; it loads at the next
power-on, and from then on the Link keeps it current. Undo: the original back.

Diagnostic crumbs at `0x3800B000` (survive a reset): `[0]` hook (1 entered, 2 called the module, 3 returned),
`[1]` the module's `f_open` (0 = found), `[2]` module (3 = USB up, 4 = thread created), `[3]` USB interrupts served.

### The Link

Flash with PlatformIO (above). First time: join the "SAROO Link" access point → `http://192.168.4.1/` → your
2.4 GHz Wi-Fi. Then `http://saroolink.local/`, and sign in to RetroAchievements there.

### A computer instead of the board

Everything the board does over the cable also runs from a Mac (`tools/saroo.py`, `tools/ra.py`):

1. SAROO in the Saturn, **Saturn on first**, in the SAROO's menu; only then the cable.
2. `tools/saroo.py info` says `agent : in place` (the module places it about 2 s after the cable).
   `tools/saroo.py "tv SAROO Link"` writes the menu's bottom line.
3. Open a game; `tools/saroo.py peek 06002020 10` shows its code. `tools/console_check.py` does it all.
4. `RA_USER=… RA_PASSWORD=… uv run --with pyserial tools/ra.py`
5. **The cable out before switching the Saturn off.**

## fw-usbtest: bench firmware

A stand-alone app the stock bootloader loads from the card (`/SAROO/mcuapp.bin` → ITCM 0x0); it does not touch the
flash, and while it is on the card the SAROO **runs no games**. Used with the SAROO **out of the Saturn**:
`make -C fw-usbtest`, copy `fw-usbtest/build/mcuapp.bin` over `/SAROO/mcuapp.bin` (keep the original), cable to a
computer, `screen /dev/cu.usbmodem<…> 115200` → `*** SAROO USB OK ***`. The red LED (PC13) blinks a count every
3.5 s: 1 = USB power ok, waiting for a host; 2 = USB power not ready; 5 = bus reset but not configured; 6/7 =
`tusb_init()` failed/hung; 8 = HSI48 not ready; 1 s on/1 s off = enumerated; very fast = panic. Restore by copying
`mcuapp.orig.bin` back.

## Limits

- **SAROO firmware 0.9 only**: another version needs a new module.
- **Changing discs**: the SAROO changes to a game's next disc (`multi_disc`) when its SD card is pulled out and put
  back; the Link cannot do that for you yet (it would take a new module).
- **Softcore only**: the console cannot be held to hardcore rules from outside, and the Link sees most frames, not all.
- **Games that take the interrupts** and never go through the BIOS's dispatcher will not call the agent: they play,
  without achievements or pop-ups. Which games do that is not known yet.
- **Freezes**: a game frozen with its interrupts off needs the console's RESET button; the Link then opens the last
  game again by itself.
- **Cartridge memory**: the agent lives in SDRAM the SAROO's firmware leaves free; games that use the cartridge as
  extra RAM have not been checked.
- **Tested games**: Daytona USA and The King of Fighters '97.
- **Wi-Fi**: 2.4 GHz only.

## Credits

The SAROO is the work of tpunix; the Link adds to its firmware from the outside and hands out none of it. The module
uses [TinyUSB](https://github.com/hathach/tinyusb), the Link runs
[rcheevos](https://github.com/RetroAchievements/rcheevos). SAROO Link is not affiliated with Sega,
RetroAchievements, Google or the SAROO project. Sega Saturn is a trademark of Sega.
