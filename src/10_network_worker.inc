// ===========================================================================
// Network worker, ETW per-app tracker, service & socket resolver
// ===========================================================================
static const int kSparkSamples = 28;
// Today's Task Manager-style throughput graph: one real sample per second, the last 60 seconds.
static const int kThroughputSamples = 60;
static const int kThroughputBucketMs = 1000;
static std::atomic<double> g_downSpeed{0.0};
static std::atomic<double> g_upSpeed{0.0};
static std::atomic<bool> g_connected{false};
static std::atomic<bool> g_combined{false};
static std::atomic<bool> g_etwActive{false};
static std::atomic<bool> g_etwAccessDenied{false};
static std::atomic<DWORD> g_etwLastError{0};  // last ETW start failure code (0 = none / active)
static std::atomic<bool> g_retryEtw{false};

static std::mutex g_netInfoMx;
static std::wstring g_adapterAlias;
static std::wstring g_adapterDescription;
static std::wstring g_adapterIpv4;
static std::array<double, kSparkSamples> g_sparkDown{};
static std::array<double, kSparkSamples> g_sparkUp{};
static int g_sparkHead = 0;
// 60 one-second throughput samples (bytes/s, receive and send) behind the Today tab graph.
static std::array<double, kThroughputSamples> g_tputDown{};
static std::array<double, kThroughputSamples> g_tputUp{};
static int g_tputHead = 0;
static double g_tputAccDown = 0.0;   // rate * ms collected in the open 1-second bucket
static double g_tputAccUp = 0.0;
static uint64_t g_tputAccMs = 0;
// Top apps/services of each recorded second, aligned with g_tputDown/g_tputUp, so hovering a
// second in the graph can name the apps that moved those bytes (when per-app tracking has data).
static const int kTputTopApps = 3;
static const int kTputAllAppsMax = 24;   // per-second cap for the pinned card's full app list
struct TputAppUse {
    std::wstring name;
    bool isService = false;
    double downBps = 0.0;
    double upBps = 0.0;
};
struct TputSecondApps {
    int count = 0;
    TputAppUse apps[kTputTopApps];
    std::vector<TputAppUse> all;   // every app that moved bytes in this second (ranked, capped)
};
struct TputAppAcc {   // one app's accumulation in the open second (rate * ms)
    std::wstring name;
    bool isService = false;
    double down = 0.0;
    double up = 0.0;
};
static std::array<TputSecondApps, kThroughputSamples> g_tputApps{};
static std::unordered_map<std::wstring, TputAppAcc> g_tputAppAcc;

static std::atomic<uint32_t> g_pendingReset{0};
static std::atomic<HWND> g_hWidget{nullptr};
static std::atomic<HWND> g_hPopup{nullptr};
static std::atomic<HWND> g_hTooltip{nullptr};
static std::atomic<bool> g_embedded{false};
static HINSTANCE g_appInstance = nullptr;
static UINT g_taskbarCreatedMsg = 0;

// Round 11: global hotkeys. Each is registered on the (always existing) dashboard window and
// silently skipped when another app already owns the combination.
static const int kHotkeyIdDashboard = 1, kHotkeyIdPause = 2, kHotkeyIdSpeed = 3;
static const int kHotkeyCount = 3;
static const UINT kHotkeyMods = MOD_CONTROL | MOD_ALT | MOD_NOREPEAT;
static const UINT kHotkeyVks[kHotkeyCount] = {'N', 'P', 'S'};
static bool g_hotkeysRegistered[kHotkeyCount] = {false, false, false};   // UI thread only

static void SyncGlobalHotkeys() {
    HWND popup = g_hPopup.load();
    if (!popup) return;
    const bool want = g_hotkeysEnabledA.load() != 0;
    for (int i = 0; i < kHotkeyCount; i++) {
        if (want && !g_hotkeysRegistered[i]) {
            g_hotkeysRegistered[i] = RegisterHotKey(popup, kHotkeyIdDashboard + i, kHotkeyMods, kHotkeyVks[i]) != 0;
        } else if (!want && g_hotkeysRegistered[i]) {
            UnregisterHotKey(popup, kHotkeyIdDashboard + i);
            g_hotkeysRegistered[i] = false;
        }
    }
}

