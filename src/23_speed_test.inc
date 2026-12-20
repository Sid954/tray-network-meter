// ===========================================================================
// Built-in speed test (WinHTTP against public speed-test servers)
// ===========================================================================
// Every number is measured from bytes that really moved over the network:
//  - latency/jitter: time until a small response arrives on an already-connected HTTP
//    session (one warm-up probe covers DNS/TCP/TLS), then a few measured probes,
//  - download: N parallel connections stream the tester's download endpoint (Cloudflare
//    and LibreSpeed "garbage"; byte ranges from Hetzner / Vultr files) until the per-tester
//    byte budget or the time window runs out,
//  - upload: N parallel connections POST pseudo-random bodies to the tester's upload
//    endpoint (Cloudflare /__up, LibreSpeed empty.php) within the upload budget,
//  - speed = bytes * 8 / wall-clock seconds / 1e6 (decimal Mbps, the usual speed-test unit).
// The wall clock covers the whole phase, including connection setup, so results err on
// the low side rather than being inflated. "Test all" runs every tester in turn and then
// pings a list of regional public endpoints (AWS S3 regional hosts) with small GETs.
enum SpeedPhase { SPEED_IDLE = 0, SPEED_LATENCY = 1, SPEED_DOWNLOAD = 2, SPEED_UPLOAD = 3 };
enum SpeedSourceKind { SPEED_SRC_CLOUDFLARE = 0, SPEED_SRC_LIBRESPEED = 1, SPEED_SRC_FILE = 2 };
enum SpeedJobKind { SPEED_JOB_SINGLE = 0, SPEED_JOB_ALL = 1, SPEED_JOB_LATENCY = 2 };

struct SpeedResult {
    bool valid = false;
    bool canceled = false;
    uint64_t whenUnix = 0;
    double downMbps = 0.0, upMbps = 0.0, latencyMs = 0.0, jitterMs = 0.0;
    double loadedMs = 0.0;   // ping measured while the download was saturating the link (0 = not measured)
    double downMB = 0.0, upMB = 0.0, seconds = 0.0;
    int connections = 4;
    std::wstring id;  // tester id (one of kSpeedSources); empty for results saved by older builds
};

struct LatencyResult {
    bool valid = false;
    std::wstring id;  // region code (one of kLatencyEndpoints)
    double ms = 0.0, jitterMs = 0.0;
    uint64_t whenUnix = 0;
};

struct SpeedSource {
    const wchar_t* id;
    const wchar_t* name;
    const wchar_t* region;
    const wchar_t* host;
    int kind;
    const wchar_t* path;  // LibreSpeed backend folder, or the file path for file servers
    bool canUpload;
};

// Public speed-test servers that answered real requests from this machine (checked Dec 2026).
// Cloudflare and the LibreSpeed back ends measure latency, download and upload; the Hetzner
// and Vultr file servers serve byte ranges, so they measure latency and download only.
static const SpeedSource kSpeedSources[] = {
    {L"cloudflare",  L"Cloudflare",    L"Global CDN",          L"speed.cloudflare.com",          SPEED_SRC_CLOUDFLARE, L"",              true},
    {L"sharktech",   L"Sharktech",     L"US \u00B7 Chicago",   L"chispeed.sharktech.net",        SPEED_SRC_LIBRESPEED, L"/backend/",     true},
    {L"fsit",        L"fs-it systems", L"Europe",              L"speed.fs-it.systems",           SPEED_SRC_LIBRESPEED, L"/backend/",     true},
    {L"clouvider",   L"Clouvider",     L"EU \u00B7 Amsterdam", L"ams.speedtest.clouvider.net",   SPEED_SRC_LIBRESPEED, L"/backend/",     true},
    {L"rackgenius",  L"RackGenius",    L"US \u00B7 Detroit",   L"librespeed-dtw.rackgenius.com", SPEED_SRC_LIBRESPEED, L"/backend/",     true},
    {L"hetzner-nbg", L"Hetzner",       L"DE \u00B7 Nuremberg", L"nbg1-speed.hetzner.com",        SPEED_SRC_FILE,       L"/100MB.bin",    false},
    {L"hetzner-hel", L"Hetzner",       L"FI \u00B7 Helsinki",  L"hel1-speed.hetzner.com",        SPEED_SRC_FILE,       L"/100MB.bin",    false},
    {L"hetzner-ash", L"Hetzner",       L"US \u00B7 Ashburn",   L"ash-speed.hetzner.com",         SPEED_SRC_FILE,       L"/100MB.bin",    false},
    {L"hetzner-sin", L"Hetzner",       L"SG \u00B7 Singapore", L"sin-speed.hetzner.com",         SPEED_SRC_FILE,       L"/100MB.bin",    false},
    {L"vultr-jp",    L"Vultr",         L"JP \u00B7 Tokyo",     L"hnd-jp-ping.vultr.com",         SPEED_SRC_FILE,       L"/vultr.com.100MB.bin", false},
};
static const int kSpeedSourceCount = (int)(sizeof(kSpeedSources) / sizeof(kSpeedSources[0]));

struct LatencyEndpoint {
    const wchar_t* id;    // AWS region code
    const wchar_t* name;  // city / area shown in the list
    const wchar_t* host;
    const wchar_t* path;
};

// Regional public endpoints for the latency sweep: AWS S3 regional hosts answer a plain GET /
// with a short 307 redirect (which is not followed), so the round trip measures the network
// path to that region. Every region below was verified to answer before being added.
static const LatencyEndpoint kLatencyEndpoints[] = {
    {L"ap-southeast-1", L"Singapore",   L"s3.ap-southeast-1.amazonaws.com", L"/"},
    {L"ap-south-1",     L"Mumbai",      L"s3.ap-south-1.amazonaws.com",     L"/"},
    {L"ap-northeast-1", L"Tokyo",       L"s3.ap-northeast-1.amazonaws.com", L"/"},
    {L"ap-northeast-3", L"Osaka",       L"s3.ap-northeast-3.amazonaws.com", L"/"},
    {L"ap-northeast-2", L"Seoul",       L"s3.ap-northeast-2.amazonaws.com", L"/"},
    {L"ap-east-1",      L"Hong Kong",   L"s3.ap-east-1.amazonaws.com",      L"/"},
    {L"ap-southeast-2", L"Sydney",      L"s3.ap-southeast-2.amazonaws.com", L"/"},
    {L"ap-southeast-3", L"Jakarta",     L"s3.ap-southeast-3.amazonaws.com", L"/"},
    {L"us-east-1",      L"N. Virginia", L"s3.us-east-1.amazonaws.com",      L"/"},
    {L"us-east-2",      L"Ohio",        L"s3.us-east-2.amazonaws.com",      L"/"},
    {L"us-west-1",      L"California",  L"s3.us-west-1.amazonaws.com",      L"/"},
    {L"us-west-2",      L"Oregon",      L"s3.us-west-2.amazonaws.com",      L"/"},
    {L"ca-central-1",   L"Canada",      L"s3.ca-central-1.amazonaws.com",   L"/"},
    {L"mx-central-1",   L"Mexico",      L"s3.mx-central-1.amazonaws.com",   L"/"},
    {L"eu-west-1",      L"Ireland",     L"s3.eu-west-1.amazonaws.com",      L"/"},
    {L"eu-west-2",      L"London",      L"s3.eu-west-2.amazonaws.com",      L"/"},
    {L"eu-central-1",   L"Frankfurt",   L"s3.eu-central-1.amazonaws.com",   L"/"},
    {L"eu-west-3",      L"Paris",       L"s3.eu-west-3.amazonaws.com",      L"/"},
    {L"eu-north-1",     L"Stockholm",   L"s3.eu-north-1.amazonaws.com",     L"/"},
    {L"eu-south-1",     L"Milan",       L"s3.eu-south-1.amazonaws.com",     L"/"},
    {L"eu-south-2",     L"Spain",       L"s3.eu-south-2.amazonaws.com",     L"/"},
    {L"eu-central-2",   L"Zurich",      L"s3.eu-central-2.amazonaws.com",   L"/"},
    {L"me-central-1",   L"Dubai",       L"s3.me-central-1.amazonaws.com",   L"/"},
    {L"il-central-1",   L"Tel Aviv",    L"s3.il-central-1.amazonaws.com",   L"/"},
    {L"af-south-1",     L"Cape Town",   L"s3.af-south-1.amazonaws.com",     L"/"},
    {L"sa-east-1",      L"S\u00E3o Paulo", L"s3.sa-east-1.amazonaws.com",  L"/"},
};
static const int kLatencyEndpointCount = (int)(sizeof(kLatencyEndpoints) / sizeof(kLatencyEndpoints[0]));

static const int kSpeedDownRequestBytes = 100 * 1000 * 1000;  // size of one download response: each connection streams a single long response
// Like mainstream speed testers, each throughput phase first streams a warm-up that is thrown
// away (TCP slow start / buffer ramp-up) and then measures a sustained multi-second window.
// Every connection streams one long response (download) or one long request body (upload) for
// the whole phase, so there are no stalls from re-requesting between small chunks.
// The byte caps are only a safety limit: they include the warm-up, and a very fast line can
// reach a cap before the measured window ends. Everything stays in memory, nothing is saved.
static const int kSpeedDownCapBytes = 300 * 1000 * 1000;     // per-tester download budget of one run (warm-up included)
static const int kSpeedUpCapBytes = 200 * 1000 * 1000;       // per-tester upload budget of one run (warm-up included)
static const int kSpeedUpPayloadBytes = 8 * 1024 * 1024;     // pseudo-random upload pattern, repeated for the whole request body
static const DWORD kSpeedWarmupMs = 3000;                    // start of each throughput phase whose bytes are discarded
static const DWORD kSpeedMeasureMs = 10000;                  // measured window after the warm-up
static const int kSpeedLatencyProbes = 5;                    // measured tests per tester (after one warm-up probe)
// "Test all" leaves a tester alone while its stored result is newer than this. Speed servers limit
// one IP by how many tests it runs, so a sweep only measures the testers that really need it
// (no result yet, or an old one). Ctrl+click on "Test all" forces a full retest instead.
static const uint64_t kSpeedSkipFreshSecs = 20 * 60;
static const int kRegionProbeCount = 3;                      // measured probes per region (after one warm-up probe)
static const int kLatencySweepThreads = 8;                   // regional endpoints probed at the same time

