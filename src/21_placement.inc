// ===========================================================================
// Widget placement
// ===========================================================================
// The kind with the same content but the other row layout, used as the fallback when the pill
// does not fit beside the tray in its chosen arrangement.
static WidgetKind KindAltLayout(WidgetKind k) {
    switch (k) {
        case WidgetKind::ValuesGraph: return WidgetKind::TwoLinesGraph;
        case WidgetKind::ValuesOnly: return WidgetKind::TwoLines;
        case WidgetKind::TwoLinesGraph: return WidgetKind::ValuesGraph;
        case WidgetKind::TwoLines: return WidgetKind::ValuesOnly;
        case WidgetKind::GraphOnly: return WidgetKind::GraphOnly;
        case WidgetKind::TopApp: return WidgetKind::TopApp;
    }
    return k;
}

static bool ComputeWidgetPosition(HWND hwnd, int* outX, int* outY, int* outW, int* outH, WidgetKind* outKind) {
    TaskbarInfo tb;
    if (!GetTaskbarInfo(&tb) || !tb.visible) return false;
    Settings s = GetSettings();
    double scale = GetScaleForWindow(tb.taskbar);
    const RECT& tbr = tb.rect, &tr = tb.trayRect;
    const bool horizontal = tb.edge == TaskbarEdge::Bottom || tb.edge == TaskbarEdge::Top;
    const int gap = (int)lround(s.gap * scale), ox = (int)lround(s.offsetX * scale) + g_dragOffsetX,
              oy = (int)lround(s.offsetY * scale) + g_dragOffsetY;
    int allowedLeft = (int)tbr.left + (int)lround(2 * scale);
    if (tb.rebar && tb.rebarRect.right > tb.rebarRect.left) allowedLeft = std::max(allowedLeft, (int)tb.rebarRect.right + (int)lround(4 * scale));
    if (tb.start && tb.startRect.right > tb.startRect.left && tb.startRect.right < tr.left) allowedLeft = std::max(allowedLeft, (int)tb.startRect.right + (int)lround(4 * scale));
    int allowedTop = tbr.top + (int)lround(2 * scale);

    auto tryPlace = [&](WidgetKind kind, bool before, int* x, int* y, int* w, int* h) -> bool {
        WidgetView v = BuildWidgetView(s, kind, scale);
        int ww = v.width, hh = v.height;
        if (horizontal) {
            int cy = tbr.top + ((tbr.bottom - tbr.top) - hh) / 2 + oy;
            if (before) {
                int maxRight = tr.left - (int)lround(1 * scale);
                if (maxRight - ww < allowedLeft) return false;
                *x = ClampInt(tr.left - gap - ww + ox, allowedLeft, maxRight - ww);
            } else {
                int minLeft = tr.right + (int)lround(1 * scale), maxRight = tbr.right - (int)lround(2 * scale);
                if (minLeft + ww > maxRight) return false;
                *x = ClampInt(tr.right + gap + ox, minLeft, maxRight - ww);
            }
            *y = cy;
        } else {
            int cx = tbr.left + ((tbr.right - tbr.left) - ww) / 2 + ox;
            if (before) {
                int maxBottom = tr.top - (int)lround(1 * scale);
                if (maxBottom - hh < allowedTop) return false;
                *y = ClampInt(tr.top - gap - hh + oy, allowedTop, maxBottom - hh);
            } else {
                int minTop = tr.bottom + (int)lround(1 * scale), maxBottom = tbr.bottom - (int)lround(2 * scale);
                if (minTop + hh > maxBottom) return false;
                *y = ClampInt(tr.bottom + gap + oy, minTop, maxBottom - hh);
            }
            *x = cx;
        }
        *w = ww; *h = hh;
        return true;
    };

    // The chosen kind first, then its other-layout twin as the fallback when there is not
    // enough room beside the tray (for example when the pill widens in a status state).
    const WidgetKind alt = KindAltLayout(s.kind);
    const WidgetKind order[2] = {s.kind, alt};
    const int orderCount = alt == s.kind ? 1 : 2;
    bool beforeFirst = s.position != PositionMode::AfterTray;
    for (int pass = 0; pass < 2; pass++) {
        bool before = pass == 0 ? beforeFirst : !beforeFirst;
        if (pass == 1 && beforeFirst == before) break;
        for (int i = 0; i < orderCount; i++) {
            if (tryPlace(order[i], before, outX, outY, outW, outH)) { *outKind = order[i]; return true; }
        }
    }
    return false;
}

