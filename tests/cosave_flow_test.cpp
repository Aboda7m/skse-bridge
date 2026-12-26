// Co-save data across game sessions: the real src/skseproxy.cpp on a model of SKSE 2.3.1's save and load code
// (skse64/Serialization.cpp HandleSaveGlobalData / HandleLoadGlobalData, Hooks_SaveLoad.cpp). Each session is a new
// process, as in the game: the test starts itself with "--session <dir> <setup> <step>...".
//   setup: A and B are plugins with a co-save; h = hosted by the bridge, n = loaded by SKSE itself, - = not installed;
//          then x = SKSE's CreateFileA import cannot be patched, r = its ReadFile import cannot
//   steps: a=<text> sets A's data, b=<text> B's, save, load (name as is), loadess (name with ".ess")
#include "../src/common.h"

#include <cstdlib>
#include <fstream>
#include <sstream>

using Bytes = std::vector<std::uint8_t>;
using Open = HANDLE (*)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);

namespace
{
	Open g_open = &CreateFileA;  // SKSE's import slot
	bool g_patchable = true;
	using Read = BOOL (*)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
	Read g_read = &ReadFile;
	bool g_readPatchable = true;

	Bytes slurp(const std::string& path)
	{
		std::ifstream f(path, std::ios::binary);
		return Bytes(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
	}
}

// What skseproxy.cpp uses from the rest of the bridge.
namespace bridge
{
	void logf(const char* fmt, ...)
	{
		va_list a;
		va_start(a, fmt);
		if (std::getenv("SKB_TEST_LOG")) {
			std::vfprintf(stderr, fmt, a);
			std::fputc('\n', stderr);
		}
		va_end(a);
	}
	std::wstring log_dir() { return L"C:\\My Games\\Game\\SKSE\\"; }
	std::string  narrow(std::wstring_view w) { return std::string(w.begin(), w.end()); }
	bool         read_file(const std::wstring& p, Bytes& out, std::string&)
	{
		out = slurp(shim_path(p.c_str()));
		return !out.empty();
	}
	int patch_import(HMODULE, const char* fn, void* hook)
	{
		if (std::strcmp(fn, "ReadFile") == 0) {
			g_read = g_readPatchable ? reinterpret_cast<Read>(hook) : g_read;
			return g_readPatchable;
		}
		if (g_patchable) {
			g_open = reinterpret_cast<Open>(hook);
		}
		return g_patchable;
	}
	void default_objects_sync() {}
	void vt_adapt_refresh() {}
	void vt_adapt_sync_all(const char*) {}
	void patch_audit_settle() {}
	void patch_audit_flush(const char*, const std::string&) {}
	void observe_ran() {}
	void vm_shadow_report(const char*, bool) {}
	void vm_session_reached_game() {}
}

namespace
{
	using u32 = std::uint32_t;
	constexpr u32 id(char a, char b, char c, char d) { return u32(a) << 24 | u32(b) << 16 | u32(c) << 8 | u32(d); }

	struct Ser;
	using Cb = void (*)(Ser*);
	struct Ser  // SKSESerializationInterface
	{
		u32 version;
		void (*SetUniqueID)(u32, u32);
		void (*SetRevert)(u32, void*);
		void (*SetSave)(u32, void*);
		void (*SetLoad)(u32, void*);
		void (*SetDelete)(u32, void*);
		bool (*WriteRecord)(u32, u32, const void*, u32);
		bool (*OpenRecord)(u32, u32);
		bool (*WriteData)(const void*, u32);
		bool (*Next)(u32*, u32*, u32*);
		u32 (*Read)(void*, u32);
		void* resolve[2];
	};
	struct Msg
	{
		const char* sender;
		u32         type, len;
		const void* data;
	};
	struct Messaging
	{
		u32 version;
		bool (*Register)(u32, const char*, void*);
		bool (*Dispatch)(u32, u32, void*, u32, const char*);
		void* (*Events)(u32);
	};
	struct Callbacks
	{
		u32  uid{ 0 };
		bool hasUid{ false }, hadData{ false };
		Cb   revert{ nullptr }, save{ nullptr }, load{ nullptr };
	};

	// ---- SKSE ----
	Callbacks g_cb[4];  // by plugin handle; 1 = the bridge
	void (*g_listener)(Msg*) = nullptr;
	Bytes       g_out;      // the block being written
	u32         g_chunks = 0;
	std::size_t g_lenAt = 0;
	HANDLE      g_file = nullptr;
	long        g_pos = 0, g_size = 0;
	u32         g_left = 0, g_type = 0, g_ver = 0, g_len = 0;  // PluginHeader.numChunks and the current ChunkHeader
	bool        g_chunkOpen = false;

