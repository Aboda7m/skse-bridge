// Native regression tests for the patch guard's site check (src/patchsite.cpp, src/insnlen.cpp).
// Build and run: tests/run.sh   (g++ or clang++, no Windows needed; these two sources include no Windows header)
//
// The ID 40445 cases are the permanent regression for the 0.7.4 defect: the guard approved any in-function
// write when the Address Library span of the function was unchanged. For ID 40445 the span is 0xAB0 in both
// 1.6.1170 and 1.7.104, yet the call at +0x282 (1.6.1170) is at +0x268 in 1.7.104, and +0x282 there is inside
// "mulss xmm9, [rip+...]". The byte windows below are those two instruction sequences, each starting at an
// instruction boundary (1.6.1170: +0x25B, 1.7.104: +0x25D).
//
// Extra mode, used by tests/real_40445.py with the real executables:
//   patchguard_test --site <hex bytes from the anchor> <delta> <n> <limit> <spanSame 0|1> <shape> <ok|warn|block>
#include "../src/insnlen.h"
#include "../src/patchsite.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace bridge;

namespace
{
	int g_fail = 0, g_run = 0;

	const char* verdict_name(SiteVerdict v) { return v == SiteVerdict::ok ? "ok" : (v == SiteVerdict::warn ? "warn" : "block"); }

	void check(const char* name, const std::vector<std::uint8_t>& code, std::size_t delta, std::size_t n, std::size_t limit, bool spanSame,
		SiteShape wantShape, SiteVerdict wantVerdict)
	{
		++g_run;
		const SiteInfo    s = analyze_site(code.data(), code.size(), delta, n, limit);
		const SiteVerdict v = judge_site(s, spanSame);
		const bool        pass = s.shape == wantShape && v == wantVerdict;
		std::printf("%s %-58s shape=%-14s verdict=%s\n", pass ? "PASS" : "FAIL", name, site_shape_name(s.shape), verdict_name(v));
		if (!pass) {
			std::printf("     expected shape=%s verdict=%s\n", site_shape_name(wantShape), verdict_name(wantVerdict));
			++g_fail;
		}
	}

	void len(const char* name, std::vector<std::uint8_t> b, std::size_t want)
	{
		++g_run;
		b.resize(b.size() + 16, 0x90);
		const std::size_t got = insn_length(b.data(), b.size());
		std::printf("%s len %-54s %zu\n", got == want ? "PASS" : "FAIL", name, got);
		if (got != want) {
			std::printf("     expected %zu\n", want);
			++g_fail;
		}
	}

