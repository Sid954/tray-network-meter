// ---------------------------------------------------------------------------
// Per-adapter usage tracker (for limits that apply to one adapter)
// ---------------------------------------------------------------------------
static int WeekKeyFromDay(int32_t day) { return (int)(day >= 0 ? day / 7 : (day - 6) / 7); }

struct AdapterBucket {
    int day = INT_MIN, week = INT_MIN, month = INT_MIN;
    uint64_t dayBytes = 0, weekBytes = 0, monthBytes = 0;
};
static std::mutex g_adapterUsageMx;
static std::unordered_map<std::wstring, AdapterBucket> g_adapterUsage;

static std::wstring AdapterUsageKey(const std::wstring& alias) { return ToLower(Trim(alias)); }

static void AdapterUsageAdd(const std::wstring& alias, int32_t day, uint64_t bytes) {
    std::wstring key = AdapterUsageKey(alias);
    if (key.empty() || bytes == 0) return;
    int wk = WeekKeyFromDay(day), mk = MonthKeyFromDay(day);
    std::lock_guard<std::mutex> lock(g_adapterUsageMx);
    AdapterBucket& b = g_adapterUsage[key];
    if (b.day != day) { b.day = day; b.dayBytes = 0; }
    if (b.week != wk) { b.week = wk; b.weekBytes = 0; }
    if (b.month != mk) { b.month = mk; b.monthBytes = 0; }
    b.dayBytes += bytes; b.weekBytes += bytes; b.monthBytes += bytes;
}

static uint64_t AdapterUsageBytes(const std::wstring& alias, int period, int32_t day) {
    std::wstring key = AdapterUsageKey(alias);
    if (key.empty()) return 0;
    int wk = WeekKeyFromDay(day), mk = MonthKeyFromDay(day);
    std::lock_guard<std::mutex> lock(g_adapterUsageMx);
    auto it = g_adapterUsage.find(key);
    if (it == g_adapterUsage.end()) return 0;
    const AdapterBucket& b = it->second;
    if (period == kCapPeriodDaily) return b.day == day ? b.dayBytes : 0;
    if (period == kCapPeriodWeekly) return b.week == wk ? b.weekBytes : 0;
    return b.month == mk ? b.monthBytes : 0;
}

static std::wstring SerializeAdapterUsage() {
    std::wstring out;
    std::lock_guard<std::mutex> lock(g_adapterUsageMx);
    for (const auto& kv : g_adapterUsage) {
        wchar_t buf[160];
        swprintf(buf, 160, L"~%d,%d,%d,%llu,%llu,%llu|", kv.second.day, kv.second.week, kv.second.month,
                 (unsigned long long)kv.second.dayBytes, (unsigned long long)kv.second.weekBytes, (unsigned long long)kv.second.monthBytes);
        out += kv.first;
        out += buf;
    }
    return out;
}

static void LoadAdapterUsage(const std::wstring& raw) {
    std::unordered_map<std::wstring, AdapterBucket> parsed;
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t bar = raw.find(L'|', pos);
        std::wstring item = raw.substr(pos, bar == std::wstring::npos ? std::wstring::npos : bar - pos);
        pos = bar == std::wstring::npos ? raw.size() : bar + 1;
        size_t tilde = item.find(L'~');
        if (tilde == std::wstring::npos || tilde == 0) continue;
        AdapterBucket b;
        if (swscanf(item.c_str() + tilde + 1, L"%d,%d,%d,%llu,%llu,%llu", &b.day, &b.week, &b.month,
                    (unsigned long long*)&b.dayBytes, (unsigned long long*)&b.weekBytes, (unsigned long long*)&b.monthBytes) != 6) continue;
        parsed[item.substr(0, tilde)] = b;
    }
    std::lock_guard<std::mutex> lock(g_adapterUsageMx);
    g_adapterUsage.swap(parsed);
}

