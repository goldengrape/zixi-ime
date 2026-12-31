#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace hl {
using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using SV = std::string_view;
constexpr int MAX_WORD = 12, MAX_HAN = 64, KEY_COUNT = 27;
constexpr u16 BOS = 1, EOS = 2, UNK = 3;
constexpr int ALPHABET = 0xA000 - 0x3400 + 5;
constexpr int CBITS = 15, WBITS = 21;
constexpr int NKEY = KEY_COUNT*KEY_COUNT;
static_assert(ALPHABET < (1 << CBITS));
static_assert(std::endian::native == std::endian::little);

inline u16 char_id(u32 cp) {
    return cp >= 0x3400 && cp < 0xa000 ? u16(cp - 0x3400 + 5) : cp == 0x3007 ? 4 : UNK;
}
inline bool hanzi(u32 cp) {
    return char_id(cp) != UNK || (cp>=0x20000 && cp<=0x323af);
}
inline u32 read_cp(SV s, size_t& i) {
    if (i>=s.size()) return 0xfffd;
    u32 b = (unsigned char)s[i++];
    if (b < 128) return b;
    if (b < 0xc2 || b > 0xf4) return 0xfffd;
    int n = b < 0xe0 ? 1 : b < 0xf0 ? 2 : 3;
    if (i+n > s.size()) return 0xfffd;
    u32 cp = b & (0x7f >> (n+1));
    for (int j=0; j<n; ++j) {
        u32 c = (unsigned char)s[i];
        if ((c & 0xc0) != 0x80) return 0xfffd;
        cp = (cp<<6) | (c & 0x3f);
        ++i;
    }
    if ((n==2 && cp<2048) || (n==3 && cp<65536) || (cp>=0xd800 && cp<=0xdfff) || cp>0x10ffff)
        return 0xfffd;
    return cp;
}
inline int han_count(SV s) {
    int n=0;
    for(size_t i=0;i<s.size();++n) if(!hanzi(read_cp(s,i))) return -1;
    return n;
}
inline int key_index(char c) { return c==';' ? 26 : (c>='a' && c<='z' ? c-'a' : -1); }
inline int pair_index(char a, char b) {
    int i=key_index(a), j=key_index(b);
    return (i<0 || j<0) ? -1 : i*KEY_COUNT+j;
}
inline u64 mix64(u64 x) {
    x ^= x>>30; x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x>>27; x *= 0x94d049bb133111ebULL;
    return x ^ (x>>31);
}
inline double now() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}
inline void require(bool ok, const std::string& reason) {
    if (!ok) throw std::runtime_error(reason);
}
template<class T> inline void writev(std::ostream& f, const std::vector<T>& v) {
    static_assert(std::is_trivially_copyable_v<T>);
    if(!v.empty()) f.write(reinterpret_cast<const char*>(v.data()),v.size()*sizeof(T));
    if(!f) throw std::runtime_error("cannot write output");
}
} // namespace hl
