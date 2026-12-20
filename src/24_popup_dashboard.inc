// ===========================================================================
// Popup Dashboard (5 Tabs: Today | Apps | Daily | Monthly | Speed)
// ===========================================================================
enum class PopupTab { Today = 0, Apps = 1, Daily = 2, Monthly = 3, Speed = 4 };
static const int kPopupTabCount = 5;

static PopupTab TabFromPersisted(int v, PopupTab fallback) {
    return (v >= 0 && v < kPopupTabCount) ? (PopupTab)v : fallback;
}

enum HitId {
    HIT_NONE = -1,
    HIT_CLOSE = 0, HIT_PAUSE = 1, HIT_THEME = 2, HIT_SOURCE = 3,
    HIT_SETTINGS = 4, HIT_EXPORT = 5, HIT_RESET = 6,
    HIT_TAB_0 = 7, HIT_TAB_1 = 8, HIT_TAB_2 = 9, HIT_TAB_3 = 10,
    HIT_TODAY_RANGE_0 = 11, HIT_TODAY_RANGE_1 = 12, HIT_TODAY_RANGE_2 = 63,  // 60 s / 60 min / 24 h graph range
    HIT_TODAY_SUB_0 = 13, HIT_TODAY_SUB_1 = 14,
    HIT_DAILY_7 = 15, HIT_DAILY_30 = 16, HIT_DAILY_90 = 17, HIT_DAILY_ALL = 18,
    HIT_DAILY_SUB_0 = 19, HIT_DAILY_SUB_1 = 20,
    HIT_MONTHLY_SUB_0 = 21, HIT_MONTHLY_SUB_1 = 22,
    HIT_APP_FLT_0 = 23, HIT_APP_FLT_1 = 24, HIT_APP_FLT_2 = 25,
    HIT_APP_TF_0 = 26, HIT_APP_TF_1 = 27, HIT_APP_TF_2 = 28, HIT_APP_TF_3 = 29,
    HIT_APP_GRANT = 30, HIT_APP_INSP_CLOSE = 31,
    HIT_APP_SORT_NAME = 32, HIT_APP_SORT_DOWN = 33, HIT_APP_SORT_UP = 34, HIT_APP_SORT_TOTAL = 35,
    HIT_PIN = 36,
    HIT_APP_LIM_0 = 37, HIT_APP_LIM_1 = 38, HIT_APP_LIM_2 = 39, HIT_APP_LIM_3 = 40,
    HIT_TAB_4 = 41,
    HIT_SPEED_RUN = 42, HIT_SPEED_CONN_L = 43, HIT_SPEED_CONN_R = 44,
    HIT_SPEED_ALL = 45, HIT_SPEED_PING = 46,
    HIT_SPEED_ROW_0 = 47,  // + index into kSpeedSources (one hit per tester row)
    HIT_SPEED_SUB_0 = 57, HIT_SPEED_SUB_1 = 58,  // "Speed testers" / "Ping testers" views
    HIT_MONTHLY_PREV = 59, HIT_MONTHLY_NEXT = 60,  // month navigator on Monthly > Top Apps
    HIT_SPEED_SUB_2 = 61, HIT_SPEED_HIST_CLEAR = 62,  // "History" view and its Clear button
    HIT_APP_TREND_7 = 64, HIT_APP_TREND_30 = 65,  // inspector trend range: last 7 / last 30 days
    HIT_SPEED_SHARE = 66,                         // v1.3.0: Copy result button on the Speed tab
    HIT_COUNT = 67
};

struct AnimState {
    bool running = false;
    ULONGLONG lastTick = 0;
    float popupAlpha = 0.0f, targetPopupAlpha = 0.0f, openReveal = 0.0f;
    float tabPos = 0.0f, todaySubPos = 0.0f, todayRangePos = 0.0f;
    float dailyRangePos = 1.0f, dailySubPos = 0.0f, monthlySubPos = 0.0f;
    float appFilterPos = 0.0f, appTfPos = 0.0f, appLimitPos = 0.0f, appTrendPos = 0.0f;
    float speedPhasePos = 0.0f, speedSubPos = 0.0f;
    float chartReveal = 1.0f, appChartReveal = 1.0f;
    float hoverCrosshairX = 0.0f, hoverAlpha = 0.0f;
    bool crosshairSeeded = false;
    float scrollToday = 0.0f, targetScrollToday = 0.0f;
    float scrollApps = 0.0f, targetScrollApps = 0.0f;
    float scrollDaily = 0.0f, targetScrollDaily = 0.0f;
    float scrollMonthly = 0.0f, targetScrollMonthly = 0.0f;
    float scrollSpeed = 0.0f, targetScrollSpeed = 0.0f;
    float scrollPing = 0.0f, targetScrollPing = 0.0f;   // ping list has its own scroll offset
    float scrollSpeedHist = 0.0f, targetScrollSpeedHist = 0.0f;   // measurement history list
    float rowHoverY = 0.0f, rowHoverAlpha = 0.0f;
    bool rowHoverSeeded = false;
    float toastTimer = 0.0f, toastTotal = 0.0f, toastAlpha = 0.0f;
    std::wstring toastText;
    bool toastSuccess = true;
    // Tab slide: prevTab -> g_tab, tabDir +1 when moving to a later tab (content slides up), -1 otherwise.
    float tabSlide = 1.0f;
    PopupTab prevTab = PopupTab::Today;
    int tabDir = 0;
    // Settings page
    float scrollSettings = 0.0f, targetScrollSettings = 0.0f, settingsReveal = 1.0f;
    bool caretOn = true;
    float caretTimer = 0.0f;
    std::array<float, HIT_COUNT> hover{};
    std::array<float, HIT_COUNT> press{};
};

static AnimState g_anim;
static PopupTab g_tab = PopupTab::Today;

// ---------------------------------------------------------------------------
// Motion channels: damped springs behind the switches, pills and reveals
// ---------------------------------------------------------------------------
// Each animated value keeps a velocity so a re-target mid-flight keeps its momentum (rapid
// clicks bend the pill's path instead of restarting it). zeta < 1 gives a small overshoot on
// pills, zeta near 1 settles flat for moving content. Animations off snaps immediately.
enum AnimChan : int {
    AC_TAB_POS = 0, AC_TAB_SLIDE, AC_OPEN_REVEAL, AC_SETTINGS_REVEAL, AC_SPEED_PHASE,
    AC_TODAY_SUB, AC_TODAY_RANGE, AC_DAILY_RANGE, AC_DAILY_SUB, AC_MONTHLY_SUB,
    AC_APP_FILTER, AC_APP_TF, AC_APP_LIMIT, AC_APP_TREND, AC_SPEED_SUB,
    AC_CHART_REVEAL, AC_APP_CHART_REVEAL, AC_HOVER_X, AC_ROW_HOVER_Y,
    AC_COUNT
};
static float g_animVel[AC_COUNT] = {};

static bool StepSpring(int ch, float& cur, float target, float omega, float zeta, float dt) {
    if (!g_animEnabledA.load()) {
        const bool changed = cur != target || g_animVel[ch] != 0.0f;
        cur = target; g_animVel[ch] = 0.0f;
        return changed;
    }
    float v = g_animVel[ch];
    float d = cur - target;
    if (fabsf(d) < 0.0010f && fabsf(v) < 0.004f) {
        const bool changed = cur != target || v != 0.0f;
        cur = target; g_animVel[ch] = 0.0f;
        return changed;
    }
    dt = std::min(dt, 0.05f);
    const float w = std::min(omega * g_animSpeedMul.load(), 200.0f);
    const int steps = std::max(1, (int)ceilf(dt * 480.0f));
    const float h = dt / (float)steps;
    for (int i = 0; i < steps; i++) {
        const float a = -w * w * d - 2.0f * zeta * w * v;
        v += a * h;
        d += v * h;
    }
    cur = target + d;
    g_animVel[ch] = v;
    if (fabsf(cur - target) < 0.0010f && fabsf(v) < 0.004f) { cur = target; g_animVel[ch] = 0.0f; }
    return true;
}

static void ResetAllSprings() { for (int i = 0; i < AC_COUNT; i++) g_animVel[i] = 0.0f; }
static void ResetSpring(int ch) { g_animVel[ch] = 0.0f; }
static bool g_popupVisible = false;
static bool g_popupResizing = false;          // sizing loop active (WM_ENTERSIZEMOVE..WM_EXITSIZEMOVE)
static ULONGLONG g_popupResizeEndAt = 0;      // tick when the last resize drag ended
static const ULONGLONG kPopupResizeGraceMs = 450;  // keep the dashboard open right after a resize drag
static int g_todaySubView = 1;    // 1 = By app (Top apps table, the round 16 home view), 0 = By hour
static int g_todayRange = 0;      // Today graph range: 0 = 60 seconds, 1 = 60 minutes, 2 = 24 hours
static int g_pinnedBucket = -1;   // graph bucket pinned by a click (full app list card stays open)
static int g_dailySubView = 0;    // 0 = Days, 1 = Day Apps
static int g_monthlySubView = 0;  // 0 = Months, 1 = Top Apps
static int g_monthlyMonthKey = 0; // month shown in Monthly > Top Apps (0 = current month)

static int MonthlyCurrentKey() {
    SYSTEMTIME st;
    GetLocalTime(&st);
    return MonthKeyFromDay(LocalDayFromSystemTime(st));
}

// The month the Monthly tab's Top Apps list covers, never later than the current month.
static int MonthlyShownKey(int currentKey) {
    int key = g_monthlyMonthKey > 0 ? g_monthlyMonthKey : currentKey;
    return key > currentKey ? currentKey : key;
}

// Moves the Top Apps month by delta months, clamped to [earliest recorded month, current month].
// Stepping back to the current month resets to "follow the current month".
static void StepMonthlyMonth(int delta) {
    const int cur = MonthlyCurrentKey();
    int minKey = cur;
    for (const auto& m : g_history.GetMonths()) minKey = std::min(minKey, m.first);
    int key = ClampInt(MonthlyShownKey(cur) + delta, minKey, cur);
    g_monthlyMonthKey = key == cur ? 0 : key;
}
static int g_speedSubView = 0;    // 0 = Speed testers, 1 = Ping testers, 2 = History
static int g_dailyRange = 30;
static int32_t g_selectedDay = 0;
static int32_t g_dailyScrolledDay = -1;
static AppFilter g_appFilter = AppFilter::All;
static AppTimeframe g_appTimeframe = AppTimeframe::Live;
static int g_appTrendDays = 7;    // Apps inspector trend range: 7 or 30 days
static AppSort g_appSort = AppSort::Speed;
static bool g_appSortAsc = false;
static int g_appLimit = 0;  // 0 = show all matching apps, otherwise top N after sorting
static const int kAppLimitOptions[4] = {0, 10, 25, 50};
static int AppLimitIndex(int limit) {
    for (int i = 0; i < 4; i++) if (kAppLimitOptions[i] == limit) return i;
    return 0;
}
static std::wstring g_selectedAppKey;
static bool g_showSettings = false;   // Settings page replaces the tab content while true
static bool g_showShortcuts = false;  // v1.3.0: F1 shortcut sheet overlay
static bool g_showWelcome = false;    // v1.3.0: first-run welcome card overlay
static int g_setEdit = -1;            // -1 none, -2 search box, otherwise an edit field code
static std::wstring g_setEditBuf;     // text being typed in the focused field
static std::wstring g_setSearch;      // settings search query
static int g_setHoverRow = -1, g_setHoverPart = -1;
static int g_setDragRow = -1;
static RectF g_setDragTrack;
static int g_hoverBucket = -1, g_hoverRow = -1;
static REAL g_hoverCursorX = 0, g_hoverCursorY = 0;   // pointer position (client px) over the Today graph
static HitId g_hoveredHit = HIT_NONE, g_pressedHit = HIT_NONE;
static bool g_trackingMouse = false;
static ULONGLONG g_popupHiddenAt = 0;

static const REAL kPopupBaseW = 800.0f;
static const REAL kPopupBaseH = 656.0f;
static const REAL kPopupMinW = 560.0f;
static const REAL kPopupMinH = 500.0f;
static int g_popupBaseW = 0, g_popupBaseH = 0;  // user-resized client size in 96-DPI units (0 = default)
static int g_popupPosX = 0, g_popupPosY = 0;    // user-dragged window top-left in 96-DPI units (valid when g_popupHasPos)
static bool g_popupHasPos = false;              // true once the user dragged the dashboard somewhere new
static int g_popupOpenX = 0, g_popupOpenY = 0;  // window position the popup was last placed at (docked or restored)
static const REAL kPlotGutter = 52.0f;

// Round 18 mixed design tokens: panels 10px, controls 6px (the flat Today chrome keeps 2px bars,
// 6px buttons, 6px icon buttons).
static REAL RPanel(REAL s) { return 10.0f * s; }
static REAL RCtrl(REAL s) { return 6.0f * s; }

