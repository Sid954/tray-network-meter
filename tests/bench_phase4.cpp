// Phase 4 micro-benchmark for the standalone (TNM_STANDALONE) build:
// times AppResolver::ResolveTick, BuildWidgetView and PaintWidget on the real mod source,
// plus the raw cost of the Win32 calls ResolveTick makes (Toolhelp snapshot, services enum,
// the four TCP/UDP owner-PID tables). Run it once per build: the output is the BEFORE/AFTER
// evidence. Env: BENCH_ITERS (ResolveTick iterations, default 30),
// BENCH_VIEW (BuildWidgetView iterations, default 400), BENCH_PAINT (PaintWidget iterations, default 300).
#define TNM_STANDALONE 1
#define WH_MOD_ID L"tray-network-meter"
#define WH_MOD_VERSION L"1.2.1"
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
#include <chrono>
#include <algorithm>

static int envInt(const wchar_t* n, int def) { WCHAR b[32]; return GetEnvironmentVariableW(n, b, 32) ? _wtoi(b) : def; }

struct Stat {
    std::vector<double> us;
    void add(double v) { us.push_back(v); }
    double avg() const { double t = 0; for (double v : us) t += v; return us.empty() ? 0 : t / us.size(); }
    double minv() const { return us.empty() ? 0 : *std::min_element(us.begin(), us.end()); }
    double med() const { std::vector<double> c = us; if (c.empty()) return 0; std::sort(c.begin(), c.end()); return c[c.size() / 2]; }
    double p95() const { std::vector<double> c = us; if (c.empty()) return 0; std::sort(c.begin(), c.end()); return c[(size_t)((c.size() - 1) * 0.95)]; }
    double maxv() const { return us.empty() ? 0 : *std::max_element(us.begin(), us.end()); }
};
static double MsSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
}
static void Report(const char* name, const Stat& s) {
    printf("%-28s n=%3zu avg=%8.1f us  med=%8.1f  p95=%8.1f  min=%8.1f  max=%8.1f  total=%8.2f ms\n",
           name, s.us.size(), s.avg(), s.med(), s.p95(), s.minv(), s.maxv(), s.avg() * s.us.size() / 1000.0);
}

