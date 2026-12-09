#include "vfs.h"

#include <cwctype>
#include <map>
#include <set>

namespace mover::vfs
{
	std::wstring lower(std::wstring s)
	{
		for (auto& c : s) {
			c = static_cast<wchar_t>(std::towlower(c));
		}
		return s;
	}

	std::wstring plugins_rel(const std::wstring& file) { return L"SKSE\\Plugins\\" + file; }
	std::wstring legacy_rel(const std::wstring& file) { return L"SKSE\\Plugins\\Legacy\\" + file; }

	bool split_rel(const std::wstring& rel, std::wstring& file, bool& inLegacy)
	{
		const std::wstring l = lower(rel);
		const std::wstring p = L"skse\\plugins\\", lg = L"skse\\plugins\\legacy\\";
		if (l.compare(0, lg.size(), lg) == 0 && l.find(L'\\', lg.size()) == std::wstring::npos && l.size() > lg.size()) {
			file = rel.substr(lg.size());
			inLegacy = true;
			return true;
		}
		if (l.compare(0, p.size(), p) == 0 && l.find(L'\\', p.size()) == std::wstring::npos && l.size() > p.size()) {
			file = rel.substr(p.size());
			inLegacy = false;
			return true;
		}
		return false;
	}

	std::wstring physical(const State& s, const Copy& c) { return s.sources[c.source].root + L"\\" + c.rel; }

	std::wstring parent_of(const std::wstring& path)
	{
		const auto p = path.find_last_of(L"\\/");
		return p == std::wstring::npos ? std::wstring() : path.substr(0, p);
	}

	Exposure exposed(const State& s, const std::wstring& rel)
	{
		Exposure     e;
		const auto   key = lower(rel);
		long long    best = 0;
		bool         tie = false;
		for (std::size_t i = 0; i < s.copies.size(); ++i) {
			const Copy& c = s.copies[i];
			if (lower(c.rel) != key) {
				continue;
			}
			if (c.status == Status::unknown) {
				e.ambiguous = true;
			}
			if (c.status != Status::enabled) {
				continue;
			}
			if (e.winner < 0 || c.priority > best) {
				e.winner = static_cast<int>(i);
				best = c.priority;
				tie = false;
			} else if (c.priority == best) {
				tie = true;
			}
		}
		e.ambiguous = e.ambiguous || tie;
		return e;
	}

	std::vector<std::wstring> loaded_twice(const State& s)
	{
		std::set<std::wstring> names;
		for (const auto& c : s.copies) {
			std::wstring f;
			bool         lg = false;
			if (split_rel(c.rel, f, lg)) {
				names.insert(lower(f));
			}
		}
		std::vector<std::wstring> out;
		for (const auto& n : names) {
			if (exposed(s, plugins_rel(n)).winner >= 0 && exposed(s, legacy_rel(n)).winner >= 0) {
				out.push_back(n);
			}
		}
		return out;
	}

	namespace
	{
		const std::wstring& mod_of(const State& s, int copy) { return s.sources[s.copies[static_cast<std::size_t>(copy)].source].name; }

		// Checks the simulated layout for one plugin file name: `servedRel` must serve copy `expect` (same source as before
		// the move), the other folder must serve nothing, and nothing may be ambiguous.
		void check_after(const State& after, const std::wstring& file, bool expectLegacy, std::size_t expectSource, const std::wstring& expectMod,
			std::vector<std::wstring>& problems)
		{
			const auto served = exposed(after, expectLegacy ? legacy_rel(file) : plugins_rel(file));
			const auto other = exposed(after, expectLegacy ? plugins_rel(file) : legacy_rel(file));
			if (served.ambiguous || other.ambiguous) {
				problems.push_back(file + L": afterwards it cannot be told which copy the game would use. Nothing is moved.");
				return;
			}
			if (other.winner >= 0) {
				problems.push_back(file + L": the copy in " + mod_of(after, other.winner) + L" would then be used from " +
				                   (expectLegacy ? L"SKSE\\Plugins" : L"Legacy") + L" as well, so the plugin would load twice. Nothing is moved.");
			}
			if (served.winner < 0 || after.copies[static_cast<std::size_t>(served.winner)].source != expectSource) {
				problems.push_back(file + L": afterwards the game would use " +
				                   (served.winner < 0 ? std::wstring(L"no copy") : L"the copy in " + mod_of(after, served.winner)) +
				                   L" instead of the one in " + expectMod + L". Change the mod order first. Nothing is moved.");
			}
		}
	}

