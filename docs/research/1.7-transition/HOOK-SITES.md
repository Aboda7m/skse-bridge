# Hook sites inside changed functions (1.6.1170 -> 1.7.104)

A plugin hooks game code as "Address Library ID + offset". The bridge translates the ID. The offset was read off the
plugin's own runtime, and nothing translates it: when the function's code changed, the call the plugin means can be at
another offset.

`tools/idmatch/sites.py` reads both executables and writes `src/sitemap_data.inc`: per changed function, every
`call rel32` / `jmp rel32` (to another function) that is the same instruction in both builds, and its offset in each.
The table holds IDs and in-function offsets only. No game code, no Address Library offsets.

## Numbers

| | count |
|---|---|
| functions with the same ID in both builds and unwind data | 88,772 |
| byte-identical | 7,000 |
| same instructions, only addresses differ | 76,094 |
| changed | 5,678 |
| changed, with at least one matched call (in the table) | 5,351 |
| matched calls (sites) | 57,949 |
| ... at the same offset | 36,136 |
| ... moved | 21,813 |
| calls left out: no counterpart in the new code | 2,238 |
| calls left out: too little identical code around them | 1,507 |
| calls left out: target has no ID shared by both builds | 834 |

Of the moved calls, at least 558 have another call at their old offset in the new code: a hook there passed the
patch guard with a warning and replaced the wrong call.

## Method

Both versions of a function are disassembled (Capstone). Each instruction becomes a key in which every address is
replaced by what it points at: the Address Library ID of the target (the same ID, or a verified / matched pair from
`ID-MATCHING.md`), "local" for a target inside the function. The two key sequences are aligned (difflib). A call is
kept when it lies in a run of at least 5 identical instructions, or in a shorter run of at least 2 where it is the
n-th call to that target in both functions and both call it equally often. Its target must have a shared ID.

Checks:
- `tests/real_sites.py` re-reads every entry from raw bytes, without a disassembler: same opcode at both places, both
  inside their function, targets share an ID, sites in order. 57,949 of 57,949 pass.
- The one hand-verified pair (ID 40445: +0x282 in 1.6.1170, +0x268 in 1.7.104, `tests/real_40445.py`) is found.
- The hook offsets of five plugins whose source was read (Immersive Activate 40621+0x280, Equipment Toggle 2
  15678+0x1EA / 40542+0x17C / 40450+0x18C, Flat Map Markers 53111+0x21F) are all "same offset": for these plugins the
  hook position is not what breaks them on 1.7.

## What the DLL does with it (`src/sitemap.cpp`, `src/patchaudit.cpp`)

Only for a plugin whose target runtime is 1.6.1170 on game 1.7.104, with `patch_guard=1` and `move_hooks=1`, and only
for 5-byte writes:

- Call at the same offset: the write is allowed and logged as confirmed (it used to be a warning).
- Call that moved: the plugin's write at the old place is let through, undone when its protection call for the place
  comes, and the same call/jmp (re-encoded for the new address) or NOP fill is written at the call's place in this
  game after the plugin's handler has returned. CommonLib's `write_call<5>` returns the function the replaced call
  went to, read from the old place; that value is wrong here. The bridge computes the same value, finds it in the
  plugin's writable sections and replaces it with the real target. If it is nowhere in the plugin's data and is not
  code, a call to it faults and a vectored handler sends it on to the real target. If it is nowhere and is code, the
  hook is not written.
- Address that reads as a listed call of two functions, or as a moved call of the previous function and a hook site
  of the code that is there now: refused.
- Anything else: the patch guard decides as before.

## Limits

- One pair of builds. A plugin built against 1.6.640 offsets, or game 1.7.99, gets nothing from this table.
- Only `call`/`jmp rel32` sites and 5-byte writes. Byte patches (changed jumps, immediates), `write_call<6>` and
  code-cave hooks in changed functions are still refused.
- A hook is taken to be "start of the function + offset". No table function has another ID inside it, so this holds
  for the table as generated.
- Hooks installed outside a load or message handler are written at the next message the bridge delivers.
- The table says the call is the same call. It does not say the code around it behaves the same: a function that
  changed may pass different arguments or use a changed structure. That part is the plugin's.
- The part that acts on the running game has not been run in game. `docs/TEST_PLAN.md` has the steps.
