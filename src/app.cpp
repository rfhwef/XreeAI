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
};
struct ChatRun {
    bool ok = false;
    std::string text, provider, model, error;
};
struct Candidate {
    std::string provider, model;
};
using EmitFn = std::function<void(const std::string&, const json&)>;

Settings snapshotSettings(AppState& st) {
    std::lock_guard<std::mutex> lk(st.mtx);
    return st.settings;
}

std::vector<Provider> allProviders(AppState& st) {
    std::vector<Provider> v = providerRegistry();
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        for (auto& p : st.customProviders) v.push_back(p);
    }
    return v;
}

bool findAnyProvider(AppState& st, const std::string& id, Provider& out) {
    if (const Provider* p = findProvider(id)) {
        out = *p;
        return true;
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
    if (cfg.key.empty() && !p->keyless) {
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
                add(prov, model);
                continue;
            }
        }
        int added = 0;
        for (auto& p : allProviders(st)) {
            if (p.kind != "chat" && p.kind != "horde") continue;
            ProviderCfg cfg = providerCfg(st, p.id);
            if (!cfg.enabled) continue;
            if (cfg.key.empty() && !p.keyless) continue;
            add(p.id, entry);
            if (++added >= 10) break;
        }
    }
    return out;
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
            if (cfg.enabled && !cfg.key.empty()) {
                pid = p.id;
                break;
            }
        }
    }
    if (pid.empty()) {
        err = "no search provider configured (Manage → add a key for Brave, Tavily, Exa, Firecrawl, Linkup or Parallel)";
        return results;
    }
    Provider prov;
    if (!findAnyProvider(st, pid, prov)) {
        err = "unknown search provider: " + pid;
        return results;
    }
    ProviderCfg cfg = providerCfg(st, pid);
    if (cfg.key.empty()) {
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
    int64_t deadline = nowMs() + 240000;
    std::vector<std::string> errs;
    for (size_t i = 0; i < cands.size(); ++i) {
        if (nowMs() > deadline) {
            errs.push_back("route deadline exceeded");
            break;
        }
        auto& c = cands[i];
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
        auto onTok = [&](const std::string& t) -> bool {
            if (!committed) {
                committed = true;
                emit("route", json{{"provider", c.provider}, {"model", c.model}});
            }
            run.text += t;
            emit("token", json{{"v", t}});
            return true;
        };
        AttemptOutcome r;
        if (p->kind == "horde") r = attemptHorde(*p, cfg, base, c.model, msgs, prm, onTok);
        else if (p->api == "anthropic") r = attemptAnthropic(*p, cfg, base, c.model, msgs, prm, onTok);
        else r = attemptOpenAI(*p, cfg, base, c.model, msgs, prm, onTok);
        if (r.ok) {
            run.ok = true;
            run.provider = c.provider;
            run.model = c.model;
            return run;
        }
        if (committed) {
            run.error = r.error;
            run.provider = c.provider;
            run.model = c.model;
            return run;
        }
        errs.push_back(c.provider + "/" + c.model + ": " + r.error);
        emit("fail", json{{"provider", c.provider}, {"model", c.model}, {"error", r.error}});
    }
    run.error = errs.empty() ? "all routes failed" : errs.back();
    return run;
}

int estTokens(const std::string& s) { return (int)(s.size() / 4) + 1; }

// ---------- UI request handlers ----------

json settingsJson(const Settings& s) {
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
                {"autoStartServer", s.autoStartServer}};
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
        if (cfg.key.empty() && !p->keyless) {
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
    if (cfg.key.empty() && !p->keyless) {
        resp.sendJson(200, json{{"ok", false}, {"error", "no key saved"}}.dump());
        return;
    }
    resp.sendJson(200, json{{"ok", true}, {"models", 0}, {"note", "key stored — live check not available for this provider type"}}.dump());
}

