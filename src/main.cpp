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
#include <cstring>
#include <cstdlib>
#include <thread>

namespace {

std::atomic<bool> g_quit{false};
HANDLE g_showEvent = nullptr;
std::string g_url;
AppState* g_state = nullptr;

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
constexpr int HOTKEY_OPEN = 1;

enum {
    ID_OPEN = 1,
    ID_QUIT = 2,
    ID_COPY_URL = 3,
    ID_AUTO = 10,
    ID_PROVIDER_BASE = 100,
    ID_TOGGLE_API = 20,
    ID_RUN_AT_LOGIN = 21,
};

void copyText(const std::wstring& text) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (h) {
        if (void* p = GlobalLock(h)) {
            memcpy(p, text.c_str(), bytes);
            GlobalUnlock(h);
            SetClipboardData(CF_UNICODETEXT, h);
        } else {
            GlobalFree(h);
        }
    }
    CloseClipboard();
}

struct PinItem {
    std::string id;
    std::string label;
};

std::vector<PinItem> pinItems() {
    std::vector<PinItem> out;
    if (!g_state) return out;
    std::vector<Provider> catalog;
    {
        std::lock_guard<std::mutex> lk(g_state->catalogMtx);
        catalog = g_state->catalog;
    }
    for (auto& p : catalog) {
        if (p.kind != "chat" && p.kind != "horde") continue;
        ProviderCfg cfg;
        {
            std::lock_guard<std::mutex> lk(g_state->mtx);
            auto it = g_state->providers.find(p.id);
            if (it == g_state->providers.end()) continue;
            cfg = it->second;
        }
        if (!cfg.enabled) continue;
        out.push_back({p.id, p.name});
        if (out.size() >= 12) break;
    }
    return out;
}

void applyPin(const std::string& id) {
    if (!g_state) return;
    std::string model;
    {
        std::lock_guard<std::mutex> lk(g_state->cacheMtx);
        auto it = g_state->modelCache.find(id);
        if (it != g_state->modelCache.end() && it->second.models.is_array() && !it->second.models.empty() &&
            it->second.models[0].is_string())
            model = it->second.models[0].get<std::string>();
    }
    {
        std::lock_guard<std::mutex> lk(g_state->mtx);
        g_state->settings.lastProvider = id;
        if (!model.empty()) g_state->settings.lastModel = model;
    }
    appSave(*g_state);
}

void toggleApiServer() {
    if (!g_state) return;
    if (g_state->apiServer.running()) {
        stopApiServer(*g_state);
    } else {
        std::string err;
        startApiServer(*g_state, err);
    }
}

