// ===========================================================================
// Apps inspector: daily-usage graph (7 / 30 days)
// ===========================================================================
// Axis ceiling for the inspector's daily-usage graph: the smallest 1-1.5-2-2.5-3-4-5-8 step
// (in bytes, 1024-based like FormatBytes) at or above the biggest single day. 0 when flat.
static double DayUsageAxisMax(uint64_t peakBytes) {
    if (peakBytes == 0) return 0.0;
    static const double kMantissa[8] = {1.0, 1.5, 2.0, 2.5, 3.0, 4.0, 5.0, 8.0};
    double unit = 1.0;
    for (int tier = 0; tier < 5; tier++) {
        for (double m : kMantissa) {
            const double candidate = m * unit;
            if ((double)peakBytes <= candidate * (1.0 + 1e-9)) return candidate;
        }
        unit *= 1024.0;
    }
    return 8.0 * unit;
}

// Line graph of one app's daily usage: download as a solid line with a soft fill beneath it,
// upload as a dashed line, both scaled to the same ceiling. Points sit at their slot centres
// (oldest on the left), so the hover guide (hoverIndex, hoverAlpha) lines up with the date
// labels drawn underneath. Returns the ceiling in bytes (0 when flat).
static double DrawDailyUsageGraph(Graphics& g, const RectF& plot, const std::vector<Flow>& days, int hoverIndex,
                                  float hoverAlpha, REAL reveal, const Palette& pal, const PopupFonts& F, REAL s) {
    const int count = (int)days.size();
    if (count <= 0 || plot.Width <= 20 * s || plot.Height <= 16 * s) return 0.0;
    uint64_t peak = 0;
    for (const Flow& f : days) peak = std::max(peak, std::max(f.down, f.up));
    const double axisMax = DayUsageAxisMax(peak);
    const REAL rad = 6.0f * s;
    FillRoundRect(g, plot.X, plot.Y, plot.Width, plot.Height, rad, MixColor(pal.surface, pal.ground, 0.55f));
    StrokeRoundRect(g, plot.X + 0.5f, plot.Y + 0.5f, plot.Width - 1.0f, plot.Height - 1.0f, rad, pal.hairline, 1.0f);

    // Grid: three quarter lines across and six vertical divisions, inset from the rounded frame.
    {
        Pen gp(WithAlpha(pal.muted, 34), 1.0f);
        gp.SetAlignment(PenAlignmentInset);
        for (int i = 1; i < 4; i++) {
            const REAL y = plot.GetBottom() - plot.Height * (REAL)i / 4.0f;
            g.DrawLine(&gp, plot.X + 3 * s, y, plot.GetRight() - 3 * s, y);
        }
        const int vdiv = 6;
        for (int i = 1; i < vdiv; i++) {
            const REAL x = plot.X + plot.Width * (REAL)i / (REAL)vdiv;
            g.DrawLine(&gp, x, plot.Y + 3 * s, x, plot.GetBottom() - 3 * s);
        }
    }

    const REAL slot = plot.Width / (REAL)count;
    const REAL usableH = std::max<REAL>(4.0f, plot.Height - 24.0f * s);   // leaves the legend row clear
    const REAL baseY = plot.GetBottom() - 5.0f * s;
    const float k = EaseOutCubic(reveal);
    auto yFor = [&](double v) -> REAL {
        if (axisMax <= 0.0 || !std::isfinite(v) || v <= 0.0) return baseY;
        return baseY - (REAL)std::min(1.0, v / axisMax) * usableH * (REAL)k;
    };
    std::vector<PointF> downPts((size_t)count), upPts((size_t)count);
    for (int i = 0; i < count; i++) {
        const REAL x = plot.X + ((REAL)i + 0.5f) * slot;
        downPts[(size_t)i] = PointF(x, yFor((double)days[(size_t)i].down));
        upPts[(size_t)i] = PointF(x, yFor((double)days[(size_t)i].up));
    }

    g.SetClip(RectF(plot.X + 1 * s, plot.Y + 1 * s, plot.Width - 2 * s, plot.Height - 2 * s));
    if (axisMax <= 0.0) {
        Pen zero(WithAlpha(pal.muted, 80), std::max<REAL>(1.2f, 1.4f * s));
        g.DrawLine(&zero, plot.X + 4 * s, baseY, plot.GetRight() - 4 * s, baseY);
    } else {
        // Download: soft gradient fill to the baseline, then the solid line.
        GraphicsPath area;
        area.AddLines(downPts.data(), count);
        area.AddLine(downPts.back().X, baseY, downPts.front().X, baseY);
        area.CloseFigure();
        const REAL fillTop = baseY - usableH;
        LinearGradientBrush fill(RectF(plot.X, fillTop, plot.Width, std::max<REAL>(1.0f, baseY - fillTop)),
                                 WithAlpha(pal.down, (BYTE)lround(84 * (0.35f + 0.65f * k))), WithAlpha(pal.down, 2),
                                 LinearGradientModeVertical);
        fill.SetWrapMode(WrapModeTileFlipXY);
        g.FillPath(&fill, &area);
        if (count == 1) {
            const REAL d = 6.0f * s;
            SolidBrush bd(pal.down), bu(pal.up);
            g.FillEllipse(&bd, downPts[0].X - d / 2, downPts[0].Y - d / 2, d, d);
            g.FillEllipse(&bu, upPts[0].X - d / 2, upPts[0].Y - d / 2, d, d);
        } else {
            Pen pDown(pal.down, std::max<REAL>(1.6f, 1.8f * s));
            pDown.SetLineJoin(LineJoinRound); pDown.SetStartCap(LineCapRound); pDown.SetEndCap(LineCapRound);
            GraphicsPath downPath;
            downPath.AddLines(downPts.data(), count);
            g.DrawPath(&pDown, &downPath);
            Pen pUp(WithAlpha(pal.up, 235), std::max<REAL>(1.4f, 1.6f * s));
            const REAL dash[2] = {3.2f, 2.4f};
            pUp.SetDashPattern(dash, 2);
            pUp.SetDashCap(DashCapRound);
            GraphicsPath upPath;
            upPath.AddLines(upPts.data(), count);
            g.DrawPath(&pUp, &upPath);
            // Marker on the newest day so "today" reads at a glance.
            SolidBrush endDot(pal.down);
            g.FillEllipse(&endDot, downPts.back().X - 2.3f * s, downPts.back().Y - 2.3f * s, 4.6f * s, 4.6f * s);
        }
        // Hover: vertical guide through the slot centre and a dot on each line.
        if (hoverIndex >= 0 && hoverIndex < count && hoverAlpha > 0.02f) {
            const REAL hx = plot.X + ((REAL)hoverIndex + 0.5f) * slot;
            Pen ch(WithAlpha(pal.muted, (BYTE)lround(hoverAlpha * 130)), std::max(1.0f, s));
            g.DrawLine(&ch, hx, plot.Y + 2 * s, hx, plot.GetBottom() - 2 * s);
            const REAL d = 6.0f * s;
            SolidBrush bd(pal.down), bu(pal.up);
            g.FillEllipse(&bd, hx - d / 2, downPts[(size_t)hoverIndex].Y - d / 2, d, d);
            g.FillEllipse(&bu, hx - d / 2, upPts[(size_t)hoverIndex].Y - d / 2, d, d);
        }
    }
    g.ResetClip();

    // Legend in the top-left corner (solid Receive, dashed Send); ceiling in the top-right.
    const REAL pad = 9.0f * s, cy = plot.Y + 10.5f * s;
    {
        REAL lx = plot.X + pad;
        Pen p(pal.down, std::max<REAL>(1.6f, 1.8f * s));
        p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
        g.DrawLine(&p, lx, cy, lx + 13 * s, cy);
        lx += 18 * s;
        const std::wstring dText = L"Receive";
        const REAL dw = std::ceil(MeasureText(g, dText, F.tiny).Width) + 2 * s;
        DrawTextIn(g, dText, F.tiny, pal.muted, lx, cy - 8 * s, dw, 16 * s, StringAlignmentNear);
        lx += dw + 10 * s;
        Pen pu(WithAlpha(pal.up, 235), std::max<REAL>(1.4f, 1.6f * s));
        const REAL dash[2] = {2.4f, 2.0f};
        pu.SetDashPattern(dash, 2);
        pu.SetDashCap(DashCapRound);
        g.DrawLine(&pu, lx, cy, lx + 13 * s, cy);
        lx += 18 * s;
        const std::wstring uText = L"Send";
        const REAL uw = std::ceil(MeasureText(g, uText, F.tiny).Width) + 2 * s;
        DrawTextIn(g, uText, F.tiny, pal.muted, lx, cy - 8 * s, uw, 16 * s, StringAlignmentNear);
    }
    const std::wstring scaleText = axisMax > 0.0 ? FormatBytes((uint64_t)llround(axisMax)) : L"0";
    DrawTextIn(g, scaleText, F.tiny, axisMax > 0.0 ? pal.muted : pal.faint, plot.X + plot.Width * 0.5f, plot.Y + 4 * s,
               plot.Width * 0.5f - pad, 14 * s, StringAlignmentFar);
    return axisMax;
}

