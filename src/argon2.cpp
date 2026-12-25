#include "argon2.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include "files.hpp"
#include "hash.hpp"
#include "memory.hpp"
#include "text.hpp"

namespace boot {
namespace {

constexpr std::size_t words_per_block = 128;
constexpr std::size_t block_size = words_per_block * sizeof(std::uint64_t);
constexpr std::uint32_t slices = 4;
constexpr std::uint32_t version = 0x13;
constexpr std::size_t digest_size = 64;

using Block = std::array<std::uint64_t, words_per_block>;

// Reads memory in one order that depends on the password, or not.
struct Position {
    std::uint32_t pass;
    std::uint32_t lane;
    std::uint32_t slice;
};

struct Memory {
    std::span<Block> blocks;
    std::uint32_t count;
    std::uint32_t lanes;
    std::uint32_t lane_length;
    std::uint32_t passes;
    Argon2Kind kind;

    [[nodiscard]] Block& at(std::uint32_t lane, std::uint32_t column) const {
        return blocks[(std::size_t{lane} * lane_length) + column];
    }
    [[nodiscard]] std::uint32_t segment() const { return lane_length / slices; }
};

[[gnu::always_inline]] inline void add_and_turn(std::uint64_t& a, std::uint64_t b, std::uint64_t& d,
                                                int turn) {
    constexpr std::uint64_t lower_half = 0xffffffff;
    a += b + (2 * (a & lower_half) * (b & lower_half));
    d = std::rotr(d ^ a, turn);
}

// Four of the mixings of BLAKE2b next to each other, so that the processor does them at once. Which words of
// the block belong together is given by where the first one is and how far the next ones are away.
template <std::size_t Row, std::size_t Next, std::size_t Turned>
[[gnu::always_inline]] inline void mix_four(Block& block, std::size_t start) {
    std::array<std::uint64_t, 16> v{};
    const auto place = [&](std::size_t i) { return start + ((i / 2) * Row) + ((i % 2) * Next); };
    for (std::size_t i = 0; i < v.size(); ++i) {
        v[i] = block[place(i)];
    }
    for (std::size_t half = 0; half < 2; ++half) {
        const std::size_t shift = half * Turned;
        std::array<std::uint64_t, 4> a{};
        std::array<std::uint64_t, 4> b{};
        std::array<std::uint64_t, 4> c{};
        std::array<std::uint64_t, 4> d{};
        for (std::size_t i = 0; i < 4; ++i) {
            a[i] = v[i];
            b[i] = v[4 + ((i + shift) % 4)];
            c[i] = v[8 + ((i + (2 * shift)) % 4)];
            d[i] = v[12 + ((i + (3 * shift)) % 4)];
        }
        for (std::size_t i = 0; i < 4; ++i) {
            add_and_turn(a[i], b[i], d[i], 32);
        }
        for (std::size_t i = 0; i < 4; ++i) {
            add_and_turn(c[i], d[i], b[i], 24);
        }
        for (std::size_t i = 0; i < 4; ++i) {
            add_and_turn(a[i], b[i], d[i], 16);
        }
        for (std::size_t i = 0; i < 4; ++i) {
            add_and_turn(c[i], d[i], b[i], 63);
        }
        for (std::size_t i = 0; i < 4; ++i) {
            v[i] = a[i];
            v[4 + ((i + shift) % 4)] = b[i];
            v[8 + ((i + (2 * shift)) % 4)] = c[i];
            v[12 + ((i + (3 * shift)) % 4)] = d[i];
        }
    }
    for (std::size_t i = 0; i < v.size(); ++i) {
        block[place(i)] = v[i];
    }
}

// The new block is made of two others; from the second pass on what was there before is mixed in.
[[gnu::always_inline]] inline void fill_block_with(const Block& previous, const Block& reference, Block& next,
                                                   bool adds) {
    Block mixed;
    for (std::size_t i = 0; i < words_per_block; ++i) {
        mixed[i] = previous[i] ^ reference[i];
    }
    Block before = mixed;
    if (adds) {
        for (std::size_t i = 0; i < words_per_block; ++i) {
            before[i] ^= next[i];
        }
    }
    constexpr std::size_t rows = 8;
    for (std::size_t row = 0; row < rows; ++row) {
        mix_four<2, 1, 1>(mixed, row * 16);
    }
    for (std::size_t column = 0; column < rows; ++column) {
        mix_four<16, 1, 1>(mixed, column * 2);
    }
    for (std::size_t i = 0; i < words_per_block; ++i) {
        next[i] = mixed[i] ^ before[i];
    }
}

void fill_block_plain(const Block& previous, const Block& reference, Block& next, bool adds) {
    fill_block_with(previous, reference, next, adds);
}

[[gnu::target("avx2")]] void fill_block_avx2(const Block& previous, const Block& reference, Block& next,
                                             bool adds) {
    fill_block_with(previous, reference, next, adds);
}

using FillBlock = void (*)(const Block&, const Block&, Block&, bool);

FillBlock best_fill_block() {
    __builtin_cpu_init();
    return __builtin_cpu_supports("avx2") ? fill_block_avx2 : fill_block_plain;
}

std::string little(std::uint32_t number) {
    const auto bytes = std::bit_cast<std::array<char, sizeof number>>(number);
    return {bytes.begin(), bytes.end()};
}

// The hash of RFC 9106 that gives as many bytes as are wanted.
Secret long_hash(std::string_view data, std::size_t length) {
    const std::string whole = little(static_cast<std::uint32_t>(length)) + std::string(data);
    Secret result;
    std::string part = blake2b(whole, std::min(length, digest_size));
    while (length - result.size() > digest_size) {
        result.add(std::string_view(part).substr(0, digest_size / 2));
        part = blake2b(part, std::min(length - result.size(), digest_size));
    }
    result.add(part);
    return result;
}

void load_block(Block& block, std::string_view bytes) {
    for (std::size_t i = 0; i < block.size(); ++i) {
        block[i] = read_little<std::uint64_t>(bytes, i * sizeof(std::uint64_t)).value_or(0);
    }
}

// Which block of which lane is mixed in, from a number that is as good as random.
const Block& reference_block(const Memory& memory, const Position& at, std::uint32_t index,
                             std::uint64_t random) {
    constexpr std::uint64_t lower_half = 0xffffffff;
    const std::uint32_t segment = memory.segment();
    const bool is_first = at.pass == 0;
    const auto wanted = static_cast<std::uint32_t>((random >> 32U) % memory.lanes);
    const std::uint32_t lane = is_first && at.slice == 0 ? at.lane : wanted;
    const bool is_same = lane == at.lane;
    // What is finished: whole segments, and in the same lane also what this segment has until now.
    const std::uint32_t finished = is_first ? at.slice * segment : memory.lane_length - segment;
    const std::uint32_t area = is_same ? finished + index - 1 : finished - (index == 0 ? 1 : 0);
    const std::uint64_t low = random & lower_half;
    const std::uint64_t squared = (low * low) >> 32U;
    const std::uint64_t back = (area * squared) >> 32U;
    const std::uint64_t start =
        is_first || at.slice == slices - 1 ? 0 : std::uint64_t{at.slice + 1} * segment;
    return memory.at(lane, static_cast<std::uint32_t>((start + area - 1 - back) % memory.lane_length));
}

// Numbers that do not depend on the password: from a counter, a block full at a time.
class Addresses {
public:
    Addresses(const Memory& memory, const Position& at, FillBlock fill) : fill_(fill) {
        input_ = {at.pass,      at.lane,       at.slice,
                  memory.count, memory.passes, static_cast<std::uint64_t>(memory.kind)};
    }
    std::uint64_t get(std::uint32_t index) {
        const std::uint64_t wanted = (index / words_per_block) + 1;
        if (input_[6] != wanted) {
            const Block zero{};
            Block half;
            input_[6] = wanted;
            fill_(zero, input_, half, false);
            fill_(zero, half, numbers_, false);
        }
        return numbers_[index % words_per_block];
    }

private:
    FillBlock fill_;
    Block input_{};
    Block numbers_{};
};

void fill_segment(const Memory& memory, const Position& at, FillBlock fill) {
    const bool is_independent = memory.kind == Argon2Kind::I || (at.pass == 0 && at.slice < slices / 2);
    Addresses addresses(memory, at, fill);
    const std::uint32_t begin = at.pass == 0 && at.slice == 0 ? 2 : 0;  // the first two are there already
    for (std::uint32_t index = begin; index < memory.segment(); ++index) {
        const std::uint32_t column = (at.slice * memory.segment()) + index;
        const Block& previous = memory.at(at.lane, (column == 0 ? memory.lane_length : column) - 1);
        const std::uint64_t random = is_independent ? addresses.get(index) : previous[0];
        fill(previous, reference_block(memory, at, index, random), memory.at(at.lane, column), at.pass > 0);
    }
}

void fill_memory(const Memory& memory) {
    const FillBlock fill = best_fill_block();
    for (std::uint32_t pass = 0; pass < memory.passes; ++pass) {
        for (std::uint32_t slice = 0; slice < slices; ++slice) {
            std::vector<std::jthread> threads;  // they are waited for at the end of the slice
            threads.reserve(memory.lanes);
            for (std::uint32_t lane = 0; lane < memory.lanes; ++lane) {
                const Position at{.pass = pass, .lane = lane, .slice = slice};
                threads.emplace_back([&memory, at, fill] { fill_segment(memory, at, fill); });
            }
        }
    }
}

std::unexpected<std::string> needs_memory(const Argon2Cost& cost) {
    return std::unexpected("its password needs " + std::to_string(cost.memory / 1024) + " MiB of memory");
}

Status check_cost(const Argon2Cost& cost) {
    constexpr std::uint32_t most_memory = 4U * 1024 * 1024;  // KiB, what cryptsetup allows
    constexpr std::uint32_t most_lanes = 64;
    constexpr std::uint32_t most_passes = 1U << 20U;
    constexpr std::uint64_t most_work = 1ULL << 28U;  // KiB in all passes: some minutes
    constexpr std::uint64_t kept_free = 64UL * 1024;  // KiB, for all the rest
    const bool is_sane = cost.lanes >= 1 && cost.lanes <= most_lanes && cost.passes >= 1 &&
                         cost.passes <= most_passes && cost.memory >= 8 * cost.lanes &&
                         cost.memory <= most_memory && std::uint64_t{cost.passes} * cost.memory <= most_work;
    if (!is_sane) {
        return std::unexpected("the cost of its password is not a sane one");
    }
    const std::optional<std::uint64_t> available = available_memory();
    if (available && *available < std::uint64_t{cost.memory} + kept_free) {
        return needs_memory(cost);
    }
    return {};
}

}  // namespace

Result<Secret> argon2(Argon2Kind kind, const Argon2Cost& cost, std::string_view password,
                      std::string_view salt, std::size_t length) {
    if (const Status sane = check_cost(cost); !sane) {
        return std::unexpected(sane.error());
    }
    if (length > Secret::most) {
        return std::unexpected("its key is too long");
    }
    if (!has_room(std::size_t{cost.memory} * 1024)) {
        return needs_memory(cost);
    }
    Memory memory{.blocks = {},
                  .count = cost.memory / (slices * cost.lanes) * (slices * cost.lanes),
                  .lanes = cost.lanes,
                  .lane_length = cost.memory / (slices * cost.lanes) * slices,
                  .passes = cost.passes,
                  .kind = kind};
    std::vector<Block> blocks(memory.count);
    memory.blocks = blocks;
    Secret input(little(cost.lanes) + little(static_cast<std::uint32_t>(length)) + little(cost.memory) +
                 little(cost.passes) + little(version) + little(static_cast<std::uint32_t>(kind)) +
                 little(static_cast<std::uint32_t>(password.size())));
    input.add(password);
    input.add(little(static_cast<std::uint32_t>(salt.size())) + std::string(salt) + little(0) + little(0));
    const Secret start(blake2b(input.view(), digest_size));
    for (std::uint32_t lane = 0; lane < memory.lanes; ++lane) {
        for (std::uint32_t column = 0; column < 2; ++column) {
            Secret seed = start.copy();
            seed.add(little(column) + little(lane));
            load_block(memory.at(lane, column), long_hash(seed.view(), block_size).view());
        }
    }
    fill_memory(memory);
    Block last = memory.at(0, memory.lane_length - 1);
    for (std::uint32_t lane = 1; lane < memory.lanes; ++lane) {
        const Block& other = memory.at(lane, memory.lane_length - 1);
        std::ranges::transform(last, other, last.begin(), std::bit_xor{});
    }
    auto bytes = std::bit_cast<std::array<char, block_size>>(last);
    Secret result = long_hash({bytes.data(), bytes.size()}, length);
    ::explicit_bzero(bytes.data(), bytes.size());
    ::explicit_bzero(last.data(), sizeof last);
    ::explicit_bzero(blocks.data(), blocks.size() * block_size);
    return result;
}

}  // namespace boot
