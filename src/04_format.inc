// ===========================================================================
// Speed / byte formatting
// ===========================================================================
static void FormatSpeedParts(double bytesPerSec, const Settings& s, bool compact,
                             std::wstring* numOut, std::wstring* unitOut) {
    bool bits = s.speedUnit == SpeedUnit::Bits;
    double v = bits ? bytesPerSec * 8.0 : bytesPerSec;
    double base = (bits || !s.binaryUnits) ? 1000.0 : 1024.0;
    if (!std::isfinite(v) || v < 0) v = 0;
    int idx = 0;
    while (v >= base - 1e-9 && idx < 4) {
        v /= base;
        idx++;
    }
    wchar_t num[40];
    if (s.decimals >= 0) swprintf(num, 40, L"%.*f", ClampInt(s.decimals, 0, 4), v);
    else if (compact) swprintf(num, 40, v >= 100.0 ? L"%.0f" : L"%.1f", v);
    else if (v >= 100.0) swprintf(num, 40, L"%.0f", v);
    else if (v >= 10.0) swprintf(num, 40, L"%.1f", v);
    else swprintf(num, 40, L"%.2f", v);

    static const wchar_t* kLongBytes[5] = {L"B/s", L"KB/s", L"MB/s", L"GB/s", L"TB/s"};
    static const wchar_t* kLongBits[5] = {L"bps", L"Kbps", L"Mbps", L"Gbps", L"Tbps"};
    static const wchar_t* kShortBytes[5] = {L"B/s", L"K/s", L"M/s", L"G/s", L"T/s"};
    static const wchar_t* kShortBits[5] = {L"b/s", L"Kb/s", L"Mb/s", L"Gb/s", L"Tb/s"};

    *numOut = num;
    *unitOut = (compact ? (bits ? kShortBits : kShortBytes) : (bits ? kLongBits : kLongBytes))[idx];
}

static std::wstring FormatSpeed(double bytesPerSec, const Settings& s, bool compact = false) {
    std::wstring n, u;
    FormatSpeedParts(bytesPerSec, s, compact, &n, &u);
    return n + L" " + u;
}

static std::wstring FormatBytes(uint64_t bytes, int decimals = -1) {
    static const wchar_t* kUnits[5] = {L"B", L"KB", L"MB", L"GB", L"TB"};
    double v = (double)bytes;
    int idx = 0;
    while (v >= 1024.0 && idx < 4) {
        v /= 1024.0;
        idx++;
    }
    wchar_t buf[64];
    int dec = decimals;
    if (dec < 0) dec = (idx == 0 || v >= 100.0) ? 0 : (v >= 10.0 ? 1 : 2);
    if (dec == 0) swprintf(buf, 64, L"%.0f %ls", v, kUnits[idx]);
    else if (dec == 1) swprintf(buf, 64, L"%.1f %ls", v, kUnits[idx]);
    else if (dec == 2) swprintf(buf, 64, L"%.2f %ls", v, kUnits[idx]);
    else swprintf(buf, 64, L"%.*f %ls", ClampInt(dec, 0, 4), v, kUnits[idx]);
    return buf;
}

// Round 11: big-transfer (spike) toast. A minute whose total transfer reaches the chosen
// size triggers one message naming the top app of that minute.
static const int kSpikeToastOptions[5] = {0, 50, 100, 250, 500};
static const int kSpikeToastOptionCount = 5;
static const wchar_t* kSpikeToastNames[5] = {L"Off", L"50 MB", L"100 MB", L"250 MB", L"500 MB"};
static int SpikeToastOptionIndex(int mb) {
    for (int i = 0; i < kSpikeToastOptionCount; i++) if (kSpikeToastOptions[i] == mb) return i;
    return 0;
}
static uint64_t SpikeToastThresholdBytes(int mb) {
    return mb > 0 ? (uint64_t)mb * 1024ull * 1024ull : 0ull;
}
static std::wstring SpikeToastMessage(uint64_t minuteBytes, const std::wstring& topApp) {
    std::wstring msg = L"Big transfer \u00B7 " + FormatBytes(minuteBytes) + L" in one minute";
    if (!topApp.empty()) msg += L" \u00B7 top app: " + topApp;
    return msg;
}
// True when a completed minute should raise the toast: option on and minute total at/over it.
static bool SpikeToastShouldFire(uint64_t minuteBytes, int mb) {
    if (mb <= 0) return false;
    return minuteBytes >= SpikeToastThresholdBytes(mb);
}
// Only the minute immediately before the current one is evaluated; a gap (sleep, pause in
// measurement) skips evaluation instead of blaming a stale partial minute.
static bool SpikeMinuteIsNext(int64_t previousKey, int64_t currentKey) {
    return previousKey >= 0 && currentKey == previousKey + 1;
}

// Monthly cap alert level: 0 = fine, 1 = warning threshold reached, 2 = cap exceeded.
static int ComputeCapAlertLevel(uint64_t monthBytes, int capGB, int warnPercent) {
    if (capGB <= 0) return 0;
    double capBytes = (double)capGB * 1024.0 * 1024.0 * 1024.0;
    if (capBytes <= 0.0) return 0;
    double ratio = (double)monthBytes / capBytes;
    if (ratio >= 1.0) return 2;
    if (warnPercent >= 1 && warnPercent < 100 && ratio * 100.0 >= (double)warnPercent) return 1;
    return 0;
}

static std::wstring CapAlertMessage(int level, uint64_t monthBytes, int capGB) {
    if (level <= 0 || capGB <= 0) return L"";
    double capBytes = (double)capGB * 1024.0 * 1024.0 * 1024.0;
    double pct = capBytes > 0 ? (double)monthBytes / capBytes * 100.0 : 0.0;
    if (pct > 9999.0) pct = 9999.0;
    wchar_t pctBuf[32];
    swprintf(pctBuf, 32, L"%.0f%%", pct);
    std::wstring capStr = FormatBytes((uint64_t)llround(capBytes));
    if (level >= 2) return L"Monthly data cap reached \u00B7 " + FormatBytes(monthBytes) + L" of " + capStr + L" (" + pctBuf + L")";
    return L"Monthly cap " + std::wstring(pctBuf) + L" used \u00B7 " + FormatBytes(monthBytes) + L" of " + capStr;
}

