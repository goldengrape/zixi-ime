#pragma once
#include "common.hpp"
#include "filemap.hpp"
#include <span>

namespace hl {
// HLE1: Read-only mmap bidirectional homophone confusion experts.
// Each slot packs a non-zero 50-bit fingerprint in bits 63..14 and a signed
// 14-bit fixed-point log-odds shift (step 1/256 nat, range +-31.99) in bits 13..0.
struct Experts {
    enum Cue : u32 {
        R1_CHAR = 1,
        R2_CHAR = 2,
        R12_CHAR = 3,
        L1_CHAR = 4,
        R1_WORD = 5,
        L1_WORD = 6,
        TOPIC_CHAR = 7
    };
    struct Header {
        char magic[8] = {'H', 'L', 'E', '1', '\r', '\n', 26, 0};
        u32 nterms = 0, reserved = 0;
        u64 table_slots = 0; // power of 2
        u64 active_off = 0, table_off = 0;
    };

    const char* ptr = nullptr;
    size_t length = 0;
    std::span<const u8> active;
    std::span<const u64> table;
    u64 mask = 0;

    Experts() = default;
    Experts(const Experts&) = delete;
    Experts& operator=(const Experts&) = delete;
    ~Experts() { close_map(); }

    void close_map() {
        if (ptr) {
            unmap_file(ptr, length);
            ptr = nullptr;
            length = 0;
            active = {};
            table = {};
            mask = 0;
        }
    }

    bool empty() const { return table.empty(); }

    static inline u64 make_hash(u32 tid, Cue cue, u32 val) {
        u64 raw = (u64(tid) << 25) | (u64(cue) << 22) | u64(val & 0x3FFFFFu);
        return mix64(raw ^ 0x71e2d3c4b5a69785ULL);
    }

    static inline u64 fp_of(u64 h) {
        u64 fp = h >> 14;
        return fp ? fp : 1ULL;
    }

    static inline u32 pack_pair(u16 c1, u16 c2) {
        return u32(((u64(c1) * 1315423911ULL) ^ (u64(c2) * 2654435761ULL)) & 0x3FFFFFULL);
    }

    static inline u64 pack_slot(u64 fp, float delta) {
        long q = std::clamp(std::lround(delta * 256.0f), -8191L, 8191L);
        u32 sq = u32(int32_t(q)) & 0x3FFFu;
        return (fp << 14) | u64(sq);
    }

    static inline float unpack_delta(u64 slot) {
        int32_t q = int32_t(slot & 0x3FFFu);
        if (q & 0x2000) q |= ~0x3FFF;
        return float(q) * (1.0f / 256.0f);
    }

    inline float lookup(u32 tid, Cue cue, u32 val) const {
        u64 h = make_hash(tid, cue, val);
        u64 fp = fp_of(h);
        size_t idx = size_t(h) & mask;
        for (;;) {
            u64 slot = table[idx];
            if (!slot) return 0.0f;
            if ((slot >> 14) == fp) return unpack_delta(slot);
            idx = (idx + 1) & mask;
        }
    }

    void load(const std::string& filename, size_t expected_terms) {
        close_map();
        ptr = map_file(filename, sizeof(Header), length);
        try {
            Header h{}, expected{};
            std::memcpy(&h, ptr, sizeof(h));
            require(!std::memcmp(h.magic, expected.magic, 8) && h.nterms == expected_terms
                    && h.table_slots >= 1024 && std::has_single_bit(h.table_slots)
                    && h.active_off >= sizeof(Header) && h.active_off + h.nterms <= h.table_off
                    && h.table_off % 8 == 0 && h.table_off + h.table_slots * sizeof(u64) == length,
                    "corrupt or mismatched HLE1 experts file");
            active = {reinterpret_cast<const u8*>(ptr + h.active_off), h.nterms};
            table = {reinterpret_cast<const u64*>(ptr + h.table_off), size_t(h.table_slots)};
            mask = h.table_slots - 1;
        } catch (...) {
            close_map();
            throw;
        }
    }
};
} // namespace hl
