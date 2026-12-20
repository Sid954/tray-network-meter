// ---------------------------------------------------------------------------
// Round 11: keyboard navigation. Tab / Shift+Tab move a focus ring over the controls
// of the current view (or the settings rows), Enter / Space press the focused control
// through the normal click path, Left / Right adjust a focused slider. Mouse clicks
// clear the focus.
// ---------------------------------------------------------------------------
struct KbTarget { HitId hit = HIT_NONE; int setHit = -1; RectF r; };
static int g_kbFocus = -1;   // index into CollectKbTargets(), -1 = none

static void HandlePopupClick(HWND hwnd, int x, int y);
static void HandleSettingsHit(HWND hwnd, const PopupLayout& L, const SettingsLayout& S, const SetHit& hit, int x);
static int SliderValueFromX(const SetRow& r, const RectF& hitRect, int x, REAL s);

static bool IntersectRectF(const RectF& a, const RectF& b, RectF* out) {
    const REAL x0 = std::max(a.X, b.X), y0 = std::max(a.Y, b.Y);
    const REAL x1 = std::min(a.GetRight(), b.GetRight()), y1 = std::min(a.GetBottom(), b.GetBottom());
    if (x1 - x0 < 4.0f || y1 - y0 < 4.0f) return false;
    *out = RectF(x0, y0, x1 - x0, y1 - y0);
    return true;
}

static std::vector<KbTarget> CollectKbTargets(const PopupLayout& L, const SettingsLayout* S) {
    std::vector<KbTarget> t;
    auto add = [&](HitId hit, const RectF& r) {
        if (r.Width > 1.0f && r.Height > 1.0f) t.push_back(KbTarget{hit, -1, r});
    };
    // Round 18 focus order: header icon buttons (Pin, Pause, Settings, Close), then the tab strip,
    // then the footer's adapter select. Theme stays in the Settings page.
    add(HIT_PIN, L.pinBtn);
    add(HIT_PAUSE, L.pauseBtn);
    add(HIT_SETTINGS, L.settingsBtn);
    add(HIT_CLOSE, L.closeBtn);
    add(HIT_SOURCE, L.sourcePill);
    for (int i = 0; i < kPopupTabCount; i++) add(i == 4 ? HIT_TAB_4 : (HitId)(HIT_TAB_0 + i), L.tabs[i]);
    if (g_showSettings) {
        add(HIT_RESET, L.setBackBtn);
        add(HIT_NONE, L.setSearch);
        const std::wstring& searchShown = g_setEdit == kEditSearch ? g_setEditBuf : g_setSearch;
        if (!searchShown.empty()) add(HIT_NONE, L.setSearchClear);
        if (S) {
            for (int i = 0; i < (int)S->hits.size(); i++) {
                const SetHit& h = S->hits[i];
                if (h.part != 0 || h.row < 0 || h.row >= (int)S->rows.size()) continue;
                if (S->rows[(size_t)h.row].disabled) continue;
                t.push_back(KbTarget{HIT_NONE, i, h.r});
            }
        }
        return t;
    }
    add(HIT_EXPORT, L.exportBtn);
    add(HIT_RESET, L.resetBtn);
    if (g_tab == PopupTab::Today) {
        for (int i = 0; i < kTodayRangeCount; i++) add(kTodayRangeHits[i], L.todayRange[i]);
        add(HIT_TODAY_SUB_0, L.todaySub0);
        add(HIT_TODAY_SUB_1, L.todaySub1);
        add(HIT_NONE, L.todayPlot);   // Enter pins / unpins a bucket
    } else if (g_tab == PopupTab::Apps) {
        if (L.showGrantBanner && !L.grantNeedsRelogon) add(HIT_APP_GRANT, L.grantBtn);
        if (L.hasInspector) {
            add(HIT_APP_INSP_CLOSE, L.appInspClose);
            add(HIT_APP_TREND_7, L.appTrend[0]);
            add(HIT_APP_TREND_30, L.appTrend[1]);
        }
        for (int i = 0; i < 3; i++) add((HitId)(HIT_APP_FLT_0 + i), L.appFilters[i]);
        for (int i = 0; i < 4; i++) add((HitId)(HIT_APP_TF_0 + i), L.appTfs[i]);
        for (int i = 0; i < 4; i++) if (L.appLims[i].Width > 0) add((HitId)(HIT_APP_LIM_0 + i), L.appLims[i]);
        add(HIT_APP_SORT_NAME, L.appColName);
        add(HIT_APP_SORT_DOWN, L.appColDown);
        add(HIT_APP_SORT_UP, L.appColUp);
        add(HIT_APP_SORT_TOTAL, L.appColTotal);
    } else if (g_tab == PopupTab::Daily) {
        for (int i = 0; i < 4; i++) add((HitId)(HIT_DAILY_7 + i), L.dailyRange[i]);
        add(HIT_DAILY_SUB_0, L.dailySub0);
        add(HIT_DAILY_SUB_1, L.dailySub1);
    } else if (g_tab == PopupTab::Monthly) {
        add(HIT_MONTHLY_SUB_0, L.monthlySub0);
        add(HIT_MONTHLY_SUB_1, L.monthlySub1);
        if (g_monthlySubView == 1) {
            add(HIT_MONTHLY_PREV, L.monthlyPrev);
            add(HIT_MONTHLY_NEXT, L.monthlyNext);
        }
    } else {
        add(HIT_SPEED_SUB_0, L.speedSub0);
        add(HIT_SPEED_SUB_1, L.speedSub1);
        add(HIT_SPEED_SUB_2, L.speedSub2);
        add(HIT_SPEED_RUN, L.speedRunBtn);
        add(HIT_SPEED_ALL, L.speedAllBtn);
        add(HIT_SPEED_PING, L.speedPingBtn);
        add(HIT_SPEED_CONN_L, L.speedConnL);
        add(HIT_SPEED_CONN_R, L.speedConnR);
        if (g_speedSubView == 2) add(HIT_SPEED_HIST_CLEAR, L.speedHistClear);
        add(HIT_SPEED_SHARE, L.speedShareBtn);
    }
    return t;
}

