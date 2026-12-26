# Research: Skyrim SE 1.6.1170 → 1.7.104

Research phase, started 2026-12-03. Documentation only: nothing under `src/` or `tests/` was changed by this work.

| File | For whom | Content |
|---|---|---|
| [REPORT.md](REPORT.md) | This project | Full reference, sections 1–19, including the SKSE-Bridge assessment (14–16) |
| [PUBLIC.md](PUBLIC.md) | Any Skyrim plugin developer | The engine findings without project internals, ready for GitHub or Nexus |
| `evidence/` | Both | Raw results the documents cite |
| `scripts/` | Both | Read-only analysis scripts that produce `evidence/` |

## Status tracker

### Investigated

| Area | Method | Result |
|---|---|---|
| Address Library 1.6.1170 vs 1.7.104 | Both files parsed | Format, counts, dropped/new IDs, relink of 1.7.104 |
| Dropped function IDs | Normalised-instruction hash vs new functions | 295 single matches, 1,744 ambiguous, 1,257 none |
| Function changes | `.pdata` + Address Library spans + Capstone | 3,438 resized; 524 same size, different boundaries |
| Call-site stability | Every `call rel32` in same-size functions | 2,567 now mid-instruction; 2,025 call a different ID |
| Polymorphic classes | MSVC RTTI in both exes | 15 removed, 69 added (normalised), mostly Switch/BNET features |
| Base-subobject layout | RTTI base displacements | Only `SkyrimVM` (+0x10 at 0x180) and `PlayerCharacter` (+8 at 0x2D8) |
| Engine accesses through singletons | Instruction scan of all functions using IDs 400475 and 403521 | SkyrimVM: 61 sites 0x200 → 0x210; Player: all 399 accesses ≥0x2D8 moved +8 |
| Vtables | Slot counts and slot IDs, 7,879 vtables | 59 changed; insertion points from overrides |
| Default objects | Engine name table | +1 at 188, +5 at 263 |
| New strings | `.rdata` string diff | Amiibo, gesture, sixaxis, Joy-Con settings |
| SKSE 2.2.3 → 2.3.1 | Source diff | v5 flag + date rule, preload, header offsets |
| CommonLibSSE-NG `9955ae3` | All `RUNTIME_SSE_1_7_99` markers | 121 markers in 25 files; member-only changes listed |
| SKSE-Bridge | Code reading of `vmshadow.cpp`, `rtti.cpp`, `patchaudit.cpp`, `idtable.cpp`, `main.cpp` | Coverage table; unverified defects D1–D4, V1–V2; gaps G1, R1 |
| External sources | GitHub, Nexus, Enderal SE repository, news | Enderal SkyrimVM analysis reproduced; CommonLibSSE-GG; licensing effect |

### Findings by evidence level

Tags are the same in all three documents. REPORT.md has the evidence for each item; PUBLIC.md repeats the engine
findings only.

**Confirmed** (verified in the 1.6.1170 and 1.7.104 executables, Address Library files or source code):

| Finding | Where |
|---|---|
| Address Library format 2 → 5; 392,538 IDs kept, 35,923 dropped, 42,624 new; 1.7.104 is a relink of 1.7.99 | REPORT 4, PUBLIC 1 |
| SKSE 2.3 v5 flag and build-date rule; preload since 2.2.7 | REPORT 4.2, 11; PUBLIC 1 |
| Only `SkyrimVM` (+0x10 at 0x180) and `PlayerCharacter` (+8 at 0x2D8) changed base layout | REPORT 6.2, PUBLIC 2–3 |
| Engine singleton accesses: SkyrimVM 61 sites 0x200 → 0x210; Player 399 accesses ≥0x2D8 all +8 | REPORT 6.3, PUBLIC 2–3 |
| 59 vtables changed slot count; input interfaces +2 at slot 2 (from override placement) | REPORT 7, PUBLIC 4 |
| No `BSScript` class changed slot count | REPORT 7, PUBLIC 2 |
| Default objects: +1 at 188, +5 at 263 (all 6 new entries) | REPORT 6.5, PUBLIC 5 |
| 3,438 functions resized; 2,567 call sites mid-instruction and 2,025 retargeted in same-size functions | REPORT 5, PUBLIC 7 |
| Renumbered virtual overrides (e.g. 42425 → 523968; only opening bytes compared) | REPORT 5.2, PUBLIC 7 |
| Vtable insertion points cannot be read from Address Library IDs (identical default stubs) | REPORT 7.1, PUBLIC 4 |
| Switch features (amiibo, gestures, sixaxis) in the PC executable | REPORT 1, PUBLIC short version |

