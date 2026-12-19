// ---------------------------------------------------------------------------
// ETW Real-Time Kernel Network Consumer + Process/Service/Socket Resolver
// ---------------------------------------------------------------------------
// The standalone app uses its own ETW session name so it never stops or collides with the
// Windhawk mod's real-time session when both run side by side.
#ifdef TNM_STANDALONE
static const wchar_t* kEtwSessionName = L"TrayNetworkMeterETW";
#else
static const wchar_t* kEtwSessionName = L"WhTrayNetworkMeterETW";
#endif
static const GUID kKernelNetworkProviderGuid = {
    0x7dd42a49, 0x5329, 0x4832, {0x8d, 0xfd, 0x43, 0xd9, 0x79, 0x15, 0x3a, 0x88}};

class EtwSession {
   public:
    ~EtwSession() { Stop(); }

    bool Start() {
        Stop();
        s_self = this;
        const size_t nameBytes = (wcslen(kEtwSessionName) + 1) * sizeof(WCHAR);
        const size_t propsSize = sizeof(EVENT_TRACE_PROPERTIES) + nameBytes;

        std::vector<BYTE> stopBuf(propsSize, 0);
        auto* stopProps = (EVENT_TRACE_PROPERTIES*)stopBuf.data();
        stopProps->Wnode.BufferSize = (ULONG)propsSize;
        stopProps->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
        ControlTraceW(0, kEtwSessionName, stopProps, EVENT_TRACE_CONTROL_STOP);

        std::vector<BYTE> buf(propsSize, 0);
        auto* props = (EVENT_TRACE_PROPERTIES*)buf.data();
        props->Wnode.BufferSize = (ULONG)propsSize;
        props->Wnode.Flags = WNODE_FLAG_TRACED_GUID;
        props->Wnode.ClientContext = 1;
        props->LogFileMode = EVENT_TRACE_REAL_TIME_MODE;
        props->MinimumBuffers = 4;
        props->MaximumBuffers = 32;
        props->FlushTimer = 1;
        props->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);

        ULONG st = StartTraceW(&m_sessionHandle, kEtwSessionName, props);
        if (st != ERROR_SUCCESS) {
            g_etwAccessDenied.store(st == ERROR_ACCESS_DENIED);
            g_etwLastError.store(st);
            g_etwActive.store(false);
            m_sessionHandle = 0;
            return false;
        }

        st = EnableTraceEx2(m_sessionHandle, &kKernelNetworkProviderGuid,
                            EVENT_CONTROL_CODE_ENABLE_PROVIDER, TRACE_LEVEL_INFORMATION,
                            0x30, 0, 0, nullptr);
        if (st != ERROR_SUCCESS) {
            ControlTraceW(m_sessionHandle, kEtwSessionName, stopProps, EVENT_TRACE_CONTROL_STOP);
            m_sessionHandle = 0;
            g_etwAccessDenied.store(st == ERROR_ACCESS_DENIED);
            g_etwLastError.store(st);
            g_etwActive.store(false);
            return false;
        }

        EVENT_TRACE_LOGFILEW logfile{};
        logfile.LoggerName = (LPWSTR)kEtwSessionName;
        logfile.ProcessTraceMode = PROCESS_TRACE_MODE_REAL_TIME | PROCESS_TRACE_MODE_EVENT_RECORD;
        logfile.EventRecordCallback = &EtwSession::OnEventRecord;
        m_traceHandle = OpenTraceW(&logfile);
        if (m_traceHandle == INVALID_PROCESSTRACE_HANDLE) {
            DWORD err = GetLastError();
            if (!err) err = ERROR_GEN_FAILURE;
            ControlTraceW(m_sessionHandle, kEtwSessionName, stopProps, EVENT_TRACE_CONTROL_STOP);
            m_sessionHandle = 0;
            g_etwAccessDenied.store(err == ERROR_ACCESS_DENIED);
            g_etwLastError.store(err);
            g_etwActive.store(false);
            return false;
        }

