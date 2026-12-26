// Which folder a plugin DLL belongs in for a given game: Data\SKSE\Plugins (SKSE loads it) or the Legacy folder
// (SKSE-Bridge hosts it). Shared by the bridge's startup check (placecheck.cpp) and SKSE-Bridge-Mover.exe.
// Pure logic on the facts read from the DLL file (no Windows headers), so tests/ builds and checks it natively.
#pragma once

#include <cstdint>
#include <string>

namespace bridge::placement
{
	// Versions are packed the way SKSE packs them (REL::Version::pack): major<<24 | minor<<16 | patch<<4 | build.
	[[nodiscard]] constexpr std::uint32_t pack(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d = 0) noexcept
	{
		return ((a & 0xFF) << 24) | ((b & 0xFF) << 16) | ((c & 0xFFF) << 4) | (d & 0xF);
	}
	[[nodiscard]] std::string ver_str(std::uint32_t packed);  // "1.6.1170.0"
	[[nodiscard]] std::string ver_short(std::uint32_t packed);  // "1.6.1170"

	// What the DLL file says about itself. Filled from PeReport (pe.cpp, facts_of) or by tests.
	struct Facts
	{
		bool          pe64{ false };      // a readable x64 PE image
		bool          hasLoad{ false };   // exports SKSEPlugin_Load
		bool          hasVersion{ false };  // exports a readable SKSEPlugin_Version
		bool          hasQuery{ false };  // exports SKSEPlugin_Query (pre-AE plugins)
		bool          isBridge{ false };  // SKSE-Bridge itself
		std::uint32_t dataVersion{ 0 };
		bool          hasName{ false };
		std::uint32_t versionIndependence{ 0 };
		std::uint32_t versionIndependenceEx{ 0 };
		std::uint32_t compatibleVersions[16]{};
		std::uint32_t xseMinimum{ 0 };
		std::uint32_t timeDateStamp{ 0 };
		// Address Library loader (pe.cpp PeReport::lineage and imports)
		std::string lineage{ "unknown" };  // "A", "B", "commonlib-shared" or "unknown"
		bool        ngImports{ false };     // GetFileVersionInfoW + VerQueryValueW + OpenFileMappingW
		bool        iddbShared{ false };    // "COMMONLIB_IDDB_OFFSETS_" (commonlib-shared / libxse)
		bool        newRel{ false };        // CommonLibSSE-NG REL/IDDB.h loader: reads the 1.7 (format 5) library itself
		bool        oldRel{ false };        // "REL/Relocation.h" in the DLL: a source-layout marker, not proof of the old loader
		bool        ownReader{ false };     // opens versionlib-*.bin itself (pe.cpp reads_library_file); callers clear it when file_loader=0
	};

	// SKSE's own compatibility check for this game (skse64 2.3.1 PluginManager::CheckPluginCompatibility; the
	// "must be recompiled" rule only exists in SKSE 2.3.x, so only for games from 1.7.99 on). The Address Library
	// file check and SKSE's list of known-bad plugin versions are not modelled. skseVersion 0 = unknown (skipped).
	struct SkseCheck
	{
		bool        loads{ false };
		std::string reason;  // SKSE's message when it does not load the plugin
	};
	[[nodiscard]] SkseCheck skse_check(const Facts& f, std::uint32_t game, std::uint32_t skseVersion = 0);

	// The bridge's load decision for a DLL in the Legacy folder (main.cpp plan_for without the [Targets] overrides):
	// the runtime it was built for, and whether the bridge translates its Address Library IDs to this game.
	struct Target
	{
		std::uint32_t target{ 0 };
		bool          translate{ false };
		std::string   why;
	};
	[[nodiscard]] Target target_for(const Facts& f, std::uint32_t game, std::uint32_t legacyRuntime, bool force);

	// For a DLL target_for() leaves untranslated: whether the bridge can give it a translated library file instead ([Translate]
	// file_loader). `target`: the version it was built for. Not when the DLL declares this game.
	[[nodiscard]] Target file_target(const Facts& f, std::uint32_t game, std::uint32_t target);

	enum class Advice
	{
		none,        // not an SKSE plugin, or nothing to say
		ok,          // right where it is
		toLegacy,    // in Data\SKSE\Plugins, should be in Legacy (the bridge can run it, SKSE cannot run it right)
		toPlugins,   // in Legacy, SKSE can load it directly for this game
		unsupported  // neither SKSE nor the bridge can run it on this game
	};

	struct Result
	{
		Advice      advice{ Advice::none };
		bool        strong{ false };  // the move is clearly right (preselected / reported at startup)
		bool        skseLoads{ false };
		bool        nativeOk{ false };  // runs correctly when SKSE loads it directly
		Target      target;
		std::string text;  // one line for the user
	};
	// inLegacy: the DLL sits in the Legacy folder (else in Data\SKSE\Plugins).
	[[nodiscard]] Result place(const Facts& f, std::uint32_t game, std::uint32_t legacyRuntime, bool inLegacy, bool force = false,
		std::uint32_t skseVersion = 0);
	[[nodiscard]] const char* advice_name(Advice a) noexcept;

	// What the plugin's own Address Library loader accepts, from a code analysis of the DLL (src/alprobe.cpp).
	enum class Loader
	{
		unknown,  // not analysed, no CommonLib loader, or not conclusive
		readsV5,  // its format check accepts format 5 (the 1.7 library)
		noV5,     // its format check never accepts format 5: on 1.7 it stops with an Address Library error
	};
	// Applies that analysis to a place() result on 1.7.x where SKSE itself loads the plugin (SKSE's own refusals are
	// already certain). Changes only what place() leaves open: an unclear move to Legacy becomes strong (noV5) or ok
	// (readsV5); in Legacy, an offer to move back is withdrawn (noV5) or made (readsV5, translated plugins).
	void apply_loader(Result& r, Loader l, std::uint32_t game, bool inLegacy);
	// Whether apply_loader can change this result (so a caller can skip the analysis).
	[[nodiscard]] bool loader_matters(const Result& r, std::uint32_t game, bool inLegacy) noexcept;

	// What the game was seen doing with this exact file on this game version when SKSE loaded it directly
	// (src/evidence.h; the caller looks the record up and classifies the message).
	struct Observed
	{
		enum class Kind
		{
			none,     // never seen loaded directly on this game version
			ran,      // loaded by SKSE and the session reached the main menu
			message,  // showed a message box from its own code
		};
		Kind        kind{ Kind::none };
		bool        addressLibraryError{ false };  // message: its Address Library / runtime detection failed, and the
		                                           // library for this game is installed (so the plugin is the cause)
		std::string text;                          // message: caption and text of the box
		std::string date;                          // "2026-12-23"
	};

	// The advice shown to the user. A move is advised only on certain grounds:
	//   - SKSE's own rule refuses the plugin for this game (skse_check) and the bridge can host it;
	//   - the plugin stopped with an Address Library error when SKSE loaded it on this game (Observed), and the bridge can
	//     host it;
	//   - a plugin in Legacy declares this game itself (V5 flag or its version list), or ran directly on it before, and the
	//     bridge does not translate it.
	// Everything place() and apply_loader() only suspect (loader markers, code analysis) is reported as "leave it", with
	// the suspicion as a note. So the result is never a non-strong toLegacy / toPlugins.
	[[nodiscard]] Result decide(const Facts& f, std::uint32_t game, std::uint32_t legacyRuntime, bool inLegacy, bool force, std::uint32_t skseVersion,
		Loader loader, const Observed& seen);
}
