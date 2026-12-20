// ===========================================================================
// Popup Interaction & 60fps Animation Loop
// ===========================================================================
static HitId PopupHitTest(const PopupLayout& L, const POINT& pt) {
    // Round 16 header carries only Pause and Settings; the footer carries the adapter select,
    // "Reset today" and "Export CSV".
    if (HitRect(L.pinBtn, pt)) return HIT_PIN;
    if (HitRect(L.pauseBtn, pt)) return HIT_PAUSE;
    if (HitRect(L.closeBtn, pt)) return HIT_CLOSE;
    if (HitRect(L.settingsBtn, pt)) return HIT_SETTINGS;
    if (HitRect(L.sourcePill, pt)) return HIT_SOURCE;
    if (L.settingsOpen) {
        if (HitRect(L.setBackBtn, pt)) return HIT_RESET;
        return HIT_NONE;
    }
    if (HitRect(L.exportBtn, pt)) return HIT_EXPORT;
    if (HitRect(L.resetBtn, pt)) return HIT_RESET;
    for (int i = 0; i < kPopupTabCount; i++) if (HitRect(L.tabs[i], pt)) return i == 4 ? HIT_TAB_4 : (HitId)(HIT_TAB_0 + i);
    if (g_tab == PopupTab::Today) {
        for (int i = 0; i < kTodayRangeCount; i++) if (HitRect(L.todayRange[i], pt)) return kTodayRangeHits[i];
        if (HitRect(L.todaySub0, pt)) return HIT_TODAY_SUB_0;
        if (HitRect(L.todaySub1, pt)) return HIT_TODAY_SUB_1;
    } else if (g_tab == PopupTab::Apps) {
        if (L.showGrantBanner && !L.grantNeedsRelogon && HitRect(L.grantBtn, pt)) return HIT_APP_GRANT;
        if (L.hasInspector && HitRect(L.appInspClose, pt)) return HIT_APP_INSP_CLOSE;
        if (L.hasInspector && HitRect(L.appTrend[0], pt)) return HIT_APP_TREND_7;
        if (L.hasInspector && HitRect(L.appTrend[1], pt)) return HIT_APP_TREND_30;
        for (int i = 0; i < 3; i++) if (HitRect(L.appFilters[i], pt)) return (HitId)(HIT_APP_FLT_0 + i);
        for (int i = 0; i < 4; i++) if (HitRect(L.appTfs[i], pt)) return (HitId)(HIT_APP_TF_0 + i);
        for (int i = 0; i < 4; i++) if (L.appLims[i].Width > 0 && HitRect(L.appLims[i], pt)) return (HitId)(HIT_APP_LIM_0 + i);
        if (HitRect(L.appColName, pt)) return HIT_APP_SORT_NAME;
        if (HitRect(L.appColDown, pt)) return HIT_APP_SORT_DOWN;
        if (HitRect(L.appColUp, pt)) return HIT_APP_SORT_UP;
        if (HitRect(L.appColTotal, pt)) return HIT_APP_SORT_TOTAL;
    } else if (g_tab == PopupTab::Daily) {
        for (int i = 0; i < 4; i++) if (HitRect(L.dailyRange[i], pt)) return (HitId)(HIT_DAILY_7 + i);
        if (HitRect(L.dailySub0, pt)) return HIT_DAILY_SUB_0;
        if (HitRect(L.dailySub1, pt)) return HIT_DAILY_SUB_1;
    } else if (g_tab == PopupTab::Monthly) {
        if (HitRect(L.monthlySub0, pt)) return HIT_MONTHLY_SUB_0;
        if (HitRect(L.monthlySub1, pt)) return HIT_MONTHLY_SUB_1;
        if (g_monthlySubView == 1) {
            if (HitRect(L.monthlyPrev, pt)) return HIT_MONTHLY_PREV;
            if (HitRect(L.monthlyNext, pt)) return HIT_MONTHLY_NEXT;
        }
    } else {
        if (HitRect(L.speedRunBtn, pt)) return HIT_SPEED_RUN;
        if (HitRect(L.speedConnL, pt)) return HIT_SPEED_CONN_L;
        if (HitRect(L.speedConnR, pt)) return HIT_SPEED_CONN_R;
        if (HitRect(L.speedAllBtn, pt)) return HIT_SPEED_ALL;
        if (HitRect(L.speedPingBtn, pt)) return HIT_SPEED_PING;
        if (HitRect(L.speedSub0, pt)) return HIT_SPEED_SUB_0;
        if (HitRect(L.speedSub1, pt)) return HIT_SPEED_SUB_1;
        if (HitRect(L.speedSub2, pt)) return HIT_SPEED_SUB_2;
        if (HitRect(L.speedHistClear, pt)) return HIT_SPEED_HIST_CLEAR;
        if (HitRect(L.speedShareBtn, pt)) return HIT_SPEED_SHARE;
        // Tester rows are hit-tested through the same fastest-first order they are drawn in;
        // the ping list rows are display-only.
        if (g_speedSubView == 0 && HitRect(L.speedView, pt)) {
            REAL cy = (REAL)pt.y - L.speedView.Y + g_anim.scrollSpeed - L.speedHeaderH;
            if (cy >= 0.0f) {
                int pos = (int)floorf(cy / std::max<REAL>(1.0f, L.speedTesterRowH));
                const std::vector<int> order = SpeedSortedTesterOrder(SpeedGetTesters());
                if (pos >= 0 && pos < (int)order.size()) return (HitId)(HIT_SPEED_ROW_0 + order[(size_t)pos]);
            }
        }
    }
    return HIT_NONE;
}