LRESULT CALLBACK trayProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_HOTKEY && wp == HOTKEY_OPEN) {
        launchBrowser(g_url);
        return 0;
    }
    if (msg == WM_TRAY) {
        if (LOWORD(lp) == WM_LBUTTONUP) {
            launchBrowser(g_url);
        } else if (LOWORD(lp) == WM_RBUTTONUP) {
            POINT pt;
            GetCursorPos(&pt);
            HMENU m = CreatePopupMenu();
            AppendMenuW(m, MF_STRING, ID_OPEN, L"Open XreeAI");
            AppendMenuW(m, MF_STRING, ID_COPY_URL, L"Copy API base URL");
            AppendMenuW(m, MF_SEPARATOR, 0, nullptr);

            HMENU pins = CreatePopupMenu();
            std::string current;
            bool apiUp = g_state && g_state->apiServer.running();
            bool login = false;
            if (g_state) {
                std::lock_guard<std::mutex> lk(g_state->mtx);
                current = g_state->settings.lastProvider;
                login = g_state->settings.runAtLogin;
            }
            AppendMenuW(pins, MF_STRING | (current.empty() ? MF_CHECKED : 0), ID_AUTO, L"Auto (chain)");
            auto pinsList = pinItems();
            for (size_t i = 0; i < pinsList.size(); ++i) {
                UINT flags = MF_STRING | (current == pinsList[i].id ? MF_CHECKED : 0);
                AppendMenuW(pins, flags, ID_PROVIDER_BASE + (UINT)i, widen(pinsList[i].label).c_str());
            }
            AppendMenuW(m, MF_POPUP, (UINT_PTR)pins, L"Quick route");
            AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(m, MF_STRING | (apiUp ? MF_CHECKED : 0), ID_TOGGLE_API,
                        apiUp ? L"API server: running" : L"API server: stopped");
            AppendMenuW(m, MF_STRING | (login ? MF_CHECKED : 0), ID_RUN_AT_LOGIN, L"Start with Windows");
            AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(m, MF_STRING, ID_QUIT, L"Quit");

            SetForegroundWindow(h);
            int cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, nullptr);
            DestroyMenu(m);
            if (cmd == ID_OPEN) {
                launchBrowser(g_url);
            } else if (cmd == ID_QUIT) {
                g_quit = true;
                PostMessageW(h, WM_CLOSE, 0, 0);
            } else if (cmd == ID_COPY_URL && g_state) {
                std::string base;
                {
                    std::lock_guard<std::mutex> lk(g_state->mtx);
                    std::string host = g_state->settings.apiHost == "0.0.0.0" ? "127.0.0.1" : g_state->settings.apiHost;
                    base = "http://" + host + ":" + std::to_string(g_state->settings.apiPort) + "/v1";
                }
                copyText(widen(base));
            } else if (cmd == ID_AUTO) {
                if (g_state) {
                    std::lock_guard<std::mutex> lk(g_state->mtx);
                    g_state->settings.lastProvider.clear();
                }
                appSave(*g_state);
            } else if (cmd >= ID_PROVIDER_BASE && cmd < ID_PROVIDER_BASE + (int)pinsList.size()) {
                applyPin(pinsList[cmd - ID_PROVIDER_BASE].id);
            } else if (cmd == ID_TOGGLE_API) {
                toggleApiServer();
            } else if (cmd == ID_RUN_AT_LOGIN && g_state) {
                bool next;
                {
                    std::lock_guard<std::mutex> lk(g_state->mtx);
                    next = !g_state->settings.runAtLogin;
                    g_state->settings.runAtLogin = next;
                }
                setRunAtLogin(next);
                appSave(*g_state);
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
    RegisterHotKey(hwnd, HOTKEY_OPEN, MOD_CONTROL | MOD_ALT, 'X');

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = 1;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_TRAY;
    nid.hIcon = LoadIconW(nullptr, (LPCWSTR)IDI_APPLICATION);
    wcscpy_s(nid.szTip, L"XreeAI — Ctrl+Alt+X to open");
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
    UnregisterHotKey(hwnd, HOTKEY_OPEN);
    Shell_NotifyIconW(NIM_DELETE, &nid);
    HWND h = hwnd;
    if (IsWindow(h)) DestroyWindow(h);
}

// Stable per-data-directory token so a portable copy on a USB stick and an
// installed copy can run side by side.
std::string instanceKey(const std::string& dataDir) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : dataDir) {
        h ^= c;
        h *= 1099511628211ull;
    }
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)h);
    return buf;
}

}  // namespace

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(out, &mode)) SetConsoleMode(out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);

    bool headless = false;
    bool openBrowser = true;
    int uiPort = 8788;
    std::string dataDir = pathJoin(exeDir(), "data");
    if (const char* env = std::getenv("XREE_DATA"))
        if (*env) dataDir = env;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--headless") headless = true;
        else if (a == "--no-browser") openBrowser = false;
        else if (a == "--portable") dataDir = pathJoin(exeDir(), "data");
        else if ((a == "--data" || a == "-d") && i + 1 < argc) dataDir = argv[++i];
        else if (a == "--port" && i + 1 < argc) {
            int p = std::atoi(argv[++i]);
            if (p > 0 && p < 65535) uiPort = p;
        }
        else if (a == "--dump-catalog") {
            nlohmann::json provs = nlohmann::json::array();
            for (auto& p : providerRegistry())
                provs.push_back(nlohmann::json{{"id", p.id},
                                              {"name", p.name},
                                              {"base", p.base},
                                              {"auth", p.auth},
                                              {"kind", p.kind},
                                              {"keysUrl", p.keysUrl},
                                              {"keyless", p.keyless},
                                              {"note", p.note},
                                              {"api", p.api}});
            std::printf("%s\n",
                        nlohmann::json{{"schema", 1},
                                       {"updated", nowIso().substr(0, 10)},
                                       {"providers", provs}}
                            .dump(2)
                            .c_str());
            return 0;
        } else if (a == "--version" || a == "-v") {
            std::printf("XreeAI %s\n", XREE_VERSION);
            return 0;
        }
    }
    if (GetEnvironmentVariableW(L"XREE_NO_BROWSER", nullptr, 0) != 0) openBrowser = false;

    std::string key = instanceKey(dataDir);
    std::wstring mutexName = widen("XreeAI.SingleInstance." + key);
    std::wstring eventName = widen("XreeAI.Show." + key);
    HANDLE instMutex = CreateMutexW(nullptr, TRUE, mutexName.c_str());
    if (instMutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        // Another instance owns this data dir: ask it to surface its window, then leave.
        HANDLE ev = OpenEventW(EVENT_MODIFY_STATE, FALSE, eventName.c_str());
        if (ev) {
            SetEvent(ev);
            CloseHandle(ev);
        }
        CloseHandle(instMutex);
        return 0;
    }
    g_showEvent = CreateEventW(nullptr, FALSE, FALSE, eventName.c_str());

    netInit();
    AppState st;
    g_state = &st;
    appInit(st, dataDir);

    HttpServer ui;
    int port = uiPort;
    for (; port < uiPort + 100 && port < 65535; ++port) {
        if (ui.start(port, [&st](const HttpRequest& rq, HttpResponse& rs) { uiRoutes(st, rq, rs); })) break;
    }
    if (!ui.running()) {
        std::printf("XreeAI: could not bind a UI port in %d-%d\n", uiPort, uiPort + 99);
        return 1;
    }
    st.uiPort = port;

    std::string apiErr;
    bool apiUp = false;
    if (st.settings.autoStartServer || headless) apiUp = startApiServer(st, apiErr);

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
    if (headless)
        std::printf("  \x1b[2mHeadless — no tray, no browser. Close this window to quit.\x1b[0m\n\n");
    else
        std::printf("  \x1b[2mTray: Ctrl+Alt+X opens the UI. Close this window to quit.\x1b[0m\n\n");

    if (openBrowser && !headless) launchBrowser(url);

    std::thread tray;
    if (!headless) tray = std::thread(trayThread);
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
