// ===========================================================================
// Tray Network Meter - standalone app host
// ===========================================================================
// One translation unit: the standalone shim (Windhawk mod API emulation + settings.dat),
// the amalgamated mod source compiled with TNM_STANDALONE, and the host (wWinMain, tray
// icon fallback, single-instance hand-off, autostart, history import, crash dumps).
//
// Build: build_standalone.ps1 (same clang toolchain as the mod; see that script).
// ===========================================================================
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef TNM_STANDALONE
#define TNM_STANDALONE 1
#endif
#ifndef WH_MOD_ID
#define WH_MOD_ID L"local@tray-network-meter"
#endif
#ifndef WH_MOD_VERSION
#define WH_MOD_VERSION L"1.3.2"
#endif

#include "tnm_shim.h"
#include "../tray-network-meter.wh.cpp"

#include <dbghelp.h>

// ---------------------------------------------------------------------------
// Host constants and state
// ---------------------------------------------------------------------------
#define WM_TNM_TRAY (WM_APP + 0x1A0)
#define WM_TNM_TRAY_SYNC (WM_APP + 0x1A1)
#define WM_TNM_SHOW (WM_APP + 0x1A2)
#define WM_TNM_OPEN_SETTINGS (WM_APP + 0x1A3)

static const wchar_t* kSingleMutexName = L"Local\\TrayNetworkMeter-single";
static const wchar_t* kShowEventName = L"Local\\TrayNetworkMeter-show";
static const wchar_t* kHostWindowClass = L"TrayNetworkMeterHost";
static const UINT kTrayIconId = 1;
static const int kTrayCmdOpen = 4001;
static const int kTrayCmdPause = 4002;
static const int kTrayCmdPill = 4003;
static const int kTrayCmdSettings = 4004;
static const int kTrayCmdExit = 4005;
static const int kTrayCmdWhatsUsing = 4006;
static const int kTrayCmdRestoreNet = 4007;
static const int kTrayCmdShortcuts = 4008;

static std::atomic<HWND> g_hostHwnd{nullptr};
static std::atomic<bool> g_trayWantVisible{false};
static bool g_trayAdded = false;
static HICON g_trayIcon = nullptr;
static HINSTANCE g_instance = nullptr;
static UINT g_hostTaskbarMsg = 0;
static HANDLE g_mainExitEvent = nullptr;
static HANDLE g_handleExitEvent = nullptr;
static HANDLE g_handleShowEvent = nullptr;
static HANDLE g_singleMutex = nullptr;
static std::wstring g_importArg;
static std::wstring g_launcherArg;
static bool g_logEnabled = false;

// ---------------------------------------------------------------------------
// Autostart (HKCU Run, current user, no admin)
// ---------------------------------------------------------------------------
static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kRunValue = L"TrayNetworkMeter";

bool TNM_AutostartEnabled() {
    DWORD type = 0, bytes = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, &type, nullptr, &bytes) != ERROR_SUCCESS) return false;
    return bytes > 2;
}

void TNM_SetAutostart(bool enable) {
    HKEY h = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &h) != ERROR_SUCCESS) return;
    if (enable) {
        wchar_t exe[MAX_PATH * 2] = {};
        DWORD len = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
        if (len > 0 && len < ARRAYSIZE(exe)) {
            std::wstring quoted = L"\"" + std::wstring(exe, len) + L"\"";
            RegSetValueExW(h, kRunValue, 0, REG_SZ, (const BYTE*)quoted.c_str(), (DWORD)((quoted.size() + 1) * sizeof(wchar_t)));
        }
    } else {
        RegDeleteValueW(h, kRunValue);
    }
    RegCloseKey(h);
}

// ---------------------------------------------------------------------------
// Tray icon fallback (shown when the pill can't show; the way in and out)
// ---------------------------------------------------------------------------
static void TrayApplyVisibility() {
    HWND host = g_hostHwnd.load();
    if (!host) return;
    const bool want = g_trayWantVisible.load();
    if (want && !g_trayAdded) {
        if (!g_trayIcon) g_trayIcon = (HICON)LoadImageW(g_instance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
        if (!g_trayIcon) g_trayIcon = LoadIconW(nullptr, IDI_APPLICATION);
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = host;
        nid.uID = kTrayIconId;
        nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        nid.uCallbackMessage = WM_TNM_TRAY;
        nid.hIcon = g_trayIcon;
        wcscpy_s(nid.szTip, L"Tray Network Meter - click for dashboard, double-click to restore the pill");
        if (Shell_NotifyIconW(NIM_ADD, &nid)) g_trayAdded = true;
    } else if (!want && g_trayAdded) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = host;
        nid.uID = kTrayIconId;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        g_trayAdded = false;
    }
}

