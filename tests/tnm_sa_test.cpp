// Standalone host shim tests: settings store (settings.dat), schema table, history import
// validation/copy, Wh_* API emulation, concurrent writes + flush on shutdown.
// Build: build_harness.ps1 -Src tnm_sa_test.cpp -Out tnm_sa_test.exe
#include <windows.h>
#ifndef TNM_STANDALONE
#define TNM_STANDALONE 1
#endif
#include "standalone/tnm_shim.h"
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

static int g_pass = 0, g_fail = 0;
#define CHECK(x)                                                         \
    do {                                                                 \
        if (x) {                                                         \
            g_pass++;                                                    \
        } else {                                                         \
            g_fail++;                                                    \
            printf("FAIL line %d: %s\n", __LINE__, #x);                  \
        }                                                                \
    } while (0)
#define CHECKW(x, b)                                                                       \
    do {                                                                                   \
        std::wstring _v = (x), _w = (b);                                                   \
        if (_v == _w) {                                                                    \
            g_pass++;                                                                      \
        } else {                                                                           \
            g_fail++;                                                                      \
            printf("FAIL line %d: %s (got '%ls', want '%ls')\n", __LINE__, #x, _v.c_str(), \
                   _w.c_str());                                                            \
        }                                                                                  \
    } while (0)

static std::wstring g_root;

static bool WriteFileBytes(const std::wstring& path, const std::string& bytes) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD w = 0;
    BOOL ok = bytes.empty() ? TRUE : WriteFile(h, bytes.data(), (DWORD)bytes.size(), &w, nullptr);
    CloseHandle(h);
    return ok && w == bytes.size();
}

static bool ReadFileBytes(const std::wstring& path, std::string& out) {
    out.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz)) { CloseHandle(h); return false; }
    out.resize((size_t)sz.QuadPart);
    DWORD got = 0;
    BOOL ok = out.empty() ? TRUE : ReadFile(h, out.data(), (DWORD)out.size(), &got, nullptr);
    CloseHandle(h);
    return ok && got == out.size();
}

static bool FileExists(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}


static void MakeDir(const std::wstring& d) { CreateDirectoryW(d.c_str(), nullptr); }

// ---------------------------------------------------------------------------
// Schema table vs the // ==WindhawkModSettings== block of the amalgamated source
// ---------------------------------------------------------------------------
struct ParsedSetting {
    std::wstring name;
    bool isStr = false;
    int defInt = 0;
    std::wstring defStr;
};

static std::vector<ParsedSetting> ParseSchemaBlock(const std::string& src) {
    std::vector<ParsedSetting> out;
    const std::string startTag = "// ==WindhawkModSettings==";
    const std::string endTag = "// ==/WindhawkModSettings==";
    size_t a = src.find(startTag);
    size_t b = src.find(endTag, a == std::string::npos ? 0 : a);
    if (a == std::string::npos || b == std::string::npos || b <= a) return out;
    std::string block = src.substr(a, b - a);
    size_t pos = 0;
    std::wstring group;
    while (pos < block.size()) {
        size_t eol = block.find('\n', pos);
        std::string line = block.substr(pos, eol == std::string::npos ? std::string::npos : eol - pos);
        pos = eol == std::string::npos ? block.size() : eol + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string trimmed = line;
        size_t lead = 0;
        while (lead < trimmed.size() && trimmed[lead] == ' ') lead++;
        trimmed = trimmed.substr(lead);
        if (trimmed.rfind("- ", 0) != 0) continue;
        // Depth 1: group ("- Group:"), depth 2: key ("  - Key: value").
        if (lead == 0) {
            // group name up to ':'
            std::string g = trimmed.substr(2);
            size_t colon = g.find(':');
            if (colon != std::string::npos) g = g.substr(0, colon);
            group.clear();
            for (char c : g) group.push_back((wchar_t)c);
            continue;
        }
        if (lead == 2) {
            std::string body = trimmed.substr(2);
            size_t colon = body.find(':');
            if (colon == std::string::npos) continue;
            std::string keyA = body.substr(0, colon);
            std::string valA = body.substr(colon + 1);
            size_t vs = valA.find_first_not_of(' ');
            valA = vs == std::string::npos ? std::string() : valA.substr(vs);
            ParsedSetting ps;
            ps.name = group + L".";
            for (char c : keyA) ps.name.push_back((wchar_t)c);
            if (valA.size() >= 2 && valA.front() == '"' && valA.back() == '"') {
                ps.isStr = true;
                for (size_t i = 1; i + 1 < valA.size(); i++) ps.defStr.push_back((wchar_t)(unsigned char)valA[i]);
            } else {
                int v = 0;
                bool num = !valA.empty();
                size_t i = 0;
                bool neg = false;
                if (i < valA.size() && valA[i] == '-') { neg = true; i++; }
                if (i >= valA.size()) num = false;
                for (; i < valA.size() && num; i++) {
                    if (valA[i] < '0' || valA[i] > '9') { num = false; break; }
                    v = v * 10 + (valA[i] - '0');
                }
                if (num) {
                    ps.isStr = false;
                    ps.defInt = neg ? -v : v;
                } else {
                    ps.isStr = true;
                    for (char c : valA) ps.defStr.push_back((wchar_t)c);
                }
            }
            out.push_back(ps);
        }
    }
    return out;
}

