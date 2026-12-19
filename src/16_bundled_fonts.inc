// ---------------------------------------------------------------------------
// Round 18: bundled design fonts
// ---------------------------------------------------------------------------
// Instrument Sans (UI) and JetBrains Mono (every number) ship inside the mod as base64 font
// data (see the blob section at the end of this file, SIL Open Font License 1.1). On first use
// the four faces (Regular + Bold of each) are decoded and registered with the current process:
//   - GDI AddFontMemResourceEx makes them visible to GDI text as well;
//   - a GDI+ PrivateFontCollection gives us FontFamily objects that PopupFonts is built from.
// No Windows font installation is needed, and the dashboard looks the same on every machine.
// If registration ever fails (e.g. GDI+ is not up yet in some host), every helper below falls
// back to the installed-face lookup the earlier builds used.
static const char* EmbeddedFontBase64(int index);   // defined at the end of this file

static std::vector<BYTE> DecodeBase64(const char* b64) {
    std::vector<BYTE> out;
    if (!b64) return out;
    size_t len = strlen(b64);
    out.reserve(len / 4 * 3 + 3);
    unsigned acc = 0;
    int bits = 0;
    for (size_t i = 0; i < len; i++) {
        const char c = b64[i];
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else continue;   // '=' padding and line breaks are ignored
        acc = (acc << 6) | (unsigned)v;
        bits += 6;
        if (bits >= 8) { bits -= 8; out.push_back((BYTE)((acc >> bits) & 0xFF)); }
    }
    return out;
}

struct EmbeddedFontState {
    bool tried = false;
    bool uiOk = false, monoOk = false;
    // Decoded TTF bytes, kept for the whole process lifetime (GDI+ reads straight from them).
    std::vector<BYTE> buffers[4];
    // One private collection per face. GDI+ merges several files with the same family name
    // unreliably inside one private collection (a second face can invalidate the family), so
    // each bundled file gets its own collection. Collections and families are heap-owned and
    // never freed: every Font made from them must outlive shutdown of the mod's GDI+.
    // Index: 0 Instrument Sans Regular, 1 Instrument Sans Bold, 2 JetBrains Mono Regular,
    // 3 JetBrains Mono Bold.
    PrivateFontCollection* pfc[4] = {};
    FontFamily* face[4] = {};
};
static EmbeddedFontState g_embFonts;
static std::mutex g_embFontMutex;
// GDI+ must be running before any of this is touched: creating a PrivateFontCollection or
// adding memory fonts before GdiplusStartup crashes, and font data decoded too early is not
// picked up correctly. Wh_ModInit (and the test harness) set this flag right after a
// successful GdiplusStartup; until then every helper below uses the installed-face fallbacks.
static std::atomic<bool> g_gdiplusReady{false};

static void EnsureEmbeddedFonts() {
    if (g_embFonts.tried) return;
    if (!g_gdiplusReady.load()) return;
    std::lock_guard<std::mutex> lock(g_embFontMutex);
    EmbeddedFontState& st = g_embFonts;
    if (st.tried) return;
    st.tried = true;
    for (int i = 0; i < 4; i++) {
        st.buffers[i] = DecodeBase64(EmbeddedFontBase64(i));
        if (st.buffers[i].size() < 12) continue;
        // GDI registration (best effort): lets GDI-drawn text see the faces too.
        DWORD installed = 0;
        AddFontMemResourceEx(st.buffers[i].data(), (DWORD)st.buffers[i].size(), nullptr, &installed);
        PrivateFontCollection* pfc = new PrivateFontCollection();
        if (pfc->AddMemoryFont(st.buffers[i].data(), (INT)st.buffers[i].size()) != Ok || pfc->GetFamilyCount() != 1) {
            delete pfc;
            continue;
        }
        WCHAR name[LF_FACESIZE] = {};
        {
            FontFamily one;
            INT found = 0;
            if (pfc->GetFamilies(1, &one, &found) == Ok && found == 1) one.GetFamilyName(name);
        }
        if (!name[0]) { delete pfc; continue; }
        FontFamily* ff = new FontFamily(name, pfc);
        if (ff->GetLastStatus() != Ok || !ff->IsAvailable()) { delete ff; delete pfc; continue; }
        st.pfc[i] = pfc;
        st.face[i] = ff;
    }
    st.uiOk = st.face[0] != nullptr || st.face[1] != nullptr;
    st.monoOk = st.face[2] != nullptr || st.face[3] != nullptr;
}

