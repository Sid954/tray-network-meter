// ---------------------------------------------------------------------------
// Desktop notifications (balloon / toast via a temporary notification-area icon)
// ---------------------------------------------------------------------------
static const UINT kBalloonIconId = 0x544E4D;

static void HideDesktopBalloon(HWND hwnd) {
    if (!hwnd) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid); nid.hWnd = hwnd; nid.uID = kBalloonIconId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

static void ShowDesktopBalloon(HWND hwnd, const std::wstring& title, const std::wstring& text, bool warning) {
    if (!hwnd) return;
    if (QuietHoursActiveNow()) return;   // v1.3.0: quiet hours silence Windows notifications
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = kBalloonIconId;
    nid.uFlags = NIF_INFO | NIF_ICON | NIF_TIP | NIF_MESSAGE;
    nid.uCallbackMessage = APP_WM_REFRESH;  // ignored; refresh is harmless
    nid.hIcon = LoadIconW(nullptr, warning ? IDI_WARNING : IDI_INFORMATION);
    lstrcpynW(nid.szTip, L"Network Meter", ARRAYSIZE(nid.szTip));
    lstrcpynW(nid.szInfoTitle, title.c_str(), ARRAYSIZE(nid.szInfoTitle));
    lstrcpynW(nid.szInfo, text.c_str(), ARRAYSIZE(nid.szInfo));
    nid.dwInfoFlags = (warning ? NIIF_WARNING : NIIF_INFO) | NIIF_RESPECT_QUIET_TIME;
    if (!Shell_NotifyIconW(NIM_ADD, &nid)) Shell_NotifyIconW(NIM_MODIFY, &nid);
    SetTimer(hwnd, IDT_POPUP_BALLOON, 12000, nullptr);
}

static void DrawPopupTabContent(Graphics& g, const PopupLayout& L, const Palette& pal, const PopupFonts& F,
                                const Settings& set, const LiveInfo& live, PopupTab tab) {
    switch (tab) {
        case PopupTab::Today: DrawTodayTab(g, L, pal, F, set, live); break;
        case PopupTab::Apps: DrawAppsTab(g, L, pal, F, set); break;
        case PopupTab::Daily: DrawDailyTab(g, L, pal, F, set, live.combined); break;
        case PopupTab::Monthly: DrawMonthlyTab(g, L, pal, F, set, live.combined); break;
        case PopupTab::Speed: DrawSpeedTab(g, L, pal, F); break;
    }
}

// v1.3.0: first-run welcome card and the keyboard-shortcut sheet (F1 / tray menu). Both draw
// over the tab content area and are dismissed by any click or Esc.
static bool OverlayOpen() { return g_showShortcuts || g_showWelcome; }

static void DrawOverlayCard(Graphics& g, const PopupLayout& L, const Palette& pal, const PopupFonts& F) {
    const REAL s = L.s;
    SolidBrush bg(pal.ground);
    const REAL top = L.contentY - 2 * s, h = (L.contentBottom - L.contentY) + 4 * s;
    g.FillRectangle(&bg, RectF(0, top, L.W, h));
    GraphicsState clip = g.Save();
    g.SetClip(RectF(0, top, L.W, h));
    const REAL x = L.m + 6 * s, w = L.W - 2 * x;
    REAL y = L.contentY + 10 * s;
    DrawTextIn(g, g_showWelcome ? L"Welcome to Tray Network Meter" : L"Keyboard shortcuts and gestures", F.title,
               pal.text, x, y, w, 26 * s, StringAlignmentNear, true);
    y += 28 * s;
    struct Row { const wchar_t* key; const wchar_t* desc; };
    static const Row kWelcomeRows[] = {
        {L"Pill", L"Live download and upload speed in the taskbar. Click it to open this dashboard."},
        {L"Today", L"Last 60 seconds, 60 minutes or 24 hours plus today's top apps and hourly usage."},
        {L"Apps", L"What is using bandwidth right now, in the last hour, today or over 30 days."},
        {L"Daily / Monthly", L"Day-by-day history, monthly totals, data limits and the cap forecast."},
        {L"Speed", L"Speed tests and ping against public testers; results are kept in history."},
        {L"Pill menu", L"Right-click the pill for traffic source, theme, restore internet and more."},
        {L"Move it", L"Drag the pill along the taskbar. Double-click it to re-dock the dashboard."},
        {L"Shortcuts", L"Press F1 any time for the full list of keys and pill gestures."},
    };
    static const Row kShortcutRows[] = {
        {L"Ctrl+Alt+N", L"Open or close the dashboard"},
        {L"Ctrl+Alt+P", L"Pause or resume tracking"},
        {L"Ctrl+Alt+S", L"Run a speed test (and open Speed)"},
        {L"1 \u2013 5", L"Switch tab"},
        {L"\u2190 / \u2192", L"Previous / next tab"},
        {L"F1", L"This shortcut sheet"},
        {L"Esc", L"Close the dashboard (or this sheet)"},
        {L"Tab", L"Move keyboard focus (Shift+Tab goes back)"},
        {L"Enter / Space", L"Activate the focused control"},
        {L"Left / Right", L"Adjust a focused slider or choice"},
        {L"F3 / Ctrl+F", L"Search settings"},
        {L"Click pill", L"Open or close the dashboard"},
        {L"Drag pill", L"Move the pill along the taskbar"},
        {L"Long-press", L"Pause or resume tracking"},
        {L"Double-click", L"Re-dock the dashboard"},
        {L"Wheel", L"Change the pill view"},
        {L"Middle-click", L"Cycle the pill view"},
        {L"Right-click", L"Menu: what's using bandwidth, restore internet, source, theme"},
    };
    const Row* rows = g_showWelcome ? kWelcomeRows : kShortcutRows;
    const int n = g_showWelcome ? (int)(sizeof(kWelcomeRows) / sizeof(kWelcomeRows[0]))
                                : (int)(sizeof(kShortcutRows) / sizeof(kShortcutRows[0]));
    const REAL avail = (L.contentBottom - 26 * s) - y;
    const REAL step = ClampFloat(avail / (REAL)std::max(1, n), 15.0f * s, 25.0f * s);
    const REAL keyW = std::min(150.0f * s, w * 0.28f);
    for (int i = 0; i < n; i++) {
        DrawTextIn(g, rows[i].key, F.monoBold, pal.text, x, y, keyW, step, StringAlignmentNear, true);
        DrawTextIn(g, rows[i].desc, F.small, MixColor(pal.muted, pal.text, 0.40f), x + keyW + 10 * s, y, w - keyW - 10 * s,
                   step, StringAlignmentNear, true);
        y += step;
    }
    DrawTextIn(g, L"Click anywhere to continue", F.smallBold, pal.accent, x, L.contentBottom - 24 * s, w, 20 * s,
               StringAlignmentNear, true);
    g.Restore(clip);
}

