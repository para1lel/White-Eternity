#include "we/audio/file_save_backend.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <system_error>
#include <utility>

namespace we {

AndroidSaveBackend::AndroidSaveBackend(std::string saves_dir) : saves_dir_(std::move(saves_dir)) {}

std::string AndroidSaveBackend::GlobalPath() const {
    return (std::filesystem::path(saves_dir_) / "save.bin").string();
}

std::string AndroidSaveBackend::SlotPath(int32_t slot_id) const {
    char name[32];
    std::snprintf(name, sizeof(name), "s%03d.bin", slot_id);
    return (std::filesystem::path(saves_dir_) / name).string();
}

StatusCode AndroidSaveBackend::ReadFile(const std::string& path,
                                        std::vector<uint8_t>& out_bytes) noexcept {
    const int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) {
        return StatusCode::kNotFound;
    }

    struct stat st{};
    if (fstat(fd, &st) != 0 || st.st_size < 0) {
        close(fd);
        return StatusCode::kIoError;
    }

    const auto total = static_cast<size_t>(st.st_size);
    try {
        out_bytes.resize(total);
    } catch (...) {
        close(fd);
        return StatusCode::kIoError;
    }

    size_t read_total = 0;
    while (read_total < total) {
        const ssize_t n = read(fd, out_bytes.data() + read_total, total - read_total);
        if (n <= 0) {
            close(fd);
            return StatusCode::kIoError;
        }
        read_total += static_cast<size_t>(n);
    }

    close(fd);
    return StatusCode::kOk;
}

StatusCode AndroidSaveBackend::WriteFileAtomic(const std::string& path,
                                               std::span<const uint8_t> bytes) noexcept {
    std::error_code ec;
    const std::filesystem::path target(path);
    const std::filesystem::path parent = target.parent_path();
    if (!parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            return StatusCode::kIoError;
        }
    }

    const std::string tmp_path = path + ".tmp";
    const int fd = open(tmp_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) {
        return StatusCode::kIoError;
    }

    size_t written = 0;
    while (written < bytes.size()) {
        const ssize_t n = write(fd, bytes.data() + written, bytes.size() - written);
        if (n <= 0) {
            close(fd);
            unlink(tmp_path.c_str());
            return StatusCode::kIoError;
        }
        written += static_cast<size_t>(n);
    }

    if (fsync(fd) != 0) {
        close(fd);
        unlink(tmp_path.c_str());
        return StatusCode::kIoError;
    }
    if (close(fd) != 0) {
        unlink(tmp_path.c_str());
        return StatusCode::kIoError;
    }

    if (rename(tmp_path.c_str(), path.c_str()) != 0) {
        unlink(tmp_path.c_str());
        return StatusCode::kIoError;
    }

    if (!parent.empty()) {
        const int dir_fd = open(parent.c_str(), O_RDONLY | O_DIRECTORY);
        if (dir_fd >= 0) {
            (void)fsync(dir_fd);
            close(dir_fd);
        }
    }

    return StatusCode::kOk;
}

StatusCode AndroidSaveBackend::ReadGlobalSave(std::vector<uint8_t>& out_bytes) const {
    return ReadFile(GlobalPath(), out_bytes);
}

StatusCode AndroidSaveBackend::WriteGlobalSave(std::span<const uint8_t> bytes) {
    return WriteFileAtomic(GlobalPath(), bytes);
}

StatusCode AndroidSaveBackend::ReadSlotSave(int32_t slot_id,
                                            std::vector<uint8_t>& out_bytes) const {
    if (slot_id < 0 || slot_id > 999) {
        return StatusCode::kInvalidArgument;
    }
    return ReadFile(SlotPath(slot_id), out_bytes);
}

StatusCode AndroidSaveBackend::WriteSlotSave(int32_t slot_id, std::span<const uint8_t> bytes) {
    if (slot_id < 0 || slot_id > 999) {
        return StatusCode::kInvalidArgument;
    }
    return WriteFileAtomic(SlotPath(slot_id), bytes);
}

bool AndroidSaveBackend::SlotExists(int32_t slot_id) const {
    if (slot_id < 0 || slot_id > 999) {
        return false;
    }
    std::error_code ec;
    return std::filesystem::is_regular_file(SlotPath(slot_id), ec);
}

StatusCode AndroidSaveBackend::DeleteSlotSave(int32_t slot_id) {
    if (slot_id < 0 || slot_id > 999) {
        return StatusCode::kInvalidArgument;
    }
    std::error_code ec;
    const bool removed = std::filesystem::remove(SlotPath(slot_id), ec);
    if (ec) {
        return StatusCode::kIoError;
    }
    return removed ? StatusCode::kOk : StatusCode::kNotFound;
}

}  // namespace we
