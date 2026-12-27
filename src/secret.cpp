#include "secret.hpp"

#include <malloc.h>

#include <bit>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <utility>

// Passwords and keys also go through texts and lists of the standard library, which leave them in memory when
// they grow or end. So in this program all memory is overwritten when it is given back.
// NOLINTBEGIN(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory): what others are built on
void* operator new(std::size_t size, const std::nothrow_t& /*tag*/) noexcept {
    return std::malloc(size > 0 ? size : 1);
}

void* operator new(std::size_t size) {
    void* const memory = operator new(size, std::nothrow);
    if (memory == nullptr) {
        throw std::bad_alloc();
    }
    return memory;
}

void* operator new(std::size_t size, std::align_val_t alignment, const std::nothrow_t& /*tag*/) noexcept {
    const auto align = static_cast<std::size_t>(alignment);
    if (!std::has_single_bit(align)) {
        return nullptr;
    }
    const std::size_t wanted = size > 0 ? size : 1;
    if (wanted > std::numeric_limits<std::size_t>::max() - (align - 1)) {
        return nullptr;
    }
    const std::size_t rounded = ((wanted + align - 1) / align) * align;
    return std::aligned_alloc(align, rounded);
}

void* operator new(std::size_t size, std::align_val_t alignment) {
    void* const memory = operator new(size, alignment, std::nothrow);
    if (memory == nullptr) {
        throw std::bad_alloc();
    }
    return memory;
}

[[gnu::noinline]] void operator delete(void* memory) noexcept {
    if (memory != nullptr) {
        ::explicit_bzero(memory, ::malloc_usable_size(memory));
        std::free(memory);
    }
}

void operator delete(void* memory, std::size_t /*size*/) noexcept {
    operator delete(memory);
}

void operator delete(void* memory, const std::nothrow_t& /*tag*/) noexcept {
    operator delete(memory);
}

void operator delete(void* memory, std::align_val_t /*alignment*/) noexcept {
    operator delete(memory);
}

void operator delete(void* memory, std::size_t /*size*/, std::align_val_t /*alignment*/) noexcept {
    operator delete(memory);
}

void operator delete(void* memory, std::align_val_t /*alignment*/, const std::nothrow_t& /*tag*/) noexcept {
    operator delete(memory);
}
// NOLINTEND(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory)

namespace boot {

Secret::Secret(std::string_view text) : Secret() {
    add(text);
}

Secret::Secret(Secret&& other) noexcept : room_(other.room_), bytes_(std::move(other.bytes_)) {
    other.bytes_.clear();
}

Secret& Secret::operator=(Secret&& other) noexcept {
    if (this != &other) {
        wipe();
        room_ = other.room_;
        bytes_ = std::move(other.bytes_);
        other.bytes_.clear();
    }
    return *this;
}

void Secret::add(char letter) {
    if (bytes_.capacity() < room_) {
        bytes_.reserve(room_);  // it was moved from
    }
    if (bytes_.size() < room_) {
        bytes_.push_back(letter);
    }
}

void Secret::add(std::string_view text) {
    for (const char letter : text) {
        add(letter);
    }
}

void Secret::remove_last() {
    if (!bytes_.empty()) {
        bytes_.back() = '\0';
        bytes_.pop_back();
    }
}

void Secret::wipe() {
    if (!bytes_.empty()) {
        ::explicit_bzero(bytes_.data(), bytes_.size());
        bytes_.clear();
    }
}

void wipe_bytes(std::span<std::uint8_t> bytes) {
    if (!bytes.empty()) {
        ::explicit_bzero(bytes.data(), bytes.size());
    }
}

}  // namespace boot