static void StartPopupAnim(HWND hwnd) {
    if (hwnd && !g_anim.running) {
        g_anim.running = true;
        g_anim.lastTick = GetTickCount64();
        SetTimer(hwnd, IDT_POPUP_ANIM, 16, nullptr);
    }
}

// Pushes the current opacity preference onto the layered popup immediately. Called while the
// Window opacity slider is dragged so the open window changes live instead of on next reopen.
static void ApplyPopupOpacityNow(HWND hwnd) {
    if (!hwnd) return;
    float op = (float)ClampInt(g_popupOpacityPct.load(), 60, 100) / 100.0f;
    BYTE alpha = (BYTE)ClampInt((int)lround(ClampFloat(g_anim.popupAlpha, 0.0f, 1.0f) * op * 255.0f), 0, 255);
    SetLayeredWindowAttributes(hwnd, 0, alpha, LWA_ALPHA);
}

static void TriggerToast(HWND hwnd, const std::wstring& msg, bool success = true, float seconds = 0.0f) {
    g_anim.toastText = msg; g_anim.toastSuccess = success;
    g_anim.toastTimer = seconds > 0.0f ? seconds : g_toastSecondsA.load();
    g_anim.toastTotal = g_anim.toastTimer;
    g_anim.toastAlpha = std::max(g_anim.toastAlpha, 0.05f);
    StartPopupAnim(hwnd);
}

static void ShowCapAlertToast(HWND hwnd, int level, const Settings& set) {
    const int capGB = EffectiveMonthlyCapGB(set, GetUiPrefs());
    if (!hwnd || level <= 0 || capGB <= 0) return;
    uint64_t monthBytes = g_history.GetMonthTotal(MonthKeyFromDay(LocalDayNow())).Total();
    TriggerToast(hwnd, CapAlertMessage(level, monthBytes, capGB), level == 1, 6.0f);  // cap alerts stay readable longer
}

static int DailyRangeIndex(int range) { return range == 7 ? 0 : (range == 30 ? 1 : (range == 90 ? 2 : 3)); }
static void UpdatePopupAppearance(HWND hwnd);

// ETW access / Grant Access state.
// - CanGrant:         access denied and granting can help right now. StartTrace only needs
//                     Performance Log Users membership, but enabling the Kernel-Network
//                     provider additionally needs TRACELOG_GUID_ENABLE on the provider's
//                     own DACL (by default only SYSTEM, LOCAL SERVICE and Administrators
//                     have it), so the group alone is not enough.
// - NeedsRelogon:     the account is already in Performance Log Users, but the current
//                     logon token was created before that membership existed, so ETW stays
//                     denied until the user signs out and back in.
// - Retry:            ETW failed to start for a reason other than missing access; retrying
//                     is the only action, no elevation is involved.
enum class EtwGrantState { None = 0, CanGrant = 1, NeedsRelogon = 2, Retry = 3 };

static EtwGrantState DecideEtwGrantState(bool etwActive, bool accessDenied, DWORD lastError, bool tokenHasGroup, bool accountInGroup) {
    if (etwActive) return EtwGrantState::None;
    if (!accessDenied) return lastError ? EtwGrantState::Retry : EtwGrantState::None;
    if (tokenHasGroup) return EtwGrantState::CanGrant;
    if (accountInGroup) return EtwGrantState::NeedsRelogon;
    return EtwGrantState::CanGrant;
}

// Localized name of the built-in "Performance Log Users" group (S-1-5-32-559).
// `net localgroup` only accepts the name as displayed by this Windows installation.
static std::wstring PerfLogUsersGroupName() {
    static const wchar_t* kFallback = L"Performance Log Users";
    BYTE sidBuf[SECURITY_MAX_SID_SIZE] = {};
    DWORD sidSize = sizeof(sidBuf);
    if (!CreateWellKnownSid(WinBuiltinPerfLoggingUsersSid, nullptr, (PSID)sidBuf, &sidSize)) return kFallback;
    WCHAR name[256] = {}, domain[256] = {};
    DWORD nameLen = ARRAYSIZE(name), domainLen = ARRAYSIZE(domain);
    SID_NAME_USE use{};
    if (!LookupAccountSidW(nullptr, (PSID)sidBuf, name, &nameLen, domain, &domainLen, &use) || !name[0]) return kFallback;
    return name;
}

static bool CurrentTokenHasPerfLogUsers() {
    BYTE sidBuf[SECURITY_MAX_SID_SIZE] = {};
    DWORD sidSize = sizeof(sidBuf);
    if (!CreateWellKnownSid(WinBuiltinPerfLoggingUsersSid, nullptr, (PSID)sidBuf, &sidSize)) return false;
    BOOL isMember = FALSE;
    return CheckTokenMembership(nullptr, (PSID)sidBuf, &isMember) && isMember;
}

// Accounts can be members of the group without the current token carrying it (checked
// via the local group database rather than the token), which is the sign-out case.
static bool IsUserInPerfLogUsersGroup(const std::wstring& user) {
    BYTE userSid[SECURITY_MAX_SID_SIZE] = {};
    DWORD sidSize = sizeof(userSid);
    WCHAR domain[256] = {};
    DWORD domainLen = ARRAYSIZE(domain);
    SID_NAME_USE use{};
    if (user.empty() || !LookupAccountNameW(nullptr, user.c_str(), (PSID)userSid, &sidSize, domain, &domainLen, &use)) return false;
    std::wstring group = PerfLogUsersGroupName();
    LOCALGROUP_MEMBERS_INFO_0* members = nullptr;
    DWORD read = 0, total = 0;
    NET_API_STATUS st = NetLocalGroupGetMembers(nullptr, group.c_str(), 0, (LPBYTE*)&members, MAX_PREFERRED_LENGTH, &read, &total, nullptr);
    if (st != NERR_Success || !members) return false;
    bool member = false;
    for (DWORD i = 0; i < read; i++) {
        if (members[i].lgrmi0_sid && EqualSid(members[i].lgrmi0_sid, (PSID)userSid)) { member = true; break; }
    }
    NetApiBufferFree(members);
    return member;
}

static EtwGrantState GetEtwGrantState() {
#ifdef TNM_PROBE_GRANT_STATE
    // Render probe hook (probe_standalone.cpp only; never defined in a real build): force one
    // of the four banner states with TNM_PROBE_GRANT_STATE=0..3.
    {
        WCHAR forcedBuf[8] = {};
        if (GetEnvironmentVariableW(L"TNM_PROBE_GRANT_STATE", forcedBuf, ARRAYSIZE(forcedBuf)) > 0 &&
            forcedBuf[0] >= L'0' && forcedBuf[0] <= L'3') {
            return (EtwGrantState)(forcedBuf[0] - L'0');
        }
    }
#endif
    const bool active = g_etwActive.load();
    const bool denied = g_etwAccessDenied.load();
    const DWORD lastError = g_etwLastError.load();
    if (active) return EtwGrantState::None;
    if (!denied) return lastError ? EtwGrantState::Retry : EtwGrantState::None;
    const bool tokenHas = CurrentTokenHasPerfLogUsers();
    bool inGroup = false;
    if (!tokenHas) {
        WCHAR user[256] = {};
        DWORD ulen = ARRAYSIZE(user);
        inGroup = GetUserNameW(user, &ulen) && user[0] && IsUserInPerfLogUsersGroup(user);
    }
    return DecideEtwGrantState(false, true, lastError, tokenHas, inGroup);
}

struct PopupLayout {
    REAL s = 1, W = 0, H = 0, m = 24, contentY = 0, contentBottom = 0;
    bool contentOk = false;
    REAL headerBottom = 0, footerTop = 0;   // round 16: y of the header / footer hairline
    RectF brandRect, tabsOuter, tabs[5], themeBtn, pinBtn, pauseBtn, closeBtn;
    RectF sourcePill, settingsBtn, exportBtn, resetBtn;

    // Today
    RectF stats[4], todayCard, todayPlot;
    RectF todayListCard, todaySubOuter, todaySub0, todaySub1, todayListView;
    std::vector<int> todayRows;
    std::vector<AppRowView> todayApps;

    // Apps
    bool showGrantBanner = false, grantNeedsRelogon = false, grantIsRetry = false, hasInspector = false;
    RectF grantBanner, grantBtn;
    RectF appFilterOuter, appFilters[3], appTfOuter, appTfs[4];
    RectF appLimOuter, appLims[4];  // row limit selector: All / 10 / 25 / 50
    RectF appInspCard, appInspPlot, appInspClose, appTrendOuter, appTrend[2];
    RectF appListCard, appListView, appColName, appColDown, appColUp, appColTotal;
    std::vector<AppRowView> appRows;

    RectF todayRangeOuter, todayRange[3];   // "60 s | 60 min | 24 h" switch on the Today graph card

    // Daily
    RectF dailyCard, dailyPlot, dailyLabels, dailyListCard, dailyListView;
    RectF dailyRangeOuter, dailyRange[4], dailySubOuter, dailySub0, dailySub1;
    std::vector<int32_t> dailyDays;
    std::vector<AppRowView> dailyApps;
    int32_t selectedDay = 0;

    // Monthly
    RectF monthlyStats[3], capRect;
    bool hasCap = false;
    RectF monthlyCard, monthlyPlot, monthlyLabels, monthlyListCard, monthlyListView;
    RectF monthlySubOuter, monthlySub0, monthlySub1;
    RectF monthlyPrev, monthlyNext, monthlyMonthLabel;  // month navigator (Monthly > Top Apps only)
    std::vector<std::pair<int, Flow>> monthlyMonths;
    std::vector<AppRowView> monthlyApps;

    // Speed test: headline cards, control row, and one scrollable card with tester + region rows
    RectF speedStats[3], speedCard, speedView, speedRunBtn, speedAllBtn, speedPingBtn, speedConnOuter, speedConnL, speedConnR, speedShareBtn;
    RectF speedHistClear;  // "Clear history" button on the History sub-view
    RectF speedSubOuter, speedSub0, speedSub1, speedSub2;  // "Speed testers | Ping testers | History" switch
    REAL speedTesterRowH = 0, speedRegionRowH = 0, speedHeaderH = 0, speedContentH = 0, speedHistoryChartH = 0;

    // Settings page (replaces the tab content while open)
    bool settingsOpen = false;
    RectF setSearch, setSearchClear, setBackBtn, setView;
};

struct PlotParts { RectF plot, labels; };
static PlotParts PlotPartsFor(const RectF& panel, REAL s, REAL headerH, REAL labelH) {
    PlotParts p;
    REAL pad = 16.0f * s, gutter = kPlotGutter * s;
    p.plot.X = panel.X + pad + gutter;
    p.plot.Width = std::max<REAL>(10 * s, panel.Width - pad * 2 - gutter);
    p.plot.Y = panel.Y + headerH * s;
    p.plot.Height = std::max<REAL>(20 * s, panel.Height - headerH * s - pad - 2 * s - labelH * s);
    p.labels = RectF(p.plot.X, p.plot.GetBottom() + 3 * s, p.plot.Width, labelH * s);
    return p;
}

// Round 16 home-screen metrics shared by layout, drawing and hit-testing.
static REAL TodayAppRowH(REAL s) { return 48.0f * s; }
static REAL TodayHourRowH(REAL s) { return 32.0f * s; }
// Round 19 flat list: every "by app" list (Apps tab, Daily > Apps, Monthly > Top apps) uses
// the same roomy 44px row so the name, sub-line and figures have space to breathe.
static REAL AppRowH(REAL s) { return 44.0f * s; }
// Round 19 flat list: the single-line period rows (Daily > Days, Monthly > Months) and the
// single-line ping rows share one 36px hour-like rhythm, just roomier than the old 28/29px.
static REAL PeriodRowH(REAL s) { return 36.0f * s; }
static REAL PingRowH(REAL s) { return 32.0f * s; }
static REAL ListRowHeight(PopupTab tab, int sub, REAL s) {
    if (tab == PopupTab::Today) return sub == 1 ? TodayAppRowH(s) : TodayHourRowH(s);
    if (tab == PopupTab::Apps) return AppRowH(s);
    if (tab == PopupTab::Daily) return sub == 1 ? AppRowH(s) : PeriodRowH(s);
    return sub == 1 ? AppRowH(s) : PeriodRowH(s);
}

