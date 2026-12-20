// Offline render probe: paints a full popup tab to a PNG for visual review.
// Env: PROBE_TAB (today|todayhour|daily|dailyapps|monthly|monthlyapps|speed|speedping|speedhist|settings),
//      PROBE_OUT, PROBE_W, PROBE_H, PROBE_S100, PROBE_LIGHT, PROBE_HOVER (row index for hover band).
// Offline render probe for the standalone (TNM_STANDALONE) build: paints the Settings page
// with the standalone-only rows to a PNG. Host hooks are stubbed so the mod source compiles.
// Env: PROBE_OUT, PROBE_W, PROBE_H, PROBE_S100, PROBE_LIGHT, PROBE_SCROLL (settings scroll px).
#define TNM_STANDALONE 1
#define TNM_PROBE_GRANT_STATE 1
#define WH_MOD_ID L"tray-network-meter"
#define WH_MOD_VERSION L"1.3.1"
#include "standalone/tnm_shim.h"
void TNM_TraySetVisible(bool) {}
void TNM_UiThreadExiting() {}
void TNM_HostAttach(HINSTANCE) {}
void TNM_HostDetach() {}
void TNM_RequestExit() {}
void TNM_OpenDashboard(bool) {}
bool TNM_AutostartEnabled() { return false; }
void TNM_SetAutostart(bool) {}
void TNM_RequestImport(const std::wstring&) {}
void TNM_RunImportRequest() {}
void TNM_SafeTogglePause() {}
std::wstring TNM_PickFolder(HWND, const std::wstring&) { return L""; }
std::wstring TNM_ImportFolderArg() { return L""; }
bool TNM_UpdateApply(const std::wstring&) { return false; }
std::wstring TNM_LauncherArg() { return L""; }
#include "tray-network-meter.wh.cpp"
#include <cstdio>

static bool envFlag(const wchar_t* n) { WCHAR b[16]; return GetEnvironmentVariableW(n, b, 16) != 0 && b[0] == L'1'; }
static int envInt(const wchar_t* n, int def) { WCHAR b[32]; return GetEnvironmentVariableW(n, b, 32) ? _wtoi(b) : def; }
static std::wstring envStr(const wchar_t* n, const wchar_t* def) { WCHAR b[64]; return GetEnvironmentVariableW(n, b, 64) ? std::wstring(b) : std::wstring(def); }

static int EncoderClsid(const WCHAR* mime, CLSID* out) {
    UINT n = 0, sz = 0;
    GetImageEncodersSize(&n, &sz);
    if (!sz) return -1;
    std::vector<BYTE> buf(sz);
    ImageCodecInfo* info = (ImageCodecInfo*)buf.data();
    GetImageEncoders(n, sz, info);
    for (UINT i = 0; i < n; i++) if (wcscmp(info[i].MimeType, mime) == 0) { *out = info[i].Clsid; return (int)i; }
    return -1;
}

