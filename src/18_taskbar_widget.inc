// ===========================================================================
// Redesigned Taskbar Widget (Obsidian / Coffee-Cream Capsule + Activity Bar)
// ===========================================================================
// Part kinds: 0 = speed number + unit, 1 = direction arrow, 2 = dot separator,
// 3 = plain text label, 4 = state glyph (offline / connected / paused / speed test spinner).
struct WPart { std::wstring num, unit; int role = 0, kind = 0; REAL width = 0, numW = 0, gapAfter = 0; };
struct WRow { std::vector<WPart> parts; REAL width = 0; };

// What the pill is showing right now. Round 9: the pill does not change its view on its own;
// the kind is picked by the user (menu, middle-click, wheel, Settings). Only a running speed
// test, the short result flash after it, "No internet" and "Paused" take over while they apply.
enum WidgetState {
    WSTATE_IDLE = 0,       // connected, little or no traffic
    WSTATE_ACTIVE = 1,     // connected, traffic flowing (pulsing arrows + activity bar)
    WSTATE_SPEEDTEST = 2,  // a speed test is running (spinner, phase/count label, progress bar)
    WSTATE_OFFLINE = 3,    // no adapter is up
    WSTATE_PAUSED = 5,     // tracking paused
    WSTATE_RESULT = 8,     // short speed-test result after a job finished
};

// Sub-style of the state glyph (carried in WPart::role for kind-4 parts).
enum WidgetGlyphStyle {
    WGLYPH_DEFAULT = 0,
    WGLYPH_RESULT_OK = 8,       // green check
};

// "chrome  4.2 MB/s": the index-th app with live traffic from the Live/Speed query result.
static std::wstring TopTickerLabel(const std::vector<AppRowView>& rows, int index, const Settings& s) {
    if (rows.empty() || index < 0) return L"";
    int active = 0;
    for (const AppRowView& r : rows) if (r.liveDownBps + r.liveUpBps > 512.0) active++;
    if (active == 0) return L"";
    const int want = index % active;
    int seen = 0;
    for (const AppRowView& r : rows) {
        const double total = r.liveDownBps + r.liveUpBps;
        if (total <= 512.0) continue;
        if (seen++ == want) return r.displayName + L"  " + FormatSpeed(total, s, true);
    }
    return L"";
}

// Speed-test state helpers (defined down in the speed-test section, after its globals).
static bool WidgetSpeedStatus(std::wstring& label, double& mbps, float& progress);
static bool WidgetSpeedRunning();

struct WidgetView {
    std::vector<WRow> rows;
    REAL lineHeight = 16, padX = 10, padY = 4, rowGap = 1;
    int width = 1, height = 1;
    int state = WSTATE_IDLE;
    int glyphStyle = WGLYPH_DEFAULT;
    // Bottom status bar: -1 = no bar, -2 = indeterminate sliding segment, 0..1 = determinate progress.
    float progress = -1.0f;
    WidgetKind kind = WidgetKind::ValuesGraph;
    bool graph = false;      // draw the 30 s throughput graph behind (or instead of) the numbers
    bool graphMain = false;  // the graph is the whole content ("Graph only")
};

// GDI+ measuring needs a Graphics and the layout uses three fonts. Both are the same for
// every call at a given family/size, so one probe Bitmap/Graphics and the three fonts are
// reused across BuildWidgetView and PaintWidget calls and rebuilt only when the families or
// the pixel size change (font settings, font override or DPI).
struct WidgetDrawResources {
    Bitmap* probe = nullptr;
    Graphics* g = nullptr;
    std::wstring family, display;
    REAL px = 0;
    Font* unitFont = nullptr;
    Font* numFont = nullptr;
    Font* labelFont = nullptr;
};

static WidgetDrawResources& WidgetResources(const std::wstring& family, const std::wstring& display, REAL px) {
    static WidgetDrawResources r;
    if (!r.probe) {
        r.probe = new Bitmap(1, 1, PixelFormat32bppPARGB);
        r.g = new Graphics(r.probe);
        r.g->SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    }
    if (!r.unitFont || r.px != px || r.family != family || r.display != display) {
        delete r.unitFont; delete r.numFont; delete r.labelFont;
        r.unitFont = MakeDesignFontPtr(family, px, FontStyleRegular);
        r.numFont = MakeDesignFontPtr(display, px, FontStyleBold);
        r.labelFont = MakeDesignFontPtr(family, px * 0.92f, FontStyleBold);
        r.family = family; r.display = display; r.px = px;
    }
    return r;
}

