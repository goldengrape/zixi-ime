// Closed-form empirical-Bayes bidirectional homophone confusion expert miner (HLE1).
// Zero neural networks, zero gradient descent: mines group-centered bidirectional
// local (L1/R1/R2/R12 char, L1/R1 word) and topic-window log-odds from training text.
#include "data.hpp"
#include "../src/model.hpp"
#include "../src/experts.hpp"
#include <omp.h>
#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace hl {
namespace {
constexpr size_t MAX_ACTIVE_WORDS = 24576; // 15-bit compact contested word ID
constexpr int EPARTS = 64;

struct ECount {
    u64 key; // (compact_wid << 25) | (cue_type << 22) | cue_val
    u32 count;
};

void sort_and_coalesce(std::vector<ECount>& v) {
    if (v.empty()) return;
    std::sort(v.begin(), v.end(), [](const ECount& a, const ECount& b) { return a.key < b.key; });
    size_t out = 0;
    for (size_t i = 0; i < v.size();) {
        ECount cur = v[i++];
        while (i < v.size() && v[i].key == cur.key) {
            cur.count += v[i].count;
            ++i;
        }
        v[out++] = cur;
    }
    v.resize(out);
}

struct EBucket {
    std::mutex mu;
    std::vector<ECount> vec;
    size_t next_compact = 1u << 21;
    void append(const ECount* p, size_t n) {
        if (!n) return;
        std::lock_guard<std::mutex> lock(mu);
        vec.insert(vec.end(), p, p + n);
        if (vec.size() >= next_compact) {
            sort_and_coalesce(vec);
            next_compact = std::max<size_t>(1u << 21, vec.size() + (vec.size() >> 1) + (1u << 20));
        }
    }
};

using EBuckets = std::array<EBucket, EPARTS>;

class ESink {
    static constexpr size_t CACHE_BITS = 19;
    static constexpr size_t CACHE_SIZE = 1ull << CACHE_BITS;
    static constexpr size_t CACHE_MASK = CACHE_SIZE - 1;
    static constexpr size_t BLK = 512;
    struct Block { unsigned n = 0; ECount v[BLK]; };

    std::unique_ptr<ECount[]> cache{new ECount[CACHE_SIZE]()};
    std::unique_ptr<Block[]> blocks{new Block[EPARTS]};
    EBuckets& buckets;

    static inline unsigned part_of(u64 key) {
        // Partition strictly by (cue_type, cue_val) = low 25 bits so ALL words in
        // a homophone group for a given cue land in the SAME partition!
        return unsigned(mix64(key & ((1ull << 25) - 1)) & (EPARTS - 1));
    }

    inline void flush_block(unsigned p) {
        auto& b = blocks[p];
        if (!b.n) return;
        buckets[p].append(b.v, b.n);
        b.n = 0;
    }

    inline void emit_evicted(const ECount& e) {
        unsigned p = part_of(e.key);
        auto& b = blocks[p];
        b.v[b.n++] = e;
        if (b.n == BLK) flush_block(p);
    }

public:
    explicit ESink(EBuckets& b) : buckets(b) {}

    inline void add(u16 cwid, Experts::Cue cue, u32 val, u32 weight) {
        u64 key = (u64(cwid) << 25) | (u64(cue) << 22) | u64(val & 0x3FFFFFu);
        size_t slot = mix64(key) & CACHE_MASK;
        auto& entry = cache[slot];
        if (entry.key == key && entry.count != 0) {
            entry.count += weight;
            if (entry.count >= 0x80000000u) {
                emit_evicted(entry);
                entry = {};
            }
        } else {
            if (entry.count) emit_evicted(entry);
            entry = {key, weight};
        }
    }

    void finish() {
        for (size_t i = 0; i < CACHE_SIZE; ++i) {
            if (cache[i].count) {
                emit_evicted(cache[i]);
                cache[i] = {};
            }
        }
        for (unsigned p = 0; p < EPARTS; ++p) flush_block(p);
    }
};

// Fast trie built directly over Model's retained vocabulary so word IDs match Model::words 1-to-1!
struct ModelTrie {
    struct Node { u32 wid = 0; float cost = 0; bool leaf = true; };
    std::vector<Node> nodes{1};
    std::array<u32, ALPHABET> first{};
    struct Slot { u64 key = 0; u32 node = 0; };
    std::vector<Slot> table;
    u64 mask = 0;

