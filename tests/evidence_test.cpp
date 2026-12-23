// Observation records (src/evidence.cpp): what the game was seen doing with a plugin loaded directly by SKSE.
#include "../src/evidence.h"

#include <cstdio>
#include <string>

using namespace bridge;
using evidence::Kind;
using evidence::Record;

namespace
{
	int failures = 0, checks = 0;

	void expect(bool ok, const std::string& what)
	{
		++checks;
		failures += !ok;
		std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
	}
}

int main()
{
	const std::uint32_t g104 = placement::pack(1, 7, 104), g1170 = placement::pack(1, 6, 1170);
	Record msg{ Kind::message, g104, "DynamicStealingBlockingSKSE.dll", 0x6789ABCD, 123456, 1766480000,
		"DynamicStealingBlockingSKSE.dll: C:\\vcpkg\\REL/Relocation.h(613): failed to open address library file\r\nline | two" };
	Record ran{ Kind::ran, g104, "po3_Tweaks.dll", 0x11112222, 999, 1766480100, "" };

	const std::string text = "junk line\r\n" + evidence::line(msg) + "\r\n" + evidence::line(ran) + "\r\nv1|ran|zz|bad|1|2|3\r\nv2|ran|1|x|1|2|3\r\n";
	const auto        all = evidence::parse(text);
	expect(all.size() == 2, "parse keeps the 2 valid records and skips junk, bad numbers and other versions");
	expect(all.size() == 2 && all[0].kind == Kind::message && all[0].text == msg.text && all[0].file == msg.file && all[0].stamp == msg.stamp &&
	           all[0].size == msg.size && all[0].when == msg.when && all[0].game == g104,
		"message record round-trips, with line breaks, '|' and backslashes in the text");
	expect(all.size() == 2 && all[1].kind == Kind::ran && all[1].file == "po3_Tweaks.dll", "ran record round-trips");
	expect(evidence::line(msg).find('\n') == std::string::npos, "a record is one line");

	// lookup: exact file identity and game
	expect(evidence::lookup(all, "PO3_TWEAKS.DLL", 0x11112222, 999, g104).kind == Kind::ran, "lookup ignores the case of the file name");
	expect(evidence::lookup(all, "po3_Tweaks.dll", 0x11112222, 999, g1170).kind == Kind::none, "another game version: no record");
	expect(evidence::lookup(all, "po3_Tweaks.dll", 0x11112223, 999, g104).kind == Kind::none, "another build (TimeDateStamp): no record");
	expect(evidence::lookup(all, "po3_Tweaks.dll", 0x11112222, 1000, g104).kind == Kind::none, "another file size: no record");
	// newest wins
	auto more = all;
	Record later = msg;
	later.kind = Kind::ran;
	later.text.clear();
	later.when = msg.when + 500;
	more.push_back(later);
	expect(evidence::lookup(more, msg.file, msg.stamp, msg.size, g104).kind == Kind::ran, "a later 'ran' replaces an earlier message");
	Record again = msg;
	again.when = later.when + 500;
	more.push_back(again);
	expect(evidence::lookup(more, msg.file, msg.stamp, msg.size, g104).kind == Kind::message, "a later message replaces an earlier 'ran'");
	const auto small = evidence::compact(more);
	expect(small.size() == 2 && evidence::lookup(small, msg.file, msg.stamp, msg.size, g104).when == again.when, "compact keeps the newest record of each file");

	// Which messages are a reason to move a plugin
	for (const char* t : { "X.dll: REL/Relocation.h(613): failed to open address library file", "Failed to find the id within the address library: 19275",
			 "Unsupported address library format: 5", "couldn't open versionlib-1-7-104-0.bin", "a.dll: include\\REL\\ID.h(320): Failed to locate an appropriate address library",
			 "REL/Module.h(98): failed to obtain file version" }) {
		expect(evidence::address_library_error(t), std::string("Address Library error: ") + t);
	}
	for (const char* t : { "PapyrusExtender is required", "po3_Tweaks: could not read po3_Tweaks.ini", "SkyUI: error code 5", "Version 2.1 of MCM Helper is installed", "" }) {
		expect(!evidence::address_library_error(t), std::string("not an Address Library error: ") + t);
	}

	// As placement::decide takes it
	expect(evidence::observed(all[0]).kind == placement::Observed::Kind::message && evidence::observed(all[0]).addressLibraryError &&
	           evidence::observed(all[0]).date == "2025-12-23",
		"observed(): Address Library message with its date (" + evidence::observed(all[0]).date + ")");
	Record nolib = msg;
	nolib.libraryMissing = true;
	const auto back = evidence::parse(evidence::line(nolib));
	expect(back.size() == 1 && back[0].libraryMissing && !evidence::observed(back[0]).addressLibraryError,
		"a message shown while no Address Library was installed is not held against the plugin");
	expect(evidence::observed(Record{}).kind == placement::Observed::Kind::none && evidence::date(0).empty(), "no record: nothing observed");

	std::printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
