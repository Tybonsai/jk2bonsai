# jk2bonsai

jk2bonsai is an engine for Jedi Knight II: Jedi Outcast multiplayer. It is a fork of
[JK2MV](https://github.com/mvdevs/jk2mv) (https://jk2mv.org) with JK2MV's game code,
[MVSDK](https://github.com/mvdevs/mvsdk), in `src/mvsdk`, and adds a number of things for mods to
build on: HDR bloom, a lightsaber blade drawn from layers in any colour, movement animations per
direction and weapon, cloth and hair physics, a character creator, and menu themes.

Everything JK2MV does, jk2bonsai does: all three game versions (1.02, 1.03, 1.04) in one
executable, the mods, maps and skins made for JK2, raw mouse input, in-game HTTP downloads, modern
resolutions and widescreen menus, the security fixes, and the rest of
[JK2MV's features](https://github.com/mvdevs/jk2mv#readme).

You need Jedi Knight II: Jedi Outcast itself. jk2bonsai is only the program: it reads the game's
own `assets*.pk3` files from a `base` folder, and none of the game's files are in this repository.

## What it adds

The engine brings the code and no art. Each of these does something only when a mod brings its
data; without it, the game looks and plays as it does in JK2MV.

- **HDR bloom** (`r_bloom`). Shader stages marked `bloomOnly` are drawn into a floating point
  buffer as emission, blurred and laid over the scene through a filmic tonemapper, so that a bright
  glow bleaches toward white instead of stacking saturated colour. `src/renderer/tr_bloom.cpp`.
- **A layered saber blade, in any colour** (`cg_saberStyle`). A package's blade is drawn from
  layers (core, glow, fins, bloom), and the renderer makes those layers for a colour of the
  player's own from colourless ones: `color2 x<rrggbb>`, or the SABER COLOR sliders in the menu.
  `src/mvsdk/code/cgame/cg_saberstyle.c`, `src/renderer/tr_saberstyle.cpp`.
- **Movement sets** (`cg_animSets`). A weapon class or saber style gets a clip of its own for
  each gait and direction, instead of one run turned the way the player goes; the hips turn into
  the movement in the clip and the chest keeps facing the aim. The clips and which of them plays
  when are the mod's: `models/players/_humanoid/movesets.cfg`.
  `src/mvsdk/code/game/bg_movesets.c`.
- **Cloth and hair physics** (`r_clothPhysics`). Coats, capes, skirts, hair and braids of a model
  that carries the data for it swing, fall and stay outside the body. Every piece has settings that
  can be tuned in game and saved. `src/renderer/tr_clothphys.cpp`.
- **A character creator** (the `charCreator` command, and a menu the mod brings for it). A player
  puts a character together from the parts a mod brings (head, hair, torso, arms, legs,
  boots and more) and colours each piece. The engine joins the parts into one player model when it
  is asked for a model named `cc_<parts>/<colours>`, so the name travels like any other model's and
  everyone running jk2bonsai with the same parts sees the character.
  `src/mvsdk/code/ui/ui_charcreator.c`, `src/qcommon/char_composite.cpp`,
  `src/renderer/tr_charcolors.cpp`.
- **The menu model and themes.** Every menu is a screen of the engine's menu model
  (`assets/ui/jk2mv/model/*.txt`, `ui_model.c`): what a player can reach and what each thing does.
  How it looks is a stylesheet: `ui/themes/default.style` (Jedi Knight II's own look, always read)
  and a theme's `ui/themes/<name>.style` over it, chosen in Setup (`ui_theme`). Its rules name kinds
  of things (`screen.page body`, `tab:selected`), so a screen, tab, row or pop-up the model gains
  shows in every theme; a theme may rename, move and restyle, never leave a control out. A mod adds
  to a screen with `adds <screen> { ... }` in a model file of its own, and its own `.menu` files
  still load (a menu of a model screen's name gives way to it). Only this engine's menu module and
  `ui.qvm` read them, so a theme in `base` never breaks a server's mod.
- **The engine's settings list.** Every setting of the settings pages, Jedi Knight II's, JK2MV's
  and jk2bonsai's, is defined once, in `assets/ui/jk2mv/settings.txt` (in `assetsmv.pk3`, so every
  update brings it): what each one is (label, help text, cvar, choices or range, action) and the
  page it belongs on. JK2's labels are its own string ids, read from the player's install. A menu
  only places them and gives them a look. `engineRows <pages> <rows> <step>` makes an item the
  template row of a page of the list, or of several pages one after the other: it becomes one row
  for each of their settings, `<rows>` of them show at once and the rest scroll (the mouse wheel
  over the list, or the arrow keys: the row in focus is brought into view; a thin bar at the right
  shows where the list is). `settingOverride <name>` gives a template's row the menu's own words,
  and `setting <name>` makes one item one setting where a menu wants it somewhere of its own. Rows
  of one `group` are alternatives for one place. A choice with many values opens a dropdown list
  (`dropList <name>` with a `list <name> { ... }` of the settings file, `dropFiles
  "<folder>/*.<ext>"` for files): Menu Music and Match Music list Jedi Knight II's tracks and the
  player's own in `music/custom/`. The music player is the menu module's too: `ownerdraw 313` is
  its buttons, time and line to seek on (an item 30 or more high is a menu's bar with the track's
  name, a lower one a row of a page), `314` the name of the track that plays and `315` the
  playlist's tracks with their tick boxes; the item's `outlinecolor` is the colour of what is on.
  A menu named `main` or `ingame` that has no such bar gets one along the bottom of the screen, so
  the stock menus and any theme have the player. `ownerdraw 316` is the kill tracker's table (its
  pop-up is `ui/jk2mv/model/killtracker.txt`, opened by `open killtracker`). `ownerdraw 317` is the
  colour picker for the lightsaber (a disc of hues, a slider for each of red, green, blue, hue and
  saturation, and JK2's six colours) and `318` the name editor (the name with a caret and a
  selection, and its Emoji, Colour and Font panels; `uiScript nameEdit start` reads the name,
  `nameEdit done` keeps it). Their pop-ups (`ui/jk2mv/model/sabercolor.txt`, `edit_name.txt`, and
  `profiles.txt` with the two that ask before something is deleted) are screens of the menu model:
  a click on a field of `ui_Name` opens `edit_name`. `dropCvars
  "<prefix>" <count> "<key>"` makes a dropdown list of the settings `<prefix>0`, `<prefix>1`, ...
  (the profiles: `ui_profile0` to `15`, shown by their key `n`, the name), and `uiScript profile
  new | askDelete | delete` are the buttons beside it. A setting a new version adds appears on its page
  in every menu set without a change to it: JK2's own Setup draws MORE VIDEO, GAME OPTIONS and
  JK2BONSAI from the list (its own rows for the same settings give way to the list's, and what its
  VIDEO page has stays there), a theme draws every page.

These work without a mod:

- **Names above heads** (`cg_overheadNames`, off by default). The name of the player you aim at,
  or of every player you can see, is drawn above their head instead of in the middle of the
  screen. `src/mvsdk/code/cgame/cg_draw.c`.
- **Emoji in names and chat** (`cl_emoji`). A code such as `:smile:` or `:thumbsup:` in a player's
  name or a chat line is drawn as an emoji (`emojilist` lists them). The codes are plain text, so
  they pass through every server, and players on other engines see the code. The emoji are 306
  [Twemoji](https://github.com/jdecked/twemoji) 15.1.0 images in `assets/gfx/emoji` (see
  Credits), in the eight groups of `gfx/emoji/emoji.txt` that the name editor's list shows;
  another `.tga` in `gfx/emoji/` of any package adds one.
  `src/renderer/tr_font.cpp`, `src/client/cl_console.cpp`.
- **Names in any colour and a font, and profiles.** The name editor of the menus gives the letters
  of a name any colour and the name one of three fonts. A name itself can only hold JK2's colour
  codes, so the editor writes the nearest of them into the name, which is what players on other
  engines see, and the colours and the font after the saber colour's digit in the userinfo's
  `color1` (`4f2nff8800a0c0ff`: font 2, the name's first colour code orange, its second pale blue),
  which every server passes on to every client. This engine draws those players' names that way
  wherever they stand in a text drawn with a font. A profile is a name, a character and a saber
  colour (`ui_profile0` to `ui_profile15`); the player pages list them.
  `src/client/cl_names.cpp`, `src/renderer/tr_font.cpp`, `src/mvsdk/code/ui/ui_nameedit.c`,
  `ui_colour.c`, `ui_profiles.c`.

The settings and commands of all of these are in [CVARS.rst](CVARS.rst), with JK2MV's. The formats
of the data a mod brings are described at the top of the source files named above.

What changed in each version is in [CHANGELOG.md](CHANGELOG.md), in each release's notes, and in
the game: the first time a new version starts, the main menu shows What's New (Setup, JK2BONSAI, What's
New, or `changelog` in the console, shows it again).

## Building

1. Clone this repository.
2. Get CMake from https://cmake.org or, on Linux, from your distribution.
3. Dependencies
	* Windows: Visual Studio 2013 or newer. The libraries are in the `libs` directory.
		* For the installer package get NSIS from https://nsis.sourceforge.io
	* Linux/FreeBSD: OpenGL, OpenAL, SDL2 and depending on your configuration libjpeg, libpng, libminizip, zlib.
		* Ubuntu/Debian: `apt-get install git debhelper devscripts libsdl2-dev libgl1-mesa-dev libopenal-dev libjpeg-dev libpng-dev zlib1g-dev libminizip-dev`
		* Fedora: `dnf install git SDL2-devel mesa-libGL-devel openal-soft-devel libjpeg-turbo-devel libpng-devel zlib-devel minizip-devel`
	* macOS: Xcode and the SDL2 framework in `~/Library/Frameworks`.
4. Configuration
	* Either use the CMake GUI, or generate the default configuration with the scripts in the `build` directory.
	* Important options
		* `BuildPortableVersion` Build the portable version (does not read or write files in your user/home directory)
		* `BuildMVMP` Whether to create targets for the client (`jk2bonsai` and `jk2bonsaimenu`)
		* `BuildMVDED` Whether to create targets for the dedicated server (`jk2bonsaided`)
		* `BuildMVSDK` Whether to build and integrate the game modules in `src/mvsdk`
		* `CMAKE_BUILD_TYPE=Debug/Release` Build for development/release
5. Building
	* Visual Studio: open the generated solution, or `cmake --build <build folder> --config Release`
	* Makefiles: `make`, then `make install` or `make package`

Development so far has been on Windows (x64). The other platforms build from the same sources as
JK2MV's and are untested here.

## Installing (Windows)

The releases of this repository have an installer and a portable archive, both 64-bit.

- **The installer** puts jk2bonsai in a folder of its own, by default `C:\Games\jk2bonsai`, and
  asks where Jedi Knight II is (it finds a CD, Steam or GOG installation by itself). The game is
  not copied and not changed: jk2bonsai reads the four `assets` packages where they are. The game
  must have the 1.04 update. Settings, downloads, screenshots and mods are kept in the `base`
  folder inside jk2bonsai's own folder, so that is where a mod's `.pk3` files go; a mod with a
  folder of its own goes beside `base`. The place of the game is the one line of `jk2path.txt`
  beside the program, should it move. Uninstalling removes the program and asks before it deletes
  `base`.
- **The portable archive** is for a folder that already is a game folder: unpack it beside a
  `base` folder that holds the game's `assets0.pk3`, `assets1.pk3`, `assets2.pk3` and
  `assets5.pk3`. Everything is read and written there.

A build of your own is portable unless it is configured with `BuildPortableVersion=OFF`.

## Crash and bug reports

When jk2bonsai crashes or stops with an error, it writes a log in its folder, and at the next start
it offers to report it: the first time it asks whether to send reports automatically, ask each
time, or never (Setup, JK2BONSAI, Crash Reports changes it later). A report becomes an issue in this
repository's [Issues](https://github.com/Tybonsai/jk2bonsai/issues), so it is public. It holds the
error, the call stack, the names of the loaded modules, the version, and the last lines of the
console; the player's name, the computer's account name, folders, addresses, e-mail, chat and
anything about rcon or passwords are taken out before it is sent. Players can also report a bug
at any time: Setup, JK2BONSAI, Report a Bug, or `bugreport` in the console. The `cl_crashReport` and
`cl_reportUrl` entries in [CVARS.rst](CVARS.rst) say more. A build of your own sends its reports
here too, unless it is configured with an empty `ReportURL` (or another relay).

## License

jk2bonsai is free software under the GPLv2, as JK2MV and Jedi Knight II's released source code
are. You are free to use, modify and redistribute it following the terms in the [LICENSE](LICENSE)
file, which means sharing your changes under the same licence. The emoji images in
`assets/gfx/emoji` are not under the GPL: they are Twemoji's, under CC-BY 4.0 (below).

## Credits

- [JK2MV](https://github.com/mvdevs/jk2mv) and [MVSDK](https://github.com/mvdevs/mvsdk) by the
  JK2MV maintainers (Daggo, fau, ouned): the engine and game code this is a fork of
- Raven Software and Activision for Jedi Knight II and the release of its source code
- [OpenJK](https://github.com/JACoders/OpenJK) (SDL port, engine fixes, improvements)
- [ioquake3](https://github.com/ioquake/ioq3/) (SDL port, x64 qvm, engine fixes, improvements)
- xLAva (https://github.com/xLAva/JediOutcastLinux) (OpenAL fixes)
- Thoroughbred-Of-Sin (http://thoroughbred-of-sin.deviantart.com/) (icon)
- [Twemoji](https://github.com/jdecked/twemoji) (emoji): copyright Twitter, Inc. and other
  contributors, graphics licensed under [CC-BY 4.0](https://creativecommons.org/licenses/by/4.0/);
  resized to 64x64 and converted to TGA

jk2bonsai is not made or supported by the JK2MV maintainers, Raven Software, Activision, Lucasfilm
or Disney. Problems with it belong in this repository's issues, not JK2MV's.
