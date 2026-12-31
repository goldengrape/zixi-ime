#pragma once
#include "model.hpp"
#include "classes.hpp"
#include "experts.hpp"
#include <unordered_map>
#include <functional>

namespace hl {
enum Feature {
    C1, C2, C3, C4, W1, W2, W3, DICT, PRON, NW, SINGLE, LONGWORD, COV,
    POS, HIT2, HIT3, HIT4, WHIT2, WHIT3, CB2, CB4, FIRST_C, FIRST_W,
    END_C, END_W, MIN_C, MIN_W, FULL, OOV, LATTICE, C4_BAD, W3_BAD, SKIP2, SKIP3, F_NEAR, STRONG, REP, SKIP_BAD,
    CC2, CC3, CC_L, CC_R, CC_MISS, C_STYLE, C_CONS,
    WC2, WC3, WC_L, WC_R, WC_MISS, W_STYLE, W_CONS,
    CB3, WORST2_C, EXP_R, EXP_L, EXP_TOPIC, EXP_MIN, NF
};
using Features = std::array<float, NF>;
struct Ranker {
    Features linear{};
    std::vector<std::array<float, NF>> cross;
    float operator()(const Features& f, int n) const;
    void load(const std::string& path);
    static Ranker prior();
};
struct Candidate {
    std::string text;
    float score = 0;
    int used = 0; // original keys consumed
    int kind = 0; // 0 exact, 1 incomplete, 2 corrected, 3 initials/mixed, 4 prefix, 5 personalized
    int worst_syl1 = -1, worst_syl2 = -1;
    Features feats{};
};
using List = std::vector<Candidate>;
struct Settings {
    int beam = 18, single = 24, final = 40;
    bool abbreviate = true, repair = true, fuzzy = false;
};
struct State {
    float cost = 0;
    float rank = 0;
    u32 term = NIL;
    u16 from = 0;
    u64 hash = 0;
    Hist ch, wd;
};
struct Arc {
    u32 tid = 0, wid = 0;
    int n = 0;
    float prior = 0;
    std::array<u16, MAX_WORD> cp{};
    u64 factor = 1, hash = 0;
};
struct Frame {
    std::vector<State> best;
};
class Engine {
    const Model& m;
    Settings settings;
    std::array<std::array<char, 2>, NKEY> aliases{};
    std::array<bool, NKEY> valid{}, common_pair{};
    std::array<std::vector<u32>, KEY_COUNT> initials;
    std::vector<u32> reverse;
    std::array<u16, ALPHABET> cmap{};
    std::vector<int8_t> skip;
    std::vector<u16> prefix_cp;
    std::vector<u16> prefix_raw_cp;
    Classes categories, word_categories;
    Experts experts;
    u32 prev_char = 0, prev_word = 0;
    void history_features(Features& features, SV text) const;
    void expert_features(Features& features, const u32* tids, int count) const;
    std::string previous, context;
    std::array<Frame, MAX_HAN + 1> frames;
    std::array<u32, MAX_HAN + 1> right_wid{};
    std::array<u16, MAX_HAN + 1> right_cp{};
    int decode_target = 0;
    std::vector<State> temp;
    std::vector<u32> entries;
    int complete = -1;
    u32 de = 0, di = 0, dei = 0;
    Ranker long_rank = Ranker::prior(), short_rank = Ranker::prior();
    bool fitted_short = false;
    std::unordered_map<std::string, float> learned;
    bool canonical(std::string& input) const;
    u32 word_id(SV text);
    void set_context(SV text);
    void lookup(SV key, std::vector<u32>& ids, int cap) const;
    void advance(SV key, int pos, bool partial);
    Arc arc(u32 term) const;
    float grammar(u32 before, u32 prev, u32 w) const;
    float score_features(const Features& f, int n, bool partial, bool has_left, float personal) const;
    Candidate reconstruct(int n, int i, bool partial);
    List decode(SV code, SV left, int top);
    List decode_mixed(SV input, SV left, int top, bool allow_single_init);
    List abbreviations(SV code, int top) const;
    List lexical_repairs(SV input, int top) const;
    List correct(SV code, SV left, int top, bool soft, const Candidate* baseline = nullptr);
public:
    explicit Engine(const Model& model, Settings settings = {});
    void classes(const std::string& path);
    void associations(const std::string& path);
    void homophones(const std::string& path);
    void weights(const std::string& path, bool short_model = false);
    void reset();
    bool normalize(std::string& input) const { return input.size() % 2 == 0 && canonical(input); }
    // One instance per composition context. The mmap and ranker are immutable during queries.
    List query(SV keys, SV left = {}, int top = 9, bool prefixes = false);
    std::string completion(SV keys, SV first) const;
    bool boost(SV raw, SV word, float amount);
};
} // namespace hl
