#include "engine.hpp"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <sstream>
#include <sys/resource.h>

namespace hl {
namespace {
std::vector<std::string> fields(const std::string& line) {
    std::vector<std::string> out;
    std::istringstream s(line);
    for(std::string field;std::getline(s,field,'\t');) out.push_back(field);
    return out;
}
std::vector<u32> points(SV s) {
    std::vector<u32> out; for(size_t i=0;i<s.size();) out.push_back(read_cp(s,i));
    return out;
}
int distance(SV a,SV b) {
    auto x=points(a),y=points(b);
    std::vector<int> row(y.size()+1);
    std::iota(row.begin(),row.end(),0);
    for(auto c:x) {
        int last=row[0]++;
        for(size_t j=1;j<=y.size();++j) {
            int diag=last+(y[j-1]!=c); last=row[j];
            row[j]=std::min(diag,1+std::min(last,row[j-1]));
        }
    }
    return row.back();
}
struct Stats {
    int n=0, t1=0, t2=0, t5=0,oracle=0,empty=0;
    long long chars=0, errors=0;
    std::vector<double> times;
    void add(SV ref,const List& answers,double elapsed) {
        ++n;chars+=han_count(ref);
        errors+=distance(ref,answers.empty()?SV{}:answers.front().text);
        empty+=answers.empty();
        for(size_t i=0;i<answers.size();++i) if(answers[i].text==ref) {
            t1+=i==0; t2+=i<2; t5+=i<5; ++oracle;break;
        }
        times.push_back(elapsed);
    }
    void timing(std::ostream& f) {
        if(times.empty())return;
        std::sort(times.begin(),times.end());
        auto q=[&](double p){return times[size_t(std::ceil(p*times.size()))-1];};
        f<<" mean="<<std::accumulate(times.begin(),times.end(),0.)/times.size()
         <<" p50="<<q(.5)<<" p95="<<q(.95)<<" p99="<<q(.99)<<" ms";
    }
    void report(SV label) {
        require(n>0,"empty test set");
        std::cout<<label<<std::fixed<<std::setprecision(3)<<" N="<<n<<" chars="<<chars
                 <<" hits="<<t1<<","<<t2<<","<<t5<<" Top1="<<100.*t1/n<<" Top2="<<100.*t2/n
                 <<" Top5="<<100.*t5/n<<" oracle="<<100.*oracle/n<<" CER="<<100.*errors/chars
                 <<" errors="<<errors<<" empty="<<empty;
        timing(std::cout);std::cout<<"\n";
    }
};
struct Cli {
    std::string model,assoc,classes,experts,rank,short_rank,preds,dump,left;
    std::vector<std::string> benches,keys;
    Settings options;
    int top=9,limit=0;
    bool interactive=false, machine=false,replay=false,verify=false, bare=false,ui=false;
};
int run(const Cli& cfg) {
    double begin=now();
    Model model(cfg.model,cfg.verify);
    Engine engine(model,cfg.options);
    if(!cfg.assoc.empty()) engine.associations(cfg.assoc);
    if(!cfg.classes.empty()) engine.classes(cfg.classes);
    if(!cfg.experts.empty()) engine.homophones(cfg.experts);
    if(!cfg.rank.empty()) engine.weights(cfg.rank);
    if(!cfg.short_rank.empty()) engine.weights(cfg.short_rank,true);
    std::cerr<<std::fixed<<std::setprecision(2)<<SV(model.info().magic,4)<<" "<<model.words.size()-5<<" words "
             <<model.terms.size()<<" readings "<<model.info().chars<<" training chars "
             <<model.info().size/1048576.<<" MiB load="<<(now()-begin)*1000<<" ms\n";
    std::ofstream pred,dump;
    if(!cfg.preds.empty()){pred.open(cfg.preds);require(!!pred,"cannot create predictions");}
    if(!cfg.dump.empty()){dump.open(cfg.dump,std::ios::binary);require(!!dump,"cannot create features");}
    for(auto& path:cfg.benches) {
        std::ifstream f(path); require(!!f,"cannot open "+path);
        Stats all,contested,strokes;
        std::string line;
        while((!cfg.limit || all.n<cfg.limit) && std::getline(f,line)) {
            if(!line.empty() && line.back()=='\r') line.pop_back();
            if(line.empty()) continue;
            auto v=fields(line);
            require(v.size()>=2 && !v[0].empty() && han_count(v[1])>0,"invalid row at "+std::to_string(all.n+1));
            SV keys=v[0],ref=v[1],left=(!cfg.bare && v.size()>=3 ? SV(v[2]):SV{});
            engine.reset();
            List answers;
            double elapsed=0;
            if(cfg.replay) {
                for(size_t j=1;j<=keys.size();++j) {
                    double start=now();
                    answers=engine.query(keys.substr(0,j),left,cfg.top,cfg.ui);
                    elapsed=(now()-start)*1000.;
                    strokes.times.push_back(elapsed);
                }
            } else {
                double start=now();
                answers=engine.query(keys,left,cfg.top,cfg.ui);
                elapsed=(now()-start)*1000.;
            }
            all.add(ref,answers,elapsed);
            if(v.size()>=5 && v[4]=="1") contested.add(ref,answers,elapsed);
            if(pred.is_open()) {
                pred<<keys<<'\t'<<ref<<'\t'<<elapsed;
                for(auto& h:answers) pred<<'\t'<<h.text;
                pred<<'\n';
            }
            if(dump.is_open()) for(auto& h:answers) {
                float header[]={float(all.n),float(han_count(ref)),float(distance(ref,h.text)),h.score};
                dump.write(reinterpret_cast<char*>(header),sizeof(header));
                dump.write(reinterpret_cast<const char*>(h.feats.data()),sizeof(h.feats));
            }
        }
        all.report(path);
        if(contested.n) contested.report("contested");
        if(cfg.replay) {
            std::cout<<"all keys="<<strokes.times.size(); strokes.timing(std::cout); std::cout<<"\n";
        }
    }
    if(dump.is_open()) {dump.close();require(!!dump,"cannot save features");}
    if(pred.is_open()) {pred.close();require(!!pred,"cannot save predictions");}
    auto show=[&](const std::string& line) {
        auto row=fields(line);
        auto candidates=row.empty()?List{}:engine.query(row[0],row.size()>1 ? row[1]:cfg.left,cfg.top,cfg.ui);
        if(!cfg.machine) std::cout<<(row.empty() ? "":row[0])<<"  ";
        for(size_t i=0;i<candidates.size();++i) {
            if(i) std::cout<<(cfg.machine ? "\t":"  ");
            auto& h=candidates[i];
            if(!cfg.machine) std::cout<<i+1<<".";
            std::cout<<h.text;
            if(!cfg.machine && h.kind) std::cout<<"("<<h.used<<"/"<<h.kind<<")";
        }
        std::cout<<std::endl;
    };
    for(auto& key:cfg.keys) show(key);
    if(cfg.interactive) {
        std::string line;
        while(std::getline(std::cin,line)) show(line);
    }
    struct rusage usage{}; getrusage(RUSAGE_SELF,&usage);
    std::cerr<<"peak RSS="<<usage.ru_maxrss/1024.<<" MiB\n";
    return 0;
}
void usage() {
    std::cerr<<"hl_ime_cpp MODEL [--assoc HLA] [--classes HLC] [--experts HLE] [--rank HLR] [--short-rank HLR] [--interactive | --batch | CODE...]"
               "\n  [--left HAN] [--top N] [--ui] [--fuzzy] [--exact] [--verify]"
               "\n  [--bench FILE.tsv] [--pred FILE.tsv] [--replay] [--bare] [--limit N]"
               "\n  [--features FILE.f32] [--beam N] [--single N] [--final N]\n";
}
}
}
int main(int argc,char** argv) {
    if(argc<2 || std::string_view(argv[1])=="--help"){hl::usage();return argc<2 ? 2:0;}
    try {
        hl::Cli c;
        c.model=argv[1];
        for(int i=2;i<argc;++i) {
            std::string a=argv[i];
            auto arg=[&]()->std::string {
                if(++i>=argc) throw std::runtime_error("missing argument after "+a);
                return argv[i];
            };
            if(a=="--assoc") c.assoc=arg();
            else if(a=="--classes") c.classes=arg();
            else if(a=="--experts") c.experts=arg();
            else if(a=="--rank") c.rank=arg();
            else if(a=="--short-rank") c.short_rank=arg();
            else if(a=="--bench") c.benches.push_back(arg());
            else if(a=="--left") c.left=arg();
            else if(a=="--pred") c.preds=arg();
            else if(a=="--features") c.dump=arg();
            else if(a=="--verify") c.verify=true;
            else if(a=="--top") c.top=std::stoi(arg());
            else if(a=="--limit") c.limit=std::stoi(arg());
            else if(a=="--beam") c.options.beam=std::stoi(arg());
            else if(a=="--single") c.options.single=std::stoi(arg());
            else if(a=="--final") c.options.final=std::stoi(arg());
            else if(a=="--interactive") c.interactive=true;
            else if(a=="--batch") c.interactive=c.machine=true;
            else if(a=="--bare") c.bare=true;
            else if(a=="--ui") c.ui=true;
            else if(a=="--replay") c.replay=true;
            else if(a=="--exact") c.options.repair=c.options.abbreviate=false;
            else if(a=="--fuzzy") c.options.fuzzy=true;
            else if(a.starts_with('-')) throw std::runtime_error("unknown option "+a);
            else c.keys.push_back(a);
        }
        hl::require(c.top>0 && c.top<=256 && c.limit>=0,"invalid result limit");
        hl::require(c.dump.empty()||c.benches.size()==1,"--features requires a single input");
        return hl::run(c);
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<"\n";return 1;
    }
}
