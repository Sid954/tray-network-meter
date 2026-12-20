// ===========================================================================
// In-app Settings page
// ===========================================================================
enum SetCtl { CTL_TOGGLE = 0, CTL_SLIDER = 1, CTL_CHOICE = 2, CTL_TEXT = 3, CTL_BUTTON = 4 };
enum SetTarget {
    SET_NONE = 0,
    // Round 16: pin and theme moved from the header into the Settings page.
    SET_PIN, SET_THEME,
    SET_TEXT_SCALE, SET_TEXT_QUALITY, SET_FONT, SET_RESET_LOOK,
    SET_ANIM_ENABLED, SET_ANIM_TABS, SET_ANIM_SPEED, SET_TOAST_SECONDS,
    SET_START_TAB, SET_OPACITY, SET_HOTKEYS, SET_SPIKE_TOAST,
    SET_UPDATE_INTERVAL, SET_MIN_SHOW, SET_BACKFILL, SET_SPEED_CONNS,
    SET_CAP_DESKTOP_NOTIFY, SET_MONTHLY_CAP, SET_MONTHLY_CAP_TEXT, SET_ADD_RULE, SET_RESTORE_NET,
    SET_RULE_LIMIT, SET_RULE_LIMIT_TEXT, SET_RULE_PERIOD, SET_RULE_WARN, SET_RULE_SCOPE, SET_RULE_ADAPTER, SET_RULE_ACTION, SET_RULE_REMOVE,
    // Round 9: one widget view choice + the Wi-Fi tooltip line.
    SET_W_KIND, SET_W_WIFI_TIP,
    SET_OPEN_WINDHAWK, SET_CHECK_UPDATE, SET_UPDATE_NOTES,
    // v1.3.0: idle dim, metered/battery awareness, billing cycle, notifications, diagnostics, backups.
    SET_AUTO_DIM, SET_PAUSE_METERED, SET_PAUSE_BATTERY, SET_BILLING_DAY,
    SET_NOTIFY_UPDATES, SET_QUIET_ENABLED, SET_QUIET_FROM, SET_QUIET_TO,
    SET_DIAG_LOG, SET_COPY_DIAG, SET_DATA_BACKUP, SET_DATA_RESTORE,
    SET_IMPORT_FROM_APP, SET_SEND_TO_MOD
#ifdef TNM_STANDALONE
    ,
    // Standalone: the Windhawk schema settings, editable in-app and applied live.
    SET_TNM_AUTOUPDATE,
    SET_TNM_SHOWPILL, SET_TNM_AUTOSTART, SET_TNM_IMPORT,
    SET_TNM_POS, SET_TNM_GAP, SET_TNM_OFFX, SET_TNM_OFFY,
    SET_TNM_LAYOUT, SET_TNM_SHOWDOWN, SET_TNM_SHOWUP, SET_TNM_BINARY, SET_TNM_UNIT, SET_TNM_DECIMALS,
    SET_TNM_ARROWS, SET_TNM_INTERVAL, SET_TNM_FONTSIZE, SET_TNM_PADX, SET_TNM_PADY, SET_TNM_RADIUS, SET_TNM_OPACITY,
    SET_TNM_THEME, SET_TNM_FONTFAMILY, SET_TNM_TEXTCOLOR, SET_TNM_DOWNCOLOR, SET_TNM_UPCOLOR,
    SET_TNM_ADAPTERMODE, SET_TNM_ADAPTERNAME, SET_TNM_EXCLVIRTUAL,
    SET_TNM_CAPGB, SET_TNM_CAPWARN,
    SET_TNM_HIDEFS, SET_TNM_TOOLTIP, SET_TNM_STARTENABLED
#endif
};
enum { kEditNone = -1, kEditSearch = -2 };

struct SetRow {
    std::wstring section, label, desc, value, placeholder;
    int ctl = CTL_TOGGLE, target = SET_NONE, rule = -1;
    int lo = 0, hi = 0, step = 1;
    float frac = 0.0f;
    bool on = false, disabled = false;
};
struct SetHit { RectF r; int row = -1; int part = 0; };  // part: 0 control, 1 left arrow / clear, 2 right arrow
struct SettingsLayout {
    std::vector<SetRow> rows;
    std::vector<float> y, h, headingY;   // positions relative to the top of the list (before scroll)
    float contentH = 0.0f;
    float ts = 1.0f;                     // row height multiplier from the text-size preference
    std::vector<SetHit> hits;
    RectF view;
};

static const REAL kSetRowGap = 8.0f;
static const REAL kSetHeadingH = 30.0f;

// 38_updater.inc: update status text, button label, manual check request and "show update file".
static std::wstring UpdateStatusText();
static std::wstring UpdateButtonLabel(bool* busyOut = nullptr, bool* openOut = nullptr);
static void UpdateRequestCheck(bool manual);
static void UpdateOpenDownloaded();
#ifdef TNM_STANDALONE
static bool UpdateReadyToInstall();
static void UpdateInstallReadyNow();
#endif
static std::wstring UpdateLastCheckedText();
static std::wstring UpdateNotesText();

static int SetEditCode(int target, int rule) { return target * 16 + (rule + 1); }
static bool MatchesSearch(const std::wstring& hay, const std::wstring& needleLower) {
    return needleLower.empty() || ToLower(hay).find(needleLower) != std::wstring::npos;
}

static const wchar_t* kStartTabNames[6] = {L"Last used", L"Today", L"Apps", L"Daily", L"Monthly", L"Speed"};
static const wchar_t* kUpdateIntervalNames[5] = {L"Windhawk setting", L"0.5 s", L"1 s", L"2 s", L"5 s"};
static const wchar_t* kMinShowNames[5] = {L"Off", L"1 KB/s", L"8 KB/s", L"64 KB/s", L"512 KB/s"};
static const wchar_t* kSpeedConnNames[4] = {L"1 connection", L"2 connections", L"4 connections", L"8 connections"};
static const wchar_t* kRulePeriodNames[3] = {L"Monthly", L"Weekly", L"Daily"};
static const wchar_t* kRuleScopeNames[2] = {L"All adapters in use", L"Specific adapter"};
static const wchar_t* kRuleActionNames[3] = {L"Warn only", L"Cut internet", L"Warn + cut"};
static const wchar_t* kAutoDimNames[4] = {L"Off", L"After 10 s", L"After 30 s", L"After 60 s"};
static const wchar_t* kBillingDayNames[4] = {L"Day 1", L"Day 5", L"Day 10", L"Day 15"};
static int QuietTimeIndex(int minutes) {
    int best = 0, bestDiff = 100000;
    for (int i = 0; i < 48; i++) {
        const int d = abs(kQuietTimeOptions[i] - minutes);
        if (d < bestDiff) { bestDiff = d; best = i; }
    }
    return best;
}

