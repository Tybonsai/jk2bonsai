.. Keep this file in sync with wiki entries

======================
New and Modified Cvars
======================

:Name: com_busyWait
:Values: "0", "1"
:Default: "0"
:Description:
   Enable / Disable old "busy" game loop using 100% CPU time.

..

:Name: com_debugMessage
:Values: "0", "1"
:Default: "0"
:Description:
   Print warnings about field overflows in network messages. Useful
   for debugging modules.

..

:Name: com_timestamps
:Values: "0", "1"
:Default: "1"
:Description:
   Print timestamps in qconsole.log and system console.

..

:Name: jk2bonsai
:Values: (read only)
:Description:
   jk2bonsai's version, in a client's userinfo and a server's serverinfo.
   ``JK2MV`` beside it is the version of JK2MV this engine is based on, as
   JK2MV reports its own.

..

:Name: fs_aiPadawanPath
:Values: Folder path
:Default: ``ai_padawan`` in ``fs_basepath`` (Windows: beside the program), else in ``fs_homepath``
:Description:
   The AI Padawans' folder: everything they record and make, whatever
   mod runs: ``profiles.txt`` and ``me/`` (your own play),
   ``hosted/`` (the games you hosted and recorded), ``networks/`` (the
   trained networks), ``training/``, and ``owner.key`` and ``public/``
   (the public AI Padawans: ``cl_ai_padawanRegistry``). On Windows it is never the
   documents folder, so it stays on the drive the game is installed on.
   Files earlier versions kept in a mod's ``recordings`` or
   ``ai_padawan`` folder, or in the documents folder, are moved into it
   at start. Set it only on the command line.

..

:Name: fs_aiPadawanMigrate
:Values: "0", "1"
:Default: "1"
:Description:
   0: Nothing of earlier versions is moved into the AI Padawans' folder
   at start (``fs_aiPadawanPath``). The trainer's practice servers run
   with a folder of their own and set it, so the player's own folder is
   left alone. Set it only on the command line.

..

:Name: com_consoleWindow
:Values: "0", "1"
:Default: "1"
:Description:
   0: A dedicated server opens no console window, and an error ends it
   without a message box (the error log is still written). The
   trainer's practice servers, which nobody watches, run so. Set it only
   on the command line.

..

:Name: fs_forcegame
:Values: Foldername
:Default: "" (Not set)
:Description:
   Overrides the active folder, allowing a server/client to store configs and
   other data in a specific folder independent of the active mod (``fs_game``).
   All new configs, screenshots, demos, etc. stored by the game end up in the
   specified folder. This folder may also be "base".

   Load order:

   | ``base``
   | ``fs_basegame cvar``
   | ``fs_game cvar``
   | ``fs_forcegame cvar``

..

:Name: fs_assetspathjka
:Values: Foldername
:Default: "" (Not set on portable); autodetected for non-portable
:Description:
   Sets the path to load JKA assets from.

..

:Name: fs_basejka
:Values: Foldername
:Default: "basejka" (if fs_assetspathjka is empty); "base" (if fs_assetspathjka is set)
:Description:
   Name of the folder containing the JKA assets within fs_assetspathjka. If
   fs_assetspathjka is not set the game tries to load assets from the specified
   folder in fs_basepath and fs_homepath.

..

:Name: fs_loadjka
:Values: "0", "1"
:Default: "1"
:Description:
   Enables loading of JKA assets when fs_assetspathjka point to a valid JKA
   folder.

-----------
Client-Side
-----------

:Name: cl_motd
:Values: "0", "1"
:Default: "1"
:Description:
   | 0: No release check
   | 1: Once per run, at start, the client asks GitHub for the newest
     release of jk2bonsai (``https://api.github.com/repos/Tybonsai/jk2bonsai/releases/latest``;
     the request carries only the program's name and version). When it is
     newer than this build, the menus and the loading screen say so
     (``cl_motdString``) and the console gives the release page. It
     replaces JK2MV's message of the day: no request goes to
     update.jk2mv.org. Saved in the config. A build made with
     ``-DUpdateRepository=`` (empty) never checks.

   A copy installed with jk2bonsai's installer (``uninstall.exe`` beside
   the program) is also offered the update in a pop-up on the main menu.
   Update now (the command ``bonsai_update``) downloads the release's
   installer, checks it against the SHA-256 GitHub gives for it, closes
   the game, installs it quietly into the same folder (Windows asks
   whether the installer may make changes) and starts the game again.
   Settings, downloads and mods stay. Later (``bonsai_update cancel``)
   closes it until the next start. ``cl_updateVersion`` and
   ``cl_updateStatus`` (read-only) hold the version offered and what the
   updater is doing. A portable copy only gets the notice.

..

:Name: cl_addons
:Values: "0" to "8"
:Default: "0"
:Description:
   How many add-ons are beside the game (read-only). An add-on is a
   program the player put into a folder of its own in ``addons``, beside
   ``jk2bonsai.exe``, with an ``addon.txt``::

      title   "What the menu calls it"
      program "file.exe"
      version "1.0"
      content 1
      about   "What it does, in a sentence or two."

   ``program`` is a file of that same folder. An add-on's zip already
   has the ``addons`` folder in it: unpack it beside ``jk2bonsai.exe``
   (one unpacked into ``addons`` itself is found too). OPEN, in the main
   menu's ADD-ONS (``bonsai_addons open``), starts the program with ``--base <folder>``, the folder its packages go into;
   never during a game. ``content`` is what its packages are made for
   (``cl_contentVersion``). What it made it says in ``built.txt`` beside
   it: ``content <number>``, then ``package "<file>.pk3"`` for each.
   When those are for an older jk2bonsai the main menu says so, once
   (``cl_addonNotice`` keeps that it was said). ``addons`` cannot be a
   mod folder (``fs_game``). ``cl_addonTitle``, ``cl_addonVersion``,
   ``cl_addonAbout`` and ``cl_addonStatus`` (read-only) hold what the
   pop-up shows. ``cl_addonsMenu`` (read-only) is 1 where the menu has
   ADD-ONS: on Windows.

..

:Name: cl_addonList
:Values: web address
:Default: the list named when jk2bonsai was built
:Description:
   The list of add-ons GET ADD-ONS offers (read-only; from the command
   line only). It is read when GET ADD-ONS opens and, only if you have an
   add-on and ``cl_motd`` is 1, once at each start, to say when a newer
   version of yours is out (once for each version:
   ``cl_addonUpdateNotice``). An add-on is downloaded only when you press
   GET or UPDATE (``bonsai_addonlist get``), on the main menu: a zip of a
   GitHub release, kept only if its SHA-256 is the list's, and unpacked
   into ``addons``. Nothing is started. An update keeps ``built.txt`` and
   files of your own beside the add-on's; what is inside its folders is
   replaced. The requests carry nothing about you. ``cl_addonsListed``,
   ``cl_addonGetTitle``, ``cl_addonGetVersion``, ``cl_addonGetAbout``,
   ``cl_addonGetStatus`` and ``cl_addonGetState`` (read-only) hold what
   the pop-up shows.

..

:Name: cl_contentVersion
:Values: number
:Default: "1"
:Description:
   What packages made by add-ons must be made for (read-only; from the
   command line for tests). It goes up when older ones would no longer
   work.

..

:Name: cl_whatsNew
:Values: "0", "1", "2"
:Default: "1"
:Description:
   What's New, the pop-up with what changed in jk2bonsai (``CHANGELOG.md``,
   in ``assetsmv.pk3``), the first time a version reaches the main menu:

   | 0: Never at the start
   | 1: Unless the game was started with commands on its command line (a
     launcher's ``+connect``, a script); the next start without them
     shows it
   | 2: Always

   After an update it holds the notes of every version since the one the
   player had, in a new install this version's. ``cl_lastVersion`` (saved)
   is the version whose notes were last shown. Setup, JK2BONSAI, What's New,
   and the command ``changelog`` show every version's at any time. Saved
   in the config.

..

:Name: cl_crashReport
:Values: "0", "1", "2", "3"
:Default: "0"
:Description:
   What to do after the game crashed or stopped with a fatal error (it
   writes ``crashlog-<time>.txt`` or ``errorlog-<time>.txt`` in its home
   folder). At the next start:

   | 0: Not chosen yet: a pop-up on the main menu asks whether to send
     crash reports automatically (Yes, Ask each time, Never)
   | 1: Ask each time: the pop-up asks whether to send this one
   | 2: Send automatically, without asking
   | 3: Never send, never ask

   A report goes to jk2bonsai's report relay, which opens an issue at
   ``https://github.com/Tybonsai/jk2bonsai/issues`` (public; the same crash
   again becomes a comment on its issue). It holds the exception or the
   error, the call stack (as offsets in each module), the modules' names
   and versions, the version of the game, and the last 150 lines of the
   console. Before it leaves, the player's name, the account name, the
   game's and home folders, addresses, e-mail, chat lines and lines about
   rcon or passwords are taken out. Setup, JK2BONSAI, Crash Reports changes
   it. Saved in the config; ``cl_reportLast`` (also saved) is the newest
   log already looked at. A build configured with no relay
   (``-DReportURL=``) sends nothing and shows neither the pop-up nor the
   rows.

   The console command ``bugreport`` opens the bug report pop-up (also
   Setup, JK2BONSAI, Report a Bug): the player writes what went wrong, and
   the end of the console goes with it unless they turn that off
   (``ui_bugReportLog``). ``bugreport <text>`` sends one straight away.
   One bug report a minute. ``cl_reportStatus`` (read-only) says how the
   last one went.

