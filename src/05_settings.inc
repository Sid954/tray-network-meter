// ===========================================================================
// Settings
// ===========================================================================
static std::mutex g_settingsMx;
static Settings g_settings;
static void LoadUiPrefs();
static void SpeedLoadSaved();
static void WakeWorker();  // defined next to g_wakeEvent; wakes the sampling worker if it is waiting
static std::atomic<int> g_liveLayout{-1};
static std::atomic<int> g_liveKind{-1};
static std::atomic<int> g_liveTheme{-1};
static std::atomic<bool> g_paused{false};
static std::atomic<bool> g_hiddenByUser{false};
static std::atomic<bool> g_pinned{false};
static std::atomic<float> g_modMemMB{0.0f};
static std::atomic<float> g_modCpuPct{0.0f};
static std::atomic<int> g_capAlertEvent{0};
static std::atomic<int> g_capAlertLevel{0};

// Two layouts only: one line (inline, dot separated) and two lines (stacked rows).
// Older builds also had a third "compact" layout; it is folded into the stacked one.
static WidgetLayout ParseLayout(const std::wstring& v) {
    if (EqualsNoCase(v, L"stacked")) return WidgetLayout::Stacked;
    if (EqualsNoCase(v, L"compact")) return WidgetLayout::Stacked;
    return WidgetLayout::OneLine;
}

// Round 9 widget kinds. The old two layouts map onto kinds: one line -> Values + graph,
// two lines -> Two lines. KindLayout gives the row arrangement a kind uses.
static WidgetKind ClampKind(int v) { return (WidgetKind)ClampInt(v, 0, kWidgetKindCount - 1); }
static WidgetLayout KindLayout(WidgetKind k) {
    return (k == WidgetKind::TwoLines || k == WidgetKind::TwoLinesGraph) ? WidgetLayout::Stacked : WidgetLayout::OneLine;
}
static bool KindHasGraph(WidgetKind k) {
    return k == WidgetKind::ValuesGraph || k == WidgetKind::TwoLinesGraph || k == WidgetKind::GraphOnly;
}
static WidgetKind KindFromLayout(WidgetLayout l) {
    return l == WidgetLayout::Stacked ? WidgetKind::TwoLines : WidgetKind::ValuesGraph;
}
static const wchar_t* KindName(WidgetKind k) {
    switch (k) {
        case WidgetKind::ValuesGraph: return L"Values + graph";
        case WidgetKind::ValuesOnly: return L"Values only";
        case WidgetKind::TwoLinesGraph: return L"Two lines + graph";
        case WidgetKind::TwoLines: return L"Two lines";
        case WidgetKind::GraphOnly: return L"Graph only";
        case WidgetKind::TopApp: return L"Top app";
    }
    return L"Values + graph";
}

static ThemeMode ParseTheme(const std::wstring& v) {
    if (EqualsNoCase(v, L"dark")) return ThemeMode::Dark;
    if (EqualsNoCase(v, L"light")) return ThemeMode::Light;
    return ThemeMode::Auto;
}

