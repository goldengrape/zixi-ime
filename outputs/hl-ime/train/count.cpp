// Exact 4-char and 3-word counts via bounded-memory L3-cached in-RAM radix reduction.
// Zero temporary disk files, zero hash-collision loss, bit-exact N-gram counts.
#include "trie.hpp"
#include <omp.h>
#include <atomic>
#include <memory>
#include <mutex>

namespace hl {
constexpr int PARTS = 128;

void radix_counts(std::vector<Count>& v) {
    if (v.size() < 65536) {
        std::sort(v.begin(), v.end(), [](const Count& a, const Count& b) { return a.key < b.key; });
        return;
    }
    std::vector<Count> tmp(v.size());
    constexpr unsigned bits = 11;
    std::vector<size_t> h(1 << bits);
    for (unsigned shift = 0; shift < 64; shift += bits) {
        std::fill(h.begin(), h.end(), 0);
        for (const auto& x : v) ++h[(x.key >> shift) & (h.size() - 1)];
        size_t start = 0;
        bool trivial = false;
        for (size_t& t : h) {
            if (t == v.size()) trivial = true;
            auto before = t;
            t = start;
            start += before;
        }
        if (trivial) continue;
        for (const auto& x : v) tmp[h[(x.key >> shift) & (h.size() - 1)]++] = x;
        tmp.swap(v);
    }
}

void coalesce_counts(std::vector<Count>& v) {
    if (v.empty()) return;
    radix_counts(v);
    size_t out = 0;
    for (size_t i = 0; i < v.size();) {
        Count cur = v[i++];
        while (i < v.size() && v[i].key == cur.key) {
            cur.total += v[i].total;
            cur.chat += v[i].chat;
            ++i;
        }
        v[out++] = cur;
    }
    v.resize(out);
}

struct Partition {
    std::mutex mu;
    std::vector<Count> data;
    size_t next_compact = 1u << 21; // 2M entries = 32 MiB initial threshold per partition

    void append(const Count* items, size_t n) {
        if (!n) return;
        std::lock_guard<std::mutex> lock(mu);
        data.insert(data.end(), items, items + n);
        if (data.size() >= next_compact) {
            coalesce_counts(data);
            next_compact = std::max<size_t>(1u << 21, data.size() + (data.size() >> 1) + (1u << 20));
        }
    }
};

using Partitions = std::array<Partition, 2 * PARTS>;

// Thread-local direct-mapped Zipf aggregator + per-partition staging blocks.
class Sink {
    static constexpr size_t CACHE_BITS = 19; // 524,288 slots * 16B = 8 MiB per stream
    static constexpr size_t CACHE_SIZE = 1ull << CACHE_BITS;
    static constexpr size_t CACHE_MASK = CACHE_SIZE - 1;
    static constexpr size_t BLOCK_CAP = 512;

    struct Block {
        unsigned n = 0;
        Count v[BLOCK_CAP];
    };
    std::unique_ptr<Count[]> char_cache{new Count[CACHE_SIZE]()};
    std::unique_ptr<Count[]> word_cache{new Count[CACHE_SIZE]()};
    std::unique_ptr<Block[]> blocks{new Block[2 * PARTS]};
    Partitions& parts;

    inline void flush_block(unsigned part) {
        auto& b = blocks[part];
        if (!b.n) return;
        parts[part].append(b.v, b.n);
        b.n = 0;
    }

    inline void emit_evicted(unsigned part, const Count& c) {
        auto& b = blocks[part];
        b.v[b.n++] = c;
        if (b.n == BLOCK_CAP) flush_block(part);
    }

    template<int N, int bits>
    static inline unsigned part_of(u64 key) {
        u64 prefix = key >> ((N - 2) * bits);
        return unsigned(mix64(prefix) & (PARTS - 1)) + (N == 3 ? PARTS : 0);
    }

public:
    explicit Sink(Partitions& p) : parts(p) {}

