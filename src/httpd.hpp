#pragma once
#include <string>
#include <map>
#include <functional>
#include <atomic>
#include <thread>
#include <mutex>
#include <vector>
#include <memory>
#include <cstdint>

struct HttpRequest {
    std::string method;
    std::string path;
    std::string query;
    std::string remote;
    std::map<std::string, std::string> headers;
    std::string body;
    std::string param(const std::string& k) const;
    std::string header(const std::string& k) const;
};

class HttpResponse {
public:
    explicit HttpResponse(uintptr_t sock);
    ~HttpResponse();
    void setHeader(const std::string& k, const std::string& v);
    void send(int status, const std::string& contentType, const std::string& body);
    void sendJson(int status, const std::string& json);
    void beginStream(int status, const std::string& contentType);
    bool writeRaw(const std::string& data);
    void end();
    bool finished() const { return finished_; }
    bool started() const { return started_; }
    bool streaming() const { return started_ && !finished_; }

private:
    bool writeAll(const char* data, size_t n);
    uintptr_t sock_;
    std::string extraHeaders_;
    bool started_ = false;
    bool finished_ = false;
};

using HttpHandler = std::function<void(const HttpRequest&, HttpResponse&)>;

class HttpServer {
public:
    HttpServer() = default;
    ~HttpServer();
    bool start(int port, HttpHandler handler, const std::string& bindHost = "127.0.0.1", int backlog = 64);
    void stop();
    bool running() const { return running_; }
    int port() const { return port_; }

private:
    struct Worker {
        std::thread t;
        std::shared_ptr<std::atomic<bool>> done;
    };
    void acceptLoop();
    void serveClient(uintptr_t sock);
    void reapWorkersLocked();
    std::atomic<bool> running_{false};
    uintptr_t listenSock_ = (uintptr_t)-1;
    int port_ = 0;
    HttpHandler handler_;
    std::thread acceptThread_;
    std::atomic<int> active_{0};
    std::mutex workersMtx_;
    std::vector<Worker> workers_;
};

void netInit();