// tabOverride >= 0 lays out that tab instead of the active one (used for the tab slide animation).
static PopupLayout BuildPopupLayoutFor(REAL W, REAL H, REAL s, int tabOverride = -1) {
    PopupLayout L;
    const PopupTab curTab = tabOverride >= 0 ? (PopupTab)tabOverride : g_tab;
    L.s = s; L.W = W; L.H = H;
    REAL m = 24.0f * s; L.m = m;
    REAL cw = std::max<REAL>(0, W - 2 * m);

    // Controls that hold text grow with the user's text size (capped) so labels keep their breathing room.
    // Growth starts above the 115% default so the classic 100-115% layout is unchanged.
    const REAL tz = 1.0f + std::max(0.0f, ClampFloat((float)g_textScalePct.load() / 100.0f, 1.0f, 1.5f) - 1.15f) * 0.6f;

    // Round 18 header (mix of the earlier chrome and the flat look): 56px tall, brand mark +
    // wordmark on the left, underline tabs beside it, then four 32px flat icon buttons on the
    // right: Pin, Pause, Settings, Close. Theme stays in the Settings page.
    const REAL hdrY = 8.0f * s, hdrH = 56.0f * s, btnSz = 32.0f * s, btnGap = 8.0f * s;
    L.headerBottom = hdrY + hdrH;
    L.closeBtn = RectF(W - m - btnSz, hdrY + (hdrH - btnSz) / 2.0f, btnSz, btnSz);
    L.settingsBtn = RectF(L.closeBtn.X - btnGap - btnSz, L.closeBtn.Y, btnSz, btnSz);
    L.pauseBtn = RectF(L.settingsBtn.X - btnGap - btnSz, L.closeBtn.Y, btnSz, btnSz);
    L.pinBtn = RectF(L.pauseBtn.X - btnGap - btnSz, L.closeBtn.Y, btnSz, btnSz);
    L.themeBtn = RectF(0, 0, 0, 0);

    // The brand block (24px mark + 8px gap + wordmark) gives way at narrow windows so five
    // 40px tabs always fit between it and the Pin button.
    REAL brandMax = std::max<REAL>(96.0f * s, L.pinBtn.X - 20.0f * s - 5.0f * 40.0f * s - 14.0f * s - m);
    L.brandRect = RectF(m, hdrY, std::min<REAL>(168.0f * s * tz, brandMax), hdrH);
    REAL tabX = L.brandRect.GetRight() + 14.0f * s, maxTabsX = L.pinBtn.X - 16.0f * s;
    REAL tabW = 76.0f * s * (1.0f + (tz - 1.0f) * 0.8f);
    if (tabX + tabW * kPopupTabCount > maxTabsX)
        tabW = std::max<REAL>(40.0f * s, (maxTabsX - tabX) / (REAL)kPopupTabCount);
    if (tabX + tabW * kPopupTabCount > maxTabsX)
        tabX = std::max<REAL>(m, maxTabsX - tabW * kPopupTabCount);
    // Tabs stop 5px above the header hairline so the 2px accent underline sits over the header,
    // not on top of the divider.
    L.tabsOuter = RectF(tabX, hdrY, tabW * kPopupTabCount, hdrH - 5.0f * s);
    for (int i = 0; i < kPopupTabCount; i++) L.tabs[i] = RectF(tabX + i * tabW, hdrY, tabW, hdrH - 5.0f * s);

    // Round 16 footer: 56px tall. Adapter select on the left, "Reset today" (danger text) and
    // "Export CSV" (1px strong border) on the right. Settings lives in the header now.
    const REAL footerH = 56.0f * s, footerY = H - footerH;
    L.footerTop = footerY;
    const REAL fBtnH = 32.0f * s, fBtnY = footerY + (footerH - fBtnH) / 2.0f;
    const REAL footBase = (104 + 112 + 40) * s;
    const REAL fts = ClampFloat(tz, 1.0f, std::max(1.0f, (cw - 120.0f * s) / footBase));
    REAL resetW = 104 * s * fts, exportW = 112 * s * fts;
    L.exportBtn = RectF(W - m - exportW, fBtnY, exportW, fBtnH);
    L.resetBtn = RectF(L.exportBtn.X - 10.0f * s - resetW, fBtnY, resetW, fBtnH);
    L.sourcePill = RectF(m, fBtnY, std::min(280.0f * s * fts, std::max(80 * s, L.resetBtn.X - m - 20 * s)), fBtnH);

    L.contentY = L.headerBottom + 20.0f * s;
    L.contentBottom = footerY - 16.0f * s;
    REAL ch = L.contentBottom - L.contentY;
    if (cw < 320 * s || ch < 220 * s) return L;
    L.contentOk = true;

    // Settings page: the footer becomes a search field on the left and a Done button on the right.
    L.settingsOpen = g_showSettings && tabOverride < 0;
    if (L.settingsOpen) {
        const REAL doneW = 84.0f * s * fts;
        L.setBackBtn = RectF(W - m - doneW, fBtnY, doneW, fBtnH);
        REAL sw = std::max(120.0f * s, L.setBackBtn.X - 12.0f * s - m);
        L.setSearch = RectF(m, fBtnY, sw, fBtnH);
        L.setSearchClear = RectF(L.setSearch.GetRight() - 34.0f * s, fBtnY, 34.0f * s, fBtnH);
        L.setView = RectF(m, L.contentY, cw, ch);
        return L;
    }

    SYSTEMTIME stNow;
    int32_t today = LocalDayNow(&stNow);
    const REAL gap = 11.0f * s;

    if (curTab == PopupTab::Today) {
        // Round 16 home screen: a three-column hero divided by hairlines, a flat 196px
        // throughput graph and a table-style Top apps section, all on the plain background.
        const bool combined = GetLiveInfo().combined;
        const REAL heroH = 92.0f * s * tz, hgap = 16.0f * s;
        if (combined) {
            L.stats[0] = RectF(m, L.contentY, cw * 0.42f, heroH);
            L.stats[1] = RectF(m + cw * 0.42f, L.contentY, cw * 0.58f, heroH);
        } else {
            L.stats[0] = RectF(m, L.contentY, cw * 0.28f, heroH);                 // live download
            L.stats[1] = RectF(L.stats[0].GetRight(), L.contentY, cw * 0.25f, heroH);  // live upload
            L.stats[2] = RectF(L.stats[1].GetRight(), L.contentY, cw * 0.47f, heroH);  // used today
        }

        REAL y = L.contentY + heroH + hgap;
        // 196px graph on comfortable windows; on short windows the graph yields height so the
        // Top apps table still keeps one 48px row (and never less than the 104px compact graph).
        const REAL chartRoom = ch - heroH - 2.0f * hgap - 112.0f * s;
        REAL chartH = std::min<REAL>(196.0f * s, std::max<REAL>(104.0f * s, std::min<REAL>(ch * 0.40f, chartRoom)));
        L.todayCard = RectF(m, y, cw, chartH);
        {
            // Left gutter holds the three y-axis labels; the bottom strip holds the time labels.
            const REAL gutter = 64.0f * s;
            const REAL plotTop = L.todayCard.Y + 34.0f * s;
            const REAL plotBottom = L.todayCard.GetBottom() - 22.0f * s;
            L.todayPlot = RectF(m + gutter, plotTop, std::max<REAL>(40.0f * s, cw - gutter),
                                std::max<REAL>(36.0f * s, plotBottom - plotTop));
        }
        {
            // 60 s / 60 min / 24 h text tabs, right-aligned on the graph's top row.
            const REAL th = 26.0f * s, sp = 8.0f * s;
            REAL w0 = 40.0f * s * tz, w1 = 56.0f * s * tz, w2 = 40.0f * s * tz;
            REAL ow = w0 + w1 + w2 + sp * 2;
            REAL ty = L.todayCard.Y - 4.0f * s;
            L.todayRangeOuter = RectF(L.todayCard.GetRight() - ow, ty, ow, th);
            REAL x = L.todayRangeOuter.X + sp;
            L.todayRange[0] = RectF(x, ty, w0, th); x += w0 + sp;
            L.todayRange[1] = RectF(x, ty, w1, th); x += w1 + sp;
            L.todayRange[2] = RectF(x, ty, w2, th);
        }

        REAL ly = L.todayCard.GetBottom() + hgap;
        L.todayListCard = RectF(m, ly, cw, std::max<REAL>(80.0f * s, L.contentBottom - ly));
        {
            // "By app" (sub view 1) sits first, "By hour" (sub view 0) second.
            const REAL th = 26.0f * s, sp = 8.0f * s;
            REAL w0 = 62.0f * s * tz, w1 = 64.0f * s * tz;
            REAL ow = w0 + w1 + sp * 2;
            REAL ty = ly + 8.0f * s;
            L.todaySubOuter = RectF(L.todayListCard.GetRight() - ow, ty, ow, th);
            L.todaySub1 = RectF(L.todaySubOuter.X + sp, ty, w1, th);
            L.todaySub0 = RectF(L.todaySub1.GetRight() + sp, ty, w0, th);
        }

        const bool byApp = g_todaySubView == 1;
        const REAL rowH = ListRowHeight(PopupTab::Today, g_todaySubView, s);
        const REAL viewY = ly + (byApp ? 64.0f : 46.0f) * s;
        REAL avail = std::max<REAL>(0, L.todayListCard.GetBottom() - viewY);
        REAL fitRows = std::floor(avail / rowH);
        L.todayListView = RectF(m, viewY, std::max<REAL>(20.0f * s, cw - 12.0f * s), fitRows >= 1 ? fitRows * rowH : avail);
        std::vector<Flow> hours = g_history.GetDayHours(today);
        for (int h = 23; h >= 0; h--) if (hours[h].Total() > 0) L.todayRows.push_back(h);
        if (byApp) L.todayApps = g_appStore.Query(AppFilter::All, AppTimeframe::Today, AppSort::Total, today, stNow.wHour);
    } else if (curTab == PopupTab::Apps) {
        REAL y = L.contentY;
        EtwGrantState grant = GetEtwGrantState();
        L.showGrantBanner = grant != EtwGrantState::None;
        L.grantNeedsRelogon = grant == EtwGrantState::NeedsRelogon;
        L.grantIsRetry = grant == EtwGrantState::Retry;
        if (L.showGrantBanner) {
            L.grantBanner = RectF(m, y, cw, 38.0f * s);
            if (!L.grantNeedsRelogon) L.grantBtn = RectF(L.grantBanner.GetRight() - 116 * s, y + 6 * s, 106 * s, 26 * s);
            y += L.grantBanner.Height + 9 * s;
        }

        // Controls row (round 19 flat design): plain text tabs with an accent underline, like the
        // Today screen. Filter [All Apps Services] on the left, Timeframe [Live 1H Today 30D] on
        // the right, and the row limit [SHOW All 10 25 50] centred in the gap when it fits.
        REAL ctrlH = 28.0f * s, sp = 12.0f * s;
        const REAL ftz = 1.0f + (tz - 1.0f) * 0.8f;  // gentler growth so all three control groups still fit
        REAL fw[3] = {34 * s * ftz, 46 * s * ftz, 66 * s * ftz};
        L.appFilterOuter = RectF(m, y, fw[0] + fw[1] + fw[2] + sp * 2, ctrlH);
        REAL fx = L.appFilterOuter.X;
        for (int i = 0; i < 3; i++) { L.appFilters[i] = RectF(fx, y, fw[i], ctrlH); fx += fw[i] + sp; }

        REAL tw[4] = {38 * s * ftz, 30 * s * ftz, 48 * s * ftz, 38 * s * ftz};
        REAL tfW = tw[0] + tw[1] + tw[2] + tw[3] + sp * 3;
        L.appTfOuter = RectF(W - m - tfW, y, tfW, ctrlH);
        REAL tx = L.appTfOuter.X;
        for (int i = 0; i < 4; i++) { L.appTfs[i] = RectF(tx, y, tw[i], ctrlH); tx += tw[i] + sp; }

        // Row-limit selector: a small "SHOW" caption followed by [All | 10 | 25 | 50] text tabs.
        {
            const REAL lsp = 10.0f * s, capW = 38.0f * s * ftz, capGap = 6.0f * s;
            REAL lw[4] = {28 * s, 26 * s, 26 * s, 26 * s};
            REAL limTabsW = lw[0] + lw[1] + lw[2] + lw[3] + lsp * 3;
            REAL limW = capW + capGap + limTabsW;
            REAL gapL = L.appFilterOuter.GetRight(), gapR = L.appTfOuter.X;
            if (gapR - gapL >= limW + 16 * s) {
                REAL lx0 = gapL + ((gapR - gapL) - limW) / 2.0f;
                L.appLimOuter = RectF(lx0, y, limW, ctrlH);
                REAL lx = lx0 + capW + capGap;
                for (int i = 0; i < 4; i++) { L.appLims[i] = RectF(lx, y, lw[i], ctrlH); lx += lw[i] + lsp; }
            }
        }
        y += ctrlH + 10 * s;

        L.hasInspector = !g_selectedAppKey.empty();
        if (L.hasInspector) {
            // Per-app inspector: title + period summary, a 7D / 30D switch, then the daily-usage graph.
            L.appInspCard = RectF(m, y, cw, 158.0f * s);
            L.appInspClose = RectF(L.appInspCard.GetRight() - 32 * s, y + 8 * s, 24 * s, 24 * s);
            {
                REAL tw0 = 34 * tz * s, tw1 = 42 * tz * s, sh = 24.0f * s, sp = 10.0f * s;
                REAL ow = tw0 + tw1 + sp;
                L.appTrendOuter = RectF(L.appInspCard.GetRight() - 16 * s - ow, y + 34 * s, ow, sh);
                L.appTrend[0] = RectF(L.appTrendOuter.X, L.appTrendOuter.Y, tw0, sh);
                L.appTrend[1] = RectF(L.appTrend[0].GetRight() + sp, L.appTrendOuter.Y, tw1, sh);
            }
            L.appInspPlot = RectF(L.appInspCard.X + 14 * s, y + 66 * s, cw - 28 * s, 68 * s);
            y += L.appInspCard.Height + 10 * s;
        }

        L.appListCard = RectF(m, y, cw, std::max<REAL>(120 * s, L.contentBottom - y));
        REAL headY = y + 12 * s, headH = 20 * s;
        REAL viewW = cw - 16 * s - 26 * s, vx = m + 16 * s;
        L.appColName = RectF(vx, headY, viewW * 0.38f, headH);
        L.appColDown = RectF(vx + viewW * 0.50f, headY, viewW * 0.16f, headH);
        L.appColUp = RectF(vx + viewW * 0.66f, headY, viewW * 0.16f, headH);
        L.appColTotal = RectF(vx + viewW * 0.82f, headY, viewW * 0.18f, headH);

        REAL viewY = y + 36 * s, rowH = AppRowH(s);
        REAL avail = std::max<REAL>(0, L.appListCard.GetBottom() - 10 * s - viewY);
        REAL fitRows = std::floor(avail / rowH);
        L.appListView = RectF(vx, viewY, viewW, fitRows >= 1 ? fitRows * rowH : avail);
        L.appRows = g_appStore.Query(g_appFilter, g_appTimeframe, g_appSort, today, stNow.wHour, 0, 0, g_appSortAsc);
        // "Limit": keep only the top N rows after sorting (0 = all).
        if (g_appLimit > 0 && (int)L.appRows.size() > g_appLimit) L.appRows.resize((size_t)g_appLimit);
    } else if (curTab == PopupTab::Daily) {
        REAL chartH = std::min<REAL>(232 * s, std::max<REAL>(164 * s, ch * 0.44f));
        L.dailyCard = RectF(m, L.contentY, cw, chartH);
        PlotParts pp = PlotPartsFor(L.dailyCard, s, 44, 16);
        L.dailyPlot = pp.plot; L.dailyLabels = pp.labels;

        REAL ly = L.dailyCard.GetBottom() + gap;
        L.dailyListCard = RectF(m, ly, cw, std::max<REAL>(100 * s, L.contentBottom - ly));

        // Controls row (flat design): range text tabs [7D 30D 90D All] on the right, then the
        // [Days | Apps] text tabs at the card edge, with an accent underline instead of a box.
        {
            const REAL ctlH = 28.0f * s, sp = 12.0f * s, gapGroups = 18.0f * s;
            const REAL ftz = 1.0f + (tz - 1.0f) * 0.8f;
            REAL sw[2] = {44 * s * ftz, 44 * s * ftz};
            REAL sW = sw[0] + sw[1] + sp, ry = ly + 8.0f * s;
            L.dailySubOuter = RectF(L.dailyListCard.GetRight() - 16 * s - sW, ry, sW, ctlH);
            L.dailySub0 = RectF(L.dailySubOuter.X, ry, sw[0], ctlH);
            L.dailySub1 = RectF(L.dailySub0.GetRight() + sp, ry, sw[1], ctlH);
            REAL rw[4] = {30 * s * ftz, 36 * s * ftz, 36 * s * ftz, 32 * s * ftz};
            REAL outerW = rw[0] + rw[1] + rw[2] + rw[3] + sp * 3;
            L.dailyRangeOuter = RectF(L.dailySubOuter.X - gapGroups - outerW, ry, outerW, ctlH);
            REAL rx = L.dailyRangeOuter.X;
            for (int i = 0; i < 4; i++) { L.dailyRange[i] = RectF(rx, ry, rw[i], ctlH); rx += rw[i] + sp; }
        }

        REAL viewY = ly + 62.0f * s, rowH = (g_dailySubView == 1 ? AppRowH(s) : PeriodRowH(s));
        REAL avail = std::max<REAL>(0, L.dailyListCard.GetBottom() - 10 * s - viewY);
        REAL fitRows = std::floor(avail / rowH);
        L.dailyListView = RectF(m + 16 * s, viewY, cw - 16 * s - 26 * s, fitRows >= 1 ? fitRows * rowH : avail);
        L.selectedDay = g_selectedDay ? g_selectedDay : today;
        if (L.selectedDay > today) L.selectedDay = today;
        std::vector<std::pair<int32_t, Flow>> days = g_history.GetDays();
        for (auto it = days.rbegin(); it != days.rend(); ++it) {
            if (it->first > today) continue;
            if (g_dailyRange > 0 && it->first < today - (g_dailyRange - 1)) continue;
            L.dailyDays.push_back(it->first);
        }
        if (g_dailySubView == 1) L.dailyApps = g_appStore.Query(AppFilter::All, AppTimeframe::Today, AppSort::Total, today, stNow.wHour, L.selectedDay);
    } else if (curTab == PopupTab::Speed) {
        // Speed test: three headline cards, a control row, then a scrollable card whose fixed
        // header switches between the tester list and the regional ping list. The control row
        // only carries the actions of the active sub-tab: Speed testers = Run/Cancel, Test all
        // and the connections selector; Ping testers = Ping all (and Cancel while a job runs).
        REAL colGap = 10.0f * s, colW = (cw - colGap * 2) / 3.0f, heroH = 82.0f * s;
        for (int i = 0; i < 3; i++) L.speedStats[i] = RectF(m + i * (colW + colGap), L.contentY, colW, heroH);
        REAL y = L.contentY + heroH + gap;
        const REAL ctlH = 32.0f * s, ctlGap = 7.0f * s;
        const REAL runW = 92.0f * s * tz, allW = 88.0f * s * tz, pingW = 82.0f * s * tz, clearW = 104.0f * s * tz;
        // Hidden controls get an empty rect so they neither draw nor hit-test in the other sub-tab.
        L.speedRunBtn = L.speedAllBtn = L.speedPingBtn = L.speedHistClear = RectF(0, 0, 0, 0);
        L.speedConnOuter = L.speedConnL = L.speedConnR = L.speedShareBtn = RectF(0, 0, 0, 0);
        const REAL shareW = 92.0f * s * tz;
        if (g_speedSubView == 1) {
            L.speedPingBtn = RectF(m, y, pingW, ctlH);
            REAL sx = L.speedPingBtn.GetRight() + ctlGap;
            if (g_speedRunning.load()) {
                L.speedRunBtn = RectF(sx, y, runW, ctlH);
                sx = L.speedRunBtn.GetRight() + ctlGap;
            }
            L.speedShareBtn = RectF(sx, y, shareW, ctlH);
        } else if (g_speedSubView == 2) {
            // History: Run test starts a measurement of the selected tester; Clear history wipes the log.
            L.speedRunBtn = RectF(m, y, runW, ctlH);
            L.speedHistClear = RectF(L.speedRunBtn.GetRight() + ctlGap, y, clearW, ctlH);
            L.speedShareBtn = RectF(L.speedHistClear.GetRight() + ctlGap, y, shareW, ctlH);
        } else {
            L.speedRunBtn = RectF(m, y, runW, ctlH);
            L.speedAllBtn = RectF(L.speedRunBtn.GetRight() + ctlGap, y, allW, ctlH);
            L.speedShareBtn = RectF(L.speedAllBtn.GetRight() + ctlGap, y, shareW, ctlH);
            REAL connW = std::min<REAL>(184.0f * s * tz, std::max<REAL>(104.0f * s, W - m - (L.speedShareBtn.GetRight() + 10.0f * s)));
            L.speedConnOuter = RectF(W - m - connW, y, connW, ctlH);
            L.speedConnL = RectF(L.speedConnOuter.X + 2.0f * s, y + 2.0f * s, 28.0f * s, ctlH - 4.0f * s);
            L.speedConnR = RectF(L.speedConnOuter.GetRight() - 30.0f * s, y + 2.0f * s, 28.0f * s, ctlH - 4.0f * s);
            if (L.speedShareBtn.GetRight() + 12.0f * s > L.speedConnOuter.X) L.speedShareBtn = RectF(0, 0, 0, 0);
        }
        y += ctlH + gap;
        L.speedCard = RectF(m, y, cw, std::max<REAL>(96.0f * s, L.contentBottom - y));
        L.speedView = RectF(m + 14.0f * s, L.speedCard.Y + 10.0f * s, cw - 14.0f * s - 24.0f * s, std::max<REAL>(0.0f, L.speedCard.Height - 20.0f * s));
        // Flat list rows: 44px testers / history (name + sub-line, like the Apps table) and 32px
        // single-line ping rows.
        L.speedTesterRowH = AppRowH(s);
        L.speedRegionRowH = PingRowH(s);
        // Fixed card header: 28 s text-tab switch row + one line of column labels (16 s) + room.
        L.speedHeaderH = 50.0f * s;
        {
            REAL w0 = 84.0f * s * tz, w1 = 80.0f * s * tz, w2 = 52.0f * s * tz, sh = 28.0f * s, sp = 12.0f * s;
            REAL ow = w0 + w1 + w2 + sp * 2;
            // At a large text size on a narrow window keep the tabs inside the card; the status
            // text beside them already gives way on its own.
            const REAL maxOw = std::max<REAL>(120.0f * s, L.speedView.Width - 0.0f);
            if (ow > maxOw) {
                const REAL k = std::max<REAL>(0.2f, (maxOw - sp * 2) / (w0 + w1 + w2));
                sp *= k; w0 *= k; w1 *= k; w2 *= k; ow = w0 + w1 + w2 + sp * 2;
            }
            L.speedSubOuter = RectF(L.speedView.X, L.speedView.Y, ow, sh);
            L.speedSub0 = RectF(L.speedSubOuter.X, L.speedSubOuter.Y, w0, sh);
            L.speedSub1 = RectF(L.speedSub0.GetRight() + sp, L.speedSubOuter.Y, w1, sh);
            L.speedSub2 = RectF(L.speedSub1.GetRight() + sp, L.speedSubOuter.Y, w2, sh);
        }
        // Only the list of the active sub-view is shown, so its height is the content height.
        L.speedHistoryChartH = 112.0f * s;
        const int histCount = (int)SpeedGetHistory().size();
        if (g_speedSubView == 1)
            L.speedContentH = L.speedHeaderH + kLatencyEndpointCount * L.speedRegionRowH + 4.0f * s;
        else if (g_speedSubView == 2)
            L.speedContentH = L.speedHeaderH + (histCount > 0 ? L.speedHistoryChartH + histCount * L.speedTesterRowH : 56.0f * s) + 4.0f * s;
        else
            L.speedContentH = L.speedHeaderH + kSpeedSourceCount * L.speedTesterRowH + 4.0f * s;
    } else {
        REAL colGap = 10.0f * s, colW = (cw - colGap * 2) / 3.0f, heroH = 74.0f * s;
        for (int i = 0; i < 3; i++) L.monthlyStats[i] = RectF(m + i * (colW + colGap), L.contentY, colW, heroH);
        REAL y = L.contentY + heroH + 10.0f * s;
        Settings set = GetSettings();
        L.hasCap = EffectiveMonthlyCapGB(set, GetUiPrefs()) > 0;
        if (L.hasCap) { L.capRect = RectF(m, y, cw, 60.0f * s); y += L.capRect.Height + 10.0f * s; }
        REAL avail = L.contentBottom - y;
        REAL chartH = std::min<REAL>(186 * s, std::max<REAL>(116 * s, (avail - gap) * 0.49f));
        L.monthlyCard = RectF(m, y, cw, chartH);
        PlotParts pp = PlotPartsFor(L.monthlyCard, s, 40, 15);
        L.monthlyPlot = pp.plot; L.monthlyLabels = pp.labels;

        REAL ly = L.monthlyCard.GetBottom() + gap;
        L.monthlyListCard = RectF(m, ly, cw, std::max<REAL>(96 * s, L.contentBottom - ly));
        // Controls row (flat design): [Months | Top Apps] text tabs at the card edge; in Top Apps
        // the month navigator [<] Month Year [>] sits to their left, same row.
        {
            const REAL ctlH = 28.0f * s, sp = 12.0f * s, gapGroups = 18.0f * s;
            const REAL ftz = 1.0f + (tz - 1.0f) * 0.8f;
            REAL sw[2] = {54 * s * ftz, 66 * s * ftz};
            REAL sW = sw[0] + sw[1] + sp, ry = ly + 8.0f * s;
            L.monthlySubOuter = RectF(L.monthlyListCard.GetRight() - 16 * s - sW, ry, sW, ctlH);
            L.monthlySub0 = RectF(L.monthlySubOuter.X, ry, sw[0], ctlH);
            L.monthlySub1 = RectF(L.monthlySub0.GetRight() + sp, ry, sw[1], ctlH);
            if (g_monthlySubView == 1) {
                const REAL btnW = 26.0f * s, labW = 92.0f * s;
                L.monthlyNext = RectF(L.monthlySubOuter.X - gapGroups - btnW, ry, btnW, ctlH);
                L.monthlyMonthLabel = RectF(L.monthlyNext.X - labW, ry, labW, ctlH);
                L.monthlyPrev = RectF(L.monthlyMonthLabel.X - btnW, ry, btnW, ctlH);
            }
        }
        REAL viewY = ly + 62.0f * s, rowH = (g_monthlySubView == 1 ? AppRowH(s) : PeriodRowH(s));
        REAL listAvail = std::max<REAL>(0, L.monthlyListCard.GetBottom() - 10 * s - viewY);
        REAL fitRows = std::floor(listAvail / rowH);
        L.monthlyListView = RectF(m + 16 * s, viewY, cw - 16 * s - 26 * s, fitRows >= 1 ? fitRows * rowH : listAvail);
        std::vector<std::pair<int, Flow>> months = g_history.GetMonths();
        for (auto it = months.rbegin(); it != months.rend(); ++it) L.monthlyMonths.push_back(*it);
        // Per-app totals for the month picked in the navigator (defaults to the current month);
        // the store sums each app's live-recorded days across that month.
        if (g_monthlySubView == 1) L.monthlyApps = g_appStore.Query(AppFilter::All, AppTimeframe::Days30, AppSort::Total, today, stNow.wHour, 0, MonthlyShownKey(MonthKeyFromDay(today)));
    }
    return L;
}