static void TestSchemaTable() {
    std::string src;
    std::wstring srcPath = L"tray-network-meter.wh.cpp";
    wchar_t envSrc[MAX_PATH * 2] = {};
    if (GetEnvironmentVariableW(L"TNM_SOURCE_FILE", envSrc, ARRAYSIZE(envSrc)) > 0 && envSrc[0]) srcPath = envSrc;
    const bool read = ReadFileBytes(srcPath, src);
    CHECK(read);
    auto parsed = ParseSchemaBlock(src);
    CHECK(parsed.size() == (size_t)tnm::kSchemaKeyCount);
    CHECK(parsed.size() == 30);
    for (const auto& ps : parsed) {
        const tnm::SchemaKey* k = tnm::FindSchemaKey(ps.name.c_str());
        if (!k) printf("  schema key missing from shim: %ls\n", ps.name.c_str());
        CHECK(k != nullptr);
        if (!k) continue;
        CHECK(k->isStr == ps.isStr);
        if (ps.isStr) CHECKW(k->defStr, ps.defStr);
        else CHECK(k->defInt == ps.defInt);
    }
    // Duplicates / unknown lookup.
    for (int i = 0; i < tnm::kSchemaKeyCount; i++) {
        int count = 0;
        for (int j = 0; j < tnm::kSchemaKeyCount; j++)
            if (wcscmp(tnm::kSchemaKeys[i].name, tnm::kSchemaKeys[j].name) == 0) count++;
        CHECK(count == 1);
    }
    CHECK(tnm::FindSchemaKey(L"No.Such.Key") == nullptr);
    CHECK(tnm::FindSchemaKey(nullptr) == nullptr);
    CHECK(tnm::FindSchemaKey(L"Widget.FontSize") != nullptr && !tnm::FindSchemaKey(L"Widget.FontSize")->isStr);
    CHECK(tnm::FindSchemaKey(L"Widget.Layout") != nullptr && tnm::FindSchemaKey(L"Widget.Layout")->isStr);
}

