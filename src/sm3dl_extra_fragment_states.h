#pragma once

// Captured Super Mario 3D Land PICA fragment register states for offline/
// on-console v9 shader precompilation (shadercache/extra_fragment_states.txt).
//
// Nintendo's SEAD/NW4C renderer dynamically configures non-default lighting
// LUT scale factors (0x1D2) and fog/shadow register combinations in W1-1,
// Mystery Box, and World Map scenes that static .cgfx material scanning
// cannot discover alone. Seeding these 8 captured states with priority
// weight=50000 before RunSwitchShaderPrecompileIfNeeded() lets recipe=9
// precompile them ahead of time (uber=0, compiled on the console 0, read
// from the card 0).

#include "sm3dl_atomic_file.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace Sm3dlSwitch {

inline constexpr std::string_view kSm3dlExtraFragmentStatesManagedPrefix =
    "# sm3dl-extra-fragment-states v";
inline constexpr std::string_view kSm3dlExtraFragmentStatesBanner =
    "# sm3dl-extra-fragment-states v1";

inline constexpr std::string_view kSm3dlExtraFragmentStatesText =
    "# sm3dl-extra-fragment-states v1\n"
    "sm3dl_w1_1_00 080=11003 08f=1 0e0=905 0c0=e3001e2 0c1=3 0c2=10008 0c8=e1f02e3 0ca=1 0d0=e1f0edf 0d2=1 0d8=e1f0f32 0da=8 0f0=e1f00e0 0f2=9 0f8=33f0edf 0fa=8 0fc=1 1c2=0 1c3=90400438 1c4=ff74ffff 1c6=0 1d0=2022 1d1=3020 1d2=77 1d9=0 149=1 weight=50000\n"
    "sm3dl_w1_1_01 080=11001 08f=1 0e0=905 0c0=e3001e2 0c1=3 0c2=10008 0c8=e1f02e3 0ca=1 0d0=e1f00df 0d1=300 0d2=1 0d8=e1f0fe2 0da=8 0f0=e1f00e0 0f2=1 0f4=1 0f8=33f0d0f 0fa=9 0fc=1 1c2=0 1c3=80400438 1c4=ff74ffff 1c6=0 1d0=2022 1d1=3020 1d2=11 1d9=0 149=1 weight=50000\n"
    "sm3dl_w1_1_02 080=11001 08f=1 0e0=905 0c0=e3001e2 0c1=3 0c2=10008 0c8=e1f02e3 0ca=1 0d0=e1f00df 0d1=300 0d2=1 0d8=e1f0ff2 0da=2 0f0=e1f00e0 0f2=1 0f4=1 0f8=33f0d0f 0fa=9 0fc=1 1c2=0 1c3=80400438 1c4=ff74ffff 1c6=0 1d0=2022 1d1=3020 1d2=71 1d9=0 149=1 weight=50000\n"
    "sm3dl_w1_1_03 080=11003 08f=1 0e0=205 0c0=e3001e3 0c1=20 0c2=10001 0c8=e1f0eef 0ca=3 0d0=e1f0f24 0d2=8 0d8=e1f0fe0 0da=9 0f0=e1f0fdf 0f2=8 0f4=1 0f8=e1f0e1f 1c2=0 1c3=80000438 1c4=ff74ffff 1c6=0 1d0=2022 1d1=3022 1d2=0 1d9=0 149=1 weight=50000\n"
    "sm3dl_mbox_04 080=11001 08f=1 0e0=105 0c0=e3001e2 0c1=3 0c2=10008 0c8=e1f02e3 0ca=1 0d0=e1f0edf 0d2=1 0d8=e1f0ff2 0da=8 0f0=e1f0fe0 0f2=9 0f4=1 0f8=e1f0fff 0fa=8 0fc=1 1c2=0 1c3=80000438 1c4=ff74ffff 1c6=0 1d0=2022 1d1=3020 1d2=7061 1d9=0 149=1 weight=50000\n"
    "sm3dl_map_05 080=11000 08f=1 0e0=405 0c0=e3001e2 0c1=3 0c2=8 0c8=e1f0ffe 0ca=1 0d0=e1f0eef 0d2=3 0d8=e1f0f22 0da=8 0f0=e1f0fe0 0f2=9 0f8=e1f0fdf 0fa=8 0fc=1 1c2=0 1c3=80000438 1c4=ff74ffff 1c6=0 1d0=2022 1d1=3033 1d2=2 1d9=0 149=1 weight=50000\n"
    "sm3dl_map_06 080=11001 08f=1 0e0=405 104=8061 0c0=e3001e2 0c1=3 0c2=10008 0c8=e1f0ffe 0ca=1 0d0=e1f0eef 0d2=3 0d8=e1f02ff 0d9=1 0da=4 0f0=e1f0fe0 0f2=9 0f8=e1f0fdf 0fa=8 0fc=1 1c2=0 1c3=80000438 1c4=ff74ffff 1c6=0 1d0=2022 1d1=3020 1d2=11 1d9=0 149=1 weight=50000\n"
    "sm3dl_map_07 080=11001 08f=1 0e0=405 0c0=e3001e2 0c1=3 0c2=10008 0c8=e1f0fe3 0ca=9 0d0=e1f0eef 0d2=3 0d8=e1f02ff 0d9=1 0da=4 0f0=e1f0fe0 0f2=9 0f8=e1f0fdf 0fa=8 0fc=1 1c2=0 1c3=80000438 1c4=ff74ffff 1c6=0 1d0=2022 1d1=3020 1d2=11 1d9=0 149=1 weight=50000\n";