static WidgetView BuildWidgetView(const Settings& s, WidgetKind kind, double scale) {
    WidgetView v;
    v.kind = kind;
    // Round 18: the pill follows the design families - Instrument Sans for labels and units,
    // JetBrains Mono for numbers - exactly like the dashboard (PaintWidget uses the same
    // resources, so the measured layout always matches what is drawn).
    const std::wstring family = EffectiveFontFamily(s);
    const std::wstring display = EffectiveDisplayFamily(s);
    REAL px = (REAL)(s.fontSize * scale);
    WidgetDrawResources& res = WidgetResources(family, display, px);
    Graphics& g = *res.g;
    const Font& font = *res.unitFont;
    const Font& numFont = *res.numFont;
    const Font& labelFont = *res.labelFont;

    v.lineHeight = std::ceil(font.GetHeight(&g));
    const bool stacked = KindLayout(kind) == WidgetLayout::Stacked;
    v.padX = (REAL)(s.paddingX * scale);
    v.padY = (REAL)(s.paddingY * scale);
    const REAL glyphSize = std::ceil(px * 0.96);
    const REAL arrowGap = (REAL)(4.0 * scale);
    const REAL sectionGap = (REAL)(12.0 * scale);
    v.rowGap = (REAL)(std::max(1.0, 2.0 * scale));

    bool showDown = s.showDownload, showUp = s.showUpload;
    if (!showDown && !showUp) showDown = showUp = true;
    LiveInfo live = GetLiveInfo();
    const bool paused = g_paused.load() || g_envPauseReasonA.load() != 0;
    const ULONGLONG now = GetTickCount64();

    // Fixed-width speed field: reserve room for the widest number and the widest unit label
    // (in the selected bytes/bits mode) so speed or unit changes never resize the pill. Any
    // width change would move the pill because it is anchored to the tray's left edge.
    std::wstring templateNum;
    if (s.decimals == 0) templateNum = L"8888";
    else if (s.decimals > 0) templateNum = L"8888." + std::wstring((size_t)ClampInt(s.decimals, 0, 4), L'8');
    else templateNum = L"88.88";
    static const wchar_t* kBytesUnits[] = {L"B/s", L"KB/s", L"MB/s", L"GB/s", L"TB/s", L"K/s", L"M/s", L"G/s", L"T/s"};
    static const wchar_t* kBitsUnits[] = {L"bps", L"Kbps", L"Mbps", L"Gbps", L"Tbps", L"b/s", L"Kb/s", L"Mb/s", L"Gb/s", L"Tb/s"};
    const bool bitsMode = s.speedUnit == SpeedUnit::Bits;
    const wchar_t* const* unitSamples = bitsMode ? kBitsUnits : kBytesUnits;
    const size_t unitSampleCount = bitsMode ? ARRAYSIZE(kBitsUnits) : ARRAYSIZE(kBytesUnits);
    REAL unitWidth = 0;
    for (size_t i = 0; i < unitSampleCount; i++)
        unitWidth = std::max(unitWidth, std::ceil(MeasureText(g, L" " + std::wstring(unitSamples[i]), font).Width));
    REAL templateWidth = std::ceil(MeasureText(g, templateNum, numFont).Width) + unitWidth;

    // Decide which state the pill is in. paused wins over everything so it is never ambiguous;
    // offline and a running speed test come next, then the short result flash after a test.
    // Nothing else takes the pill over on its own.
    const double totalBps = live.downBps + live.upBps;
    int state = WSTATE_IDLE;
    int glyphStyle = WGLYPH_DEFAULT;
    std::wstring statusLabel;
    int resKind = WRES_NONE;
    std::wstring resLb;
    if (paused) state = WSTATE_PAUSED;
    else if (!live.connected) state = WSTATE_OFFLINE;
    else if (WidgetSpeedRunning()) state = WSTATE_SPEEDTEST;
    else if (WidgetGetTestResult(resKind, resLb, now)) {
        state = WSTATE_RESULT; statusLabel = resLb; glyphStyle = WGLYPH_RESULT_OK;
    } else if (totalBps > 512.0) state = WSTATE_ACTIVE;
    v.state = state;
    v.glyphStyle = glyphStyle;

    auto textPart = [&](const std::wstring& text, REAL gapAfter) -> WPart {
        WPart p;
        p.kind = 3;
        p.num = text;
        p.width = std::ceil(MeasureText(g, text, labelFont).Width);
        p.numW = p.width;
        p.gapAfter = gapAfter;
        return p;
    };
    auto glyphPart = [&](REAL gapAfter, int style = 0) -> WPart {
        return WPart{L"", L"", style, 4, glyphSize, 0, gapAfter};
    };

    auto makeDirection = [&](bool down) -> WRow {
        WRow row;
        if (s.showArrows) {
            WPart glyph{L"", L"", down ? 1 : 2, 1, glyphSize, 0, arrowGap};
            row.parts.push_back(glyph);
            row.width += glyph.width + glyph.gapAfter;
        }
        WPart value;
        FormatSpeedParts(down ? live.downBps : live.upBps, s, false, &value.num, &value.unit);
        value.numW = std::ceil(MeasureText(g, value.num, numFont).Width);
        REAL actualW = value.numW + std::ceil(MeasureText(g, L" " + value.unit, font).Width);
        // Always the full template width (never shrunk): guarantees the pill never resizes.
        value.width = std::max(actualW, templateWidth);
        row.parts.push_back(value);
        row.width += value.width;
        return row;
    };

    const bool takeover = state == WSTATE_OFFLINE || state == WSTATE_RESULT;
    if (takeover) {
        // Status takeover: a state glyph and a short label replace the readout.
        std::wstring label = statusLabel;
        if (label.empty()) label = L"No internet";
        WRow row;
        WPart glyph = glyphPart(arrowGap, glyphStyle);
        row.parts.push_back(glyph);
        row.width += glyph.width + glyph.gapAfter;
        WPart txt = textPart(label, 0);
        row.parts.push_back(txt);
        row.width += txt.width;
        v.rows.push_back(row);
    } else if (state == WSTATE_SPEEDTEST) {
        // While a test runs the pill becomes a status line: spinner, "Testing N/10" (test all) or
        // the single-test phase name, with the progress bar along the bottom. "Test all" and the
        // region ping show the count only, never a live Mbps figure; a single test keeps its
        // phase rate.
        std::wstring label = L"Testing";
        double mbps = 0.0;
        float progress = -2.0f;
        WidgetSpeedStatus(label, mbps, progress);
        v.progress = progress;
        WRow row;
        WPart glyph = glyphPart(arrowGap);
        row.parts.push_back(glyph);
        row.width += glyph.width + glyph.gapAfter;
        WPart txt = textPart(label, arrowGap);
        // Reserve room for the widest status label so the pill does not resize while the count runs.
        const REAL widestLabel = std::max(std::ceil(MeasureText(g, L"Testing 10/10", labelFont).Width),
                                          std::ceil(MeasureText(g, L"Pinging 26/26", labelFont).Width));
        txt.width = std::max(txt.width, widestLabel);
        row.parts.push_back(txt);
        row.width += txt.width + txt.gapAfter;
        WPart value;
        if (mbps > 0.0) {
            wchar_t nb[40];
            swprintf(nb, 40, L"%.1f", mbps);
            value.num = nb;
            value.unit = L"Mbps";
        }
        value.numW = std::ceil(MeasureText(g, value.num, numFont).Width);
        REAL actualW = value.numW + (value.unit.empty() ? 0.0f : std::ceil(MeasureText(g, L" " + value.unit, font).Width));
        // Reserve the same width in every phase so the pill does not jump between them.
        // Four integer digits so links up to 9999.9 Mbps never widen the pill mid-test.
        REAL mbpsTemplate = std::ceil(MeasureText(g, L"8888.8", numFont).Width) + std::ceil(MeasureText(g, L" Mbps", font).Width);
        value.width = std::max({actualW, templateWidth, mbpsTemplate});
        row.parts.push_back(value);
        row.width += value.width;
        v.rows.push_back(row);
    } else {
        if (kind == WidgetKind::TopApp) {
            // Busiest app and its live rate ("chrome  4.2 MB/s"), from the Live/Speed query.
            std::wstring label;
            {
                SYSTEMTIME st; int32_t today = LocalDayNow(&st);
                std::vector<AppRowView> appRows = g_appStore.Query(AppFilter::All, AppTimeframe::Live, AppSort::Speed, today, st.wHour);
                label = TopTickerLabel(appRows, 0, s);
            }
            if (label.empty()) label = L"No app traffic";
            WRow row;
            WPart txt = textPart(label, 0);
            row.parts.push_back(txt);
            row.width += txt.width;
            v.rows.push_back(row);
        } else if (kind != WidgetKind::GraphOnly) {
            if (live.combined) {
                WPart value;
                FormatSpeedParts(live.downBps, s, false, &value.num, &value.unit);
                value.numW = std::ceil(MeasureText(g, value.num, numFont).Width);
                value.width = std::max(value.numW + std::ceil(MeasureText(g, L" " + value.unit, font).Width), templateWidth);
                WRow row; row.parts.push_back(value); row.width += value.width;
                v.rows.push_back(row);
            } else if (stacked) {
                WRow rows[2]; int count = 0;
                if (showDown) rows[count++] = makeDirection(true);
                if (showUp) rows[count++] = makeDirection(false);
                REAL widest = 0;
                for (int i = 0; i < count; i++) widest = std::max(widest, rows[i].width);
                for (int i = 0; i < count; i++) { rows[i].width = widest; v.rows.push_back(rows[i]); }
            } else {
                const bool divider = showDown && showUp;
                WRow row;
                if (showDown) {
                    WRow d = makeDirection(true);
                    if (showUp) {
                        if (divider) {
                            REAL left = std::floor(sectionGap / 2.0f);
                            d.parts.back().gapAfter += left; d.width += left;
                            WPart div{L"", L"", 0, 2, (REAL)(3.0 * scale), 0, sectionGap - left};
                            row.parts = d.parts; row.parts.push_back(div);
                            row.width = d.width + div.width + div.gapAfter;
                        } else {
                            d.parts.back().gapAfter += sectionGap; d.width += sectionGap;
                            row.parts = d.parts; row.width = d.width;
                        }
                    } else row = d;
                }
                if (showUp) {
                    WRow u = makeDirection(false);
                    for (const WPart& p : u.parts) row.parts.push_back(p);
                    row.width += u.width;
                }
                v.rows.push_back(row);
            }
        }
        if (state == WSTATE_PAUSED) {
            // A pause glyph in front of the first row makes the paused look explicit; with no
            // row (Graph only) it gets a small row of its own.
            WPart glyph = glyphPart(arrowGap);
            if (v.rows.empty()) {
                WRow row;
                glyph.gapAfter = 0;
                row.parts.push_back(glyph);
                row.width += glyph.width;
                v.rows.push_back(row);
            } else {
                WRow& first = v.rows[0];
                first.parts.insert(first.parts.begin(), glyph);
                first.width += glyph.width + glyph.gapAfter;
            }
        }
    }

    // Round 9: the 30 s throughput graph. "Values + graph" and "Two lines + graph" draw it as a
    // quiet underlay behind the numbers; "Graph only" draws it as the main content. It is not
    // drawn over a status takeover (No internet, speed test, result flash).
    const bool normalView = !takeover && state != WSTATE_SPEEDTEST;
    v.graph = KindHasGraph(kind) && normalView;
    v.graphMain = v.graph && kind == WidgetKind::GraphOnly;

    REAL maxRow = 0;
    for (const WRow& r : v.rows) maxRow = std::max(maxRow, r.width);
    REAL contentW = maxRow;
    if (v.graphMain) contentW = std::max(contentW, (REAL)std::ceil(v.lineHeight * 5.0));
    REAL contentH = (REAL)v.rows.size() * v.lineHeight +
                    (REAL)(v.rows.size() > 1 ? v.rows.size() - 1 : 0) * v.rowGap;
    if (v.rows.empty()) contentH = v.lineHeight;
    v.width = std::max(1, (int)std::ceil(contentW + v.padX * 2));
    v.height = std::max(1, (int)std::ceil(contentH + v.padY * 2));
    return v;
}