static void DrawPopupContent(Graphics& g, const PopupLayout& L, const Settings& set, const LiveInfo& live) {
    Palette pal = MakePalette(set);
    REAL s = L.s, m = L.m;
    SolidBrush bg(pal.ground);
    g.FillRectangle(&bg, RectF(0, 0, L.W, L.H));
    PopupFonts F(EffectiveFontFamily(set), EffectiveDisplayFamily(set), s, TextScaleNow());

    // Header: brand mark + wordmark, underline tabs, then Pin / Pause / Settings / Close.
    {
        const REAL markSz = 24.0f * s, markX = L.brandRect.X, markY = L.brandRect.Y + (L.brandRect.Height - markSz) / 2.0f;
        DrawBrandMark(g, markX, markY, markSz, pal);
        const REAL tx = markX + markSz + 8.0f * s;
        DrawFittedText(g, L"Network Meter", F.wordmark, pal.text, tx, L.brandRect.Y + (L.brandRect.Height - 22 * s) / 2.0f,
                       std::max<REAL>(20.0f * s, L.brandRect.GetRight() - tx), 22 * s, StringAlignmentNear, 0.0f, 0.72f);
    }

    static const HitId kTabHits[kPopupTabCount] = {HIT_TAB_0, HIT_TAB_1, HIT_TAB_2, HIT_TAB_3, HIT_TAB_4};
    DrawTextTabs(g, L.tabsOuter, {L.tabs[0], L.tabs[1], L.tabs[2], L.tabs[3], L.tabs[4]},
                 {L"Today", L"Apps", L"Daily", L"Monthly", L"Speed"}, g_anim.tabPos, (int)g_tab, kTabHits, pal, F.bodyBold, F.body, s);

    const bool pinned = g_pinned.load();
    DrawFlatIconBtn(g, L.pinBtn, g_anim.hover[HIT_PIN], g_anim.press[HIT_PIN], pinned, pal, s);
    DrawPinIcon(g, L.pinBtn.X + L.pinBtn.Width / 2.0f, L.pinBtn.Y + L.pinBtn.Height / 2.0f, 15 * s,
                pinned ? pal.accent : MixColor(pal.muted, pal.text, g_anim.hover[HIT_PIN]), pinned, std::max((REAL)1.4f, 1.5f * s));

    bool paused = g_paused.load();
    DrawFlatIconBtn(g, L.pauseBtn, g_anim.hover[HIT_PAUSE], g_anim.press[HIT_PAUSE], paused, pal, s);
    DrawPausePlayIcon(g, L.pauseBtn.X + L.pauseBtn.Width / 2.0f, L.pauseBtn.Y + L.pauseBtn.Height / 2.0f, 13 * s, paused,
                      paused ? pal.warn : MixColor(pal.muted, pal.text, g_anim.hover[HIT_PAUSE]), std::max((REAL)1.5f, 1.5f * s));

    DrawFlatIconBtn(g, L.settingsBtn, g_anim.hover[HIT_SETTINGS], g_anim.press[HIT_SETTINGS], L.settingsOpen, pal, s);
    DrawGearIcon(g, L.settingsBtn.X + L.settingsBtn.Width / 2.0f, L.settingsBtn.Y + L.settingsBtn.Height / 2.0f, 16 * s,
                 L.settingsOpen ? pal.accent : MixColor(pal.muted, pal.text, g_anim.hover[HIT_SETTINGS]), std::max((REAL)1.5f, 1.5f * s));

    DrawFlatIconBtn(g, L.closeBtn, g_anim.hover[HIT_CLOSE], g_anim.press[HIT_CLOSE], false, pal, s);
    DrawCloseIcon(g, L.closeBtn.X + L.closeBtn.Width / 2.0f, L.closeBtn.Y + L.closeBtn.Height / 2.0f, 12 * s,
                  MixColor(pal.muted, pal.text, g_anim.hover[HIT_CLOSE]), std::max((REAL)1.5f, 1.5f * s));

    // 1px hairlines separate the header and the footer from the content (page edges, full bleed).
    FillRoundRect(g, 0, L.headerBottom - 1.0f, L.W, 1.0f, 0.0f, pal.hairline);
    if (L.footerTop > 0) FillRoundRect(g, 0, L.footerTop, L.W, 1.0f, 0.0f, pal.hairline);

    if (L.contentOk) {
        // Popup open: the content rises a few pixels from below with a strong ease-out.
        if (g_anim.openReveal < 0.995f) g.TranslateTransform(0, (1.0f - EaseOutQuint(g_anim.openReveal)) * 12.0f * s);
        if (L.settingsOpen) {
            DrawSettingsBody(g, L, pal, F, GetUiPrefs(), s);
        } else if (g_anim.tabSlide < 0.9995f && g_anim.tabDir != 0) {
            // Fade-through tab change (no slide, no wipe): the new tab fades in while drifting
            // up a few pixels into place, and the old tab fades out a little faster on an
            // offscreen layer, drifting the same way. Both use a smoothstep so the motion
            // starts and ends at zero velocity: the swap reads as one calm dissolve.
            const REAL ch = L.contentBottom - L.contentY;
            const float t = ClampFloat(g_anim.tabSlide, 0.0f, 1.0f);
            const float e = t * t * (3.0f - 2.0f * t);
            const float te = ClampFloat(t * 1.45f, 0.0f, 1.0f);
            const float eo = te * te * (3.0f - 2.0f * te);
            const REAL inY = (1.0f - e) * 10.0f * s;
            const REAL outY = -eo * 7.0f * s;
            const float outAlpha = 1.0f - eo;
            const RectF contentClip(0, L.contentY - 2 * s, L.W, ch + 4 * s);
            GraphicsState slideState = g.Save();
            g.SetClip(contentClip);
            if (inY > 0.01f) g.TranslateTransform(0, inY);
            DrawPopupTabContent(g, L, pal, F, set, live, g_tab);
            g.Restore(slideState);
            if (outAlpha > 0.02f && g_anim.prevTab != g_tab) {
                PopupLayout prevL = BuildPopupLayoutFor(L.W, L.H, s, (int)g_anim.prevTab);
                if (prevL.contentOk && !prevL.settingsOpen) {
                    const INT bw = (INT)std::ceil(L.W), bh = (INT)std::ceil(L.H);
                    Bitmap prevBmp(bw, bh, PixelFormat32bppPARGB);
                    if (prevBmp.GetLastStatus() == Ok) {
                        Graphics pg(&prevBmp);
                        pg.SetSmoothingMode(SmoothingModeAntiAlias);
                        pg.SetPixelOffsetMode(PixelOffsetModeHalf);
                        pg.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
                        pg.Clear(Color(0, 0, 0, 0));
                        pg.TranslateTransform(0, outY);
                        DrawPopupTabContent(pg, prevL, pal, F, set, live, g_anim.prevTab);
                        pg.Flush(FlushIntentionSync);
                        ColorMatrix cm;
                        memset(&cm, 0, sizeof(cm));
                        cm.m[0][0] = 1.0f; cm.m[1][1] = 1.0f; cm.m[2][2] = 1.0f;
                        cm.m[3][3] = outAlpha; cm.m[4][4] = 1.0f;
                        ImageAttributes ia;
                        ia.SetColorMatrix(&cm);
                        GraphicsState ost = g.Save();
                        g.SetClip(contentClip);
                        g.DrawImage(&prevBmp, RectF(0, 0, (REAL)bw, (REAL)bh), 0, 0, (REAL)bw, (REAL)bh, UnitPixel, &ia);
                        g.Restore(ost);
                    }
                }
            }
        } else {
            DrawPopupTabContent(g, L, pal, F, set, live, g_tab);
        }
        g.ResetTransform();
        if (OverlayOpen()) DrawOverlayCard(g, L, pal, F);
    }

    Color srcFill = MixColor(pal.surface, pal.surfaceHover, g_anim.hover[HIT_SOURCE]);
    if (g_anim.press[HIT_SOURCE] > 0.01f) srcFill = MixColor(srcFill, pal.surfaceActive, g_anim.press[HIT_SOURCE]);
    FillRoundRect(g, L.sourcePill.X, L.sourcePill.Y, L.sourcePill.Width, L.sourcePill.Height, RCtrl(s), srcFill);
    StrokeRoundRect(g, L.sourcePill.X + 0.5f, L.sourcePill.Y + 0.5f, L.sourcePill.Width - 1.0f, L.sourcePill.Height - 1.0f,
                    RCtrl(s), MixColor(pal.hairline, pal.hairlineBright, g_anim.hover[HIT_SOURCE]), 1.0f);

    Color dot = paused ? pal.warn : (live.connected ? pal.ok : pal.danger);
    SolidBrush dotB(dot);
    g.FillEllipse(&dotB, L.sourcePill.X + 11 * s, L.sourcePill.Y + L.sourcePill.Height / 2.0f - 3.5f * s, 7 * s, 7 * s);
    std::wstring status = paused ? L"Tracking paused" : (live.connected ? (live.alias.empty() ? L"Tracking active" : live.alias) + (live.combined ? L" (est.)" : L"") : L"No active adapter");
    DrawTextIn(g, status, F.small, MixColor(pal.muted, pal.text, 0.4f + 0.6f * g_anim.hover[HIT_SOURCE]),
               L.sourcePill.X + 24 * s, L.sourcePill.Y, L.sourcePill.Width - 42 * s, L.sourcePill.Height, StringAlignmentNear, true);
    {
        REAL cx = L.sourcePill.GetRight() - 12 * s, cy = L.sourcePill.Y + L.sourcePill.Height / 2.0f;
        Pen chev(pal.faint, std::max(1.3f, 1.4f * s));
        chev.SetStartCap(LineCapRound); chev.SetEndCap(LineCapRound); chev.SetLineJoin(LineJoinRound);
        PointF pts[3] = {PointF(cx - 3 * s, cy - 1.5f * s), PointF(cx, cy + 1.8f * s), PointF(cx + 3 * s, cy - 1.5f * s)};
        g.DrawLines(&chev, pts, 3);
    }

    if (L.settingsOpen) {
        DrawSettingsSearch(g, L, pal, F, s);
        DrawFlatTextButton(g, L.setBackBtn, L"Done", true, pal.text, g_anim.hover[HIT_RESET], g_anim.press[HIT_RESET], pal, F.smallBold, s);
    } else {
        // "Reset today": plain danger-coloured text button. "Export CSV": 1px strong border.
        DrawFlatTextButton(g, L.exportBtn, L"Export CSV", true, pal.text, g_anim.hover[HIT_EXPORT], g_anim.press[HIT_EXPORT], pal, F.smallBold, s);
        DrawFlatTextButton(g, L.resetBtn, L"Reset today", false, pal.danger, g_anim.hover[HIT_RESET], g_anim.press[HIT_RESET], pal, F.smallBold, s);
    }

    if (g_anim.toastAlpha > 0.02f && !g_anim.toastText.empty()) {
        BYTE ta = (BYTE)ClampInt((int)lround(g_anim.toastAlpha * 255.0f), 0, 255);
        REAL tw = std::min(L.W - 2 * m, std::ceil(MeasureText(g, g_anim.toastText, F.smallBold).Width) + 42 * s), th = 32 * s;
        REAL tx = (L.W - tw) / 2.0f, ty = L.exportBtn.Y - th - 10 * s + (1.0f - g_anim.toastAlpha) * 10.0f * s;
        FillRoundRect(g, tx, ty, tw, th, th / 2.0f, WithAlpha(pal.surface2, ta));
        StrokeRoundRect(g, tx + 0.5f, ty + 0.5f, tw - 1.0f, th - 1.0f, th / 2.0f, WithAlpha(pal.hairlineBright, ta), 1.0f);
        SolidBrush tb(WithAlpha(g_anim.toastSuccess ? pal.ok : pal.danger, ta));
        g.FillEllipse(&tb, tx + 13 * s, ty + th / 2.0f - 3.5f * s, 7 * s, 7 * s);
        DrawTextIn(g, g_anim.toastText, F.smallBold, WithAlpha(pal.text, ta), tx + 27 * s, ty, tw - 38 * s, th, StringAlignmentNear, true);
    }
}