static std::vector<SetRow> BuildSettingsRows(const UiPrefs& p, const std::wstring& search, int blockedCount) {
    std::vector<SetRow> all;
    auto add = [&](const std::wstring& section, const std::wstring& label, const std::wstring& desc, int ctl, int target, int rule,
                   const std::wstring& value, bool on = false, float frac = 0.0f, int lo = 0, int hi = 0, int step = 1,
                   const std::wstring& placeholder = L"", bool disabled = false) {
        SetRow r;
        r.section = section; r.label = label; r.desc = desc; r.ctl = ctl; r.target = target; r.rule = rule; r.value = value;
        r.on = on; r.frac = frac; r.lo = lo; r.hi = hi; r.step = step; r.placeholder = placeholder; r.disabled = disabled;
        all.push_back(r);
    };
    auto fracOf = [](int v, int lo, int hi) { return hi > lo ? (float)(ClampInt(v, lo, hi) - lo) / (float)(hi - lo) : 0.0f; };
    auto usageText = [](const CapRule& r) -> std::wstring {
        if (r.limitGB <= 0 || (r.scope == kCapScopeAdapter && r.adapter.empty())) return L"";
        int32_t day = LocalDayNow();
        uint64_t monthBytes = g_history.GetMonthTotal(MonthKeyFromDay(day)).Total();
        uint64_t bytes = 0;
        if (r.scope == kCapScopeAdapter) bytes = AdapterUsageBytes(r.adapter, r.period, day);
        else if (r.period == kCapPeriodMonthly) bytes = monthBytes;
        else if (r.period == kCapPeriodDaily) bytes = g_history.GetDayTotal(day).Total();
        else bytes = AllAdaptersPeriodBytes(kCapPeriodWeekly, day, monthBytes, g_history.GetDays());
        return L" \u00B7 used " + FormatBytes(bytes);
    };
    wchar_t buf[64];

    // Display
    swprintf(buf, 64, L"%d%%", p.textScale);
    add(L"Display", L"Text size", L"Scales every label in the dashboard", CTL_SLIDER, SET_TEXT_SCALE, -1, buf, false, fracOf(p.textScale, 85, 150), 85, 150, 5);
    add(L"Display", L"Text sharpness", L"ClearType uses sub-pixel hinting for crisper small text", CTL_CHOICE, SET_TEXT_QUALITY, -1,
        p.textQuality == 0 ? L"ClearType" : L"Smooth");
    Settings schemaSet = GetSettings();
    std::wstring defaultFont = ResolveFontFamily(schemaSet.fontFamily);
    add(L"Display", L"Dashboard font", L"Installed font name; empty uses bundled Instrument Sans (numbers: JetBrains Mono)", CTL_TEXT, SET_FONT, -1, p.fontFamily,
        false, 0.0f, 0, 0, 1, defaultFont);
    add(L"Display", L"Reset look & animation", L"Back to default text, font, animation, opacity and widget view settings (limits are kept)", CTL_BUTTON, SET_RESET_LOOK, -1, L"Reset");

    // Animation
    add(L"Animation", L"Animations", L"Animate tabs, charts, hovers and the opening dashboard", CTL_TOGGLE, SET_ANIM_ENABLED, -1, L"", p.animEnabled != 0);
    add(L"Animation", L"Slide between tabs", L"Tabs slide up or down in the direction you navigate", CTL_TOGGLE, SET_ANIM_TABS, -1, L"", p.animTabs != 0);
    swprintf(buf, 64, L"%d%%", p.animSpeed);
    add(L"Animation", L"Animation speed", L"Multiplier for every transition", CTL_SLIDER, SET_ANIM_SPEED, -1, buf, false, fracOf(p.animSpeed, 50, 200), 50, 200, 10);
    swprintf(buf, 64, L"%d s", p.toastSeconds);
    add(L"Animation", L"Notification duration", L"How long in-app messages stay on screen", CTL_SLIDER, SET_TOAST_SECONDS, -1, buf, false, fracOf(p.toastSeconds, 1, 10), 1, 10, 1);

    // Widget (round 9): the pill shows the view picked here; it never changes view on its own.
    // Middle-click, the wheel and the right-click menu switch between the same views.
    {
        const int curKind = ClampInt((int)schemaSet.kind, 0, kWidgetKindCount - 1);
        add(L"Widget", L"Widget view", L"What the taskbar pill shows. Middle-click, the mouse wheel or the right-click menu switch it too. A running speed test, its short result flash, No internet and Paused still take over while they apply", CTL_CHOICE, SET_W_KIND, -1, KindName((WidgetKind)curKind));
    }
    add(L"Widget", L"Wi-Fi details in tooltip", L"Show SSID, band, link speed and signal on hover; the line turns amber/red when the signal is weak", CTL_TOGGLE, SET_W_WIFI_TIP, -1, L"", p.wWifiTip != 0);
    add(L"Widget", L"Dim pill when idle", L"Fade the pill while no traffic is flowing and the pointer is away; hover or click brings it back. Drag the pill along the taskbar to move it", CTL_CHOICE, SET_AUTO_DIM, -1,
        kAutoDimNames[OptionIndex(kAutoDimOptions, 4, p.autoDimSec)]);
#ifdef TNM_STANDALONE
    {
        auto sInt = [](PCWSTR k) { return TNM_GetIntSettingValue(k); };
        auto sStr = [](PCWSTR k) { return TNM_GetStringSettingValue(k); };
        auto px = [&](int v) { swprintf(buf, 64, L"%d px", v); return std::wstring(buf); };

        // Widget schema settings (Widget.*): apply live to the taskbar pill.
        add(L"Widget", L"Pill layout", L"One line shows both figures inline; two lines stacks them", CTL_CHOICE, SET_TNM_LAYOUT, -1,
            EqualsNoCase(sStr(L"Widget.Layout"), L"stacked") ? L"Two lines" : L"One line");
        add(L"Widget", L"Show download", L"Download speed in the pill", CTL_TOGGLE, SET_TNM_SHOWDOWN, -1, L"", sInt(L"Widget.ShowDownload") != 0);
        add(L"Widget", L"Show upload", L"Upload speed in the pill", CTL_TOGGLE, SET_TNM_SHOWUP, -1, L"", sInt(L"Widget.ShowUpload") != 0);
        add(L"Widget", L"Speed unit", L"Bytes per second (KB/s, MB/s) or bits per second (Kbps, Mbps)", CTL_CHOICE, SET_TNM_UNIT, -1,
            EqualsNoCase(sStr(L"Widget.SpeedUnit"), L"bits") ? L"Bits/s (Mbps)" : L"Bytes/s (MB/s)");
        add(L"Widget", L"1024-based byte units", L"On: KB = 1024 bytes (KiB style). Off: 1 KB = 1000 bytes", CTL_TOGGLE, SET_TNM_BINARY, -1, L"", sInt(L"Widget.BinaryUnits") != 0);
        {
            const int dec = ClampInt(sInt(L"Widget.Decimals"), -1, 4);
            add(L"Widget", L"Decimal places", L"How many decimals the pill speeds show; automatic picks per unit", CTL_CHOICE, SET_TNM_DECIMALS, -1,
                dec < 0 ? std::wstring(L"Automatic") : std::to_wstring(dec));
        }
        add(L"Widget", L"Show arrows", L"Download / upload arrows in front of the figures", CTL_TOGGLE, SET_TNM_ARROWS, -1, L"", sInt(L"Widget.ShowArrows") != 0);
        {
            const int iv = sInt(L"Widget.UpdateInterval");
            const wchar_t* ivName = iv <= 500 ? L"0.5 s" : (iv <= 1000 ? L"1 s" : (iv <= 2000 ? L"2 s" : L"5 s"));
            add(L"Widget", L"Pill update interval", L"How often the pill refreshes its speeds", CTL_CHOICE, SET_TNM_INTERVAL, -1, ivName);
        }
        add(L"Widget", L"Font size", L"Speed text size in the pill", CTL_SLIDER, SET_TNM_FONTSIZE, -1, px(ClampInt(sInt(L"Widget.FontSize"), 8, 28)), false,
            fracOf(sInt(L"Widget.FontSize"), 8, 28), 8, 28, 1);
        add(L"Widget", L"Horizontal padding", L"Inner padding left and right of the pill content", CTL_SLIDER, SET_TNM_PADX, -1, px(ClampInt(sInt(L"Widget.PaddingX"), 0, 40)), false,
            fracOf(sInt(L"Widget.PaddingX"), 0, 40), 0, 40, 1);
        add(L"Widget", L"Vertical padding", L"Inner padding above and below the pill content", CTL_SLIDER, SET_TNM_PADY, -1, px(ClampInt(sInt(L"Widget.PaddingY"), 0, 24)), false,
            fracOf(sInt(L"Widget.PaddingY"), 0, 24), 0, 24, 1);
        add(L"Widget", L"Corner radius", L"Roundness of the pill background", CTL_SLIDER, SET_TNM_RADIUS, -1, px(ClampInt(sInt(L"Widget.CornerRadius"), 0, 30)), false,
            fracOf(sInt(L"Widget.CornerRadius"), 0, 30), 0, 30, 1);
        swprintf(buf, 64, L"%d%%", ClampInt(sInt(L"Widget.BackgroundOpacity"), 0, 100));
        add(L"Widget", L"Pill background opacity", L"0 draws no background pill at rest (reveals softly on hover)", CTL_SLIDER, SET_TNM_OPACITY, -1, buf, false,
            fracOf(sInt(L"Widget.BackgroundOpacity"), 0, 100), 0, 100, 1);
        add(L"Widget", L"Pill visible", L"Off hides the pill; the tray icon stays and can bring it back", CTL_TOGGLE, SET_TNM_SHOWPILL, -1, L"", !g_hiddenByUser.load());

        // Appearance schema settings (Appearance.*).
        {
            const std::wstring th = sStr(L"Appearance.Theme");
            add(L"Appearance", L"Pill & dashboard theme", L"Auto follows Windows; Pitch Black is the flat dark design, Coffee White the light one", CTL_CHOICE, SET_TNM_THEME, -1,
                EqualsNoCase(th, L"dark") ? L"Pitch Black" : (EqualsNoCase(th, L"light") ? L"Coffee White" : L"Auto"));
            const std::wstring ff = sStr(L"Appearance.FontFamily");
            add(L"Appearance", L"Font family", L"Installed face used across the pill, tooltip and dashboard; empty uses Instrument Sans", CTL_TEXT, SET_TNM_FONTFAMILY, -1, ff,
                false, 0.0f, 0, 0, 1, L"Instrument Sans");
            const std::wstring tc = sStr(L"Appearance.TextColor");
            add(L"Appearance", L"Text colour", L"#RRGGBB override for text; empty keeps the theme colour", CTL_TEXT, SET_TNM_TEXTCOLOR, -1, tc,
                false, 0.0f, 0, 0, 1, L"Theme default, e.g. #ECEEF0");
            const std::wstring dc = sStr(L"Appearance.DownloadColor");
            add(L"Appearance", L"Download colour", L"#RRGGBB override for the download figure; empty keeps the theme accent", CTL_TEXT, SET_TNM_DOWNCOLOR, -1, dc,
                false, 0.0f, 0, 0, 1, L"Theme default, e.g. #5CC8B4");
            const std::wstring uc = sStr(L"Appearance.UploadColor");
            add(L"Appearance", L"Upload colour", L"#RRGGBB override for the upload figure; empty keeps the theme accent", CTL_TEXT, SET_TNM_UPCOLOR, -1, uc,
                false, 0.0f, 0, 0, 1, L"Theme default, e.g. #E5A84B");
        }

        // Placement schema settings (Placement.*).
        add(L"Placement", L"Pill position", L"Where the pill sits relative to the notification area icons", CTL_CHOICE, SET_TNM_POS, -1,
            EqualsNoCase(sStr(L"Placement.Position"), L"afterTray") ? L"After tray icons" : L"Before tray icons");
        add(L"Placement", L"Gap from tray", L"Space between the pill and the notification area", CTL_SLIDER, SET_TNM_GAP, -1, px(ClampInt(sInt(L"Placement.Gap"), 0, 24)), false,
            fracOf(sInt(L"Placement.Gap"), 0, 24), 0, 24, 2);
        add(L"Placement", L"Horizontal offset", L"Fine nudge left or right; positive moves right", CTL_SLIDER, SET_TNM_OFFX, -1, px(ClampInt(sInt(L"Placement.OffsetX"), -200, 200)), false,
            fracOf(sInt(L"Placement.OffsetX"), -200, 200), -200, 200, 5);
        add(L"Placement", L"Vertical offset", L"Fine nudge up or down; positive moves down", CTL_SLIDER, SET_TNM_OFFY, -1, px(ClampInt(sInt(L"Placement.OffsetY"), -200, 200)), false,
            fracOf(sInt(L"Placement.OffsetY"), -200, 200), -200, 200, 5);
    }
#endif

    // Dashboard
    add(L"Dashboard", L"Pin on top", L"Keep the dashboard above other windows; also stops it closing when it loses focus", CTL_TOGGLE, SET_PIN, -1, L"", g_pinned.load());
    {
        const ThemeMode tm = schemaSet.theme;
        add(L"Dashboard", L"Theme", L"Pitch Black (flat dark design), Coffee White (light) or Follow Windows", CTL_CHOICE, SET_THEME, -1,
            tm == ThemeMode::Dark ? L"Pitch Black" : (tm == ThemeMode::Light ? L"White" : L"Auto"));
    }
    add(L"Dashboard", L"Start on", L"Tab shown when the dashboard opens", CTL_CHOICE, SET_START_TAB, -1, kStartTabNames[ClampInt(p.startTab, 0, 5)]);
    swprintf(buf, 64, L"%d%%", p.popupOpacity);
    add(L"Dashboard", L"Window opacity", L"Transparency of the dashboard window", CTL_SLIDER, SET_OPACITY, -1, buf, false, fracOf(p.popupOpacity, 60, 100), 60, 100, 5);
    add(L"Dashboard", L"Global hotkeys", L"Ctrl+Alt+N dashboard \u00B7 Ctrl+Alt+P pause \u00B7 Ctrl+Alt+S speed test (skipped if another app owns the shortcut)",
        CTL_TOGGLE, SET_HOTKEYS, -1, L"", p.hotkeys != 0);

    // Updates
    add(L"Updates", L"Update every", L"How often live speeds and usage refresh; Windhawk setting keeps the mod setting", CTL_CHOICE, SET_UPDATE_INTERVAL, -1,
        kUpdateIntervalNames[OptionIndex(kUpdateIntervalOptions, 5, p.updateIntervalMs)]);
    add(L"Updates", L"Hide speeds below", L"Rates under this threshold are shown as zero to stop flicker", CTL_CHOICE, SET_MIN_SHOW, -1,
        kMinShowNames[OptionIndex(kMinShowOptions, 5, p.minShowBps)]);
    {
        int imported = g_historyImportedDays.load();
        std::wstring impValue = imported > 0 ? std::to_wstring(imported) + L" days imported" : L"Import";
        add(L"Updates", L"Import Windows history", L"Adds past days from Settings > Network > Data usage (Windows keeps about 60 days)", CTL_BUTTON, SET_BACKFILL, -1, impValue);
    }

    // App updates (in-app updater; schema key Updates.AutoUpdate)
    {
        bool busy = false, openReady = false;
        const std::wstring btn = UpdateButtonLabel(&busy, &openReady);
        const std::wstring status = UpdateStatusText() + L" \u00B7 " + UpdateLastCheckedText();
        add(L"App updates", L"Check for updates", status, CTL_BUTTON, SET_CHECK_UPDATE, -1, btn, false, 0.0f, 0, 0, 1, L"", busy);
        const std::wstring notes = UpdateNotesText();
        if (!notes.empty()) {
            std::wstring first = notes;
            const size_t nl = first.find(L'\n');
            if (nl != std::wstring::npos) first = first.substr(0, nl);
            first = Trim(first);
            if (first.size() > 140) first = first.substr(0, 140) + L"\u2026";
            add(L"App updates", L"What's new", first, CTL_BUTTON, SET_UPDATE_NOTES, -1, L"Copy notes");
        }
        const bool autoUpd = schemaSet.autoUpdate;
#ifdef TNM_STANDALONE
        add(L"App updates", L"Automatic updates", L"Check for a new release in the background about once a day; when one is ready you choose Restart now or Later", CTL_TOGGLE, SET_TNM_AUTOUPDATE, -1, L"", autoUpd);
#else
        add(L"App updates", L"Automatic updates", L"Checks for and saves new releases about once a day; change this in Windhawk > Tray Network Meter > Settings", CTL_BUTTON, SET_OPEN_WINDHAWK, -1,
            autoUpd ? L"On \u00B7 Windhawk" : L"Off \u00B7 Windhawk");
#endif
    }

    // Speed test
    add(L"Speed test", L"Parallel connections", L"Transfers the speed test runs at once; more is more accurate on fast links", CTL_CHOICE, SET_SPEED_CONNS, -1,
        kSpeedConnNames[OptionIndex(kSpeedConnOptions, 4, p.speedConnections)]);

    // Data limits
    add(L"Data limits", L"Desktop alerts", L"Show a Windows notification when a limit is reached while the dashboard is closed", CTL_TOGGLE, SET_CAP_DESKTOP_NOTIFY, -1, L"", p.capDesktopNotify != 0);
    add(L"Data limits", L"Big-transfer alert", L"Message when total traffic in one minute reaches this size; names the app that used the most",
        CTL_CHOICE, SET_SPIKE_TOAST, -1, kSpikeToastNames[SpikeToastOptionIndex(p.spikeToastMB)]);
    {
        // Monthly cap moved in-app: quick slider plus a typed custom value (any size, e.g. 750 GB).
        const int effCap = EffectiveMonthlyCapGB(schemaSet, p);
        swprintf(buf, 64, L"%d GB", effCap);
        add(L"Data limits", L"Monthly cap", L"Warn when this month's usage reaches the cap; 0 = off. Shows the Monthly tab cap card and the cap alert",
            CTL_SLIDER, SET_MONTHLY_CAP, -1, effCap > 0 ? std::wstring(buf) : std::wstring(L"Off"), false, fracOf(std::min(effCap, 200), 0, 200), 0, 200, 1);
        add(L"Data limits", L"Custom monthly cap", L"Type any exact monthly limit in GB (over 200 works too); 0 turns the cap off",
            CTL_TEXT, SET_MONTHLY_CAP_TEXT, -1, effCap > 0 ? std::to_wstring(effCap) : L"", false, 0.0f, 0, 0, 1, L"GB, e.g. 750");
    }
    add(L"Data limits", L"Billing cycle starts on", L"Day of the month the monthly cap forecast counts from (Day 1 = calendar month)", CTL_CHOICE, SET_BILLING_DAY, -1,
        kBillingDayNames[OptionIndex(kBillingDayOptions, 4, p.billingDay)]);
    add(L"Data limits", L"Add data limit", L"Warn or cut the connection when usage crosses a limit", CTL_BUTTON, SET_ADD_RULE, -1, L"Add limit", false, 0.0f, 0, 0, 1, L"", (int)p.capRules.size() >= kMaxCapRules);
    for (int i = 0; i < (int)p.capRules.size(); i++) {
        const CapRule& r = p.capRules[i];
        std::wstring sec = L"Limit " + std::to_wstring(i + 1);
        const int limHi = std::max(200, r.limitGB);
        swprintf(buf, 64, L"%d GB", r.limitGB);
        add(sec, L"Limit", L"0 disables this limit" + usageText(r), CTL_SLIDER, SET_RULE_LIMIT, i, buf, false, fracOf(r.limitGB, 0, limHi), 0, limHi, 1);
        add(sec, L"Custom limit", L"Type an exact limit in GB (0 disables this limit); values above 200 GB work here",
            CTL_TEXT, SET_RULE_LIMIT_TEXT, i, r.limitGB > 0 ? std::to_wstring(r.limitGB) : L"", false, 0.0f, 0, 0, 1, L"GB, e.g. 750");
        add(sec, L"Period", L"Daily = since midnight, Weekly = last 7 days, Monthly = this month", CTL_CHOICE, SET_RULE_PERIOD, i, kRulePeriodNames[ClampInt(r.period, 0, 2)]);
        swprintf(buf, 64, L"%d%%", r.warnPct);
        add(sec, L"Warn at", L"Share of the limit that triggers an early warning", CTL_SLIDER, SET_RULE_WARN, i, buf, false, fracOf(r.warnPct, 50, 99), 50, 99, 1);
        add(sec, L"Applies to", L"Specific adapter = only while that adapter is the one being metered", CTL_CHOICE, SET_RULE_SCOPE, i, kRuleScopeNames[ClampInt(r.scope, 0, 1)]);
        if (r.scope == kCapScopeAdapter)
            add(sec, L"Adapter name", L"Name as shown in Network connections (e.g. Wi-Fi, Ethernet)", CTL_TEXT, SET_RULE_ADAPTER, i, r.adapter, false, 0.0f, 0, 0, 1, L"e.g. Wi-Fi");
        add(sec, L"When reached", L"Cut internet disconnects Wi-Fi directly, or disables the adapter (needs administrator rights; re-enable it here or in Windows)", CTL_CHOICE, SET_RULE_ACTION, i, kRuleActionNames[ClampInt(r.action, 0, 2)]);
        add(sec, L"Remove this limit", L"Delete this limit rule", CTL_BUTTON, SET_RULE_REMOVE, i, L"Remove");
    }

    // Metered & battery (v1.3.0)
    add(L"Metered & battery", L"Pause on metered", L"Stop recording while Windows reports this internet connection as metered (mobile data, capped hotspot)", CTL_TOGGLE, SET_PAUSE_METERED, -1, L"", p.pauseOnMetered != 0);
    add(L"Metered & battery", L"Pause on battery", L"Stop recording while the PC runs on battery power", CTL_TOGGLE, SET_PAUSE_BATTERY, -1, L"", p.pauseOnBattery != 0);

    // Notifications (v1.3.0)
    add(L"Notifications", L"Update ready alert", L"Windows notification when a new version has been downloaded and is ready to install", CTL_TOGGLE, SET_NOTIFY_UPDATES, -1, L"", p.notifyUpdates != 0);
    add(L"Notifications", L"Quiet hours", L"Silence Windows notifications (cap alerts, updates) during the quiet window", CTL_TOGGLE, SET_QUIET_ENABLED, -1, L"", p.quietEnabled != 0);
    add(L"Notifications", L"Quiet from", L"Start of the quiet window", CTL_CHOICE, SET_QUIET_FROM, -1, FormatMinutesHm(p.quietStart));
    add(L"Notifications", L"Quiet to", L"End of the quiet window", CTL_CHOICE, SET_QUIET_TO, -1, FormatMinutesHm(p.quietEnd));

    // History & backup (v1.3.0): rolling .bak recovery, portable backup folders and Windhawk exchange.
    add(L"History & backup", L"Back up data", L"Save history.dat and app_history.dat to a timestamped folder in Downloads", CTL_BUTTON, SET_DATA_BACKUP, -1, L"Back up now");
    add(L"History & backup", L"Restore automatic backup", L"Put the last saved .bak copies back in place (history.dat.bak, app_history.dat.bak)", CTL_BUTTON, SET_DATA_RESTORE, -1,
        L"Restore", false, 0.0f, 0, 0, 1, L"", !HasAnyDataBackup());
#ifdef TNM_STANDALONE
    add(L"History & backup", L"Import history or backup", L"Copy history.dat and app_history.dat from a backup folder or the Windhawk mod's data folder (existing app history is replaced)", CTL_BUTTON, SET_TNM_IMPORT, -1, L"Import\u2026");
    add(L"History & backup", L"Send history to Windhawk mod", L"Stage this app's history for the Windhawk mod; afterwards open the mod's Settings \u203A History & backup and choose Import from tray app", CTL_BUTTON, SET_SEND_TO_MOD, -1, L"Send");
#else
    add(L"History & backup", L"Import from tray app", L"Copy history.dat and app_history.dat staged by the standalone TrayNetworkMeter app (Settings \u203A History & backup \u203A Send history to Windhawk mod)", CTL_BUTTON, SET_IMPORT_FROM_APP, -1, L"Import");
#endif

    // Diagnostics (v1.3.0)
    add(L"Diagnostics", L"Diagnostics log", L"Append tracking events and errors to diagnostics.log in the data folder (rotates at 512 KB)", CTL_TOGGLE, SET_DIAG_LOG, -1, L"", p.diagLog != 0);
    add(L"Diagnostics", L"Copy diagnostics", L"Copy version, tracking state, data file status and recent log lines to the clipboard", CTL_BUTTON, SET_COPY_DIAG, -1, L"Copy");

#ifdef TNM_STANDALONE
    {
        auto sInt = [](PCWSTR k) { return TNM_GetIntSettingValue(k); };
        auto sStr = [](PCWSTR k) { return TNM_GetStringSettingValue(k); };
        (void)sStr;

        // History schema settings (History.*). The monthly cap shown is the one in force.
        {
            const int effCap = EffectiveMonthlyCapGB(schemaSet, p);
            swprintf(buf, 64, L"%d GB", effCap);
            add(L"History", L"Monthly cap (config)", L"Same monthly cap as Data limits > Monthly cap, stored in the app config", CTL_SLIDER, SET_TNM_CAPGB, -1,
                effCap > 0 ? std::wstring(buf) : std::wstring(L"Off"), false, fracOf(std::min(effCap, 200), 0, 200), 0, 200, 1);
        }
        swprintf(buf, 64, L"%d%%", ClampInt(sInt(L"History.CapWarnPercent"), 1, 100));
        add(L"History", L"Early warning at", L"Share of the monthly cap that triggers the early warning", CTL_SLIDER, SET_TNM_CAPWARN, -1, buf, false,
            fracOf(sInt(L"History.CapWarnPercent"), 50, 100), 50, 100, 1);

        // Behavior schema settings (Behavior.*).
        add(L"Behavior", L"Hide in fullscreen", L"Hide the pill while a fullscreen app is in front", CTL_TOGGLE, SET_TNM_HIDEFS, -1, L"", sInt(L"Behavior.HideFullscreen") != 0);
        add(L"Behavior", L"Show tooltip", L"Show speeds, today's totals and Wi-Fi details when hovering the pill", CTL_TOGGLE, SET_TNM_TOOLTIP, -1, L"", sInt(L"Behavior.ShowTooltip") != 0);
        add(L"Behavior", L"Show pill at launch", L"Off starts with only the tray icon; turn the pill back on any time", CTL_TOGGLE, SET_TNM_STARTENABLED, -1, L"", sInt(L"Behavior.StartEnabled") != 0);

        // Startup & data.
        add(L"Startup & data", L"Start with Windows", L"Launch TrayNetworkMeter when you sign in (current user, no administrator rights needed)", CTL_TOGGLE, SET_TNM_AUTOSTART, -1, L"", TNM_AutostartEnabled());
    }
#endif

    // Network
    swprintf(buf, 64, L"Re-enable (%d)", blockedCount);
    add(L"Network", L"Blocked adapters", L"Adapters disabled by a data limit; re-enabling needs the same rights as cutting", CTL_BUTTON, SET_RESTORE_NET, -1,
        blockedCount > 0 ? std::wstring(buf) : L"None blocked", false, 0.0f, 0, 0, 1, L"", blockedCount == 0);
#ifdef TNM_STANDALONE
    {
        auto sInt = [](PCWSTR k) { return TNM_GetIntSettingValue(k); };
        auto sStr = [](PCWSTR k) { return TNM_GetStringSettingValue(k); };
        (void)sInt;
        const std::wstring am = sStr(L"Network.AdapterMode");
        add(L"Network", L"Adapter mode", L"Auto picks the active adapter, All sums every physical adapter, Specific meters the named adapter", CTL_CHOICE, SET_TNM_ADAPTERMODE, -1,
            EqualsNoCase(am, L"all") ? L"All adapters" : (EqualsNoCase(am, L"specific") ? L"Specific adapter" : L"Auto"));
        const std::wstring an = sStr(L"Network.AdapterName");
        add(L"Network", L"Adapter name", L"Name as shown in Network connections (e.g. Wi-Fi, Ethernet); used with Specific adapter", CTL_TEXT, SET_TNM_ADAPTERNAME, -1, an,
            false, 0.0f, 0, 0, 1, L"e.g. Wi-Fi");
        add(L"Network", L"Exclude virtual adapters", L"Skip VPN, loopback, Hyper-V and other virtual adapters", CTL_TOGGLE, SET_TNM_EXCLVIRTUAL, -1, L"", sInt(L"Network.ExcludeVirtual") != 0);
    }
#endif

#ifndef TNM_STANDALONE
    // Windhawk
    add(L"Windhawk", L"Windhawk mod settings", L"Full mod settings: theme, tracker, layouts, widget and the monthly cap", CTL_BUTTON, SET_OPEN_WINDHAWK, -1, L"Open");
#endif

    if (search.empty()) return all;
    std::wstring needle = ToLower(Trim(search));
    std::vector<SetRow> out;
    for (const SetRow& r : all) {
        if (MatchesSearch(r.section, needle) || MatchesSearch(r.label, needle) || MatchesSearch(r.desc, needle) || MatchesSearch(r.value, needle))
            out.push_back(r);
    }
    return out;
}

