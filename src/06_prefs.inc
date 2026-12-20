// ===========================================================================
// In-app preferences (dashboard settings page)
// ===========================================================================
enum { kCapPeriodMonthly = 0, kCapPeriodWeekly = 1, kCapPeriodDaily = 2 };
enum { kCapScopeAll = 0, kCapScopeAdapter = 1 };
enum { kCapActionWarn = 0, kCapActionCut = 1, kCapActionWarnCut = 2 };
static const int kMaxCapRules = 8;

struct CapRule {
    int period = kCapPeriodMonthly;
    int limitGB = 20;
    int warnPct = 80;
    int scope = kCapScopeAll;
    int action = kCapActionWarn;
    std::wstring adapter;
};

struct UiPrefs {
    int textScale = 115;      // percent, 85..150
    int textQuality = 0;      // 0 = ClearType, 1 = smooth grayscale
    std::wstring fontFamily;  // empty = Windhawk / default font
    int animEnabled = 1;
    int animTabs = 1;
    int animSpeed = 100;      // percent, 50..200
    int toastSeconds = 3;     // 1..10
    int startTab = 0;         // 0 = remember last, 1..5 = Today/Apps/Daily/Monthly/Speed
    int popupOpacity = 100;   // percent, 60..100
    int capDesktopNotify = 1;
    int hotkeys = 1;          // global Ctrl+Alt+N / P / S shortcuts while the mod runs
    int spikeToastMB = 0;     // big-transfer toast: 0 = off, otherwise 50/100/250/500 MB in one minute
    int updateIntervalMs = 0; // 0 = use the Windhawk setting, otherwise 500/1000/2000/5000
    int minShowBps = 0;       // speeds below this many bytes/s are shown as 0 (0 = off)
    int speedConnections = 4; // parallel connections used by the built-in speed test (1/2/4/8)
    int monthlyCapGB = -1;    // -1 = follow Windhawk History.MonthlyCapGB, >= 0 = in-app monthly cap (0 = off)
    std::vector<CapRule> capRules;
    // Round 9: the pill's view is chosen with WidgetKind (Settings > Widget, the
    // right-click menu, middle-click, wheel). The only remaining widget pref is the
    // Wi-Fi details line in the hover tooltip.
    int wWifiTip = 1;        // Wi-Fi details line in the hover tooltip
    // v1.3.0: metered/battery awareness, notification controls, billing cycle, idle dim, log.
    int pauseOnMetered = 0;  // pause tracking while the internet connection is metered
    int pauseOnBattery = 0;  // pause tracking while the PC runs on battery
    int notifyUpdates = 1;   // desktop notification when an update is ready
    int quietEnabled = 0;    // suppress desktop notifications during quiet hours
    int quietStart = 22 * 60;  // minutes from midnight (30-minute steps)
    int quietEnd = 7 * 60;
    int billingDay = 1;      // day of month the monthly cap cycle starts (1..28)
    int autoDimSec = 0;      // 0 = off; 10/30/60 s without traffic or hover before the pill dims
    int diagLog = 0;         // append events to diagnostics.log in the data folder
};

static const int kQuietStepMin = 30;
static const int kBillingDayOptions[4] = {1, 5, 10, 15};
static const int kAutoDimOptions[4] = {0, 10, 30, 60};
static const int kDiagLogOptions[2] = {0, 1};
static const int kQuietTimeOptions[48] = {
    0, 30, 60, 90, 120, 150, 180, 210, 240, 270, 300, 330, 360, 390, 420, 450, 480, 510, 540, 570, 600, 630, 660, 690,
    720, 750, 780, 810, 840, 870, 900, 930, 960, 990, 1020, 1050, 1080, 1110, 1140, 1170, 1200, 1230, 1260, 1290, 1320, 1350, 1380, 1410,
};

