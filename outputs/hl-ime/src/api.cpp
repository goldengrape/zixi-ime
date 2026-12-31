// Small, synchronous C ABI for the GTK/IBus bridge and external front ends.
// Each handle is single-threaded. Query results live until the next operation.
#include "engine.hpp"
#include <filesystem>
#include <memory>
#include <string>
namespace {
struct Handle {
    hl::Model model;
    hl::Engine engine;
    std::string reply;
    Handle(const char* path,hl::Settings settings):model(path),engine(model,settings) {}
};
thread_local std::string error;
#if defined(_WIN32)
#define PUBLIC extern "C"
#else
#define PUBLIC extern "C" __attribute__((visibility("default")))
#endif
}
PUBLIC const char* hl_error() {return error.c_str();}
PUBLIC Handle* hl_create(const char* path,const char* assoc,const char* rank,
                         const char* short_rank,const char* classes,int flags) {
    try {
        hl::Settings opts;
        opts.fuzzy=flags&1;
        opts.abbreviate=!(flags&2);
        opts.repair=!(flags&4);
        if(flags&8) {opts.beam=6;opts.single=13;opts.final=20;}
        if(!path) throw std::runtime_error("no model specified");
        auto h=std::make_unique<Handle>(path,opts);
        if(assoc && *assoc) h->engine.associations(assoc);
        if(classes && *classes) h->engine.classes(classes);
        auto exp_path = hl::path_from_utf8(path).parent_path() / "expert.hle";
        std::error_code stat;
        if(std::filesystem::is_regular_file(exp_path, stat)) {
            auto u8 = exp_path.u8string();
            h->engine.homophones(std::string(u8.begin(), u8.end()));
        }
        if(rank && *rank) h->engine.weights(rank,false);
        if(short_rank && *short_rank) h->engine.weights(short_rank,true);
        // Build the reverse lexicon at startup rather than on the first committed prefix.
        h->engine.query("ni","我",1);
        h->engine.reset();
        return h.release();
    } catch(const std::exception& e){error=e.what();return nullptr;}
}
PUBLIC void hl_destroy(Handle* h) {delete h;}
PUBLIC void hl_reset(Handle* h) {if(h) h->engine.reset();}
PUBLIC const char* hl_query(Handle* h,const char* keys,const char* left,int top,int ui) {
    try {
        if(!h || !keys) throw std::runtime_error("invalid query arguments");
        auto list=h->engine.query(keys,left ? left:"",top,ui);
        h->reply.clear();
        if(ui && !list.empty() && list.front().kind<2)
            h->reply+=h->engine.completion(keys,list.front().text);
        h->reply+='\n';
        for(auto& item:list) {
            h->reply+=std::to_string(item.used); h->reply+='\t';
            h->reply+=std::to_string(item.kind); h->reply+='\t';
            h->reply+=item.text;h->reply+='\n';
        }
        return h->reply.c_str();
    } catch(const std::exception& e){error=e.what();return nullptr;}
}
PUBLIC int hl_boost(Handle* h,const char* code,const char* word,float amount) {
    try {return h && code && word && h->engine.boost(code,word,amount);}
    catch(const std::exception& e){error=e.what();return 0;}
}
PUBLIC const char* hl_normalize(Handle* h,const char* keys) {
    try {
        if(!h || !keys) return nullptr;
        h->reply=keys;
        return h->engine.normalize(h->reply) ? h->reply.c_str():nullptr;
    } catch(const std::exception& e){error=e.what();return nullptr;}
}
