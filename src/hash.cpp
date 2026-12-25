#include "hash.hpp"

#include <immintrin.h>

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <functional>
#include <span>
#include <vector>

#include "copying.hpp"

namespace boot {
namespace {

using Bytes = std::span<const std::uint8_t>;

std::vector<std::uint8_t> to_bytes(std::string_view text) {
    return {text.begin(), text.end()};
}

template <std::unsigned_integral Word>
Word read_big(Bytes bytes, std::size_t offset) {
    Word word = 0;
    for (std::size_t i = 0; i < sizeof(Word); ++i) {
        word = static_cast<Word>((word << 8U) | bytes[offset + i]);
    }
    return word;
}

template <std::unsigned_integral Word>
void write_big(std::span<std::uint8_t> bytes, std::size_t offset, Word word) {
    for (std::size_t i = 0; i < sizeof(Word); ++i) {
        bytes[offset + i] = static_cast<std::uint8_t>(word >> (8U * (sizeof(Word) - 1 - i)));
    }
}

struct Sha1 {
    using Word = std::uint32_t;
    using State = std::array<Word, 5>;
    static constexpr std::size_t block = 64;
    static constexpr std::size_t length = 20;
    static constexpr State begin = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0};

    static void compress(State& state, const std::array<Word, 16>& data) {
        std::array<Word, 80> w{};
        copy_into(w, data);
        for (std::size_t i = 16; i < w.size(); ++i) {
            w[i] = std::rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        }
        auto [a, b, c, d, e] = state;
        for (std::size_t i = 0; i < w.size(); ++i) {
            const std::size_t part = i / 20;
            constexpr std::array<Word, 4> constants = {0x5a827999, 0x6ed9eba1, 0x8f1bbcdc, 0xca62c1d6};
            const Word chosen = part == 0 ? (b & c) | (~b & d) : (b & c) | (b & d) | (c & d);
            const Word mixed = part % 2 == 1 ? b ^ c ^ d : chosen;
            const Word next = std::rotl(a, 5) + mixed + e + constants[part] + w[i];
            e = d;
            d = c;
            c = std::rotl(b, 30);
            b = a;
            a = next;
        }
        const State added = {a, b, c, d, e};
        std::ranges::transform(state, added, state.begin(), std::plus{});
    }
};

// SHA-256 and SHA-512 differ in the size of the words, the constants and how far they are turned.
template <typename Numbers>
struct Sha2 {
    using Word = Numbers::Word;
    using State = std::array<Word, 8>;
    static constexpr std::size_t block = 16 * sizeof(Word);
    static constexpr std::size_t length = 8 * sizeof(Word);
    static constexpr State begin = Numbers::begin;

