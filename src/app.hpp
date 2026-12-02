#pragma once
#include "httpd.hpp"
#include "json.hpp"
#include "providers.hpp"
#include <string>
#include <vector>
#include <map>
#include <deque>
#include <mutex>
#include <atomic>

struct ProviderCfg {
    std::string key;               // primary key
    std::vector<std::string> keys; // additional keys, rotated per attempt
    std::string base;   // override, empty = registry default
    std::string extra;  // e.g. cloudflare account id
    bool enabled = false;
};

struct QuotaCfg {
    int dailyReq = 0;       // 0 = unlimited
    int dailyTokens = 0;
    int monthlyReq = 0;
    int monthlyTokens = 0;
};

// A named bearer token handed to one LAN client, with an optional per-day request cap.
struct ClientKey {
    std::string label;
    int dailyReq = 0;  // 0 = unlimited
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
    bool visionFallback = true;  // route image inputs to vision-capable models
    bool runAtLogin = false;
    bool autoUpdate = true;      // replace the exe with a newer release at startup
    bool catalogFeed = true;     // pull the live provider/model catalog feed
    bool responseCache = false;  // reuse identical non-stream chat completions for 10 min
    bool toolShim = true;        // coerce text-embedded/malformed tool calls to real tool_calls
    bool contextReroute = true;  // retry context-overflow rejections on a long-context provider
    bool semanticCache = false;  // reuse near-duplicate prompts, not just byte-identical ones
    double semanticThreshold = 0.92;  // Jaccard similarity needed for a semantic hit
    bool requestLog = true;      // append a rotating JSONL request log to the data dir
    int dailyTokenBudget = 0;    // 0 = off; global token ceiling per UTC day across all providers
    std::map<std::string, QuotaCfg> quotas;               // per-provider caps, empty = unlimited
    std::map<std::string, std::vector<std::string>> profiles;  // named chains, select by xree/<name>
    std::map<std::string, ClientKey> clientKeys;         // token -> LAN client
};

struct ModelCacheEntry {
    int64_t at = 0;
    nlohmann::json models;  // array of ids
};

struct ProviderStat {
    int ok = 0;
    int fail = 0;
    int consecFail = 0;
    int64_t lastFailAt = 0;
    double emaMs = 0;  // exponential moving average of success latency
    std::string lastError;
};

struct UsageEvent {
    int64_t ts = 0;
    std::string kind;  // chat | embeddings | image | speech
    std::string provider;
    std::string model;
    std::string error;
    int status = 0;
    int latencyMs = 0;
    int ttftMs = 0;    // time to first token, non-stream completions use 0
    int inTokens = 0;
    int outTokens = 0;
};

struct QuotaCounter {
    std::string day;    // YYYY-MM-DD UTC the day counters belong to
    std::string month;  // YYYY-MM UTC the month counters belong to
    int dayReq = 0, dayTokens = 0;
    int monthReq = 0, monthTokens = 0;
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

    std::map<std::string, ProviderStat> stats;
    std::map<std::string, int64_t> cooldownUntil;  // provider -> epoch ms; guarded by statMtx
    std::map<std::string, size_t> keyCursor;       // provider -> next key slot; guarded by statMtx
    std::mutex statMtx;

    struct CacheEntry {
        int64_t expires = 0;
        std::string body;
    };
    std::map<size_t, CacheEntry> respCache;  // guarded by cacheMtx

    std::deque<UsageEvent> usage;  // most recent first
    std::map<std::string, int> usageToday;  // provider -> requests today
    std::string usageDay;                   // YYYY-MM-DD the counters belong to
    int64_t budgetTokensToday = 0;          // chat tokens counted against the global budget today
    std::map<std::string, int> clientKeyUsed;  // client token -> requests today
    std::mutex usageMtx;

    // Recent provider requests with their exact upstream body, for the inspector/replay view.
    struct InspectorEntry {
        std::string id, provider, model, suffix, body, error;
        int status = 0;
        int latencyMs = 0;
        int64_t ts = 0;
    };
    std::deque<InspectorEntry> inspector;  // most recent first
    std::mutex inspectorMtx;

    // Near-duplicate prompt cache entries (semantic cache), guarded by cacheMtx.
    struct SemanticEntry {
        int64_t expires = 0;
        std::string norm, model, body;
    };
    std::vector<SemanticEntry> semCache;

    std::vector<Provider> catalog;  // compiled registry merged with the live feed
    std::mutex catalogMtx;
    std::string catalogUpdated;  // feed's "updated" stamp
    int64_t catalogFetchedAt = 0;
    std::string catalogError;

    std::map<std::string, QuotaCounter> quotaUsed;
    std::mutex quotaMtx;

    std::string updateTag;  // latest release tag when newer, else empty
    std::string updateUrl;
};

void recordStat(AppState& st, const std::string& provider, bool ok, int latencyMs, const std::string& error);
void recordUsage(AppState& st, const UsageEvent& ev);
void checkForUpdate(AppState& st);
void fetchCatalog(AppState& st, bool force, std::string* errOut = nullptr);
bool quotaBlocked(AppState& st, const std::string& id, std::string* why = nullptr);
nlohmann::json quotaStatusJson(AppState& st);
int cooldownMs(AppState& st, const std::string& id);

void appInit(AppState& st, const std::string& dataDir);
void appSave(AppState& st);
nlohmann::json appStateJson(AppState& st);
ProviderCfg providerCfg(AppState& st, const std::string& id);

void uiRoutes(AppState& st, const HttpRequest& req, HttpResponse& resp);
void apiRoutes(AppState& st, const HttpRequest& req, HttpResponse& resp);

bool startApiServer(AppState& st, std::string& err);
void stopApiServer(AppState& st);
