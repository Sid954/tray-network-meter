// ---------------------------------------------------------------------------
// Settings page actions
// ---------------------------------------------------------------------------
void WhTool_ModSettingsChanged();  // 36_windhawk_callbacks.inc: reload settings, reposition and repaint
#ifdef TNM_STANDALONE
// The standalone app stores the Windhawk schema settings in its own settings.dat; writing one
// and reloading is the same path as pressing "Save" in Windhawk, so every control applies live.
static void TNM_ApplySchemaChange(HWND hwnd) {
    WhTool_ModSettingsChanged();
    if (hwnd) { StartPopupAnim(hwnd); InvalidateRect(hwnd, nullptr, FALSE); }
}
static const int kTnmIntervalOptions[4] = {500, 1000, 2000, 5000};
static const wchar_t* const kTnmIntervalNames[4] = {L"0.5 s", L"1 s", L"2 s", L"5 s"};
static std::wstring NormalizeColorSetting(const std::wstring& in) {
    std::wstring t = Trim(in);
    if (t.empty()) return L"";
    DWORD rgb = 0;
    if (!ParseColor(t, &rgb)) return L"";
    wchar_t buf[16];
    swprintf(buf, 16, L"#%06X", (unsigned)rgb);
    return buf;
}
#endif
static std::mutex g_toastMx;
static std::wstring g_toastMsg;
static bool g_toastOk = true;
static float g_toastSecs = 0.0f;

static void PostToast(HWND popup, const std::wstring& msg, bool ok, float seconds = 0.0f) {
    {
        std::lock_guard<std::mutex> lock(g_toastMx);
        g_toastMsg = msg; g_toastOk = ok; g_toastSecs = seconds;
    }
    if (popup) PostMessageW(popup, APP_WM_TOAST, 0, 0);
}

static void ClampSettingsScroll(const PopupLayout& L) {
    UiPrefs p = GetUiPrefs();
    SettingsLayout S = BuildSettingsLayout(L, p, 0.0f);
    float maxScroll = std::max(0.0f, S.contentH - S.view.Height);
    g_anim.targetScrollSettings = ClampFloat(g_anim.targetScrollSettings, 0.0f, maxScroll);
}

static void CommitSettingsEdit(bool cancel) {
    if (g_setEdit == kEditNone) return;
    if (!cancel) {
        UiPrefs p = GetUiPrefs();
        if (g_setEdit == kEditSearch) {
            g_setSearch = g_setEditBuf;
        } else if (g_setEdit == SetEditCode(SET_FONT, -1)) {
            p.fontFamily = Trim(g_setEditBuf);
            ApplyUiPrefs(p, true);
        } else if (g_setEdit == SetEditCode(SET_MONTHLY_CAP_TEXT, -1)) {
            p.monthlyCapGB = ClampInt(_wtoi(Trim(g_setEditBuf).c_str()), 0, 100000);
            ApplyUiPrefs(p, true);
#ifdef TNM_STANDALONE
        } else if (g_setEdit == SetEditCode(SET_TNM_FONTFAMILY, -1)) {
            TNM_SetStringSetting(L"Appearance.FontFamily", Trim(g_setEditBuf).c_str());
            WhTool_ModSettingsChanged();
        } else if (g_setEdit == SetEditCode(SET_TNM_ADAPTERNAME, -1)) {
            TNM_SetStringSetting(L"Network.AdapterName", Trim(g_setEditBuf).c_str());
            WhTool_ModSettingsChanged();
        } else if (g_setEdit == SetEditCode(SET_TNM_TEXTCOLOR, -1) || g_setEdit == SetEditCode(SET_TNM_DOWNCOLOR, -1) ||
                   g_setEdit == SetEditCode(SET_TNM_UPCOLOR, -1)) {
            const std::wstring t = Trim(g_setEditBuf);
            const std::wstring hex = NormalizeColorSetting(t);
            if (t.empty() || !hex.empty()) {
                PCWSTR key = g_setEdit == SetEditCode(SET_TNM_TEXTCOLOR, -1) ? L"Appearance.TextColor"
                              : (g_setEdit == SetEditCode(SET_TNM_DOWNCOLOR, -1) ? L"Appearance.DownloadColor" : L"Appearance.UploadColor");
                TNM_SetStringSetting(key, hex.c_str());
                WhTool_ModSettingsChanged();
            }
#endif
        } else {
            for (int i = 0; i < (int)p.capRules.size(); i++) {
                if (g_setEdit == SetEditCode(SET_RULE_LIMIT_TEXT, i)) {
                    p.capRules[i].limitGB = ClampInt(_wtoi(Trim(g_setEditBuf).c_str()), 0, 100000);
                    ApplyUiPrefs(p, true);
                } else if (g_setEdit == SetEditCode(SET_RULE_ADAPTER, i)) {
                    p.capRules[i].adapter = Trim(g_setEditBuf);
                    ApplyUiPrefs(p, true);
                }
            }
        }
    }
    g_setEdit = kEditNone;
    g_setEditBuf.clear();
}

