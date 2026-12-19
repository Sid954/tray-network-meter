// ===========================================================================
// DPI, Typography, GDI+ Primitives & App Icon Cache
// ===========================================================================
static double GetScaleForWindow(HWND hwnd) {
    using GetDpiForWindow_t = UINT(WINAPI*)(HWND);
    static GetDpiForWindow_t getDpiForWindow = nullptr;
    static bool resolved = false;
    if (!resolved) {
        resolved = true;
        if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) getDpiForWindow = (GetDpiForWindow_t)GetProcAddress(user32, "GetDpiForWindow");
    }
    UINT dpi = (getDpiForWindow && hwnd) ? getDpiForWindow(hwnd) : 0;
    return (double)(dpi ? dpi : 96) / 96.0;
}

static StringFormat* CloneTypoFormat(StringAlignment align, bool ellipsis) {
    StringFormat* fmt = StringFormat::GenericTypographic()->Clone();
    if (ellipsis) {
        fmt->SetFormatFlags(StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
        fmt->SetTrimming(StringTrimmingEllipsisCharacter);
    } else {
        fmt->SetFormatFlags(fmt->GetFormatFlags() | StringFormatFlagsNoWrap | StringFormatFlagsMeasureTrailingSpaces);
        fmt->SetTrimming(StringTrimmingNone);
    }
    fmt->SetAlignment(align);
    fmt->SetLineAlignment(StringAlignmentCenter);
    return fmt;
}

static const StringFormat* NearFormat() { static StringFormat* f = CloneTypoFormat(StringAlignmentNear, false); return f; }
static const StringFormat* CenterFormat() { static StringFormat* f = CloneTypoFormat(StringAlignmentCenter, false); return f; }
static const StringFormat* FarFormat() { static StringFormat* f = CloneTypoFormat(StringAlignmentFar, false); return f; }
static const StringFormat* EllipsisNearFormat() { static StringFormat* f = CloneTypoFormat(StringAlignmentNear, true); return f; }
static const StringFormat* EllipsisFarFormat() { static StringFormat* f = CloneTypoFormat(StringAlignmentFar, true); return f; }

static SizeF MeasureText(Graphics& g, const std::wstring& text, const Font& font) {
    RectF layout(0, 0, 10000, 1000), out;
    g.MeasureString(text.c_str(), (INT)text.size(), &font, layout, NearFormat(), &out);
    return SizeF(out.Width, out.Height);
}

static void DrawTextIn(Graphics& g, const std::wstring& text, const Font& font, const Color& color,
                       REAL x, REAL y, REAL w, REAL h, StringAlignment align = StringAlignmentNear, bool ellipsis = false) {
    if (text.empty() || w <= 0) return;
    const StringFormat* fmt = ellipsis
        ? (align == StringAlignmentFar ? EllipsisFarFormat() : (align == StringAlignmentCenter ? CenterFormat() : EllipsisNearFormat()))
        : (align == StringAlignmentFar ? FarFormat() : (align == StringAlignmentCenter ? CenterFormat() : NearFormat()));
    RectF rect(x, y, w, h);
    SolidBrush brush(color);
    g.DrawString(text.c_str(), (INT)text.size(), &font, rect, fmt, &brush);
}

// Round 18 font helper (defined with the embedded-font block further down): the same face and
// style as `base` at a different size. It never clones a FontFamily out of Font::GetFamily():
// for the bundled private faces that corrupts GDI+ state and crashes the process, so the face
// is resolved by name through GetLogFontW instead.
static Font MakeResizedFont(Graphics& g, const Font& base, REAL size);

// Single-line text that shrinks its font (down to minRatio) to fit the box instead of clipping, then ellipsizes.
static void DrawFittedText(Graphics& g, const std::wstring& text, const Font& font, const Color& color,
                           REAL x, REAL y, REAL w, REAL h, StringAlignment align = StringAlignmentNear,
                           REAL padX = 0.0f, REAL minRatio = 0.72f) {
    if (text.empty() || w <= 0) return;
    REAL avail = w - padX * 2.0f;
    if (avail <= 1.0f) return;
    SizeF sz = MeasureText(g, text, font);
    if (sz.Width > avail && sz.Width > 0.0f) {
        REAL ratio = std::max(minRatio, avail / sz.Width);
        if (ratio < 0.985f) {
            Font fitted = MakeResizedFont(g, font, std::max(6.0f, font.GetSize() * ratio));
            DrawTextIn(g, text, fitted, color, x + padX, y, avail, h, align, true);
            return;
        }
    }
    DrawTextIn(g, text, font, color, x + padX, y, avail, h, align, true);
}

static void AddRoundRect(GraphicsPath& path, REAL x, REAL y, REAL w, REAL h, REAL r) {
    REAL d = std::min(r * 2, std::min(w, h));
    if (d <= 0) { path.AddRectangle(RectF(x, y, w, h)); return; }
    path.AddArc(x, y, d, d, 180, 90);
    path.AddArc(x + w - d, y, d, d, 270, 90);
    path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    path.AddArc(x, y + h - d, d, d, 90, 90);
    path.CloseFigure();
}

static void FillRoundRect(Graphics& g, REAL x, REAL y, REAL w, REAL h, REAL r, const Color& c) {
    if (c.GetA() == 0 || w <= 0 || h <= 0) return;
    GraphicsPath path;
    AddRoundRect(path, x, y, w, h, r);
    SolidBrush brush(c);
    g.FillPath(&brush, &path);
}

static void StrokeRoundRect(Graphics& g, REAL x, REAL y, REAL w, REAL h, REAL r, const Color& c, REAL thickness = 1.0f) {
    if (c.GetA() == 0 || w <= 0 || h <= 0) return;
    GraphicsPath path;
    AddRoundRect(path, x, y, w, h, r);
    Pen pen(c, thickness);
    g.DrawPath(&pen, &path);
}

static void FillRoundRectGradient(Graphics& g, REAL x, REAL y, REAL w, REAL h, REAL r, const Color& topC, const Color& botC) {
    if (w <= 0 || h <= 0) return;
    GraphicsPath path;
    AddRoundRect(path, x, y, w, h, r);
    LinearGradientBrush brush(RectF(x, y, w, std::max(1.0f, h)), topC, botC, LinearGradientModeVertical);
    brush.SetWrapMode(WrapModeTileFlipXY);
    g.FillPath(&brush, &path);
}

static void FillRoundRectCornersGradient(Graphics& g, REAL x, REAL y, REAL w, REAL h, REAL r,
                                         bool roundTop, bool roundBottom, const Color& topC, const Color& botC) {
    if (w <= 0 || h <= 0) return;
    if (roundTop && roundBottom) { FillRoundRectGradient(g, x, y, w, h, r, topC, botC); return; }
    r = std::min(r, std::min(w, h) / 2.0f);
    GraphicsPath path;
    if (r <= 0.1f) path.AddRectangle(RectF(x, y, w, h));
    else if (roundTop) {
        REAL d = r * 2;
        path.AddArc(x, y, d, d, 180, 90); path.AddArc(x + w - d, y, d, d, 270, 90);
        path.AddLine(x + w, y + r, x + w, y + h); path.AddLine(x + w, y + h, x, y + h); path.AddLine(x, y + h, x, y + r);
        path.CloseFigure();
    } else {
        REAL d = r * 2;
        path.AddArc(x + w - d, y + h - d, d, d, 0, 90); path.AddArc(x, y + h - d, d, d, 90, 90);
        path.AddLine(x, y + h - r, x, y); path.AddLine(x, y, x + w, y); path.AddLine(x + w, y, x + w, y + h - r);
        path.CloseFigure();
    }
    LinearGradientBrush brush(RectF(x, y, w, std::max(1.0f, h)), topC, botC, LinearGradientModeVertical);
    brush.SetWrapMode(WrapModeTileFlipXY);
    g.FillPath(&brush, &path);
}

static bool FontFamilyAvailable(const wchar_t* name) {
    FontFamily ff(name);
    return ff.GetLastStatus() == Ok && ff.IsAvailable();
}

static std::wstring ResolveFontFamily(const std::wstring& requested) {
    if (!requested.empty() && FontFamilyAvailable(requested.c_str())) return requested;
    static const std::wstring cached = FontFamilyAvailable(L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
    return cached;
}

static std::wstring ResolveDisplayFamily(const std::wstring& requested) {
    if (!requested.empty()) return ResolveFontFamily(requested);
    static const std::wstring cached = FontFamilyAvailable(L"Segoe UI Variable Display") ? L"Segoe UI Variable Display" : ResolveFontFamily(L"");
    return cached;
}

