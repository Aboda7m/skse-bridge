# Case report: BruiserHandToHandSKSEPlugin 1.1.0 on Skyrim 1.7.104 (SkyrimVM reached through a VariantID table)

Date: 2026-12-07. Bridge: 0.8.8 plus the two-register global read fix. Status: **fixed, confirmed in game.**

Tags used below:

- **Confirmed**: seen in a log, a disassembly or a unit test; the source is named.
- **Hypothesis**: plausible, not tested.

## 1. Summary

BruiserHandToHandSKSEPlugin 1.1.0 (vsky1, CommonLibSSE-NG, built for 1.6.1170) loaded under SKSE-Bridge on 1.7.104
but gave no hand-to-hand XP, and later crashed on level-up. Two bridge problems, both in how the bridge finds and
handles a plugin's use of the `SkyrimVM` singleton:

| # | Problem | Effect | Fixed in |
|---|---------|--------|----------|
| A | The plugin keeps `RELOCATION_ID(514315, 400475)` as a constant table in `.rdata`. The bridge only looked for the ID inside instructions, so it never saw that the plugin uses SkyrimVM and did not turn the shadow VM on. | The plugin read 1.7's SkyrimVM with 1.6 offsets (+0x200 instead of +0x210): its Papyrus calls went to the wrong object. | 0.8.8 (table scan) |
| B | With the shadow on, the plugin reads the singleton pointer with `mov rax,[rax+rbx]` (offset + game base). The shadow only redirected reads where one register is near the faulting address, so it refused this one. | Crash at the first SkyrimVM use, which in Bruiser is the level-up. | 0.8.8 (two-register global read) |

Three other things looked like bridge bugs during testing and were not (section 6).

## 2. Setup

