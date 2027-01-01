#include "we/audio/video_backend.h"

#include <utility>

#include "we/vfs.h"

namespace we {

std::string MapFvpVideoPathToMp4(std::string_view raw_cp932_path) {
    std::string folded = Cp932CaseFold(raw_cp932_path);
    while (!folded.empty() && folded.front() == '/') {
        folded.erase(folded.begin());
    }
    if (folded.ends_with(".wmv") || folded.ends_with(".mp4")) {
        folded.resize(folded.size() - 4);
    }
    for (char& ch : folded) {
        if (ch == '/') {
            ch = '_';
        }
    }
    if (folded.empty()) {
        return {};
    }
    return folded + ".mp4";
}

VideoBackend::VideoBackend(PlatformHooks hooks) : hooks_(std::move(hooks)) {}

void VideoBackend::SetHooks(PlatformHooks hooks) {
    hooks_ = std::move(hooks);
}

bool VideoBackend::MovieOpen(std::string_view raw_cp932_path, int32_t flags) {
    const std::string mp4_name = MapFvpVideoPathToMp4(raw_cp932_path);
    if (mp4_name.empty() || !hooks_.open_fn) {
        playing_.store(false);
        return false;
    }
    frame_available_.store(false);
    const bool ok = hooks_.open_fn(mp4_name, flags);
    playing_.store(ok);
    return ok;
}

int32_t VideoBackend::MovieState(int32_t mode) const {
    if (!playing_.load() || !hooks_.state_fn) {
        return 1;
    }
    return hooks_.state_fn(mode);
}

void VideoBackend::MovieStop() {
    playing_.store(false);
    frame_available_.store(false);
    if (hooks_.stop_fn) {
        hooks_.stop_fn();
    }
}

}  // namespace we