static void UnregisterGlobalHotkeys() {
    HWND popup = g_hPopup.load();
    for (int i = 0; i < kHotkeyCount; i++) {
        if (g_hotkeysRegistered[i] && popup) UnregisterHotKey(popup, kHotkeyIdDashboard + i);
        g_hotkeysRegistered[i] = false;
    }
}
static HANDLE g_stopEvent = nullptr;
static HANDLE g_wakeEvent = nullptr;
static HANDLE g_updaterWakeEvent = nullptr;

static void WakeWorker() {
    if (g_wakeEvent) SetEvent(g_wakeEvent);
}

struct LiveInfo {
    double downBps = 0;
    double upBps = 0;
    bool connected = false;
    bool combined = false;
    std::wstring alias;
    std::wstring description;
    std::wstring ipv4;
    std::array<double, kSparkSamples> sparkDown{};
    std::array<double, kSparkSamples> sparkUp{};
    std::array<double, kThroughputSamples> tputDown{};   // oldest -> newest, one sample per second
    std::array<double, kThroughputSamples> tputUp{};
    std::array<TputSecondApps, kThroughputSamples> tputApps{};   // top apps of each second (may be empty)
};

static void PushSparkSample(double downBps, double upBps) {
    std::lock_guard<std::mutex> lock(g_netInfoMx);
    g_sparkDown[g_sparkHead] = downBps;
    g_sparkUp[g_sparkHead] = upBps;
    g_sparkHead = (g_sparkHead + 1) % kSparkSamples;
}

// Folds one worker tick into the 1-second buckets behind the Today throughput graph. The tick's
// rates are time-weighted by the tick length, so refresh rates other than 1 s still produce true
// per-second averages: each completed second becomes one sample in the 60-second ring.
static void PushThroughputTick(double downBps, double upBps, uint64_t elapsedMs,
                               const std::vector<AppLiveSnap>& snaps = {}) {
    if (elapsedMs == 0) return;
    std::lock_guard<std::mutex> lock(g_netInfoMx);
    g_tputAccDown += std::max(0.0, downBps) * (double)elapsedMs;
    g_tputAccUp += std::max(0.0, upBps) * (double)elapsedMs;
    g_tputAccMs += elapsedMs;
    // Per-app bytes for the open second, from the same tick's real ETW deltas (empty when
    // per-app tracking is off or nothing moved for an app).
    for (const AppLiveSnap& sn : snaps) {
        const double d = std::max(0.0, sn.downBps), u = std::max(0.0, sn.upBps);
        if (d <= 0.0 && u <= 0.0) continue;
        TputAppAcc& a = g_tputAppAcc[sn.key];
        if (a.name.empty()) { a.name = sn.displayName.empty() ? sn.key : sn.displayName; a.isService = sn.isService; }
        a.down += d * (double)elapsedMs;
        a.up += u * (double)elapsedMs;
    }
    while (g_tputAccMs >= (uint64_t)kThroughputBucketMs) {
        const double accMs = (double)g_tputAccMs;
        const double sampleDown = g_tputAccDown / accMs;
        const double sampleUp = g_tputAccUp / accMs;
        // Rank this second's apps by total rate and keep the top few for the hover card.
        TputSecondApps sec;
        {
            std::vector<std::pair<double, const TputAppAcc*>> ranked;
            ranked.reserve(g_tputAppAcc.size());
            for (const auto& kv : g_tputAppAcc) {
                const double d = kv.second.down / accMs, u = kv.second.up / accMs;
                if (d + u > 0.0) ranked.push_back({d + u, &kv.second});
            }
            std::sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
                if (a.first != b.first) return a.first > b.first;
                return a.second->name < b.second->name;
            });
            sec.all.reserve(std::min<size_t>(ranked.size(), (size_t)kTputAllAppsMax));
            for (size_t i = 0; i < ranked.size() && i < (size_t)kTputAllAppsMax; i++) {
                TputAppUse u;
                u.name = ranked[i].second->name;
                u.isService = ranked[i].second->isService;
                u.downBps = ranked[i].second->down / accMs;
                u.upBps = ranked[i].second->up / accMs;
                if (i < (size_t)kTputTopApps) sec.apps[sec.count++] = u;
                sec.all.push_back(std::move(u));
            }
        }
        g_tputApps[g_tputHead] = std::move(sec);
        g_tputDown[g_tputHead] = sampleDown;
        g_tputUp[g_tputHead] = sampleUp;
        g_tputHead = (g_tputHead + 1) % kThroughputSamples;
        // One full second is consumed; any leftover time keeps weighting the next bucket.
        g_tputAccDown = std::max(0.0, g_tputAccDown - sampleDown * (double)kThroughputBucketMs);
        g_tputAccUp = std::max(0.0, g_tputAccUp - sampleUp * (double)kThroughputBucketMs);
        g_tputAccMs -= (uint64_t)kThroughputBucketMs;
        // Apps keep exactly the unfinished slice of their accumulation.
        const double keep = (double)g_tputAccMs / accMs;
        if (keep <= 0.0) g_tputAppAcc.clear();
        else {
            for (auto it = g_tputAppAcc.begin(); it != g_tputAppAcc.end();) {
                it->second.down *= keep; it->second.up *= keep;
                if (it->second.down + it->second.up <= 0.0) it = g_tputAppAcc.erase(it); else ++it;
            }
        }
    }
}