..

:Name: cl_reportUrl
:Values: URL
:Default: the build's relay (``-DReportURL=...``)
:Description:
   Where reports are sent. Only the command line can change it (``+set
   cl_reportUrl ...``), and it is read once at start, so a server cannot
   redirect reports. HTTPS only, but for an address on this computer
   (``http://127.0.0.1:<port>/report``, for testing a relay). On the
   command line, quote it:
   the engine reads ``//`` as the start of a comment.

..

:Name: cg_saberStyle
:Values: "0", "1", "2"
:Default: "1"
:Description:
   | 0: JK2's own lightsaber blade
   | 1: The blade a package brings, drawn from its layers (a core
     sheet, fins that give it body from every side, cross discs and
     glow) in ``gfx/effects/sabers/style/``. Without such a package:
     JK2's own
   | 2: The hot-core blade: a flat white-hot core with a clean edge
     into a soft glow of the blade's colour, drawn as light for the
     HDR bloom pass. A swing sweeps the blade's whole shape from
     where it was a frame before, joined frame to frame into one
     arc, its older part fading through the colour for fast swings;
     the blade flickers a little. Needs ``r_bloom`` and
     ``r_bloomField``; without them: as 1. Settings > Graphics >
     Saber Glow: Hot Core

..

:Name: cg_saberBloom
:Values: "0", "1"
:Default: "0"
:Description:
   The glow of the ``cg_saberStyle`` blade.

   | 0: Baked into the blade's textures. ``cg_saberGlow`` scales it
   | 1: The engine's HDR bloom (``r_bloom``)

   The menu sets it together with ``r_dynamicGlow`` and
   ``cg_saberStyle`` as one choice (Saber Glow: Baked, Dynamic,
   HDR Bloom, Hot Core).

..

:Name: cg_saberGlow
:Values: "0" - "2"
:Default: "0.3"
:Description:
   Strength of the baked glow round a ``cg_saberStyle`` blade. 0: none,
   1: as it was made.

..

:Name: cg_saberRGB
:Values: "0", "1"
:Default: "1"
:Description:
   | 0: Every player's blade is drawn in the nearest of JK2's six colours
   | 1: A player's own colour is drawn (userinfo ``color2``,
     ``x<rrggbb>``; the SABER COLOR sliders in the menu set it). Needs
     ``r_saberRGB`` and a ``cg_saberStyle`` blade

..

:Name: cg_saberStyleParts
:Values: Sum of "1", "2", "4", "8"
:Default: "11"
:Description:
   The layers of the ``cg_saberStyle`` blade that are drawn, for
   looking at them one at a time.

   | 1: The sheet
   | 2: The fins
   | 4: The cross discs
   | 8: The bloom

..

:Name: cg_saberStyleDebug
:Values: "0", "1", "2"
:Default: "0"
:Description:
   | 0: Off
   | 1: Print each ``cg_saberStyle`` blade drawn
   | 2: And its pose and the camera's

..

:Name: cg_animSets
:Values: "0", "1", "2", "3"
:Default: "1"
:Description:
   A mod's new animations: its movement sets
   (``models/players/_humanoid/movesets.cfg``: a clip per gait and
   direction for each weapon class and saber style) and its idles.

   | 0: JK2's animations throughout
   | 1: The mod's
   | 2: And print each change of a player's animations
   | 3: And where the own blade is, every frame

   Without such a mod it changes nothing.

..