        g_etwAccessDenied.store(false);
        g_etwLastError.store(0);
        g_etwActive.store(true);
        m_thread = std::thread([this]() {
            TRACEHANDLE th = m_traceHandle;
            if (th != INVALID_PROCESSTRACE_HANDLE) ProcessTrace(&th, 1, nullptr, nullptr);
        });
        return true;
    }

    void Stop() {
        g_etwActive.store(false);
        if (m_sessionHandle) {
            const size_t nameBytes = (wcslen(kEtwSessionName) + 1) * sizeof(WCHAR);
            const size_t propsSize = sizeof(EVENT_TRACE_PROPERTIES) + nameBytes;
            std::vector<BYTE> buf(propsSize, 0);
            auto* props = (EVENT_TRACE_PROPERTIES*)buf.data();
            props->Wnode.BufferSize = (ULONG)propsSize;
            props->LoggerNameOffset = sizeof(EVENT_TRACE_PROPERTIES);
            ControlTraceW(m_sessionHandle, kEtwSessionName, props, EVENT_TRACE_CONTROL_STOP);
            m_sessionHandle = 0;
        }
        if (m_traceHandle != INVALID_PROCESSTRACE_HANDLE) {
            CloseTrace(m_traceHandle);
            m_traceHandle = INVALID_PROCESSTRACE_HANDLE;
        }
        if (m_thread.joinable()) m_thread.join();
        std::lock_guard<std::mutex> lock(m_mx);
        m_pidBytes.clear();
        if (s_self == this) s_self = nullptr;
    }

    void Drain(std::unordered_map<DWORD, Flow>& out) {
        std::lock_guard<std::mutex> lock(m_mx);
        out.swap(m_pidBytes);
        m_pidBytes.clear();
    }

   private:
    static VOID WINAPI OnEventRecord(PEVENT_RECORD rec) {
        EtwSession* self = s_self;
        if (!self || !rec || !rec->UserData || rec->UserDataLength < 8) return;
        if (!IsEqualGUID(rec->EventHeader.ProviderId, kKernelNetworkProviderGuid)) return;

        USHORT eid = rec->EventHeader.EventDescriptor.Id;
        bool isSend = (eid == 10 || eid == 26 || eid == 42 || eid == 58);
        bool isRecv = (eid == 11 || eid == 27 || eid == 43 || eid == 59);
        if (!isSend && !isRecv) return;

        const BYTE* d = (const BYTE*)rec->UserData;
        if ((eid == 10 || eid == 11 || eid == 42 || eid == 43) && rec->UserDataLength >= 16) {
            uint32_t daddr = 0, saddr = 0;
            memcpy(&daddr, d + 8, 4);
            memcpy(&saddr, d + 12, 4);
            if ((daddr & 0xFF) == 127 && (saddr & 0xFF) == 127) return;
        } else if ((eid == 26 || eid == 27 || eid == 58 || eid == 59) && rec->UserDataLength >= 40) {
            static const BYTE kLoopback6[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
            if (memcmp(d + 8, kLoopback6, 16) == 0 && memcmp(d + 24, kLoopback6, 16) == 0) return;
        }

        uint32_t pid = 0, sz = 0;
        memcpy(&pid, d, 4);
        memcpy(&sz, d + 4, 4);
        if (sz == 0) return;

        std::lock_guard<std::mutex> lock(self->m_mx);
        Flow& f = self->m_pidBytes[pid];
        if (isRecv) f.down += sz;
        else f.up += sz;
    }

    static inline EtwSession* s_self = nullptr;
    TRACEHANDLE m_sessionHandle = 0;
    TRACEHANDLE m_traceHandle = INVALID_PROCESSTRACE_HANDLE;
    std::thread m_thread;
    std::mutex m_mx;
    std::unordered_map<DWORD, Flow> m_pidBytes;
};