static void TogglePopup(HWND widget);
static void HidePopupIfVisible();
static void ClosePopupByUser();
static void ResetPopupPlacement();

#ifndef DWMWA_CLOAKED
#define DWMWA_CLOAKED 14
#endif

static bool WidgetIsBehindTaskbar(HWND hwnd) {
    RECT wr{};
    if (!GetWindowRect(hwnd, &wr)) return false;
    for (HWND w = GetWindow(hwnd, GW_HWNDPREV); w; w = GetWindow(w, GW_HWNDPREV)) {
        if (!IsWindowVisible(w) || IsIconic(w)) continue;
        BOOL cloaked = FALSE;
        if (SUCCEEDED(DwmGetWindowAttribute(w, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) continue;
        RECT r{}, inter{};
        if (!GetWindowRect(w, &r) || !IntersectRect(&inter, &wr, &r)) continue;
        wchar_t cls[64] = {};
        GetClassNameW(w, cls, ARRAYSIZE(cls));
        return !wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd");
    }
    return false;
}

// Taskbar embedding: the widget is reparented as a real WS_CHILD of Shell_TrayWnd. Living
// inside the taskbar's own window hierarchy means it can never be covered by the taskbar,
// the tray flyout, the Start menu or other topmost overlays, and there is no startup window
// where it sits behind the taskbar until a z-order fix arrives. Layered child windows are
// supported since Windows 8, so the GDI+ UpdateLayeredWindow paint path keeps working. If
// reparenting fails the widget stays a topmost overlay (the previous behavior) and embedding
// is retried later.
static bool IsWidgetEmbedded(HWND hwnd, HWND taskbar) {
    return hwnd && taskbar && IsWindow(hwnd) && IsWindow(taskbar) &&
           GetParent(hwnd) == taskbar && (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CHILD) != 0;
}

static bool EmbedWidgetInTaskbar(HWND hwnd, HWND taskbar) {
    if (!hwnd || !taskbar || !IsWindow(hwnd) || !IsWindow(taskbar)) return false;
    if (IsWidgetEmbedded(hwnd, taskbar)) { g_embedded.store(true); return true; }
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    LONG_PTR childStyle = (style & ~WS_POPUP) | WS_CHILD;
    LONG_PTR childEx = (ex & ~WS_EX_TOPMOST) | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    SetWindowLongPtrW(hwnd, GWL_STYLE, childStyle);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, childEx);
    SetParent(hwnd, taskbar);
    if (GetParent(hwnd) == taskbar) {
        g_embedded.store(true);
        return true;
    }
    // Reparenting failed: restore the topmost overlay exactly as it was.
    SetParent(hwnd, nullptr);
    SetWindowLongPtrW(hwnd, GWL_STYLE, (style & ~WS_CHILD) | WS_POPUP);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE);
    g_embedded.store(false);
    return false;
}

static void DetachWidgetFromTaskbar(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    SetParent(hwnd, nullptr);
    SetWindowLongPtrW(hwnd, GWL_STYLE, (style & ~WS_CHILD) | WS_POPUP);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, ex | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE);
    g_embedded.store(false);
}

static ULONGLONG g_lastEmbedAttempt = 0;

// Brings the widget's parent in line with the current taskbar. Returns true when embedded.
static bool EnsureWidgetEmbedded(HWND hwnd, HWND taskbar) {
    if (!hwnd || !taskbar) return false;
    if (IsWidgetEmbedded(hwnd, taskbar)) { g_embedded.store(true); return true; }
    HWND parent = GetParent(hwnd);
    if (parent && parent != taskbar) DetachWidgetFromTaskbar(hwnd);
    ULONGLONG now = GetTickCount64();
    if (parent == taskbar || g_lastEmbedAttempt == 0 || now - g_lastEmbedAttempt >= 2000) {
        g_lastEmbedAttempt = now;
        return EmbedWidgetInTaskbar(hwnd, taskbar);
    }
    return false;
}

