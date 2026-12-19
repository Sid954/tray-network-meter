// ===========================================================================
// Time utilities
// ===========================================================================
static int64_t DaysFromCivil(int y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + (int64_t)doe - 719468;
}

static void CivilFromDays(int64_t z, int* yy, int* mm, int* dd) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = (unsigned)(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int y = (int)yoe + (int)era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp + (mp < 10 ? 3 : -9);
    *yy = y + (m <= 2);
    *mm = (int)m;
    *dd = (int)d;
}

static int32_t LocalDayFromSystemTime(const SYSTEMTIME& st) {
    return (int32_t)DaysFromCivil(st.wYear, st.wMonth, st.wDay);
}

static int32_t LocalDayNow(SYSTEMTIME* out = nullptr) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    if (out) *out = st;
    return LocalDayFromSystemTime(st);
}

static int WeekdayFromDay(int32_t day) {
    int64_t w = ((int64_t)day + 4) % 7;
    if (w < 0) w += 7;
    return (int)w;
}

static const wchar_t* kWeekdayShort[7] = {L"Sun", L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat"};
static const wchar_t* kWeekdayLong[7] = {L"Sunday", L"Monday", L"Tuesday", L"Wednesday", L"Thursday", L"Friday", L"Saturday"};
static const wchar_t* kMonthShort[12] = {L"Jan", L"Feb", L"Mar", L"Apr", L"May", L"Jun", L"Jul", L"Aug", L"Sep", L"Oct", L"Nov", L"Dec"};
static const wchar_t* kMonthLong[12] = {L"January", L"February", L"March", L"April", L"May", L"June", L"July", L"August", L"September", L"October", L"November", L"December"};

static int DaysInMonth(int year, int month) {
    static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month == 2) {
        bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
        return leap ? 29 : 28;
    }
    return kDays[ClampInt(month - 1, 0, 11)];
}

static void YearMonthFromDay(int32_t day, int* year, int* month) {
    int y, m, d;
    CivilFromDays(day, &y, &m, &d);
    *year = y;
    *month = m;
}

static int32_t DayFromYearMonth(int year, int month) {
    return (int32_t)DaysFromCivil(year, (unsigned)month, 1);
}

static int MonthKeyFromDay(int32_t day) {
    int y, m;
    YearMonthFromDay(day, &y, &m);
    return y * 12 + (m - 1);
}

static std::wstring MonthKeyToName(int key, bool withYear) {
    int y = key / 12, m = key % 12 + 1;
    wchar_t buf[48];
    if (withYear) swprintf(buf, 48, L"%ls %d", kMonthLong[m - 1], y);
    else swprintf(buf, 48, L"%ls", kMonthShort[m - 1]);
    return buf;
}

static std::wstring FormatDayShort(int32_t day) {
    int y, m, d;
    CivilFromDays(day, &y, &m, &d);
    SYSTEMTIME now;
    GetLocalTime(&now);
    wchar_t buf[96];
    if (y != (int)now.wYear) swprintf(buf, 96, L"%ls, %d %ls %d", kWeekdayShort[WeekdayFromDay(day)], d, kMonthShort[m - 1], y);
    else swprintf(buf, 96, L"%ls, %d %ls", kWeekdayShort[WeekdayFromDay(day)], d, kMonthShort[m - 1]);
    return buf;
}

static std::wstring FormatDayLong(int32_t day, bool withYear = true) {
    int y, m, d;
    CivilFromDays(day, &y, &m, &d);
    wchar_t buf[128];
    if (withYear) swprintf(buf, 128, L"%ls, %d %ls %d", kWeekdayLong[WeekdayFromDay(day)], d, kMonthLong[m - 1], y);
    else swprintf(buf, 128, L"%ls, %d %ls", kWeekdayLong[WeekdayFromDay(day)], d, kMonthLong[m - 1]);
    return buf;
}

static std::wstring FormatDayIso(int32_t day) {
    int y, m, d;
    CivilFromDays(day, &y, &m, &d);
    wchar_t buf[32];
    swprintf(buf, 32, L"%04d-%02d-%02d", y, m, d);
    return buf;
}

static std::wstring FormatClock(int totalMinutes) {
    int h = (totalMinutes / 60) % 24, m = totalMinutes % 60;
    wchar_t buf[16];
    swprintf(buf, 16, L"%02d:%02d", h, m);
    return buf;
}