// The monthly cap used everywhere: an in-app value once the user sets one, otherwise the
// original Windhawk setting (so existing configs keep working untouched).
static int EffectiveMonthlyCapGB(const Settings& set, const UiPrefs& up) {
    return up.monthlyCapGB >= 0 ? up.monthlyCapGB : set.monthlyCapGB;
}

static const int kUpdateIntervalOptions[5] = {0, 500, 1000, 2000, 5000};
static const int kMinShowOptions[5] = {0, 1024, 8192, 65536, 524288};
static const int kSpeedConnOptions[4] = {1, 2, 4, 8};
static int OptionIndex(const int* options, int count, int value) {
    for (int i = 0; i < count; i++) if (options[i] == value) return i;
    return 0;
}

static std::mutex g_uiPrefsMx;
static UiPrefs g_uiPrefs;
static std::atomic<int> g_textScalePct{115};
static std::atomic<int> g_textQualityA{0};
static std::atomic<int> g_animEnabledA{1};
static std::atomic<int> g_animTabsA{1};
static std::atomic<float> g_animSpeedMul{1.0f};
static std::atomic<float> g_toastSecondsA{3.2f};
static std::atomic<int> g_popupOpacityPct{100};
static std::atomic<int> g_updateIntervalMsA{0};
static std::atomic<int> g_minShowBpsA{0};
static std::atomic<int> g_widgetWifiTipA{1};
static std::atomic<int> g_hotkeysEnabledA{1};
static std::atomic<int> g_spikeToastMBA{0};
static std::atomic<int> g_pauseMeteredA{0};
static std::atomic<int> g_pauseBatteryA{0};
static std::atomic<int> g_notifyUpdatesA{1};
static std::atomic<int> g_quietEnabledA{0};
static std::atomic<int> g_quietStartA{22 * 60};
static std::atomic<int> g_quietEndA{7 * 60};
static std::atomic<int> g_billingDayA{1};
static std::atomic<int> g_autoDimSecA{0};
static std::atomic<int> g_diagLogA{0};
static std::atomic<bool> g_meteredConnA{false};   // last probed: internet connection is metered
static std::atomic<bool> g_onBatteryA{false};     // last probed: running on battery
static std::atomic<int> g_envPauseReasonA{0};     // 0 none, 1 metered, 2 battery, 3 both (tracking auto-paused)

// True while the configured quiet-hours window covers the current local time.
static bool QuietHoursActiveNow() {
    if (!g_quietEnabledA.load()) return false;
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const int m = st.wHour * 60 + st.wMinute;
    const int s = ClampInt(g_quietStartA.load(), 0, 1439), e = ClampInt(g_quietEndA.load(), 0, 1439);
    if (s == e) return false;
    return s < e ? (m >= s && m < e) : (m >= s || m < e);
}

static std::wstring FormatMinutesHm(int minutes) {
    minutes = ((minutes % 1440) + 1440) % 1440;
    wchar_t buf[16];
    swprintf(buf, 16, L"%02d:%02d", minutes / 60, minutes % 60);
    return buf;
}

// Diagnostics log: appends to diagnostics.log in the data folder while the pref is on.
static std::mutex g_diagLogMx;
static void DiagLog(const wchar_t* fmt, ...) {
    if (!g_diagLogA.load() || !fmt) return;
    wchar_t msg[768];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(msg, _countof(msg), _TRUNCATE, fmt, ap);
    va_end(ap);
    WCHAR dir[MAX_PATH] = {};
    if (Wh_GetModStoragePath(dir, ARRAYSIZE(dir)) == 0 || !dir[0]) return;
    std::wstring path = std::wstring(dir) + L"\\diagnostics.log";
    std::lock_guard<std::mutex> lock(g_diagLogMx);
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER sz{};
    if (GetFileSizeEx(h, &sz) && sz.QuadPart > 512 * 1024) {
        CloseHandle(h);
        MoveFileExW(path.c_str(), (path + L".old").c_str(), MOVEFILE_REPLACE_EXISTING);
        h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
    }
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t line[1024];
    swprintf(line, 1024, L"%04u-%02u-%02u %02u:%02u:%02u %s\r\n", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, msg);
    const int n = WideCharToMultiByte(CP_UTF8, 0, line, -1, nullptr, 0, nullptr, nullptr);
    if (n > 1) {
        std::string utf8((size_t)n - 1, '\0');
        WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8.data(), n - 1, nullptr, nullptr);
        DWORD wrote = 0;
        WriteFile(h, utf8.data(), (DWORD)utf8.size(), &wrote, nullptr);
    }
    CloseHandle(h);
}