// Per-minute top apps for the "60 min" graph hover card. The per-app store persists hourly
// buckets only, so recent minutes are kept in memory (real ETW byte deltas, same source as the
// 60 s hover): a working map for the open minute, and one finalized ranked list per past minute.
static const int kMinuteAppSlots = 64;
static const int kMinuteAppsKeep = 8;
struct MinuteAppBucket {
    int64_t minuteKey = INT64_MIN;
    std::vector<AppUseAmount> top;
};
static std::array<MinuteAppBucket, kMinuteAppSlots> g_minuteApps{};
static std::unordered_map<std::wstring, AppUseAmount> g_minuteAppOpen;
static int64_t g_minuteAppOpenKey = INT64_MIN;

// Folds one worker tick's per-app bytes into the open minute; on a minute rollover the finished
// minute is ranked and stored in its slot (guarded by key, so lookups never read a stale minute).
static void FoldMinuteApps(int64_t minuteKey, const std::vector<AppLiveSnap>& snaps, bool record) {
    if (!record) return;
    std::lock_guard<std::mutex> lock(g_netInfoMx);
    if (g_minuteAppOpenKey != minuteKey) {
        if (g_minuteAppOpenKey != INT64_MIN && !g_minuteAppOpen.empty()) {
            std::vector<AppUseAmount> ranked;
            ranked.reserve(g_minuteAppOpen.size());
            for (auto& kv : g_minuteAppOpen) ranked.push_back(kv.second);
            std::sort(ranked.begin(), ranked.end(), [](const AppUseAmount& a, const AppUseAmount& b) {
                const double ta = a.down + a.up, tb = b.down + b.up;
                if (ta != tb) return ta > tb;
                return a.name < b.name;
            });
            if ((int)ranked.size() > kMinuteAppsKeep) ranked.resize((size_t)kMinuteAppsKeep);
            int slot = (int)(((g_minuteAppOpenKey % kMinuteAppSlots) + kMinuteAppSlots) % kMinuteAppSlots);
            g_minuteApps[(size_t)slot].minuteKey = g_minuteAppOpenKey;
            g_minuteApps[(size_t)slot].top = std::move(ranked);
        }
        g_minuteAppOpen.clear();
        g_minuteAppOpenKey = minuteKey;
    }
    for (const AppLiveSnap& s : snaps) {
        if (s.deltaDown == 0 && s.deltaUp == 0) continue;
        AppUseAmount& a = g_minuteAppOpen[s.key];
        if (a.name.empty()) { a.name = s.displayName.empty() ? (s.subLabel.empty() ? s.key : s.subLabel) : s.displayName; a.isService = s.isService; }
        a.down += (double)s.deltaDown;
        a.up += (double)s.deltaUp;
    }
}