// True when Instrument Sans / JetBrains Mono were registered from the bundled font data.
static bool EmbeddedUiFontReady() { EnsureEmbeddedFonts(); return g_embFonts.uiOk; }
static bool EmbeddedMonoFontReady() { EnsureEmbeddedFonts(); return g_embFonts.monoOk; }

// Picks the bundled face for a design family and requested style. The style actually handed
// to GDI+ is returned in `faceStyle` so a regular-only fallback never gets a synthetic bold.
static const FontFamily* BundledFaceFor(bool mono, INT style, INT& faceStyle) {
    EnsureEmbeddedFonts();
    const int base = mono ? 2 : 0;
    if ((style & FontStyleBold) && g_embFonts.face[base + 1]) { faceStyle = style; return g_embFonts.face[base + 1]; }
    if (g_embFonts.face[base]) { faceStyle = style & ~FontStyleBold; return g_embFonts.face[base]; }
    if (g_embFonts.face[base + 1]) { faceStyle = style | FontStyleBold; return g_embFonts.face[base + 1]; }
    return nullptr;
}

// Builds a font by family name, preferring the bundled face when the name matches one of the
// two design families. Every other family name goes straight to GDI+'s installed-font lookup,
// exactly as before. (Single prvalue return per path: GDI+ Font cannot be copied, so C++17
// elision builds the result directly in the caller's slot.)
static Font MakeDesignFont(const std::wstring& family, REAL px, INT style) {
    if (family == L"Instrument Sans" || family == L"JetBrains Mono") {
        const REAL size = std::max<REAL>(1.0f, px);
        INT faceStyle = style;
        if (const FontFamily* ff = BundledFaceFor(family == L"JetBrains Mono", style, faceStyle))
            return Font(ff, size, faceStyle, UnitPixel);
    }
    return Font(family.c_str(), px, style, UnitPixel);
}

// Heap-allocated variant of MakeDesignFont for long-lived caches: the font is built directly
// in the new-expression (no copy), and the caller owns (and deletes) it.
static Font* MakeDesignFontPtr(const std::wstring& family, REAL px, INT style) {
    if (family == L"Instrument Sans" || family == L"JetBrains Mono") {
        const REAL size = std::max<REAL>(1.0f, px);
        INT faceStyle = style;
        if (const FontFamily* ff = BundledFaceFor(family == L"JetBrains Mono", style, faceStyle))
            return new Font(ff, size, faceStyle, UnitPixel);
    }
    return new Font(family.c_str(), px, style, UnitPixel);
}

// Same face and style as `base` at a different size (shrink-to-fit text, buttons, titles).
// Font::GetFamily() is deliberately never used here: cloning a FontFamily out of a private
// collection corrupts GDI+ state after a handful of calls and crashes the process. Instead
// GetLogFontW reports which face GDI+ resolved for `base`; bundled faces are then rebuilt
// straight from their private FontFamily, and installed faces by name.
static Font MakeResizedFont(Graphics& g, const Font& base, REAL size) {
    const REAL sz = std::max<REAL>(1.0f, size);
    if (base.GetLastStatus() == Ok) {
        LOGFONTW lf;
        memset(&lf, 0, sizeof(lf));
        if (base.GetLogFontW(&g, &lf) == Ok && lf.lfFaceName[0]) {
            EnsureEmbeddedFonts();
            const bool isUi = wcscmp(lf.lfFaceName, L"Instrument Sans") == 0 && g_embFonts.uiOk;
            const bool isMono = wcscmp(lf.lfFaceName, L"JetBrains Mono") == 0 && g_embFonts.monoOk;
            if (isUi || isMono) {
                INT faceStyle = base.GetStyle();
                if (const FontFamily* face = BundledFaceFor(isMono, base.GetStyle(), faceStyle))
                    return Font(face, sz, faceStyle, UnitPixel);
            }
            return Font(lf.lfFaceName, sz, base.GetStyle(), UnitPixel);
        }
    }
    return Font(L"Segoe UI", sz, FontStyleRegular, UnitPixel);
}

