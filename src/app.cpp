#include "app.hpp"
#include "providers.hpp"
#include "net.hpp"
#include "util.hpp"
#include "web_ui.hpp"
#include <algorithm>
#include <set>
#include <thread>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <windows.h>

using nlohmann::json;
using namespace std::chrono_literals;

namespace {

struct ChatMessage {
    std::string role, content;
};
struct ChatParams {
    double temperature = 0.7;
    int maxTokens = 2048;
    int timeoutMs = 60000;
};
struct AttemptOutcome {
    bool ok = false;
    std::string error, text;
    int status = 0;       // upstream HTTP status, 0 if the request never connected
    int retryAfterSec = 0;
};
struct ChatRun {
    bool ok = false;
    std::string text, provider, model, error;
    int ttftMs = 0;  // time to first token, 0 when none arrived
};
struct Candidate {
    std::string provider, model;
};
using EmitFn = std::function<void(const std::string&, const json&)>;

int estTokens(const std::string& s);

Settings snapshotSettings(AppState& st) {
    std::lock_guard<std::mutex> lk(st.mtx);
    return st.settings;
}

std::vector<Provider> allProviders(AppState& st) {
    std::vector<Provider> v;
    {
        std::lock_guard<std::mutex> lk(st.catalogMtx);
        v = st.catalog;
    }
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        for (auto& p : st.customProviders) v.push_back(p);
    }
    return v;
}

bool findAnyProvider(AppState& st, const std::string& id, Provider& out) {
    {
        std::lock_guard<std::mutex> lk(st.catalogMtx);
        for (auto& p : st.catalog)
            if (p.id == id) {
                out = p;
                return true;
            }
    }
    std::lock_guard<std::mutex> lk(st.mtx);
    for (auto& p : st.customProviders)
        if (p.id == id) {
            out = p;
            return true;
        }
    return false;
}

bool isLoopbackOrigin(const std::string& o) {
    auto hostIs = [&](const std::string& schemeHost) {
        if (o.rfind(schemeHost, 0) != 0) return false;
        size_t n = schemeHost.size();
        return o.size() == n || o[n] == ':' || o[n] == '/';
    };
    return hostIs("http://127.0.0.1") || hostIs("https://127.0.0.1") || hostIs("http://localhost") ||
           hostIs("https://localhost") || hostIs("http://[::1]") || hostIs("https://[::1]");
}

void setCorsIfLocal(const HttpRequest& req, HttpResponse& resp) {
    std::string origin = req.header("origin");
    if (!origin.empty() && isLoopbackOrigin(origin)) {
        resp.setHeader("Access-Control-Allow-Origin", origin);
        resp.setHeader("Vary", "Origin");
    }
}

void failResponse(HttpResponse& resp, int status, const json& body) {
    if (resp.streaming()) {
        json ev = body;
        ev["type"] = "error";
        resp.writeRaw("data: " + ev.dump() + "\n\n");
        resp.end();
    } else {
        resp.sendJson(status, body.dump());
    }
}

std::string extractApiError(const std::string& body) {
    try {
        json j = json::parse(body);
        if (j.contains("error")) {
            auto& e = j["error"];
            if (e.is_string()) return e.get<std::string>();
            if (e.is_object()) {
                if (e.contains("message") && e["message"].is_string()) return e["message"].get<std::string>();
                return e.dump();
            }
        }
        if (j.contains("message") && j["message"].is_string()) return j["message"].get<std::string>();
        if (j.contains("detail")) return j["detail"].is_string() ? j["detail"].get<std::string>() : j["detail"].dump();
    } catch (...) {
    }
    return trim(body.substr(0, 300));
}

json parseModelList(const json& j) {
    json out = json::array();
    auto push = [&](const json& v) {
        if (v.is_string()) {
            if (!v.get<std::string>().empty()) out.push_back(v.get<std::string>());
        } else if (v.is_object()) {
            if (v.contains("id") && v["id"].is_string()) out.push_back(v["id"].get<std::string>());
            else if (v.contains("name") && v["name"].is_string()) out.push_back(v["name"].get<std::string>());
            else if (v.contains("model") && v["model"].is_string()) out.push_back(v["model"].get<std::string>());
        }
    };
    if (j.is_array()) {
        for (auto& v : j) push(v);
    } else if (j.is_object()) {
        if (j.contains("data") && j["data"].is_array())
            for (auto& v : j["data"]) push(v);
        else if (j.contains("models") && j["models"].is_array())
            for (auto& v : j["models"]) push(v);
    }
    return out;
}

std::string providerBase(const Provider& p, const ProviderCfg& cfg, std::string& err) {
    std::string b = !cfg.base.empty() ? cfg.base : p.base;
    b = replaceAll(b, "{account_id}", trim(cfg.extra));
    if (b.find('{') != std::string::npos) {
        err = "endpoint template needs an Account ID (set it in Manage)";
        return "";
    }
    if (b.empty()) {
        err = "no endpoint set — edit the base URL in Manage";
        return "";
    }
    while (!b.empty() && b.back() == '/') b.pop_back();
    return b;
}

struct CapPick {
    const char* provider;
    const char* model;
};

const std::vector<CapPick>& visionPicks() {
    static const std::vector<CapPick> v = {
        {"google", "gemini-2.5-flash"},
        {"openrouter", "google/gemini-2.0-flash-exp:free"},
        {"groq", "meta-llama/llama-4-scout-17b-16e-instruct"},
        {"mistral", "pixtral-12b-2409"},
        {"nvidia", "meta/llama-3.2-90b-vision-instruct"},
    };
    return v;
}

const std::vector<CapPick>& embeddingPicks() {
    static const std::vector<CapPick> v = {
        {"google", "text-embedding-004"},
        {"mistral", "mistral-embed"},
        {"cohere", "embed-english-v3.0"},
        {"nvidia", "nvidia/nv-embedqa-e5-v5"},
        {"together", "BAAI/bge-large-en-v1.5"},
        {"deepinfra", "BAAI/bge-base-en-v1.5"},
        {"siliconflow", "BAAI/bge-m3"},
        {"voyage", "voyage-3.5-lite"},
        {"jinaemb", "jina-embeddings-v3"},
    };
    return v;
}

double providerScore(const ProviderStat& s) {
    int total = s.ok + s.fail;
    double score = total ? (double)s.fail / total * 60.0 : 0.0;
    if (s.consecFail >= 3 && nowMs() - s.lastFailAt < 600000) score += 300.0;
    if (s.emaMs > 0) score += std::min(s.emaMs / 2000.0, 15.0);
    return score;
}

// How close a provider is to any configured cap, 0 = fresh, 1 = at the cap.
// Lets the chain demote a provider before it actually 429s.
double quotaPressure(AppState& st, const std::string& id) {
    QuotaCfg q;
    bool haveQ = false;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        auto it = st.settings.quotas.find(id);
        if (it != st.settings.quotas.end()) {
            q = it->second;
            haveQ = true;
        }
    }
    if (!haveQ) return 0.0;
    QuotaCounter c;
    {
        std::lock_guard<std::mutex> lk(st.quotaMtx);
        auto it = st.quotaUsed.find(id);
        if (it != st.quotaUsed.end()) c = it->second;
    }
    double p = 0.0;
    if (q.dailyReq > 0) p = std::max(p, (double)c.dayReq / q.dailyReq);
    if (q.dailyTokens > 0) p = std::max(p, (double)c.dayTokens / q.dailyTokens);
    if (q.monthlyReq > 0) p = std::max(p, (double)c.monthReq / q.monthlyReq);
    if (q.monthlyTokens > 0) p = std::max(p, (double)c.monthTokens / q.monthlyTokens);
    return std::clamp(p, 0.0, 1.0);
}

void orderByHealth(AppState& st, std::vector<Candidate>& cands) {
    if (cands.size() < 2) return;
    std::map<std::string, double> scores;
    {
        std::lock_guard<std::mutex> lk(st.statMtx);
        for (auto& [id, s] : st.stats) scores[id] = providerScore(s);
    }
    std::map<std::string, double> pressure;
    for (auto& c : cands) {
        if (pressure.count(c.provider)) continue;
        pressure[c.provider] = quotaPressure(st, c.provider);
    }
    std::stable_sort(cands.begin(), cands.end(), [&](const Candidate& a, const Candidate& b) {
        auto ia = scores.find(a.provider), ib = scores.find(b.provider);
        double sa = (ia == scores.end() ? 0.0 : ia->second) + pressure[a.provider] * 120.0;
        double sb = (ib == scores.end() ? 0.0 : ib->second) + pressure[b.provider] * 120.0;
        return sa < sb;
    });
}

void usageSaveLocked(AppState& st) {
    json evs = json::array();
    for (auto& e : st.usage)
        evs.push_back(json{{"ts", e.ts},
                           {"kind", e.kind},
                           {"provider", e.provider},
                           {"model", e.model},
                           {"error", e.error},
                           {"status", e.status},
                           {"latencyMs", e.latencyMs},
                           {"ttftMs", e.ttftMs},
                           {"inTok", e.inTokens},
                           {"outTok", e.outTokens}});
    writeFileAtomic(pathJoin(st.dataDir, "usage.json"),
                    json{{"day", st.usageDay}, {"today", st.usageToday}, {"events", evs}}.dump());
}

// ---------- quota counters ----------

std::string utcDay() { return nowIso().substr(0, 10); }
std::string utcMonth() { return nowIso().substr(0, 7); }

void quotaRollLocked(QuotaCounter& c) {
    const std::string d = utcDay(), m = utcMonth();
    if (c.day != d) {
        c.day = d;
        c.dayReq = 0;
        c.dayTokens = 0;
    }
    if (c.month != m) {
        c.month = m;
        c.monthReq = 0;
        c.monthTokens = 0;
    }
}

void quotaSaveLocked(AppState& st) {
    json used = json::object();
    for (auto& [id, c] : st.quotaUsed)
        used[id] = json{{"day", c.day},   {"month", c.month},   {"dayReq", c.dayReq}, {"dayTok", c.dayTokens},
                        {"monthReq", c.monthReq}, {"monthTok", c.monthTokens}};
    writeFileAtomic(pathJoin(st.dataDir, "quota.json"), json{{"used", used}}.dump());
}

// Caller holds quotaMtx.
void quotaAddLocked(AppState& st, const std::string& id, int tokens, bool counted) {
    if (id.empty()) return;
    auto& c = st.quotaUsed[id];
    quotaRollLocked(c);
    if (!counted) return;
    c.dayReq++;
    c.monthReq++;
    c.dayTokens += tokens;
    c.monthTokens += tokens;
}

// True when the provider has a configured cap that is already reached.
bool quotaHitLocked(const AppState& st, const std::string& id) {
    auto qit = st.settings.quotas.find(id);
    if (qit == st.settings.quotas.end()) return false;
    const QuotaCfg& q = qit->second;
    auto uit = st.quotaUsed.find(id);
    if (uit == st.quotaUsed.end()) return false;
    const QuotaCounter& c = uit->second;
    if (q.dailyReq > 0 && c.dayReq >= q.dailyReq) return true;
    if (q.dailyTokens > 0 && c.dayTokens >= q.dailyTokens) return true;
    if (q.monthlyReq > 0 && c.monthReq >= q.monthlyReq) return true;
    if (q.monthlyTokens > 0 && c.monthTokens >= q.monthlyTokens) return true;
    return false;
}

std::vector<std::string> keysOf(const ProviderCfg& cfg) {
    std::vector<std::string> out;
    auto add = [&](const std::string& k) {
        std::string t = trim(k);
        if (t.empty()) return;
        for (auto& e : out)
            if (e == t) return;
        out.push_back(t);
    };
    add(cfg.key);
    for (auto& k : cfg.keys) add(k);
    return out;
}

// Round-robin start slot so consecutive requests spread across keys.
size_t nextKeySlot(AppState& st, const std::string& id, size_t n) {
    if (n <= 1) return 0;
    std::lock_guard<std::mutex> lk(st.statMtx);
    size_t& cur = st.keyCursor[id];
    size_t slot = cur % n;
    cur = (cur + 1) % n;
    return slot;
}

bool coolingLocked(const AppState& st, const std::string& id) {
    auto it = st.cooldownUntil.find(id);
    return it != st.cooldownUntil.end() && it->second > nowMs();
}

void applyCooldown(AppState& st, const std::string& id, int status, int retryAfterSec) {
    if (id.empty()) return;
    int64_t until = 0;
    if (status == 429) {
        int secs = retryAfterSec > 0 ? std::clamp(retryAfterSec, 5, 900) : 60;
        until = nowMs() + (int64_t)secs * 1000;
    } else if (status == 503 && retryAfterSec > 0) {
        until = nowMs() + (int64_t)std::clamp(retryAfterSec, 5, 900) * 1000;
    } else {
        return;
    }
    std::lock_guard<std::mutex> lk(st.statMtx);
    int64_t& slot = st.cooldownUntil[id];
    if (until > slot) slot = until;
}

int retryAfterFrom(const std::map<std::string, std::string>& h) {
    auto it = h.find("retry-after");
    if (it == h.end()) return 0;
    int secs = 0;
    for (char c : it->second) {
        if (!isdigit((unsigned char)c)) break;
        secs = secs * 10 + (c - '0');
        if (secs > 3600) break;
    }
    return secs;
}

std::vector<Candidate> dropCooling(AppState& st, std::vector<Candidate> in) {
    std::vector<Candidate> fresh, cooled;
    for (auto& c : in) {
        if (coolingLocked(st, c.provider)) cooled.push_back(c);
        else fresh.push_back(c);
    }
    // If every route is cooling, still try rather than fail the request outright.
    return fresh.empty() ? cooled : fresh;
}

// Picks a vision-capable provider/model pair to front image-bearing requests.
std::vector<Candidate> supportedPicks(AppState& st, const std::vector<CapPick>& picks) {
    std::vector<Candidate> out;
    for (auto& c : picks) {
        Provider p;
        if (!findAnyProvider(st, c.provider, p)) continue;
        ProviderCfg cfg = providerCfg(st, c.provider);
        if (!cfg.enabled) continue;
        if (keysOf(cfg).empty() && !p.keyless) continue;
        if (quotaBlocked(st, c.provider)) continue;
        out.push_back({c.provider, c.model});
    }
    return out;
}

bool bodyHasImages(const json& in) {
    if (!in.contains("messages") || !in["messages"].is_array()) return false;
    for (auto& m : in["messages"]) {
        if (!m.is_object() || !m.contains("content") || !m["content"].is_array()) continue;
        for (auto& part : m["content"])
            if (part.is_object()) {
                std::string t = part.value("type", std::string(""));
                if (t == "image_url" || t == "input_image" || t == "image") return true;
            }
    }
    return false;
}

void applyAuth(HttpReq& req, const Provider& p, const ProviderCfg& cfg) {
    if (cfg.key.empty()) return;
    if (p.auth == "bearer")
        req.headers.push_back({"Authorization", "Bearer " + cfg.key});
    else if (p.auth == "x-api-key")
        req.headers.push_back({"x-api-key", cfg.key});
    else if (p.auth == "apikey")
        req.headers.push_back({"apikey", cfg.key});
    else if (p.auth == "query")
        req.url += (req.url.find('?') == std::string::npos ? "?" : "&") + std::string("key=") + urlEncode(cfg.key);
}

std::string contentToString(const json& c) {
    if (c.is_string()) return c.get<std::string>();
    if (c.is_array()) {
        std::string out;
        for (auto& part : c) {
            if (!part.is_object()) continue;
            std::string type = part.value("type", std::string("text"));
            if (type == "text" || type == "input_text") {
                if (part.contains("text") && part["text"].is_string()) out += part["text"].get<std::string>();
            }
        }
        return out;
    }
    return "";
}

std::vector<ChatMessage> parseMessages(const json& arr) {
    std::vector<ChatMessage> out;
    if (!arr.is_array()) return out;
    for (auto& m : arr) {
        if (!m.is_object()) continue;
        ChatMessage cm;
        cm.role = m.value("role", std::string("user"));
        if (m.contains("content")) cm.content = contentToString(m["content"]);
        if (cm.role.empty()) cm.role = "user";
        out.push_back(cm);
    }
    return out;
}

json fetchModels(AppState& st, const std::string& id, bool force, std::string& err);

AttemptOutcome attemptOpenAI(const Provider& p, const ProviderCfg& cfg, const std::string& base,
                             const std::string& model, const std::vector<ChatMessage>& msgs,
                             const ChatParams& prm, const std::function<bool(const std::string&)>& onToken) {
    AttemptOutcome out;
    json body;
    body["model"] = model;
    body["messages"] = json::array();
    for (auto& m : msgs) body["messages"].push_back(json{{"role", m.role}, {"content", m.content}});
    body["stream"] = true;
    body["temperature"] = prm.temperature;
    if (prm.maxTokens > 0) body["max_tokens"] = prm.maxTokens;

    HttpReq req;
    req.method = "POST";
    req.url = base + "/chat/completions";
    req.headers.push_back({"Content-Type", "application/json"});
    req.headers.push_back({"Accept", "text/event-stream"});
    req.body = body.dump();
    req.connectTimeoutMs = 10000;
    req.receiveTimeoutMs = prm.timeoutMs;
    applyAuth(req, p, cfg);

    std::string buf, errMsg;
    bool got = false;
    auto handleLine = [&](std::string line) {
        line = trim(line);
        if (line.rfind("data:", 0) != 0) return;
        std::string payload = trim(line.substr(5));
        if (payload.empty() || payload == "[DONE]") return;
        json j;
        try {
            j = json::parse(payload);
        } catch (...) {
            return;
        }
        if (j.contains("error") && !j["error"].is_null()) {
            errMsg = extractApiError(j.dump());
            return;
        }
        if (!j.contains("choices") || !j["choices"].is_array() || j["choices"].empty()) return;
        auto& ch = j["choices"][0];
        std::string piece;
        if (ch.contains("delta") && ch["delta"].is_object()) {
            auto& d = ch["delta"];
            if (d.contains("content") && d["content"].is_string()) piece = d["content"].get<std::string>();
        } else if (ch.contains("text") && ch["text"].is_string()) {
            piece = ch["text"].get<std::string>();
        }
        if (!piece.empty()) {
            got = true;
            if (!onToken(piece)) return;
        }
    };

    HttpResp resp = httpRequestStream(req, [&](const char* d, size_t n) {
        buf.append(d, n);
        size_t pos;
        while ((pos = buf.find('\n')) != std::string::npos) {
            handleLine(buf.substr(0, pos));
            buf.erase(0, pos + 1);
        }
        return true;
    });

    out.status = resp.status;
    out.retryAfterSec = retryAfterFrom(resp.headers);
    if (resp.aborted) {
        out.ok = true;
        return out;
    }
    if (resp.status != 0 && (resp.status < 200 || resp.status >= 300)) {
        std::string e = extractApiError(resp.body);
        out.error = "HTTP " + std::to_string(resp.status) + (e.empty() ? "" : ": " + e);
        return out;
    }
    if (!resp.error.empty()) {
        out.error = resp.error;
        return out;
    }
    if (!got && !errMsg.empty()) {
        out.error = errMsg;
        return out;
    }
    if (!got) {
        // Some gateways ignore stream=true and return a single JSON object.
        try {
            json j = json::parse(resp.body);
            if (j.contains("choices") && j["choices"].is_array() && !j["choices"].empty()) {
                auto& ch = j["choices"][0];
                std::string text;
                if (ch.contains("message") && ch["message"].is_object() &&
                    ch["message"].contains("content") && ch["message"]["content"].is_string())
                    text = ch["message"]["content"].get<std::string>();
                else if (ch.contains("text") && ch["text"].is_string())
                    text = ch["text"].get<std::string>();
                if (!text.empty()) {
                    onToken(text);
                    out.ok = true;
                    return out;
                }
            }
            if (j.contains("error")) {
                out.error = extractApiError(resp.body);
                return out;
            }
        } catch (...) {
        }
        out.error = "provider returned no text";
        return out;
    }
    out.ok = true;
    return out;
}

AttemptOutcome attemptAnthropic(const Provider& p, const ProviderCfg& cfg, const std::string& base,
                                const std::string& model, const std::vector<ChatMessage>& msgs,
                                const ChatParams& prm, const std::function<bool(const std::string&)>& onToken) {
    (void)p;
    AttemptOutcome out;
    json body;
    body["model"] = model;
    body["max_tokens"] = prm.maxTokens > 0 ? prm.maxTokens : 1024;
    body["temperature"] = prm.temperature;
    body["stream"] = true;
    std::string system;
    json arr = json::array();
    for (auto& m : msgs) {
        if (m.role == "system") {
            if (!system.empty()) system += "\n\n";
            system += m.content;
            continue;
        }
        arr.push_back(json{{"role", m.role == "assistant" ? "assistant" : "user"}, {"content", m.content}});
    }
    if (!arr.empty()) body["messages"] = arr;
    if (!system.empty()) body["system"] = system;

    HttpReq req;
    req.method = "POST";
    req.url = base + "/messages";
    req.headers.push_back({"Content-Type", "application/json"});
    req.headers.push_back({"Accept", "text/event-stream"});
    req.headers.push_back({"anthropic-version", "2023-06-01"});
    if (!cfg.key.empty()) req.headers.push_back({"x-api-key", cfg.key});
    req.body = body.dump();
    req.connectTimeoutMs = 10000;
    req.receiveTimeoutMs = prm.timeoutMs;

    std::string buf, errMsg;
    bool got = false;
    auto handleLine = [&](std::string line) {
        line = trim(line);
        if (line.rfind("data:", 0) != 0) return;
        std::string payload = trim(line.substr(5));
        if (payload.empty() || payload == "[DONE]") return;
        json j;
        try {
            j = json::parse(payload);
        } catch (...) {
            return;
        }
        std::string type = j.value("type", std::string(""));
        if (type == "error") {
            errMsg = extractApiError(j.dump());
            return;
        }
        if (type == "content_block_delta" && j.contains("delta") && j["delta"].is_object()) {
            auto& d = j["delta"];
            std::string piece;
            if (d.contains("text") && d["text"].is_string()) piece = d["text"].get<std::string>();
            if (!piece.empty()) {
                got = true;
                if (!onToken(piece)) return;
            }
        }
    };

    HttpResp resp = httpRequestStream(req, [&](const char* d, size_t n) {
        buf.append(d, n);
        size_t pos;
        while ((pos = buf.find('\n')) != std::string::npos) {
            handleLine(buf.substr(0, pos));
            buf.erase(0, pos + 1);
        }
        return true;
    });

    out.status = resp.status;
    out.retryAfterSec = retryAfterFrom(resp.headers);
    if (resp.aborted) {
        out.ok = true;
        return out;
    }
    if (resp.status != 0 && (resp.status < 200 || resp.status >= 300)) {
        std::string e = extractApiError(resp.body);
        out.error = "HTTP " + std::to_string(resp.status) + (e.empty() ? "" : ": " + e);
        return out;
    }
    if (!resp.error.empty()) {
        out.error = resp.error;
        return out;
    }
    if (!got && !errMsg.empty()) {
        out.error = errMsg;
        return out;
    }
    if (!got) {
        // Non-stream JSON fallback: { content: [ { type: "text", text: "..." } ] }
        try {
            json j = json::parse(resp.body);
            std::string text;
            if (j.contains("content") && j["content"].is_array()) {
                for (auto& part : j["content"])
                    if (part.is_object() && part.value("type", std::string("text")) == "text" &&
                        part.contains("text") && part["text"].is_string())
                        text += part["text"].get<std::string>();
            }
            if (!text.empty()) {
                onToken(text);
                out.ok = true;
                return out;
            }
            if (j.contains("error")) {
                out.error = extractApiError(resp.body);
                return out;
            }
        } catch (...) {
        }
        out.error = "provider returned no text";
        return out;
    }
    out.ok = true;
    return out;
}

std::string buildHordePrompt(const std::vector<ChatMessage>& msgs) {
    std::string p;
    for (auto& m : msgs) {
        if (m.role == "system") p += m.content + "\n\n";
        else if (m.role == "assistant") p += "### Response:\n" + m.content + "\n";
        else p += "### Instruction:\n" + m.content + "\n";
    }
    return p + "### Response:\n";
}

AttemptOutcome attemptHorde(const Provider& p, const ProviderCfg& cfg, const std::string& base,
                            const std::string& model, const std::vector<ChatMessage>& msgs,
                            const ChatParams& prm, const std::function<bool(const std::string&)>& onToken) {
    AttemptOutcome out;
    json body;
    body["prompt"] = buildHordePrompt(msgs);
    body["params"] = json{{"max_length", prm.maxTokens > 0 ? prm.maxTokens : 512},
                          {"temperature", prm.temperature}, {"top_p", 1.0}, {"rep_pen", 1.05}};
    if (!model.empty()) body["models"] = json::array({model});
    HttpReq req;
    req.method = "POST";
    req.url = base + "/v2/generate/text/async";
    req.headers.push_back({"Content-Type", "application/json"});
    req.headers.push_back({"Client-Agent", "XreeAI:1.0:unknown"});
    req.headers.push_back({"apikey", cfg.key.empty() ? "0000000000" : cfg.key});
    req.body = body.dump();
    req.receiveTimeoutMs = 30000;
    HttpResp resp = httpRequest(req);
    out.status = resp.status;
    out.retryAfterSec = retryAfterFrom(resp.headers);
    if (resp.status < 200 || resp.status >= 300) {
        out.error = "HTTP " + std::to_string(resp.status) + ": " + extractApiError(resp.body);
        return out;
    }
    std::string jobId;
    try {
        jobId = json::parse(resp.body).value("id", "");
    } catch (...) {
    }
    if (jobId.empty()) {
        out.error = "horde: no job id returned";
        return out;
    }
    int64_t deadline = nowMs() + 180000;
    while (nowMs() < deadline) {
        std::this_thread::sleep_for(2500ms);
        HttpReq poll;
        poll.method = "GET";
        poll.url = base + "/v2/generate/text/status/" + jobId;
        poll.headers.push_back({"apikey", cfg.key.empty() ? "0000000000" : cfg.key});
        poll.headers.push_back({"Client-Agent", "XreeAI:1.0:unknown"});
        poll.receiveTimeoutMs = 30000;
        HttpResp pr = httpRequest(poll);
        if (pr.status < 200 || pr.status >= 300) {
            out.status = pr.status;
            out.retryAfterSec = retryAfterFrom(pr.headers);
            out.error = "horde poll HTTP " + std::to_string(pr.status);
            return out;
        }
        json sj;
        try {
            sj = json::parse(pr.body);
        } catch (...) {
            continue;
        }
        if (sj.value("faulted", false)) {
            out.error = "horde job faulted";
            return out;
        }
        if (sj.value("done", false)) {
            if (sj.contains("generations") && sj["generations"].is_array() && !sj["generations"].empty()) {
                std::string text = sj["generations"][0].value("text", "");
                if (text.empty()) {
                    out.error = "horde returned empty text";
                    return out;
                }
                out.ok = onToken(text);
                if (!out.ok) out.ok = true;
                return out;
            }
            out.error = "horde returned no generations";
            return out;
        }
    }
    out.error = "horde timed out";
    return out;
}

