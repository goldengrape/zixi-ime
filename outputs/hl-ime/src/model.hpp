#pragma once
#include "common.hpp"
#include "filemap.hpp"
#include <span>
#include <utility>

namespace hl {
// HLM4. All offsets are relative to the beginning of a section except those
// in Header, which are absolute byte offsets. Slots are keyed by real IDs.
enum Section : u32 { TEXT, WORDS, KEYS, TERMS, RANGES, ABBREV, CHAR1, CHAR2, CHAR3, CHAR4, WORD2, WORD3, SECTIONS };
struct Region { u64 offset, count; };
struct Header {
    char magic[8]={'H','L','M','4','\r','\n',26,0};
    u32 revision=1, nsec=SECTIONS;
    u64 size=0, chars=0, tokens=0;
    Region parts[SECTIONS]{};
};
struct Word {
    u32 off=0, start=0;
    float lp=0, bow=0, lex=0;
    u8 len=0, bytes=0, pos=0, tier=0;
};
struct Term { u32 wid, off; float pron; };
struct Abbr { u32 key, term; };
struct Root { u32 start=0; float lp=0, bow=0; };
// tag bits 31..11 = symbol, 10..0 = negative log probability, step 1/64.
// The low six bits of child quantize the backoff cost with step 1/12.
struct Branch {
    u32 tag=0, child=0;
    u32 start() const {return child>>6;}
    float bow() const {return -float(child&63u)*(1.f/12.f);}
};
static_assert(sizeof(Word)==24 && sizeof(Term)==12 && sizeof(Branch)==8 && sizeof(Root)==12);
constexpr u32 NIL = ~0u;
inline u32 make_tag(u32 id,float lp) {
    return (id<<11) | u32(std::clamp(std::lround(-64*lp),0L,2047L));
}
inline u32 make_ptr(u32 start,float bow) {
    if(start>=(1u<<26)) throw std::runtime_error("more than 67M children, increase threshold");
    return (start<<6) | u32(std::clamp(std::lround(-12*bow),0L,63L));
}
inline float prob(u32 tag) {return -float(tag&2047u)*(1.f/64.f);}
inline u32 tag_of(Branch v) {return v.tag;}
inline u32 tag_of(u32 v) {return v;}
template<class T>
inline u32 find_tag(const T* p,u32 lo,u32 hi,u32 id) {
    const u32 key=id<<11;
    while(hi-lo>8) {
        const u32 mid=(lo+hi)>>1;
        if(tag_of(p[mid])<key) lo=mid+1;
        else hi=mid+1; // keep the middle element as a possible match
    }
    for(;lo<hi;++lo) {
        const u32 t=tag_of(p[lo]);
        if(t>=key) return (t>>11)==id ? lo : NIL;
    }
    return NIL;
}

struct Hist {
    u32 last=BOS, bi=NIL, tri=NIL;
};
struct Scores {
    float lp2=0, lp3=0, lp4=0;
    u32 a=NIL, b=NIL, c=NIL;
    Hist next(u32 id) const {return {id,a,b};}
};
template<class R, bool four>
struct Ngrams {
    std::span<const R> one;
    std::span<const Branch> two;
    using Three=std::conditional_t<four,Branch,u32>;
    std::span<const Three> three;
    std::span<const u32> last;
    // The history stores the matched suffix states. No lookup of a previous
    // prefix or UTF-8 decoding is necessary to advance by a character.
    Scores score(const Hist& h, u32 x) const {
        Scores s;
        auto& u=one[h.last];
        s.a=find_tag(two.data(),u.start,one[h.last+1].start,x);
        s.lp2=(s.a==NIL ? u.bow+one[x].lp : prob(two[s.a].tag));
        s.lp3=s.lp2;
        if(h.bi!=NIL) {
            s.b=find_tag(three.data(),two[h.bi].start(),two[h.bi+1].start(),x);
            s.lp3=(s.b==NIL ? s.lp2+two[h.bi].bow() : prob(tag_of(three[s.b])));
        }
        s.lp4=s.lp3;
        if constexpr(four) {
            if(h.tri!=NIL) {
                s.c=find_tag(last.data(),three[h.tri].start(),three[h.tri+1].start(),x);
                s.lp4=(s.c==NIL ? s.lp3+three[h.tri].bow() : prob(last[s.c]));
            }
        }
        return s;
    }
};
using CharLM=Ngrams<Root,true>;
using WordLM=Ngrams<Word,false>;
constexpr u32 range_id(int pair,int length) {return pair*MAX_WORD+length-1;}
inline u32 abbr_id(SV initials) {
    if(initials.empty()||initials.size()>6) return 0;
    u32 key=0;
    for(char c:initials) {
        int k=key_index(c);
        if(k<0 || k>=26) return 0;
        key=(key<<5)|u32(k+1);
    }
    return key;
}

#ifdef HL_COMPACT
#include "compact.hpp"
#endif
class Model {
#ifdef HL_COMPACT
    Compact compact;
#endif
    const char* ptr=nullptr;
    size_t length=0;
    Header header{};
    template<class T> std::span<const T> part(Section s) const {
        auto [offset,n]=header.parts[s];
        const u64 end=s+1<SECTIONS ? header.parts[s+1].offset : length;
        require(offset>=sizeof(header) && offset%8==0 && offset<=end && end<=length
                && n<0x80000000 && n<=(end-offset)/sizeof(T), "invalid model section");
        return {reinterpret_cast<const T*>(ptr+offset),size_t(n)};
    }
    template<class R,bool four> void validate_lm(const Ngrams<R,four>& lm,bool deep) {
        require(!lm.two.empty() && (!four || !lm.three.empty()),"missing sentinel");
        auto check=[&](auto& parents,auto& children,size_t real,auto start) {
            u32 last=0;
            for(size_t i=0;i<parents.size();++i) {
                u32 off=start(parents[i]);
                if(off<last || off>real || (!i && off)) throw std::runtime_error("invalid transition offset");
                if(deep) {
                    u32 prev=0;
                    for(u32 j=last;j<off;++j) {
                        u32 id=tag_of(children[j])>>11;
                        if(id<=prev || id>=lm.one.size()-1) throw std::runtime_error("invalid transition");
                        prev=id;
                    }
                }
                last=off;
            }
            require(last==real,"wrong sentinel offset");
        };
        auto start=[](const Branch& b){return b.start();};
        check(lm.one,lm.two,lm.two.size()-1,[](const auto& r){return r.start;});
        check(lm.two,lm.three,lm.three.size()-int(four),start);
        if constexpr(four) check(lm.three,lm.last,lm.last.size(),start);
    }
    void validate(bool deep) {
        require(words.size()>5 && words.size()<=1u<<WBITS && chars.one.size()==ALPHABET+1
                && ranges.size()==NKEY*MAX_WORD+1 && ranges[0]==0
                && ranges.back()==terms.size() && std::is_sorted(ranges.begin(),ranges.end()),"invalid model dimensions");
        for(size_t i=0;i<words.size()-1;++i) {
            auto& w=words[i];
            if(u64(w.off)+w.bytes>pool.size() || w.len>MAX_WORD || !std::isfinite(w.lp)
                || !std::isfinite(w.bow) || !std::isfinite(w.lex) || (i>=4 && !w.len))
                throw std::runtime_error("invalid word record");
            if(i>=4 && han_count(word(i))!=w.len) throw std::runtime_error("invalid Han string");
        }
        for(auto& t:terms)
            if(t.wid<4 || t.wid>=words.size()-1 || u64(t.off)+2*words[t.wid].len>codes.size()
               || !std::isfinite(t.pron)) throw std::runtime_error("invalid term");
        for(size_t i=0;i<abbrev.size();++i)
            if(abbrev[i].term>=terms.size() || (i && abbrev[i].key<abbrev[i-1].key))
                throw std::runtime_error("invalid initials");
        for(auto& c:chars.one)
            if(!std::isfinite(c.lp) || !std::isfinite(c.bow)) throw std::runtime_error("invalid character score");
        validate_lm(chars,deep); validate_lm(tokens,deep);
        if(deep) for(size_t i=0;i+1<ranges.size();++i) {
            SV prev;
            for(u32 j=ranges[i];j<ranges[i+1];++j) {
                SV key=code(terms[j]);
                if(key.size()!=(i%MAX_WORD+1)*2 || key<prev ||
                   pair_index(key[0],key[1])!=int(i/MAX_WORD)) throw std::runtime_error("bad code order");
                prev=key;
            }
        }
    }
public:
    std::span<const char> pool,codes;
    std::span<const Word> words;
    std::span<const Term> terms;
    std::span<const u32> ranges;
    std::span<const Abbr> abbrev;
    CharLM chars;
    WordLM tokens;
    explicit Model(const std::string& filename,bool deep=false) {
        ptr=map_file(filename,sizeof(header),length);
        try {
#ifdef HL_COMPACT
            if(!std::memcmp(ptr,"HQ01",4)) {
                compact.load({ptr,length},header);
                pool=compact.text; words=compact.words; codes=compact.keys;
                terms=compact.terms; ranges=compact.ranges; abbrev=compact.abbr;
                chars={compact.roots,compact.c2,compact.c3,compact.c4};
                tokens={words,compact.w2,compact.w3,{}};
                validate(deep);
                unmap_file(ptr,length); ptr=nullptr;
                return;
            }
#endif
            std::memcpy(&header,ptr,sizeof(header));
            Header expected;
            require(!std::memcmp(header.magic,expected.magic,8) && header.revision==expected.revision
                    && header.nsec==SECTIONS && header.size==length,"unsupported or truncated model (need HLM4)");
            pool=part<char>(TEXT); words=part<Word>(WORDS); codes=part<char>(KEYS);
            terms=part<Term>(TERMS); ranges=part<u32>(RANGES); abbrev=part<Abbr>(ABBREV);
            chars={part<Root>(CHAR1),part<Branch>(CHAR2),part<Branch>(CHAR3),part<u32>(CHAR4)};
            tokens={words,part<Branch>(WORD2),part<u32>(WORD3),{}};
            validate(deep);
        } catch(...) {unmap_file(ptr,length); throw;}
    }
    Model(const Model&)=delete;
    Model& operator=(const Model&)=delete;
    ~Model(){if(ptr) unmap_file(ptr,length);}
    SV word(u32 w) const {return SV(pool.data()+words[w].off,words[w].bytes);}
    SV code(const Term& t) const {return SV(codes.data()+t.off,2*words[t.wid].len);}
    const Header& info() const {return header;}
};
} // namespace hl
