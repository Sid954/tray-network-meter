// ===========================================================================
// Layout / Theme / Traffic Source Menus
// ===========================================================================
// Round 9: the pill kind chosen by the user (menu, middle-click, wheel or Settings).
static void SetLiveKind(WidgetKind k) {
    k = ClampKind((int)k);
    g_liveKind.store((int)k);
    Wh_SetIntValue(L"LiveKind", (int)k);
    {
        std::lock_guard<std::mutex> lock(g_settingsMx);
        g_settings.kind = k;
        g_settings.layout = KindLayout(k);
    }
    if (HWND hwnd = g_hWidget.load()) { RepositionWidget(hwnd); PaintWidget(hwnd); }
    if (HWND popup = g_hPopup.load()) InvalidateRect(popup, nullptr, FALSE);
}

static void SetLiveTheme(ThemeMode tm) {
    g_liveTheme.store((int)tm);
    Wh_SetIntValue(L"LiveTheme", (int)tm);
    {
        std::lock_guard<std::mutex> lock(g_settingsMx);
        g_settings.theme = tm;
    }
    if (HWND widget = g_hWidget.load()) PaintWidget(widget);
    if (HWND tooltip = g_hTooltip.load(); tooltip && IsWindowVisible(tooltip)) PaintTooltip(tooltip);
}

static void CycleWidgetKindDir(int dir) {
    Settings s = GetSettings();
    const int n = kWidgetKindCount;
    const int cur = ClampInt((int)s.kind, 0, n - 1);
    const int next = ((cur + (dir >= 0 ? 1 : n - 1)) % n + n) % n;
    SetLiveKind((WidgetKind)next);
}

static void CycleWidgetKind() { CycleWidgetKindDir(1); }

// Shared by the context menu, the popup's pause button path and the widget long-press.
static void TogglePausedTracking(HWND hwnd) {
    g_paused.store(!g_paused.load());
    if (g_wakeEvent) SetEvent(g_wakeEvent);
    if (hwnd) PaintWidget(hwnd);
    else if (HWND w = g_hWidget.load()) PaintWidget(w);
    if (HWND popup = g_hPopup.load()) InvalidateRect(popup, nullptr, FALSE);
}

#define IDM_PAUSE 201
#define IDM_KIND_BASE 260
#define IDM_RESET_PLACEMENT 213
#define IDM_THEME_AUTO 215
#define IDM_THEME_DARK 216
#define IDM_THEME_LIGHT 217
#define IDM_EXPORT 220
#define IDM_RESET_TODAY 221
#define IDM_RESET_ALL 222
#define IDM_NET_SETTINGS 230
#ifndef TNM_STANDALONE
#define IDM_WH_SETTINGS 231
#else
// Standalone: the right-click menu opens the in-app Settings page and can quit the app.
#define IDM_TNM_SETTINGS 233
#define IDM_TNM_EXIT 234
#endif
#define IDM_RESTORE_NET 241
#define IDM_SHORTCUTS 242
#define IDM_WHATS_USING 243
#define IDM_HIDE 240
#define IDM_SRC_AUTO 250
#define IDM_SRC_ALL 251
#define IDM_SRC_ADAPTER_BASE 1000

// Defined in later sections (29_settings_actions.inc / 31_notifications.inc).
static void RestoreBlockedAdaptersAsync(HWND hwnd);
static void OpenShortcutsOverlay();
static void OpenWhatsUsingBandwidth();

static std::vector<AdapterPick> g_menuAdapters;
static std::atomic<bool> g_inModalDialog{false};

static void SetAdapterSelection(AdapterMode mode, const std::wstring& name) {
    const wchar_t* modeStr = mode == AdapterMode::All ? L"all" : (mode == AdapterMode::Specific ? L"specific" : L"auto");
    Wh_SetStringValue(L"LiveAdapterMode", modeStr);
    Wh_SetStringValue(L"LiveAdapterName", mode == AdapterMode::Specific ? name.c_str() : L"");
    {
        std::lock_guard<std::mutex> lock(g_settingsMx);
        g_settings.adapterMode = mode;
        if (mode == AdapterMode::Specific) g_settings.adapterName = name;
    }
    if (g_wakeEvent) SetEvent(g_wakeEvent);
    if (HWND widget = g_hWidget.load()) PaintWidget(widget);
    if (HWND popup = g_hPopup.load()) InvalidateRect(popup, nullptr, FALSE);
}

