# Known issues (0.9.3)

What can go wrong with SKSE-Bridge 0.9.3, most urgent first. **Urgency** is how much damage the problem can do,
weighed by how likely it is. Each entry says who is affected, what you would see, and what you can do now.

**Read first:** the new mechanisms of 0.9.1 and 0.9.2 pass the automated tests and were checked as Windows code outside the
game, but have not yet been confirmed in game. Each has its own switch in `LegacyHost.ini`, so you can turn one off
if it causes trouble.

| # | Urgency | Issue | Who is affected | Fix |
|---|---|---|---|---|
| 1 | Medium-high | [Moving a plugin into or out of `Legacy\`: not yet tested in game](#1-moving-a-plugin-into-or-out-of-legacy-not-yet-tested-in-game) | Plugins that store data in the save | Testing |
| 2 | Medium-high | [A wrongly matched ID can call the wrong function](#2-a-wrongly-matched-id-can-call-the-wrong-function) | Plugins using one of the 720 matched IDs | Mitigation available |
| 3 | Medium | [A moved hook may be left out](#3-a-moved-hook-may-be-left-out) | 1.6.1170 plugins with hooks inside changed functions | Needs a real case |
| 4 | Medium | [Plugins that read the library file themselves may not be recognised](#4-plugins-that-read-the-library-file-themselves-may-not-be-recognised) | SKSE64-style plugins with their own reader | Needs a real case |
| 5 | Medium | [Input shadow: cost per frame](#5-input-shadow-cost-per-frame) | Plugins that simulate input | Open |
| 6 | Medium | [Own menus and input handlers: edge cases](#6-own-menus-and-input-handlers-edge-cases) | Plugins with their own menu or handler classes | Open |
| 7 | Low | [Default objects passed to the game by number](#7-default-objects-passed-to-the-game-by-number) | Plugins that hand a default object number to a game function | Open |
| 8 | Low | [A plugin that cannot read the 1.7 library stops the game once](#8-a-plugin-that-cannot-read-the-17-library-stops-the-game-once) | Plugins in the wrong folder | By design |
| 9 | Low | [Advice to move plugins that read the library file themselves is new](#9-advice-to-move-plugins-that-read-the-library-file-themselves-is-new) | Same as 4 | Testing |
| 10 | Low | [The Mover lost some list features](#10-the-mover-lost-some-list-features) | Mover users | Open |
| 11 | Low | [Plugins inside and outside `Legacy\` cannot message each other by name](#11-plugins-inside-and-outside-legacy-cannot-message-each-other-by-name) | Plugin pairs split between the two folders | Not planned |

---

### 1. Moving a plugin into or out of `Legacy\`: not yet tested in game
- **What should happen:** the plugin keeps what it stored in the save, in both directions. If a save holds both an older
  copy from `Legacy\` and data the plugin saved itself later, the later data is used.
- **How:** into `Legacy\`, the bridge gives the plugin the data it saved itself. Out of `Legacy\`, the bridge gives SKSE a
  temporary copy of the save's `.skse` file with the plugin's data where SKSE looks for it. Your save file is not changed
  by loading it.
- **Tested so far:** on a model of SKSE's save and load code, not in the game.
- **Now:** keep a save from before the move. Look for `[cosave] import:` (into) or `[cosave] hand-back:` (out of) in the log.
- **Needs:** SKSE-Bridge must stay installed, with `cosave_multiplex=1` and `messaging_fanout=1` (both default). If you
  uninstall the bridge, data stored by hosted plugins is dropped at the next save.

### 2. A wrongly matched ID can call the wrong function
- **What you see:** a feature of the plugin misbehaves or the game crashes, without the usual clear "missing ID" line.
- **Why:** 720 IDs that 1.7 dropped were matched by comparing the code of both game versions. They were checked several
  ways, but a match is evidence, not proof. A missing ID fails clearly; a wrong one does not.
- **Now:** the log marks these IDs with `(matched)`. If a plugin that uses one misbehaves, set
  `[Translate] matched_remaps=0` and compare.

### 3. A moved hook may be left out
- **What you see:** `moved hook NOT written` in the log, and that plugin feature does not work. The game itself is fine.
- **Why:** the plugin remembered "the function this call went to" at the old place, which is wrong on 1.7. The bridge
  corrects that value in the plugin's data, or redirects calls to it. If neither is possible, the hook is left out rather
  than risk calling the wrong function or crashing.
- **Now:** nothing to do; report the plugin with the log.

### 4. Plugins that read the library file themselves may not be recognised
- **What you see:** the plugin's block says `loaded natively` instead of `file_loader`, or a `WARNING ... has not
  opened versionlib-...` line after it loads.
- **Why:** these plugins are recognised by the names and functions in their DLL, and no such plugin has been tested
  yet. One that opens the file in an unusual way can still read the original 1.6 file and get wrong addresses.
- **Now:** if you see that warning, remove the plugin from `Legacy\` (or set `[Targets] <dll>=native`) and report it.

### 5. Input shadow: cost per frame
- **Cost:** every access of a shadowed plugin to the input queue is redirected one at a time, about 30 times per simulated
  key press. Outside the game (Wine) this cost about half a millisecond per frame. Nearly all of it is Windows handing each
  access to the bridge, not the bridge's own work, so it cannot be made much smaller. On real Windows it is probably lower,
  but has not been measured. It matters only for a plugin that touches the queue every frame.
- **Now:** if input gets sluggish or wrong, set `"shadow_input": false` in
  `Data\SKSE\Plugins\SKSE-Bridge\ShadowVM\<plugin>.dll.json`.

### 6. Own menus and input handlers: edge cases
- A plugin function that ends by jumping straight into another of its own handler functions can reach the wrong one.
- If every menu class in a plugin has eight or more functions (input handler classes: seven or more), the bridge cannot
  tell which layout it was built with and leaves it alone (logged). It does not guess, for example from the build date: a
  wrong guess would break a menu that works.
- If the bridge could not prepare the plugin before it started, objects it already created keep the old layout (logged
  as a note).
- **Now:** `[Compatibility] derived_vtables=0` turns this off; the class is then only reported, as in 0.9.0.

### 7. Default objects passed to the game by number
- 1.7.99 added six entries to the engine's numbered table of default forms, so every number from 188 on changed. A hosted
  plugin that reads the table gets a copy in its own order (new in 0.9.2, not yet confirmed in game).
- Not covered: a plugin that passes such a number to a game function, which then looks it up in the game's own table. The
  numbers used for this in practice (actions) are below 188 and did not change.
- A change a plugin makes to the table reaches the game when the plugin next asks for the table, or at SKSE's next message.
- **Now:** `[Compatibility] default_objects=0` gives the plugin the game's table as it is.

### 8. A plugin that cannot read the 1.7 library stops the game once
- The bridge suggests moving a plugin only after it has seen a real failure. So the first start after installing such
  a plugin still stops with the plugin's own Address Library error. The next start names it and offers the move.

### 9. Advice to move plugins that read the library file themselves is new
- When SKSE refuses such a plugin, or it stopped the game with an Address Library error, the bridge and the Mover now suggest
  `Legacy\`. Before, they said it needed a new build. Whether it then works is issue 4.

### 10. The Mover lost some list features
- Column resizing, collapsible groups, selecting part of the text in the details and log panes (use **Copy log**),
  screen-reader support for the plugin list, and row tooltips.

### 11. Plugins inside and outside `Legacy\` cannot message each other by name
- Hosted plugins share the bridge's SKSE identity. Hosted plugins can message each other. A plugin outside `Legacy\` cannot
  send to a hosted one by name, and cannot listen to one by name either: SKSE does not know that name.
- **Now:** keep plugins that talk to each other in the same folder.

---

## Not supported

These are not bugs; they are outside what 0.9.3 tries to do:
- Plugins with fixed game addresses, or that find code by byte patterns.
- Byte patches inside game functions that changed, other than 5-byte call/jump hooks.
- Hook moving for version pairs other than 1.6.1170 plugins on 1.7.104.
- Structures a plugin receives from the game instead of through an Address Library ID (for example
  `AttackBlockHandler`, `CreateGrassParams`).
- Plugin classes derived from `BSSystemUtility` or `BSSaveDataSystemUtility`: reported only.

Reporting a problem: include `SKSE-Bridge.log` (in `Documents\My Games\Skyrim Special Edition\SKSE\`) and the plugin's
name and version.
