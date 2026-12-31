#include "data.hpp"
#include "../src/model.hpp"
#include <iomanip>
#include <numeric>

namespace hl {
struct Archive {
    Header h;
    std::ofstream stream;
    int index=0;
    explicit Archive(const fs::path& path):stream(path,std::ios::binary) {
        stream.write(reinterpret_cast<char*>(&h),sizeof(h));
        require(!!stream,"cannot create model");
    }
    template<class T> void add(Section s,const std::vector<T>& v) {
        require(index++==int(s),"bad section order");
        while(u64(stream.tellp())%8 && stream) stream.put(0);
        h.parts[s]={u64(stream.tellp()),v.size()};
        writev(stream,v);
    }
    void finish() {
        require(index==SECTIONS,"missing section");
        h.size=u64(stream.tellp());
        stream.seekp(0); stream.write(reinterpret_cast<char*>(&h),sizeof(h));
        stream.close();
        require(!!stream,"model write failed");
    }
};

using Thresholds=std::array<int,5>;
struct Builder {
    fs::path dir;
    Lex lex;
    std::vector<Totals> ct,wt;
    std::vector<Root> roots;
    std::vector<Word> words;
    std::vector<char> pool,codes;
    std::vector<Term> terms;
    std::vector<Abbr> abbrev;
    std::vector<u32> ranges,remap;
    std::vector<float> c_cont_lp,w_cont_lp;
    std::vector<Count> word_counts;
    Thresholds cutoff{};
    int chat_extra;
    u64 nc=0,nw=0;
    double start=now();
    explicit Builder(const fs::path& vocab,const fs::path& path,int chat):dir(path),lex(vocab,true),
        ct(read_data<Totals>(dir/"c1.dat")),wt(read_data<Totals>(dir/"w1.dat")),chat_extra(chat) {
        require(ct.size()==ALPHABET && wt.size()==lex.words.size(), "lexicon / counts mismatch");
        for(size_t i=3;i<ct.size();++i) nc+=ct[i].total;
        for(size_t i=3;i<wt.size();++i) nw+=wt[i].total;
        require(nc>0 && nw>0,"empty corpus");
    }
    double mass(const Count& c) const {return double(c.total)+chat_extra*double(c.chat);}
    void make_words() {
        double nwords=0, nchar=0;
        for(size_t i=2;i<wt.size();++i) nwords+=wt[i].total+double(chat_extra)*wt[i].chat;
        for(size_t i=2;i<ct.size();++i) nchar+=ct[i].total+double(chat_extra)*ct[i].chat;
        std::vector<double> cs(ALPHABET,.25);
        for(size_t i=4;i<wt.size();++i) {
            auto& w=lex.words[i];
            if(w.len==1) {
                size_t j=0;
                u32 ch=char_id(read_cp(w.text,j));
                cs[ch]=std::max(cs[ch],double(w.freq));
            }
        }
        double total=0;
        roots.resize(ALPHABET+1);
        for(size_t i=0;i<ct.size();++i) {
            cs[i]=ct[i].total+double(chat_extra)*ct[i].chat+0.12+cs[i]*(nchar/2.5e9)*.025;
            if(i>BOS) total+=cs[i];
        }
        for(size_t i=0;i<ct.size();++i) roots[i].lp=float(std::log(cs[i]/total));
        remap.assign(wt.size(),0);
        std::vector<double> base,lexical;
        double norm=0,lnorm=0;
        for(size_t i=0;i<wt.size();++i) {
            const auto& w=lex.words[i];
            const auto& t=wt[i];
            if(i>=4 && !retained(w,t)) continue;
            remap[i]=u32(words.size());
            Word dest;
            dest.off=u32(pool.size()); dest.bytes=u8(w.text.size());
            dest.len=w.len; dest.pos=w.tag; dest.tier=w.tier;
            pool.insert(pool.end(),w.text.begin(),w.text.end());
            words.push_back(dest);
            word_counts.push_back({words.size()-1,t.total,t.chat});
            const double freq = w.tier>=3 ? (w.tier==5 ? .2:12) :
                                 (w.freq==9999 ? 600: w.freq+1);
            double seg=t.total+double(chat_extra)*t.chat;
            double raw=t.surface+double(chat_extra)*t.chat_surface;
            // Use a dictionary pseudocount for genuinely unseen terms. Raw
            // substring counts disambiguate words split by the tokenizer.
            double dict = freq*(nwords/2.5e9)*(w.len==1 ? .22:.14);
            double unigram=seg+.065*raw+dict+.025;
            double stand=raw+dict*3+.5;
            if(i>BOS){norm+=unigram; lnorm+=stand;}
            base.push_back(unigram);
            lexical.push_back(stand);
        }
        for(size_t i=0;i<words.size();++i) {
            words[i].lp=float(std::log(base[i]/norm));
            words[i].lex=float(std::log(lexical[i]/lnorm));
        }
        words.push_back({}); // sentinel

        // Full runtime Modified Kneser-Ney continuation probability backoff:
        // N_{1+}(., x) suppresses context-bound tokens on unseen backoff while w.lex retains raw dictionary mass.
        auto apply_mkn = [&](const std::string& file_name, int bits, size_t vocab_sz,
                             double gamma, auto get_lp, auto set_lp) {
            auto path = dir / file_name;
            std::ifstream in(path, std::ios::binary);
            require(!!in && fs::file_size(path) % sizeof(Count) == 0, "invalid bigram file: " + path.string());
            const u64 mask = (1ull << bits) - 1;
            std::vector<double> cont(vocab_sz, 0.0);
            std::vector<Count> buf(262144);
            while (in.read(reinterpret_cast<char*>(buf.data()), buf.size() * sizeof(Count)) || in.gcount()) {
                size_t m = size_t(in.gcount()) / sizeof(Count);
                for (size_t k = 0; k < m; ++k) {
                    u32 u = u32((buf[k].key >> bits) & mask);
                    u32 x = u32(buf[k].key & mask);
                    if (bits == WBITS) {
                        if (u >= remap.size() || x >= remap.size()) continue;
                        u = remap[u]; x = remap[x];
                        if (!u || !x) continue;
                    }
                    if (u > BOS && x > BOS && x < vocab_sz) {
                        cont[x] += 1.0 + 0.35 * double(buf[k].chat > 0);
                    }
                }
            }
            double csum = 0.0;
            for (size_t x = BOS + 1; x < vocab_sz; ++x) csum += cont[x] + 0.08;
            if (csum <= 0.0) return;
            for (size_t x = BOS + 1; x < vocab_sz; ++x) {
                double p_cont = (cont[x] + 0.08) / csum;
                double p_uni = std::exp(double(get_lp(x)));
                set_lp(x, float(std::log(std::max(1e-12, (1.0 - gamma) * p_cont + gamma * p_uni))));
            }
        };
        apply_mkn("c2.dat", CBITS, ct.size(), 0.18,
                  [&](size_t x) { return roots[x].lp; },
                  [&](size_t x, float v) { roots[x].lp = v; });
        apply_mkn("w2.dat", WBITS, words.size() - 1, 0.24,
                  [&](size_t x) { return words[x].lp; },
                  [&](size_t x, float v) { words[x].lp = v; });
        const auto rank=[&](const Pron& a) {
            auto& w=lex.words[a.id];
            return words[remap[a.id]].lex+float(std::log(double(a.freq)/w.freq))-(a.tier==5 ? 5.f:0.f);
        };
        auto range=[](const std::string& k){return range_id(pair_index(k[0],k[1]),k.size()/2);};
        auto& p=lex.prons;
        std::erase_if(p,[&](const Pron& a){return remap[a.id]==0;});
        std::sort(p.begin(),p.end(),[&](const Pron& a,const Pron& b){
            auto ar=range(a.key),br=range(b.key);
            if(ar!=br) return ar<br;
            if(a.key!=b.key) return a.key<b.key;
            float x=rank(a),y=rank(b);
            if(x!=y) return x>y;
            return std::tie(a.id,a.tier,a.freq)<std::tie(b.id,b.tier,b.freq);
        });
        ranges.resize(NKEY*MAX_WORD+1);
        u32 r=0;
        std::vector<u32> group;
        SV prev="";
        for(auto& row:p) {
            auto& w=lex.words[row.id];
            auto id=remap[row.id];
            while(r<=range(row.key)) ranges[r++]=terms.size();
            if(prev!=row.key) {group.clear();prev=row.key;}
            if(std::find(group.begin(),group.end(),id)!=group.end()) continue;
            group.push_back(id);
            float penalty=std::min(0.f,float(std::log(double(row.freq)/w.freq)));
            if(row.tier==5) penalty-=w.tier==5 ? 3.5f:7.f;
            terms.push_back({id,u32(codes.size()),penalty});
            codes.insert(codes.end(),row.key.begin(),row.key.end());
            if(w.len>=2 && w.len<=6 && row.tier!=5) {
                std::string initials;
                for(size_t j=0;j<row.key.size();j+=2) initials+=row.key[j];
                if(auto k=abbr_id(initials)) abbrev.push_back({k,u32(terms.size()-1)});
            }
        }
        while(r<ranges.size()) ranges[r++]=terms.size();
        auto arank=[&](const Abbr& a) {
            auto& t=terms[a.term]; auto& w=words[t.wid];
            return w.lex+t.pron+0.5f*(w.tier<=2);
        };
        std::sort(abbrev.begin(),abbrev.end(),[&](auto& a,auto& b){
            if(a.key!=b.key) return a.key<b.key;
            float x=arank(a),y=arank(b);
            return x!=y ? x>y : a.term<b.term;
        });
        u32 prev_key=0; int seen=0;
        std::erase_if(abbrev,[&](auto& a) {
            if(a.key!=prev_key){prev_key=a.key;seen=0;}
            return ++seen>16;
        });
        std::cerr<<"packed words="<<words.size()-5<<" terms="<<terms.size()<<" abbr="<<abbrev.size()
                 <<" ("<<now()-start<<" s)\n";
    }