// Back buffer for the dashboard: one full-client-size memory DC/bitmap is kept while the
// dashboard is open (recreated when the client size changes) instead of a fresh bitmap on
// every paint. It is released when the dashboard hides, along with the cached app icons.
static HDC g_popupBufDC = nullptr;
static HBITMAP g_popupBufBmp = nullptr;
static int g_popupBufW = 0, g_popupBufH = 0;

static void FreePopupBackBuffer() {
    if (g_popupBufDC) { DeleteDC(g_popupBufDC); g_popupBufDC = nullptr; }
    if (g_popupBufBmp) { DeleteObject(g_popupBufBmp); g_popupBufBmp = nullptr; }
    g_popupBufW = g_popupBufH = 0;
}

static void PaintPopup(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);
    RECT rc{}; GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w > 0 && h > 0) {
        if (!g_popupBufDC || g_popupBufW != w || g_popupBufH != h) {
            FreePopupBackBuffer();
            HDC memDC = CreateCompatibleDC(hdc);
            HBITMAP bmp = memDC ? CreateCompatibleBitmap(hdc, w, h) : nullptr;
            if (memDC && bmp) {
                g_popupBufDC = memDC; g_popupBufBmp = bmp; g_popupBufW = w; g_popupBufH = h;
            } else {
                if (bmp) DeleteObject(bmp);
                if (memDC) DeleteDC(memDC);
            }
        }
        if (g_popupBufDC && g_popupBufBmp) {
            HGDIOBJ old = SelectObject(g_popupBufDC, g_popupBufBmp);
            Settings set = GetSettings();
            PopupLayout L = BuildPopupLayout(hwnd);
            Graphics g(g_popupBufDC);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetPixelOffsetMode(PixelOffsetModeHalf);
            g.SetTextRenderingHint(g_textQualityA.load() == 0 ? TextRenderingHintClearTypeGridFit : TextRenderingHintAntiAliasGridFit);
            DrawPopupContent(g, L, set, GetLiveInfo());
            DrawKbFocusRing(g, L, MakePalette(set));
            BitBlt(hdc, 0, 0, w, h, g_popupBufDC, 0, 0, SRCCOPY);
            SelectObject(g_popupBufDC, old);
        }
    }
    EndPaint(hwnd, &ps);
}