int main() {
    GdiplusStartupInput in; ULONG_PTR tok = 0;
    if (GdiplusStartup(&tok, &in, nullptr) != Ok) { printf("gdi+ fail\n"); return 1; }
    g_gdiplusReady.store(true);
    LoadSettings();
    EnsureEmbeddedFonts();
    Settings set = GetSettings();
    set.theme = ThemeMode::Dark;
    g_downSpeed.store(5600000.0); g_upSpeed.store(820000.0);
    g_connected.store(true); g_combined.store(false);
    for (int i = 0; i < kSparkSamples; i++) {
        g_sparkDown[i] = 2000000.0 + 1800000.0 * (0.5 + 0.5 * sin(i * 0.7));
        g_sparkUp[i] = 300000.0 + 260000.0 * (0.5 + 0.5 * sin(i * 0.7 + 1.2));
    }
    g_sparkHead = 0;
    { std::lock_guard<std::mutex> lk(g_netInfoMx); g_adapterAlias = L"Wi-Fi"; g_adapterDescription = L"Intel(R) Wi-Fi 6 AX201 160MHz"; g_adapterIpv4 = L"192.168.1.24"; }

    // pidBytes like a real tick: up to 8 processes with traffic this second.
    std::unordered_map<DWORD, Flow> pidBytes;
    {
        std::vector<DWORD> pids;
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W pe{}; pe.dwSize = sizeof(pe);
            if (Process32FirstW(snap, &pe)) do { if (pe.th32ProcessID > 4) pids.push_back(pe.th32ProcessID); } while (Process32NextW(snap, &pe));
            CloseHandle(snap);
        }
        for (size_t i = 0; i < pids.size() && pidBytes.size() < 8; i += std::max<size_t>(1, pids.size() / 8)) {
            Flow f; f.down = 20000 + i * 131; f.up = 2200 + i * 17;
            pidBytes[pids[i]] = f;
        }
    }
    printf("pids with traffic this tick: %zu\n", pidBytes.size());

    const int nResolve = envInt(L"BENCH_ITERS", 30);
    const int nView = envInt(L"BENCH_VIEW", 400);
    const int nPaint = envInt(L"BENCH_PAINT", 300);

    // --- raw Win32 costs of the calls ResolveTick makes (duplicated here so the breakdown is
    //     visible without touching the source; same flags/arguments as Collect*).
    Stat rawSnap, rawSvc, rawSock;
    for (int i = 0; i < nResolve; i++) {
        auto t0 = std::chrono::steady_clock::now();
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W pe{}; pe.dwSize = sizeof(pe);
            if (Process32FirstW(snap, &pe)) do {} while (Process32NextW(snap, &pe));
            CloseHandle(snap);
        }
        rawSnap.add(MsSince(t0));

        t0 = std::chrono::steady_clock::now();
        SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
        if (scm) {
            DWORD needed = 0, count = 0, resume = 0;
            EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE, nullptr, 0, &needed, &count, &resume, nullptr);
            if (needed > 0 && needed < 4 * 1024 * 1024) {
                std::vector<BYTE> buf(needed);
                resume = 0;
                EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE, buf.data(), needed, &needed, &count, &resume, nullptr);
            }
            CloseServiceHandle(scm);
        }
        rawSvc.add(MsSince(t0));

        t0 = std::chrono::steady_clock::now();
        std::unordered_map<DWORD, int> tmp;
        for (ULONG af : {AF_INET, AF_INET6}) {
            DWORD sz = 0;
            if (GetExtendedTcpTable(nullptr, &sz, FALSE, af, TCP_TABLE_OWNER_PID_ALL, 0) == ERROR_INSUFFICIENT_BUFFER && sz > 0) {
                std::vector<BYTE> buf(sz);
                if (GetExtendedTcpTable(buf.data(), &sz, FALSE, af, TCP_TABLE_OWNER_PID_ALL, 0) == NO_ERROR) {
                    if (af == AF_INET) { auto* t = (const MIB_TCPTABLE_OWNER_PID*)buf.data(); for (DWORD k = 0; k < t->dwNumEntries; k++) if (t->table[k].dwState != MIB_TCP_STATE_LISTEN) tmp[t->table[k].dwOwningPid]++; }
                    else { auto* t = (const MIB_TCP6TABLE_OWNER_PID*)buf.data(); for (DWORD k = 0; k < t->dwNumEntries; k++) if (t->table[k].dwState != MIB_TCP_STATE_LISTEN) tmp[t->table[k].dwOwningPid]++; }
                }
            }
            sz = 0;
            if (GetExtendedUdpTable(nullptr, &sz, FALSE, af, UDP_TABLE_OWNER_PID, 0) == ERROR_INSUFFICIENT_BUFFER && sz > 0) {
                std::vector<BYTE> buf(sz);
                if (GetExtendedUdpTable(buf.data(), &sz, FALSE, af, UDP_TABLE_OWNER_PID, 0) == NO_ERROR) {
                    if (af == AF_INET) { auto* t = (const MIB_UDPTABLE_OWNER_PID*)buf.data(); for (DWORD k = 0; k < t->dwNumEntries; k++) tmp[t->table[k].dwOwningPid]++; }
                    else { auto* t = (const MIB_UDP6TABLE_OWNER_PID*)buf.data(); for (DWORD k = 0; k < t->dwNumEntries; k++) tmp[t->table[k].dwOwningPid]++; }
                }
            }
        }
        rawSock.add(MsSince(t0));
    }

    // --- ResolveTick (one resolver, like the worker loop; first call is warm-up because
    //     GetProcMeta fills its pid cache).
    AppResolver resolver;
    resolver.ResolveTick(pidBytes, 1000, false);
    Stat resolve;
    size_t lastApps = 0;
    for (int i = 0; i < nResolve; i++) {
        auto t0 = std::chrono::steady_clock::now();
        auto snaps = resolver.ResolveTick(pidBytes, 1000, false);
        resolve.add(MsSince(t0));
        lastApps = snaps.size();
    }

    // --- BuildWidgetView (default settings, scale 1.0; also 1.25 like a 125% display).
    Stat view100, view125;
    for (int i = 0; i < nView; i++) {
        auto t0 = std::chrono::steady_clock::now();
        WidgetView v = BuildWidgetView(set, WidgetKind::ValuesGraph, 1.0);
        view100.add(MsSince(t0));
        if (i == 0) printf("view(1.0): %d rows, %dx%d\n", (int)v.rows.size(), v.width, v.height);
    }
    for (int i = 0; i < nView; i++) {
        auto t0 = std::chrono::steady_clock::now();
        BuildWidgetView(set, WidgetKind::TwoLines, 1.25);
        view125.add(MsSince(t0));
    }

    // --- PaintWidget on a real layered window of the widget class.
    Stat paint, paintSame, idleChanged, idleSkip, tBitmap, tHbitmap, tUpdate;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW wc{CS_DBLCLKS, WidgetWndProc, 0, 0, inst, nullptr, LoadCursorW(nullptr, IDC_HAND), nullptr, nullptr, L"TnmBenchWidget"};
    RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"TnmBenchWidget", L"bench",
                             WS_POPUP, -2000, -2000, 132, 30, nullptr, nullptr, inst, nullptr);
    if (w) {
        g_hWidget.store(w);
        g_effectiveKind.store((int)WidgetKind::ValuesGraph);
        WidgetView v = BuildWidgetView(set, WidgetKind::ValuesGraph, 1.0);
        SetWindowPos(w, nullptr, -2000, -2000, std::max(60, v.width), std::max(20, v.height), SWP_NOACTIVATE | SWP_NOZORDER);
        RECT rc{}; GetClientRect(w, &rc);
        printf("paint window client: %ldx%ld\n", rc.right, rc.bottom);
        PaintWidget(w);   // warm-up (fonts / D2D caches)
        for (int i = 0; i < nPaint; i++) {
            // Alternate the speed a little so every iteration is a real repaint (the paint
            // skip only triggers when nothing changed), then also time the skipped repaint.
            g_downSpeed.store(5600000.0 + (i % 7) * 1337.0);
            auto t0 = std::chrono::steady_clock::now();
            PaintWidget(w);
            paint.add(MsSince(t0));
        }
        for (int i = 0; i < nPaint; i++) {
            auto t0 = std::chrono::steady_clock::now();
            PaintWidget(w);
            paintSame.add(MsSince(t0));
        }
        // Idle state (no traffic): static pill, the key lets unchanged repaints be skipped.
        g_downSpeed.store(0.0); g_upSpeed.store(0.0);
        g_connected.store(true);
        PaintWidget(w);   // settles the key for the idle state
        for (int i = 0; i < nPaint; i++) {
            g_downSpeed.store((i % 2) ? 0.0 : 1.0);
            auto t0 = std::chrono::steady_clock::now();
            PaintWidget(w);
            idleChanged.add(MsSince(t0));
        }
        for (int i = 0; i < nPaint; i++) {
            auto t0 = std::chrono::steady_clock::now();
            PaintWidget(w);
            idleSkip.add(MsSince(t0));
        }
        // Breakdown of the layered-window tail: bitmap + GetHBITMAP + UpdateLayeredWindow.
        RECT cr{}; GetClientRect(w, &cr); int bw = cr.right, bh = cr.bottom;
        HDC screen = GetDC(nullptr);
        for (int i = 0; i < nPaint; i++) {
            auto t0 = std::chrono::steady_clock::now();
            Bitmap nb(bw, bh, PixelFormat32bppPARGB);
            Graphics ng(&nb);
            ng.Clear(Color(0, 0, 0, 0));
            tBitmap.add(MsSince(t0));
            HBITMAP hb = nullptr;
            t0 = std::chrono::steady_clock::now();
            nb.GetHBITMAP(Color(0, 0, 0, 0), &hb);
            tHbitmap.add(MsSince(t0));
            t0 = std::chrono::steady_clock::now();
            if (hb && screen) {
                HDC mdc = CreateCompatibleDC(screen);
                HGDIOBJ old = SelectObject(mdc, hb);
                RECT wr2{}; GetWindowRect(w, &wr2);
                POINT dst2{wr2.left, wr2.top}, src2{0, 0}; SIZE sz2{bw, bh};
                BLENDFUNCTION bl{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
                UpdateLayeredWindow(w, screen, &dst2, &sz2, mdc, &src2, 0, &bl, ULW_ALPHA);
                SelectObject(mdc, old); DeleteDC(mdc);
            }
            tUpdate.add(MsSince(t0));
            if (hb) DeleteObject(hb);
        }
        if (screen) ReleaseDC(nullptr, screen);
        DestroyWindow(w);
    } else {
        printf("widget window creation failed: %lu\n", GetLastError());
    }

    // Dashboard back buffer: per-paint CreateCompatibleBitmap(960x720) vs reusing a cached one.
    {
        HDC screen = GetDC(nullptr);
        Stat fresh, reused;
        if (screen) {
            const int dw = 960, dh = 720;
            for (int i = 0; i < 60; i++) {
                auto t0 = std::chrono::steady_clock::now();
                HDC dc = CreateCompatibleDC(screen);
                HBITMAP bm = CreateCompatibleBitmap(screen, dw, dh);
                HGDIOBJ o = SelectObject(dc, bm);
                SelectObject(dc, o); DeleteObject(bm); DeleteDC(dc);
                fresh.add(MsSince(t0));
            }
            HDC dc = CreateCompatibleDC(screen);
            HBITMAP bm = CreateCompatibleBitmap(screen, dw, dh);
            for (int i = 0; i < 60; i++) {
                auto t0 = std::chrono::steady_clock::now();
                HGDIOBJ o = SelectObject(dc, bm);
                SelectObject(dc, o);
                reused.add(MsSince(t0));
            }
            DeleteObject(bm); DeleteDC(dc);
            Report("popup buffer create+paint", fresh);
            Report("popup buffer reuse+select", reused);
            ReleaseDC(nullptr, screen);
        }
    }
    printf("--- summary (%d apps resolved, %zu pids with traffic)\n", (int)lastApps, pidBytes.size());
    Report("raw Toolhelp snapshot", rawSnap);
    Report("raw services enum", rawSvc);
    Report("raw 4 socket tables", rawSock);
    Report("ResolveTick", resolve);
    Report("BuildWidgetView @1.0", view100);
    Report("BuildWidgetView @1.25", view125);
    Report("PaintWidget (changed)", paint);
    Report("PaintWidget (unchanged)", paintSame);
    Report("idle PaintWidget (changed)", idleChanged);
    Report("idle PaintWidget (skipped)", idleSkip);
    Report("  bitmap+graphics+clear", tBitmap);
    Report("  GetHBITMAP", tHbitmap);
    Report("  UpdateLayeredWindow", tUpdate);
    return 0;
}




