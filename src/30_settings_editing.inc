// ---------------------------------------------------------------------------
// Settings text editing
// ---------------------------------------------------------------------------
static void SettingsEditChanged(HWND hwnd) {
    if (g_setEdit == kEditSearch) {
        g_setSearch = g_setEditBuf;
        g_anim.scrollSettings = 0.0f; g_anim.targetScrollSettings = 0.0f;
    }
    g_anim.caretOn = true; g_anim.caretTimer = 0.53f;
    StartPopupAnim(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}

static std::wstring ReadClipboardText() {
    std::wstring out;
    if (!OpenClipboard(nullptr)) return out;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (const wchar_t* p = (const wchar_t*)GlobalLock(h)) { out = p; GlobalUnlock(h); }
    }
    CloseClipboard();
    return out;
}

static void SettingsEditAppend(HWND hwnd, const std::wstring& text) {
    if (g_setEdit == kEditNone) return;
    for (wchar_t c : text) {
        if (c < 32) continue;
#ifdef TNM_STANDALONE
        // Adapter names and font names can be longer than the other fields.
        if (g_setEditBuf.size() >= 128) break;
#else
        if (g_setEditBuf.size() >= 64) break;
#endif
        g_setEditBuf += c;
    }
    SettingsEditChanged(hwnd);
}

// Returns true when the key was consumed by the focused text field.
static bool HandleSettingsEditKey(HWND hwnd, WPARAM key) {
    if (g_setEdit == kEditNone) return false;
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (key == VK_BACK) {
        if (ctrl) g_setEditBuf.clear();
        else if (!g_setEditBuf.empty()) g_setEditBuf.pop_back();
        SettingsEditChanged(hwnd);
        return true;
    }
    if (key == VK_DELETE) { g_setEditBuf.clear(); SettingsEditChanged(hwnd); return true; }
    if (key == 'V' && ctrl) { SettingsEditAppend(hwnd, ReadClipboardText()); return true; }
    if (key == VK_RETURN) { CommitSettingsEdit(false); StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE); return true; }
    if (key == VK_ESCAPE) { CommitSettingsEdit(true); StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE); return true; }
    return true;  // printable keys arrive through WM_CHAR; everything else is swallowed while editing
}

