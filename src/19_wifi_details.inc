// ===========================================================================
// Round 8: Wi-Fi details for the hover tooltip
// ===========================================================================
// wlanapi.dll is loaded on demand (GetProcAddress) so the mod has no link-time dependency
// on it. Everything shown is read from the current connection: SSID, band from the BSS
// center frequency, negotiated link speed and signal quality.
struct WifiInfo {
    bool valid = false;
    std::wstring ssid;
    uint32_t centerKhz = 0;
    uint32_t linkMbps = 0;   // max(rx, tx) link speed in Mbps
    int signalPct = -1;      // 0..100
    int rssi = 0;
};

static std::wstring WifiBandName(uint32_t centerKhz) {
    if (centerKhz >= 5925000u && centerKhz <= 7125000u) return L"6 GHz";
    if (centerKhz >= 4900000u && centerKhz < 5925000u) return L"5 GHz";
    if (centerKhz >= 2400000u && centerKhz < 2500000u) return L"2.4 GHz";
    return L"";
}

static uint32_t WifiLinkMbps(uint32_t rxKbps, uint32_t txKbps) {
    const uint32_t kbps = std::max(rxKbps, txKbps);
    return kbps >= 1000u ? (kbps + 500u) / 1000u : 0u;
}

static bool WifiSignalWeak(int pct) { return pct >= 0 && pct < 40; }

// "HomeNet  ·  5 GHz  ·  866 Mbps  ·  72%"
static std::wstring WifiDetailLine(const WifiInfo& w) {
    if (!w.valid) return L"";
    std::wstring line = w.ssid.empty() ? L"Connected" : w.ssid;
    const std::wstring band = WifiBandName(w.centerKhz);
    if (!band.empty()) line += L"  \u00B7  " + band;
    if (w.linkMbps > 0) line += L"  \u00B7  " + std::to_wstring(w.linkMbps) + L" Mbps";
    if (w.signalPct >= 0) line += L"  \u00B7  " + std::to_wstring(w.signalPct) + L"%";
    return line;
}

typedef DWORD(WINAPI* WlanOpenHandleFn)(DWORD, PVOID, PDWORD, PHANDLE);
typedef DWORD(WINAPI* WlanCloseHandleFn)(HANDLE, PVOID);
typedef DWORD(WINAPI* WlanEnumInterfacesFn)(HANDLE, PVOID, PWLAN_INTERFACE_INFO_LIST*);
typedef DWORD(WINAPI* WlanQueryInterfaceFn)(HANDLE, const GUID*, WLAN_INTF_OPCODE, PVOID, PDWORD, PVOID*, PWLAN_OPCODE_VALUE_TYPE);
typedef DWORD(WINAPI* WlanGetNetworkBssListFn)(HANDLE, const GUID*, const PDOT11_SSID, DOT11_BSS_TYPE, WINBOOL, PVOID, PWLAN_BSS_LIST*);
typedef VOID(WINAPI* WlanFreeMemoryFn)(PVOID);

static WifiInfo QueryWifiInfo() {
    WifiInfo out;
    HMODULE mod = LoadLibraryW(L"wlanapi.dll");
    if (!mod) return out;
    auto pOpen = (WlanOpenHandleFn)(void*)GetProcAddress(mod, "WlanOpenHandle");
    auto pClose = (WlanCloseHandleFn)(void*)GetProcAddress(mod, "WlanCloseHandle");
    auto pEnum = (WlanEnumInterfacesFn)(void*)GetProcAddress(mod, "WlanEnumInterfaces");
    auto pQuery = (WlanQueryInterfaceFn)(void*)GetProcAddress(mod, "WlanQueryInterface");
    auto pBss = (WlanGetNetworkBssListFn)(void*)GetProcAddress(mod, "WlanGetNetworkBssList");
    auto pFree = (WlanFreeMemoryFn)(void*)GetProcAddress(mod, "WlanFreeMemory");
    if (!pOpen || !pClose || !pEnum || !pQuery || !pFree) { FreeLibrary(mod); return out; }
    HANDLE client = nullptr;
    DWORD negotiated = 0;
    if (pOpen(2, nullptr, &negotiated, &client) == ERROR_SUCCESS && client) {
        PWLAN_INTERFACE_INFO_LIST list = nullptr;
        if (pEnum(client, nullptr, &list) == ERROR_SUCCESS && list) {
            for (DWORD i = 0; i < list->dwNumberOfItems && !out.valid; i++) {
                const WLAN_INTERFACE_INFO& ii = list->InterfaceInfo[i];
                if (ii.isState != wlan_interface_state_connected) continue;
                DWORD size = sizeof(WLAN_CONNECTION_ATTRIBUTES);
                PVOID data = nullptr;
                if (pQuery(client, &ii.InterfaceGuid, wlan_intf_opcode_current_connection, nullptr, &size, &data, nullptr) != ERROR_SUCCESS || !data) continue;
                if (size >= sizeof(WLAN_CONNECTION_ATTRIBUTES)) {
                    const WLAN_CONNECTION_ATTRIBUTES* ca = (const WLAN_CONNECTION_ATTRIBUTES*)data;
                    if (ca->isState == wlan_interface_state_connected) {
                        const WLAN_ASSOCIATION_ATTRIBUTES& a = ca->wlanAssociationAttributes;
                        out.valid = true;
                        int n = (int)a.dot11Ssid.uSSIDLength;
                        if (n > (int)sizeof(a.dot11Ssid.ucSSID)) n = (int)sizeof(a.dot11Ssid.ucSSID);
                        for (int k = 0; k < n; k++) {
                            const wchar_t ch = (wchar_t)a.dot11Ssid.ucSSID[k];
                            if (ch >= 32) out.ssid.push_back(ch);
                        }
                        out.signalPct = (int)a.wlanSignalQuality;
                        out.linkMbps = WifiLinkMbps(a.ulRxRate, a.ulTxRate);
                        if (pBss) {
                            PWLAN_BSS_LIST bss = nullptr;
                            if (pBss(client, &ii.InterfaceGuid, nullptr, dot11_BSS_type_any, FALSE, nullptr, &bss) == ERROR_SUCCESS && bss) {
                                for (DWORD b = 0; b < bss->dwNumberOfItems; b++) {
                                    const WLAN_BSS_ENTRY& e = bss->wlanBssEntries[b];
                                    const int en = (int)e.dot11Ssid.uSSIDLength;
                                    if (en != n || (n > 0 && memcmp(e.dot11Ssid.ucSSID, a.dot11Ssid.ucSSID, (size_t)n) != 0)) continue;
                                    out.centerKhz = e.ulChCenterFrequency;
                                    out.rssi = e.lRssi;
                                    break;
                                }
                                pFree(bss);
                            }
                        }
                    }
                }
                pFree(data);
            }
            pFree(list);
        }
        pClose(client, nullptr);
    }
    FreeLibrary(mod);
    return out;
}

// Two-second cache: the tooltip fade repaints every 16 ms and must not re-query WLAN each frame.
static WifiInfo WifiInfoCached() {
    static ULONGLONG cachedAt = 0;
    static WifiInfo cached;
    const ULONGLONG now = GetTickCount64();
    if (cachedAt != 0 && now >= cachedAt && now - cachedAt < 2000) return cached;
    cachedAt = now;
    cached = (g_widgetWifiTipA.load() && GetSettings().showTooltip) ? QueryWifiInfo() : WifiInfo{};
    return cached;
}