static SettingsLayout BuildSettingsLayout(const PopupLayout& L, const UiPrefs& prefs, float scroll) {
    SettingsLayout S;
    REAL s = L.s;
    S.view = RectF(L.m, L.contentY, L.W - 2 * L.m, L.contentBottom - L.contentY);
    S.rows = BuildSettingsRows(prefs, g_setSearch, (int)ListBlockedAdapters().size());
    S.ts = ClampFloat(TextScaleNow(), 1.0f, 1.45f);
    float y = 0.0f;
    std::wstring prevSec;
    for (int i = 0; i < (int)S.rows.size(); i++) {
        const SetRow& r = S.rows[i];
        REAL tileH = (r.desc.empty() ? 46.0f : 62.0f) * s * S.ts;
        REAL rowH = tileH + kSetRowGap * s;
        if (i == 0 || r.section != prevSec) { S.headingY.push_back(y); y += kSetHeadingH * s * S.ts; prevSec = r.section; }
        else S.headingY.push_back(-1.0f);
        S.y.push_back(y);
        S.h.push_back(rowH);
        REAL ay = S.view.Y + y - scroll, cy = ay + tileH / 2.0f;
        REAL right = S.view.X + S.view.Width - 14.0f * s;
        auto addHit = [&](const RectF& rect, int part) { SetHit h; h.r = rect; h.row = i; h.part = part; S.hits.push_back(h); };
        if (r.ctl == CTL_TOGGLE) {
            addHit(RectF(right - 48.0f * s, cy - 18.0f * s, 48.0f * s, 36.0f * s), 0);
        } else if (r.ctl == CTL_SLIDER) {
            addHit(RectF(right - 156.0f * s, cy - 18.0f * s, 156.0f * s, 36.0f * s), 0);
        } else if (r.ctl == CTL_CHOICE) {
            RectF box(right - 170.0f * s, cy - 18.0f * s, 170.0f * s, 36.0f * s);
            addHit(RectF(box.X, box.Y, 34.0f * s, box.Height), 1);
            addHit(RectF(box.GetRight() - 34.0f * s, box.Y, 34.0f * s, box.Height), 2);
            addHit(box, 0);
        } else if (r.ctl == CTL_TEXT) {
            RectF field(right - 240.0f * s, cy - 18.0f * s, 240.0f * s, 36.0f * s);
            // The clear button is added first so it wins over the field in hit tests.
            if (!r.value.empty() && SetEditCode(r.target, r.rule) != g_setEdit)
                addHit(RectF(field.GetRight() - 28.0f * s, field.Y, 28.0f * s, field.Height), 1);
            addHit(field, 0);
        } else {
            addHit(RectF(right - 136.0f * s, cy - 18.0f * s, 136.0f * s, 36.0f * s), 0);
        }
        y += rowH;
    }
    S.contentH = y;
    return S;
}

