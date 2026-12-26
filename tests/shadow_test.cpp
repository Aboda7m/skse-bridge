// Shadow object decision tests (defects D1, D2 and the trap mechanics). Native build, see run.sh.
// Byte encodings are real x86-64; base lists are SkyrimSE.exe 1.6.1170 / 1.7.104 RTTI (PlayerCharacter).
#include "../src/shadowlogic.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace bridge::shadow;

namespace
{
	int failures = 0, checks = 0;

	void expect(bool ok, const std::string& what)
	{
		++checks;
		failures += !ok;
		std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
	}

	Insn dec(std::vector<std::uint8_t> b)
	{
		b.resize(b.size() + 16, 0x90);  // decoder reads ahead within the instruction only; pad for safety
		return decode(b.data(), b.size());
	}

	void insn(const char* name, std::vector<std::uint8_t> b, bool ok, int base, int index, int gpr, bool written, bool stored)
	{
		const Insn d = dec(std::move(b));
		const bool pass = d.ok == ok && (!ok || (d.base == base && d.index == index && d.gpr == gpr && d.gprWritten == written && d.gprStored == stored));
		char       buf[256];
		std::snprintf(buf, sizeof(buf), "decode %-40s ok=%d base=%d index=%d gpr=%d written=%d stored=%d", name, d.ok, d.base, d.index, d.gpr, d.gprWritten,
			d.gprStored);
		expect(pass, buf);
	}

	void refuse(const char* name, std::vector<std::uint8_t> b, int reg, Refusal want)
	{
		const Refusal got = check(dec(std::move(b)), reg);
		expect(got == want, std::string("check  ") + name + " -> " + refusal_name(got));
	}

	void game(const char* name, const Layout& k, bool p17, bool g17, std::int64_t regOff, std::uint64_t o, std::int64_t hint, Rule rule,
		std::uint64_t real, bool exists = true)
	{
		const GameAccess a = resolve_game(k, p17, g17, regOff, o, hint);
		char             buf[256];
		std::snprintf(buf, sizeof(buf), "game   %-44s -> %s, real +0x%llX%s", name, rule_name(a.rule), static_cast<unsigned long long>(a.real),
			a.exists ? "" : " (does not exist)");
		expect(a.rule == rule && a.exists == exists && (!exists || a.real == real), buf);
	}
}

