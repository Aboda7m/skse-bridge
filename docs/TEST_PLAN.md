# TEST PLAN

I cannot run Skyrim. Everything under "In-game" is for you to run; send me `SKSE-Bridge.log` and `skse64.log`.

## Already done (synthetic, not Skyrim)

Harness: a mock `SkyrimSE.exe` with version resource 1.7.99.0, a mock legacy DLL that follows the
NG `539d4ce` start-up sequence through its own import table, a hand-made format-2 "1.6.1170" file and
a format-5 "1.7.99" file. Run under Wine 9 with a clang/mingw build of the host.

| Case | Result |
|---|---|
| Translate on | mock plugin saw 1.6.1170.0, classed AE, opened the 1.6.1170 file, received the private table, resolved IDs to the **1.7.99** offsets; `SKSEPlugin_Load` returned true |
| Overlay file | 2 valid rules applied, 2 bad lines reported |
| Translate off (negative control) | mock plugin saw 1.7.99.0, classed SE, died on "failed to open address library file" |
| 1.6.1170 library missing | plugin skipped before load, reason logged |
| `dry_run=1` | inspected and logged, not loaded |
| Logged SHA-256 | equals `sha256sum` of the file |

Overlay and poisoning re-run after the per-ID table change: 4 translated + 2 poisoned without overlay, 6 translated with it; missing-ID report lists exactly the 2.

Stage 4 (same harness): known remaps skipped quietly when the legacy library lacks those IDs; `.check`
report lists translated, mid-function and MISSING IDs; a read through a poisoned ID produced
`[fault] ... inside a hosted plugin` with `rax holds a poisoned address: missing Address Library ID 441529`
and a stack; an MSVC-ABI test DLL (built with clang `x86_64-windows-msvc`) with `class PickPocketInput :
public RE::MenuEventHandler` produced `RTTI: INCOMPATIBLE VTABLE ... 6 slots`. Stage 5 (harness, mock SKSE that skips a second listener for the same handle, like skse64): two hosted
plugins registering for "SKSE". `messaging_fanout=0`: second registration skipped, only the first plugin
received message 8 (reproduces the in-game failure). `messaging_fanout=1`: one SKSE registration, both
plugins received message 8. Stage 6 (harness): static-initializer plugin dies with the previous build (log ends at `lineage`) and
loads with the new one (`early: ... imports bound -> patched before DllMain`). Stage 7 (harness): hosted consumer/provider pair; previous build reproduces CNO's "Failed to register
messaging listener" and the provider's undelivered broadcast; new build routes it and `GetPluginInfo` finds
the provider. Tail-call attribution verified (registration from `SKSEPlugin_Load` attributed correctly).

Not covered: real Windows
loader ordering (logged per load), A-variant version queries (no mock caller).

Not covered: the serialization warning path (mock has no serialization).

Not covered: the C++
exception type/`what()` decoding (needs an MSVC-built thrower) and SkyrimSE.exe frame → ID mapping on
the real exe.

Not covered: the MSVC build, the SEH path, a real CommonLib plugin, the real SKSE loader, real Address Library files.

## In-game tiers

- **T0 module mapped**: log line `T0 LoadLibraryW -> <non-null>`.
- **T1 load returns true**: `T1 SKSEPlugin_Load returned true`.
- **T2 lookups resolve**: preflight line reads `392696 of 428461 legacy IDs exist in the installed library` (1.7.99) or `392538` (1.7.104); log shows `VerQueryValueW ... (spoofed)` and `OpenFileMappingW ... -> private table`; no "Failed to find the id" dialog; no `CreateFileMappingW ... REFUSED`.
- **T3 behaviour correct**: your probes for the plugin's observable effect.
- **T4 soak**: long session, save, quit, load.

## Evidence the original DLL ran unchanged

- `sha256:` in the log equals your archived hash.
- `pdb: guid=... age=...` matches your PDB.
- `module path:` is inside the legacy folder.

## Negative controls