static void DrawSettingsBody(Graphics& g, const PopupLayout& L, const Palette& pal, const PopupFonts& F, const UiPrefs& prefs, REAL s) {
    const float scroll = g_anim.scrollSettings;
    SettingsLayout S = BuildSettingsLayout(L, prefs, scroll);
    const RectF view = S.view;
    const REAL drop = (1.0f - EaseOutCubic(g_anim.settingsReveal)) * 22.0f * s;
    GraphicsState st = g.Save();
    g.SetClip(view);
    if (S.rows.empty()) {
        DrawTextIn(g, L"No setting matches \u201C" + Trim(g_setSearch) + L"\u201D", F.body, pal.muted, view.X, view.Y + 16 * s, view.Width, 40 * s, StringAlignmentCenter, true);
        g.Restore(st);
        return;
    }
    for (int i = 0; i < (int)S.rows.size(); i++) {
        const SetRow& r = S.rows[i];
        if (S.headingY[i] >= 0) {
            REAL hy = view.Y + S.headingY[i] - scroll + drop;
            REAL headH = kSetHeadingH * s * S.ts;
            if (hy + headH > view.Y && hy < view.GetBottom()) {
                std::wstring sec = r.section;
                for (auto& c : sec) c = (wchar_t)towupper(c);
                DrawTextIn(g, sec, F.section, pal.muted, view.X + 4 * s, hy, view.Width - 8 * s, headH, StringAlignmentNear, true);
            }
        }
        REAL ay = view.Y + S.y[i] - scroll + drop;
        REAL tileH = S.h[i] - kSetRowGap * s;
        if (ay + tileH < view.Y - 2 * s || ay > view.GetBottom() + 2 * s) continue;
        RectF tile(view.X, ay, view.Width, tileH);
        bool hov = g_setHoverRow == i;
        // Flat settings rows: no per-row card or border — a quiet full-width hover band and a
        // hairline between rows, matching the flat lists on the data tabs.
        if (hov) FillRoundRect(g, tile.X, tile.Y, tile.Width, tile.Height, 0.0f, MixColor(pal.surface, pal.surface2, 0.85f));
        if (i + 1 < (int)S.rows.size() && S.headingY[i + 1] < 0)
            DrawHairline(g, tile.X, tile.GetBottom() + kSetRowGap * s * 0.5f, tile.Width, pal.hairline, 1.0f);
        REAL ctrlW = (r.ctl == CTL_TEXT ? 240.0f : (r.ctl == CTL_CHOICE ? 170.0f : (r.ctl == CTL_SLIDER ? 156.0f : (r.ctl == CTL_TOGGLE ? 48.0f : 136.0f)))) * s;
        REAL textX = tile.X + 16 * s, textW = std::max<REAL>(20 * s, tile.Width - 16 * s - ctrlW - 36 * s);
        REAL labelH = 22 * s * S.ts, descY = tile.Y + 27 * s * S.ts, descH = 24 * s * S.ts;
        if (r.desc.empty()) {
            DrawTextIn(g, r.label, F.bodyBold, pal.text, textX, tile.Y, textW, tile.Height, StringAlignmentNear, true);
        } else {
            DrawTextIn(g, r.label, F.bodyBold, pal.text, textX, tile.Y + 5 * s * S.ts, textW, labelH, StringAlignmentNear, true);
            DrawTextIn(g, r.desc, F.small, pal.muted, textX, descY, textW, descH, StringAlignmentNear, true);
        }
        REAL cy = tile.Y + tile.Height / 2.0f, right = tile.GetRight() - 14 * s;
        Color dim = r.disabled ? pal.faint : pal.text;
        if (r.ctl == CTL_TOGGLE) {
            RectF tr(right - 42 * s, cy - 12 * s, 42 * s, 24 * s);
            FillRoundRect(g, tr.X, tr.Y, tr.Width, tr.Height, 12 * s, r.on ? MixColor(pal.surfaceActive, pal.accent, 0.8f) : pal.surface2);
            StrokeRoundRect(g, tr.X + 0.5f, tr.Y + 0.5f, tr.Width - 1.0f, tr.Height - 1.0f, 12 * s, r.on ? pal.accent : pal.hairline, 1.0f);
            REAL kx = r.on ? tr.GetRight() - 20 * s : tr.X + 3 * s;
            SolidBrush kb(r.on ? pal.onAccent : pal.muted);
            g.FillEllipse(&kb, kx, tr.Y + 3 * s, 18 * s, 18 * s);
        } else if (r.ctl == CTL_SLIDER) {
            REAL trackX = right - 150 * s, trackW = 150 * s;
            DrawFittedText(g, r.value, F.smallBold, dim, trackX - 66 * s, cy - 13 * s, 58 * s, 26 * s, StringAlignmentFar, 0.0f, 0.8f);
            FillRoundRect(g, trackX, cy - 3 * s, trackW, 6 * s, 3 * s, pal.surface2);
            REAL frac = ClampFloat(r.frac, 0.0f, 1.0f);
            FillRoundRect(g, trackX, cy - 3 * s, std::max<REAL>(6 * s, trackW * frac), 6 * s, 3 * s, r.disabled ? pal.faint : pal.accent);
            SolidBrush tb(r.disabled ? pal.faint : pal.text);
            g.FillEllipse(&tb, trackX + trackW * frac - 7 * s, cy - 7 * s, 14 * s, 14 * s);
        } else if (r.ctl == CTL_CHOICE) {
            RectF box(right - 170 * s, cy - 15 * s, 170 * s, 30 * s);
            FillRoundRect(g, box.X, box.Y, box.Width, box.Height, RCtrl(s), pal.surface2);
            StrokeRoundRect(g, box.X + 0.5f, box.Y + 0.5f, box.Width - 1.0f, box.Height - 1.0f, RCtrl(s), pal.hairline, 1.0f);
            REAL acx = box.X + 17 * s, bcx = box.GetRight() - 17 * s;
            Pen ap(pal.muted, std::max(1.4f, 1.6f * s));
            ap.SetStartCap(LineCapRound); ap.SetEndCap(LineCapRound); ap.SetLineJoin(LineJoinRound);
            PointF al[3] = {PointF(acx - 2.0f * s, cy - 4.4f * s), PointF(acx + 2.0f * s, cy), PointF(acx - 2.0f * s, cy + 4.4f * s)};
            PointF ar[3] = {PointF(bcx + 2.0f * s, cy - 4.4f * s), PointF(bcx - 2.0f * s, cy), PointF(bcx + 2.0f * s, cy + 4.4f * s)};
            g.DrawLines(&ap, al, 3);
            g.DrawLines(&ap, ar, 3);
            DrawFittedText(g, r.value, F.smallBold, dim, box.X + 28 * s, box.Y, box.Width - 56 * s, box.Height, StringAlignmentCenter, 2 * s);
        } else if (r.ctl == CTL_TEXT) {
            RectF field(right - 240 * s, cy - 15 * s, 240 * s, 30 * s);
            int code = SetEditCode(r.target, r.rule);
            bool editing = g_setEdit == code;
            FillRoundRect(g, field.X, field.Y, field.Width, field.Height, RCtrl(s), pal.surface2);
            StrokeRoundRect(g, field.X + 0.5f, field.Y + 0.5f, field.Width - 1.0f, field.Height - 1.0f, RCtrl(s), editing ? pal.accent : pal.hairline,
                            editing ? std::max(1.5f, 1.5f * s) : 1.0f);
            const std::wstring& shown = editing ? g_setEditBuf : r.value;
            bool isPlaceholder = shown.empty();
            REAL clearW = (!r.value.empty() && !editing) ? 26 * s : 0;
            DrawTextIn(g, isPlaceholder ? r.placeholder : shown, isPlaceholder ? F.small : F.body, isPlaceholder ? pal.faint : dim,
                       field.X + 10 * s, field.Y, field.Width - 20 * s - clearW, field.Height, StringAlignmentNear, true);
            if (editing && g_anim.caretOn) {
                REAL tw = std::min(field.Width - 22 * s, MeasureText(g, g_setEditBuf, F.body).Width);
                DrawHairline(g, field.X + 10 * s + tw + 1 * s, field.Y + 6 * s, std::max(1.0f, 1.5f * s), pal.text, field.Height - 12 * s);
            }
            if (clearW > 0) {
                REAL cxm = field.GetRight() - 15 * s;
                Pen xp(pal.muted, std::max(1.4f, 1.5f * s));
                xp.SetStartCap(LineCapRound); xp.SetEndCap(LineCapRound);
                g.DrawLine(&xp, cxm - 4 * s, cy - 4 * s, cxm + 4 * s, cy + 4 * s);
                g.DrawLine(&xp, cxm + 4 * s, cy - 4 * s, cxm - 4 * s, cy + 4 * s);
            }
        } else {
            RectF btn(right - 132 * s, cy - 15 * s, 132 * s, 30 * s);
            FillRoundRect(g, btn.X, btn.Y, btn.Width, btn.Height, RCtrl(s), MixColor(pal.surface2, pal.surfaceHover, hov && !r.disabled ? 0.9f : 0.0f));
            StrokeRoundRect(g, btn.X + 0.5f, btn.Y + 0.5f, btn.Width - 1.0f, btn.Height - 1.0f, RCtrl(s),
                            r.target == SET_RULE_REMOVE ? WithAlpha(pal.danger, 150) : pal.hairline, 1.0f);
            Color tc = r.disabled ? pal.faint : (r.target == SET_RULE_REMOVE ? MixColor(pal.danger, pal.text, hov ? 0.35f : 0.0f) : MixColor(pal.muted, pal.text, hov ? 1.0f : 0.8f));
            DrawFittedText(g, r.value, F.smallBold, tc, btn.X, btn.Y, btn.Width, btn.Height, StringAlignmentCenter, 5 * s);
        }
    }
    if (S.contentH > view.Height + 1.0f) {
        float maxScroll = S.contentH - view.Height;
        REAL barH = std::max<REAL>(30 * s, view.Height * view.Height / S.contentH);
        REAL barY = view.Y + (view.Height - barH) * ClampFloat(scroll / maxScroll, 0.0f, 1.0f);
        FillRoundRect(g, view.GetRight() + 5 * s, barY, 4 * s, barH, 2 * s, WithAlpha(pal.muted, 110));
    }
    g.Restore(st);
}