static void PopulateTrafficSourceMenu(HMENU src, const Settings& s) {
    AppendMenuW(src, MF_STRING | (s.adapterMode == AdapterMode::Auto ? MF_CHECKED : 0), IDM_SRC_AUTO, L"Automatic (internet adapter)");
    AppendMenuW(src, MF_STRING | (s.adapterMode == AdapterMode::All ? MF_CHECKED : 0), IDM_SRC_ALL, L"All adapters combined");
    AppendMenuW(src, MF_SEPARATOR, 0, nullptr);
    Settings allSet; allSet.adapterMode = AdapterMode::All;
    g_menuAdapters = PickAdapters(allSet);
    for (size_t i = 0; i < g_menuAdapters.size(); i++) {
        const AdapterPick& a = g_menuAdapters[i];
        bool isChecked = s.adapterMode == AdapterMode::Specific && _wcsicmp(s.adapterName.c_str(), a.alias.c_str()) == 0;
        std::wstring label = a.alias + (a.defaultRoute ? L"  (internet)" : L"");
        AppendMenuW(src, MF_STRING | (isChecked ? MF_CHECKED : 0), IDM_SRC_ADAPTER_BASE + (UINT)i, label.c_str());
    }
    if (g_menuAdapters.empty()) AppendMenuW(src, MF_STRING | MF_GRAYED, 0, L"No connected adapters");
}

