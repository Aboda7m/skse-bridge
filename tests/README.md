# Tests

`tests/run.sh` builds and runs the patch guard and vtable-change regression tests natively (g++ or clang++,
any OS). They exercise the real decision code, `src/patchsite.cpp`, `src/insnlen.cpp` and `src/vtchange.cpp`,
which include no Windows header. `src/patchaudit.cpp` (the part that reads the running game and calls them) is not covered here: it
needs the game process.

- `patchguard_test.cpp`: instruction lengths, the ID 40445 case (byte windows of that one call site from
  SkyrimSE.exe 1.6.1170 and 1.7.104), and one case per write shape and verdict.
- `vtchange_test.cpp`: the per-subobject vtable rule (defect V1) and the four interfaces added for V2, with base
  lists copied from SkyrimSE.exe 1.7.104 (`ThirdPersonState`, `JournalMenu`, `LookHandler`, ...).
- `real_vtables.py`: the same rule on every vtable of the real 1.6.1170 and 1.7.104 executables. A vtable must be
  flagged exactly when its slot count grew. Skipped when the executables are absent.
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
