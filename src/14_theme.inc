// ===========================================================================
// Theme: Pitch Black & Coffee White
// ===========================================================================
static bool IsSystemLightMode() {
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_DWORD, nullptr, &value, &size) == ERROR_SUCCESS) {
        return value != 0;
    }
    return false;
}

struct Palette {
    bool light = false;
    Color text, muted, faint;
    Color down, up;
    Color ground, surface, surface2, surfaceHover, surfaceActive;
    Color hairline, hairlineBright;
    DWORD dwmBorderRgb = 0;
    Color track, grid;
    Color tooltipBg, tooltipBorder;
    Color accent, onAccent, accentWarm, accentSoft;
    Color ok, warn, danger;
    Color pill, pillHover, pillBorder, pillBorderHover, pillTopSheen, divider;
};

static Color FromRgb(DWORD rgb, BYTE a = 255) {
    return Color(a, (BYTE)((rgb >> 16) & 0xFF), (BYTE)((rgb >> 8) & 0xFF), (BYTE)(rgb & 0xFF));
}
static Color WithAlpha(const Color& c, BYTE a) { return Color(a, c.GetR(), c.GetG(), c.GetB()); }
static Color MixColor(const Color& a, const Color& b, float t) {
    t = ClampFloat(t, 0.0f, 1.0f);
    return Color((BYTE)lround(LerpFloat(a.GetA(), b.GetA(), t)),
                 (BYTE)lround(LerpFloat(a.GetR(), b.GetR(), t)),
                 (BYTE)lround(LerpFloat(a.GetG(), b.GetG(), t)),
                 (BYTE)lround(LerpFloat(a.GetB(), b.GetB(), t)));
}

static Palette MakePalette(const Settings& s) {
    bool light = s.theme == ThemeMode::Dark ? false : (s.theme == ThemeMode::Light ? true : IsSystemLightMode());
    Palette p;
    p.light = light;
    if (light) {
        // Coffee White
        p.ground = FromRgb(0xF4EDE3);
        p.surface = FromRgb(0xFCF8F2);
        p.surface2 = FromRgb(0xEAE0D2);
        p.surfaceHover = FromRgb(0xEFE5D7);
        p.surfaceActive = FromRgb(0xE3D6C4);
        p.hairline = FromRgb(0xDFD3C3);
        p.hairlineBright = FromRgb(0xC8B8A2);
        p.dwmBorderRgb = 0xD6C8B6;
        p.text = FromRgb(0x1D1510);
        p.muted = FromRgb(0x6E5D51);
        p.faint = FromRgb(0x9A897B);
        p.down = FromRgb(0x0F6CBD);
        p.up = FromRgb(0xC25418);
        p.accent = FromRgb(0x231914);
        p.onAccent = FromRgb(0xFCF8F2);
        p.accentWarm = FromRgb(0xB66828);
        p.accentSoft = Color(24, 35, 25, 20);
        p.ok = FromRgb(0x16805B);
        p.warn = FromRgb(0xB4690E);
        p.danger = FromRgb(0xC4312B);
        p.tooltipBg = FromRgb(0xFCF8F2);
        p.tooltipBorder = FromRgb(0xD4C5B2);

        BYTE a = (BYTE)ClampInt((int)lround(s.backgroundOpacity * 2.45), 0, 250);
        p.pill = FromRgb(0xFCF8F2, a);
        p.pillHover = FromRgb(0xEFE5D7, (BYTE)std::min(255, a + 24));
        p.pillBorder = FromRgb(0xCBBBA6, a > 0 ? 220 : 0);
        p.pillBorderHover = FromRgb(0xB5A086, 240);
        p.pillTopSheen = Color(a > 0 ? 180 : 0, 255, 255, 255);
    } else {
        // Pitch Black, round 16 design tokens: flat dark UI, two data colours (mint download,
        // amber upload) plus the mint accent and the soft red danger colour.
        p.ground = FromRgb(0x0E1012);          // bg
        p.surface = FromRgb(0x1C2024);         // surface
        p.surface2 = FromRgb(0x161A1D);        // hover row
        p.surfaceHover = FromRgb(0x21262B);
        p.surfaceActive = FromRgb(0x2A3036);
        p.hairline = FromRgb(0x23272B);        // border
        p.hairlineBright = FromRgb(0x3A4046);  // border-strong
        p.dwmBorderRgb = 0x23272B;
        p.text = FromRgb(0xECEEF0);            // text
        p.muted = FromRgb(0x9AA1A8);           // text-2
        p.faint = FromRgb(0x7A828A);           // text-3
        p.down = FromRgb(0x5CC8B4);            // accent / download
        p.up = FromRgb(0xE5A84B);              // upload
        p.accent = FromRgb(0x5CC8B4);
        p.onAccent = FromRgb(0x0E1012);
        p.accentWarm = FromRgb(0xE5A84B);
        p.accentSoft = Color(30, 92, 200, 180);
        p.ok = FromRgb(0x5CC8B4);
        p.warn = FromRgb(0xE5A84B);
        p.danger = FromRgb(0xE5857D);
        p.tooltipBg = FromRgb(0x1C2024);
        p.tooltipBorder = FromRgb(0x3A4046);

        BYTE a = (BYTE)ClampInt((int)lround(s.backgroundOpacity * 2.45), 0, 250);
        p.pill = FromRgb(0x0E1012, a);
        p.pillHover = FromRgb(0x161A1D, (BYTE)std::min(250, std::max(140, (int)a + 24)));
        p.pillBorder = FromRgb(0x23272B, a > 0 ? 225 : 0);
        p.pillBorderHover = FromRgb(0x3A4046, 240);
        p.pillTopSheen = Color(0, 0, 0, 0);
    }
    if (s.hasTextColor) p.text = FromRgb(s.textColor);
    if (s.hasDownloadColor) p.down = FromRgb(s.downloadColor);
    if (s.hasUploadColor) p.up = FromRgb(s.uploadColor);
    p.track = WithAlpha(p.text, p.light ? 26 : 22);
    p.grid = WithAlpha(p.text, p.light ? 16 : 14);
    p.divider = WithAlpha(p.text, p.light ? 48 : 54);
    return p;
}