    void finish() {
        for (size_t i = 0; i < CACHE_SIZE; ++i) {
            if (char_cache[i].total) {
                emit_evicted(part_of<4, CBITS>(char_cache[i].key), char_cache[i]);
                char_cache[i] = {};
            }
            if (word_cache[i].total) {
                emit_evicted(part_of<3, WBITS>(word_cache[i].key), word_cache[i]);
                word_cache[i] = {};
            }
        }
        for (unsigned p = 0; p < 2 * PARTS; ++p) flush_block(p);
    }

    template<int N, int bits, typename Item>
    inline void push(Item* x, int n, bool chat, Totals* totals) {
        static_assert(N * bits <= 63);
        x[0] = BOS;
        x[n + 1] = EOS;
        for (int i = 2; i < N; ++i) x[n + i] = 0;
        ++totals[EOS].total;
        totals[EOS].chat += chat;
        Count* cache = (N == 4) ? char_cache.get() : word_cache.get();
        u64 key = 0;
        for (int i = 0; i < N - 1; ++i) key = (key << bits) | x[i];
        for (int j = 0; j <= n; ++j) {
            Totals& t = totals[x[j]];
            ++t.total;
            t.chat += chat;
            key = ((key << bits) | x[j + N - 1]) & ((1ULL << (bits * N)) - 1);
            size_t slot = mix64(key) & CACHE_MASK;
            Count& entry = cache[slot];
            if (entry.key == key && entry.total != 0) {
                ++entry.total;
                entry.chat += u32(chat);
                if (entry.total >= 0x80000000u) {
                    emit_evicted(part_of<N, bits>(entry.key), entry);
                    entry = {};
                }
            } else {
                if (entry.total) emit_evicted(part_of<N, bits>(entry.key), entry);
                entry = {key, 1u, u32(chat)};
            }
        }
    }
};

struct Stats {
    std::vector<Totals> chr, word;
    u64 clauses = 0, chars = 0, words = 0;
    explicit Stats(size_t n) : chr(ALPHABET), word(n) {}
    void process(const Trie& trie, const std::string& filename, Sink& sink) {
        bool chat = fs::path(filename).filename().string().starts_with("lccc");
        std::ifstream f(filename);
        require(!!f, "cannot open " + filename);
        static constexpr size_t IO_BUF = 1 << 20;
        std::vector<char> iobuf(IO_BUF);
        f.rdbuf()->pubsetbuf(iobuf.data(), iobuf.size());
        std::string line;
        u16 c[102] = {};
        u32 w[102] = {};
        while (std::getline(f, line)) {
            int n = 0;
            for (size_t i = 0; i < line.size() && n < 97;) {
                u32 cp = read_cp(line, i);
                if (hanzi(cp)) c[++n] = char_id(cp);
                else if (cp != '\r') { n = 0; break; }
            }
            if (n == 0 || n > 96) continue;
            int m = trie.segment(c + 1, n, w + 1, word.data(), chat);
            sink.push<4, CBITS>(c, n, chat, chr.data());
            sink.push<3, WBITS>(w, m, chat, word.data());
            chars += n;
            words += m;
            ++clauses;
        }
        require(f.eof(), "read error: " + filename);
    }
    void add(const Stats& s) {
        for (size_t i = 0; i < chr.size(); ++i) chr[i].add(s.chr[i]);
        for (size_t i = 0; i < word.size(); ++i) word[i].add(s.word[i]);
        chars += s.chars;
        words += s.words;
        clauses += s.clauses;
    }
};

struct Output {
    std::array<std::ofstream, 5> streams;
    std::array<size_t, 5> sizes{};
    std::mutex mu;
    explicit Output(const fs::path& base) {
        int i = 0;
        for (auto file : {"c2", "c3", "c4", "w2", "w3"}) {
            streams[i].open(base / (std::string(file) + ".dat"), std::ios::binary);
            require(!!streams[i++], "cannot create count table");
        }
    }
    void save(int index, std::vector<Count>& buf) {
        if (buf.empty()) return;
        std::lock_guard<std::mutex> lock(mu);
        writev(streams[index], buf);
        sizes[index] += buf.size();
        buf.clear();
    }
    void close() {
        for (auto& s : streams) {
            s.close();
            require(!!s, "closing count table");
        }
    }
};

template<int N, int bits>
void reduce(std::vector<Count>& v, Output& outputs, bool tiny) {
    coalesce_counts(v);
    std::array<std::vector<Count>, N + 1> buffers;
    for (int j = 2; j <= N; ++j) buffers[j].reserve(262144);
    std::array<Count, N + 1> cur{};
    auto flush = [&](int order) {
        int index = (N == 4 ? 0 : 3) + order - 2;
        auto& c = cur[order];
        constexpr int minimum[] = {1, 2, 4, 2, 4};
        if ((c.key & ((1u << bits) - 1)) && c.total >= (tiny ? 1u : u32(minimum[index]))) {
            auto& buf = buffers[order];
            buf.push_back(c);
            if (buf.size() >= 262144) outputs.save(index, buf);
        }
    };
    for (const auto& item : v) {
        u64 key = item.key;
        for (int ord = N; ord >= 2; --ord) {
            auto& c = cur[ord];
            u64 sub = key >> ((N - ord) * bits);
            if (sub != c.key) {
                flush(ord);
                c = {sub, 0, 0};
            }
            c.total += item.total;
            c.chat += item.chat;
        }
    }
    for (int j = 2; j <= N; ++j) {
        flush(j);
        outputs.save((N == 4 ? 0 : 3) + j - 2, buffers[j]);
    }
    std::vector<Count>().swap(v);
}

int run(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << "usage: count LEX.tsv WORKDIR CORPUS.txt [CORPUS.txt ...]\n";
        return 2;
    }
    double start = now();
    fs::path path = argv[2];
    fs::create_directories(path);
    Lex lex(argv[1], false);
    Trie trie(lex);
    Stats totals(lex.words.size());
    auto parts = std::make_unique<Partitions>();
    std::mutex lock;
    std::atomic<bool> fail{false};
    std::string error;

