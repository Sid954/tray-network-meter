// ===========================================================================
// Tray Network Meter - portable self-extracting launcher
// ===========================================================================
// Build with packaging\make_portable.ps1. The payload is embedded as RT_RCDATA resources
// (ids 101 = TrayNetworkMeter.exe, 102 = LICENSE, 103 = README.txt).
//
// Running TrayNetworkMeter-<version>-Portable.exe creates "<own folder>\<own name>\" next
// to itself, writes the payload files plus the empty "portable" marker (so the app keeps its
// data in .\data) and starts TrayNetworkMeter.exe. Running the same launcher again asks a running
// copy from that folder to exit, updates the program files in place, leaves .\data
// untouched and starts the app again.
#include <windows.h>
#include <shellapi.h>
#include <string>

static bool WriteResource(HINSTANCE inst, int id, const std::wstring& path) {
    HRSRC res = FindResourceW(inst, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
    if (!res) return false;
    const DWORD size = SizeofResource(inst, res);
    HGLOBAL h = LoadResource(inst, res);
    const void* data = h ? LockResource(h) : nullptr;
    if (!data && size > 0) return false;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = size == 0 ? TRUE : WriteFile(f, data, size, &written, nullptr);
    CloseHandle(f);
    return ok && written == size;
}

static void Fail(const std::wstring& what, const std::wstring& detail) {
    const std::wstring msg = what + L"\n\n" + detail;
    MessageBoxW(nullptr, msg.c_str(), L"Tray Network Meter Portable", MB_ICONERROR | MB_OK);
}

// True when the file is locked by a running process (a running exe cannot be overwritten).
static bool FileInUse(const std::wstring& path) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) { CloseHandle(h); return false; }
    const DWORD err = GetLastError();
    return err == ERROR_SHARING_VIOLATION || err == ERROR_ACCESS_DENIED || err == ERROR_LOCK_VIOLATION;
}

// Ask a running copy (started from this portable folder) to exit through its exit event and
// wait for the exe to be writable again. Leaves an unrelated install alone: only called when
// our own extracted exe is locked.
static bool WaitForRunningCopyToExit(const std::wstring& appExe) {
    if (!FileInUse(appExe)) return true;
    HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"Local\\TrayNetworkMeter-exit");
    if (ev) {
        SetEvent(ev);
        CloseHandle(ev);
    }
    for (int i = 0; i < 60; i++) {   // up to ~12 s
        Sleep(200);
        if (!FileInUse(appExe)) return true;
    }
    return false;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    wchar_t exe[MAX_PATH * 2] = {};
    const DWORD len = GetModuleFileNameW(nullptr, exe, ARRAYSIZE(exe));
    if (len == 0 || len >= ARRAYSIZE(exe)) {
        Fail(L"Could not locate this file.", L"Tray Network Meter Portable cannot continue.");
        return 1;
    }
    const std::wstring self(exe, len);
    const size_t slash = self.find_last_of(L"\\/");
    const std::wstring dir = slash == std::wstring::npos ? std::wstring() : self.substr(0, slash);
    const std::wstring file = slash == std::wstring::npos ? self : self.substr(slash + 1);
    size_t dot = file.find_last_of(L'.');
    if (dot == std::wstring::npos) dot = file.size();
    std::wstring stem = file.substr(0, dot);
    if (stem.empty()) stem = L"TrayNetworkMeter-Portable";

    // Optional "--update <folder>" (used by the in-app updater): extract into the folder of the
    // portable copy that is being updated instead of "<own folder>\<own stem>".
    std::wstring updateTarget;
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        if (argv) {
            for (int i = 1; i + 1 < argc; i++) {
                if (wcscmp(argv[i], L"--update") == 0) updateTarget = argv[i + 1];
            }
            LocalFree(argv);
        }
        while (!updateTarget.empty() && (updateTarget.back() == L'\\' || updateTarget.back() == L'/')) updateTarget.pop_back();
        // Never extract to a drive root ("C:") or a too-short relative name - use the normal target.
        if (updateTarget.size() <= 2) updateTarget.clear();
    }
    const std::wstring target = !updateTarget.empty() ? updateTarget : (dir.empty() ? std::wstring() : dir + L"\\") + stem;

    if (!CreateDirectoryW(target.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        Fail(L"Could not create the portable folder:", target +
             L"\n\nMove this file to a folder you can write to (for example your Downloads or "
             L"Documents folder, or a USB drive) and run it again.");
        return 1;
    }

    const std::wstring appExe = target + L"\\TrayNetworkMeter.exe";
    if (!WaitForRunningCopyToExit(appExe)) {
        Fail(L"A running Tray Network Meter copy did not exit in time.", target +
             L"\n\nExit Tray Network Meter (right-click its pill and choose Exit), then run this file again.");
        return 1;
    }
    bool ok = WriteResource(inst, 101, appExe);
    if (ok) ok = WriteResource(inst, 102, target + L"\\LICENSE.txt");
    if (ok) ok = WriteResource(inst, 103, target + L"\\README.txt");
    // The "portable" marker must exist before the app starts: it switches the data folder
    // to <exe folder>\data.
    if (ok) {
        HANDLE h = CreateFileW((target + L"\\portable").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) ok = false;
        else CloseHandle(h);
    }
    if (!ok) {
        Fail(L"Could not extract Tray Network Meter into:", target +
             L"\n\nClose any running copy of Tray Network Meter and make sure the folder is "
             L"writable, then run this file again.");
        return 1;
    }

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    // Remember this launcher's path so the in-app updater can replace it in place next time.
    std::wstring cmd = L"\"" + appExe + L"\" --launcher \"" + self + L"\"";
    if (!CreateProcessW(appExe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, target.c_str(), &si, &pi)) {
        Fail(L"Tray Network Meter was extracted but could not be started:", appExe);
        return 1;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}