:Name: cg_animSetsMove
:Values: "0", "1"
:Default: "1"
:Description:
   With ``cg_animSets`` on: the movement clips (0: JK2's run and walk).

..

:Name: cg_animSetsIdle
:Values: "0", "1"
:Default: "1"
:Description:
   With ``cg_animSets`` on: the idles, stances and the weapons' poses
   (0: JK2's).

..

:Name: cg_torsoSync
:Values: "0", "1"
:Default: "1"
:Description:
   When the upper body takes up the animation the legs are playing:

   | 0: It joins at the frame JK2 estimates (for comparing)
   | 1: It joins at the frame the legs are on, so the two halves
     stay in step

..

:Name: cg_spineEase
:Values: Milliseconds
:Default: "150"
:Description:
   The time over which the spine takes up or lets go of the legs'
   motion when the upper body starts or ends an animation of its own
   (an attack on the run). 0: at once, as JK2 does (the head snaps
   round when a swing ends).

..

:Name: cg_aimHold
:Values: Milliseconds
:Default: "1000"
:Description:
   Firing a gun on the move with a movement set, the upper body runs
   with the legs and takes the aim for a shot. This is how long it
   stays at the aim after the last shot, so that single shots do not
   pump it up and down. 0: back as soon as the shot is over.

..

:Name: cg_aimBlend
:Values: Milliseconds
:Default: "0"
:Description:
   The blend from the aim (``cg_aimHold``) back into the legs' clip.
   0: 150, as every other change.

..

:Name: cg_overheadNames
:Values: "0", "1", "2"
:Default: "1"
:Description:
   Where players' names are drawn.

   | 0: As in Jedi Outcast: the name of the player you aim at, in the
     middle of the screen (``cg_drawCrosshairNames``)
   | 1: That name above the player's head instead, fading out a second
     after you look away (needs ``cg_drawCrosshairNames 1``)
   | 2: Every player you can see has their name above their head

   A name above a head is small, in the player's own colours, with a drop
   shadow, and fades out between 1024 and 2048 units away. It is not drawn
   through walls, for a player who is dead, or for one who mind-tricks you.
   Setup, JK2BONSAI, Overhead Names in JK2's own menus. Saved in the config.

..

:Name: cl_emoji
:Values: "0", "1"
:Default: "1"
:Description:
   | 0: Emoji codes are shown as typed
   | 1: An emoji code (``:name:``, the name made of letters, digits and
     ``_``) in any text drawn with a font (players' names on the
     scoreboard, above heads and in the middle of the screen, menus) and
     in the chat lines at the top of the screen is drawn as the image
     ``gfx/emoji/<name>.tga``. ``emojilist`` lists them; an unknown code
     stays text. The full console shows the codes as typed.

   The codes are plain text, so a name or a chat line with them goes
   through any server, and players on other engines read the code itself.
   The emoji are Twemoji (CC-BY 4.0, see the README) in ``assetsmv.pk3``,
   which every server allows; another ``.tga`` in ``gfx/emoji/`` of any
   package adds one. Saved in the config.

..

:Name: cl_killTracker
:Values: "0", "1"
:Default: "0"
:Description:
   | 0: Off
   | 1: The kill tracker keeps your kills, deaths and duels won and lost
     against every other player, by the other player's name, from one
     session to the next (``base/killtracker.dat`` in the home folder).

   It reads what every server sends every client (who was killed by
   whom, and your own duel), so it works on any server and with any mod.
   A duel is a private duel or any kill in the duel game type. Bots are
   left out. ``killtracker`` prints the records in the console,
   ``killtracker reset`` forgets them all. Settings, Game (GAME OPTIONS
   in Jedi Knight II's own menus): Kill Tracker, and Kill Tracker
   Records for the table (a click on a heading sorts by it). The scores
   screen (Tab) shows beside every player your kills and deaths against
   them (Vs You) and under the list this match's; on a server whose mod
   draws its own scores screen the records are kept all the same. Saved
   in the config.

..

:Name: cl_holdUserinfo
:Values: "0", "1"
:Default: "0"
:Description:
   1: Changes to your name, character and colours are not sent to the
   server yet. The menus set it while the AI Padawans list is open,
   where those settings are an AI Padawan's for the time being, and
   clear it when it closes. Not saved.

..

:Name: cl_killTrackerBots
:Values: "0", "1"
:Default: "0"
:Description:
   1: The kill tracker counts bots too, to try it out without other
   players. Not saved.

..

:Name: cl_autoDemo
:Values: "0", "1"
:Default: "0"
:Description:
   When enabled, starts recording a demo automatically on joining a
   server. Current and single last demo are stored
   in ``demos/LastDemo`` directory.

..

:Name: cl_autoDemoFormat
:Values: Format String
:Default: "%t_%m"
:Description:
   Filename format for demos saved with ``saveDemo`` command. Valid
   format tokens are:

   | %d: local date
   | %m: map
   | %n: custom name supplied as an argument to ``saveDemo`` command
   | %p: player name
   | %t: sequence of server timestamps when ``saveDemo`` was executed
   | %%: % character

..

:Name: cl_aviFrameRate
:Values: Integer from 1 to 1000
:Default: "30"
:Description:
   Frame rate for recording with ``video`` command.

..

:Name: cl_aviMotionJpeg
:Values: "0", "1"
:Default: "1"
:Description:
   Record AVI using Motion JPEG video compression format. Much smaller
   file size for little quality loss.

..

:Name: cl_aviMotionJpegQuality
:Values: Integer from 0 to 100
:Default: "90"
:Description:
   JPEG quality used by AVI Motion JPEG compression. Lower values result
   in worse quality and smaller file size.

..

:Name: cl_drawRecording
:Values: "0", "1", "2"
:Default: "1"
:Description:
   | 0: don't draw any demo recording indicator
   | 1: draw filename and demo size near the top of the screen
   | 2: draw red dot in the bottom left corner

..

:Name: con_height
:Values: Decimal > 0
:Default: "0.5"
:Description:
   Fraction of a screen which should be occupied by in-game console.

..

:Name: con_scale
:Values: Decimal > 0
:Default: "1"
:Description:
   Scale console font relative to it's original size.

..

:Name: con_timestamps
:Values: "0", "1"
:Default: "1"
:Description:
   Draw local timestamps in console and condump output.

..

:Name: in_mouse
:Values: "0", "1", "2", "3"
:Default: "1"
:Description:
   Mouse input mode

   | 0: Mouse disabled.
   | 1: Same as in retail client - high latency, follows desktop mouse speed and acceleration settings.
   | 2: Raw, no acceleration, lowest latency.
   | 3: Raw, lowest latency but with desktop mouse speed and acceleration settings.

..

:Name: mv_allowDownload
:Values: "0", "1"
:Default: "1"
:Description:
   Enable / Disable Downloads. If you turn this off, the download
   popup will not appear and you will not be asked wether a file
   should be downloaded.

..

:Name: mv_apienabled
:Values: "0", "1", "2", "3"
:Default: Max supported MVAPI level
:Description:
   Max MVAPI level modules can use. 0 disables MVAPI SysCalls
   completely.

..

:Name: mv_consoleShiftRequirement
:Values: "0", "1", 2
:Default: "1"
:Description:
   | 0: shift is not required to open/close the console.
   | 1: shift is required to open the console but not to close it.
   | 2: shift is required to both, open and to close the console.

..

:Name: mv_nameShadows
:Values: "0", "1", 2
:Default: "2"
:Description:
   | 0: no name shadows at all.
   | 1: name shadows enabled on every version.
   | 2: name shadows enabled in 1.02 mode.

..

:Name: mv_menuOverride
:Values: "0", "1"
:Default: "0"
:Description:
   Allow loading custom UI modules in the main menu. Beware! This
   gives full control over downloaded content to the mod, there will
   be no download popup. Use only for testing.

..

:Name: mv_baseClientCode
:Values: "0", "1"
:Default: "1"
:Description:
   A pk3 in ``base/`` whose ``mv.info`` names the game version and says
   ``override server cgame`` has its ``cgame.qvm`` used even on a
   server whose game folder ships client code of its own (never on a
   pure server). Such a pk3 is client code for stock servers; the
   player then sees that server as someone without its download
   does. 0: the server's client code runs.

..

:Name: mv_baseAnimations
:Values: "0", "1"
:Default: "0"
:Description:
   The same for the player skeletons and their animation table
   (``models/players/_humanoid/*.gla``, ``animation.cfg``) of a pk3
   whose ``mv.info`` says ``override server animations``, where a
   server's mod brings its own. That mod's own new animations then do
   not play. Takes effect on the next map load.

..

:Name: mv_slowrefresh
:Values: Integer >= 0
:Default: "3"
:Description:
   Number of requests on a serverlist refresh sent per second to
   servers in the list. Some providers filter packets on a high number
   of requests to a lot of different IP addresses in a short
   time. (e.g. two major ISPs in Germany: "Kabel Deutschland", "Kabel
   BW").

..

:Name: r_consoleFont
:Values: "0", "1", "2"
:Default: "1"
:Description:
   Font used in console, timer, message input field and other places:

   | 0: Original charsgrid_med
   | 1: Code New Roman
   | 2: M+ 1M

..

:Name: r_dynamicGlow
:Values: "0", "1"
:Default: "0"
:Description:
   Enable / Disable dynamic glow effect. In the menus it is the Dynamic
   choice of Settings > Graphics > Saber Glow, which turns it off for
   the other three (Baked, HDR Bloom, Hot Core).

..

:Name: r_environmentMapping
:Values: "0", "1"
:Default: "1"
:Description:
   Disable environment mapping for better performance on low-end
   machines.

..

:Name: r_ext_multisample
:Values: "0", "2", "4", "8", "16"
:Default: "0"
:Description:
   Multisample anti-aliasing. May not work on all machines.

..

:Name: r_ext_texture_filter_anisotropic
:Values: "0", "2", "4", "8", "16"
:Default: "2"
:Description:
   Anisotropic filtering level. Higher values increase image quality
   with little performance loss.

..

:Name: r_fontSharpness
:Values: Decimal >= 0
:Default: "1"
:Description:
   Relative font sharpness (doesn't affect console font).

   | 0: Always use original low-res fonts
   | 1: Best quality (in fau's opinion)

..

:Name: r_bloom
:Values: "0", "1"
:Default: "1"
:Description:
   HDR bloom for shader stages marked ``bloomOnly`` (lightsaber blades
   that use it). Those stages are drawn only into a 16-bit float
   buffer as HDR emission, blurred in screen space and composited with
   the scene through a filmic tonemapper, so bright glow bleaches
   toward white instead of stacking saturated colour. Pixels without
   bloom are left untouched. Needs OpenGL 2.0 shaders and framebuffer
   objects; without them it switches itself off. ``bloominfo`` prints
   its state.

   The saber style (``cg_saberStyle``) uses it only in its HDR Bloom style
   (``cg_saberBloom 1``, Settings > Graphics > Saber Glow: HDR Bloom).

..

:Name: r_bloomField
:Values: "0", "1"
:Default: "1" (read only)
:Description:
   Says that this renderer draws light sources computed from a
   distance (shader stage keyword ``bloomField``): the hot-core blade
   (``cg_saberStyle 2``). 0 when the graphics driver lacks what they
   need (the max blend equation, the shaders).

   A ``bloomField core|glow <gain> <shape> <floor> <fade>
   <bloom gain>`` stage is drawn only in the bloom pass. Its texture
   coordinates are the distance from a centre line in units of a
   radius; a core is flat to ``1 - shape`` and gone at 1, a glow
   falls by e every ``shape``. The vertex colour is the hue (its
   largest channel the flicker), alpha a fade. Pieces are blended
   with max, so overlapping pieces make one shape. The shaders
   ``saberfield/core`` and ``saberfield/glow`` are made by the
   renderer when no file has them.

..

:Name: r_saberRGB
:Values: "1"
:Default: "1" (read only)
:Description:
   Says that this renderer makes the saber style's textures for a blade
   of any colour: shaders and images named
   ``saberrgb/<rrggbb>/<layer>`` have no file and are made from the
   colourless layers in ``gfx/effects/sabers/style/param/``
   (tr_saberstyle.cpp). The game module reads it: without it a player's
   own saber colour (userinfo ``color2``, ``x<rrggbb>``) is drawn as
   the nearest of JK2's six.

..

:Name: r_bloomSigma
:Values: Any positive value
:Default: "0.011"
:Description:
   Width (gaussian sigma) of the bloom as a fraction of the view height.

..

:Name: r_bloomGain
:Values: Any value >= 0
:Default: "0.75"
:Description:
   Strength of the bloom added to the HDR emission.

..

:Name: r_bloomEmitScale
:Values: Any positive value
:Default: "64"
:Description:
   ``bloomOnly`` textures hold sqrt( emission / this ). Must match the
   value the textures were made with.

..

:Name: r_bloomDownsample
:Values: "1" - "4"
:Default: "2"
:Description:
   Resolution divisor of the blur buffers.

..

:Name: r_bloomDebug
:Values: "0", "1", "2"
:Default: "0"
:Description:
   | 0: Off
   | 1: Show the HDR emission buffer
   | 2: Show the blurred bloom buffer

..

:Name: r_bloomRect
:Values: "0", "1"
:Default: "1"
:Description:
   | 0: Every bloom pass covers the whole view (for testing)
   | 1: The passes cover only rectangles around the glowing surfaces,
     each widened by the blur's reach (separate sabers get separate
     rectangles). The image is identical and the pass is much cheaper

..

:Name: r_bloomProfile
:Values: "0", "1"
:Default: "0"
:Description:
   | 0: Off
   | 1: Time each bloom stage on the GPU. ``bloominfo`` prints the
     averages; ``bloominfo reset`` prints them and starts over

..

:Name: r_bloomBlit
:Values: "0", "1"
:Default: "1"
:Description:
   Blit the scene depth and colour the bloom needs instead of copying
   them (0, for testing).

..

:Name: r_bloomInPlace
:Values: "0", "1"
:Default: "0"
:Description:
   1: The bloom composite reads the scene framebuffer in place instead
   of a copy. Slower on the GPUs measured (for testing).

..

:Name: r_clothPhysics
:Values: "0", "1"
:Default: "1"
:Description:
   Cloth and hair physics: the coats, capes, skirts, hair and braids of
   models that carry the data for it swing, fall and stay outside the
   body. 0: they keep to the animation.

..

:Name: r_clothPhysicsDebug
:Values: "0", "1", "2"
:Default: "0"
:Description:
   | 0: Off
   | 1: Print every simulated piece each frame (its swing, its cost)
     and its resets
   | 2: And draw the simulation's points, links and capsules

..

:Name: r_clothItem
:Values: A piece's key
:Default: "" (Not set)
:Description:
   The piece of cloth or hair being tuned (``clothphys_edit`` sets it;
   ``r_clothLabel`` says what it is). While it is set, that piece runs
   with the ``r_cloth_*`` settings: ``r_cloth_stiffness``,
   ``r_cloth_damping``, ``r_cloth_relative``, ``r_cloth_maxSpeed``,
   ``r_cloth_travel``, ``r_cloth_turn``, ``r_cloth_reach``,
   ``r_cloth_gravity``, ``r_cloth_iterations``, ``r_cloth_backstop``,
   ``r_cloth_thickness``, ``r_cloth_cone``, ``r_cloth_smooth``,
   ``r_cloth_soft``, ``r_cloth_drape``. ``clothphys_save`` writes them
   as the piece's own settings file (``clothphysics/<key>.cfg``), which
   is read from then on. What each of them does is described at the
   top of tr_clothphys.cpp.

..

:Name: r_sceneFbo
:Values: "0", "1"
:Default: "1"
:Description:
   With post-process gamma (``r_gammamethod 2``), draw each frame into a
   framebuffer object. The gamma pass then reads it without copying the
   screen, and the bloom uses its depth directly. Not used with
   multisampling. Takes effect after ``vid_restart``.

..

:Name: r_clearColor
:Values: "r g b" (0 - 1 each)
:Default: "" (Not set)
:Description:
   Colour ``r_clear`` clears the screen to, overriding its built-in
   palette. A neutral grey is useful for testing effects that blend
   through a tonemapper, which saturated colours throw off.

..

:Name: r_gammamethod
:Values: "0", "1", "2"
:Default: "2"
:Description:
   Method for applying gamma correction. Keep in mind that using
   non-functional gamma method disables not only ``r_gamma``, but also
   ``r_overbrightbits``.

   | 0: Pre-processing. Causes washed out colors. Use as last resort.
   | 1: Hardware gamma. Works only in fullscreen.
   | 2: Post-processing. Works in both fullscreen and windowed.

..

:Name: r_minimizeOnFocusLoss
:Values: "0", "1"
:Default: "0"
:Description:
   Whether a full-screen game minimizes for a Windows-key shortcut
   (Win+Shift+S, the screen snip, and the other overlays Windows draws
   over the game). 0: it stays on screen under the overlay. 1: it
   minimizes, as before. Whichever the value, the game minimizes when
   another window takes the focus (Alt+Tab, a click on the taskbar or on
   another screen) and when the Windows key is pressed on its own.

..

:Name: r_highdpi
:Values: "0", "1"
:Default: "1"
:Description:
   Enable / Disable high DPI rendering when desktop scaling is
   enabled.

..

:Name: r_openglMipMaps
:Values: "0", "1"
:Default: "1"
:Description:
   Enable / Disable OpenGL mipmap generation. Disable to restore
   original downsampling algorithms.

..

:Name: r_saberGlow
:Values: "0", "1"
:Default: "1"
:Description:
   Enable / Disable dynamic glow on saber shaders. Turn off
   if it breaks your custom saber model.

..

:Name: r_textureLODBias
:Values: Decimal
:Default: "0"
:Description:
   Adjust OpenGL texture Level of Detail bias. Useful for some low
   quality video drivers. Small negative values (eg "-0.2") can help
   with distant textures appearing blurry.

..

:Name: s_matchMusic
:Values: A music track, "*playlist", "*jk2", "*own", or ""
:Default: ""
:Description:
   The music in a match instead of the map's own; empty: the map's own.
   A track as the ``music`` command takes it
   (``music/kejim_post/impbaseb_explore``), or a file of your own: MP3
   and WAV files in ``music/custom/`` of the game folder
   (``base/music/custom/song.mp3``), which play on pure servers too.
   ``*playlist``: the tracks of your playlist (``s_musicPlaylist0``),
   ``*jk2``: every track of Jedi Knight II's, ``*own``: every file of
   ``music/custom/``, one after the other (``s_musicShuffle``,
   ``s_musicRepeat``). A private duel still plays the duel music.
   Settings, Audio (GAME OPTIONS in Jedi Knight II's own menus): Match
   Music.

..

:Name: s_menuMusic
:Values: A music track, or ""
:Default: ""
:Description:
   The music of the menus instead of their own; empty: the menus' own.
   Takes the same values as ``s_matchMusic``. Settings, Audio (GAME
   OPTIONS in Jedi Knight II's own menus): Menu Music.

..

:Name: s_musicPlaylist0 ... s_musicPlaylist11
:Values: Music tracks with ``|`` between them
:Default: ""
:Description:
   Your playlist (``*playlist`` in ``s_menuMusic`` and
   ``s_matchMusic``): its tracks in the order they play, in up to twelve
   parts so that each stays a line of the config. Settings, Audio: Edit
   Playlist ticks the tracks.

..

:Name: s_musicRepeat
:Values: "0", "1", "2"
:Default: "1"
:Description:
   What the music player does at the end. 0: it stops after the last
   track. 1: it starts again with the first. 2: it plays the same track
   over and over.

..

:Name: s_musicShuffle
:Values: "0", "1"
:Default: "0"
:Description:
   The music player goes through its tracks in a random order.

..

:Name: s_musicTitle, s_musicTime, s_musicLength, s_musicState, s_musicQueue
:Values: Read only
:Default:
:Description:
   What the music player plays, for the menus: the track's name, how far
   it is and how long (seconds), 0 nothing plays / 1 playing / 2 paused,
   and how many tracks it goes through (0: the menu's or the map's own
   music). The commands ``musicnext``, ``musicprev``, ``musicpause``
   and ``musicseek <seconds>`` drive it; the first three can be bound
   to keys (Settings, Controls, Other; GAME OPTIONS in Jedi Knight II's
   own menus).

..

:Name: s_muteWhenMinimized
:Values: "0", "1"
:Default: "1"
:Description:
   Mute all sounds when client window is minimized.

..

:Name: s_muteWhenUnfocused
:Values: "0", "1"
:Default: "1"
:Description:
   Mute all sounds when client window is unfocused.

..

:Name: r_printMissingModels
:Values: "0", "1"
:Default: "1"
:Description:
   Print a warning when a model fails to load.

..

:Name: r_progressShots
:Values: Integer >= 0
:Default: "0"
:Description:
   For test runs: every so many seconds the frame is saved, without a
   message, as ``progress/<seconds since start>.jpg`` beside the
   screenshots folder, so that a run can be seen from outside while it
   goes. 0: off. Not saved in the config.

..

:Name: con_opacity
:Values: 1 >= Decimal >= 0
:Description:
   Opacity of the in-game console.

..

:Name: con_skipNotifyKeyword
:Values: String
:Default: "" (Not set)
:Description:
   Keyword used by modules to print messags into the console that
   should not appear as notifications. JKA uses the builtin keyword
   ``[skipnotify]`` and some mods seem to have adopted this. To increase
   compatibility with those mods this cvar can be used.

..

:Name: ui_saberR, ui_saberG, ui_saberB
:Values: "0" - "255"
:Default: The player's saber colour
:Description:
   The colour in the menu's SABER COLOR pop-up, which its colour picker
   sets (a disc of hues and sliders). The menu writes the colour into
   the userinfo (``color2``, ``x<rrggbb>``; ``color1`` becomes the
   nearest of JK2's six).

..

:Name: color1
:Values: "<0-5>", then optionally "f<1-3>" and "n<rrggbb>..."
:Default: "4"
:Description:
   JK2's saber colour, one of its six. This engine also keeps a name's
   own colours and font here, after the digit: JK2 reads only the number
   at the start, and every server passes the whole value on to every
   client.

   | f<1-3>: the name's font (1 Ergo, 2 A New Hope, 3 OCR-A)
   | n<rrggbb>...: a colour for each colour code of the name (``^1`` to
     ``^7``), in their order, up to 16

   ``4f2nff8800a0c0ff`` is saber colour 4 with the name in font 2, its
   first colour code drawn orange and its second pale blue. The menus'
   name editor writes it, and the nearest of JK2's colours as the codes
   of the name itself, which is what players on other engines see.

..

:Name: ui_profile
:Values: "0" - "15"
:Default: "0"
:Description:
   The player profile in use, one of ``ui_profile0`` to
   ``ui_profile15``: the Profile list of the menus' player pages.
   Setting it puts that profile's name, character and saber colour on.
   Saved in the global config.

..

:Name: ui_profile0 ... ui_profile15
:Values: A profile, as keys and values
:Default: "" (Not set)
:Description:
   The saved player profiles, in a row from 0. Each is a line of keys
   and values: ``n`` the name, ``m`` the model, ``c1`` and ``c2`` the
   userinfo's ``color1`` and ``color2`` (the saber's colour, and the
   name's colours and font), ``ca`` the custom character last applied.
   While a menu shows, the profile in use takes whatever of those
   settings changes, and the first time the settings as they are become
   the first profile. Saved in the global config.

..

:Name: ui_ai_padawan
:Values: "0" - "15"
:Default: "0"
:Description:
   The AI Padawan chosen in the AI Padawans list (``ai_padawans``),
   one of ``ui_ai_padawan0`` to ``ui_ai_padawan15``. Saved in the
   global config.

..

:Name: ui_ai_padawan0 ... ui_ai_padawan15
:Values: An AI Padawan, as keys and values
:Default: "" (Not set)
:Description:
   The player's AI Padawans, in a row from 0: characters of their own
   that join a game as bots (``g_ai_padawans``). Each is a line of keys
   and values: what a profile keeps (``n``, ``m``, ``c1``, ``c2``,
   ``ca``), ``s`` the skill from 1 to 5, ``id``, which tells the AI
   Padawan from the others whatever it is renamed to, ``net`` the
   network of its own it plays with, ``t`` its teachers, and ``pub``
   its id in the registry once it is public (``pst`` ``r`` once it is
   retired). While the AI
   Padawans list is open, the name, character and colour settings are
   the chosen AI Padawan's (``ui_ai_padawanEdit``: its number plus one,
   0 while they are the player's own) and the server is told nothing of
   them (``cl_holdUserinfo``); the profile in use gives the player's
   own back when the list closes. Saved in the global config.

..

:Name: cl_ai_padawanRecord
:Values: "0", "1"
:Default: "1"
:Description:
   1: Your own play, on any server, is kept for AI Padawans to learn
   from: what you saw and pressed in every 50 ms, as a network is given
   it, goes to ``me/<date>_<time>_<map>.obs`` in the AI Padawans'
   folder (``fs_aiPadawanPath``; a game of less than 10 seconds is not kept), and
   ``ai_padawan_play`` counts it. It stays on this computer. Setup,
   JK2BONSAI, Record My Play.

..

:Name: cl_ai_padawanRecordServers
:Values: "", "0", "1"
:Default: "" (not asked yet)
:Description:
   1: You are recorded on the jk2bonsai servers that record players who
   opted in (``sv_ai_padawanObs`` 3), for the AI Padawans everyone uses:
   your userinfo carries ``aprec``, a recording id made from your owner
   key (``owner.key``), and the registry deletes what was recorded under
   it at your asking (AI Padawans, Training, Delete My Recordings,
   ``ai_padawan_registry recordings forget``). Empty: the first such
   server you play on asks you (``ai_padawan_registry recordme 0|1``).
   AI Padawans, Training, Record Me on jk2bonsai Servers. Saved.

..

:Name: cl_ai_padawanRecording
:Values: "0", "1"
:Default: "0" (read only)
:Description:
   1 while your play is being recorded (``cl_ai_padawanRecord``: you
   are playing, not spectating or watching a demo). The game then shows
   an eye over your head in third person, or at the top right of the
   screen in first person.

..

:Name: cl_ai_padawanTrainAfterGame
:Values: "0", "1"
:Default: "0"
:Description:
   1: When a game you played was recorded (``cl_ai_padawanRecord``) and
   you leave it (or close the game), your AI Padawans train on everything
   recorded so far,
   in the background (``ai_padawan_train``). Only once the trainer was
   downloaded. Setup, JK2BONSAI, Train After Each Game.

..

:Name: cl_ai_padawanTrainPause
:Values: "0", "1"
:Default: "0"
:Description:
   1: Training waits while you are in a game and goes on when you leave
   it; the time it waits does not count. The game keeps
   ``training/pause`` in the AI Padawans' folder while you play.
   Setup, JK2BONSAI, Pause Training While Playing.

..

:Name: cl_ai_padawanTrainMinutes
:Values: a number of minutes, or -1 (Custom: ``cl_ai_padawanTrainCustom``)
:Default: "10"
:Description:
   How long a run of the trainer trains at most. It ends sooner when the
   network stops getting better. A padawan's page, TRAIN, Training Time.

..

:Name: cl_ai_padawanTrainCustom
:Values: 1 to 1440 minutes
:Default: "45"
:Description:
   How long TRAIN trains at most when Training Time is Custom
   (``cl_ai_padawanTrainMinutes`` -1): Training Minutes, below it.

..

:Name: cl_ai_padawanPracticeMinutes
:Values: a number of minutes
:Default: "60"
:Description:
   How long PRACTICE plays at most (``ai_padawan_train practice``): the
   network in use plays games of its own against the stock bots, older
   versions of itself and other networks, on servers nobody sees, and
   learns from how they went. A padawan's page, PRACTICE, Practice Time.
   -1: Custom, ``cl_ai_padawanPracticeCustom``'s minutes.

..

:Name: cl_ai_padawanPracticeCustom
:Values: 1 to 1440 minutes
:Default: "90"
:Description:
   How long PRACTICE plays at most when Practice Time is Custom
   (``cl_ai_padawanPracticeMinutes`` -1): Practice Minutes, below it.

..

:Name: cl_ai_padawanTrainPatience
:Values: a number of rounds
:Default: "3"
:Description:
   TRAIN on a padawan's page stops when this many rounds in a row made no
   better network (Stop When It Stops Improving); 0: it never stops
   early, only at its training time.

..

:Name: cl_ai_padawanPracticeMaps
:Values: "played", "one", "ffa", "list"
:Default: "played"
:Description:
   Where PRACTICE on a padawan's page plays (its Practice options, Maps):
   ``played`` the maps its person plays, ``one`` the map
   ``cl_ai_padawanPracticeMap`` names, ``ffa`` every free-for-all map,
   ``list`` the maps ``cl_ai_padawanPracticeMapList`` names. Maps without
   bot routes are left out of ``played`` and ``ffa``: the game's bots
   stand still there.

..

:Name: cl_ai_padawanPracticeMap
:Values: a map's name
:Default: "ffa_bespin"
:Description:
   The map One Map practises on.

..

:Name: cl_ai_padawanPracticeMapList
:Values: maps' names, with commas between them
:Default: ""
:Description:
   The maps Your Own List practises on; a map the game does not have is
   left out.

..

:Name: cl_ai_padawanPracticeStock
:Values: "0" ... "6"
:Default: "2"
:Description:
   How many of the game's own bots are in each practice game.

..

:Name: cl_ai_padawanPracticeSkill
:Values: "0" ... "5"
:Default: "0"
:Description:
   The game's bots' skill in practice: 0 rising as the padawan does
   well (from where its last practice got to), 1-5 fixed.

..

:Name: cl_ai_padawanPracticeVsPadawans, cl_ai_padawanPracticeVsOlder, cl_ai_padawanPracticeVsNetworks
:Values: "0", "1"
:Default: "1"
:Description:
   Its training partners in practice: the player's other padawans (their
   newest networks), its own older versions, and the player's other
   networks.

..

:Name: cl_ai_padawanPracticeVsPublic
:Values: "0", "1"
:Default: "1"
:Description:
   1: Practice also plays against the public AI Padawans downloaded
   (``ai_padawan_registry get``), those whose grade is near its own:
   the Bonsai Grade where there is one, else the Self-Reported Grade.

..

:Name: cl_ai_padawanRegistry
:Values: An address, "https://..."
:Default: "https://registry.jk2bonsai.online" (the project's own)
:Description:
   The registry of public AI Padawans: a web service apart from every
   game server, where players put the networks of AI Padawans they make
   public and others download them (``ai_padawan_registry``; the AI
   Padawans' Public part). Empty: sharing is off, and nothing is asked
   of or sent to any registry. Only ``https`` addresses are used, and
   ``http://127.0.0.1`` for trying one out on this computer. Windows
   builds only. A config from before 0.8.1 holds it empty (there was no
   registry then): the first start of 0.8.1 or later gives it the
   project's registry once (``cl_ai_padawanRegistryGiven``); emptied after
   that, it stays empty.

..

:Name: cl_ai_padawanRegistryGiven
:Values: "0", "1"
:Default: "0"
:Description:
   1: ``cl_ai_padawanRegistry`` has had its default given once, and an
   empty one is the player's choice. Set by the game.

..

:Name: cl_ai_padawanRegistryAuto
:Values: "0", "1"
:Default: "1"
:Description:
   1: When a TRAIN or a PRACTICE of a public AI Padawan ends, its new
   network is uploaded as its next version. 0: only SHARE on its page
   uploads one.

..

:Name: cl_ai_padawanPracticeForce
:Values: "0", "1"
:Default: "0"
:Description:
   The force rules of practice games: 0 Host Game's (``g_forcePowerDisable``,
   ``g_forcePowerFixed``, ``g_weaponDisable``), 1 its own, the three
   below (Force Rules, SET).

..

:Name: cl_ai_padawanPracticeForceDisable, cl_ai_padawanPracticeForceFixed, cl_ai_padawanPracticeSaberOnly
:Values: as g_forcePowerDisable and g_forcePowerFixed; "0", "1"
:Default: "0"
:Description:
   Practice's own force rules, used when ``cl_ai_padawanPracticeForce``
   is 1: the powers off, the fixed levels, and sabers only.

..

:Name: cl_ai_padawanTrainGpu
:Values: "", "cpu", "cuda"
:Default: ""
:Description:
   What the trainer was downloaded for: the processor (``cpu``, about
   150 MB) or an NVIDIA graphics card (``cuda``, about 2 GB, much
   faster). Set by the answer to the first TRAIN's question; empty: it
   asks.

..

:Name: cl_ai_padawanTrainApplied
:Values: a network's name
:Default: ""
:Description:
   The last network training made that was put in use
   (``sv_ai_padawanNet``), so that a network chosen later is not
   replaced by it again.

..

:Name: cl_ai_padawanNetKeep
:Values: "0", "1", "2", "3", "5", "10", "20"
:Default: "3"
:Description:
   Prune (the Training part's NETWORKS) removes the networks after the newest
   this many; 0: no matter how many there are. The network in use is
   always kept.

..

:Name: cl_ai_padawanNetOlder
:Values: "0", "1", "7", "30" (days)
:Default: "0"
:Description:
   Prune removes the networks older than this many days; 0: no matter
   how old.

..

:Name: cl_ai_padawanNetPoor
:Values: "0", "1"
:Default: "1"
:Description:
   1: prune removes the networks that did no better than always
   choosing the commonest (their report, ``networks/<name>.json``).

..

:Name: cl_ai_padawanNetPruneAfter
:Values: "0", "1"
:Default: "0"
:Description:
   1: when training made a network and it is put in use, the others are
   pruned by the settings above.

..

:Name: cl_ai_padawanTrainPython
:Values: a path to python.exe
:Default: ""
:Description:
   For development: a Python with PyTorch that runs ``trainer/train.py``
   in place of the downloaded trainer (nothing is downloaded).

..

:Name: ui_killTrackerSort
:Values: "1" to "5", "-1" to "-5"
:Default: "2"
:Description:
   What the kill tracker's table is sorted by: 1 the opponent's name,
   2 kills, 3 deaths, 4 kills for every death, 5 duels won. Negative:
   the other way round than usual (names from A, numbers from the most).
   A click on a heading of the table sets it. Saved in the config.

..

:Name: ui_cc_code, ui_cc_skin
:Values: A character's parts, and its colours
:Default: "" (Not set)
:Description:
   The character last made in the character creator.

..

:Name: ui_cc_applied
:Values: "cc_<parts>/<colours>"
:Default: "" (Not set)
:Description:
   The created character last applied: the first tile of the menu's
   character grid.

..

:Name: ui_cc_gridRows
:Values: "0" - "5"
:Default: "0"
:Description:
   Rows of the menu's character grid. 0: as many as show every head.

-----------
Server-Side
-----------

:Name: mv_apiConnectionless
:Valid: "0", "1"
:Default: "1"
:Description:
   Controls if game module may use MVAPI 1 to receive and send
   connectionless packets with arbitrary source and destination. When
   disabled SysCalls always return qtrue as if error occured.

..

:Name: mv_serverversion
:Valid: "auto", "1.04", "1.03", "1.02"
:Default: "1.04"
:Description:
   Decides which gameversion the server will run on. "auto" will host
   a 1.04 server if assets5.pk3 is found, 1.03 if assets2.pk3
   is available and if only assets0.pk3 and assets1.pk3 can be found
   it will host a 1.02 server. *Make sure you have only mods
   compatible with the hosted gameversion in your base/mod directory.
   The dedicated server expects you to know what you are doing.*

..

:Name: mv_httpdownloads
:Valid: "0", "1"
:Default: "0"
:Description:
   Switches http downloads on and off.

..

:Name: mv_httpserverport
:Valid: 0-65535 (TCP Port), Any URL (http://...)
:Default: "0"
:Description:
   If a number is provided it decides on which TCP port the builtin
   HTTP-Server will listen on. If set to zero it will automatically
   choose a port between 18200 and 18215, trying every single one till
   it finds an unused port. Make sure that this port is opened in your
   Firewall / NAT. Since JK2MV 1.1 external HTTP Servers are
   supported. The URL should point to the GameData directory of your
   file server. Note that clients also need at least JK2MV 1.1 in case
   you are using a URL. Older JK2MV versions will not detect the
   availability of HTTP Downloads in this case.

..

:Name: mv_fixnamecrash
:Valid: "0", "1"
:Default: "1"
:Description:
   Blocks the use of chars from the extended ASCII table which can
   cause a crash if used correctly.

..

:Name: mv_fixforcecrash
:Valid: "0", "1"
:Default: "1"
:Description:
   Blocks the use of malformed forceconfig strings which can cause a
   crash if used correctly.

..

:Name: mv_fixgalaking
:Valid: "0", "1"
:Default: "1"
:Description:
   Blocks the use of "galak_mech" as a playermodel on the serverside
   so legacy clients will not crash. Only useful in 1.02 mode.

..

:Name: mv_fixbrokenmodels
:Valid: "0", "1"
:Default: "1"
:Description:
   Blocks the use of "kyle/fpls" and "morgan" as a playermodel. These
   models have invisible parts and thus are some kind of ghosting.
   Only useful in 1.02 mode.

..

:Name: mv_fixturretcrash
:Valid: "0", "1"
:Default: "1"
:Description:
   Removes all blaster missiles from the game before hitting the
   engine limit to prevent players from crashing a server with the
   turret/sentry.

..

:Name: mv_blockchargejump
:Valid: "0", "1"
:Default: "1"
:Description:
   Blocks a hack which can be used to jump higher then normally
   possible.

..

:Name: mv_blockspeedhack
:Valid: "0", "1"
:Default: "1"
:Description:
   Blocks the speedhack which can be used to run faster.

..

:Name: mv_fixsaberstealing
:Valid: "0", "1"
:Default: "1"
:Description:
   Prevents spectators from stealing saber.

..

:Name: mv_fixplayerghosting
:Valid: "0", "1"
:Default: "1"
:Description:
   Prevents "player ghosting" bug, where players can freely walk
   through affected player.

..

:Name: mv_resetServerTime
:Valid: "0", "1", "2"
:Default: "1"
:Description:
   Reset internal server time on map restart. Helps to avoid high
   server time bugs. Breaks queue in duel gametype on basejk. May
   cause issues with other mods.

   | 0: Never (compatible)
   | 1: Always except in Duel gametype
   | 2: Always

..

:Name: sv_autoWhitelist
:Values: "0", "1"
:Default: "1"
:Description:
   Automatically add IPs of players to a whitelist. Whitelisted IPs
   are can still access the server while it's under a DOS attack and
   they are stored in ipwhitelist.dat file. Collecting IP addresses
   without consent may be against European Union's General Data
   Protection Regulation.

..

:Name: sv_enforceSnaps
:Values: "0", "1"
:Default: "0"
:Description:
   Ignore the client preference for "snaps" and try to send a snapshot per
   server frame (sv_fps) if sv_maxSnaps and the client rate permit it.

..

:Name: sv_floodProtect
:Values: Integer >= 0
:Default: "3"
:Description:
   | 0: Disable flood protection.
   | 1: Original flood protection - 1 client command per second.
   | 2+: Relaxed flood protection - Allow sv_floodProtect commands
   at once (burst), after this 1 command per second (rate).

..

:Name: sv_ai_padawanNet
:Values: A network's name
:Default: ""
:Description:
   The network that plays AI Padawans (``g_ai_padawans``): the file
   ``networks/<name>.jkpn`` in the AI Padawans' folder (``fs_aiPadawanPath``). It presses the bot's keys in place of
   the bot code, from what the bot sees. A network that learned a
   style plays in it (its own, the style of the player it was trained
   on). Empty, or a file that
   cannot be used: the bot code plays them, as it plays the other bots.
   An AI Padawan whose userinfo names another network
   (``ai_padawan_net``: an ``ai_padawan_add`` line's ``net``) is played
   by that one; the trainer's practice uses it for older versions of
   the network. Networks made for the earlier version of what a bot
   sees still play. ``ai_padawan_net`` says what is loaded.

..

:Name: sv_ai_padawanNetLoaded
:Values: "0", "1"
:Default: "0" (read only)
:Description:
   1: A network plays the AI Padawans (``sv_ai_padawanNet``).

..

:Name: sv_ai_padawanObs
:Values: "0", "1", "2", "3"
:Default: "0"
:Description:
   1: While a game is recorded (``sv_gameRecord``), what each player
   saw and pressed in every 50 ms of it, as a network is given it,
   goes to ``hosted/<name>.live.obs`` (``fs_aiPadawanPath``). ``gamereplay <name>
   observe`` makes the same file from a recording later. 2: only the
   AI Padawans ``sv_ai_padawanNet`` plays (the trainer's practice). With
   ``sv_ai_padawanObsFile`` set, each level's goes to that file instead,
   recorded or not. 3: only the players who opted in (their userinfo's
   ``aprec``, their recording id), each to a file of their own:
   ``recordings/<recording id>/<date>_<time>_<map>_<client>.obs`` (less
   than 10 seconds is not kept). The free-for-all server jk2bonsai ffa
   sets it. In the server's info (the game asks a player who has not
   answered whether to be recorded). Not saved.

..

:Name: sv_ai_padawanObsFile
:Values: A file name in the AI Padawans' folder
:Default: ""
:Description:
   With ``sv_ai_padawanObs``: the file each level's observations go
   to (``fs_aiPadawanPath``), and beside it ``<name>.clients``, who
   each client was. The trainer's practice servers set it. Not saved.

..

:Name: sv_ai_padawanTemp
:Values: Decimal >= "0"
:Default: "1"
:Description:
   How freely a network that plays AI Padawans chooses
   (``sv_ai_padawanNet``). 1: by the chances it learned. Towards 0:
   always what it thinks most likely.

..

:Name: sv_gameRecord
:Values: "0", "1", "2"
:Default: "0"
:Description:
   Records the games this computer runs as a server, each level to a
   file of its own in the AI Padawans' folder (``fs_aiPadawanPath``),
   whatever mod runs: ``hosted/<map>_<date>_<time>.svrec``.

   | 0: Off
   | 1: What the game was given: every player's input, their commands
     and chat, their names and characters, and the settings the game
     read
   | 2: The same, and every player's and entity's state after each
     frame

   ``gamereplay`` runs a recording again to the same result. A
   recording holds what everybody in the game did and wrote; it stays
   on this computer. A player's password and address are not written.
   Takes effect when the next level starts. Off at every start,
   whatever a config says: turn it on in the start line (``+set
   sv_gameRecord 1``) or from the console. It is in no menu, and
   AI Padawans do not learn from these recordings.

..

:Name: sv_gameRecordFile
:Values: A file's name
:Default: "" (read only)
:Description:
   The file the level under way is recorded to (``sv_gameRecord``).

..

:Name: sv_gameRecording
:Values: "0", "1"
:Default: "0" (read only)
:Description:
   1 while the server records the game (``sv_gameRecord``). It is in the
   server's info, so every player with this engine sees an eye over the
   head of each player whose play is recorded (bots and AI Padawans are
   not), and at the top right of the screen in first person.

..

:Name: sv_hibernateTime
:Values: Integer >= 0
:Default: "0"
:Description:
   Switches the server to a hibernation mode in which it
   uses less CPU power when no player is connected.
   The value is the time in milliseconds after which it automatically
   switches to the said state when the last player disconnected from the server.
   The value zero disables hibernation mode.

..

:Name: sv_hibernateFps
:Values: Integer >= 1
:Default: "5"
:Description:
   The fps to use while the server is in hibernation mode.

..

:Name: sv_maxOOBRate
:Valid: 1-1000
:Default: "20"
:Description:
   Max out-of-bound requests handled per second. Increasing rate
   improves server responsiveness at the cost of higher CPU usage.

..

:Name: sv_maxRate
:Valid: "0", Integer >= 1000
:Default: "90000"
:Description:
   Maximum rate for each client. The client rate limits the maximum amount of
   snapshots sent to a client.

..

:Name: sv_maxSnaps
:Valid: Integer > 0
:Default: "30"
:Description:
   Maximum amount of snapshots each client should receive. This can also be
   limited by the client rate.

..

:Name: sv_minRate
:Valid: Integer >= 1000
:Default: "1000"
:Description:
   Minimum rate for each client. The client rate limits the maximum amount of
   snapshots sent to a client.

..

:Name: sv_minSnaps
:Valid: Integer > 0
:Default: "1"
:Description:
   Minimum amount of snapshots each client should receive. This can also be
   limited by the client rate.

..

:Name: sv_pingFix
:Values: "0", "1"
:Default: "1"
:Description:
   Enable more accurate and bug-free ping calculation.

..

:Name: sv_turbo
:Values: "0", "1"
:Default: "0"
:Description:
   1: A dedicated server runs a frame of the game each time round
   without waiting for the clock: games between bots and replays of
   recorded games (``gamereplay``) pass many times as fast as they are
   played. Not for a server people play on. Not saved.

..

:Name: sv_dynamicSnapshots
:Values: "0", "1"
:Default: "1"
:Description:
   Try to send partial snapshots if a snapshot message would otherwise overflow.
   This should help to avoid clients from dropping due to
   ``CL_ParseServerMessage: read past end of server message`` when maps or mods
   cause a lot of commands to be sent to a client in a short interval on a busy
   server.

..

:Name: g_ai_padawans
:Values: "0", "1", "2", "3"
:Default: "1"
:Description:
   Who may bring AI Padawans of their own into the game
   (``ai_padawan spawn``, the menus' AI Padawans list).

   | 0: Nobody
   | 1: The player whose computer runs the game
   | 2: Every player
   | 3: Every player, but only their own public AI Padawans, by a pass
     from the registry: the game asks for one with the owner's key, the
     server keeps the spawn waiting (``ai_padawan_wanted``) and its helper
     (``registry/ffaserver.py``) redeems it, downloads the padawan's newest
     network and lets it join (``ai_padawan_add_for <client> <pass>
     <line>``) or tells the player why not (``ai_padawan_refused``). The
     free-for-all server jk2bonsai ffa sets it.

   An AI Padawan is a bot with the name, character and lightsaber
   colour its owner gave it. It takes a player's place and leaves when
   its owner does. ``ai_padawan_add`` in the server's console adds one
   whatever the value.

..

:Name: g_ai_padawanDuels
:Values: "0", "1"
:Default: "0"
:Description:
   1: The duels here are the AI Padawans': players who join can only
   watch (they start as spectators and cannot join a team), so nobody
   can interfere. The registry's duel server sets it
   (``registry/duelserver.py``). Shown in the server's info.

..

:Name: g_ai_padawansPerPlayer
:Values: Number >= 0
:Default: "4"
:Description:
   How many AI Padawans of one player can be in the game at once. In the
   server's info, so the menus grey the spawn icons when a player has as
   many in as it allows.

..

:Name: g_voteKinds
:Values: The votes allowed, separated by spaces (``map nextmap``)
:Default: ""
:Description:
   With ``g_allowVote`` 1: the only votes players may call; any other is
   refused with the list. Empty: every vote. The free-for-all server
   jk2bonsai ffa allows ``map nextmap``.

..

:Name: g_forcePowerFixed
:Values: a digit for each force power, in the order of g_forcePowerDisable's bits
:Default: "0"
:Description:
   Force powers every player has at a fixed level, whatever they chose:
   0 the player's choice, 1-3 that level ("0003" fixes the fourth power,
   Push, at 3). A fixed power costs no force points, and when any power
   is fixed every player is on the light side. A power that
   ``g_forcePowerDisable`` turns off stays off. In the serverinfo: the
   force page shows the fixed powers locked. Host Game, Force Rules.
   Takes effect from the next map.

..

:Name: g_moveSets
:Values: "0", "1"
:Default: "0" (read only, set by the game module)
:Description:
   1: This server's game module chooses the movement sets' animations
   itself (it found a mod's ``movesets.cfg``). On a server that does
   not, the client's game module translates JK2's (``cg_animSets``).

============
New Commands
============

* ``ai_padawans``: the AI Padawans list, your own characters that join a game as bots; in a game it
  opens over the in-game menu (a key can be bound to it)
* ``ai_padawan spawn "<padawan>" [team]``, ``ai_padawan remove [id]``: what the AI Padawans list's
  Spawn and Remove send the server (``g_ai_padawans``)
* ``ai_padawan_add "<padawan>" [team]``: in the server's console, an AI Padawan joins as a bot.
  ``<padawan>`` is a line of keys and values:
  ``\n\<name>\m\<model>\c1\<color1>\c2\<color2>\s\<skill 1-5>\id\<id>[\net\<network>]``
* ``ai_padawan_play``: what is kept of your own play, which your AI Padawans learn from
  (``cl_ai_padawanRecord``), and the network in use. ``ai_padawan_play list`` names every recording.
  It keeps ``profiles.txt`` in the AI Padawans' folder (``fs_aiPadawanPath``), on this computer only.
  Other players' play is not learned from: an AI Padawan of someone else's comes as a public one
* ``ai_padawan_registry``: the public AI Padawans (``cl_ai_padawanRegistry``; the AI Padawans' Public
  part and a padawan's SHARE). ``refresh`` asks the registry for the list; ``select <row>``, ``up``,
  ``down``, ``sort [rating | new | name]``, ``find [text]``; ``view [current | archive | downloaded]``
  says which list: the registry's own (the AI Padawans made for its newest version), its archive (the
  others, for a game of an older version) or the copies on this computer, which needs no registry.
  ``get`` downloads the picked one (its network, checked against the registry's checksum), ``forget``
  puts the copy in the Recycle Bin, ``spawn`` and ``unspawn`` let it join or leave the game you are
  in. One this game cannot play (made for a version of what a bot sees and does it does not know) is
  marked incompatible: ``get anyway`` downloads it all the same, its copy is kept and neither joins a
  game nor practises nor teaches, and ``prune`` puts the copies made for an older version than this
  game plays in the Recycle Bin (never one made for a newer version). ``publish [id]`` makes a padawan of yours public or uploads its
  network as a new version; ``retire [id]`` retires it (it takes no more versions, still duels on the
  duel server, and trains no more here); ``sync`` checks the copies here against the registry and
  fetches their grades. ``key`` shows your owner's key's fingerprint (the key itself is ``owner.key``
  in the AI Padawans' folder: keep a copy), ``email [address | none]`` gives the registry an address
  for a lost key, ``recover [address]`` asks for a new key by a link mailed to it and ``recovered``
  takes it into use once the link was opened
* ``ai_padawan_own <id>``: a padawan's own networks. ``new [network]``, ``history``, ``use <network>``,
  ``teacher <id:share,... | none>`` (the padawans it learns from beside your play: another padawan's id,
  or ``pub<registry id>`` for a downloaded public one; the share in percent), ``page``, ``delete``
* ``ai_padawan_train``: trains a new network from everything in the AI Padawans' folder, in the
  background, with an icon by the clock that stays after the game is closed (a padawan's page, TRAIN).
  The first time it asks whether to download the trainer (Python and PyTorch) into ``runtime/`` of
  that folder. When a run is done, its network plays the AI Padawans from the next map
  (``sv_ai_padawanNet``). Also ``ai_padawan_train cpu | cuda`` (the answer: download for the
  processor or an NVIDIA card, then train), ``cancel``, ``stop`` (nothing is written: the network in use stays)
  and ``status``. ``ai_padawan_train practice`` (a padawan's page, PRACTICE) has the network in use play games
  of its own on servers nobody sees, against the stock bots, older versions of itself and other networks,
  and learn from how they went (``cl_ai_padawanPracticeMinutes``); a network practice made carries on
  where its practice ended (the stock bots' skill it reached, its practice so far counted on). The game starts ``jk2bonsaitrainer.exe``
  beside it, which can also be run itself: ``jk2bonsaitrainer.exe train [--kind copy|practice] [--from <network>]
  [--basepath <game>] [--gpu cpu|cuda] [--minutes <m>] [--data <folder>]``
* ``ai_padawan_nets``: the networks training made (the Training part's NETWORKS), newest first, with how often
  each was right on play it did not learn from (and always guessing the commonest), the play it learned
  from and its size. ``select <row>``, ``up``, ``down``, ``use`` (the picked one plays the AI Padawans
  from the next map), ``delete`` (to the Recycle Bin, never the one in use), ``prune`` (what the
  ``cl_ai_padawanNet*`` settings name, to the Recycle Bin), and ``keep | older | poor | after`` (the
  next value of a prune setting).
* ``ai_padawan_net``: what plays the AI Padawans (``sv_ai_padawanNet``).
  ``ai_padawan_net random <name> [seed] [H E heads G]`` writes a network of random weights to
  ``networks/<name>.jkpn`` of the AI Padawans' folder, for tests
* ``bloominfo [reset]``: the state of the HDR bloom, and its timings (``r_bloomProfile``)
* ``bonsai_addons``: lists the add-ons beside the game (``cl_addons``);
  ``refresh``, ``next`` and ``open`` are what the menu uses
* ``bonsai_addonlist``: lists the add-ons that can be got
  (``cl_addonList``); ``refresh``, ``next``, ``get`` and ``stop`` are what
  the menu uses
* ``changelog``: What's New, the changes in every version of jk2bonsai (``cl_whatsNew``)
* ``charCreator menu``: opens the character creator. The menu drives it
  with the same command: ``next <slot>``, ``prev <slot>``, ``random``,
  ``apply``, ``turn <degrees>`` and more (ui_charcreator.c)
* ``clothphys_list``: the cloth and hair pieces drawn lately
* ``clothphys_edit [<key>|next|prev|part <id>]``: picks the piece to
  tune and copies its settings into the ``r_cloth_*`` cvars
* ``clothphys_save``: writes them as that piece's settings file
* ``clothphys_reload``: reads the settings files again
* ``clothphys_defaults``: puts the piece's own settings back into the cvars
* ``emojilist``: the emoji codes (``:name:``) that names and chat may use (``cl_emoji``)
* ``input_inject mouse <dx> <dy> | button <0|1> | wheel <1|-1> | key <name> | text <text> | cmd <commands>``:
  queues mouse and key input and typed characters as if they came from the devices,
  for test scripts; ``cmd``: console commands, run after what the input queued before them
  (a menu click's ``exec`` goes to the end of the command buffer, behind a script's steps)
* ``gamereplay <name> [states] [observe] [quit]``: on a dedicated server, the recorded game
  ``hosted/<name>.svrec`` of the AI Padawans' folder (``sv_gameRecord``) again, frame for frame, as fast as the computer
  allows with ``sv_turbo``. It says how many frames came out other than recorded (none, when the
  game data is the same). ``states``: every player's and entity's state after each frame goes to
  ``hosted/<name>.states.svrec``. ``observe``: what each player saw and pressed, as a network
  that plays AI Padawans is given it, goes to ``hosted/<name>.obs``. ``quit``: the server quits
  when the recording ends

==================
Undocumented Cvars
==================

* com_maxfpsMinimized
* com_maxfpsUnfocused
* in_nograb
* mv_coloredTextShadows
* net_dropsim (dev cvar)
* net_enabled
* r_allowsoftwaregl
* r_convertModelBones
* r_loadSkinsJKA
* r_noborder
* r_centerWindow
* s_sdlBits
* s_sdlSpeed
* s_sdlChannels
* s_sdlDevSamps
* s_sdlMixSamps

=============
Other Changes
=============

* cl_avidemo replaced by cl_aviFrameRate
* A game you host from the menus places the players' skeletons (where a lightsaber is) exactly as a
  dedicated server does. The smoothing that is meant for the picture used to be applied to the
  game's own skeletons too, on such a server only
* cl_conspeed renamed to con_speed
