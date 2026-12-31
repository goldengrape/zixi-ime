#pragma once
#include "common.hpp"

namespace hl {
struct Classes {
    // Spherical k-means clusters. Each lookup adds a likelihood ratio, not
    // another copy of the word or character unigram score.
    static constexpr u32 K=192;
    struct Symbol {u16 rank; u8 group; int8_t style;};
    static_assert(sizeof(Symbol)==4);
    std::vector<Symbol> meta;
    std::vector<int8_t> two,three,out,in;
    void load(std::istream& file,size_t n,u32 limit) {
        u32 dim[2]={};
        file.read(reinterpret_cast<char*>(dim),sizeof(dim));
        require(file && dim[0]==n && dim[1]==limit,"class dimensions do not match the model");
        auto read=[&](auto& data,size_t count){
            data.resize(count);
            file.read(reinterpret_cast<char*>(data.data()),count*sizeof(data[0]));
            require(!!file,"truncated classes");
        };
        read(meta,n);read(two,K*K);read(three,K*K*K);read(out,limit*K);read(in,limit*K);
        for(auto s:meta) if(s.rank>=limit || s.group>=K)
            throw std::runtime_error("invalid class symbol");
    }
    struct Cursor {u32 prev2,prev;};
    void add(Cursor& h,u32 x,bool backed_off,float* f) const {
        const Symbol a=meta[h.prev],b=meta[x];
        const u32 j=a.group*K+b.group;
        const float cc=two[j]/16.f;
        float higher=h.prev2!=0 ? three[meta[h.prev2].group*K*K+j]/16.f : 0;
        float left=out[a.rank*K+b.group]/16.f, right=in[b.rank*K+a.group]/16.f;
        f[0]+=cc; f[1]+=higher;
        f[2]+=left; f[3]+=right;
        if(backed_off) f[4]+=cc+left+right+higher;
        f[5]+=b.style/24.f;
        h={h.prev,x};
    }
};
} // namespace hl