static std::wstring QueryFileDescription(const std::wstring& exePath) {
    if (exePath.empty()) return L"";
    using GetVerSize_t = DWORD(WINAPI*)(LPCWSTR, LPDWORD);
    using GetVerInfo_t = BOOL(WINAPI*)(LPCWSTR, DWORD, DWORD, LPVOID);
    using VerQuery_t = BOOL(WINAPI*)(LPCVOID, LPCWSTR, LPVOID*, PUINT);
    static HMODULE hVer = LoadLibraryW(L"version.dll");
    static auto pSize = hVer ? (GetVerSize_t)GetProcAddress(hVer, "GetFileVersionInfoSizeW") : nullptr;
    static auto pInfo = hVer ? (GetVerInfo_t)GetProcAddress(hVer, "GetFileVersionInfoW") : nullptr;
    static auto pQuery = hVer ? (VerQuery_t)GetProcAddress(hVer, "VerQueryValueW") : nullptr;
    if (!pSize || !pInfo || !pQuery) return L"";

    DWORD dummy = 0;
    DWORD sz = pSize(exePath.c_str(), &dummy);
    if (sz == 0 || sz > 262144) return L"";
    std::vector<BYTE> data(sz);
    if (!pInfo(exePath.c_str(), 0, sz, data.data())) return L"";

    struct LangCp { WORD lang, cp; };
    LangCp* lp = nullptr;
    UINT lpLen = 0;
    wchar_t sub[96];
    if (pQuery(data.data(), L"\\VarFileInfo\\Translation", (LPVOID*)&lp, &lpLen) && lpLen >= sizeof(LangCp)) {
        swprintf(sub, 96, L"\\StringFileInfo\\%04x%04x\\FileDescription", lp[0].lang, lp[0].cp);
    } else {
        wcscpy(sub, L"\\StringFileInfo\\040904b0\\FileDescription");
    }
    LPWSTR desc = nullptr;
    UINT descLen = 0;
    if (pQuery(data.data(), sub, (LPVOID*)&desc, &descLen) && desc && descLen > 1) {
        return Trim(desc);
    }
    return L"";
}

struct ProcCacheEntry {
    std::wstring exePath;
    std::wstring exeName;
    std::wstring friendlyName;
};

struct ServiceMeta {
    std::wstring svcName;
    std::wstring displayName;
    int count = 0;
};

class AppResolver {
   public:
#ifdef TNM_TEST_HOOKS
    // Test harness only (tnm_test.cpp defines TNM_TEST_HOOKS before including the source):
    // lets the cache tests read timestamps and seed stale entries without widening the API.
    friend struct AppResolverTestAccess;
#endif
    // The socket tables, service list and process snapshot change slowly compared with the
    // update interval, so each source is re-read on its own cadence instead of every tick.
    // Staleness is bounded: live socket counts are at most kSockCacheMs old, service and
    // process metadata at most kMetaCacheMs. ETW byte deltas and PIDs that only appear in
    // pidBytes (a process that just started) are still resolved on every tick: a PID missing
    // from the cached snapshot is looked up directly by GetProcMeta.
    static constexpr ULONGLONG kSockCacheMs = 2000;
    static constexpr ULONGLONG kMetaCacheMs = 5000;

