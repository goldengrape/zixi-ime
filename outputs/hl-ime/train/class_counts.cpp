#include "trie.hpp"
#include <omp.h>
#include <mutex>
#include <atomic>

namespace hl {
constexpr size_t K=192;
struct Category {
    u16 rank;
    u8 group;
    int8_t reg;
};
static_assert(sizeof(Category)==4);
using Table=std::vector<Category>;

struct ClassCount {
    const Table& info;
    std::vector<u64> two,three,out,in;
    ClassCount(const Table& t,size_t n):info(t),two(K*K),three(K*K*K),out(n*K),in(n*K) {
        for(auto& v:t) require(v.rank<n && v.group<K,"invalid category");
    }
    template<class T>
    void take(T* x,int n,unsigned scale) {
        x[0]=BOS; x[n+1]=EOS;
        unsigned last=0;
        for(int i=1;i<=n+1;++i) {
            Category a=info[x[i-1]],b=info[x[i]];
            unsigned pair=a.group*K+b.group;
            two[pair]+=scale;
            if(i>=2) three[last*K+b.group]+=scale;
            if(a.rank) out[a.rank*K+b.group]+=scale;
            if(b.rank) in[b.rank*K+a.group]+=scale;
            last=pair;
        }
    }
    void add(const ClassCount& src) {
        auto plus=[](auto& x,auto& y) {
            for(size_t i=0;i<x.size();++i) x[i]+=y[i];
        };
        plus(two,src.two);plus(three,src.three);plus(out,src.out);plus(in,src.in);
    }
    void save(const fs::path& dir,const std::string& type) {
        output(dir/(type+"-two.raw"),two);
        output(dir/(type+"-three.raw"),three);
        output(dir/(type+"-out.raw"),out);
        output(dir/(type+"-in.raw"),in);
    }
};
int run(int argc,char** argv) {
    require(argc>=4,"usage: class_counts LEX.tsv COUNTS CORPUS.txt ...");
    double start=now();
    Lex lex(argv[1],false);
    fs::path dir(argv[2]);
    auto ct=read_data<Category>(dir/"c.cid"),wt=read_data<Category>(dir/"w.cid");
    auto totals=read_data<Totals>(dir/"w1.dat");
    require(ct.size()==ALPHABET && wt.size()==lex.words.size() && totals.size()==wt.size(),"size mismatch");
    std::vector<u32> ids(wt.size());
    u32 next=0;
    for(size_t i=0;i<totals.size();++i) {
        if(i<4 || retained(lex.words[i],totals[i])) ids[i]=next++;
        else wt[i]=wt[UNK];
    }
    output(dir/"word_ids.dat",ids);
    Trie trie(lex);
    lex.words.clear();
    ClassCount chars(ct,8192),words(wt,49152);
    std::mutex mutex;
    std::atomic<bool> failed=false;
    #pragma omp parallel
    {
        ClassCount ch(ct,8192),wd(wt,49152);
        std::vector<Totals> ignored(wt.size());
        #pragma omp for schedule(dynamic,1) nowait
        for(int k=3;k<argc;++k) {
            if(failed) continue;
            try {
                unsigned weight=fs::path(argv[k]).filename().string().starts_with("lccc") ? 4 : 1;
                std::ifstream f(argv[k]);
                require(!!f,"cannot open corpus");
                std::string line;
                u16 c[102]={};
                u32 w[102]={};
                while(std::getline(f,line)) {
                    int n=0;
                    for(size_t i=0;i<line.size() && n<97;) {
                        u32 cp=read_cp(line,i);
                        if(hanzi(cp)) c[++n]=char_id(cp);
                        else if(cp!='\r'){n=0;break;}
                    }
                    if(!n || n>96) continue;
                    int m=trie.segment(c+1,n,w+1,ignored.data(),false);
                    ch.take(c,n,weight);
                    wd.take(w,m,weight);
                }
                require(f.eof(),"read error");
                std::lock_guard lock(mutex);
                std::cerr<<argv[k]<<" ("<<now()-start<<" s)\n";
            } catch(const std::exception& e) {
                failed=true;
                std::lock_guard lock(mutex);
                std::cerr<<e.what()<<"\n";
            }
        }
        std::lock_guard lock(mutex);
        chars.add(ch); words.add(wd);
    }
    require(!failed,"corpus error");
    chars.save(dir,"c"); words.save(dir,"w");
    std::cerr<<"Completed in "<<now()-start<<" s\n";
    return 0;
}
}
int main(int argc,char** argv) {
    try {return hl::run(argc,argv);}
    catch(const std::exception& e) {std::cerr<<e.what()<<"\n";return 1;}
}
