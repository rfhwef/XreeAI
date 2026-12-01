#include "httpd.hpp"
#include "util.hpp"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <cstring>
#include <mutex>
#include <cstdio>

namespace {

std::atomic<bool> g_wsa{false};

std::string urlDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int hi = hex(s[i + 1]), lo = hex(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out += (char)(hi * 16 + lo);
                i += 2;
                continue;
            }
        }
        if (s[i] == '+') out += ' ';
        else out += s[i];
    }
    return out;
}

std::map<std::string, std::string> parseQuery(const std::string& q) {
    std::map<std::string, std::string> out;
    size_t pos = 0;
    while (pos < q.size()) {
        size_t amp = q.find('&', pos);
        std::string pair = q.substr(pos, amp == std::string::npos ? std::string::npos : amp - pos);
        size_t eq = pair.find('=');
        if (eq != std::string::npos)
            out[urlDecode(pair.substr(0, eq))] = urlDecode(pair.substr(eq + 1));
        else if (!pair.empty())
            out[urlDecode(pair)] = "";
        if (amp == std::string::npos) break;
        pos = amp + 1;
    }
    return out;
}

const char* reasonPhrase(int status) {
    switch (status) {
        case 200: return "OK";
        case 201: return "Created";
        case 204: return "No Content";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 413: return "Payload Too Large";
        case 422: return "Unprocessable Entity";
        case 429: return "Too Many Requests";
        case 500: return "Internal Server Error";
        case 502: return "Bad Gateway";
        case 503: return "Service Unavailable";
        default: return "OK";
    }
}

std::string httpDate() {
    char buf[64];
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    gmtime_s(&tm, &t);
    strftime(buf, sizeof(buf), "%a, %d %b %Y %H:%M:%S GMT", &tm);
    return buf;
}

}  // namespace

void netInit() {
    bool expected = false;
    if (g_wsa.compare_exchange_strong(expected, true)) {
        WSADATA d;
        WSAStartup(MAKEWORD(2, 2), &d);
    }
}

std::string HttpRequest::param(const std::string& k) const {
    auto m = parseQuery(query);
    auto it = m.find(k);
    return it == m.end() ? "" : it->second;
}

std::string HttpRequest::header(const std::string& k) const {
    std::string key = k;
    for (auto& c : key) c = (char)tolower((unsigned char)c);
    auto it = headers.find(key);
    return it == headers.end() ? "" : it->second;
}

HttpResponse::HttpResponse(uintptr_t sock) : sock_(sock) {}

HttpResponse::~HttpResponse() {
    if (!finished_ && sock_ != (uintptr_t)-1) {
        ::closesocket((SOCKET)sock_);
        sock_ = (uintptr_t)-1;
    }
}

void HttpResponse::setHeader(const std::string& k, const std::string& v) {
    extraHeaders_ += k + ": " + v + "\r\n";
}

bool HttpResponse::writeAll(const char* data, size_t n) {
    size_t sent = 0;
    while (sent < n) {
        int chunk = (int)((n - sent) > 65536 ? 65536 : (n - sent));
        int r = ::send((SOCKET)sock_, data + sent, chunk, 0);
        if (r <= 0) return false;
        sent += (size_t)r;
    }
    return true;
}

void HttpResponse::send(int status, const std::string& contentType, const std::string& body) {
    if (started_ || finished_) return;
    started_ = true;
    finished_ = true;
    std::string head = "HTTP/1.1 " + std::to_string(status) + " " + reasonPhrase(status) + "\r\n";
    head += "Date: " + httpDate() + "\r\n";
    head += "Server: XreeAI\r\n";
    if (!contentType.empty()) head += "Content-Type: " + contentType + "\r\n";
    head += extraHeaders_;
    head += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    head += "Connection: close\r\n\r\n";
    if (!writeAll(head.data(), head.size())) {
        ::closesocket((SOCKET)sock_);
        sock_ = (uintptr_t)-1;
        return;
    }
    writeAll(body.data(), body.size());
    ::shutdown((SOCKET)sock_, SD_SEND);
    ::closesocket((SOCKET)sock_);
    sock_ = (uintptr_t)-1;
}

void HttpResponse::sendJson(int status, const std::string& json) {
    if (extraHeaders_.find("Access-Control-Allow-Origin") == std::string::npos)
        setHeader("Access-Control-Allow-Origin", "*");
    send(status, "application/json; charset=utf-8", json);
}

void HttpResponse::beginStream(int status, const std::string& contentType) {
    if (started_ || finished_) return;
    started_ = true;
    std::string head = "HTTP/1.1 " + std::to_string(status) + " " + reasonPhrase(status) + "\r\n";
    head += "Date: " + httpDate() + "\r\n";
    head += "Server: XreeAI\r\n";
    head += "Content-Type: " + contentType + "\r\n";
    head += "Cache-Control: no-cache\r\n";
    head += "X-Accel-Buffering: no\r\n";
    head += extraHeaders_;
    head += "Connection: close\r\n\r\n";
    writeAll(head.data(), head.size());
}

bool HttpResponse::writeRaw(const std::string& data) {
    if (finished_ || sock_ == (uintptr_t)-1) return false;
    return writeAll(data.data(), data.size());
}

void HttpResponse::end() {
    if (finished_) return;
    finished_ = true;
    if (sock_ != (uintptr_t)-1) {
        ::shutdown((SOCKET)sock_, SD_SEND);
        ::closesocket((SOCKET)sock_);
        sock_ = (uintptr_t)-1;
    }
}

HttpServer::~HttpServer() {
    stop();
}

