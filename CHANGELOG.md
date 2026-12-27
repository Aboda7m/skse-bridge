# Changelog

SKSE-Bridge loads unchanged SKSE plugins built for one Skyrim version on another (1.6.640, 1.6.1170, 1.7.99, 1.7.104).
Versions before 0.9.1 are described in the README.

## 0.9.3 (experimental)

### Fixed

- **Wrong "missing IDs" for some plugins.** The code scan took a DLL's import table for a table of Address Library IDs.
  SkeletonAutoPatch 1.0.0 was reported with 33 possibly used missing IDs (and 84 unlikely ones); it uses none of them. Only the
  report was wrong: the scan does not change how a plugin is loaded or run.
- **The report no longer reads like an error.** The log and `SKSE-Bridge-missing-ids-<plugin>.txt` now say that the list is an
  estimate and that only a `[fault]` line shows an ID that was really used.
- `[TRACE BUILD]` was shown in the log of every build since 0.8.2. It now appears only in trace builds.

### How the code changed

| Area | Files | What it does |
|---|---|---|
| Missing-ID scan | `src/idscan.*` | Reads the import and delay-import tables from the DLL and leaves them out of the search for ID tables. |

## 0.9.2 (experimental)

Fixes 0.9.1 and closes several items of its known-issues list.

**Status:** passes the automated tests; the new code also ran as Windows code outside the game. **Not yet tested in game.**

### Fixed

