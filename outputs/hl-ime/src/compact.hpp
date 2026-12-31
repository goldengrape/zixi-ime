// Included inside namespace hl after the HLM4 record definitions.
// Stable libzstd C ABI (runtime package is sufficient).
extern "C" size_t ZSTD_decompress(void*,size_t,const void*,size_t);

struct Compact {
    std::vector<char> text,keys;
    std::vector<Word> words;
    std::vector<Term> terms;
    std::vector<Abbr> abbr;
    std::vector<u32> ranges,c4,w3;
    std::vector<Root> roots;
    std::vector<Branch> c2,c3,w2;
    SV input;
    template<class T> T take() {
        require(input.size()>=sizeof(T),"truncated HQ01");
        T x;
        std::memcpy(&x,input.data(),sizeof x);
        input.remove_prefix(sizeof x);
        return x;
    }
    u32 count(u32 limit=1<<26) {
        u32 n=take<u32>();
        require(n && n<=limit,"bad HQ01 count");
        return n;
    }
    template<class T> void frame(std::vector<T>& v) {
        u32 n=take<u32>();
        size_t bytes=v.size()*sizeof(T);
        require(n<=input.size() && ZSTD_decompress(v.data(),bytes,input.data(),n)==bytes,
                "invalid HQ01 frame");
        input.remove_prefix(n);
    }
    template<class Fn> void integers(size_t n,int width,Fn store) {
        std::vector<u8> plane(n);
        std::vector<u32> values(n);
        for(int j=0;j<width;++j) {
            frame(plane);
            for(size_t i=0;i<n;++i) values[i]|=u32(plane[i])<<(8*j);
        }
        for(size_t i=0;i<n;++i) store(i,values[i]);
    }
    template<class Fn> void scores(size_t n,Fn store) {
        float lo=take<float>(),step=take<float>();
        require(std::abs(lo)<=64 && step>0 && step<=1,"bad HQ01 scale");
        std::vector<u8> bytes(n);
        frame(bytes);
        for(size_t i=0;i<n;++i) store(i,lo+step*bytes[i]);
    }
    template<class R> void unigram(std::vector<R>& v) {
        v.resize(count(1<<WBITS));
        u32 start=0;
        integers(v.size(),4,[&](size_t i,u32 n){v[i].start=start; start+=n;});
        if constexpr(std::is_same_v<R,Word>) {
            scores(v.size(),[&](size_t i,float x){v[i].lp=x;});
            scores(v.size(),[&](size_t i,float x){v[i].lex=x;});
            u32 off=0;
            integers(v.size(),4,[&](size_t i,u32 x){
                auto& w=v[i];
                w.off=off; w.len=u8(x); w.bytes=u8(x>>8); w.pos=u8(x>>16); w.tier=u8(x>>24);
                off+=w.bytes;
            });
        } else {
            std::vector<float> lp(v.size());
            frame(lp);
            for(size_t i=0;i<v.size();++i) v[i].lp=lp[i];
        }
        scores(v.size(),[&](size_t i,float x){v[i].bow=x;});
    }
    template<class T> void edges(std::vector<T>& v,int width) {
        constexpr bool branch=std::is_same_v<T,Branch>;
        u32 n=count();
        v.resize(n+branch);
        auto tag=[&](size_t i)->u32& {
            if constexpr(branch) return v[i].tag;
            else return v[i];
        };
        integers(n,width,[&](size_t i,u32 id){tag(i)=id<<11;});
        scores(n,[&](size_t i,float x){tag(i)|=make_tag(0,-x);});
        if constexpr(branch) {
            u64 start=0;
            integers(n,2,[&](size_t i,u32 len){v[i].child=u32(start<<6); start+=len;});
            require(start<(1u<<26),"bad HQ01 offset");
            v[n].child=u32(start<<6);
            std::vector<u8> bow(n);
            frame(bow);
            for(size_t i=0;i<n;++i) v[i].child|=bow[i]&63;
        }
    }
    void load(SV bytes,Header& h) {
        input=bytes.substr(4);
        h.size=bytes.size();
        std::memcpy(h.magic,"HQ01",4);
        h.chars=take<u64>(); h.tokens=take<u64>();
        text.resize(count()); frame(text);
        keys.resize(count()); frame(keys);
        terms.resize(count(1<<23));
        integers(terms.size(),3,[&](size_t i,u32 id){terms[i].wid=id;});
        std::vector<float> pron(terms.size());
        frame(pron);
        ranges.resize(NKEY*MAX_WORD+1); frame(ranges);
        abbr.resize(count(1<<23));
        u32 key=0;
        integers(abbr.size(),4,[&](size_t i,u32 delta){abbr[i].key=(key+=delta);});
        integers(abbr.size(),3,[&](size_t i,u32 id){abbr[i].term=id;});
        unigram(roots); edges(c2,2); edges(c3,2); edges(c4,2);
        unigram(words); edges(w2,3); edges(w3,3);
        require(input.empty(),"trailing HQ01 data");
        u32 off=0;
        for(size_t i=0;i<terms.size();++i) {
            auto& t=terms[i];
            t.off=off; t.pron=pron[i];
            off+=2*words.at(t.wid).len;
        }
        require(off==keys.size(),"bad HQ01 keys");
    }
};