// ---------------------------------------------------------------------------
// ParseSettingsBytes / serialization edge cases
// ---------------------------------------------------------------------------
static void TestSettingsParsing() {
    using Maps = std::unordered_map<std::wstring, int>;
    using SMaps = std::unordered_map<std::wstring, std::wstring>;
    Maps in, si;
    SMaps sr, ss;
    bool corrupt = false;

    // Empty / missing header / wrong version / header only.
    tnm::ParseSettingsBytes("", in, sr, si, ss, corrupt);
    CHECK(corrupt && in.empty() && sr.empty() && si.empty() && ss.empty());
    tnm::ParseSettingsBytes("I:x=1\n", in, sr, si, ss, corrupt);
    CHECK(corrupt && in.empty());
    tnm::ParseSettingsBytes("TNM-SETTINGS 2\nI:x=1\n", in, sr, si, ss, corrupt);
    CHECK(corrupt && in.empty());
    tnm::ParseSettingsBytes("TNM-SETTINGS 1\n", in, sr, si, ss, corrupt);
    CHECK(!corrupt && in.empty() && sr.empty() && si.empty() && ss.empty());
    tnm::ParseSettingsBytes("TNM-SETTINGS 1", in, sr, si, ss, corrupt);  // no trailing newline
    CHECK(!corrupt && in.empty());

    // CRLF, unknown + schema keys, lowercase hex, empty string value.
    tnm::ParseSettingsBytes(
        "TNM-SETTINGS 1\r\nI:v=5\r\nS:w=00410042\r\nI:Widget.FontSize=14\r\nS:Widget.Layout=00740077006F004C0069006E0065\r\n"
        "S:empty=\r\nI:neg=-2147483648\r\nI:max=2147483647\r\n",
        in, sr, si, ss, corrupt);
    CHECK(!corrupt);
    CHECK(in.count(L"v") && in[L"v"] == 5);
    CHECK(sr.count(L"w") && sr[L"w"] == L"AB");
    CHECK(si.count(L"Widget.FontSize") && si[L"Widget.FontSize"] == 14);
    CHECK(ss.count(L"Widget.Layout") && ss[L"Widget.Layout"] == L"twoLine");
    CHECK(ss.count(L"empty") == 0);
    CHECK(sr.count(L"empty") && sr[L"empty"].empty());   // empty string is a real record
    CHECK(in.count(L"neg") && in[L"neg"] == INT_MIN);
    CHECK(in.count(L"max") && in[L"max"] == INT_MAX);
    CHECK(!si.count(L"v") && !in.count(L"Widget.FontSize"));

    // Lowercase hex digits.
    tnm::ParseSettingsBytes("TNM-SETTINGS 1\nS:x=0041abcd\n", in, sr, si, ss, corrupt);
    CHECK(!corrupt && sr[L"x"] == L"A\uABCD");

    // Valid records before a malformed / truncated line are kept; the flag is set.
    struct BadCase { const char* text; const wchar_t* keptInt; int keptVal; bool corrupt; };
    const BadCase bad[] = {
        {"TNM-SETTINGS 1\nI:a=1\nS:b=0041\nS:c=00\n", L"a", 1, true},             // truncated hex (odd count)
        {"TNM-SETTINGS 1\nI:a=1\nS:b=0041\nS:c=00Z1\n", L"a", 1, true},           // non-hex digit
        {"TNM-SETTINGS 1\nI:a=1\ngarbage\n", L"a", 1, true},                     // garbage
        {"TNM-SETTINGS 1\nI:a=1\nI:missingeq\n", L"a", 1, true},                  // no '='
        {"TNM-SETTINGS 1\nI:a=1\nI:=1\n", L"a", 1, true},                         // empty name
        {"TNM-SETTINGS 1\nI:a=1\nI:zz=abc\n", L"a", 1, true},                     // bad int
        {"TNM-SETTINGS 1\nI:a=1\nI:zz=99999999999\n", L"a", 1, true},             // overflow
        {"TNM-SETTINGS 1\nI:a=1\nI:zz=2147483648\n", L"a", 1, true},              // INT_MAX + 1
        {"TNM-SETTINGS 1\nI:a=1\nX:zz=1\n", L"a", 1, true},                       // bad record tag
        {"TNM-SETTINGS 1\nI:a=1\nI:Widget.Layout=1\n", L"a", 1, true},            // int for a string setting
        {"TNM-SETTINGS 1\nI:a=1\nS:Widget.FontSize=0041\n", L"a", 1, true},       // string for an int setting
        {"TNM-SETTINGS 1\nI:a=1\nS:zz=0041=00\n", L"a", 1, true},                 // '=' inside hex value
    };
    for (const auto& bc : bad) {
        in.clear(); sr.clear(); si.clear(); ss.clear();
        tnm::ParseSettingsBytes(bc.text, in, sr, si, ss, corrupt);
        CHECK(corrupt == bc.corrupt);
        bool kept = in.count(bc.keptInt) && in[bc.keptInt] == bc.keptVal;
        if (!kept) printf("  bad-case lost earlier record: %s\n", bc.text);
        CHECK(kept);
    }
    // A truncated S: record after a valid I: record keeps the I: record and not the S:.
    tnm::ParseSettingsBytes("TNM-SETTINGS 1\nI:a=7\nS:b=0041\nS:c=00", in, sr, si, ss, corrupt);
    CHECK(corrupt && in[L"a"] == 7 && sr[L"b"] == L"A" && !sr.count(L"c"));

    // Multi-line, CR/LF, NUL-free arbitrary UTF-16 and very long values round-trip through
    // SerializeStoreLocked -> ParseSettingsBytes as one hex line each.
    tnm::Store st;
    std::wstring multi = L"line1\r\nline2\nline3\rline4\ttab";
    std::wstring huge;
    huge.reserve(120000);
    for (int i = 0; i < 120000; i++) huge.push_back((wchar_t)(0x20 + (i % 0x3000)));
    huge += L"\n\x4E2D\x6587\U0001F600";
    st.setStrs[L"Network.AdapterName"] = multi;
    st.setStrs[L"Appearance.FontFamily"] = huge;
    st.setStrs[L"Appearance.TextColor"] = L"";
    st.ints[L"long.int"] = -123456789;
    st.setInts[L"Widget.FontSize"] = 17;
    std::string serialized;
    tnm::SerializeStoreLocked(st, serialized);
    CHECK(serialized.rfind("TNM-SETTINGS 1\n", 0) == 0);
    CHECK(serialized.find("S:Appearance.FontFamily=") != std::string::npos);
    CHECK(serialized.find("S:Network.AdapterName=") != std::string::npos);
    Maps i2, si2; SMaps s2, ss2;
    tnm::ParseSettingsBytes(serialized, i2, s2, si2, ss2, corrupt);
    CHECK(!corrupt);
    CHECK(si2[L"Widget.FontSize"] == 17);
    CHECK(i2[L"long.int"] == -123456789);
    CHECK(ss2[L"Network.AdapterName"] == multi);
    CHECK(ss2[L"Appearance.FontFamily"] == huge);
    CHECK(ss2[L"Appearance.FontFamily"].size() == huge.size());
    CHECK(ss2.count(L"Appearance.TextColor") && ss2[L"Appearance.TextColor"].empty());
    // Deterministic output (sorted keys) and exactly the header + one line per record.
    std::string serialized2;
    tnm::SerializeStoreLocked(st, serialized2);
    CHECK(serialized == serialized2);
    int lines = 0;
    for (char c : serialized) lines += c == '\n';
    CHECK(lines == 1 + (int)(st.ints.size() + st.strs.size() + st.setInts.size() + st.setStrs.size()));
    CHECK(lines == 1 + 5);

    // File-level helpers: missing, empty, corrupt (bad copy), valid (no bad copy).
    const std::wstring dir = g_root + L"\\parse";
    MakeDir(g_root); MakeDir(dir);
    Maps a, b; SMaps c, d;
    CHECK(!tnm::LoadSettingsFileInto(dir + L"\\nope.dat", a, c, b, d, corrupt, true));
    CHECK(!corrupt && a.empty());
    const std::wstring emptyP = dir + L"\\empty.dat";
    WriteFileBytes(emptyP, "");
    CHECK(tnm::LoadSettingsFileInto(emptyP, a, c, b, d, corrupt, true));
    CHECK(corrupt && a.empty());
    const std::wstring badP = dir + L"\\bad.dat";
    WriteFileBytes(badP, "TNM-SETTINGS 1\nI:ok=3\nBROKEN LINE\n");
    CHECK(tnm::LoadSettingsFileInto(badP, a, c, b, d, corrupt, true));
    CHECK(corrupt && a[L"ok"] == 3);
    std::string badCopy;
    CHECK(FileExists(badP + L".bad") && ReadFileBytes(badP + L".bad", badCopy));
    CHECK(badCopy == "TNM-SETTINGS 1\nI:ok=3\nBROKEN LINE\n");
    const std::wstring goodP = dir + L"\\good.dat";
    WriteFileBytes(goodP, "TNM-SETTINGS 1\nI:ok=3\n");
    CHECK(tnm::LoadSettingsFileInto(goodP, a, c, b, d, corrupt, true));
    CHECK(!corrupt && a[L"ok"] == 3);
    CHECK(!FileExists(goodP + L".bad"));
    // Atomic write: creates/replaces the file, no .tmp left, fails on a missing directory.
    CHECK(tnm::WriteAllBytesAtomic(goodP, "abc", 3));
    std::string rb;
    CHECK(ReadFileBytes(goodP, rb) && rb == "abc");
    CHECK(!FileExists(goodP + L".tmp"));
    CHECK(tnm::WriteAllBytesAtomic(goodP, "hello", 5));
    CHECK(ReadFileBytes(goodP, rb) && rb == "hello");
    CHECK(!tnm::WriteAllBytesAtomic(dir + L"\\missingdir\\x.dat", "x", 1));
    CHECK(tnm::WriteAllBytesAtomic(dir + L"\\zero.dat", nullptr, 0));
    CHECK(FileExists(dir + L"\\zero.dat"));

    // ValueToHexBuf edge cases.
    wchar_t buf[8];
    CHECK(tnm::ValueToHexBuf(L"abc", buf, 4) == 3 && wcscmp(buf, L"abc") == 0);
    wcscpy(buf, L"xxxx");
    CHECK(tnm::ValueToHexBuf(L"abcd", buf, 4) == 0 && buf[0] == L'\0');
    CHECK(tnm::ValueToHexBuf(L"abc", nullptr, 4) == 0);
    CHECK(tnm::ValueToHexBuf(L"abc", buf, 0) == 0);
}

