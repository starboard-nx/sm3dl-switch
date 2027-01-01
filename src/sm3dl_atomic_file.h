#pragma once

// Crash-safe replacement of the small files this title writes to the SD card
// (shadercache seed list, config defaults, migration markers).

#include <filesystem>
#include <fstream>
#include <string_view>
#include <system_error>

namespace Sm3dlSwitch {

// Writes contents to "<path>.tmp", closes it, then renames it over path.
// POSIX rename replaces the target atomically. Horizon's sdmc rename refuses an
// existing target, so on that error the old file is removed and the rename is
// retried: a power loss in that window leaves no file (every caller treats a
// missing file as "write the default"), never a cut-short one.
[[nodiscard]] inline bool Sm3dlWriteFileAtomic(const std::filesystem::path& path,
                                               std::string_view contents) noexcept {
    try {
        std::filesystem::path tmp = path;
        tmp += ".tmp";
        std::error_code ec;
        {
            std::ofstream out(tmp, std::ios::out | std::ios::binary | std::ios::trunc);
            if (!out.good()) {
                return false;
            }
            out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
            out.flush();
            const bool written = out.good();
            out.close();
            if (!written || out.fail()) {
                std::filesystem::remove(tmp, ec);
                return false;
            }
        }
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            std::error_code removeEc;
            std::filesystem::remove(path, removeEc);
            ec.clear();
            std::filesystem::rename(tmp, path, ec);
        }
        if (ec) {
            std::error_code removeEc;
            std::filesystem::remove(tmp, removeEc);
            return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace Sm3dlSwitch
