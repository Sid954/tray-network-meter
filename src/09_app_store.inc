// ===========================================================================
// Per-App & Per-Service Usage Store (app_history.dat)
// ===========================================================================
enum class AppFilter { All = 0, AppsOnly = 1, ServicesOnly = 2 };
enum class AppTimeframe { Live = 0, ThisHour = 1, Today = 2, Days30 = 3 };
enum class AppSort { Speed = 0, Total = 1, Download = 2, Upload = 3, Name = 4 };

struct AppRowView {
    std::wstring key;
    std::wstring displayName;
    std::wstring subLabel;
    std::wstring exePath;
    bool isService = false;
    bool running = false;
    int procCount = 0;
    int activeConns = 0;
    double liveDownBps = 0.0;
    double liveUpBps = 0.0;
    Flow periodFlow;
};

struct AppLiveSnap {
    std::wstring key;
    std::wstring displayName;
    std::wstring subLabel;
    std::wstring exePath;
    bool isService = false;
    int procCount = 0;
    int activeConns = 0;
    double downBps = 0.0;
    double upBps = 0.0;
    uint64_t deltaDown = 0;
    uint64_t deltaUp = 0;
};

// One app's bytes inside a single hour or minute bucket, for the Today graph hover card.
struct AppUseAmount {
    std::wstring name;
    bool isService = false;
    double down = 0.0;
    double up = 0.0;
};

class AppUsageStore {
   public:
    void Init() {
        WCHAR dir[MAX_PATH] = {};
        if (Wh_GetModStoragePath(dir, ARRAYSIZE(dir)) > 0 && dir[0]) {
            std::wstring d = dir;
            if (!d.empty() && d.back() != L'\\' && d.back() != L'/') d += L'\\';
            m_path = d + L"app_history.dat";
            CreateDirectoryW(d.c_str(), nullptr);
            LoadLocked();
        }
    }

    // Re-reads app_history.dat from disk (used after an explicit import or backup restore).
    void ReloadFromDisk() {
        std::lock_guard<std::mutex> lock(m_mx);
        m_apps.clear();
        m_dirty = false;
        if (!m_path.empty()) LoadLocked();
    }