static void ShowPopupSourceMenu(HWND hwnd, const RectF& pill) {
    HMENU src = CreatePopupMenu();
    if (!src) return;
    PopulateTrafficSourceMenu(src, GetSettings());
    POINT pt{(LONG)pill.X, (LONG)pill.Y};
    ClientToScreen(hwnd, &pt);
    g_inModalDialog.store(true);
    SetForegroundWindow(hwnd);
    UINT cmd = TrackPopupMenu(src, TPM_LEFTALIGN | TPM_BOTTOMALIGN | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y - 4, 0, hwnd, nullptr);
    PostMessage(hwnd, WM_NULL, 0, 0);
    DestroyMenu(src);
    if (cmd) HandleMenuCommand(g_hWidget.load(), cmd);
    g_inModalDialog.store(false);
    SetForegroundWindow(hwnd);
}

static std::wstring EscapePwshSingleQuoted(const std::wstring& text) {
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t c : text) {
        if (c == L'\'') out += L"''";
        else out.push_back(c);
    }
    return out;
}

static std::wstring Base64EncodeUtf16(const std::wstring& text) {
    static const wchar_t* kTable = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const size_t n = text.size() * sizeof(wchar_t);
    std::vector<BYTE> bytes(n);
    if (n) memcpy(bytes.data(), text.data(), n);
    std::wstring out;
    out.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)bytes[i] << 16;
        if (i + 1 < n) v |= (uint32_t)bytes[i + 1] << 8;
        if (i + 2 < n) v |= (uint32_t)bytes[i + 2];
        out.push_back(kTable[(v >> 18) & 63]);
        out.push_back(kTable[(v >> 12) & 63]);
        out.push_back(i + 1 < n ? kTable[(v >> 6) & 63] : L'=');
        out.push_back(i + 2 < n ? kTable[v & 63] : L'=');
    }
    return out;
}

