// ===========================================================================
// Windows usage-history import (WinRT NetworkInformation through raw COM)
// ===========================================================================
// Windows keeps about 60 days of per-connection traffic and shows it in Settings > Network >
// Data usage. The same numbers are available to desktop apps through
// Windows.Networking.Connectivity.NetworkInformation. The mod cannot include WinRT headers,
// so the few interfaces needed are laid out by hand (vtable slots) and resolved at runtime
// from combase.dll. Measured behaviour of the API on Windows 11:
//  - a request may start at most 59 local midnights ago; 60 days fails with E_INVALIDARG,
//  - PerHour returns 24 buckets per day aligned to local midnight (the first bucket is
//    startTime's day), so bucket i belongs to day (today - daysBack) + i / 24,
//  - INetworkUsage slot 6 = BytesSent, slot 7 = BytesReceived.
namespace usageimport {

typedef struct HSTRING__* HSTRING;
typedef HRESULT(WINAPI* PFN_RoGetActivationFactory)(HSTRING, REFIID, void**);
typedef HRESULT(WINAPI* PFN_RoInitialize)(int);
typedef void(WINAPI* PFN_RoUninitialize)();
typedef HRESULT(WINAPI* PFN_WindowsCreateString)(PCWSTR, UINT32, HSTRING*);
typedef HRESULT(WINAPI* PFN_WindowsDeleteString)(HSTRING);

struct WinRtDateTime { int64_t UniversalTime; };
struct NetworkUsageStates { int Roaming; int Shared; };

static const GUID kIID_NetworkInformationStatics = {0x5074F851, 0x950D, 0x4165, {0x9C, 0x15, 0x36, 0x56, 0x19, 0x48, 0x1E, 0xEA}};
static const GUID kIID_ConnectionProfile2 = {0xE2045145, 0x4C9F, 0x400C, {0x91, 0x50, 0x7E, 0xC7, 0xD6, 0xE2, 0x88, 0x8A}};
static const GUID kIID_AsyncInfo = {0x00000036, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
static const GUID kIID_NetworkUsage = {0x49DA8FCE, 0x9985, 0x4927, {0xBF, 0x5B, 0x07, 0x2B, 0x5C, 0x65, 0xF8, 0xD9}};

typedef HRESULT(STDMETHODCALLTYPE* FnQueryInterface)(void*, REFIID, void**);
typedef ULONG(STDMETHODCALLTYPE* FnRelease)(void*);
typedef HRESULT(STDMETHODCALLTYPE* FnGetIface)(void*, void**);
typedef HRESULT(STDMETHODCALLTYPE* FnGetAt)(void*, ULONG, void**);
typedef HRESULT(STDMETHODCALLTYPE* FnGetSize)(void*, ULONG*);
typedef HRESULT(STDMETHODCALLTYPE* FnGetStatus)(void*, int*);
typedef HRESULT(STDMETHODCALLTYPE* FnGetErrorCode)(void*, HRESULT*);
typedef HRESULT(STDMETHODCALLTYPE* FnGetResults)(void*, void**);
typedef HRESULT(STDMETHODCALLTYPE* FnGetU64)(void*, UINT64*);
typedef HRESULT(STDMETHODCALLTYPE* FnGetUsage)(void*, WinRtDateTime, WinRtDateTime, int, NetworkUsageStates, void**);

template <typename Fn>
static Fn Slot(void* obj, int slot) { return (Fn)(*(void***)obj)[slot]; }

static void ReleaseObj(void* obj) {
    if (obj) Slot<FnRelease>(obj, 2)(obj);
}

static HRESULT QueryIface(void* obj, const GUID& iid, void** out) {
    *out = nullptr;
    return Slot<FnQueryInterface>(obj, 0)(obj, iid, out);
}

// Waits for an IAsyncOperation to finish (0 started, 1 completed, 2 canceled, 3 error) and
// returns its result. Polling with a short sleep keeps this independent of apartment callbacks.
static HRESULT WaitAsync(void* op, void** result, DWORD timeoutMs) {
    void* info = nullptr;
    HRESULT hr = QueryIface(op, kIID_AsyncInfo, &info);
    if (FAILED(hr) || !info) return FAILED(hr) ? hr : E_FAIL;
    int status = 0;
    HRESULT errorCode = S_OK;
    ULONGLONG start = GetTickCount64();
    for (;;) {
        hr = Slot<FnGetStatus>(info, 7)(info, &status);
        if (FAILED(hr) || status != 0) break;
        if (GetTickCount64() - start > timeoutMs) { hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT); break; }
        Sleep(5);
    }
    if (SUCCEEDED(hr) && status != 1) Slot<FnGetErrorCode>(info, 8)(info, &errorCode);
    ReleaseObj(info);
    if (FAILED(hr)) return hr;
    if (status != 1) return FAILED(errorCode) ? errorCode : E_FAIL;
    return Slot<FnGetResults>(op, 8)(op, result);
}

// UTC FILETIME ticks of 00:00 local time `daysAgo` calendar days before today.
static int64_t LocalMidnightUtcDaysAgo(int daysAgo, const SYSTEMTIME& now) {
    FILETIME ftLocal{};
    SYSTEMTIME st = now;
    st.wHour = 0; st.wMinute = 0; st.wSecond = 0; st.wMilliseconds = 0;
    if (!SystemTimeToFileTime(&st, &ftLocal)) return 0;
    ULARGE_INTEGER u{};
    u.LowPart = ftLocal.dwLowDateTime; u.HighPart = ftLocal.dwHighDateTime;
    u.QuadPart -= (uint64_t)daysAgo * 864000000000ULL;
    FILETIME fl{u.LowPart, u.HighPart}, futc{};
    if (!LocalFileTimeToFileTime(&fl, &futc)) return 0;
    return ((int64_t)futc.dwHighDateTime << 32) | (int64_t)futc.dwLowDateTime;
}

// Runtime entry points + activation factory for NetworkInformation.
struct Api {
    PFN_RoGetActivationFactory getFactory = nullptr;
    PFN_RoInitialize roInit = nullptr;
    PFN_RoUninitialize roUninit = nullptr;
    PFN_WindowsCreateString createString = nullptr;
    PFN_WindowsDeleteString deleteString = nullptr;
    void* statics = nullptr;
    bool roInited = false;