// Draws the search field that sits in the footer while the settings page is open.
static void DrawSettingsSearch(Graphics& g, const PopupLayout& L, const Palette& pal, const PopupFonts& F, REAL s) {
    const RectF& box = L.setSearch;
    bool focused = g_setEdit == kEditSearch;
    FillRoundRect(g, box.X, box.Y, box.Width, box.Height, RCtrl(s), pal.surface);
    StrokeRoundRect(g, box.X + 0.5f, box.Y + 0.5f, box.Width - 1.0f, box.Height - 1.0f, RCtrl(s), focused ? pal.accent : pal.hairline, focused ? std::max(1.5f, 1.5f * s) : 1.0f);
    // magnifier
    REAL mx = box.X + 16 * s, my = box.Y + box.Height / 2.0f;
    Pen mp(focused ? pal.text : pal.muted, std::max(1.4f, 1.6f * s));
    mp.SetStartCap(LineCapRound); mp.SetEndCap(LineCapRound);
    g.DrawEllipse(&mp, mx - 5 * s, my - 5.5f * s, 9 * s, 9 * s);
    g.DrawLine(&mp, mx + 2.6f * s, my + 2.6f * s, mx + 6 * s, my + 6 * s);
    const std::wstring& shown = focused ? g_setEditBuf : g_setSearch;
    REAL tx = box.X + 32 * s, tw = box.Width - 44 * s - 28 * s;
    if (shown.empty() && !focused) DrawTextIn(g, L"Search settings\u2026", F.small, pal.faint, tx, box.Y, tw, box.Height, StringAlignmentNear, true);
    else DrawTextIn(g, shown, F.body, focused ? pal.text : pal.muted, tx, box.Y, tw, box.Height, StringAlignmentNear, true);
    if (focused && g_anim.caretOn) {
        REAL cw = std::min(tw - 2 * s, MeasureText(g, g_setEditBuf, F.body).Width);
        DrawHairline(g, tx + cw + 1 * s, box.Y + 8 * s, std::max(1.0f, 1.5f * s), pal.text, box.Height - 16 * s);
    }
    if (!shown.empty()) {
        REAL cxm = box.GetRight() - 17 * s, cym = box.Y + box.Height / 2.0f;
        Pen xp(pal.muted, std::max(1.4f, 1.5f * s));
        xp.SetStartCap(LineCapRound); xp.SetEndCap(LineCapRound);
        g.DrawLine(&xp, cxm - 4 * s, cym - 4 * s, cxm + 4 * s, cym + 4 * s);
        g.DrawLine(&xp, cxm + 4 * s, cym - 4 * s, cxm - 4 * s, cym + 4 * s);
    }
}