// ---------------------------------------------------------------------------
// Global store: Wh_* API, schema accessors, flush/debounce, writes during shutdown
// ---------------------------------------------------------------------------
static void TestGlobalStore() {
    // Defaults on a missing settings.dat.
    CHECKW(tnm::StorageDir(), g_root + L"\\global");
    CHECKW(tnm::SettingsFilePath(), g_root + L"\\global\\settings.dat");
    CHECK(!FileExists(tnm::SettingsFilePath()));
    CHECK(Wh_GetIntSetting(L"Widget.FontSize") == 12);
    CHECK(Wh_GetIntSetting(L"Widget.Decimals") == -1);
    CHECK(Wh_GetIntSetting(L"History.MonthlyCapGB") == 0);
    CHECK(Wh_GetIntSetting(L"NoSuchKey") == 0);
    PCWSTR sDef = Wh_GetStringSetting(L"Widget.Layout");
    CHECK(sDef && wcscmp(sDef, L"oneLine") == 0);
    Wh_FreeStringSetting(sDef);
    sDef = Wh_GetStringSetting(L"NoSuchKey");
    CHECK(sDef && wcscmp(sDef, L"") == 0);
    Wh_FreeStringSetting(sDef);
    CHECK(TNM_GetIntSettingValue(L"Widget.FontSize") == 12);
    CHECK(TNM_GetIntSettingValue(L"Widget.Layout") == 0);
    CHECKW(TNM_GetStringSettingValue(L"Widget.Layout"), L"oneLine");
    CHECK(TNM_GetStringSettingValue(L"Widget.FontSize").empty());

    // Wrong-type writes are refused.
    CHECK(!TNM_SetIntSetting(L"Widget.Layout", 1));
    CHECK(!TNM_SetStringSetting(L"Widget.FontSize", L"x"));
    CHECK(!TNM_SetIntSetting(L"NoSuchKey", 1));
    CHECK(!TNM_SetStringSetting(L"NoSuchKey", L"x"));

    // Wh_*Value round-trip, small-buffer emulation, missing values.
    CHECK(Wh_GetIntValue(L"v.int", 7) == 7);
    CHECK(Wh_SetIntValue(L"v.int", -42) != 0);
    CHECK(Wh_GetIntValue(L"v.int", 7) == -42);
    wchar_t b[32];
    CHECK(Wh_GetStringValue(L"v.str", b, 32) == 0 && b[0] == L'\0');
    CHECK(Wh_SetStringValue(L"v.str", L"hello") != 0);
    CHECK(Wh_GetStringValue(L"v.str", b, 32) == 5 && wcscmp(b, L"hello") == 0);
    CHECK(Wh_GetStringValue(L"v.str", b, 6) == 5 && wcscmp(b, L"hello") == 0);   // exact fit
    wcscpy(b, L"xxxx");
    CHECK(Wh_GetStringValue(L"v.str", b, 5) == 0 && b[0] == L'\0');             // too small
    CHECK(Wh_GetStringValue(L"v.str", nullptr, 10) == 0);
    CHECK(Wh_GetStringValue(L"v.str", b, 0) == 0);
    CHECK(Wh_SetStringValue(L"v.null", nullptr) != 0);
    CHECK(Wh_GetStringValue(L"v.null", b, 32) == 0 && b[0] == L'\0');
    CHECK(Wh_SetStringValue(L"v.empty", L"") != 0);
    CHECK(Wh_GetStringValue(L"v.empty", b, 32) == 0 && b[0] == L'\0');

    // Mod storage path helper.
    wchar_t sp[MAX_PATH] = {};
    CHECK(Wh_GetModStoragePath(sp, MAX_PATH) > 0);
    CHECKW(std::wstring(sp), g_root + L"\\global");
    CHECK(Wh_GetModStoragePath(sp, 3) == 0);
    CHECK(Wh_GetModStoragePath(nullptr, 10) == 0);

    // Schema + value writes, including multi-line and very long strings.
    std::wstring multi = L"first line\r\nsecond line\nthird \x00AB \x4E2D\x6587 \U0001F600";
    std::wstring huge;
    huge.reserve(150000);
    for (int i = 0; i < 150000; i++) huge.push_back((wchar_t)(0x20 + (i % 0x2500)));
    huge += L"\nend";
    CHECK(TNM_SetIntSetting(L"Widget.FontSize", 15) != 0);
    CHECK(TNM_GetIntSettingValue(L"Widget.FontSize") == 15 && Wh_GetIntSetting(L"Widget.FontSize") == 15);
    CHECK(TNM_SetStringSetting(L"Appearance.TextColor", L"FF8800") != 0);
    CHECKW(TNM_GetStringSettingValue(L"Appearance.TextColor"), L"FF8800");
    PCWSTR sGet = Wh_GetStringSetting(L"Appearance.TextColor");
    CHECK(sGet && wcscmp(sGet, L"FF8800") == 0);
    Wh_FreeStringSetting(sGet);
    CHECK(TNM_SetStringSetting(L"Network.AdapterName", multi.c_str()) != 0);
    CHECK(TNM_SetStringSetting(L"Appearance.FontFamily", huge.c_str()) != 0);
    CHECK(TNM_SetStringSetting(L"Appearance.DownloadColor", L"") != 0);
    // Dirty + debounce: FlushStoreIfDue before the debounce is a no-op, after it writes.
    CHECK(tnm::FlushStoreIfDue(0, 5000) == false);
    CHECK(tnm::FlushStoreIfDue(GetTickCount64() + 6000, 5000) == true);
    CHECK(FileExists(tnm::SettingsFilePath()));
    CHECK(!tnm::FlushStoreIfDue(GetTickCount64() + 12000, 5000));   // nothing dirty

    // Reload the file from scratch: every value identical, corrupt flag clear.
    std::unordered_map<std::wstring, int> in, si;
    std::unordered_map<std::wstring, std::wstring> sr, ss;
    bool corrupt = true;
    CHECK(tnm::LoadSettingsFileInto(tnm::SettingsFilePath(), in, sr, si, ss, corrupt, false));
    CHECK(!corrupt);
    CHECK(si[L"Widget.FontSize"] == 15);
    CHECK(ss[L"Appearance.TextColor"] == L"FF8800");
    CHECK(ss[L"Network.AdapterName"] == multi);
    CHECK(ss[L"Appearance.FontFamily"] == huge);
    CHECK(ss.count(L"Appearance.DownloadColor") && ss[L"Appearance.DownloadColor"].empty());
    CHECK(ss.count(L"Widget.Layout") == 0);   // never written: default not persisted
    CHECK(in[L"v.int"] == -42);
    CHECK(sr[L"v.str"] == L"hello");
    CHECK(sr.count(L"v.null") && sr[L"v.null"].empty());
    CHECK(sr.count(L"v.empty") && sr[L"v.empty"].empty());

    // Multi-line value must not create extra records.
    std::string raw;
    CHECK(ReadFileBytes(tnm::SettingsFilePath(), raw));
    CHECK(raw.rfind("TNM-SETTINGS 1\n", 0) == 0);
    CHECK(raw.find('\0') == std::string::npos);
    int recLines = 0;
    for (char c : raw) recLines += c == '\n';
    int expectLines = 1;
    expectLines += (int)(in.size() + si.size());
    expectLines += (int)(sr.size() + ss.size());
    CHECK(recLines == expectLines);

    // "Write during shutdown": pending dirty writes that were never flushed by the debounce
    // must still land with the final FlushStore the host performs on exit.
    CHECK(TNM_SetIntSetting(L"Widget.CornerRadius", 21) != 0);
    CHECK(TNM_SetStringSetting(L"Network.AdapterName", L"final-value") != 0);
    Wh_SetIntValue(L"late.int", 99);
    CHECK(tnm::FlushStore());
    in.clear(); sr.clear(); si.clear(); ss.clear();
    CHECK(tnm::LoadSettingsFileInto(tnm::SettingsFilePath(), in, sr, si, ss, corrupt, false));
    CHECK(!corrupt && si[L"Widget.CornerRadius"] == 21 && ss[L"Network.AdapterName"] == L"final-value" &&
          in[L"late.int"] == 99);

    // Concurrent writers while the store is being flushed (shutdown flush must never leave a
    // torn or corrupt settings.dat): the final flush captures the last write.
    std::thread writer([] {
        for (int i = 0; i < 400; i++) {
            Wh_SetIntValue(L"v.race", i);
            if ((i % 50) == 0) TNM_SetStringSetting(L"Network.AdapterName", (L"race-" + std::to_wstring(i)).c_str());
        }
    });
    for (int i = 0; i < 30; i++) tnm::FlushStore();
    writer.join();
    CHECK(tnm::FlushStore());
    in.clear(); sr.clear(); si.clear(); ss.clear();
    CHECK(tnm::LoadSettingsFileInto(tnm::SettingsFilePath(), in, sr, si, ss, corrupt, false));
    CHECK(!corrupt);
    CHECK(in[L"v.race"] == 399);
    CHECK(ss[L"Network.AdapterName"] == L"race-350");
    CHECK(!FileExists(tnm::SettingsFilePath() + L".tmp"));
}