static void UpdatePopupAppearance(HWND hwnd) {
    Palette pal = MakePalette(GetSettings());
    BOOL dark = pal.light ? FALSE : TRUE;
    DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
    DWORD preference = 2;
    DwmSetWindowAttribute(hwnd, 33, &preference, sizeof(preference));
    COLORREF border = RGB((BYTE)((pal.dwmBorderRgb >> 16) & 0xFF), (BYTE)((pal.dwmBorderRgb >> 8) & 0xFF), (BYTE)(pal.dwmBorderRgb & 0xFF));
    DwmSetWindowAttribute(hwnd, 34, &border, sizeof(border));
}

// The dashboard has a WS_THICKFRAME sizing border whose visible edge (the drop-shadow
// margin) lies a few pixels outside GetWindowRect on Windows 10/11. Inflate the rect so
// a press on the border counts as being inside the popup and does not auto-dismiss it.
static void InflatePopupHitRect(HWND popup, RECT* r) {
    if (!popup || !r) return;
    if ((GetWindowLongPtrW(popup, GWL_STYLE) & WS_THICKFRAME) == 0) return;
    using MetricsForDpiFn = int(WINAPI*)(int, UINT);
    static MetricsForDpiFn metricsForDpi = nullptr;
    static bool lookedUp = false;
    if (!lookedUp) {
        lookedUp = true;
        if (HMODULE user32 = GetModuleHandleW(L"user32.dll"))
            metricsForDpi = (MetricsForDpiFn)(void*)GetProcAddress(user32, "GetSystemMetricsForDpi");
    }
    double scale = GetScaleForWindow(popup);
    UINT dpi = (UINT)lround(96.0 * (scale > 0.1 ? scale : 1.0));
    auto metric = [&](int idx) -> int { return metricsForDpi ? metricsForDpi(idx, dpi) : GetSystemMetrics(idx); };
    int bx = std::max(0, metric(SM_CXSIZEFRAME) + metric(SM_CXPADDEDBORDER));
    int by = std::max(0, metric(SM_CYSIZEFRAME) + metric(SM_CXPADDEDBORDER));
    r->left -= bx; r->right += bx; r->top -= by; r->bottom += by;
}