// Reads a string value from Windhawk mod storage, growing the buffer as needed.
// Wh_GetStringValue returns 0 both for a missing value and for a buffer that is too
// small to hold it (it only clears the first character in that case), so a zero
// result means "retry with a bigger buffer" until the value fits or we hit the cap.
static std::wstring ReadStoredValue(PCWSTR name) {
    for (int cap = 256; cap <= 65536; cap *= 4) {
        std::vector<WCHAR> buf((size_t)cap, L'\0');
        size_t n = Wh_GetStringValue(name, buf.data(), (DWORD)buf.size());
        if (n > 0) return std::wstring(buf.data(), n);
    }
    return L"";
}

static std::wstring SanitizeField(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) {
        if (c == L'|' || c == L';' || c == L'\n' || c == L'\r') o += L' ';
        else if (c >= 32) o += c;
    }
    return Trim(o);
}

static std::wstring SerializeCapRules(const std::vector<CapRule>& rules) {
    std::wstring out = L"v1";
    for (const CapRule& r : rules) {
        wchar_t buf[64];
        swprintf(buf, 64, L"|%d,%d,%d,%d,%d,", r.period, r.limitGB, r.warnPct, r.scope, r.action);
        out += buf;
        out += SanitizeField(r.adapter);
    }
    return out;
}

static std::vector<CapRule> ParseCapRules(const std::wstring& text) {
    std::vector<CapRule> out;
    if (text.empty()) return out;
    std::vector<std::wstring> parts;
    size_t pos = 0;
    while (true) {
        size_t p = text.find(L'|', pos);
        if (p == std::wstring::npos) { parts.push_back(text.substr(pos)); break; }
        parts.push_back(text.substr(pos, p - pos));
        pos = p + 1;
    }
    if (parts.size() < 2 || parts[0] != L"v1") return out;
    for (size_t i = 1; i < parts.size() && (int)out.size() < kMaxCapRules; i++) {
        const std::wstring& p = parts[i];
        int f[5] = {};
        size_t a = 0;
        bool ok = true;
        for (int k = 0; k < 5; k++) {
            size_t c = p.find(L',', a);
            if (c == std::wstring::npos) { ok = false; break; }
            f[k] = _wtoi(p.substr(a, c - a).c_str());
            a = c + 1;
        }
        if (!ok) continue;
        CapRule r;
        r.period = ClampInt(f[0], 0, 2);
        r.limitGB = ClampInt(f[1], 0, 100000);
        r.warnPct = ClampInt(f[2], 1, 99);
        r.scope = ClampInt(f[3], 0, 1);
        r.action = ClampInt(f[4], 0, 2);
        r.adapter = p.substr(a);
        out.push_back(r);
    }
    return out;
}

