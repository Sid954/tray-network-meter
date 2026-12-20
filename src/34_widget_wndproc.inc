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
                // Auto-dim: when the pref is on and nothing has moved on the pill for a while,
                // fade to a quieter alpha until the pointer comes back or traffic resumes.
                {
                    const int dimSec = g_autoDimSecA.load();
                    bool dimTarget = false;
                    if (dimSec > 0 && IsWindowVisible(hwnd) && !g_widgetHovered && !g_widgetPressed && !g_widgetDragging &&
                        !g_popupVisible && !WidgetIsAnimating()) {
                        const ULONGLONG lastAct = std::max<ULONGLONG>((ULONGLONG)g_widgetLastTrafficTick.load(), g_widgetLastHoverTick);
                        if (lastAct > 0 && GetTickCount64() - lastAct >= (ULONGLONG)dimSec * 1000ULL) dimTarget = true;
                    }
                    if (dimTarget != g_widgetDimTarget) {
                        g_widgetDimTarget = dimTarget;
                        g_widgetAnimTick = GetTickCount64();
                        SetTimer(hwnd, IDT_WIDGET_ANIM, 16, nullptr);
                    }
                }
                return 0;
            }
            if (wParam == IDT_WIDGET_CLICKWAIT) {
                // The click arrived while the dashboard was open: close it now that no second
                // click came. A double-click cancels this timer and resets the layout instead.
                KillTimer(hwnd, IDT_WIDGET_CLICKWAIT);
                if (g_popupVisible) TogglePopup(hwnd);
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
                bool m3 = StepExp(g_widgetDimAnim, g_widgetDimTarget ? 1.0f : 0.0f, 8.0f, dt);
                PaintWidget(hwnd);
                if (!m1 && !m2 && !m3) KillTimer(hwnd, IDT_WIDGET_ANIM);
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
        case WM_MOUSEMOVE: {
            g_widgetLastHoverTick = GetTickCount64();
            if (!g_widgetHovered) {
                g_widgetHovered = true;
                g_widgetDimTarget = false;
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                g_widgetAnimTick = GetTickCount64();
                SetTimer(hwnd, IDT_WIDGET_ANIM, 16, nullptr);
                if (GetSettings().showTooltip && !g_popupVisible) SetTimer(hwnd, IDT_TOOLTIP_DELAY, 380, nullptr);
            }
            // Drag-to-place: holding the button and moving the pointer slides the pill along the
            // taskbar. A small threshold keeps ordinary clicks and long-presses intact.
            if (g_widgetPressed && !g_widgetDragging && !g_widgetLongPressFired && !g_widgetDblReset) {
                POINT pt{};
                if (GetCursorPos(&pt)) {
                    const int dx = pt.x - g_dragStartPx, dy = pt.y - g_dragStartPy;
                    if (abs(dx) > 5 || abs(dy) > 5) {
                        g_widgetDragging = true;
                        KillTimer(hwnd, IDT_WIDGET_LONGPRESS);
                        HideCustomTooltip();
                        SetCapture(hwnd);
                    }
                }
            }
            if (g_widgetDragging) {
                POINT pt{};
                if (GetCursorPos(&pt)) {
                    g_dragOffsetX = pt.x - g_dragStartPx;
                    g_dragOffsetY = pt.y - g_dragStartPy;
                    RepositionWidget(hwnd);
                }
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            g_widgetHovered = false;
            if (!g_widgetDragging) {
                KillTimer(hwnd, IDT_WIDGET_LONGPRESS);
                g_widgetPressed = false; g_widgetLongPressFired = false; g_widgetDblReset = false;
            }
            HideCustomTooltip();
            g_widgetLastHoverTick = GetTickCount64();
            g_widgetAnimTick = GetTickCount64(); SetTimer(hwnd, IDT_WIDGET_ANIM, 16, nullptr);
            return 0;
        case WM_LBUTTONDOWN: {
            // The click action happens on release so a long-press (pause) and a drag (move the
            // pill) can be told apart from a click.
            HideCustomTooltip(); g_widgetPressed = true; g_widgetLongPressFired = false; g_widgetDblReset = false;
            g_widgetDragging = false; g_dragOffsetX = 0; g_dragOffsetY = 0;
            POINT cp{}; GetCursorPos(&cp);
            g_dragStartPx = cp.x; g_dragStartPy = cp.y;
            const Settings cs = GetSettings();
            g_dragBaseOffX = cs.offsetX; g_dragBaseOffY = cs.offsetY;
            // A click also wakes the pill from its dimmed state.
            g_widgetLastHoverTick = GetTickCount64();
            g_widgetAnimTick = GetTickCount64(); SetTimer(hwnd, IDT_WIDGET_ANIM, 16, nullptr);
            SetTimer(hwnd, IDT_WIDGET_LONGPRESS, 600, nullptr);
            return 0;
        }
        case WM_LBUTTONDBLCLK: {
            // Double-click on the pill: restore the default layout (pill offset, dashboard
            // position and size) and keep the dashboard open with a confirmation toast. The
            // first click of the double-click may already have closed the dashboard, so reopen
            // it rather than leaving it hidden.
            KillTimer(hwnd, IDT_WIDGET_LONGPRESS);
            KillTimer(hwnd, IDT_WIDGET_CLICKWAIT);
            g_widgetLongPressFired = false;
            g_widgetDblReset = true;
            g_widgetDragging = false; g_dragOffsetX = 0; g_dragOffsetY = 0;
            HideCustomTooltip();
            g_widgetPressed = true;
            g_widgetAnimTick = GetTickCount64(); SetTimer(hwnd, IDT_WIDGET_ANIM, 16, nullptr);
            Wh_SetIntValue(L"LiveOffsetX", Wh_GetIntSetting(L"Placement.OffsetX"));
            Wh_SetIntValue(L"LiveOffsetY", Wh_GetIntSetting(L"Placement.OffsetY"));
            ResetPopupPlacement();
            g_popupHiddenAt = 0;  // bypass the click debounce: the first click of the double-click closed it
            if (!g_popupVisible) TogglePopup(hwnd);
            WhTool_ModSettingsChanged();
            if (g_popupVisible) {
                if (HWND popup = g_hPopup.load()) TriggerToast(popup, L"Default layout restored", true, 2.4f);
            }
            return 0;
        }
        case WM_LBUTTONUP:
            if (g_widgetPressed) {
                KillTimer(hwnd, IDT_WIDGET_LONGPRESS);
                const bool longPress = g_widgetLongPressFired, dblReset = g_widgetDblReset, dragged = g_widgetDragging;
                g_widgetLongPressFired = false; g_widgetDblReset = false; g_widgetDragging = false;
                g_widgetPressed = false; g_widgetAnimTick = GetTickCount64(); SetTimer(hwnd, IDT_WIDGET_ANIM, 16, nullptr);
                if (dragged) {
                    // Capture the drag delta before ReleaseCapture(): WM_CAPTURECHANGED resets the
                    // drag state, which used to zero the offset and snap the pill straight back.
                    const double sc = GetScaleForWindow(hwnd) > 0.0 ? GetScaleForWindow(hwnd) : 1.0;
                    const int ox = ClampInt(g_dragBaseOffX + (int)lround((double)g_dragOffsetX / sc), -2000, 2000);
                    const int oy = ClampInt(g_dragBaseOffY + (int)lround((double)g_dragOffsetY / sc), -200, 200);
                    g_dragOffsetX = 0; g_dragOffsetY = 0;
                    if (GetCapture() == hwnd) ReleaseCapture();
                    Wh_SetIntValue(L"LiveOffsetX", ox);
                    Wh_SetIntValue(L"LiveOffsetY", oy);
                    WhTool_ModSettingsChanged();
                    RepositionWidget(hwnd);
                } else if (!longPress && !dblReset) {
                    // A click on the speed-test / ping result flash opens the dashboard on Speed.
                    if (WidgetTestResultFlashActive()) g_openTabOverride = (int)PopupTab::Speed;
                    if (g_popupVisible) {
                        // Closing waits out the double-click interval; WM_LBUTTONDBLCLK cancels
                        // the pending close and restores the default layout instead.
                        SetTimer(hwnd, IDT_WIDGET_CLICKWAIT, GetDoubleClickTime(), nullptr);
                    } else {
                        TogglePopup(hwnd);
                    }
                }
            }
            return 0;
        case WM_CAPTURECHANGED:
            KillTimer(hwnd, IDT_WIDGET_LONGPRESS);
            KillTimer(hwnd, IDT_WIDGET_CLICKWAIT);
            g_widgetLongPressFired = false; g_widgetDblReset = false;
            if (g_widgetDragging || g_dragOffsetX || g_dragOffsetY) {
                g_widgetDragging = false; g_dragOffsetX = 0; g_dragOffsetY = 0;
                RepositionWidget(hwnd);
            }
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
            if (g_autoDimSecA.load() <= 0 && g_widgetDimTarget) {
                g_widgetDimTarget = false;
                g_widgetAnimTick = GetTickCount64();
                SetTimer(hwnd, IDT_WIDGET_ANIM, 16, nullptr);
            }
            RepositionWidget(hwnd); PaintWidget(hwnd);
            if (HWND popup = g_hPopup.load()) { UpdatePopupAppearance(popup); InvalidateRect(popup, nullptr, FALSE); }
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, IDT_WIDGET_CLICKWAIT);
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