static std::mutex g_speedMx;
static SpeedResult g_speedLast;            // the most recent finished result (headline fallback)
static SpeedResult g_speedLive;            // the tester run in progress, filled phase by phase
static bool g_speedLiveActive = false;
static std::wstring g_speedNote;           // status or error text of the current/last run
static int g_speedNoteRateSrc = -1;        // >= 0: the note is the rate-limit warning of this tester (rebuilt live from its cooldown)
static std::vector<SpeedResult> g_testerResults;      // one slot per kSpeedSources entry
static std::vector<LatencyResult> g_latencyResults;   // one slot per kLatencyEndpoints entry
// Round 11: every finished real measurement, oldest first, capped. Independent of the per-tester
// table so a new result never overwrites the record of what the line measured earlier.
static const int kSpeedHistoryMax = 60;
static std::vector<SpeedResult> g_speedHistory;
static_assert(kSpeedHistoryMax > 0, "speed history keeps at least one result");
static std::atomic<int> g_speedPhase{SPEED_IDLE};
static std::atomic<bool> g_speedRunning{false};
static std::atomic<int> g_speedJobKind{-1};    // kind of the current/last job (SPEED_JOB_*)
static std::atomic<int> g_speedFinishSeq{0};   // bumped when a job finishes, so the UI can toast once
static std::atomic<bool> g_speedCancel{false};
static std::atomic<uint64_t> g_speedPhaseStart{0};
static std::atomic<uint64_t> g_speedPhaseBytes{0};
static std::atomic<int> g_speedActiveSrc{0};    // tester being measured now (-1 during the region ping)
static std::atomic<bool> g_speedSweep{false};   // "Test all" is running through the tester list
static std::atomic<bool> g_regionSweep{false};  // regional latency probes are running
static std::atomic<int> g_speedSweepPos{0};     // 0-based index of the tester being measured in a sweep
static std::atomic<int> g_latencyDone{0};       // region endpoints that answered in the current sweep
static int g_speedSelectedSrc = 0;              // tester the Run button targets (UI thread only)

static double SpeedNowMs() {
    static LARGE_INTEGER freq{};
    if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    if (freq.QuadPart == 0) return 0.0;
    return (double)c.QuadPart * 1000.0 / (double)freq.QuadPart;
}

static uint64_t SpeedUnixNow() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return (uint64_t)((u.QuadPart - 116444736000000000ULL) / 10000000ULL);
}

static double SpeedMbpsFrom(uint64_t bytes, double ms) {
    if (bytes == 0 || !(ms > 0.0)) return 0.0;
    return (double)bytes * 8000.0 / ms / 1e6;
}

// Mean round-trip time and mean absolute difference (jitter) of the latency samples.
static void SpeedLatencyStats(const std::vector<double>& samples, double& meanMs, double& jitterMs) {
    meanMs = 0.0;
    jitterMs = 0.0;
    if (samples.empty()) return;
    double sum = 0.0;
    for (double v : samples) sum += v;
    meanMs = sum / (double)samples.size();
    double jsum = 0.0;
    for (size_t i = 1; i < samples.size(); i++) jsum += fabs(samples[i] - samples[i - 1]);
    jitterMs = samples.size() > 1 ? jsum / (double)(samples.size() - 1) : 0.0;
}

static std::vector<std::wstring> SpeedSplitFields(const std::wstring& s, wchar_t sep);

// Tester ids are plain lowercase words; anything else is dropped so stored lines stay parseable.
static std::wstring SpeedCleanId(const std::wstring& s) {
    std::wstring o;
    for (wchar_t c : s) {
        if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') || c == L'-') o += c;
        if (o.size() >= 32) break;
    }
    return o;
}

// Version 2 appends the tester id ("...;canceled;id") and, since v1.3.0, the loaded latency
// ("...;id;loadedMs"); version 1 and earlier v2 values without the loaded field still parse.
static std::wstring SerializeSpeedResult(const SpeedResult& r) {
    wchar_t buf[384];
    swprintf(buf, 384, L"2;%.4f;%.4f;%.2f;%.2f;%.3f;%.3f;%.2f;%llu;%d;%d;%ls;%.2f", r.downMbps, r.upMbps, r.latencyMs, r.jitterMs,
             r.downMB, r.upMB, r.seconds, (unsigned long long)r.whenUnix, ClampInt(r.connections, 1, 8), r.canceled ? 1 : 0,
             SpeedCleanId(r.id).c_str(), std::max(0.0, r.loadedMs));
    return buf;
}

static bool ParseSpeedResult(const std::wstring& text, SpeedResult& out) {
    std::vector<std::wstring> f = SpeedSplitFields(text, L';');
    if (f.size() < 11) return false;
    int ver = (int)wcstol(f[0].c_str(), nullptr, 10);
    if (ver != 1 && ver != 2) return false;
    unsigned long long when = wcstoull(f[8].c_str(), nullptr, 10);
    if (when == 0) return false;
    SpeedResult r;
    r.valid = true;
    r.downMbps = std::max(0.0, wcstod(f[1].c_str(), nullptr));
    r.upMbps = std::max(0.0, wcstod(f[2].c_str(), nullptr));
    r.latencyMs = std::max(0.0, wcstod(f[3].c_str(), nullptr));
    r.jitterMs = std::max(0.0, wcstod(f[4].c_str(), nullptr));
    r.downMB = std::max(0.0, wcstod(f[5].c_str(), nullptr));
    r.upMB = std::max(0.0, wcstod(f[6].c_str(), nullptr));
    r.seconds = std::max(0.0, wcstod(f[7].c_str(), nullptr));
    r.whenUnix = (uint64_t)when;
    r.connections = ClampInt((int)wcstol(f[9].c_str(), nullptr, 10), 1, 8);
    r.canceled = wcstol(f[10].c_str(), nullptr, 10) != 0;
    if (ver == 2 && f.size() >= 12) r.id = SpeedCleanId(f[11]);
    if (f.size() >= 13) r.loadedMs = std::max(0.0, wcstod(f[12].c_str(), nullptr));
    out = r;
    return true;
}

static std::wstring FormatMbps(double mbps) {
    wchar_t b[32];
    if (!std::isfinite(mbps) || mbps < 0.0) mbps = 0.0;
    if (mbps >= 100.0) swprintf(b, 32, L"%.0f", mbps);
    else if (mbps >= 10.0) swprintf(b, 32, L"%.1f", mbps);
    else swprintf(b, 32, L"%.2f", mbps);
    return b;
}

static std::wstring FormatMs(double ms) {
    wchar_t b[32];
    if (!std::isfinite(ms) || ms < 0.0) ms = 0.0;
    if (ms >= 100.0) swprintf(b, 32, L"%.0f", ms);
    else swprintf(b, 32, L"%.1f", ms);
    return b;
}

// Local time of a Unix timestamp as "18 Dec, 01:42" for the speed test's "last run" line.
static std::wstring SpeedLocalTimeText(uint64_t unixSecs) {
    ULARGE_INTEGER u{};
    u.QuadPart = unixSecs * 10000000ULL + 116444736000000000ULL;
    FILETIME futc{u.LowPart, u.HighPart}, fl{};
    SYSTEMTIME st{};
    if (!FileTimeToLocalFileTime(&futc, &fl) || !FileTimeToSystemTime(&fl, &st)) return L"";
    wchar_t b[64];
    swprintf(b, 64, L"%d %ls, %02d:%02d", (int)st.wDay, kMonthShort[ClampInt((int)st.wMonth - 1, 0, 11)], (int)st.wHour, (int)st.wMinute);
    return b;
}

static std::vector<std::wstring> SpeedSplitFields(const std::wstring& s, wchar_t sep) {
    std::vector<std::wstring> out;
    size_t start = 0;
    for (;;) {
        size_t p = s.find(sep, start);
        if (p == std::wstring::npos) { out.push_back(s.substr(start)); break; }
        out.push_back(s.substr(start, p - start));
        start = p + 1;
    }
    return out;
}

static std::vector<std::wstring> SpeedSplitLines(const std::wstring& s) {
    std::vector<std::wstring> out;
    size_t start = 0;
    while (start < s.size()) {
        size_t p = s.find(L'\n', start);
        std::wstring line = s.substr(start, p == std::wstring::npos ? std::wstring::npos : p - start);
        while (!line.empty() && (line.back() == L'\r' || line.back() == L' ')) line.pop_back();
        if (!line.empty()) out.push_back(line);
        if (p == std::wstring::npos) break;
        start = p + 1;
    }
    return out;
}

static int SpeedSourceIndexById(const std::wstring& id) {
    if (id.empty()) return -1;
    for (int i = 0; i < kSpeedSourceCount; i++) if (_wcsicmp(kSpeedSources[i].id, id.c_str()) == 0) return i;
    return -1;
}

