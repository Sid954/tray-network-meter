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

// ---- v1.3.0 overlay redesign: stroke icons, keycap chips and word-wrapped copy ----
enum OverlayIcon { OI_PULSE, OI_CHART, OI_APPS, OI_GAUGE, OI_DRAG, OI_KEYS };

static void DrawOverlayIcon(Graphics& g, OverlayIcon kind, REAL cx, REAL cy, REAL sz, const Color& color, REAL sw) {
    Pen pen(color, std::max<REAL>(1.0f, sw));
    pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound); pen.SetLineJoin(LineJoinRound);
    const REAL r = sz * 0.5f;
    switch (kind) {
        case OI_PULSE: {
            PointF p[6] = {PointF(cx - r, cy), PointF(cx - r * 0.45f, cy), PointF(cx - r * 0.15f, cy - r * 0.62f),
                           PointF(cx + r * 0.18f, cy + r * 0.62f), PointF(cx + r * 0.5f, cy), PointF(cx + r, cy)};
            g.DrawLines(&pen, p, 6);
            break;
        }
        case OI_CHART: {
            g.DrawLine(&pen, cx - r, cy - r, cx - r, cy + r);
            g.DrawLine(&pen, cx - r, cy + r, cx + r, cy + r);
            const REAL xs[3] = {cx - r * 0.42f, cx + r * 0.08f, cx + r * 0.58f};
            const REAL hs[3] = {r * 0.72f, r * 1.35f, r * 0.95f};
            for (int i = 0; i < 3; i++) g.DrawLine(&pen, xs[i], cy + r, xs[i], cy + r - hs[i]);
            break;
        }
        case OI_APPS: {
            for (int i = 0; i < 3; i++) {
                const REAL yy = cy - r * 0.62f + i * r * 0.62f;
                g.DrawLine(&pen, cx - r * 0.85f, yy, cx - r * 0.58f, yy);
                g.DrawLine(&pen, cx - r * 0.3f, yy, cx + r * 0.85f, yy);
            }
            break;
        }
        case OI_GAUGE: {
            g.DrawArc(&pen, cx - r, cy - r, r * 2, r * 2, 180.0f, 180.0f);
            g.DrawLine(&pen, cx, cy, cx + r * 0.52f, cy - r * 0.58f);
            SolidBrush dot(color);
            g.FillEllipse(&dot, cx - sw * 0.7f, cy - sw * 0.7f, sw * 1.4f, sw * 1.4f);
            break;
        }
        case OI_DRAG: {
            g.DrawLine(&pen, cx - r, cy, cx + r, cy);
            g.DrawLine(&pen, cx, cy - r, cx, cy + r);
            g.DrawLine(&pen, cx - r, cy, cx - r * 0.62f, cy - r * 0.34f);
            g.DrawLine(&pen, cx - r, cy, cx - r * 0.62f, cy + r * 0.34f);
            g.DrawLine(&pen, cx + r, cy, cx + r * 0.62f, cy - r * 0.34f);
            g.DrawLine(&pen, cx + r, cy, cx + r * 0.62f, cy + r * 0.34f);
            g.DrawLine(&pen, cx, cy - r, cx - r * 0.34f, cy - r * 0.62f);
            g.DrawLine(&pen, cx, cy - r, cx + r * 0.34f, cy - r * 0.62f);
            g.DrawLine(&pen, cx, cy + r, cx - r * 0.34f, cy + r * 0.62f);
            g.DrawLine(&pen, cx, cy + r, cx + r * 0.34f, cy + r * 0.62f);
            break;
        }
        case OI_KEYS: {
            const REAL kw = r * 1.9f, kh = r * 1.35f;
            GraphicsPath path;
            AddRoundRect(path, cx - kw * 0.5f, cy - kh * 0.5f, kw, kh, r * 0.32f);
            g.DrawPath(&pen, &path);
            g.DrawLine(&pen, cx - kw * 0.26f, cy + kh * 0.18f, cx + kw * 0.26f, cy + kh * 0.18f);
            const REAL kx[3] = {cx - kw * 0.26f, cx - kw * 0.06f, cx + kw * 0.14f};
            for (int i = 0; i < 3; i++) g.DrawLine(&pen, kx[i], cy - kh * 0.16f, kx[i] + kw * 0.1f, cy - kh * 0.16f);
            break;
        }
    }
}