void TNM_TraySetVisible(bool visible) {
    const bool prev = g_trayWantVisible.exchange(visible);
    if (prev == visible) return;
    // May be called from the UI thread (widget placement) or a worker; marshal to the host window.
    if (HWND host = g_hostHwnd.load()) PostMessageW(host, WM_TNM_TRAY_SYNC, 0, 0);
}

static void TrayShowMenu(HWND host) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, kTrayCmdOpen, L"Open dashboard");
    AppendMenuW(menu, MF_STRING, kTrayCmdPause, g_paused.load() ? L"Resume tracking" : L"Pause tracking");
    AppendMenuW(menu, MF_STRING, kTrayCmdPill, g_hiddenByUser.load() ? L"Show pill" : L"Hide pill");
    AppendMenuW(menu, MF_STRING, kTrayCmdSettings, L"Settings\u2026");
    AppendMenuW(menu, MF_STRING, kTrayCmdWhatsUsing, L"What's using bandwidth?");
    if (!ListBlockedAdapters().empty()) AppendMenuW(menu, MF_STRING, kTrayCmdRestoreNet, L"Restore internet connection");
    AppendMenuW(menu, MF_STRING, kTrayCmdShortcuts, L"Keyboard shortcuts\tF1");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayCmdExit, L"Exit");
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(host);
    const int cmd = (int)TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, host, nullptr);
    PostMessageW(host, WM_NULL, 0, 0);
    DestroyMenu(menu);
    switch (cmd) {
        case kTrayCmdOpen: TNM_OpenDashboard(false); break;
        case kTrayCmdPause: TNM_SafeTogglePause(); break;
        case kTrayCmdPill: TNM_ShowPill(g_hiddenByUser.load()); break;
        case kTrayCmdSettings: TNM_OpenDashboard(true); break;
        case kTrayCmdWhatsUsing: OpenWhatsUsingBandwidth(); break;
        case kTrayCmdRestoreNet: RestoreBlockedAdaptersAsync(g_hPopup.load()); break;
        case kTrayCmdShortcuts: OpenShortcutsOverlay(); break;
        case kTrayCmdExit: TNM_RequestExit(); break;
        default: break;
    }
}

static LRESULT CALLBACK HostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_hostTaskbarMsg && msg == g_hostTaskbarMsg) {
        // Explorer restarted: re-add the tray icon if it was showing.
        if (g_trayAdded) {
            g_trayAdded = false;
            TrayApplyVisibility();
        }
        return 0;
    }
    switch (msg) {
        case WM_TNM_TRAY:
            if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU) {
                TrayShowMenu(hwnd);
            } else if (LOWORD(lParam) == WM_LBUTTONDBLCLK) {
                // Double-click on the tray icon restores the pill and shows the dashboard.
                TNM_ShowPill(true);
                TNM_OpenDashboard(false);
                if (g_popupVisible) {
                    if (HWND popup = g_hPopup.load()) TriggerToast(popup, L"Pill restored to the taskbar", true, 2.4f);
                }
            } else if (LOWORD(lParam) == WM_LBUTTONUP) {
                // Single click opens (or brings back) the dashboard.
                TNM_OpenDashboard(false);
            }
            return 0;
        case WM_TNM_TRAY_SYNC:
            TrayApplyVisibility();
            return 0;
        case WM_TNM_SHOW:
            TNM_OpenDashboard(false);
            return 0;
        case WM_ENDSESSION:
            if (wParam) {
                // Windows is signing out or shutting down: flush everything right now.
                g_history.Checkpoint(true);
                g_appStore.Checkpoint(true);
                tnm::FlushStore();
                TNM_RequestExit();
            }
            return 0;
        case WM_QUERYENDSESSION:
            return TRUE;
        case WM_CLOSE:
            TNM_RequestExit();
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void TNM_HostAttach(HINSTANCE instance) {
    g_instance = instance;
    if (!g_hostTaskbarMsg) g_hostTaskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW wc{};
    wc.lpfnWndProc = HostWndProc;
    wc.hInstance = instance;
    wc.lpszClassName = kHostWindowClass;
    RegisterClassW(&wc);
    HWND host = CreateWindowExW(0, kHostWindowClass, L"Tray Network Meter host", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, instance, nullptr);
    g_hostHwnd.store(host);
    TrayApplyVisibility();
}

