// ===========================================================================
// Windhawk tool-mod callbacks & launcher
// ===========================================================================
// Round 17 single-instance hand-off. A newly started pill process signals this named event to
// ask the running pill process (which may be an older build) to exit; the old one cleans up and
// terminates, releasing the "windhawk-tool-mod_" mutex, and the new one takes over.
#ifdef TNM_STANDALONE
// Standalone single-instance hand-off: a newly launched TrayNetworkMeter.exe signals this event
// to ask the running instance to exit cleanly; the host (standalone\tnm_app.inc) owns the watcher.
static const wchar_t* kToolExitEventName = L"Local\\TrayNetworkMeter-exit";
#else
static const wchar_t* kToolExitEventName = L"Local\\windhawk-tool-mod-exit_" WH_MOD_ID;
static HANDLE g_toolExitEvent = nullptr;
#endif
void WhTool_ModUninit();
static void UpdaterThread();  // 38_updater.inc

BOOL WhTool_ModInit() {
    Wh_Log(L"Tray Network Meter starting");
    g_stopRequested.store(false);
    g_uiThreadId.store(0);

    int live = Wh_GetIntValue(L"LiveLayout", -1);
    if (live >= kWidgetLayoutCount) live = (int)WidgetLayout::Stacked;  // old compact index folds into two lines
    if (live >= 0) g_liveLayout.store(live);
    int liveKind = Wh_GetIntValue(L"LiveKind", -1);
    if (liveKind >= 0 && liveKind < kWidgetKindCount) g_liveKind.store(liveKind);
    int liveTheme = Wh_GetIntValue(L"LiveTheme", -1);
    if (liveTheme >= 0 && liveTheme <= 2) g_liveTheme.store(liveTheme);
    g_tab = TabFromPersisted(Wh_GetIntValue(L"LastTab", -1), PopupTab::Today);
    g_pinned.store(Wh_GetIntValue(L"Pinned", 0) != 0);
    {
        int sortMode = Wh_GetIntValue(L"AppsSort", -1);
        if (sortMode >= (int)AppSort::Speed && sortMode <= (int)AppSort::Name) g_appSort = (AppSort)sortMode;
        g_appSortAsc = Wh_GetIntValue(L"AppsSortAsc", 0) != 0;
        int limit = Wh_GetIntValue(L"AppsLimit", 0);
        g_appLimit = (limit == 10 || limit == 25 || limit == 50) ? limit : 0;
        g_appTrendDays = Wh_GetIntValue(L"AppsTrendDays", 7) == 30 ? 30 : 7;
        int pw = Wh_GetIntValue(L"PopupW", 0), ph = Wh_GetIntValue(L"PopupH", 0);
        if (pw >= (int)kPopupMinW && pw <= 4000) g_popupBaseW = pw;
        if (ph >= (int)kPopupMinH && ph <= 4000) g_popupBaseH = ph;
        // Remembered dashboard position (window top-left in 96-DPI units; 0,0 = never dragged).
        int px = Wh_GetIntValue(L"PopupX", 0), py = Wh_GetIntValue(L"PopupY", 0);
        if ((px != 0 || py != 0) && std::abs(px) <= 20000 && std::abs(py) <= 20000) {
            g_popupPosX = px; g_popupPosY = py; g_popupHasPos = true;
        }
    }

    LoadSettings();
    g_history.Init();
    g_appStore.Init();

    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_updaterWakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!g_stopEvent || !g_wakeEvent || !g_updaterWakeEvent) {
        if (g_stopEvent) { CloseHandle(g_stopEvent); g_stopEvent = nullptr; }
        if (g_wakeEvent) { CloseHandle(g_wakeEvent); g_wakeEvent = nullptr; }
        if (g_updaterWakeEvent) { CloseHandle(g_updaterWakeEvent); g_updaterWakeEvent = nullptr; }
        return FALSE;
    }

    try {
        g_uiThread = new std::thread(UiThread);
        g_workerThread = new std::thread(NetworkWorkerThread);
    } catch (...) {
        if (g_workerThread) { if (g_workerThread->joinable()) g_workerThread->join(); delete g_workerThread; g_workerThread = nullptr; }
        SetEvent(g_stopEvent);
        g_stopRequested.store(true);
        DWORD uiThreadId = 0;
        for (int i = 0; i < 200 && (uiThreadId = g_uiThreadId.load()) == 0; i++) Sleep(5);
        if (uiThreadId != 0) PostThreadMessageW(uiThreadId, WM_QUIT, 0, 0);
        if (g_uiThread) { if (g_uiThread->joinable()) g_uiThread->join(); delete g_uiThread; g_uiThread = nullptr; }
        g_uiThreadId.store(0);
        CloseHandle(g_stopEvent); g_stopEvent = nullptr;
        CloseHandle(g_wakeEvent); g_wakeEvent = nullptr;
        CloseHandle(g_updaterWakeEvent); g_updaterWakeEvent = nullptr;
        return FALSE;
    }
    // The updater is optional: if its thread cannot start the app still runs normally.
    try {
        g_updaterThread = new std::thread(UpdaterThread);
    } catch (...) {
        g_updaterThread = nullptr;
    }