static PopupLayout BuildPopupLayout(HWND hwnd) {
    RECT rc{}; GetClientRect(hwnd, &rc);
    return BuildPopupLayoutFor((REAL)(rc.right - rc.left), (REAL)(rc.bottom - rc.top), (REAL)GetScaleForWindow(hwnd));
}

static bool HitRect(const RectF& r, const POINT& p) {
    return (REAL)p.x >= r.X && (REAL)p.x < r.X + r.Width && (REAL)p.y >= r.Y && (REAL)p.y < r.Y + r.Height;
}

// Typography. `s` is the DPI scale, `tx` the user's Text size preference (1.0 = 100%).
// Base sizes were raised and the default preference is 115% so small labels stay readable.
struct PopupFonts {
    Font wordmark, title, hero, stat, body, bodyBold, small, smallBold, tiny, tinyBold, section;
    // Round 16 numeric faces: `display` is the monospace family; sizes are given at the default
    // 115% text size so the 40 / 28 / 20 / 14 / 12 px scale lands exactly on the design system.
    Font numDisplay, numTitle, numStat, mono, monoBold, monoSmall, label;
    // Round 18: every face is built through MakeDesignFont so the bundled Instrument Sans and
    // JetBrains Mono are picked up from the embedded private collection.
    PopupFonts(const std::wstring& fam, const std::wstring& display, REAL s, float tx = 1.0f)
        : wordmark(MakeDesignFont(fam, 14.0f * s * tx, FontStyleBold)),
          title(MakeDesignFont(fam, 14.0f * s * tx, FontStyleBold)),
          hero(MakeDesignFont(display, 22.0f * s * tx, FontStyleBold)),
          stat(MakeDesignFont(display, 19.5f * s * tx, FontStyleBold)),
          body(MakeDesignFont(fam, 12.5f * s * tx, FontStyleRegular)),
          bodyBold(MakeDesignFont(fam, 12.5f * s * tx, FontStyleBold)),
          small(MakeDesignFont(fam, 11.5f * s * tx, FontStyleRegular)),
          smallBold(MakeDesignFont(fam, 11.5f * s * tx, FontStyleBold)),
          tiny(MakeDesignFont(fam, 10.5f * s * tx, FontStyleRegular)),
          tinyBold(MakeDesignFont(fam, 10.5f * s * tx, FontStyleBold)),
          section(MakeDesignFont(fam, 10.5f * s * tx, FontStyleBold)),
          numDisplay(MakeDesignFont(display, 40.0f * s * tx / 1.15f, FontStyleRegular)),
          numTitle(MakeDesignFont(display, 28.0f * s * tx / 1.15f, FontStyleRegular)),
          numStat(MakeDesignFont(display, 20.0f * s * tx / 1.15f, FontStyleRegular)),
          mono(MakeDesignFont(display, 14.0f * s * tx / 1.15f, FontStyleRegular)),
          monoBold(MakeDesignFont(display, 14.0f * s * tx / 1.15f, FontStyleBold)),
          monoSmall(MakeDesignFont(display, 12.0f * s * tx / 1.15f, FontStyleRegular)),
          label(MakeDesignFont(fam, 12.0f * s * tx / 1.15f, FontStyleBold)) {}
};

