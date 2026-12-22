// SMLoader Setup: installs, updates and uninstalls SMLoader in a Scrap Mechanic folder.
//
// What it installs is what the zip holds: Release\winmm.dll plus the SMLoader\mods folder, and on request
// the example mods. The payload is embedded as resources by installer\build-setup.ps1.
//
// Command line, for scripts:
//   SMLoader-Setup.exe /S [/examples] [/D=<game folder>]          install without a window
//   SMLoader-Setup.exe /uninstall [/S] [/purge] [/D=<game folder>]
// Exit codes: 0 done, 1 failed, 2 Scrap Mechanic is running, 3 game folder not found, 4 cancelled.
// Every run appends to <game>\SMLoader\installer.log.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <bcrypt.h>
#include <uxtheme.h>
#include <algorithm>
#include <functional>
#include <string>
#include <vector>
#include "setup_version.h"   // generated: SETUP_VERSION (L"x.y.z"), SETUP_VERSION_A

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

static const wchar_t kUninstallKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\SMLoader";
static const wchar_t kRepoUrl[] = L"https://github.com/CazymirTM/SMLoader";
static const wchar_t kSteamRun[] = L"steam://rungameid/387990";

// winmm.dll of every published release, so Setup can tell which one is installed.
static const struct { const char* version; const char* sha256; } kReleases[] = {
    {"1.0.0", "05835a5f8dec36a737533deaed4c2494692a1142778b0548e9464b0819fe565c"},
    {"1.1.0", "0d046640a5e1ff1b0c8f9c0c5bbac50be83206952e43d984e2d461ca9010c2d5"},
    {"1.2.0", "dee2f069ec2f9c50cc436c593f4ab92666b2507370d454e0100b607c4a321ff0"},
    {"1.3.0", "389eb46cd7649ce8caa7cfcd6654f3f1a8d10fa744580c2f7dc8bcb68ada026c"},
    {"1.4.0", "999ed71a30e77015677997297129f622a195d81b5c4a3e12cf6d95f9f015a1ad"},
    {"1.5.0", "4d9b8420082d7c36bd88a004be5795e61aeda67cfdb17963290fc87053f02f18"},
    {"1.5.1", "570703b0cc39fc2c34b37d797749f7821d939189ce9f1ab4789de91c05c22954"},
    {"1.6.0", "897f941c9ea57dd6b675b1379ddff3d607989b063bba632085f01380b223823b"},
    {"1.6.1", "b3141232d8c6a5227690f5f32296d49738b23754c7b5ef67f10c0f5d843f934e"},
    {"1.6.2", "397be2dced2ad2ec16fbf327022250520bcb07ed81ea46aeaa7b0028936a59ed"},
};

