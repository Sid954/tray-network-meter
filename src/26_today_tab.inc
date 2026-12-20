// ===========================================================================
// Today tab: Task Manager-style live throughput graph (last 60 seconds)
// ===========================================================================
// Axis ceiling for the live graph: the smallest 1-1.5-2-2.5-3-4-5-8 step (in the user's chosen
// speed unit) at or above the peak of the 60 one-second samples. Returns bytes/s, or 0 when
// nothing moved. Kept separate from the drawing so the harness can check the scale rules.
static double ThroughputAxisMaxN(const double* down, const double* up, int count, bool combined, const Settings& set) {
    double peak = 0.0;
    for (int i = 0; i < count; i++) {
        peak = std::max(peak, std::isfinite(down[i]) ? down[i] : 0.0);
        if (!combined) peak = std::max(peak, std::isfinite(up[i]) ? up[i] : 0.0);
    }
    if (peak <= 1.0) return 0.0;
    const bool bits = set.speedUnit == SpeedUnit::Bits;
    const double base = (bits || !set.binaryUnits) ? 1000.0 : 1024.0;
    const double v = bits ? peak * 8.0 : peak;
    static const double kMantissa[8] = {1.0, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0, 8.0};
    static const int kMult[3] = {1, 10, 100};
    double unit = 1.0;
    for (int tier = 0; tier < 5; tier++) {
        for (int mi = 0; mi < 3; mi++) {
            for (double m : kMantissa) {
                const double candidate = m * (double)kMult[mi] * unit;
                if (candidate >= base * unit - 1e-9) continue;   // that step belongs to the next unit
                if (v <= candidate * (1.0 + 1e-9)) return bits ? candidate / 8.0 : candidate;
            }
        }
        unit *= base;
    }
    const double top = 8.0 * unit;
    return bits ? top / 8.0 : top;
}

static double ThroughputAxisMax(const std::array<double, kThroughputSamples>& down,
                                const std::array<double, kThroughputSamples>& up, bool combined,
                                const Settings& set) {
    return ThroughputAxisMaxN(down.data(), up.data(), kThroughputSamples, combined, set);
}

// Today graph ranges: 60 one-second samples, 60 one-minute averages or 24 one-hour averages.
static const int kTodayRangeCount = 3;
static int TodayRangeCount(int range) { return range == 2 ? 24 : 60; }
static double TodayRangeBucketSeconds(int range) { return range == 2 ? 3600.0 : (range == 1 ? 60.0 : 1.0); }
static const wchar_t* TodayRangeSpanLabel(int range) {
    return range == 2 ? L"24 hours" : (range == 1 ? L"60 minutes" : L"60 seconds");
}
static const HitId kTodayRangeHits[kTodayRangeCount] = {HIT_TODAY_RANGE_0, HIT_TODAY_RANGE_1, HIT_TODAY_RANGE_2};
// Time axis ticks under the Today graph: seven evenly spaced labels (six sections) instead of
// just the span and "now". Clock times for the 24-hour range, relative seconds / minutes otherwise.
static std::vector<std::pair<REAL, std::wstring>> TodayGraphTicks(int range) {
    std::vector<std::pair<REAL, std::wstring>> out;
    for (int i = 0; i <= 6; i++) {
        const REAL pos = (REAL)i / 6.0f;
        std::wstring label;
        if (range == 2) {
            wchar_t buf[16];
            swprintf(buf, 16, L"%02d:00", i * 4);
            label = buf;
        } else if (i == 6) {
            label = L"now";
        } else {
            const int ago = (6 - i) * (range == 1 ? 10 : 10);
            label = L"-" + std::to_wstring(ago) + (range == 1 ? L" min" : L" s");
        }
        out.push_back({pos, label});
    }
    return out;
}
// Time label of one graph bucket for the hover card: "Now"/"-N s", "Now"/"-N min", or "HH:00–HH:00".
static std::wstring TodayRangeBucketLabel(int range, int index, int count) {
    if (index < 0 || index >= count) return L"";
    if (range == 2) return RangeLabel(index * 60, index * 60 + 60);
    const int ago = count - 1 - index;
    if (ago <= 0) return L"Now";
    return L"-" + std::to_wstring(ago) + (range == 1 ? L" min" : L" s");
}

// Peak rates drawn for the 24-hour range, one slot per hour of today. Per hour, the larger of:
//  1. the recorded peak per-second rate (`peaks`, bytes/s) - true burst speed (new builds only,
//     and only for the part of the hour that was running with peak recording on);
//  2. the fastest 5-minute stretch of the hour (`fiveMin`, bytes per 5-minute bucket, 288 per
//     day from the 5-minute ring) - covers hours recorded before peaks existed and the part of
//     an hour the peak ring missed;
// and, when neither holds any traffic, the hourly average (imported days, which have no finer
// buckets). The plain hourly average is not what the graph draws - it is only the last resort.
static void FillDayHourRates(const std::vector<Flow>& hours, const std::vector<Flow>& peaks,
                             const std::vector<Flow>& fiveMin,
                             std::vector<double>& down, std::vector<double>& up) {
    const int count = (int)hours.size();
    down.assign((size_t)count, 0.0);
    up.assign((size_t)count, 0.0);
    for (int i = 0; i < count; i++) {
        double bestDown = 0.0, bestUp = 0.0;
        if (i < (int)peaks.size()) {
            bestDown = (double)peaks[(size_t)i].down;
            bestUp = (double)peaks[(size_t)i].up;
        }
        for (int j = 0; j < 12; j++) {
            const size_t b = (size_t)i * 12 + (size_t)j;
            if (b >= fiveMin.size()) break;
            bestDown = std::max(bestDown, (double)fiveMin[b].down / 300.0);
            bestUp = std::max(bestUp, (double)fiveMin[b].up / 300.0);
        }
        if (bestDown > 0.0 || bestUp > 0.0) {
            down[(size_t)i] = bestDown;
            up[(size_t)i] = bestUp;
        } else {
            down[(size_t)i] = (double)hours[(size_t)i].down / 3600.0;
            up[(size_t)i] = (double)hours[(size_t)i].up / 3600.0;
        }
    }
}

// Round 16 throughput plot: flat, no card or frame around it. Three solid horizontal gridlines
// (0 / half / ceiling) with mono axis labels in the left gutter, the receive area filled at 10%
// with a 1.5px solid line, the upload line solid amber, and the time labels along the bottom.
// Returns the axis ceiling in bytes/s (0 when flat).
static double DrawSeriesGraph(Graphics& g, const RectF& plot, const double* down, const double* up, int count,
                              bool combined, int hoverIndex, float hoverAlpha, const wchar_t* spanLabel,
                              const Palette& pal, const PopupFonts& F, const Settings& set, REAL s,
                              const std::vector<std::pair<REAL, std::wstring>>* ticks = nullptr) {
    if (count <= 0) return 0.0;
    const double axisMax = ThroughputAxisMaxN(down, up, count, combined, set);
    if (plot.Width <= 12 || plot.Height <= 12) return axisMax;
    const REAL top = plot.Y, bottom = plot.GetBottom(), left = plot.X, right = plot.GetRight();
    const REAL stroke = 1.5f;

    // Five horizontal gridlines (0 / 25 / 50 / 75 / 100 %) so the graph reads in clear sections.
    {
        const Color grid = MixColor(pal.hairline, pal.hairlineBright, 0.35f);
        for (int i = 0; i <= 4; i++) {
            const REAL y = bottom - plot.Height * (REAL)i / 4.0f;
            const REAL gy = (i == 0) ? y - stroke / 2.0f : y;
            FillRoundRect(g, left, gy, plot.Width, stroke, 0.0f, grid);
        }
        // Faint vertical section lines at the interior time ticks.
        if (ticks) {
            const Color vgrid = MixColor(pal.hairline, pal.hairlineBright, 0.14f);
            for (size_t i = 1; i + 1 < ticks->size(); i++) {
                const REAL vx = left + (*ticks)[i].first * plot.Width;
                if (vx > left + 1.0f && vx < right - 1.0f) FillRoundRect(g, vx, top, 1.0f, plot.Height, 0.0f, vgrid);
            }
        }
    }
    // Axis labels in the left gutter (mono, right-aligned to the plot edge): ceiling, 75 %, half, 25 %, 0.
    {
        const REAL gx = left - 64.0f * s, gw = 56.0f * s, lh = 16.0f * s;
        for (int i = 0; i < 5; i++) {
            const REAL frac = 1.0f - (REAL)i / 4.0f;
            const REAL cy = top + plot.Height * (REAL)i / 4.0f;
            // Intermediate gridlines use auto precision so 25/50/75 % labels stay distinct
            // even when the user's speed decimals are 0 (e.g. 1.50 KB/s, not a second 2 KB/s).
            Settings tickSet = set;
            tickSet.decimals = -1;
            const std::wstring text = i == 4 ? std::wstring(L"0")
                                   : (i == 0 ? FormatSpeed(axisMax, set, false) : FormatSpeed(axisMax * frac, tickSet, false));
            const REAL ly = (i == 0) ? top - lh / 2.0f + 2.0f * s : ((i == 4) ? bottom - lh + 2.0f * s : cy - lh / 2.0f);
            DrawFittedText(g, text, F.monoSmall, pal.faint, gx, ly, gw, lh, StringAlignmentFar, 0.0f, 0.6f);
        }
    }

    // Sample i sits in the middle of its slot, oldest on the left, newest on the right.
    const REAL slot = plot.Width / (REAL)count;
    auto yFor = [&](double v) -> REAL {
        if (axisMax <= 0.0 || !std::isfinite(v) || v <= 0.0) return bottom;
        return bottom - (REAL)std::min(1.0, v / axisMax) * plot.Height;
    };
    auto buildPts = [&](std::vector<PointF>& pts, const double* samples) {
        pts.resize((size_t)count);
        for (int i = 0; i < count; i++) pts[i] = PointF(left + ((REAL)i + 0.5f) * slot, yFor(samples[i]));
    };

    const Color downCol = combined ? CombinedSeriesColor(pal) : pal.down;
    const PointF hoverX = PointF(left + ((REAL)hoverIndex + 0.5f) * slot, 0);
    g.SetClip(RectF(left, top - 2.0f * s, plot.Width, plot.Height + 4.0f * s));
    if (axisMax <= 0.0) {
        // Idle: a flat zero line on the baseline.
        Pen zero(WithAlpha(pal.faint, 150), stroke);
        g.DrawLine(&zero, left, bottom, right, bottom);
    } else {
        std::vector<PointF> pts;
        // Receive area: flat 10% fill from the down line to the baseline (no gradient).
        buildPts(pts, down);
        GraphicsPath area;
        area.AddLines(pts.data(), count);
        area.AddLine(pts.back().X, pts.back().Y, pts.back().X, bottom);
        area.AddLine(pts.back().X, bottom, pts.front().X, bottom);
        area.CloseFigure();
        SolidBrush areaBrush(WithAlpha(downCol, 26));
        g.FillPath(&areaBrush, &area);

        Pen pDown(downCol, stroke);
        pDown.SetLineJoin(LineJoinRound); pDown.SetStartCap(LineCapRound); pDown.SetEndCap(LineCapRound);
        GraphicsPath downPath;
        downPath.AddLines(pts.data(), count);
        g.DrawPath(&pDown, &downPath);
        if (!combined) {
            buildPts(pts, up);
            Pen pUp(pal.up, stroke);
            pUp.SetLineJoin(LineJoinRound); pUp.SetStartCap(LineCapRound); pUp.SetEndCap(LineCapRound);
            GraphicsPath upPath;
            upPath.AddLines(pts.data(), count);
            g.DrawPath(&pUp, &upPath);
        }
    }
    if (hoverIndex >= 0 && hoverIndex < count && hoverAlpha > 0.02f) {
        Pen ch(WithAlpha(pal.faint, (BYTE)lround(hoverAlpha * 160)), 1.0f);
        g.DrawLine(&ch, hoverX.X, top, hoverX.X, bottom);
        if (axisMax > 0.0) {
            const REAL d = 6.0f * s;
            SolidBrush bd(downCol);
            g.FillEllipse(&bd, hoverX.X - d / 2, yFor(down[hoverIndex]) - d / 2, d, d);
            if (!combined) {
                SolidBrush bu(pal.up);
                g.FillEllipse(&bu, hoverX.X - d / 2, yFor(up[hoverIndex]) - d / 2, d, d);
            }
        }
    }
    g.ResetClip();

    // Time labels along the bottom: seven evenly spaced ticks when given (six sections), otherwise
    // just the span on the left and "now" on the right.
    const REAL labelY = bottom + 4.0f * s, labelH = 16.0f * s;
    if (ticks && !ticks->empty()) {
        const REAL colW = plot.Width * 0.24f + 24.0f * s;
        for (size_t i = 0; i < ticks->size(); i++) {
            const REAL tx = left + (*ticks)[i].first * plot.Width;
            const std::wstring& text = (*ticks)[i].second;
            if (i == 0) DrawFittedText(g, text, F.monoSmall, pal.faint, tx, labelY, colW, labelH, StringAlignmentNear, 0.0f, 0.72f);
            else if (i + 1 == ticks->size()) DrawFittedText(g, text, F.monoSmall, pal.faint, tx - colW, labelY, colW, labelH, StringAlignmentFar, 0.0f, 0.72f);
            else DrawFittedText(g, text, F.monoSmall, pal.faint, tx - colW / 2.0f, labelY, colW, labelH, StringAlignmentCenter, 0.0f, 0.72f);
        }
    } else {
        DrawTextIn(g, spanLabel ? spanLabel : L"60 seconds", F.monoSmall, pal.faint, left, labelY, plot.Width * 0.5f, labelH, StringAlignmentNear);
        DrawTextIn(g, L"now", F.monoSmall, pal.faint, left + plot.Width * 0.5f, labelY, plot.Width * 0.5f, labelH, StringAlignmentFar);
    }
    return axisMax;
}

// Live 60-second graph (the default Today range); kept as its own entry point for callers/tests.
static double DrawThroughputGraph(Graphics& g, const RectF& plot, const std::array<double, kThroughputSamples>& down,
                                  const std::array<double, kThroughputSamples>& up, bool combined,
                                  int hoverIndex, float hoverAlpha, const Palette& pal, const PopupFonts& F,
                                  const Settings& set, REAL s) {
    const std::vector<std::pair<REAL, std::wstring>> ticks = TodayGraphTicks(0);
    return DrawSeriesGraph(g, plot, down.data(), up.data(), kThroughputSamples, combined, hoverIndex, hoverAlpha,
                           L"60 seconds", pal, F, set, s, &ticks);
}

// Section title above the graph. The hero row right above already names download and upload in
// their line colours (mint / amber), so this is a single quiet "THROUGHPUT" label instead of
// repeating the two series names. `x` is the left edge, `y` the top of a 20px label line.
static void DrawThroughputLegend(Graphics& g, REAL x, REAL y, bool combined, const Palette& pal, const PopupFonts& F, REAL s) {
    (void)combined;
    const REAL h = 20.0f * s;
    const REAL tw = std::ceil(MeasureText(g, L"THROUGHPUT", F.label).Width) + 4.0f * s;
    DrawTextIn(g, L"THROUGHPUT", F.label, pal.muted, x, y, tw, h, StringAlignmentNear);
}

