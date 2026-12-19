// ===========================================================================
// Taskbar geometry & fullscreen hiding
// ===========================================================================
#ifndef MF_RADIOCHECK
#define MF_RADIOCHECK 0x00000400U
#endif

enum class TaskbarEdge { Bottom = 0, Top = 1, Left = 2, Right = 3 };
struct TaskbarInfo {
    HWND taskbar = nullptr, tray = nullptr, start = nullptr, rebar = nullptr;
    RECT rect{}, trayRect{}, startRect{}, rebarRect{};
    bool visible = false;
    TaskbarEdge edge = TaskbarEdge::Bottom;
};

static bool GetTaskbarInfo(TaskbarInfo* out) {
    HWND taskbar = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (!taskbar || !IsWindow(taskbar)) return false;
    RECT rect{};
    if (!GetWindowRect(taskbar, &rect) || rect.right <= rect.left || rect.bottom <= rect.top) return false;

    *out = TaskbarInfo{};
    out->taskbar = taskbar; out->rect = rect; out->visible = IsWindowVisible(taskbar) != FALSE;
    HMONITOR monitor = MonitorFromWindow(taskbar, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    if (monitor && GetMonitorInfoW(monitor, &mi)) {
        if ((rect.right - rect.left) >= (rect.bottom - rect.top)) {
            out->edge = (rect.top - mi.rcMonitor.top) <= (mi.rcMonitor.bottom - rect.bottom) ? TaskbarEdge::Top : TaskbarEdge::Bottom;
        } else {
            out->edge = (rect.left - mi.rcMonitor.left) <= (mi.rcMonitor.right - rect.right) ? TaskbarEdge::Left : TaskbarEdge::Right;
        }
    }
    auto childRect = [&](HWND child, RECT* r) -> bool {
        return child && IsWindowVisible(child) && GetWindowRect(child, r) && r->right > r->left && r->bottom > r->top;
    };
    out->tray = FindWindowExW(taskbar, nullptr, L"TrayNotifyWnd", nullptr);
    if (!childRect(out->tray, &out->trayRect)) {
        bool horizontal = out->edge == TaskbarEdge::Bottom || out->edge == TaskbarEdge::Top;
        if (horizontal) {
            int w = ClampInt((int)((rect.right - rect.left) * 0.18), 160, 420);
            out->trayRect = {rect.right - w, rect.top, rect.right, rect.bottom};
        } else {
            int h = ClampInt((int)((rect.bottom - rect.top) * 0.18), 120, 320);
            out->trayRect = {rect.left, rect.bottom - h, rect.right, rect.bottom};
        }
        out->tray = nullptr;
    }
    out->start = FindWindowExW(taskbar, nullptr, L"Start", nullptr);
    if (!childRect(out->start, &out->startRect)) out->start = nullptr;
    out->rebar = FindWindowExW(taskbar, nullptr, L"ReBarWindow32", nullptr);
    if (!childRect(out->rebar, &out->rebarRect)) out->rebar = nullptr;
    return true;
}

static bool IsForegroundWindowFullscreen() {
    HWND fg = GetForegroundWindow();
    if (!fg || fg == g_hWidget.load() || fg == g_hPopup.load() || fg == g_hTooltip.load()) return false;
    wchar_t className[64] = {};
    GetClassNameW(fg, className, ARRAYSIZE(className));
    if (!wcscmp(className, L"WorkerW") || !wcscmp(className, L"Progman") || !wcscmp(className, L"Shell_TrayWnd") ||
        !wcscmp(className, L"Windows.UI.Core.CoreWindow") || !wcscmp(className, L"XamlExplorerHostIslandWindow")) return false;
    RECT window{};
    if (!GetWindowRect(fg, &window)) return false;
    HMONITOR monitor = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    if (!monitor || !GetMonitorInfoW(monitor, &info)) return false;
    return window.left <= info.rcMonitor.left && window.top <= info.rcMonitor.top &&
           window.right >= info.rcMonitor.right && window.bottom >= info.rcMonitor.bottom;
}

static bool ShouldHideForFullscreen() {
    if (!GetSettings().hideFullscreen) return false;
    QUERY_USER_NOTIFICATION_STATE state;
    if (SUCCEEDED(SHQueryUserNotificationState(&state)) &&
        (state == QUNS_BUSY || state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE)) return true;
    return IsForegroundWindowFullscreen();
}

static int g_fsStrikes = 0;
static bool g_fullscreenHidden = false;

static void UpdateFullscreenHideState(HWND hwnd) {
    if (!GetSettings().hideFullscreen) {
        g_fsStrikes = 0;
        if (g_fullscreenHidden) { g_fullscreenHidden = false; PostMessage(hwnd, APP_WM_REPOSITION, 0, 0); }
        return;
    }
    if (ShouldHideForFullscreen()) {
        if (g_fullscreenHidden) g_fsStrikes = 2;
        else if (++g_fsStrikes >= 2) { g_fullscreenHidden = true; PostMessage(hwnd, APP_WM_REPOSITION, 0, 0); }
    } else if (g_fullscreenHidden && --g_fsStrikes <= 0) {
        g_fullscreenHidden = false; PostMessage(hwnd, APP_WM_REPOSITION, 0, 0);
    } else if (!g_fullscreenHidden) g_fsStrikes = 0;
}