    #pragma omp parallel
    {
        Sink sink(*parts);
        Stats local_totals(lex.words.size());
        #pragma omp for schedule(dynamic, 1)
        for (int i = 3; i < argc; ++i) {
            try {
                if (fail) continue;
                Stats cur(lex.words.size());
                cur.process(trie, argv[i], sink);
                local_totals.add(cur);
                std::lock_guard<std::mutex> guard(lock);
                std::cerr << argv[i] << " chars=" << cur.chars << " words=" << cur.words
                          << " (" << now() - start << " s)\n";
            } catch (const std::exception& e) {
                std::lock_guard<std::mutex> guard(lock);
                fail = true;
                error = e.what();
            }
        }
        try {
            if (!fail) sink.finish();
        } catch (const std::exception& e) {
            std::lock_guard<std::mutex> guard(lock);
            fail = true;
            error = e.what();
        }
        std::lock_guard<std::mutex> guard(lock);
        totals.add(local_totals);
    }

    require(!fail, error);
    require(totals.chars, "no Han characters found");
    output(path / "c1.dat", totals.chr);
    output(path / "w1.dat", totals.word);
    std::cerr << "total clauses=" << totals.clauses << " chars=" << totals.chars
              << " words=" << totals.words << " (" << now() - start << " s)\n";

    Output counts(path);
    #pragma omp parallel for schedule(dynamic, 1)
    for (int i = 0; i < 2 * PARTS; ++i) {
        try {
            if (fail) continue;
            if (i < PARTS) reduce<4, CBITS>((*parts)[i].data, counts, totals.chars < 50000000);
            else reduce<3, WBITS>((*parts)[i].data, counts, totals.chars < 50000000);
            if ((i + 1) % 32 == 0) {
                std::lock_guard<std::mutex> guard(lock);
                std::cerr << "Partition " << i + 1 << " / " << 2 * PARTS << " (" << now() - start << " s)\n";
            }
        } catch (const std::exception& e) {
            std::lock_guard<std::mutex> guard(lock);
            fail = true;
            error = e.what();
        }
    }
    require(!fail, error);
    counts.close();
    std::cerr << "c2 c3 c4 w2 w3:";
    for (auto n : counts.sizes) std::cerr << " " << n;
    std::cerr << " (" << now() - start << " s)\n";
    return 0;
}
} // namespace hl

int main(int argc, char** argv) {
    try { return hl::run(argc, argv); }
    catch (const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
}