json fetchModels(AppState& st, const std::string& id, bool force, std::string& err) {
    Provider prov;
    if (!findAnyProvider(st, id, prov)) {
        err = "unknown provider";
        return json::array();
    }
    const Provider* p = &prov;
    ProviderCfg cfg = providerCfg(st, id);
    if (!cfg.enabled) {
        err = "provider is disabled";
        return json::array();
    }
    if (keysOf(cfg).empty() && !p->keyless) {
        err = "no API key saved";
        return json::array();
    }
    {
        std::lock_guard<std::mutex> lk(st.cacheMtx);
        auto it = st.modelCache.find(id);
        if (!force && it != st.modelCache.end() && nowMs() - it->second.at < 600000) return it->second.models;
    }
    std::string berr;
    std::string base = providerBase(*p, cfg, berr);
    if (!berr.empty()) {
        err = berr;
        return json::array();
    }
    HttpReq req;
    req.method = "GET";
    req.receiveTimeoutMs = 12000;
    if (id == "aihorde") req.url = base + "/v2/status/models?type=text";
    else if (id == "pollinations") req.url = "https://text.pollinations.ai/models";
    else req.url = base + "/models";
    applyAuth(req, *p, cfg);
    req.headers.push_back({"Accept", "application/json"});
    HttpResp resp = httpRequest(req);
    if (resp.status != 200) {
        err = "HTTP " + std::to_string(resp.status) + ": " + extractApiError(resp.body);
        return json::array();
    }
    json j;
    try {
        j = json::parse(resp.body);
    } catch (...) {
        err = "invalid JSON from /models: " + resp.body.substr(0, 120);
        return json::array();
    }
    json models = parseModelList(j);
    json uniq = json::array();
    std::set<std::string> seen;
    for (auto& m : models) {
        auto s = m.get<std::string>();
        if (seen.insert(s).second) uniq.push_back(s);
    }
    {
        std::lock_guard<std::mutex> lk(st.cacheMtx);
        st.modelCache[id] = ModelCacheEntry{nowMs(), uniq};
    }
    return uniq;
}

std::vector<Candidate> resolveCandidates(AppState& st, const std::vector<std::string>& chain,
                                         const std::string& forcedProvider, const std::string& forcedModel) {
    std::vector<Candidate> out;
    auto add = [&](const std::string& p, const std::string& m) {
        for (auto& c : out)
            if (c.provider == p && c.model == m) return;
        out.push_back({p, m});
    };
    if (!forcedProvider.empty()) {
        add(forcedProvider, forcedModel);
        return out;
    }
    for (auto& raw : chain) {
        std::string entry = trim(raw);
        if (entry.empty()) continue;
        size_t colon = entry.find(':');
        if (colon != std::string::npos) {
            std::string prov = entry.substr(0, colon);
            std::string model = entry.substr(colon + 1);
            Provider known;
            if (findAnyProvider(st, prov, known) && !model.empty()) {
                if (!quotaBlocked(st, prov)) add(prov, model);
                continue;
            }
        }
        int added = 0;
        for (auto& p : allProviders(st)) {
            if (p.kind != "chat" && p.kind != "horde") continue;
            ProviderCfg cfg = providerCfg(st, p.id);
            if (!cfg.enabled) continue;
            if (keysOf(cfg).empty() && !p.keyless) continue;
            if (quotaBlocked(st, p.id)) continue;
            add(p.id, entry);
            if (++added >= 10) break;
        }
    }
    return dropCooling(st, out);
}

std::string asciiLower(const std::string& s) {
    std::string r = s;
    for (auto& c : r) c = (char)std::tolower((unsigned char)c);
    return r;
}

// Providers with very large context windows, used to reroute overflowed requests.
const std::vector<CapPick>& longContextPicks() {
    static const std::vector<CapPick> v = {
        {"google", "gemini-2.5-flash"},
        {"openrouter", "google/gemini-2.0-flash-exp:free"},
        {"groq", "meta-llama/llama-4-scout-17b-16e-instruct"},
        {"mistral", "mistral-large-latest"},
        {"together", "meta-llama/Llama-4-Scout-17B-16E-Instruct"},
    };
    return v;
}

bool requestHasTools(const json& in) {
    if (in.contains("tools") && in["tools"].is_array() && !in["tools"].empty()) return true;
    if (in.contains("functions") && in["functions"].is_array() && !in["functions"].empty()) return true;
    if (in.contains("tool_choice")) return true;
    return false;
}

bool isContextOverflow(int status, const std::string& err) {
    if (status != 400 && status != 413 && status != 422) return false;
    std::string e = asciiLower(err);
    static const char* keys[] = {"context length", "context_length", "maximum context",
                                 "too many tokens", "reduce the length", "token limit",
                                 "context window", "prompt is too long", "exceeds the maximum",
                                 "input is too long", "too long"};
    for (auto k : keys)
        if (e.find(k) != std::string::npos) return true;
    return false;
}

// Appends long-context providers not already tried, so an overflowed request has
// somewhere bigger to go instead of dying at the first provider with a small window.
void appendLongContext(AppState& st, std::vector<Candidate>& cands, const std::set<std::string>& tried) {
    for (auto& c : supportedPicks(st, longContextPicks())) {
        if (tried.count(c.provider)) continue;
        bool dup = false;
        for (auto& x : cands)
            if (x.provider == c.provider && x.model == c.model) { dup = true; break; }
        if (!dup) cands.push_back(c);
    }
}

// ---------- tool-call normalization ----------

std::string stripJsonFences(std::string s) {
    size_t f = s.find("```");
    if (f != std::string::npos) {
        size_t nl = s.find('\n', f);
        if (nl != std::string::npos) s = s.substr(nl + 1);
        size_t e = s.rfind("```");
        if (e != std::string::npos) s = s.substr(0, e);
    }
    return trim(s);
}

// Drops trailing commas that models like to leave before } or ].
std::string repairJsonText(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == ',') {
            size_t j = i + 1;
            while (j < in.size() && isspace((unsigned char)in[j])) j++;
            if (j < in.size() && (in[j] == '}' || in[j] == ']')) continue;
        }
        out += in[i];
    }
    return out;
}

// Finds the first balanced {...} run inside free text (handles prose around a JSON blob).
bool extractJsonObject(const std::string& text, std::string& out) {
    size_t b = text.find('{');
    while (b != std::string::npos) {
        int depth = 0;
        bool inStr = false, esc = false;
        for (size_t i = b; i < text.size(); ++i) {
            char c = text[i];
            if (inStr) {
                if (esc) esc = false;
                else if (c == '\\') esc = true;
                else if (c == '"') inStr = false;
            } else if (c == '"') {
                inStr = true;
            } else if (c == '{') {
                depth++;
            } else if (c == '}') {
                depth--;
                if (depth == 0) {
                    out = text.substr(b, i - b + 1);
                    return true;
                }
            }
        }
        b = text.find('{', b + 1);
    }
    return false;
}

bool toolNameArgs(const json& j, std::string& name, json& args) {
    if (!j.is_object()) return false;
    if (j.contains("function") && j["function"].is_object()) {
        auto& fn = j["function"];
        if (fn.contains("name") && fn["name"].is_string()) {
            name = fn["name"].get<std::string>();
            if (fn.contains("arguments")) args = fn["arguments"];
            else if (fn.contains("parameters")) args = fn["parameters"];
            return !name.empty();
        }
    }
    if (j.contains("name") && j["name"].is_string()) {
        name = j["name"].get<std::string>();
        if (j.contains("arguments")) args = j["arguments"];
        else if (j.contains("parameters")) args = j["parameters"];
        else if (j.contains("args")) args = j["args"];
        return !name.empty();
    }
    if (j.contains("tool") && j["tool"].is_string()) {
        name = j["tool"].get<std::string>();
        if (j.contains("arguments")) args = j["arguments"];
        else if (j.contains("parameters")) args = j["parameters"];
        else if (j.contains("args")) args = j["args"];
        return !name.empty();
    }
    return false;
}

// Interprets free text as a tool call ({name,arguments}, {function:{...}}, {tool,...}).
bool toolCallFromContent(const std::string& content, json& callOut) {
    std::string txt = stripJsonFences(content);
    json j;
    bool parsed = false;
    try { j = json::parse(txt); parsed = true; } catch (...) {}
    if (!parsed) { try { j = json::parse(repairJsonText(txt)); parsed = true; } catch (...) {} }
    if (!parsed) {
        std::string obj;
        if (extractJsonObject(txt, obj)) {
            try { j = json::parse(obj); parsed = true; } catch (...) {
                try { j = json::parse(repairJsonText(obj)); parsed = true; } catch (...) {}
            }
        }
    }
    if (!parsed) return false;
    std::string name;
    json args;
    if (j.is_array() && !j.empty() && j[0].is_object()) {
        if (!toolNameArgs(j[0], name, args)) return false;
    } else if (j.is_object() && j.contains("tool_calls") && j["tool_calls"].is_array() && !j["tool_calls"].empty()) {
        if (!toolNameArgs(j["tool_calls"][0], name, args)) return false;
    } else if (!toolNameArgs(j, name, args)) {
        return false;
    }
    std::string argStr = args.is_string() ? args.get<std::string>() : (args.is_null() ? "{}" : args.dump());
    callOut = json{{"id", "call_" + hexId(16)},
                   {"type", "function"},
                   {"function", json{{"name", name}, {"arguments", argStr}}}};
    return true;
}

// Rewrites an OpenAI-shaped completion in place: text-embedded and legacy tool
// calls become real tool_calls with finish_reason "tool_calls".
void normalizeToolCalls(json& out) {
    if (!out.is_object() || !out.contains("choices") || !out["choices"].is_array()) return;
    for (auto& ch : out["choices"]) {
        if (!ch.is_object() || !ch.contains("message") || !ch["message"].is_object()) continue;
        json& msg = ch["message"];
        if (msg.contains("tool_calls") && msg["tool_calls"].is_array() && !msg["tool_calls"].empty()) {
            for (auto& tc : msg["tool_calls"]) {
                if (!tc.is_object()) continue;
                if (!tc.contains("id") || !tc["id"].is_string()) tc["id"] = "call_" + hexId(16);
                if (!tc.contains("type") || !tc["type"].is_string()) tc["type"] = "function";
            }
            ch["finish_reason"] = "tool_calls";
            continue;
        }
        if (msg.contains("function_call") && msg["function_call"].is_object()) {
            auto& fc = msg["function_call"];
            std::string name = fc.value("name", std::string(""));
            if (!name.empty()) {
                std::string args = fc.contains("arguments")
                                       ? (fc["arguments"].is_string() ? fc["arguments"].get<std::string>() : fc["arguments"].dump())
                                       : "{}";
                msg["tool_calls"] = json::array({{{"id", "call_" + hexId(16)},
                                                  {"type", "function"},
                                                  {"function", json{{"name", name}, {"arguments", args}}}}});
                msg.erase("function_call");
                ch["finish_reason"] = "tool_calls";
                continue;
            }
        }
        if (msg.contains("content") && msg["content"].is_string()) {
            std::string content = msg["content"].get<std::string>();
            if (content.empty()) continue;
            json call;
            if (toolCallFromContent(content, call)) {
                msg["tool_calls"] = json::array({call});
                msg["content"] = "";
                ch["finish_reason"] = "tool_calls";
            }
        }
    }
}

json chatBodyFromMsgs(const std::vector<ChatMessage>& msgs, const ChatParams& prm, const std::string& model) {
    json b;
    if (!model.empty()) b["model"] = model;
    b["messages"] = json::array();
    for (auto& m : msgs) b["messages"].push_back(json{{"role", m.role}, {"content", m.content}});
    b["temperature"] = prm.temperature;
    if (prm.maxTokens > 0) b["max_tokens"] = prm.maxTokens;
    return b;
}

// ---------- request inspector ----------

void appendInspector(AppState& st, const std::string& provider, const std::string& model,
                     const std::string& suffix, const std::string& body, int status,
                     const std::string& error, int latencyMs) {
    AppState::InspectorEntry e;
    e.id = hexId(12);
    e.ts = nowMs();
    e.provider = provider;
    e.model = model;
    e.suffix = suffix;
    e.body = body.size() > 65536 ? body.substr(0, 65536) : body;
    e.status = status;
    e.error = error.size() > 400 ? error.substr(0, 400) : error;
    e.latencyMs = latencyMs;
    std::lock_guard<std::mutex> lk(st.inspectorMtx);
    st.inspector.push_front(e);
    while (st.inspector.size() > 50) st.inspector.pop_back();
}

json inspectorListJson(AppState& st) {
    json arr = json::array();
    std::lock_guard<std::mutex> lk(st.inspectorMtx);
    for (auto& e : st.inspector) {
        arr.push_back(json{{"id", e.id},
                           {"ts", e.ts},
                           {"provider", e.provider},
                           {"model", e.model},
                           {"suffix", e.suffix},
                           {"status", e.status},
                           {"latencyMs", e.latencyMs},
                           {"tokens", estTokens(e.body)},
                           {"error", e.error},
                           {"body", e.body}});
    }
    return arr;
}

// ---------- semantic (near-duplicate) cache ----------

std::string normPromptBody(const json& in) {
    std::string s = in.value("model", std::string("")) + "\n";
    if (in.contains("messages") && in["messages"].is_array()) {
        for (auto& m : in["messages"]) {
            if (!m.is_object()) continue;
            s += m.value("role", std::string("")) + ":" + asciiLower(contentToString(m.value("content", json::object()))) + "\n";
        }
    }
    if (in.contains("prompt")) {
        std::string p = in["prompt"].is_string() ? in["prompt"].get<std::string>() : in["prompt"].dump();
        s += "prompt:" + asciiLower(p) + "\n";
    }
    std::string out;
    bool sp = false;
    for (char ch : s) {
        if (!isalnum((unsigned char)ch)) {
            if (!sp) { out += ' '; sp = true; }
        } else {
            out += (char)tolower((unsigned char)ch);
            sp = false;
        }
    }
    return trim(out);
}

std::set<std::string> wordSet(const std::string& s) {
    std::set<std::string> out;
    std::string cur;
    for (char c : s) {
        if (isalnum((unsigned char)c)) cur += c;
        else if (!cur.empty()) { out.insert(cur); cur.clear(); }
    }
    if (!cur.empty()) out.insert(cur);
    return out;
}

double jaccard(const std::set<std::string>& a, const std::set<std::string>& b) {
    if (a.empty() || b.empty()) return 0.0;
    int inter = 0;
    for (auto& x : a)
        if (b.count(x)) inter++;
    int uni = (int)(a.size() + b.size()) - inter;
    return uni > 0 ? (double)inter / uni : 0.0;
}

// ---------- global token budget ----------

bool budgetExceeded(AppState& st, std::string* why) {
    int budget = 0;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        budget = st.settings.dailyTokenBudget;
    }
    if (budget <= 0) return false;
    std::lock_guard<std::mutex> lk(st.usageMtx);
    int64_t used = (st.usageDay == utcDay()) ? st.budgetTokensToday : 0;
    if (used < budget) return false;
    if (why)
        *why = "daily token budget reached (" + std::to_string(used) + "/" + std::to_string(budget) +
               " tokens) — resets at UTC midnight";
    return true;
}

// ---------- rotating JSONL request log ----------

void appendRequestLog(AppState& st, const UsageEvent& ev) {
    bool on = true;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        on = st.settings.requestLog;
    }
    if (!on) return;
    static std::mutex logMtx;
    std::lock_guard<std::mutex> lk(logMtx);
    namespace fs = std::filesystem;
    std::string path = pathJoin(st.dataDir, "requests.log");
    std::error_code ec;
    auto sz = fs::exists(path, ec) ? fs::file_size(path, ec) : 0;
    if (!ec && sz > 5000000) {
        std::string p1 = pathJoin(st.dataDir, "requests.log.1");
        std::string p2 = pathJoin(st.dataDir, "requests.log.2");
        fs::remove(p2, ec);
        if (fs::exists(p1, ec)) fs::rename(p1, p2, ec);
        fs::rename(path, p1, ec);
    }
    json line = {{"ts", ev.ts},
                 {"kind", ev.kind},
                 {"provider", ev.provider},
                 {"model", ev.model},
                 {"status", ev.status},
                 {"latencyMs", ev.latencyMs},
                 {"ttftMs", ev.ttftMs},
                 {"inTok", ev.inTokens},
                 {"outTok", ev.outTokens},
                 {"error", ev.error}};
    std::ofstream f(path, std::ios::app | std::ios::binary);
    if (f) f << line.dump() << "\n";
}

// ---------- Prometheus metrics ----------

std::string metricsText(AppState& st) {
    std::ostringstream o;
    o << "# HELP xree_requests_total Provider requests by outcome\n";
    o << "# TYPE xree_requests_total counter\n";
    std::map<std::string, ProviderStat> stats;
    {
        std::lock_guard<std::mutex> lk(st.statMtx);
        stats = st.stats;
    }
    for (auto& [id, s] : stats) {
        o << "xree_requests_total{provider=\"" << id << "\",status=\"ok\"} " << s.ok << "\n";
        o << "xree_requests_total{provider=\"" << id << "\",status=\"fail\"} " << s.fail << "\n";
        o << "xree_latency_ema_ms{provider=\"" << id << "\"} " << (int)s.emaMs << "\n";
        o << "xree_cooldown_ms{provider=\"" << id << "\"} " << cooldownMs(st, id) << "\n";
    }
    json q = quotaStatusJson(st);
    for (auto& [id, v] : q.items()) {
        o << "xree_quota_day_requests{provider=\"" << id << "\"} " << v.value("dayReq", 0) << "\n";
        o << "xree_quota_day_tokens{provider=\"" << id << "\"} " << v.value("dayTokens", 0) << "\n";
        o << "xree_quota_pressure{provider=\"" << id << "\"} " << v.value("pressure", 0.0) << "\n";
    }
    int64_t budgetUsed = 0;
    {
        std::lock_guard<std::mutex> lk(st.usageMtx);
        budgetUsed = st.budgetTokensToday;
    }
    int budget = 0;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        budget = st.settings.dailyTokenBudget;
    }
    o << "xree_budget_tokens_today " << budgetUsed << "\n";
    o << "xree_budget_tokens_limit " << budget << "\n";
    return o.str();
}

// ---------- model capability matrix ----------

json modelInfo(const std::string& id) {
    std::string l = asciiLower(id);
    auto has = [&](const char* s) { return l.find(s) != std::string::npos; };
    int ctx = 32768;
    if (has("gemini")) ctx = 1048576;
    else if (has("llama-4")) ctx = 1048576;
    else if (has("claude")) ctx = 200000;
    else if (has("gpt-4.1") || has("gpt-4o") || has("gpt-5") || has("o3") || has("o1")) ctx = 128000;
    else if (has("qwen")) ctx = 131072;
    else if (has("kimi") || has("k2")) ctx = 131072;
    else if (has("glm")) ctx = 131072;
    else if (has("deepseek")) ctx = 65536;
    else if (has("mistral-large")) ctx = 131072;
    else if (has("command")) ctx = 128000;
    else if (has("llama-3")) ctx = 131072;
    bool vision = has("vision") || has("llava") || has("pixtral") || has("gemini") || has("gpt-4o") ||
                  has("gpt-4.1") || has("claude-3") || has("qwen-vl") || has("moondream") ||
                  has("internvl") || has("minicpm-v");
    bool tools = !(has("embed") || has("whisper") || has("tts") || has("audio") || has("guard"));
    return json{{"context_length", ctx},
                {"capabilities", json{{"tools", tools}, {"vision", vision}}},
                {"free", true}};
}

// ---------- LAN client keys ----------

// Counts one request against a named client key and enforces its daily cap.
bool clientQuotaAllow(AppState& st, const std::string& token, std::string* why) {
    ClientKey ck;
    bool named = false;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        auto it = st.settings.clientKeys.find(token);
        if (it != st.settings.clientKeys.end()) {
            ck = it->second;
            named = true;
        }
    }
    if (!named) return true;
    std::lock_guard<std::mutex> lk(st.usageMtx);
    std::string day = nowDay();
    if (st.usageDay != day) {
        st.usageDay = day;
        st.usageToday.clear();
        st.clientKeyUsed.clear();
        st.budgetTokensToday = 0;
    }
    int& used = st.clientKeyUsed[token];
    if (ck.dailyReq > 0 && used >= ck.dailyReq) {
        if (why) *why = "client key '" + ck.label + "' daily request cap reached";
        return false;
    }
    used++;
    return true;
}

// ---------- web search ----------

json webSearch(AppState& st, const std::string& forced, const std::string& q, std::string& err) {
    json results = json::array();
    if (trim(q).empty()) {
        err = "empty query";
        return results;
    }
    std::string pid = forced;
    if (pid.empty()) {
        for (auto& p : allProviders(st)) {
            if (p.kind != "search") continue;
            ProviderCfg cfg = providerCfg(st, p.id);
            if (cfg.enabled && !keysOf(cfg).empty()) {
                pid = p.id;
                break;
            }
        }
    }
    if (pid.empty()) {
        err = "no search provider configured (Manage → add a key for Brave, Tavily, Exa, Firecrawl, Linkup, Parallel, Serper, Google CSE or Jina)";
        return results;
    }
    Provider prov;
    if (!findAnyProvider(st, pid, prov)) {
        err = "unknown search provider: " + pid;
        return results;
    }
    ProviderCfg cfg = providerCfg(st, pid);
    auto sk = keysOf(cfg);
    if (sk.empty()) {
        err = pid + ": no key saved";
        return results;
    }
    auto pushRes = [&](const std::string& t, const std::string& u, const std::string& s) {
        if (u.empty()) return;
        results.push_back(json{{"title", t.empty() ? u : t}, {"url", u}, {"snippet", s}});
    };
    HttpReq req;
    req.receiveTimeoutMs = 20000;
    req.headers.push_back({"Accept", "application/json"});
    HttpResp resp;

    if (pid == "brave") {
        req.method = "GET";
        req.url = "https://api.search.brave.com/res/v1/web/search?q=" + urlEncode(q) + "&count=5";
        req.headers.push_back({"X-Subscription-Token", cfg.key});
        resp = httpRequest(req);
        if (resp.status == 200) {
            try {
                json j = json::parse(resp.body);
                if (j.contains("web") && j["web"].contains("results"))
                    for (auto& r : j["web"]["results"])
                        pushRes(r.value("title", ""), r.value("url", ""), r.value("description", ""));
            } catch (...) {
            }
        }
    } else if (pid == "tavily") {
        req.method = "POST";
        req.url = "https://api.tavily.com/search";
        req.headers.push_back({"Content-Type", "application/json"});
        req.headers.push_back({"Authorization", "Bearer " + cfg.key});
        req.body = json{{"api_key", cfg.key}, {"query", q}, {"max_results", 5}, {"include_answer", false}}.dump();
        resp = httpRequest(req);
        if (resp.status == 200) {
            try {
                json j = json::parse(resp.body);
                for (auto& r : j["results"])
                    pushRes(r.value("title", ""), r.value("url", ""), r.value("content", ""));
            } catch (...) {
            }
        }
    } else if (pid == "exa") {
        req.method = "POST";
        req.url = "https://api.exa.ai/search";
        req.headers.push_back({"Content-Type", "application/json"});
        req.headers.push_back({"x-api-key", cfg.key});
        req.body = json{{"query", q}, {"numResults", 5}, {"contents", json{{"text", json{{"maxCharacters", 600}}}}}}.dump();
        resp = httpRequest(req);
        if (resp.status == 200) {
            try {
                json j = json::parse(resp.body);
                for (auto& r : j["results"])
                    pushRes(r.value("title", ""), r.value("url", ""), r.value("text", ""));
            } catch (...) {
            }
        }
    } else if (pid == "firecrawl") {
        req.method = "POST";
        req.url = "https://api.firecrawl.dev/v1/search";
        req.headers.push_back({"Content-Type", "application/json"});
        req.headers.push_back({"Authorization", "Bearer " + cfg.key});
        req.body = json{{"query", q}, {"limit", 5}}.dump();
        resp = httpRequest(req);
        if (resp.status == 200) {
            try {
                json j = json::parse(resp.body);
                for (auto& r : j["data"])
                    pushRes(r.value("title", ""), r.value("url", ""), r.value("description", ""));
            } catch (...) {
            }
        }
    } else if (pid == "linkup") {
        req.method = "POST";
        req.url = "https://api.linkup.so/v1/search";
        req.headers.push_back({"Content-Type", "application/json"});
        req.headers.push_back({"Authorization", "Bearer " + cfg.key});
        req.body = json{{"q", q}, {"depth", "standard"}, {"outputType", "searchResults"}}.dump();
        resp = httpRequest(req);
        if (resp.status == 200) {
            try {
                json j = json::parse(resp.body);
                for (auto& r : j["results"])
                    pushRes(r.value("name", ""), r.value("url", ""), r.value("content", ""));
            } catch (...) {
            }
        }
    } else if (pid == "parallel") {
        req.method = "POST";
        req.url = "https://api.parallel.ai/v1beta/search";
        req.headers.push_back({"Content-Type", "application/json"});
        req.headers.push_back({"x-api-key", cfg.key});
        req.body = json{{"objective", q}, {"search_queries", json::array({q})}, {"max_results", 5}}.dump();
        resp = httpRequest(req);
        if (resp.status == 200) {
            try {
                json j = json::parse(resp.body);
                for (auto& r : j["results"]) {
                    std::string snip;
                    if (r.contains("excerpts") && r["excerpts"].is_array() && !r["excerpts"].empty())
                        snip = r["excerpts"][0].is_string() ? r["excerpts"][0].get<std::string>() : "";
                    pushRes(r.value("title", ""), r.value("url", ""), snip);
                }
            } catch (...) {
            }
        }
    } else if (pid == "serpsearch") {
        req.method = "GET";
        req.url = "https://serpapi.com/search.json?q=" + urlEncode(q) + "&num=5&api_key=" + urlEncode(cfg.key);
        resp = httpRequest(req);
        if (resp.status == 200) {
            try {
                json j = json::parse(resp.body);
                for (auto& r : j["organic_results"])
                    pushRes(r.value("title", ""), r.value("link", ""), r.value("snippet", ""));
            } catch (...) {
            }
        }
    } else if (pid == "serper") {
        req.method = "POST";
        req.url = "https://google.serper.dev/search";
        req.headers.push_back({"Content-Type", "application/json"});
        req.headers.push_back({"X-API-KEY", sk.front()});
        req.body = json{{"q", q}, {"num", 5}}.dump();
        resp = httpRequest(req);
        if (resp.status == 200) {
            try {
                json j = json::parse(resp.body);
                for (auto& r : j["organic"])
                    pushRes(r.value("title", ""), r.value("link", ""), r.value("snippet", ""));
            } catch (...) {
            }
        }
    } else if (pid == "googlecse") {
        std::string cx = trim(cfg.extra);
        if (cx.empty()) {
            err = "googlecse: set the search-engine ID (cx) in the provider's extra field";
            return results;
        }
        req.method = "GET";
        req.url = "https://www.googleapis.com/customsearch/v1?key=" + urlEncode(sk.front()) + "&cx=" +
                  urlEncode(cx) + "&q=" + urlEncode(q) + "&num=5";
        resp = httpRequest(req);
        if (resp.status == 200) {
            try {
                json j = json::parse(resp.body);
                for (auto& r : j["items"])
                    pushRes(r.value("title", ""), r.value("link", ""), r.value("snippet", ""));
            } catch (...) {
            }
        }
    } else if (pid == "jina") {
        req.method = "GET";
        req.url = "https://s.jina.ai/?q=" + urlEncode(q);
        req.headers.push_back({"Authorization", "Bearer " + sk.front()});
        resp = httpRequest(req);
        if (resp.status == 200) {
            try {
                json j = json::parse(resp.body);
                for (auto& r : j["data"])
                    pushRes(r.value("title", ""), r.value("url", ""), r.value("content", ""));
            } catch (...) {
            }
        }
    } else {
        err = pid + ": search protocol not implemented";
        return results;
    }

    if (resp.status != 200) {
        err = pid + " search failed: HTTP " + std::to_string(resp.status) + " " + extractApiError(resp.body);
    }
    return results;
}

