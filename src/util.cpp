#include "util.hpp"
#include <windows.h>
#include <wincrypt.h>
#include <filesystem>
#include <fstream>
#include <random>
#include <mutex>
#include <atomic>
#include <chrono>
#include <ctime>
#include <cstdio>

std::wstring widen(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& s) {
    if (s.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}

std::string exeDir() {
    std::string p = exePath();
    auto pos = p.find_last_of("\\/");
    if (pos != std::string::npos) p = p.substr(0, pos);
    return p;
}

std::string exePath() {
    wchar_t buf[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    return narrow(std::wstring(buf, n));
}

std::string sha256File(const std::string& path) {
    HANDLE f = CreateFileW(widen(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    HCRYPTPROV prov = 0;
    HCRYPTHASH h = 0;
    std::string hex;
    if (CryptAcquireContextW(&prov, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) &&
        CryptCreateHash(prov, CALG_SHA_256, 0, 0, &h)) {
        char buf[64 * 1024];
        DWORD got = 0;
        bool ok = true;
        while (ReadFile(f, buf, sizeof(buf), &got, nullptr) && got > 0) {
            if (!CryptHashData(h, (BYTE*)buf, got, 0)) {
                ok = false;
                break;
            }
        }
        BYTE digest[32];
        DWORD len = sizeof(digest);
        if (ok && CryptGetHashParam(h, HP_HASHVAL, digest, &len, 0)) {
            static const char* tbl = "0123456789abcdef";
            hex.reserve(64);
            for (DWORD i = 0; i < len; ++i) {
                hex += tbl[digest[i] >> 4];
                hex += tbl[digest[i] & 15];
            }
        }
        CryptDestroyHash(h);
    }
    if (prov) CryptReleaseContext(prov, 0);
    CloseHandle(f);
    return hex;
}

std::string pathJoin(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (a.back() == '\\' || a.back() == '/') return a + b;
    return a + "\\" + b;
}

std::string readFile(const std::string& path) {
    std::ifstream f(widen(path).c_str(), std::ios::binary);
    if (!f) return {};
    std::string data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return data;
}

bool writeFileAtomic(const std::string& path, const std::string& data) {
    static std::atomic<unsigned> seq{0};
    std::string tmp = path + ".tmp." + std::to_string(GetCurrentProcessId()) + "." +
                      std::to_string(seq.fetch_add(1));
    {
        std::ofstream f(widen(tmp).c_str(), std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(data.data(), (std::streamsize)data.size());
        if (!f) return false;
    }
    std::error_code ec;
    std::filesystem::rename(widen(tmp), widen(path), ec);
    if (ec) {
        std::filesystem::remove(widen(path), ec);
        ec.clear();
        std::filesystem::rename(widen(tmp), widen(path), ec);
    }
    return !ec;
}

bool ensureDir(const std::string& path) {
    std::error_code ec;
    std::filesystem::create_directories(widen(path), ec);
    return !ec;
}

std::string urlEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~')
            out += (char)c;
        else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

std::string base64Encode(const std::string& in) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((in.size() + 2) / 3 * 4);
    size_t i = 0;
    while (i + 2 < in.size()) {
        unsigned v = (unsigned char)in[i] << 16 | (unsigned char)in[i + 1] << 8 | (unsigned char)in[i + 2];
        out += tbl[(v >> 18) & 63];
        out += tbl[(v >> 12) & 63];
        out += tbl[(v >> 6) & 63];
        out += tbl[v & 63];
        i += 3;
    }
    size_t rem = in.size() - i;
    if (rem == 1) {
        unsigned v = (unsigned char)in[i] << 16;
        out += tbl[(v >> 18) & 63];
        out += tbl[(v >> 12) & 63];
        out += "==";
    } else if (rem == 2) {
        unsigned v = (unsigned char)in[i] << 16 | (unsigned char)in[i + 1] << 8;
        out += tbl[(v >> 18) & 63];
        out += tbl[(v >> 12) & 63];
        out += tbl[(v >> 6) & 63];
        out += '=';
    }
    return out;
}

std::string base64Decode(const std::string& in) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::string out;
    out.reserve(in.size() * 3 / 4);
    int buf = 0, bits = 0;
    for (char c : in) {
        if (c == '=' || c == '\n' || c == '\r') continue;
        int v = val(c);
        if (v < 0) continue;
        buf = (buf << 6) | v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += (char)((buf >> bits) & 0xFF);
        }
    }
    return out;
}

std::string hexId(size_t n) {
    static const char* hex = "0123456789abcdef";
    static std::mt19937_64 rng{std::random_device{}()};
    static std::mutex mtx;
    std::string out;
    out.reserve(n);
    std::lock_guard<std::mutex> lk(mtx);
    for (size_t i = 0; i < n; ++i) out += hex[rng() & 15];
    return out;
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::vector<std::string> splitLines(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == '\n') {
            out.push_back(cur);
            cur.clear();
        } else if (c != '\r') {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

std::string replaceAll(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

int64_t nowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

std::string nowIso() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    gmtime_s(&tm, &t);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ", tm.tm_year + 1900,
                  tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    return buf;
}

std::string nowDay() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    localtime_s(&tm, &t);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
    return buf;
}

std::string dpapiProtect(const std::string& plain) {
    if (plain.empty()) return "";
    DATA_BLOB in{(DWORD)plain.size(), (BYTE*)plain.data()};
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"XreeAI key", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return "";
    std::string blob((const char*)out.pbData, out.cbData);
    LocalFree(out.pbData);
    return base64Encode(blob);
}

std::string dpapiUnprotect(const std::string& b64) {
    std::string blob = base64Decode(b64);
    if (blob.empty()) return "";
    DATA_BLOB in{(DWORD)blob.size(), (BYTE*)blob.data()};
    DATA_BLOB out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return "";
    std::string plain((const char*)out.pbData, out.cbData);
    LocalFree(out.pbData);
    return plain;
}

bool setRunAtLogin(bool enable) {
    const wchar_t* runKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    HKEY h;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, runKey, 0, KEY_SET_VALUE, &h) != ERROR_SUCCESS) return false;
    LONG r = ERROR_SUCCESS;
    if (enable) {
        wchar_t exe[MAX_PATH * 4];
        DWORD n = GetModuleFileNameW(nullptr, exe, (DWORD)(sizeof(exe) / sizeof(exe[0])));
        std::wstring cmd = L"\"" + std::wstring(exe, n) + L"\"";
        r = RegSetValueExW(h, L"XreeAI", 0, REG_SZ, (const BYTE*)cmd.c_str(),
                           (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        r = RegDeleteValueW(h, L"XreeAI");
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    }
    RegCloseKey(h);
    return r == ERROR_SUCCESS;
}
