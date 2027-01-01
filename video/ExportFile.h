#pragma once
#include <unistd.h>
#include <stdlib.h>
#include <filesystem>
#include <cstdlib>
#include <cstdio>
#include <stdexcept>
#include <system_error>

namespace vc {
// Render beside the destination so publishing is a single filesystem operation.
class ExportFile {
    std::filesystem::path target_, dir_;
public:
    explicit ExportFile(std::filesystem::path target) : target_(std::move(target)) {
        auto pattern = (target_.parent_path() / ".voice-control-XXXXXX").string();
        if (!::mkdtemp(pattern.data()))
            throw std::system_error(errno, std::generic_category(), "Cannot create export folder");
        dir_ = pattern;
    }
    ExportFile(const ExportFile&) = delete;
    ExportFile& operator=(const ExportFile&) = delete;
    ~ExportFile() {
        std::error_code ec;
        std::filesystem::remove_all(dir_, ec);
    }
    std::filesystem::path staged() const { return dir_ / ("output" + target_.extension().string()); }
    std::filesystem::path scratch() const { return dir_ / "render.wav"; }
    void publish(bool replace) {
        if (!std::filesystem::file_size(staged()))
            throw std::runtime_error("Empty export");
        if (replace) {
            std::filesystem::rename(staged(), target_);
        } else {
            // Fail if another export created the destination after the dialog closed.
            if (::renamex_np(staged().c_str(), target_.c_str(), RENAME_EXCL) != 0)
                throw std::system_error(errno, std::generic_category(), "Cannot save export");
        }
    }
};
}