// ---------- chain runner ----------

ChatRun runChain(AppState& st, std::vector<ChatMessage> msgs, const std::vector<std::string>& chain,
                 const std::string& forcedProvider, const std::string& forcedModel, ChatParams prm,
                 bool doSearch, const EmitFn& emit) {
    ChatRun run;
    std::string searchProvider;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        searchProvider = st.settings.searchProvider;
    }
    if (doSearch) {
        std::string q;
        for (auto it = msgs.rbegin(); it != msgs.rend(); ++it) {
            if (it->role == "user") {
                q = it->content;
                break;
            }
        }
        if (!q.empty()) {
            std::string serr;
            json results = webSearch(st, searchProvider, q, serr);
            if (results.is_array() && !results.empty()) {
                emit("search", json{{"results", results}});
                std::string block = "Web search results. Cite sources inline as [n] when you use them.\n\n";
                int n = 0;
                for (auto& r : results) {
                    n++;
                    block += "[" + std::to_string(n) + "] " + r.value("title", "") + " — " + r.value("url", "") +
                             "\n" + r.value("snippet", "") + "\n\n";
                }
                msgs.insert(msgs.begin(), ChatMessage{"system", block});
            } else if (!serr.empty()) {
                emit("search", json{{"error", serr}});
            }
        }
    }

    auto cands = resolveCandidates(st, chain, forcedProvider, forcedModel);
    if (cands.empty()) {
        run.error = "no routes available — enable a provider or set a chain in Settings";
        return run;
    }
    orderByHealth(st, cands);
    int64_t startMs = nowMs();
    int inTok = 0;
    for (auto& m : msgs) inTok += estTokens(m.content);
    auto finish = [&](bool ok) {
        UsageEvent ev;
        ev.ts = nowMs();
        ev.kind = "chat";
        ev.provider = run.provider;
        ev.model = run.model;
        ev.error = ok ? "" : run.error;
        ev.status = ok ? 200 : 502;
        ev.latencyMs = (int)(nowMs() - startMs);
        ev.inTokens = inTok;
        ev.outTokens = estTokens(run.text);
        ev.ttftMs = run.ttftMs;
        recordUsage(st, ev);
        return run;
    };
    int64_t deadline = nowMs() + 240000;
    std::vector<std::string> errs;
    std::set<std::string> tried;
    bool rerouted = false;
    bool ctxReroute = false;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        ctxReroute = st.settings.contextReroute;
    }
    for (size_t i = 0; i < cands.size(); ++i) {
        if (nowMs() > deadline) {
            errs.push_back("route deadline exceeded");
            break;
        }
        Candidate c = cands[i];
        tried.insert(c.provider);
        Provider prov;
        if (!findAnyProvider(st, c.provider, prov)) continue;
        const Provider* p = &prov;
        ProviderCfg cfg = providerCfg(st, c.provider);
        if (!cfg.enabled) continue;
        std::string berr;
        std::string base = providerBase(*p, cfg, berr);
        if (!berr.empty()) {
            errs.push_back(c.provider + ": " + berr);
            emit("fail", json{{"provider", c.provider}, {"model", c.model}, {"error", berr}});
            continue;
        }
        if (c.model.empty() && p->kind != "horde") {
            errs.push_back(c.provider + ": no model selected");
            continue;
        }
        emit("attempt", json{{"provider", c.provider}, {"model", c.model}, {"attempt", (int)i + 1},
                             {"total", (int)cands.size()}});
        bool committed = false;
        int64_t t0 = nowMs();
        auto onTok = [&](const std::string& t) -> bool {
            if (!committed) {
                committed = true;
                run.ttftMs = (int)(nowMs() - t0);
                emit("route", json{{"provider", c.provider}, {"model", c.model}});
            }
            run.text += t;
            emit("token", json{{"v", t}});
            return true;
        };
        auto ks = keysOf(cfg);
        if (ks.empty()) ks.push_back("");
        size_t startSlot = nextKeySlot(st, c.provider, ks.size());
        size_t keyTries = std::min<size_t>(ks.size(), 3);
        AttemptOutcome r;
        for (size_t k = 0; k < keyTries; ++k) {
            std::string key = ks[(startSlot + k) % ks.size()];
            if (!key.empty()) cfg.key = key;
            int64_t tk = nowMs();
            if (p->kind == "horde") r = attemptHorde(*p, cfg, base, c.model, msgs, prm, onTok);
            else if (p->api == "anthropic") r = attemptAnthropic(*p, cfg, base, c.model, msgs, prm, onTok);
            else r = attemptOpenAI(*p, cfg, base, c.model, msgs, prm, onTok);
            recordStat(st, c.provider, r.ok, (int)(nowMs() - tk), r.error);
            appendInspector(st, c.provider, c.model, "/chat/completions",
                            chatBodyFromMsgs(msgs, prm, c.model).dump(), r.status, r.error, (int)(nowMs() - tk));
            if (r.ok) break;
            // Rotate only when the rejection is key-scoped (bad key, per-key rate limit).
            // A missing model or a dead endpoint will fail the same way on every key.
            if (r.status != 401 && r.status != 403 && r.status != 429) break;
        }
        // Cool down the whole provider only when every key failed; a 429 from one
        // key that another key cleared is not a provider-wide outage.
        if (!r.ok) applyCooldown(st, c.provider, r.status, r.retryAfterSec);
        if (!r.ok && ctxReroute && !rerouted && isContextOverflow(r.status, r.error)) {
            rerouted = true;
            appendLongContext(st, cands, tried);
        }
        if (r.ok) {
            run.ok = true;
            run.provider = c.provider;
            run.model = c.model;
            return finish(true);
        }
        run.provider = c.provider;
        run.model = c.model;
        errs.push_back(c.provider + "/" + c.model + ": " + r.error);
        if (committed) {
            // Tokens already reached the client; keep what was written and splice the rest
            // from the next candidate instead of dropping the reply.
            emit("fail", json{{"provider", c.provider}, {"model", c.model}, {"error", r.error}, {"recovered", true}});
            continue;
        }
        emit("fail", json{{"provider", c.provider}, {"model", c.model}, {"error", r.error}});
    }
    run.error = errs.empty() ? "all routes failed" : errs.back();
    return finish(false);
}

int estTokens(const std::string& s) { return (int)(s.size() / 4) + 1; }

// ---------- UI request handlers ----------

json settingsJson(const Settings& s) {
    json quotas = json::object();
    for (auto& [id, q] : s.quotas)
        if (q.dailyReq || q.dailyTokens || q.monthlyReq || q.monthlyTokens)
            quotas[id] = json{{"dailyReq", q.dailyReq},
                              {"dailyTokens", q.dailyTokens},
                              {"monthlyReq", q.monthlyReq},
                              {"monthlyTokens", q.monthlyTokens}};
    json profiles = json::object();
    for (auto& [name, chain] : s.profiles)
        profiles[name] = chain;
    json clientKeys = json::array();
    for (auto& [key, ck] : s.clientKeys)
        clientKeys.push_back(json{{"key", key}, {"label", ck.label}, {"dailyReq", ck.dailyReq}});
    return json{{"chain", s.chain},
                {"temperature", s.temperature},
                {"maxTokens", s.maxTokens},
                {"requestTimeoutMs", s.requestTimeoutMs},
                {"systemPrompt", s.systemPrompt},
                {"useChain", s.useChain},
                {"webSearch", s.webSearch},
                {"searchProvider", s.searchProvider},
                {"lastProvider", s.lastProvider},
                {"lastModel", s.lastModel},
                {"apiPort", s.apiPort},
                {"apiHost", s.apiHost},
                {"apiToken", s.apiToken},
                {"autoStartServer", s.autoStartServer},
                {"visionFallback", s.visionFallback},
                {"runAtLogin", s.runAtLogin},
                {"autoUpdate", s.autoUpdate},
                {"catalogFeed", s.catalogFeed},
                {"responseCache", s.responseCache},
                {"toolShim", s.toolShim},
                {"contextReroute", s.contextReroute},
                {"semanticCache", s.semanticCache},
                {"semanticThreshold", s.semanticThreshold},
                {"requestLog", s.requestLog},
                {"dailyTokenBudget", s.dailyTokenBudget},
                {"quotas", quotas},
                {"profiles", profiles},
                {"clientKeys", clientKeys}};
}

ChatParams chatParamsFrom(const json& in, const Settings& s) {
    ChatParams prm;
    prm.temperature = in.contains("temperature") && in["temperature"].is_number() ? in["temperature"].get<double>() : s.temperature;
    prm.maxTokens = in.contains("maxTokens") && in["maxTokens"].is_number() ? in["maxTokens"].get<int>() : s.maxTokens;
    prm.timeoutMs = s.requestTimeoutMs;
    return prm;
}

void handleUiChat(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    json in = json::parse(req.body);
    auto msgs = parseMessages(in.value("messages", json::array()));
    if (msgs.empty()) {
        resp.sendJson(400, json{{"error", "messages required"}}.dump());
        return;
    }
    Settings S = snapshotSettings(st);
    ChatParams prm = chatParamsFrom(in, S);
    std::string provider = in.value("provider", std::string(""));
    std::string model = in.value("model", std::string(""));
    bool chainMode = in.value("chainMode", S.useChain);
    bool useSearch = in.value("webSearch", S.webSearch);
    std::vector<std::string> chain = S.chain;
    if (in.contains("chain") && in["chain"].is_array()) {
        chain.clear();
        for (auto& v : in["chain"])
            if (v.is_string()) chain.push_back(v.get<std::string>());
    }
    if (!S.systemPrompt.empty()) {
        bool hasSystem = !msgs.empty() && msgs.front().role == "system";
        if (!hasSystem) msgs.insert(msgs.begin(), ChatMessage{"system", S.systemPrompt});
    }
    if (!chainMode && provider != S.lastProvider) {
        {
            std::lock_guard<std::mutex> lk(st.mtx);
            st.settings.lastProvider = provider;
        }
        appSave(st);
    }

    resp.beginStream(200, "text/event-stream; charset=utf-8");
    auto emit = [&](const std::string& kind, const json& data) {
        json ev = data;
        ev["type"] = kind;
        resp.writeRaw("data: " + ev.dump() + "\n\n");
    };

    ChatRun run = runChain(st, msgs, chain, chainMode ? "" : provider, chainMode ? "" : model, prm, useSearch, emit);
    if (run.ok) {
        emit("done", json{{"provider", run.provider}, {"model", run.model}, {"chars", (int)run.text.size()}});
    } else {
        emit("error", json{{"message", run.error}});
    }
    resp.end();
}

void handleUiProviderTest(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    json in = json::parse(req.body);
    std::string id = in.value("id", std::string(""));
    Provider prov;
    if (!findAnyProvider(st, id, prov)) {
        resp.sendJson(404, json{{"ok", false}, {"error", "unknown provider"}}.dump());
        return;
    }
    const Provider* p = &prov;
    ProviderCfg cfg = providerCfg(st, id);
    if (p->kind == "chat" || p->kind == "horde") {
        if (keysOf(cfg).empty() && !p->keyless) {
            resp.sendJson(200, json{{"ok", false}, {"error", "no API key saved"}}.dump());
            return;
        }
        std::string err;
        json models = fetchModels(st, id, true, err);
        if (!err.empty()) {
            resp.sendJson(200, json{{"ok", false}, {"error", err}}.dump());
            return;
        }
        json sample = json::array();
        for (size_t i = 0; i < models.size() && i < 6; ++i) sample.push_back(models[i]);
        resp.sendJson(200, json{{"ok", true}, {"models", (int)models.size()}, {"sample", sample}}.dump());
        return;
    }
    if (keysOf(cfg).empty() && !p->keyless) {
        resp.sendJson(200, json{{"ok", false}, {"error", "no key saved"}}.dump());
        return;
    }
    resp.sendJson(200, json{{"ok", true}, {"models", 0}, {"note", "key stored — live check not available for this provider type"}}.dump());
}

std::string speechifyVoice(const std::string& v);

struct TtsResult {
    bool ok = false;
    std::string audio;
    std::string error;
};

const std::vector<std::string>& ttsProviderOrder() {
    static const std::vector<std::string> v = {"speechify", "elevenlabs", "deepgram", "cartesia"};
    return v;
}

TtsResult ttsSynthesize(AppState& st, const std::string& pid, const std::string& input, const std::string& voice) {
    TtsResult out;
    ProviderCfg cfg = providerCfg(st, pid);
    auto ks = keysOf(cfg);
    if (ks.empty()) {
        out.error = pid + ": no key saved";
        return out;
    }
    const std::string key = ks.front();
    HttpReq r;
    r.method = "POST";
    r.receiveTimeoutMs = 120000;
    r.headers.push_back({"Content-Type", "application/json"});
    if (pid == "speechify") {
        r.url = "https://api.sws.speechify.ai/v1/audio/speech";
        r.headers.push_back({"Authorization", "Bearer " + key});
        r.body = json{{"input", input}, {"voice_id", speechifyVoice(voice)}, {"audio_format", "mp3"}}.dump();
    } else if (pid == "elevenlabs") {
        std::string vid = voice;
        if (vid == "alloy" || vid == "nova") vid = "21m00Tcm4TlvDq8ikWAM";
        else if (vid == "onyx") vid = "pNInz6obpgDQGcFmaJgB";
        else if (vid == "echo") vid = "ErXwobaYiN019PkySvjV";
        else if (vid == "fable") vid = "EXAVITQu4vr4xnSDxMaL";
        else if (vid == "shimmer") vid = "MF3mGyEYCl7XYWbV9V6O";
        else if (vid.size() < 15) vid = "21m00Tcm4TlvDq8ikWAM";
        r.url = "https://api.elevenlabs.io/v1/text-to-speech/" + urlEncode(vid) + "?output_format=mp3_44100_128";
        r.headers.push_back({"xi-api-key", key});
        r.body = json{{"text", input}, {"model_id", "eleven_turbo_v2_5"}}.dump();
    } else if (pid == "deepgram") {
        std::string model = voice.rfind("aura-", 0) == 0 ? voice : "aura-asteria-en";
        r.url = "https://api.deepgram.com/v1/speak?model=" + urlEncode(model);
        r.headers.push_back({"Authorization", "Token " + key});
        r.body = json{{"text", input}}.dump();
    } else if (pid == "cartesia") {
        std::string vid = voice.find('-') != std::string::npos ? voice : "a0e99841-438c-4a64-b679-ae501e7d6091";
        r.url = "https://api.cartesia.ai/tts/bytes";
        r.headers.push_back({"X-API-Key", key});
        r.headers.push_back({"Cartesia-Version", "2025-04-16"});
        r.body = json{{"model_id", "sonic-2"},
                      {"transcript", input},
                      {"voice", json{{"mode", "id"}, {"id", vid}}},
                      {"output_format",
                       json{{"container", "mp3"}, {"bit_rate", 128000}, {"sample_rate", 44100}}}}
                     .dump();
    } else {
        out.error = pid + ": unsupported TTS provider";
        return out;
    }

    int64_t t0 = nowMs();
    HttpResp hr = httpRequest(r);
    UsageEvent ev;
    ev.ts = t0;
    ev.kind = "audio";
    ev.provider = pid;
    ev.status = hr.status;
    ev.latencyMs = (int)(nowMs() - t0);
    if (hr.status != 200) {
        out.error = pid + " HTTP " + std::to_string(hr.status) + ": " + extractApiError(hr.body);
        ev.error = out.error;
        recordUsage(st, ev);
        return out;
    }
    if (pid == "speechify") {
        try {
            json j = json::parse(hr.body);
            std::string b64 = j.value("audio_data", "");
            if (b64.empty() && j.contains("audio") && j["audio"].is_string()) b64 = j["audio"].get<std::string>();
            out.audio = base64Decode(b64);
        } catch (...) {
            out.audio.clear();
        }
        if (out.audio.empty()) {
            out.error = "speechify returned no audio";
            ev.error = out.error;
            recordUsage(st, ev);
            return out;
        }
    } else {
        out.audio = hr.body;
        if (out.audio.empty()) {
            out.error = pid + " returned empty audio";
            ev.error = out.error;
            recordUsage(st, ev);
            return out;
        }
    }
    recordUsage(st, ev);
    out.ok = true;
    return out;
}

void handleUiTts(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    json in = json::parse(req.body);
    std::string text = in.value("text", std::string(""));
    std::string voice = in.value("voice", std::string("henry"));
    if (trim(text).empty()) {
        resp.sendJson(400, json{{"error", "text required"}}.dump());
        return;
    }
    std::string lastErr = "save a TTS key in Manage (Speechify, ElevenLabs, Deepgram or Cartesia)";
    for (auto& pid : ttsProviderOrder()) {
        ProviderCfg cfg = providerCfg(st, pid);
        if (keysOf(cfg).empty()) continue;
        TtsResult t = ttsSynthesize(st, pid, text, voice);
        if (t.ok) {
            resp.send(200, "audio/mpeg", t.audio);
            return;
        }
        lastErr = t.error;
    }
    resp.sendJson(200, json{{"error", lastErr}}.dump());
}

void handleUiConfig(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    json in = json::parse(req.body);
    int oldPort = 0;
    std::string oldHost;
    int newPort = 0;
    std::string newHost;
    json settingsOut;
    bool wasRunning = st.apiServer.running();
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        auto& s = st.settings;
        oldPort = s.apiPort;
        oldHost = s.apiHost;
        if (in.contains("chain") && in["chain"].is_array()) {
            s.chain.clear();
            for (auto& v : in["chain"])
                if (v.is_string() && !trim(v.get<std::string>()).empty()) s.chain.push_back(trim(v.get<std::string>()));
        }
        if (in.contains("temperature") && in["temperature"].is_number())
            s.temperature = std::clamp(in["temperature"].get<double>(), 0.0, 2.0);
        if (in.contains("maxTokens") && in["maxTokens"].is_number())
            s.maxTokens = std::clamp(in["maxTokens"].get<int>(), 1, 65536);
        if (in.contains("requestTimeoutMs") && in["requestTimeoutMs"].is_number())
            s.requestTimeoutMs = std::clamp(in["requestTimeoutMs"].get<int>(), 5000, 600000);
        if (in.contains("systemPrompt") && in["systemPrompt"].is_string()) s.systemPrompt = in["systemPrompt"].get<std::string>();
        if (in.contains("useChain") && in["useChain"].is_boolean()) s.useChain = in["useChain"].get<bool>();
        if (in.contains("webSearch") && in["webSearch"].is_boolean()) s.webSearch = in["webSearch"].get<bool>();
        if (in.contains("searchProvider") && in["searchProvider"].is_string()) s.searchProvider = in["searchProvider"].get<std::string>();
        if (in.contains("apiPort") && in["apiPort"].is_number())
            s.apiPort = std::clamp(in["apiPort"].get<int>(), 1024, 65535);
        if (in.contains("apiHost") && in["apiHost"].is_string()) {
            std::string h = in["apiHost"].get<std::string>();
            s.apiHost = (h == "0.0.0.0") ? "0.0.0.0" : "127.0.0.1";
        }
        if (in.contains("apiToken") && in["apiToken"].is_string()) s.apiToken = in["apiToken"].get<std::string>();
        if (in.contains("autoStartServer") && in["autoStartServer"].is_boolean()) s.autoStartServer = in["autoStartServer"].get<bool>();
        if (in.contains("visionFallback") && in["visionFallback"].is_boolean()) s.visionFallback = in["visionFallback"].get<bool>();
        if (in.contains("runAtLogin") && in["runAtLogin"].is_boolean()) {
            s.runAtLogin = in["runAtLogin"].get<bool>();
            setRunAtLogin(s.runAtLogin);
        }
        if (in.contains("autoUpdate") && in["autoUpdate"].is_boolean()) s.autoUpdate = in["autoUpdate"].get<bool>();
        if (in.contains("catalogFeed") && in["catalogFeed"].is_boolean()) s.catalogFeed = in["catalogFeed"].get<bool>();
        if (in.contains("responseCache") && in["responseCache"].is_boolean()) {
            s.responseCache = in["responseCache"].get<bool>();
            if (!s.responseCache) {
                std::lock_guard<std::mutex> clk(st.cacheMtx);
                st.respCache.clear();
            }
        }
        if (in.contains("toolShim") && in["toolShim"].is_boolean()) s.toolShim = in["toolShim"].get<bool>();
        if (in.contains("contextReroute") && in["contextReroute"].is_boolean()) s.contextReroute = in["contextReroute"].get<bool>();
        if (in.contains("semanticCache") && in["semanticCache"].is_boolean()) {
            s.semanticCache = in["semanticCache"].get<bool>();
            if (!s.semanticCache) {
                std::lock_guard<std::mutex> clk(st.cacheMtx);
                st.semCache.clear();
            }
        }
        if (in.contains("semanticThreshold") && in["semanticThreshold"].is_number())
            s.semanticThreshold = std::clamp(in["semanticThreshold"].get<double>(), 0.5, 1.0);
        if (in.contains("requestLog") && in["requestLog"].is_boolean()) s.requestLog = in["requestLog"].get<bool>();
        if (in.contains("dailyTokenBudget") && in["dailyTokenBudget"].is_number())
            s.dailyTokenBudget = std::clamp(in["dailyTokenBudget"].get<int>(), 0, 1000000000);
        if (in.contains("profiles") && in["profiles"].is_object()) {
            s.profiles.clear();
            for (auto& [name, arr] : in["profiles"].items()) {
                if (name.empty() || name.size() > 32 || !arr.is_array()) continue;
                std::vector<std::string> chain;
                for (auto& v : arr) {
                    if (!v.is_string()) continue;
                    std::string e = trim(v.get<std::string>());
                    if (!e.empty()) chain.push_back(e);
                    if (chain.size() >= 40) break;
                }
                if (!chain.empty()) s.profiles[name] = chain;
            }
        }
        if (in.contains("clientKeys") && in["clientKeys"].is_array()) {
            s.clientKeys.clear();
            int n = 0;
            for (auto& v : in["clientKeys"]) {
                if (!v.is_object() || n >= 32) continue;
                std::string key = trim(v.value("key", std::string("")));
                if (key.empty() || key.size() > 128) continue;
                ClientKey ck;
                ck.label = trim(v.value("label", std::string("client")));
                if (ck.label.size() > 48) ck.label = ck.label.substr(0, 48);
                ck.dailyReq = v.contains("dailyReq") && v["dailyReq"].is_number()
                                  ? std::clamp(v["dailyReq"].get<int>(), 0, 100000000)
                                  : 0;
                s.clientKeys[key] = ck;
                n++;
            }
        }
        if (in.contains("quotas") && in["quotas"].is_object()) {
            s.quotas.clear();
            for (auto& [id, q] : in["quotas"].items()) {
                if (!q.is_object() || id.empty() || id.size() > 64) continue;
                auto num = [&](const char* k) {
                    if (!q.contains(k) || !q[k].is_number()) return 0;
                    return std::clamp(q[k].get<int>(), 0, 100000000);
                };
                QuotaCfg qc;
                qc.dailyReq = num("dailyReq");
                qc.dailyTokens = num("dailyTokens");
                qc.monthlyReq = num("monthlyReq");
                qc.monthlyTokens = num("monthlyTokens");
                if (qc.dailyReq || qc.dailyTokens || qc.monthlyReq || qc.monthlyTokens) s.quotas[id] = qc;
            }
        }
        if (in.contains("lastProvider") && in["lastProvider"].is_string()) s.lastProvider = in["lastProvider"].get<std::string>();
        if (in.contains("lastModel") && in["lastModel"].is_string()) s.lastModel = in["lastModel"].get<std::string>();
        // Binding to all interfaces with no credential would expose the API to the LAN.
        if (s.apiHost == "0.0.0.0" && s.apiToken.empty() && s.clientKeys.empty()) s.apiHost = "127.0.0.1";
        newPort = s.apiPort;
        newHost = s.apiHost;
        settingsOut = settingsJson(s);
    }
    appSave(st);
    {
        std::lock_guard<std::mutex> qlk(st.quotaMtx);
        quotaSaveLocked(st);
    }

    std::string restartErr;
    bool restarted = false;
    if (wasRunning && (oldPort != newPort || oldHost != newHost)) {
        stopApiServer(st);
        restarted = startApiServer(st, restartErr);
    }
    resp.sendJson(200, json{{"ok", true},
                            {"settings", settingsOut},
                            {"serverRestarted", restarted},
                            {"serverError", restartErr}}
                            .dump());
}