void TNM_HostDetach() {
    if (g_trayAdded) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = g_hostHwnd.load();
        nid.uID = kTrayIconId;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        g_trayAdded = false;
    }
    HWND host = g_hostHwnd.exchange(nullptr);
    if (host) DestroyWindow(host);
    if (g_trayIcon) {
        DestroyIcon(g_trayIcon);
        g_trayIcon = nullptr;
    }
}

// ---------------------------------------------------------------------------
// Coexistence: is the Windhawk mod (or another instance) already showing a pill?
// ---------------------------------------------------------------------------
// The pill embeds itself as a WS_CHILD of the taskbar, so a top-level FindWindow on the
// widget class alone misses it; look under the taskbar windows and for the mod's tooltip
// and popup windows (owned by explorer.exe) as well. Any window owned by another process
// counts - the single-instance mutex has already ruled out a second standalone app.
static HWND FindOtherPillWindow() {
    const DWORD me = GetCurrentProcessId();
    auto other = [me](HWND w) -> bool {
        if (!w) return false;
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        return pid && pid != me;
    };
    if (HWND w = FindWindowW(kWidgetClass, nullptr); other(w)) return w;
    const wchar_t* tbClasses[2] = {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"};
    for (int i = 0; i < 2; i++) {
        for (HWND tb = nullptr; (tb = FindWindowExW(nullptr, tb, tbClasses[i], nullptr)) != nullptr;) {
            if (HWND w = FindWindowExW(tb, nullptr, kWidgetClass, nullptr); other(w)) return w;
        }
    }
    const wchar_t* modClasses[2] = {kTooltipClass, kPopupClass};
    for (int i = 0; i < 2; i++) {
        if (HWND w = FindWindowW(modClasses[i], nullptr); other(w)) return w;
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// Dashboard / settings / exit requests
// ---------------------------------------------------------------------------
void TNM_OpenDashboard(bool settings) {
    HWND popup = g_hPopup.load();
    if (!popup) return;
    g_popupHiddenAt = 0;  // a tray click must not be swallowed by the click debounce
    if (!g_popupVisible) TogglePopup(g_hWidget.load());
    if (settings) {
        if (!g_showSettings) OpenSettingsPage(popup);
    } else if (g_showSettings) {
        CloseSettingsPage(popup);
    }
    if (g_popupVisible) SetForegroundWindow(popup);
}

void TNM_RequestExit() {
    if (g_mainExitEvent) SetEvent(g_mainExitEvent);
}

void TNM_UiThreadExiting() {
    if (g_mainExitEvent) SetEvent(g_mainExitEvent);
}

void TNM_SafeTogglePause() {
    TogglePausedTracking(nullptr);
}

// ---------------------------------------------------------------------------
// In-app updater apply step (host side)
// ---------------------------------------------------------------------------
std::wstring TNM_LauncherArg() { return g_launcherArg; }

static bool RunDetached(const std::wstring& exe, const std::wstring& args, const std::wstring& workDir) {
    std::wstring cmd = L"\"" + exe + L"\"";
    if (!args.empty()) cmd += L" " + args;
    std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, 0, nullptr, workDir.empty() ? nullptr : workDir.c_str(), &si, &pi))
        return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool TNM_UpdateApply(const std::wstring& updateFile) {
    if (updateFile.empty()) return false;
    const DWORD attr = GetFileAttributesW(updateFile.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY)) return false;
    const size_t slash = updateFile.find_last_of(L"\\/");
    const std::wstring workDir = slash == std::wstring::npos ? std::wstring() : updateFile.substr(0, slash);

    if (tnm::PortableMode()) {
        // Portable: replace the launcher that started this copy (when its path is known and
        // writable), then run a launcher with "--update <this folder>". It asks this copy to
        // exit, swaps the program files in place, keeps .\data and starts the new copy.
        std::wstring launcher = updateFile;
        const std::wstring orig = g_launcherArg;
        if (!orig.empty() && CompareStringOrdinal(orig.c_str(), -1, updateFile.c_str(), -1, TRUE) != CSTR_EQUAL) {
            const DWORD oa = GetFileAttributesW(orig.c_str());
            if (oa != INVALID_FILE_ATTRIBUTES && !(oa & FILE_ATTRIBUTE_DIRECTORY) && CopyFileW(updateFile.c_str(), orig.c_str(), FALSE))
                launcher = orig;
        }
        const std::wstring runDir = launcher == updateFile ? workDir : std::wstring();
        if (!RunDetached(launcher, L"--update \"" + tnm::ExeDir() + L"\"", runDir)) return false;
        TNM_RequestExit();
        return true;
    }

    // Installed: the new Setup has the same AppId (per-user upgrade in place, data untouched).
    // /RELAUNCH=1 makes the installer's [Run] entry start the new version after a silent install.
    if (!RunDetached(updateFile, L"/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /RELAUNCH=1", workDir)) return false;
    TNM_RequestExit();
    return true;
}

// ---------------------------------------------------------------------------
// Explicit Windhawk history import (read-only from the Windhawk folder)
// ---------------------------------------------------------------------------
std::wstring TNM_ImportFolderArg() { return g_importArg; }

void TNM_RequestImport(const std::wstring& folder) {
    std::lock_guard<std::mutex> lock(tnm::ImportMx());
    tnm::ImportFolder() = folder;
    tnm::ImportPending().store(true);
}

static int CALLBACK BrowseInitCallback(HWND hwnd, UINT msg, LPARAM, LPARAM data) {
    if (msg == BFFM_INITIALIZED && data) SendMessageW(hwnd, BFFM_SETSELECTIONW, TRUE, data);
    return 0;
}

std::wstring TNM_PickFolder(HWND owner, const std::wstring& start) {
    std::wstring startCopy = start;
    BROWSEINFOW bi{};
    bi.hwndOwner = owner;
    bi.lpszTitle = L"Choose the Windhawk Tray Network Meter data folder (contains history.dat)";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE | BIF_EDITBOX;
    bi.lpfn = BrowseInitCallback;
    bi.lParam = (LPARAM)startCopy.c_str();
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return L"";
    wchar_t path[MAX_PATH] = {};
    const BOOL ok = SHGetPathFromIDListW(pidl, path);
    CoTaskMemFree(pidl);
    return ok ? std::wstring(path) : std::wstring();
}

void TNM_RunImportRequest() {
    std::wstring folder;
    {
        std::lock_guard<std::mutex> lock(tnm::ImportMx());
        folder = tnm::ImportFolder();
        tnm::ImportFolder().clear();
    }
    if (folder.empty()) return;
    const tnm::ImportResult r = tnm::ImportHistoryCore(folder, tnm::StorageDir());
    HWND popup = g_hPopup.load();
    if (r.copied > 0) {
        if (r.historyCopied) g_history.ReloadFromDisk();
        if (r.appsCopied) g_appStore.ReloadFromDisk();
        std::wstring msg = L"Imported Windhawk history";
        if (!r.note.empty()) msg += L" (" + r.note + L")";
        Wh_Log(L"History import from %ls: copied=%d history=%d apps=%d note=%ls", folder.c_str(), r.copied, (int)r.historyCopied, (int)r.appsCopied, r.note.c_str());
        if (popup) PostToast(popup, msg, true);
        if (HWND w = g_hWidget.load()) PostMessageW(w, APP_WM_REFRESH, 0, 0);
        if (popup) PostMessageW(popup, APP_WM_REFRESH, 0, 0);
    } else {
        Wh_Log(L"History import from %ls failed: %ls", folder.c_str(), r.error.c_str());
        if (popup) PostToast(popup, r.error.empty() ? L"Nothing was imported" : r.error, false, 6.0f);
    }
}

// ---------------------------------------------------------------------------
// Crash dump (%LOCALAPPDATA%\TrayNetworkMeter\crash, keep last 5, nothing sent)
// ---------------------------------------------------------------------------
static std::wstring CrashDir() {
    wchar_t local[MAX_PATH] = {};
    DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    std::wstring base = (len > 0 && len < MAX_PATH) ? std::wstring(local, len) : tnm::StorageDir();
    return base + L"\\TrayNetworkMeter\\crash";
}

static void PruneCrashDumps(const std::wstring& dir, int keep) {
    std::vector<std::pair<FILETIME, std::wstring>> files;
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\crash_*.dmp").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        files.push_back({fd.ftLastWriteTime, dir + L"\\" + fd.cFileName});
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
        return CompareFileTime(&a.first, &b.first) < 0;
    });
    while ((int)files.size() > keep) {
        DeleteFileW(files.front().second.c_str());
        files.erase(files.begin());
    }
}