    u32 get(u32 n, u16 c) const {
        u64 k = (u64(n) << CBITS) | c;
        size_t i = mix64(k) & mask;
        while (table[i].key && table[i].key != k) i = (i + 1) & mask;
        return table[i].node;
    }

    explicit ModelTrie(const Model& m) {
        size_t sum = 0;
        for (size_t w = 4; w + 1 < m.words.size(); ++w) sum += std::max(0, int(m.words[w].len) - 1);
        table.resize(std::bit_ceil(std::max<size_t>(1024, sum + sum / 3)));
        mask = table.size() - 1;
        for (u32 w = 4; w + 1 < m.words.size(); ++w) {
            SV text = m.word(w);
            u32 parent = 0;
            for (size_t i = 0; i < text.size();) {
                u16 c = char_id(read_cp(text, i));
                if (c == UNK) { parent = 0; break; }
                u32* child;
                if (!parent) child = &first[c];
                else {
                    nodes[parent].leaf = false;
                    u64 k = (u64(parent) << CBITS) | c;
                    size_t idx = mix64(k) & mask;
                    while (table[idx].key && table[idx].key != k) idx = (idx + 1) & mask;
                    table[idx].key = k;
                    child = &table[idx].node;
                }
                if (!*child) {
                    *child = u32(nodes.size());
                    nodes.push_back({});
                }
                parent = *child;
            }
            if (parent) {
                nodes[parent].wid = w;
                // Negative lex log-prob acts as segmentation cost
                nodes[parent].cost = -m.words[w].lex + std::max(0, int(m.words[w].len) - 3) * 0.8f;
            }
        }
    }

    int segment(const u16* s, int n, u32* out_w, u8* out_pos, u8* out_len) const {
        float cost[100];
        u32 last[100];
        u8 prev[100];
        std::fill_n(cost, n + 1, 1e9f);
        cost[0] = 0;
        for (int i = 0; i < n; ++i) {
            u32 cur = first[s[i]];
            if (!cur || !nodes[cur].wid) {
                if (cost[i] + 24.f < cost[i + 1]) {
                    cost[i + 1] = cost[i] + 24.f;
                    prev[i + 1] = u8(i);
                    last[i + 1] = UNK;
                }
            }
            for (int j = i + 1; cur; ++j) {
                auto& node = nodes[cur];
                if (node.wid) {
                    float v = cost[i] + node.cost;
                    if (v < cost[j]) {
                        cost[j] = v;
                        prev[j] = u8(i);
                        last[j] = node.wid;
                    }
                }
                if (j == n || node.leaf) break;
                cur = get(cur, s[j]);
            }
        }
        int k = 0;
        for (int cur = n; cur > 0; cur = prev[cur]) {
            int p = prev[cur];
            out_w[k] = last[cur];
            out_pos[k] = u8(p + 1); // 1-indexed in c[]
            out_len[k] = u8(cur - p);
            ++k;
        }
        std::reverse(out_w, out_w + k);
        std::reverse(out_pos, out_pos + k);
        std::reverse(out_len, out_len + k);
        return k;
    }
};

struct GroupMember {
    u32 tid;
    u16 cwid;
    double pron_share; // P(code | wid)
    double prior_in_group; // P_0(tid | G_code)
};

struct HomophoneGroup {
    std::vector<GroupMember> members;
};
} // namespace