static void HandleMenuCommand(HWND hwnd, UINT command) {
    switch (command) {
        case IDM_SRC_AUTO: SetAdapterSelection(AdapterMode::Auto, L""); break;
        case IDM_SRC_ALL: SetAdapterSelection(AdapterMode::All, L""); break;
        case IDM_PAUSE: TogglePausedTracking(hwnd); break;
        case IDM_WHATS_USING: OpenWhatsUsingBandwidth(); break;
        case IDM_SHORTCUTS: OpenShortcutsOverlay(); break;
        case IDM_RESTORE_NET: RestoreBlockedAdaptersAsync(g_hPopup.load()); break;
        case IDM_RESET_PLACEMENT:
            ResetPopupPlacement();
            if (hwnd) { RepositionWidget(hwnd); PaintWidget(hwnd); }
            break;
        case IDM_THEME_AUTO: SetLiveTheme(ThemeMode::Auto); if (g_hPopup.load()) InvalidateRect(g_hPopup.load(), nullptr, FALSE); break;
        case IDM_THEME_DARK: SetLiveTheme(ThemeMode::Dark); if (g_hPopup.load()) InvalidateRect(g_hPopup.load(), nullptr, FALSE); break;
        case IDM_THEME_LIGHT: SetLiveTheme(ThemeMode::Light); if (g_hPopup.load()) InvalidateRect(g_hPopup.load(), nullptr, FALSE); break;
        case IDM_EXPORT: {
            std::wstring path;
            g_inModalDialog.store(true);
            if (ExportCsv(&path)) MessageBoxW(nullptr, (L"Daily usage exported to:\n" + path).c_str(), L"Tray Network Meter", MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
            else MessageBoxW(nullptr, L"Could not write the CSV file to your Downloads folder.", L"Tray Network Meter", MB_OK | MB_ICONWARNING | MB_TOPMOST);
            g_inModalDialog.store(false);
            break;
        }
        case IDM_RESET_TODAY: RequestReset(1); if (g_wakeEvent) SetEvent(g_wakeEvent); break;
        case IDM_RESET_ALL: {
            g_inModalDialog.store(true);
            int answer = MessageBoxW(nullptr, L"Delete all recorded network usage history?\n\nThis clears all hourly, daily, monthly and per-app totals.",
                                     L"Reset all history", MB_YESNO | MB_ICONWARNING | MB_TOPMOST);
            g_inModalDialog.store(false);
            if (answer == IDYES) { RequestReset(2); if (g_wakeEvent) SetEvent(g_wakeEvent); }
            break;
        }
        case IDM_NET_SETTINGS: OpenWindowsNetworkSettings(); break;
#ifndef TNM_STANDALONE
        case IDM_WH_SETTINGS: OpenWindhawkSettings(); break;
#else
        case IDM_TNM_SETTINGS: TNM_OpenDashboard(true); break;
        case IDM_TNM_EXIT: TNM_RequestExit(); break;
#endif
        case IDM_HIDE:
            g_hiddenByUser.store(true); HideCustomTooltip(); ClosePopupByUser();
            if (g_hWidget.load()) ShowWindow(g_hWidget.load(), SW_HIDE);
#ifdef TNM_STANDALONE
            Wh_SetIntValue(L"UI.PillHidden", 1);
            TNM_TraySetVisible(true);
#endif
            break;
        default:
            if (command >= (UINT)IDM_KIND_BASE && command < (UINT)IDM_KIND_BASE + (UINT)kWidgetKindCount) {
                SetLiveKind((WidgetKind)(command - (UINT)IDM_KIND_BASE));
                if (hwnd) RepositionWidget(hwnd);
            } else if (command >= (UINT)IDM_SRC_ADAPTER_BASE) {
                size_t idx = (size_t)(command - (UINT)IDM_SRC_ADAPTER_BASE);
                if (idx < g_menuAdapters.size()) SetAdapterSelection(AdapterMode::Specific, g_menuAdapters[idx].alias);
            }
            break;
    }
}

static void ShowContextMenu(HWND hwnd) {
    HideCustomTooltip();
    Settings s = GetSettings();
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING | (g_paused.load() ? MF_CHECKED : 0), IDM_PAUSE, g_paused.load() ? L"Resume tracking" : L"Pause tracking");
    AppendMenuW(menu, MF_STRING, IDM_WHATS_USING, L"What's using bandwidth?");
    if (!ListBlockedAdapters().empty()) AppendMenuW(menu, MF_STRING, IDM_RESTORE_NET, L"Restore internet connection");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (int k = 0; k < kWidgetKindCount; k++) {
        AppendMenuW(menu, MF_STRING, (UINT)(IDM_KIND_BASE + k), KindName((WidgetKind)k));
    }
    {
        const int curKind = ClampInt((int)s.kind, 0, kWidgetKindCount - 1);
        CheckMenuRadioItem(menu, (UINT)IDM_KIND_BASE, (UINT)(IDM_KIND_BASE + kWidgetKindCount - 1),
                           (UINT)(IDM_KIND_BASE + curKind), MF_BYCOMMAND);
    }
    AppendMenuW(menu, MF_STRING, IDM_RESET_PLACEMENT, L"Reset dashboard position && size");

    HMENU themeMenu = CreatePopupMenu();
    AppendMenuW(themeMenu, MF_STRING, IDM_THEME_AUTO, L"Follow Windows taskbar");
    AppendMenuW(themeMenu, MF_STRING, IDM_THEME_DARK, L"Pitch Black");
    AppendMenuW(themeMenu, MF_STRING, IDM_THEME_LIGHT, L"Coffee White");
    CheckMenuRadioItem(themeMenu, IDM_THEME_AUTO, IDM_THEME_LIGHT,
                       s.theme == ThemeMode::Dark ? IDM_THEME_DARK : (s.theme == ThemeMode::Light ? IDM_THEME_LIGHT : IDM_THEME_AUTO), MF_BYCOMMAND);
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)themeMenu, L"Theme");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    HMENU src = CreatePopupMenu();
    PopulateTrafficSourceMenu(src, s);
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)src, L"Traffic source");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXPORT, L"Export daily usage to CSV...");
    AppendMenuW(menu, MF_STRING, IDM_RESET_TODAY, L"Reset today's usage");
    AppendMenuW(menu, MF_STRING, IDM_RESET_ALL, L"Reset all history...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_NET_SETTINGS, L"Open Network Settings");
    AppendMenuW(menu, MF_STRING, IDM_SHORTCUTS, L"Keyboard shortcuts\tF1");
#ifndef TNM_STANDALONE
    AppendMenuW(menu, MF_STRING, IDM_WH_SETTINGS, L"Windhawk Settings");
#else
    AppendMenuW(menu, MF_STRING, IDM_TNM_SETTINGS, L"Settings\u2026");
#endif
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_HIDE, L"Hide widget");
#ifdef TNM_STANDALONE
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TNM_EXIT, L"Exit");
#endif

    POINT cursor{}; GetCursorPos(&cursor);
    SetForegroundWindow(hwnd);
    UINT command = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, cursor.x, cursor.y, 0, hwnd, nullptr);
    PostMessage(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (command) HandleMenuCommand(hwnd, command);
}