#ifndef TNM_STANDALONE
    // Step down when a newer pill process takes over (see Wh_ModInit).
    g_toolExitEvent = CreateEventW(nullptr, TRUE, FALSE, kToolExitEventName);
    if (g_toolExitEvent) {
        std::thread([]() {
            HANDLE ev = g_toolExitEvent;
            if (ev && WaitForSingleObject(ev, INFINITE) == WAIT_OBJECT_0) {
                WhTool_ModUninit();
                ExitProcess(0);
            }
        }).detach();
    }
#endif
    return TRUE;
}

void WhTool_ModUninit() {
    Wh_Log(L"Tray Network Meter stopping");
    g_stopRequested.store(true);
    if (g_stopEvent) SetEvent(g_stopEvent);
    if (g_wakeEvent) SetEvent(g_wakeEvent);

    if (g_workerThread) {
        if (g_workerThread->joinable()) g_workerThread->join();
        delete g_workerThread;
        g_workerThread = nullptr;
    }
    bool updaterStopped = true;
    if (g_updaterThread) {
        // A download in flight is bounded by the WinHTTP timeouts; wait a second for a clean exit
        // and otherwise leave the thread to the process teardown (which happens right after this).
        for (int i = 0; i < 20 && g_updaterRunning.load(); i++) Sleep(50);
        updaterStopped = !g_updaterRunning.load();
        if (updaterStopped) {
            if (g_updaterThread->joinable()) g_updaterThread->join();
        } else {
            g_updaterThread->detach();
        }
        delete g_updaterThread;
        g_updaterThread = nullptr;
    }
    DWORD uiThreadId = 0;
    for (int i = 0; i < 200 && (uiThreadId = g_uiThreadId.load()) == 0; i++) Sleep(5);
    if (uiThreadId != 0) PostThreadMessageW(uiThreadId, WM_QUIT, 0, 0);
    if (g_uiThread) {
        if (g_uiThread->joinable()) g_uiThread->join();
        delete g_uiThread;
        g_uiThread = nullptr;
    }
    g_uiThreadId.store(0);
    if (g_stopEvent) { CloseHandle(g_stopEvent); g_stopEvent = nullptr; }
    if (g_wakeEvent) { CloseHandle(g_wakeEvent); g_wakeEvent = nullptr; }
    if (updaterStopped && g_updaterWakeEvent) { CloseHandle(g_updaterWakeEvent); g_updaterWakeEvent = nullptr; }
}

void WhTool_ModSettingsChanged() {
    LoadSettings();
    if (g_wakeEvent) SetEvent(g_wakeEvent);
    if (g_updaterWakeEvent) SetEvent(g_updaterWakeEvent);
    if (HWND widget = g_hWidget.load()) {
        PostMessageW(widget, APP_WM_SETTINGS, 0, 0);
        PostMessageW(widget, APP_WM_REPOSITION, 0, 0);
        PostMessageW(widget, APP_WM_REFRESH, 0, 0);
    }
    if (HWND popup = g_hPopup.load()) PostMessageW(popup, APP_WM_REFRESH, 0, 0);
}

#ifndef TNM_STANDALONE
// ---- Windhawk host only: launcher, tool-mod process hand-off and entry-point hook ----------
// In the standalone app these disappear: wWinMain (standalone\tnm_app.inc) is the entry point
// and calls WhTool_ModInit / WhTool_ModSettingsChanged / WhTool_ModUninit directly.
bool g_isToolModProcessLauncher;
HANDLE g_toolModProcessMutex;

void WINAPI EntryPoint_Hook() { Wh_Log(L">"); ExitThread(0); }