// Design system fonts. Instrument Sans (UI) and JetBrains Mono (every number) are bundled with
// the mod, so these resolve to them even though neither is installed in Windows; the installed
// faces and the system fallbacks remain for the unlikely case that registration failed.
// (No unconditional static cache here: a call made before GDI+ is up must not latch a fallback.)
static std::wstring DesignUiFamily() {
    if (EmbeddedUiFontReady()) return L"Instrument Sans";
    static const std::wstring installed = FontFamilyAvailable(L"Instrument Sans") ? L"Instrument Sans"
        : (FontFamilyAvailable(L"Instrument Sans Text") ? L"Instrument Sans Text" : L"");
    return installed;
}
static std::wstring DesignMonoFamily() {
    if (EmbeddedMonoFontReady()) return L"JetBrains Mono";
    static const std::wstring installed = FontFamilyAvailable(L"JetBrains Mono") ? L"JetBrains Mono"
        : (FontFamilyAvailable(L"Cascadia Mono") ? L"Cascadia Mono"
        : (FontFamilyAvailable(L"Consolas") ? L"Consolas" : ResolveDisplayFamily(L"")));
    return installed;
}

// The families every part of the mod draws with (dashboard, settings page, tray pill, tooltip):
// a user-chosen override wins; otherwise Instrument Sans for text and JetBrains Mono for numbers.
static std::wstring EffectiveFontFamily(const Settings& set) {
    UiPrefs p = GetUiPrefs();
    if (!p.fontFamily.empty()) return ResolveFontFamily(p.fontFamily);
    if (!set.fontFamily.empty()) return ResolveFontFamily(set.fontFamily);
    const std::wstring instrument = DesignUiFamily();
    return instrument.empty() ? ResolveFontFamily(L"") : instrument;
}
static std::wstring EffectiveDisplayFamily(const Settings& /*set*/) {
    return DesignMonoFamily();
}

static void DrawArrowIcon(Graphics& g, REAL cx, REAL cy, REAL size, bool down, const Color& color, REAL stroke) {
    REAL dir = down ? 1.0f : -1.0f, half = size / 2.0f;
    REAL shaftTop = cy - dir * half * 0.62f, shaftBottom = cy + dir * half * 0.62f;
    REAL headY = cy + dir * half * 0.12f, head = half * 0.50f;
    Pen pen(color, stroke);
    pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound); pen.SetLineJoin(LineJoinRound);
    g.DrawLine(&pen, cx, shaftTop, cx, shaftBottom);
    PointF pts[3] = {PointF(cx - head, headY), PointF(cx, shaftBottom), PointF(cx + head, headY)};
    g.DrawLines(&pen, pts, 3);
}

static void DrawCloseIcon(Graphics& g, REAL cx, REAL cy, REAL size, const Color& color, REAL stroke) {
    REAL d = size / 2.0f;
    Pen pen(color, stroke);
    pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound);
    g.DrawLine(&pen, cx - d, cy - d, cx + d, cy + d);
    g.DrawLine(&pen, cx - d, cy + d, cx + d, cy - d);
}

static void DrawPausePlayIcon(Graphics& g, REAL cx, REAL cy, REAL size, bool paused, const Color& color, REAL stroke) {
    if (paused) {
        REAL r = size * 0.44f;
        PointF pts[3] = {PointF(cx - r * 0.65f, cy - r * 0.9f), PointF(cx + r * 0.95f, cy), PointF(cx - r * 0.65f, cy + r * 0.9f)};
        SolidBrush b(color);
        g.FillPolygon(&b, pts, 3);
    } else {
        Pen pen(color, std::max(1.6f, stroke));
        pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound);
        REAL dx = size * 0.22f, dy = size * 0.36f;
        g.DrawLine(&pen, cx - dx, cy - dy, cx - dx, cy + dy);
        g.DrawLine(&pen, cx + dx, cy - dy, cx + dx, cy + dy);
    }
}

[[maybe_unused]] static void DrawThemeIcon(Graphics& g, REAL cx, REAL cy, REAL size, const Color& color, REAL stroke) {
    REAL r = size * 0.44f;
    Pen pen(color, stroke);
    g.DrawEllipse(&pen, cx - r, cy - r, r * 2, r * 2);
    GraphicsPath half;
    half.AddPie(cx - r, cy - r, r * 2, r * 2, 90, 180);
    SolidBrush fill(color);
    g.FillPath(&fill, &half);
}