    bool Init() {
        HMODULE combase = GetModuleHandleW(L"combase.dll");
        if (!combase) return false;
        getFactory = (PFN_RoGetActivationFactory)(void*)GetProcAddress(combase, "RoGetActivationFactory");
        roInit = (PFN_RoInitialize)(void*)GetProcAddress(combase, "RoInitialize");
        roUninit = (PFN_RoUninitialize)(void*)GetProcAddress(combase, "RoUninitialize");
        createString = (PFN_WindowsCreateString)(void*)GetProcAddress(combase, "WindowsCreateString");
        deleteString = (PFN_WindowsDeleteString)(void*)GetProcAddress(combase, "WindowsDeleteString");
        if (!getFactory || !roInit || !createString || !deleteString) return false;
        HRESULT hr = roInit(1);  // RO_INIT_MULTITHREADED
        if (hr == S_OK || hr == S_FALSE) roInited = true;
        else if (hr != RPC_E_CHANGED_MODE) return false;  // already in another apartment: activation still works
        HSTRING cls = nullptr;
        const wchar_t* name = L"Windows.Networking.Connectivity.NetworkInformation";
        if (FAILED(createString(name, (UINT32)wcslen(name), &cls)) || !cls) return false;
        hr = getFactory(cls, kIID_NetworkInformationStatics, &statics);
        deleteString(cls);
        if (FAILED(hr)) { statics = nullptr; return false; }
        return statics != nullptr;
    }