    static void compress(State& state, const std::array<Word, 16>& data) {
        constexpr auto& turns = Numbers::turns;
        std::array<Word, Numbers::constants.size()> w{};
        copy_into(w, data);
        for (std::size_t i = 16; i < w.size(); ++i) {
            const Word x = w[i - 15];
            const Word y = w[i - 2];
            const Word s0 = std::rotr(x, turns[0]) ^ std::rotr(x, turns[1]) ^ (x >> Numbers::shift0);
            const Word s1 = std::rotr(y, turns[2]) ^ std::rotr(y, turns[3]) ^ (y >> Numbers::shift1);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        auto [a, b, c, d, e, f, g, h] = state;
        for (std::size_t i = 0; i < w.size(); ++i) {
            const Word s1 = std::rotr(e, turns[4]) ^ std::rotr(e, turns[5]) ^ std::rotr(e, turns[6]);
            const Word s0 = std::rotr(a, turns[7]) ^ std::rotr(a, turns[8]) ^ std::rotr(a, turns[9]);
            const Word first = h + s1 + ((e & f) ^ (~e & g)) + Numbers::constants[i] + w[i];
            const Word second = s0 + ((a & b) ^ (a & c) ^ (b & c));
            h = g;
            g = f;
            f = e;
            e = d + first;
            d = c;
            c = b;
            b = a;
            a = first + second;
        }
        const State added = {a, b, c, d, e, f, g, h};
        std::ranges::transform(state, added, state.begin(), std::plus{});
    }
};

struct Numbers512 {
    using Word = std::uint64_t;
    static constexpr std::array<int, 10> turns = {1, 8, 19, 61, 14, 18, 41, 28, 34, 39};
    static constexpr int shift0 = 7;
    static constexpr int shift1 = 6;
    static constexpr std::array<Word, 8> begin = {0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b,
                                                  0xa54ff53a5f1d36f1, 0x510e527fade682d1, 0x9b05688c2b3e6c1f,
                                                  0x1f83d9abfb41bd6b, 0x5be0cd19137e2179};
    static constexpr std::array<Word, 80> constants = {
        0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc, 0x3956c25bf348b538,
        0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118, 0xd807aa98a3030242, 0x12835b0145706fbe,
        0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2, 0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235,
        0xc19bf174cf692694, 0xe49b69c19ef14ad2, 0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65,
        0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5, 0x983e5152ee66dfab,
        0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4, 0xc6e00bf33da88fc2, 0xd5a79147930aa725,
        0x06ca6351e003826f, 0x142929670a0e6e70, 0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed,
        0x53380d139d95b3df, 0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b,
        0xa2bfe8a14cf10364, 0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30, 0xd192e819d6ef5218,
        0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8, 0x19a4c116b8d2d0c8, 0x1e376c085141ab53,
        0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8, 0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373,
        0x682e6ff3d6b2b8a3, 0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
        0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b, 0xca273eceea26619c,
        0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178, 0x06f067aa72176fba, 0x0a637dc5a2c898a6,
        0x113f9804bef90dae, 0x1b710b35131c471b, 0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc,
        0x431d67c49c100d4c, 0x4cc5d4becb3e42b6, 0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817};
};

// The constants of SHA-256 are the upper halves of the first ones of SHA-512.
struct Numbers256 {
    using Word = std::uint32_t;
    static constexpr std::array<int, 10> turns = {7, 18, 17, 19, 6, 11, 25, 2, 13, 22};
    static constexpr int shift0 = 3;
    static constexpr int shift1 = 10;
    static constexpr std::array<Word, 8> begin = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                                  0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    static constexpr std::array<Word, 64> constants = [] {
        std::array<Word, 64> halves{};
        for (std::size_t i = 0; i < halves.size(); ++i) {
            halves[i] = static_cast<Word>(Numbers512::constants[i] >> 32U);
        }
        return halves;
    }();
};

template <typename Hash>
using WordsOf = std::array<typename Hash::Word, 16>;

template <typename Hash>
WordsOf<Hash> read_block(Bytes bytes) {
    WordsOf<Hash> words{};
    for (std::size_t i = 0; i < words.size(); ++i) {
        words[i] = read_big<typename Hash::Word>(bytes, i * sizeof(typename Hash::Word));
    }
    return words;
}

// The same as Sha2<Numbers256>::compress, with the instructions that newer processors have for it.
[[gnu::target("sha,sse4.1")]] void compress_with_processor(std::array<std::uint32_t, 8>& state,
                                                           const std::array<std::uint32_t, 16>& data) {
    const auto as_int = [](std::uint32_t word) { return std::bit_cast<int>(word); };
    const auto four = [&](const auto& words, std::size_t at) {
        return _mm_set_epi32(as_int(words[at + 3]), as_int(words[at + 2]), as_int(words[at + 1]),
                             as_int(words[at]));
    };
    const auto [a, b, c, d, e, f, g, h] = state;
    const __m128i first_before = _mm_set_epi32(as_int(a), as_int(b), as_int(e), as_int(f));
    const __m128i second_before = _mm_set_epi32(as_int(c), as_int(d), as_int(g), as_int(h));
    __m128i first = first_before;
    __m128i second = second_before;
    __m128i w0 = four(data, 0);
    __m128i w1 = four(data, 4);
    __m128i w2 = four(data, 8);
    __m128i w3 = four(data, 12);
    for (std::size_t at = 0; at < Numbers256::constants.size(); at += 4) {
        const __m128i now = _mm_add_epi32(w0, four(Numbers256::constants, at));
        second = _mm_sha256rnds2_epu32(second, first, now);
        first = _mm_sha256rnds2_epu32(first, second, _mm_shuffle_epi32(now, 0x0e));
        const __m128i sum = _mm_add_epi32(_mm_sha256msg1_epu32(w0, w1), _mm_alignr_epi8(w3, w2, 4));
        w0 = w1;
        w1 = w2;
        w2 = w3;
        w3 = _mm_sha256msg2_epu32(sum, w3);
    }
    const auto abef = std::bit_cast<std::array<std::uint32_t, 4>>(_mm_add_epi32(first, first_before));
    const auto cdgh = std::bit_cast<std::array<std::uint32_t, 4>>(_mm_add_epi32(second, second_before));
    state = {abef[3], abef[2], cdgh[3], cdgh[2], abef[1], abef[0], cdgh[1], cdgh[0]};
}

bool can_hash() {
    __builtin_cpu_init();
    return __builtin_cpu_supports("sha") && __builtin_cpu_supports("sse4.1");
}

struct Sha256 : Sha2<Numbers256> {
    static void compress(State& state, const std::array<Word, 16>& data) {
        static const bool is_fast = can_hash();
        if (is_fast) {
            compress_with_processor(state, data);
        } else {
            Sha2::compress(state, data);
        }
    }
};
using Sha512 = Sha2<Numbers512>;

// Goes on from a state that has already taken `before` bytes, to the end of the data.
template <typename Hash>
Hash::State finish(typename Hash::State state, Bytes data, std::uint64_t before) {
    constexpr std::size_t size_of_length = 2 * sizeof(typename Hash::Word);
    const std::uint64_t bits = (before + data.size()) * 8;
    while (data.size() >= Hash::block) {
        Hash::compress(state, read_block<Hash>(data));
        data = data.subspan(Hash::block);
    }
    std::array<std::uint8_t, Hash::block> last{};
    copy_into(last, data);
    last[data.size()] = 0x80;
    if (data.size() + 1 + size_of_length > Hash::block) {
        Hash::compress(state, read_block<Hash>(last));
        last.fill(0);
    }
    write_big(last, Hash::block - sizeof bits, bits);
    Hash::compress(state, read_block<Hash>(last));
    wipe_bytes(last);
    return state;
}

template <typename Hash>
std::array<std::uint8_t, Hash::length> to_digest(const typename Hash::State& state) {
    std::array<std::uint8_t, Hash::length> digest{};
    for (std::size_t i = 0; i < state.size(); ++i) {
        write_big(digest, i * sizeof(typename Hash::Word), state[i]);
    }
    return digest;
}

// HMAC with the two blocks that depend on the key alone already taken in.
template <typename Hash>
class Hmac {
public:
    using State = Hash::State;