static float TextScaleNow() { return (float)g_textScalePct.load() / 100.0f; }

static void DrawHairline(Graphics& g, REAL x, REAL y, REAL w, const Color& c, REAL thickness = 1.0f) {
    SolidBrush b(c); g.FillRectangle(&b, x, y, w, thickness);
}

static void DrawDottedHLine(Graphics& g, REAL x, REAL y, REAL w, const Color& c, REAL s) {
    Pen pen(c, std::max(1.0f, std::round(s)));
    REAL dash[2] = {2.0f * s, 4.0f * s};
    pen.SetDashPattern(dash, 2);
    g.DrawLine(&pen, x, y, x + w, y);
}

// Flat panel (round 18 mixed design): one quiet surface fill and a 1px hairline, no gradient,
// no glow — the same language as the round 16 Today screen, used by Apps/Daily/Monthly/Speed.
static void DrawBentoCard(Graphics& g, const RectF& r, const Palette& pal, REAL s, float hoverAmt = 0.0f) {
    REAL rad = RPanel(s);
    FillRoundRect(g, r.X, r.Y, r.Width, r.Height, rad, pal.surface);
    StrokeRoundRect(g, r.X + 0.5f, r.Y + 0.5f, r.Width - 1.0f, r.Height - 1.0f, rad,
                    MixColor(pal.hairline, pal.hairlineBright, ClampFloat(hoverAmt, 0.0f, 1.0f)), 1.0f);
}

// Flat icon button for the remaining non-header icons (e.g. the Apps inspector close): hover
// row fill, 1px border on hover, 6px radius. Matches the round 16 header buttons.
static void DrawIconBtn(Graphics& g, const RectF& r, float hover, float press, const Palette& pal, REAL s) {
    const REAL rad = RCtrl(s);
    Color bg = MixColor(Color(0, 0, 0, 0), pal.surface2, hover);
    if (press > 0.01f) bg = MixColor(bg, pal.surface, press);
    if (bg.GetA() > 0) FillRoundRect(g, r.X, r.Y, r.Width, r.Height, rad, bg);
    if (hover > 0.05f) StrokeRoundRect(g, r.X + 0.5f, r.Y + 0.5f, r.Width - 1.0f, r.Height - 1.0f, rad, WithAlpha(pal.hairlineBright, (BYTE)lround(hover * 200.0f)), 1.0f);
}

[[maybe_unused]] static void DrawActionPillButton(Graphics& g, const RectF& r, const std::wstring& text, bool withExportIcon,
                                 float hover, float press, const Palette& pal, const Font& font, REAL s) {
    REAL rad = RCtrl(s);
    Color fill = MixColor(pal.surface, pal.surfaceHover, hover);
    if (press > 0.01f) fill = MixColor(fill, pal.surfaceActive, press);
    FillRoundRect(g, r.X, r.Y, r.Width, r.Height, rad, fill);
    StrokeRoundRect(g, r.X + 0.5f, r.Y + 0.5f, r.Width - 1.0f, r.Height - 1.0f, rad, MixColor(pal.hairline, pal.hairlineBright, hover), 1.0f);
    Color txtC = MixColor(pal.muted, pal.text, 0.55f + 0.45f * hover);
    if (!withExportIcon) { DrawFittedText(g, text, font, txtC, r.X, r.Y, r.Width, r.Height, StringAlignmentCenter, 4 * s); return; }
    REAL icon = 11 * s, gap = 6 * s, avail = r.Width - 10 * s - icon - gap;
    REAL tw = std::ceil(MeasureText(g, text, font).Width);
    if (tw > avail && tw > 0.0f) {
        // Narrow button at a large text size: draw the label with a slightly smaller font so the icon still fits.
        Font fitted = MakeResizedFont(g, font, std::max(6.0f, font.GetSize() * std::max(0.78f, avail / tw)));
        tw = std::ceil(MeasureText(g, text, fitted).Width);
        REAL total = std::min(avail + icon + gap, icon + gap + tw);
        REAL x = r.X + (r.Width - total) / 2.0f, cy = r.Y + r.Height / 2.0f;
        Pen pen(txtC, std::max((REAL)1.4f, 1.55f * s));
        pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound); pen.SetLineJoin(LineJoinRound);
        REAL ax = x + icon / 2.0f;
        g.DrawLine(&pen, ax, cy - 4.5f * s, ax, cy + 1.5f * s);
        PointF head[3] = {PointF(ax - 3.0f * s, cy - 1.3f * s), PointF(ax, cy + 1.8f * s), PointF(ax + 3.0f * s, cy - 1.3f * s)};
        g.DrawLines(&pen, head, 3);
        PointF tray[3] = {PointF(x, cy + 3.2f * s), PointF(x, cy + 5.2f * s), PointF(x + icon, cy + 5.2f * s)};
        g.DrawLines(&pen, tray, 3);
        DrawFittedText(g, text, fitted, txtC, x + icon + gap, r.Y, avail + 1.0f, r.Height, StringAlignmentNear, 0.0f, 0.9f);
        return;
    }
    REAL total = icon + gap + tw;
    REAL x = r.X + (r.Width - total) / 2.0f, cy = r.Y + r.Height / 2.0f;
    Pen pen(txtC, std::max((REAL)1.4f, 1.55f * s));
    pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound); pen.SetLineJoin(LineJoinRound);
    REAL ax = x + icon / 2.0f;
    g.DrawLine(&pen, ax, cy - 4.5f * s, ax, cy + 1.5f * s);
    PointF head[3] = {PointF(ax - 3.0f * s, cy - 1.3f * s), PointF(ax, cy + 1.8f * s), PointF(ax + 3.0f * s, cy - 1.3f * s)};
    g.DrawLines(&pen, head, 3);
    PointF tray[3] = {PointF(x, cy + 3.2f * s), PointF(x, cy + 5.2f * s), PointF(x + icon, cy + 5.2f * s)};
    g.DrawLines(&pen, tray, 3);
    DrawTextIn(g, text, font, txtC, x + icon + gap, r.Y, tw + 2 * s, r.Height, StringAlignmentNear);
}

// Round 18: the segmented switch used by Apps / Daily / Monthly / Speed gets the flat skin of
// the Today screen — a quiet 1px-bordered well (surface2) with a filled surface thumb and a
// 1px strong border. The rubber-band glide and press squash are kept from the earlier build,
// but the accent halo, gradient pill and glossy top highlight are gone.
static void DrawAnimatedSegmented(Graphics& g, const RectF& outer, const std::vector<RectF>& segs,
                                  const std::vector<std::wstring>& labels, float animPos, int activeIndex,
                                  const HitId* hitIds, const Palette& pal, const PopupFonts& F, REAL s) {
    REAL outerRad = RCtrl(s);
    FillRoundRect(g, outer.X, outer.Y, outer.Width, outer.Height, outerRad, pal.surface2);
    StrokeRoundRect(g, outer.X + 0.5f, outer.Y + 0.5f, outer.Width - 1.0f, outer.Height - 1.0f, outerRad, pal.hairline, 1.0f);
    if (!segs.empty() && outer.Height > 8.0f * s) {
        for (size_t i = 0; i < segs.size(); i++) {
            if ((int)i == activeIndex) continue;
            float hv = hitIds ? g_anim.hover[hitIds[i]] : 0.0f;
            if (hv > 0.01f) FillRoundRect(g, segs[i].X + 1 * s, segs[i].Y + 1 * s, segs[i].Width - 2 * s, segs[i].Height - 2 * s, std::max<REAL>(2.0f * s, RCtrl(s) - 1.0f * s), MixColor(Color(0, 0, 0, 0), pal.surface, hv));
        }
        float clamped = ClampFloat(animPos, 0.0f, (float)(segs.size() - 1));
        int idx0 = (int)floorf(clamped), idx1 = std::min((int)segs.size() - 1, idx0 + 1);
        float frac = clamped - (float)idx0;
        const REAL pad = 2.0f * s;
        // Rubber-band thumb: widens a hair mid-flight and settles back to its resting width, so
        // the eye reads direction and speed. `travel` is 0 at rest and up to 1 while moving.
        const float travel = ClampFloat(fabsf(animPos - (float)activeIndex), 0.0f, 1.0f);
        const float settle = sinf(travel * 3.14159265f);   // peaks mid-move, 0 parked on a slot
        const REAL px = LerpFloat(segs[idx0].X, segs[idx1].X, frac) + pad;
        const REAL pw = std::max<REAL>(4.0f, LerpFloat(segs[idx0].Width, segs[idx1].Width, frac) - pad * 2.0f) + settle * 1.5f * s;
        // Press squash: holding the active segment sinks the thumb a little.
        const float press = (hitIds && activeIndex >= 0 && activeIndex < (int)segs.size()) ? g_anim.press[hitIds[activeIndex]] : 0.0f;
        const REAL squash = 0.5f * s * press;
        const REAL py = segs[0].Y + pad + squash;
        const REAL ph = std::max<REAL>(4.0f, segs[0].Height - pad * 2.0f - squash * 2.0f);
        const REAL rad = std::max<REAL>(2.0f * s, RCtrl(s) - 1.5f * s);
        FillRoundRect(g, px, py, pw, ph, rad, MixColor(pal.surface, pal.surfaceActive, 0.2f + 0.45f * settle));
        StrokeRoundRect(g, px + 0.5f, py + 0.5f, pw - 1.0f, ph - 1.0f, rad, pal.hairlineBright, 1.0f);
    }
    for (size_t i = 0; i < segs.size() && i < labels.size(); i++) {
        float onAmt = ClampFloat(1.0f - fabsf(animPos - (float)i), 0.0f, 1.0f);
        float hv = hitIds ? g_anim.hover[hitIds[i]] : 0.0f;
        Color c = MixColor(MixColor(pal.muted, pal.text, hv * 0.7f), pal.text, onAmt);
        DrawFittedText(g, labels[i], (int)i == activeIndex ? F.smallBold : F.small, c, segs[i].X, segs[i].Y, segs[i].Width, segs[i].Height,
                       StringAlignmentCenter, 3.0f * s);
    }
}

