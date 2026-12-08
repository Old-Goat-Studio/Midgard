# Phase 6 Roadmap: Gameplay data systems

> **Android was removed on 2026-12-07** (engine, editor export, CI, tools and the `platforms/android` folder). Where this document still names Android, a phone or an APK, it is design history, not the plan. Touch controls, the phone quality tier and the phone-sized previews stay: they suit tablets and touch screens too.

**Midgard** · Old Goat Studio · 4 November 2026 · status: **approved**

This document breaks Phase 6 of `midgard_roadmap.md` (§10) into milestones that can be built,
tested and reviewed one at a time, as `Phase5_Roadmap.md` did for Phase 5. The same two rules
hold:

1. **Foundation before features.** What every later system needs comes first: the screens and
   HUD, input, saving, worlds and characters. Combat, quests and ships come after, built on them.
2. **Testing all the way.** Every milestone adds automated tests at each level it touches, runs
   in CI on every platform, and ends with an exit you can try. The phone checks marked 📱 are optional while Android is parked (2026-12-06): they are not a gate, and are run when a phone is to hand.

Phase 6 is much bigger than Phase 5: it turns Midgard from a world builder into a game maker. It
is built in **stages** (§4). Each stage ends with something playable, so priorities can change
between stages without leaving anything half-made. Each milestone becomes a step-by-step plan
(like 5.17's and 5.18's) when work on it starts.

---

## 1. Decisions for this phase (4 November 2026)

| Question | Decision |
|---|---|
| The order of Phase 6 | **In stages** (§4): the UI and the player's basics first, then the role-playing core, then the living world, then building, then travel; the phase's exit comes last. |
| How much to plan now | **This document now** (stages, milestones, exits); each milestone's steps when it starts. |
| Midgard's default UI font | **An OFL font from your Master library**, bundled with its licence file: the one exception to "bundled assets are CC0 only". Games can use their own fonts. |
| Playing on phones | **On-screen touch controls arrive in 6.0** (until then a phone needs a game controller). Android is parked: it keeps building in CI, but touch and phone work is optional and gates nothing. |
| Data | Every new system keeps its data in the project's database (tables with migrations and upgrade tests), is checked when the game is cooked, and has a `midgard` script API with `.pyi` stubs. |

### New libraries (all permissive, all build for Windows, Linux and Android)

| Library | Licence | Used for |
|---|---|---|
| RmlUi | MIT | Menus, screens and the HUD (HTML/CSS-like documents) |
| FreeType (via RmlUi) | FreeType License (BSD-like) | Font rendering |
| ICU (a small part) or a compact plural-rules table | Unicode License | Plurals and number formats in translations (6.4) |
| Rhubarb Lip Sync (cook-time tool, editor only) | MIT | Mouth shapes from recorded voice lines (6.10) |

Text-to-speech for generated words in voiced dialogue (6.10) is decided when 6.10 starts (§7).

---

## 2. How Phase 6 is tested

Phase 5's six kinds of test continue (unit, reference, determinism, image, integration and live
link, performance budgets and device checks). Phase 6 adds four:

### 2.1 Screen tests
The runtime draws RmlUi screens offscreen like any image test (`--screenshot`), at desktop and
phone sizes, and compares them with references. Focus navigation (every control reachable with a
gamepad), touch targets (big enough, inside the safe area) and text that doesn't fit are checked
automatically for every bundled screen template.

### 2.2 Play-through tests
Scripted runs of the game without a window (`--simulate`, `--hold`, scripts that act as the
player, `--dump-scene`), extended to read stats, inventories, wallets, quests and screens. Each
milestone's exit is written as one of these where it can be: "take the quest, kill the wolves,
get paid" runs in CI, not just by hand.

### 2.3 Save tests
Every system that saves state round-trips it (save, load, compare) and survives a save made by
the previous version (migration tests with saved fixtures). A save made on Windows loads on Linux
and the phone.

### 2.4 Balance and data checks
Cook-time checks for each system's data (a quest that can't be finished, a recipe no station can
make, a skill no one can reach, a shop that never opens, a dialogue line with no way out), plus
balance reports (the economy simulator, crafting chains, combat damage) that warn but don't fail.

### Definition of done (every milestone)
As in Phase 5: CI green on every platform; migrations with upgrade tests; cook checks; schema
docs; script API with stubs; the Help guide updated in plain language; the progress list updated;
an optional phone check where marked 📱 (Android is parked).

---

## 3. Carried over from Phase 5