// Top apps of the minute with key `minuteKey` (oldest kept ring entry, finalized or still open).
static std::vector<AppUseAmount> GetMinuteTopApps(int64_t minuteKey, int maxCount) {
    std::vector<AppUseAmount> out;
    if (maxCount <= 0) return out;
    std::lock_guard<std::mutex> lock(g_netInfoMx);
    if (minuteKey == g_minuteAppOpenKey) {
        for (const auto& kv : g_minuteAppOpen) out.push_back(kv.second);
        std::sort(out.begin(), out.end(), [](const AppUseAmount& a, const AppUseAmount& b) {
            const double ta = a.down + a.up, tb = b.down + b.up;
            if (ta != tb) return ta > tb;
            return a.name < b.name;
        });
    } else {
        int slot = (int)(((minuteKey % kMinuteAppSlots) + kMinuteAppSlots) % kMinuteAppSlots);
        const MinuteAppBucket& b = g_minuteApps[(size_t)slot];
        if (b.minuteKey == minuteKey) out = b.top;
    }
    if ((int)out.size() > maxCount) out.resize((size_t)maxCount);
    return out;
}

// Clears the graph history (tests and a full reset use this; the worker ring starts empty anyway).
static void ResetThroughputHistory() {
    std::lock_guard<std::mutex> lock(g_netInfoMx);
    g_tputDown.fill(0.0);
    g_tputUp.fill(0.0);
    g_tputApps.fill(TputSecondApps{});
    g_tputHead = 0;
    g_tputAccDown = 0.0;
    g_tputAccUp = 0.0;
    g_tputAccMs = 0;
    g_tputAppAcc.clear();
    for (MinuteAppBucket& b : g_minuteApps) { b.minuteKey = INT64_MIN; b.top.clear(); }
    g_minuteAppOpen.clear();
    g_minuteAppOpenKey = INT64_MIN;
}

// Pausing stops recording (the worker simply stops storing new speeds/samples); the last
// measured values and graph stay on screen, frozen, instead of dropping to zero.
static LiveInfo GetLiveInfo() {
    LiveInfo info;
    info.downBps = g_downSpeed.load();
    info.upBps = g_upSpeed.load();
    info.connected = g_connected.load();
    info.combined = g_combined.load();
    std::lock_guard<std::mutex> lock(g_netInfoMx);
    info.alias = g_adapterAlias;
    info.description = g_adapterDescription;
    info.ipv4 = g_adapterIpv4;
    for (int i = 0; i < kSparkSamples; i++) {
        int idx = (g_sparkHead + i) % kSparkSamples;
        info.sparkDown[i] = g_sparkDown[idx];
        info.sparkUp[i] = g_sparkUp[idx];
    }
    for (int i = 0; i < kThroughputSamples; i++) {
        int idx = (g_tputHead + i) % kThroughputSamples;
        info.tputDown[i] = g_tputDown[idx];
        info.tputUp[i] = g_tputUp[idx];
        info.tputApps[i] = g_tputApps[idx];
    }
    return info;
}

static void RequestReset(uint32_t flags) { g_pendingReset.fetch_or(flags); }

