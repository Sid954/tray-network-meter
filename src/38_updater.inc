// ===========================================================================
// In-app updater (installed exe, portable exe, Windhawk mod)
// ===========================================================================
// Checks the GitHub "latest release" for a newer version and downloads the asset that
// matches this edition:
//   - installed: launches the new Setup silently (same AppId, per-user upgrade in place)
//     and exits; Setup restarts the new version.
//   - portable: replaces the launcher (when its path is known and writable) and runs the
//     new launcher with "--update <this folder>", which swaps the program files in place,
//     keeps .\data and starts the new copy.
//   - Windhawk mod: saves the new tray-network-meter.wh.cpp in the update folder and
//     notifies the user. Windhawk's installed mod source is never touched; paste the
//     downloaded file into Windhawk and recompile.
// Automatic checks run at most once a day when Updates.AutoUpdate is on (12 s after start,
// then hourly re-evaluation); Settings > App updates > Check for updates runs one
// immediately. Real status text only: no number tweening or count-up.

static const wchar_t* kUpdateApiUrl = L"https://api.github.com/repos/Sid954/tray-network-meter/releases/latest";
// Primary check: github.com/releases/latest answers with a 302 to /releases/tag/<tag> and has
// no anonymous rate limit (the REST API allows only 60 requests per hour per IP).
static const wchar_t* kUpdateLatestUrl = L"https://github.com/Sid954/tray-network-meter/releases/latest";
static const wchar_t* kUpdateDownloadBase = L"https://github.com/Sid954/tray-network-meter/releases/download";
static const int kUpdateCheckIntervalSec = 24 * 60 * 60;

enum class UpdatePhase { Idle = 0, Checking, Downloading, Ready, Applying, UpToDate, Failed };

struct UpdateStatus {
    UpdatePhase phase = UpdatePhase::Idle;
    std::wstring latestVersion;
    std::wstring message;
    std::wstring downloadedPath;
};

static std::mutex g_updateMx;
static UpdateStatus g_updateStatus;
static std::atomic<bool> g_updateCheckRequested{false};

struct UpdateNotification {
    std::wstring title, text;
    bool warning = false;
    bool desktop = true;
};
static std::mutex g_updateNotifyMx;
static std::vector<UpdateNotification> g_updateNotify;

// ---- version parsing / comparison -----------------------------------------
struct UpdateVersion {
    int parts[4] = {0, 0, 0, 0};
};

static UpdateVersion UpdateParseVersion(const std::wstring& text) {
    UpdateVersion v;
    size_t i = 0;
    while (i < text.size() && !iswdigit(text[i])) i++;
    int idx = 0;
    while (i < text.size() && idx < 4) {
        int n = 0;
        bool any = false;
        while (i < text.size() && iswdigit(text[i])) {
            if (n < 100000) n = n * 10 + (int)(text[i] - L'0');
            any = true;
            i++;
        }
        if (!any) break;
        v.parts[idx++] = n;
        if (i < text.size() && text[i] == L'.') i++;
        else break;
    }
    return v;
}

static int UpdateCompareVersions(const UpdateVersion& a, const UpdateVersion& b) {
    for (int i = 0; i < 4; i++) {
        if (a.parts[i] < b.parts[i]) return -1;
        if (a.parts[i] > b.parts[i]) return 1;
    }
    return 0;
}

// "v1.2.0" -> "1.2.0" (trims spaces and a leading v/V).
static std::wstring UpdateCleanVersion(const std::wstring& tag) {
    std::wstring v = Trim(tag);
    if (!v.empty() && (v[0] == L'v' || v[0] == L'V')) v.erase(0, 1);
    return Trim(v);
}