static std::atomic<int> g_effectiveKind{(int)WidgetKind::ValuesGraph};
static bool g_widgetHovered = false;
static bool g_widgetPressed = false;
static bool g_widgetLongPressFired = false;  // long-press already toggled pause for this press
static bool g_widgetDblReset = false;        // double-click already reset placement for this press
static float g_widgetHoverAnim = 0.0f;
static float g_widgetPressAnim = 0.0f;
static ULONGLONG g_widgetAnimTick = 0;
// v1.3.0 auto-dim: 0 = full brightness, 1 = dimmed while the pill is idle (no traffic, no hover).
static float g_widgetDimAnim = 0.0f;
static bool g_widgetDimTarget = false;
static ULONGLONG g_widgetLastHoverTick = 0;
static bool g_widgetDragging = false;
// Drag-to-place: cursor movement while the button is held moves the pill; the offset is committed
// to LiveOffsetX/Y (pixels) when the button is released.
static int g_dragStartPx = 0, g_dragStartPy = 0, g_dragOffsetX = 0, g_dragOffsetY = 0;
static int g_dragBaseOffX = 0, g_dragBaseOffY = 0;
// Pointer events of the pill that are currently held (hover or drag), shared with placement.

// True while the pill changes on its own (spinner, progress slide, result flash, traffic
// pulse), so the fast repaint timer runs only for as long as one of those is on screen.
static bool WidgetIsAnimating() {
    if (WidgetSpeedRunning()) return true;
    if (WidgetTestResultFlashActive()) return true;
    if (g_paused.load() || !g_connected.load()) return false;
    return g_downSpeed.load() + g_upSpeed.load() > 512.0;
}