static bool TextLooksVirtual(const std::wstring& text) {
    static const wchar_t* kWords[] = {
        L"virtual", L"hyper-v", L"vethernet", L"vmware", L"virtualbox", L"vbox",
        L"docker", L"loopback", L"wireguard", L"wintun", L"openvpn", L"tap-windows",
        L"tap adapter", L"tun ", L"vpn", L"anyconnect", L"globalprotect", L"pangp",
        L"check point", L"checkpoint", L"juniper", L"pulse secure", L"fortinet",
        L"fortissl", L"teredo", L"isatap", L"npcap", L"bluetooth", L"wan miniport",
        L"ras async", L"tailscale", L"zerotier", L"cloudflare warp", L"multiplexor",
        L"qos packet", L"sangfor", L"easyconnect", L"nordlynx", L"mullvad",
        L"protonvpn", L"softether", L"hamachi", L"radmin", L"network bridge",
        L"kernel debug", L"wi-fi direct", L"local area connection*",
    };
    std::wstring lower = ToLower(text);
    for (const wchar_t* w : kWords) {
        if (lower.find(w) != std::wstring::npos) return true;
    }
    return false;
}

static std::wstring GetAdapterIpv4(const NET_LUID& luid) {
    PMIB_UNICASTIPADDRESS_TABLE table = nullptr;
    if (GetUnicastIpAddressTable(AF_INET, &table) != NO_ERROR || !table) return L"";
    std::wstring result;
    for (ULONG i = 0; i < table->NumEntries; i++) {
        const MIB_UNICASTIPADDRESS_ROW& row = table->Table[i];
        if (row.InterfaceLuid.Value != luid.Value || row.Address.si_family != AF_INET) continue;
        IN_ADDR addr = ((const SOCKADDR_IN*)&row.Address)->sin_addr;
        DWORD host = ntohl(addr.s_addr);
        if (((host >> 24) == 169 && (host >> 16) == 0xA9FE) || host == 0) continue;
        WCHAR buf[64] = {};
        if (InetNtopW(AF_INET, &addr, buf, ARRAYSIZE(buf))) {
            result = buf;
            break;
        }
    }
    FreeMibTable(table);
    return result;
}

struct AdapterPick {
    bool valid = false;
    bool defaultRoute = false;
    NET_LUID luid{};
    uint64_t inOctets = 0;
    uint64_t outOctets = 0;
    std::wstring alias;
    std::wstring description;
    std::wstring ipv4;
};

static ULONG GetInterfaceMetricForLuid(const NET_LUID& luid, ADDRESS_FAMILY family) {
    MIB_IPINTERFACE_ROW row{};
    row.Family = family;
    row.InterfaceLuid = luid;
    return GetIpInterfaceEntry(&row) == NO_ERROR ? row.Metric : 0;
}

static bool GetDefaultRouteLuid(NET_LUID* outLuid) {
    for (ADDRESS_FAMILY family : {AF_INET, AF_INET6}) {
        PMIB_IPFORWARD_TABLE2 table = nullptr;
        if (GetIpForwardTable2(family, &table) != NO_ERROR || !table) continue;
        bool found = false;
        unsigned long long bestMetric = ~0ULL;
        for (ULONG i = 0; i < table->NumEntries; i++) {
            const MIB_IPFORWARD_ROW2& row = table->Table[i];
            if (row.DestinationPrefix.PrefixLength != 0) continue;
            if (family == AF_INET) {
                if (row.NextHop.si_family != AF_INET) continue;
                if (((const SOCKADDR_IN*)&row.NextHop)->sin_addr.s_addr == 0) continue;
            } else {
                if (row.NextHop.si_family != AF_INET6) continue;
                static const IN6_ADDR kUnspecified = {};
                if (memcmp(&((const SOCKADDR_IN6*)&row.NextHop)->sin6_addr, &kUnspecified, sizeof(IN6_ADDR)) == 0) continue;
            }
            unsigned long long metric = (unsigned long long)row.Metric + GetInterfaceMetricForLuid(row.InterfaceLuid, family);
            if (!found || metric < bestMetric) {
                found = true;
                bestMetric = metric;
                *outLuid = row.InterfaceLuid;
            }
        }
        FreeMibTable(table);
        if (found) return true;
    }
    return false;
}