void handleUiServer(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    std::string action = req.param("action");
    json in;
    try {
        in = json::parse(req.body.empty() ? "{}" : req.body);
    } catch (...) {
        in = json::object();
    }
    if (in.contains("action") && in["action"].is_string()) action = in["action"].get<std::string>();
    if (action == "start") {
        std::string err;
        bool ok = startApiServer(st, err);
        if (ok) {
            std::lock_guard<std::mutex> lk(st.mtx);
            st.settings.autoStartServer = true;
        }
        appSave(st);
        resp.sendJson(200, json{{"ok", ok}, {"running", st.apiServer.running()}, {"error", err}}.dump());
        return;
    }
    if (action == "stop") {
        stopApiServer(st);
        {
            std::lock_guard<std::mutex> lk(st.mtx);
            st.settings.autoStartServer = false;
        }
        appSave(st);
        resp.sendJson(200, json{{"ok", true}, {"running", false}, {"error", ""}}.dump());
        return;
    }
    resp.sendJson(400, json{{"ok", false}, {"error", "unknown action"}}.dump());
}

void handleUiModels(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    std::string id = req.param("provider");
    bool force = req.param("force") == "1";
    Settings S = snapshotSettings(st);
    if (id.empty()) {
        resp.sendJson(400, json{{"error", "provider required"}}.dump());
        return;
    }
    if (id == "all") {
        json models = json::array();
        std::set<std::string> seen;
        for (auto& p : allProviders(st)) {
            if (p.kind != "chat" && p.kind != "horde") continue;
            ProviderCfg cfg = providerCfg(st, p.id);
            if (!cfg.enabled) continue;
            if (keysOf(cfg).empty() && !p.keyless) continue;
            std::string err;
            json list = fetchModels(st, p.id, false, err);
            for (auto& m : list) {
                auto s = m.get<std::string>();
                if (seen.insert(s).second) models.push_back(json::object({{"id", s}, {"provider", p.id}}));
            }
        }
        for (auto& c : S.chain)
            if (seen.insert(c).second) models.push_back(json::object({{"id", c}, {"provider", "chain"}}));
        resp.sendJson(200, json{{"models", models}}.dump());
        return;
    }
    std::string err;
    json models = fetchModels(st, id, force, err);
    json list = json::array();
    for (auto& m : models) list.push_back(json::object({{"id", m.get<std::string>()}, {"provider", id}}));
    resp.sendJson(200, json{{"models", list}, {"error", err}}.dump());
}

// ---------- key export / import ----------

std::string hostOf(const std::string& url) {
    std::string u = trim(url);
    auto s = u.find("://");
    if (s != std::string::npos) u = u.substr(s + 3);
    auto e = u.find_first_of("/?#");
    if (e != std::string::npos) u = u.substr(0, e);
    auto c = u.find(':');
    if (c != std::string::npos) u = u.substr(0, c);
    for (auto& ch : u) ch = (char)tolower((unsigned char)ch);
    return u;
}

json exportKeys(AppState& st) {
    std::map<std::string, ProviderCfg> provs;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        provs = st.providers;
    }
    json keys = json::array();
    for (auto& p : allProviders(st)) {
        auto it = provs.find(p.id);
        if (it == provs.end() || it->second.key.empty()) continue;
        auto& cfg = it->second;
        json e = {{"platform", p.id}, {"key", cfg.key}, {"label", p.name}, {"enabled", cfg.enabled}};
        if (!cfg.base.empty()) e["baseUrl"] = cfg.base;
        if (!cfg.extra.empty()) e["extra"] = cfg.extra;
        keys.push_back(e);
    }
    return json{{"version", 1}, {"exportedAt", nowIso()}, {"source", "XreeAI"}, {"keys", keys}};
}

json importKeys(AppState& st, const std::string& body) {
    json in = json::parse(body);
    struct Entry {
        std::string platform, key, label, base, extra;
    };
    std::vector<Entry> entries;
    if (in.contains("keys") && in["keys"].is_array()) {
        for (auto& e : in["keys"]) {
            if (!e.is_object()) continue;
            Entry en;
            for (auto k : {"platform", "provider", "id"})
                if (en.platform.empty() && e.contains(k) && e[k].is_string()) en.platform = e[k].get<std::string>();
            if (e.contains("key") && e["key"].is_string()) en.key = e["key"].get<std::string>();
            if (e.contains("label") && e["label"].is_string()) en.label = e["label"].get<std::string>();
            for (auto k : {"baseUrl", "base"})
                if (en.base.empty() && e.contains(k) && e[k].is_string()) en.base = e[k].get<std::string>();
            if (e.contains("extra") && e["extra"].is_string()) en.extra = e["extra"].get<std::string>();
            entries.push_back(en);
        }
    } else if (in.is_object()) {
        // Flat map of providerId -> key.
        for (auto& [k, v] : in.items()) {
            if (!v.is_string() || v.get<std::string>().empty()) continue;
            Entry en;
            en.platform = k;
            en.key = v.get<std::string>();
            entries.push_back(en);
        }
    }

    // Generic "endpoint not preset" slots for custom base URLs with no matching provider.
    std::vector<std::string> slots;
    for (auto id : {"freeai", "gizmo", "simplellm", "waterfall", "logfare", "keenable"})
        if (findProvider(id)) slots.push_back(id);

    json details = json::array();
    int imported = 0, skipped = 0;
    for (auto& en : entries) {
        std::string key = trim(en.key);
        if (key.empty()) {
            skipped++;
            details.push_back(json{{"platform", en.platform}, {"status", "skipped: empty key"}});
            continue;
        }
        std::string target;
        bool baseOverride = false;
        Provider known;
        if (findAnyProvider(st, en.platform, known)) {
            target = en.platform;
        } else {
            std::string bh = hostOf(en.base);
            if (!bh.empty()) {
                for (auto& p : allProviders(st)) {
                    if (hostOf(p.base) == bh) {
                        target = p.id;
                        break;
                    }
                }
            }
        }
        if (target.empty() && !trim(en.base).empty() && !slots.empty()) {
            target = slots.front();
            slots.erase(slots.begin());
            baseOverride = true;
        }
        if (target.empty()) {
            skipped++;
            details.push_back(json{{"platform", en.platform}, {"status", "skipped: no matching provider"}});
            continue;
        }
        {
            std::lock_guard<std::mutex> lk(st.mtx);
            auto& cfg = st.providers[target];
            cfg.key = key;
            cfg.enabled = true;
            if (baseOverride && !trim(en.base).empty()) cfg.base = trim(en.base);
            if (!trim(en.extra).empty()) cfg.extra = trim(en.extra);
        }
        imported++;
        details.push_back(json{{"platform", en.platform},
                               {"target", target},
                               {"status", baseOverride ? "imported with base override" : "imported"}});
    }
    if (imported) appSave(st);
    return json{{"ok", true},
                {"imported", imported},
                {"skipped", skipped},
                {"total", (int)entries.size()},
                {"details", details}};
}

// ---------- API server (OpenAI + Anthropic compatible) ----------

bool apiAuthorized(AppState& st, const HttpRequest& req, std::string* authToken = nullptr) {
    std::string token;
    std::vector<std::string> clientTokens;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        token = st.settings.apiToken;
        for (auto& [k, v] : st.settings.clientKeys) clientTokens.push_back(k);
    }
    if (token.empty() && clientTokens.empty()) {
        if (authToken) authToken->clear();
        return true;
    }
    std::string presented;
    std::string a = req.header("authorization");
    std::string prefix = "Bearer ";
    if (a.size() > prefix.size() && a.compare(0, prefix.size(), prefix) == 0) presented = a.substr(prefix.size());
    if (presented.empty()) presented = req.header("x-api-key");
    if (presented.empty()) presented = req.header("api-key");
    if (presented.empty()) return false;
    if (!token.empty() && presented == token) {
        if (authToken) *authToken = "master";
        return true;
    }
    for (auto& k : clientTokens) {
        if (presented == k) {
            if (authToken) *authToken = k;
            return true;
        }
    }
    return false;
}

json errBody(const std::string& msg) {
    return json{{"error", json{{"message", msg}, {"type", "xree_error"}}}};
}

struct ApiRoute {
    std::vector<std::string> chain;
    std::string forcedProvider, forcedModel;
};

ApiRoute resolveApiModel(AppState& st, const std::string& modelIn) {
    std::string m = trim(modelIn);
    std::vector<std::string> chain;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        chain = st.settings.chain;
    }
    if (m.empty() || m == "auto" || m == "chain" || m == "xree" || m == "xree-auto")
        return ApiRoute{chain, "", ""};
    // Named chain profile: "xree/<name>" or a bare profile name selects that chain.
    std::string pname = m.rfind("xree/", 0) == 0 ? m.substr(5) : m;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        auto it = st.settings.profiles.find(pname);
        if (!pname.empty() && it != st.settings.profiles.end() && !it->second.empty())
            return ApiRoute{it->second, "", ""};
    }
    size_t colon = m.find(':');
    if (colon != std::string::npos) {
        Provider known;
        if (findAnyProvider(st, m.substr(0, colon), known))
            return ApiRoute{{}, m.substr(0, colon), m.substr(colon + 1)};
    }
    return ApiRoute{{m}, "", ""};
}

std::string requestedModelFor(const json& in) {
    return in.value("model", std::string("auto"));
}

// ---------- passthrough helpers ----------

struct ApiPass {
    bool ok = false;
    int status = 0;
    std::string body, contentType, provider, model, error;
};

// Rewrites the model field for one candidate; drops "auto"/empty so the provider picks.
json bodyForCandidate(json b, const std::string& model) {
    if (b.contains("model") && (!b["model"].is_string() || b["model"].get<std::string>().empty() ||
                                b["model"].get<std::string>() == "auto"))
        b.erase("model");
    if (!model.empty() && model != "auto") b["model"] = model;
    return b;
}

// Chat requests that carry tools or non-text content must reach the provider intact,
// so they bypass aggregation (web search, message flattening) and pass through raw.
bool needsRawPassthrough(const json& in) {
    if (in.contains("tools") && in["tools"].is_array() && !in["tools"].empty()) return true;
    if (in.contains("functions") && in["functions"].is_array() && !in["functions"].empty()) return true;
    if (in.contains("tool_choice")) return true;
    return bodyHasImages(in);
}

// Ordered, deduped candidates for chat, health-sorted, with vision models fronted
// for image-bearing requests when the setting is on.
std::vector<Candidate> chatCandidates(AppState& st, const ApiRoute& route, const json& in, const Settings& S) {
    auto cands = resolveCandidates(st, route.chain, route.forcedProvider, route.forcedModel);
    if (route.forcedProvider.empty() && S.visionFallback && bodyHasImages(in)) {
        std::vector<Candidate> merged = supportedPicks(st, visionPicks());
        for (auto& c : cands) {
            bool dup = false;
            for (auto& m : merged)
                if (m.provider == c.provider) { dup = true; break; }
            if (!dup) merged.push_back(c);
        }
        cands = std::move(merged);
    }
    orderByHealth(st, cands);
    return cands;
}

// Posts the body to <provider base><suffix> along the candidate list until one answers 2xx.
// Appends long-context providers after a context-overflow rejection, and (when
// normalizeTools is set) rewrites text-embedded tool calls into real tool_calls.
ApiPass passThroughCands(AppState& st, const std::string& suffix, json body,
                         std::vector<Candidate> cands, const std::string& kind,
                         bool normalizeTools = false) {
    ApiPass out;
    std::string errs;
    std::set<std::string> tried;
    bool rerouted = false;
    bool toolsOn = false, ctxReroute = false;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        toolsOn = st.settings.toolShim;
        ctxReroute = st.settings.contextReroute;
    }
    for (size_t idx = 0; idx < cands.size(); ++idx) {
        Candidate c = cands[idx];
        tried.insert(c.provider);
        Provider p;
        if (!findAnyProvider(st, c.provider, p) || p.api != "openai") continue;
        ProviderCfg cfg = providerCfg(st, p.id);
        if (keysOf(cfg).empty() && !p.keyless) continue;
        std::string berr;
        std::string base = providerBase(p, cfg, berr);
        if (base.empty()) {
            errs += c.provider + ": " + berr + "; ";
            continue;
        }
        auto ks = keysOf(cfg);
        if (ks.empty()) ks.push_back("");
        size_t startSlot = nextKeySlot(st, p.id, ks.size());
        size_t keyTries = std::min<size_t>(ks.size(), 3);
        HttpResp hr;
        std::string bodyText;
        for (size_t k = 0; k < keyTries; ++k) {
            std::string key = ks[(startSlot + k) % ks.size()];
            if (!key.empty()) cfg.key = key;
            HttpReq r;
            r.method = "POST";
            r.url = base + suffix;
            r.headers.push_back({"Content-Type", "application/json"});
            applyAuth(r, p, cfg);
            bodyText = bodyForCandidate(body, c.model).dump();
            r.body = bodyText;
            r.receiveTimeoutMs = 180000;
            int64_t t0 = nowMs();
            hr = httpRequest(r);
            bool ok = hr.status >= 200 && hr.status < 300;
            int lat = (int)(nowMs() - t0);
            recordStat(st, p.id, ok, lat, ok ? "" : extractApiError(hr.body));
            appendInspector(st, p.id, c.model, suffix, bodyText, hr.status, ok ? "" : extractApiError(hr.body), lat);
            UsageEvent ev;
            ev.ts = nowMs();
            ev.kind = kind;
            ev.provider = p.id;
            ev.model = c.model;
            ev.status = hr.status;
            ev.latencyMs = lat;
            ev.error = ok ? "" : extractApiError(hr.body);
            ev.inTokens = estTokens(bodyText);
            ev.outTokens = ok ? estTokens(hr.body) : 0;
            recordUsage(st, ev);
            if (ok) break;
            if (hr.status != 401 && hr.status != 403 && hr.status != 429) break;
        }
        if (!(hr.status >= 200 && hr.status < 300))
            applyCooldown(st, p.id, hr.status, retryAfterFrom(hr.headers));
        if (hr.status >= 200 && hr.status < 300) {
            out.ok = true;
            out.status = hr.status;
            out.contentType = hr.headers.count("content-type") ? hr.headers.at("content-type") : "application/json";
            out.body = hr.body;
            out.provider = p.id;
            out.model = c.model;
            if (normalizeTools && toolsOn) {
                try {
                    json oj = json::parse(out.body);
                    normalizeToolCalls(oj);
                    out.body = oj.dump();
                } catch (...) {
                }
            }
            return out;
        }
        std::string apiErr = extractApiError(hr.body);
        errs += c.provider + (c.model.empty() ? "" : "/" + c.model) + " HTTP " + std::to_string(hr.status) + ": " +
                apiErr + "; ";
        if (ctxReroute && !rerouted && isContextOverflow(hr.status, apiErr)) {
            rerouted = true;
            appendLongContext(st, cands, tried);
        }
    }
    out.error = errs.empty() ? "no provider with a saved key supports this endpoint" : trim(errs);
    return out;
}

ApiPass passThrough(AppState& st, const std::string& suffix, json body,
                    const std::string& forcedProvider, const std::string& forcedModel) {
    std::vector<std::string> chain;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        chain = st.settings.chain;
    }
    auto cands = resolveCandidates(st, chain, forcedProvider, forcedModel);
    orderByHealth(st, cands);
    return passThroughCands(st, suffix, body, cands, "api");
}

// Streams an upstream OpenAI-compatible SSE response straight through to the client,
// failing over between candidates before the first byte commits.
bool streamPassthrough(AppState& st, std::vector<Candidate> cands, json body,
                       HttpResponse& resp, ChatRun& run, bool& sseOut) {
    std::string errs;
    bool downStarted = false;
    bool clientGone = false;
    int64_t startMs = nowMs();
    std::set<std::string> tried;
    bool rerouted = false;
    bool ctxReroute = false;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        ctxReroute = st.settings.contextReroute;
    }
    for (size_t idx = 0; idx < cands.size(); ++idx) {
        Candidate c = cands[idx];
        tried.insert(c.provider);
        if (clientGone) break;
        Provider prov;
        if (!findAnyProvider(st, c.provider, prov) || prov.api != "openai") continue;
        ProviderCfg cfg = providerCfg(st, c.provider);
        if (keysOf(cfg).empty() && !prov.keyless) continue;
        std::string berr;
        std::string base = providerBase(prov, cfg, berr);
        if (base.empty()) {
            errs += c.provider + ": " + berr + "; ";
            continue;
        }
        std::string reqBody = bodyForCandidate(body, c.model).dump();
        auto ks = keysOf(cfg);
        if (ks.empty()) ks.push_back("");
        size_t startSlot = nextKeySlot(st, prov.id, ks.size());
        size_t keyTries = std::min<size_t>(ks.size(), 3);
        bool committed = false;
        int lastStatus = 0, lastRetry = 0;
        for (size_t k = 0; k < keyTries && !clientGone; ++k) {
            std::string key = ks[(startSlot + k) % ks.size()];
            if (!key.empty()) cfg.key = key;
            HttpReq r;
            r.method = "POST";
            r.url = base + "/chat/completions";
            r.headers.push_back({"Content-Type", "application/json"});
            r.headers.push_back({"Accept", "text/event-stream"});
            applyAuth(r, prov, cfg);
            r.body = reqBody;
            r.receiveTimeoutMs = 180000;
            committed = false;
            int64_t t0 = nowMs();
            auto onStart = [&](int status, const std::map<std::string, std::string>& headers) -> bool {
                if (status >= 200 && status < 300) {
                    if (!downStarted) {
                        std::string ct = "text/event-stream; charset=utf-8";
                        auto it = headers.find("content-type");
                        if (it != headers.end() && it->second.find("application/json") != std::string::npos) {
                            ct = it->second;
                            sseOut = false;
                        } else {
                            sseOut = true;
                        }
                        resp.beginStream(200, ct);
                        downStarted = true;
                    }
                    committed = true;
                }
                return true;
            };
            auto onData = [&](const char* d, size_t n) -> bool {
                if (!committed) return true;
                if (run.ttftMs == 0) run.ttftMs = (int)(nowMs() - startMs);
                if (!resp.writeRaw(std::string(d, n))) {
                    clientGone = true;
                    return false;
                }
                return true;
            };
            HttpResp hr = httpRequestStream(r, onData, onStart);
            if (committed) {
                bool ok = hr.status >= 200 && hr.status < 300 && hr.error.empty() && !hr.aborted && !clientGone;
                recordStat(st, prov.id, ok, (int)(nowMs() - t0),
                           ok ? "" : (hr.error.empty() ? "stream interrupted" : hr.error));
                if (ok) {
                    run.ok = true;
                    run.provider = prov.id;
                    run.model = c.model;
                    run.text = hr.body;
                    UsageEvent ev;
                    ev.ts = nowMs();
                    ev.kind = "chat";
                    ev.provider = prov.id;
                    ev.model = c.model;
                    ev.status = 200;
                    ev.latencyMs = (int)(nowMs() - startMs);
                    ev.outTokens = estTokens(hr.body);
                    ev.ttftMs = run.ttftMs;
                    recordUsage(st, ev);
                    return true;
                }
                if (clientGone) break;
                // Bytes already reached the client: separate the dangling frame, splice the next candidate.
                resp.writeRaw("\n\n: xree failover\n\n");
                errs += c.provider + ": mid-stream " + (hr.error.empty() ? std::string("interrupted") : hr.error) + "; ";
                break;
            }
            std::string sErr = extractApiError(hr.body);
            recordStat(st, prov.id, false, (int)(nowMs() - t0), sErr);
            appendInspector(st, prov.id, c.model, "/chat/completions", reqBody, hr.status, sErr, (int)(nowMs() - t0));
            errs += c.provider + " HTTP " + std::to_string(hr.status) + ": " + sErr + "; ";
            lastStatus = hr.status;
            lastRetry = retryAfterFrom(hr.headers);
            if (ctxReroute && !rerouted && isContextOverflow(hr.status, sErr)) {
                rerouted = true;
                appendLongContext(st, cands, tried);
            }
            if (hr.status != 401 && hr.status != 403 && hr.status != 429) break;
        }
        if (clientGone) break;
        if (committed) continue;
        applyCooldown(st, prov.id, lastStatus, lastRetry);
    }
    run.error = errs.empty() ? "no provider with a saved key supports this endpoint" : trim(errs);
    UsageEvent ev;
    ev.ts = nowMs();
    ev.kind = "chat";
    ev.status = 502;
    ev.latencyMs = (int)(nowMs() - startMs);
    ev.error = run.error;
    recordUsage(st, ev);
    return false;
}

// Emits a complete (possibly tool-call) message as an SSE stream, so a tool request
// that had to go upstream non-streamed still reaches streaming clients correctly.
void synthesizeChatStream(HttpResponse& resp, const json& out, const std::string& id, int64_t created,
                          const std::string& model) {
    auto send = [&](const json& j) { resp.writeRaw("data: " + j.dump() + "\n\n"); };
    auto chunk = [&](const json& delta, const json& finish) {
        send(json{{"id", id},
                  {"object", "chat.completion.chunk"},
                  {"created", created},
                  {"model", model},
                  {"choices", json::array({{{"index", 0}, {"delta", delta}, {"finish_reason", finish}}})}});
    };
    chunk(json{{"role", "assistant"}}, nullptr);
    std::string fr = "stop";
    if (out.contains("choices") && out["choices"].is_array() && !out["choices"].empty()) {
        const json& ch = out["choices"][0];
        if (ch.contains("finish_reason") && ch["finish_reason"].is_string())
            fr = ch["finish_reason"].get<std::string>();
        if (ch.contains("message") && ch["message"].is_object()) {
            const json& msg = ch["message"];
            if (msg.contains("content") && msg["content"].is_string()) {
                std::string c = msg["content"].get<std::string>();
                if (!c.empty()) chunk(json{{"content", c}}, nullptr);
            }
            if (msg.contains("tool_calls") && msg["tool_calls"].is_array()) {
                json tcs = json::array();
                int i = 0;
                for (auto& tc : msg["tool_calls"]) {
                    tcs.push_back(json{{"index", i++},
                                       {"id", tc.value("id", std::string(""))},
                                       {"type", "function"},
                                       {"function", tc.value("function", json::object())}});
                }
                chunk(json{{"tool_calls", tcs}}, nullptr);
            }
        }
    }
    chunk(json::object(), fr);
    resp.writeRaw("data: [DONE]\n\n");
    resp.end();
}