// --- Round 16 flat home-screen controls ------------------------------------------------------
// Underline text tabs (header navigation, graph range switch, By app / By hour switch): no box,
// no fill. The active label is full text colour with a 2px accent underline that slides between
// segments via animPos.
static void DrawTextTabs(Graphics& g, const RectF& outer, const std::vector<RectF>& segs,
                         const std::vector<std::wstring>& labels, float animPos, int activeIndex,
                         const HitId* hitIds, const Palette& pal, const Font& activeFont, const Font& idleFont, REAL s) {
    if (segs.empty() || outer.Height <= 2 * s) return;
    for (size_t i = 0; i < segs.size() && i < labels.size(); i++) {
        float hv = hitIds ? g_anim.hover[hitIds[i]] : 0.0f;
        const bool on = (int)i == activeIndex;
        Color c = on ? pal.text : MixColor(pal.muted, pal.text, hv * 0.75f);
        DrawFittedText(g, labels[i], on ? activeFont : idleFont, c, segs[i].X, segs[i].Y, segs[i].Width, segs[i].Height,
                       StringAlignmentCenter, 2.0f * s, 0.78f);
    }
    if (activeIndex < 0 || activeIndex >= (int)segs.size()) return;
    const float clamped = ClampFloat(animPos, 0.0f, (float)(segs.size() - 1));
    const int i0 = (int)floorf(clamped), i1 = std::min((int)segs.size() - 1, i0 + 1);
    const float frac = clamped - (float)i0;
    const REAL ux = LerpFloat(segs[(size_t)i0].X, segs[(size_t)i1].X, frac);
    const REAL uw = LerpFloat(segs[(size_t)i0].Width, segs[(size_t)i1].Width, frac);
    const REAL thick = std::max<REAL>(2.0f, 2.0f * s);
    const REAL uy = segs[(size_t)activeIndex].GetBottom() - thick;
    FillRoundRect(g, ux, uy, uw, thick, 1.0f * s, pal.accent);
}

// 32px header icon button: 1px border, 6px radius, hover row fill, accent border when active.
static void DrawFlatIconBtn(Graphics& g, const RectF& r, float hover, float press, bool active, const Palette& pal, REAL s) {
    if (r.Width <= 1.0f || r.Height <= 1.0f) return;
    const REAL rad = 6.0f * s;
    Color fill = MixColor(Color(0, 0, 0, 0), pal.surface2, hover);
    if (press > 0.01f) fill = MixColor(fill, pal.surface, press);
    if (fill.GetA() > 0) FillRoundRect(g, r.X, r.Y, r.Width, r.Height, rad, fill);
    Color border = active ? MixColor(pal.hairlineBright, pal.accent, 0.55f + 0.45f * hover)
                          : MixColor(pal.hairlineBright, pal.text, hover * 0.7f);
    StrokeRoundRect(g, r.X + 0.5f, r.Y + 0.5f, std::max<REAL>(0, r.Width - 1.0f), std::max<REAL>(0, r.Height - 1.0f), rad, border, 1.0f);
}

// Lucide-style gear (16px, 1.5px stroke): ring, eight short teeth and a hub.
static void DrawGearIcon(Graphics& g, REAL cx, REAL cy, REAL size, const Color& color, REAL stroke) {
    const REAL r = size * 0.5f, ring = r * 0.58f, hub = r * 0.17f;
    Pen pen(color, std::max<REAL>(1.0f, stroke));
    pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound); pen.SetLineJoin(LineJoinRound);
    g.DrawEllipse(&pen, cx - ring, cy - ring, ring * 2, ring * 2);
    for (int i = 0; i < 8; i++) {
        const REAL a = (REAL)i * 3.14159265f / 4.0f;
        g.DrawLine(&pen, cx + cosf(a) * ring, cy + sinf(a) * ring, cx + cosf(a) * r, cy + sinf(a) * r);
    }
    g.DrawEllipse(&pen, cx - hub, cy - hub, hub * 2, hub * 2);
}

// Footer buttons: "Reset today" is plain coloured text; "Export CSV" carries a 1px strong border.
static void DrawFlatTextButton(Graphics& g, const RectF& r, const std::wstring& text, bool bordered, const Color& fg,
                               float hover, float press, const Palette& pal, const Font& font, REAL s) {
    if (r.Width <= 1.0f || r.Height <= 1.0f) return;
    const REAL rad = 6.0f * s;
    if (bordered) {
        Color fill = MixColor(Color(0, 0, 0, 0), pal.surface2, hover);
        if (press > 0.01f) fill = MixColor(fill, pal.surface, press);
        if (fill.GetA() > 0) FillRoundRect(g, r.X, r.Y, r.Width, r.Height, rad, fill);
        StrokeRoundRect(g, r.X + 0.5f, r.Y + 0.5f, std::max<REAL>(0, r.Width - 1.0f), std::max<REAL>(0, r.Height - 1.0f), rad,
                        MixColor(pal.hairlineBright, pal.muted, ClampFloat(hover, 0.0f, 1.0f) * 0.8f), 1.0f);
    } else if (hover > 0.01f || press > 0.01f) {
        FillRoundRect(g, r.X, r.Y, r.Width, r.Height, rad, WithAlpha(fg, (BYTE)ClampInt((int)lround(18.0f * hover + 10.0f * press), 0, 60)));
    }
    const Color txt = MixColor(fg, pal.text, ClampFloat(hover, 0.0f, 1.0f) * (bordered ? 0.25f : 0.35f));
    DrawFittedText(g, text, font, txt, r.X, r.Y, r.Width, r.Height, StringAlignmentCenter, 4.0f * s, 0.8f);
}

static void DrawLiveSparkline(Graphics& g, const RectF& rect, const std::array<double, kSparkSamples>& samples, const Color& lineColor, REAL s) {
    if (rect.Width <= 4 || rect.Height <= 4) return;
    double maxVal = 0.0; for (double v : samples) maxVal = std::max(maxVal, v);
    if (maxVal <= 1.0) { DrawHairline(g, rect.X, rect.GetBottom() - 2 * s, rect.Width, WithAlpha(lineColor, 45), std::max(1.0f, s)); return; }
    std::vector<PointF> pts(kSparkSamples);
    REAL dx = rect.Width / (REAL)(kSparkSamples - 1), usableH = rect.Height - 4.0f * s;
    for (int i = 0; i < kSparkSamples; i++) pts[i] = PointF(rect.X + i * dx, rect.GetBottom() - 2.0f * s - (REAL)(samples[i] / maxVal) * usableH);
    GraphicsPath area;
    area.AddCurve(pts.data(), kSparkSamples, 0.35f);
    area.AddLine(pts.back().X, rect.GetBottom(), pts.front().X, rect.GetBottom());
    area.CloseFigure();
    LinearGradientBrush fill(RectF(rect.X, rect.Y, rect.Width, std::max(1.0f, rect.Height)), WithAlpha(lineColor, 58), WithAlpha(lineColor, 2), LinearGradientModeVertical);
    fill.SetWrapMode(WrapModeTileFlipXY);
    g.FillPath(&fill, &area);
    Pen pen(WithAlpha(lineColor, 215), std::max(1.4f, 1.6f * s));
    pen.SetLineJoin(LineJoinRound); pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound);
    g.DrawCurve(&pen, pts.data(), kSparkSamples, 0.35f);
    SolidBrush dot(lineColor);
    g.FillEllipse(&dot, pts.back().X - 2.3f * s, pts.back().Y - 2.3f * s, 4.6f * s, 4.6f * s);
}

