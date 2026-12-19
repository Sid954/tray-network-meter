// Local stand-in for Windhawk's mod API used by the test harness.
// Storage is kept in memory so tests can exercise Wh_Get*/Wh_Set* value calls.
#pragma once
#include <windows.h>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <unordered_map>
#include <mutex>

namespace whstub {
inline std::mutex& Mx() { static std::mutex m; return m; }
inline std::unordered_map<std::wstring, int>& Ints() { static std::unordered_map<std::wstring, int> m; return m; }
inline std::unordered_map<std::wstring, std::wstring>& Strs() { static std::unordered_map<std::wstring, std::wstring> m; return m; }
inline std::unordered_map<std::wstring, int>& SetInts() { static std::unordered_map<std::wstring, int> m; return m; }
inline std::unordered_map<std::wstring, std::wstring>& SetStrs() { static std::unordered_map<std::wstring, std::wstring> m; return m; }
}  // namespace whstub

inline int Wh_GetIntValue(PCWSTR name, int def) {
    std::lock_guard<std::mutex> l(whstub::Mx());
    auto& m = whstub::Ints();
    auto it = m.find(name);
    return it == m.end() ? def : it->second;
}
inline BOOL Wh_SetIntValue(PCWSTR name, int value) {
    std::lock_guard<std::mutex> l(whstub::Mx());
    whstub::Ints()[name] = value;
    return TRUE;
}
inline size_t Wh_GetStringValue(PCWSTR name, PWSTR buf, size_t n) {
    if (!buf || n == 0) return 0;
    std::lock_guard<std::mutex> l(whstub::Mx());
    auto& m = whstub::Strs();
    auto it = m.find(name);
    // Mirrors the real Windhawk engine: a buffer too small for the value gets an empty
    // string and a 0 return, exactly like a missing value.
    if (it == m.end() || it->second.size() > n - 1) { buf[0] = L'\0'; return 0; }
    wcscpy_s(buf, n, it->second.c_str());
    return it->second.size();
}
inline BOOL Wh_SetStringValue(PCWSTR name, PCWSTR value) {
    std::lock_guard<std::mutex> l(whstub::Mx());
    whstub::Strs()[name] = value ? value : L"";
    return TRUE;
}
inline int Wh_GetIntSetting(PCWSTR name, ...) {
    std::lock_guard<std::mutex> l(whstub::Mx());
    auto& m = whstub::SetInts();
    auto it = m.find(name);
    return it == m.end() ? 0 : it->second;
}
inline PCWSTR Wh_GetStringSetting(PCWSTR name, ...) {
    std::lock_guard<std::mutex> l(whstub::Mx());
    auto& m = whstub::SetStrs();
    auto it = m.find(name);
    const wchar_t* v = it == m.end() ? L"" : it->second.c_str();
    size_t len = wcslen(v) + 1;
    wchar_t* copy = (wchar_t*)malloc(len * sizeof(wchar_t));
    memcpy(copy, v, len * sizeof(wchar_t));
    return copy;
}
inline void Wh_FreeStringSetting(PCWSTR s) { free((void*)s); }
inline void Wh_Log(PCWSTR, ...) {}
inline size_t Wh_GetModStoragePath(PWSTR buf, size_t n) {
    if (buf && n > 0) buf[0] = L'\0';
    // The test drivers can point at a real folder through TNM_STORAGE_PATH.
    wchar_t env[MAX_PATH] = {};
    DWORD len = GetEnvironmentVariableW(L"TNM_STORAGE_PATH", env, MAX_PATH);
    if (len == 0 || len >= MAX_PATH || !buf || n <= len) return 0;
    wcscpy_s(buf, n, env);
    return len;
}
inline BOOL Wh_SetFunctionHook(void*, void*, void**) { return FALSE; }
