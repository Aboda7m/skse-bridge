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
| SKSE-Bridge | Code reading of `vmshadow.cpp`, `rtti.cpp`, `patchaudit.cpp`, `idtable.cpp`, `main.cpp` | Coverage table; defects D1–D4 and a vtable-check false positive |
| External sources | GitHub, Nexus, Enderal SE repository, news | Enderal SkyrimVM analysis reproduced; CommonLibSSE-GG; licensing effect |

### Confirmed findings not documented elsewhere (as far as the search found)

1. Default-object index shift and its silent effect on keyword lookups.
2. Complete list of changed vtables, including platform/store classes.
3. Only two polymorphic classes changed base layout.
4. 1% of call sites move even when the function size is unchanged.
5. Vtable insertion points cannot be found from Address Library IDs (identical default stubs).
6. Surviving virtual overrides under new IDs.

### Potential defects in SKSE-Bridge (documented, not fixed)

| ID | Where | Summary | Evidence |
|---|---|---|---|
| D1 | `vmshadow.cpp` `on_exception` | Game code's own interior pointers into the shadow are translated with the plugin's layout | Code reading |
| D2 | `vmshadow.cpp` `shadow_add_module` | Plugin layout per class is last-writer-wins | Code reading |
| D3 | Player shadow design | Pointer identity with the real player is lost (`actor == player` is false) | Code reading |
| D4 | `vmshadow.cpp` `scan_vm_layout` | Player-shadow detection relies on `@RE@@` names and an ID byte pattern anywhere in the file | Code reading |
| V1 | `rtti.cpp` `rtti_exe_vtable` | Whole-class base list used instead of the subobject's: primary vtables of camera states and input menus wrongly treated as changed, so cross-runtime hooks on them are blocked | Code reading + binary vtable comparison |
| V2 | `rtti.cpp` `kChanges` | Four changed root interfaces missing (gamer profile, content searcher, marketplace, BNET) | Binary |
| G1 | Not implemented | Default-object index shift is not handled | Binary + CommonLib |
| R1 | `idtable.cpp` `known_remaps` | Engine Fixes' verified pair 107551 → 527785 not included | Source + libraries |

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
