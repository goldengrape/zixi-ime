#pragma once
#include "../src/common.hpp"
#include <filesystem>
#include <iostream>
#include <unordered_map>
#include <sstream>
#include <tuple>

namespace hl {
namespace fs = std::filesystem;
struct TrainingWord {
    std::string text;
    u32 freq = 0;
    u8 tier=6, tag=0, len=0;
    float cost() const {
        // Tokenization prior is purposely weaker for unweighted dictionary supplements.
        const double f = tier==0 ? freq*.38 : tier==5 ? 1.0 :
                          tier==4 ? 4.0 : tier==3 ? 22.0 :
                          (freq==9999 ? 360.0 : (freq+1.)*.43);
        return float(std::log(1.2e9/std::max(f,0.3)) + std::max(0,int(len)-3)*1.55);
    }
};
struct Pron { std::string key; u32 id, freq; u8 tier; };
struct Lex {
    std::vector<TrainingWord> words{4};
    std::vector<Pron> prons;
    explicit Lex(const fs::path& src, bool keep_codes) {
        std::ifstream in(src);
        require(!!in, "cannot open "+src.string());
        std::unordered_map<std::string,u32> table;
        table.reserve(1000000);
        std::string text, code;
        unsigned freq,tier,tag;
        while(in>>text>>code>>freq>>tier>>tag) {
            int len = han_count(text);
            require(len>=1 && len<=MAX_WORD && code.size()==size_t(len*2)
                    && tier<6 && tag<256 && freq>0 && freq<=1000000000
                    && std::all_of(code.begin(),code.end(),[](char c){return key_index(c)>=0;}),
                    "malformed lexicon entry: "+text);
            auto [it,first] = table.try_emplace(text,words.size());
            if(first) words.push_back({text,freq,u8(tier),u8(tag),u8(len)});
            u32 id = it->second;
            auto& word=words[id];
            word.freq=std::max(word.freq,freq);
            word.tier=std::min(word.tier,u8(tier));
            if(keep_codes) prons.push_back({code,id,freq,u8(tier)});
        }
        require(in.eof() && words.size()>4 && words.size()<(1u<<WBITS), "invalid lexicon size");
        std::cerr<<"unique words "<<words.size()-4<<"\n";
    }
};
struct Totals {
    u32 total=0, chat=0, surface=0, types=0, chat_surface=0;
    void add(const Totals& v) {
        total+=v.total; chat+=v.chat; surface+=v.surface; types+=v.types; chat_surface+=v.chat_surface;
    }
};
inline bool retained(const TrainingWord& w, const Totals& t) {
    return !(w.tier==4 && t.surface<12) && !(w.tier==3 && t.surface<2 && w.len>6);
}
struct Count { u64 key; u32 total, chat; };
static_assert(sizeof(Count)==16);
template<typename T>
std::vector<T> read_data(const fs::path& path) {
    size_t bytes = fs::file_size(path);
    require(bytes%sizeof(T)==0, "bad records: "+path.string());
    std::vector<T> buf(bytes/sizeof(T));
    std::ifstream f(path,std::ios::binary);
    f.read(reinterpret_cast<char*>(buf.data()),bytes);
    require(!!f,"truncated file: "+path.string());
    return buf;
}
template<class T>
void output(const fs::path& path,const std::vector<T>& v) {
    std::ofstream f(path,std::ios::binary);
    writev(f,v); f.close();
    require(!!f, "cannot finish "+path.string());
}
} // namespace hl