static int SliderValueFromX(const SetRow& r, const RectF& hitRect, int x, REAL s) {
    REAL trackX = hitRect.X + 6.0f * s, trackW = std::max<REAL>(10.0f * s, hitRect.Width - 12.0f * s);
    float frac = ClampFloat(((REAL)x - trackX) / trackW, 0.0f, 1.0f);
    int step = std::max(1, r.step);
    int steps = std::max(1, (int)lround((double)(r.hi - r.lo) / (double)step));
    return ClampInt(r.lo + ClampInt((int)lround((double)frac * steps), 0, steps) * step, r.lo, r.hi);
}

static void SetSliderValue(UiPrefs& p, const SetRow& r, int v) {
    switch (r.target) {
        case SET_TEXT_SCALE: p.textScale = ClampInt(v, 85, 150); break;
        case SET_ANIM_SPEED: p.animSpeed = ClampInt(v, 50, 200); break;
        case SET_TOAST_SECONDS: p.toastSeconds = ClampInt(v, 1, 10); break;
        case SET_OPACITY: p.popupOpacity = ClampInt(v, 60, 100); break;
        case SET_MONTHLY_CAP: p.monthlyCapGB = ClampInt(v, 0, 200); break;
        case SET_RULE_LIMIT: if (r.rule >= 0 && r.rule < (int)p.capRules.size()) p.capRules[r.rule].limitGB = ClampInt(v, 0, 200); break;
        case SET_RULE_WARN: if (r.rule >= 0 && r.rule < (int)p.capRules.size()) p.capRules[r.rule].warnPct = ClampInt(v, 50, 99); break;
        default: break;
    }
}

// Re-enables adapters a data limit cut (netsh, same rights as cutting) on a helper thread.
static void RestoreBlockedAdaptersAsync(HWND hwnd) {
    if (ListBlockedAdapters().empty()) return;
    if (hwnd) TriggerToast(hwnd, L"Re-enabling adapters\u2026");
    std::thread([]() {
        std::vector<std::wstring> list = ListBlockedAdapters();
        std::vector<std::wstring> failed;
        for (const std::wstring& a : list) if (!SetAdapterAdminEnabled(a, true)) failed.push_back(a);
        SetBlockedAdapters(failed);
        HWND popup = g_hPopup.load();
        if (popup) {
            if (failed.empty()) PostToast(popup, L"Network adapters re-enabled", true);
            else PostToast(popup, L"Could not re-enable \u201C" + failed[0] + L"\u201D \u00B7 needs administrator rights", false, 6.0f);
        }
    }).detach();
}

