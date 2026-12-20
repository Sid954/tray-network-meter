// ===========================================================================
// Diagnostics summary (v1.3.0)
// ===========================================================================
// Builds the clipboard summary for Settings > Diagnostics > Copy diagnostics: version, OS,
// tracking state, metered/battery auto-pause, data file status, blocked adapters and the
// tail of diagnostics.log. Lives after the network worker so it can read the live atomics.

static std::wstring UpdateStatusText();                     // 38_updater.inc
static std::wstring UpdateLastCheckedText();                // 38_updater.inc
// ---- diagnostics -------------------------------------------------------------
static std::string ReadFileTailUtf8(const std::wstring& path, DWORD maxBytes) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "";
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0) { CloseHandle(h); return ""; }
    const LONGLONG start = sz.QuadPart > (LONGLONG)maxBytes ? sz.QuadPart - (LONGLONG)maxBytes : 0;
    LARGE_INTEGER li{}; li.QuadPart = start;
    SetFilePointerEx(h, li, nullptr, FILE_BEGIN);
    const DWORD want = (DWORD)(sz.QuadPart - start);
    std::string out((size_t)want, '\0');
    DWORD got = 0;
    const BOOL ok = ReadFile(h, out.data(), want, &got, nullptr);
    CloseHandle(h);
    if (!ok) return "";
    out.resize((size_t)got);
    return out;
}

static std::wstring BuildDiagnosticsText() {
    std::wstring t;
    t += L"Tray Network Meter " + UpdateCurrentVersion();
#ifdef TNM_STANDALONE
    t += L" (standalone)\r\n";
#else
    t += L" (Windhawk mod)\r\n";
#endif
    t += L"Windows ";
    {
        using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
        RTL_OSVERSIONINFOW rv{};
        rv.dwOSVersionInfoSize = sizeof(rv);
        HMODULE nt = GetModuleHandleW(L"ntdll.dll");
        RtlGetVersionFn fn = nt ? (RtlGetVersionFn)(void*)GetProcAddress(nt, "RtlGetVersion") : nullptr;
        if (fn && fn(&rv) == 0) t += std::to_wstring(rv.dwMajorVersion) + L"." + std::to_wstring(rv.dwMinorVersion) + L" build " + std::to_wstring(rv.dwBuildNumber);
        else t += L"unknown build";
        t += L"\r\n";
    }
    Settings set = GetSettings();
    const bool paused = g_paused.load();
    const int reason = g_envPauseReasonA.load();
    t += L"Tracking: " + std::wstring(paused ? L"paused" : L"active");
    if (reason & 1) t += L" (metered connection)";
    if (reason & 2) t += L" (on battery)";
    t += L"\r\n";
    t += L"Metered connection: " + std::wstring(g_meteredConnA.load() ? L"yes" : L"no") + L"  \u00B7  On battery: " +
         std::wstring(g_onBatteryA.load() ? L"yes" : L"no") + L"\r\n";
    t += L"Connected: " + std::wstring(g_connected.load() ? L"yes" : L"no") +
         L"  \u00B7  Down " + FormatSpeed(g_downSpeed.load(), set, false) + L"  \u00B7  Up " +
         FormatSpeed(g_upSpeed.load(), set, false) + L"\r\n";
    if (reason & 1 || reason & 2) {
        const wchar_t* why = (reason & 1) && (reason & 2) ? L"paused because the connection is metered and the PC is on battery"
                              : ((reason & 1) ? L"paused because the connection is metered" : L"paused because the PC is on battery");
        t += L"Auto-pause: "; t += why; t += L"\r\n";
    }
    t += L"Quiet hours: " + std::wstring(QuietHoursActiveNow() ? L"active now" : L"inactive") + L"\r\n";
    t += L"Update status: " + UpdateStatusText() + L"  \u00B7  " + UpdateLastCheckedText() + L"\r\n";
    std::wstring histPath = g_history.FilePath(), appsPath = g_appStore.FilePath();
    t += L"History file: " + (histPath.empty() ? std::wstring(L"(none)") : histPath) +
         L"  \u00B7  backup " + (g_history.HasBackup() ? L"yes" : L"no") + L"\r\n";
    t += L"App history: " + (appsPath.empty() ? std::wstring(L"(none)") : appsPath) +
         L"  \u00B7  backup " + (g_appStore.HasBackup() ? L"yes" : L"no") + L"\r\n";
    const std::vector<std::wstring> blocked = ListBlockedAdapters();
    if (!blocked.empty()) {
        t += L"Blocked adapters: ";
        for (size_t i = 0; i < blocked.size(); i++) { if (i) t += L", "; t += blocked[i]; }
        t += L"\r\n";
    }
    t += L"Diagnostics log: " + std::wstring(g_diagLogA.load() ? L"on" : L"off") + L"\r\n";
    if (!histPath.empty()) {
        const size_t slash = histPath.find_last_of(L"\\/");
        const std::wstring dir = slash == std::wstring::npos ? std::wstring() : histPath.substr(0, slash);
        const std::string tail = ReadFileTailUtf8(dir + L"\\diagnostics.log", 6000);
        if (!tail.empty()) {
            t += L"\r\n--- diagnostics.log (tail) ---\r\n";
            const int wn = MultiByteToWideChar(CP_UTF8, 0, tail.data(), (int)tail.size(), nullptr, 0);
            if (wn > 0) {
                std::wstring w((size_t)wn, L'\0');
                MultiByteToWideChar(CP_UTF8, 0, tail.data(), (int)tail.size(), w.data(), wn);
                t += w;
            }
        } else {
            t += L"\r\n(no diagnostics.log yet; turn on Settings > Diagnostics > Diagnostics log to record events)\r\n";
        }
    }
    return t;
}