// State glyph drawn in a kind-4 part: offline ring-slash, result check, pause bars, the
// rotating speed-test spinner.
static void DrawWidgetGlyph(Graphics& g, REAL cx, REAL cy, REAL size, int state, int style, const Palette& pal, ULONGLONG now) {
    (void)style;
    const REAL r = size * 0.5f;
    switch (state) {
        case WSTATE_OFFLINE: {
            Pen p(pal.danger, std::max(1.4f, size * 0.15f));
            p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
            g.DrawEllipse(&p, cx - r * 0.86f, cy - r * 0.86f, r * 1.72f, r * 1.72f);
            g.DrawLine(&p, cx - r * 0.55f, cy - r * 0.55f, cx + r * 0.55f, cy + r * 0.55f);
            break;
        }
        case WSTATE_RESULT: {
            Pen p(pal.ok, std::max(1.6f, size * 0.17f));
            p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); p.SetLineJoin(LineJoinRound);
            PointF pts[3] = {PointF(cx - r * 0.62f, cy + r * 0.02f), PointF(cx - r * 0.14f, cy + r * 0.50f), PointF(cx + r * 0.68f, cy - r * 0.46f)};
            g.DrawLines(&p, pts, 3);
            break;
        }
        case WSTATE_PAUSED: {
            SolidBrush b(pal.warn);
            const REAL bw = std::max(1.8f, size * 0.20f), bh = size * 0.76f;
            g.FillRectangle(&b, cx - bw * 1.35f, cy - bh * 0.5f, bw, bh);
            g.FillRectangle(&b, cx + bw * 0.35f, cy - bh * 0.5f, bw, bh);
            break;
        }
        case WSTATE_SPEEDTEST: {
            Pen p(pal.accentWarm, std::max(1.6f, size * 0.17f));
            p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
            const REAL ang = (REAL)((now % 900) * 360.0 / 900.0);
            g.DrawArc(&p, cx - r * 0.82f, cy - r * 0.82f, r * 1.64f, r * 1.64f, ang, 250.0f);
            break;
        }
        default: break;
    }
}

// Everything PaintWidget reads, apart from the animated states, packed into a comparable key.
// When the key has not changed since the last successful paint of the same window, the pixels
// would be identical, so the layered window is left as it is (no bitmap, no GDI+ pass, no
// UpdateLayeredWindow). Animated states never take the skip path.
struct WidgetPaintKey {
    int w = 0, h = 0, kind = -1, flags = 0;
    uint64_t scaleBits = 0, downBits = 0, upBits = 0, hoverBits = 0, pressBits = 0, dimBits = 0;
    uint64_t settingsHash = 0, paletteHash = 0, sparkHash = 0, familyHash = 0;
    bool operator==(const WidgetPaintKey& o) const {
        return w == o.w && h == o.h && kind == o.kind && flags == o.flags && scaleBits == o.scaleBits &&
               downBits == o.downBits && upBits == o.upBits && hoverBits == o.hoverBits &&
               pressBits == o.pressBits && dimBits == o.dimBits && settingsHash == o.settingsHash &&
               paletteHash == o.paletteHash && sparkHash == o.sparkHash && familyHash == o.familyHash;
    }
};
static WidgetPaintKey g_widgetPaintKey;
static bool g_widgetPaintKeyValid = false;
static HWND g_widgetPaintKeyHwnd = nullptr;

