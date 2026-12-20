// Test harness for tray-network-meter.wh.cpp (multi-tester speed engine, storage formats,
// Speed-tab layout / hit-testing, live opacity, UI prefs round-trip).
#define WH_MOD_ID L"tray-network-meter"
#define WH_MOD_VERSION L"1.0"
#include "windhawk_api.h"
#define TNM_TEST_HOOKS 1
#include "tray-network-meter.wh.cpp"
#include <cstdio>

// Friend of AppResolver (declared in src\12_etw_consumer.inc under TNM_TEST_HOOKS).
struct AppResolverTestAccess {
    static ULONGLONG SockAt(const AppResolver& r) { return r.m_socketsAt; }
    static ULONGLONG SvcAt(const AppResolver& r) { return r.m_svcAt; }
    static ULONGLONG ProcsAt(const AppResolver& r) { return r.m_procsAt; }
    static void SetSockAt(AppResolver& r, ULONGLONG v) { r.m_socketsAt = v; }
    static void SetSvcAt(AppResolver& r, ULONGLONG v) { r.m_svcAt = v; }
    static void SetProcsAt(AppResolver& r, ULONGLONG v) { r.m_procsAt = v; }
    static void SetProcName(AppResolver& r, DWORD pid, const std::wstring& n) { r.m_procNames[pid] = n; }
    static void SeedPidCache(AppResolver& r, DWORD pid, const ProcCacheEntry& e) { r.m_pidCache[pid] = e; }
    static bool PidCachePath(const AppResolver& r, DWORD pid, std::wstring& out) {
        auto it = r.m_pidCache.find(pid);
        if (it == r.m_pidCache.end()) return false;
        out = it->second.exePath;
        return true;
    }
};

static int g_pass = 0, g_fail = 0;
static void Check(bool ok, const char* name) {
    if (ok) g_pass++;
    else { g_fail++; printf("FAIL: %s\n", name); }
}
#define CHECK(cond) Check((cond), #cond)
#define CHECKW(cond, what) do { bool _ok = (cond); if (!_ok) printf("  -> %ls\n", std::wstring(what).c_str()); Check(_ok, #cond); } while (0)

static void ResetSpeedState() {
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        g_testerResults.clear();
        g_latencyResults.clear();
        g_speedLast = SpeedResult{};
        g_speedLive = SpeedResult{};
        g_speedLiveActive = false;
        g_speedNote.clear();
        g_speedNoteRateSrc = -1;
        g_speedHistory.clear();
    }
    for (int i = 0; i < kSpeedSourceCount; i++) {
        g_testerCooldown[i].store(0);
        g_testerLastRunTick[i].store(0);
    }
    g_speedSubView = 0;
    g_anim.scrollSpeed = 0.0f; g_anim.targetScrollSpeed = 0.0f;
    g_anim.scrollPing = 0.0f; g_anim.targetScrollPing = 0.0f;
    g_anim.speedSubPos = 0.0f;
}
static void ClearStubStorage() {
    std::lock_guard<std::mutex> l(whstub::Mx());
    whstub::Strs().clear();
    whstub::Ints().clear();
}
static int CountChar(const std::wstring& s, wchar_t c) { int n = 0; for (wchar_t x : s) if (x == c) n++; return n; }

static void TestTables() {
    CHECK(kSpeedSourceCount == 10);
    CHECK(kLatencyEndpointCount == 26);
    int uploaders = 0, totalBudgetMB = 0;
    for (int i = 0; i < kSpeedSourceCount; i++) {
        const SpeedSource& s = kSpeedSources[i];
        CHECK(s.id && s.id[0] && s.name && s.name[0] && s.region && s.region[0] && s.host && s.host[0] && s.path);
        CHECK(SpeedSourceIndexById(s.id) == i);
        for (int j = i + 1; j < kSpeedSourceCount; j++) CHECK(_wcsicmp(s.id, kSpeedSources[j].id) != 0);
        CHECK(s.kind == SPEED_SRC_CLOUDFLARE || s.kind == SPEED_SRC_LIBRESPEED || s.kind == SPEED_SRC_FILE);
        if (s.kind == SPEED_SRC_CLOUDFLARE) CHECK(s.path[0] == 0 && s.canUpload);
        if (s.kind == SPEED_SRC_LIBRESPEED) CHECK(wcslen(s.path) > 1 && s.path[wcslen(s.path) - 1] == L'/' && s.canUpload);
        if (s.kind == SPEED_SRC_FILE) CHECK(s.path[0] == L'/' && !s.canUpload);
        if (s.canUpload) uploaders++;
        totalBudgetMB += (kSpeedDownCapBytes + (s.canUpload ? kSpeedUpCapBytes : 0)) / 1000000;
    }
    CHECK(uploaders == 5);
    CHECK(totalBudgetMB == 4000);                     // mainstream-style sweep: 10 x 300 MB + 5 x 200 MB
    CHECK(kSpeedDownRequestBytes == 100000000);
    CHECK(kSpeedDownCapBytes == 300000000 && kSpeedUpCapBytes == 200000000);
    CHECK(kSpeedUpPayloadBytes == 8 * 1024 * 1024);
    CHECK(kSpeedUpPayloadBytes % (64 * 1024) == 0 && kSpeedUpPayloadBytes >= 64 * 1024);   // upload pattern is a whole number of chunks
    CHECK(kSpeedDownRequestBytes < kSpeedDownCapBytes);
    // Warm-up is discarded, then a 10 s measured window: every phase is at most ~13 s.
    CHECK(kSpeedWarmupMs == 3000 && kSpeedMeasureMs == 10000);
    CHECK(kSpeedMeasureMs >= 6000 && kSpeedWarmupMs >= 1000);
    CHECK(kSpeedLatencyProbes == 5 && kRegionProbeCount == 3 && kLatencySweepThreads == 8);
    CHECK(kSpeedRepeatGapMs == 15000);
    for (int i = 0; i < kLatencyEndpointCount; i++) {
        const LatencyEndpoint& e = kLatencyEndpoints[i];
        CHECK(e.id && e.id[0] && e.name && e.name[0] && e.host && e.host[0] && e.path && e.path[0]);
        CHECK(wcsncmp(e.host, L"s3.", 3) == 0 && wcsstr(e.host, L"amazonaws.com") != nullptr);
        CHECK(LatencyEndpointIndexById(e.id) == i);
        for (int j = i + 1; j < kLatencyEndpointCount; j++) CHECK(_wcsicmp(e.id, kLatencyEndpoints[j].id) != 0);
    }
    CHECK(SpeedSourceIndexById(L"cloudflare") == 0);
    CHECK(SpeedSourceIndexById(L"HETZNER-SIN") == 8);
    CHECK(SpeedSourceIndexById(L"vultr-jp") == 9);
    CHECK(SpeedSourceIndexById(L"ovh") == -1);
    CHECK(SpeedSourceIndexById(L"nope") == -1);
    CHECK(SpeedSourceIndexById(L"") == -1);
    CHECK(LatencyEndpointIndexById(L"ap-south-1") == 1);     // Mumbai
    CHECK(LatencyEndpointIndexById(L"ap-southeast-1") == 0); // Singapore
    CHECK(LatencyEndpointIndexById(L"sa-east-1") == 25);     // Sao Paulo
    CHECK(LatencyEndpointIndexById(L"us-east-1") == 8);
    CHECK(LatencyEndpointIndexById(L"xx-nowhere-1") == -1);
    CHECK(LatencyEndpointIndexById(L"") == -1);
    // Request paths per tester kind
    CHECK(SpeedLatencyPath(kSpeedSources[0]) == L"/__down?bytes=0");
    CHECK(SpeedDownloadPath(kSpeedSources[0]) == L"/__down?bytes=100000000");
    CHECK(SpeedUploadPath(kSpeedSources[0]) == L"/__up");
    CHECK(SpeedLatencyPath(kSpeedSources[1]) == L"/backend/empty.php");
    CHECK(SpeedDownloadPath(kSpeedSources[1]) == L"/backend/garbage.php?ckSize=100");
    CHECK(SpeedUploadPath(kSpeedSources[4]) == L"/backend/empty.php");
    CHECK(SpeedLatencyPath(kSpeedSources[5]) == L"/100MB.bin");
    CHECK(SpeedDownloadPath(kSpeedSources[9]) == L"/vultr.com.100MB.bin");
    CHECK(kSpeedSources[9].kind == SPEED_SRC_FILE && !kSpeedSources[9].canUpload && wcscmp(kSpeedSources[9].host, L"hnd-jp-ping.vultr.com") == 0);
}

static void TestFormats() {
    SpeedResult r;
    r.valid = true; r.whenUnix = 1766100000ULL;
    r.downMbps = 123.4567; r.upMbps = 8.25; r.latencyMs = 12.345; r.jitterMs = 2.5;
    r.downMB = 6.0; r.upMB = 2.0; r.seconds = 5.5; r.connections = 4; r.canceled = false; r.id = L"hetzner-sin";
    r.loadedMs = 47.5;
    std::wstring s = SerializeSpeedResult(r);
    CHECK(s.rfind(L"2;", 0) == 0);
    CHECK(s.find(L";hetzner-sin;") != std::wstring::npos);
    SpeedResult p;
    CHECK(ParseSpeedResult(s, p));
    CHECK(p.valid && !p.canceled && p.whenUnix == 1766100000ULL && p.connections == 4 && p.id == L"hetzner-sin");
    CHECK(fabs(p.loadedMs - 47.5) < 0.01);
    CHECK(fabs(p.downMbps - 123.4567) < 0.001 && fabs(p.upMbps - 8.25) < 0.001 && fabs(p.latencyMs - 12.345) < 0.01);
    CHECK(fabs(p.jitterMs - 2.5) < 0.01 && fabs(p.downMB - 6.0) < 0.001 && fabs(p.upMB - 2.0) < 0.001 && fabs(p.seconds - 5.5) < 0.01);
    // v1.3.0 loaded-latency round-trip and older v2 values without the field
    {
        SpeedResult r0 = r; r0.loadedMs = 0.0;
        SpeedResult q;
        CHECK(ParseSpeedResult(SerializeSpeedResult(r0), q) && q.loadedMs == 0.0 && q.id == L"hetzner-sin");
        CHECK(ParseSpeedResult(L"2;50.0000;10.0000;20.00;2.00;5.000;1.000;3.00;1766000000;4;0;hetzner-sin", q) && q.loadedMs == 0.0 && q.id == L"hetzner-sin");
    }
    // canceled flag + clamping of connections
    r.canceled = true; r.connections = 99;
    CHECK(ParseSpeedResult(SerializeSpeedResult(r), p) && p.canceled && p.connections == 8);
    // id sanitising: only [A-Za-z0-9-], capped at 32 chars
    CHECK(SpeedCleanId(L"Cloud flare!! 123") == L"Cloudflare123");
    CHECK(SpeedCleanId(std::wstring(40, L'a')).size() == 32);
    CHECK(SpeedCleanId(L"") == L"");
    r.id = L"ovh;evil\nline"; std::wstring dirty = SerializeSpeedResult(r);
    CHECK(ParseSpeedResult(dirty, p) && p.id == L"ovhevilline");
    // version 1 (older builds) still parses and has no tester id
    SpeedResult v1;
    CHECK(ParseSpeedResult(L"1;33.3000;4.1000;20.00;2.50;5.000;1.000;3.00;1766000000;2;0", v1));
    CHECK(v1.valid && v1.id.empty() && v1.whenUnix == 1766000000ULL && v1.connections == 2 && fabs(v1.downMbps - 33.3) < 1e-6 && fabs(v1.upMbps - 4.1) < 1e-6);
    // rejects
    SpeedResult bad;
    CHECK(!ParseSpeedResult(L"", bad));
    CHECK(!ParseSpeedResult(L"abc", bad));
    CHECK(!ParseSpeedResult(L"1;1;2;3", bad));
    CHECK(!ParseSpeedResult(L"3;1;2;3;4;5;6;7;1766000000;2;0", bad));
    CHECK(!ParseSpeedResult(L"2;1;2;3;4;5;6;7;0;2;0;ovh", bad));
    CHECK(!ParseSpeedResult(L"0;1;2;3;4;5;6;7;1766000000;2;0", bad));

    // tester table lines
    std::vector<SpeedResult> tv(10);
    for (int i = 0; i < 10; i++) {
        tv[(size_t)i].id = kSpeedSources[i].id;
        if (i == 3 || i == 6) {
            tv[(size_t)i].valid = true; tv[(size_t)i].whenUnix = 1766100000ULL + (uint64_t)i;
            tv[(size_t)i].downMbps = 50.0 + i; tv[(size_t)i].upMbps = 10.0 + i; tv[(size_t)i].latencyMs = 20.0 + i; tv[(size_t)i].jitterMs = 1.0 + i;
            tv[(size_t)i].downMB = 6.0; tv[(size_t)i].upMB = i == 6 ? 0.0 : 2.0; tv[(size_t)i].seconds = 4.0; tv[(size_t)i].connections = 4;
        }
    }
    std::wstring ts = SerializeTesterResults(tv);
    CHECK(CountChar(ts, L'\n') == 2);
    SpeedResult tl;
    CHECK(ParseTesterResultLine(L"clouvider;50.0000;10.0000;23.00;4.00;6.000;2.000;4.00;1766100003;4;0", tl));
    CHECK(tl.valid && tl.id == L"clouvider" && fabs(tl.downMbps - 50.0) < 1e-6 && tl.whenUnix == 1766100003ULL);
    CHECK(!ParseTesterResultLine(L"clouvider;50;10;23;4;6;2;4;0;4;0", tl));        // when = 0
    CHECK(!ParseTesterResultLine(L"clouvider;50;10", tl));
    CHECK(!ParseTesterResultLine(L";50;10;23;4;6;2;4;1766100003;4;0", tl));       // empty id
    CHECK(!ParseTesterResultLine(L"", tl));

    // latency table lines
    LatencyResult lr;
    std::wstring ls = SerializeLatencyResults({LatencyResult{true, L"ap-south-1", 45.5, 3.25, 1766100400ULL}, LatencyResult{}});
    CHECK(CountChar(ls, L'\n') == 1 && ls.find(L"ap-south-1;45.500;3.250;1766100400") == 0);
    CHECK(ParseLatencyResultLine(L"ap-south-1;45.500;3.250;1766100400", lr));
    CHECK(lr.valid && lr.id == L"ap-south-1" && fabs(lr.ms - 45.5) < 1e-6 && fabs(lr.jitterMs - 3.25) < 1e-6 && lr.whenUnix == 1766100400ULL);
    CHECK(!ParseLatencyResultLine(L"ap-south-1;45.500;3.250;0", lr));
    CHECK(!ParseLatencyResultLine(L"ap-south-1;45.5", lr));
    CHECK(!ParseLatencyResultLine(L"", lr));

    // number formatting and time text
    CHECK(FormatMbps(123.45) == L"123");
    CHECK(FormatMbps(45.67) == L"45.7");
    CHECK(FormatMbps(5.678) == L"5.68");
    CHECK(FormatMbps(-5.0) == L"0.00");
    CHECK(FormatMs(123.4) == L"123");
    CHECK(FormatMs(12.34) == L"12.3");
    std::wstring tt = SpeedLocalTimeText(1766100000ULL);
    CHECK(!tt.empty() && tt.find(L':') != std::wstring::npos);
    CHECK(fabs(SpeedMbpsFrom(1000000, 1000.0) - 8.0) < 1e-9);
    CHECK(SpeedMbpsFrom(0, 100.0) == 0.0 && SpeedMbpsFrom(5000000, 0.0) == 0.0);
    double mean = 0, jit = 0;
    SpeedLatencyStats({10.0, 20.0, 30.0}, mean, jit);
    CHECK(fabs(mean - 20.0) < 1e-9 && fabs(jit - 10.0) < 1e-9);
    SpeedLatencyStats({15.0}, mean, jit);
    CHECK(fabs(mean - 15.0) < 1e-9 && jit == 0.0);
    SpeedLatencyStats({}, mean, jit);
    CHECK(mean == 0.0 && jit == 0.0);
}

static void TestStoreAndHeadline() {
    ResetSpeedState();
    ClearStubStorage();
    g_speedSelectedSrc = 0;
    // nothing stored yet
    SpeedHeadline h = SpeedGetHeadline();
    CHECK(!h.result.valid && h.srcIdx == -1 && h.testerCount == 0);

    auto mk = [](int idx, double down, double up, double lat, double dmb, double umb) {
        SpeedResult r;
        r.valid = true; r.id = kSpeedSources[idx].id; r.whenUnix = 1766100000ULL + (uint64_t)idx;
        r.downMbps = down; r.upMbps = up; r.latencyMs = lat; r.jitterMs = 1.5; r.downMB = dmb; r.upMB = umb; r.seconds = 5.0; r.connections = 4;
        return r;
    };
    // failed / canceled stores are ignored
    SpeedResult canc = mk(3, 999, 50, 5, 6, 2); canc.canceled = true;
    SpeedStoreTesterResult(3, canc, true);
    SpeedStoreTesterResult(3, mk(3, 999, 50, 5, 6, 2), false);
    SpeedStoreTesterResult(-1, mk(3, 999, 50, 5, 6, 2), true);
    SpeedStoreTesterResult(kSpeedSourceCount, mk(3, 999, 50, 5, 6, 2), true);
    CHECK(!SpeedGetHeadline().result.valid);
    CHECK(ReadStoredValue(L"UI.SpeedTesters").empty());
    CHECK(ReadStoredValue(L"UI.SpeedLast").empty());

    SpeedStoreTesterResult(1, mk(1, 50.0, 10.0, 40.0, 6.0, 2.0), true);
    SpeedStoreTesterResult(3, mk(3, 120.0, 12.0, 30.0, 6.0, 2.0), true);
    SpeedStoreTesterResult(5, mk(5, 90.0, 0.0, 20.0, 6.0, 0.0), true);
    std::vector<SpeedResult> testers = SpeedGetTesters();
    CHECK(testers.size() == 10);
    CHECK(testers[3].valid && fabs(testers[3].downMbps - 120.0) < 1e-9);
    CHECK(testers[5].valid && testers[5].upMB == 0.0);
    CHECK(!testers[0].valid && !testers[9].valid);
    h = SpeedGetHeadline();
    CHECK(h.result.valid && h.srcIdx == 3 && h.testerCount == 3 && fabs(h.result.downMbps - 120.0) < 1e-9 && h.result.id == L"clouvider");
    std::wstring stored = ReadStoredValue(L"UI.SpeedTesters");
    CHECK(CountChar(stored, L'\n') == 3);
    CHECK(stored.find(L"clouvider;120.0000;") != std::wstring::npos);
    std::wstring last = ReadStoredValue(L"UI.SpeedLast");
    CHECK(last.rfind(L"2;", 0) == 0 && last.find(L";hetzner-nbg;") != std::wstring::npos);
    SpeedResult parsedLast;
    CHECK(ParseSpeedResult(last, parsedLast) && parsedLast.id == L"hetzner-nbg" && fabs(parsedLast.downMbps - 90.0) < 1e-6);

    // A later failed run on the best tester leaves its stored result untouched.
    SpeedStoreTesterResult(3, canc, true);
    testers = SpeedGetTesters();
    CHECK(fabs(testers[3].downMbps - 120.0) < 1e-9);
    CHECK(fabs(SpeedGetHeadline().result.downMbps - 120.0) < 1e-9);
    // A latency-only result (no bytes downloaded) is not a headline candidate.
    SpeedStoreTesterResult(2, mk(2, 0.0, 0.0, 15.0, 0.0, 0.0), true);
    h = SpeedGetHeadline();
    CHECK(h.srcIdx == 3 && h.testerCount == 3 && fabs(h.result.downMbps - 120.0) < 1e-9);
    CHECK(SpeedGetTesters()[2].valid);

    // Legacy fallback: only UI.SpeedLast (no tester rows) -> headline uses it, no tester named.
    ResetSpeedState();
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        g_speedLast.valid = true; g_speedLast.downMbps = 33.0; g_speedLast.downMB = 5.0; g_speedLast.upMbps = 4.0; g_speedLast.upMB = 1.0;
        g_speedLast.latencyMs = 20.0; g_speedLast.jitterMs = 1.0; g_speedLast.whenUnix = 1766000000ULL;
    }
    h = SpeedGetHeadline();
    CHECK(h.result.valid && h.srcIdx == -1 && h.testerCount == 0 && fabs(h.result.downMbps - 33.0) < 1e-9);

    // Live state accessor.
    SpeedResult live;
    CHECK(!SpeedGetLive(live));
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        g_speedLiveActive = true; g_speedLive.id = L"ovh"; g_speedLive.downMbps = 12.0;
    }
    CHECK(SpeedGetLive(live) && live.id == L"ovh" && fabs(live.downMbps - 12.0) < 1e-9);
    CHECK(SpeedGetNote().empty());
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        g_speedNote = L"note text";
    }
    CHECK(SpeedGetNote() == L"note text");

    // Selected-source clamping.
    int savedSel = g_speedSelectedSrc;
    g_speedSelectedSrc = 99; CHECK(SpeedGetSelectedSrc() == kSpeedSourceCount - 1);
    g_speedSelectedSrc = -5; CHECK(SpeedGetSelectedSrc() == 0);
    g_speedSelectedSrc = 6;  CHECK(SpeedGetSelectedSrc() == 6);
    g_speedSelectedSrc = savedSel;
}

static void TestLoadSaved() {
    ClearStubStorage();
    ResetSpeedState();
    g_speedSelectedSrc = 0;
    Wh_SetStringValue(L"UI.SpeedLast", L"2;55.5000;9.2500;11.40;1.80;6.000;2.000;4.90;1766100000;4;0;cloudflare");
    Wh_SetStringValue(L"UI.SpeedTesters",
        L"clouvider;120.0000;10.0000;30.00;2.00;6.000;2.000;5.00;1766100100;4;0\n"
        L"vultr-jp;80.0000;0.0000;90.00;5.00;6.000;0.000;6.00;1766100200;2;0\n"
        L"ovh;70.0000;0.0000;90.00;5.00;6.000;0.000;6.00;1766100250;2;0\n"
        L"bogus;1;1;1;1;1;1;1;1766100300;4;0\n"
        L"garbage line\n"
        L"cloudflare;12.5;3.5;9.0;0.5;6.0;2.0;4.0;0;4;0\n");
    Wh_SetStringValue(L"UI.Latency",
        L"ap-south-1;45.500;3.250;1766100400\n"
        L"ap-southeast-1;80.000;1.000;1766100500\n"
        L"nope;1;1;1766100600\n"
        L"us-east-1;x;y;z\n");
    Wh_SetStringValue(L"UI.SpeedSource", L"hetzner-hel");
    SpeedLoadSaved();
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        CHECK(g_speedLast.valid && g_speedLast.id == L"cloudflare" && fabs(g_speedLast.downMbps - 55.5) < 1e-6);
        CHECK(g_testerResults.size() == 10 && g_latencyResults.size() == 26);
        CHECK(g_testerResults[3].valid && fabs(g_testerResults[3].downMbps - 120.0) < 1e-6 && g_testerResults[3].id == L"clouvider");
        CHECK(g_testerResults[9].valid && g_testerResults[9].upMB == 0.0 && g_testerResults[9].connections == 2);
        CHECK(!g_testerResults[0].valid);   // line with when=0 was rejected
        CHECK(g_latencyResults[1].valid && fabs(g_latencyResults[1].ms - 45.5) < 1e-6 && g_latencyResults[1].id == L"ap-south-1");
        CHECK(g_latencyResults[0].valid && fabs(g_latencyResults[0].ms - 80.0) < 1e-6);
        CHECK(!g_latencyResults[8].valid);
    }
    CHECK(g_speedSelectedSrc == 6);   // hetzner-hel
    CHECK(SpeedGetSelectedSrc() == 6);
    CHECK(SpeedGetTesters().size() == 10 && SpeedGetLatency().size() == 26);
    CHECK(SpeedGetHeadline().srcIdx == 3 && fabs(SpeedGetHeadline().result.downMbps - 120.0) < 1e-6);

    // Stored values longer than one buffer step come back in full (the engine returns
    // an empty string for a buffer that is too small, so the reader must grow).
    {
        std::wstring big(1100, L'x'); big[1099] = L'y';
        Wh_SetStringValue(L"UI.LongProbe", big.c_str());
        std::wstring back = ReadStoredValue(L"UI.LongProbe");
        CHECK(back.size() == 1100 && back[1099] == L'y' && back[0] == L'x');
        std::wstring mid(300, L'z');
        Wh_SetStringValue(L"UI.MidProbe", mid.c_str());
        CHECK(ReadStoredValue(L"UI.MidProbe") == mid);
        Wh_SetStringValue(L"UI.EmptyProbe", L"");
        CHECK(ReadStoredValue(L"UI.EmptyProbe").empty());
        CHECK(ReadStoredValue(L"UI.MissingProbe").empty());
        Wh_SetStringValue(L"UI.LongProbe", L""); Wh_SetStringValue(L"UI.MidProbe", L"");
    }
    std::wstring storedTesters = ReadStoredValue(L"UI.SpeedTesters");
    CHECK(storedTesters.size() > 255 && CountChar(storedTesters, L'\n') == 6);

    // Unknown saved tester id keeps the current selection.
    ResetSpeedState();
    g_speedSelectedSrc = 4;
    Wh_SetStringValue(L"UI.SpeedSource", L"weird");
    Wh_SetStringValue(L"UI.SpeedTesters", L"");
    Wh_SetStringValue(L"UI.Latency", L"");
    SpeedLoadSaved();
    CHECK(g_speedSelectedSrc == 4);

    // Legacy v1 UI.SpeedLast loads into g_speedLast and feeds the headline.
    ResetSpeedState();
    Wh_SetStringValue(L"UI.SpeedLast", L"1;33.3000;4.1000;20.00;2.50;5.000;1.000;3.00;1766000000;2;0");
    SpeedLoadSaved();
    {
        std::lock_guard<std::mutex> lock(g_speedMx);
        CHECK(g_speedLast.valid && g_speedLast.id.empty() && fabs(g_speedLast.downMbps - 33.3) < 1e-6 && g_speedLast.connections == 2);
        for (const SpeedResult& r : g_testerResults) CHECK(!r.valid);
        for (const LatencyResult& r : g_latencyResults) CHECK(!r.valid);
    }
    SpeedHeadline h = SpeedGetHeadline();
    CHECK(h.result.valid && h.srcIdx == -1 && fabs(h.result.downMbps - 33.3) < 1e-6);
    g_speedSelectedSrc = 0;
}

// Layout + hit-test checks for one popup size / scale.
static void TestSpeedLayout(REAL W, REAL H, REAL s, const char* tag) {
    char buf[160];
    g_tab = PopupTab::Speed;
    g_showSettings = false;
    g_speedSubView = 0;
    g_speedRunning.store(false);
    PopupLayout L = BuildPopupLayoutFor(W, H, s, (int)PopupTab::Speed);
    snprintf(buf, sizeof(buf), "%s contentOk", tag); CHECK(L.contentOk);
    snprintf(buf, sizeof(buf), "%s W=%g H=%g s=%g ok=%d card=(%g,%g,%g,%g) view=(%g,%g,%g,%g) contentH=%g", tag, (double)W, (double)H, (double)s, (int)L.contentOk,
             (double)L.speedCard.X, (double)L.speedCard.Y, (double)L.speedCard.Width, (double)L.speedCard.Height,
             (double)L.speedView.X, (double)L.speedView.Y, (double)L.speedView.Width, (double)L.speedView.Height, (double)L.speedContentH);
    if (!L.contentOk) return;
    printf("  %s\n", buf);

    auto insideWin = [&](const RectF& r) { return r.X >= -0.01f && r.Y >= -0.01f && r.GetRight() <= W + 0.01f && r.GetBottom() <= H + 0.01f; };
    auto hasArea = [&](const RectF& r) { return r.Width > 1.0f && r.Height > 1.0f; };
    auto overlap = [&](const RectF& a, const RectF& b) {
        return a.X < b.GetRight() - 0.01f && b.X < a.GetRight() - 0.01f && a.Y < b.GetBottom() - 0.01f && b.Y < a.GetBottom() - 0.01f;
    };

    for (int i = 0; i < 3; i++) {
        snprintf(buf, sizeof(buf), "%s stat[%d] inside/area", tag, i);
        Check(insideWin(L.speedStats[i]) && hasArea(L.speedStats[i]) && L.speedStats[i].Y >= L.contentY - 0.01f, buf);
        for (int j = i + 1; j < 3; j++) { snprintf(buf, sizeof(buf), "%s stat[%d] vs stat[%d]", tag, i, j); Check(!overlap(L.speedStats[i], L.speedStats[j]), buf); }
    }
    // Speed testers sub-tab: Run test, Test all, the connections selector and the card carry
    // geometry; the Ping all button is hidden in this sub-tab.
    snprintf(buf, sizeof(buf), "%s speed view hides Ping all", tag);
    Check(L.speedPingBtn.Width <= 0.0f && L.speedPingBtn.Height <= 0.0f, buf);
    const RectF ctrls[4] = {L.speedRunBtn, L.speedAllBtn, L.speedConnOuter, L.speedCard};
    const char* cnames[4] = {"run", "all", "conn", "card"};
    for (int i = 0; i < 4; i++) {
        snprintf(buf, sizeof(buf), "%s %s inside/area", tag, cnames[i]);
        Check(insideWin(ctrls[i]) && hasArea(ctrls[i]), buf);
        snprintf(buf, sizeof(buf), "%s %s below stats", tag, cnames[i]);
        Check(ctrls[i].Y >= L.speedStats[0].GetBottom() - 0.01f, buf);
        for (int j = i + 1; j < 4; j++) { snprintf(buf, sizeof(buf), "%s %s vs %s", tag, cnames[i], cnames[j]); Check(!overlap(ctrls[i], ctrls[j]), buf); }
    }
    snprintf(buf, sizeof(buf), "%s card bottom within content", tag);
    Check(L.speedCard.GetBottom() <= L.contentBottom + 0.5f, buf);
    snprintf(buf, sizeof(buf), "%s view inside card", tag);
    Check(L.speedView.X >= L.speedCard.X && L.speedView.Y >= L.speedCard.Y && L.speedView.GetRight() <= L.speedCard.GetRight() &&
          L.speedView.GetBottom() <= L.speedCard.GetBottom() && hasArea(L.speedView), buf);
    snprintf(buf, sizeof(buf), "%s view tall enough for two rows", tag);
    Check(L.speedView.Height >= 2 * L.speedTesterRowH, buf);
    // Speed view (default): fixed header + all tester rows. The ping list lives in its own sub-view.
    g_speedSubView = 0;
    g_anim.scrollSpeed = 0.0f;
    g_anim.scrollPing = 0.0f;
    snprintf(buf, sizeof(buf), "%s content height matches tester rows", tag);
    const REAL expectH = L.speedHeaderH + kSpeedSourceCount * L.speedTesterRowH + 4 * s;
    Check(fabsf(L.speedContentH - expectH) < 0.01f, buf);
    // The tester list fits the card at normal window sizes and scrolls when it does not, but it
    // always holds every tester row below the fixed header.
    snprintf(buf, sizeof(buf), "%s content at least header + 2 rows", tag);
    Check(L.speedContentH > L.speedHeaderH + 2 * L.speedTesterRowH, buf);
    snprintf(buf, sizeof(buf), "%s view never taller than content", tag);
    Check(L.speedContentH >= L.speedView.Height - 0.01f || L.speedContentH > L.speedHeaderH + 2 * L.speedTesterRowH, buf);
    snprintf(buf, sizeof(buf), "%s child positions within window", tag);
    Check(L.speedCard.X >= 0 && L.speedCard.GetRight() <= W, buf);

    // Sub-view switch sits at the top-left of the card view, fully inside it.
    snprintf(buf, sizeof(buf), "%s switch inside view top", tag);
    Check(L.speedSubOuter.X >= L.speedView.X - 0.01f && L.speedSubOuter.Y >= L.speedView.Y - 0.01f &&
          L.speedSubOuter.GetRight() <= L.speedView.GetRight() + 0.01f && L.speedSubOuter.GetBottom() <= L.speedView.Y + L.speedHeaderH + 0.01f, buf);
    snprintf(buf, sizeof(buf), "%s switch segments area", tag);
    Check(hasArea(L.speedSub0) && hasArea(L.speedSub1) && !overlap(L.speedSub0, L.speedSub1) &&
          L.speedSub0.X >= L.speedSubOuter.X && L.speedSub1.GetRight() <= L.speedSubOuter.GetRight() + 0.01f, buf);

    // Hit-testing on the Speed tab (g_tab is Speed).
    g_anim.scrollSpeed = 0.0f;
    auto center = [](const RectF& r) { POINT p; p.x = (LONG)lround(r.X + r.Width / 2.0f); p.y = (LONG)lround(r.Y + r.Height / 2.0f); return p; };
    snprintf(buf, sizeof(buf), "%s hit run", tag); Check(PopupHitTest(L, center(L.speedRunBtn)) == HIT_SPEED_RUN, buf);
    snprintf(buf, sizeof(buf), "%s hit all", tag); Check(PopupHitTest(L, center(L.speedAllBtn)) == HIT_SPEED_ALL, buf);
    snprintf(buf, sizeof(buf), "%s hit connL", tag); Check(PopupHitTest(L, center(L.speedConnL)) == HIT_SPEED_CONN_L, buf);
    snprintf(buf, sizeof(buf), "%s hit connR", tag); Check(PopupHitTest(L, center(L.speedConnR)) == HIT_SPEED_CONN_R, buf);
    const POINT testAllPt = center(L.speedAllBtn);
    snprintf(buf, sizeof(buf), "%s hit tab4", tag); Check(PopupHitTest(L, center(L.tabs[4])) == HIT_TAB_4, buf);
    snprintf(buf, sizeof(buf), "%s hit tab3", tag); Check(PopupHitTest(L, center(L.tabs[3])) == HIT_TAB_3, buf);
    snprintf(buf, sizeof(buf), "%s hit tab0", tag); Check(PopupHitTest(L, center(L.tabs[0])) == HIT_TAB_0, buf);
    snprintf(buf, sizeof(buf), "%s hit sub0", tag); Check(PopupHitTest(L, center(L.speedSub0)) == HIT_SPEED_SUB_0, buf);
    snprintf(buf, sizeof(buf), "%s hit sub1", tag); Check(PopupHitTest(L, center(L.speedSub1)) == HIT_SPEED_SUB_1, buf);

    // Tester rows: every row whose centre is currently visible maps to the tester drawn there
    // (through the fastest-first display order).
    const std::vector<int> orderNow = SpeedSortedTesterOrder(SpeedGetTesters());
    Check((int)orderNow.size() == kSpeedSourceCount, "order covers all testers");
    int visibleRows = 0;
    for (int k = 0; k < (int)orderNow.size(); k++) {
        POINT p;
        p.x = (LONG)lround(L.speedView.X + 24 * s);
        p.y = (LONG)lround(L.speedView.Y + L.speedHeaderH + k * L.speedTesterRowH + L.speedTesterRowH / 2.0f);
        if (p.y >= (LONG)lround(L.speedView.Y) && p.y < (LONG)lround(L.speedView.GetBottom())) {
            visibleRows++;
            snprintf(buf, sizeof(buf), "%s hit display row %d -> tester %d", tag, k, orderNow[(size_t)k]);
            Check(PopupHitTest(L, p) == (HitId)(HIT_SPEED_ROW_0 + orderNow[(size_t)k]), buf);
        }
    }
    snprintf(buf, sizeof(buf), "%s at least 3 tester rows visible at once", tag); Check(visibleRows >= 3, buf);
    // Outside the view, the same x is not a tester row.
    POINT below; below.x = (LONG)lround(L.speedView.X + 24 * s); below.y = (LONG)lround(L.speedView.GetBottom() + 2);
    snprintf(buf, sizeof(buf), "%s below view not a row", tag);
    { HitId hb = PopupHitTest(L, below); Check(hb < HIT_SPEED_ROW_0 || hb >= HIT_SPEED_ROW_0 + kSpeedSourceCount, buf); }
    // Scrolled: the probe near the top of the view lands on a later display row, not row 0.
    const REAL maxScroll = std::max<REAL>(0.0f, L.speedContentH - L.speedView.Height);
    g_anim.scrollSpeed = maxScroll;
    {
        POINT p; p.x = (LONG)lround(L.speedView.X + 24 * s); p.y = (LONG)lround(L.speedView.Y + L.speedHeaderH + 2 * s);
        HitId hb = PopupHitTest(L, p);
        const REAL cy = (REAL)p.y - L.speedView.Y + maxScroll - L.speedHeaderH;
        const int pos = cy >= 0 ? (int)floorf(cy / L.speedTesterRowH) : -1;
        snprintf(buf, sizeof(buf), "%s scrolled to bottom: probe hits display row %d", tag, pos);
        Check(maxScroll < L.speedTesterRowH || (pos > 0 && pos < kSpeedSourceCount && hb == (HitId)(HIT_SPEED_ROW_0 + orderNow[(size_t)pos])), buf);
    }
    g_anim.scrollSpeed = 0.0f;
    // The column-label strip of the fixed header is not clickable.
    {
        POINT p; p.x = (LONG)lround(L.speedView.X + L.speedView.Width * 0.6f);
        p.y = (LONG)lround(L.speedView.Y + L.speedHeaderH - 3 * s);
        snprintf(buf, sizeof(buf), "%s header label strip not clickable", tag);
        Check(PopupHitTest(L, p) == HIT_NONE, buf);
    }

    // Ping sub-view: same card, its own content height and scroll offset; rows are display-only.
    g_speedSubView = 1;
    {
        PopupLayout P = BuildPopupLayoutFor(W, H, s, (int)PopupTab::Speed);
        snprintf(buf, sizeof(buf), "%s ping contentOk", tag); Check(P.contentOk, buf);
        if (P.contentOk) {
            // Ping testers sub-tab: only Ping all is offered; the test controls are hidden.
            snprintf(buf, sizeof(buf), "%s ping view shows Ping all only", tag);
            Check(hasArea(P.speedPingBtn) && insideWin(P.speedPingBtn) && P.speedPingBtn.Y >= P.speedStats[0].GetBottom() - 0.01f &&
                  !overlap(P.speedPingBtn, P.speedCard), buf);
            snprintf(buf, sizeof(buf), "%s ping view hides test controls", tag);
            Check(P.speedAllBtn.Width <= 0.0f && P.speedAllBtn.Height <= 0.0f &&
                  P.speedConnOuter.Width <= 0.0f && P.speedConnL.Width <= 0.0f && P.speedConnR.Width <= 0.0f &&
                  P.speedRunBtn.Width <= 0.0f && P.speedRunBtn.Height <= 0.0f, buf);
            snprintf(buf, sizeof(buf), "%s ping hit ping", tag);
            Check(PopupHitTest(P, center(P.speedPingBtn)) == HIT_SPEED_PING, buf);
            snprintf(buf, sizeof(buf), "%s ping: old Test all spot is empty", tag);
            Check(PopupHitTest(P, testAllPt) != HIT_SPEED_ALL && PopupHitTest(P, testAllPt) != HIT_SPEED_PING, buf);
            snprintf(buf, sizeof(buf), "%s speed: Ping all spot is not a ping button", tag);
            Check(PopupHitTest(L, center(P.speedPingBtn)) != HIT_SPEED_PING, buf);
            // While a job runs, Ping testers adds Cancel next to Ping all (so a run can always be stopped).
            g_speedRunning.store(true);
            PopupLayout R = BuildPopupLayoutFor(W, H, s, (int)PopupTab::Speed);
            g_speedRunning.store(false);
            snprintf(buf, sizeof(buf), "%s ping running keeps Cancel", tag);
            Check(R.contentOk && hasArea(R.speedPingBtn) && hasArea(R.speedRunBtn) && insideWin(R.speedRunBtn) &&
                  !overlap(R.speedPingBtn, R.speedRunBtn) && !overlap(R.speedRunBtn, R.speedCard), buf);
            snprintf(buf, sizeof(buf), "%s ping running still hides Test all and connections", tag);
            Check(R.speedAllBtn.Width <= 0.0f && R.speedAllBtn.Height <= 0.0f && R.speedConnOuter.Width <= 0.0f, buf);
            snprintf(buf, sizeof(buf), "%s ping running hit ping/cancel", tag);
            Check(PopupHitTest(R, center(R.speedPingBtn)) == HIT_SPEED_PING && PopupHitTest(R, center(R.speedRunBtn)) == HIT_SPEED_RUN, buf);
            snprintf(buf, sizeof(buf), "%s ping content height matches region rows", tag);
            Check(fabsf(P.speedContentH - (P.speedHeaderH + kLatencyEndpointCount * P.speedRegionRowH + 4 * s)) < 0.01f, buf);
            snprintf(buf, sizeof(buf), "%s ping content overflows view", tag);
            Check(P.speedContentH > P.speedView.Height, buf);
            snprintf(buf, sizeof(buf), "%s ping hit sub0", tag); Check(PopupHitTest(P, center(P.speedSub0)) == HIT_SPEED_SUB_0, buf);
            snprintf(buf, sizeof(buf), "%s ping hit sub1", tag); Check(PopupHitTest(P, center(P.speedSub1)) == HIT_SPEED_SUB_1, buf);
            POINT row; row.x = (LONG)lround(P.speedView.X + 24 * s);
            row.y = (LONG)lround(P.speedView.Y + P.speedHeaderH + P.speedRegionRowH / 2.0f);
            snprintf(buf, sizeof(buf), "%s ping rows are not tester rows", tag);
            Check(PopupHitTest(P, row) == HIT_NONE, buf);
            // Scrolling the ping list does not move the tester list's scroll offset.
            g_anim.scrollSpeed = 0.0f;
            g_anim.targetScrollPing = 0.0f; g_anim.scrollPing = 0.0f;
            const REAL pingMax = std::max<REAL>(0.0f, P.speedContentH - P.speedView.Height);
            Check(pingMax > 0.0f, "ping list scrollable");
        }
    }
    g_speedSubView = 0;
    g_anim.scrollPing = 0.0f; g_anim.targetScrollPing = 0.0f;
}

static bool WContains(const std::wstring& s, const wchar_t* sub) { return s.find(sub) != std::wstring::npos; }

static std::wstring WHttpDateFromUnix(uint64_t unixSecs) {
    static const wchar_t* kDays[7] = {L"Sun", L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat"};
    static const wchar_t* kMonths[12] = {L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"};
    ULARGE_INTEGER u; u.QuadPart = unixSecs * 10000000ULL + 116444736000000000ULL;
    FILETIME ft{u.LowPart, u.HighPart};
    SYSTEMTIME st{}; FileTimeToSystemTime(&ft, &st);
    wchar_t b[64];
    swprintf(b, 64, L"%ls, %02u %ls %04u %02u:%02u:%02u GMT", kDays[st.wDayOfWeek % 7], (unsigned)st.wDay, kMonths[(st.wMonth - 1) % 12],
             (unsigned)st.wYear, (unsigned)st.wHour, (unsigned)st.wMinute, (unsigned)st.wSecond);
    return b;
}

static void TestSpeedSortingAndRateLimit() {
    ResetSpeedState();

    // --- Display sorting: testers with a download result go fastest -> slowest; testers without
    // a result (invalid, or valid but no download bytes) follow in table order.
    {
        std::vector<SpeedResult> t((size_t)kSpeedSourceCount);
        auto set = [&](int i, bool valid, double downMbps, double downMB) {
            t[(size_t)i].id = kSpeedSources[i].id; t[(size_t)i].valid = valid; t[(size_t)i].downMbps = downMbps; t[(size_t)i].downMB = downMB;
        };
        for (int i = 0; i < kSpeedSourceCount; i++) set(i, false, 0.0, 0.0);
        set(0, true, 118.5, 60.0);
        set(2, true, 52.0, 40.0);
        set(5, true, 52.0, 40.0);    // tie with 2: stable, 2 stays first
        set(4, true, 9.0, 3.0);
        set(8, true, 250.0, 0.0);    // valid but no download bytes -> not ranked
        std::vector<int> order = SpeedSortedTesterOrder(t);
        CHECK(order.size() == (size_t)kSpeedSourceCount);
        CHECK(order.size() == 10 && order[0] == 0 && order[1] == 2 && order[2] == 5 && order[3] == 4);
        CHECK(order.size() == 10 && order[4] == 1 && order[5] == 3 && order[6] == 6 && order[7] == 7 && order[8] == 8 && order[9] == 9);
        std::vector<int> seen((size_t)kSpeedSourceCount, 0);
        for (int i : order) if (i >= 0 && i < kSpeedSourceCount) seen[(size_t)i]++;
        bool perm = true;
        for (int c : seen) if (c != 1) perm = false;
        CHECK(perm);
        // All-unmeasured table stays in table order.
        std::vector<SpeedResult> none((size_t)kSpeedSourceCount);
        std::vector<int> plain = SpeedSortedTesterOrder(none);
        bool identity = plain.size() == (size_t)kSpeedSourceCount;
        for (int i = 0; identity && i < kSpeedSourceCount; i++) if (plain[(size_t)i] != i) identity = false;
        CHECK(identity);
        // Empty / short vector must not crash and still lists every tester.
        std::vector<SpeedResult> empty;
        CHECK(SpeedSortedTesterOrder(empty).size() == (size_t)kSpeedSourceCount);
    }

    // --- Throughput from the measured window (warm-up discarded).
    {
        const uint64_t base = GetTickCount64();
        const uint64_t phaseStart = base - 10000, warmEnd = base - 5000, endTick = base - 1000;
        const double measured = SpeedPhaseMbps(15000000ULL, 10000000ULL, phaseStart, warmEnd, endTick);
        CHECK(fabs(measured - SpeedMbpsFrom(10000000ULL, 4000.0)) < 1e-9);   // only bytes after warm-up count
        CHECK(fabs(measured - 20.0) < 1e-6);
        // Cap reached during the warm-up: no measured bytes, fall back to the whole transfer.
        const double fallback = SpeedPhaseMbps(60000000ULL, 0ULL, phaseStart, warmEnd, endTick);
        CHECK(fabs(fallback - SpeedMbpsFrom(60000000ULL, 9000.0)) < 1e-9);
        // Measured bytes present but the phase ended inside the warm-up: also falls back.
        const double warmOnly = SpeedPhaseMbps(60000000ULL, 5000000ULL, phaseStart, warmEnd, warmEnd);
        CHECK(fabs(warmOnly - SpeedMbpsFrom(60000000ULL, 5000.0)) < 1e-9);
        CHECK(SpeedPhaseMbps(0, 0, phaseStart, warmEnd, endTick) == 0.0);
    }

    // --- Retry-After formatting.
    CHECK(SpeedFormatRetry(0) == L"1 sec");
    CHECK(SpeedFormatRetry(1) == L"1 sec");
    CHECK(SpeedFormatRetry(30) == L"30 sec");
    CHECK(SpeedFormatRetry(59) == L"59 sec");
    CHECK(SpeedFormatRetry(60) == L"1 min");
    CHECK(SpeedFormatRetry(61) == L"2 min");
    CHECK(SpeedFormatRetry(3599) == L"60 min");
    CHECK(SpeedFormatRetry(3600) == L"1 h 0 min");
    CHECK(SpeedFormatRetry(3661) == L"1 h 2 min");
    CHECK(SpeedFormatRetry(7380) == L"2 h 3 min");
    CHECK(SpeedFormatRetry(86400) == L"24 h 0 min");

    // --- HTTP-date parsing.
    {
        SYSTEMTIME st{}; st.wYear = 2026; st.wMonth = 12; st.wDay = 19; st.wHour = 2; st.wMinute = 30; st.wSecond = 0;
        FILETIME ft{}; SystemTimeToFileTime(&st, &ft);
        ULARGE_INTEGER u{}; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
        const uint64_t expect = (uint64_t)((u.QuadPart - 116444736000000000ULL) / 10000000ULL);
        CHECK(SpeedParseHttpDateUnix(L"Sat, 19 Dec 2026 02:30:00 GMT") == expect);
        CHECK(SpeedParseHttpDateUnix(L"Sat, 19 Dec 2026 02:30:00 GMT") != 0);
        CHECK(SpeedParseHttpDateUnix(L"") == 0);
        CHECK(SpeedParseHttpDateUnix(L"garbage") == 0);
        CHECK(SpeedParseHttpDateUnix(L"Sat, 19 Foo 2026 02:30:00 GMT") == 0);
        CHECK(SpeedParseHttpDateUnix(L"Sat, 19 Dec 2026 02:30 GMT") == 0);
        CHECK(SpeedParseHttpDateUnix(L"Sat, 19 Dec 2026 25:30:00 GMT") == 0);
    }

    // --- Retry-After header -> Unix deadline (seconds, HTTP-date, garbage, clamping).
    {
        const uint64_t now = 1790000000ULL;
        CHECK(SpeedRetryUntilFromHeader(L"", now) == now + 60);
        CHECK(SpeedRetryUntilFromHeader(L"   \t ", now) == now + 60);
        CHECK(SpeedRetryUntilFromHeader(L"120", now) == now + 120);
        CHECK(SpeedRetryUntilFromHeader(L" 45 ", now) == now + 45);
        CHECK(SpeedRetryUntilFromHeader(L"45\r\n", now) == now + 45);
        CHECK(SpeedRetryUntilFromHeader(L"0", now) == now + 30);             // clamped to at least 30 s
        CHECK(SpeedRetryUntilFromHeader(L"5", now) == now + 30);
        CHECK(SpeedRetryUntilFromHeader(L"999999", now) == now + 86400);     // clamped to at most 24 h
        CHECK(SpeedRetryUntilFromHeader(L"abc", now) == now + 60);           // garbled -> default
        CHECK(SpeedRetryUntilFromHeader(L"-30", now) == now + 60);
        CHECK(SpeedRetryUntilFromHeader(WHttpDateFromUnix(now + 600), now) == now + 600);
        CHECK(SpeedRetryUntilFromHeader(WHttpDateFromUnix(now - 300), now) == now + 30);   // past date
        CHECK(SpeedRetryUntilFromHeader(WHttpDateFromUnix(now + 48 * 3600), now) == now + 86400);
    }

    // --- Rate-limit note and live countdown via SpeedGetNote.
    {
        const uint64_t now = SpeedUnixNow();
        const std::wstring n1 = SpeedRateLimitedNote(0, now + 125);
        CHECK(WContains(n1, kSpeedSources[0].name));
        CHECK(WContains(n1, L"is rate limiting this connection"));
        CHECK(WContains(n1, L"try again in 3 min"));
        const std::wstring n2 = SpeedRateLimitedNote(3, now - 5);
        CHECK(WContains(n2, kSpeedSources[3].name) && WContains(n2, L"try again later") && !WContains(n2, L"try again in"));
        const std::wstring n3 = SpeedRateLimitedNote(-1, now + 600);
        CHECK(WContains(n3, L"Server is rate limiting") && WContains(n3, L"try again in 10 min"));
        const std::wstring n4 = SpeedRateLimitedNote(kSpeedSourceCount, now + 600);   // out-of-range index falls back to "Server"
        CHECK(WContains(n4, L"Server is rate limiting"));
    }

    // --- Cooldowns.
    {
        const uint64_t now = SpeedUnixNow();
        SpeedSetCooldown(3, now + 100);
        const uint64_t r = SpeedCooldownRemaining(3);
        CHECK(r >= 95 && r <= 100);
        CHECK(SpeedMaxCooldownRemaining() >= r);
        CHECK(SpeedCooldownRemaining(-1) == 0 && SpeedCooldownRemaining(kSpeedSourceCount) == 0 && SpeedCooldownRemaining(4) == 0);
        SpeedSetCooldown(3, now + 50);                       // a shorter deadline never shortens the cooldown
        CHECK(SpeedCooldownRemaining(3) >= 95);
        SpeedSetCooldown(3, 0);                              // zero is ignored
        CHECK(SpeedCooldownRemaining(3) >= 95);
        g_testerCooldown[3].store(0);
        SpeedSetCooldown(3, now - 10);                       // a deadline already in the past counts as no cooldown
        CHECK(SpeedCooldownRemaining(3) == 0);
        g_testerCooldown[3].store(0);
        // Expired cooldown: RateLimitedNote and SpeedGetNote both drop the warning.
        {
            std::lock_guard<std::mutex> lock(g_speedMx);
            g_speedNote = L"stale"; g_speedNoteRateSrc = 0;
        }
        g_testerCooldown[0].store(SpeedUnixNow() + 300);
        {
            const std::wstring live = SpeedGetNote();
            CHECK(WContains(live, kSpeedSources[0].name) && WContains(live, L"rate limiting") && WContains(live, L"try again in 5 min"));
            CHECK(!WContains(live, L"stale"));
        }
        g_testerCooldown[0].store(SpeedUnixNow() - 1);
        CHECK(SpeedGetNote().empty());
        // Non-rate note comes back verbatim while a cooldown exists on some tester.
        g_testerCooldown[0].store(SpeedUnixNow() + 300);
        {
            std::lock_guard<std::mutex> lock(g_speedMx);
            g_speedNote = L"3 servers did not respond"; g_speedNoteRateSrc = -1;
        }
        CHECK(SpeedGetNote() == L"3 servers did not respond");
    }

    // --- StartSpeedJob spam protection: cooldown refusal, repeat gap, clamped index.
    ResetSpeedState();
    CHECK(!g_speedRunning.load());
    {
        g_speedSelectedSrc = 0;
        SpeedSetCooldown(0, SpeedUnixNow() + 120);
        g_testerLastRunTick[0].store(GetTickCount64());   // cooldown takes precedence over the gap note
        CHECK(!StartSpeedJob(SPEED_JOB_SINGLE, 0));
        CHECK(!g_speedRunning.load());
        const std::wstring note = SpeedGetNote();
        CHECK(WContains(note, kSpeedSources[0].name) && WContains(note, L"rate limiting this connection") && WContains(note, L"try again in"));
        CHECK(!WContains(note, L"Please wait"));
        {
            std::lock_guard<std::mutex> lock(g_speedMx);
            CHECK(g_speedNoteRateSrc == 0);
        }
    }
    ResetSpeedState();
    {
        // Out-of-range index is clamped, so its cooldown still blocks the run.
        SpeedSetCooldown(kSpeedSourceCount - 1, SpeedUnixNow() + 90);
        CHECK(!StartSpeedJob(SPEED_JOB_SINGLE, 99));
        CHECK(!g_speedRunning.load());
        CHECK(WContains(SpeedGetNote(), kSpeedSources[kSpeedSourceCount - 1].name));
    }
    ResetSpeedState();
    {
        g_testerLastRunTick[1].store(GetTickCount64() - 3000);
        CHECK(!StartSpeedJob(SPEED_JOB_SINGLE, 1));
        CHECK(!g_speedRunning.load());
        const std::wstring note = SpeedGetNote();
        CHECK(WContains(note, L"Please wait "));
        CHECK(WContains(note, L" s before testing "));
        CHECK(WContains(note, kSpeedSources[1].name));
        CHECK(WContains(note, L"again"));
        {
            std::lock_guard<std::mutex> lock(g_speedMx);
            CHECK(g_speedNoteRateSrc == -1);
        }
        // An old run no longer blocks, but the cooldown check is the only thing that would
        // start a real network job here, so only the note helper is exercised.
        g_testerLastRunTick[1].store(GetTickCount64() - 20000);
    }
    ResetSpeedState();
}

static void TestLayouts() {
    g_animEnabledA.store(1); g_animTabsA.store(1); g_textScalePct.store(115);
    TestSpeedLayout(814, 670, 1.0f, "default 814x670@1.0");
    TestSpeedLayout(560, 500, 1.0f, "min 560x500@1.0");
    TestSpeedLayout(1018, 838, 1.25f, "scaled 1018x838@1.25");
    TestSpeedLayout(700, 500, 1.0f, "minH 700x500@1.0");
    TestSpeedLayout(560, 760, 1.0f, "narrow 560x760@1.0");
    // Tiny window below the minimum: no crash, no content claimed.
    PopupLayout tiny = BuildPopupLayoutFor(300, 200, 1.0f, (int)PopupTab::Speed);
    CHECK(!tiny.contentOk);
    // Larger text scale still keeps controls in the window.
    g_textScalePct.store(150);
    TestSpeedLayout(814, 670, 1.0f, "text150 814x670@1.0");
    TestSpeedLayout(560, 500, 1.0f, "text150 560x500@1.0");
    g_textScalePct.store(115);
    g_tab = PopupTab::Today;
    g_anim.scrollSpeed = 0.0f;
    g_anim.targetScrollSpeed = 0.0f;
}

static void TestOptionsAndPrefs() {
    CHECK(OptionIndex(kSpeedConnOptions, 4, 1) == 0);
    CHECK(OptionIndex(kSpeedConnOptions, 4, 4) == 2);
    CHECK(OptionIndex(kSpeedConnOptions, 4, 8) == 3);
    CHECK(OptionIndex(kSpeedConnOptions, 4, 3) == 0);
    CHECK(OptionIndex(kUpdateIntervalOptions, 5, 2000) == 3);
    CHECK(OptionIndex(kUpdateIntervalOptions, 5, 12345) == 0);
    CHECK(OptionIndex(kMinShowOptions, 5, 8192) == 2);
    CHECK(OptionIndex(kMinShowOptions, 5, 999) == 0);
    for (int i = 1; i < 5; i++) { CHECK(kUpdateIntervalOptions[i] > kUpdateIntervalOptions[i - 1]); CHECK(kMinShowOptions[i] > kMinShowOptions[i - 1]); }

    // Save + reload of the UI prefs via Wh_* storage.
    ClearStubStorage();
    UiPrefs p = GetUiPrefs();
    p.updateIntervalMs = 2000; p.minShowBps = 65536; p.speedConnections = 8; p.popupOpacity = 75;
    ApplyUiPrefs(p, true);
    CHECK(Wh_GetIntValue(L"UI.UpdateIntervalMs", -1) == 2000);
    CHECK(Wh_GetIntValue(L"UI.MinShowBps", -1) == 65536);
    CHECK(Wh_GetIntValue(L"UI.SpeedConnections", -1) == 8);
    CHECK(Wh_GetIntValue(L"UI.PopupOpacity", -1) == 75);
    CHECK(g_updateIntervalMsA.load() == 2000 && g_minShowBpsA.load() == 65536 && g_popupOpacityPct.load() == 75);
    p.updateIntervalMs = 0; p.minShowBps = 0; p.speedConnections = 4; p.popupOpacity = 100;
    ApplyUiPrefs(p, false);
    LoadUiPrefs();
    UiPrefs q = GetUiPrefs();
    CHECK(q.updateIntervalMs == 2000 && q.minShowBps == 65536 && q.speedConnections == 8 && q.popupOpacity == 75);
    CHECK(g_updateIntervalMsA.load() == 2000 && g_minShowBpsA.load() == 65536 && g_popupOpacityPct.load() == 75);
    // Invalid stored values fall back to the first option / defaults.
    Wh_SetIntValue(L"UI.UpdateIntervalMs", 777);
    Wh_SetIntValue(L"UI.MinShowBps", -3);
    Wh_SetIntValue(L"UI.SpeedConnections", 5);
    Wh_SetIntValue(L"UI.PopupOpacity", 5);
    LoadUiPrefs();
    q = GetUiPrefs();
    CHECK(q.updateIntervalMs == 0 && q.minShowBps == 0 && q.speedConnections == 1 && q.popupOpacity == 60);
    // Restore defaults for later tests.
    Wh_SetIntValue(L"UI.PopupOpacity", 100);
    Wh_SetIntValue(L"UI.SpeedConnections", 4);
    LoadUiPrefs();
    CHECK(GetUiPrefs().popupOpacity == 100 && GetUiPrefs().speedConnections == 4);
}

static void TestOpacity() {
    HWND hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, L"STATIC", L"tnm-test", WS_POPUP, 0, 0, 120, 80, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(hwnd != nullptr);
    if (!hwnd) return;
    BYTE alpha = 0; DWORD flags = 0;
    auto read = [&]() { alpha = 0; flags = 0; GetLayeredWindowAttributes(hwnd, nullptr, &alpha, &flags); return flags; };
    g_anim.popupAlpha = 1.0f; g_popupOpacityPct.store(100);
    ApplyPopupOpacityNow(hwnd);
    CHECK(read() == LWA_ALPHA && alpha == 255);
    g_popupOpacityPct.store(80);
    ApplyPopupOpacityNow(hwnd);
    CHECK(read() == LWA_ALPHA && alpha == 204);
    g_anim.popupAlpha = 0.5f; g_popupOpacityPct.store(100);
    ApplyPopupOpacityNow(hwnd);
    CHECK(read() == LWA_ALPHA && alpha == 128);
    g_popupOpacityPct.store(60);
    ApplyPopupOpacityNow(hwnd);
    CHECK(read() == LWA_ALPHA && alpha == 77);   // 0.5 * 0.6 * 255 = 76.5
    g_popupOpacityPct.store(10);   // clamped to 60
    g_anim.popupAlpha = 1.0f;
    ApplyPopupOpacityNow(hwnd);
    CHECK(read() == LWA_ALPHA && alpha == 153);
    g_popupOpacityPct.store(100);
    g_anim.popupAlpha = 0.0f;
    ApplyPopupOpacityNow(hwnd);
    CHECK(read() == LWA_ALPHA && alpha == 0);
    g_anim.popupAlpha = 1.0f;
    ApplyPopupOpacityNow(nullptr);   // must not crash
    DestroyWindow(hwnd);
    g_popupOpacityPct.store(100);
}

static void TestRound6And7() {
    // --- layouts: only two, old "compact" migrates to Stacked ---
    CHECK(kWidgetLayoutCount == 2);
    CHECK(ParseLayout(L"oneLine") == WidgetLayout::OneLine);
    CHECK(ParseLayout(L"oneline") == WidgetLayout::OneLine);
    CHECK(ParseLayout(L"stacked") == WidgetLayout::Stacked);
    CHECK(ParseLayout(L"Stacked") == WidgetLayout::Stacked);
    CHECK(ParseLayout(L"compact") == WidgetLayout::Stacked);
    CHECK(ParseLayout(L"junk") == WidgetLayout::OneLine);
    CHECK(ParseLayout(L"") == WidgetLayout::OneLine);

    // --- dynamic widget states (round 9: only the listed takeovers remain) ---
    {
        const Settings set = GetSettings();
        const bool oConn = g_connected.load(), oPaused = g_paused.load();
        const double oDown = g_downSpeed.load(), oUp = g_upSpeed.load();
        const bool oRun = g_speedRunning.load();
        const int oPhase = g_speedPhase.load();
        const uint64_t oPhaseStart = g_speedPhaseStart.load();
        const bool oRegion = g_regionSweep.load(), oSweep = g_speedSweep.load();
        const int oSweepPos = g_speedSweepPos.load(), oLatDone = g_latencyDone.load();
        const int oSrc = g_speedActiveSrc.load();

        g_paused.store(false); g_downSpeed.store(0.0); g_upSpeed.store(0.0);
        g_speedRunning.store(false); WidgetClearTestResultFlash();
        g_speedPhase.store(SPEED_IDLE); g_regionSweep.store(false); g_speedSweep.store(false);
        g_speedSweepPos.store(0); g_latencyDone.store(0);

        // offline: status takeover "No internet"
        g_connected.store(false);
        WidgetView v = BuildWidgetView(set, WidgetKind::TwoLines, 1.0);
        CHECK(v.state == WSTATE_OFFLINE);
        CHECK(v.rows.size() == 1 && v.rows[0].parts.size() == 2);
        if (v.rows.size() == 1 && v.rows[0].parts.size() == 2) {
            CHECK(v.rows[0].parts[0].kind == 4);
            CHECK(v.rows[0].parts[1].kind == 3 && v.rows[0].parts[1].num == L"No internet");
        }
        CHECK(v.progress == -1.0f);
        CHECK(v.width > 1 && v.height > 1);

        // paused wins over offline
        g_paused.store(true);
        v = BuildWidgetView(set, WidgetKind::TwoLines, 1.0);
        CHECK(v.state == WSTATE_PAUSED);
        g_paused.store(false);

        // offline wins over a running speed test
        g_speedRunning.store(true);
        v = BuildWidgetView(set, WidgetKind::TwoLines, 1.0);
        CHECK(v.state == WSTATE_OFFLINE);
        g_speedRunning.store(false);

        // connected, no traffic -> idle with the normal readout (two rows for Two lines)
        g_connected.store(true);
        v = BuildWidgetView(set, WidgetKind::TwoLines, 1.0);
        CHECK(v.state == WSTATE_IDLE);
        CHECK(v.rows.size() == 2);
        CHECK(v.progress == -1.0f);
        WidgetView v1 = BuildWidgetView(set, WidgetKind::ValuesOnly, 1.0);
        CHECK(v1.state == WSTATE_IDLE && v1.rows.size() == 1);
        CHECK(v1.rows[0].parts.size() >= 3);

        // active traffic
        g_downSpeed.store(100000.0);
        v = BuildWidgetView(set, WidgetKind::ValuesOnly, 1.0);
        CHECK(v.state == WSTATE_ACTIVE);
        g_downSpeed.store(0.0);
        g_upSpeed.store(20000.0);
        v = BuildWidgetView(set, WidgetKind::ValuesOnly, 1.0);
        CHECK(v.state == WSTATE_ACTIVE);
        g_upSpeed.store(0.0);

        // paused: pause glyph inserted in front of the first row
        g_paused.store(true);
        v = BuildWidgetView(set, WidgetKind::TwoLines, 1.0);
        CHECK(v.state == WSTATE_PAUSED && v.rows.size() == 2);
        CHECK(!v.rows.empty() && !v.rows[0].parts.empty() && v.rows[0].parts[0].kind == 4);
        g_paused.store(false);

        // single speed test running: spinner + phase label + live Mbps, progress/indeterminate bar
        g_speedRunning.store(true);
        g_speedPhase.store(SPEED_IDLE); g_speedActiveSrc.store(0); g_regionSweep.store(false); g_speedSweep.store(false);
        v = BuildWidgetView(set, WidgetKind::TwoLines, 1.0);
        CHECK(v.state == WSTATE_SPEEDTEST);
        CHECK(v.rows.size() == 1 && v.rows[0].parts.size() == 3);
        if (v.rows.size() == 1 && v.rows[0].parts.size() == 3) {
            CHECK(v.rows[0].parts[0].kind == 4);
            CHECK(v.rows[0].parts[1].num == L"Ping");
        }
        CHECK(v.progress == -2.0f);
        // The rate field reserves the same width in every phase (no jumping pill).
        const REAL testValW = (v.rows.size() == 1 && v.rows[0].parts.size() == 3) ? v.rows[0].parts[2].width : 0.0f;
        CHECK(testValW > 0.0f);
        g_speedPhase.store(SPEED_DOWNLOAD);
        g_speedPhaseStart.store(GetTickCount64() + 2000);
        v = BuildWidgetView(set, WidgetKind::TwoLines, 1.0);
        CHECK(v.state == WSTATE_SPEEDTEST);
        if (v.rows.size() == 1 && v.rows[0].parts.size() == 3) CHECK(v.rows[0].parts[1].num == L"Warm-up");
        CHECK(v.progress >= 0.0f && v.progress < 0.5f);
        g_speedPhaseBytes.store(47000000ULL);               // ~250 Mbps over the measured window
        g_speedPhaseStart.store(GetTickCount64() - 4500);   // warm-up over, 1.5 s into the measured window
        v = BuildWidgetView(set, WidgetKind::TwoLines, 1.0);
        CHECK(v.rows.size() == 1 && v.rows[0].parts.size() == 3);
        if (v.rows.size() == 1 && v.rows[0].parts.size() == 3) {
            CHECK(v.rows[0].parts[1].num == L"Download");
            CHECK(v.rows[0].parts[2].unit == L"Mbps" && !v.rows[0].parts[2].num.empty());
            CHECK(v.rows[0].parts[2].width == testValW);
        }
        CHECK(v.progress > 0.5f && v.progress < 0.7f);
        g_speedPhaseBytes.store(0);
        g_speedPhase.store(SPEED_UPLOAD);
        v = BuildWidgetView(set, WidgetKind::TwoLines, 1.0);
        CHECK(v.rows.size() == 1 && v.rows[0].parts.size() == 3);
        if (v.rows.size() == 1 && v.rows[0].parts.size() == 3) {
            CHECK(v.rows[0].parts[1].num == L"Upload");
            CHECK(v.rows[0].parts[2].width == testValW);
        }
        CHECK(v.progress > 0.5f && v.progress < 0.7f);
        // region sweep of "Test all": "Pinging 4/26", count only, no Mbps figure
        g_regionSweep.store(true); g_speedSweep.store(false); g_speedActiveSrc.store(-1); g_speedPhase.store(SPEED_IDLE);
        g_latencyDone.store(4);
        v = BuildWidgetView(set, WidgetKind::TwoLines, 1.0);
        CHECK(v.state == WSTATE_SPEEDTEST);
        CHECK(v.progress > 0.1f && v.progress < 0.2f);
        if (v.rows.size() == 1 && v.rows[0].parts.size() == 3) {
            CHECK(v.rows[0].parts[1].num == L"Pinging 4/26");
            CHECK(v.rows[0].parts[2].num.empty());
        }
        g_regionSweep.store(false); g_speedRunning.store(false); g_speedPhase.store(SPEED_IDLE); g_latencyDone.store(0);

        // --- animation predicate: speed test, result flash, active traffic; paused stops traffic ---
        g_paused.store(false); g_connected.store(true);
        g_downSpeed.store(0.0); g_upSpeed.store(0.0); g_speedRunning.store(false);
        WidgetClearTestResultFlash();
        CHECK(!WidgetIsAnimating());
        g_downSpeed.store(1000.0);
        CHECK(WidgetIsAnimating());
        g_paused.store(true);
        CHECK(!WidgetIsAnimating());
        g_paused.store(false); g_downSpeed.store(0.0);
        g_speedRunning.store(true);
        CHECK(WidgetIsAnimating());
        g_speedRunning.store(false);
        WidgetArmTestResult(WRES_SPEED, L"\u2193 50.0 Mbps");
        CHECK(WidgetIsAnimating());
        WidgetClearTestResultFlash();
        CHECK(!WidgetIsAnimating());
        g_downSpeed.store(1000.0);
        g_connected.store(false);
        CHECK(!WidgetIsAnimating());   // offline: pulse timer not needed
        g_downSpeed.store(0.0);

        g_connected.store(oConn); g_paused.store(oPaused); g_downSpeed.store(oDown); g_upSpeed.store(oUp);
        g_speedRunning.store(oRun); g_speedPhase.store(oPhase);
        g_speedPhaseStart.store(oPhaseStart); g_regionSweep.store(oRegion); g_speedActiveSrc.store(oSrc);
        g_speedSweep.store(oSweep); g_speedSweepPos.store(oSweepPos); g_latencyDone.store(oLatDone);
    }

    // --- "Test all" clears old results first ---
    {
        ResetSpeedState();
        ClearStubStorage();
        auto mk = [](int idx, double down, double up, double lat, double dmb, double umb) {
            SpeedResult r;
            r.valid = true; r.id = kSpeedSources[idx].id; r.whenUnix = 1766100000ULL + (uint64_t)idx;
            r.downMbps = down; r.upMbps = up; r.latencyMs = lat; r.jitterMs = 1.5; r.downMB = dmb; r.upMB = umb;
            r.seconds = 5.0; r.connections = 4;
            return r;
        };
        SpeedStoreTesterResult(1, mk(1, 50.0, 10.0, 40.0, 6.0, 2.0), true);
        SpeedStoreTesterResult(3, mk(3, 120.0, 12.0, 30.0, 6.0, 2.0), true);
        {
            std::lock_guard<std::mutex> lock(g_speedMx);
            SpeedEnsureTablesLocked();
            LatencyResult lr; lr.valid = true; lr.id = kLatencyEndpoints[0].id; lr.ms = 12.5; lr.jitterMs = 0.5; lr.whenUnix = 1766100001ULL;
            g_latencyResults[0] = lr;
            g_speedLive.valid = true; g_speedLive.downMbps = 77.0; g_speedLiveActive = true;
        }
        CHECK(SpeedGetHeadline().result.valid);
        CHECK(!ReadStoredValue(L"UI.SpeedTesters").empty());
        CHECK(!ReadStoredValue(L"UI.SpeedLast").empty());
        SpeedClearAllResults();
        for (const SpeedResult& r : SpeedGetTesters()) CHECK(!r.valid);
        for (const LatencyResult& l : SpeedGetLatency()) CHECK(!l.valid);
        CHECK(!SpeedGetHeadline().result.valid && SpeedGetHeadline().testerCount == 0);
        CHECK(ReadStoredValue(L"UI.SpeedTesters").empty());
        CHECK(ReadStoredValue(L"UI.Latency").empty());
        CHECK(ReadStoredValue(L"UI.SpeedLast").empty());
        // A live run in progress keeps its live figure when the stored results are cleared.
        SpeedResult live;
        CHECK(SpeedGetLive(live) && fabs(live.downMbps - 77.0) < 1e-9);
        // Storing a fresh result works again after the clear.
        SpeedStoreTesterResult(2, mk(2, 88.0, 8.0, 20.0, 6.0, 2.0), true);
        SpeedHeadline h = SpeedGetHeadline();
        CHECK(h.result.valid && h.srcIdx == 2 && h.testerCount == 1 && fabs(h.result.downMbps - 88.0) < 1e-9);
        ResetSpeedState();
    }

    // --- Monthly > Top Apps: month navigator + per-app history by month ---
    {
        SYSTEMTIME now; GetLocalTime(&now);
        const int32_t today = LocalDayFromSystemTime(now);
        const int curKey = MonthKeyFromDay(today);
        int py = now.wYear, pm = now.wMonth - 1;
        if (pm < 1) { pm = 12; py--; }
        const int prevKey = py * 12 + (pm - 1);
        const int32_t dayPrev = DayFromYearMonth(py, pm) + 2;

        AppLiveSnap a; a.key = L"tnm-test-alpha.exe"; a.displayName = L"Alpha"; a.deltaDown = 1000; a.deltaUp = 100;
        AppLiveSnap b; b.key = L"tnm-test-beta.exe"; b.displayName = L"Beta"; b.deltaDown = 50;
        g_appStore.UpdateTick({a}, dayPrev, 12, true);
        a.deltaDown = 5000; a.deltaUp = 0;
        g_appStore.UpdateTick({a, b}, today, 12, true);

        const int oSub = g_monthlySubView, oMonth = g_monthlyMonthKey;
        CHECK(MonthlyCurrentKey() == curKey);
        CHECK(MonthlyShownKey(curKey) == curKey);
        g_monthlyMonthKey = curKey + 3;
        CHECK(MonthlyShownKey(curKey) == curKey);      // never later than the current month
        g_monthlyMonthKey = prevKey;
        CHECK(MonthlyShownKey(curKey) == prevKey);

        // layout with the navigator in the Top Apps sub-view
        g_monthlySubView = 1; g_monthlyMonthKey = 0;
        PopupLayout L = BuildPopupLayoutFor(800, 656, 1.0f, (int)PopupTab::Monthly);
        CHECK(L.monthlyPrev.Width > 0 && L.monthlyNext.Width > 0 && L.monthlyMonthLabel.Width > 0);
        CHECK(L.monthlyPrev.X > L.monthlyListCard.X + 16.0f);
        CHECK(L.monthlyPrev.GetRight() <= L.monthlyMonthLabel.X + 0.01f);
        CHECK(L.monthlyMonthLabel.GetRight() <= L.monthlyNext.X + 0.01f);
        CHECK(L.monthlyNext.GetRight() <= L.monthlySubOuter.X + 0.01f);
        CHECK(L.monthlyNext.X + L.monthlyNext.Width <= 800.0f && L.monthlyPrev.Y >= 0.0f);
        CHECK(L.monthlyPrev.Y + L.monthlyPrev.Height <= L.monthlyListView.Y + 0.01f);

        // current month (default): both apps, alpha first (5000 > 50)
        CHECK(L.monthlyApps.size() == 2);
        if (L.monthlyApps.size() == 2) {
            CHECK(L.monthlyApps[0].key == L"tnm-test-alpha.exe");
            CHECK(L.monthlyApps[0].periodFlow.down == 5000 && L.monthlyApps[0].periodFlow.up == 0);
            CHECK(L.monthlyApps[1].key == L"tnm-test-beta.exe" && L.monthlyApps[1].periodFlow.down == 50);
        }
        // previous month: only alpha, summed from that month's days
        g_monthlyMonthKey = prevKey;
        L = BuildPopupLayoutFor(800, 656, 1.0f, (int)PopupTab::Monthly);
        CHECK(L.monthlyApps.size() == 1);
        if (L.monthlyApps.size() == 1) {
            CHECK(L.monthlyApps[0].key == L"tnm-test-alpha.exe");
            CHECK(L.monthlyApps[0].periodFlow.down == 1000 && L.monthlyApps[0].periodFlow.up == 100);
        }
        // a month with no recorded per-app days is empty (no borrowed rows)
        g_monthlyMonthKey = prevKey - 1;
        L = BuildPopupLayoutFor(800, 656, 1.0f, (int)PopupTab::Monthly);
        CHECK(L.monthlyApps.empty());
        g_monthlyMonthKey = 0;
        // the Months sub-view has no navigator rects
        g_monthlySubView = 0;
        L = BuildPopupLayoutFor(800, 656, 1.0f, (int)PopupTab::Monthly);
        CHECK(L.monthlyPrev.Width == 0 && L.monthlyNext.Width == 0 && L.monthlyMonthLabel.Width == 0);

        // stepping: clamped to [earliest month in history, current month]; current resets to 0
        g_history.AddSample(dayPrev, 60, 2000, 200);
        g_history.AddSample(today, 60, 3000, 300);
        g_monthlySubView = 1; g_monthlyMonthKey = 0;
        StepMonthlyMonth(-1);
        CHECK(g_monthlyMonthKey == prevKey);
        StepMonthlyMonth(-1);           // already at the earliest recorded month
        CHECK(g_monthlyMonthKey == prevKey);
        StepMonthlyMonth(1);
        CHECK(g_monthlyMonthKey == 0);
        StepMonthlyMonth(1);            // never past the current month
        CHECK(g_monthlyMonthKey == 0);
        StepMonthlyMonth(-5);
        CHECK(g_monthlyMonthKey == prevKey);
        g_monthlyMonthKey = 0;
        g_monthlySubView = oSub; g_monthlyMonthKey = oMonth;

        // narrow minimum-size window: navigator still fits beside the switch
        g_monthlySubView = 1; g_monthlyMonthKey = 0;
        L = BuildPopupLayoutFor(560, 500, 1.0f, (int)PopupTab::Monthly);
        CHECK(L.monthlyPrev.Width > 0 && L.monthlyPrev.X > L.monthlyListCard.X + 16.0f);
        CHECK(L.monthlyNext.GetRight() <= L.monthlySubOuter.X + 0.01f);
        g_monthlySubView = oSub; g_monthlyMonthKey = oMonth;
        CHECK(HIT_MONTHLY_PREV != HIT_MONTHLY_NEXT && HIT_COUNT > HIT_MONTHLY_NEXT);
    }

    // --- dashboard placement reset ---
    {
        g_popupBaseW = 700; g_popupBaseH = 620;
        g_popupHasPos = true; g_popupPosX = 120; g_popupPosY = 140;
        Wh_SetIntValue(L"PopupX", 120); Wh_SetIntValue(L"PopupY", 140);
        Wh_SetIntValue(L"PopupW", 700); Wh_SetIntValue(L"PopupH", 620);
        ResetPopupPlacement();
        CHECK(g_popupBaseW == 0 && g_popupBaseH == 0);
        CHECK(!g_popupHasPos && g_popupPosX == 0 && g_popupPosY == 0);
        CHECK(Wh_GetIntValue(L"PopupX", -1) == 0 && Wh_GetIntValue(L"PopupY", -1) == 0);
        CHECK(Wh_GetIntValue(L"PopupW", -1) == 0 && Wh_GetIntValue(L"PopupH", -1) == 0);
    }
}

// Round 8 features kept in round 9: Wi-Fi tooltip helpers, the speed-test result flash,
// the Wi-Fi tooltip pref, the top-app label, pause toggle.
static void TestRound8() {
    const UiPrefs origPrefs = GetUiPrefs();
    const Settings set = GetSettings();
    const bool oConn = g_connected.load(), oPaused = g_paused.load();
    const double oDown = g_downSpeed.load(), oUp = g_upSpeed.load();
    const bool oRun = g_speedRunning.load();

    // --- widget pref round-trip: only the Wi-Fi tooltip switch remains ---
    {
        ClearStubStorage();
        UiPrefs def;
        CHECK(def.wWifiTip == 1);
        ClearStubStorage();
        LoadUiPrefs();
        CHECK(GetUiPrefs().wWifiTip == 1 && g_widgetWifiTipA.load() == 1);

        UiPrefs p;
        p.wWifiTip = 0;
        ApplyUiPrefs(p, true);
        CHECK(GetUiPrefs().wWifiTip == 0 && g_widgetWifiTipA.load() == 0);
        CHECK(Wh_GetIntValue(L"UI.Widget.WifiTip", -1) == 0);
        LoadUiPrefs();
        CHECK(GetUiPrefs().wWifiTip == 0 && g_widgetWifiTipA.load() == 0);
        p.wWifiTip = 5;
        ApplyUiPrefs(p, true);
        CHECK(GetUiPrefs().wWifiTip == 1 && g_widgetWifiTipA.load() == 1);
        ApplyUiPrefs(origPrefs, false);
        ClearStubStorage();
    }

    // --- settings page: Widget section holds the view choice + Wi-Fi tooltip switch ---
    {
        PopupLayout L = BuildPopupLayoutFor(800, 656, 1.0f, (int)PopupTab::Today);
        CHECK(L.s > 0.0f);
        auto findTarget = [](const SettingsLayout& SX, int target) {
            for (int i = 0; i < (int)SX.rows.size(); i++) if (SX.rows[i].target == target) return i;
            return -1;
        };
        auto hitFor = [](const SettingsLayout& SX, int row, int part) {
            for (const SetHit& h : SX.hits) if (h.row == row && h.part == part) return h;
            return SetHit{};
        };
        const Settings before = GetSettings();
        SettingsLayout S0 = BuildSettingsLayout(L, GetUiPrefs(), 0.0f);
        const int rKind = findTarget(S0, SET_W_KIND), rWifi = findTarget(S0, SET_W_WIFI_TIP);
        CHECK(rKind >= 0 && rWifi >= 0 && rWifi > rKind);
        if (rKind >= 0) {
            CHECK(S0.rows[rKind].section == L"Taskbar pill" && S0.rows[rKind].ctl == CTL_CHOICE);
            CHECK(S0.rows[rKind].value == KindName(before.kind));
        }
        if (rWifi >= 0) CHECK(S0.rows[rWifi].section == L"Taskbar pill" && S0.rows[rWifi].ctl == CTL_TOGGLE);
        // widget rows sit together in the Taskbar pill section, after the Animation and Dashboard rows
        const int rAnim = findTarget(S0, SET_TOAST_SECONDS), rDash = findTarget(S0, SET_START_TAB);
        CHECK(rAnim >= 0 && rDash >= 0 && rKind > rAnim && rKind > rDash && rWifi > rKind);
        // the Taskbar pill section holds the view choice, the Wi-Fi tooltip switch and auto-dim
        {
            int widgetRows = 0;
            for (const SetRow& r : S0.rows) if (r.section == L"Taskbar pill") widgetRows++;
            CHECK(widgetRows == 3);
            CHECK(findTarget(S0, SET_AUTO_DIM) > rWifi);
        }

        // Wi-Fi tooltip toggle flips the pref and its atomic
        if (rWifi >= 0) {
            const bool wasOn = GetUiPrefs().wWifiTip != 0;
            HandleSettingsHit(nullptr, L, S0, hitFor(S0, rWifi, 0), 0);
            CHECK((GetUiPrefs().wWifiTip != 0) == !wasOn && g_widgetWifiTipA.load() == (wasOn ? 0 : 1));
            SettingsLayout S1 = BuildSettingsLayout(L, GetUiPrefs(), 0.0f);
            HandleSettingsHit(nullptr, L, S1, hitFor(S1, rWifi, 0), 0);
            CHECK((GetUiPrefs().wWifiTip != 0) == wasOn);
        }
        // settings search finds the widget rows
        UiPrefs sp;
        const std::vector<SetRow> found = BuildSettingsRows(sp, L"Widget view", 0);
        bool hasKind = false;
        for (const SetRow& r : found) if (r.target == SET_W_KIND) hasKind = true;
        CHECK(hasKind);
        const std::vector<SetRow> foundWifi = BuildSettingsRows(sp, L"Wi-Fi details", 0);
        bool hasWifi = false;
        for (const SetRow& r : foundWifi) if (r.target == SET_W_WIFI_TIP) hasWifi = true;
        CHECK(hasWifi);

        // "reset look" restores the view to Values + graph and the Wi-Fi tooltip to on
        UiPrefs odd = origPrefs;
        odd.wWifiTip = 0;
        ApplyUiPrefs(odd, true);
        SetLiveKind(WidgetKind::GraphOnly);
        SettingsLayout SR = BuildSettingsLayout(L, GetUiPrefs(), 0.0f);
        const int iReset = findTarget(SR, SET_RESET_LOOK);
        CHECK(iReset >= 0);
        if (iReset >= 0) {
            HandleSettingsHit(nullptr, L, SR, hitFor(SR, iReset, 0), 0);
            CHECK(GetSettings().kind == WidgetKind::ValuesGraph);
            CHECK(GetSettings().layout == WidgetLayout::OneLine);
            CHECK(GetUiPrefs().wWifiTip == 1);
        }
        SetLiveKind(before.kind);
        ApplyUiPrefs(origPrefs, false);
        ClearStubStorage();
    }

    // --- speed-test result flash: arm, read, expiry, clear; real SpeedResult labels ---
    {
        WidgetClearTestResultFlash();
        int kind = -1; std::wstring label;
        CHECK(!WidgetTestResultFlashActive());
        CHECK(!WidgetGetTestResult(kind, label, GetTickCount64()));
        WidgetArmTestResult(WRES_SPEED, L"\u2193 120 Mbps  \u2191 12 Mbps");
        CHECK(WidgetTestResultFlashActive());
        CHECK(WidgetGetTestResult(kind, label, GetTickCount64()) && kind == WRES_SPEED && label == L"\u2193 120 Mbps  \u2191 12 Mbps");
        CHECK(!WidgetGetTestResult(kind, label, GetTickCount64() + kWidgetResultFlashMs + 100));
        CHECK(WidgetTestResultFlashActive());                 // still active until cleared or expired
        WidgetClearTestResultFlash();
        CHECK(!WidgetTestResultFlashActive());
        WidgetArmTestResult(WRES_SPEED, L"");                 // empty label never arms
        CHECK(!WidgetTestResultFlashActive());
        WidgetArmTestResult(WRES_NONE, L"x");                 // no kind never arms
        CHECK(!WidgetTestResultFlashActive());
        WidgetArmTestResult(WRES_SPEED, L"\u2193 50.0 Mbps");
        CHECK(WidgetTestResultFlashActive());
        WidgetClearTestResultFlash();

        // labels built from real SpeedResult values
        SpeedResult r; r.downMbps = 123.4; r.upMbps = 12.3;
        CHECK(WidgetSpeedFlashLabel(r) == L"\u2193 123 Mbps  \u2191 12.3 Mbps");
        r.downMbps = 50.0; r.upMbps = 0.0;
        CHECK(WidgetSpeedFlashLabel(r) == L"\u2193 50.0 Mbps");
        r.downMbps = 0.0; r.upMbps = 0.0;
        CHECK(WidgetSpeedFlashLabel(r) == L"\u2193 0.00 Mbps");
    }

    // --- Wi-Fi tooltip helpers ---
    {
        CHECK(WifiBandName(2412000) == L"2.4 GHz");
        CHECK(WifiBandName(5180000) == L"5 GHz");
        CHECK(WifiBandName(5745000) == L"5 GHz");
        CHECK(WifiBandName(5955000) == L"6 GHz");
        CHECK(WifiBandName(6115000) == L"6 GHz");
        CHECK(WifiBandName(0).empty());
        CHECK(WifiBandName(3000000).empty());
        CHECK(WifiLinkMbps(0, 0) == 0);
        CHECK(WifiLinkMbps(500, 0) == 0);                    // under 1 Mbps
        CHECK(WifiLinkMbps(144400, 144400) == 144);
        CHECK(WifiLinkMbps(866700, 0) == 867);
        CHECK(WifiLinkMbps(0, 300000) == 300);
        CHECK(WifiLinkMbps(144400, 433300) == 433);          // max of rx and tx
        CHECK(!WifiSignalWeak(-1) && !WifiSignalWeak(40) && WifiSignalWeak(39) && WifiSignalWeak(0));

        WifiInfo w;
        CHECK(WifiDetailLine(w).empty());
        w.valid = true; w.ssid = L"HomeNet"; w.centerKhz = 5180000; w.linkMbps = 866; w.signalPct = 72;
        CHECK(WifiDetailLine(w) == L"HomeNet  \u00B7  5 GHz  \u00B7  866 Mbps  \u00B7  72%");
        w.ssid.clear(); w.centerKhz = 0; w.linkMbps = 0; w.signalPct = -1;
        CHECK(WifiDetailLine(w) == L"Connected");
        w.ssid = L"Cafe"; w.signalPct = 0;
        CHECK(WifiDetailLine(w) == L"Cafe  \u00B7  0%");
    }

    // --- top-app label: picks the busiest app with live traffic, wraps by active count ---
    {
        auto mk = [](const std::wstring& name, double down, double up) {
            AppRowView r; r.displayName = name; r.liveDownBps = down; r.liveUpBps = up; return r;
        };
        std::vector<AppRowView> rows;
        rows.push_back(mk(L"idle-app", 10.0, 0.0));
        rows.push_back(mk(L"chrome", 4200000.0, 0.0));
        rows.push_back(mk(L"steam", 100000.0, 50000.0));
        const std::wstring t0 = TopTickerLabel(rows, 0, set);
        CHECK(t0 == L"chrome  " + FormatSpeed(4200000.0, set, true));
        CHECK(TopTickerLabel(rows, 1, set) == L"steam  " + FormatSpeed(150000.0, set, true));
        CHECK(TopTickerLabel(rows, 2, set) == t0);           // wraps by the number of active apps (2)
        CHECK(TopTickerLabel(rows, 5, set) == TopTickerLabel(rows, 1, set));
        CHECK(TopTickerLabel({}, 0, set).empty());
        CHECK(TopTickerLabel(rows, -1, set).empty());
        std::vector<AppRowView> quiet; quiet.push_back(mk(L"idle", 100.0, 0.0));
        CHECK(TopTickerLabel(quiet, 0, set).empty());
    }

    // --- pause toggle helper (shared by context menu and long-press) ---
    {
        g_paused.store(false);
        TogglePausedTracking(nullptr);
        CHECK(g_paused.load());
        TogglePausedTracking(nullptr);
        CHECK(!g_paused.load());
    }

    // --- restore touched globals ---
    WidgetClearTestResultFlash();
    ApplyUiPrefs(origPrefs, false);
    g_connected.store(oConn); g_paused.store(oPaused); g_downSpeed.store(oDown); g_upSpeed.store(oUp);
    g_speedRunning.store(oRun);
}

// Round 9: widget kinds (default Values + graph), no automatic takeovers, "Testing N/10" /
// "Pinging N/26" status, finished result flash, kind persistence, menu / cycle / settings.
static void TestRound9() {
    const Settings set = GetSettings();
    const Settings origSet = set;
    const UiPrefs origPrefs = GetUiPrefs();
    const bool oConn = g_connected.load(), oPaused = g_paused.load();
    const double oDown = g_downSpeed.load(), oUp = g_upSpeed.load();
    const bool oRun = g_speedRunning.load(), oRegion = g_regionSweep.load(), oSweep = g_speedSweep.load();
    const int oSweepPos = g_speedSweepPos.load(), oLatDone = g_latencyDone.load(), oPhase = g_speedPhase.load();
    const uint64_t oPhaseStart = g_speedPhaseStart.load();

    // --- kind enum helpers ---
    {
        CHECK(kWidgetKindCount == 6);
        CHECK((int)WidgetKind::ValuesGraph == 0 && (int)WidgetKind::ValuesOnly == 1 && (int)WidgetKind::TwoLinesGraph == 2);
        CHECK((int)WidgetKind::TwoLines == 3 && (int)WidgetKind::GraphOnly == 4 && (int)WidgetKind::TopApp == 5);
        CHECK(ClampKind(-1) == WidgetKind::ValuesGraph);
        CHECK(ClampKind(0) == WidgetKind::ValuesGraph);
        CHECK(ClampKind(4) == WidgetKind::GraphOnly);
        CHECK(ClampKind(5) == WidgetKind::TopApp);
        CHECK(ClampKind(6) == WidgetKind::TopApp);
        CHECK(ClampKind(999) == WidgetKind::TopApp);
        CHECK(wcscmp(KindName(WidgetKind::ValuesGraph), L"Values + graph") == 0);
        CHECK(wcscmp(KindName(WidgetKind::ValuesOnly), L"Values only") == 0);
        CHECK(wcscmp(KindName(WidgetKind::TwoLinesGraph), L"Two lines + graph") == 0);
        CHECK(wcscmp(KindName(WidgetKind::TwoLines), L"Two lines") == 0);
        CHECK(wcscmp(KindName(WidgetKind::GraphOnly), L"Graph only") == 0);
        CHECK(wcscmp(KindName(WidgetKind::TopApp), L"Top app") == 0);
        // every kind has its own name and the list cycles through all six
        for (int i = 0; i < kWidgetKindCount; i++)
            for (int j = i + 1; j < kWidgetKindCount; j++)
                CHECK(wcscmp(KindName((WidgetKind)i), KindName((WidgetKind)j)) != 0);

        CHECK(KindLayout(WidgetKind::ValuesGraph) == WidgetLayout::OneLine);
        CHECK(KindLayout(WidgetKind::ValuesOnly) == WidgetLayout::OneLine);
        CHECK(KindLayout(WidgetKind::TwoLinesGraph) == WidgetLayout::Stacked);
        CHECK(KindLayout(WidgetKind::TwoLines) == WidgetLayout::Stacked);
        CHECK(KindLayout(WidgetKind::GraphOnly) == WidgetLayout::OneLine);
        CHECK(KindLayout(WidgetKind::TopApp) == WidgetLayout::OneLine);
        CHECK(KindHasGraph(WidgetKind::ValuesGraph) && KindHasGraph(WidgetKind::TwoLinesGraph) && KindHasGraph(WidgetKind::GraphOnly));
        CHECK(!KindHasGraph(WidgetKind::ValuesOnly) && !KindHasGraph(WidgetKind::TwoLines) && !KindHasGraph(WidgetKind::TopApp));
        CHECK(KindFromLayout(WidgetLayout::OneLine) == WidgetKind::ValuesGraph);
        CHECK(KindFromLayout(WidgetLayout::Stacked) == WidgetKind::TwoLines);
        // fallback twins keep content, flip layout; single-layout kinds stay as they are
        CHECK(KindAltLayout(WidgetKind::ValuesGraph) == WidgetKind::TwoLinesGraph);
        CHECK(KindAltLayout(WidgetKind::TwoLinesGraph) == WidgetKind::ValuesGraph);
        CHECK(KindAltLayout(WidgetKind::ValuesOnly) == WidgetKind::TwoLines);
        CHECK(KindAltLayout(WidgetKind::TwoLines) == WidgetKind::ValuesOnly);
        CHECK(KindAltLayout(WidgetKind::GraphOnly) == WidgetKind::GraphOnly);
        CHECK(KindAltLayout(WidgetKind::TopApp) == WidgetKind::TopApp);
        for (int i = 0; i < kWidgetKindCount; i++) {
            const WidgetKind k = (WidgetKind)i;
            CHECK(KindLayout(KindAltLayout(k)) != KindLayout(k) || KindAltLayout(k) == k);
        }
    }

    // --- defaults + persistence of the kind ---
    {
        Settings def;
        CHECK(def.kind == WidgetKind::ValuesGraph);
        CHECK(def.layout == WidgetLayout::OneLine);
        // a clean store loads Values + graph by default
        ClearStubStorage();
        g_liveKind.store(-1); g_liveLayout.store(-1);
        LoadSettings();
        CHECK(GetSettings().kind == WidgetKind::ValuesGraph);
        CHECK(Wh_GetIntValue(L"LiveKind", -1) == -1);          // defaults are not written back

        // older build (LiveLayout only, no LiveKind): kind follows the stored layout
        ClearStubStorage();
        whstub::SetStrs()[L"Widget.Layout"] = L"oneLine"; Wh_SetStringValue(L"LastLayoutSetting", L"oneLine");
        Wh_SetIntValue(L"LiveLayout", 1);
        g_liveKind.store(-1); g_liveLayout.store(1);          // WhTool_ModInit read the old LiveLayout key
        LoadSettings();
        CHECK(GetSettings().layout == WidgetLayout::Stacked);
        CHECK(GetSettings().kind == WidgetKind::TwoLines);
        ClearStubStorage();
        whstub::SetStrs()[L"Widget.Layout"] = L"oneLine"; Wh_SetStringValue(L"LastLayoutSetting", L"oneLine");
        Wh_SetIntValue(L"LiveLayout", 0);
        g_liveKind.store(-1); g_liveLayout.store(-1);
        LoadSettings();
        CHECK(GetSettings().kind == WidgetKind::ValuesGraph);

        // stored LiveKind wins over the layout
        ClearStubStorage();
        whstub::SetStrs()[L"Widget.Layout"] = L"oneLine"; Wh_SetStringValue(L"LastLayoutSetting", L"oneLine");
        Wh_SetIntValue(L"LiveLayout", 0);
        Wh_SetIntValue(L"LiveKind", (int)WidgetKind::GraphOnly);
        g_liveKind.store(-1); g_liveLayout.store(-1);
        LoadSettings();
        CHECK(GetSettings().kind == WidgetKind::GraphOnly);
        ClearStubStorage();
        whstub::SetStrs()[L"Widget.Layout"] = L"oneLine"; Wh_SetStringValue(L"LastLayoutSetting", L"oneLine");
        Wh_SetIntValue(L"LiveLayout", 0);
        Wh_SetIntValue(L"LiveKind", (int)WidgetKind::TopApp);
        g_liveKind.store(-1); g_liveLayout.store(-1);
        LoadSettings();
        CHECK(GetSettings().kind == WidgetKind::TopApp);

        // invalid stored values fall back to the layout counterpart
        int bads[] = {-5, 6, 99, 1000};
        for (int bad : bads) {
            ClearStubStorage();
            whstub::SetStrs()[L"Widget.Layout"] = L"oneLine"; Wh_SetStringValue(L"LastLayoutSetting", L"oneLine");
            Wh_SetIntValue(L"LiveLayout", 0);
            Wh_SetIntValue(L"LiveKind", bad);
            g_liveKind.store(-1); g_liveLayout.store(-1);
            LoadSettings();
            CHECK(GetSettings().kind == WidgetKind::ValuesGraph);
        }

        // changing the schema layout setting in Windhawk switches kind to its layout counterpart
        ClearStubStorage();
        whstub::SetStrs()[L"Widget.Layout"] = L"oneLine"; Wh_SetStringValue(L"LastLayoutSetting", L"oneLine");
        Wh_SetIntValue(L"LiveLayout", 0);
        Wh_SetIntValue(L"LiveKind", (int)WidgetKind::GraphOnly);
        g_liveKind.store((int)WidgetKind::GraphOnly); g_liveLayout.store(-1);
        whstub::SetStrs()[L"Widget.Layout"] = L"stacked";
        LoadSettings();
        CHECK(GetSettings().layout == WidgetLayout::Stacked);
        CHECK(GetSettings().kind == WidgetKind::TwoLines);
        CHECK(Wh_GetIntValue(L"LiveKind", -1) == (int)WidgetKind::TwoLines);
        // and back to one line
        g_liveLayout.store(-1);
        whstub::SetStrs()[L"Widget.Layout"] = L"oneLine";
        LoadSettings();
        CHECK(GetSettings().kind == WidgetKind::ValuesGraph);
        CHECK(Wh_GetIntValue(L"LiveKind", -1) == (int)WidgetKind::ValuesGraph);

        // restore a clean store (including the schema string)
        ClearStubStorage();
        { std::lock_guard<std::mutex> l(whstub::Mx()); whstub::SetStrs().erase(L"Widget.Layout"); }
        g_liveKind.store(-1); g_liveLayout.store(-1);
        LoadSettings();
        CHECK(GetSettings().kind == WidgetKind::ValuesGraph);
    }

    // --- SetLiveKind / CycleWidgetKindDir / context-menu commands ---
    {
        ClearStubStorage();
        SetLiveKind(WidgetKind::TopApp);
        CHECK(GetSettings().kind == WidgetKind::TopApp && g_liveKind.load() == (int)WidgetKind::TopApp);
        CHECK(Wh_GetIntValue(L"LiveKind", -1) == (int)WidgetKind::TopApp);
        CHECK(GetSettings().layout == WidgetLayout::OneLine);
        SetLiveKind((WidgetKind)42);                          // clamped
        CHECK(GetSettings().kind == WidgetKind::TopApp);
        SetLiveKind((WidgetKind)-3);
        CHECK(GetSettings().kind == WidgetKind::ValuesGraph);
        SetLiveKind(WidgetKind::TwoLinesGraph);
        CHECK(GetSettings().layout == WidgetLayout::Stacked);
        SetLiveKind(WidgetKind::TwoLines);
        CHECK(GetSettings().layout == WidgetLayout::Stacked);

        // cycle forward through all six and wrap
        SetLiveKind(WidgetKind::ValuesGraph);
        const WidgetKind expectFwd[kWidgetKindCount] = {WidgetKind::ValuesOnly, WidgetKind::TwoLinesGraph,
            WidgetKind::TwoLines, WidgetKind::GraphOnly, WidgetKind::TopApp, WidgetKind::ValuesGraph};
        for (int i = 0; i < kWidgetKindCount; i++) {
            CycleWidgetKindDir(1);
            CHECK(GetSettings().kind == expectFwd[i]);
        }
        // cycle backward and wrap the other way
        CycleWidgetKindDir(-1);
        CHECK(GetSettings().kind == WidgetKind::TopApp);
        CycleWidgetKindDir(-1);
        CHECK(GetSettings().kind == WidgetKind::GraphOnly);
        CycleWidgetKind();
        CHECK(GetSettings().kind == WidgetKind::TopApp);
        CycleWidgetKind();
        CHECK(GetSettings().kind == WidgetKind::ValuesGraph);
        // a big step still stays inside the range
        SetLiveKind(WidgetKind::TwoLines);
        CycleWidgetKindDir(5);                                // only the direction counts: one step forward
        CHECK(GetSettings().kind == WidgetKind::GraphOnly);
        CycleWidgetKindDir(-11);                              // negative delta: one step back
        CHECK(GetSettings().kind == WidgetKind::TwoLines);

        // context-menu kind commands: IDM_KIND_BASE + i selects kind i
        for (int i = 0; i < kWidgetKindCount; i++) {
            HandleMenuCommand(nullptr, (UINT)(IDM_KIND_BASE + i));
            CHECK(GetSettings().kind == (WidgetKind)i);
            CHECK(Wh_GetIntValue(L"LiveKind", -1) == i);
            CHECK(g_liveKind.load() == i);
        }
        HandleMenuCommand(nullptr, (UINT)(IDM_KIND_BASE + kWidgetKindCount));   // out of range: no change
        CHECK(GetSettings().kind == WidgetKind::TopApp);
        // menu ids do not collide with the other commands
        CHECK(IDM_KIND_BASE > IDM_HIDE && IDM_KIND_BASE + kWidgetKindCount - 1 < IDM_SRC_ADAPTER_BASE);
        {
            const UINT reserved[] = {IDM_PAUSE, IDM_RESET_PLACEMENT, IDM_THEME_AUTO, IDM_THEME_DARK, IDM_THEME_LIGHT,
                                     IDM_EXPORT, IDM_RESET_TODAY, IDM_RESET_ALL, IDM_NET_SETTINGS, IDM_WH_SETTINGS,
                                     IDM_HIDE, IDM_SRC_AUTO, IDM_SRC_ALL};
            for (int k = 0; k < kWidgetKindCount; k++)
                for (UINT r : reserved)
                    CHECK((UINT)(IDM_KIND_BASE + k) != r && (UINT)(IDM_KIND_BASE + k) < IDM_SRC_ADAPTER_BASE);
        }
        SetLiveKind(WidgetKind::ValuesGraph);
    }

    // --- settings page: view choice cycles through all kinds both ways ---
    {
        PopupLayout L = BuildPopupLayoutFor(800, 656, 1.0f, (int)PopupTab::Today);
        auto findTarget = [](const SettingsLayout& SX, int target) {
            for (int i = 0; i < (int)SX.rows.size(); i++) if (SX.rows[i].target == target) return i;
            return -1;
        };
        auto hitFor = [](const SettingsLayout& SX, int row, int part) {
            for (const SetHit& h : SX.hits) if (h.row == row && h.part == part) return h;
            return SetHit{};
        };
        SetLiveKind(WidgetKind::ValuesGraph);
        for (int i = 0; i < kWidgetKindCount; i++) {
            SettingsLayout SX = BuildSettingsLayout(L, GetUiPrefs(), 0.0f);
            const int r = findTarget(SX, SET_W_KIND);
            CHECK(r >= 0);
            if (r < 0) break;
            CHECK(SX.rows[r].value == KindName(GetSettings().kind));
            const WidgetKind before = GetSettings().kind;
            HandleSettingsHit(nullptr, L, SX, hitFor(SX, r, 0), 0);
            CHECK(GetSettings().kind == (WidgetKind)(((int)before + 1) % kWidgetKindCount));
        }
        CHECK(GetSettings().kind == WidgetKind::ValuesGraph);
        // left half (part 1) goes back one kind and wraps
        {
            SettingsLayout SX = BuildSettingsLayout(L, GetUiPrefs(), 0.0f);
            const int r = findTarget(SX, SET_W_KIND);
            if (r >= 0) {
                HandleSettingsHit(nullptr, L, SX, hitFor(SX, r, 1), 0);
                CHECK(GetSettings().kind == WidgetKind::TopApp);
            }
        }
    }

    // --- BuildWidgetView per kind ---
    {
        Settings setBg = set;
        setBg.backgroundOpacity = 78;
        g_connected.store(true); g_paused.store(false);
        g_downSpeed.store(100000.0); g_upSpeed.store(20000.0);
        g_speedRunning.store(false); WidgetClearTestResultFlash();
        g_regionSweep.store(false); g_speedSweep.store(false); g_speedPhase.store(SPEED_IDLE);

        // active traffic: no state takes the pill over on its own; the kind decides the content
        WidgetView v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
        CHECK(v.state == WSTATE_ACTIVE && v.kind == WidgetKind::ValuesGraph);
        CHECK(v.rows.size() == 1 && v.graph && !v.graphMain);
        CHECK(v.rows[0].parts.size() >= 3);
        v = BuildWidgetView(setBg, WidgetKind::ValuesOnly, 1.0);
        CHECK(v.state == WSTATE_ACTIVE && v.rows.size() == 1 && !v.graph && !v.graphMain);
        v = BuildWidgetView(setBg, WidgetKind::TwoLines, 1.0);
        CHECK(v.state == WSTATE_ACTIVE && v.rows.size() == 2 && !v.graph && !v.graphMain);
        v = BuildWidgetView(setBg, WidgetKind::TwoLinesGraph, 1.0);
        CHECK(v.state == WSTATE_ACTIVE && v.rows.size() == 2 && v.graph && !v.graphMain);
        v = BuildWidgetView(setBg, WidgetKind::GraphOnly, 1.0);
        CHECK(v.state == WSTATE_ACTIVE && v.rows.empty() && v.graph && v.graphMain);
        CHECK(v.width > 1 && v.height > 1);
        const int graphOnlyW = v.width;

        // idle: same kind, no takeover, graph views keep their graph
        g_downSpeed.store(0.0); g_upSpeed.store(0.0);
        v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
        CHECK(v.state == WSTATE_IDLE && v.rows.size() == 1 && v.graph);
        v = BuildWidgetView(setBg, WidgetKind::TwoLinesGraph, 1.0);
        CHECK(v.state == WSTATE_IDLE && v.rows.size() == 2 && v.graph);
        v = BuildWidgetView(setBg, WidgetKind::GraphOnly, 1.0);
        CHECK(v.state == WSTATE_IDLE && v.rows.empty() && v.graph && v.graphMain && v.width == graphOnlyW);
        v = BuildWidgetView(setBg, WidgetKind::ValuesOnly, 1.0);
        CHECK(v.state == WSTATE_IDLE && v.rows.size() == 1 && !v.graph);

        // graph underlay needs no traffic samples; the view flags are pure kind decisions
        g_downSpeed.store(100000.0);

        // paused: pause glyph in front of the first row; Graph only gets its own glyph row
        g_paused.store(true);
        v = BuildWidgetView(setBg, WidgetKind::TwoLines, 1.0);
        CHECK(v.state == WSTATE_PAUSED && v.rows.size() == 2 && v.rows[0].parts[0].kind == 4);
        v = BuildWidgetView(setBg, WidgetKind::GraphOnly, 1.0);
        CHECK(v.state == WSTATE_PAUSED && v.rows.size() == 1 && v.rows[0].parts[0].kind == 4);
        g_paused.store(false);
        g_downSpeed.store(0.0); g_upSpeed.store(0.0);

        // Top app: busiest app + live rate from the app store; placeholder without traffic
        SYSTEMTIME st; GetLocalTime(&st);
        const int32_t today = LocalDayFromSystemTime(st);
        AppLiveSnap a; a.key = L"tnm-test-topapp.exe"; a.displayName = L"chrome"; a.procCount = 1; a.activeConns = 2;
        a.downBps = 4200000.0;
        g_appStore.UpdateTick({a}, today, st.wHour, false);
        v = BuildWidgetView(setBg, WidgetKind::TopApp, 1.0);
        CHECK(v.state == WSTATE_IDLE && v.rows.size() == 1 && !v.graph);
        if (v.rows.size() == 1 && !v.rows[0].parts.empty())
            CHECK(v.rows[0].parts[0].num == L"chrome  " + FormatSpeed(4200000.0, setBg, true));
        g_appStore.UpdateTick({}, today, st.wHour, false);
        v = BuildWidgetView(setBg, WidgetKind::TopApp, 1.0);
        CHECK(v.rows.size() == 1 && !v.rows[0].parts.empty() && v.rows[0].parts[0].num == L"No app traffic");
        // Top app keeps its label even while the adapter is offline? No: offline takes over.
        g_connected.store(false);
        v = BuildWidgetView(setBg, WidgetKind::TopApp, 1.0);
        CHECK(v.state == WSTATE_OFFLINE && v.rows.size() == 1 && v.rows[0].parts.size() == 2);
        g_connected.store(true);
        g_downSpeed.store(0.0); g_upSpeed.store(0.0);
    }

    // --- finished state: result flash shows the result, beats traffic, loses to test/pause/offline ---
    {
        Settings setBg = set;
        setBg.backgroundOpacity = 78;
        g_connected.store(true); g_paused.store(false); g_downSpeed.store(100000.0); g_upSpeed.store(0.0);
        g_speedRunning.store(false); g_regionSweep.store(false); g_speedSweep.store(false);
        WidgetArmTestResult(WRES_SPEED, L"\u2193 123 Mbps  \u2191 12.3 Mbps");
        WidgetView v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
        CHECK(v.state == WSTATE_RESULT && v.glyphStyle == WGLYPH_RESULT_OK);
        CHECK(!v.graph && v.rows.size() == 1 && v.rows[0].parts.size() == 2);
        if (v.rows.size() == 1 && v.rows[0].parts.size() == 2) {
            CHECK(v.rows[0].parts[0].kind == 4 && v.rows[0].parts[0].role == WGLYPH_RESULT_OK);
            CHECK(v.rows[0].parts[1].num == L"\u2193 123 Mbps  \u2191 12.3 Mbps");
        }
        CHECK(v.progress == -1.0f);
        // same takeover for every kind (even Graph only / Top app)
        v = BuildWidgetView(setBg, WidgetKind::GraphOnly, 1.0);
        CHECK(v.state == WSTATE_RESULT && !v.graph && v.rows.size() == 1 && v.rows[0].parts.size() == 2);
        v = BuildWidgetView(setBg, WidgetKind::TopApp, 1.0);
        CHECK(v.state == WSTATE_RESULT && v.rows.size() == 1 && v.rows[0].parts.size() == 2);
        // result beats lost when a job is running
        g_speedRunning.store(true);
        v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
        CHECK(v.state == WSTATE_SPEEDTEST);
        g_speedRunning.store(false);
        // paused wins over the result
        g_paused.store(true);
        v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
        CHECK(v.state == WSTATE_PAUSED && v.rows.size() == 1);
        g_paused.store(false);
        // offline wins over the result
        g_connected.store(false);
        v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
        CHECK(v.state == WSTATE_OFFLINE);
        g_connected.store(true);
        // a new job clears the flash (StartSpeedJob does this; helper is the same one)
        WidgetClearTestResultFlash();
        v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
        CHECK(v.state == WSTATE_ACTIVE && v.graph && v.rows[0].parts.size() >= 3);
        g_downSpeed.store(0.0);
    }

    // --- speed test status: "Testing N/10", "Pinging N/26", count only, stable width ---
    {
        Settings setBg = set;
        setBg.backgroundOpacity = 78;
        g_connected.store(true); g_paused.store(false); g_downSpeed.store(500000.0); g_upSpeed.store(0.0);
        WidgetClearTestResultFlash();
        g_speedRunning.store(true); g_speedPhase.store(SPEED_DOWNLOAD);
        g_speedPhaseStart.store(GetTickCount64() - 4500);
        g_speedPhaseBytes.store(47000000ULL);
        g_regionSweep.store(false); g_speedSweep.store(true);

        g_speedSweepPos.store(0);
        WidgetView v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
        CHECK(v.state == WSTATE_SPEEDTEST && v.rows.size() == 1 && v.rows[0].parts.size() == 3);
        if (v.rows.size() == 1 && v.rows[0].parts.size() == 3) {
            CHECK(v.rows[0].parts[0].kind == 4);
            CHECK(v.rows[0].parts[1].num == L"Testing 1/10");
            CHECK(v.rows[0].parts[2].num.empty() && v.rows[0].parts[2].unit.empty());   // no live Mbps
        }
        CHECK(!v.graph);
        CHECK(v.progress > 0.5f && v.progress < 0.7f);
        const int testW0 = v.width;
        for (int pos = 1; pos < kSpeedSourceCount; pos++) {
            g_speedSweepPos.store(pos);
            v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
            wchar_t want[32]; swprintf(want, 32, L"Testing %d/%d", pos + 1, kSpeedSourceCount);
            CHECK(v.state == WSTATE_SPEEDTEST && v.rows.size() == 1 && v.rows[0].parts.size() == 3);
            if (v.rows.size() == 1 && v.rows[0].parts.size() == 3) {
                CHECK(v.rows[0].parts[1].num == want);
                CHECK(v.rows[0].parts[2].num.empty());
            }
            CHECK(v.width == testW0);                         // pill never resizes while counting
        }
        g_speedSweepPos.store(kSpeedSourceCount + 5);         // clamped to the last tester
        v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
        if (v.rows.size() == 1 && v.rows[0].parts.size() == 3) CHECK(v.rows[0].parts[1].num == L"Testing 10/10");
        // a little tail traffic does not change the testing state
        g_upSpeed.store(50000.0);

        // region sweep of "Test all"
        g_speedSweep.store(false); g_regionSweep.store(true); g_speedPhase.store(SPEED_IDLE);
        g_speedSweepPos.store(0);
        g_latencyDone.store(0);
        v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
        CHECK(v.state == WSTATE_SPEEDTEST && v.progress == 0.0f);
        if (v.rows.size() == 1 && v.rows[0].parts.size() == 3) {
            CHECK(v.rows[0].parts[1].num == L"Pinging 0/26");
            CHECK(v.rows[0].parts[2].num.empty());
        }
        g_latencyDone.store(4);
        v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
        CHECK(v.state == WSTATE_SPEEDTEST && v.rows.size() == 1 && v.rows[0].parts.size() == 3);
        if (v.rows.size() == 1 && v.rows[0].parts.size() == 3) {
            CHECK(v.rows[0].parts[1].num == L"Pinging 4/26");
            CHECK(v.rows[0].parts[2].num.empty());
        }
        CHECK(fabs((double)v.progress - 4.0 / 26.0) < 0.001);
        CHECK(v.progress >= 0.0f && v.progress <= 1.0f);
        CHECK(v.width <= testW0);                             // "Pinging 26/26" fits the reserved label width
        g_latencyDone.store(kLatencyEndpointCount + 9);       // clamped to 26/26
        v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
        if (v.rows.size() == 1 && v.rows[0].parts.size() == 3) CHECK(v.rows[0].parts[1].num == L"Pinging 26/26");
        CHECK(v.progress == 1.0f);
        g_latencyDone.store(-3);                              // clamped to 0/26
        v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
        if (v.rows.size() == 1 && v.rows[0].parts.size() == 3) CHECK(v.rows[0].parts[1].num == L"Pinging 0/26");
        CHECK(v.progress == 0.0f);

        // speed test takes over every kind, including Graph only and Top app
        g_latencyDone.store(2);
        for (int k = 0; k < kWidgetKindCount; k++) {
            v = BuildWidgetView(setBg, (WidgetKind)k, 1.0);
            CHECK(v.state == WSTATE_SPEEDTEST && !v.graph && v.rows.size() == 1 && v.rows[0].parts.size() == 3);
            if (v.rows.size() == 1 && v.rows[0].parts.size() == 3) CHECK(v.rows[0].parts[1].num == L"Pinging 2/26");
        }

        // single test keeps the live Mbps phase status (unchanged from round 7)
        g_regionSweep.store(false); g_speedSweep.store(false); g_speedPhase.store(SPEED_DOWNLOAD);
        g_speedPhaseStart.store(GetTickCount64() - 4500);
        g_speedPhaseBytes.store(47000000ULL);
        v = BuildWidgetView(setBg, WidgetKind::ValuesGraph, 1.0);
        CHECK(v.state == WSTATE_SPEEDTEST && v.rows.size() == 1 && v.rows[0].parts.size() == 3);
        if (v.rows.size() == 1 && v.rows[0].parts.size() == 3) {
            CHECK(v.rows[0].parts[1].num == L"Download");
            CHECK(v.rows[0].parts[2].unit == L"Mbps" && !v.rows[0].parts[2].num.empty());
        }

        g_speedRunning.store(false); g_regionSweep.store(false); g_speedSweep.store(false);
        g_speedPhase.store(SPEED_IDLE); g_speedPhaseBytes.store(0); g_latencyDone.store(0); g_speedSweepPos.store(0);
        g_downSpeed.store(0.0); g_upSpeed.store(0.0);
    }

    // --- restore everything ---
    WidgetClearTestResultFlash();
    ClearStubStorage();
    g_liveKind.store((int)origSet.kind);
    SetLiveKind(origSet.kind);
    ApplyUiPrefs(origPrefs, false);
    g_connected.store(oConn); g_paused.store(oPaused); g_downSpeed.store(oDown); g_upSpeed.store(oUp);
    g_speedRunning.store(oRun); g_regionSweep.store(oRegion); g_speedSweep.store(oSweep);
    g_speedSweepPos.store(oSweepPos); g_latencyDone.store(oLatDone);
    g_speedPhase.store(oPhase); g_speedPhaseStart.store(oPhaseStart);
}
// ===========================================================================
// Round 10: Today tab Task Manager-style live throughput graph
// ===========================================================================
static void TestTodayGraphLayout(REAL W, REAL H, REAL s, const char* tag) {
    const std::wstring wtag(tag, tag + std::strlen(tag));
    PopupLayout L = BuildPopupLayoutFor(W, H, s, (int)PopupTab::Today);
    CHECKW(L.contentOk, wtag);
    if (!L.contentOk) return;
    // Round 16 flat throughput graph: 104..196px tall, labels in a 64px left gutter, the plot
    // flush with the card's right edge, a 34px legend row above and 22px time labels below.
    CHECKW(L.todayCard.Width > 200 * s && L.todayCard.Height >= 103.9f * s && L.todayCard.Height <= 196.1f * s, wtag);
    CHECKW(L.todayCard.X >= 0 && L.todayCard.GetRight() <= W + 0.5f, wtag);
    CHECKW(fabsf((L.todayPlot.X - L.todayCard.X) - 64 * s) < 0.05f, wtag);     // y-axis label gutter
    CHECKW(L.todayPlot.GetRight() <= L.todayCard.GetRight() + 0.5f && L.todayPlot.Width >= L.todayCard.Width * 0.85f, wtag);
    CHECKW(fabsf((L.todayPlot.Y - L.todayCard.Y) - 34 * s) < 0.05f, wtag);     // labels + range tabs row
    CHECKW(L.todayPlot.Height >= 48 * s, wtag);                                 // usable plot height at every size
    CHECKW(fabsf((L.todayCard.GetBottom() - L.todayPlot.GetBottom()) - 22 * s) < 0.05f, wtag);  // time labels
    // Hourly / Top Apps list card still sits below the graph with at least one full row.
    CHECKW(L.todayListCard.Y >= L.todayCard.GetBottom() + 4 * s, wtag);
    CHECKW(L.todayListCard.GetBottom() <= L.contentBottom + 0.5f, wtag);
    CHECKW(L.todayListView.Height >= 20 * s, wtag);
    CHECKW(L.todayListView.GetBottom() <= L.todayListCard.GetBottom() + 0.5f, wtag);
    // The sub-view switch stays clickable; the graph itself is not a button.
    POINT p0 = {(LONG)(L.todaySub0.X + L.todaySub0.Width / 2), (LONG)(L.todaySub0.Y + L.todaySub0.Height / 2)};
    POINT p1 = {(LONG)(L.todaySub1.X + L.todaySub1.Width / 2), (LONG)(L.todaySub1.Y + L.todaySub1.Height / 2)};
    POINT mid = {(LONG)(L.todayPlot.X + L.todayPlot.Width / 2), (LONG)(L.todayPlot.Y + L.todayPlot.Height / 2)};
    POINT leg = {(LONG)(L.todayCard.X + 30 * s), (LONG)(L.todayPlot.GetBottom() + 21 * s)};
    CHECKW(PopupHitTest(L, p0) == HIT_TODAY_SUB_0, wtag);
    CHECKW(PopupHitTest(L, p1) == HIT_TODAY_SUB_1, wtag);
    CHECKW(PopupHitTest(L, mid) == HIT_NONE, wtag);
    CHECKW(PopupHitTest(L, leg) == HIT_NONE, wtag);
}

static void TestRound10() {
    const Settings origSet = GetSettings();

    // --- axis ceiling: smallest 1-1.5-2-2.5-3-4-5-8 step above the peak, in the chosen unit ---
    {
        std::array<double, kThroughputSamples> d{}, u{};
        Settings set = origSet;
        set.speedUnit = SpeedUnit::Bytes; set.binaryUnits = true; set.decimals = -1;
        CHECK(ThroughputAxisMax(d, u, false, set) == 0.0);
        d[10] = 0.5; CHECK(ThroughputAxisMax(d, u, false, set) == 0.0);        // below 1 B/s: treated as idle
        d[10] = 500.0; CHECK(ThroughputAxisMax(d, u, false, set) == 500.0);
        CHECK(FormatSpeed(ThroughputAxisMax(d, u, false, set), set) == L"500 B/s");
        d[10] = 512000.0;                                                       // 500 KB/s (binary)
        CHECK(ThroughputAxisMax(d, u, false, set) == 512000.0);
        CHECK(FormatSpeed(ThroughputAxisMax(d, u, false, set), set) == L"500 KB/s");
        // the ceiling is never below the peak and never more than ~1.7x above it
        for (double peak : {1.5, 2.0, 7.0, 999.0, 1024.0, 1025.0, 150000.0, 1234567.0, 987654321.0}) {
            d[10] = peak;
            const double ax = ThroughputAxisMax(d, u, false, set);
            CHECK(ax >= peak - 1e-6 && ax <= peak * 1.7);
        }
        // send samples set the scale too unless the stream is combined
        d[10] = 512000.0; u[20] = 2000000.0;
        const double both = ThroughputAxisMax(d, u, false, set);
        CHECK(both >= 2000000.0 && both > 512000.0);
        CHECK(ThroughputAxisMax(d, u, true, set) == 512000.0);                 // combined ignores send
        // decimal bytes
        set.binaryUnits = false; d[10] = 500000.0; u = {};
        CHECK(ThroughputAxisMax(d, u, false, set) == 500000.0);
        CHECK(FormatSpeed(ThroughputAxisMax(d, u, false, set), set) == L"500 KB/s");
        // bits (decimal): 1,000,000 B/s = 8 Mbps
        set.speedUnit = SpeedUnit::Bits; d[10] = 1000000.0;
        CHECK(ThroughputAxisMax(d, u, false, set) == 1000000.0);
        CHECK(FormatSpeed(ThroughputAxisMax(d, u, false, set), set) == L"8.00 Mbps");
        // garbage samples are ignored
        set.speedUnit = SpeedUnit::Bytes; set.binaryUnits = true; set.decimals = -1;
        u = {}; d = {};
        d[3] = std::nan(""); u[4] = -100.0;
        CHECK(ThroughputAxisMax(d, u, false, set) == 0.0);
        d[5] = 4096.0; d[6] = HUGE_VAL;
        CHECK(ThroughputAxisMax(d, u, false, set) == 4096.0);
        CHECK(FormatSpeed(ThroughputAxisMax(d, u, false, set), set) == L"4.00 KB/s");
    }

    // --- 1-second buckets folded from time-weighted worker ticks ---
    {
        const bool oPaused = g_paused.load();
        ResetThroughputHistory();
        g_paused.store(false);
        LiveInfo z = GetLiveInfo();
        bool allZero = true;
        for (int i = 0; i < kThroughputSamples; i++) if (z.tputDown[i] != 0.0 || z.tputUp[i] != 0.0) allZero = false;
        CHECK(allZero);
        PushThroughputTick(1000.0, 200.0, 0);                                   // no elapsed time: ignored
        z = GetLiveInfo();
        CHECK(z.tputDown[kThroughputSamples - 1] == 0.0);
        PushThroughputTick(1000.0, 200.0, 1000);                                // one clean second
        z = GetLiveInfo();
        CHECK(z.tputDown[kThroughputSamples - 1] == 1000.0 && z.tputUp[kThroughputSamples - 1] == 200.0);
        CHECK(z.tputDown[kThroughputSamples - 2] == 0.0);
        // 1.5 s tick at 600 B/s = one 600 sample + 500 ms carried over; a 0.5 s tick at 300 B/s makes 450
        PushThroughputTick(600.0, 0.0, 1500);
        PushThroughputTick(300.0, 150.0, 500);
        z = GetLiveInfo();
        CHECK(z.tputDown[kThroughputSamples - 1] == 450.0 && z.tputUp[kThroughputSamples - 1] == 75.0);
        CHECK(z.tputDown[kThroughputSamples - 2] == 600.0);
        // partial ticks below one second only accumulate; the sample lands when they add up to 1000 ms
        PushThroughputTick(800.0, 40.0, 400);
        PushThroughputTick(800.0, 40.0, 400);
        z = GetLiveInfo();
        CHECK(z.tputDown[kThroughputSamples - 1] == 450.0);
        PushThroughputTick(800.0, 40.0, 200);
        z = GetLiveInfo();
        CHECK(z.tputDown[kThroughputSamples - 1] == 800.0 && z.tputUp[kThroughputSamples - 1] == 40.0);
        // negative rates clamp to zero
        PushThroughputTick(-500.0, -100.0, 1000);
        z = GetLiveInfo();
        CHECK(z.tputDown[kThroughputSamples - 1] == 0.0 && z.tputUp[kThroughputSamples - 1] == 0.0);
        // the ring keeps the newest 60 seconds, oldest first
        ResetThroughputHistory();
        for (int k = 1; k <= 75; k++) PushThroughputTick((double)k, (double)k * 0.5, 1000);
        z = GetLiveInfo();
        bool ringOk = true;
        for (int i = 0; i < kThroughputSamples; i++) {
            if (z.tputDown[i] != (double)(16 + i)) ringOk = false;
            if (z.tputUp[i] != (double)(16 + i) * 0.5) ringOk = false;
        }
        CHECK(ringOk);
        // reset clears the live history
        ResetThroughputHistory();
        z = GetLiveInfo();
        bool cleared = true;
        for (int i = 0; i < kThroughputSamples; i++) if (z.tputDown[i] != 0.0 || z.tputUp[i] != 0.0) cleared = false;
        CHECK(cleared);
        // paused: values and graph are frozen at the last measurement, not zeroed
        PushThroughputTick(1234.0, 4321.0, 1000);
        g_downSpeed.store(1234.0); g_upSpeed.store(4321.0);
        g_paused.store(true);
        z = GetLiveInfo();
        CHECK(z.downBps == 1234.0 && z.upBps == 4321.0);
        CHECK(z.tputDown[kThroughputSamples - 1] == 1234.0 && z.tputUp[kThroughputSamples - 1] == 4321.0);
        bool restZero = true;
        for (int i = 0; i < kThroughputSamples - 1; i++) if (z.tputDown[i] != 0.0 || z.tputUp[i] != 0.0) restZero = false;
        CHECK(restZero);
        g_downSpeed.store(0.0); g_upSpeed.store(0.0);
        g_paused.store(oPaused);
        ResetThroughputHistory();
    }

    // --- per-second top apps behind the hover card ---
    {
        const bool oPaused = g_paused.load();
        g_paused.store(false);
        ResetThroughputHistory();
        auto snap = [](const wchar_t* key, const wchar_t* name, bool svc, double downBps, double upBps) {
            AppLiveSnap s; s.key = key; s.displayName = name; s.isService = svc; s.downBps = downBps; s.upBps = upBps; return s;
        };
        auto approx = [](double a, double b) { return fabs(a - b) < 0.01; };

        // a second with no per-app snaps (tracking off / no data) keeps the list empty
        PushThroughputTick(1000.0, 100.0, 1000);
        LiveInfo z = GetLiveInfo();
        CHECK(z.tputApps[kThroughputSamples - 1].count == 0);

        // one second fed by two 500 ms ticks: the list appears only when the second closes, and
        // each app's rate is its average over the second
        const std::vector<AppLiveSnap> t1 = {
            snap(L"app:chrome.exe", L"Google Chrome", false, 60000.0, 2000.0),
            snap(L"app:msedge.exe", L"Microsoft Edge", false, 1000.0, 500.0),
        };
        const std::vector<AppLiveSnap> t2 = {
            snap(L"app:chrome.exe", L"Google Chrome", false, 40000.0, 8000.0),
            snap(L"app:msedge.exe", L"Microsoft Edge", false, 3000.0, 500.0),
            snap(L"svc:wuauserv", L"Windows Update", true, 0.0, 9000.0),
            snap(L"app:idle.exe", L"Idle App", false, 0.0, 0.0),
        };
        PushThroughputTick(105000.0, 20000.0, 500, t1);
        z = GetLiveInfo();
        CHECK(z.tputApps[kThroughputSamples - 1].count == 0);
        CHECK(approx(z.tputDown[kThroughputSamples - 1], 1000.0));       // previous second untouched
        PushThroughputTick(95000.0, 10000.0, 500, t2);
        z = GetLiveInfo();
        {
            const TputSecondApps& a = z.tputApps[kThroughputSamples - 1];
            CHECK(a.count == 3);                                       // Idle App (zero rate) is not listed
            if (a.count == 3) {
                // ranked by total rate over the full second: Chrome 50k+5k,
                // Windows Update 4.5k (send only, half a second), Edge 2k+0.5k
                CHECK(a.apps[0].name == L"Google Chrome" && !a.apps[0].isService);
                CHECK(approx(a.apps[0].downBps, 50000.0) && approx(a.apps[0].upBps, 5000.0));
                CHECK(a.apps[1].name == L"Windows Update" && a.apps[1].isService);
                CHECK(approx(a.apps[1].downBps, 0.0) && approx(a.apps[1].upBps, 4500.0));
                CHECK(a.apps[2].name == L"Microsoft Edge" && !a.apps[2].isService);
                CHECK(approx(a.apps[2].downBps, 2000.0) && approx(a.apps[2].upBps, 500.0));
            }
            CHECK(approx(z.tputDown[kThroughputSamples - 1], 100000.0) && approx(z.tputDown[kThroughputSamples - 2], 1000.0));
        }
        // the list belongs to that one second: the earlier second stays empty
        CHECK(z.tputApps[kThroughputSamples - 2].count == 0);

        // only the top 3 are kept when more apps move data; ties sort by name for a stable order
        PushThroughputTick(50000.0, 0.0, 1000, {
            snap(L"app:a", L"Alpha", false, 100.0, 0.0),
            snap(L"app:b", L"Bravo", false, 5000.0, 0.0),
            snap(L"app:c", L"Charlie", false, 300.0, 0.0),
            snap(L"app:d", L"Delta", false, 900.0, 0.0),
            snap(L"app:e", L"Echo", false, 700.0, 0.0),
        });
        z = GetLiveInfo();
        {
            const TputSecondApps& a = z.tputApps[kThroughputSamples - 1];
            CHECK(a.count == 3);
            if (a.count == 3) {
                CHECK(a.apps[0].name == L"Bravo" && approx(a.apps[0].downBps, 5000.0));
                CHECK(a.apps[1].name == L"Delta" && approx(a.apps[1].downBps, 900.0));
                CHECK(a.apps[2].name == L"Echo" && approx(a.apps[2].downBps, 700.0));
            }
        }
        PushThroughputTick(50000.0, 0.0, 1000, {snap(L"x1", L"Same B", false, 100.0, 0.0), snap(L"x2", L"Same A", false, 100.0, 0.0)});
        z = GetLiveInfo();
        {
            const TputSecondApps& a = z.tputApps[kThroughputSamples - 1];
            CHECK(a.count == 2 && a.apps[0].name == L"Same A" && a.apps[1].name == L"Same B");
        }

        // a 1.5 s tick carries its unfinished half second into the next sample
        ResetThroughputHistory();
        PushThroughputTick(3000.0, 0.0, 1500, {snap(L"app:long", L"Long Tick App", false, 3000.0, 0.0)});
        z = GetLiveInfo();
        {
            const TputSecondApps& a = z.tputApps[kThroughputSamples - 1];
            CHECK(a.count == 1 && a.apps[0].name == L"Long Tick App" && approx(a.apps[0].downBps, 3000.0));
        }
        PushThroughputTick(1000.0, 0.0, 500, {snap(L"app:next", L"Next App", false, 1000.0, 0.0)});
        z = GetLiveInfo();
        {
            const TputSecondApps& a = z.tputApps[kThroughputSamples - 1];
            CHECK(a.count == 2);
            if (a.count == 2) {
                // both averaged over the full second: Long Tick App 1500, Next App 500
                CHECK(a.apps[0].name == L"Long Tick App" && approx(a.apps[0].downBps, 1500.0));
                CHECK(a.apps[1].name == L"Next App" && approx(a.apps[1].downBps, 500.0));
            }
        }

        // ring alignment: after 75 seconds the lists still line up with their own second
        ResetThroughputHistory();
        for (int k = 1; k <= 75; k++) {
            const std::wstring nm = L"App " + std::to_wstring(k);
            PushThroughputTick((double)k * 100.0, 0.0, 1000, {snap((L"app:" + std::to_wstring(k)).c_str(), nm.c_str(), false, (double)k * 100.0, 0.0)});
        }
        z = GetLiveInfo();
        bool aligned = true;
        for (int i = 0; i < kThroughputSamples; i++) {
            const int k = 16 + i;
            const TputSecondApps& a = z.tputApps[i];
            if (a.count != 1 || a.apps[0].name != (L"App " + std::to_wstring(k)) || !approx(a.apps[0].downBps, (double)k * 100.0)) aligned = false;
            if (!approx(z.tputDown[i], (double)k * 100.0)) aligned = false;
        }
        CHECK(aligned);

        // paused: the hover card stays frozen with the graph (last apps of each second remain)
        g_paused.store(true);
        z = GetLiveInfo();
        bool pausedKept = true;
        for (int i = 0; i < kThroughputSamples; i++) {
            const int k = 16 + i;
            const TputSecondApps& a = z.tputApps[i];
            if (a.count != 1 || a.apps[0].name != (L"App " + std::to_wstring(k)) || !approx(a.apps[0].downBps, (double)k * 100.0)) pausedKept = false;
        }
        CHECK(pausedKept);
        g_paused.store(oPaused);

        // reset clears the per-second app lists too
        ResetThroughputHistory();
        z = GetLiveInfo();
        bool resetEmpty = true;
        for (int i = 0; i < kThroughputSamples; i++) if (z.tputApps[i].count != 0) resetEmpty = false;
        CHECK(resetEmpty);
    }

    // --- Today layout across window sizes and text scales ---
    {
        const int oldScale = g_textScalePct.load();
        const PopupTab oldTab = g_tab;
        const bool oConn = g_connected.load(), oCombined = g_combined.load();
        const int oSub = g_todaySubView;
        g_connected.store(true); g_combined.store(false);
        g_tab = PopupTab::Today;
        g_todaySubView = 0;
        g_animEnabledA.store(1); g_animTabsA.store(1);
        g_textScalePct.store(115);
        TestTodayGraphLayout(814, 670, 1.0f, "today default 814x670@1.0");
        TestTodayGraphLayout(560, 500, 1.0f, "today min 560x500@1.0");
        TestTodayGraphLayout(1018, 838, 1.25f, "today scaled 1018x838@1.25");
        TestTodayGraphLayout(700, 500, 1.0f, "today minH 700x500@1.0");
        TestTodayGraphLayout(560, 760, 1.0f, "today narrow 560x760@1.0");
        g_textScalePct.store(150);
        TestTodayGraphLayout(814, 670, 1.0f, "today text150 814x670@1.0");
        TestTodayGraphLayout(560, 500, 1.0f, "today text150 560x500@1.0");
        g_textScalePct.store(115);
        // combined stream: two stat cards and a single solid line, layout still valid
        g_combined.store(true);
        PopupLayout LC = BuildPopupLayoutFor(814, 670, 1.0f, (int)PopupTab::Today);
        CHECK(LC.contentOk && LC.stats[0].Width > 0 && LC.stats[1].Width > 0 && LC.todayPlot.Height >= 60.0f);
        g_combined.store(false);
        // Top Apps sub-view keeps a usable list under the graph card at the minimum size
        g_todaySubView = 1;
        PopupLayout LA = BuildPopupLayoutFor(560, 500, 1.0f, (int)PopupTab::Today);
        // Round 16 at the minimum window: the compact 104px graph leaves room for one 48px table row.
        CHECK(LA.contentOk && LA.todayListView.Height >= TodayAppRowH(1.0f) - 0.5f && LA.todayPlot.Height >= 48.0f);
        g_todaySubView = oSub;
        g_connected.store(oConn); g_combined.store(oCombined); g_tab = oldTab;
        g_textScalePct.store(oldScale);
    }

    // --- drawing smoke test on a real GDI+ bitmap: no crash, returned ceiling matches helper ---
    {
        Bitmap bmp(640, 360, PixelFormat32bppPARGB);
        Graphics g(&bmp);
        if (g.GetLastStatus() == Ok) {
            Settings set = origSet;
            Palette pal = MakePalette(set);
            PopupFonts F(EffectiveFontFamily(set), EffectiveDisplayFamily(set), 1.0f, 1.15f);
            const RectF plot(20, 60, 600, 180);
            std::array<double, kThroughputSamples> d{}, u{};
            CHECK(DrawThroughputGraph(g, plot, d, u, false, -1, 0.0f, pal, F, set, 1.0f) == 0.0);
            for (int i = 0; i < kThroughputSamples; i++) { d[i] = (i % 7) * 90000.0; u[i] = (i % 5) * 20000.0; }
            d[33] = 512000.0; u[44] = 300000.0;
            const double ax = DrawThroughputGraph(g, plot, d, u, false, 33, 1.0f, pal, F, set, 1.0f);
            CHECK(ax == ThroughputAxisMax(d, u, false, set) && ax >= 512000.0);
            CHECK(DrawThroughputGraph(g, plot, d, u, true, 59, 0.5f, pal, F, set, 1.0f) == ThroughputAxisMax(d, u, true, set));
            DrawThroughputLegend(g, 20, 260, false, pal, F, 1.0f);
            DrawThroughputLegend(g, 20, 280, true, pal, F, 1.0f);
            DrawRateHoverTip(g, RectF(20, 40, 600, 220), 300, 200, 1.0f, L"-26 s", 123456.0, 7890.0, false, pal, F, set, 1.0f);
            DrawRateHoverTip(g, RectF(20, 40, 600, 220), 300, 200, 1.0f, L"Now", 123456.0, 0.0, true, pal, F, set, 1.0f);
            // hover card with top apps (3 rows) and with a single app row; combined and separate
            TputSecondApps apps;
            apps.count = 3;
            apps.apps[0].name = L"Google Chrome"; apps.apps[0].downBps = 420000.0; apps.apps[0].upBps = 18000.0;
            apps.apps[1].name = L"Windows Update"; apps.apps[1].isService = true; apps.apps[1].upBps = 95000.0;
            apps.apps[2].name = L"svchost.exe (very long process name that must ellipsize cleanly)"; apps.apps[2].downBps = 2048.0;
            DrawRateHoverTip(g, RectF(20, 40, 600, 220), 300, 200, 1.0f, L"-26 s", 512345.0, 113000.0, false, pal, F, set, 1.0f, &apps);
            DrawRateHoverTip(g, RectF(20, 40, 600, 220), 90, 200, 1.0f, L"Now", 512345.0, 0.0, true, pal, F, set, 1.0f, &apps);
            DrawRateHoverTip(g, RectF(20, 40, 600, 220), 560, 200, 1.0f, L"-59 s", 512345.0, 113000.0, false, pal, F, set, 1.0f, &apps);
            TputSecondApps one; one.count = 1; one.apps[0].name = L"One App"; one.apps[0].downBps = 1000.0;
            DrawRateHoverTip(g, RectF(20, 40, 600, 220), 300, 200, 0.5f, L"-1 s", 1000.0, 0.0, false, pal, F, set, 1.0f, &one);
            TputSecondApps empty; empty.count = 0;
            DrawRateHoverTip(g, RectF(20, 40, 600, 220), 300, 200, 1.0f, L"-2 s", 0.0, 0.0, false, pal, F, set, 1.0f, &empty);
            // tiny / empty rects never draw or crash, but still report the ceiling
            CHECK(DrawThroughputGraph(g, RectF(0, 0, 4, 4), d, u, false, -1, 0.0f, pal, F, set, 1.0f) == ThroughputAxisMax(d, u, false, set));
            DrawThroughputLegend(g, 0, 0, false, pal, F, 1.0f);
            DrawRateHoverTip(g, RectF(0, 0, 0, 0), 0, 0, 0.0f, L"", 1000.0, 1000.0, false, pal, F, set, 1.0f);
            CHECK(bmp.GetLastStatus() == Ok);
        }
    }

    // --- hover card placement: floats directly ABOVE the pointer, centred on its x, so neither
    //     the cursor nor the hovered second is covered; clamped to the card's sides and content top ---
    {
        Settings set = origSet;
        Palette pal = MakePalette(set);
        PopupFonts F(EffectiveFontFamily(set), EffectiveDisplayFamily(set), 1.0f, 1.15f);
        const RectF panel(20, 40, 600, 260);
        auto isBg = [&](const Color& c) {
            return c.GetA() == 255 && c.GetR() == pal.tooltipBg.GetR() && c.GetG() == pal.tooltipBg.GetG() && c.GetB() == pal.tooltipBg.GetB();
        };
        auto pixelIs = [&](Bitmap& bmp, int x, int y, bool wantCard, const char* name) {
            Color c(0, 0, 0, 0);
            bmp.GetPixel(x, y, &c);
            const bool ok = wantCard ? isBg(c) : (c.GetA() == 0);
            if (!ok) printf("  -> pixel (%d,%d) a=%u rgb=%u,%u,%u bg=%u,%u,%u\n", x, y, c.GetA(), c.GetR(), c.GetG(), c.GetB(),
                            pal.tooltipBg.GetR(), pal.tooltipBg.GetG(), pal.tooltipBg.GetB());
            Check(ok, name);
        };
        {   // plain rate card (196 x 54): cursor (320, 220) -> card spans y 154..208, x 222..418
            Bitmap bmp(640, 360, PixelFormat32bppPARGB);
            Graphics g(&bmp);
            if (g.GetLastStatus() == Ok) {
                g.Clear(Color(0, 0, 0, 0));
                DrawRateHoverTip(g, panel, 320, 220, 1.0f, L"Now", 123456.0, 7890.0, false, pal, F, set, 1.0f, nullptr, 0.0f);
                g.Flush();
                pixelIs(bmp, 320, 160, true, "tip plain: card sits above the cursor");
                pixelIs(bmp, 320, 214, false, "tip plain: gap between card bottom and cursor stays clear");
                pixelIs(bmp, 320, 220, false, "tip plain: the cursor itself is not under the card");
                pixelIs(bmp, 320, 300, false, "tip plain: nothing drawn below the cursor");
                pixelIs(bmp, 320, 148, false, "tip plain: card bottom edge stops 12 px above the cursor");
            }
        }
        {   // card with three app rows (204 x 119): cursor (320, 300) -> spans y 169..288, x 218..422
            Bitmap bmp(640, 360, PixelFormat32bppPARGB);
            Graphics g(&bmp);
            if (g.GetLastStatus() == Ok) {
                g.Clear(Color(0, 0, 0, 0));
                TputSecondApps apps; apps.count = 3;
                apps.apps[0].name = L"Google Chrome"; apps.apps[0].downBps = 420000.0;
                apps.apps[1].name = L"Windows Update"; apps.apps[1].upBps = 95000.0;
                apps.apps[2].name = L"svchost.exe"; apps.apps[2].downBps = 2048.0;
                DrawRateHoverTip(g, panel, 320, 300, 1.0f, L"-7 s", 512345.0, 113000.0, false, pal, F, set, 1.0f, &apps, 0.0f);
                g.Flush();
                pixelIs(bmp, 412, 180, true, "tip apps: card sits above the cursor");
                pixelIs(bmp, 412, 250, true, "tip apps: app rows are part of the same card");
                pixelIs(bmp, 320, 293, false, "tip apps: gap above the cursor stays clear");
                pixelIs(bmp, 320, 320, false, "tip apps: nothing drawn below the cursor");
            }
        }
        {   // sides clamp to the today card, and the top never crosses the tab content top
            Bitmap bmp(640, 360, PixelFormat32bppPARGB);
            Graphics g(&bmp);
            if (g.GetLastStatus() == Ok) {
                g.Clear(Color(0, 0, 0, 0));
                DrawRateHoverTip(g, panel, 22, 220, 1.0f, L"Now", 123456.0, 7890.0, false, pal, F, set, 1.0f, nullptr, 0.0f);
                g.Flush();
                pixelIs(bmp, 30, 180, true, "tip left clamp: card kept inside the panel's left edge");
                pixelIs(bmp, 12, 180, false, "tip left clamp: nothing outside the panel's left edge");
                g.Clear(Color(0, 0, 0, 0));
                DrawRateHoverTip(g, panel, 618, 220, 1.0f, L"Now", 123456.0, 7890.0, false, pal, F, set, 1.0f, nullptr, 0.0f);
                g.Flush();
                pixelIs(bmp, 470, 163, true, "tip right clamp: card kept inside the panel's right edge");
                pixelIs(bmp, 616, 163, false, "tip right clamp: nothing outside the panel's right edge");
                g.Clear(Color(0, 0, 0, 0));
                DrawRateHoverTip(g, panel, 320, 100, 1.0f, L"Now", 123456.0, 7890.0, false, pal, F, set, 1.0f, nullptr, 80.0f);
                g.Flush();
                pixelIs(bmp, 320, 90, true, "tip top limit: card pushed down to the content top");
                pixelIs(bmp, 320, 60, false, "tip top limit: nothing above the content top");
                g.Clear(Color(0, 0, 0, 0));
                DrawRateHoverTip(g, panel, 320, 220, 0.0f, L"Now", 123456.0, 7890.0, false, pal, F, set, 1.0f, nullptr, 0.0f);
                g.Flush();
                pixelIs(bmp, 320, 180, false, "tip: fully faded card draws nothing");
            }
        }
    }
}

static void TestRound11() {
    const Settings origSet = GetSettings();
    const UiPrefs origPrefs = GetUiPrefs();
    const PopupTab oldTab = g_tab;
    const int oldTodayRange = g_todayRange, oldTodaySub = g_todaySubView, oldSpeedSub = g_speedSubView, oldMonthlySub = g_monthlySubView;
    const int oldTrend = g_appTrendDays, oldPinned = g_pinnedBucket, oldKb = g_kbFocus, oldEdit = g_setEdit;
    const std::wstring oldSel = g_selectedAppKey, oldSearch = g_setSearch, oldEditBuf = g_setEditBuf;
    const float oldSetScroll = g_anim.scrollSettings, oldTargetSetScroll = g_anim.targetScrollSettings, oldScrollHist = g_anim.scrollSpeedHist, oldTargetHist = g_anim.targetScrollSpeedHist;
    const bool oldSettings = g_showSettings;
    auto mkRes = [](int idx, double down, double up, double lat) {
        SpeedResult r;
        r.valid = true; r.id = kSpeedSources[idx].id; r.whenUnix = 1766200000ULL + (uint64_t)idx * 60ULL;
        r.downMbps = down; r.upMbps = up; r.latencyMs = lat; r.jitterMs = 1.0; r.downMB = 8.0; r.upMB = 2.0;
        r.seconds = 5.0; r.connections = 4;
        return r;
    };
    auto hitAt = [](const RectF& r) { POINT p{(LONG)(r.X + r.Width / 2), (LONG)(r.Y + r.Height / 2)}; return p; };

    // --- speed-test history: append, cap, persist, reload, clear-only-history ---
    {
        ResetSpeedState();
        ClearStubStorage();
        CHECK(kSpeedHistoryMax == 60);
        CHECK(SpeedGetHistory().empty());
        SpeedStoreTesterResult(1, mkRes(1, 50.0, 10.0, 12.0), true);
        SpeedStoreTesterResult(3, mkRes(3, 120.0, 20.0, 9.0), true);
        SpeedStoreTesterResult(5, mkRes(5, 80.0, 0.0, 15.0), true);
        std::vector<SpeedResult> h = SpeedGetHistory();
        CHECK(h.size() == 3);
        if (h.size() == 3) {
            CHECK(h[0].downMbps == 50.0 && h[1].downMbps == 120.0 && h[2].downMbps == 80.0);   // oldest first
            CHECK(h[0].id == kSpeedSources[1].id && h[1].id == kSpeedSources[3].id && h[2].id == kSpeedSources[5].id);
            CHECK(h[2].upMbps == 0.0 && h[2].upMB == 2.0);
        }
        std::wstring stored = ReadStoredValue(L"UI.SpeedHistory");
        CHECK(CountChar(stored, L'\n') == 3 && SpeedSplitLines(stored).size() == 3);   // one saved line per measurement
        // failed / canceled / out-of-range stores are not appended
        SpeedResult canc = mkRes(3, 999.0, 50.0, 5.0); canc.canceled = true;
        SpeedStoreTesterResult(3, canc, true);
        SpeedStoreTesterResult(3, mkRes(3, 999.0, 50.0, 5.0), false);
        SpeedStoreTesterResult(-1, mkRes(3, 999.0, 50.0, 5.0), true);
        SpeedStoreTesterResult(kSpeedSourceCount, mkRes(3, 999.0, 50.0, 5.0), true);
        CHECK(SpeedGetHistory().size() == 3);
        // the ring keeps the newest kSpeedHistoryMax entries and drops the oldest
        for (int i = 0; i < 70; i++) SpeedStoreTesterResult(i % kSpeedSourceCount, mkRes(i % kSpeedSourceCount, 10.0 + (double)i, 5.0, 10.0), true);
        h = SpeedGetHistory();
        CHECK((int)h.size() == kSpeedHistoryMax);
        if (!h.empty()) CHECK(h.front().downMbps == 20.0 && h.back().downMbps == 79.0);   // i = 10 .. 69 of the loop
        stored = ReadStoredValue(L"UI.SpeedHistory");
        CHECK(SpeedSplitLines(stored).size() == (size_t)kSpeedHistoryMax);
        // saved history reloads in order and trims an over-long stored list to the cap
        SpeedLoadSaved();
        h = SpeedGetHistory();
        CHECK((int)h.size() == kSpeedHistoryMax);
        if ((int)h.size() == kSpeedHistoryMax) CHECK(h.front().downMbps == 20.0 && h.back().downMbps == 79.0);
        {
            std::vector<SpeedResult> big;
            for (int i = 0; i < 70; i++) big.push_back(mkRes(i % kSpeedSourceCount, 200.0 + (double)i, 5.0, 8.0));
            Wh_SetStringValue(L"UI.SpeedHistory", SerializeTesterResults(big).c_str());
        }
        SpeedLoadSaved();
        h = SpeedGetHistory();
        CHECK((int)h.size() == kSpeedHistoryMax);
        if ((int)h.size() == kSpeedHistoryMax) CHECK(h.front().downMbps == 210.0 && h.back().downMbps == 269.0);

        // axis ceiling in Mbps: smallest 1-1.5-2-2.5-3-4-5-8 x 10^n step at or above the peak
        CHECK(SpeedHistoryAxisMax(0.0) == 0.0 && SpeedHistoryAxisMax(-5.0) == 0.0 && SpeedHistoryAxisMax(NAN) == 0.0);
        CHECK(SpeedHistoryAxisMax(0.0004) == 0.0 && SpeedHistoryAxisMax(0.0005) == 0.0 && SpeedHistoryAxisMax(0.0006) == 0.001);
        CHECK(SpeedHistoryAxisMax(0.5) == 0.5 && SpeedHistoryAxisMax(0.8) == 0.8 && SpeedHistoryAxisMax(1.0) == 1.0 && SpeedHistoryAxisMax(1.2) == 1.5);
        CHECK(SpeedHistoryAxisMax(1.6) == 2.0 && SpeedHistoryAxisMax(2.5) == 2.5 && SpeedHistoryAxisMax(3.1) == 4.0);
        CHECK(SpeedHistoryAxisMax(9.0) == 10.0 && SpeedHistoryAxisMax(95.0) == 100.0 && SpeedHistoryAxisMax(880.0) == 1000.0 && SpeedHistoryAxisMax(1000.0) == 1000.0);

        // drawing smoke on a real GDI+ bitmap
        {
            Bitmap bmp(640, 360, PixelFormat32bppPARGB);
            Graphics g(&bmp);
            if (g.GetLastStatus() == Ok) {
                Settings set = origSet; Palette pal = MakePalette(set);
                PopupFonts F(EffectiveFontFamily(set), EffectiveDisplayFamily(set), 1.0f, 1.15f);
                const RectF area(20, 30, 560, 112);
                Color c;
                g.Clear(Color(0, 0, 0, 0));
                DrawSpeedHistoryChart(g, area, {}, pal, F, 1.0f);
                g.Flush(); bmp.GetPixel(300, 80, &c); CHECK(c.GetA() == 0);
                DrawSpeedHistoryChart(g, RectF(20, 30, 30, 112), h, pal, F, 1.0f);
                g.Flush(); bmp.GetPixel(300, 80, &c); CHECK(c.GetA() == 0);
                DrawSpeedHistoryChart(g, area, h, pal, F, 1.0f);
                g.Flush(); bmp.GetPixel(300, 80, &c); CHECK(c.GetA() > 0);
                std::vector<SpeedResult> single; single.push_back(mkRes(1, 50.0, 10.0, 12.0));
                g.Clear(Color(0, 0, 0, 0));
                DrawSpeedHistoryChart(g, area, single, pal, F, 1.0f);
                g.Flush(); bmp.GetPixel(300, 80, &c); CHECK(c.GetA() > 0);
                std::vector<SpeedResult> downOnly; downOnly.push_back(mkRes(5, 80.0, 0.0, 15.0));
                g.Clear(Color(0, 0, 0, 0));
                DrawSpeedHistoryChart(g, area, downOnly, pal, F, 1.0f);
                g.Flush(); bmp.GetPixel(300, 80, &c); CHECK(c.GetA() > 0);
            }
        }

        // clearing the history keeps the tester table and the headline
        const SpeedHeadline hbBefore = SpeedGetHeadline();
        SpeedClearHistory();
        CHECK(SpeedGetHistory().empty() && ReadStoredValue(L"UI.SpeedHistory").empty());
        CHECK(SpeedGetHeadline().result.valid && SpeedGetHeadline().result.downMbps == hbBefore.result.downMbps);
        bool anyTester = false;
        for (const SpeedResult& tr : SpeedGetTesters()) if (tr.valid) anyTester = true;
        CHECK(anyTester);

        // History sub-view layout: third sub-tab, Clear history button, chart + rows height
        g_showSettings = false;
        g_tab = PopupTab::Speed;
        g_speedSubView = 2;
        g_anim.scrollSpeedHist = 0.0f; g_anim.targetScrollSpeedHist = 0.0f;
        PopupLayout LS0 = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Speed);
        CHECK(LS0.contentOk);
        CHECK(LS0.speedSub0.Width > 0 && LS0.speedSub1.Width > 0 && LS0.speedSub2.Width > 0 && LS0.speedSub2.Width < LS0.speedSub1.Width);
        CHECK(LS0.speedSub0.GetRight() <= LS0.speedSub1.X + 0.05f && LS0.speedSub1.GetRight() <= LS0.speedSub2.X + 0.05f);
        CHECK(LS0.speedHistClear.Width > 0 && LS0.speedHistClear.X >= LS0.speedRunBtn.GetRight());
        CHECK(fabsf(LS0.speedContentH - (LS0.speedHeaderH + 56.0f + 4.0f)) < 0.1f);   // empty state
        CHECK(PopupHitTest(LS0, hitAt(LS0.speedSub2)) == HIT_SPEED_SUB_2);
        CHECK(PopupHitTest(LS0, hitAt(LS0.speedHistClear)) == HIT_SPEED_HIST_CLEAR);
        CHECK(PopupHitTest(LS0, hitAt(LS0.speedSub1)) == HIT_SPEED_SUB_1);
        CHECK(PopupHitTest(LS0, hitAt(LS0.speedRunBtn)) == HIT_SPEED_RUN);
        SpeedStoreTesterResult(1, mkRes(1, 50.0, 10.0, 12.0), true);
        SpeedStoreTesterResult(3, mkRes(3, 120.0, 20.0, 9.0), true);
        SpeedStoreTesterResult(5, mkRes(5, 80.0, 0.0, 15.0), true);
        PopupLayout LS3 = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Speed);
        CHECK(fabsf(LS3.speedContentH - (LS3.speedHeaderH + LS3.speedHistoryChartH + 3 * LS3.speedTesterRowH + 4.0f)) < 0.1f);
        {
            Bitmap bmpS(960, 720, PixelFormat32bppPARGB);
            Graphics gs(&bmpS);
            if (gs.GetLastStatus() == Ok) {
                Settings set = origSet; Palette pal = MakePalette(set);
                PopupFonts F(EffectiveFontFamily(set), EffectiveDisplayFamily(set), 1.0f, 1.15f);
                DrawSpeedTab(gs, LS3, pal, F);
                DrawSpeedTab(gs, LS0, pal, F);
                CHECK(true);
            }
        }
        g_speedSubView = 0;
    }

    // --- monthly cap forecast ---
    {
        const double GB = 1024.0 * 1024.0 * 1024.0;
        const uint64_t cap = (uint64_t)(100.0 * GB);
        CapForecast f = ComputeCapForecast(0, 0.0, 10, 31, 12);
        CHECK(!f.reached && !f.willExceed && !f.lastDay && f.text.empty());
        f = ComputeCapForecast(0, (double)cap, 10, 31, 12);
        CHECK(!f.reached && !f.willExceed && !f.lastDay && f.text == L"No usage recorded yet this month");
        CHECK(f.paceBytesPerDay == 0.0 && f.remainingBytes == (double)cap && f.projectedBytes == 0.0);
        // 50 GB by day 10 of 31: 5 GB/day -> cap (100 GB) reached on day 20
        f = ComputeCapForecast((uint64_t)(50.0 * GB), (double)cap, 10, 31, 12);
        CHECK(f.willExceed && !f.reached && !f.lastDay && f.reachDay == 20);
        CHECK(fabs(f.paceBytesPerDay - 5.0 * GB) < 1.0 && fabs(f.projectedBytes - 155.0 * GB) < 10.0);
        CHECK(fabs(f.remainingBytes - 50.0 * GB) < 1.0 && fabs(f.allowedPerDay - 50.0 * GB / 21.0) < 1.0);
        CHECK(f.text.find(L"At this pace: cap reached on 20 Dec") == 0);
        CHECK(f.text.find(L"to avoid it, ") != std::wstring::npos && f.text.find(L"/day or less") != std::wstring::npos);
        CHECK(f.text.find(FormatBytes((uint64_t)llround(50.0 * GB / 21.0)) + L"/day or less") != std::wstring::npos);
        // 10 GB by day 10: 1 GB/day -> 31% of cap by month end, stays under
        f = ComputeCapForecast((uint64_t)(10.0 * GB), (double)cap, 10, 31, 12);
        CHECK(!f.willExceed && !f.reached && !f.lastDay);
        CHECK(f.text.find(L"At this pace: 31% of cap by 31 Dec") == 0);
        CHECK(f.text.find(L"to stay under, ") != std::wstring::npos && f.text.find(L"/day or less") != std::wstring::npos);
        CHECK(fabs(f.allowedPerDay - 90.0 * GB / 21.0) < 1.0);
        // final day, still under the cap
        f = ComputeCapForecast((uint64_t)(10.0 * GB), (double)cap, 31, 31, 12);
        CHECK(f.lastDay && !f.willExceed && !f.reached && f.allowedPerDay == 0.0);
        CHECK(f.text.find(L"Last day of the month") == 0 && f.text.find(L"left in cap") != std::wstring::npos);
        CHECK(f.text.find(FormatBytes((uint64_t)(90.0 * GB))) != std::wstring::npos);
        // exactly at the cap
        f = ComputeCapForecast(cap, (double)cap, 15, 31, 12);
        CHECK(f.reached && !f.willExceed && !f.lastDay && f.remainingBytes == 0.0 && f.text == L"Monthly cap reached");
        // over the cap by 5 GB
        f = ComputeCapForecast((uint64_t)(105.0 * GB), (double)cap, 20, 31, 12);
        CHECK(f.reached && f.text == L"Cap reached \u00B7 " + FormatBytes((uint64_t)(5.0 * GB)) + L" over");
        // day-of-month clamps into the month (February: 14 GB on day 1 -> 14 GB/day -> cap reached on day 8)
        f = ComputeCapForecast((uint64_t)(14.0 * GB), (double)cap, 0, 28, 2);
        CHECK(f.willExceed && !f.lastDay && f.reachDay == 8 && f.text.find(L"cap reached on 8 Feb") != std::wstring::npos);
        f = ComputeCapForecast((uint64_t)(14.0 * GB), (double)cap, 40, 28, 2);
        CHECK(f.lastDay && !f.willExceed && f.text.find(L"Last day of the month") == 0);
        // cap card height in the Monthly layout grows to hold the forecast line
        g_tab = PopupTab::Monthly;
        g_showSettings = false;
        g_monthlySubView = 0;
        {
            const Settings savedSet = GetSettings();
            whstub::SetInts()[L"History.MonthlyCapGB"] = 100;
            LoadSettings();
            PopupLayout LM = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Monthly);
            CHECK(LM.hasCap && fabsf(LM.capRect.Height - 60.0f) < 0.05f);
            if (LM.hasCap) {
                Bitmap bmpM(960, 720, PixelFormat32bppPARGB);
                Graphics gm(&bmpM);
                if (gm.GetLastStatus() == Ok) {
                    Palette pal = MakePalette(origSet);
                    PopupFonts F(EffectiveFontFamily(origSet), EffectiveDisplayFamily(origSet), 1.0f, 1.15f);
                    DrawMonthlyTab(gm, LM, pal, F, origSet, false);
                    CHECK(true);
                }
            }
            whstub::SetInts().erase(L"History.MonthlyCapGB");
            LoadSettings();
            CHECK(GetSettings().monthlyCapGB == savedSet.monthlyCapGB);
            PopupLayout LM2 = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Monthly);
            CHECK(!LM2.hasCap || GetSettings().monthlyCapGB > 0);
        }
    }

    // --- Today graph ranges: 60 s / 60 min / 24 h ---
    {
        CHECK(kTodayRangeCount == 3);
        CHECK(kTodayRangeHits[0] == HIT_TODAY_RANGE_0 && kTodayRangeHits[1] == HIT_TODAY_RANGE_1 && kTodayRangeHits[2] == HIT_TODAY_RANGE_2);
        CHECK(TodayRangeCount(0) == 60 && TodayRangeCount(1) == 60 && TodayRangeCount(2) == 24);
        CHECK(TodayRangeBucketSeconds(0) == 1.0 && TodayRangeBucketSeconds(1) == 60.0 && TodayRangeBucketSeconds(2) == 3600.0);
        CHECK(wcscmp(TodayRangeSpanLabel(0), L"60 seconds") == 0 && wcscmp(TodayRangeSpanLabel(1), L"60 minutes") == 0 && wcscmp(TodayRangeSpanLabel(2), L"24 hours") == 0);
        CHECK(TodayRangeBucketLabel(0, 59, 60) == L"Now" && TodayRangeBucketLabel(0, 58, 60) == L"-1 s" && TodayRangeBucketLabel(0, 0, 60) == L"-59 s");
        CHECK(TodayRangeBucketLabel(1, 59, 60) == L"Now" && TodayRangeBucketLabel(1, 30, 60) == L"-29 min" && TodayRangeBucketLabel(1, 0, 60) == L"-59 min");
        CHECK(TodayRangeBucketLabel(2, 0, 24) == RangeLabel(0, 60) && TodayRangeBucketLabel(2, 23, 24) == RangeLabel(23 * 60, 24 * 60));
        CHECK(RangeLabel(0, 60) != RangeLabel(23 * 60, 24 * 60));
        CHECK(TodayRangeBucketLabel(0, -1, 60).empty() && TodayRangeBucketLabel(0, 60, 60).empty() && TodayRangeBucketLabel(2, 24, 24).empty());

        // axis over a sub-range: only the first `count` samples count
        std::array<double, kThroughputSamples> d{}, u{};
        Settings set = origSet;
        set.speedUnit = SpeedUnit::Bytes; set.binaryUnits = true; set.decimals = -1;
        CHECK(ThroughputAxisMaxN(d.data(), u.data(), 24, false, set) == 0.0);
        d[5] = 500.0; u[7] = 300.0; d[40] = 900000.0;
        CHECK(ThroughputAxisMaxN(d.data(), u.data(), 24, false, set) == 500.0);
        CHECK(ThroughputAxisMaxN(d.data(), u.data(), 24, true, set) == 500.0);
        CHECK(ThroughputAxisMaxN(d.data(), u.data(), 60, false, set) == ThroughputAxisMax(d, u, false, set));
        CHECK(ThroughputAxisMaxN(d.data(), u.data(), 60, false, set) >= 900000.0);
        u[7] = 800.0;
        CHECK(ThroughputAxisMaxN(d.data(), u.data(), 24, false, set) == 800.0);
        CHECK(ThroughputAxisMaxN(d.data(), u.data(), 24, true, set) == 500.0);

        // Layout: the three-segment switch sits in the graph card's title row, inside the card, clear of the plot
        g_tab = PopupTab::Today;
        g_showSettings = false;
        g_todaySubView = 0;
        PopupLayout L = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Today);
        CHECK(L.contentOk && L.todayRangeOuter.Width > 0);
        CHECK(L.todayRange[0].Width > 0 && L.todayRange[1].Width > L.todayRange[0].Width && L.todayRange[2].Width > 0 && L.todayRange[2].Width < L.todayRange[1].Width);
        // Round 16: the 60 s / 60 min / 24 h text tabs sit right-aligned on the graph's top row.
        CHECK(L.todayRangeOuter.X >= L.todayCard.X && fabsf(L.todayRangeOuter.GetRight() - L.todayCard.GetRight()) < 0.05f);
        CHECK(L.todayRangeOuter.Y >= L.todayCard.Y - 6.0f && L.todayRangeOuter.GetBottom() <= L.todayPlot.Y);
        CHECK(L.todayRange[0].GetRight() <= L.todayRange[1].X + 0.05f && L.todayRange[1].GetRight() <= L.todayRange[2].X + 0.05f);
        for (int i = 0; i < kTodayRangeCount; i++) CHECK(PopupHitTest(L, hitAt(L.todayRange[i])) == kTodayRangeHits[i]);
        CHECK(PopupHitTest(L, hitAt(L.todayPlot)) == HIT_NONE);   // the plot itself stays a non-button (click pins via HandlePopupClick)
        // narrower window keeps the switch inside the card
        PopupLayout LN = BuildPopupLayoutFor(560, 500, 1.0f, (int)PopupTab::Today);
        CHECK(LN.contentOk && LN.todayRangeOuter.X >= LN.todayCard.X && fabsf(LN.todayRangeOuter.GetRight() - LN.todayCard.GetRight()) < 0.05f);
        CHECK(LN.todayRangeOuter.GetBottom() <= LN.todayPlot.Y);

        // Drawing smoke for each range and the 24-bucket series graph
        {
            Bitmap bmp(960, 720, PixelFormat32bppPARGB);
            Graphics g(&bmp);
            if (g.GetLastStatus() == Ok) {
                Palette pal = MakePalette(set);
                PopupFonts F(EffectiveFontFamily(set), EffectiveDisplayFamily(set), 1.0f, 1.15f);
                const LiveInfo live = GetLiveInfo();
                const int oR = g_todayRange;
                for (int r = 0; r < kTodayRangeCount; r++) {
                    g_todayRange = r;
                    g.Clear(Color(0, 0, 0, 0));
                    DrawTodayTab(g, L, pal, F, origSet, live);
                    g.Flush();
                    // Flat graph: probe the top gridline (0 / half / max) somewhere along the plot.
                    bool any = false;
                    for (int dy = -1; dy <= 2 && !any; dy++)
                        for (int dx = 20; dx < 240 && !any; dx += 10) {
                            Color c; bmp.GetPixel((INT)(L.todayPlot.X + dx), (INT)(L.todayPlot.Y) + dy, &c);
                            if (c.GetA() > 0) any = true;
                        }
                    CHECK(any);
                }
                g_todayRange = oR;
                // series graph: 24 hourly buckets -> ceiling from the 24-bucket helper, and 60-bucket call matches
                g.Clear(Color(0, 0, 0, 0));
                const RectF plot(20, 40, 600, 220);
                std::array<double, 24> dh{}, uh{};
                for (int i = 0; i < 24; i++) { dh[i] = (i % 6) * 120000.0; uh[i] = (i % 4) * 40000.0; }
                CHECK(DrawSeriesGraph(g, plot, dh.data(), uh.data(), 24, false, -1, 0.0f, L"24 hours", pal, F, set, 1.0f) == ThroughputAxisMaxN(dh.data(), uh.data(), 24, false, set));
                CHECK(DrawSeriesGraph(g, plot, dh.data(), uh.data(), 24, false, 23, 1.0f, L"24 hours", pal, F, set, 1.0f) == ThroughputAxisMaxN(dh.data(), uh.data(), 24, false, set));
                CHECK(DrawSeriesGraph(g, plot, dh.data(), uh.data(), 24, true, 5, 0.5f, L"24 hours", pal, F, set, 1.0f) == ThroughputAxisMaxN(dh.data(), uh.data(), 24, true, set));
                CHECK(DrawSeriesGraph(g, plot, dh.data(), uh.data(), 24, false, -1, 0.0f, L"24 hours", pal, F, set, 1.0f) >= 600000.0);
                CHECK(DrawThroughputGraph(g, plot, d, u, false, 59, 1.0f, pal, F, set, 1.0f) == ThroughputAxisMax(d, u, false, set));
                CHECK(DrawSeriesGraph(g, plot, dh.data(), uh.data(), 0, false, -1, 0.0f, L"24 hours", pal, F, set, 1.0f) == 0.0);
                g.Flush();
                Color c; bmp.GetPixel(320, 150, &c);
                CHECK(c.GetA() > 0);
            }
        }
    }

    // --- per-second full app list + pinned hover card ---
    {
        ResetThroughputHistory();
        std::vector<AppLiveSnap> snaps;
        for (int i = 0; i < 30; i++) {
            AppLiveSnap sn;
            wchar_t key[32]; swprintf(key, 32, L"r11-app-%02d", i);
            sn.key = key; sn.displayName = key;
            sn.downBps = (double)(i + 1) * 1000.0; sn.upBps = 0.0;
            snaps.push_back(sn);
        }
        AppLiveSnap zero; zero.key = L"r11-zero"; zero.downBps = 0.0; zero.upBps = 0.0; snaps.push_back(zero);
        // no display name: the key is used as the label; total 29000 ties with app-28 and sorts after it by name
        AppLiveSnap noname; noname.key = L"r11-noname"; noname.downBps = 20000.0; noname.upBps = 9000.0; snaps.push_back(noname);
        PushThroughputTick(100000.0, 20000.0, 1000, snaps);
        {
            std::lock_guard<std::mutex> lock(g_netInfoMx);
            const int last = (g_tputHead + kThroughputSamples - 1) % kThroughputSamples;
            const TputSecondApps& sec = g_tputApps[(size_t)last];
            CHECK(sec.count == kTputTopApps);
            CHECK((int)sec.all.size() == kTputAllAppsMax);
            if ((int)sec.all.size() == kTputAllAppsMax) {
                CHECK(sec.all[0].name == L"r11-app-29" && sec.all[1].name == L"r11-app-28" && sec.all[2].name == L"r11-noname");
                CHECK(sec.all[3].name == L"r11-app-27" && sec.all[22].name == L"r11-app-08" && sec.all[23].name == L"r11-app-07");
                CHECK(fabs(sec.all[0].downBps - 30000.0) < 0.01 && fabs(sec.all[2].downBps - 20000.0) < 0.01 && fabs(sec.all[2].upBps - 9000.0) < 0.01);
                bool desc = true, zeroIn = false;
                for (size_t i = 0; i < sec.all.size(); i++) {
                    if (i > 0 && sec.all[i - 1].downBps + sec.all[i - 1].upBps < sec.all[i].downBps + sec.all[i].upBps) desc = false;
                    if (sec.all[i].name == L"r11-zero") zeroIn = true;
                }
                CHECK(desc && !zeroIn);
                CHECK(fabs(sec.apps[0].downBps - sec.all[0].downBps) < 0.001 && sec.apps[0].name == sec.all[0].name);
                CHECK(sec.apps[1].name == sec.all[1].name && sec.apps[2].name == L"r11-noname");
            }
        }
        // a second with no app traffic leaves the per-app list empty
        PushThroughputTick(1000.0, 1000.0, 1000, {});
        {
            std::lock_guard<std::mutex> lock(g_netInfoMx);
            const int last = (g_tputHead + kThroughputSamples - 1) % kThroughputSamples;
            const TputSecondApps& sec = g_tputApps[(size_t)last];
            CHECK(sec.count == 0 && sec.all.empty());
            CHECK(fabs(g_tputDown[(size_t)last] - 1000.0) < 0.001);
        }
        ResetThroughputHistory();
        CHECK(g_tputHead == 0);

        // hover card, pinned mode: every recorded app listed, clamped to the rows that fit above the pointer
        Bitmap bmp(640, 640, PixelFormat32bppPARGB);
        Graphics g(&bmp);
        if (g.GetLastStatus() == Ok) {
            Settings set = origSet; Palette pal = MakePalette(set);
            PopupFonts F(EffectiveFontFamily(set), EffectiveDisplayFamily(set), 1.0f, 1.15f);
            auto alphaAt = [](Bitmap& b, int x, int y) { Color c; b.GetPixel(x, y, &c); return (int)c.GetA(); };
            auto isSet = [&](Bitmap& b, int x, int y, bool want, const char* name) { Check((alphaAt(b, x, y) > 40) == want, name); };
            TputSecondApps big; big.count = 3;
            for (int i = 0; i < 24; i++) {
                TputAppUse u; wchar_t nm[32]; swprintf(nm, 32, L"App %02d", i + 1);
                u.name = nm; u.downBps = (double)(24 - i) * 100000.0; u.upBps = 0.0;
                big.all.push_back(u);
                if (i < 3) big.apps[i] = u;
            }
            {   // tall panel, pointer low: all 24 rows fit (228 wide, 518 tall, y 70..588 above the pointer at 600)
                g.Clear(Color(0, 0, 0, 0));
                DrawRateHoverTip(g, RectF(20, 40, 600, 560), 320, 600, 1.0f, L"-12 s", 900000.0, 250000.0, false, pal, F, set, 1.0f, &big, 0.0f, true);
                g.Flush();
                isSet(bmp, 320, 80, true, "tip all: card starts at the top of the 24-row box");
                isSet(bmp, 320, 400, true, "tip all: middle rows drawn");
                isSet(bmp, 320, 585, true, "tip all: last (24th) row drawn");
                isSet(bmp, 320, 592, false, "tip all: nothing below the card");
                isSet(bmp, 320, 64, false, "tip all: nothing above the card");
                isSet(bmp, 430, 300, true, "tip all: wider pinned card reaches x=430");
                isSet(bmp, 440, 300, false, "tip all: pinned card stops before x=440");
                isSet(bmp, 200, 300, false, "tip all: nothing left of the card");
                isSet(bmp, 320, 610, false, "tip all: nothing below the pointer");
            }
            {   // normal mode on the same data draws only the top three (204 wide, 119 tall above the pointer)
                g.Clear(Color(0, 0, 0, 0));
                DrawRateHoverTip(g, RectF(20, 40, 600, 560), 320, 600, 1.0f, L"-12 s", 900000.0, 250000.0, false, pal, F, set, 1.0f, &big, 0.0f, false);
                g.Flush();
                isSet(bmp, 320, 480, true, "tip top3: card sits above the pointer");
                isSet(bmp, 320, 400, false, "tip top3: only three rows, not the full list");
                isSet(bmp, 428, 520, false, "tip top3: narrower than the pinned card");
            }
            TputSecondApps three; three.count = 3;
            for (int i = 0; i < 3; i++) { three.apps[i] = big.apps[i]; three.all.push_back(big.apps[i]); }
            {   // pinned card with only three recorded apps: three rows (119 tall, y 469..588)
                g.Clear(Color(0, 0, 0, 0));
                DrawRateHoverTip(g, RectF(20, 40, 600, 560), 320, 600, 1.0f, L"-12 s", 900000.0, 250000.0, false, pal, F, set, 1.0f, &three, 0.0f, true);
                g.Flush();
                isSet(bmp, 320, 480, true, "tip all(3): card sits above the pointer");
                isSet(bmp, 320, 420, false, "tip all(3): no empty rows above a short list");
                isSet(bmp, 320, 592, false, "tip all(3): gap above the pointer stays clear");
            }
            {   // pinned mode with an empty full list falls back to the plain rate card
                TputSecondApps empty; empty.count = 3;
                for (int i = 0; i < 3; i++) empty.apps[i] = big.apps[i];
                g.Clear(Color(0, 0, 0, 0));
                DrawRateHoverTip(g, RectF(20, 40, 600, 560), 320, 600, 1.0f, L"Now", 900000.0, 250000.0, false, pal, F, set, 1.0f, &empty, 0.0f, true);
                g.Flush();
                isSet(bmp, 320, 545, true, "tip all(0): plain rate card drawn");
                isSet(bmp, 412, 545, true, "tip all(0): plain card width reaches x=412");
                isSet(bmp, 428, 545, false, "tip all(0): plain card is narrower than the list card");
                isSet(bmp, 320, 500, false, "tip all(0): no app rows");
            }
            {   // pointer close to the top: no room for rows -> plain rate card, pushed below the content top
                g.Clear(Color(0, 0, 0, 0));
                DrawRateHoverTip(g, RectF(20, 40, 600, 220), 320, 100, 1.0f, L"Now", 900000.0, 250000.0, false, pal, F, set, 1.0f, &big, 40.0f, true);
                g.Flush();
                isSet(bmp, 320, 50, true, "tip all low: plain card sits below the top limit");
                isSet(bmp, 320, 30, false, "tip all low: nothing above the top limit");
                isSet(bmp, 300, 99, false, "tip all low: gap above the pointer stays clear");
            }
            {   // medium height: only the rows that fit are drawn (7 of 24 -> 195 tall, y 43..238)
                g.Clear(Color(0, 0, 0, 0));
                DrawRateHoverTip(g, RectF(20, 40, 600, 220), 320, 250, 1.0f, L"-7 s", 900000.0, 250000.0, false, pal, F, set, 1.0f, &big, 40.0f, true);
                g.Flush();
                isSet(bmp, 320, 50, true, "tip all fit: first row under the rate block");
                isSet(bmp, 300, 236, true, "tip all fit: last row that fits above the pointer");
                isSet(bmp, 300, 241, false, "tip all fit: gap above the pointer stays clear");
                isSet(bmp, 428, 130, true, "tip all fit: pinned card is wider");
                g.Clear(Color(0, 0, 0, 0));
                DrawRateHoverTip(g, RectF(20, 40, 600, 220), 320, 250, 1.0f, L"-7 s", 900000.0, 250000.0, false, pal, F, set, 1.0f, &big, 40.0f, false);
                g.Flush();
                isSet(bmp, 300, 100, false, "tip top3 fit: hover card does not grow to the full list");
                isSet(bmp, 320, 160, true, "tip top3 fit: hover card sits above the pointer");
                isSet(bmp, 428, 130, false, "tip top3 fit: hover card stays narrow");
            }
        }
    }

    // --- per-app 7 / 30-day trend ---
    {
        const int32_t today = LocalDayNow();
        const std::wstring key = L"tnm-r11-trend.exe";
        for (int back = 6; back >= 0; back--) {
            AppLiveSnap a; a.key = key; a.displayName = L"TrendApp";
            a.deltaDown = (uint64_t)(back + 1) * 1000ull; a.deltaUp = (uint64_t)(back + 1) * 100ull;
            g_appStore.UpdateTick({a}, today - back, 12, true);
        }
        std::vector<Flow> d7 = g_appStore.GetAppRecentDays(key, today, 7);
        CHECK(d7.size() == 7);
        if (d7.size() == 7) {
            CHECK(d7[6].down == 1000 && d7[6].up == 100);     // today, newest at the back
            CHECK(d7[0].down == 7000 && d7[0].up == 700);     // six days ago, oldest at the front
            CHECK(d7[3].down == 4000 && d7[3].up == 400);
        }
        std::vector<Flow> d30 = g_appStore.GetAppRecentDays(key, today, 30);
        CHECK(d30.size() == 30);
        if (d30.size() == 30) {
            CHECK(d30[29].down == 1000 && d30[23].down == 7000);
            CHECK(d30[0].Total() == 0 && d30[22].Total() == 0 && d30[28].down == 2000);
        }
        CHECK(g_appStore.GetAppRecentDays(key, today, 0).empty() && g_appStore.GetAppRecentDays(key, today, -4).empty());
        std::vector<Flow> unk = g_appStore.GetAppRecentDays(L"tnm-r11-none.exe", today, 7);
        bool allZero = unk.size() == 7;
        for (const Flow& fl : unk) if (fl.Total() != 0) allZero = false;
        CHECK(allZero);
        // a window ending before the first recorded day stays empty
        std::vector<Flow> old7 = g_appStore.GetAppRecentDays(key, today - 10, 7);
        bool oldZero = old7.size() == 7;
        for (const Flow& fl : old7) if (fl.Total() != 0) oldZero = false;
        CHECK(oldZero);

        // axis labels: 3 for 7 days, 5 for 30 days, first day on the left and end day on the right
        auto ax7 = AppTrendAxisLabels(today, 7);
        CHECK(ax7.size() == 3);
        if (ax7.size() == 3) {
            CHECK(ax7[0].first == 0.0f && ax7[1].first == 0.5f && ax7[2].first == 1.0f);
            CHECK(ax7[0].second == FormatDayShort(today - 6) && ax7[2].second == FormatDayShort(today));
        }
        auto ax30 = AppTrendAxisLabels(today, 30);
        CHECK(ax30.size() == 5);
        if (ax30.size() == 5) {
            CHECK(ax30[0].first == 0.0f && ax30[4].first == 1.0f);
            CHECK(ax30[0].second == FormatDayShort(today - 29) && ax30[4].second == FormatDayShort(today));
            bool asc = true;
            for (size_t i = 1; i < ax30.size(); i++) if (ax30[i].first <= ax30[i - 1].first) asc = false;
            CHECK(asc);
        }
        auto ax1 = AppTrendAxisLabels(today, 1);
        CHECK(ax1.size() == 1 && ax1[0].first == 0.5f && ax1[0].second == FormatDayShort(today));
        CHECK(AppTrendAxisLabels(today, 0).empty());

        // inspector layout: taller card with the 7D / 30D switch and a 68 px daily-usage graph
        g_showSettings = false;
        g_tab = PopupTab::Apps;
        g_selectedAppKey = key;
        g_appTrendDays = 7;
        PopupLayout LA = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Apps);
        CHECK(LA.contentOk && LA.hasInspector);
        if (LA.hasInspector) {
            CHECK(fabsf(LA.appInspCard.Height - 158.0f) < 0.05f);
            CHECK(fabsf(LA.appInspPlot.Height - 68.0f) < 0.05f);
            CHECK(LA.appInspPlot.GetBottom() + 15.0f <= LA.appInspCard.GetBottom() + 0.05f);   // date labels under the graph fit the card
            CHECK(LA.appTrend[0].Width > 0 && LA.appTrend[1].Width > LA.appTrend[0].Width);
            CHECK(LA.appTrend[0].GetRight() <= LA.appTrend[1].X + 0.05f);
            CHECK(LA.appTrendOuter.X > LA.appInspCard.X + LA.appInspCard.Width * 0.5f && LA.appTrendOuter.GetRight() <= LA.appInspCard.GetRight() - 15.5f);
            CHECK(LA.appInspPlot.GetRight() <= LA.appInspCard.GetRight() && LA.appInspPlot.X >= LA.appInspCard.X);
            CHECK(LA.appInspPlot.Y >= LA.appTrendOuter.GetBottom() - 0.05f && LA.appInspPlot.GetBottom() <= LA.appInspCard.GetBottom() + 0.05f);
            CHECK(LA.appListCard.Y >= LA.appInspCard.GetBottom() + 9.0f);
            CHECK(PopupHitTest(LA, hitAt(LA.appTrend[0])) == HIT_APP_TREND_7);
            CHECK(PopupHitTest(LA, hitAt(LA.appTrend[1])) == HIT_APP_TREND_30);
            CHECK(PopupHitTest(LA, hitAt(LA.appInspClose)) == HIT_APP_INSP_CLOSE);
            Bitmap bmpA(960, 720, PixelFormat32bppPARGB);
            Graphics ga(&bmpA);
            if (ga.GetLastStatus() == Ok) {
                Palette pal = MakePalette(origSet);
                PopupFonts F(EffectiveFontFamily(origSet), EffectiveDisplayFamily(origSet), 1.0f, 1.15f);
                g_appTrendDays = 7;
                DrawAppsTab(ga, LA, pal, F, origSet);
                g_appTrendDays = 30;
                DrawAppsTab(ga, LA, pal, F, origSet);
                CHECK(true);
            }
        }
        g_selectedAppKey.clear();
    }

    // --- global hotkeys ---
    {
        CHECK(kHotkeyIdDashboard == 1 && kHotkeyIdPause == 2 && kHotkeyIdSpeed == 3 && kHotkeyCount == 3);
        CHECK((kHotkeyMods & MOD_CONTROL) != 0 && (kHotkeyMods & MOD_ALT) != 0 && (kHotkeyMods & MOD_NOREPEAT) != 0);
        CHECK(kHotkeyVks[0] == 'N' && kHotkeyVks[1] == 'P' && kHotkeyVks[2] == 'S');
        CHECK(kHotkeyVks[0] != kHotkeyVks[1] && kHotkeyVks[1] != kHotkeyVks[2] && kHotkeyVks[0] != kHotkeyVks[2]);
        // default on
        ApplyUiPrefs(origPrefs, false);
        CHECK(origPrefs.hotkeys == 1 && GetUiPrefs().hotkeys == 1 && g_hotkeysEnabledA.load() == 1);
        // no dashboard window: register / unregister are no-ops and never claim a shortcut
        g_hPopup.store(nullptr);
        SyncGlobalHotkeys();
        CHECK(!g_hotkeysRegistered[0] && !g_hotkeysRegistered[1] && !g_hotkeysRegistered[2]);
        UnregisterGlobalHotkeys();
        CHECK(!g_hotkeysRegistered[0] && !g_hotkeysRegistered[1] && !g_hotkeysRegistered[2]);
        // the pref persists and drives the atomic; loading reads it back
        UiPrefs p = origPrefs; p.hotkeys = 0;
        ApplyUiPrefs(p, true);
        CHECK(GetUiPrefs().hotkeys == 0 && g_hotkeysEnabledA.load() == 0 && Wh_GetIntValue(L"UI.Hotkeys", -1) == 0);
        LoadUiPrefs();
        CHECK(GetUiPrefs().hotkeys == 0 && g_hotkeysEnabledA.load() == 0);
        p.hotkeys = 1; ApplyUiPrefs(p, true);
        CHECK(GetUiPrefs().hotkeys == 1 && g_hotkeysEnabledA.load() == 1 && Wh_GetIntValue(L"UI.Hotkeys", -1) == 1);

        PopupLayout L = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Today);
        auto findTarget = [](const SettingsLayout& SX, int target) { for (int i = 0; i < (int)SX.rows.size(); i++) if (SX.rows[i].target == target) return i; return -1; };
        auto hitFor = [](const SettingsLayout& SX, int row, int part) { for (const SetHit& hh : SX.hits) if (hh.row == row && hh.part == part) return hh; return SetHit{}; };
        SettingsLayout S = BuildSettingsLayout(L, GetUiPrefs(), 0.0f);
        const int rHk = findTarget(S, SET_HOTKEYS);
        CHECK(rHk >= 0);
        if (rHk >= 0) {
            CHECK(S.rows[rHk].section == L"Dashboard" && S.rows[rHk].ctl == CTL_TOGGLE && S.rows[rHk].on && !S.rows[rHk].disabled);
            CHECK(S.rows[rHk].label == L"Global hotkeys");
            CHECK(S.rows[rHk].desc.find(L"Ctrl+Alt+N") != std::wstring::npos && S.rows[rHk].desc.find(L"Ctrl+Alt+P") != std::wstring::npos && S.rows[rHk].desc.find(L"Ctrl+Alt+S") != std::wstring::npos);
            HandleSettingsHit(nullptr, L, S, hitFor(S, rHk, 0), 0);
            CHECK(GetUiPrefs().hotkeys == 0 && g_hotkeysEnabledA.load() == 0 && Wh_GetIntValue(L"UI.Hotkeys", -1) == 0);
            S = BuildSettingsLayout(L, GetUiPrefs(), 0.0f);
            CHECK(!S.rows[rHk].on);
            HandleSettingsHit(nullptr, L, S, hitFor(S, rHk, 0), 0);
            CHECK(GetUiPrefs().hotkeys == 1 && g_hotkeysEnabledA.load() == 1 && Wh_GetIntValue(L"UI.Hotkeys", -1) == 1);
        }
        // "reset look" leaves the hotkey switch alone
        UiPrefs p2 = origPrefs; p2.hotkeys = 0;
        ApplyUiPrefs(p2, true);
        SettingsLayout SR = BuildSettingsLayout(L, GetUiPrefs(), 0.0f);
        const int iReset = findTarget(SR, SET_RESET_LOOK);
        CHECK(iReset >= 0);
        if (iReset >= 0) {
            HandleSettingsHit(nullptr, L, SR, hitFor(SR, iReset, 0), 0);
            CHECK(GetUiPrefs().hotkeys == 0 && g_hotkeysEnabledA.load() == 0);
        }
        ApplyUiPrefs(origPrefs, true);
    }

    // --- big-transfer (spike) toast ---
    {
        CHECK(kSpikeToastOptionCount == 5);
        CHECK(SpikeToastOptionIndex(0) == 0 && SpikeToastOptionIndex(50) == 1 && SpikeToastOptionIndex(100) == 2 && SpikeToastOptionIndex(250) == 3 && SpikeToastOptionIndex(500) == 4);
        CHECK(SpikeToastOptionIndex(51) == 0 && SpikeToastOptionIndex(-1) == 0 && SpikeToastOptionIndex(1000000) == 0);
        CHECK(SpikeToastThresholdBytes(0) == 0 && SpikeToastThresholdBytes(-5) == 0);
        CHECK(SpikeToastThresholdBytes(50) == 52428800ull && SpikeToastThresholdBytes(500) == 524288000ull);
        CHECK(SpikeToastMessage(52428800ull, L"Google Chrome") == L"Big transfer \u00B7 " + FormatBytes(52428800ull) + L" in one minute \u00B7 top app: Google Chrome");
        CHECK(SpikeToastMessage(52428800ull, L"") == L"Big transfer \u00B7 " + FormatBytes(52428800ull) + L" in one minute");
        CHECK(SpikeToastMessage(52428800ull, L"").find(L"top app") == std::wstring::npos);
        CHECK(SpikeToastMessage(52428800ull, L"x").find(L"Big transfer \u00B7 50.0 MB in one minute") == 0);
        CHECK(!SpikeToastShouldFire(52428799ull, 50) && SpikeToastShouldFire(52428800ull, 50) && SpikeToastShouldFire(60000000ull, 50));
        CHECK(!SpikeToastShouldFire(UINT64_MAX, 0) && !SpikeToastShouldFire(UINT64_MAX, -50));
        CHECK(SpikeToastShouldFire(52428800ull, 100) == false && SpikeToastShouldFire(104857600ull, 100));
        CHECK(!SpikeToastShouldFire(524287999ull, 500) && SpikeToastShouldFire(524288000ull, 500));
        CHECK(!SpikeMinuteIsNext(-1, 0) && !SpikeMinuteIsNext(-2, -1) && SpikeMinuteIsNext(0, 1) && SpikeMinuteIsNext(1439, 1440));
        CHECK(!SpikeMinuteIsNext(5, 7) && !SpikeMinuteIsNext(5, 5) && !SpikeMinuteIsNext(5, 4) && SpikeMinuteIsNext(5, 6));
        LimitNotify ln;
        CHECK(ln.level == 1 && ln.desktop && ln.title.empty() && ln.msg.empty());

        // preference: default off, persists, invalid values snap back to Off
        UiPrefs p = origPrefs; p.spikeToastMB = 100;
        ApplyUiPrefs(p, true);
        CHECK(GetUiPrefs().spikeToastMB == 100 && g_spikeToastMBA.load() == 100 && Wh_GetIntValue(L"UI.SpikeToastMB", -1) == 100);
        p.spikeToastMB = 123;
        ApplyUiPrefs(p, true);
        CHECK(GetUiPrefs().spikeToastMB == 0 && g_spikeToastMBA.load() == 0 && Wh_GetIntValue(L"UI.SpikeToastMB", -1) == 0);
        Wh_SetIntValue(L"UI.SpikeToastMB", 250);
        LoadUiPrefs();
        CHECK(GetUiPrefs().spikeToastMB == 250 && g_spikeToastMBA.load() == 250);
        Wh_SetIntValue(L"UI.SpikeToastMB", 77);
        LoadUiPrefs();
        CHECK(GetUiPrefs().spikeToastMB == 0 && g_spikeToastMBA.load() == 0);
        ApplyUiPrefs(origPrefs, true);
        CHECK(GetUiPrefs().spikeToastMB == 0 && g_spikeToastMBA.load() == 0);

        PopupLayout L = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Today);
        auto findTarget = [](const SettingsLayout& SX, int target) { for (int i = 0; i < (int)SX.rows.size(); i++) if (SX.rows[i].target == target) return i; return -1; };
        auto hitFor = [](const SettingsLayout& SX, int row, int part) { for (const SetHit& hh : SX.hits) if (hh.row == row && hh.part == part) return hh; return SetHit{}; };
        SettingsLayout S = BuildSettingsLayout(L, GetUiPrefs(), 0.0f);
        const int rSp = findTarget(S, SET_SPIKE_TOAST);
        const int rNotify = findTarget(S, SET_CAP_DESKTOP_NOTIFY);
        CHECK(rSp >= 0 && rNotify >= 0 && rSp > rNotify);
        if (rSp >= 0) {
            CHECK(S.rows[rSp].section == L"Data limits" && S.rows[rSp].ctl == CTL_CHOICE && S.rows[rSp].label == L"Big-transfer alert");
            CHECK(S.rows[rSp].value == L"Off");
            CHECK(S.rows[rSp].desc.find(L"one minute") != std::wstring::npos);
            static const int seq[5] = {50, 100, 250, 500, 0};
            for (int i = 0; i < 5; i++) {
                S = BuildSettingsLayout(L, GetUiPrefs(), 0.0f);
                HandleSettingsHit(nullptr, L, S, hitFor(S, rSp, 0), 0);
                CHECK(GetUiPrefs().spikeToastMB == seq[i] && g_spikeToastMBA.load() == seq[i] && Wh_GetIntValue(L"UI.SpikeToastMB", -1) == seq[i]);
                S = BuildSettingsLayout(L, GetUiPrefs(), 0.0f);
                CHECK(S.rows[rSp].value == kSpikeToastNames[SpikeToastOptionIndex(seq[i])]);
            }
            // left side of the chooser steps backward; from Off it wraps to the largest size
            HandleSettingsHit(nullptr, L, S, hitFor(S, rSp, 1), 0);
            CHECK(GetUiPrefs().spikeToastMB == 500 && g_spikeToastMBA.load() == 500);
            HandleSettingsHit(nullptr, L, S, hitFor(S, rSp, 1), 0);
            CHECK(GetUiPrefs().spikeToastMB == 250 && g_spikeToastMBA.load() == 250);
            // the option list matches the names
            for (int i = 0; i < kSpikeToastOptionCount; i++) CHECK(SpikeToastOptionIndex(kSpikeToastOptions[i]) == i && wcslen(kSpikeToastNames[i]) > 0);
        }
        ApplyUiPrefs(origPrefs, true);
    }

    // --- keyboard navigation: focus order, focus ring, Esc priority helpers ---
    {
        auto idxOf = [](const std::vector<KbTarget>& t, HitId id) { for (int i = 0; i < (int)t.size(); i++) if (t[i].hit == id) return i; return -1; };
        auto countOf = [](const std::vector<KbTarget>& t, HitId id) { int n = 0; for (const KbTarget& x : t) if (x.hit == id) n++; return n; };
        g_showSettings = false;
        g_setEdit = kEditNone;
        g_setSearch.clear();
        g_tab = PopupTab::Today;
        g_selectedAppKey.clear();
        g_speedSubView = 0;
        g_monthlySubView = 0;
        g_kbFocus = -1;
        PopupLayout L = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Today);
        std::vector<KbTarget> t = CollectKbTargets(L, nullptr);
        CHECK(t.size() == 18);   // 4 header icons + adapter select + 5 tabs + export/reset + 3 ranges + 2 sub-views + the graph
        if (t.size() == 18) {
            CHECK(t[0].hit == HIT_PIN && t[1].hit == HIT_PAUSE && t[2].hit == HIT_SETTINGS && t[3].hit == HIT_CLOSE && t[4].hit == HIT_SOURCE);
            CHECK(t[5].hit == HIT_TAB_0 && t[6].hit == HIT_TAB_1 && t[7].hit == HIT_TAB_2 && t[8].hit == HIT_TAB_3 && t[9].hit == HIT_TAB_4);
            CHECK(t[10].hit == HIT_EXPORT && t[11].hit == HIT_RESET);
            CHECK(t[12].hit == HIT_TODAY_RANGE_0 && t[13].hit == HIT_TODAY_RANGE_1 && t[14].hit == HIT_TODAY_RANGE_2);
            CHECK(t[15].hit == HIT_TODAY_SUB_0 && t[16].hit == HIT_TODAY_SUB_1);
            CHECK(t[17].hit == HIT_NONE && t[17].r.Width >= L.todayPlot.Width - 0.5f && t[17].r.Height >= L.todayPlot.Height - 0.5f);
        }
        bool rectsOk = true;
        for (const KbTarget& x : t) if (x.r.Width <= 1.0f || x.r.Height <= 1.0f || x.r.X < 0 || x.r.GetRight() > 960.5f || x.r.Y < 0 || x.r.GetBottom() > 720.5f) rectsOk = false;
        CHECK(rectsOk);

        // Apps with the inspector open: inspector close + trend switch come before the filters
        g_tab = PopupTab::Apps;
        g_selectedAppKey = L"tnm-r11-trend.exe";
        PopupLayout LA = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Apps);
        std::vector<KbTarget> ta = CollectKbTargets(LA, nullptr);
        for (HitId id : {HIT_APP_INSP_CLOSE, HIT_APP_TREND_7, HIT_APP_TREND_30, HIT_APP_FLT_0, HIT_APP_FLT_2, HIT_APP_TF_0, HIT_APP_TF_3, HIT_APP_SORT_NAME, HIT_APP_SORT_DOWN, HIT_APP_SORT_UP, HIT_APP_SORT_TOTAL})
            Check(countOf(ta, id) == 1, "kb apps target present");
        CHECK(idxOf(ta, HIT_APP_TREND_7) >= 0 && idxOf(ta, HIT_APP_TREND_30) == idxOf(ta, HIT_APP_TREND_7) + 1 && idxOf(ta, HIT_APP_FLT_0) > idxOf(ta, HIT_APP_TREND_30));
        g_selectedAppKey.clear();
        PopupLayout LB = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Apps);
        std::vector<KbTarget> tb = CollectKbTargets(LB, nullptr);
        CHECK(countOf(tb, HIT_APP_TREND_7) == 0 && countOf(tb, HIT_APP_INSP_CLOSE) == 0 && countOf(tb, HIT_APP_FLT_0) == 1);

        // Daily / Monthly
        g_tab = PopupTab::Daily;
        PopupLayout LD = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Daily);
        std::vector<KbTarget> td = CollectKbTargets(LD, nullptr);
        bool dailyOk = true;
        for (int i = 0; i < 4; i++) if (countOf(td, (HitId)(HIT_DAILY_7 + i)) != 1) dailyOk = false;
        CHECK(dailyOk && countOf(td, HIT_DAILY_SUB_0) == 1 && countOf(td, HIT_DAILY_SUB_1) == 1);
        g_tab = PopupTab::Monthly;
        PopupLayout LMo0 = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Monthly);
        std::vector<KbTarget> tm0 = CollectKbTargets(LMo0, nullptr);
        CHECK(countOf(tm0, HIT_MONTHLY_SUB_0) == 1 && countOf(tm0, HIT_MONTHLY_SUB_1) == 1 && countOf(tm0, HIT_MONTHLY_PREV) == 0 && countOf(tm0, HIT_MONTHLY_NEXT) == 0);
        g_monthlySubView = 1;
        PopupLayout LMo1 = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Monthly);
        std::vector<KbTarget> tm1 = CollectKbTargets(LMo1, nullptr);
        CHECK(countOf(tm1, HIT_MONTHLY_PREV) == 1 && countOf(tm1, HIT_MONTHLY_NEXT) == 1);
        CHECK(idxOf(tm1, HIT_MONTHLY_PREV) + 1 == idxOf(tm1, HIT_MONTHLY_NEXT));
        g_monthlySubView = 0;

        // Speed: controls follow the active sub-view
        g_tab = PopupTab::Speed;
        g_speedSubView = 0;
        PopupLayout LS0 = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Speed);
        std::vector<KbTarget> ts0 = CollectKbTargets(LS0, nullptr);
        CHECK(countOf(ts0, HIT_SPEED_SUB_0) == 1 && countOf(ts0, HIT_SPEED_SUB_1) == 1 && countOf(ts0, HIT_SPEED_SUB_2) == 1);
        CHECK(countOf(ts0, HIT_SPEED_RUN) == 1 && countOf(ts0, HIT_SPEED_ALL) == 1 && countOf(ts0, HIT_SPEED_CONN_L) == 1 && countOf(ts0, HIT_SPEED_CONN_R) == 1);
        CHECK(countOf(ts0, HIT_SPEED_HIST_CLEAR) == 0 && countOf(ts0, HIT_SPEED_PING) == 0);
        g_speedSubView = 2;
        PopupLayout LS2 = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Speed);
        std::vector<KbTarget> ts2 = CollectKbTargets(LS2, nullptr);
        CHECK(countOf(ts2, HIT_SPEED_HIST_CLEAR) == 1 && countOf(ts2, HIT_SPEED_RUN) == 1 && countOf(ts2, HIT_SPEED_ALL) == 0 && countOf(ts2, HIT_SPEED_CONN_L) == 0 && countOf(ts2, HIT_SPEED_PING) == 0);
        CHECK(idxOf(ts2, HIT_SPEED_HIST_CLEAR) == idxOf(ts2, HIT_SPEED_RUN) + 1);
        g_speedSubView = 1;
        PopupLayout LS1 = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Speed);
        std::vector<KbTarget> ts1 = CollectKbTargets(LS1, nullptr);
        CHECK(countOf(ts1, HIT_SPEED_PING) == 1 && countOf(ts1, HIT_SPEED_ALL) == 0 && countOf(ts1, HIT_SPEED_HIST_CLEAR) == 0 && countOf(ts1, HIT_SPEED_CONN_L) == 0);
        g_speedSubView = 0;

        // Settings page: back button and search field, then every enabled row's control
        g_tab = PopupTab::Today;
        g_showSettings = true;
        g_setSearch.clear();
        g_setEdit = kEditNone;
        PopupLayout LSet = BuildPopupLayoutFor(960, 720, 1.0f);   // no tab override: the settings page replaces the content
        CHECK(LSet.settingsOpen && LSet.setBackBtn.Width > 0 && LSet.setSearch.Width > 0);
        SettingsLayout S = BuildSettingsLayout(LSet, GetUiPrefs(), 0.0f);
        std::vector<KbTarget> tset = CollectKbTargets(LSet, &S);
        CHECK(countOf(tset, HIT_EXPORT) == 0 && countOf(tset, HIT_RESET) == 1 && countOf(tset, HIT_TODAY_RANGE_0) == 0);
        int expectSet = 0, seenSet = 0;
        for (const SetHit& hh : S.hits) {
            if (hh.part == 0 && hh.row >= 0 && hh.row < (int)S.rows.size() && !S.rows[(size_t)hh.row].disabled) expectSet++;
        }
        bool setOk = true;
        int prevRow = -1;
        for (const KbTarget& tg : tset) {
            if (tg.setHit < 0) continue;
            seenSet++;
            if (tg.setHit >= (int)S.hits.size()) { setOk = false; continue; }
            const SetHit& hh = S.hits[(size_t)tg.setHit];
            if (hh.part != 0 || hh.row < 0 || hh.row >= (int)S.rows.size() || S.rows[(size_t)hh.row].disabled || hh.row <= prevRow) setOk = false;
            prevRow = hh.row;
        }
        CHECK(expectSet > 10 && seenSet == expectSet && setOk);
        // sliders are reachable (left/right nudges them) but pressing one must not jump its value
        int sliderTargets = 0;
        for (const KbTarget& tg : tset) if (tg.setHit >= 0 && tg.setHit < (int)S.hits.size()) {
            const SetHit& hh = S.hits[(size_t)tg.setHit];
            if (S.rows[(size_t)hh.row].ctl == CTL_SLIDER) sliderTargets++;
        }
        CHECK(sliderTargets >= 3);
        // missing layout (null) is tolerated
        std::vector<KbTarget> tn = CollectKbTargets(LSet, nullptr);
        CHECK(countOf(tn, HIT_EXPORT) == 0 && countOf(tn, HIT_RESET) == 1);
        // a non-empty search adds exactly one more target: the clear button
        g_setSearch = L"Widget";
        SettingsLayout SQ = BuildSettingsLayout(LSet, GetUiPrefs(), 0.0f);
        std::vector<KbTarget> tsq = CollectKbTargets(LSet, &SQ);
        int plainNone = 0;
        for (const KbTarget& x : tsq) if (x.hit == HIT_NONE && x.setHit < 0) plainNone++;
        CHECK(plainNone == 2 && countOf(tsq, HIT_RESET) == 1);
        g_setSearch.clear();

        // Focus ring on a real bitmap: accent outline just outside the focused control, nothing at its centre
        g_showSettings = false;
        g_tab = PopupTab::Today;
        PopupLayout LF = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Today);
        std::vector<KbTarget> tf = CollectKbTargets(LF, nullptr);
        const int iPin = idxOf(tf, HIT_SETTINGS);
        CHECK(iPin >= 0);
        if (iPin >= 0) {
            Bitmap bmpF(1000, 760, PixelFormat32bppPARGB);
            Graphics gf(&bmpF);
            if (gf.GetLastStatus() == Ok) {
                Palette pal = MakePalette(origSet);
                const RectF rr = tf[(size_t)iPin].r;
                const int px = (int)lroundf(rr.X) - 2, py = (int)lroundf(rr.Y + rr.Height / 2);
                const int cx = (int)lroundf(rr.X + rr.Width / 2), cy = (int)lroundf(rr.Y + rr.Height / 2);
                Color c;
                g_kbFocus = -1;
                gf.Clear(Color(0, 0, 0, 0));
                DrawKbFocusRing(gf, LF, pal);
                gf.Flush();
                bmpF.GetPixel(px, py, &c); CHECK(c.GetA() == 0);
                g_kbFocus = iPin;
                gf.Clear(Color(0, 0, 0, 0));
                DrawKbFocusRing(gf, LF, pal);
                gf.Flush();
                bmpF.GetPixel(px, py, &c); CHECK(c.GetA() > 150);
                bmpF.GetPixel(cx, cy, &c); CHECK(c.GetA() == 0);
                // out-of-range focus index draws nothing
                g_kbFocus = 9999;
                gf.Clear(Color(0, 0, 0, 0));
                DrawKbFocusRing(gf, LF, pal);
                gf.Flush();
                bmpF.GetPixel(px, py, &c); CHECK(c.GetA() == 0);
            }
            g_kbFocus = -1;
        }
        // Settings: the ring follows the scrolled row and is clipped away when the row leaves the view
        g_showSettings = true;
        g_setSearch.clear();
        g_anim.scrollSettings = 0.0f; g_anim.targetScrollSettings = 0.0f;
        SettingsLayout SF = BuildSettingsLayout(LSet, GetUiPrefs(), 0.0f);
        std::vector<KbTarget> tsf = CollectKbTargets(LSet, &SF);
        int firstSet = -1;
        for (int i = 0; i < (int)tsf.size(); i++) if (tsf[i].setHit >= 0) { firstSet = i; break; }
        CHECK(firstSet >= 0);
        if (firstSet >= 0) {
            const SetHit fh = SF.hits[(size_t)tsf[(size_t)firstSet].setHit];
            Bitmap bmpG(1000, 760, PixelFormat32bppPARGB);
            Graphics gg(&bmpG);
            if (gg.GetLastStatus() == Ok) {
                Palette pal = MakePalette(origSet);
                Color c;
                g_kbFocus = firstSet;
                gg.Clear(Color(0, 0, 0, 0));
                DrawKbFocusRing(gg, LSet, pal);
                gg.Flush();
                bmpG.GetPixel((int)lroundf(fh.r.X) - 2, (int)lroundf(fh.r.Y + fh.r.Height / 2), &c);
                CHECK(c.GetA() > 150);
                // scrolled far past the end: the focused row is outside the view, so no ring is painted
                g_anim.scrollSettings = 4000.0f;
                gg.Clear(Color(0, 0, 0, 0));
                DrawKbFocusRing(gg, LSet, pal);
                gg.Flush();
                int lit = 0;
                for (int yy = 0; yy < 760; yy += 4) for (int xx = 0; xx < 1000; xx += 4) { Color q; bmpG.GetPixel(xx, yy, &q); if (q.GetA() > 0) lit++; }
                CHECK(lit == 0);
                g_anim.scrollSettings = 0.0f;
            }
            g_kbFocus = -1;
        }
        g_showSettings = false;
    }

    // restore everything this test touched
    g_tab = oldTab;
    g_todayRange = oldTodayRange; g_pinnedBucket = oldPinned;
    g_todaySubView = oldTodaySub; g_speedSubView = oldSpeedSub; g_monthlySubView = oldMonthlySub;
    g_appTrendDays = oldTrend; g_kbFocus = oldKb; g_setEdit = oldEdit;
    g_selectedAppKey = oldSel; g_setSearch = oldSearch; g_setEditBuf = oldEditBuf;
    g_anim.scrollSettings = oldSetScroll; g_anim.targetScrollSettings = oldTargetSetScroll;
    g_anim.scrollSpeedHist = oldScrollHist; g_anim.targetScrollSpeedHist = oldTargetHist;
    g_showSettings = oldSettings;
    ApplyUiPrefs(origPrefs, false);
    ClearStubStorage();
    ResetSpeedState();
}

static void TestRound12() {
    const Settings origSet = GetSettings();
    const PopupTab oldTab = g_tab;
    const int oldTrend = g_appTrendDays, oldBucket = g_hoverBucket;
    const float oldHoverAlpha = g_anim.hoverAlpha;
    const REAL oldCx = g_hoverCursorX, oldCy = g_hoverCursorY;
    const std::wstring oldSel = g_selectedAppKey;
    const bool oldSettings = g_showSettings;
    const int32_t today = LocalDayNow();

    // --- 24-hour graph draws each hour's peak rate; the hourly average is only the last resort
    //     and is shown next to the peak in the hover card ---
    {
        // a 45 s burst at 750 kB/s (6 Mbps) inside one hour: hourly average ~9.4 kB/s (75 kbps)
        std::vector<Flow> hours(24);
        hours[12] = Flow{750000ULL * 45ULL, 0};
        hours[13] = Flow{0, 25000ULL * 30ULL};
        std::vector<Flow> peaks(24), five(24 * 12);
        peaks[12] = Flow{750000, 0};                 // hour 12: recorded per-second peak
        five[13 * 12 + 4] = Flow{0, 60000ULL * 300}; // hour 13: fastest 5-minute bucket = 60 kB/s up
        std::vector<double> d, u;
        FillDayHourRates(hours, peaks, five, d, u);
        CHECK(d.size() == 24 && u.size() == 24);
        if (d.size() == 24 && u.size() == 24) {
            CHECK(d[12] == 750000.0 && u[12] == 0.0);                      // peak ring wins
            CHECK(d[13] == 0.0 && fabs(u[13] - 60000.0) < 0.01);           // 5-minute fallback
            CHECK(d[0] == 0.0 && u[0] == 0.0 && d[23] == 0.0 && u[23] == 0.0);
            // the 24-bucket axis follows the burst (>= 750 kB/s = 6 Mbps), not the ~9.4 kB/s average
            CHECK(ThroughputAxisMaxN(d.data(), u.data(), 24, false, origSet) >= 750000.0);
            CHECK((double)(750000ULL * 45ULL) / 3600.0 < 10000.0);
        }
        // the 5-minute fallback also beats a lower partial peak (peak ring started mid-hour):
        // hour 14 has peak 22 kB/s from the last minutes, but a 5-minute bucket of 400 kB/s
        std::vector<Flow> peaks2 = peaks, five2 = five;
        peaks2[14] = Flow{22000, 0};
        five2[14 * 12 + 10] = Flow{400000ULL * 300, 0};
        FillDayHourRates(hours, peaks2, five2, d, u);
        if (d.size() == 24) CHECK(d[14] == 400000.0);
        // no peaks and no 5-minute data (imported day) -> hourly average
        std::vector<Flow> noPeak(24);
        FillDayHourRates(hours, noPeak, std::vector<Flow>(), d, u);
        if (d.size() == 24) CHECK(fabs(d[12] - (double)(750000ULL * 45ULL) / 3600.0) < 0.01);
        // vectors shorter than the hours vector are tolerated
        std::vector<Flow> shortPeak(3);
        shortPeak[0] = Flow{5, 6};
        FillDayHourRates(hours, shortPeak, std::vector<Flow>(), d, u);
        if (d.size() == 24) CHECK(d[0] == 5.0 && u[0] == 6.0 && d[12] < 10000.0);
        // empty hours -> empty output
        FillDayHourRates({}, peaks, five, d, u);
        CHECK(d.empty() && u.empty());

        // HistoryStore peaks: max per hour, rounded bytes/s, cleared by ResetDay / ResetAll
        auto hs = std::make_unique<HistoryStore>();
        CHECK(hs->GetDayHourPeaks(today).size() == 24);
        hs->AddRatePeak(today, 5, 1000.4, 50.6);
        hs->AddRatePeak(today, 5, 800.0, 70.0);      // lower down kept, higher up taken (51 -> 70)
        hs->AddRatePeak(today, 5, 1000.0, 10.0);     // equal down does not replace
        hs->AddRatePeak(today, 5, 0.0, 0.0);         // no-op
        hs->AddRatePeak(today, 5, -50.0, -1.0);      // no-op
        hs->AddRatePeak(today, 6, 0.0, 123.0);       // up only
        std::vector<Flow> pk = hs->GetDayHourPeaks(today);
        CHECK(pk.size() == 24 && pk[5].down == 1000 && pk[5].up == 70 && pk[6].down == 0 && pk[6].up == 123 && pk[4].Total() == 0);
        // AddSample does not invent a peak
        hs->AddSample(today, 5 * 60 + 10, 3600000, 0);
        pk = hs->GetDayHourPeaks(today);
        CHECK(pk[5].down == 1000 && pk[5].up == 70);
        // GetDayFiveMinutes: 288 buckets (hour * 12 + bucket), the sample landed at minute 10 -> bucket 2
        {
            std::vector<Flow> fm = hs->GetDayFiveMinutes(today);
            CHECK(fm.size() == 288 && fm[5 * 12 + 2].down == 3600000 && fm[5 * 12 + 2].up == 0 && fm[0].Total() == 0);
            hs->ResetDay(today);
            fm = hs->GetDayFiveMinutes(today);
            bool fmZero = true; for (const Flow& f : fm) if (f.Total()) fmZero = false;
            CHECK(fm.size() == 288 && fmZero);
        }
        hs->ResetDay(today);
        pk = hs->GetDayHourPeaks(today);
        bool zeroAfterReset = true; for (const Flow& f : pk) if (f.Total()) zeroAfterReset = false;
        CHECK(zeroAfterReset && hs->GetDayHours(today)[5].Total() == 0);
        hs->AddRatePeak(today, 2, 10.0, 20.0);
        hs->ResetAll();
        pk = hs->GetDayHourPeaks(today);
        zeroAfterReset = true; for (const Flow& f : pk) if (f.Total()) zeroAfterReset = false;
        CHECK(zeroAfterReset);

        // persistence: peaks survive save + reload; a pre-peak file (reserved != 2) still loads
        wchar_t sdir[MAX_PATH] = {};
        if (Wh_GetModStoragePath(sdir, MAX_PATH) > 0 && sdir[0]) {
            const std::wstring hp = std::wstring(sdir) + L"\\history.dat";
            const int32_t day = today - 3;
            DeleteFileW(hp.c_str());
            {
                auto st = std::make_unique<HistoryStore>(); st->Init();
                st->AddSample(day, 5 * 60 + 10, 1000000, 200000);
                st->AddRatePeak(day, 5, 750000.0, 40000.0);
                st->AddRatePeak(day, 5, 100000.0, 90000.0);
                st->Checkpoint(true);
            }
            {
                auto st = std::make_unique<HistoryStore>(); st->Init();
                std::vector<Flow> h = st->GetDayHours(day), p = st->GetDayHourPeaks(day);
                CHECK(h.size() == 24 && h[5].down == 1000000 && h[5].up == 200000 && h[4].Total() == 0);
                CHECK(p.size() == 24 && p[5].down == 750000 && p[5].up == 90000 && p[4].Total() == 0);
                CHECK(st->GetDayTotal(day).down == 1000000);
            }
            // old layout: version 1, reserved 0, the four rings only
            {
                HANDLE h = CreateFileW(hp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                CHECK(h != INVALID_HANDLE_VALUE);
                if (h != INVALID_HANDLE_VALUE) {
                    HistoryFileHeader hd{};
                    memcpy(hd.magic, "TNM1", 4);
                    hd.version = 1; hd.minuteSlots = kMinuteSlots; hd.fiveSlots = kFiveMinSlots;
                    hd.hourSlots = kHourSlots; hd.daySlots = kDaySlots; hd.reserved = 0;
                    DWORD wr = 0;
                    WriteFile(h, &hd, sizeof(hd), &wr, nullptr);
                    std::vector<RingEntry> rings((size_t)kMinuteSlots + kFiveMinSlots + kHourSlots + kDaySlots);
                    RingEntry* hour = rings.data() + kMinuteSlots + kFiveMinSlots;
                    RingEntry* dayr = hour + kHourSlots;
                    const int64_t hk = (int64_t)day * 24 + 7;
                    hour[RingSlot(hk, kHourSlots)] = RingEntry{hk, 3600000, 0};
                    dayr[RingSlot((int64_t)day, kDaySlots)] = RingEntry{(int64_t)day, 3600000, 0};
                    WriteFile(h, rings.data(), (DWORD)(rings.size() * sizeof(RingEntry)), &wr, nullptr);
                    CloseHandle(h);
                }
            }
            {
                auto st = std::make_unique<HistoryStore>(); st->Init();
                std::vector<Flow> h = st->GetDayHours(day), p = st->GetDayHourPeaks(day);
                CHECK(h[7].down == 3600000 && st->GetDayTotal(day).down == 3600000);
                bool allZero = true; for (const Flow& f : p) if (f.Total()) allZero = false;
                CHECK(p.size() == 24 && allZero);
            }
            DeleteFileW(hp.c_str());
        }

        // Today tab 24 h drawing with a peak on the current hour stays healthy
        {
            Bitmap bmp(960, 720, PixelFormat32bppPARGB);
            Graphics g(&bmp);
            if (g.GetLastStatus() == Ok) {
                g_tab = PopupTab::Today; g_showSettings = false; g_todaySubView = 0;
                PopupLayout L = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Today);
                Palette pal = MakePalette(origSet);
                PopupFonts F(EffectiveFontFamily(origSet), EffectiveDisplayFamily(origSet), 1.0f, 1.15f);
                const int oR = g_todayRange;
                g_todayRange = 2;
                g.Clear(Color(0, 0, 0, 0));
                DrawTodayTab(g, L, pal, F, origSet, GetLiveInfo());
                g.Flush();
                // Flat graph has no card fill; the top gridline is the always-drawn mark.
                bool anyG = false;
                for (int dy = -1; dy <= 2 && !anyG; dy++)
                    for (int dx = 20; dx < 240 && !anyG; dx += 10) {
                        Color c; bmp.GetPixel((INT)(L.todayPlot.X + dx), (INT)(L.todayPlot.Y) + dy, &c);
                        if (c.GetA() > 0) anyG = true;
                    }
                CHECK(anyG);
                g_todayRange = oR;
            }
        }
    }

    // --- Apps inspector: daily usage is a line graph with a hover detail card ---
    {
        CHECK(DayUsageAxisMax(0) == 0.0);
        CHECK(DayUsageAxisMax(1) == 1.0 && DayUsageAxisMax(8) == 8.0);
        CHECK(DayUsageAxisMax(9) == 1024.0 && DayUsageAxisMax(1024) == 1024.0);
        CHECK(DayUsageAxisMax(1025) == 1.5 * 1024.0 && DayUsageAxisMax(1536) == 1.5 * 1024.0);
        CHECK(DayUsageAxisMax(2ULL * 1024 * 1024) == 2.0 * 1024.0 * 1024.0);
        CHECK(DayUsageAxisMax(6ULL * 1024 * 1024 + 1) == 8.0 * 1024.0 * 1024.0);
        CHECK(DayUsageAxisMax(5ULL * 1024 * 1024 * 1024) == 5.0 * 1024.0 * 1024.0 * 1024.0);

        Bitmap bmp(960, 720, PixelFormat32bppPARGB);
        Graphics g(&bmp);
        if (g.GetLastStatus() == Ok) {
            Palette pal = MakePalette(origSet);
            PopupFonts F(EffectiveFontFamily(origSet), EffectiveDisplayFamily(origSet), 1.0f, 1.15f);
            const RectF plot(40, 300, 700, 68);
            std::vector<Flow> days(7);
            days[5] = Flow{40ULL << 20, 3ULL << 20};
            days[6] = Flow{120ULL << 20, 9ULL << 20};
            // flat week: 0 ceiling, nothing drawn but the frame and zero line
            std::vector<Flow> flat(7);
            CHECK(DrawDailyUsageGraph(g, plot, flat, -1, 0.0f, 1.0f, pal, F, 1.0f) == 0.0);
            // peak day drives the ceiling
            g.Clear(Color(0, 0, 0, 0));
            CHECK(DrawDailyUsageGraph(g, plot, days, -1, 0.0f, 1.0f, pal, F, 1.0f) == DayUsageAxisMax(120ULL << 20));
            g.Flush();
            {
                Color c; bmp.GetPixel((INT)(plot.X + 30), (INT)(plot.Y + 30), &c);
                CHECK(c.GetA() > 0);
            }
            // hover guide + dots at slot 5
            g.Clear(Color(0, 0, 0, 0));
            CHECK(DrawDailyUsageGraph(g, plot, days, 5, 1.0f, 1.0f, pal, F, 1.0f) == DayUsageAxisMax(120ULL << 20));
            g.Flush();
            {
                const REAL hx = plot.X + (5.5f) * (plot.Width / 7.0f);
                Color c; bmp.GetPixel((INT)hx, (INT)plot.Y + 5, &c);
                CHECK(c.GetA() > 100);   // guide line just below the legend row
            }
            // 30-day series and a single-day series both draw
            std::vector<Flow> d30(30);
            for (int i = 0; i < 30; i++) { d30[i].down = (uint64_t)(i + 1) * 2000000ULL; d30[i].up = (uint64_t)(30 - i) * 150000ULL; }
            CHECK(DrawDailyUsageGraph(g, plot, d30, 29, 1.0f, 1.0f, pal, F, 1.0f) == DayUsageAxisMax(30ULL * 2000000ULL));
            std::vector<Flow> d1(1); d1[0] = Flow{5ULL << 20, 1ULL << 20};
            CHECK(DrawDailyUsageGraph(g, plot, d1, 0, 1.0f, 1.0f, pal, F, 1.0f) == DayUsageAxisMax(5ULL << 20));
            CHECK(DrawDailyUsageGraph(g, plot, {}, -1, 0.0f, 1.0f, pal, F, 1.0f) == 0.0);

            // hover detail card: floats above the pointer, inside the inspector card, non-empty
            g.Clear(Color(0, 0, 0, 0));
            const RectF panel(20, 200, 920, 158);
            DrawTrendHoverTip(g, panel, 400, 340, 1.0f, L"17 Dec", Flow{120ULL << 20, 9ULL << 20}, pal, F, 1.0f);
            g.Flush();
            {
                const REAL boxW = 204.0f, boxH = 72.0f, y = 340.0f - 12.0f - boxH, x = 400.0f - boxW / 2.0f;
                Color c; bmp.GetPixel((INT)(x + 8), (INT)(y + boxH - 4), &c);
                CHECK(c.GetA() > 0);
                Color out; bmp.GetPixel((INT)(x - 6), (INT)(y - 6), &out);
                CHECK(out.GetA() == 0);
                // near the left edge the card is clamped inside the panel
                g.Clear(Color(0, 0, 0, 0));
                DrawTrendHoverTip(g, panel, 25, 340, 1.0f, L"17 Dec", Flow{1, 1}, pal, F, 1.0f);
                g.Flush();
                Color in; bmp.GetPixel((INT)(panel.X + 12), (INT)(y + boxH - 4), &in);
                CHECK(in.GetA() > 0);
            }
            // full Apps tab with the inspector graph hovered
            g_tab = PopupTab::Apps; g_showSettings = false;
            g_appTrendDays = 7;
            g_selectedAppKey = L"r12-app";
            PopupLayout LA = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Apps);
            g.Clear(Color(0, 0, 0, 0));
            g_hoverBucket = 5; g_anim.hoverAlpha = 1.0f;
            g_hoverCursorX = LA.appInspPlot.X + LA.appInspPlot.Width * 0.78f;
            g_hoverCursorY = LA.appInspPlot.Y + 40;
            DrawAppsTab(g, LA, pal, F, origSet);
            g.Flush();
            {
                Color c; bmp.GetPixel((INT)(LA.appInspPlot.X + 20), (INT)(LA.appInspPlot.Y + 24), &c);
                CHECK(c.GetA() > 0);
            }
        }
    }

    g_tab = oldTab; g_appTrendDays = oldTrend; g_hoverBucket = oldBucket; g_anim.hoverAlpha = oldHoverAlpha;
    g_hoverCursorX = oldCx; g_hoverCursorY = oldCy; g_selectedAppKey = oldSel; g_showSettings = oldSettings;
}

static void TestRound13() {
    const UiPrefs savedPrefs = GetUiPrefs();
    UiPrefs p = savedPrefs;
    Settings set = GetSettings();
    // Effective monthly cap follows the Windhawk setting until the user sets one in-app.
    p.monthlyCapGB = -1;
    CHECK(EffectiveMonthlyCapGB(set, p) == set.monthlyCapGB);
    p.monthlyCapGB = 0;
    CHECK(EffectiveMonthlyCapGB(set, p) == 0);
    p.monthlyCapGB = 750;
    CHECK(EffectiveMonthlyCapGB(set, p) == 750);

    // Rows: monthly cap slider + typed custom value, and a typed custom value for each rule.
    p.capRules.clear();
    CapRule r; r.limitGB = 750; r.period = kCapPeriodMonthly;
    p.capRules.push_back(r);
    ApplyUiPrefs(p, true);
    {
        std::vector<SetRow> rows = BuildSettingsRows(GetUiPrefs(), L"", 0);
        bool sawCap = false, sawCapText = false, sawRuleText = false, ruleSliderHi = false;
        for (const SetRow& row : rows) {
            if (row.target == SET_MONTHLY_CAP) { sawCap = true; CHECK(row.value == L"750 GB"); }
            if (row.target == SET_MONTHLY_CAP_TEXT) { sawCapText = true; CHECK(row.value == L"750"); CHECK(row.ctl == CTL_TEXT); }
            if (row.target == SET_RULE_LIMIT_TEXT) { sawRuleText = true; CHECK(row.value == L"750"); CHECK(row.ctl == CTL_TEXT); }
            if (row.target == SET_RULE_LIMIT) ruleSliderHi = row.hi == 750;
        }
        CHECK(sawCap); CHECK(sawCapText); CHECK(sawRuleText); CHECK(ruleSliderHi);
    }

    // Typed values commit, clamp, and persist; junk becomes 0 (off), never negative.
    g_setEdit = SetEditCode(SET_MONTHLY_CAP_TEXT, -1);
    g_setEditBuf = L"640";
    CommitSettingsEdit(false);
    CHECK(g_setEdit == kEditNone);
    CHECK(GetUiPrefs().monthlyCapGB == 640);
    CHECK(Wh_GetIntValue(L"UI.MonthlyCapGB", -1) == 640);

    g_setEdit = SetEditCode(SET_MONTHLY_CAP_TEXT, -1);
    g_setEditBuf = L"999999";
    CommitSettingsEdit(false);
    CHECK(GetUiPrefs().monthlyCapGB == 100000);

    g_setEdit = SetEditCode(SET_RULE_LIMIT_TEXT, 0);
    g_setEditBuf = L"512";
    CommitSettingsEdit(false);
    CHECK(GetUiPrefs().capRules.size() == 1 && GetUiPrefs().capRules[0].limitGB == 512);
    {
        std::vector<SetRow> rows = BuildSettingsRows(GetUiPrefs(), L"", 0);
        bool sliderHi = false, textOk = false;
        for (const SetRow& row : rows) {
            if (row.target == SET_RULE_LIMIT) sliderHi = row.hi == 512;
            if (row.target == SET_RULE_LIMIT_TEXT) textOk = row.value == L"512";
        }
        CHECK(sliderHi); CHECK(textOk);
    }
    g_setEdit = SetEditCode(SET_RULE_LIMIT_TEXT, 0);
    g_setEditBuf = L"abc";
    CommitSettingsEdit(false);
    CHECK(GetUiPrefs().capRules[0].limitGB == 0);

    // Slider row: dragging the monthly cap sets it and clamps to 0..200.
    {
        std::vector<SetRow> rows = BuildSettingsRows(GetUiPrefs(), L"", 0);
        const SetRow* capRow = nullptr;
        for (const SetRow& row : rows) if (row.target == SET_MONTHLY_CAP) capRow = &row;
        CHECK(capRow != nullptr);
        if (capRow) {
            UiPrefs q = GetUiPrefs();
            SetSliderValue(q, *capRow, 60);
            CHECK(q.monthlyCapGB == 60);
            SetSliderValue(q, *capRow, 9999);
            CHECK(q.monthlyCapGB == 200);
        }
    }
    ApplyUiPrefs(savedPrefs, true);
}
static void TestRound14() {
    // --- 24 h hover: top apps of a recorded hour, from the per-app hourly buckets ---
    SYSTEMTIME st; GetLocalTime(&st);
    const int32_t day = LocalDayFromSystemTime(st);
    const int hour = 5;
    {
        AppLiveSnap a; a.key = L"r14-big.exe"; a.displayName = L"BigApp"; a.deltaDown = 0; a.deltaUp = 0; a.downBps = 4000.0; a.deltaDown = 900000; a.deltaUp = 100000;
        AppLiveSnap b; b.key = L"r14-mid.exe"; b.displayName = L"MidApp"; b.deltaDown = 0; b.deltaUp = 0; b.downBps = 1000.0; b.deltaDown = 200000; b.deltaUp = 0;
        AppLiveSnap c; c.key = L"r14-small.exe"; c.displayName = L"SmallApp"; c.downBps = 100.0; c.deltaDown = 1000; c.deltaUp = 500;
        AppLiveSnap d; d.key = L"r14-none.exe"; d.displayName = L"IdleApp"; d.downBps = 0.0; d.deltaDown = 0; d.deltaUp = 0;
        g_appStore.UpdateTick({a, b, c, d}, day, hour, true);
        std::vector<AppUseAmount> top = g_appStore.TopAppsForHour(day, hour, 3);
        CHECK(top.size() == 3);
        if (top.size() == 3) {
            CHECK(top[0].name == L"BigApp"); CHECK(top[0].down == 900000.0); CHECK(top[0].up == 100000.0);
            CHECK(top[1].name == L"MidApp"); CHECK(top[2].name == L"SmallApp");
        }
        CHECK(g_appStore.TopAppsForHour(day, 6, 3).empty());
        CHECK(g_appStore.TopAppsForHour(day, 99, 3).empty());
        CHECK(g_appStore.TopAppsForHour(day, hour, 0).empty());
        std::vector<AppUseAmount> one = g_appStore.TopAppsForHour(day, hour, 1);
        CHECK(one.size() == 1 && one[0].name == L"BigApp");
    }

    // --- 60 min hover: in-memory per-minute top apps, with rank, rollover and slot isolation ---
    {
        ResetThroughputHistory();
        auto snap = [](const wchar_t* key, const wchar_t* name, uint64_t d, uint64_t u) {
            AppLiveSnap s; s.key = key; s.displayName = name; s.deltaDown = d; s.deltaUp = u; return s;
        };
        const int64_t m0 = (int64_t)day * 1440 + 600;   // 10:00
        FoldMinuteApps(m0, {snap(L"r14-a", L"Alpha", 500, 100), snap(L"r14-b", L"Beta", 100, 0)}, true);
        FoldMinuteApps(m0, {snap(L"r14-a", L"Alpha", 100, 0), snap(L"r14-c", L"Gamma", 900, 0)}, true);
        // Open minute is visible while it is still accumulating, ranked by total bytes.
        std::vector<AppUseAmount> open = GetMinuteTopApps(m0, 3);
        CHECK(open.size() == 3);
        if (open.size() == 3) {
            CHECK(open[0].name == L"Gamma"); CHECK(open[0].down == 900.0);
            CHECK(open[1].name == L"Alpha"); CHECK(open[1].down == 600.0); CHECK(open[1].up == 100.0);
            CHECK(open[2].name == L"Beta");
        }
        // Paused ticks are ignored.
        FoldMinuteApps(m0, {snap(L"r14-a", L"Alpha", 99999, 0)}, false);
        CHECK(GetMinuteTopApps(m0, 3)[1].down == 600.0);
        // Rollover finalizes m0 into its slot and opens m0+1.
        FoldMinuteApps(m0 + 1, {snap(L"r14-d", L"Delta", 50, 50)}, true);
        std::vector<AppUseAmount> fin = GetMinuteTopApps(m0, 2);
        CHECK(fin.size() == 2);
        if (fin.size() == 2) { CHECK(fin[0].name == L"Gamma"); CHECK(fin[1].name == L"Alpha"); }
        CHECK(GetMinuteTopApps(m0 + 1, 3).size() == 1);
        CHECK(GetMinuteTopApps(m0 + 1, 3)[0].name == L"Delta");
        CHECK(GetMinuteTopApps(m0 - 5, 3).empty());
        CHECK(GetMinuteTopApps(m0, 0).empty());
        // A minute 64 slots later reuses the ring slot: the old minute must not leak into it.
        const int64_t m64 = m0 + kMinuteAppSlots;
        FoldMinuteApps(m64, {}, true);
        CHECK(!GetMinuteTopApps(m64, 3).size() || GetMinuteTopApps(m64, 3)[0].name != L"Gamma");
        ResetThroughputHistory();
        CHECK(GetMinuteTopApps(m0 + 1, 3).empty());
    }

    // --- hover card renders top-app rows for byte amounts (60 min / 24 h) without clipping ---
    {
        Bitmap bmp(360, 300, PixelFormat32bppPARGB);
        Graphics g(&bmp); g.SetSmoothingMode(SmoothingModeAntiAlias); g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.Clear(Color(0, 0, 0, 0));
        Settings set = GetSettings();
        Palette pal = MakePalette(set);
        PopupFonts F(L"Segoe UI", L"Segoe UI Semibold", 1.0f, 1.0f);
        TputSecondApps apps; apps.count = 2;
        apps.apps[0].name = L"BigApp"; apps.apps[0].downBps = 900.0 * 1024.0 * 1024.0; apps.apps[0].upBps = 100.0 * 1024.0 * 1024.0;
        apps.apps[1].name = L"MidApp"; apps.apps[1].downBps = 40.0 * 1024.0 * 1024.0;
        const RectF panel(10, 20, 340, 240);
        DrawRateHoverTip(g, panel, 180, 250, 1.0f, L"14:00" + std::wstring(L"\u2013") + L"15:00", 12.0e6, 1.5e6, false, pal, F, set, 1.0f,
                         &apps, 0.0f, false, 4.0e6, 0.8e6, true);
        g.Flush();
        // Card: peak + avg rows plus two app rows => 74 + 5 + 2*19 + 3 = 120 px tall, above the pointer.
        Color c; bmp.GetPixel(178, (INT)(250 - 12 - 2), &c);
        CHECK(c.GetA() > 0);
        Color out; bmp.GetPixel(178, 250 - 4, &out);
        CHECK(out.GetA() == 0);
        // No app list -> plain small card again.
        g.Clear(Color(0, 0, 0, 0));
        DrawRateHoverTip(g, panel, 180, 250, 1.0f, L"14:00", 12.0e6, 1.5e6, false, pal, F, set, 1.0f);
        g.Flush();
        Color c2; bmp.GetPixel(178, (INT)(250 - 12 - 2), &c2);
        CHECK(c2.GetA() > 0);
    }

    // --- tab swap: fade-through draws both tabs mid-transition and ends clean ---
    {
        const PopupTab oldTab = g_tab; const bool oldSettings = g_showSettings;
        const float oldSlide = g_anim.tabSlide; const int oldDir = g_anim.tabDir; const PopupTab oldPrev = g_anim.prevTab;
        const float oldOpen = g_anim.openReveal;
        g_showSettings = false; g_anim.openReveal = 1.0f;
        const float scales[2] = {1.0f, 1.25f};
        for (float s : scales) {
            const PopupLayout L = BuildPopupLayoutFor((int)std::ceil(960 * s), (int)std::ceil(720 * s), s, (int)PopupTab::Daily);
            Settings set = GetSettings();
            const int bw = (int)std::ceil(L.W), bh = (int)std::ceil(L.H);
            Bitmap a(bw, bh, PixelFormat32bppPARGB), b(bw, bh, PixelFormat32bppPARGB), c(bw, bh, PixelFormat32bppPARGB);
            auto render = [&](Bitmap& bm) {
                Graphics gg(&bm); gg.SetSmoothingMode(SmoothingModeAntiAlias); gg.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
                DrawPopupContent(gg, L, set, GetLiveInfo()); gg.Flush();
            };
            g_tab = PopupTab::Daily; g_anim.tabDir = 0; g_anim.tabSlide = 1.0f; g_anim.prevTab = PopupTab::Daily;
            render(a);
            g_tab = PopupTab::Today; g_anim.tabDir = 0; g_anim.tabSlide = 1.0f; g_anim.prevTab = PopupTab::Today;
            render(b);
            // Mid-transition Today (from Daily): must differ from both end states inside the content area.
            g_tab = PopupTab::Today; g_anim.prevTab = PopupTab::Daily; g_anim.tabDir = -1; g_anim.tabSlide = 0.45f;
            render(c);
            int diffA = 0, diffB = 0;
            const int cy0 = (int)(L.contentY + 40 * s), cy1 = (int)(L.contentBottom - 30 * s);
            for (int y = cy0; y < cy1; y += 3) for (int x = (int)(L.m + 30 * s); x < (int)(L.W - L.m - 30 * s); x += 3) {
                Color pa, pb, pc; a.GetPixel(x, y, &pa); b.GetPixel(x, y, &pb); c.GetPixel(x, y, &pc);
                if (memcmp(&pa, &pc, sizeof(Color)) != 0) diffA++;
                if (memcmp(&pb, &pc, sizeof(Color)) != 0) diffB++;
            }
            CHECK(diffA > 20); CHECK(diffB > 20);
            // Outside the content clip (the header) the mid-transition frame matches the resting Today frame.
            {
                Color hb, hc; b.GetPixel((int)(L.W / 2), (int)(L.tabsOuter.Y + L.tabsOuter.Height / 2), &hb);
                c.GetPixel((int)(L.W / 2), (int)(L.tabsOuter.Y + L.tabsOuter.Height / 2), &hc);
                CHECK(hb.GetA() == hc.GetA() && hb.GetR() == hc.GetR() && hb.GetG() == hc.GetG() && hb.GetB() == hc.GetB());
            }
            // Transition finishes: at tabSlide 1 the frame is identical to the resting Today frame.
            g_anim.tabSlide = 1.0f; render(c);
            int diffEnd = 0;
            for (int y = cy0; y < cy1; y += 4) for (int x = (int)(L.m + 40 * s); x < (int)(L.W - L.m - 40 * s); x += 4) {
                Color pb, pc; b.GetPixel(x, y, &pb); c.GetPixel(x, y, &pc);
                if (memcmp(&pb, &pc, sizeof(Color)) != 0) diffEnd++;
            }
            CHECK(diffEnd == 0);
        }
        g_tab = oldTab; g_showSettings = oldSettings; g_anim.tabSlide = oldSlide; g_anim.tabDir = oldDir; g_anim.prevTab = oldPrev; g_anim.openReveal = oldOpen;
    }
}

static void TestRound15() {
    // --- "Test all": fresh tester results are skipped and kept, nothing is cleared up front ---
    {
        const uint64_t now = SpeedUnixNow();   // the cooldown check compares against the real clock
        SpeedResult fresh; fresh.valid = true; fresh.whenUnix = now - 60;
        SpeedResult edge; edge.valid = true; edge.whenUnix = now - kSpeedSkipFreshSecs;
        SpeedResult young; young.valid = true; young.whenUnix = now - kSpeedSkipFreshSecs + 1;
        SpeedResult old; old.valid = true; old.whenUnix = now - kSpeedSkipFreshSecs - 1;
        SpeedResult invalid; invalid.valid = false; invalid.whenUnix = now - 5;
        SpeedResult canceled; canceled.valid = true; canceled.canceled = true; canceled.whenUnix = now - 5;
        SpeedResult future; future.valid = true; future.whenUnix = now + 5;
        SpeedResult zero; zero.valid = true; zero.whenUnix = 0;
        CHECK(SpeedResultFresh(fresh, now, kSpeedSkipFreshSecs));
        CHECK(SpeedResultFresh(young, now, kSpeedSkipFreshSecs));
        CHECK(!SpeedResultFresh(edge, now, kSpeedSkipFreshSecs));
        CHECK(!SpeedResultFresh(old, now, kSpeedSkipFreshSecs));
        CHECK(!SpeedResultFresh(invalid, now, kSpeedSkipFreshSecs));
        CHECK(!SpeedResultFresh(canceled, now, kSpeedSkipFreshSecs));
        CHECK(!SpeedResultFresh(future, now, kSpeedSkipFreshSecs));
        CHECK(!SpeedResultFresh(zero, now, kSpeedSkipFreshSecs));
        CHECK(kSpeedSkipFreshSecs == 20 * 60);

        ResetSpeedState();
        {
            std::lock_guard<std::mutex> lock(g_speedMx);
            SpeedEnsureTablesLocked();
            g_testerResults[0].valid = true; g_testerResults[0].whenUnix = now - 30;                       // fresh -> skipped
            g_testerResults[1].valid = true; g_testerResults[1].whenUnix = now - kSpeedSkipFreshSecs - 10; // stale -> runs
            g_testerResults[2].valid = false; g_testerResults[2].whenUnix = now - 10;                      // no real result -> runs
            g_testerResults[3].valid = true; g_testerResults[3].canceled = true; g_testerResults[3].whenUnix = now - 10; // canceled -> runs
            g_testerResults[4].valid = true; g_testerResults[4].whenUnix = now - 10;                       // fresh but rate-limited -> limited
        }
        g_testerCooldown[4].store(now + 600);
        CHECK(SpeedTesterIsFresh(0, now));
        CHECK(!SpeedTesterIsFresh(1, now));
        CHECK(!SpeedTesterIsFresh(-1, now));
        CHECK(!SpeedTesterIsFresh(kSpeedSourceCount, now));
        std::vector<int> toRun; int skippedFresh = -1, skippedLimited = -1;
        SpeedSweepPlan(now, toRun, skippedFresh, skippedLimited);
        CHECK(skippedFresh == 1); CHECK(skippedLimited == 1);
        CHECK(toRun.size() == (size_t)(kSpeedSourceCount - 2));
        bool has0 = false, has1 = false, has2 = false, has3 = false, has4 = false, hasLast = false;
        for (int i : toRun) {
            if (i == 0) has0 = true; if (i == 4) has4 = true; if (i == 1) has1 = true;
            if (i == 2) has2 = true; if (i == 3) has3 = true; if (i == kSpeedSourceCount - 1) hasLast = true;
        }
        CHECK(!has0); CHECK(!has4); CHECK(has1); CHECK(has2); CHECK(has3); CHECK(hasLast);
        // Once the cooldown ends the fifth tester has a fresh result too, so it is skipped as fresh.
        g_testerCooldown[4].store(0);
        SpeedSweepPlan(now, toRun, skippedFresh, skippedLimited);
        CHECK(skippedFresh == 2); CHECK(skippedLimited == 0);
        CHECK(toRun.size() == (size_t)(kSpeedSourceCount - 2));
        for (int i : toRun) CHECK(i != 0 && i != 4);

        // A failed, invalid or canceled run leaves the stored result alone; only a completed run replaces it.
        const uint64_t keepWhen = g_testerResults[1].whenUnix;
        SpeedResult bad; bad.id = g_testerResults[1].id; bad.valid = false; bad.whenUnix = now;
        SpeedStoreTesterResult(1, bad, true);
        CHECK(g_testerResults[1].whenUnix == keepWhen);
        SpeedStoreTesterResult(1, bad, false);
        CHECK(g_testerResults[1].whenUnix == keepWhen);
        SpeedResult good; good.id = g_testerResults[1].id; good.valid = true; good.whenUnix = now; good.downMbps = 77.5;
        SpeedStoreTesterResult(1, good, true);
        CHECK(g_testerResults[1].whenUnix == now); CHECK(g_testerResults[1].downMbps == 77.5);
        CHECK(SpeedTesterIsFresh(1, now));
        // The skipped fresh tester kept its own result untouched.
        CHECK(g_testerResults[0].whenUnix == now - 30);
        CHECK(g_testerResults[0].valid && !g_testerResults[0].canceled);
        ResetSpeedState();
    }

    // --- app right-click menu: row hit-testing, menu contents per row kind, script builder ---
    {
        const RectF view(10.0f, 100.0f, 200.0f, 102.0f);
        const REAL rowH = 34.0f;
        CHECK(ListRowIndexAtPoint(view, 0.0f, rowH, 3, POINT{20, 100}) == 0);
        CHECK(ListRowIndexAtPoint(view, 0.0f, rowH, 3, POINT{20, 133}) == 0);
        CHECK(ListRowIndexAtPoint(view, 0.0f, rowH, 3, POINT{20, 134}) == 1);
        CHECK(ListRowIndexAtPoint(view, 0.0f, rowH, 3, POINT{20, 201}) == 2);
        CHECK(ListRowIndexAtPoint(view, 0.0f, rowH, 3, POINT{20, 202}) == -1);
        CHECK(ListRowIndexAtPoint(view, 0.0f, rowH, 3, POINT{9, 110}) == -1);
        CHECK(ListRowIndexAtPoint(view, 0.0f, rowH, 3, POINT{210, 110}) == -1);
        CHECK(ListRowIndexAtPoint(view, 0.0f, rowH, 2, POINT{20, 180}) == -1);   // past the last row
        CHECK(ListRowIndexAtPoint(view, 34.0f, rowH, 3, POINT{20, 100}) == 1);   // scrolled by one row
        CHECK(ListRowIndexAtPoint(view, 68.0f, rowH, 3, POINT{20, 100}) == 2);   // scrolled by two rows
        CHECK(ListRowIndexAtPoint(view, 68.0f, rowH, 3, POINT{20, 134}) == -1);  // the next row is past the end
        CHECK(ListRowIndexAtPoint(view, -34.0f, rowH, 3, POINT{20, 110}) == -1); // rubber-band overscroll above row 0
        CHECK(ListRowIndexAtPoint(view, 0.0f, rowH, 0, POINT{20, 110}) == -1);
        CHECK(ListRowIndexAtPoint(view, 0.0f, 0.0f, 3, POINT{20, 110}) == -1);

        auto grayed = [](HMENU m, UINT id) -> bool {
            const UINT st = GetMenuState(m, id, MF_BYCOMMAND);
            return st != (UINT)-1 && (st & (MF_GRAYED | MF_DISABLED)) != 0;
        };
        auto textAt = [](HMENU m, int pos) -> std::wstring {
            wchar_t buf[128] = {}; GetMenuStringW(m, (UINT)pos, buf, 128, MF_BYPOSITION); return std::wstring(buf);
        };
        auto findId = [](HMENU m, UINT id) -> int {
            const int n = GetMenuItemCount(m);
            for (int i = 0; i < n; i++) if (GetMenuItemID(m, (UINT)i) == id) return i;
            return -1;
        };

        AppRowView app; app.key = L"app:notepad.exe"; app.displayName = L"Notepad"; app.exePath = L"C:\\Windows\\System32\\notepad.exe"; app.isService = false;
        HMENU m = CreatePopupMenu();
        CHECK(m != nullptr);
        if (m) {
            CHECK(BuildAppMenu(m, app));
            CHECK(GetMenuItemCount(m) == 10);
            CHECK(textAt(m, 0) == L"Notepad");
            CHECK(grayed(m, 0));                                   // caption row is not clickable
            CHECK(textAt(m, findId(m, IDM_APP_INSPECT)) == L"Inspect details" && !grayed(m, IDM_APP_INSPECT));
            CHECK(textAt(m, findId(m, IDM_APP_COPY_NAME)) == L"Copy name" && !grayed(m, IDM_APP_COPY_NAME));
            CHECK(textAt(m, findId(m, IDM_APP_COPY_PATH)) == L"Copy file path" && !grayed(m, IDM_APP_COPY_PATH));
            CHECK(textAt(m, findId(m, IDM_APP_COPY_USAGE)) == L"Copy usage" && !grayed(m, IDM_APP_COPY_USAGE));
            CHECK(textAt(m, findId(m, IDM_APP_OPEN_LOCATION)) == L"Open file location" && !grayed(m, IDM_APP_OPEN_LOCATION));
            CHECK(textAt(m, findId(m, IDM_APP_END_TASK)) == L"End task" && !grayed(m, IDM_APP_END_TASK));
            CHECK(textAt(m, findId(m, IDM_APP_BLOCK)) == L"Block connection" && !grayed(m, IDM_APP_BLOCK));
            CHECK(findId(m, IDM_APP_END_TASK) > findId(m, IDM_APP_OPEN_LOCATION));
            DestroyMenu(m);
        }
        // Row without an executable (bare pid row): path actions and blocking are disabled, the rest stays.
        AppRowView bare; bare.key = L"app:pid_1234"; bare.displayName = L"Mystery"; bare.isService = false;
        m = CreatePopupMenu();
        if (m) {
            CHECK(BuildAppMenu(m, bare));
            CHECK(GetMenuItemCount(m) == 10);
            CHECK(grayed(m, IDM_APP_COPY_PATH));
            CHECK(grayed(m, IDM_APP_OPEN_LOCATION));
            CHECK(grayed(m, IDM_APP_BLOCK));
            CHECK(!grayed(m, IDM_APP_INSPECT));
            CHECK(!grayed(m, IDM_APP_COPY_NAME));
            CHECK(!grayed(m, IDM_APP_COPY_USAGE));
            CHECK(!grayed(m, IDM_APP_END_TASK));
            DestroyMenu(m);
        }
        // Service row: "Stop service" instead of "End task", and no block entry (svchost hosts many services).
        AppRowView svc; svc.key = L"svc:wuserv"; svc.displayName = L"Windows Update"; svc.exePath = L"C:\\Windows\\System32\\svchost.exe"; svc.isService = true;
        m = CreatePopupMenu();
        if (m) {
            CHECK(BuildAppMenu(m, svc));
            CHECK(GetMenuItemCount(m) == 9);
            CHECK(textAt(m, findId(m, IDM_APP_END_TASK)) == L"Stop service" && !grayed(m, IDM_APP_END_TASK));
            CHECK(GetMenuState(m, IDM_APP_BLOCK, MF_BYCOMMAND) == (UINT)-1);
            DestroyMenu(m);
        }
        // System (kernel) row: nothing to end, stop or block.
        AppRowView sys; sys.key = L"svc:system"; sys.displayName = L"System"; sys.isService = true;
        m = CreatePopupMenu();
        if (m) {
            CHECK(BuildAppMenu(m, sys));
            CHECK(GetMenuItemCount(m) == 9);
            CHECK(grayed(m, IDM_APP_END_TASK));
            CHECK(GetMenuState(m, IDM_APP_BLOCK, MF_BYCOMMAND) == (UINT)-1);
            DestroyMenu(m);
        }
        CHECK(!BuildAppMenu(nullptr, app));

        // Blocked app: the block entry flips to "Unblock connection".
        SetAppBlockedKey(L"app:notepad.exe", true);
        m = CreatePopupMenu();
        if (m) {
            CHECK(BuildAppMenu(m, app));
            CHECK(textAt(m, findId(m, IDM_APP_BLOCK)) == L"Unblock connection");
            DestroyMenu(m);
        }
        SetAppBlockedKey(L"app:notepad.exe", false);

        // "Copy usage" text: name, sub-label and the timeframe's down / up / total bytes.
        AppRowView used = app; used.subLabel = L"3 processes"; used.periodFlow.down = 1024.0 * 1024.0; used.periodFlow.up = 512.0 * 1024.0;
        const std::wstring sum = BuildAppUsageSummary(used);
        CHECK(sum.find(L"Notepad") == 0);
        CHECK(sum.find(L"3 processes") != std::wstring::npos);
        CHECK(sum.find(FormatBytes(1024.0 * 1024.0)) != std::wstring::npos);
        CHECK(sum.find(FormatBytes(512.0 * 1024.0)) != std::wstring::npos);
        CHECK(sum.find(FormatBytes(1536.0 * 1024.0)) != std::wstring::npos);
        AppRowView bareSum = bare; bareSum.subLabel.clear();
        CHECK(BuildAppUsageSummary(bareSum).find(L"Mystery") == 0);

        // Firewall rule script: one named rule per app; add creates the outbound block, remove only deletes.
        const std::wstring rule = FirewallRuleNameForApp(app.key);
        CHECK(rule == L"Tray Network Meter - Block app:notepad.exe");
        const std::wstring add = BuildFirewallRuleScript(rule, L"C:\\Program Files\\O'Brien\\tool.exe", true);
        CHECK(add.find(L"$rule = 'Tray Network Meter - Block app:notepad.exe'") != std::wstring::npos);
        CHECK(add.find(L"Remove-NetFirewallRule -DisplayName $rule") != std::wstring::npos);
        CHECK(add.find(L"New-NetFirewallRule -DisplayName $rule -Direction Outbound -Program 'C:\\Program Files\\O''Brien\\tool.exe' -Action Block") != std::wstring::npos);
        CHECK(add.find(L"exit 0") != std::wstring::npos);
        const std::wstring rem = BuildFirewallRuleScript(rule, L"C:\\x.exe", false);
        CHECK(rem.find(L"New-NetFirewallRule") == std::wstring::npos);
        CHECK(rem.find(L"Remove-NetFirewallRule -DisplayName $rule") != std::wstring::npos);
        CHECK(rem.find(L"exit 0") != std::wstring::npos);

        // End task / Stop service refuse what they must not touch, and say why (nothing is terminated here).
        std::wstring err;
        CHECK(EndAppProcesses(svc, err) == 0 && !err.empty());
        AppRowView exp = app; exp.key = L"app:explorer.exe";
        CHECK(EndAppProcesses(exp, err) == 0 && err.find(L"Explorer") != std::wstring::npos);
        AppRowView sysProt; sysProt.key = L"app:pid_4"; sysProt.displayName = L"System";
        CHECK(EndAppProcesses(sysProt, err) == 0 && !err.empty());
        wchar_t selfKey[64]; swprintf(selfKey, 64, L"app:pid_%lu", (unsigned long)GetCurrentProcessId());
        AppRowView selfApp; selfApp.key = selfKey; selfApp.displayName = L"Self";
        CHECK(EndAppProcesses(selfApp, err) == 0 && err.find(L"this process") != std::wstring::npos);
        AppRowView ghost; ghost.key = L"app:tnm_no_such_process_xyz.exe"; ghost.displayName = L"Ghost";
        CHECK(EndAppProcesses(ghost, err) == 0 && !err.empty());
        AppRowView noExe; noExe.key = L"svc:system"; noExe.displayName = L"NoExe";
        CHECK(EndAppProcesses(noExe, err) == 0 && !err.empty());
        CHECK(!StopAppService(app, err) && !err.empty());
        CHECK(!StopAppService(sys, err) && !err.empty());
        AppRowView ghostSvc; ghostSvc.key = L"svc:tnm_no_such_service_xyz"; ghostSvc.displayName = L"GhostSvc"; ghostSvc.isService = true;
        CHECK(!StopAppService(ghostSvc, err) && !err.empty());

        // Blocked list: persisted as lines, case-insensitive lookup, unknown removal is a no-op.
        CHECK(SetAppBlockedKey(L"app:block-a.exe", true));
        CHECK(SetAppBlockedKey(L"app:block-b.exe", true));
        CHECK(IsAppBlocked(L"app:block-a.exe"));
        CHECK(IsAppBlocked(L"APP:BLOCK-B.EXE"));
        CHECK(!IsAppBlocked(L"app:block-c.exe"));
        CHECK(!IsAppBlocked(L""));
        std::wstring stored = ReadStoredValue(L"UI.BlockedApps");
        CHECK(stored.find(L"app:block-a.exe") != std::wstring::npos && stored.find(L"app:block-b.exe") != std::wstring::npos);
        CHECK(!SetAppBlockedKey(L"app:block-c.exe", false));
        CHECK(IsAppBlocked(L"app:block-a.exe"));
        CHECK(SetAppBlockedKey(L"app:block-a.exe", false));
        CHECK(!IsAppBlocked(L"app:block-a.exe"));
        CHECK(IsAppBlocked(L"app:block-b.exe"));
        stored = ReadStoredValue(L"UI.BlockedApps");
        CHECK(stored.find(L"app:block-a.exe") == std::wstring::npos && stored.find(L"app:block-b.exe") != std::wstring::npos);
        CHECK(SetAppBlockedKey(L"app:block-b.exe", false));
        CHECK(!IsAppBlocked(L"app:block-b.exe"));
        CHECK(ReadStoredValue(L"UI.BlockedApps").empty());
        CHECK(!SetAppBlockedKey(L"", true));

        // Menu commands: Inspect opens the Apps tab on the app; copy / end-task commands report via toast.
        {
            const PopupTab oldTab = g_tab; const std::wstring oldKey = g_selectedAppKey; const bool oldSettings = g_showSettings;
            const std::wstring oldToast = g_anim.toastText; const bool oldToastOk = g_anim.toastSuccess;
            g_showSettings = false; g_tab = PopupTab::Daily;
            RunAppCommand(nullptr, IDM_APP_INSPECT, app);
            CHECK(g_tab == PopupTab::Apps);
            CHECK(g_selectedAppKey == L"app:notepad.exe");
            RunAppCommand(nullptr, IDM_APP_COPY_NAME, app);
            CHECK(g_anim.toastText == L"Copied name: Notepad" || g_anim.toastText == L"Couldn't copy to the clipboard");
            CHECK(g_anim.toastText == L"Copied name: Notepad" || !g_anim.toastSuccess);
            RunAppCommand(nullptr, IDM_APP_COPY_USAGE, used);
            CHECK(g_anim.toastText == L"Copied usage" || g_anim.toastText == L"Couldn't copy to the clipboard");
            RunAppCommand(nullptr, IDM_APP_COPY_PATH, app);
            CHECK(g_anim.toastText == L"Copied file path" || g_anim.toastText == L"Couldn't copy to the clipboard");
            RunAppCommand(nullptr, IDM_APP_COPY_PATH, bare);
            CHECK(g_anim.toastText.find(L"No file path") != std::wstring::npos && !g_anim.toastSuccess);
            RunAppCommand(nullptr, IDM_APP_OPEN_LOCATION, bare);
            CHECK(g_anim.toastText.find(L"No file path") != std::wstring::npos && !g_anim.toastSuccess);
            RunAppCommand(nullptr, IDM_APP_END_TASK, ghost);
            CHECK(g_anim.toastText == L"It isn't running" && !g_anim.toastSuccess);
            RunAppCommand(nullptr, IDM_APP_END_TASK, ghostSvc);
            CHECK(!g_anim.toastText.empty() && !g_anim.toastSuccess);
            // An unknown command id changes nothing.
            RunAppCommand(nullptr, 99999, app);
            g_anim.toastText = oldToast; g_anim.toastSuccess = oldToastOk;
            g_tab = oldTab; g_selectedAppKey = oldKey; g_showSettings = oldSettings;
        }
    }
}

// ===========================================================================
// Round 16: flat dark home-screen redesign (design tokens, 56px chrome, hero, graph, table)
// ===========================================================================
static void TestRound16() {
    const Settings origSet = GetSettings();
    const int oldScale = g_textScalePct.load();
    const PopupTab oldTab = g_tab;
    const bool oConn = g_connected.load(), oCombined = g_combined.load();
    const bool oShowSettings = g_showSettings;
    auto midOf = [](const RectF& r) { POINT p; p.x = (LONG)(r.X + r.Width / 2); p.y = (LONG)(r.Y + r.Height / 2); return p; };

    // --- design tokens: the dark palette matches the spec exactly ---
    {
        Settings ds = origSet; ds.theme = ThemeMode::Dark;
        Palette p = MakePalette(ds);
        CHECK(!p.light);
        CHECK(p.ground.GetR() == 0x0E && p.ground.GetG() == 0x10 && p.ground.GetB() == 0x12);
        CHECK(p.surface.GetR() == 0x1C && p.surface.GetG() == 0x20 && p.surface.GetB() == 0x24);
        CHECK(p.surface2.GetR() == 0x16 && p.surface2.GetG() == 0x1A && p.surface2.GetB() == 0x1D);
        CHECK(p.hairline.GetR() == 0x23 && p.hairline.GetG() == 0x27 && p.hairline.GetB() == 0x2B);
        CHECK(p.hairlineBright.GetR() == 0x3A && p.hairlineBright.GetG() == 0x40 && p.hairlineBright.GetB() == 0x46);
        CHECK(p.text.GetR() == 0xEC && p.text.GetG() == 0xEE && p.text.GetB() == 0xF0);
        CHECK(p.muted.GetR() == 0x9A && p.muted.GetG() == 0xA1 && p.muted.GetB() == 0xA8);
        CHECK(p.faint.GetR() == 0x7A && p.faint.GetG() == 0x82 && p.faint.GetB() == 0x8A);
        CHECK(p.down.GetR() == 0x5C && p.down.GetG() == 0xC8 && p.down.GetB() == 0xB4);
        CHECK(p.accent.GetR() == 0x5C && p.accent.GetG() == 0xC8 && p.accent.GetB() == 0xB4);
        CHECK(p.up.GetR() == 0xE5 && p.up.GetG() == 0xA8 && p.up.GetB() == 0x4B);
        CHECK(p.danger.GetR() == 0xE5 && p.danger.GetG() == 0x85 && p.danger.GetB() == 0x7D);
        CHECK(p.tooltipBg.GetR() == 0x1C && p.tooltipBorder.GetR() == 0x3A);
        CHECK(p.pillTopSheen.GetA() == 0);   // flat pill: no gloss
        // Light "Coffee White" branch is kept.
        Settings ls = origSet; ls.theme = ThemeMode::Light;
        Palette pl = MakePalette(ls);
        CHECK(pl.light && pl.ground.GetR() == 0xF4 && pl.text.GetR() == 0x1D);
    }

    // --- fonts: every number gets a monospace design face ---
    {
        const std::wstring mono = DesignMonoFamily();
        CHECK(!mono.empty());
        CHECK(mono == L"JetBrains Mono" || mono == L"Cascadia Mono" || mono == L"Consolas" || mono == ResolveDisplayFamily(L""));
        const std::wstring ui = DesignUiFamily();
        CHECK(ui == L"Instrument Sans" || ui == L"Instrument Sans Text" || ui.empty());
        Settings set = origSet;
        PopupFonts F(EffectiveFontFamily(set), EffectiveDisplayFamily(set), 1.0f, 1.15f);
        CHECK(F.numDisplay.GetSize() > F.numTitle.GetSize() && F.numTitle.GetSize() > F.numStat.GetSize() && F.numStat.GetSize() > F.mono.GetSize());
        CHECK(F.mono.GetSize() >= F.monoSmall.GetSize() && F.wordmark.GetSize() > F.body.GetSize());
    }

    // --- chrome: 56px header (wordmark, underline tabs, Pause + Settings), 56px footer ---
    {
        g_showSettings = false; g_tab = PopupTab::Today; g_todaySubView = 1;
        PopupLayout L = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Today);
        CHECK(L.contentOk);
        CHECK(fabsf(L.m - 24.0f) < 0.01f);
        CHECK(fabsf(L.headerBottom - 64.0f) < 0.01f);
        CHECK(fabsf(L.footerTop - 664.0f) < 0.01f);
        // Round 18: four 32px flat icon buttons (Pin, Pause, Settings, Close), 8px apart, Close
        // nearest the right edge at 24px, all vertically centred in the header.
        CHECK(fabsf(L.closeBtn.Width - 32.0f) < 0.01f && fabsf(L.closeBtn.Height - 32.0f) < 0.01f);
        CHECK(fabsf(L.settingsBtn.Width - 32.0f) < 0.01f && fabsf(L.settingsBtn.Height - 32.0f) < 0.01f);
        CHECK(fabsf(L.pauseBtn.Width - 32.0f) < 0.01f && fabsf(L.pauseBtn.Height - 32.0f) < 0.01f);
        CHECK(fabsf(L.pinBtn.Width - 32.0f) < 0.01f && fabsf(L.pinBtn.Height - 32.0f) < 0.01f);
        CHECK(fabsf(L.closeBtn.GetRight() - (960.0f - 24.0f)) < 0.05f);
        CHECK(fabsf((L.closeBtn.X - L.settingsBtn.GetRight()) - 8.0f) < 0.05f);
        CHECK(fabsf((L.settingsBtn.X - L.pauseBtn.GetRight()) - 8.0f) < 0.05f);
        CHECK(fabsf((L.pauseBtn.X - L.pinBtn.GetRight()) - 8.0f) < 0.05f);
        CHECK(fabsf(L.pinBtn.Y - (8.0f + (56.0f - 32.0f) / 2.0f)) < 0.05f);
        CHECK(fabsf(L.closeBtn.Y - L.pinBtn.Y) < 0.05f && fabsf(L.settingsBtn.Y - L.pinBtn.Y) < 0.05f && fabsf(L.pauseBtn.Y - L.pinBtn.Y) < 0.05f);
        // Theme stays in Settings in the header
        CHECK(L.themeBtn.Width <= 0);
        // tabs sit between the brand block and Pin, 5px clear of the header hairline
        CHECK(L.brandRect.X == 24.0f && L.brandRect.Height == 56.0f);
        CHECK(L.tabsOuter.X > L.brandRect.GetRight() && L.tabsOuter.GetRight() <= L.pinBtn.X + 0.05f);
        CHECK(fabsf(L.tabsOuter.GetBottom() - (L.headerBottom - 5.0f)) < 0.05f);
        CHECK(fabsf(L.tabs[1].Width - L.tabs[0].Width) < 0.05f && fabsf(L.tabs[0].X - L.tabsOuter.X) < 0.05f);
        // footer buttons: 32px tall, centred in the 56px footer, 10px apart, 24px from the right edge
        CHECK(fabsf(L.exportBtn.Width - 112.0f) < 0.05f && fabsf(L.exportBtn.Height - 32.0f) < 0.05f);
        CHECK(fabsf(L.resetBtn.Width - 104.0f) < 0.05f && fabsf(L.resetBtn.Height - 32.0f) < 0.05f);
        CHECK(fabsf(L.exportBtn.GetRight() - (960.0f - 24.0f)) < 0.05f);
        CHECK(fabsf((L.exportBtn.X - L.resetBtn.GetRight()) - 10.0f) < 0.05f);
        CHECK(fabsf(L.exportBtn.Y - (L.footerTop + (56.0f - 32.0f) / 2.0f)) < 0.05f);
        CHECK(fabsf(L.resetBtn.Y - L.exportBtn.Y) < 0.05f);
        CHECK(fabsf(L.sourcePill.X - 24.0f) < 0.05f && L.sourcePill.Width > 80.0f && fabsf(L.sourcePill.Height - 32.0f) < 0.05f);
        CHECK(L.sourcePill.GetRight() <= L.resetBtn.X - 12.0f);
        CHECK(fabsf(L.contentY - (L.headerBottom + 20.0f)) < 0.05f);
        CHECK(fabsf(L.contentBottom - (L.footerTop - 16.0f)) < 0.05f);

        // hit testing: Pin, Pause, Settings and Close all hit; the 8px gaps between them are dead
        CHECK(PopupHitTest(L, midOf(L.pinBtn)) == HIT_PIN);
        CHECK(PopupHitTest(L, midOf(L.pauseBtn)) == HIT_PAUSE);
        CHECK(PopupHitTest(L, midOf(L.settingsBtn)) == HIT_SETTINGS);
        CHECK(PopupHitTest(L, midOf(L.closeBtn)) == HIT_CLOSE);
        POINT gapPinPause = {(LONG)(L.pinBtn.GetRight() + 4), (LONG)(L.pinBtn.Y + 16)};
        CHECK(PopupHitTest(L, gapPinPause) == HIT_NONE);
        POINT gapSetClose = {(LONG)(L.settingsBtn.GetRight() + 4), (LONG)(L.settingsBtn.Y + 16)};
        CHECK(PopupHitTest(L, gapSetClose) == HIT_NONE);
        CHECK(PopupHitTest(L, midOf(L.exportBtn)) == HIT_EXPORT);
        CHECK(PopupHitTest(L, midOf(L.resetBtn)) == HIT_RESET);
        CHECK(PopupHitTest(L, midOf(L.sourcePill)) == HIT_SOURCE);

        // the same 56px chrome holds at the minimum window and at 1.25 scale
        PopupLayout LM = BuildPopupLayoutFor(560, 500, 1.0f, (int)PopupTab::Today);
        CHECK(LM.contentOk && fabsf(LM.headerBottom - 64.0f) < 0.05f && fabsf(LM.footerTop - 444.0f) < 0.05f);
        CHECK(LM.tabsOuter.X >= LM.brandRect.GetRight() && LM.tabsOuter.GetRight() <= LM.pinBtn.X + 0.05f);
        CHECK(LM.pinBtn.X >= LM.tabsOuter.GetRight() - 0.05f && LM.closeBtn.GetRight() <= 560.0f - 24.0f + 0.05f);
        CHECK(LM.pinBtn.X >= LM.brandRect.GetRight() && LM.tabs[0].Width >= 39.5f);
        PopupLayout LS = BuildPopupLayoutFor(1018, 838, 1.25f, (int)PopupTab::Today);
        CHECK(LS.contentOk && fabsf(LS.headerBottom - 64.0f * 1.25f) < 0.05f);
        CHECK(fabsf(LS.closeBtn.Width - 32.0f * 1.25f) < 0.05f && fabsf(LS.closeBtn.GetRight() - (1018.0f - 30.0f)) < 0.05f);
        CHECK(fabsf(LS.settingsBtn.GetRight() - (1018.0f - 30.0f - 40.0f - 10.0f)) < 0.05f);
    }

    // --- Today hero: three columns split by hairlines; 196px graph; 48px table ---
    {
        g_showSettings = false; g_tab = PopupTab::Today; g_todaySubView = 1;
        g_connected.store(true); g_combined.store(false); g_textScalePct.store(115);
        PopupLayout L = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Today);
        CHECK(L.contentOk);
        const REAL cw = 960.0f - 48.0f;
        CHECK(fabsf(L.stats[0].X - 24.0f) < 0.05f && fabsf(L.stats[0].Width - cw * 0.28f) < 0.05f);
        CHECK(fabsf(L.stats[1].X - L.stats[0].GetRight()) < 0.05f && fabsf(L.stats[1].Width - cw * 0.25f) < 0.05f);
        CHECK(fabsf(L.stats[2].X - L.stats[1].GetRight()) < 0.05f && fabsf(L.stats[2].Width - cw * 0.47f) < 0.05f);
        CHECK(fabsf(L.stats[2].GetRight() - (960.0f - 24.0f)) < 0.1f);
        CHECK(fabsf(L.stats[0].Height - 92.0f) < 0.05f && fabsf(L.stats[0].Y - L.contentY) < 0.05f);
        CHECK(fabsf(L.stats[0].Y - L.stats[2].Y) < 0.05f && fabsf(L.stats[0].Height - L.stats[2].Height) < 0.05f);
        g_combined.store(true);
        PopupLayout LC = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Today);
        CHECK(fabsf(LC.stats[0].Width - cw * 0.42f) < 0.05f && fabsf(LC.stats[1].Width - cw * 0.58f) < 0.05f);
        CHECK(fabsf(LC.stats[1].GetRight() - (960.0f - 24.0f)) < 0.1f);
        g_combined.store(false);

        // graph: 196px tall on a 720px window, 64px gutter, labels above and below the plot
        CHECK(fabsf(L.todayCard.Height - 196.0f) < 0.05f);
        CHECK(fabsf(L.todayCard.Y - (L.contentY + 92.0f + 16.0f)) < 0.05f);
        CHECK(fabsf((L.todayPlot.X - L.todayCard.X) - 64.0f) < 0.05f);
        CHECK(fabsf((L.todayPlot.Y - L.todayCard.Y) - 34.0f) < 0.05f);
        CHECK(fabsf((L.todayPlot.GetBottom() - L.todayCard.GetBottom()) + 22.0f) < 0.05f);
        // top apps table: 48px rows, 1fr | 200 | 96 | 96 | 96 columns
        CHECK(fabsf(TodayAppRowH(1.0f) - 48.0f) < 0.05f);
        CHECK(fabsf(TodayHourRowH(1.0f) - 32.0f) < 0.05f);
        CHECK(fabsf(ListRowHeight(PopupTab::Today, 1, 1.0f) - 48.0f) < 0.05f);
        CHECK(fabsf(ListRowHeight(PopupTab::Today, 0, 1.0f) - 32.0f) < 0.05f);
        const TodayTableCols col = TodayTableColsFor(L.todayListView, 1.0f);
        CHECK(fabsf(col.shareW - 200.0f) < 0.05f && fabsf(col.numW - 96.0f) < 0.05f);
        CHECK(fabsf(col.nameW - (L.todayListView.Width - 200.0f - 96.0f * 3.0f)) < 0.05f);
        CHECK(fabsf(col.shareX - (L.todayListView.X + col.nameW)) < 0.05f);
        CHECK(fabsf(col.downX - (col.shareX + col.shareW)) < 0.05f && fabsf(col.upX - (col.downX + col.numW)) < 0.05f);
        CHECK(fabsf(col.totalX - (col.upX + col.numW)) < 0.05f);
        CHECK(fabsf((col.totalX + col.numW) - L.todayListView.GetRight()) < 0.1f);
        // narrow window: the share and number columns cap so the name column keeps its room
        PopupLayout LN = BuildPopupLayoutFor(560, 500, 1.0f, (int)PopupTab::Today);
        const TodayTableCols colN = TodayTableColsFor(LN.todayListView, 1.0f);
        CHECK(colN.nameW >= 40.0f && colN.shareW <= 200.0f + 0.01f && colN.numW <= 96.0f + 0.01f);
        CHECK(fabsf((colN.totalX + colN.numW) - LN.todayListView.GetRight()) < 0.1f);

        // By app / By hour text tabs: "By app" (sub view 1) on the left, "By hour" on the right
        CHECK(L.todaySub1.X < L.todaySub0.X);
        CHECK(PopupHitTest(L, midOf(L.todaySub1)) == HIT_TODAY_SUB_1);
        CHECK(PopupHitTest(L, midOf(L.todaySub0)) == HIT_TODAY_SUB_0);
        CHECK(fabsf(L.todaySubOuter.GetRight() - L.todayListCard.GetRight()) < 0.05f);   // flush with the section's right edge
        // rows sit below the sub tabs + column header strip, and the list keeps whole 48px rows
        CHECK(L.todayListView.Y >= L.todayListCard.Y + 64.0f);
        REAL rowsFit = std::floor(L.todayListView.Height / 48.0f);
        CHECK(rowsFit >= 2.0f || fabsf(L.todayListView.Height - std::max<REAL>(0.0f, L.todayListCard.GetBottom() - L.todayListView.Y)) < 0.1f);

        // drawing smoke: real GDI+ paint of the flat Today screen with data present
        {
            Bitmap bmp(960, 720, PixelFormat32bppPARGB);
            Graphics g(&bmp);
            if (g.GetLastStatus() == Ok) {
                Settings set = origSet; set.theme = ThemeMode::Dark;
                Palette pal = MakePalette(set);
                PopupFonts F(EffectiveFontFamily(set), EffectiveDisplayFamily(set), 1.0f, 1.15f);
                g.Clear(Color(0, 0, 0, 0));
                LiveInfo live = GetLiveInfo();
                DrawTodayTab(g, L, pal, F, set, live);
                g.Flush();
                // header/footer hairlines are drawn by DrawPopupContent, which needs a window; the
                // Today tab itself must paint the hero labels, the graph gridline and the section rule.
                auto litIn = [&](REAL x0, REAL y0, REAL w, REAL h) {
                    for (int yy = (int)y0; yy < (int)(y0 + h); yy += 2)
                        for (int xx = (int)x0; xx < (int)(x0 + w); xx += 2) {
                            Color q; bmp.GetPixel(xx, yy, &q);
                            if (q.GetA() > 0) return true;
                        }
                    return false;
                };
                CHECK(litIn(L.stats[0].X, L.stats[0].Y, L.stats[0].Width, 30.0f));       // DOWNLOAD label
                CHECK(litIn(L.todayPlot.X + 10, L.todayPlot.Y - 1, 100.0f, 4.0f));         // top gridline
                CHECK(litIn(L.todayListCard.X, L.todayListCard.Y, L.todayListCard.Width, 2.0f));  // section rule
                // the design has no card fills: the gap between the hero and the graph stays clear
                Color gap; bmp.GetPixel(480, (INT)(L.contentY + 92.0f + 8.0f), &gap);
                CHECK(gap.GetA() == 0);
            }
        }
    }

    // --- pin and theme moved from the header into the Settings page ---
    {
        g_showSettings = true; g_tab = PopupTab::Today; g_setSearch.clear(); g_setEdit = kEditNone;
        PopupLayout L = BuildPopupLayoutFor(960, 720, 1.0f);
        SettingsLayout S = BuildSettingsLayout(L, GetUiPrefs(), 0.0f);
        int iPinRow = -1, iThemeRow = -1, iStartRow = -1;
        for (int i = 0; i < (int)S.rows.size(); i++) {
            if (S.rows[(size_t)i].target == SET_PIN) iPinRow = i;
            if (S.rows[(size_t)i].target == SET_THEME) iThemeRow = i;
            if (S.rows[(size_t)i].target == SET_START_TAB) iStartRow = i;
        }
        CHECK(iPinRow >= 0 && iThemeRow >= 0);
        if (iPinRow >= 0 && iThemeRow >= 0) {
            CHECK(S.rows[(size_t)iPinRow].section == L"Dashboard" && S.rows[(size_t)iPinRow].ctl == CTL_TOGGLE);
            CHECK(S.rows[(size_t)iThemeRow].section == L"Appearance" && S.rows[(size_t)iThemeRow].ctl == CTL_CHOICE);
            CHECK(iStartRow < 0 || (iPinRow < iStartRow && iThemeRow < iStartRow));
            // "Pin on top" reflects the pinned state.
            const bool oP = g_pinned.load();
            g_pinned.store(true);
            SettingsLayout SP = BuildSettingsLayout(L, GetUiPrefs(), 0.0f);
            g_pinned.store(false);
            SettingsLayout SU = BuildSettingsLayout(L, GetUiPrefs(), 0.0f);
            g_pinned.store(oP);
            for (int i = 0; i < (int)SP.rows.size(); i++) if (SP.rows[(size_t)i].target == SET_PIN) { CHECK(SP.rows[(size_t)i].on); break; }
            for (int i = 0; i < (int)SU.rows.size(); i++) if (SU.rows[(size_t)i].target == SET_PIN) { CHECK(!SU.rows[(size_t)i].on); break; }
            // the Theme row names the current theme
            for (int i = 0; i < (int)S.rows.size(); i++) if (S.rows[(size_t)i].target == SET_THEME) {
                const std::wstring& v = S.rows[(size_t)i].value;
                CHECK(v == L"Pitch Black" || v == L"Coffee White" || v == L"Auto");
                break;
            }
        }
        g_showSettings = false;
    }

    g_showSettings = oShowSettings;
    g_connected.store(oConn); g_combined.store(oCombined);
    g_tab = oldTab; g_textScalePct.store(oldScale);
}

// ===========================================================================
// Round 17: "Hide widget" recovery + pill-process hand-off
// ===========================================================================
static void TestRound17() {
    // The hand-off event name is the one the launcher and the running pill process share.
    CHECK(wcscmp(kToolExitEventName, L"Local\\windhawk-tool-mod-exit_" WH_MOD_ID) == 0);
    CHECK(std::wstring(kToolExitEventName).find(L"tray-network-meter") != std::wstring::npos);

    // "Hide widget" is not sticky: any settings reload with "Start widget" on brings the pill back.
    const bool oHidden = g_hiddenByUser.load();
    const Settings oSet = GetSettings();
    const auto ints = whstub::Ints();
    whstub::SetInts()[L"Behavior.StartEnabled"] = 1;
    g_hiddenByUser.store(true);
    LoadSettings();
    CHECK(GetSettings().startEnabled);
    CHECK(!g_hiddenByUser.load());                       // settings applied -> widget shown again
    // With "Start widget" off, the pill stays hidden (it is hidden by the setting itself).
    g_hiddenByUser.store(true);
    whstub::SetInts()[L"Behavior.StartEnabled"] = 0;
    LoadSettings();
    CHECK(!GetSettings().startEnabled);
    CHECK(g_hiddenByUser.load());
    // Turning it back on clears the user hide too.
    whstub::SetInts()[L"Behavior.StartEnabled"] = 1;
    LoadSettings();
    CHECK(!g_hiddenByUser.load());

    whstub::SetInts() = ints;
    (void)oSet;
    g_hiddenByUser.store(oHidden);
    LoadSettings();
}

static void TestRound18() {
    // --- mixed design tokens: panels 10px, controls 6px (scaled with DPI) ---
    CHECK(fabsf(RPanel(1.0f) - 10.0f) < 0.001f);
    CHECK(fabsf(RCtrl(1.0f) - 6.0f) < 0.001f);
    CHECK(fabsf(RPanel(1.25f) - 12.5f) < 0.001f);
    CHECK(fabsf(RCtrl(1.25f) - 7.5f) < 0.001f);

    // --- round 18 Today geometry is back to the early flat layout (48px rows, 64px gutter) ---
    {
        CHECK(fabsf(TodayAppRowH(1.0f) - 48.0f) < 0.001f);
        CHECK(fabsf(TodayAppRowH(1.25f) - 60.0f) < 0.001f);
        const bool oSub = g_todaySubView; const int oRange = g_todayRange; const bool oSet = g_showSettings;
        const PopupTab oTab = g_tab;
        g_showSettings = false; g_tab = PopupTab::Today; g_todaySubView = 1; g_todayRange = 1;
        PopupLayout L = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Today);
        CHECK(L.contentOk);
        CHECK(fabsf(L.todayPlot.X - (24.0f + 64.0f)) < 0.05f);                 // left gutter for axis labels
        CHECK(fabsf(L.todayPlot.Y - (L.todayCard.Y + 34.0f)) < 0.05f);
        CHECK(fabsf(L.todayPlot.GetBottom() - (L.todayCard.GetBottom() - 22.0f)) < 0.05f);
        CHECK(fabsf(L.todayRangeOuter.Y - (L.todayCard.Y - 4.0f)) < 0.05f);   // text range tabs on the top row
        CHECK(L.todayRangeOuter.GetRight() <= L.todayCard.GetRight() + 0.05f);
        CHECK(L.todayRange[1].X - L.todayRange[0].GetRight() > 7.9f);          // 8px spacing between text tabs
        g_todaySubView = oSub; g_todayRange = oRange; g_showSettings = oSet; g_tab = oTab;
    }

    // --- bundled Instrument Sans / JetBrains Mono fonts ---
    {
        EnsureEmbeddedFonts();
        CHECK(EmbeddedUiFontReady());
        CHECK(EmbeddedMonoFontReady());
        CHECK(DesignUiFamily() == L"Instrument Sans");
        CHECK(DesignMonoFamily() == L"JetBrains Mono");
        auto famName = [](const Font& f) {
            FontFamily fam; WCHAR nm[LF_FACESIZE] = {};
            if (f.GetFamily(&fam) == Ok) fam.GetFamilyName(nm);
            return std::wstring(nm);
        };
        PopupFonts F(L"Instrument Sans", L"JetBrains Mono", 1.0f, 1.15f);
        CHECK(F.body.GetLastStatus() == Ok && F.numDisplay.GetLastStatus() == Ok);
        CHECK(famName(F.body) == L"Instrument Sans");
        CHECK(famName(F.wordmark) == L"Instrument Sans");
        CHECK(famName(F.mono) == L"JetBrains Mono");
        CHECK(famName(F.numDisplay) == L"JetBrains Mono");
        // the bundled Bold face is reachable (bold text really is bold, not synthesised)
        FontFamily bf; F.wordmark.GetFamily(&bf);
        CHECK(bf.IsStyleAvailable(FontStyleBold) != FALSE);
        FontFamily bm; F.monoBold.GetFamily(&bm);
        CHECK(bm.IsStyleAvailable(FontStyleBold) != FALSE);
        // any other family still resolves through the normal installed-font path
        Font other = MakeDesignFont(L"Segoe UI", 12.0f, FontStyleRegular);
        CHECK(other.GetLastStatus() == Ok);

        // header paint smoke with the bundled fonts: the Close button icon draws pixels
        g_showSettings = false; g_tab = PopupTab::Today; g_todaySubView = 1;
        PopupLayout L = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Today);
        Bitmap bmp(960, 720, PixelFormat32bppPARGB);
        Graphics g(&bmp);
        if (g.GetLastStatus() == Ok) {
            Palette pal = MakePalette(GetSettings());
            const LiveInfo live = GetLiveInfo();
            g.Clear(Color(0, 0, 0, 0));
            DrawPopupContent(g, L, GetSettings(), live);
            g.Flush();
            bool closePx = false, pinPx = false;
            const INT cx = (INT)(L.closeBtn.X + L.closeBtn.Width / 2.0f), cy = (INT)(L.closeBtn.Y + L.closeBtn.Height / 2.0f);
            for (int dy = -8; dy <= 8 && !closePx; dy++)
                for (int dx = -8; dx <= 8 && !closePx; dx++) {
                    Color c; bmp.GetPixel(cx + dx, cy + dy, &c);
                    if (c.GetA() > 40) closePx = true;
                }
            const INT px2 = (INT)(L.pinBtn.X + L.pinBtn.Width / 2.0f), py2 = (INT)(L.pinBtn.Y + L.pinBtn.Height / 2.0f);
            for (int dy = -8; dy <= 8 && !pinPx; dy++)
                for (int dx = -8; dx <= 8 && !pinPx; dx++) {
                    Color c; bmp.GetPixel(px2 + dx, py2 + dy, &c);
                    if (c.GetA() > 40) pinPx = true;
                }
            CHECK(closePx && pinPx);
            (void)pal;
        }
    }

    // --- flat re-skin of the shared widgets (no gradient, no accent halo) ---
    {
        Bitmap bmp(360, 120, PixelFormat32bppPARGB);
        Graphics g(&bmp);
        if (g.GetLastStatus() == Ok) {
            Palette pal = MakePalette(GetSettings());
            PopupFonts F(L"Instrument Sans", L"JetBrains Mono", 1.0f, 1.15f);
            g.Clear(Color(0, 0, 0, 0));
            DrawBentoCard(g, RectF(10, 10, 200, 80), pal, 1.0f, 0.0f);
            g.Flush();
            Color cTop, cBot;
            bmp.GetPixel(110, 24, &cTop); bmp.GetPixel(110, 76, &cBot);
            CHECK(cTop.GetA() == 255 && cTop.GetR() == pal.surface.GetR() && cTop.GetG() == pal.surface.GetG() && cTop.GetB() == pal.surface.GetB());
            CHECK(cTop.GetR() == cBot.GetR() && cTop.GetG() == cBot.GetG() && cTop.GetB() == cBot.GetB());   // one flat fill, no gradient
            // Hover brightens the outline only: the fill stays the same surface colour.
            g.Clear(Color(0, 0, 0, 0));
            DrawBentoCard(g, RectF(10, 10, 200, 80), pal, 1.0f, 1.0f);
            g.Flush();
            Color cHover; bmp.GetPixel(110, 50, &cHover);
            CHECK(cHover.GetR() == pal.surface.GetR() && cHover.GetG() == pal.surface.GetG() && cHover.GetB() == pal.surface.GetB());

            // Segmented control: quiet well + flat surface thumb with a strong hairline; no accent halo.
            g.Clear(Color(0, 0, 0, 0));
            const RectF outer(10, 10, 180, 30);
            std::vector<RectF> segs = {RectF(12, 12, 58, 26), RectF(70, 12, 58, 26), RectF(128, 12, 58, 26)};
            std::vector<std::wstring> labels = {L"7 days", L"30 days", L"12 months"};
            DrawAnimatedSegmented(g, outer, segs, labels, 0.0f, 0, nullptr, pal, F, 1.0f);
            g.Flush();
            // Just outside the active thumb's left edge the well fill shows through (old design drew an accent halo there).
            Color halo; bmp.GetPixel(11, 23, &halo);
            CHECK(abs((int)halo.GetR() - (int)pal.surface2.GetR()) <= 2 && abs((int)halo.GetG() - (int)pal.surface2.GetG()) <= 2 && abs((int)halo.GetB() - (int)pal.surface2.GetB()) <= 2);
            // Thumb interior: surface nudged 20% toward surfaceActive at rest, never the accent colour.
            const Color expect = MixColor(pal.surface, pal.surfaceActive, 0.2f);
            Color thumb; bmp.GetPixel(30, 23, &thumb);
            CHECK(abs((int)thumb.GetR() - (int)expect.GetR()) <= 2 && abs((int)thumb.GetG() - (int)expect.GetG()) <= 2 && abs((int)thumb.GetB() - (int)expect.GetB()) <= 2);
        }
    }
}

// ---------------------------------------------------------------------------
// Round 19: number tweening removed; flat, roomier Apps tab (text-tab controls,
// calm table header, 44px rows with hairline separators, flat hover/selection).
// ---------------------------------------------------------------------------
static void TestRound19() {
    // Shared row height keeps layout, drawing, hit-testing and scrolling of every "by app" list in sync.
    CHECK(fabsf(AppRowH(1.0f) - 44.0f) < 0.001f);
    CHECK(fabsf(AppRowH(1.25f) - 55.0f) < 0.001f);
    CHECK(fabsf(ListRowHeight(PopupTab::Apps, 0, 1.0f) - 44.0f) < 0.001f);
    CHECK(fabsf(ListRowHeight(PopupTab::Daily, 1, 1.0f) - 44.0f) < 0.001f);
    CHECK(fabsf(ListRowHeight(PopupTab::Daily, 0, 1.0f) - 36.0f) < 0.001f);   // round 20: PeriodRowH
    CHECK(fabsf(ListRowHeight(PopupTab::Monthly, 1, 1.0f) - 44.0f) < 0.001f);
    CHECK(fabsf(ListRowHeight(PopupTab::Monthly, 0, 1.0f) - 36.0f) < 0.001f); // round 20: PeriodRowH

    const PopupTab oTab = g_tab;
    const bool oSet = g_showSettings;
    const int oDailySub = g_dailySubView, oMonthlySub = g_monthlySubView;
    const AppFilter oFlt = g_appFilter;
    const AppTimeframe oTf = g_appTimeframe;
    g_showSettings = false;
    g_appFilter = AppFilter::All;
    g_appTimeframe = AppTimeframe::ThisHour;

    g_tab = PopupTab::Apps;
    PopupLayout LA = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Apps);
    CHECK(LA.contentOk);
    // Flat text-tab controls: three non-overlapping groups; tabs stay inside their group, nothing clipped.
    CHECK(LA.appFilterOuter.GetRight() < LA.appTfOuter.X);
    CHECK(LA.appFilters[0].X >= LA.appFilterOuter.X - 0.05f);
    CHECK(LA.appFilters[0].GetRight() <= LA.appFilters[1].X + 0.05f && LA.appFilters[1].GetRight() <= LA.appFilters[2].X + 0.05f);
    CHECK(LA.appFilters[2].GetRight() <= LA.appFilterOuter.GetRight() + 0.05f);
    CHECK(LA.appTfs[0].X >= LA.appTfOuter.X - 0.05f);
    for (int i = 0; i + 1 < 4; i++) CHECK(LA.appTfs[i].GetRight() <= LA.appTfs[i + 1].X + 0.05f);
    CHECK(LA.appTfs[3].GetRight() <= LA.appTfOuter.GetRight() + 0.05f);
    CHECK(LA.appTfOuter.GetRight() <= 960.0f - 24.0f + 0.05f);
    CHECK(LA.appLimOuter.Width > 0.0f);
    CHECK(LA.appLimOuter.X >= LA.appFilterOuter.GetRight() && LA.appLimOuter.GetRight() <= LA.appTfOuter.X);
    CHECK(LA.appLims[0].X > LA.appLimOuter.X + 30.0f);                 // room for the SHOW caption
    for (int i = 0; i + 1 < 4; i++) CHECK(LA.appLims[i].GetRight() <= LA.appLims[i + 1].X + 0.05f);
    CHECK(LA.appLims[3].GetRight() <= LA.appLimOuter.GetRight() + 0.05f);

    // Table: header above the view; view starts 36px under the card top and holds a whole number of 44px rows.
    CHECK(fabsf(LA.appListView.Y - (LA.appListCard.Y + 36.0f)) < 0.05f);
    CHECK(LA.appListView.Height >= 44.0f * 2.0f);
    CHECK(fabsf(LA.appListView.Height - 44.0f * floorf(LA.appListView.Height / 44.0f + 0.001f)) < 0.05f);
    CHECK(LA.appColName.Y >= LA.appListCard.Y + 8.0f && LA.appColName.GetBottom() < LA.appListView.Y);
    CHECK(fabsf(LA.appColDown.X - (LA.appListView.X + LA.appListView.Width * 0.50f)) < 0.05f);
    CHECK(fabsf(LA.appColUp.X - (LA.appListView.X + LA.appListView.Width * 0.66f)) < 0.05f);
    CHECK(fabsf(LA.appColTotal.X - (LA.appListView.X + LA.appListView.Width * 0.82f)) < 0.05f);
    CHECK(LA.appColName.GetRight() <= LA.appColDown.X + 0.05f && LA.appColDown.GetRight() <= LA.appColUp.X + 0.05f && LA.appColUp.GetRight() <= LA.appColTotal.X + 0.05f);
    CHECK(LA.appColTotal.GetRight() <= LA.appListCard.GetRight() - 20.0f);

    auto hit19 = [](const RectF& r) { POINT p{(LONG)(r.X + r.Width / 2), (LONG)(r.Y + r.Height / 2)}; return p; };
    CHECK(PopupHitTest(LA, hit19(LA.appColName)) == HIT_APP_SORT_NAME);
    CHECK(PopupHitTest(LA, hit19(LA.appColDown)) == HIT_APP_SORT_DOWN);
    CHECK(PopupHitTest(LA, hit19(LA.appColUp)) == HIT_APP_SORT_UP);
    CHECK(PopupHitTest(LA, hit19(LA.appColTotal)) == HIT_APP_SORT_TOTAL);
    CHECK(PopupHitTest(LA, hit19(LA.appFilters[1])) == HIT_APP_FLT_1);
    CHECK(PopupHitTest(LA, hit19(LA.appTfs[2])) == HIT_APP_TF_2);
    CHECK(PopupHitTest(LA, hit19(LA.appLims[2])) == HIT_APP_LIM_2);

    // Daily > Apps and Monthly > Top apps use the same 44px rows, so their views are whole-row multiples too.
    g_dailySubView = 1;
    PopupLayout LD = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Daily);
    if (LD.contentOk) {
        CHECK(LD.dailyListView.Height >= 44.0f);
        CHECK(fabsf(LD.dailyListView.Height - 44.0f * floorf(LD.dailyListView.Height / 44.0f + 0.001f)) < 0.05f);
    }
    g_dailySubView = oDailySub;
    g_monthlySubView = 1;
    PopupLayout LM = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Monthly);
    if (LM.contentOk) {
        CHECK(LM.monthlyListView.Height >= 44.0f);
        CHECK(fabsf(LM.monthlyListView.Height - 44.0f * floorf(LM.monthlyListView.Height / 44.0f + 0.001f)) < 0.05f);
    }
    g_monthlySubView = oMonthlySub;
    g_appFilter = oFlt; g_appTimeframe = oTf;

    // Paint probe of the flat list renderer: hairline separators, flat hover band, flat selection band + accent tick.
    {
        std::vector<AppRowView> rows(4);
        const wchar_t* names[4] = {L"chrome.exe", L"svchost.exe", L"steam.exe", L"OneDrive.exe"};
        for (int i = 0; i < 4; i++) {
            rows[i].key = names[i];
            rows[i].displayName = names[i];
            rows[i].subLabel = L"TCP";
            rows[i].isService = (i == 1);
            rows[i].liveDownBps = (i == 0) ? 42000.0 : ((i == 2) ? 1800.0 : 0.0);
            rows[i].liveUpBps = (i == 0) ? 5200.0 : 0.0;
            rows[i].periodFlow.down = (uint64_t)(i + 1) * 300000ULL;
            rows[i].periodFlow.up = (uint64_t)(i + 1) * 40000ULL;
        }
        Bitmap bmp(960, 720, PixelFormat32bppPARGB);
        Graphics g(&bmp);
        CHECK(g.GetLastStatus() == Ok);
        if (g.GetLastStatus() == Ok) {
            const Settings set = GetSettings();
            Palette pal = MakePalette(set);
            PopupFonts F(L"Instrument Sans", L"JetBrains Mono", 1.0f, 1.15f);
            const float oHoverA = g_anim.rowHoverAlpha, oHoverY = g_anim.rowHoverY;
            auto paint = [&]() {
                g.Clear(pal.ground);
                DrawBentoCard(g, LA.appListCard, pal, 1.0f, 0.0f);
                float sc = 0.0f, ts = 0.0f;
                DrawAppListRows(g, LA.appListView, sc, ts, rows, true, L"steam.exe", pal, F, set, 1.0f);
                g.Flush();
            };
            const RectF& v = LA.appListView;
            const REAL rowH = 44.0f;
            const REAL qx = v.X + v.Width * 0.30f;   // quiet spot in the name column, below the sub-line
            auto closeCol = [](const Color& a, const Color& b) {
                return abs((int)a.GetR() - (int)b.GetR()) <= 2 && abs((int)a.GetG() - (int)b.GetG()) <= 2 && abs((int)a.GetB() - (int)b.GetB()) <= 2;
            };

            g_anim.rowHoverAlpha = 0.0f; g_anim.rowHoverY = -1000.0f;
            paint();
            Color c;
            const REAL iqx = std::floor(qx), iqy0 = std::floor(v.Y + rowH - 6.0f), iqy1 = std::floor(v.Y + rowH + rowH - 6.0f);
            const REAL iqy2 = std::floor(v.Y + 2.0f * rowH + rowH - 6.0f), iqy3 = std::floor(v.Y + 3.0f * rowH + rowH - 6.0f);
            bmp.GetPixel((int)iqx, (int)iqy0, &c); CHECK(closeCol(c, pal.surface));        // row 0: plain card fill
            bmp.GetPixel((int)iqx, (int)iqy1, &c); CHECK(closeCol(c, pal.surface));        // row 1: plain card fill
            bmp.GetPixel((int)iqx, (int)iqy2, &c); CHECK(closeCol(c, pal.surface2));       // row 2: selected flat band
            bmp.GetPixel((int)iqx, (int)iqy3, &c); CHECK(closeCol(c, pal.surface));        // row 3: plain card fill

            // Hairline separator at the bottom of each row (drawn at y + rowH - 1).
            bmp.GetPixel((int)std::floor(v.X + 6.0f), (int)std::floor(v.Y + rowH - 0.5f), &c);
            CHECK(closeCol(c, pal.hairline));
            // Accent tick on the left edge of the selected row, centred vertically.
            bmp.GetPixel((int)std::floor(v.X - 8.0f + 1.2f), (int)std::floor(v.Y + 2.0f * rowH + rowH * 0.5f), &c);
            CHECK(closeCol(c, pal.accent));

            // Hover on row 1: flat band in the hover fill; other rows untouched; header area untouched.
            g_anim.rowHoverAlpha = 1.0f; g_anim.rowHoverY = rowH;
            paint();
            bmp.GetPixel((int)iqx, (int)iqy1, &c); CHECK(closeCol(c, MixColor(pal.surface, pal.surface2, 1.0f)));
            bmp.GetPixel((int)iqx, (int)iqy0, &c); CHECK(closeCol(c, pal.surface));
            bmp.GetPixel((int)iqx, (int)iqy3, &c); CHECK(closeCol(c, pal.surface));
            bmp.GetPixel((int)iqx, (int)std::floor(v.Y - 8.0f), &c); CHECK(closeCol(c, pal.surface));

            g_anim.rowHoverAlpha = oHoverA; g_anim.rowHoverY = oHoverY;
        }
    }

    g_tab = oTab;
    g_showSettings = oSet;
}

// ---------------------------------------------------------------------------
// Round 20: the same flat list language on Daily, Monthly and Speed (text-tab
// controls, 36px period rows / 32px ping rows, flat hover/selection bands,
// hairline separators, mono figures without arrow cells).
// ---------------------------------------------------------------------------
static void TestRound20() {
    // Row rhythms: single-line period rows are 36px, ping rows 32px, "by app" lists stay 44px.
    CHECK(fabsf(PeriodRowH(1.0f) - 36.0f) < 0.001f);
    CHECK(fabsf(PeriodRowH(1.25f) - 45.0f) < 0.001f);
    CHECK(fabsf(PingRowH(1.0f) - 32.0f) < 0.001f);
    CHECK(fabsf(PingRowH(1.25f) - 40.0f) < 0.001f);
    CHECK(fabsf(ListRowHeight(PopupTab::Daily, 0, 1.0f) - 36.0f) < 0.001f);
    CHECK(fabsf(ListRowHeight(PopupTab::Monthly, 0, 1.0f) - 36.0f) < 0.001f);
    CHECK(fabsf(ListRowHeight(PopupTab::Daily, 1, 1.0f) - 44.0f) < 0.001f);
    CHECK(fabsf(ListRowHeight(PopupTab::Monthly, 1, 1.0f) - 44.0f) < 0.001f);

    const PopupTab oTab = g_tab;
    const bool oSet = g_showSettings;
    const int oDailySub = g_dailySubView, oMonthlySub = g_monthlySubView;
    g_showSettings = false;
    auto mid = [](const RectF& r) { POINT p; p.x = (LONG)lround(r.X + r.Width / 2.0f); p.y = (LONG)lround(r.Y + r.Height / 2.0f); return p; };

    // Daily: range tabs [7D 30D 90D All] and [Days | Apps] share one control row (same Y/height);
    // range sits left of the sub tabs with a gap, both inside the list card.
    g_tab = PopupTab::Daily;
    g_dailySubView = 0;
    const PopupLayout LD = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Daily);
    CHECK(LD.contentOk);
    CHECK(LD.dailyRangeOuter.Width > 0.0f && LD.dailySubOuter.Width > 0.0f);
    CHECK(fabsf(LD.dailyRangeOuter.Height - LD.dailySubOuter.Height) < 0.05f);
    CHECK(fabsf(LD.dailyRangeOuter.Y - LD.dailySubOuter.Y) < 0.05f);
    CHECK(LD.dailyRangeOuter.GetRight() < LD.dailySubOuter.X);
    CHECK(LD.dailySubOuter.GetRight() <= LD.dailyListCard.GetRight() - 12.0f);
    CHECK(LD.dailyRangeOuter.X >= LD.dailyListCard.X + 12.0f);
    for (int i = 0; i < 4; i++) {
        CHECK(LD.dailyRange[i].X >= LD.dailyRangeOuter.X - 0.05f && LD.dailyRange[i].GetRight() <= LD.dailyRangeOuter.GetRight() + 0.05f);
        CHECK(fabsf(LD.dailyRange[i].Y - LD.dailyRangeOuter.Y) < 0.05f && fabsf(LD.dailyRange[i].Height - LD.dailyRangeOuter.Height) < 0.05f);
        if (i + 1 < 4) CHECK(LD.dailyRange[i].GetRight() <= LD.dailyRange[i + 1].X + 0.05f);
        CHECK(LD.dailyRange[i].GetRight() <= LD.dailySubOuter.X);
    }
    CHECK(LD.dailySub0.GetRight() <= LD.dailySub1.X + 0.05f);
    CHECK(LD.dailySub1.GetRight() <= LD.dailySubOuter.GetRight() + 0.05f);
    CHECK(LD.dailyListView.Y >= LD.dailyListCard.Y + 50.0f);
    CHECK(LD.dailyListView.Height >= 36.0f * 2.0f);
    CHECK(fabsf(LD.dailyListView.Height - 36.0f * floorf(LD.dailyListView.Height / 36.0f + 0.001f)) < 0.05f);
    CHECK(PopupHitTest(LD, mid(LD.dailyRange[2])) == HIT_DAILY_90);
    CHECK(PopupHitTest(LD, mid(LD.dailySub1)) == HIT_DAILY_SUB_1);
    // Daily > Apps keeps the 44px rows.
    g_dailySubView = 1;
    const PopupLayout LDA = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Daily);
    CHECK(LDA.dailyListView.Height >= 44.0f * 2.0f);
    CHECK(fabsf(LDA.dailyListView.Height - 44.0f * floorf(LDA.dailyListView.Height / 44.0f + 0.001f)) < 0.05f);
    g_dailySubView = 0;

    // Monthly: same control row; month navigator sits to the left of the Months/Top Apps tabs in Top Apps.
    g_tab = PopupTab::Monthly;
    g_monthlySubView = 1;
    const PopupLayout LM = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Monthly);
    CHECK(LM.contentOk);
    CHECK(fabsf(LM.monthlySub0.Y - LM.monthlySub1.Y) < 0.05f);
    CHECK(LM.monthlySub0.GetRight() <= LM.monthlySub1.X + 0.05f);
    CHECK(LM.monthlySubOuter.GetRight() <= LM.monthlyListCard.GetRight() - 12.0f);
    CHECK(LM.monthlyPrev.Width > 0.0f && LM.monthlyMonthLabel.Width > 0.0f && LM.monthlyNext.Width > 0.0f);
    CHECK(LM.monthlyPrev.GetRight() <= LM.monthlyMonthLabel.X + 0.05f);
    CHECK(LM.monthlyMonthLabel.GetRight() <= LM.monthlyNext.X + 0.05f);
    CHECK(LM.monthlyNext.GetRight() < LM.monthlySubOuter.X);
    CHECK(fabsf(LM.monthlyPrev.Y - LM.monthlySub0.Y) < 0.05f && fabsf(LM.monthlyPrev.Height - LM.monthlySub0.Height) < 0.05f);
    CHECK(fabsf(LM.monthlyMonthLabel.Y - LM.monthlySub0.Y) < 0.05f);
    CHECK(LM.monthlyListView.Y >= LM.monthlyListCard.Y + 50.0f);
    CHECK(LM.monthlyListView.Height >= 44.0f * 2.0f);
    CHECK(PopupHitTest(LM, mid(LM.monthlySub0)) == HIT_MONTHLY_SUB_0);
    CHECK(PopupHitTest(LM, mid(LM.monthlySub1)) == HIT_MONTHLY_SUB_1);
    CHECK(PopupHitTest(LM, mid(LM.monthlyPrev)) == HIT_MONTHLY_PREV);
    g_monthlySubView = 0;
    const PopupLayout LM0 = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Monthly);
    CHECK(LM0.monthlyListView.Y >= LM0.monthlyListCard.Y + 50.0f);
    CHECK(LM0.monthlyListView.Height >= 36.0f * 2.0f);
    CHECK(fabsf(LM0.monthlyListView.Height - 36.0f * floorf(LM0.monthlyListView.Height / 36.0f + 0.001f)) < 0.05f);

    // Speed: text tabs in the card header, tester/history rows at the Apps rhythm (44px), ping rows 32px.
    g_tab = PopupTab::Speed;
    g_speedSubView = 0;
    const PopupLayout LS = BuildPopupLayoutFor(960, 720, 1.0f, (int)PopupTab::Speed);
    CHECK(LS.contentOk);
    CHECK(fabsf(LS.speedTesterRowH - 44.0f) < 0.001f);
    CHECK(fabsf(LS.speedRegionRowH - 32.0f) < 0.001f);
    CHECK(fabsf(LS.speedHeaderH - 50.0f) < 0.001f);
    CHECK(LS.speedSubOuter.X >= LS.speedView.X - 0.05f && LS.speedSubOuter.GetRight() <= LS.speedView.GetRight() + 0.05f);
    CHECK(LS.speedSubOuter.Y >= LS.speedView.Y - 0.05f);
    CHECK(fabsf(LS.speedSub0.Y - LS.speedSub1.Y) < 0.05f && fabsf(LS.speedSub1.Y - LS.speedSub2.Y) < 0.05f);
    CHECK(fabsf(LS.speedSub0.Height - LS.speedSub2.Height) < 0.05f);
    CHECK(LS.speedSub0.GetRight() <= LS.speedSub1.X + 0.05f && LS.speedSub1.GetRight() <= LS.speedSub2.X + 0.05f);
    CHECK(LS.speedSub2.GetRight() <= LS.speedSubOuter.GetRight() + 0.05f);
    CHECK(LS.speedSubOuter.GetBottom() + 14.0f <= LS.speedView.Y + LS.speedHeaderH);   // room for the column labels
    CHECK(LS.speedView.Height >= LS.speedHeaderH + 2.0f * LS.speedTesterRowH);
    CHECK(PopupHitTest(LS, mid(LS.speedSub1)) == HIT_SPEED_SUB_1);
    CHECK(PopupHitTest(LS, mid(LS.speedSub2)) == HIT_SPEED_SUB_2);
    // Narrow + 150% text: the switch still fits inside the card and keeps all three segments usable.
    {
        const int oPct = g_textScalePct.load();
        g_textScalePct.store(150);
        const PopupLayout LN = BuildPopupLayoutFor(560, 500, 1.0f, (int)PopupTab::Speed);
        CHECK(LN.speedSubOuter.GetRight() <= LN.speedView.GetRight() + 0.05f);
        CHECK(LN.speedSub0.Width > 10.0f && LN.speedSub1.Width > 10.0f && LN.speedSub2.Width > 10.0f);
        CHECK(LN.speedSub0.GetRight() <= LN.speedSub1.X + 0.05f && LN.speedSub1.GetRight() <= LN.speedSub2.X + 0.05f);
        g_textScalePct.store(oPct);
    }

    // Paint probe of Daily > Days flat rows: selection band, accent tick, hairline, hover band.
    {
        PopupLayout P = LD;
        const int32_t today = LocalDayNow();
        P.dailyDays = {today - 3, today - 2, today - 1, today};
        P.selectedDay = today - 2;
        g_tab = PopupTab::Daily;
        g_dailySubView = 0;
        Bitmap bmp(960, 720, PixelFormat32bppPARGB);
        Graphics g(&bmp);
        CHECK(g.GetLastStatus() == Ok);
        if (g.GetLastStatus() == Ok) {
            const Settings set = GetSettings();
            Palette pal = MakePalette(set);
            PopupFonts F(L"Instrument Sans", L"JetBrains Mono", 1.0f, 1.15f);
            const float oHoverA = g_anim.rowHoverAlpha, oHoverY = g_anim.rowHoverY;
            const float oScrollD = g_anim.scrollDaily, oTargetD = g_anim.targetScrollDaily;
            const int32_t oScrolledDay = g_dailyScrolledDay;
            g_anim.scrollDaily = g_anim.targetScrollDaily = 0.0f;
            auto paint = [&]() {
                g.Clear(pal.ground);
                DrawDailyTab(g, P, pal, F, set, false);
                g.Flush();
            };
            const RectF& v = P.dailyListView;
            const REAL rowH = 36.0f;
            CHECK(v.Height >= 4.0f * rowH);   // all four probe rows visible
            const REAL qx = std::floor(v.X + v.Width * 0.27f);   // quiet spot in the date column, right of the label
            auto closeCol = [](const Color& a, const Color& b) {
                return abs((int)a.GetR() - (int)b.GetR()) <= 2 && abs((int)a.GetG() - (int)b.GetG()) <= 2 && abs((int)a.GetB() - (int)b.GetB()) <= 2;
            };
            g_anim.rowHoverAlpha = 0.0f; g_anim.rowHoverY = -1000.0f;
            paint();
            Color c;
            const REAL qy0 = std::floor(v.Y + rowH - 6.0f), qy1 = std::floor(v.Y + rowH + rowH - 6.0f);
            const REAL qy3 = std::floor(v.Y + 3.0f * rowH + rowH - 6.0f);
            bmp.GetPixel((int)qx, (int)qy0, &c); CHECK(closeCol(c, pal.surface));    // row 0: plain card fill
            bmp.GetPixel((int)qx, (int)qy1, &c); CHECK(closeCol(c, pal.surface2));   // row 1: selected flat band
            bmp.GetPixel((int)qx, (int)qy3, &c); CHECK(closeCol(c, pal.surface));    // row 3: plain card fill
            // Hairline separator at the bottom of row 0 (drawn at y + rowH - 1).
            bmp.GetPixel((int)std::floor(v.X + 6.0f), (int)std::floor(v.Y + rowH - 0.5f), &c);
            CHECK(closeCol(c, pal.hairline));
            // Accent tick on the left edge of the selected row, vertically centred.
            bmp.GetPixel((int)std::floor(v.X - 8.0f + 1.2f), (int)std::floor(v.Y + rowH + rowH * 0.5f), &c);
            CHECK(closeCol(c, pal.accent));
            // Hover on row 3: flat band in the hover fill, other rows untouched.
            g_anim.rowHoverAlpha = 1.0f; g_anim.rowHoverY = 3.0f * rowH;
            paint();
            bmp.GetPixel((int)qx, (int)qy3, &c); CHECK(closeCol(c, MixColor(pal.surface, pal.surface2, 1.0f)));
            bmp.GetPixel((int)qx, (int)qy0, &c); CHECK(closeCol(c, pal.surface));
            bmp.GetPixel((int)qx, (int)qy1, &c); CHECK(closeCol(c, pal.surface2));

            g_anim.rowHoverAlpha = oHoverA; g_anim.rowHoverY = oHoverY;
            g_anim.scrollDaily = oScrollD; g_anim.targetScrollDaily = oTargetD;
            g_dailyScrolledDay = oScrolledDay;
        }
    }

    g_tab = oTab;
    g_showSettings = oSet;
    g_dailySubView = oDailySub;
    g_monthlySubView = oMonthlySub;
    g_speedSubView = 0;
}

// Phase 2: ETW permission states (Grant Access / sign out first / Retry) and the elevated
// grant script. Shared by the Windhawk mod and the standalone app, so the session name never
// appears in it: the script only adds the provider DACL entry and the group membership.
static void TestRound21() {
    CHECK(DecideEtwGrantState(true, false, 0, true, true) == EtwGrantState::None);
    CHECK(DecideEtwGrantState(true, true, 5, false, false) == EtwGrantState::None);
    CHECK(DecideEtwGrantState(false, false, 0, false, false) == EtwGrantState::None);
    // Failed for a reason other than missing access: only Retry makes sense, no elevation.
    CHECK(DecideEtwGrantState(false, false, 5, false, false) == EtwGrantState::Retry);
    CHECK(DecideEtwGrantState(false, false, 87, true, true) == EtwGrantState::Retry);
    // Access denied: the token's group decides between Grant Access and "sign out first".
    CHECK(DecideEtwGrantState(false, true, 5, true, false) == EtwGrantState::CanGrant);
    CHECK(DecideEtwGrantState(false, true, 5, true, true) == EtwGrantState::CanGrant);
    CHECK(DecideEtwGrantState(false, true, 5, false, true) == EtwGrantState::NeedsRelogon);
    CHECK(DecideEtwGrantState(false, true, 5, false, false) == EtwGrantState::CanGrant);

    // The banner layout flags follow the state, and a NeedsRelogon banner has no button.
    const PopupTab oTab = g_tab;
    const bool oActive = g_etwActive.load();
    const bool oDenied = g_etwAccessDenied.load();
    const DWORD oErr = g_etwLastError.load();
    g_tab = PopupTab::Apps;
    g_etwActive.store(false); g_etwAccessDenied.store(false); g_etwLastError.store(5);
    {
        const PopupLayout L = BuildPopupLayoutFor(960, 720, 1.0f);
        CHECK(L.showGrantBanner && L.grantIsRetry && !L.grantNeedsRelogon && L.grantBtn.Width > 0.0f);
        CHECK(L.grantBanner.Width > 0.0f && L.grantBanner.Height > 0.0f);
    }
    g_etwActive.store(false); g_etwAccessDenied.store(true); g_etwLastError.store(5);
    {
        const EtwGrantState st = GetEtwGrantState();
        const PopupLayout L = BuildPopupLayoutFor(960, 720, 1.0f);
        CHECK(L.showGrantBanner == (st != EtwGrantState::None));
        CHECK(L.grantIsRetry == (st == EtwGrantState::Retry));
        CHECK(L.grantNeedsRelogon == (st == EtwGrantState::NeedsRelogon));
        CHECK(L.grantNeedsRelogon || L.grantBtn.Width > 0.0f);
    }
    g_etwActive.store(true);
    {
        const PopupLayout L = BuildPopupLayoutFor(960, 720, 1.0f);
        CHECK(!L.showGrantBanner);
    }
    g_etwActive.store(oActive); g_etwAccessDenied.store(oDenied); g_etwLastError.store(oErr);
    g_tab = oTab;

    // Grant script: Kernel-Network provider, built-in Performance Log Users SID, the
    // TRACELOG_GUID_ENABLE (0x80) access-control call, net localgroup add, nothing session- or
    // mod-specific.
    const std::wstring group = PerfLogUsersGroupName();
    CHECK(!group.empty());
    const std::wstring scr = BuildEtwGrantScript(L"O'Brien", group);
    CHECK(scr.find(L"7dd42a49-5329-4832-8dfd-43d979153a88") != std::wstring::npos);
    CHECK(scr.find(L"S-1-5-32-559") != std::wstring::npos);
    CHECK(scr.find(L"public static extern uint EventAccessControl(ref Guid guid, uint operation, IntPtr sid, uint rights, bool allowOrDeny)") != std::wstring::npos);
    CHECK(scr.find(L"EventAccessControl(ref g, 2u, sid, 0x80u, true)") != std::wstring::npos);
    CHECK(scr.find(L"net.exe localgroup '" + EscapePwshSingleQuoted(group) + L"' 'O''Brien' /add") != std::wstring::npos);
    CHECK(scr.find(L"exit ([int]$st)") != std::wstring::npos);
    CHECK(scr.find(L"WhTrayNetworkMeter") == std::wstring::npos);
    CHECK(scr.find(L"TrayNetworkMeterETW") == std::wstring::npos);
    CHECK(scr.find(L"tray-network-meter") == std::wstring::npos);
    CHECK(EscapePwshSingleQuoted(L"a'b''c") == L"a''b''''c");
    // -EncodedCommand payload is UTF-16LE base64.
    CHECK(Base64EncodeUtf16(L"abc") == L"YQBiAGMA");
    CHECK(Base64EncodeUtf16(scr).size() % 4 == 0);
}

// Phase 4: cache keys and resource reuse. The widget paint-skip key must change on every
// input that reaches the pixels; the shared widget probe/fonts must be reused and rebuilt
// only on a family/size change; an unchanged static paint must be skipped while animated,
// Top-app and changed paints must not; the popup back buffer is reused per size and released
// cleanly; the app icon cache returns cached bitmaps and clears safely; and AppResolver's
// per-source caches keep their own cadence and drop a stale PID entry when the image name
// changed (PID reuse), while a PID missing from the process snapshot is still resolved.
static void TestRound22() {
    Settings s0;
    Palette p0 = MakePalette(s0);
    LiveInfo li{};
    li.connected = true;
    const std::wstring fam = EffectiveFontFamily(s0), disp = EffectiveDisplayFamily(s0);
    auto K = [](int w, int h, const Settings& s, const Palette& p, WidgetKind k, double sc, bool paused,
                const LiveInfo& l) {
        return MakeWidgetPaintKey(w, h, s, p, k, sc, paused, l, EffectiveFontFamily(s), EffectiveDisplayFamily(s));
    };
    const WidgetPaintKey base = K(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, false, li);
    CHECK(base == K(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, false, li));
    // Window size, view and scale.
    CHECK(!(base == K(204, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, false, li)));
    CHECK(!(base == K(203, 24, s0, p0, WidgetKind::ValuesGraph, 1.0, false, li)));
    CHECK(!(base == K(203, 23, s0, p0, WidgetKind::ValuesOnly, 1.0, false, li)));
    CHECK(!(base == K(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.25, false, li)));
    CHECK(!(base == K(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, true, li)));
    // Live state flags: connected, combined, embedded.
    {
        LiveInfo l2 = li; l2.connected = false;
        CHECK(!(base == K(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, false, l2)));
        l2 = li; l2.combined = true;
        CHECK(!(base == K(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, false, l2)));
        const bool oEmb = g_embedded.load();
        g_embedded.store(!oEmb);
        CHECK(!(base == K(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, false, li)));
        g_embedded.store(oEmb);
    }
    // Speeds, spark samples, hover/press animation values.
    {
        LiveInfo l2 = li; l2.downBps = 1234.5;
        CHECK(!(base == K(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, false, l2)));
        l2 = li; l2.upBps = 0.5;
        CHECK(!(base == K(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, false, l2)));
        l2 = li; l2.sparkDown[7] = 99.0;
        CHECK(!(base == K(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, false, l2)));
        l2 = li; l2.sparkUp[kSparkSamples - 1] = 1.0;
        CHECK(!(base == K(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, false, l2)));
        const float oHover = g_widgetHoverAnim, oPress = g_widgetPressAnim;
        g_widgetHoverAnim = 0.5f;
        CHECK(!(base == K(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, false, li)));
        g_widgetHoverAnim = oHover; g_widgetPressAnim = 0.5f;
        CHECK(!(base == K(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, false, li)));
        g_widgetPressAnim = oPress;
    }
    // Every paint-affecting setting, one at a time.
    auto mutS = [&](const char* what, auto fn) {
        Settings s = s0;
        fn(s);
        const bool same = base == K(203, 23, s, MakePalette(s), WidgetKind::ValuesGraph, 1.0, false, li);
        if (same) printf("  paint key unchanged for setting: %s\n", what);
        CHECK(!same);
    };
    mutS("fontSize", [](Settings& s) { s.fontSize = 13; });
    mutS("showDownload", [](Settings& s) { s.showDownload = false; });
    mutS("showUpload", [](Settings& s) { s.showUpload = false; });
    mutS("speedUnit", [](Settings& s) { s.speedUnit = SpeedUnit::Bits; });
    mutS("binaryUnits", [](Settings& s) { s.binaryUnits = false; });
    mutS("decimals", [](Settings& s) { s.decimals = 2; });
    mutS("showArrows", [](Settings& s) { s.showArrows = false; });
    mutS("paddingX", [](Settings& s) { s.paddingX = 12; });
    mutS("paddingY", [](Settings& s) { s.paddingY = 6; });
    mutS("cornerRadius", [](Settings& s) { s.cornerRadius = 4; });
    mutS("backgroundOpacity", [](Settings& s) { s.backgroundOpacity = 40; });
    mutS("theme", [](Settings& s) { s.theme = ThemeMode::Dark; });
    mutS("textColor", [](Settings& s) { s.hasTextColor = true; s.textColor = 0x112233; });
    mutS("downloadColor", [](Settings& s) { s.hasDownloadColor = true; s.downloadColor = 0x445566; });
    mutS("uploadColor", [](Settings& s) { s.hasUploadColor = true; s.uploadColor = 0x778899; });
    mutS("fontFamily", [](Settings& s) { s.fontFamily = L"Segoe UI"; });
    // Palette and resolved font family/display family.
    {
        Palette p = p0;
        p.down = Color(255, 1, 2, 3);
        CHECK(!(base == K(203, 23, s0, p, WidgetKind::ValuesGraph, 1.0, false, li)));
        p = p0; p.pill = Color(255, 9, 9, 9);
        CHECK(!(base == K(203, 23, s0, p, WidgetKind::ValuesGraph, 1.0, false, li)));
        CHECK(!(base == MakeWidgetPaintKey(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, false, li, fam + L"x", disp)));
        CHECK(!(base == MakeWidgetPaintKey(203, 23, s0, p0, WidgetKind::ValuesGraph, 1.0, false, li, fam, disp + L"x")));
    }
    // Hash helpers: deterministic, bit-exact doubles, order-sensitive strings.
    CHECK(WidgetHashDouble(0, 1.0) == WidgetHashDouble(0, 1.0));
    CHECK(WidgetHashDouble(0, 1.0) != WidgetHashDouble(0, 2.0));
    CHECK(WidgetHashWString(0, L"abc") == WidgetHashWString(0, L"abc"));
    CHECK(WidgetHashWString(0, L"abc") != WidgetHashWString(0, L"acb"));
    CHECK(WidgetHashWString(0, L"") != WidgetHashWString(0, L"a"));

    // Shared widget probe bitmap/Graphics/fonts: same family+size reuses the same objects,
    // a different pixel size rebuilds them, and going back rebuilds for the original size.
    {
        WidgetView a = BuildWidgetView(s0, WidgetKind::ValuesGraph, 1.0);
        WidgetDrawResources& r1 = WidgetResources(fam, disp, (REAL)s0.fontSize);
        CHECK(r1.probe && r1.g && r1.unitFont && r1.numFont && r1.labelFont);
        CHECK(r1.probe->GetLastStatus() == Ok);
        Font* u1 = r1.unitFont; Font* n1 = r1.numFont; Font* l1 = r1.labelFont;
        WidgetView b = BuildWidgetView(s0, WidgetKind::ValuesGraph, 1.0);
        WidgetDrawResources& r2 = WidgetResources(fam, disp, (REAL)s0.fontSize);
        CHECK(r2.unitFont == u1 && r2.numFont == n1 && r2.labelFont == l1);
        CHECK(a.width == b.width && a.height == b.height);
        CHECK(a.rows.size() == b.rows.size());
        Settings s13 = s0; s13.fontSize = 13;
        WidgetView c = BuildWidgetView(s13, WidgetKind::ValuesGraph, 1.0);
        WidgetDrawResources& r3 = WidgetResources(fam, disp, 13);
        CHECK(r3.unitFont != u1 && r3.numFont != n1 && r3.labelFont != l1);
        CHECK(r3.px == 13 && r3.unitFont && r3.numFont && r3.labelFont);
        (void)c;
        WidgetView d = BuildWidgetView(s0, WidgetKind::ValuesGraph, 1.0);
        WidgetDrawResources& r4 = WidgetResources(fam, disp, (REAL)s0.fontSize);
        // rebuilt for the original pixel size (pointer identity is not reliable after delete/new)
        CHECK(r4.px == (REAL)s0.fontSize && r4.unitFont && r4.numFont && r4.labelFont);
        CHECK(d.width == a.width && d.height == a.height);
    }

    // PaintWidget skip: static unchanged paints keep the same stored key, changed inputs
    // produce a new key, Top-app and animated (> 512 B/s) states never take the skip path.
    {
        HINSTANCE inst = GetModuleHandleW(nullptr);
        static bool reg = false;
        if (!reg) {
            WNDCLASSW wc{};
            wc.lpfnWndProc = DefWindowProcW;
            wc.hInstance = inst;
            wc.lpszClassName = L"TnmTestPaintSkip";
            reg = RegisterClassW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        }
        CHECK(reg);
        HWND w = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW, L"TnmTestPaintSkip", L"skip", WS_POPUP,
                                 -3000, -3000, 203, 23, nullptr, nullptr, inst, nullptr);
        CHECK(w != nullptr);
        if (w) {
            const double oDown = g_downSpeed.load(), oUp = g_upSpeed.load();
            const bool oConn = g_connected.load(), oPaused = g_paused.load();
            const int oKind = g_effectiveKind.load();
            const float oHover = g_widgetHoverAnim, oPress = g_widgetPressAnim;
            const bool oValid = g_widgetPaintKeyValid;
            const HWND oHwnd = g_widgetPaintKeyHwnd;
            g_downSpeed.store(0.0); g_upSpeed.store(0.0); g_connected.store(true); g_paused.store(false);
            g_effectiveKind.store((int)WidgetKind::ValuesGraph);
            g_widgetHoverAnim = 0; g_widgetPressAnim = 0;
            g_widgetPaintKeyValid = false; g_widgetPaintKeyHwnd = nullptr;
            PaintWidget(w);
            CHECK(g_widgetPaintKeyValid && g_widgetPaintKeyHwnd == w);
            const WidgetPaintKey k1 = g_widgetPaintKey;
            // Repainting the identical static state: the key stays valid and unchanged.
            PaintWidget(w);
            CHECK(g_widgetPaintKeyValid && g_widgetPaintKey == k1);
            g_downSpeed.store(100.0);   // static (<= 512 B/s) but a different number
            PaintWidget(w);
            CHECK(g_widgetPaintKeyValid && !(g_widgetPaintKey == k1));
            g_downSpeed.store(0.0);
            PaintWidget(w);
            CHECK(g_widgetPaintKeyValid && g_widgetPaintKey == k1);
            g_widgetHoverAnim = 0.5f;
            PaintWidget(w);
            CHECK(g_widgetPaintKeyValid && !(g_widgetPaintKey == k1));
            g_widgetHoverAnim = 0.0f;
            // Height change is part of the key (a resize repaints).
            SetWindowPos(w, nullptr, 0, 0, 210, 30, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            PaintWidget(w);
            CHECK(g_widgetPaintKeyValid && g_widgetPaintKey.w == 210 && g_widgetPaintKey.h == 30);
            SetWindowPos(w, nullptr, 0, 0, 203, 23, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            g_effectiveKind.store((int)WidgetKind::TopApp);
            PaintWidget(w);
            CHECK(!g_widgetPaintKeyValid);
            g_effectiveKind.store((int)WidgetKind::ValuesGraph);
            g_downSpeed.store(5000.0);
            PaintWidget(w);
            CHECK(!g_widgetPaintKeyValid);
            g_downSpeed.store(0.0);
            PaintWidget(w);
            CHECK(g_widgetPaintKeyValid);
            g_downSpeed.store(oDown); g_upSpeed.store(oUp); g_connected.store(oConn); g_paused.store(oPaused);
            g_effectiveKind.store(oKind);
            g_widgetHoverAnim = oHover; g_widgetPressAnim = oPress;
            g_widgetPaintKeyValid = oValid; g_widgetPaintKeyHwnd = oHwnd;
            DestroyWindow(w);
        }
    }

    // Popup back buffer: one memory DC/bitmap reused across paints, recreated on size change,
    // released by FreePopupBackBuffer (idempotent).
    {
        HINSTANCE inst = GetModuleHandleW(nullptr);
        HWND pw = CreateWindowExW(0, L"TnmTestPaintSkip", L"popup", WS_POPUP, -3000, -3000, 640, 480, nullptr, nullptr, inst, nullptr);
        CHECK(pw != nullptr);
        if (pw) {
            FreePopupBackBuffer();
            PaintPopup(pw);
            HDC dc1 = g_popupBufDC; HBITMAP bm1 = g_popupBufBmp;
            CHECK(dc1 != nullptr && bm1 != nullptr);
            CHECK(g_popupBufW == 640 && g_popupBufH == 480);
            PaintPopup(pw);
            CHECK(g_popupBufDC == dc1 && g_popupBufBmp == bm1);
            SetWindowPos(pw, nullptr, 0, 0, 500, 360, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            PaintPopup(pw);
            CHECK(g_popupBufDC != nullptr && g_popupBufW == 500 && g_popupBufH == 360);
            HDC dc2 = g_popupBufDC;
            FreePopupBackBuffer();
            CHECK(g_popupBufDC == nullptr && g_popupBufBmp == nullptr && g_popupBufW == 0 && g_popupBufH == 0);
            FreePopupBackBuffer();
            CHECK(g_popupBufDC == nullptr && g_popupBufBmp == nullptr);
            (void)dc2;
            DestroyWindow(pw);
        }
    }

    // App icon cache: a cached icon is returned as the same pointer, Clear frees it and a
    // later lookup rebuilds a valid bitmap (exercised with a system exe that has an icon).
    {
        AppIconCache c;
        const std::wstring probeExe = L"C:\\Windows\\System32\\notepad.exe";
        Bitmap* i1 = c.Get(probeExe);
        if (i1) {
            CHECK(c.Get(probeExe) == i1);
            CHECK(c.Get(L"c:\\windows\\system32\\NOTEPAD.EXE") == i1);   // case-insensitive key
            c.Clear();
            Bitmap* i2 = c.Get(probeExe);
            CHECK(i2 != nullptr);
            c.Clear();
        } else {
            // No icon available in this environment: empty path and clear are still safe.
            CHECK(c.Get(L"") == nullptr);
            c.Clear();
        }
        c.Clear();
    }

    // AppResolver: per-source cadence, and a PID whose image name changed is re-queried.
    {
        AppResolver r;
        const DWORD me = GetCurrentProcessId();
        std::unordered_map<DWORD, Flow> pb;
        pb[me].down = 4096; pb[me].up = 1024;
        pb[0xFFFFFFF0u].down = 64;   // vanished PID: resolved directly, never crashes
        auto out = r.ResolveTick(pb, 1000, false);
        CHECK(!out.empty());
        CHECK(AppResolverTestAccess::SockAt(r) != 0 && AppResolverTestAccess::SvcAt(r) != 0 &&
              AppResolverTestAccess::ProcsAt(r) != 0);
        const ULONGLONG ts = AppResolverTestAccess::SockAt(r);
        const ULONGLONG tv = AppResolverTestAccess::SvcAt(r);
        const ULONGLONG tp = AppResolverTestAccess::ProcsAt(r);
        auto out2 = r.ResolveTick(pb, 1000, false);
        CHECK(!out2.empty());
        CHECK(AppResolverTestAccess::SockAt(r) == ts && AppResolverTestAccess::SvcAt(r) == tv &&
              AppResolverTestAccess::ProcsAt(r) == tp);
        // Only the socket table is due: services and processes stay on the cached snapshot.
        // Wait for the tick counter to move past ts, then pin the meta timestamps fresh so the
        // check is deterministic however long the earlier collection took.
        for (int w = 0; w < 50 && GetTickCount64() <= ts; w++) Sleep(1);
        const ULONGLONG fresh = GetTickCount64();
        AppResolverTestAccess::SetSvcAt(r, fresh);
        AppResolverTestAccess::SetProcsAt(r, fresh);
        AppResolverTestAccess::SetSockAt(r, fresh - AppResolver::kSockCacheMs - 5);
        r.ResolveTick(pb, 1000, false);
        CHECK(AppResolverTestAccess::SockAt(r) > ts && AppResolverTestAccess::SvcAt(r) == fresh &&
              AppResolverTestAccess::ProcsAt(r) == fresh);
        // Stale PID reuse: the cached entry carries the right exe name but a stale path, and
        // the previous process snapshot has a different image name for this PID. The refresh
        // must drop the cache entry and resolve the new process instead of keeping the path.
        WCHAR selfPath[MAX_PATH * 2] = {};
        DWORD n = GetModuleFileNameW(nullptr, selfPath, ARRAYSIZE(selfPath));
        std::wstring selfName = n ? std::wstring(selfPath, n) : L"";
        const size_t sl = selfName.rfind(L'\\');
        if (sl != std::wstring::npos) selfName = selfName.substr(sl + 1);
        ProcCacheEntry stale;
        stale.exeName = selfName;
        stale.exePath = L"Z:\\stale\\old-name.exe";
        stale.friendlyName = L"old-name";
        AppResolverTestAccess::SeedPidCache(r, me, stale);
        AppResolverTestAccess::SetProcName(r, me, L"zz-stale-image-name.exe");
        AppResolverTestAccess::SetProcsAt(r, GetTickCount64() - AppResolver::kMetaCacheMs - 5);
        auto out3 = r.ResolveTick(pb, 1000, false);
        CHECK(!out3.empty());
        std::wstring cachedPath;
        const bool have = AppResolverTestAccess::PidCachePath(r, me, cachedPath);
        CHECK(!have || cachedPath != L"Z:\\stale\\old-name.exe");
        bool foundReal = false;
        for (const auto& a : out3)
            if (!a.exePath.empty() && a.exePath != L"Z:\\stale\\old-name.exe" && a.exePath == selfPath) foundReal = true;
        CHECK(foundReal);
        // A PID only in pidBytes (not in the cached process snapshot) still resolves.
        std::unordered_map<DWORD, Flow> pbNew;
        pbNew[0xFFFFFFF0u].down = 512;
        auto out4 = r.ResolveTick(pbNew, 1000, false);
        CHECK(!out4.empty());
    }
}

static void TestUpdater() {
    // Version parsing / comparison
    CHECK(UpdateCleanVersion(L"v1.2.0") == L"1.2.0");
    CHECK(UpdateCleanVersion(L" V2.0.0 ") == L"2.0.0");
    const UpdateVersion v110 = UpdateParseVersion(L"1.1.0");
    const UpdateVersion v120 = UpdateParseVersion(L"1.2.0");
    const UpdateVersion v119 = UpdateParseVersion(L"1.1.9");
    const UpdateVersion v1100 = UpdateParseVersion(L"1.10.0");
    const UpdateVersion v12 = UpdateParseVersion(L"1.2");
    const UpdateVersion v1201 = UpdateParseVersion(L"1.2.0.1");
    CHECK(UpdateCompareVersions(v120, v110) > 0);
    CHECK(UpdateCompareVersions(v110, v120) < 0);
    CHECK(UpdateCompareVersions(v120, v12) == 0);
    CHECK(UpdateCompareVersions(v1100, v119) > 0);
    CHECK(UpdateCompareVersions(v1201, v120) > 0);
    CHECK(UpdateCompareVersions(UpdateParseVersion(L"garbage"), UpdateParseVersion(L"0.0.0")) == 0);

    // Release JSON field extraction and asset lookup
    const std::string json =
        "{\"tag_name\":\"v9.9.9\",\"name\":\"Tray Network Meter v9.9.9\",\"assets\":["
        "{\"name\":\"TrayNetworkMeter-Setup-9.9.9.exe\",\"browser_download_url\":\"https://example.invalid/TrayNetworkMeter-Setup-9.9.9.exe\"},"
        "{\"name\":\"TrayNetworkMeter-9.9.9-Portable.exe\",\"browser_download_url\":\"https://example.invalid/TrayNetworkMeter-9.9.9-Portable.exe\"},"
        "{\"name\":\"tray-network-meter.wh.cpp\",\"browser_download_url\":\"https://example.invalid/tray-network-meter.wh.cpp\"}]}";
    std::string tag, url;
    CHECK(UpdateJsonStringField(json, "tag_name", tag) && tag == "v9.9.9");
    CHECK(!UpdateJsonStringField(json, "missing_key", tag) && tag.empty());
    CHECK(UpdateFindAssetUrl(json, "tray-network-meter.wh.cpp", url) && url == "https://example.invalid/tray-network-meter.wh.cpp");
    CHECK(UpdateFindAssetUrl(json, "TRAYNETWORKMETER-SETUP-9.9.9.EXE", url) && url.find("Setup-9.9.9") != std::string::npos);
    CHECK(UpdateFindAssetUrl(json, "TrayNetworkMeter-9.9.9-Portable.exe", url) && url.find("Portable") != std::string::npos);
    CHECK(!UpdateFindAssetUrl(json, "TrayNetworkMeter-Setup-1.2.0.exe", url) && url.empty());

    // Latest-release redirect / page tag extraction and deterministic asset URL
    {
        std::string tag;
        CHECK(UpdateExtractReleaseTag("https://github.com/Sid954/tray-network-meter/releases/tag/v1.2.0", tag) && tag == "v1.2.0");
        CHECK(UpdateExtractReleaseTag("<a href=\"/Sid954/tray-network-meter/releases/tag/v2.0.1\">x</a>", tag) && tag == "v2.0.1");
        CHECK(UpdateExtractReleaseTag("https://github.com/x/y/releases/tag/v1.2.0-rc1", tag) && tag == "v1.2.0-rc1");
        CHECK(!UpdateExtractReleaseTag("https://github.com/x/y/releases/latest", tag) && tag.empty());
        CHECK(!UpdateExtractReleaseTag("/releases/tag/notaversion", tag) && tag.empty());
        CHECK(UpdateReleaseDownloadUrl("v1.2.0", L"TrayNetworkMeter-Setup-1.2.0.exe") ==
              L"https://github.com/Sid954/tray-network-meter/releases/download/v1.2.0/TrayNetworkMeter-Setup-1.2.0.exe");
        CHECK(UpdateReleaseDownloadUrl("v9.9.9", L"tray-network-meter.wh.cpp") ==
              L"https://github.com/Sid954/tray-network-meter/releases/download/v9.9.9/tray-network-meter.wh.cpp");
    }

    // Asset names per edition
    CHECK(UpdateAssetName(UpdateEdition::Installed, L"1.2.0") == L"TrayNetworkMeter-Setup-1.2.0.exe");
    CHECK(UpdateAssetName(UpdateEdition::Portable, L"1.2.0") == L"TrayNetworkMeter-1.2.0-Portable.exe");
    CHECK(UpdateAssetName(UpdateEdition::Mod, L"1.2.0") == L"tray-network-meter.wh.cpp");

    // Download sanity check in a throwaway temp folder
    {
        wchar_t tmp[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tmp);
        const std::wstring dir = std::wstring(tmp) + L"TNM-update-test";
        CreateDirectoryW(dir.c_str(), nullptr);
        auto writeFile = [](const std::wstring& path, const char* data, DWORD len) {
            HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (h == INVALID_HANDLE_VALUE) return false;
            DWORD w = 0;
            const BOOL ok = WriteFile(h, data, len, &w, nullptr);
            CloseHandle(h);
            return ok && w == len;
        };
        const std::wstring okExe = dir + L"\\ok.exe", badExe = dir + L"\\bad.exe";
        const std::wstring okMod = dir + L"\\ok.wh.cpp", badMod = dir + L"\\bad.wh.cpp";
        CHECK(writeFile(okExe, "MZ\x90\x00rest", 8));
        CHECK(writeFile(badExe, "not an exe", 10));
        CHECK(writeFile(okMod, "// ==WindhawkMod==\n// @id test\n", 27));
        CHECK(writeFile(badMod, "<html>nope</html>", 17));
        std::wstring err;
        CHECK(UpdateVerifyDownloaded(okExe, UpdateEdition::Installed, err));
        CHECK(!UpdateVerifyDownloaded(badExe, UpdateEdition::Installed, err) && !err.empty());
        CHECK(UpdateVerifyDownloaded(okMod, UpdateEdition::Mod, err));
        CHECK(!UpdateVerifyDownloaded(badMod, UpdateEdition::Mod, err) && !err.empty());
        CHECK(!UpdateVerifyDownloaded(dir + L"\\missing.exe", UpdateEdition::Installed, err));
        // SHA-256 of a downloaded file ("abc") matches the published SHA-256 test vector.
        {
            const std::wstring abc = dir + L"\\abc.bin";
            CHECK(writeFile(abc, "abc", 3));
            std::string hex;
            CHECK(UpdateSha256File(abc, hex, err));
            CHECK(hex == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
            DeleteFileW(abc.c_str());
        }
        DeleteFileW(okExe.c_str()); DeleteFileW(badExe.c_str());
        DeleteFileW(okMod.c_str()); DeleteFileW(badMod.c_str());
        RemoveDirectoryW(dir.c_str());
    }

    // Settings page surface
    {
        CHECK(UpdateStatusText().find(L"Tray Network Meter") == 0);
        bool open = true, busy = true;
        CHECK(UpdateButtonLabel(&busy, &open) == L"Check for updates");
        CHECK(!busy && !open);
        const std::vector<SetRow> rows = BuildSettingsRows(GetUiPrefs(), L"", 0);
        bool foundCheck = false, foundAuto = false;
        for (const SetRow& r : rows) {
            if (r.target == SET_CHECK_UPDATE) {
                foundCheck = true;
                CHECK(r.section == L"App updates");
                CHECK(r.ctl == CTL_BUTTON);
                CHECK(r.value == L"Check for updates");
                CHECK(!r.disabled);
            }
            if (r.label == L"Automatic updates") {
                foundAuto = true;
                CHECK(r.section == L"App updates");
#ifndef TNM_STANDALONE
                CHECK(r.target == SET_OPEN_WINDHAWK);
#endif
            }
        }
        CHECK(foundCheck && foundAuto);
        // Settings are grouped: each section is contiguous, Appearance leads and About closes it
        {
            std::vector<std::wstring> seen;
            bool contiguous = true, foundAuthor = false, foundGithub = false;
            std::wstring prev;
            for (const SetRow& r : rows) {
                if (r.section != prev) {
                    for (const std::wstring& s : seen) if (s == r.section) contiguous = false;
                    seen.push_back(r.section);
                    prev = r.section;
                }
                if (r.target == SET_ABOUT_AUTHOR) { foundAuthor = true; CHECK(r.section == L"About" && r.ctl == CTL_BUTTON && !r.value.empty()); }
                if (r.target == SET_ABOUT_GITHUB) { foundGithub = true; CHECK(r.section == L"About" && r.ctl == CTL_BUTTON && !r.value.empty()); }
            }
            CHECK(contiguous);
            CHECK(foundAuthor && foundGithub);
            CHECK(rows.front().section == L"Appearance" && rows.back().section == L"About");
            CHECK(seen.size() >= 4 && seen[0] == L"Appearance" && seen[1] == L"Animations" && seen[2] == L"Dashboard" && seen[3] == L"Taskbar pill");
        }
        // Updates.AutoUpdate schema value flows into Settings.autoUpdate
        {
            std::lock_guard<std::mutex> l(whstub::Mx());
            whstub::SetInts()[L"Updates.AutoUpdate"] = 1;
        }
        LoadSettings();
        CHECK(GetSettings().autoUpdate);
        {
            std::lock_guard<std::mutex> l(whstub::Mx());
            whstub::SetInts()[L"Updates.AutoUpdate"] = 0;
        }
        LoadSettings();
        CHECK(!GetSettings().autoUpdate);
        {
            std::lock_guard<std::mutex> l(whstub::Mx());
            whstub::SetInts().erase(L"Updates.AutoUpdate");
        }
        LoadSettings();
    }
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    // GDI+ is needed by the code paths that measure text (widget view building).
    GdiplusStartupInput gdipIn;
    ULONG_PTR gdipToken = 0;
    if (GdiplusStartup(&gdipToken, &gdipIn, nullptr) != Ok) gdipToken = 0;
    if (gdipToken) g_gdiplusReady.store(true);   // same order as Wh_ModInit: fonts register after GDI+ is up
    LoadSettings();
    TestTables();
    TestFormats();
    TestStoreAndHeadline();
    TestLoadSaved();
    TestOptionsAndPrefs();
    TestLayouts();
    TestSpeedSortingAndRateLimit();
    TestOpacity();
    TestRound6And7();
    TestRound8();
    TestRound9();
    TestRound10();
    TestRound11();
    ResetSpeedState();
    TestRound12();
    TestRound13();
    TestRound14();
    TestRound15();
    TestRound16();
    TestRound17();
    TestRound18();
    TestRound19();
    TestRound20();
    TestRound21();
    TestRound22();
    TestUpdater();
    printf("%d passed, %d failed\n", g_pass, g_fail);
    if (gdipToken) GdiplusShutdown(gdipToken);
    return g_fail == 0 ? 0 : 1;
}
