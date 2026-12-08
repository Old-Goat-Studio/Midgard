# MIDGARD LOG

A running list of what was done, phase by phase: the actions taken and the files written.
No code is recorded here.

Standing rule (Build Scheme): keep a running commentary while building, and keep a log like
this one in every project, one heading per phase, bullets for actions and file names only.

**Backfilled.** Midgard was well under way when this log was started. Live logging began at
"Phase 6.2: Interface designs" (2026-12-06). Everything before it is a summary written after the
fact from the commit history (273 commits, 2026-10-14 to 2026-12-06), so it names the work and the
commit's own wording rather than every file. Dates are the commits' dates. Detail for the
earlier phases lives in `midgard_roadmap.md`, `Phase5_Roadmap.md` and `Phase6_Roadmap.md`.


## Phase 0: Foundations (2026-10-14)

- Set up the repository, CI, licences and project metadata; credited Old Goat Studio and Richard E Rogers; added the code of conduct contact.
- Fixed CI on Linux (Ninja from apt, arm64 engine job).


## Phase 1: Editor shell (2026-10-14)

- Wrote the editor shell (editor/midgard_editor).


## Phase 2: Runtime and export (2026-10-14)

- Added the SDL3 window and Vulkan renderer, package scenes, scene editing, input actions and a third-person camera.
- Added Build > Cook, runtime templates, Build > Export, and the Android runtime template with APK export.


## Phase 3: Live link (2026-10-14)

- Added the live link and play-in-editor, hot reload of scene settings and meshes, the `_midgard` engine module, package validation and the embedded Vulkan viewport dock.
- Fixed the Linux build (a clash with POSIX `link()`).


## Phase 4: Scripting (2026-10-14 to 2026-10-15)

- Games embed their own CPython; added the Midgard Script API, the Script editor (line numbers, theme colours, Git change markers) and Assistant v1.
- Added Git from the editor (put a project under Git, Commit), more themes, the Project Page (tagline, logo, icon) and the game's icon in every export.
- Moved scripts to Python 3.14.8 on all platforms, including Android.
- Added project folders and a World folder in the Scene panel.


## Phase 5: The engine (2026-10-15 to 2026-11-04)

- 5.0: test and tooling foundation, CI budgets, a faster job system.
- 5.1 to 5.2: deterministic maths and double-precision world positions; the shape mapping layer.
- 5.3: HDR frame and tone mapping, PBR materials, point and spot lights, KTX2/Basis textures, cascaded shadows, sky and fog, quality tiers and benchmarks.
- 5.4: Jolt physics, character controller, colliders and layers, debug drawing, gizmos, groups as compound bodies.
- 5.5: glTF import, objects as templates, the Object and Material editors, re-import on change, content-hashed cooking.
- 5.6: the camera rig, `midgard.camera`, the player's last view, the Camera editor.
- 5.7: the calendar core, clocks and body calendars, the Calendar dock.
- 5.8: environments, light models per world shape, the Environment editor, seasonal colours.
- 5.9 and 5.10: terrain (chunks, streaming, collision, water, materials, sculpt and paint), then cube-sphere terrain with hollow worlds.
- 5.11: world types, generation graphs, climate and biomes, object placement rules, the shared node-graph widget and the World Type editor, map projections.
- 5.11a: scenes in the project, exits and arrival points, changing scenes in the game, the Scene Tour sample.
- 5.12: navigation meshes (Recast and Detour), across terrain and joins, `midgard.nav`.
- 5.13: skeletons and clips (ozz-animation), GPU skinning, humanoid retargeting, animation graphs, the Animation editor, IK, first-person arms.
- 5.13a: the Asset Library on disk, its window, player, credits and organizing (collections, rename, move, keeping games working); 5.13b the Master Asset Library.
- 5.14: audio (miniaudio): sounds, 3D sound, music playlists, ambience, footsteps and the Audio panel.
- 5.15: weather types, the weather simulation, sky and light, falling precipitation, wet ground and snow, the survival groundwork, the Weather tab.
- 5.16: the player carried between scenes, steady memory, system space, leaving and landing.
- 5.17: the shader compiler, surface shaders, the Shader editor, live shader changes, the texture generator.
- 5.18: the World Tour sample and its automatic exit run; Phase 5 done, bar the phone checks.
- Added the Windows installer (midgard.iss, package.py --installer), builds 2 to 31, the Help guide and Help window (navigation tree, search, Save as PDF).


## Phase 6: Interface, input and worlds (2026-11-04 to 2026-11-23)

- 6.0: the UI engine (RmlUi) with Inconsolata and OpenDyslexic; stats, scores and counters; the HUD; compass and minimap; on-screen touch controls; the Menu editor with pictures for every state; ready-made screens (title, pause, settings, game over); splash, crosshair, menu pointer and menu music.
- 6.0b: picture textures for terrain, ground detail and distance, painting textures, the World Tour's ground textured.
- 6.1: the Input editor, input contexts, the touch layout editor, the player's controls screen, prompts.
- Full screen, island chains, beaches, the M map, portals, placements, gamepads (builds 70 to 80).
- World type biomes, the portal menu as a screen, Settings with VSync and Sounds.
- Stats looks and HUD groups; the tree-trunk collider and cylinder shape; Midgard's own bell sound.
- The night sky: turning stars, up to four moons with phases and moonlight.
- Several worlds per player (`midgard.worlds`), characters that travel between worlds (`midgard.character`), New World options and difficulty levels.
- Worlds, New World and Characters screens.
- Biomes from Skogr: variant, patch and near placements, cut-out leaves, fitted colliders.


## Phase 6.2: Interface designs (Menu Designer) (2026-12-06)

Live logging starts here. Work done with the Menu Designer in ImageTransmorgrifier (designs are `.itdesign` folders).