static int LatencyEndpointIndexById(const std::wstring& id) {
    if (id.empty()) return -1;
    for (int i = 0; i < kLatencyEndpointCount; i++) if (_wcsicmp(kLatencyEndpoints[i].id, id.c_str()) == 0) return i;
    return -1;
}

// --- Rate limiting ---------------------------------------------------------
// Speed servers (Cloudflare in particular) answer HTTP 429 with a Retry-After header when one
// IP has run too many tests. The mod honors that back-off per tester instead of retrying
// blindly: the tester is skipped by "Test all" and manual runs of it are refused until the
// cooldown expires, while the header note and the tester row keep counting down.

static std::wstring SpeedFormatRetry(uint64_t secs) {
    wchar_t b[48];
    if (secs < 60) swprintf(b, 48, L"%llu sec", (unsigned long long)std::max<uint64_t>(1, secs));
    else if (secs < 3600) swprintf(b, 48, L"%llu min", (unsigned long long)((secs + 59) / 60));
    else swprintf(b, 48, L"%llu h %llu min", (unsigned long long)(secs / 3600), (unsigned long long)((secs % 3600 + 59) / 60));
    return b;
}

// Unix time of an HTTP-date such as "Sat, 19 Dec 2026 02:30:00 GMT" (0 when unparseable).
static uint64_t SpeedParseHttpDateUnix(const std::wstring& value) {
    static const wchar_t* kMonths[12] = {L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"};
    std::vector<std::wstring> t;
    for (const std::wstring& part : SpeedSplitFields(value, L' ')) if (!part.empty()) t.push_back(part);
    if (t.size() < 5) return 0;
    int month = -1;
    for (int i = 0; i < 12; i++) if (_wcsicmp(t[2].c_str(), kMonths[i]) == 0) { month = i; break; }
    if (month < 0) return 0;
    const int day = (int)wcstol(t[1].c_str(), nullptr, 10), year = (int)wcstol(t[3].c_str(), nullptr, 10);
    std::vector<std::wstring> hms = SpeedSplitFields(t[4], L':');
    if (hms.size() < 3) return 0;
    int hh = (int)wcstol(hms[0].c_str(), nullptr, 10), mm = (int)wcstol(hms[1].c_str(), nullptr, 10), ss = (int)wcstol(hms[2].c_str(), nullptr, 10);
    if (day < 1 || day > 31 || year < 2020 || year > 2100 || hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 60) return 0;
    if (ss > 59) ss = 59;  // leap second
    SYSTEMTIME st{};
    st.wYear = (WORD)year; st.wMonth = (WORD)(month + 1); st.wDay = (WORD)day; st.wHour = (WORD)hh; st.wMinute = (WORD)mm; st.wSecond = (WORD)ss;
    FILETIME ft{};
    if (!SystemTimeToFileTime(&st, &ft)) return 0;
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
    if (u.QuadPart < 116444736000000000ULL) return 0;
    return (uint64_t)((u.QuadPart - 116444736000000000ULL) / 10000000ULL);
}

static const uint64_t kSpeedRetryMinSecs = 30;
static const uint64_t kSpeedRetryMaxSecs = 24 * 3600;
static const uint64_t kSpeedRetryDefaultSecs = 60;

// Turns a Retry-After value (delay-seconds or HTTP-date) into the Unix time the tester may be
// used again. Missing or garbled values fall back to a short default, and the result is always
// clamped to [now + 30 s, now + 24 h] so a broken header cannot park a tester forever.
static uint64_t SpeedRetryUntilFromHeader(const std::wstring& raw, uint64_t nowUnix) {
    size_t a = 0, b = raw.size();
    while (a < b && (raw[a] == L' ' || raw[a] == L'\t' || raw[a] == L'\r' || raw[a] == L'\n' || raw[a] == L'\0')) a++;
    while (b > a && (raw[b - 1] == L' ' || raw[b - 1] == L'\t' || raw[b - 1] == L'\r' || raw[b - 1] == L'\n' || raw[b - 1] == L'\0')) b--;
    const std::wstring v = raw.substr(a, b - a);
    if (v.empty()) return nowUnix + kSpeedRetryDefaultSecs;
    bool digits = true;
    uint64_t secs = 0;
    for (wchar_t c : v) {
        if (c < L'0' || c > L'9') { digits = false; break; }
        secs = secs * 10 + (uint64_t)(c - L'0');
        if (secs > kSpeedRetryMaxSecs) secs = kSpeedRetryMaxSecs;
    }
    if (digits) return nowUnix + std::min(std::max(secs, kSpeedRetryMinSecs), kSpeedRetryMaxSecs);
    const uint64_t when = SpeedParseHttpDateUnix(v);
    if (when == 0) return nowUnix + kSpeedRetryDefaultSecs;
    if (when <= nowUnix) return nowUnix + kSpeedRetryMinSecs;
    if (when > nowUnix + kSpeedRetryMaxSecs) return nowUnix + kSpeedRetryMaxSecs;
    return when;
}

// Reads Retry-After from a 429 response and returns the Unix time the server asked us to wait until.
static uint64_t SpeedRateLimitFromResponse(HINTERNET req) {
    wchar_t buf[128] = {};
    DWORD len = sizeof(buf);
    std::wstring raw;
    if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CUSTOM, L"Retry-After", buf, &len, WINHTTP_HEADER_NAME_BY_INDEX)) raw = buf;
    return SpeedRetryUntilFromHeader(raw, SpeedUnixNow());
}

// Records that the server rate limited this tester: keeps the latest back-off deadline in untilUnix.
static void SpeedNoteRateLimited(HINTERNET req, std::atomic<uint64_t>& untilUnix) {
    uint64_t until = SpeedRateLimitFromResponse(req);
    uint64_t prev = untilUnix.load();
    while (until > prev && !untilUnix.compare_exchange_weak(prev, until)) {}
}

static std::atomic<uint64_t> g_testerCooldown[kSpeedSourceCount];      // Unix time the tester may be used again (0 = not rate limited)
static std::atomic<uint64_t> g_testerLastRunTick[kSpeedSourceCount];   // GetTickCount64() when a manual run of the tester last finished
static const ULONGLONG kSpeedRepeatGapMs = 15000;                       // minimum gap between manual runs of the same tester

static uint64_t SpeedCooldownRemaining(int srcIdx) {
    if (srcIdx < 0 || srcIdx >= kSpeedSourceCount) return 0;
    uint64_t until = g_testerCooldown[srcIdx].load();
    uint64_t now = SpeedUnixNow();
    return until > now ? until - now : 0;
}

static uint64_t SpeedMaxCooldownRemaining() {
    uint64_t mx = 0;
    for (int i = 0; i < kSpeedSourceCount; i++) mx = std::max(mx, SpeedCooldownRemaining(i));
    return mx;
}

static void SpeedSetCooldown(int srcIdx, uint64_t untilUnix) {
    if (srcIdx < 0 || srcIdx >= kSpeedSourceCount || untilUnix == 0) return;
    uint64_t cur = g_testerCooldown[srcIdx].load();
    while (untilUnix > cur && !g_testerCooldown[srcIdx].compare_exchange_weak(cur, untilUnix)) {}
}

static std::wstring SpeedRateLimitedNote(int srcIdx, uint64_t untilUnix) {
    const wchar_t* name = (srcIdx >= 0 && srcIdx < kSpeedSourceCount) ? kSpeedSources[srcIdx].name : L"Server";
    uint64_t now = SpeedUnixNow();
    if (untilUnix <= now) return std::wstring(name) + L" is rate limiting this connection \u00B7 try again later";
    return std::wstring(name) + L" is rate limiting this connection \u00B7 try again in " + SpeedFormatRetry(untilUnix - now);
}

// Both result tables are fixed-size and indexed like kSpeedSources / kLatencyEndpoints.
// Caller holds g_speedMx.
static void SpeedEnsureTablesLocked() {
    if ((int)g_testerResults.size() != kSpeedSourceCount) {
        g_testerResults.assign((size_t)kSpeedSourceCount, SpeedResult{});
        for (int i = 0; i < kSpeedSourceCount; i++) g_testerResults[(size_t)i].id = kSpeedSources[i].id;
    }
    if ((int)g_latencyResults.size() != kLatencyEndpointCount) {
        g_latencyResults.assign((size_t)kLatencyEndpointCount, LatencyResult{});
        for (int i = 0; i < kLatencyEndpointCount; i++) g_latencyResults[(size_t)i].id = kLatencyEndpoints[i].id;
    }
}

// True when a tester result is a real, completed measurement newer than maxAgeSecs.
static bool SpeedResultFresh(const SpeedResult& r, uint64_t nowUnix, uint64_t maxAgeSecs) {
    return r.valid && !r.canceled && r.whenUnix != 0 && nowUnix >= r.whenUnix && nowUnix - r.whenUnix < maxAgeSecs;
}

static bool SpeedTesterIsFresh(int srcIdx, uint64_t nowUnix) {
    std::lock_guard<std::mutex> lock(g_speedMx);
    SpeedEnsureTablesLocked();
    if (srcIdx < 0 || srcIdx >= kSpeedSourceCount) return false;
    return SpeedResultFresh(g_testerResults[(size_t)srcIdx], nowUnix, kSpeedSkipFreshSecs);
}

