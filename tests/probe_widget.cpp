// ===========================================================================
// Tray Network Meter - widget pill visual probe
// ===========================================================================
// Paints the taskbar pill widget (PaintWidget -> UpdateLayeredWindow on a real layered
// window of the widget class) and saves it as a transparent PNG, e.g. for docs\images.
//
// Env: PROBE_OUT   output PNG (default %TEMP%\opencode\widget.png)
//      PROBE_KIND  WidgetKind index (0 ValuesGraph, 1 ValuesOnly, 2 TwoLinesGraph,
//                  3 TwoLines, 4 GraphOnly, 5 TopApp); default 0
//      PROBE_LIGHT 1 = light theme
//      PROBE_S100  DPI scale percent (default 100; 150 renders a crisp 150% pill)
#define TNM_STANDALONE 1
#define WH_MOD_ID L"tray-network-meter"
#define WH_MOD_VERSION L"1.3.2"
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
static std::wstring envStr(const wchar_t* n, const wchar_t* def) { WCHAR b[512]; return GetEnvironmentVariableW(n, b, 512) ? std::wstring(b) : std::wstring(def); }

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

int main() {
    GdiplusStartupInput in; ULONG_PTR tok = 0;
    if (GdiplusStartup(&tok, &in, nullptr) != Ok) { printf("gdi+ fail\n"); return 1; }
    g_gdiplusReady.store(true);
    LoadSettings();
    EnsureEmbeddedFonts();
    Settings set = GetSettings();
    set.theme = envFlag(L"PROBE_LIGHT") ? ThemeMode::Light : ThemeMode::Dark;
    const int s100 = envInt(L"PROBE_S100", 100);
    const REAL s = (REAL)s100 / 100.0f;
    const int kind = ClampInt(envInt(L"PROBE_KIND", 0), 0, kWidgetKindCount - 1);
    const std::wstring outPath = envStr(L"PROBE_OUT", L"C:\\Users\\Sid\\AppData\\Local\\Temp\\opencode\\widget.png");

    g_connected.store(true); g_combined.store(false); g_paused.store(false);
    g_downSpeed.store(5600000.0); g_upSpeed.store(820000.0);
    for (int i = 0; i < kSparkSamples; i++) {
        g_sparkDown[i] = 1800000.0 + 3600000.0 * (0.5 + 0.5 * sin(i * 0.55)) * (0.55 + 0.45 * (double)i / (double)kSparkSamples);
        g_sparkUp[i] = 260000.0 + 520000.0 * (0.5 + 0.5 * sin(i * 0.55 + 1.1)) * (0.55 + 0.45 * (double)i / (double)kSparkSamples);
    }
    g_sparkHead = 0;
    { std::lock_guard<std::mutex> lk(g_netInfoMx); g_adapterAlias = L"Wi-Fi"; g_adapterDescription = L"Intel(R) Wi-Fi 6 AX201 160MHz"; g_adapterIpv4 = L"192.168.1.24"; }

    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSW wc{CS_DBLCLKS, WidgetWndProc, 0, 0, inst, nullptr, LoadCursorW(nullptr, IDC_HAND), nullptr, nullptr, L"TnmProbeWidget"};
    RegisterClassW(&wc);
    g_effectiveKind.store(kind);
    WidgetView v = BuildWidgetView(set, (WidgetKind)kind, s);
    const int ww = std::max(40, v.width), wh = std::max(20, v.height);
    const int px = 80, py = 80;
    HWND w = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"TnmProbeWidget", L"probe",
                             WS_POPUP, px, py, ww, wh, nullptr, nullptr, inst, nullptr);
    if (!w) { printf("window failed: %lu\n", GetLastError()); return 1; }
    g_hWidget.store(w);
    SetWindowPos(w, HWND_TOPMOST, px, py, ww, wh, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    PaintWidget(w);   // warm-up + first paint
    PaintWidget(w);
    Sleep(120);

    // PrintWindow with PW_RENDERFULLCONTENT reads the layered surface (premultiplied ARGB).
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = ww;
    bi.bmiHeader.biHeight = -wh;   // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HDC mdc = CreateCompatibleDC(screen);
    HBITMAP dib = CreateDIBSection(mdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mdc, dib);
    bool ok = PrintWindow(w, mdc, 2 /* PW_RENDERFULLCONTENT */) != FALSE;
    if (!ok) ok = BitBlt(mdc, 0, 0, ww, wh, screen, px, py, SRCCOPY) != FALSE;
    GdiFlush();
    if (ok && bits) {
        // Premultiplied -> straight alpha, and report what came back.
        unsigned char* p = (unsigned char*)bits;
        long nonZeroAlpha = 0;
        for (int i = 0; i < ww * wh; i++) {
            const unsigned a = p[i * 4 + 3];
            if (a) nonZeroAlpha++;
            if (a > 0 && a < 255) {
                for (int c = 0; c < 3; c++) {
                    const unsigned v = p[i * 4 + c];
                    p[i * 4 + c] = (unsigned char)std::min<unsigned>(255u, (v * 255u + a / 2) / a);
                }
            }
        }
        Bitmap out(ww, wh, ww * 4, PixelFormat32bppARGB, (BYTE*)bits);
        CLSID png; EncoderClsid(L"image/png", &png);
        Status st = out.Save(outPath.c_str(), &png, nullptr);
        printf("widget kind=%d %dx%d scale=%d alphaPixels=%ld printWindow=%d save=%d -> %ls\n",
               kind, ww, wh, s100, nonZeroAlpha, ok ? 1 : 0, (int)st, outPath.c_str());
    } else {
        printf("capture failed (printWindow=%d)\n", ok ? 1 : 0);
    }
    SelectObject(mdc, old);
    DeleteObject(dib);
    DeleteDC(mdc);
    ReleaseDC(nullptr, screen);
    DestroyWindow(w);
    return 0;
}
