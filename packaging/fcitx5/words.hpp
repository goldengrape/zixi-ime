// Fcitx5 local learning; compatible with the existing IBus words.sqlite3.
#pragma once
#include <glib.h>
#include <sqlite3.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

struct Handle;
extern "C" {
Handle *hl_create(const char *, const char *, const char *, const char *, const char *, int);
void hl_destroy(Handle *);
const char *hl_query(Handle *, const char *, const char *, int, int);
const char *hl_normalize(Handle *, const char *);
void hl_reset(Handle *);
int hl_boost(Handle *, const char *, const char *, float);
const char *hl_error();
}

inline bool han(gunichar c) {
    return c==0x3007 || (c>=0x3400 && c<=0x4dbf) || (c>=0x4e00 && c<=0x9fff) ||
           (c>=0x20000 && c<=0x323af);
}
inline std::string tail(const std::string &s) {
    const char *first=s.c_str(), *end=first+s.size(), *p=end;
    for (int i=0; i<24 && p!=first; ++i) {
        const char *q=g_utf8_find_prev_char(first,p);
        if (!q || !han(g_utf8_get_char_validated(q,p-q))) break;
        p=q;
    }
    return {p,end};
}
struct Choice { std::string text; size_t used; int kind; };
class Words {
    using Db=std::unique_ptr<sqlite3,decltype(&sqlite3_close)>;
    using Stmt=std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)>;
    Handle *h_;
    const std::filesystem::path path_;
    Db db_{nullptr,sqlite3_close};
    bool enabled_=true;
    struct Personal { std::string word; int count; };
    std::unordered_map<std::string,std::vector<Personal>> learned_;
    static bool valid(const std::string &code,const std::string &text) {
        return !code.empty() && code.size()<=24 && !text.empty() &&
            code.find_first_not_of("abcdefghijklmnopqrstuvwxyz;")==std::string::npos &&
            g_utf8_validate(text.data(),text.size(),nullptr) && g_utf8_strlen(text.data(),text.size())<=12 &&
            tail(text)==text;
    }
    bool sql(const char *s) { return sqlite3_exec(db_.get(),s,nullptr,nullptr,nullptr)==SQLITE_OK; }
    Stmt stmt(const char *query) {
        sqlite3_stmt *st=nullptr;
        if (sqlite3_prepare_v2(db_.get(),query,-1,&st,nullptr)!=SQLITE_OK) return {nullptr,sqlite3_finalize};
        return {st,sqlite3_finalize};
    }
    bool open() {
        if (db_) return true;
        if (!enabled_) return false;
        std::error_code ec;
        std::filesystem::create_directories(path_.parent_path(),ec);
        sqlite3 *raw=nullptr;
        int rc=sqlite3_open_v2(path_.c_str(),&raw,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_NOFOLLOW,nullptr);
        db_.reset(raw);
        if (rc!=SQLITE_OK) { db_.reset(); enabled_=false; return false; }
        // File mode matches IBus. Refuse to use a database we cannot keep private.
        std::filesystem::permissions(path_,std::filesystem::perms::owner_read|
            std::filesystem::perms::owner_write,std::filesystem::perm_options::replace,ec);
        sqlite3_busy_timeout(db_.get(),100);
        if (ec || !sql("PRAGMA secure_delete=ON") ||
            !sql("CREATE TABLE IF NOT EXISTS words(code TEXT NOT NULL,word TEXT NOT NULL,"
                 "times INTEGER NOT NULL,updated INTEGER NOT NULL,PRIMARY KEY(code,word))")) {
            db_.reset(); enabled_=false; return false;
        }
        return true;
    }
  public:
    explicit Words(Handle *h):h_(h),path_(std::filesystem::path(g_get_user_data_dir())/"hl-ime"/"words.sqlite3") {
        std::error_code ec;
        if (std::filesystem::exists(path_,ec) && open()) reload();
    }
    std::string normalize(const std::string &code) const {
        const char *p=hl_normalize(h_,code.c_str());
        return p ? p : code;
    }
    void reload() {
        learned_.clear();
        auto q=stmt("SELECT code,word,times FROM words ORDER BY updated DESC LIMIT 4096");
        for (;q && sqlite3_step(q.get())==SQLITE_ROW;) {
            auto *a=sqlite3_column_text(q.get(),0), *b=sqlite3_column_text(q.get(),1);
            if (!a || !b) continue;
            std::string code(reinterpret_cast<const char *>(a),sqlite3_column_bytes(q.get(),0));
            std::string word(reinterpret_cast<const char *>(b),sqlite3_column_bytes(q.get(),1));
            if (!valid(code,word)) continue;
            learned_[code].push_back({std::move(word),std::clamp(sqlite3_column_int(q.get(),2),0,10000)});
        }
        // Stable sort: recency breaks equal-count ties only.
        for (auto &[code,words]:learned_) std::stable_sort(words.begin(),words.end(),[](const Personal &a,const Personal &b){return a.count>b.count;});
    }
    void edit(const std::string &raw,const std::string &word,bool forget=false) {
        if (!valid(raw,word) || !open()) return;
        const auto code=normalize(raw);
        auto q=stmt(forget ? "DELETE FROM words WHERE code=? AND word=?" :
                           "INSERT INTO words VALUES(?,?,1,?) ON CONFLICT(code,word) DO UPDATE "
                           "SET times=min(times+1,10000),updated=excluded.updated");
        if (!q) return;
        sqlite3_bind_text(q.get(),1,code.c_str(),code.size(),SQLITE_TRANSIENT);
        sqlite3_bind_text(q.get(),2,word.c_str(),word.size(),SQLITE_TRANSIENT);
        if (!forget) sqlite3_bind_int64(q.get(),3,std::chrono::duration_cast<std::chrono::nanoseconds>(
                                         std::chrono::system_clock::now().time_since_epoch()).count());
        const bool saved=sqlite3_step(q.get())==SQLITE_DONE;
        q.reset();
        if (!saved) return;
        if (!forget) sql("DELETE FROM words WHERE rowid IN (SELECT rowid FROM words ORDER BY updated DESC LIMIT -1 OFFSET 4096)");
        reload();
    }
    void supplement(const std::string &code,std::vector<Choice> &items,std::string &hint,size_t limit) const {
        if (learned_.empty()) return;
        if (auto it=learned_.find(normalize(code));it!=learned_.end()) {
            auto bonus=[](int n){return std::min(3.,.6*std::log1p(n));};
            const auto &words=it->second;
            std::unordered_map<std::string,int> counts;
            for (const auto &w:words) counts.emplace(w.word,w.count);
            struct Ranked { double cost; Choice item; };
            std::vector<Ranked> scored;
            for (size_t i=0;i<items.size();++i) {
                auto &item=items[i]; int n=0;
                if (item.used==code.size()) if (auto c=counts.find(item.text);c!=counts.end()) {
                    n=c->second; counts.erase(c);
                    if(n) item.kind=5;
                }
                scored.push_back({std::log(double(i+1))-bonus(n),std::move(item)});
            }
            size_t added=0;
            for (const auto &w:words) if(w.count && counts.contains(w.word)) {
                scored.push_back({std::log(5.)-bonus(w.count),{w.word,code.size(),5}});
                if (++added==5) break;
            }
            std::stable_sort(scored.begin(),scored.end(),[](const Ranked &a,const Ranked &b){return a.cost<b.cost;});
            items.clear(); for (auto &v:scored) items.push_back(std::move(v.item));
            if (!items.empty() && !hint.starts_with(items.front().text)) hint.clear();
        }
        for (size_t i=std::min<size_t>(24,code.size()-1)/2*2;i>=2;i-=2) {
            auto it=learned_.find(normalize(code.substr(0,i)));
            if (it==learned_.end()) continue;
            const auto &w=it->second[0].word;
            if (std::none_of(items.begin(),items.end(),[&](const auto &c){return c.used==i && c.text==w;}))
                items.insert(items.begin()+std::min<size_t>(5,items.size()),{w,i,5});
            break;
        }
        if (items.size()>limit) items.resize(limit);
    }
};
