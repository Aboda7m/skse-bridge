# SKSE-Bridge

An experimental compatibility layer for running selected legacy SKSE plugins on newer Skyrim runtimes.

**Current version: 0.9.3** ([changelog](CHANGELOG.md))

## What is SKSE-Bridge?

Some SKSE plugins were built for Skyrim 1.6.1170 and stop working when the game updates. SKSE-Bridge is an
SKSE plugin that loads those plugins on Skyrim 1.7.99 / 1.7.104 **without modifying or recompiling them**
(the DLL on disk stays byte-for-byte identical), and adapts only as much as is needed for them to start.

This is an experimental project, not a universal compatibility solution. Whether a plugin works depends on
how it interacts with Skyrim. Some plugins will still need to be rebuilt by their authors.

## Why was it made?

Every Skyrim runtime update can break SKSE plugins until their authors publish compatible builds. That
leaves users waiting, or without plugins whose authors no longer maintain them. SKSE-Bridge explores
whether a separate compatibility layer can reduce that dependency, and lets other developers inspect, test
and improve the approach.

## Requirements

- Skyrim Special Edition **1.6.640**, **1.6.1170**, **1.7.99** or **1.7.104** (the same DLL for all)
- SKSE matching your installed runtime
- Address Library for SKSE Plugins: **All in One (1.7.104.0) v13**

One Address Library download is enough. The All in One package includes the 1.6.1170 database the legacy
plugins look for (`versionlib-1-6-1170-0.bin`) next to the one for your runtime. Do not install a separate
1.6.1170 package. SKSE-Bridge never copies or redistributes Address Library files; it reads the ones you
installed.

## Installation

1. Install SKSE for your runtime.
2. Install Address Library All in One (1.7.104.0) v13.
3. Install SKSE-Bridge with your mod manager, or manually:
   ```
   Data\SKSE\Plugins\SKSE-Bridge.dll
   Data\SKSE\Plugins\LegacyHost.ini
   Data\SKSE\Plugins\SKSE-Bridge\SKSE-Bridge-Mover.exe
   ```
4. Put the unmodified 1.6.1170 plugin DLLs you want to try in:
   ```
   Data\SKSE\Plugins\Legacy\
   ```
   Only the DLL moves. Leave the plugin's ini files and data folders where the mod installs them
   (`Data\SKSE\Plugins\...`); since 0.5.0 the hosted plugin is told it lives there.
   Or let `SKSE-Bridge-Mover.exe` do it (run it from Explorer, not from MO2): it finds your Mod Organizer 2
   instance, Vortex staging folder or game folder, reads every plugin DLL and ticks the ones in the wrong folder for
   your game version. Every change can be undone.
5. Launch the game and check whether the plugins work (see Troubleshooting).