// Script run elevated by Grant Access. Two things are needed for live per-app bytes from a
// normal (non-elevated) Explorer process:
//  1. The account in Performance Log Users (StartTrace / real-time consume).
//  2. TRACELOG_GUID_ENABLE for that group on the Microsoft-Windows-Kernel-Network provider.
//     The provider's own DACL only lists SYSTEM, LOCAL SERVICE and Administrators, so
//     EnableTraceEx2 returns ERROR_ACCESS_DENIED even with the group in the token. Microsoft
//     documents EventAccessControl as the supported way to grant this to a restricted user.
// The process exit code is the EventAccessControl status (0 = success).
static std::wstring BuildEtwGrantScript(const std::wstring& user, const std::wstring& groupName) {
    static const wchar_t* kProviderGuid = L"7dd42a49-5329-4832-8dfd-43d979153a88";
    static const wchar_t* kPerfLogUsersSid = L"S-1-5-32-559";
    std::wstring s;
    s += L"$ErrorActionPreference = 'SilentlyContinue'\n";
    s += L"$provider = '" + std::wstring(kProviderGuid) + L"'\n";
    s += L"$sid = '" + std::wstring(kPerfLogUsersSid) + L"'\n";
    s += L"$src = @'\n";
    s += L"using System;\n";
    s += L"using System.Runtime.InteropServices;\n";
    s += L"public static class TnmEtw {\n";
    s += L"    [DllImport(\"advapi32.dll\", SetLastError = true)]\n";
    s += L"    public static extern uint EventAccessControl(ref Guid guid, uint operation, IntPtr sid, uint rights, bool allowOrDeny);\n";
    s += L"    [DllImport(\"advapi32.dll\", SetLastError = true, CharSet = CharSet.Unicode)]\n";
    s += L"    public static extern bool ConvertStringSidToSid(string sid, out IntPtr psid);\n";
    s += L"    [DllImport(\"kernel32.dll\")]\n";
    s += L"    public static extern IntPtr LocalFree(IntPtr h);\n";
    s += L"    public static uint Grant(string providerGuid, string sidString) {\n";
    s += L"        Guid g = new Guid(providerGuid);\n";
    s += L"        IntPtr sid = IntPtr.Zero;\n";
    s += L"        if (!ConvertStringSidToSid(sidString, out sid)) return 1337;\n";
    s += L"        uint st = EventAccessControl(ref g, 2u, sid, 0x80u, true);\n";
    s += L"        LocalFree(sid);\n";
    s += L"        return st;\n";
    s += L"    }\n";
    s += L"}\n";
    s += L"'@\n";
    s += L"try { Add-Type -TypeDefinition $src -Language CSharp } catch { exit 1 }\n";
    s += L"$st = [TnmEtw]::Grant($provider, $sid)\n";
    s += L"& net.exe localgroup '" + EscapePwshSingleQuoted(groupName) + L"' '" + EscapePwshSingleQuoted(user) + L"' /add 2>$null | Out-Null\n";
    s += L"exit ([int]$st)\n";
    return s;
}

static void GrantEtwAccess(HWND hwnd) {
    WCHAR user[256] = {};
    DWORD ulen = ARRAYSIZE(user);
    if (!GetUserNameW(user, &ulen) || !user[0]) return;
    std::wstring script = BuildEtwGrantScript(user, PerfLogUsersGroupName());
    std::wstring encoded = Base64EncodeUtf16(script);
    WCHAR psExe[MAX_PATH] = L"powershell.exe";
    WCHAR candidate[MAX_PATH] = {};
    if (ExpandEnvironmentStringsW(L"%SystemRoot%\\System32\\WindowsPowerShell\\v1.0\\powershell.exe", candidate, ARRAYSIZE(candidate)) &&
        candidate[0] && GetFileAttributesW(candidate) != INVALID_FILE_ATTRIBUTES) {
        wcscpy_s(psExe, candidate);
    }
    std::wstring params = L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden -EncodedCommand " + encoded;
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.hwnd = hwnd;
    sei.lpVerb = L"runas";
    sei.lpFile = psExe;
    sei.lpParameters = params.c_str();
    sei.nShow = SW_HIDE;
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    g_inModalDialog.store(true);
    BOOL ok = ShellExecuteExW(&sei);
    DWORD exitCode = STILL_ACTIVE;
    bool finished = false;
    if (ok && sei.hProcess) {
        if (WaitForSingleObject(sei.hProcess, 20000) == WAIT_OBJECT_0) {
            finished = GetExitCodeProcess(sei.hProcess, &exitCode) && exitCode != STILL_ACTIVE;
        }
        CloseHandle(sei.hProcess);
    }
    g_inModalDialog.store(false);
    SetForegroundWindow(hwnd);
    if (!ok) {
        TriggerToast(hwnd, L"Elevation cancelled or failed", false);
        return;
    }
    // Exit code 0 proves EventAccessControl succeeded; the group membership is verified
    // separately because net.exe reports a non-zero code for "already a member" and we
    // also want the "just added, needs a new sign-in" case to say so truthfully.
    if (finished && exitCode == 0) {
        g_retryEtw.store(true);
        if (g_wakeEvent) SetEvent(g_wakeEvent);
        if (CurrentTokenHasPerfLogUsers()) {
            TriggerToast(hwnd, L"Access granted. Loading live per-app data...", true);
        } else if (IsUserInPerfLogUsersGroup(user)) {
            TriggerToast(hwnd, L"Access granted. Sign out and back in to activate per-app tracking", true);
        } else {
            TriggerToast(hwnd, L"ETW permission granted, but the group membership could not be added", false);
        }
    } else if (finished) {
        WCHAR buf[128];
        swprintf(buf, 128, L"Could not grant ETW access (error %lu)", (unsigned long)exitCode);
        TriggerToast(hwnd, buf, false);
    } else {
        TriggerToast(hwnd, L"Grant Access did not finish in time", false);
    }
}