static LONG WINAPI CrashFilter(EXCEPTION_POINTERS* info) {
    std::wstring tdir = CrashDir();
    std::wstring parent = tdir.substr(0, tdir.rfind(L'\\'));
    CreateDirectoryW(parent.c_str(), nullptr);
    CreateDirectoryW(tdir.c_str(), nullptr);
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t file[MAX_PATH * 2];
    swprintf(file, ARRAYSIZE(file), L"%ls\\crash_%04u%02u%02u_%02u%02u%02u.dmp", tdir.c_str(), st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    HANDLE h = CreateFileW(file, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei{};
        mei.ThreadId = GetCurrentThreadId();
        mei.ExceptionPointers = info;
        mei.ClientPointers = FALSE;
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), h, MiniDumpNormal, info ? &mei : nullptr, nullptr, nullptr);
        CloseHandle(h);
        PruneCrashDumps(tdir, 5);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

// ---------------------------------------------------------------------------
// Single-instance watcher: "ask the running instance to exit" + "show dashboard"
// ---------------------------------------------------------------------------
static void WatcherThread() {
    HANDLE waits[2] = {g_handleExitEvent, g_handleShowEvent};
    if (!waits[0]) return;
    for (;;) {
        const DWORD n = waits[1] ? 2 : 1;
        const DWORD w = WaitForMultipleObjects(n, waits, FALSE, INFINITE);
        if (w == WAIT_OBJECT_0) {
            TNM_RequestExit();
            break;
        } else if (w == WAIT_OBJECT_0 + 1) {
            for (int i = 0; i < 200 && !g_hostHwnd.load(); i++) Sleep(25);
            if (HWND host = g_hostHwnd.load()) PostMessageW(host, WM_TNM_SHOW, 0, 0);
        } else {
            break;
        }
    }
}

static void InitLogFile() {
    if (!g_logEnabled) return;
    std::wstring dir = tnm::StorageDir();
    CreateDirectoryW(dir.c_str(), nullptr);
    tnm::LogSetFile(dir + L"\\tnm.log", 512 * 1024);
}

// ---------------------------------------------------------------------------
// wWinMain
// ---------------------------------------------------------------------------
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    (void)instance;  // the UI thread gets its HINSTANCE from the mod's g_appInstance/host attach
    // Per-monitor DPI (the manifest requests it too; this covers hosts that ignore the manifest).
    typedef BOOL(WINAPI * SetDpiCtx_t)(HANDLE);
    if (HMODULE u32 = GetModuleHandleW(L"user32.dll")) {
        if (auto setDpi = (SetDpiCtx_t)(void*)GetProcAddress(u32, "SetProcessDpiAwarenessContext")) setDpi((HANDLE)-4);
    }
    SetUnhandledExceptionFilter(CrashFilter);

    // Command line: --import <folder>, --log
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv) {
            for (int i = 1; i < argc; i++) {
                if (wcscmp(argv[i], L"--log") == 0) {
                    g_logEnabled = true;
                } else if (wcscmp(argv[i], L"--import") == 0 && i + 1 < argc) {
                    g_importArg = argv[++i];
                } else if (wcscmp(argv[i], L"--launcher") == 0 && i + 1 < argc) {
                    g_launcherArg = argv[++i];
                }
            }
            LocalFree(argv);
        }
    }
    InitLogFile();

    // Single instance: if one is running, ask it to exit and take over; if it does not exit,
    // ask it to show its dashboard and leave it alone (never terminate another process).
    g_singleMutex = CreateMutexW(nullptr, TRUE, kSingleMutexName);
    if (!g_singleMutex) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(g_singleMutex);
        g_singleMutex = nullptr;
        // Ask the running instance to exit through its hand-off event, then wait up to 15 s for it
        // to release the single-instance mutex. The exit takes as long as the sampling tick in
        // flight (about a second, more on a busy machine), so the signal is repeated every second:
        // the running instance may still have been starting up when the first attempt was made.
        bool acquired = false;
        for (int i = 0; i < 300 && !acquired; i++) {
            if (i % 20 == 0) {
                if (HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, kToolExitEventName)) {
                    SetEvent(ev);
                    CloseHandle(ev);
                }
            }
            HANDLE m = CreateMutexW(nullptr, TRUE, kSingleMutexName);
            if (!m) break;
            if (GetLastError() != ERROR_ALREADY_EXISTS) { g_singleMutex = m; acquired = true; }
            else { CloseHandle(m); Sleep(50); }
        }
        if (!acquired) {
            if (HANDLE show = OpenEventW(EVENT_MODIFY_STATE, FALSE, kShowEventName)) {
                SetEvent(show);
                CloseHandle(show);
            }
            return 0;  // the running instance was asked to show itself and stays up
        }
    }

    // Coexistence with the Windhawk mod: its pill window is already on the taskbar.
    if (FindOtherPillWindow()) {
        const int r = MessageBoxW(nullptr,
            L"Tray Network Meter is also running as a Windhawk mod.\n\n"
            L"Running both shows two pills and records history separately (nothing is shared or overwritten).\n\n"
            L"Continue anyway?",
            L"Tray Network Meter", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2);
        if (r != IDOK) {
            Wh_Log(L"Startup cancelled: Windhawk mod already running");
            if (g_singleMutex) { ReleaseMutex(g_singleMutex); CloseHandle(g_singleMutex); }
            return 0;
        }
    }

    // Explicit history import before the stores load: --import <folder> or the first-run prompt.
    {
        const std::wstring whDir = tnm::DefaultWindhawkStorageDir();
        std::wstring src = g_importArg;
        if (src.empty() && !tnm::SameFolder(whDir, tnm::StorageDir())) {
            const std::wstring dstHistory = tnm::StorageDir() + L"\\history.dat";
            const std::wstring srcHistory = whDir + L"\\history.dat";
            if (GetFileAttributesW(dstHistory.c_str()) == INVALID_FILE_ATTRIBUTES &&
                GetFileAttributesW(srcHistory.c_str()) != INVALID_FILE_ATTRIBUTES) {
                const int r = MessageBoxW(nullptr,
                    L"Windhawk history was found for Tray Network Meter.\n\n"
                    L"Import it into this app now? The Windhawk files are only read; the app copies them into its own data folder.\n\n"
                    L"You can also import later from Settings > Import history from Windhawk.",
                    L"Tray Network Meter", MB_YESNO | MB_ICONQUESTION);
                if (r == IDYES) src = whDir;
            }
        }
        if (!src.empty()) {
            const tnm::ImportResult ir = tnm::ImportHistoryCore(src, tnm::StorageDir());
            if (ir.copied == 0 && !g_importArg.empty()) {
                MessageBoxW(nullptr, ir.error.empty() ? L"Nothing was imported" : ir.error.c_str(), L"Tray Network Meter", MB_OK | MB_ICONWARNING);
            } else if (ir.copied > 0) {
                Wh_Log(L"History import before start from %ls: copied=%d", src.c_str(), ir.copied);
            }
        }
    }

    if (!WhTool_ModInit()) {
        Wh_Log(L"WhTool_ModInit failed");
        if (g_singleMutex) { ReleaseMutex(g_singleMutex); CloseHandle(g_singleMutex); }
        return 1;
    }

    // Hand-off events (the exit event name is shared with the mod's kToolExitEventName).
    g_mainExitEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_handleExitEvent = CreateEventW(nullptr, TRUE, FALSE, kToolExitEventName);
    g_handleShowEvent = CreateEventW(nullptr, FALSE, FALSE, kShowEventName);
    if (g_handleExitEvent && g_handleShowEvent) {
        std::thread(WatcherThread).detach();
    }

    if (g_mainExitEvent) WaitForSingleObject(g_mainExitEvent, INFINITE);
    else { Wh_Log(L"exit event creation failed"); Sleep(INFINITE); }

    WhTool_ModUninit();
    // Final checkpoint + settings flush on the way out.
    g_history.Checkpoint(true);
    g_appStore.Checkpoint(true);
    tnm::FlushStore();

    if (g_handleExitEvent) CloseHandle(g_handleExitEvent);
    if (g_handleShowEvent) CloseHandle(g_handleShowEvent);
    if (g_mainExitEvent) CloseHandle(g_mainExitEvent);
    if (g_singleMutex) { ReleaseMutex(g_singleMutex); CloseHandle(g_singleMutex); }
    Wh_Log(L"Tray Network Meter exited");
    return 0;
}