// Hover card for the live graph: time offset plus the two real rates of that second, and —
// when per-app tracking recorded any — the top apps/services that moved those bytes. The card
// grows taller with the app rows; a second with no per-app data keeps the plain rate card.
// It floats directly ABOVE the mouse pointer (centred on its x, kept inside the card's sides and
// the tab content's top edge) so the pointer, crosshair and the hovered second stay uncovered.
// `showAll` (the pinned card) lists every app recorded for that second, not just the top three,
// and uses only as many rows as fit above the pointer.
// `avgDownBps` / `avgUpBps` (>= 0) add an "Avg" line under the main rate row: the 24-hour graph
// plots each hour's peak rate, so its card shows the peak row plus the hour's average for context.
static void DrawRateHoverTip(Graphics& g, const RectF& panel, REAL cursorX, REAL cursorY, float alpha,
                             const std::wstring& timeLabel, double downBps, double upBps, bool combined,
                             const Palette& pal, const PopupFonts& F, const Settings& set, REAL s,
                             const TputSecondApps* topApps = nullptr, REAL topLimit = 0.0f, bool showAll = false,
                             double avgDownBps = -1.0, double avgUpBps = -1.0, bool appsAreBytes = false) {
    if (alpha <= 0.02f) return;
    const BYTE a = (BYTE)ClampInt((int)lround(alpha * 255.0f), 0, 255);
    const int wanted = !topApps ? 0
        : (showAll ? (int)std::min<size_t>(topApps->all.size(), (size_t)kTputAllAppsMax)
                   : ClampInt(topApps->count, 0, kTputTopApps));
    const bool withAvg = avgDownBps >= 0.0 || avgUpBps >= 0.0;
    const REAL rateH = (withAvg ? 74 : 54) * s, rowH = 19 * s, gap = 12 * s;   // gap = clear space between card bottom and pointer
    // How many app rows fit between the content top and the pointer while the card stays above it.
    int appRows = wanted;
    if (wanted > 0) {
        const REAL maxH = cursorY - gap - (topLimit + 2 * s);
        const REAL chrome = rateH + 5 * s + 3 * s;
        appRows = ClampInt((int)floorf((maxH - chrome) / rowH), 0, wanted);
    }
    const REAL boxW = appRows > 0 ? (combined ? (showAll ? 214 : 190) * s : (showAll ? 228 : 204) * s)
                                  : (combined ? 168 * s : 196 * s);
    const REAL listTop = rateH + (appRows > 0 ? 5 * s : 0.0f);
    const REAL boxH = rateH + (appRows > 0 ? 5 * s + appRows * rowH + 3 * s : 0.0f);
    const REAL x = std::max(panel.X + 8 * s, std::min(cursorX - boxW / 2.0f, panel.GetRight() - boxW - 8 * s));
    const REAL y = std::max(topLimit + 2 * s, cursorY - gap - boxH);
    const REAL rad = RCtrl(s);
    FillRoundRect(g, x, y, boxW, boxH, rad, WithAlpha(pal.tooltipBg, a));
    StrokeRoundRect(g, x + 0.5f, y + 0.5f, boxW - 1.0f, boxH - 1.0f, rad, WithAlpha(pal.tooltipBorder, a), 1.0f);
    DrawTextIn(g, timeLabel, F.tiny, WithAlpha(pal.muted, a), x + 12 * s, y + 6 * s, boxW - 24 * s, 16 * s, StringAlignmentNear);
    if (withAvg) DrawTextIn(g, L"Peak", F.tiny, WithAlpha(pal.muted, a), x + 12 * s, y + 6 * s, boxW - 24 * s, 16 * s, StringAlignmentFar);
    const REAL cellW = boxW - 24 * s;
    if (combined) {
        DrawFittedText(g, FormatSpeed(downBps, set, false), F.bodyBold, WithAlpha(pal.text, a), x + 12 * s, y + 25 * s, cellW, 20 * s, StringAlignmentNear, 0.0f, 0.62f);
    } else {
        // Left: receive (down arrow + rate). Right: send (up arrow + rate). Both shrink to fit half the card.
        const REAL halfW = (cellW - 8 * s) / 2.0f;
        DrawArrowIcon(g, x + 17 * s, y + 35 * s, 9.5f * s, true, WithAlpha(pal.down, a), std::max((REAL)1.4f, 1.6f * s));
        DrawFittedText(g, FormatSpeed(downBps, set, false), F.bodyBold, WithAlpha(pal.text, a), x + 25 * s, y + 25 * s, halfW - 13 * s, 20 * s, StringAlignmentNear, 0.0f, 0.62f);
        const std::wstring ut = FormatSpeed(upBps, set, false);
        REAL ratio = 1.0f;
        const SizeF sz = MeasureText(g, ut, F.bodyBold);
        const REAL avail = halfW - 15 * s;
        if (sz.Width > avail && sz.Width > 0.0f) ratio = std::max(0.62f, avail / sz.Width);
        const REAL textW = (REAL)std::ceil(sz.Width * ratio) + 2 * s;
        const REAL sx0 = x + boxW - 12 * s - (15 * s + textW);
        DrawArrowIcon(g, sx0 + 5 * s, y + 35 * s, 9.5f * s, false, WithAlpha(pal.up, a), std::max((REAL)1.4f, 1.6f * s));
        DrawFittedText(g, ut, F.bodyBold, WithAlpha(pal.text, a), sx0 + 15 * s, y + 25 * s, textW, 20 * s, StringAlignmentNear, 0.0f, 0.62f);
    }
    if (withAvg) {
        // Second, quieter row: the hour's average rate under the peak shown above.
        const REAL ay = y + 51 * s;
        const std::wstring avgText = L"Avg";
        const REAL avgW = std::ceil(MeasureText(g, avgText, F.tiny).Width) + 2 * s;
        DrawTextIn(g, avgText, F.tiny, WithAlpha(pal.muted, a), x + 12 * s, ay, avgW, 16 * s, StringAlignmentNear);
        const REAL vx = x + 12 * s + avgW + 8 * s, vw = x + boxW - 12 * s - vx;
        const std::wstring ad = combined ? FormatSpeed(std::max(0.0, avgDownBps), set, false)
                                         : FormatSpeed(std::max(0.0, avgDownBps), set, false) + L"  \u00B7  " +
                                           FormatSpeed(std::max(0.0, avgUpBps), set, false);
        DrawFittedText(g, ad, F.tinyBold, WithAlpha(pal.muted, a), vx, ay, vw, 16 * s, StringAlignmentFar, 0.0f, 0.62f);
    }
    if (appRows <= 0) return;
    // Top apps of this second: separator, then name (left, ellipsized) and total rate (right).
    DrawHairline(g, x + 12 * s, y + rateH, boxW - 24 * s, WithAlpha(pal.hairline, a), std::max(1.0f, std::round(s)));
    const REAL rateW = std::min<REAL>(78 * s, cellW * 0.46f);
    for (int i = 0; i < appRows; i++) {
        const TputAppUse& u = showAll ? topApps->all[(size_t)i] : topApps->apps[i];
        const REAL ry = y + listTop + i * rowH;
        DrawTextIn(g, u.name, F.tiny, WithAlpha(pal.text, (BYTE)lround(a * 0.92f)), x + 12 * s, ry, cellW - rateW - 6 * s, rowH, StringAlignmentNear, true);
        // 60 s buckets carry per-second rates; 60 min / 24 h buckets carry the data used in that
        // minute / hour, so those rows are formatted as sizes instead of speeds.
        const std::wstring val = appsAreBytes ? FormatBytes((uint64_t)llround(std::max(0.0, u.downBps + u.upBps)))
                                              : FormatSpeed(u.downBps + u.upBps, set, false);
        DrawFittedText(g, val, F.tinyBold, WithAlpha(pal.muted, a),
                       x + boxW - 12 * s - rateW, ry, rateW, rowH, StringAlignmentFar, 0.0f, 0.62f);
    }
}

// Round 16 Top apps table columns: 1fr | share (200px) | download | upload | total (96px each).
struct TodayTableCols {
    REAL nameX = 0, nameW = 0, shareX = 0, shareW = 0, downX = 0, upX = 0, totalX = 0, numW = 0;
};
static TodayTableCols TodayTableColsFor(const RectF& view, REAL s) {
    TodayTableCols c;
    c.shareW = std::min<REAL>(200.0f * s, view.Width * 0.26f);
    c.numW = std::min<REAL>(96.0f * s, view.Width * 0.125f);
    c.nameX = view.X;
    c.nameW = std::max<REAL>(40.0f * s, view.Width - c.shareW - c.numW * 3.0f);
    c.shareX = view.X + c.nameW;
    c.downX = c.shareX + c.shareW;
    c.upX = c.downX + c.numW;
    c.totalX = c.upX + c.numW;
    return c;
}

// Flat table-style Top apps rows: 48px high, 1px top hairlines, no icons, names in the UI face,
// every number in the monospace face and right-aligned, and a 4px share bar (download mint +
// upload amber) on a surface track. Hover and selection are square fills, not rounded pills.
static void DrawTodayAppsTable(Graphics& g, const PopupLayout& L, const Palette& pal, const PopupFonts& F,
                               const Settings& set, float& scroll, float& targetScroll) {
    (void)set;
    const REAL s = L.s;
    const RectF& view = L.todayListView;
    const std::vector<AppRowView>& rows = L.todayApps;
    const REAL rowH = TodayAppRowH(s);
    const TodayTableCols col = TodayTableColsFor(view, s);
    int contentH = (int)std::ceil((REAL)rows.size() * rowH);
    float maxScroll = (float)std::max(0, contentH - (int)view.Height);
    targetScroll = ClampFloat(targetScroll, 0.0f, maxScroll);
    scroll = ClampFloat(scroll, 0.0f, maxScroll);

    if (rows.empty()) {
        DrawTextIn(g, L"No traffic recorded yet", F.body, pal.muted, view.X, view.Y, view.Width,
                   std::max<REAL>(44.0f * s, std::min<REAL>(view.Height, 64.0f * s)), StringAlignmentCenter, true);
        return;
    }

    uint64_t dayTotal = 0;
    for (const AppRowView& r : rows) dayTotal += r.periodFlow.Total();

    g.SetClip(RectF(view.X, view.Y, view.Width + 24.0f * s, view.Height));
    if (g_anim.rowHoverAlpha > 0.01f) {
        const REAL hy = view.Y - scroll + g_anim.rowHoverY;
        if (hy + rowH >= view.Y && hy <= view.GetBottom())
            FillRoundRect(g, view.X, hy, view.Width, rowH, 0.0f, MixColor(Color(0, 0, 0, 0), pal.surface2, ClampFloat(g_anim.rowHoverAlpha, 0.0f, 1.0f)));
    }
    REAL y = view.Y - scroll;
    for (const AppRowView& r : rows) {
        if (y + rowH > view.Y - 1 && y < view.GetBottom() + 1) {
            const bool sel = !g_selectedAppKey.empty() && r.key == g_selectedAppKey;
            if (sel) FillRoundRect(g, view.X, y, view.Width, rowH, 0.0f, pal.surface);
            FillRoundRect(g, view.X, y, view.Width, 1.0f, 0.0f, pal.hairline);

            // Name + quiet sub-line (transport, connection count, "Blocked" tag). No icon.
            const bool blocked = IsAppBlocked(r.key);
            const REAL nameY = y + 8.0f * s;
            DrawFittedText(g, r.displayName, F.bodyBold, blocked ? pal.muted : pal.text, col.nameX, nameY,
                           col.nameW - 16.0f * s, 20.0f * s, StringAlignmentNear, 0.0f, 0.72f);
            std::wstring sub = r.subLabel;
            if (r.activeConns > 0) {
                wchar_t cb[32];
                swprintf(cb, 32, L"%d conn%ls", r.activeConns, r.activeConns == 1 ? L"" : L"s");
                if (!sub.empty()) sub += L" \u00B7 ";
                sub += cb;
            }
            if (blocked) sub = sub.empty() ? std::wstring(L"Blocked") : (L"Blocked \u00B7 " + sub);
            if (!sub.empty())
                DrawFittedText(g, sub, F.tiny, blocked ? pal.warn : pal.faint, col.nameX, nameY + 19.0f * s,
                               col.nameW - 16.0f * s, 15.0f * s, StringAlignmentNear, 0.0f, 0.72f);

            // Share bar: 4px, split download / upload, on a surface track.
            const uint64_t tot = r.periodFlow.Total();
            const REAL barW = std::max<REAL>(20.0f * s, col.shareW - 28.0f * s), barH = 4.0f * s;
            const REAL bx = col.shareX, by = y + (rowH - barH) / 2.0f;
            FillRoundRect(g, bx, by, barW, barH, 2.0f * s, pal.surface);
            if (dayTotal > 0 && tot > 0) {
                REAL fw = std::min(barW, std::max<REAL>(2.0f * s, barW * (REAL)((double)tot / (double)dayTotal)));
                const REAL dw = fw * (REAL)((double)r.periodFlow.down / (double)tot);
                if (dw > 0.01f) FillRoundRect(g, bx, by, std::max<REAL>(2.0f * s, dw), barH, 2.0f * s, pal.down);
                if (fw - dw > 0.5f) FillRoundRect(g, bx + dw, by, std::max<REAL>(2.0f * s, fw - dw), barH, 2.0f * s, pal.up);
            }

            // Numbers: mono, right-aligned, tabular.
            const REAL numH = 20.0f * s, numY = y + (rowH - numH) / 2.0f, padR = 8.0f * s, cwNum = col.numW - padR;
            const std::wstring sDown = FormatBytes(r.periodFlow.down);
            const std::wstring sUp = FormatBytes(r.periodFlow.up);
            const std::wstring sTot = FormatBytes(tot);
            DrawFittedText(g, sDown, F.mono, tot > 0 ? pal.text : pal.faint, col.downX, numY, cwNum, numH, StringAlignmentFar, 0.0f, 0.62f);
            DrawFittedText(g, sUp, F.mono, tot > 0 ? pal.text : pal.faint, col.upX, numY, cwNum, numH, StringAlignmentFar, 0.0f, 0.62f);
            DrawFittedText(g, sTot, F.monoBold, pal.text, col.totalX, numY, cwNum, numH, StringAlignmentFar, 0.0f, 0.62f);
        }
        y += rowH;
    }
    g.ResetClip();
    DrawScrollbar(g, view, scroll, contentH, pal, s);
}