	Plan plan(const State& s, const std::vector<Request>& requests)
	{
		Plan                       p;
		State                      after = s;
		std::map<std::wstring, int> seen;
		struct Check
		{
			std::wstring file;
			bool         toLegacy;
			std::size_t  source;
			std::wstring mod;
		};
		std::vector<Check> checks;
		for (const auto& r : requests) {
			const std::wstring key = lower(r.file);
			if (seen.count(key)) {
				p.problems.push_back(r.file + L": ticked twice. Nothing is moved.");
				continue;
			}
			seen[key] = 1;
			const std::wstring from = r.toLegacy ? plugins_rel(r.file) : legacy_rel(r.file);
			const std::wstring to = r.toLegacy ? legacy_rel(r.file) : plugins_rel(r.file);
			const auto         ex = exposed(s, from), exTo = exposed(s, to);
			if (ex.ambiguous || exTo.ambiguous) {
				p.problems.push_back(r.file + L": it cannot be told which copy the game uses (a mod folder the profile does not list, or "
				                              L"copies the mod manager may deploy differently). Nothing is moved.");
				continue;
			}
			if (ex.winner < 0) {
				p.problems.push_back(r.file + L": no copy of it is used by the game in " + (r.toLegacy ? L"SKSE\\Plugins" : L"Legacy") +
				                     L". Nothing is moved.");
				continue;
			}
			const Copy& w = s.copies[static_cast<std::size_t>(ex.winner)];
			int          others = 0;
			std::wstring otherNames;
			for (std::size_t i = 0; i < s.copies.size(); ++i) {
				const Copy& c = s.copies[i];
				if (lower(c.rel) != lower(from) || c.status != Status::enabled) {
					continue;
				}
				// the destination must be free in that mod
				for (const auto& d : s.copies) {
					if (d.source == c.source && lower(d.rel) == lower(to)) {
						p.problems.push_back(r.file + L": " + s.sources[c.source].name + L" already has " + to + L". Nothing is moved.");
					}
				}
				p.moves.push_back({ physical(s, c), s.sources[c.source].root + L"\\" + to });
				after.copies[i].rel = to;
				if (i != static_cast<std::size_t>(ex.winner)) {
					++others;
					otherNames += (otherNames.empty() ? L"" : L", ") + s.sources[c.source].name;
				}
			}
			if (others) {
				p.notes.push_back(r.file + L": " + std::to_wstring(others) + L" overridden cop" + (others == 1 ? L"y" : L"ies") + L" (" +
				                  otherNames + L") move along, so an older copy cannot take its place.");
			}
			checks.push_back({ r.file, r.toLegacy, w.source, s.sources[w.source].name });
		}
		for (const auto& c : checks) {
			check_after(after, c.file, c.toLegacy, c.source, c.mod, p.problems);
		}
		p.ok = p.problems.empty() && !p.moves.empty();
		if (!p.ok) {
			p.moves.clear();
		}
		return p;
	}

