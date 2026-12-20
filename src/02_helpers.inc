// ===========================================================================
// Helpers
// ===========================================================================
static int ClampInt(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float ClampFloat(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float LerpFloat(float a, float b, float t) { return a + (b - a) * t; }

static float EaseOutCubic(float t) {
    t = ClampFloat(t, 0.0f, 1.0f);
    float u = 1.0f - t;
    return 1.0f - u * u * u;
}

static float EaseOutQuint(float t) {
    t = ClampFloat(t, 0.0f, 1.0f);
    float u = 1.0f - t;
    return 1.0f - u * u * u * u * u;
}

static bool StepExp(float& cur, float target, float rate, float dt) {
    float diff = target - cur;
    if (fabsf(diff) < 0.0015f) {
        bool changed = cur != target;
        cur = target;
        return changed;
    }
    float alpha = 1.0f - expf(-rate * std::min(dt, 0.05f));
    cur += diff * alpha;
    return true;
}

static std::wstring ToLower(std::wstring s) {
    for (auto& c : s) c = (wchar_t)towlower(c);
    return s;
}

static bool EqualsNoCase(const std::wstring& a, const wchar_t* b) {
    return _wcsicmp(a.c_str(), b) == 0;
}

static std::wstring ReadStringSetting(PCWSTR name) {
    std::wstring result;
    if (PCWSTR value = Wh_GetStringSetting(name)) {
        result = value;
        Wh_FreeStringSetting(value);
    }
    return result;
}

static std::wstring Trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == L' ' || s[a] == L'\t')) a++;
    while (b > a && (s[b - 1] == L' ' || s[b - 1] == L'\t')) b--;
    return s.substr(a, b - a);
}

// Copies Unicode text to the clipboard (CF_UNICODETEXT). Returns false when the clipboard is busy.
static bool CopyTextToClipboard(HWND owner, const std::wstring& text) {
    if (!OpenClipboard(owner)) return false;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bool ok = false;
    if (mem) {
        if (void* dst = GlobalLock(mem)) {
            memcpy(dst, text.c_str(), bytes);
            GlobalUnlock(mem);
            if (SetClipboardData(CF_UNICODETEXT, mem)) ok = true;
        }
        if (!ok) GlobalFree(mem);
    }
    CloseClipboard();
    return ok;
}

static bool ParseColor(const std::wstring& text, DWORD* outRgb) {
    std::wstring t = Trim(text);
    if (t.empty()) return false;
    const wchar_t* p = t.c_str();
    if (*p == L'#') p++;
    else if (p[0] == L'0' && (p[1] == L'x' || p[1] == L'X')) p += 2;
    if (*p == L'\0') return false;
    wchar_t* end = nullptr;
    unsigned long v = wcstoul(p, &end, 16);
    if (end == p || *end != L'\0') return false;
    *outRgb = (DWORD)(v & 0xFFFFFF);
    return true;
}