// Total bytes for a rule's period across all metered adapters.
static uint64_t AllAdaptersPeriodBytes(int period, int32_t day, uint64_t monthBytes, const std::vector<std::pair<int32_t, Flow>>& days) {
    if (period == kCapPeriodMonthly) return monthBytes;
    if (period == kCapPeriodDaily) {
        for (const auto& d : days) if (d.first == day) return d.second.Total();
        return 0;
    }
    uint64_t sum = 0;
    for (const auto& d : days) if (d.first <= day && d.first > day - 7) sum += d.second.Total();
    return sum;
}

static uint64_t RulePeriodBytes(const CapRule& r, int32_t day, uint64_t monthBytes, const std::vector<std::pair<int32_t, Flow>>& days) {
    if (r.scope == kCapScopeAdapter) return AdapterUsageBytes(r.adapter, r.period, day);
    return AllAdaptersPeriodBytes(r.period, day, monthBytes, days);
}

// Remembers, per rule, which alert level was already shown in the current period.
struct RuleAlert { int key = INT_MIN; int level = 0; };

static std::wstring SerializeRuleAlerts(const std::vector<RuleAlert>& alerts) {
    std::wstring out;
    for (size_t i = 0; i < alerts.size(); i++) {
        wchar_t buf[64];
        swprintf(buf, 64, L"%d:%d:%d|", (int)i, alerts[i].key, alerts[i].level);
        out += buf;
    }
    return out;
}

static std::vector<RuleAlert> ParseRuleAlerts(const std::wstring& raw, size_t count) {
    std::vector<RuleAlert> out(count);
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t bar = raw.find(L'|', pos);
        std::wstring item = raw.substr(pos, bar == std::wstring::npos ? std::wstring::npos : bar - pos);
        pos = bar == std::wstring::npos ? raw.size() : bar + 1;
        int idx = 0, key = 0, level = 0;
        if (swscanf(item.c_str(), L"%d:%d:%d", &idx, &key, &level) == 3 && idx >= 0 && idx < (int)count) {
            out[(size_t)idx].key = key;
            out[(size_t)idx].level = ClampInt(level, 0, 2);
        }
    }
    return out;
}

// Disconnects a Wi-Fi interface (no elevation needed) or disables the adapter (needs admin).
static bool CutInternetOnAdapter(const std::wstring& alias) {
    std::wstring name = AdapterAliasArg(alias);
    if (name.empty()) return false;
    if (RunNetsh(L"wlan disconnect interface=\"" + name + L"\"", 6000)) return true;
    if (SetAdapterAdminEnabled(name, false)) { RememberBlockedAdapter(name); return true; }
    return false;
}

// In-app toast posted from a background thread; shown by the popup on its UI thread.
#define APP_WM_TOAST (WM_APP + 5)
static void PostToast(HWND popup, const std::wstring& msg, bool ok, float seconds);

// Notifications produced by the worker (data limits); delivered on the UI thread.
struct LimitNotify { int level = 1; std::wstring msg; bool desktop = true; std::wstring title; };
static std::mutex g_limitNotifyMx;
static std::vector<LimitNotify> g_limitNotify;

static void QueueLimitNotify(int level, const std::wstring& msg, bool desktop, const std::wstring& title = L"") {
    {
        std::lock_guard<std::mutex> lock(g_limitNotifyMx);
        if (g_limitNotify.size() < 16) g_limitNotify.push_back(LimitNotify{level, msg, desktop, title});
    }
    if (HWND popup = g_hPopup.load()) PostMessageW(popup, APP_WM_LIMIT, 0, 0);
}