    std::vector<AppLiveSnap> ResolveTick(const std::unordered_map<DWORD, Flow>& pidBytes,
                                         uint64_t elapsedMs, bool paused) {
        const ULONGLONG now = GetTickCount64();
        if (m_socketsAt == 0 || now - m_socketsAt >= kSockCacheMs) {
            m_pidConns.clear();
            CollectSockets(m_pidConns);
            m_socketsAt = now;
        }
        if (m_svcAt == 0 || now - m_svcAt >= kMetaCacheMs) {
            m_pidSvc.clear();
            CollectServices(m_pidSvc);
            m_svcAt = now;
        }
        if (m_procsAt == 0 || now - m_procsAt >= kMetaCacheMs) {
            std::unordered_map<DWORD, std::wstring> fresh;
            CollectProcesses(fresh);
            // A PID whose image name changed was reused by a new process: drop its cached
            // path/friendly name so the new process is looked up again.
            for (auto& kv : fresh) {
                auto old = m_procNames.find(kv.first);
                if (old != m_procNames.end() && _wcsicmp(old->second.c_str(), kv.second.c_str()) != 0)
                    m_pidCache.erase(kv.first);
            }
            m_procNames.swap(fresh);
            m_procsAt = now;
        }
        const std::unordered_map<DWORD, int>& pidConns = m_pidConns;
        const std::unordered_map<DWORD, ServiceMeta>& pidSvc = m_pidSvc;
        const std::unordered_map<DWORD, std::wstring>& pidExeName = m_procNames;

        std::unordered_map<std::wstring, AppLiveSnap> grouped;

        // Gather all relevant PIDs (running + active sockets + ETW bytes)
        std::vector<DWORD> pids;
        pids.reserve(pidExeName.size() + pidBytes.size());
        for (const auto& kv : pidExeName) pids.push_back(kv.first);
        for (const auto& kv : pidBytes) {
            if (pidExeName.find(kv.first) == pidExeName.end()) pids.push_back(kv.first);
        }

        for (DWORD pid : pids) {
            int conns = 0;
            if (auto cit = pidConns.find(pid); cit != pidConns.end()) conns = cit->second;
            Flow bf{};
            if (auto bit = pidBytes.find(pid); bit != pidBytes.end()) bf = bit->second;
            if (conns == 0 && bf.Total() == 0) continue;

            std::wstring key, disp, sub, exePath;
            bool isSvc = false;

            if (pid == 0 || pid == 4) {
                key = L"svc:system";
                disp = L"System";
                sub = L"NT Kernel & System";
                isSvc = true;
            } else {
                std::wstring exeName;
                if (auto eit = pidExeName.find(pid); eit != pidExeName.end()) exeName = eit->second;
                ProcCacheEntry meta = GetProcMeta(pid, exeName);
                exePath = meta.exePath;

                auto sit = pidSvc.find(pid);
                if (sit != pidSvc.end()) {
                    isSvc = true;
                    key = L"svc:" + ToLower(sit->second.svcName);
                    disp = sit->second.displayName.empty() ? sit->second.svcName : sit->second.displayName;
                    if (sit->second.count > 1) {
                        wchar_t sb[160];
                        swprintf(sb, 160, L"Service Host \u00B7 %ls (+%d)", sit->second.svcName.c_str(), sit->second.count - 1);
                        sub = sb;
                    } else {
                        sub = L"Service \u00B7 " + sit->second.svcName;
                    }
                } else {
                    std::wstring base = meta.exeName.empty() ? (L"pid_" + std::to_wstring(pid)) : meta.exeName;
                    key = L"app:" + ToLower(base);
                    disp = meta.friendlyName.empty() ? base : meta.friendlyName;
                    sub = base;
                }
            }

            AppLiveSnap& g = grouped[key];
            if (g.key.empty()) {
                g.key = key;
                g.displayName = disp;
                g.subLabel = sub;
                g.exePath = exePath;
                g.isService = isSvc;
            } else if (g.exePath.empty() && !exePath.empty()) {
                g.exePath = exePath;
            }
            g.procCount++;
            g.activeConns += conns;
            if (!paused) {
                g.deltaDown += bf.down;
                g.deltaUp += bf.up;
            }
        }

        std::vector<AppLiveSnap> out;
        out.reserve(grouped.size());
        for (auto& kv : grouped) {
            AppLiveSnap& s = kv.second;
            if (!paused && elapsedMs >= 100) {
                s.downBps = (double)s.deltaDown * 1000.0 / (double)elapsedMs;
                s.upBps = (double)s.deltaUp * 1000.0 / (double)elapsedMs;
            }
            if (s.procCount > 1 && !s.isService && !s.subLabel.empty()) {
                wchar_t buf[160];
                swprintf(buf, 160, L"%ls \u00B7 %d procs", s.subLabel.c_str(), s.procCount);
                s.subLabel = buf;
            }
            out.push_back(std::move(s));
        }
        return out;
    }

