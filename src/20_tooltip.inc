// ===========================================================================
// Custom Modern Layered Tooltip
// ===========================================================================
static const int kTooltipWifiExtra = 18;
static float g_tooltipAlpha = 0.0f, g_tooltipTargetAlpha = 0.0f;
static ULONGLONG g_tooltipAnimTick = 0;
static bool g_tooltipVisible = false;
static const int kTooltipBaseW = 268, kTooltipBaseH = 122;

static void EnsureWidgetWindow();

static void PaintTooltip(HWND hwnd) {
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return;
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    Settings set = GetSettings();
    Palette pal = MakePalette(set);
    LiveInfo live = GetLiveInfo();
    SYSTEMTIME st;
    int32_t todayDay = LocalDayNow(&st);
    Flow today = g_history.GetDayTotal(todayDay);
    std::vector<AppRowView> topApps = g_appStore.Query(AppFilter::All, AppTimeframe::Live, AppSort::Speed, todayDay, st.wHour);
    REAL s = (REAL)GetScaleForWindow(hwnd);
    bool paused = g_paused.load();

    Bitmap bmp(w, h, PixelFormat32bppPARGB);
    if (bmp.GetLastStatus() != Ok) return;
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.Clear(Color(0, 0, 0, 0));

    REAL rad = 10.0f * s;   // same panel radius as the dashboard cards (RPanel)
    FillRoundRect(g, 0.5f, 0.5f, (REAL)w - 1.0f, (REAL)h - 1.0f, rad, pal.tooltipBg);
    StrokeRoundRect(g, 0.5f, 0.5f, (REAL)w - 1.5f, (REAL)h - 1.5f, rad, pal.tooltipBorder, 1.0f);

    // Round 18: the tooltip uses the bundled design fonts too - Instrument Sans for text,
    // JetBrains Mono for the live rates.
    const std::wstring fam = EffectiveFontFamily(set);
    const std::wstring disp = EffectiveDisplayFamily(set);
    Font titleF = MakeDesignFont(fam, 11.5f * s, FontStyleBold);
    Font valF = MakeDesignFont(disp, 12.0f * s, FontStyleBold);
    Font bodyF = MakeDesignFont(fam, 11.0f * s, FontStyleRegular);
    Font tinyF = MakeDesignFont(fam, 10.0f * s, FontStyleRegular);

    REAL pad = 13.0f * s, cw = (REAL)w - pad * 2, y = 10.0f * s;
    Color dotC = paused ? pal.warn : (live.connected ? pal.ok : pal.danger);
    SolidBrush dotB(dotC);
    g.FillEllipse(&dotB, pad, y + 5.0f * s, 7.0f * s, 7.0f * s);
    std::wstring hdr = paused ? L"Paused" : (!live.alias.empty() ? live.alias : L"No active adapter");
    DrawTextIn(g, hdr, titleF, pal.text, pad + 13.0f * s, y, cw - 13.0f * s, 17.0f * s, StringAlignmentNear, true);
    y += 22.0f * s;

    if (live.combined) {
        DrawTextIn(g, L"Data rate", bodyF, pal.muted, pad, y, cw * 0.45f, 18.0f * s, StringAlignmentNear);
        DrawTextIn(g, FormatSpeed(live.downBps, set) + L" (est.)", valF, pal.text, pad + cw * 0.45f, y, cw * 0.55f, 18.0f * s, StringAlignmentFar);
        y += 22.0f * s;
    } else {
        DrawArrowIcon(g, pad + 5.0f * s, y + 9.0f * s, 10.0f * s, true, pal.down, std::max(1.5f, 1.7f * s));
        DrawTextIn(g, FormatSpeed(live.downBps, set), valF, pal.text, pad + 14.0f * s, y, cw * 0.44f, 18.0f * s, StringAlignmentNear);
        DrawArrowIcon(g, pad + cw * 0.52f + 5.0f * s, y + 9.0f * s, 10.0f * s, false, pal.up, std::max(1.5f, 1.7f * s));
        DrawTextIn(g, FormatSpeed(live.upBps, set), valF, pal.text, pad + cw * 0.52f + 14.0f * s, y, cw * 0.48f - 14.0f * s, 18.0f * s, StringAlignmentNear);
        y += 23.0f * s;
    }

    if (const WifiInfo wifi = WifiInfoCached(); wifi.valid) {
        // Wi-Fi details line; weakly tinted amber/red when the signal is weak.
        const Color wifiC = (wifi.signalPct >= 0 && wifi.signalPct < 20) ? pal.danger : (WifiSignalWeak(wifi.signalPct) ? pal.warn : pal.text);
        DrawTextIn(g, L"Wi-Fi", bodyF, pal.muted, pad, y, cw * 0.22f, 18.0f * s, StringAlignmentNear);
        DrawTextIn(g, WifiDetailLine(wifi), bodyF, wifiC, pad + cw * 0.20f, y, cw * 0.80f, 18.0f * s, StringAlignmentFar, true);
        y += (REAL)kTooltipWifiExtra * s;
    }

    SolidBrush divB(pal.hairline);
    g.FillRectangle(&divB, pad, y + 1.0f * s, cw, std::max(1.0f, std::round(s)));
    y += 7.0f * s;

    DrawTextIn(g, L"Today", bodyF, pal.muted, pad, y, cw * 0.30f, 17.0f * s, StringAlignmentNear);
    std::wstring todayStr = live.combined ? FormatBytes(today.Total())
                                          : (FormatBytes(today.Total()) + L"  (\u2193" + FormatBytes(today.down) + L" \u2191" + FormatBytes(today.up) + L")");
    DrawTextIn(g, todayStr, bodyF, pal.text, pad + cw * 0.25f, y, cw * 0.75f, 17.0f * s, StringAlignmentFar, true);
    y += 19.0f * s;

    if (!topApps.empty() && (topApps[0].liveDownBps + topApps[0].liveUpBps) > 0.0) {
        std::wstring topLine = L"Top: " + topApps[0].displayName + L" (" + FormatSpeed(topApps[0].liveDownBps + topApps[0].liveUpBps, set, true) + L")";
        DrawTextIn(g, topLine, tinyF, pal.accentWarm, pad, y, cw, 15.0f * s, StringAlignmentNear, true);
    } else if (!live.ipv4.empty()) {
        DrawTextIn(g, L"IPv4  " + live.ipv4, tinyF, pal.faint, pad, y, cw, 15.0f * s, StringAlignmentNear, true);
    } else {
        DrawTextIn(g, L"Click for dashboard \u00B7 Middle-click switches view", tinyF, pal.faint, pad, y, cw, 15.0f * s, StringAlignmentNear, true);
    }
    y += 16.0f * s;
    {
        wchar_t resBuf[96];
        swprintf(resBuf, 96, L"Mod: %.1f MB \u00B7 %.1f%% CPU", (double)g_modMemMB.load(), (double)g_modCpuPct.load());
        DrawTextIn(g, resBuf, tinyF, pal.faint, pad, y, cw, 13.0f * s, StringAlignmentNear, true);
    }

    HBITMAP hbmp = nullptr;
    if (bmp.GetHBITMAP(Color(0, 0, 0, 0), &hbmp) != Ok || !hbmp) return;
    HDC screenDC = GetDC(nullptr);
    HDC memDC = screenDC ? CreateCompatibleDC(screenDC) : nullptr;
    if (screenDC && memDC) {
        HGDIOBJ old = SelectObject(memDC, hbmp);
        RECT wr{}; GetWindowRect(hwnd, &wr);
        POINT dst{wr.left, wr.top}, src{0, 0}; SIZE size{w, h};
        BYTE alpha = (BYTE)ClampInt((int)lround(g_tooltipAlpha * 255.0f), 0, 255);
        BLENDFUNCTION blend{AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA};
        UpdateLayeredWindow(hwnd, screenDC, &dst, &size, memDC, &src, 0, &blend, ULW_ALPHA);
        SelectObject(memDC, old);
    }
    if (memDC) DeleteDC(memDC);
    if (screenDC) ReleaseDC(nullptr, screenDC);
    DeleteObject(hbmp);
}