- **Crash at startup.** 0.9.1 gave SKSE a wrong address for its messages. If you have 0.9.1, replace it.
- **Moving a plugin into `Legacy\`: its saved data was not found** when the save's name ended in `.ess`.
- **Older data could replace newer data** when a plugin was moved in, out and back in. The data saved last is now used.
- **Data of a hosted plugin that is removed for a while is kept**, also when no other hosted plugin stores data.
- **Moved hooks:** a hook whose original function cannot be redirected is left out instead of crashing later.
- **Input shadow:** a plugin that adds an event and passes the whole queue to a game function works.
- Plugins that store data get their load call also when the save has nothing for them, as SKSE does it.

### New

- **Moving a plugin out of `Legacy\` keeps its saved data.** While a save loads, SKSE is given a temporary copy of the `.skse`
  file in which that plugin's data is where SKSE looks for it. The save itself is not changed. Keep a save from before a
  move until this has been tested in game.
- **Default keywords and forms.** 1.7.99 changed the numbers of 178 of the engine's 366 default objects. A 1.6 plugin
  checking for a dragon, an animal, a weapon or an armor by default keyword silently used the wrong one. It now gets the table
  in its own order. Switch: `[Compatibility] default_objects` (default 1).
- **Advice:** a plugin that reads the Address Library file itself and fails is now offered `Legacy\` instead of "needs a
  build for 1.7".

### How the code changed

| Area | Files | What it does |
|---|---|---|
| Co-save hand-over | `src/cosavefile.*`, `src/skseproxy.cpp` | Watches SKSE's own read of the save's `.skse` (its `CreateFileA` and `ReadFile` imports). A plugin's own block wins over its records in the bridge's block. |
| Default objects | `src/defobj.*`, `src/defobj_win.cpp` | Answers `BGSDefaultObjectManager::GetSingleton` with a copy in the plugin's layout, synchronised at every call and around SKSE messages. |
| Input shadow | `src/shadowlogic.*`, `src/vmshadow.cpp` | Tells plugin and game event pointers apart by where events start in each layout. |
| Placement | `src/placement.*`, `src/pe.cpp` | One rule for plugins with their own library reader, used by the host, the startup check and the Mover. |

## 0.9.1 (experimental)

0.9.0 could load a 1.6 plugin on 1.7 and translate its Address Library IDs. What still broke was what the plugin had
compiled into its own code: hook positions, vtable layouts, structure offsets, its own file reader. 0.9.1 goes after those.

**Status:** builds with MSVC, passes the automated tests. In-game testing is in progress. Every new mechanism has its own
switch (see [Settings](#new-settings)).

### More plugins can work

- **Menus and input handlers.** 1.7.99 added two functions in the middle of `MenuEventHandler` and
  `PlayerInputHandler`, so the game called the wrong functions of a 1.6 plugin's own menu or handler. Such classes now
  get a table in the game's layout before the plugin creates any object.
- **Hooks inside changed game functions.** 5,678 functions changed between 1.6.1170 and 1.7.104. A hook placed at
  "function + offset" could miss, or hit a different call. The bridge now knows where 57,949 of those calls are in
  1.7.104, and writes the hook at the right one if it moved.
- **Plugins that read the Address Library file themselves.** They are given a translated copy when they open the library
  of their own game version. Before, the bridge could not help them.
- **Simulated input.** Plugins that press keys or trigger attacks through the game's input queue wrote to the 1.6 place.
  An optional input shadow sends those writes to the 1.7 place. You are asked once per plugin.
- **720 more IDs.** About 36,000 IDs of 1.6.1170 do not exist in the 1.7 library. For 720 of them the new ID was found by
  comparing the code of both game versions.

### Your saves

- **Moving a plugin into `Legacy\` keeps its saved data.** The bridge reads what the plugin stored in the save before it
  was hosted and hands it over once. In 0.9.0 the plugin started fresh and its old data was dropped at the next save.
- The other direction is not covered in 0.9.1: a plugin moved **out** of `Legacy\` does not see data it saved while hosted. Keep a
  save from before the move.

### Fewer wrong suggestions

- 0.9.0 judged some plugins by how their DLL looks, and suggested moving plugins that worked. A move is now suggested only
  when SKSE itself refuses the plugin, when it really stopped the game with an Address Library error, or when a plugin
  in `Legacy\` declares support for your game version or was seen running on it without the bridge.
- A plugin that reached the main menu on your game version is reported as working and is never offered a move.

### Mover

- New interface, dark by default, with a light theme in Settings. The choice is remembered.
- Each plugin is shown with the reason it is where it is. The log can be copied or hidden.

### New settings

In `LegacyHost.ini`. All default to 1; set to 0 to get the 0.9.0 behaviour.

| Setting | Controls |
|---|---|
| `[Translate] matched_remaps` | the 720 IDs found by code comparison |
| `[Translate] file_loader` | translated library file for plugins that read it themselves |
| `[Compatibility] move_hooks` | hooks inside changed functions |
| `[Compatibility] derived_vtables` | plugins' own menus and input handlers |

The input shadow is chosen per plugin and saved as `"shadow_input"` in
`Data\SKSE\Plugins\SKSE-Bridge\ShadowVM\<plugin>.dll.json`.

### Known limits

Potential problems, ranked by urgency, with what to do now: [KNOWN-ISSUES.md](docs/KNOWN-ISSUES.md).

- Plugins with fixed game addresses, or that find code by byte patterns, are not supported.
- Inside changed functions only 5-byte call/jump hooks (and removing such a call) can be moved. Other byte patches there
  are still refused, and the plugin runs without that feature.
- The moved-hook table is for 1.6.1170 plugins on 1.7.104 only.
- Structures a plugin receives from the game, instead of through an Address Library ID, are not translated.
- If a native 1.7 version of a plugin exists, use that instead.

### How the code changed

For developers. Nothing here changes a plugin's file on disk.

| Area | Files | What it does |
|---|---|---|
| Derived classes | `src/vtderive.*`, `src/vtderive_win.cpp` | Finds the plugin's vtables by RTTI, builds a second one and repoints the constructors before static initializers run. From the insertion point on, a slot checks the return address: the plugin's own calls keep the 1.6 numbering, the game gets 1.7. |
| Moved hooks | `src/sitemap.*`, `src/patchaudit.cpp` | Lets the plugin's write happen, undoes it, writes the hook at the call's new offset, and corrects the original-function pointer the plugin saved. |
| Own file readers | `src/libfile.*`, `src/interpose.cpp` | Writes the translated table as a format 2 library and returns it from the plugin's file-open calls. |
| Input shadow | `src/shadowlogic.*`, `src/vmshadow.cpp` | The shadow layout now supports several ranges that moved by different amounts. |
| Matched IDs | `src/remaps.*`, `src/remaps_matched.inc` | ID pairs only, applied after the hand-verified ones. |
| Co-save import | `src/cosavefile.*`, `src/skseproxy.cpp` | Reads the save's `.skse` before hosted plugins get the "game loaded" message. |
| Placement | `src/placement.*`, `src/evidence.*`, `src/observe.cpp` | Records what plugins did on this game version; bridge and Mover use the same rules. |
| Mover | `tools/mover/` | All controls are drawn by the program itself. |
| Generators | `tools/idmatch/` | Produce both tables from your own copies of the two game executables. |

The generated tables contain Address Library IDs and offsets inside functions. They contain no game code and no Address
Library offsets. Method and numbers: [ID-MATCHING.md](docs/research/1.7-transition/ID-MATCHING.md),
[HOOK-SITES.md](docs/research/1.7-transition/HOOK-SITES.md). Test steps: [TEST_PLAN.md](docs/TEST_PLAN.md).