// What a plain "Test all" runs: every tester that is not rate-limited and has no result newer
// than kSpeedSkipFreshSecs. Testers with a fresh result keep it and are skipped, so a sweep stops
// re-hitting the same servers (and tripping their rate limits) and no row ever goes blank.
static void SpeedSweepPlan(uint64_t nowUnix, std::vector<int>& toRun, int& skippedFresh, int& skippedLimited) {
    toRun.clear();
    skippedFresh = 0;
    skippedLimited = 0;
    std::lock_guard<std::mutex> lock(g_speedMx);
    SpeedEnsureTablesLocked();
    for (int i = 0; i < kSpeedSourceCount; i++) {
        if (SpeedCooldownRemaining(i) > 0) { skippedLimited++; continue; }
        if (SpeedResultFresh(g_testerResults[(size_t)i], nowUnix, kSpeedSkipFreshSecs)) { skippedFresh++; continue; }
        toRun.push_back(i);
    }
}

// One line per measured tester:
// id;downMbps;upMbps;latencyMs;jitterMs;downMB;upMB;seconds;whenUnix;connections;canceled[;loadedMs]
static std::wstring SerializeTesterResults(const std::vector<SpeedResult>& v) {
    std::wstring out;
    for (const SpeedResult& r : v) {
        if (!r.valid || r.id.empty()) continue;
        wchar_t buf[320];
        swprintf(buf, 320, L"%ls;%.4f;%.4f;%.2f;%.2f;%.3f;%.3f;%.2f;%llu;%d;%d;%.2f\n", r.id.c_str(), r.downMbps, r.upMbps, r.latencyMs,
                 r.jitterMs, r.downMB, r.upMB, r.seconds, (unsigned long long)r.whenUnix, ClampInt(r.connections, 1, 8),
                 r.canceled ? 1 : 0, std::max(0.0, r.loadedMs));
        out += buf;
    }
    return out;
}

static bool ParseTesterResultLine(const std::wstring& line, SpeedResult& out) {
    std::vector<std::wstring> f = SpeedSplitFields(line, L';');
    if (f.size() < 11 || f[0].empty() || f[0].size() > 32) return false;
    wchar_t* end = nullptr;
    unsigned long long when = wcstoull(f[8].c_str(), &end, 10);
    if (end == f[8].c_str() || when == 0) return false;
    SpeedResult r;
    r.id = f[0];
    r.downMbps = std::max(0.0, wcstod(f[1].c_str(), nullptr));
    r.upMbps = std::max(0.0, wcstod(f[2].c_str(), nullptr));
    r.latencyMs = std::max(0.0, wcstod(f[3].c_str(), nullptr));
    r.jitterMs = std::max(0.0, wcstod(f[4].c_str(), nullptr));
    r.downMB = std::max(0.0, wcstod(f[5].c_str(), nullptr));
    r.upMB = std::max(0.0, wcstod(f[6].c_str(), nullptr));
    r.seconds = std::max(0.0, wcstod(f[7].c_str(), nullptr));
    r.whenUnix = (uint64_t)when;
    r.connections = ClampInt((int)wcstol(f[9].c_str(), nullptr, 10), 1, 8);
    r.canceled = wcstol(f[10].c_str(), nullptr, 10) != 0;
    if (f.size() >= 12) r.loadedMs = std::max(0.0, wcstod(f[11].c_str(), nullptr));
    r.valid = true;
    out = r;
    return true;
}

// One line per region: id;ms;jitterMs;whenUnix
static std::wstring SerializeLatencyResults(const std::vector<LatencyResult>& v) {
    std::wstring out;
    for (const LatencyResult& r : v) {
        if (!r.valid || r.id.empty()) continue;
        wchar_t buf[160];
        swprintf(buf, 160, L"%ls;%.3f;%.3f;%llu\n", r.id.c_str(), r.ms, r.jitterMs, (unsigned long long)r.whenUnix);
        out += buf;
    }
    return out;
}

static bool ParseLatencyResultLine(const std::wstring& line, LatencyResult& out) {
    std::vector<std::wstring> f = SpeedSplitFields(line, L';');
    if (f.size() < 4 || f[0].empty() || f[0].size() > 32) return false;
    wchar_t* end = nullptr;
    unsigned long long when = wcstoull(f[3].c_str(), &end, 10);
    if (end == f[3].c_str() || when == 0) return false;
    LatencyResult r;
    r.id = f[0];
    r.ms = std::max(0.0, wcstod(f[1].c_str(), nullptr));
    r.jitterMs = std::max(0.0, wcstod(f[2].c_str(), nullptr));
    r.whenUnix = (uint64_t)when;
    r.valid = true;
    out = r;
    return true;
}

static void SpeedLoadSaved() {
    SpeedResult r;
    if (ParseSpeedResult(ReadStoredValue(L"UI.SpeedLast"), r)) {
        std::lock_guard<std::mutex> lock(g_speedMx);
        if (!g_speedLast.valid) g_speedLast = r;
    }
    std::lock_guard<std::mutex> lock(g_speedMx);
    SpeedEnsureTablesLocked();
    for (const std::wstring& line : SpeedSplitLines(ReadStoredValue(L"UI.SpeedTesters"))) {
        SpeedResult tr;
        if (!ParseTesterResultLine(line, tr)) continue;
        int idx = SpeedSourceIndexById(tr.id);
        if (idx >= 0) g_testerResults[(size_t)idx] = tr;
    }
    for (const std::wstring& line : SpeedSplitLines(ReadStoredValue(L"UI.Latency"))) {
        LatencyResult lr;
        if (!ParseLatencyResultLine(line, lr)) continue;
        int idx = LatencyEndpointIndexById(lr.id);
        if (idx >= 0) g_latencyResults[(size_t)idx] = lr;
    }
    // Saved measurement history uses the same per-test line format as UI.SpeedTesters, under its
    // own key. Oldest first, capped so a long-lived install cannot grow without bound.
    g_speedHistory.clear();
    for (const std::wstring& line : SpeedSplitLines(ReadStoredValue(L"UI.SpeedHistory"))) {
        SpeedResult hr;
        if (!ParseTesterResultLine(line, hr)) continue;
        g_speedHistory.push_back(hr);
    }
    if ((int)g_speedHistory.size() > kSpeedHistoryMax)
        g_speedHistory.erase(g_speedHistory.begin(), g_speedHistory.end() - kSpeedHistoryMax);
    int sel = SpeedSourceIndexById(ReadStoredValue(L"UI.SpeedSource"));
    if (sel >= 0) g_speedSelectedSrc = sel;
}

struct SpeedHeadline {
    SpeedResult result;
    int srcIdx = -1;
    int testerCount = 0;  // valid tester results the best was picked from
};

// Headline for the stat cards while idle: the best real download observed across the testers,
// so one slow or distant tester cannot hide the connection's actual speed. Falls back to the
// saved single result of older builds when no per-tester result exists yet.
static SpeedHeadline SpeedGetHeadline() {
    SpeedHeadline h;
    std::lock_guard<std::mutex> lock(g_speedMx);
    SpeedEnsureTablesLocked();
    for (int i = 0; i < (int)g_testerResults.size(); i++) {
        const SpeedResult& r = g_testerResults[(size_t)i];
        if (!r.valid || r.downMB <= 0.0) continue;
        h.testerCount++;
        if (!h.result.valid || r.downMbps > h.result.downMbps) { h.result = r; h.srcIdx = i; }
    }
    if (!h.result.valid && g_speedLast.valid) {
        h.result = g_speedLast;
        h.srcIdx = SpeedSourceIndexById(g_speedLast.id);
    }
    return h;
}

static std::wstring SpeedGetNote() {
    int rateSrc = -1;
    std::wstring note;
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        note = g_speedNote;
        rateSrc = g_speedNoteRateSrc;
    }
    // A rate-limit note is rebuilt from the live cooldown so its countdown stays current, and
    // it disappears once the tester may be used again.
    if (rateSrc >= 0 && rateSrc < kSpeedSourceCount) {
        const uint64_t until = g_testerCooldown[rateSrc].load();
        if (SpeedUnixNow() >= until) return L"";
        return SpeedRateLimitedNote(rateSrc, until);
    }
    return note;
}

// True during the discarded warm-up at the start of a throughput phase.
static bool SpeedLiveWarming() {
    const int phase = g_speedPhase.load();
    if (phase != SPEED_DOWNLOAD && phase != SPEED_UPLOAD) return false;
    return GetTickCount64() < g_speedPhaseStart.load();
}

static std::vector<SpeedResult> SpeedGetTesters() {
    std::lock_guard<std::mutex> lock(g_speedMx);
    SpeedEnsureTablesLocked();
    return g_testerResults;
}

static std::vector<LatencyResult> SpeedGetLatency() {
    std::lock_guard<std::mutex> lock(g_speedMx);
    SpeedEnsureTablesLocked();
    return g_latencyResults;
}

// Finished real measurements, oldest first (UI thread snapshot).
static std::vector<SpeedResult> SpeedGetHistory() {
    std::lock_guard<std::mutex> lock(g_speedMx);
    return g_speedHistory;
}

// The tester run in progress (false when idle).
static bool SpeedGetLive(SpeedResult& out) {
    std::lock_guard<std::mutex> lock(g_speedMx);
    if (!g_speedLiveActive) return false;
    out = g_speedLive;
    return true;
}

static int SpeedGetSelectedSrc() { return ClampInt(g_speedSelectedSrc, 0, kSpeedSourceCount - 1); }

// Display order of the tester rows: measured testers fastest download first (high -> low),
// testers without a result after them in table order. Returns indices into kSpeedSources.
static std::vector<int> SpeedSortedTesterOrder(const std::vector<SpeedResult>& testers) {
    std::vector<int> order;
    order.reserve((size_t)kSpeedSourceCount);
    for (int i = 0; i < kSpeedSourceCount && i < (int)testers.size(); i++)
        if (testers[(size_t)i].valid && testers[(size_t)i].downMB > 0.0) order.push_back(i);
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return testers[(size_t)a].downMbps > testers[(size_t)b].downMbps; });
    for (int i = 0; i < kSpeedSourceCount; i++) {
        const bool measured = i < (int)testers.size() && testers[(size_t)i].valid && testers[(size_t)i].downMB > 0.0;
        if (!measured) order.push_back(i);
    }
    return order;
}

