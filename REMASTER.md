# Arcanum Remaster

This is a **modified version** of [Arcanum Community Edition](https://github.com/alexbatalov/arcanum-ce)
by Alexander Batalov, distributed under the same [Sustainable Use License](LICENSE.md).
Every change to upstream code is marked with a `REMASTER:` comment.

You must own Arcanum to play. This repository contains no game data.

## Status

**Version 1.0.0**, the first release (Windows, 32-bit): a setup that installs into the
player's own Arcanum folder and lets them choose the changes (see the README). This is a
long-term project that is still being developed: everything below works, but features may
still change, and more are planned (graphics, interface and quality of life).

## Goals

- Quality-of-life improvements and better graphics, opt-in, without changing the game's feel.
- **Full save compatibility in both directions**: saves from the original `Arcanum.exe`
  (including the Unofficial Arcanum Patch) load in the remaster, and saves from the remaster
  load in the original. The save format is never changed.
- 32-bit (x86) builds only for now: some save modules are raw struct dumps, so a 64-bit
  build would change their layout.

## Changes from upstream

- Fix: random encounter tables parsed every entry from the table's first line
  (`wmap_rnd_init`), so each table only produced its first encounter.
- Fix: random encounter trigger counts were saved into record 0 only, with the rest of the
  array left uninitialized (`wmap_rnd_save`). Saves now match the original game byte for byte.
- Fix: duplicated buttons on the bottom bar after the main menu was opened (load, Esc menu).
  `tig_window_move` moved a window but not its buttons, and only redrew hidden windows.
- Fix: `object_list_all_followers` never moved on while copying a follower's own followers
  into the list, so a party where a follower leads followers of its own would hang the game
  (sleeping, combat, AI and other callers). `object_list_team` already did it right.
- Fix: the dialogue condition `fo` (does the NPC follow the player) was inverted. As in the original
  (0x415698), `fo 0` holds for an NPC who does not follow the player and `fo 1` for one who does.
  Zeebo (Buried Secrets) spoke as if already in the party and could not be asked to join; Weldo's
  "I need you to do something..." was hidden while he followed. An NPC told to wait without ever
  having joined (possible only with the bug) joins when told to stop waiting, so such saves work.
- Zeebo can wear small armor and wield daggers. His art, the plain zombie, has no frames with armor,
  a weapon or a shield, so the engine refused all three (helmets, gloves, boots, rings and medallions
  always worked). His look does not change and he swings as if unarmed. Other sizes, other weapons and
  shields are still refused, and so is everything for other zombies (`item_critter_is_zeebo`).
- Fix: scripts set a lock state, not a bool (`object_locked_set`). As in the original, 1 locks,
  0 unlocks until the door relocks an hour later and 2 unlocks for good. The bool turned 2 into
  "lock", so the guard at Gilbert Bates' estate locked the door when he let the player in.
- Fix: scrolls and other magick items whose spell needs no target (Sense Invisible/Traps,
  Exiting and the like) did nothing when used. `item_ui_activate` called `spell_ui_apply`,
  which casts the spell last picked in the spell book, instead of `item_ui_apply` as the
  original does (checked in the original executable at 0x571AA0). Targeted scrolls were not
  affected. Resurrect on a follower with tech aptitude still fails as often as in the
  original: aptitude counts as magic resistance (Magnus, at -60, resists 60% of the time),
  and a resisted scroll is used up.
- A resisted spell is now reported. The original only played a small effect on the target,
  so a resisted spell or scroll looked like it did nothing. For every critter that resists
  (magic resistance, which includes tech aptitude, or the spell's saving throw), "<name>
  resisted the spell." goes to the message window and its history, and "Resisted" floats
  over the target when text floaters are on (`magictech_notify_resisted`, called where
  `magictech_process` hands a resisted target to `sub_45A520`).
- Faster drawing in busy scenes (combat, spell effects, coloured lights), measured with a
  sampling profiler:
  - Art cache lookups go by art id (`tig_art_id_map` in `art.c`) instead of building the
    art's file path with `snprintf` for every sprite, tile, light and animation step. That
    was ~13% of a frame in combat. Any load, eviction or flush moves the path-sorted cache
    and voids the map (`tig_art_cache_generation`).
  - `tig_video_flip` uploads only the changed part of each layer instead of both whole
    surfaces every frame (each upload allocates a GPU transfer buffer). The interface layer
    tracks its writes in `tig_video_blit`/`tig_video_fill`; the world layer gets them from
    `tig_window_invalidate_rect` (`tig_video_world_invalidate`) and is uploaded whole every
    60 frames as a safety net. Same frame rate (vsync) with ~22% less CPU while walking.
- Sharper image when the game is stretched to the screen: pixel-art scaling instead of
  linear filtering, so the bitmap fonts stay readable at non-integer factors (e.g. 1.5x).
- Interface scaling: the world and the interface are drawn on separate layers, each stretched
  to the screen from its own resolution. The configured resolution (e.g. 1280x720) is the
  world view; the interface is magnified on screen by `UiScale` from `remaster.ini`
  (default 1.3; `auto` fills the screen height with the 800x600 layout; `off` disables it).
  The file is created with comments on first start. `-uiscale:<number|auto|off>` overrides
  it for one run. F12 screenshots contain both layers.
- Smooth upscaling: the world and interface layers are stretched to the screen by a
  Lanczos-2 shader with anti-ringing (`remaster/shaders/upscale.frag.hlsl`) on SDL's GPU
  renderer (Direct3D 12). It only resamples the original pixels: cleaner edges, no invented
  detail. `Filter = smooth|sharp` in `remaster.ini` (`-filter:` overrides). If the GPU
  renderer is unavailable the game falls back to the sharp filter. F12 then saves the final
  picture as shown. Rebuild the shader header with `remaster/shaders/build-shaders.ps1`.
- World sharpening: after stretching, the world is sharpened with the contrast-adaptive
  RCAS pass of AMD FSR 1 (MIT license), which restores detail lost to stretching without
  halos. `Sharpen = 0..1` in `remaster.ini` (default 0.6, 0 = off; `-sharpen:` overrides).
  The interface is not sharpened.
- HD interface (`UiHD = on` in `remaster.ini`, `-uihd:on|off`): interface windows are drawn
  into buffers twice their size. Art blitted plainly into them is taken from
  `hd\<art path>_f<frame>.bmp` when present (32-bit with alpha, exactly 2x), otherwise the
  original is doubled. `remaster/tools/Build-HdInterface.ps1` builds those files from your
  own game data with Real-ESRGAN. The result is derived from the game's artwork: keep it
  local, never publish it. Interface text is drawn sharply at the HD size from the game's
  own bitmap fonts (each glyph enlarged with Catmull-Rom and re-sharpened), so letters keep
  their shape without enlarged pixels.
- Larger dialogue text: the dialogue options and the speech above characters are drawn
  `TextScale` times larger (`remaster.ini`, default 1.5, 1 = original), sharply from the
  game's own fonts. Clicking and highlighting the options follow the larger box.
- Smooth camera zoom in/out (`CameraZoom = on|off` in `remaster.ini`, default `on`;
  `-camerazoom:on|off` and `-zoom:<0.65..2.0>` CLI overrides): scrolling the mouse wheel over
  the isometric world viewport smoothly zooms in (up to 2x) and out (down to ~0.67x, i.e. 1.5x
  wider world view with zero black borders) with exponential damping in a single GPU pass and
  exact mouse picking at every zoom level. Crossing near 1.0x soft-snaps back to native framing.
  Dialogue options (`tc.c`) and overhead speech bubbles (`tb.c`) render on crisp interface-layer
  overlay windows so text stays sharp, properly clamped on screen, and clickable at every zoom
  level. The camera's map-edge test (`location_origin_scroll`, `location.c`) checks the visible
  (zoomed) part of the larger world buffer, falling back to the 1.0x view, so the camera still
  reaches the player on small maps (whole buffer bigger than the map; e.g. the Dusty Dunes map
  drew only sand).
- Developer switch `-autoshot:<seconds>` saves the final picture to `autoshot.bmp`.
- Item tooltip: resting the cursor on an item in the inventory, loot or barter screen shows
  everything it does, computed live from the item (so unique, random and enchanted items are
  always right). Thin divider lines split it into sections: tier and school, what the item
  does, crafting/condition/weight/complexity, the comparison, and the value:
  - weapons: damage by kind (normal, fire, electrical, poison, fatigue), to-hit, speed,
    range, ammunition, strength needed (red when too weak), critical hit/miss bonuses;
  - armor: armor class, resistances, prowling, unarmed damage of gauntlets;
  - potions and other usable items: what using them does, read from their own use script
    (healing, fatigue, poison, effects such as "Strength +2", permanent stat changes,
    spells); magickal items also list what they do while worn, once identified;
  - drugs and other food without a use script (most tech drugs): what their magictech
    does, read from `Rules\SpellList.mes` (healing, fatigue, poison, stat and skill changes,
    healing over time such as "Then heals 1 hit point every 32 s, 24 times") and how long it
    lasts for you: elixirs last longer the lower your Constitution. Pure ingredients such as
    Famous Blood Pills say "No effect when used";
  - scrolls: the spell; ammunition: kind and quantity; tools: skill bonus and uses left;
  - schematic components: "Crafting: <disciplines>" from the game's schematics;
  - condition, weight and magickal or technological complexity;
  - a comparison with the item equipped in the same slot (better in green, worse in red) and
    the value. Magick bonuses of unidentified items stay hidden ("Unidentified").
  - every number is what the game applies to your character: magickal parts are scaled by
    your magick aptitude and shown separately (e.g. "Armor class 25 (15 +10)"), technological
    items include their penalties for magick users, and weapons and armor show the magick
    power available to you (or the critical failure chance of tech items).
- Item rarity: weapons and armor (body armor, robes, shields, helmets, gloves, boots,
  rings, amulets) are ranked common, rare, epic, legendary or divine in `rarity.ini`
  (copied from `remaster/data/rarity.ini`, keyed by description number). Names show in the
  tier color (rare green, epic purple, legendary gold, divine orange; common keeps the
  original colors) and the tooltip starts with the tier. Divine names shimmer (a bright
  band sweeps across them). Magick items reveal their tier once identified. Nothing is
  saved.
- Weapons and armor show their aptitude, Magick (blue), Tech (brass) or Neutral (gray),
  next to the name and in the tooltip, since the tier color replaces the original blue
  magick name. See `remaster/docs/ITEM_RARITY.md` for how every item was classified.
- Quest items: the tooltip says "Quest item" (light blue) for items the game's quests check
  for, hand over or take away. The list (`questitems.ini`, copied from
  `remaster/data/questitems.ini`) is generated from the game's own dialogue and script files
  by `remaster/tools/Find-QuestItems.ps1`: every item name (OBJ_F_NAME) used by a dialogue
  `in`/`ni` test or a script "has item named", "transfer item" or "destroy item named",
  except the shared names of ordinary items (round hundreds).
- Divine items are priceless: the tooltip shows "Value: Priceless" and merchants neither
  buy nor sell them (the barter screen refuses the trade). This is engine logic, so item
  data and saves are unchanged.
- Divine weapons and armor are indestructible (`rarity_is_indestructible`, identified or
  not): they take no hit point damage (`object_hp_damage_set` stores 0,
  `object_hp_damage_get` reads 0, so damage held by an old save is ignored), weapons do not
  wear in melee, nothing can break them (`object_bust`), and they are spared by the critical
  results that damage armor or damage, destroy or explode a weapon (for weapons the same check
  as `OF_INVULNERABLE` in `combat.c`). Their condition is always full, so they add no
  critical miss chance, keep their full price and need no repair. The tooltip and the item
  panel show "Indestructible" instead of the hit points.
- Dev switch `ARCANUM_DEV_TAKE=<description>` (remaster_vtdump.c) moves every item with that
  description on the save's map into the player's inventory, as picking it up would, so the
  item leaves its place in the world. It runs before `ARCANUM_DEV_TELEPORT`: teleport to the
  item's map and quick save, then load that save with TAKE and a teleport back.
  `ARCANUM_DEV_PUT=<description>,<x>,<y>` is the reverse: it moves the player's item into
  the container or NPC at x,y (used to put the Iron Clan Armor back in its chest in Iron
  Clan HQ, 5064 at 80,118, after it was lowered from divine to legendary).
- Forgiving item drop: a dragged item goes where its picture is (rounded to the nearest cells)
  or to the nearest free spot around it, instead of only the cell under the cursor tip.
  Paperdoll and hotkey slots work as before.
- Swap on drop: dropping an item over other items puts it there and moves them to where it
  came from (same arrangement) or the nearest free spot. Works within one inventory and, in
  the exchange window, between the player and a follower, both in the grids and on the
  follower's equipment slots (`inven_ui_drag_swap_owners`). An item of the same size under the
  cursor is swapped even if the two pictures are not quite aligned. Nothing moves when one side
  has no room or cannot carry the result, for gold, ammunition, keys and items that cannot be
  given away, or in multiplayer. Barter with merchants and theft are unchanged. A follower may
  put on what they were given right away, as with any item handed to them.
- Tab toggles permanent highlighting of interactive objects (Left Alt still highlights while
  held).
- Logbook: entry dates are drawn bold in dark red ink, so entries are easy to tell apart.
- Mouse wheel turns logbook pages and scrolls the message history on the bottom bar.
- Town map labels: while you walk through a town, the shops and services you pass (merchants
  by the goods they stock: store, smith, gunsmith, herbalist, magick, tailor, inventor, junk
  dealer, trader, gypsy, black market; innkeepers and healers by name) are labelled on that
  town's map, only on its explored parts. They are remembered in `townmarks.ini` next to the
  game (not in saves; safe to delete). Options > "Town Map Labels" turns them off.
- Smooth town & world map zoom and drag-panning (`wmap_ui.c`):
  - Scrolling the mouse wheel over the town map or world map zooms smoothly and continuously
    under the cursor, from native 1.0x all the way out to fit the entire map (e.g. full Tarant
    or full continent), with exponential damping.
  - Tiles are pre-baked in the background as soon as the map opens into a persistent 4-level
    mipmapped RGBA canvas (with cached per-tile BMP checks in `townmap.c` and preserved
    fully-explored tiles across map open/close) and resampled atomically with 16.16 fixed-point
    SWAR bilinear filtering at 60 Hz, eliminating black lines, tile seams, and zoom stutter.
  - Dragging with the left mouse button (4+ px) or middle mouse button pans both the town map
    and the world map smoothly, while normal short clicks still place/edit waypoints, notes, and
    teleport destinations as before.
  - Walking by the town map (`town_route.c`): the way is searched across the whole town, also
    out of and into houses, instead of by the engine's search (32 tiles at most; without a path
    it walks straight on and stops at the first obstacle). Sectors are read once into bit masks
    and an A* runs on them; closed doors, windows, spotted traps and fires cost extra, so they
    are used only when the way round is long. A click on a spot that cannot be reached ends the
    route at the nearest reachable tile. The map shows the real way as a red dashed line.
  - While walking, the character goes round people, asks followers to step aside, and searches
    again when a step turns out to be closed. It gives up ("The way is blocked.") only after 20
    seconds without progress. A conversation (a beggar, for example) pauses the walk, which goes
    on afterwards; combat, another order or WASD ends it. The debug log has `TownRoute:` lines.
    Multiplayer keeps the original path check.
- Interface theme: Options > Video > Interface: Light (original) or Dark. Dark recolors the
  interface art as it is loaded (`art.c` `tig_art_interface_dark_set`): the browns of wood,
  leather and parchment become dark greys; bright brass, the health and fatigue bars, icons and
  buttons keep their colors. HD interface art is recolored the same way. Items, portraits and the
  world are not touched. Stored in `arcanum.cfg` as `interface theme` (0 light, 1 dark).
- WASD movement (`ui/wasd_move.c`): holding W, A, S or D walks the character up, left, down
  or right on screen; two keys give the diagonals. Shift runs, or with Always Run on, walks; it switches the walk going between walking and running on the go (the run flag and the walk frame are swapped, as the engine does when a walk is told to run), with no stop. The first
  press starts an ordinary walk; after that the steps still ahead in its path are rewritten
  every frame to follow the keys (4 steps ahead), without stopping, re-pathing or turning on
  the spot. A new direction turns the character at once, in the middle of its step: the step
  being walked becomes a step from the tile it is over now, the walk frame keeps going facing
  the new way, and the sideways part of its offset is eased away over a few frames (no jump).
  On a tile with a trap or a slippery floor the step is finished first, so those still trigger;
  floating characters also finish the step. A blocked direction slides along the
  obstacle, always to the same side: half a turn aside first, a quarter turn if that is closed
  too (pushing into a corner or a blob of scenery). Tiles with passers-by count as blocked, since
  walking into them makes the engine wait a second. The character's own followers do not: the
  ones on the next few tiles of the way are asked to step aside (`anim_goal_please_move`, a few
  times a second), so a party crowding round the character no longer boxes it in. If a walk
  still waits more than 250 ms, or cannot be started for that long, followers count as blocked
  for 1.5 s and the character goes round them. Letting go stops on the tile the current step ends on. The view glides after the character on a critically damped spring (about 0.28 s to catch up, sub-pixel steps carried over; `scroll_view_by`), with a dead zone: it stays put while the character is within 64 px sideways and 32 px up or down of the middle of the screen, and when the keys are let go it does not re-centre.
  In turn-based combat, on the character's turn, each press is one step to the next tile the
  keys point to: an ordinary walk the engine charges action points for, like a click on that
  tile (`combat_check_move_to` is asked first, so with too few points nothing happens). Holding
  the keys takes the next step when the last is done, until the points run out. Followers count
  as blocked there (they act only on their own turn). Not in dialogs, the world map or while
  typing, nor with Ctrl or Alt held. While it is on, the W (world
  map), A (repeat hotkey) and S (sleep) shortcuts move to G (globe), Q (next to A) and Z (zzz)
  (`intgame.c`, `hotkey_ui.c`; matched by the key's letter, like the originals). With it off
  the original keys work as before and G, Q and Z do nothing.
  Options > Video > "WASD Movement" (on by default; `wasd movement` in `arcanum.cfg`).
- Options > Video: the remaster's own controls are titled in code (slot 205 of `options_ui.mes`,
  used by "Town Map Labels", still says "Dynamic Shadows").
- Sense Hidden (the spell or its scroll) now reveals the traps and trapped doors and chests
  around the character, as its description says. The original engine only spotted a trap
  while the flag was on when the character was about to step onto it or used the trapped
  object, so after reading the scroll nothing showed up. While the local player has
  `OSF_DETECTING_TRAPS`, the Trap module's new ping (`trap_ping`, twice a second) goes over
  the traps, doors, chests and scenery on screen around the player and calls
  `trap_attempt_spot`, which succeeds without a roll while the flag is on. It marks them with
  the original `OF_TRAP_SPOTTED` flag (drawn, eye candy, "You have spotted a trap!", avoided
  by path-finding), so saves are unchanged.
- Test mode `-roundtrip:<dst slot>:<save>`: loads a save, writes it back and exits.
- Developer switch `-autoload:<save>` (must be last): loads a save straight from the main menu.

## Release and setup (`remaster/installer`)

- `Build-Installer.ps1 -Version <x.y.z> -Exe <arcanum-ce.exe>` makes
  `ArcanumRemaster-<version>-Setup.exe` (Inno Setup 6, `ArcanumRemaster.iss`) and a zip with the
  bare game, in `out\installer`. The exe must be a 32-bit release build from a clean tree.
- The setup installs into the player's Arcanum folder, which it finds through Steam (app
  500810) or GOG, or the player picks (it must hold `arcanum1.dat` and `modules`). Components:
  the game (always), restored content, item rarity (`rarity.ini`), quest item markers
  (`questitems.ini`). Pages for the interface size and options write `remaster.ini`, starting
  from the player's own values; the previous file is kept as `remaster.ini.bak`. A component
  left out on a later run takes its file away.