// Fires the notification for a crossed limit and, if the rule asks for it, cuts the connection.
static void FireLimitRule(const CapRule& r, int level, uint64_t bytes, const std::vector<std::wstring>& cutTargets, bool desktopNotify) {
    bool wantCut = level >= 2 && (r.action == kCapActionCut || r.action == kCapActionWarnCut);
    if (!wantCut) {
        QueueLimitNotify(level, LimitAlertMessage(r, level, bytes, false), desktopNotify);
        return;
    }
    if (cutTargets.empty()) {
        QueueLimitNotify(level, LimitAlertMessage(r, level, bytes, false) + L" \u00B7 no active adapter to cut", desktopNotify);
        return;
    }
    QueueLimitNotify(level, LimitAlertMessage(r, level, bytes, false) + L" \u00B7 cutting connection\u2026", desktopNotify);
    std::vector<std::wstring> targets = cutTargets;
    std::thread([targets, desktopNotify]() {
        std::vector<std::wstring> failed, done;
        for (const std::wstring& alias : targets) {
            if (CutInternetOnAdapter(alias)) done.push_back(alias);
            else failed.push_back(alias);
        }
        std::wstring msg;
        bool ok = failed.empty() && !done.empty();
        if (ok) {
            msg = L"Internet cut on " + done[0];
            if (done.size() > 1) msg += L" and " + std::to_wstring(done.size() - 1) + L" more";
        } else if (!done.empty()) {
            msg = L"Cut " + done[0] + L", but could not cut \u201C" + failed[0] + L"\u201D";
        } else {
            msg = L"Could not cut \u201C" + (failed.empty() ? targets[0] : failed[0]) + L"\u201D \u00B7 administrator rights needed";
        }
        QueueLimitNotify(ok ? 2 : 1, msg, desktopNotify);
        if (g_wakeEvent) SetEvent(g_wakeEvent);
    }).detach();
}