// Throughput of the phase that is running right now, from the bytes counted so far.
static double SpeedLivePhaseMbps() {
    int phase = g_speedPhase.load();
    if (phase != SPEED_DOWNLOAD && phase != SPEED_UPLOAD) return 0.0;
    uint64_t start = g_speedPhaseStart.load();
    uint64_t now = GetTickCount64();
    if (now <= start) return 0.0;
    return SpeedMbpsFrom(g_speedPhaseBytes.load(), (double)(now - start));
}

// Status line for the taskbar pill while a speed test runs.
//  - "Test all": "Testing N/10" while the testers run, then "Pinging N/26" for the region sweep.
//    Those two modes show the count only, never a live Mbps figure.
//  - A single test: phase label, the rate of the running throughput phase in Mbps, and progress
//    along the bottom bar (-2 = indeterminate while pinging). g_speedPhaseStart holds the warm-up
//    end for download/upload, so the rate only appears once the measured window has started;
//    warm-up bytes are discarded.
static bool WidgetSpeedRunning() { return g_speedRunning.load(); }

static bool WidgetSpeedStatus(std::wstring& label, double& mbps, float& progress) {
    mbps = 0.0;
    progress = -2.0f;
    if (!g_speedRunning.load()) return false;
    const int phase = g_speedPhase.load();
    const ULONGLONG now = GetTickCount64();
    if (g_regionSweep.load()) {
        const int doneCount = ClampInt(g_latencyDone.load(), 0, kLatencyEndpointCount);
        wchar_t b[48];
        swprintf(b, 48, L"Pinging %d/%d", doneCount, kLatencyEndpointCount);
        label = b;
        progress = ClampFloat((float)doneCount / (float)kLatencyEndpointCount, 0.0f, 1.0f);
        return true;
    }
    if (g_speedSweep.load()) {
        const int pos = ClampInt(g_speedSweepPos.load(), 0, kSpeedSourceCount - 1);
        wchar_t b[48];
        swprintf(b, 48, L"Testing %d/%d", pos + 1, kSpeedSourceCount);
        label = b;
        if (phase == SPEED_DOWNLOAD || phase == SPEED_UPLOAD) {
            const ULONGLONG warmEnd = g_speedPhaseStart.load();
            const ULONGLONG begin = warmEnd > (ULONGLONG)kSpeedWarmupMs ? warmEnd - (ULONGLONG)kSpeedWarmupMs : 0;
            const ULONGLONG total = (ULONGLONG)kSpeedWarmupMs + (ULONGLONG)kSpeedMeasureMs;
            const ULONGLONG el = now > begin ? now - begin : 0;
            progress = ClampFloat((float)((double)el / (double)total), 0.0f, 1.0f);
        }
        return true;
    }
    if (phase == SPEED_DOWNLOAD || phase == SPEED_UPLOAD) {
        const ULONGLONG warmEnd = g_speedPhaseStart.load();
        const ULONGLONG begin = warmEnd > (ULONGLONG)kSpeedWarmupMs ? warmEnd - (ULONGLONG)kSpeedWarmupMs : 0;
        const ULONGLONG total = (ULONGLONG)kSpeedWarmupMs + (ULONGLONG)kSpeedMeasureMs;
        const ULONGLONG el = now > begin ? now - begin : 0;
        progress = ClampFloat((float)((double)el / (double)total), 0.0f, 1.0f);
        if (now < warmEnd) {
            label = L"Warm-up";
        } else {
            label = phase == SPEED_DOWNLOAD ? L"Download" : L"Upload";
            mbps = SpeedLivePhaseMbps();
        }
    } else {
        label = L"Ping";
        progress = -2.0f;
    }
    return true;
}

static HINTERNET SpeedOpenSession() {
    HINTERNET session = WinHttpOpen(L"TrayNetworkMeter/1.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session)
        session = WinHttpOpen(L"TrayNetworkMeter/1.1", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    // Generous send/receive timeouts: a bursty or lossy path can pause a stream for several
    // seconds without the transfer being dead, and losing the connection mid-window distorts
    // the result more than waiting does.
    if (session) WinHttpSetTimeouts(session, 5000, 5000, 15000, 15000);
    return session;
}

static int SpeedResponseStatus(HINTERNET req) {
    DWORD status = 0, len = sizeof(status);
    if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len,
                             WINHTTP_NO_HEADER_INDEX))
        return 0;
    return (int)status;
}

// Request paths for the three tester types.
static std::wstring SpeedLatencyPath(const SpeedSource& src) {
    if (src.kind == SPEED_SRC_CLOUDFLARE) return L"/__down?bytes=0";
    if (src.kind == SPEED_SRC_LIBRESPEED) return std::wstring(src.path) + L"empty.php";
    return src.path;  // file servers: GET with "Range: bytes=0-0"
}

static std::wstring SpeedDownloadPath(const SpeedSource& src) {
    if (src.kind == SPEED_SRC_CLOUDFLARE) {
        wchar_t b[64];
        swprintf(b, 64, L"/__down?bytes=%d", kSpeedDownRequestBytes);
        return b;
    }
    if (src.kind == SPEED_SRC_LIBRESPEED) {
        wchar_t b[64];
        swprintf(b, 64, L"garbage.php?ckSize=%d", kSpeedDownRequestBytes / 1000000);
        return std::wstring(src.path) + b;
    }
    return src.path;  // file servers: GET with a byte range
}

static std::wstring SpeedUploadPath(const SpeedSource& src) {
    if (src.kind == SPEED_SRC_CLOUDFLARE) return L"/__up";
    return std::wstring(src.path) + L"empty.php";
}