- Restored content: the setup copies the module tools to `remaster-setup\` and runs
  `Install-Modules.ps1`, which calls `Build-ModulesMod.ps1 -Install` on the player's own module
  archives (log in `remaster-setup\build-modules.log`) and then deletes the intermediate files.
  Checked on a copy of the game folder: the archive came out byte for byte the same as one
  built by hand, and a save in Dusty Dunes loads. Nothing from the game data is in the setup.
- The uninstaller takes away the game, the data lists, `Arcanum.PATCH5` and `remaster-setup\`,
  and keeps `remaster.ini`, `townmarks.ini` and the saves.
- `Build-ModulesMod.ps1 -Install` refuses only while a program from the game folder runs (it
  used to match any process named `arcanum*`, the setup's included).

## Developer tools (`remaster/tools`)

- `Capture-ArcanumScreen.ps1` starts the game windowed, optionally loads a save and presses
  keys, and saves a screenshot of the game window only. `-Hold "W+D:1500"` holds keys;
  `-Hold "D:500;S+D:500"` holds segments back to back with a screenshot after each.
  `-debuglog` (in `-ExtraArgs`) writes the engine's debug log to `debug.log`.
- `Get-ArcanumDatEntries.ps1` lists or extracts files from `.dat` archives.
- `ConvertFrom-ArcanumArt.ps1` renders a frame of an `.ART` file to PNG.

## Vormantown integration (work in progress)

Goal: bring the Vormantown extra module into the single-player campaign as an optional
side area, reached by ship from the Tarant docks, with saves staying compatible both ways. The
module's map, scripts and dialogues are converted to Arcanum numbering by two tools. Nothing
from the game data is in this repository: the tools read the user's own `Vormantown.dat`.

Renumbering (only what would collide with Arcanum; everything else keeps its number):

| What | Vormantown | Arcanum mod | Where |
| --- | --- | --- | --- |
| Map | 5001 `multiplayer-map` | 5081 `vormantown` | `maplist.mes`, script teleports |
| Quests | 1000-1005 | 1900-1905 | `gamequest.mes`, quest logs, dialogue `qu`/`qa`/`qb`, script quest checks |
| Names and descriptions | 30000-30039 | 31800-31839 | `gamedesc.mes`, objects |
| Keys | 2-3 | 69-70 | `gamekey.mes`, objects |
| Book text | 1000-1021 | 1700-1721 | `gamebook.mes`, objects |
| Town maps | 1-11 | 145-155 | `townmap.mes`, sectors |

Kept: scripts and dialogues 1-46 (Arcanum's start at 1000), global flags 1-12, PC flags
10-39, factions 19-21 ("Monsters Set" in both), sound and light schemes (same lists). The
map has no monster generators, tile scripts or sector scripts. Scripts 997-999 (the module's
end slides, death and credits) are left out. Quests 2 and 3, tested by a few Vormantown
lines, are no quests at all (Arcanum's are 1000-1999), so those tests keep their original
result.

- `-vtdump:<map dir>` with `-mod:<module>` last on the command line
  (`src/game/remaster_vtdump.c`): reads every object (`*.mob`) and sector (`*.sec`) of a map
  in editor form with the engine's own readers and writes `vtdump.tsv` and
  `vtdump_sectors.tsv`: descriptions, keys, scripts, written text, generators, factions,
  teleports, townmap, sounds. A `*` marks a value the object sets itself (differs from its
  prototype). The script array is sparse (indexed by attachment point), so it is read by
  index, not by length.
- `-vtconvert:<src map dir>:<dst map dir>` with `-mod:<module>` last: the same reading, the
  object and sector numbers above moved, written to `.\vtconvert\maps\<dst map dir>`.
  Objects are written back with `obj_write` in the id form they were read in; the part of a
  sector file before its objects is copied byte for byte (only the townmap number is
  patched). Only values an object sets itself are moved, since a value inherited from an
  Arcanum prototype already means the same thing in Arcanum. Checked by dumping the
  converted map again: identical to the original dump with the renumbering applied (15,333
  objects, 78 sectors). The game packs loose `.mob` files into its mobile file the first
  time it opens the map (`map.c`), so the converted folder can be shipped as is.
- `remaster/tools/vormantown/Convert-VormantownData.ps1 -GameDir <game> -OutDir <dir>`:
  scripts (teleports to 5001, quest checks), dialogues (`qu`, `qa`, `qb` in the condition
  and action fields only) and message files (Arcanum's file with the Vormantown entries
  appended, so it fails if a target number is taken). Town map images unpack to about 7 GB
  of bitmaps, so they are written only with `-IncludeTownmaps`; the packed mod keeps them
  compressed (below).
- `remaster/tools/vormantown/Pack-VormantownMod.ps1 -GameDir <game> -ConvertedDir <converter
  out> -MapDir <vtconvert\maps\vormantown> -Out <...\Arcanum.PATCH5>`: one archive in the
  game's DAT format with everything the mod adds or changes: the converter's files, the
  converted map under `maps\vormantown`, and the town map images copied still compressed
  from `Vormantown.dat` (17 MB, 10,361 files). It is installed as `modules\Arcanum.PATCH<n>`;
  the original archives stay untouched. The engine adds `Arcanum.dat`, then `PATCH0` to
  `PATCH9` (a later one wins), then the loose `modules\Arcanum` folder. The mod's changed
  Arcanum files (message files with Vormantown entries appended) come from `Arcanum.dat`,
  `PATCH0` and `PATCH1`, so the archive must sit above those; the tool stops if a higher
  patch (UAP's `PATCH9`) holds one of its files. Entries are sorted by lower-case name (the
  engine finds them with a binary search) and every folder has an entry, so file searches
  such as `*.mob` work. The tool reads the archive back and compares every file with its
  source. Checked in the game with the loose files removed: Vormantown, its town map, the
  ending slides and the Tarant captain's question all load from the archive.

Way in and way out (also done by `Convert-VormantownData.ps1`):

- In: Arcanum's ship captain (script and dialogue 1749) gets a question about Vormantown after
  his greeting's exit, so in a crowded greeting (the game shows at most 5 options) it is the
  new question that drops out, never the exit. Lines 27 on move up by 10 to make room, with
  every response, `fl` action and script dialog line that points to them. The question runs
  a new script line, `IF (attachee) within 50 tiles of 62183,65730 THEN dialog 29 ELSE
  dialog 34`: at the Tarant docks the captain names the fare (200 coin) and the voyage is a
  copy of his own Tarant voyage with the destination changed to 5081 at 1916,134; at any other
  port he sends the player to Tarant. His local flags can't tell the ports apart: `SAT_DIALOG`
  writes the script's counters over its local flags (original engine behaviour, kept), and in
  real saves the Tarant captain reads as the Caladon one (flag 4, not flag 21).
- Out: the elven ship captain on the Vormantown pier (script and dialogue 20) offers "passage
  back to Tarant" on the Tarant packet for 200 coin: a copy of the Tarant voyage, unchanged.
- Repaired Vormantown dialogue lines that pointed to missing lines (Qinar 99, Veryk 131-132,
  Priscilla 225-226 and her `jo` line).
- Checked in the game: Tarant docks → captain → Vormantown (map 82 in the save) → elven
  captain → Tarant docks; names show, fares are taken, a save made in Vormantown loads and
  passes the save test.
- Developer switch: `ARCANUM_DEV_TELEPORT=<map>,<x>,<y>` (environment variable, map as in
  `maplist.mes`) puts the player there right after `-autoload:` (`remaster_dev_after_autoload`).
  Followers come along, as with any teleport (except those told to wait).
- Developer switch: `ARCANUM_DEV_SCRIPT=<script>` runs line 0 of that script right after
  `-autoload:`, with the player as triggerer and attachee, and logs the result. `<script>:<line>`
  starts at that line.
- Developer switch: `ARCANUM_DEV_USE=<x>,<y>` has the player use whatever has a use script on
  that tile of the current map (`object_script_execute`, as a click would) and logs it.
- Developer switch: `ARCANUM_DEV_CLEAR=list` logs every NPC in memory on the current map
  (name, place, level, faction, flags); `ARCANUM_DEV_CLEAR=kill` kills those that attack the
  player on sight (`ONF_KOS` of another faction, or the player on their shitlist), with the
  player as the killer through `combat_dmg`, so death scripts, experience, alignment and the
  logbook work as after a fight. Followers and peaceful NPCs are left alone. Only NPCs in
  memory count (a far sector's own NPCs load with it).
- Developer switch: `ARCANUM_DEV_CAST=<spell>` casts that spell (spell number, e.g. 8 for Sense
  Hidden) on the player once the game has started after `-autoload:`
  (`remaster_dev_before_main_loop`), free and as a scroll would: the player is the caster but
  not the source, so the spell's minimum Intelligence and Willpower do not apply.
- Developer switch: `ARCANUM_DEV_TALK=<x>,<y>` has the player talk to the NPC with a dialog
  script nearest to that tile (within 20 tiles), as a click on them would (their `SAP_DIALOG`
  script from line 0); `<x>,<y>@<x2>,<y2>` first moves that NPC to x2,y2.
  `ARCANUM_DEV_TALK=#<script>` picks instead the NPC with that dialog script nearest to the
  player (within 60 tiles), for NPCs that wander.
  `ARCANUM_DEV_TALK_PICK=<pick>[;<pick>...]` then picks those options one after the other, each
  by number (1-based) or by the start of its text (`dialog_ui_dev_pick`), and logs the options,
  each choice and the reply: dialog options take only mouse
  clicks, and clicks posted to the game window are ignored.
