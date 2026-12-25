#pragma once

// Boot & TitleStage virtual RomFS RAM preload for Super Mario 3D Land.
//
// Reads the small SystemData, EffectData, LocalizedData, TitleStage, and boot
// layout archives sequentially once at RomFS mount time (during the loading
// screen) into CtrLayeredRomFs static memory extents so frames 0..140 of cold
// boot and TitleStage entry hit RAM with zero microSD fs_bg_ms stalls.
//
// Pre-override savestates remain 100% compatible via Starboard's base RomFS
// fallback (ResolveRestoredRomFsBinding), and user mods in sdmc:/switch/sm3dl/mods
// always take higher priority than virtual RomFS files.

#include "starboard_title_hooks.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace Sm3dlSwitch {

// Exact boot and TitleStage RomFS archives read on frames 0..140 (verified from
// StageData/TitleStageMap1.szs PreLoadFileList1.byml and boot traces).
inline constexpr std::array<std::string_view, 54> kSm3dlBootPreloadRomFsPaths{{
    // Core engine, sound, lighting & shader tables (frames 1..10).
    "SystemData/CreatorClassNameTable.szs",
    "SystemData/primitive_renderer_ctr.bsm",
    "EffectData/EffectData.szs",
    "LocalizedData/Common/ProjectData.szs",
    "ObjectData/GameSystemDataTable.szs",
    "ObjectData/LightDataArea.szs",
    "ObjectData/LightDataMap.szs",
    "ObjectData/Shader.szs",
    "SoundData/AudioEffectTable.szs",
    "SoundData/BgmTable.szs",
    "SoundData/SoundDataBase.szs",
    // TitleStage scene data & logo.
    "StageData/TitleStageMap1.szs",
    "StageData/TitleStageDesign1.szs",
    "LayoutData/TitleLogo.szs",
    // TitleStage PreLoadFileList1 + live actor archives (~1 MiB total).
    "ObjectData/UsefulStepWoodBlock1x1x1M.szs",
    "ObjectData/DemoObjectFlowerOrangeA.szs",
    "ObjectData/DemoObjectFlowerPinkA.szs",
    "ObjectData/DemoObjectFlowerBlueA.szs",
    "ObjectData/TitleFlag.szs",
    "ObjectData/PeraKuribo.szs",
    "ObjectData/PeraKuriboBreak.szs",
    "ObjectData/TitleFieldStepB.szs",
    "ObjectData/LiftKeyMove3x3.szs",
    "ObjectData/TitleField.szs",
    "ObjectData/EffectObjConfetti.szs",
    "ObjectData/BlockNote.szs",
    "ObjectData/BlockNoteWide.szs",
    "ObjectData/TitleTrickRoom.szs",
    "ObjectData/PadData.szs",
    "ObjectData/Bird.szs",
    "ObjectData/Dokan.szs",
    "ObjectData/FootPrint.szs",
    "ObjectData/Kinopio.szs",
    "ObjectData/SkyLayerCloud.szs",
    "ObjectData/SuperLeaf.szs",
    "ObjectData/Coin.szs",
    "ObjectData/CoinCollect.szs",
    "ObjectData/CoinCollectEmpty.szs",
    // Mario base + TitleStage costume models.
    "ObjectData/Mario.szs",
    "ObjectData/MarioHandL.szs",
    "ObjectData/MarioHandR.szs",
    "ObjectData/MarioSilhouette.szs",
    "ObjectData/MarioSilhouetteCounterStop.szs",
    "ObjectData/MarioRaccoonDog.szs",
    "ObjectData/MarioRaccoonDogTail.szs",
    "ObjectData/MarioRaccoonDogTailAnimation.szs",
    // Core boot/title/file-select layouts (small remaining layouts discovered below).
    "LayoutData/TitleStart.szs",
    "LayoutData/StreetPassBG.szs",
    "LayoutData/StreetPassBGD.szs",
    "LayoutData/FileSelect.szs",
    "LayoutData/FileInfo.szs",
    "LayoutData/ButtonBack.szs",
    "LayoutData/HeadCopy.szs",
    "LayoutData/HeadDelete.szs",
}};

// Mario animations loaded during early TitleStage initialization (~2.5 MiB).
inline constexpr std::array<std::string_view, 2> kSm3dlBootPreloadLargeRomFsPaths{{
    "ObjectData/MarioAnimation.szs",
    "ObjectData/MarioAnimationDemo.szs",
}};