// One small GET probe: time from sending the request to the end of its (tiny) response.
// rangeOneByte asks file servers for a single byte; anyAnswer accepts any HTTP status below
// 500 (the regional S3 hosts reply 307, which is not followed). A 429 is reported through
// rateUntil (when given) so the caller can back off instead of retrying.
static bool SpeedProbeOnce(HINTERNET connect, const wchar_t* path, bool rangeOneByte, bool anyAnswer, double& ms,
                           std::atomic<uint64_t>* rateUntil = nullptr) {
    HINTERNET req = WinHttpOpenRequest(connect, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                       WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH);
    if (!req) return false;
    if (anyAnswer) {
        DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(req, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    }
    if (rangeOneByte)
        WinHttpAddRequestHeaders(req, L"Range: bytes=0-0", (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    double t0 = SpeedNowMs();
    bool ok = WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) != FALSE &&
              WinHttpReceiveResponse(req, nullptr) != FALSE;
    if (ok) {
        char drain[128];
        DWORD got = 0;
        while (WinHttpReadData(req, drain, sizeof(drain), &got) && got > 0) {}
        ms = SpeedNowMs() - t0;
        const int st = SpeedResponseStatus(req);
        if (st == 429 && rateUntil) { SpeedNoteRateLimited(req, *rateUntil); ok = false; }
        else ok = anyAnswer ? (st >= 200 && st < 500) : (st == 200 || st == 206);
    }
    WinHttpCloseHandle(req);
    return ok;
}

// Streams the tester's download endpoint on one connection until the shared byte budget
// (capBytes, counted in `total`), the phase deadline or a rate-limit answer is reached. Every
// server is fetched with one long GET (file servers with a byte range that covers the budget),
// so the connection never idles between requests during the measured window. Bytes that arrive
// after warmupEndTick are also counted in `measured` (the bytes reported throughput is computed
// from). Transient failures are retried a few times.
static void SpeedDownloadWorker(HINTERNET connect, uint64_t endTick, uint64_t warmupEndTick, uint64_t capBytes, const wchar_t* path,
                                bool ranged, std::atomic<uint64_t>& total, std::atomic<uint64_t>& measured,
                                std::atomic<uint64_t>& rateUntil, std::atomic<int>& errors) {
    std::vector<char> buf(64 * 1024);
    int failStreak = 0;
    while (!g_speedCancel.load(std::memory_order_relaxed) && rateUntil.load(std::memory_order_relaxed) == 0) {
        const uint64_t used = total.load(std::memory_order_relaxed);
        if (GetTickCount64() >= endTick || used >= capBytes) break;
        HINTERNET req = WinHttpOpenRequest(connect, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                           WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH);
        if (!req) { errors.fetch_add(1); if (++failStreak >= 3) break; Sleep(40); continue; }
        if (ranged) {
            wchar_t hdr[64];
            swprintf(hdr, 64, L"Range: bytes=0-%llu", (unsigned long long)(capBytes - 1));
            WinHttpAddRequestHeaders(req, hdr, (DWORD)-1L, WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
        }
        bool ok = WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) != FALSE &&
                  WinHttpReceiveResponse(req, nullptr) != FALSE;
        bool transient = false;
        if (ok) {
            const int st = SpeedResponseStatus(req);
            if (st == 429) { SpeedNoteRateLimited(req, rateUntil); ok = false; }
            else if (st != 200 && st != 206) { ok = false; transient = true; errors.fetch_add(1); }
        } else {
            transient = true;
            errors.fetch_add(1);
        }
        uint64_t gotHere = 0;
        while (ok && !g_speedCancel.load(std::memory_order_relaxed)) {
            const uint64_t nowUsed = total.load(std::memory_order_relaxed);
            if (nowUsed >= capBytes || GetTickCount64() >= endTick) break;
            DWORD want = (DWORD)std::min<uint64_t>(buf.size(), capBytes - nowUsed);
            if (want == 0) break;
            DWORD got = 0;
            if (!WinHttpReadData(req, buf.data(), want, &got)) { errors.fetch_add(1); transient = true; break; }
            if (got == 0) break;  // response finished
            total.fetch_add(got, std::memory_order_relaxed);
            gotHere += got;
            if (GetTickCount64() >= warmupEndTick) {
                measured.fetch_add(got, std::memory_order_relaxed);
                g_speedPhaseBytes.fetch_add(got, std::memory_order_relaxed);
            }
        }
        WinHttpCloseHandle(req);
        if (gotHere > 0) failStreak = 0;
        if (rateUntil.load(std::memory_order_relaxed) != 0) break;
        // A response that simply ended (small file or the whole requested range was served) is
        // requested again, so the connection keeps streaming until the deadline or the budget.
        if (ok) continue;
        if (g_speedCancel.load(std::memory_order_relaxed) || GetTickCount64() >= endTick || total.load(std::memory_order_relaxed) >= capBytes) break;
        if (!transient) break;
        if (gotHere == 0 && ++failStreak >= 3) break;
        Sleep(40);
    }
}

// POSTs one continuous body on one connection until the shared byte budget `capBytes`, the
// phase deadline or a rate-limit answer is reached, and counts the body bytes WinHTTP accepted.
// The body length is the budget still unused when the request starts and its content is the
// pseudo-random pattern `payload` repeated, so a connection uploads for the whole phase without
// stopping between requests. Body bytes written after warmupEndTick are also counted in `measured`.
static void SpeedUploadWorker(HINTERNET connect, uint64_t endTick, uint64_t warmupEndTick, uint64_t capBytes, const wchar_t* path,
                              const std::vector<char>& payload, std::atomic<uint64_t>& total, std::atomic<uint64_t>& measured,
                              std::atomic<uint64_t>& rateUntil, std::atomic<int>& errors) {
    const DWORD kChunk = 64 * 1024;  // divides the payload size, so a chunk never wraps around
    int failStreak = 0;
    while (!g_speedCancel.load(std::memory_order_relaxed) && rateUntil.load(std::memory_order_relaxed) == 0) {
        const uint64_t used = total.load(std::memory_order_relaxed);
        if (GetTickCount64() >= endTick || used >= capBytes) break;
        HINTERNET req = WinHttpOpenRequest(connect, L"POST", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                           WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH);
        if (!req) { errors.fetch_add(1); if (++failStreak >= 3) break; Sleep(40); continue; }
        const DWORD bodyLen = (DWORD)std::min<uint64_t>(capBytes - used, 0x7FFFFFFFull);
        bool ok = bodyLen > 0 && WinHttpSendRequest(req, L"Content-Type: application/octet-stream", (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, bodyLen, 0) != FALSE;
        DWORD sent = 0;
        while (ok && sent < bodyLen) {
            const uint64_t nowUsed = total.load(std::memory_order_relaxed);
            if (g_speedCancel.load(std::memory_order_relaxed) || GetTickCount64() >= endTick || nowUsed >= capBytes) { ok = false; break; }
            const size_t off = (size_t)(sent % payload.size());
            // Never let a chunk run past the end of the payload buffer.
            DWORD want = (DWORD)std::min<uint64_t>(kChunk, std::min<uint64_t>(std::min<uint64_t>(bodyLen - sent, capBytes - nowUsed), payload.size() - off));
            DWORD written = 0;
            if (want == 0 || !WinHttpWriteData(req, payload.data() + off, want, &written) || written == 0) {
                errors.fetch_add(1);
                ok = false;
                break;
            }
            sent += written;
            total.fetch_add(written, std::memory_order_relaxed);
            if (GetTickCount64() >= warmupEndTick) {
                measured.fetch_add(written, std::memory_order_relaxed);
                g_speedPhaseBytes.fetch_add(written, std::memory_order_relaxed);
            }
        }
        bool answered = false;
        if (ok) {
            // Read the acknowledgement so the server has consumed the whole body before reuse.
            if (WinHttpReceiveResponse(req, nullptr)) {
                if (SpeedResponseStatus(req) == 429) SpeedNoteRateLimited(req, rateUntil);
                char drain[256];
                DWORD got = 0;
                while (WinHttpReadData(req, drain, sizeof(drain), &got) && got > 0) {}
                answered = true;
            } else {
                errors.fetch_add(1);
            }
        }
        WinHttpCloseHandle(req);
        if (rateUntil.load(std::memory_order_relaxed) != 0) break;
        if (answered) { failStreak = 0; continue; }
        // Stopped by the deadline, the budget or Cancel rather than by a failure: nothing to retry.
        if (g_speedCancel.load(std::memory_order_relaxed) || GetTickCount64() >= endTick || total.load(std::memory_order_relaxed) >= capBytes) break;
        if (++failStreak >= 3) break;
        Sleep(40);
    }
}

static void SpeedPersistTesters() {
    std::wstring s;
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        SpeedEnsureTablesLocked();
        s = SerializeTesterResults(g_testerResults);
    }
    Wh_SetStringValue(L"UI.SpeedTesters", s.c_str());
}

static void SpeedPersistLatency() {
    std::wstring s;
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        SpeedEnsureTablesLocked();
        s = SerializeLatencyResults(g_latencyResults);
    }
    Wh_SetStringValue(L"UI.Latency", s.c_str());
}

static void SpeedPostChanged() {
    if (HWND popup = g_hPopup.load()) PostMessageW(popup, APP_WM_SPEED, 0, 0);
}

// Stores the outcome of one tester. A failed or canceled run leaves the tester's earlier
// result in place; only completed measurements replace it and get persisted.
static void SpeedStoreTesterResult(int srcIdx, const SpeedResult& res, bool ok) {
    bool store = ok && res.valid && !res.canceled && srcIdx >= 0 && srcIdx < kSpeedSourceCount;
    if (!store) return;
    std::wstring savedLast, savedHistory;
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        SpeedEnsureTablesLocked();
        g_testerResults[(size_t)srcIdx] = res;
        g_speedLast = res;
        savedLast = SerializeSpeedResult(res);
        // Append the real measurement to the history ring (oldest first) and snapshot it for storage.
        g_speedHistory.push_back(res);
        if ((int)g_speedHistory.size() > kSpeedHistoryMax)
            g_speedHistory.erase(g_speedHistory.begin(), g_speedHistory.end() - kSpeedHistoryMax);
        savedHistory = SerializeTesterResults(g_speedHistory);
    }
    SpeedPersistTesters();
    Wh_SetStringValue(L"UI.SpeedLast", savedLast.c_str());
    Wh_SetStringValue(L"UI.SpeedHistory", savedHistory.c_str());
}

// Clears only the measurement history (the per-tester results, latency table and headline stay).
static void SpeedClearHistory() {
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        g_speedHistory.clear();
    }
    Wh_SetStringValue(L"UI.SpeedHistory", L"");
    SpeedPostChanged();
}

// Clears every stored speed-test result: the per-tester results, the regional latency table,
// the saved headline and their persisted copies. Single-tester runs and "Ping all" never call
// this; "Test all" calls it before it starts so old figures cannot be mistaken for new ones.
static void SpeedClearAllResults() {
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        SpeedEnsureTablesLocked();
        for (SpeedResult& r : g_testerResults) r = SpeedResult{};
        for (LatencyResult& l : g_latencyResults) l = LatencyResult{};
        g_speedLast = SpeedResult{};
        if (!g_speedLiveActive) g_speedLive = SpeedResult{};
    }
    Wh_SetStringValue(L"UI.SpeedTesters", L"");
    Wh_SetStringValue(L"UI.Latency", L"");
    Wh_SetStringValue(L"UI.SpeedLast", L"");
    SpeedPostChanged();
}

// Round 8: short pill label for a finished speed test ("↓ 120.4 Mbps  ↑ 12.3 Mbps").
static std::wstring WidgetSpeedFlashLabel(const SpeedResult& r) {
    wchar_t b[96];
    if (r.upMbps > 0.05)
        swprintf(b, 96, L"\u2193 %ls Mbps  \u2191 %ls Mbps", FormatMbps(r.downMbps).c_str(), FormatMbps(r.upMbps).c_str());
    else
        swprintf(b, 96, L"\u2193 %ls Mbps", FormatMbps(r.downMbps).c_str());
    return b;
}

// Ends the job. A non-empty note is shown in the Speed tab header while idle; rateSrc >= 0 marks
// it as the rate-limit warning of that tester, which is rebuilt from the live cooldown instead.
static void SpeedJobFinish(const std::wstring& note, int rateSrc = -1) {
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        g_speedLiveActive = false;
        g_speedNote = note;
        g_speedNoteRateSrc = rateSrc;
    }
    g_speedPhase.store(SPEED_IDLE);
    g_speedSweep.store(false);
    g_regionSweep.store(false);
    g_speedRunning.store(false);
    g_speedFinishSeq.fetch_add(1);
    SpeedPostChanged();
}

// Throughput result of one phase from the bytes counted after the warm-up. When the byte cap
// ran out during the warm-up there are no measured bytes yet, so the whole transfer (total
// bytes over the elapsed time) is used instead. Returns the Mbps value.
static double SpeedPhaseMbps(uint64_t totalBytes, uint64_t measuredBytes, uint64_t phaseStartTick, uint64_t warmupEndTick, uint64_t endTick) {
    const uint64_t doneTick = std::min<uint64_t>(GetTickCount64(), endTick);
    if (measuredBytes > 0 && doneTick > warmupEndTick) return SpeedMbpsFrom(measuredBytes, (double)(doneTick - warmupEndTick));
    if (totalBytes > 0 && doneTick > phaseStartTick) return SpeedMbpsFrom(totalBytes, (double)(doneTick - phaseStartTick));
    return 0.0;
}