// Auto-dismiss decision for the click-outside timer. The dashboard must stay open while the
// user is dragging its resize border: resizing suppresses dismissal, and for a short grace
// period after the drag the popup is not dismissed either (the button is released right on
// the border, which can sit outside the inflated window rect on a fast diagonal drag).
static bool PopupAutoDismissNow(bool pinned, bool modal, bool resizing, bool buttonDown, bool cursorOnPopup,
                                ULONGLONG now, ULONGLONG resizeEndedAt) {
    if (pinned || modal || resizing) return false;
    if (resizeEndedAt != 0 && now < resizeEndedAt + kPopupResizeGraceMs) return false;
    return buttonDown && !cursorOnPopup;
}

static void HidePopupIfVisible() {
    HWND popup = g_hPopup.load();
    if (!popup) return;
    if (g_popupVisible || IsWindowVisible(popup)) {
        if (g_setEdit != kEditNone) CommitSettingsEdit(false);
        if (g_setDragRow >= 0) { g_setDragRow = -1; ApplyUiPrefs(GetUiPrefs(), true); }
        KillTimer(popup, IDT_POPUP_DISMISS);
        KillTimer(popup, IDT_POPUP_ANIM);
        g_anim.running = false;
        g_kbFocus = -1;
        ShowWindow(popup, SW_HIDE);
        g_popupVisible = false;
        g_popupResizing = false;
        g_showShortcuts = false;
        if (g_showWelcome) { g_showWelcome = false; Wh_SetIntValue(L"UI.FirstRun", 0); }
        g_popupHiddenAt = GetTickCount64();
        // Release the dashboard's large surfaces while it is closed.
        FreePopupBackBuffer();
        g_iconCache.Clear();
    }
}