void handleOpenAIChat(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    json in = json::parse(req.body);
    auto msgs = parseMessages(in.value("messages", json::array()));
    if (msgs.empty()) {
        resp.sendJson(400, errBody("messages is required").dump());
        return;
    }
    Settings S = snapshotSettings(st);
    std::string budgetWhy;
    if (budgetExceeded(st, &budgetWhy)) {
        resp.sendJson(429, errBody(budgetWhy).dump());
        return;
    }
    std::string modelRequested = requestedModelFor(in);
    bool stream = in.value("stream", false);
    ChatParams prm;
    prm.temperature = in.contains("temperature") && in["temperature"].is_number()
                          ? std::clamp(in["temperature"].get<double>(), 0.0, 2.0)
                          : S.temperature;
    if (in.contains("max_tokens") && in["max_tokens"].is_number())
        prm.maxTokens = std::clamp(in["max_tokens"].get<int>(), 1, 65536);
    else if (in.contains("max_completion_tokens") && in["max_completion_tokens"].is_number())
        prm.maxTokens = std::clamp(in["max_completion_tokens"].get<int>(), 1, 65536);
    else
        prm.maxTokens = S.maxTokens;
    prm.timeoutMs = S.requestTimeoutMs;
    ApiRoute route = resolveApiModel(st, modelRequested);
    std::string id = "chatcmpl-" + hexId(24);
    int64_t created = nowMs() / 1000;

    if (needsRawPassthrough(in)) {
        bool tools = requestHasTools(in);
        auto cands = chatCandidates(st, route, in, S);
        if (cands.empty()) {
            resp.sendJson(502, errBody("no routes available — enable a provider or set a chain").dump());
            return;
        }
        // Tool-bearing requests go upstream non-streamed so a shimmed text/tool result
        // can be normalized before it reaches the client; a stream is synthesized after.
        if (!stream || (tools && S.toolShim)) {
            ApiPass r = passThroughCands(st, "/chat/completions", in, cands, "chat", tools);
            if (!r.ok) {
                resp.sendJson(502, errBody(r.error).dump());
                return;
            }
            json out;
            try {
                out = json::parse(r.body);
            } catch (...) {
                resp.sendJson(502, errBody("provider returned a non-JSON completion").dump());
                return;
            }
            out["xree_route"] = json{{"provider", r.provider}, {"model", r.model}};
            if (!stream) {
                resp.sendJson(200, out.dump());
                return;
            }
            resp.beginStream(200, "text/event-stream; charset=utf-8");
            synthesizeChatStream(resp, out, id, created, modelRequested);
            return;
        }
        ChatRun run;
        bool sse = true;
        bool ok = streamPassthrough(st, cands, in, resp, run, sse);
        if (!ok && resp.started()) {
            resp.writeRaw("data: " + errBody(run.error).dump() + "\n\n");
            if (sse) resp.writeRaw("data: [DONE]\n\n");
            resp.end();
        } else if (!ok) {
            resp.sendJson(502, errBody(run.error).dump());
        } else {
            if (sse) resp.writeRaw("data: [DONE]\n\n");
            resp.end();
        }
        return;
    }

    if (!stream) {
        size_t ckey = 0;
        if (S.responseCache) {
            ckey = std::hash<std::string>{}(req.body);
            std::lock_guard<std::mutex> clk(st.cacheMtx);
            auto it = st.respCache.find(ckey);
            if (it != st.respCache.end()) {
                if (it->second.expires > nowMs()) {
                    resp.setHeader("X-Xree-Cache", "hit");
                    resp.send(200, "application/json", it->second.body);
                    return;
                }
                st.respCache.erase(it);
            }
        }
        std::string semNorm = in.value("model", std::string("")) + "|";
        if (S.semanticCache) {
            semNorm = normPromptBody(in);
            std::set<std::string> words = wordSet(semNorm);
            std::string model = in.value("model", std::string(""));
            std::lock_guard<std::mutex> clk(st.cacheMtx);
            int64_t now = nowMs();
            for (auto it = st.semCache.begin(); it != st.semCache.end();) {
                if (it->expires <= now) it = st.semCache.erase(it);
                else ++it;
            }
            for (auto& e : st.semCache) {
                if (e.model != model) continue;
                if (jaccard(words, wordSet(e.norm)) >= S.semanticThreshold) {
                    resp.setHeader("X-Xree-Cache", "semantic");
                    resp.send(200, "application/json", e.body);
                    return;
                }
            }
        }
        std::string text;
        ChatRun run = runChain(st, msgs, route.chain, route.forcedProvider, route.forcedModel, prm,
                               S.webSearch,
                               [&](const std::string& k, const json& d) {
                                   if (k == "token" && d.contains("v") && d["v"].is_string())
                                       text += d["v"].get<std::string>();
                               });
        if (!run.ok) {
            resp.sendJson(502, errBody(run.error).dump());
            return;
        }
        int pt = estTokens(req.body), ct = estTokens(text);
        json out = {{"id", id},
                    {"object", "chat.completion"},
                    {"created", created},
                    {"model", modelRequested},
                    {"choices", json::array({{{"index", 0},
                                              {"message", json{{"role", "assistant"}, {"content", text}}},
                                              {"finish_reason", "stop"}}})},
                    {"usage", json{{"prompt_tokens", pt}, {"completion_tokens", ct}, {"total_tokens", pt + ct}}},
                    {"xree_route", json{{"provider", run.provider}, {"model", run.model}}}};
        std::string outStr = out.dump();
        if (S.responseCache) {
            std::lock_guard<std::mutex> clk(st.cacheMtx);
            int64_t now = nowMs();
            if (st.respCache.size() >= 100) {
                for (auto it = st.respCache.begin(); it != st.respCache.end();) {
                    if (it->second.expires <= now) it = st.respCache.erase(it);
                    else ++it;
                }
                while (st.respCache.size() >= 100) st.respCache.erase(st.respCache.begin());
            }
            st.respCache[ckey] = AppState::CacheEntry{now + 600000, outStr};
        }
        if (S.semanticCache) {
            std::string model = in.value("model", std::string(""));
            std::lock_guard<std::mutex> clk(st.cacheMtx);
            int64_t now = nowMs();
            st.semCache.push_back(AppState::SemanticEntry{now + 600000, semNorm, model, outStr});
            while (st.semCache.size() > 200) st.semCache.erase(st.semCache.begin());
        }
        resp.sendJson(200, outStr);
        return;
    }

    resp.beginStream(200, "text/event-stream; charset=utf-8");
    auto send = [&](const json& j) { resp.writeRaw("data: " + j.dump() + "\n\n"); };
    auto chunk = [&](const json& delta, const std::string& finish) {
        json c = {{"id", id},
                  {"object", "chat.completion.chunk"},
                  {"created", created},
                  {"model", modelRequested},
                  {"choices", json::array({{{"index", 0}, {"delta", delta}, {"finish_reason", finish.empty() ? json(nullptr) : json(finish)}}})}};
        send(c);
    };
    chunk(json{{"role", "assistant"}}, "");
    ChatRun run = runChain(st, msgs, route.chain, route.forcedProvider, route.forcedModel, prm,
                           S.webSearch, [&](const std::string& k, const json& d) {
                               if (k == "token" && d.contains("v")) chunk(json{{"content", d["v"]}}, "");
                           });
    if (!run.ok) {
        send(errBody(run.error));
        resp.writeRaw("data: [DONE]\n\n");
        resp.end();
        return;
    }
    chunk(json::object(), "stop");
    resp.writeRaw("data: [DONE]\n\n");
    resp.end();
}

// ---------- Anthropic <-> OpenAI translation (tools + vision) ----------

json anthropicToOpenAI(const json& in) {
    json msgs = json::array();
    if (in.contains("system")) {
        std::string sys = contentToString(in["system"]);
        if (!sys.empty()) msgs.push_back(json{{"role", "system"}, {"content", sys}});
    }
    auto mapContent = [](const json& content, json& textOut, json& oaiParts, json& toolCalls,
                         json& toolMsgs) {
        if (content.is_string()) {
            textOut = content;
            return;
        }
        if (!content.is_array()) return;
        for (auto& b : content) {
            if (!b.is_object()) continue;
            std::string t = b.value("type", "");
            if (t == "text") {
                if (textOut.is_null()) textOut = "";
                textOut = textOut.get<std::string>() + b.value("text", "");
            } else if (t == "image") {
                json src = b.value("source", json::object());
                if (src.value("type", "") == "base64") {
                    std::string url = "data:" + src.value("media_type", "image/png") + ";base64," +
                                      src.value("data", "");
                    oaiParts.push_back(json{{"type", "image_url"}, {"image_url", json{{"url", url}}}});
                } else if (src.value("type", "") == "url") {
                    oaiParts.push_back(json{{"type", "image_url"}, {"image_url", json{{"url", src.value("url", "")}}}});
                }
            } else if (t == "tool_use") {
                toolCalls.push_back(json{{"id", b.value("id", "")},
                                         {"type", "function"},
                                         {"function", json{{"name", b.value("name", "")},
                                                           {"arguments", b.value("input", json::object()).dump()}}}});
            } else if (t == "tool_result") {
                std::string c = b.contains("content") ? contentToString(b["content"]) : "";
                toolMsgs.push_back(json{{"role", "tool"},
                                        {"tool_call_id", b.value("tool_use_id", "")},
                                        {"content", c}});
            }
        }
    };
    for (auto& m : in.value("messages", json::array())) {
        if (!m.is_object()) continue;
        std::string role = m.value("role", "user");
        json text = nullptr, parts = json::array(), calls = json::array(), tools = json::array();
        mapContent(m.value("content", json(nullptr)), text, parts, calls, tools);
        for (auto& tm : tools) msgs.push_back(tm);
        json omsg = json{{"role", role}};
        if (!parts.empty()) {
            if (text.is_string() && !text.get<std::string>().empty())
                parts.insert(parts.begin(), json{{"type", "text"}, {"text", text.get<std::string>()}});
            omsg["content"] = parts;
        } else if (text.is_string()) {
            omsg["content"] = text;
        } else {
            omsg["content"] = "";
        }
        if (!calls.empty()) omsg["tool_calls"] = calls;
        msgs.push_back(omsg);
    }
    json out = json{{"messages", msgs}, {"stream", in.value("stream", false)}};
    if (in.contains("model")) {
        std::string model = in.value("model", std::string("auto"));
        if (model != "auto") out["model"] = model;
    }
    if (in.contains("max_tokens")) out["max_tokens"] = in["max_tokens"];
    if (in.contains("temperature")) out["temperature"] = in["temperature"];
    if (in.contains("top_p")) out["top_p"] = in["top_p"];
    if (in.contains("stop_sequences")) out["stop"] = in["stop_sequences"];
    if (in.contains("tools") && in["tools"].is_array()) {
        json tools = json::array();
        for (auto& t : in["tools"]) {
            if (!t.is_object()) continue;
            tools.push_back(json{{"type", "function"},
                                 {"function", json{{"name", t.value("name", "")},
                                                   {"description", t.value("description", "")},
                                                   {"parameters", t.value("input_schema", json{{"type", "object"}})}}}});
        }
        out["tools"] = tools;
    }
    if (in.contains("tool_choice")) {
        json tc = in["tool_choice"];
        std::string type = tc.value("type", "");
        if (type == "any")
            out["tool_choice"] = "required";
        else if (type == "tool")
            out["tool_choice"] = json{{"type", "function"}, {"function", json{{"name", tc.value("name", "")}}}};
        else
            out["tool_choice"] = "auto";
    }
    return out;
}

std::string mapFinishReason(const std::string& fr) {
    if (fr == "tool_calls" || fr == "function_call") return "tool_use";
    if (fr == "length") return "max_tokens";
    if (fr == "content_filter") return "end_turn";
    return "end_turn";
}

json openAIToAnthropic(const json& o, const std::string& id, const std::string& model) {
    json content = json::array();
    std::string finish = "stop";
    if (o.contains("choices") && o["choices"].is_array() && !o["choices"].empty()) {
        auto& ch = o["choices"][0];
        auto& msg = ch["message"];
        std::string text = contentToString(msg.value("content", json("")));
        if (!text.empty()) content.push_back(json{{"type", "text"}, {"text", text}});
        if (msg.contains("tool_calls") && msg["tool_calls"].is_array()) {
            for (auto& tc : msg["tool_calls"]) {
                std::string args = tc["function"].value("arguments", "{}");
                json input;
                try { input = json::parse(args); } catch (...) { input = json{{"_raw", args}}; }
                content.push_back(json{{"type", "tool_use"},
                                       {"id", tc.value("id", "")},
                                       {"name", tc["function"].value("name", "")},
                                       {"input", input}});
            }
        }
        finish = ch.value("finish_reason", "stop");
    }
    int inTok = 0, outTok = 0;
    if (o.contains("usage")) {
        inTok = o["usage"].value("prompt_tokens", 0);
        outTok = o["usage"].value("completion_tokens", 0);
    }
    return json{{"id", id},
                {"type", "message"},
                {"role", "assistant"},
                {"model", model},
                {"content", content},
                {"stop_reason", mapFinishReason(finish)},
                {"stop_sequence", nullptr},
                {"usage", json{{"input_tokens", inTok}, {"output_tokens", outTok}}}};
}

struct AnthStreamState {
    int nextBlock = 0;
    int textBlock = -1;
    std::map<int, int> toolBlock;
    std::string stopReason = "end_turn";
};

void anthEvent(HttpResponse& resp, const std::string& ev, const json& data) {
    resp.writeRaw("event: " + ev + "\ndata: " + data.dump() + "\n\n");
}

void anthFeedChunk(AnthStreamState& S, HttpResponse& resp, const json& chunk) {
    if (!chunk.contains("choices") || !chunk["choices"].is_array() || chunk["choices"].empty()) return;
    auto& ch = chunk["choices"][0];
    std::string fr = ch.value("finish_reason", "");
    if (!fr.empty()) S.stopReason = mapFinishReason(fr);
    if (!ch.contains("delta") || !ch["delta"].is_object()) return;
    auto& d = ch["delta"];
    if (d.contains("content") && d["content"].is_string()) {
        std::string t = d["content"].get<std::string>();
        if (!t.empty()) {
            if (S.textBlock < 0) {
                S.textBlock = S.nextBlock++;
                anthEvent(resp, "content_block_start", json{{"type", "content_block_start"},
                                                            {"index", S.textBlock},
                                                            {"content_block", json{{"type", "text"}, {"text", ""}}}});
            }
            anthEvent(resp, "content_block_delta", json{{"type", "content_block_delta"},
                                                        {"index", S.textBlock},
                                                        {"delta", json{{"type", "text_delta"}, {"text", t}}}});
        }
    }
    if (d.contains("tool_calls") && d["tool_calls"].is_array()) {
        for (auto& tc : d["tool_calls"]) {
            int oi = tc.value("index", 0);
            if (!S.toolBlock.count(oi)) {
                S.toolBlock[oi] = S.nextBlock++;
                std::string id = tc.value("id", "call_" + std::to_string(oi));
                std::string name = tc.contains("function") ? tc["function"].value("name", "") : "";
                anthEvent(resp, "content_block_start", json{{"type", "content_block_start"},
                                                            {"index", S.toolBlock[oi]},
                                                            {"content_block", json{{"type", "tool_use"},
                                                                                   {"id", id},
                                                                                   {"name", name},
                                                                                   {"input", json::object()}}}});
            }
            if (tc.contains("function") && tc["function"].contains("arguments")) {
                std::string args = tc["function"]["arguments"].is_string()
                                       ? tc["function"]["arguments"].get<std::string>()
                                       : tc["function"]["arguments"].dump();
                if (!args.empty())
                    anthEvent(resp, "content_block_delta",
                              json{{"type", "content_block_delta"},
                                   {"index", S.toolBlock[oi]},
                                   {"delta", json{{"type", "input_json_delta"}, {"partial_json", args}}}});
            }
        }
    }
}

void anthFinish(AnthStreamState& S, HttpResponse& resp, bool ok) {
    if (!ok) {
        anthEvent(resp, "error", json{{"type", "error"}, {"error", json{{"type", "api_error"}, {"message", "upstream stream failed"}}}});
        return;
    }
    if (S.textBlock >= 0)
        anthEvent(resp, "content_block_stop", json{{"type", "content_block_stop"}, {"index", S.textBlock}});
    for (auto& kv : S.toolBlock)
        anthEvent(resp, "content_block_stop", json{{"type", "content_block_stop"}, {"index", kv.second}});
    anthEvent(resp, "message_delta",
              json{{"type", "message_delta"},
                   {"delta", json{{"stop_reason", S.stopReason}, {"stop_sequence", nullptr}}},
                   {"usage", json{{"output_tokens", 0}}}});
    anthEvent(resp, "message_stop", json{{"type", "message_stop"}});
}

// Relays upstream OpenAI SSE through the Anthropic event translator, failing over
// before the first committed byte.
bool anthropicStreamPassthrough(AppState& st, const std::vector<Candidate>& cands, json oaiBody,
                                HttpResponse& resp, const std::string& id, const std::string& model,
                                std::string& error) {
    std::string errs;
    bool downStarted = false;
    for (auto& c : cands) {
        Provider prov;
        if (!findAnyProvider(st, c.provider, prov) || prov.api != "openai") continue;
        ProviderCfg cfg = providerCfg(st, c.provider);
        if (keysOf(cfg).empty() && !prov.keyless) continue;
        std::string berr;
        std::string base = providerBase(prov, cfg, berr);
        if (base.empty()) { errs += c.provider + ": " + berr + "; "; continue; }
        HttpReq r;
        r.method = "POST";
        r.url = base + "/chat/completions";
        r.headers.push_back({"Content-Type", "application/json"});
        r.headers.push_back({"Accept", "text/event-stream"});
        applyAuth(r, prov, cfg);
        r.body = bodyForCandidate(oaiBody, c.model).dump();
        r.receiveTimeoutMs = 180000;
        bool committed = false;
        int64_t t0 = nowMs();
        std::string lineBuf;
        AnthStreamState SS;
        auto onStart = [&](int status, const std::map<std::string, std::string>&) -> bool {
            if (status >= 200 && status < 300) {
                if (!downStarted) {
                    resp.beginStream(200, "text/event-stream; charset=utf-8");
                    anthEvent(resp, "message_start",
                              json{{"type", "message_start"},
                                   {"message", json{{"id", id},
                                                    {"type", "message"},
                                                    {"role", "assistant"},
                                                    {"model", model},
                                                    {"content", json::array()},
                                                    {"stop_reason", nullptr},
                                                    {"stop_sequence", nullptr},
                                                    {"usage", json{{"input_tokens", 0}, {"output_tokens", 0}}}}}});
                    downStarted = true;
                }
                committed = true;
            }
            return true;
        };
        auto onData = [&](const char* data, size_t n) -> bool {
            if (!committed) return true;
            lineBuf.append(data, n);
            size_t pos;
            while ((pos = lineBuf.find("\n\n")) != std::string::npos) {
                std::string frame = lineBuf.substr(0, pos);
                lineBuf.erase(0, pos + 2);
                size_t dpos = frame.find("data:");
                if (dpos == std::string::npos) continue;
                std::string payload = trim(frame.substr(dpos + 5));
                if (payload.empty() || payload == "[DONE]") continue;
                try {
                    anthFeedChunk(SS, resp, json::parse(payload));
                } catch (...) {
                }
            }
            return true;
        };
        HttpResp hr = httpRequestStream(r, onData, onStart);
        if (committed) {
            bool ok = hr.status >= 200 && hr.status < 300 && hr.error.empty() && !hr.aborted;
            recordStat(st, prov.id, ok, (int)(nowMs() - t0), ok ? "" : (hr.error.empty() ? "stream interrupted" : hr.error));
            anthFinish(SS, resp, ok);
            if (ok) {
                UsageEvent ev;
                ev.ts = nowMs();
                ev.kind = "chat";
                ev.provider = prov.id;
                ev.model = c.model;
                ev.status = 200;
                recordUsage(st, ev);
                return true;
            }
            errs += c.provider + ": mid-stream " + (hr.error.empty() ? std::string("interrupted") : hr.error) + "; ";
            error = trim(errs);
            return false;
        }
        recordStat(st, prov.id, false, (int)(nowMs() - t0), extractApiError(hr.body));
        applyCooldown(st, prov.id, hr.status, retryAfterFrom(hr.headers));
        errs += c.provider + " HTTP " + std::to_string(hr.status) + ": " + extractApiError(hr.body) + "; ";
    }
    error = errs.empty() ? "no provider with a saved key supports this endpoint" : trim(errs);
    return false;
}

void handleAnthropicMessages(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    json in = json::parse(req.body);
    auto msgs = parseMessages(in.value("messages", json::array()));
    if (msgs.empty() && !in.contains("system")) {
        resp.sendJson(400, json{{"type", "error"}, {"error", json{{"type", "invalid_request_error"}, {"message", "messages is required"}}}}.dump());
        return;
    }
    if (in.contains("system")) {
        std::string sys = contentToString(in["system"]);
        if (!sys.empty()) msgs.insert(msgs.begin(), ChatMessage{"system", sys});
    }
    Settings S = snapshotSettings(st);
    std::string modelRequested = in.value("model", std::string("auto"));
    bool stream = in.value("stream", false);
    ChatParams prm;
    prm.temperature = in.contains("temperature") && in["temperature"].is_number()
                          ? std::clamp(in["temperature"].get<double>(), 0.0, 2.0)
                          : S.temperature;
    prm.maxTokens = in.contains("max_tokens") && in["max_tokens"].is_number()
                        ? std::clamp(in["max_tokens"].get<int>(), 1, 65536)
                        : 1024;
    prm.timeoutMs = S.requestTimeoutMs;
    ApiRoute route = resolveApiModel(st, modelRequested);
    std::string id = "msg_" + hexId(24);
    int pt = estTokens(req.body);
    std::string budgetWhy;
    if (budgetExceeded(st, &budgetWhy)) {
        resp.sendJson(429, json{{"type", "error"}, {"error", json{{"type", "rate_limit_error"}, {"message", budgetWhy}}}}.dump());
        return;
    }

    if (needsRawPassthrough(in)) {
        json oai = anthropicToOpenAI(in);
        auto cands = chatCandidates(st, route, in, S);
        if (cands.empty()) {
            resp.sendJson(502, json{{"type", "error"}, {"error", json{{"type", "api_error"}, {"message", "no routes available"}}}}.dump());
            return;
        }
        if (!stream) {
            ApiPass r = passThroughCands(st, "/chat/completions", oai, cands, "chat", requestHasTools(oai));
            if (!r.ok) {
                resp.sendJson(502, json{{"type", "error"}, {"error", json{{"type", "api_error"}, {"message", r.error}}}}.dump());
                return;
            }
            try {
                resp.sendJson(200, openAIToAnthropic(json::parse(r.body), id, modelRequested).dump());
            } catch (...) {
                resp.sendJson(502, json{{"type", "error"}, {"error", json{{"type", "api_error"}, {"message", "provider returned a non-JSON completion"}}}}.dump());
            }
            return;
        }
        std::string err;
        bool ok = anthropicStreamPassthrough(st, cands, oai, resp, id, modelRequested, err);
        if (!ok && !resp.started())
            resp.sendJson(502, json{{"type", "error"}, {"error", json{{"type", "api_error"}, {"message", err}}}}.dump());
        else
            resp.end();
        return;
    }

    if (!stream) {
        std::string text;
        ChatRun run = runChain(st, msgs, route.chain, route.forcedProvider, route.forcedModel, prm,
                               S.webSearch,
                               [&](const std::string& k, const json& d) {
                                   if (k == "token" && d.contains("v") && d["v"].is_string())
                                       text += d["v"].get<std::string>();
                               });
        if (!run.ok) {
            resp.sendJson(502, json{{"type", "error"}, {"error", json{{"type", "api_error"}, {"message", run.error}}}}.dump());
            return;
        }
        json out = {{"id", id},
                    {"type", "message"},
                    {"role", "assistant"},
                    {"model", modelRequested},
                    {"content", json::array({{{"type", "text"}, {"text", text}}})},
                    {"stop_reason", "end_turn"},
                    {"stop_sequence", nullptr},
                    {"usage", json{{"input_tokens", pt}, {"output_tokens", estTokens(text)}}}};
        resp.sendJson(200, out.dump());
        return;
    }

    resp.beginStream(200, "text/event-stream; charset=utf-8");
    auto sendEv = [&](const std::string& ev, const json& data) {
        resp.writeRaw("event: " + ev + "\ndata: " + data.dump() + "\n\n");
    };
    sendEv("message_start", json{{"type", "message_start"},
                                 {"message", json{{"id", id},
                                                  {"type", "message"},
                                                  {"role", "assistant"},
                                                  {"model", modelRequested},
                                                  {"content", json::array()},
                                                  {"stop_reason", nullptr},
                                                  {"stop_sequence", nullptr},
                                                  {"usage", json{{"input_tokens", pt}, {"output_tokens", 0}}}}}});
    sendEv("content_block_start", json{{"type", "content_block_start"}, {"index", 0}, {"content_block", json{{"type", "text"}, {"text", ""}}}});
    std::string text;
    ChatRun run = runChain(st, msgs, route.chain, route.forcedProvider, route.forcedModel, prm,
                           S.webSearch, [&](const std::string& k, const json& d) {
                               if (k == "token" && d.contains("v")) {
                                   text += d["v"].get<std::string>();
                                   sendEv("content_block_delta", json{{"type", "content_block_delta"},
                                                                      {"index", 0},
                                                                      {"delta", json{{"type", "text_delta"}, {"text", d["v"]}}}});
                               }
                           });
    if (!run.ok) {
        sendEv("error", json{{"type", "error"}, {"error", json{{"type", "api_error"}, {"message", run.error}}}});
        resp.end();
        return;
    }
    sendEv("content_block_stop", json{{"type", "content_block_stop"}, {"index", 0}});
    sendEv("message_delta", json{{"type", "message_delta"},
                                 {"delta", json{{"stop_reason", "end_turn"}, {"stop_sequence", nullptr}}},
                                 {"usage", json{{"output_tokens", estTokens(text)}}}});
    sendEv("message_stop", json{{"type", "message_stop"}});
    resp.end();
}

void handleEmbeddings(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    json in = json::parse(req.body);
    if (!in.contains("input")) {
        resp.sendJson(400, errBody("input is required").dump());
        return;
    }
    std::string modelIn = in.value("model", std::string(""));
    ApiRoute route = resolveApiModel(st, modelIn);
    std::vector<Candidate> cands = resolveCandidates(st, route.chain, route.forcedProvider, route.forcedModel);
    if (route.forcedProvider.empty() && (modelIn.empty() || modelIn == "auto")) {
        // Front known embedding-capable models so text-only chat providers aren't tried first.
        std::vector<Candidate> merged = supportedPicks(st, embeddingPicks());
        for (auto& c : cands) {
            bool dup = false;
            for (auto& m : merged)
                if (m.provider == c.provider) { dup = true; break; }
            if (!dup) merged.push_back(c);
        }
        cands = std::move(merged);
    }
    orderByHealth(st, cands);
    ApiPass r = passThroughCands(st, "/embeddings", in, cands, "embeddings");
    if (!r.ok) {
        resp.sendJson(502, errBody("embeddings: " + r.error).dump());
        return;
    }
    try {
        json out = json::parse(r.body);
        out["xree_route"] = json{{"provider", r.provider}, {"model", r.model}};
        resp.sendJson(200, out.dump());
    } catch (...) {
        resp.sendJson(502, errBody("provider returned a non-JSON embeddings response").dump());
    }
}

bool parseImageSize(const std::string& s, int& w, int& h) {
    size_t x = s.find('x');
    if (x == std::string::npos) return false;
    try {
        w = std::stoi(s.substr(0, x));
        h = std::stoi(s.substr(x + 1));
    } catch (...) {
        return false;
    }
    return w >= 64 && h >= 64 && w <= 2048 && h <= 2048;
}