static void DrawKbFocusRing(Graphics& g, const PopupLayout& L, const Palette& pal) {
    if (g_kbFocus < 0) return;
    SettingsLayout S;
    const SettingsLayout* Sp = nullptr;
    if (g_showSettings) { S = BuildSettingsLayout(L, GetUiPrefs(), g_anim.scrollSettings); Sp = &S; }
    std::vector<KbTarget> t = CollectKbTargets(L, Sp);
    if (g_kbFocus >= (int)t.size()) return;
    RectF r = t[(size_t)g_kbFocus].r;
    if (Sp) {
        RectF clipped;
        if (!IntersectRectF(r, Sp->view, &clipped)) return;   // scrolled out of the list
        r = clipped;
    }
    const REAL s = L.s;
    // Round 16 focus ring: 2px accent outline, offset 2px, 6px radius.
    StrokeRoundRect(g, r.X - 2.0f * s, r.Y - 2.0f * s, r.Width + 4.0f * s, r.Height + 4.0f * s, 6.0f * s,
                    WithAlpha(pal.accent, 235), std::max((REAL)1.5f, 2.0f * s));
}

static void KbMoveFocus(HWND hwnd, int dir) {
    PopupLayout L = BuildPopupLayout(hwnd);
    SettingsLayout S;
    const SettingsLayout* Sp = nullptr;
    if (g_showSettings) { S = BuildSettingsLayout(L, GetUiPrefs(), g_anim.scrollSettings); Sp = &S; }
    std::vector<KbTarget> t = CollectKbTargets(L, Sp);
    if (t.empty()) { g_kbFocus = -1; return; }
    const int n = (int)t.size();
    if (g_kbFocus < 0 || g_kbFocus >= n) g_kbFocus = dir >= 0 ? 0 : n - 1;
    else g_kbFocus = ((g_kbFocus + dir) % n + n) % n;
    if (Sp) {
        // Scroll the settings list so the focused row is fully visible.
        const KbTarget& tg = t[(size_t)g_kbFocus];
        if (tg.setHit >= 0 && tg.setHit < (int)Sp->hits.size()) {
            const SetHit& h = Sp->hits[(size_t)tg.setHit];
            if (h.row >= 0 && h.row < (int)S.y.size()) {
                const float rowY = S.y[(size_t)h.row], rowH = S.h[(size_t)h.row];
                const float maxScroll = std::max(0.0f, S.contentH - S.view.Height);
                float want = g_anim.targetScrollSettings;
                if (rowY + rowH + 8.0f > want + S.view.Height) want = rowY + rowH + 14.0f - S.view.Height;
                else if (rowY - 8.0f < want) want = std::max(0.0f, rowY - 14.0f);
                g_anim.targetScrollSettings = ClampFloat(want, 0.0f, maxScroll);
            }
        }
    }
    StartPopupAnim(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void KbActivateFocus(HWND hwnd) {
    if (g_kbFocus < 0) return;
    PopupLayout L = BuildPopupLayout(hwnd);
    SettingsLayout S;
    const SettingsLayout* Sp = nullptr;
    if (g_showSettings) { S = BuildSettingsLayout(L, GetUiPrefs(), g_anim.scrollSettings); Sp = &S; }
    std::vector<KbTarget> t = CollectKbTargets(L, Sp);
    if (g_kbFocus >= (int)t.size()) { g_kbFocus = -1; return; }
    const KbTarget& tg = t[(size_t)g_kbFocus];
    if (tg.setHit >= 0 && Sp) {
        if (tg.setHit >= (int)Sp->hits.size()) return;
        const SetHit& h = Sp->hits[(size_t)tg.setHit];
        // Sliders are adjusted with Left / Right; pressing them would jump the value to the click point.
        if (h.part == 0 && h.row >= 0 && h.row < (int)Sp->rows.size() && Sp->rows[(size_t)h.row].ctl == CTL_SLIDER) return;
    }
    const int cx = (int)lroundf(tg.r.X + tg.r.Width * 0.5f);
    const int cy = (int)lroundf(tg.r.Y + tg.r.Height * 0.5f);
    HandlePopupClick(hwnd, cx, cy);
    StartPopupAnim(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}

static bool KbNudgeSlider(HWND hwnd, int dir) {
    if (!g_showSettings || g_kbFocus < 0) return false;
    PopupLayout L = BuildPopupLayout(hwnd);
    SettingsLayout S = BuildSettingsLayout(L, GetUiPrefs(), g_anim.scrollSettings);
    std::vector<KbTarget> t = CollectKbTargets(L, &S);
    if (g_kbFocus >= (int)t.size()) return false;
    const KbTarget& tg = t[(size_t)g_kbFocus];
    if (tg.setHit < 0 || tg.setHit >= (int)S.hits.size()) return false;
    const SetHit& h = S.hits[(size_t)tg.setHit];
    if (h.part != 0 || h.row < 0 || h.row >= (int)S.rows.size()) return false;
    const SetRow& r = S.rows[(size_t)h.row];
    if (r.ctl != CTL_SLIDER || r.disabled) return false;
    const REAL trackX = h.r.X + 6.0f * L.s, trackW = std::max<REAL>(10.0f * L.s, h.r.Width - 12.0f * L.s);
    const int cur = SliderValueFromX(r, h.r, (int)lroundf(trackX + trackW * ClampFloat(r.frac, 0.0f, 1.0f)), L.s);
    const int step = std::max(1, r.step);
    const int nextVal = ClampInt(cur + dir * step, r.lo, r.hi);
    if (nextVal == cur) return true;
    const int nx = (int)lroundf(trackX + trackW * (float)(nextVal - r.lo) / (float)std::max(1, r.hi - r.lo));
    HandleSettingsHit(hwnd, L, S, h, nx);
    StartPopupAnim(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
    return true;
}

