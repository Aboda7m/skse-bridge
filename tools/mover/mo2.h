// Mod Organizer 2 configuration as MO2 itself reads it. Pure logic on file contents (no Windows headers), so tests/
// builds and checks it natively. Sources (ModOrganizer2/modorganizer):
//   settings.cpp: [General] selected_profile (a byte array, UTF-8); [Settings] base_directory, mod_directory,
//     overwrite_directory, profiles_directory; "%BASE_DIR%" in those is replaced by base_directory, which defaults to the
//     folder holding ModOrganizer.ini.
//   profile.cpp: <profiles>\<profile>\modlist.txt, one mod per line, the FIRST line has the HIGHEST priority; "+" enabled,
//     "-" disabled, "*" foreign (not a folder in mods\, enabled), a bare name enabled, "#" comment. Overwrite is not
//     listed and always has the highest priority.
#pragma once

#include <string>
#include <vector>

namespace mover::mo2
{
	// Value of key in [section] of a QSettings ini text, unescaped (quotes, \\, \", \xHHHH, @ByteArray(...)).
	// found=false when the key is not there.
	std::wstring ini_value(const std::wstring& text, const std::wstring& section, const std::wstring& key, bool* found = nullptr);
	// QSettings value text -> plain string (quotes, escapes, @ByteArray(...)).
	std::wstring unescape(const std::wstring& raw);

	struct Config
	{
		std::wstring iniDir;     // folder of ModOrganizer.ini
		std::wstring base;       // base_directory
		std::wstring mods;       // mod_directory
		std::wstring overwrite;  // overwrite_directory
		std::wstring profiles;   // profiles_directory
		std::wstring profile;    // selected_profile ("" = not set)
		std::wstring gamePath;   // [General] gamePath
		std::wstring gameName;   // [General] gameName
	};
	// iniDir without trailing separator. Paths come back with backslashes and no trailing separator.
	Config parse_config(const std::wstring& iniText, const std::wstring& iniDir);

	struct Entry
	{
		std::wstring name;
		bool         enabled{ false };
		bool         foreign{ false };  // "*": DLC / unmanaged plugin, no folder in mods\ .
	};
	// Entries in file order: index 0 has the highest priority.
	std::vector<Entry> parse_modlist(const std::wstring& text);

	std::wstring normalize_path(std::wstring p);  // forward slashes -> backslashes, no trailing separator
}
