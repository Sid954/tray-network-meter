// ===========================================================================
// Tray Network Meter - standalone host shim
// ===========================================================================
// Emulates the Windhawk mod API (Wh_GetIntValue / Wh_SetIntValue /
// Wh_GetStringValue / Wh_SetStringValue / Wh_GetIntSetting / Wh_GetStringSetting /
// Wh_FreeStringSetting / Wh_Log / Wh_GetModStoragePath) for the standalone app and
// persists the values to %LOCALAPPDATA%\TrayNetworkMeter\settings.dat (see StorageDir
// below for the full lookup order: TNM_STORAGE_PATH, portable mode, LOCALAPPDATA, TEMP).
//
// settings.dat format (UTF-8, no BOM), one record per line:
//   TNM-SETTINGS 1
//   I:<name>=<decimal>          (int value: a mod value or an int schema setting)
//   S:<name>=<hex UTF-16LE units>  (string value / string schema setting; empty = empty string)
//
// The schema defaults below must match the // ==WindhawkModSettings== block of the mod
// (the test harness parses that block and compares every key).
// ===========================================================================
#pragma once
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// ---------------------------------------------------------------------------
// Schema defaults (source of truth: the // ==WindhawkModSettings== block)
// ---------------------------------------------------------------------------
namespace tnm {

struct SchemaKey {
    const wchar_t* name;
    bool isStr;
    int defInt;
    const wchar_t* defStr;
};

inline const SchemaKey kSchemaKeys[] = {
    {L"Appearance.DownloadColor", true, 0, L""},
    {L"Appearance.FontFamily", true, 0, L""},
    {L"Appearance.TextColor", true, 0, L""},
    {L"Appearance.Theme", true, 0, L"auto"},
    {L"Appearance.UploadColor", true, 0, L""},
    {L"Behavior.HideFullscreen", false, 1, nullptr},
    {L"Behavior.ShowTooltip", false, 1, nullptr},
    {L"Behavior.StartEnabled", false, 1, nullptr},
    {L"History.CapWarnPercent", false, 80, nullptr},
    {L"History.MonthlyCapGB", false, 0, nullptr},
    {L"Network.AdapterMode", true, 0, L"auto"},
    {L"Network.AdapterName", true, 0, L""},
    {L"Network.ExcludeVirtual", false, 1, nullptr},
    {L"Placement.Gap", false, 10, nullptr},
    {L"Placement.OffsetX", false, 0, nullptr},
    {L"Placement.OffsetY", false, 0, nullptr},
    {L"Placement.Position", true, 0, L"beforeTray"},
    {L"Updates.AutoUpdate", false, 1, nullptr},
    {L"Widget.BackgroundOpacity", false, 78, nullptr},
    {L"Widget.BinaryUnits", false, 1, nullptr},
    {L"Widget.CornerRadius", false, 9, nullptr},
    {L"Widget.Decimals", false, -1, nullptr},
    {L"Widget.FontSize", false, 12, nullptr},
    {L"Widget.Layout", true, 0, L"oneLine"},
    {L"Widget.PaddingX", false, 10, nullptr},
    {L"Widget.PaddingY", false, 4, nullptr},
    {L"Widget.ShowArrows", false, 1, nullptr},
    {L"Widget.ShowDownload", false, 1, nullptr},
    {L"Widget.ShowUpload", false, 1, nullptr},
    {L"Widget.SpeedUnit", true, 0, L"bytes"},
    {L"Widget.UpdateInterval", false, 1000, nullptr},
};
inline const int kSchemaKeyCount = (int)(sizeof(kSchemaKeys) / sizeof(kSchemaKeys[0]));

inline const SchemaKey* FindSchemaKey(PCWSTR name) {
    if (!name) return nullptr;
    for (int i = 0; i < kSchemaKeyCount; i++)
        if (wcscmp(kSchemaKeys[i].name, name) == 0) return &kSchemaKeys[i];
    return nullptr;
}

// ---------------------------------------------------------------------------
// Storage folder, in order:
//   1. TNM_STORAGE_PATH when set (tests/probes)
//   2. <exe folder>\data in portable mode (a file named "portable" sits next to the exe;
//      the portable package ships that marker so the app stays self-contained)
//   3. %LOCALAPPDATA%\TrayNetworkMeter
//   4. %TEMP%\TrayNetworkMeter
// ---------------------------------------------------------------------------
inline std::wstring ExeDir() {
    wchar_t path[MAX_PATH * 2] = {};
    DWORD len = GetModuleFileNameW(nullptr, path, ARRAYSIZE(path));
    if (len == 0 || len >= ARRAYSIZE(path)) return std::wstring();
    std::wstring p(path, len);
    size_t slash = p.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return std::wstring();
    return p.substr(0, slash);
}

inline bool PortableMode() {
    std::wstring dir = ExeDir();
    if (dir.empty()) return false;
    DWORD attr = GetFileAttributesW((dir + L"\\portable").c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

inline std::wstring StorageDir() {
    wchar_t env[MAX_PATH] = {};
    DWORD len = GetEnvironmentVariableW(L"TNM_STORAGE_PATH", env, MAX_PATH);
    if (len > 0 && len < MAX_PATH) return std::wstring(env, len);
    if (PortableMode()) {
        std::wstring dir = ExeDir();
        if (!dir.empty()) return dir + L"\\data";
    }
    wchar_t local[MAX_PATH] = {};
    len = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (len > 0 && len < MAX_PATH) return std::wstring(local, len) + L"\\TrayNetworkMeter";
    wchar_t tmp[MAX_PATH] = {};
    len = GetTempPathW(MAX_PATH, tmp);
    if (len > 0 && len < MAX_PATH) return std::wstring(tmp, len) + L"TrayNetworkMeter";
    return L"TrayNetworkMeter";
}

inline std::wstring SettingsFilePath() {
    std::wstring d = StorageDir();
    if (!d.empty() && d.back() != L'\\' && d.back() != L'/') d += L'\\';
    return d + L"settings.dat";
}

// ---------------------------------------------------------------------------
// In-memory store + settings.dat persistence
// ---------------------------------------------------------------------------
struct Store {
    std::mutex mx;
    std::unordered_map<std::wstring, int> ints;          // Wh_*Value ints and non-schema ints
    std::unordered_map<std::wstring, std::wstring> strs; // Wh_*Value strings and non-schema strings
    std::unordered_map<std::wstring, int> setInts;       // schema int settings set in-app
    std::unordered_map<std::wstring, std::wstring> setStrs;  // schema string settings set in-app
    std::atomic<bool> dirty{false};
    std::atomic<ULONGLONG> lastChange{0};
    std::once_flag loadedOnce;
    bool loadedOk = false;
    bool hadCorrupt = false;
};

inline Store& S() {
    static Store s;
    return s;
}

inline std::string NarrowAscii(const std::wstring& w) {
    // Names and numbers are ASCII; anything else is stored as string records (hex), never here.
    std::string o;
    o.reserve(w.size());
    for (wchar_t c : w) o.push_back(c < 128 ? (char)c : '?');
    return o;
}

inline std::wstring WidenAscii(const std::string& s) {
    std::wstring o;
    o.reserve(s.size());
    for (char c : s) o.push_back((wchar_t)(unsigned char)c);
    return o;
}

inline std::string HexEncode(const std::wstring& w) {
    static const char* kHex = "0123456789ABCDEF";
    std::string o;
    o.reserve(w.size() * 4);
    for (wchar_t c : w) {
        unsigned v = (unsigned)(unsigned short)c;
        o.push_back(kHex[(v >> 12) & 15]);
        o.push_back(kHex[(v >> 8) & 15]);
        o.push_back(kHex[(v >> 4) & 15]);
        o.push_back(kHex[v & 15]);
    }
    return o;
}

inline int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

inline bool HexDecode(const std::string& s, std::wstring& out) {
    if (s.size() % 4 != 0) return false;
    out.clear();
    out.reserve(s.size() / 4);
    for (size_t i = 0; i < s.size(); i += 4) {
        int v = 0;
        for (int k = 0; k < 4; k++) {
            int d = HexDigit(s[i + k]);
            if (d < 0) return false;
            v = (v << 4) | d;
        }
        out.push_back((wchar_t)v);
    }
    return true;
}

inline bool ParseStrictInt(const std::string& s, int& out) {
    if (s.empty() || s.size() > 11) return false;
    size_t i = 0;
    bool neg = false;
    if (s[0] == '-') { neg = true; i = 1; if (s.size() == 1) return false; }
    long long v = 0;
    for (; i < s.size(); i++) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10 + (s[i] - '0');
        if (v > 2147483648LL) return false;
    }
    if (neg) v = -v;
    if (v < INT_MIN || v > INT_MAX) return false;
    out = (int)v;
    return true;
}

inline bool ReadWholeFile(const std::wstring& path, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart < 0 || sz.QuadPart > 16LL * 1024 * 1024) {
        CloseHandle(h);
        return false;
    }
    out.resize((size_t)sz.QuadPart);
    DWORD got = 0;
    BOOL ok = out.empty() ? TRUE : ReadFile(h, out.data(), (DWORD)out.size(), &got, nullptr);
    CloseHandle(h);
    if (!ok || got != out.size()) { out.clear(); return false; }
    return true;
}

// Parses settings.dat bytes. Keeps every valid record before the first malformed or truncated
// line; `corrupt` is set when anything had to be ignored (bad header, bad line, truncated tail).
inline void ParseSettingsBytes(const std::string& raw, std::unordered_map<std::wstring, int>& ints,
                               std::unordered_map<std::wstring, std::wstring>& strs,
                               std::unordered_map<std::wstring, int>& setInts,
                               std::unordered_map<std::wstring, std::wstring>& setStrs, bool& corrupt) {
    corrupt = false;
    size_t pos = 0;
    bool first = true;
    while (pos < raw.size()) {
        size_t eol = raw.find('\n', pos);
        bool last = eol == std::string::npos;
        std::string line = raw.substr(pos, last ? std::string::npos : eol - pos);
        pos = last ? raw.size() : eol + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (first) {
            first = false;
            if (line != "TNM-SETTINGS 1") { corrupt = true; return; }
            continue;
        }
        if (line.empty()) continue;
        if (line.size() < 4 || line[1] != ':' || (line[0] != 'I' && line[0] != 'S')) { corrupt = true; return; }
        size_t eq = line.find('=', 2);
        if (eq == std::string::npos || eq == 2) { corrupt = true; return; }
        std::string nameA = line.substr(2, eq - 2);
        std::string valA = line.substr(eq + 1);
        std::wstring name = WidenAscii(nameA);
        const SchemaKey* key = FindSchemaKey(name.c_str());
        if (line[0] == 'I') {
            int v = 0;
            if (!ParseStrictInt(valA, v)) { corrupt = true; return; }
            if (key && key->isStr) { corrupt = true; return; }
            if (key) setInts[name] = v;
            else ints[name] = v;
        } else {
            std::wstring v;
            if (!HexDecode(valA, v)) { corrupt = true; return; }
            if (key && !key->isStr) { corrupt = true; return; }
            if (key) setStrs[name] = v;
            else strs[name] = v;
        }
    }
    if (first) corrupt = true;  // empty file: no header at all
}

inline void EnsureLoaded() {
    Store& st = S();
    std::call_once(st.loadedOnce, [&st]() {
        std::wstring path = SettingsFilePath();
        std::string raw;
        if (!ReadWholeFile(path, raw)) return;
        std::unordered_map<std::wstring, int> in, si;
        std::unordered_map<std::wstring, std::wstring> sr, ss;
        bool corrupt = false;
        ParseSettingsBytes(raw, in, sr, si, ss, corrupt);
        {
            std::lock_guard<std::mutex> lock(st.mx);
            st.ints.swap(in);
            st.strs.swap(sr);
            st.setInts.swap(si);
            st.setStrs.swap(ss);
            st.loadedOk = true;
            st.hadCorrupt = corrupt;
        }
        if (corrupt && !raw.empty()) {
            // Keep one copy of the damaged file next to it; it is overwritten by a newer one.
            std::wstring bad = path + L".bad";
            CopyFileW(path.c_str(), bad.c_str(), FALSE);
        }
    });
}

inline void ResetStoreForTest() {
    Store& st = S();
    std::lock_guard<std::mutex> lock(st.mx);
    st.ints.clear();
    st.strs.clear();
    st.setInts.clear();
    st.setStrs.clear();
    st.dirty.store(false);
    st.lastChange.store(0);
    st.loadedOk = false;
    st.hadCorrupt = false;
}

// Fresh Store for tests that exercise load/save against an explicit file (no global state).
inline bool LoadSettingsFileInto(const std::wstring& path, std::unordered_map<std::wstring, int>& ints,
                                 std::unordered_map<std::wstring, std::wstring>& strs,
                                 std::unordered_map<std::wstring, int>& setInts,
                                 std::unordered_map<std::wstring, std::wstring>& setStrs, bool& corrupt,
                                 bool makeBadCopy) {
    ints.clear(); strs.clear(); setInts.clear(); setStrs.clear();
    std::string raw;
    if (!ReadWholeFile(path, raw)) { corrupt = false; return false; }
    ParseSettingsBytes(raw, ints, strs, setInts, setStrs, corrupt);
    if (corrupt && makeBadCopy && !raw.empty()) CopyFileW(path.c_str(), (path + L".bad").c_str(), FALSE);
    return true;
}

inline bool SerializeStoreLocked(Store& st, std::string& out) {
    out.clear();
    out += "TNM-SETTINGS 1\n";
    std::vector<std::pair<std::wstring, int>> allInts;
    std::vector<std::pair<std::wstring, std::wstring>> allStrs;
    for (const auto& kv : st.setInts) allInts.push_back(kv);
    for (const auto& kv : st.ints) allInts.push_back(kv);
    for (const auto& kv : st.setStrs) allStrs.push_back(kv);
    for (const auto& kv : st.strs) allStrs.push_back(kv);
    std::sort(allInts.begin(), allInts.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::sort(allStrs.begin(), allStrs.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& kv : allInts) {
        out += "I:";
        out += NarrowAscii(kv.first);
        out += '=';
        out += std::to_string(kv.second);
        out += '\n';
    }
    for (const auto& kv : allStrs) {
        out += "S:";
        out += NarrowAscii(kv.first);
        out += '=';
        out += HexEncode(kv.second);
        out += '\n';
    }
    return true;
}

// Atomic write: temp file + FlushFileBuffers + MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH).
inline bool WriteAllBytesAtomic(const std::wstring& path, const void* data, size_t bytes) {
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = bytes ? WriteFile(h, data, (DWORD)bytes, &written, nullptr) : TRUE;
    if (ok && written != bytes) ok = FALSE;
    if (ok) ok = FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

inline bool FlushStore() {
    Store& st = S();
    std::string out;
    {
        std::lock_guard<std::mutex> lock(st.mx);
        SerializeStoreLocked(st, out);
    }
    std::wstring dir = StorageDir();
    CreateDirectoryW(dir.c_str(), nullptr);
    bool ok = WriteAllBytesAtomic(SettingsFilePath(), out.data(), out.size());
    if (ok) st.dirty.store(false);
    return ok;
}

// Debounced flush: call regularly (host timer); writes once the store has been quiet for `debounceMs`.
inline bool FlushStoreIfDue(ULONGLONG now, ULONGLONG debounceMs) {
    Store& st = S();
    if (!st.dirty.load()) return false;
    if (now < st.lastChange.load() + debounceMs) return false;
    return FlushStore();
}

inline void MarkDirty() {
    Store& st = S();
    st.lastChange.store(GetTickCount64());
    st.dirty.store(true);
}

inline size_t ValueToHexBuf(const std::wstring& v, PWSTR buf, size_t n) {
    if (!buf || n == 0) return 0;
    if (v.size() > n - 1) { buf[0] = L'\0'; return 0; }
    wcscpy_s(buf, n, v.c_str());
    return v.size();
}

// ---------------------------------------------------------------------------
// History import (explicit only; reads the Windhawk storage folder READ-ONLY)
// ---------------------------------------------------------------------------
inline std::mutex& ImportMx() { static std::mutex m; return m; }
inline std::atomic<bool>& ImportPending() { static std::atomic<bool> p{false}; return p; }
inline std::wstring& ImportFolder() { static std::wstring f; return f; }

inline std::wstring TrimDir(std::wstring d) {
    while (d.size() > 1 && (d.back() == L'\\' || d.back() == L'/')) d.pop_back();
    return d;
}

inline std::wstring DefaultWindhawkStorageDir() {
    wchar_t pd[MAX_PATH] = {};
    DWORD len = GetEnvironmentVariableW(L"ProgramData", pd, MAX_PATH);
    std::wstring base = (len > 0 && len < MAX_PATH) ? std::wstring(pd, len) : std::wstring(L"C:\\ProgramData");
    return base + L"\\Windhawk\\Engine\\ModsWritable\\mod-storage\\local@tray-network-meter";
}

inline std::wstring NormalizeFolder(const std::wstring& d) {
    std::wstring o = TrimDir(d);
    for (wchar_t& c : o)
        if (c == L'/') c = L'\\';
    return o;
}

inline bool SameFolder(const std::wstring& a, const std::wstring& b) {
    return _wcsicmp(NormalizeFolder(a).c_str(), NormalizeFolder(b).c_str()) == 0;
}

// history.dat: header "TNM1" + version 1 + the ring sizes of the mod, followed by the rings.
// Older files written before the peak ring (reserved != 2) end after the day ring.
inline bool ValidateHistoryBytes(const std::string& raw) {
    const size_t kHeader = 28;
    const size_t kRing = 24;  // RingEntry { int64 key; uint64 down; uint64 up; }
    if (raw.size() < kHeader) return false;
    if (memcmp(raw.data(), "TNM1", 4) != 0) return false;
    uint32_t v[6];
    memcpy(v, raw.data() + 4, kHeader - 4);
    if (v[0] != 1 || v[1] != 60 || v[2] != 8640 || v[3] != 9600 || v[4] != 3660) return false;
    if (v[5] > 2) return false;
    size_t expect = kHeader + kRing * (size_t)(v[1] + v[2] + v[3] + v[4] + (v[5] == 2 ? v[3] : 0));
    return raw.size() == expect;
}

// app_history.dat: "TNA1" + record count, then per app: 4 length-prefixed UTF-16 strings,
// isService byte, hour count + entries (int64 key, 2 x uint64), day count + entries (int32, 2 x uint64).
inline bool ValidateAppHistoryBytes(const std::string& raw) {
    if (raw.size() <= 8 || raw.size() > 64u * 1024u * 1024u) return false;
    if (memcmp(raw.data(), "TNA1", 4) != 0) return false;
    const unsigned char* p = (const unsigned char*)raw.data() + 4;
    const unsigned char* end = (const unsigned char*)raw.data() + raw.size();
    auto need = [&](size_t n) { return (size_t)(end - p) >= n; };
    uint32_t count = 0;
    if (!need(4)) return false;
    memcpy(&count, p, 4); p += 4;
    for (uint32_t i = 0; i < count; i++) {
        for (int s = 0; s < 4; s++) {
            if (!need(4)) return false;
            uint32_t len = 0;
            memcpy(&len, p, 4); p += 4;
            if (len > 4096 || !need((size_t)len * 2)) return false;
            p += (size_t)len * 2;
        }
        if (!need(1 + 4)) return false;
        p += 1;
        uint32_t hc = 0;
        memcpy(&hc, p, 4); p += 4;
        if ((size_t)(end - p) / 24 < hc) return false;
        p += (size_t)hc * 24;
        if (!need(4)) return false;
        uint32_t dc = 0;
        memcpy(&dc, p, 4); p += 4;
        if ((size_t)(end - p) / 20 < dc) return false;
        p += (size_t)dc * 20;
    }
    // The writer emits exactly these records; trailing bytes mean a damaged file.
    return p == end;
}

struct ImportResult {
    int copied = 0;            // files copied (0..2)
    bool historyCopied = false;
    bool appsCopied = false;
    std::wstring error;        // why nothing was imported (empty on success)
    std::wstring note;         // partial-import note (one file skipped)
};

inline ImportResult ImportHistoryCore(const std::wstring& srcDirIn, const std::wstring& destDirIn) {
    ImportResult r;
    std::wstring srcDir = TrimDir(srcDirIn), destDir = TrimDir(destDirIn);
    if (srcDir.empty()) { r.error = L"No folder given"; return r; }
    if (SameFolder(srcDir, destDir)) { r.error = L"That folder is already this app's data folder"; return r; }
    CreateDirectoryW(destDir.c_str(), nullptr);
    struct Item { const wchar_t* name; bool isHistory; };
    const Item items[2] = {{L"history.dat", true}, {L"app_history.dat", false}};
    std::wstring missing, invalid;
    for (const Item& it : items) {
        std::wstring src = srcDir + L"\\" + it.name;
        std::string raw;
        if (!ReadWholeFile(src, raw)) { if (!missing.empty()) missing += L", "; missing += it.name; continue; }
        bool ok = it.isHistory ? ValidateHistoryBytes(raw) : ValidateAppHistoryBytes(raw);
        if (!ok) { if (!invalid.empty()) invalid += L", "; invalid += it.name; continue; }
        if (!WriteAllBytesAtomic(destDir + L"\\" + it.name, raw.data(), raw.size())) {
            if (!invalid.empty()) invalid += L", "; invalid += it.name; continue;
        }
        r.copied++;
        if (it.isHistory) r.historyCopied = true; else r.appsCopied = true;
    }
    if (r.copied == 0) {
        if (!invalid.empty()) r.error = L"No usable history in that folder (" + invalid + L" not readable)";
        else r.error = L"No Windhawk history files found in that folder";
    } else if (!invalid.empty() || !missing.empty()) {
        std::wstring skipped = !invalid.empty() ? invalid : missing;
        r.note = skipped + L" not imported";
    }
    return r;
}

}  // namespace tnm

// ---------------------------------------------------------------------------
// Windhawk mod API emulation (same signatures as the Windhawk headers)
// ---------------------------------------------------------------------------
inline int Wh_GetIntValue(PCWSTR name, int def) {
    tnm::EnsureLoaded();
    tnm::Store& st = tnm::S();
    std::lock_guard<std::mutex> lock(st.mx);
    auto it = st.ints.find(name ? name : L"");
    return it == st.ints.end() ? def : it->second;
}

inline BOOL Wh_SetIntValue(PCWSTR name, int value) {
    tnm::EnsureLoaded();
    tnm::Store& st = tnm::S();
    {
        std::lock_guard<std::mutex> lock(st.mx);
        st.ints[name ? name : L""] = value;
    }
    tnm::MarkDirty();
    return TRUE;
}

inline size_t Wh_GetStringValue(PCWSTR name, PWSTR buf, size_t n) {
    if (!buf || n == 0) return 0;
    buf[0] = L'\0';
    tnm::EnsureLoaded();
    tnm::Store& st = tnm::S();
    std::lock_guard<std::mutex> lock(st.mx);
    auto it = st.strs.find(name ? name : L"");
    // Mirrors the Windhawk engine: too small a buffer returns an empty string and 0, like a missing value.
    if (it == st.strs.end()) return 0;
    return tnm::ValueToHexBuf(it->second, buf, n);
}

inline BOOL Wh_SetStringValue(PCWSTR name, PCWSTR value) {
    tnm::EnsureLoaded();
    tnm::Store& st = tnm::S();
    {
        std::lock_guard<std::mutex> lock(st.mx);
        st.strs[name ? name : L""] = value ? value : L"";
    }
    tnm::MarkDirty();
    return TRUE;
}

// Schema settings: read-only through Wh_Get*Setting (the in-app controls write through the
// TNM_*Setting helpers below); a missing value returns the schema default.
inline int Wh_GetIntSetting(PCWSTR name, ...) {
    tnm::EnsureLoaded();
    const tnm::SchemaKey* key = tnm::FindSchemaKey(name);
    if (!key || key->isStr) return 0;
    tnm::Store& st = tnm::S();
    std::lock_guard<std::mutex> lock(st.mx);
    auto it = st.setInts.find(key->name);
    return it == st.setInts.end() ? key->defInt : it->second;
}

inline PCWSTR Wh_GetStringSetting(PCWSTR name, ...) {
    tnm::EnsureLoaded();
    const tnm::SchemaKey* key = tnm::FindSchemaKey(name);
    std::wstring v;
    if (key && key->isStr) {
        tnm::Store& st = tnm::S();
        std::lock_guard<std::mutex> lock(st.mx);
        auto it = st.setStrs.find(key->name);
        v = it == st.setStrs.end() ? key->defStr : it->second;
    }
    wchar_t* copy = (wchar_t*)malloc((v.size() + 1) * sizeof(wchar_t));
    if (!copy) return nullptr;
    memcpy(copy, v.c_str(), (v.size() + 1) * sizeof(wchar_t));
    return copy;
}

inline void Wh_FreeStringSetting(PCWSTR s) { free((void*)s); }

inline size_t Wh_GetModStoragePath(PWSTR buf, size_t n) {
    if (buf && n > 0) buf[0] = L'\0';
    std::wstring d = tnm::StorageDir();
    if (!buf || n <= d.size()) return 0;
    wcscpy_s(buf, n, d.c_str());
    return d.size();
}

// Wh_Log: OutputDebugStringW always; with --log also appended to a size-capped file.
namespace tnm {
inline std::mutex& LogMx() { static std::mutex m; return m; }
inline std::wstring& LogFilePath() { static std::wstring p; return p; }
inline ULONGLONG& LogCapBytes() { static ULONGLONG cap = 0; return cap; }
inline void LogSetFile(const std::wstring& path, ULONGLONG capBytes) {
    std::lock_guard<std::mutex> lock(LogMx());
    LogFilePath() = path;
    LogCapBytes() = capBytes;
}
inline void LogWrite(const wchar_t* text) {
    if (!text || !text[0]) return;
    OutputDebugStringW(text);
    OutputDebugStringW(L"\n");
    std::lock_guard<std::mutex> lock(LogMx());
    const std::wstring& path = LogFilePath();
    if (path.empty()) return;
    std::wstring dir = StorageDir();
    CreateDirectoryW(dir.c_str(), nullptr);
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz{};
    if (GetFileSizeEx(h, &sz) && LogCapBytes() > 0 && (ULONGLONG)sz.QuadPart > LogCapBytes()) {
        CloseHandle(h);
        std::wstring old = path + L".old";
        MoveFileExW(path.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);
        h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
    }
    SYSTEMTIME st; GetLocalTime(&st);
    wchar_t stamp[48];
    swprintf(stamp, 48, L"%04u-%02u-%02u %02u:%02u:%02u.%03u ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    std::wstring line = std::wstring(stamp) + text + L"\r\n";
    int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), nullptr, 0, nullptr, nullptr);
    if (n > 0) {
        std::string utf8((size_t)n, '\0');
        WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), utf8.data(), n, nullptr, nullptr);
        DWORD written = 0;
        WriteFile(h, utf8.data(), (DWORD)utf8.size(), &written, nullptr);
    }
    CloseHandle(h);
}
}  // namespace tnm

