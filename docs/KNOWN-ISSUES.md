# Known issues (0.9.1)

What can go wrong with SKSE-Bridge 0.9.1, most urgent first. **Urgency** is how much damage the problem can do,
weighed by how likely it is. Each entry says who is affected, what you would see, and what you can do now.

**Read first:** the new mechanisms of 0.9.1 pass the automated tests and were checked as Windows code outside the
game, but have not yet been confirmed in game. Each has its own switch in `LegacyHost.ini`, so you can turn one off
if it causes trouble.

| # | Urgency | Issue | Who is affected | Fix |
|---|---|---|---|---|
| 1 | High | [Moving a plugin out of `Legacy\` loses what it saved while hosted](#1-moving-a-plugin-out-of-legacy-loses-its-saved-data) | Plugins that store data in the save | Planned next |
| 2 | Medium-high | [A wrongly matched ID can call the wrong function](#2-a-wrongly-matched-id-can-call-the-wrong-function) | Plugins using one of the 720 matched IDs | Mitigation available |
| 3 | Medium | [A moved hook may be left out](#3-a-moved-hook-may-be-left-out) | 1.6.1170 plugins with hooks inside changed functions | Needs a real case |
| 4 | Medium | [Plugins that read the library file themselves may not be recognised](#4-plugins-that-read-the-library-file-themselves-may-not-be-recognised) | SKSE64-style plugins with their own reader | Needs a real case |
| 5 | Medium | [Input shadow: cost per frame and one edge case](#5-input-shadow-cost-per-frame-and-one-edge-case) | Plugins that simulate input | Open |
| 6 | Medium | [Own menus and input handlers: edge cases](#6-own-menus-and-input-handlers-edge-cases) | Plugins with their own menu or handler classes | Open |
| 7 | Medium | [Moving a plugin into `Legacy\`: first real-save test pending](#7-moving-a-plugin-into-legacy-first-real-save-test-pending) | Plugins that store data in the save | Testing |
| 8 | Low | [Default objects from index 188 are shifted](#8-default-objects-from-index-188-are-shifted) | Plugins that read default forms by index | Not planned |
| 9 | Low | [A plugin that cannot read the 1.7 library stops the game once](#9-a-plugin-that-cannot-read-the-17-library-stops-the-game-once) | Plugins in the wrong folder | By design |
| 10 | Low | [The Mover does not suggest plugins that read the library file themselves](#10-the-mover-does-not-suggest-plugins-that-read-the-library-file-themselves) | Same as 4 | After 4 |
| 11 | Low | [The Mover lost some list features](#11-the-mover-lost-some-list-features) | Mover users | Open |
| 12 | Low | [Plugins loaded by SKSE cannot message a hosted plugin by name](#12-plugins-loaded-by-skse-cannot-message-a-hosted-plugin-by-name) | Plugin pairs split between the two folders | Not planned |

---

### 1. Moving a plugin out of `Legacy\` loses its saved data
- **What you see:** after moving a plugin from `Legacy\` back to `Data\SKSE\Plugins` (for example when its author
  releases a 1.7 version), it starts as if it had never been used in that save.
- **Why:** while hosted, its data is stored inside the bridge's own save block. A plugin loaded by SKSE never looks there.
- **Now:** make that move on a new game, or keep a save from before it.
- **Fix:** planned next. The bridge will hand the data back once, the first time the plugin runs natively.

### 2. A wrongly matched ID can call the wrong function
- **What you see:** a feature of the plugin misbehaves or the game crashes, without the usual clear "missing ID" line.
- **Why:** 720 IDs that 1.7 dropped were matched by comparing the code of both game versions. They were checked several
  ways, but a match is evidence, not proof. A missing ID fails clearly; a wrong one does not.
- **Now:** the log marks these IDs with `(matched)`. If a plugin that uses one misbehaves, set
  `[Translate] matched_remaps=0` and compare.

### 3. A moved hook may be left out
- **What you see:** `moved hook NOT written` in the log, and that plugin feature does not work. The game itself is fine.
- **Why:** the plugin remembered "the function this call went to" at the old place, which is wrong on 1.7. The bridge
  corrects that value in the plugin's data. If the plugin keeps it somewhere the bridge cannot find, the hook is left
  out rather than risk calling the wrong function.
- **Now:** nothing to do; report the plugin with the log.

### 4. Plugins that read the library file themselves may not be recognised
- **What you see:** the plugin's block says `loaded natively` instead of `file_loader`, or a `WARNING ... has not
  opened versionlib-...` line after it loads.
- **Why:** these plugins are recognised by the names and functions in their DLL, and no such plugin has been tested
  yet. One that opens the file in an unusual way can still read the original 1.6 file and get wrong addresses.
- **Now:** if you see that warning, remove the plugin from `Legacy\` (or set `[Targets] <dll>=native`) and report it.

### 5. Input shadow: cost per frame and one edge case
- **Cost:** every access of a shadowed plugin to the input queue is redirected one at a time. Outside the game this
  cost about half a millisecond per frame for one simulated key press; on Windows it is likely lower, but has not
  been measured. It matters only for a plugin that touches the queue every frame.
- **Edge case:** a plugin that adds an event itself and, in the same frame on the same thread, hands the whole queue to
  a game function can have that event read from the wrong place.
- **Now:** if input gets sluggish or wrong, set `"shadow_input": false` in
  `Data\SKSE\Plugins\SKSE-Bridge\ShadowVM\<plugin>.dll.json`.

### 6. Own menus and input handlers: edge cases
- A plugin function that ends by jumping straight into another of its own handler functions can reach the wrong one.
- If every handler class in a plugin has eight or more functions, the bridge cannot tell which layout it was built
  with and leaves it alone (logged).
- If the bridge could not prepare the plugin before it started, objects it already created keep the old layout (logged
  as a note).
- **Now:** `[Compatibility] derived_vtables=0` turns this off; the class is then only reported, as in 0.9.0.

### 7. Moving a plugin into `Legacy\`: first real-save test pending
- 0.9.1 reads the save's `.skse` file to give a newly hosted plugin the data it saved before. This has been tested on
  built test files only.
- **Now:** try it on a copy of your save. Look for `[cosave] import:` in the log.

### 8. Default objects from index 188 are shifted
- 1.7.99 inserted default objects at index 188 (+1) and 264 (+5). A plugin that reads default keywords or forms by
  index from there gets a different one. The log warns (`default objects: ...`); it is not translated.

### 9. A plugin that cannot read the 1.7 library stops the game once
- The bridge suggests moving a plugin only after it has seen a real failure. So the first start after installing such
  a plugin still stops with the plugin's own Address Library error. The next start names it and offers the move.

### 10. The Mover does not suggest plugins that read the library file themselves
- Place them in `Legacy\` by hand for now.

### 11. The Mover lost some list features
- Column resizing, collapsible groups, selecting part of the text in the details and log panes (use **Copy log**),
  screen-reader support for the plugin list, and row tooltips.

### 12. Plugins loaded by SKSE cannot message a hosted plugin by name
- Hosted plugins share the bridge's SKSE identity. Hosted plugins can message each other; a plugin outside `Legacy\`
  cannot reach one inside by its name. Keep plugins that talk to each other in the same folder.

---

## Not supported

These are not bugs; they are outside what 0.9.1 tries to do:
- Plugins with fixed game addresses, or that find code by byte patterns.
- Byte patches inside game functions that changed, other than 5-byte call/jump hooks.
- Hook moving for version pairs other than 1.6.1170 plugins on 1.7.104.
- Structures a plugin receives from the game instead of through an Address Library ID (for example
  `AttackBlockHandler`, `CreateGrassParams`).
- Plugin classes derived from `BSSystemUtility` or `BSSaveDataSystemUtility`: reported only.

Reporting a problem: include `SKSE-Bridge.log` (in `Documents\My Games\Skyrim Special Edition\SKSE\`) and the plugin's
name and version.