static Color CombinedSeriesColor(const Palette& pal) { return pal.down; }
struct LegendItem { std::wstring text; bool down = true; bool swatch = false; };
static std::vector<LegendItem> ChartLegend(bool combined) {
    return combined ? std::vector<LegendItem>{{L"Data", true, true}} : std::vector<LegendItem>{{L"Download", true, false}, {L"Upload", false, false}};
}
static REAL LegendWidth(Graphics& g, const std::vector<LegendItem>& items, const PopupFonts& F, REAL s) {
    REAL w = 0;
    for (size_t i = 0; i < items.size(); i++) { if (i > 0) w += 10 * s; w += 12 * s + std::ceil(MeasureText(g, items[i].text, F.tiny).Width) + 2 * s; }
    return w;
}
static void DrawLegend(Graphics& g, REAL x, REAL cy, const std::vector<LegendItem>& items, const Palette& pal, const PopupFonts& F, REAL s) {
    for (const LegendItem& it : items) {
        SolidBrush dot(it.swatch ? CombinedSeriesColor(pal) : (it.down ? pal.down : pal.up));
        g.FillEllipse(&dot, x + 1 * s, cy - 3.5f * s, 7 * s, 7 * s);
        x += 12 * s;
        REAL tw = std::ceil(MeasureText(g, it.text, F.tiny).Width) + 2 * s;
        DrawTextIn(g, it.text, F.tiny, pal.muted, x, cy - 8 * s, tw, 16 * s, StringAlignmentNear);
        x += tw + 10 * s;
    }
}
static REAL FlowCellWidth(Graphics& g, const std::wstring& text, const Font& font, REAL s) {
    return std::ceil(MeasureText(g, text, font).Width) + 17 * s;
}
static void DrawFlowCell(Graphics& g, REAL x, REAL y, REAL h, const std::wstring& text, bool down, const Color& textColor, const Font& font, const Palette& pal, REAL s) {
    DrawArrowIcon(g, x + 5 * s, y + h / 2.0f, 10 * s, down, down ? pal.down : pal.up, std::max((REAL)1.4f, 1.6f * s));
    REAL tw = std::ceil(MeasureText(g, text, font).Width) + 2 * s;
    DrawTextIn(g, text, font, textColor, x + 15 * s, y, tw, h, StringAlignmentNear);
}
static void DrawFlowCellRight(Graphics& g, REAL right, REAL y, REAL h, const std::wstring& text, bool down, const Color& textColor, const Font& font, const Palette& pal, REAL s) {
    DrawFlowCell(g, right - FlowCellWidth(g, text, font, s), y, h, text, down, textColor, font, pal, s);
}
// Width DrawFlowSummary needs, so neighbouring titles can be fitted into what is left.
static REAL FlowSummaryWidth(Graphics& g, const Flow& f, bool withTotal, bool combined, const PopupFonts& F, REAL s) {
    REAL totalW = std::ceil(MeasureText(g, FormatBytes(f.Total()), F.bodyBold).Width) + 2 * s;
    REAL labelW = std::ceil(MeasureText(g, L"Total", F.small).Width) + 2 * s;
    if (combined) return totalW + 7 * s + labelW;
    REAL w = withTotal ? (totalW + 7 * s + labelW + 14 * s) : 0.0f;
    w += FlowCellWidth(g, FormatBytes(f.up), F.body, s) + 14 * s;
    w += FlowCellWidth(g, FormatBytes(f.down), F.body, s);
    return w;
}
static void DrawFlowSummary(Graphics& g, REAL right, REAL y, REAL h, const Flow& f, bool withTotal, bool combined, const Palette& pal, const PopupFonts& F, REAL s) {
    if (combined) {
        std::wstring totalText = FormatBytes(f.Total());
        REAL tw = std::ceil(MeasureText(g, totalText, F.bodyBold).Width) + 2 * s;
        DrawTextIn(g, totalText, F.bodyBold, pal.text, right - tw, y, tw, h, StringAlignmentFar);
        REAL lw = std::ceil(MeasureText(g, L"Total", F.small).Width) + 2 * s;
        DrawTextIn(g, L"Total", F.small, pal.muted, right - tw - 7 * s - lw, y, lw, h, StringAlignmentFar);
        return;
    }
    REAL x = right;
    if (withTotal) {
        std::wstring totalText = FormatBytes(f.Total());
        REAL tw = std::ceil(MeasureText(g, totalText, F.bodyBold).Width) + 2 * s;
        x -= tw; DrawTextIn(g, totalText, F.bodyBold, pal.text, x, y, tw, h, StringAlignmentFar);
        REAL lw = std::ceil(MeasureText(g, L"Total", F.small).Width) + 2 * s;
        x -= 7 * s + lw; DrawTextIn(g, L"Total", F.small, pal.muted, x, y, lw, h, StringAlignmentFar);
        x -= 14 * s;
    }
    std::wstring upText = FormatBytes(f.up);
    x -= FlowCellWidth(g, upText, F.body, s);
    DrawFlowCell(g, x, y, h, upText, false, pal.text, F.body, pal, s);
    x -= 14 * s;
    std::wstring downText = FormatBytes(f.down);
    x -= FlowCellWidth(g, downText, F.body, s);
    DrawFlowCell(g, x, y, h, downText, true, pal.text, F.body, pal, s);
}
static void DrawEmptyState(Graphics& g, const RectF& area, const std::wstring& primary, const std::wstring& secondary, const Palette& pal, const PopupFonts& F, REAL s) {
    if (area.Height < 30 * s) return;
    REAL cx = area.X + area.Width / 2.0f, cy = area.Y + area.Height / 2.0f;
    if (area.Height >= 64 * s) {
        DrawEmptySignal(g, cx, cy - 20 * s, 24 * s, pal);
        DrawTextIn(g, primary, F.bodyBold, pal.muted, area.X, cy - 1 * s, area.Width, 18 * s, StringAlignmentCenter);
        if (!secondary.empty()) DrawTextIn(g, secondary, F.tiny, pal.faint, area.X, cy + 18 * s, area.Width, 16 * s, StringAlignmentCenter);
    } else {
        DrawTextIn(g, primary, F.body, pal.muted, area.X, area.Y, area.Width, area.Height, StringAlignmentCenter);
    }
}
static void DrawRowActivityBar(Graphics& g, REAL x, REAL cy, REAL w, REAL h, const Flow& f, uint64_t maxTotal, bool combined, const Palette& pal) {
    if (w <= 2 || maxTotal == 0) return;
    REAL r = h / 2.0f;
    FillRoundRect(g, x, cy - r, w, h, r, pal.track);
    if (f.Total() == 0) return;
    REAL fw = std::max(h, w * (REAL)((double)f.Total() / (double)maxTotal));
    if (combined) { FillRoundRect(g, x, cy - r, fw, h, r, CombinedSeriesColor(pal)); return; }
    REAL dw = fw * (REAL)((double)f.down / (double)f.Total());
    if (dw > 0.5f) FillRoundRect(g, x, cy - r, std::max(h * 0.6f, dw), h, r, pal.down);
    if (fw - dw > 0.5f) FillRoundRect(g, x + dw, cy - r, std::max(h * 0.6f, fw - dw), h, r, pal.up);
}
// Round 19 flat rows: hover and selection are square full-width bands that bleed 8px into the
// card padding on both sides (same as the Apps table); the selected row adds a short accent
// tick on the left edge. No rounded pills, no gradients.
static void DrawListRowHover(Graphics& g, const RectF& view, float scroll, float rowHoverY, float rowHoverAlpha, REAL rowH, const Palette& pal, REAL s) {
    if (rowHoverAlpha <= 0.01f) return;
    REAL y = view.Y - scroll + rowHoverY;
    if (y + rowH < view.Y || y > view.GetBottom()) return;
    FillRoundRect(g, view.X - 8 * s, y, view.Width + 16 * s, rowH, 0.0f, MixColor(pal.surface, pal.surface2, ClampFloat(rowHoverAlpha, 0.0f, 1.0f)));
}
static void DrawRowSelected(Graphics& g, const RectF& view, REAL y, REAL rowH, const Palette& pal, REAL s) {
    FillRoundRect(g, view.X - 8 * s, y, view.Width + 16 * s, rowH, 0.0f, pal.surface2);
    FillRoundRect(g, view.X - 8 * s, y + rowH * 0.24f, 2.5f * s, rowH * 0.52f, 1.25f * s, pal.accent);
}
static void DrawScrollbar(Graphics& g, const RectF& view, float scroll, int contentH, const Palette& pal, REAL s) {
    int viewH = (int)view.Height;
    if (contentH <= viewH || viewH <= 0) return;
    REAL trackW = 4.0f * s, x = view.GetRight() + 8 * s;
    FillRoundRect(g, x, view.Y, trackW, view.Height, trackW / 2.0f, pal.track);
    REAL thumbH = std::max(20 * s, view.Height * (REAL)viewH / (REAL)contentH);
    REAL t = ClampFloat(scroll, 0.0f, (float)std::max(0, contentH - viewH)) / (REAL)std::max(1, contentH - viewH);
    FillRoundRect(g, x, view.Y + (view.Height - thumbH) * t, trackW, thumbH, trackW / 2.0f, WithAlpha(pal.muted, 130));
}

// --- Blocked apps ---------------------------------------------------------------------------
// An app blocked from the right-click menu gets an outbound Windows Firewall rule blocking its
// executable. The blocked app keys are kept here and persisted under UI.BlockedApps, so the row
// can show a "Blocked" tag and the menu can offer "Unblock connection" after a restart.
static const wchar_t* kFirewallRulePrefix = L"Tray Network Meter - Block ";
static std::mutex g_blockedAppsMx;
static std::vector<std::wstring> g_blockedApps;
static bool g_blockedAppsLoaded = false;

// Caller holds g_blockedAppsMx (or is the single-threaded startup path).
static void EnsureBlockedAppsLoadedLocked() {
    if (g_blockedAppsLoaded) return;
    g_blockedAppsLoaded = true;
    for (const std::wstring& line : SpeedSplitLines(ReadStoredValue(L"UI.BlockedApps"))) {
        if (!line.empty()) g_blockedApps.push_back(line);
    }
}

static bool IsAppBlocked(const std::wstring& key) {
    if (key.empty()) return false;
    std::lock_guard<std::mutex> lock(g_blockedAppsMx);
    EnsureBlockedAppsLoadedLocked();
    for (const std::wstring& k : g_blockedApps) if (_wcsicmp(k.c_str(), key.c_str()) == 0) return true;
    return false;
}

// Adds or removes a key from the blocked list and persists it. Returns true when the list changed.
static bool SetAppBlockedKey(const std::wstring& key, bool blocked) {
    if (key.empty()) return false;
    std::lock_guard<std::mutex> lock(g_blockedAppsMx);
    EnsureBlockedAppsLoadedLocked();
    const size_t before = g_blockedApps.size();
    g_blockedApps.erase(std::remove_if(g_blockedApps.begin(), g_blockedApps.end(),
                                       [&](const std::wstring& k) { return _wcsicmp(k.c_str(), key.c_str()) == 0; }),
                        g_blockedApps.end());
    if (blocked) g_blockedApps.push_back(key);
    if (g_blockedApps.size() == before && !blocked) return false;
    std::wstring out;
    for (const std::wstring& k : g_blockedApps) { out += k; out += L"\n"; }
    Wh_SetStringValue(L"UI.BlockedApps", out.c_str());
    return true;
}

