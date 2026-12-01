#include "net.hpp"
#include "util.hpp"
#include <windows.h>
#include <winhttp.h>
#include <mutex>

#ifndef WINHTTP_OPTION_REDIRECT_POLICY
#define WINHTTP_OPTION_REDIRECT_POLICY 88
#endif
#ifndef WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS
#define WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS 2
#endif
#ifndef WINHTTP_OPTION_MAX_REDIRECTS
#define WINHTTP_OPTION_MAX_REDIRECTS 89
#endif

namespace {

struct Session {
    HINTERNET h = nullptr;
    Session() {
        h = WinHttpOpen(L"XreeAI/1.0 (Windows)", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (h) WinHttpSetTimeouts(h, 15000, 30000, 60000, 60000);
    }
    ~Session() {
        if (h) WinHttpCloseHandle(h);
    }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
};

std::mutex g_sessionMtx;
HINTERNET g_session = nullptr;

HINTERNET sharedSession() {
    std::lock_guard<std::mutex> lock(g_sessionMtx);
    if (!g_session) {
        g_session = WinHttpOpen(L"XreeAI/1.0 (Windows)", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    return g_session;
}

std::map<std::string, std::string> parseRawHeaders(const std::wstring& raw) {
    std::map<std::string, std::string> out;
    std::string s = narrow(raw);
    size_t pos = 0;
    bool first = true;
    while (pos < s.size()) {
        size_t eol = s.find("\r\n", pos);
        if (eol == std::string::npos) eol = s.size();
        std::string line = s.substr(pos, eol - pos);
        pos = eol + 2;
        if (first) { first = false; continue; }
        if (line.empty()) continue;
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string k = line.substr(0, colon);
        for (auto& c : k) c = (char)tolower((unsigned char)c);
        out[k] = trim(line.substr(colon + 1));
    }
    return out;
}

std::string winErr(const char* what) {
    DWORD e = GetLastError();
    return std::string(what) + " (WinHTTP error " + std::to_string(e) + ")";
}

}  // namespace

HttpResp httpRequestStream(const HttpReq& req, const std::function<bool(const char*, size_t)>& onData,
                           const HttpStartFn& onStart) {
    HttpResp resp;
    std::wstring wurl = widen(req.url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = (DWORD)-1;
    uc.dwHostNameLength = (DWORD)-1;
    uc.dwUrlPathLength = (DWORD)-1;
    uc.dwExtraInfoLength = (DWORD)-1;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) {
        resp.error = "invalid URL: " + req.url;
        return resp;
    }
    std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path(uc.lpszUrlPath, uc.dwUrlPathLength);
    if (uc.dwExtraInfoLength > 0) path.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    bool secure = uc.nScheme == INTERNET_SCHEME_HTTPS;
    std::wstring method = widen(req.method);

    HINTERNET session = sharedSession();
    if (!session) {
        resp.error = "WinHttpOpen failed";
        return resp;
    }

    HINTERNET conn = WinHttpConnect(session, host.c_str(), uc.nPort, 0);
    if (!conn) {
        resp.error = winErr("connect failed");
        return resp;
    }

    DWORD flags = secure ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET request = WinHttpOpenRequest(conn, method.c_str(), path.c_str(), nullptr,
                                           WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!request) {
        WinHttpCloseHandle(conn);
        resp.error = winErr("open request failed");
        return resp;
    }

    WinHttpSetTimeouts(request, req.connectTimeoutMs, req.sendTimeoutMs, req.receiveTimeoutMs,
                       req.receiveTimeoutMs);
    DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(request, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    DWORD maxRedir = 5;
    WinHttpSetOption(request, WINHTTP_OPTION_MAX_REDIRECTS, &maxRedir, sizeof(maxRedir));

    std::wstring headerBlock;
    bool hasAcceptEnc = false;
    for (auto& kv : req.headers) {
        headerBlock += widen(kv.first) + L": " + widen(kv.second) + L"\r\n";
        if (kv.first == "Accept-Encoding") hasAcceptEnc = true;
    }
    if (!hasAcceptEnc) headerBlock += L"Accept-Encoding: identity\r\n";

    BOOL sent = WinHttpSendRequest(
        request, headerBlock.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headerBlock.c_str(),
        headerBlock.empty() ? 0 : (DWORD)-1L, req.body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)req.body.data(),
        (DWORD)req.body.size(), (DWORD)req.body.size(), 0);
    if (!sent) {
        resp.error = winErr("send failed");
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(conn);
        return resp;
    }

    if (!WinHttpReceiveResponse(request, nullptr)) {
        resp.error = winErr("receive failed");
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(conn);
        return resp;
    }

    DWORD statusCode = 0;
    DWORD sz = sizeof(statusCode);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &sz, WINHTTP_NO_HEADER_INDEX);
    resp.status = (int)statusCode;

    DWORD rawSize = 0;
    WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX, nullptr,
                        &rawSize, WINHTTP_NO_HEADER_INDEX);
    if (rawSize > 0) {
        std::wstring raw(rawSize / sizeof(wchar_t), L'\0');
        if (WinHttpQueryHeaders(request, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX,
                                raw.data(), &rawSize, WINHTTP_NO_HEADER_INDEX)) {
            resp.headers = parseRawHeaders(raw);
        }
    }

    if (onStart && !onStart(resp.status, resp.headers)) {
        resp.aborted = true;
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(conn);
        return resp;
    }

    char buf[16384];
    while (true) {
        DWORD read = 0;
        if (!WinHttpReadData(request, buf, sizeof(buf), &read)) {
            if (resp.status == 0) resp.error = winErr("read failed");
            break;
        }
        if (read == 0) break;
        if (resp.body.size() < 32 * 1024 * 1024) resp.body.append(buf, read);
        if (onData && !onData(buf, read)) {
            resp.aborted = true;
            break;
        }
    }

    WinHttpCloseHandle(request);
    WinHttpCloseHandle(conn);
    return resp;
}

HttpResp httpRequest(const HttpReq& req) {
    return httpRequestStream(req, nullptr);
}
