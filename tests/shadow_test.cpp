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

	std::printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
