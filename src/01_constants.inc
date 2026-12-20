// ===========================================================================
// Constants & small types
// ===========================================================================
static const wchar_t* kWidgetClass = L"WhTrayNetworkMeterWidget";
static const wchar_t* kPopupClass = L"WhTrayNetworkMeterPopup";
static const wchar_t* kTooltipClass = L"WhTrayNetworkMeterTooltip";

#define APP_WM_REPOSITION (WM_APP + 1)
#define APP_WM_REFRESH (WM_APP + 2)
#define APP_WM_SETTINGS (WM_APP + 3)
#define APP_WM_CAPALERT (WM_APP + 4)
#define APP_WM_LIMIT (WM_APP + 6)
#define APP_WM_SPEED (WM_APP + 7)
#define APP_WM_UPDATE (WM_APP + 8)

#define IDT_WIDGET_TIMER 1
#define IDT_WIDGET_ANIM 2
#define IDT_WIDGET_PULSE 3
#define IDT_WIDGET_LONGPRESS 5
#define IDT_WIDGET_CLICKWAIT 7  // deferred single-click close so a double-click never flickers shut
#define IDT_TOOLTIP_DELAY 6  // was 3, which collided with IDT_WIDGET_PULSE and swallowed the hover tooltip
#define IDT_TOOLTIP_ANIM 4
#define IDT_POPUP_DISMISS 10
#define IDT_POPUP_ANIM 11
#define IDT_POPUP_BALLOON 12
#define IDT_WATCHDOG 20

enum class WidgetLayout { OneLine = 0, Stacked = 1 };
static const int kWidgetLayoutCount = 2;
// Round 9: what the pill shows. Picked from the right-click menu or cycled with a
// middle-click / the mouse wheel. The pill never switches to another view on its own:
// a speed test and "No internet" / "Paused" still take over while they apply.
enum class WidgetKind {
    ValuesGraph = 0,    // default: download / upload side by side with the 30 s graph behind them
    ValuesOnly = 1,     // download / upload side by side, no graph
    TwoLinesGraph = 2,  // download above upload with the graph behind them
    TwoLines = 3,       // download above upload, no graph
    GraphOnly = 4,      // just the 30 s throughput graph
    TopApp = 5,         // busiest app and its live rate
};
static const int kWidgetKindCount = 6;
enum class SpeedUnit { Bytes = 0, Bits = 1 };
enum class ThemeMode { Auto = 0, Dark = 1, Light = 2 };
enum class PositionMode { BeforeTray = 0, AfterTray = 1 };
enum class AdapterMode { Auto = 0, Specific = 1, All = 2 };

struct Settings {
    PositionMode position = PositionMode::BeforeTray;
    int gap = 10;
    int offsetX = 0;
    int offsetY = 0;
    WidgetLayout layout = WidgetLayout::OneLine;
    WidgetKind kind = WidgetKind::ValuesGraph;
    bool showDownload = true;
    bool showUpload = true;
    SpeedUnit speedUnit = SpeedUnit::Bytes;
    bool binaryUnits = true;
    int decimals = -1;
    bool showArrows = true;
    int updateInterval = 1000;
    int fontSize = 12;
    int paddingX = 10;
    int paddingY = 4;
    int cornerRadius = 9;
    int backgroundOpacity = 78;
    ThemeMode theme = ThemeMode::Auto;
    std::wstring fontFamily;
    bool hasTextColor = false;
    DWORD textColor = 0;
    bool hasDownloadColor = false;
    DWORD downloadColor = 0;
    bool hasUploadColor = false;
    DWORD uploadColor = 0;
    AdapterMode adapterMode = AdapterMode::Auto;
    std::wstring adapterName;
    bool excludeVirtual = true;
    int monthlyCapGB = 0;
    int capWarnPercent = 80;
    bool hideFullscreen = true;
    bool showTooltip = true;
    bool startEnabled = true;
    bool autoUpdate = true;
};