// static helper above is fine; no dynamic init needed.
int main() {
    GdiplusStartupInput in; ULONG_PTR tok = 0;
    if (GdiplusStartup(&tok, &in, nullptr) != Ok) { printf("gdi+ fail\n"); return 1; }
    g_gdiplusReady.store(true);
    LoadSettings();
    EnsureEmbeddedFonts();
    Settings set = GetSettings();
    set.theme = envFlag(L"PROBE_LIGHT") ? ThemeMode::Light : ThemeMode::Dark;

    SYSTEMTIME nowSt; GetLocalTime(&nowSt);
    const int32_t today = LocalDayNow();

    // Daily history for ~45 days at a few hours with a weekly rhythm.
    for (int back = 44; back >= 0; back--) {
        const int32_t day = today - back;
        const double base = (double)(((back * 7 + 3) % 11) + 2) * 900000.0;
        const double wob = 0.6 + 0.4 * sin((double)(back * 5 % 13) / 13.0 * 6.2831853);
        const int maxHour = back == 0 ? nowSt.wHour : 23;
        for (int hr = 0; hr <= maxHour; hr++) {
            double shape = (hr >= 9 && hr <= 23) ? 1.0 : 0.15;
            double dn = base * wob * shape * (0.4 + 0.2 * ((hr * 3 + back) % 5));
            double up = dn * 0.14;
            if (back == 0 && hr == nowSt.wHour) dn *= 0.5;
            for (int m = 0; m < 60; m += 5) {
                double f = 1.0 / 12.0;
                g_history.AddSample(day, hr * 60 + m, (uint64_t)(dn * f), 0);
                if (up > 0) g_history.AddSample(day, hr * 60 + m, 0, (uint64_t)(up * f));
            }
        }
        if (back % 9 == 4) for (int m = 0; m < 60; m += 5) g_history.AddSample(day, 3 * 60 + m, 0, (uint64_t)(base * 0.08));
    }
    // Weekly rows: also give the current week some traffic.
    for (int back = 0; back < 3; back++) {
        for (int hr = 0; hr < 10; hr++) g_history.AddSample(today - back, 14 * 60 + hr, 4000000ULL, 600000ULL);
    }
    // Last 60 minute buckets for the Today "60 min" graph, laid down relative to the
    // current time so the probe renders the same shape at any hour (the hourly seed above
    // is empty for the 60-minute window just after midnight).
    {
        const int64_t nowKey = (int64_t)today * 1440 + nowSt.wHour * 60 + nowSt.wMinute;
        for (int j = 0; j < 60; j++) {   // j = 0 oldest .. 59 newest
            const int64_t key = nowKey - (59 - j);
            int64_t d = key / 1440;
            int mod = (int)(key % 1440);
            if (mod < 0) { mod += 1440; d -= 1; }
            if (mod > nowSt.wHour * 60 + nowSt.wMinute && d == today) continue;
            double rate = 380000.0 + 220000.0 * (0.5 + 0.5 * sin(j * 0.42));
            if (j % 9 == 4) rate += 5200000.0;                       // periodic burst
            else if (j % 9 == 5) rate += 1600000.0;
            if (j >= 56) rate *= (double)(60 - j) / 4.0;             // taper into "now"
            g_history.AddSample((int32_t)d, mod, (uint64_t)(rate * 60.0), (uint64_t)(rate * 0.11 * 60.0));
        }
    }

    // Per-app history for the last 30 days + live speeds on the newest tick.
    struct Seed { const wchar_t* key; const wchar_t* name; double dn; double up; };
    Seed seeds[] = {
        {L"chrome.exe", L"Google Chrome", 42000000.0, 5200000.0},
        {L"steam.exe", L"Steam", 18000000.0, 900000.0},
        {L"svchost.exe", L"svchost.exe", 6400000.0, 810000.0},
        {L"OneDrive.exe", L"Microsoft OneDrive", 2200000.0, 340000.0},
        {L"discord.exe", L"Discord", 900000.0, 260000.0},
        {L"Spotify.exe", L"Spotify", 410000.0, 60000.0},
        {L"explorer.exe", L"Windows Explorer", 38000.0, 12000.0},
        {L"msedge.exe", L"Microsoft Edge", 0.0, 0.0},
    };
    for (int back = 29; back >= 0; back--) {
        std::vector<AppLiveSnap> tick;
        for (const Seed& sd : seeds) {
            AppLiveSnap a; a.key = sd.key; a.displayName = sd.name;
            a.subLabel = L"TCP"; a.isService = (wcscmp(sd.key, L"svchost.exe") == 0);
            double f = (double)(back + 1) / 30.0 * (1.0 + 0.23 * ((back * 3 + 1) % 4));
            a.deltaDown = (uint64_t)(sd.dn * (back < 7 ? 0.10 : 0.02) * f);
            a.deltaUp = (uint64_t)(sd.up * (back < 7 ? 0.10 : 0.02) * f);
            a.downBps = (back == 0) ? sd.dn / 8.0 : 0.0;
            a.upBps = (back == 0) ? sd.up / 8.0 : 0.0;
            a.activeConns = (back == 0) ? (wcscmp(sd.key, L"chrome.exe") == 0 ? 14 : 2) : 0;
            tick.push_back(a);
        }
        g_appStore.UpdateTick(tick, today - back, 12, true);
    }
    {
        std::vector<AppLiveSnap> last;
        for (const Seed& sd : seeds) {
            AppLiveSnap a; a.key = sd.key; a.displayName = sd.name; a.subLabel = L"TCP";
            a.isService = (wcscmp(sd.key, L"svchost.exe") == 0);
            a.downBps = sd.dn / 8.0; a.upBps = sd.up / 8.0; a.activeConns = 2;
            a.downBps *= 0.6; a.upBps *= 0.6;
            // Current-hour usage so the Apps "1H" and "Today" views are populated at any hour.
            a.deltaDown = (uint64_t)(sd.dn * 1.2); a.deltaUp = (uint64_t)(sd.up * 1.2);
            last.push_back(a);
        }
        g_appStore.UpdateTick(last, today, nowSt.wHour, true);
        g_appStore.UpdateTick(last, today, nowSt.wHour, false);
    }

    // Live info: ada, some throughput, sparkline.
    g_downSpeed.store(5600000.0); g_upSpeed.store(820000.0);
    g_connected.store(true); g_combined.store(false);
    for (int i = 0; i < kSparkSamples; i++) {
        g_sparkDown[i] = 2000000.0 + 1800000.0 * (0.5 + 0.5 * sin(i * 0.7));
        g_sparkUp[i] = 300000.0 + 260000.0 * (0.5 + 0.5 * sin(i * 0.7 + 1.2));
    }
    g_sparkHead = 0;
    { std::lock_guard<std::mutex> lk(g_netInfoMx); g_adapterAlias = L"Wi-Fi"; g_adapterDescription = L"Intel(R) Wi-Fi 6 AX201 160MHz"; g_adapterIpv4 = L"192.168.1.24"; }

    const int W = envInt(L"PROBE_W", 960), H = envInt(L"PROBE_H", 720), s100 = envInt(L"PROBE_S100", 100);
    const REAL s = (REAL)s100 / 100.0f;
    const std::wstring tab = envStr(L"PROBE_TAB", L"today");
    WCHAR outBuf[512];
    const std::wstring outPath = GetEnvironmentVariableW(L"PROBE_OUT", outBuf, 512) ? std::wstring(outBuf) : std::wstring(L"C:\\Users\\Sid\\AppData\\Local\\Temp\\opencode\\tab.png");

    g_textScalePct.store(envInt(L"PROBE_TXT", 115));
    g_showSettings = false;
    g_tab = PopupTab::Today;
    g_todaySubView = 1; g_todayRange = 1;
    g_dailySubView = 0; g_dailyRange = 7; g_selectedDay = today;
    g_monthlySubView = 0;
    g_speedSubView = 0;
    g_appFilter = AppFilter::All; g_appTimeframe = AppTimeframe::ThisHour; g_appSort = AppSort::Total; g_appSortAsc = false; g_appLimit = 0;
    g_selectedAppKey = L"chrome.exe"; g_appTrendDays = 7;
    g_animEnabledA.store(1); g_animSpeedMul.store(1.0f);
    if (tab == L"todayhour") { g_todaySubView = 0; }
    else if (tab == L"apps") { g_tab = PopupTab::Apps; }
    else if (tab == L"daily") { g_tab = PopupTab::Daily; }
    else if (tab == L"dailyapps") { g_tab = PopupTab::Daily; g_dailySubView = 1; }
    else if (tab == L"monthly") { g_tab = PopupTab::Monthly; }
    else if (tab == L"monthlyapps") { g_tab = PopupTab::Monthly; g_monthlySubView = 1; }
    else if (tab == L"speed") { g_tab = PopupTab::Speed; }
    else if (tab == L"speedping") { g_tab = PopupTab::Speed; g_speedSubView = 1; }
    else if (tab == L"speedhist") { g_tab = PopupTab::Speed; g_speedSubView = 2; }
    else if (tab == L"settings") { g_showSettings = true; }
    { const float sc = (float)envInt(L"PROBE_SCROLL", 0); g_anim.scrollSettings = sc; g_anim.targetScrollSettings = sc; g_anim.settingsReveal = 1.0f; }
    { const int rEnv = envInt(L"PROBE_RANGE", -1); if (rEnv >= 0) g_todayRange = rEnv; }
    g_anim.todayRangePos = (float)g_todayRange;
    g_anim.tabPos = (float)g_tab;
    g_anim.dailyRangePos = (float)DailyRangeIndex(g_dailyRange);
    g_anim.dailySubPos = (float)g_dailySubView;
    g_anim.monthlySubPos = (float)g_monthlySubView;
    g_anim.speedSubPos = (float)g_speedSubView;
    g_anim.tabSlide = 1.0f; g_anim.tabDir = 0;
    const int ai = envInt(L"PROBE_HOVER", -1);
    if (ai >= 0) { g_anim.rowHoverAlpha = 1.0f; g_anim.rowHoverY = (float)ai * ListRowHeight(g_tab, g_tab == PopupTab::Daily ? g_dailySubView : (g_tab == PopupTab::Monthly ? g_monthlySubView : 0), s); g_anim.scrollDaily = 0; }

    { const int gst = envInt(L"TNM_PROBE_GRANT_STATE", -1); if (gst == 3) g_etwLastError.store(5); }
    PopupLayout L = BuildPopupLayoutFor((REAL)W, (REAL)H, s);
    g_anim.openReveal = 1.0f; g_anim.chartReveal = 1.0f;
    Bitmap bmp(W, H, PixelFormat32bppPARGB);
    Graphics g(&bmp);
    LiveInfo live = GetLiveInfo();
    DrawPopupContent(g, L, set, live);
    g.Flush();
    CLSID png; EncoderClsid(L"image/png", &png);
    bmp.Save(outPath.c_str(), &png, nullptr);
    printf("tab=%ls saved=%ls\n", tab.c_str(), outPath.c_str());
    return 0;
}