// Measures one tester end to end: latency/jitter, download, and (when the server accepts
// uploads) upload. Returns true and a complete result on success; failNote explains a failure
// and failRateSrc is set to the tester index when the failure was an HTTP 429 rate limit.
static bool SpeedRunTester(int srcIdx, SpeedResult& res, std::wstring& failNote, int& failRateSrc) {
    const SpeedSource& src = kSpeedSources[srcIdx];
    const int connections = ClampInt(GetUiPrefs().speedConnections, 1, 8);
    const double t0 = SpeedNowMs();
    res = SpeedResult{};
    res.id = src.id;
    res.connections = connections;
    failRateSrc = -1;
    g_speedActiveSrc.store(srcIdx);
    g_speedPhaseBytes.store(0);
    g_speedPhaseStart.store(GetTickCount64());
    g_speedPhase.store(SPEED_LATENCY);
    std::atomic<uint64_t> rateUntil{0};  // set when a server answers 429; workers stop streaming once it is set
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        g_speedLive = res;
        g_speedLiveActive = true;
    }
    // Records the back-off the server asked for and builds the note for a rate-limited failure.
    auto rateLimited = [&]() {
        const uint64_t until = rateUntil.load();
        SpeedSetCooldown(srcIdx, until);
        failRateSrc = srcIdx;
        failNote = SpeedRateLimitedNote(srcIdx, until);
    };
    auto publishPing = [&]() {
        std::lock_guard<std::mutex> lock(g_speedMx);
        g_speedLive.latencyMs = res.latencyMs;
        g_speedLive.jitterMs = res.jitterMs;
    };
    auto publishPhase = [&](bool down) {
        std::lock_guard<std::mutex> lock(g_speedMx);
        if (down) { g_speedLive.downMB = res.downMB; g_speedLive.downMbps = res.downMbps; }
        else { g_speedLive.upMB = res.upMB; g_speedLive.upMbps = res.upMbps; }
    };

    HINTERNET session = SpeedOpenSession();
    if (!session) { failNote = L"Could not start WinHTTP"; return false; }
    HINTERNET connect = WinHttpConnect(session, src.host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!connect) {
        WinHttpCloseHandle(session);
        failNote = std::wstring(L"Could not reach ") + src.host;
        return false;
    }
    auto done = [&](bool ok) {
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        return ok;
    };

    // 1. Latency and jitter. The warm-up probe covers DNS/TCP/TLS and is not counted; a
    //    transient failure is retried, and a 429 ends the run with a rate-limit note.
    const std::wstring latPath = SpeedLatencyPath(src);
    const bool rangeOne = src.kind == SPEED_SRC_FILE;
    double ms = 0.0;
    bool warm = false;
    for (int attempt = 0; attempt < 3 && !warm && !g_speedCancel.load() && rateUntil.load() == 0; attempt++)
        warm = SpeedProbeOnce(connect, latPath.c_str(), rangeOne, false, ms, &rateUntil);
    if (g_speedCancel.load()) return done(false);
    if (rateUntil.load() != 0) { rateLimited(); return done(false); }
    if (!warm) { failNote = std::wstring(L"Could not reach ") + src.host; return done(false); }
    std::vector<double> samples;
    for (int attempt = 0; attempt < kSpeedLatencyProbes + 2 && (int)samples.size() < kSpeedLatencyProbes && !g_speedCancel.load() && rateUntil.load() == 0; attempt++)
        if (SpeedProbeOnce(connect, latPath.c_str(), rangeOne, false, ms, &rateUntil)) samples.push_back(ms);
    if (g_speedCancel.load()) return done(false);
    if (rateUntil.load() != 0) { rateLimited(); return done(false); }
    if (samples.empty()) { failNote = std::wstring(L"Latency test failed on ") + src.host; return done(false); }
    SpeedLatencyStats(samples, res.latencyMs, res.jitterMs);
    publishPing();

    // 2. Download: kSpeedWarmupMs discarded, then up to kSpeedMeasureMs of sustained transfer
    //    under the byte cap. g_speedPhaseStart holds the warm-up end so the live card shows the
    //    measured rate and no number during the warm-up.
    std::atomic<uint64_t> downBytes{0}, downMeasured{0};
    std::atomic<int> downErrors{0};
    const uint64_t dStartTick = GetTickCount64();
    const uint64_t dWarmEndTick = dStartTick + kSpeedWarmupMs;
    const uint64_t dEndTick = dWarmEndTick + kSpeedMeasureMs;
    g_speedPhaseBytes.store(0);
    g_speedPhaseStart.store(dWarmEndTick);
    g_speedPhase.store(SPEED_DOWNLOAD);
    const std::wstring downPath = SpeedDownloadPath(src);
    // Loaded latency (v1.3.0): a few small probes beside the download workers, started once the
    // warm-up is over, show how much the round trip grows while the link is saturated.
    std::atomic<bool> stopProbes{false};
    double loadedMs = 0.0;
    std::thread loadedProbe;
    loadedProbe = std::thread([&]() {
        const uint64_t startAt = dWarmEndTick + 500;
        while (!stopProbes.load() && !g_speedCancel.load() && rateUntil.load() == 0 && GetTickCount64() < startAt) Sleep(20);
        std::vector<double> loadedSamples;
        for (int attempt = 0; attempt < 6 && (int)loadedSamples.size() < 3 && !stopProbes.load() && !g_speedCancel.load() && rateUntil.load() == 0; attempt++) {
            if (GetTickCount64() >= dEndTick) break;
            double lms = 0.0;
            if (SpeedProbeOnce(connect, latPath.c_str(), rangeOne, false, lms, &rateUntil)) loadedSamples.push_back(lms);
        }
        if (!loadedSamples.empty()) {
            double mean = 0.0, jit = 0.0;
            SpeedLatencyStats(loadedSamples, mean, jit);
            loadedMs = mean;
            std::lock_guard<std::mutex> lock(g_speedMx);
            g_speedLive.loadedMs = mean;
        }
    });
    {
        const uint64_t cap = (uint64_t)kSpeedDownCapBytes;
        std::vector<std::thread> workers;
        workers.reserve((size_t)connections);
        for (int i = 0; i < connections; i++)
            workers.emplace_back([&]() {
                SpeedDownloadWorker(connect, dEndTick, dWarmEndTick, cap, downPath.c_str(), rangeOne, downBytes, downMeasured, rateUntil, downErrors);
            });
        for (std::thread& t : workers) t.join();
    }
    stopProbes.store(true);
    if (loadedProbe.joinable()) loadedProbe.join();
    res.loadedMs = loadedMs;
    if (g_speedCancel.load()) return done(false);
    if (rateUntil.load() != 0) { rateLimited(); return done(false); }
    const uint64_t dBytes = downBytes.load();
    res.downMB = (double)dBytes / 1e6;
    res.downMbps = SpeedPhaseMbps(dBytes, downMeasured.load(), dStartTick, dWarmEndTick, dEndTick);
    publishPhase(true);
    if (dBytes == 0) {
        failNote = std::wstring(L"Download test failed on ") + src.host + (downErrors.load() > 0 ? L" (network error)" : L" (no data received)");
        return done(false);
    }

    // 3. Upload, when the tester accepts POST bodies. The pseudo-random payload cannot be compressed.
    if (src.canUpload) {
        static std::vector<char> payload;  // one job thread runs at a time, so filling it once is enough
        if (payload.empty()) {
            payload.resize((size_t)kSpeedUpPayloadBytes);
            uint32_t rng = 0x9E3779B9u;
            for (size_t i = 0; i < payload.size(); i++) {
                rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
                payload[i] = (char)(rng & 0xFF);
            }
        }
        std::atomic<uint64_t> upBytes{0}, upMeasured{0};
        std::atomic<int> upErrors{0};
        const uint64_t uStartTick = GetTickCount64();
        const uint64_t uWarmEndTick = uStartTick + kSpeedWarmupMs;
        const uint64_t uEndTick = uWarmEndTick + kSpeedMeasureMs;
        g_speedPhaseBytes.store(0);
        g_speedPhaseStart.store(uWarmEndTick);
        g_speedPhase.store(SPEED_UPLOAD);
        const std::wstring upPath = SpeedUploadPath(src);
        {
            const uint64_t cap = (uint64_t)kSpeedUpCapBytes;
            std::vector<std::thread> workers;
            workers.reserve((size_t)connections);
            for (int i = 0; i < connections; i++)
                workers.emplace_back([&]() {
                    SpeedUploadWorker(connect, uEndTick, uWarmEndTick, cap, upPath.c_str(), payload, upBytes, upMeasured, rateUntil, upErrors);
                });
            for (std::thread& t : workers) t.join();
        }
        if (g_speedCancel.load()) return done(false);
        if (rateUntil.load() != 0) { rateLimited(); return done(false); }
        const uint64_t uBytes = upBytes.load();
        res.upMB = (double)uBytes / 1e6;
        res.upMbps = SpeedPhaseMbps(uBytes, upMeasured.load(), uStartTick, uWarmEndTick, uEndTick);
        publishPhase(false);
    }

    res.seconds = (SpeedNowMs() - t0) / 1000.0;
    res.whenUnix = SpeedUnixNow();
    res.valid = true;
    return done(true);
}

