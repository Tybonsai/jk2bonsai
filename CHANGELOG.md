# Changelog

What changed in each version of jk2bonsai, newest first. The game shows a version's notes the
first time it starts after an update (What's New, in Setup, JK2BONSAI, or `changelog` in the console),
and each release on GitHub carries its section.

## 0.2.6

- Setup, JK2MV is now Setup, JK2BONSAI: JK2MV's settings and jk2bonsai's (Overhead Names, Crash
  Reports, Report a Bug, What's New) on one page. The settings come with the game's own files, so
  a setting a new version adds shows up there after an update, in JK2's own menus and in menu
  themes alike.
- Overhead Names starts on Aimed Player in new configs: the name of the player you aim at is drawn
  above their head. Existing configs keep their setting.
- Menu themes get their settings from the game too: every settings page's settings (display,
  graphics, sound, game, controls) are defined by the game and a theme only places them, so new
  settings reach themed menus with an update.
- JK2's own Setup shows the newer settings: More Video has Saber Glow (Dynamic, Baked, HDR Bloom
  or Hot Core, in place of the Dynamic Glow switch), Baked Glow Strength and Cloth and Hair
  Physics; Game Options has Field of View, Third Person, Show Frame Rate, Show Match Timer and the
  three Animations settings.
- Settings lists scroll when they have more settings than fit: turn the mouse wheel over the list
  or move through it with the arrow keys. A thin bar at the right shows where you are.

## 0.2.5

- Names above heads: Setup, JK2MV, Overhead Names (`cg_overheadNames`) draws the name of the
  player you aim at, or of every player you can see, above their head instead of in the middle of
  the screen. Off by default.
- Emoji in names and chat: a code such as `:smile:`, `:thumbsup:` or `:fire:` in a player's name
  or a chat line is drawn as an emoji. `emojilist` in the console lists all 47; `cl_emoji 0` shows
  the codes as text. The codes are plain text, so they work on every server, and players on other
  engines see the code.
- What's New: after an update the game shows what changed, and Setup, JK2MV, What's New or
  `changelog` in the console shows it again.

## 0.2.4

- Crash and bug reports. After a crash or an error the next start offers to report it, and the
  first time asks whether to send reports automatically, ask each time, or never (Setup, JK2MV,
  Crash Reports). Report a Bug (Setup, JK2MV) or `bugreport` in the console sends a report at any
  time. Reports become public issues on GitHub; names, folders, addresses, chat and passwords are
  taken out first.

## 0.2.3

- Quieter defaults for new configs: effects volume 5, music volume 20 and baked saber glow 0.3.
  Existing configs keep their settings.

## 0.2.2

- An installed copy updates itself: when a new version is out, the main menu offers to download
  and install it, and the game starts again afterwards. Portable copies show a notice.

## 0.2.1

- The game checks jk2bonsai's own releases for a newer version, instead of JK2MV's message of the
  day, which told players to "update" to an older JK2MV. `cl_motd 0` turns it off.
- The dedicated server builds again.

## 0.2.0

- Hot Core, a third saber look (Saber Glow: Hot Core, `cg_saberStyle 2`): a white core with a
  wide coloured glow through the HDR bloom, and a solid sheet on swings.
- No more dark seam down the Baked and HDR Bloom blades when the saber sways slowly.

## 0.1.1

- jk2bonsai's own icon, a bonsai, in the program, the window and the installer.

## 0.1.0

The first release: JK2MV with HDR bloom, a layered saber blade in any colour, movement animations
per direction and weapon, cloth and hair physics, a character creator and menu themes, each for
mods to bring their data to. jk2bonsai's own version number beside the JK2MV version it is based
on, and an installer and a portable archive for Windows.