   private:
    ProcCacheEntry GetProcMeta(DWORD pid, const std::wstring& fallbackExe) {
        auto it = m_pidCache.find(pid);
        if (it != m_pidCache.end() && (fallbackExe.empty() || _wcsicmp(it->second.exeName.c_str(), fallbackExe.c_str()) == 0)) {
            return it->second;
        }
        ProcCacheEntry e;
        e.exeName = fallbackExe;
        if (HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
            WCHAR path[MAX_PATH * 2] = {};
            DWORD len = ARRAYSIZE(path);
            if (QueryFullProcessImageNameW(h, 0, path, &len) && len > 0) {
                e.exePath = path;
                if (e.exeName.empty()) {
                    const wchar_t* sl = wcsrchr(path, L'\\');
                    e.exeName = sl ? sl + 1 : path;
                }
            }
            CloseHandle(h);
        }
        std::wstring pathLower = ToLower(e.exePath);
        if (!pathLower.empty()) {
            auto dit = m_descCache.find(pathLower);
            if (dit != m_descCache.end()) {
                e.friendlyName = dit->second;
            } else {
                std::wstring d = QueryFileDescription(e.exePath);
                if (d.empty() && !e.exeName.empty()) {
                    d = e.exeName;
                    size_t dot = d.rfind(L'.');
                    if (dot != std::wstring::npos) d.resize(dot);
                    if (!d.empty()) d[0] = (wchar_t)towupper(d[0]);
                }
                m_descCache[pathLower] = d;
                e.friendlyName = d;
            }
        } else if (!e.exeName.empty()) {
            e.friendlyName = e.exeName;
            size_t dot = e.friendlyName.rfind(L'.');
            if (dot != std::wstring::npos) e.friendlyName.resize(dot);
        }
        if (m_pidCache.size() > 1024) m_pidCache.clear();
        m_pidCache[pid] = e;
        return e;
    }

    static void CollectServices(std::unordered_map<DWORD, ServiceMeta>& out) {
        SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ENUMERATE_SERVICE);
        if (!scm) return;
        DWORD needed = 0, count = 0, resume = 0;
        EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE,
                              nullptr, 0, &needed, &count, &resume, nullptr);
        if (needed > 0 && needed < 4 * 1024 * 1024) {
            std::vector<BYTE> buf(needed);
            resume = 0;
            if (EnumServicesStatusExW(scm, SC_ENUM_PROCESS_INFO, SERVICE_WIN32, SERVICE_ACTIVE,
                                      buf.data(), needed, &needed, &count, &resume, nullptr)) {
                auto* rows = (const ENUM_SERVICE_STATUS_PROCESSW*)buf.data();
                for (DWORD i = 0; i < count; i++) {
                    DWORD pid = rows[i].ServiceStatusProcess.dwProcessId;
                    if (pid == 0) continue;
                    ServiceMeta& m = out[pid];
                    if (m.count == 0) {
                        m.svcName = rows[i].lpServiceName ? rows[i].lpServiceName : L"";
                        m.displayName = rows[i].lpDisplayName ? rows[i].lpDisplayName : m.svcName;
                    }
                    m.count++;
                }
            }
        }
        CloseServiceHandle(scm);
    }

    static void CollectProcesses(std::unordered_map<DWORD, std::wstring>& out) {
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap != INVALID_HANDLE_VALUE) {
            PROCESSENTRY32W pe{};
            pe.dwSize = sizeof(pe);
            if (Process32FirstW(snap, &pe)) {
                do {
                    out[pe.th32ProcessID] = pe.szExeFile;
                } while (Process32NextW(snap, &pe));
            }
            CloseHandle(snap);
        }
    }

    static void CollectSockets(std::unordered_map<DWORD, int>& out) {
        for (ULONG af : {AF_INET, AF_INET6}) {
            DWORD sz = 0;
            if (GetExtendedTcpTable(nullptr, &sz, FALSE, af, TCP_TABLE_OWNER_PID_ALL, 0) == ERROR_INSUFFICIENT_BUFFER && sz > 0) {
                std::vector<BYTE> buf(sz);
                if (GetExtendedTcpTable(buf.data(), &sz, FALSE, af, TCP_TABLE_OWNER_PID_ALL, 0) == NO_ERROR) {
                    if (af == AF_INET) {
                        auto* t = (const MIB_TCPTABLE_OWNER_PID*)buf.data();
                        for (DWORD i = 0; i < t->dwNumEntries; i++) {
                            if (t->table[i].dwState != MIB_TCP_STATE_LISTEN) out[t->table[i].dwOwningPid]++;
                        }
                    } else {
                        auto* t = (const MIB_TCP6TABLE_OWNER_PID*)buf.data();
                        for (DWORD i = 0; i < t->dwNumEntries; i++) {
                            if (t->table[i].dwState != MIB_TCP_STATE_LISTEN) out[t->table[i].dwOwningPid]++;
                        }
                    }
                }
            }
            sz = 0;
            if (GetExtendedUdpTable(nullptr, &sz, FALSE, af, UDP_TABLE_OWNER_PID, 0) == ERROR_INSUFFICIENT_BUFFER && sz > 0) {
                std::vector<BYTE> buf(sz);
                if (GetExtendedUdpTable(buf.data(), &sz, FALSE, af, UDP_TABLE_OWNER_PID, 0) == NO_ERROR) {
                    if (af == AF_INET) {
                        auto* t = (const MIB_UDPTABLE_OWNER_PID*)buf.data();
                        for (DWORD i = 0; i < t->dwNumEntries; i++) out[t->table[i].dwOwningPid]++;
                    } else {
                        auto* t = (const MIB_UDP6TABLE_OWNER_PID*)buf.data();
                        for (DWORD i = 0; i < t->dwNumEntries; i++) out[t->table[i].dwOwningPid]++;
                    }
                }
            }
        }
    }

    std::unordered_map<DWORD, ProcCacheEntry> m_pidCache;
    std::unordered_map<std::wstring, std::wstring> m_descCache;
    // Per-source caches with their own refresh timestamps (0 = never read yet).
    std::unordered_map<DWORD, int> m_pidConns;
    std::unordered_map<DWORD, ServiceMeta> m_pidSvc;
    std::unordered_map<DWORD, std::wstring> m_procNames;
    ULONGLONG m_socketsAt = 0, m_svcAt = 0, m_procsAt = 0;
};

