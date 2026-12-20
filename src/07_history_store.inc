// ===========================================================================
// System History Store (history.dat)
// ===========================================================================
struct Flow {
    uint64_t down = 0;
    uint64_t up = 0;
    uint64_t Total() const { return down + up; }
};

struct RingEntry {
    int64_t key = INT64_MIN;
    uint64_t down = 0;
    uint64_t up = 0;
};

static const int kMinuteSlots = 60;
static const int kFiveMinSlots = 30 * 288;
static const int kHourSlots = 400 * 24;
static const int kDaySlots = 3660;

struct HistoryFileHeader {
    char magic[4];
    uint32_t version;
    uint32_t minuteSlots;
    uint32_t fiveSlots;
    uint32_t hourSlots;
    uint32_t daySlots;
    uint32_t reserved;
};

static int RingSlot(int64_t key, int size) {
    int64_t r = key % size;
    if (r < 0) r += size;
    return (int)r;
}

// v1.3.0: rolling backup of a data file (<file>.bak). The previous good file is copied aside at
// most once an hour before a save replaces it; a damaged main file is restored from it on load.
static bool DataFileBackupIsStale(const std::wstring& path, DWORD maxAgeSecs) {
    WIN32_FILE_ATTRIBUTE_DATA bak{};
    if (!GetFileAttributesExW((path + L".bak").c_str(), GetFileExInfoStandard, &bak)) return true;
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER a{}, b{};
    a.LowPart = ft.dwLowDateTime; a.HighPart = ft.dwHighDateTime;
    b.LowPart = bak.ftLastWriteTime.dwLowDateTime; b.HighPart = bak.ftLastWriteTime.dwHighDateTime;
    if (a.QuadPart < b.QuadPart) return true;
    return (a.QuadPart - b.QuadPart) / 10000000ULL >= maxAgeSecs;
}

static void BackupDataFileBeforeSave(const std::wstring& path) {
    if (path.empty()) return;
    if (!DataFileBackupIsStale(path, 3600)) return;
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    CopyFileW(path.c_str(), (path + L".bak").c_str(), FALSE);
}