// ---------------------------------------------------------------------------
// History import: validators + ImportHistoryCore
// ---------------------------------------------------------------------------
static void Put32(std::string& s, uint32_t v) { s.append((const char*)&v, 4); }
static void Put64(std::string& s, uint64_t v) { s.append((const char*)&v, 8); }
static void PutWStr(std::string& s, const std::wstring& w) {
    Put32(s, (uint32_t)w.size());
    s.append((const char*)w.data(), w.size() * 2);
}

static std::string MakeHistoryBytes(uint32_t v0 = 1, uint32_t v1 = 60, uint32_t v2 = 8640, uint32_t v3 = 9600,
                                    uint32_t v4 = 3660, uint32_t v5 = 2) {
    std::string s = "TNM1";
    Put32(s, v0); Put32(s, v1); Put32(s, v2); Put32(s, v3); Put32(s, v4); Put32(s, v5);
    size_t rings = (size_t)(v1 + v2 + v3 + v4 + (v5 == 2 ? v3 : 0));
    s.resize(28 + 24 * rings);
    for (size_t i = 28; i < s.size(); i += 24) {
        int64_t key = (int64_t)(i / 24);
        uint64_t down = 1000 + i, up = 2000 + i;
        memcpy(&s[i], &key, 8);
        memcpy(&s[i + 8], &down, 8);
        memcpy(&s[i + 16], &up, 8);
    }
    return s;
}

