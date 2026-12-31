#include "engine.hpp"
#include <numeric>
#include <sstream>
#include <iostream>

namespace hl {
namespace {
static constexpr SV neighbors[] = {
    "qwsz", "vghn", "xdfv", "erfsxc", "wrsd", "rtdgcv", "tyfhvb", "yugjbn",
    "uojk", "uihknm", "iojlm", "opk;", "njk", "bhjm", "ipkl", "ol;",
    "wa", "etdf", "weadzx", "ryfg", "yihj", "cfgb", "qeas", "zsdc", "tugh", "asx", "lp"
};

void unique_append(List& dest, Candidate h) {
    for (auto& prev : dest) if (prev.text == h.text && prev.used == h.used) return;
    dest.push_back(std::move(h));
}
bool better(const Candidate& a, const Candidate& b) {
    return a.score != b.score ? a.score > b.score : a.text < b.text;
}
int common(SV a, SV b) {
    size_t i = 0;
    while (i < a.size() && i < b.size() && a[i] == b[i]) ++i;
    return int(i);
}
} // namespace

Ranker Ranker::prior() {
    Ranker r;
    auto& x = r.linear;
    x[C2] = .05f; x[C3] = .125f; x[C4] = .51f;
    x[W1] = .035f; x[W2] = .10f; x[W3] = .32f;
    x[DICT] = .05f; x[PRON] = .96f;
    x[SKIP2] = .12f; x[SKIP3] = .13f; x[F_NEAR] = .085f;
    x[NW] = .28f; x[SINGLE] = -.05f; x[POS] = .52f;
    x[FIRST_C] = -.27f; x[FIRST_W] = -.17f;
    x[END_C] = .20f; x[END_W] = .12f;
    x[EXP_R] = .18f; x[EXP_L] = .16f; x[EXP_TOPIC] = .10f; x[EXP_MIN] = .08f;
    return r;
}
float Ranker::operator()(const Features& f, int n) const {
    float score = std::inner_product(f.begin(), f.end(), linear.begin(), 0.f);
    for (size_t j = 0; j < cross.size(); ++j)
        score += f[j] * std::inner_product(f.begin(), f.end(), cross[j].begin(), 0.f) / n;
    return score;
}
void Ranker::load(const std::string& path) {
    std::ifstream f(path_from_utf8(path));
    std::string magic;
    int nf = -1, nq = -1;
    f >> magic >> nf >> nq;
    require(f && magic == "HLR1" && (nf == NF || nf == 52 || nf == 38) && (nq == 0 || nq == nf),
            "invalid ranker " + path);
    auto read = [&](Features& w) {
        w.fill(0);
        for (int i = 0; i < nf; ++i)
            if (!(f >> w[i]) || !std::isfinite(w[i]) || std::abs(w[i]) > 1.e4f)
                throw std::runtime_error("invalid ranker coefficient");
    };
    read(linear);
    cross.resize(nq);
    for (auto& v : cross) read(v);
}

Engine::Engine(const Model& model, Settings config) : m(model), settings(config) {
    settings.beam = std::clamp(config.beam, 2, 128);
    settings.final = std::clamp(config.final, 9, 256);
    settings.single = std::clamp(config.single, 4, 128);
    for (int i = 0; i < NKEY; ++i) {
        int ini = i / KEY_COUNT, fin = i % KEY_COUNT;
        char a = ini == 26 ? ';' : char('a' + ini), b = fin == 26 ? ';' : char('a' + fin);
        int r = range_id(i, 1);
        bool found = false;
        for (u32 j = m.ranges[r]; j < m.ranges[r + 1]; ++j) {
            const auto& t = m.terms[j];
            auto s = m.word(t.wid);
            if (s == "的") de = t.wid;
            if (s == "地") di = t.wid;
            if (s == "得") dei = t.wid;
            if (m.words[t.wid].tier != 5) found = true;
            initials[ini].push_back(j);
        }
        common_pair[i] = found;
        valid[i] = found || m.ranges[r] != m.ranges[r + 1];
        aliases[i] = {a, b};
    }
    for (int i = 0; i < NKEY; ++i) {
        auto [a, b] = aliases[i];
        // Rime double_pinyin_mspy: zero initial, u/ü, ue/üe and semicolon for ing.
        if ((a == 'a' && SV("aljkh").find(b) != SV::npos) ||
            (a == 'e' && SV("ezrfg").find(b) != SV::npos)) a = 'o';
        if (a == 'a' && b == 'i') { a = 'o'; b = 'l'; }
        if (a == 'a' && b == 'n') { a = 'o'; b = 'j'; }
        if (a == 'a' && b == 'o') { a = 'o'; b = 'k'; }
        if (a == 'e' && b == 'n') { a = 'o'; b = 'f'; }
        if (a == 'e' && b == 'i') { a = 'o'; b = 'z'; }
        if (a == 'o' && b == 'u') { a = 'o'; b = 'b'; }
        if (SV("jqxy").find(a) != SV::npos && b == 'y') b = 'u';
        if (SV("jqxynl").find(a) != SV::npos && b == 'v') b = 't';
        if (valid[pair_index(a, b)]) aliases[i] = {a, b};
    }
    auto val = [&](u32 j) { auto& t = m.terms[j]; return m.words[t.wid].lex + t.pron; };
    for (auto& ids : initials) std::stable_sort(ids.begin(), ids.end(), [&](u32 a, u32 b) { return val(a) > val(b); });
    initials[0] = initials['o' - 'a'];
    initials[4] = initials['o' - 'a'];
    for (auto& f : frames) f.best.reserve(settings.final);
    temp.reserve(4096);
    entries.reserve(256);
}
void Engine::classes(const std::string& path) {
    std::ifstream file(path_from_utf8(path), std::ios::binary);
#ifdef HL_COMPACT
    std::istringstream decoded;
    char tag[4]{};
    file.read(tag,4);
    const bool packed=file && !std::memcmp(tag,"HQCL",4);
    if(packed) {
        file.seekg(0,std::ios::end);
        auto n=file.tellg()-std::streamoff(4);
        require(n>0 && n<(1<<26),"invalid HQCL size");
        file.seekg(4);
        std::vector<char> data(n);
        file.read(data.data(),n);
        constexpr size_t k=Classes::K;
        size_t size=24+4*(ALPHABET+m.words.size()-1)+2*(k*k+k*k*k+(8192+49152)*k);
        std::string bytes(size,0);
        require(file && ZSTD_decompress(bytes.data(),size,data.data(),n)==size,"invalid HQCL data");
        decoded.str(std::move(bytes));
    } else file.seekg(0);
    std::istream& f=packed ? static_cast<std::istream&>(decoded) : file;
#else
    auto& f=file;
#endif
    char magic[4]{};
    u32 k = 0;
    f.read(magic, 4);
    f.read(reinterpret_cast<char*>(&k), 4);
    require(f && !std::memcmp(magic, "HLC1", 4) && k == Classes::K, "invalid cluster model");
    categories.load(f, ALPHABET, 8192);
    word_categories.load(f, m.words.size() - 1, 49152);
    reset();
}
void Engine::associations(const std::string& path) {
    std::ifstream in(path_from_utf8(path), std::ios::binary);
    char magic[4]{};
    in.read(magic, 4);
#ifdef HL_COMPACT
    if(in && !std::memcmp(magic,"HQAS",4)) {
        in.seekg(0,std::ios::end);
        auto size=in.tellg()-std::streamoff(4);
        require(size>0 && size<(1<<26),"invalid HQAS size");
        in.seekg(4);
        std::vector<char> packed(size);
        in.read(packed.data(),size);
        skip.resize(3*4096*4096+sizeof(cmap));
        require(in && ZSTD_decompress(skip.data(),skip.size(),packed.data(),packed.size())==skip.size(),
                "invalid HQAS data");
        std::memcpy(cmap.data(),skip.data(),sizeof(cmap));
        skip.erase(skip.begin(),skip.begin()+sizeof(cmap));
        require(*std::max_element(cmap.begin(),cmap.end())<4096,"invalid HQAS map");
        reset();
        return;
    }
#endif
    require(in && !std::memcmp(magic, "HLA1", 4), "invalid association file");
    in.read(reinterpret_cast<char*>(cmap.data()), sizeof(cmap));
    skip.resize(size_t(3) * 4096 * 4096);
    in.read(reinterpret_cast<char*>(skip.data()), skip.size());
    require(in && *std::max_element(cmap.begin(), cmap.end()) < 4096, "invalid association table");
    reset();
}
void Engine::homophones(const std::string& path) {
    experts.load(path, m.terms.size());
    reset();
}
void Engine::history_features(Features& f, SV text) const {
    u16 v[MAX_HAN + 14];
    int k = 0;
    if (prefix_cp.size() < 10) v[k++] = cmap[BOS];
    for (int j = std::max(0, int(prefix_cp.size()) - 10); j < int(prefix_cp.size()); ++j) v[k++] = prefix_cp[j];
    int first = k;
    for (size_t i = 0; i < text.size();) v[k++] = cmap[char_id(read_cp(text, i))];
    v[k++] = cmap[EOS];
    for (int j = first; j < k; ++j) {
        float best = 0;
        for (int i = std::max(j - 10, 0); i <= j - 2; ++i) {
            int dist = j - i;
            int group = std::min(2, dist - 2);
            float a = skip[(group * 4096 + v[i]) * 4096 + v[j]] / 24.f;
            if (v[i] == v[j] && v[i]) f[REP] += 1.f;
            f[SKIP2 + group] += a;
            best = std::max(best, a);
            f[SKIP_BAD] += std::min(a, 0.f);
        }
        f[STRONG] += best;
    }
}
void Engine::expert_features(Features& f, const u32* tids, int count) const {
    if (experts.empty() || count <= 0) return;
    bool any_active = false;
    for (int t = 0; t < count; ++t) {
        if (experts.active[tids[t]]) { any_active = true; break; }
    }
    if (!any_active) return;

    u16 cbuf[MAX_HAN + 16];
    int nc = 0;
    int left_take = std::min(10, int(prefix_raw_cp.size()));
    if (left_take == 0) cbuf[nc++] = BOS;
    else {
        for (int j = int(prefix_raw_cp.size()) - left_take; j < int(prefix_raw_cp.size()); ++j)
            cbuf[nc++] = prefix_raw_cp[j];
    }
    int cand_c0 = nc;
    u32 wbuf[MAX_HAN + 4];
    int wpos[MAX_HAN + 4];
    int wlen[MAX_HAN + 4];
    wbuf[0] = frames[0].best.empty() ? BOS : frames[0].best[0].wd.last;
    for (int k = 1; k <= count; ++k) {
        u32 tid = tids[count - k]; // tids is stored reverse (end -> start) in reconstruct
        u32 wid = m.terms[tid].wid;
        wbuf[k] = wid;
        wpos[k] = nc;
        SV text = m.word(wid);
        size_t off = 0;
        int l = 0;
        while (off < text.size() && nc < MAX_HAN + 13) {
            cbuf[nc++] = char_id(read_cp(text, off));
            ++l;
        }
        wlen[k] = l;
    }
    wbuf[count + 1] = EOS;
    cbuf[nc] = EOS;
    cbuf[nc + 1] = 0;
    (void)cand_c0;

    u16 topic_seen[24];
    for (int k = 1; k <= count; ++k) {
        u32 tid = tids[count - k];
        if (!experts.active[tid]) continue;
        int a = wpos[k];
        int b = a + wlen[k];
        float er = experts.lookup(tid, Experts::R1_CHAR, cbuf[b]);
        if (b < nc) {
            er += 0.65f * experts.lookup(tid, Experts::R2_CHAR, cbuf[b + 1]);
            er += 0.75f * experts.lookup(tid, Experts::R12_CHAR, Experts::pack_pair(cbuf[b], cbuf[b + 1]));
        }
        er += 0.85f * experts.lookup(tid, Experts::R1_WORD, wbuf[k + 1]);

        float el = experts.lookup(tid, Experts::L1_CHAR, a > 0 ? cbuf[a - 1] : BOS);
        el += 0.85f * experts.lookup(tid, Experts::L1_WORD, wbuf[k - 1]);

        float et = 0.0f;
        int nt = 0;
        if (!cmap.empty()) {
            auto add_t = [&](int p) {
                u16 tc = cmap[cbuf[p]];
                if (!tc) return;
                for (int z = 0; z < nt; ++z) if (topic_seen[z] == tc) return;
                if (nt < 24) {
                    topic_seen[nt++] = tc;
                    et += experts.lookup(tid, Experts::TOPIC_CHAR, tc);
                }
            };
            for (int p = std::max(0, a - 10); p <= a - 2; ++p) if (cbuf[p] > EOS) add_t(p);
            for (int p = b + 2; p <= std::min(nc - 1, b + 9); ++p) if (cbuf[p] > EOS) add_t(p);
            if (nt > 2) et *= (1.414f / std::sqrt(float(nt)));
        }

        f[EXP_R] += er;
        f[EXP_L] += el;
        f[EXP_TOPIC] += et;
        f[EXP_MIN] = std::min(f[EXP_MIN], er + el + 0.5f * et);
    }
}
void Engine::weights(const std::string& path, bool is_short) {
    if (is_short) { short_rank.load(path); fitted_short = true; }
    else long_rank.load(path);
}
void Engine::reset() {
    previous.clear(); context.clear(); complete = -1;
}
bool Engine::boost(SV raw, SV word, float amount) {
    std::string k(raw);
    if (k.empty() || k.size() > MAX_HAN * 2 || k.size() % 2 || han_count(word) != int(k.size() / 2)
        || !canonical(k) || !std::isfinite(amount)) return false;
    k += word;
    if (amount > 0) learned[k] = std::min(amount, 12.f); else learned.erase(k);
    reset();
    return true;
}
bool Engine::canonical(std::string& code) const {
    bool ok = true;
    for (size_t i = 1; i < code.size(); i += 2) {
        int k = pair_index(code[i - 1], code[i]);
        if (k < 0) return false;
        auto ab = aliases[k];
        code[i - 1] = ab[0]; code[i] = ab[1];
        ok &= valid[pair_index(ab[0], ab[1])];
    }
    return ok;
}
u32 Engine::word_id(SV text) {
    if (reverse.empty()) {
        reverse.resize(std::bit_ceil(m.words.size() * 3 / 2));
        for (u32 i = 4; i + 1 < m.words.size(); ++i) {
            size_t j = std::hash<SV>{}(m.word(i)) & (reverse.size() - 1);
            while (reverse[j]) j = (j + 1) & (reverse.size() - 1);
            reverse[j] = i;
        }
    }
    size_t j = std::hash<SV>{}(text) & (reverse.size() - 1);
    while (reverse[j]) {
        if (m.word(reverse[j]) == text) return reverse[j];
        j = (j + 1) & (reverse.size() - 1);
    }
    return UNK;
}
void Engine::set_context(SV left) {
    if (complete >= 0 && context == left) return;
    complete = 0; previous.clear(); context = left;
    State s;
    prefix_cp.clear();
    prefix_raw_cp.clear();
    prev_char = prev_word = 0;
    // Only the contiguous Han suffix may affect the next query.
    std::vector<size_t> offsets;
    for (size_t i = 0; i < left.size();) {
        size_t b = i;
        auto cp = read_cp(left, i);
        if (!hanzi(cp)) {
            offsets.clear(); prefix_cp.clear(); prefix_raw_cp.clear();
            s.ch = {}; prev_char = 0; continue;
        }
        offsets.push_back(b);
        u32 id = char_id(cp);
        prev_char = s.ch.last;
        s.ch = m.chars.score(s.ch, id).next(id);
        prefix_cp.push_back(cmap[id]);
        prefix_raw_cp.push_back(u16(id));
    }
    offsets.push_back(left.size());
    if (offsets.size() > 1) {
        int n = int(offsets.size()) - 1;
        int begin = std::max(0, n - 20);
        std::array<float, 21> dp{};
        std::array<Hist, 21> hist{};
        std::array<u32, 21> penultimate{};
        for (int i = begin + 1; i <= n; ++i) {
            float best = -1e30f;
            for (int j = i - 1; j >= std::max(i - 8, begin); --j) {
                u32 w = word_id(left.substr(offsets[j], offsets[i] - offsets[j]));
                if (w == UNK && i - j > 1) continue;
                auto p = m.tokens.score(hist[j - begin], w);
                float v = dp[j - begin] + .55f * m.words[w].lex + .45f * p.lp3;
                if (v > best) {
                    penultimate[i - begin] = hist[j - begin].last;
                    best = v; hist[i - begin] = p.next(w);
                }
            }
            dp[i - begin] = best;
        }
        s.wd = hist[n - begin];
        prev_word = penultimate[n - begin];
    }
    frames[0].best.assign(1, s);
}
void Engine::lookup(SV key, std::vector<u32>& ids, int cap) const {
    ids.clear();
    if (key.size() == 1) {
        int ki = key_index(key[0]);
        if (ki < 0) return;
        auto& v = initials[ki];
        ids.insert(ids.end(), v.begin(), v.begin() + std::min(v.size(), size_t(cap)));
        return;
    }
    int pi = pair_index(key[0], key[1]);
    if (pi < 0) return;
    auto r = range_id(pi, int((key.size() + 1) / 2));
    u32 lo = m.ranges[r], hi = m.ranges[r + 1];
    if (key.size() > 2) while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (m.code(m.terms[mid]) < key) lo = mid + 1;
        else hi = mid;
    }
    bool partial = key.size() % 2 != 0;
    for (; lo < m.ranges[r + 1]; ++lo) {
        SV found = m.code(m.terms[lo]);
        if (found.size() != key.size() + partial || !found.starts_with(key)) break;
        ids.push_back(lo);
        if (!partial && int(ids.size()) >= cap) break;
    }
    if (partial && int(ids.size()) > cap) {
        auto val = [&](u32 j) { auto& t = m.terms[j]; return m.words[t.wid].lex + t.pron; };
        std::partial_sort(ids.begin(), ids.begin() + cap, ids.end(), [&](u32 a, u32 b) {
            auto x = val(a), y = val(b); return x != y ? x > y : a < b;
        });
        ids.resize(cap);
    }
}
Arc Engine::arc(u32 id) const {
    auto& t = m.terms[id];
    auto& w = m.words[t.wid];
    Arc a;
    a.tid = id; a.wid = t.wid; a.n = w.len;
    a.prior = .035f * w.lp + .05f * w.lex + .96f * t.pron + .28f - .05f * (w.len == 1);
    SV text = m.word(t.wid);
    if (!learned.empty()) {
        std::string k(m.code(t)); k += text;
        if (auto it = learned.find(k); it != learned.end()) a.prior += it->second;
    }
    size_t off = 0;
    for (int i = 0; i < a.n; ++i) {
        u32 cp = read_cp(text, off);
        a.cp[i] = char_id(cp);
        a.hash = a.hash * 1000003u + cp; a.factor *= 1000003u;
    }
    return a;
}
float Engine::grammar(u32 prev2, u32 prev, u32 w) const {
    u8 pos = m.words[w].pos, left = m.words[prev2].pos;
    if (prev == de && de) return pos & 1 ? .8f : pos & 2 ? -.2f : 0.f;
    if (prev == di && di) return pos & 2 ? 1.f : pos & 1 ? -.8f : 0.f;
    if (prev == dei && dei) return (left & 2) && (pos & 12) ? 1.f : pos & 1 ? -.55f : 0.f;
    return 0;
}
void Engine::advance(SV key, int pos, bool partial) {
    temp.clear();
    const int last = int(key.size());
    const bool clustered = !categories.meta.empty();
    const bool has_lookahead = !partial && pos < decode_target && right_cp[pos] != 0;
    const u16 next_c = has_lookahead ? right_cp[pos] : 0;
    const u32 next_w = has_lookahead ? right_wid[pos] : 0;

    for (int span = 1; span <= std::min(pos, MAX_WORD); ++span) {
        int start = pos - span;
        auto& src = frames[start].best;
        if (src.empty()) continue;
        int cap = span == 1 ? (pos == 1 ? (partial ? 96 : 192) : settings.single)
                            : (span == 2 ? 36 : (span == 3 ? 18 : 12));
        if (partial && pos != 1) cap = span == 1 ? 48 : (span == 2 ? 32 : 16);
        lookup(key.substr(start * 2, last - start * 2), entries, cap);
        int width = std::min(settings.beam, int(src.size()));
        for (auto id : entries) {
            auto a = arc(id);
            auto& w = m.words[a.wid];
            for (int p = 0; p < width; ++p) {
                auto& prev = src[p];
                auto prob = m.tokens.score(prev.wd, a.wid);
                float score = prev.cost + a.prior + .10f * prob.lp2 + .32f * prob.lp3
                              + .07f * float(prob.b != NIL)
                              + .36f * grammar(BOS, prev.wd.last, a.wid);
                if (clustered) {
                    u32 gw = word_categories.meta[prev.wd.last].group * Classes::K
                             + word_categories.meta[a.wid].group;
                    score += .04f * (word_categories.two[gw] / 16.f);
                }
                if (prev.wd.last == BOS) score -= .17f * (prob.lp3 - w.lp);
                auto ch = prev.ch;
                for (int j = 0; j < a.n; ++j) {
                    auto c = a.cp[j];
                    auto q = m.chars.score(ch, c);
                    score += .05f * q.lp2 + .125f * q.lp3 + .51f * q.lp4
                             + .06f * float(q.b != NIL) + .065f * float(q.c != NIL);
                    if (clustered) {
                        u32 gc = categories.meta[ch.last].group * Classes::K + categories.meta[c].group;
                        score += .035f * (categories.two[gc] / 16.f);
                    }
                    if (ch.last == BOS) score -= .27f * (q.lp4 - m.chars.one[c].lp);
                    ch = q.next(c);
                }
                Hist next_wd = prob.next(a.wid);
                float rscore = score;
                if (has_lookahead) {
                    rscore += .15f * m.chars.score(ch, next_c).lp3;
                    if (next_w) rscore += .10f * m.tokens.score(next_wd, next_w).lp2;
                }
                temp.push_back({score, rscore, id, u16(p), prev.hash * a.factor + a.hash, ch, next_wd});
            }
        }
    }
    auto& dst = frames[pos].best;
    dst.clear();
    if (temp.empty()) return;
    auto cmp = [](const State& a, const State& b) {
        if (a.rank != b.rank) return a.rank > b.rank;
        if (a.term != b.term) return a.term < b.term;
        return a.from < b.from;
    };
    int limit = (pos == 1 ? 256 : settings.final);
    size_t take = std::min(temp.size(), size_t(limit * 3 + 12));
    if (take < temp.size()) std::nth_element(temp.begin(), temp.begin() + take, temp.end(), cmp);
    std::sort(temp.begin(), temp.begin() + take, cmp);
    for (size_t j = 0; j < take && int(dst.size()) < limit; ++j) {
        auto& cand = temp[j];
        int count = 0;
        bool dup = false;
        for (auto& h : dst) {
            if (h.hash == cand.hash) { dup = true; break; }
            count += h.term == cand.term;
        }
        if (!dup && count < std::max(6, settings.beam / 2)) dst.push_back(cand);
    }
}