// ---- tiny JSON field reader (release JSON is the only input) ---------------
static bool UpdateJsonStringValueFrom(const std::string& json, size_t keyStart, size_t keyLen, std::string& out) {
    out.clear();
    size_t i = keyStart + keyLen;
    auto skipWs = [&]() {
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) i++;
    };
    skipWs();
    if (i >= json.size() || json[i] != ':') return false;
    i++;
    skipWs();
    if (i >= json.size() || json[i] != '"') return false;
    i++;
    for (; i < json.size(); i++) {
        const char c = json[i];
        if (c == '"') return true;
        if (c == '\\' && i + 1 < json.size()) {
            const char e = json[++i];
            switch (e) {
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'u':
                    if (i + 4 < json.size()) { i += 4; out.push_back('?'); }
                    break;
                default: out.push_back(e); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

static bool UpdateJsonStringField(const std::string& json, const char* key, std::string& out) {
    const std::string pat = std::string("\"") + key + "\"";
    size_t pos = 0;
    while ((pos = json.find(pat, pos)) != std::string::npos) {
        if (UpdateJsonStringValueFrom(json, pos, pat.size(), out)) return true;
        pos += pat.size();
    }
    out.clear();
    return false;
}

static std::wstring UpdateWidenAscii(const std::string& s) {
    std::wstring w;
    w.reserve(s.size());
    for (char c : s) w.push_back((wchar_t)(unsigned char)c);
    return w;
}

static bool UpdateEqualsNoCaseAscii(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); i++) {
        unsigned char ca = (unsigned char)a[i], cb = (unsigned char)b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + 32);
        if (ca != cb) return false;
    }
    return true;
}

// Finds the browser_download_url whose file name equals assetName (ASCII, case-insensitive).
static bool UpdateFindAssetUrl(const std::string& json, const std::string& assetName, std::string& url) {
    url.clear();
    const std::string pat = "\"browser_download_url\"";
    size_t pos = 0;
    while ((pos = json.find(pat, pos)) != std::string::npos) {
        std::string value;
        if (UpdateJsonStringValueFrom(json, pos, pat.size(), value)) {
            const size_t slash = value.find_last_of('/');
            const std::string file = slash == std::string::npos ? value : value.substr(slash + 1);
            if (!file.empty() && UpdateEqualsNoCaseAscii(file, assetName)) {
                url = value;
                return true;
            }
        }
        pos += pat.size();
    }
    return false;
}

// ---- editions --------------------------------------------------------------
enum class UpdateEdition { Installed = 0, Portable, Mod };

static UpdateEdition UpdateCurrentEdition() {
#ifdef TNM_STANDALONE
    return tnm::PortableMode() ? UpdateEdition::Portable : UpdateEdition::Installed;
#else
    return UpdateEdition::Mod;
#endif
}

static std::wstring UpdateAssetName(UpdateEdition ed, const std::wstring& version) {
    if (ed == UpdateEdition::Installed) return L"TrayNetworkMeter-Setup-" + version + L".exe";
    if (ed == UpdateEdition::Portable) return L"TrayNetworkMeter-" + version + L"-Portable.exe";
    return L"tray-network-meter.wh.cpp";
}

static std::wstring UpdateCurrentVersion() { return std::wstring(WH_MOD_VERSION); }

// ---- state helpers ---------------------------------------------------------
static int64_t UpdateNowUnix() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (int64_t)((u.QuadPart / 10000000ULL) - 11644473600ULL);
}

static void UpdatePostUi() {
    if (HWND popup = g_hPopup.load()) PostMessageW(popup, APP_WM_REFRESH, 0, 0);
}

static void UpdateSetState(UpdatePhase phase, const std::wstring& latest, const std::wstring& msg, const std::wstring& path) {
    {
        std::lock_guard<std::mutex> lock(g_updateMx);
        g_updateStatus.phase = phase;
        if (!latest.empty()) g_updateStatus.latestVersion = latest;
        g_updateStatus.message = msg;
        g_updateStatus.downloadedPath = path;
    }
    UpdatePostUi();
}

static UpdatePhase UpdateGetState(std::wstring* latest, std::wstring* msg, std::wstring* path) {
    std::lock_guard<std::mutex> lock(g_updateMx);
    if (latest) *latest = g_updateStatus.latestVersion;
    if (msg) *msg = g_updateStatus.message;
    if (path) *path = g_updateStatus.downloadedPath;
    return g_updateStatus.phase;
}