- Developer switch: `ARCANUM_DEV_WALK=<x>,<y>[;<x>,<y>...]` walks the player to those places in
  turn, as a town map route would. `ARCANUM_DEV_TRADE=<n>` opens the exchange window with the
  player's n-th follower.
- Developer switch: `ARCANUM_DEV_USE_ITEM=<name>[@<x>,<y>]` has the player use the first
  inventory item whose name starts with `<name>`, as a right-click would (`item_ui_dev_use`),
  then, with a tile, applies the targeting cursor to the critter (alive or dead) nearest to it.
  `!` after the tile first moves that critter next to the player, `#` first kills it (to test
  Resurrect). Without the item, it logs the inventory.
- The captain's refusal checked in the game this way: the Tarant captain moved to the Ashbury
  docks answers the Vormantown question with "I don't sail there from this port. Ships for
  Vormantown leave from the Tarant docks.", "Then let us speak of something else" goes back to
  his greeting, and the greeting's exit still closes the dialog; at the Tarant docks he names
  the 200 coin fare. The other three captains with his script (Ashbury, 70094,92129 and
  102690,116929 on the world map, all with NPC generator data) were not in memory in the
  save used, so they could not be asked; why was not looked into.
- Zone exits checked in the game this way, from a save made in Vormantown: the 17 exits
  without conditions (town, mansion, laboratory, sewers, elf island, tree-top, final chamber,
  dwarf island, dwarf levels 1-3) each land on their target tile; the two boats (quests
  1902/1903 not taken) and the mansion basement (no key 4424, flag 11 unset) keep the player
  where they are, as they should.