void handleUiTts(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    json in = json::parse(req.body);
    std::string text = in.value("text", std::string(""));
    std::string voice = in.value("voice", std::string("henry"));
    if (trim(text).empty()) {
        resp.sendJson(400, json{{"error", "text required"}}.dump());
        return;
    }
    ProviderCfg cfg = providerCfg(st, "speechify");
    if (cfg.key.empty()) {
        resp.sendJson(200, json{{"error", "Speechify key not saved (Manage tab)"}}.dump());
        return;
    }
    HttpReq r;
    r.method = "POST";
    r.url = "https://api.sws.speechify.ai/v1/audio/speech";
    r.headers.push_back({"Content-Type", "application/json"});
    r.headers.push_back({"Authorization", "Bearer " + cfg.key});
    r.body = json{{"input", text}, {"voice_id", voice}, {"audio_format", "mp3"}}.dump();
    r.receiveTimeoutMs = 120000;
    HttpResp hr = httpRequest(r);
    if (hr.status != 200) {
        resp.sendJson(200, json{{"error", "speechify HTTP " + std::to_string(hr.status) + ": " + extractApiError(hr.body)}}.dump());
        return;
    }
    try {
        json j = json::parse(hr.body);
        std::string b64 = j.value("audio_data", "");
        if (b64.empty() && j.contains("audio")) b64 = j["audio"].is_string() ? j["audio"].get<std::string>() : "";
        std::string mp3 = base64Decode(b64);
        if (mp3.empty()) {
            resp.sendJson(200, json{{"error", "speechify returned no audio"}}.dump());
            return;
        }
        resp.send(200, "audio/mpeg", mp3);
    } catch (...) {
        resp.sendJson(200, json{{"error", "speechify returned invalid JSON"}}.dump());
    }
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
        if (in.contains("lastProvider") && in["lastProvider"].is_string()) s.lastProvider = in["lastProvider"].get<std::string>();
        if (in.contains("lastModel") && in["lastModel"].is_string()) s.lastModel = in["lastModel"].get<std::string>();
        // Binding to all interfaces with no token would expose the API to the LAN.
        if (s.apiHost == "0.0.0.0" && s.apiToken.empty()) s.apiHost = "127.0.0.1";
        newPort = s.apiPort;
        newHost = s.apiHost;
        settingsOut = settingsJson(s);
    }
    appSave(st);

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
            if (cfg.key.empty() && !p.keyless) continue;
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

bool apiAuthorized(AppState& st, const HttpRequest& req) {
    std::string token;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        token = st.settings.apiToken;
    }
    if (token.empty()) return true;
    std::string a = req.header("authorization");
    std::string prefix = "Bearer ";
    if (a.size() > prefix.size() && a.compare(0, prefix.size(), prefix) == 0 && a.substr(prefix.size()) == token)
        return true;
    if (req.header("x-api-key") == token) return true;
    if (req.header("api-key") == token) return true;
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