	void put(Bytes& b, u32 v)
	{
		const auto* p = reinterpret_cast<const std::uint8_t*>(&v);
		b.insert(b.end(), p, p + 4);
	}
	void read(void* b, u32 n)  // IFileStream::ReadBuf: at the end of the file the buffer keeps what it had
	{
		DWORD got = 0;
		SetFilePointer(g_file, g_pos, nullptr, FILE_BEGIN);
		g_read(g_file, b, n, &got, nullptr);
		g_pos += static_cast<long>(got);
	}
	bool open_record(u32 type, u32 ver)
	{
		put(g_out, type);
		put(g_out, ver);
		g_lenAt = g_out.size();
		put(g_out, 0);
		++g_chunks;
		return true;
	}
	bool write_data(const void* d, u32 n)
	{
		const auto* p = static_cast<const std::uint8_t*>(d);
		g_out.insert(g_out.end(), p, p + n);
		const u32 len = static_cast<u32>(g_out.size() - g_lenAt - 4);
		std::memcpy(g_out.data() + g_lenAt, &len, 4);
		return true;
	}
	bool next(u32* type, u32* ver, u32* len)
	{
		if (g_chunkOpen) {
			g_pos += static_cast<long>(g_len);
			g_chunkOpen = false;
		}
		if (!g_left) {
			return false;
		}
		--g_left;
		u32 h[3] = { g_type, g_ver, g_len };
		read(h, 12);
		*type = g_type = h[0];
		*ver = g_ver = h[1];
		*len = g_len = h[2];
		return g_chunkOpen = true;
	}
	u32 read_data(void* b, u32 n)
	{
		n = std::min(n, g_len);
		read(b, n);
		g_len -= n;
		return n;
	}
	Ser g_ser{ 4, [](u32 h, u32 u) { g_cb[h].uid = u; g_cb[h].hasUid = true; }, [](u32 h, void* c) { g_cb[h].revert = reinterpret_cast<Cb>(c); },
		[](u32 h, void* c) { g_cb[h].save = reinterpret_cast<Cb>(c); }, [](u32 h, void* c) { g_cb[h].load = reinterpret_cast<Cb>(c); }, [](u32, void*) {},
		[](u32 t, u32 v, const void* d, u32 n) { return open_record(t, v) && write_data(d, n); }, &open_record, &write_data, &next, &read_data, {} };
	Messaging g_msg{ 2, [](u32, const char*, void* h) { g_listener = reinterpret_cast<void (*)(Msg*)>(h); return true; },
		[](u32, u32, void*, u32, const char*) { return false; }, [](u32) -> void* { return nullptr; } };

	void dispatch(u32 type, const void* data, u32 len)
	{
		Msg m{ "SKSE", type, len, data };
		if (g_listener) {
			g_listener(&m);
		}
	}

	void save_game()
	{
		Bytes f{ 'S', 'K', 'S', 'E' }, body;
		u32   plugins = 0;
		for (auto& c : g_cb) {
			if (!c.save || !c.hasUid) {
				continue;
			}
			g_out.clear();
			g_chunks = 0;
			c.save(&g_ser);
			if (g_chunks) {
				++plugins;
				put(body, c.uid);
				put(body, g_chunks);
				put(body, static_cast<u32>(g_out.size()));
				body.insert(body.end(), g_out.begin(), g_out.end());
			}
		}
		put(f, 1);
		put(f, 0);
		put(f, 0);
		put(f, plugins);
		f.insert(f.end(), body.begin(), body.end());
		std::ofstream(g_shimDir + "/save.skse", std::ios::binary).write(reinterpret_cast<const char*>(f.data()), static_cast<std::streamsize>(f.size()));
	}

	void load_game(const char* name)
	{
		dispatch(2, name, static_cast<u32>(std::strlen(name)));
		for (auto& c : g_cb) {
			if (c.revert) {
				c.revert(&g_ser);
			}
		}
		g_file = g_open("C:\\Documents\\My Games\\Game\\Saves\\\\save.skse", GENERIC_READ, 1, nullptr, OPEN_EXISTING, 0, nullptr);
		if (g_file != INVALID_HANDLE_VALUE) {
			LARGE_INTEGER s{};
			GetFileSizeEx(g_file, &s);
			g_size = static_cast<long>(s.QuadPart);
			g_pos = 20;
			while (g_size - g_pos >= 12) {
				u32 h[3]{};
				read(h, 12);
				g_left = h[1];
				const long end = g_pos + static_cast<long>(h[2]);
				for (auto& c : g_cb) {
					if (c.hasUid && c.uid == h[0]) {
						c.hadData = true;
						g_chunkOpen = false;
						c.load(&g_ser);
					}
				}
				g_pos = end;
			}
			for (auto& c : g_cb) {
				if (!c.hadData && c.load) {
					c.load(&g_ser);
				}
			}
			CloseHandle(g_file);
		}
		dispatch(3, name, 1);  // data: the load result, non-null = loaded
	}