static void DrawTodayTab(Graphics& g, const PopupLayout& L, const Palette& pal, const PopupFonts& F, const Settings& set, const LiveInfo& live) {
    REAL s = L.s;
    int32_t today = LocalDayNow();
    Flow todayTotal = g_history.GetDayTotal(today);
    const REAL tz = 1.0f + std::max(0.0f, ClampFloat(TextScaleNow(), 1.0f, 1.5f) - 1.15f) * 0.6f;
    const REAL heroH = L.stats[0].Height;

    // --- Hero: live download | live upload | used today, divided by 1px hairlines -------------
    if (live.combined) {
        DrawFittedText(g, L"DATA RATE (EST.)", F.label, pal.muted, L.stats[0].X, L.stats[0].Y + 8.0f * s, L.stats[0].Width - 16.0f * s, 18.0f * s, StringAlignmentNear, 0.0f, 0.75f);
        DrawFittedText(g, FormatSpeed(live.downBps, set), F.numDisplay, pal.text, L.stats[0].X, L.stats[0].Y + 24.0f * s * tz,
                       L.stats[0].Width * 0.6f, 58.0f * s * tz, StringAlignmentNear, 0.0f, 0.5f);
        DrawLiveSparkline(g, RectF(L.stats[0].X + L.stats[0].Width * 0.62f, L.stats[0].Y + 34.0f * s * tz,
                                   L.stats[0].Width * 0.38f - 20.0f * s, 36.0f * s), live.sparkDown, CombinedSeriesColor(pal), s);
        DrawHairline(g, L.stats[1].X, L.stats[0].Y + 10.0f * s, 1.0f, pal.hairline, heroH - 20.0f * s);

        const RectF& c = L.stats[1];
        const REAL px = 16.0f * s, pr = 16.0f * s, barW = c.Width - px - pr;
        DrawTextIn(g, L"USED TODAY", F.label, pal.muted, c.X + px, c.Y + 8.0f * s, barW * 0.5f, 18.0f * s, StringAlignmentNear);
        DrawFittedText(g, FormatBytes(todayTotal.Total()), F.numStat, pal.text, c.X + px + barW * 0.5f, c.Y + 4.0f * s, barW * 0.5f, 26.0f * s, StringAlignmentFar, 0.0f, 0.62f);
        const REAL barY = c.Y + 40.0f * s, barH = 4.0f * s;
        FillRoundRect(g, c.X + px, barY, barW, barH, 2.0f * s, pal.surface);
        const uint64_t all = todayTotal.Total();
        if (all > 0) {
            const REAL fw = barW * (REAL)((double)todayTotal.down / (double)all);
            if (fw > 0.01f) FillRoundRect(g, c.X + px, barY, std::max<REAL>(2.0f * s, fw), barH, 2.0f * s, pal.down);
            if (barW - fw > 0.5f) FillRoundRect(g, c.X + px + fw, barY, std::max<REAL>(2.0f * s, barW - fw), barH, 2.0f * s, pal.up);
        }
        const REAL subY = barY + 12.0f * s;
        DrawFittedText(g, FormatBytes(todayTotal.down), F.monoSmall, pal.down, c.X + px, subY, barW * 0.5f, 18.0f * s, StringAlignmentNear, 0.0f, 0.66f);
        DrawFittedText(g, FormatBytes(todayTotal.up), F.monoSmall, pal.up, c.X + px + barW * 0.5f, subY, barW * 0.5f, 18.0f * s, StringAlignmentFar, 0.0f, 0.66f);
    } else {
        // Live download (display 40/48 mono) - label in the mint download colour.
        {
            const RectF& c = L.stats[0];
            DrawFittedText(g, L"DOWNLOAD", F.label, pal.down, c.X, c.Y + 8.0f * s, c.Width - 20.0f * s, 18.0f * s, StringAlignmentNear, 0.0f, 0.75f);
            DrawFittedText(g, FormatSpeed(live.downBps, set), F.numDisplay, pal.text, c.X, c.Y + 24.0f * s * tz,
                           c.Width - 20.0f * s, 58.0f * s * tz, StringAlignmentNear, 0.0f, 0.46f);
        }
        // Live upload (title 28/48 mono) - label in amber.
        {
            DrawHairline(g, L.stats[1].X, L.stats[1].Y + 10.0f * s, 1.0f, pal.hairline, heroH - 20.0f * s);
            const RectF& c = L.stats[1];
            const REAL px = 16.0f * s;
            DrawFittedText(g, L"UPLOAD", F.label, pal.up, c.X + px, c.Y + 8.0f * s, c.Width - px - 16.0f * s, 18.0f * s, StringAlignmentNear, 0.0f, 0.75f);
            DrawFittedText(g, FormatSpeed(live.upBps, set), F.numTitle, pal.text, c.X + px, c.Y + 36.0f * s * tz,
                           c.Width - px - 12.0f * s, 46.0f * s * tz, StringAlignmentNear, 0.0f, 0.46f);
        }
        // Used today: total on the right of the label, then one 4px combined split bar.
        {
            DrawHairline(g, L.stats[2].X, L.stats[2].Y + 10.0f * s, 1.0f, pal.hairline, heroH - 20.0f * s);
            const RectF& c = L.stats[2];
            const REAL px = 16.0f * s, pr = 0.0f, barW = c.Width - px - pr;
            DrawTextIn(g, L"USED TODAY", F.label, pal.muted, c.X + px, c.Y + 8.0f * s, barW * 0.42f, 18.0f * s, StringAlignmentNear);
            DrawFittedText(g, FormatBytes(todayTotal.Total()), F.numStat, pal.text, c.X + px + barW * 0.42f, c.Y + 4.0f * s, barW * 0.58f, 26.0f * s, StringAlignmentFar, 0.0f, 0.62f);
            const REAL barY = c.Y + 40.0f * s, barH = 4.0f * s;
            FillRoundRect(g, c.X + px, barY, barW, barH, 2.0f * s, pal.surface);
            const uint64_t all = todayTotal.Total();
            if (all > 0) {
                // Split bar: download (accent/mint) then upload (amber), in proportion to bytes.
                const REAL fw = barW * (REAL)((double)todayTotal.down / (double)all);
                if (fw > 0.01f) FillRoundRect(g, c.X + px, barY, std::max<REAL>(2.0f * s, fw), barH, 2.0f * s, pal.down);
                if (barW - fw > 0.5f) FillRoundRect(g, c.X + px + fw, barY, std::max<REAL>(2.0f * s, barW - fw), barH, 2.0f * s, pal.up);
            }
            const REAL subY = barY + 12.0f * s;
            DrawFittedText(g, FormatBytes(todayTotal.down), F.monoSmall, pal.down, c.X + px, subY, barW * 0.5f, 18.0f * s, StringAlignmentNear, 0.0f, 0.66f);
            DrawFittedText(g, FormatBytes(todayTotal.up), F.monoSmall, pal.up, c.X + px + barW * 0.5f, subY, barW * 0.5f, 18.0f * s, StringAlignmentFar, 0.0f, 0.66f);
        }
    }

    // --- Throughput: coloured labels above a flat plot, range tabs right-aligned -------------
    DrawThroughputLegend(g, L.todayCard.X, L.todayCard.Y, live.combined, pal, F, s);
    DrawTextTabs(g, L.todayRangeOuter, {L.todayRange[0], L.todayRange[1], L.todayRange[2]},
                 {L"60 s", L"60 min", L"24 h"}, g_anim.todayRangePos, g_todayRange, kTodayRangeHits, pal, F.bodyBold, F.body, s);

    const int range = ClampInt(g_todayRange, 0, kTodayRangeCount - 1);
    const int count = TodayRangeCount(range);
    std::vector<double> down((size_t)count, 0.0), up((size_t)count, 0.0);
    std::vector<double> avgDown, avgUp;   // 24 h only: hourly averages, shown in the hover card under the peak
    if (range == 0) {
        for (int i = 0; i < count; i++) { down[(size_t)i] = live.tputDown[i]; up[(size_t)i] = live.tputUp[i]; }
    } else {
        SYSTEMTIME stNow; GetLocalTime(&stNow);
        const int32_t nowDay = LocalDayFromSystemTime(stNow);
        std::vector<Flow> flows;
        if (range == 1) {
            const int64_t endKey = (int64_t)nowDay * 1440 + stNow.wHour * 60 + stNow.wMinute;
            flows = g_history.GetRecentMinutes(endKey, count);
        } else {
            flows = g_history.GetDayHours(nowDay);
        }
        if ((int)flows.size() < count) flows.resize((size_t)count);
        if (range == 2) {
            // 24 h: the graph plots each hour's peak rate, so short bursts keep their real speed;
            // the hourly average is kept alongside for the hover card.
            FillDayHourRates(flows, g_history.GetDayHourPeaks(nowDay), g_history.GetDayFiveMinutes(nowDay), down, up);
            avgDown.assign((size_t)count, 0.0); avgUp.assign((size_t)count, 0.0);
            for (int i = 0; i < count; i++) {
                avgDown[(size_t)i] = (double)flows[(size_t)i].down / 3600.0;
                avgUp[(size_t)i] = (double)flows[(size_t)i].up / 3600.0;
            }
        } else {
            const double secs = TodayRangeBucketSeconds(range);
            for (int i = 0; i < count; i++) {
                down[(size_t)i] = (double)flows[(size_t)i].down / secs;
                up[(size_t)i] = (double)flows[(size_t)i].up / secs;
            }
        }
    }
    const int hoverCount = count;
    int active = (g_hoverBucket >= 0 && g_hoverBucket < hoverCount) ? g_hoverBucket
               : ((g_pinnedBucket >= 0 && g_pinnedBucket < hoverCount) ? g_pinnedBucket : -1);
    const std::vector<std::pair<REAL, std::wstring>> ticks = TodayGraphTicks(range);
    const double axisMax = DrawSeriesGraph(g, L.todayPlot, down.data(), up.data(), count, live.combined,
                                           active, g_anim.hoverAlpha, TodayRangeSpanLabel(range), pal, F, set, s, &ticks);
    if (axisMax <= 0.0) {
        std::wstring idleText;
        if (g_paused.load()) idleText = L"Paused";
        else if (!live.connected) idleText = L"Waiting for a connection";
        else idleText = std::wstring(L"No traffic in the last ") + TodayRangeSpanLabel(range);
        DrawTextIn(g, idleText, F.body, pal.muted, L.todayPlot.X + 10 * s, L.todayPlot.Y + 12 * s,
                   L.todayPlot.Width - 20 * s, 20 * s, StringAlignmentCenter);
    }
    if (active >= 0 && g_anim.hoverAlpha > 0.02f) {
        const std::wstring when = TodayRangeBucketLabel(range, active, count);
        const TputSecondApps* apps = range == 0 ? &live.tputApps[active] : nullptr;
        const bool showAll = range == 0 && g_pinnedBucket >= 0 && active == g_pinnedBucket;
        const bool hasAvg = range == 2 && active < (int)avgDown.size() && active < (int)avgUp.size();
        // 60 min and 24 h: name the apps that moved the data in the hovered bucket.
        TputSecondApps bucketApps;
        bool appsAreBytes = false;
        if (range != 0) {
            std::vector<AppUseAmount> list;
            if (range == 1) {
                SYSTEMTIME stH; GetLocalTime(&stH);
                const int64_t nowMin = (int64_t)LocalDayFromSystemTime(stH) * 1440 + stH.wHour * 60 + stH.wMinute;
                list = GetMinuteTopApps(nowMin - (count - 1 - active), kTputTopApps);
            } else {
                list = g_appStore.TopAppsForHour(today, active, kTputTopApps);
            }
            int n = 0;
            for (const AppUseAmount& a : list) {
                if (n >= kTputTopApps) break;
                TputAppUse u;
                u.name = a.name; u.isService = a.isService; u.downBps = a.down; u.upBps = a.up;
                bucketApps.apps[n++] = std::move(u);
            }
            bucketApps.count = n;
            if (n > 0) { apps = &bucketApps; appsAreBytes = true; }
        }
        DrawRateHoverTip(g, L.todayCard, g_hoverCursorX, g_hoverCursorY, g_anim.hoverAlpha, when,
                         down[(size_t)active], up[(size_t)active], live.combined, pal, F, set, s,
                         apps, L.contentY, showAll,
                         hasAvg ? avgDown[(size_t)active] : -1.0, hasAvg ? avgUp[(size_t)active] : -1.0,
                         appsAreBytes);
    }

    // --- Top apps / hourly breakdown: flat section opened by a 1px hairline -------------------
    FillRoundRect(g, L.todayListCard.X, L.todayListCard.Y, L.todayListCard.Width, 1.0f, 0.0f, pal.hairline);
    DrawTextIn(g, g_todaySubView == 1 ? L"Top apps today" : L"Hourly breakdown", F.title, pal.text, L.todayListCard.X,
               L.todayListCard.Y + 10 * s, 220 * s, 22 * s, StringAlignmentNear);
    static const HitId kTodaySubHits[2] = {HIT_TODAY_SUB_1, HIT_TODAY_SUB_0};
    // "By app" (sub view 1) sits on the left, "By hour" (sub view 0) on the right.
    DrawTextTabs(g, L.todaySubOuter, {L.todaySub1, L.todaySub0}, {L"By app", L"By hour"},
                 1.0f - g_anim.todaySubPos, 1 - g_todaySubView, kTodaySubHits, pal, F.bodyBold, F.body, s);

    const RectF& view = L.todayListView;
    if (g_todaySubView == 1) {
        const TodayTableCols col = TodayTableColsFor(view, s);
        const REAL headH = 16.0f * s, headY = view.Y - 24.0f * s, padR = 8.0f * s;
        DrawTextIn(g, L"APP", F.label, pal.muted, col.nameX, headY, col.nameW, headH, StringAlignmentNear);
        DrawTextIn(g, L"SHARE", F.label, pal.muted, col.shareX, headY, col.shareW, headH, StringAlignmentNear);
        DrawTextIn(g, L"DOWNLOAD", F.label, pal.muted, col.downX, headY, col.numW - padR, headH, StringAlignmentFar, true);
        DrawTextIn(g, L"UPLOAD", F.label, pal.muted, col.upX, headY, col.numW - padR, headH, StringAlignmentFar, true);
        DrawTextIn(g, L"TOTAL", F.label, pal.muted, col.totalX, headY, col.numW - padR, headH, StringAlignmentFar, true);
        DrawTodayAppsTable(g, L, pal, F, set, g_anim.scrollToday, g_anim.targetScrollToday);
        return;
    }

    const REAL rowH = TodayHourRowH(s);
    int contentH = (int)std::ceil((REAL)L.todayRows.size() * rowH);
    float maxScroll = (float)std::max(0, contentH - (int)view.Height);
    g_anim.targetScrollToday = ClampFloat(g_anim.targetScrollToday, 0.0f, maxScroll);
    g_anim.scrollToday = ClampFloat(g_anim.scrollToday, 0.0f, maxScroll);
    if (L.todayRows.empty()) {
        DrawTextIn(g, L"No traffic recorded yet", F.body, pal.muted, view.X, view.Y, view.Width,
                   std::max<REAL>(44.0f * s, std::min<REAL>(view.Height, 64.0f * s)), StringAlignmentCenter, true);
    } else {
        std::vector<Flow> hours = g_history.GetDayHours(today);
        uint64_t peakHour = 0; for (int h : L.todayRows) peakHour = std::max(peakHour, hours[h].Total());
        g.SetClip(RectF(view.X, view.Y, view.Width + 24.0f * s, view.Height));
        DrawListRowHover(g, view, g_anim.scrollToday, g_anim.rowHoverY, g_anim.rowHoverAlpha, rowH, pal, s);
        REAL y = view.Y - g_anim.scrollToday;
        for (int h : L.todayRows) {
            if (y + rowH > view.Y - 1 && y < view.GetBottom() + 1) {
                FillRoundRect(g, view.X, y, view.Width, 1.0f, 0.0f, pal.hairline);
                DrawFittedText(g, RangeLabel(h * 60, h * 60 + 60), F.mono, pal.muted, view.X, y, view.Width * 0.22f, rowH, StringAlignmentNear, 0.0f, 0.72f);
                DrawRowActivityBar(g, view.X + view.Width * 0.24f, y + rowH / 2.0f, view.Width * 0.16f, 4.0f * s, hours[h], peakHour, live.combined, pal);
                if (live.combined) {
                    DrawFittedText(g, FormatBytes(hours[h].Total()), F.monoBold, pal.text, view.X + view.Width * 0.42f, y, view.Width * 0.56f, rowH, StringAlignmentFar, 0.0f, 0.62f);
                } else {
                    DrawFittedText(g, FormatBytes(hours[h].down), F.mono, pal.text, view.X + view.Width * 0.42f, y, view.Width * 0.19f, rowH, StringAlignmentFar, 0.0f, 0.62f);
                    DrawFittedText(g, FormatBytes(hours[h].up), F.mono, pal.text, view.X + view.Width * 0.61f, y, view.Width * 0.19f, rowH, StringAlignmentFar, 0.0f, 0.62f);
                    DrawFittedText(g, FormatBytes(hours[h].Total()), F.monoBold, pal.text, view.X + view.Width * 0.80f, y, view.Width * 0.18f, rowH, StringAlignmentFar, 0.0f, 0.62f);
                }
            }
            y += rowH;
        }
        g.ResetClip();
        DrawScrollbar(g, view, g_anim.scrollToday, contentH, pal, s);
    }
}

// X positions + short date labels under the inspector's daily trend chart: 3 labels for 7 days,
// 5 for 30 days (first day on the left, today on the right).
static std::vector<std::pair<REAL, std::wstring>> AppTrendAxisLabels(int32_t endDay, int count) {
    std::vector<std::pair<REAL, std::wstring>> out;
    if (count <= 0) return out;
    if (count == 1) { out.push_back({0.5f, FormatDayShort(endDay)}); return out; }
    const int steps = count >= 30 ? 4 : 2;
    for (int i = 0; i <= steps; i++) {
        const REAL pos = (REAL)i / (REAL)steps;
        const int back = (int)llround((double)(count - 1) * (1.0 - (double)pos));
        out.push_back({pos, FormatDayShort(endDay - back)});
    }
    return out;
}