static void PublishUiPrefsLocked() {
    g_textScalePct.store(ClampInt(g_uiPrefs.textScale, 85, 150));
    g_textQualityA.store(ClampInt(g_uiPrefs.textQuality, 0, 1));
    g_animEnabledA.store(g_uiPrefs.animEnabled != 0 ? 1 : 0);
    g_animTabsA.store(g_uiPrefs.animTabs != 0 ? 1 : 0);
    g_animSpeedMul.store((float)ClampInt(g_uiPrefs.animSpeed, 50, 200) / 100.0f);
    g_toastSecondsA.store((float)ClampInt(g_uiPrefs.toastSeconds, 1, 10));
    g_popupOpacityPct.store(ClampInt(g_uiPrefs.popupOpacity, 60, 100));
    g_updateIntervalMsA.store(kUpdateIntervalOptions[OptionIndex(kUpdateIntervalOptions, 5, g_uiPrefs.updateIntervalMs)]);
    g_minShowBpsA.store(kMinShowOptions[OptionIndex(kMinShowOptions, 5, g_uiPrefs.minShowBps)]);
    g_widgetWifiTipA.store(g_uiPrefs.wWifiTip ? 1 : 0);
    g_hotkeysEnabledA.store(g_uiPrefs.hotkeys ? 1 : 0);
    g_spikeToastMBA.store(kSpikeToastOptions[SpikeToastOptionIndex(g_uiPrefs.spikeToastMB)]);
    g_pauseMeteredA.store(g_uiPrefs.pauseOnMetered ? 1 : 0);
    g_pauseBatteryA.store(g_uiPrefs.pauseOnBattery ? 1 : 0);
    g_notifyUpdatesA.store(g_uiPrefs.notifyUpdates ? 1 : 0);
    g_quietEnabledA.store(g_uiPrefs.quietEnabled ? 1 : 0);
    g_quietStartA.store(ClampInt(g_uiPrefs.quietStart, 0, 1439) / kQuietStepMin * kQuietStepMin);
    g_quietEndA.store(ClampInt(g_uiPrefs.quietEnd, 0, 1439) / kQuietStepMin * kQuietStepMin);
    g_billingDayA.store(ClampInt(g_uiPrefs.billingDay, 1, 28));
    g_autoDimSecA.store(kAutoDimOptions[OptionIndex(kAutoDimOptions, 4, g_uiPrefs.autoDimSec)]);
    g_diagLogA.store(g_uiPrefs.diagLog ? 1 : 0);
}

