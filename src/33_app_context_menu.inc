// ---------------------------------------------------------------------------
// App right-click menu (Today > Top Apps, Apps, Daily > Apps, Monthly > Top Apps)
// ---------------------------------------------------------------------------
// Right-clicking an app row opens a menu of actions for that app:
//   Inspect details (opens it in the Apps inspector), Copy name, Copy file path,
//   Copy usage, Open file location, End task (Stop service for a service row), and
//   Block connection / Unblock connection: an outbound Windows Firewall rule for the
//   app's executable, added or removed with one elevation prompt.
#define IDM_APP_INSPECT 301
#define IDM_APP_COPY_NAME 302
#define IDM_APP_COPY_PATH 303
#define IDM_APP_OPEN_LOCATION 304
#define IDM_APP_END_TASK 305
#define IDM_APP_BLOCK 306
#define IDM_APP_COPY_USAGE 307

// Row index under a popup client point inside a list view, or -1 when outside the view / rows.
static int ListRowIndexAtPoint(const RectF& view, float scroll, REAL rowH, int count, const POINT& pt) {
    if (count <= 0 || rowH <= 0.0f || !HitRect(view, pt)) return -1;
    const int idx = (int)floorf(((REAL)pt.y - view.Y + scroll) / rowH);
    return (idx >= 0 && idx < count) ? idx : -1;
}

// The app row under a popup client point in whichever app list is showing, or false.
static bool AppRowAtPoint(HWND hwnd, const POINT& pt, AppRowView& out) {
    if (g_showSettings) return false;
    PopupLayout L = BuildPopupLayout(hwnd);
    REAL rowH = AppRowH(L.s);
    const AppRowView* hit = nullptr;
    if (g_tab == PopupTab::Today && g_todaySubView == 1) {
        rowH = TodayAppRowH(L.s);
        const int idx = ListRowIndexAtPoint(L.todayListView, g_anim.scrollToday, rowH, (int)L.todayApps.size(), pt);
        if (idx >= 0) hit = &L.todayApps[(size_t)idx];
    } else if (g_tab == PopupTab::Apps) {
        const int idx = ListRowIndexAtPoint(L.appListView, g_anim.scrollApps, rowH, (int)L.appRows.size(), pt);
        if (idx >= 0) hit = &L.appRows[(size_t)idx];
    } else if (g_tab == PopupTab::Daily && g_dailySubView == 1) {
        const int idx = ListRowIndexAtPoint(L.dailyListView, g_anim.scrollDaily, rowH, (int)L.dailyApps.size(), pt);
        if (idx >= 0) hit = &L.dailyApps[(size_t)idx];
    } else if (g_tab == PopupTab::Monthly && g_monthlySubView == 1) {
        const int idx = ListRowIndexAtPoint(L.monthlyListView, g_anim.scrollMonthly, rowH, (int)L.monthlyApps.size(), pt);
        if (idx >= 0) hit = &L.monthlyApps[(size_t)idx];
    }
    if (!hit) return false;
    out = *hit;
    return true;
}

static std::wstring FirewallRuleNameForApp(const std::wstring& key) {
    return std::wstring(kFirewallRulePrefix) + key;
}

// One line describing the row's usage in the timeframe the list is showing.
static std::wstring BuildAppUsageSummary(const AppRowView& app) {
    std::wstring s = app.displayName.empty() ? app.key : app.displayName;
    if (!app.subLabel.empty()) s += L" (" + app.subLabel + L")";
    s += L" \u2014 down " + FormatBytes(app.periodFlow.down) + L", up " + FormatBytes(app.periodFlow.up) +
         L", total " + FormatBytes(app.periodFlow.Total());
    return s;
}

// Builds the action menu for one app row. Returns false when the menu cannot be created.
static bool BuildAppMenu(HMENU menu, const AppRowView& app) {
    if (!menu) return false;
    const bool isSys = app.key == L"svc:system";
    const bool isPidKey = app.key.rfind(L"app:pid_", 0) == 0 || app.key.rfind(L"pid_", 0) == 0;
    const bool hasPath = !app.exePath.empty() && !isPidKey;
    const bool blocked = IsAppBlocked(app.key);
    const bool canEnd = isSys ? false : (app.isService ? true : !app.key.empty());
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, app.displayName.empty() ? app.key.c_str() : app.displayName.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_APP_INSPECT, L"Inspect details");
    AppendMenuW(menu, MF_STRING, IDM_APP_COPY_NAME, L"Copy name");
    AppendMenuW(menu, MF_STRING | (hasPath ? 0 : MF_GRAYED), IDM_APP_COPY_PATH, L"Copy file path");
    AppendMenuW(menu, MF_STRING, IDM_APP_COPY_USAGE, L"Copy usage");
    AppendMenuW(menu, MF_STRING | (hasPath ? 0 : MF_GRAYED), IDM_APP_OPEN_LOCATION, L"Open file location");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (canEnd ? 0 : MF_GRAYED), IDM_APP_END_TASK, app.isService ? L"Stop service" : L"End task");
    // Blocking is offered only for an app with a known executable. A service row usually points at a
    // shared host (svchost.exe), and a firewall block on that path would cut unrelated services too.
    if (!app.isService && !isSys) {
        AppendMenuW(menu, MF_STRING | (hasPath ? 0 : MF_GRAYED), IDM_APP_BLOCK,
                    blocked ? L"Unblock connection" : L"Block connection");
    }
    return true;
}

static bool CopyTextToClipboard(const std::wstring& text) {
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    bool ok = false;
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
        if (void* dst = GlobalLock(mem)) {
            memcpy(dst, text.c_str(), bytes);
            GlobalUnlock(mem);
            if (SetClipboardData(CF_UNICODETEXT, mem)) { ok = true; mem = nullptr; }
        }
        if (mem) GlobalFree(mem);
    }
    CloseClipboard();
    return ok;
}