bool HttpServer::start(int port, HttpHandler handler, const std::string& bindHost, int backlog) {
    if (running_) return false;
    handler_ = std::move(handler);
    netInit();
    SOCKET s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return false;
    BOOL yes = TRUE;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&yes, sizeof(yes));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons((u_short)port);
    addr.sin_addr.s_addr = inet_addr(bindHost == "0.0.0.0" ? "0.0.0.0" : bindHost.c_str());
    if (addr.sin_addr.s_addr == INADDR_NONE) addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::bind(s, (sockaddr*)&addr, sizeof(addr)) != 0) {
        ::closesocket(s);
        return false;
    }
    if (::listen(s, backlog) != 0) {
        ::closesocket(s);
        return false;
    }
    listenSock_ = (uintptr_t)s;
    port_ = port;
    running_ = true;
    acceptThread_ = std::thread([this] { acceptLoop(); });
    return true;
}

void HttpServer::stop() {
    if (!running_ && listenSock_ == (uintptr_t)-1) return;
    running_ = false;
    if (listenSock_ != (uintptr_t)-1) {
        ::closesocket((SOCKET)listenSock_);
        listenSock_ = (uintptr_t)-1;
    }
    if (acceptThread_.joinable()) acceptThread_.join();
}

void HttpServer::acceptLoop() {
    while (running_) {
        sockaddr_in peer{};
        int plen = sizeof(peer);
        SOCKET c = ::accept((SOCKET)listenSock_, (sockaddr*)&peer, &plen);
        if (c == INVALID_SOCKET) {
            if (!running_) break;
            continue;
        }
        if (active_.load() > 128) {
            const char* busy = "HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\n\r\n";
            ::send(c, busy, (int)strlen(busy), 0);
            ::closesocket(c);
            continue;
        }
        active_++;
        std::thread([this, c, peer] {
            serveClient((uintptr_t)c);
            active_--;
        }).detach();
    }
}

void HttpServer::serveClient(uintptr_t sockRaw) {
    SOCKET s = (SOCKET)sockRaw;
    DWORD rcv = 30000, snd = 60000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&rcv, sizeof(rcv));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&snd, sizeof(snd));

    std::string buf;
    buf.reserve(8192);
    char tmp[8192];
    size_t headerEnd = std::string::npos;

    while ((headerEnd = buf.find("\r\n\r\n")) == std::string::npos) {
        int r = ::recv(s, tmp, sizeof(tmp), 0);
        if (r <= 0) {
            ::closesocket(s);
            return;
        }
        buf.append(tmp, (size_t)r);
        if (buf.size() > 256 * 1024) {
            ::closesocket(s);
            return;
        }
    }

    HttpRequest req;
    size_t lineEnd = buf.find("\r\n");
    std::string reqLine = buf.substr(0, lineEnd);
    {
        size_t sp1 = reqLine.find(' ');
        size_t sp2 = reqLine.find(' ', sp1 + 1);
        if (sp1 == std::string::npos || sp2 == std::string::npos) {
            ::closesocket(s);
            return;
        }
        req.method = reqLine.substr(0, sp1);
        std::string target = reqLine.substr(sp1 + 1, sp2 - sp1 - 1);
        size_t qm = target.find('?');
        if (qm != std::string::npos) {
            req.path = urlDecode(target.substr(0, qm));
            req.query = target.substr(qm + 1);
        } else {
            req.path = urlDecode(target);
        }
    }

    size_t pos = lineEnd + 2;
    while (pos < headerEnd) {
        size_t eol = buf.find("\r\n", pos);
        if (eol == std::string::npos || eol > headerEnd) break;
        std::string line = buf.substr(pos, eol - pos);
        size_t colon = line.find(':');
        if (colon != std::string::npos) {
            std::string k = line.substr(0, colon);
            for (auto& c : k) c = (char)tolower((unsigned char)c);
            req.headers[k] = trim(line.substr(colon + 1));
        }
        pos = eol + 2;
    }

    {
        sockaddr_in peerAddr{};
        int pl = sizeof(peerAddr);
        if (getpeername(s, (sockaddr*)&peerAddr, &pl) == 0) req.remote = inet_ntoa(peerAddr.sin_addr);
        else req.remote = "0.0.0.0";
    }

    std::string body = buf.substr(headerEnd + 4);
    size_t contentLen = 0;
    auto clIt = req.headers.find("content-length");
    if (clIt != req.headers.end()) {
        try {
            contentLen = (size_t)std::stoull(clIt->second);
        } catch (...) {
            contentLen = 0;
        }
    }
    if (contentLen > 64 * 1024 * 1024) {
        const char* tooBig = "HTTP/1.1 413 Payload Too Large\r\nConnection: close\r\n\r\n";
        ::send(s, tooBig, (int)strlen(tooBig), 0);
        ::closesocket(s);
        return;
    }
    if (req.headers.count("expect") && body.size() < contentLen) {
        const char* cont = "HTTP/1.1 100 Continue\r\n\r\n";
        ::send(s, cont, (int)strlen(cont), 0);
    }
    while (body.size() < contentLen) {
        int r = ::recv(s, tmp, (int)((contentLen - body.size()) > sizeof(tmp) ? sizeof(tmp) : (contentLen - body.size())), 0);
        if (r <= 0) break;
        body.append(tmp, (size_t)r);
    }
    body = body.substr(0, contentLen);
    req.body = std::move(body);

    HttpResponse resp(sockRaw);
    try {
        if (handler_) handler_(req, resp);
    } catch (const std::exception& e) {
        resp.setHeader("Access-Control-Allow-Origin", "*");
        resp.sendJson(500, std::string("{\"error\":\"") + e.what() + "\"}");
    } catch (...) {
        resp.setHeader("Access-Control-Allow-Origin", "*");
        resp.sendJson(500, "{\"error\":\"internal server error\"}");
    }
    if (!resp.finished()) resp.send(204, "", "");
}