**Important:** only put plugins in `Legacy\` that you want SKSE-Bridge to host. Plugins that SKSE should
load normally must stay in `Data\SKSE\Plugins\`, outside the `Legacy` folder.

## Tested plugins

Tested on Skyrim 1.7.104 with SKSE 2.3.1.

| Plugin | Status |
|---|---|
| RTL-SUPPORT-NG | Loads and applies its XML translations |
| PickPocketRedone-NG | Loads and works |
| CompassNavigationOverhaul + InfinityUI | Compatibility work added in 0.3.0; in-game testing still in progress |
| Improved Camera SE 1.1.2 | Loads and runs since 0.4.0; a few features are disabled by the patch guard (see log) |
| MaxsuDetectionMeter 1.0.8 (Detection Meter NG) | Loads and works (0.7.3); its 3 hooks checked against both executables: same functions |
| BookNavigation | Loads and works (0.7.3) |
| SlaveTatsNG 0.9.5 | Loaded natively since 0.8.6 (it is a 1.7 build; SKSE can also load it directly). Needs RaceMenu and JContainers |
| SlaveTatsGUI-MCP 0.1.0 | Translated; uses the built-in 19275 -> 523540 remap and gets SlaveTatsNG's messages through the bridge. Tattoos apply in game (0.8.6) |
| BruiserHandToHandSKSEPlugin 1.1.0 | Works (0.8.8): hand-to-hand XP and level-up through the shadow VM. Needs KID with its `_KID.ini` in `Data\KeywordItemDistributor\`. Details: `docs/reports/2026-12-07-bruiser-skyrimvm/` |

Other plugins have not been tested. Results vary with each plugin's implementation.

## Limitations

SKSE-Bridge translates **Address Library IDs**. It cannot change anything that the plugin compiled into its
own code.

- **IDs missing in 1.7.99.** 35,765 of the 428,461 IDs in the 1.6.1170 library (about 8%) do not exist in the
  1.7.99 library. A plugin that uses one will crash at a deliberately invalid address, and the log names the
  ID. The full list is written to `SKSE-Bridge-missing-ids.txt` next to the log. If you know the replacement
  ID, add `legacyID = newID` to `Legacy\compat\<plugin>.ids`.
- **Changed structures and virtual tables.** Some game structures changed in 1.7.99 (for example
  `SkyrimVM`, `PlayerCharacter` runtime data, and the `MenuEventHandler` / `PlayerInputHandler`
  interfaces). Since 0.8.2 hooks on the changed vtables are adapted, and `SkyrimVM` / `PlayerCharacter` have
  experimental shadows (opt-in per plugin). Other member-layout changes (menus, `AttackBlockHandler`, default
  objects) are not translated: plugins that read those members directly need a rebuild.
- **Changed functions.** An ID that still exists may point at a function whose signature or behaviour
  changed. Hooks placed at `ID + offset` (an offset inside the function, read off 1.6.1170 machine code)
  land on other code when 1.7.x compiled that function differently. Since 0.4.0 the bridge checks every
  such write and refuses the ones that miss (`patch_guard`): the plugin then loads without that feature
  instead of crashing the game later. The plugin still needs a rebuild for full function.
- **Shared SKSE identity.** Hosted plugins share the bridge's SKSE plugin handle. Messaging is handled by the
  bridge (hosted plugins can message each other, for example CompassNavigationOverhaul and InfinityUI), but
  plugins loaded by SKSE itself cannot reach a hosted plugin by name.
- **Co-save.** Since 0.5.0 the bridge owns one co-save slot (`'SKBR'`) and gives each hosted plugin its own
  sub-space in it, so several hosted plugins can save. Data a hosted plugin wrote with 0.4.0 or earlier (or with
  `cosave_multiplex=0`) was stored under that plugin's own ID; it is imported like data saved outside `Legacy\`.
- **Moving a co-save plugin into or out of `Legacy\`.** Its data moves with it (0.9.2, not yet confirmed in game: keep a save
  from before the move). Into: the bridge hands the plugin the data it saved itself (`[cosave] import:` in the log). Out of:
  while the save loads, SKSE reads a temporary copy of the `.skse` with the plugin's data as a block of its own
  (`[cosave] hand-back:`); the save file is not changed. Needs `cosave_multiplex=1` and `messaging_fanout=1` (defaults).
  Uninstalling the bridge itself: SKSE drops the data of hosted plugins at the next save.
- **Supported lineage.** Translation works for plugins whose Address Library loader the bridge can answer
  (legacy CommonLibSSE-NG). Others (commonlib-shared/libxse, Ryan's CommonLibSSE) are loaded natively: they find
  their own library for the running game, and their compiled-in structure layouts must match it.
- **Newer plugins on an older game.** A plugin built for 1.7 on a 1.6 game, or for 1.6.1170 on 1.6.640, has the
  newer structure layouts compiled in. ID translation and the log help; the layouts still need a rebuild.

## What's new in 0.9.3 (experimental)

- **Wrong "missing IDs" for some plugins, for example SkeletonAutoPatch.** The scan counted entries of the DLL's own import
  table. The list is an estimate, not a list of errors: only a `[fault]` line shows an ID that was really used.
- Everything else: [changelog](CHANGELOG.md).

## What's new in 0.9.2 (experimental)

- **Fixes a crash at startup in 0.9.1.** If you have 0.9.1, replace it.
- **Saved data moves with a plugin, into and out of `Legacy\`.** See "Moving a co-save plugin" above.
- **Default keywords and forms by number.** 1.7.99 added six entries to the engine's default object table, so a 1.6 plugin
  checking for a dragon, an animal, a weapon or an armor by default keyword used the wrong one. It now gets the table in its
  own order. `[Compatibility] default_objects=0` turns it off. Not yet tested in game.
- Everything else: [changelog](CHANGELOG.md).

## What's new in 0.9.1 (experimental)

- **Plugins with their own menus and input handlers.** A plugin class derived from `RE::MenuEventHandler` or
  `RE::PlayerInputHandler` has its functions at the 1.6 slot numbers, while 1.7.99+ calls them two slots higher, past
  the end of the class. Until now the bridge only reported this (`INCOMPATIBLE VTABLE`). Such a class now gets a second
  vtable in the game's layout before the plugin creates any object. `[Compatibility] derived_vtables=0` turns it off.
  Not yet tested in game.
- **Input shadow: simulated key presses from 1.6 plugins reach the game again.** `BSInputEventQueue` grew in 1.7.99
  (its event arrays moved 8 bytes, the queue head/tail moved to 0x558/0x560), so a plugin built for 1.6 that adds
  input events wrote them where the game no longer looks. Like the Papyrus VM and player shadows, this is offered once
  per plugin that references the queue (`"shadow_input"` in its `ShadowVM\<dll>.json`). Not yet tested in game.
- **Plugins that read the Address Library file themselves.** Plugins built on SKSE64 with meh321's `versionlibdb.h`
  or their own reader do not use the shared mapping CommonLibSSE-NG plugins ask for, so the bridge had nothing to
  answer and loaded them natively; on 1.7 they stop at the new library format. Placed in `Legacy\`, such a plugin is
  now told the game is its own runtime and, when it opens that runtime's `versionlib-*.bin`, is given the translated
  table as a file. Works for plugins built with the static or the DLL C runtime. `[Translate] file_loader=0` turns it
  off. Not yet tested in game; the Mover does not suggest moving these plugins yet.
- **Hooks inside changed game functions go to the right call.** Between 1.6.1170 and 1.7.104 the code of 5,351 game
  functions changed. A plugin that hooks "ID + offset" inside one of them used to get a warning when its offset still
  landed on a call, and a refusal when it did not. The bridge now carries a table, made from both executables, of
  57,949 calls in those functions: 36,136 are at the same offset (the hook is confirmed), 21,813 moved (a 5-byte
  call/jmp hook or NOP fill is written where the call is now, and the original-function pointer the plugin saved is
  corrected). 1.6.1170 plugins on 1.7.104 only; `[Compatibility] move_hooks=0` turns it off. Not yet tested in game.
  Details and limits: `docs/research/1.7-transition/HOOK-SITES.md`.
- **New Mover interface, dark by default.** The Mover opens in a dark theme whatever Windows is set to; **Settings**
  (top right) switches to the light theme, and the choice is kept (`%LOCALAPPDATA%\SKSE-Bridge-Mover\settings.ini`).
  Every control is drawn by the Mover itself, so both themes look the same on Windows 10 and 11: the plugin list
  (two-line rows: the columns, then why the plugin is where it is), dropdowns, menus, confirmation dialogs and scroll
  bars. The list no longer scrolls sideways; on a narrow window the least important columns drop out. The activity
  log moved to the bottom with **Copy log** / **Hide log** in the status strip. Windows' high-contrast mode still
  takes over when it is on. Not themed: the folder picker, tooltips and the right-click menu of the two text boxes
  (Windows draws those).
- **Advice from what the game did, not from how a DLL looks.** A move between `Data\SKSE\Plugins` and `Legacy\` is
  suggested only on certain grounds: SKSE's own rule refuses the plugin for this game; or the plugin stopped the game
  with an Address Library error when SKSE loaded it (the error is quoted); or a plugin in Legacy declares this game
  itself. The bridge records two things about plugins SKSE loads directly (`SKSE-Bridge-observed.txt` next to the
  log, `[observe]` lines): every message box shown from a plugin's code, and which plugins were loaded when the main
  menu was reached. A plugin seen running on this game version is reported as "works where it is" and never offered
  a move. A plugin that stops the game is named at the next start, with its own error text, and the Mover ticks it.
  Everything else is left alone: loader markers and the code analysis of the Address Library loader are shown as a
  note at most. A record is for one build of a DLL on one game version. First start after installing a plugin that
  cannot read this game's Address Library: the game still stops once with the plugin's own error; the next start
  offers the move.
## What's new in 0.8.9 (experimental)

- **Startup check for plugins in the wrong folder.** Before any other plugin runs (`SKSEPlugin_Preload`, SKSE 2.2.7 and
  later; at the start of `SKSEPlugin_Load` on older SKSE), SKSE-Bridge reads every DLL in `Data\SKSE\Plugins` and in
  `Legacy` and decides, for the running game, where each one runs. Both directions and every supported game:
  - in `Data\SKSE\Plugins` but needs the bridge: SKSE refuses it and SKSE-Bridge can translate it. A 1.6.1170 build on
    1.7 that SKSE disables with "must be recompiled", a build that lists only 1.7 on a 1.6 game, a 1.6.1170-only build
    on 1.6.640, and, on 1.7, a plugin SKSE does load but whose CommonLibSSE-NG cannot open the 1.7 Address Library: the
    older single `REL/Relocation.h` loader without the V5 flag (DynamicStealingBlockingSKSE stops the game with "failed to
    open address library file"). The newer `REL/IDDB.h` loader reads it without the flag (ActorValueGenerator runs). The
    build date is not used for this; it only predicts SKSE's own "must be recompiled" refusal;
  - in `Legacy` but SKSE loads it directly: a plugin that declares this game (AddressLibraryV5 on 1.7, or this
    version in its list), or SKSE-Bridge itself.
  The rules are SKSE 2.3.1's own compatibility check plus the bridge's load decision, in one place
  (`src/placement.cpp`); the bridge's loader uses the same code. When something should move, one dialog lists it:
  **Yes** closes the game and opens the Mover with those plugins ticked, **No** continues, **Cancel** stops asking about
  those files. Every finding is also in SKSE-Bridge.log (`placement:` lines). `[Placement] check_on_startup=0` turns it
  off.
- **SKSE-Bridge Mover is now a compiled program** (`SKSE-Bridge-Mover.exe`, Win32, no PowerShell, no .NET). It replaces
  the `.bat` Mover and does the same work: Mod Organizer 2 instances (found automatically, or by searching drives),
  Vortex staging folders or the game folder; move to `Legacy` and back; undo. New: it reads the game version
  (ModOrganizer.ini `gamePath`, the Steam install or the folder you pick, or choose it yourself) and gives the advice for
  that version, with the same rules as the bridge. Started by the bridge, it waits for the game to close and finds the
  mod manager from where SKSE-Bridge.dll really is. The bridge starts it through Explorer, so it does not run inside
  Mod Organizer's virtual file system; if it ever does, it says so and changes nothing.

## What's new in 0.8.8 (experimental)

- **Shadow VM for plugins that keep the SkyrimVM ID in a table.** Some CommonLib builds store `RELOCATION_ID(514315,
  400475)` as a constant table in read-only data and load it with a small getter, instead of putting 400475 in an
  instruction. The bridge only looked for the instruction form, so it did not see that such a plugin uses SkyrimVM,
  did not offer the shadow VM, and the plugin read 1.7's SkyrimVM at the 1.6 offset (+0x200 instead of +0x210). Its
  Papyrus calls then went to the wrong object: no effect, or a crash. The scan now also finds these tables, follows
  the getter to its callers and takes their +0x200/+0x210 reads as layout evidence. Same for the PlayerCharacter
  singleton (403521). Found with BruiserHandToHandSKSEPlugin 1.1.0 (hand-to-hand XP is given through
  Game.GetPlayerExperience/SetPlayerExperience).
- **Shadow global read as `[offset + module base]`.** The same getters read the singleton pointer with
  `mov rax,[rax+rbx]`: one register holds the ID's offset, the other the game's base address, and neither is near
  the shadow global on its own. The shadow refused that read ("no register base near the fault") and the plugin
  crashed at its first SkyrimVM use (Bruiser: on hand-to-hand level-up). A two-register read of the shadow global
  is now redirected when the registers add up exactly to the faulting address; member reads keep the old rule.
- **Fewer false missing IDs.** The per-plugin missing-ID scan now reads immediates from decoded instructions (from
  the plugin's .pdata), not from raw bytes, so a displacement like `[rsp+0x204]` is no longer reported as ID 132132
  (Bruiser), and SE/VR entries of a VariantID built on the stack are no longer taken for this runtime's IDs. On the
  test DLLs: Bruiser 132132 and Improved Camera 13492/13504/13508/13520/13616/153745 were all such matches and are
  gone. VariantID tables in read-only data that code loads are now counted as uses.

## What's new in 0.8.7 (experimental)

- A fault during process exit (DLL unload, static destructors) is now marked as such in the log: the game was
  already closing, so it is the plugin's own shutdown code and not a gameplay crash.
- Tested: SlaveTatsNG 0.9.5 (loaded natively) together with SlaveTatsGUI-MCP 0.1.0 (translated) on 1.7.104 with
  RaceMenu and JContainers: tattoos apply. The GUI plugin uses the built-in 19275 -> 523540 remap from 0.8.5, and
  SlaveTatsNG's message to it is routed inside the bridge (`routing message type 1 from SlaveTatsNG`).
- The fixes of 0.8.6 for the wrong "report game version" question (AddressLibraryV5 plugins are never asked, single
  version constants are no longer taken for a list) are in this build.

## What's new in 0.8.6 (experimental)

- A hosted plugin that declares the 1.7 Address Library (AddressLibraryV5 bit, set by CommonLibSSE-NG 9955ae3 and
  later) is now loaded natively on 1.7.99+: no 1.6.1170 spoof, no ID translation, no shadow VM. Before, such a plugin
  was translated as 1.6.1170 and so took its 1.6 IDs and 1.6 structure layouts (SlaveTatsNG 0.9.5 read SkyrimVM at
  +0x200 through the shadow). These plugins don't need the bridge: SKSE 2.3 loads them from `Data\SKSE\Plugins`.
- The version line of each hosted plugin now shows `AddressLibraryV5=0/1`.
- No more "report game version …" question for these plugins, and a saved `present_version` is ignored for them.
  The supported-runtimes scan also needs at least 2 versions in a row: one version alone is a constant in the code
  (SlaveTatsNG 0.9.5 has CommonLib's 1.6.629 constant), not a list, and gave a wrong "report 1.6.629.0" question.
- SlaveTatsNG's startup crash is its own check: it stops with "Could not find skee dll" when RaceMenu (skee64.dll)
  is not loaded. It needs a RaceMenu build for the running game; the bridge can't supply one.

## What's new in 0.8.5 (experimental)

- Built-in remap 19275 -> 523540 (1.6.x -> 1.7.x). Fixes ItemPropertyManipulator 0.5.2 without a `compat\*.ids`
  file; the same ID shows up in SlaveTatsNG's scan. 523540 is the only new ID at that place in 1.7.104 and has the
  same code (checked on both executables by `tests/real_remaps.py`).

## What's new in 0.8.4 (experimental)

- Missing-ID matches are sorted by what the ID named in the game: functions and globals (what plugins use) are
  listed as possibly used; read-only data (constant tables) is listed separately as most likely chance matches.
  On the test setup this moved all hits of RTL-SUPPORT-NG (4) and dMenu (1) to the second group; both plugins work.

## What's new in 0.8.3 (experimental)

- **Missing IDs per plugin.** Besides the library-wide list, the log now says how many missing IDs each plugin
  appears to use (`missing IDs: N of 35918 possibly used by this plugin`), and writes them to
  `SKSE-Bridge-missing-ids-<plugin>.txt`. Found by a code scan, so an unrelated constant can match; a listed ID is a
  lead, not proof.
- The library-wide list no longer contains IDs the bridge remaps (e.g. 13358, 47286, 82331, 77235, 107551); the log
  names the remaps a plugin appears to use.
- A fault on a missing ID names the plugin that used it.

## What's new in 0.8.2 (experimental)

- **Vtable checks per base class (V1).** The patch guard judged a vtable as changed when *any* base of the class
  gained slots in 1.7.99. Camera states and menus (`ThirdPersonState`, `JournalMenu`, `CursorMenu`, `MistMenu`, ...)
  had hooks on their unchanged main vtable refused. Field log, RTL-SUPPORT-NG 1.3.5 on 0.7.3: `MistMenu`, `CursorMenu`
  and `JournalMenu` slots 4/5 were BLOCKED although both executables have the same functions there. Fixed; checked
  on all 7,879 vtables of both executables.
- **Hooks on changed vtables now work (`vtable_adapt=1`).** For input handlers and menu input interfaces, the plugin's
  VTABLE IDs are answered with a copy in the plugin's own slot layout; its hooks are moved to the game's matching
  slots (`ADAPTED` lines) instead of being refused. Slot mapping checked on 329 slots of both executables.
- **Four more changed interfaces guarded (V2).** Gamer profile, content searcher, marketplace content, BNET download.
- **Shadow objects, safer (D1, D2, D4).** Game code reached through a shadow pointer is mapped by which base
  subobject the pointer is (from the game's RTTI), not always with the plugin's layout. Instructions the shadow
  cannot redirect safely (storing or exchanging the pointer register itself, implicit RAX/RDX writes) are refused
  and logged instead of guessed. Registers are restored by what the instruction did; up to two shadow operands per
  instruction; `rep` string copies are mapped element by element. Missing members read as zeros, writes to them are
  discarded. Plugins with both layouts on one shadow are detected. Player-shadow detection only counts code.
- **Default objects (G1)**: plugins on the other side of 1.7.99 that use `BGSDefaultObjectManager` are named in the log
  (not translated). **Engine Fixes' renumbered function (R1)** added to the known remaps.
- The log shows the real build version and date (`SKSE-Bridge 0.8.2 ..., built ...`), taken from `xmake.lua`.
- Shadowed IDs no longer cause a false "IDs resolve outside SkyrimSE.exe" warning.

## What's new in 0.7.3 (experimental)

- One Yes/No question per plugin for all fixes it needs, saved once in `Data\SKSE\Plugins\SKSE-Bridge\ShadowVM\<dll>.json`
  and not asked again (no more re-asking after an interrupted launch).
- The reported game version (formerly `[PresentVersion]` in the ini) is detected from the plugin's own list of supported
  versions and is part of that question; stored as `"present_version"` in the JSON. Old ini lines are migrated.

## What's new in 0.7.2 (experimental)

- Shadow PlayerCharacter: fixes plugins built for 1.7 that hang while registering player event sinks on 1.6
  (e.g. Rain Extinguishes Fires stuck at "Registering event listeners"). Opt-in per plugin: answer Yes to the
  "shadow player" question, or set `[PlayerShadow] <dll>=1`. Builds; needs in-game verification.

## What's new in 0.7.1 (experimental)

- Shadow VM answers are now one file per plugin in `Data\SKSE\Plugins\SKSE-Bridge\ShadowVM\<plugin>.dll.json`
  (easy to find, edit or delete; under MO2 they appear in Overwrite). Delete a file to be asked again.
- `[PresentVersion] <plugin>.dll=<version>`: report a different game version to one plugin whose own code refuses
  the running version (experimental; the plugin's compiled layouts are not changed).
- Cooking Skill Overhaul on 1.6.1170 runs with the shadow VM (former crash fixed in the field test).

## What's new in 0.7.0 (experimental)

- **Shadow SkyrimVM.** 1.7 moved members of Skyrim's Papyrus VM object, so plugins built with the other layout
  get a wrong VM pointer (their Papyrus functions fail or crash, e.g. Cooking Skill Overhaul on 1.6.1170).
  The bridge detects such plugins, asks once whether to run them with a shadow VM, and redirects every access
  the plugin makes through its VM singleton to the right place. Works both ways (1.6 plugins on 1.7, 1.7
  plugins on 1.6). Every redirected access is logged (`[vm-shadow]` lines) so it can be improved from logs.
- commonlib-shared plugins (libxse) get their Address Library table from the bridge when the shadow is on.

## What's new in 0.6.0

- One DLL for every supported game version: 1.6.640, 1.6.1170, 1.7.99 and 1.7.104.
- Each DLL in `Legacy\` is loaded for the runtime it was built for: plugins built for the running game load
  natively; older or newer ones are translated (1.6.640 or 1.6.1170 plugins on a 1.7 game, 1.6.1170 plugins on
  1.6.640, 1.6.640 plugins on 1.6.1170). The log line `target:` says which.
- Override per plugin in `[Targets]` of `LegacyHost.ini` (`SomePlugin.dll=1.6.640` or `=native`).
- Verified renumbered functions are remapped in both directions (1.6.1130 and 1.7.99 updates).

## What's new in 0.5.0

- Co-save sub-spaces: every hosted plugin saves and loads its own records inside the bridge's co-save slot.
  Records of a hosted plugin that is missing for a session are kept and written back.
- Hosted plugins see their normal path (`Data\SKSE\Plugins\<name>.dll`), so ini files and data folders
  installed next to that location are found.
- Patch guard refines its check: a 2-byte patch over a short jump, a 6-byte patch over a near conditional
  jump or a virtual call are recognised; per-plugin allow-list `Legacy\compat\<plugin>.patches`.

## What's new in 0.4.0

- Patch audit: every write a hosted plugin makes into `SkyrimSE.exe` (hooks, byte patches, vtable hooks) is
  logged as a `[patch]` line with the Address Library ID, the bytes before and after, and a verdict.
- Patch guard: writes that would land on the wrong game code are refused and logged, so a plugin with
  outdated in-function hook offsets loses those features instead of crashing the game later
  (found investigating Improved Camera SE 1.1.2 on 1.7.104).
- `tools/check_plugin_source.py` also flags `ID + offset` patch sites and vtable hooks on input handlers.

## What's new in 0.3.0

- Better support for plugins that do setup work during DLL initialization, before the bridge could patch them.
- Fixed hosted plugins missing SKSE startup messages such as `kDataLoaded`. This also fixed RTL-SUPPORT-NG
  not initializing its XML translations.
- Hosted plugins can now exchange messages with each other (initial CompassNavigationOverhaul and
  InfinityUI support; in-game testing is in progress).
- Improved logging and diagnostics.

## Configuration

`Data\SKSE\Plugins\LegacyHost.ini` (defaults are fine for most people):

| Setting | Meaning |
|---|---|
| `[General] dry_run` | `1` = inspect and log every legacy DLL, load nothing |
| `[General] plugins` | `*` for every DLL in `Legacy\`, or a comma-separated list of file names |
| `[Translate] enabled` | `0` = plain load with nothing adapted (negative control) |
| `[Translate] force` | `1` = load plugins even when prerequisites are missing |
| `[Diagnostics] verify_ids`, `rtti_scan`, `fault_log` | Extra checks written to the log |
| `[Diagnostics] patch_audit` | Log every write hosted plugins make into the game exe (`[patch]` lines) |
| `[Compatibility] patch_guard` | `1` = refuse writes that would land on the wrong game code (default); `0` = log only |
| `[Compatibility] vtable_adapt` | `1` = hooks on vtables that gained slots in 1.7.99 are moved to the right slot (default); `0` = refuse them |
| `[Compatibility] present_plugin_path` | `1` = hosted DLLs see themselves in `Data\SKSE\Plugins\` (default) |
| `[Compatibility] cosave_multiplex` | `1` = one co-save sub-space per hosted plugin (default) |
| `[Translate] legacy_runtime` | runtime assumed for legacy CommonLibSSE-NG plugins with no declared version (default 1.6.1170) |
| `[Translate] infer_renumbered` | `1` = also guess renumbered IDs from the Address Libraries (off: some guesses are wrong) |
| `[Translate] matched_remaps` | `1` = also remap dropped IDs that code matching of 1.6.1170 and 1.7.104 paired with a new ID (default; 720 pairs, see `docs/research/1.7-transition/ID-MATCHING.md`); `0` = verified list only |
| `[Targets] <file>.dll` | runtime that plugin was built for, or `native` |
| `[VMShadow] enabled`, `ask_on_startup`, `<file>.dll=1/0` | shadow SkyrimVM (experimental); see the ini |

Optional per-plugin files in `Legacy\compat\`: `<plugin>.ids` (ID overrides, one `legacyID = newID` per
line), `<plugin>.check` (paste the IDs your plugin uses and the log reports each one) and
`<plugin>.patches` (`allow <ID>+0x<offset>` per line: patch sites you checked that the guard must not refuse).

## Troubleshooting

Main log:

```
Documents\My Games\Skyrim Special Edition\SKSE\SKSE-Bridge.log
```

Check it first to confirm SKSE loaded SKSE-Bridge and to look for errors. Useful lines:

- `T1 SKSEPlugin_Load returned true`: the hosted plugin started.
- `RTTI: INCOMPATIBLE VTABLE`: the plugin implements a game interface whose layout changed.
- `[fault]`: an exception in or through a hosted plugin, with locations. Start here when a plugin stops working.
- `[patch] ... BLOCKED`: a hook or byte patch the plugin tried to place on game code that changed in 1.7.x.
  The bridge refused it; the feature behind it will not work, but the game stays intact.
- `[patch] summary`: per plugin, how many writes were fine, warned, or blocked.
- `SkyrimVM: ... layout 1.7/1.6`: the plugin uses Skyrim's Papyrus VM object, and with which layout.
- `[vm-shadow] summary`: how many VM accesses were redirected; `UNRESOLVED` lines are what to report.

When reporting a problem, please include:

- Skyrim runtime version and SKSE version
- The legacy plugin's name and version
- Your Address Library package version
- The SKSE-Bridge log and any `[fault]` lines

Reports of plugins that work are just as useful as reports of failures.

## Building

```bat
xmake f -m releasedbg
xmake
```

Requires MSVC and C++20. No external packages. Source is in `src/`; `xmake` builds `SKSE-Bridge.dll` and
`SKSE-Bridge-Mover.exe` (`tools/mover/`). For developers there are two helpers in `tools/`:

- `compare_address_library.py <old.bin> <new.bin> [ids.txt]` checks which IDs a plugin uses exist in the new library.
- `check_plugin_source.py <plugin source dir>` flags code that depends on layouts that changed in 1.7.99.

Do not commit Address Library files; they are not part of this project.

## Trace logging for testing

A separate, opt-in test build (`xmake f --trace=y`) can log every Address Library ID each hosted plugin uses, plus shadow VM redirects, plugin messaging and co-save traffic,
for charts and a node-graph video (`tools/trace_replay.html`). It is compiled out of normal builds. See `docs/TRACE.md`.

## Development and contributions

SKSE-Bridge is an experimental community project. Inspecting the code, testing plugins, reporting results
and contributing fixes are all welcome. The design notes, the Address Library ID research and the test plan
are in `docs/`.

## Credits

- [SKSE](https://skse.silverlock.org/)
- CommonLibSSE-NG, by Ryan-rsm-McKenzie and contributors (struct layouts and Address Library format used by the legacy plugins)
- Address Library for SKSE Plugins by meh321