	// SkyrimSE.exe 1.6.1170, ID 40445 +0x25B .. +0x292
	const std::vector<std::uint8_t> k40445_1170 = {
		0xE8, 0x40, 0x8F, 0x02, 0x00,                    // +25B call
		0x48, 0x8B, 0x0D, 0x99, 0x6C, 0x9C, 0x01,        // +260 mov rcx,[rip+..]
		0xE8, 0x44, 0x18, 0xF0, 0xFF,                    // +267 call
		0x0F, 0x28, 0xF8,                                // +26C movaps xmm7,xmm0
		0xF3, 0x0F, 0x59, 0x3D, 0xED, 0x05, 0x0B, 0x01,  // +26F mulss xmm7,[rip+..]
		0x41, 0x0F, 0x28, 0xC8,                          // +277 movaps xmm1,xmm8
		0x48, 0x8B, 0x0D, 0x7E, 0x6C, 0x9C, 0x01,        // +27B mov rcx,[rip+..]
		0xE8, 0x69, 0x15, 0xF0, 0xFF,                    // +282 call (ID 36291)  <- the hooked call site
		0x48, 0x8B, 0x0D, 0x72, 0x6C, 0x9C, 0x01,        // +287 mov rcx,[rip+..]
		0xE8, 0x1D, 0x18, 0xF0, 0xFF,                    // +28E call
	};
	// SkyrimSE.exe 1.7.104, ID 40445 +0x25D .. +0x295
	const std::vector<std::uint8_t> k40445_7104 = {
		0x41, 0x0F, 0x28, 0xC8,                                // +25D movaps xmm1,xmm8
		0x48, 0x8B, 0x0D, 0x68, 0xBD, 0xA5, 0x01,              // +261 mov rcx,[rip+..]
		0xE8, 0xF3, 0x14, 0xF0, 0xFF,                          // +268 call (ID 36291)  <- where the call is now
		0x48, 0x8B, 0x0D, 0x5C, 0xBD, 0xA5, 0x01,              // +26D mov rcx,[rip+..]
		0xE8, 0xA7, 0x17, 0xF0, 0xFF,                          // +274 call
		0x44, 0x0F, 0x28, 0xC8,                                // +279 movaps xmm9,xmm0
		0xF3, 0x44, 0x0F, 0x59, 0x0D, 0x0E, 0x79, 0x11, 0x01,  // +27D mulss xmm9,[rip+..]  <- +0x282 is inside this
		0xF3, 0x44, 0x0F, 0x5C, 0xCF,                          // +286 subss xmm9,xmm7
		0xC6, 0x85, 0x38, 0x05, 0x00, 0x00, 0x00,              // +28B mov byte [rbp+538h],0
		0x41, 0x0F, 0x28, 0xC8,                                // +292 movaps xmm1,xmm8
	};

	int site_mode(int argc, char** argv)
	{
		if (argc != 9) {
			std::fprintf(stderr, "usage: --site <hex> <delta> <n> <limit> <spanSame> <shape> <verdict>\n");
			return 2;
		}
		std::vector<std::uint8_t> code;
		for (const char* h = argv[2]; h[0] && h[1]; h += 2) {
			char t[3] = { h[0], h[1], 0 };
			code.push_back(static_cast<std::uint8_t>(std::strtoul(t, nullptr, 16)));
		}
		const std::size_t delta = std::strtoull(argv[3], nullptr, 0), n = std::strtoull(argv[4], nullptr, 0), limit = std::strtoull(argv[5], nullptr, 0);
		const SiteInfo    s = analyze_site(code.data(), code.size(), delta, n, limit);
		const SiteVerdict v = judge_site(s, std::atoi(argv[6]) != 0);
		const bool        pass = std::string(site_shape_name(s.shape)) == argv[7] && std::string(verdict_name(v)) == argv[8];
		std::printf("%s shape=%s verdict=%s (insn at +0x%zX, %zu bytes)\n", pass ? "PASS" : "FAIL", site_shape_name(s.shape), verdict_name(v), s.insnStart, s.insnLen);
		return pass ? 0 : 1;
	}
}

