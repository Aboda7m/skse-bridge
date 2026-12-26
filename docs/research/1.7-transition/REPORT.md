# Skyrim SE 1.6.1170 → 1.7.104: technical reference and SKSE-Bridge assessment

Research date: 2026-12-03. Primary inputs: `SkyrimSE.exe` 1.6.1170 and 1.7.104 (unpacked), Address Library All in One v13,
SKSE 2.2.3 and 2.3.1 sources, CommonLibSSE-NG `9955ae3` (from the local submodule pack), and the SKSE-Bridge source in
this repository at version 0.7.4 plus the uncommitted patch-guard change of 2026-12-02.

No implementation was changed for this report. Every analysis script is in `scripts/`, every raw result in `evidence/`.

Evidence tags used throughout:

| Tag | Meaning |
|---|---|
| **Confirmed** | Verified directly in the binaries, source code or a reproducible test, by the method stated next to it |
| **Strong** | Several independent sources agree, or consistent binary evidence with one remaining gap |
| **Reported** | Stated by another developer or project; not reproduced here |
| **Hypothesis** | Technically plausible explanation still needing a test |
| **Unverified defect** | Problem in this project's code found by reading its source: the logic is as stated, the effect has not been reproduced in game |

---

## 1. Executive summary

1.7.99 (August 2026, the "Creations" update; 1.7.104 is its hotfix) is the most disruptive runtime change since 1.6.629,
but in a narrower way than the 1.5 → 1.6 transition. The address space did not change: Address Library IDs keep their
1.6 numbering. What changed is a small set of engine objects and interfaces, almost all of it caused by Nintendo
Switch features being merged into the PC executable (amiibo, Joy-Con motion gestures, gyro aiming).

The changes that break existing plugins, in order of how many plugins they reach:

1. **Address Library file format 5** and SKSE's new build-date rule. Every Address Library plugin built before
   2025-05-26 is disabled by SKSE 2.3.x unless it lists 1.7.x explicitly. **Confirmed** (SKSE 2.3.1 source).
2. **`SkyrimVM` grew by 0x10 at offset 0x180** (two amiibo event-sink bases). The pointer to the Papyrus VM moved from
   +0x200 to +0x210; any plugin that resolves the VM through the singleton reads garbage. 61 engine sites read +0x200 in
   1.6.1170 and +0x210 in 1.7.104. **Confirmed** (RTTI base offsets, instruction scan).
3. **`PlayerCharacter` grew by 8 at offset 0x2D8** (a new `BSTEventSink<BSSystemEvent>` base). All 399 engine accesses
   through the player singleton at or after 0x2D8 moved by +8. **Confirmed**.
4. **Input handler interfaces gained two virtual functions** (`ProcessMotionGesture`, `ProcessSixaxis`) inserted at
   slot 2 of `PlayerInputHandler` and `MenuEventHandler`. 59 game vtables changed slot count, 44 of them input
   handlers, including every camera state and every menu that handles input. **Confirmed** (vtable comparison plus override placement).
5. **Default-object indices shifted.** One entry inserted at index 188 and five at 263, so a 1.6 plugin asking for
   "Keyword - Type Armor" gets "Keyword - Type Ammo" on 1.7. Silent, no crash. **Confirmed** (engine name table).
6. **Recompiled functions.** 3,438 functions changed size; 35,923 IDs disappeared, a few hundred of them as the same
   code under a new ID. In-function hook offsets miss in about 1% of call sites even in functions whose size did not
   change. **Confirmed**.

The Papyrus virtual machine itself (`BSScript::Internal::VirtualMachine`) shows no vtable change. The "VM change"
people talk about is the `SkyrimVM` wrapper's layout, not the script engine. **Confirmed at vtable level**; member
layout of the internal VM not verified.

For SKSE-Bridge: the address translation remains sound for 1.6 → 1.7. The shadow mechanisms address the two
highest-impact layout changes but only for pointers obtained through the singleton. Reading the source found three
potential defects in them (D1–D3) and a likely false positive in the vtable guard (V1); none is reproduced in game yet
(sections 14–16). The default-object
shift is not handled at all and is a good candidate for a generic fix.

---

## 2. Runtime history and scope

| Runtime | Date | SKSE | Note |
|---|---|---|---|
| 1.5.97 | 2019-11 | 2.0.17–2.0.20 | Last "SE" build; own Address Library numbering |
| 1.6.317 | 2021-11 | 2.1.0 | Anniversary Edition; new compiler; new ID space |
| 1.6.629 | 2022-09 | 2.2.0 | `TESObjectREFR`-derived layouts +8 (layout epoch 1) |
| 1.6.1130 | 2023-12 | 2.2.4 | Creations menu; `ControlMap`, `Renderer`, `TES`, `BGSSaveLoadManager` (epoch 2) |
| 1.6.1170 | 2024-01 | 2.2.6 | Baseline of this report |
| 1.7.99 | 2026-08 | 2.3.0 | "creations" in SKSE's version header; Address Library format 5 (epoch 3) |
| 1.7.104 | 2026-08 | 2.3.1 | "hotfix"; full relink of 1.7.99 |