Moved here in Phase 5 because they need this phase's systems (each is placed in a milestone in
§4): cold, heat and soaked **status effects** and the rested bonus; **clothing** survival stats;
craftable **campfires and heaters**; the **HUD temperature gauge** and screen-edge frost and
sweat; `survival_scale` from the difficulty; weather reducing **AI perception**; **space
weather**; **forecast devices**; camera **lock-on**; the in-game **map screen**. Also from Phase
5's reviews: shadows that follow a surface shader's cutouts (5.17), and on-screen touch controls
(5.18).

---

## 4. Milestones, in stages

Sizes: M (about a week of work), L (two), XL (three or more), as in Phase 5.

### Stage A: the player's basics

#### 6.0 UI foundation · XL
RmlUi on desktop and Android (mouse, keyboard, gamepad focus, touch, UI scale, safe areas);
designer-defined **player stats** (the Stats editor, regeneration, `midgard.stats`) and **scores
and counters**; the **HUD** with data binding (stat bars, numbers, counters and timers, prompts,
the notification feed, the crosshair, the compass and the minimap, both shape-aware);
`midgard.ui`; **on-screen touch controls**; the **Menu editor** (a canvas, anchors, styles,
desktop and phone previews, live changes in the running game); screen templates for the title and
main menu, pause, settings, and game over and respawn. Steps:
1. the UI engine; 2. stats, scores and counters; 3. the HUD; 4. compass and minimap; 5. touch
controls; 6. the Menu editor; 7. the screen templates; 8. exit.

**Exit:** a game opens at its title screen and starts from *New*. The player sees health and
stamina bars, a score a script raises, a pick-up notification and a compass that stays true
walking round a planet. They pause, change the volume and a key binding, die and respawn. (Optional 📱: all
of this also works on a phone, by touch.)