static std::string MakeAppHistoryBytes(uint32_t count = 1, bool garbageTail = false) {
    std::string s = "TNA1";
    Put32(s, count);
    for (uint32_t i = 0; i < count; i++) {
        PutWStr(s, L"app:" + std::to_wstring(i));
        PutWStr(s, L"Friendly Name " + std::to_wstring(i));
        PutWStr(s, L"sub \x00B7 label");
        PutWStr(s, (i == 0) ? L"" : L"C:\\Program Files\\App " + std::to_wstring(i) + L"\\app.exe");
        uint8_t svc = (i % 2) ? 1 : 0;
        s.push_back((char)svc);
        Put32(s, 1);                      // one hour entry
        Put64(s, (uint64_t)(45000000 + i));
        Put64(s, 100 + i);
        Put64(s, 200 + i);
        Put32(s, 1);                      // one day entry
        Put32(s, (uint32_t)(20000 + i));
        Put64(s, 300 + i);
        Put64(s, 400 + i);
    }
    if (garbageTail) s += "JUNK";
    return s;
}

static void TestValidators() {
    std::string h = MakeHistoryBytes();
    CHECK(h.size() == 28 + 24 * (60 + 8640 + 9600 + 3660 + 9600));
    CHECK(tnm::ValidateHistoryBytes(h));
    CHECK(tnm::ValidateHistoryBytes(MakeHistoryBytes(1, 60, 8640, 9600, 3660, 1)) == true);
    CHECK(tnm::ValidateHistoryBytes(MakeHistoryBytes(1, 60, 8640, 9600, 3660, 0)) == true);
    CHECK(!tnm::ValidateHistoryBytes(MakeHistoryBytes(1, 60, 8640, 9600, 3660, 3)));
    CHECK(!tnm::ValidateHistoryBytes(""));
    CHECK(!tnm::ValidateHistoryBytes("TNM1"));
    std::string hs = h.substr(0, 27);
    CHECK(!tnm::ValidateHistoryBytes(hs));
    CHECK(!tnm::ValidateHistoryBytes(h.substr(0, h.size() - 1)));        // truncated
    CHECK(!tnm::ValidateHistoryBytes(h + std::string(1, '\0')));         // extra byte
    std::string hb = h; hb[0] = 'X';
    CHECK(!tnm::ValidateHistoryBytes(hb));                               // bad magic
    CHECK(!tnm::ValidateHistoryBytes(MakeHistoryBytes(2)));              // bad version
    CHECK(!tnm::ValidateHistoryBytes(MakeHistoryBytes(1, 59)));          // bad ring size
    CHECK(!tnm::ValidateHistoryBytes(MakeHistoryBytes(1, 60, 8640, 9600, 3660, 3)));

    std::string a = MakeAppHistoryBytes(1);
    CHECK(tnm::ValidateAppHistoryBytes(a));
    CHECK(tnm::ValidateAppHistoryBytes(MakeAppHistoryBytes(3)));
    CHECK(!tnm::ValidateAppHistoryBytes(MakeAppHistoryBytes(1, true)));  // trailing junk
    CHECK(!tnm::ValidateAppHistoryBytes(""));
    CHECK(!tnm::ValidateAppHistoryBytes("TNA1"));
    CHECK(!tnm::ValidateAppHistoryBytes(std::string("TNA1\0\0\0", 8)));   // <= 8 bytes
    std::string ab = a; ab[1] = 'X';
    CHECK(!tnm::ValidateAppHistoryBytes(ab));                            // bad magic
    CHECK(!tnm::ValidateAppHistoryBytes(a.substr(0, a.size() - 1)));     // truncated
    CHECK(!tnm::ValidateAppHistoryBytes(a.substr(0, 10)));               // short
    // Huge count / huge string length / absurd hour count are rejected without allocating.
    std::string ac = "TNA1";
    Put32(ac, 0xFFFFFFFFu);
    CHECK(!tnm::ValidateAppHistoryBytes(ac));
    std::string al = "TNA1";
    Put32(al, 1);
    Put32(al, 5000);   // first string length > 4096
    CHECK(!tnm::ValidateAppHistoryBytes(al));
    std::string ah = MakeAppHistoryBytes(1);
    // Corrupt the day count of the single record to a huge value: locate by rebuilding.
    {
        std::string x = "TNA1";
        Put32(x, 1);
        PutWStr(x, L"k"); PutWStr(x, L"d"); PutWStr(x, L"s"); PutWStr(x, L"p");
        x.push_back(0);
        Put32(x, 0);            // 0 hours
        Put32(x, 1000000);      // absurd day count
        CHECK(!tnm::ValidateAppHistoryBytes(x));
    }
    (void)ah;
}