static void OpenAppFileLocation(const AppRowView& app) {
    if (app.exePath.empty()) return;
    std::wstring args = L"/select,\"" + app.exePath + L"\"";   // if the file is gone Explorer opens its folder
    if (GetFileAttributesW(app.exePath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        const size_t p = app.exePath.find_last_of(L"\\/");
        if (p != std::wstring::npos) args = L"\"" + app.exePath.substr(0, p) + L"\"";
    }
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

// Ends every running process of an app row ("app:<exe>" or "app:pid_<n>"). Returns how many were
// terminated; when none were, err says why (not running, access denied, protected row).
static int EndAppProcesses(const AppRowView& app, std::wstring& err) {
    err.clear();
    if (app.isService) { err = L"Use Stop service for service rows"; return 0; }
    std::wstring exe = app.key.rfind(L"app:", 0) == 0 ? app.key.substr(4) : std::wstring();
    if (exe.empty() && !app.exePath.empty()) {
        const size_t p = app.exePath.find_last_of(L"\\/");
        if (p != std::wstring::npos) exe = app.exePath.substr(p + 1);
    }
    if (exe.empty()) { err = L"This row has no process to end"; return 0; }
#ifdef TNM_STANDALONE
    // Explorer hosts the taskbar this app docks its pill into; ending it would take the
    // taskbar (and the pill) down with it, so it is never ended from here.
    if (_wcsicmp(exe.c_str(), L"explorer.exe") == 0) { err = L"Explorer runs the taskbar, so it can't be ended from here"; return 0; }
#else
    // Explorer hosts this mod (and the taskbar), so it is never ended from here.
    if (_wcsicmp(exe.c_str(), L"explorer.exe") == 0) { err = L"Explorer can't be ended from here"; return 0; }
#endif
    const DWORD self = GetCurrentProcessId();
    int ended = 0;
    bool denied = false;
    if (exe.rfind(L"pid_", 0) == 0) {
        const DWORD pid = (DWORD)wcstoul(exe.c_str() + 4, nullptr, 10);
        if (pid <= 4) { err = L"Protected process"; return 0; }
        if (pid == self) { err = L"That is this process"; return 0; }
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (h) {
            if (TerminateProcess(h, 1)) ended++;
            else denied = true;
            CloseHandle(h);
        } else denied = true;
    } else {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W pe{};
            pe.dwSize = sizeof(pe);
            if (Process32FirstW(snap, &pe)) {
                do {
                    if (pe.th32ProcessID <= 4 || pe.th32ProcessID == self) continue;
                    if (_wcsicmp(pe.szExeFile, exe.c_str()) != 0) continue;
                    HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
                    if (!h) { denied = true; continue; }
                    if (TerminateProcess(h, 1)) ended++;
                    else denied = true;
                    CloseHandle(h);
                } while (Process32NextW(snap, &pe));
            }
            CloseHandle(snap);
        }
    }
    if (ended == 0) err = denied ? L"Couldn't end it (access denied or protected process)" : L"It isn't running";
    return ended;
}

// Stops the Windows service behind a service row ("svc:<name>").
static bool StopAppService(const AppRowView& app, std::wstring& err) {
    err.clear();
    if (app.key.rfind(L"svc:", 0) != 0 || app.key == L"svc:system") { err = L"This row has no service to stop"; return false; }
    const std::wstring name = app.key.substr(4);
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) { err = L"Couldn't open the service manager"; return false; }
    SC_HANDLE svc = OpenServiceW(scm, name.c_str(), SERVICE_STOP | SERVICE_QUERY_STATUS);
    bool ok = false;
    if (!svc) {
        err = L"Couldn't stop " + app.displayName + L" (access denied)";
    } else {
        SERVICE_STATUS st{};
        if (ControlService(svc, SERVICE_CONTROL_STOP, &st)) ok = true;
        else if (GetLastError() == ERROR_SERVICE_NOT_ACTIVE) err = L"The service isn't running";
        else err = L"Couldn't stop " + app.displayName + L" (access denied)";
        CloseServiceHandle(svc);
    }
    CloseServiceHandle(scm);
    return ok;
}

// PowerShell script that (re)creates or removes the outbound block rule for one executable.
static std::wstring BuildFirewallRuleScript(const std::wstring& ruleName, const std::wstring& exePath, bool add) {
    std::wstring s = L"$ErrorActionPreference = 'Stop'\n";
    s += L"$rule = '" + EscapePwshSingleQuoted(ruleName) + L"'\n";
    s += L"Remove-NetFirewallRule -DisplayName $rule -ErrorAction SilentlyContinue\n";
    if (add) {
        s += L"New-NetFirewallRule -DisplayName $rule -Direction Outbound -Program '" + EscapePwshSingleQuoted(exePath) +
             L"' -Action Block -Profile Any -Enabled True | Out-Null\n";
    }
    s += L"exit 0\n";
    return s;
}

// Runs a PowerShell script elevated and hidden (same pattern as GrantEtwAccess) and waits for it.
// Returns true when the script process ran and exited with code 0; canceled is set when the
// elevation prompt was dismissed or could not be shown.
static bool RunElevatedPowerShell(const std::wstring& script, DWORD timeoutMs, bool& canceled) {
    canceled = false;
    const std::wstring encoded = Base64EncodeUtf16(script);
    WCHAR psExe[MAX_PATH] = L"powershell.exe";
    WCHAR candidate[MAX_PATH] = {};
    if (ExpandEnvironmentStringsW(L"%SystemRoot%\\System32\\WindowsPowerShell\\v1.0\\powershell.exe", candidate, ARRAYSIZE(candidate)) &&
        candidate[0] && GetFileAttributesW(candidate) != INVALID_FILE_ATTRIBUTES) {
        wcscpy_s(psExe, candidate);
    }
    const std::wstring params = L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -EncodedCommand " + encoded;
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.lpVerb = L"runas";
    sei.lpFile = psExe;
    sei.lpParameters = params.c_str();
    sei.nShow = SW_HIDE;
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    g_inModalDialog.store(true);
    const BOOL launched = ShellExecuteExW(&sei);
    bool ok = false;
    if (launched && sei.hProcess) {
        if (WaitForSingleObject(sei.hProcess, timeoutMs) == WAIT_OBJECT_0) {
            DWORD code = 1;
            ok = GetExitCodeProcess(sei.hProcess, &code) && code == 0;
        }
        CloseHandle(sei.hProcess);
    }
    g_inModalDialog.store(false);
    if (HWND popup = g_hPopup.load()) SetForegroundWindow(popup);
    canceled = !launched;
    return ok;
}

// Adds or removes the outbound firewall block for one app row. The blocked-app list changes only
// after the elevated script reports success, so the "Blocked" tag never claims a rule that is not there.
static void SetAppBlockedByFirewall(HWND hwnd, const AppRowView& app, bool block) {
    if (app.exePath.empty()) { TriggerToast(hwnd, L"No executable path recorded for this app", false); return; }
    bool canceled = false;
    const bool ok = RunElevatedPowerShell(BuildFirewallRuleScript(FirewallRuleNameForApp(app.key), app.exePath, block), 20000, canceled);
    if (ok) {
        SetAppBlockedKey(app.key, block);
        TriggerToast(hwnd, block ? (L"Blocked outbound connections for " + app.displayName) : (L"Unblocked " + app.displayName));
    } else {
        TriggerToast(hwnd, canceled ? L"Elevation cancelled \u00B7 nothing changed"
                                    : (block ? L"Could not add the firewall rule" : L"Could not remove the firewall rule"), false);
    }
}

// Opens the Apps inspector on one app (used by "Inspect details").
static void OpenAppInspector(HWND hwnd, const std::wstring& key) {
    if (g_showSettings) { CommitSettingsEdit(false); g_showSettings = false; g_setHoverRow = -1; g_setHoverPart = -1; g_setDragRow = -1; }
    g_selectedAppKey = key;
    g_hoverBucket = -1;
    g_anim.appChartReveal = 0.0f; ResetSpring(AC_APP_CHART_REVEAL);
    if (g_tab != PopupTab::Apps) SwitchPopupTab(hwnd, PopupTab::Apps);
    else { StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE); }
}

