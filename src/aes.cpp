#include "aes.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <functional>
#include <iterator>
#include <vector>

#include "secret.hpp"

#include "copying.hpp"

namespace boot {
namespace {

constexpr std::size_t block_size = 16;
constexpr std::size_t sector_size = 512;
using AesBlock = std::array<std::uint8_t, block_size>;
using Box = std::array<std::uint8_t, 256>;

constexpr std::uint8_t twice(std::uint8_t x) {
    const unsigned int wide = x;
    return static_cast<std::uint8_t>((wide << 1U) ^ ((wide >> 7U) * 0x1bU));
}

constexpr std::uint8_t multiply(std::uint8_t x, std::uint8_t y) {
    std::uint8_t result = 0;
    for (int bit = 0; bit < 8; ++bit) {
        result = static_cast<std::uint8_t>(result ^ ((y >> bit & 1) * x));
        x = twice(x);
    }
    return result;
}

constexpr Box make_box() {
    Box box{};
    std::uint8_t p = 1;
    std::uint8_t q = 1;
    for (int i = 0; i < 255; ++i) {  // p goes through all numbers but 0, and q is its inverse
        p = multiply(p, 3);
        q = multiply(q, 0xf6);
        const int turned = q ^ std::rotl(q, 1) ^ std::rotl(q, 2) ^ std::rotl(q, 3) ^ std::rotl(q, 4);
        box[p] = static_cast<std::uint8_t>(turned ^ 0x63);
    }
    box[0] = 0x63;
    return box;
}

constexpr Box make_inverse(const Box& box) {
    Box inverse{};
    for (std::size_t i = 0; i < box.size(); ++i) {
        inverse[box[i]] = static_cast<std::uint8_t>(i);
    }
    return inverse;
}

constexpr Box multiples_of(std::uint8_t factor) {
    Box result{};
    for (std::size_t i = 0; i < result.size(); ++i) {
        result[i] = multiply(static_cast<std::uint8_t>(i), factor);
    }
    return result;
}

constexpr Box box = make_box();
constexpr Box inverse_box = make_inverse(box);
constexpr std::array<Box, 4> mixing = {multiples_of(2), multiples_of(3), multiples_of(1), multiples_of(1)};
constexpr std::array<Box, 4> unmixing = {multiples_of(14), multiples_of(11), multiples_of(13),
                                         multiples_of(9)};

void add(AesBlock& block, const AesBlock& other) {
    std::ranges::transform(block, other, block.begin(), std::bit_xor{});
}

void mix_columns(AesBlock& block, const std::array<Box, 4>& factors) {
    const AesBlock before = block;
    for (std::size_t i = 0; i < block.size(); ++i) {
        const std::size_t column = i / 4 * 4;
        const auto part = [&](std::size_t away) { return factors[away][before[column + ((i + away) % 4)]]; };
        block[i] = static_cast<std::uint8_t>(part(0) ^ part(1) ^ part(2) ^ part(3));
    }
}

class Aes {
public:
    explicit Aes(std::span<const std::uint8_t> key) : keys_((key.size() / 4) + 7) {
        const std::size_t words = key.size() / 4;
        std::vector<std::uint8_t> all(key.begin(), key.end());
        std::uint8_t round = 1;
        for (std::size_t word = words; word < keys_.size() * 4; ++word) {
            std::array<std::uint8_t, 4> next{};
            copy_into(next, std::span(all).last<4>());
            if (word % words == 0) {
                std::ranges::rotate(next, std::next(next.begin()));
            }
            if (word % words == 0 || (words > 6 && word % words == 4)) {
                std::ranges::for_each(next, [](std::uint8_t& byte) { byte = box[byte]; });
            }
            if (word % words == 0) {
                next[0] ^= round;
                round = twice(round);
            }
            for (const std::uint8_t byte : next) {
                all.push_back(byte ^ all[all.size() - key.size()]);
            }
        }
        for (std::size_t i = 0; i < keys_.size(); ++i) {
            copy_into(keys_[i], std::span(all).subspan(i * block_size, block_size));
        }
        wipe_bytes(all);
    }
    ~Aes() {
        std::ranges::for_each(keys_, [](AesBlock& key) { wipe_bytes(key); });
    }
    Aes(const Aes&) = delete;
    Aes& operator=(const Aes&) = delete;
    Aes(Aes&&) = delete;
    Aes& operator=(Aes&&) = delete;

    void encrypt(AesBlock& block) const {
        add(block, keys_.front());
        for (std::size_t round = 1; round < keys_.size(); ++round) {
            const AesBlock before = block;
            for (std::size_t i = 0; i < block.size(); ++i) {
                block[i] = box[before[(i * 5) % block_size]];  // the rows move by 0, 1, 2 and 3 places
            }
            if (round + 1 < keys_.size()) {
                mix_columns(block, mixing);
            }
            add(block, keys_[round]);
        }
    }

    void decrypt(AesBlock& block) const {
        for (std::size_t round = keys_.size() - 1; round > 0; --round) {
            add(block, keys_[round]);
            if (round + 1 < keys_.size()) {
                mix_columns(block, unmixing);
            }
            const AesBlock before = block;
            for (std::size_t i = 0; i < block.size(); ++i) {
                block[(i * 5) % block_size] = inverse_box[before[i]];
            }
        }
        add(block, keys_.front());
    }

private:
    std::vector<AesBlock> keys_;
};

void next_tweak(AesBlock& tweak) {
    const bool overflows = (tweak.back() & 0x80U) != 0;
    std::uint8_t carried = 0;
    for (std::uint8_t& byte : tweak) {
        const auto next = static_cast<std::uint8_t>(byte >> 7U);
        byte = static_cast<std::uint8_t>((byte << 1U) | carried);
        carried = next;
    }
    tweak.front() ^= overflows ? 0x87 : 0;
}

}  // namespace

Status decrypt_sectors(std::string_view key, std::span<std::uint8_t> data) {
    if ((key.size() != 32 && key.size() != 64) || data.size() % sector_size != 0) {
        return std::unexpected("its key has a size that is not known");
    }
    std::vector<std::uint8_t> bytes(key.begin(), key.end());
    const std::span<const std::uint8_t> both = bytes;
    const Aes for_data(both.first(key.size() / 2));
    const Aes for_tweaks(both.last(key.size() / 2));
    wipe_bytes(bytes);
    for (std::size_t sector = 0; sector * sector_size < data.size(); ++sector) {
        AesBlock tweak{};
        for (std::size_t i = 0; i < sizeof sector; ++i) {
            tweak[i] = static_cast<std::uint8_t>(sector >> (8 * i));
        }
        for_tweaks.encrypt(tweak);
        for (std::size_t at = 0; at < sector_size; at += block_size) {
            const std::span<std::uint8_t> place = data.subspan((sector * sector_size) + at, block_size);
            AesBlock block{};
            copy_into(block, place);
            add(block, tweak);
            for_data.decrypt(block);
            add(block, tweak);
            copy_into(place, block);
            next_tweak(tweak);
        }
    }
    return {};
}

}  // namespace boot
