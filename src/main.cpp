#include "app.hpp"
#include "httpd.hpp"
#include "util.hpp"
#include "web_ui.hpp"
#include <windows.h>
#include <shellapi.h>
#include <chrono>
#include <cstdio>
#include <thread>

namespace {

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

}  // namespace

int main() {
    SetConsoleOutputCP(CP_UTF8);
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(out, &mode)) SetConsoleMode(out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);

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

    for (;;) std::this_thread::sleep_for(std::chrono::seconds(3600));
    return 0;
}