    template<int bits>
    std::pair<std::vector<Count>, std::array<double,3>> load(int order,const std::string& prefix,int threshold) {
        auto file=dir/(prefix+std::to_string(order)+".dat");
        std::ifstream in(file,std::ios::binary);
        require(!!in && fs::file_size(file)%sizeof(Count)==0,"invalid counts: "+file.string());
        constexpr u64 mask=(1u<<bits)-1;
        std::vector<Count> kept, buf(262144);
        u64 n1=0, n2=0, n3=0, n4=0;
        while(in.read(reinterpret_cast<char*>(buf.data()),buf.size()*sizeof(Count))||in.gcount()) {
            for(unsigned i=0;i<in.gcount()/sizeof(Count);++i) {
                auto c=buf[i];
                if(c.total==1) ++n1;
                else if(c.total==2) ++n2;
                else if(c.total==3) ++n3;
                else if(c.total==4) ++n4;
                if(mass(c)<threshold) continue;
                if constexpr(bits==WBITS) {
                    u64 key=0;
                    for(int j=order-1;j>=0;--j) {
                        u32 old=(c.key>>(bits*j))&mask;
                        if(old>=remap.size()) throw std::runtime_error("incorrect word id");
                        auto id=remap[old];
                        if(!id){key=0;break;}
                        key=(key<<bits)|id;
                    }
                    if(!key) continue;
                    c.key=key;
                }
                kept.push_back(c);
            }
        }
        require(in.eof(),"reading ngrams");
        std::sort(kept.begin(),kept.end(),[](const Count& a,const Count& b){return a.key<b.key;});
        // Exact Chen & Goodman Modified Kneser-Ney order-specific discounts D1, D2, D3+
        std::array<double,3> disc{.72, .93, 1.16};
        if(n1>100 && n2>50 && n3>20 && n4>10) {
            double Y = double(n1) / double(n1 + 2*n2);
            disc[0] = std::clamp(1.0 - 2.0 * Y * double(n2) / double(n1), 0.20, 0.95);
            disc[1] = std::clamp(2.0 - 3.0 * Y * double(n3) / double(n2), 0.40, 1.65);
            disc[2] = std::clamp(3.0 - 4.0 * Y * double(n4) / double(n3), 0.60, 2.25);
        }
        std::cerr<<prefix<<order<<" keep="<<kept.size()<<" cut="<<threshold
                 <<" MKN=("<<disc[0]<<","<<disc[1]<<","<<disc[2]<<") ("<<now()-start<<" s)\n";
        return {std::move(kept), disc};
    }