// User-initiated close (close button, Esc, widget click, tray menu Hide): also clears the
// remembered pin. Internal hides (fullscreen, widget hidden) leave the pin state intact.
static void ClearPinned() {
    if (!g_pinned.exchange(false)) return;
    Wh_SetIntValue(L"Pinned", 0);
    if (HWND popup = g_hPopup.load()) InvalidateRect(popup, nullptr, FALSE);
}

static void ClosePopupByUser() {
    ClearPinned();
    HidePopupIfVisible();
}

// Converts a desired popup client rect into a window rect, accounting for the
// WS_THICKFRAME sizing border (per-monitor DPI aware when the API is available).
static bool AdjustPopupWindowRect(HWND hwnd, int clientW, int clientH, RECT* out) {
    if (!hwnd || !out) return false;
    RECT r{0, 0, clientW, clientH};
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE) & ~(WS_VISIBLE | WS_MAXIMIZE | WS_MINIMIZE);
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    using AdjustForDpiFn = BOOL(WINAPI*)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static AdjustForDpiFn adjustForDpi = nullptr;
    static bool lookedUp = false;
    if (!lookedUp) {
        lookedUp = true;
        if (HMODULE user32 = GetModuleHandleW(L"user32.dll"))
            adjustForDpi = (AdjustForDpiFn)(void*)GetProcAddress(user32, "AdjustWindowRectExForDpi");
    }
    BOOL ok = adjustForDpi ? adjustForDpi(&r, (DWORD)style, FALSE, (DWORD)ex, (UINT)lround(96.0 * GetScaleForWindow(hwnd)))
                           : AdjustWindowRectEx(&r, (DWORD)style, FALSE, (DWORD)ex);
    if (!ok) return false;
    *out = r;
    return true;
}

static void SavePopupClientSize(HWND hwnd) {
    RECT cr{};
    if (!hwnd || !GetClientRect(hwnd, &cr)) return;
    double scale = GetScaleForWindow(hwnd);
    int cw = cr.right - cr.left, ch = cr.bottom - cr.top;
    if (scale <= 0.1 || cw < 50 || ch < 50) return;
    int bw = ClampInt((int)lround(cw / scale), (int)kPopupMinW, 4000);
    int bh = ClampInt((int)lround(ch / scale), (int)kPopupMinH, 4000);
    if (bw == g_popupBaseW && bh == g_popupBaseH) return;
    g_popupBaseW = bw; g_popupBaseH = bh;
    Wh_SetIntValue(L"PopupW", bw);
    Wh_SetIntValue(L"PopupH", bh);
}

// Remembers where the user dragged the dashboard (window top-left, in 96-DPI units).
static void SavePopupPosition(HWND hwnd) {
    RECT wr{};
    if (!hwnd || !GetWindowRect(hwnd, &wr)) return;
    double scale = GetScaleForWindow(hwnd);
    if (scale <= 0.1) return;
    int bx = (int)lround(wr.left / scale), by = (int)lround(wr.top / scale);
    if (bx == g_popupPosX && by == g_popupPosY && g_popupHasPos) return;
    g_popupPosX = bx; g_popupPosY = by; g_popupHasPos = true;
    Wh_SetIntValue(L"PopupX", bx);
    Wh_SetIntValue(L"PopupY", by);
}

// Back to the default docked placement and default size. Called by the widget double-click,
// the context menu entry and the in-app reset: the saved position and size are forgotten and
// a dashboard that is open right now is re-opened at the default spot.
static void ResetPopupPlacement() {
    g_popupBaseW = 0; g_popupBaseH = 0;
    g_popupHasPos = false; g_popupPosX = 0; g_popupPosY = 0;
    Wh_SetIntValue(L"PopupX", 0);
    Wh_SetIntValue(L"PopupY", 0);
    Wh_SetIntValue(L"PopupW", 0);
    Wh_SetIntValue(L"PopupH", 0);
    HWND popup = g_hPopup.load();
    HWND widget = g_hWidget.load();
    if (popup && widget && g_popupVisible) {
        // Re-open right away so the reset is visible without closing the dashboard.
        g_popupVisible = false;
        g_popupHiddenAt = 0;
        TogglePopup(widget);
    }
}