static void TestImport() {
    const std::wstring base = g_root + L"\\import";
    MakeDir(base);
    auto fresh = [&](const std::wstring& n) {
        std::wstring d = base + L"\\" + n;
        MakeDir(d);
        return d;
    };
    // Missing source folder / empty folder / same folder.
    tnm::ImportResult r = tnm::ImportHistoryCore(base + L"\\does-not-exist", fresh(L"d_missing"));
    CHECK(r.copied == 0 && !r.historyCopied && !r.appsCopied && !r.error.empty());
    CHECK(r.error.find(L"No Windhawk history files") != std::wstring::npos);
    std::wstring emptySrc = fresh(L"s_empty");
    r = tnm::ImportHistoryCore(emptySrc, fresh(L"d_empty"));
    CHECK(r.copied == 0 && r.error.find(L"No Windhawk history files") != std::wstring::npos);
    std::wstring same = fresh(L"same");
    WriteFileBytes(same + L"\\history.dat", MakeHistoryBytes());
    r = tnm::ImportHistoryCore(same, same + L"\\");   // trailing slash still same folder
    CHECK(r.copied == 0 && r.error.find(L"already this app's data folder") != std::wstring::npos);
    r = tnm::ImportHistoryCore(L"", fresh(L"d_nosrc"));
    CHECK(r.copied == 0 && r.error.find(L"No folder given") != std::wstring::npos);

    // Valid history + valid app history: both copied byte-for-byte, source untouched.
    const std::string goodHist = MakeHistoryBytes();
    const std::string goodApps = MakeAppHistoryBytes(2);
    std::wstring s1 = fresh(L"s_both");
    WriteFileBytes(s1 + L"\\history.dat", goodHist);
    WriteFileBytes(s1 + L"\\app_history.dat", goodApps);
    std::wstring d1 = fresh(L"d_both");
    r = tnm::ImportHistoryCore(s1, d1);
    CHECK(r.copied == 2 && r.historyCopied && r.appsCopied && r.error.empty() && r.note.empty());
    std::string got;
    CHECK(ReadFileBytes(d1 + L"\\history.dat", got) && got == goodHist);
    CHECK(ReadFileBytes(d1 + L"\\app_history.dat", got) && got == goodApps);
    CHECK(ReadFileBytes(s1 + L"\\history.dat", got) && got == goodHist);   // source read-only
    CHECK(!FileExists(d1 + L"\\history.dat.tmp"));

    // Only history present: copied, note mentions the missing app file.
    std::wstring s2 = fresh(L"s_histonly");
    WriteFileBytes(s2 + L"\\history.dat", goodHist);
    std::wstring d2 = fresh(L"d_histonly");
    r = tnm::ImportHistoryCore(s2, d2);
    CHECK(r.copied == 1 && r.historyCopied && !r.appsCopied && r.error.empty());
    CHECK(r.note.find(L"app_history.dat") != std::wstring::npos && r.note.find(L"not imported") != std::wstring::npos);
    CHECK(FileExists(d2 + L"\\history.dat") && !FileExists(d2 + L"\\app_history.dat"));

    // Valid history + garbled app history: only the valid one is copied, note names the bad one.
    std::wstring s3 = fresh(L"s_garbledapps");
    WriteFileBytes(s3 + L"\\history.dat", goodHist);
    WriteFileBytes(s3 + L"\\app_history.dat", "TNA1 with garbage");
    std::wstring d3 = fresh(L"d_garbledapps");
    r = tnm::ImportHistoryCore(s3, d3);
    CHECK(r.copied == 1 && r.historyCopied && !r.appsCopied && r.error.empty());
    CHECK(r.note.find(L"app_history.dat") != std::wstring::npos);
    CHECK(FileExists(d3 + L"\\history.dat") && !FileExists(d3 + L"\\app_history.dat"));

    // Short / truncated / wrong-magic history + truncated app history: nothing copied.
    {
        std::wstring s4 = fresh(L"s_short");
        WriteFileBytes(s4 + L"\\history.dat", goodHist.substr(0, 100));
        WriteFileBytes(s4 + L"\\app_history.dat", goodApps.substr(0, goodApps.size() - 3));
        std::wstring d4 = fresh(L"d_short");
        r = tnm::ImportHistoryCore(s4, d4);
        CHECK(r.copied == 0 && !r.historyCopied && !r.appsCopied);
        CHECK(r.error.find(L"No usable history") != std::wstring::npos);
        CHECK(r.error.find(L"history.dat") != std::wstring::npos);
        CHECK(r.error.find(L"app_history.dat") != std::wstring::npos);
        CHECK(!FileExists(d4 + L"\\history.dat") && !FileExists(d4 + L"\\app_history.dat"));
    }
    {
        std::wstring s5 = fresh(L"s_garbled");
        std::string bad = goodHist; bad[0] = 'Z';
        WriteFileBytes(s5 + L"\\history.dat", bad);
        WriteFileBytes(s5 + L"\\app_history.dat", MakeAppHistoryBytes(1, true));   // trailing junk
        std::wstring d5 = fresh(L"d_garbled");
        r = tnm::ImportHistoryCore(s5, d5);
        CHECK(r.copied == 0 && r.error.find(L"No usable history") != std::wstring::npos);
        CHECK(!FileExists(d5 + L"\\history.dat") && !FileExists(d5 + L"\\app_history.dat"));
    }
    // Only valid app history: arrives without the history file.
    {
        std::wstring s6 = fresh(L"s_appsonly");
        WriteFileBytes(s6 + L"\\app_history.dat", goodApps);
        std::wstring d6 = fresh(L"d_appsonly");
        r = tnm::ImportHistoryCore(s6, d6);
        CHECK(r.copied == 1 && !r.historyCopied && r.appsCopied && r.error.empty());
        CHECK(r.note.find(L"history.dat") != std::wstring::npos);
        CHECK(!FileExists(d6 + L"\\history.dat") && FileExists(d6 + L"\\app_history.dat"));
    }
    // Older history layout (no peak ring, v5 = 1) is accepted.
    {
        std::wstring s7 = fresh(L"s_oldfmt");
        WriteFileBytes(s7 + L"\\history.dat", MakeHistoryBytes(1, 60, 8640, 9600, 3660, 1));
        std::wstring d7 = fresh(L"d_oldfmt");
        r = tnm::ImportHistoryCore(s7, d7);
        CHECK(r.copied == 1 && r.historyCopied && r.error.empty());
    }
    // Empty history file is rejected (0 bytes is not a valid history).
    {
        std::wstring s8 = fresh(L"s_zero");
        WriteFileBytes(s8 + L"\\history.dat", "");
        std::wstring d8 = fresh(L"d_zero");
        r = tnm::ImportHistoryCore(s8, d8);
        CHECK(r.copied == 0 && r.error.find(L"No usable history") != std::wstring::npos);
    }
    // Import into a destination folder that does not exist yet: created.
    {
        std::wstring dst = base + L"\\new_dest";
        r = tnm::ImportHistoryCore(s1, dst);
        CHECK(r.copied == 2 && FileExists(dst + L"\\history.dat") && FileExists(dst + L"\\app_history.dat"));
    }
    // Default Windhawk folder is under ProgramData\Windhawk\...\local@tray-network-meter.
    const std::wstring wh = tnm::DefaultWindhawkStorageDir();
    CHECK(wh.find(L"\\Windhawk\\Engine\\ModsWritable\\mod-storage\\local@tray-network-meter") != std::wstring::npos);
    CHECK(tnm::SameFolder(L"C:\\A\\B\\", L"c:/a/b"));
    CHECK(!tnm::SameFolder(L"C:\\A\\B", L"C:\\A\\BC"));
    CHECKW(tnm::TrimDir(L"C:\\A\\B\\\\"), L"C:\\A\\B");
    CHECKW(tnm::TrimDir(L"\\\\server\\share\\"), L"\\\\server\\share");
}

