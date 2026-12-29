# Changelog

What changed in each version of jk2bonsai, newest first. The game shows a version's notes the
first time it starts after an update (What's New, in Setup, JK2BONSAI, or `changelog` in the console),
and each release on GitHub carries its section.

## 0.11.1

- **Get add-ons from the menu.** ADD-ONS is now always in the main menu, and GET ADD-ONS in it shows
  what there is: what each one does, how big it is and who made it. GET downloads it, checks that it
  is the file listed and puts it in the right place. Nothing is downloaded or started until you
  press the button, and only from the main menu.
- **Updates for the ones you have.** If you have an add-on, the main menu tells you once when a newer
  version is out, and UPDATE fetches it. What the add-on built stays. `cl_motd 0` turns the check
  off, together with the check for jk2bonsai itself.
- **The right folder.** The notes of 0.11.0 told you to unpack an add-on into the `addons` folder. Its
  zip already has that folder in it: unpack it into jk2bonsai's own folder, the one with
  `jk2bonsai.exe`. If you followed the old notes, jk2bonsai now finds it there too.

## 0.11.0

- **Add-ons.** jk2bonsai can now have programs of others beside it that make things for the game.
  Unpack one into jk2bonsai's folder, where `jk2bonsai.exe` is, and the main menu shows ADD-ONS:
  what the add-on does, whether what it made still fits your version, and OPEN, which starts it.
- **Updates keep them.** An update leaves your add-ons and what they made alone. When a new version
  needs something made again, the main menu says so once.
- **Only you can add one.** The game downloads no add-ons. Servers and mods cannot start one, and
  no add-on can be started during a game. An add-on is a program like any other on your PC, so
  only use ones you trust.

## 0.10.0

- **AI Padawans feel the fight (version 5).** A padawan now knows when it is hit and from which
  way, when its saber blocks and when a blow lands, whether it is knocked back, a saber lock's
  time and who is pushing, and where its thrown saber is. It also knows when another player
  blocks or is struck, and which thrown saber is its own.
- **A sharper perception.** New padawans are made with a new perception that also reads the
  fight. It sees a deadly fall coming 3 seconds ahead, while the padawan still stands at the
  edge. Padawans made with the earlier perceptions keep theirs and keep playing as they are.
- **Padawans that stop walking off the edge.** Combat training used to keep an early round
  whenever it had to step down to weaker stock bots, throwing away everything learnt after.
  It now keeps the round that did best. In our test a padawan trained for an hour fell to its
  death 19 times in its grade where it used to fall 80, and graded Initiate to Padawan instead
  of below the weakest stock bot.
- **Rewards for fighting on purpose.** Combat Training now counts a blocked saber in a padawan's
  favour, a hit it was warned of against it, and a warning it came through unhurt in its favour.
  A deadly fall now costs more than a death alone.
- **Fairer ratings.** A padawan's rating no longer drops a whole skill when its falls cancel out
  what it scored: every life it lost counts once, whoever ended it.
- **When It Fights is gone.** A padawan decides when to fight the way its master would, never by
  sliders. A padawan that had them set simply drops them.

## 0.9.0

- **AI Padawans see the world around them (version 4).** A padawan now gets a depth view: 84
  distance readings fanned across what it faces and 8 points on the ground ahead. Each says how
  far, how high against its feet, and whether it is floor, wall, sky or lava.
- **One perception for every padawan.** A network that comes with the game turns what a padawan
  sees into what it knows: what each player is about to do, who is about to hurt it, where it
  would fall, where there is room to run. Copying, combat and navigation all work from it.
- **A memory of who it meets.** During a game a padawan remembers each player it has seen. The
  memory is for that game only and is never saved.
- **When It Fights.** A new screen on Customize: how big a threat makes it fight, how much its
  master's habits count, how long it holds a fight and how long it waits before ending one.
- **Your padawans move over with REFLECTION.** A padawan trained again becomes a version 4
  padawan. Your recordings of version 3 get the depth view added once; the originals are kept
  in a `v3` folder beside them. Padawans of versions 2 and 3 keep playing as they are.
- **Fewer falls.** In our test a padawan with one hour of Navigation Training on version 4 no
  longer fell to its death in duels against the stock bots.
- **For the curious.** `cl_ai_padawanShowView 1` draws your own depth view over the game, and
  `ai_padawan_reobserve` adds the depth view to a recording of version 3.

## 0.8.9

- **Scores, not only ranks.** A padawan's combat now has a rating, like chess: 1400 beats the
  stock bots at skill 4 about half the time. A tier name goes with it, from Initiate to Jedi
  Master. Navigation has points. Pages and the Public list also show where it stands among the
  public padawans, for example "Bonsai 1412 - Jedi Knight - #7 of 40".
- **Levels for each map.** After a run, a padawan is tested on every map of that run. Its page
  has a table of its levels by map, and levels on maps it did not play this time are kept.
- **Training builds on itself.** Combat and Navigation Training each carry on from that kind's own
  last run, even when the other kind ran in between.
- **Map and rotation.** While a padawan trains, its page shows the map now and the maps in rotation.
- **Force jumps in Navigation Training.** Drills now send padawans to places only a Force jump
  reaches, ledges no one has walked to yet included, and reward them for getting there.
- **Choose your hilt.** Click the lightsaber on the player page: the Saber Color screen now has
  Kyle's, Luke's, Desann's and a Reborn's hilt. Other jk2bonsai players see the hilt you chose.
- **A real lightsaber in the menus.** The saber picture is now a 3D saber in your colour, and your
  character stands larger, holding the saber lit, centred in its space.
- **One Name row.** Your profiles are a dropdown list by name, with icons to add, rename and
  delete one. The Custom Character screen has lost its halo.

## 0.8.8

- **Your AI Padawans have their own side and Force powers.** FORCE POWERS on Customize and on
  Create New AI Padawan opens a Force page for the padawan, like your own: light or dark side, and
  a level for each power. It uses them wherever a server lets players choose; a server's Force
  Rules still come first. New and existing padawans start with a copy of yours.
- **No more short hops.** Padawans used to join with no Force powers at all, so Jump was stuck at
  level 1. One with no powers of its own now gets the normal Jump 3.
- **Training has Force Rules too.** Combat and Navigation Training each have a Force Rules row:
  Host Game's, Training's Rules (at first like our servers: Jump, Saber Attack and Saber Defence at
  3, nothing else, sabers only; SET changes them) or Its Own Force Powers.
- **Pictures of other people's created characters.** A padawan or player wearing a character made
  on another PC now shows its portrait, made on your PC the first time it is needed, rather than
  the placeholder. It needs the character parts installed on your PC.
- **The Overview's cards** have customize, share, spawn and remove icons, and their status lines are
  tighter. **A padawan's page** reads like a profile: its grades and levels, and an Active network
  box.
- **In a menu theme**, the Overview, MY PLAY DATA, PUBLIC and a padawan's page are pages of the
  theme's own.

## 0.8.7

- **See how your AI Padawans improve.** Each training page has a table while it runs: where each
  number started, where it is now, its best, and an arrow and a small chart. Each pop-up lists its
  past runs, green up or red down against the run before.
- **Combat Level and Navigation Level.** Every run now ends with a short test of both, so you can see
  whether a padawan kept its skills after a training. Its page shows both and what changed them.
- **The networks on a padawan's page are a dropdown**, the newest first. Hover over one to compare it
  with the one in use: levels, kills, deaths, damage, places reached. Better is green, worse red.
- **The Overview is cards**: one per padawan, sized to fit up to 16 with no scrolling, each with its
  Training, League and Spawned status. Spawning shows the moment you click, and if it can't join,
  the card says why.
- **TRAINING is now MY PLAY DATA**, with REFLECT NOW. Turn on Then Reflect My AI Padawans to reflect
  every padawan that copies you afterwards; each keeps its combat and navigation training.
- **REFLECTION keeps fighting a padawan learned**, also from the older whole-network combat training,
  and says what it keeps before you start it.
- **Options:** From Its Teacher shows only when a teacher is chosen. Custom values for Stop When It
  Stops Improving, Drills, From Its Teacher and Stock Bots.
- **The training tray icon** shows a small chart of the score with an up or down arrow.
- **The Windows Snipping Tool works in the game**: Win+Shift+S frees the mouse until you click back
  in the game.

## 0.8.6

- **NAVIGATION TRAINING is here.** On each padawan's page, with its own options: how long, which
  maps, and how much of it is drills. It teaches a navigation specialist to get where it is going:
  to an enemy, away from one, to an item, or out exploring. Drills send it out of the fights to far
  and high places. Its copy, its intent model and its combat specialist stay as they were.
- **A padawan now chooses what to do out of a fight**, as its person did: hunt, get away, fetch an
  item, roam or wait. It learns those choices in REFLECTION, beside when it fights. Getting away can
  end a fight.
- **Walking maps, made from play only.** A padawan finds its way by where people actually went,
  jumps to high places included, never by bot routes. REFLECTION adds its person's games; the
  jk2bonsai ffa and duel servers add theirs.
- **An older version of the game** plays such a padawan's copy and intent model, as before.

## 0.8.5

- **TRAIN is now REFLECTION, and PRACTICE is now COMBAT TRAINING.** An AI Padawan is now made of
  parts: its copy of how its person plays, an intent model of when they fight, and specialists.
  REFLECTION learns both the copy and the intent model from what was recorded of its person.
- **Combat training improves only its fighting.** It trains a combat specialist that takes over
  while the intent model says a fight is on. How it moves outside fights, and when it starts one,
  stay as its person taught it. Networks practised before keep playing as they did.
- **NAVIGATION TRAINING** shows on each padawan's page, greyed: it comes later. The page also says
  which parts its network holds.
- **The settings follow the new names:** Reflection Time, Combat Training Time, Reflect After Each
  Game.
- **Public padawans share their parts.** An older version of the game plays the copy alone.

## 0.8.4

- **jk2bonsai ffa plays to the fraglimit.** A game there no longer stops after 15 minutes, and
  force comes back four times as fast: a full bar in 5 seconds.
- **Recordings of how you play now note who hit whom:** who hurt you and whom you hit, in your own
  recordings and on jk2bonsai ffa if you agreed to be recorded. Training will use it to tell who
  started a fight. Nothing changes for your AI Padawans, and your older recordings train as before.

## 0.8.3

- **jk2bonsai ffa, a free-for-all server for players.** It is in the game's server list (Join):
  Bespin's streets to start with, lightsabers only, Force Jump, Saber Attack and Saber Defend at
  their highest and the other powers off, and votes for maps only.
- **Bring your own AI Padawan there.** Its spawn icon in the overview brings one of your public
  padawans into the game, at its newest version: one at a time, only your own, and it leaves
  when you do. A private padawan is greyed there; share it first.
- **Help train the AI Padawans everyone uses.** The first time you play on jk2bonsai ffa, it asks
  whether it may record how you play: what you see and press, not your chat or your name. Say yes
  and your games there are kept on the jk2bonsai servers for training. Training has the switch,
  **Record Me on jk2bonsai Servers**, and **Delete My Recordings**, which says how much there is
  and deletes it for good.

## 0.8.2

- **PRACTICE no longer goes straight back to Idle.** With more stock bots than the trainer had
  names for (five or six), a practice stopped before its first game. Now the names come round
  again, and a run that fails says so in red in the overview, its page saying why.
- **The overview's rows say more.** Under each padawan's name: what it is doing and, when it is
  public, how it stands on the duel server (Duelling now, how many placement duels it has had,
  its rank). A globe marks a public padawan and a bonsai its Bonsai Grade, from a seedling for
  Initiate to a full tree for Jedi Master.
- **Spawn and remove are icons in the overview**, beside each name, in place of SPAWN and REMOVE
  on the padawan's page. Each is lit only where it works: spawn while the padawan is not in the
  game you host, remove while it is.
- **Training Time and Practice Time can be Custom**: a row of minutes appears, 1 to 1440.

## 0.8.1

- **Sharing is on.** The project's registry is open at `https://registry.jk2bonsai.online`, and the
  game uses it from the start: **SHARE** on a padawan's page makes it public, and Public lists
  everyone's. A duel server runs beside it, so a public padawan starts duelling for its **Bonsai
  Grade** soon after it is shared. To keep sharing off, empty `cl_ai_padawanRegistry` in the
  console; the game then leaves it empty.
- **Each row of Public has its padawan's picture**, as the rows of your own padawans do.
- **The archive.** Public's list is of the padawans made for the newest version of the game; the
  others are kept in an archive, still duelling. A switch above the list shows **Current**, **The
  Archive** or **Downloaded** (the copies on this computer).
- **A padawan this game cannot play says so**, and why. Its copy is kept, but it cannot be
  spawned, teach or join a practice. **GET** asks first before downloading one, and **REMOVE OLD
  COPIES** moves the copies made for an older version to the Recycle Bin, after asking.

## 0.8.0

- **An AI Padawan gets a grade.** At the end of every TRAIN and PRACTICE it is tested against the
  game's own bots at each of their five skills, with lightsabers only. The highest skill it beats is
  its **Self-Reported Grade**, from Initiate to Jedi Master, shown on its page and in the overview.
  While the test runs, the padawan says "Testing its grade".
- **Teachers.** The options of TRAIN and PRACTICE end with **Teacher** and **From Its Teacher**:
  pick another of your padawans, and how much of what this one learns comes from it, from 20
  percent to all of it. A padawan's page says who teaches it.
- **Public takes the place of Players Seen.** The tab's third part is for sharing AI Padawans
  through a registry. **SHARE** on a padawan's page makes it public; Public lists the registry's
  padawans, each with its rank and its **Bonsai Grade** from duels between AI Padawans on a duel
  server, to get, spawn, practise against or pick as a teacher. **Sharing is off for now:** there
  is no registry to use yet, and until one is set (`cl_ai_padawanRegistry`) nothing is asked or
  sent.
- **Nobody is watched any more.** An AI Padawan learns from your own play and from its teachers,
  and from nobody else. Players Seen and its questions are gone, and so are NEW STYLE, the style
  blend and It Learns From. What an older version kept about other players is dropped the first
  time the game reads its file.
- **Record Games is gone from the menus.** A recording of a game you host trains nobody now.
  `sv_gameRecord` still records for `gamereplay`, from a server's start line or the console, and
  it is off at every start: a game that had Record Games on stops recording.

## 0.7.2

- **The AI Padawans tab is an overview of your padawans.** **CREATE NEW AI PADAWAN** opens a page
  of its own, with the same choices as Customize, where **CREATE** makes the padawan and **CANCEL**
  goes back. Click a padawan to open its own page, titled with its name: **SPAWN** and **REMOVE** are
  there now, with **BACK** and **DELETE**. **Customize** shows the padawan's name in its title and
  keeps only that padawan's own settings.
- **BACK in place of CLOSE** on the overview, Training and Players Seen. BACK is where each look's
  Setup has it: bottom right in Jedi Knight II's look, and where the theme puts it in a theme.
- **Error messages show again.** After a real error, such as a lost connection, the main menu drew
  over the error box in both looks, so it couldn't be seen. Now it shows over the main menu, as it
  does in Jedi Knight II, and OK or Escape closes it.
- **Creating a padawan no longer crashes the menus.** After CREATE the menu could scroll a picture
  instead of the character list and crash. Only lists scroll now.

## 0.7.1

- **An installed menu theme is used again.** 0.7.0 took one of Jedi Knight II's own look's parts for a
  theme when none had been chosen, so the menus stayed in Jedi Knight II's look and Menu Theme in Setup
  showed "creator". Now the installed theme is taken, and the wrong choice 0.7.0 saved is put right by
  itself. A look you chose yourself stays as it is.

## 0.7.0

- **The menus are the engine's own, and a theme only changes how they look.** Every screen, tab, row,
  button and pop-up now comes with the engine, so an update brings new pages and settings to every
  player, whatever theme they use. Without a theme the menus look as Jedi Knight II's do; **Menu Theme**
  in Setup, JK2BONSAI, picks an installed theme, and the menus reload in its look. A theme can rename,
  move and restyle things, but it can't leave anything out.
- **The pop-ups match the menus around them**: downloads, updates, bug reports, What's New, the music
  playlist, the kill tracker, the name editor, saber colour, Force Rules and the AI Padawans' pages. They
  look like the rest of the menus in Jedi Knight II's look and in a theme.
- **The character creator also works in Jedi Knight II's look**, laid out like Setup, whenever a set
  of character parts is installed. Without one the character grid shows only the standard models, and
  it has as many rows as the look gives it.
- **Escape on the Player page in the game goes back to the game's menu** instead of closing every menu.
- **Other mods' menus still load.** A mod's menu with the name of one of the engine's screens gives way
  to that screen, and any other menu loads as the mod wrote it. A mod can also add its own tabs, rows
  and pop-ups to the engine's screens, and every theme shows them.

## 0.6.1

- **AI PADAWANS in Setup**: a tab of its own beside JK2BONSAI, on the main menu and in the game,
  opens the AI Padawans tab. JK2BONSAI no longer has an AI Padawans row.
- **Force Rules shows every choice at once**: each power's row has Off, Choice, 1, 2 and 3 side by side,
  and one click picks one. The Neutral, Light Side and Dark Side headings have the same row to set all
  their powers at once, for example every dark power off or every neutral power at 3. A heading's row
  is lit while all its powers have the same rule.
- **Sabers Only left Host Game's Force Rules**: Host Game's own Lightsaber Only does that. It stays in an
  AI Padawan's practice rules, which have no other switch for it.
- **Host Game's bot slots open a list**: a click shows Human and every bot to pick from, instead of
  clicking through them one at a time. The right mouse button still steps back.

## 0.6.0

- **AI Padawans have a tab of their own** on the main menu and in the game's menu: Custom Padawans,
  Training (what is recorded and its settings, moved from Setup, and TRAIN, PRACTICE and NETWORKS for the
  shared network new padawans start from, moved from Players Seen) and Players Seen (who is who).
- **Custom Padawans** is a list like a friends list: each padawan with a portrait of its character, its
  name and what it is doing (Idle, Waiting, Training, Practising). ADD makes a new one: who it copies (you,
  or a player you have seen), its looks (a saved character, one from the list, or one you make) and the
  network it starts from (the shared one trained on everyone, or any network you have, older ones too).
- **Each padawan has its own network**, copied when it is made, and plays it in games. Click a padawan for
  its page: CUSTOMIZE, TRAIN (learns more from new play of its person), PRACTICE (games of its own), STOP,
  its earlier networks with a way back to one, and how a run is going: time, rounds, map, the game's bots'
  skill, its score now and at the start, the best so far, and how it does against each opponent. One run
  goes at a time; the others wait their turn.
- **TRAIN and PRACTICE have options**, with help on each: training time, what it learns from and when it
  stops; practice time, maps (its person's maps, one map, every free-for-all map or your own list; maps
  without bot routes are marked), how many of the game's bots and their skill, its training partners
  (other padawans, its older selves, your other networks) and force rules of its own.
- **Force Rules in Host Game**: each force power Off, the player's choice, or fixed at level 1, 2 or 3 for
  everyone, and Sabers Only. The server enforces them, so they hold for every player and bot. Fixed
  levels put everyone on the light side, and the force page shows the fixed powers locked; a line under
  its templates names the fixed dark-side powers, which the light side's page has no rows for.
- Your padawans and networks from 0.5.x carry over: each padawan gets a network of its own, and nothing
  is deleted.

## 0.5.2

- STOP in Players Seen now ends a practice properly. Before, a practice stopped from the game (or
  from the icon by the clock) was reported as having gone wrong, and it could take a while to stop;
  now it stops within a few seconds, Players Seen says "Stopping" at once, and then that it was
  stopped, keeping the network your AI Padawans had.
- PRACTICE also has your AI Padawans fight your other networks, the ones in NETWORKS: copies
  trained on other recordings and earlier practised networks each fight in their own way. They meet
  most often the ones they lose to. Networks marked "no better than guessing" are left out, and the
  game's own bots stay the measure of how strong they are.

## 0.5.1

- PRACTICE again carries on where the last practice ended, instead of starting over: the game's
  bots stay as strong as your AI Padawans had made them face, the extra help toward opponents a
  first practice gives is not given again, and they stay as close to the style they copied from
  players as one long practice would keep them. The new network's report counts all the practice
  it has had.

## 0.5.0

- PRACTICE in Players Seen: your AI Padawans play games of their own, against the game's own bots,
  against older versions of themselves and against one another, on servers nobody sees, and learn
  from how the games went: hits and kills count for them, being hit and dying against them. They
  keep fighting in the style they copied from players. It runs in the background for an hour by
  default (Setup, JK2BONSAI, Practice Time: 15 minutes to 4 hours). Players Seen and the icon by
  the clock show how far it is, with STOP; it goes on when you close the game, and Windows says
  when it is done. The new network then plays your AI Padawans, and NETWORKS marks it practised.
  In our tests, an hour of practice took a network from far behind the game's hardest bots to
  scoring a little more than they do.
- AI Padawans now hear other players (running, lightsabers, shots) and know where they are on the
  map, so they come looking for an opponent they cannot see. Networks trained before still play as
  they did.
- A command line with long folder paths (a game installed deep in folders) was cut short, losing
  the settings at its end.

## 0.4.2

- NETWORKS in Players Seen lists the networks training made, newest first: how often each one's
  choices were right, how many minutes of play it learned from, its size, which one is in use and
  which did no better than guessing. USE picks the one that plays your AI Padawans (from the next
  map), DELETE moves one to the Recycle Bin (never the one in use), and PRUNE removes old ones by
  your settings: keep the newest few, remove those older than a day, a week or a month, remove the
  poor ones, and prune after each training.

## 0.4.1

- Stopping AI Padawan training (STOP in Players Seen, or Stop on the icon by the clock) now keeps the
  network your AI Padawans already had. Before, a run stopped after a few seconds replaced it with a
  network that had barely learned anything.

## 0.4.0

- An eye shows whose play is being recorded for AI Padawans. In a game recorded with Record Games
  every player sees it over each player's head (bots and AI Padawans have none), to the left of the
  name when names above heads show, else alone. While Record My Play records your own play, the
  eye is over your head in third person; in first person it is at the top right of the screen.
- Players Seen says how much play is kept for training (your own games, the games you hosted,
  with their sizes) and which network is in use, with its size.
- Everything AI Padawans record and learn from is in one folder, `ai_padawan` beside the game:
  your own play (`me`), the games you host (`hosted`, whatever mod runs, where `recordings` of the
  mod's folder held them), the trained networks (`networks`) and Players Seen's `profiles.txt`.
  It is never in your documents folder, so it stays on the drive the game is installed on. The
  game moves the files earlier versions kept elsewhere into it the first time it starts. A server
  that allows only its own files (pure) now still finds its recordings and networks. The
  uninstaller asks before it deletes the folder.
- AI Padawans train from the game: TRAIN in Players Seen teaches them from everything recorded,
  in the background. The first time it asks whether to download the trainer (Python and PyTorch:
  about 150 MB to train on the processor, or about 2 GB to train much faster on an NVIDIA graphics
  card). Players Seen shows how far it is, with STOP, which keeps the best network so far. An icon
  by the clock shows it too and stays when you close the game; right-click it to stop. When it is
  done, Windows says so and the new network plays your AI Padawans from the next map. Two
  settings in Setup, JK2BONSAI: Train After Each Game (off) and Pause Training While Playing (off).
  Installing an update or uninstalling first stops a training run, keeping its best network.
- Menu themes show a setting's full help from the engine: a setting an update adds is explained
  in full in a theme without an update of the theme. Jedi Knight II's own pages keep the help on
  one line.

## 0.3.0

- AI Padawans: characters of your own that join a game you host as bots. Setup, JK2BONSAI, AI
  Padawans (the last row; `ai_padawans` in the console, which a key can be bound to) lists them.
  New makes one, starting as a copy of you. Its name, character (one of Jedi Knight II's or a
  custom character), lightsaber color and skill are set in the list with the name editor, the color
  disc and the character grid. In a game, Spawn has it join and Remove takes it out again; the
  other players see it as you made it. For now it fights as Jedi Knight II's bots do. On a server,
  `g_ai_padawans` says who may bring AI Padawans (the host by default) and
  `g_ai_padawansPerPlayer` how many each (4). Up to 16 AI Padawans.
- AI Padawans will learn from players, and your own play is kept for them from now on: on any
  server, what you saw and pressed is written to `ai_padawan/me` (Setup, JK2BONSAI, Record My Play,
  on by default), and so is the play of the people in the games you host and record. Setup,
  JK2BONSAI, Players Seen lists the players and, when a name turns up again, asks whether it is the
  same player (Same, Not the Same, Not Sure, Always for that name; Undo takes an answer back). All
  of it stays on your computer, and bots are never learned from.
- Each AI Padawan has a style: a blend of the players it learned from, a few at once, none of them
  above a third (except you, who may be all of it). The AI Padawans page says whom one fights like,
  and New Style draws another blend.
- A network can play AI Padawans in place of the bot code (`sv_ai_padawanNet <name>`, a file
  `ai_padawan/<name>.jkpn`), in the blend of each. No trained network comes with the game yet, so
  nothing changes unless you set one; those trained so far play the styles they were tested with
  almost alike, and need more play of different people to tell them apart.
- Game recordings, for servers: with `sv_gameRecord 1` every level a server runs is recorded to
  `recordings/<map>_<date>_<time>.svrec` (what every player did and wrote, not their passwords or
  addresses; the files stay on your computer), with who played in it beside it, and `gamereplay
  <name>` on a dedicated server runs one again to the same result in every frame (`gamereplay
  <name> observe` also writes what each player saw and pressed). With `sv_turbo 1` a dedicated
  server does not wait for the clock: replays, and games between bots, pass about 200 times as fast
  as they are played. Setup, JK2BONSAI, Record Games turns recording on for the games you host,
  from the next map on.
- A click that answers a question over the character grid (Yes when deleting an AI Padawan) no
  longer also picks the character under the cursor.
- A game you host from the menus now places the players' skeletons, and so their lightsabers,
  exactly as a dedicated server does (the picture's smoothing used to act on them too).
- Menu themes: a pop-up's button that is hidden no longer leaves its outline behind.
- Menus: a menu opened from a pop-up, and a pop-up opened from any menu, is drawn over the menu
  it was opened from, whatever order their files are read in. It used to be drawn behind it when
  its file was read first.

## 0.2.10

- Jedi Outcast Characters (Settings, Game; GAME OPTIONS in Jedi Knight II's own menus): with a mod
  that brings new animations, Jedi Outcast's own characters move as in Jedi Outcast (Classic, the
  default), while characters made for the mod's own skeleton keep the new animations. New gives
  Jedi Outcast's characters the new animations too. It takes effect at once, in a game too.
- Alt+Tab leaves a full-screen game again: the game minimizes when another window takes the focus
  (Alt+Tab, a click on the taskbar or on another screen) and comes back full screen. Since 0.2.7 it
  stayed over the window you switched to. Win+Shift+S (the screen snip) and the other Windows-key
  shortcuts still leave the game on screen, and the Windows key on its own still minimizes it;
  `r_minimizeOnFocusLoss 1` makes the shortcuts minimize it too (#6).

## 0.2.9

- Your settings are one set wherever you play: key bindings, your character, field of view and
  every other setting are kept in `base` and used on every server, including servers with a mod
  of their own. Before, a server's mod folder had its own settings, so what you changed there was
  missing in the main menu and after an update. The settings a mod folder kept from earlier
  versions stay in it, unused.

## 0.2.8

- Menu themes keep up with updates. The game's own pop-ups (lightsaber color, name editor, the
  profile questions, kill tracker records, playlist, Report a Bug, What's New, updates, crash
  reports and downloads) are always the game's: a theme only gives them its look, so fixes and new
  buttons in them reach every theme.
- The player page's Profile row, with New and Delete beside it, comes from the game's settings list
  like the other settings, so player settings a new version adds show up in menu themes too.
- A menu theme made for an older version of the game says so: a note at the foot of the main menu
  and a line in the console, as some new menu items may be missing from it until it is updated.
- Escape on the download information closes only it, back to the page it was opened from.

## 0.2.7

- Choose the music: Menu Music and Match Music in Settings, Audio (GAME OPTIONS in Jedi Knight II's
  own menus) play a track of Jedi Knight II's or your own instead of the menu's or the map's. Put MP3
  or WAV files in `base/music/custom/` and they are in the list; they play on pure servers too (#4).
- A music player: play or pause, previous, next, shuffle, repeat (all or one track) and a line to
  click or drag to move within a track. It is at the bottom of the main menu and the in-game menu
  and with the audio settings. Menu Music and Match Music can also play My Playlist (Edit Playlist
  ticks its tracks), all of Jedi Knight II's or all your own files. Keys for next, previous and
  pause can be bound, and in a match the name of a new track shows for a moment (#4).
- A kill tracker: with Kill Tracker on in Settings, Game (GAME OPTIONS in Jedi Knight II's own
  menus) the game keeps your kills, deaths and duels won and lost against every other player, by
  name, from one session to the next. It works on any server and with any mod; bots are left out.
  Kill Tracker Records shows the table (click a heading to sort by it) with the totals, and Reset
  All forgets them. The scores screen (Tab) shows your kills and deaths against every player
  beside their name, and this match's under the list (#8).
- Profiles: the player page (Setup, Player on the main menu, and Player in a game) has a Profile
  list with New and Delete beside it. A profile is your name, your character and your lightsaber's
  color. Whatever you change on the page belongs to the profile chosen, and choosing another puts
  on its name, character and color at once. New starts a profile as a copy of the one in use and
  asks for its name; Delete asks first. Up to 16 profiles (#7).
- A name editor: a click on the Name row opens it. Emoji are picked from a list in eight groups
  (306 of them now, up from 48), or by typing a code such as `:smile:` as before. Letters take any
  color: select them with the mouse or Shift and the arrow keys, then pick the color on a color
  disc, with red, green, blue, hue, saturation and brightness sliders, or one of Jedi Knight II's
  own. The name can be in one of three fonts. Players with this engine see the name as you made it;
  players on other engines see the nearest of Jedi Knight II's colors and the game's own font. The
  editor shows that name too, and how many of the 35 characters a name can have are used (#7).
- The lightsaber's color is chosen on the same color disc, now in Jedi Knight II's own menus too:
  click the lightsaber on the player page. Players on other engines see the nearest of the six (#7).
- A setting with many choices opens a list to pick from instead of stepping through them.
- The menu music goes on when you come back to the main menu from another page, instead of
  starting again from the beginning (#2).
- Full screen: Win+Shift+S (the screen snip) and other Windows-key shortcuts no longer minimize the
  game, and it stays on screen when another window takes the focus. The Windows key pressed on its
  own still minimizes it; `r_minimizeOnFocusLoss 1` brings back minimizing on focus loss (#6).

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