float Engine::score_features(const Features& f, int n, bool partial, bool left, float personal) const {
    float s = long_rank(f, n);
    if (n >= 2 && n <= 4 && fitted_short && !partial) s = short_rank(f, n);
    else if (n <= 3) {
        float alpha = left ? .30f : .55f;
        if (n == 1) {
            s = left ? .6f * f[C4] + .2f * f[W3] + .2f * f[DICT] + f[PRON]
                       + .15f * f[EXP_L] + .10f * f[EXP_TOPIC]
                     : .63f * f[DICT] + .27f * f[C1] + .10f * f[C2] + f[PRON];
        } else {
            float isolated = f[DICT] + f[PRON] + .6f * f[FULL];
            if (n == 3) alpha *= .48f;
            s = s * (1 - alpha) + alpha * isolated;
        }
    }
    s += personal * ((n > 1 && fitted_short) ? .115f : 1.f);
    return s;
}

Candidate Engine::reconstruct(int n, int i, bool partial) {
    auto& end = frames[n].best[i];
    Candidate h;
    h.used = 2 * n - int(partial); h.kind = partial ? 1 : 0;
    auto& f = h.feats;
    u32 path[MAX_HAN];
    int count = 0, pos = n;
    while (pos > 0) {
        const auto& st = frames[pos].best[i];
        path[count++] = st.term;
        pos -= m.words[m.terms[st.term].wid].len; i = st.from;
    }
    auto ch = frames[0].best[0].ch, wd = frames[0].best[0].wd;
    const bool left = ch.last != BOS;
    u32 prev2 = prev_word ? prev_word : BOS;
    bool clustered = !categories.meta.empty();
    Classes::Cursor hc{prev_char, ch.last}, hw{prev_word, wd.last};
    float personal = 0;
    f[FULL] = float(count == 1);
    f[LATTICE] = end.cost;
    h.text.reserve(3 * n);
    float worst1 = 0.0f, worst2 = 0.0f;
    int syl_idx = 0;
    for (int t = count - 1; t >= 0; --t) {
        auto& term = m.terms[path[t]];
        u32 wid = term.wid;
        auto& w = m.words[wid];
        auto text = m.word(wid);
        h.text += text;
        f[NW] += 1; f[SINGLE] += w.len == 1; f[LONGWORD] += std::max(0, int(w.len) - 2);
        f[COV] += w.len >= 3 ? w.len : 0;
        f[OOV] += w.tier >= 3;
        f[PRON] += term.pron;
        auto wp = m.tokens.score(wd, wid);
        f[W1] += w.lp; f[DICT] += w.lex; f[W2] += wp.lp2; f[W3] += wp.lp3;
        if (clustered) word_categories.add(hw, wid, wp.a == NIL, &f[WC2]);
        f[WHIT2] += wp.a != NIL; f[WHIT3] += wp.b != NIL;
        if (wd.last == BOS) f[FIRST_W] = wp.lp3 - w.lp;
        f[MIN_W] = std::min(f[MIN_W], wp.lp3 / w.len);
        f[W3_BAD] += std::min(0.f, wp.lp3 + 10.f);
        f[POS] += grammar(prev2, wd.last, wid);
        prev2 = wd.last; wd = wp.next(wid);
        size_t off = 0;
        for (int j = 0; j < w.len; ++j, ++syl_idx) {
            u16 c = char_id(read_cp(text, off));
            auto cp = m.chars.score(ch, c);
            if (clustered) categories.add(hc, c, cp.b == NIL, &f[CC2]);
            f[C1] += m.chars.one[c].lp; f[C2] += cp.lp2;
            f[C3] += cp.lp3; f[C4] += cp.lp4;
            f[HIT2] += cp.a != NIL; f[HIT3] += cp.b != NIL; f[HIT4] += cp.c != NIL;
            if (j == 0) { f[CB2] += cp.lp2; f[CB3] += cp.lp3; f[CB4] += cp.lp4; }
            if (ch.last == BOS) f[FIRST_C] = cp.lp4 - m.chars.one[c].lp;
            if (cp.lp4 < worst1) {
                worst2 = worst1; h.worst_syl2 = h.worst_syl1;
                worst1 = cp.lp4; h.worst_syl1 = syl_idx;
            } else if (cp.lp4 < worst2) {
                worst2 = cp.lp4; h.worst_syl2 = syl_idx;
            }
            f[MIN_C] = std::min(f[MIN_C], cp.lp4);
            f[C4_BAD] += std::min(0.f, cp.lp4 + 7.f);
            ch = cp.next(c);
        }
        if (!learned.empty()) {
            std::string k(m.code(term)); k += text;
            if (auto it = learned.find(k); it != learned.end()) personal += it->second;
        }
    }
    f[WORST2_C] = worst2;
    f[END_C] = m.chars.score(ch, EOS).lp4;
    f[END_W] = m.tokens.score(wd, EOS).lp3;
    if (clustered) {
        if (n >= 5) {
            categories.add(hc, EOS, false, &f[CC2]);
            word_categories.add(hw, EOS, false, &f[WC2]);
        }
        f[C_CONS] = f[C_STYLE] * f[C_STYLE] / n;
        f[W_CONS] = f[W_STYLE] * f[W_STYLE] / count;
    }
    if (!skip.empty()) history_features(f, h.text);
    if (!experts.empty()) expert_features(f, path, count);
    h.score = score_features(f, n, partial, left, personal);
    return h;
}