	Plan plan_undo(const State& s, const std::vector<PhysMove>& batch)
	{
		Plan  p;
		State after = s;
		struct Check
		{
			std::wstring file;
			bool         toLegacy;
			std::size_t  source;
		};
		std::vector<Check> checks;
		for (auto it = batch.rbegin(); it != batch.rend(); ++it) {
			// it->to is where the file is now; it goes back to it->from
			int idx = -1;
			for (std::size_t i = 0; i < s.copies.size(); ++i) {
				if (lower(physical(s, s.copies[i])) == lower(it->to)) {
					idx = static_cast<int>(i);
				}
			}
			if (idx < 0) {
				p.problems.push_back(it->to + L": not found in the scanned setup. Scan the setup this change was made in, then undo. Nothing is moved.");
				continue;
			}
			const Copy&        c = s.copies[static_cast<std::size_t>(idx)];
			const std::wstring root = s.sources[c.source].root + L"\\";
			std::wstring       backRel, file, file2;
			bool               lg = false, lg2 = false;
			if (lower(it->from).compare(0, lower(root).size(), lower(root)) == 0) {
				backRel = it->from.substr(root.size());
			}
			if (backRel.empty() || !split_rel(backRel, file, lg) || !split_rel(c.rel, file2, lg2) || lower(file) != lower(file2) || lg == lg2) {
				p.problems.push_back(it->from + L": not a move between SKSE\\Plugins and Legacy of the same mod. Nothing is moved.");
				continue;
			}
			for (const auto& d : s.copies) {
				if (d.source == c.source && lower(d.rel) == lower(backRel)) {
					p.problems.push_back(it->from + L": a file is already there. Nothing is moved.");
				}
			}
			p.moves.push_back({ it->to, it->from });
			after.copies[static_cast<std::size_t>(idx)].rel = backRel;
			checks.push_back({ file, lg, c.source });
		}
		for (const auto& c : checks) {
			const auto a = exposed(after, plugins_rel(c.file)), b = exposed(after, legacy_rel(c.file));
			if (a.ambiguous || b.ambiguous) {
				p.problems.push_back(c.file + L": afterwards it cannot be told which copy the game would use. Nothing is moved.");
			} else if (a.winner >= 0 && b.winner >= 0) {
				p.problems.push_back(c.file + L": afterwards it would be used from both SKSE\\Plugins (" + mod_of(after, a.winner) + L") and Legacy (" +
				                     mod_of(after, b.winner) + L"), so it would load twice. Nothing is moved.");
			}
		}
		p.ok = p.problems.empty() && !p.moves.empty();
		if (!p.ok) {
			p.moves.clear();
		}
		return p;
	}

	ExecResult execute(const std::vector<PhysMove>& moves, FileOps& ops)
	{
		ExecResult             r;
		std::set<std::wstring> dests;
		for (const auto& m : moves) {
			if (!ops.exists(m.from)) {
				r.error = m.from + L" is missing. Nothing was moved.";
				return r;
			}
			if (ops.exists(m.to) || !dests.insert(lower(m.to)).second) {
				r.error = m.to + L" already exists. Nothing was moved.";
				return r;
			}
		}
		std::vector<PhysMove> done;
		for (const auto& m : moves) {
			std::wstring err;
			if (!ops.ensure_dir(parent_of(m.to)) || !ops.move(m.from, m.to, err)) {
				r.error = L"Moving " + m.from + L" failed" + (err.empty() ? L"" : L" (" + err + L")") + L".";
				for (auto it = done.rbegin(); it != done.rend(); ++it) {
					std::wstring e2;
					if (ops.move(it->to, it->from, e2)) {
						r.rolledBack.push_back(*it);
					} else {
						r.applied.push_back(*it);
						r.error += L" Could not move " + it->to + L" back" + (e2.empty() ? L"" : L" (" + e2 + L")") + L".";
					}
				}
				for (const auto& b : r.rolledBack) {
					ops.remove_dir_if_empty(parent_of(b.to));
				}
				return r;
			}
			done.push_back(m);
		}
		for (const auto& m : moves) {
			ops.remove_dir_if_empty(parent_of(m.from));
		}
		r.ok = true;
		r.applied = moves;
		return r;
	}

	std::vector<PhysMove> reverse_of(const std::vector<PhysMove>& batch)
	{
		std::vector<PhysMove> out;
		for (auto it = batch.rbegin(); it != batch.rend(); ++it) {
			out.push_back({ it->to, it->from });
		}
		return out;
	}

	std::vector<PhysMove> still_applied(const std::vector<PhysMove>& batch, const ExecResult& undo)
	{
		if (undo.ok) {
			return {};
		}
		// undo.applied holds reversals that stayed in effect: those batch moves are undone; every other one is still applied
		std::vector<PhysMove> out;
		for (const auto& m : batch) {
			bool reverted = false;
			for (const auto& u : undo.applied) {
				reverted |= lower(u.from) == lower(m.to) && lower(u.to) == lower(m.from);
			}
			if (!reverted) {
				out.push_back(m);
			}
		}
		return out;
	}
}