struct SourceState {
    NET_LUID luid{};
    uint64_t prevIn = 0, prevOut = 0;
    int quiet = 0;
};

// Lightweight self resource sampling (working set + process CPU) for the tooltip readout.
static void SampleModResources() {
    using GetProcessMemoryInfo_t = BOOL (WINAPI*)(HANDLE, PROCESS_MEMORY_COUNTERS*, DWORD);
    static GetProcessMemoryInfo_t fn = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
        if (HMODULE k32 = GetModuleHandleW(L"kernel32.dll")) fn = (GetProcessMemoryInfo_t)GetProcAddress(k32, "K32GetProcessMemoryInfo");
        if (!fn) {
            if (HMODULE ps = LoadLibraryW(L"psapi.dll")) fn = (GetProcessMemoryInfo_t)GetProcAddress(ps, "GetProcessMemoryInfo");
        }
    }
    PROCESS_MEMORY_COUNTERS pmc{};
    if (fn && fn(GetCurrentProcess(), &pmc, sizeof(pmc)))
        g_modMemMB.store((float)((double)pmc.WorkingSetSize / (1024.0 * 1024.0)));

    static ULONGLONG lastWall = 0, lastCpu = 0;
    FILETIME ct{}, et{}, kt{}, ut{};
    if (!GetProcessTimes(GetCurrentProcess(), &ct, &et, &kt, &ut)) return;
    ULONGLONG cpu = (((ULONGLONG)kt.dwHighDateTime << 32) | kt.dwLowDateTime) +
                    (((ULONGLONG)ut.dwHighDateTime << 32) | ut.dwLowDateTime);
    ULONGLONG wall = GetTickCount64();
    if (lastWall && wall > lastWall && cpu >= lastCpu) {
        double pct = 100.0 * (double)(cpu - lastCpu) / ((double)(wall - lastWall) * 10000.0);
        g_modCpuPct.store((float)ClampFloat(pct, 0.0, 100.0));
    }
    lastWall = wall; lastCpu = cpu;
}