- With their conditions met, checked the same way from a copy of that save: the quests taken
  in real dialog through `ARCANUM_DEV_TALK`/`_PICK` (Shackleford 1901, Qin'ar 1902, Veryk
  1903, each "Done."), the elven boat lands on 1976,421 and the dwarven boat on 1876,805;
  with Shackleford's key (his script line 8, `SAT_CREATE_ITEM 12062`, which his dialog runs
  late in the story) the trap door takes the player down to 1651,73, and without it the
  player stays put.

Ending: in the module, Oren Vorman's death (script 46) queued three slides and ended the game
(`SAT_END_GAME_AND_PLAY_SLIDES`). In the campaign the slides play and the game goes on:

- New script action `SAT_REMASTER_PLAY_SLIDES` (1000, after the last original action, so no
  original script can contain it). It asks the interface (`ui_play_slides`, a new callback at
  the end of `UiCallbacks`) to show the queued slides; the bottom bar schedules
  `ANIM_UI_EVENT_TYPE_REMASTER_SLIDES` 50 ms later, so the slideshow runs after the script and
  the dialogue that triggered it are done. The event waits while the main menu is open. Anim UI
  events are not saved, so a new event type leaves the save format alone.
- `slide_ui_play_queued`: the slideshow of `slide_ui_start` (fade, slide image, voice, at least
  3 seconds a slide, a key or click skips one, Esc all) without its script and without ending the game. A black
  window under the 800x600 slides covers the map on larger screens. The map's sound schemes
  stop while the slides play and come back after (`gsound_schemes_pause`/`_resume`).