static void DrawAppsTab(Graphics& g, const PopupLayout& L, const Palette& pal, const PopupFonts& F, const Settings& set) {
    REAL s = L.s;
    int32_t today = LocalDayNow();

    if (L.showGrantBanner) {
        // Round 19 flat notice: quiet surface fill, a thin warning-coloured spine on the left, no gradient.
        FillRoundRect(g, L.grantBanner.X, L.grantBanner.Y, L.grantBanner.Width, L.grantBanner.Height, RCtrl(s), pal.surface2);
        FillRoundRect(g, L.grantBanner.X, L.grantBanner.Y + 6 * s, 3.0f * s, L.grantBanner.Height - 12 * s, 1.5f * s, pal.accentWarm);
        if (L.grantNeedsRelogon) {
            DrawTextIn(g, L"Performance Log Users granted. Sign out and back in to start per-app byte tracking (live sockets shown below).",
                       F.small, pal.text, L.grantBanner.X + 12 * s, L.grantBanner.Y, L.grantBanner.Width - 24 * s, L.grantBanner.Height, StringAlignmentNear, true);
        } else {
            std::wstring bannerText;
            const wchar_t* btnText = L"Grant Access";
            if (L.grantIsRetry) {
                WCHAR buf[128];
                swprintf(buf, 128, L"Per-app byte tracking could not start (Windows error %lu).", (unsigned long)g_etwLastError.load());
                bannerText = buf;
                btnText = L"Retry";
            } else {
                bannerText = L"Per-app byte tracking needs ETW permission (live sockets shown below).";
            }
            DrawTextIn(g, bannerText,
                       F.small, pal.text, L.grantBanner.X + 12 * s, L.grantBanner.Y, L.grantBtn.X - L.grantBanner.X - 20 * s, L.grantBanner.Height, StringAlignmentNear, true);
            const float gHover = g_anim.hover[HIT_APP_GRANT];
            Color gb = MixColor(pal.accent, pal.accentWarm, gHover * 0.35f);
            FillRoundRect(g, L.grantBtn.X, L.grantBtn.Y, L.grantBtn.Width, L.grantBtn.Height, RCtrl(s), gb);
            DrawTextIn(g, btnText, F.smallBold, pal.onAccent, L.grantBtn.X, L.grantBtn.Y, L.grantBtn.Width, L.grantBtn.Height, StringAlignmentCenter);
        }
    }

    // Round 19 flat controls: plain text tabs with a 2px accent underline, like the Today tab.
    static const HitId kFltHits[3] = {HIT_APP_FLT_0, HIT_APP_FLT_1, HIT_APP_FLT_2};
    DrawTextTabs(g, L.appFilterOuter, {L.appFilters[0], L.appFilters[1], L.appFilters[2]},
                 {L"All", L"Apps", L"Services"}, g_anim.appFilterPos, (int)g_appFilter, kFltHits, pal, F.smallBold, F.small, s);
    static const HitId kTfHits[4] = {HIT_APP_TF_0, HIT_APP_TF_1, HIT_APP_TF_2, HIT_APP_TF_3};
    DrawTextTabs(g, L.appTfOuter, {L.appTfs[0], L.appTfs[1], L.appTfs[2], L.appTfs[3]},
                 {L"Live", L"1H", L"Today", L"30D"}, g_anim.appTfPos, (int)g_appTimeframe, kTfHits, pal, F.smallBold, F.small, s);
    if (L.appLimOuter.Width > 0) {
        static const HitId kLimHits[4] = {HIT_APP_LIM_0, HIT_APP_LIM_1, HIT_APP_LIM_2, HIT_APP_LIM_3};
        DrawTextIn(g, L"SHOW", F.tinyBold, pal.faint, L.appLimOuter.X, L.appFilters[0].Y,
                   std::max<REAL>(0.0f, L.appLims[0].X - L.appLimOuter.X - 4 * s), L.appFilters[0].Height, StringAlignmentNear, true);
        DrawTextTabs(g, L.appLimOuter, {L.appLims[0], L.appLims[1], L.appLims[2], L.appLims[3]},
                     {L"All", L"10", L"25", L"50"}, g_anim.appLimitPos, AppLimitIndex(g_appLimit), kLimHits, pal, F.smallBold, F.small, s);
    }

    if (L.hasInspector) {
        DrawBentoCard(g, L.appInspCard, pal, s);
        AppRowView info{};
        const bool haveInfo = g_appStore.GetAppInfo(g_selectedAppKey, &info, today);
        if (haveInfo) {
            const int trendDays = g_appTrendDays == 30 ? 30 : 7;
            std::vector<Flow> days = g_appStore.GetAppRecentDays(g_selectedAppKey, today, trendDays);
            Flow trendTotal;
            for (const Flow& f : days) { trendTotal.down += f.down; trendTotal.up += f.up; }
            bool any = false; for (const Flow& f : days) if (f.Total() > 0) { any = true; break; }
            // Title shrinks to fit the room left of the flow summary so the two never collide on a narrow window.
            const REAL inspSumW = FlowSummaryWidth(g, trendTotal, true, false, F, s);
            const REAL inspTitleX = L.appInspCard.X + 14 * s;
            const REAL inspTitleW = std::max<REAL>(40 * s, (L.appInspClose.X - 10 * s - inspSumW - 8 * s) - inspTitleX);
            DrawFittedText(g, info.displayName + (trendDays == 30 ? L"  \u00B7  30-day trend" : L"  \u00B7  7-day trend"), F.title, pal.text,
                           inspTitleX, L.appInspCard.Y + 9 * s, inspTitleW, 22 * s, StringAlignmentNear, 0.0f, 0.62f);
            DrawFlowSummary(g, L.appInspClose.X - 10 * s, L.appInspCard.Y + 9 * s, 22 * s, trendTotal, true, false, pal, F, s);
            DrawTextIn(g, L"DAILY USAGE", F.tinyBold, pal.faint, L.appInspCard.X + 14 * s, L.appInspCard.Y + 34 * s,
                       L.appTrendOuter.X - 10 * s - (L.appInspCard.X + 14 * s), 24 * s, StringAlignmentNear, true);
            static const HitId kTrendHits[2] = {HIT_APP_TREND_7, HIT_APP_TREND_30};
            DrawTextTabs(g, L.appTrendOuter, {L.appTrend[0], L.appTrend[1]}, {L"7D", L"30D"},
                         g_anim.appTrendPos, trendDays == 30 ? 1 : 0, kTrendHits, pal, F.smallBold, F.small, s);
            if (any) {
                // Graph view of the daily bytes; hovering a day shows its receive / send / total card.
                DrawDailyUsageGraph(g, L.appInspPlot, days, g_hoverBucket, g_anim.hoverAlpha, g_anim.appChartReveal, pal, F, s);
                if (g_hoverBucket >= 0 && g_hoverBucket < (int)days.size() && g_anim.hoverAlpha > 0.02f) {
                    const int32_t hoverDay = today - (trendDays - 1 - g_hoverBucket);
                    DrawTrendHoverTip(g, L.appInspCard, g_hoverCursorX, g_hoverCursorY, g_anim.hoverAlpha,
                                      DayLabelWithHint(hoverDay, today), days[(size_t)g_hoverBucket], pal, F, s);
                }
            } else {
                const std::wstring none = L"No daily bytes recorded in the last " + std::to_wstring(trendDays) + L" days";
                DrawEmptyState(g, L.appInspPlot, none, L"", pal, F, s);
            }
            DrawAxisLabels(g, RectF(L.appInspPlot.X, L.appInspPlot.GetBottom() + 2 * s, L.appInspPlot.Width, 13 * s),
                           AppTrendAxisLabels(today, trendDays), F.tiny, pal.faint, s);
        } else {
            DrawTextIn(g, L"App is no longer tracked", F.title, pal.muted,
                       L.appInspCard.X + 14 * s, L.appInspCard.Y + 9 * s, L.appInspCard.Width * 0.62f, 22 * s, StringAlignmentNear, true);
        }
        DrawIconBtn(g, L.appInspClose, g_anim.hover[HIT_APP_INSP_CLOSE], g_anim.press[HIT_APP_INSP_CLOSE], pal, s);
        DrawCloseIcon(g, L.appInspClose.X + L.appInspClose.Width / 2.0f, L.appInspClose.Y + L.appInspClose.Height / 2.0f, 8 * s, pal.muted, 1.4f * s);
    }

    DrawBentoCard(g, L.appListCard, pal, s);
    bool liveMode = g_appTimeframe == AppTimeframe::Live;
    // In Live mode the default sort (Speed) is the live rate total, shown as active on the
    // TODAY column; clicking it switches to (and then toggles) the today-bytes sort.
    const bool totalColActive = g_appSort == AppSort::Total || (liveMode && g_appSort == AppSort::Speed);
    // Round 19 table header: small caps in muted text, the active sort column in the accent
    // colour with a plain triangle; the ACTIVITY caption stays quiet.
    auto colColor = [&](bool active, HitId hid) -> Color {
        if (active) return pal.accentWarm;
        return MixColor(pal.muted, pal.text, g_anim.hover[hid] * 0.85f);
    };
    auto sortLabel = [&](const std::wstring& base, bool active) -> std::wstring {
        if (!active) return base;
        return base + (g_appSortAsc ? L" \u25B2" : L" \u25BC");
    };
    DrawFittedText(g, sortLabel(L"APP / SERVICE", g_appSort == AppSort::Name), F.label, colColor(g_appSort == AppSort::Name, HIT_APP_SORT_NAME), L.appColName.X, L.appColName.Y, L.appColName.Width, L.appColName.Height, StringAlignmentNear, 0.0f, 0.7f);
    DrawFittedText(g, L"ACTIVITY", F.tinyBold, pal.faint, L.appListView.X + L.appListView.Width * 0.39f, L.appColName.Y, L.appListView.Width * 0.10f, L.appColName.Height, StringAlignmentNear, 0.0f, 0.7f);
    DrawFittedText(g, sortLabel(liveMode ? L"DOWN/S" : L"DOWNLOAD", g_appSort == AppSort::Download), F.label, colColor(g_appSort == AppSort::Download, HIT_APP_SORT_DOWN), L.appColDown.X, L.appColDown.Y, L.appColDown.Width, L.appColDown.Height, StringAlignmentFar, 0.0f, 0.62f);
    DrawFittedText(g, sortLabel(liveMode ? L"UP/S" : L"UPLOAD", g_appSort == AppSort::Upload), F.label, colColor(g_appSort == AppSort::Upload, HIT_APP_SORT_UP), L.appColUp.X, L.appColUp.Y, L.appColUp.Width, L.appColUp.Height, StringAlignmentFar, 0.0f, 0.62f);
    DrawFittedText(g, sortLabel(liveMode ? L"TODAY" : L"TOTAL", totalColActive), F.label, colColor(totalColActive, HIT_APP_SORT_TOTAL), L.appColTotal.X, L.appColTotal.Y, L.appColTotal.Width, L.appColTotal.Height, StringAlignmentFar, 0.0f, 0.7f);
    DrawHairline(g, L.appListView.X, L.appColName.GetBottom() + 3 * s, L.appListView.Width, pal.hairlineBright, std::max(1.0f, std::round(s)));

    DrawAppListRows(g, L.appListView, g_anim.scrollApps, g_anim.targetScrollApps, L.appRows, liveMode, g_selectedAppKey, pal, F, set, s);
}

static void DrawDailyTab(Graphics& g, const PopupLayout& L, const Palette& pal, const PopupFonts& F, const Settings& set, bool combined) {
    REAL s = L.s;
    int32_t today = LocalDayNow();
    Flow selTotal = g_history.GetDayTotal(L.selectedDay);

    DrawBentoCard(g, L.dailyCard, pal, s);
    REAL tx = L.dailyCard.X + 16 * s, ty = L.dailyCard.Y + 11 * s;
    std::wstring dayTitle = FormatDayLong(L.selectedDay);
    // Keep the date clear of the right-aligned flow summary; shrink slightly when the window is narrow or the text large.
    const REAL sumW = FlowSummaryWidth(g, selTotal, true, combined, F, s);
    const REAL sumLeft = L.dailyCard.GetRight() - 16 * s - sumW;
    REAL maxTitleW = ClampFloat(sumLeft - tx - 12 * s, 60 * s, L.dailyCard.Width * 0.62f);
    REAL titleW = std::ceil(MeasureText(g, dayTitle, F.title).Width);
    if (titleW > maxTitleW && titleW > 0.0f) {
        Font titleFont = MakeResizedFont(g, F.title, std::max(6.0f, F.title.GetSize() * std::max(0.66f, maxTitleW / titleW)));
        titleW = std::ceil(MeasureText(g, dayTitle, titleFont).Width);
    }
    DrawFittedText(g, dayTitle, F.title, pal.text, tx, ty, maxTitleW, 22 * s, StringAlignmentNear, 0.0f, 0.66f);
    if (L.selectedDay == today || L.selectedDay == today - 1) {
        std::wstring hint = L.selectedDay == today ? L"Today" : L"Yesterday";
        REAL tw = std::min(titleW, maxTitleW);
        REAL pw = std::ceil(MeasureText(g, hint, F.tinyBold).Width) + 14 * s;
        if (tx + tw + 9 * s + pw <= sumLeft - 4 * s) {
            RectF pill(tx + tw + 9 * s, ty + 2 * s, pw, 18 * s);
            FillRoundRect(g, pill.X, pill.Y, pill.Width, pill.Height, 9 * s, pal.accentSoft);
            DrawTextIn(g, hint, F.tinyBold, pal.accentWarm, pill.X, pill.Y, pill.Width, pill.Height, StringAlignmentCenter);
        }
    }
    DrawFlowSummary(g, L.dailyCard.GetRight() - 16 * s, ty, 22 * s, selTotal, true, combined, pal, F, s);

    std::vector<Flow> hours = g_history.GetDayHours(L.selectedDay);
    DrawMirroredChart(g, L.dailyPlot, hours, pal, F, g_hoverBucket, g_anim.chartReveal, s, 18 * s, combined);
    bool any = false; for (const Flow& f : hours) if (f.Total() > 0) { any = true; break; }
    if (!any) DrawEmptyState(g, L.dailyPlot, L"No traffic recorded on this day", L"Select any recorded day below to inspect its hourly curve.", pal, F, s);
    DrawAxisLabels(g, L.dailyLabels, {{0.0f, L"00:00"}, {0.25f, L"06:00"}, {0.5f, L"12:00"}, {0.75f, L"18:00"}, {1.0f, L"24:00"}}, F.tiny, pal.faint, s);
    if (g_hoverBucket >= 0 && g_hoverBucket < 24 && g_anim.hoverAlpha > 0.02f) {
        DrawHoverTip(g, L.dailyCard, g_hoverCursorX, g_hoverCursorY, g_anim.hoverAlpha, RangeLabel(g_hoverBucket * 60, g_hoverBucket * 60 + 60), hours[g_hoverBucket], combined, pal, F, s);
    }

    DrawBentoCard(g, L.dailyListCard, pal, s);
    wchar_t subBuf[96];
    if (g_dailySubView == 1) swprintf(subBuf, 96, L"Apps on %ls", FormatDayShort(L.selectedDay).c_str());
    else {
        swprintf(subBuf, 96, L"Daily history  \u00B7  %d day%ls", (int)L.dailyDays.size(), L.dailyDays.size() == 1 ? L"" : L"s");
        if (g_historyImportedDays.load() > 0) wcscat(subBuf, L"  \u00B7  Windows import");
    }
    DrawFittedText(g, subBuf, F.title, pal.text, L.dailyListCard.X + 16 * s, L.dailyListCard.Y + 11 * s,
                   std::max<REAL>(60 * s, L.dailyRangeOuter.X - 12 * s - (L.dailyListCard.X + 16 * s)), 22 * s, StringAlignmentNear, 0.0f, 0.72f);

    static const HitId kDailyRangeHits[4] = {HIT_DAILY_7, HIT_DAILY_30, HIT_DAILY_90, HIT_DAILY_ALL};
    DrawTextTabs(g, L.dailyRangeOuter, {L.dailyRange[0], L.dailyRange[1], L.dailyRange[2], L.dailyRange[3]},
                 {L"7D", L"30D", L"90D", L"All"}, g_anim.dailyRangePos, DailyRangeIndex(g_dailyRange), kDailyRangeHits, pal, F.smallBold, F.small, s);
    static const HitId kDailySubHits[2] = {HIT_DAILY_SUB_0, HIT_DAILY_SUB_1};
    DrawTextTabs(g, L.dailySubOuter, {L.dailySub0, L.dailySub1}, {L"Days", L"Apps"}, g_anim.dailySubPos, g_dailySubView, kDailySubHits, pal, F.smallBold, F.small, s);

    const RectF& view = L.dailyListView;
    REAL headY = L.dailyListCard.Y + 41.0f * s, headH = 18.0f * s;
    if (g_dailySubView == 1) {
        // Same flat table header as the Apps tab: quiet small caps, strong hairline below.
        DrawFittedText(g, L"APP / SERVICE", F.label, pal.muted, view.X, headY, view.Width * 0.36f, headH, StringAlignmentNear, 0.0f, 0.7f);
        DrawFittedText(g, L"SHARE", F.tinyBold, pal.faint, view.X + view.Width * 0.37f, headY, view.Width * 0.12f, headH, StringAlignmentNear, 0.0f, 0.7f);
        DrawFittedText(g, L"DOWNLOAD", F.label, pal.muted, view.X + view.Width * 0.50f, headY, view.Width * 0.16f, headH, StringAlignmentFar, 0.0f, 0.7f);
        DrawFittedText(g, L"UPLOAD", F.label, pal.muted, view.X + view.Width * 0.66f, headY, view.Width * 0.16f, headH, StringAlignmentFar, 0.0f, 0.7f);
        DrawFittedText(g, L"TOTAL", F.label, pal.muted, view.X + view.Width * 0.82f, headY, view.Width * 0.18f, headH, StringAlignmentFar, 0.0f, 0.7f);
        DrawHairline(g, view.X, headY + headH + 1 * s, view.Width, pal.hairlineBright, std::max(1.0f, std::round(s)));
        if (L.dailyApps.empty())
            DrawEmptyState(g, view, L"No per-app data for this day",
                           g_historyImportedDays.load() > 0 ? L"Per-app usage is recorded live only; days imported from Windows have just the daily total."
                                                            : L"Apps and Windows services appear as they transfer data.", pal, F, s);
        else
            DrawAppListRows(g, view, g_anim.scrollDaily, g_anim.targetScrollDaily, L.dailyApps, false, g_selectedAppKey, pal, F, set, s);
        return;
    }

    DrawFittedText(g, L"DATE", F.label, pal.muted, view.X, headY, view.Width * (combined ? 0.5f : 0.34f), headH, StringAlignmentNear, 0.0f, 0.7f);
    if (combined) DrawFittedText(g, L"DATA", F.label, pal.muted, view.X + view.Width * 0.5f, headY, view.Width * 0.5f, headH, StringAlignmentFar, 0.0f, 0.7f);
    else {
        DrawFittedText(g, L"ACTIVITY", F.tinyBold, pal.faint, view.X + view.Width * 0.35f, headY, view.Width * 0.13f, headH, StringAlignmentNear, 0.0f, 0.7f);
        DrawFittedText(g, L"DOWNLOAD", F.label, pal.muted, view.X + view.Width * 0.50f, headY, view.Width * 0.17f, headH, StringAlignmentFar, 0.0f, 0.7f);
        DrawFittedText(g, L"UPLOAD", F.label, pal.muted, view.X + view.Width * 0.67f, headY, view.Width * 0.16f, headH, StringAlignmentFar, 0.0f, 0.7f);
        DrawFittedText(g, L"TOTAL", F.label, pal.muted, view.X + view.Width * 0.83f, headY, view.Width * 0.17f, headH, StringAlignmentFar, 0.0f, 0.7f);
    }
    DrawHairline(g, view.X, headY + headH + 1 * s, view.Width, pal.hairlineBright, std::max(1.0f, std::round(s)));

    const REAL rowH = PeriodRowH(s);
    const REAL numH = std::max<REAL>(20.0f * s, std::ceil(F.monoBold.GetHeight(&g)));
    int contentH = (int)std::ceil((REAL)L.dailyDays.size() * rowH), viewH = (int)view.Height;
    if (!L.dailyDays.empty() && g_dailyScrolledDay != L.selectedDay) {
        g_dailyScrolledDay = L.selectedDay;
        auto it = std::find(L.dailyDays.begin(), L.dailyDays.end(), L.selectedDay);
        if (it != L.dailyDays.end()) {
            float top = (float)(it - L.dailyDays.begin()) * rowH, bottom = top + rowH;
            if (top < g_anim.targetScrollDaily) g_anim.targetScrollDaily = top;
            else if (bottom > g_anim.targetScrollDaily + viewH) g_anim.targetScrollDaily = bottom - viewH;
        }
    }
    float maxScroll = (float)std::max(0, contentH - viewH);
    g_anim.targetScrollDaily = ClampFloat(g_anim.targetScrollDaily, 0.0f, maxScroll);
    g_anim.scrollDaily = ClampFloat(g_anim.scrollDaily, 0.0f, maxScroll);
    if (L.dailyDays.empty()) {
        DrawEmptyState(g, view, g_dailyRange == 0 ? L"Nothing recorded yet" : L"No recorded days in this range",
                       L"Days appear as you use the network; import older days from Windows in Settings \u203A Updates.", pal, F, s);
    } else {
        std::vector<std::pair<int32_t, Flow>> allDays = g_history.GetDays();
        auto flowForDay = [&](int32_t d) -> Flow {
            auto it = std::lower_bound(allDays.begin(), allDays.end(), d, [](const auto& a, int32_t key) { return a.first < key; });
            return (it != allDays.end() && it->first == d) ? it->second : Flow{};
        };
        uint64_t peakDay = 0; for (int32_t day : L.dailyDays) peakDay = std::max(peakDay, flowForDay(day).Total());
        g.SetClip(RectF(view.X - 8 * s, view.Y, view.Width + 28 * s, view.Height));
        DrawListRowHover(g, view, g_anim.scrollDaily, g_anim.rowHoverY, g_anim.rowHoverAlpha, rowH, pal, s);
        REAL y = view.Y - g_anim.scrollDaily;
        const REAL numY0 = (rowH - numH) / 2.0f;
        for (size_t di = 0; di < L.dailyDays.size(); di++) {
            const int32_t day = L.dailyDays[di];
            if (y + rowH > view.Y - 1 && y < view.GetBottom() + 1) {
                const bool selected = day == L.selectedDay;
                if (selected) DrawRowSelected(g, view, y, rowH, pal, s);
                if (di + 1 < L.dailyDays.size()) DrawHairline(g, view.X, y + rowH - 1.0f, view.Width, pal.hairline, 1.0f);
                Flow f = flowForDay(day);
                DrawFittedText(g, DayLabelWithHint(day, today), selected ? F.bodyBold : F.body, pal.text, view.X, y, view.Width * (combined ? 0.5f : 0.34f), rowH, StringAlignmentNear, 0.0f, 0.72f);
                if (combined) {
                    DrawFittedText(g, FormatBytes(f.Total()), F.monoBold, f.Total() > 0 ? pal.text : pal.faint, view.X + view.Width * 0.5f, y + numY0, view.Width * 0.5f, numH, StringAlignmentFar, 0.0f, 0.62f);
                } else {
                    DrawRowActivityBar(g, view.X + view.Width * 0.35f, y + rowH / 2.0f, view.Width * 0.13f, 5.0f * s, f, peakDay, false, pal);
                    DrawFittedText(g, FormatBytes(f.down), F.mono, f.down > 0 ? pal.text : pal.faint, view.X + view.Width * 0.50f, y + numY0, view.Width * 0.17f, numH, StringAlignmentFar, 0.0f, 0.62f);
                    DrawFittedText(g, FormatBytes(f.up), F.mono, f.up > 0 ? pal.text : pal.faint, view.X + view.Width * 0.67f, y + numY0, view.Width * 0.16f, numH, StringAlignmentFar, 0.0f, 0.62f);
                    DrawFittedText(g, FormatBytes(f.Total()), F.monoBold, f.Total() > 0 ? pal.text : pal.faint, view.X + view.Width * 0.83f, y + numY0, view.Width * 0.17f, numH, StringAlignmentFar, 0.0f, 0.62f);
                }
            }
            y += rowH;
        }
        g.ResetClip();
        DrawScrollbar(g, view, g_anim.scrollDaily, contentH, pal, s);
    }
}

