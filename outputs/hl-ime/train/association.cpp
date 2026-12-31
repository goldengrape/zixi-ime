// Directed skip-1, skip-2 and windowed character associations in fixed point.
// The rare bucket is used only to estimate marginals, never to score a pair.
#include "data.hpp"
#include <omp.h>
#include <numeric>
#include <mutex>

namespace hl {
constexpr size_t DIM=4096, CELLS=DIM*DIM;
using Map=std::array<u16,ALPHABET>;
struct Counts {
    std::vector<u32> mat;
    Counts():mat(3*CELLS){}
    void take(const Map& map,const std::string& path) {
        const int mult=fs::path(path).filename().string().starts_with("lccc") ? 4 : 1;
        std::ifstream f(path);
        if(!f) throw std::runtime_error("cannot open "+path);
        std::string line;
        u16 c[100]; c[0]=map[BOS];
        while(std::getline(f,line)) {
            int n=0;
            for(size_t i=0;i<line.size() && n<97;) {
                u32 cp=read_cp(line,i);
                if(hanzi(cp)) c[++n]=map[char_id(cp)];
                else if(cp!='\r') {n=0;break;}
            }
            if(n<1||n>96) continue;
            c[++n]=map[EOS];
            for(int i=0;i<=n-2;++i) {
                u32* row=mat.data()+c[i]*DIM;
                row[c[i+2]]+=mult;
                if(i+3<=n) row[CELLS+c[i+3]]+=mult;
                for(int j=i+4;j<=std::min(i+10,n);++j)
                    row[2*CELLS+c[j]]+=mult;
            }
        }
        if(!f.eof()) throw std::runtime_error("bad corpus input");
    }
    void write(const Map& map,const std::string& output) const {
        std::ofstream out(output,std::ios::binary);
        out.write("HLA1",4);
        out.write(reinterpret_cast<const char*>(map.data()),sizeof(map));
        for(int h=0;h<3;++h) {
            const u32* p=mat.data()+h*CELLS;
            std::vector<int8_t> q(CELLS);
            std::vector<double> left(DIM), right(DIM);
            double total=0;
            for(size_t i=0;i<DIM;++i) for(size_t j=0;j<DIM;++j) {
                double x=p[i*DIM+j];
                left[i]+=x;right[j]+=x;total+=x;
            }
            for(size_t i=1;i<DIM;++i) for(size_t j=1;j<DIM;++j) {
                double e=left[i]*right[j]/std::max(total,1.);
                double x=p[i*DIM+j];
                double s=std::log((x+7.+e*.04)/(e*1.04+7.));
                q[i*DIM+j]=int8_t(std::clamp(std::lround(s*24),-127L,127L));
            }
            writev(out,q);
        }
        out.close(); require(!!out,"cannot write associations");
    }
};
int run(int argc,char** argv) {
    if(argc<4) {std::cerr<<"usage: association c1.dat OUT.hla CORPUS.txt ...\n";return 2;}
    auto freq=read_data<Totals>(argv[1]);
    require(freq.size()==ALPHABET,"incorrect letter counts");
    std::vector<u16> ids(ALPHABET);
    std::iota(ids.begin(),ids.end(),u16(0));
    std::stable_sort(ids.begin(),ids.end(),[&](auto a,auto b){return freq[a].total>freq[b].total;});
    Map map{};
    for(int i=1;i<int(DIM);++i) map[ids[i-1]]=u16(i);
    Counts all;
    double start=now();
    std::string error;
    #pragma omp parallel
    {
        Counts local;
        #pragma omp for schedule(dynamic,1)
        for(int i=3;i<argc;++i) {
            try {
                local.take(map,argv[i]);
                #pragma omp critical
                std::cerr<<argv[i]<<" ("<<now()-start<<" s)\n";
            } catch(const std::exception& e) {
                #pragma omp critical
                error=e.what();
            }
        }
        #pragma omp critical
        for(size_t i=0;i<all.mat.size();++i) all.mat[i]+=local.mat[i];
    }
    require(error.empty(),error);
    all.write(map,argv[2]);
    std::cerr<<"Completed in "<<now()-start<<" s\n";
    return 0;
}
}
int main(int argc,char** argv) {
    try{return hl::run(argc,argv);}
    catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