    std::wstring FilePath() const {
        std::lock_guard<std::mutex> lock(m_mx);
        return m_path;
    }
    bool HasBackup() const {
        std::lock_guard<std::mutex> lock(m_mx);
        return !m_path.empty() && GetFileAttributesW((m_path + L".bak").c_str()) != INVALID_FILE_ATTRIBUTES;
    }
    bool BackupNow() {
        std::lock_guard<std::mutex> lock(m_mx);
        if (m_path.empty()) return false;
        SaveLocked();
        if (GetFileAttributesW(m_path.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
        return CopyFileW(m_path.c_str(), (m_path + L".bak").c_str(), FALSE) != 0;
    }
    bool RestoreBackup() {
        std::lock_guard<std::mutex> lock(m_mx);
        if (m_path.empty()) return false;
        if (!RestoreDataFileFromBackup(m_path)) return false;
        m_apps.clear();
        m_dirty = false;
        LoadLocked();
        return true;
    }

    void UpdateTick(const std::vector<AppLiveSnap>& snaps, int32_t day, int hourOfDay, bool recordHistory) {
        std::lock_guard<std::mutex> lock(m_mx);
        int64_t hourKey = (int64_t)day * 24 + hourOfDay;

        for (auto& kv : m_apps) {
            kv.second.running = false;
            kv.second.procCount = 0;
            kv.second.activeConns = 0;
            kv.second.liveDownBps = 0.0;
            kv.second.liveUpBps = 0.0;
        }

        for (const AppLiveSnap& s : snaps) {
            AppEntry& e = m_apps[s.key];
            if (e.key.empty()) e.key = s.key;
            if (!s.displayName.empty()) e.displayName = s.displayName;
            if (!s.subLabel.empty()) e.subLabel = s.subLabel;
            if (!s.exePath.empty()) e.exePath = s.exePath;
            e.isService = s.isService;
            e.running = true;
            e.procCount = s.procCount;
            e.activeConns = s.activeConns;
            e.liveDownBps = s.downBps;
            e.liveUpBps = s.upBps;

            if (recordHistory && (s.deltaDown > 0 || s.deltaUp > 0)) {
                Flow& hf = e.hours[hourKey];
                hf.down += s.deltaDown;
                hf.up += s.deltaUp;
                Flow& df = e.days[day];
                df.down += s.deltaDown;
                df.up += s.deltaUp;
                m_dirty = true;
            }
        }

        // Prune old hourly buckets (>35 days) & old day buckets (>400 days)
        int64_t minHour = (int64_t)(day - 35) * 24;
        int32_t minDay = day - 400;
        for (auto& kv : m_apps) {
            for (auto it = kv.second.hours.begin(); it != kv.second.hours.end();) {
                if (it->first < minHour) it = kv.second.hours.erase(it);
                else ++it;
            }
            for (auto it = kv.second.days.begin(); it != kv.second.days.end();) {
                if (it->first < minDay) it = kv.second.days.erase(it);
                else ++it;
            }
        }
    }

    std::vector<AppRowView> Query(AppFilter filter, AppTimeframe tf, AppSort sort,
                                    int32_t today, int hourNow, int32_t specificDay = 0, int monthKey = 0,
                                    bool ascending = false) const {
        std::lock_guard<std::mutex> lock(m_mx);
        std::vector<AppRowView> out;
        int64_t hourKeyNow = (int64_t)today * 24 + hourNow;

        for (const auto& kv : m_apps) {
            const AppEntry& e = kv.second;
            if (filter == AppFilter::AppsOnly && e.isService) continue;
            if (filter == AppFilter::ServicesOnly && !e.isService) continue;

            Flow f{};
            if (specificDay > 0) {
                auto it = e.days.find(specificDay);
                if (it != e.days.end()) f = it->second;
                if (f.Total() == 0) continue;
            } else if (monthKey > 0) {
                int y = monthKey / 12, m = monthKey % 12 + 1;
                int32_t first = DayFromYearMonth(y, m);
                int days = DaysInMonth(y, m);
                for (int d = 0; d < days; d++) {
                    auto it = e.days.find(first + d);
                    if (it != e.days.end()) {
                        f.down += it->second.down;
                        f.up += it->second.up;
                    }
                }
                if (f.Total() == 0) continue;
            } else {
                switch (tf) {
                    case AppTimeframe::Live: {
                        auto it = e.days.find(today);
                        if (it != e.days.end()) f = it->second;
                        if (!e.running && e.liveDownBps <= 0 && e.liveUpBps <= 0 && e.activeConns == 0) continue;
                        break;
                    }
                    case AppTimeframe::ThisHour: {
                        auto it = e.hours.find(hourKeyNow);
                        if (it != e.hours.end()) f = it->second;
                        if (f.Total() == 0 && e.liveDownBps <= 0 && e.liveUpBps <= 0) continue;
                        break;
                    }
                    case AppTimeframe::Today: {
                        auto it = e.days.find(today);
                        if (it != e.days.end()) f = it->second;
                        if (f.Total() == 0) continue;
                        break;
                    }
                    case AppTimeframe::Days30: {
                        for (const auto& dv : e.days) {
                            if (dv.first >= today - 29 && dv.first <= today) {
                                f.down += dv.second.down;
                                f.up += dv.second.up;
                            }
                        }
                        if (f.Total() == 0) continue;
                        break;
                    }
                }
            }

            AppRowView r;
            r.key = e.key;
            r.displayName = e.displayName.empty() ? e.key : e.displayName;
            r.subLabel = e.subLabel;
            r.exePath = e.exePath;
            r.isService = e.isService;
            r.running = e.running;
            r.procCount = e.procCount;
            r.activeConns = e.activeConns;
            r.liveDownBps = e.liveDownBps;
            r.liveUpBps = e.liveUpBps;
            r.periodFlow = f;
            out.push_back(std::move(r));
        }

        // `liveRates`: the row columns show per-second rates, so Download/Upload sort on
        // the live rate. The total column always sorts on the period byte count ("today"
        // in Live mode). Returns >0 when a ranks before b in descending order.
        const bool liveRates = tf == AppTimeframe::Live && specificDay == 0 && monthKey == 0;
        auto metricCmp = [&](const AppRowView& a, const AppRowView& b) -> int {
            if (sort == AppSort::Speed && liveRates) {
                double sa = a.liveDownBps + a.liveUpBps, sb = b.liveDownBps + b.liveUpBps;
                if (fabs(sa - sb) > 1.0) return sa > sb ? 1 : -1;
                if (a.activeConns != b.activeConns) return a.activeConns > b.activeConns ? 1 : -1;
                if (a.periodFlow.Total() != b.periodFlow.Total()) return a.periodFlow.Total() > b.periodFlow.Total() ? 1 : -1;
                return 0;
            }
            if (sort == AppSort::Download) {
                if (liveRates) {
                    if (fabs(a.liveDownBps - b.liveDownBps) > 0.5) return a.liveDownBps > b.liveDownBps ? 1 : -1;
                }
                if (a.periodFlow.down != b.periodFlow.down) return a.periodFlow.down > b.periodFlow.down ? 1 : -1;
                if (liveRates && fabs(a.liveDownBps - b.liveDownBps) > 0.5) return a.liveDownBps > b.liveDownBps ? 1 : -1;
                return 0;
            }
            if (sort == AppSort::Upload) {
                if (liveRates) {
                    if (fabs(a.liveUpBps - b.liveUpBps) > 0.5) return a.liveUpBps > b.liveUpBps ? 1 : -1;
                }
                if (a.periodFlow.up != b.periodFlow.up) return a.periodFlow.up > b.periodFlow.up ? 1 : -1;
                if (liveRates && fabs(a.liveUpBps - b.liveUpBps) > 0.5) return a.liveUpBps > b.liveUpBps ? 1 : -1;
                return 0;
            }
            // Total / Today ("usage") and the non-live fallback.
            if (a.periodFlow.Total() != b.periodFlow.Total()) return a.periodFlow.Total() > b.periodFlow.Total() ? 1 : -1;
            double sa = a.liveDownBps + a.liveUpBps, sb = b.liveDownBps + b.liveUpBps;
            if (fabs(sa - sb) > 1.0) return sa > sb ? 1 : -1;
            return 0;
        };
        std::sort(out.begin(), out.end(), [&](const AppRowView& a, const AppRowView& b) {
            if (sort == AppSort::Name) {
                int nc = _wcsicmp(a.displayName.c_str(), b.displayName.c_str());
                if (nc != 0) return ascending ? nc < 0 : nc > 0;
                return a.key < b.key;
            }
            int c = metricCmp(a, b);
            if (c != 0) return ascending ? c < 0 : c > 0;
            int nc = _wcsicmp(a.displayName.c_str(), b.displayName.c_str());
            if (nc != 0) return nc < 0;
            return a.key < b.key;
        });
        return out;
    }

    // Top apps of one recorded hour (day + 0..23), ranked by bytes moved, for the 24 h graph hover.
    std::vector<AppUseAmount> TopAppsForHour(int32_t day, int hourOfDay, int maxCount) const {
        std::vector<AppUseAmount> out;
        if (hourOfDay < 0 || hourOfDay > 23 || maxCount <= 0) return out;
        std::lock_guard<std::mutex> lock(m_mx);
        const int64_t hourKey = (int64_t)day * 24 + hourOfDay;
        for (const auto& kv : m_apps) {
            const AppEntry& e = kv.second;
            auto it = e.hours.find(hourKey);
            if (it == e.hours.end() || it->second.Total() == 0) continue;
            AppUseAmount a;
            a.name = e.displayName.empty() ? e.key : e.displayName;
            a.isService = e.isService;
            a.down = (double)it->second.down;
            a.up = (double)it->second.up;
            out.push_back(std::move(a));
        }
        std::sort(out.begin(), out.end(), [](const AppUseAmount& a, const AppUseAmount& b) {
            const double ta = a.down + a.up, tb = b.down + b.up;
            if (ta != tb) return ta > tb;
            return a.name < b.name;
        });
        if ((int)out.size() > maxCount) out.resize((size_t)maxCount);
        return out;
    }

    // Daily totals for one app over the last `count` days, oldest first, ending at `endDay`.
    std::vector<Flow> GetAppRecentDays(const std::wstring& key, int32_t endDay, int count) const {
        if (count <= 0) return {};
        std::lock_guard<std::mutex> lock(m_mx);
        std::vector<Flow> out((size_t)count);
        auto it = m_apps.find(key);
        if (it == m_apps.end()) return out;
        const int32_t first = endDay - (count - 1);
        for (int i = 0; i < count; i++) {
            auto hit = it->second.days.find(first + i);
            if (hit != it->second.days.end()) out[(size_t)i] = hit->second;
        }
        return out;
    }

    bool GetAppInfo(const std::wstring& key, AppRowView* out, int32_t today) const {
        std::lock_guard<std::mutex> lock(m_mx);
        auto it = m_apps.find(key);
        if (it == m_apps.end()) return false;
        const AppEntry& e = it->second;
        out->key = e.key;
        out->displayName = e.displayName.empty() ? e.key : e.displayName;
        out->subLabel = e.subLabel;
        out->exePath = e.exePath;
        out->isService = e.isService;
        out->running = e.running;
        out->procCount = e.procCount;
        out->activeConns = e.activeConns;
        out->liveDownBps = e.liveDownBps;
        out->liveUpBps = e.liveUpBps;
        auto dit = e.days.find(today);
        out->periodFlow = dit != e.days.end() ? dit->second : Flow{};
        return true;
    }

    void ResetDay(int32_t day) {
        std::lock_guard<std::mutex> lock(m_mx);
        int64_t hBase = (int64_t)day * 24;
        for (auto& kv : m_apps) {
            kv.second.days.erase(day);
            for (int h = 0; h < 24; h++) kv.second.hours.erase(hBase + h);
        }
        m_dirty = true;
    }

    void ResetAll() {
        std::lock_guard<std::mutex> lock(m_mx);
        for (auto& kv : m_apps) {
            kv.second.hours.clear();
            kv.second.days.clear();
        }
        m_dirty = true;
    }

    void Checkpoint(bool force) {
        if (!force && !m_dirty) return;
        std::lock_guard<std::mutex> lock(m_mx);
        if (!m_dirty && !force) return;
        if (m_path.empty()) { m_dirty = false; return; }
        if (SaveLocked()) m_dirty = false;
    }

   private:
    struct AppEntry {
        std::wstring key, displayName, subLabel, exePath;
        bool isService = false;
        bool running = false;
        int procCount = 0;
        int activeConns = 0;
        double liveDownBps = 0.0;
        double liveUpBps = 0.0;
        std::map<int64_t, Flow> hours;
        std::map<int32_t, Flow> days;
    };

    static void WriteStr(std::vector<BYTE>& buf, const std::wstring& s) {
        uint32_t len = (uint32_t)s.size();
        size_t pos = buf.size();
        buf.resize(pos + sizeof(len) + len * sizeof(wchar_t));
        memcpy(buf.data() + pos, &len, sizeof(len));
        if (len) memcpy(buf.data() + pos + sizeof(len), s.data(), len * sizeof(wchar_t));
    }

    template <typename T>
    static void WriteVal(std::vector<BYTE>& buf, const T& v) {
        size_t pos = buf.size();
        buf.resize(pos + sizeof(T));
        memcpy(buf.data() + pos, &v, sizeof(T));
    }

    static bool ReadStr(const BYTE*& p, const BYTE* end, std::wstring& s) {
        if (p + sizeof(uint32_t) > end) return false;
        uint32_t len = 0;
        memcpy(&len, p, sizeof(len));
        p += sizeof(len);
        if (len > 4096 || p + (size_t)len * sizeof(wchar_t) > end) return false;
        s.assign((const wchar_t*)p, len);
        p += (size_t)len * sizeof(wchar_t);
        return true;
    }

    template <typename T>
    static bool ReadVal(const BYTE*& p, const BYTE* end, T& v) {
        if (p + sizeof(T) > end) return false;
        memcpy(&v, p, sizeof(T));
        p += sizeof(T);
        return true;
    }

    bool SaveLocked() {
        std::vector<BYTE> buf;
        buf.reserve(32768);
        const char magic[4] = {'T', 'N', 'A', '1'};
        buf.insert(buf.end(), magic, magic + 4);
        uint32_t count = 0;
        for (const auto& kv : m_apps) {
            if (!kv.second.hours.empty() || !kv.second.days.empty()) count++;
        }
        WriteVal(buf, count);
        for (const auto& kv : m_apps) {
            const AppEntry& e = kv.second;
            if (e.hours.empty() && e.days.empty()) continue;
            WriteStr(buf, e.key);
            WriteStr(buf, e.displayName);
            WriteStr(buf, e.subLabel);
            WriteStr(buf, e.exePath);
            uint8_t svc = e.isService ? 1 : 0;
            WriteVal(buf, svc);
            uint32_t hc = (uint32_t)e.hours.size();
            WriteVal(buf, hc);
            for (const auto& h : e.hours) {
                WriteVal(buf, h.first);
                WriteVal(buf, h.second.down);
                WriteVal(buf, h.second.up);
            }
            uint32_t dc = (uint32_t)e.days.size();
            WriteVal(buf, dc);
            for (const auto& d : e.days) {
                WriteVal(buf, d.first);
                WriteVal(buf, d.second.down);
                WriteVal(buf, d.second.up);
            }
        }
        std::wstring tmp = m_path + L".tmp";
        HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        BOOL ok = WriteFile(h, buf.data(), (DWORD)buf.size(), &written, nullptr);
        CloseHandle(h);
        if (!ok || written != buf.size()) { DeleteFileW(tmp.c_str()); return false; }
        BackupDataFileBeforeSave(m_path);
        if (!MoveFileExW(tmp.c_str(), m_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(tmp.c_str());
            return false;
        }
        return true;
    }

    bool LoadFromFileLocked(const std::wstring& path) {
        m_apps.clear();
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        LARGE_INTEGER sz{};
        if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 8 || sz.QuadPart > 64LL * 1024 * 1024) {
            CloseHandle(h);
            return false;
        }
        std::vector<BYTE> raw((size_t)sz.QuadPart);
        DWORD got = 0;
        BOOL ok = ReadFile(h, raw.data(), (DWORD)raw.size(), &got, nullptr);
        CloseHandle(h);
        if (!ok || got != raw.size() || memcmp(raw.data(), "TNA1", 4) != 0) return false;

        const BYTE* p = raw.data() + 4;
        const BYTE* end = raw.data() + raw.size();
        uint32_t count = 0;
        if (!ReadVal(p, end, count)) { m_apps.clear(); return false; }
        for (uint32_t i = 0; i < count; i++) {
            AppEntry e;
            uint8_t svc = 0;
            uint32_t hc = 0, dc = 0;
            if (!ReadStr(p, end, e.key) || !ReadStr(p, end, e.displayName) ||
                !ReadStr(p, end, e.subLabel) || !ReadStr(p, end, e.exePath) ||
                !ReadVal(p, end, svc) || !ReadVal(p, end, hc)) { m_apps.clear(); return false; }
            e.isService = svc != 0;
            for (uint32_t k = 0; k < hc; k++) {
                int64_t hk = 0; Flow f{};
                if (!ReadVal(p, end, hk) || !ReadVal(p, end, f.down) || !ReadVal(p, end, f.up)) { m_apps.clear(); return false; }
                e.hours[hk] = f;
            }
            if (!ReadVal(p, end, dc)) { m_apps.clear(); return false; }
            for (uint32_t k = 0; k < dc; k++) {
                int32_t dk = 0; Flow f{};
                if (!ReadVal(p, end, dk) || !ReadVal(p, end, f.down) || !ReadVal(p, end, f.up)) { m_apps.clear(); return false; }
                e.days[dk] = f;
            }
            m_apps[e.key] = std::move(e);
        }
        return true;
    }

    void LoadLocked() {
        if (LoadFromFileLocked(m_path)) return;
        if (GetFileAttributesW((m_path + L".bak").c_str()) == INVALID_FILE_ATTRIBUTES) { m_apps.clear(); return; }
        if (LoadFromFileLocked(m_path + L".bak")) {
            RestoreDataFileFromBackup(m_path);
            Wh_Log(L"app_history.dat was damaged or missing; restored from app_history.dat.bak");
            DiagLog(L"app_history.dat was damaged or missing; restored from app_history.dat.bak");
        } else {
            m_apps.clear();
        }
    }

    mutable std::mutex m_mx;
    std::unordered_map<std::wstring, AppEntry> m_apps;
    std::wstring m_path;
    bool m_dirty = false;
};

static AppUsageStore g_appStore;

