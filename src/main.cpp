#include "app.hpp"
#include "httpd.hpp"
#include "util.hpp"
#include "web_ui.hpp"
#include <windows.h>
#include <shellapi.h>
#include <atomic>
#include <string>
#include <chrono>
#include <cstdio>
#include <thread>

namespace {

std::atomic<bool> g_quit{false};
HANDLE g_showEvent = nullptr;
std::string g_url;

bool launchBrowser(const std::string& url) {
    const wchar_t* exes[] = {
        L"C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe",
        L"C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe",
        L"C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe",
        L"C:\\Program Files (x86)\\Google\\Chrome\\Application\\chrome.exe",
    };
    std::wstring params = L"--app=" + widen(url);
    for (auto exe : exes) {
        if (GetFileAttributesW(exe) == INVALID_FILE_ATTRIBUTES) continue;
        HINSTANCE r = ShellExecuteW(nullptr, L"open", exe, params.c_str(), nullptr, SW_SHOWNORMAL);
        if ((intptr_t)r > 32) return true;
    }
    HINSTANCE r = ShellExecuteW(nullptr, L"open", widen(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return (intptr_t)r > 32;
}

constexpr UINT WM_TRAY = WM_APP + 1;

LRESULT CALLBACK trayProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_TRAY) {
        if (LOWORD(lp) == WM_LBUTTONUP) {
            launchBrowser(g_url);
        } else if (LOWORD(lp) == WM_RBUTTONUP) {
            POINT pt;
            GetCursorPos(&pt);
            HMENU m = CreatePopupMenu();
            AppendMenuW(m, MF_STRING, 1, L"Open XreeAI");
            AppendMenuW(m, MF_STRING, 2, L"Quit");
            SetForegroundWindow(h);
            int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, nullptr);
            DestroyMenu(m);
            if (cmd == 1) {
                launchBrowser(g_url);
            } else if (cmd == 2) {
                g_quit = true;
                PostMessageW(h, WM_CLOSE, 0, 0);
            }
        }
        return 0;
    }
    if (msg == WM_CLOSE) {
        DestroyWindow(h);
        return 0;
    }
    if (msg == WM_DESTROY) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void trayThread() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = trayProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"XreeTrayWnd";
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, L"XreeTrayWnd", L"XreeAI", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
    if (!hwnd) return;

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = LoadIconW(nullptr, (LPCWSTR)IDI_APPLICATION);
    wcscpy_s(nid.szTip, L"XreeAI — multi-provider router");
    Shell_NotifyIconW(NIM_ADD, &nid);

    while (!g_quit) {
        DWORD w = MsgWaitForMultipleObjects(1, &g_showEvent, FALSE, 500, QS_ALLINPUT);
        if (w == WAIT_OBJECT_0 && !g_quit) launchBrowser(g_url);
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    Shell_NotifyIconW(NIM_DELETE, &nid);
    HWND h = hwnd;
    if (IsWindow(h)) DestroyWindow(h);
}

}  // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(out, &mode)) SetConsoleMode(out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);

    HANDLE instMutex = CreateMutexW(nullptr, TRUE, L"XreeAI.SingleInstance");
    if (instMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        // Another instance owns the tray: ask it to surface its window, then leave.
        HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"XreeAI.Show");
        if (ev) {
            SetEvent(ev);
            CloseHandle(ev);
        }
        CloseHandle(instMutex);
        return 0;
    }
    g_showEvent = CreateEventW(nullptr, FALSE, FALSE, L"XreeAI.Show");

    netInit();
    AppState st;
    appInit(st, pathJoin(exeDir(), "data"));

    HttpServer ui;
    int port = 8788;
    for (; port < 8888; ++port) {
        if (ui.start(port, [&st](const HttpRequest& rq, HttpResponse& rs) { uiRoutes(st, rq, rs); })) break;
    }
    if (!ui.running()) {
        std::printf("XreeAI: could not bind a UI port in 8788-8887\n");
        return 1;
    }
    st.uiPort = port;

    std::string apiErr;
    bool apiUp = false;
    if (st.settings.autoStartServer) apiUp = startApiServer(st, apiErr);

    std::string url = "http://127.0.0.1:" + std::to_string(port) + "/";
    g_url = url;

    std::printf("\n");
    std::printf("  \x1b[1m\x1b[38;5;69mX\x1b[38;5;105mr\x1b[38;5;135meeAI\x1b[0m  \x1b[2mv%s\x1b[0m  multi-provider router\n", XREE_VERSION);
    std::printf("  \x1b[2m----------------------------------------------\x1b[0m\n");
    std::printf("  UI   \x1b[36m%s\x1b[0m\n", url.c_str());
    if (apiUp)
        std::printf("  API  \x1b[36mhttp://%s:%d/v1\x1b[0m  (OpenAI + Anthropic)\n",
                    st.settings.apiHost == "0.0.0.0" ? "0.0.0.0" : "127.0.0.1", st.settings.apiPort);
    else
        std::printf("  API  \x1b[2mstopped — start it in the Server tab\x1b[0m\n");
    std::printf("  Data \x1b[2m%s\\config.json\x1b[0m\n", st.dataDir.c_str());
    if (!apiErr.empty()) std::printf("  \x1b[31mAPI: %s\x1b[0m\n", apiErr.c_str());
    std::printf("  \x1b[2mClose this window to quit.\x1b[0m\n\n");

    if (GetEnvironmentVariableW(L"XREE_NO_BROWSER", nullptr, 0) == 0) launchBrowser(url);

    std::thread tray(trayThread);
    while (!g_quit) std::this_thread::sleep_for(std::chrono::milliseconds(300));

    stopApiServer(st);
    ui.stop();
    if (tray.joinable()) tray.join();
    if (g_showEvent) CloseHandle(g_showEvent);
    if (instMutex) {
        ReleaseMutex(instMutex);
        CloseHandle(instMutex);
    }
    return 0;
}