static uint64_t WidgetHashU64(uint64_t h, uint64_t v) {
    for (int i = 0; i < 8; i++) { h ^= (v >> (i * 8)) & 0xFFULL; h *= 1099511628211ULL; }
    return h;
}
static uint64_t WidgetHashDouble(uint64_t h, double d) {
    uint64_t b = 0;
    memcpy(&b, &d, sizeof(b));
    return WidgetHashU64(h, b);
}
static uint64_t WidgetHashWString(uint64_t h, const std::wstring& s) {
    h = WidgetHashU64(h, (uint64_t)s.size());
    for (wchar_t c : s) h = WidgetHashU64(h, (uint64_t)(unsigned)c);
    return h;
}
static uint64_t WidgetHashPalette(const Palette& p) {
    uint64_t h = 14695981039346656037ULL;
    h = WidgetHashU64(h, p.light ? 1u : 0u);
    const Color* cols[] = {&p.text, &p.muted, &p.faint, &p.down, &p.up, &p.surfaceActive, &p.tooltipBg,
                           &p.tooltipBorder, &p.accent, &p.onAccent, &p.accentWarm, &p.accentSoft, &p.ok,
                           &p.warn, &p.danger, &p.pill, &p.pillHover, &p.pillBorder, &p.pillBorderHover,
                           &p.pillTopSheen, &p.divider};
    for (const Color* c : cols) h = WidgetHashU64(h, (uint64_t)c->GetValue());
    return h;
}
static WidgetPaintKey MakeWidgetPaintKey(int w, int h, const Settings& s, const Palette& pal, WidgetKind kind,
                                         double scale, bool paused, const LiveInfo& live,
                                         const std::wstring& family, const std::wstring& display) {
    WidgetPaintKey k;
    k.w = w; k.h = h; k.kind = (int)kind;
    k.flags = (paused ? 1 : 0) | (live.connected ? 2 : 0) | (live.combined ? 4 : 0) |
              (g_embedded.load() ? 8 : 0);
    memcpy(&k.scaleBits, &scale, sizeof(k.scaleBits));
    k.downBits = WidgetHashDouble(0, live.downBps);
    k.upBits = WidgetHashDouble(0, live.upBps);
    float hover = g_widgetHoverAnim, press = g_widgetPressAnim, dim = g_widgetDimAnim;
    uint32_t hb = 0, pb = 0, db = 0;
    memcpy(&hb, &hover, sizeof(hb));
    memcpy(&pb, &press, sizeof(pb));
    memcpy(&db, &dim, sizeof(db));
    k.hoverBits = hb; k.pressBits = pb; k.dimBits = db;
    uint64_t sh = 14695981039346656037ULL;
    const uint64_t ints[] = {(uint64_t)s.theme, (uint64_t)s.layout, (uint64_t)s.kind, s.showDownload ? 1u : 0u,
                             s.showUpload ? 1u : 0u, (uint64_t)s.speedUnit, s.binaryUnits ? 1u : 0u,
                             (uint64_t)(uint32_t)s.decimals, s.showArrows ? 1u : 0u, (uint64_t)s.fontSize,
                             (uint64_t)s.paddingX, (uint64_t)s.paddingY, (uint64_t)s.cornerRadius,
                             (uint64_t)s.backgroundOpacity, s.hasTextColor ? 1u : 0u, (uint64_t)s.textColor,
                             s.hasDownloadColor ? 1u : 0u, (uint64_t)s.downloadColor,
                             s.hasUploadColor ? 1u : 0u, (uint64_t)s.uploadColor};
    for (uint64_t v : ints) sh = WidgetHashU64(sh, v);
    sh = WidgetHashWString(sh, s.fontFamily);
    k.settingsHash = sh;
    k.paletteHash = WidgetHashPalette(pal);
    uint64_t sp = 14695981039346656037ULL;
    for (int i = 0; i < kSparkSamples; i++) {
        sp = WidgetHashDouble(sp, live.sparkDown[(size_t)i]);
        sp = WidgetHashDouble(sp, live.sparkUp[(size_t)i]);
    }
    k.sparkHash = sp;
    uint64_t fh = 14695981039346656037ULL;
    fh = WidgetHashWString(fh, family);
    fh = WidgetHashWString(fh, display);
    k.familyHash = fh;
    return k;
}