// Splits `text` into wrapped lines that each fit `w` pixels.
static std::vector<std::wstring> WrapTextLines(Graphics& g, const std::wstring& text, const Font& font, REAL w) {
    std::vector<std::wstring> words;
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && text[i] == L' ') i++;
        size_t j = i;
        while (j < text.size() && text[j] != L' ') j++;
        if (j > i) words.push_back(text.substr(i, j - i));
        i = j;
    }
    std::vector<std::wstring> lines;
    std::wstring cur;
    for (size_t k = 0; k < words.size(); k++) {
        const std::wstring cand = cur.empty() ? words[k] : cur + L" " + words[k];
        if (cur.empty() || MeasureText(g, cand, font).Width <= w) cur = cand;
        else { lines.push_back(cur); cur = words[k]; }
    }
    if (!cur.empty()) lines.push_back(cur);
    return lines;
}

// Word-wraps `text` into at most maxLines lines; the last line ellipsizes when it overflows.
static REAL DrawWrappedText(Graphics& g, const std::wstring& text, const Font& font, const Color& color,
                            REAL x, REAL y, REAL w, REAL lineH, int maxLines) {
    if (text.empty() || w <= 4.0f || maxLines <= 0) return y;
    const std::vector<std::wstring> lines = WrapTextLines(g, text, font, w);
    const bool trunc = (int)lines.size() > maxLines;
    const int n = std::min<int>((int)lines.size(), maxLines);
    for (int k = 0; k < n; k++) {
        DrawTextIn(g, lines[k], font, color, x, y, w, lineH, StringAlignmentNear, trunc && k == n - 1);
        y += lineH;
    }
    return y;
}

