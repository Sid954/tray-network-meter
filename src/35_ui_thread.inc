// ===========================================================================
// UI thread
// ===========================================================================
static std::atomic<DWORD> g_uiThreadId{0};
static std::atomic<bool> g_stopRequested{false};
static std::thread* g_uiThread = nullptr;
static std::thread* g_workerThread = nullptr;
static std::thread* g_updaterThread = nullptr;
static std::atomic<bool> g_updaterRunning{false};

static void UiThread() {
    DWORD selfId = GetCurrentThreadId();
    g_uiThreadId.store(selfId);
    if (g_stopRequested.load()) PostThreadMessageW(selfId, WM_QUIT, 0, 0);

    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        using SetThreadDpiAwarenessContext_t = DPI_AWARENESS_CONTEXT(WINAPI*)(DPI_AWARENESS_CONTEXT);
        if (auto setDpi = (SetThreadDpiAwarenessContext_t)GetProcAddress(user32, "SetThreadDpiAwarenessContext")) {
            setDpi(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        }
    }

    HRESULT comInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ULONG_PTR gdiplusToken = 0;
    GdiplusStartupInput startupInput;
    if (GdiplusStartup(&gdiplusToken, &startupInput, nullptr) != Ok) gdiplusToken = 0;
    if (gdiplusToken) {
        // Round 18: register the bundled Instrument Sans / JetBrains Mono faces now that GDI+
        // is up, so the dashboard never depends on them being installed in Windows.
        g_gdiplusReady.store(true);
        EnsureEmbeddedFonts();
    }

    INITCOMMONCONTROLSEX iccex{sizeof(INITCOMMONCONTROLSEX), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&iccex);
    g_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    HINSTANCE instance = GetModuleHandleW(nullptr);
    g_appInstance = instance;
    // CS_DBLCLKS so a double-click on the pill can reset the dashboard position and size.
    WNDCLASSW widgetClass{CS_DBLCLKS, WidgetWndProc, 0, 0, instance, nullptr, LoadCursorW(nullptr, IDC_HAND), nullptr, nullptr, kWidgetClass};
    RegisterClassW(&widgetClass);
    WNDCLASSW popupClass{0, PopupWndProc, 0, 0, instance, nullptr, LoadCursorW(nullptr, IDC_ARROW), nullptr, nullptr, kPopupClass};
    RegisterClassW(&popupClass);
    WNDCLASSW tipClass{0, TooltipWndProc, 0, 0, instance, nullptr, nullptr, nullptr, nullptr, kTooltipClass};
    RegisterClassW(&tipClass);

#ifdef TNM_STANDALONE
    // Hidden host window on this thread: tray icon fallback, session-end flush, exit requests.
    TNM_HostAttach(instance);
#endif

    HWND widget = CreateWidgetWindow();

    HWND tooltip = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                                   kTooltipClass, L"", WS_POPUP, 0, 0, kTooltipBaseW, kTooltipBaseH, nullptr, nullptr, instance, nullptr);
    if (tooltip) {
        g_hTooltip.store(tooltip);
        // Watchdog: re-creates/reattaches the widget if the taskbar (or Explorer) restarted.
        SetTimer(tooltip, IDT_WATCHDOG, 1000, nullptr);
    }

    double scale = widget ? GetScaleForWindow(widget) : 1.0;
    HWND popup = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED, kPopupClass,
                                 L"Tray Network Meter Usage", WS_POPUP | WS_CLIPCHILDREN | WS_THICKFRAME, 0, 0,
                                 (int)lround(kPopupBaseW * scale), (int)lround(kPopupBaseH * scale), nullptr, nullptr, instance, nullptr);
    if (popup) {
        g_hPopup.store(popup);
        SetLayeredWindowAttributes(popup, 0, 255, LWA_ALPHA);
        UpdatePopupAppearance(popup);
        if (widget && g_pinned.load()) TogglePopup(widget);
        SyncGlobalHotkeys();
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }

    HidePopupIfVisible();
    HideCustomTooltip();
    UnregisterGlobalHotkeys();
#ifdef TNM_STANDALONE
    TNM_HostDetach();
#endif
    g_appInstance = nullptr;
    if (popup) { DestroyWindow(popup); g_hPopup.store(nullptr); }
    if (tooltip) { DestroyWindow(tooltip); g_hTooltip.store(nullptr); }
    if (HWND w = g_hWidget.load()) { DestroyWindow(w); g_hWidget.store(nullptr); }
    g_embedded.store(false);
    g_iconCache.Clear();
    UnregisterClassW(kTooltipClass, instance);
    UnregisterClassW(kPopupClass, instance);
    UnregisterClassW(kWidgetClass, instance);

    if (gdiplusToken) GdiplusShutdown(gdiplusToken);
    if (SUCCEEDED(comInit)) CoUninitialize();
#ifdef TNM_STANDALONE
    // The message loop ended (tray Exit, session end or an outside WM_QUIT): let the host
    // main thread stop the worker and flush the stores.
    TNM_UiThreadExiting();
#endif
}