// Seeds captured SM3DL fragment register states into shadercache/ BEFORE
// RunSwitchShaderPrecompileIfNeeded() scans the directory. Preserves any
// user-authored extra_fragment_states.txt without the managed banner and
// auto-upgrades older managed revisions.
[[nodiscard]] inline bool Sm3dlSeedExtraFragmentStatesInDir(
    const char* shaderCacheDir) noexcept {
    if (shaderCacheDir == nullptr || shaderCacheDir[0] == '\0') {
        return false;
    }
    try {
        std::error_code dirEc;
        const std::filesystem::path dirPath(shaderCacheDir);
        std::filesystem::create_directories(dirPath, dirEc);
        if (!std::filesystem::is_directory(dirPath, dirEc) || dirEc) {
            return false;
        }
        const std::filesystem::path statesPath = dirPath / "extra_fragment_states.txt";
        std::error_code fileEc;
        if (std::filesystem::exists(statesPath, fileEc) && !fileEc) {
            std::ifstream existing(statesPath, std::ios::in | std::ios::binary);
            if (!existing.good()) {
                return false;
            }
            std::string firstLine;
            std::getline(existing, firstLine);
            while (!firstLine.empty() &&
                   (firstLine.back() == '\r' || firstLine.back() == '\n')) {
                firstLine.pop_back();
            }
            // Up to date with our current managed revision: no disk write needed.
            // A managed file whose body differs (cut short by a power loss during
            // an older, non-atomic write) falls through and is rewritten.
            if (firstLine == kSm3dlExtraFragmentStatesBanner) {
                existing.clear();
                existing.seekg(0, std::ios::beg);
                const std::string whole((std::istreambuf_iterator<char>(existing)),
                                        std::istreambuf_iterator<char>());
                if (whole == kSm3dlExtraFragmentStatesText) {
                    return false;
                }
            }
            // Preserve any user-authored custom extra_fragment_states.txt that
            // does not carry our managed version banner.
            if (firstLine.rfind(kSm3dlExtraFragmentStatesManagedPrefix, 0U) != 0U) {
                return false;
            }
        }
        return Sm3dlWriteFileAtomic(statesPath, kSm3dlExtraFragmentStatesText);
    } catch (...) {
        return false;
    }
}

inline void Sm3dlSeedExtraFragmentStatesOnSwitch() noexcept {
#if defined(__SWITCH__)
    (void)Sm3dlSeedExtraFragmentStatesInDir("sdmc:/switch/sm3dl/shadercache");
#endif
}

} // namespace Sm3dlSwitch