static bool IsPseudoAdapter(const std::wstring& description, const std::wstring& alias) {
    std::wstring text = ToLower(description + L" " + alias);
    static const wchar_t* kPseudo[] = {L"wan miniport", L"ras async", L"kernel debug", L"qos packet", L"network monitor", L"wi-fi direct virtual"};
    for (const wchar_t* w : kPseudo) {
        if (text.find(w) != std::wstring::npos) return true;
    }
    return false;
}

// Overlay adapters (VPN clients, PPP/tunnel links, virtual switches, bridges) carry
// packets that also cross the physical adapter underneath them. Summing both in
// "All adapters" mode would double-count the same traffic, so All mode only falls
// back to these when no physical adapter is up. Bluetooth PAN / Wi-Fi Direct are
// real radios and are intentionally not listed here.
static bool IsOverlayAdapter(ULONG type, const std::wstring& description, const std::wstring& alias) {
    if (type == IF_TYPE_TUNNEL || type == IF_TYPE_PPP) return true;
    std::wstring text = ToLower(description + L" " + alias);
    static const wchar_t* kOverlay[] = {
        L"virtual", L"hyper-v", L"vethernet", L"vmware", L"virtualbox", L"vbox",
        L"docker", L"loopback", L"wireguard", L"wintun", L"openvpn", L"tap-windows",
        L"tap adapter", L"tun ", L"tunnel", L"vpn", L"anyconnect", L"globalprotect",
        L"pangp", L"check point", L"checkpoint", L"juniper", L"pulse secure",
        L"fortinet", L"fortissl", L"teredo", L"isatap", L"npcap", L"wan miniport",
        L"ras async", L"tailscale", L"zerotier", L"cloudflare warp", L"multiplexor",
        L"qos packet", L"sangfor", L"easyconnect", L"nordlynx", L"mullvad",
        L"protonvpn", L"softether", L"hamachi", L"radmin", L"network bridge",
        L"kernel debug", L"wi-fi direct", L"local area connection*",
    };
    for (const wchar_t* w : kOverlay) {
        if (text.find(w) != std::wstring::npos) return true;
    }
    return false;
}

static AdapterPick PickFromRow(const MIB_IF_ROW2& row, bool isDefault) {
    AdapterPick p;
    p.valid = true;
    p.defaultRoute = isDefault;
    p.luid = row.InterfaceLuid;
    p.inOctets = row.InOctets;
    p.outOctets = row.OutOctets;
    WCHAR aliasBuf[256] = {};
    ConvertInterfaceLuidToAlias(&row.InterfaceLuid, aliasBuf, ARRAYSIZE(aliasBuf));
    p.alias = aliasBuf;
    p.description = row.Description;
    if (p.alias.empty()) p.alias = p.description;
    p.ipv4 = GetAdapterIpv4(p.luid);
    return p;
}