// Minimal SVG path-data -> GDI+ GraphicsPath converter. Renders an embedded SVG icon
// glyph as a real vector path (absolute/relative M L H V C S Q T Z plus implicit repeats).
static void BuildSvgPath(const wchar_t* d, REAL ox, REAL oy, REAL k, GraphicsPath& out) {
    const wchar_t* p = d;
    auto skip = [&]() { while (*p == L' ' || *p == L',' || *p == L'\t' || *p == L'\n' || *p == L'\r') p++; };
    auto isAlpha = [](wchar_t ch) { return (ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z'); };
    auto num = [&](REAL& v) -> bool {
        skip();
        if (!*p || isAlpha(*p)) return false;
        wchar_t* end = nullptr;
        v = wcstof(p, &end);
        if (end == p) return false;
        p = end;
        return true;
    };
    auto P = [&](REAL px, REAL py) { return PointF(ox + px * k, oy + py * k); };

    REAL x = 0, y = 0, sx = 0, sy = 0, lastCx = 0, lastCy = 0;
    wchar_t cmd = 0, prevCmd = 0;
    bool open = false;
    for (;;) {
        skip();
        if (!*p) break;
        if (isAlpha(*p)) { cmd = *p++; }
        else if (!cmd) break;
        const bool rel = (cmd >= L'a' && cmd <= L'z');
        const wchar_t c = rel ? (wchar_t)(cmd - L'a' + L'A') : cmd;
        if (c == L'Z') {
            if (open) { out.CloseFigure(); open = false; }
            x = sx; y = sy;
            prevCmd = cmd; cmd = 0;
            continue;
        }
        REAL a = 0, b = 0, c1 = 0, c2 = 0, c3 = 0, c4 = 0;
        if (c == L'M' || c == L'L' || c == L'T') { if (!num(a) || !num(b)) break; }
        else if (c == L'H' || c == L'V') { if (!num(a)) break; }
        else if (c == L'C') { if (!num(a) || !num(b) || !num(c1) || !num(c2) || !num(c3) || !num(c4)) break; }
        else if (c == L'S' || c == L'Q') { if (!num(a) || !num(b) || !num(c1) || !num(c2)) break; }
        else break;

        const wchar_t prevUpper = (prevCmd >= L'a' && prevCmd <= L'z') ? (wchar_t)(prevCmd - L'a' + L'A') : prevCmd;
        if (c == L'M') {
            if (rel) { x += a; y += b; } else { x = a; y = b; }
            sx = x; sy = y;
            if (open) { out.CloseFigure(); open = false; }
            cmd = rel ? L'l' : L'L';  // implicit repeats after moveto are linetos
            prevCmd = c;
            continue;
        }
        if (c == L'L' || c == L'H' || c == L'V') {
            REAL nx = x, ny = y;
            if (c == L'L') { nx = rel ? x + a : a; ny = rel ? y + b : b; }
            else if (c == L'H') nx = rel ? x + a : a;
            else ny = rel ? y + a : a;
            out.AddLine(P(x, y), P(nx, ny));
            open = true; x = nx; y = ny;
        } else if (c == L'C' || c == L'S') {
            REAL x1 = x, y1 = y, x2, y2, nx, ny;
            if (c == L'C') {
                x1 = rel ? x + a : a; y1 = rel ? y + b : b;
                x2 = rel ? x + c1 : c1; y2 = rel ? y + c2 : c2;
                nx = rel ? x + c3 : c3; ny = rel ? y + c4 : c4;
            } else {
                if (prevUpper == L'C' || prevUpper == L'S') { x1 = 2 * x - lastCx; y1 = 2 * y - lastCy; }
                x2 = rel ? x + a : a; y2 = rel ? y + b : b;
                nx = rel ? x + c1 : c1; ny = rel ? y + c2 : c2;
            }
            out.AddBezier(P(x, y), P(x1, y1), P(x2, y2), P(nx, ny));
            open = true; lastCx = x2; lastCy = y2; x = nx; y = ny;
        } else if (c == L'Q' || c == L'T') {
            REAL qx, qy, nx, ny;
            if (c == L'Q') {
                qx = rel ? x + a : a; qy = rel ? y + b : b;
                nx = rel ? x + c1 : c1; ny = rel ? y + c2 : c2;
            } else {
                // Smooth quadratic: reflect the previous control point (or keep current point).
                if (prevUpper == L'Q' || prevUpper == L'T') { qx = 2 * x - lastCx; qy = 2 * y - lastCy; }
                else { qx = x; qy = y; }
                nx = rel ? x + a : a; ny = rel ? y + b : b;
            }
            out.AddBezier(P(x, y), P(x + (qx - x) * 2.0f / 3.0f, y + (qy - y) * 2.0f / 3.0f),
                          P(nx + (qx - nx) * 2.0f / 3.0f, ny + (qy - ny) * 2.0f / 3.0f), P(nx, ny));
            open = true; lastCx = qx; lastCy = qy; x = nx; y = ny;
        }
        prevCmd = cmd;
    }
}

// Material Icons "push_pin" glyph (24x24 viewBox), path data exactly as in the SVG.
static const wchar_t* kPinSvgPath =
    L"M16,9V4l1,0c0.55,0,1,-0.45,1,-1v0c0,-0.55,-0.45,-1,-1,-1H7C6.45,2,6,2.45,6,3v0c0,0.55,0.45,1,1,1l1,0v5c0,1.66,-1.34,3,-3,3v2h5.97v7l1,1l1,-1v-7H19v-2C17.34,12,16,10.66,16,9z";

[[maybe_unused]] static void DrawPinIcon(Graphics& g, REAL cx, REAL cy, REAL size, const Color& color, bool pinned, REAL stroke) {
    // Real pushpin glyph from SVG path data: solid accent when pinned, outline otherwise.
    GraphicsPath path;
    BuildSvgPath(kPinSvgPath, cx - size / 2.0f, cy - size / 2.0f, size / 24.0f, path);
    if (path.GetPointCount() == 0) return;
    if (pinned) {
        SolidBrush fill(color);
        g.FillPath(&fill, &path);
    } else {
        Pen pen(color, std::max(1.1f, stroke * 0.85f));
        pen.SetLineJoin(LineJoinRound);
        g.DrawPath(&pen, &path);
    }
}

static void DrawServiceGearIcon(Graphics& g, REAL cx, REAL cy, REAL size, const Palette& pal) {
    REAL r = size * 0.36f;
    Pen pen(pal.accentWarm, std::max(1.4f, size * 0.11f));
    g.DrawEllipse(&pen, cx - r, cy - r, r * 2, r * 2);
    Pen tooth(pal.accentWarm, std::max(1.6f, size * 0.13f));
    tooth.SetStartCap(LineCapRound); tooth.SetEndCap(LineCapRound);
    for (int i = 0; i < 6; i++) {
        double a = i * 3.14159265 / 3.0;
        REAL x1 = cx + (REAL)cos(a) * (r * 0.85f), y1 = cy + (REAL)sin(a) * (r * 0.85f);
        REAL x2 = cx + (REAL)cos(a) * (r * 1.32f), y2 = cy + (REAL)sin(a) * (r * 1.32f);
        g.DrawLine(&tooth, x1, y1, x2, y2);
    }
}

[[maybe_unused]] static void DrawBrandMark(Graphics& g, REAL x, REAL y, REAL size, const Palette& pal) {
    FillRoundRect(g, x, y, size, size, size * 0.29f, pal.surface2);
    StrokeRoundRect(g, x + 0.5f, y + 0.5f, size - 1.0f, size - 1.0f, size * 0.29f, pal.hairlineBright, 1.0f);
    REAL u = size / 28.0f;
    PointF pts[6] = {PointF(x + 5.5f * u, y + 15.5f * u), PointF(x + 9.8f * u, y + 15.5f * u),
                     PointF(x + 12.6f * u, y + 8.5f * u), PointF(x + 15.8f * u, y + 20.5f * u),
                     PointF(x + 18.4f * u, y + 15.5f * u), PointF(x + 22.5f * u, y + 15.5f * u)};
    Pen pen(pal.accentWarm, std::max((REAL)1.6f, 2.0f * u));
    pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound); pen.SetLineJoin(LineJoinRound);
    g.DrawLines(&pen, pts, 6);
}

static void DrawEmptySignal(Graphics& g, REAL cx, REAL cy, REAL size, const Palette& pal) {
    REAL half = size / 2.0f;
    PointF pts[6] = {PointF(cx - half, cy + half * 0.10f), PointF(cx - half * 0.55f, cy + half * 0.10f),
                     PointF(cx - half * 0.28f, cy - half * 0.38f), PointF(cx + half * 0.04f, cy + half * 0.44f),
                     PointF(cx + half * 0.32f, cy + half * 0.10f), PointF(cx + half, cy + half * 0.10f)};
    Pen pen(WithAlpha(pal.muted, 160), std::max((REAL)1.4f, size * 0.085f));
    pen.SetStartCap(LineCapRound); pen.SetEndCap(LineCapRound); pen.SetLineJoin(LineJoinRound);
    g.DrawLines(&pen, pts, 6);
}

class AppIconCache {
   public:
    Bitmap* Get(const std::wstring& exePath) {
        if (exePath.empty()) return nullptr;
        std::wstring key = ToLower(exePath);
        auto it = m_cache.find(key);
        if (it != m_cache.end()) return it->second;

        Bitmap* bmp = nullptr;
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(exePath.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_SMALLICON) && sfi.hIcon) {
            Bitmap* raw = Bitmap::FromHICON(sfi.hIcon);
            if (raw && raw->GetLastStatus() == Ok) bmp = raw;
            else delete raw;
            DestroyIcon(sfi.hIcon);
        }
        if (m_cache.size() > 256) Clear();
        m_cache[key] = bmp;
        return bmp;
    }

    void Clear() {
        for (auto& kv : m_cache) delete kv.second;
        m_cache.clear();
    }

   private:
    std::unordered_map<std::wstring, Bitmap*> m_cache;
};