// Runs one app-menu action. Kept separate from the menu so the harness can exercise every
// action that does not need a real firewall rule or an elevation prompt.
static void RunAppCommand(HWND hwnd, int cmd, const AppRowView& app) {
    switch (cmd) {
        case IDM_APP_INSPECT:
            OpenAppInspector(hwnd, app.key);
            break;
        case IDM_APP_COPY_NAME: {
            const bool ok = CopyTextToClipboard(app.displayName);
            TriggerToast(hwnd, ok ? (L"Copied name: " + app.displayName) : L"Couldn't copy to the clipboard", ok);
            break;
        }
        case IDM_APP_COPY_PATH:
            if (app.exePath.empty()) TriggerToast(hwnd, L"No file path recorded for this row", false);
            else TriggerToast(hwnd, CopyTextToClipboard(app.exePath) ? L"Copied file path" : L"Couldn't copy to the clipboard");
            break;
        case IDM_APP_COPY_USAGE:
            TriggerToast(hwnd, CopyTextToClipboard(BuildAppUsageSummary(app)) ? L"Copied usage" : L"Couldn't copy to the clipboard");
            break;
        case IDM_APP_OPEN_LOCATION:
            if (app.exePath.empty()) TriggerToast(hwnd, L"No file path recorded for this row", false);
            else OpenAppFileLocation(app);
            break;
        case IDM_APP_END_TASK: {
            std::wstring err;
            if (app.isService) {
                if (StopAppService(app, err)) TriggerToast(hwnd, L"Stopping " + app.displayName + L"\u2026");
                else TriggerToast(hwnd, err.empty() ? L"Couldn't stop the service" : err, false);
            } else {
                const int n = EndAppProcesses(app, err);
                if (n > 0) {
                    wchar_t b[160];
                    swprintf(b, 160, L"Ended %d process%ls of %ls", n, n == 1 ? L"" : L"es", app.displayName.c_str());
                    TriggerToast(hwnd, b);
                } else {
                    TriggerToast(hwnd, err.empty() ? L"Couldn't end the task" : err, false);
                }
            }
            break;
        }
        case IDM_APP_BLOCK:
            SetAppBlockedByFirewall(hwnd, app, !IsAppBlocked(app.key));
            break;
        default:
            break;
    }
    if (hwnd) { StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE); }
}

static void ShowAppContextMenu(HWND hwnd, const AppRowView& app, POINT screenPt) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    BuildAppMenu(menu, app);
    g_inModalDialog.store(true);
    SetForegroundWindow(hwnd);
    const UINT cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RETURNCMD | TPM_NONOTIFY,
                                    screenPt.x, screenPt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    g_inModalDialog.store(false);
    if (cmd) RunAppCommand(hwnd, (int)cmd, app);
}