static void LoadUiPrefs() {
    UiPrefs p;
    p.textScale = ClampInt(Wh_GetIntValue(L"UI.TextScale", p.textScale), 85, 150);
    p.textQuality = ClampInt(Wh_GetIntValue(L"UI.TextQuality", p.textQuality), 0, 1);
    p.fontFamily = Trim(ReadStoredValue(L"UI.FontFamily"));
    p.animEnabled = Wh_GetIntValue(L"UI.AnimEnabled", p.animEnabled) != 0 ? 1 : 0;
    p.animTabs = Wh_GetIntValue(L"UI.AnimTabs", p.animTabs) != 0 ? 1 : 0;
    p.animSpeed = ClampInt(Wh_GetIntValue(L"UI.AnimSpeed", p.animSpeed), 50, 200);
    p.toastSeconds = ClampInt(Wh_GetIntValue(L"UI.ToastSeconds", p.toastSeconds), 1, 10);
    p.startTab = ClampInt(Wh_GetIntValue(L"UI.StartTab", p.startTab), 0, 5);
    p.popupOpacity = ClampInt(Wh_GetIntValue(L"UI.PopupOpacity", p.popupOpacity), 60, 100);
    p.capDesktopNotify = Wh_GetIntValue(L"UI.CapDesktopNotify", p.capDesktopNotify) != 0 ? 1 : 0;
    p.hotkeys = Wh_GetIntValue(L"UI.Hotkeys", p.hotkeys) != 0 ? 1 : 0;
    p.spikeToastMB = kSpikeToastOptions[SpikeToastOptionIndex(Wh_GetIntValue(L"UI.SpikeToastMB", p.spikeToastMB))];
    p.updateIntervalMs = kUpdateIntervalOptions[OptionIndex(kUpdateIntervalOptions, 5, Wh_GetIntValue(L"UI.UpdateIntervalMs", p.updateIntervalMs))];
    p.minShowBps = kMinShowOptions[OptionIndex(kMinShowOptions, 5, Wh_GetIntValue(L"UI.MinShowBps", p.minShowBps))];
    p.speedConnections = kSpeedConnOptions[OptionIndex(kSpeedConnOptions, 4, Wh_GetIntValue(L"UI.SpeedConnections", p.speedConnections))];
    p.monthlyCapGB = ClampInt(Wh_GetIntValue(L"UI.MonthlyCapGB", -1), -1, 100000);
    p.capRules = ParseCapRules(ReadStoredValue(L"UI.CapRules"));
    p.wWifiTip = Wh_GetIntValue(L"UI.Widget.WifiTip", p.wWifiTip) != 0 ? 1 : 0;
    p.pauseOnMetered = Wh_GetIntValue(L"UI.PauseOnMetered", p.pauseOnMetered) != 0 ? 1 : 0;
    p.pauseOnBattery = Wh_GetIntValue(L"UI.PauseOnBattery", p.pauseOnBattery) != 0 ? 1 : 0;
    p.notifyUpdates = Wh_GetIntValue(L"UI.NotifyUpdates", p.notifyUpdates) != 0 ? 1 : 0;
    p.quietEnabled = Wh_GetIntValue(L"UI.QuietEnabled", p.quietEnabled) != 0 ? 1 : 0;
    p.quietStart = ClampInt(Wh_GetIntValue(L"UI.QuietStart", p.quietStart), 0, 1439) / kQuietStepMin * kQuietStepMin;
    p.quietEnd = ClampInt(Wh_GetIntValue(L"UI.QuietEnd", p.quietEnd), 0, 1439) / kQuietStepMin * kQuietStepMin;
    p.billingDay = ClampInt(Wh_GetIntValue(L"UI.BillingDay", p.billingDay), 1, 28);
    p.autoDimSec = kAutoDimOptions[OptionIndex(kAutoDimOptions, 4, Wh_GetIntValue(L"UI.AutoDimSec", p.autoDimSec))];
    p.diagLog = Wh_GetIntValue(L"UI.DiagLog", p.diagLog) != 0 ? 1 : 0;
    std::lock_guard<std::mutex> lock(g_uiPrefsMx);
    g_uiPrefs = p;
    PublishUiPrefsLocked();
}

static UiPrefs GetUiPrefs() {
    std::lock_guard<std::mutex> lock(g_uiPrefsMx);
    return g_uiPrefs;
}

