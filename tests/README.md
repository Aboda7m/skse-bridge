# Tests

`tests/run.sh` builds and runs the patch guard, vtable-change and shadow-object regression tests natively (g++ or
clang++, any OS). They exercise the real decision code (`src/patchsite.cpp`, `src/insnlen.cpp`, `src/vtchange.cpp`,
`src/shadowlogic.cpp`, `src/remaps.cpp`), which includes no Windows header. The parts that act on the running game (`patchaudit.cpp`,
`vtadapt.cpp`, `vmshadow.cpp`) are not covered here: they need the game process.

- `patchguard_test.cpp`: instruction lengths, the ID 40445 case (byte windows of that one call site from
  SkyrimSE.exe 1.6.1170 and 1.7.104), and one case per write shape and verdict.
- `defobj_test.cpp`: the default object table in a plugin's layout (`src/defobj.cpp`): index map, copy, entries the plugin
  writes. `real_defobj.py`: entry count and every entry's name in the real 1.6.1170 and 1.7.104 executables. Skipped when absent.
- `cosave_flow_test.cpp`: saved data across game sessions, with the real `src/skseproxy.cpp` on a model of SKSE 2.3.1's save
  and load code: moved into Legacy, out and back in, removed for a while, no data, save names with `.ess`. Also the first
  message SKSE sends (the 0.9.1 development builds of 23-24 Dec crashed there). `tests/shim/windows.h` stands in for Windows.
  `SKB_TEST_LOG=1` shows the bridge's log lines.
- `sitemap_test.cpp`: the hook-site table (`src/sitemap.cpp`): decoding, the ID 40445 case (+0x282 -> +0x268), the
  five hooks of plugins whose source was read (function changed, call did not move), lookups by game address
  including the ambiguous cases, and the arithmetic of moving a 5-byte hook.
- `real_sites.py`: every entry of the table against the real 1.6.1170 and 1.7.104 executables, from raw bytes: same
  call/jmp opcode at both places, same target by Address Library ID, sites in order. Skipped when absent.
- `libfile_test.cpp`: the format 2 Address Library writer (`src/libfile.cpp`) used for plugins that read the file
  themselves: every ID step and offset width reads back, damaged input is refused, file-name matching.
- `real_libfile.py`: the installed 1.6.1170 library re-encoded by the writer must be the same table when read by
  `tools/compare_address_library.py`. Skipped when absent.
- `vtderive_test.cpp`: plugin classes that derive from an interface that gained slots (`src/vtderive.cpp`): which vtables
  are found, which are left alone, and the new tables called from inside and outside the module (x64 only).
  `vtderive_test --scan <dll>...` lists such classes in real plugin DLLs without running them.
- `vtchange_test.cpp`: the per-subobject vtable rule (defect V1) and the four interfaces added for V2, with base
  lists copied from SkyrimSE.exe 1.7.104 (`ThirdPersonState`, `JournalMenu`, `LookHandler`, ...).
- `real_vtables.py`: the same rule on every vtable of the real 1.6.1170 and 1.7.104 executables. A vtable must be
  flagged exactly when its slot count grew. With the Address Library files present it also checks the slot mapping
  used by `vtable_adapt`: 1.6.1170 slot s and 1.7.104 slot map(s) must be the same function. Skipped when absent.
- `shadow_test.cpp`: shadow-object decisions (D1, D2): instruction decoding (which register, what the instruction
  does with it), refusals, register restore after the single step, offset mapping, and game-code resolution through
  base subobjects (PlayerCharacter base offsets from both executables).
- `remap_test.cpp`: the built-in remaps (`src/remaps.cpp`): direction, version gating (1.5.x, same side of a
  boundary, reverse), neighbours left alone, one replacement per ID.
- `real_remaps.py`: each built-in pair against the Address Library files (old ID only in 1.6.x, new only in 1.7.x),
  and the code of pairs claimed equal (19275 / 523540) in both executables.
- `real_40445.py`: the same ID 40445 checks on the real executables and Address Library files, read in place
  from `example-sources/` and `Address Library/`. Skipped when they are absent (they are not in the repository).

## The defect these tests pin down

Up to 0.7.4 the guard approved any in-function write when the Address Library span of the function was the
same in the plugin's runtime and the running game. ID 40445 has span 0xAB0 in both 1.6.1170 and 1.7.104, but
the call a 1.6.1170 plugin hooks at +0x282 is at +0x268 in 1.7.104; +0x282 is inside `mulss xmm9, [rip+..]`.

## Measured on the real executables (2026-12-02, not part of the automated run)

- Decoder vs Capstone: 241,146 `.pdata` functions, 10,566,070 instructions of both executables: identical
  lengths everywhere except 6 functions where the decoder stops (returns 0) on jump-table data.
- 239,622 `call rel32` sites in functions whose span is equal in 1.6.1170 and 1.7.104, each checked at the
  same offset in 1.7.104: 236,504 are still a call or jump (ok), 2,567 are inside an instruction (blocked;
  all were approved before), 551 are on a boundary of something else (allowed with a WARNING line).
  On their own runtime all 239,622 are judged ok.
- `loadrules_test.cpp`: which hosted plugins are left to their own 1.7 Address Library (`src/loadrules.cpp`):
  AddressLibraryV5 + Address Library independence on 1.7.99 and later; SlaveTatsNG 0.9.5's flags as a case.
- `idscan_test.cpp`: `src/idscan.cpp`: IDs from decoded instructions only (a `[rsp+0x204]` displacement is not ID
  132132), VariantIDs on the stack (AE entry only) and in read-only data (only when code loads them, never a DLL's import table), and the
  SkyrimVM getter/caller vote. `idscan_test --scan <dll> <id>...` prints what a real DLL gives.
- `placement_test.cpp`: `src/placement.cpp`: SKSE 2.3.1's compatibility check (the 2025-05-26 date rule only on 1.7,
  StructsPost629, version lists, xseMinimum), the bridge's target per DLL, and which folder each kind of DLL belongs in
  on 1.6.640, 1.6.1170, 1.7.99 and 1.7.104 (old CommonLib builds as InputManager and Bruiser, SlaveTatsNG's V5 flags,
  1.7-only and 1.6.1170-only builds, commonlib-shared, SKSE-Bridge itself, pre-AE and non-plugin DLLs).
- `mover_test.cpp`: the Mover's MO2 and file logic (`tools/mover/mo2.cpp`, `tools/mover/vfs.cpp`): ModOrganizer.ini as MO2
  reads it (selected_profile, base/mod/overwrite/profiles directories, %BASE_DIR%, QSettings escapes), modlist.txt (first
  line = highest priority, + - *), which physical copy the game uses (disabled mods, overridden copies, overwrite first,
  unlisted folders = ambiguous, Plugins and Legacy at once), move planning (overridden copies move along, a higher-priority
  Legacy copy or a taken destination refuses the batch), all-or-nothing moves with rollback, and Undo that keeps what it
  could not revert.