#### 6.0b Terrain textures · M ✅ (built Nov 2026; optional phone check)
Added at the user's request (Nov 2026), before 6.1: picture textures on the terrain, which 5.9's
procedural ground (colours by slope, height, biome and season) never had. Each ground layer
(grass, dry grass, sand, rock, snow, and each biome's lush and dry ground) can take a **texture
set** from the Asset Library's Textures section, with all its maps (colour, normal, metal and
roughness, ambient occlusion and emissive: every one used, at the user's request) and a tile
size in metres;
a layer without one keeps the procedural colour. The textures blend exactly where the colours
blend now (slope, height above the sea, biome, the paint brushes), with snow cover, autumn and
dry-grass tints laid over them. On every world shape, by **triplanar** sampling (no single "up"
to lay them from on a planet or inside a cylinder; no stretching on slopes, no seams at the
cube-sphere's faces); sampled at two scales so they're detailed up close without visible repeats
far off; a cheaper path on phones. Steps:
1. ground layers take a texture set (the World Type editor's Ground Textures tab, its sets
   previewed as whole materials; cooked as textures are); 2. the renderer samples them (texture arrays, triplanar, blended as the
   colours are); 3. detail and distance (two scales, fading the repeat; the phone tier);
4. painting a texture (two paint layers per world type, named and textured, painted as
   terrain stamps); 5. exit (the World Tour's ground textured with sets from the texture
   generator, a path painted in each world).
**Exit:** a world type's grass, rock and snow given texture sets shows them on a bounded area, a
planet, a cylinder and a hollow world, blended by slope and height with no seams or stretching,
snow lying over them in winter; a path painted across the grass shows its texture; picture tests
on each shape; it also runs smoothly on a phone (optional).

#### 6.1 Input mapping · M ✅ (built Nov 2026; optional phone check)
The Input editor (actions and their keys, buttons and touch controls), contexts (walking, flying,
menus, vehicles), the touch layout editor, the player's rebinding screen, and prompts that show
the right key or button for the device in use.
**Exit:** you add an action in the Input editor, a script uses it, the player rebinds it in the
game, and its prompt shows a key, a gamepad button or a touch control as the device changes. (Optional 📱.)
Steps (planned Nov 2026, about 6 to 8 days): 1. the Input editor (actions, their names and ids,
keys pressed to bind, mouse, gamepad and touch; clashes and unbound actions said; mouse
buttons fed; migration 22: names, rebindable); 2. contexts (on foot, flying, menus, vehicles;
an action counts only in its context; scripts switch); 3. the touch layout editor (buttons
placed, sized, labelled, for the game's own actions too); 4. the player's rebinding (a Controls
screen for keyboard and gamepad, reset to defaults, kept in the profile); 5. prompts ("Press
{use}": the key, button or touch control for the device in use); 6. exit (the World Tour's own
action, rebound in the game, its prompt by device; the phone).

#### 6.2 Worlds and characters · L ✅ (built Nov 2026; the exit still wants a check by hand in a running game)
World folders and `world.json`; the **New World** screen (shape and size, seed, name and
description, difficulty); several worlds per player; character profiles that travel between
worlds; the **Difficulty editor** and modifiers (including `survival_scale`); menu templates for
the world list, New World and character select.
**Exit:** a player makes two worlds of different shapes and difficulties, plays one, switches to
the other with the same character, and comes back to find the first as they left it.

#### 6.3 Save and load · M ✅ (built 2026-12-07; the three decisions below were agreed that day; exit run by `test_the_exit_of_6_3_*`)
The Save editor (autosave triggers, slots, quicksave), manual save slots with thumbnails in
single-player, the save/load screen, and save migrations carried in the package.
**Exit:** autosave on a room change, a manual save with its thumbnail, load it; then a game
update with a changed save format loads the old save (a copy kept). (Optional 📱.)

*Where it starts (6.2).* A world already keeps one live save: `world.json` and `world.db` in its
folder, written when the player quits or switches world or character (the clock, where they were,
each scene as they left it, the game's own state by name). There is no timer, no history, no
picture, no format version, so a crash loses the session and a bad save can't be undone.

*What I propose (for you to change before it's built).* A **slot** is a snapshot of one world,
kept in the world's own folder, so deleting a world deletes its saves:

```
worlds/<id>/slots/<slot>/   save.json   name, when, time played, scene, the character, the game's
                                        version and the save format version
                            world.db    a copy of the world's state at that moment
                            character.json   the character as they were
                            thumb.png   a small picture of the view (320 x 180)
```
Kinds of slot: **autosaves** (the newest N kept, oldest replaced), one **quicksave**, and **manual**
slots with names (up to a number the designer sets). Loading a slot first copies the live world
to `slots/before-load` (so a load can be undone once), then puts the slot in place and reloads
the world. Every write is whole-then-rename, as `world.json` is now, so a crash never leaves half a save.

*Decisions I need from you.*
1. **Does loading roll the character back?** My suggestion: yes. A slot holds the character as
   they were, as in most games; otherwise loading an old slot would give a character with
   things from the future (and 6.5's inventory would make it obvious). The character's own
   profile still travels between worlds as 6.2 built it; a load only rolls back the copy in play.
2. **What a migration is.** My suggestion: steps the designer lists in the Save editor for each
   game version that changes what is saved: rename a saved name, give a new one a default, drop
   one, and for anything harder a Python `migrate(state)` function in `scripts/`. The package
   carries them; the game runs the ones between a save's format and its own.
3. **Slots per world or per player?** My suggestion: per world, as drawn above.

*Steps (planned, about 7 to 9 days).*
1. ✅ (built 2026-12-07; `engine/scene/include/midgard/save_slots.h`) **The slot store** (engine, no screens yet): slots written and read whole, the save format
   number in `save.json` and `world.db`, listing slots newest first, a damaged one skipped and
   said, delete, and the `before-load` copy.
2. ✅ (built 2026-12-07) **Autosave, quicksave and manual save** in the game: autosave on a room change, on a timer
   (every N minutes of play), on quit and when a script asks (`midgard.save.autosave()`);
   `midgard.save.save(name)`, `.quick()`, `.load(slot)`, `.slots()`, and `on_saved` and `on_loaded`
   signals. A load reloads the world (as switching worlds does now).
3. ✅ (built 2026-12-07) **Thumbnails:** the last frame of the world (taken before a menu opens over it), scaled
   to 320 x 180 and saved as `thumb.png`; none when the game runs without a window.
4. ✅ (built 2026-12-07) **The Save editor** (a Saves section on the Project Page, like Difficulty): which autosave
   triggers are on, the timer, how many autosaves to keep, quicksave on or off, how many
   manual slots, thumbnails on or off. Kept in the game settings, one undo step each; the cook
   says what doesn't make sense (a timer under a minute, no slot of any kind).
5. ✅ (built 2026-12-07) **The Save and Load screens** (templates in the Menu editor, drawn from the game's interface
   design): a list of slots with name, date, time played and scene; the chosen slot's
   thumbnail and details beside it; Save, Load, Delete and a name box. The pause menu gets
   Save, Load and Quicksave buttons. Disabled while a slot can't be used (a damaged one).
6. ✅ (built 2026-12-07) **Save migrations:** the format number, the Save editor's migration list, the cook checking
   that every format between the oldest kept and the current one has a way forward, the game
   copying an old slot before changing it (`slots/<slot>/before-<format>/`), and a clear message
   when a save is newer than the game (never loaded, never changed).
7. ✅ (built 2026-12-07) **Exit:** the World Tour autosaves on a room change, a manual save with its picture is
   made and loaded; then a build with a changed save format loads the old save and keeps a copy.

*Tests.* Engine: a slot round trip (clock, place, scenes, state, character); autosaves keep
only the newest N; quicksave replaces itself; load restores everything and `before-load` brings
the earlier state back; a write that stops half way leaves the old slot whole; a damaged slot is
skipped; a migration chain from an old format to the current one, with the copy kept; a save from
a newer game refused untouched. Scripts: the `midgard.save` calls and signals. Editor: the
Saves section (each change one undo step, problems said), the screen templates pass the Menu
editor's checks, the cook carries the migrations. Pictures: the Save and Load screens, with and
without the interface design.

*Risks.* Taking the thumbnail needs the renderer to hand back a frame mid-game (it does for
`--screenshot`; during play it must not stall the frame). A snapshot is a copy of the whole
`world.db`, so a world that grows large makes slots large and slow: kept small by saving
only what changed (the generated ground is never saved, §7), and measured with a budget before
later phases add banks, bases and ships to it. Multiplayer saves (a host's world, rotating
backups on a dedicated server) are Phase 7's, and this milestone's slot format is designed so they
can reuse it, but doesn't build them.

#### 6.4 Localisation · L ✅ (built 2026-12-07)
The English string table behind every piece of text; the Localisation editor; pseudo-localisation
(long and accented text, to find what doesn't fit); the **translation kit** in every export;
language packs the player installs, with English as the fallback; plurals and placeholders; font
fallback; the in-game *Export strings* button.
**Exit:** pseudo-localised, every bundled screen still fits; a language pack installed by a player
changes the game's text, and anything missing falls back to English.

*Where we are.* The project database already has a `string` table (key, English, context), and
three things use it: the game's title, tagline and description, scene names, and the Calendar's
names (months, weekdays, seasons, moons, eras). Everything else the player reads is a literal
inside a JSON blob or a C++ string: screen elements' text (6.0), stat names, difficulty names
(6.2), the input actions' names on the Controls screen, HUD notes, the Worlds, Characters and
Saves screens' messages ("Press Delete again…", "Playing as…", the shape names, "Saved."), the
portal menu, the ready-made screen templates, and whatever a script passes to `midgard.ui.notify`
or `set_text`. Roughly 60 English strings are in the engine's C++ and about as many in the
editor's templates. Making them all keys is most of this milestone's work; the translating
machinery on top of it is the smaller part.

*Design.*
```
project.db   string(key, english, context)           the original, as now
             string_note(key, note)                  text for translators (where it appears, limits)
package      the same table, cooked in               English is always inside the game
game folder  languages/<code>/pack.json              {"code": "fr", "name": "Français",
                                                       "font": "NotoSans-Regular.ttf" (optional),
                                                       "game_version": "0.3.0"}
             languages/<code>/strings.po             the translation (CSV accepted too)
user data    languages/<code>/...                    packs the player installed or made
             export/strings.csv, strings.po          what *Export strings* writes
profile      language = "fr"                         the player's choice; default: the OS's language
                                                     if a pack for it exists, else English
```
- **Keys.** A screen element's text becomes `text_key` (the English stays beside it for the
  editor; the cook writes the key into the string table). Key names are made, not typed:
  `screen.<id>.<element>`, `stat.<id>`, `difficulty.<id>`, `action.<name>`, and the engine's own
  `engine.<area>.<what>` (its table is compiled in, with notes). A text the designer types is
  still just typed: the editor makes the key and the table row. Scripts say
  `midgard.text("quest.crow.title")` for a key, or `midgard.text("{count} wolves", count=3)`; a
  literal passed to `notify` or `set_text` still works, is shown as it is, and the cook warns that
  it can't be translated.
- **Messages.** A translated string is an ICU-style message: `{name}` placeholders, `{count,
  plural, one {# wolf} other {# wolves}}`, `{who, select, she {…} he {…} other {…}}`. The engine
  has its own small reader for those three (a plural-rules table for the languages people are
  likely to translate into: about 25), not the whole of ICU. A broken message in a pack falls back
  to the English for that key and is reported.
- **Fallback.** Pack, then English, then the key itself. The game keeps a list of the keys a pack
  lacks and of the pack's keys the game no longer has, shows them in the log and the translator's
  report (*Export strings* marks them).
- **Fonts.** A pack may name a font file in its folder; the game uses it for that language in place
  of the default fonts (Inconsolata and OpenDyslexic have no CJK, Cyrillic is covered by neither
  in all weights: the check below says which glyphs are missing). Right-to-left packs are refused
  with a warning, as the roadmap says.
- **Pseudo-localisation.** A built-in language, `pseudo`: every string lengthened about 40 %,
  accented (`Résumé` as `[Réšùmé ~~~]`), with the placeholders kept. The runtime takes
  `--language pseudo`; the Menu editor's preview has a Pseudo checkbox beside its Desktop and
  Phone sizes, and its screen checks (text overflow, off screen) run on it.
- **Localisation editor.** A dock: a table of keys × languages (English, then each pack in the
  project's `languages/` folder), a status per cell (missing, needs review, done), a filter, the
  pseudo-localisation preview, import and export of the CSV and PO files, and a note column. Each
  edit is one undo step. The assistant can draft a language, its drafts marked *needs review*.
- **In the game.** The Settings screen template gets a Language list (the installed packs and
  English) and an *Export strings* button; the choice is kept in the player's profile and takes
  effect at once (screens are drawn again). Every export carries `translations/`: the English
  table as CSV and PO with the notes, and a README for translators.

*Decisions I need from you.*
1. **How the existing literal text becomes keys.** My suggestion: automatically, by a project
   migration that gives every literal a made key and moves the English into the table, so no
   project (the World Tour included) has to be edited by hand. The other way, converting a field
   only when the designer first opens it, leaves games half converted for a long time.
2. **Pack formats.** My suggestion: the kit is written as both CSV (for spreadsheets) and PO (for
   translation tools), and a pack may use either; PO is the one the Localisation editor writes.
3. **Messages: our own reader or ICU.** My suggestion: our own, for placeholders, plural and
   select only (a few hundred lines, no new dependency, no 30 MB data file). ICU's date, number
   and currency formatting is not needed yet: numbers and dates come from the Calendar and the
   stats, which already format themselves.
4. **CJK and other fonts.** My suggestion: Midgard ships none (a CJK font is 10 MB or more); a
   pack brings its own, and the editor and the game say which glyphs are missing. If you would
   rather the engine bundle one, Noto Sans CJK would cost about that much in every export.

*Steps (planned, about 12 to 15 days).*
1. ✅ **Keys everywhere (data and cook).** The migration of decision 1: element text, stat and
   difficulty names, action names, HUD group names, the templates; the engine's own strings in
   a compiled table with notes; `Game::text` resolves keys through the chosen language; the cook
   warns about text left literal (scripts' too, where it can see them).
   *Built:* `strings.h` (60 engine strings with notes, `{name}` placeholders), `Game::tr`/`translated`/
   `set_language_strings`, screens' text and stat and difficulty names resolved by key
   (`screen.<screen>.<element>`, `stat.<id>`, `difficulty.<id>`), the portal menu's words, and the
   editor's `localisation.sync` (run at cook) keeping the string table in step with the data;
   the cook warns about scripts' typed `notify`/`set_text` text. *Left for later steps:* action
   names, HUD group names and the pack-owned templates' text (they come with the packs).
2. ✅ **Packs and messages in the engine.** Loading packs (PO and CSV), the three-part message
   reader and plural rules, fallback and the missing/unused reports, the language in the player's
   profile, `midgard.text`, `midgard.language` and `midgard.languages()` with stubs and Help.
   *Built:* `messages.h` (placeholders, plural and select, escapes, plural rules for 40 languages,
   `check` and `placeholders`), `language_pack.h` (PO and CSV readers, pack folders, `check`:
   missing, unused and broken, a broken message dropped), `Game::languages/set_language/
   apply_profile_language` (profile `language`, else the system's by its base code), the
   `midgard.text/language/languages/set_language` calls with stubs and Help. *Not yet:* the
   pack's font in use (step 6), screens redrawn by the Settings screen (step 5).
3. ✅ **Pseudo-localisation.** The built-in language, the runtime flag, the Menu editor's checkbox,
   and every ready-made screen checked pseudo-localised at the preview sizes.
   *Built:* `messages::pseudo` (accents, +40 %, `[ ~~ ]`, placeholders and plural keys kept),
   `Game::set_language("pseudo")` (built in; not in the player's list), `--language`, the Menu
   editor's checkbox, and a test over every template at every size; it found three buttons too
   narrow (Delete on Worlds and Saves, Back on Saves), now widened.
4. ✅ **The Localisation editor.** The table, statuses, filter, import and export, notes, undo; the
   assistant's drafts.
   *Built:* the Localisation panel (language list, table of keys with English, translation,
   status and note, filter and search, New and Delete Language, Import and Export of PO and CSV,
   Mark Reviewed, Draft with Assistant; each edit one undo step), `localisation.py` (packs read
   and written as PO with the English each was made from, so a changed English needs review;
   drafts checked against the English's placeholders), the engine's strings and the message
   check exposed to the editor, the cook's warnings for gaps and mistakes. *Left for step 5:* the
   cook copying `languages/` into the package.
5. ✅ **In the game and in the export.** The Settings screen's Language list and *Export strings*,
   languages applied at once, the translation kit and bundled packs in every export, the
   packaged game's user-data `languages/` folder.
   *Built:* the Language screen (role `languages`: the list, Use, Export Strings, its own
   template; Settings' Language button, its VSync check made shorter to make room), the
   `set_language` and `export_strings` actions, `Game::export_strings` (PO and CSV with notes),
   the cook copying `languages/` and writing `translations/` (strings.po, strings.csv, README).
   Found on the way: `sync()` announcing every key redrew the start page for each (a crash in
   the full run); it now says it once.
6. ✅ **Fonts.** A pack's font, the glyph check (a pack text a font can't draw is reported when the
   pack loads and in the editor), the right-to-left warning.
   *Built:* `font_glyphs.h` (a cmap reader for TrueType and OpenType: which characters a font
   draws), a pack's `font` used in place of the default fonts (`lang:<code>` font ids, screens and
   HUD; checked in a screenshot that the typeface changes), the glyph check when a language is
   chosen, in the Localisation panel and in the cook, and right-to-left packs refused with a
   message (by `"rtl"` or the language: Arabic, Hebrew and the like). No fallback chain yet: a
   character the font lacks is an empty box.
7. ✅ **Exit** (below). *Built:* a World Tour test: every one of its screens drawn
   pseudo-localised at the three preview sizes with no layout check failing; a player's pack in
   their own folder (not the game's) listed by `midgard.languages()`, chosen, and used (French
   where it has text, English where it lacks it or gets it wrong, the faults in the log), kept in
   the profile and in force in the next game, and the screens drawn differently in it.

*Tests.* Engine: message reader (placeholders, plural in English, Russian and Arabic-style rules,
select, a broken message); a pack over the English with a missing key, an unused one and an
invalid one; the language kept in the profile and applied at once; pseudo-localisation keeps
placeholders; a font that lacks a glyph is reported. Editor: the migration (a project with
literal text converted, its screens unchanged to the eye, undo/redo of an edit), the cook's
warnings, the table's statuses, CSV and PO round trips, the kit in an export. Pictures: every
bundled screen, English and pseudo, at the three preview sizes with no screen check raised.
Scripts: `midgard.text` with placeholders and plurals.

*Risks.* The migration touches the data of 6.0 to 6.3 (screens, stats, difficulties, inputs, the
World Tour), so its upgrade tests use saved projects from before it. Strings built in C++ by
joining pieces ("Press Delete again to delete '" + name + "' for good.") must become whole
messages with placeholders, or they can't be translated; that is a careful pass through about 60
places. Text drawn into pictures is out of reach and is said so in the Help. Layout is the real
cost of other languages: pseudo-localisation finds most of it early, but the ready-made screens
(Saves most of all, with its 340 dp panel) will need to scroll or wrap in places.

**Stage A's exit:** a small game with its own title screen, HUD, saves, worlds and a second
language, played with keyboard, gamepad and touch.

### Stage B: the role-playing core

#### 6.5 Items and inventory · L
Item definitions (the Items editor, built on a new **property-grid widget**); stacking, weight and
slots; equipment; pick-ups in the world; the **inventory** and **character sheet** screens.
**Exit:** pick up items, equip a sword and a coat, see the character sheet change; drop and pick
them up again; all saved.

#### 6.6 Calendar events · M
The recurrence editor (daily, weekly, by season, by the calendar's own months), `calendar_event`
prerequisites, shop hours, NPC schedules, monthly events, and time skips (sleeping, waiting).
**Exit:** a market that opens only on market days by daylight, and an NPC who goes home at dusk.

#### 6.7 Wallet, shops and banks · L
The wallet (and gold on the HUD); shops (stock, prices, buying and selling, opening hours); banks
(the Banking editor, several banks per universe with interest and risk profiles, monthly risk
events, ratings and history, joint accounts, recovery quests after losses); the economy
simulator report.
**Exit:** sell loot, buy from a shop that's only open by day, deposit gold and see interest at
month end.

#### 6.8 Quests · L
The Quest editor (steps, objectives, conditions, rewards), the quest log screen and HUD markers,
quest state in saves, and the cook checks (no quest that can't be finished).
**Exit:** take a quest, follow its marker on the compass, kill the wolves (a placeholder fight
until 6.12), return and be paid.

#### 6.9 Skills and progression · M
XP and level as stats; skill trees (the Skill editor); skill points; the character sheet's skills.
**Exit:** the quest's XP raises the level; a skill point unlocks a skill that changes a stat.

#### 6.10 Dialogue · XL
The Dialogue editor; response trees with conditions and actions (start a quest, pay, change a
stat); role dialogue with generator slots (names from the world); recorded voice with optional
subtitles; voice profiles; text-to-speech for slot words; recording scripts; lip-sync tracks; the
conversation window and its camera.
**Exit:** the quest is given by a voiced conversation whose answers change the reward.

**Stage B's exit:** the roadmap's first loop: talk, take a quest, kill the wolves, earn gold,
bank it, buy from a shop by day, spend a skill point. Saved and loaded.

### Stage C: the living world

#### 6.11 AI behaviour · XL
The AI Behaviour editor (behaviour trees), perception (sight, hearing, and the weather reducing
it), navigation links (jumps, doors, ladders), groups and factions, Calendar schedules, spawn
tables, and live behaviour-tree debugging over the live link.
**Exit:** a wolf pack that patrols at night, spots the player, flanks and calls for help.

#### 6.12 Combat · XL
The Combat editor; weapons and abilities; hit boxes on the skeleton's bones; damage types and
status effects; dodge, block and parry; camera **lock-on**; the combat sandbox (try a weapon
against a dummy in the editor).
**Exit:** fight the wolf pack in each camera view, locked on, with dodges and blocks.

#### 6.13 Companions and approval · L
Recruiting (by dialogue, quest or hire), commands, companion skill trees, downed and revive,
following through doors, teleports and onto ships; traits and approval (tags in the Dialogue and
Quest editors, refusals, leaving and winning back, personal quests, the approval simulator).
**Exit:** hire a companion who fights beside you, disapproves of a choice, and leaves if pushed.

#### 6.14 Survival · L
Status effects for cold, heat, being soaked and being rested; clothing's warmth and protection;
craftable campfires and heaters (with 6.16's crafting); the HUD temperature gauge and screen-edge
frost and sweat; hunger and thirst (meters, food and drink, cooking, sickness, companions eating);
difficulty scales.
**Exit:** caught in a blizzard without a coat, the player gets cold, warms up at a campfire, and
cooks a meal.

#### 6.15 Hostile atmospheres · M
Atmosphere kinds per world type; suits and breathing gear; air supply and refills; life support
and airlocks; depressurisation; spacewalks with magnetic boots and thruster packs; warnings on
arrival. Space weather (radiation storms) here too.
**Exit:** step out of an airlock onto an airless moon in a suit, watch the air run down, and get
back in time.

**Stage C's exit:** the wolf fight with a companion, in weather that matters, saved mid-fight and
loaded.

### Stage D: building

#### 6.16 Gathering and crafting · L
The Resources editor; resource nodes placed from the seed; tools and mining lasers; depletion and
regrowth; deposit scanning; the Crafting editor (recipes, stations, production chains, quality
tiers, station queues); the balance checker.
**Exit:** mine ore, refine it and craft a turret at a workbench.

#### 6.17 Bases and raids · XL
The Base editor; snap placement on every world shape; functional pieces (storage, stations,
power, beds, teleport and landing pads, defences); permissions, budgets and no-build zones; raids
(attention and schedules, warnings, waves, damage and repair, theft and recovery, the
difficulty's `raid_scale`). Garages and boatyards come with their vehicles (6.21).
**Exit:** build a small base with a teleport pad and a turret, and defend it against a raid with a
companion.

### Stage E: travel

#### 6.18 Space and teleportation · XL
The Star Field editor and the 9 generated systems (stars, bodies, names); skies from the star
field on every body and in space; discovery and the **star map**; the in-game **map screen**;
teleporters (machines, ship modules, artifacts, player-placed pads), the Teleport editor,
interference zones and safe arrival; world mode and per-body days; forecast devices.
**Exit:** teleport with an artifact to a hollow world in another system, seen first on the star
map.

#### 6.19 Ships · XL (in three parts)
1. **Flying:** the Ship editor, the flight model with flight assist, atmosphere drag and lift,
   compressed system space with cruise, flying between space and planet skies, docks into
   habitats and hollow worlds, landing and parking, crewed interiors.
2. **Getting ships:** hull frames, modules as items, shipyards (slot building and refitting with
   live checks, blueprints), ships as rewards.
3. **Wrecks and ship combat:** module damage, wreck beacons, salvage, weapon and shield modules,
   enemy ships, blueprint sharing.
**Exit:** fly a ship from the planet into space and dock inside a habitat.

#### 6.20 Bounded surface maps · M
The ocean boundary and storm wall, 1 to 3 continents, archipelagos and islands from the New World
screen, ships in both world modes.

#### 6.21 Other craft, vehicles and mounts · XL
Aircraft, airships, sailing ships and small craft; land vehicles with garages; mounts (stables,
taming, riding, flying mounts, breeding, the roster). Built in the order you choose when we get
there; any can wait for a later phase.

#### 6.22 Quests in generated worlds · L
Quest anchors with placement rules, quest templates with slots, the quest generator, *Preview in
seed…*, and the cook check that every anchor is placed.

### Stage F: finishing

#### 6.23 Assistant v2 · M
`propose_changes`: the Assistant drafts items, quests and skill trees as a diff to Apply or Reject,
one Ctrl+Z to undo.

#### 6.24 Phase 6 sample and exit · L
A sample game that plays the roadmap's whole loop, checked automatically where it can be, with a
checklist for you and an optional phone check.

**Exit (the roadmap's):** a playable loop: take a quest, kill the wolves, earn gold, bank it (and
earn interest at month end), buy an item from a shop open only by day, spend a skill point. Fly a
ship from the planet into space and dock inside a habitat; teleport with an artifact to a hollow
world in another system; take that character into a second universe on a harder difficulty.
Along the way: a voiced dialogue whose answers change the outcome, a wolf pack that flanks and
calls for help alongside a hired companion, all three camera views mid-fight, the attack key
rebound, a community language pack, a manual save loaded again. Finally: mine ore, craft a
turret, build a base with a teleport pad, and defend it against a raid with a companion. (Optional 📱.)

---

## 5. Order and what can wait

| Milestone | Needs | Can overlap with |
|---|---|---|
| 6.0 UI foundation | Phase 5 | — |
| 6.1 Input mapping | 6.0 | 6.2 |
| 6.2 Worlds and characters | 6.0 | 6.1, 6.3 |
| 6.3 Save and load | 6.0, 6.2 | 6.4 |
| 6.4 Localisation | 6.0 | 6.3, Stage B |
| 6.5 Items and inventory | 6.0, 6.3 | 6.6 |
| 6.6 Calendar events | Phase 5's calendar | 6.5 |
| 6.7 Wallet, shops and banks | 6.5, 6.6 | 6.8 |
| 6.8 Quests | 6.5 | 6.7, 6.9 |
| 6.9 Skills and progression | 6.0 stats | 6.8 |
| 6.10 Dialogue | 6.8 | 6.11 |
| 6.11 AI behaviour | Phase 5 navigation | 6.10 |
| 6.12 Combat | 6.0 stats, 6.11 | 6.13 |
| 6.13 Companions and approval | 6.10, 6.11, 6.12 | 6.14 |
| 6.14 Survival | 6.5, 6.0 stats | 6.13 |
| 6.15 Hostile atmospheres | 6.14 | 6.16 |
| 6.16 Gathering and crafting | 6.5 | 6.15 |
| 6.17 Bases and raids | 6.16, 6.11 | 6.18 |
| 6.18 Space and teleportation | 6.2 | 6.17 |
| 6.19 Ships | 6.18, 6.5 | 6.20 |
| 6.20 Bounded surface maps | 6.2 | 6.19 |
| 6.21 Other craft, vehicles, mounts | 6.19 | — |
| 6.22 Quests in generated worlds | 6.8 | Stage E |
| 6.23 Assistant v2 | 6.5, 6.8, 6.9 | anything after Stage B |
| 6.24 Sample and exit | everything | — |

**What could move to a later phase** if you'd rather reach multiplayer (Phase 7) sooner: 6.21
(other craft, vehicles and mounts), parts of 6.19 (ship combat), 6.20 and 6.22. None of the
others depend on them.

---

## 6. Risks and how the plan handles them

| Risk | Handling |
|---|---|
| The phase is very large | Stages, each ending playable; 6.21 and parts of 6.19 can move to a later phase (§5) |
| RmlUi on Android (touch, fonts, Vulkan) | Built in 6.0's first step; the phone check is optional while Android is parked, and CI keeps the Android build compiling |
| Systems inventing their own numbers | One Stats table from 6.0 that combat, survival, hunger, progression and scripts all share |
| Saves breaking as systems are added | Save tests from 6.3 on (§2.3): every system round-trips, and old saves load |
| Text that doesn't fit in other languages | Pseudo-localisation checks of every bundled screen from 6.4 on |
| Balance (economy, combat, crafting) | Balance reports in the editor and in CI (§2.4), warnings rather than failures |
| Phone performance with HUD, AI and combat | Budgets per milestone (as in Phase 5), the phone's quality tier, and the self-test gaining checks as systems arrive; checked on a phone only when one is to hand |

---

## 7. Questions to settle when we reach them

- **6.0:** which of your Master's OFL fonts becomes the default (I'll suggest a clear one).
- **6.10:** text-to-speech for generated words (on the device, offline): which engine and voices
  (licences vary), or recorded words only.
- **6.12:** how combat feels by default (action like a brawler, or slower and deliberate), as a
  starting point the Combat editor then changes.
- **6.21:** which craft, vehicles and mounts are wanted in this phase, and in what order.
- **Art for the samples:** the sample games need more CC0 models (wolves, a shop, a ship); I'll
  list candidates when each is needed, as we did for 5.13 and 5.18.