List Engine::decode(SV code, SV left, int top) {
    const int pairs = int(code.size() / 2);
    const bool partial = code.size() % 2;
    int n = pairs + partial;
    set_context(left);
    int reused = std::min(complete, common(previous, code) / 2);

    // Fast right-context syllable lookahead table for A* forward beam guidance
    decode_target = pairs;
    std::vector<u32> look_ids;
    for (int p = std::max(1, reused + 1); p < pairs; ++p) {
        u32 best_wid = 0;
        u16 best_cp = 0;
        float best_v = -1e30f;
        for (int sp = std::min(3, pairs - p); sp >= 1; --sp) {
            lookup(code.substr(2 * p, 2 * sp), look_ids, 1);
            if (!look_ids.empty()) {
                const auto& t = m.terms[look_ids[0]];
                float v = m.words[t.wid].lex + t.pron + 0.55f * (sp - 1);
                if (v > best_v) {
                    best_v = v;
                    best_wid = t.wid;
                    size_t off = 0;
                    best_cp = char_id(read_cp(m.word(t.wid), off));
                }
            }
        }
        right_wid[p] = best_wid;
        right_cp[p] = best_cp;
    }

    for (int i = reused + 1; i <= pairs; ++i) advance(code.substr(0, 2 * i), i, false);
    previous = code.substr(0, pairs * 2);
    complete = pairs;
    if (partial) advance(code, n, true);
    auto& last = frames[n].best;
    List results;
    results.reserve(last.size());
    for (size_t i = 0; i < last.size(); ++i) results.push_back(reconstruct(n, i, partial));
    std::sort(results.begin(), results.end(), better);
    if (int(results.size()) > top) results.resize(top);
    return results;
}