static void PopupAnimTick(HWND hwnd) {
    ULONGLONG now = GetTickCount64();
    float dt = ClampFloat(g_anim.lastTick ? (now - g_anim.lastTick) / 1000.0f : 0.016f, 0.001f, 0.05f);
    g_anim.lastTick = now;

    bool alphaChanged = StepExp(g_anim.popupAlpha, g_anim.targetPopupAlpha, AnimRate(24.0f), dt);
    if (alphaChanged) ApplyPopupOpacityNow(hwnd);

    bool visualChanged = false;
    bool keepTicking = false;  // keep the timer alive for a slow periodic repaint without repainting every tick
    // Springs: reveals settle flat (zeta ~0.9); segmented pills glide with a small overshoot
    // (zeta ~0.62) so the active segment lands with a little bounce.
    visualChanged |= StepSpring(AC_OPEN_REVEAL, g_anim.openReveal, 1.0f, 19.0f, 1.0f, dt);
    visualChanged |= StepSpring(AC_TAB_POS, g_anim.tabPos, (float)(int)g_tab, 24.0f, 0.78f, dt);
    visualChanged |= StepSpring(AC_TAB_SLIDE, g_anim.tabSlide, 1.0f, 19.0f, 1.0f, dt);
    visualChanged |= StepSpring(AC_SETTINGS_REVEAL, g_anim.settingsReveal, 1.0f, 20.0f, 0.92f, dt);
    visualChanged |= StepExp(g_anim.scrollSettings, g_anim.targetScrollSettings, AnimRate(24.0f), dt);
    visualChanged |= StepSpring(AC_TODAY_SUB, g_anim.todaySubPos, (float)g_todaySubView, 26.0f, 0.62f, dt);
    visualChanged |= StepSpring(AC_TODAY_RANGE, g_anim.todayRangePos, (float)g_todayRange, 26.0f, 0.62f, dt);
    visualChanged |= StepSpring(AC_DAILY_RANGE, g_anim.dailyRangePos, (float)DailyRangeIndex(g_dailyRange), 26.0f, 0.62f, dt);
    visualChanged |= StepSpring(AC_DAILY_SUB, g_anim.dailySubPos, (float)g_dailySubView, 26.0f, 0.62f, dt);
    visualChanged |= StepSpring(AC_MONTHLY_SUB, g_anim.monthlySubPos, (float)g_monthlySubView, 26.0f, 0.62f, dt);
    visualChanged |= StepSpring(AC_APP_FILTER, g_anim.appFilterPos, (float)(int)g_appFilter, 26.0f, 0.62f, dt);
    visualChanged |= StepSpring(AC_APP_TF, g_anim.appTfPos, (float)(int)g_appTimeframe, 26.0f, 0.62f, dt);
    visualChanged |= StepSpring(AC_APP_LIMIT, g_anim.appLimitPos, (float)AppLimitIndex(g_appLimit), 26.0f, 0.62f, dt);
    visualChanged |= StepSpring(AC_APP_TREND, g_anim.appTrendPos, g_appTrendDays == 30 ? 1.0f : 0.0f, 26.0f, 0.62f, dt);
    visualChanged |= StepSpring(AC_CHART_REVEAL, g_anim.chartReveal, 1.0f, 15.0f, 0.90f, dt);
    visualChanged |= StepSpring(AC_APP_CHART_REVEAL, g_anim.appChartReveal, 1.0f, 16.0f, 0.90f, dt);
    visualChanged |= StepExp(g_anim.scrollToday, g_anim.targetScrollToday, AnimRate(24.0f), dt);
    visualChanged |= StepExp(g_anim.scrollApps, g_anim.targetScrollApps, AnimRate(24.0f), dt);
    visualChanged |= StepExp(g_anim.scrollDaily, g_anim.targetScrollDaily, AnimRate(24.0f), dt);
    visualChanged |= StepExp(g_anim.scrollMonthly, g_anim.targetScrollMonthly, AnimRate(24.0f), dt);
    visualChanged |= StepExp(g_anim.scrollSpeed, g_anim.targetScrollSpeed, AnimRate(24.0f), dt);
    visualChanged |= StepExp(g_anim.scrollPing, g_anim.targetScrollPing, AnimRate(24.0f), dt);
    visualChanged |= StepExp(g_anim.scrollSpeedHist, g_anim.targetScrollSpeedHist, AnimRate(24.0f), dt);
    visualChanged |= StepSpring(AC_SPEED_SUB, g_anim.speedSubPos, (float)g_speedSubView, 26.0f, 0.62f, dt);

    for (int i = 0; i < HIT_COUNT; i++) {
        visualChanged |= StepExp(g_anim.hover[i], g_hoveredHit == i ? 1.0f : 0.0f, AnimRate(24.0f), dt);
        visualChanged |= StepExp(g_anim.press[i], g_pressedHit == i ? 1.0f : 0.0f, AnimRate(30.0f), dt);
    }

    // Text caret blink for the focused search / text field.
    if (g_setEdit != kEditNone) {
        g_anim.caretTimer -= dt;
        if (g_anim.caretTimer <= 0.0f) { g_anim.caretOn = !g_anim.caretOn; g_anim.caretTimer = 0.53f; visualChanged = true; }
    }

    PopupLayout L = BuildPopupLayout(hwnd);
    // Hover wins while the pointer is over a graph; otherwise a pinned Today bucket keeps the
    // crosshair and card in place.
    const bool inspGraph = g_tab == PopupTab::Apps && !g_selectedAppKey.empty();
    int activeBucket = g_hoverBucket >= 0 ? g_hoverBucket : (g_tab == PopupTab::Today ? g_pinnedBucket : -1);
    int bucketCount = g_tab == PopupTab::Today ? TodayRangeCount(g_todayRange)
                    : (g_tab == PopupTab::Daily ? 24
                    : (g_tab == PopupTab::Monthly ? 12 : (inspGraph ? (g_appTrendDays == 30 ? 30 : 7) : 0)));
    if (activeBucket >= bucketCount) activeBucket = -1;
    if (activeBucket >= 0) {
        RectF plot = g_tab == PopupTab::Today ? L.todayPlot
                   : (g_tab == PopupTab::Daily ? L.dailyPlot
                   : (g_tab == PopupTab::Monthly ? L.monthlyPlot : L.appInspPlot));
        if (bucketCount > 0 && plot.Width > 0) {
            REAL targetX = plot.X + ((REAL)activeBucket + 0.5f) * (plot.Width / bucketCount);
            if (!g_anim.crosshairSeeded) { g_anim.hoverCrosshairX = targetX; g_anim.crosshairSeeded = true; ResetSpring(AC_HOVER_X); visualChanged = true; }
            else visualChanged |= StepSpring(AC_HOVER_X, g_anim.hoverCrosshairX, targetX, 32.0f, 0.80f, dt);
        }
        visualChanged |= StepExp(g_anim.hoverAlpha, 1.0f, AnimRate(24.0f), dt);
    } else {
        visualChanged |= StepExp(g_anim.hoverAlpha, 0.0f, AnimRate(22.0f), dt);
        if (g_anim.hoverAlpha == 0.0f) g_anim.crosshairSeeded = false;
    }

    if (g_hoverRow >= 0) {
        REAL rowH = ListRowHeight(g_tab, g_tab == PopupTab::Today ? g_todaySubView : (g_tab == PopupTab::Daily ? g_dailySubView : g_monthlySubView), L.s);
        REAL targetY = (REAL)g_hoverRow * rowH;
        if (!g_anim.rowHoverSeeded) { g_anim.rowHoverY = targetY; g_anim.rowHoverSeeded = true; ResetSpring(AC_ROW_HOVER_Y); visualChanged = true; }
        else visualChanged |= StepSpring(AC_ROW_HOVER_Y, g_anim.rowHoverY, targetY, 32.0f, 0.86f, dt);
        visualChanged |= StepExp(g_anim.rowHoverAlpha, 1.0f, AnimRate(24.0f), dt);
    } else {
        visualChanged |= StepExp(g_anim.rowHoverAlpha, 0.0f, AnimRate(20.0f), dt);
        if (g_anim.rowHoverAlpha == 0.0f) g_anim.rowHoverSeeded = false;
    }

    if (g_anim.toastTimer > 0.0f) {
        g_anim.toastTimer = std::max(0.0f, g_anim.toastTimer - dt);
        float fadeWin = ClampFloat(std::min(0.35f, std::max(0.1f, g_anim.toastTotal * 0.35f)), 0.1f, 0.35f);
        StepExp(g_anim.toastAlpha, ClampFloat(g_anim.toastTimer / fadeWin, 0.0f, 1.0f), AnimRate(22.0f), dt);
        visualChanged = true;
    } else {
        visualChanged |= StepExp(g_anim.toastAlpha, 0.0f, AnimRate(16.0f), dt);
    }

    // Speed test: animate the phase chips and keep repainting live numbers / progress while it runs.
    if (g_tab == PopupTab::Speed && !g_showSettings && g_popupVisible) {
        int phase = g_speedPhase.load();
        bool speedRunning = g_speedRunning.load();
        if (speedRunning) {
            float target = phase == SPEED_DOWNLOAD ? 1.0f : (phase == SPEED_UPLOAD ? 2.0f : 0.0f);
            visualChanged |= StepSpring(AC_SPEED_PHASE, g_anim.speedPhasePos, target, 18.0f, 0.74f, dt);
            visualChanged = true;
            keepTicking = true;
        } else if (SpeedMaxCooldownRemaining() > 0) {
            // A tester is cooling down after HTTP 429: keep the timer alive and repaint twice a
            // second so the header note and the tester row countdown stay current.
            keepTicking = true;
            static ULONGLONG lastCooldownPaint = 0;
            const ULONGLONG nowTick = GetTickCount64();
            if (nowTick - lastCooldownPaint >= 500) { lastCooldownPaint = nowTick; visualChanged = true; }
        }
    }

    if (visualChanged) InvalidateRect(hwnd, nullptr, FALSE);
    if (!alphaChanged && !visualChanged && !keepTicking) { KillTimer(hwnd, IDT_POPUP_ANIM); g_anim.running = false; }
}