int main()
{
	// ---- decoder ----
	insn("mov rax,[rcx+0x200]", { 0x48, 0x8B, 0x81, 0x00, 0x02, 0x00, 0x00 }, true, 1, -1, 0, true, false);
	insn("mov rcx,[rcx+0x200]", { 0x48, 0x8B, 0x89, 0x00, 0x02, 0x00, 0x00 }, true, 1, -1, 1, true, false);
	insn("mov r8,[rcx+0x10]", { 0x4C, 0x8B, 0x41, 0x10 }, true, 1, -1, 8, true, false);
	insn("mov eax,[r12]", { 0x41, 0x8B, 0x04, 0x24 }, true, 12, -1, 0, true, false);
	insn("mov [rax+8],rcx", { 0x48, 0x89, 0x48, 0x08 }, true, 0, -1, 1, false, true);
	insn("movzx eax,byte [rcx+0x10]", { 0x0F, 0xB6, 0x41, 0x10 }, true, 1, -1, 0, true, false);
	insn("cmp [rax+8],rcx", { 0x48, 0x39, 0x48, 0x08 }, true, 0, -1, 1, false, false);
	insn("movss xmm0,[rcx+0x10]", { 0xF3, 0x0F, 0x10, 0x41, 0x10 }, true, 1, -1, -1, false, false);
	insn("vmovss xmm0,[rcx+0x10]", { 0xC5, 0xFA, 0x10, 0x41, 0x10 }, true, 1, -1, -1, false, false);
	insn("add dword [rcx+0x10],1", { 0x83, 0x41, 0x10, 0x01 }, true, 1, -1, -1, false, false);
	insn("call [rcx+0x18]", { 0xFF, 0x51, 0x18 }, true, 1, -1, -1, false, false);
	insn("mov rax,[rbx+rdi*8+0x20]", { 0x48, 0x8B, 0x44, 0xFB, 0x20 }, true, 3, 7, 0, true, false);
	insn("mov rax,[rip+0x1234]", { 0x48, 0x8B, 0x05, 0x34, 0x12, 0x00, 0x00 }, false, -1, -1, -1, false, false);
	insn("rep movsq", { 0xF3, 0x48, 0xA5 }, true, 6, 7, -1, false, false);
	insn("lock xadd [rcx],rax", { 0xF0, 0x48, 0x0F, 0xC1, 0x01 }, true, 1, -1, 0, true, true);

	// ---- refusals ----
	refuse("mov rax,[rcx+0x200], pointer rcx", { 0x48, 0x8B, 0x81, 0x00, 0x02, 0x00, 0x00 }, 1, Refusal::none);
	refuse("mov [rcx+8],rcx (stores the pointer)", { 0x48, 0x89, 0x49, 0x08 }, 1, Refusal::storesPointer);
	refuse("mov [rcx+8],rax", { 0x48, 0x89, 0x41, 0x08 }, 1, Refusal::none);
	refuse("mul qword [rax] (writes RAX)", { 0x48, 0xF7, 0x20 }, 0, Refusal::implicitWrite);
	refuse("mul qword [rcx]", { 0x48, 0xF7, 0x21 }, 1, Refusal::none);
	refuse("lock xadd [rax],rax (exchange)", { 0xF0, 0x48, 0x0F, 0xC1, 0x00 }, 0, Refusal::exchange);
	refuse("lock cmpxchg [rax],rcx (RAX implicit)", { 0xF0, 0x48, 0x0F, 0xB1, 0x08 }, 0, Refusal::implicitWrite);
	refuse("mov rax,[rip+x]", { 0x48, 0x8B, 0x05, 0, 0, 0, 0 }, 0, Refusal::noRegister);
	refuse("rsp base", { 0x48, 0x8B, 0x04, 0x24 }, 4, Refusal::noRegister);

	// ---- register after the single step ----
	{
		const Insn ld = dec({ 0x48, 0x8B, 0x89, 0x00, 0x02, 0x00, 0x00 });  // mov rcx,[rcx+0x200]
		expect(restore(ld, 1, 0x1000, 0x9000, 0x4242) == 0x4242, "restore: mov rcx,[rcx+..] keeps the loaded value");
		const Insn other = dec({ 0x48, 0x8B, 0x81, 0x00, 0x02, 0x00, 0x00 });  // mov rax,[rcx+0x200]
		expect(restore(other, 1, 0x1000, 0x9000, 0x9000) == 0x1000, "restore: base register unchanged -> shadow value back");
		expect(restore(ld, 1, 0x1000, 0x9000, 0x9000) == 0x9000,
			"restore: loaded value equal to the real address is data, kept (no false restore)");
		const Insn movs = dec({ 0xF3, 0x48, 0xA5 });
		expect(restore(movs, 6, 0x1010, 0x9020, 0x9028) == 0x1018, "restore: rep movsq advanced RSI by 8 -> shadow +8 (next element maps again)");
	}

	// ---- layouts ----
	Layout vm{ 0x180, 0x10, 0x9000, {} };
	std::uint64_t out = 0;
	expect(map_offset(vm, 0x200, false, true, out) && out == 0x210, "map: SkyrimVM impl 1.6 0x200 -> 1.7 0x210");
	expect(map_offset(vm, 0x100, false, true, out) && out == 0x100, "map: below the insertion point unchanged");
	expect(!map_offset(vm, 0x180, true, false, out), "map: 1.7 member inside the inserted range does not exist on 1.6");
	expect(map_offset(vm, 0x190, true, false, out) && out == 0x180, "map: 1.7 0x190 -> 1.6 0x180");
	expect(!map_offset(vm, 0x8FF8, false, true, out), "map: result past the shadow span refused");

	const Layout pc17{ 0x2D8, 0x8, 0x2000, { 0x0, 0x20, 0x30, 0x38, 0xA0, 0xB8, 0xC0, 0xD0, 0xD8, 0xE0, 0x2B8, 0x2C0, 0x2C8, 0x2D0, 0x2D8, 0x2E0, 0x338, 0x390 } };
	const Layout pc16{ 0x2D8, 0x8, 0x2000, { 0x0, 0x20, 0x30, 0x38, 0xA0, 0xB8, 0xC0, 0xD0, 0xD8, 0xE0, 0x2B8, 0x2C0, 0x2C8, 0x2D0, 0x2D8, 0x330, 0x388 } };

	// 1.6 plugin on 1.7 (the direction 0.8.0 targets)
	game("whole object, runtime data", pc17, false, true, 0, 0x3E0, -1, Rule::gameLayout, 0x3E0);
	game("ActorValueOwner base, member past insert", pc17, false, true, 0xB8, 0x300, -1, Rule::gameLayout, 0x300);
	game("plugin's cell-event source (1.6 0x2D8) +8", pc17, false, true, 0x2D8, 0x2E0, -1, Rule::pluginBase, 0x2E8);
	game("plugin's death-event source (1.6 0x330)", pc17, false, true, 0x330, 0x330, -1, Rule::pluginBase, 0x338);
	game("game's own cell source (1.7 0x2E0), no hint", pc17, false, true, 0x2E0, 0x2E0, -1, Rule::gameLayout, 0x2E0);
	game("inside plugin-passed 0x2D8, game computed +8", pc17, false, true, 0x2E0, 0x2E8, 0x2D8, Rule::nested, 0x2F0);
	game("unknown interior pointer, no hint", pc17, false, true, 0x400, 0x400, -1, Rule::ambiguous, 0x400);
	game("near the last plugin base (hint 0x388)", pc17, false, true, 0x3A0, 0x3A0, 0x388, Rule::nested, 0x3A8);
	game("far past the last plugin base (hint 0x388)", pc17, false, true, 0x3F0, 0x3F0, 0x388, Rule::ambiguous, 0x3F0);
	game("past the shadow span", pc17, false, true, 0, 0x2400, -1, Rule::gameLayout, 0, false);

	// 1.7 plugin on 1.6
	game("plugin's 1.7 cell source 0x2E0", pc16, true, false, 0x2E0, 0x2E8, -1, Rule::pluginBase, 0x2E0);
	game("0x2D8 on 1.6: game's own cell source", pc16, true, false, 0x2D8, 0x2D8, -1, Rule::gameLayout, 0x2D8);
	game("whole object", pc16, true, false, 0, 0x2D8, -1, Rule::gameLayout, 0x2D8);
	game("same layout", pc16, false, false, 0x2E0, 0x2E0, -1, Rule::sameLayout, 0x2E0);

	// ---- global read as [offset + module base] (Bruiser 1.1.0 +0x3C958, CommonLib REL::ID getter) ----
	{
		// Values from the 2026-12-07 crash: rax = 0x3941000 (ID 400475's offset), rbx = SkyrimSE.exe base.
		const std::uint64_t exe = 0x7FF671120000, off = 0x3941000, fault = 0x7FF674A61000;
		const Insn d = dec({ 0x48, 0x8B, 0x04, 0x18 });  // mov rax,[rax+rbx]
		expect(d.ok && d.base == 0 && d.index == 3 && d.scale == 1 && d.disp == 0, "decode mov rax,[rax+rbx]: base rax, index rbx, disp 0");
		const int reg = pick_sum_reg(d, off, exe, fault);
		expect(reg == 0, "sum    [rax+rbx] adds up to the shadow global -> carry the redirect in rax");
		expect(check(d, reg) == Refusal::none, "check  mov rax,[rax+rbx] with rax -> none");
		// rax receives the loaded value: after the step it keeps the loaded pointer, not the moved offset.
		expect(restore(d, reg, off, off + 0x1234, 0xABCDEF) == 0xABCDEF, "restore rax after the load keeps the loaded value");
		expect(pick_sum_reg(d, off, exe, fault + 8) == -1, "sum    registers that do not add up to the fault -> refused");
		const Insn ds = dec({ 0x48, 0x8B, 0x44, 0x18, 0x08 });  // mov rax,[rax+rbx+8]
		expect(ds.disp == 8 && pick_sum_reg(ds, off, exe, fault + 8) == 0, "sum    [rax+rbx+8] with disp 8 -> rax");
		const Insn dn = dec({ 0x48, 0x8B, 0x0C, 0x24 });  // mov rcx,[rsp]: no index
		expect(pick_sum_reg(dn, fault, 0, fault) == -1, "sum    single-register operand -> not this rule");
		const Insn dx = dec({ 0x48, 0x8B, 0x04, 0x5C });  // mov rax,[rsp+rbx*2]: base rsp, index scaled
		expect(pick_sum_reg(dx, 0x100, (fault - 0x100) / 2, fault) == -1, "sum    base rsp, index scaled -> refused");
		const Insn dst = dec({ 0x48, 0x89, 0x04, 0x18 });  // mov [rax+rbx],rax: stores the base register
		expect(pick_sum_reg(dst, off, exe, fault) == 3, "sum    mov [rax+rbx],rax stores rax -> carry it in rbx instead");
	}

	// ---- BSInputEventQueue: three ranges that moved by different amounts; pointers to events the plugin computed ----
	{
		Layout q{ 0, 0, 0x1000, { 0 } };
		q.segments = { { 0x00, 0x1C, 0x00 }, { 0x20, 0x360, 0x28 }, { 0x380, 0x10, 0x558 } };
		q.interiorIsPlugin = true;
		std::uint64_t m = 0;
		expect(map_offset(q, 0x04, false, true, m) && m == 0x04, "queue: button count 0x04 unchanged");
		expect(map_offset(q, 0x18, false, true, m) && m == 0x18, "queue: kinect count 0x18 unchanged");
		expect(!map_offset(q, 0x1C, false, true, m), "queue: 1.6 padding 0x1C is a new count on 1.7: not mapped");
		expect(map_offset(q, 0x20, false, true, m) && m == 0x28, "queue: first button event 0x20 -> 0x28");
		expect(map_offset(q, 0x200, false, true, m) && m == 0x208, "queue: char events 0x200 -> 0x208");
		expect(map_offset(q, 0x37F, false, true, m) && m == 0x387, "queue: last byte of the kinect events 0x37F -> 0x387");
		expect(map_offset(q, 0x380, false, true, m) && m == 0x558, "queue: head 0x380 -> 0x558");
		expect(map_offset(q, 0x388, false, true, m) && m == 0x560, "queue: tail 0x388 -> 0x560");
		expect(!map_offset(q, 0x390, false, true, m), "queue: past the 1.6 object: not mapped");
		expect(map_offset(q, 0x28, true, false, m) && m == 0x20, "queue: 1.7 plugin on 1.6, first button event 0x28 -> 0x20");
		expect(map_offset(q, 0x560, true, false, m) && m == 0x388, "queue: 1.7 plugin on 1.6, tail 0x560 -> 0x388");
		expect(!map_offset(q, 0x1C, true, false, m) && !map_offset(q, 0x388, true, false, m) && !map_offset(q, 0x518, true, false, m),
			"queue: 1.7 plugin on 1.6, the new counts and pools do not exist");
		expect(map_offset(q, 0x1C, false, false, m) && m == 0x1C && map_offset(q, 0x558, true, true, m) && m == 0x558, "queue: same layout is the identity");
		game("queue: game has the object, reads the tail", q, false, true, 0, 0x560, -1, Rule::gameLayout, 0x560);
		game("queue: game reads plugin event 1 (+0x10)", q, false, true, 0x50, 0x60, -1, Rule::pluginInterior, 0x68);
		game("queue: game reads plugin char event 0", q, false, true, 0x200, 0x218, -1, Rule::pluginInterior, 0x220);
		game("queue: pointer into the 1.6 padding", q, false, true, 0x1C, 0x1C, -1, Rule::pluginInterior, 0, false);
		game("queue: same layout", q, true, true, 0x50, 0x60, -1, Rule::sameLayout, 0x60);
		const GameAccess held = resolve_game(q, false, true, 0x58, 0x68, -1, true);
		expect(held.rule == Rule::gameLayout && held.real == 0x68, "queue: game was handed the object: its own member pointer keeps the game layout");
		q.arrays = { { 0x20, 0x30, 10, 0x28 }, { 0x200, 0x20, 5, 0x208 }, { 0x2A0, 0x30, 1, 0x2A8 }, { 0x2D0, 0x30, 2, 0x2D8 }, { 0x330, 0x20, 1, 0x338 }, { 0x350, 0x30, 1, 0x358 } };
		int wrongPlugin = 0, wrongGame = 0;
		for (const Array& a : q.arrays) {
			for (std::uint64_t e = 0; e < a.count; ++e) {
				const std::uint64_t p = a.from16 + e * a.stride, g = a.to17 + e * a.stride;
				const GameAccess    rp = resolve_game(q, false, true, static_cast<std::int64_t>(p), p + 0x10, -1, true);
				const GameAccess    rg = resolve_game(q, false, true, static_cast<std::int64_t>(g), g + 0x10, -1, true);
				wrongPlugin += rp.rule != Rule::pluginInterior || rp.real != g + 0x10;
				wrongGame += rg.rule != Rule::gameLayout || rg.real != g + 0x10;
			}
		}
		expect(wrongPlugin == 0, "queue: game holds the object and follows the plugin's pointer to any of the 20 events: the plugin's layout");
		expect(wrongGame == 0, "queue: ... and its own pointer to any of them: the game's layout");
		expect(resolve_game(q, false, true, 0x20, 0x20, -1, true, true).rule == Rule::gameLayout, "queue: ... a write at +0x20 is the 1.7 event count there");
		expect(resolve_game(q, false, true, 0x20, 0x20, -1, false, true).rule == Rule::pluginInterior, "queue: without the object, +0x20 is the plugin's first event");
		const GameAccess rev = resolve_game(q, true, false, 0x58, 0x68, -1, true);
		expect(rev.rule == Rule::pluginInterior && rev.real == 0x60, "queue: 1.7 plugin on 1.6, held object, plugin event 1");
		const GameAccess back = resolve_game(q, true, false, 0x58, 0x68, -1);
		expect(back.rule == Rule::pluginInterior && back.exists && back.real == 0x60, "queue: 1.7 plugin on 1.6, event 1 (+0x10) 0x68 -> 0x60");
	}

	std::printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