BOOL Wh_ModInit() {
    DWORD sessionId = 0;
    if (ProcessIdToSessionId(GetCurrentProcessId(), &sessionId) && sessionId == 0) return FALSE;
    // Coexistence: when the standalone app is running, note it once in the Windhawk log. The
    // standalone app asks the user before it starts next to this mod; this pill keeps running.
    if (HANDLE single = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\TrayNetworkMeter-single")) {
        CloseHandle(single);
        Wh_Log(L"Tray Network Meter: standalone TrayNetworkMeter.exe is also running; two pills show and history is recorded separately");
    }
    bool isService = false, isToolModProcess = false, isCurrentToolModProcess = false;
    int argc;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLine(), &argc);
    if (!argv) return FALSE;
    for (int i = 1; i < argc; i++) {
        if (!wcscmp(argv[i], L"-service") || !wcscmp(argv[i], L"-service-start") || !wcscmp(argv[i], L"-service-stop")) { isService = true; break; }
    }
    for (int i = 1; i < argc - 1; i++) {
        if (!wcscmp(argv[i], L"-tool-mod")) {
            isToolModProcess = true;
            if (!wcscmp(argv[i + 1], WH_MOD_ID)) isCurrentToolModProcess = true;
            break;
        }
    }
    LocalFree(argv);
    if (isService) return FALSE;
    if (isCurrentToolModProcess) {
        // Round 17: if an older pill process is running, ask it to step down and wait up to 5 s
        // for it to release the single-instance mutex. A process from an even older build has no
        // hand-off event, so nothing answers, the wait is skipped and this instance exits as before.
        bool askedOld = false;
        if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, kToolExitEventName)) {
            SetEvent(ev);
            CloseHandle(ev);
            askedOld = true;
        }
        g_toolModProcessMutex = nullptr;
        for (int i = 0; i < (askedOld ? 100 : 1) && !g_toolModProcessMutex; i++) {
            HANDLE m = CreateMutex(nullptr, TRUE, L"windhawk-tool-mod_" WH_MOD_ID);
            if (!m) break;
            if (GetLastError() != ERROR_ALREADY_EXISTS) { g_toolModProcessMutex = m; break; }
            CloseHandle(m);
            Sleep(50);
        }
        if (!g_toolModProcessMutex || !WhTool_ModInit()) ExitProcess(1);
        IMAGE_DOS_HEADER* dosHeader = (IMAGE_DOS_HEADER*)GetModuleHandle(nullptr);
        IMAGE_NT_HEADERS* ntHeaders = (IMAGE_NT_HEADERS*)((BYTE*)dosHeader + dosHeader->e_lfanew);
        Wh_SetFunctionHook((BYTE*)dosHeader + ntHeaders->OptionalHeader.AddressOfEntryPoint, (void*)EntryPoint_Hook, nullptr);
        return TRUE;
    }
    if (isToolModProcess) return FALSE;
    g_isToolModProcessLauncher = true;
    return TRUE;
}

void Wh_ModAfterInit() {
    if (!g_isToolModProcessLauncher) return;
    WCHAR currentProcessPath[MAX_PATH];
    DWORD len = GetModuleFileName(nullptr, currentProcessPath, ARRAYSIZE(currentProcessPath));
    if (len == 0 || len == ARRAYSIZE(currentProcessPath)) return;
    WCHAR commandLine[MAX_PATH + 64];
    swprintf_s(commandLine, L"\"%ls\" -tool-mod \"%ls\"", currentProcessPath, WH_MOD_ID);
    HMODULE kernelModule = GetModuleHandle(L"kernelbase.dll");
    if (!kernelModule) kernelModule = GetModuleHandle(L"kernel32.dll");
    if (!kernelModule) return;
    using CreateProcessInternalW_t = BOOL(WINAPI*)(HANDLE, LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES, WINBOOL, DWORD, LPVOID, LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION, PHANDLE);
    auto pCreateProcessInternalW = (CreateProcessInternalW_t)GetProcAddress(kernelModule, "CreateProcessInternalW");
    if (!pCreateProcessInternalW) return;
    STARTUPINFO si{.cb = sizeof(STARTUPINFO), .dwFlags = STARTF_FORCEOFFFEEDBACK};
    PROCESS_INFORMATION pi;
    if (!pCreateProcessInternalW(nullptr, currentProcessPath, commandLine, nullptr, nullptr, FALSE, NORMAL_PRIORITY_CLASS, nullptr, nullptr, &si, &pi, nullptr)) return;
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
}

void Wh_ModSettingsChanged() { if (!g_isToolModProcessLauncher) WhTool_ModSettingsChanged(); }
void Wh_ModUninit() { if (!g_isToolModProcessLauncher) { WhTool_ModUninit(); ExitProcess(0); } }
#endif  // !TNM_STANDALONE