void handleImagesGenerations(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    json in = json::parse(req.body);
    std::string prompt = trim(in.value("prompt", std::string("")));
    if (prompt.empty()) {
        resp.sendJson(400, errBody("prompt is required").dump());
        return;
    }
    std::string modelIn = in.value("model", std::string(""));
    ApiRoute route = resolveApiModel(st, modelIn);
    if (!route.forcedProvider.empty()) {
        ApiPass r = passThrough(st, "/images/generations", in, route.forcedProvider, route.forcedModel);
        if (!r.ok) {
            resp.sendJson(502, errBody("images: " + r.error).dump());
            return;
        }
        resp.send(200, "application/json", r.body);
        return;
    }
    int w = 1024, h = 1024;
    if (in.contains("size") && in["size"].is_string()) {
        int pw = 0, ph = 0;
        if (parseImageSize(in["size"].get<std::string>(), pw, ph)) {
            w = pw;
            h = ph;
        }
    }
    int n = 1;
    if (in.contains("n") && in["n"].is_number()) n = std::clamp(in["n"].get<int>(), 1, 4);
    std::string fmt = in.value("response_format", std::string("b64_json"));
    std::string model = (modelIn.empty() || modelIn == "auto") ? "flux" : modelIn;
    // Pollinations validates seed as int32; epoch-ms overflows it.
    int64_t baseSeed = (nowMs() & 0x7FFFFFFF);
    json data = json::array();
    for (int i = 0; i < n; ++i) {
        std::string url = "https://image.pollinations.ai/prompt/" + urlEncode(prompt) +
                          "?width=" + std::to_string(w) + "&height=" + std::to_string(h) +
                          "&nologo=true&seed=" + std::to_string(baseSeed + i);
        if (model != "flux") url += "&model=" + urlEncode(model);
        if (fmt == "url") {
            data.push_back(json{{"url", url}, {"revised_prompt", prompt}});
            continue;
        }
        HttpReq r;
        r.method = "GET";
        r.url = url;
        r.receiveTimeoutMs = 180000;
        HttpResp hr = httpRequest(r);
        if (hr.status != 200 || hr.body.empty()) {
            std::string err = "image generation failed via pollinations: HTTP " + std::to_string(hr.status) + " " +
                              extractApiError(hr.body) + (hr.error.empty() ? "" : " " + hr.error);
            UsageEvent ev;
            ev.ts = nowMs();
            ev.kind = "image";
            ev.provider = "pollinations";
            ev.model = model;
            ev.status = hr.status;
            ev.error = err;
            recordUsage(st, ev);
            resp.sendJson(502, errBody(err).dump());
            return;
        }
        data.push_back(json{{"b64_json", base64Encode(hr.body)}, {"revised_prompt", prompt}});
    }
    {
        UsageEvent ev;
        ev.ts = nowMs();
        ev.kind = "image";
        ev.provider = "pollinations";
        ev.model = model;
        ev.status = 200;
        recordUsage(st, ev);
    }
    resp.sendJson(200, json{{"created", nowMs() / 1000},
                            {"data", data},
                            {"xree_route", json{{"provider", "pollinations"}, {"model", model}}}}
                            .dump());
}

std::string speechifyVoice(const std::string& v) {
    if (v.empty() || v == "alloy" || v == "onyx") return "henry";
    if (v == "echo") return "brian";
    if (v == "fable" || v == "nova" || v == "shimmer") return "kristy";
    return v;
}

// Google's translate TTS caps a request near 200 chars; split on sentence breaks, then hard-wrap.
std::vector<std::string> ttsChunks(const std::string& text) {
    std::vector<std::string> out;
    std::string cur;
    size_t i = 0;
    while (i < text.size()) {
        size_t end = text.size();
        size_t cut = std::string::npos;
        if (i + 190 < text.size()) {
            for (size_t j = i + 190; j > i + 60; --j) {
                char c = text[j];
                if (c == '.' || c == '!' || c == '?' || c == ';' || c == '\n') {
                    cut = j + 1;
                    break;
                }
            }
            if (cut == std::string::npos) {
                cut = i + 190;
                while (cut > i && (text[cut] & 0xC0) == 0x80) --cut;
            }
            end = cut;
        }
        cur = trim(text.substr(i, end - i));
        if (!cur.empty()) out.push_back(cur);
        i = end;
        while (i < text.size() && (text[i] == ' ' || text[i] == '\n' || text[i] == '\t')) ++i;
    }
    return out;
}

void handleAudioSpeech(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    json in = json::parse(req.body);
    std::string input = trim(in.value("input", std::string("")));
    if (input.empty()) {
        resp.sendJson(400, errBody("input is required").dump());
        return;
    }
    if (input.size() > 4096) {
        resp.sendJson(400, errBody("input exceeds 4096 characters").dump());
        return;
    }
    std::string modelIn = in.value("model", std::string(""));
    std::string voice = in.value("voice", std::string("alloy"));
    ApiRoute route = resolveApiModel(st, modelIn);
    if (!route.forcedProvider.empty()) {
        ApiPass r = passThrough(st, "/audio/speech", in, route.forcedProvider, route.forcedModel);
        if (!r.ok) {
            resp.sendJson(502, errBody("speech: " + r.error).dump());
            return;
        }
        std::string ct = r.contentType.rfind("audio", 0) == 0 ? r.contentType : "audio/mpeg";
        resp.send(200, ct, r.body);
        return;
    }

    std::string spErr;
    for (auto& pid : ttsProviderOrder()) {
        ProviderCfg tcfg = providerCfg(st, pid);
        if (keysOf(tcfg).empty()) continue;
        TtsResult t = ttsSynthesize(st, pid, input, voice);
        if (t.ok) {
            resp.send(200, "audio/mpeg", t.audio);
            return;
        }
        spErr = t.error;
    }

    std::string mp3;
    for (auto& chunk : ttsChunks(input)) {
        HttpReq r;
        r.method = "GET";
        r.url = "https://translate.google.com/translate_tts?ie=UTF-8&client=tw-ob&tl=en&q=" + urlEncode(chunk);
        r.headers.push_back({"User-Agent", "Mozilla/5.0 (Windows NT 10.0; Win64; x64)"});
        r.receiveTimeoutMs = 60000;
        HttpResp hr = httpRequest(r);
        if (hr.status != 200 || hr.body.empty()) {
            std::string err = "keyless TTS failed: HTTP " + std::to_string(hr.status);
            if (!spErr.empty()) err += " (" + spErr + ")";
            err += " — save a TTS key in Manage (Speechify, ElevenLabs, Deepgram or Cartesia), or pin a provider with model 'provider:model'";
            UsageEvent ev;
            ev.ts = nowMs();
            ev.kind = "audio";
            ev.provider = "google-tts";
            ev.status = hr.status;
            ev.error = err;
            recordUsage(st, ev);
            resp.sendJson(502, errBody(err).dump());
            return;
        }
        mp3 += hr.body;
    }
    {
        UsageEvent ev;
        ev.ts = nowMs();
        ev.kind = "audio";
        ev.provider = "google-tts";
        ev.status = 200;
        recordUsage(st, ev);
    }
    resp.send(200, "audio/mpeg", mp3);
}

void handleV1Models(AppState& st, HttpResponse& resp) {
    Settings S = snapshotSettings(st);
    json list = json::array();
    std::set<std::string> seen;
    auto add = [&](const std::string& id, const std::string& owner) {
        if (id.empty() || !seen.insert(id).second) return;
        json j = {{"id", id}, {"object", "model"}, {"created", 0}, {"owned_by", owner}};
        json mi = modelInfo(id);
        for (auto& [k, v] : mi.items()) j[k] = v;
        list.push_back(j);
    };
    // Named chain profiles surface as selectable pseudo-models: xree/<name>.
    for (auto& [name, chain] : S.profiles) {
        if (name.empty() || chain.empty()) continue;
        add("xree/" + name, "xree-profile");
    }
    for (auto& c : S.chain) add(c, "xree-chain");
    for (auto& p : allProviders(st)) {
        if (p.kind != "chat" && p.kind != "horde") continue;
        ProviderCfg cfg = providerCfg(st, p.id);
        if (!cfg.enabled) continue;
        if (keysOf(cfg).empty() && !p.keyless) continue;
        std::string err;
        json models = fetchModels(st, p.id, false, err);
        for (auto& m : models) add(m.get<std::string>(), p.id);
    }
    resp.sendJson(200, json{{"object", "list"}, {"data", list}}.dump());
}

// ---- legacy /v1/completions ----

void handleCompletions(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    json in = json::parse(req.body);
    std::vector<ChatMessage> msgs;
    if (in.contains("prompt")) {
        if (in["prompt"].is_string()) {
            msgs.push_back({"user", in["prompt"].get<std::string>()});
        } else if (in["prompt"].is_array()) {
            std::string joined;
            for (auto& v : in["prompt"]) {
                if (!v.is_string()) continue;
                if (!joined.empty()) joined += "\n";
                joined += v.get<std::string>();
            }
            if (!joined.empty()) msgs.push_back({"user", joined});
        }
    }
    if (msgs.empty()) {
        resp.sendJson(400, errBody("prompt is required").dump());
        return;
    }
    Settings S = snapshotSettings(st);
    std::string modelRequested = in.value("model", std::string("auto"));
    bool stream = in.value("stream", false);
    ChatParams prm;
    prm.temperature = in.contains("temperature") && in["temperature"].is_number()
                          ? std::clamp(in["temperature"].get<double>(), 0.0, 2.0)
                          : S.temperature;
    prm.maxTokens = in.contains("max_tokens") && in["max_tokens"].is_number()
                        ? std::clamp(in["max_tokens"].get<int>(), 1, 65536)
                        : S.maxTokens;
    prm.timeoutMs = S.requestTimeoutMs;
    ApiRoute route = resolveApiModel(st, modelRequested);
    std::string id = "cmpl-" + hexId(24);
    int64_t created = nowMs() / 1000;
    std::string budgetWhy;
    if (budgetExceeded(st, &budgetWhy)) {
        resp.sendJson(429, errBody(budgetWhy).dump());
        return;
    }

    if (!stream) {
        std::string text;
        ChatRun run = runChain(st, msgs, route.chain, route.forcedProvider, route.forcedModel, prm, false,
                               [&](const std::string& k, const json& d) {
                                   if (k == "token" && d.contains("v") && d["v"].is_string())
                                       text += d["v"].get<std::string>();
                               });
        if (!run.ok) {
            resp.sendJson(502, errBody(run.error).dump());
            return;
        }
        int pt = estTokens(req.body), ct = estTokens(text);
        json out = {{"id", id},
                    {"object", "text_completion"},
                    {"created", created},
                    {"model", modelRequested},
                    {"choices", json::array({{{"index", 0}, {"text", text}, {"finish_reason", "stop"}}})},
                    {"usage", json{{"prompt_tokens", pt}, {"completion_tokens", ct}, {"total_tokens", pt + ct}}},
                    {"xree_route", json{{"provider", run.provider}, {"model", run.model}}}};
        resp.sendJson(200, out.dump());
        return;
    }

    resp.beginStream(200, "text/event-stream; charset=utf-8");
    auto send = [&](const json& j) { resp.writeRaw("data: " + j.dump() + "\n\n"); };
    ChatRun run = runChain(st, msgs, route.chain, route.forcedProvider, route.forcedModel, prm, false,
                           [&](const std::string& k, const json& d) {
                               if (k != "token" || !d.contains("v")) return;
                               json c = {{"id", id},
                                         {"object", "text_completion"},
                                         {"created", created},
                                         {"model", modelRequested},
                                         {"choices", json::array({{{"index", 0},
                                                                   {"text", d["v"]},
                                                                   {"finish_reason", nullptr}}})}};
                               send(c);
                           });
    if (!run.ok) {
        send(errBody(run.error));
    } else {
        json c = {{"id", id},
                  {"object", "text_completion"},
                  {"created", created},
                  {"model", modelRequested},
                  {"choices", json::array({{{"index", 0}, {"text", ""}, {"finish_reason", "stop"}}})}};
        send(c);
    }
    resp.writeRaw("data: [DONE]\n\n");
    resp.end();
}

// ---- /v1/responses (OpenAI Responses API) ----

void handleResponses(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    json in = json::parse(req.body);
    std::vector<ChatMessage> msgs;
    if (in.contains("instructions") && in["instructions"].is_string())
        msgs.push_back({"system", in["instructions"].get<std::string>()});
    if (in.contains("input")) {
        auto& inp = in["input"];
        if (inp.is_string()) {
            msgs.push_back({"user", inp.get<std::string>()});
        } else if (inp.is_array()) {
            for (auto& item : inp) {
                if (item.is_string()) {
                    msgs.push_back({"user", item.get<std::string>()});
                } else if (item.is_object()) {
                    std::string role = item.value("role", std::string("user"));
                    if (role == "developer") role = "system";
                    std::string text = item.contains("content") ? contentToString(item["content"]) : "";
                    if (!text.empty()) msgs.push_back({role, text});
                }
            }
        }
    }
    if (msgs.empty()) {
        resp.sendJson(400, errBody("input is required").dump());
        return;
    }
    Settings S = snapshotSettings(st);
    std::string modelRequested = in.value("model", std::string("auto"));
    bool stream = in.value("stream", false);
    ChatParams prm;
    prm.temperature = in.contains("temperature") && in["temperature"].is_number()
                          ? std::clamp(in["temperature"].get<double>(), 0.0, 2.0)
                          : S.temperature;
    prm.maxTokens = in.contains("max_output_tokens") && in["max_output_tokens"].is_number()
                        ? std::clamp(in["max_output_tokens"].get<int>(), 1, 65536)
                        : S.maxTokens;
    prm.timeoutMs = S.requestTimeoutMs;
    ApiRoute route = resolveApiModel(st, modelRequested);
    std::string id = "resp_" + hexId(24);
    std::string itemId = "msg_" + hexId(20);
    int64_t createdAt = nowMs() / 1000;
    int pt = estTokens(req.body);
    std::string budgetWhy;
    if (budgetExceeded(st, &budgetWhy)) {
        resp.sendJson(429, errBody(budgetWhy).dump());
        return;
    }

    auto responseObj = [&](const std::string& status, const std::string& text, bool complete) {
        json out = {{"id", id},
                    {"object", "response"},
                    {"created_at", createdAt},
                    {"status", status},
                    {"model", modelRequested},
                    {"output", json::array()},
                    {"usage", complete ? json{{"input_tokens", pt},
                                              {"output_tokens", estTokens(text)},
                                              {"total_tokens", pt + estTokens(text)}}
                                       : nullptr}};
        if (!text.empty() || complete) {
            out["output"] = json::array({{{"id", itemId},
                                          {"type", "message"},
                                          {"role", "assistant"},
                                          {"status", complete ? "completed" : "in_progress"},
                                          {"content", json::array({{{"type", "output_text"},
                                                                    {"text", text},
                                                                    {"annotations", json::array()}}})}}});
        }
        return out;
    };

    if (!stream) {
        std::string text;
        ChatRun run = runChain(st, msgs, route.chain, route.forcedProvider, route.forcedModel, prm, false,
                               [&](const std::string& k, const json& d) {
                                   if (k == "token" && d.contains("v") && d["v"].is_string())
                                       text += d["v"].get<std::string>();
                               });
        if (!run.ok) {
            resp.sendJson(502, errBody(run.error).dump());
            return;
        }
        json out = responseObj("completed", text, true);
        out["xree_route"] = json{{"provider", run.provider}, {"model", run.model}};
        resp.sendJson(200, out.dump());
        return;
    }

    resp.beginStream(200, "text/event-stream; charset=utf-8");
    auto ev = [&](const std::string& type, const json& data) {
        resp.writeRaw("event: " + type + "\ndata: " + data.dump() + "\n\n");
    };
    ev("response.created", json{{"type", "response.created"}, {"response", responseObj("in_progress", "", false)}});
    ev("response.in_progress", json{{"type", "response.in_progress"}, {"response", responseObj("in_progress", "", false)}});
    ev("response.output_item.added",
       json{{"type", "response.output_item.added"},
            {"output_index", 0},
            {"item", json{{"id", itemId}, {"type", "message"}, {"role", "assistant"}, {"status", "in_progress"}, {"content", json::array()}}}});
    ev("response.content_part.added",
       json{{"type", "response.content_part.added"},
            {"item_id", itemId},
            {"output_index", 0},
            {"content_index", 0},
            {"part", json{{"type", "output_text"}, {"text", ""}, {"annotations", json::array()}}}});
    std::string text;
    ChatRun run = runChain(st, msgs, route.chain, route.forcedProvider, route.forcedModel, prm, false,
                           [&](const std::string& k, const json& d) {
                               if (k != "token" || !d.contains("v") || !d["v"].is_string()) return;
                               std::string piece = d["v"].get<std::string>();
                               text += piece;
                               ev("response.output_text.delta",
                                  json{{"type", "response.output_text.delta"},
                                       {"item_id", itemId},
                                       {"output_index", 0},
                                       {"content_index", 0},
                                       {"delta", piece}});
                           });
    if (!run.ok) {
        ev("response.failed",
           json{{"type", "response.failed"},
                {"response", json{{"id", id}, {"object", "response"}, {"status", "failed"},
                                  {"error", json{{"code", "upstream_error"}, {"message", run.error}}}}}});
        resp.end();
        return;
    }
    ev("response.output_text.done",
       json{{"type", "response.output_text.done"}, {"item_id", itemId}, {"output_index", 0}, {"content_index", 0}, {"text", text}});
    ev("response.content_part.done",
       json{{"type", "response.content_part.done"},
            {"item_id", itemId},
            {"output_index", 0},
            {"content_index", 0},
            {"part", json{{"type", "output_text"}, {"text", text}, {"annotations", json::array()}}}});
    json finalItem = {{"id", itemId}, {"type", "message"}, {"role", "assistant"}, {"status", "completed"},
                      {"content", json::array({{{"type", "output_text"}, {"text", text}, {"annotations", json::array()}}})}};
    ev("response.output_item.done",
       json{{"type", "response.output_item.done"}, {"output_index", 0}, {"item", finalItem}});
    json done = responseObj("completed", text, true);
    done["xree_route"] = json{{"provider", run.provider}, {"model", run.model}};
    ev("response.completed", json{{"type", "response.completed"}, {"response", done}});
    resp.end();
}

// Replaces the value of one multipart/form-data field, leaving the rest of the
// upload byte-for-byte intact. Returns the original when the field is absent.
std::string rewriteMultipartField(const std::string& body, const std::string& field, const std::string& value) {
    std::string marker = "name=\"" + field + "\"";
    size_t p = body.find(marker);
    if (p == std::string::npos) return body;
    size_t val = body.find("\r\n\r\n", p);
    if (val == std::string::npos) return body;
    val += 4;
    size_t end = body.find("\r\n", val);
    if (end == std::string::npos) return body;
    std::string out = body.substr(0, val) + value + body.substr(end);
    return out;
}

bool multipartFilePart(const std::string& body, const std::string& ct, std::string& bytes, std::string& mime) {
    size_t bp = ct.find("boundary=");
    if (bp == std::string::npos) return false;
    std::string boundary = trim(ct.substr(bp + 9));
    if (!boundary.empty() && boundary.front() == '"') boundary.erase(0, 1);
    size_t q = boundary.find_first_of(";\"");
    if (q != std::string::npos) boundary.erase(q);
    if (boundary.empty()) return false;
    size_t p = body.find("name=\"file\"");
    if (p == std::string::npos) return false;
    size_t h = body.find("\r\n\r\n", p);
    if (h == std::string::npos) return false;
    size_t s = h + 4;
    size_t e = body.find("\r\n--" + boundary, s);
    if (e == std::string::npos) e = body.size();
    size_t cp = body.find("Content-Type:", p);
    if (cp != std::string::npos && cp < h) {
        size_t ce = body.find("\r\n", cp);
        mime = trim(body.substr(cp + 13, ce - (cp + 13)));
    }
    if (mime.empty()) mime = "application/octet-stream";
    bytes = body.substr(s, e - s);
    return !bytes.empty();
}

void handleTranscriptions(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    std::string ct = req.header("content-type");
    if (ct.empty()) {
        resp.sendJson(400, errBody("multipart/form-data body required").dump());
        return;
    }
    ProviderCfg cfg = providerCfg(st, "groq");
    auto ks = keysOf(cfg);
    ProviderCfg dcfg = providerCfg(st, "deepgram");
    auto dks = keysOf(dcfg);
    if (ks.empty() && dks.empty()) {
        resp.sendJson(502, errBody("transcription needs a Groq or Deepgram key (Manage)").dump());
        return;
    }
    if (ks.empty()) {
        std::string audio, mime;
        if (!multipartFilePart(req.body, ct, audio, mime)) {
            resp.sendJson(400, errBody("multipart/form-data with a 'file' part required").dump());
            return;
        }
        HttpReq dr;
        dr.method = "POST";
        dr.url = "https://api.deepgram.com/v1/listen?model=nova-3&smart_format=true";
        dr.headers.push_back({"Content-Type", mime});
        dr.headers.push_back({"Authorization", "Token " + dks.front()});
        dr.body = audio;
        dr.receiveTimeoutMs = 180000;
        int64_t dt0 = nowMs();
        HttpResp dhr = httpRequest(dr);
        bool dok = dhr.status >= 200 && dhr.status < 300;
        recordStat(st, "deepgram", dok, (int)(nowMs() - dt0), dok ? "" : extractApiError(dhr.body));
        if (dhr.status == 429) applyCooldown(st, "deepgram", 429, retryAfterFrom(dhr.headers));
        UsageEvent dev;
        dev.ts = nowMs();
        dev.kind = "audio";
        dev.provider = "deepgram";
        dev.model = "nova-3";
        dev.status = dhr.status;
        dev.latencyMs = (int)(nowMs() - dt0);
        dev.error = dok ? "" : extractApiError(dhr.body);
        recordUsage(st, dev);
        if (!dok) {
            resp.sendJson(dhr.status ? dhr.status : 502,
                          errBody("transcription (deepgram): " + extractApiError(dhr.body)).dump());
            return;
        }
        std::string transcript;
        try {
            json j = json::parse(dhr.body);
            transcript = j["results"]["channels"][0]["alternatives"][0].value("transcript", "");
        } catch (...) {
        }
        resp.sendJson(200,
                      json{{"text", transcript}, {"xree_route", json{{"provider", "deepgram"}, {"model", "nova-3"}}}}
                          .dump());
        return;
    }
    std::string body = rewriteMultipartField(req.body, "model", "whisper-large-v3-turbo");
    HttpReq r;
    r.method = "POST";
    r.url = "https://api.groq.com/openai/v1/audio/transcriptions";
    r.headers.push_back({"Content-Type", ct});
    r.headers.push_back({"Authorization", "Bearer " + ks.front()});
    r.body = body;
    r.receiveTimeoutMs = 180000;
    int64_t t0 = nowMs();
    HttpResp hr = httpRequest(r);
    bool ok = hr.status >= 200 && hr.status < 300;
    recordStat(st, "groq", ok, (int)(nowMs() - t0), ok ? "" : extractApiError(hr.body));
    if (hr.status == 429) applyCooldown(st, "groq", 429, retryAfterFrom(hr.headers));
    UsageEvent ev;
    ev.ts = nowMs();
    ev.kind = "audio";
    ev.provider = "groq";
    ev.model = "whisper-large-v3-turbo";
    ev.status = hr.status;
    ev.latencyMs = (int)(nowMs() - t0);
    ev.error = ok ? "" : extractApiError(hr.body);
    recordUsage(st, ev);
    if (!ok) {
        resp.sendJson(hr.status ? hr.status : 502, errBody("transcription: " + extractApiError(hr.body)).dump());
        return;
    }
    std::string outCt = hr.headers.count("content-type") ? hr.headers.at("content-type") : "application/json";
    resp.send(200, outCt, hr.body);
}

// ---- discovery ----

const char* kOpenApiJson = R"JSON({
  "openapi": "3.0.3",
  "info": {"title": "XreeAI local API", "version": "1.6.0", "description": "OpenAI- and Anthropic-compatible gateway over a free-tier provider chain."},
  "servers": [{"url": "/"}],
  "paths": {
    "/v1/chat/completions": {"post": {"summary": "OpenAI chat completions (stream + non-stream, tools, vision)", "requestBody": {"content": {"application/json": {"schema": {"type": "object"}}}}, "responses": {"200": {"description": "completion"}}}},
    "/v1/completions": {"post": {"summary": "Legacy OpenAI text completions", "responses": {"200": {"description": "text_completion"}}}},
    "/v1/responses": {"post": {"summary": "OpenAI Responses API (stream + non-stream)", "responses": {"200": {"description": "response"}}}},
    "/v1/messages": {"post": {"summary": "Anthropic Messages API (stream + non-stream, tools, vision)", "responses": {"200": {"description": "message"}}}},
    "/v1/messages/count_tokens": {"post": {"summary": "Approximate token count for an Anthropic request", "responses": {"200": {"description": "input_tokens"}}}},
    "/v1/embeddings": {"post": {"summary": "OpenAI embeddings", "responses": {"200": {"description": "embedding list"}}}},
    "/v1/images/generations": {"post": {"summary": "Image generation", "responses": {"200": {"description": "image"}}}},
    "/v1/audio/speech": {"post": {"summary": "Text to speech", "responses": {"200": {"description": "audio/mpeg"}}}},
    "/v1/audio/transcriptions": {"post": {"summary": "Speech to text via Groq Whisper or Deepgram Nova (multipart/form-data)", "responses": {"200": {"description": "transcript"}}}},
    "/v1/models": {"get": {"summary": "List models from the chain and enabled providers", "responses": {"200": {"description": "model list"}}}},
    "/health": {"get": {"summary": "Liveness probe", "responses": {"200": {"description": "ok"}}}}
  },
  "components": {"securitySchemes": {"bearer": {"type": "http", "scheme": "bearer"}, "xApiKey": {"type": "apiKey", "in": "header", "name": "x-api-key"}}}
})JSON";

