// Which physical copy of each plugin DLL the game sees, and safe moves between SKSE\Plugins and SKSE\Plugins\Legacy.
// Pure logic (no Windows headers): the Mover fills a State from MO2 / Vortex / the game folder, and gives a FileOps that
// touches the disk; tests/ use a fake one. Rules:
//   - A path (e.g. SKSE\Plugins\X.dll) is served by the enabled copy with the highest priority. A copy whose state is
//     unknown (a mod folder MO2's profile does not list, a Vortex copy that is not the deployed one) makes the path
//     ambiguous: nothing is moved for it.
//   - A move takes every enabled copy of the path, so no lower-priority copy is left to take over, and is accepted only
//     if, simulated, the same physical file ends up served at the new path, nothing is served at the old one, and the
//     plugin is not served from both SKSE\Plugins and Legacy (SKSE and SKSE-Bridge would both load it).
//   - Moves run as one group: on any failure the done ones are moved back; moves that cannot be moved back stay recorded.
#pragma once

#include <string>
#include <vector>

namespace mover::vfs
{
	enum class Status
	{
		enabled,   // seen by the game unless a higher-priority copy wins
		disabled,  // not seen by the game
		unknown    // cannot tell: the path is ambiguous
	};

	struct Source
	{
		std::wstring name;  // mod name as shown
		std::wstring root;  // physical folder holding SKSE\Plugins (no trailing separator)
	};

	struct Copy
	{
		std::size_t  source{ 0 };
		std::wstring rel;  // SKSE\Plugins\X.dll or SKSE\Plugins\Legacy\X.dll (case as on disk)
		Status       status{ Status::enabled };
		long long    priority{ 0 };  // higher wins
	};

	struct State
	{
		std::vector<Source> sources;
		std::vector<Copy>   copies;
	};

	std::wstring lower(std::wstring s);
	std::wstring plugins_rel(const std::wstring& file);  // SKSE\Plugins\<file>
	std::wstring legacy_rel(const std::wstring& file);   // SKSE\Plugins\Legacy\<file>
	// The file name of a rel path in one of the two folders, and whether it is the Legacy one; false for other paths.
	bool split_rel(const std::wstring& rel, std::wstring& file, bool& inLegacy);
	std::wstring physical(const State& s, const Copy& c);

	struct Exposure
	{
		int  winner{ -1 };        // copy index, -1 = nothing served
		bool ambiguous{ false };  // an unknown copy, or two enabled copies with the same priority
	};
	Exposure exposed(const State& s, const std::wstring& rel);

	// Plugin file names served from both SKSE\Plugins and Legacy (loaded twice: by SKSE and by SKSE-Bridge).
	std::vector<std::wstring> loaded_twice(const State& s);

	struct PhysMove
	{
		std::wstring from, to;
	};

	struct Request
	{
		std::wstring file;      // plugin file name, e.g. X.dll
		bool         toLegacy;  // true: SKSE\Plugins -> Legacy; false: Legacy -> SKSE\Plugins
	};

	struct Plan
	{
		bool                      ok{ false };
		std::vector<PhysMove>     moves;
		std::vector<std::wstring> problems;  // any problem: nothing may be moved
		std::vector<std::wstring> notes;     // shown with the confirmation
	};
	Plan plan(const State& s, const std::vector<Request>& requests);
	// Moving a recorded batch back: maps the physical paths to copies of `s`, simulates and checks as above.
	Plan plan_undo(const State& s, const std::vector<PhysMove>& batch);

	struct FileOps
	{
		virtual ~FileOps() = default;
		virtual bool exists(const std::wstring& path) = 0;
		virtual bool ensure_dir(const std::wstring& dir) = 0;
		virtual bool move(const std::wstring& from, const std::wstring& to, std::wstring& err) = 0;
		virtual void remove_dir_if_empty(const std::wstring& dir) = 0;
	};

	struct ExecResult
	{
		bool                  ok{ false };
		std::wstring          error;
		std::vector<PhysMove> applied;         // moves in effect afterwards (all on success; those that could not be moved back on failure)
		std::vector<PhysMove> rolledBack;      // moves that were done and then reversed
	};
	// All or nothing: checks every source exists and no destination does, then moves; on a failure moves the done ones back.
	ExecResult execute(const std::vector<PhysMove>& moves, FileOps& ops);

	// After moving `batch` back with execute(reverse_of(batch)): the moves of `batch` that are still in effect.
	std::vector<PhysMove> reverse_of(const std::vector<PhysMove>& batch);
	std::vector<PhysMove> still_applied(const std::vector<PhysMove>& batch, const ExecResult& undo);

	std::wstring parent_of(const std::wstring& path);
}
