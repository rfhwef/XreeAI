#pragma once
#include <string>
#include <vector>
#include <map>
#include <functional>

struct HttpResp {
    int status = 0;
    std::string body;
    std::map<std::string, std::string> headers;
    std::string error;
    bool aborted = false;
    bool ok() const { return status >= 200 && status < 300; }
};

struct HttpReq {
    std::string method = "POST";
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    int connectTimeoutMs = 15000;
    int sendTimeoutMs = 30000;
    int receiveTimeoutMs = 60000;
};

HttpResp httpRequest(const HttpReq& req);
HttpResp httpRequestStream(const HttpReq& req, const std::function<bool(const char*, size_t)>& onData);