- Game 1.7.104, SKSE 2.3.1, SKSE-Bridge 0.8.8 (dev), Address Library for 1.6.1170 and 1.7.104.
- Bruiser Hand-to-Hand Core Files: `BruiserHandToHandSKSEPlugin.dll` in `SKSE\Plugins\Legacy\`, `BruiserHandToHand.esp`,
  `BruiserHandToHand_KID.ini`, Custom Skills / ActorValueGenerator configs.
- Keyword Item Distributor 5.0.0.1 (required: it puts `BHH_WeapTypeUnarmed` on the unarmed weapon).

## 3. How Bruiser gives XP (Confirmed, disassembly of the 1.1.0 DLL)

RVAs are in `BruiserHandToHandSKSEPlugin.dll` 1.1.0.

1. Messaging handler (0x38340): kDataLoaded (8) registers the hit event sink (0x26f80) and loads its forms;
   kPostLoadGame (3) registers the animation handler; kNewGame (7) registers for RaceMenu closing.
2. Hit sink (0x26bd0): attacker is the player (FormID 0x14), the target is an Actor, the BHH level global < 100,
   the XP global > 0, the player is not in beast form (MenuControls +0x81, same offset in 1.6.1170 and 1.7.104), the
   weapon has `BHH_WeapTypeUnarmed`. Then it starts a thread running ApplyHandToHandXP (0x264a0).
3. On level-up, GivePlayerXP (0x23990) calls Papyrus through the VM: 0x3ace0 -> getter 0x3c910.
4. Getter 0x3c910 loads a `REL::VariantID` table at `.rdata` 0xa0da8 = `{514315, 400475, 514315}` (SE, AE, VR), looks the
   ID up, and reads the global with `mov rax,[rax+rbx]` (+0x3C958): rax = the ID's offset, rbx = SkyrimSE.exe base.
5. 0x3ace0 then reads `mov rax,[rax+0x200]` (+0x3ACEE): the VM impl at the 1.6 offset. In 1.7 it is +0x210.

The player singleton is read the same way through the table `{517014, 403521}` (getter 0x3a5d0).

## 4. Root causes

### A. The singleton ID was in data, not in code (Confirmed)

The bridge decides "this plugin uses SkyrimVM, give it the shadow" by finding ID 400475 in the plugin. Before 0.8.8
it searched instruction immediates only (`mov ecx, 400475`, the form CommonLib's `REL::ID` usually compiles to). Older
CommonLibSSE-NG builds compile `RELOCATION_ID(se, ae)` to a 3x8-byte constant (`REL::VariantID`) in `.rdata`, loaded
with `movups xmm0,[rip+T]` / `movsd xmm1,[rip+T+16]`. No instruction contains 400475, so:

- the SkyrimVM reference count was 0 for its table form, and there was no layout evidence;
- the shadow was not offered for this plugin, and its ID table entry for 400475 pointed at the real 1.7 global;
- `[vm+0x200]` read 1.7's member at +0x200, which is not the impl (moved to +0x210). Papyrus calls failed silently.

### B. The global read used two registers (Confirmed)

Crash Logger, 13:14:57:

```
Unhandled exception at BruiserHandToHandSKSEPlugin.dll+003C958  mov rax, [rax+rbx*1]
Base Register:  rax = 0x0000000003941000
Index Register: rbx = 0x00007FF671120000   (SkyrimSE.exe base)
Computed Address: 0x00007FF674A61000       (the bridge's shadow global)
```

Bridge log, same crash:

```
[shadow] REFUSED read on SkyrimVM at RIP ...C958 (bytes 48 8B 04 18 ...): no register base near the fault
```

The shadow works by making the plugin fault on a guard page and redirecting the faulting register for one
instruction. It chose that register by asking "which register's value is within 1 MB of the fault?". Here neither is:
rax is a small offset and rbx is the exe base, 57 MB away. Only their sum is the fault. So it refused, by design (a
redirect it does not understand must not touch real memory), and the game crashed. Other hosted plugins read the
global with one register, which is why this showed up only now.

## 5. Fixes

### A. Table scan (`src/idscan.cpp`, used by `src/vmshadow.cpp` and `src/pe.cpp`)

- `table_ids`: an 8-aligned triple `{plausible ID, ID, plausible ID}` in non-executable data whose start is the target
  of a RIP-relative reference from code. Being referenced by code is required; that removes constant data that only
  looks like IDs.
- `singleton_tables(img, se, ae, off16, off17)`: finds the table, the functions that reference it (getters, through
  `.pdata`), the `call`s to a getter, and within 24 bytes after each call a `REX.W mov r,[r+disp32]` read with disp
  0x200 (1.6) or 0x210 (1.7). Each such read is layout evidence and its site is logged.
- `scan_vm_layout` adds these tables to the SkyrimVM reference count and votes; same for PlayerCharacter (517014,
  403521).
- The missing-ID scan now reads immediates from decoded instructions, so stack displacements and the SE/VR halves of a
  stack `VariantID` are no longer reported as IDs.

### B. Two-register global read (`src/shadowlogic.cpp`, `src/vmshadow.cpp`)

- `decode()` now records the memory operand's displacement.
- `pick_sum_reg(d, baseVal, indexVal, fault)`: accepts `[base + index*scale + disp]` only when that sum is **exactly**
  the faulting address. It carries the redirect in the base register, or in the index when the scale is 1 and the
  base cannot be used (rsp, or the instruction stores it). Anything else stays refused.
- Used only when the fault is on the shadow **global** page and the near-the-fault rule found nothing. Member
  accesses on the shadow object are unchanged.
- After the single step `restore()` behaves as before: for `mov rax,[rax+rbx]` rax holds the loaded pointer (data) and
  is kept; a register the instruction did not write is put back.

### Tests

- `tests/idscan_test.cpp`: table loaded by code is found; neighbours that are not IDs are rejected; getter/caller vote
  at the right offset; stack VariantID gives only the AE ID; `[rsp+0x204]` is not ID 132132. `--scan <dll> <ids>` runs
  the scan on a real DLL.
- `tests/shadow_test.cpp`: the exact bytes `48 8B 04 18` with the crash's register values pick rax; sums that are off
  by 8 are refused; disp 8 is handled; single-register forms, `rsp` base with a scaled index, and a store of the base
  register are covered.
- `tests/run.sh`: all pass. MinGW syntax check of `src/` is clean; the release build is MSVC (xmake).

## 6. Things that were not bridge bugs

| Observation | Cause | Fix |
|-------------|-------|-----|
| No XP after `coc` from the main menu | `coc` from the main menu sends no kPostLoadGame/kNewGame, so Bruiser's animation handler was never registered. | Load a save or start a new game. |
| No XP with KID missing | The hit sink requires `BHH_WeapTypeUnarmed` on the unarmed weapon; only KID adds it. | Install KID. |
| Startup crash with KID + Bruiser | Bruiser ships `BruiserHandToHand_KID.ini` in `Data\`. KID 5.0.0 crashed in kPostLoad reading it there; SKSE then stops delivering that message to the plugins after KID, including the bridge, so SlaveTatsGUI-MCP failed at kDataLoaded. | Move the ini to `Data\KeywordItemDistributor\`. |

## 7. Validation (Confirmed, logs of 2026-12-07 13:22, `evidence/`)

- Detection: `SkyrimVM: 1 reference(s) to the singleton ID (1 as a VariantID table); reads at +0x200: 1 -> layout 1.6
  (code evidence) +0x3ACEE`, `vm-shadow: ON`.
- KID: `BHH_WeapTypeUnarmed [0x818~BruiserHandToHand.esp] added to 1/3833`.
- Level-up: `BruiserHandToHandSKSEPlugin.dll reads SkyrimVM+0x200 (1.6 layout) -> real +0x210 at RIP ...ACEE`. This
  instruction runs right after the `[rax+rbx]` read at +0x3C958, so that read was redirected; no `REFUSED` line in the
  whole session.
- In game: XP accrued and the hand-to-hand level went up (tester).
- The only fault in the session is RTL-SUPPORT-NG in its own shutdown code after the game was closing (labelled
  `during process exit`); unrelated.

## 8. What else this affects

### Which plugins have the pattern

- **Confirmed**: SlaveTatsGUI-MCP 0.1.0 also keeps SkyrimVM in a VariantID table (`1 as a VariantID table ... +0xDBABE`).
  It gets the shadow since 0.8.8.
- **Confirmed**: plugins that compile the ID into instructions (PickPocketRedone-NG, RTL-SUPPORT-NG) are unaffected by
  both fixes: same detection result as before, one-register reads.
- **Hypothesis**: any CommonLibSSE-NG plugin built for 1.6 with the multi-runtime `RELOCATION_ID` / `REL::VariantID`
  form (NG before the change to compile-time IDs, roughly 2023 to early 2024 builds) that reads `SkyrimVM` or
  `PlayerCharacter` members past the 1.7 insertion point. Before 0.8.8 such a plugin showed "0 reference(s)" or
  "assumed layout" and either silently did nothing through Papyrus or crashed.
- **Hypothesis**: the `[offset + module base]` read is how these getters read **every** singleton, not only SkyrimVM.
  It only matters for classes the bridge shadows (SkyrimVM today).

### How to recognise it in a log

- Detection miss (A): the plugin uses Papyrus/VM from C++, is built for 1.6, and the SkyrimVM line says
  `0 reference(s)` or `(0 as a VariantID table)` with `assumed layout ... (from the version it was built for)`, and its
  features silently do nothing. Check it with `tests/build/idscan_test --scan <dll> 514315 400475`.
- Two-register read (B), before this fix: `[shadow] REFUSED read on SkyrimVM` with `no register base near the fault`
  and instruction bytes whose ModRM has rm=100 (a SIB byte), for example `48 8B 04 18`.
- Other refusals (`stores the pointer register`, `exchange`, `implicitly writes`) are different limits and still
  refuse on purpose.

## 9. Toward a general compatibility scanner (not implemented)

This case is the validated example for a scanner that reports, per plugin, how it reaches each changed engine
structure. What it showed:

1. **One ID, three encodings.** A plugin can carry an ID as an instruction immediate, as a `VariantID` built on the
   stack (three consecutive stores, the middle one is the AE ID), or as a `.rdata` table loaded by code. A scanner has to
   read all three, and the table form needs the code reference to avoid false IDs. `idscan` already implements all
   three for any ID list.
2. **Follow the getter.** The ID is used far from where it is read: table -> getter -> callers -> member access. The
   offset read after the call is the useful evidence (+0x200 vs +0x210). This works for any class whose layout changed
   at a known offset: the same call to `singleton_tables` with other (se, ae, off16, off17) values.
3. **Access forms matter as much as detection.** Finding the use is half; the shadow must also understand how the
   plugin reads the pointer. The scanner can list the instruction forms seen at each site (one register, SIB sum,
   RIP-relative) so unsupported forms are known before a tester hits them.

Candidate inputs: the changed classes from `docs/research/1.7-transition` (SkyrimVM +0x10 at 0x180, PlayerCharacter +8
at 0x2D8, input/menu interfaces with new vtable slots). Candidate output: one report line per plugin and class with the
encoding found, the getter sites, the offset votes and the access forms.

Known limits to check before relying on it:

- Inlined getters with the table load and the member read in one function (no call to follow).
- Plugins that resolve the address once at startup into a static `REL::Relocation` and read it through a
  RIP-relative pointer later (the bridge's ID table remap already covers the address; the offset evidence would be
  elsewhere).
- Hand-written signature scans (no ID at all).
- BookNavigation: the 0.8.8 missing-ID scan reports 178 extra matches in read-only data. Not yet explained; needs the
  DLL.

## 10. Open items

- General scanner (section 9): after this report is reviewed.
- Bridge robustness: when another plugin crashes in a startup listener, SKSE stops that message for later plugins.
  The bridge could deliver kPostLoad/kPostPostLoad itself when it sees it missed them. Not implemented.
- BookNavigation read-only matches (needs the DLL).