static void PaintWidget(HWND hwnd) {
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return;
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;

    Settings s = GetSettings();
    double scale = GetScaleForWindow(hwnd);
    WidgetKind kind = ClampKind(g_effectiveKind.load());
    Palette pal = MakePalette(s);
    const std::wstring family = EffectiveFontFamily(s);
    const std::wstring display = EffectiveDisplayFamily(s);
    REAL px = (REAL)(s.fontSize * scale);
    bool paused = g_paused.load() || g_envPauseReasonA.load() != 0;
    LiveInfo live = GetLiveInfo();
    const ULONGLONG now = GetTickCount64();
    const ULONGLONG animNow = now;

    // Static states (idle, paused, offline, no fade in progress) skip the repaint when nothing
    // that reaches the pixels changed. Animated states and the Top-app layout always paint.
    const bool canSkip = !WidgetIsAnimating() && kind != WidgetKind::TopApp;
    WidgetPaintKey key;
    if (canSkip) {
        key = MakeWidgetPaintKey(w, h, s, pal, kind, scale, paused, live, family, display);
        if (g_widgetPaintKeyValid && g_widgetPaintKeyHwnd == hwnd && key == g_widgetPaintKey) return;
    }
    WidgetView view = BuildWidgetView(s, kind, scale);

    Bitmap bmp(w, h, PixelFormat32bppPARGB);
    if (bmp.GetLastStatus() != Ok) return;
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.Clear(Color(0, 0, 0, 0));

    if (s.backgroundOpacity > 0 || g_widgetHoverAnim > 0.01f) {
        REAL radius = (REAL)std::min<double>(s.cornerRadius * scale, std::min(w, h) / 2.0);
        Color baseFill = s.backgroundOpacity > 0 ? pal.pill : Color(0, 0, 0, 0);
        Color bgFill = MixColor(baseFill, pal.pillHover, g_widgetHoverAnim);
        // State tint: the pill itself signals what is going on, even before the text is read.
        if (view.state == WSTATE_OFFLINE) bgFill = MixColor(bgFill, WithAlpha(pal.danger, bgFill.GetA()), 0.20f);
        else if (view.state == WSTATE_RESULT) bgFill = MixColor(bgFill, WithAlpha(pal.ok, bgFill.GetA()), 0.22f);
        else if (view.state == WSTATE_SPEEDTEST) bgFill = MixColor(bgFill, WithAlpha(pal.accentWarm, bgFill.GetA()), 0.16f);
        if (g_widgetPressAnim > 0.01f) {
            bgFill = MixColor(bgFill, pal.surfaceActive, g_widgetPressAnim * 0.65f);
        }
        Color border = MixColor(s.backgroundOpacity > 0 ? pal.pillBorder : Color(0, 0, 0, 0), pal.pillBorderHover, g_widgetHoverAnim);
        if (view.state == WSTATE_OFFLINE) border = MixColor(border, WithAlpha(pal.danger, 220), 0.65f);
        else if (view.state == WSTATE_RESULT) border = MixColor(border, WithAlpha(pal.ok, 220), 0.65f);
        else if (view.state == WSTATE_SPEEDTEST) border = MixColor(border, WithAlpha(pal.accentWarm, 220), 0.55f);
        FillRoundRect(g, 0.5f, 0.5f, (REAL)w - 1.0f, (REAL)h - 1.0f, radius, bgFill);
        StrokeRoundRect(g, 0.5f, 0.5f, (REAL)w - 1.0f, (REAL)h - 1.0f, std::max((REAL)0.0, radius), border, 1.0f);

        // Micro inner top highlight + live activity / progress bar along the bottom
        if (pal.pillTopSheen.GetA() > 0) {
            REAL inset = std::max(4.0f, radius * 0.7f);
            if ((REAL)w > inset * 2 + 4) {
                Pen sheen(pal.pillTopSheen, 1.0f);
                g.DrawLine(&sheen, inset, 1.2f, (REAL)w - inset, 1.2f);
            }
        }
        {
            const REAL inset = std::max(5.0f, radius * 0.75f);
            const REAL maxBar = std::max(4.0f, (REAL)w - inset * 2);
            const REAL barH = std::max(1.5f, 1.7f * (REAL)scale);
            const REAL barY = (REAL)h - 2.5f * (REAL)scale;
            if (view.state == WSTATE_SPEEDTEST && view.progress > -1.5f) {
                FillRoundRect(g, inset, barY, maxBar, barH, barH / 2, WithAlpha(pal.text, 44));
                if (view.progress < 0.0f) {
                    // Indeterminate slide while the round-trip time is being measured.
                    const REAL seg = maxBar * 0.32f, travel = maxBar - seg;
                    const double t = (double)(now % 1400) / 1400.0;
                    const REAL tri = (REAL)(t < 0.5 ? t * 2.0 : (1.0 - t) * 2.0);
                    FillRoundRect(g, inset + travel * tri, barY, seg, barH, barH / 2, WithAlpha(pal.accentWarm, 225));
                } else {
                    const REAL fw = std::min(maxBar, std::max(barH * 2, maxBar * view.progress));
                    FillRoundRect(g, inset, barY, fw, barH, barH / 2, WithAlpha(pal.accentWarm, 235));
                }
            } else if (!paused && view.state == WSTATE_ACTIVE && (live.downBps > 512.0 || live.upBps > 512.0)) {
                // Live activity bar: length follows the log of total throughput, brightness pulses.
                double totalBps = live.downBps + live.upBps;
                float act = ClampFloat((float)(log10(std::max(1024.0, totalBps)) - 3.0) / 5.0f, 0.10f, 1.0f);
                REAL barW = maxBar * act;
                REAL bx = ((REAL)w - barW) / 2.0f;
                Color barC = live.downBps >= live.upBps ? pal.down : pal.up;
                float pulse = 0.74f + 0.26f * (float)sin((double)animNow / 170.0);
                FillRoundRect(g, bx, barY, barW, barH, barH / 2, WithAlpha(barC, (BYTE)lround(205 * pulse)));
            }
        }
    }

    // Round 9: the 30 s throughput graph. "Values + graph" and "Two lines + graph" draw it as a
    // quiet underlay behind the numbers; "Graph only" draws it as the whole content. The graph is
    // scaled to the busiest moment of the 30 s window; with no traffic in the window it is a flat
    // baseline so "Graph only" is never blank.
    if (view.graph) {
        double series[kSparkSamples];
        double peak = 0.0;
        for (int i = 0; i < kSparkSamples; i++) {
            series[i] = live.sparkDown[(size_t)i] + live.sparkUp[(size_t)i];
            peak = std::max(peak, series[i]);
        }
        const REAL corner = (REAL)std::min<double>(s.cornerRadius * scale, std::min(w, h) / 2.0);
        const REAL sx0 = view.graphMain ? std::max(6.0f, corner * 0.9f) : std::max(4.0f, corner);
        const REAL sx1 = (REAL)w - sx0;
        const REAL syTop = view.graphMain ? 4.0f * (REAL)scale : std::max(2.0f, view.padY * 0.5f);
        const REAL syBot = (REAL)h - (view.graphMain ? 4.5f : 2.5f) * (REAL)scale;
        if (sx1 - sx0 > 8.0f && syBot - syTop >= 4.0f) {
            const Color lineC = live.downBps >= live.upBps ? pal.down : pal.up;
            PointF pts[kSparkSamples];
            if (view.graphMain) {
                // Graph-only view: auto-scale to the busiest moment of the window.
                const bool hasData = peak > 512.0;
                if (hasData) {
                    const REAL sw = sx1 - sx0, sh = syBot - syTop;
                    for (int i = 0; i < kSparkSamples; i++) {
                        const double f = std::min(1.0, std::max(0.0, series[i] / peak));
                        pts[i] = PointF(sx0 + sw * (REAL)i / (REAL)(kSparkSamples - 1), syBot - (REAL)f * sh);
                    }
                    GraphicsPath area;
                    area.AddLines(pts, kSparkSamples);
                    area.AddLine(pts[kSparkSamples - 1].X, pts[kSparkSamples - 1].Y, sx1, syBot);
                    area.AddLine(sx1, syBot, sx0, syBot);
                    area.CloseFigure();
                    SolidBrush fillB(WithAlpha(lineC, 64));
                    g.FillPath(&fillB, &area);
                } else {
                    for (int i = 0; i < kSparkSamples; i++)
                        pts[i] = PointF(sx0 + (sx1 - sx0) * (REAL)i / (REAL)(kSparkSamples - 1), syBot);
                }
                Pen sparkPen(WithAlpha(hasData ? lineC : pal.muted, 235), std::max(1.1f, 1.5f * (REAL)scale));
                sparkPen.SetLineJoin(LineJoinRound);
                g.DrawLines(&sparkPen, pts, kSparkSamples);
            } else {
                // Quiet underlay behind the numbers. It used to normalize to the peak of the 30 s
                // window, so tiny 100 B/s trickles drew full-height needles that zigzagged through
                // the text all the time. Now the underlay uses a fixed floor (the busiest of the
                // window or 128 KB/s, whichever is larger), a 3-sample smoothing pass and a low
                // alpha: light traffic stays a calm, almost flat baseline, real transfers lift it.
                const double ref = std::max(peak, 131072.0);
                const REAL sw = sx1 - sx0, sh = syBot - syTop;
                const bool hasData = peak > 4096.0;
                for (int i = 0; i < kSparkSamples; i++) {
                    const double a = series[std::max(0, i - 1)], b = series[i], c = series[std::min(kSparkSamples - 1, i + 1)];
                    const double v = (a + 2.0 * b + c) * 0.25;
                    const double f = std::min(1.0, std::max(0.0, v / ref));
                    pts[i] = PointF(sx0 + sw * (REAL)i / (REAL)(kSparkSamples - 1), syBot - (REAL)f * sh);
                }
                if (hasData) {
                    GraphicsPath area;
                    area.AddLines(pts, kSparkSamples);
                    area.AddLine(pts[kSparkSamples - 1].X, pts[kSparkSamples - 1].Y, sx1, syBot);
                    area.AddLine(sx1, syBot, sx0, syBot);
                    area.CloseFigure();
                    SolidBrush fillB(WithAlpha(lineC, 20));
                    g.FillPath(&fillB, &area);
                }
                Pen sparkPen(WithAlpha(lineC, hasData ? 78 : 46), std::max(1.0f, 1.0f * (REAL)scale));
                sparkPen.SetLineJoin(LineJoinRound);
                g.DrawLines(&sparkPen, pts, kSparkSamples);
            }
        }
    }

    const WidgetDrawResources& res = WidgetResources(family, display, px);
    const Font& unitFont = *res.unitFont;
    const Font& numFont = *res.numFont;
    const Font& labelFont = *res.labelFont;
    Color numColor = paused ? WithAlpha(pal.text, 130) : (view.state == WSTATE_SPEEDTEST ? pal.accentWarm : pal.text);
    Color unitColor = s.hasTextColor ? numColor : WithAlpha(pal.text, paused ? 105 : 175);
    Color labelColor = pal.text;
    if (view.state == WSTATE_OFFLINE) labelColor = pal.danger;
    else if (view.state == WSTATE_RESULT) labelColor = pal.ok;
    else if (view.state == WSTATE_SPEEDTEST) labelColor = pal.accentWarm;
    else if (view.state == WSTATE_PAUSED) labelColor = pal.muted;
    const REAL arrowStroke = std::max((REAL)1.5f, px * 0.145f);
    // Soft shadow under every glyph in the pill so numbers stay readable over the graph
    // underlay and any taskbar wallpaper: dark in the dark theme, a pale halo in the light theme.
    const Color textShadow = pal.light ? WithAlpha(pal.pill, 235) : Color(200, 0, 0, 0);
    const REAL shOff = std::max(1.0f, (REAL)std::round((REAL)scale));
    auto drawPillText = [&](const std::wstring& text, const Font& fnt, const Color& col, REAL tx, REAL ty, REAL tw, REAL th) {
        if (!text.empty()) {
            DrawTextIn(g, text, fnt, textShadow, tx, ty + shOff, tw, th, StringAlignmentNear);
            DrawTextIn(g, text, fnt, textShadow, tx + shOff * 0.5f, ty + shOff * 0.5f, tw, th, StringAlignmentNear);
        }
        DrawTextIn(g, text, fnt, col, tx, ty, tw, th, StringAlignmentNear);
    };
    REAL y = view.padY;
    for (const WRow& row : view.rows) {
        REAL x = std::floor(((REAL)w - row.width) / 2.0f + 0.5f);
        for (const WPart& part : row.parts) {
            if (part.kind == 1) {
                bool down = part.role == 1;
                Color arrowC = down ? pal.down : pal.up;
                double dirBps = down ? live.downBps : live.upBps;
                if (paused || view.state == WSTATE_OFFLINE) arrowC = WithAlpha(arrowC, 110);
                else if (dirBps > 512.0) {
                    // Flowing direction pulses gently so it reads as "moving".
                    float k = 0.70f + 0.30f * (float)(0.5 + 0.5 * sin((double)animNow / (down ? 150.0 : 185.0)));
                    arrowC = WithAlpha(arrowC, (BYTE)lround(255 * k));
                }
                DrawArrowIcon(g, x + part.width / 2.0f, y + view.lineHeight / 2.0f, part.width * 0.76f, down, arrowC, arrowStroke);
            } else if (part.kind == 2) {
                // Subtle dot separator
                REAL r = std::max(1.2f, 1.3f * (REAL)scale);
                SolidBrush b(pal.divider);
                g.FillEllipse(&b, x + part.width / 2.0f - r, y + view.lineHeight / 2.0f - r, r * 2, r * 2);
            } else if (part.kind == 4) {
                DrawWidgetGlyph(g, x + part.width / 2.0f, y + view.lineHeight / 2.0f, part.width * 0.80f, view.state, part.role, pal, animNow);
            } else if (part.kind == 3) {
                drawPillText(part.num, labelFont, labelColor, x, y, part.width + 2.0f, view.lineHeight);
            } else if (!part.num.empty() || !part.unit.empty()) {
                drawPillText(part.num, numFont, numColor, x, y, part.numW + 2.0f, view.lineHeight);
                drawPillText(L" " + part.unit, unitFont, unitColor, x + part.numW, y,
                             std::max<REAL>(4.0f, part.width - part.numW + 3.0f), view.lineHeight);
            }
            x += part.width + part.gapAfter;
        }
        y += view.lineHeight + view.rowGap;
    }
    HBITMAP hbmp = nullptr;
    if (bmp.GetHBITMAP(Color(0, 0, 0, 0), &hbmp) != Ok || !hbmp) return;
    HDC screenDC = GetDC(nullptr);
    HDC memDC = screenDC ? CreateCompatibleDC(screenDC) : nullptr;
    if (screenDC && memDC) {
        HGDIOBJ old = SelectObject(memDC, hbmp);
        RECT wr{}; GetWindowRect(hwnd, &wr);
        POINT dst{wr.left, wr.top}, src{0, 0}; SIZE size{w, h};
        const BYTE dimAlpha = (BYTE)lround(255.0f * (1.0f - 0.58f * ClampFloat(g_widgetDimAnim, 0.0f, 1.0f)));
        BLENDFUNCTION blend{AC_SRC_OVER, 0, dimAlpha, AC_SRC_ALPHA};
        // The widget is either an embedded child of the taskbar (SetParent) or a topmost
        // overlay. Pass the position explicitly only in overlay mode: for a child window the
        // position is relative to the taskbar's client area and is managed by RepositionWidget.
        UpdateLayeredWindow(hwnd, screenDC, g_embedded.load() ? nullptr : &dst, &size, memDC, &src, 0, &blend, ULW_ALPHA);
        SelectObject(memDC, old);
    }
    if (memDC) DeleteDC(memDC);
    if (screenDC) ReleaseDC(nullptr, screenDC);
    DeleteObject(hbmp);
    if (canSkip) {
        g_widgetPaintKey = key;
        g_widgetPaintKeyValid = true;
        g_widgetPaintKeyHwnd = hwnd;
    } else {
        g_widgetPaintKeyValid = false;
    }
}

