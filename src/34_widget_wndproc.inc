// ===========================================================================
// Widget Window Procedure
// ===========================================================================
static LRESULT CALLBACK WidgetWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_TIMER:
            if (wParam == IDT_WIDGET_TIMER) {
                UpdateFullscreenHideState(hwnd);
                RepositionWidget(hwnd);
                if (IsWindowVisible(hwnd) && WidgetIsAnimating()) SetTimer(hwnd, IDT_WIDGET_PULSE, 80, nullptr);
                else {
                    KillTimer(hwnd, IDT_WIDGET_PULSE);
                    if (IsWindowVisible(hwnd)) { RepositionWidget(hwnd); PaintWidget(hwnd); }
                }
                return 0;
            }
            if (wParam == IDT_WIDGET_LONGPRESS) {
                // Long-press on the pill (600 ms without moving off it) toggles pause tracking.
                KillTimer(hwnd, IDT_WIDGET_LONGPRESS);
                POINT pt{}; RECT wr{};
                if (g_widgetPressed && GetCursorPos(&pt) && GetWindowRect(hwnd, &wr) && PtInRect(&wr, pt)) {
                    g_widgetLongPressFired = true;
                    HideCustomTooltip();
                    TogglePausedTracking(hwnd);
                }
                return 0;
            }
            if (wParam == IDT_WIDGET_PULSE) {
                // Slow animation tick for the dynamic states: spinner, progress bar, traffic
                // pulse and the result flash. Stops itself as soon as none of them applies.
                if (!IsWindowVisible(hwnd)) { KillTimer(hwnd, IDT_WIDGET_PULSE); return 0; }
                if (!WidgetIsAnimating()) { KillTimer(hwnd, IDT_WIDGET_PULSE); PaintWidget(hwnd); return 0; }
                PaintWidget(hwnd);
                return 0;
            }
            if (wParam == IDT_WIDGET_ANIM) {
                ULONGLONG now = GetTickCount64();
                float dt = g_widgetAnimTick ? (now - g_widgetAnimTick) / 1000.0f : 0.016f;
                g_widgetAnimTick = now;
                bool m1 = StepExp(g_widgetHoverAnim, g_widgetHovered ? 1.0f : 0.0f, 22.0f, dt);
                bool m2 = StepExp(g_widgetPressAnim, g_widgetPressed ? 1.0f : 0.0f, 28.0f, dt);
                PaintWidget(hwnd);
                if (!m1 && !m2) KillTimer(hwnd, IDT_WIDGET_ANIM);
                return 0;
            }
            if (wParam == IDT_TOOLTIP_DELAY) {
                KillTimer(hwnd, IDT_TOOLTIP_DELAY);
                POINT pt{}; RECT wr{};
                if (GetCursorPos(&pt) && GetWindowRect(hwnd, &wr) && PtInRect(&wr, pt) && !g_popupVisible) ShowCustomTooltip(hwnd);
                return 0;
            }
            break;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: { PAINTSTRUCT ps; BeginPaint(hwnd, &ps); PaintWidget(hwnd); EndPaint(hwnd, &ps); return 0; }
        case WM_MOUSEMOVE:
            if (!g_widgetHovered) {
                g_widgetHovered = true;
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                g_widgetAnimTick = GetTickCount64();
                SetTimer(hwnd, IDT_WIDGET_ANIM, 16, nullptr);
                if (GetSettings().showTooltip && !g_popupVisible) SetTimer(hwnd, IDT_TOOLTIP_DELAY, 380, nullptr);
            }
            return 0;
        case WM_MOUSELEAVE:
            KillTimer(hwnd, IDT_WIDGET_LONGPRESS);
            g_widgetHovered = false; g_widgetPressed = false; g_widgetLongPressFired = false; g_widgetDblReset = false;
            HideCustomTooltip();
            g_widgetAnimTick = GetTickCount64(); SetTimer(hwnd, IDT_WIDGET_ANIM, 16, nullptr);
            return 0;
        case WM_LBUTTONDOWN:
            // The click action happens on release so a long-press can be told apart from a click.
            HideCustomTooltip(); g_widgetPressed = true; g_widgetLongPressFired = false; g_widgetDblReset = false;
            g_widgetAnimTick = GetTickCount64(); SetTimer(hwnd, IDT_WIDGET_ANIM, 16, nullptr);
            SetTimer(hwnd, IDT_WIDGET_LONGPRESS, 600, nullptr);
            return 0;
        case WM_LBUTTONDBLCLK:
            // Double-click on the pill: forget the dragged dashboard position and size and
            // snap back to the default docked spot (the dashboard stays open if it was open).
            KillTimer(hwnd, IDT_WIDGET_LONGPRESS);
            g_widgetLongPressFired = false;
            g_widgetDblReset = true;
            HideCustomTooltip();
            g_widgetPressed = true;
            g_widgetAnimTick = GetTickCount64(); SetTimer(hwnd, IDT_WIDGET_ANIM, 16, nullptr);
            ResetPopupPlacement();
            return 0;
        case WM_LBUTTONUP:
            if (g_widgetPressed) {
                KillTimer(hwnd, IDT_WIDGET_LONGPRESS);
                const bool longPress = g_widgetLongPressFired, dblReset = g_widgetDblReset;
                g_widgetLongPressFired = false; g_widgetDblReset = false;
                g_widgetPressed = false; g_widgetAnimTick = GetTickCount64(); SetTimer(hwnd, IDT_WIDGET_ANIM, 16, nullptr);
                if (!longPress && !dblReset) {
                    // A click on the speed-test / ping result flash opens the dashboard on Speed.
                    if (WidgetTestResultFlashActive()) g_openTabOverride = (int)PopupTab::Speed;
                    TogglePopup(hwnd);
                }
            }
            return 0;
        case WM_CAPTURECHANGED:
            KillTimer(hwnd, IDT_WIDGET_LONGPRESS);
            g_widgetLongPressFired = false; g_widgetDblReset = false;
            if (g_widgetPressed) { g_widgetPressed = false; g_widgetAnimTick = GetTickCount64(); SetTimer(hwnd, IDT_WIDGET_ANIM, 16, nullptr); }
            return 0;
        case WM_INPUT: {
            // Wheel over the pill (raw input, works even though the widget never takes focus).
            RAWINPUT ri{};
            UINT size = sizeof(ri);
            if (GetRawInputData((HRAWINPUT)lParam, RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) != (UINT)-1 &&
                ri.header.dwType == RIM_TYPEMOUSE && (ri.data.mouse.usButtonFlags & RI_MOUSE_WHEEL)) {
                const short delta = (short)ri.data.mouse.usButtonData;
                POINT pt{}; RECT wr{};
                if (delta != 0 && GetCursorPos(&pt) && GetWindowRect(hwnd, &wr) && PtInRect(&wr, pt)) {
                    HideCustomTooltip();
                    CycleWidgetKindDir(delta > 0 ? 1 : -1);
                }
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            const short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (delta != 0) { HideCustomTooltip(); CycleWidgetKindDir(delta > 0 ? 1 : -1); }
            return 0;
        }
        case WM_MBUTTONUP: HideCustomTooltip(); CycleWidgetKind(); return 0;
        case WM_RBUTTONUP: ShowContextMenu(hwnd); return 0;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
        case WM_DPICHANGED:
        case WM_DISPLAYCHANGE:
            PaintWidget(hwnd); RepositionWidget(hwnd);
            if (HWND tip = g_hTooltip.load(); tip && IsWindowVisible(tip)) PaintTooltip(tip);
            if (HWND popup = g_hPopup.load()) { UpdatePopupAppearance(popup); InvalidateRect(popup, nullptr, FALSE); }
            return 0;
        case APP_WM_REFRESH: if (IsWindowVisible(hwnd)) PaintWidget(hwnd); return 0;
        case APP_WM_REPOSITION: RepositionWidget(hwnd); return 0;
        case APP_WM_SETTINGS:
            if (!GetSettings().showTooltip) HideCustomTooltip();
            RepositionWidget(hwnd); PaintWidget(hwnd);
            if (HWND popup = g_hPopup.load()) { UpdatePopupAppearance(popup); InvalidateRect(popup, nullptr, FALSE); }
            return 0;
        case WM_DESTROY:
            g_hWidget.store(nullptr);
            g_embedded.store(false);
            g_widgetPaintKeyValid = false;
            g_widgetPaintKeyHwnd = nullptr;
            return 0;
        default:
            if (g_taskbarCreatedMsg && msg == g_taskbarCreatedMsg) { EnsureWidgetWindow(); return 0; }
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