inline void Wh_Log(PCWSTR fmt, ...) {
    if (!fmt) return;
    wchar_t buf[1024];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(buf, _countof(buf), _TRUNCATE, fmt, ap);
    va_end(ap);
    tnm::LogWrite(buf);
}

// ---------------------------------------------------------------------------
// In-app schema setting accessors (used by the standalone Settings page)
// ---------------------------------------------------------------------------
inline int TNM_GetIntSettingValue(PCWSTR name) {
    tnm::EnsureLoaded();
    const tnm::SchemaKey* key = tnm::FindSchemaKey(name);
    if (!key || key->isStr) return 0;
    tnm::Store& st = tnm::S();
    std::lock_guard<std::mutex> lock(st.mx);
    auto it = st.setInts.find(key->name);
    return it == st.setInts.end() ? key->defInt : it->second;
}

inline std::wstring TNM_GetStringSettingValue(PCWSTR name) {
    tnm::EnsureLoaded();
    const tnm::SchemaKey* key = tnm::FindSchemaKey(name);
    if (!key || !key->isStr) return L"";
    tnm::Store& st = tnm::S();
    std::lock_guard<std::mutex> lock(st.mx);
    auto it = st.setStrs.find(key->name);
    return it == st.setStrs.end() ? std::wstring(key->defStr) : it->second;
}

