#pragma once
#include "httpd.hpp"
#include "json.hpp"
#include "providers.hpp"
#include <string>
#include <vector>
#include <map>
#include <mutex>
#include <atomic>

struct ProviderCfg {
    std::string key;
    std::string base;   // override, empty = registry default
    std::string extra;  // e.g. cloudflare account id
    bool enabled = false;
};

struct Settings {
    std::vector<std::string> chain;
    double temperature = 0.7;
    int maxTokens = 2048;
    int requestTimeoutMs = 60000;
    std::string systemPrompt;
    bool useChain = true;
    bool webSearch = false;
    std::string searchProvider;
    std::string lastProvider;
    std::string lastModel;
    int apiPort = 8789;
    std::string apiHost = "127.0.0.1";
    std::string apiToken;
    bool autoStartServer = false;
};

struct ModelCacheEntry {
    int64_t at = 0;
    nlohmann::json models;  // array of ids
};

struct AppState {
    Settings settings;
    std::map<std::string, ProviderCfg> providers;
    std::vector<Provider> customProviders;  // user-added providers (OpenAI/Anthropic)
    std::mutex mtx;
    std::string dataDir;
    std::string configPath;
    int uiPort = 8788;
    HttpServer apiServer;
    std::map<std::string, ModelCacheEntry> modelCache;
    std::mutex cacheMtx;
};

void appInit(AppState& st, const std::string& dataDir);
void appSave(AppState& st);
nlohmann::json appStateJson(AppState& st);
ProviderCfg providerCfg(AppState& st, const std::string& id);

void uiRoutes(AppState& st, const HttpRequest& req, HttpResponse& resp);
void apiRoutes(AppState& st, const HttpRequest& req, HttpResponse& resp);

bool startApiServer(AppState& st, std::string& err);
void stopApiServer(AppState& st);