// Round 16: pin and theme are no longer header icons; these helpers back the Settings rows.
static void TogglePinned(HWND hwnd) {
    bool next = !g_pinned.load();
    g_pinned.store(next);
    Wh_SetIntValue(L"Pinned", next ? 1 : 0);
    if (next) {
        // Pinned: topmost and immune to focus loss / outside-click dismissal.
        KillTimer(hwnd, IDT_POPUP_DISMISS);
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        TriggerToast(hwnd, L"Dashboard pinned on top");
    } else {
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        SetTimer(hwnd, IDT_POPUP_DISMISS, 150, nullptr);
        TriggerToast(hwnd, L"Dashboard unpinned");
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void CycleTheme(HWND hwnd) {
    Settings set = GetSettings();
    ThemeMode next = set.theme == ThemeMode::Auto ? ThemeMode::Dark : (set.theme == ThemeMode::Dark ? ThemeMode::Light : ThemeMode::Auto);
    SetLiveTheme(next);
    UpdatePopupAppearance(hwnd);
    TriggerToast(hwnd, next == ThemeMode::Dark ? L"Theme: Pitch Black" : (next == ThemeMode::Light ? L"Theme: Coffee White" : L"Theme: Follow Windows"));
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void HandleSettingsHit(HWND hwnd, const PopupLayout& L, const SettingsLayout& S, const SetHit& hit, int x) {
    if (hit.row < 0 || hit.row >= (int)S.rows.size()) return;
    const SetRow r = S.rows[hit.row];
    UiPrefs p = GetUiPrefs();
    auto commit = [&]() { ApplyUiPrefs(p, true); SyncGlobalHotkeys(); ApplyPopupOpacityNow(hwnd); StartPopupAnim(hwnd); };
    switch (r.target) {
        case SET_PIN: TogglePinned(hwnd); StartPopupAnim(hwnd); return;
        case SET_THEME: CycleTheme(hwnd); StartPopupAnim(hwnd); return;
        case SET_TEXT_SCALE: case SET_ANIM_SPEED: case SET_TOAST_SECONDS: case SET_OPACITY: case SET_MONTHLY_CAP: case SET_RULE_LIMIT: case SET_RULE_WARN: {
            if (r.disabled) return;
            SetSliderValue(p, r, SliderValueFromX(r, hit.r, x, L.s));
            commit();
            return;
        }
        case SET_W_KIND: {
            const int cur = ClampInt((int)GetSettings().kind, 0, kWidgetKindCount - 1);
            const int next = (cur + (hit.part == 1 ? kWidgetKindCount - 1 : 1)) % kWidgetKindCount;
            SetLiveKind((WidgetKind)next);
            StartPopupAnim(hwnd);
            return;
        }
        case SET_W_WIFI_TIP: p.wWifiTip = p.wWifiTip ? 0 : 1; commit(); return;
        case SET_HOTKEYS: p.hotkeys = p.hotkeys ? 0 : 1; commit(); return;
        case SET_SPIKE_TOAST: {
            const int cur = SpikeToastOptionIndex(p.spikeToastMB);
            const int next = (cur + (hit.part == 1 ? kSpikeToastOptionCount - 1 : 1)) % kSpikeToastOptionCount;
            p.spikeToastMB = kSpikeToastOptions[next];
            commit();
            return;
        }
        case SET_TEXT_QUALITY: p.textQuality = (p.textQuality + (hit.part == 1 ? 1 : -1) + 2) % 2; commit(); return;
        case SET_ANIM_ENABLED: p.animEnabled = p.animEnabled ? 0 : 1; commit(); return;
        case SET_ANIM_TABS: p.animTabs = p.animTabs ? 0 : 1; commit(); return;
        case SET_CAP_DESKTOP_NOTIFY: p.capDesktopNotify = p.capDesktopNotify ? 0 : 1; commit(); return;
        case SET_AUTO_DIM: {
            const int idx = OptionIndex(kAutoDimOptions, 4, p.autoDimSec);
            p.autoDimSec = kAutoDimOptions[(idx + (hit.part == 1 ? 3 : 1)) % 4];
            commit();
            if (HWND w = g_hWidget.load()) PostMessageW(w, APP_WM_SETTINGS, 0, 0);
            return;
        }
        case SET_PAUSE_METERED: p.pauseOnMetered = p.pauseOnMetered ? 0 : 1; commit(); return;
        case SET_PAUSE_BATTERY: p.pauseOnBattery = p.pauseOnBattery ? 0 : 1; commit(); return;
        case SET_BILLING_DAY: {
            const int idx = OptionIndex(kBillingDayOptions, 4, p.billingDay);
            p.billingDay = kBillingDayOptions[(idx + (hit.part == 1 ? 3 : 1)) % 4];
            commit();
            return;
        }
        case SET_NOTIFY_UPDATES: p.notifyUpdates = p.notifyUpdates ? 0 : 1; commit(); return;
        case SET_QUIET_ENABLED: p.quietEnabled = p.quietEnabled ? 0 : 1; commit(); return;
        case SET_QUIET_FROM: case SET_QUIET_TO: {
            const int idx = QuietTimeIndex(r.target == SET_QUIET_FROM ? p.quietStart : p.quietEnd);
            const int next = (idx + (hit.part == 1 ? 47 : 1)) % 48;
            if (r.target == SET_QUIET_FROM) p.quietStart = kQuietTimeOptions[next];
            else p.quietEnd = kQuietTimeOptions[next];
            commit();
            return;
        }
        case SET_DIAG_LOG: p.diagLog = p.diagLog ? 0 : 1; commit(); return;
        case SET_COPY_DIAG: {
            const std::wstring diag = BuildDiagnosticsText();
            if (CopyTextToClipboard(hwnd, diag)) TriggerToast(hwnd, L"Diagnostics copied to clipboard");
            else TriggerToast(hwnd, L"Could not copy diagnostics", false);
            return;
        }
        case SET_DATA_BACKUP: {
            std::wstring folder, name;
            if (ExportDataArchive(&folder, &name)) { DiagLog(L"backup archive saved: %ls", name.c_str()); TriggerToast(hwnd, L"Backup saved to Downloads\\" + name, true, 6.0f); }
            else { DiagLog(L"backup archive failed"); TriggerToast(hwnd, L"Nothing to back up yet or Downloads is not writable", false, 6.0f); }
            return;
        }
        case SET_DATA_RESTORE: {
            if (r.disabled) return;
            if (RestoreDataBackupAll()) { DiagLog(L"history restored from automatic backup"); TriggerToast(hwnd, L"History restored from automatic backup"); }
            else { DiagLog(L"backup restore failed"); TriggerToast(hwnd, L"Could not restore the backup", false, 6.0f); }
            return;
        }
#ifndef TNM_STANDALONE
        case SET_IMPORT_FROM_APP: {
            const std::wstring local = LocalAppDataDir();
            std::vector<std::wstring> cands;
            cands.push_back(WindhawkExchangeDir());
            if (!local.empty()) {
                cands.push_back(local + L"\\TrayNetworkMeter\\data");
                cands.push_back(local + L"\\TrayNetworkMeter");
            }
            const std::wstring dir = FindHistoryFolder(cands);
            const int imported = dir.empty() ? 0 : ImportHistoryFromFolder(dir);
            DiagLog(L"import from tray app: %ls (result=%d)", dir.empty() ? L"no folder" : dir.c_str(), imported);
            if (imported) {
                TriggerToast(hwnd, (imported == 3 ? L"History and app history imported from the tray app" : (imported & 1 ? L"History imported from the tray app" : L"App history imported from the tray app")), true, 6.0f);
                StartPopupAnim(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            } else {
                TriggerToast(hwnd, L"No history from the tray app found \u00B7 use Send history to Windhawk mod in the app first", false, 7.0f);
            }
            return;
        }
#else
        case SET_SEND_TO_MOD: {
            std::wstring dir;
            const int sent = SendHistoryToWindhawkStaging(&dir);
            DiagLog(L"stage history for Windhawk: %ls (result=%d)", dir.empty() ? L"failed" : dir.c_str(), sent);
            if (sent == 3) TriggerToast(hwnd, L"History staged for the Windhawk mod \u00B7 import it in the mod's Settings", true, 6.0f);
            else if (sent) TriggerToast(hwnd, L"Part of the history was staged \u00B7 import it in the mod's Settings", true, 6.0f);
            else TriggerToast(hwnd, L"No history to send yet", false, 6.0f);
            return;
        }
#endif
        case SET_START_TAB: p.startTab = (ClampInt(p.startTab, 0, 5) + (hit.part == 1 ? 5 : 1)) % 6; commit(); return;
        case SET_UPDATE_INTERVAL:
            p.updateIntervalMs = kUpdateIntervalOptions[(OptionIndex(kUpdateIntervalOptions, 5, p.updateIntervalMs) + (hit.part == 1 ? 4 : 1)) % 5];
            commit(); return;
        case SET_MIN_SHOW:
            p.minShowBps = kMinShowOptions[(OptionIndex(kMinShowOptions, 5, p.minShowBps) + (hit.part == 1 ? 4 : 1)) % 5];
            commit(); return;
        case SET_SPEED_CONNS:
            p.speedConnections = kSpeedConnOptions[(OptionIndex(kSpeedConnOptions, 4, p.speedConnections) + (hit.part == 1 ? 3 : 1)) % 4];
            commit(); return;
        case SET_BACKFILL:
            g_backfillRequest.store(true);
            WakeWorker();
            TriggerToast(hwnd, L"Reading Windows usage history\u2026", true, 6.0f);
            return;
        case SET_RESET_LOOK:
            p.textScale = 115; p.textQuality = 0; p.fontFamily.clear();
            p.animEnabled = 1; p.animTabs = 1; p.animSpeed = 100; p.toastSeconds = 3; p.popupOpacity = 100;
            p.wWifiTip = 1;
            SetLiveKind(WidgetKind::ValuesGraph);
            commit();
            TriggerToast(hwnd, L"Look and animation reset to defaults");
            return;
        case SET_ADD_RULE:
            if ((int)p.capRules.size() < kMaxCapRules) {
                p.capRules.push_back(CapRule{});
                commit();
                g_anim.targetScrollSettings = 100000.0f;
                ClampSettingsScroll(L);
            }
            return;
        case SET_RESTORE_NET:
            if (!r.disabled) RestoreBlockedAdaptersAsync(hwnd);
            return;
#ifndef TNM_STANDALONE
        case SET_OPEN_WINDHAWK:
            OpenWindhawkSettings();
            return;
#endif
        case SET_CHECK_UPDATE: {
            if (r.disabled) return;
#ifdef TNM_STANDALONE
            if (UpdateReadyToInstall()) {
                UpdateInstallReadyNow();
                InvalidateRect(hwnd, nullptr, FALSE);
                return;
            }
#endif
            bool openReady = false;
            UpdateButtonLabel(nullptr, &openReady);
            if (openReady) {
                UpdateOpenDownloaded();
            } else {
                UpdateRequestCheck(true);
                TriggerToast(hwnd, L"Checking for updates\u2026", true, 6.0f);
                StartPopupAnim(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return;
        }
        case SET_ABOUT_AUTHOR:
            ShellExecuteW(nullptr, L"open", L"https://github.com/Sid954", nullptr, nullptr, SW_SHOWNORMAL);
            return;
        case SET_ABOUT_GITHUB:
            ShellExecuteW(nullptr, L"open", L"https://github.com/Sid954/tray-network-meter", nullptr, nullptr, SW_SHOWNORMAL);
            return;
        case SET_UPDATE_NOTES: {
            const std::wstring notes = UpdateNotesText();
            if (!notes.empty() && CopyTextToClipboard(hwnd, notes)) TriggerToast(hwnd, L"Release notes copied");
            else if (!notes.empty()) TriggerToast(hwnd, L"Could not copy the release notes", false);
            return;
        }
        case SET_RULE_REMOVE:
            if (r.rule >= 0 && r.rule < (int)p.capRules.size()) {
                p.capRules.erase(p.capRules.begin() + r.rule);
                commit();
                ClampSettingsScroll(L);
            }
            return;
        case SET_RULE_PERIOD:
            if (r.rule >= 0 && r.rule < (int)p.capRules.size()) {
                p.capRules[r.rule].period = (ClampInt(p.capRules[r.rule].period, 0, 2) + (hit.part == 1 ? 2 : 1)) % 3;
                commit();
            }
            return;
        case SET_RULE_SCOPE:
            if (r.rule >= 0 && r.rule < (int)p.capRules.size()) {
                p.capRules[r.rule].scope = (ClampInt(p.capRules[r.rule].scope, 0, 1) + (hit.part == 1 ? 1 : -1) + 2) % 2;
                commit();
            }
            return;
        case SET_RULE_ACTION:
            if (r.rule >= 0 && r.rule < (int)p.capRules.size()) {
                p.capRules[r.rule].action = (ClampInt(p.capRules[r.rule].action, 0, 2) + (hit.part == 1 ? 2 : 1)) % 3;
                commit();
            }
            return;
#ifdef TNM_STANDALONE
        case SET_TNM_FONTFAMILY: case SET_TNM_ADAPTERNAME:
        case SET_TNM_TEXTCOLOR: case SET_TNM_DOWNCOLOR: case SET_TNM_UPCOLOR: {
            if (r.disabled) return;
            if (hit.part == 1) {
                PCWSTR key = r.target == SET_TNM_FONTFAMILY ? L"Appearance.FontFamily"
                              : (r.target == SET_TNM_ADAPTERNAME ? L"Network.AdapterName"
                              : (r.target == SET_TNM_TEXTCOLOR ? L"Appearance.TextColor"
                              : (r.target == SET_TNM_DOWNCOLOR ? L"Appearance.DownloadColor" : L"Appearance.UploadColor")));
                TNM_SetStringSetting(key, L"");
                CommitSettingsEdit(true);
                TNM_ApplySchemaChange(hwnd);
                return;
            }
            CommitSettingsEdit(false);
            g_setEdit = SetEditCode(r.target, r.rule);
            g_setEditBuf = r.value;
            g_anim.caretOn = true;
            StartPopupAnim(hwnd);
            return;
        }
        case SET_TNM_AUTOUPDATE: {
            const int nv = TNM_GetIntSettingValue(L"Updates.AutoUpdate") ? 0 : 1;
            TNM_SetIntSetting(L"Updates.AutoUpdate", nv);
            TNM_ApplySchemaChange(hwnd);
            TriggerToast(hwnd, nv ? L"Automatic updates on" : L"Automatic updates off", true);
            return;
        }
        case SET_TNM_SHOWPILL:
            TNM_ShowPill(g_hiddenByUser.load());
            return;
        case SET_TNM_AUTOSTART: {
            const bool next = !TNM_AutostartEnabled();
            TNM_SetAutostart(next);
            TriggerToast(hwnd, next ? L"Tray Network Meter will start with Windows" : L"Removed from Windows startup", next);
            StartPopupAnim(hwnd);
            return;
        }
        case SET_TNM_IMPORT: {
            std::wstring folder = TNM_PickFolder(hwnd, tnm::DefaultWindhawkStorageDir());
            if (folder.empty()) return;
            TNM_RequestImport(folder);
            WakeWorker();
            TriggerToast(hwnd, L"Importing Windhawk history\u2026", true, 6.0f);
            return;
        }
        case SET_TNM_POS: {
            const bool after = EqualsNoCase(TNM_GetStringSettingValue(L"Placement.Position"), L"afterTray");
            TNM_SetStringSetting(L"Placement.Position", after ? L"beforeTray" : L"afterTray");
            TNM_ApplySchemaChange(hwnd);
            return;
        }
        case SET_TNM_LAYOUT: {
            const bool stacked = EqualsNoCase(TNM_GetStringSettingValue(L"Widget.Layout"), L"stacked");
            TNM_SetStringSetting(L"Widget.Layout", stacked ? L"oneLine" : L"stacked");
            TNM_ApplySchemaChange(hwnd);
            return;
        }
        case SET_TNM_UNIT: {
            const bool bits = EqualsNoCase(TNM_GetStringSettingValue(L"Widget.SpeedUnit"), L"bits");
            TNM_SetStringSetting(L"Widget.SpeedUnit", bits ? L"bytes" : L"bits");
            TNM_ApplySchemaChange(hwnd);
            return;
        }
        case SET_TNM_DECIMALS: {
            const int cur = ClampInt(TNM_GetIntSettingValue(L"Widget.Decimals"), -1, 4);
            int next = cur + (hit.part == 1 ? -1 : 1);
            if (next > 4) next = -1;
            if (next < -1) next = 4;
            TNM_SetIntSetting(L"Widget.Decimals", next);
            TNM_ApplySchemaChange(hwnd);
            return;
        }
        case SET_TNM_INTERVAL: {
            const int cur = TNM_GetIntSettingValue(L"Widget.UpdateInterval");
            int idx = 0;
            for (int i = 0; i < 4; i++) if (cur >= kTnmIntervalOptions[i]) idx = i;
            idx = (idx + (hit.part == 1 ? 3 : 1)) % 4;
            TNM_SetIntSetting(L"Widget.UpdateInterval", kTnmIntervalOptions[idx]);
            TNM_ApplySchemaChange(hwnd);
            return;
        }
        case SET_TNM_THEME: {
            const std::wstring cur = TNM_GetStringSettingValue(L"Appearance.Theme");
            const bool autoT = EqualsNoCase(cur, L"auto"), dark = EqualsNoCase(cur, L"dark");
            // Cycle forward in the displayed order: Auto -> Pitch Black -> Coffee White -> Auto.
            const int c = autoT ? 0 : (dark ? 1 : 2);
            const int n = (c + (hit.part == 1 ? 2 : 1)) % 3;
            TNM_SetStringSetting(L"Appearance.Theme", n == 0 ? L"auto" : (n == 1 ? L"dark" : L"light"));
            TNM_ApplySchemaChange(hwnd);
            return;
        }
        case SET_TNM_ADAPTERMODE: {
            const std::wstring cur = TNM_GetStringSettingValue(L"Network.AdapterMode");
            const int c = EqualsNoCase(cur, L"auto") ? 0 : (EqualsNoCase(cur, L"all") ? 1 : 2);
            const int n = (c + (hit.part == 1 ? 2 : 1)) % 3;
            TNM_SetStringSetting(L"Network.AdapterMode", n == 0 ? L"auto" : (n == 1 ? L"all" : L"specific"));
            TNM_ApplySchemaChange(hwnd);
            return;
        }
        case SET_TNM_GAP: case SET_TNM_OFFX: case SET_TNM_OFFY: case SET_TNM_FONTSIZE: case SET_TNM_PADX:
        case SET_TNM_PADY: case SET_TNM_RADIUS: case SET_TNM_OPACITY: case SET_TNM_CAPGB: case SET_TNM_CAPWARN: {
            if (r.disabled) return;
            const int v = SliderValueFromX(r, hit.r, x, L.s);
            switch (r.target) {
                case SET_TNM_GAP: TNM_SetIntSetting(L"Placement.Gap", v); break;
                case SET_TNM_OFFX: TNM_SetIntSetting(L"Placement.OffsetX", v); break;
                case SET_TNM_OFFY: TNM_SetIntSetting(L"Placement.OffsetY", v); break;
                case SET_TNM_FONTSIZE: TNM_SetIntSetting(L"Widget.FontSize", v); break;
                case SET_TNM_PADX: TNM_SetIntSetting(L"Widget.PaddingX", v); break;
                case SET_TNM_PADY: TNM_SetIntSetting(L"Widget.PaddingY", v); break;
                case SET_TNM_RADIUS: TNM_SetIntSetting(L"Widget.CornerRadius", v); break;
                case SET_TNM_OPACITY: TNM_SetIntSetting(L"Widget.BackgroundOpacity", v); break;
                case SET_TNM_CAPGB:
                    TNM_SetIntSetting(L"History.MonthlyCapGB", v);
                    p.monthlyCapGB = -1;  // the config value is in force from now on
                    ApplyUiPrefs(p, true);
                    break;
                case SET_TNM_CAPWARN: TNM_SetIntSetting(L"History.CapWarnPercent", v); break;
                default: break;
            }
            TNM_ApplySchemaChange(hwnd);
            return;
        }
        case SET_TNM_SHOWDOWN: case SET_TNM_SHOWUP: case SET_TNM_BINARY: case SET_TNM_ARROWS:
        case SET_TNM_HIDEFS: case SET_TNM_TOOLTIP: case SET_TNM_STARTENABLED: case SET_TNM_EXCLVIRTUAL: {
            PCWSTR key = nullptr;
            switch (r.target) {
                case SET_TNM_SHOWDOWN: key = L"Widget.ShowDownload"; break;
                case SET_TNM_SHOWUP: key = L"Widget.ShowUpload"; break;
                case SET_TNM_BINARY: key = L"Widget.BinaryUnits"; break;
                case SET_TNM_ARROWS: key = L"Widget.ShowArrows"; break;
                case SET_TNM_HIDEFS: key = L"Behavior.HideFullscreen"; break;
                case SET_TNM_TOOLTIP: key = L"Behavior.ShowTooltip"; break;
                case SET_TNM_STARTENABLED: key = L"Behavior.StartEnabled"; break;
                case SET_TNM_EXCLVIRTUAL: key = L"Network.ExcludeVirtual"; break;
                default: break;
            }
            if (!key) return;
            int nv = TNM_GetIntSettingValue(key) ? 0 : 1;
            if (r.target == SET_TNM_STARTENABLED) {
                // "Show pill at launch": turning it on shows the pill now too; turning it off hides it now.
                Wh_SetIntValue(L"UI.PillHidden", nv ? 0 : 1);
            }
            TNM_SetIntSetting(key, nv);
            TNM_ApplySchemaChange(hwnd);
            return;
        }
#endif
        case SET_FONT: case SET_RULE_ADAPTER: case SET_MONTHLY_CAP_TEXT: case SET_RULE_LIMIT_TEXT: {
            if (r.disabled) return;
            if (hit.part == 1) {
                // clear button
                if (r.target == SET_FONT) p.fontFamily.clear();
                else if (r.target == SET_MONTHLY_CAP_TEXT) p.monthlyCapGB = 0;   // cleared = cap off
                else if (r.rule >= 0 && r.rule < (int)p.capRules.size()) {
                    if (r.target == SET_RULE_LIMIT_TEXT) p.capRules[r.rule].limitGB = 0;
                    else p.capRules[r.rule].adapter.clear();
                }
                CommitSettingsEdit(true);
                commit();
                return;
            }
            CommitSettingsEdit(false);
            g_setEdit = SetEditCode(r.target, r.rule);
            g_setEditBuf = r.value;
            g_anim.caretOn = true;
            StartPopupAnim(hwnd);
            return;
        }
        default: return;
    }
}

static void OpenSettingsPage(HWND hwnd) {
    g_showSettings = true;
    g_kbFocus = -1;
    g_setEdit = kEditNone; g_setEditBuf.clear();
    g_anim.settingsReveal = 0.0f; ResetSpring(AC_SETTINGS_REVEAL);
    g_anim.scrollSettings = 0.0f; g_anim.targetScrollSettings = 0.0f;
    g_setHoverRow = -1; g_setHoverPart = -1;
    ClampSettingsScroll(BuildPopupLayout(hwnd));
    StartPopupAnim(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void CloseSettingsPage(HWND hwnd) {
    CommitSettingsEdit(false);
    g_showSettings = false; g_setHoverRow = -1; g_setHoverPart = -1;
    g_kbFocus = -1;
    StartPopupAnim(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}

#ifdef TNM_STANDALONE
// Show/hide the taskbar pill from the Settings page or the tray icon menu. Hiding remembers
// UI.PillHidden; showing clears it and re-enables "Show pill at launch" when it was off.
void TNM_ShowPill(bool show) {
    if (show) {
        Wh_SetIntValue(L"UI.PillHidden", 0);
        if (TNM_GetIntSettingValue(L"Behavior.StartEnabled") == 0) TNM_SetIntSetting(L"Behavior.StartEnabled", 1);
    } else {
        Wh_SetIntValue(L"UI.PillHidden", 1);
        if (HWND w = g_hWidget.load()) ShowWindow(w, SW_HIDE);
        HideCustomTooltip();
        ClosePopupByUser();
    }
    WhTool_ModSettingsChanged();
}
#endif