inline BOOL TNM_SetIntSetting(PCWSTR name, int value) {
    tnm::EnsureLoaded();
    const tnm::SchemaKey* key = tnm::FindSchemaKey(name);
    if (!key || key->isStr) return FALSE;
    tnm::Store& st = tnm::S();
    {
        std::lock_guard<std::mutex> lock(st.mx);
        st.setInts[key->name] = value;
    }
    tnm::MarkDirty();
    return TRUE;
}

inline BOOL TNM_SetStringSetting(PCWSTR name, PCWSTR value) {
    tnm::EnsureLoaded();
    const tnm::SchemaKey* key = tnm::FindSchemaKey(name);
    if (!key || !key->isStr) return FALSE;
    tnm::Store& st = tnm::S();
    {
        std::lock_guard<std::mutex> lock(st.mx);
        st.setStrs[key->name] = value ? value : L"";
    }
    tnm::MarkDirty();
    return TRUE;
}

// ---------------------------------------------------------------------------
// Host hooks (implemented by the standalone app in tnm_app.inc; stubbed by the
// probe / unit tests that compile the mod source with TNM_STANDALONE)
// ---------------------------------------------------------------------------
void TNM_TraySetVisible(bool visible);   // show the fallback tray icon (pill can't show)
void TNM_UiThreadExiting();              // UI thread message loop ended: let the host tear down
void TNM_HostAttach(HINSTANCE instance); // create the hidden host window + tray icon on the UI thread
void TNM_HostDetach();                   // remove the tray icon and destroy the host window
void TNM_RequestExit();                  // ask the main thread to shut down cleanly
void TNM_OpenDashboard(bool settings);   // open the dashboard (optionally straight on Settings)
bool TNM_AutostartEnabled();             // HKCU Run value present
void TNM_SetAutostart(bool enable);      // write/remove the HKCU Run value
void TNM_RequestImport(const std::wstring& folder);  // hand a Windhawk folder to the worker for import
void TNM_RunImportRequest();             // worker side: performs a pending import, posts the toast
void TNM_SafeTogglePause();              // tray menu: pause / resume tracking
void TNM_ShowPill(bool show);            // Settings / tray menu: show or hide the pill
std::wstring TNM_PickFolder(HWND owner, const std::wstring& start);  // folder picker (Import history)
std::wstring TNM_ImportFolderArg();      // --import <folder> argument (empty when absent)
bool TNM_UpdateApply(const std::wstring& updateFile);  // updater: launch the downloaded Setup / portable launcher, then exit to apply the update
std::wstring TNM_LauncherArg();          // --launcher <path>: portable launcher that started this copy (empty when absent)