    explicit Hmac(Bytes key) {
        std::array<std::uint8_t, Hash::block> padded{};
        if (key.size() > padded.size()) {
            copy_into(padded, to_digest<Hash>(finish<Hash>(Hash::begin, key, 0)));
        } else {
            copy_into(padded, key);
        }
        std::ranges::for_each(padded, [](std::uint8_t& byte) { byte ^= 0x36; });
        Hash::compress(inner_, read_block<Hash>(padded));
        std::ranges::for_each(padded, [](std::uint8_t& byte) { byte ^= 0x36 ^ 0x5c; });
        Hash::compress(outer_, read_block<Hash>(padded));
        wipe_bytes(padded);
    }

    [[nodiscard]] State of(Bytes data) const {
        return again(outer_, finish<Hash>(inner_, data, Hash::block));
    }
    // Of a digest. It fits into one block and stays words all the time: this is done a million times.
    [[nodiscard]] State of_digest(const State& digest) const { return again(outer_, again(inner_, digest)); }

private:
    static State again(State state, const State& digest) {
        WordsOf<Hash> block{};
        copy_into(block, digest);
        block[digest.size()] = typename Hash::Word{1} << ((8 * sizeof(typename Hash::Word)) - 1);
        block.back() = static_cast<Hash::Word>((Hash::block + Hash::length) * 8);
        Hash::compress(state, block);
        return state;
    }
    State inner_ = Hash::begin;
    State outer_ = Hash::begin;
};

template <typename Hash>
Secret pbkdf2_with(std::string_view password, std::string_view salt, std::uint64_t iterations,
                   std::size_t length) {
    std::vector<std::uint8_t> key = to_bytes(password);
    const Hmac<Hash> hmac(key);
    wipe_bytes(key);
    Secret result;
    for (std::uint32_t number = 1; result.size() < length; ++number) {
        std::vector<std::uint8_t> first = to_bytes(salt);
        first.resize(first.size() + sizeof number);
        write_big(first, first.size() - sizeof number, number);
        auto once = hmac.of(first);
        auto sum = once;
        for (std::uint64_t i = 1; i < iterations; ++i) {
            once = hmac.of_digest(once);
            std::ranges::transform(sum, once, sum.begin(), std::bit_xor{});
        }
        auto digest = to_digest<Hash>(sum);
        for (std::size_t at = 0; at < digest.size() && result.size() < length; ++at) {
            result.add(static_cast<char>(digest[at]));
        }
        wipe_bytes(digest);
    }
    return result;
}

template <typename Hash>
std::string hash_with(std::string_view data) {
    const std::array<std::uint8_t, Hash::length> digest =
        to_digest<Hash>(finish<Hash>(Hash::begin, to_bytes(data), 0));
    return {digest.begin(), digest.end()};
}

constexpr std::size_t blake_block = 128;
using BlakeState = std::array<std::uint64_t, 8>;

void blake_mix(std::array<std::uint64_t, 16>& v, const std::array<std::size_t, 4>& at, std::uint64_t x,
               std::uint64_t y) {
    const auto [a, b, c, d] = at;
    v[a] += v[b] + x;
    v[d] = std::rotr(v[d] ^ v[a], 32);
    v[c] += v[d];
    v[b] = std::rotr(v[b] ^ v[c], 24);
    v[a] += v[b] + y;
    v[d] = std::rotr(v[d] ^ v[a], 16);
    v[c] += v[d];
    v[b] = std::rotr(v[b] ^ v[c], 63);
}

void blake_compress(BlakeState& state, Bytes block, std::uint64_t taken, bool is_last) {
    constexpr std::size_t rounds = 12;
    constexpr std::array<std::array<std::uint8_t, 16>, 10> orders = {
        {{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
         {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
         {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4},
         {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
         {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13},
         {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
         {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11},
         {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
         {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5},
         {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0}}};
    constexpr std::array<std::array<std::size_t, 4>, 8> places = {{{0, 4, 8, 12},
                                                                   {1, 5, 9, 13},
                                                                   {2, 6, 10, 14},
                                                                   {3, 7, 11, 15},
                                                                   {0, 5, 10, 15},
                                                                   {1, 6, 11, 12},
                                                                   {2, 7, 8, 13},
                                                                   {3, 4, 9, 14}}};
    std::array<std::uint64_t, 16> words{};
    for (std::size_t i = 0; i < words.size(); ++i) {
        words[i] = std::byteswap(read_big<std::uint64_t>(block, i * sizeof(std::uint64_t)));
    }
    std::array<std::uint64_t, 16> v{};
    copy_into(v, state);
    copy_into(std::span(v).subspan(state.size()), Numbers512::begin);  // the same numbers as in SHA-512
    v[12] ^= taken;
    v[14] = is_last ? ~v[14] : v[14];
    for (std::size_t round = 0; round < rounds; ++round) {
        const std::array<std::uint8_t, 16>& order = orders[round % orders.size()];
        for (std::size_t i = 0; i < places.size(); ++i) {
            blake_mix(v, places[i], words[order[2 * i]], words[order[(2 * i) + 1]]);
        }
    }
    for (std::size_t i = 0; i < state.size(); ++i) {
        state[i] ^= v[i] ^ v[i + state.size()];
    }
}

}  // namespace

std::optional<HashKind> hash_by_name(std::string_view name) {
    if (name == "sha1") {
        return HashKind::Sha1;
    }
    if (name == "sha256") {
        return HashKind::Sha256;
    }
    return name == "sha512" ? std::optional(HashKind::Sha512) : std::nullopt;
}

std::size_t hash_size(HashKind kind) {
    switch (kind) {
        case HashKind::Sha1:
            return Sha1::length;
        case HashKind::Sha256:
            return Sha256::length;
        case HashKind::Sha512:
            break;
    }
    return Sha512::length;
}

std::string hash_of(HashKind kind, std::string_view data) {
    switch (kind) {
        case HashKind::Sha1:
            return hash_with<Sha1>(data);
        case HashKind::Sha256:
            return hash_with<Sha256>(data);
        case HashKind::Sha512:
            break;
    }
    return hash_with<Sha512>(data);
}

Secret pbkdf2(HashKind kind, std::string_view password, std::string_view salt, std::uint64_t iterations,
              std::size_t length) {
    length = std::min(length, Secret::most);
    switch (kind) {
        case HashKind::Sha1:
            return pbkdf2_with<Sha1>(password, salt, iterations, length);
        case HashKind::Sha256:
            return pbkdf2_with<Sha256>(password, salt, iterations, length);
        case HashKind::Sha512:
            break;
    }
    return pbkdf2_with<Sha512>(password, salt, iterations, length);
}

std::string blake2b(std::string_view data, std::size_t length) {
    BlakeState state = Numbers512::begin;
    length = std::min(length, sizeof state);
    state[0] ^= 0x01010000 ^ length;
    const std::vector<std::uint8_t> bytes = to_bytes(data);
    Bytes rest = bytes;
    while (rest.size() > blake_block) {
        blake_compress(state, rest.first(blake_block), bytes.size() - rest.size() + blake_block, false);
        rest = rest.subspan(blake_block);
    }
    std::array<std::uint8_t, blake_block> last{};
    copy_into(last, rest);
    blake_compress(state, last, bytes.size(), true);
    std::string result;
    for (std::size_t i = 0; i < length; ++i) {
        result += static_cast<char>(state[i / 8] >> (8 * (i % 8)));
    }
    return result;
}

}  // namespace boot