int build_experts(int argc, char** argv) {
    if (argc < 5) {
        std::cerr << "usage: experts MODEL.hlm SKIP.hla OUT.hle CORPUS.txt ...\n";
        return 2;
    }
    double t0 = now();
    Model m(argv[1], false);

    // Read top-4096 character map from skip.hla
    std::array<u16, ALPHABET> cmap{};
    {
        std::ifstream in(argv[2], std::ios::binary);
        char magic[4]{};
        in.read(magic, 4);
        require(in && !std::memcmp(magic, "HLA1", 4), "invalid skip.hla");
        in.read(reinterpret_cast<char*>(cmap.data()), sizeof(cmap));
        require(!!in, "truncated skip.hla");
    }

    // 1. Identify top homophone confusion groups across 1..3-char MSPY codes
    struct RawGroup {
        SV code;
        std::vector<u32> tids;
        double mass = 0.0;
    };
    std::unordered_map<SV, std::vector<u32>> by_code;
    by_code.reserve(m.terms.size());
    for (u32 tid = 0; tid < m.terms.size(); ++tid) {
        const auto& t = m.terms[tid];
        const auto& w = m.words[t.wid];
        if (w.len >= 1 && w.len <= 3 && w.tier < 5 && t.pron > -4.5f) {
            // Estimate effective lexical mass exp(w.lex + t.pron)
            if (w.lex + t.pron > (w.len == 1 ? -14.2f : -15.6f)) {
                by_code[m.code(t)].push_back(tid);
            }
        }
    }

    std::vector<RawGroup> candidates;
    for (auto& [code, tids] : by_code) {
        if (tids.size() < 2) continue;
        std::sort(tids.begin(), tids.end(), [&](u32 a, u32 b) {
            float sa = m.words[m.terms[a].wid].lex + m.terms[a].pron;
            float sb = m.words[m.terms[b].wid].lex + m.terms[b].pron;
            return sa > sb;
        });
        size_t cap = code.size() == 2 ? 12 : 8;
        if (tids.size() > cap) tids.resize(cap);
        // Require the runner-up to have non-trivial relative weight (at least 1.5% of leader)
        float lead = m.words[m.terms[tids[0]].wid].lex + m.terms[tids[0]].pron;
        float second = m.words[m.terms[tids[1]].wid].lex + m.terms[tids[1]].pron;
        if (second < lead - 4.2f) continue;
        double gmass = 0.0;
        for (u32 tid : tids) gmass += std::exp(double(m.words[m.terms[tid].wid].lex + m.terms[tid].pron));
        candidates.push_back({code, std::move(tids), gmass});
    }
    std::sort(candidates.begin(), candidates.end(), [](const RawGroup& a, const RawGroup& b) {
        return a.mass > b.mass;
    });

    // Assign compact 1..MAX_ACTIVE_WORDS-1 IDs to distinct contested words
    std::vector<u16> wid_to_cwid(m.words.size(), 0);
    std::vector<u32> cwid_to_wid{0};
    std::vector<u8> active_terms(m.terms.size(), 0);
    std::vector<HomophoneGroup> groups;

    // Precompute pronunciation mass sum per wid
    std::vector<double> wid_pron_sum(m.words.size(), 0.0);
    for (const auto& t : m.terms) wid_pron_sum[t.wid] += std::exp(double(t.pron));

    for (auto& rg : candidates) {
        bool fits = true;
        size_t needed = 0;
        for (u32 tid : rg.tids) {
            u32 wid = m.terms[tid].wid;
            if (!wid_to_cwid[wid]) ++needed;
        }
        if (cwid_to_wid.size() + needed > MAX_ACTIVE_WORDS) {
            fits = false;
        }
        if (!fits) continue;
        HomophoneGroup hg;
        for (u32 tid : rg.tids) {
            u32 wid = m.terms[tid].wid;
            if (!wid_to_cwid[wid]) {
                wid_to_cwid[wid] = u16(cwid_to_wid.size());
                cwid_to_wid.push_back(wid);
            }
            active_terms[tid] = 1;
            double pshare = std::exp(double(m.terms[tid].pron)) / std::max(1e-9, wid_pron_sum[wid]);
            hg.members.push_back({tid, wid_to_cwid[wid], pshare, 0.0});
        }
        groups.push_back(std::move(hg));
    }
    std::cerr << "[Experts] Selected " << groups.size() << " homophone confusion groups covering "
              << (cwid_to_wid.size() - 1) << " contested words (" << now() - t0 << " s)\n";

    // 2. Scan corpus in parallel to count bidirectional local & topic cues
    ModelTrie trie(m);
    auto buckets = std::make_unique<EBuckets>();
    std::vector<u64> word_totals(cwid_to_wid.size(), 0);
    std::mutex mu;
    std::atomic<bool> fail{false};
    std::string err;

    #pragma omp parallel
    {
        ESink sink(*buckets);
        std::vector<u64> local_totals(cwid_to_wid.size(), 0);
        #pragma omp for schedule(dynamic, 1)
        for (int fi = 4; fi < argc; ++fi) {
            if (fail) continue;
            try {
                u32 weight = fs::path(argv[fi]).filename().string().starts_with("lccc") ? 4u : 1u;
                std::ifstream f(argv[fi]);
                require(!!f, "cannot open " + std::string(argv[fi]));
                std::vector<char> iobuf(1 << 20);
                f.rdbuf()->pubsetbuf(iobuf.data(), iobuf.size());
                std::string line;
                u16 c[104] = {};
                u32 w[104] = {};
                u8 wpos[104] = {}, wlen[104] = {};
                u16 topic_seen[24] = {};
                while (std::getline(f, line)) {
                    int n = 0;
                    for (size_t i = 0; i < line.size() && n < 97;) {
                        u32 cp = read_cp(line, i);
                        if (hanzi(cp)) c[++n] = char_id(cp);
                        else if (cp != '\r') { n = 0; break; }
                    }
                    if (n < 2 || n > 96) continue;
                    c[0] = BOS;
                    c[n + 1] = EOS;
                    c[n + 2] = 0;
                    int mw = trie.segment(c + 1, n, w + 1, wpos + 1, wlen + 1);
                    w[0] = BOS;
                    w[mw + 1] = EOS;

                    for (int k = 1; k <= mw; ++k) {
                        u16 cw = wid_to_cwid[w[k]];
                        if (!cw) continue;
                        local_totals[cw] += weight;
                        int a = wpos[k];           // 1..n
                        int b = a + wlen[k];       // 2..n+1 (c[b] is right char or EOS)
                        sink.add(cw, Experts::R1_CHAR, c[b], weight);
                        if (b <= n) {
                            sink.add(cw, Experts::R2_CHAR, c[b + 1], weight);
                            sink.add(cw, Experts::R12_CHAR, Experts::pack_pair(c[b], c[b + 1]), weight);
                        }
                        sink.add(cw, Experts::L1_CHAR, c[a - 1], weight);
                        sink.add(cw, Experts::R1_WORD, w[k + 1], weight);
                        sink.add(cw, Experts::L1_WORD, w[k - 1], weight);

                        int nt = 0;
                        auto push_topic = [&](int pos) {
                            u16 tc = cmap[c[pos]];
                            if (!tc) return;
                            for (int z = 0; z < nt; ++z) if (topic_seen[z] == tc) return;
                            if (nt < 24) {
                                topic_seen[nt++] = tc;
                                sink.add(cw, Experts::TOPIC_CHAR, tc, weight);
                            }
                        };
                        for (int p = std::max(1, a - 10); p <= a - 2; ++p) push_topic(p);
                        for (int p = b + 2; p <= std::min(n, b + 9); ++p) push_topic(p);
                    }
                }
                std::lock_guard<std::mutex> lock(mu);
                std::cerr << "[Experts] scanned " << argv[fi] << " (" << now() - t0 << " s)\n";
            } catch (const std::exception& e) {
                std::lock_guard<std::mutex> lock(mu);
                fail = true;
                err = e.what();
            }
        }
        if (!fail) sink.finish();
        std::lock_guard<std::mutex> lock(mu);
        for (size_t i = 0; i < word_totals.size(); ++i) word_totals[i] += local_totals[i];
    }
    require(!fail, err);

    // Finalize group priors P_0(tid | G) from observed corpus totals
    std::vector<std::vector<u32>> cwid_to_groups(cwid_to_wid.size());
    for (u32 gi = 0; gi < groups.size(); ++gi) {
        auto& g = groups[gi];
        double sum = 0.0;
        for (auto& mem : g.members) {
            double eff = mem.pron_share * double(word_totals[mem.cwid]) + 15.0;
            mem.prior_in_group = eff;
            sum += eff;
            cwid_to_groups[mem.cwid].push_back(gi);
        }
        for (auto& mem : g.members) mem.prior_in_group /= sum;
    }

    // 3. Process each cue partition in parallel and emit significant log-odds entries
    struct Emit { u64 h; u64 packed; };
    std::array<std::vector<Emit>, EPARTS> emitted;
    #pragma omp parallel for schedule(dynamic, 1)
    for (int p = 0; p < EPARTS; ++p) {
        auto& vec = (*buckets)[p].vec;
        sort_and_coalesce(vec);
        // Re-sort by low 25 bits (cue_type, cue_val) so all contested words for one cue are contiguous!
        constexpr u64 CUE_MASK = (1ull << 25) - 1;
        std::sort(vec.begin(), vec.end(), [](const ECount& a, const ECount& b) {
            u64 ca = a.key & CUE_MASK, cb = b.key & CUE_MASK;
            return ca != cb ? ca < cb : (a.key >> 25) < (b.key >> 25);
        });

        std::vector<u32> touched_groups;
        std::vector<u8> group_seen(groups.size(), 0);
        std::vector<u32> cwid_cnt(cwid_to_wid.size(), 0);
        std::vector<u16> touched_cwids;

        for (size_t i = 0; i < vec.size();) {
            u64 cue_id = vec[i].key & CUE_MASK;
            auto cue_type = Experts::Cue((cue_id >> 22) & 7u);
            u32 cue_val = u32(cue_id & 0x3FFFFFu);

            for (; i < vec.size() && (vec[i].key & CUE_MASK) == cue_id; ++i) {
                u16 cw = u16(vec[i].key >> 25);
                cwid_cnt[cw] = vec[i].count;
                touched_cwids.push_back(cw);
                for (u32 gi : cwid_to_groups[cw]) {
                    if (!group_seen[gi]) {
                        group_seen[gi] = 1;
                        touched_groups.push_back(gi);
                    }
                }
            }

            double tau = (cue_type == Experts::TOPIC_CHAR) ? 32.0 :
                         (cue_type == Experts::R12_CHAR) ? 14.0 : 20.0;
            u32 min_group_cnt = (cue_type == Experts::TOPIC_CHAR) ? 12u : 6u;
            float min_delta = (cue_type == Experts::TOPIC_CHAR) ? 0.16f : 0.13f;

            for (u32 gi : touched_groups) {
                group_seen[gi] = 0;
                const auto& g = groups[gi];
                double ng = 0.0;
                for (const auto& mem : g.members) {
                    ng += mem.pron_share * double(cwid_cnt[mem.cwid]);
                }
                if (ng < min_group_cnt) continue;
                for (const auto& mem : g.members) {
                    double p0 = mem.prior_in_group;
                    double obs = mem.pron_share * double(cwid_cnt[mem.cwid]);
                    double post = (obs + tau * p0) / (ng + tau);
                    float delta = float(std::log(std::max(1e-9, post)) - std::log(std::max(1e-9, p0)));
                    if (std::abs(delta) >= min_delta) {
                        u64 h = Experts::make_hash(mem.tid, cue_type, cue_val);
                        u64 slot = Experts::pack_slot(Experts::fp_of(h), delta);
                        emitted[p].push_back({h, slot});
                    }
                }
            }
            touched_groups.clear();
            for (u16 cw : touched_cwids) cwid_cnt[cw] = 0;
            touched_cwids.clear();
        }
        std::vector<ECount>().swap(vec);
    }

    size_t total_entries = 0;
    for (const auto& e : emitted) total_entries += e.size();
    u64 table_slots = std::bit_ceil(std::max<u64>(1024, total_entries * 2)); // <= 50% load factor -> 1.3 avg probes!
    std::vector<u64> table(table_slots, 0);
    u64 mask = table_slots - 1;
    size_t collisions = 0;
    for (const auto& part : emitted) {
        for (const auto& item : part) {
            u64 fp = item.packed >> 14;
            size_t idx = size_t(item.h) & mask;
            while (table[idx] && (table[idx] >> 14) != fp) {
                idx = (idx + 1) & mask;
                ++collisions;
            }
            table[idx] = item.packed;
        }
    }

    // 4. Write HLE1 binary archive
    Experts::Header hdr{};
    hdr.nterms = u32(m.terms.size());
    hdr.table_slots = table_slots;
    hdr.active_off = sizeof(hdr);
    u64 after_active = hdr.active_off + active_terms.size();
    hdr.table_off = (after_active + 7ull) & ~7ull;

    std::string out_path = argv[3];
    std::ofstream out(out_path + ".tmp", std::ios::binary);
    require(!!out, "cannot create " + out_path);
    out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
    writev(out, active_terms);
    while (u64(out.tellp()) < hdr.table_off) out.put(0);
    writev(out, table);
    out.close();
    require(!!out, "failed writing experts");

    Experts verify;
    verify.load(out_path + ".tmp", m.terms.size());
    verify.close_map();
    fs::rename(out_path + ".tmp", out_path);

    std::cerr << "[Experts] Wrote " << out_path << " entries=" << total_entries
              << " slots=" << table_slots << " (" << (fs::file_size(out_path) / 1048576.0)
              << " MiB, probes_extra=" << collisions << ") in " << (now() - t0) << " s\n";
    return 0;
}
} // namespace hl

int main(int argc, char** argv) {
    try { return hl::build_experts(argc, argv); }
    catch (const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
}