// Shared flat App & Service list renderer (Apps tab, Daily > Apps, Monthly > Top apps).
// Round 19 flat design: one calm table. Each row has the app icon, its name with a quiet
// sub-line (transport, connections, "Blocked"), a slim activity bar, then three figures
// right-aligned in the bundled mono face. Rows are divided by 1px hairlines; hover and
// selection are flat full-width fills with a short accent tick on the left - no pills, no
// gradients and no per-cell arrows, so the numbers read cleanly top to bottom.
static void DrawAppListRows(Graphics& g, const RectF& view, float& scroll, float& targetScroll,
                            const std::vector<AppRowView>& rows, bool showLiveRates,
                            const std::wstring& selectedKey, const Palette& pal, const PopupFonts& F,
                            const Settings& set, REAL s) {
    const REAL rowH = AppRowH(s);
    int contentH = (int)std::ceil((REAL)rows.size() * rowH);
    float maxScroll = (float)std::max(0, contentH - (int)view.Height);
    targetScroll = ClampFloat(targetScroll, 0.0f, maxScroll);
    scroll = ClampFloat(scroll, 0.0f, maxScroll);

    if (rows.empty()) {
        DrawEmptyState(g, view, L"No matching apps or services yet",
                       g_etwActive.load() ? L"Apps and Windows services appear as they transfer data."
                                          : L"Active network sockets appear here; grant ETW access for byte counts.",
                       pal, F, s);
        return;
    }

    double peakMetric = 1.0;
    for (const AppRowView& r : rows) {
        double m = showLiveRates ? (r.liveDownBps + r.liveUpBps) : (double)r.periodFlow.Total();
        peakMetric = std::max(peakMetric, m);
    }

    // Flat hover band across the whole row (bleeds 8px into the card padding on both sides).
    const REAL bandX = view.X - 8 * s, bandW = view.Width + 16 * s;
    g.SetClip(RectF(bandX, view.Y, bandW + 12 * s, view.Height));
    if (g_anim.rowHoverAlpha > 0.01f) {
        const REAL hy = view.Y - scroll + g_anim.rowHoverY;
        if (hy + rowH >= view.Y && hy <= view.GetBottom())
            FillRoundRect(g, bandX, hy, bandW, rowH, 0.0f, MixColor(pal.surface, pal.surface2, ClampFloat(g_anim.rowHoverAlpha, 0.0f, 1.0f)));
    }

    // Text metrics once per paint: name line + sub line, centred as one block inside the row.
    const REAL nameH = std::ceil(F.bodyBold.GetHeight(&g));
    const REAL subH = std::ceil(F.tiny.GetHeight(&g));
    const REAL numH = std::max<REAL>(20.0f * s, std::ceil(F.monoBold.GetHeight(&g)));
    const REAL iconSz = 18.0f * s;
    const REAL textX = view.X + iconSz + 10.0f * s;
    const REAL nameW = std::max<REAL>(20.0f * s, view.Width * 0.38f - (iconSz + 10.0f * s) - 6.0f * s);
    const REAL colDownX = view.X + view.Width * 0.50f, colW = view.Width * 0.16f;
    const REAL colUpX = view.X + view.Width * 0.66f;
    const REAL colTotX = view.X + view.Width * 0.82f, colTotW = view.Width * 0.18f;

    REAL y = view.Y - scroll;
    for (size_t i = 0; i < rows.size(); i++) {
        const AppRowView& r = rows[i];
        if (y + rowH > view.Y - 1 && y < view.GetBottom() + 1) {
            const bool blockedRow = IsAppBlocked(r.key);
            const bool sel = !selectedKey.empty() && r.key == selectedKey;
            if (sel) {
                FillRoundRect(g, bandX, y, bandW, rowH, 0.0f, pal.surface2);
                FillRoundRect(g, bandX, y + rowH * 0.24f, 2.5f * s, rowH * 0.52f, 1.25f * s, pal.accent);
            }
            if (i + 1 < rows.size()) DrawHairline(g, view.X, y + rowH - 1.0f, view.Width, pal.hairline, 1.0f);

            // Icon: real exe icon, or a quiet rounded tile with the service gear / first letter.
            const REAL ix = view.X, iy = y + (rowH - iconSz) / 2.0f;
            if (r.isService) {
                FillRoundRect(g, ix, iy, iconSz, iconSz, 4.5f * s, pal.surface2);
                DrawServiceGearIcon(g, ix + iconSz / 2.0f, iy + iconSz / 2.0f, iconSz * 0.68f, pal);
            } else if (Bitmap* bmp = g_iconCache.Get(r.exePath)) {
                g.DrawImage(bmp, RectF(ix, iy, iconSz, iconSz));
            } else {
                FillRoundRect(g, ix, iy, iconSz, iconSz, 4.5f * s, pal.surface2);
                DrawTextIn(g, r.displayName.substr(0, 1), F.tinyBold, pal.muted, ix, iy, iconSz, iconSz, StringAlignmentCenter);
            }

            // Name + quiet sub-line (transport, connection count, "Blocked" tag).
            const REAL textTop = y + std::max<REAL>(2.0f * s, (rowH - (nameH + subH)) / 2.0f);
            DrawFittedText(g, r.displayName, F.bodyBold, blockedRow ? pal.muted : pal.text,
                           textX, textTop, nameW, nameH, StringAlignmentNear, 0.0f, 0.74f);

            wchar_t subBuf[200];
            if (r.activeConns > 0 && !r.subLabel.empty()) {
                swprintf(subBuf, 200, L"%ls \u00B7 %d conn%ls", r.subLabel.c_str(), r.activeConns, r.activeConns == 1 ? L"" : L"s");
            } else if (!r.subLabel.empty()) {
                wcsncpy(subBuf, r.subLabel.c_str(), 199); subBuf[199] = 0;
            } else {
                subBuf[0] = 0;
            }
            // A row whose app is blocked through the right-click menu gets a leading "Blocked" tag
            // in the warning colour, so it is obvious in every list that its outbound traffic is cut.
            std::wstring subText = subBuf;
            if (blockedRow) subText = subText.empty() ? std::wstring(L"Blocked") : (L"Blocked \u00B7 " + subText);
            const REAL subY = textTop + nameH;
            const bool liveActive = (r.liveDownBps + r.liveUpBps) >= 512.0;
            if (liveActive) {
                SolidBrush sb(pal.ok);
                const REAL dot = 5.0f * s;
                g.FillEllipse(&sb, textX, subY + (subH - dot) / 2.0f, dot, dot);
                DrawFittedText(g, subText, F.tiny, blockedRow ? pal.warn : pal.muted, textX + dot + 4.0f * s, subY,
                               std::max<REAL>(10.0f, nameW - dot - 4.0f * s), subH, StringAlignmentNear, 0.0f, 0.8f);
            } else if (!subText.empty()) {
                DrawFittedText(g, subText, F.tiny, blockedRow ? pal.warn : pal.faint, textX, subY, nameW, subH, StringAlignmentNear, 0.0f, 0.8f);
            }

            // Activity bar: down / up split of the row's metric, scaled to the busiest row.
            const Flow barFlow = showLiveRates ? Flow{(uint64_t)r.liveDownBps, (uint64_t)r.liveUpBps} : r.periodFlow;
            DrawRowActivityBar(g, view.X + view.Width * 0.39f, y + rowH / 2.0f, view.Width * 0.095f, 5.0f * s, barFlow, (uint64_t)peakMetric, false, pal);

            // Figures: right-aligned mono numbers in the three data columns (no arrows).
            const REAL numY = y + (rowH - numH) / 2.0f;
            std::wstring sDown, sUp, sTot;
            Color cDown, cUp;
            if (showLiveRates) {
                sDown = FormatSpeed(r.liveDownBps, set, true);
                sUp = FormatSpeed(r.liveUpBps, set, true);
                sTot = FormatBytes(r.periodFlow.Total());
                cDown = r.liveDownBps > 512.0 ? pal.text : pal.faint;
                cUp = r.liveUpBps > 512.0 ? pal.text : pal.faint;
            } else {
                sDown = FormatBytes(r.periodFlow.down);
                sUp = FormatBytes(r.periodFlow.up);
                sTot = FormatBytes(r.periodFlow.Total());
                cDown = r.periodFlow.down > 0 ? pal.text : pal.faint;
                cUp = r.periodFlow.up > 0 ? pal.text : pal.faint;
            }
            DrawFittedText(g, sDown, F.mono, cDown, colDownX, numY, colW, numH, StringAlignmentFar, 0.0f, 0.62f);
            DrawFittedText(g, sUp, F.mono, cUp, colUpX, numY, colW, numH, StringAlignmentFar, 0.0f, 0.62f);
            DrawFittedText(g, sTot, F.monoBold, r.periodFlow.Total() > 0 ? pal.text : pal.faint, colTotX, numY, colTotW, numH, StringAlignmentFar, 0.0f, 0.62f);
        }
        y += rowH;
    }
    g.ResetClip();
    DrawScrollbar(g, view, scroll, contentH, pal, s);
}
static void DrawMirroredChart(Graphics& g, const RectF& plot, const std::vector<Flow>& flows, const Palette& pal,
                              const PopupFonts& F, int hoverIndex, float reveal, REAL s, REAL maxBarW, bool combined, bool drawAxes = true) {
    if (plot.Width <= 0 || plot.Height <= 0) return;
    int n = (int)flows.size();
    uint64_t maxDown = 0, maxUp = 0, maxTotal = 0;
    for (const Flow& f : flows) { maxDown = std::max(maxDown, f.down); maxUp = std::max(maxUp, f.up); maxTotal = std::max(maxTotal, f.Total()); }
    if (n <= 0 || maxTotal == 0) return;

    float k = EaseOutCubic(reveal);
    REAL gw = (kPlotGutter - 10) * s, gx = plot.X - 8 * s - gw;
    REAL slot = plot.Width / (REAL)n;
    REAL barW = std::min(maxBarW, std::max((n > 120 ? 1.0f : 2.2f) * s, slot * 0.62f));
    REAL radius = std::min(3.5f * s, barW * 0.35f);
    bool narrow = barW <= 2.3f * s;

    if (combined) {
        REAL baseline = plot.GetBottom() - std::max((REAL)1.0f, std::round(s));
        REAL maxH = plot.Height - 4 * s;
        if (drawAxes) {
            DrawDottedHLine(g, plot.X, plot.Y + 2 * s, plot.Width, pal.grid, s);
            DrawDottedHLine(g, plot.X, plot.Y + maxH * 0.5f, plot.Width, pal.grid, s);
            DrawTextIn(g, FormatBytes(maxTotal), F.tiny, pal.muted, gx, plot.Y - 3 * s, gw, 14 * s, StringAlignmentFar);
            DrawTextIn(g, L"0", F.tiny, pal.faint, gx, baseline - 12 * s, gw, 14 * s, StringAlignmentFar);
        }
        DrawHairline(g, plot.X, baseline, plot.Width, pal.hairline, std::max((REAL)1.0f, std::round(s)));
        if (drawAxes && g_anim.hoverAlpha > 0.01f && g_anim.crosshairSeeded) {
            Pen ch(WithAlpha(pal.muted, (BYTE)lround(g_anim.hoverAlpha * 110)), std::max(1.0f, s));
            g.DrawLine(&ch, g_anim.hoverCrosshairX, plot.Y, g_anim.hoverCrosshairX, baseline);
        }
        Color cTop = CombinedSeriesColor(pal), cBot = WithAlpha(cTop, 130);
        for (int i = 0; i < n; i++) {
            uint64_t total = flows[i].Total();
            if (total == 0) continue;
            REAL h = std::max(1.6f * s, (REAL)((double)total / (double)maxTotal) * maxH * k);
            REAL x = plot.X + i * slot + (slot - barW) / 2.0f;
            Color tC = (drawAxes && i == hoverIndex && g_anim.hoverAlpha > 0.1f) ? MixColor(cTop, pal.text, 0.28f) : cTop;
            if (narrow) { SolidBrush br(tC); g.FillRectangle(&br, x, baseline - h, barW, h); }
            else FillRoundRectCornersGradient(g, x, baseline - h, barW, h, radius, true, false, tC, cBot);
        }
        return;
    }

    REAL zero = std::floor(plot.Y + plot.Height / 2.0f) + 0.5f, half = plot.Height / 2.0f - 3 * s, gapBelowZero = std::max((REAL)1.0f, std::round(s));
    if (drawAxes) {
        DrawDottedHLine(g, plot.X, zero - half * 0.5f, plot.Width, pal.grid, s);
        DrawDottedHLine(g, plot.X, zero + half * 0.5f, plot.Width, pal.grid, s);
        if (maxDown > 0) DrawTextIn(g, FormatBytes(maxDown), F.tiny, pal.down, gx, plot.Y - 3 * s, gw, 14 * s, StringAlignmentFar);
        DrawTextIn(g, L"0", F.tiny, pal.faint, gx, zero - 7 * s, gw, 14 * s, StringAlignmentFar);
        if (maxUp > 0) DrawTextIn(g, FormatBytes(maxUp), F.tiny, pal.up, gx, plot.GetBottom() - 11 * s, gw, 14 * s, StringAlignmentFar);
    }
    DrawHairline(g, plot.X, zero, plot.Width, pal.hairline, std::max((REAL)1.0f, std::round(s)));
    if (drawAxes && g_anim.hoverAlpha > 0.01f && g_anim.crosshairSeeded) {
        Pen ch(WithAlpha(pal.muted, (BYTE)lround(g_anim.hoverAlpha * 110)), std::max(1.0f, s));
        g.DrawLine(&ch, g_anim.hoverCrosshairX, plot.Y, g_anim.hoverCrosshairX, plot.GetBottom());
    }
    Color downFade = WithAlpha(pal.down, 135), upFade = WithAlpha(pal.up, 135);
    for (int i = 0; i < n; i++) {
        REAL x = plot.X + i * slot + (slot - barW) / 2.0f;
        bool hov = drawAxes && i == hoverIndex && g_anim.hoverAlpha > 0.1f;
        if (flows[i].down > 0 && maxDown > 0) {
            REAL h = std::max(1.6f * s, (REAL)((double)flows[i].down / (double)maxDown) * half * k);
            Color dc = hov ? MixColor(pal.down, pal.text, 0.28f) : pal.down;
            if (narrow) { SolidBrush br(dc); g.FillRectangle(&br, x, zero - h, barW, h); }
            else FillRoundRectCornersGradient(g, x, zero - h, barW, h, radius, true, false, dc, downFade);
        }
        if (flows[i].up > 0 && maxUp > 0) {
            REAL h = std::max(1.6f * s, (REAL)((double)flows[i].up / (double)maxUp) * half * k);
            Color uc = hov ? MixColor(pal.up, pal.text, 0.28f) : pal.up;
            if (narrow) { SolidBrush br(uc); g.FillRectangle(&br, x, zero + gapBelowZero, barW, h); }
            else FillRoundRectCornersGradient(g, x, zero + gapBelowZero, barW, h, radius, false, true, upFade, uc);
        }
    }
}

static void DrawAxisLabels(Graphics& g, const RectF& labels, const std::vector<std::pair<REAL, std::wstring>>& items,
                           const Font& font, const Color& color, REAL s) {
    REAL boxW = 90 * s;
    for (const auto& it : items) {
        StringAlignment align = StringAlignmentCenter;
        REAL x = labels.X + labels.Width * it.first - boxW / 2.0f;
        if (it.first <= 0.001f) { align = StringAlignmentNear; x = labels.X; }
        else if (it.first >= 0.999f) { align = StringAlignmentFar; x = labels.X + labels.Width - boxW; }
        DrawTextIn(g, it.second, font, color, x, labels.Y, boxW, labels.Height, align);
    }
}

// Hover card for the Daily and Monthly bar charts. Like the line-graph cards it floats above
// the pointer (never over the bars being read) and stays inside its card.
static void DrawHoverTip(Graphics& g, const RectF& panel, REAL cursorX, REAL cursorY, float alpha,
                         const std::wstring& timeLabel, const Flow& flow, bool combined, const Palette& pal, const PopupFonts& F, REAL s) {
    if (alpha <= 0.02f) return;
    BYTE a = (BYTE)ClampInt((int)lround(alpha * 255.0f), 0, 255);
    const REAL boxW = combined ? 168 * s : 196 * s, boxH = 54 * s, gap = 12 * s;
    REAL x = std::max(panel.X + 10 * s, std::min(cursorX - boxW / 2.0f, panel.GetRight() - boxW - 10 * s));
    REAL y = std::max(panel.Y + 4 * s, cursorY - gap - boxH);
    REAL rad = RCtrl(s);
    FillRoundRect(g, x, y, boxW, boxH, rad, WithAlpha(pal.tooltipBg, a));
    StrokeRoundRect(g, x + 0.5f, y + 0.5f, boxW - 1.0f, boxH - 1.0f, rad, WithAlpha(pal.tooltipBorder, a), 1.0f);
    DrawTextIn(g, timeLabel, F.tiny, WithAlpha(pal.muted, a), x + 12 * s, y + 6 * s, boxW - 24 * s, 16 * s, StringAlignmentNear);
    if (combined) {
        DrawTextIn(g, FormatBytes(flow.Total()), F.bodyBold, WithAlpha(pal.text, a), x + 12 * s, y + 25 * s, boxW - 24 * s, 20 * s, StringAlignmentNear);
        return;
    }
    DrawFlowCell(g, x + 12 * s, y + 25 * s, 20 * s, FormatBytes(flow.down), true, WithAlpha(pal.text, a), F.bodyBold, pal, s);
    DrawFlowCellRight(g, x + boxW - 12 * s, y + 25 * s, 20 * s, FormatBytes(flow.up), false, WithAlpha(pal.text, a), F.bodyBold, pal, s);
}