static void LoadSettings() {
    Settings s;
    s.position = EqualsNoCase(ReadStringSetting(L"Placement.Position"), L"afterTray")
                     ? PositionMode::AfterTray : PositionMode::BeforeTray;
    s.gap = ClampInt(Wh_GetIntSetting(L"Placement.Gap"), 0, 120);
    s.offsetX = ClampInt(Wh_GetIntSetting(L"Placement.OffsetX"), -2000, 2000);
    s.offsetY = ClampInt(Wh_GetIntSetting(L"Placement.OffsetY"), -200, 200);
    {
        // v1.3.0: the pill can be dragged along the taskbar; the committed offset wins over the
        // schema value until the Placement sliders are moved again or placement is reset.
        const int lx = Wh_GetIntValue(L"LiveOffsetX", INT_MIN);
        const int ly = Wh_GetIntValue(L"LiveOffsetY", INT_MIN);
        if (lx != INT_MIN && lx >= -2000 && lx <= 2000) s.offsetX = lx;
        if (ly != INT_MIN && ly >= -200 && ly <= 200) s.offsetY = ly;
    }

    std::wstring layoutStr = ReadStringSetting(L"Widget.Layout");
    WCHAR prevLayout[64] = {};
    Wh_GetStringValue(L"LastLayoutSetting", prevLayout, 64);
    bool firstLayout = prevLayout[0] == L'\0';
    bool layoutChanged = !firstLayout && _wcsicmp(prevLayout, layoutStr.c_str()) != 0;
    if (firstLayout || layoutChanged) {
        int v = (int)ParseLayout(layoutStr);
        g_liveLayout = v;
        Wh_SetIntValue(L"LiveLayout", v);
        Wh_SetStringValue(L"LastLayoutSetting", layoutStr.c_str());
    }
    int liveLayout = g_liveLayout.load();
    s.layout = (WidgetLayout)ClampInt(liveLayout >= 0 ? liveLayout : (int)ParseLayout(layoutStr), 0, kWidgetLayoutCount - 1);
    // Round 9: the pill kind (Values + graph by default) is stored on its own. A missing
    // LiveKind (older build) starts from the layout setting; changing the schema layout
    // setting later also switches the kind to its layout counterpart.
    int liveKind = g_liveKind.load();
    if (liveKind < 0) liveKind = Wh_GetIntValue(L"LiveKind", -1);
    if (layoutChanged && liveKind >= 0) {
        liveKind = (int)KindFromLayout(s.layout);
        g_liveKind = liveKind;
        Wh_SetIntValue(L"LiveKind", liveKind);
    }
    if (liveKind < 0 || liveKind >= kWidgetKindCount) liveKind = (int)KindFromLayout(s.layout);
    s.kind = ClampKind(liveKind);

    s.showDownload = Wh_GetIntSetting(L"Widget.ShowDownload") != 0;
    s.showUpload = Wh_GetIntSetting(L"Widget.ShowUpload") != 0;
    s.speedUnit = EqualsNoCase(ReadStringSetting(L"Widget.SpeedUnit"), L"bits") ? SpeedUnit::Bits : SpeedUnit::Bytes;
    s.binaryUnits = Wh_GetIntSetting(L"Widget.BinaryUnits") != 0;
    s.decimals = ClampInt(Wh_GetIntSetting(L"Widget.Decimals"), -1, 4);
    s.showArrows = Wh_GetIntSetting(L"Widget.ShowArrows") != 0;
    s.updateInterval = ClampInt(Wh_GetIntSetting(L"Widget.UpdateInterval"), 500, 5000);
    s.fontSize = ClampInt(Wh_GetIntSetting(L"Widget.FontSize"), 8, 28);
    s.paddingX = ClampInt(Wh_GetIntSetting(L"Widget.PaddingX"), 0, 40);
    s.paddingY = ClampInt(Wh_GetIntSetting(L"Widget.PaddingY"), 0, 24);
    s.cornerRadius = ClampInt(Wh_GetIntSetting(L"Widget.CornerRadius"), 0, 30);
    s.backgroundOpacity = ClampInt(Wh_GetIntSetting(L"Widget.BackgroundOpacity"), 0, 100);

    std::wstring themeStr = ReadStringSetting(L"Appearance.Theme");
    WCHAR prevTheme[64] = {};
    Wh_GetStringValue(L"LastThemeSetting", prevTheme, 64);
    bool firstTheme = prevTheme[0] == L'\0';
    bool themeChanged = !firstTheme && _wcsicmp(prevTheme, themeStr.c_str()) != 0;
    if (firstTheme || themeChanged) {
        int tv = (int)ParseTheme(themeStr);
        g_liveTheme = tv;
        Wh_SetIntValue(L"LiveTheme", tv);
        Wh_SetStringValue(L"LastThemeSetting", themeStr.c_str());
    }
    int liveTheme = g_liveTheme.load();
    s.theme = (ThemeMode)ClampInt(liveTheme >= 0 ? liveTheme : (int)ParseTheme(themeStr), 0, 2);

    s.fontFamily = Trim(ReadStringSetting(L"Appearance.FontFamily"));
    s.hasTextColor = ParseColor(ReadStringSetting(L"Appearance.TextColor"), &s.textColor);
    s.hasDownloadColor = ParseColor(ReadStringSetting(L"Appearance.DownloadColor"), &s.downloadColor);
    s.hasUploadColor = ParseColor(ReadStringSetting(L"Appearance.UploadColor"), &s.uploadColor);

    std::wstring adapterModeStr = ReadStringSetting(L"Network.AdapterMode");
    s.adapterMode = EqualsNoCase(adapterModeStr, L"specific") ? AdapterMode::Specific
                    : EqualsNoCase(adapterModeStr, L"all")    ? AdapterMode::All
                                                              : AdapterMode::Auto;
    s.adapterName = Trim(ReadStringSetting(L"Network.AdapterName"));
    {
        WCHAR prevMode[64] = {}, liveMode[32] = {}, liveName[256] = {};
        Wh_GetStringValue(L"LastAdapterSetting", prevMode, 64);
        Wh_GetStringValue(L"LiveAdapterMode", liveMode, 32);
        Wh_GetStringValue(L"LiveAdapterName", liveName, 256);
        bool firstMode = prevMode[0] == L'\0';
        bool modeChanged = !firstMode && _wcsicmp(prevMode, adapterModeStr.c_str()) != 0;
        if (firstMode || modeChanged) {
            Wh_SetStringValue(L"LiveAdapterMode", L"");
            Wh_SetStringValue(L"LiveAdapterName", L"");
            Wh_SetStringValue(L"LastAdapterSetting", adapterModeStr.c_str());
        } else if (liveMode[0] != L'\0') {
            if (EqualsNoCase(liveMode, L"all")) s.adapterMode = AdapterMode::All;
            else if (EqualsNoCase(liveMode, L"specific") && liveName[0]) {
                s.adapterMode = AdapterMode::Specific;
                s.adapterName = liveName;
            } else if (EqualsNoCase(liveMode, L"auto")) {
                s.adapterMode = AdapterMode::Auto;
            }
        }
    }
    s.excludeVirtual = Wh_GetIntSetting(L"Network.ExcludeVirtual") != 0;
    s.monthlyCapGB = ClampInt(Wh_GetIntSetting(L"History.MonthlyCapGB"), 0, 100000);
    s.capWarnPercent = ClampInt(Wh_GetIntSetting(L"History.CapWarnPercent"), 1, 100);
    s.hideFullscreen = Wh_GetIntSetting(L"Behavior.HideFullscreen") != 0;
    s.showTooltip = Wh_GetIntSetting(L"Behavior.ShowTooltip") != 0;
    s.startEnabled = Wh_GetIntSetting(L"Behavior.StartEnabled") != 0;
    s.autoUpdate = Wh_GetIntSetting(L"Updates.AutoUpdate") != 0;

#ifdef TNM_STANDALONE
    // Standalone: "Hide widget" is remembered as the UI.PillHidden pref, because the tray icon
    // stays available to bring the pill back (Settings > Widget > Show pill, or the tray menu).
    // Behavior.StartEnabled = "show the pill at launch"; with it off the pill stays hidden and
    // the tray icon is the way in.
    g_hiddenByUser.store(!s.startEnabled || Wh_GetIntValue(L"UI.PillHidden", 0) != 0);
#else
    // Round 17: "Hide widget" only lasts until the widget process restarts or settings are
    // applied. Every LoadSettings call (fresh start, or Windhawk settings applied) with "Start
    // widget" on brings the pill back, so hiding it is never a dead end.
    if (s.startEnabled) g_hiddenByUser.store(false);
#endif

    std::lock_guard<std::mutex> lock(g_settingsMx);
    g_settings = s;

    // Dashboard ("in-app") preferences live in mod storage, not in the Windhawk schema.
    LoadUiPrefs();
}

static Settings GetSettings() {
    std::lock_guard<std::mutex> lock(g_settingsMx);
    return g_settings;
}