static void RepositionWidget(HWND hwnd) {
    Settings s = GetSettings();
    bool shouldHide = g_hiddenByUser.load() || !s.startEnabled || g_fullscreenHidden;
    int x = 0, y = 0, w = 0, h = 0;
    WidgetKind eff = s.kind;
    if (shouldHide || !ComputeWidgetPosition(hwnd, &x, &y, &w, &h, &eff)) {
        HideCustomTooltip();
        if (IsWindowVisible(hwnd)) ShowWindow(hwnd, SW_HIDE);
        // A pill hidden on purpose (or missing its taskbar) must not close a dashboard that was
        // opened from the tray icon: only a fullscreen app pushes the dashboard away.
        if (g_fullscreenHidden) HidePopupIfVisible();
#ifdef TNM_STANDALONE
        TNM_TraySetVisible(true);  // pill can't show: the tray icon is the way in
#endif
        return;
    }

    bool wasEmbedded = g_embedded.load();
    TaskbarInfo tb;
    bool embedded = false;
    if (GetTaskbarInfo(&tb) && tb.taskbar) embedded = EnsureWidgetEmbedded(hwnd, tb.taskbar);

    int prevKind = g_effectiveKind.exchange((int)eff);
    RECT current{}; GetWindowRect(hwnd, &current);
    bool moved = wasEmbedded != embedded || current.left != x || current.top != y ||
                 (current.right - current.left) != w || (current.bottom - current.top) != h;
    if (embedded) {
        HWND parent = GetParent(hwnd);
        POINT cp{x, y};
        ScreenToClient(parent, &cp);
        if (moved) SetWindowPos(hwnd, HWND_TOP, cp.x, cp.y, w, h, SWP_NOACTIVATE);
        else if (IsWindowVisible(hwnd) && GetWindow(hwnd, GW_HWNDPREV))
            SetWindowPos(hwnd, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    } else {
        if (moved) SetWindowPos(hwnd, HWND_TOPMOST, x, y, w, h, SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        else if (IsWindowVisible(hwnd) && WidgetIsBehindTaskbar(hwnd))
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
    if (moved || prevKind != (int)eff || !IsWindowVisible(hwnd)) PaintWidget(hwnd);
    if (!IsWindowVisible(hwnd)) ShowWindow(hwnd, SW_SHOWNOACTIVATE);
#ifdef TNM_STANDALONE
    TNM_TraySetVisible(false);  // the pill is on the taskbar; the tray icon is only the fallback
#endif
}

static void EnsureWidgetWheelInput(HWND hwnd);

static HWND CreateWidgetWindow() {
    HINSTANCE instance = g_appInstance ? g_appInstance : GetModuleHandleW(nullptr);
    HWND widget = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                                  kWidgetClass, L"Tray Network Meter", WS_POPUP, 0, 0, 220, 30, nullptr, nullptr, instance, nullptr);
    if (!widget) return nullptr;
    g_hWidget.store(widget);
    g_effectiveKind.store((int)GetSettings().kind);
    EnsureWidgetWheelInput(widget);
    SetTimer(widget, IDT_WIDGET_TIMER, 500, nullptr);
    TaskbarInfo tb;
    if (GetTaskbarInfo(&tb) && tb.taskbar) {
        g_lastEmbedAttempt = GetTickCount64();
        EmbedWidgetInTaskbar(widget, tb.taskbar);
    }
    RepositionWidget(widget);
    return widget;
}

// Raw mouse input for the pill: a wheel over the pill cycles the layout even though the
// widget never takes focus (RIDEV_INPUTSINK), so WM_MOUSEWHEEL alone would never arrive.
static void EnsureWidgetWheelInput(HWND hwnd) {
    RAWINPUTDEVICE rid{};
    rid.usUsagePage = 0x01;
    rid.usUsage = 0x02;  // mouse
    rid.dwFlags = RIDEV_INPUTSINK;
    rid.hwndTarget = hwnd;
    RegisterRawInputDevices(&rid, 1, sizeof(rid));
}

// Watchdog: recreates the widget if it was destroyed (for example as a child of the taskbar
// when Explorer restarted) and re-attaches/falls back to the overlay if the taskbar changed.
static void EnsureWidgetWindow() {
    if (!g_appInstance) return;
    HWND widget = g_hWidget.load();
    if (widget && IsWindow(widget)) {
        TaskbarInfo tb;
        if (GetTaskbarInfo(&tb) && tb.taskbar && GetParent(widget) != tb.taskbar) {
            EnsureWidgetEmbedded(widget, tb.taskbar);
            RepositionWidget(widget);
        }
        return;
    }
    CreateWidgetWindow();
}



