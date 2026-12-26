// The few Windows names src/skseproxy.cpp needs, for the native build of tests/cosave_flow_test.cpp. Not a Windows SDK.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

using DWORD = unsigned int;
using BOOL = int;
using USHORT = unsigned short;
using LONG = int;
using ULONGLONG = unsigned long long;
using HANDLE = void*;
using HMODULE = void*;
using LPCSTR = const char*;
using LPCWSTR = const wchar_t*;
using LPSECURITY_ATTRIBUTES = void*;
using LPVOID = void*;
using LPDWORD = DWORD*;
using LPOVERLAPPED = void*;
struct SRWLOCK { int unused; };
union LARGE_INTEGER { long long QuadPart; };
struct IMAGE_DOS_HEADER { char unused[60]; int e_lfanew; };
struct IMAGE_NT_HEADERS64 { struct { DWORD SizeOfImage; } OptionalHeader; };

#define WINAPI
#define SRWLOCK_INIT { 0 }
#define MAX_PATH 260
#define CP_ACP 0
#define DELETE 0x10000u
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define CREATE_ALWAYS 2u
#define OPEN_EXISTING 3u
#define FILE_BEGIN 0u
#define FILE_CURRENT 1u
#define FILE_ATTRIBUTE_TEMPORARY 0x100u
#define FILE_FLAG_DELETE_ON_CLOSE 0x4000000u
#define INVALID_SET_FILE_POINTER 0xFFFFFFFFu
#define INVALID_HANDLE_VALUE (reinterpret_cast<HANDLE>(-1))
#define GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS 4u
#define GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT 2u

inline std::string g_shimDir;  // every file lives here, by its file name; paths are ignored
template <class Ch>
std::string shim_path(const Ch* p)
{
	std::string n;
	for (; *p; ++p) {
		n = *p == '\\' || *p == '/' ? std::string() : n + static_cast<char>(*p);
	}
	return g_shimDir + "/" + n;
}
template <class Ch>
HANDLE shim_open(const Ch* p, DWORD how)
{
	std::FILE* f = std::fopen(shim_path(p).c_str(), how == CREATE_ALWAYS ? "wb+" : "rb");
	return f ? f : INVALID_HANDLE_VALUE;
}
inline std::FILE* shim_file(HANDLE h) { return static_cast<std::FILE*>(h); }

inline void AcquireSRWLockShared(SRWLOCK*) {}
inline void ReleaseSRWLockShared(SRWLOCK*) {}
inline void AcquireSRWLockExclusive(SRWLOCK*) {}
inline void ReleaseSRWLockExclusive(SRWLOCK*) {}
inline USHORT RtlCaptureStackBackTrace(DWORD, DWORD, void**, void*) { return 0; }
inline DWORD GetCurrentThreadId() { return 1; }
inline DWORD GetCurrentProcessId() { return 1; }
inline DWORD GetLastError() { return 0; }
inline void SetLastError(DWORD) {}
inline LONG InterlockedIncrement(volatile LONG* p) { return __sync_add_and_fetch(p, 1); }
inline BOOL GetModuleHandleExW(DWORD, LPCWSTR, HMODULE* m) { *m = &g_shimDir; return 1; }
inline DWORD GetPrivateProfileStringW(LPCWSTR, LPCWSTR, LPCWSTR, wchar_t* out, DWORD, LPCWSTR) { out[0] = 0; return 0; }
inline int MultiByteToWideChar(int, int, const char* s, int n, wchar_t* out, int)
{
	for (int i = 0; i < n; ++i) {
		out[i] = static_cast<unsigned char>(s[i]);
	}
	return n;
}
inline DWORD GetTempPathW(DWORD, wchar_t* out) { out[0] = L'\\'; out[1] = 0; return 1; }
inline BOOL CreateDirectoryW(LPCWSTR, void*) { return 1; }
inline HANDLE CreateFileA(LPCSTR p, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD how, DWORD, HANDLE) { return shim_open(p, how); }
inline HANDLE CreateFileW(LPCWSTR p, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD how, DWORD, HANDLE) { return shim_open(p, how); }
inline BOOL CloseHandle(HANDLE h) { return std::fclose(shim_file(h)) == 0; }
inline DWORD SetFilePointer(HANDLE h, long at, void*, DWORD from)
{
	return std::fseek(shim_file(h), at, from == FILE_CURRENT ? SEEK_CUR : SEEK_SET) ? INVALID_SET_FILE_POINTER : static_cast<DWORD>(std::ftell(shim_file(h)));
}
inline BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER* s)
{
	std::fseek(shim_file(h), 0, SEEK_END);
	s->QuadPart = std::ftell(shim_file(h));
	std::fseek(shim_file(h), 0, SEEK_SET);
	return 1;
}
inline BOOL ReadFile(HANDLE h, void* b, DWORD n, DWORD* got, void*) { *got = static_cast<DWORD>(std::fread(b, 1, n, shim_file(h))); return 1; }
inline BOOL WriteFile(HANDLE h, const void* b, DWORD n, DWORD* put, void*) { *put = static_cast<DWORD>(std::fwrite(b, 1, n, shim_file(h))); return 1; }