// persist=false is used while dragging a slider; the value is saved on mouse-up.
static void ApplyUiPrefs(const UiPrefs& p, bool persist) {
    std::lock_guard<std::mutex> lock(g_uiPrefsMx);
    g_uiPrefs = p;
    g_uiPrefs.textScale = ClampInt(g_uiPrefs.textScale, 85, 150);
    g_uiPrefs.textQuality = ClampInt(g_uiPrefs.textQuality, 0, 1);
    g_uiPrefs.animEnabled = g_uiPrefs.animEnabled ? 1 : 0;
    g_uiPrefs.animTabs = g_uiPrefs.animTabs ? 1 : 0;
    g_uiPrefs.animSpeed = ClampInt(g_uiPrefs.animSpeed, 50, 200);
    g_uiPrefs.toastSeconds = ClampInt(g_uiPrefs.toastSeconds, 1, 10);
    g_uiPrefs.startTab = ClampInt(g_uiPrefs.startTab, 0, 5);
    g_uiPrefs.popupOpacity = ClampInt(g_uiPrefs.popupOpacity, 60, 100);
    g_uiPrefs.capDesktopNotify = g_uiPrefs.capDesktopNotify ? 1 : 0;
    g_uiPrefs.hotkeys = g_uiPrefs.hotkeys ? 1 : 0;
    g_uiPrefs.spikeToastMB = kSpikeToastOptions[SpikeToastOptionIndex(g_uiPrefs.spikeToastMB)];
    g_uiPrefs.updateIntervalMs = kUpdateIntervalOptions[OptionIndex(kUpdateIntervalOptions, 5, g_uiPrefs.updateIntervalMs)];
    g_uiPrefs.minShowBps = kMinShowOptions[OptionIndex(kMinShowOptions, 5, g_uiPrefs.minShowBps)];
    g_uiPrefs.speedConnections = kSpeedConnOptions[OptionIndex(kSpeedConnOptions, 4, g_uiPrefs.speedConnections)];
    g_uiPrefs.monthlyCapGB = ClampInt(g_uiPrefs.monthlyCapGB, -1, 100000);
    g_uiPrefs.wWifiTip = g_uiPrefs.wWifiTip ? 1 : 0;
    g_uiPrefs.pauseOnMetered = g_uiPrefs.pauseOnMetered ? 1 : 0;
    g_uiPrefs.pauseOnBattery = g_uiPrefs.pauseOnBattery ? 1 : 0;
    g_uiPrefs.notifyUpdates = g_uiPrefs.notifyUpdates ? 1 : 0;
    g_uiPrefs.quietEnabled = g_uiPrefs.quietEnabled ? 1 : 0;
    g_uiPrefs.quietStart = ClampInt(g_uiPrefs.quietStart, 0, 1439) / kQuietStepMin * kQuietStepMin;
    g_uiPrefs.quietEnd = ClampInt(g_uiPrefs.quietEnd, 0, 1439) / kQuietStepMin * kQuietStepMin;
    g_uiPrefs.billingDay = ClampInt(g_uiPrefs.billingDay, 1, 28);
    g_uiPrefs.autoDimSec = kAutoDimOptions[OptionIndex(kAutoDimOptions, 4, g_uiPrefs.autoDimSec)];
    g_uiPrefs.diagLog = g_uiPrefs.diagLog ? 1 : 0;
    PublishUiPrefsLocked();
    if (!persist) return;
    Wh_SetIntValue(L"UI.TextScale", g_uiPrefs.textScale);
    Wh_SetIntValue(L"UI.TextQuality", g_uiPrefs.textQuality);
    Wh_SetStringValue(L"UI.FontFamily", g_uiPrefs.fontFamily.c_str());
    Wh_SetIntValue(L"UI.AnimEnabled", g_uiPrefs.animEnabled);
    Wh_SetIntValue(L"UI.AnimTabs", g_uiPrefs.animTabs);
    Wh_SetIntValue(L"UI.AnimSpeed", g_uiPrefs.animSpeed);
    Wh_SetIntValue(L"UI.ToastSeconds", g_uiPrefs.toastSeconds);
    Wh_SetIntValue(L"UI.StartTab", g_uiPrefs.startTab);
    Wh_SetIntValue(L"UI.PopupOpacity", g_uiPrefs.popupOpacity);
    Wh_SetIntValue(L"UI.CapDesktopNotify", g_uiPrefs.capDesktopNotify);
    Wh_SetIntValue(L"UI.Hotkeys", g_uiPrefs.hotkeys);
    Wh_SetIntValue(L"UI.SpikeToastMB", g_uiPrefs.spikeToastMB);
    Wh_SetIntValue(L"UI.UpdateIntervalMs", g_uiPrefs.updateIntervalMs);
    Wh_SetIntValue(L"UI.MinShowBps", g_uiPrefs.minShowBps);
    Wh_SetIntValue(L"UI.SpeedConnections", g_uiPrefs.speedConnections);
    Wh_SetIntValue(L"UI.MonthlyCapGB", g_uiPrefs.monthlyCapGB);
    Wh_SetStringValue(L"UI.CapRules", SerializeCapRules(g_uiPrefs.capRules).c_str());
    Wh_SetIntValue(L"UI.Widget.WifiTip", g_uiPrefs.wWifiTip);
    Wh_SetIntValue(L"UI.PauseOnMetered", g_uiPrefs.pauseOnMetered);
    Wh_SetIntValue(L"UI.PauseOnBattery", g_uiPrefs.pauseOnBattery);
    Wh_SetIntValue(L"UI.NotifyUpdates", g_uiPrefs.notifyUpdates);
    Wh_SetIntValue(L"UI.QuietEnabled", g_uiPrefs.quietEnabled);
    Wh_SetIntValue(L"UI.QuietStart", g_uiPrefs.quietStart);
    Wh_SetIntValue(L"UI.QuietEnd", g_uiPrefs.quietEnd);
    Wh_SetIntValue(L"UI.BillingDay", g_uiPrefs.billingDay);
    Wh_SetIntValue(L"UI.AutoDimSec", g_uiPrefs.autoDimSec);
    Wh_SetIntValue(L"UI.DiagLog", g_uiPrefs.diagLog);
    WakeWorker();  // a changed refresh interval applies at the next worker wait
}