// Full-window page: replaces the whole dashboard (header, tabs and footer) while the welcome
// card or the shortcut sheet is open. Any click or Esc dismisses it.
static void DrawOverlayCard(Graphics& g, const PopupLayout& L, const Palette& pal, const PopupFonts& F) {
    const REAL s = L.s, W = L.W, H = L.H;
    SolidBrush bg(pal.ground);
    g.FillRectangle(&bg, RectF(0, 0, W, H));
    GraphicsState clip = g.Save();
    g.SetClip(RectF(0, 0, W, H));
    const REAL x = L.m, w = std::max<REAL>(40 * s, W - 2 * x);
    const bool welcome = g_showWelcome;

    // Header: brand mark + eyebrow, big title, wrapped subtitle and a close button top-right.
    REAL y = 22 * s;
    const REAL markSz = 18 * s;
    DrawBrandMark(g, x, y + (20 * s - markSz) * 0.5f, markSz, pal);
    DrawTextIn(g, welcome ? L"GETTING STARTED" : L"REFERENCE", F.section, pal.accent, x + markSz + 8 * s, y,
               std::max<REAL>(20 * s, w - markSz - 52 * s), 20 * s, StringAlignmentNear, true);
    const RectF closeBtn = L.closeBtn;
    DrawFlatIconBtn(g, closeBtn, g_anim.hover[HIT_CLOSE], g_anim.press[HIT_CLOSE], false, pal, s);
    DrawCloseIcon(g, closeBtn.X + closeBtn.Width / 2.0f, closeBtn.Y + closeBtn.Height / 2.0f, 12 * s,
                  MixColor(pal.muted, pal.text, g_anim.hover[HIT_CLOSE]), std::max<REAL>(1.5f, 1.5f * s));
    y += 26 * s;
    Font titleF = MakeResizedFont(g, F.bodyBold, 23.0f * s * TextScaleNow());
    DrawFittedText(g, welcome ? L"Welcome to Tray Network Meter" : L"Keyboard shortcuts & gestures", titleF, pal.text, x, y,
                   w, 32 * s, StringAlignmentNear, 0.0f, 0.66f);
    y += 35 * s;
    y = DrawWrappedText(g, welcome
            ? L"Live network speed in your taskbar, with a dashboard for usage history, data caps and speed tests."
            : L"Shortcuts work while the dashboard is open; pill gestures work from anywhere on the taskbar.",
        F.small, pal.muted, x, y, w, 16 * s, 2);
    y += 13 * s;
    FillRoundRect(g, 0, y, W, 1.0f, 0.0f, pal.hairline);
    const REAL bodyTop = y + 18 * s;

    // Footer: hint on the left, confirmation button on the right.
    const REAL btnW = 88 * s, btnH = 30 * s;
    const RectF gotIt(W - L.m - btnW, H - L.m - btnH, btnW, btnH);
    DrawFlatTextButton(g, gotIt, welcome ? L"Got it" : L"Close", true, pal.text, g_anim.hover[HIT_RESET],
                       g_anim.press[HIT_RESET], pal, F.smallBold, s);
    DrawTextIn(g, L"Click anywhere or press Esc to close", F.small, pal.faint, x,
               gotIt.Y + (btnH - 20 * s) * 0.5f, std::max<REAL>(20 * s, w - btnW - 12 * s), 20 * s,
               StringAlignmentNear, true);
    const REAL bodyBot = gotIt.Y - 12 * s;
    const REAL bodyH = std::max<REAL>(0, bodyBot - bodyTop);

    if (welcome) {
        struct Feat { OverlayIcon icon; const wchar_t* title; const wchar_t* desc; };
        static const Feat kFeats[] = {
            {OI_PULSE, L"Live pill", L"Download and upload speed beside the tray. Click to open this dashboard."},
            {OI_CHART, L"Today", L"Throughput for 60 seconds, 60 minutes or 24 hours, plus top apps and hourly use."},
            {OI_APPS, L"Apps & history", L"Which apps use your connection, daily history, monthly totals and caps."},
            {OI_GAUGE, L"Speed test", L"Download, upload, ping, jitter and loaded latency against public testers."},
            {OI_DRAG, L"Move it", L"Drag the pill along the taskbar; double-click to reset the layout. Scroll to change views."},
            {OI_KEYS, L"Shortcuts", L"Right-click for source, theme and restore internet. Press F1 for all keys."},
        };
        const int cols = 2, rows = 3;
        const REAL ts = std::max<REAL>(1.0f, TextScaleNow());
        const REAL gap = 10 * s;
        const REAL cardW = (w - gap * (cols - 1)) / cols;
        const REAL cardH = ClampFloat((bodyH - gap * (rows - 1)) / rows, 56.0f * s, 150.0f * s * ts);
        const REAL gridH = cardH * rows + gap * (rows - 1);
        const REAL gy = bodyTop + std::max<REAL>(0, (bodyH - gridH) * 0.5f);
        Font featTitle = MakeResizedFont(g, F.bodyBold, 13.5f * s * TextScaleNow());
        for (int i = 0; i < 6; i++) {
            const int c = i % cols, r = i / cols;
            const RectF card(x + c * (cardW + gap), gy + r * (cardH + gap), cardW, cardH);
            DrawBentoCard(g, card, pal, s);
            const REAL pad = 13 * s, iconSz = 16 * s, titleH = 18.0f * s * ts, lineH = 15.0f * s * ts;
            const REAL txX = card.X + pad + iconSz + 10 * s;
            const REAL txW = std::max<REAL>(20 * s, card.Width - (pad + iconSz + 10 * s) - pad);
            const std::vector<std::wstring> lines = WrapTextLines(g, kFeats[i].desc, F.small, txW);
            const int fit = std::max(1, (int)std::floor((card.Height - 2 * pad - titleH) / lineH));
            const int show = std::min<int>((int)lines.size(), std::min(3, fit));
            const REAL blockH = titleH + show * lineH;
            const REAL by = card.Y + std::max<REAL>(pad, (card.Height - blockH) * 0.5f);
            DrawOverlayIcon(g, kFeats[i].icon, card.X + pad + iconSz * 0.5f, by + titleH * 0.5f, iconSz, pal.accent,
                            std::max<REAL>(1.3f, 1.4f * s));
            DrawFittedText(g, kFeats[i].title, featTitle, pal.text, txX, by - 1 * s, txW, titleH,
                           StringAlignmentNear, 0.0f, 0.85f);
            const bool trunc = (int)lines.size() > show;
            for (int k = 0; k < show; k++) {
                DrawTextIn(g, lines[k], F.small, MixColor(pal.muted, pal.text, 0.35f), txX, by + titleH + k * lineH, txW,
                           lineH, StringAlignmentNear, trunc && k == show - 1);
            }
        }
    } else {
        struct KeyRow { const wchar_t* key; const wchar_t* desc; const wchar_t* shortDesc; };
        static const KeyRow kKeys[] = {
            {L"Ctrl+Alt+N", L"Open or close the dashboard", L"Toggle dashboard"},
            {L"Ctrl+Alt+P", L"Pause or resume tracking", L"Pause / resume"},
            {L"Ctrl+Alt+S", L"Run a speed test", L"Run speed test"},
            {L"1 \u2013 5", L"Switch tab", L"Switch tab"},
            {L"\u2190 / \u2192", L"Previous or next tab", L"Prev / next tab"},
            {L"F1", L"This shortcut sheet", L"Shortcut sheet"},
            {L"Esc", L"Close the dashboard or sheet", L"Close dashboard"},
            {L"Tab", L"Move focus (Shift+Tab goes back)", L"Move focus"},
            {L"Enter / Space", L"Activate the focused control", L"Activate control"},
            {L"Left / Right", L"Adjust a slider or choice", L"Adjust a value"},
            {L"F3 / Ctrl+F", L"Search settings", L"Search settings"},
        };
        static const KeyRow kPill[] = {
            {L"Click", L"Open or close the dashboard", L"Toggle dashboard"},
            {L"Drag", L"Move the pill along the taskbar", L"Move the pill"},
            {L"Long-press", L"Pause or resume tracking", L"Pause / resume"},
            {L"Double-click", L"Reset pill and dashboard layout", L"Reset layout"},
            {L"Wheel", L"Switch the pill view", L"Switch view"},
            {L"Middle-click", L"Cycle the pill view", L"Cycle view"},
            {L"Right-click", L"Views, pause, source, theme", L"Open pill menu"},
            {L"Hover", L"Show details and Wi-Fi info", L"Details & Wi-Fi"},
        };
        const REAL gap = 14 * s;
        const REAL cardW = (w - gap) / 2, cardH = std::max<REAL>(60 * s, bodyH);
        auto drawPanel = [&](REAL px, const wchar_t* label, const KeyRow* rows, int n) {
            const RectF card(px, bodyTop, cardW, cardH);
            DrawBentoCard(g, card, pal, s);
            const REAL pad = 16 * s;
            DrawTextIn(g, label, F.section, pal.muted, card.X + pad, card.Y + pad - 2 * s, card.Width - 2 * pad, 14 * s,
                       StringAlignmentNear, true);
            const REAL rowsTop = card.Y + pad + 20 * s;
            const REAL rowsH = card.GetBottom() - pad - rowsTop;
            const REAL innerW = card.Width - 2 * pad;
            const REAL chipW = std::min<REAL>(96.0f * s, innerW * 0.44f);
            const REAL step = ClampFloat(rowsH / (REAL)std::max(1, n), 16.0f * s, 34.0f * s);
            const REAL rowsY = rowsTop + std::max<REAL>(0, (rowsH - step * n) * 0.5f);
            const REAL chipH = std::min<REAL>(22.0f * s, step - 3.0f * s);
            const REAL descW = std::max<REAL>(10 * s, innerW - chipW - 10 * s);
            const bool longDesc = descW >= 190.0f * s;
            for (int i = 0; i < n; i++) {
                const REAL ry = rowsY + i * step, cy = ry + step * 0.5f;
                const RectF chip(card.X + pad, cy - chipH * 0.5f, chipW, chipH);
                FillRoundRect(g, chip.X, chip.Y, chip.Width, chip.Height, 5.0f * s, pal.surface2);
                StrokeRoundRect(g, chip.X + 0.5f, chip.Y + 0.5f, chip.Width - 1.0f, chip.Height - 1.0f, 5.0f * s,
                                pal.hairline, 1.0f);
                DrawFittedText(g, rows[i].key, F.monoSmall, pal.text, chip.X, chip.Y, chip.Width, chip.Height,
                               StringAlignmentCenter, 6.0f * s, 0.66f);
                DrawTextIn(g, longDesc ? rows[i].desc : rows[i].shortDesc, F.small, MixColor(pal.muted, pal.text, 0.38f),
                           card.X + pad + chipW + 10 * s, ry, descW, step, StringAlignmentNear, true);
            }
        };
        drawPanel(x, L"KEYBOARD", kKeys, (int)(sizeof(kKeys) / sizeof(kKeys[0])));
        drawPanel(x + cardW + gap, L"PILL & MOUSE", kPill, (int)(sizeof(kPill) / sizeof(kPill[0])));
    }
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
    // The welcome card / shortcut sheet is a full-window page drawn over the whole dashboard.
    if (OverlayOpen()) DrawOverlayCard(g, L, pal, F);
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

// Computes where the dashboard window should sit and how big it should be: the user's dragged
// position when it still touches this monitor, otherwise docked near the pill (or near the
// notification area when the pill is hidden). Sets *outX/Y to the window top-left.
static void ComputePopupPlacement(HWND popup, HWND widget, int* outX, int* outY, int* outW, int* outH) {
    TaskbarInfo tb; bool haveTaskbar = GetTaskbarInfo(&tb);
    double scale = GetScaleForWindow(widget);
    if (scale <= 0.1) scale = 1.0;
    HMONITOR monitor = widget ? MonitorFromWindow(widget, MONITOR_DEFAULTTONEAREST) : nullptr;
    MONITORINFO mi{sizeof(mi)};
    if (!monitor || !GetMonitorInfoW(monitor, &mi)) { mi.rcMonitor = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)}; mi.rcWork = mi.rcMonitor; }

    int maxW = std::max(320, (int)(mi.rcWork.right - mi.rcWork.left) - 16), maxH = std::max(320, (int)(mi.rcWork.bottom - mi.rcWork.top) - 16);
    double baseW = g_popupBaseW > 0 ? (double)g_popupBaseW : (double)kPopupBaseW;
    double baseH = g_popupBaseH > 0 ? (double)g_popupBaseH : (double)kPopupBaseH;
    int minW = std::min(maxW, (int)lround(kPopupMinW * scale)), minH = std::min(maxH, (int)lround(kPopupMinH * scale));
    int w = ClampInt((int)lround(baseW * scale), minW, maxW);
    int h = ClampInt((int)lround(baseH * scale), minH, maxH);
    RECT widgetRect{};
    if (widget) GetWindowRect(widget, &widgetRect);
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
    if (popup && AdjustPopupWindowRect(popup, w, h, &frame)) {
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
    *outX = x; *outY = y; *outW = winW; *outH = winH;
}