// ---------------------------------------------------------------------------
// Storage folder resolution: TNM_STORAGE_PATH > portable marker > LOCALAPPDATA
// ---------------------------------------------------------------------------
static void TestStorageDir() {
    wchar_t savedEnv[MAX_PATH] = {};
    DWORD savedLen = GetEnvironmentVariableW(L"TNM_STORAGE_PATH", savedEnv, MAX_PATH);
    const std::wstring exeDir = tnm::ExeDir();
    CHECK(!exeDir.empty());
    const std::wstring marker = exeDir + L"\\portable";
    DeleteFileW(marker.c_str());
    CHECK(!tnm::PortableMode());
    // 1. TNM_STORAGE_PATH (tests/probes) wins over everything.
    CHECKW(tnm::StorageDir(), g_root + L"\\global");
    // 2. Portable marker next to the exe -> <exe folder>\data.
    CHECK(WriteFileBytes(marker, ""));
    CHECK(FileExists(marker));
    CHECK(tnm::PortableMode());
    CHECKW(tnm::StorageDir(), g_root + L"\\global");
    SetEnvironmentVariableW(L"TNM_STORAGE_PATH", nullptr);
    CHECKW(tnm::StorageDir(), exeDir + L"\\data");
    CHECKW(tnm::SettingsFilePath(), exeDir + L"\\data\\settings.dat");
    // 3. No marker -> %LOCALAPPDATA%\TrayNetworkMeter.
    DeleteFileW(marker.c_str());
    CHECK(!tnm::PortableMode());
    wchar_t local[MAX_PATH] = {};
    DWORD localLen = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (localLen > 0 && localLen < MAX_PATH) {
        CHECKW(tnm::StorageDir(), std::wstring(local, localLen) + L"\\TrayNetworkMeter");
        CHECKW(tnm::SettingsFilePath(), std::wstring(local, localLen) + L"\\TrayNetworkMeter\\settings.dat");
    }
    // 4. A directory named "portable" is not the marker.
    CHECK(CreateDirectoryW(marker.c_str(), nullptr) != 0);
    CHECK(!tnm::PortableMode());
    RemoveDirectoryW(marker.c_str());
    // Restore the throwaway store for the remaining tests.
    if (savedLen > 0 && savedLen < MAX_PATH) SetEnvironmentVariableW(L"TNM_STORAGE_PATH", savedEnv);
    CHECKW(tnm::StorageDir(), g_root + L"\\global");
}

static void RemoveTree(const std::wstring& dir) {
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            std::wstring p = dir + L"\\" + fd.cFileName;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveTree(p);
            else DeleteFileW(p.c_str());
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    RemoveDirectoryW(dir.c_str());
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    g_root = std::wstring(tmp) + L"tnm_sa_test_" + std::to_wstring(GetCurrentProcessId());
    RemoveTree(g_root);
    MakeDir(g_root);
    // Every store call below goes to the throwaway folder, never to the real data folder.
    SetEnvironmentVariableW(L"TNM_STORAGE_PATH", (g_root + L"\\global").c_str());
    TestSchemaTable();
    TestStorageDir();
    TestSettingsParsing();
    TestGlobalStore();
    TestValidators();
    TestImport();
    printf("%d passed, %d failed\n", g_pass, g_fail);
    RemoveTree(g_root);
    return g_fail == 0 ? 0 : 1;
}