- Step 0, a spike on the plan (bake a design to PNGs and show them in RmlUi as 9-slice pictures): confirmed the approach and wrote down what it taught (sprite sheets, negative margins for shadows, text in spans, the baked scale). No files kept.
- Step 1: the editor imports a design into a project (editor/midgard_editor/ui_designs.py), checks its script's hash, adds Assets > Import Interface Design, and keeps designs in the project's `designs/` folder.
- Step 2: the baker draws every element in every state at the chosen UI scales, caches the pictures, and the cook packs them with a `bake.json` into game.pak, plus the artist's notice in the credits (editor/midgard_editor/ui_baker.py, cook.py); the engine validates the sidecar (engine/scene/src/validate.cpp).
- Step 3: screens name a design and a look per element; the engine reads `bake.json` (engine/core/include/midgard/ui_design.h, engine/core/src/ui_design.cpp) and writes the pictures into the screen's RML for buttons (engine/core/src/screen.cpp); `--screen-test` loads a design from beside the screen file. Commit fc82a0a.
- Step 4: panels and canvases (ba4c306); text boxes, text areas, lists, check boxes and option buttons, with a help section (c0939f7).
- Step 5: the Project Page's Interface design choice, a Look list per element in the Menu editor, the canvas preview baked in the background, and live reload in a playing game (e0c01ea; menu_editor.py, project_page.py, live_link.py, game.cpp, screen_preview.cpp).
- Step 6, sliders: IT build 10 now exports a slider's track, fill and thumb as separate layers. Read its spec and rendered the layers to check their boxes.
- Baked each slider layer as its own cropped PNG per state, with its place in the whole picture; the track and fill stretch along their length (ui_designs.py, ui_baker.py).
- Drew the slider in the engine as the control over a track, a fill and a thumb that follow the value (screen.cpp, screens.cpp, ui_design.h, ui_design.cpp); added slider to the kinds a look may name (menus.py).
- Progress bars are still not baked: Midgard's screens have none, and the cook says so.
- Wrote tests (engine/tests/test_screens.cpp, editor/tests/test_ui_baker.py) and a help paragraph (docs/help/Midgard_Help.md). Engine tests 454 of 454 pass. Committed as 9398c26.
- Problem found and fixed: the slider's baked size came out as a 36 x 36 square because boxes without a 9-slice were baked as squares; sliders now bake at their own default size.
- Problem found and fixed: a slice-position value in the first test was wrong by one pixel (the layer sits 7, not 8, above the centre line); corrected the test, not the code.
- Checked in screenshots at UI scale 1 and 2 (values 0, 0.5, 1, disabled, and a native slider).
- Not checked: dragging and hovering in a running game window (assumes the control is marked active while dragged); the editor's full test suite (ran to about 90% before the time limit, no failures); the disabled slider shows its fill through the see-through thumb.
- Step 7, the exit run: baked the whole FirstDefault design (88 pictures at scales 1 and 2) and drew every ready-made screen (splash, title, pause, settings, sounds, game over, worlds, new world, characters) with it through `--screen-test`, at desktop (1280 x 720) and a phone held both ways (844 x 390 and 390 x 844 dp at UI scale 2, with touch checks and safe areas). The portal menu and the controls screen were not run (the first needs the engine module, the second is made from a project's input actions).
- Problem found and fixed: on phones every list row was 42 dp tall (a finger needs 44) because the design's rule removed the minimum height; rows now keep 44 dp (engine/core/src/screen.cpp).
- Problem found and fixed: labels, the size readout and check box text were light on the design's cream panel and could not be read. The baker now works out a colour for text on a panel's body from its picture (`content_colour` in bake.json; editor/midgard_editor/ui_baker.py), the engine reads it (ui_design.h, ui_design.cpp) and uses it for text that names no colour; check box and option labels use the design's text colour for them (screen.cpp).
- Problem found and fixed: titles from the ready-made screens (34 pt) straddled the panel's header band; a text that starts in the band is now fitted to it (screen.cpp).
- Wrote tests (engine/tests/test_screens.cpp, editor/tests/test_ui_baker.py); engine tests 455 of 455 pass, the baker and design editor tests pass.
- Not checked: any of this in a running game window or on a real phone (only screenshots and the screen checks); the portal menu and controls screens; the game-written "said" lines keep the template's yellow, which is hard to read on cream (not seen filled in); the editor's full test suite again.

- Ran the two screens left out of the exit run, drawn from FirstDefault at desktop and on a phone held both ways: the portal menu (the engine's own default, from the engine module) and the controls screen (made from a throwaway project's 30 rebind buttons and labels). Both draw properly from the design; the pictures were looked at.
- (Fixed in the next run, below.) Found, not caused by the design: on phones the portal menu (470 dp tall) does not fit sideways or upright, and the controls screen does not fit upright (two columns of rows, 700 dp wide); the same screen checks fail with Midgard's own look (portal 1 and 2 problems, controls 15 upright). Phone sizes for these two screens are an existing gap.
- Found, left alone: the portal's labels ("Name", "Travel to") and title have colours of their own (light, yellow, violet) that are hard to read on the cream panel, and its list keeps a thin outline from its own style. An explicit colour wins over the design's, so they need new colours on the portal screen in the Menu editor.
- No code changed in this run. Not checked: a running game window or a real phone.

- Made the portal menu and the controls screen phone-sized, as the other ready-made screens are (340 by 330 dp, buttons and fields 44 dp high). The portal: the engine's default screen and the editor's fallback are rebuilt smaller, with the "Name" label dropped so the name field and Rename sit side by side, and the list at 120 dp (engine/core/src/screen.cpp, editor/midgard_editor/menus.py).
- Added a panel setting `scroll`: its contents scroll when they don't fit (engine/core/include/midgard/screen.h, engine/core/src/screen.cpp; a tick box in the Menu editor, editor/midgard_editor/docks/menu_editor.py; checked in menus.py). Such a panel is plain, never drawn from a design. The Controls screen's rows now sit in one (editor/midgard_editor/menus.py).
- Problem found and fixed: absolutely placed things were not clipped by a scrolling panel, so the rows spilled over the buttons. What a scrolling panel holds now sits in a box in the flow as tall as the lowest of it, which does clip and scroll.
- Checked: both screens, desktop and a phone held either way, pass the screen checks with FirstDefault; screenshots looked at (the controls rows clip and show a scrollbar; scrolling itself was not tried with a finger or wheel). Wrote tests (engine/tests/test_screens.cpp, editor/tests/test_input_editor.py); engine tests 456 of 456 pass; the editor suite passes (run in two parts for its length).
- Not checked: scrolling by touch or wheel in a running game; a game that has made its own Controls or Portal screen keeps its old layout (only new ones are made this size); the editor's compiled engine module still holds the old portal screen until it is rebuilt.

- Fixed the portal screen's hard-to-read text: its title, "Travel to" label and status line no longer carry colours of their own (the title and "Travel to" are bold, the status line italic), so they take the screen's light text on Midgard's dark panel and the design's body colour on a design panel (engine/core/src/screen.cpp). A game's own portal screen keeps whatever colours it was given.
- Also, for anything drawn from a design: a panel's, text box's or list's own fill, border and corner no longer show past the design's picture (this removed the thin dark outline round the portal's list and the violet edge round its panel); text styles are kept (engine/core/src/screen.cpp, test in engine/tests/test_screens.cpp).
- Checked: portal and controls screens, and all nine ready-made screens, desktop and phone, pass the screen checks; screenshot of the portal looked at. Engine tests 456 of 456 pass. Not checked: the portal in a running game; the editor's compiled engine module still holds the old portal screen until rebuilt.

- Fixed the status lines on the Worlds and Characters screens ("Renamed to ...", "Playing as ..."): they no longer carry a yellow colour of their own and are italic, so they read dark on a design's cream panel and light on Midgard's dark one (editor/midgard_editor/menus.py). Only screens made from now on get this; a game's existing screens keep their colours.
- Checked: screenshots of both screens with text in the lines, with FirstDefault and with Midgard's own look; the menus and worlds screens tests pass (26). Not checked: in a running game.

- Added the Project Page's **Design sizes** box for the sizes an interface design is baked at (it was only a setting in the project's config): type a list such as "1, 2" or "1, 2, 3" (0.5 to 4, up to four); a list that isn't one is put back; it is one undo step, greyed out when the project uses no design, and the Menu editor's preview rebakes when it changes (editor/midgard_editor/docks/project_page.py, ui_baker.py parse and show helpers). Added a test (editor/tests/test_design_editor.py) and a help sentence (docs/help/Midgard_Help.md).
- Checked: the design editor and baker tests pass (15). Not checked: the box in the open editor by eye; a cook at three sizes.

- Let the splash screen use an interface design: the game reads the package's design (its baked `bake.json` in game.pak) before the game loads and attaches it to the splash screen, so panels, buttons, sliders and the rest on a splash are drawn from it like any other screen (engine/scene/src/game_settings.cpp and its header, engine/runtime/main.cpp). Its pictures come from the package the way its other pictures do.
- Checked: wrote a test that the design is read from a package and that a package without one gives none (engine/tests/test_scene.cpp); engine tests 456 of 456 pass; a splash with a panel, texts and a slider drawn with FirstDefault through `--screen-test` (the same drawing code). Not checked: a real packaged game's splash while it loads; the ready-made Splash screen is only two texts, so it looks the same until a panel or other element is added to it.

- Mapped the design's tabs to element kinds (Midgard has no tab kind): a button's `look` may name a tab (it takes the button's rules: normal, pressed as the selected tab, disabled), and an option's `look` may name one too, so a row of options in one group is a strip of tabs, the chosen one drawn as the selected tab, the text in the design's colour for each state (engine/core/src/screen.cpp; the Look list in the Menu editor follows, editor/midgard_editor/menus.py). The option as a tab has an invisible radio button over all of it, so a click anywhere chooses it and the group stays one choice.
- Wrote an engine test and an editor test (engine/tests/test_screens.cpp, editor/tests/test_ui_baker.py); engine tests 457 of 457 pass; the baker, design editor and menus tests pass (38). Looked at a screenshot of three tabs (one chosen), a disabled one and a button as a tab with FirstDefault, and compared the chosen tab's pixels with the design's selected picture; the nine ready-made screens still pass their checks.
- Not checked: clicking a tab in a running game (the invisible radio button is assumed to take the click); a tab with a hover picture (FirstDefault's has none); a tab strip joined to a page below it.
- Fixed the disabled buttons' text colour: a disabled picture is see-through, so the design picks its text colour from the colour behind it (`params["background"]`, default light grey). The baker now works out the design's panel body colour (the average of its content area) and passes it for every disabled picture, so the text is dark on the cream (editor/midgard_editor/ui_baker.py). Pictures baked before are drawn again (their cache key changed).
- Wrote a test in editor/tests/test_ui_baker.py; the baker, design editor and design tests pass (25). Looked at an enabled and a disabled button on a FirstDefault panel: both readable.
- Not checked: a disabled button that sits on something other than a panel body (the screen's dark background, say) still gets text chosen for the panel colour; a design with no panel gets no background (the designer's default).

- Fixed the chosen list row's tint on a design: the design has no picture of one row, so the baker now borrows the default button's face colour (the average of its stretching middle) and its text colour, and writes them to `bake.json` as `selection`. The engine draws a chosen row in that colour with that text (it was Midgard's blue with a gold edge), and a row the pointer is on in the same colour as a tint. A design without them keeps the white tint (editor/midgard_editor/ui_baker.py, engine/core/include/midgard/ui_design.h, ui_design.cpp, screen.cpp).
- Wrote tests (engine/tests/test_screens.cpp, editor/tests/test_ui_baker.py); engine tests 458 of 458 pass; the baker and design editor tests pass (16). For FirstDefault the colour comes out copper (0.74, 0.40, 0.28) with light text; the nine ready-made screens still pass their checks.
- Not checked: a chosen row by eye (the screen test can't choose one, so only the colours and the generated rules were checked); a design whose buttons are very light or patterned, where the average face may not suit.

- Cleared the old lint debt: added the SPDX header to editor/midgard_editor/docks/difficulty_editor.py and fixed the 28 ruff errors (long lines, a nested `if`, an ambiguous name) in the Menu, stat look, world type, objects and Skogr import files and their tests, by wrapping or splitting lines only. The licence check and ruff both pass; 112 related editor tests pass. Not run: the whole editor suite and the engine tests (no engine files changed).


## Open items

- Phase 5: the phone checks, parked (optional; the checklist is below).

## Phase 5 phone checklist (2026-12-06)

Not run: this PC has no Android SDK/NDK, no `adb` and no phone attached. Sources: Phase5_Roadmap.md (the 📱 lines, section 2.6) and platforms/android/HANDOFF.md.

Before you start
- [ ] A phone with Android 10 or later, arm64, USB debugging on (only if you use `adb`).
- [ ] The two APKs from the latest green CI run (Android job): `HelloCube-android-arm64` and `Midgard-selftest-android-arm64`. Or export your own: Build > Export > Android package, and the self-test with `midgard-editor export ... --selftest`.
- [ ] Copy them to the phone and open them (allow installing from that source), or `adb install -r <file>.apk`.

Checks (write the result beside each)
1. [ ] HelloCube opens in landscape and shows the scene; Back quits; switching away and back keeps it running (HANDOFF "Verify" 2).
2. [ ] Open *Midgard Self-test*: it shows **SELF-TEST PASSED** in green (job system, identical data, Vulkan rendering, game package, Python). If it is red, note the failing check name. (5.0 and the first PASS screen)
3. [ ] Noise and chunk hashes match the desktop's, and chunk generation time is in budget (5.1, 5.7: "Chunk hashes match and generation time is in budget").
4. [ ] Material scene runs at the phone quality tier within the frame budget (5.3).
5. [ ] Characters check: 32 characters animated, with IK and skinned, within a frame (5.12).
6. [ ] Sound check: the device opens, 32 voices mix in budget at the right level; then in a game, sound plays correctly, with biome ambience and music crossfading (5.14).
7. [ ] Weather check: the heaviest rain at the phone tier within the frame budget (5.15).
8. [ ] The World Tour sample (5.18): it generates a world on the phone and you can walk it, with ambience and music, within budget ("All of it runs on your phone").

Menu designs (added by this log; not in the roadmap)
9. [ ] A game using the FirstDefault design: the title, settings, worlds and portal screens fit the phone held sideways; buttons and list rows are comfortable to touch (44 dp); text is readable on the cream panels, including disabled buttons.
10. [ ] The controls screen scrolls by touch; a chosen list row shows copper with light text; a strip of tabs, if used, changes on touch.
11. [ ] Safe areas: nothing sits under the camera cut-out or the rounded corners.

If anything fails: `adb logcat -s SDL SDL/APP AndroidRuntime DEBUG` shows the reason. Send the check number and what the screen said, and I will log it here and fix it.

## Android parked (2026-12-06)

- Decision: keep the Android code, stop treating it as a gate. Nothing was removed.
- CI: the `android` job keeps building (so it doesn't rot) but is `continue-on-error`, so a failure there no longer fails the run (.github/workflows/ci.yml).
- Plans: the "phone checkpoint passed" line in Phase5_Roadmap.md's definition of done is struck through (the 📱 lines in the milestones are now optional checks); platforms/README.md says Android is parked.
- Unchanged: the engine's Android branches, the phone quality tier, the editor's Android export, the phone-sized screens. The phone checklist above stays for whenever a phone is at hand.
- Not checked: the CI file change was not run (it needs a push); Phase6_Roadmap.md and midgard_plan.md still mention phone checks and were not reworded.
- Reworded Phase6_Roadmap.md to match: the 📱 phone checks (6.0, 6.0b, 6.1, 6.2 and later exits) are marked optional, the intro and the touch-controls and risk rows say Android is parked, and "phone check owed" became "optional phone check". Added a one-line status under Deployment in midgard_plan.md (the plan's own text is otherwise untouched). midgard_roadmap.md (the long design document) still describes Android as a target, which is still true, and was not changed.
- Added the "Android is parked" status to midgard_roadmap.md: a note at the top, the Phase 5 row, the Android row and the Q2 decision, the co-op and export exits (a mix of Windows, Linux and Android players; the six builds), the Phase 5 owed-checks line, the decisions list and the device-testing line. The design text itself (Android as a target, join-only, the phone checks) was left as it is.

## CI, 2026-12-07

- The push's CI run failed in five places; none came from the Android parking. clang-format: fixed (formatting only, 22 engine files).
- The image tests `hud_desktop`, `hud_phone` and `touch_landscape` failed because their reference pictures were older than the HUD's rework in "Stats looks and HUD groups" (Build 82, c0b0edc: groups at nine places changed where the text sits by a few pixels). Looked at the CI pictures (made by lavapipe, the CI's own software Vulkan): the HUD is right, so they became the new references (engine/tests/images/).
- Still failing, not looked into: `terrain_textured` and `terrain_textured_phone` (7 to 10 percent of pixels differ, by up to 31 levels; they failed the same way on 2026-11-13) and two editor tests that get nothing from the Asset Library on CI (`test_the_grounds_textures_are_sent_to_the_views_once_each`, `test_a_placement_rule_places_a_model_from_the_asset_library`; both operating systems).
- Not checked: that the three new references pass on CI (needs the run).
- Second CI run: the HUD and touch_landscape references passed; `touch_phone` was a fourth scene with the same stale reference (the same HUD text shift), now replaced the same way. clang-format still failed on one line of engine/tests/test_scene.cpp: files on this Windows disk have CRLF line endings, and clang-format breaks a line after a raw string differently for CRLF than for the LF files CI checks out. Fixed by formatting the engine files as LF (only that file changed in the repository). Lesson: format engine files as LF (strip carriage returns first), or the local check can pass while CI fails.
- The two editor tests that failed on CI (`test_the_grounds_textures_are_sent_to_the_views_once_each`, `test_a_placement_rule_places_a_model_from_the_asset_library`) need the compiled engine module (it encodes textures to KTX and makes an object's parts from its glTF), which CI's editor jobs don't build. They passed here, where it is built. Marked both `@needs_engine` like the others in the file (editor/tests/test_world_type_editor.py), so CI skips them. Cost: CI no longer runs these two anywhere; running them there would need the editor jobs to build the engine module.
- The image tests `terrain_textured` and `terrain_textured_phone` had never passed on CI: they were added in 6.0b (Builds 58 to 61), after the last green run (2026-11-11), with references that were not made by CI's software Vulkan. The pictures look the same; the differences (7 to 10 percent of pixels, up to 31 levels) are scattered in the fine grass stripes near the camera, the kind of difference between graphics drivers. Replaced both references with CI's pictures (engine/tests/images/). Cost: a local render on a real GPU may now differ from them by about the same amount.
- Not checked: that both references pass on CI's x86_64 and arm64 runners (needs the run; the two runners differed from each other by about 30 pixels).

## The portal menu and the design (2026-12-07)

- Found by the user in the running game (build 92): the portal menu ignored the interface design and was not in the Menu list. Cause: with no screen of its own, the game used Midgard's built-in portal screen, which is not one of the scene's screens, so the design was never attached to it; and a project only has a portal screen once someone adds one. My earlier portal checks drew the built-in screen's JSON as a screen test, which is why it was missed.
- Engine fix: `Game::portal_screen()` (the project's portal screen, else Midgard's) carries the game's design; the runtime uses it (engine/scene/src/game.cpp, engine/runtime/main.cpp). Test in engine/tests/test_scene.cpp.
- Automatic portal screen: choosing an interface design on the Project Page adds a Portal menu screen to the project if it has none (`menus.ensure_portal`), so it is listed and editable. It is not taken away by choosing "None", and an undo of the design choice does not remove it. Test in editor/tests/test_design_editor.py. Existing projects with a design already chosen get theirs the next time a design is picked, or from New screen > Portal menu.
- Checked: engine tests all passed (458 cases; this line first said 459, which was a miscount), editor tests for the design editor, menus and baker (39). Not checked: the portal in a running game with the design (that is the user's check); the new build is not packaged or installed yet.

## The HUD's stat bars and the design (2026-12-07)

- Found by the user in the running game: the stat bars on the main HUD ignored the design. Cause: the HUD is not a screen (it is Midgard's own document, resources/hud.rml, with a data model), so it never had the design attached; and the baker skipped the design's progress bars ("Midgard's screens have none").
- Baker: a progress bar is now baked in layers like a slider (track and fill, normal state only, at 260 x 20 so the bar is thin like the HUD's), so the cook puts them in the game (editor/midgard_editor/ui_baker.py). Cost: 2 more pictures a scale.
- Engine: `hud_bar_rules` and `hud_bar_images` (midgard/screen.h) turn the design's default progress bar into rules for the HUD's `.track` and `.fill` (the fill held inside the track by the picture's own margins, the track's padding), `Hud::set_design` shows the HUD again with them (engine/ui/src/hud.cpp), and the runtime passes the game's design each frame, so one the editor changes shows at once (engine/runtime/main.cpp, `Game::design()`). A design with no progress bar leaves the HUD as it was. A new test option `--hud-design <folder>` draws `--hud-test` with a baked design in a folder.
- Seen with FirstDefault at UI scale 1 and 2: the three bars are the design's wood bars, thin, with the fill stretched to each stat's share. Test in engine/tests/test_screens.cpp, and the baker test counts the two pictures.
- Trade-offs: the stats' own bar colours (red health, and the like, from the Stats editor) are not used on a design's bar, as the fill is the design's picture; and in FirstDefault the fill and track are both copper wood, so the share is only a seam and a slight shade: that is the design's own progress bar (a contrast question for the designer in IT).
- Not checked: the HUD in a running game with a design (the user's check); the phone-held HUD with bars; a design whose progress fill is a different colour; the image tests for the HUD scenes on CI (no design there, so unchanged).

- Checked by the user in a running game (build 93, 2026-12-07): the portal menu is drawn from the interface design. The HUD stat bars and the other running-game checks are still to be reported.
- Checked by the user in a running game (build 93, 2026-12-07): the HUD stat bars are drawn from the design; hover, focus and drag work on all the controls (sliders included); the controls screen scrolls; a chosen list row shows as the design's. Still to be checked: clicking a tab, and the Menu editor's preview and live reload.

## The HUD over a shown screen (2026-12-07)

- Reported by the user (build 93): with the Menu editor's Show in Game, the game's own UI pops up over the displayed screen when the game window loses focus (the user then works in the editor).
- Cause found, by reading the code (the focus itself was not reproduced; nothing in the engine reacts to the window losing focus except freeing the mouse): the HUD is made again whenever its design is set, and `Game::set_design_data` made a new design every time the editor sent one, which it does with every screen change. A made-again HUD document is opened last, so it was drawn over the screens, instead of under them as it is first made.
- Fix: the made-again HUD goes to the back (`PushToBack`, engine/ui/src/hud.cpp), and `Game::set_design_data` keeps the design when the same one is sent again, so nothing is made again for nothing (engine/scene/src/game.cpp). Two tests: the HUD stays under a shown screen after `set_design` (it failed without the fix, as run), and the same design is kept (engine/tests/test_ui.cpp, test_scene.cpp). Engine tests 460 of 460 pass.
- Not checked: in the editor with a running game (the user's check, needs a new build). If the pop-up still happens, it is something else (what exactly pops up, and the screen shown, would help).

## Default fonts (2026-12-07)

- Asked for by the user: project-wide default fonts on the Project Page, separate for Menu captions, Menu text, Entry boxes (line edit and text box) and Status values (numbers). Fonts were per element only (Menu editor) or per stat look (Stats editor); the default was Inconsolata, fixed in the base stylesheet.
- Meaning I gave them (not spelled out by the user, so worth a look): captions = text on buttons, check boxes and option buttons (tabs too); text = text elements and the rows of lists; entries = text boxes and text areas; values = the HUD's stat values and numbers (the stat's name keeps its own look or the HUD's). An element's own font, or a stat's own look, always comes first. The compass, notes, timers and prompt keep Inconsolata.
- Settings: `fonts` in the game settings (`captions`, `text`, `entries`, `values`; "", Inconsolata, OpenDyslexic or an Asset Library font) on the Project Page, one undo step each (editor/midgard_editor/docks/project_page.py, menus.py). Engine: `DefaultFonts` (midgard/screen.h), read by game_settings.cpp, attached to every screen by `Game::attach_design`, applied in `screen_rml` and `screen_fonts`, and the HUD values use `fonts.values` where a stat's value look picks no font (engine/runtime/main.cpp). The splash screen gets them too.
- Travels with the game: the cook packs the Asset Library fonts the defaults name; the live link sends their folders (screens.put and settings.put), so the running game under the editor follows a change at once; the Menu editor's canvas passes them to the preview as `default_fonts`; the cook warns of a font that is missing or that Midgard doesn't have.
- Tests: engine/tests/test_screens.cpp, test_scene.cpp (engine tests 461 of 461 pass), editor/tests/test_menus.py (53 editor tests in the menus, design, baker and stats files pass). Looked at a screen test with OpenDyslexic for captions and text and Inconsolata for the entry box.
- Not checked: in a running game and under the editor's live link (the user's check, with a new build); the HUD's values in a game (only the code path; no test of it); the editor's compiled engine module needs rebuilding for the canvas to show the defaults.
- Changed at the user's request (2026-12-07): a list takes the Entry boxes font (it was the Menu text font), so lists look like text boxes. Menu text is now text elements only. Changed in `default_font_for` (engine/core/src/screen.cpp), the Project Page tips (menus.py), the Help and the test.

## Android removed (2026-12-07)

- Asked for by the user: remove all Android support. Done in three steps (commits): the editor's export, then the engine, build, tools and CI, then the docs.
- Editor: `android_apk.py`, its tests, the Android target and APK signing in the exporter, the export dialog's Android package and signing rows, the `--selftest` and Android `--target` of the command line, the World Tour's "On your phone" checklist section, and the `cryptography` dependency (it only signed APKs; also gone from third_party.json and CI).
- Engine: every `__ANDROID__` block in `engine/runtime/main.cpp` (logcat, error box, APK package copy, unpacking Python, forced full screen, Back button, touch default); the Android branches of `engine/CMakeLists.txt` (the server, bench and glslang are now built everywhere); the quality default (Desktop everywhere); `android` is no longer a manifest `os` (code and schema); the `android-arm64` presets; `tools/make_template.py` and `tools/setup_python.py` lose the APK and Python-for-Android parts; the CI Android job and its self-test APK upload; `platforms/android/`.
- Kept on purpose: touch controls and the touch layout dock, the phone quality tier and phone previews and their image references, the 1/2/3 design sizes, the window background/foreground handling (generic SDL), and `vulkan_required` in the self-test. The ktx overlay port keeps its upstream `!android` line.
- Docs: README, CONTRIBUTING, the Help, platforms/README and midgard_plan.md updated; midgard_roadmap.md and the two phase roadmaps carry a note at the top that their remaining Android text is design history (not rewritten line by line).
- Checked: Windows build and all 461 engine tests pass; the editor's export, icon and World Tour tests pass; ruff, clang-format and the licence check are clean. Not checked: Linux builds (CI will).

## 6.2 marked built; 6.3 planned (2026-12-07)

- Audit: milestone 6.2 (worlds and characters) was already built (worlds and `world.json`, New World, several worlds per player, characters that travel, the Difficulty editor and modifiers, the Worlds, New World and Characters screens, with engine and editor tests including switching worlds and keeping each as it was left). Phase6_Roadmap.md now marks it built. Its exit has not been played by hand in a running game: owed.
- Wrote the 6.3 (Save and load) plan into Phase6_Roadmap.md: what exists, a slot design, three decisions for the user (does loading roll the character back, what a migration is, slots per world or per player), seven steps (about 7 to 9 days, an estimate), tests and risks. Nothing built yet.

## 6.3 step 1: the slot store (2026-12-07)

- The user agreed to all three decisions: loading rolls the character back (a slot holds the character), migrations are designer-listed steps plus an optional Python `migrate(state)`, slots belong to a world.
- Built `engine/scene/include/midgard/save_slots.h` and `src/save_slots.cpp`: `write`, `list`, `find`, `remove`, `restore`, `character`, `thumbnail`. A slot is a folder `slots/<id>/` in the world's folder with `save.json`, a consistent copy of `world.db` (SQLite's backup API), the character (reusing character_save's file) and an optional `thumb.png` (the bytes are handed in; step 3 makes them). Kinds: auto (newest N kept), quick (one, replaced), manual (named, written over by id), before-load (made by `restore`, so a load can be undone once). Ids are checked (lower case, digits, dashes), so a script can't reach outside `slots/`. A slot is built beside its place and renamed in; leftovers of a crash are tidied at the next write (a half-made one goes, a slot moved aside comes back).
- `world.db` gained a `meta` table with `save_format` (1; an older world is stamped 1 when opened); `WorldSave::save_format()`. A slot from a newer format is refused and the world left as it was. Migrations (step 6) are not built.
- Decisions made in the code, worth a look: a damaged slot is left out of `list` and said (the plan's step 5 says the screen disables a damaged slot; it can't, if the list omits it. Step 5 will decide: show it greyed out, or leave it out); order is newest first by time, then by a counter across the world's slots.
- Tests: `engine/tests/test_save_slots.cpp` (5 cases: a round trip with character, thumbnail, place and state; load and undo of a load; autosave rotation; quicksave; manual naming, writing over and deleting; damaged and half-made slots; a newer format refused). Engine tests: 466 of 466 pass; clang-format clean. Not checked: Linux (CI), and nothing in the game uses the store yet (step 2).

## 6.3 step 2: saving in the game (2026-12-07)

- `Game` (engine/scene): `slots()`, `save_game(name, replace)`, `quicksave()`, `autosave()`, `autosave_on_quit()`, `load_slot(id)` (done at the next update, like switching worlds), `delete_slot(id)`, `save_error()`, `play_seconds()`, `set_thumbnail_source()` (for step 3) and `take_save_events()`. A save writes the world and the character to disk first (as quitting does), then the slot. A load keeps the world as it is as "before-load", puts the slot's state in place, writes the slot's character back to the player's characters folder and plays as them (so a load rolls the character back, as agreed), then starts the game again as `switch_world` does.
- Play time is counted while no pausing screen shows and kept in the world's saved state (`play_seconds`), so each slot knows it and a load restores it.
- When the game saves by itself: on arriving in another scene (after the fade, so the new scene is whole), every `autosave_minutes` of play, and on quitting (the runtime's GameSource destructor). New `saves` game setting (`SaveSettings` in game_settings.h): `autosave_room_change`, `autosave_minutes` (default 5; 0 off), `autosave_quit`, `keep_autosaves` (3; 1 to 20), `quicksave`, `manual_slots` (10; 0 to 100), `thumbnails`. The Project Page's Saves section (step 4) will edit them; until then they are defaults, or set in the JSON.
- Scripts: `midgard.save` (`save`, `quick`, `autosave`, `load`, `slots`, `delete`, `on_saved`, `on_loaded`), documented in schema/midgard.pyi and the Help. The slot written to make "before-load" is not an `on_saved` event. A script that registered `on_loaded` hears it again only if it registers in `on_start` (the game starts again after a load). Not done: `on_saved`/`on_loaded` callbacks aren't renewed when a script file is edited and reloaded (the time callbacks are).
- Decisions in the code worth a look: manual saves are refused with a message when every slot is used (the player writes over or deletes one); quicksave is refused when the setting is off; an autosave never fails the game (a failure goes in `save_error()`, which nothing shows the player yet).
- Tests: `engine/tests/test_scene.cpp` (two cases: named, quick and autosave, load rolling the world and the character back, undoing a load, writing over, deleting; the settings' limits, autosave on a change of scene, on the timer, on quitting, and turned off), `editor/tests/test_save_script.py` (a script saving, listing, hearing and loading). Engine tests 468 of 468; the script, Help and stub tests pass; ruff clean. Not checked: Linux (CI); in a running game by hand (there is no screen or key for saving until step 5).

## 6.3 step 3: thumbnails (2026-12-07)

- Renderer: `request_capture()` and `take_capture()` copy a frame for the game from a window too (the swapchain is made with TRANSFER_SRC where the GPU allows it). The copy is made inside the frame's own commands into a host buffer, and the picture is handed over once that frame's fence says the GPU has finished with it (a frame or two later), so the game never waits. Offscreen renderers give their last frame at once. `render::thumbnail_png()` scales a capture down (a box average, never up, the shape kept) to fit 320 x 180 and encodes a PNG (stb_image_write). A swapchain that can't be copied from gives no picture.
- Runtime: while the world is in view (`Game::world_in_view()`: a world kept, no modal screen, no portal menu, no change of scene) it asks for a capture every 3 seconds, and sooner (after 0.3 s in view) when the scene is not the one the last picture was of. The newest picture is handed to `Game::set_thumbnail_source`, which gives it to a slot only if it is of the scene the player is in. Nothing is captured while a menu covers the world, so a manual save made from a pause menu has the picture from before the menu opened.
- The autosave for a change of scene now waits 0.75 s of play after the player arrives (`Game::kArrivalSaveDelay`), so its picture is of the new scene, not the old one.
- The picture includes the HUD (the finished frame is copied, not the world before the HUD is drawn). Decision for the user: a clean world without the HUD would need a copy taken before the UI pass; say if the HUD in the pictures isn't wanted.
- Looked at: a short windowed run of a game under this machine's GPU (NVIDIA), with a script saving after two seconds: the manual slot and the autosave at quit both have `thumb.png`, 320 x 180, colours right (not red/blue swapped), the HUD, compass and minimap in them. Not checked: the Vulkan validation layer on the windowed capture (it isn't installed here; the offscreen path runs under it in CI), other GPUs or swapchain formats, Linux (CI is down).
- Tests: a renderer case in `engine/tests/test_ui.cpp` (the capture equals the frame; one at a time; the PNG's size, the shape kept, no upscaling), a game case in `test_scene.cpp` (a slot takes the picture the runtime has; none when empty or turned off; not in view during a change of scene), and the arrival autosave's delay in the settings case. Engine tests 470 of 470 pass.
- Changed at the user's request (2026-12-07): the picture is of the world alone, without the HUD. A windowed capture frame now draws the tone-mapping pass a second time into an image of its own (`capture_pass`, with the same pipeline as the post pass), before the UI and overlay are drawn, and copies that image; the swapchain is no longer made with TRANSFER_SRC and isn't copied. The cost is one extra full-screen pass on the frame that is captured (every few seconds). Looked at the picture from a windowed run: the cube and ground only, no HUD, compass or minimap. An offscreen renderer's capture is still its last frame as drawn, with the UI. The Help says so.

## 6.3 step 4: the Saves section on the Project Page (2026-12-07)

- New `editor/midgard_editor/docks/saves_editor.py` (`SavesOptions`) and a "Saves" heading on the Project Page after Difficulty: autosave on arriving in a scene, autosave on quit, autosave every N minutes (0 = never), autosaves kept (1-20), save slots (0-100; 0 = the player can't save by hand), the quick save slot, and pictures on/off. They are the `saves` object of the game settings, which the engine already reads and clamps; only values that differ from the default are written, and the key goes when all are default. Each change is one undo step. The editor's clamps match the engine's.
- Not bound: quick save has no key yet (the label says "a quick save slot"); keys and the Save/Load screens are step 5.
- Tests: `editor/tests/test_saves_editor.py` (defaults write nothing, changes keep only differences, undo restores, clamping).

## 6.3 step 5: the Saves screen and the pause menu's buttons (2026-12-07)

- One screen does both Save and Load (role `saves`, binds `saves:list`, `save:name`, `save:details`, `save:thumbnail`, `saves:said`; actions `save_slot`, `load_slot`, `delete_slot`, `quicksave`), as the Worlds screen does for worlds. The roadmap's "Save and Load screens" are this one screen; the pause menu has Quicksave and Save / Load (opens it).
- Game: lists the world's slots (name and UTC date; "newer game" marked), chooses one, shows its details (saved, played, scene name, character) and picture, counts damaged slots said when none is chosen. Save writes over the chosen manual slot when the Name is empty or its own, else a new slot; errors are said ("Couldn't save: all 10 save slots are used..."). Load closes the pause, Saves and Settings screens and the world loads at the next frame. Delete asks twice. Save and Quicksave are greyed from the Saves settings.
- The picture: the Saves screen's image element is given the chosen slot as `slot:<id>@<seq>`; Screens loads it through the same image loader as other pictures (the runtime's `ui_image` reads the slot's `thumb.png`) and sets the element's decorator.
- Editor: the Saves template (340 x 330 dp, fits a phone sideways: the checks pass at all three sizes), the pause template now has Quicksave and Save / Load (two buttons a row, still 330 dp), the Menu editor's binds and actions, the role. A pause menu from the template brings a Saves screen. Existing projects' pause menus are not changed.
- Note for builds: the editor's cook check uses the `_midgard` module, which must be rebuilt with the engine (the runtime target alone leaves the old one, which refuses the new actions).
- Not done: a by-hand look at the Saves screen in a running game with a picture (the engine test covers the lists, buttons and the picture's name; the picture's drawing in RmlUi is untested); quick save/load keys; a damaged slot is counted, not listed.

## 6.3 step 6: save migrations (2026-12-07)

- Engine: `midgard/save_migrate.h` (`apply`, `gaps`, `upgrade_database`): the steps rename, default, drop (names ending in `/` are groups) and script, run a format at a time on the world.db `state` rows in one transaction (`meta.save_format` set), or not at all. `saves.format`, `saves.oldest` and `saves.migrations` are in the game settings (parsed and clamped like the rest).
- A slot of an older format: `save_slots::restore` now takes the game's format and an `upgrade` callback. It keeps the slot as it was in `slots/<slot>/before-<format>/` (once), brings a copy of its world.db forward (`world.db.upgrading`), and only a whole one goes into the world; a failure leaves the world as it was. A slot of a newer format is refused untouched (new `SlotRequest::format`; the slots the game writes carry its format).
- A world last played by an older version is brought forward when opened (`Game::prepare_world`: a copy `world-before-<n>.db` kept first); one from a newer version is not played (the game stays in the world it was in and says so, instead of resetting half way as a throw from `switch_world` would have). A world made now takes the game's format (`WorldSave::open(..., format)` stamps it only when world.db is new).
- The "script" step: `scripts/migrations.py` `migrate(state, from_format)` through `script::run_migration`; the runtime starts Python for it when the world is opened (before any scene script), the same interpreter the scripts then use.
- Editor: the Saves section has Save format, Oldest format and a steps table (From, Step, Name, To / value), each edit one undo step; the cook warns of nothing that saves, formats with no migration, migrations that never run, and steps missing names or `migrations.py`. Help has a section.
- Tests: `engine/tests/test_save_migrate.cpp` (steps, chain, whole-or-nothing, slot restore with the copy, a newer slot untouched), a game case in `test_scene.cpp` (world and slot brought forward, newer world and slot refused, no way forward said), an editor test running a real `migrations.py` through the runtime, and editor tests for the table and cook checks.
- Not done: a character's saved data (stats, look) isn't migrated: only the world's state; a load whose migration fails after the screens closed says why only through `save_error` (nothing shows it yet).

## 6.3 step 7: the exit, and 6.3 built (2026-12-07)

- `editor/tests/test_world_tour.py::test_the_exit_of_6_3_the_tour_saves_loads_and_brings_an_older_save_forward` runs the World Tour as the game: a change to the Archipelago autosaves (in that scene, format 1) and a manual save is made there; a later game (same world folder) loads the manual save and comes back in the Archipelago, with the "before-load" slot kept; then a build with save format 2 and a migration (a default value) loads the old slot: the world and the slot are brought forward, a copy of the world (`world-before-1.db`) and of the slot (`before-1/`) are kept, the slot itself still says format 1, and the old copy lacks the new value.
- Run headless, so the saves have no pictures there; the pictures were looked at in the windowed runs of steps 3 and 4 (world alone, no HUD). Not looked at by hand: the Saves screen in a running window.
- Open from 6.3 (small): a load whose migration fails says why only in `save_error`; no screen shows it. Quick save and load keys aren't bound. A character's own data isn't migrated. Nothing from 6.3 is pushed; CI hasn't run on any 6.3 commit (Linux builds and the lavapipe image tests are the risk, as after the Android removal).

## Build 97, and the 6.4 roadmap (2026-12-07)

- Build 97 packaged (`tools/package.py --installer`: engine, editor, `Midgard-Setup-0.1.0.97.exe`) and installed over build 96 (silent install; 0.1.0.97 shows in the uninstall list). It holds all of 6.3 and the Android removal. CI on `87b2b99` was green on all eight jobs (arm64 Linux needed two re-runs: a KTX download failed with an HTTP/2 stream error while the dependency cache was cold).
- `Phase6_Roadmap.md` 6.4 (Localisation) now has its roadmap: where we are (a `string` table used only for the title, scene names and the Calendar; the rest is literal), the design (keys, packs, an own small message reader, fallback, fonts, pseudo-localisation, the editor, the in-game Language list and *Export strings*), four decisions for the user, seven steps (about 12 to 15 days), tests and risks. Nothing built yet.

## 6.4 Localisation, built (2026-12-07)

All seven steps, in order, each run through the engine and editor suites:

- **1 Keys:** `strings.h` (about 60 engine messages, each with a key, English, a note and `{placeholders}`), `Game::tr/translated/set_language_strings`, screen text and stat and difficulty names looked up by key, the editor's `localisation.sync` keeping the project's string table in step at cook, a cook warning for scripts' typed `notify`/`set_text`. Found: the step-1 runtime build had never compiled (a missing include; the engine tests don't build the runtime).
- **2 Packs and messages:** `messages.h` (placeholders, plural, select, escapes; plural rules for 40 languages), `language_pack.h` (PO and CSV, folders, the missing / unused / broken report), the profile's language (else the system's), `midgard.text/language/languages/set_language`.
- **3 Pseudo-localisation:** built-in `pseudo` language, `--language`, the Menu editor's checkbox; it found three buttons too narrow, widened.
- **4 The Localisation panel:** table of keys, status per cell (a changed English needs review), filter, search, PO and CSV import and export, undo, Draft with Assistant. Found: announcing every key from `sync()` redrew the start page for each, crashing a full test run; it now says it once.
- **5 In the game and the export:** the Language screen (Settings' Language button, Use, Export Strings), the cook copying `languages/` and writing the `translations/` kit.
- **6 Fonts:** `font_glyphs.h` (a cmap reader), a pack's own font in place of the defaults (checked in a screenshot), the glyph check in the game, the panel and the cook, right-to-left packs refused.
- **7 Exit:** the World Tour's screens fit pseudo-localised at every preview size; a player's pack in their own folder changes the text, the gaps and mistakes show English, the choice is kept.

Open items (for the housecleaning): the World Tour's scripts still show typed text (the cook warns); no font fallback chain (a missing character is a box); right-to-left is refused, not supported; a screen element that names its own font keeps it in every language; the Language screen is a template, not looked at in a running window; designer text with a plural has no per-screen way to give the count.

## Housecleaning 1: Ad Astra hung on the splash screen (2026-12-07)

A project with one Skogr biome (spruce every 1.58 m, 70 % cover, 300 m reach: tens of thousands of trees) showed the splash screen for nearly two minutes, then the game exited with "the physics world is full" (the Jolt world holds 65,536 bodies; each tree has up to three).

Two causes, both in the placed objects (world type placements):
- **Quadratic start-up.** Each placed instance searched every entity (`Scene::find` for its id, `expand` for old parts, `remove_entity` for children) and every body (`ScenePhysics::rebuild` pruned them all). Now `Scene` keeps an id index (`find` is O(1); an instance's parts are found by their `id/N` names), placed instances are made with `put_new_entity`/`ScenePhysics::add_instance`, and removed with `remove_entity(id, true)`. Ad Astra starts in 2 s (it took 1 min 43 s to fail).
- **No limit.** `PlacedObjects::kMaxInstances` (10,000) now bounds what is kept: nearest tiles first, farther ones leave to make room as the player moves, a very thick tile is cut short at 15,000. A full physics world is no longer fatal: the rest are drawn without collision and the runtime says so once.

Not fixed (for the list): the editor's Import Skogr Biome froze the window for about a minute (`objects.cook_object` on the UI thread while the viewport sent each object); the imported spacing and reach (300 m) are Skogr's, so a forest this thick shows only its nearest ~100 m; the first frame at the start was dark (not looked into).

## Housecleaning 2: Skogr biome ground import (2026-12-07)

- **The editor freeze on Import Skogr Biome** (the viewport made every placed object on the UI thread): objects are now made on a worker thread and sent as they are ready; `ObjectCache` is safe to fill from a thread.
- **CI failures** of the last two pushes: two Localisation panel tests need the engine's string table and CI's editor job has no built engine; marked `needs_engine`. Lesson: run the editor suite with `engine.module` forced to None (it takes two minutes) before pushing.
- **Skogr `ground` block** is now imported: colour and normal pictures copied into `textures/skogr/<biome>/` (tint, normal strength and green flip worked into the copies with Pillow), set as the ground texture on a world-type biome of the same name, else on the Grass layer (and Dry grass if it has no texture), with Skogr's tile size. Checked end to end on a scratch copy of Ad Astra: a checker as the ground picture shows on the forest floor. Rock, sand and snow are left alone (the note says so).

## Build 98 (2026-12-07)

- Packaged (`tools/package.py --installer`) and installed over build 97 (silent; 0.1.0.98 in the uninstall list; Midgard wasn't running). It holds all of 6.4 Localisation, the placed-objects fix (a thick Skogr forest starts in seconds and keeps to 10,000 instances), Import Skogr Biome no longer freezing the editor, and the Skogr ground pictures.
- CI: `1140d7b` (the test fix) green on all eight jobs. The run for `8c7c497` (the ground import) was still to report when this was written.

## Menus 1: every menu at project start, and deleting one is safe (2026-12-07)

- `menus.populate(project)` adds every ready-made screen the project lacks, wired (13: Splash, Title, Worlds, New World, Characters, Pause, Saves, Settings, Controls, Sounds, Language, Game over, Portal menu), the splash and title saying the game's title; screens it has are left alone. The New Project dialog and the World Tour call it (the tour gains the portal screen). **Ad Astra** was run through it (it had only a Splash; its database was backed up beside it as `Ad_Astra_backup_before_menus`).
- Deleting a menu: a button that opens one that isn't there already did nothing in the engine; now every `midgard.ui` call on a missing screen is a silent no-op (show, on_click, on_change, click, set_text/text, set_list/selected, value/set_value, enabled/set_enabled), while a typo'd *element* on a real screen still raises. The cook no longer warns about a button opening one of the standard menu ids (`scr_title`...); a made-up target still does. Adding the menu back from its template restores the links (same id).
- Tests: populate and delete (editor), the script calls on a deleted screen (through the real runtime), the World Tour's roles.

## Housecleaning 3: the World Tour's scripts speak by key (2026-12-08)

- The coin, bell and fire pit scripts showed typed text (the cook warned). They now call `midgard.text("tour.coin")`, `midgard.text("tour.bell_rung", count=n)` and `midgard.text("tour.too_hot")`; the three keys are in the tour's string table (so the Localisation panel lists them and a pack can translate them). The English is unchanged (the runtime tests read the notes). The tour's cook test no longer ignores the "a translation can't change it" warning.

## Housecleaning 4: keys for control names and touch labels (2026-12-08)

- A control's name (`action.<id>`) and a touch button's label (`touch.<id>`) now have keys: `localisation.collect`/`sync` list them (prefixes owned by sync), and the game uses them where the player reads them: `Game::action_name` (a prompt with no key: "Press Jump") and `Game::touch_layout` (labels through `translated`, so the touch buttons follow a language change at once; the runtime sets the layout every frame).
- Not needing keys: HUD group names (the engine never shows them, only the editor does) and the templates' text (it becomes a screen's text, keyed as `screen.<id>.<element>` once the screen is made). The Controls screen's row labels stay keyed as screen text.

## Housecleaning 5: the Saves date is a message (2026-12-08)

- A save's date and time (the Saves screen's details and its list) came from a fixed `YYYY-MM-DD HH:MM`. They now come from the engine message `engine.saves.when` (`{year}-{month}-{day} {hour}:{minute}`, plus `{hour12}` and `{ampm}` am/pm for a 12-hour clock) through `Game::when_text`, so a pack can write dates its own way; the English is unchanged and an unreadable time is shown as it is. (First written as UTC, saying a time zone needed more work: wrong, see below.)
- **Local time:** the date is now shown in the player's own time zone, asked of the operating system (`localtime_s`/`localtime_r` on the save's UTC stamp, so daylight saving is right; saves still store UTC). The Saves details no longer say "UTC". `Game::set_utc_offset` fixes an offset for tests (across midnight and a new year, ahead and behind).

## Housecleaning 6: the Language and Saves screens, looked at (2026-12-08)

- Both ready-made screens drawn by the runtime itself (`--screen-test`, over the World Tour's cooked package) at desktop 1280x720 and phone sideways 1170x540: nothing overlaps or is clipped, the panels are centred, buttons are finger-sized. Not done: a click-through in a real window (no GUI driver here); the Language screen's list and the Saves screen's thumbnail and details were empty in the test, since the test fills no data.
- Finding (not changed): the Saves list is 72 dp high and shows about one and a half saves at a time (it scrolls). A taller list would need the thumbnail row or the name field made smaller; left for whoever redesigns the screen with the Menus work.

## Housecleaning 7: a language's font is a fallback (2026-12-08)

- A pack's font is now also registered with the UI as a **fallback face** (`Ui::add_font(..., fallback)`, set for `lang:` fonts in `load_fonts`), so an element or stat that names its own font (Inconsolata, OpenDyslexic, a Library font) still shows the pack's characters where its font has none, in place of a box. Checked by eye with a Korean pack (Malgun Gothic): before, three lines (default, OpenDyslexic, Inconsolata) were all boxes in a screen-test; in the game, with the pack, all three show Hangul.
- Found on the way: the HUD's number text asked RmlUi for the family `lang:ko` (`text_style_css` only turned `ui:` fonts into the loaded family name), so a pack's font was never used on the HUD and RmlUi logged "No font face defined". `lang:` fonts now map to their family too (test in `test_stats`).
- Not a full chain: the faces tried, in order, are the element's, then Inconsolata, then each language font loaded this run; a second language chosen in the same run adds its font after the first.

## Housecleaning 8: the dark first frame of Ad Astra (2026-12-08)

- **Cause found.** The first frame was nearly black because the spawn point stood among spruce trunks (0.35, 0.69 and 0.94 m from the player: the rule is 1.58 m spacing at 70 % cover): their capsule colliders overlapped the third-person camera's sweep at once, so the camera sat at the player's head (reach 0) and saw the inside of their model. Checked three ways: the same project cooked with its placements removed gave a clear view; the dumped camera was at the player's position with trees and 1.8 m behind without; and with the fix it is 1.8 m behind again. (Not the light: the start is also pre-dawn, see below.)
- **Fix.** `PlacedObjects::keep_clear(point, radius)`: nothing is placed within 4 m (`Game::kStartClearing`) of the ground under where the player starts and under each Arrival, set in `rebuild_terrain` (so a player who starts in the air has theirs too). Test: a thick forest leaves both clear and starts just beyond.
- **Left as it is (a game's choice):** Ad Astra's calendar starts at 06:00, which on this world and season is before sunrise (the sun 12 degrees below the horizon, intensity 0), so the first minute or so of play is night even with the camera right. A start of 08:00 or later (Calendar panel, Start time) would open in daylight; I changed nothing in the project.
- **Noticed:** Ad Astra's Player has both a `mesh` (the Superhero model, in a T pose) and a `character` (the animation library's own mannequin), so two figures are drawn at the spawn. Not touched.

## Ad Astra: start time and player (2026-12-08)

Changes to the user's project (not the repository; the database was copied to `Documents\Midgard Projects\Ad_Astra_backup_before_player` first):
- The calendar starts at 10:00 (`start_minute` 600; it was 06:00, before sunrise there).
- The Player drew two bodies: a static `mesh` (the Superhero model, in a T pose) and a `character` whose model was the animation library file (so its mannequin showed too). It is now one character, as the World Tour's: `character.model` the Superhero (Female, full body), `clips` the Universal Animation Library (the same 65-bone rig; every clip the graph names is in it), no `mesh` or `material`.
- Its animations are linked with the tour's locomotion graph (idle, walk, jog and sprint blended by speed; jump start, fall and land; swim idle and swim forward), `ik.feet` on, arms in first person. The old `ik.look` pointed at the World entity (the head turning to the world's origin), so it is gone; set Looks at again in the Inspector if you want a target.
- Checked: the engine accepts the graph, the cook has no warnings, and the first frame shows one figure, animated, walking when W is held.

## Housecleaning 9: Skogr reach, and a short-range rule that vanished (2026-12-08)

- **A real bug, found by measuring the reach.** `PlacedObjects` placed a tile once, with the rules whose Distance covered it *at that moment*, and never added a rule later. A tile that comes into view while the player walks does so at the longest rule's Distance, so a short-range rule (grass, undergrowth: 60 m) was missing from every tile met after the start: walk 300 m from the start and the trees were there but the undergrowth and grass were not (the test shows 0 stones near the player, and the start's stones never leaving). Each tile now tracks its rules one at a time: a rule is placed when the tile comes within its own Distance, taken away when it is beyond 1.5 times it, and a tile goes when no rule is left. Test: posts to 400 m and stones to 40 m, the player at 0, 300 and 700 m.
- **What the budget allows.** Skogr's spruce (a tree every 1.58 m, 70 % cover) with its undergrowth is about 0.45 objects a square metre; the game keeps about 10,000 placed objects (the frame already took 15 to 18 ms with 13,000 on a fast GPU), so such a forest ends in a ring near 100 m whatever its Distance (a tile is placed whole, 64 m or more, so Distance is only approximate; the cap trims nearest-first). The import now fits each rule's Distance to an 8,000-object budget (`fit_reach`: a rule shorter than the reach keeps its own) and says so, with what to change; Ad Astra's biome rules were fitted the same way (spruce and rocks 300 and 150 m to 82.5 m; undergrowth stays 60 m; backup `Ad_Astra_backup_before_reach`). It changes the number the Inspector shows more than what is drawn.
- **Not done (a bigger feature):** a forest that thins out with distance instead of ending at a ring, which would need per-tile density levels.
- Packaged (`tools/package.py --installer`, from a Visual Studio prompt) and installed over build 98 (silent; 0.1.0.99 in the uninstall list; Midgard wasn't running). It holds the housecleaning: menus populated and deletable, local-time save dates, language font fallback, the spawn clearing, Ad Astra's start time and player, and the per-rule placement with the Skogr reach fit. Editor tests 786 passed, engine 502 passed.