static void HandlePopupClick(HWND hwnd, int x, int y) {
    POINT pt{x, y};
    if (OverlayOpen()) {
        // Any click dismisses the welcome card / shortcut sheet.
        g_showShortcuts = false;
        if (g_showWelcome) { g_showWelcome = false; Wh_SetIntValue(L"UI.FirstRun", 0); }
        StartPopupAnim(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    PopupLayout L = BuildPopupLayout(hwnd);

    // A pinned graph card stays open until the user clicks the same bucket again, picks another
    // range, or clicks anywhere else in the dashboard.
    {
        bool pinUi = g_tab == PopupTab::Today && !g_showSettings && HitRect(L.todayPlot, pt);
        for (int i = 0; i < kTodayRangeCount && !pinUi; i++)
            if (g_tab == PopupTab::Today && !g_showSettings && HitRect(L.todayRange[i], pt)) pinUi = true;
        if (g_pinnedBucket >= 0 && !pinUi) { g_pinnedBucket = -1; g_anim.crosshairSeeded = false; StartPopupAnim(hwnd); }
    }

    // Round 18: Pin and Close are back in the header next to Pause and Settings. Theme stays in Settings.
    if (HitRect(L.pinBtn, pt)) { TogglePinned(hwnd); StartPopupAnim(hwnd); return; }
    if (HitRect(L.closeBtn, pt)) { ClosePopupByUser(); return; }
    if (HitRect(L.pauseBtn, pt)) {
        bool paused = !g_paused.load();
        g_paused.store(paused);
        if (g_wakeEvent) SetEvent(g_wakeEvent);
        if (HWND widget = g_hWidget.load()) PaintWidget(widget);
        TriggerToast(hwnd, paused ? L"Tracking paused" : L"Tracking resumed");
        InvalidateRect(hwnd, nullptr, FALSE);
        return;
    }
    if (HitRect(L.sourcePill, pt)) { ShowPopupSourceMenu(hwnd, L.sourcePill); return; }

    if (g_showSettings) {
        if (HitRect(L.settingsBtn, pt) || HitRect(L.setBackBtn, pt)) { CloseSettingsPage(hwnd); return; }
        for (int i = 0; i < kPopupTabCount; i++) if (HitRect(L.tabs[i], pt)) { SwitchPopupTab(hwnd, (PopupTab)i); return; }
        const std::wstring& searchShown = g_setEdit == kEditSearch ? g_setEditBuf : g_setSearch;
        if (HitRect(L.setSearchClear, pt) && !searchShown.empty()) {
            if (g_setEdit == kEditSearch) { g_setEditBuf.clear(); g_setSearch.clear(); }
            else g_setSearch.clear();
            g_anim.scrollSettings = 0.0f; g_anim.targetScrollSettings = 0.0f;
            g_anim.caretOn = true; g_anim.caretTimer = 0.53f;
            StartPopupAnim(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (HitRect(L.setSearch, pt)) {
            CommitSettingsEdit(false);
            g_setEdit = kEditSearch; g_setEditBuf = g_setSearch;
            g_anim.caretOn = true; g_anim.caretTimer = 0.0f;
            StartPopupAnim(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        UiPrefs p = GetUiPrefs();
        SettingsLayout S = BuildSettingsLayout(L, p, g_anim.scrollSettings);
        for (const SetHit& h : S.hits) {
            if (!HitRect(h.r, pt)) continue;
            if (g_setEdit != kEditNone && g_setEdit != kEditSearch) CommitSettingsEdit(true);
            if (h.row >= 0 && h.row < (int)S.rows.size()) {
                const SetRow& row = S.rows[h.row];
                if (h.part == 0 && row.ctl == CTL_SLIDER && !row.disabled) {
                    g_setDragRow = h.row; g_setDragTrack = h.r;
                    SetCapture(hwnd);
                }
                HandleSettingsHit(hwnd, L, S, h, pt.x);
            }
            StartPopupAnim(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (g_setEdit != kEditNone) { CommitSettingsEdit(false); StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE); }
        return;
    }

    if (HitRect(L.settingsBtn, pt)) { OpenSettingsPage(hwnd); return; }
    if (HitRect(L.exportBtn, pt)) {
        std::wstring path, fileName;
        if (ExportCsv(&path, &fileName)) TriggerToast(hwnd, L"Saved " + fileName + L" to Downloads", true);
        else TriggerToast(hwnd, L"Could not write CSV to Downloads", false);
        return;
    }
    if (HitRect(L.resetBtn, pt)) {
        g_pinnedBucket = -1;
        RequestReset(1);
        if (g_wakeEvent) SetEvent(g_wakeEvent);
        TriggerToast(hwnd, L"Today's usage cleared", true);
        return;
    }

    for (int i = 0; i < kPopupTabCount; i++) {
        if (HitRect(L.tabs[i], pt)) { SwitchPopupTab(hwnd, (PopupTab)i); return; }
    }

    if (g_tab == PopupTab::Today) {
        for (int i = 0; i < kTodayRangeCount; i++) {
            if (!HitRect(L.todayRange[i], pt)) continue;
            if (g_todayRange != i) {
                g_todayRange = i; g_hoverBucket = -1; g_pinnedBucket = -1;
                g_anim.crosshairSeeded = false; g_anim.hoverAlpha = 0.0f;
                StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
            }
            return;
        }
        if (HitRect(L.todayPlot, pt)) {
            const int count = TodayRangeCount(g_todayRange);
            const int idx = ClampInt((int)(((REAL)pt.x - L.todayPlot.X) / std::max<REAL>(1.0f, L.todayPlot.Width) * count), 0, count - 1);
            if (g_pinnedBucket == idx) g_pinnedBucket = -1;
            else {
                g_pinnedBucket = idx;
                g_hoverCursorX = (REAL)pt.x; g_hoverCursorY = (REAL)pt.y;
            }
            StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (HitRect(L.todaySub0, pt) && g_todaySubView != 0) { g_todaySubView = 0; g_hoverRow = -1; g_anim.targetScrollToday = 0; StartPopupAnim(hwnd); return; }
        if (HitRect(L.todaySub1, pt) && g_todaySubView != 1) { g_todaySubView = 1; g_hoverRow = -1; g_anim.targetScrollToday = 0; StartPopupAnim(hwnd); return; }
        if (g_todaySubView == 1 && HitRect(L.todayListView, pt)) {
            int idx = (int)(((REAL)pt.y - L.todayListView.Y + g_anim.scrollToday) / TodayAppRowH(L.s));
            if (idx >= 0 && idx < (int)L.todayApps.size()) SelectAppAndInspect(hwnd, L.todayApps[idx].key);
            return;
        }
    } else if (g_tab == PopupTab::Apps) {
        if (L.showGrantBanner && !L.grantNeedsRelogon && HitRect(L.grantBtn, pt)) {
            if (L.grantIsRetry) {
                g_retryEtw.store(true);
                if (g_wakeEvent) SetEvent(g_wakeEvent);
            } else {
                GrantEtwAccess(hwnd);
            }
            return;
        }
        if (L.hasInspector && HitRect(L.appInspClose, pt)) { g_selectedAppKey.clear(); g_hoverBucket = -1; StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE); return; }
        for (int i = 0; i < 2; i++) if (L.hasInspector && HitRect(L.appTrend[i], pt)) {
            const int days = i == 0 ? 7 : 30;
            if (g_appTrendDays != days) {
                g_appTrendDays = days;
                Wh_SetIntValue(L"AppsTrendDays", days);
                g_anim.appChartReveal = 0.0f; ResetSpring(AC_APP_CHART_REVEAL);
                g_hoverBucket = -1;   // slot count changes, so drop the old day index
                StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
            }
            return;
        }
        for (int i = 0; i < 3; i++) if (HitRect(L.appFilters[i], pt)) { g_appFilter = (AppFilter)i; g_anim.targetScrollApps = 0; StartPopupAnim(hwnd); return; }
        for (int i = 0; i < 4; i++) if (HitRect(L.appTfs[i], pt)) {
            g_appTimeframe = (AppTimeframe)i;
            g_appSort = (g_appTimeframe == AppTimeframe::Live) ? AppSort::Speed : AppSort::Total;
            g_appSortAsc = false;
            g_anim.targetScrollApps = 0; StartPopupAnim(hwnd); return;
        }
        for (int i = 0; i < 4; i++) if (L.appLims[i].Width > 0 && HitRect(L.appLims[i], pt)) {
            g_appLimit = kAppLimitOptions[i];
            Wh_SetIntValue(L"AppsLimit", g_appLimit);
            g_anim.targetScrollApps = 0.0f; StartPopupAnim(hwnd); return;
        }
        if (HitRect(L.appColName, pt)) { ToggleAppSort(hwnd, HIT_APP_SORT_NAME); return; }
        if (HitRect(L.appColDown, pt)) { ToggleAppSort(hwnd, HIT_APP_SORT_DOWN); return; }
        if (HitRect(L.appColUp, pt)) { ToggleAppSort(hwnd, HIT_APP_SORT_UP); return; }
        if (HitRect(L.appColTotal, pt)) { ToggleAppSort(hwnd, HIT_APP_SORT_TOTAL); return; }
        if (HitRect(L.appListView, pt)) {
            int idx = (int)(((REAL)pt.y - L.appListView.Y + g_anim.scrollApps) / AppRowH(L.s));
            if (idx >= 0 && idx < (int)L.appRows.size()) SelectAppAndInspect(hwnd, L.appRows[idx].key);
            return;
        }
    } else if (g_tab == PopupTab::Daily) {
        static const int kRangeValues[4] = {7, 30, 90, 0};
        for (int i = 0; i < 4; i++) {
            if (HitRect(L.dailyRange[i], pt)) { g_dailyRange = kRangeValues[i]; g_anim.targetScrollDaily = 0.0f; g_dailyScrolledDay = -1; StartPopupAnim(hwnd); return; }
        }
        if (HitRect(L.dailySub0, pt) && g_dailySubView != 0) { g_dailySubView = 0; g_hoverRow = -1; g_anim.targetScrollDaily = 0; StartPopupAnim(hwnd); return; }
        if (HitRect(L.dailySub1, pt) && g_dailySubView != 1) { g_dailySubView = 1; g_hoverRow = -1; g_anim.targetScrollDaily = 0; StartPopupAnim(hwnd); return; }
        if (HitRect(L.dailyListView, pt)) {
            if (g_dailySubView == 1) {
                int idx = (int)(((REAL)pt.y - L.dailyListView.Y + g_anim.scrollDaily) / AppRowH(L.s));
                if (idx >= 0 && idx < (int)L.dailyApps.size()) SelectAppAndInspect(hwnd, L.dailyApps[idx].key);
            } else {
                int idx = (int)(((REAL)pt.y - L.dailyListView.Y + g_anim.scrollDaily) / PeriodRowH(L.s));
                if (idx >= 0 && idx < (int)L.dailyDays.size() && g_selectedDay != L.dailyDays[idx]) {
                    g_selectedDay = L.dailyDays[idx]; g_hoverBucket = -1; g_anim.chartReveal = 0.0f; ResetSpring(AC_CHART_REVEAL); StartPopupAnim(hwnd);
                }
            }
            return;
        }
    } else if (g_tab == PopupTab::Monthly) {
        if (HitRect(L.monthlySub0, pt) && g_monthlySubView != 0) { g_monthlySubView = 0; g_hoverRow = -1; g_anim.targetScrollMonthly = 0; StartPopupAnim(hwnd); return; }
        if (HitRect(L.monthlySub1, pt) && g_monthlySubView != 1) { g_monthlySubView = 1; g_hoverRow = -1; g_anim.targetScrollMonthly = 0; StartPopupAnim(hwnd); return; }
        if (g_monthlySubView == 1 && HitRect(L.monthlyPrev, pt)) { StepMonthlyMonth(-1); g_hoverRow = -1; g_anim.targetScrollMonthly = 0; g_anim.scrollMonthly = 0; StartPopupAnim(hwnd); return; }
        if (g_monthlySubView == 1 && HitRect(L.monthlyNext, pt)) { StepMonthlyMonth(1); g_hoverRow = -1; g_anim.targetScrollMonthly = 0; g_anim.scrollMonthly = 0; StartPopupAnim(hwnd); return; }
        if (g_monthlySubView == 1 && HitRect(L.monthlyListView, pt)) {
            int idx = (int)(((REAL)pt.y - L.monthlyListView.Y + g_anim.scrollMonthly) / AppRowH(L.s));
            if (idx >= 0 && idx < (int)L.monthlyApps.size()) SelectAppAndInspect(hwnd, L.monthlyApps[idx].key);
            return;
        }
    } else {
        // Speed tab: sub-view switch, Run/Cancel for the selected tester, Test all, Ping all,
        // connections, tester rows.
        if (HitRect(L.speedSub0, pt) && g_speedSubView != 0) {
            g_speedSubView = 0; g_hoverRow = -1; StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (HitRect(L.speedSub1, pt) && g_speedSubView != 1) {
            g_speedSubView = 1; g_hoverRow = -1; StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (HitRect(L.speedSub2, pt) && g_speedSubView != 2) {
            g_speedSubView = 2; g_hoverRow = -1; StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (HitRect(L.speedShareBtn, pt)) {
            const std::wstring txt = SpeedShareText();
            if (!txt.empty()) {
                if (CopyTextToClipboard(hwnd, txt)) TriggerToast(hwnd, L"Speed result copied to clipboard");
                else TriggerToast(hwnd, L"Could not copy the result", false);
            } else TriggerToast(hwnd, L"Run a speed test first", false);
            StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (HitRect(L.speedHistClear, pt)) {
            if (!g_speedRunning.load() && !SpeedGetHistory().empty()) {
                SpeedClearHistory();
                g_anim.scrollSpeedHist = 0.0f; g_anim.targetScrollSpeedHist = 0.0f;
                StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
            }
            return;
        }
        if (HitRect(L.speedRunBtn, pt)) {
            // A refused start (rate-limit cooldown, repeat gap) leaves a note in the header, so
            // repaint either way.
            if (!g_speedRunning.load()) StartSpeedJob(SPEED_JOB_SINGLE, SpeedGetSelectedSrc());
            else CancelSpeedTest();
            StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        // Test all lives on the Speed testers sub-tab, Ping all on the Ping testers sub-tab.
        if ((g_speedSubView == 0 && HitRect(L.speedAllBtn, pt)) || (g_speedSubView == 1 && HitRect(L.speedPingBtn, pt))) {
            if (!g_speedRunning.load()) {
                // Ctrl+click on "Test all" forces every tester to be measured again (drops the old results first).
                if (g_speedSubView == 0) StartSpeedJob(SPEED_JOB_ALL, SpeedGetSelectedSrc(), (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0);
                else StartSpeedJob(SPEED_JOB_LATENCY, SpeedGetSelectedSrc());
                StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
            }
            return;
        }
        if (!g_speedRunning.load() && (HitRect(L.speedConnL, pt) || HitRect(L.speedConnR, pt))) {
            UiPrefs p = GetUiPrefs();
            int idx = OptionIndex(kSpeedConnOptions, 4, p.speedConnections);
            idx = (idx + (HitRect(L.speedConnL, pt) ? 3 : 1)) % 4;
            p.speedConnections = kSpeedConnOptions[idx];
            ApplyUiPrefs(p, true);
            StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
            return;
        }
        if (g_speedSubView == 0 && HitRect(L.speedView, pt)) {
            REAL cy = (REAL)pt.y - L.speedView.Y + g_anim.scrollSpeed - L.speedHeaderH;
            if (cy >= 0.0f) {
                int pos = (int)floorf(cy / std::max<REAL>(1.0f, L.speedTesterRowH));
                const std::vector<int> order = SpeedSortedTesterOrder(SpeedGetTesters());
                if (pos >= 0 && pos < (int)order.size()) {
                    const int idx = order[(size_t)pos];
                    if (idx != SpeedGetSelectedSrc()) {
                        g_speedSelectedSrc = idx;
                        Wh_SetStringValue(L"UI.SpeedSource", kSpeedSources[idx].id);
                        StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
            }
            return;
        }
    }
}

static void HandlePopupMouseMove(HWND hwnd, int x, int y) {
    POINT pt{x, y};
    PopupLayout L = BuildPopupLayout(hwnd);
    HitId hit = PopupHitTest(L, pt);
    bool needAnim = false;
    if (hit != g_hoveredHit) { g_hoveredHit = hit; needAnim = true; }

    if (g_showSettings) {
        if (g_setDragRow >= 0) {
            UiPrefs p = GetUiPrefs();
            SettingsLayout S = BuildSettingsLayout(L, p, g_anim.scrollSettings);
            if (g_setDragRow < (int)S.rows.size()) {
                const SetRow& r = S.rows[g_setDragRow];
                SetSliderValue(p, r, SliderValueFromX(r, g_setDragTrack, x, L.s));
                ApplyUiPrefs(p, false);
                ApplyPopupOpacityNow(hwnd);  // opacity follows the slider while the popup is open
                StartPopupAnim(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        } else {
            UiPrefs p = GetUiPrefs();
            SettingsLayout S = BuildSettingsLayout(L, p, g_anim.scrollSettings);
            int hr = -1, hp = -1;
            for (const SetHit& h : S.hits) if (HitRect(h.r, pt)) { hr = h.row; hp = h.part; break; }
            if (hr != g_setHoverRow || hp != g_setHoverPart) { g_setHoverRow = hr; g_setHoverPart = hp; needAnim = true; }
        }
        if (needAnim) StartPopupAnim(hwnd);
        if (!g_trackingMouse) {
            g_trackingMouse = true;
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
        }
        return;
    }

    int hover = -1;
    bool followTip = false;
    if (g_tab == PopupTab::Today && HitRect(L.todayPlot, pt)) {
        const int count = TodayRangeCount(g_todayRange);
        hover = ClampInt((int)(((REAL)pt.x - L.todayPlot.X) / std::max<REAL>(1.0f, L.todayPlot.Width) * count), 0, count - 1);
        // The hover card floats above the pointer, so moving inside the same bucket still needs a
        // repaint to keep the card over the cursor.
        if ((g_hoverBucket >= 0 || g_pinnedBucket >= 0) && (fabsf((REAL)pt.x - g_hoverCursorX) > 0.4f || fabsf((REAL)pt.y - g_hoverCursorY) > 0.4f)) followTip = true;
        g_hoverCursorX = (REAL)pt.x; g_hoverCursorY = (REAL)pt.y;
    } else if (g_tab == PopupTab::Daily && HitRect(L.dailyPlot, pt)) {
        hover = ClampInt((int)(((REAL)pt.x - L.dailyPlot.X) / std::max<REAL>(1.0f, L.dailyPlot.Width) * 24), 0, 23);
        followTip = true;   // the hover card floats above the pointer
        g_hoverCursorX = (REAL)pt.x; g_hoverCursorY = (REAL)pt.y;
    } else if (g_tab == PopupTab::Monthly && HitRect(L.monthlyPlot, pt)) {
        hover = ClampInt((int)(((REAL)pt.x - L.monthlyPlot.X) / std::max<REAL>(1.0f, L.monthlyPlot.Width) * 12), 0, 11);
        followTip = true;   // the hover card floats above the pointer
        g_hoverCursorX = (REAL)pt.x; g_hoverCursorY = (REAL)pt.y;
    } else if (g_tab == PopupTab::Apps && L.hasInspector && HitRect(L.appInspPlot, pt)) {
        // Inspector daily-usage graph: one slot per day of the selected 7- or 30-day trend.
        const int n = g_appTrendDays == 30 ? 30 : 7;
        hover = ClampInt((int)(((REAL)pt.x - L.appInspPlot.X) / std::max<REAL>(1.0f, L.appInspPlot.Width) * n), 0, n - 1);
        followTip = true;   // the hover card floats above the pointer
        g_hoverCursorX = (REAL)pt.x; g_hoverCursorY = (REAL)pt.y;
    }
    if (hover != g_hoverBucket) { g_hoverBucket = hover; needAnim = true; }

    int row = -1;
    if (g_tab == PopupTab::Today && HitRect(L.todayListView, pt)) {
        REAL rh = ListRowHeight(PopupTab::Today, g_todaySubView, L.s);
        int idx = (int)floorf(((REAL)pt.y - L.todayListView.Y + g_anim.scrollToday) / rh);
        int cnt = g_todaySubView == 1 ? (int)L.todayApps.size() : (int)L.todayRows.size();
        if (idx >= 0 && idx < cnt) row = idx;
    } else if (g_tab == PopupTab::Apps && HitRect(L.appListView, pt)) {
        int idx = (int)floorf(((REAL)pt.y - L.appListView.Y + g_anim.scrollApps) / AppRowH(L.s));
        if (idx >= 0 && idx < (int)L.appRows.size()) row = idx;
    } else if (g_tab == PopupTab::Daily && HitRect(L.dailyListView, pt)) {
        REAL rh = (g_dailySubView == 1 ? AppRowH(L.s) : PeriodRowH(L.s));
        int idx = (int)floorf(((REAL)pt.y - L.dailyListView.Y + g_anim.scrollDaily) / rh);
        int cnt = g_dailySubView == 1 ? (int)L.dailyApps.size() : (int)L.dailyDays.size();
        if (idx >= 0 && idx < cnt) row = idx;
    } else if (g_tab == PopupTab::Monthly && HitRect(L.monthlyListView, pt)) {
        REAL rh = (g_monthlySubView == 1 ? AppRowH(L.s) : PeriodRowH(L.s));
        int idx = (int)floorf(((REAL)pt.y - L.monthlyListView.Y + g_anim.scrollMonthly) / rh);
        int cnt = g_monthlySubView == 1 ? (int)L.monthlyApps.size() : (int)L.monthlyMonths.size();
        if (idx >= 0 && idx < cnt) row = idx;
    }
    if (row != g_hoverRow) { g_hoverRow = row; needAnim = true; }
    if (needAnim) StartPopupAnim(hwnd);
    if (followTip) InvalidateRect(hwnd, nullptr, FALSE);

    if (!g_trackingMouse) {
        g_trackingMouse = true;
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&tme);
    }
}

static void HandlePopupWheel(HWND hwnd, short delta, int screenX, int screenY) {
    if (OverlayOpen()) return;
    POINT pt{screenX, screenY};
    ScreenToClient(hwnd, &pt);
    PopupLayout L = BuildPopupLayout(hwnd);
    REAL lines = (REAL)(-delta) / (REAL)WHEEL_DELTA * 3.0f;
    if (g_showSettings) {
        if (HitRect(L.setView, pt)) {
            g_anim.targetScrollSettings += lines * 42.0f * L.s;
            ClampSettingsScroll(L);
            StartPopupAnim(hwnd);
        }
        return;
    }
    if (g_tab == PopupTab::Today && HitRect(L.todayListView, pt)) {
        REAL rh = ListRowHeight(PopupTab::Today, g_todaySubView, L.s);
        int contentH = (int)std::ceil((REAL)(g_todaySubView == 1 ? L.todayApps.size() : L.todayRows.size()) * rh);
        g_anim.targetScrollToday = ClampFloat(g_anim.targetScrollToday + lines * rh, 0.0f, (float)std::max(0, contentH - (int)L.todayListView.Height));
        StartPopupAnim(hwnd);
    } else if (g_tab == PopupTab::Apps && HitRect(L.appListView, pt)) {
        REAL rh = AppRowH(L.s);
        int contentH = (int)std::ceil((REAL)L.appRows.size() * rh);
        g_anim.targetScrollApps = ClampFloat(g_anim.targetScrollApps + lines * rh, 0.0f, (float)std::max(0, contentH - (int)L.appListView.Height));
        StartPopupAnim(hwnd);
    } else if (g_tab == PopupTab::Daily && HitRect(L.dailyListView, pt)) {
        REAL rh = (g_dailySubView == 1 ? AppRowH(L.s) : PeriodRowH(L.s));
        int contentH = (int)std::ceil((REAL)(g_dailySubView == 1 ? L.dailyApps.size() : L.dailyDays.size()) * rh);
        g_anim.targetScrollDaily = ClampFloat(g_anim.targetScrollDaily + lines * rh, 0.0f, (float)std::max(0, contentH - (int)L.dailyListView.Height));
        StartPopupAnim(hwnd);
    } else if (g_tab == PopupTab::Monthly && HitRect(L.monthlyListView, pt)) {
        REAL rh = (g_monthlySubView == 1 ? AppRowH(L.s) : PeriodRowH(L.s));
        int contentH = (int)std::ceil((REAL)(g_monthlySubView == 1 ? L.monthlyApps.size() : L.monthlyMonths.size()) * rh);
        g_anim.targetScrollMonthly = ClampFloat(g_anim.targetScrollMonthly + lines * rh, 0.0f, (float)std::max(0, contentH - (int)L.monthlyListView.Height));
        StartPopupAnim(hwnd);
    } else if (g_tab == PopupTab::Speed && HitRect(L.speedView, pt)) {
        REAL maxScroll = std::max<REAL>(0.0f, L.speedContentH - L.speedView.Height);
        REAL& tgt = g_speedSubView == 1 ? g_anim.targetScrollPing
                  : (g_speedSubView == 2 ? g_anim.targetScrollSpeedHist : g_anim.targetScrollSpeed);
        tgt = ClampFloat(tgt + lines * 28.0f * L.s, 0.0f, maxScroll);
        StartPopupAnim(hwnd);
    }
}

static bool PopupPointIsInteractive(HWND hwnd, const POINT& pt) {
    PopupLayout L = BuildPopupLayout(hwnd);
    if (OverlayOpen()) return HitRect(L.closeBtn, pt);
    if (PopupHitTest(L, pt) != HIT_NONE) return true;
    if (g_tab == PopupTab::Today && !g_showSettings && HitRect(L.todayPlot, pt)) return true;   // click pins a bucket
    if (g_tab == PopupTab::Apps && HitRect(L.appListView, pt)) return g_hoverRow >= 0;
    if (g_tab == PopupTab::Today && g_todaySubView == 1 && HitRect(L.todayListView, pt)) return g_hoverRow >= 0;
    if (g_tab == PopupTab::Daily && HitRect(L.dailyListView, pt)) return g_hoverRow >= 0;
    if (g_tab == PopupTab::Monthly && g_monthlySubView == 1 && HitRect(L.monthlyListView, pt)) return g_hoverRow >= 0;
    return false;
}

static void HandleUpdateWm(HWND hwnd);  // 38_updater.inc: update notification toast / tray balloon

static LRESULT CALLBACK PopupWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_ERASEBKGND: return 1;
        case WM_NCHITTEST: {
            // The dashboard has no title bar: the header band drags the window to any location
            // (the frame's resize borders still win at the edges; tabs and buttons stay clickable).
            const LRESULT base = DefWindowProcW(hwnd, msg, wParam, lParam);
            if (base != HTCLIENT) return base;
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd, &pt);
            PopupLayout L = BuildPopupLayout(hwnd);
            const REAL band = OverlayOpen() ? 46.0f * L.s : L.headerBottom;
            if (pt.y < 0 || pt.y >= (LONG)std::ceil(band)) return HTCLIENT;
            bool control = HitRect(L.closeBtn, pt) || HitRect(L.pinBtn, pt) || HitRect(L.pauseBtn, pt) ||
                           HitRect(L.settingsBtn, pt);
            for (int i = 0; i < kPopupTabCount && !control; i++) control = HitRect(L.tabs[i], pt);
            return control ? HTCLIENT : HTCAPTION;
        }
        case WM_PAINT: PaintPopup(hwnd); return 0;
        case WM_GETMINMAXINFO: {
            // Resizable dashboard: minimum usable client size scaled by DPI, maximum = monitor work area.
            auto* mmi = (MINMAXINFO*)lParam;
            if (!mmi) break;
            double scale = GetScaleForWindow(hwnd);
            RECT wr{}, cr{};
            GetWindowRect(hwnd, &wr); GetClientRect(hwnd, &cr);
            int fw = std::max(0, (int)((wr.right - wr.left) - (cr.right - cr.left)));
            int fh = std::max(0, (int)((wr.bottom - wr.top) - (cr.bottom - cr.top)));
            mmi->ptMinTrackSize.x = (LONG)lround(kPopupMinW * scale) + fw;
            mmi->ptMinTrackSize.y = (LONG)lround(kPopupMinH * scale) + fh;
            MONITORINFO mi{sizeof(mi)};
            if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) {
                mmi->ptMaxTrackSize.x = std::max(mmi->ptMinTrackSize.x, (LONG)(mi.rcWork.right - mi.rcWork.left));
                mmi->ptMaxTrackSize.y = std::max(mmi->ptMinTrackSize.y, (LONG)(mi.rcWork.bottom - mi.rcWork.top));
            }
            return 0;
        }
        case WM_SIZE:
            if (wParam != SIZE_MINIMIZED) InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_ENTERSIZEMOVE:
            // A move or border drag started: do not auto-dismiss while the user resizes.
            g_popupResizing = true;
            return 0;
        case WM_EXITSIZEMOVE: {
            g_popupResizing = false;
            g_popupResizeEndAt = GetTickCount64();
            SavePopupClientSize(hwnd);
            // Only a real move is remembered; a pure resize leaves the docked position alone.
            RECT wr{};
            if (GetWindowRect(hwnd, &wr) &&
                (std::abs((int)wr.left - g_popupOpenX) > 1 || std::abs((int)wr.top - g_popupOpenY) > 1))
                SavePopupPosition(hwnd);
            InvalidateRect(hwnd, nullptr, TRUE);
            return 0;
        }
        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE && g_popupVisible && !g_inModalDialog.load() && !g_pinned.load() && !g_popupResizing) HidePopupIfVisible();
            return 0;
        case WM_TIMER:
            if (wParam == IDT_POPUP_ANIM) { PopupAnimTick(hwnd); return 0; }
            if (wParam == IDT_POPUP_BALLOON) { KillTimer(hwnd, IDT_POPUP_BALLOON); HideDesktopBalloon(hwnd); return 0; }
            if (wParam == IDT_POPUP_DISMISS) {
                if (!g_popupVisible) { KillTimer(hwnd, IDT_POPUP_DISMISS); return 0; }
                bool buttonDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0 || (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
                POINT cursor{}; GetCursorPos(&cursor);
                RECT pr{}, wr{}; GetWindowRect(hwnd, &pr);
                // The visible sizing border extends slightly beyond GetWindowRect.
                InflatePopupHitRect(hwnd, &pr);
                HWND widget = g_hWidget.load();
                bool onWidget = widget && GetWindowRect(widget, &wr) && PtInRect(&wr, cursor);
                if (PopupAutoDismissNow(g_pinned.load(), g_inModalDialog.load(), g_popupResizing, buttonDown,
                                        PtInRect(&pr, cursor) || onWidget, GetTickCount64(), g_popupResizeEndAt))
                    HidePopupIfVisible();
                return 0;
            }
            break;
        case WM_LBUTTONDOWN: {
            POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            PopupLayout L = BuildPopupLayout(hwnd);
            g_kbFocus = -1;   // the mouse takes over from the keyboard focus ring
            g_pressedHit = PopupHitTest(L, pt);
            if (g_pressedHit != HIT_NONE) StartPopupAnim(hwnd);
            HandlePopupClick(hwnd, pt.x, pt.y);
            return 0;
        }
        case WM_LBUTTONUP:
            if (g_setDragRow >= 0) {
                g_setDragRow = -1;
                if (GetCapture() == hwnd) ReleaseCapture();
                ApplyUiPrefs(GetUiPrefs(), true);
                StartPopupAnim(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            if (g_pressedHit != HIT_NONE) { g_pressedHit = HIT_NONE; StartPopupAnim(hwnd); }
            return 0;
        case WM_RBUTTONUP: {
            // Right-click on an app row in any app list opens the app's context menu; anywhere
            // else in the dashboard nothing happens (the widget's own menu stays on the pill).
            const POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            AppRowView app;
            if (AppRowAtPoint(hwnd, pt, app)) {
                POINT screen = pt;
                ClientToScreen(hwnd, &screen);
                ShowAppContextMenu(hwnd, app, screen);
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (g_setDragRow >= 0) {
                g_setDragRow = -1;
                ApplyUiPrefs(GetUiPrefs(), true);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_MOUSEMOVE:
            HandlePopupMouseMove(hwnd, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;
        case WM_MOUSELEAVE:
            g_trackingMouse = false;
            if (g_hoverBucket != -1 || g_hoverRow != -1 || g_hoveredHit != HIT_NONE || g_pressedHit != HIT_NONE ||
                g_setHoverRow != -1 || g_setHoverPart != -1) {
                g_hoverBucket = -1; g_hoverRow = -1; g_hoveredHit = HIT_NONE; g_pressedHit = HIT_NONE;
                g_setHoverRow = -1; g_setHoverPart = -1;
                StartPopupAnim(hwnd);
            }
            return 0;
        case WM_CHAR: {
            wchar_t ch = (wchar_t)wParam;
            if (ch < 32 || ch == 127) return 0;
            if (g_setEdit == kEditNone) {
                if (!g_showSettings) return 0;
                // Typing on the settings page starts a search.
                g_setEdit = kEditSearch;
                g_setEditBuf.clear();
            }
            SettingsEditAppend(hwnd, std::wstring(1, ch));
            return 0;
        }
        case WM_MOUSEWHEEL:
            HandlePopupWheel(hwnd, GET_WHEEL_DELTA_WPARAM(wParam), GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT) {
                POINT pt{}; GetCursorPos(&pt); ScreenToClient(hwnd, &pt);
                SetCursor(LoadCursorW(nullptr, PopupPointIsInteractive(hwnd, pt) ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_KEYDOWN:
            if (HandleSettingsEditKey(hwnd, wParam)) return 0;
            if (wParam == VK_F1) {
                if (g_showShortcuts) g_showShortcuts = false;
                else { g_showShortcuts = true; g_showWelcome = false; Wh_SetIntValue(L"UI.FirstRun", 0); }
                StartPopupAnim(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (OverlayOpen() && wParam == VK_ESCAPE) {
                g_showShortcuts = false;
                if (g_showWelcome) { g_showWelcome = false; Wh_SetIntValue(L"UI.FirstRun", 0); }
                StartPopupAnim(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (OverlayOpen()) return 0;   // the welcome card / shortcut sheet is modal to the keyboard
            if (wParam == VK_ESCAPE) {
                if (g_showSettings) { CloseSettingsPage(hwnd); return 0; }
                if (!g_selectedAppKey.empty()) {
                    // Esc closes the app inspector before it closes the dashboard.
                    g_selectedAppKey.clear(); g_kbFocus = -1;
                    StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                ClosePopupByUser(); return 0;
            }
            if (g_setEdit == kEditNone && wParam == VK_TAB) {
                KbMoveFocus(hwnd, (GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1);
                return 0;
            }
            if (g_setEdit == kEditNone && (wParam == VK_RETURN || wParam == VK_SPACE)) {
                if (g_kbFocus >= 0) KbActivateFocus(hwnd);
                return 0;
            }
            if (g_showSettings) {
                if (g_setEdit == kEditNone && (wParam == VK_LEFT || wParam == VK_RIGHT) &&
                    KbNudgeSlider(hwnd, wParam == VK_RIGHT ? 1 : -1)) return 0;
                if (wParam == VK_F3 || (wParam == 'F' && (GetKeyState(VK_CONTROL) & 0x8000) != 0)) {
                    g_setEdit = kEditSearch; g_setEditBuf = g_setSearch;
                    g_anim.caretOn = true; g_anim.caretTimer = 0.53f;
                    StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;  // no tab switching with the keyboard while the settings page is open
            }
            if (wParam >= '1' && wParam < (WPARAM)('1' + kPopupTabCount)) { SwitchPopupTab(hwnd, (PopupTab)(wParam - '1')); return 0; }
            if (wParam == VK_LEFT) { SwitchPopupTab(hwnd, (PopupTab)(((int)g_tab + kPopupTabCount - 1) % kPopupTabCount)); return 0; }
            if (wParam == VK_RIGHT) { SwitchPopupTab(hwnd, (PopupTab)(((int)g_tab + 1) % kPopupTabCount)); return 0; }
            if (g_tab == PopupTab::Daily && g_dailySubView == 0 && (wParam == VK_UP || wParam == VK_DOWN)) {
                PopupLayout L = BuildPopupLayout(hwnd);
                auto it = std::find(L.dailyDays.begin(), L.dailyDays.end(), L.selectedDay);
                if (it != L.dailyDays.end()) {
                    size_t idx = (size_t)(it - L.dailyDays.begin());
                    if (wParam == VK_UP && idx > 0) idx--;
                    else if (wParam == VK_DOWN && idx + 1 < L.dailyDays.size()) idx++;
                    if (g_selectedDay != L.dailyDays[idx]) { g_selectedDay = L.dailyDays[idx]; g_hoverBucket = -1; g_anim.chartReveal = 0.0f; ResetSpring(AC_CHART_REVEAL); StartPopupAnim(hwnd); }
                }
                return 0;
            }
            break;
        case WM_HOTKEY: {
            if (wParam == kHotkeyIdDashboard) {
                if (HWND widget = g_hWidget.load()) TogglePopup(widget);
                return 0;
            }
            if (wParam == kHotkeyIdPause) {
                const bool paused = !g_paused.load();
                g_paused.store(paused);
                if (g_wakeEvent) SetEvent(g_wakeEvent);
                if (HWND widget = g_hWidget.load()) {
                    PaintWidget(widget);
                    if (!g_popupVisible) ShowDesktopBalloon(widget, L"Tray Network Meter", paused ? L"Tracking paused" : L"Tracking resumed", false);
                }
                if (g_popupVisible) {
                    TriggerToast(hwnd, paused ? L"Tracking paused" : L"Tracking resumed");
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            if (wParam == kHotkeyIdSpeed) {
                if (!g_speedRunning.load()) StartSpeedJob(SPEED_JOB_SINGLE, SpeedGetSelectedSrc());
                if (!g_popupVisible) {
                    if (HWND widget = g_hWidget.load()) { g_openTabOverride = (int)PopupTab::Speed; TogglePopup(widget); }
                } else {
                    StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            return 0;
        }
        case WM_CLOSE: ClosePopupByUser(); return 0;
        case APP_WM_REFRESH: if (g_popupVisible) InvalidateRect(hwnd, nullptr, FALSE); return 0;
        case APP_WM_UPDATE: HandleUpdateWm(hwnd); return 0;
        case APP_WM_TOAST: {
            std::wstring msg;
            bool ok = true;
            float secs = 0.0f;
            {
                std::lock_guard<std::mutex> lock(g_toastMx);
                msg = g_toastMsg; ok = g_toastOk; secs = g_toastSecs;
            }
            if (g_popupVisible && !msg.empty()) {
                float sec = secs > 0.0f ? secs : g_toastSecondsA.load();
                g_anim.toastText = msg; g_anim.toastSuccess = ok;
                g_anim.toastTimer = sec; g_anim.toastTotal = sec;
                g_anim.toastAlpha = std::max(g_anim.toastAlpha, 0.05f);
                StartPopupAnim(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case APP_WM_SPEED: {
            // A speed test started, changed phase or finished on its worker thread.
            if (g_popupVisible) {
                StartPopupAnim(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            // One toast per finished job (single test, Test all or Ping all), shown on the UI
            // thread once the worker has published the final state.
            static int speedToastSeq = 0;
            const int seq = g_speedFinishSeq.load();
            if (seq != speedToastSeq) {
                speedToastSeq = seq;
                const int kind = g_speedJobKind.load();
                std::wstring note;
                {
                    std::lock_guard<std::mutex> lock(g_speedMx);
                    note = g_speedNote;
                }
                const bool canceled = note == L"Speed test canceled";
                const bool failed = canceled || note.find(L"did not respond") != std::wstring::npos ||
                                    note.find(L"failed") != std::wstring::npos ||
                                    note.find(L"rate limited") != std::wstring::npos;
                std::wstring msg;
                if (kind == SPEED_JOB_SINGLE)
                    msg = canceled ? L"Speed test canceled" : (note.empty() ? L"Speed test complete" : L"Speed test finished \u00B7 " + note);
                else if (kind == SPEED_JOB_ALL)
                    msg = canceled ? L"Speed test canceled" : (note.empty() ? L"All speed tests finished" : L"All speed tests finished \u00B7 " + note);
                else if (kind == SPEED_JOB_LATENCY)
                    msg = canceled ? L"Ping canceled" : (note.empty() ? L"Ping all finished" : L"Ping all finished \u00B7 " + note);
                if (!msg.empty() && g_popupVisible) {
                    TriggerToast(hwnd, msg, !failed, failed ? 3.4f : 3.0f);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        }
        case APP_WM_CAPALERT: {
            int level = g_capAlertEvent.exchange(0);
            if (level > 0 && g_popupVisible) ShowCapAlertToast(hwnd, level, GetSettings());
            return 0;
        }
        case APP_WM_LIMIT: {
            std::vector<LimitNotify> items;
            {
                std::lock_guard<std::mutex> lock(g_limitNotifyMx);
                items.swap(g_limitNotify);
            }
            UiPrefs up = GetUiPrefs();
            for (const LimitNotify& n : items) {
                if (g_popupVisible) {
                    g_anim.toastText = n.msg; g_anim.toastSuccess = n.level == 1;
                    g_anim.toastTimer = 6.0f; g_anim.toastTotal = 7.0f;
                    g_anim.toastAlpha = std::max(g_anim.toastAlpha, 0.05f);
                    StartPopupAnim(hwnd);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                if (n.desktop && up.capDesktopNotify) {
                    const std::wstring title = !n.title.empty() ? n.title
                        : (n.level == 1 ? std::wstring(L"Network Meter \u00B7 warning") : std::wstring(L"Network Meter \u00B7 data limit"));
                    ShowDesktopBalloon(hwnd, title, n.msg, n.level >= 2);
                }
            }
            return 0;
        }
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED: UpdatePopupAppearance(hwnd); InvalidateRect(hwnd, nullptr, FALSE); return 0;
        case WM_DESTROY:
            KillTimer(hwnd, IDT_POPUP_BALLOON);
            HideDesktopBalloon(hwnd);
            FreePopupBackBuffer();
            g_iconCache.Clear();
            g_popupVisible = false; g_popupResizing = false; g_popupResizeEndAt = 0; g_hPopup.store(nullptr);
            return 0;
        default:
            if (g_taskbarCreatedMsg && msg == g_taskbarCreatedMsg) { EnsureWidgetWindow(); return 0; }
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

