#pragma once
#include <string>
#include <vector>
#include <cstdint>

std::wstring widen(const std::string& s);
std::string narrow(const std::wstring& s);
std::string exeDir();
std::string exePath();          // full path of the running image
std::string sha256File(const std::string& path);  // lowercase hex, empty on failure
std::string pathJoin(const std::string& a, const std::string& b);
std::string readFile(const std::string& path);
bool writeFileAtomic(const std::string& path, const std::string& data);
bool ensureDir(const std::string& path);
std::string urlEncode(const std::string& s);
std::string base64Encode(const std::string& in);
std::string base64Decode(const std::string& in);
std::string hexId(size_t n);
std::string trim(const std::string& s);
std::vector<std::string> splitLines(const std::string& s);
std::string replaceAll(std::string s, const std::string& from, const std::string& to);
int64_t nowMs();
std::string nowIso();
std::string nowDay();       // YYYY-MM-DD local
std::string dpapiProtect(const std::string& plain);      // base64 blob, empty on failure
std::string dpapiUnprotect(const std::string& b64);      // plaintext, empty on failure
bool setRunAtLogin(bool enable);                          // HKCU Run key