Sources: SKSE `skse64_whatsnew.txt` and `skse_version.h` (2.3.1 tarball in `example-sources/skyrim/src`). The 1.7.99
public patch notes describe console mod storage, Creations bundles and crash fixes; none of the engine changes below
are mentioned ([Digital Citizen summary](https://www.digitalcitizen.life/skyrim-update-1-7-99-expands-mod-support-but-pc-players-may-want-to-protect-existing-modded-saves/)).

**Scope of this report.** Only 1.6.1170 → 1.7.104 is analysed in the binaries. No 1.7.99 executable was available.
Statements about 1.7.99 rest on its Address Library file and on sources that name it; the claim that 1.7.104 has no
layout change relative to 1.7.99 is **Reported** by the CommonLibSSE-GG README, not verified here.

---

## 3. Overview of the changes

| Area | What changed | Plugins affected | Fixable by address mapping? |
|---|---|---|---|
| Address Library | Format 2 → 5; SKSE build-date rule | All Address Library plugins built before 2025-05-26 | Loader-level: yes |
| `SkyrimVM` | +0x10 at 0x180 | Plugins using the VM singleton (CommonLib Papyrus marshalling) | No; layout |
| `PlayerCharacter` | +8 at 0x2D8 | Plugins reading player runtime data or player event sources | No; layout |
| Input interfaces | +2 virtual slots at index 2 | Plugins hooking or implementing input handlers, camera states, menu input | No; vtable |
| System utilities | `BSSystemUtility` +1 at 2, `BSSaveDataSystemUtility` +6 at 5 | Save/system hooks | No; vtable |
| Default objects | +1 at 188, +5 at 263 | Plugins using default keywords/forms by index | No; data index (hosted plugins: translated since 0.9.2, `src/defobj.h`) |
| Functions | 3,438 resized, 35,923 IDs dropped | Mid-function hooks, removed/renumbered functions | Partly |
| New engine features | Amiibo, gesture, sixaxis, marketplace bundles | New events only; no plugin depends on them yet | n/a |
| Other members (NG source) | `BSInputEventQueue`, `LookHandler`, `AttackBlockHandler`, `LockpickingMenu`, `BookMenu`, `bhkWorld`, `TESTopicInfo`, `CreateGrassParams`, renderer `State` | Plugins touching these | No; layout |

---

## 4. Address Library and relocation changes

### 4.1 File format

| | 1.6.1170 | 1.7.104 |
|---|---|---|
| File | `versionlib-1-6-1170-0.bin` | `versionlib-1-7-104-0.bin` |
| Format | 2 (delta-encoded stream) | 5 (header + dense `u32[id]`, 0 = absent) |
| IDs | 428,461 | 435,162 |
| Highest ID | 510,897 | 565,758 |

**Confirmed** (files read with `tools/compare_address_library.py`; layout in `docs/DESIGN.md`).

Old loaders cannot parse format 5. CommonLibSSE-NG before its 1.7 support classified 1.7.x as "SE" (minor version ≠ 6)
and looked for `version-1-7-x.bin`, or, in AE-only builds, rejected format 5 (`docs/DESIGN.md`, "Why a legacy plugin
fails"). **Confirmed** (source).

### 4.2 SKSE's compatibility rule

SKSE 2.3.x adds `kVersionIndependentEx_AddressLibraryV5` (bit 1 of `versionIndependenceEx`). A plugin that declares
`kVersionIndependent_AddressLibraryPostAE` without that bit is disabled with "must be recompiled for new address
library" when its PE build timestamp is between 520128000 and 1748217600 (1986-06-26 to 2025-05-26), unless the running
version is in its `compatibleVersions` list (`PluginManager.cpp`, SKSE 2.3.1 source, around lines 553–571; the comment there
cites commonlib-shared commit `804f07c`). **Confirmed**.

Consequences worth knowing:

- A plugin built after 2025-05-26 with an old library passes the check and then fails inside its own loader.
- Linkers that write a content hash into `TimeDateStamp` (lld, MSVC `/Brepro`) make this check effectively random; the
  bridge hit this in 0.5.0 (`docs/DESIGN.md`, "0.5.0 hotfix").

### 4.3 ID continuity 1.6.1170 → 1.7.104

| Measure | Value |
|---|---|
| IDs in both | 392,538 |
| IDs only in 1.6.1170 (dropped) | 35,923 |
| IDs only in 1.7.104 (new, 522,615–565,758) | 42,624 |
| Neighbour gaps identical (1.6.1170 vs 1.7.99) | 97.6% |

**Confirmed** (`scripts/idstats.py`; gap figure from `docs/DESIGN.md`).

Where the dropped IDs are in the 1.6.1170 image:

| Section | Kind | Dropped IDs |
|---|---|---|
| `.rdata` | constants, strings, tables | 25,360 |
| `.text` | no unwind entry (leaf functions, thunks, labels) | 6,093 |
| `.text` | function start with unwind entry | 3,314 |
| `.data` | globals | 1,156 |

Of the 3,314 dropped functions, comparing normalised instructions against the 4,979 new functions in 1.7.104:

| Result | Count | Meaning |
|---|---|---|
| Exactly one identical new function | 295 | Probably the same function under a new ID |
| Several identical new functions | 1,744 | Trivial stubs; not attributable |
| No identical new function | 1,257 | Changed or removed |
| Not decodable | 18 | |

**Confirmed** as counts (`evidence/renumbered_candidates.csv`). The 295 pairs are *candidates*: identical code
proves identical behaviour only if their callees and data references also map, which was not checked.
None of the four CommonLib-documented renumberings (e.g. 13358 → 523463 `TES::GetWaterHeight`) is among them,
because those functions also changed.

### 4.4 1.7.99 → 1.7.104

1.7.104 kept every 1.7.99 ID (435,154 → 435,162, 8 added) but 310,115 offsets differ. It is a full relink.
**Confirmed** (Address Library files). Plugins that hardcode 1.7.99 addresses (version-locked SKSE64-source plugins)
need a 1.7.104 rebuild; Address Library plugins do not.

---

## 5. Engine functions and binary changes

| Measure | 1.6.1170 | 1.7.104 |
|---|---|---|
| `.text` raw size | 23,862 KB | 24,345 KB |
| `.pdata` functions | 120,080 | 122,258 |

For the 88,772 IDs that are a function start in both versions:

| Result | Count |
|---|---|
| Address Library span unchanged | 85,334 |
| Span changed (function recompiled) | 3,438 |
| Span unchanged but instruction boundaries differ | 524 |

**Confirmed** (Capstone on both executables).

### 5.1 Call-site stability

For every `call rel32` in a function whose span is unchanged, the same offset was checked in 1.7.104:

| At the same offset in 1.7.104 | Sites |
|---|---|
| Still a call or jump | 236,504 |
| Inside another instruction | 2,567 |
| On an instruction boundary, but not a call | 551 |

Of the still-a-call sites, 2,025 call a different Address Library ID than in 1.6.1170. **Confirmed**.

Worked example, ID 40445, span 0xAB0 in both versions:

| | 1.6.1170 | 1.7.104 |
|---|---|---|
| +0x268 | inside `call` at +0x267 | `E8 F3 14 F0 FF` call → ID 36291 |
| +0x282 | `E8 69 15 F0 FF` call → ID 36291 | inside `mulss xmm9,[rip+…]` at +0x27D |

A plugin built for 1.6.1170 that hooks the call at 40445+0x282 overwrites the middle of an instruction on 1.7.104.
SSE Engine Fixes hooked exactly this call and moved its offset to +0x268 in its 1.7.99 port
([aers/EngineFixesSkyrim64](https://github.com/aers/EngineFixesSkyrim64), diff 9cbcdc6 → eccbc69).

### 5.2 Renumbered virtual overrides

Several overriding functions in changed vtables got new IDs although their first instructions are byte-identical (only the opening bytes were compared):

| Class, slot (1.6 → 1.7) | 1.6.1170 ID | 1.7.104 ID |
|---|---|---|
| `LookHandler` `ProcessThumbstick` (2 → 4) | 42425 | 523968 |
| `LockpickingMenu` input `ProcessButton` (5 → 7) | 51956 | 524007 |
| `LockpickingMenu` input `CanProcess` (1) | 51953 | 524006 |
| `MenuEventHandler` default `ProcessButton` (5 → 7) | 441752 | 523614 |

All four old IDs are absent from the 1.7.104 library. **Confirmed**. A plugin that calls one of them by ID fails even
though the function exists.

---

## 6. Object layouts and inheritance

### 6.1 Method

MSVC RTTI records, for every polymorphic class, its base classes and each base's displacement (`mdisp`) inside the
object. Comparing those across the two executables shows every change in base-subobject layout without symbols.
It does not show changes in plain data members.

### 6.2 Result

Of 7,317 / 7,393 polymorphic classes, exactly two real classes changed base layout. **Confirmed**
(`evidence/base_offset_changes.csv`; three other rows are anonymous-namespace renames).

**`SkyrimVM`**: two new bases, everything from 0x180 moved +0x10.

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

Members (SKSE 2.3.1 `PapyrusVM.h` asserts, CommonLibSSE-NG `SkyrimVM.h`): `impl`/class registry 0x200 → 0x210,
update lock 0x714 → 0x724, update registrations 0x720 → 0x730, game-time registrations 0x738 → 0x748; allocation
0x8978 → 0x8988 (`docs/DESIGN.md`, `mov edx, imm` in both executables). **Confirmed**.

**`PlayerCharacter`**: one new base at 0x2D8, everything after moved +8.

| Base subobject | 1.6.1170 | 1.7.104 |
|---|---|---|
| `BSTEventSink<BSSystemEvent>` | — | 0x2D8 |
| `BSTEventSource<BGSActorCellEvent>` | 0x2D8 | 0x2E0 |
| `BSTEventSource<BGSActorDeathEvent>` | 0x330 | 0x338 |
| `BSTEventSource<PositionPlayerEvent>` | 0x388 | 0x390 |

Members after it (CommonLibSSE-NG `PlayerCharacter.h:1080-1102`; SKSE 2.3.1 `GameReferences.h` asserts): runtime data
0x3D8 → 0x3E0, info runtime data 0x8E4 → 0x8EC, player flags 0xBD8 → 0xBE0, race data 0xB30 → 0xB38 and so on.

### 6.3 Engine code agrees

All member accesses the engine makes through each singleton pointer were counted (`scripts/singleton_access.py`):

| Singleton (ID) | Functions | Accesses before the insertion point | Accesses at/after it |
|---|---|---|---|
| `SkyrimVM` (400475) | 191 / 191 | `[+0x0]` ×2, unchanged | `[+0x200]` ×61 → `[+0x210]` ×61; `[+0x190]` ×3 → `[+0x1A0]`; `[+0x478]` ×2 → `[+0x488]` |
| `PlayerCharacter` (403521) | 1,191 / 1,208 | 814 / 838 (new 1.7 code adds 24) | 399 / 399, every displacement exactly +8 |

**Confirmed**. The SkyrimVM count reproduces the "61 call sites" figure published by the Enderal SE developer
([commit 3939ba1, 2026-08-22](https://git.eddoursul.win/enderal/enderalse/commit/3939ba1daa3106c95cb4e995cdbd6b0eb3dc3cd3)).

### 6.4 Member-only changes reported by CommonLibSSE-NG

Not visible to the RTTI method; listed in CommonLibSSE-NG `9955ae3` under `RUNTIME_SSE_1_7_99`. **Reported**.

| Type | Change |
|---|---|
| `BSInputEventQueue` | **Verified** in both executables (functions 68685-68691, constructor 68616 / 524130): the six event counts stay at 0x04-0x18; three new counts at 0x1C-0x24; the six event arrays 0x20-0x37F move +8 (0x28-0x387, same element sizes); three new arrays at 0x388, 0x4A8, 0x518; queue head/tail 0x380/0x388 → 0x558/0x560. Singleton pointer: ID 407374 |
| `LookHandler` | new 1.7.99 runtime data block at 0x10 (0xA8 bytes) |
| `AttackBlockHandler` | runtime data 0x18 → 0x58 |
| `LockpickingMenu`, `BookMenu`, `TESTopicInfo`, `bhkWorld` | new trailing runtime data blocks |
| `CreateGrassParams` | members from 0x30 moved +4 |
| `BSGraphics::State` | runtime data 0x60 → 0x70, new frame state at 0x4C |

### 6.5 Default objects

`BGSDefaultObjectManager` stores default forms in an array indexed by `DefaultObjectID`. The engine's name table
(`evidence/default_objects_diff.txt`) shows the inserted entries:

| New index | Inserted entry | Effect on later indices |
|---|---|---|
| 188 | `Help Manual NX` | 188–262 shift +1 |
| 264–268 | `Help - Motion - Attack/Block`, `Bow Aiming`, `Magic Aiming`, `Lockpicking`, `Help - Amiibo` | 263 and later shift +6 |

**Confirmed**, and identical to the remapping in CommonLibSSE-NG `BGSDefaultObjectManager.cpp:15-30`. The
engine count is 366 in 1.6.1170 and 372 in 1.7.104: the constructor (ID 20766) clears 9 bytes per entry, `0xCDE` and `0xD14`.
So these 6 are all the added entries. CommonLib's 364 is the count before 1.6.1130. The "is set" flags follow the forms, at
`0xB90` (1.6.1170) and `0xBC0` (1.7.104). `tests/real_defobj.py` checks count and every name.

Example: index 189 is `Keyword - Type Armor` in 1.6.1170 and `Keyword - Type Ammo` in 1.7.104. A plugin built for 1.6
that reads `kKeywordTypeArmor` gets the ammo keyword. No crash, wrong behaviour.

---

## 7. Vtables and virtual functions

7,879 vtables were compared; 59 changed slot count (`evidence/vtable_changes.csv`). **Confirmed**. By root interface:

| Root interface | Change | Classes affected (examples) |
|---|---|---|
| `PlayerInputHandler` | +2 at slot 2 | 13 player handlers (Activate, AttackBlock, AutoMove, Jump, Look, Movement, ReadyWeapon, Run, Shout, Sneak, Sprint, TogglePOV, ToggleRun), `HeldStateHandler`, 6 camera states at subobject 0x20 |
| `MenuEventHandler` | +2 at slot 2 | `MenuEventHandler`; 7 menu-control handlers (Click, ConsoleOpen, Direction, Favorites, MenuOpen, QuickSaveLoad, Screenshot); menus at subobject 0x30 (Cursor, Favorites, Journal, Lockpicking, ModManager, RaceSex, Stats); `MistMenu` at 0x48; `Inventory3DManager`; 4 map handlers; LocalMap/Marketplace input handlers |
| `BSSystemUtility` | +1 at 2 | `BSWin32SystemUtility` |
| `BSSaveDataSystemUtility` | +6 at 5 | `BSWin32SaveDataSystemUtility` |
| `BSGamerProfile` | +2 | `BSWin32GamerProfile` |
| `BSUserContentSearcherAgent` | +3 | |
| `MarketplaceContent` family | +2 | Bundle, Collection |
| `BSBNETFile::download` family | +1 | `marketplaceDownload` |
| `bnet::Mods::BaseUpdatePreferenceInfo` | −2 | |

No class in the `BSScript` namespace changed slot count. **Confirmed**.

### 7.1 Where the slots were inserted

The insertion index cannot be read from Address Library IDs alone. The default implementations of these virtuals are
byte-identical stubs (`C2 00 00`, `ret 0` for player handlers; `32 C0 C3`, `return false` for menu handlers), and
the library assigns their IDs arbitrarily between versions. Overrides settle it:

| Class | 1.6.1170 slots 2–4 | 1.7.104 slots 2–6 |
|---|---|---|
| `LookHandler` | Thumbstick override, MouseMove override, default Button | default, **new override (Sixaxis)**, Thumbstick override, MouseMove override, default Button |
| `MovementHandler` | Thumbstick override, default, Button override | default, default, Thumbstick override, default, Button override |
| `Inventory3DManager` (menu; 1.6 slots 2–4, 1.7 slots 2–6) | default (Kinect), Thumbstick override, MouseMove override | defaults (2–4), Thumbstick override (5), MouseMove override (6) |

So the gesture and sixaxis slots are 2 and 3, and every 1.6 slot from 2 moved +2. `LookHandler` and the lockpicking
menu override the new sixaxis slot: gyro look and motion lockpicking. **Confirmed**, and consistent with CommonLibSSE-NG
`PlayerInputHandler.h` and `MenuEventHandler.h`. The automatic alignment in `evidence/vtable_insertions.csv` gets
several of these wrong for the stub reason above; use it only for counts.

### 7.2 What an old plugin experiences

| Plugin action | Effect on 1.7 |
|---|---|
| Hooks slot n ≥ 2 of a player handler (e.g. `TogglePOVHandler` slot 4, `ProcessButton` in 1.6) | Replaces the function now at that slot: `ProcessThumbstick` |
| Implements its own `MenuEventHandler`/`PlayerInputHandler` subclass | Game calls slot n+2 on a vtable that has the 1.6 layout: wrong function or past the end |
| Calls `handler->ProcessButton()` virtually (slot 4 on 1.6) | Calls `ProcessThumbstick`, now at slot 4 |
| Hooks slots 0–1 (`dtor`, `CanProcess`) | Unaffected |

---

## 8. SkyrimVM and Papyrus

`SkyrimVM` is the game-side owner of the Papyrus VM: it holds the `BSScript::IVirtualMachine` smart pointer, the
update/registration sets and a list of game event sinks that forward to scripts. Two sinks were added for amiibo, at
the front of the sink list, which shifted the rest (section 6.2).

How plugins reach it:

| Path | Affected by the shift |
|---|---|
| SKSE Papyrus registration callback, which receives the VM registry pointer | No; the pointer is supplied by SKSE |
| CommonLib `BSScript::Internal::VirtualMachine::GetSingleton()` → `SkyrimVM::GetSingleton()->impl` | **Yes**: reads +0x200 |
| CommonLib Papyrus argument marshalling (`PackUnpack.cpp`) which calls the above | **Yes** |
| Direct use of `SkyrimVM` registration sets or sinks | **Yes** |

The Enderal SE developer documented the failure mode: the singleton read lands inside the preceding event source,
returning null or garbage; Papyrus object parameters fail with "Failed to get vm type id for class"; callers without
null checks crash ([commit 3939ba1](https://git.eddoursul.win/enderal/enderalse/commit/3939ba1daa3106c95cb4e995cdbd6b0eb3dc3cd3)).
**Reported**, and consistent with the 61-site measurement here.

The same commit reports that CommonLibSSE-NG 6.5.0 had moved most `SkyrimVM` members but left `impl` at 0x200.
The local `9955ae3` snapshot reads it through a versioned accessor (0x200/0x210). **Confirmed** for `9955ae3`.

New Papyrus-facing engine content in 1.7: three new static native-function signatures (`NativeFunction1` with an
integer argument returning a string, an integer and a bool), and the strings `IsAmiiboSupported`,
`GetLocalizedNameForAmiibo`, `GetSecondsSinceLastAmiiboUsage`, `OnAmiiboTouch` and `OnAmiiboForcedStopDetection`.
That these are the new natives is a **Hypothesis**: the registrations were not traced.

---

## 9. Event systems and registration

| Change | Where | Evidence |
|---|---|---|
| New event classes `AmiiboEvent`, `MotionGestureEvent`, `SixaxisEvent` (input events) | RTTI | Confirmed |
| New input event types for these in `InputEvent` | CommonLibSSE-NG `InputEvent.cpp:61-81` | Reported |
| `SkyrimVM` sinks for `TESAmiiboTouchEvent`, `TESAmiiboForcedStopDetectionEvent` | RTTI, SKSE `PapyrusVM.h` | Confirmed |
| `PlayerCharacter` sink for `BSSystemEvent` | RTTI, SKSE `GameReferences.h` | Confirmed |
| Player event sources moved +8 | RTTI | Confirmed |
| `BSInputEventQueue` grew (new event pools) | CommonLibSSE-NG | Reported |

The player event sources are the trap. CommonLib's `player->AddEventSink<BGSActorCellEvent>(sink)` is inline: it
computes `player + 0x2D8` and locks the source's spin lock there. A 1.6 plugin on 1.7 locks a field inside the new
`BSSystemEvent` sink instead, and the sink is appended to the wrong list (or the plugin spins forever). The bridge's
0.7.2 field case (Rain Extinguishes Fires, 1.7 layout on 1.6) is the mirror image and hung at "Registering event
listeners". The layout is **Confirmed**. Attributing that field hang to this mechanism is **Strong** (the 0.7.2 player
shadow redirects exactly this access and the hang went away); the 1.6-plugin-on-1.7 direction is a **Hypothesis**
from the same layout.

Registration through the engine's own `ScriptEventSourceHolder` (global event sources, not on the player) is
unchanged. **Strong** (no base or vtable change for those classes).

---

## 10. PlayerCharacter

See 6.2 and 6.3. In practice:

- Fields before 0x2D8 (the `Character`/`Actor` part: actor values, process manager, race) are unchanged. Plugins that
  only use those are unaffected.
- Every player-specific field after it is 8 bytes off for an old plugin: skills, perk points, tint masks, quest log,
  crime value, player flags, last riding horse, teammate count, the three player event sources.
- SKSE 2.3.1's changelog entry "fix PlayerCharacter functions" corresponds to SKSE's own header update for these
  offsets. **Strong** (header diff 2.2.3 → 2.3.1 shows exactly these assert changes; the baseline 2.2.3 predates
  1.6.1130, so some diff lines belong to that update).

---

## 11. SKSE and CommonLib changes

**SKSE** (2.2.3 → 2.3.1 source diff; 2.2.6 source was not available):

| Change | Version |
|---|---|
| `SKSEPlugin_Preload` entry point, called before the game's global initialisers | 2.2.7 |
| `kVersionIndependentEx_AddressLibraryV5` and the build-date rule | 2.3.0 |
| 1.7.99 support ("creations") | 2.3.0 |
| 1.7.104 support ("hotfix"), PlayerCharacter functions fix, better reporting of plugins needing a rebuild | 2.3.1 |
| New `papyrusLocation` native functions | after 2.2.3 |

**CommonLibSSE-NG**: 1.7.99 support arrived in commit `7b47c5a` (2026-08-21, "support AE 1.7.99 address library
format 5"); the project relicensed to GPL-3.0-or-later shortly before (`cf24ab8`, 2026-08-20, in the line vendored here; the CommonLibSSE-GG README dates the upstream relicensing to 2026-07-25, commit `12f851865`).
`9955ae3` contains 121 `RUNTIME_SSE_1_7_99`/`1_7_104` markers across 25 files. **Confirmed** (`docs/AUDIT.md`, local pack).

Other libraries:

- **CommonLibSSE-GG**: an MIT fork that branched from the last MIT NG commit and adds 1.7.99/1.7.104 support, with
  layout claims checked against 1.6.1170, 1.7.99 and 1.7.104 binaries ([repository](https://github.com/eddoursul/CommonLibSSE-GG)). **Reported**.
- **commonlib-shared (libxse)**: loads any Address Library format itself; SKSE's rule cites its commit for the date
  cut-off. Not inspected here.

The license change has a practical effect: authors of MIT plugins who will not adopt GPL code are holding back 1.7
builds ([example](https://www.nexusmods.com/skyrimspecialedition/mods/125447)). That enlarges the set of unmaintained
plugins on 1.7. **Reported**.

---

## 12. Plugin failure modes on 1.7

| Symptom | Likely cause | How to confirm |
|---|---|---|
| SKSE log: "must be recompiled for new address library" | Address Library plugin built before 2025-05-26 | `skse64.log` |
| Dialog: failed to open address library / unsupported format | Old CommonLib loader on format 5 | Plugin's own dialog |
| "Failed to get vm type id for class …", Papyrus functions returning nothing | `SkyrimVM::impl` at 0x200 | Plugin log; crash in `PackUnpack` |
| Hang during startup at "registering event sinks" | Player event source at the 1.6 offset | Plugin log stops; spin lock |
| Input feature does the wrong thing (POV toggle reacts to stick) | Vtable slot hook shifted by 2 | Compare hooked slot with section 7 |
| Wrong keyword or form used, no crash | Default object index shift | Log the form the plugin receives |
| Crash later, in game code, no plugin frame | In-function hook on recompiled code | Read the bytes at the hook site |
| Crash calling a function by ID at a non-canonical address | ID dropped or renumbered | Address Library comparison |

---

## 13. Existing community solutions

| Source | What it documents or does | Evidence level |
|---|---|---|
| [Enderal SE commit 3939ba1](https://git.eddoursul.win/enderal/enderalse/commit/3939ba1daa3106c95cb4e995cdbd6b0eb3dc3cd3) (2026-08-22) | `SkyrimVM` +0x10 at 0x180; 61 sites +0x200 → +0x210; symptoms; build-time patch for NG | Reported; reproduced here |
| [Enderal SE commit 3717bc5](https://git.eddoursul.win/enderal/enderalse/commit/3717bc50b95fb3255b87fa381d68cc68fda1e6cd) | Switch to CommonLibSSE-GG | Reported |
| [CommonLibSSE-GG](https://github.com/eddoursul/CommonLibSSE-GG) | MIT fork with 1.7 support; SkyrimVM, PlayerCharacter, input vtables, `BSInputEventQueue`, system utilities, new input events | Reported |
| CommonLibSSE-NG `9955ae3` | Versioned accessors for every change in section 6.4 | Reported (source); key items reproduced |
| SKSE 2.3.1 | Header updates for `SkyrimVM`, `PlayerCharacter`; Address Library v5 rule | Confirmed (source) |
| SSE Engine Fixes 1.7.99 port (diff 9cbcdc6 → eccbc69) | 1 renumbered ID (107551 → 527785), 8 moved hook offsets, 1 function size change | Confirmed (source and libraries) |
| [Nexus mod 185956](https://www.nexusmods.com/skyrimspecialedition/mods/185956) | States 1.7.99 does not work with CharmedBaryon's NG and offers a patch | Reported, details not public on the page |

What appears undocumented elsewhere (found here):

- The default-object index shift and its silent effect (section 6.5). CommonLib handles it in code but no write-up
  was found.
- The complete list of 59 changed vtables, including `BSGamerProfile`, `BSUserContentSearcherAgent`, marketplace and
  BNET classes.
- That only two polymorphic classes changed base layout.
- The measured rate of moved call sites in functions whose size did not change (section 5.1).
- That vtable insertion points cannot be recovered from Address Library IDs because default stubs are identical.
- That renumbered virtual overrides (section 5.2) break calls by ID even though the functions survived.

---

## 14. SKSE-Bridge implementation analysis

### 14.1 Address translation

How it works (`src/idtable.cpp`, `src/interpose.cpp`): the hosted plugin's version queries are answered with its
target runtime; its Address Library mapping request is answered with a private table that has one row per ID of the
target library and the running game's offset for that ID. IDs missing in the running game get a non-canonical
"poison" offset that faults with the ID visible.

| Kind of mapping | Source | Status |
|---|---|---|
| Same ID in both libraries | Address Library | Relies on meh321's matching; 97.6% identical neighbour gaps support it |
| 7 renumbered pairs (3 for 1.6.1130, 4 for 1.7.99) | CommonLibSSE-NG `AE_CHECK` | Verified (source + presence in both libraries) |
| Inferred renumbering | `infer_remaps` | Off by default; 64.6% matched real code |
| Missing ID | poison | Fails visibly |

What it does not detect:

- **Changed behaviour or calling convention under the same ID.** No check exists. Section 5.1's 2,025 call sites that
  now call a different ID are evidence that call graphs moved; whether any ID changed signature is unknown.
- **Renumbered virtual overrides and the 295 code-identical candidates** stay poisoned. That is safe, but it loses
  functions that could be mapped after verification.
- **Default-object indices** (section 6.5): not an address problem, not seen by translation.

### 14.2 Coverage of the 1.7 changes by mechanism

| 1.7 change | Bridge mechanism | Coverage |
|---|---|---|
| Address Library format 5 | private table, version spoof | Full, for legacy NG lineage; commonlib-shared only with a shadow |
| SKSE build-date rule | not applicable to hosted plugins (SKSE never sees them) | Full |
| `SkyrimVM` +0x10 | shadow VM | Singleton path only (section 15) |
| `PlayerCharacter` +8 | shadow player | Singleton path only (section 15) |
| Input vtables +2 | RTTI scan (detect), patch guard (block hooks) | Detects; never adapts; one false-positive class (16.3) |
| System utility vtables | same | Same |
| Other vtables (gamer profile, marketplace, BNET) | none | Not covered; low plugin impact |
| Default-object shift | none | Not covered |
| Member-only changes (input queue, grass params, menus) | none | Not covered |
| Recompiled functions | patch guard | Blocks unsafe writes since the 2026-12-02 change |
| Renumbered functions | 4 known pairs | 1 known Engine Fixes pair (107551 → 527785) missing |

### 14.3 Other mechanisms, unaffected by 1.7

Messaging fan-out, plugin-to-plugin routing and co-save sub-spaces (`src/skseproxy.cpp`) use SKSE interfaces whose
layouts did not change between 2.2.x and 2.3.x. **Confirmed** (`PluginAPI.h` diff: only the new flag and preload text).
They are therefore not 1.7-specific risks. The co-save migration limitation (data saved before 0.5.0) is unrelated
to 1.7.

---

## 15. Shadow objects: capabilities, limits, missing coverage

### 15.1 What it actually is

The shadow is **not** a Papyrus VM emulator, a registration proxy or a response cache. It stores no state on behalf of
plugins and generates no responses. It is a memory-access trap (`src/vmshadow.cpp`):

1. For a shadowed plugin, the singleton's Address Library ID resolves to a bridge-owned global `G`.
2. Reading `G` returns a pointer `S` to a reserved, inaccessible region (null until the real object exists).
3. Every access through `S` faults. A vectored exception handler finds which class region was hit, computes the
   offset, maps it from the plugin's layout to the game's (`map_offset`: +0x10 / +8 from the insertion point, or the
   reverse), moves the instruction's base register by the difference, single-steps the plugin's own instruction
   against the real object, and restores the register.
4. Members that do not exist in the running layout (1.7 sinks on a 1.6 game) go to a shared zero page.

Everything is forwarded to the real object. Nothing is isolated between plugins except the logging statistics.

### 15.2 What it protects against

| Interaction | Covered |
|---|---|
| Plugin reads `SkyrimVM::impl` through the singleton (CommonLib `GetSingleton`, Papyrus marshalling) | Yes. This is the main 1.7 failure and the reason the feature exists |
| Plugin reads/writes other `SkyrimVM` members through the singleton | Yes |
| Plugin computes an interior pointer from the singleton (`&player->cellEventSource`) and passes it to a game function | Yes, through the "game code on an interior pointer uses the plugin's layout" rule |
| Plugin calls a virtual function on the player through the singleton | Yes, but every member access the game then makes faults once (performance, 15.4) |

### 15.3 What it does not protect against

| Interaction | Effect |
|---|---|
| `SkyrimVM*` or `PlayerCharacter*` obtained any other way: event arguments, hook parameters, `LookupByID(0x14)`, `actor->As<PlayerCharacter>()`, `IVirtualMachine` from SKSE | Real object; plugin's compiled offsets are wrong for it |
| Pointer comparison with the real object (`if (actor == PlayerCharacter::GetSingleton())`) | Always false: `S` is not the real address |
| Game code that stores `S` (handle creation, lists, caches) | The game later uses `S` from unrelated code; each access faults; see 15.5 |
| Instructions the operand decoder does not handle (no base register, RIP-relative) | Logged `UNRESOLVED`, left to crash |
| Vtable changes on these classes | Not translated (none exist for `SkyrimVM`/`PlayerCharacter`, so no gap in practice) |
| Member-only changes in other classes, default-object indices | Out of scope |

### 15.4 Performance

Each translated access costs an access-violation exception, a handler run and a single-step trap: two kernel
round-trips. `SkyrimVM` accesses happen per Papyrus call from a plugin; acceptable. `PlayerCharacter` is touched per
frame by many plugin types; a plugin that reads player data in an update hook could generate thousands of exceptions
per frame. Not measured. **Hypothesis** with high confidence that it is noticeable for per-frame plugins.

### 15.5 Defects found

**D1. Game-side interior pointers are translated with the plugin's layout.** When game code faults on the shadow, the
handler uses the game's layout only if the base register equals `S` exactly; any other pointer into the region is
assumed to be one the plugin computed (`on_exception`, `gameWhole` and the `plugin17` fallback). Game code routinely
derives interior pointers itself: a function called with `this = S` may do `lea rax,[rcx+2E0h]` and then read
`[rax+8]`. That access has base `S+0x2E0`, is classified as plugin-computed, and for a 1.6 plugin on 1.7 is moved
+8 again: it reads `real+0x2E8+8` instead of `real+0x2E0+8`. Silent wrong data or a wrong lock. **Unverified defect**:
the logic is as described in the source; not reproduced in game. Applies to both shadow classes; most likely for `PlayerCharacter` because plugins call
its virtual and member functions through the singleton.

**D2. Plugin layout per class is last-writer-wins.** `shadow_add_module` sets `g_regions[i].pluginLayout` for every
module attached to class `i`. With a 1.6 plugin and a 1.7 plugin sharing a shadow class, game-side interior accesses
use whichever registered last. **Unverified defect**; rare in practice (needs both directions in one session).

**D3. Pointer identity is broken for `PlayerCharacter`.** Plugins compare actors with the player singleton
constantly (event filters, hit handlers). With the player shadow on, every such comparison is false, so the plugin
treats the player as an NPC. The design notes list "pointer comparisons between S and the real object" as not covered,
but for `PlayerCharacter` it is a functional break, not an edge case. **Unverified defect**: the comparison result
follows directly from the design; the consequence per plugin has not been observed.

**D4. Plugin detection for the player shadow keys on RTTI names containing `@RE@@`** (`scan_vm_layout`) and on the
byte pattern of ID 403521 anywhere in the file, not only in code. Non-CommonLib plugins are not detected; data
matches can produce false positives. **Unverified defect**, low impact; the user is asked before enabling.

### 15.6 Is it shadowing the right things?

For `SkyrimVM`: yes. The binary evidence shows that the only externally visible change to the Papyrus side is the
`SkyrimVM` base-layout shift, and the dominant plugin access is the `impl` read the shadow handles.

For `PlayerCharacter`: the layout model is correct (uniform +8 from 0x2D8, confirmed by all 399 engine accesses), but
the mechanism is a poor fit for a hot object with pointer identity semantics. D1 and D3 make it unsafe as a general
default. It remains reasonable as an opt-in for a plugin whose only player access is a one-time event-sink
registration through the singleton, which was the 0.7.2 field case.

---

## 16. Patch guard and hook compatibility

### 16.1 State at 0.7.4 and the 2026-12-02 change

At 0.7.4 the guard approved any in-function write when the Address Library span was unchanged. Section 5.1 shows that
rule approves 2,567 writes into the middle of instructions for 1.6.1170 → 1.7.104. The uncommitted change of
2026-12-02 (`src/patchsite.cpp`, `src/insnlen.cpp`) decodes the running game's code from the function start and blocks
mid-instruction writes, undecodable sites and writes past the function. Regression tests: `tests/run.sh`.

### 16.2 What remains unverified at a hook site

A site that still holds a call can call a different function: 2,025 of the surviving call sites in unchanged-span
functions target a different ID. The guard allows those. Detecting it needs the call target the plugin expected,
which only the plugin's own runtime executable can supply.

### 16.3 Vtable check: false positives on primary vtables

`rtti_exe_vtable` (`src/rtti.cpp`) decides whether a vtable belongs to a changed interface by looking at the whole
class's base list, not at the subobject that vtable belongs to. Camera states (`ThirdPersonState` etc.) derive from
`TESCameraState` at offset 0 and `PlayerInputHandler` at 0x20; menus such as `LockpickingMenu` derive from `IMenu` at
0 and `MenuEventHandler` at 0x30. Only the secondary vtables changed (section 7); the primary ones did not
(`ThirdPersonState` 16 slots, `LockpickingMenu`/`JournalMenu`/`RaceSexMenu` 9 slots in both versions). The check
still flags the primary vtable as changed, so a cross-runtime plugin that hooks `ThirdPersonState::Update` or
`IMenu::ProcessMessage` on one of these menus has the write blocked. **Unverified defect**: the primary vtables are
**Confirmed** unchanged in the binaries and the check's logic is as described in the source; the blocked write has not
been reproduced in game. Camera plugins commonly hook `ThirdPersonState` virtuals, so this is likely to
matter.

### 16.4 Vtable list completeness

`kChanges` lists the four interfaces CommonLib documents. The binary shows four more changed roots (gamer profile,
content searcher, marketplace content, BNET download). Plugins rarely touch them; listing them costs nothing.

---

## 17. Recommendations for plugin developers

1. **Build with a 1.7-aware CommonLib** and set `kVersionIndependentEx_AddressLibraryV5` (CommonLibSSE-NG does this
   from its 1.7 release; check your declaration if you write it by hand).
2. **Never hardcode member offsets of `SkyrimVM`, `PlayerCharacter`** or the types in 6.4. Use the library's versioned
   accessors. For the Papyrus VM, prefer the `IVirtualMachine*` SKSE passes to your registration callback over
   `SkyrimVM::GetSingleton()->impl`.
3. **Use virtual-function relocation** (`REL::RelocateVirtual` with a version shift) for input handlers and menu input
   interfaces; do not hook slot numbers taken from 1.6 headers. Note that slots 2 and 3 are new on 1.7.
4. **Read default objects through the library's accessor**, not by index. Indices 188 and above moved.
5. **Verify bytes before every in-function write**: expected opcode and instruction length at the exact offset. Equal
   function size is not evidence the code is the same. SSE Engine Fixes and Enderal SE both added such checks in
   their 1.7 ports.
6. **Prefer function-start hooks** and the engine's event sources over call-site patches.
7. **Do not call functions by IDs you have not checked** against the 1.7 library: 35,923 IDs disappeared, including
   some surviving functions under new IDs.
8. **If you need 1.7.99 and 1.7.104 with hardcoded addresses**, you need two builds; 1.7.104 is a full relink.

Diagnosing a user report: start from the table in section 12; compare your ID list with the 1.7 library
(`tools/compare_address_library.py <old.bin> <new.bin> ids.txt` in this repository works for any plugin).

---

## 18. Unresolved questions and future research

| Question | What is missing | How to answer |
|---|---|---|
| Is 1.7.104 layout-identical to 1.7.99? | A 1.7.99 executable | Run `scripts/` on it |
| Do the 295 code-identical renumbering candidates behave identically? | Callee and data mapping per pair | Extend `idstats.py` to compare normalised callees |
| Did any surviving ID change signature? | Prototype recovery | Compare argument register use at call sites of each ID |
| Exact names of the new Papyrus natives | Trace of native registration | Follow `NativeFunction1` constructors in 1.7.104 |
| Remaining 2 default-object entries (370 vs 372) | Table end detection | Read the table length from the engine's loop bound |
| `BSScaleformMovieLoadTask` 13 → 107 slots | Likely a parser artefact (vtable runs into another without a locator) | Check the 1.7.104 vtable boundary by hand |
| 128 vtables with same slot count but different slot IDs | Probably identical-code folding of stubs | Compare slot code instead of IDs |
| Member-only layout changes beyond singletons | NG list is unverified here | Instruction-displacement scan per class `this` pointer, as in 6.3 |
| Shadow defects D1–D3 in practice | In-game test | See README test list |
| Performance of the player shadow | In-game measurement | Count `[shadow]` faults per second in a per-frame plugin |

---

## 19. References and evidence

Local evidence (this folder):

| File | Content | Produced by |
|---|---|---|
| `evidence/rtti_classes_added_removed.txt` | Polymorphic classes only in one version (anonymous namespaces normalised) | `scripts/diff_rtti.py`, `analyze.py`, `names.py` |
| `evidence/base_offset_changes.csv` | Classes whose base subobjects moved | `analyze.py` |
| `evidence/vtable_changes.csv` | Every vtable with a different slot count or slot IDs | `analyze.py` |
| `evidence/vtable_insertions.csv` | Automatic insertion guess (unreliable for stubs, see 7.1) | `align.py` |
| `evidence/default_objects_diff.txt` | Default-object name table differences | `dobj.py` |
| `evidence/renumbered_candidates.csv` | 295 dropped IDs with identical code under one new ID | `idstats.py` |
| (section 6.3 table) | Singleton member displacement counts | `singleton_access.py 400475`, `singleton_access.py 403521` |
| (section 5.1 tables) | Call-site stability | `tests/real_40445.py` and the sweep in `tests/README.md` |

Project files: `docs/DESIGN.md`, `docs/AUDIT.md`, `src/vmshadow.cpp`, `src/rtti.cpp`, `src/patchaudit.cpp`,
`src/idtable.cpp`, `src/main.cpp`, `src/skseproxy.cpp`.

Sources: SKSE 2.2.3 (`example-sources/1.6.640/src`), SKSE 2.3.1 (`example-sources/skyrim/src/skse64-2.3.1.tar.gz`),
CommonLibSSE-NG `9955ae3` and `539d4ce` (`lib/commonlibsse-ng` pack).

External:

- [Enderal SE: Updated DLL for compatibility with SSE 1.7.99 (3939ba1)](https://git.eddoursul.win/enderal/enderalse/commit/3939ba1daa3106c95cb4e995cdbd6b0eb3dc3cd3)
- [Enderal SE: Switched to a MIT fork of CommonLibSSE-NG (3717bc5)](https://git.eddoursul.win/enderal/enderalse/commit/3717bc50b95fb3255b87fa381d68cc68fda1e6cd)
- [eddoursul/CommonLibSSE-GG](https://github.com/eddoursul/CommonLibSSE-GG)
- [aers/EngineFixesSkyrim64](https://github.com/aers/EngineFixesSkyrim64)
- [Nexus mod 185956 (NG 1.7.99 patch note)](https://www.nexusmods.com/skyrimspecialedition/mods/185956)
- [Nexus mod 125447 (license note)](https://www.nexusmods.com/skyrimspecialedition/mods/125447)
- [Skyrim Update 1.7.99 summary (Digital Citizen)](https://www.digitalcitizen.life/skyrim-update-1-7-99-expands-mod-support-but-pc-players-may-want-to-protect-existing-modded-saves/)