// Floating hover card for the daily-usage graph: the day (with Today/Yesterday hint), then
// download (left) / upload (right) and the day's total. Floats above the pointer and stays
// inside the inspector card.
static void DrawTrendHoverTip(Graphics& g, const RectF& panel, REAL cursorX, REAL cursorY, float alpha,
                              const std::wstring& dayLabel, const Flow& f, const Palette& pal,
                              const PopupFonts& F, REAL s) {
    if (alpha <= 0.02f) return;
    const BYTE a = (BYTE)ClampInt((int)lround(alpha * 255.0f), 0, 255);
    const REAL boxW = 204 * s, boxH = 72 * s, gap = 12 * s;
    const REAL x = std::max(panel.X + 8 * s, std::min(cursorX - boxW / 2.0f, panel.GetRight() - boxW - 8 * s));
    const REAL y = std::max(panel.Y + 4 * s, cursorY - gap - boxH);
    const REAL rad = RCtrl(s);
    FillRoundRect(g, x, y, boxW, boxH, rad, WithAlpha(pal.tooltipBg, a));
    StrokeRoundRect(g, x + 0.5f, y + 0.5f, boxW - 1.0f, boxH - 1.0f, rad, WithAlpha(pal.tooltipBorder, a), 1.0f);
    DrawTextIn(g, dayLabel, F.tiny, WithAlpha(pal.muted, a), x + 12 * s, y + 6 * s, boxW - 24 * s, 16 * s, StringAlignmentNear, true);
    const REAL cellW = boxW - 24 * s, halfW = (cellW - 8 * s) / 2.0f;
    // Left: receive (down arrow + bytes). Right: send (up arrow + bytes), shrinking to fit.
    DrawArrowIcon(g, x + 17 * s, y + 35 * s, 9.5f * s, true, WithAlpha(pal.down, a), std::max((REAL)1.4f, 1.6f * s));
    DrawFittedText(g, FormatBytes(f.down), F.bodyBold, WithAlpha(pal.text, a), x + 25 * s, y + 25 * s, halfW - 13 * s, 20 * s, StringAlignmentNear, 0.0f, 0.62f);
    const std::wstring ut = FormatBytes(f.up);
    REAL ratio = 1.0f;
    const SizeF sz = MeasureText(g, ut, F.bodyBold);
    const REAL avail = halfW - 15 * s;
    if (sz.Width > avail && sz.Width > 0.0f) ratio = std::max(0.62f, avail / sz.Width);
    const REAL textW = (REAL)std::ceil(sz.Width * ratio) + 2 * s;
    const REAL sx0 = x + boxW - 12 * s - (15 * s + textW);
    DrawArrowIcon(g, sx0 + 5 * s, y + 35 * s, 9.5f * s, false, WithAlpha(pal.up, a), std::max((REAL)1.4f, 1.6f * s));
    DrawFittedText(g, ut, F.bodyBold, WithAlpha(pal.text, a), sx0 + 15 * s, y + 25 * s, textW, 20 * s, StringAlignmentNear, 0.0f, 0.62f);
    DrawHairline(g, x + 12 * s, y + 48 * s, boxW - 24 * s, WithAlpha(pal.hairline, a), std::max(1.0f, std::round(s)));
    DrawTextIn(g, L"Total", F.tiny, WithAlpha(pal.muted, a), x + 12 * s, y + 51 * s, 60 * s, 16 * s, StringAlignmentNear);
    DrawFittedText(g, FormatBytes(f.Total()), F.tinyBold, WithAlpha(pal.text, a), x + boxW - 12 * s - 130 * s, y + 51 * s, 130 * s, 16 * s, StringAlignmentFar, 0.0f, 0.62f);
}

static std::wstring RangeLabel(int startMin, int endMin) {
    return FormatClock(startMin) + L"\u2013" + (endMin >= 1440 ? L"24:00" : FormatClock(endMin));
}
static std::wstring DayLabelWithHint(int32_t day, int32_t today) {
    std::wstring s = FormatDayShort(day);
    if (day == today) s += L" (Today)";
    else if (day == today - 1) s += L" (Yesterday)";
    return s;
}