// Dual-granularity character-offset beam decoder supporting both strict multi-word
// initial shorthand (e.g. wmrj -> 我们软件) and mixed full-MSPY + initial shorthand!
List Engine::decode_mixed(SV input, SV left, int top, bool allow_single_init) {
    const int L = int(input.size());
    if (L < 2 || L > 2 * MAX_HAN) return {};
    set_context(left);
    struct MState {
        float cost = 0;
        u32 term = NIL;
        u16 from_pos = 0, from_idx = 0;
        u8 abbr_syls = 0;
        u64 hash = 0;
        Hist ch, wd;
    };
    std::vector<std::vector<MState>> mf(L + 1);
    MState init_st{};
    init_st.ch = frames[0].best[0].ch;
    init_st.wd = frames[0].best[0].wd;
    mf[0].push_back(init_st);

    const bool clustered = !categories.meta.empty();
    std::vector<MState> cur_temp;
    cur_temp.reserve(1024);
    std::vector<u32> ids;

    auto push_arc = [&](int start, u32 tid, float extra_pen, u8 add_abbr) {
        const auto& src = mf[start];
        if (src.empty()) return;
        auto a = arc(tid);
        auto& w = m.words[a.wid];
        int width = std::min(14, int(src.size()));
        for (int p = 0; p < width; ++p) {
            const auto& prev = src[p];
            auto prob = m.tokens.score(prev.wd, a.wid);
            float score = prev.cost + a.prior + extra_pen + .10f * prob.lp2 + .32f * prob.lp3
                          + .07f * float(prob.b != NIL) + .36f * grammar(BOS, prev.wd.last, a.wid);
            if (clustered) {
                u32 gw = word_categories.meta[prev.wd.last].group * Classes::K
                         + word_categories.meta[a.wid].group;
                score += .04f * (word_categories.two[gw] / 16.f);
            }
            if (prev.wd.last == BOS) score -= .17f * (prob.lp3 - w.lp);
            auto ch = prev.ch;
            for (int j = 0; j < a.n; ++j) {
                auto c = a.cp[j];
                auto q = m.chars.score(ch, c);
                score += .05f * q.lp2 + .125f * q.lp3 + .51f * q.lp4
                         + .06f * float(q.b != NIL) + .065f * float(q.c != NIL);
                if (clustered) {
                    u32 gc = categories.meta[ch.last].group * Classes::K + categories.meta[c].group;
                    score += .035f * (categories.two[gc] / 16.f);
                }
                if (ch.last == BOS) score -= .27f * (q.lp4 - m.chars.one[c].lp);
                ch = q.next(c);
            }
            cur_temp.push_back({score, tid, u16(start), u16(p), u8(prev.abbr_syls + add_abbr),
                                prev.hash * a.factor + a.hash, ch, prob.next(a.wid)});
        }
    };

    for (int end = 1; end <= L; ++end) {
        cur_temp.clear();
        // 1. Full 2-key MSPY word arcs
        for (int span = 1; span <= std::min(6, end / 2); ++span) {
            int start = end - 2 * span;
            if (mf[start].empty()) continue;
            std::string sub(input.substr(start, 2 * span));
            if (!canonical(sub)) continue;
            int cap = span == 1 ? 18 : (span == 2 ? 24 : 12);
            lookup(sub, ids, cap);
            for (u32 tid : ids) push_arc(start, tid, 0.0f, 0);
        }
        // 2. Multi-initial dictionary word arcs (2..6 initials from m.abbrev)
        for (int k = 2; k <= std::min(6, end); ++k) {
            int start = end - k;
            if (mf[start].empty()) continue;
            u32 ak = abbr_id(input.substr(start, k));
            if (!ak) continue;
            auto it = std::lower_bound(m.abbrev.begin(), m.abbrev.end(), ak,
                                       [](auto a, u32 x) { return a.key < x; });
            int taken = 0;
            for (; it != m.abbrev.end() && it->key == ak && taken < 16; ++it, ++taken) {
                push_arc(start, it->term, -0.52f * k + 0.25f, u8(k));
            }
        }
        // 3. Single-initial 1-char arcs (1 letter 'a'..'z')
        if (allow_single_init && !mf[end - 1].empty()) {
            int ki = key_index(input[end - 1]);
            if (ki >= 0 && ki < 26) {
                const auto& v = initials[ki];
                size_t cap = std::min<size_t>(v.size(), 14);
                for (size_t z = 0; z < cap; ++z) push_arc(end - 1, v[z], -1.65f, 1);
            }
        }

        if (cur_temp.empty()) continue;
        auto cmp = [](const MState& a, const MState& b) {
            return a.cost != b.cost ? a.cost > b.cost : a.term < b.term;
        };
        size_t limit = (end == L) ? 28 : 18;
        size_t take = std::min(cur_temp.size(), limit * 3 + 8);
        if (take < cur_temp.size()) std::nth_element(cur_temp.begin(), cur_temp.begin() + take, cur_temp.end(), cmp);
        std::sort(cur_temp.begin(), cur_temp.begin() + take, cmp);
        auto& dst = mf[end];
        for (size_t j = 0; j < take && dst.size() < limit; ++j) {
            const auto& cand = cur_temp[j];
            bool dup = false;
            int cnt = 0;
            for (const auto& h : dst) {
                if (h.hash == cand.hash) { dup = true; break; }
                cnt += h.term == cand.term;
            }
            if (!dup && cnt < 6) dst.push_back(cand);
        }
    }

    reset(); // Do not leave partial frame state dirty
    set_context(left);
    const bool has_left = frames[0].best[0].ch.last != BOS;
    const bool clustered_f = !categories.meta.empty();

    List results;
    for (size_t idx = 0; idx < mf[L].size(); ++idx) {
        if (mf[L][idx].abbr_syls == 0) continue; // Pure full-MSPY is already handled by decode()
        u32 path[MAX_HAN];
        int count = 0;
        int p = L, cur = int(idx);
        int total_han = 0;
        u8 abbr_syls = mf[L][idx].abbr_syls;
        while (p > 0) {
            const auto& st = mf[p][cur];
            path[count++] = st.term;
            total_han += m.words[m.terms[st.term].wid].len;
            int np = st.from_pos, ni = st.from_idx;
            p = np; cur = ni;
        }
        if (total_han <= 0 || total_han > MAX_HAN) continue;
        Candidate h;
        h.used = L;
        h.kind = 3;
        auto& f = h.feats;
        f[FULL] = float(count == 1);
        f[LATTICE] = mf[L][idx].cost;
        auto ch = frames[0].best[0].ch, wd = frames[0].best[0].wd;
        u32 prev2 = prev_word ? prev_word : BOS;
        Classes::Cursor hc{prev_char, ch.last}, hw{prev_word, wd.last};
        float worst1 = 0.0f, worst2 = 0.0f;
        for (int t = count - 1; t >= 0; --t) {
            auto& term = m.terms[path[t]];
            u32 wid = term.wid;
            auto& w = m.words[wid];
            auto text = m.word(wid);
            h.text += text;
            f[NW] += 1; f[SINGLE] += w.len == 1; f[LONGWORD] += std::max(0, int(w.len) - 2);
            f[COV] += w.len >= 3 ? w.len : 0;
            f[OOV] += w.tier >= 3;
            f[PRON] += term.pron;
            auto wp = m.tokens.score(wd, wid);
            f[W1] += w.lp; f[DICT] += w.lex; f[W2] += wp.lp2; f[W3] += wp.lp3;
            if (clustered_f) word_categories.add(hw, wid, wp.a == NIL, &f[WC2]);
            f[WHIT2] += wp.a != NIL; f[WHIT3] += wp.b != NIL;
            if (wd.last == BOS) f[FIRST_W] = wp.lp3 - w.lp;
            f[MIN_W] = std::min(f[MIN_W], wp.lp3 / w.len);
            f[W3_BAD] += std::min(0.f, wp.lp3 + 10.f);
            f[POS] += grammar(prev2, wd.last, wid);
            prev2 = wd.last; wd = wp.next(wid);
            size_t off = 0;
            for (int j = 0; j < w.len; ++j) {
                u16 c = char_id(read_cp(text, off));
                auto cp = m.chars.score(ch, c);
                if (clustered_f) categories.add(hc, c, cp.b == NIL, &f[CC2]);
                f[C1] += m.chars.one[c].lp; f[C2] += cp.lp2;
                f[C3] += cp.lp3; f[C4] += cp.lp4;
                f[HIT2] += cp.a != NIL; f[HIT3] += cp.b != NIL; f[HIT4] += cp.c != NIL;
                if (j == 0) { f[CB2] += cp.lp2; f[CB3] += cp.lp3; f[CB4] += cp.lp4; }
                if (ch.last == BOS) f[FIRST_C] = cp.lp4 - m.chars.one[c].lp;
                if (cp.lp4 < worst1) { worst2 = worst1; worst1 = cp.lp4; }
                else if (cp.lp4 < worst2) { worst2 = cp.lp4; }
                f[MIN_C] = std::min(f[MIN_C], cp.lp4);
                f[C4_BAD] += std::min(0.f, cp.lp4 + 7.f);
                ch = cp.next(c);
            }
        }
        f[WORST2_C] = worst2;
        f[END_C] = m.chars.score(ch, EOS).lp4;
        f[END_W] = m.tokens.score(wd, EOS).lp3;
        if (clustered_f) {
            if (total_han >= 5) {
                categories.add(hc, EOS, false, &f[CC2]);
                word_categories.add(hw, EOS, false, &f[WC2]);
            }
            f[C_CONS] = f[C_STYLE] * f[C_STYLE] / total_han;
            f[W_CONS] = f[W_STYLE] * f[W_STYLE] / count;
        }
        if (!skip.empty()) history_features(f, h.text);
        if (!experts.empty()) expert_features(f, path, count);
        h.score = score_features(f, total_han, false, has_left, 0.0f) - 0.065f * float(abbr_syls);
        unique_append(results, std::move(h));
    }
    reset();
    std::sort(results.begin(), results.end(), better);
    if (int(results.size()) > top) results.resize(top);
    return results;
}