// Round 11: forecast for the Monthly tab's cap card. From the real bytes recorded so far this
// month and the day of the month it projects the month end, the day the cap would be reached at
// the current pace, and the largest daily amount that still stays under the cap.
struct CapForecast {
    bool reached = false;       // already at or over the cap
    bool willExceed = false;    // at this pace the cap is reached before the month ends
    bool lastDay = false;       // final day of the month and still under the cap
    int reachDay = 0;           // day of month the cap would be reached (valid when willExceed)
    double paceBytesPerDay = 0.0, projectedBytes = 0.0, remainingBytes = 0.0, allowedPerDay = 0.0;
    std::wstring text;
};

// v1.3.0: billing-cycle window from the chosen start day (1 = calendar month).
struct BillingCycle {
    int32_t startDay = 0, endDay = 0;
    int cycleDay = 1, cycleDays = 1;
};
static BillingCycle ComputeBillingCycle(int32_t today, int billingDay) {
    int y = 0, m = 0, d = 0;
    CivilFromDays(today, &y, &m, &d);
    BillingCycle c;
    if (billingDay <= 1) {
        c.startDay = (int32_t)DaysFromCivil(y, (unsigned)m, 1);
        c.cycleDays = DaysInMonth(y, m);
        c.endDay = c.startDay + c.cycleDays - 1;
        c.cycleDay = ClampInt(d, 1, c.cycleDays);
        return c;
    }
    auto anchor = [&](int yy, int mm) -> int32_t {
        const int dd = ClampInt(billingDay, 1, DaysInMonth(yy, mm));
        return (int32_t)DaysFromCivil(yy, (unsigned)mm, (unsigned)dd);
    };
    int py = y, pm = m - 1;
    if (pm < 1) { pm = 12; py--; }
    int ny = y, nm = m + 1;
    if (nm > 12) { nm = 1; ny++; }
    if (d >= billingDay) { c.startDay = anchor(y, m); c.endDay = anchor(ny, nm) - 1; }
    else { c.startDay = anchor(py, pm); c.endDay = anchor(y, m) - 1; }
    c.cycleDays = std::max(1, (int)(c.endDay - c.startDay + 1));
    c.cycleDay = ClampInt((int)(today - c.startDay + 1), 1, c.cycleDays);
    return c;
}

static CapForecast ComputeCapForecast(uint64_t usedBytes, double capBytes, int dayOfMonth, int daysInMonth, int month /* 1..12 */,
                                      bool cycleMode = false) {
    CapForecast f;
    if (!std::isfinite(capBytes) || capBytes <= 0.0 || daysInMonth <= 0) return f;
    dayOfMonth = ClampInt(dayOfMonth, 1, daysInMonth);
    const wchar_t* mon = kMonthShort[ClampInt(month - 1, 0, 11)];
    const double used = (double)usedBytes;
    f.paceBytesPerDay = used / (double)dayOfMonth;
    f.projectedBytes = f.paceBytesPerDay * (double)daysInMonth;
    f.remainingBytes = std::max(0.0, capBytes - used);
    const int daysAfter = daysInMonth - dayOfMonth;
    f.allowedPerDay = daysAfter > 0 ? f.remainingBytes / (double)daysAfter : 0.0;
    if (used >= capBytes) {
        f.reached = true;
        const uint64_t over = used > capBytes ? (uint64_t)llround(used - capBytes) : 0;
        f.text = over > 0 ? L"Cap reached \u00B7 " + FormatBytes(over) + L" over" : std::wstring(L"Monthly cap reached");
        return f;
    }
    if (usedBytes == 0) { f.text = cycleMode ? L"No usage recorded yet this cycle" : L"No usage recorded yet this month"; return f; }
    if (daysAfter <= 0) {
        f.lastDay = true;
        f.text = std::wstring(cycleMode ? L"Last day of the cycle \u00B7 " : L"Last day of the month \u00B7 ") +
                 FormatBytes((uint64_t)llround(f.remainingBytes)) + L" left in cap";
        return f;
    }
    const double needDays = (capBytes - used) / f.paceBytesPerDay;   // pace > 0 here
    const int daysToReach = (int)ceil(needDays - 1e-9);
    const std::wstring budget = FormatBytes((uint64_t)llround(f.allowedPerDay)) + L"/day or less";
    if (dayOfMonth + daysToReach <= daysInMonth) {
        f.willExceed = true;
        f.reachDay = dayOfMonth + std::max(1, daysToReach);
        wchar_t b[64];
        if (cycleMode) swprintf(b, 64, L"At this pace: cap reached on cycle day %d", f.reachDay);
        else swprintf(b, 64, L"At this pace: cap reached on %d %ls", f.reachDay, mon);
        f.text = std::wstring(b) + L" \u00B7 to avoid it, " + budget;
    } else {
        wchar_t b[80];
        if (cycleMode) swprintf(b, 80, L"At this pace: %.0f%% of cap by cycle end", f.projectedBytes / capBytes * 100.0);
        else swprintf(b, 80, L"At this pace: %.0f%% of cap by %d %ls", f.projectedBytes / capBytes * 100.0, daysInMonth, mon);
        f.text = std::wstring(b) + L" \u00B7 to stay under, " + budget;
    }
    return f;
}