	// ---- a plugin that stores one string ----
	template <int I>
	struct Plugin
	{
		static inline std::string text;
		static inline int         loads = 0;
		static void revert(Ser*) { text.clear(); }
		static void save(Ser* s)
		{
			if (!text.empty()) {
				s->OpenRecord(id('T', 'E', 'X', 'T'), 7);
				s->WriteData(text.data(), static_cast<u32>(text.size()));
				s->WriteRecord(id('E', 'N', 'D', 'E'), 1, "!", 1);
			}
		}
		static void load(Ser* s)
		{
			++loads;
			u32 t = 0, v = 0, n = 0;
			while (s->Next(&t, &v, &n)) {
				if (t == id('T', 'E', 'X', 'T') && v == 7) {
					text.resize(n);
					s->Read(text.data(), n);
				}
			}
		}
		static void install(Ser* s, u32 handle, u32 uid)
		{
			s->SetUniqueID(handle, uid);
			s->SetRevert(handle, reinterpret_cast<void*>(&revert));
			s->SetSave(handle, reinterpret_cast<void*>(&save));
			s->SetLoad(handle, reinterpret_cast<void*>(&load));
		}
	};
	using A = Plugin<0>;
	using B = Plugin<1>;

	template <class P>
	void add(char how, const char* file, u32 handle, u32 uid)
	{
		static std::uint8_t image[256]{};
		if (how == 'n') {
			P::install(&g_ser, handle, uid);
		} else if (how == 'h') {
			reinterpret_cast<IMAGE_DOS_HEADER*>(image)->e_lfanew = 64;
			reinterpret_cast<IMAGE_NT_HEADERS64*>(image + 64)->OptionalHeader.SizeOfImage = 256;
			bridge::skse_proxy_add_module(image, file);
			bridge::skse_proxy_loading(file);
			P::install(static_cast<Ser*>(bridge::skse_proxy_query()(3)), 1, uid);
			bridge::skse_proxy_loading({});
		}
	}

	int session(int argc, char** argv)
	{
		g_shimDir = argv[2];
		const std::string setup = argv[3];
		g_patchable = setup.find('x') == std::string::npos;
		g_readPatchable = setup.find('r') == std::string::npos;
		bridge::SKSEInterface skse{};
		skse.QueryInterface = [](u32 i) -> void* { return i == 3 ? static_cast<void*>(&g_ser) : (i == 5 ? static_cast<void*>(&g_msg) : nullptr); };
		skse.GetPluginHandle = []() -> u32 { return 1; };
		skse.GetPluginInfo = [](const char*) -> const void* { return nullptr; };
		bridge::skse_proxy_init(&skse, true, true);
		add<A>(setup[0], "A.dll", 2, id('A', 'A', 'A', 'A'));
		add<B>(setup[1], "B.dll", 3, id('B', 'B', 'B', 'B'));
		dispatch(0, nullptr, 0);  // kPostLoad: the first call of the registered listener
		for (int i = 4; i < argc; ++i) {
			const std::string s = argv[i];
			if (s.rfind("a=", 0) == 0) {
				A::text = s.substr(2);
			} else if (s.rfind("b=", 0) == 0) {
				B::text = s.substr(2);
			} else if (s == "save") {
				save_game();
			} else {
				load_game(s == "loadess" ? "save.ess" : "save");
			}
		}
		std::ofstream(g_shimDir + "/result") << "A=" << A::text << " B=" << B::text << " loads=" << A::loads;
		return 0;
	}

	int         failures = 0, checks = 0;
	std::string g_self, g_dir;

