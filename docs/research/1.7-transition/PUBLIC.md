# What changed for SKSE plugins in Skyrim SE 1.7.99 / 1.7.104

A technical reference for plugin developers, written from a binary comparison of `SkyrimSE.exe` 1.6.1170 and 1.7.104,
the SKSE 2.3.1 source and CommonLibSSE-NG. It is independent of any particular compatibility tool. Last updated
2026-12-03.

Every claim is tagged:

- **Confirmed**: checked directly in the executables or in source code; method stated.
- **Reported**: published by another developer or project; not reproduced here.
- **Hypothesis**: plausible, not yet tested.

The analysis scripts and raw result files are published alongside this document (`scripts/`, `evidence/`), so every
number can be reproduced from your own copies of the executables and Address Library.

---

## Short version

- Address Library IDs **did not** get renumbered. 1.7 keeps the 1.6 ID space; about 92% of IDs carry over.
- The Address Library **file format** changed (format 5), and SKSE 2.3 disables Address Library plugins built before
  2025-05-26 unless they set a new flag or list 1.7 explicitly.
- Only two polymorphic engine classes changed base-class layout: **`SkyrimVM` (+0x10 at 0x180)** and
  **`PlayerCharacter` (+8 at 0x2D8)**. Both because new event sinks were added.
- **Input handler and menu-input interfaces gained two virtual functions at slot 2** (motion gesture and gyro/sixaxis),
  shifting every later slot by 2 in 44 input-related vtables.
- **Default object indices shifted** (+1 from index 188, +6 from 263). Reading a default keyword by its 1.6 index
  silently returns the wrong form.
- About 3,400 functions were recompiled. Even in functions whose size did not change, about 1 in 100 call sites moved.

Most of the new code is Nintendo Switch functionality merged into the PC build: amiibo, Joy-Con motion gestures and
gyro aiming. The executable contains strings such as "Simulates a player touching an Amiibo to the NFC reader on a
Switch" and INI settings like `bEnableSixaxisBowAiming:Controls`. **Confirmed** (string table diff).

---

## 1. Address Library

| | 1.6.1170 | 1.7.104 |
|---|---|---|
| File | `versionlib-1-6-1170-0.bin` | `versionlib-1-7-104-0.bin` |
| Format | 2: delta-encoded stream | 5: header, then one `u32` offset per ID (0 = absent) |
| IDs | 428,461 | 435,162 |
| IDs in both | 392,538 | |
| Dropped | 35,923 | |
| New | | 42,624 (IDs 522,615–565,758) |

**Confirmed**.

Most dropped IDs are not functions: 25,360 are in `.rdata`, 1,156 in `.data`, 6,093 are code without unwind data. Of
the 3,314 dropped IDs that were real function starts, 295 reappear as code-identical functions under a single new ID.
Those are probably renumberings, but they are unverified candidates. **Confirmed** as counts.

1.7.104 kept every 1.7.99 ID, but 310,115 offsets differ: it is a full relink. Plugins with hardcoded 1.7.99
addresses need a 1.7.104 build. **Confirmed** (Address Library files).

### SKSE's new check

SKSE 2.3.x adds `kVersionIndependentEx_AddressLibraryV5` (bit 1 of `versionIndependenceEx`). If a plugin claims
Address Library independence without this bit and its PE build timestamp is between 1986-06-26 and 2025-05-26, SKSE
disables it with "must be recompiled for new address library", unless the running version is in the plugin's
`compatibleVersions` list. **Confirmed** (SKSE 2.3.1 `PluginManager.cpp`).

Watch out: linkers that write a content hash into `TimeDateStamp` (lld, MSVC `/Brepro`) produce effectively random
dates, so the check may pass or fail by chance. Set the flag explicitly.

---

## 2. `SkyrimVM`: the "Papyrus VM change"

The script engine itself (`BSScript::Internal::VirtualMachine`) shows no vtable change; no class in the `BSScript`
namespace changed slot count. **Confirmed**. What changed is `SkyrimVM`, the game-side object that owns the Papyrus VM
pointer, the update registrations and a set of event sinks.

Two new event-sink bases were inserted at 0x180:

| Base subobject | 1.6.1170 | 1.7.104 |
|---|---|---|
| `BSTEventSink<TESAmiiboTouchEvent>` | — | 0x180 |
| `BSTEventSink<TESAmiiboForcedStopDetectionEvent>` | — | 0x188 |
| `BSTEventSink<TESPlayerBowShotEvent>` | 0x180 | 0x190 |
| `BSTEventSink<TESFastTravelEndEvent>` | 0x188 | 0x198 |
| `BSTEventSink<PositionPlayerEvent>` | 0x190 | 0x1A0 |
| `BSTEventSink<BSScript::StatsEvent>` | 0x198 | 0x1A8 |
| `BSTSingletonSDM<SkyrimVM>` | 0x1A0 | 0x1B0 |
| `BSTEventSource<SkyrimScript::StatsEvent>` | 0x1A8 | 0x1B8 |

Everything after moved by 0x10: the VM pointer (`impl` / class registry) 0x200 → 0x210, the update lock and
registration sets, and the allocation size 0x8978 → 0x8988. **Confirmed** (RTTI base displacements; SKSE 2.3.1
header asserts).

The engine agrees: of all instructions that read through the `SkyrimVM` singleton pointer, 61 read `+0x200` in 1.6.1170
and the same 61 read `+0x210` in 1.7.104. **Confirmed** (instruction scan), matching the count first published by
the Enderal SE developer ([commit 3939ba1](https://git.eddoursul.win/enderal/enderalse/commit/3939ba1daa3106c95cb4e995cdbd6b0eb3dc3cd3)).

**Who breaks:** any plugin that gets the VM through `SkyrimVM::GetSingleton()->impl`. In CommonLib this includes
`BSScript::Internal::VirtualMachine::GetSingleton()` and the argument marshalling of native Papyrus functions. The
reported symptoms are "Failed to get vm type id for class …", Papyrus functions doing nothing, and crashes in
marshalling code. **Reported** (Enderal SE).

**Who does not:** plugins that only use the VM pointer SKSE hands to the Papyrus registration callback.

**Fix:** rebuild with a CommonLib version that reads `impl` through a versioned accessor (CommonLibSSE-NG with 1.7
support, or the MIT fork [CommonLibSSE-GG](https://github.com/eddoursul/CommonLibSSE-GG)), or use the SKSE-provided
pointer.

---

## 3. `PlayerCharacter`

A new base `BSTEventSink<BSSystemEvent>` was inserted at 0x2D8; everything after moved by 8.

| Base subobject | 1.6.1170 | 1.7.104 |
|---|---|---|
| `BSTEventSink<BSSystemEvent>` | — | 0x2D8 |
| `BSTEventSource<BGSActorCellEvent>` | 0x2D8 | 0x2E0 |
| `BSTEventSource<BGSActorDeathEvent>` | 0x330 | 0x338 |
| `BSTEventSource<PositionPlayerEvent>` | 0x388 | 0x390 |

The engine's own accesses through the player singleton: all 399 accesses at or after 0x2D8 in 1.6.1170 appear in
1.7.104 with the displacement increased by exactly 8; accesses below 0x2D8 are unchanged. **Confirmed**.

**What moved:** every player-specific field: player runtime data (quest targets lock, quest log, crime values),
skills, perk points, tint masks, race data, player flags, teammate count, last riding horse, the three player event
sources. **Confirmed** for the event sources and the SKSE-asserted fields; the rest per CommonLibSSE-NG
`PlayerCharacter.h`.

**What did not:** everything in the `Actor`/`Character` part before 0x2D8.

**The event-source trap.** CommonLib's `player->AddEventSink<BGSActorCellEvent>(sink)` is inline. It computes the
source address from the player pointer and takes the source's spin lock. Built for one layout and run on the other,
it locks a field that is not a lock and appends to the wrong list. A startup hang while registering event listeners has
been observed for a 1.7-built plugin running on 1.6.1170, consistent with this mechanism. **Strong** for that direction
(layout confirmed, cause inferred); **Hypothesis** for a 1.6-built plugin on 1.7.

---

## 4. Input interfaces and other vtables

Two virtual functions were added to the input interfaces: `ProcessMotionGesture` (slot 2) and `ProcessSixaxis`
(slot 3). Every 1.6 slot from 2 moved up by 2.

| Interface | 1.6.1170 | 1.7.104 |
|---|---|---|
| `PlayerInputHandler` | 0 dtor, 1 CanProcess, 2 Thumbstick, 3 MouseMove, 4 Button | 0 dtor, 1 CanProcess, **2 MotionGesture, 3 Sixaxis**, 4 Thumbstick, 5 MouseMove, 6 Button |
| `MenuEventHandler` | 0 dtor, 1 CanProcess, 2 Kinect, 3 Thumbstick, 4 MouseMove, 5 Button | 0 dtor, 1 CanProcess, **2 MotionGesture, 3 Sixaxis**, 4 Kinect, 5 Thumbstick, 6 MouseMove, 7 Button |

**Confirmed** by where overrides moved: `LookHandler`'s thumbstick override goes from slot 2 to slot 4 and a new
override appears at slot 3 (gyro look). `Inventory3DManager`'s thumbstick and mouse overrides go from 3–4 to 5–6.
Matches CommonLibSSE-NG.

A note for anyone repeating this analysis: you cannot find the insertion point by comparing Address Library IDs of
slot targets. The default implementations are identical one-instruction stubs, and the library assigns their IDs
arbitrarily between versions. Use classes that override the slots.

Vtables affected: 44 input-related ones plus 13 platform/system ones (57 grew; 2 BNET classes shrank). **Confirmed**:

- **Player input:** Activate, AttackBlock, AutoMove, Jump, Look, Movement, ReadyWeapon, Run, Shout, Sneak, Sprint,
  TogglePOV, ToggleRun handlers; `HeldStateHandler`.
- **Camera states** (input vtable at subobject 0x20): Bleedout, Dragon, FirstPerson, Free, Horse, ThirdPerson.
- **Menus** (input vtable at subobject 0x30): Cursor, Favorites, Journal, Lockpicking, ModManager, RaceSex, Stats;
  `MistMenu` at 0x48.
- **Other input handlers:** `Inventory3DManager`; the map handlers (Input, Look, Move, Zoom); the LocalMap and
  Marketplace menu input handlers; Click, ConsoleOpen, Direction, Favorites, MenuOpen, QuickSaveLoad and Screenshot
  handlers.
- **System utilities:** `BSSystemUtility` +1 at slot 2; `BSSaveDataSystemUtility` +6 at slot 5.
- **Platform and store:** `BSGamerProfile` +2; `BSUserContentSearcherAgent` +3; marketplace content classes +2; BNET
  download classes +1.

Only the input vtables of the camera states and menus changed. Their primary vtables (`TESCameraState`, `IMenu`) have
the same slot count in both versions. **Confirmed**.

**What an old plugin experiences:**

- **Hooking an input slot ≥ 2.** For example, slot 4 of `TogglePOVHandler` (`ProcessButton` on 1.6) replaces
  `ProcessThumbstick` on 1.7.
- **Implementing its own handler class.** The game calls slots 2 and 3 on the plugin's object, whose vtable has the
  1.6 layout, so the wrong function runs.

---

## 5. Default objects

The engine's default-object table gained entries in the middle:

| New index | Inserted |
|---|---|
| 188 | `Help Manual NX` |
| 264–268 | `Help - Motion - Attack/Block`, `Help - Motion - Bow Aiming`, `Help - Motion - Magic Aiming`, `Help - Motion - Lockpicking`, `Help - Amiibo` |

Every index from 188 moved by 1, and every index from 263 by 6. **Confirmed** (engine name table); the same mapping is in
CommonLibSSE-NG `BGSDefaultObjectManager.cpp`. The total is 366 in 1.6.1170 and 372 in 1.7.104 (from
the constructor), so these are all the new entries.

Example: index 189 is `Keyword - Type Armor` on 1.6.1170 and `Keyword - Type Ammo` on 1.7.104. A plugin built against
1.6 headers that asks for the armor-type keyword gets the ammo keyword. Nothing crashes; item filters, sorting and
loot rules quietly misbehave. Affected entries include the item-type keywords and weapon/armor material keywords.

**Fix:** use a CommonLib version with the 1.7 index mapping; never index the default-object array with a hardcoded
1.6 number.

---

## 6. Other layout changes (from CommonLibSSE-NG, not verified here)

The method used above (RTTI base displacements) only sees base-class changes. CommonLibSSE-NG additionally marks these
member changes for 1.7.99. **Reported**:

| Type | Change |
|---|---|
| `BSInputEventQueue` | runtime data 0x20 → 0x28; queue head/tail 0x380/0x388 → 0x558/0x560 |
| `AttackBlockHandler` | runtime data 0x18 → 0x58 |
| `LookHandler` | new data block at 0x10 |
| `LockpickingMenu`, `BookMenu`, `TESTopicInfo`, `bhkWorld` | new runtime data |
| `CreateGrassParams` | members from 0x30 moved +4 |
| Renderer `BSGraphics::State` | runtime data 0x60 → 0x70 |

---

## 7. Recompiled functions and hooks

For the 88,772 Address Library IDs that are function starts in both versions:

| | Count |
|---|---|
| Size unchanged | 85,334 |
| Size changed | 3,438 |
| Size unchanged, instruction boundaries differ | 524 |

For every direct `call` inside a function whose size did not change (239,622 sites), checked at the same offset in
1.7.104:

| | Sites |
|---|---|
| Still a call/jump | 236,504 |
| Now inside another instruction | 2,567 |
| On an instruction boundary but not a call | 551 |

Of the sites that are still calls, 2,025 call a different function than before. **Confirmed**.

Example, ID 40445 (same size, 0xAB0, in both versions): the call at +0x282 in 1.6.1170 is at +0x268 in 1.7.104. On
1.7.104, +0x282 is the middle of a `mulss` instruction. SSE Engine Fixes hooks exactly this call and moved its offset
in its 1.7.99 port.

**Lesson:** "the function is the same size" is not evidence that a hook offset is still valid. Check the opcode and
the instruction length at the exact address before writing.

Some functions survived under new IDs. For example, `LookHandler`'s thumbstick handler is ID 42425 on 1.6.1170 and
523968 on 1.7.104, starting with the same instructions. Calls by the old ID fail. **Confirmed**.

---

## 8. Diagnosing a plugin on 1.7

| Symptom | Likely cause |
|---|---|
| `skse64.log`: "must be recompiled for new address library" | Address Library plugin built before 2025-05-26 without the v5 flag |
| Plugin's own dialog: cannot open or unsupported address library | Plugin's CommonLib predates format 5 |
| "Failed to get vm type id for class", dead Papyrus functions | `SkyrimVM::impl` read at 0x200 |
| Startup hang while registering player event sinks | Player event source at the wrong offset |
| Input features react to the wrong input | Input vtable slot shifted by 2 |
| Wrong keyword or form used, no crash | Default-object index shift |
| Crash later in game code, no plugin frame | In-function hook landed inside an instruction |
| Crash at a strange address when calling a game function | ID dropped or renumbered in 1.7 |

To check which of your IDs survived, compare your ID list with both libraries. Any Address Library reader works; the
format is described in section 1.

---

## 9. Checklist for plugin authors

1. Use a CommonLib with 1.7 support, and set `kVersionIndependentEx_AddressLibraryV5`.
2. Never hardcode `SkyrimVM` or `PlayerCharacter` member offsets; use versioned accessors.
3. For Papyrus, prefer the VM pointer SKSE passes to your registration callback.
4. Hook input virtuals through version-aware slot numbers; slots 2 and 3 are new.
5. Read default objects through the library's accessor, never by raw index.
6. Verify the bytes at every in-function hook site at runtime: opcode and instruction length.
7. Prefer function-start hooks and engine event sources over call-site patches.
8. Check every ID you use against the 1.7 Address Library.
9. Hardcoded addresses need separate 1.7.99 and 1.7.104 builds.

---

## 10. Open questions

- Whether 1.7.104 is layout-identical to 1.7.99. CommonLibSSE-GG states it is (**Reported**); no 1.7.99 executable
  was available here.
- Which of the 295 code-identical renumbering candidates are true renumberings.
- Whether any surviving ID changed its function signature.
- The names of three new static Papyrus native functions. Strings suggest amiibo functions (**Hypothesis**).
- The last two of the eight new default-object entries.

Corrections and additional evidence are welcome; please include the executable version, the method, and how to
reproduce it.

---

## References

- SKSE 2.3.1 source (`PluginManager.cpp`, `PapyrusVM.h`, `GameReferences.h`, `PluginAPI.h`), from the SKSE download.
- CommonLibSSE-NG, 1.7.99 support (`RUNTIME_SSE_1_7_99` markers, snapshot `9955ae3`).
- [eddoursul/CommonLibSSE-GG](https://github.com/eddoursul/CommonLibSSE-GG): MIT fork with 1.7 support.
- [Enderal SE commit 3939ba1](https://git.eddoursul.win/enderal/enderalse/commit/3939ba1daa3106c95cb4e995cdbd6b0eb3dc3cd3): `SkyrimVM` analysis and patch.
- [aers/EngineFixesSkyrim64](https://github.com/aers/EngineFixesSkyrim64): 1.7.99 port commits.
- Address Library for SKSE Plugins by meh321 (All in One package v13).
