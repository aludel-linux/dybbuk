// Encryption: against the examples of the standards, and against what the real cryptsetup made.
#include "luks.hpp"

#include <fcntl.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "aes.hpp"
#include "argon2.hpp"
#include "check.hpp"
#include "hash.hpp"
#include "json.hpp"
#include "probe.hpp"

using test::check;
using test::same;

namespace {

std::string hex(std::string_view bytes) {
    std::string text;
    for (const char c : bytes) {
        text += std::format("{:02x}", static_cast<unsigned char>(c));
    }
    return text;
}

std::string read_whole(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

void test_hashes() {
    using boot::HashKind;
    same(hex(boot::hash_of(HashKind::Sha1, "abc")), "a9993e364706816aba3e25717850c26c9cd0d89d", "SHA-1");
    same(hex(boot::hash_of(HashKind::Sha256, "abc")),
         "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256");
    same(hex(boot::hash_of(HashKind::Sha512, "abc")),
         "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a"
         "2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f",
         "SHA-512");
    same(hex(boot::blake2b("abc", 64)),
         "ba80a53f981c4d0d6a2797b69f12f6e94c212f14685ac4b74b12bb6fdbffa2d1"
         "7d87c5392aab792dc252d5de4533cc9518d38aa8dbf1925ab92386edd4009923",
         "BLAKE2b");
    same(hex(boot::pbkdf2(HashKind::Sha1, "password", "salt", 4096, 20).view()),
         "4b007901b765489abead49d926f721d065a429c1", "PBKDF2, RFC 6070");
}

void test_argon2() {
    const auto key = boot::argon2(boot::Argon2Kind::Id, {.passes = 2, .memory = 65536, .lanes = 1},
                                  "password", "somesalt", 32);
    check(key.has_value(), key ? "" : key.error());
    same(hex(key->view()), "09316115d5cf24ed5a15a31a3ba326e5cf32edc24702987c02b6566f61913cf7", "Argon2id");
    check(!boot::argon2(boot::Argon2Kind::Id, {.passes = 1, .memory = 1, .lanes = 1}, "", "", 32),
          "too little");
    check(!boot::argon2(boot::Argon2Kind::Id, {.passes = 1, .memory = 0xffffffff, .lanes = 1}, "", "", 32),
          "too much");
}

void test_json() {
    const auto values =
        boot::JsonValues::parse(R"( {"a": {"b": [1, "two", {"c": true}], "e": {}}, "10": "x\"y", "f": []} )");
    check(values.has_value(), "JSON");
    same(values->text("a/b/1") + values->text("a/b/2/c") + values->text("10"), "twotruex\"y", "its values");
    check(values->number("a/b/0") == 1 && values->names("a/b").size() == 3 && values->names("f").empty(),
          "arrays");
    for (const char* wrong : {"", "{", "[]", "{\"a\"}", "{\"a\":}", "{\"a\":1,}", "{\"a\":[1,]}",
                              "{\"a\":1}x", "{\"a\":\"", "{\"a\":\"\\", "{a:1}", "{\"a\":1 \"b\":2}"}) {
        check(!boot::JsonValues::parse(wrong), wrong);
    }
    std::string deep = "{\"a\":";
    for (int i = 0; i < 1000; ++i) {
        deep += "[";
    }
    check(!boot::JsonValues::parse(deep), "too deep");
    check(!boot::JsonValues::parse("{\"" + std::string(300, 'a') + "\":1}"), "a name that is too long");
}

void test_sample(const std::filesystem::path& directory, const std::string& name) {
    const auto device = boot::open_file(directory / (name + ".luks"), O_RDONLY);
    const auto header = device ? boot::read_luks(*device) : std::unexpected(device.error());
    check(header.has_value(), name + ": " + (header ? "" : header.error()));
    if (!header) {
        return;
    }
    const auto begin = std::chrono::steady_clock::now();
    const auto key = boot::find_disk_key(*device, *header, "correct horse");
    const std::chrono::duration<double> took = std::chrono::steady_clock::now() - begin;
    std::println("      {}: {:.2f} s", name, took.count());
    check(key && key->has_value(), name + ": " + (key ? "it does not open" : key.error()));
    if (key && key->has_value()) {
        same(hex((*key)->view()), hex(read_whole(directory / (name + ".key"))),
             name + ": the key of the disk");
    }
    if (name != "full") {
        const auto wrong = boot::find_disk_key(*device, *header, "wrong horse");
        check(wrong && !wrong->has_value(), name + ": another password does not open it");
    }
}

void test_samples(const std::filesystem::path& directory) {
    if (!std::filesystem::exists(directory / "done")) {
        std::println("      there are no samples of cryptsetup");
        return;
    }
    for (const char* name : {"argon2id", "argon2i", "pbkdf2", "first256", "first1", "full", "damaged"}) {
        test_sample(directory, name);
    }
    const auto device = boot::open_file(directory / "argon2id.luks", O_RDONLY);
    const auto header = boot::read_luks(*device);
    check(header->sector_size == 4096 && header->slots.size() == 2, "large sectors, two passwords");
    const auto second = boot::find_disk_key(*device, *header, "another ż");
    check(second && second->has_value(), "the second password");
    boot::LuksHeader hostile = *header;
    for (boot::KeySlot& slot : hostile.slots) {
        slot.cipher_key_size = 5000;
    }
    same(boot::find_disk_key(*device, hostile, "x").error(), "its header is damaged",
         "a key that never ends");
    hostile = *header;
    hostile.slots.front().making.memory = 1ULL << 40U;
    check(boot::find_disk_key(*device, hostile, "x").error().contains("could not be tried"),
          "it says when a password could not be tried");
    std::string cut = read_whole(directory / "argon2id.luks").substr(0, boot::probe_size);
    cut.replace(0, 4096, 4096, '\0');
    check(boot::recognize(cut).kind == boot::ContentKind::Luks && boot::parse_luks(cut).has_value(),
          "without its beginning");
    const auto other = boot::open_file(directory / "serpent.luks", O_RDONLY);
    same(boot::read_luks(*other).error(), "its cipher serpent-xts-plain64 is not known here",
         "another cipher");
}

}  // namespace

int main(int count, char** arguments) {
    test_hashes();
    test_argon2();
    test_json();
    if (count > 1) {
        test_samples(arguments[1]);
    }
    return test::summary();
}