inline constexpr uint64_t kSm3dlBootPreloadMaxFileBytes = 2U * 1024U * 1024U;
inline constexpr uint64_t kSm3dlBootPreloadMaxLocalizedFileBytes = 128U * 1024U;
inline constexpr uint64_t kSm3dlBootPreloadMaxLayoutFileBytes = 32U * 1024U;
inline constexpr uint64_t kSm3dlBootPreloadMaxTotalBytes = 8U * 1024U * 1024U;

inline void BuildSm3dlBootVirtualRomFsFiles(
    const StarboardCtr::TitleRomFsReader& reader,
    std::vector<StarboardCtr::TitleVirtualRomFsFile>& outFiles) {
    if (reader.LocateFile == nullptr || reader.ReadRange == nullptr) {
        return;
    }

    struct PendingRead {
        std::string Path;
        uint64_t Offset = 0U;
        uint64_t Size = 0U;
    };

    std::vector<PendingRead> pending;
    pending.reserve(kSm3dlBootPreloadRomFsPaths.size() +
                    kSm3dlBootPreloadLargeRomFsPaths.size() + 32U);
    std::unordered_set<std::string> seen;
    uint64_t plannedBytes = 0U;

    const auto enqueuePath = [&](std::string_view rawPath, uint64_t maxSingleBytes) {
        while (!rawPath.empty() && rawPath.front() == '/') {
            rawPath.remove_prefix(1U);
        }
        if (rawPath.empty()) {
            return;
        }
        std::string key(rawPath);
        if (seen.find(key) != seen.end()) {
            return;
        }
        uint64_t absOffset = 0U;
        uint64_t fileSize = 0U;
        if (!reader.LocateFile(reader.Context, key, &absOffset, &fileSize)) {
            return;
        }
        if (fileSize == 0U || fileSize > maxSingleBytes ||
            plannedBytes + fileSize > kSm3dlBootPreloadMaxTotalBytes) {
            return;
        }
        seen.insert(key);
        plannedBytes += fileSize;
        pending.push_back(PendingRead{std::move(key), absOffset, fileSize});
    };

    for (std::string_view path : kSm3dlBootPreloadRomFsPaths) {
        enqueuePath(path, kSm3dlBootPreloadMaxFileBytes);
    }
    if (reader.ListFiles != nullptr) {
        // CtrLayeredRomFs CollectBaseRomFsPaths prefixes every path with '/'.
        // Preload all small HUD/UI/wipe/menu layouts (skipping large Photo* albums)
        // and all LocalizedData fonts/messages in the same contiguous sweep.
        std::vector<std::string> layoutPaths;
        reader.ListFiles(reader.Context, "/LayoutData/", layoutPaths);
        for (const std::string& path : layoutPaths) {
            enqueuePath(path, kSm3dlBootPreloadMaxLayoutFileBytes);
        }
        std::vector<std::string> localizedPaths;
        reader.ListFiles(reader.Context, "/LocalizedData/", localizedPaths);
        for (const std::string& path : localizedPaths) {
            enqueuePath(path, kSm3dlBootPreloadMaxLocalizedFileBytes);
        }
    }
    for (std::string_view path : kSm3dlBootPreloadLargeRomFsPaths) {
        enqueuePath(path, kSm3dlBootPreloadMaxFileBytes);
    }

    // Sort by base RomFS byte offset so Switch microSD reads execute in one
    // forward sequential sweep with minimal seeks.
    std::sort(pending.begin(), pending.end(),
              [](const PendingRead& a, const PendingRead& b) noexcept {
                  return a.Offset < b.Offset;
              });

    outFiles.reserve(outFiles.size() + pending.size());
    for (const PendingRead& item : pending) {
        std::vector<uint8_t> bytes(static_cast<size_t>(item.Size));
        if (!reader.ReadRange(reader.Context, item.Offset, bytes)) {
            continue;
        }
        StarboardCtr::TitleVirtualRomFsFile vf{};
        vf.Path = item.Path;
        vf.VirtualSize = item.Size;
        vf.StaticData = std::move(bytes);
        outFiles.push_back(std::move(vf));
    }
}

} // namespace Sm3dlSwitch