static void DrawMonthlyTab(Graphics& g, const PopupLayout& L, const Palette& pal, const PopupFonts& F, const Settings& set, bool combined) {
    REAL s = L.s;
    SYSTEMTIME st; GetLocalTime(&st);
    int32_t today = LocalDayFromSystemTime(st);
    int monthKey = MonthKeyFromDay(today);
    int dayOfMonth = st.wDay, daysThisMonth = DaysInMonth(st.wYear, st.wMonth);
    Flow mt = g_history.GetMonthTotal(monthKey);
    double avg = dayOfMonth > 0 ? (double)mt.Total() / (double)dayOfMonth : 0.0, projection = avg * (double)daysThisMonth;
    std::wstring monthName = MonthKeyToName(monthKey, false);

    std::wstring vals[3] = {FormatBytes(mt.Total()), FormatBytes((uint64_t)llround(avg)), FormatBytes((uint64_t)llround(projection))};
    static const wchar_t* kLabels3[3] = {L"THIS MONTH", L"DAILY AVERAGE", L"PROJECTED"};
    wchar_t cap1[64], cap3[64];
    swprintf(cap1, 64, L"so far in %ls", monthName.c_str()); swprintf(cap3, 64, L"est. by %d %ls", daysThisMonth, monthName.c_str());
    std::wstring caps[3] = {cap1, L"per day this month", cap3};
    for (int i = 0; i < 3; i++) {
        const RectF& c = L.monthlyStats[i]; DrawBentoCard(g, c, pal, s);
        DrawFittedText(g, kLabels3[i], F.tinyBold, pal.muted, c.X + 14 * s, c.Y + 9 * s, c.Width - 28 * s, 14 * s, StringAlignmentNear, 0.0f, 0.7f);
        DrawFittedText(g, vals[i], F.hero, pal.text, c.X + 14 * s, c.Y + 23 * s, c.Width - 28 * s, 28 * s, StringAlignmentNear, 0.0f, 0.6f);
        DrawFittedText(g, caps[i], F.tiny, pal.faint, c.X + 14 * s, c.Y + 51 * s, c.Width - 28 * s, 14 * s, StringAlignmentNear, 0.0f, 0.7f);
    }

    const int monthCapGB = EffectiveMonthlyCapGB(set, GetUiPrefs());
    if (L.hasCap && monthCapGB > 0) {
        DrawBentoCard(g, L.capRect, pal, s);
        double capBytes = (double)monthCapGB * 1024.0 * 1024.0 * 1024.0;
        // v1.3.0: the cap counts the billing cycle when it starts on a day other than the 1st.
        const int billDay = ClampInt(GetUiPrefs().billingDay, 1, 28);
        uint64_t capUsed = mt.Total();
        int capDay = dayOfMonth, capDays = daysThisMonth;
        if (billDay > 1) {
            const BillingCycle bc = ComputeBillingCycle(today, billDay);
            capDay = bc.cycleDay; capDays = bc.cycleDays;
            uint64_t sum = 0;
            for (const auto& kv : g_history.GetDays())
                if (kv.first >= bc.startDay && kv.first <= bc.endDay && kv.first <= today) sum += kv.second.Total();
            capUsed = sum;
        }
        double ratio = capBytes > 0 ? (double)capUsed / capBytes : 0.0, pct = ratio * 100.0;
        bool over = ratio >= 1.0, warn = pct >= (double)set.capWarnPercent;
        Color barColor = over ? pal.danger : (warn ? pal.warn : pal.accentWarm);
        DrawTextIn(g, billDay > 1 ? L"Cycle cap" : L"Monthly cap", F.smallBold, pal.muted, L.capRect.X + 14 * s, L.capRect.Y + 7 * s, 140 * s, 16 * s, StringAlignmentNear);
        wchar_t buf[192]; swprintf(buf, 192, L"%ls of %ls  \u00B7  %.1f%%", FormatBytes(capUsed).c_str(), FormatBytes((uint64_t)llround(capBytes)).c_str(), pct);
        DrawTextIn(g, buf, F.smallBold, over ? pal.danger : (warn ? pal.warn : pal.text), L.capRect.X + 140 * s, L.capRect.Y + 7 * s, L.capRect.Width - 154 * s, 16 * s, StringAlignmentFar, true);
        REAL barX = L.capRect.X + 14 * s, barY = L.capRect.Y + 29 * s, barW = L.capRect.Width - 28 * s, barH = 7 * s;
        FillRoundRect(g, barX, barY, barW, barH, barH / 2, pal.track);
        REAL fillW = (REAL)std::min(1.0, std::max(0.0, ratio)) * barW;
        if (fillW > 0.5f) FillRoundRect(g, barX, barY, std::max(fillW, barH), barH, barH / 2, barColor);
        if (set.capWarnPercent > 0 && set.capWarnPercent < 100) DrawHairline(g, barX + barW * ((REAL)set.capWarnPercent / 100.0f) - 0.5f * s, barY - 2 * s, std::max(1.0f, s), WithAlpha(pal.text, 130), barH + 4 * s);
        // Forecast line under the bar: when the cap would be hit at this pace and the daily budget.
        const CapForecast fc = ComputeCapForecast(capUsed, capBytes, capDay, capDays, st.wMonth, billDay > 1);
        if (!fc.text.empty())
            DrawFittedText(g, fc.text, F.tiny, over ? pal.danger : (fc.willExceed ? pal.warn : pal.muted),
                           L.capRect.X + 14 * s, L.capRect.Y + 39 * s, L.capRect.Width - 28 * s, 15 * s, StringAlignmentNear, 0.0f, 0.7f);
    }

    DrawBentoCard(g, L.monthlyCard, pal, s);
    REAL tx = L.monthlyCard.X + 16 * s, ty = L.monthlyCard.Y + 10 * s;
    DrawTextIn(g, L"Last 12 months", F.title, pal.text, tx, ty, 200 * s, 22 * s, StringAlignmentNear);
    std::vector<LegendItem> legend = ChartLegend(combined);
    DrawLegend(g, L.monthlyCard.GetRight() - 16 * s - LegendWidth(g, legend, F, s), ty + 11 * s, legend, pal, F, s);

    Flow months12[12]; uint64_t maxV = 0;
    for (int i = 0; i < 12; i++) { months12[i] = g_history.GetMonthTotal(monthKey - (11 - i)); maxV = std::max(maxV, months12[i].Total()); }
    const RectF& plot = L.monthlyPlot; REAL baseline = plot.GetBottom(), gw = (kPlotGutter - 10) * s, gx = plot.X - 8 * s - gw;
    if (maxV > 0) {
        DrawDottedHLine(g, plot.X, plot.Y + 2 * s, plot.Width, pal.grid, s);
        DrawDottedHLine(g, plot.X, plot.Y + plot.Height * 0.5f, plot.Width, pal.grid, s);
        DrawTextIn(g, FormatBytes(maxV), F.tiny, pal.muted, gx, plot.Y - 3 * s, gw, 14 * s, StringAlignmentFar);
        DrawTextIn(g, L"0", F.tiny, pal.faint, gx, baseline - 7 * s, gw, 14 * s, StringAlignmentFar);
    }
    if (maxV == 0) DrawEmptyState(g, plot, L"No monthly history yet", L"Settings \u203A Updates can import up to 60 days from Windows usage.", pal, F, s);
    else {
        DrawHairline(g, plot.X, baseline, plot.Width, pal.hairline, std::max(1.0f, std::round(s)));
        if (g_anim.hoverAlpha > 0.01f && g_anim.crosshairSeeded) {
            Pen ch(WithAlpha(pal.muted, (BYTE)lround(g_anim.hoverAlpha * 110)), std::max(1.0f, s));
            g.DrawLine(&ch, g_anim.hoverCrosshairX, plot.Y, g_anim.hoverCrosshairX, baseline);
        }
        float k = EaseOutCubic(g_anim.chartReveal);
        REAL slot = plot.Width / 12.0f, barW = std::min(24 * s, slot * 0.52f), radius = std::min(4.5f * s, barW * 0.30f);
        REAL bottom = baseline - std::max(1.0f, std::round(s)), maxH = plot.Height - 4 * s;
        for (int i = 0; i < 12; i++) {
            uint64_t total = months12[i].Total(); if (total == 0) continue;
            REAL x = plot.X + i * slot + (slot - barW) / 2.0f, fullH = std::max(2.0f * s, (REAL)((double)total / (double)maxV) * maxH * k);
            bool hov = i == g_hoverBucket && g_anim.hoverAlpha > 0.1f;
            if (combined) {
                Color c = hov ? MixColor(CombinedSeriesColor(pal), pal.text, 0.25f) : CombinedSeriesColor(pal);
                FillRoundRectCornersGradient(g, x, bottom - fullH, barW, fullH, radius, true, false, c, WithAlpha(c, 150));
                continue;
            }
            REAL downH = fullH * ((REAL)months12[i].down / (REAL)total), upH = fullH - downH;
            Color dc = hov ? MixColor(pal.down, pal.text, 0.25f) : pal.down, uc = hov ? MixColor(pal.up, pal.text, 0.25f) : pal.up;
            if (upH > 2.0f * s && downH > 2.0f * s) {
                REAL sg = 1.5f * s;
                FillRoundRectCornersGradient(g, x, bottom - fullH, barW, upH - sg * 0.5f, std::min(radius, upH / 2.0f), true, false, uc, WithAlpha(uc, 185));
                FillRoundRectCornersGradient(g, x, bottom - downH + sg * 0.5f, barW, downH - sg * 0.5f, std::min(radius, downH / 2.0f), false, true, dc, WithAlpha(dc, 165));
            } else FillRoundRect(g, x, bottom - fullH, barW, fullH, std::min(radius, barW / 2.0f), upH > downH ? uc : dc);
        }
    }
    std::vector<std::pair<REAL, std::wstring>> labels;
    for (int i = 0; i < 12; i++) labels.push_back({((REAL)i + 0.5f) / 12.0f, MonthKeyToName(monthKey - (11 - i), false)});
    DrawAxisLabels(g, L.monthlyLabels, labels, F.tiny, pal.faint, s);
    if (g_hoverBucket >= 0 && g_hoverBucket < 12 && maxV > 0 && g_anim.hoverAlpha > 0.02f) {
        DrawHoverTip(g, L.monthlyCard, g_hoverCursorX, g_hoverCursorY, g_anim.hoverAlpha, MonthKeyToName(monthKey - (11 - g_hoverBucket), true), months12[g_hoverBucket], combined, pal, F, s);
    }

    DrawBentoCard(g, L.monthlyListCard, pal, s);
    {
        // The title says where older months come from, so imported days are not mistaken for live ones.
        // In Top Apps the month navigator carries the month, so the title stays short.
        std::wstring listTitle = g_monthlySubView == 1
            ? std::wstring(L"Top apps")
            : (g_historyImportedDays.load() > 0 ? std::wstring(L"Monthly history  \u00B7  includes Windows import") : std::wstring(L"Monthly history"));
        REAL titleRight = g_monthlySubView == 1 && L.monthlyPrev.Width > 0 ? L.monthlyPrev.X - 10 * s : L.monthlySubOuter.X - 12 * s;
        DrawFittedText(g, listTitle, F.title, pal.text, L.monthlyListCard.X + 16 * s, L.monthlyListCard.Y + 11 * s,
                       std::max<REAL>(40 * s, titleRight - (L.monthlyListCard.X + 16 * s)), 22 * s, StringAlignmentNear, 0.0f, 0.72f);
    }
    static const HitId kMonSubHits[2] = {HIT_MONTHLY_SUB_0, HIT_MONTHLY_SUB_1};
    DrawTextTabs(g, L.monthlySubOuter, {L.monthlySub0, L.monthlySub1}, {L"Months", L"Top Apps"}, g_anim.monthlySubPos, g_monthlySubView, kMonSubHits, pal, F.smallBold, F.small, s);
    const int shownKey = MonthlyShownKey(monthKey);
    if (g_monthlySubView == 1) {
        // Month navigator: older months can be browsed back to the earliest recorded one.
        int minKey = monthKey;
        for (const auto& m : L.monthlyMonths) minKey = std::min(minKey, m.first);
        const bool canPrev = shownKey > minKey, canNext = shownKey < monthKey;
        auto chev = [&](const RectF& r, bool left, bool enabled, HitId hit) {
            if (r.Width <= 0) return;
            const float hv = enabled ? g_anim.hover[hit] : 0.0f, pr = enabled ? g_anim.press[hit] : 0.0f;
            // Flat icon button: hover fill only, no permanent box.
            DrawIconBtn(g, r, hv, enabled ? pr : 0.0f, pal, s);
            const REAL cx = r.X + r.Width / 2.0f, cy = r.Y + r.Height / 2.0f, d = left ? -1.0f : 1.0f;
            Pen p(MixColor(enabled ? pal.muted : pal.faint, pal.text, hv), std::max(1.4f, 1.6f * s));
            p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); p.SetLineJoin(LineJoinRound);
            PointF pts[3] = {PointF(cx - 2.2f * s * d, cy - 4.4f * s), PointF(cx + 2.2f * s * d, cy), PointF(cx - 2.2f * s * d, cy + 4.4f * s)};
            g.DrawLines(&p, pts, 3);
        };
        chev(L.monthlyPrev, true, canPrev, HIT_MONTHLY_PREV);
        chev(L.monthlyNext, false, canNext, HIT_MONTHLY_NEXT);
        if (L.monthlyMonthLabel.Width > 0)
            DrawFittedText(g, MonthKeyToName(shownKey, true), F.smallBold, pal.text, L.monthlyMonthLabel.X, L.monthlyMonthLabel.Y,
                           L.monthlyMonthLabel.Width, L.monthlyMonthLabel.Height, StringAlignmentCenter, 0.0f, 0.72f);
    }

    const RectF& view = L.monthlyListView;
    REAL headY = L.monthlyListCard.Y + 41.0f * s, headH = 18.0f * s;
    if (g_monthlySubView == 1) {
        DrawFittedText(g, L"APP / SERVICE", F.label, pal.muted, view.X, headY, view.Width * 0.36f, headH, StringAlignmentNear, 0.0f, 0.7f);
        DrawFittedText(g, L"SHARE", F.tinyBold, pal.faint, view.X + view.Width * 0.38f, headY, view.Width * 0.12f, headH, StringAlignmentNear, 0.0f, 0.7f);
        DrawFittedText(g, L"DOWNLOAD", F.label, pal.muted, view.X + view.Width * 0.50f, headY, view.Width * 0.16f, headH, StringAlignmentFar, 0.0f, 0.7f);
        DrawFittedText(g, L"UPLOAD", F.label, pal.muted, view.X + view.Width * 0.66f, headY, view.Width * 0.16f, headH, StringAlignmentFar, 0.0f, 0.7f);
        DrawFittedText(g, L"TOTAL", F.label, pal.muted, view.X + view.Width * 0.82f, headY, view.Width * 0.18f, headH, StringAlignmentFar, 0.0f, 0.7f);
        DrawHairline(g, view.X, headY + headH + 1 * s, view.Width, pal.hairlineBright, std::max(1.0f, std::round(s)));
        if (L.monthlyApps.empty()) {
            // Per-app history exists only for days the mod recorded live; a Windows import adds
            // month totals but no app rows, so say which month is empty and why.
            const std::wstring emptyTitle = shownKey == monthKey
                ? std::wstring(L"No apps or services recorded this month yet")
                : (L"No per-app usage recorded in " + MonthKeyToName(shownKey, true));
            DrawEmptyState(g, view, emptyTitle.c_str(),
                           L"Per-app usage is recorded live, day by day; Windows import adds monthly totals only.", pal, F, s);
        }
        else
            DrawAppListRows(g, view, g_anim.scrollMonthly, g_anim.targetScrollMonthly, L.monthlyApps, false, g_selectedAppKey, pal, F, set, s);
        return;
    }

    DrawFittedText(g, L"MONTH", F.label, pal.muted, view.X, headY, view.Width * (combined ? 0.5f : 0.34f), headH, StringAlignmentNear, 0.0f, 0.7f);
    if (combined) DrawFittedText(g, L"DATA", F.label, pal.muted, view.X + view.Width * 0.5f, headY, view.Width * 0.5f, headH, StringAlignmentFar, 0.0f, 0.7f);
    else {
        DrawFittedText(g, L"ACTIVITY", F.tinyBold, pal.faint, view.X + view.Width * 0.35f, headY, view.Width * 0.14f, headH, StringAlignmentNear, 0.0f, 0.7f);
        DrawFittedText(g, L"DOWNLOAD", F.label, pal.muted, view.X + view.Width * 0.50f, headY, view.Width * 0.17f, headH, StringAlignmentFar, 0.0f, 0.7f);
        DrawFittedText(g, L"UPLOAD", F.label, pal.muted, view.X + view.Width * 0.67f, headY, view.Width * 0.16f, headH, StringAlignmentFar, 0.0f, 0.7f);
        DrawFittedText(g, L"TOTAL", F.label, pal.muted, view.X + view.Width * 0.83f, headY, view.Width * 0.17f, headH, StringAlignmentFar, 0.0f, 0.7f);
    }
    DrawHairline(g, view.X, headY + headH + 1 * s, view.Width, pal.hairlineBright, std::max(1.0f, std::round(s)));

    const REAL rowH = PeriodRowH(s);
    const REAL numH = std::max<REAL>(20.0f * s, std::ceil(F.monoBold.GetHeight(&g)));
    int contentH = (int)std::ceil((REAL)L.monthlyMonths.size() * rowH);
    float maxScroll = (float)std::max(0, contentH - (int)view.Height);
    g_anim.targetScrollMonthly = ClampFloat(g_anim.targetScrollMonthly, 0.0f, maxScroll);
    g_anim.scrollMonthly = ClampFloat(g_anim.scrollMonthly, 0.0f, maxScroll);
    if (L.monthlyMonths.empty()) DrawEmptyState(g, view, L"Nothing recorded yet", L"Months appear as you use the network; import older days from Windows in Settings \u203A Updates.", pal, F, s);
    else {
        uint64_t peakMonth = 0; for (const auto& m : L.monthlyMonths) peakMonth = std::max(peakMonth, m.second.Total());
        g.SetClip(RectF(view.X - 8 * s, view.Y, view.Width + 28 * s, view.Height));
        DrawListRowHover(g, view, g_anim.scrollMonthly, g_anim.rowHoverY, g_anim.rowHoverAlpha, rowH, pal, s);
        REAL y = view.Y - g_anim.scrollMonthly;
        const REAL numY0 = (rowH - numH) / 2.0f;
        for (size_t mi = 0; mi < L.monthlyMonths.size(); mi++) {
            const auto& m = L.monthlyMonths[mi];
            if (y + rowH > view.Y - 1 && y < view.GetBottom() + 1) {
                bool current = m.first == monthKey;
                if (current) DrawRowSelected(g, view, y, rowH, pal, s);
                if (mi + 1 < L.monthlyMonths.size()) DrawHairline(g, view.X, y + rowH - 1.0f, view.Width, pal.hairline, 1.0f);
                DrawFittedText(g, MonthKeyToName(m.first, true), current ? F.bodyBold : F.body, pal.text, view.X, y, view.Width * (combined ? 0.5f : 0.34f), rowH, StringAlignmentNear, 0.0f, 0.72f);
                if (combined) {
                    DrawFittedText(g, FormatBytes(m.second.Total()), F.monoBold, m.second.Total() > 0 ? pal.text : pal.faint, view.X + view.Width * 0.5f, y + numY0, view.Width * 0.5f, numH, StringAlignmentFar, 0.0f, 0.62f);
                } else {
                    DrawRowActivityBar(g, view.X + view.Width * 0.35f, y + rowH / 2.0f, view.Width * 0.13f, 5.0f * s, m.second, peakMonth, false, pal);
                    DrawFittedText(g, FormatBytes(m.second.down), F.mono, m.second.down > 0 ? pal.text : pal.faint, view.X + view.Width * 0.50f, y + numY0, view.Width * 0.17f, numH, StringAlignmentFar, 0.0f, 0.62f);
                    DrawFittedText(g, FormatBytes(m.second.up), F.mono, m.second.up > 0 ? pal.text : pal.faint, view.X + view.Width * 0.67f, y + numY0, view.Width * 0.16f, numH, StringAlignmentFar, 0.0f, 0.62f);
                    DrawFittedText(g, FormatBytes(m.second.Total()), F.monoBold, m.second.Total() > 0 ? pal.text : pal.faint, view.X + view.Width * 0.83f, y + numY0, view.Width * 0.17f, numH, StringAlignmentFar, 0.0f, 0.62f);
                }
            }
            y += rowH;
        }
        g.ResetClip();
        DrawScrollbar(g, view, g_anim.scrollMonthly, contentH, pal, s);
    }
}

// Axis ceiling for the measurement history chart: the smallest 1-1.5-2-2.5-3-4-5-8 x 10^n step
// at or above the peak download/upload in Mbps. Returns 0 when nothing measurable was recorded.
static double SpeedHistoryAxisMax(double peakMbps) {
    if (!std::isfinite(peakMbps) || peakMbps <= 0.0005) return 0.0;
    static const double kMantissa[8] = {1.0, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0, 8.0};
    double unit = 0.001;
    for (int tier = 0; tier < 14; tier++) {
        for (double m : kMantissa) {
            const double c = m * unit;
            if (peakMbps <= c * (1.0 + 1e-9)) return c;
        }
        unit *= 10.0;
    }
    return 1e12;
}