void handleOpenAIChat(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    json in = json::parse(req.body);
    auto msgs = parseMessages(in.value("messages", json::array()));
    if (msgs.empty()) {
        resp.sendJson(400, errBody("messages is required").dump());
        return;
    }
    Settings S = snapshotSettings(st);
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

    if (!stream) {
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
        resp.sendJson(200, out.dump());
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

struct ApiPass {
    bool ok = false;
    int status = 0;
    std::string body, contentType, provider, model, error;
};

// Posts the body to <provider base><suffix> along the chain until one answers 2xx.
ApiPass passThrough(AppState& st, const std::string& suffix, json body,
                    const std::string& forcedProvider, const std::string& forcedModel) {
    ApiPass out;
    std::vector<std::string> chain;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        chain = st.settings.chain;
    }
    auto cands = resolveCandidates(st, chain, forcedProvider, forcedModel);
    std::string errs;
    for (auto& c : cands) {
        Provider p;
        if (!findAnyProvider(st, c.provider, p) || p.api != "openai") continue;
        ProviderCfg cfg = providerCfg(st, p.id);
        if (cfg.key.empty() && !p.keyless) continue;
        std::string berr;
        std::string base = providerBase(p, cfg, berr);
        if (base.empty()) {
            errs += c.provider + ": " + berr + "; ";
            continue;
        }
        json b = body;
        if (b.contains("model") && (!b["model"].is_string() || b["model"].get<std::string>() == "auto")) b.erase("model");
        if (!c.model.empty() && c.model != "auto") b["model"] = c.model;
        HttpReq r;
        r.method = "POST";
        r.url = base + suffix;
        r.headers.push_back({"Content-Type", "application/json"});
        applyAuth(r, p, cfg);
        r.body = b.dump();
        r.receiveTimeoutMs = 180000;
        HttpResp hr = httpRequest(r);
        if (hr.status >= 200 && hr.status < 300) {
            out.ok = true;
            out.status = hr.status;
            out.body = hr.body;
            out.contentType = hr.headers.count("content-type") ? hr.headers.at("content-type") : "application/json";
            out.provider = p.id;
            out.model = c.model;
            return out;
        }
        errs += c.provider + " HTTP " + std::to_string(hr.status) + ": " + extractApiError(hr.body) + "; ";
    }
    out.error = errs.empty() ? "no provider with a saved key supports this endpoint" : trim(errs);
    return out;
}

void handleEmbeddings(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    json in = json::parse(req.body);
    if (!in.contains("input")) {
        resp.sendJson(400, errBody("input is required").dump());
        return;
    }
    std::string modelIn = in.value("model", std::string(""));
    ApiRoute route = resolveApiModel(st, modelIn);
    ApiPass r = passThrough(st, "/embeddings", in, route.forcedProvider, route.forcedModel);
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
            resp.sendJson(502, errBody("image generation failed via pollinations: HTTP " + std::to_string(hr.status) + " " +
                                       extractApiError(hr.body) + (hr.error.empty() ? "" : " " + hr.error))
                                       .dump());
            return;
        }
        data.push_back(json{{"b64_json", base64Encode(hr.body)}, {"revised_prompt", prompt}});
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

    ProviderCfg scfg = providerCfg(st, "speechify");
    std::string spErr;
    if (!scfg.key.empty()) {
        HttpReq r;
        r.method = "POST";
        r.url = "https://api.sws.speechify.ai/v1/audio/speech";
        r.headers.push_back({"Content-Type", "application/json"});
        r.headers.push_back({"Authorization", "Bearer " + scfg.key});
        r.body = json{{"input", input}, {"voice_id", speechifyVoice(voice)}, {"audio_format", "mp3"}}.dump();
        r.receiveTimeoutMs = 120000;
        HttpResp hr = httpRequest(r);
        if (hr.status == 200) {
            try {
                json j = json::parse(hr.body);
                std::string b64 = j.value("audio_data", "");
                if (b64.empty() && j.contains("audio") && j["audio"].is_string()) b64 = j["audio"].get<std::string>();
                std::string mp3 = base64Decode(b64);
                if (!mp3.empty()) {
                    resp.send(200, "audio/mpeg", mp3);
                    return;
                }
                spErr = "speechify returned no audio";
            } catch (...) {
                spErr = "speechify returned invalid JSON";
            }
        } else {
            spErr = "speechify HTTP " + std::to_string(hr.status) + ": " + extractApiError(hr.body);
        }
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
            err += " — save a Speechify key in Manage, or pin a provider with model 'provider:model'";
            resp.sendJson(502, errBody(err).dump());
            return;
        }
        mp3 += hr.body;
    }
    resp.send(200, "audio/mpeg", mp3);
}

void handleV1Models(AppState& st, HttpResponse& resp) {
    Settings S = snapshotSettings(st);
    json list = json::array();
    std::set<std::string> seen;
    for (auto& c : S.chain) {
        if (c.empty() || !seen.insert(c).second) continue;
        list.push_back(json{{"id", c}, {"object", "model"}, {"created", 0}, {"owned_by", "xree-chain"}});
    }
    for (auto& p : allProviders(st)) {
        if (p.kind != "chat" && p.kind != "horde") continue;
        ProviderCfg cfg = providerCfg(st, p.id);
        if (!cfg.enabled) continue;
        if (cfg.key.empty() && !p.keyless) continue;
        std::string err;
        json models = fetchModels(st, p.id, false, err);
        for (auto& m : models) {
            auto s = m.get<std::string>();
            if (!seen.insert(s).second) continue;
            list.push_back(json{{"id", s}, {"object", "model"}, {"created", 0}, {"owned_by", p.id}});
        }
    }
    resp.sendJson(200, json{{"object", "list"}, {"data", list}}.dump());
}

