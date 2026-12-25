#include "mapper.hpp"

#include <fcntl.h>
#include <linux/dm-ioctl.h>
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <sys/sysmacros.h>

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <span>
#include <string_view>

#include "copying.hpp"

namespace boot {
namespace {

using namespace std::string_view_literals;

constexpr std::size_t request_size = 4096;

// One order to the device mapper: a head, and for a table one target with its parameters.
class Request {
public:
    explicit Request(const std::string& name) {
        head_.version[0] = DM_VERSION_MAJOR;
        head_.data_size = request_size;
        head_.data_start = sizeof head_;
        head_.flags = DM_SECURE_DATA_FLAG;  // the kernel wipes its copy: there may be a key in it
        copy_into(head_.name, std::string_view(name).substr(0, sizeof head_.name - 1));
    }
    ~Request() { wipe_bytes(bytes_); }
    Request(const Request&) = delete;
    Request& operator=(const Request&) = delete;
    Request(Request&&) = delete;
    Request& operator=(Request&&) = delete;

    [[nodiscard]] Status set_target(std::uint64_t sectors, const Secret& parameters) {
        dm_target_spec target{};
        constexpr std::size_t place = sizeof(dm_ioctl) + sizeof target;
        if (parameters.size() >= bytes_.size() - place) {
            return std::unexpected("too much for the device mapper");
        }
        target.length = sectors;
        copy_into(target.target_type, "crypt"sv);
        head_.target_count = 1;
        copy_into(std::span(bytes_).subspan(sizeof head_), bytes_of(target));
        copy_into(std::span(bytes_).subspan(place), parameters.view());
        return {};
    }
    [[nodiscard]] Status send(unsigned long command) {
        const Result<File> control = open_file("/dev/mapper/control", O_RDWR);
        if (!control) {
            return std::unexpected(control.error());
        }
        copy_into(bytes_, bytes_of(head_));
        if (::ioctl(control->get(), command, bytes_.data()) != 0) {
            return system_error("the device mapper");
        }
        std::array<std::uint8_t, sizeof(dm_ioctl)> answer{};
        copy_into(answer, std::span(bytes_).first(answer.size()));
        head_ = std::bit_cast<dm_ioctl>(answer);
        return {};
    }
    [[nodiscard]] std::uint64_t device() const { return head_.dev; }

private:
    dm_ioctl head_{};
    std::array<std::uint8_t, request_size> bytes_{};
};

// "CIPHER KEY FIRST-NUMBER DEVICE OFFSET", in sectors of 512 bytes.
Secret crypt_parameters(const std::string& device, const LuksHeader& header, const Secret& key) {
    Secret text(header.cipher + " ");
    for (const char byte : key.view()) {
        text.add(std::format("{:02x}", static_cast<unsigned char>(byte)));
    }
    text.add(std::format(" {} {} {}", header.first_number, device, header.offset / luks_sector));
    if (header.sector_size != luks_sector) {
        text.add(std::format(" 1 sector_size:{}", header.sector_size));
    }
    return text;
}

Result<std::uint64_t> count_sectors(const std::string& device, const LuksHeader& header) {
    const Result<File> file = open_file(device, O_RDONLY);
    if (!file) {
        return std::unexpected(file.error());
    }
    std::uint64_t whole = 0;
    if (::ioctl(file->get(), BLKGETSIZE64, &whole) != 0) {
        return system_error(device);
    }
    if (whole <= header.offset || header.size > whole - header.offset) {
        return std::unexpected("it is smaller than its header says");
    }
    const std::uint64_t size = header.size > 0 ? header.size : whole - header.offset;
    return size / header.sector_size * header.sector_size / luks_sector;
}

}  // namespace

Result<std::string> open_mapping(const std::string& name, const std::string& device, const LuksHeader& header,
                                 const Secret& key) {
    const Result<std::uint64_t> sectors = count_sectors(device, header);
    if (!sectors) {
        return std::unexpected(sectors.error());
    }
    Request create(name);
    if (const Status created = create.send(DM_DEV_CREATE); !created) {
        return std::unexpected(created.error());
    }
    const std::uint64_t number = create.device();
    Request load(name);
    Request start(name);  // "suspend" without its flag is what starts it
    const Status done = load.set_target(*sectors, crypt_parameters(device, header, key))
                            .and_then([&] { return load.send(DM_TABLE_LOAD); })
                            .and_then([&] { return start.send(DM_DEV_SUSPEND); });
    if (!done) {
        const Status closed = close_mapping(name);
        return std::unexpected(done.error() + (closed ? "" : ", and it could not be taken back"));
    }
    return "/dev/dm-" + std::to_string(gnu_dev_minor(number));
}

Status close_mapping(const std::string& name) {
    return Request(name).send(DM_DEV_REMOVE);
}

}  // namespace boot