// Set by a click on the pill's test-result flash so the dashboard opens straight on Speed.
static int g_openTabOverride = -1;

static void TogglePopup(HWND widget) {
    HWND popup = g_hPopup.load();
    if (!popup) return;
    if (g_popupVisible) { g_openTabOverride = -1; ClosePopupByUser(); return; }
    if (g_popupHiddenAt && GetTickCount64() - g_popupHiddenAt < 250) return;

    TaskbarInfo tb; bool haveTaskbar = GetTaskbarInfo(&tb);
    double scale = GetScaleForWindow(widget);
    HMONITOR monitor = MonitorFromWindow(widget, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    if (!monitor || !GetMonitorInfoW(monitor, &mi)) { mi.rcMonitor = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)}; mi.rcWork = mi.rcMonitor; }

    int maxW = std::max(320, (int)(mi.rcWork.right - mi.rcWork.left) - 16), maxH = std::max(320, (int)(mi.rcWork.bottom - mi.rcWork.top) - 16);
    double baseW = g_popupBaseW > 0 ? (double)g_popupBaseW : (double)kPopupBaseW;
    double baseH = g_popupBaseH > 0 ? (double)g_popupBaseH : (double)kPopupBaseH;
    int minW = std::min(maxW, (int)lround(kPopupMinW * scale)), minH = std::min(maxH, (int)lround(kPopupMinH * scale));
    int w = ClampInt((int)lround(baseW * scale), minW, maxW);
    int h = ClampInt((int)lround(baseH * scale), minH, maxH);
    RECT widgetRect{}; GetWindowRect(widget, &widgetRect);
#ifdef TNM_STANDALONE
    if (!widget || !IsWindowVisible(widget) || IsRectEmpty(&widgetRect)) {
        // Pill hidden (tray icon is the way in): dock the dashboard near the notification area.
        RECT tr = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        if (haveTaskbar) tr = tb.rect;
        widgetRect = {(int)lround(tr.right - 140 * scale), (int)lround(tr.bottom - 44 * scale),
                      (int)lround(tr.right - 60 * scale), (int)lround(tr.bottom - 12 * scale)};
        if (haveTaskbar) {
            if (tb.edge == TaskbarEdge::Top) { widgetRect.top = tr.top; widgetRect.bottom = (int)lround(tr.top + 32 * scale); }
            else if (tb.edge == TaskbarEdge::Left) { widgetRect.left = tr.left; widgetRect.right = (int)lround(tr.left + 32 * scale); }
            else if (tb.edge == TaskbarEdge::Right) { widgetRect.right = tr.right; widgetRect.left = (int)lround(tr.right - 32 * scale); }
        }
    }
