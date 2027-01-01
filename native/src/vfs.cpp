#include "we/vfs.h"

#include <algorithm>
#include <utility>

namespace we {

void LayeredVfs::AddArchive(uint8_t priority, std::shared_ptr<WepkArchive> archive) {
    if (!archive || !archive->IsMounted()) {
        return;
    }
    mounts_.push_back(MountPoint{.priority = priority, .archive = std::move(archive)});
    std::ranges::stable_sort(mounts_, [](const MountPoint& lhs, const MountPoint& rhs) noexcept {
        return lhs.priority < rhs.priority;
    });
}

std::optional<AssetView> LayeredVfs::Open(std::string_view raw_cp932_key) const {
    if (hash_fn_ == nullptr || raw_cp932_key.empty()) {
        return std::nullopt;
    }
    const std::string canonical = Cp932CaseFold(raw_cp932_key);
    const uint64_t hash64 = hash_fn_(canonical.data(), canonical.size());
    for (const auto& mount : mounts_) {
        if (auto found = mount.archive->FindByHashAndKey(hash64, canonical)) {
            return found;
        }
    }
    return std::nullopt;
}

}  // namespace we
