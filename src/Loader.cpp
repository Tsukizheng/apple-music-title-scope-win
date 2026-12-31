// TitleScope Standalone Companion Loader for Windows Apple Music
// Triggered automatically by Windows Task Scheduler on AppleMusic.exe launch (EventID 201),
// or run directly with --inject-now to attach to an already-running AppleMusic.exe.

#include <windows.h>
#include <appmodel.h>
#include <tlhelp32.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kTargetExe[] = L"AppleMusic.exe";
constexpr wchar_t kDllName[] = L"title-scope.dll";
constexpr wchar_t kPackagePrefix[] = L"AppleInc.AppleMusicWin_";

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring GetLoaderLogPath() {
    wchar_t buf[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", buf, MAX_PATH) > 0) {
        std::wstring dir = std::wstring(buf) + L"\\TitleScope";
        CreateDirectoryW(dir.c_str(), nullptr);
        return dir + L"\\loader.log";
    }
    return L"";
}

void LogLoader(const std::wstring& msg) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t ts[32] = {};
    swprintf_s(ts, L"%02u:%02u:%02u.%03u ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    std::wstring line = std::wstring(ts) + L"[TitleScope][Loader] " + msg + L"\n";
    OutputDebugStringW(line.c_str());

    std::wstring logPath = GetLoaderLogPath();
    if (!logPath.empty()) {
        std::ofstream out(std::filesystem::path(logPath), std::ios::binary | std::ios::app);
        if (out) {
            std::string u8 = WideToUtf8(line);
            out.write(u8.data(), static_cast<std::streamsize>(u8.size()));
        }
    }
}

bool EqualsIgnoreCase(const std::wstring& a, const std::wstring& b) {
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

bool IsAppleMusicProcess(HANDLE hProc, std::wstring& outFamily) {
    UINT32 len = 0;
    LONG rc = GetPackageFamilyName(hProc, &len, nullptr);
    if (rc != ERROR_INSUFFICIENT_BUFFER || len == 0) {
        outFamily = L"(err=" + std::to_wstring(rc) + L")";
        return false;
    }
    std::wstring family(len, L'\0');
    rc = GetPackageFamilyName(hProc, &len, family.data());
    if (rc != ERROR_SUCCESS) {
        outFamily = L"(err2=" + std::to_wstring(rc) + L")";
        return false;
    }
    while (!family.empty() && family.back() == L'\0') family.pop_back();
    outFamily = family;
    return family.rfind(kPackagePrefix, 0) == 0;
}

bool IsModuleAlreadyLoaded(DWORD pid, const wchar_t* moduleName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W me{};
    me.dwSize = sizeof(me);
    bool found = false;
    if (Module32FirstW(snap, &me)) {
        do {
            if (EqualsIgnoreCase(me.szModule, moduleName)) {
                found = true;
                break;
            }
        } while (Module32NextW(snap, &me));
    }
    CloseHandle(snap);
    return found;
}

std::vector<DWORD> FindAppleMusicPids() {
    std::vector<DWORD> pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return pids;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (EqualsIgnoreCase(pe.szExeFile, kTargetExe)) {
                pids.push_back(pe.th32ProcessID);
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return pids;
}

bool InjectIntoProcess(DWORD pid, const std::wstring& dllPath) {
    if (IsModuleAlreadyLoaded(pid, kDllName)) {
        LogLoader(L"DLL already loaded in PID " + std::to_wstring(pid));
        return true;
    }

    constexpr DWORD kAccess = PROCESS_CREATE_THREAD | PROCESS_QUERY_INFORMATION |
                              PROCESS_VM_OPERATION | PROCESS_VM_WRITE | PROCESS_VM_READ;
    HANDLE hProc = OpenProcess(kAccess, FALSE, pid);
    if (!hProc) {
        LogLoader(L"OpenProcess failed for PID " + std::to_wstring(pid) +
                  L", err=" + std::to_wstring(GetLastError()));
        return false;
    }

    std::wstring family;
    if (!IsAppleMusicProcess(hProc, family)) {
        LogLoader(L"PID " + std::to_wstring(pid) + L" skipped, family=" + family);
        CloseHandle(hProc);
        return false;
    }

    const SIZE_T bytes = (dllPath.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(hProc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!remote) {
        LogLoader(L"VirtualAllocEx failed, err=" + std::to_wstring(GetLastError()));
        CloseHandle(hProc);
        return false;
    }

    if (!WriteProcessMemory(hProc, remote, dllPath.c_str(), bytes, nullptr)) {
        LogLoader(L"WriteProcessMemory failed, err=" + std::to_wstring(GetLastError()));
        VirtualFreeEx(hProc, remote, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return false;
    }

    auto loadLibrary = reinterpret_cast<LPTHREAD_START_ROUTINE>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW"));
    HANDLE hThread = CreateRemoteThread(hProc, nullptr, 0, loadLibrary, remote, 0, nullptr);
    if (!hThread) {
        LogLoader(L"CreateRemoteThread failed, err=" + std::to_wstring(GetLastError()));
        VirtualFreeEx(hProc, remote, 0, MEM_RELEASE);
        CloseHandle(hProc);
        return false;
    }

    DWORD wait = WaitForSingleObject(hThread, 20000);
    DWORD exitCode = 0;
    if (wait == WAIT_OBJECT_0) {
        GetExitCodeThread(hThread, &exitCode);
        VirtualFreeEx(hProc, remote, 0, MEM_RELEASE);
    }
    CloseHandle(hThread);
    CloseHandle(hProc);

    if (wait == WAIT_OBJECT_0 && exitCode != 0) {
        LogLoader(L"Successfully injected into AppleMusic.exe PID " + std::to_wstring(pid));
        return true;
    }
    LogLoader(L"LoadLibraryW returned 0 (or timed out) in PID " + std::to_wstring(pid) +
              L", wait=" + std::to_wstring(wait) + L", dll=" + dllPath);
    return false;
}

std::wstring GetDllPathNextToSelf() {
    wchar_t exePath[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) == 0) return L"";
    std::filesystem::path dir = std::filesystem::path(exePath).parent_path();
    return (dir / kDllName).wstring();
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR lpCmdLine, int) {
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\TitleScopeAppleMusicLoaderMutex");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex);
        return 0;
    }

    std::wstring dllPath = GetDllPathNextToSelf();
    LogLoader(L"Loader started. dll=" + dllPath + L", args=" + (lpCmdLine ? lpCmdLine : L""));

    if (dllPath.empty() || !std::filesystem::exists(dllPath)) {
        LogLoader(L"Missing DLL: " + dllPath);
        if (mutex) CloseHandle(mutex);
        return 2;
    }

    bool injectNow = lpCmdLine && wcsstr(lpCmdLine, L"--inject-now") != nullptr;
    int maxAttempts = injectNow ? 5 : 30;

    bool injectedAny = false;
    for (int attempt = 0; attempt < maxAttempts; ++attempt) {
        auto pids = FindAppleMusicPids();
        for (DWORD pid : pids) {
            if (InjectIntoProcess(pid, dllPath)) {
                injectedAny = true;
            }
        }
        if (injectedAny) break;
        Sleep(500);
    }

    if (!injectedAny) {
        LogLoader(L"No AppleMusic.exe injected after " + std::to_wstring(maxAttempts) + L" attempts.");
    }

    if (mutex) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return injectedAny ? 0 : 1;
}