static void SwitchPopupTab(HWND hwnd, PopupTab next) {
    if (g_showSettings) { CommitSettingsEdit(false); g_showSettings = false; g_setHoverRow = -1; g_setHoverPart = -1; g_setDragRow = -1; }
    g_kbFocus = -1;
    if (g_tab == next) { StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE); return; }
    PopupTab prev = g_tab;
    g_tab = next;
    Wh_SetIntValue(L"LastTab", (int)next);
    g_hoverBucket = -1; g_hoverRow = -1; g_pinnedBucket = -1;
    g_anim.hoverAlpha = 0.0f; g_anim.crosshairSeeded = false;
    g_anim.rowHoverAlpha = 0.0f; g_anim.rowHoverSeeded = false;
    g_anim.chartReveal = 0.0f; ResetSpring(AC_CHART_REVEAL);
    if (g_animEnabledA.load() && g_animTabsA.load()) {
        g_anim.prevTab = prev;
        g_anim.tabDir = (int)next > (int)prev ? 1 : -1;
        g_anim.tabSlide = 0.0f; ResetSpring(AC_TAB_SLIDE);
    } else {
        g_anim.tabDir = 0;
        g_anim.tabSlide = 1.0f; ResetSpring(AC_TAB_SLIDE);
    }
    StartPopupAnim(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void SelectAppAndInspect(HWND hwnd, const std::wstring& key) {
    g_selectedAppKey = (g_selectedAppKey == key) ? L"" : key;
    g_hoverBucket = -1;   // inspector opens/closes/changes app: clear the old daily-graph hover
    g_anim.appChartReveal = 0.0f; ResetSpring(AC_APP_CHART_REVEAL);
    if (g_tab != PopupTab::Apps) SwitchPopupTab(hwnd, PopupTab::Apps);
    else StartPopupAnim(hwnd);
}

// Column header click: a new column starts descending (names A-Z); clicking the active
// column flips between descending and ascending.
static void ToggleAppSort(HWND hwnd, HitId hit) {
    AppSort col = AppSort::Total;
    if (hit == HIT_APP_SORT_NAME) col = AppSort::Name;
    else if (hit == HIT_APP_SORT_DOWN) col = AppSort::Download;
    else if (hit == HIT_APP_SORT_UP) col = AppSort::Upload;
    if (g_appSort == col) g_appSortAsc = !g_appSortAsc;
    else { g_appSort = col; g_appSortAsc = (col == AppSort::Name); }
    Wh_SetIntValue(L"AppsSort", (int)g_appSort);
    Wh_SetIntValue(L"AppsSortAsc", g_appSortAsc ? 1 : 0);
    g_anim.targetScrollApps = 0.0f;
    StartPopupAnim(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}