// ---------------------------------------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------------------------------------
static std::wstring Widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
static std::string Narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return s;
}
static bool EqualsI(const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) == 0; }
static bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static bool IsDir(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
static std::wstring Parent(std::wstring p) {
    while (!p.empty() && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    size_t i = p.find_last_of(L"\\/");
    return i == std::wstring::npos ? std::wstring() : p.substr(0, i);
}
static std::wstring FileName(const std::wstring& p) {
    size_t i = p.find_last_of(L"\\/");
    return i == std::wstring::npos ? p : p.substr(i + 1);
}
static std::wstring SelfPath() {
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetModuleFileNameW(nullptr, buf, ARRAYSIZE(buf));
    return std::wstring(buf, n);
}
static std::wstring ErrorText(DWORD err) {
    wchar_t* msg = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, err, 0, (wchar_t*)&msg, 0, nullptr);
    std::wstring s = msg ? msg : L"";
    if (msg) LocalFree(msg);
    while (!s.empty() && (s.back() == L'\n' || s.back() == L'\r' || s.back() == L' ' || s.back() == L'.')) s.pop_back();
    return s + L" (error " + std::to_wstring(err) + L")";
}
static bool ReadAll(const std::wstring& p, std::vector<BYTE>& out) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(h, &size) && size.QuadPart < (256ll << 20);
    if (ok) {
        out.resize((size_t)size.QuadPart);
        DWORD got = 0;
        ok = out.empty() || (ReadFile(h, out.data(), (DWORD)out.size(), &got, nullptr) && got == out.size());
    }
    CloseHandle(h);
    return ok;
}
static bool WriteAll(const std::wstring& p, const void* data, DWORD size) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    bool ok = WriteFile(h, data, size, &put, nullptr) && put == size && FlushFileBuffers(h);
    DWORD err = GetLastError();
    CloseHandle(h);
    if (!ok) { DeleteFileW(p.c_str()); SetLastError(err); }
    return ok;
}
static std::string Sha256Hex(const BYTE* data, size_t size) {
    BYTE hash[32] = {};
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return {};
    NTSTATUS st = BCryptHash(alg, nullptr, 0, (PUCHAR)data, (ULONG)size, hash, sizeof(hash));
    BCryptCloseAlgorithmProvider(alg, 0);
    if (st != 0) return {};
    static const char* hex = "0123456789abcdef";
    std::string s;
    for (BYTE b : hash) { s += hex[b >> 4]; s += hex[b & 15]; }
    return s;
}
static int CompareVersions(const std::string& a, const std::string& b) {
    int x[3] = {}, y[3] = {};
    sscanf_s(a.c_str(), "%d.%d.%d", &x[0], &x[1], &x[2]);
    sscanf_s(b.c_str(), "%d.%d.%d", &y[0], &y[1], &y[2]);
    for (int i = 0; i < 3; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}
static std::wstring RegString(HKEY root, const wchar_t* key, const wchar_t* value, REGSAM view = 0) {
    wchar_t buf[1024];
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ | (view == KEY_WOW64_32KEY ? RRF_SUBKEY_WOW6432KEY : 0), nullptr,
                     buf, &size) != ERROR_SUCCESS)
        return {};
    return buf;
}
static bool IsElevated() {
    HANDLE token = nullptr;
    TOKEN_ELEVATION e{};
    DWORD n = 0;
    bool r = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token) &&
             GetTokenInformation(token, TokenElevation, &e, sizeof(e), &n) && e.TokenIsElevated;
    if (token) CloseHandle(token);
    return r;
}
// Opens a URL or folder as the signed-in user, even when Setup runs as administrator: explorer.exe hands it
// to the already running, unelevated shell. Steam and the browser must never start elevated.
static void OpenAsUser(const std::wstring& target) {
    if (IsElevated()) ShellExecuteW(nullptr, L"open", L"explorer.exe", (L"\"" + target + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
    else ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ---------------------------------------------------------------------------------------------------------
// Payload
// ---------------------------------------------------------------------------------------------------------
struct Blob { const BYTE* data = nullptr; DWORD size = 0; };
static Blob Resource(const wchar_t* name) {
    HRSRC r = FindResourceW(nullptr, name, RT_RCDATA);
    if (!r) return {};
    HGLOBAL g = LoadResource(nullptr, r);
    return {(const BYTE*)LockResource(g), SizeofResource(nullptr, r)};
}
struct Example { std::wstring name; Blob blob; };
static std::vector<Example> Examples() {
    std::vector<Example> list;
    Blob names = Resource(L"EXAMPLES");
    std::string text((const char*)names.data, names.size);
    size_t start = 0;
    for (int i = 0; start < text.size(); i++) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string n = text.substr(start, end - start);
        while (!n.empty() && (n.back() == '\r' || n.back() == ' ')) n.pop_back();
        start = end + 1;
        if (n.empty()) continue;
        Blob b = Resource((L"EX" + std::to_wstring(list.size())).c_str());
        if (b.data) list.push_back({Widen(n), b});
    }
    return list;
}

// ---------------------------------------------------------------------------------------------------------
// Finding the game
// ---------------------------------------------------------------------------------------------------------
static bool GameOk(const std::wstring& dir) { return !dir.empty() && Exists(dir + L"\\Release\\ScrapMechanic.exe"); }

// Accepts the game folder, its Release folder, or ScrapMechanic.exe itself.
static std::wstring NormalizeGameDir(std::wstring d) {
    while (!d.empty() && (d.front() == L' ' || d.front() == L'"')) d.erase(d.begin());
    while (!d.empty() && (d.back() == L' ' || d.back() == L'"' || d.back() == L'\\' || d.back() == L'/')) d.pop_back();
    for (auto& c : d) if (c == L'/') c = L'\\';
    if (EqualsI(FileName(d), L"ScrapMechanic.exe")) d = Parent(d);
    if (!GameOk(d) && Exists(d + L"\\ScrapMechanic.exe") && GameOk(Parent(d))) d = Parent(d);
    if (d.size() == 2 && d[1] == L':') d += L'\\';
    return d;
}

static std::vector<std::wstring> SteamLibraries() {
    std::vector<std::wstring> libs;
    std::wstring steam = RegString(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
    if (steam.empty()) steam = RegString(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath", KEY_WOW64_32KEY);
    if (steam.empty()) return libs;
    for (auto& c : steam) if (c == L'/') c = L'\\';
    libs.push_back(steam);
    std::vector<BYTE> vdf;
    if (!ReadAll(steam + L"\\steamapps\\libraryfolders.vdf", vdf)) return libs;
    std::string text(vdf.begin(), vdf.end());
    for (size_t at = text.find("\"path\""); at != std::string::npos; at = text.find("\"path\"", at + 6)) {
        size_t a = text.find('"', at + 6);
        if (a == std::string::npos) break;
        std::string v;
        size_t i = a + 1;
        for (; i < text.size() && text[i] != '"'; i++) {
            if (text[i] == '\\' && i + 1 < text.size()) i++;   // VDF escapes: \\ -> \ .
            v += text[i];
        }
        std::wstring w = Widen(v);
        bool dup = false;
        for (auto& l : libs) dup |= EqualsI(l, w);
        if (!w.empty() && !dup) libs.push_back(w);
    }
    return libs;
}

// The folder as it is spelled on disk. Steam stores its own path in lower case ("c:/program files (x86)/steam").
static std::wstring TrueCase(const std::wstring& dir) {
    HANDLE h = CreateFileW(dir.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return dir;
    wchar_t buf[MAX_PATH * 2];
    DWORD n = GetFinalPathNameByHandleW(h, buf, ARRAYSIZE(buf), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    CloseHandle(h);
    if (n == 0 || n >= ARRAYSIZE(buf)) return dir;
    std::wstring s(buf, n);
    if (s.rfind(L"\\\\?\\UNC\\", 0) == 0) s = L"\\\\" + s.substr(8);
    else if (s.rfind(L"\\\\?\\", 0) == 0) s = s.substr(4);
    return GameOk(s) ? s : dir;
}

static std::wstring FindGameDir() {
    for (auto& lib : SteamLibraries()) {
        std::wstring d = lib + L"\\steamapps\\common\\Scrap Mechanic";
        if (GameOk(d)) return TrueCase(d);
    }
    return {};
}

static bool GameRunning() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{sizeof(pe)};
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe))
        found = _wcsicmp(pe.szExeFile, L"ScrapMechanic.exe") == 0;
    CloseHandle(snap);
    return found;
}

// True when this process can create files in the game folder and in Release.
static bool CanWrite(const std::wstring& dir) {
    for (const std::wstring& d : {dir, dir + L"\\Release"}) {
        std::wstring probe = d + L"\\.smloader-setup-probe";
        HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        CloseHandle(h);
    }
    return true;
}

static int CountMods(const std::wstring& dir) {
    int n = 0;
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((dir + L"\\SMLoader\\mods\\*.dll").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return 0;
    do { if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) n++; } while (FindNextFileW(f, &fd));
    FindClose(f);
    return n;
}

// What is in Release\winmm.dll right now.
enum class Found { NoGame, Nothing, Same, Release, OtherBuild, Foreign };
struct Inspection {
    Found found = Found::NoGame;
    std::string version;     // for Found::Release
    bool running = false;
    bool writable = true;
};
static bool IsSMLoaderFound(Found f) { return f == Found::Same || f == Found::Release || f == Found::OtherBuild; }

static Inspection Inspect(const std::wstring& dir) {
    Inspection r;
    r.running = GameRunning();
    if (!GameOk(dir)) return r;
    r.writable = CanWrite(dir);
    std::wstring dll = dir + L"\\Release\\winmm.dll";
    std::vector<BYTE> cur;
    if (!Exists(dll)) { r.found = Found::Nothing; return r; }
    if (!ReadAll(dll, cur)) { r.found = Found::Foreign; return r; }
    Blob payload = Resource(L"WINMM");
    if (cur.size() == payload.size && memcmp(cur.data(), payload.data, payload.size) == 0) {
        r.found = Found::Same;
        r.version = SETUP_VERSION_A;
        return r;
    }
    std::string hash = Sha256Hex(cur.data(), cur.size());
    for (auto& rel : kReleases)
        if (hash == rel.sha256) { r.found = Found::Release; r.version = rel.version; return r; }
    static const char sig[] = "SMLoader %s starting";
    auto it = std::search(cur.begin(), cur.end(), sig, sig + sizeof(sig) - 1);
    r.found = it != cur.end() ? Found::OtherBuild : Found::Foreign;
    return r;
}

// ---------------------------------------------------------------------------------------------------------
// Install / uninstall
// ---------------------------------------------------------------------------------------------------------
struct Line { bool warn; std::wstring text; };
struct Result {
    bool ok = false;
    int code = 1;
    std::wstring error;
    std::vector<Line> lines;   // what was done, shown on the last page
};
using Progress = std::function<void(int percent, const std::wstring& step)>;

static void AppendLog(const std::wstring& dir, const std::wstring& text) {
    if (!IsDir(dir + L"\\SMLoader")) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stamp[64];
    swprintf_s(stamp, L"%04d-%02d-%02d %02d:%02d:%02d  ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    std::string line = Narrow(stamp + text) + "\r\n";
    HANDLE h = CreateFileW((dir + L"\\SMLoader\\installer.log").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD put;
    WriteFile(h, line.data(), (DWORD)line.size(), &put, nullptr);
    CloseHandle(h);
}

static bool SetRegString(HKEY k, const wchar_t* name, const std::wstring& v) {
    return RegSetValueExW(k, name, 0, REG_SZ, (const BYTE*)v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
static bool SetRegDword(HKEY k, const wchar_t* name, DWORD v) {
    return RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE*)&v, sizeof(v)) == ERROR_SUCCESS;
}

// Apps & features entry. Per user (HKCU): it needs no admin rights, and Windows lists it the same way.
static bool Register(const std::wstring& dir, const std::wstring& uninstaller, DWORD sizeKb) {
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kUninstallKey, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return false;
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t date[16];
    swprintf_s(date, L"%04d%02d%02d", t.wYear, t.wMonth, t.wDay);
    bool ok = SetRegString(k, L"DisplayName", L"SMLoader (Scrap Mechanic mod loader)") &&
              SetRegString(k, L"DisplayVersion", SETUP_VERSION) &&
              SetRegString(k, L"Publisher", L"CeZeY22") &&
              SetRegString(k, L"InstallLocation", dir) &&
              SetRegString(k, L"InstallDate", date) &&
              SetRegString(k, L"UninstallString", L"\"" + uninstaller + L"\" /uninstall") &&
              SetRegString(k, L"QuietUninstallString", L"\"" + uninstaller + L"\" /uninstall /S") &&
              SetRegString(k, L"DisplayIcon", uninstaller + L",0") &&
              SetRegString(k, L"URLInfoAbout", kRepoUrl) &&
              SetRegString(k, L"HelpLink", kRepoUrl) &&
              SetRegDword(k, L"EstimatedSize", sizeKb) &&
              SetRegDword(k, L"NoModify", 1) &&
              SetRegDword(k, L"NoRepair", 1);
    RegCloseKey(k);
    return ok;
}

static Result DoInstall(const std::wstring& dir, bool examples, const Progress& progress) {
    Result r;
    auto fail = [&](int code, const std::wstring& msg) {
        r.ok = false;
        r.code = code;
        r.error = msg;
        AppendLog(dir, L"FAILED: " + msg);
        return r;
    };
    if (!GameOk(dir)) return fail(3, L"There is no Release\\ScrapMechanic.exe in " + dir + L".");
    if (GameRunning()) return fail(2, L"Scrap Mechanic is running. Close it, then try again.");

    const Inspection before = Inspect(dir);
    const std::wstring smDir = dir + L"\\SMLoader", mods = smDir + L"\\mods", rel = dir + L"\\Release";
    const std::wstring dll = rel + L"\\winmm.dll", backup = rel + L"\\winmm.dll.smloader-backup";

    progress(10, L"Creating the SMLoader folder");
    bool hadMods = IsDir(mods);
    CreateDirectoryW(smDir.c_str(), nullptr);
    CreateDirectoryW(mods.c_str(), nullptr);
    if (!IsDir(mods)) return fail(1, L"Couldn't create " + mods + L": " + ErrorText(GetLastError()) + L".");
    AppendLog(dir, L"SMLoader Setup " SETUP_VERSION L": installing into " + dir);
    if (!Exists(mods + L"\\Put mods here.txt")) {
        static const char note[] = "Put SMLoader mod DLLs in this folder.";
        WriteAll(mods + L"\\Put mods here.txt", note, sizeof(note) - 1);
    }
    r.lines.push_back({false, hadMods ? L"Kept SMLoader\\mods and the mods in it" : L"Created SMLoader\\mods for your mods"});

    std::wstring movedTo;
    if (before.found == Found::Foreign) {
        progress(25, L"Keeping the other winmm.dll as a backup");
        movedTo = backup;
        if (Exists(movedTo)) {
            SYSTEMTIME t;
            GetLocalTime(&t);
            wchar_t s[32];
            swprintf_s(s, L"-%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
            movedTo += s;
        }
        if (!MoveFileExW(dll.c_str(), movedTo.c_str(), MOVEFILE_WRITE_THROUGH))
            return fail(1, L"Couldn't rename the other winmm.dll: " + ErrorText(GetLastError()) + L".");
        AppendLog(dir, L"Renamed a winmm.dll that is not SMLoader to " + FileName(movedTo));
        r.lines.push_back({true, L"Renamed the other winmm.dll to " + FileName(movedTo) + L"; uninstalling puts it back"});
    }
    auto undoBackup = [&] {
        if (!movedTo.empty() && !Exists(dll)) MoveFileExW(movedTo.c_str(), dll.c_str(), MOVEFILE_WRITE_THROUGH);
    };

    progress(40, L"Copying winmm.dll");
    Blob payload = Resource(L"WINMM");
    if (!payload.data) { undoBackup(); return fail(1, L"This Setup file is damaged: winmm.dll is missing from it."); }
    std::wstring tmp = dll + L".new";
    if (!WriteAll(tmp, payload.data, payload.size)) {
        DWORD err = GetLastError();
        undoBackup();
        return fail(1, L"Couldn't write to " + rel + L": " + ErrorText(err) + L".");
    }
    if (!MoveFileExW(tmp.c_str(), dll.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD err = GetLastError();
        DeleteFileW(tmp.c_str());
        undoBackup();
        return fail(1, L"Couldn't replace winmm.dll: " + ErrorText(err) + L".");
    }
    std::vector<BYTE> check;
    if (!ReadAll(dll, check) || check.size() != payload.size || memcmp(check.data(), payload.data, payload.size) != 0)
        return fail(1, L"winmm.dll was copied but reads back different. Antivirus software may have changed it.");
    std::wstring prev = Widen(before.version);
    if (before.found == Found::Release && before.version != SETUP_VERSION_A)
        r.lines.push_back({false, L"Updated winmm.dll from " + prev + L" to " SETUP_VERSION});
    else if (before.found == Found::Same)
        r.lines.push_back({false, L"Replaced winmm.dll with a fresh copy of " SETUP_VERSION});
    else if (before.found == Found::OtherBuild)
        r.lines.push_back({false, L"Replaced a different SMLoader build with " SETUP_VERSION});
    else
        r.lines.push_back({false, L"Copied winmm.dll (SMLoader " SETUP_VERSION L") into Release"});
    AppendLog(dir, L"Wrote Release\\winmm.dll (" SETUP_VERSION L", verified)");

    if (examples) {
        progress(60, L"Copying the example mods");
        std::vector<Example> list = Examples();
        for (auto& e : list) {
            if (!WriteAll(mods + L"\\" + e.name + L".dll", e.blob.data, e.blob.size))
                return fail(1, L"Couldn't copy " + e.name + L".dll: " + ErrorText(GetLastError()) + L".");
            AppendLog(dir, L"Wrote mods\\" + e.name + L".dll");
        }
        r.lines.push_back({false, L"Added " + std::to_wstring(list.size()) + L" example mods to SMLoader\\mods"});
    }

    progress(80, L"Adding SMLoader to Apps & features");
    std::wstring self = SelfPath(), uninstaller = smDir + L"\\uninstall.exe";
    bool copied = EqualsI(self, uninstaller) || CopyFileW(self.c_str(), uninstaller.c_str(), FALSE);
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    GetFileAttributesExW(self.c_str(), GetFileExInfoStandard, &fa);
    DWORD sizeKb = (payload.size + fa.nFileSizeLow) / 1024;
    if (copied && Register(dir, uninstaller, sizeKb)) {
        r.lines.push_back({false, L"Added SMLoader to Apps & features, so Windows Settings can uninstall it"});
        AppendLog(dir, L"Registered the uninstaller " + uninstaller);
    } else {
        r.lines.push_back({true, L"Couldn't add SMLoader to Apps & features. Run this Setup again to uninstall"});
        AppendLog(dir, L"Could not register the uninstaller: " + ErrorText(GetLastError()));
    }
    progress(100, L"Done");
    AppendLog(dir, L"Install finished");
    r.ok = true;
    r.code = 0;
    return r;
}

static Result DoUninstall(const std::wstring& dir, bool purge, const std::wstring& origUninstaller, const Progress& progress) {
    Result r;
    auto fail = [&](int code, const std::wstring& msg) {
        r.ok = false;
        r.code = code;
        r.error = msg;
        AppendLog(dir, L"FAILED: " + msg);
        return r;
    };
    const std::wstring smDir = dir + L"\\SMLoader", rel = dir + L"\\Release";
    const std::wstring dll = rel + L"\\winmm.dll", backup = rel + L"\\winmm.dll.smloader-backup";
    if (!GameOk(dir) && !IsDir(smDir)) return fail(3, L"There is no Scrap Mechanic install in " + dir + L".");
    if (GameRunning()) return fail(2, L"Scrap Mechanic is running. Close it, then try again.");

    Inspection in = Inspect(dir);
    AppendLog(dir, L"SMLoader Setup " SETUP_VERSION L": uninstalling from " + dir);

    progress(20, L"Removing winmm.dll");
    if (IsSMLoaderFound(in.found)) {
        if (!DeleteFileW(dll.c_str())) return fail(1, L"Couldn't delete Release\\winmm.dll: " + ErrorText(GetLastError()) + L".");
        r.lines.push_back({false, L"Removed winmm.dll from Release. The game starts without mods now"});
        AppendLog(dir, L"Deleted Release\\winmm.dll");
    } else if (in.found == Found::Foreign) {
        r.lines.push_back({true, L"Left Release\\winmm.dll alone: it isn't SMLoader"});
    } else {
        r.lines.push_back({false, L"winmm.dll was already gone from Release"});
    }
    if (!Exists(dll) && Exists(backup)) {
        if (MoveFileExW(backup.c_str(), dll.c_str(), MOVEFILE_WRITE_THROUGH)) {
            r.lines.push_back({false, L"Put back the winmm.dll that was there before SMLoader"});
            AppendLog(dir, L"Restored the earlier winmm.dll from winmm.dll.smloader-backup");
        } else {
            r.lines.push_back({true, L"Couldn't put back winmm.dll.smloader-backup: " + ErrorText(GetLastError())});
        }
    }

    progress(50, L"Removing SMLoader from Apps & features");
    RegDeleteKeyW(HKEY_CURRENT_USER, kUninstallKey);
    RegDeleteKeyExW(HKEY_LOCAL_MACHINE, kUninstallKey, KEY_WOW64_64KEY, 0);   // older or per-machine entries
    r.lines.push_back({false, L"Removed SMLoader from Apps & features"});

    progress(70, purge ? L"Moving the SMLoader folder to the Recycle Bin" : L"Removing the uninstaller");
    std::wstring self = SelfPath(), uninstaller = smDir + L"\\uninstall.exe";
    if (purge && IsDir(smDir)) {
        AppendLog(dir, L"Moving the SMLoader folder to the Recycle Bin");
        if (!origUninstaller.empty())   // the uninstaller that started this copy may take a moment to exit
            for (int i = 0; i < 50 && Exists(origUninstaller) && !DeleteFileW(origUninstaller.c_str()); i++) Sleep(100);
        std::wstring from = smDir + L'\0';   // double NUL terminated
        SHFILEOPSTRUCTW op{};
        op.wFunc = FO_DELETE;
        op.pFrom = from.c_str();
        op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
        if (SHFileOperationW(&op) != 0 || op.fAnyOperationsAborted || IsDir(smDir))
            r.lines.push_back({true, L"Couldn't move the SMLoader folder to the Recycle Bin. Delete it yourself if you want it gone"});
        else
            r.lines.push_back({false, L"Moved the SMLoader folder to the Recycle Bin"});
    } else {
        bool gone = true;
        if (Exists(uninstaller) && !EqualsI(self, uninstaller)) {
            gone = false;
            for (int i = 0; i < 50 && !(gone = DeleteFileW(uninstaller.c_str()) != FALSE); i++) Sleep(100);
            if (!gone) MoveFileExW(uninstaller.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
        if (IsDir(smDir)) {
            int n = CountMods(dir);
            r.lines.push_back({false, L"Kept the SMLoader folder with your " + std::to_wstring(n) + (n == 1 ? L" mod" : L" mods") +
                                          L" and their settings"});
        }
        AppendLog(dir, L"Uninstall finished, SMLoader folder kept");
    }
    progress(100, L"Done");
    r.ok = true;
    r.code = 0;
    return r;
}

// ---------------------------------------------------------------------------------------------------------
// Command line
// ---------------------------------------------------------------------------------------------------------
struct Options {
    bool silent = false, uninstall = false, purge = false, examples = false, autostart = false;
    std::wstring dir, orig;
};
// The temporary uninstaller copy removes itself: a hidden cmd waits for this process to exit, then deletes it.
// (Delete-on-reboot would need administrator rights, which the uninstaller usually doesn't have.)
static void DeleteSelfLater() {
    std::wstring self = SelfPath();
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring cmdExe = std::wstring(sys) + L"\\cmd.exe";
    std::wstring cmd = L"\"" + cmdExe + L"\" /d /c ping -n 3 127.0.0.1 >nul & del /f /q \"" + self + L"\"";
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(cmdExe.c_str(), &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else {
        MoveFileExW(self.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
}

static Options ParseArgs() {
    Options o;
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; i++) {
        std::wstring a = argv[i];
        if (EqualsI(a, L"/S") || EqualsI(a, L"/silent")) o.silent = true;
        else if (EqualsI(a, L"/uninstall")) o.uninstall = true;
        else if (EqualsI(a, L"/purge")) o.purge = true;
        else if (EqualsI(a, L"/examples")) o.examples = true;
        else if (EqualsI(a, L"/autostart")) o.autostart = true;
        else if (a.size() > 3 && _wcsnicmp(a.c_str(), L"/D=", 3) == 0) o.dir = a.substr(3);
        else if (a.size() > 6 && _wcsnicmp(a.c_str(), L"/orig=", 6) == 0) o.orig = a.substr(6);
    }
    LocalFree(argv);
    return o;
}
static std::wstring BuildArgs(const Options& o) {
    std::wstring s;
    if (o.silent) s += L" /S";
    if (o.uninstall) s += L" /uninstall";
    if (o.purge) s += L" /purge";
    if (o.examples) s += L" /examples";
    if (o.autostart) s += L" /autostart";
    if (!o.orig.empty()) s += L" \"/orig=" + o.orig + L"\"";
    if (!o.dir.empty()) s += L" \"/D=" + o.dir + L"\"";
    return s;
}
// Starts this exe again as administrator. Returns false when the user said no to the Windows prompt.
static bool RunElevated(const Options& o, DWORD* exitCode) {
    std::wstring self = SelfPath(), args = BuildArgs(o);
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.lpVerb = L"runas";
    sei.lpFile = self.c_str();
    sei.lpParameters = args.c_str();
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) return false;
    if (exitCode && sei.hProcess) {
        WaitForSingleObject(sei.hProcess, INFINITE);
        GetExitCodeProcess(sei.hProcess, exitCode);
    }
    if (sei.hProcess) CloseHandle(sei.hProcess);
    return true;
}

// ---------------------------------------------------------------------------------------------------------
// Window
// ---------------------------------------------------------------------------------------------------------
enum : int {
    IDC_PATH = 101, IDC_BROWSE, IDC_EXAMPLES, IDC_PRIMARY, IDC_UNINSTALL, IDC_BACK, IDC_PURGE, IDC_PROGRESS,
    IDC_OPENMODS, IDC_PLAY, IDC_LINK
};
enum { TIMER_POLL = 1, TIMER_EDIT = 2, TIMER_SHOWRESULT = 3 };
enum { WM_APP_PROGRESS = WM_APP + 1, WM_APP_DONE };
enum class Page { Main, Uninstall, Working, Done };

// Palette. Charcoal + one amber accent (the "SM" of the wordmark, shared by every SMLoader module name).
static const COLORREF kBanner = RGB(0x1E, 0x1D, 0x1B), kBannerText = RGB(0xFF, 0xFF, 0xFF),
                      kBannerSub = RGB(0xBF, 0xB9, 0xAE), kAmber = RGB(0xF0, 0xA4, 0x3A),
                      kBody = RGB(0xFF, 0xFF, 0xFF), kText = RGB(0x1B, 0x1B, 0x1B), kMuted = RGB(0x5C, 0x5C, 0x5C),
                      kFooter = RGB(0xF3, 0xF3, 0xF3), kRule = RGB(0xDD, 0xDD, 0xDD),
                      kOk = RGB(0x0F, 0x7B, 0x0F), kInfo = RGB(0x00, 0x5F, 0xB8), kWarn = RGB(0x9D, 0x5D, 0x00),
                      kError = RGB(0xC4, 0x2B, 0x1C), kPrimary = RGB(0x1E, 0x1D, 0x1B),
                      kPrimaryHover = RGB(0x3D, 0x3A, 0x35), kPrimaryDown = RGB(0x00, 0x00, 0x00),
                      kPrimaryOff = RGB(0xE0, 0xE0, 0xE0), kPrimaryOffText = RGB(0x57, 0x57, 0x57);

// Segoe Fluent Icons / Segoe MDL2 Assets code points.
static const wchar_t kGlyphOk = 0xE930, kGlyphInfo = 0xE946, kGlyphWarn = 0xE7BA, kGlyphError = 0xEA39;

static const int kWidth = 620, kHeight = 480, kBannerH = 92, kFooterH = 60, kPad = 28;

struct Status { wchar_t glyph = 0; COLORREF color = 0; std::wstring text; };

static struct {
    HWND wnd = nullptr;
    UINT dpi = 96;
    HFONT body = nullptr, bodyBold = nullptr, head = nullptr, word = nullptr, small_ = nullptr, icon = nullptr, iconBig = nullptr;
    HBRUSH bodyBrush = nullptr, footerBrush = nullptr;
    HWND path, browse, examples, primary, cancel, uninstall, back, purge, progress, openMods, play, link;
    Page page = Page::Main;
    Options opt;
    bool startedForUninstall = false;
    std::wstring dir;
    bool foundBySteam = false, steamFailed = false;
    Inspection insp;
    Status status;
    std::wstring heading, primaryLabel;
    bool primaryEnabled = false, primaryHover = false, needsAdmin = false;
    int percent = 0;
    std::wstring step;
    Result result;
    bool resultIsUninstall = false;
    DWORD workStart = 0;
    bool working = false;
    std::vector<Example> exampleList;
} G;

static int S(int v) { return MulDiv(v, (int)G.dpi, 96); }

static HFONT MakeFont(const wchar_t* face, int px, int weight) {
    return CreateFontW(-S(px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
}
static bool FontInstalled(const wchar_t* face) {
    HDC dc = GetDC(nullptr);
    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, face);
    bool found = false;
    EnumFontFamiliesExW(dc, &lf, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p) -> int { *(bool*)p = true; return 0; },
                        (LPARAM)&found, 0);
    ReleaseDC(nullptr, dc);
    return found;
}
static void MakeFonts() {
    for (HFONT f : {G.body, G.bodyBold, G.head, G.word, G.small_, G.icon, G.iconBig}) if (f) DeleteObject(f);
    // Segoe UI: the Windows system face, so Setup reads like the OS dialogs around it.
    G.body = MakeFont(L"Segoe UI", 14, FW_NORMAL);
    G.bodyBold = MakeFont(L"Segoe UI", 14, FW_SEMIBOLD);
    G.small_ = MakeFont(L"Segoe UI", 13, FW_NORMAL);
    G.head = MakeFont(L"Segoe UI", 20, FW_SEMIBOLD);
    G.word = MakeFont(L"Segoe UI", 28, FW_BOLD);
    const wchar_t* icons = FontInstalled(L"Segoe Fluent Icons") ? L"Segoe Fluent Icons" : L"Segoe MDL2 Assets";
    G.icon = MakeFont(icons, 16, FW_NORMAL);
    G.iconBig = MakeFont(icons, 26, FW_NORMAL);
    for (HWND h : {G.path, G.browse, G.examples, G.cancel, G.uninstall, G.back, G.purge, G.openMods, G.play, G.link})
        if (h) SendMessageW(h, WM_SETFONT, (WPARAM)G.body, TRUE);
    if (G.primary) SendMessageW(G.primary, WM_SETFONT, (WPARAM)G.bodyBold, TRUE);
}

static std::wstring ExampleSummary() {
    std::wstring s;
    size_t shown = std::min<size_t>(3, G.exampleList.size());
    for (size_t i = 0; i < shown; i++) s += (i ? L", " : L"") + G.exampleList[i].name;
    if (G.exampleList.size() > shown) s += L" and " + std::to_wstring(G.exampleList.size() - shown) + L" more";
    return s + L". For people who make mods; players don't need them.";
}

// Works out the main and uninstall page texts from the folder and what is in it.
static void Refresh() {
    G.insp = Inspect(G.dir);
    const Inspection& in = G.insp;
    const std::wstring v = SETUP_VERSION;
    G.needsAdmin = GameOk(G.dir) && !in.writable && !IsElevated();
    if (G.page == Page::Uninstall) {
        G.heading = L"Uninstall SMLoader";
        G.primaryLabel = L"Uninstall";
        bool any = IsSMLoaderFound(in.found) || IsDir(G.dir + L"\\SMLoader");
        if (!GameOk(G.dir) && !IsDir(G.dir + L"\\SMLoader"))
            G.status = {kGlyphError, kError, L"No Scrap Mechanic install was found here."};
        else if (in.running)
            G.status = {kGlyphWarn, kWarn, L"Scrap Mechanic is running. Close it to continue."};
        else if (IsSMLoaderFound(in.found))
            G.status = {kGlyphInfo, kInfo, in.found == Found::OtherBuild ? L"A SMLoader build is installed here."
                                                                         : L"SMLoader " + Widen(in.version) + L" is installed here."};
        else if (any)
            G.status = {kGlyphInfo, kInfo, L"winmm.dll is already gone. Uninstall cleans up what is left."};
        else
            G.status = {kGlyphError, kError, L"SMLoader isn't installed in this folder."};
        G.primaryEnabled = any && !in.running;
    } else {
        G.primaryEnabled = false;
        if (G.dir.empty()) {
            G.heading = L"Install SMLoader " + v;
            G.primaryLabel = L"Install";
            G.status = {kGlyphWarn, kWarn, G.steamFailed ? L"Scrap Mechanic wasn't found through Steam. Click Browse and pick the game folder."
                                                         : L"Type the Scrap Mechanic folder above, or click Browse and pick it."};
        } else if (!GameOk(G.dir)) {
            G.heading = L"Install SMLoader " + v;
            G.primaryLabel = L"Install";
            G.status = {kGlyphError, kError, L"There is no Release\\ScrapMechanic.exe in this folder. Pick the folder that holds Release."};
        } else {
            switch (in.found) {
            case Found::Same:
                G.heading = L"SMLoader " + v + L" is installed";
                G.primaryLabel = L"Reinstall";
                G.status = {kGlyphOk, kOk, L"This version is already installed. Reinstall puts a fresh copy of winmm.dll in place."};
                break;
            case Found::Release:
                if (CompareVersions(in.version, SETUP_VERSION_A) < 0) {
                    G.heading = L"Update SMLoader to " + v;
                    G.primaryLabel = L"Update";
                    G.status = {kGlyphInfo, kInfo, L"SMLoader " + Widen(in.version) + L" is installed. Updating keeps your mods and settings."};
                } else {
                    G.heading = L"Install SMLoader " + v;
                    G.primaryLabel = L"Install " + v;
                    G.status = {kGlyphWarn, kWarn, L"SMLoader " + Widen(in.version) + L" is installed, which is newer. Installing goes back to " + v + L"."};
                }
                break;
            case Found::OtherBuild:
                G.heading = L"Install SMLoader " + v;
                G.primaryLabel = L"Install";
                G.status = {kGlyphInfo, kInfo, L"A SMLoader build that isn't a release is installed. Installing replaces it with " + v + L"."};
                break;
            case Found::Foreign:
                G.heading = L"Install SMLoader " + v;
                G.primaryLabel = L"Install";
                G.status = {kGlyphWarn, kWarn, L"Release has a winmm.dll that isn't SMLoader. Setup keeps it as a backup and puts it back if you uninstall."};
                break;
            default:
                G.heading = L"Install SMLoader " + v;
                G.primaryLabel = L"Install";
                G.status = {kGlyphOk, kOk, G.foundBySteam ? L"Found Scrap Mechanic through Steam." : L"Scrap Mechanic is in this folder."};
                break;
            }
            if (in.running) G.status = {kGlyphWarn, kWarn, L"Scrap Mechanic is running. Close it to continue."};
            G.primaryEnabled = !in.running;
        }
    }
    if (G.needsAdmin && G.primaryEnabled && G.status.glyph != kGlyphWarn)
        G.status.text += L" Windows will ask for administrator permission, because this folder is protected.";
    SetWindowTextW(G.primary, G.primaryLabel.c_str());
    EnableWindow(G.primary, G.primaryEnabled);
    InvalidateRect(G.wnd, nullptr, FALSE);
}

// Where the status line sits, how tall its text is, and where the checkbox below it goes.
static int StatusY() { return S(kBannerH) + S(24) + (G.page == Page::Main ? S(156) : S(160)); }
static int StatusHeight() {
    RECT rc;
    GetClientRect(G.wnd, &rc);
    HDC dc = GetDC(G.wnd);
    HGDIOBJ old = SelectObject(dc, G.body);
    RECT r = {0, 0, rc.right - 2 * S(kPad) - S(26), 1000};
    DrawTextW(dc, G.status.text.c_str(), -1, &r, DT_WORDBREAK | DT_NOPREFIX | DT_CALCRECT);
    SelectObject(dc, old);
    ReleaseDC(G.wnd, dc);
    return std::max<int>(r.bottom, S(20));
}
static int CheckY() { return StatusY() + StatusHeight() + S(20); }

// Positions and shows the controls of the current page.
static void Layout() {
    RECT rc;
    GetClientRect(G.wnd, &rc);
    const int w = rc.right, h = rc.bottom, pad = S(kPad), inner = w - 2 * pad;
    const int fy = h - S(kFooterH), by = fy + (S(kFooterH) - S(32)) / 2, bh = S(32);
    auto place = [](HWND c, int x, int y, int cw, int ch, bool show) {
        SetWindowPos(c, nullptr, x, y, cw, ch, SWP_NOZORDER | SWP_NOACTIVATE);
        ShowWindow(c, show ? SW_SHOWNA : SW_HIDE);
    };
    const bool main = G.page == Page::Main, un = G.page == Page::Uninstall, work = G.page == Page::Working,
               done = G.page == Page::Done;
    const int top = S(kBannerH) + S(24);

    place(G.path, pad, top + S(116), inner - S(104), S(28), main);
    place(G.browse, w - pad - S(96), top + S(115), S(96), S(30), main);
    place(G.examples, pad, CheckY(), inner, S(24), main && !G.exampleList.empty());
    place(G.purge, pad, CheckY(), inner, S(24), un && IsDir(G.dir + L"\\SMLoader"));
    place(G.progress, pad, top + S(62), inner, S(8), work);
    place(G.link, pad, fy - S(36), inner, S(22), done && G.result.ok && !G.resultIsUninstall);

    // Footer: primary on the right, Cancel/Close next to it, page-specific buttons on the left.
    int x = w - pad;
    int pw = S(120);
    place(G.primary, x - pw, by - S(3), pw, bh + S(6), main || un || done);   // +3 px each side for the focus ring
    x -= pw + S(8);
    place(G.cancel, x - S(96), by, S(96), bh, !done);
    if (done && G.result.ok && !G.resultIsUninstall) {
        place(G.play, x - S(150), by, S(150), bh, true);
    } else {
        ShowWindow(G.play, SW_HIDE);
    }
    bool showUninstall = main && IsSMLoaderFound(G.insp.found);
    place(G.uninstall, pad, by, S(104), bh, showUninstall);
    place(G.back, pad, by, S(96), bh, (un && !G.startedForUninstall) || (done && !G.result.ok));
    place(G.openMods, pad, by, S(150), bh, done && G.result.ok && !G.resultIsUninstall);
    SetWindowTextW(G.cancel, L"Cancel");
    EnableWindow(G.cancel, !work);
    if (done) SetWindowTextW(G.primary, L"Close"), EnableWindow(G.primary, TRUE);
    InvalidateRect(G.wnd, nullptr, FALSE);
}

static int DrawText2(HDC dc, HFONT f, COLORREF c, const std::wstring& s, RECT r, UINT fmt = DT_WORDBREAK | DT_NOPREFIX) {
    SelectObject(dc, f);
    SetTextColor(dc, c);
    RECT calc = r;
    DrawTextW(dc, s.c_str(), (int)s.size(), &calc, fmt | DT_CALCRECT);
    DrawTextW(dc, s.c_str(), (int)s.size(), &r, fmt);
    return calc.bottom - calc.top;
}
static void FillSolid(HDC dc, RECT r, COLORREF c) {
    SetBkColor(dc, c);
    ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &r, nullptr, 0, nullptr);
}

static void PaintAll(HDC dc) {
    RECT rc;
    GetClientRect(G.wnd, &rc);
    const int w = rc.right, h = rc.bottom, pad = S(kPad);
    SetBkMode(dc, TRANSPARENT);

    // Banner: wordmark, version and what this is.
    FillSolid(dc, {0, 0, w, S(kBannerH)}, kBanner);
    SelectObject(dc, G.word);
    SIZE sm{}, loader{};
    GetTextExtentPoint32W(dc, L"SM", 2, &sm);
    GetTextExtentPoint32W(dc, L"Loader", 6, &loader);
    int wy = S(18);
    DrawText2(dc, G.word, kAmber, L"SM", {pad, wy, pad + sm.cx + S(4), wy + S(40)}, DT_SINGLELINE | DT_NOPREFIX);
    DrawText2(dc, G.word, kBannerText, L"Loader", {pad + sm.cx, wy, pad + sm.cx + loader.cx + S(4), wy + S(40)},
              DT_SINGLELINE | DT_NOPREFIX);
    DrawText2(dc, G.small_, kBannerSub, L"Mod loader for Scrap Mechanic, version " SETUP_VERSION,
              {pad, S(56), w - pad, S(80)}, DT_SINGLELINE | DT_NOPREFIX);

    // Body and footer.
    const int fy = h - S(kFooterH);
    FillSolid(dc, {0, S(kBannerH), w, fy}, kBody);
    FillSolid(dc, {0, fy, w, h}, kFooter);
    FillSolid(dc, {0, fy, w, fy + 1}, kRule);

    const int top = S(kBannerH) + S(24), right = w - pad;
    auto status = [&](const Status& st, int y) {
        if (!st.glyph) return;
        wchar_t g[2] = {st.glyph, 0};
        DrawText2(dc, G.icon, st.color, g, {pad, y + S(1), pad + S(24), y + S(22)}, DT_SINGLELINE | DT_NOPREFIX);
        DrawText2(dc, G.body, kText, st.text, {pad + S(26), y, right, y + S(60)});
    };

    switch (G.page) {
    case Page::Main: {
        DrawText2(dc, G.head, kText, G.heading, {pad, top, right, top + S(30)}, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        DrawText2(dc, G.body, kMuted,
                  L"SMLoader adds one file, winmm.dll, next to ScrapMechanic.exe, and a SMLoader folder for your mods. "
                  L"No game files are changed.",
                  {pad, top + S(36), right, top + S(76)});
        DrawText2(dc, G.bodyBold, kText, L"Scrap Mechanic folder", {pad, top + S(94), right, top + S(114)}, DT_SINGLELINE | DT_NOPREFIX);
        status(G.status, StatusY());
        if (!G.exampleList.empty())
            DrawText2(dc, G.small_, kMuted, ExampleSummary(), {pad + S(22), CheckY() + S(26), right, CheckY() + S(66)});
        break;
    }
    case Page::Uninstall: {
        DrawText2(dc, G.head, kText, G.heading, {pad, top, right, top + S(30)}, DT_SINGLELINE | DT_NOPREFIX);
        DrawText2(dc, G.body, kMuted,
                  L"This removes winmm.dll from the game's Release folder, so the game starts without mods. "
                  L"The SMLoader folder stays, with your mods and their settings, unless you tick the box below.",
                  {pad, top + S(36), right, top + S(96)});
        DrawText2(dc, G.bodyBold, kText, L"Scrap Mechanic folder", {pad, top + S(108), right, top + S(128)}, DT_SINGLELINE | DT_NOPREFIX);
        DrawText2(dc, G.body, kText, G.dir.empty() ? L"(not found)" : G.dir, {pad, top + S(128), right, top + S(148)},
                  DT_SINGLELINE | DT_NOPREFIX | DT_PATH_ELLIPSIS);
        status(G.status, StatusY());
        if (IsDir(G.dir + L"\\SMLoader")) {
            int n = CountMods(G.dir);
            DrawText2(dc, G.small_, kMuted,
                      L"It holds " + std::to_wstring(n) + (n == 1 ? L" mod" : L" mods") +
                          L", their settings and data, and the logs. You can restore it from the Recycle Bin.",
                      {pad + S(22), CheckY() + S(26), right, CheckY() + S(66)});
        }
        break;
    }
    case Page::Working: {
        DrawText2(dc, G.head, kText, G.resultIsUninstall ? L"Uninstalling SMLoader" : L"Installing SMLoader " SETUP_VERSION,
                  {pad, top, right, top + S(30)}, DT_SINGLELINE | DT_NOPREFIX);
        DrawText2(dc, G.body, kMuted, G.step == L"Done" ? G.step : G.step + L"...", {pad, top + S(36), right, top + S(56)}, DT_SINGLELINE | DT_NOPREFIX);
        break;
    }
    case Page::Done: {
        const Result& r = G.result;
        std::wstring title = !r.ok ? (G.resultIsUninstall ? L"Uninstall didn't finish" : L"Install didn't finish")
                                   : G.resultIsUninstall ? L"SMLoader is uninstalled"
                                                         : L"SMLoader " SETUP_VERSION L" is installed";
        wchar_t g[2] = {r.ok ? kGlyphOk : kGlyphError, 0};
        DrawText2(dc, G.iconBig, r.ok ? kOk : kError, g, {pad, top + S(1), pad + S(36), top + S(34)}, DT_SINGLELINE | DT_NOPREFIX);
        DrawText2(dc, G.head, kText, title, {pad + S(38), top, right, top + S(30)}, DT_SINGLELINE | DT_NOPREFIX);
        int y = top + S(44);
        if (!r.ok) {
            y += DrawText2(dc, G.body, kText, r.error, {pad, y, right, y + S(60)}) + S(10);
            DrawText2(dc, G.body, kMuted,
                      r.code == 2 ? L"Close the game, then click Back and try again."
                                  : L"Details are in SMLoader\\installer.log in the game folder. Click Back to try again.",
                      {pad, y, right, y + S(40)});
        }
        for (auto& line : r.lines) {
            if (!r.ok) break;
            wchar_t lg[2] = {line.warn ? kGlyphWarn : (wchar_t)0xE73E, 0};   // E73E: check mark
            DrawText2(dc, G.icon, line.warn ? kWarn : kOk, lg, {pad, y + S(1), pad + S(24), y + S(22)}, DT_SINGLELINE | DT_NOPREFIX);
            y += DrawText2(dc, G.body, kText, line.text, {pad + S(26), y, right, y + S(40)}) + S(6);
        }
        if (r.ok && !G.resultIsUninstall) {
            y += S(10);
            DrawText2(dc, G.bodyBold, kText, L"Next", {pad, y, right, y + S(20)}, DT_SINGLELINE | DT_NOPREFIX);
            y += S(22);
            DrawText2(dc, G.body, kMuted,
                      L"Put mod .dll files in SMLoader\\mods, then start the game from Steam. In a world, press Esc and "
                      L"click MODS to turn mods on and off. If a mod doesn't load, SMLoader\\loader.log says why.",
                      {pad, y, right, y + S(64)});
        }
        break;
    }
    }
}

static void Paint() {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(G.wnd, &ps);
    RECT rc;
    GetClientRect(G.wnd, &rc);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HGDIOBJ old = SelectObject(mem, bmp);
    PaintAll(mem);
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(G.wnd, &ps);
}

static void DrawPrimary(const DRAWITEMSTRUCT* d) {
    HDC dc = d->hDC;
    RECT r = d->rcItem;
    const bool off = d->itemState & ODS_DISABLED, down = d->itemState & ODS_SELECTED,
               focus = (d->itemState & ODS_FOCUS) && !(d->itemState & ODS_NOFOCUSRECT);
    FillSolid(dc, r, G.page == Page::Main || G.page == Page::Uninstall || G.page == Page::Done ? kFooter : kBody);
    const COLORREF bg = off ? kPrimaryOff : down ? kPrimaryDown : G.primaryHover ? kPrimaryHover : kPrimary;
    const int ring = S(3);
    if (focus) {   // 2 px ring with a 1 px gap: visible against both the footer and the button.
        HPEN pen = CreatePen(PS_INSIDEFRAME, S(2), kText);
        HGDIOBJ op = SelectObject(dc, pen), ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
        RoundRect(dc, r.left, r.top, r.right, r.bottom, S(8), S(8));
        SelectObject(dc, op);
        SelectObject(dc, ob);
        DeleteObject(pen);
    }
    RECT b = {r.left + ring, r.top + ring, r.right - ring, r.bottom - ring};
    HBRUSH br = CreateSolidBrush(bg);
    HPEN pen = CreatePen(PS_SOLID, 1, bg);
    HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
    RoundRect(dc, b.left, b.top, b.right, b.bottom, S(5), S(5));
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    DeleteObject(pen);

    wchar_t label[64];
    GetWindowTextW(d->hwndItem, label, ARRAYSIZE(label));
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, G.bodyBold);
    SetTextColor(dc, off ? kPrimaryOffText : RGB(0xFF, 0xFF, 0xFF));
    RECT t = b;
    if (G.needsAdmin && !off && G.page != Page::Done) {   // Windows convention: a shield marks a button that asks for admin.
        int is = S(16);
        HICON shield = nullptr;
        LoadIconWithScaleDown(nullptr, IDI_SHIELD, is, is, &shield);
        SIZE ts{};
        GetTextExtentPoint32W(dc, label, (int)wcslen(label), &ts);
        int x = b.left + (b.right - b.left - (is + S(6) + ts.cx)) / 2;
        if (shield) DrawIconEx(dc, x, b.top + (b.bottom - b.top - is) / 2, shield, is, is, 0, nullptr, DI_NORMAL), DestroyIcon(shield);
        t.left = x + is + S(6);
        DrawTextW(dc, label, -1, &t, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    } else {
        DrawTextW(dc, label, -1, &t, DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
    }
}

static LRESULT CALLBACK PrimaryProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (m == WM_MOUSEMOVE && !G.primaryHover) {
        G.primaryHover = true;
        TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        InvalidateRect(h, nullptr, FALSE);
    } else if (m == WM_MOUSELEAVE) {
        G.primaryHover = false;
        InvalidateRect(h, nullptr, FALSE);
    }
    return DefSubclassProc(h, m, wp, lp);
}

static void ShowPage(Page p) {
    G.page = p;
    if (p == Page::Main || p == Page::Uninstall) Refresh();
    Layout();
    HWND first = p == Page::Main ? (G.primaryEnabled ? G.primary : G.browse) : p == Page::Uninstall ? (G.primaryEnabled ? G.primary : G.cancel) : G.primary;
    if (p != Page::Working) SetFocus(first);
}

static DWORD WINAPI Worker(void*) {
    Progress cb = [](int pct, const std::wstring& step) {
        PostMessageW(G.wnd, WM_APP_PROGRESS, (WPARAM)pct, (LPARAM)new std::wstring(step));
    };
    Result* r = new Result(G.resultIsUninstall ? DoUninstall(G.dir, G.opt.purge, G.opt.orig, cb) : DoInstall(G.dir, G.opt.examples, cb));
    PostMessageW(G.wnd, WM_APP_DONE, 0, (LPARAM)r);
    return 0;
}

static void Start(bool uninstall) {
    G.opt.examples = SendMessageW(G.examples, BM_GETCHECK, 0, 0) == BST_CHECKED;
    G.opt.purge = SendMessageW(G.purge, BM_GETCHECK, 0, 0) == BST_CHECKED;
    G.resultIsUninstall = uninstall;
    Refresh();
    Layout();
    if (!G.primaryEnabled) return;
    if (G.needsAdmin) {
        Options o = G.opt;
        o.dir = G.dir;
        o.uninstall = uninstall;
        o.autostart = true;
        o.silent = false;
        if (RunElevated(o, nullptr)) { DestroyWindow(G.wnd); return; }
        G.status = {kGlyphWarn, kWarn, L"Windows didn't give administrator permission, so Setup can't write to this folder."};
        Layout();
        return;
    }
    G.working = true;
    G.percent = 0;
    G.step = L"Starting";
    SendMessageW(G.progress, PBM_SETPOS, 0, 0);
    ShowPage(Page::Working);
    G.workStart = GetTickCount();
    HANDLE t = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
}

static void Browse() {
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return;
    DWORD opts = 0;
    dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(L"Pick the Scrap Mechanic folder (it holds the Release folder)");
    IShellItem* start = nullptr;
    std::wstring from = IsDir(G.dir) ? G.dir : L"";
    if (!from.empty() && SUCCEEDED(SHCreateItemFromParsingName(from.c_str(), nullptr, IID_PPV_ARGS(&start)))) {
        dlg->SetFolder(start);
        start->Release();
    }
    if (SUCCEEDED(dlg->Show(G.wnd))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item))) {
            wchar_t* p = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) {
                G.dir = NormalizeGameDir(p);
                G.foundBySteam = false;
                SetWindowTextW(G.path, G.dir.c_str());   // EN_CHANGE refreshes
                CoTaskMemFree(p);
            }
            item->Release();
        }
    }
    dlg->Release();
}

static void CreateControls(HWND wnd) {
    auto make = [&](const wchar_t* cls, const wchar_t* text, DWORD style, int id, DWORD ex = 0) {
        return CreateWindowExW(ex, cls, text, WS_CHILD | style, 0, 0, 10, 10, wnd, (HMENU)(INT_PTR)id, nullptr, nullptr);
    };
    G.path = make(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_PATH, WS_EX_CLIENTEDGE);
    SendMessageW(G.path, EM_SETCUEBANNER, TRUE, (LPARAM)L"Folder that holds Release\\ScrapMechanic.exe");
    G.browse = make(WC_BUTTONW, L"Browse...", WS_TABSTOP | BS_PUSHBUTTON, IDC_BROWSE);
    G.examples = make(WC_BUTTONW, L"Also install the example mods", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_EXAMPLES);
    G.purge = make(WC_BUTTONW, L"Also move the SMLoader folder to the Recycle Bin", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_PURGE);
    G.progress = make(PROGRESS_CLASSW, L"", 0, IDC_PROGRESS);
    SendMessageW(G.progress, PBM_SETRANGE32, 0, 100);
    G.link = make(WC_LINK, L"Guides and source code: <a href=\"https://github.com/CazymirTM/SMLoader\">github.com/CazymirTM/SMLoader</a>",
                  WS_TABSTOP, IDC_LINK);
    G.uninstall = make(WC_BUTTONW, L"Uninstall...", WS_TABSTOP | BS_PUSHBUTTON, IDC_UNINSTALL);
    G.back = make(WC_BUTTONW, L"Back", WS_TABSTOP | BS_PUSHBUTTON, IDC_BACK);
    G.openMods = make(WC_BUTTONW, L"Open mods folder", WS_TABSTOP | BS_PUSHBUTTON, IDC_OPENMODS);
    G.play = make(WC_BUTTONW, L"Start Scrap Mechanic", WS_TABSTOP | BS_PUSHBUTTON, IDC_PLAY);
    G.cancel = make(WC_BUTTONW, L"Cancel", WS_TABSTOP | BS_PUSHBUTTON, IDCANCEL);
    G.primary = make(WC_BUTTONW, L"Install", WS_TABSTOP | BS_OWNERDRAW, IDC_PRIMARY);
    SetWindowSubclass(G.primary, PrimaryProc, 1, 0);
    // Tab order follows the visual order: body top to bottom, then the footer left to right.
    HWND order[] = {G.path, G.browse, G.examples, G.purge, G.link, G.uninstall, G.back, G.openMods, G.play, G.cancel, G.primary};
    for (int i = 1; i < ARRAYSIZE(order); i++)
        SetWindowPos(order[i], order[i - 1], 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    MakeFonts();
}

static bool IsMyButton(HWND h) {
    for (HWND b : {G.browse, G.examples, G.purge, G.uninstall, G.back, G.openMods, G.play, G.cancel, G.primary})
        if (h == b) return true;
    return false;
}

static LRESULT CALLBACK WndProc(HWND wnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        G.wnd = wnd;
        G.dpi = GetDpiForWindow(wnd);
        CreateControls(wnd);
        return 0;
    case WM_PAINT: Paint(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PRINTCLIENT: PaintAll((HDC)wp); return 0;   // themed controls draw their parent's background through this
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HWND c = (HWND)lp;
        RECT r;
        GetWindowRect(c, &r);
        MapWindowPoints(nullptr, wnd, (POINT*)&r, 2);
        RECT cr;
        GetClientRect(wnd, &cr);
        bool footer = r.top >= cr.bottom - S(kFooterH);
        SetBkColor((HDC)wp, footer ? kFooter : kBody);
        SetTextColor((HDC)wp, kText);
        return (LRESULT)(footer ? G.footerBrush : G.bodyBrush);
    }
    case WM_SETCURSOR: {
        HWND over = (HWND)wp;
        if (over == wnd) {   // a disabled control sends this as its parent: find it under the cursor
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(wnd, &pt);
            over = ChildWindowFromPointEx(wnd, pt, CWP_SKIPINVISIBLE | CWP_SKIPTRANSPARENT);
        }
        if (LOWORD(lp) == HTCLIENT && IsMyButton(over)) {
            SetCursor(LoadCursorW(nullptr, IsWindowEnabled(over) ? IDC_HAND : IDC_NO));
            return TRUE;
        }
        break;
    }
    case WM_DRAWITEM:
        if (((DRAWITEMSTRUCT*)lp)->CtlID == IDC_PRIMARY) { DrawPrimary((DRAWITEMSTRUCT*)lp); return TRUE; }
        break;
    case DM_GETDEFID:   // Enter presses the primary button
        return G.page != Page::Working && IsWindowEnabled(G.primary) ? MAKELRESULT(IDC_PRIMARY, DC_HASDEFID) : 0;
    case WM_NOTIFY: {
        NMHDR* n = (NMHDR*)lp;
        if (n->idFrom == IDC_LINK && (n->code == NM_CLICK || n->code == NM_RETURN)) OpenAsUser(kRepoUrl);
        break;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        if (id == IDC_PATH && code == EN_CHANGE) { SetTimer(wnd, TIMER_EDIT, 300, nullptr); return 0; }
        if (code != BN_CLICKED && id != IDCANCEL && id != IDC_PRIMARY) break;
        switch (id) {
        case IDC_BROWSE: Browse(); break;
        case IDC_PRIMARY:
            if (G.page == Page::Main) Start(false);
            else if (G.page == Page::Uninstall) Start(true);
            else if (G.page == Page::Done) DestroyWindow(wnd);
            break;
        case IDC_UNINSTALL: ShowPage(Page::Uninstall); break;
        case IDC_BACK: ShowPage(G.startedForUninstall ? Page::Uninstall : Page::Main); break;
        case IDC_OPENMODS: OpenAsUser(G.dir + L"\\SMLoader\\mods"); break;
        case IDC_PLAY: OpenAsUser(kSteamRun); break;
        case IDCANCEL:
            if (!G.working) DestroyWindow(wnd);
            break;
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_EDIT) {
            KillTimer(wnd, TIMER_EDIT);
            wchar_t buf[MAX_PATH * 2];
            GetWindowTextW(G.path, buf, ARRAYSIZE(buf));
            std::wstring d = NormalizeGameDir(buf);
            if (!EqualsI(d, G.dir)) G.foundBySteam = G.steamFailed = false;
            G.dir = d;
            if (G.page == Page::Main) { Refresh(); Layout(); }
        } else if (wp == TIMER_POLL) {
            // Notice the game starting or closing while Setup is open.
            if ((G.page == Page::Main || G.page == Page::Uninstall) && GameRunning() != G.insp.running) { Refresh(); Layout(); }
        } else if (wp == TIMER_SHOWRESULT) {
            KillTimer(wnd, TIMER_SHOWRESULT);
            G.working = false;
            ShowPage(Page::Done);
        }
        return 0;
    case WM_APP_PROGRESS: {
        std::wstring* s = (std::wstring*)lp;
        G.percent = (int)wp;
        G.step = *s;
        delete s;
        SendMessageW(G.progress, PBM_SETPOS, G.percent, 0);
        InvalidateRect(wnd, nullptr, FALSE);
        return 0;
    }
    case WM_APP_DONE: {
        Result* r = (Result*)lp;
        G.result = *r;
        delete r;
        if (G.result.ok && G.resultIsUninstall) G.startedForUninstall = false;
        // Keep the progress page up briefly, so a fast install doesn't look like a flicker.
        DWORD elapsed = GetTickCount() - G.workStart;
        SetTimer(wnd, TIMER_SHOWRESULT, elapsed >= 600 ? 1 : 600 - elapsed, nullptr);
        return 0;
    }
    case WM_DPICHANGED: {
        G.dpi = HIWORD(wp);
        MakeFonts();
        RECT* r = (RECT*)lp;
        SetWindowPos(wnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout();
        return 0;
    }
    case WM_CLOSE:
        if (G.working) return 0;   // never stop halfway through copying
        DestroyWindow(wnd);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(wnd, msg, wp, lp);
}

static int RunGui() {
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS | ICC_LINK_CLASS};
    InitCommonControlsEx(&icc);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    G.bodyBrush = CreateSolidBrush(kBody);
    G.footerBrush = CreateSolidBrush(kFooter);
    G.exampleList = Examples();

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = (HICON)LoadImageW(wc.hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXICON),
                                 GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR);
    wc.hIconSm = (HICON)LoadImageW(wc.hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    wc.lpszClassName = L"SMLoaderSetup";
    RegisterClassExW(&wc);

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTOPRIMARY);
    UINT dpiX = 96, dpiY = 96;
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    if (HMODULE shcore = LoadLibraryW(L"shcore.dll"))
        if (auto fn = (GetDpiForMonitorFn)GetProcAddress(shcore, "GetDpiForMonitor")) fn(mon, 0, &dpiX, &dpiY);
    G.dpi = dpiX;
    RECT r = {0, 0, S(kWidth), S(kHeight)};
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, dpiX);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    int ww = r.right - r.left, wh = r.bottom - r.top;
    int x = mi.rcWork.left + (mi.rcWork.right - mi.rcWork.left - ww) / 2, y = mi.rcWork.top + (mi.rcWork.bottom - mi.rcWork.top - wh) / 2;
    std::wstring title = G.startedForUninstall ? L"Uninstall SMLoader" : L"SMLoader " SETUP_VERSION L" Setup";
    HWND wnd = CreateWindowExW(0, wc.lpszClassName, title.c_str(), style, x, y, ww, wh, nullptr, nullptr, wc.hInstance, nullptr);
    if (!wnd) return 1;

    SetWindowTextW(G.path, G.dir.c_str());
    KillTimer(wnd, TIMER_EDIT);   // the text was set by Setup, not typed
    SendMessageW(G.examples, BM_SETCHECK, G.opt.examples ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(G.purge, BM_SETCHECK, G.opt.purge ? BST_CHECKED : BST_UNCHECKED, 0);
    ShowPage(G.startedForUninstall ? Page::Uninstall : Page::Main);
    ShowWindow(wnd, SW_SHOWNORMAL);
    UpdateWindow(wnd);
    SetForegroundWindow(wnd);
    SetTimer(wnd, TIMER_POLL, 1000, nullptr);
    if (G.opt.autostart) PostMessageW(wnd, WM_COMMAND, MAKEWPARAM(IDC_PRIMARY, BN_CLICKED), (LPARAM)G.primary);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) {
        if (!IsDialogMessageW(wnd, &m)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    int code = G.result.ok ? 0 : (G.page == Page::Done ? G.result.code : 4);
    if (!G.opt.orig.empty()) DeleteSelfLater();   // this is the temporary uninstaller copy
    CoUninitialize();
    return code;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    G.opt = ParseArgs();
    const std::wstring self = SelfPath();

    // Started from <game>\SMLoader\uninstall.exe (Apps & features): run from a temporary copy instead, so the
    // uninstaller can delete itself and the SMLoader folder.
    if (G.opt.uninstall && G.opt.orig.empty() && EqualsI(FileName(self), L"uninstall.exe")) {
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        std::wstring copy = std::wstring(tmp) + L"SMLoader-uninstall-" + std::to_wstring(GetCurrentProcessId()) + L".exe";
        if (CopyFileW(self.c_str(), copy.c_str(), FALSE)) {
            Options o = G.opt;
            o.orig = self;
            if (o.dir.empty()) o.dir = Parent(Parent(self));
            std::wstring cmd = L"\"" + copy + L"\"" + BuildArgs(o);
            STARTUPINFOW si{sizeof(si)};
            PROCESS_INFORMATION pi{};
            if (CreateProcessW(copy.c_str(), &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
                return 0;
            }
        }
        // Copying failed: carry on from here; only the uninstaller file itself will stay behind.
    }

    // Which game folder: /D=, the folder this uninstaller came from, the registered one, then Steam.
    if (!G.opt.dir.empty()) G.dir = NormalizeGameDir(G.opt.dir);
    else if (!G.opt.orig.empty()) G.dir = Parent(Parent(G.opt.orig));
    if (G.dir.empty() && G.opt.uninstall) G.dir = RegString(HKEY_CURRENT_USER, kUninstallKey, L"InstallLocation");
    if (G.dir.empty()) {
        G.dir = FindGameDir();
        G.foundBySteam = !G.dir.empty();
        G.steamFailed = G.dir.empty();
    }
    G.startedForUninstall = G.opt.uninstall;

    if (G.opt.silent) {
        if (G.opt.uninstall ? (!GameOk(G.dir) && !IsDir(G.dir + L"\\SMLoader")) : !GameOk(G.dir)) return 3;
        if (!CanWrite(G.dir) && !IsElevated()) {
            Options o = G.opt;
            o.dir = G.dir;
            DWORD code = 1;
            return RunElevated(o, &code) ? (int)code : 4;
        }
        Progress none = [](int, const std::wstring&) {};
        Result r = G.opt.uninstall ? DoUninstall(G.dir, G.opt.purge, G.opt.orig, none) : DoInstall(G.dir, G.opt.examples, none);
        if (!G.opt.orig.empty()) DeleteSelfLater();
        return r.code;
    }
    return RunGui();
}