#endif
    int gap = (int)lround(8 * scale), x = (widgetRect.left + widgetRect.right) / 2 - w / 2, y = widgetRect.top - h - gap;
    if (haveTaskbar) {
        if (tb.edge == TaskbarEdge::Top) y = tb.rect.bottom + gap;
        else if (tb.edge == TaskbarEdge::Left) { x = tb.rect.right + gap; y = widgetRect.top; }
        else if (tb.edge == TaskbarEdge::Right) { x = tb.rect.left - w - gap; y = widgetRect.top; }
        else y = tb.rect.top - h - gap;
    }
    // The popup is resizable (WS_THICKFRAME): convert the client size to a window rect.
    int winW = w, winH = h, offX = 0, offY = 0;
    RECT frame{};
    if (AdjustPopupWindowRect(popup, w, h, &frame)) {
        winW = frame.right - frame.left; winH = frame.bottom - frame.top; offX = frame.left; offY = frame.top;
    }
    // A position the user dragged the dashboard to is restored when it still touches this
    // monitor; otherwise (first open, after a reset, or the monitor is gone) it docks near
    // the widget as before.
    bool restored = false;
    if (g_popupHasPos) {
        int sx = (int)lround((double)g_popupPosX * scale), sy = (int)lround((double)g_popupPosY * scale);
        RECT cand{sx, sy, sx + winW, sy + winH}, inter{};
        if (IntersectRect(&inter, &cand, &mi.rcMonitor)) {
            x = ClampInt(sx, mi.rcMonitor.left, std::max(mi.rcMonitor.left, mi.rcMonitor.right - winW));
            y = ClampInt(sy, mi.rcMonitor.top, std::max(mi.rcMonitor.top, mi.rcMonitor.bottom - winH));
            restored = true;
        }
    }
    if (!restored) {
        x = ClampInt(x + offX, mi.rcMonitor.left, std::max(mi.rcMonitor.left, mi.rcMonitor.right - winW));
        y = ClampInt(y + offY, mi.rcMonitor.top, std::max(mi.rcMonitor.top, mi.rcMonitor.bottom - winH));
    }
    g_popupOpenX = x; g_popupOpenY = y;

    g_hoverBucket = -1; g_hoverRow = -1; g_pinnedBucket = -1; g_hoveredHit = HIT_NONE; g_pressedHit = HIT_NONE;
    g_kbFocus = -1;
    if (g_showSettings) { CommitSettingsEdit(false); g_showSettings = false; }
    g_setEdit = kEditNone; g_setEditBuf.clear(); g_setHoverRow = -1; g_setHoverPart = -1; g_setDragRow = -1;
    g_setSearch.clear();
    g_showShortcuts = false;
    g_showWelcome = Wh_GetIntValue(L"UI.FirstRun", 1) != 0;
    {
        UiPrefs up = GetUiPrefs();
        if (g_openTabOverride >= 0 && g_openTabOverride < kPopupTabCount) {
            g_tab = (PopupTab)g_openTabOverride;
            Wh_SetIntValue(L"LastTab", (int)g_tab);
        } else if (up.startTab >= 1 && up.startTab <= kPopupTabCount) {
            g_tab = (PopupTab)(up.startTab - 1);
            Wh_SetIntValue(L"LastTab", (int)g_tab);
        }
        g_openTabOverride = -1;
        if (up.updateIntervalMs != 0 && g_wakeEvent) SetEvent(g_wakeEvent);  // apply a new refresh rate right away
    }
    g_anim.hover.fill(0.0f); g_anim.press.fill(0.0f);
    ResetAllSprings();
    g_anim.hoverAlpha = 0.0f; g_anim.crosshairSeeded = false;
    g_anim.rowHoverAlpha = 0.0f; g_anim.rowHoverSeeded = false;
    g_anim.popupAlpha = 0.10f; g_anim.targetPopupAlpha = 1.0f;
    g_anim.openReveal = 0.0f; g_anim.chartReveal = 0.0f; g_anim.appChartReveal = 0.0f; ResetSpring(AC_APP_CHART_REVEAL);
    g_anim.tabPos = (float)(int)g_tab;
    g_anim.prevTab = g_tab; g_anim.tabDir = 0; g_anim.tabSlide = 1.0f;
    g_anim.settingsReveal = 1.0f; g_anim.scrollSettings = 0.0f; g_anim.targetScrollSettings = 0.0f;
    g_anim.todaySubPos = (float)g_todaySubView; g_anim.todayRangePos = (float)g_todayRange;
    g_anim.dailyRangePos = (float)DailyRangeIndex(g_dailyRange); g_anim.dailySubPos = (float)g_dailySubView;
    g_anim.monthlySubPos = (float)g_monthlySubView; g_anim.speedSubPos = (float)g_speedSubView;
    g_anim.scrollSpeedHist = 0.0f; g_anim.targetScrollSpeedHist = 0.0f;
    g_anim.appFilterPos = (float)(int)g_appFilter; g_anim.appTfPos = (float)(int)g_appTimeframe;
    g_anim.appLimitPos = (float)AppLimitIndex(g_appLimit); g_anim.appTrendPos = g_appTrendDays == 30 ? 1.0f : 0.0f;
    g_popupResizing = false;
    g_popupResizeEndAt = 0;

    UpdatePopupAppearance(popup);
    SetLayeredWindowAttributes(popup, 0, 26, LWA_ALPHA);
    SetWindowPos(popup, HWND_TOPMOST, x, y, winW, winH, SWP_SHOWWINDOW | SWP_NOACTIVATE);
    g_popupVisible = true;
    InvalidateRect(popup, nullptr, TRUE);
    SetForegroundWindow(popup);
    if (!g_pinned.load()) SetTimer(popup, IDT_POPUP_DISMISS, 150, nullptr);
    // A cap alert that fired while the dashboard was closed is shown now.
    if (int pendingAlert = g_capAlertEvent.exchange(0); pendingAlert > 0) ShowCapAlertToast(popup, pendingAlert, GetSettings());
    StartPopupAnim(popup);
}


// v1.3.0: overlays and the "What's using bandwidth?" shortcut.
static void SwitchPopupTab(HWND hwnd, PopupTab next);   // 32_popup_interaction.inc

static void OpenShortcutsOverlay() {
    HWND widget = g_hWidget.load();
    if (!widget) return;
    if (!g_popupVisible) TogglePopup(widget);
    g_showWelcome = false;
    g_showShortcuts = true;
    if (HWND popup = g_hPopup.load()) { StartPopupAnim(popup); InvalidateRect(popup, nullptr, FALSE); }
}

static void OpenWhatsUsingBandwidth() {
    HWND widget = g_hWidget.load();
    if (!widget) return;
    if (!g_popupVisible) {
        g_openTabOverride = (int)PopupTab::Apps;
        TogglePopup(widget);
    }
    g_showWelcome = false;
    g_showShortcuts = false;
    Wh_SetIntValue(L"UI.FirstRun", 0);
    g_appFilter = AppFilter::All;
    g_appTimeframe = AppTimeframe::Live;
    g_appSort = AppSort::Speed;
    g_appSortAsc = false;
    if (HWND popup = g_hPopup.load()) SwitchPopupTab(popup, PopupTab::Apps);
}