List Engine::abbreviations(SV code, int top) const {
    List out;
    u32 k = abbr_id(code);
    if (!k || code.size() < 2) return out;
    auto it = std::lower_bound(m.abbrev.begin(), m.abbrev.end(), k, [](auto a, u32 x) { return a.key < x; });
    for (; it != m.abbrev.end() && it->key == k && int(out.size()) < top; ++it) {
        auto& t = m.terms[it->term];
        unique_append(out, {std::string(m.word(t.wid)), m.words[t.wid].lex + t.pron, int(code.size()), 3});
    }
    return out;
}

// Unified noisy-channel single-edit typo correction (handles both illegal MSPY pairs
// AND anomaly-guided mid-sentence/short-word valid-pair typos & missed-key phase shifts!).
List Engine::correct(SV input, SV left, int top, bool soft, const Candidate* baseline) {
    static constexpr SV keys = "abcdefghijklmnopqrstuvwxyz;";
    struct Choice { std::string key; float penalty, proxy; };
    std::vector<Choice> choices;
    std::vector<u32> ids;
    int len = int(input.size()), bad = len;
    for (int i = 0; i + 1 < len; i += 2) {
        auto ab = aliases[pair_index(input[i], input[i + 1])];
        if (!valid[pair_index(ab[0], ab[1])]) { bad = i; break; }
    }
    std::string orig(input);
    bool orig_canon = (orig.size() % 2 == 0) && canonical(orig);
    auto propose = [&](std::string trial, float penalty) {
        if (trial.empty() || trial.size() > 2 * MAX_HAN || trial.size() % 2 != 0) return;
        if (!canonical(trial)) return;
        if (orig_canon && trial == orig) return;
        for (auto& q : choices) if (q.key == trial) { q.penalty = std::min(q.penalty, penalty); return; }
        choices.push_back({std::move(trial), penalty, 0});
    };

    if (soft) {
        for (int i = 0; i < len; ++i) {
            char c = input[i], other = 0;
            for (auto pair : (i % 2 ? std::array<SV, 3>{"fg", "jh", "n;"} : std::array<SV, 3>{"zv", "ci", "su"})) {
                if (pair[0] == c) other = pair[1];
                if (pair[1] == c) other = pair[0];
            }
            if (other) { std::string t(input); t[i] = other; propose(std::move(t), 0.14f); }
        }
    } else if (len % 2 == 1) {
        // Odd length >= 5: either 1 missed key (insert 1 key -> len+1 even) or 1 extra key (delete 1 key -> len-1 even)!
        if (len >= 5) {
            int hi = (bad < len) ? std::min(len - 1, bad + 1) : (len - 1);
            for (int i = 0; i <= hi; ++i) {
                std::string del_t(input);
                del_t.erase(i, 1);
                propose(std::move(del_t), 0.16f);
            }
            int ins_hi = (bad < len) ? std::min(len, bad + 2) : len;
            for (int i = 0; i <= ins_hi; ++i) {
                for (char k : keys) {
                    std::string ins_t(input);
                    ins_t.insert(ins_t.begin() + i, k);
                    propose(std::move(ins_t), 0.14f);
                }
            }
        }
    } else if (bad < len) {
        // Even length with an invalid MSPY syllable at `bad`
        for (int i = bad; i < std::min(len, bad + 2); ++i) {
            for (char k : keys) if (k != input[i]) {
                std::string t(input); t[i] = k;
                float pen = neighbors[key_index(input[i])].find(k) != SV::npos ? 0.09f : 0.24f;
                propose(std::move(t), pen);
            }
        }
        for (int i = std::max(0, bad - 1); i < std::min(len - 1, bad + 2); ++i) {
            std::string t(input); std::swap(t[i], t[i + 1]); propose(std::move(t), 0.05f);
        }
    } else {
        // Even length where all MSPY pairs are valid, triggered by LM cliff / rare syllable anomaly!
        // 1. All adjacent transpositions across the string
        for (int i = 0; i < len - 1; ++i) {
            if (input[i] != input[i + 1]) {
                std::string t(input); std::swap(t[i], t[i + 1]);
                propose(std::move(t), 0.055f);
            }
        }
        // 2. Focus QWERTY neighbor substitutions around worst-scoring syllables & rare syllables (or all for short words <= 10)
        std::vector<bool> suspect(len / 2, len <= 12);
        if (len > 12 && baseline) {
            for (int s : {baseline->worst_syl1, baseline->worst_syl2}) {
                if (s >= 0 && s < len / 2) {
                    for (int d = -1; d <= 1; ++d)
                        if (s + d >= 0 && s + d < len / 2) suspect[s + d] = true;
                }
            }
        }
        for (int s = 0; s < len / 2; ++s) {
            auto ab = aliases[pair_index(input[2 * s], input[2 * s + 1])];
            if (!common_pair[pair_index(ab[0], ab[1])]) suspect[s] = true;
            if (!suspect[s]) continue;
            for (int i = 2 * s; i < 2 * s + 2; ++i) {
                for (char k : neighbors[key_index(input[i])]) {
                    std::string t(input); t[i] = k;
                    propose(std::move(t), 0.095f);
                }
            }
        }
    }

    if (choices.empty()) return {};

    // Fast O(N) dictionary DP proxy screening
    for (auto& q : choices) {
        auto& k = q.key;
        int n = int(k.size()) / 2;
        float best[MAX_HAN + 1]{};
        for (int i = 1; i <= n; ++i) {
            best[i] = -1e10f;
            int end = 2 * i;
            for (int j = i - 1; j >= std::max(i - 5, 0); --j) {
                lookup(SV(k).substr(j * 2, end - 2 * j), ids, 1);
                if (!ids.empty()) {
                    auto& t = m.terms[ids[0]];
                    float v = best[j] + m.words[t.wid].lex + t.pron + 0.45f * (i - j - 1);
                    best[i] = std::max(best[i], v);
                }
            }
        }
        q.proxy = best[n] / std::max(1, n) - 3.5f * q.penalty;
    }
    std::sort(choices.begin(), choices.end(), [](const Choice& a, const Choice& b) {
        return a.proxy != b.proxy ? a.proxy > b.proxy : a.key < b.key;
    });

    struct Restore {
        Settings& s;
        Settings prev;
        ~Restore() { s = prev; }
    } restore{settings, settings};
    settings.beam = 6; settings.single = 12; settings.final = 12;
    reset();
    List pool;
    size_t budget = len > 48 ? 4 : (len > 24 ? 8 : (soft ? 5 : 12));
    for (size_t i = 0; i < std::min(budget, choices.size()); ++i) {
        auto& q = choices[i];
        auto a = decode(q.key, left, 3);
        for (auto& cand : a) {
            cand.kind = 2;
            cand.used = len;
            // Calibrated directly on the exact same Ranker scale as normal decode()!
            cand.score -= q.penalty;
            pool.push_back(std::move(cand));
        }
    }
    reset();
    std::sort(pool.begin(), pool.end(), better);
    List result;
    for (auto& h : pool) {
        unique_append(result, std::move(h));
        if (int(result.size()) >= top) break;
    }
    return result;
}