static void NetworkWorkerThread() {
    HANDLE handles[2] = {g_stopEvent, g_wakeEvent};
    std::vector<SourceState> states;
    ULONGLONG prevTick = GetTickCount64();
    ULONGLONG lastCheckpoint = prevTick, lastResSample = prevTick;
    int capAlertedMonth = Wh_GetIntValue(L"CapAlertMonth", 0);
    int capAlertedLevel = ClampInt(Wh_GetIntValue(L"CapAlertLevel", 0), 0, 2);
    std::wstring capRuleAlertsRaw = ReadStoredValue(L"UI.CapRuleState");
    std::vector<RuleAlert> capRuleAlerts;
    std::wstring capRulesSig;
    bool capRuleAlertsLoaded = false;
    int capAlertedCapGB = -1;
    bool capAlertedCapInit = false;
    // Round 11: per-minute totals feeding the big-transfer toast.
    int64_t spikeMinuteKey = -1;
    uint64_t spikeMinuteBytes = 0, spikeTopBytes = 0;
    std::wstring spikeTopName;
    std::unordered_map<std::wstring, uint64_t> spikeAppBytes;
    ULONGLONG lastEnvProbe = 0;   // metered / battery probe cadence
    TunnelMeter tunnel;
    EtwSession etw;
    AppResolver resolver;
    bool tunnelMode = false, tunnelSeeded = false;

    SampleModResources();
    LoadAdapterUsage(ReadStoredValue(L"UI.AdapterUsage"));
    SpeedLoadSaved();
    g_historyImportedDays.store(std::max(0, Wh_GetIntValue(L"UI.BackfillDays", 0)));
    if (Wh_GetIntValue(L"UI.BackfillDay", 0) != LocalDayNow()) RunHistoryBackfill();
    etw.Start();

    while (true) {
        int interval = ClampInt(GetSettings().updateInterval, 500, 5000);
        if (int custom = g_updateIntervalMsA.load(); custom >= 500) interval = ClampInt(custom, 500, 5000);
        DWORD wait = WaitForMultipleObjects(2, handles, FALSE, (DWORD)interval);
        if (wait == WAIT_OBJECT_0) break;

        if (g_retryEtw.exchange(false)) etw.Start();

        if (g_backfillRequest.exchange(false)) {
            int added = RunHistoryBackfill();
            if (HWND popup = g_hPopup.load()) {
                if (added > 0) PostToast(popup, L"Imported " + std::to_wstring(added) + (added == 1 ? L" day" : L" days") + L" from Windows usage history", true, 4.0f);
                else if (Wh_GetIntValue(L"UI.BackfillDays", 0) > 0) PostToast(popup, L"History already includes everything Windows keeps", true, 4.0f);
                else PostToast(popup, L"Windows has no older usage history available", false, 4.0f);
            }
        }

#ifdef TNM_STANDALONE
        // Explicit Windhawk history import (--import or the Settings button). It runs here on the
        // worker thread so the file swap and the store reload never race a checkpoint or a sample.
        if (tnm::ImportPending().exchange(false)) TNM_RunImportRequest();
#endif

        uint32_t resets = g_pendingReset.exchange(0);
        if (resets) {
            SYSTEMTIME rst;
            GetLocalTime(&rst);
            int32_t today = LocalDayFromSystemTime(rst);
            if (resets & 2) {
                g_history.ResetAll();
                g_appStore.ResetAll();
                // Forget the import marker so the next start imports the Windows history again.
                Wh_SetIntValue(L"UI.BackfillDay", 0);
                Wh_SetIntValue(L"UI.BackfillDays", 0);
                g_historyImportedDays.store(0);
            } else if (resets & 1) {
                g_history.ResetDay(today);
                g_appStore.ResetDay(today);
            }
            ResetThroughputHistory();   // the live 60-second graph belongs to the cleared data
            g_history.Checkpoint(true);
            g_appStore.Checkpoint(true);
        }

        Settings s = GetSettings();
        std::vector<AdapterPick> picks = PickAdapters(s);
        bool ok = !picks.empty();
        ULONGLONG now = GetTickCount64();
        uint64_t elapsed = now > prevTick ? (uint64_t)(now - prevTick) : 0;

        double downBps = 0.0, upBps = 0.0;
        bool combined = false;
        bool rawActivity = false;  // any byte really moved this tick (before the noise floor)
        uint64_t rawBytes = 0;     // total real bytes this tick (big-transfer toast)
        SYSTEMTIME stNow;
        GetLocalTime(&stNow);
        int32_t dayNow = LocalDayFromSystemTime(stNow);

        // v1.3.0: metered / battery awareness. Probed every 10 s; while a chosen condition holds
        // (metered connection and/or battery power), tracking pauses exactly like the manual
        // pause: nothing new is stored and the pill shows the paused state.
        if (now - lastEnvProbe >= 10000) {
            lastEnvProbe = now;
            SYSTEM_POWER_STATUS ps{};
            bool onBattery = false;
            if (GetSystemPowerStatus(&ps) && ps.ACLineStatus == 0 && ps.BatteryFlag != 128) onBattery = true;
            g_onBatteryA.store(onBattery);
            bool known = false;
            const bool metered = usageimport::ReadInternetMetered(&known);
            if (known) g_meteredConnA.store(metered);
        }
        const UiPrefs envPrefs = GetUiPrefs();
        const bool envMetered = envPrefs.pauseOnMetered && g_meteredConnA.load();
        const bool envBattery = envPrefs.pauseOnBattery && g_onBatteryA.load();
        const int envReason = (envMetered ? 1 : 0) | (envBattery ? 2 : 0);
        if (g_envPauseReasonA.exchange(envReason) != envReason)
            DiagLog(L"tracking %ls (metered=%d battery=%d)", envReason ? L"auto-paused" : L"auto-resumed", envMetered ? 1 : 0, envBattery ? 1 : 0);
        const bool pausedNow = g_paused.load() || envMetered || envBattery;

        if (ok) {
            uint64_t dIn = 0, dOut = 0;
            bool anyDead = false;
            std::vector<SourceState> next;
            next.reserve(picks.size());
            for (const AdapterPick& p : picks) {
                SourceState st;
                auto old = std::find_if(states.begin(), states.end(), [&](const SourceState& x) { return x.luid.Value == p.luid.Value; });
                if (old != states.end()) {
                    st = *old;
                    uint64_t di = p.inOctets >= st.prevIn ? p.inOctets - st.prevIn : 0;
                    uint64_t dou = p.outOctets >= st.prevOut ? p.outOctets - st.prevOut : 0;
                    dIn += di; dOut += dou;
                    if (di || dou) rawActivity = true;
                    if (!pausedNow && elapsed >= 100 && (di || dou)) AdapterUsageAdd(p.alias, dayNow, di + dou);
                    const bool pdaNet = LooksLikePdaNet(p.alias, p.description);
                    if (di || dou) st.quiet = 0;
                    else if (pdaNet) st.quiet = std::min(st.quiet + 1, 1000);
                    else st.quiet = 0;
                    if (pdaNet && di == 0 && dou == 0 && ((p.inOctets == 0 && p.outOctets == 0) || st.quiet >= 2)) anyDead = true;
                }
                st.luid = p.luid; st.prevIn = p.inOctets; st.prevOut = p.outOctets;
                next.push_back(st);
            }
            states.swap(next);

            if (anyDead) {
                if (!tunnelMode || !tunnelSeeded) { tunnel.ResetBaseline(); tunnelSeeded = true; }
                tunnelMode = true;
            } else {
                tunnelMode = false; tunnelSeeded = false;
            }

            if (tunnelMode && elapsed >= 100) {
                bool reachable = false;
                uint64_t bytes = tunnel.Sample(&reachable);
                combined = true;
                if (reachable) {
                    uint64_t total = dIn + dOut + bytes;
                    double bps = (double)total * 1000.0 / (double)elapsed;
                    if (bps < kTunnelMinReportedBps) bps = 0.0;
                    downBps = bps;
                    rawBytes = total;
                    if (total) rawActivity = true;
                    if (!pausedNow && total) g_history.AddSample(dayNow, stNow.wHour * 60 + stNow.wMinute, total, 0);
                }
            } else if (tunnelMode) {
                combined = true;
            } else if (elapsed >= 100) {
                downBps = (double)dIn * 1000.0 / (double)elapsed;
                upBps = (double)dOut * 1000.0 / (double)elapsed;
                rawBytes = dIn + dOut;
                if (!pausedNow && (dIn || dOut)) g_history.AddSample(dayNow, stNow.wHour * 60 + stNow.wMinute, dIn, dOut);
            }
            prevTick = now;
            std::lock_guard<std::mutex> lock(g_netInfoMx);
            if (picks.size() == 1) {
                g_adapterAlias = picks[0].alias;
                g_adapterDescription = picks[0].description;
                g_adapterIpv4 = picks[0].ipv4;
            } else {
                WCHAR buf[96];
                swprintf(buf, 96, L"All adapters (%u)", (unsigned)picks.size());
                g_adapterAlias = buf;
                g_adapterDescription.clear();
                g_adapterIpv4.clear();
            }
        } else {
            states.clear();
            tunnel.Close();
            tunnelMode = false; tunnelSeeded = false;
            prevTick = now;
            std::lock_guard<std::mutex> lock(g_netInfoMx);
            g_adapterAlias.clear(); g_adapterDescription.clear(); g_adapterIpv4.clear();
        }

        // Per-app & service update (ETW byte deltas + live sockets)
        std::unordered_map<DWORD, Flow> pidBytes;
        if (g_etwActive.load()) etw.Drain(pidBytes);
        std::vector<AppLiveSnap> appSnaps = resolver.ResolveTick(pidBytes, elapsed, pausedNow);
        g_appStore.UpdateTick(appSnaps, dayNow, stNow.wHour, !pausedNow && g_etwActive.load());

        // Pausing freezes the display: the last measured speeds and graph samples stay as they
        // were (nothing new is stored while paused) instead of being zeroed out.
        // Per-hour peak rate for the 24-hour graph, from the same real tick bytes as the sample
        // above (taken before the noise floor so a burst is kept at its true speed).
        if (ok && !pausedNow && (downBps > 0.0 || upBps > 0.0))
            g_history.AddRatePeak(dayNow, stNow.wHour, downBps, upBps);
        if (int minShow = g_minShowBpsA.load(); minShow > 0) {
            // Noise floor: tiny trickles below the chosen threshold are shown as zero.
            if (downBps < (double)minShow) downBps = 0.0;
            if (upBps < (double)minShow) upBps = 0.0;
        }
        g_connected.store(ok);
        g_combined.store(ok && combined);
        if (!pausedNow) {
            g_downSpeed.store(downBps);
            g_upSpeed.store(upBps);
            PushSparkSample(downBps, upBps);
            PushThroughputTick(downBps, upBps, elapsed, appSnaps);
        }
        FoldMinuteApps((int64_t)dayNow * 1440 + stNow.wHour * 60 + stNow.wMinute, appSnaps, !pausedNow && g_etwActive.load());

        // Round 11: big-transfer toast. Real tick bytes are summed per local minute; when that
        // minute ends at/over the chosen size, one message names the app that used the most.
        {
            const int64_t minuteKey = (int64_t)dayNow * 1440 + stNow.wHour * 60 + stNow.wMinute;
            if (minuteKey != spikeMinuteKey) {
                if (SpikeMinuteIsNext(spikeMinuteKey, minuteKey)) {
                    const int mb = g_spikeToastMBA.load();
                    if (SpikeToastShouldFire(spikeMinuteBytes, mb))
                        QueueLimitNotify(1, SpikeToastMessage(spikeMinuteBytes, spikeTopName), GetUiPrefs().capDesktopNotify != 0,
                                         L"Network Meter \u00B7 big transfer");
                }
                spikeMinuteKey = minuteKey;
                spikeMinuteBytes = 0; spikeTopBytes = 0; spikeTopName.clear(); spikeAppBytes.clear();
            }
            if (ok && !pausedNow && rawBytes) {
                spikeMinuteBytes += rawBytes;
                for (const AppLiveSnap& a : appSnaps) {
                    const uint64_t ab = a.deltaDown + a.deltaUp;
                    if (!ab || a.key.empty()) continue;
                    const uint64_t slot = (spikeAppBytes[a.key] += ab);
                    if (slot > spikeTopBytes) { spikeTopBytes = slot; spikeTopName = !a.displayName.empty() ? a.displayName : a.subLabel; }
                }
            }
        }

        // Remember when traffic last moved (used by the pill animation pacing).
        if (ok && !pausedNow && rawActivity) g_widgetLastTrafficTick.store(now);
        if (g_widgetStartTick.load() == 0) g_widgetStartTick.store(now);

        if (now - lastResSample >= 5000) { SampleModResources(); lastResSample = now; }

        if (HWND widget = g_hWidget.load()) PostMessageW(widget, APP_WM_REFRESH, 0, 0);
        if (HWND popup = g_hPopup.load()) PostMessageW(popup, APP_WM_REFRESH, 0, 0);
        if (HWND tooltip = g_hTooltip.load(); tooltip && IsWindowVisible(tooltip)) PostMessageW(tooltip, APP_WM_REFRESH, 0, 0);

        // Data-limit alerts: edge-triggered once per threshold per period, persisted so a
        // restart does not repeat an alert the user has already been shown.
        {
            Settings stg = GetSettings();
            UiPrefs up = GetUiPrefs();
            int monthKey = MonthKeyFromDay(dayNow);
            uint64_t monthBytes = g_history.GetMonthTotal(monthKey).Total();
            // Monthly cap: the in-app value when set, otherwise the original Windhawk setting.
            const int capGB = EffectiveMonthlyCapGB(stg, up);
            int level = capGB > 0 ? ComputeCapAlertLevel(monthBytes, capGB, stg.capWarnPercent) : 0;
            g_capAlertLevel.store(level);
            if (monthKey != capAlertedMonth) { capAlertedMonth = monthKey; capAlertedLevel = 0; }
            // The cap value just changed (slider drag or typed value): re-baseline silently so
            // adjusting the limit never fires an alert or cuts the connection mid-edit.
            if (!capAlertedCapInit) { capAlertedCapInit = true; capAlertedCapGB = capGB; }
            else if (capGB != capAlertedCapGB) {
                capAlertedCapGB = capGB;
                if (capAlertedLevel != level) {
                    capAlertedLevel = level;
                    Wh_SetIntValue(L"CapAlertMonth", capAlertedMonth);
                    Wh_SetIntValue(L"CapAlertLevel", capAlertedLevel);
                }
            } else if (level > capAlertedLevel) {
                capAlertedLevel = level;
                Wh_SetIntValue(L"CapAlertMonth", capAlertedMonth);
                Wh_SetIntValue(L"CapAlertLevel", capAlertedLevel);
                g_capAlertEvent.store(level);
                if (HWND popup = g_hPopup.load()) PostMessageW(popup, APP_WM_CAPALERT, 0, 0);
            }

            // In-app limit rules (warn / cut, all adapters or one adapter)
            std::wstring rulesSig = SerializeCapRules(up.capRules);
            bool alertsChanged = false;
            bool rulesEdited = false;
            if (!capRuleAlertsLoaded) {
                capRuleAlertsLoaded = true;
                capRulesSig = rulesSig;
                capRuleAlerts = ParseRuleAlerts(capRuleAlertsRaw, up.capRules.size());
            } else if (rulesSig != capRulesSig) {
                capRulesSig = rulesSig;
                capRuleAlerts.assign(up.capRules.size(), RuleAlert{});
                alertsChanged = true;
                // Limits changed on the settings page (dragging a limit up, typing a value,
                // switching period...). Seed the levels from the new rules instead of firing:
                // an alert or a cut must only happen when usage crosses the limit, not while
                // the limit itself is being moved.
                rulesEdited = true;
            }
            if (capRuleAlerts.size() != up.capRules.size()) {
                capRuleAlerts.resize(up.capRules.size());
                alertsChanged = true;
            }
            bool needDays = false;
            for (const CapRule& r : up.capRules)
                if (r.limitGB > 0 && r.scope == kCapScopeAll && r.period != kCapPeriodMonthly) needDays = true;
            std::vector<std::pair<int32_t, Flow>> days;
            if (needDays) days = g_history.GetDays();
            for (size_t i = 0; i < up.capRules.size(); i++) {
                const CapRule& r = up.capRules[i];
                RuleAlert& a = capRuleAlerts[i];
                if (r.limitGB <= 0 || (r.scope == kCapScopeAdapter && r.adapter.empty())) {
                    if (a.key != INT_MIN || a.level != 0) { a = RuleAlert{}; alertsChanged = true; }
                    continue;
                }
                int key = CapPeriodKey(r, dayNow);
                if (a.key != key) { a.key = key; a.level = 0; alertsChanged = true; }
                uint64_t bytes = RulePeriodBytes(r, dayNow, monthBytes, days);
                int ruleLevel = ComputeLimitAlertLevel(bytes, r.limitGB, r.warnPct);
                if (rulesEdited) {
                    if (a.level != ruleLevel) { a.level = ruleLevel; alertsChanged = true; }
                    continue;
                }
                if (ruleLevel > a.level) {
                    a.level = ruleLevel;
                    alertsChanged = true;
                    std::vector<std::wstring> cutTargets;
                    if (ruleLevel >= 2 && (r.action == kCapActionCut || r.action == kCapActionWarnCut)) {
                        if (r.scope == kCapScopeAdapter) cutTargets.push_back(r.adapter);
                        else for (const AdapterPick& p : picks) cutTargets.push_back(p.alias);
                    }
                    FireLimitRule(r, ruleLevel, bytes, cutTargets, up.capDesktopNotify != 0);
                }
            }
            if (alertsChanged) Wh_SetStringValue(L"UI.CapRuleState", SerializeRuleAlerts(capRuleAlerts).c_str());
        }

        if (now - lastCheckpoint >= 20000) {
            g_history.Checkpoint(false);
            g_appStore.Checkpoint(false);
            Wh_SetStringValue(L"UI.AdapterUsage", SerializeAdapterUsage().c_str());
            lastCheckpoint = now;
        }
    }

    etw.Stop();
    g_history.Checkpoint(true);
    g_appStore.Checkpoint(true);
    g_downSpeed.store(0.0);
    g_upSpeed.store(0.0);
    g_connected.store(false);
    g_combined.store(false);
}