static std::vector<AdapterPick> PickAdapters(const Settings& s) {
    std::vector<AdapterPick> picks;
    PMIB_IF_TABLE2 table = nullptr;
    if (GetIfTable2(&table) != NO_ERROR || !table) return picks;

    const bool specific = s.adapterMode == AdapterMode::Specific && !s.adapterName.empty();
    const bool all = s.adapterMode == AdapterMode::All;
    std::wstring filterLower = ToLower(s.adapterName);
    NET_LUID defaultLuid{};
    bool haveDefault = GetDefaultRouteLuid(&defaultLuid);

    if (all) {
        std::vector<AdapterPick> overlays;
        for (ULONG i = 0; i < table->NumEntries; i++) {
            const MIB_IF_ROW2& row = table->Table[i];
            if (row.InterfaceAndOperStatusFlags.FilterInterface) continue;
            if (row.Type == IF_TYPE_SOFTWARE_LOOPBACK || row.Type == IF_TYPE_TUNNEL) continue;
            if (row.OperStatus != IfOperStatusUp) continue;
            if (row.MediaConnectState != MediaConnectStateConnected && row.MediaConnectState != MediaConnectStateUnknown) continue;
            WCHAR aliasBuf[256] = {};
            ConvertInterfaceLuidToAlias(&row.InterfaceLuid, aliasBuf, ARRAYSIZE(aliasBuf));
            if (IsPseudoAdapter(row.Description, aliasBuf)) continue;
            AdapterPick pick = PickFromRow(row, haveDefault && row.InterfaceLuid.Value == defaultLuid.Value);
            if (IsOverlayAdapter(row.Type, row.Description, pick.alias)) overlays.push_back(std::move(pick));
            else picks.push_back(std::move(pick));
        }
        // Keep only the physical links when there are any; overlay adapters would
        // otherwise count the same bytes a second time.
        if (picks.empty()) picks.swap(overlays);
        std::sort(picks.begin(), picks.end(), [](const AdapterPick& a, const AdapterPick& b) {
            if (a.defaultRoute != b.defaultRoute) return a.defaultRoute;
            return _wcsicmp(a.alias.c_str(), b.alias.c_str()) < 0;
        });
        FreeMibTable(table);
        return picks;
    }

    int bestIndex = -1;
    long long bestScore = LLONG_MIN;
    for (int pass = 0; pass < 2 && bestIndex < 0; pass++) {
        const bool relaxed = pass == 1 && !specific;
        if (pass == 1 && (specific || bestIndex >= 0)) break;
        for (ULONG i = 0; i < table->NumEntries; i++) {
            const MIB_IF_ROW2& row = table->Table[i];
            if (row.InterfaceAndOperStatusFlags.FilterInterface || row.Type == IF_TYPE_SOFTWARE_LOOPBACK) continue;
            const bool isDefault = haveDefault && row.InterfaceLuid.Value == defaultLuid.Value;
            if (row.OperStatus != IfOperStatusUp) continue;
            if (row.MediaConnectState != MediaConnectStateConnected && !(isDefault && row.MediaConnectState == MediaConnectStateUnknown)) continue;
            if (!specific && !relaxed && !isDefault && row.Type == IF_TYPE_TUNNEL) continue;

            WCHAR aliasBuf[256] = {};
            ConvertInterfaceLuidToAlias(&row.InterfaceLuid, aliasBuf, ARRAYSIZE(aliasBuf));
            std::wstring alias = aliasBuf, description = row.Description;
            std::wstring descLower = ToLower(description), aliasLower = ToLower(alias);

            long long score = 0;
            if (specific) {
                if (aliasLower.find(filterLower) == std::wstring::npos && descLower.find(filterLower) == std::wstring::npos) continue;
                if (isDefault) score += 1000000;
            } else if (isDefault) {
                score += 2000000000LL;
            } else if (!relaxed && s.excludeVirtual) {
                if (row.Type == IF_TYPE_PPP || !row.InterfaceAndOperStatusFlags.HardwareInterface) continue;
                if (TextLooksVirtual(description) || TextLooksVirtual(alias)) continue;
            }
            if (row.Type == IF_TYPE_ETHERNET_CSMACD || row.Type == IF_TYPE_IEEE80211 ||
                row.Type == IF_TYPE_WWANPP || row.Type == IF_TYPE_WWANPP2) score += 100;
            score += (row.InOctets + row.OutOctets) > 0 ? 1 : 0;
            if (score > bestScore) { bestScore = score; bestIndex = (int)i; }
        }
    }
    if (bestIndex >= 0) {
        const MIB_IF_ROW2& row = table->Table[bestIndex];
        picks.push_back(PickFromRow(row, haveDefault && row.InterfaceLuid.Value == defaultLuid.Value));
    }
    FreeMibTable(table);
    return picks;
}