Not found documented elsewhere: the default-object shift, the full changed-vtable list, the two-class base-layout
result, the call-site rate, the stub problem, the renumbered overrides.

**Reported** (another source, not reproduced here):

| Finding | Source |
|---|---|
| Member-only changes: `BSInputEventQueue`, `LookHandler`, `AttackBlockHandler`, menus, `bhkWorld`, `TESTopicInfo`, `CreateGrassParams`, renderer `State` | CommonLibSSE-NG `9955ae3` |
| 1.7.104 has no layout change relative to 1.7.99 | CommonLibSSE-GG README |
| Symptoms of the `SkyrimVM::impl` misread; NG 6.5.0 left `impl` at 0x200 | Enderal SE commit 3939ba1 |
| Upstream CommonLib relicensing date 2026-07-25 | CommonLibSSE-GG README (differs from `cf24ab8`, 2026-08-20, in the local pack) |
| Licensing holding back MIT plugins | Nexus mod 125447 |

**Strong** (consistent evidence, one gap):

| Finding | Gap |
|---|---|
| Player event-source misuse causes the startup hang (1.7 plugin on 1.6) | Cause inferred from layout and from the shadow fix removing it |
| SKSE 2.3.1 "fix PlayerCharacter functions" = header offset update | Diff baseline is 2.2.3, not 2.2.6 |
| Global event sources (`ScriptEventSourceHolder`) unaffected | No base or vtable change; members not checked |

**Hypothesis**:

| Finding | Test |
|---|---|
| 1.6-built plugin registering player event sinks fails on 1.7 | In-game |
| New static Papyrus natives are the amiibo functions | Trace native registration |
| Player shadow costs noticeable time in per-frame plugins | Count `[shadow]` faults per second |
| 128 equal-count vtables with different slot IDs are folded stubs | Compare slot code |
| `BSScaleformMovieLoadTask` 13 → 107 slots is a parser artefact | Inspect by hand |

### Unverified defects in SKSE-Bridge (documented, not fixed)

Found by reading this project's source. The logic is as stated; none has been reproduced in game.

| ID | Where | Summary | Supporting evidence |
|---|---|---|---|
| V1 | `rtti.cpp` `rtti_exe_vtable` | Whole-class base list used instead of the subobject's: primary vtables of camera states and input menus are treated as changed, so cross-runtime hooks on them are blocked | Primary vtables confirmed unchanged in the binaries |
| D1 | `vmshadow.cpp` `on_exception` | Game code's own interior pointers into the shadow are translated with the plugin's layout | Source only |
| D2 | `vmshadow.cpp` `shadow_add_module` | Plugin layout per class is last-writer-wins | Source only |
| D3 | Player shadow design | Pointer identity with the real player is lost (`actor == player` is false) | Source only |
| D4 | `vmshadow.cpp` `scan_vm_layout` | Player-shadow detection relies on `@RE@@` names and an ID byte pattern anywhere in the file | Source only |
| V2 | `rtti.cpp` `kChanges` | Four changed root interfaces missing (gamer profile, content searcher, marketplace, BNET) | Binary vtable list |

Status in 0.8.2 (not yet tested in game unless stated):