static bool RestoreDataFileFromBackup(const std::wstring& path) {
    if (path.empty()) return false;
    const std::wstring bak = path + L".bak";
    if (GetFileAttributesW(bak.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    const std::wstring tmp = path + L".restore.tmp";
    if (!CopyFileW(bak.c_str(), tmp.c_str(), FALSE)) return false;
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

// Copies a data file into a backup folder (creating it) and returns false when there is nothing
// to copy or the write fails.
static bool CopyDataFileToFolder(const std::wstring& src, const std::wstring& folder) {
    if (GetFileAttributesW(src.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    const size_t slash = src.find_last_of(L"\\/");
    const std::wstring name = slash == std::wstring::npos ? src : src.substr(slash + 1);
    return CopyFileW(src.c_str(), (folder + L"\\" + name).c_str(), FALSE) != 0;
}

class HistoryStore {
   public:
    void Init() {
        WCHAR dir[MAX_PATH] = {};
        if (Wh_GetModStoragePath(dir, ARRAYSIZE(dir)) > 0 && dir[0]) {
            std::wstring d = dir;
            if (!d.empty() && d.back() != L'\\' && d.back() != L'/') d += L'\\';
            m_path = d + L"history.dat";
            CreateDirectoryW(d.c_str(), nullptr);
            LoadLocked();
        }
    }

    // Re-reads history.dat from disk (used after an explicit import or backup restore).
    void ReloadFromDisk() {
        std::lock_guard<std::mutex> lock(m_mx);
        m_minute = {}; m_five = {}; m_hour = {}; m_hourPeak = {}; m_day = {};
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
    // Writes the live store to disk first so the backup is never older than the data, then copies
    // the current history.dat over history.dat.bak. Returns true when the backup exists after.
    bool BackupNow() {
        std::lock_guard<std::mutex> lock(m_mx);
        if (m_path.empty()) return false;
        SaveLocked();
        if (GetFileAttributesW(m_path.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
        return CopyFileW(m_path.c_str(), (m_path + L".bak").c_str(), FALSE) != 0;
    }
    // Replaces history.dat with history.dat.bak and reloads it into memory.
    bool RestoreBackup() {
        std::lock_guard<std::mutex> lock(m_mx);
        if (m_path.empty()) return false;
        if (!RestoreDataFileFromBackup(m_path)) return false;
        m_minute = {}; m_five = {}; m_hour = {}; m_hourPeak = {}; m_day = {};
        m_dirty = false;
        LoadLocked();
        return true;
    }

    void AddSample(int32_t day, int minuteOfDay, uint64_t down, uint64_t up) {
        if (down == 0 && up == 0) return;
        std::lock_guard<std::mutex> lock(m_mx);
        Put(m_minute, kMinuteSlots, (int64_t)day * 1440 + minuteOfDay, down, up);
        Put(m_five, kFiveMinSlots, (int64_t)day * 288 + minuteOfDay / 5, down, up);
        Put(m_hour, kHourSlots, (int64_t)day * 24 + minuteOfDay / 60, down, up);
        Put(m_day, kDaySlots, (int64_t)day, down, up);
        m_dirty = true;
    }

    // Highest per-second rate seen in an hour, in bytes/s (down / up separately). The 24-hour
    // throughput graph reads this so a short burst keeps its real speed instead of being
    // averaged over the whole hour (hours with no peak recorded fall back to the hourly average).
    void AddRatePeak(int32_t day, int hourOfDay, double downBps, double upBps) {
        if (!(downBps > 0.0) && !(upBps > 0.0)) return;
        const uint64_t d = downBps > 0.0 ? (uint64_t)llround(downBps) : 0ull;
        const uint64_t u = upBps > 0.0 ? (uint64_t)llround(upBps) : 0ull;
        std::lock_guard<std::mutex> lock(m_mx);
        int64_t key = (int64_t)day * 24 + hourOfDay;
        RingEntry& e = m_hourPeak[RingSlot(key, kHourSlots)];
        if (e.key != key) e = RingEntry{key, 0, 0};
        bool changed = false;
        if (d > e.down) { e.down = d; changed = true; }
        if (u > e.up) { e.up = u; changed = true; }
        if (changed) m_dirty = true;
    }

    void Checkpoint(bool force) {
        if (!force && !m_dirty) return;
        std::lock_guard<std::mutex> lock(m_mx);
        if (!m_dirty && !force) return;
        if (m_path.empty()) {
            m_dirty = false;
            return;
        }
        if (SaveLocked()) m_dirty = false;
    }

    Flow GetDayTotal(int32_t day) const {
        std::lock_guard<std::mutex> lock(m_mx);
        return Get(m_day, kDaySlots, day);
    }

    Flow GetMonthTotal(int monthKey) const {
        std::lock_guard<std::mutex> lock(m_mx);
        Flow total;
        int year = monthKey / 12, month = monthKey % 12 + 1;
        int32_t first = DayFromYearMonth(year, month);
        int days = DaysInMonth(year, month);
        for (int d = 0; d < days; d++) {
            Flow f = Get(m_day, kDaySlots, first + d);
            total.down += f.down;
            total.up += f.up;
        }
        return total;
    }

    std::vector<Flow> GetDayHours(int32_t day) const {
        std::lock_guard<std::mutex> lock(m_mx);
        std::vector<Flow> out(24);
        int64_t base = (int64_t)day * 24;
        for (int i = 0; i < 24; i++) {
            const RingEntry& e = m_hour[RingSlot(base + i, kHourSlots)];
            if (e.key == base + i) out[i] = Flow{e.down, e.up};
        }
        return out;
    }

    // Bytes per 5-minute bucket for `day` (288 buckets, index = hour * 12 + bucket); zero where
    // nothing was recorded. Used as the finer fallback for hours without a recorded peak rate.
    std::vector<Flow> GetDayFiveMinutes(int32_t day) const {
        std::lock_guard<std::mutex> lock(m_mx);
        std::vector<Flow> out(288);
        int64_t base = (int64_t)day * 288;
        for (int i = 0; i < 288; i++) {
            const RingEntry& e = m_five[RingSlot(base + i, kFiveMinSlots)];
            if (e.key == base + i) out[i] = Flow{e.down, e.up};
        }
        return out;
    }

    // Peak down/up rate (bytes/s) recorded in each hour of `day`; zero where none was recorded.
    std::vector<Flow> GetDayHourPeaks(int32_t day) const {
        std::lock_guard<std::mutex> lock(m_mx);
        std::vector<Flow> out(24);
        int64_t base = (int64_t)day * 24;
        for (int i = 0; i < 24; i++) {
            const RingEntry& e = m_hourPeak[RingSlot(base + i, kHourSlots)];
            if (e.key == base + i) out[i] = Flow{e.down, e.up};
        }
        return out;
    }

    std::vector<Flow> GetRecentMinutes(int64_t endMinuteKey, int count) const {
        std::lock_guard<std::mutex> lock(m_mx);
        std::vector<Flow> out(count);
        for (int i = 0; i < count; i++) {
            int64_t key = endMinuteKey - (count - 1 - i);
            const RingEntry& e = m_minute[RingSlot(key, kMinuteSlots)];
            if (e.key == key) out[i] = Flow{e.down, e.up};
        }
        return out;
    }

    std::vector<std::pair<int32_t, Flow>> GetDays() const {
        std::lock_guard<std::mutex> lock(m_mx);
        std::vector<std::pair<int32_t, Flow>> out;
        for (const RingEntry& e : m_day) {
            if (e.key == INT64_MIN) continue;
            out.push_back({(int32_t)e.key, Flow{e.down, e.up}});
        }
        std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        return out;
    }

    // Oldest day that already holds recorded traffic (INT32_MAX when the store is empty).
    int32_t OldestRecordedDay() const {
        std::lock_guard<std::mutex> lock(m_mx);
        int64_t oldest = INT64_MAX;
        for (const RingEntry& e : m_day)
            if (e.key != INT64_MIN && (e.down || e.up)) oldest = std::min(oldest, e.key);
        return oldest == INT64_MAX ? INT32_MAX : (int32_t)oldest;
    }

    // Imports one past day (24 hourly buckets) from the Windows usage history. Recorded days
    // are never touched: import only fills days that have no live samples yet.
    bool BackfillDay(int32_t day, const Flow* hours24) {
        if (!hours24) return false;
        Flow total;
        for (int h = 0; h < 24; h++) { total.down += hours24[h].down; total.up += hours24[h].up; }
        if (total.Total() == 0) return false;
        std::lock_guard<std::mutex> lock(m_mx);
        const RingEntry& existing = m_day[RingSlot((int64_t)day, kDaySlots)];
        if (existing.key == day && (existing.down || existing.up)) return false;
        int64_t hBase = (int64_t)day * 24;
        for (int h = 0; h < 24; h++) {
            if (!hours24[h].down && !hours24[h].up) continue;
            RingEntry& e = m_hour[RingSlot(hBase + h, kHourSlots)];
            if (e.key != hBase + h) e = RingEntry{hBase + h, hours24[h].down, hours24[h].up};
        }
        m_day[RingSlot((int64_t)day, kDaySlots)] = RingEntry{(int64_t)day, total.down, total.up};
        m_dirty = true;
        return true;
    }

    std::vector<std::pair<int, Flow>> GetMonths() const {
        std::vector<std::pair<int32_t, Flow>> days = GetDays();
        std::vector<std::pair<int, Flow>> out;
        int lastKey = INT_MIN;
        for (const auto& d : days) {
            int key = MonthKeyFromDay(d.first);
            if (key != lastKey) {
                out.push_back({key, Flow{}});
                lastKey = key;
            }
            out.back().second.down += d.second.down;
            out.back().second.up += d.second.up;
        }
        return out;
    }

    void ResetDay(int32_t day) {
        std::lock_guard<std::mutex> lock(m_mx);
        int64_t mBase = (int64_t)day * 1440;
        for (RingEntry& e : m_minute) if (e.key >= mBase && e.key < mBase + 1440) e = RingEntry{};
        int64_t fBase = (int64_t)day * 288;
        for (RingEntry& e : m_five) if (e.key >= fBase && e.key < fBase + 288) e = RingEntry{};
        int64_t hBase = (int64_t)day * 24;
        for (RingEntry& e : m_hour) if (e.key >= hBase && e.key < hBase + 24) e = RingEntry{};
        for (RingEntry& e : m_hourPeak) if (e.key >= hBase && e.key < hBase + 24) e = RingEntry{};
        for (RingEntry& e : m_day) if (e.key == day) e = RingEntry{};
        m_dirty = true;
    }

    void ResetAll() {
        std::lock_guard<std::mutex> lock(m_mx);
        m_minute = {};
        m_five = {};
        m_hour = {};
        m_hourPeak = {};
        m_day = {};
        m_dirty = true;
    }

   private:
    template <size_t N>
    static void Put(std::array<RingEntry, N>& ring, int size, int64_t key, uint64_t down, uint64_t up) {
        RingEntry& e = ring[RingSlot(key, size)];
        if (e.key != key) e = RingEntry{key, 0, 0};
        e.down += down;
        e.up += up;
    }

    template <size_t N>
    static Flow Get(const std::array<RingEntry, N>& ring, int size, int64_t key) {
        const RingEntry& e = ring[RingSlot(key, size)];
        return e.key == key ? Flow{e.down, e.up} : Flow{};
    }

    bool SaveLocked() {
        std::wstring tmp = m_path + L".tmp";
        HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        HistoryFileHeader header{};
        memcpy(header.magic, "TNM1", 4);
        header.version = 1;
        header.minuteSlots = kMinuteSlots;
        header.fiveSlots = kFiveMinSlots;
        header.hourSlots = kHourSlots;
        header.daySlots = kDaySlots;
        // reserved = 2 appends the per-hour peak-rate ring after the day ring. Older builds
        // ignore the field and still read the four rings they know, so the file stays compatible.
        header.reserved = 2;
        bool ok = WriteAll(h, &header, sizeof(header)) &&
                  WriteAll(h, m_minute.data(), sizeof(RingEntry) * m_minute.size()) &&
                  WriteAll(h, m_five.data(), sizeof(RingEntry) * m_five.size()) &&
                  WriteAll(h, m_hour.data(), sizeof(RingEntry) * m_hour.size()) &&
                  WriteAll(h, m_day.data(), sizeof(RingEntry) * m_day.size()) &&
                  WriteAll(h, m_hourPeak.data(), sizeof(RingEntry) * m_hourPeak.size());
        CloseHandle(h);
        if (!ok) { DeleteFileW(tmp.c_str()); return false; }
        BackupDataFileBeforeSave(m_path);
        if (!MoveFileExW(tmp.c_str(), m_path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(tmp.c_str());
            return false;
        }
        return true;
    }

    static bool WriteAll(HANDLE h, const void* data, size_t bytes) {
        const BYTE* p = (const BYTE*)data;
        size_t left = bytes;
        while (left > 0) {
            DWORD chunk = (DWORD)std::min<size_t>(left, 1 << 20), written = 0;
            if (!WriteFile(h, p, chunk, &written, nullptr) || written == 0) return false;
            p += written;
            left -= written;
        }
        return true;
    }

    static bool ReadAll(HANDLE h, void* data, size_t bytes) {
        BYTE* p = (BYTE*)data;
        size_t left = bytes;
        while (left > 0) {
            DWORD chunk = (DWORD)std::min<size_t>(left, 1 << 20), got = 0;
            if (!ReadFile(h, p, chunk, &got, nullptr) || got == 0) return false;
            p += got;
            left -= got;
        }
        return true;
    }

    bool LoadFromFileLocked(const std::wstring& path) {
        m_minute = {}; m_five = {}; m_hour = {}; m_hourPeak = {}; m_day = {};
        HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        HistoryFileHeader header{};
        bool ok = ReadAll(h, &header, sizeof(header));
        if (!ok || memcmp(header.magic, "TNM1", 4) != 0 || header.version != 1 ||
            header.minuteSlots != kMinuteSlots || header.fiveSlots != kFiveMinSlots ||
            header.hourSlots != kHourSlots || header.daySlots != kDaySlots) {
            CloseHandle(h);
            return false;
        }
        ok = ReadAll(h, m_minute.data(), sizeof(RingEntry) * m_minute.size()) &&
             ReadAll(h, m_five.data(), sizeof(RingEntry) * m_five.size()) &&
             ReadAll(h, m_hour.data(), sizeof(RingEntry) * m_hour.size()) &&
             ReadAll(h, m_day.data(), sizeof(RingEntry) * m_day.size());
        // Files written before the peak ring existed (reserved != 2) end here; their hours keep
        // using the hourly average until new peaks are recorded.
        if (ok && header.reserved == 2) ok = ReadAll(h, m_hourPeak.data(), sizeof(RingEntry) * m_hourPeak.size());
        CloseHandle(h);
        if (!ok) { m_minute = {}; m_five = {}; m_hour = {}; m_hourPeak = {}; m_day = {}; return false; }
        int32_t today = LocalDayNow();
        for (RingEntry& e : m_day) {
            if (e.key != INT64_MIN && (e.key > today + 2 || e.key < today - 4000)) e = RingEntry{};
        }
        return true;
    }

    void LoadLocked() {
        if (LoadFromFileLocked(m_path)) return;
        // v1.3.0: a missing, truncated or damaged history.dat falls back to the rolling backup
        // and puts the restored file back in place so the next save carries on from it.
        if (GetFileAttributesW((m_path + L".bak").c_str()) == INVALID_FILE_ATTRIBUTES) {
            m_minute = {}; m_five = {}; m_hour = {}; m_hourPeak = {}; m_day = {};
            return;
        }
        if (LoadFromFileLocked(m_path + L".bak")) {
            RestoreDataFileFromBackup(m_path);
            Wh_Log(L"history.dat was damaged or missing; restored from history.dat.bak");
            DiagLog(L"history.dat was damaged or missing; restored from history.dat.bak");
        } else {
            m_minute = {}; m_five = {}; m_hour = {}; m_hourPeak = {}; m_day = {};
        }
    }

    mutable std::mutex m_mx;
    std::array<RingEntry, kMinuteSlots> m_minute{};
    std::array<RingEntry, kFiveMinSlots> m_five{};
    std::array<RingEntry, kHourSlots> m_hour{};
    std::array<RingEntry, kHourSlots> m_hourPeak{};   // down/up = peak bytes/s seen in that hour
    std::array<RingEntry, kDaySlots> m_day{};
    std::wstring m_path;
    bool m_dirty = false;
};

static HistoryStore g_history;

