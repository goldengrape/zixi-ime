#pragma once
#include <windows.h>
#include <algorithm>
#include <filesystem>
#include <string>
#include <mutex>
#include <vector>
#include <memory>

extern "C" {
void* hl_create(const char*, const char*, const char*, const char*, const char*, int);
void hl_destroy(void*);
const char* hl_query(void*, const char*, const char*, int, int);
const char* hl_error();
}

namespace hlwin {
inline std::wstring utf16(std::string_view s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0);
    if (!n) return {};
    std::wstring out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), out.data(), n);
    return out;
}
inline std::string utf8(std::wstring_view s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0, nullptr, nullptr);
    if (!n) return {};
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), int(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}
inline std::filesystem::path module_path(HMODULE module) {
    std::wstring p(32768, L'\0');
    DWORD n = GetModuleFileNameW(module, p.data(), DWORD(p.size()));
    if (!n || n >= p.size()) throw std::runtime_error("Cannot locate HL-IME files");
    p.resize(n);
    return p;
}

struct Candidate { size_t used; std::wstring text; };

class Decoder {
    void* handle_;
    std::mutex mutex_;
public:
    explicit Decoder(const std::filesystem::path& model) : handle_(nullptr) {
        auto f = [&](const wchar_t* name) {return utf8((model / name).wstring());};
        auto m=f(L"base.hlm"), a=f(L"skip.hla"), r=f(L"long.hlr"), s=f(L"short.hlr"), c=f(L"class.hlc");
        handle_=hl_create(m.c_str(), a.c_str(), r.c_str(), s.c_str(), c.c_str(), 0);
        if(!handle_) throw std::runtime_error(hl_error());
    }
    ~Decoder() { hl_destroy(handle_); }
    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;
    std::vector<Candidate> query(const std::string& codes, const std::wstring& context) {
        std::lock_guard lock(mutex_);
        auto left = utf8(context);
        auto out = hl_query(handle_, codes.c_str(), left.c_str(), 9, 1);
        std::vector<Candidate> candidates;
        if (!out) return candidates;
        std::string_view raw(out);
        auto start = raw.find('\n');
        if (start == raw.npos) return candidates;
        raw.remove_prefix(start+1);
        while (auto e = raw.find('\n')+1) {
            auto line = raw.substr(0,e-1);
            raw.remove_prefix(e);
            auto tab = line.find('\t');
            if (tab == line.npos || tab == 0) continue;
            size_t keys=0;
            bool valid=true;
            for (char ch : line.substr(0,tab)) {
                if (ch<'0' || ch>'9' || keys>1000) {valid=false;break;}
                keys=keys*10+ch-'0';
            }
            if (!valid) continue;
            tab = line.find('\t',tab+1);
            if (tab==line.npos) continue;
            auto s=utf16(line.substr(tab+1));
            if (!s.empty() && keys<=codes.size()) candidates.push_back({keys,std::move(s)});
        }
        return candidates;
    }
};
inline std::shared_ptr<Decoder> decoder_for(HMODULE module) {
    static std::weak_ptr<Decoder> weak;
    static std::mutex mutex;
    std::lock_guard lock(mutex);
    if(auto current=weak.lock()) return current;
    auto fresh = std::make_shared<Decoder>(module_path(module).parent_path()/L"model");
    weak = fresh;
    return fresh;
}
} // namespace hlwin