// ---------------------------------------------------------------------------
// Round 9: speed-test result shown briefly in the pill after a test finishes
// ---------------------------------------------------------------------------
enum WidgetResultKind { WRES_NONE = 0, WRES_SPEED = 1 };
static const ULONGLONG kWidgetResultFlashMs = 3600;
static std::mutex g_widgetResultMx;
static int g_widgetResultKind = WRES_NONE;
static std::wstring g_widgetResultLabel;
static ULONGLONG g_widgetResultUntil = 0;
static std::atomic<ULONGLONG> g_widgetLastTrafficTick{0};
static std::atomic<ULONGLONG> g_widgetStartTick{0};

static void WidgetArmTestResult(int kind, const std::wstring& label) {
    if (kind == WRES_NONE || label.empty()) return;
    std::lock_guard<std::mutex> lock(g_widgetResultMx);
    g_widgetResultKind = kind;
    g_widgetResultLabel = label;
    g_widgetResultUntil = GetTickCount64() + kWidgetResultFlashMs;
}

static bool WidgetGetTestResult(int& kind, std::wstring& label, ULONGLONG now) {
    std::lock_guard<std::mutex> lock(g_widgetResultMx);
    if (g_widgetResultKind == WRES_NONE || g_widgetResultUntil <= now) return false;
    kind = g_widgetResultKind;
    label = g_widgetResultLabel;
    return true;
}

static bool WidgetTestResultFlashActive() {
    std::lock_guard<std::mutex> lock(g_widgetResultMx);
    return g_widgetResultKind != WRES_NONE && g_widgetResultUntil > GetTickCount64();
}

static void WidgetClearTestResultFlash() {
    std::lock_guard<std::mutex> lock(g_widgetResultMx);
    g_widgetResultKind = WRES_NONE; g_widgetResultLabel.clear(); g_widgetResultUntil = 0;
}

// Animation rate scaled by the user's animation speed; effectively instant when animations are off.
static float AnimRate(float base) {
    if (!g_animEnabledA.load()) return 1000000.0f;
    return base * g_animSpeedMul.load();
}

// ---------------------------------------------------------------------------
// Data-limit rules: period windows, alerts and cutting the connection
// ---------------------------------------------------------------------------
static int CapPeriodKey(const CapRule& r, int32_t day) {
    if (r.period == kCapPeriodDaily) return day;
    if (r.period == kCapPeriodWeekly) return (int)(day >= 0 ? day / 7 : (day - 6) / 7);
    return MonthKeyFromDay(day);
}

static const wchar_t* CapPeriodName(int period) {
    return period == kCapPeriodDaily ? L"Daily" : (period == kCapPeriodWeekly ? L"Weekly" : L"Monthly");
}

