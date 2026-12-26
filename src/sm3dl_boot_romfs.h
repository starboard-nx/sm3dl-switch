#pragma once

// Boot & TitleStage virtual RomFS RAM preload for Super Mario 3D Land.
//
// Reads SystemData, EffectData, LocalizedData, TitleStage, LayoutData, and core
// SoundData (RedPepperSound.bcsar + boot/menu streams) sequentially once at
// RomFS mount time (during the loading screen) into CtrLayeredRomFs static
// memory extents so frames 0..149 of cold boot and TitleStage entry hit RAM
// with zero microSD fs_bg_ms stalls.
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

// Exact boot and TitleStage RomFS archives read on frames 0..149 (verified from
// StageData/TitleStageMap1.szs PreLoadFileList1.byml, StageData.byml, and
// real-hardware boot traces).
inline constexpr std::array<std::string_view, 70> kSm3dlBootPreloadRomFsPaths{{
    // Core engine, sound, lighting & shader tables (frames 1..10).
    "SystemData/CreatorClassNameTable.szs",
    "SystemData/primitive_renderer_ctr.bsm",
    "EffectData/EffectData.szs",
    "LocalizedData/Common/ProjectData.szs",
    "ObjectData/GameSystemDataTable.szs",
    "ObjectData/ResourceSystem.szs",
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
    // TitleStage PreLoadFileList1 + StageData.byml actor archives (~1.1 MiB total).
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
    "ObjectData/BlockBrick.szs",
    "ObjectData/BlockBrickBreak.szs",
    "ObjectData/BlockQuestion.szs",
    "ObjectData/BlockQuestionLong.szs",
    "ObjectData/BlockEmpty.szs",
    "ObjectData/Koura.szs",
    "ObjectData/RailDot.szs",
    "ObjectData/RailDotEnd.szs",
    "ObjectData/RailLine.szs",
    "ObjectData/ShadowVolumeBlock.szs",
    "ObjectData/ShadowVolumeCube.szs",
    "ObjectData/ShadowVolumeCylinder.szs",
    "ObjectData/ShadowVolumeDokan.szs",
    "ObjectData/ShadowVolumeSphere.szs",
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
    "ObjectData/MarioRaccoonDogSilhouette.szs",
    "ObjectData/MarioRaccoonDogTail.szs",
    "ObjectData/MarioRaccoonDogTailAnimation.szs",
    // Core boot/title/file-select layouts (remaining layouts discovered below).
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

// Sound archive & boot/menu BGM streams (~15.4 MiB contiguous read):
// RedPepperSound.bcsar (14.42 MiB) backs the CSAR header/STRG/INFO/WSD_BGM_TITLE
// and TitleStage SE reads on frames 1..135 (plus every stage SFX load after);
// StmDummy and STM_BGM_COURSE_SELECT eliminate early stream-init misses.
inline constexpr std::array<std::string_view, 3> kSm3dlBootPreloadSoundArchivePaths{{
    "SoundData/RedPepperSound.bcsar",
    "SoundData/stream/StmDummy.bcstm",
    "SoundData/stream/STM_BGM_COURSE_SELECT.bcstm",
}};

// Common World Map, Mario powerup, and gameplay transition/jingle archives
// (~1.30 MiB total, enqueued AFTER TitleStage/Layout/Localized/BCSAR so they
// never displace boot-critical data under the 24 MiB cap). Eliminates SD
// stalls when switching worlds, entering a course, grabbing powerups, or
// triggering Hurry Up / Miss / Game Over jingles mid-stage.
inline constexpr std::array<std::string_view, 37> kSm3dlBootPreloadCommonGameplayPaths{{
    // All 17 World Map stage definitions (~43 KiB total).
    "StageData/CourseSelectW1StageMap1.szs",
    "StageData/CourseSelectW2StageMap1.szs",
    "StageData/CourseSelectW3StageMap1.szs",
    "StageData/CourseSelectW4StageMap1.szs",
    "StageData/CourseSelectW5StageMap1.szs",
    "StageData/CourseSelectW6StageMap1.szs",
    "StageData/CourseSelectW7StageMap1.szs",
    "StageData/CourseSelectW8StageMap1.szs",
    "StageData/CourseSelectW9StageMap1.szs",
    "StageData/CourseSelectS1StageMap1.szs",
    "StageData/CourseSelectS2StageMap1.szs",
    "StageData/CourseSelectS3StageMap1.szs",
    "StageData/CourseSelectS4StageMap1.szs",
    "StageData/CourseSelectS5StageMap1.szs",
    "StageData/CourseSelectS6StageMap1.szs",
    "StageData/CourseSelectS7StageMap1.szs",
    "StageData/CourseSelectS8StageMap1.szs",
    // Universal Mario powerup costumes & goal flags (~570 KiB total).
    "ObjectData/MarioFire.szs",
    "ObjectData/MarioFireBall.szs",
    "ObjectData/MarioBoomerang.szs",
    "ObjectData/MarioBoomerangSilhouette.szs",
    "ObjectData/MarioMini.szs",
    "ObjectData/MarioMiniHandL.szs",
    "ObjectData/MarioMiniHandR.szs",
    "ObjectData/MarioMiniSilhouette.szs",
    "ObjectData/MarioMiniSilhouetteCounterStop.szs",
    "ObjectData/MarioRaccoonDogSpecial.szs",
    "ObjectData/MarioRaccoonDogStatue.szs",
    "ObjectData/MarioRaccoonDogStatueSilhouette.szs",
    "ObjectData/MarioRaccoonDogWhite.szs",
    "ObjectData/MarioRaccoonDogWhiteTail.szs",
    "ObjectData/MarioFlag.szs",
    "ObjectData/MarioFlagSuper.szs",
    // Universal course-in and mid-gameplay jingle streams (~719 KiB total).
    "SoundData/stream/STM_BGM_JG_COURSEIN.bcstm",
    "SoundData/stream/STM_BGM_HURRY_UP.bcstm",
    "SoundData/stream/STM_BGM_JG_MISS.bcstm",
    "SoundData/stream/STM_BGM_JG_GAME_OVER.bcstm",
}};

inline constexpr uint64_t kSm3dlBootPreloadMaxFileBytes = 2U * 1024U * 1024U;
inline constexpr uint64_t kSm3dlBootPreloadMaxSoundArchiveBytes = 16U * 1024U * 1024U;
inline constexpr uint64_t kSm3dlBootPreloadMaxLocalizedFileBytes = 512U * 1024U;
inline constexpr uint64_t kSm3dlBootPreloadMaxLayoutFileBytes = 256U * 1024U;
inline constexpr uint64_t kSm3dlBootPreloadMaxTotalBytes = 24U * 1024U * 1024U;

static_assert([]() constexpr {
    const auto checkList = [](const auto& list) constexpr {
        for (size_t i = 0U; i < list.size(); ++i) {
            if (list[i].empty() || list[i].front() == '/') {
                return false;
            }
            for (size_t j = i + 1U; j < list.size(); ++j) {
                if (list[i] == list[j]) {
                    return false;
                }
            }
        }
        return true;
    };
    return checkList(kSm3dlBootPreloadRomFsPaths) &&
           checkList(kSm3dlBootPreloadLargeRomFsPaths) &&
           checkList(kSm3dlBootPreloadSoundArchivePaths) &&
           checkList(kSm3dlBootPreloadCommonGameplayPaths) &&
           kSm3dlBootPreloadMaxLayoutFileBytes <= kSm3dlBootPreloadMaxFileBytes &&
           kSm3dlBootPreloadMaxLocalizedFileBytes <= kSm3dlBootPreloadMaxFileBytes &&
           kSm3dlBootPreloadMaxSoundArchiveBytes <= kSm3dlBootPreloadMaxTotalBytes;
}(), "SM3DL boot preload RomFS path lists and byte caps must be valid and duplicate-free");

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
                    kSm3dlBootPreloadLargeRomFsPaths.size() +
                    kSm3dlBootPreloadSoundArchivePaths.size() +
                    kSm3dlBootPreloadCommonGameplayPaths.size() + 128U);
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
        // Preload all HUD/UI/wipe/menu/photo layouts (<= 256 KiB; ~1.23 MiB total)
        // and all LocalizedData fonts/messages (<= 512 KiB, including CJK fonts)
        // in the same contiguous sweep.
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
    if (reader.ListFiles != nullptr) {
        // Preload top-level SoundData archives/tables (including RedPepperSound.bcsar)
        // while excluding the ~162 MiB SoundData/stream/*.bcstm directory.
        std::vector<std::string> soundPaths;
        reader.ListFiles(reader.Context, "/SoundData/", soundPaths);
        for (const std::string& path : soundPaths) {
            if (path.find("/stream/") != std::string::npos) {
                continue;
            }
            enqueuePath(path, kSm3dlBootPreloadMaxSoundArchiveBytes);
        }
    }
    for (std::string_view path : kSm3dlBootPreloadSoundArchivePaths) {
        enqueuePath(path, kSm3dlBootPreloadMaxSoundArchiveBytes);
    }
    for (std::string_view path : kSm3dlBootPreloadCommonGameplayPaths) {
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