static void UpdateQueueNotify(const std::wstring& title, const std::wstring& text, bool warning, bool desktop) {
    {
        std::lock_guard<std::mutex> lock(g_updateNotifyMx);
        if (g_updateNotify.size() < 8) {
            UpdateNotification n;
            n.title = title;
            n.text = text;
            n.warning = warning;
            n.desktop = desktop;
            g_updateNotify.push_back(n);
        }
    }
    if (HWND popup = g_hPopup.load()) PostMessageW(popup, APP_WM_UPDATE, 0, 0);
}

// UI thread: desktop balloon and/or in-app toast for update events (APP_WM_UPDATE).
static void HandleUpdateWm(HWND hwnd) {
    std::vector<UpdateNotification> items;
    {
        std::lock_guard<std::mutex> lock(g_updateNotifyMx);
        items.swap(g_updateNotify);
    }
    for (const UpdateNotification& n : items) {
        if (g_popupVisible) TriggerToast(hwnd, n.text, !n.warning, 8.0f);
        if (n.desktop) {
            if (HWND widget = g_hWidget.load()) ShowDesktopBalloon(widget, n.title, n.text, n.warning);
        }
    }
    if (g_popupVisible) {
        StartPopupAnim(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

// ---- Settings page surface -------------------------------------------------
static std::wstring UpdateStatusText() {
    std::wstring latest, msg, path;
    const UpdatePhase ph = UpdateGetState(&latest, &msg, &path);
    const std::wstring cur = UpdateCurrentVersion();
    switch (ph) {
        case UpdatePhase::Idle: return L"Tray Network Meter " + cur;
        case UpdatePhase::Checking: return L"Checking for updates\u2026";
        case UpdatePhase::Downloading: return L"Update " + latest + L" available \u00B7 downloading\u2026";
        case UpdatePhase::Ready: return msg;
        case UpdatePhase::Applying: return msg;
        case UpdatePhase::UpToDate: return L"Tray Network Meter " + cur + L" is up to date";
        case UpdatePhase::Failed: return msg;
    }
    return L"Tray Network Meter " + cur;
}

static std::wstring UpdateButtonLabel(bool* busyOut, bool* openOut) {
    std::wstring latest, msg, path;
    const UpdatePhase ph = UpdateGetState(&latest, &msg, &path);
    const bool busy = ph == UpdatePhase::Checking || ph == UpdatePhase::Downloading || ph == UpdatePhase::Applying;
#ifdef TNM_STANDALONE
    const bool open = false;  // standalone applies updates itself; the button always checks
#else
    const bool open = ph == UpdatePhase::Ready && !path.empty();
#endif
    if (busyOut) *busyOut = busy;
    if (openOut) *openOut = open;
    if (ph == UpdatePhase::Checking) return L"Checking\u2026";
    if (ph == UpdatePhase::Downloading) return L"Downloading\u2026";
    if (ph == UpdatePhase::Applying) return L"Installing\u2026";
#ifndef TNM_STANDALONE
    if (open) return L"Show update file";
#endif
    return L"Check for updates";
}

static void UpdateRequestCheck(bool manual) {
    if (manual) g_updateCheckRequested.store(true);
    if (g_updaterWakeEvent) SetEvent(g_updaterWakeEvent);
}

static void UpdateOpenDownloaded() {
    std::wstring path;
    UpdateGetState(nullptr, nullptr, &path);
    if (path.empty()) return;
    const std::wstring args = L"/select,\"" + path + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

// ---- files / folders -------------------------------------------------------
static bool UpdateEnsureDir(const std::wstring& path) {
    if (path.empty()) return false;
    std::wstring cur;
    for (size_t i = 0; i < path.size(); i++) {
        const wchar_t c = path[i];
        cur.push_back(c);
        if (c == L'\\' || c == L'/') {
            const bool driveRoot = cur.size() == 3 && cur[1] == L':';
            if (cur.size() > 3 || (cur.size() == 3 && !driveRoot)) CreateDirectoryW(cur.c_str(), nullptr);
        }
    }
    CreateDirectoryW(cur.c_str(), nullptr);
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static std::wstring UpdateDir() {
#ifdef TNM_STANDALONE
    // Tests/probes point TNM_STORAGE_PATH at a throwaway folder: keep update files inside it.
    wchar_t env[MAX_PATH] = {};
    const DWORD el = GetEnvironmentVariableW(L"TNM_STORAGE_PATH", env, MAX_PATH);
    if (el > 0 && el < MAX_PATH) return std::wstring(env, el) + L"\\update";
#endif
    wchar_t local[MAX_PATH] = {};
    const DWORD ll = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (ll > 0 && ll < MAX_PATH) return std::wstring(local, ll) + L"\\TrayNetworkMeter\\update";
    wchar_t tmp[MAX_PATH] = {};
    const DWORD tl = GetTempPathW(MAX_PATH, tmp);
    std::wstring base = (tl > 0 && tl < MAX_PATH) ? std::wstring(tmp, tl) : std::wstring(L".");
    while (!base.empty() && (base.back() == L'\\' || base.back() == L'/')) base.pop_back();
    return base + L"\\TrayNetworkMeter-update";
}

static bool UpdateReadHead(const std::wstring& path, size_t maxBytes, std::string& out) {
    out.clear();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::vector<char> buf(maxBytes);
    DWORD got = 0;
    const BOOL ok = ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr);
    CloseHandle(h);
    if (!ok) return false;
    out.assign(buf.data(), got);
    return true;
}

// Download sanity: an exe must start with "MZ"; the mod source must contain the mod markers.
static bool UpdateVerifyDownloaded(const std::wstring& path, UpdateEdition ed, std::wstring& err) {
    std::string head;
    if (!UpdateReadHead(path, 4096, head)) { err = L"could not read the downloaded file"; return false; }
    if (head.empty()) { err = L"the downloaded file is empty"; return false; }
    if (ed == UpdateEdition::Mod) {
        if (head.find("WindhawkMod") == std::string::npos) { err = L"the downloaded mod source is not valid"; return false; }
    } else {
        if (head.size() < 2 || head[0] != 'M' || head[1] != 'Z') { err = L"the downloaded installer is not valid"; return false; }
    }
    return true;
}

// ---- WinHTTP ---------------------------------------------------------------
static HINTERNET UpdateOpenSession() {
    const std::wstring ua = L"TrayNetworkMeter/" + UpdateCurrentVersion();
    HINTERNET session = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) session = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session) WinHttpSetTimeouts(session, 10000, 10000, 20000, 60000);
    return session;
}

static int UpdateResponseStatus(HINTERNET req) {
    DWORD status = 0, len = sizeof(status);
    if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len, WINHTTP_NO_HEADER_INDEX))
        return 0;
    return (int)status;
}

