// ===========================================================================
// Data backups, archive import/export and diagnostics (v1.3.0)
// ===========================================================================
// Each store keeps a rolling history.dat.bak / app_history.dat.bak (see 07_history_store.inc)
// and recovers from it automatically when the main file is damaged. This section adds:
//   - "Back up data": copies both stores into a timestamped folder in Downloads next to a
//     short README, so a backup survives reinstalling Windows or moving to another PC.
//   - "Restore automatic backup": puts the newest .bak files back in place and reloads.
//   - Import: validates history.dat / app_history.dat from a folder (a backup or a Windhawk /
//     tray-app data folder) before replacing anything, then reloads both stores.
//   - Windhawk <-> standalone exchange: the tray app writes both files to
//     %LOCALAPPDATA%\TrayNetworkMeter\for-windhawk; the Windhawk mod imports them on request.
//   - Diagnostics text for the clipboard.

static bool UpdateEnsureDir(const std::wstring& path);      // 38_updater.inc
static std::wstring UpdateCurrentVersion();                 // 38_updater.inc
static std::wstring UpdateStatusText();                     // 38_updater.inc
static std::wstring UpdateLastCheckedText();                // 38_updater.inc

static std::wstring DataBackupStamp() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buf[32];
    swprintf(buf, 32, L"%04d%02d%02d-%02d%02d%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    return buf;
}

static bool ExportDataArchive(std::wstring* outFolder, std::wstring* outName) {
    PWSTR downloads = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &downloads)) || !downloads) {
        if (downloads) CoTaskMemFree(downloads);
        return false;
    }
    const std::wstring stamp = DataBackupStamp();
    const std::wstring name = L"TrayNetworkMeter-backup-" + stamp;
    const std::wstring folder = std::wstring(downloads) + L"\\" + name;
    CoTaskMemFree(downloads);
    if (!UpdateEnsureDir(folder)) return false;
    bool any = false;
    if (CopyDataFileToFolder(g_history.FilePath(), folder)) any = true;
    if (CopyDataFileToFolder(g_appStore.FilePath(), folder)) any = true;
    if (!any) return false;
    const std::string readme =
        "Tray Network Meter backup\r\n\r\n"
        "history.dat      daily / monthly / per-minute usage history\r\n"
        "app_history.dat  per-app and per-service usage history\r\n\r\n"
        "To restore: open Tray Network Meter > Settings > History & backup > Import history or backup...\r\n"
        "(Windhawk mod: use Settings > History & backup > Import from the tray app or import a backup folder).\r\n";
    HANDLE h = CreateFileW((folder + L"\\README.txt").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wrote = 0;
        WriteFile(h, readme.data(), (DWORD)readme.size(), &wrote, nullptr);
        CloseHandle(h);
    }
    if (outFolder) *outFolder = folder;
    if (outName) *outName = name;
    return true;
}

static bool HasAnyDataBackup() { return g_history.HasBackup() || g_appStore.HasBackup(); }

// Restores whichever .bak files exist and reloads both stores into memory.
static bool RestoreDataBackupAll() {
    bool ok = false;
    if (g_history.HasBackup() && g_history.RestoreBackup()) ok = true;
    if (g_appStore.HasBackup() && g_appStore.RestoreBackup()) ok = true;
    return ok;
}

// ---- validated file import --------------------------------------------------
static bool ReadHeadBytes(const std::wstring& path, BYTE* buf, DWORD n) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD got = 0;
    const BOOL ok = ReadFile(h, buf, n, &got, nullptr);
    CloseHandle(h);
    return ok && got == n;
}

static bool LooksLikeHistoryFile(const std::wstring& path) {
    HistoryFileHeader hdr{};
    if (!ReadHeadBytes(path, (BYTE*)&hdr, sizeof(hdr))) return false;
    return memcmp(hdr.magic, "TNM1", 4) == 0 && hdr.version == 1 && hdr.minuteSlots == kMinuteSlots &&
           hdr.fiveSlots == kFiveMinSlots && hdr.hourSlots == kHourSlots && hdr.daySlots == kDaySlots;
}

static bool LooksLikeAppHistoryFile(const std::wstring& path) {
    BYTE head[4] = {};
    if (!ReadHeadBytes(path, head, 4)) return false;
    if (memcmp(head, "TNA1", 4) != 0) return false;
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) return false;
    const uint64_t sz = ((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
    return sz > 8 && sz <= 64ULL * 1024 * 1024;
}

static bool ReplaceDataFile(const std::wstring& src, const std::wstring& dst) {
    if (src.empty() || dst.empty()) return false;
    const std::wstring tmp = dst + L".import.tmp";
    if (!CopyFileW(src.c_str(), tmp.c_str(), FALSE)) return false;
    if (!MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

// Imports history.dat / app_history.dat from srcDir. Returns 0 = nothing valid found,
// 1 = history.dat imported, 2 = app_history.dat imported, 3 = both. The stores are reloaded.
static int ImportHistoryFromFolder(const std::wstring& srcDirIn) {
    if (srcDirIn.empty()) return 0;
    std::wstring dir = srcDirIn;
    while (!dir.empty() && (dir.back() == L'\\' || dir.back() == L'/')) dir.pop_back();
    if (dir.empty()) return 0;
    int done = 0;
    const std::wstring srcHist = dir + L"\\history.dat", srcApps = dir + L"\\app_history.dat";
    if (LooksLikeHistoryFile(srcHist) && ReplaceDataFile(srcHist, g_history.FilePath())) {
        g_history.ReloadFromDisk();
        done |= 1;
    }
    if (LooksLikeAppHistoryFile(srcApps) && ReplaceDataFile(srcApps, g_appStore.FilePath())) {
        g_appStore.ReloadFromDisk();
        done |= 2;
    }
    return done;
}

static bool FindFileInDir(const std::wstring& dir, const wchar_t* name, std::wstring* out) {
    const std::wstring p = dir + L"\\" + name;
    if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    if (out) *out = p;
    return true;
}

// First folder among the candidates that holds a readable history.dat or app_history.dat.
static std::wstring FindHistoryFolder(const std::vector<std::wstring>& candidates) {
    for (const std::wstring& dir : candidates) {
        if (dir.empty()) continue;
        std::wstring p;
        if (FindFileInDir(dir, L"history.dat", &p) || FindFileInDir(dir, L"app_history.dat", &p)) return dir;
    }
    return L"";
}

// ---- Windhawk <-> standalone exchange ---------------------------------------
static std::wstring LocalAppDataDir() {
    wchar_t local[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    return (n > 0 && n < MAX_PATH) ? std::wstring(local, n) : std::wstring();
}

// Where the tray app stages its data for the Windhawk mod, and where the mod looks for it.
static std::wstring WindhawkExchangeDir() {
    const std::wstring local = LocalAppDataDir();
    return local.empty() ? std::wstring() : local + L"\\TrayNetworkMeter\\for-windhawk";
}

#ifdef TNM_STANDALONE
// Standalone: copies both stores into the exchange folder for the Windhawk mod to import.
static int SendHistoryToWindhawkStaging(std::wstring* outDir) {
    const std::wstring dir = WindhawkExchangeDir();
    if (dir.empty() || !UpdateEnsureDir(dir)) return 0;
    int done = 0;
    if (CopyDataFileToFolder(g_history.FilePath(), dir)) done |= 1;
    if (CopyDataFileToFolder(g_appStore.FilePath(), dir)) done |= 2;
    if (outDir) *outDir = dir;
    return done;
}
#endif  // TNM_STANDALONE