void apiRoutesImpl(AppState& st, const HttpRequest& req, HttpResponse& resp) {
    setCorsIfLocal(req, resp);
    if (req.method == "OPTIONS") {
        resp.setHeader("Access-Control-Allow-Headers", "authorization, content-type, x-api-key, anthropic-version, anthropic-beta");
        resp.setHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
        resp.send(204, "", "");
        return;
    }
    if (!apiAuthorized(st, req)) {
        resp.sendJson(401, errBody("invalid API key").dump());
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
        bool custom = p.id.rfind("custom-", 0) == 0;
        json pj = {{"id", p.id},       {"name", p.name},         {"kind", p.kind},
                   {"base", p.base},   {"auth", p.auth},         {"keysUrl", p.keysUrl},
                   {"keyless", p.keyless}, {"note", p.note},      {"enabled", cfg.enabled},
                   {"api", p.api},     {"custom", custom},
                   {"keySet", !cfg.key.empty()},
                   {"keyHint", cfg.key.size() > 8 ? cfg.key.substr(0, 4) + "…" + cfg.key.substr(cfg.key.size() - 4)
                                                  : (cfg.key.empty() ? "" : "set")},
                   {"baseOverride", cfg.base},
                   {"extra", cfg.extra}};
        providers.push_back(pj);
    }
    json settings = settingsJson(S);
    json state = {{"app", "XreeAI"},
                  {"version", XREE_VERSION},
                  {"uiPort", st.uiPort},
                  {"dataDir", st.dataDir},
                  {"apiRunning", st.apiServer.running()},
                  {"settings", settings},
                  {"chain", S.chain},
                  {"providers", providers}};
    return state;
}

void appInit(AppState& st, const std::string& dataDir) {
    st.dataDir = dataDir;
    ensureDir(dataDir);
    st.configPath = pathJoin(dataDir, "config.json");
    for (auto& p : providerRegistry()) st.providers[p.id] = ProviderCfg{};

    std::string raw = readFile(st.configPath);
    if (raw.empty()) return;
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
        }
        if (j.contains("providers") && j["providers"].is_object()) {
            for (auto& [k, v] : j["providers"].items()) {
                if (!v.is_object()) continue;
                ProviderCfg cfg;
                if (v.contains("key") && v["key"].is_string()) cfg.key = v["key"].get<std::string>();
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

void appSave(AppState& st) {
    static std::mutex saveMtx;
    std::lock_guard<std::mutex> save(saveMtx);
    json j;
    {
        std::lock_guard<std::mutex> lk(st.mtx);
        j["settings"] = settingsJson(st.settings);
        j["providers"] = json::object();
        for (auto& [id, cfg] : st.providers) {
            if (cfg.key.empty() && cfg.base.empty() && cfg.extra.empty() && !cfg.enabled) continue;
            j["providers"][id] = json{{"key", cfg.key}, {"base", cfg.base}, {"extra", cfg.extra}, {"enabled", cfg.enabled}};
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
                endpoints.push_back(base + "/v1/models");
                endpoints.push_back(base + "/v1/messages");
                endpoints.push_back(base + "/v1/embeddings");
                endpoints.push_back(base + "/v1/images/generations");
                endpoints.push_back(base + "/v1/audio/speech");
            }
            resp.sendJson(200, json{{"running", running},
                                    {"port", S.apiPort},
                                    {"host", S.apiHost},
                                    {"tokenSet", !S.apiToken.empty()},
                                    {"endpoints", endpoints}}
                                    .dump());
            return;
        }
        if (path == "/api/keys/export" && req.method == "GET") {
            resp.setHeader("Content-Disposition", "attachment; filename=\"xreeai-keys.json\"");
            resp.sendJson(200, exportKeys(st).dump(2));
            return;
        }
        if (path == "/api/keys/import" && req.method == "POST") {
            resp.sendJson(200, importKeys(st, req.body).dump());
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
    if (host == "0.0.0.0" && S.apiToken.empty()) {
        err = "refusing to bind 0.0.0.0 without an API token";
        return false;
    }
    if (!st.apiServer.start(port, [&st](const HttpRequest& rq, HttpResponse& rs) { apiRoutes(st, rq, rs); }, host)) {
        err = "failed to bind " + host + ":" + std::to_string(port) + " (port in use?)";
        return false;
    }
    return true;
}

void stopApiServer(AppState& st) { st.apiServer.stop(); }