List Engine::lexical_repairs(SV input, int top) const {
    const int n = int(input.size());
    if (n < 5 || n > MAX_WORD * 2) return {};
    static constexpr SV keys = "abcdefghijklmnopqrstuvwxyz;";
    List list;
    std::vector<u32> ids;
    std::string canonical_raw(input); canonical(canonical_raw);
    auto try_key = [&](std::string trial, float penalty) {
        if (trial.size() > MAX_WORD * 2 || trial.size() % 2 != 0 || !canonical(trial) || trial == canonical_raw) return;
        lookup(trial, ids, 1);
        if (ids.empty()) return;
        const auto& t = m.terms[ids.front()];
        const auto& w = m.words[t.wid];
        float mass = w.lex + t.pron;
        if ((w.tier >= 3 && mass < -15.5f) || mass < -19.0f) return;
        float value = mass + .85f * w.len - penalty;
        list.push_back({std::string(m.word(t.wid)), value, n, 2});
    };
    std::string t(input);
    if (n % 2 == 0) {
        for (int i = 0; i < n - 1; ++i) if (t[i] != t[i + 1]) {
            std::swap(t[i], t[i + 1]); try_key(t, 0); std::swap(t[i], t[i + 1]);
        }
        for (int i = 0; i < n; ++i) {
            for (char other : neighbors[key_index(input[i])]) {
                t[i] = other; try_key(t, .85f);
            }
            t[i] = input[i];
        }
    } else {
        for (int i = 0; i < n; ++i) {
            t = input; t.erase(i, 1); try_key(t, 2.f);
            if (n >= 5) for (char k : keys) {
                t = input; t.insert(t.begin() + i, k); try_key(t, .55f);
            }
        }
    }
    std::sort(list.begin(), list.end(), better);
    List best;
    for (auto& h : list) {
        unique_append(best, std::move(h));
        if (int(best.size()) >= top) break;
    }
    return best;
}