const char* kApiDocsHtml = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>XreeAI API</title>
<style>
:root{color-scheme:dark}
body{margin:0;background:#0c0e12;color:#d8dee9;font:14px/1.55 ui-monospace,SFMono-Regular,Consolas,monospace}
main{max-width:880px;margin:0 auto;padding:40px 20px 80px}
h1{font-size:22px;letter-spacing:.02em}
p.lead{color:#8e9aae;margin:6px 0 28px}
.m{display:inline-block;padding:1px 8px;border-radius:4px;font-size:11px;font-weight:700;letter-spacing:.06em}
.post{background:#16324a;color:#7cc4ff}.get{background:#1d3a24;color:#8fe08f}
.ep{border:1px solid #1c212b;border-radius:8px;padding:14px 16px;margin:0 0 10px;background:#101318}
.ep code{font-size:14px;color:#e6edf7}
.ep .s{color:#8e9aae;margin-top:6px}
h2{margin:34px 0 12px;font-size:13px;text-transform:uppercase;letter-spacing:.12em;color:#6b7789}
pre{background:#101318;border:1px solid #1c212b;border-radius:8px;padding:16px;overflow:auto;font-size:12.5px}
a{color:#7cc4ff}
</style></head><body><main>
<h1>XreeAI local API</h1>
<p class="lead">OpenAI- and Anthropic-compatible gateway over a free-tier provider chain. Base URL: <code id="base"></code></p>
<h2>Endpoints</h2><div id="eps">loading…</div>
<h2>Quick start</h2>
<pre>curl http://127.0.0.1:8789/v1/chat/completions \
  -H "Content-Type: application/json" \
  -d '{"model":"auto","messages":[{"role":"user","content":"hello"}]}'</pre>
<p>OpenAPI document: <a href="/v1/openapi.json">/v1/openapi.json</a></p>
<script>
fetch('/v1/openapi.json').then(r=>r.json()).then(j=>{
  document.getElementById('base').textContent = location.origin;
  const box=document.getElementById('eps'); box.innerHTML='';
  for (const [path,ops] of Object.entries(j.paths)) {
    for (const [method,op] of Object.entries(ops)) {
      const d=document.createElement('div'); d.className='ep';
      d.innerHTML='<span class="m '+method+'">'+method.toUpperCase()+'</span> <code>'+path+'</code>'+
        '<div class="s">'+(op.summary||'')+'</div>';
      box.appendChild(d);
    }
  }
}).catch(e=>{document.getElementById('eps').textContent='failed to load spec: '+e});
</script>
</main></body></html>)HTML";

void apiRoutesImpl(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    setCorsIfLocal(req, resp);
    if (req.method == "OPTIONS") {
        resp.setHeader("Access-Control-Allow-Headers", "authorization, content-type, x-api-key, anthropic-version, anthropic-beta");
        resp.setHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
        resp.send(204, "", "");
        return;
    }
    if (req.method == "GET" && (req.path == "/v1/openapi.json" || req.path == "/openapi.json")) {
        resp.send(200, "application/json", kOpenApiJson);
        return;
    }
    if (req.method == "GET" && (req.path == "/v1/docs" || req.path == "/docs")) {
        resp.send(200, "text/html; charset=utf-8", kApiDocsHtml);
        return;
    }
    std::string authToken;
    if (!apiAuthorized(st, req, &authToken)) {
        resp.sendJson(401, errBody("invalid API key").dump());
        return;
    }
    if (authToken != "master") {
        std::string capWhy;
        if (!clientQuotaAllow(st, authToken, &capWhy)) {
            resp.sendJson(429, errBody(capWhy).dump());
            return;
        }
    }
    if (req.method == "GET" && req.path == "/metrics") {
        resp.send(200, "text/plain; version=0.0.4; charset=utf-8", metricsText(st));
        return;
    }
    if (req.path == "/health" || req.path == "/v1/health") {
        resp.sendJson(200, json{{"status", "ok"}, {"app", "XreeAI"}}.dump());
        return;
    }
    if (req.method == "GET" && (req.path == "/v1/models" || req.path == "/models")) {
        handleV1Models(st, resp);
        return;
    }
    if (req.method == "POST" && (req.path == "/v1/chat/completions" || req.path == "/chat/completions")) {
        handleOpenAIChat(st, req, resp);
        return;
    }
    if (req.method == "POST" && (req.path == "/v1/completions" || req.path == "/completions")) {
        handleCompletions(st, req, resp);
        return;
    }
    if (req.method == "POST" && (req.path == "/v1/responses" || req.path == "/responses")) {
        handleResponses(st, req, resp);
        return;
    }
    if (req.method == "POST" && (req.path == "/v1/audio/transcriptions" || req.path == "/audio/transcriptions")) {
        handleTranscriptions(st, req, resp);
        return;
    }
    if (req.method == "POST" && (req.path == "/v1/messages" || req.path == "/messages")) {
        handleAnthropicMessages(st, req, resp);
        return;
    }
    if (req.method == "POST" && req.path == "/v1/messages/count_tokens") {
        resp.sendJson(200, json{{"input_tokens", estTokens(req.body)}}.dump());
        return;
    }
    if (req.method == "POST" && (req.path == "/v1/embeddings" || req.path == "/embeddings")) {
        handleEmbeddings(st, req, resp);
        return;
    }
    if (req.method == "POST" && (req.path == "/v1/images/generations" || req.path == "/images/generations")) {
        handleImagesGenerations(st, req, resp);
        return;
    }
    if (req.method == "POST" && (req.path == "/v1/audio/speech" || req.path == "/audio/speech")) {
        handleAudioSpeech(st, req, resp);
        return;
    }
    resp.sendJson(404, errBody("unknown endpoint: " + req.path).dump());
}

}  // namespace

// ---------- public API ----------

void recordStat(AppState& st, const std::string& provider, bool ok, int latencyMs, const std::string& error) {
    if (provider.empty()) return;
    std::lock_guard<std::mutex> lk(st.statMtx);
    auto& s = st.stats[provider];
    if (ok) {
        s.ok++;
        s.consecFail = 0;
        s.emaMs = s.emaMs <= 0 ? latencyMs : s.emaMs * 0.7 + latencyMs * 0.3;
    } else {
        s.fail++;
        s.consecFail++;
        s.lastFailAt = nowMs();
        s.lastError = error.size() > 240 ? error.substr(0, 240) : error;
    }
}

void recordUsage(AppState& st, const UsageEvent& ev) {
    {
        std::lock_guard<std::mutex> lk(st.usageMtx);
        std::string day = nowDay();
        if (st.usageDay != day) {
            st.usageDay = day;
            st.usageToday.clear();
            st.clientKeyUsed.clear();
            st.budgetTokensToday = 0;
        }
        st.usage.push_front(ev);
        while (st.usage.size() > 200) st.usage.pop_back();
        bool ok = ev.status >= 200 && ev.status < 300 && !ev.provider.empty();
        if (ok) st.usageToday[ev.provider] += 1;
        if (ev.kind == "chat" || ev.kind == "api")
            st.budgetTokensToday += (int64_t)ev.inTokens + ev.outTokens;
        usageSaveLocked(st);
        {
            std::lock_guard<std::mutex> qlk(st.quotaMtx);
            quotaAddLocked(st, ev.provider, ev.inTokens + ev.outTokens, ok);
            quotaSaveLocked(st);
        }
    }
    appendRequestLog(st, ev);
}

// true when a > b, comparing dotted numeric components (leading "v" ignored).
static bool versionNewer(const std::string& a, const std::string& b) {
    auto parse = [](std::string v) {
        if (!v.empty() && (v[0] == 'v' || v[0] == 'V')) v.erase(0, 1);
        std::vector<int> out;
        size_t i = 0;
        while (i < v.size() && out.size() < 3) {
            size_t dot = v.find('.', i);
            std::string part = v.substr(i, dot == std::string::npos ? std::string::npos : dot - i);
            size_t dash = part.find('-');
            if (dash != std::string::npos) part = part.substr(0, dash);
            try {
                out.push_back(std::stoi(part));
            } catch (...) {
                out.push_back(0);
            }
            if (dot == std::string::npos) break;
            i = dot + 1;
        }
        while (out.size() < 3) out.push_back(0);
        return out;
    };
    return parse(a) > parse(b);
}

void checkForUpdate(AppState& st) {
    const std::string exe = exePath();
    if (exe.empty()) return;
    const std::string oldExe = exe + ".old";
    // An earlier run may have swapped the image; the renamed file is free now.
    DeleteFileW(widen(oldExe).c_str());

    HttpReq r;
    r.method = "GET";
    r.url = "https://api.github.com/repos/rfhwef/XreeAI/releases/latest";
    r.headers.push_back({"User-Agent", std::string("XreeAI/") + XREE_VERSION});
    r.headers.push_back({"Accept", "application/vnd.github+json"});
    r.receiveTimeoutMs = 15000;
    HttpResp hr = httpRequest(r);
    if (hr.status != 200) return;

    std::string tag, pageUrl, assetUrl, digest;
    try {
        json j = json::parse(hr.body);
        tag = j.value("tag_name", std::string(""));
        pageUrl = j.value("html_url", std::string(""));
        if (j.contains("assets") && j["assets"].is_array()) {
            for (auto& a : j["assets"]) {
                if (!a.is_object()) continue;
                if (a.value("name", std::string("")) == "XreeAI.exe") {
                    assetUrl = a.value("browser_download_url", std::string(""));
                    digest = a.value("digest", std::string(""));
                    break;
                }
            }
            if (assetUrl.empty()) {
                for (auto& a : j["assets"]) {
                    if (!a.is_object()) continue;
                    std::string name = a.value("name", std::string(""));
                    if (name.size() > 4 && name.compare(name.size() - 4, 4, ".exe") == 0) {
                        assetUrl = a.value("browser_download_url", std::string(""));
                        digest = a.value("digest", std::string(""));
                        break;
                    }
                }
            }
        }
    } catch (...) {
        return;
    }
    if (tag.empty()) return;

    const bool newer = versionNewer(tag, XREE_VERSION);
    // Only move forward; a local build ahead of (or equal to) the newest
    // published release is left alone.
    if (!newer) return;

    auto setBanner = [&] {
        std::lock_guard<std::mutex> lk(st.mtx);
        st.updateTag = tag;
        st.updateUrl = pageUrl;
    };

    if (digest.rfind("sha256:", 0) == 0) digest = digest.substr(7);
    std::transform(digest.begin(), digest.end(), digest.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    const bool digestOk = digest.size() == 64 &&
                          std::all_of(digest.begin(), digest.end(), [](unsigned char c) {
                              return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                          });
    if (!digestOk || assetUrl.empty()) {
        setBanner();
        return;
    }
    if (sha256File(exe) == digest) return;  // running the published build

    if (!st.settings.autoUpdate) {
        setBanner();
        return;
    }

    std::printf("XreeAI: downloading %s ...\n", tag.c_str());
    HttpReq dl;
    dl.method = "GET";
    dl.url = assetUrl;
    dl.headers.push_back({"User-Agent", std::string("XreeAI/") + XREE_VERSION});
    dl.receiveTimeoutMs = 180000;
    HttpResp body = httpRequest(dl);
    const std::string temp = pathJoin(st.dataDir, "XreeAI.update.tmp");
    if (body.status != 200 || body.body.empty() || !writeFileAtomic(temp, body.body)) {
        DeleteFileW(widen(temp).c_str());
        setBanner();
        return;
    }
    if (sha256File(temp) != digest) {
        std::printf("XreeAI: update rejected, SHA256 mismatch\n");
        DeleteFileW(widen(temp).c_str());
        setBanner();
        return;
    }
    // Rename-aside is the only way to replace a mapped image; the new file
    // lands at the original path and the next start deletes the .old copy.
    if (!MoveFileExW(widen(exe).c_str(), widen(oldExe).c_str(), MOVEFILE_REPLACE_EXISTING)) {
        std::printf("XreeAI: update blocked, cannot move running exe\n");
        DeleteFileW(widen(temp).c_str());
        setBanner();
        return;
    }
    if (!MoveFileW(widen(temp).c_str(), widen(exe).c_str())) {
        MoveFileW(widen(oldExe).c_str(), widen(exe).c_str());
        DeleteFileW(widen(temp).c_str());
        std::printf("XreeAI: update failed, previous exe restored\n");
        setBanner();
        return;
    }
    std::printf("XreeAI: updated on disk to %s, takes effect on next launch\n", tag.c_str());
}


// ---------- live catalog feed ----------

namespace {

const char* kCatalogDefaultUrl = "https://raw.githubusercontent.com/rfhwef/XreeAI/main/catalog.json";

bool validProviderId(const std::string& id) {
    if (id.size() < 2 || id.size() > 32) return false;
    if (!(id[0] >= 'a' && id[0] <= 'z')) return false;
    for (char c : id)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    return true;
}

bool safeHttpsUrl(const std::string& u) {
    return u.rfind("https://", 0) == 0 && u.size() <= 400 && u.find_first_of(" \r\n\t") == std::string::npos &&
           u.find('{') == std::string::npos;
}

std::string shortStr(const json& j, const char* key, size_t cap) {
    if (!j.contains(key) || !j[key].is_string()) return "";
    std::string s = j[key].get<std::string>();
    if (s.size() > cap) s.resize(cap);
    return s;
}

// Rebuilds the catalog from the compiled registry plus the feed's overrides.
// Anything that does not validate is dropped; the compiled registry stays intact.
bool installCatalogFeed(AppState& st, const json& feed, bool persist, std::string& err) {
    if (!feed.is_object() || !feed.contains("providers") || !feed["providers"].is_array()) {
        err = "feed has no providers array";
        return false;
    }
    if (feed["providers"].size() > 500) {
        err = "feed too large";
        return false;
    }
    std::vector<json> entries;
    for (auto& e : feed["providers"]) {
        if (!e.is_object()) continue;
        std::string id = shortStr(e, "id", 32);
        if (!validProviderId(id)) continue;
        std::string kind = shortStr(e, "kind", 16);
        std::string api = shortStr(e, "api", 16);
        std::string auth = shortStr(e, "auth", 16);
        std::string name = shortStr(e, "name", 80);
        std::string base = shortStr(e, "base", 400);
        if (!kind.empty() && kind != "chat" && kind != "horde" && kind != "search" && kind != "tts" &&
            kind != "vector" && kind != "other")
            continue;
        if (!api.empty() && api != "openai" && api != "anthropic") continue;
        if (!auth.empty() && auth != "bearer" && auth != "x-api-key" && auth != "apikey" && auth != "query" &&
            auth != "none")
            continue;
        if (!base.empty() && !safeHttpsUrl(base) && base.find("{account_id}") == std::string::npos) continue;
        if (!name.empty() && name.size() < 2) continue;
        entries.push_back(e);
    }
    if (entries.empty()) {
        err = "no valid provider entries in feed";
        return false;
    }

    std::vector<Provider> next = providerRegistry();
    std::vector<std::string> addedIds;
    for (auto& e : entries) {
        std::string id = shortStr(e, "id", 32);
        Provider* slot = nullptr;
        for (auto& p : next)
            if (p.id == id) {
                slot = &p;
                break;
            }
        Provider fresh;
        if (!slot) {
            // Feed-only providers must be usable on their own.
            fresh.id = id;
            fresh.name = shortStr(e, "name", 80);
            fresh.base = shortStr(e, "base", 400);
            fresh.auth = shortStr(e, "auth", 16);
            fresh.kind = shortStr(e, "kind", 16);
            fresh.api = shortStr(e, "api", 16);
            if (fresh.name.empty() || fresh.base.empty() || fresh.kind.empty()) continue;
            if (!e.contains("auth") || fresh.auth.empty()) fresh.auth = "bearer";
            if (!e.contains("api") || fresh.api.empty()) fresh.api = "openai";
            next.push_back(fresh);
            addedIds.push_back(id);
            continue;
        }
        if (e.contains("name") && !fresh.name.empty()) slot->name = shortStr(e, "name", 80);
        if (e.contains("base")) {
            std::string b = shortStr(e, "base", 400);
            if (b.empty() || safeHttpsUrl(b) || b.find("{account_id}") != std::string::npos) slot->base = b;
        }
        if (e.contains("auth") && !fresh.auth.empty()) slot->auth = shortStr(e, "auth", 16);
        if (e.contains("kind") && !fresh.kind.empty()) slot->kind = shortStr(e, "kind", 16);
        if (e.contains("api") && !fresh.api.empty()) slot->api = shortStr(e, "api", 16);
        if (e.contains("keysUrl")) slot->keysUrl = shortStr(e, "keysUrl", 300);
        if (e.contains("note")) slot->note = shortStr(e, "note", 240);
        if (e.contains("keyless") && e["keyless"].is_boolean()) slot->keyless = e["keyless"].get<bool>();
    }

    {
        std::lock_guard<std::mutex> lk(st.catalogMtx);
        st.catalog = std::move(next);
        st.catalogUpdated = shortStr(feed, "updated", 32);
        st.catalogFetchedAt = nowMs();
        st.catalogError.clear();
    }
    if (!addedIds.empty()) {
        std::lock_guard<std::mutex> lk(st.mtx);
        for (auto& id : addedIds)
            if (!st.providers.count(id)) st.providers[id] = ProviderCfg{};
    }
    if (persist)
        writeFileAtomic(pathJoin(st.dataDir, "catalog.json"),
                        json{{"fetchedAt", nowIso()}, {"feed", feed}}.dump());
    return true;
}

}  // namespace

int cooldownMs(AppState& st, const std::string& id) {
    std::lock_guard<std::mutex> lk(st.statMtx);
    auto it = st.cooldownUntil.find(id);
    if (it == st.cooldownUntil.end()) return 0;
    int64_t left = it->second - nowMs();
    return left > 0 ? (int)left : 0;
}

void fetchCatalog(AppState& st, bool force, std::string* errOut) {
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        if (!st.settings.catalogFeed && !force) return;
    }
    std::string url = kCatalogDefaultUrl;
    if (const char* env = std::getenv("XREE_CATALOG_URL"))
        if (*env) url = env;
    HttpReq r;
    r.method = "GET";
    r.url = url;
    r.headers.push_back({"User-Agent", std::string("XreeAI/") + XREE_VERSION});
    r.headers.push_back({"Accept", "application/json"});
    r.headers.push_back({"Cache-Control", "no-cache"});
    r.receiveTimeoutMs = 12000;
    HttpResp hr = httpRequest(r);
    std::string err;
    bool ok = false;
    if (hr.status != 200) {
        err = "catalog HTTP " + std::to_string(hr.status);
    } else if (hr.body.size() > 512 * 1024) {
        err = "catalog too large";
    } else {
        try {
            json feed = json::parse(hr.body);
            if (feed.contains("schema") && feed["schema"].is_number() && feed["schema"].get<int>() != 1)
                err = "unsupported catalog schema";
            else
                ok = installCatalogFeed(st, feed, true, err);
        } catch (...) {
            err = "catalog is not valid JSON";
        }
    }
    if (!ok) {
        std::lock_guard<std::mutex> lk(st.catalogMtx);
        st.catalogError = err;
    }
    if (errOut) *errOut = ok ? "" : err;
}

bool quotaBlocked(AppState& st, const std::string& id, std::string* why) {
    std::lock_guard<std::mutex> lk(st.mtx);
    auto qit = st.settings.quotas.find(id);
    if (qit == st.settings.quotas.end()) return false;
    std::lock_guard<std::mutex> qlk(st.quotaMtx);
    if (!quotaHitLocked(st, id)) return false;
    if (why) *why = id + " is paused — quota cap reached";
    return true;
}

json quotaStatusJson(AppState& st) {
    json out = json::object();
    // Seconds elapsed since UTC midnight, used to project when a daily cap will be hit.
    time_t t = time(nullptr);
    struct tm g;
    gmtime_s(&g, &t);
    double elapsed = std::max(1.0, g.tm_hour * 3600.0 + g.tm_min * 60.0 + g.tm_sec);
    auto eta = [&](int cap, int used) -> int64_t {
        if (cap <= 0 || used <= 0 || used >= cap) return -1;
        double rate = used / elapsed;  // units per second so far today
        if (rate <= 0) return -1;
        return (int64_t)((cap - used) / rate);
    };
    std::lock_guard<std::mutex> lk(st.mtx);
    std::lock_guard<std::mutex> qlk(st.quotaMtx);
    for (auto& [id, q] : st.settings.quotas) {
        auto& c = st.quotaUsed[id];
        quotaRollLocked(c);
        double pressure = 0.0;
        if (q.dailyReq > 0) pressure = std::max(pressure, (double)c.dayReq / q.dailyReq);
        if (q.dailyTokens > 0) pressure = std::max(pressure, (double)c.dayTokens / q.dailyTokens);
        if (q.monthlyReq > 0) pressure = std::max(pressure, (double)c.monthReq / q.monthlyReq);
        if (q.monthlyTokens > 0) pressure = std::max(pressure, (double)c.monthTokens / q.monthlyTokens);
        out[id] = json{{"dailyReq", q.dailyReq},
                       {"dailyTokens", q.dailyTokens},
                       {"monthlyReq", q.monthlyReq},
                       {"monthlyTokens", q.monthlyTokens},
                       {"dayReq", c.dayReq},
                       {"dayTokens", c.dayTokens},
                       {"monthReq", c.monthReq},
                       {"monthTokens", c.monthTokens},
                       {"dayReqEtaSec", eta(q.dailyReq, c.dayReq)},
                       {"dayTokEtaSec", eta(q.dailyTokens, c.dayTokens)},
                       {"pressure", pressure},
                       {"blocked", quotaHitLocked(st, id)}};
    }
    return out;
}

ProviderCfg providerCfg(AppState& st, const std::string& id) {
    std::lock_guard<std::mutex> lk(st.mtx);
    auto it = st.providers.find(id);
    return it == st.providers.end() ? ProviderCfg{} : it->second;
}

json appStateJson(AppState& st) {
    Settings S = snapshotSettings(st);
    json providers = json::array();
    for (auto& p : allProviders(st)) {
        ProviderCfg cfg;
        {
            std::lock_guard<std::mutex> lk(st.mtx);
            auto it = st.providers.find(p.id);
            if (it != st.providers.end()) cfg = it->second;
        }
        ProviderStat stt;
        {
            std::lock_guard<std::mutex> lk(st.statMtx);
            auto it = st.stats.find(p.id);
            if (it != st.stats.end()) stt = it->second;
        }
        bool custom = p.id.rfind("custom-", 0) == 0;
        json pj = {{"id", p.id},       {"name", p.name},         {"kind", p.kind},
                   {"base", p.base},   {"auth", p.auth},         {"keysUrl", p.keysUrl},
                   {"keyless", p.keyless}, {"note", p.note},      {"enabled", cfg.enabled},
                   {"api", p.api},     {"custom", custom},
                   {"keySet", !keysOf(cfg).empty()},
                   {"keyCount", (int)keysOf(cfg).size()},
                   {"cooldownMs", cooldownMs(st, p.id)},
                   {"keyHint", cfg.key.size() > 8 ? cfg.key.substr(0, 4) + "…" + cfg.key.substr(cfg.key.size() - 4)
                                                  : (cfg.key.empty() ? "" : "set")},
                   {"baseOverride", cfg.base},
                   {"extra", cfg.extra},
                   {"health", json{{"ok", stt.ok},
                                   {"fail", stt.fail},
                                   {"emaMs", (int)stt.emaMs},
                                   {"consecFail", stt.consecFail},
                                   {"lastError", stt.lastError}}}};
        providers.push_back(pj);
    }
    json settings = settingsJson(S);
    json upd = nullptr;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        if (!st.updateTag.empty()) upd = json{{"latest", st.updateTag}, {"url", st.updateUrl}};
    }
    json catalog;
    {
        std::lock_guard<std::mutex> lk(st.catalogMtx);
        catalog = json{{"count", (int)st.catalog.size()},
                       {"updated", st.catalogUpdated},
                       {"fetchedAt", st.catalogFetchedAt},
                       {"error", st.catalogError}};
    }
    int64_t budgetUsed = 0;
    {
        std::lock_guard<std::mutex> lk(st.usageMtx);
        budgetUsed = st.budgetTokensToday;
    }
    json state = {{"app", "XreeAI"},
                  {"version", XREE_VERSION},
                  {"uiPort", st.uiPort},
                  {"dataDir", st.dataDir},
                  {"apiRunning", st.apiServer.running()},
                  {"settings", settings},
                  {"chain", S.chain},
                  {"update", upd},
                  {"catalog", catalog},
                  {"quotaUsed", quotaStatusJson(st)},
                  {"budget", json{{"limit", S.dailyTokenBudget}, {"used", budgetUsed}}},
                  {"providers", providers}};
    return state;
}

void appInit(AppState& st, const std::string& dataDir) {
    st.dataDir = dataDir;
    ensureDir(dataDir);
    st.configPath = pathJoin(dataDir, "config.json");
    st.catalog = providerRegistry();
    for (auto& p : st.catalog) st.providers[p.id] = ProviderCfg{};

    std::string raw = readFile(st.configPath);
    if (!raw.empty()) {
        try {
        json j = json::parse(raw);
        if (j.contains("settings") && j["settings"].is_object()) {
            auto& s = j["settings"];
            auto& S = st.settings;
            if (s.contains("chain") && s["chain"].is_array()) {
                S.chain.clear();
                for (auto& v : s["chain"])
                    if (v.is_string() && !trim(v.get<std::string>()).empty())
                        S.chain.push_back(trim(v.get<std::string>()));
            }
            if (s.contains("temperature") && s["temperature"].is_number()) S.temperature = s["temperature"].get<double>();
            if (s.contains("maxTokens") && s["maxTokens"].is_number()) S.maxTokens = s["maxTokens"].get<int>();
            if (s.contains("requestTimeoutMs") && s["requestTimeoutMs"].is_number()) S.requestTimeoutMs = s["requestTimeoutMs"].get<int>();
            if (s.contains("systemPrompt") && s["systemPrompt"].is_string()) S.systemPrompt = s["systemPrompt"].get<std::string>();
            if (s.contains("useChain") && s["useChain"].is_boolean()) S.useChain = s["useChain"].get<bool>();
            if (s.contains("webSearch") && s["webSearch"].is_boolean()) S.webSearch = s["webSearch"].get<bool>();
            if (s.contains("searchProvider") && s["searchProvider"].is_string()) S.searchProvider = s["searchProvider"].get<std::string>();
            if (s.contains("lastProvider") && s["lastProvider"].is_string()) S.lastProvider = s["lastProvider"].get<std::string>();
            if (s.contains("lastModel") && s["lastModel"].is_string()) S.lastModel = s["lastModel"].get<std::string>();
            if (s.contains("apiPort") && s["apiPort"].is_number()) S.apiPort = std::clamp(s["apiPort"].get<int>(), 1024, 65535);
            if (s.contains("apiHost") && s["apiHost"].is_string()) S.apiHost = s["apiHost"].get<std::string>() == "0.0.0.0" ? "0.0.0.0" : "127.0.0.1";
            if (s.contains("apiToken") && s["apiToken"].is_string()) S.apiToken = s["apiToken"].get<std::string>();
            if (s.contains("autoStartServer") && s["autoStartServer"].is_boolean()) S.autoStartServer = s["autoStartServer"].get<bool>();
            if (s.contains("visionFallback") && s["visionFallback"].is_boolean()) S.visionFallback = s["visionFallback"].get<bool>();
            if (s.contains("runAtLogin") && s["runAtLogin"].is_boolean()) S.runAtLogin = s["runAtLogin"].get<bool>();
            if (s.contains("autoUpdate") && s["autoUpdate"].is_boolean()) S.autoUpdate = s["autoUpdate"].get<bool>();
            if (s.contains("catalogFeed") && s["catalogFeed"].is_boolean()) S.catalogFeed = s["catalogFeed"].get<bool>();
            if (s.contains("responseCache") && s["responseCache"].is_boolean()) S.responseCache = s["responseCache"].get<bool>();
            if (s.contains("toolShim") && s["toolShim"].is_boolean()) S.toolShim = s["toolShim"].get<bool>();
            if (s.contains("contextReroute") && s["contextReroute"].is_boolean()) S.contextReroute = s["contextReroute"].get<bool>();
            if (s.contains("semanticCache") && s["semanticCache"].is_boolean()) S.semanticCache = s["semanticCache"].get<bool>();
            if (s.contains("semanticThreshold") && s["semanticThreshold"].is_number())
                S.semanticThreshold = std::clamp(s["semanticThreshold"].get<double>(), 0.5, 1.0);
            if (s.contains("requestLog") && s["requestLog"].is_boolean()) S.requestLog = s["requestLog"].get<bool>();
            if (s.contains("dailyTokenBudget") && s["dailyTokenBudget"].is_number())
                S.dailyTokenBudget = std::clamp(s["dailyTokenBudget"].get<int>(), 0, 1000000000);
            if (s.contains("profiles") && s["profiles"].is_object()) {
                S.profiles.clear();
                for (auto& [name, arr] : s["profiles"].items()) {
                    if (name.empty() || name.size() > 32 || !arr.is_array()) continue;
                    std::vector<std::string> chain;
                    for (auto& v : arr) {
                        if (!v.is_string()) continue;
                        std::string e = trim(v.get<std::string>());
                        if (!e.empty()) chain.push_back(e);
                        if (chain.size() >= 40) break;
                    }
                    if (!chain.empty()) S.profiles[name] = chain;
                }
            }
            if (s.contains("clientKeys") && s["clientKeys"].is_array()) {
                S.clientKeys.clear();
                int n = 0;
                for (auto& v : s["clientKeys"]) {
                    if (!v.is_object() || n >= 32) continue;
                    std::string key = trim(v.value("key", std::string("")));
                    if (key.empty() || key.size() > 128) continue;
                    ClientKey ck;
                    ck.label = trim(v.value("label", std::string("client")));
                    if (ck.label.size() > 48) ck.label = ck.label.substr(0, 48);
                    ck.dailyReq = v.contains("dailyReq") && v["dailyReq"].is_number()
                                      ? std::clamp(v["dailyReq"].get<int>(), 0, 100000000)
                                      : 0;
                    S.clientKeys[key] = ck;
                    n++;
                }
            }
            if (s.contains("quotas") && s["quotas"].is_object()) {
                for (auto& [id, q] : s["quotas"].items()) {
                    if (!q.is_object() || !validProviderId(id)) continue;
                    QuotaCfg qc;
                    auto num = [&](const char* k) {
                        return q.contains(k) && q[k].is_number() ? std::clamp(q[k].get<int>(), 0, 100000000) : 0;
                    };
                    qc.dailyReq = num("dailyReq");
                    qc.dailyTokens = num("dailyTokens");
                    qc.monthlyReq = num("monthlyReq");
                    qc.monthlyTokens = num("monthlyTokens");
                    if (qc.dailyReq || qc.dailyTokens || qc.monthlyReq || qc.monthlyTokens) S.quotas[id] = qc;
                }
            }
        }
        if (j.contains("providers") && j["providers"].is_object()) {
            for (auto& [k, v] : j["providers"].items()) {
                if (!v.is_object()) continue;
                ProviderCfg cfg;
                if (v.contains("key") && v["key"].is_string()) {
                    std::string k2 = v["key"].get<std::string>();
                    if (k2.rfind("enc:", 0) == 0) {
                        std::string plain = dpapiUnprotect(k2.substr(4));
                        cfg.key = plain;  // decrypt failure (different user/machine) leaves it unset
                    } else {
                        cfg.key = k2;
                    }
                }
                if (v.contains("keys") && v["keys"].is_array()) {
                    for (auto& kv : v["keys"]) {
                        if (!kv.is_string()) continue;
                        std::string k2 = kv.get<std::string>();
                        if (k2.rfind("enc:", 0) == 0) {
                            std::string plain = dpapiUnprotect(k2.substr(4));
                            if (!plain.empty()) cfg.keys.push_back(plain);
                        } else if (!k2.empty()) {
                            cfg.keys.push_back(k2);
                        }
                    }
                }
                if (v.contains("base") && v["base"].is_string()) cfg.base = v["base"].get<std::string>();
                if (v.contains("extra") && v["extra"].is_string()) cfg.extra = v["extra"].get<std::string>();
                if (v.contains("enabled") && v["enabled"].is_boolean()) cfg.enabled = v["enabled"].get<bool>();
                st.providers[k] = cfg;
            }
        }
        if (j.contains("customProviders") && j["customProviders"].is_array()) {
            st.customProviders.clear();
            for (auto& v : j["customProviders"]) {
                if (!v.is_object()) continue;
                Provider p;
                p.id = v.value("id", std::string(""));
                if (p.id.empty()) continue;
                p.name = v.value("name", std::string("Custom"));
                p.base = v.value("base", std::string(""));
                p.auth = v.value("auth", std::string("bearer"));
                p.kind = v.value("kind", std::string("chat"));
                p.api = v.value("api", std::string("openai"));
                p.note = v.value("note", std::string(""));
                st.customProviders.push_back(p);
                if (!st.providers.count(p.id)) st.providers[p.id] = ProviderCfg{};
            }
        }
    } catch (...) {
    }
    }

    std::string usageRaw = readFile(pathJoin(dataDir, "usage.json"));
    if (!usageRaw.empty()) {
        try {
            json u = json::parse(usageRaw);
            std::lock_guard<std::mutex> lk(st.usageMtx);
            st.usageDay = u.value("day", std::string(""));
            if (u.contains("today") && u["today"].is_object())
                for (auto& [k, v] : u["today"].items())
                    if (v.is_number()) st.usageToday[k] = v.get<int>();
            if (u.contains("events") && u["events"].is_array()) {
                for (auto& e : u["events"]) {
                    if (!e.is_object()) continue;
                    UsageEvent ev;
                    ev.ts = e.value("ts", (int64_t)0);
                    ev.kind = e.value("kind", std::string(""));
                    ev.provider = e.value("provider", std::string(""));
                    ev.model = e.value("model", std::string(""));
                    ev.error = e.value("error", std::string(""));
                    ev.status = e.value("status", 0);
                    ev.latencyMs = e.value("latencyMs", 0);
                    ev.ttftMs = e.value("ttftMs", 0);
                    ev.inTokens = e.value("inTok", 0);
                    ev.outTokens = e.value("outTok", 0);
                    st.usage.push_back(ev);
                }
                while (st.usage.size() > 200) st.usage.pop_back();
            }
        } catch (...) {
        }
    }
    std::string quotaRaw = readFile(pathJoin(dataDir, "quota.json"));
    if (!quotaRaw.empty()) {
        try {
            json q = json::parse(quotaRaw);
            if (q.contains("used") && q["used"].is_object()) {
                std::lock_guard<std::mutex> lk(st.quotaMtx);
                for (auto& [id, v] : q["used"].items()) {
                    if (!v.is_object() || !validProviderId(id)) continue;
                    QuotaCounter c;
                    c.day = v.value("day", std::string(""));
                    c.month = v.value("month", std::string(""));
                    c.dayReq = v.value("dayReq", 0);
                    c.dayTokens = v.value("dayTok", 0);
                    c.monthReq = v.value("monthReq", 0);
                    c.monthTokens = v.value("monthTok", 0);
                    quotaRollLocked(c);
                    st.quotaUsed[id] = c;
                }
            }
        } catch (...) {
        }
    }

    // Feed cache applies before any request can route; the network refresh runs
    // in the background and replaces it when it lands.
    std::string cacheRaw = readFile(pathJoin(dataDir, "catalog.json"));
    if (!cacheRaw.empty()) {
        try {
            json c = json::parse(cacheRaw);
            if (c.contains("feed") && c["feed"].is_object()) {
                std::string cerr;
                installCatalogFeed(st, c["feed"], false, cerr);
            }
        } catch (...) {
        }
    }

    if (st.settings.runAtLogin) setRunAtLogin(true);
    std::thread([&st] { checkForUpdate(st); }).detach();
    std::thread([&st] { fetchCatalog(st, false); }).detach();
}

void appSave(AppState& st) {
    static std::mutex saveMtx;
    std::lock_guard<std::mutex> save(saveMtx);
    json j;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        j["settings"] = settingsJson(st.settings);
        j["providers"] = json::object();
        auto seal = [](const std::string& plain) {
            if (plain.empty()) return plain;
            std::string blob = dpapiProtect(plain);
            return blob.empty() ? plain : "enc:" + blob;
        };
        for (auto& [id, cfg] : st.providers) {
            if (keysOf(cfg).empty() && cfg.base.empty() && cfg.extra.empty() && !cfg.enabled) continue;
            json extraKeys = json::array();
            for (auto& k : cfg.keys)
                if (!trim(k).empty()) extraKeys.push_back(seal(k));
            j["providers"][id] = json{{"key", seal(cfg.key)},
                                      {"keys", extraKeys},
                                      {"base", cfg.base},
                                      {"extra", cfg.extra},
                                      {"enabled", cfg.enabled}};
        }
        j["customProviders"] = json::array();
        for (auto& p : st.customProviders)
            j["customProviders"].push_back(json{{"id", p.id},
                                                {"name", p.name},
                                                {"base", p.base},
                                                {"auth", p.auth},
                                                {"kind", p.kind},
                                                {"api", p.api},
                                                {"note", p.note}});
    }
    std::string existing = readFile(st.configPath);
    if (!existing.empty()) writeFileAtomic(st.configPath + ".bak", existing);
    writeFileAtomic(st.configPath, j.dump(2));
}

void uiRoutes(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    const std::string& path = req.path;
    setCorsIfLocal(req, resp);
    try {
        if (req.method == "OPTIONS") {
            resp.setHeader("Access-Control-Allow-Headers", "content-type");
            resp.setHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
            resp.send(204, "", "");
            return;
        }
        if (path == "/" || path == "/index.html") {
            resp.setHeader("Cache-Control", "no-store");
            resp.send(200, "text/html; charset=utf-8", INDEX_HTML);
            return;
        }
        if (path == "/logo.svg") {
            resp.send(200, "image/svg+xml", LOGO_SVG);
            return;
        }
        if (path == "/favicon.ico") {
            resp.send(200, "image/svg+xml", LOGO_SVG);
            return;
        }
        if (path == "/api/state" && req.method == "GET") {
            resp.sendJson(200, appStateJson(st).dump());
            return;
        }
        if (path == "/api/catalog/refresh" && req.method == "POST") {
            std::string err;
            fetchCatalog(st, true, &err);
            json cat;
            {
                std::lock_guard<std::mutex> lk(st.catalogMtx);
                cat = json{{"count", (int)st.catalog.size()},
                           {"updated", st.catalogUpdated},
                           {"fetchedAt", st.catalogFetchedAt},
                           {"error", st.catalogError}};
            }
            resp.sendJson(200, json{{"ok", err.empty()}, {"error", err}, {"catalog", cat}}.dump());
            return;
        }
        if (path == "/api/config" && req.method == "POST") {
            handleUiConfig(st, req, resp);
            return;
        }
        if (path == "/api/provider" && req.method == "POST") {
            json in = json::parse(req.body);
            std::string id = in.value("id", std::string(""));
            Provider knownProv;
            if (!findAnyProvider(st, id, knownProv)) {
                resp.sendJson(404, json{{"ok", false}, {"error", "unknown provider"}}.dump());
                return;
            }
            {
                std::lock_guard<std::mutex> lk(st.mtx);
                auto& cfg = st.providers[id];
                if (in.contains("key") && in["key"].is_string()) cfg.key = trim(in["key"].get<std::string>());
                if (in.contains("keys") && in["keys"].is_array()) {
                    cfg.keys.clear();
                    for (auto& v : in["keys"])
                        if (v.is_string() && !trim(v.get<std::string>()).empty())
                            cfg.keys.push_back(trim(v.get<std::string>()));
                } else if (in.contains("keys") && in["keys"].is_string()) {
                    // Newline- or comma-separated list pasted into one field.
                    cfg.keys.clear();
                    std::string blob = in["keys"].get<std::string>();
                    std::string cur;
                    for (char ch : blob) {
                        if (ch == '\n' || ch == '\r' || ch == ',' || ch == ';') {
                            if (!trim(cur).empty()) cfg.keys.push_back(trim(cur));
                            cur.clear();
                        } else {
                            cur += ch;
                        }
                    }
                    if (!trim(cur).empty()) cfg.keys.push_back(trim(cur));
                }
                if (in.contains("base") && in["base"].is_string()) cfg.base = trim(in["base"].get<std::string>());
                if (in.contains("extra") && in["extra"].is_string()) cfg.extra = trim(in["extra"].get<std::string>());
                if (in.contains("enabled") && in["enabled"].is_boolean()) cfg.enabled = in["enabled"].get<bool>();
            }
            appSave(st);
            resp.sendJson(200, json{{"ok", true}}.dump());
            return;
        }
        if (path == "/api/provider/test" && req.method == "POST") {
            handleUiProviderTest(st, req, resp);
            return;
        }
        if (path == "/api/provider/custom" && req.method == "POST") {
            json in = json::parse(req.body);
            std::string name = trim(in.value("name", std::string("")));
            std::string base = trim(in.value("base", std::string("")));
            std::string api = in.value("api", std::string("openai"));
            std::string key = trim(in.value("key", std::string("")));
            if (name.empty() || base.empty()) {
                resp.sendJson(400, json{{"ok", false}, {"error", "name and base url required"}}.dump());
                return;
            }
            if (api != "anthropic") api = "openai";
            std::string id;
            {
                std::lock_guard<std::mutex> lk(st.mtx);
                do { id = "custom-" + hexId(8); } while (st.providers.count(id));
                Provider p;
                p.id = id;
                p.name = name;
                p.base = base;
                p.auth = (api == "anthropic") ? "x-api-key" : "bearer";
                p.kind = "chat";
                p.api = api;
                p.note = (api == "anthropic") ? "custom Anthropic-compatible endpoint"
                                              : "custom OpenAI-compatible endpoint";
                st.customProviders.push_back(p);
                auto& cfg = st.providers[id];
                cfg.key = key;
                cfg.enabled = !key.empty();
            }
            appSave(st);
            resp.sendJson(200, json{{"ok", true}, {"id", id}}.dump());
            return;
        }
        if (path == "/api/provider/remove" && req.method == "POST") {
            json in = json::parse(req.body);
            std::string id = in.value("id", std::string(""));
            if (id.rfind("custom-", 0) != 0) {
                resp.sendJson(400, json{{"ok", false}, {"error", "not a custom provider"}}.dump());
                return;
            }
            bool found = false;
            {
                std::lock_guard<std::mutex> lk(st.mtx);
                auto& v = st.customProviders;
                auto it = std::find_if(v.begin(), v.end(), [&](const Provider& p) { return p.id == id; });
                if (it != v.end()) { v.erase(it); found = true; }
                st.providers.erase(id);
            }
            if (!found) {
                resp.sendJson(404, json{{"ok", false}, {"error", "custom provider not found"}}.dump());
                return;
            }
            appSave(st);
            resp.sendJson(200, json{{"ok", true}}.dump());
            return;
        }
        if (path == "/api/models" && req.method == "GET") {
            handleUiModels(st, req, resp);
            return;
        }
        if (path == "/api/chat" && req.method == "POST") {
            handleUiChat(st, req, resp);
            return;
        }
        if (path == "/api/search" && req.method == "POST") {
            json in = json::parse(req.body);
            std::string q = in.value("query", in.value("q", std::string("")));
            std::string prov = in.value("provider", std::string(""));
            std::string err;
            json results = webSearch(st, prov, q, err);
            resp.sendJson(200, json{{"results", results}, {"error", err}}.dump());
            return;
        }
        if (path == "/api/tts" && req.method == "POST") {
            handleUiTts(st, req, resp);
            return;
        }
        if (path == "/api/server" && req.method == "POST") {
            handleUiServer(st, req, resp);
            return;
        }
        if (path == "/api/server/status" && req.method == "GET") {
            Settings S = snapshotSettings(st);
            json endpoints = json::array();
            bool running = st.apiServer.running();
            if (running) {
                std::string host = S.apiHost == "0.0.0.0" ? "127.0.0.1" : S.apiHost;
                std::string base = "http://" + host + ":" + std::to_string(S.apiPort);
                endpoints.push_back(base + "/v1/chat/completions");
                endpoints.push_back(base + "/v1/completions");
                endpoints.push_back(base + "/v1/responses");
                endpoints.push_back(base + "/v1/models");
                endpoints.push_back(base + "/v1/messages");
                endpoints.push_back(base + "/v1/embeddings");
                endpoints.push_back(base + "/v1/images/generations");
                endpoints.push_back(base + "/v1/audio/speech");
                endpoints.push_back(base + "/v1/audio/transcriptions");
                endpoints.push_back(base + "/v1/openapi.json");
                endpoints.push_back(base + "/v1/docs");
            }
            resp.sendJson(200, json{{"running", running},
                                    {"port", S.apiPort},
                                    {"host", S.apiHost},
                                    {"tokenSet", !S.apiToken.empty()},
                                    {"endpoints", endpoints}}
                                    .dump());
            return;
        }
        if (path == "/api/usage" && req.method == "GET") {
            json events = json::array();
            json today = json::object();
            int total = 0, fails = 0;
            long long latSum = 0, ttftSum = 0;
            int ttftN = 0;
            std::vector<int> lats;
            {
                std::lock_guard<std::mutex> lk(st.usageMtx);
                for (auto& e : st.usage) {
                    events.push_back(json{{"ts", e.ts},
                                          {"kind", e.kind},
                                          {"provider", e.provider},
                                          {"model", e.model},
                                          {"error", e.error},
                                          {"status", e.status},
                                          {"latencyMs", e.latencyMs},
                                          {"ttftMs", e.ttftMs},
                                          {"inTok", e.inTokens},
                                          {"outTok", e.outTokens}});
                    total++;
                    if (e.status < 200 || e.status >= 300) fails++;
                    latSum += e.latencyMs;
                    lats.push_back(e.latencyMs);
                    if (e.ttftMs > 0) {
                        ttftSum += e.ttftMs;
                        ttftN++;
                    }
                }
                today = st.usageToday;
            }
            auto pct = [&](double p) -> int {
                if (lats.empty()) return 0;
                std::vector<int> s = lats;
                std::sort(s.begin(), s.end());
                size_t idx = (size_t)(p * (double)(s.size() - 1));
                return s[idx];
            };
            resp.sendJson(200, json{{"events", events},
                                    {"today", today},
                                    {"totals", json{{"requests", total},
                                                    {"failures", fails},
                                                    {"avgMs", total ? (int)(latSum / total) : 0},
                                                    {"p50Ms", pct(0.50)},
                                                    {"p95Ms", pct(0.95)},
                                                    {"avgTtftMs", ttftN ? (int)(ttftSum / ttftN) : 0}}}}
                                    .dump());
            return;
        }
        if (path == "/api/keys/export" && req.method == "GET") {            resp.setHeader("Content-Disposition", "attachment; filename=\"xreeai-keys.json\"");
            resp.sendJson(200, exportKeys(st).dump(2));
            return;
        }
        if (path == "/api/keys/import" && req.method == "POST") {
            resp.sendJson(200, importKeys(st, req.body).dump());
            return;
        }
        if (path == "/api/inspector" && req.method == "GET") {
            resp.sendJson(200, json{{"entries", inspectorListJson(st)}}.dump());
            return;
        }
        if (path == "/api/inspector/replay" && req.method == "POST") {
            json in = json::parse(req.body);
            std::string id = in.value("id", std::string(""));
            std::string provider = trim(in.value("provider", std::string("")));
            AppState::InspectorEntry e;
            bool found = false;
            {
                std::lock_guard<std::mutex> lk(st.inspectorMtx);
                for (auto& x : st.inspector)
                    if (x.id == id) { e = x; found = true; break; }
            }
            if (!found) {
                resp.sendJson(404, json{{"ok", false}, {"error", "entry not found"}}.dump());
                return;
            }
            json body;
            try {
                body = json::parse(e.body);
            } catch (...) {
                resp.sendJson(400, json{{"ok", false}, {"error", "stored body is not JSON"}}.dump());
                return;
            }
            std::vector<Candidate> cands;
            cands.push_back({provider.empty() ? e.provider : provider, e.model});
            ApiPass r = passThroughCands(st, e.suffix.empty() ? "/chat/completions" : e.suffix, body, cands,
                                         "replay", requestHasTools(body));
            json preview = r.body.size() > 4000 ? r.body.substr(0, 4000) : r.body;
            resp.sendJson(200, json{{"ok", r.ok},
                                    {"status", r.status},
                                    {"provider", r.provider},
                                    {"model", r.model},
                                    {"error", r.error},
                                    {"body", preview}}
                                    .dump());
            return;
        }
        if (path == "/api/clientkeys" && req.method == "GET") {
            json keys = json::array();
            {
                std::lock_guard<std::mutex> lk(st.mtx);
                std::lock_guard<std::mutex> uk(st.usageMtx);
                for (auto& [k, ck] : st.settings.clientKeys) {
                    int used = 0;
                    auto it = st.clientKeyUsed.find(k);
                    if (it != st.clientKeyUsed.end()) used = it->second;
                    keys.push_back(json{{"key", k}, {"label", ck.label}, {"dailyReq", ck.dailyReq}, {"used", used}});
                }
            }
            resp.sendJson(200, json{{"keys", keys}}.dump());
            return;
        }
        if (path == "/api/clientkeys" && req.method == "POST") {
            json in = json::parse(req.body);
            std::string action = in.value("action", std::string("generate"));
            json created = nullptr;
            {
                std::lock_guard<std::mutex> lk(st.mtx);
                auto& keys = st.settings.clientKeys;
                if (action == "generate") {
                    if (keys.size() >= 32) {
                        resp.sendJson(400, json{{"ok", false}, {"error", "client key limit reached"}}.dump());
                        return;
                    }
                    std::string tok;
                    do { tok = "xk_" + hexId(24); } while (keys.count(tok));
                    ClientKey ck;
                    ck.label = trim(in.value("label", std::string("client")));
                    if (ck.label.empty()) ck.label = "client";
                    if (ck.label.size() > 48) ck.label = ck.label.substr(0, 48);
                    ck.dailyReq = in.contains("dailyReq") && in["dailyReq"].is_number()
                                      ? std::clamp(in["dailyReq"].get<int>(), 0, 100000000)
                                      : 0;
                    keys[tok] = ck;
                    created = tok;
                } else if (action == "revoke") {
                    keys.erase(in.value("key", std::string("")));
                } else if (action == "update") {
                    std::string k = in.value("key", std::string(""));
                    auto it = keys.find(k);
                    if (it != keys.end()) {
                        if (in.contains("label") && in["label"].is_string()) it->second.label = trim(in["label"].get<std::string>()).substr(0, 48);
                        if (in.contains("dailyReq") && in["dailyReq"].is_number())
                            it->second.dailyReq = std::clamp(in["dailyReq"].get<int>(), 0, 100000000);
                    }
                } else {
                    resp.sendJson(400, json{{"ok", false}, {"error", "unknown action"}}.dump());
                    return;
                }
            }
            appSave(st);
            resp.sendJson(200, json{{"ok", true}, {"key", created}}.dump());
            return;
        }
        resp.sendJson(404, json{{"error", "not found"}}.dump());
    } catch (const json::exception& e) {
        failResponse(resp, 400, json{{"error", std::string("bad request: ") + e.what()}});
    }
}

void apiRoutes(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    try {
        apiRoutesImpl(st, req, resp);
    } catch (const json::exception& e) {
        failResponse(resp, 400, errBody(std::string("invalid JSON: ") + e.what()));
    } catch (const std::exception& e) {
        failResponse(resp, 500, errBody(std::string("server error: ") + e.what()));
    }
}

bool startApiServer(AppState& st, std::string& err) {
    if (st.apiServer.running()) return true;
    Settings S = snapshotSettings(st);
    int port = S.apiPort;
    std::string host = S.apiHost;
    if (host == "0.0.0.0" && S.apiToken.empty() && S.clientKeys.empty()) {
        err = "refusing to bind 0.0.0.0 without an API token or client key";
        return false;
    }
    if (!st.apiServer.start(port, [&st](const HttpRequest& rq, HttpResponse& rs) { apiRoutes(st, rq, rs); }, host)) {
        err = "failed to bind " + host + ":" + std::to_string(port) + " (port in use?)";
        return false;
    }
    return true;
}

void stopApiServer(AppState& st) { st.apiServer.stop(); }