| ID | Status |
|---|---|
| V1 | Fixed (`src/vtchange.cpp`, per-subobject rule). `tests/real_vtables.py`: flags exactly the 56 vtables that grew; the old rule also flagged 18 unchanged. **Seen in the field** with 0.7.3: RTL-SUPPORT-NG 1.3.5 had `MistMenu`, `CursorMenu`, `JournalMenu` slots 4/5 BLOCKED; both executables have the same function IDs there. |
| V2 | Fixed: four interfaces added; insertion points unknown, so every slot is treated as moved (never adapted). |
| D1 | Mitigated: game-code accesses through a shadow pointer are resolved from the base-subobject offset of the register (game RTTI): game layout for the whole object and shared bases, plugin layout for bases only the plugin's layout has, per-thread hint for pointers inside one, otherwise logged as ambiguous (`src/shadowlogic.cpp`, `tests/shadow_test.cpp`). |
| D2 | Detected: plugins with both layouts on one shadow are logged; game-side accesses then use the layout of the plugin that last ran on that thread, else are refused. |
| D3 | Not fixable without a design change: logged when a player shadow attaches. |
| D4 | Hardened: the player singleton ID counts in code sections only; sink names must be complete RTTI type names. |
| G1 | Plugins referencing `BGSDefaultObjectManager::GetSingleton` on the other side of 1.7.99 are logged; since 0.9.2 translated ones get the table in their own layout (`src/defobj.h`). |
| R1 | Fixed: 107551 → 527785 in `known_remaps`. |

Also new in 0.8.2: vtables that gained slots are adapted for hooks instead of refused (`src/vtadapt.cpp`); the slot
mapping is checked on 329 slots of both executables (`tests/real_vtables.py`).

Gaps (missing coverage, not defects):

| ID | Summary | Evidence |
|---|---|---|
| G1 | Default-object index shift is not handled | Binary + CommonLib |
| R1 | Engine Fixes' pair 107551 → 527785 not in `known_remaps` | Engine Fixes source + both libraries |

### Open questions

See REPORT.md section 18. The most valuable missing input is a 1.7.99 executable.

### Needs in-game testing

| Test | Distinguishes |
|---|---|
| Hosted 1.6.1170 plugin with a call hook at 40445+0x282 on 1.7.104, `patch_audit=1` | Patch guard blocks the mid-instruction write |
| Hosted 1.6.1170 plugin hooking `ThirdPersonState` vtable slot ≥ 2 on 1.7.104 | V1 false positive (expect a wrong BLOCKED line) |
| Player shadow with a plugin that compares actors to the player | D3 |
| Player shadow with a per-frame plugin; count `[shadow]` accesses per second | Performance |
| Plugin calling a player member function through the singleton under the player shadow, with fault logging | D1 (look for game-side accesses classified as plugin layout) |
| A 1.6.1170 plugin that reads a default keyword ≥ index 188 | G1 (wrong form returned) |

### Remaining research tasks

- Verify the 295 renumbering candidates (callee and data mapping).
- Resolve `BSScaleformMovieLoadTask` 13 → 107 slots (probable parser artefact).
- Explain the 128 vtables with equal counts but different slot IDs.
- Instruction-level verification of the member-only changes CommonLib lists (section 6.4).

## Reproducing

Python 3.10+ with `capstone` (`pip install capstone`). The scripts read the executables and Address Library files
from the repository's usual places:

```
example-sources/1.6.1170/Skyrim Special Edition/SkyrimSE.exe   (unpacked; identical to OLD EXEs/SkyrimSE_1.6.1170.exe.unpacked.exe)
example-sources/skyrim/SkyrimSE.exe                              (1.7.104; code identical to the unpacked copy)
Address Library/SKSE/Plugins/versionlib-1-6-1170-0.bin, versionlib-1-7-104-0.bin
```

Run from the repository root:

```
set SKB_ROOT=.
set SKB_OUT=docs/research/1.7-transition/evidence
python docs/research/1.7-transition/scripts/diff_rtti.py       (writes rtti.pkl to SKB_OUT)
python docs/research/1.7-transition/scripts/analyze.py         (base offsets, vtable changes)
python docs/research/1.7-transition/scripts/names.py           (added/removed classes, normalised; overwrites analyze.py's list)
python docs/research/1.7-transition/scripts/align.py           (insertion guess; see REPORT 7.1 before trusting it)
python docs/research/1.7-transition/scripts/dobj.py            (default objects)
python docs/research/1.7-transition/scripts/idstats.py         (ID statistics, renumbering candidates)
python docs/research/1.7-transition/scripts/singleton_access.py 400475   (SkyrimVM)
python docs/research/1.7-transition/scripts/singleton_access.py 403521   (PlayerCharacter)
```

The scripts never copy game code into their output; they print counts, offsets, IDs and class names. Address Library
files and executables are not part of the repository and must not be committed.