std::string Engine::completion(SV keys, SV first) const {
    if (keys.size() < 3 || keys.size() > 16 || first.empty()) return {};
    std::string code(keys);
    if (!canonical(code)) return {};
    std::string result;
    float best = -1e5f;
    for (int n = int((keys.size() + 1) / 2) + 1; n <= std::min(MAX_WORD, int((keys.size() + 1) / 2) + 3); ++n) {
        int key = pair_index(code[0], code[1]);
        if (key < 0) return {};
        u32 r = range_id(key, n);
        auto first_term = m.terms.begin() + m.ranges[r], last_term = m.terms.begin() + m.ranges[r + 1];
        auto it = std::lower_bound(first_term, last_term, code, [&](const Term& t, SV k) { return m.code(t) < k; });
        for (; it != last_term && m.code(*it).starts_with(code); ++it) {
            auto& w = m.words[it->wid];
            if (!m.word(it->wid).starts_with(first) || w.tier >= 5) continue;
            float value = w.lex + it->pron - .6f * n;
            if (value > best) { best = value; result = m.word(it->wid); }
        }
    }
    return result;
}

List Engine::query(SV raw, SV left, int top, bool prefixes) {
    if (raw.empty() || raw.size() > 2 * MAX_HAN || top < 1) return {};
    top = std::min(top, 2048);
    std::string input(raw);
    for (char& c : input) {
        if (c >= 'A' && c <= 'Z') c += 32;
        if (key_index(c) < 0) return {};
    }
    if (left.size() > 256) left.remove_prefix(left.size() - 256);
    std::string code(input);
    bool exact = canonical(code);
    List out;
    if (exact) out = decode(code, left, top);
    bool rare = false;
    for (size_t i = 1; i < code.size(); i += 2)
        rare |= !common_pair[pair_index(code[i - 1], code[i])];

    const int n_est = std::max(1, int((input.size() + 1) / 2));
    List extras;

    // 1. When input has invalid MSPY pair (!exact): combine typo correction & mixed shorthand!
    if (!exact) {
        List rep_list, mix_list;
        if (settings.repair && input.size() >= 3)
            rep_list = correct(input, left, top, false, nullptr);
        if (settings.abbreviate && input.size() >= 2 && input.size() <= 40)
            mix_list = decode_mixed(input, left, top, true);
        if (mix_list.empty() && settings.abbreviate && input.size() <= 6)
            mix_list = abbreviations(input, std::max(top, 4));

        List combined;
        for (auto& c : rep_list) unique_append(combined, std::move(c));
        for (auto& c : mix_list) unique_append(combined, std::move(c));
        std::sort(combined.begin(), combined.end(), better);
        out = std::move(combined);
    } else {
        // 2. Input is syntactically valid MSPY (even length, or odd length with trailing partial initial):
        // Detect localized LM anomalies (missed-key phase shift, valid-syllable fat-finger typo, or shorthand collision)!
        const bool is_odd = (input.size() % 2 == 1);
        const float avg_c4 = out.empty() ? -10.f : (out[0].feats[C4] / float(n_est));
        const float min_c = out.empty() ? -10.f : out[0].feats[MIN_C];
        const bool not_dict_word = out.empty() || out[0].feats[FULL] == 0.f;

        // 2a. Odd-length >= 5 in non-UI (or severe anomaly in UI): check missed-key typo & mixed shorthand!
        if (is_odd && input.size() >= 5 && (!prefixes || avg_c4 < -5.2f)) {
            List alt_pool;
            if (settings.repair && (rare || avg_c4 < -4.4f || min_c < -6.5f)) {
                auto rep = correct(input, left, 4, false, out.empty() ? nullptr : &out[0]);
                for (auto& c : rep) unique_append(alt_pool, std::move(c));
            }
            if (settings.abbreviate && input.size() <= 40 && (rare || avg_c4 < -4.2f)) {
                auto mix = decode_mixed(input, left, 4, true);
                for (auto& c : mix) unique_append(alt_pool, std::move(c));
            }
            std::sort(alt_pool.begin(), alt_pool.end(), better);
            if (!alt_pool.empty()) {
                // In complete-input mode (!prefixes) an odd-length key string cannot be clean full MSPY
                // unless the user intended an incomplete final character; compare calibrated ranker scores!
                float margin = prefixes ? 0.10f : -0.04f;
                if (out.empty() || alt_pool[0].score > out[0].score + margin) {
                    List merged;
                    for (auto& c : alt_pool) unique_append(merged, std::move(c));
                    for (auto& c : out) unique_append(merged, std::move(c));
                    out.swap(merged);
                } else {
                    for (size_t i = 0; i < std::min<size_t>(3, alt_pool.size()); ++i)
                        unique_append(extras, std::move(alt_pool[i]));
                }
            }
        }
        // 2b. Even-length >= 4: check shorthand collision & valid-syllable fat-finger typo!
        else if (!is_odd && input.size() >= 4) {
            List alt_pool;
            if (settings.abbreviate && input.size() <= 32 && not_dict_word && (rare || avg_c4 < -5.15f)) {
                auto mix = decode_mixed(input, left, 4, input.size() <= 6 || avg_c4 < -5.6f);
                for (auto& c : mix) unique_append(alt_pool, std::move(c));
            }
            if (settings.repair && input.size() >= 6 && not_dict_word &&
                (rare || min_c < -6.65f || avg_c4 < -4.85f)) {
                auto rep = correct(input, left, 4, false, out.empty() ? nullptr : &out[0]);
                for (auto& c : rep) unique_append(alt_pool, std::move(c));
            }
            std::sort(alt_pool.begin(), alt_pool.end(), better);
            if (!alt_pool.empty()) {
                if (out.empty() || alt_pool[0].score > out[0].score + 0.035f) {
                    List merged;
                    unique_append(merged, std::move(alt_pool[0]));
                    if (alt_pool.size() > 1 && alt_pool[1].score > (out.empty() ? -1e9f : out[0].score + 0.035f))
                        unique_append(merged, std::move(alt_pool[1]));
                    for (auto& c : out) unique_append(merged, std::move(c));
                    for (size_t i = 1; i < alt_pool.size(); ++i) unique_append(merged, std::move(alt_pool[i]));
                    out.swap(merged);
                } else {
                    for (size_t i = 0; i < std::min<size_t>(2, alt_pool.size()); ++i)
                        unique_append(extras, std::move(alt_pool[i]));
                }
            }
        }
    }

    // Lexical dictionary word repair fallback & UI abbreviation hints
    if (settings.repair && input.size() >= 5 && input.size() <= 2 * MAX_WORD &&
        (rare || out.empty() || (prefixes && out[0].feats[FULL] == 0 && out[0].feats[MIN_C] < -7.f))) {
        auto hints = lexical_repairs(input, 2);
        if (!hints.empty() && out.empty() && hints[0].score > -15.f) {
            out.push_back(std::move(hints[0]));
            hints.erase(hints.begin());
        }
        for (auto& b : hints) unique_append(extras, std::move(b));
    }
    if (settings.abbreviate && prefixes && exact && input.size() >= 3 && input.size() <= 6) {
        auto ab = abbreviations(input, 2);
        for (auto& b : ab) unique_append(extras, std::move(b));
    }
    if (settings.fuzzy && exact && code.size() % 2 == 0 && code.size() <= 24) {
        auto alt = correct(input, left, 3, true, nullptr);
        for (auto& ans : alt) unique_append(extras, std::move(ans));
    }
    // Keep the first five whole-sentence proposals intact for number selection.
    if (prefixes && exact && code.size() > 2) {
        std::vector<u32> ids;
        int max_span = std::min(MAX_WORD, int(code.size() - 1) / 2);
        int n = 0;
        for (int span = max_span; span >= 1; --span) {
            if (n >= 2 && span != 1) continue;
            lookup(SV(code).substr(0, 2 * span), ids, span == 1 ? 4 : 2);
            if (ids.empty()) continue;
            for (auto id : ids) {
                auto& t = m.terms[id];
                unique_append(extras, {std::string(m.word(t.wid)), m.words[t.wid].lex + t.pron, 2 * span, 4});
            }
            ++n;
        }
    }
    if (!extras.empty()) {
        List mixed;
        int k = std::min(int(out.size()), exact ? 5 : 3);
        for (int i = 0; i < k; ++i) unique_append(mixed, std::move(out[i]));
        for (auto& ans : extras) unique_append(mixed, std::move(ans));
        for (size_t i = k; i < out.size() && int(mixed.size()) < top; ++i) unique_append(mixed, std::move(out[i]));
        out.swap(mixed);
    }
    if (prefixes && exact && code.size() == 2 && int(out.size()) < top) {
        std::vector<u32> all;
        lookup(code, all, top);
        for (u32 tid : all) {
            auto& t = m.terms[tid];
            unique_append(out, {std::string(m.word(t.wid)), m.words[t.wid].lex + t.pron, 2, 0});
            if (int(out.size()) >= top) break;
        }
    }
    if (int(out.size()) > top) out.resize(top);
    return out;
}
} // namespace hl