// History trend: one point per finished real measurement (oldest left, newest right), download
// solid and upload dashed where the tester measured an upload. Axis labels are in Mbps.
static void DrawSpeedHistoryChart(Graphics& g, const RectF& area, const std::vector<SpeedResult>& hist,
                                  const Palette& pal, const PopupFonts& F, REAL s) {
    if (hist.empty() || area.Width <= 40 * s || area.Height <= 36 * s) return;
    double peak = 0.0;
    bool anyUp = false;
    for (const SpeedResult& r : hist) {
        if (r.downMB > 0.0) peak = std::max(peak, r.downMbps);
        if (r.upMB > 0.0 && r.upMbps > 0.0) { anyUp = true; peak = std::max(peak, r.upMbps); }
    }
    const double axisMax = SpeedHistoryAxisMax(peak);
    const REAL headH = 16.0f * s, footH = 15.0f * s, leftW = 34.0f * s;
    DrawFittedText(g, L"SPEED HISTORY", F.tinyBold, pal.faint, area.X, area.Y, area.Width * 0.5f, headH, StringAlignmentNear, 0.0f, 0.7f);
    {   // Legend on the right of the header strip.
        REAL rx = area.GetRight();
        auto item = [&](const wchar_t* label, const Color& c, bool dashed) {
            const REAL tw = std::ceil(MeasureText(g, label, F.tiny).Width);
            rx -= tw;
            DrawTextIn(g, label, F.tiny, pal.muted, rx, area.Y, tw + 2 * s, headH, StringAlignmentNear);
            rx -= 8 * s + 12 * s;
            Pen p(c, std::max(1.5f, 1.6f * s));
            if (dashed) p.SetDashStyle(DashStyleDash);
            g.DrawLine(&p, rx, area.Y + headH / 2.0f, rx + 12 * s, area.Y + headH / 2.0f);
            rx -= 10 * s;
        };
        if (anyUp) item(L"Upload", pal.up, true);
        item(L"Download", pal.down, false);
    }
    const RectF plot(area.X + leftW, area.Y + headH, area.Width - leftW, area.Height - headH - footH);
    if (plot.Width <= 12 * s || plot.Height <= 12 * s) return;
    const REAL rad = 6.0f * s;
    FillRoundRect(g, plot.X, plot.Y, plot.Width, plot.Height, rad, MixColor(pal.surface, pal.ground, 0.55f));
    StrokeRoundRect(g, plot.X + 0.5f, plot.Y + 0.5f, plot.Width - 1.0f, plot.Height - 1.0f, rad, pal.hairline, 1.0f);

    const REAL baseY = plot.GetBottom() - 5.0f * s, topY = plot.Y + 5.0f * s;
    const REAL usableH = std::max<REAL>(2.0f, baseY - topY);
    // Horizontal grid (0, half, max) with the Mbps value at the left, vertical quarters.
    {
        Pen gp(WithAlpha(pal.muted, 34), 1.0f);
        gp.SetAlignment(PenAlignmentInset);
        for (int i = 0; i < 3; i++) {
            const REAL y = baseY - usableH * (REAL)i / 2.0f;
            if (i > 0) g.DrawLine(&gp, plot.X + 2 * s, y, plot.GetRight() - 2 * s, y);
            const std::wstring yl = axisMax > 0.0 ? FormatMbps(axisMax * (double)i / 2.0) : std::wstring(L"0");
            DrawFittedText(g, yl, F.tiny, pal.faint, area.X, y - 7 * s, leftW - 5 * s, 14 * s, StringAlignmentFar, 0.0f, 0.72f);
        }
        for (int i = 1; i < 4; i++) {
            const REAL x = plot.X + plot.Width * (REAL)i / 4.0f;
            g.DrawLine(&gp, x, plot.Y + 2 * s, x, plot.GetBottom() - 2 * s);
        }
    }
    const size_t n = hist.size();
    auto xAt = [&](size_t i) -> REAL {
        if (n <= 1) return plot.X + plot.Width * 0.5f;
        return plot.X + 8 * s + (plot.Width - 16 * s) * (REAL)i / (REAL)(n - 1);
    };
    auto yAt = [&](double mbps) -> REAL {
        if (axisMax <= 0.0 || !std::isfinite(mbps) || mbps <= 0.0) return baseY;
        return baseY - (REAL)std::min(1.0, mbps / axisMax) * usableH;
    };
    std::vector<PointF> downPts, upPts;
    std::vector<REAL> upXs;
    downPts.reserve(n); upPts.reserve(n); upXs.reserve(n);
    for (size_t i = 0; i < n; i++) {
        downPts.push_back(PointF(xAt(i), yAt(hist[i].downMbps)));
        if (anyUp && hist[i].upMB > 0.0 && hist[i].upMbps > 0.0) { upPts.push_back(PointF(xAt(i), yAt(hist[i].upMbps))); upXs.push_back(xAt(i)); }
    }
    g.SetClip(RectF(plot.X + 1 * s, plot.Y + 1 * s, plot.Width - 2 * s, plot.Height - 2 * s));
    if (axisMax <= 0.0) {
        Pen zero(WithAlpha(pal.muted, 80), std::max<REAL>(1.2f, 1.4f * s));
        g.DrawLine(&zero, plot.X + 2 * s, baseY, plot.GetRight() - 2 * s, baseY);
    } else {
        // Download area fill then the solid line.
        if (downPts.size() >= 2) {
            GraphicsPath areaPath;
            areaPath.AddLines(downPts.data(), (INT)downPts.size());
            areaPath.AddLine(downPts.back().X, baseY, downPts.front().X, baseY);
            areaPath.CloseFigure();
            LinearGradientBrush fill(RectF(plot.X, plot.Y, plot.Width, std::max<REAL>(1.0f, plot.Height)),
                                     WithAlpha(pal.down, 58), WithAlpha(pal.down, 2), LinearGradientModeVertical);
            fill.SetWrapMode(WrapModeTileFlipXY);
            g.FillPath(&fill, &areaPath);
            Pen pen(pal.down, std::max<REAL>(1.6f, 1.8f * s));
            pen.SetLineJoin(LineJoinRound); pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound);
            g.DrawLines(&pen, downPts.data(), (INT)downPts.size());
        }
        SolidBrush dot(pal.down);
        for (const PointF& p : downPts) g.FillEllipse(&dot, p.X - 2.0f * s, p.Y - 2.0f * s, 4.0f * s, 4.0f * s);
        // Upload dashed line where measured.
        if (upPts.size() >= 2) {
            Pen up(pal.up, std::max<REAL>(1.4f, 1.6f * s));
            up.SetDashStyle(DashStyleDash);
            g.DrawLines(&up, upPts.data(), (INT)upPts.size());
        }
        SolidBrush upDot(pal.up);
        for (const PointF& p : upPts) g.FillEllipse(&upDot, p.X - 1.7f * s, p.Y - 1.7f * s, 3.4f * s, 3.4f * s);
    }
    g.ResetClip();
    // Time labels: oldest measurement on the left, newest on the right.
    if (n == 1) DrawAxisLabels(g, RectF(plot.X, plot.GetBottom() + 2 * s, plot.Width, footH - 2 * s),
                               {{0.0f, SpeedLocalTimeText(hist.front().whenUnix)}}, F.tiny, pal.faint, s);
    else DrawAxisLabels(g, RectF(plot.X, plot.GetBottom() + 2 * s, plot.Width, footH - 2 * s),
                        {{0.0f, SpeedLocalTimeText(hist.front().whenUnix)}, {1.0f, SpeedLocalTimeText(hist.back().whenUnix)}},
                        F.tiny, pal.faint, s);
}

static bool SpeedHasAnyResult() {
    if (SpeedGetHeadline().result.valid) return true;
    for (const SpeedResult& r : SpeedGetTesters()) if (r.valid && (r.downMB > 0.0 || r.latencyMs > 0.0)) return true;
    return false;
}

// v1.3.0: plain-text summary copied by the Speed tab's "Copy result" button.
static std::wstring SpeedShareText() {
    std::wstring out;
    const SpeedHeadline head = SpeedGetHeadline();
    if (head.result.valid) out += L"Tray Network Meter \u00B7 speed test \u00B7 " + SpeedLocalTimeText(head.result.whenUnix) + L"\r\n";
    bool any = false;
    auto line = [&](const SpeedResult& r) {
        out += L"\u25BC " + FormatMbps(r.downMbps) + L" Mbps  \u00B7  \u25B2 " + (r.upMB > 0.0 ? FormatMbps(r.upMbps) + L" Mbps" : std::wstring(L"n/a"));
        if (r.latencyMs > 0.0) {
            out += L"  \u00B7  ping " + FormatMs(r.latencyMs) + L" ms";
            if (r.jitterMs > 0.0) out += L" (jitter " + FormatMs(r.jitterMs) + L" ms)";
            if (r.loadedMs > 0.0) out += L", loaded " + FormatMs(r.loadedMs) + L" ms";
        }
        const int si = SpeedSourceIndexById(r.id);
        if (si >= 0) out += std::wstring(L"  \u00B7  ") + kSpeedSources[si].name;
        out += L"\r\n";
        any = true;
    };
    for (const SpeedResult& r : SpeedGetTesters()) if (r.valid && r.downMB > 0.0) line(r);
    if (!any && head.result.valid) line(head.result);
    return any ? out : std::wstring();
}