// Back to the default docked placement and default size. Called by the widget double-click,
// the context menu entry and the in-app reset: the saved position and size are forgotten and
// an open dashboard is moved to the default spot in place (no close/reopen flicker).
static void ResetPopupPlacement() {
    g_popupBaseW = 0; g_popupBaseH = 0;
    g_popupHasPos = false; g_popupPosX = 0; g_popupPosY = 0;
    Wh_SetIntValue(L"PopupX", 0);
    Wh_SetIntValue(L"PopupY", 0);
    Wh_SetIntValue(L"PopupW", 0);
    Wh_SetIntValue(L"PopupH", 0);
    HWND popup = g_hPopup.load();
    HWND widget = g_hWidget.load();
    if (popup && g_popupVisible) {
        int x = 0, y = 0, w = 0, h = 0;
        ComputePopupPlacement(popup, widget, &x, &y, &w, &h);
        SetWindowPos(popup, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE);
        InvalidateRect(popup, nullptr, TRUE);
    }
}

// Set by a click on the pill's test-result flash so the dashboard opens straight on Speed.
static int g_openTabOverride = -1;

static void TogglePopup(HWND widget) {
    HWND popup = g_hPopup.load();
    if (!popup) return;
    if (g_popupVisible) { g_openTabOverride = -1; ClosePopupByUser(); return; }
    if (g_popupHiddenAt && GetTickCount64() - g_popupHiddenAt < 250) return;

    int x = 0, y = 0, winW = 0, winH = 0;
    ComputePopupPlacement(popup, widget, &x, &y, &winW, &winH);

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