// 0 = fine, 1 = warning threshold reached, 2 = limit reached.
static int ComputeLimitAlertLevel(uint64_t bytes, int limitGB, int warnPct) {
    if (limitGB <= 0) return 0;
    double capBytes = (double)limitGB * 1024.0 * 1024.0 * 1024.0;
    if (capBytes <= 0.0) return 0;
    double ratio = (double)bytes / capBytes;
    if (ratio >= 1.0) return 2;
    if (warnPct >= 1 && warnPct < 100 && ratio * 100.0 >= (double)warnPct) return 1;
    return 0;
}

static std::wstring LimitAlertMessage(const CapRule& r, int level, uint64_t bytes, bool cutDone) {
    double capBytes = (double)r.limitGB * 1024.0 * 1024.0 * 1024.0;
    double pct = capBytes > 0 ? (double)bytes / capBytes * 100.0 : 0.0;
    if (pct > 9999.0) pct = 9999.0;
    wchar_t pctBuf[32];
    swprintf(pctBuf, 32, L"%.0f%%", pct);
    std::wstring name = std::wstring(CapPeriodName(r.period)) + L" limit ";
    if (level >= 2) {
        std::wstring msg = name + L"reached \u00B7 " + FormatBytes(bytes) + L" of " + FormatBytes((uint64_t)llround(capBytes)) + L" (" + pctBuf + L")";
        if (cutDone) msg += L" \u00B7 connection cut";
        return msg;
    }
    return name + pctBuf + L" used \u00B7 " + FormatBytes(bytes) + L" of " + FormatBytes((uint64_t)llround(capBytes));
}

static std::wstring AdapterAliasArg(const std::wstring& alias) {
    std::wstring o;
    for (wchar_t c : alias) if (c != L'"' && c >= 32) o += c;
    return Trim(o);
}

// Runs netsh hidden and waits for it. Returns true when the command succeeded.
static bool RunNetsh(const std::wstring& args, DWORD timeoutMs = 8000) {
    std::wstring exe = L"netsh.exe";
    std::wstring cmd = L"netsh.exe " + args;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');
    if (!CreateProcessW(exe.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return false;
    DWORD wr = WaitForSingleObject(pi.hProcess, timeoutMs);
    DWORD code = 1;
    if (wr == WAIT_OBJECT_0) GetExitCodeProcess(pi.hProcess, &code);
    if (wr != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 1);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return wr == WAIT_OBJECT_0 && code == 0;
}

static bool SetAdapterAdminEnabled(const std::wstring& alias, bool enable) {
    std::wstring name = AdapterAliasArg(alias);
    if (name.empty()) return false;
    return RunNetsh(L"interface set interface name=\"" + name + L"\" admin=" + (enable ? L"enable" : L"disable"));
}

static std::vector<std::wstring> ListBlockedAdapters() {
    std::vector<std::wstring> out;
    std::wstring raw = ReadStoredValue(L"UI.BlockedAdapters");
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t p = raw.find(L'|', pos);
        std::wstring item = Trim(raw.substr(pos, p == std::wstring::npos ? std::wstring::npos : p - pos));
        if (!item.empty() && std::find(out.begin(), out.end(), item) == out.end()) out.push_back(item);
        if (p == std::wstring::npos) break;
        pos = p + 1;
    }
    return out;
}

static void RememberBlockedAdapter(const std::wstring& alias) {
    std::wstring name = AdapterAliasArg(alias);
    if (name.empty()) return;
    std::vector<std::wstring> list = ListBlockedAdapters();
    if (std::find(list.begin(), list.end(), name) != list.end()) return;
    list.push_back(name);
    std::wstring out;
    for (size_t i = 0; i < list.size(); i++) { if (i) out += L"|"; out += list[i]; }
    Wh_SetStringValue(L"UI.BlockedAdapters", out.c_str());
}

static void SetBlockedAdapters(const std::vector<std::wstring>& list) {
    std::wstring out;
    for (size_t i = 0; i < list.size(); i++) { if (i) out += L"|"; out += list[i]; }
    Wh_SetStringValue(L"UI.BlockedAdapters", out.c_str());
}

