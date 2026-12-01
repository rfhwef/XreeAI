#pragma once
#include <string>
#include <vector>

struct Provider {
    std::string id;
    std::string name;
    std::string base;     // default base URL; may contain {account_id}
    std::string auth;     // bearer | x-api-key | apikey | query | none
    std::string kind;     // chat | horde | search | tts | vector
    std::string keysUrl;  // where to get a key, may be empty
    bool keyless = false; // usable without a key
    std::string note;     // short UI hint
    std::string api = "openai";  // calling protocol: openai | anthropic
};

const std::vector<Provider>& providerRegistry();
const Provider* findProvider(const std::string& id);