    void Shutdown() {
        ReleaseObj(statics);
        statics = nullptr;
        if (roInited && roUninit) { roUninit(); roInited = false; }
    }
};

// Adds one profile's hourly usage over [startUtc, endUtc) into hours[dayOffset * 24 + hour].
static void ReadProfileHours(void* profile, int64_t startUtc, int64_t endUtc, int days, std::vector<Flow>& hours) {
    void* p2 = nullptr;
    if (FAILED(QueryIface(profile, kIID_ConnectionProfile2, &p2)) || !p2) return;
    void* op = nullptr;
    NetworkUsageStates states{0, 0};
    HRESULT hr = Slot<FnGetUsage>(p2, 13)(p2, WinRtDateTime{startUtc}, WinRtDateTime{endUtc}, 1 /* PerHour */, states, &op);
    ReleaseObj(p2);
    if (FAILED(hr) || !op) return;
    void* vec = nullptr;
    hr = WaitAsync(op, &vec, 15000);
    ReleaseObj(op);
    if (FAILED(hr) || !vec) return;
    ULONG n = 0;
    Slot<FnGetSize>(vec, 7)(vec, &n);
    const ULONG limit = (ULONG)(days * 24);
    if (n > limit) n = limit;
    for (ULONG i = 0; i < n; i++) {
        void* item = nullptr;
        if (FAILED(Slot<FnGetAt>(vec, 6)(vec, i, &item)) || !item) continue;
        void* usage = nullptr;
        if (SUCCEEDED(QueryIface(item, kIID_NetworkUsage, &usage)) && usage) {
            UINT64 sent = 0, recv = 0;
            Slot<FnGetU64>(usage, 6)(usage, &sent);
            Slot<FnGetU64>(usage, 7)(usage, &recv);
            hours[i].down += recv;
            hours[i].up += sent;
            ReleaseObj(usage);
        }
        ReleaseObj(item);
    }
    ReleaseObj(vec);
}

// Reads the hourly usage of every connection profile for the last `daysBack` days ending at
// local midnight today. outDays[d] is the total of day (today - daysBack + d), outHours holds
// 24 buckets for the same day. Returns true when at least one profile could be read.
static bool ReadWindowsUsage(int daysBack, std::vector<Flow>& outDays, std::vector<Flow>& outHours) {
    daysBack = ClampInt(daysBack, 0, 59);
    outDays.assign((size_t)daysBack, Flow{});
    outHours.assign((size_t)daysBack * 24, Flow{});
    if (daysBack <= 0) return false;
    Api api;
    if (!api.Init()) return false;
    SYSTEMTIME now{};
    GetLocalTime(&now);
    int64_t endUtc = LocalMidnightUtcDaysAgo(0, now);
    int64_t startUtc = LocalMidnightUtcDaysAgo(daysBack, now);
    bool anyProfile = false;
    if (endUtc > 0 && startUtc > 0) {
        void* profiles = nullptr;
        HRESULT hr = Slot<FnGetIface>(api.statics, 6)(api.statics, &profiles);
        if (SUCCEEDED(hr) && profiles) {
            ULONG count = 0;
            Slot<FnGetSize>(profiles, 7)(profiles, &count);
            for (ULONG i = 0; i < count; i++) {
                void* profile = nullptr;
                if (FAILED(Slot<FnGetAt>(profiles, 6)(profiles, i, &profile)) || !profile) continue;
                ReadProfileHours(profile, startUtc, endUtc, daysBack, outHours);
                anyProfile = true;  // a readable profile counts even when it had no traffic in the window
                ReleaseObj(profile);
            }
            ReleaseObj(profiles);
        }
    }
    api.Shutdown();
    if (!anyProfile) return false;
    for (int d = 0; d < daysBack; d++) {
        Flow total;
        for (int h = 0; h < 24; h++) {
            const Flow& f = outHours[(size_t)d * 24 + h];
            total.down += f.down;
            total.up += f.up;
        }
        outDays[(size_t)d] = total;
    }
    return true;
}

// Network cost of the internet connection: true when Windows reports it as metered
// (Fixed or Variable cost). known=false when WinRT is unavailable or reports Unknown.
static bool ReadInternetMetered(bool* known) {
    if (known) *known = false;
    Api api;
    if (!api.Init()) return false;
    bool metered = false, ok = false;
    void* profile = nullptr;
    // INetworkInformationStatics slot 7 = GetInternetConnectionProfile; IConnectionProfile slot 9 = GetConnectionCost.
    if (SUCCEEDED(Slot<FnGetIface>(api.statics, 7)(api.statics, &profile)) && profile) {
        void* cost = nullptr;
        if (SUCCEEDED(Slot<FnGetIface>(profile, 9)(profile, &cost)) && cost) {
            int type = 0;  // IConnectionCost slot 6 = get_NetworkCostType (0 unknown, 1 unrestricted, 2 fixed, 3 variable)
            if (SUCCEEDED(Slot<FnGetStatus>(cost, 6)(cost, &type))) {
                if (type == 2 || type == 3) { metered = true; ok = true; }
                else if (type == 1) { metered = false; ok = true; }
            }
            ReleaseObj(cost);
        }
        ReleaseObj(profile);
    }
    api.Shutdown();
    if (known) *known = ok;
    return metered;
}

}  // namespace usageimport

// Number of days imported from the Windows usage history (shown as a note in the UI).
static std::atomic<int> g_historyImportedDays{0};
static std::atomic<bool> g_backfillRequest{false};

// Import plan for a fresh store: copy every Windows-retained day that is older than the
// oldest recorded day and older than today. Live samples are never overwritten, and today is
// always left to the live meter (the API's buckets only cover whole past days anyway).
struct BackfillPlan { int32_t firstDay = 0; int days = 0; };
static BackfillPlan PlanBackfill(int32_t today, int32_t oldestRecorded, int maxDays) {
    BackfillPlan p;
    maxDays = ClampInt(maxDays, 0, 59);
    // Importable days: today - maxDays .. today - 1, and strictly older than the oldest recorded day.
    int32_t lastImportable = today - 1;
    if (oldestRecorded != INT32_MAX) lastImportable = std::min<int32_t>(lastImportable, oldestRecorded - 1);
    p.firstDay = today - maxDays;
    p.days = lastImportable >= p.firstDay ? (int)(lastImportable - p.firstDay + 1) : 0;
    return p;
}

// Imports the Windows-retained usage into the history store. Returns the number of days added.
static int RunHistoryBackfill() {
    const int kMaxDays = 59;
    int32_t today = LocalDayNow();
    BackfillPlan plan = PlanBackfill(today, g_history.OldestRecordedDay(), kMaxDays);
    Wh_SetIntValue(L"UI.BackfillDay", today);
    if (plan.days <= 0) return 0;
    std::vector<Flow> days, hours;
    if (!usageimport::ReadWindowsUsage(kMaxDays, days, hours)) return 0;
    int added = 0;
    for (int i = 0; i < plan.days; i++) {
        int32_t day = today - kMaxDays + i;
        if (day < plan.firstDay || day > today - 1) continue;
        if (g_history.BackfillDay(day, hours.data() + (size_t)i * 24)) added++;
    }
    if (added > 0) {
        g_history.Checkpoint(true);
        int total = g_historyImportedDays.load() + added;
        g_historyImportedDays.store(total);
        Wh_SetIntValue(L"UI.BackfillDays", total);
    }
    return added;
}