int main(int argc, char** argv)
{
	if (argc > 1 && std::strcmp(argv[1], "--site") == 0) {
		return site_mode(argc, argv);
	}

	// ---- instruction lengths ----
	len("push rbp", { 0x55 }, 1);
	len("mov rbp,rsp", { 0x48, 0x8B, 0xEC }, 3);
	len("call rel32", { 0xE8, 1, 2, 3, 4 }, 5);
	len("jmp rel8", { 0xEB, 0x10 }, 2);
	len("jz rel32", { 0x0F, 0x84, 1, 2, 3, 4 }, 6);
	len("call [rip+disp32]", { 0xFF, 0x15, 1, 2, 3, 4 }, 6);
	len("call [rax+disp32]", { 0xFF, 0x90, 0x68, 0x04, 0, 0 }, 6);
	len("mov rax,imm64", { 0x48, 0xB8, 1, 2, 3, 4, 5, 6, 7, 8 }, 10);
	len("mov eax,imm32", { 0xB8, 1, 2, 3, 4 }, 5);
	len("mov ax,imm16", { 0x66, 0xB8, 1, 2 }, 4);
	len("mov [rsp+disp8],imm32 (SIB)", { 0xC7, 0x44, 0x24, 0x20, 1, 2, 3, 4 }, 8);
	len("mov byte [rbp+disp32],imm8", { 0xC6, 0x85, 0x38, 0x05, 0, 0, 0 }, 7);
	len("test byte [rax],imm8 (F6 /0)", { 0xF6, 0x00, 0x01 }, 3);
	len("not dword [rax] (F7 /2)", { 0xF7, 0x10 }, 2);
	len("test dword [rax],imm32 (F7 /0)", { 0xF7, 0x00, 1, 2, 3, 4 }, 6);
	len("mulss xmm9,[rip+disp32]", { 0xF3, 0x44, 0x0F, 0x59, 0x0D, 1, 2, 3, 4 }, 9);
	len("pshufd xmm0,xmm1,imm8", { 0x66, 0x0F, 0x70, 0xC1, 0x1B }, 5);
	len("pshufb xmm0,xmm1 (0F 38)", { 0x66, 0x0F, 0x38, 0x00, 0xC1 }, 5);
	len("roundss (0F 3A, imm8)", { 0x66, 0x0F, 0x3A, 0x0A, 0xC1, 0x01 }, 6);
	len("vmovaps ymm0,ymm1 (VEX2)", { 0xC5, 0xFC, 0x28, 0xC1 }, 4);
	len("vpermq ymm0,ymm1,imm8 (VEX3)", { 0xC4, 0xE3, 0xFD, 0x00, 0xC1, 0x1B }, 6);
	len("mov rax,[moffs64]", { 0x48, 0xA1, 1, 2, 3, 4, 5, 6, 7, 8 }, 10);
	len("ret imm16", { 0xC2, 0x08, 0x00 }, 3);
	len("lock cmpxchg [rcx],edx", { 0xF0, 0x0F, 0xB1, 0x11 }, 4);
	len("nop dword [rax+rax+disp32]", { 0x0F, 0x1F, 0x84, 0x00, 0, 0, 0, 0 }, 8);
	len("invalid in 64-bit (06)", { 0x06 }, 0);
	len("invalid in 64-bit (EA)", { 0xEA }, 0);

	// ---- ID 40445: the defect and its controls ----
	// 1.7.104, the offset a 1.6.1170 plugin uses (+0x282 = anchor + 0x25). Span is unchanged (0xAB0).
	check("40445 1.7.104 +0x282, 5-byte call hook, span same", k40445_7104, 0x282 - 0x25D, 5, 0, true, SiteShape::midInstruction, SiteVerdict::block);
	check("40445 1.7.104 +0x282, span reported changed", k40445_7104, 0x282 - 0x25D, 5, 0, false, SiteShape::midInstruction, SiteVerdict::block);
	// 1.7.104, where the call really is (+0x268): what a rebuilt plugin patches.
	check("40445 1.7.104 +0x268, 5-byte call hook (valid)", k40445_7104, 0x268 - 0x25D, 5, 0, true, SiteShape::hook, SiteVerdict::ok);
	// 1.6.1170, the original site (+0x282): must stay allowed for a plugin on its own layout.
	check("40445 1.6.1170 +0x282, 5-byte call hook (valid)", k40445_1170, 0x282 - 0x25B, 5, 0, true, SiteShape::hook, SiteVerdict::ok);
	// The reverse direction (a 1.7 plugin on 1.6.1170 using +0x268): inside "call" at +0x267.
	check("40445 1.6.1170 +0x268 (1.7 offset on 1.6)", k40445_1170, 0x268 - 0x25B, 5, 0, true, SiteShape::midInstruction, SiteVerdict::block);

	// ---- an E8 byte is not a call: opcode-only checks are not enough ----
	// mov rax,0x3E8 ; nop*4 : the byte at +3 is E8 but it is the immediate.
	const std::vector<std::uint8_t> immE8 = { 0x48, 0xC7, 0xC0, 0xE8, 0x03, 0x00, 0x00, 0x90, 0x90, 0x90, 0x90 };
	check("E8 inside an immediate, span changed (old rule: allowed)", immE8, 3, 5, 0, false, SiteShape::midInstruction, SiteVerdict::block);
	check("E8 inside an immediate, span same", immE8, 3, 5, 0, true, SiteShape::midInstruction, SiteVerdict::block);
	// A real E8 whose 5 bytes are a call, but preceded by code: boundary found by the sweep.
	const std::vector<std::uint8_t> realCall = { 0x48, 0x89, 0x5C, 0x24, 0x08, 0xE8, 0x10, 0x00, 0x00, 0x00, 0xC3 };
	check("call after a prologue instruction, span changed", realCall, 5, 5, 0, false, SiteShape::hook, SiteVerdict::warn);

	// ---- other write shapes ----
	const std::vector<std::uint8_t> mix = {
		0xFF, 0x15, 0x00, 0x10, 0x00, 0x00,  // +00 call [rip+..]
		0x0F, 0x84, 0x20, 0x00, 0x00, 0x00,  // +06 jz rel32
		0x77, 0x10,                          // +0C ja short
		0x8B, 0xC1,                          // +0E mov eax,ecx
		0x48, 0x83, 0xC4, 0x28,              // +10 add rsp,28h
		0xC3,                                // +14 ret
		0xCC, 0xCC, 0xCC,
	};
	check("6-byte write over call [rip+disp32]", mix, 0x00, 6, 0, true, SiteShape::hook, SiteVerdict::ok);
	check("6-byte write over jz rel32, span changed", mix, 0x06, 6, 0, false, SiteShape::hook, SiteVerdict::warn);
	check("2-byte write over ja short", mix, 0x0C, 2, 0, true, SiteShape::hook, SiteVerdict::ok);
	check("6-byte write one byte late (inside call)", mix, 0x01, 6, 0, true, SiteShape::midInstruction, SiteVerdict::block);
	check("6-byte NOP fill over two whole instructions", mix, 0x0E, 6, 0, true, SiteShape::wholeInsns, SiteVerdict::warn);
	check("same, span changed", mix, 0x0E, 6, 0, false, SiteShape::wholeInsns, SiteVerdict::block);
	check("1-byte opcode patch on ja short (77 -> EB)", mix, 0x0C, 1, 0, true, SiteShape::insideFirst, SiteVerdict::warn);
	check("same, span changed", mix, 0x0C, 1, 0, false, SiteShape::insideFirst, SiteVerdict::block);
	check("5-byte write over mov+add (ends inside add)", mix, 0x0E, 5, 0, true, SiteShape::tornTail, SiteVerdict::warn);
	check("same, span changed", mix, 0x0E, 5, 0, false, SiteShape::tornTail, SiteVerdict::block);
	check("5-byte write over jz rel32 start (not a 5-byte insn)", mix, 0x06, 5, 0, true, SiteShape::insideFirst, SiteVerdict::warn);
	check("write runs past the function's region", mix, 0x10, 8, 0x15, true, SiteShape::crossesLimit, SiteVerdict::block);
	check("write at the last instruction, inside the region", mix, 0x14, 1, 0x15, true, SiteShape::wholeInsns, SiteVerdict::warn);

	// ---- cannot decode: fail closed ----
	const std::vector<std::uint8_t> junk = { 0x48, 0x8B, 0xC1, 0x06, 0x07, 0xE8, 0x00, 0x00, 0x00, 0x00, 0xC3 };
	check("undecodable bytes before the site, span same", junk, 5, 5, 0, true, SiteShape::undecodable, SiteVerdict::block);
	check("write longer than the bytes available", mix, 0x14, 16, 0, true, SiteShape::undecodable, SiteVerdict::block);

	std::printf("\n%d checks, %d failed\n", g_run, g_fail);
	return g_fail ? 1 : 0;
}
