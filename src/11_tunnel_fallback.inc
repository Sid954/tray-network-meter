// ---------------------------------------------------------------------------
// Tunnel fallback (PdaNet USB tethering)
// ---------------------------------------------------------------------------
static const wchar_t* kTunnelProcessName = L"PdaNetPC.exe";
static const double kTunnelCarryFloor = -65536.0;
static const double kTunnelMinReportedBps = 512.0;
static const int kTunnelFloorWindow = 30;
static const double kTunnelFloorMin = 60.0;
static const double kTunnelFloorMax = 150.0;
static const double kTunnelFloorInitial = 90.0;

static bool LooksLikePdaNet(const std::wstring& alias, const std::wstring& description) {
    return ToLower(alias).find(L"pdanet") != std::wstring::npos ||
           ToLower(description).find(L"pdanet") != std::wstring::npos;
}

struct TunnelMeter {
    HANDLE proc = nullptr;
    DWORD pid = 0;
    bool havePrev = false;
    uint64_t prevOther = 0, prevOps = 0;
    double carry = 0.0;
    std::array<double, kTunnelFloorWindow> bpoRing{};
    int bpoCount = 0, bpoNext = 0;

    ~TunnelMeter() { Close(); }
    void Close() {
        if (proc) CloseHandle(proc);
        proc = nullptr; pid = 0;
        ResetBaseline();
    }
    void ResetBaseline() {
        havePrev = false; prevOther = 0; prevOps = 0; carry = 0.0; bpoCount = 0; bpoNext = 0;
    }
    double FloorBytesPerOp() const {
        if (bpoCount <= 0) return kTunnelFloorInitial;
        double floor = bpoRing[0];
        for (int i = 1; i < bpoCount; i++) if (bpoRing[i] < floor) floor = bpoRing[i];
        return std::max(kTunnelFloorMin, std::min(kTunnelFloorMax, floor));
    }
    bool EnsureOpen() {
        if (proc) {
            IO_COUNTERS probe{};
            if (GetProcessIoCounters(proc, &probe)) return true;
            Close();
        }
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        if (snap == INVALID_HANDLE_VALUE) return false;
        PROCESSENTRY32W pe{}; pe.dwSize = sizeof(pe);
        DWORD found = 0;
        if (Process32FirstW(snap, &pe)) {
            do {
                if (_wcsicmp(pe.szExeFile, kTunnelProcessName) == 0) { found = pe.th32ProcessID; break; }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
        if (!found) return false;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, found);
        if (!h) return false;
        proc = h; pid = found; havePrev = false; carry = 0.0;
        return true;
    }
    uint64_t Sample(bool* reachable) {
        *reachable = false;
        if (!EnsureOpen()) return 0;
        IO_COUNTERS io{};
        if (!GetProcessIoCounters(proc, &io)) { Close(); return 0; }
        *reachable = true;
        uint64_t other = (uint64_t)io.OtherTransferCount, ops = (uint64_t)io.OtherOperationCount;
        if (!havePrev) { havePrev = true; prevOther = other; prevOps = ops; return 0; }
        uint64_t dOther = other >= prevOther ? other - prevOther : 0;
        uint64_t dOps = ops >= prevOps ? ops - prevOps : 0;
        prevOther = other; prevOps = ops;
        if (dOther == 0 && dOps == 0) return 0;
        if (dOps >= 20) {
            bpoRing[bpoNext] = (double)dOther / (double)dOps;
            bpoNext = (bpoNext + 1) % kTunnelFloorWindow;
            if (bpoCount < kTunnelFloorWindow) bpoCount++;
        }
        double payload = ((double)dOther - FloorBytesPerOp() * (double)dOps) / 2.0;
        carry += payload;
        if (carry < kTunnelCarryFloor) carry = kTunnelCarryFloor;
        if (carry <= 0.0) return 0;
        uint64_t bytes = (uint64_t)carry;
        carry -= (double)bytes;
        return bytes;
    }
};