	void run(const std::string& steps, const std::string& want, const std::string& what)
	{
		std::remove((g_dir + "/result").c_str());
		const int         rc = std::system(("\"" + g_self + "\" --session \"" + g_dir + "\" " + steps).c_str());
		const Bytes       r = slurp(g_dir + "/result");
		const std::string got(r.begin(), r.end());
		const bool        ok = rc == 0 && got == want;
		++checks;
		failures += !ok;
		std::printf("%s  %s [%s] -> %s%s%s\n", ok ? "ok  " : "FAIL", what.c_str(), steps.c_str(), rc ? "CRASHED " : "", got.c_str(), ok ? "" : (", expected " + want).c_str());
	}
	void fresh() { std::remove((g_dir + "/save.skse").c_str()); }
}

int main(int argc, char** argv)
{
	if (argc > 3 && std::string(argv[1]) == "--session") {
		return session(argc, argv);
	}
	if (argc < 2) {
		std::printf("usage: cosave_flow_test <scratch folder>\n");
		return 2;
	}
	g_self = argv[0];
	g_dir = argv[1];

	run("-- save", "A= B= loads=0", "no plugins: SKSE's first message reaches the bridge's listener");

	for (const char* hook : { "", "x" }) {
		const std::string x = hook;
		fresh();
		run("n-" + x + " a=v1 save", "A=v1 B= loads=0", "into Legacy: saved natively");
		run("h-" + x + " load", "A=v1 B= loads=1", "into Legacy: data imported");
		run("h-" + x + " loadess save", "A=v1 B= loads=1", "into Legacy: imported when the save name ends in .ess");
		run("h-" + x + " load", "A=v1 B= loads=1", "into Legacy: kept in the bridge's block after the next save");
	}

	for (const char* b : { "h", "-", "n" }) {
		const std::string s = b, bd = s == "-" ? "" : "other";
		const std::string sb = s == "-" ? "" : " b=other";
		fresh();
		run("h" + s + " a=old" + sb + " save", "A=old B=" + bd + " loads=0", "round trip: saved while hosted, B " + s);
		run("n" + s + " load", "A=old B=" + bd + " loads=1", "round trip: out of Legacy, data handed back");
		run("n" + s + " load a=NEW save", "A=NEW B=" + bd + " loads=1", "round trip: native save");
		run("n" + s + " load save", "A=NEW B=" + bd + " loads=1", "round trip: the bridge's older copy does not come back");
		run("h" + s + " load save", "A=NEW B=" + bd + " loads=1", "round trip: back into Legacy, the newer data wins");
		run("h" + s + " load", "A=NEW B=" + bd + " loads=1", "round trip: and stays");
		run("-" + s + " load save", "A= B=" + bd + " loads=0", "removed for one session");
		run("-" + s + " load save", "A= B=" + bd + " loads=0", "removed for another");
		run("h" + s + " load", "A=NEW B=" + bd + " loads=1", "put back: data still there");
		run("n" + s + " load", "A=NEW B=" + bd + " loads=1", "put back outside Legacy instead: data handed back");
	}

	fresh();
	run("hh a=old b=other save", "A=old B=other loads=0", "SKSE's file open cannot be watched: hosted save");
	run("nhx load save", "A= B=other loads=1", "SKSE's file open cannot be watched: not handed back");
	run("hh load", "A=old B=other loads=1", "SKSE's file open cannot be watched: still kept for a return");

	for (const char* b : { "h", "-", "n" }) {
		const std::string s = b;
		fresh();
		run("h" + s + " a=old b= save", "A=old B= loads=0", "emptied: saved while hosted, B " + s);
		run("n" + s + " load a= save", "A= B= loads=1", "emptied: out of Legacy, the plugin deletes its data and saves");
		run("n" + s + " load", "A= B= loads=1", "emptied: the old data does not come back");
		run("h" + s + " load", "A= B= loads=1", "emptied: nor in Legacy");
	}
	fresh();
	run("hh a=old b=other save", "A=old B=other loads=0", "SKSE's reads cannot be watched: hosted save");
	run("nhr load a=NEW save", "A=NEW B=other loads=1", "SKSE's reads cannot be watched: handed back all the same");
	run("hh load", "A=NEW B=other loads=1", "SKSE's reads cannot be watched: the newer data still wins");

	fresh();
	run("-h b=other save", "A= B=other loads=0", "no data: save without A");
	run("nh load", "A= B=other loads=1", "no data: SKSE calls a native plugin's load callback");
	run("hh load", "A= B=other loads=1", "no data: a hosted plugin's load callback is called too");

	fresh();
	run("n- a=v1 save", "A=v1 B= loads=0", "last block of an uninstalled plugin: save");
	run("-- load save", "A= B= loads=0", "last block of an uninstalled plugin: nothing read into the bridge's block");
	run("h- load", "A= B= loads=1", "last block of an uninstalled plugin: dropped by SKSE as usual, no leftovers");

	std::printf("%d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