    template<int bits,class R>
    void encode(std::vector<R>& head,Archive& archive) {
        constexpr bool chars=bits==CBITS;
        constexpr int last=chars?4:3;
        constexpr u32 mask=(1u<<bits)-1;
        std::vector<Count> parent;
        if constexpr(chars) for(size_t i=0;i<ct.size();++i) parent.push_back({i,ct[i].total,ct[i].chat});
        else parent=word_counts;
        std::vector<Branch> two,three;
        std::vector<u32> leaves;
        for(int n=2;n<=last;++n) {
            auto [data, disc]=load<bits>(n,chars?"c":"w",cutoff[(chars?0:3)+n-2]);
            if(n==last) leaves.resize(data.size());
            else (n==2?two:three).resize(data.size()+1);
            auto set_parent=[&](size_t i,u32 start,float bow) {
                if(n==2) {head[i].start=start;head[i].bow=bow;}
                else (n==3?two:three)[i].child=make_ptr(start,bow);
            };
            auto lower=[&](u64 prefix,u32 x) {
                if(n==2) return head[x].lp;
                u32 a=u32(prefix)&mask;
                auto p2=find_tag(two.data(),head[a].start,head[a+1].start,x);
                float lp=p2==NIL ? head[a].bow+head[x].lp:prob(two[p2].tag);
                if(n==3) return lp;
                u32 b=(prefix>>bits)&mask;
                u32 h=find_tag(two.data(),head[b].start,head[b+1].start,a);
                if(h==NIL) return lp;
                // Fix HLM4 bug: h indexes into `two` (the bigram table), whose children live in `three`!
                u32 p3=find_tag(three.data(),two[h].start(),two[h+1].start(),x);
                return p3==NIL ? lp+two[h].bow():prob(three[p3].tag);
            };
            // Discount all retained counts and return the entire pruned mass
            // to the lower order. Sparse histories get extra prior strength.
            double tau=chars ? (n==2 ? 1.5:3.) : (n==2 ? 4.:5.);
            auto effective=[&](const Count& c) {
                double discount=c.total==1 ? disc[0] : c.total==2 ? disc[1] : disc[2];
                return std::max(0.0, mass(c)*(1.-discount/c.total));
            };
            size_t j=0;
            for(size_t i=0;i<parent.size();++i) {
                auto h=parent[i];
                double denominator=mass(h)+tau;
                size_t begin=j;
                double sum=0;
                while(j<data.size() && (data[j].key>>bits)==h.key) sum+=effective(data[j++]);
                if(sum>denominator+1e-4) throw std::runtime_error("inconsistent suffix counts");
                double alpha=std::max(.0055,1-sum/denominator);
                set_parent(i,u32(begin),float(std::log(alpha)));
                for(size_t k=begin;k<j;++k) {
                    u32 x=data[k].key&mask;
                    double lp=std::log(effective(data[k])/denominator+alpha*std::exp(lower(h.key,x)));
                    auto tag=make_tag(x,float(lp));
                    if(n==last) leaves[k]=tag;
                    else (n==2?two:three)[k].tag=tag;
                }
            }
            require(j==data.size(),"unmatched prefix: lower the previous cutoff");
            set_parent(parent.size(),u32(data.size()),0);
            parent=std::move(data);
        }
        if constexpr(chars) {
            // Lexicon and all transitions share a single read-only mapping.
            archive.add(CHAR1,head); archive.add(CHAR2,two); archive.add(CHAR3,three); archive.add(CHAR4,leaves);
        } else {
            archive.add(TEXT,pool); archive.add(WORDS,head); archive.add(KEYS,codes);
            archive.add(TERMS,terms); archive.add(RANGES,ranges); archive.add(ABBREV,abbrev);
            encode<CBITS>(roots,archive);
            archive.add(WORD2,two); archive.add(WORD3,leaves);
        }
    }
    void save(const fs::path& file) {
        make_words();
        lex.prons.clear(); lex.words.clear();
        Archive arch(file.string()+".tmp");
        arch.h.chars=nc; arch.h.tokens=nw;
        encode<WBITS>(words,arch);
        arch.finish();
        Model checked(file.string()+".tmp",true);
        fs::rename(file.string()+".tmp",file);
        std::cerr<<file<<" size="<<arch.h.size/1048576.<<" MiB ("<<now()-start<<" s)\n";
    }
};
}
int main(int argc,char** argv) {
    if(argc!=4 && argc!=10) {
        std::cerr<<"usage: pack LEX.tsv COUNTS OUTPUT [chat_extra c2 c3 c4 w2 w3]\n";
        return 2;
    }
    try {
        hl::Builder builder(argv[1],argv[2],argc==10 ? std::stoi(argv[4]):2);
        auto& c=builder.cutoff;
        c=builder.nc<50000000 ? hl::Thresholds{1,2,2,2,2}:hl::Thresholds{4,12,26,19,42};
        if(argc==10) for(int i=0;i<5;++i) c[i]=std::stoi(argv[5+i]);
        hl::require(c[0]>0&&c[0]<=c[1]&&c[1]<=c[2]&&c[3]>0&&c[3]<=c[4]
                    &&builder.chat_extra>=0,"invalid thresholds");
        builder.save(argv[3]);
    } catch(const std::exception& e) {std::cerr<<e.what()<<"\n";return 1;}
}
