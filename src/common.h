// SKSE-Bridge legacy plugin host - shared declarations.
// No CommonLib dependency. Win32 + C++20 only.
#pragma once

#ifndef _WIN32_WINNT
#	define _WIN32_WINNT 0x0A00  // GetCurrentThreadStackLimits
#endif
#ifndef WIN32_LEAN_AND_MEAN
#	define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#	define NOMINMAX
#endif
#include <windows.h>

#include "evidence.h"
#include "placement.h"

#include <algorithm>
#include <cstdarg>
#include <cstddef>
#include <cwchar>
#include <iterator>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace bridge
{
	// ---- SKSE ABI (layouts transcribed from CommonLibSSE-NG 539d4ce, MIT:
	//      include/SKSE/Impl/Stubs.h:19-36, include/SKSE/Interfaces.h:360-445) ----
	struct SKSEInterface
	{
		std::uint32_t skseVersion;
		std::uint32_t runtimeVersion;
		std::uint32_t editorVersion;
		std::uint32_t isEditor;
		void* (*QueryInterface)(std::uint32_t);
		std::uint32_t (*GetPluginHandle)();
		std::uint32_t (*GetReleaseIndex)();
		const void* (*GetPluginInfo)(const char*);
	};

	struct PluginVersionData
	{
		enum : std::uint32_t
		{
			kVersion = 1,
			kVersionIndependent_AddressLibraryPostAE = 1u << 0,
			kVersionIndependent_Signatures = 1u << 1,
			kVersionIndependent_StructsPost629 = 1u << 2,
			kVersionIndependentEx_NoStructUse = 1u << 0,
			// Name is ours. skse64_1_7_104.dll (2.3.1) PluginManager check, RVA 0x810A9-0x810DE [Verified by disassembly]:
			// a plugin with kVersionIndependent_AddressLibraryPostAE but without this bit is rejected with
			// "must be recompiled for new address library" when its PE TimeDateStamp lies in
			// [0x1F008600, 0x68338EFF] (1986-06-26 .. 2025-05-25 UTC). Set = "built for the 1.7.x Address Library".
			kVersionIndependentEx_AddressLibraryV5 = 1u << 1,
		};

		std::uint32_t dataVersion;
		std::uint32_t pluginVersion;
		char          pluginName[256];
		char          author[256];
		char          supportEmail[252];
		std::uint32_t versionIndependenceEx;
		std::uint32_t versionIndependence;
		std::uint32_t compatibleVersions[16];
		std::uint32_t xseMinimum;
	};
	static_assert(sizeof(PluginVersionData) == 0x350);
	static_assert(offsetof(PluginVersionData, versionIndependenceEx) == 0x304);
	static_assert(offsetof(PluginVersionData, compatibleVersions) == 0x30C);

	struct Version
	{
		std::uint16_t v[4]{};

		// Same packing as REL::Version::pack (NG 539d4ce include/REL/Version.h:70-77).
		[[nodiscard]] constexpr std::uint32_t pack() const noexcept
		{
			return (std::uint32_t(v[0] & 0x0FF) << 24) | (std::uint32_t(v[1] & 0x0FF) << 16) |
			       (std::uint32_t(v[2] & 0xFFF) << 4) | std::uint32_t(v[3] & 0x00F);
		}
		[[nodiscard]] bool operator==(const Version& o) const noexcept { return std::memcmp(v, o.v, sizeof(v)) == 0; }
		[[nodiscard]] bool at_least(std::uint16_t a, std::uint16_t b, std::uint16_t cc) const noexcept
		{
			return !less(Version{ { a, b, cc, 0 } });
		}
		[[nodiscard]] bool less(const Version& o) const noexcept
		{
			for (int i = 0; i < 4; ++i) {
				if (v[i] != o.v[i]) {
					return v[i] < o.v[i];
				}
			}
			return false;
		}
		[[nodiscard]] std::wstring wstr(wchar_t sep) const;
		[[nodiscard]] std::string  str(char sep) const;
		static bool                parse(std::wstring_view text, Version& out);
		static Version             unpack(std::uint32_t packed);
	};

	// ---- util.cpp ----
	void         log_open();
	std::wstring log_dir();  // SKSE log folder, with trailing backslash
	void         logf(const char* fmt, ...);
	std::string  narrow(std::wstring_view w);
	std::wstring widen(std::string_view s);
	std::wstring exe_path();
	std::wstring game_dir();  // directory of the game exe, with trailing backslash
	bool         exe_product_version(Version& out);
	bool         read_file(const std::wstring& path, std::vector<std::uint8_t>& out, std::string& err);
	bool         file_exists(const std::wstring& path);
	std::wstring base_name(std::wstring_view path);
	bool         iequals(std::wstring_view a, std::wstring_view b);
	// Committed read/write memory just above SkyrimSE.exe, so `address - exe base` fits the ID tables' offsets.
	std::uint8_t* alloc_near_exe(std::size_t bytes);

	// ---- placecheck.cpp : plugins in the wrong folder for the running game, checked at startup ----
	struct PlacementCheck
	{
		std::wstring  ini;            // LegacyHost.ini ([Placement] check_on_startup)
		std::wstring  legacyDir;      // with trailing backslash
		Version       game{};
		Version       legacyRuntime{};
		bool          force{ false };
		bool          fileLoader{ true };  // [Translate] file_loader
		std::uint32_t skseVersion{ 0 };
		const char*   phase{ "" };
	};
	// Returns when the game goes on. Ends the game process when the user chooses to fix the folders with the Mover.
	void placement_check(const PlacementCheck& p);

	// ---- pe.cpp : read-only inspection of a DLL file on disk ----
	struct PeImport
	{
		std::string              dll;
		std::vector<std::string> names;
	};

	struct PeReport
	{
		bool                     ok{ false };
		std::string              error;
		std::uint64_t            fileSize{ 0 };
		std::string              sha256;
		bool                     x64{ false };
		std::uint32_t            timeDateStamp{ 0 };
		bool                     hasPdb{ false };
		std::string              pdbGuid;
		std::uint32_t            pdbAge{ 0 };
		std::string              pdbPath;
		std::vector<std::string> exports;
		std::vector<PeImport>    imports;
		bool                     hasLoad{ false };
		bool                     hasVersionData{ false };
		PluginVersionData        versionData{};
		bool                     strOffsetsMap{ false };  // "CommonLibSSEOffsets"
		bool                     strVersionlib{ false };  // "versionlib-"
		bool                     strVersionSE{ false };   // "Plugins/version-"
		bool                     strSkseRuntime{ false }; // "SKSE_RUNTIME"
		bool                     strIddbShared{ false };  // "COMMONLIB_IDDB_OFFSETS_" (commonlib-shared / libxse)
		// CommonLibSSE-NG with the REL/IDDB.h loader (REL::report_unsupported_format), which reads the 1.7 (format 5)
		// Address Library.
		bool strNewRel{ false };
		// "REL/Relocation.h": the source file name std::source_location embeds for loader errors in older NG, Ryan's
		// CommonLibSSE and forks. Not proof of the old loader: MCM Helper 1.6.3 (a V5 build for 1.7) still has it. Logged, and
		// it makes the loader "unknown" when it occurs together with strNewRel.
		bool strOldRel{ false };

		[[nodiscard]] bool        imports_fn(std::string_view fn) const;
		[[nodiscard]] const char* lineage() const;  // "A", "B" or "unknown"
	};

	PeReport inspect_pe(const std::wstring& path);
	// Opens versionlib-*.bin itself and asks for no CommonLib mapping: can be given a translated file ([Translate] file_loader).
	bool reads_library_file(const PeReport& r);
	// The facts placement.h decides on, from a report. `file` is the DLL's file name (SKSE-Bridge.dll is recognised).
	placement::Facts facts_of(const PeReport& r, std::wstring_view file);
	// IDs from `candidates` that the DLL file's code loads as a 32-bit immediate in the shapes CommonLib emits for an
	// Address Library ID (mov r32, imm32 / mov dword [rsp+x], imm32). Static and approximate: an unrelated constant
	// with the same value also matches (measured on a non-Skyrim DLL: about one chance match per MB of code).
	std::vector<std::uint64_t> code_id_immediates(const std::wstring& path, const std::vector<std::uint64_t>& candidates);
	void     log_report(const PeReport& r);

	// ---- idtable.cpp : Address Library readers and the private table ----
	struct IdEntry
	{
		std::uint64_t id;
		std::uint64_t offset;
	};
	static_assert(sizeof(IdEntry) == 16);

	struct AlHeader
	{
		std::int32_t format{ 0 };
		Version      version{};
		std::int32_t pointerSize{ 0 };
		std::int32_t dataFormat{ 0 };  // format 5 only
		std::int32_t count{ 0 };
		std::size_t  dataOffset{ 0 };
	};

	bool read_al_header(const std::wstring& path, AlHeader& hdr, std::string& err);
	bool load_al(const std::wstring& path, AlHeader& hdr, std::vector<IdEntry>& out, std::string& err);

	// compat/<plugin>.ids : "legacyID = newID" lines. Returns false if the file does not exist.
	bool read_overlay(const std::wstring& path, std::vector<std::pair<std::uint64_t, std::uint64_t>>& rules);

	// Offset given to a legacy ID that the installed Address Library does not contain.
	// base + this is a non-canonical address: any read, write or call faults at once, and the
	// faulting address minus the image base shows the ID. Never a silently wrong function.
	constexpr std::uint64_t kMissingOffset = 0x0BAD000000000000ull;

	struct TableStats
	{
		std::size_t rows{ 0 };
		std::size_t translated{ 0 };
		std::size_t overlaid{ 0 };
		std::size_t missing{ 0 };
	};

	// One row per ID of the legacy (1.6.1170) library, in the same sorted order, so the row count
	// matches the address_count the legacy plugin read from that file's header.
	// Offsets come from the installed library; overlay rules may redirect individual IDs.
	std::vector<IdEntry> build_legacy_table(const std::vector<IdEntry>& legacy, const std::vector<IdEntry>& current,
		const std::vector<std::pair<std::uint64_t, std::uint64_t>>& rules, TableStats& stats);

	HANDLE make_mapping(const std::vector<IdEntry>& table);

	using RemapRules = std::vector<std::pair<std::uint64_t, std::uint64_t>>;

	// Functions a game update renumbered (old ID absent afterwards, same function under a new ID), from
	// CommonLibSSE-NG AE_CHECK call sites. Applied forward (plugin built before the update, game after it) or
	// inverted (plugin built after, game before). Empty when the update lies outside [plugin, game].
	RemapRules known_remaps(const Version& plugin, const Version& game);

	// Pairs found by matching the code of the 1.6.1170 and 1.7.104 executables (tools/idmatch, src/remaps_matched.inc), same
	// direction rule, 1.7.99 boundary only. Not verified one by one: [Translate] matched_remaps=0 switches them off.
	RemapRules matched_remaps(const Version& plugin, const Version& game);

	// Renumbered IDs inferred from two Address Libraries: for an ID of `plugin` that `game` lacks, its game offset
	// is predicted from the nearest ID both contain; if an ID that only `game` has sits exactly there, it is taken
	// as the same function. Off by default ([Translate] infer_renumbered): it reproduces all four NG-verified
	// 1.7.99 renumberings, but on 1.6.1170 -> 1.7.104 only 64.6% of 4,176 code-checkable inferred pairs start with the same
	// code (99.1% for unchanged IDs) and 14.5% look unrelated. A wrong remap calls the wrong function; a missing ID faults
	// visibly. [Measured 2026-11-19 against both real executables]
	RemapRules infer_remaps(const std::vector<IdEntry>& plugin, const std::vector<IdEntry>& game);

	// ---- verify.cpp : checks resolved offsets against the running SkyrimSE.exe image ----
	void verify_table(const std::vector<IdEntry>& table);
	// compat/<plugin>.check : IDs the plugin uses (any text; every number is taken as an ID).
	void check_ids(const std::wstring& path, const std::vector<IdEntry>& legacy, const std::vector<IdEntry>& table);
	[[nodiscard]] std::uintptr_t exe_base();
	[[nodiscard]] std::uint32_t  exe_size();
	[[nodiscard]] bool           exe_rva_exec(std::uint64_t rva);
	[[nodiscard]] bool           exe_rva_func_start(std::uint64_t rva);  // a .pdata BeginAddress
	// The .pdata function that contains rva: its BeginAddress and the size of its region, i.e. up to the next
	// function's BeginAddress (padding included). False for code with no unwind data (leaf functions, padding).
	[[nodiscard]] bool           exe_func_region(std::uint64_t rva, std::uint64_t& begin, std::uint64_t& regionSize);
	// Bytes from rva to the end of the executable section that contains it (0 if rva is not in one).
	[[nodiscard]] std::uint64_t  exe_rva_exec_left(std::uint64_t rva);

	// ---- rtti.cpp : read-only RTTI scan of a loaded legacy module ----
	// Reports plugin classes that derive from game interfaces whose vtable changed in 1.7.99.
	// Returns the number of affected classes.
	// direction: +1 plugin built before 1.7.99 on a game from 1.7.99 on; -1 the reverse; 0 neither (nothing to report).
	int scan_rtti(HMODULE mod, const std::string& name, int direction);
	inline int vtable_direction(const Version& plugin, const Version& game)
	{
		const bool p = plugin.at_least(1, 7, 99), g = game.at_least(1, 7, 99);
		return p == g ? 0 : (g ? 1 : -1);
	}

	struct VtableChange;  // vtchange.h
	struct GameVtableInfo
	{
		const VtableChange* change{ nullptr };  // set when `changed`
		std::string cls;               // class owning the vtable, from SkyrimSE.exe RTTI
		bool        changed{ false };  // this vtable's subobject is, or derives from, an interface that gained slots in 1.7.99
		std::string base;              // that interface
		unsigned    insertAt{ 0 };
		unsigned    added{ 0 };
		bool        exactInsert{ true };            // false: insertion point unknown, every slot treated as moved
		std::uint32_t subobject{ 0 };               // offset of this vtable's subobject in the class (RTTI COL offset)
		bool        otherSubobjectChanged{ false };  // unchanged here, but another vtable of the class changed
	};
	// False if `vtable` is not preceded by a valid RTTI locator in SkyrimSE.exe.
	bool rtti_exe_vtable(std::uintptr_t vtable, GameVtableInfo& out);
	// Base-subobject offsets of a game class from SkyrimSE.exe RTTI ("PlayerCharacter@@"); false if not found.
	bool rtti_exe_class_bases(const char* exeName, std::vector<std::uint64_t>& out);

	// ---- faultlog.cpp : first-chance exception attribution (log only, never handles) ----
	void fault_log_install(const std::vector<IdEntry>& installed);
	void fault_log_add_module(HMODULE mod, const std::string& name);

	// ---- skseproxy.cpp : SKSE interfaces handed to hosted plugins ----
	// Messaging fan-out (every hosted plugin gets every message) and co-save collision warnings.
	void skse_proxy_init(const SKSEInterface* real, bool messagingFanout, bool cosaveMultiplex);
	void skse_proxy_add_module(HMODULE mod, const std::string& name);
	void* (*skse_proxy_query())(std::uint32_t);  // QueryInterface for hosted plugins; null before init
	// Hosted plugin names (from SKSEPlugin_Version), declared before any is loaded.
	void skse_proxy_loading(const std::string& file);  // "" when SKSEPlugin_Load returned
	void skse_proxy_declare(const std::string& file, const std::string& pluginName, std::uint32_t version);
	const void* (*skse_proxy_plugin_info())(const char*);  // GetPluginInfo for hosted plugins
	bool skse_proxy_hosts(HMODULE mod);  // a module the bridge loaded from the Legacy folder

	// ---- observe.cpp : what directly loaded plugins do on this game (evidence.h), for the placement advice ----
	void observe_install(const std::wstring& legacyDir, const Version& game);  // SKSEPlugin_Preload / Load, main thread
	void observe_ran();                                                         // at kDataLoaded
	std::vector<evidence::Record> observe_read();                               // the records kept so far

	// ---- interpose.cpp : per-module import-table interposer ----
	struct InterposeConfig
	{
		bool    spoofVersion{ true };
		Version spoof{};
		HANDLE  mapping{ nullptr };  // private table, may be null
		std::size_t mappingBytes{ 0 };
		bool    patchAudit{ false };  // watch VirtualProtect calls on SkyrimSE.exe (patchaudit.cpp)
		bool    idTable{ false };     // answer CommonLibSSEOffsets-v2-* with `mapping` (legacy NG lineage, translated)
		HANDLE  sharedMapping{ nullptr };  // answer for commonlib-shared's COMMONLIB_IDDB_OFFSETS_* (OpenFileMappingA)
		std::size_t sharedBytes{ 0 };
		std::wstring realPath;         // the DLL's actual path (Legacy\<file>)
		std::wstring presentPath;      // path GetModuleFileName reports for it; empty = real path
		// For a plugin that reads the Address Library file itself (libfile.h): when it opens `libName`
		// ("versionlib-1-6-1170-0.bin", any folder), it is given `libFile`, the translated table written as a file.
		std::wstring libFile;
		std::string  libName;
		int          deriveDirection{ 0 };  // vtable_direction when the plugin's own classes are to be adapted (vtderive.h), else 0
	};

	struct InterposeResult
	{
		int getFileVersionInfoW{ 0 };
		int verQueryValueW{ 0 };
		int getFileVersionInfoA{ 0 };
		int verQueryValueA{ 0 };
		int openFileMappingW{ 0 };
		int createFileMappingW{ 0 };
		int virtualProtect{ 0 };
		int modulePath{ 0 };
		int libOpen{ 0 };  // file-open imports watched for libFile
		int openFileMappingA{ 0 };  // GetModuleFileName + path-taking functions that map the presented path back
	};

	InterposeResult install_interposer(HMODULE legacy, const std::wstring& name, const InterposeConfig& cfg);
	bool            imports_bound(HMODULE mod);
	int             patch_import(HMODULE mod, const char* fn, void* hook);  // every import of `fn` by name; returns slots patched
	unsigned        interpose_lib_opens(const std::string& module);  // times the module was handed its libFile

	// ---- patchaudit.cpp : what hosted plugins write into SkyrimSE.exe, and the patch guard ----
	// legacy/current: Address Libraries sorted by ID. guard: refuse writes judged to land on the wrong code.
	void patch_audit_init(const std::vector<IdEntry>& current, bool guard);
	// The Address Library the module was built against (sorted by ID) and the vtable direction (see vtable_direction).
	void patch_audit_target(const std::string& module, const Version& target, const std::vector<IdEntry>& plugin, int direction);
	// Called from the VirtualProtect interposer. Returns false if the call must be refused.
	bool patch_audit_protect(const std::string& module, void* addr, std::size_t size, DWORD newProtect);
	void patch_audit_after(void* addr, DWORD newProtect, BOOL ok);
	// compat\<plugin>.patches: "allow <ID>+0x<offset>" lines; such writes are never blocked.
	void patch_audit_allow(const std::string& module, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& sites);
	// Hook-site map (sitemap.h): 5-byte hooks at calls that moved inside a changed function are written where the call is now.
	// Used only when `game` is the build the table maps to and the plugin targets the build it maps from.
	void patch_audit_sites(const Version& game, bool enabled);
	void patch_audit_settle();  // call when no hosted plugin is inside a handler: writes the hooks queued for their new place
	void patch_audit_flush(const char* when, const std::string& onlyModule = {});  // logs writes whose protection was never restored, and a summary

	// ---- vtadapt.cpp : vtables that gained slots in 1.7.99, answered in the plugin's layout ----
	// For a plugin on the other side of 1.7.99: points the IDs of changed vtables the plugin references at a
	// bridge-owned copy laid out as the plugin expects. Returns the number of IDs redirected.
	// ---- vtderive_win.cpp : plugin classes that derive from an interface that gained slots (vtderive.h) ----
	// Gives such classes a vtable in this game's layout. Call before the module's initializers run. Returns classes adapted.
	int  vt_derive_apply(HMODULE mod, const std::string& module, int direction);
	bool vt_derive_settled(const std::string& module, const std::string& cls, const VtableChange& ch);  // adapted, or found not to need it
	int  vt_adapt_table(std::vector<IdEntry>& table, int direction, const std::wstring& pluginPath, const std::string& module);
	void vt_adapt_protect(const std::string& module, const void* addr, std::size_t size);  // after a hosted plugin's VirtualProtect
	void vt_adapt_refresh();                 // before messages reach hosted plugins: copy slots they have not written from the game
	void vt_adapt_sync_all(const char* when);  // catch writes not followed by a VirtualProtect, and report

	// ---- defobj_win.cpp : the default object table in the plugin's layout (defobj.h) ----
	constexpr std::uint64_t kDefaultObjectsId = 13894;  // BGSDefaultObjectManager::GetSingleton in every 1.6 / 1.7 library
	// What that ID is to be for a plugin built for `plugin`; 0 = leave it (same table, or not possible).
	std::uint64_t default_objects_offset(const Version& plugin, const Version& game, const std::vector<IdEntry>& gameLib);
	void          default_objects_sync();  // around SKSE messages: copies in use take over the game's changes, and the reverse

	// ---- vmshadow.cpp : EXPERIMENTAL shadow objects (layout translation for classes that grew in 1.7.99) ----
	enum ShadowClass : int
	{
		kShadowSkyrimVM = 0,
		kShadowPlayer = 1,
		kShadowInputQueue = 2,
		kShadowClassCount = 3
	};
	struct VmScan
	{
		unsigned                   idRefs{ 0 };   // immediates 400475 (SkyrimVM singleton ID) in code, plus VariantID tables
		unsigned                   idTables{ 0 }; // ... of which VariantID tables { 514315, 400475 } in read-only data
		unsigned                   votes16{ 0 };  // ... followed by mov r64,[r64+0x200]
		unsigned                   votes17{ 0 };  // ... followed by mov r64,[r64+0x210]
		int                        layout{ 0 };   // 16, 17 or 0 (no evidence)
		std::vector<std::uint32_t> sites;         // RVAs of those reads
		unsigned                   playerRefs{ 0 };            // immediates 403521 (PlayerCharacter singleton ID)
		std::vector<std::string>   playerSinks;                // sinks for player event sources that moved in 1.7.99
		unsigned                   defaultObjectRefs{ 0 };     // immediates 13894 (BGSDefaultObjectManager::GetSingleton)
		unsigned                   inputQueueRefs{ 0 };        // immediates 407374 (BSInputEventQueue singleton ID), plus VariantID tables
	};
	VmScan        scan_vm_layout(const std::wstring& path);
	bool          shadow_init(ShadowClass cls, const Version& game, const std::vector<IdEntry>& gameLib);
	std::uint64_t shadow_global_offset(ShadowClass cls);  // what the plugin's table gives for the class ID
	std::uint64_t shadow_id(ShadowClass cls);
	const char*   shadow_name(ShadowClass cls);
	void          shadow_add_module(HMODULE mod, const std::string& name, bool layout17, unsigned classes);
	void          vm_shadow_report(const char* when, bool onlyIfChanged = false);
	void          vm_session_reached_game();  // main.cpp: clears the crash marker

	// ---- earlyload.cpp : patch a legacy module before its DllMain / static initializers run ----
	struct EarlyResult
	{
		bool            available{ false };  // loader notifications could be registered
		bool            sawModule{ false };   // notification arrived for the module
		bool            bound{ false };       // its imports were already bound at that point
		bool            patched{ false };     // interposer installed from the notification
		InterposeResult r;
	};
	// Arm before LoadLibraryW, disarm right after it returns.
	void        early_arm(const std::wstring& path, const std::wstring& name, const InterposeConfig& cfg, bool translate, bool faultLog);
	EarlyResult early_disarm();
}