// Pings every regional endpoint with a few worker threads. Each endpoint gets one warm-up
// probe (DNS/TCP/TLS) and kRegionProbeCount measured probes; a dropped probe is retried (up to
// two extra attempts) so one lost packet does not leave a region blank, and the result replaces
// the stored value only when at least one measured probe answered. Returns how many endpoints
// did not answer at all.
static int LatencySweepRun() {
    std::atomic<int> next{0};
    std::atomic<int> failed{0};
    auto worker = [&]() {
        for (;;) {
            if (g_speedCancel.load(std::memory_order_relaxed)) break;
            int idx = next.fetch_add(1, std::memory_order_relaxed);
            if (idx >= kLatencyEndpointCount) break;
            const LatencyEndpoint& ep = kLatencyEndpoints[idx];
            LatencyResult lr;
            lr.id = ep.id;
            HINTERNET session = SpeedOpenSession();
            HINTERNET connect = session ? WinHttpConnect(session, ep.host, INTERNET_DEFAULT_HTTPS_PORT, 0) : nullptr;
            if (connect) {
                double ms = 0.0;
                bool warm = false;
                for (int attempt = 0; attempt < 3 && !warm && !g_speedCancel.load(std::memory_order_relaxed); attempt++)
                    warm = SpeedProbeOnce(connect, ep.path, false, true, ms);
                if (warm) {
                    std::vector<double> samples;
                    for (int attempt = 0; attempt < kRegionProbeCount + 2 && (int)samples.size() < kRegionProbeCount && !g_speedCancel.load(std::memory_order_relaxed); attempt++)
                        if (SpeedProbeOnce(connect, ep.path, false, true, ms)) samples.push_back(ms);
                    if (!samples.empty()) {
                        SpeedLatencyStats(samples, lr.ms, lr.jitterMs);
                        lr.valid = true;
                        lr.whenUnix = SpeedUnixNow();
                    }
                }
                WinHttpCloseHandle(connect);
            }
            if (session) WinHttpCloseHandle(session);
            if (lr.valid) {
                {
                    std::lock_guard<std::mutex> lock(g_speedMx);
                    SpeedEnsureTablesLocked();
                    if (idx < (int)g_latencyResults.size()) g_latencyResults[(size_t)idx] = lr;
                }
                g_latencyDone.fetch_add(1);
            } else {
                failed.fetch_add(1);
            }
            SpeedPostChanged();
        }
    };
    std::vector<std::thread> workers;
    int n = std::min(kLatencySweepThreads, kLatencyEndpointCount);
    for (int i = 0; i < n; i++) workers.emplace_back(worker);
    for (std::thread& t : workers) t.join();
    SpeedPersistLatency();
    return failed.load();
}

static void SpeedJobThread(int kind, int srcIdx) {
    if (kind == SPEED_JOB_SINGLE) {
        SpeedResult res;
        std::wstring fail;
        int rateSrc = -1;
        bool ok = SpeedRunTester(srcIdx, res, fail, rateSrc);
        g_testerLastRunTick[srcIdx].store(GetTickCount64());
        if (!g_speedCancel.load()) SpeedStoreTesterResult(srcIdx, res, ok);
        if (g_speedCancel.load()) SpeedJobFinish(L"Speed test canceled");
        else if (!ok) SpeedJobFinish(fail.empty() ? L"Speed test failed" : fail, rateSrc);
        else {
            WidgetArmTestResult(WRES_SPEED, WidgetSpeedFlashLabel(res));
            SpeedJobFinish(L"");
        }
        return;
    }
    int failCount = 0;   // testers and region endpoints that failed without being rate limited
    int limited = 0;     // testers skipped or stopped because the server answered 429
    int skippedFresh = 0;   // testers left alone because their stored result is still recent
    if (kind == SPEED_JOB_ALL) {
        // A tester that asked us to back off is left alone until its cooldown expires, and a tester
        // whose saved result is newer than kSpeedSkipFreshSecs is not measured again. Both keep the
        // result they already have; only a completed run replaces a tester's figure.
        std::vector<int> toRun;
        int skippedLimited = 0;
        SpeedSweepPlan(SpeedUnixNow(), toRun, skippedFresh, skippedLimited);
        limited += skippedLimited;
        SpeedPostChanged();
        for (int i : toRun) {
            if (g_speedCancel.load()) break;
            g_speedSweepPos.store(i);
            SpeedResult res;
            std::wstring fail;
            int rateSrc = -1;
            bool ok = SpeedRunTester(i, res, fail, rateSrc);
            g_testerLastRunTick[i].store(GetTickCount64());
            if (g_speedCancel.load()) break;
            if (!ok) { if (rateSrc >= 0) limited++; else failCount++; }
            SpeedStoreTesterResult(i, res, ok);
            SpeedPostChanged();
        }
    }
    std::wstring note;
    if (g_speedCancel.load()) {
        note = L"Speed test canceled";
    } else {
        // Region ping runs after the testers (and alone for "Ping all").
        g_speedPhase.store(SPEED_LATENCY);
        g_speedPhaseStart.store(GetTickCount64());
        g_speedPhaseBytes.store(0);
        g_regionSweep.store(true);
        g_speedActiveSrc.store(-1);
        g_latencyDone.store(0);
        failCount += LatencySweepRun();
        if (g_speedCancel.load()) {
            note = L"Speed test canceled";
        } else {
            if (failCount > 0) {
                wchar_t b[64];
                swprintf(b, 64, L"%d server%ls did not respond", failCount, failCount == 1 ? L"" : L"s");
                note = b;
            }
            if (limited > 0) {
                wchar_t b[64];
                swprintf(b, 64, L"%d tester%ls rate limited", limited, limited == 1 ? L"" : L"s");
                if (!note.empty()) note += L" \u00B7 ";
                note += b;
                if (kind == SPEED_JOB_ALL && limited == kSpeedSourceCount) note += L" \u00B7 try again later";
            }
            if (skippedFresh > 0) {
                wchar_t b[96];
                swprintf(b, 96, L"%d tester%ls skipped (recent result)", skippedFresh, skippedFresh == 1 ? L"" : L"s");
                if (!note.empty()) note += L" \u00B7 ";
                note += b;
            }
            // Round 9: brief pill flash with the throughput result that just finished.
            if (kind == SPEED_JOB_ALL) {
                SpeedHeadline h = SpeedGetHeadline();
                if (h.result.valid) WidgetArmTestResult(WRES_SPEED, WidgetSpeedFlashLabel(h.result));
            }
        }
    }
    SpeedJobFinish(note);
}

static bool StartSpeedJob(int kind, int srcIdx, bool forceAll = false) {
    bool expected = false;
    if (!g_speedRunning.compare_exchange_strong(expected, true)) return false;
    srcIdx = ClampInt(srcIdx, 0, kSpeedSourceCount - 1);
    // Spam protection: a tester that answered HTTP 429 is refused until its cooldown expires
    // (the note counts down live), and manual runs of the same tester are spaced out so
    // repeated clicks do not hammer the server.
    if (kind == SPEED_JOB_SINGLE) {
        const uint64_t now = SpeedUnixNow();
        const uint64_t until = g_testerCooldown[srcIdx].load();
        std::wstring blocked;
        int blockedRateSrc = -1;
        if (until > now) {
            blocked = SpeedRateLimitedNote(srcIdx, until);
            blockedRateSrc = srcIdx;
        } else {
            const uint64_t last = g_testerLastRunTick[srcIdx].load();
            const uint64_t tick = GetTickCount64();
            if (last != 0 && tick > last && tick - last < kSpeedRepeatGapMs) {
                wchar_t b[128];
                swprintf(b, 128, L"Please wait %llu s before testing %ls again",
                         (unsigned long long)((kSpeedRepeatGapMs - (tick - last) + 999) / 1000), kSpeedSources[srcIdx].name);
                blocked = b;
            }
        }
        if (!blocked.empty()) {
            {
                std::lock_guard<std::mutex> lock(g_speedMx);
                g_speedNote = blocked;
                g_speedNoteRateSrc = blockedRateSrc;
            }
            g_speedRunning.store(false);
            SpeedPostChanged();
            return false;
        }
    }
    // Plain "Test all" keeps the stored results: testers with a fresh result are skipped, failed
    // or rate-limited runs leave earlier results in place, and only a completed run replaces a
    // tester's figure. Ctrl+click (forceAll) starts from a clean slate instead: every previously
    // stored tester result, latency result and saved headline is dropped before the first tester runs.
    if (kind == SPEED_JOB_ALL && forceAll) SpeedClearAllResults();
    WidgetClearTestResultFlash();  // a new job replaces any result flash still on screen
    g_speedJobKind.store(kind);
    g_speedCancel.store(false);
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        g_speedNote.clear();
        g_speedNoteRateSrc = -1;
    }
    g_speedPhaseBytes.store(0);
    g_speedPhaseStart.store(GetTickCount64());
    g_speedPhase.store(SPEED_LATENCY);
    g_speedSweep.store(kind == SPEED_JOB_ALL);
    g_regionSweep.store(kind == SPEED_JOB_LATENCY);
    g_speedSweepPos.store(0);
    g_speedActiveSrc.store(kind == SPEED_JOB_SINGLE ? srcIdx : (kind == SPEED_JOB_ALL ? 0 : -1));
    g_latencyDone.store(0);
    std::thread([kind, srcIdx]() { SpeedJobThread(kind, srcIdx); }).detach();
    return true;
}

static void CancelSpeedTest() {
    if (g_speedRunning.load()) g_speedCancel.store(true);
}