1. Same DLL directly in `Data\SKSE\Plugins` on 1.7.99, host removed: record the failure (SKSE rejection or the plugin's dialog).
2. Host installed, `Legacy\` empty: log ends at `legacy plugins: 0`; game unaffected.
3. `[Translate] enabled=0`: expect the plugin's own Address Library dialog.

## Investigating a plugin that stops working

1. Run once with the defaults. In `SKSE-Bridge.log` look for `RTTI: INCOMPATIBLE VTABLE` and `[fault]`.
2. Reproduce the failure in game, then read the `[fault]` lines: `<plugin>.dll+0xRVA` is in your code
   (map it with your build's .map/.pdb); `SkyrimSE.exe+0x... (ID n+0x..)` is the game function.
3. Put the IDs your plugin uses into `Legacy\compat\<plugin>.check` and read the `check:` lines.
4. Run `tools\check_plugin_source.py` on the plugin source.
5. No `[fault]` and no RTTI warning yet the plugin misbehaves: likely a moved member read without an
   exception (wrong data, not a crash). The source checker is the tool for that case.

## First run, in order

1. `dry_run=1`. Check `skse64.log` shows SKSE-Bridge loaded and does **not** list the legacy DLL. Send both logs.
2. `dry_run=0`. Tiers T0–T2 from the log, then T3/T4.


## Patch audit / guard (0.4.0)

Done (Wine, synthetic): see DESIGN Stage 8 "Harness". In game, with Improved Camera SE 1.1.2 in `Legacy\`:
1. Load a save that crashed before. Expected `[patch] ... BLOCKED` for ID 19165+0x7B, 41996+0x2F4, 37356+0xB64
   (if their bytes are not what the hook expects) and for the TogglePOVHandler slot 4.
2. If the save loads: IC works except body-indoors fix, smooth animation transitions, horse look-down fix 1
   and POV-toggle tracking. Report what else misbehaves.
3. Negative control: `patch_guard=0` must reproduce the crash; the `[patch] ... UNSAFE` lines show which.
4. Every other hosted plugin: `[patch] summary` should show 0 blocked for plugins that worked before.


## 0.5.0 in game

1. Improved Camera SE: `[patch] summary` should read 3 blocked (TESObjectCell 19165+0x7B, SmoothAnimation
   41996+0x2F4, TogglePOVHandler slot 4); HorseLookingDownFix1 now `WARNING ... short jump ... is there`.
2. Co-save: host two plugins that use the co-save. Save, quit to desktop, reload. Log: `[cosave] save: <plugin>
   wrote N record(s)` and `[cosave] load: <plugin> got N record(s), read N` for each. Check the plugins' own data.
   Moving a plugin (`tests/cosave_flow_test.cpp` covers the logic): use a co-save plugin that also runs natively, on a copy
   of a save. a) Outside Legacy: store something, save, quit. b) Move it to `Legacy\`, load. Log: `[cosave] import: <plugin>
   ... N record(s)`; the data is back. Store something else, save, quit. c) Move it back out, load. Log: `[cosave] hand-back:
   N record(s) of '....'`; the newest data is there. Save, quit. d) Into `Legacy\` again: the data from c, not from b.
   At startup the log must say `[cosave] hand-back to plugins moved out of Legacy: on`. Load once with Continue and once from
   the Load menu: neither may log `no co-save file read`.
3. Remove one of them, load and save, put it back, load: its data must come back (`kept ... record(s)` lines).
4. Presented path: a plugin with an ini next to `Data\SKSE\Plugins\`: its settings take effect; the log line
   `module path presented to the plugin` names that path.


## 0.6.0 in game

Same SKSE-Bridge.dll on each game version you have (1.6.640, 1.6.1170, 1.7.x):
1. `target:` line per plugin: built-for version, game version, TRANSLATED or loaded natively, and why.
2. A plugin built for the running game must say `loaded natively` and behave exactly as without the bridge.
3. A 1.6.1170 plugin on 1.7.x: as in 0.5.0.
4. A 1.6.640 plugin: put it in `Legacy\`; if its line does not say 1.6.640, add `[Targets] Name.dll=1.6.640`.


## 0.7.0 shadow VM in game

1. Cooking Skill Overhaul on 1.6.1170: answer Yes to the question. Log: `SkyrimVM: ... layout 1.7 (code
   evidence) +0xF8167 +0x121A48`, `OpenFileMappingA("COMMONLIB_IDDB_OFFSETS_1_6_1170_0") -> bridge table`,
   `[vm-shadow] FreeCooking.dll reads SkyrimVM+0x210 ... -> real +0x200`. The cooking UI should open without
   the crash at FreeCooking.dll+0xF819D.
2. Send `SKSE-Bridge.log` with every `[vm-shadow]` line, especially `UNRESOLVED` and `<game code>`.
3. Answer No on a second launch (edit the decisions file): the old crash must come back (negative control).

## Observation records (0.9.1)

1. Start the game to the main menu with a few native plugins. Log: `[observe] watching message boxes ...` at preload,
   then `[observe] main menu reached: N plugin(s) loaded directly by SKSE recorded`. `SKSE-Bridge-observed.txt` has one
   `v1|ran|...` line per native plugin and none for plugins in `Legacy\`.
2. Run the Mover: those plugins read "Works where it is: SKSE loaded it on 1.7.104 and the game reached the main menu";
   none is ticked or listed as unclear.
3. Put a plugin that fails on 1.7 (DynamicStealingBlockingSKSE) in `Data\SKSE\Plugins`. Start: its own error box
   appears and the game ends. Log of that run: `[observe] message box from DynamicStealingBlockingSKSE.dll (found by
   call stack|caption) ... [Address Library error]; recorded`. Note which of the two found it.
4. Start again: the startup dialog names the plugin with the quoted error; Yes opens the Mover with it ticked. After
   the move the game starts and the plugin runs from Legacy.
5. A plugin that shows a message box that is not an Address Library error (missing requirement): recorded, shown as a
   note, no move suggested.

## Mover interface (dark / light)

Checked on a cross-build under Wine (layout, both themes, 100 % and 150 % scaling, smallest window, dialogs, menus,
keyboard). To check on Windows with the MSVC build:

1. First start: dark window and dark title bar, whatever the Windows app mode is. Settings > Light theme switches at
   once; restart keeps it. Windows 10: the title bar is the system's dark or light one; Windows 11: it has the window's
   own colour.
2. Scan a real MO2 instance: group titles, pills, tick boxes; click a column title to sort; wheel and drag the scroll
   thumb; Up / Down / PgUp / PgDn / Home / End move the selection, Space ticks, the menu key opens the row menu.
3. Dropdowns (game version, detected, show): open with the mouse and with Space or F4, pick with arrows and Enter,
   close with Esc or a click outside.
4. Apply and Undo dialogs: Enter presses the highlighted button, Esc cancels, Tab moves, "Show the file list" opens.
5. Drag the window to a monitor with another scaling: text and shapes rescale, nothing overlaps.
6. Windows high-contrast mode on: system colours everywhere, everything readable.
7. Narrator / screen readers: the plugin list is a custom control and is not announced row by row (known gap).

## Hook-site map (move_hooks)

Not covered by `tests/run.sh`: the part that acts on the running game (`patchaudit.cpp`: undoing the plugin's write,
writing the hook at the new place, correcting the saved pointer). Needs 1.7.104 and a 1.6.1170 plugin in `Legacy\`.

1. Start the game. `SKSE-Bridge.log` must have `hook-site map: on (move_hooks=1; table 1.6.1170 -> 1.7.104: 57949
   sites in 5351 changed functions, 21813 of them moved; 5351 functions placed)`. On any other game version:
   `off: the table is not for this game version`.
2. A plugin whose hook sits at a call that did not move (Equipment Toggle 2, Immersive Activate, Flat Map Markers):
   its `[patch]` line says `the same call/jmp as in the plugin's runtime, at the same offset (hook-site map ...)` with
   no `WARNING`, and the plugin behaves as before.
3. A plugin with a hook at a call that moved (known case: a call hook at ID 40445+0x282, which is +0x268 in
   1.7.104). Expected lines, in order: `5 bytes at ... undone: in the plugin's runtime this is the call/jmp at ID
   40445+0x282; in this game that call is at +0x268`, then after the plugin's load or message handler
   `hook MOVED, written at SkyrimSE.exe+0x... (ID 40445+0x268)` with `corrected in N place(s) of its data`, and the
   summary line ends in `1 moved`. Then use the plugin feature in game: it must work and the game must not crash
   when the hooked code runs (this is the step that proves the saved pointer is right).
4. If the line says `corrected in 0 place(s)` and `a call to the old value is sent on to the right function`: use
   the feature several times; any crash in the fault log with the plugin's module on the stack means the redirect
   did not catch the call. Report the plugin.
5. `moved hook NOT written ... where the plugin keeps it was not found`: the hook was left out on purpose; the
   plugin feature is missing, the game is intact.
6. `move_hooks=0`: the same plugin gets the old `BLOCKED`/`WARNING` lines and nothing is moved.
7. Two hosted plugins hooking the same moved call: both `hook MOVED` lines appear, the second one's "function the
   call goes to" is the first plugin's code, and both features work.

## Plugins that read the Address Library file themselves (file_loader)

Not covered by `tests/run.sh`: the detection on a real DLL, the version the plugin is shown, and the file hand-over in
the running game. Needs 1.7.104, the 1.6.1170 Address Library file installed, and such a plugin in `Legacy\`
(candidates: Unlimited Fast Travel, Immersive Equipment Displays; any SKSE64 plugin using `versionlibdb.h`).

1. The plugin's block in `SKSE-Bridge.log` must say `TRANSLATED` with `reads the Address Library file itself (names
   versionlib-*.bin, no CommonLib mapping): given a translated file for 1.6.1170.0 (file_loader)`. If it still says
   `loaded natively`, send the `strings:` and `imports` lines of that block: the DLL was not recognised.
2. `file loader: N IDs written as ...\SKSE-Bridge\<plugin>.versionlib-1-6-1170-0.bin` and `file loader: K file-open
   import(s) of this plugin watched`, K at least 1.
3. `[lib] <plugin>: opened versionlib-1-6-1170-0.bin (CreateFileW | fopen | std::ifstream ...): given the translated
   copy`. This line is the proof that the plugin read the translated table.
4. If instead `WARNING: <plugin> has not opened versionlib-1-6-1170-0.bin through any function the bridge watches`
   appears after `T1`: the plugin read the library another way, or not during load. Do not play on with it; send the log.
5. The plugin's own log must show its normal start (no "address library could not be loaded", no "addresses could not
   be retrieved"). If it reports IDs that could not be retrieved, those IDs do not exist in 1.7.104: the list is in the
   missing-ID report the bridge writes for the plugin.
6. Use the plugin's features in game. For Unlimited Fast Travel also check the `[patch]` lines: its patches at
   40445+0x282 are the known moved site of the hook-site map.
7. `file_loader=0`: the plugin is `loaded natively` again and fails as before.

## Input shadow (BSInputEventQueue)

Not covered by `tests/run.sh`: everything in the running game. Needs 1.7.104 and a 1.6.1170 plugin in `Legacy\` that
adds input events through `BSInputEventQueue` (a plugin that simulates key presses or attacks).

1. The plugin's block must have `BSInputEventQueue: N reference(s) to the singleton ID (407374)`. The question box
   lists `shadow input queue`; answer Yes. Then `input-shadow: ON`, `[shadow] EXPERIMENTAL shadow BSInputEventQueue
   ready` and `[shadow] <plugin> uses the shadow(s) BSInputEventQueue with the 1.6 layout`.
2. Trigger the plugin feature that simulates input. Expected `[shadow]` lines, first use only:
   `<plugin> reads BSInputEventQueue+0x4 ... -> real +0x4` (count), `writes BSInputEventQueue+0x2x ... -> real +0x3x`
   (its event, 8 higher), `reads/writes BSInputEventQueue+0x380 / +0x388 -> real +0x558 / +0x560` (queue), then
   `<game code> reads BSInputEventQueue+0x.. (1.6 layout, pointer the plugin computed) -> real +0x..`, again 8 higher.
3. The simulated input must take effect in game (the key press or attack happens) every time, not only the first.
4. Real keyboard, mouse and gamepad input must keep working while the plugin is active, and menus must open and close.
5. Any `[shadow] REFUSED` line or a crash with the fault at a shadow address: send the log. Set `"shadow_input": false`
   in `Data\SKSE\Plugins\SKSE-Bridge\ShadowVM\<dll>.json` to turn it off for that plugin.
6. A plugin that only reads input (an input handler) and still shows the question: answering Yes is harmless; say so in
   the report, the detection is by the singleton ID alone.

## Default objects (default_objects)

Needs 1.7.104 and a 1.6.1170 plugin in `Legacy\` whose block says `default objects: N reference(s)`.

1. Its block says `ID 13894 in this plugin's table -> the bridge's copy`, and once it is used `[default objects] first use`.
2. Use a feature that checks for a default keyword (dragon, animal, weapon, armor, cuirass). It must act on the right targets.
3. `default_objects=0`: the feature picks wrong targets again.

## Plugin classes with a changed vtable (derived_vtables)

Needs 1.7.104 and a 1.6.1170 plugin in `Legacy\` with its own menu or input handler class. `vtderive_test --scan <dll>`
says whether a DLL has one. Known from source: Skyrim Character Sheet (`stats_menu`, `faction_menu`), older builds.

1. The plugin's block has `early: loader notification ... patched before DllMain`, and before `T0`:
   `vtables: plugin class <name> (+0x30) derives from RE::MenuEventHandler: ADAPTED ... References moved: N in code`.
   No `INCOMPATIBLE VTABLE` line for that class.
2. Open the plugin's menu: buttons, thumbstick and mouse must do what they did on 1.6, with keyboard and gamepad.
3. Close and reopen the menu several times, load a save with it, and quit to the main menu (destructor path).
4. `its slot count does not fit the plugin's runtime`: the class was left alone. If its input is dead or it crashes,
   send the DLL.
5. `derived_vtables=0`: the `INCOMPATIBLE VTABLE` line is back and the menu's input misbehaves as before.