static void HideCustomTooltip() {
    if (HWND widget = g_hWidget.load()) KillTimer(widget, IDT_TOOLTIP_DELAY);
    HWND tip = g_hTooltip.load();
    if (!tip) return;
    g_tooltipTargetAlpha = 0.0f; g_tooltipAlpha = 0.0f; g_tooltipVisible = false;
    KillTimer(tip, IDT_TOOLTIP_ANIM);
    if (IsWindowVisible(tip)) ShowWindow(tip, SW_HIDE);
}

static void ShowCustomTooltip(HWND widget) {
    HWND tip = g_hTooltip.load();
    if (!tip || !GetSettings().showTooltip || !IsWindowVisible(widget)) return;
    double scale = GetScaleForWindow(widget);
    int extra = 0;
    if (WifiInfoCached().valid) extra += kTooltipWifiExtra;
    int w = (int)lround(kTooltipBaseW * scale), h = (int)lround((kTooltipBaseH + extra) * scale);
    RECT wr{}; GetWindowRect(widget, &wr);
    TaskbarInfo tb; bool haveTb = GetTaskbarInfo(&tb);
    HMONITOR monitor = MonitorFromWindow(widget, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    if (!monitor || !GetMonitorInfoW(monitor, &mi)) mi.rcMonitor = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    int gap = (int)lround(8 * scale), x = (wr.left + wr.right) / 2 - w / 2, y = wr.top - h - gap;
    if (haveTb) {
        if (tb.edge == TaskbarEdge::Top) y = tb.rect.bottom + gap;
        else if (tb.edge == TaskbarEdge::Left) { x = tb.rect.right + gap; y = wr.top; }
        else if (tb.edge == TaskbarEdge::Right) { x = tb.rect.left - w - gap; y = wr.top; }
        else y = tb.rect.top - h - gap;
    }
    x = ClampInt(x, mi.rcMonitor.left + 4, std::max(mi.rcMonitor.left + 4, mi.rcMonitor.right - w - 4));
    y = ClampInt(y, mi.rcMonitor.top + 4, std::max(mi.rcMonitor.top + 4, mi.rcMonitor.bottom - h - 4));
    g_tooltipVisible = true; g_tooltipAlpha = 0.05f; g_tooltipTargetAlpha = 1.0f; g_tooltipAnimTick = GetTickCount64();
    SetWindowPos(tip, HWND_TOPMOST, x, y, w, h, SWP_SHOWWINDOW | SWP_NOACTIVATE);
    PaintTooltip(tip);
    SetTimer(tip, IDT_TOOLTIP_ANIM, 16, nullptr);
}

static LRESULT CALLBACK TooltipWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_TIMER:
            if (wParam == IDT_TOOLTIP_ANIM) {
                ULONGLONG now = GetTickCount64();
                float dt = g_tooltipAnimTick ? (now - g_tooltipAnimTick) / 1000.0f : 0.016f;
                g_tooltipAnimTick = now;
                bool moving = StepExp(g_tooltipAlpha, g_tooltipTargetAlpha, 26.0f, dt);
                PaintTooltip(hwnd);
                if (!moving) KillTimer(hwnd, IDT_TOOLTIP_ANIM);
                return 0;
            }
            if (wParam == IDT_WATCHDOG) { EnsureWidgetWindow(); return 0; }
            break;
        case APP_WM_REFRESH:
            if (g_tooltipVisible && IsWindowVisible(hwnd)) PaintTooltip(hwnd);
            return 0;
        case WM_DESTROY: g_hTooltip.store(nullptr); return 0;
        default:
            if (g_taskbarCreatedMsg && msg == g_taskbarCreatedMsg) { EnsureWidgetWindow(); return 0; }
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