static AppIconCache g_iconCache;

static std::string NarrowUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s((size_t)n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

static void OpenWindowsNetworkSettings() {
    ShellExecuteW(nullptr, L"open", L"ms-settings:network-status", nullptr, nullptr, SW_SHOWNORMAL);
}

#ifndef TNM_STANDALONE
// Windhawk host only: the standalone app has its own Settings page instead.
static void OpenWindhawkSettings() {
    WCHAR path[MAX_PATH * 2];
    if (ExpandEnvironmentStringsW(L"%ProgramFiles%\\Windhawk\\windhawk.exe", path, ARRAYSIZE(path)) > 0) {
        ShellExecuteW(nullptr, L"open", path, nullptr, nullptr, SW_SHOWNORMAL);
    }
}
#endif

static bool ExportCsv(std::wstring* outPath, std::wstring* outFileName = nullptr) {
    std::vector<std::pair<int32_t, Flow>> days = g_history.GetDays();
    PWSTR downloads = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &downloads)) || !downloads) {
        if (downloads) CoTaskMemFree(downloads);
        return false;
    }
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t name[96];
    swprintf(name, 96, L"TrayNetworkMeter-%04d%02d%02d-%02d%02d%02d.csv", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::wstring path = std::wstring(downloads) + L"\\" + name;
    CoTaskMemFree(downloads);

    std::string content = "\xEF\xBB\xBF" "Date,DownloadBytes,UploadBytes,TotalBytes,Download,Upload,Total\r\n";
    for (const auto& d : days) {
        char line[512];
        snprintf(line, sizeof(line), "%s,%llu,%llu,%llu,\"%s\",\"%s\",\"%s\"\r\n",
                 NarrowUtf8(FormatDayIso(d.first)).c_str(),
                 (unsigned long long)d.second.down, (unsigned long long)d.second.up, (unsigned long long)d.second.Total(),
                 NarrowUtf8(FormatBytes(d.second.down)).c_str(),
                 NarrowUtf8(FormatBytes(d.second.up)).c_str(),
                 NarrowUtf8(FormatBytes(d.second.Total())).c_str());
        content += line;
    }
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(h, content.data(), (DWORD)content.size(), &written, nullptr);
    CloseHandle(h);
    if (!ok || written != content.size()) return false;
    if (outPath) *outPath = path;
    if (outFileName) *outFileName = name;
    return true;
}