static bool UpdateSendGet(HINTERNET session, const std::wstring& url, bool api, HINTERNET& connectOut, HINTERNET& reqOut, std::wstring& err) {
    connectOut = nullptr;
    reqOut = nullptr;
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(url.c_str(), (DWORD)url.size(), 0, &uc)) { err = L"bad update URL"; return false; }
    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.dwExtraInfoLength > 0) path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    connectOut = WinHttpConnect(session, host.c_str(), uc.nPort, 0);
    if (!connectOut) { err = L"could not connect"; return false; }
    const DWORD flags = uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
    reqOut = WinHttpOpenRequest(connectOut, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!reqOut) {
        WinHttpCloseHandle(connectOut);
        connectOut = nullptr;
        err = L"could not open a request";
        return false;
    }
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(reqOut, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    if (api)
        WinHttpAddRequestHeaders(reqOut, L"Accept: application/vnd.github+json\r\n", (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    if (!WinHttpSendRequest(reqOut, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(reqOut, nullptr)) {
        err = L"network error";
        WinHttpCloseHandle(reqOut);
        reqOut = nullptr;
        WinHttpCloseHandle(connectOut);
        connectOut = nullptr;
        return false;
    }
    return true;
}

static bool UpdateHttpGetText(HINTERNET session, const std::wstring& url, std::string& body, std::wstring& err, int* statusOut = nullptr) {
    body.clear();
    HINTERNET connect = nullptr, req = nullptr;
    if (!UpdateSendGet(session, url, true, connect, req, err)) return false;
    bool ok = false;
    const int status = UpdateResponseStatus(req);
    if (statusOut) *statusOut = status;
    if (status != 200) {
        err = L"update server returned " + std::to_wstring(status);
    } else {
        ok = true;
        char buf[16384];
        for (;;) {
            DWORD got = 0;
            if (!WinHttpReadData(req, buf, (DWORD)sizeof(buf), &got)) { err = L"connection lost"; ok = false; break; }
            if (got == 0) break;
            if (body.size() + got > 2u * 1024u * 1024u) { err = L"update response too large"; ok = false; break; }
            body.append(buf, got);
        }
    }
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(connect);
    return ok;
}

static bool UpdateDownloadFile(HINTERNET session, const std::wstring& url, const std::wstring& dest, UpdateEdition ed, std::wstring& err) {
    HINTERNET connect = nullptr, req = nullptr;
    if (!UpdateSendGet(session, url, false, connect, req, err)) return false;
    bool ok = false;
    const int status = UpdateResponseStatus(req);
    if (status != 200) {
        err = L"download server returned " + std::to_wstring(status);
    } else {
        DWORD expected = 0, len = sizeof(expected);
        if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &expected, &len, WINHTTP_NO_HEADER_INDEX))
            expected = 0;
        HANDLE h = CreateFileW(dest.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            err = L"could not create the update file";
        } else {
            ok = true;
            uint64_t total = 0;
            char buf[32768];
            for (;;) {
                DWORD got = 0;
                if (!WinHttpReadData(req, buf, (DWORD)sizeof(buf), &got)) { err = L"connection lost"; ok = false; break; }
                if (got == 0) break;
                DWORD wrote = 0;
                if (!WriteFile(h, buf, got, &wrote, nullptr) || wrote != got) { err = L"could not write the update file"; ok = false; break; }
                total += got;
                if (total > 200ULL * 1024ULL * 1024ULL) { err = L"update file is too large"; ok = false; break; }
            }
            CloseHandle(h);
            if (ok && expected > 0 && total != expected) { err = L"the update download was incomplete"; ok = false; }
            if (ok) ok = UpdateVerifyDownloaded(dest, ed, err);
            if (!ok) DeleteFileW(dest.c_str());
        }
    }
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(connect);
    return ok;
}

// Finds a release tag in a Location header or a releases page ("/releases/tag/v1.2.0").
static bool UpdateExtractReleaseTag(const std::string& text, std::string& tag) {
    tag.clear();
    const std::string marker = "/releases/tag/";
    size_t pos = 0;
    while ((pos = text.find(marker, pos)) != std::string::npos) {
        const size_t start = pos + marker.size();
        size_t end = start;
        while (end < text.size()) {
            const unsigned char ch = (unsigned char)text[end];
            if (isalnum(ch) || ch == '.' || ch == '-' || ch == '_' || ch == '+') end++;
            else break;
        }
        if (end > start) {
            bool hasDigit = false;
            for (size_t i = start; i < end; i++)
                if (isdigit((unsigned char)text[i])) { hasDigit = true; break; }
            if (hasDigit) {
                tag = text.substr(start, end - start);
                return true;
            }
        }
        pos = start;
    }
    return false;
}

// Asset URL for a tag: releases/download/<tag>/<assetName>.
static std::wstring UpdateReleaseDownloadUrl(const std::string& tag, const std::wstring& assetName) {
    std::wstring url = kUpdateDownloadBase;
    url += L"/";
    url += UpdateWidenAscii(tag);
    url += L"/";
    url += assetName;
    return url;
}

static std::string UpdateNarrowAscii(const std::wstring& w) {
    std::string s;
    s.reserve(w.size());
    for (wchar_t c : w) s.push_back(c < 128 ? (char)c : '?');
    return s;
}

// Latest release tag via the /releases/latest redirect (no API quota). When something follows
// the redirect for us (status 200) the releases page body is searched for /releases/tag/.
static bool UpdateGetLatestTag(std::string& tag, std::wstring& err) {
    tag.clear();
    err.clear();
    HINTERNET session = UpdateOpenSession();
    if (!session) { err = L"WinHTTP unavailable"; return false; }
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    HINTERNET connect = nullptr, req = nullptr;
    bool ok = false;
    int status = 0;
    if (!WinHttpCrackUrl(kUpdateLatestUrl, (DWORD)wcslen(kUpdateLatestUrl), 0, &uc)) {
        err = L"bad update URL";
    } else {
        const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
        std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
        if (uc.dwExtraInfoLength > 0) path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
        connect = WinHttpConnect(session, host.c_str(), uc.nPort, 0);
        if (!connect) {
            err = L"could not connect";
        } else {
            req = WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                     uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
            if (!req) {
                err = L"could not open a request";
            } else {
                DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
                WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
                WinHttpAddRequestHeaders(req, L"Accept: text/html\r\n", (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
                if (WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                    WinHttpReceiveResponse(req, nullptr)) {
                    status = UpdateResponseStatus(req);
                    if (status >= 300 && status < 400) {
                        wchar_t loc[1024] = {};
                        DWORD len = sizeof(loc) - sizeof(wchar_t);
                        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, loc, &len, WINHTTP_NO_HEADER_INDEX)) {
                            loc[std::min<size_t>(len / sizeof(wchar_t), ARRAYSIZE(loc) - 1)] = L'\0';
                            ok = UpdateExtractReleaseTag(UpdateNarrowAscii(loc), tag);
                        }
                    } else if (status == 200) {
                        std::string body;
                        char buf[8192];
                        for (;;) {
                            DWORD got = 0;
                            if (!WinHttpReadData(req, buf, (DWORD)sizeof(buf), &got) || got == 0) break;
                            if (body.size() + got > 512u * 1024u) break;
                            body.append(buf, got);
                            if (UpdateExtractReleaseTag(body, tag)) { ok = true; break; }
                        }
                    }
                    if (!ok) err = L"latest release tag not found";
                } else {
                    err = L"network error";
                }
            }
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (connect) WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    if (!ok && err == L"latest release tag not found" && status != 0 && (status < 200 || status >= 400))
        err = L"update server returned " + std::to_wstring(status);
    return ok;
}

// ---- check / download / apply ---------------------------------------------
struct UpdateCheckResult {
    UpdatePhase phase = UpdatePhase::Failed;
    std::wstring latestVersion;
    std::wstring message;
    std::wstring downloadedPath;
};

static void UpdateApplyDownloaded(UpdateEdition ed, const std::wstring& version, const std::wstring& downloaded, UpdateCheckResult& r) {
    if (ed == UpdateEdition::Mod) {
        std::wstring folder = downloaded;
        const size_t slash = folder.find_last_of(L"\\/");
        if (slash != std::wstring::npos) folder = folder.substr(0, slash);
        r.phase = UpdatePhase::Ready;
        r.message = L"Update " + version + L" downloaded \u00B7 paste it into Windhawk to update";
        r.downloadedPath = downloaded;
        UpdateQueueNotify(L"Network Meter \u00B7 update " + version,
                          L"Update " + version + L" downloaded to " + folder + L". Paste tray-network-meter.wh.cpp into Windhawk and recompile.",
                          false, true);
        return;
    }
#ifdef TNM_STANDALONE
    r.phase = UpdatePhase::Applying;
    r.message = L"Installing update " + version + L"\u2026";
    UpdateSetState(r.phase, r.latestVersion, r.message, downloaded);
    if (!TNM_UpdateApply(downloaded)) {
        r.phase = UpdatePhase::Failed;
        r.message = L"Could not start the update \u00B7 saved to the update folder";
        r.downloadedPath = downloaded;
        UpdateQueueNotify(L"Network Meter \u00B7 update " + version,
                          L"Update " + version + L" downloaded, but it could not be started. Download it from the releases page.",
                          true, true);
    }
#else
    (void)ed;
    (void)version;
    (void)downloaded;
    (void)r;
#endif
}

static UpdateCheckResult UpdateRunCheck(UpdateEdition ed, const std::wstring& currentVersion) {
    UpdateCheckResult r;
    std::string tag;
    std::wstring tagErr;
    bool haveTag = UpdateGetLatestTag(tag, tagErr);
    std::string body;
    bool haveApiJson = false;
    if (!haveTag) {
        // Fallback: the GitHub REST API (anonymous quota: 60 checks per hour per IP).
        HINTERNET session = UpdateOpenSession();
        if (!session) {
            r.message = L"Could not check for updates \u00B7 WinHTTP unavailable";
            return r;
        }
        std::wstring err;
        int status = 0;
        if (!UpdateHttpGetText(session, kUpdateApiUrl, body, err, &status)) {
            WinHttpCloseHandle(session);
            if (status == 403 || status == 429)
                r.message = L"Could not check for updates \u00B7 GitHub is limiting requests from this network, try again later";
            else
                r.message = L"Could not check for updates \u00B7 " + err;
            return r;
        }
        WinHttpCloseHandle(session);
        if (!UpdateJsonStringField(body, "tag_name", tag) || tag.empty()) {
            r.message = L"Could not read the latest release";
            return r;
        }
        haveTag = true;
        haveApiJson = true;
    }
    const std::wstring latest = UpdateCleanVersion(UpdateWidenAscii(tag));
    r.latestVersion = latest;
    if (UpdateCompareVersions(UpdateParseVersion(latest), UpdateParseVersion(currentVersion)) <= 0) {
        r.phase = UpdatePhase::UpToDate;
        r.message = L"Tray Network Meter " + currentVersion + L" is up to date";
        return r;
    }
    const std::wstring assetName = UpdateAssetName(ed, latest);
    std::string url;
    if (haveApiJson) {
        const std::string assetAscii(assetName.begin(), assetName.end());
        if (!UpdateFindAssetUrl(body, assetAscii, url))
            url.clear();
    }
    const std::wstring dest = UpdateDir() + L"\\" + assetName;
    std::wstring dlUrl = url.empty() ? UpdateReleaseDownloadUrl(tag, assetName) : UpdateWidenAscii(url);
    r.phase = UpdatePhase::Downloading;
    r.message = L"Update " + latest + L" available \u00B7 downloading\u2026";
    UpdateSetState(r.phase, latest, r.message, L"");
    if (!UpdateEnsureDir(UpdateDir())) {
        r.phase = UpdatePhase::Failed;
        r.message = L"Could not create the update folder";
        return r;
    }
    HINTERNET dlSession = UpdateOpenSession();
    if (!dlSession) {
        r.phase = UpdatePhase::Failed;
        r.message = L"Could not check for updates \u00B7 WinHTTP unavailable";
        return r;
    }
    std::wstring err;
    bool downloaded = UpdateDownloadFile(dlSession, dlUrl, dest, ed, err);
    if (!downloaded && haveApiJson) {
        // API asset URL failed: try the deterministic releases/download URL.
        const std::wstring alt = UpdateReleaseDownloadUrl(tag, assetName);
        if (alt != dlUrl) {
            dlUrl = alt;
            downloaded = UpdateDownloadFile(dlSession, dlUrl, dest, ed, err);
        }
    }
    WinHttpCloseHandle(dlSession);
    if (!downloaded) {
        r.phase = UpdatePhase::Failed;
        r.message = L"Update download failed \u00B7 " + err;
        return r;
    }
    UpdateApplyDownloaded(ed, latest, dest, r);
    return r;
}
static void UpdateRunCheckAndPublish(bool manual) {
    {
        std::lock_guard<std::mutex> lock(g_updateMx);
        if (g_updateStatus.phase == UpdatePhase::Checking || g_updateStatus.phase == UpdatePhase::Downloading ||
            g_updateStatus.phase == UpdatePhase::Applying)
            return;
        g_updateStatus.phase = UpdatePhase::Checking;
        g_updateStatus.message = L"Checking for updates\u2026";
    }
    UpdatePostUi();
    const UpdateEdition ed = UpdateCurrentEdition();
    const std::wstring cur = UpdateCurrentVersion();
    UpdateCheckResult r = UpdateRunCheck(ed, cur);
    // An applying result already published its state and asked the host to restart.
    if (r.phase == UpdatePhase::Applying) return;
    UpdateSetState(r.phase, r.latestVersion, r.message, r.downloadedPath);
    if (r.phase == UpdatePhase::UpToDate) {
        Wh_SetIntValue(L"UpdateLastCheck", (int)UpdateNowUnix());
        Wh_SetStringValue(L"UpdateLatestVersion", r.latestVersion.c_str());
        if (manual) UpdateQueueNotify(L"Network Meter", r.message, false, false);
    } else if (r.phase == UpdatePhase::Failed) {
        Wh_Log(L"Update check failed: %ls", r.message.c_str());
        if (manual) UpdateQueueNotify(L"Network Meter", r.message, true, false);
    } else if (r.phase == UpdatePhase::Ready) {
        Wh_SetIntValue(L"UpdateLastCheck", (int)UpdateNowUnix());
        Wh_SetStringValue(L"UpdateLatestVersion", r.latestVersion.c_str());
        Wh_SetStringValue(L"UpdateReadyVersion", r.latestVersion.c_str());
    }
}

// Restores a downloaded-but-not-yet-installed update from the previous session (mod: the new
// tray-network-meter.wh.cpp is still in the update folder; standalone: a failed apply left
// its download behind). Real files only: the stored version is checked against the file.
static void UpdateRestoreReady() {
    wchar_t buf[64] = {};
    const size_t n = Wh_GetStringValue(L"UpdateReadyVersion", buf, ARRAYSIZE(buf));
    const std::wstring ready = n > 0 ? UpdateCleanVersion(buf) : std::wstring();
    if (ready.empty()) return;
    if (UpdateCompareVersions(UpdateParseVersion(ready), UpdateParseVersion(UpdateCurrentVersion())) <= 0) return;
    const UpdateEdition ed = UpdateCurrentEdition();
#ifdef TNM_STANDALONE
    if (ed != UpdateEdition::Mod) return;
#endif
    const std::wstring path = UpdateDir() + L"\\" + UpdateAssetName(ed, ready);
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    UpdateSetState(UpdatePhase::Ready, ready, L"Update " + ready + L" downloaded \u00B7 paste it into Windhawk to update", path);
}

// Updater thread: startup grace, daily automatic checks (when Updates.AutoUpdate is on),
// hourly re-evaluation, instant wake for manual checks.
static void UpdaterThread() {
    g_updaterRunning.store(true);
    UpdateRestoreReady();
    const ULONGLONG startTick = GetTickCount64();
    bool first = true;
    for (;;) {
        if (g_stopRequested.load()) break;
        if (g_stopEvent && WaitForSingleObject(g_stopEvent, 0) == WAIT_OBJECT_0) break;
        DWORD waitMs = 3600u * 1000u;
        if (first) {
            const ULONGLONG elapsed = GetTickCount64() - startTick;
            waitMs = elapsed >= 12000 ? 0 : (DWORD)(12000 - elapsed);
        }
        HANDLE waits[2] = {g_stopEvent, g_updaterWakeEvent};
        const DWORD n = g_updaterWakeEvent ? 2 : 1;
        const DWORD dw = WaitForMultipleObjects(n, waits, FALSE, waitMs);
        if (dw == WAIT_OBJECT_0) break;
        if (g_stopRequested.load()) break;
        const bool woken = dw == WAIT_OBJECT_0 + 1;
        const bool manual = g_updateCheckRequested.exchange(false);
        if (manual) {
            first = false;
            UpdateRunCheckAndPublish(true);
            continue;
        }
        if (first && woken) continue;  // settings changed during the startup grace period
        first = false;
        if (!GetSettings().autoUpdate) continue;
        if (UpdateGetState(nullptr, nullptr, nullptr) == UpdatePhase::Ready) continue;  // already downloaded, waiting for the user
        const int64_t now = UpdateNowUnix();
        const int64_t last = (int64_t)Wh_GetIntValue(L"UpdateLastCheck", 0);
        if (last <= 0 || now < last || now - last >= kUpdateCheckIntervalSec) UpdateRunCheckAndPublish(false);
    }
    g_updaterRunning.store(false);
}