- The converter rebuilds script 46 as QUEUE_SLIDE 100, 101, 102, PLAY_SLIDES, RETURN_AND_SKIP
  (it checks that the original is the module's 2-line ending first), appends slides 100-102
  to Arcanum's `rules\slide.mes` (Arcanum's own are 0-55) and copies the three Vormantown
  images as `slide\vt_*.bmp`: Arcanum has its own `batescastle.bmp`. The voice file
  `10second.mp3` is Arcanum's.
- Script 46 also sets global flag 62 (Oren is dead), at its line 4, so
  `ARCANUM_DEV_SCRIPT=46:4` sets it alone in a save where Oren died before this change.

Aftermath: the module ended with Oren, so nobody had a word for afterwards, and
Shackleford kept floating his line from before the basement ("I hope you find out what is
going on..."). Now (`Convert-VormantownData.ps1`, "Aftermath"):

- Shackleford's script line 4 (that float) becomes IF flag 62 THEN GOTO 10 ELSE the float;
  new line 10 opens dialogue 530 with flag 63 and 500 without; line 11 returns. Lines 0-9
  keep their numbers (the dialogue runs line 8, the key).
- Dialogue 500-522: he asks what happened, mourns Vorman, and as executor of the estate
  pays 2000 gold (`$$2000`, flag 63, once). Dialogue 530-532: a short greeting after that.
- Global flags 62-63 are new (the modules after Vormantown took 21-61); saves hold 3200.
- Checked in the game: a save with Oren dead (flag set with the dev switch) → the talk, gold
  18370 → 20370; the quick save after it → the greeting, no second payment. Only the three
  files changed in the archive. The save test passes for all 12 saves against a reference made
  with the previous archive.

Enemy scaling (`src/game/remaster_vormantown.c`): Vormantown was made as a module of its own,
and the player may come at any level. Every living enemy below the player's level is raised to
it (since changed: see "Module level" below): when the player arrives on the map
(`teleport_process`), on a level gained there (`level_recalc`), and as each sector loads (`sector_load_game`), since enemies kept in sector
files are in memory only with their sector (on arrival: 201 from the map's mobile objects,
33 from two sectors). An enemy is an NPC that attacks on sight or is a monster, undead, demon
or machine and follows nobody. It gets the level itself (hit points with it), +1 strength
per 4 levels, +1 dexterity per 6 and +1 point of melee, dodge, bow and throwing per 3, where
the key stat allows it. Checked with a level 11 character: 234 enemies raised, e.g. level 3 to
11 with strength 3 to 5 and hit points 20 to 40. Nothing happens in a network game or on other
maps. The changes are ordinary object fields, kept in the save like any other.

Priscilla Penn: the original data already lets the player hire her for 100 coin (dialogue line
90, script line 14). Nothing changed.

Still to do: a full playthrough with the save test.

## Dusty Dunes integration

The Dusty Dunes module (a small town, a swamp and a well, made for a new level 1 character) is
in the campaign too, next to Vormantown, in the same patch archive. Saves still load both ways:
nothing new is stored in a save, only more of the same (a map, quests, flags, a blessing).

Renumbering (after Vormantown's):

| What | Dusty Dunes | Arcanum mod | Where |
| --- | --- | --- | --- |
| Map | 5001 `Dusty Dunes` | 5082 `dusty dunes` | `maplist.mes`, script teleports |
| Scripts and dialogues | 1-49 | 101-149 | file names, object, tile and timed script calls |
| Global flags | 1-11 | 21-31 (32 new) | scripts (flag numbers and flag operands), dialogue `gf` |
| Quests | 1001-1004 | 1911-1914 | `gamequest.mes`, quest logs, dialogue `qu`/`qa`/`qb`, script quest checks |
| Descriptions | 30000-30044, 31170-31171 | 31840-31884, 31885-31886 | `gamedesc.mes`, objects |
| Note | 1010 | 1910 | `gamenote.mes`, Franklin Payne's receipt |
| Blessing | 51 (510-512) | 68 (680-682) | `gamebless.mes`, script; effect 1 `cn +1` added to `gameeffect.mes` |
| Town maps | 1-3 | 156-158 | `townmap.mes`, sectors |
| Slide | - | 103 | `slide.mes`, the module's credits |

Kept: AI packet 101 (added to Arcanum's `gameai.mes`, which has only 100), faction 150,
written items that use Arcanum's newspapers and schematic, sound and light schemes. Left out:
quest 1000 (the module template's placeholder), scripts 997-999 and 1000, the unused maps
`map1` and `shopmap`.

- `-vtconvert:<src map dir>:<dst map dir>:<remap file>`: the map converter now takes its rules
  from a file (`remaster/tools/modules/dustydunes.remap`; without one, Vormantown's built-in
  rules apply and its output is byte for byte what it was). Rule kinds: `desc`, `key`,
  `written` (optionally of one written subtype), `townmap`, `script`, `ai`, `map`. Script
  numbers are also moved in tile scripts and sector scripts, which sit in the copied part of
  a sector file. The game opens a map by its `maplist.mes` name, so the archive stores the
  map as `maps\dusty dunes`.
- `remaster/tools/modules/Convert-DustyDunesData.ps1`: scripts, dialogues and message files,
  added to what the Vormantown converter wrote (run it after that one, into the same folder).
  Shared helpers are in `ModuleLib.ps1`: script numbers by opcode (taken from the engine's
  enums in `script.h`), dialogue codes, message merges.
- `remaster/tools/modules/Build-ModulesMod.ps1 -GameDir <game> -WorkDir <dir> [-Install]`:
  runs both data converters, the map converter for both maps and the packer
  (`Pack-VormantownMod.ps1`, which now takes several maps and town map modules) from scratch.
  21 MB, 12,441 files.
- Way in: the ship captain's "far ports" question (added for Vormantown) now names both towns;
  the fare line offers Vormantown and Dusty Dunes (200 coin each), landing at the module's
  start (21,19). His lines from 34 on move up by 10 again, with the script's dialog lines.
- Way out: Willard, the gnome wizard at the swamp road (script 102, who teleports the player
  to the swamp), offers to teleport the player to the Tarant docks for 200 coin.
- Ending: script 135 (called 3 seconds after the last quest) showed "The End" and ended the
  game. Now it shows the module's credits (slide 103) once (flag 32) and the game goes on. The
  module's `credits.bmp` has a 255-colour palette, which the game's BMP loader does not show;
  the converter writes it with 256.
- Repaired: Franklin Payne, taking the supplies, set quest 1000 (the template's placeholder) to
  "achieved" instead of 1001: in the campaign 1000 is one of Arcanum's quests, so it is 1911
  now. The swamp blessing script added blessing 510, the message number, instead of 51: in the
  module it found no blessing and gave no effect; in Arcanum it would have given effect 0
  (strength +6, beauty and intelligence -6, age +20).
- Repaired: Stanford's errand (quest 1913, talk to Laela for him) could not be finished. His
  "I talked to her" option wanted the quest completed, which nothing set, so he told his story
  again forever. Laela admitting her love for Payne (line 73, after the newspapers in her chest)
  now marks it achieved (it set flag 25, which the swamp sapling uses as well), and Stanford
  hearing it completes it. He then asks to come along to find Payne.
- Repaired: the errand's end, Stanford meeting Laela in her shop with Payne, was written
  (script 36, now 136, and the three dialogues) but never attached to anything. Laela's
  dialogue script (130) now runs a copy of it first: with Stanford and Payne both following,
  talking to her plays the scene (Stanford stays with her, flag 31); otherwise she talks as
  before.
- Repaired: after the delivery Payne, met again outside the party, greeted the player as a
  stranger and said he was still waiting for his supplies. With flag 24 (delivered) his greeting
  now goes to his unused "Imagine seeing you again!" line, which offers to join, with a goodbye.
- Enemy scaling (`remaster_vormantown.c`) covers the Dusty Dunes map as well (a list of map
  names): on arrival in the swamp with a level 11 character, 75 enemies raised to 11.
- Checked in the game: Tarant docks → captain → Dusty Dunes (fare taken, followers along);
  Willard → Tarant docks; the shopkeeper's job (quest 1911, 1000 coin, then "I haven't found
  Frank yet"); blessing 68 ("You received the blessing of the Swamp Spirit."); the credits
  slide plays once and the game goes on; the converted map dumps with every number in its
  new range. Stanford's errand from start to end: Stanford → Laela (newspapers) → Stanford
  joins → the job → Payne joins → talking to Laela plays the whole scene, Stanford stays with
  her; Payne, dismissed, greets the player as a friend.

## Time integration

The Time module (a fishing town by old ruins, with a portal to its past and its future) is the
third module in the campaign, in the same patch archive. As with the other two, a save holds
nothing new, only more of the same (maps, quests, flags), so saves load both ways.

Renumbering (after Dusty Dunes'):

| What | Time | Arcanum mod | Where |
| --- | --- | --- | --- |
| Maps | 5001-5003 `present`, `past`, `future` | 5083-5085 `time present`, `time past`, `time future` | `maplist.mes`, script teleports |
| Scripts and dialogues | 1-50 | 151-200 | file names, object, tile and timed script calls |
| Global flags | 1-11 | 33-43 (44 new) | scripts, dialogue `gf` |
| Quests | 1001-1004 | 1921-1924 | `gamequest.mes`, quest logs, dialogue `qu`/`qa`/`qb`, script quest checks |
| Descriptions | 30000-30035 | 31887-31922 | `gamedesc.mes`, objects |
| Note | 1010 | 1920 | `gamenote.mes` |
| Books | 1000-1001 | 1730-1731 | `gamebook.mes`, `SAT_WRITTEN_UI_START_BOOK` |
| Object names | 4201, 6401, 6721-6722 | 20001, 20002, 20003-20004 | objects, script name checks, dialogue `pa` |
| NPC generators | 1-2 | 201-202 | NPC generator data, script generator actions |
| AI packet | 101 | 102 | `gameai.mes`, objects |
| Lighting schemes | 3-4 | 11-12 `Time Outside Dungeon`, `Time Ruins` | `Lighting Schemes.mes`, `rules\Time *.mes`, sectors |
| Town maps | 1-17 | 159-175 `Time <name>` | `townmap.mes`, sectors, `townmap\Time <name>\` |
| Slides | 2-5 | 104-107 | `slide.mes`, `slide\tm_*.bmp` |

Why the new kinds: object names are numbers into `description.mes`, and Time's names fall on
Arcanum's own; the NPC generator state is one array of 256 for the whole game, saved with it,
and Arcanum uses ids 1-21; Arcanum's lighting schemes 3 and 4 are its own. Town maps get a
`Time ` prefix because Time's names would share Arcanum's town map folders and fog files
(`Save\Current\<name>.tmf`). Left out: scripts 997-999 and the shop map (only a holding map
for the shopkeepers' stock at module start).

- `remaster/tools/modules/time.remap`: the map converter's rules. New rule kinds `name`
  (`OBJ_F_NAME` of every object), `gen` (the generator id, bits 19-26 of an NPC's generator
  data) and `light` (the lighting scheme in each sector's header).
- `remaster/tools/modules/Convert-TimeData.ps1`: scripts, dialogues and message files. The
  script renumbering in `ModuleLib.ps1` knows names (`SCT_OBJ_IS_NAMED`,
  `SCT_OBJ_HAS_ITEM_NAMED`, `SAT_DESTROY_ITEM_NAMED`), generators (`SCT_MONSTERGEN_DISABLED`,
  `SAT_TOGGLE_MONSTER_GENERATOR`) and books (`SAT_WRITTEN_UI_START_BOOK`).
  `Repair-SlidePalette` (the 256-colour fix of Dusty Dunes' credits) is in `ModuleLib.ps1`
  now; Time's slides need it as well.
- `Build-ModulesMod.ps1` runs it and converts the three maps; `Pack-VormantownMod.ps1` takes
  `-TownmapPrefix` (one per town map module) and renames the town map folders and files with
  it. 43 MB, 23,137 files.
- Way in: the Tarant captain's fare line offers a third destination, "the town by the ruins"
  (200 coin), landing at the module's start (486,54 in `time present`).
- Way out: the module's own captain (script 155, in all three maps) sails the player back to
  the Tarant docks for 200 coin. In the module he had no dialogue.
- Endings (script 185): the module ended the game with one of three slides. The good ending
  (flags 38 and 40 unset) shows its slide, then takes the player back to the Tarant docks
  (`SAT_CALL_SCRIPT_IN` 20 ms later: a teleport in the same script drops the slide event,
  which is not kept over a map change). The two bad endings show their slide and "The End" and
  end the game, as the module did: the story stops there. Flag 44 lets it run once.
- New script action `SAT_REMASTER_END_GAME_SLIDES` (1001): shows the queued slides
  (`slide_ui_play_queued(true)`: no sound or fade back) and goes to the main menu as
  `SAT_END_GAME` does, but without the end-game script 997, which in Arcanum is the main
  story's.
- Enemy scaling covers the three Time maps: with a level 11 character, 188 enemies raised in
  the present, 152 in the past.
- Checked in the game: Tarant captain → Time (fare taken, followers along); Time's captain →
  Tarant; the portal to the past; Darren's way to the future; Little Joe's dialogue with its
  quest conditions; the grave with the last quest done → good ending slide → Tarant docks,
  once; a bad ending → slide → main menu; no errors in the debug log on the Time maps.
  Vormantown's and Dusty Dunes' converted data is byte for byte what it was, and both their
  ending slides still play. The save test passes with and without the archive, and saves made
  with the previous build load in this one.
- Repaired: the east part of the lower mine (`time present`, around 606,714, with its demons)
  could not be reached. Its only way in is the pair of stairs at 386,630, in a small room next
  to the upper mine's corridor, and the module walls that room in with rubble: rocks at 393,622,
  393,623 and 393,625 and a blocked tile at 393,624, which no script ever clears. The map
  converter has a new rule kind, `off <x> <y> <proto>`, that sets `OF_OFF` on one sector object
  (not drawn, does not block). `time.remap` turns off the rock at 393,623 (prototype 4016). The
  rock stays in the sector: a save's sector difs (`.dif`) refer to objects by their place in the
  sector's list, so removing it would shift them onto other objects. A rebuilt archive therefore
  opens the way in existing saves as well. Checked: a walk search over the whole map (the
  engine's own blocking tests, stairs and ladders taken as reached) found no way to 606,714
  before; with the rule it is 13 tiles from the corridor, and a save made there loads.

## Hellgate integration

The Hellgate module (Worthington, a new town in the hills overrun by demons from a portal; the
monk Serene and the wizard Wadsworth each say the other opened it) is the fourth module in the
campaign, in the same patch archive. A save holds nothing new, so saves load both ways.

Renumbering (after Time's):

| What | Hellgate | Arcanum mod | Where |
| --- | --- | --- | --- |
| Map | 5001 `Main` | 5086 `hellgate` | `maplist.mes`, script teleports |
| Scripts and dialogues | 1-100 | 201-300 | file names, object and timed script calls |
| Global flags | 1-4 | 45-48 (49 new) | scripts, dialogue `gf` |
| Quests | 1001-1002 | 1931-1932 | `gamequest.mes`, quest logs, dialogue `qu`, script quest checks |
| Descriptions | 30000-30049 | 31923-31972 | `gamedesc.mes`, objects |
| Keys | 1-3 | 71-73 | `gamekey.mes` (new names: the module has none), doors, chests, keys |
| NPC generator | 1 | 203 | the portal's demons, `SAT_TOGGLE_MONSTER_GENERATOR` |
| Lighting schemes | 3-4 | 13-14 `Hellgate BrighterInt`, `Hellgate BrightCave` | `Lighting Schemes.mes`, `rules\Hellgate *.mes`, sectors |
| Town maps | 1-6 | 176-181 `Hellgate <name>` | `townmap.mes`, sectors, `townmap\Hellgate <name>\` |
| Slide | 2 | 108 | `slide.mes`, `slide\hg_end.bmp` |

The module's other descriptions (30224 and up) have Arcanum's text and stay. Keys need moving:
Arcanum's locks use ids 1-68, so the module's key 1 would have opened them. Left out: scripts
997-999, the shop map, the random encounters.

- `remaster/tools/modules/hellgate.remap` and `Convert-HellgateData.ps1`, run by
  `Build-ModulesMod.ps1` after Time's. 48.5 MB, 26,354 files.
- Way in: the Tarant captain's list had room for five options, all taken. "Do you sail anywhere
  farther?" now opens a second list (dialogue line 900, with room for two more towns), where
  Worthington costs 200 coin and lands at the module's start (80,70, Serene's camp).
- Way out: Herb the herbalist and the meditating mage in Worthington (scripts 212, 213) tell of
  the fishing boats in the cove: 200 coin to the Tarant docks.
- Ending (script 250): reached by telling Serene that the portal and Wadsworth are destroyed, or
  by closing the portal and killing both. It ended the game; now it shows the module's slide once
  (flag 49) and the game goes on.
- Enemy scaling covers the map: arriving with a level 23 character, 142 enemies raised.
- Checked in the game: Tarant captain → second list → Worthington (fare taken, followers
  along); Serene's and Wadsworth's dialogue with the renumbered quest and flag conditions; the
  report to Serene → flag 49 set (a second run of the ending shows nothing); the slide;
  Herb → Tarant docks (fare taken). Every other file of the archive is as before, except the
  captain's dialogue and script and the message files Hellgate adds to. The save test passes
  with and without the archive, and the Hellgate saves made with the previous build load in
  this one.

## Buried Secrets integration

The Buried Secrets module (a temple whose high priest died and was buried with the Pnakotic
Manuscript, which the player has been sent to fetch; undead in the cemetery and the caverns
below) is the fifth module in the campaign, in the same patch archive. A save holds nothing new,
so saves load both ways.

Renumbering (after Hellgate's):

| What | Buried Secrets | Arcanum mod | Where |
| --- | --- | --- | --- |
| Map | 5001 `MainMap` | 5087 `buried secrets` | `maplist.mes`, script teleports |
| Scripts and dialogues | 1-50 | 301-350 | file names, object, tile and timed script calls |
| Global flags | 1-3 | 50-52 (53 new) | scripts, dialogue `gf` |
| Quest | 1000 | 1941 | `gamequest.mes`, quest logs, the tile script that gives it (1000 is one of Arcanum's) |
| Descriptions | 30000-30020 | 31973-31993 | `gamedesc.mes`, objects |
| Keys | 2-3 | 74-75 | `gamekey.mes`, the library safe, the cemetery gate |
| Books | 1000, 1020 | 1740, 1760 | `gamebook.mes`: Habor's will (`SAT_WRITTEN_UI_START_BOOK` at his desk), the manuscript |
| Note | 1000 | 1930 | `gamenote.mes` |
| Object names | 2201, 5401 | 20005, 20006 | the Blade of the Cuisinart and the manuscript, which scripts test by name |
| Item effect | 30000 | 31900 | `gameitemeffect.mes`, the Ronco Monster Pop-O-Matic |
| NPC generators | 1-3 | 204-206 | the cemetery's undead |
| Town maps | 1-3 | 182-184 `Buried Secrets <name>` | `townmap.mes`, sectors, `townmap\Buried Secrets <name>\` |
| Slide | 2 | 109 | `slide.mes`, `slide\bs_youwin.bmp`, `sound\speech\slide\bs_youwin.mp3` |

- New map converter rule kind `effect` (`OBJ_F_ITEM_DESCRIPTION_EFFECTS`, `gameitemeffect.mes`).
  The script renumbering also moves names in `SCT_OBJ_IS_WIELDING_ITEM` (the Old One can only
  be hurt with the blade) and `SAT_RENAME`. No earlier module's scripts change with it.
- `remaster/tools/modules/buriedsecrets.remap` and `Convert-BuriedSecretsData.ps1`, run by
  `Build-ModulesMod.ps1` after Hellgate's. 53.2 MB, 28,460 files.
- Way in: the captain's second list of ports adds the temple (200 coin, landing at the module's
  start, 2106,2075).
- Way out: High Priest Chun (script 315), once met, tells of the ferry below the temple: 200
  coin to the Tarant docks.
- Ending (script 325, on the manuscript, run when it enters the player's inventory): it ended
  the game. Now the quest is completed and the module's "You Win!" slide shown once (flag 53);
  the manuscript is taken in any case, and the game goes on.
- Checked in the game: captain → second list → the temple (fare taken, followers along, 15
  enemies raised); Chun's first and later dialogues; Chun → Tarant docks (fare taken); the
  ending slide, and nothing on a second run; the converted map dumps with every number in its
  new range. Every other file of the archive is as before except the captain's dialogue and
  script. The save test passes, and the module saves made with the previous build load in this
  one. Not seen on screen: the quest's "completed" entry in the logbook (keys posted to the
  game window do not open it).

## Lost Dungeon of Souls integration

The Lost Dungeon of Souls module (the village of Mirilor under a castle whose mistress, Lavaria,
sends the dead to carry the villagers off; Samantha, the daughter of the player's friend
Fernando, has been turned into a wolf) is the sixth module in the campaign, in the same patch
archive. A save holds nothing new, so saves load both ways.

Renumbering (after Buried Secrets'):

| What | Lost Dungeon | Arcanum mod | Where |
| --- | --- | --- | --- |
| Map | 5001 `MainMap` | 5088 `lost dungeon` | `maplist.mes`, script teleports |
| Scripts and dialogues | 1-50 | 351-400 | file names, object, tile and timed script calls |
| Global flags | 1-7 | 54-60 (61 new) | scripts, dialogue `gf` |
| PC flags | 1-3, 10-12 | 41-43, 50-52 | scripts, dialogue `pf` (Vormantown has 1-39) |
| Quests | 1000-1001 | 1951-1952 | `gamequest.mes`, quest logs, dialogue `qu`, `qa`, `qb` |
| Descriptions | 30000-30012 | 31994-32006 | `gamedesc.mes`, objects |
| Keys | 10-40 | 76-106 | `gamekey.mes` (seven are used; the module has no names for them, so they are "Key from the Castle of Mirilor") |
| Books | 1010-1033 | 1770-1793 | `gamebook.mes`: Fernando's book, the servant's book, Fernando's journal |
| NPC generators | 1-2 | 207-208 | the village's undead |
| Town maps | 1-10 | 185-194 `Lost Dungeon <name>` | `townmap.mes`, sectors, `townmap\Lost Dungeon <name>\` |
| Slides | 1-2 | 110-111 | `slide.mes`, `slide\ld_good.bmp`, `slide\ld_bad.bmp` |

- The script renumbering now also moves PC flag operands (`pflag`, in any operand slot) and the
  script numbers in `SAT_CHANGE_SCRIPT`, `SAT_CHANGE_THIS_SCRIPT_TO_SCRIPT` and
  `SAT_REMOVE_SCRIPT_CALL`. `Move-DialogLines` also moves the line that `jo` and `uw` go on to.
  No earlier module's files change with it.
- `remaster/tools/modules/lostdungeon.remap` and `Convert-LostDungeonData.ps1`, run by
  `Build-ModulesMod.ps1` after Buried Secrets'. 59.6 MB, 31,986 files.
- Way in: the captain's second list of ports adds Mirilor (200 coin, landing at the module's
  start, 2145,2019).
- Way out: the carters' road to the coast and a boat, 200 coin to the Tarant docks. Samantha
  (script 363) tells of it from the start, in each of her menus. As a follower her menus
  already show five options, so there the new one shows before the player has read Fernando's
  book or after telling her what it says; in between, the option that tells her takes its
  place. Her lines 120 and up moved by 10 to make room. The three merchants (scripts 359-361)
  tell of it too, but they are prisoners in the castle until the player frees them. If
  Samantha is a follower the fare goes into her inventory.
- Ending (script 374, the door the player leaves the castle by after Lavaria): it ended the
  game with the good slide, or the bad one if Samantha died (flag 60). Now the quest is
  completed, the slide shown once (flag 61), and the door opens as any other.
- Checked in the game: captain → second list → Mirilor (fare taken, followers along, 187
  enemies raised); Samantha → Tarant docks (fare taken); her follower menus, after "wait" and
  after "rejoin"; both ending slides, the game going on after them, and nothing on a second
  run; the converted map dump with every number in its new range. Every other file of the
  archive is as before except the captain's dialogue and script. The save test passes with and
  without the mod, and the module saves made with the previous build load in this one. Not
  seen on screen: a merchant's way out (they need freeing first), the follower menu between
  reading the book and telling Samantha, and the quest's "completed" entry in the logbook.

## Module level

A module's enemies are scaled to the player's level on the first arrival in it, and stay there:
the player outgrows the module as any other place. Before, they followed the player's level on
every arrival and level gained.

- The level is kept in a script global variable, 1990 + module (0 Vormantown, 1 Dusty Dunes,
  2 Time with its three maps, 3 Hellgate, 4 Buried Secrets, 5 Lost Dungeon of Souls).
  Arcanum's own variables are 1000-1093. The variables are in every save already, so the
  save format is unchanged; 0 (any save made before) means "not set": the next arrival on one
  of the module's maps sets it.
- No more scaling on a level gained (`level_recalc` no longer calls it).
- Enemies above the module's level that were raised (by the old rule) go back down: the map
  converter writes `maps\<map>\remaster_enemies.txt` (object id, level, strength, dexterity,
  melee, dodge, bow and throwing points of every NPC as the module made it), and an enemy
  whose level is above both the module's level and its own is put back to its own values,
  then raised to the module's level. Enemies the module made stronger stay as they are. An
  older build ignores the file.
- `ARCANUM_DEV_MODULE_LEVEL=<module>,<level>` sets a module's level in a loaded save (and
  brings the current map's enemies to it if the player is there).
- Applied to the user's Slot0012 and Slot0007 (both in Vormantown, player level 26 and 25):
  Vormantown at level 15, 150 and 182 enemies lowered; the originals are in
  `work\save-backup-before-lvl15`. After reloading Slot0012: 132 living enemies at 15, the rest
  at their own level above it (up to 50). A Lost Dungeon test save raised to 23: 188 enemies to
  15, 173 living at 15 and 20 at their own 16-35.
- Checked: the save test passes with and without the mod; a save written by this build loads
  in the previous one.

## Save compatibility test

`remaster/tools/Test-SaveRoundtrip.ps1` runs every save in the game folder through the engine
and compares the result with a reference (golden master) made by a build that was checked
against the original game by hand.

```powershell
.\remaster\tools\Test-SaveRoundtrip.ps1 -Baseline   # once, with a verified build
.\remaster\tools\Test-SaveRoundtrip.ps1             # after every change; must print PASS
```

Noise the test allows: the Anim module is compared by size only (it holds memory pointers),
and in the TimeEvent module the 22 bytes after the type of an empty object parameter
(`OID_TYPE_NULL`) may differ. `object_save_obj_handle_safe` writes the whole `ObjectID` with
only its type set, so those bytes are whatever was on the stack (the original engine does the
same; the loader never reads them). The test parses the events with the parameter layout of
each event type from `src/game/timeevent.c` and lets only those bytes differ, and only where
both saves hold an empty parameter. Without this, saves with such events (dead bodies
decaying, for one) failed against a baseline made by the same build.

`remaster/tools/Expand-ArcanumSave.ps1` unpacks a save archive (`.tfai`/`.tfaf`) into a folder.