static void DrawSpeedTab(Graphics& g, const PopupLayout& L, const Palette& pal, const PopupFonts& F) {
    REAL s = L.s;
    const bool running = g_speedRunning.load();
    const int phase = g_speedPhase.load();
    const int conns = ClampInt(GetUiPrefs().speedConnections, 1, 8);
    const std::wstring note = SpeedGetNote();
    const SpeedHeadline head = SpeedGetHeadline();
    const std::vector<SpeedResult> testers = SpeedGetTesters();
    const std::vector<LatencyResult> lat = SpeedGetLatency();
    const std::vector<SpeedResult> hist = SpeedGetHistory();
    const bool historyView = g_speedSubView == 2;
    const int sel = SpeedGetSelectedSrc();
    const int activeSrc = g_speedActiveSrc.load();
    const bool regionNow = running && g_regionSweep.load() && activeSrc < 0;
    SpeedResult live;
    const bool haveLive = running && SpeedGetLive(live);
    const int liveIdx = haveLive ? SpeedSourceIndexById(live.id) : -1;

    // Headline cards: the running tester's live values while a tester is being measured,
    // otherwise the best download observed across all testers (with its tester named).
    struct SpeedCardView { const wchar_t* label; std::wstring value, cap; };
    SpeedCardView cards[3] = {
        {L"DOWNLOAD", L"\u2014", L"Mbps  \u00B7  download"},
        {L"UPLOAD", L"\u2014", L"Mbps  \u00B7  upload"},
        {L"PING", L"\u2014", L"round trip"},
    };
    bool activePhase[3] = {false, false, false};
    if (haveLive) {
        const SpeedSource& src = kSpeedSources[ClampInt(liveIdx >= 0 ? liveIdx : sel, 0, kSpeedSourceCount - 1)];
        if (live.latencyMs > 0.0) {
            cards[2].value = FormatMs(live.latencyMs) + L" ms"; cards[2].cap = FormatMs(live.jitterMs) + L" ms jitter";
            if (live.loadedMs > 0.0) cards[2].cap += L"  \u00B7  loaded " + FormatMs(live.loadedMs) + L" ms";
        } else { cards[2].cap = L"round trip  \u00B7  testing\u2026"; activePhase[2] = true; }
        if (live.downMB > 0.0) { cards[0].value = FormatMbps(live.downMbps) + L" Mbps"; cards[0].cap = std::wstring(L"Mbps  \u00B7  ") + src.name; }
        else if (phase == SPEED_DOWNLOAD) {
            // The first kSpeedWarmupMs of the phase is discarded, so no rate is shown yet.
            activePhase[0] = true;
            if (SpeedLiveWarming()) { cards[0].cap = L"Mbps  \u00B7  warming up\u2026"; }
            else { cards[0].value = FormatMbps(SpeedLivePhaseMbps()) + L" Mbps"; cards[0].cap = L"Mbps  \u00B7  measuring\u2026"; }
        }
        else cards[0].cap = L"Mbps  \u00B7  queued";
        if (!src.canUpload) cards[1].cap = L"not offered by this tester";
        else if (live.upMB > 0.0) { cards[1].value = FormatMbps(live.upMbps) + L" Mbps"; cards[1].cap = std::wstring(L"Mbps  \u00B7  ") + src.name; }
        else if (phase == SPEED_UPLOAD) {
            activePhase[1] = true;
            if (SpeedLiveWarming()) { cards[1].cap = L"Mbps  \u00B7  warming up\u2026"; }
            else { cards[1].value = FormatMbps(SpeedLivePhaseMbps()) + L" Mbps"; cards[1].cap = L"Mbps  \u00B7  measuring\u2026"; }
        }
        else cards[1].cap = L"Mbps  \u00B7  queued";
    } else if (!running) {
        const SpeedResult& h = head.result;
        if (h.valid && h.downMB > 0.0) {
            cards[0].value = FormatMbps(h.downMbps) + L" Mbps";
            cards[0].cap = head.srcIdx >= 0 ? std::wstring(L"Mbps  \u00B7  ") + kSpeedSources[head.srcIdx].name : std::wstring(L"Mbps  \u00B7  best result");
        }
        if (h.valid && h.upMB > 0.0) cards[1].value = FormatMbps(h.upMbps) + L" Mbps";
        if (h.valid && h.latencyMs > 0.0) {
            cards[2].value = FormatMs(h.latencyMs) + L" ms"; cards[2].cap = FormatMs(h.jitterMs) + L" ms jitter";
            if (h.loadedMs > 0.0) cards[2].cap += L"  \u00B7  loaded " + FormatMs(h.loadedMs) + L" ms";
        }
    } else {
        cards[0].cap = L"Mbps  \u00B7  queued"; cards[1].cap = L"Mbps  \u00B7  queued"; cards[2].cap = L"round trip  \u00B7  queued";
    }
    for (int i = 0; i < 3; i++) {
        const RectF& c = L.speedStats[i];
        DrawBentoCard(g, c, pal, s);
        bool empty = cards[i].value == L"\u2014";
        DrawFittedText(g, cards[i].label, F.label, pal.muted, c.X + 14 * s, c.Y + 9 * s, c.Width - 28 * s, 16 * s, StringAlignmentNear, 0.0f, 0.7f);
        DrawFittedText(g, cards[i].value, F.hero, activePhase[i] ? pal.accentWarm : (empty ? pal.muted : pal.text), c.X + 14 * s, c.Y + 27 * s, c.Width - 28 * s, 30 * s, StringAlignmentNear, 0.0f, 0.52f);
        DrawFittedText(g, cards[i].cap, F.tiny, pal.faint, c.X + 14 * s, c.Y + 60 * s, c.Width - 28 * s, 16 * s, StringAlignmentNear, 0.0f, 0.62f);
    }

    // Control row: Run/Cancel for the selected tester, Test all, Ping all, and the connections selector.
    // Flat design: the primary action is a plain accent fill (no border); secondary actions are quiet
    // buttons that only gain a fill on hover; disabled actions stay plain text.
    auto drawBtn = [&](const RectF& b, const wchar_t* label, HitId hit, bool primary, bool disabled) {
        if (b.Width <= 1.0f || b.Height <= 1.0f) return;
        float hv = disabled ? 0.0f : g_anim.hover[hit], pr = disabled ? 0.0f : g_anim.press[hit];
        if (primary) {
            FillRoundRect(g, b.X, b.Y, b.Width, b.Height, RCtrl(s), MixColor(pal.accent, pal.text, 0.10f * hv + 0.10f * pr));
        } else {
            Color fill = MixColor(Color(0, 0, 0, 0), pal.surface2, ClampFloat(hv + 0.5f * pr, 0.0f, 1.0f));
            if (fill.GetA() > 0) FillRoundRect(g, b.X, b.Y, b.Width, b.Height, RCtrl(s), fill);
        }
        DrawFittedText(g, label, F.smallBold, primary ? pal.onAccent : (disabled ? pal.faint : MixColor(pal.muted, pal.text, hv)), b.X, b.Y, b.Width, b.Height,
                       StringAlignmentCenter, 4 * s, 0.72f);
    };
    const bool pingView = g_speedSubView == 1;
    const bool canShare = SpeedHasAnyResult();
    if (pingView) {
        // Ping testers sub-tab: only Ping all (plus Cancel while a job is running).
        drawBtn(L.speedPingBtn, regionNow ? L"Pinging\u2026" : L"Ping all", HIT_SPEED_PING, false, running);
        if (running) drawBtn(L.speedRunBtn, L"Cancel", HIT_SPEED_RUN, false, false);
        drawBtn(L.speedShareBtn, L"Copy result", HIT_SPEED_SHARE, false, !canShare);
    } else if (historyView) {
        // History sub-tab: measure the selected tester again, or wipe the saved log.
        if (running) drawBtn(L.speedRunBtn, L"Cancel", HIT_SPEED_RUN, false, false);
        else drawBtn(L.speedRunBtn, L"Run test", HIT_SPEED_RUN, true, false);
        drawBtn(L.speedHistClear, L"Clear history", HIT_SPEED_HIST_CLEAR, false, running || hist.empty());
        drawBtn(L.speedShareBtn, L"Copy result", HIT_SPEED_SHARE, false, !canShare);
    } else {
        if (running) drawBtn(L.speedRunBtn, L"Cancel", HIT_SPEED_RUN, false, false);
        else drawBtn(L.speedRunBtn, L"Run test", HIT_SPEED_RUN, true, false);
        drawBtn(L.speedAllBtn, g_speedSweep.load() ? L"Testing\u2026" : L"Test all", HIT_SPEED_ALL, false, running);
        drawBtn(L.speedShareBtn, L"Copy result", HIT_SPEED_SHARE, false, !canShare);

        // Parallel connections selector [- N +] (fixed while a job runs)
        {
            const RectF& box = L.speedConnOuter;
            FillRoundRect(g, box.X, box.Y, box.Width, box.Height, RCtrl(s), pal.surface2);
            REAL cy = box.Y + box.Height / 2.0f;
            auto arrow = [&](bool right, const RectF& r, HitId hit) {
                REAL cx = r.X + r.Width / 2.0f;
                float hv = running ? 0.0f : g_anim.hover[hit];
                Pen p(MixColor(running ? pal.faint : pal.muted, pal.text, hv), std::max(1.4f, 1.6f * s));
                p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound); p.SetLineJoin(LineJoinRound);
                REAL d = right ? 1.0f : -1.0f;
                PointF pts[3] = {PointF(cx - 2.2f * s * d, cy - 4.4f * s), PointF(cx + 2.2f * s * d, cy), PointF(cx - 2.2f * s * d, cy + 4.4f * s)};
                g.DrawLines(&p, pts, 3);
            };
            arrow(false, L.speedConnL, HIT_SPEED_CONN_L);
            arrow(true, L.speedConnR, HIT_SPEED_CONN_R);
            wchar_t lb[48];
            swprintf(lb, 48, L"%d connection%ls", conns, conns == 1 ? L"" : L"s");
            DrawFittedText(g, lb, F.smallBold, running ? pal.faint : pal.text, L.speedConnL.GetRight(), box.Y, L.speedConnR.X - L.speedConnL.GetRight(),
                           box.Height, StringAlignmentCenter, 2 * s, 0.72f);
        }
    }

    // Scrollable card. The top of the card is a fixed header: the "Speed testers | Ping testers"
    // switch, the status text and the column labels of whichever list is showing. Below it only
    // one list is drawn, so the ping list is visible directly instead of below the testers.
    DrawBentoCard(g, L.speedCard, pal, s);
    const RectF& view = L.speedView;
    if (view.Width <= 4 || view.Height <= 4) return;
    const REAL rowH = L.speedTesterRowH, regH = L.speedRegionRowH, headH = L.speedHeaderH;
    const REAL w = view.Width;
    REAL& curScroll = pingView ? g_anim.scrollPing : (historyView ? g_anim.scrollSpeedHist : g_anim.scrollSpeed);
    REAL& tgtScroll = pingView ? g_anim.targetScrollPing : (historyView ? g_anim.targetScrollSpeedHist : g_anim.targetScrollSpeed);
    const REAL maxScroll = std::max<REAL>(0.0f, L.speedContentH - view.Height);
    tgtScroll = ClampFloat(tgtScroll, 0.0f, maxScroll);
    curScroll = ClampFloat(curScroll, 0.0f, maxScroll);
    const REAL scroll = curScroll;

    int bestIdx = -1;
    for (int i = 0; i < kSpeedSourceCount && i < (int)testers.size(); i++) {
        const SpeedResult& r = testers[(size_t)i];
        if (r.valid && r.downMB > 0.0 && (bestIdx < 0 || r.downMbps > testers[(size_t)bestIdx].downMbps)) bestIdx = i;
    }

    const REAL pingX = view.X + w * 0.46f, pingW = w * 0.16f;
    const REAL downX = view.X + w * 0.62f, downW = w * 0.19f;
    const REAL upX = view.X + w * 0.81f, upW = std::max<REAL>(10 * s, w * 0.19f - 6 * s);
    const REAL latX = view.X + w * 0.58f, latW = w * 0.18f;
    const REAL jitX = view.X + w * 0.76f, jitW = std::max<REAL>(10 * s, w * 0.24f - 6 * s);

    // --- Fixed header ---
    {
        static const HitId kSpeedSubHits[3] = {HIT_SPEED_SUB_0, HIT_SPEED_SUB_1, HIT_SPEED_SUB_2};
        g.SetClip(RectF(view.X - 8 * s, view.Y, view.Width + 28 * s, view.Height));
        // Flat text-tab switch with an accent underline, like Apps / Daily / Monthly.
        DrawTextTabs(g, L.speedSubOuter, {L.speedSub0, L.speedSub1, L.speedSub2},
                     {L"Speed testers", L"Ping testers", L"History"}, g_anim.speedSubPos, g_speedSubView,
                     kSpeedSubHits, pal, F.smallBold, F.small, s);
        std::wstring status;
        Color statusCol = pal.faint;
        if (historyView) {
            if (!hist.empty()) {
                wchar_t b[96];
                swprintf(b, 96, L"%d test%ls \u00B7 last %ls", (int)hist.size(), hist.size() == 1 ? L"" : L"s",
                         SpeedLocalTimeText(hist.back().whenUnix).c_str());
                status = b;
                statusCol = pal.muted;
            } else {
                status = L"No saved tests yet";
            }
        } else if (!pingView) {
            if (haveLive) {
                const SpeedSource& src = kSpeedSources[ClampInt(liveIdx >= 0 ? liveIdx : sel, 0, kSpeedSourceCount - 1)];
                const wchar_t* what = phase == SPEED_UPLOAD ? L"upload" : (phase == SPEED_DOWNLOAD ? L"download" : L"latency");
                status = std::wstring(L"Testing ") + src.name + L" \u00B7 " + what + L"\u2026";
                statusCol = pal.accentWarm;
            } else if (g_speedSweep.load() && running) {
                wchar_t b[64];
                swprintf(b, 64, L"Tester %d / %d", std::min(g_speedSweepPos.load(), kSpeedSourceCount - 1) + 1, kSpeedSourceCount);
                status = b;
                statusCol = pal.muted;
            } else if (running) {
                status = L"Waiting for the region ping\u2026";
            } else if (!note.empty()) {
                status = note;
                statusCol = pal.warn;
            } else {
                // Worst case of "Test all": every byte cap reached and both phases of every tester
                // running their full warm-up + measured window, plus the latency probes and ping.
                int uploaders = 0;
                for (int i = 0; i < kSpeedSourceCount; i++) if (kSpeedSources[i].canUpload) uploaders++;
                const int phaseSec = (int)((kSpeedWarmupMs + kSpeedMeasureMs) / 1000);
                const int64_t totalMb = ((int64_t)kSpeedDownCapBytes * kSpeedSourceCount + (int64_t)kSpeedUpCapBytes * uploaders) / 1000000;
                const int64_t maxSec = (int64_t)(kSpeedSourceCount + uploaders) * phaseSec + kSpeedLatencyProbes + 8;
                wchar_t b[96];
                swprintf(b, 96, L"Test all: up to %lld MB \u00B7 about %lld min", (long long)totalMb, (long long)((maxSec + 59) / 60));
                status = b;
            }
        } else {
            if (regionNow) {
                statusCol = pal.accentWarm;
                wchar_t b[64];
                swprintf(b, 64, L"Pinging %d / %d\u2026", std::min(g_latencyDone.load(), kLatencyEndpointCount), kLatencyEndpointCount);
                status = b;
            } else if (running && g_speedSweep.load()) {
                status = L"Queued after the testers";
            } else if (running) {
                status = L"Pinging\u2026";
                statusCol = pal.accentWarm;
            } else {
                uint64_t newest = 0;
                int measured = 0;
                for (const LatencyResult& lr : lat) if (lr.valid) { measured++; newest = std::max(newest, lr.whenUnix); }
                status = measured > 0 ? L"Updated " + SpeedLocalTimeText(newest) : L"Not measured yet  \u00B7  Ping all";
            }
        }
        const REAL stX = L.speedSubOuter.GetRight() + 10 * s;
        DrawFittedText(g, status, F.tiny, statusCol, stX, L.speedSubOuter.Y, std::max<REAL>(0.0f, view.GetRight() - stX), L.speedSubOuter.Height,
                       StringAlignmentFar, 0.0f, 0.6f);
        // Column labels: quiet small caps, right-aligned over the right-aligned figures below,
        // with a strong hairline between the labels and the first row.
        const REAL labelY = L.speedSubOuter.GetBottom() + 2 * s, labelH = std::max<REAL>(10 * s, view.Y + headH - labelY - 2 * s);
        if (historyView) {
            DrawFittedText(g, L"DOWNLOAD", F.label, pal.muted, downX, labelY, downW, labelH, StringAlignmentFar, 0.0f, 0.7f);
            DrawFittedText(g, L"UPLOAD", F.label, pal.muted, upX, labelY, upW, labelH, StringAlignmentFar, 0.0f, 0.7f);
        } else if (!pingView) {
            DrawFittedText(g, L"PING", F.label, pal.muted, pingX, labelY, pingW, labelH, StringAlignmentFar, 0.0f, 0.7f);
            DrawFittedText(g, L"DOWNLOAD", F.label, pal.muted, downX, labelY, downW, labelH, StringAlignmentFar, 0.0f, 0.7f);
            DrawFittedText(g, L"UPLOAD", F.label, pal.muted, upX, labelY, upW, labelH, StringAlignmentFar, 0.0f, 0.7f);
        } else {
            DrawFittedText(g, L"PING", F.label, pal.muted, latX, labelY, latW, labelH, StringAlignmentFar, 0.0f, 0.7f);
            DrawFittedText(g, L"JITTER", F.label, pal.muted, jitX, labelY, jitW, labelH, StringAlignmentFar, 0.0f, 0.7f);
        }
        DrawHairline(g, view.X, view.Y + headH - 1 * s, w, pal.hairlineBright, std::max(1.0f, std::round(s)));
    }

    // --- Scrolled list, clipped below the fixed header ---
    g.SetClip(RectF(view.X - 8 * s, view.Y + headH, view.Width + 28 * s, std::max<REAL>(0.0f, view.Height - headH)));
    const REAL row0 = view.Y + headH - scroll;

    // Flat row metrics shared by the tester / history / ping lists (same rhythm as the Apps table).
    const REAL listBandX = view.X - 8 * s, listBandW = w + 16 * s;
    const REAL listNameH = std::ceil(F.bodyBold.GetHeight(&g));
    const REAL listSubH = std::ceil(F.tiny.GetHeight(&g));
    const REAL listNumH = std::max<REAL>(20.0f * s, std::ceil(F.monoBold.GetHeight(&g)));

    if (!pingView && !historyView) {
        // Testers, fastest download first; testers without a result follow in table order.
        const std::vector<int> order = SpeedSortedTesterOrder(testers);
        for (int k = 0; k < (int)order.size(); k++) {
            const int i = order[(size_t)k];
            RectF r(view.X, row0 + k * rowH, w, rowH);
            if (r.GetBottom() < view.Y + headH - 1 || r.Y > view.Y + view.Height + 1) continue;
            const SpeedSource& src = kSpeedSources[i];
            const SpeedResult tr = i < (int)testers.size() ? testers[(size_t)i] : SpeedResult{};
            const bool isSel = i == sel;
            const bool isActive = running && activeSrc == i;
            const float hv = running ? 0.0f : g_anim.hover[(int)HIT_SPEED_ROW_0 + i];
            // Flat bands: hover = surface2 mix, selection = surface2 + accent tick, running = soft accent tint + tick.
            if (isActive) {
                FillRoundRect(g, listBandX, r.Y, listBandW, rowH, 0.0f, MixColor(pal.surface2, pal.accent, 0.20f));
                FillRoundRect(g, listBandX, r.Y + rowH * 0.24f, 2.5f * s, rowH * 0.52f, 1.25f * s, pal.accent);
            } else if (isSel) DrawRowSelected(g, view, r.Y, rowH, pal, s);
            else if (hv > 0.01f) FillRoundRect(g, listBandX, r.Y, listBandW, rowH, 0.0f, MixColor(pal.surface, pal.surface2, ClampFloat(hv, 0.0f, 1.0f)));
            if (k + 1 < (int)order.size()) DrawHairline(g, view.X, r.Y + rowH - 1.0f, w, pal.hairline, 1.0f);

            const REAL nameX = r.X + 2 * s, nameW = w * 0.46f - 8 * s;
            const REAL textTop = r.Y + std::max<REAL>(2.0f * s, (rowH - (listNameH + listSubH)) / 2.0f);
            DrawFittedText(g, src.name, F.bodyBold, pal.text, nameX, textTop, nameW, listNameH, StringAlignmentNear, 0.0f, 0.74f);
            std::wstring sub = src.region;
            Color subCol = pal.faint;
            if (isActive) {
                if (SpeedLiveWarming()) sub = L"warming up\u2026";
                else sub = phase == SPEED_UPLOAD ? L"measuring upload\u2026" : (phase == SPEED_DOWNLOAD ? L"measuring download\u2026" : L"measuring latency\u2026");
                subCol = pal.accentWarm;
            } else if (isSel) {
                subCol = pal.muted;
            }
            DrawFittedText(g, sub, F.tiny, subCol, nameX, textTop + listNameH, nameW, listSubH, StringAlignmentNear, 0.0f, 0.8f);

            std::wstring pingTxt = L"\u2014", downTxt = L"\u2014", upTxt = L"\u2014";
            bool pingOk = false, downOk = false, upOk = false;
            if (isActive && haveLive) {
                if (live.latencyMs > 0.0) { pingTxt = FormatMs(live.latencyMs) + L" ms"; pingOk = true; }
                else if (phase == SPEED_LATENCY) pingTxt = L"\u2026";
                if (live.downMB > 0.0) { downTxt = FormatMbps(live.downMbps) + L" Mbps"; downOk = true; }
                else if (phase == SPEED_DOWNLOAD) { downTxt = SpeedLiveWarming() ? std::wstring(L"\u2026") : FormatMbps(SpeedLivePhaseMbps()) + L" Mbps"; downOk = true; }
                if (!src.canUpload) upTxt = L"n/a";
                else if (live.upMB > 0.0) { upTxt = FormatMbps(live.upMbps) + L" Mbps"; upOk = true; }
                else if (phase == SPEED_UPLOAD) { upTxt = SpeedLiveWarming() ? std::wstring(L"\u2026") : FormatMbps(SpeedLivePhaseMbps()) + L" Mbps"; upOk = true; }
            } else if (!isActive && tr.valid) {
                if (tr.latencyMs > 0.0) { pingTxt = FormatMs(tr.latencyMs) + L" ms"; pingOk = true; }
                if (tr.downMB > 0.0) { downTxt = FormatMbps(tr.downMbps) + L" Mbps"; downOk = true; }
                if (tr.upMB > 0.0) { upTxt = FormatMbps(tr.upMbps) + L" Mbps"; upOk = true; }
                else if (!src.canUpload) upTxt = L"n/a";
            } else if (!src.canUpload) {
                upTxt = L"n/a";
            }
            const Color downCol = (isActive || i == bestIdx) && downOk ? pal.accentWarm : (downOk ? pal.text : pal.faint);
            const REAL numY = r.Y + (rowH - listNumH) / 2.0f;
            DrawFittedText(g, pingTxt, F.mono, (pingOk || pingTxt == L"\u2026") ? pal.text : pal.faint, pingX, numY, pingW, listNumH, StringAlignmentFar, 0.0f, 0.62f);
            DrawFittedText(g, downTxt, F.monoBold, downCol, downX, numY, downW, listNumH, StringAlignmentFar, 0.0f, 0.62f);
            DrawFittedText(g, upTxt, F.mono, upOk ? pal.text : pal.faint, upX, numY, upW, listNumH, StringAlignmentFar, 0.0f, 0.62f);
        }
    } else if (historyView) {
        // History: trend chart of every finished measurement, then the newest-first list.
        if (hist.empty()) {
            DrawEmptyState(g, RectF(view.X, view.Y + headH, w, 48 * s), L"No saved tests yet",
                           L"Run a speed test and every finished measurement is kept here.", pal, F, s);
        } else {
            const REAL chartH = L.speedHistoryChartH;
            DrawSpeedHistoryChart(g, RectF(view.X, row0, w, chartH), hist, pal, F, s);
            for (int k = 0; k < (int)hist.size(); k++) {
                const SpeedResult& hr = hist[(size_t)(hist.size() - 1 - (size_t)k)];
                const REAL rY = row0 + chartH + k * rowH;
                if (rY + rowH < view.Y + headH - 1 || rY > view.Y + view.Height + 1) continue;
                if (k + 1 < (int)hist.size()) DrawHairline(g, view.X, rY + rowH - 1.0f, w, pal.hairline, 1.0f);
                const int sidx = SpeedSourceIndexById(hr.id);
                const std::wstring nm = sidx >= 0 ? std::wstring(kSpeedSources[sidx].name) : std::wstring(L"Saved test");
                const REAL textTop = rY + std::max<REAL>(2.0f * s, (rowH - (listNameH + listSubH)) / 2.0f);
                DrawFittedText(g, nm, F.bodyBold, pal.text, view.X + 2 * s, textTop, w * 0.46f - 8 * s, listNameH, StringAlignmentNear, 0.0f, 0.74f);
                std::wstring sub = SpeedLocalTimeText(hr.whenUnix);
                if (hr.latencyMs > 0.0) sub += L" \u00B7 " + FormatMs(hr.latencyMs) + L" ms";
                if (hr.loadedMs > 0.0) sub += L" \u00B7 loaded " + FormatMs(hr.loadedMs) + L" ms";
                DrawFittedText(g, sub, F.tiny, pal.faint, view.X + 2 * s, textTop + listNameH, w * 0.46f - 8 * s, listSubH, StringAlignmentNear, 0.0f, 0.8f);
                const bool downOk = hr.downMB > 0.0, upOk = hr.upMB > 0.0;
                const REAL numY = rY + (rowH - listNumH) / 2.0f;
                DrawFittedText(g, downOk ? FormatMbps(hr.downMbps) + L" Mbps" : std::wstring(L"\u2014"), F.monoBold,
                               downOk ? pal.down : pal.faint, downX, numY, downW, listNumH, StringAlignmentFar, 0.0f, 0.62f);
                DrawFittedText(g, upOk ? FormatMbps(hr.upMbps) + L" Mbps" : std::wstring(L"\u2014"), F.mono,
                               upOk ? pal.up : pal.faint, upX, numY, upW, listNumH, StringAlignmentFar, 0.0f, 0.62f);
            }
        }
    } else {
        // Ping testers: measured regions first, fastest (lowest ms) to slowest; unmeasured ones
        // follow in table order.
        std::vector<int> order;
        order.reserve((size_t)kLatencyEndpointCount);
        for (int i = 0; i < kLatencyEndpointCount && i < (int)lat.size(); i++) if (lat[(size_t)i].valid) order.push_back(i);
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return lat[(size_t)a].ms < lat[(size_t)b].ms; });
        for (int i = 0; i < kLatencyEndpointCount && i < (int)lat.size(); i++) if (!lat[(size_t)i].valid) order.push_back(i);

        for (int k = 0; k < (int)order.size(); k++) {
            const REAL rY = row0 + k * regH;
            if (rY + regH < view.Y + headH - 1 || rY > view.Y + view.Height + 1) continue;
            const LatencyEndpoint& ep = kLatencyEndpoints[order[(size_t)k]];
            const LatencyResult& lr = lat[(size_t)order[(size_t)k]];
            if (k + 1 < (int)order.size()) DrawHairline(g, view.X, rY + regH - 1.0f, w, pal.hairline, 1.0f);
            DrawFittedText(g, ep.name, F.body, lr.valid ? pal.text : pal.muted, view.X + 2 * s, rY, w * 0.54f - 4 * s, regH, StringAlignmentNear, 0.0f, 0.72f);
            DrawFittedText(g, lr.valid ? FormatMs(lr.ms) + L" ms" : std::wstring(L"\u2014"), F.monoBold, lr.valid ? pal.text : pal.faint, latX, rY, latW, regH,
                           StringAlignmentFar, 0.0f, 0.62f);
            DrawFittedText(g, lr.valid ? L"\u00B1" + FormatMs(lr.jitterMs) + L" ms" : std::wstring(L"\u2014"), F.mono, lr.valid ? pal.muted : pal.faint, jitX, rY, jitW, regH,
                           StringAlignmentFar, 0.0f, 0.62f);
        }
    }
    g.ResetClip();
    DrawScrollbar(g, view, scroll, (int)std::ceil(L.speedContentH), pal, s);
}

