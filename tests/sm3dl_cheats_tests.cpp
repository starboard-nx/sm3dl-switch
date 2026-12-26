#include "sm3dl_boot_romfs.h"
#include "sm3dl_cheats.h"
#include "sm3dl_switch_hooks.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

using namespace Sm3dlSwitch;

int gFailures = 0;

void Require(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++gFailures;
    }
}

struct FakeMemory {
    std::unordered_map<uint32_t, uint8_t> Bytes;
    uint64_t Reads = 0;
    uint64_t Writes = 0;

    void MapRange(uint32_t start, size_t size) {
        for (size_t i = 0; i < size; ++i) {
            Bytes.try_emplace(start + static_cast<uint32_t>(i), uint8_t{0U});
        }
    }

    bool IsMapped(uint32_t addr, size_t size) const noexcept {
        for (size_t i = 0; i < size; ++i) {
            if (!Bytes.contains(addr + static_cast<uint32_t>(i))) return false;
        }
        return true;
    }

    bool Read8(uint32_t addr, uint8_t* out) noexcept {
        ++Reads;
        const auto it = Bytes.find(addr);
        if (it == Bytes.end()) return false;
        *out = it->second;
        return true;
    }

    bool Read16(uint32_t addr, uint16_t* out) noexcept {
        ++Reads;
        uint8_t b[2]{};
        for (uint32_t i = 0; i < 2U; ++i) {
            const auto it = Bytes.find(addr + i);
            if (it == Bytes.end()) return false;
            b[i] = it->second;
        }
        std::memcpy(out, b, sizeof(b));
        return true;
    }

    bool Read32(uint32_t addr, uint32_t* out) noexcept {
        ++Reads;
        uint8_t b[4]{};
        for (uint32_t i = 0; i < 4U; ++i) {
            const auto it = Bytes.find(addr + i);
            if (it == Bytes.end()) return false;
            b[i] = it->second;
        }
        std::memcpy(out, b, sizeof(b));
        return true;
    }

    bool WriteHostBytes(uint32_t addr, std::span<const uint8_t> data) noexcept {
        ++Writes;
        for (size_t i = 0; i < data.size(); ++i) {
            if (!Bytes.contains(addr + static_cast<uint32_t>(i))) return false;
        }
        for (size_t i = 0; i < data.size(); ++i) {
            Bytes[addr + static_cast<uint32_t>(i)] = data[i];
        }
        return true;
    }

    bool Write8(uint32_t addr, uint8_t val) noexcept {
        const std::array<uint8_t, 1> b{val};
        return WriteHostBytes(addr, b);
    }

    bool Write16(uint32_t addr, uint16_t val) noexcept {
        std::array<uint8_t, 2> b{};
        std::memcpy(b.data(), &val, sizeof(val));
        return WriteHostBytes(addr, b);
    }

    bool Write32(uint32_t addr, uint32_t val) noexcept {
        std::array<uint8_t, 4> b{};
        std::memcpy(b.data(), &val, sizeof(val));
        return WriteHostBytes(addr, b);
    }

    void PutU32(uint32_t addr, uint32_t v) {
        MapRange(addr, 4U);
        std::array<uint8_t, 4> b{};
        std::memcpy(b.data(), &v, sizeof(v));
        for (size_t i = 0; i < 4U; ++i) Bytes[addr + static_cast<uint32_t>(i)] = b[i];
    }
    void PutS32(uint32_t addr, int32_t v) {
        uint32_t u = 0;
        std::memcpy(&u, &v, sizeof(u));
        PutU32(addr, u);
    }
    void PutS16(uint32_t addr, int16_t v) {
        MapRange(addr, 2U);
        std::array<uint8_t, 2> b{};
        std::memcpy(b.data(), &v, sizeof(v));
        Bytes[addr] = b[0];
        Bytes[addr + 1U] = b[1];
    }
    void PutU8(uint32_t addr, uint8_t v) {
        Bytes[addr] = v;
    }
    void PutCString(uint32_t addr, const char* s) {
        for (size_t i = 0U;; ++i) {
            Bytes[addr + static_cast<uint32_t>(i)] = static_cast<uint8_t>(s[i]);
            if (s[i] == '\0') break;
        }
    }
    int16_t GetS16(uint32_t addr) const {
        uint8_t b[2]{Bytes.at(addr), Bytes.at(addr + 1U)};
        int16_t v = 0;
        std::memcpy(&v, b, sizeof(v));
        return v;
    }
    int32_t GetS32(uint32_t addr) const {
        uint8_t b[4]{Bytes.at(addr), Bytes.at(addr + 1U), Bytes.at(addr + 2U), Bytes.at(addr + 3U)};
        int32_t v = 0;
        std::memcpy(&v, b, sizeof(v));
        return v;
    }
    uint32_t GetU32(uint32_t addr) const {
        uint8_t b[4]{Bytes.at(addr), Bytes.at(addr + 1U), Bytes.at(addr + 2U), Bytes.at(addr + 3U)};
        uint32_t v = 0;
        std::memcpy(&v, b, sizeof(v));
        return v;
    }
    uint8_t GetU8(uint32_t addr) const { return Bytes.at(addr); }
};

struct SyntheticSm3dl {
    FakeMemory Mem;
    uint32_t GameSys = 0x08500000U;
    uint32_t FileSlot1 = 0x09001000U + 1U * Sm3dlCheats::kFileStride;
    uint32_t SceneState = 0x09002000U;

    explicit SyntheticSm3dl(size_t buildIndex) {
        for (const auto& [addr, word] : Sm3dlCheats::kKnownBuilds[buildIndex].Words) {
            Mem.PutU32(addr, word);
        }
        const auto& build = Sm3dlCheats::kKnownBuilds[buildIndex];
        Mem.PutU32(build.PartsMakeActorDeadSlot, build.PartsMakeActorDeadPc);
        Mem.PutU32(build.KinokoAppearFromStockSlot, build.KinokoAppearFromStockPc);
        Mem.PutU32(build.CounterTimeLimitMovementSlot, build.LayoutActorMovementPc);
        Mem.PutU32(build.StageResultNrvAppearSlot, build.StageResultNrvAppearPc);
        Mem.PutU32(build.StageResultNrvCountDownSlot, build.StageResultNrvCountDownPc);
        Mem.PutU32(build.StageResultNrvEndSlot, build.StageResultNrvEndPc);
        Mem.PutU32(build.BlockPropellerAttackSensorSlot, build.BlockPropellerAttackSensorPc);
        Mem.PutU32(build.BlockPropellerReceiveMsgSlot, build.BlockPropellerReceiveMsgPc);
        Mem.PutU32(build.ItemStockLayoutMovementSlot, build.LayoutActorMovementPc);
        Mem.PutU32(build.PlayerNoDamageIsNoDamageSlot, build.PlayerNoDamageIsNoDamageOrigPc);
        Mem.PutU32(build.CoinCollectKillSlot, build.CoinCollectKillOrigPc);
        if (build.AreaObjIsInVolumeSlot != 0U) {
            Mem.PutU32(build.AreaObjIsInVolumeSlot, build.AreaObjIsInVolumeOrigPc);
        }
        const uint32_t app = 0x08100000U;
        const uint32_t a1 = 0x08200000U;
        const uint32_t a2 = 0x08300000U;
        const uint32_t a3 = 0x08400000U;
        const uint32_t gameSys = GameSys;
        const uint32_t holder = 0x08600000U;
        const uint32_t fileArray = 0x09001000U;
        Mem.PutU32(build.AppGlobalPtr, app);
        Mem.PutU32(app + 0x14U, a1);
        Mem.PutU32(a1 + 0x1CU, a2);
        Mem.PutU32(a2 + 0x90U, a3);
        Mem.PutU32(a3 + 0x1B0U, gameSys);
        Mem.PutU32(gameSys + 0x20U, holder);
        Mem.PutU32(gameSys + 0x24U, SceneState);
        Mem.PutU32(holder + 0x04U, fileArray);
        Mem.PutU32(holder + 0x08U, 1U); // slot 1 active
        Mem.MapRange(fileArray, Sm3dlCheats::kFileStride * 3U);
        Mem.MapRange(SceneState, 0x40U);

        // Initial gameplay state inside a course.
        Mem.PutS16(FileSlot1 + 0x3EU, 5);     // 5 lives
        Mem.PutU8(FileSlot1 + 0x08U, 0U);     // no reserve item
        Mem.PutS32(SceneState + 0x08U, 0);    // no course reserve item
        Mem.PutS32(SceneState + 0x18U, 4400); // 200 seconds remaining (22 ticks/s)
        Mem.PutS32(SceneState + 0x20U, 1);    // in course
    }

    void InstallWorldList(std::span<const uint32_t> stageCounts,
                          uint32_t worldListAddr = 0x09600000U,
                          uint32_t hdrAddr = 0x09600100U,
                          uint32_t ptrsAddr = 0x09600200U,
                          uint32_t entriesBase = 0x09601000U) {
        Mem.PutU32(GameSys + 0x28U, worldListAddr);
        Mem.PutU32(worldListAddr + 0x00U, hdrAddr);
        Mem.PutU32(hdrAddr + 0x00U, ptrsAddr);
        Mem.PutU32(hdrAddr + 0x04U, static_cast<uint32_t>(stageCounts.size()));
        for (size_t w = 0U; w < stageCounts.size(); ++w) {
            const uint32_t entry = entriesBase + static_cast<uint32_t>(w) * 0x20U;
            Mem.PutU32(ptrsAddr + static_cast<uint32_t>(w) * 4U, entry);
            Mem.PutU32(entry + 0x04U, stageCounts[w]);
        }
    }
};

} // namespace

int main() {
    // 1. Default config (all off) arms only the one-time StageInit hook on first
    //    Update (so mid-course Super Star / Propeller Box toggles work cleanly),
    //    then performs zero reads and zero writes on every subsequent frame.
    {
        SyntheticSm3dl sim(0U);
        Sm3dlCheats cheats;
        Sm3dlCheatConfig off{};
        Require(!off.AnyEnabled(), "default cheat config must have AnyEnabled == false");
        cheats.Update(sim.Mem, off);
        Require(cheats.GetStats().SignatureMatches && cheats.GetStats().StageInitHookPatched &&
                cheats.GetStats().CoinCollectKillHookPatched &&
                sim.Mem.GetU32(Sm3dlCheats::kKnownBuilds[0].CoinCollectKillSlot) ==
                    Sm3dlCheats::kCoinCollectKillPc &&
                !cheats.HasActiveGameplayHooks(),
                "first all-off Update arms only StageInit and CoinCollectKill passive hooks");
        const uint64_t readsAfterBoot = sim.Mem.Reads;
        const uint64_t writesAfterBoot = sim.Mem.Writes;
        cheats.Update(sim.Mem, off);
        Require(sim.Mem.Reads == readsAfterBoot && sim.Mem.Writes == writesAfterBoot,
                "steady all-off Update must not read or write guest memory");
    }

    // 2. All 3 build families (EUR/JPN, USA, KOR/TWN/CHN) verify and apply all cheats cleanly.
    for (size_t build = 0U; build < Sm3dlCheats::kKnownBuilds.size(); ++build) {
        SyntheticSm3dl sim(build);
        Sm3dlCheats cheats;
        Sm3dlCheatConfig cfg{};
        cfg.InfiniteLives = true;
        cfg.FreezeTimer = true;
        cfg.ReserveItem = 3U; // Super Leaf

        cheats.Update(sim.Mem, cfg);
        Require(cheats.GetStats().SignatureMatches, "known build must match signature");
        Require(sim.Mem.GetS16(sim.FileSlot1 + 0x3EU) == 99, "infinite lives must raise 5 -> 99");
        Require(sim.Mem.GetU8(sim.FileSlot1 + 0x08U) == 3U, "reserve item must set file reserve item");
        Require(sim.Mem.GetS32(sim.SceneState + 0x08U) == 3, "reserve item must set course reserve item");
        Require(sim.Mem.GetS32(sim.SceneState + 0x18U) == 4400, "first timer observation latches 4400");

        // Simulate timer ticking down -> frozen back to 4400.
        sim.Mem.PutS32(sim.SceneState + 0x18U, 4378);
        cheats.Update(sim.Mem, cfg);
        Require(sim.Mem.GetS32(sim.SceneState + 0x18U) == 4400, "frozen timer must restore latched 4400");

        // Simulate +clock pickup raising timer -> latch rises cleanly to 6600.
        sim.Mem.PutS32(sim.SceneState + 0x18U, 6600);
        cheats.Update(sim.Mem, cfg);
        Require(sim.Mem.GetS32(sim.SceneState + 0x18U) == 6600, "clock pickup must raise latched timer");
        sim.Mem.PutS32(sim.SceneState + 0x18U, 6578);
        cheats.Update(sim.Mem, cfg);
        Require(sim.Mem.GetS32(sim.SceneState + 0x18U) == 6600, "timer stays frozen at raised 6600");

        // Lives above 99 (e.g. 250) must NOT be clamped downward.
        sim.Mem.PutS16(sim.FileSlot1 + 0x3EU, 250);
        cheats.Update(sim.Mem, cfg);
        Require(sim.Mem.GetS16(sim.FileSlot1 + 0x3EU) == 250, "infinite lives must preserve >99 lives");

        // Leaving course resets timer latch cleanly.
        sim.Mem.PutS32(sim.SceneState + 0x20U, 0);
        cheats.Update(sim.Mem, cfg);
        sim.Mem.PutS32(sim.SceneState + 0x20U, 1);
        sim.Mem.PutS32(sim.SceneState + 0x18U, 2200);
        cheats.Update(sim.Mem, cfg);
        Require(sim.Mem.GetS32(sim.SceneState + 0x18U) == 2200, "new course latches fresh timer 2200");

        // 3. Freeze + hide patches CounterTimeLimit::vtable[3], clears mRootPane +0xB7 bit 0,
        //    and restores visibility + vtable cleanly when turned off.
        {
            const auto& info = Sm3dlCheats::kKnownBuilds[build];
            sim.Mem.PutU32(info.CounterTimeLimitMovementSlot, info.LayoutActorMovementPc);

            const uint32_t kTimerActor = 0x09010000U;
            const uint32_t kLayoutKeeper = 0x09010100U;
            const uint32_t kLayout = 0x09010200U;
            const uint32_t kRootPane = 0x09010300U;
            sim.Mem.PutU32(kTimerActor, info.CounterTimeLimitVtable);
            sim.Mem.PutU32(kTimerActor + 0x18U, kLayoutKeeper);
            sim.Mem.PutU32(kLayoutKeeper + 0x0CU, kLayout);
            sim.Mem.PutU32(kLayout + 0x10U, kRootPane);
            sim.Mem.MapRange(kRootPane, 0xC0U);
            sim.Mem.PutU8(kRootPane + 0xB7U, 0x05U); // visible + other flag bit

            Sm3dlCheats timerCheats;
            Sm3dlCheatConfig hideCfg{};
            hideCfg.FreezeTimer = true;
            hideCfg.HideTimer = true;
            timerCheats.Update(sim.Mem, hideCfg);
            Require(sim.Mem.GetU32(info.CounterTimeLimitMovementSlot) == Sm3dlCheats::kTimerLayoutMovementPc,
                    "Freeze + hide must redirect CounterTimeLimit::vtable[3]");

            struct FakeState { std::array<uint32_t, 16> r{}; };
            FakeState st{};
            st.r[0] = kTimerActor;
            uint32_t next = 0U;
            Require(timerCheats.ExecuteHook(Sm3dlCheats::kTimerLayoutMovementPc, st, sim.Mem, &next) &&
                    next == info.LayoutActorMovementPc,
                    "timer hide hook tail-branches to LayoutActor::movement");
            Require(sim.Mem.GetU8(kRootPane + 0xB7U) == 0x04U,
                    "timer hide hook clears only bit 0 of mRootPane + 0xB7");

            // Turning HideTimer off restores visibility immediately and unpatches vtable.
            Sm3dlCheatConfig freezeOnlyCfg{};
            freezeOnlyCfg.FreezeTimer = true;
            freezeOnlyCfg.HideTimer = false;
            timerCheats.Update(sim.Mem, freezeOnlyCfg);
            Require(sim.Mem.GetU8(kRootPane + 0xB7U) == 0x05U,
                    "disabling HideTimer restores mRootPane + 0xB7 bit 0");
            Require(sim.Mem.GetU32(info.CounterTimeLimitMovementSlot) == info.LayoutActorMovementPc,
                    "disabling HideTimer unpatches CounterTimeLimit::vtable[3]");
        }

        // 4. Custom reserve items (Super Star = 6, Propeller Box = 7) patch vtables, build
        //    3D HUD PartsModel icons, keep ItemStockLayout persistently refilled & live-swapped,
        //    route drops cleanly, and restore all vtables on off.
        {
            const auto& info = Sm3dlCheats::kKnownBuilds[build];
            sim.Mem.PutU32(info.PartsMakeActorDeadSlot, info.PartsMakeActorDeadPc);
            sim.Mem.PutU32(info.KinokoAppearFromStockSlot, info.KinokoAppearFromStockPc);
            sim.Mem.PutU32(info.ItemStockLayoutMovementSlot, info.LayoutActorMovementPc);

            Sm3dlCheats customCheats;
            Sm3dlCheatConfig starCfg{};
            starCfg.ReserveItem = Sm3dlCheats::kReserveSuperStar;
            customCheats.Update(sim.Mem, starCfg);
            Require(sim.Mem.GetU8(sim.FileSlot1 + 0x08U) == Sm3dlCheats::kReserveMushroom,
                    "Super Star must ride native slot 1 in active file");
            Require(sim.Mem.GetS32(sim.SceneState + 0x08U) == Sm3dlCheats::kReserveMushroom,
                    "Super Star must ride native slot 1 in scene state");
            Require(sim.Mem.GetU32(info.PartsMakeActorDeadSlot) == Sm3dlCheats::kStageInitPrePc,
                    "PartsModel::makeActorDead slot must redirect to kStageInitPrePc");
            Require(sim.Mem.GetU32(info.KinokoAppearFromStockSlot) == Sm3dlCheats::kReserveDropPrePc,
                    "KinokoSuper::appearFromStock slot must redirect to kReserveDropPrePc");
            Require(sim.Mem.GetU32(info.ItemStockLayoutMovementSlot) == Sm3dlCheats::kItemStockMovementPrePc,
                    "ItemStockLayout::movement slot must redirect to kItemStockMovementPrePc");

            struct FakeState { std::array<uint32_t, 16> r{}; };
            FakeState st{};
            const uint32_t kStack = 0x0FFFF800U;
            sim.Mem.MapRange(kStack - 0x200U, 0x200U);
            const uint32_t kInitInfo = 0x09100000U;
            sim.Mem.MapRange(kInitInfo, 0x20U);
            sim.Mem.PutU32(kInitInfo + 0x04U, 0x09101000U);
            sim.Mem.PutU32(kInitInfo + 0x08U, 0x09102000U);
            sim.Mem.PutU32(kInitInfo + 0x10U, 0x09103000U);
            sim.Mem.PutU32(kInitInfo + 0x14U, 0x09104000U);

            const uint32_t kItemGen = 0x09200000U;
            const uint32_t kItemStockRaw = 0x09201008U;
            const uint32_t kProp0 = 0x09300000U;
            const uint32_t kProp1 = 0x09300200U;
            const uint32_t kKinokoRes = 0x09310000U;
            const uint32_t kStockByml = 0x09311000U;
            const uint32_t kStarIcon = 0x09320000U;
            const uint32_t kPropIcon = 0x09320200U;
            const uint32_t kPropBladesIcon = 0x09320400U;
            const uint32_t kStarPose = 0x09320600U;
            const uint32_t kPropPose = 0x09320640U;
            const uint32_t kPropBladesPose = 0x09320680U;
            sim.Mem.MapRange(kProp0, 0x80U);
            sim.Mem.MapRange(kProp1, 0x80U);
            sim.Mem.PutU32(kProp0, info.BlockPropellerVtable);
            sim.Mem.PutU32(kProp0 + 0x54U, 1U); // dead
            sim.Mem.PutU32(kProp1, info.BlockPropellerVtable);
            sim.Mem.PutU32(kProp1 + 0x54U, 1U); // dead
            sim.Mem.MapRange(kStarIcon, 0x60U);
            sim.Mem.MapRange(kPropIcon, 0x60U);
            sim.Mem.MapRange(kPropBladesIcon, 0x60U);
            sim.Mem.MapRange(kStarPose, 0x30U);
            sim.Mem.MapRange(kPropPose, 0x30U);
            sim.Mem.MapRange(kPropBladesPose, 0x30U);
            sim.Mem.PutU32(kStarIcon + 0x14U, kStarPose);
            sim.Mem.PutU32(kPropIcon + 0x14U, kPropPose);
            sim.Mem.PutU32(kPropBladesIcon + 0x14U, kPropBladesPose);
            sim.Mem.PutU32(kStarIcon + 0x28U, 0x09321000U);       // mModelKeeper != nullptr
            sim.Mem.PutU32(kPropIcon + 0x28U, 0x09322000U);       // mModelKeeper != nullptr
            sim.Mem.PutU32(kPropBladesIcon + 0x28U, 0x09323000U); // mModelKeeper != nullptr

            // Drive stage-init trampoline end-to-end (BlockPropeller pool + 2 3D HUD icons).
            st.r[13] = kStack;
            st.r[14] = info.ItemStockLayoutPartsDeadRetPc;
            st.r[4] = 0U;
            st.r[8] = kInitInfo;
            uint32_t next = 0U;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitPrePc, st, sim.Mem, &next) &&
                    next == info.PartsMakeActorDeadPc, "stage init enters original makeActorDead");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterDeadPc, st, sim.Mem, &next) &&
                    next == info.GetSceneObjPc && st.r[0] == 10U, "queries ItemGenerator (10)");
            st.r[0] = kItemGen;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterGetGenPc, st, sim.Mem, &next) &&
                    next == info.GetSceneObjPc && st.r[0] == 18U, "queries ItemStock (18)");
            st.r[0] = kItemStockRaw;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterGetStockPc, st, sim.Mem, &next) &&
                    next == info.DeclareSuperStarPc && st.r[1] == (kItemStockRaw - 8U),
                    "declares SuperStar pool owned by ItemStock");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterDeclStarPc, st, sim.Mem, &next) &&
                    next == info.OperatorNewPc && st.r[0] == Sm3dlCheats::kBlockPropellerSize,
                    "allocates first BlockPropeller");
            st.r[0] = kProp0;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterNewPropPc, st, sim.Mem, &next) &&
                    next == info.BlockPropellerCtorPc, "constructs first BlockPropeller");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterCtorPropPc, st, sim.Mem, &next) &&
                    next == info.InitActorPc, "initialises first BlockPropeller");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterInitPropPc, st, sim.Mem, &next) &&
                    next == info.OperatorNewPc, "allocates second BlockPropeller");
            st.r[0] = kProp1;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterNewPropPc, st, sim.Mem, &next) &&
                    next == info.BlockPropellerCtorPc, "constructs second BlockPropeller");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterCtorPropPc, st, sim.Mem, &next) &&
                    next == info.InitActorPc, "initialises second BlockPropeller");
            // Transitions to building 3D HUD icons.
            Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterInitPropPc, st, sim.Mem, &next) &&
                    next == info.FindOrCreateResourcePc, "finds KinokoSuper resource for icon BYML");
            st.r[0] = kKinokoRes;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterFindKinokoResPc, st, sim.Mem, &next) &&
                    next == info.TryGetBymlFromArcNamePc && st.r[0] == kKinokoRes,
                    "loads InitActor_ItemStock BYML");
            st.r[0] = kStockByml;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterGetItemStockBymlPc, st, sim.Mem, &next) &&
                    next == info.ByamlIterCtorPc && st.r[1] == kStockByml,
                    "constructs ByamlIter for InitActor_ItemStock");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterBymlIterPc, st, sim.Mem, &next) &&
                    next == info.OperatorNewPc && st.r[0] == Sm3dlCheats::kPartsModelSize,
                    "allocates SuperStar 3D HUD PartsModel");
            for (int iconIdx = 0; iconIdx < 3; ++iconIdx) {
                const uint32_t iconPtr =
                    (iconIdx == 0) ? kStarIcon : ((iconIdx == 1) ? kPropIcon : kPropBladesIcon);
                st.r[0] = iconPtr;
                Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterNewIconPc, st, sim.Mem, &next) &&
                        next == info.PartsModelCtorPc && st.r[0] == iconPtr,
                        "constructs custom icon PartsModel");
                Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterCtorIconPc, st, sim.Mem, &next) &&
                        next == info.InitActorPoseTrsvPc && st.r[0] == iconPtr,
                        "initialises custom icon pose");
                Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterPoseIconPc, st, sim.Mem, &next) &&
                        next == info.InitActorModelKeeperPc && st.r[0] == iconPtr,
                        "initialises custom icon 3D model");
                if (iconIdx == 0 || iconIdx == 2) {
                    Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterModelIconPc, st, sim.Mem, &next) &&
                            next == info.TryStartSklAnimIfExistPc && st.r[0] == iconPtr,
                            "starts skeletal animation on Super Star and Propeller blades icons");
                    Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterAnimIconPc, st, sim.Mem, &next) &&
                            next == info.RegisterExecutorPc && st.r[0] == iconPtr,
                            "registers animated custom icon in ItemStock executor");
                } else {
                    Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterModelIconPc, st, sim.Mem, &next) &&
                            next == info.RegisterExecutorPc && st.r[0] == iconPtr,
                            "registers Propeller Box icon in ItemStock executor");
                }
                Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterExecIconPc, st, sim.Mem, &next) &&
                        next == info.PartsMakeActorDeadPc && st.r[0] == iconPtr,
                        "sets custom icon dead initially");
                Require(customCheats.ExecuteHook(Sm3dlCheats::kStageInitAfterDeadIconPc, st, sim.Mem, &next),
                        "advances custom icon loop");
                if (iconIdx < 2) {
                    Require(next == info.OperatorNewPc && st.r[0] == Sm3dlCheats::kPartsModelSize,
                            "allocates next custom 3D HUD PartsModel");
                } else {
                    Require(next == info.ItemStockLayoutPartsDeadRetPc && st.r[13] == kStack,
                            "stage init restores stack and returns to ItemStockLayout::ctor");
                }
            }
            Require(customCheats.GetStats().StageCustomIconInits == 3U,
                    "all three 3D HUD icon parts must be initialised");
            Require(std::bit_cast<float>(sim.Mem.GetU32(kStarPose + 0x14U)) == -39.0F,
                    "Super Star icon pose counter-rotates Stock anim by -39 deg Y");
            Require(std::bit_cast<float>(sim.Mem.GetU32(kPropPose + 0x14U)) == 0.0F &&
                    std::bit_cast<float>(sim.Mem.GetU32(kPropPose + 0x1CU)) == 0.92F &&
                    std::bit_cast<float>(sim.Mem.GetU32(kPropBladesPose + 0x1CU)) == 0.92F,
                    "Propeller Box and blades are front-facing and scaled to 0.92");

            // Regression test (0.2.0-rc.3): Update() while inCourse == 0 during stage load
            // / course intro card must NOT wipe the newly initialised custom 3D icon parts.
            sim.Mem.PutS32(sim.SceneState + 0x20U, 0);
            customCheats.Update(sim.Mem, starCfg);
            sim.Mem.PutS32(sim.SceneState + 0x20U, 1);
            customCheats.Update(sim.Mem, starCfg);

            // Test ItemStockLayout persistent refill & live 3D Super Star / Propeller Box icon swap.
            const uint32_t kStockLayout = 0x09330000U;
            const uint32_t kNerveKeeper = 0x09330100U;
            const uint32_t kPartsArr = 0x09330200U;
            const uint32_t kMushroomParts = 0x09330300U;
            const uint32_t kLeafParts = 0x09330340U;
            sim.Mem.PutU32(kStockLayout + 0x14U, kNerveKeeper);
            sim.Mem.PutU32(kStockLayout + 0x34U, kPartsArr);
            sim.Mem.PutU32(kStockLayout + 0x38U, kMushroomParts); // currently showing Mushroom
            sim.Mem.PutU32(kNerveKeeper + 0x04U, info.ItemStockNrvWait);
            sim.Mem.PutU32(kNerveKeeper + 0x08U, 0U);
            sim.Mem.PutU32(kPartsArr + 0x00U, kMushroomParts);
            sim.Mem.PutU32(kPartsArr + 0x08U, kLeafParts);

            st.r[0] = kStockLayout;
            st.r[13] = kStack;
            st.r[14] = 0x00222222U;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                    next == info.ItemStockLayoutSetItemPc && st.r[0] == kStockLayout && st.r[1] == 1U,
                    "live Super Star icon swap calls ItemStockLayout::setItem");
            Require(sim.Mem.GetU32(kPartsArr) == kStarIcon,
                    "slot 0 temporarily holds 3D Super Star icon during setItem");
            sim.Mem.PutU32(kStockLayout + 0x38U, sim.Mem.GetU32(kPartsArr)); // simulate setItem
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockAfterSetItemPc, st, sim.Mem, &next) &&
                    next == info.LayoutActorMovementPc && st.r[13] == kStack && st.r[14] == 0x00222222U,
                    "after setItem restores stack and tail-branches to LayoutActor::movement");
            Require(sim.Mem.GetU32(kPartsArr) == kMushroomParts,
                    "slot 0 is immediately restored back to native KinokoSuper");
            // When already displaying kStarIcon in NrvWait, no redundant setItem call.
            st.r[0] = kStockLayout;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                    next == info.LayoutActorMovementPc,
                    "steady NrvWait with matching icon skips setItem");
            // After using reserve item (NrvNoItem), immediately refills continuously!
            sim.Mem.PutU32(kNerveKeeper + 0x04U, info.ItemStockNrvNoItem);
            st.r[0] = kStockLayout;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                    next == info.ItemStockLayoutSetItemPc && sim.Mem.GetU32(kPartsArr) == kStarIcon,
                    "NrvNoItem triggers continuous persistent refill with Super Star icon");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockAfterSetItemPc, st, sim.Mem, &next) &&
                    next == info.LayoutActorMovementPc && sim.Mem.GetU32(kPartsArr) == kMushroomParts,
                    "persistent refill cleans up slot 0 cleanly");

            // Drop Super Star (forward pop-up via ItemGenerator::tryGetSuperStar + vtable[2]).
            const uint32_t kStarActor = 0x09340000U;
            const uint32_t kPosAddr = 0x09400000U;
            const uint32_t kQuatAddr = 0x09400020U;
            sim.Mem.PutU32(kPosAddr + 0U, std::bit_cast<uint32_t>(10.0F));
            sim.Mem.PutU32(kPosAddr + 4U, std::bit_cast<uint32_t>(200.0F));
            sim.Mem.PutU32(kPosAddr + 8U, std::bit_cast<uint32_t>(30.0F));
            // Identity quaternion -> +Z forward (0, 0, 1).
            sim.Mem.PutU32(kQuatAddr + 0U, std::bit_cast<uint32_t>(0.0F));
            sim.Mem.PutU32(kQuatAddr + 4U, std::bit_cast<uint32_t>(0.0F));
            sim.Mem.PutU32(kQuatAddr + 8U, std::bit_cast<uint32_t>(0.0F));
            sim.Mem.PutU32(kQuatAddr + 12U, std::bit_cast<uint32_t>(1.0F));

            st.r[13] = kStack;
            st.r[14] = info.UseStockItemAfterMushroomPc;
            st.r[1] = kPosAddr;
            st.r[2] = kQuatAddr;
            st.r[5] = kItemStockRaw - 8U;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropPrePc, st, sim.Mem, &next) &&
                    next == info.GetSceneObjPc && st.r[0] == 10U,
                    "Super Star drop queries ItemGenerator (10)");
            st.r[0] = kItemGen;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterGetStarGenPc, st, sim.Mem, &next) &&
                    next == info.TryGetSuperStarPc && st.r[0] == kItemGen && st.r[1] == (kItemStockRaw - 8U),
                    "Super Star drop calls ItemGenerator::tryGetSuperStar");
            st.r[0] = kStarActor;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterTryGetStarPc, st, sim.Mem, &next) &&
                    next == info.SuperStarAppearForwardPc && st.r[0] == (kStarActor + 0x60U) &&
                    st.r[1] == kPosAddr && st.r[2] == kQuatAddr,
                    "Super Star drop launches forward via SuperStar::ItemActor::vtable[2]");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropPostPc, st, sim.Mem, &next) &&
                    next == info.UseStockItemAfterMushroomPc && st.r[13] == kStack,
                    "Super Star drop restores stack and returns");

            // Switch to Propeller Box: HUD swaps live to 3D Propeller Box icon, and drop throws it forward.
            Sm3dlCheatConfig propCfg{};
            propCfg.ReserveItem = Sm3dlCheats::kReservePropellerBox;
            customCheats.Update(sim.Mem, propCfg);
            sim.Mem.PutU32(kNerveKeeper + 0x04U, info.ItemStockNrvWait);
            st.r[0] = kStockLayout;
            st.r[13] = kStack;
            st.r[14] = 0x00222222U;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                    next == info.ItemStockLayoutSetItemPc && sim.Mem.GetU32(kPartsArr) == kPropIcon,
                    "switching to Propeller Box swaps live to 3D Propeller Box icon");
            sim.Mem.PutU32(kStockLayout + 0x38U, kPropIcon);
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockAfterSetItemPc, st, sim.Mem, &next) &&
                    sim.Mem.GetU32(kPartsArr) == kMushroomParts,
                    "Propeller Box icon swap restores slot 0");
            // Next movement tick brings the companion propeller blades icon alive.
            st.r[0] = kStockLayout;
            st.r[13] = kStack;
            st.r[14] = 0x00222222U;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                    next == info.PartsMakeActorAlivePc && st.r[0] == kPropBladesIcon,
                    "Propeller Box icon brings companion blades alive");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockAfterBladesPc, st, sim.Mem, &next) &&
                    next == info.LayoutActorMovementPc && st.r[13] == kStack,
                    "after blades alive restores stack and enters LayoutActor::movement");

            const uint32_t kPropVel = 0x09500500U;
            const uint32_t kProp0Collider = 0x09500600U;
            const uint32_t kProp0Nk = 0x09500580U;
            sim.Mem.MapRange(kPropVel, 0x10U);
            sim.Mem.MapRange(kProp0Collider, 0x200U);
            sim.Mem.MapRange(kProp0Nk, 0x20U);
            sim.Mem.PutU32(kProp0 + 0x20U, kProp0Collider);
            sim.Mem.PutU32(kProp0 + 0x2CU, kProp0Nk);
            sim.Mem.PutU32(kProp0 + 0x58U, 0U);
            sim.Mem.PutU32(kProp0 + 0x60U, 0U);
            sim.Mem.PutU32(kProp0Collider + 0xC0U, std::bit_cast<uint32_t>(-1.0F));
            sim.Mem.PutU32(kProp0Collider + 0x14CU, std::bit_cast<uint32_t>(-1.0F));
            sim.Mem.PutU32(kProp0Collider + 0x1D8U, std::bit_cast<uint32_t>(-1.0F));
            sim.Mem.PutU32(kProp0Nk + 0x04U, info.BlockPropellerNrvAppear);
            sim.Mem.PutU32(kProp0Nk + 0x08U, 0U);
            sim.Mem.PutU32(kProp0Nk + 0x0CU, 0U);

            st.r[13] = kStack;
            st.r[14] = info.UseStockItemAfterMushroomPc;
            st.r[1] = kPosAddr;
            st.r[2] = kQuatAddr;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropPrePc, st, sim.Mem, &next) &&
                    next == info.SetTransPc && st.r[0] == kProp0 &&
                    std::bit_cast<float>(sim.Mem.GetU32(st.r[1] + 8U)) > 30.0F,
                    "Propeller drop positions ready BlockPropeller ahead of Mario");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterSetTransPc, st, sim.Mem, &next) &&
                    next == info.BlockPropellerAppearPc && st.r[0] == kProp0 &&
                    st.r[14] == Sm3dlCheats::kReserveDropAfterPropAppearPc,
                    "Propeller drop calls BlockPropeller::appear");
            sim.Mem.PutU32(kProp0 + 0x54U, 0U); // now alive
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterPropAppearPc, st, sim.Mem, &next) &&
                    next == info.InvalidateCollisionPartsPc && st.r[0] == kProp0 &&
                    st.r[1] == info.WaitCollisionStr &&
                    st.r[14] == Sm3dlCheats::kReserveDropAfterPropInvColPc &&
                    sim.Mem.GetU32(kProp0Nk + 0x08U) == info.BlockPropellerNrvWait,
                    "Propeller drop skips NrvAppear straight to upright NrvWait and disables Wait cube wall");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterPropInvColPc, st, sim.Mem, &next) &&
                    next == info.OnCollidePc && st.r[0] == kProp0 &&
                    st.r[14] == Sm3dlCheats::kReserveDropAfterPropOnCollidePc,
                    "Propeller drop enables stage collision after invalidating Wait cube");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterPropOnCollidePc, st, sim.Mem, &next) &&
                    next == info.GetVelocityPtrPc && st.r[0] == kProp0 &&
                    st.r[14] == Sm3dlCheats::kReserveDropAfterPropVelPtrPc,
                    "Propeller drop queries velocity pointer after enabling collision");
            st.r[0] = kPropVel;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterPropVelPtrPc, st, sim.Mem, &next) &&
                    next == info.UseStockItemAfterMushroomPc && st.r[13] == kStack &&
                    std::bit_cast<float>(sim.Mem.GetU32(kPropVel + 4U)) == 10.5F &&
                    std::bit_cast<float>(sim.Mem.GetU32(kPropVel + 8U)) == 7.5F,
                    "Propeller drop applies forward + upward throw velocity and returns cleanly");

            // While airborne in NrvWait, UpdateInFlightPropellers applies gravity each tick;
            // once Collider reports ground contact while descending, velocity zeroes and collision rests.
            sim.Mem.PutU32(kProp0Nk + 0x04U, info.BlockPropellerNrvWait);
            sim.Mem.PutU32(kProp0Nk + 0x08U, 0U);
            for (int tick = 0; tick < 8; ++tick) {
                st.r[0] = kStockLayout;
                st.r[13] = kStack;
                st.r[14] = 0x00222222U;
                Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                        next == info.LayoutActorMovementPc, "in-flight movement tick succeeds");
            }
            Require(std::bit_cast<float>(sim.Mem.GetU32(kPropVel + 4U)) < 0.0F,
                    "airborne Propeller Box arcs downward under gravity");
            // Land on ground -> velocity zeroes cleanly and mIsNoCollide restores to resting 1.
            sim.Mem.PutU32(kProp0Collider + 0xC0U, std::bit_cast<uint32_t>(0.0F));
            st.r[0] = kStockLayout;
            st.r[13] = kStack;
            st.r[14] = 0x00222222U;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                    next == info.LayoutActorMovementPc &&
                    sim.Mem.GetU32(kPropVel + 4U) == 0U && sim.Mem.GetU32(kPropVel + 8U) == 0U &&
                    (sim.Mem.GetU32(kProp0 + 0x58U) & 0x00FF0000U) == 0x00010000U,
                    "landed Propeller Box zeroes velocity and rests upright in NrvWait");

            // Walking into the landed custom Propeller Box translates player touch to HitUpperPunch (3);
            // native stage BlockPropeller actors remain untouched.
            const uint32_t kPlayerSensor = 0x09500900U;
            const uint32_t kPropSensor = 0x09500940U;
            sim.Mem.PutU32(kPlayerSensor + 0x04U, 1U); // player HitSensor type
            st.r[0] = kProp0;
            st.r[1] = kPropSensor;
            st.r[2] = kPlayerSensor;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kPropellerAttackSensorPc, st, sim.Mem, &next) &&
                    next == info.BlockPropellerReceiveMsgPc && st.r[1] == 3U &&
                    st.r[2] == kPlayerSensor && st.r[3] == kPropSensor,
                    "custom thrown Propeller Box equips when Mario walks into it");
            st.r[0] = 0x09599900U; // native stage BlockPropeller
            st.r[1] = kPropSensor;
            st.r[2] = kPlayerSensor;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kPropellerAttackSensorPc, st, sim.Mem, &next) &&
                    next == info.BlockPropellerAttackSensorPc,
                    "native stage BlockPropeller attackSensor passes straight through untouched");

            // Turning Reserve item OFF while Propeller Box is still sitting in the slot keeps
            // it latched so using it still throws the shown Propeller Box once (not a Mushroom),
            // hides the companion blades immediately on NrvUseItem, never refills, and restores
            // all original vtable entries once consumed.
            sim.Mem.PutU32(kProp0 + 0x54U, 1U); // ready again
            Sm3dlCheatConfig offCfg{};
            customCheats.Update(sim.Mem, offCfg);
            Require(sim.Mem.GetU32(info.KinokoAppearFromStockSlot) == Sm3dlCheats::kReserveDropPrePc &&
                    sim.Mem.GetU32(info.ItemStockLayoutMovementSlot) == Sm3dlCheats::kItemStockMovementPrePc,
                    "turning Reserve item off keeps drop + HUD hooks armed while custom item is stored");
            // While still in NrvWait with live Propeller Box, blades remain alive.
            st.r[0] = kStockLayout;
            st.r[13] = kStack;
            st.r[14] = 0x00222222U;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                    next == info.LayoutActorMovementPc,
                    "stored Propeller Box keeps blades alive in NrvWait even after cheat toggled off");
            // Using the stored Propeller Box after toggle-off still throws a Propeller Box forward!
            st.r[13] = kStack;
            st.r[14] = info.UseStockItemAfterMushroomPc;
            st.r[1] = kPosAddr;
            st.r[2] = kQuatAddr;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropPrePc, st, sim.Mem, &next) &&
                    next == info.SetTransPc && st.r[0] == kProp0,
                    "stored Propeller Box still throws BlockPropeller once after cheat toggled off");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterSetTransPc, st, sim.Mem, &next) &&
                    next == info.BlockPropellerAppearPc, "latched Propeller Box calls appear");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterPropAppearPc, st, sim.Mem, &next) &&
                    next == info.InvalidateCollisionPartsPc, "latched Propeller Box invalidates Wait collision");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterPropInvColPc, st, sim.Mem, &next) &&
                    next == info.OnCollidePc, "latched Propeller Box enables collision");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterPropOnCollidePc, st, sim.Mem, &next) &&
                    next == info.GetVelocityPtrPc, "latched Propeller Box queries velocity pointer");
            st.r[0] = kPropVel;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterPropVelPtrPc, st, sim.Mem, &next) &&
                    next == info.UseStockItemAfterMushroomPc && st.r[13] == kStack,
                    "latched Propeller Box throw returns cleanly");
            // On NrvUseItem (ItemStockNrvWait + 4), blades vanish immediately before NrvNoItem; mark box dead so flight ends.
            sim.Mem.PutU32(kProp0 + 0x54U, 1U); // dead / consumed
            sim.Mem.PutU32(kNerveKeeper + 0x04U, info.ItemStockNrvWait + 4U);
            st.r[0] = kStockLayout;
            st.r[13] = kStack;
            st.r[14] = 0x00222222U;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                    next == info.PartsMakeActorDeadPc && st.r[0] == kPropBladesIcon,
                    "Propeller blades hide immediately on NrvUseItem when box is dropped");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockAfterBladesPc, st, sim.Mem, &next) &&
                    next == info.LayoutActorMovementPc,
                    "blades hide finishes cleanly");
            // Next Update restores every gameplay vtable entry and returns HasActiveGameplayHooks to false.
            customCheats.Update(sim.Mem, offCfg);
            Require(!customCheats.HasActiveGameplayHooks() &&
                    sim.Mem.GetU32(info.PartsMakeActorDeadSlot) == Sm3dlCheats::kStageInitPrePc &&
                    sim.Mem.GetU32(info.KinokoAppearFromStockSlot) == info.KinokoAppearFromStockPc &&
                    sim.Mem.GetU32(info.ItemStockLayoutMovementSlot) == info.LayoutActorMovementPc,
                    "once stored custom item is dropped and blades hidden, all gameplay vtables restore cleanly");

            // 4b. Mid-course toggle (entered course with Reserve item = off, then enabled Propeller Box
            //     via L3+R3 mid-course): StageInit hook ran at stage entry even with Reserve item off!
            {
                Sm3dlCheats midCourseCheats;
                Sm3dlCheatConfig midOffCfg{};
                midCourseCheats.Update(sim.Mem, midOffCfg);
                Require(midCourseCheats.GetStats().StageInitHookPatched,
                        "StageInit hook must be armed even when entering course with Reserve item off");
                st.r[4] = 0U;
                st.r[8] = 0x09100000U;
                st.r[13] = kStack;
                st.r[14] = info.ItemStockLayoutPartsDeadRetPc;
                Require(midCourseCheats.ExecuteHook(Sm3dlCheats::kStageInitPrePc, st, sim.Mem, &next) &&
                        next == info.PartsMakeActorDeadPc && st.r[14] == Sm3dlCheats::kStageInitAfterDeadPc,
                        "StageInit pre-builds custom item pools even when Reserve item starts off");
            }
        }
    }

    // 5. Unknown build fails signature check and never writes guest memory.
    {
        FakeMemory unknown;
        unknown.PutU32(Sm3dlCheats::kAppGlobalPtr, 0x08100000U);
        Sm3dlCheats cheats;
        Sm3dlCheatConfig cfg{};
        cfg.InfiniteLives = true;
        cheats.Update(unknown, cfg);
        Require(cheats.GetStats().SignatureChecked && !cheats.GetStats().SignatureMatches,
                "unknown build must fail signature match");
        Require(unknown.Writes == 0U, "unknown build must never be written");
    }

    // 6. TitleCheatsProvider bridge exposes 6 rows (Always show coins under Display,
    //    Analog movement under Controls, + 4 cheats).
    {
        const auto provider = MakeSm3dlCheatsProvider();
        Require(provider.Rows.size() == 6U && provider.OnSettingChanged != nullptr &&
                provider.ShouldUpdate != nullptr && provider.Update != nullptr &&
                provider.HandlesPc != nullptr && provider.ExecuteHook != nullptr &&
                provider.RepeatStarMedalEvent != nullptr &&
                provider.CurrentStageName != nullptr,
                "SM3DL cheats provider must expose 6 rows and hooks");
        Require(provider.Rows[0].Key == "always_show_coins" &&
                provider.Rows[0].Category == "Display",
                "Always show coins must be registered under Display");
        Require(provider.Rows[1].Key == "analog_movement" &&
                provider.Rows[1].Category == "Controls" &&
                provider.Rows[1].Options.size() == 2U &&
                provider.Rows[1].Options[0].Name == "8-way (Original)" &&
                provider.Rows[1].Options[1].Name == "Full 360",
                "Analog movement must be registered under Controls");
        Require(provider.Rows[3].Key == "cheat_freeze_timer" &&
                provider.Rows[3].Options.size() == 3U &&
                provider.Rows[3].Options[2].Name == "Freeze + hide",
                "Freeze timer row must expose off / Freeze / Freeze + hide");
        Require(provider.Rows[4].Key == "cheat_reserve_item" &&
                provider.Rows[4].Options.size() == 9U &&
                provider.Rows[4].Options[6].Name == "Super Star" &&
                provider.Rows[4].Options[6].FileValue == std::string_view("6") &&
                provider.Rows[4].Options[7].Name == "Propeller Box" &&
                provider.Rows[4].Options[7].FileValue == std::string_view("7") &&
                provider.Rows[4].Options[8].Name == "P-Wing" &&
                provider.Rows[4].Options[8].FileValue == std::string_view("8"),
                "Reserve item row must preserve 6=Super Star, 7=Propeller Box and append 8=P-Wing");
        Require(provider.Rows[5].Key == "cheat_invincible" &&
                provider.Rows[5].File == "cheat_invincible" &&
                provider.Rows[5].EnvVar == "SM3DL_CHEAT_INVINCIBLE" &&
                provider.Rows[5].Label == "Invincible" &&
                provider.Rows[5].Options.empty() &&
                provider.Rows[5].Category.empty(),
                "Invincible row must be registered under Cheats with expected metadata");
        provider.NoteStateRestored();
        provider.OnSettingChanged("always_show_coins", 0);
        provider.OnSettingChanged("analog_movement", 0);
        provider.OnSettingChanged("cheat_inf_lives", 0);
        provider.OnSettingChanged("cheat_freeze_timer", 0);
        provider.OnSettingChanged("cheat_reserve_item", 0);
        provider.OnSettingChanged("cheat_invincible", 0);
        Require(provider.ShouldUpdate(), "provider runs once on boot to arm StageInit hook");

        SyntheticSm3dl sim(0U);
        sim.Mem.PutU32(0x003B7A68U, 0x00369C9CU); // CoinCounter NrvWait
        sim.Mem.PutU32(0x003B7A78U, 0x00369C3CU); // CoinCounter NrvAppear
        sim.Mem.PutU32(0x003B7A88U, 0x00369BB0U); // CoinCounter NrvHide
        constexpr uint32_t kCoinCtrl = 0x11005000U;
        sim.Mem.PutU32(kCoinCtrl, 0x003CE660U); // CoinCounterController vtable
        StarboardCtr::TitleCheatMemory mem{};
        mem.Context = &sim.Mem;
        mem.IsMappedFn = [](void* c, uint32_t a, size_t s) noexcept {
            return static_cast<FakeMemory*>(c)->IsMapped(a, s);
        };
        mem.Read8Fn = [](void* c, uint32_t a, uint8_t* o) noexcept {
            return static_cast<FakeMemory*>(c)->Read8(a, o);
        };
        mem.Read16Fn = [](void* c, uint32_t a, uint16_t* o) noexcept {
            return static_cast<FakeMemory*>(c)->Read16(a, o);
        };
        mem.Read32Fn = [](void* c, uint32_t a, uint32_t* o) noexcept {
            return static_cast<FakeMemory*>(c)->Read32(a, o);
        };
        mem.Write8Fn = [](void* c, uint32_t a, uint8_t v) noexcept {
            return static_cast<FakeMemory*>(c)->Write8(a, v);
        };
        mem.Write16Fn = [](void* c, uint32_t a, uint16_t v) noexcept {
            return static_cast<FakeMemory*>(c)->Write16(a, v);
        };
        mem.Write32Fn = [](void* c, uint32_t a, uint32_t v) noexcept {
            return static_cast<FakeMemory*>(c)->Write32(a, v);
        };
        mem.WriteHostBytesFn = [](void* c, uint32_t a, std::span<const uint8_t> b) noexcept {
            return static_cast<FakeMemory*>(c)->WriteHostBytes(a, b);
        };

        provider.OnSettingChanged("cheat_inf_lives", 1);
        Require(provider.ShouldUpdate(), "enabling Infinite lives activates provider");
        provider.Update(mem);
        Require(sim.Mem.GetS16(sim.FileSlot1 + 0x3EU) == Sm3dlCheats::kMinInfiniteLives,
                "provider Update() applies Infinite lives through TitleCheatMemory");
        provider.OnSettingChanged("cheat_inf_lives", 0);
        provider.ResetIdleState();
        Require(!provider.ShouldUpdate(), "disabling Infinite lives returns provider to idle");

        // Opt-in Always show coins: patches the 3 CoinCounterController nerve slots,
        // wakes CounterCoin when hidden via NerveKeeper->mParent, keeps it visible in
        // NrvWait without entering NrvForceShow, and restores original pointers when off.
        constexpr uint32_t kCoinNk = 0x11005100U;
        constexpr uint32_t kCounterCoin = 0x11005200U;
        constexpr uint32_t kCounterCoinNk = 0x11005300U;
        sim.Mem.PutU32(kCoinCtrl + 0x08U, kCounterCoin);
        sim.Mem.PutU32(kCoinNk + 0x00U, kCoinCtrl);
        sim.Mem.PutU32(kCoinNk + 0x04U, 0x003F17C8U); // CoinCounterNrvHide
        sim.Mem.PutU32(kCoinNk + 0x08U, 0U);
        sim.Mem.PutU32(kCounterCoin + 0x14U, kCounterCoinNk);
        sim.Mem.PutU32(kCounterCoinNk + 0x04U, 0x003F17BCU); // CounterCoin NrvWaitHide
        sim.Mem.PutU32(kCounterCoinNk + 0x08U, 0U);

        provider.OnSettingChanged("always_show_coins", 1);
        Require(provider.ShouldUpdate(), "enabling Always show coins activates provider");
        provider.Update(mem);
        Require(sim.Mem.GetU32(0x003B7A68U) == Sm3dlCheats::kCoinCounterKeepAlivePc &&
                sim.Mem.GetU32(0x003B7A78U) == Sm3dlCheats::kCoinCounterKeepAlivePc &&
                sim.Mem.GetU32(0x003B7A88U) == Sm3dlCheats::kCoinCounterKeepAlivePc,
                "Always show coins must patch Appear/Wait/Hide nerve slots");
        std::array<uint32_t, 16> regs{};
        regs[1] = kCoinNk;
        regs[14] = 0x00280123U;
        StarboardCtr::TitleCheatGuestState gs{regs.data()};
        uint32_t nextPc = 0U;
        Require(provider.HandlesPc(Sm3dlCheats::kCoinCounterKeepAlivePc) &&
                provider.ExecuteHook(Sm3dlCheats::kCoinCounterKeepAlivePc, gs, mem, &nextPc) &&
                regs[0] == kCounterCoin && nextPc == 0x0012B924U &&
                sim.Mem.GetU32(kCoinNk + 0x08U) == 0x003F17C4U,
                "NrvHide hook must schedule NrvWait and tail-call CounterCoin::appear");

        // Once visible in NrvWait, hook simply returns via lr so auto-hide is suppressed
        // while staying ready to revert immediately when the setting is turned off.
        sim.Mem.PutU32(kCoinNk + 0x04U, 0x003F17C4U); // CoinCounterNrvWait
        sim.Mem.PutU32(kCoinNk + 0x08U, 0U);
        sim.Mem.PutU32(kCounterCoinNk + 0x04U, 0x003F17B0U); // CounterCoin NrvAppear/visible
        regs[0] = 0U;
        nextPc = 0U;
        Require(provider.ExecuteHook(Sm3dlCheats::kCoinCounterKeepAlivePc, gs, mem, &nextPc) &&
                nextPc == 0x00280123U,
                "NrvWait hook must keep CounterCoin visible by returning to lr");

        provider.OnSettingChanged("always_show_coins", 0);
        provider.Update(mem);
        Require(sim.Mem.GetU32(0x003B7A68U) == 0x00369C9CU &&
                sim.Mem.GetU32(0x003B7A78U) == 0x00369C3CU &&
                sim.Mem.GetU32(0x003B7A88U) == 0x00369BB0U &&
                !provider.ShouldUpdate(),
                "disabling Always show coins must restore original nerve slots and go idle");

        // Savestate restore (F8) with HideTimer off must re-arm TimerLayoutHookPatched
        // briefly so a timer hidden inside the savestate is forced visible again.
        constexpr uint32_t kTimerActor = 0x11006000U;
        constexpr uint32_t kTimerKeeper = 0x11006100U;
        constexpr uint32_t kTimerLayout = 0x11006200U;
        constexpr uint32_t kTimerRootPane = 0x11006300U;
        sim.Mem.MapRange(kTimerActor, 0x40U);
        sim.Mem.MapRange(kTimerKeeper, 0x20U);
        sim.Mem.MapRange(kTimerLayout, 0x20U);
        sim.Mem.MapRange(kTimerRootPane, 0xC0U);
        sim.Mem.PutU32(kTimerActor, 0x003CCB10U);
        sim.Mem.PutU32(kTimerActor + 0x18U, kTimerKeeper);
        sim.Mem.PutU32(kTimerKeeper + 0x0CU, kTimerLayout);
        sim.Mem.PutU32(kTimerLayout + 0x10U, kTimerRootPane);
        sim.Mem.Write8(kTimerRootPane + 0xB7U, 0U); // hidden inside savestate
        provider.NoteStateRestored();
        Require(provider.ShouldUpdate(), "NoteStateRestored must keep provider active to re-show hidden timer");
        provider.Update(mem);
        Require(sim.Mem.GetU32(0x003CCB1CU) == Sm3dlCheats::kTimerLayoutMovementPc,
                "NoteStateRestored must arm timer movement hook to restore visibility");
        regs = {};
        regs[0] = kTimerActor;
        nextPc = 0U;
        Require(provider.ExecuteHook(Sm3dlCheats::kTimerLayoutMovementPc, gs, mem, &nextPc) &&
                nextPc == 0x001BE04CU,
                "timer movement hook restores visibility and forwards to LayoutActor::movement");
        uint8_t visFlag = 0U;
        Require(sim.Mem.Read8(kTimerRootPane + 0xB7U, &visFlag) && (visFlag & 1U) == 1U,
                "hidden timer from savestate must be re-shown on first movement tick");
        provider.Update(mem);
        Require(sim.Mem.GetU32(0x003CCB1CU) == 0x001BE04CU && !provider.ShouldUpdate(),
                "timer movement hook must disarm and return idle once visibility is restored");

        // Regression: enabling Reserve Propeller Box, turning Reserve item off
        // mid-course, and then exiting the course (inCourse 1 -> 0) must still run stage
        // cleanup so BlockPropeller/ItemStockLayout vtables are restored and Update() goes idle.
        const auto& b0 = Sm3dlCheats::kKnownBuilds[0];
        sim.Mem.PutS32(sim.SceneState + 0x20U, 1);
        provider.OnSettingChanged("cheat_reserve_item", 7); // Propeller Box
        provider.Update(mem);
        Require(sim.Mem.GetU32(b0.ItemStockLayoutMovementSlot) == Sm3dlCheats::kItemStockMovementPrePc,
                "Propeller Box in course must arm ItemStockLayout movement hook");
        provider.OnSettingChanged("cheat_reserve_item", 0);
        provider.Update(mem); // Still inCourse == 1 (Reserve latch stays active until course exit)
        sim.Mem.PutS32(sim.SceneState + 0x20U, 0);
        provider.Update(mem); // inCourse 1 -> 0 cleanup
        Require(sim.Mem.GetU32(b0.ItemStockLayoutMovementSlot) == b0.LayoutActorMovementPc &&
                sim.Mem.GetU32(b0.BlockPropellerAttackSensorSlot) == b0.BlockPropellerAttackSensorPc &&
                sim.Mem.GetU32(b0.KinokoAppearFromStockSlot) == b0.KinokoAppearFromStockPc &&
                !provider.ShouldUpdate(),
                "exiting course after disabling Reserve item must unpatch vtables and return idle");

        // Invincible toggle via TitleCheatsProvider: patches 0x003D095C, handles hook,
        // restores original PC when disabled, and returns provider to idle.
        provider.OnSettingChanged("cheat_invincible", 1);
        Require(provider.ShouldUpdate(), "enabling Invincible activates provider");
        provider.Update(mem);
        Require(sim.Mem.GetU32(b0.PlayerNoDamageIsNoDamageSlot) ==
                    Sm3dlCheats::kHookPlayerNoDamageIsNoDamagePc &&
                provider.HandlesPc(Sm3dlCheats::kHookPlayerNoDamageIsNoDamagePc),
                "provider Invincible toggle must patch PlayerNoDamage::vtable[7]");
        regs = {};
        regs[0] = 0x09123450U;
        regs[14] = 0x00190040U;
        nextPc = 0U;
        Require(provider.ExecuteHook(Sm3dlCheats::kHookPlayerNoDamageIsNoDamagePc, gs, mem, &nextPc) &&
                regs[0] == 1U && nextPc == 0x00190040U,
                "provider Invincible hook must return r0=1 to damage caller");
        provider.OnSettingChanged("cheat_invincible", 0);
        provider.Update(mem);
        Require(sim.Mem.GetU32(b0.PlayerNoDamageIsNoDamageSlot) ==
                    b0.PlayerNoDamageIsNoDamageOrigPc &&
                !provider.ShouldUpdate(),
                "disabling Invincible must unpatch PlayerNoDamage::vtable[7] and go idle");

        // OnSettingChanged("cheat_reserve_item", ...) preserves 6=Super Star,
        // 7=Propeller Box, accepts 8=P-Wing (writing native ID 6 without arming drop
        // hook), and clamps values above kMaxReserveItem to 8 and below 0 to 0.
        sim.Mem.PutS32(sim.SceneState + 0x20U, 1);
        provider.OnSettingChanged("cheat_reserve_item", 6);
        provider.Update(mem);
        Require(sim.Mem.GetU8(sim.FileSlot1 + 0x08U) == Sm3dlCheats::kReserveMushroom &&
                sim.Mem.GetS32(sim.SceneState + 0x08U) == Sm3dlCheats::kReserveMushroom &&
                sim.Mem.GetU32(b0.KinokoAppearFromStockSlot) == Sm3dlCheats::kReserveDropPrePc,
                "provider Reserve item 6 must remain Super Star on native slot 1");
        provider.OnSettingChanged("cheat_reserve_item", 7);
        provider.Update(mem);
        Require(sim.Mem.GetU8(sim.FileSlot1 + 0x08U) == Sm3dlCheats::kReserveMushroom &&
                sim.Mem.GetS32(sim.SceneState + 0x08U) == Sm3dlCheats::kReserveMushroom &&
                sim.Mem.GetU32(b0.KinokoAppearFromStockSlot) == Sm3dlCheats::kReserveDropPrePc,
                "provider Reserve item 7 must remain Propeller Box on native slot 1");
        provider.OnSettingChanged("cheat_reserve_item", 8);
        provider.Update(mem);
        Require(sim.Mem.GetU8(sim.FileSlot1 + 0x08U) == Sm3dlCheats::kNativePatapataWing &&
                sim.Mem.GetS32(sim.SceneState + 0x08U) == Sm3dlCheats::kNativePatapataWing &&
                sim.Mem.GetU32(b0.KinokoAppearFromStockSlot) == b0.KinokoAppearFromStockPc,
                "provider Reserve item 8 (P-Wing) must write native ID 6 without arming drop hook");
        sim.Mem.PutU8(sim.FileSlot1 + 0x08U, 0U);
        sim.Mem.PutS32(sim.SceneState + 0x08U, 0);
        provider.OnSettingChanged("cheat_reserve_item", 99);
        provider.Update(mem);
        Require(sim.Mem.GetU8(sim.FileSlot1 + 0x08U) == Sm3dlCheats::kNativePatapataWing &&
                sim.Mem.GetS32(sim.SceneState + 0x08U) == Sm3dlCheats::kNativePatapataWing,
                "provider Reserve item above kMaxReserveItem must clamp to 8 (P-Wing)");
        provider.OnSettingChanged("cheat_reserve_item", -5);
        provider.Update(mem);
        Require(!provider.ShouldUpdate() &&
                sim.Mem.GetU32(b0.ItemStockLayoutMovementSlot) == b0.LayoutActorMovementPc,
                "provider Reserve item below 0 must clamp to 0 (off) and return idle");

        // Low-frequency passive stage polling while all cheats are off: stays idle for
        // 14 ticks, wakes once on the 15th idle tick to observe stage transitions with
        // zero writes, then returns immediately to idle.
        constexpr std::array<uint32_t, 2> kSmallWorlds{6U, 6U};
        sim.InstallWorldList(kSmallWorlds);
        constexpr uint32_t kStageStr = 0x09610000U;
        sim.Mem.PutCString(kStageStr, "GrassStage");
        sim.Mem.PutU32(sim.SceneState + 0x20U, kStageStr);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 0);
        const uint64_t writesBeforeIdlePoll = sim.Mem.Writes;
        for (uint32_t tick = 0U; tick + 1U < Sm3dlCheats::kStagePollIntervalTicks; ++tick) {
            provider.ResetIdleState();
            Require(!provider.ShouldUpdate(), "provider must remain idle between stage polls");
        }
        provider.ResetIdleState();
        Require(provider.ShouldUpdate(), "15th idle tick must trigger passive stage poll");
        provider.Update(mem);
        Require(!provider.ShouldUpdate() && sim.Mem.Writes == writesBeforeIdlePoll,
                "passive stage poll must perform zero guest writes and return to idle");
        Require(provider.CurrentStageName() != nullptr &&
                std::string_view(provider.CurrentStageName()) == "GrassStage",
                "provider CurrentStageName must reflect observed stage name");

        // Provider RepeatStarMedalEvent bridge + monotonic preservation on NoteStateRestored.
        constexpr uint32_t kProvCoinActor = 0x09612000U;
        sim.Mem.PutU32(kProvCoinActor + 0x84U, 2U); // mCoinId = 2
        sim.Mem.PutU8(sim.SceneState + 0x0FU + 2U, 1U); // alreadyGot = 1
        const uint64_t evBeforeProv = provider.RepeatStarMedalEvent();
        regs = {};
        regs[0] = kProvCoinActor;
        regs[14] = b0.CoinCollectReceiveMsgKillRetPc;
        nextPc = 0U;
        Require(provider.HandlesPc(Sm3dlCheats::kCoinCollectKillPc) &&
                provider.ExecuteHook(Sm3dlCheats::kCoinCollectKillPc, gs, mem, &nextPc) &&
                nextPc == b0.CoinCollectKillOrigPc,
                "provider CoinCollectKill hook must tail-branch to CoinCollect::kill");
        const uint64_t evAfterProv = provider.RepeatStarMedalEvent();
        Require((evAfterProv >> 2U) == (evBeforeProv >> 2U) + 1U &&
                (evAfterProv & 3ULL) == 2ULL,
                "provider RepeatStarMedalEvent must increment seq and encode coinId");
        provider.NoteStateRestored();
        Require(provider.RepeatStarMedalEvent() == evAfterProv &&
                provider.CurrentStageName() != nullptr &&
                std::string_view(provider.CurrentStageName()).empty(),
                "provider NoteStateRestored must preserve RepeatStarMedalEvent and clear CurrentStageName");
    }

    // 7. Invincible cheat across ALL 3 build families (EU/JP, NA, KOR/TW/CN):
    //    - Patches PlayerNoDamage::vtable[7]
    //    - Damage caller gets r0=1 and returns to lr
    //    - PlayerBlink caller tail-branches to real isNoDamage()
    //    - Disabling or NoteStateRestored restores exact original PC cleanly
    for (size_t build = 0U; build < Sm3dlCheats::kKnownBuilds.size(); ++build) {
        SyntheticSm3dl sim(build);
        const auto& info = Sm3dlCheats::kKnownBuilds[build];
        const uint32_t expectedSlot = (build == 2U) ? 0x003CFB94U : 0x003D095CU;
        const uint32_t expectedOrigPc =
            (build == 0U) ? 0x0032E3B0U : ((build == 1U) ? 0x0032E3A8U : 0x0032CB84U);
        const uint32_t expectedBlinkRet =
            (build == 0U) ? 0x00181F34U : ((build == 1U) ? 0x00181F2CU : 0x00182684U);
        Require(info.PlayerNoDamageIsNoDamageSlot == expectedSlot &&
                info.PlayerNoDamageIsNoDamageOrigPc == expectedOrigPc &&
                info.PlayerBlinkIsNoDamageRetPc == expectedBlinkRet,
                "Invincible build table must match verified EU/JP, NA, and KOR/TW/CN addresses");

        Sm3dlCheats cheats;
        Sm3dlCheatConfig invCfg{};
        invCfg.Invincible = true;
        cheats.Update(sim.Mem, invCfg);
        Require(cheats.GetStats().SignatureMatches &&
                cheats.GetStats().InvincibleHookPatched &&
                cheats.HasActiveGameplayHooks() &&
                cheats.HandlesPc(Sm3dlCheats::kHookPlayerNoDamageIsNoDamagePc) &&
                sim.Mem.GetU32(expectedSlot) == Sm3dlCheats::kHookPlayerNoDamageIsNoDamagePc,
                "Invincible must patch PlayerNoDamage::vtable[7]");

        struct FakeState { std::array<uint32_t, 16> r{}; };
        FakeState st{};
        uint32_t next = 0U;

        // Generic damage / knockback / enemy-attack caller -> r0 = 1, return to lr.
        st.r[0] = 0x09112230U;
        st.r[14] = 0x001A4400U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kHookPlayerNoDamageIsNoDamagePc, st, sim.Mem, &next) &&
                st.r[0] == 1U && next == 0x001A4400U && st.r[15] == 0x001A4400U,
                "Invincible damage caller must receive r0=1 and return to lr");

        // PlayerBlink caller -> tail-branch to real PlayerNoDamage::isNoDamage() with r0 preserved.
        st.r[0] = 0x09112230U;
        st.r[14] = expectedBlinkRet;
        next = 0U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kHookPlayerNoDamageIsNoDamagePc, st, sim.Mem, &next) &&
                st.r[0] == 0x09112230U && next == expectedOrigPc && st.r[15] == expectedOrigPc,
                "PlayerBlink caller must tail-branch to real isNoDamage() so Mario does not blink");

        // Disabling restores original vtable slot cleanly.
        Sm3dlCheatConfig offCfg{};
        cheats.Update(sim.Mem, offCfg);
        Require(!cheats.GetStats().InvincibleHookPatched &&
                !cheats.HasActiveGameplayHooks() &&
                sim.Mem.GetU32(expectedSlot) == expectedOrigPc,
                "disabling Invincible must restore original PlayerNoDamage::vtable[7] PC");

        // Calling the hook while disabled still falls through cleanly to real isNoDamage().
        st.r[0] = 0x09112230U;
        st.r[14] = 0x001A4400U;
        next = 0U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kHookPlayerNoDamageIsNoDamagePc, st, sim.Mem, &next) &&
                st.r[0] == 0x09112230U && next == expectedOrigPc,
                "disabled Invincible hook must tail-branch to real isNoDamage()");

        // Savestate restore (NoteStateRestored) with stale patched slot in RAM restores origPc when off.
        sim.Mem.PutU32(expectedSlot, Sm3dlCheats::kHookPlayerNoDamageIsNoDamagePc);
        cheats.NoteStateRestored();
        cheats.Update(sim.Mem, offCfg);
        Require(!cheats.GetStats().InvincibleHookPatched &&
                sim.Mem.GetU32(expectedSlot) == expectedOrigPc,
                "NoteStateRestored with Invincible off must restore original vtable slot");
    }

    // 8. Passive Stage & World transition resolution across ALL 3 build families:
    //    TitleStage (W1 idx=0 course=0), FirstStage (W1 idx=1 course=1, never mislabeled W1-2),
    //    S1, S8, mStageName read (heap + unaligned .rodata), deduplicated enter/exit,
    //    and safe null/corrupt pointer handling.
    for (size_t build = 0U; build < Sm3dlCheats::kKnownBuilds.size(); ++build) {
        SyntheticSm3dl sim(build);
        constexpr std::array<uint32_t, 16> kWorlds{
            6U, 6U, 6U, 6U, 6U, 6U, 6U, 6U, // W1..W8 (48 courses: 0..47)
            6U, 6U, 6U, 6U, 6U, 6U, 6U, 6U, // S1..S8 (48 courses: 48..95)
        };
        sim.InstallWorldList(kWorlds);

        constexpr uint32_t kTitleStageName = 0x09620000U;
        constexpr uint32_t kFirstStageName = 0x09620040U;
        constexpr uint32_t kRodataStageName = 0x003DC101U; // intentionally unaligned .rodata string
        constexpr uint32_t kCrownStageName = 0x09620100U;
        sim.Mem.PutCString(kTitleStageName, "TitleStage");
        sim.Mem.PutCString(kFirstStageName, "FirstStage");
        sim.Mem.PutCString(kRodataStageName, "Special1GrassStage");
        sim.Mem.PutCString(kCrownStageName, "Special8CrownStage");

        Sm3dlCheats cheats;
        // Outside course initially: no transition logged.
        sim.Mem.PutU32(sim.SceneState + 0x20U, 0U);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 0);
        Require(!cheats.ObserveStageTransition(sim.Mem) &&
                cheats.GetStats().StageTransitions == 0U,
                "outside course initially must not emit stage transition");

        // Enter TitleStage (course 0 -> world=W1 idx=0).
        sim.Mem.PutU32(sim.SceneState + 0x20U, kTitleStageName);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 0);
        Require(cheats.ObserveStageTransition(sim.Mem) &&
                cheats.GetStats().StageTransitions == 1U &&
                cheats.GetLastStageInfo().InCourse &&
                cheats.GetLastStageInfo().HasWorldStage &&
                cheats.GetLastStageInfo().WorldIndex == 0 &&
                cheats.GetLastStageInfo().StageIndex == 0 &&
                cheats.GetLastStageInfo().CourseIndex == 0 &&
                std::string_view(cheats.GetLastStageInfo().Label.data()) == "W1" &&
                std::string_view(cheats.GetLastStageInfo().StageName.data()) == "TitleStage",
                "course 0 must resolve to world W1 idx 0 with TitleStage name");

        // Enter W1-1 FirstStage (course 1 -> world=W1 idx=1, never mislabeled as W1-2).
        sim.Mem.PutU32(sim.SceneState + 0x20U, kFirstStageName);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 1);
        Require(cheats.ObserveStageTransition(sim.Mem) &&
                cheats.GetStats().StageTransitions == 2U &&
                cheats.GetLastStageInfo().InCourse &&
                cheats.GetLastStageInfo().HasWorldStage &&
                cheats.GetLastStageInfo().WorldIndex == 0 &&
                cheats.GetLastStageInfo().StageIndex == 1 &&
                cheats.GetLastStageInfo().CourseIndex == 1 &&
                std::string_view(cheats.GetLastStageInfo().Label.data()) == "W1" &&
                std::string_view(cheats.GetLastStageInfo().StageName.data()) == "FirstStage",
                "course 1 must resolve to world W1 idx 1 with FirstStage name");
        // Steady in same stage must not log duplicates.
        Require(!cheats.ObserveStageTransition(sim.Mem) &&
                cheats.GetStats().StageTransitions == 2U,
                "steady in-stage observation must not emit duplicate log");

        // Enter S1 (course 48) with unaligned .rodata mStageName pointer.
        sim.Mem.PutU32(sim.SceneState + 0x20U, kRodataStageName);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 48);
        Require(cheats.ObserveStageTransition(sim.Mem) &&
                cheats.GetStats().StageTransitions == 3U &&
                cheats.GetLastStageInfo().HasWorldStage &&
                cheats.GetLastStageInfo().WorldIndex == 8 &&
                cheats.GetLastStageInfo().StageIndex == 0 &&
                std::string_view(cheats.GetLastStageInfo().Label.data()) == "S1" &&
                std::string_view(cheats.GetLastStageInfo().StageName.data()) == "Special1GrassStage",
                "course 48 must resolve to world S1 idx 0 with unaligned .rodata stage name");

        // Enter S8 (course 95).
        sim.Mem.PutU32(sim.SceneState + 0x20U, kCrownStageName);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 95);
        Require(cheats.ObserveStageTransition(sim.Mem) &&
                cheats.GetStats().StageTransitions == 4U &&
                cheats.GetLastStageInfo().WorldIndex == 15 &&
                cheats.GetLastStageInfo().StageIndex == 5 &&
                std::string_view(cheats.GetLastStageInfo().Label.data()) == "S8",
                "course 95 must resolve to world S8 idx 5");

        // Exit course (mStageName = 0) logs once, repeated exit is silent.
        sim.Mem.PutU32(sim.SceneState + 0x20U, 0U);
        Require(cheats.ObserveStageTransition(sim.Mem) &&
                !cheats.GetLastStageInfo().InCourse &&
                cheats.GetStats().StageTransitions == 5U,
                "exiting course must emit one exit transition");
        Require(!cheats.ObserveStageTransition(sim.Mem) &&
                cheats.GetStats().StageTransitions == 5U,
                "repeated out-of-course observation must not duplicate exit");

        // Safe null / corrupt pointer handling.
        Sm3dlCheats::StageInfo info{};
        // 1. Corrupt worldCount (> 32).
        sim.Mem.PutU32(sim.SceneState + 0x20U, kFirstStageName);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 1);
        sim.Mem.PutU32(0x09600100U + 0x04U, 9999U);
        Require(cheats.ReadStageInfo(sim.Mem, info) &&
                info.InCourse && !info.HasWorldStage &&
                std::string_view(info.Label.data()) == "?" &&
                std::string_view(info.StageName.data()) == "FirstStage",
                "corrupt worldCount > 32 must degrade cleanly to '?' label");

        // 2. Corrupt stageCount (> 32) and corrupt world entry pointer.
        sim.Mem.PutU32(0x09600100U + 0x04U, 16U);
        sim.Mem.PutU32(0x09601000U + 0x04U, 500U);
        Require(cheats.ReadStageInfo(sim.Mem, info) && !info.HasWorldStage,
                "corrupt stageCount > 32 must fail world resolution safely");
        sim.Mem.PutU32(0x09600200U, 0xDEADBEEFU);
        Require(cheats.ReadStageInfo(sim.Mem, info) && !info.HasWorldStage,
                "corrupt worldPtr entry must fail world resolution safely");

        // 3. Negative and out-of-bounds courseIndex + null worldList.
        sim.InstallWorldList(kWorlds);
        sim.Mem.PutS32(sim.SceneState + 0x24U, -1);
        Require(cheats.ReadStageInfo(sim.Mem, info) && !info.HasWorldStage,
                "negative courseIndex must not underflow world resolution");
        sim.Mem.PutS32(sim.SceneState + 0x24U, 500);
        Require(cheats.ReadStageInfo(sim.Mem, info) && !info.HasWorldStage,
                "out-of-range courseIndex must fail world resolution safely");
        sim.Mem.PutU32(sim.GameSys + 0x28U, 0U);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 0);
        Require(cheats.ReadStageInfo(sim.Mem, info) && !info.HasWorldStage,
                "null worldList must fail world resolution safely");

        // 4. Corrupt mStageName pointer (unmapped / non-printable bytes).
        sim.Mem.PutU32(sim.SceneState + 0x20U, 0xDEADBEEFU);
        Require(cheats.ReadStageInfo(sim.Mem, info) &&
                info.InCourse && info.StageName[0] == '\0',
                "corrupt mStageName pointer must safely produce empty string");
        constexpr uint32_t kBadAscii = 0x09620200U;
        sim.Mem.PutU8(kBadAscii + 0U, 0x01U);
        sim.Mem.PutU8(kBadAscii + 1U, 0x02U);
        sim.Mem.PutU8(kBadAscii + 2U, 0x00U);
        sim.Mem.PutU32(sim.SceneState + 0x20U, kBadAscii);
        Require(cheats.ReadStageInfo(sim.Mem, info) &&
                info.InCourse && info.StageName[0] == '\0',
                "non-printable stage name bytes must be rejected safely");

        // 5. Null AppGlobalPtr fails cleanly without spurious exit.
        sim.Mem.PutU32(Sm3dlCheats::kKnownBuilds[build].AppGlobalPtr, 0U);
        Require(!cheats.ReadStageInfo(sim.Mem, info) &&
                !cheats.ObserveStageTransition(sim.Mem),
                "null app pointer must fail stage observation safely");
    }

    // North America v0.3.0 (CTR-P-AREE) buildIndex = 1 verification:
    // signature matching, Infinite lives, Freeze timer, and Always show coins nerve slots.
    {
        SyntheticSm3dl naSim(1U);
        const auto& naInfo = Sm3dlCheats::kKnownBuilds[1U];
        naSim.Mem.PutU32(naInfo.CoinCounterNrvAppearSlot, naInfo.CoinCounterNrvAppearPc);
        naSim.Mem.PutU32(naInfo.CoinCounterNrvWaitSlot, naInfo.CoinCounterNrvWaitPc);
        naSim.Mem.PutU32(naInfo.CoinCounterNrvHideSlot, naInfo.CoinCounterNrvHidePc);
        Sm3dlCheats naCheats;
        Sm3dlCheatConfig naCfg{};
        naCfg.InfiniteLives = true;
        naCfg.FreezeTimer = true;
        naCfg.AlwaysShowCoins = true;
        naSim.Mem.PutS16(naSim.FileSlot1 + 0x3EU, 4);
        naSim.Mem.PutS32(naSim.SceneState + 0x18U, 9000);
        naCheats.Update(naSim.Mem, naCfg);
        Require(naCheats.GetStats().SignatureMatches, "NA v0.3.0 (CTR-P-AREE) signature must match");
        Require(naSim.Mem.GetS16(naSim.FileSlot1 + 0x3EU) == Sm3dlCheats::kMinInfiniteLives,
                "NA build must enforce Infinite lives");
        naSim.Mem.PutS32(naSim.SceneState + 0x18U, 8940);
        naCheats.Update(naSim.Mem, naCfg);
        Require(naSim.Mem.GetS32(naSim.SceneState + 0x18U) == 9000,
                "NA build must freeze course timer");
        Require(naSim.Mem.GetU32(naInfo.CoinCounterNrvAppearSlot) == Sm3dlCheats::kCoinCounterKeepAlivePc &&
                naSim.Mem.GetU32(naInfo.CoinCounterNrvWaitSlot) == Sm3dlCheats::kCoinCounterKeepAlivePc &&
                naSim.Mem.GetU32(naInfo.CoinCounterNrvHideSlot) == Sm3dlCheats::kCoinCounterKeepAlivePc,
                "NA build must patch CoinCounterController Appear/Wait/Hide nerve slots");
        naCfg = {};
        naCheats.Update(naSim.Mem, naCfg);
        Require(naSim.Mem.GetU32(naInfo.CoinCounterNrvAppearSlot) == naInfo.CoinCounterNrvAppearPc &&
                naSim.Mem.GetU32(naInfo.CoinCounterNrvWaitSlot) == naInfo.CoinCounterNrvWaitPc &&
                naSim.Mem.GetU32(naInfo.CoinCounterNrvHideSlot) == naInfo.CoinCounterNrvHidePc,
                "NA build must restore exact -8 byte shifted CoinCounterController nerve PCs");
    }

    // 9. Freeze + hide timer Course Clear (StageResult) and CounterTimeLimit::NrvStop
    //    across BOTH EU/JP (build 0) and NA v0.3.0 (build 1):
    //    - Freeze-only leaves StageResult nerve slots untouched.
    //    - Freeze + hide patches StageResult NrvAppear / NrvCountDown / NrvEnd, hides
    //      ONLY StageResult's CounterTimeLimit (+0x14) while leaving CounterCoin (+0x10)
    //      visible/untouched, advances NrvCountDown straight to NrvCountDownEndWait, and
    //      skips sceneState + 0x18 writes while CounterTimeLimit is in NrvStop.
    //    - CounterTimeLimit (+0x14) visibility restores cleanly on layout death
    //      (timeAlive == 0), course exit, toggle-off, and savestate restore while
    //      CounterCoin (+0x10) remains untouched throughout.
    for (size_t build = 0U; build < Sm3dlCheats::kKnownBuilds.size(); ++build) {
        SyntheticSm3dl sim(build);
        const auto& info = Sm3dlCheats::kKnownBuilds[build];
        const uint32_t expectedResultVt = (build == 2U) ? 0x003CD8ACU : 0x003CE674U;
        const uint32_t expectedAppearSlot = (build == 2U) ? 0x003B14A0U : 0x003B22CCU;
        const uint32_t expectedCountSlot = (build == 2U) ? 0x003B14B0U : 0x003B22DCU;
        const uint32_t expectedEndSlot = (build == 2U) ? 0x003B14D0U : 0x003B22FCU;
        const uint32_t expectedEndWait = (build == 2U) ? 0x003F7D9CU : 0x003F1120U;
        const uint32_t expectedStop = (build == 2U) ? 0x003F7DD8U : 0x003F115CU;
        const uint32_t expectedAppearPc =
            (build == 0U) ? 0x0018CA9CU : ((build == 1U) ? 0x0018CA94U : 0x0018D278U);
        const uint32_t expectedCountPc =
            (build == 0U) ? 0x00369DE8U : ((build == 1U) ? 0x00369DE0U : 0x0036835CU);
        const uint32_t expectedEndPc =
            (build == 0U) ? 0x00369D18U : ((build == 1U) ? 0x00369D10U : 0x0036828CU);
        Require(info.StageResultVtable == expectedResultVt &&
                info.StageResultNrvAppearSlot == expectedAppearSlot &&
                info.StageResultNrvAppearPc == expectedAppearPc &&
                info.StageResultNrvCountDownSlot == expectedCountSlot &&
                info.StageResultNrvCountDownPc == expectedCountPc &&
                info.StageResultNrvCountDownEndWait == expectedEndWait &&
                info.StageResultNrvEndSlot == expectedEndSlot &&
                info.StageResultNrvEndPc == expectedEndPc &&
                info.CounterTimeLimitNrvStop == expectedStop,
                "StageResult and CounterTimeLimit::NrvStop addresses must match EU/JP, NA, and KOR/TW/CN builds");

        const uint32_t kTimerActor = 0x09040000U;
        const uint32_t kTimerNk = 0x09040080U;
        const uint32_t kTimerKeeper = 0x09040100U;
        const uint32_t kTimerLayout = 0x09040200U;
        const uint32_t kTimerRootPane = 0x09040300U;
        sim.Mem.PutU32(kTimerActor, info.CounterTimeLimitVtable);
        sim.Mem.PutU32(kTimerActor + 0x14U, kTimerNk);
        sim.Mem.PutU32(kTimerActor + 0x18U, kTimerKeeper);
        sim.Mem.PutU32(kTimerNk + 0x04U, 0x003F1150U); // CounterTimeLimit NrvCountDown
        sim.Mem.PutU32(kTimerKeeper + 0x0CU, kTimerLayout);
        sim.Mem.PutU32(kTimerLayout + 0x10U, kTimerRootPane);
        sim.Mem.MapRange(kTimerRootPane, 0xC0U);
        sim.Mem.PutU8(kTimerRootPane + 0xB7U, 0x01U);

        const uint32_t kStageResult = 0x09050000U;
        const uint32_t kResultNk = 0x09050080U;
        const uint32_t kResCoinActor = 0x09050100U;
        const uint32_t kResCoinKeeper = 0x09050180U;
        const uint32_t kResCoinLayout = 0x09050200U;
        const uint32_t kResCoinRoot = 0x09050300U;
        const uint32_t kResTimeActor = 0x09050400U;
        const uint32_t kResTimeKeeper = 0x09050480U;
        const uint32_t kResTimeLayout = 0x09050500U;
        const uint32_t kResTimeRoot = 0x09050600U;
        sim.Mem.MapRange(kResCoinActor, 0x30U);
        sim.Mem.MapRange(kResTimeActor, 0x30U);
        sim.Mem.PutU32(kStageResult, info.StageResultVtable);
        sim.Mem.PutU32(kStageResult + 0x10U, kResCoinActor);
        sim.Mem.PutU32(kStageResult + 0x14U, kResTimeActor);
        sim.Mem.PutU32(kResultNk + 0x00U, kStageResult);
        sim.Mem.PutU32(kResultNk + 0x08U, 0U);
        sim.Mem.PutU32(kResCoinActor + 0x18U, kResCoinKeeper);
        sim.Mem.PutU8(kResCoinActor + 0x2CU, 1U); // alive during Course Clear
        sim.Mem.PutU32(kResCoinKeeper + 0x0CU, kResCoinLayout);
        sim.Mem.PutU32(kResCoinLayout + 0x10U, kResCoinRoot);
        sim.Mem.MapRange(kResCoinRoot, 0xC0U);
        sim.Mem.PutU8(kResCoinRoot + 0xB7U, 0x03U);
        sim.Mem.PutU32(kResTimeActor + 0x18U, kResTimeKeeper);
        sim.Mem.PutU8(kResTimeActor + 0x2CU, 1U); // alive during Course Clear
        sim.Mem.PutU32(kResTimeKeeper + 0x0CU, kResTimeLayout);
        sim.Mem.PutU32(kResTimeLayout + 0x10U, kResTimeRoot);
        sim.Mem.MapRange(kResTimeRoot, 0xC0U);
        sim.Mem.PutU8(kResTimeRoot + 0xB7U, 0x05U);

        Sm3dlCheats cheats;
        // Freeze-only must leave StageResult untouched.
        Sm3dlCheatConfig freezeOnly{};
        freezeOnly.FreezeTimer = true;
        cheats.Update(sim.Mem, freezeOnly);
        Require(!cheats.GetStats().StageResultHookPatched &&
                sim.Mem.GetU32(info.StageResultNrvAppearSlot) == expectedAppearPc &&
                sim.Mem.GetU32(info.StageResultNrvCountDownSlot) == expectedCountPc &&
                sim.Mem.GetU32(info.StageResultNrvEndSlot) == expectedEndPc,
                "Freeze-only must not patch StageResult nerve slots");

        // Enable Freeze + hide -> patches CounterTimeLimit + StageResult slots.
        Sm3dlCheatConfig hideCfg{};
        hideCfg.FreezeTimer = true;
        hideCfg.HideTimer = true;
        cheats.Update(sim.Mem, hideCfg);
        Require(cheats.GetStats().TimerLayoutHookPatched &&
                cheats.GetStats().StageResultHookPatched &&
                cheats.HandlesPc(Sm3dlCheats::kStageResultAppearPc) &&
                cheats.HandlesPc(Sm3dlCheats::kStageResultCountDownPc) &&
                cheats.HandlesPc(Sm3dlCheats::kStageResultEndPc) &&
                sim.Mem.GetU32(info.StageResultNrvAppearSlot) == Sm3dlCheats::kStageResultAppearPc &&
                sim.Mem.GetU32(info.StageResultNrvCountDownSlot) == Sm3dlCheats::kStageResultCountDownPc &&
                sim.Mem.GetU32(info.StageResultNrvEndSlot) == Sm3dlCheats::kStageResultEndPc,
                "Freeze + hide must patch all three StageResult nerve slots");

        struct FakeState { std::array<uint32_t, 16> r{}; };
        FakeState st{};
        uint32_t next = 0U;

        // Gameplay CounterTimeLimit tick captures mStageTimerLayout and hides it.
        st.r[0] = kTimerActor;
        Require(cheats.ExecuteHook(Sm3dlCheats::kTimerLayoutMovementPc, st, sim.Mem, &next) &&
                next == info.LayoutActorMovementPc &&
                sim.Mem.GetU8(kTimerRootPane + 0xB7U) == 0x00U,
                "Freeze + hide hides gameplay CounterTimeLimit");

        // While CounterTimeLimit is in NrvStop (Goal / Cutscene / Pause), FreezeTimer
        // does not rewrite sceneState + 0x18; resuming NrvCountDown re-engages freeze.
        sim.Mem.PutU32(kTimerNk + 0x04U, info.CounterTimeLimitNrvStop);
        const uint64_t writesBeforeStop = cheats.GetStats().TimerWrites;
        sim.Mem.PutS32(sim.SceneState + 0x18U, 4200);
        cheats.Update(sim.Mem, hideCfg);
        Require(sim.Mem.GetS32(sim.SceneState + 0x18U) == 4200 &&
                cheats.GetStats().TimerWrites == writesBeforeStop,
                "FreezeTimer must skip writes while CounterTimeLimit is in NrvStop");
        sim.Mem.PutU32(kTimerNk + 0x04U, 0x003F1150U); // back to NrvCountDown
        cheats.Update(sim.Mem, hideCfg);
        Require(sim.Mem.GetS32(sim.SceneState + 0x18U) == 4400 &&
                cheats.GetStats().TimerWrites == writesBeforeStop + 1U,
                "FreezeTimer resumes enforcing latched ticks once NrvCountDown resumes");

        // Course Clear StageResult::NrvAppear hides ONLY result CounterTimeLimit (+0x14),
        // leaving CounterCoin (+0x10) untouched/visible, and tail-calls exeAppear.
        st = {};
        st.r[1] = kResultNk;
        st.r[14] = 0x00280444U;
        next = 0U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kStageResultAppearPc, st, sim.Mem, &next) &&
                next == expectedAppearPc &&
                sim.Mem.GetU8(kResCoinRoot + 0xB7U) == 0x03U &&
                sim.Mem.GetU8(kResTimeRoot + 0xB7U) == 0x04U,
                "StageResult NrvAppear must hide only CounterTimeLimit (+0x14) and keep CounterCoin (+0x10) visible");

        // Course Clear StageResult::NrvCountDown skips the hidden timer tally by writing
        // NrvCountDownEndWait (0x003F1120) to nk + 0x08 and returning directly to lr.
        st = {};
        st.r[1] = kResultNk;
        st.r[14] = 0x00280555U;
        next = 0U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kStageResultCountDownPc, st, sim.Mem, &next) &&
                next == 0x00280555U &&
                sim.Mem.GetU32(kResultNk + 0x08U) == info.StageResultNrvCountDownEndWait &&
                sim.Mem.GetU8(kResCoinRoot + 0xB7U) == 0x03U &&
                sim.Mem.GetU8(kResTimeRoot + 0xB7U) == 0x04U,
                "StageResult NrvCountDown must advance straight to NrvCountDownEndWait while keeping CounterCoin visible");

        // Course Clear StageResult::NrvEnd keeps ONLY CounterTimeLimit hidden and tail-calls exeEnd.
        st = {};
        st.r[1] = kResultNk;
        st.r[14] = 0x00280666U;
        next = 0U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kStageResultEndPc, st, sim.Mem, &next) &&
                next == expectedEndPc &&
                sim.Mem.GetU8(kResCoinRoot + 0xB7U) == 0x03U &&
                sim.Mem.GetU8(kResTimeRoot + 0xB7U) == 0x04U,
                "StageResult NrvEnd must keep only CounterTimeLimit hidden and tail-call exeEnd");

        // AreStageResultLayoutsDead checks CounterTimeLimit (+0x14) timeAlive == 0 only:
        // coinAlive == 0 while timeAlive == 1 keeps CounterTimeLimit hidden; once
        // timeAlive == 0 (even with coinAlive == 1), Update() restores bit 0 cleanly.
        sim.Mem.PutU8(kResCoinActor + 0x2CU, 0U);
        cheats.Update(sim.Mem, hideCfg);
        Require(sim.Mem.GetU8(kResCoinRoot + 0xB7U) == 0x03U &&
                sim.Mem.GetU8(kResTimeRoot + 0xB7U) == 0x04U,
                "alive CounterTimeLimit must stay hidden even if CounterCoin is dead");
        sim.Mem.PutU8(kResCoinActor + 0x2CU, 1U);
        sim.Mem.PutU8(kResTimeActor + 0x2CU, 0U);
        cheats.Update(sim.Mem, hideCfg);
        Require(sim.Mem.GetU8(kResCoinRoot + 0xB7U) == 0x03U &&
                sim.Mem.GetU8(kResTimeRoot + 0xB7U) == 0x05U &&
                cheats.GetStats().StageResultHookPatched,
                "killed CounterTimeLimit restores visibility while hooks stay armed for next course");

        // Course exit (inCourse 1 -> 0) restores hidden CounterTimeLimit (+0x14) cleanly
        // even if timeAlive was still 1, while leaving CounterCoin (+0x10) untouched.
        sim.Mem.PutU8(kResTimeActor + 0x2CU, 1U);
        st = {};
        st.r[1] = kResultNk;
        next = 0U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kStageResultAppearPc, st, sim.Mem, &next) &&
                sim.Mem.GetU8(kResCoinRoot + 0xB7U) == 0x03U &&
                sim.Mem.GetU8(kResTimeRoot + 0xB7U) == 0x04U,
                "re-entering Course Clear hides CounterTimeLimit while CounterCoin stays visible");
        sim.Mem.PutS32(sim.SceneState + 0x20U, 0);
        cheats.Update(sim.Mem, hideCfg);
        Require(sim.Mem.GetU8(kResCoinRoot + 0xB7U) == 0x03U &&
                sim.Mem.GetU8(kResTimeRoot + 0xB7U) == 0x05U &&
                cheats.GetStats().StageResultHookPatched,
                "course exit must restore StageResult CounterTimeLimit visibility cleanly");
        sim.Mem.PutS32(sim.SceneState + 0x20U, 1);
        cheats.Update(sim.Mem, hideCfg);

        // Re-entering Course Clear hides CounterTimeLimit again, and disabling HideTimer
        // mid-Course-Clear restores visibility on gameplay + StageResult CounterTimeLimit
        // immediately while leaving CounterCoin untouched.
        st = {};
        st.r[0] = kTimerActor;
        next = 0U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kTimerLayoutMovementPc, st, sim.Mem, &next) &&
                sim.Mem.GetU8(kTimerRootPane + 0xB7U) == 0x00U,
                "re-hiding gameplay CounterTimeLimit succeeds");
        st = {};
        st.r[1] = kResultNk;
        next = 0U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kStageResultAppearPc, st, sim.Mem, &next) &&
                sim.Mem.GetU8(kResCoinRoot + 0xB7U) == 0x03U &&
                sim.Mem.GetU8(kResTimeRoot + 0xB7U) == 0x04U,
                "subsequent Course Clear must hide CounterTimeLimit again while CounterCoin stays visible");

        Sm3dlCheatConfig offCfg{};
        cheats.Update(sim.Mem, offCfg);
        Require(sim.Mem.GetU8(kTimerRootPane + 0xB7U) == 0x01U &&
                sim.Mem.GetU8(kResCoinRoot + 0xB7U) == 0x03U &&
                sim.Mem.GetU8(kResTimeRoot + 0xB7U) == 0x05U &&
                sim.Mem.GetU32(info.CounterTimeLimitMovementSlot) == info.LayoutActorMovementPc &&
                sim.Mem.GetU32(info.StageResultNrvAppearSlot) == expectedAppearPc &&
                sim.Mem.GetU32(info.StageResultNrvCountDownSlot) == expectedCountPc &&
                sim.Mem.GetU32(info.StageResultNrvEndSlot) == expectedEndPc &&
                !cheats.HasActiveGameplayHooks(),
                "disabling HideTimer must restore CounterTimeLimit visibility and unpatch cleanly");

        // Mid-Course-Clear savestate restore with HideTimer off restores StageResult
        // CounterTimeLimit (+0x14) on the first hook tick, leaves CounterCoin (+0x10)
        // untouched, and disarms all hooks cleanly.
        sim.Mem.PutU8(kResCoinRoot + 0xB7U, 0x03U);
        sim.Mem.PutU8(kResTimeRoot + 0xB7U, 0x04U);
        cheats.NoteStateRestored();
        cheats.Update(sim.Mem, offCfg);
        Require(cheats.GetStats().StageResultHookPatched &&
                sim.Mem.GetU32(info.StageResultNrvEndSlot) == Sm3dlCheats::kStageResultEndPc,
                "NoteStateRestored with HideTimer off must arm StageResult restore hook");
        const uint64_t togglesBeforeRestore = cheats.GetStats().TimerHideToggles;
        st = {};
        st.r[1] = kResultNk;
        next = 0U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kStageResultEndPc, st, sim.Mem, &next) &&
                next == expectedEndPc &&
                sim.Mem.GetU8(kResCoinRoot + 0xB7U) == 0x03U &&
                sim.Mem.GetU8(kResTimeRoot + 0xB7U) == 0x05U &&
                cheats.GetStats().TimerHideToggles == togglesBeforeRestore + 1U,
                "StageResult restore hook must re-show hidden CounterTimeLimit without touching CounterCoin");
        cheats.Update(sim.Mem, offCfg);
        Require(!cheats.HasActiveGameplayHooks() &&
                sim.Mem.GetU32(info.StageResultNrvAppearSlot) == expectedAppearPc &&
                sim.Mem.GetU32(info.StageResultNrvCountDownSlot) == expectedCountPc &&
                sim.Mem.GetU32(info.StageResultNrvEndSlot) == expectedEndPc &&
                sim.Mem.GetU32(info.CounterTimeLimitMovementSlot) == info.LayoutActorMovementPc,
                "after savestate restore re-shows StageResult, all timer/result hooks disarm");
    }

    // 10. Gameplay haptics suppression tracks active playable course state cleanly:
    //     - Unknown build fails open (false).
    //     - Outside course (File Select / World Map, mStageName == 0) -> suppressed (true).
    //     - TitleStage (Title Screen diorama) -> suppressed (true).
    //     - Playable courses (FirstStage, Special1GrassStage) -> active (false).
    //     - Exit back to World Map -> suppressed (true); NoteStateRestored resets cleanly.
    {
        FakeMemory unknown;
        Sm3dlCheats unknownCheats;
        Sm3dlCheatConfig off{};
        unknownCheats.Update(unknown, off);
        Require(!unknownCheats.IsGameplayHapticsSuppressed(),
                "unknown build must fail open for gameplay haptics");

        SyntheticSm3dl sim(0U);
        constexpr uint32_t kTitleName = 0x09640000U;
        constexpr uint32_t kFirstName = 0x09640040U;
        sim.Mem.PutCString(kTitleName, "TitleStage");
        sim.Mem.PutCString(kFirstName, "FirstStage");

        // Boot on World Map / File Select (mStageName == 0) with all cheats off.
        sim.Mem.PutU32(sim.SceneState + 0x20U, 0U);
        Sm3dlCheats cheats;
        cheats.Update(sim.Mem, off);
        Require(cheats.IsGameplayHapticsSuppressed(),
                "outside course (File Select / World Map) must suppress gameplay haptics on boot");

        // Title Screen interactive diorama (TitleStage) stays suppressed.
        sim.Mem.PutU32(sim.SceneState + 0x20U, kTitleName);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 0);
        Require(cheats.ObserveStageTransition(sim.Mem) &&
                cheats.IsGameplayHapticsSuppressed(),
                "TitleStage must suppress gameplay haptics");

        // Entering a playable course enables gameplay haptics.
        sim.Mem.PutU32(sim.SceneState + 0x20U, kFirstName);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 1);
        Require(cheats.ObserveStageTransition(sim.Mem) &&
                !cheats.IsGameplayHapticsSuppressed(),
                "playable course must allow gameplay haptics");

        // Exiting back to World Map suppresses gameplay haptics again.
        sim.Mem.PutU32(sim.SceneState + 0x20U, 0U);
        Require(cheats.ObserveStageTransition(sim.Mem) &&
                cheats.IsGameplayHapticsSuppressed(),
                "exiting course to World Map must suppress gameplay haptics");

        cheats.NoteStateRestored();
        Require(!cheats.IsGameplayHapticsSuppressed(),
                "NoteStateRestored must reset haptics suppression until next observation");
    }

    // 11. P-Wing (PatapataWing, ReserveItem = 8) across BOTH EU/JP (build 0) and
    //     NA v0.3.0 (build 1):
    //     - NativeReserveSlot preserves 0..5, maps 6/7 -> 1 (Mushroom), and 8 -> 6 (PatapataWing).
    //     - Writes 6 to activeFile + 0x08 and sceneState + 0x08 without arming
    //       ReserveDropHookPatched.
    //     - ItemStockLayout selects partsArr[5] via setItem(6) without swapping partsArr[0].
    //     - Clean no-op during NrvConfirmPatapataWing (0x003F10DC), NrvUseItem (0x003F10D8),
    //       and NrvDisablePatapataWing (0x003F10E4) when curActive == partsArr[5].
    //     - Cleanly recovers out of NrvDisablePatapataWing when switched mid-course to
    //       Fire Flower (2) or Super Star (6).
    for (size_t build = 0U; build < Sm3dlCheats::kKnownBuilds.size(); ++build) {
        static_assert(Sm3dlCheats::NativeReserveSlot(0U) == 0U);
        static_assert(Sm3dlCheats::NativeReserveSlot(1U) == 1U);
        static_assert(Sm3dlCheats::NativeReserveSlot(2U) == 2U);
        static_assert(Sm3dlCheats::NativeReserveSlot(5U) == 5U);
        static_assert(Sm3dlCheats::NativeReserveSlot(Sm3dlCheats::kReserveSuperStar) ==
                      Sm3dlCheats::kReserveMushroom);
        static_assert(Sm3dlCheats::NativeReserveSlot(Sm3dlCheats::kReservePropellerBox) ==
                      Sm3dlCheats::kReserveMushroom);
        static_assert(Sm3dlCheats::NativeReserveSlot(Sm3dlCheats::kReservePatapataWing) ==
                      Sm3dlCheats::kNativePatapataWing);

        SyntheticSm3dl sim(build);
        const auto& info = Sm3dlCheats::kKnownBuilds[build];
        const uint32_t expectedDisablePWing = (build == 2U) ? 0x003F7D60U : 0x003F10E4U;
        Require(info.ItemStockNrvDisablePatapataWing == expectedDisablePWing,
                "ItemStockNrvDisablePatapataWing must match EU/JP, NA, and KOR/TW/CN");

        Sm3dlCheats cheats;
        Sm3dlCheatConfig pwingCfg{};
        pwingCfg.ReserveItem = Sm3dlCheats::kReservePatapataWing;
        cheats.Update(sim.Mem, pwingCfg);
        Require(sim.Mem.GetU8(sim.FileSlot1 + 0x08U) == Sm3dlCheats::kNativePatapataWing &&
                sim.Mem.GetS32(sim.SceneState + 0x08U) == Sm3dlCheats::kNativePatapataWing,
                "P-Wing must write native reserve ID 6 to activeFile + 0x08 and sceneState + 0x08");
        Require(!cheats.GetStats().ReserveDropHookPatched &&
                !cheats.GetStats().PropellerEquipHookPatched &&
                cheats.GetStats().ItemStockLayoutHookPatched &&
                sim.Mem.GetU32(info.KinokoAppearFromStockSlot) == info.KinokoAppearFromStockPc &&
                sim.Mem.GetU32(info.ItemStockLayoutMovementSlot) == Sm3dlCheats::kItemStockMovementPrePc,
                "P-Wing must arm ItemStockLayout hook without arming ReserveDropHookPatched");

        // Pre-initialize stage custom icon (Super Star) via StageInit so mid-course switch
        // from P-Wing in NrvDisablePatapataWing to Super Star (6) exercises slot-0 swap too.
        struct FakeState { std::array<uint32_t, 16> r{}; };
        FakeState st{};
        uint32_t next = 0U;
        const uint32_t kStack = 0x0FFFF800U;
        sim.Mem.MapRange(kStack - 0x200U, 0x200U);
        const uint32_t kInitInfo = 0x09700000U;
        sim.Mem.MapRange(kInitInfo, 0x20U);
        sim.Mem.PutU32(kInitInfo + 0x04U, 0x09701000U);
        sim.Mem.PutU32(kInitInfo + 0x08U, 0x09702000U);
        sim.Mem.PutU32(kInitInfo + 0x10U, 0x09703000U);
        sim.Mem.PutU32(kInitInfo + 0x14U, 0x09704000U);
        const uint32_t kStarIcon = 0x09720000U;
        const uint32_t kPropIcon = 0x09720200U;
        const uint32_t kBladesIcon = 0x09720400U;
        const uint32_t kStarPose = 0x09720600U;
        const uint32_t kPropPose = 0x09720640U;
        const uint32_t kBladesPose = 0x09720680U;
        for (uint32_t p : {kStarIcon, kPropIcon, kBladesIcon}) {
            sim.Mem.MapRange(p, 0x60U);
            sim.Mem.PutU32(p + 0x28U, p + 0x1000U); // mModelKeeper != nullptr
        }
        for (uint32_t p : {kStarPose, kPropPose, kBladesPose}) {
            sim.Mem.MapRange(p, 0x30U);
        }
        sim.Mem.PutU32(kStarIcon + 0x14U, kStarPose);
        sim.Mem.PutU32(kPropIcon + 0x14U, kPropPose);
        sim.Mem.PutU32(kBladesIcon + 0x14U, kBladesPose);
        st.r[13] = kStack;
        st.r[14] = info.ItemStockLayoutPartsDeadRetPc;
        st.r[4] = 0U;
        st.r[8] = kInitInfo;
        Require(cheats.ExecuteHook(Sm3dlCheats::kStageInitPrePc, st, sim.Mem, &next) &&
                cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterDeadPc, st, sim.Mem, &next),
                "P-Wing test StageInit prelude succeeds");
        st.r[0] = 0x09710000U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterGetGenPc, st, sim.Mem, &next),
                "P-Wing test StageInit GetGen succeeds");
        st.r[0] = 0x09711008U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterGetStockPc, st, sim.Mem, &next) &&
                cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterDeclStarPc, st, sim.Mem, &next),
                "P-Wing test StageInit GetStock/DeclStar succeeds");
        for (int i = 0; i < 2; ++i) {
            st.r[0] = 0x09712000U + static_cast<uint32_t>(i) * 0x200U;
            sim.Mem.MapRange(st.r[0], 0x80U);
            sim.Mem.PutU32(st.r[0], info.BlockPropellerVtable);
            sim.Mem.PutU32(st.r[0] + 0x54U, 1U);
            Require(cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterNewPropPc, st, sim.Mem, &next) &&
                    cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterCtorPropPc, st, sim.Mem, &next) &&
                    cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterInitPropPc, st, sim.Mem, &next),
                    "P-Wing test StageInit propeller pool init succeeds");
        }
        st.r[0] = 0x09713000U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterFindKinokoResPc, st, sim.Mem, &next),
                "P-Wing test StageInit FindKinokoRes succeeds");
        st.r[0] = 0x09714000U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterGetItemStockBymlPc, st, sim.Mem, &next) &&
                cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterBymlIterPc, st, sim.Mem, &next),
                "P-Wing test StageInit BymlIter succeeds");
        for (int i = 0; i < 3; ++i) {
            st.r[0] = (i == 0) ? kStarIcon : ((i == 1) ? kPropIcon : kBladesIcon);
            Require(cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterNewIconPc, st, sim.Mem, &next) &&
                    cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterCtorIconPc, st, sim.Mem, &next) &&
                    cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterPoseIconPc, st, sim.Mem, &next) &&
                    cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterModelIconPc, st, sim.Mem, &next),
                    "P-Wing test StageInit custom icon build succeeds");
            if (i == 0 || i == 2) {
                Require(cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterAnimIconPc, st, sim.Mem, &next),
                        "P-Wing test StageInit custom icon anim succeeds");
            }
            Require(cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterExecIconPc, st, sim.Mem, &next) &&
                    cheats.ExecuteHook(Sm3dlCheats::kStageInitAfterDeadIconPc, st, sim.Mem, &next),
                    "P-Wing test StageInit custom icon finish succeeds");
        }

        const uint32_t kStockLayout = 0x09730000U;
        const uint32_t kNerveKeeper = 0x09730100U;
        const uint32_t kPartsArr = 0x09730200U;
        const uint32_t kMushroomParts = 0x09730300U;
        const uint32_t kFireParts = 0x09730340U;
        const uint32_t kPWingParts = 0x09730440U;
        sim.Mem.PutU32(kStockLayout + 0x14U, kNerveKeeper);
        sim.Mem.PutU32(kStockLayout + 0x34U, kPartsArr);
        sim.Mem.PutU32(kStockLayout + 0x38U, kMushroomParts);
        sim.Mem.PutU32(kNerveKeeper + 0x04U, info.ItemStockNrvWait);
        sim.Mem.PutU32(kNerveKeeper + 0x08U, 0U);
        sim.Mem.PutU32(kPartsArr + 0x00U, kMushroomParts); // slot 1 (Mushroom)
        sim.Mem.PutU32(kPartsArr + 0x04U, kFireParts);     // slot 2 (Fire Flower)
        sim.Mem.PutU32(kPartsArr + 0x14U, kPWingParts);    // slot 6 (PatapataWing, index 5)

        // Switching from Mushroom to P-Wing calls setItem(6) without swapping partsArr[0].
        st = {};
        st.r[0] = kStockLayout;
        st.r[13] = kStack;
        st.r[14] = 0x00222222U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                next == info.ItemStockLayoutSetItemPc && st.r[0] == kStockLayout &&
                st.r[1] == Sm3dlCheats::kNativePatapataWing &&
                sim.Mem.GetU32(kPartsArr + 0x00U) == kMushroomParts,
                "P-Wing HUD sync calls ItemStockLayout::setItem(6) without swapping partsArr[0]");
        sim.Mem.PutU32(kStockLayout + 0x38U, kPWingParts);
        Require(cheats.ExecuteHook(Sm3dlCheats::kItemStockAfterSetItemPc, st, sim.Mem, &next) &&
                next == info.LayoutActorMovementPc && st.r[13] == kStack &&
                st.r[14] == 0x00222222U &&
                sim.Mem.GetU32(kPartsArr + 0x00U) == kMushroomParts,
                "P-Wing after-setItem restores stack and leaves partsArr[0] untouched");

        // Steady NrvWait with curActive == partsArr[5] is a clean no-op.
        st.r[0] = kStockLayout;
        st.r[13] = kStack;
        st.r[14] = 0x00222222U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                next == info.LayoutActorMovementPc,
                "steady NrvWait with P-Wing partsArr[5] active is a no-op");

        // NrvConfirmPatapataWing (ItemStockNrvWait + 8) and NrvUseItem (ItemStockNrvWait + 4)
        // are clean no-ops even if curActive differs (zero interference with dialog or warp flight).
        sim.Mem.PutU32(kStockLayout + 0x38U, kMushroomParts);
        sim.Mem.PutU32(kNerveKeeper + 0x04U, info.ItemStockNrvWait + 8U); // NrvConfirmPatapataWing
        st.r[0] = kStockLayout;
        Require(cheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                next == info.LayoutActorMovementPc,
                "NrvConfirmPatapataWing must be a clean no-op");
        sim.Mem.PutU32(kNerveKeeper + 0x04U, info.ItemStockNrvWait + 4U); // NrvUseItem
        st.r[0] = kStockLayout;
        Require(cheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                next == info.LayoutActorMovementPc,
                "NrvUseItem must be a clean no-op during P-Wing warp flight");

        // NrvDisablePatapataWing (0x003F10E4) with curActive == partsArr[5] is a clean no-op
        // (stays greyed out safely in Toad's House, Mystery Box, or Boss rooms).
        sim.Mem.PutU32(kStockLayout + 0x38U, kPWingParts);
        sim.Mem.PutU32(kNerveKeeper + 0x04U, info.ItemStockNrvDisablePatapataWing);
        st.r[0] = kStockLayout;
        Require(cheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                next == info.LayoutActorMovementPc,
                "NrvDisablePatapataWing with P-Wing active must be a clean no-op");

        // Switching mid-course out of NrvDisablePatapataWing to Fire Flower (2) recovers
        // cleanly via setItem(2) without touching partsArr[0].
        Sm3dlCheatConfig fireCfg{};
        fireCfg.ReserveItem = 2U; // Fire Flower
        cheats.Update(sim.Mem, fireCfg);
        st.r[0] = kStockLayout;
        st.r[13] = kStack;
        st.r[14] = 0x00222222U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                next == info.ItemStockLayoutSetItemPc && st.r[0] == kStockLayout &&
                st.r[1] == 2U && sim.Mem.GetU32(kPartsArr + 0x00U) == kMushroomParts,
                "switching out of NrvDisablePatapataWing to Fire Flower calls setItem(2)");
        Require(cheats.ExecuteHook(Sm3dlCheats::kItemStockAfterSetItemPc, st, sim.Mem, &next) &&
                next == info.LayoutActorMovementPc && st.r[13] == kStack,
                "Fire Flower recovery from NrvDisablePatapataWing finishes cleanly");

        // Switching mid-course out of NrvDisablePatapataWing to Super Star (6) swaps
        // partsArr[0] to the 3D Super Star icon, calls setItem(1), and restores partsArr[0].
        sim.Mem.PutU32(kStockLayout + 0x38U, kPWingParts);
        sim.Mem.PutU32(kNerveKeeper + 0x04U, info.ItemStockNrvDisablePatapataWing);
        Sm3dlCheatConfig starCfg{};
        starCfg.ReserveItem = Sm3dlCheats::kReserveSuperStar;
        cheats.Update(sim.Mem, starCfg);
        st.r[0] = kStockLayout;
        st.r[13] = kStack;
        st.r[14] = 0x00222222U;
        Require(cheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                next == info.ItemStockLayoutSetItemPc && st.r[0] == kStockLayout &&
                st.r[1] == Sm3dlCheats::kReserveMushroom &&
                sim.Mem.GetU32(kPartsArr + 0x00U) == kStarIcon,
                "switching out of NrvDisablePatapataWing to Super Star swaps slot 0 and calls setItem(1)");
        Require(cheats.ExecuteHook(Sm3dlCheats::kItemStockAfterSetItemPc, st, sim.Mem, &next) &&
                next == info.LayoutActorMovementPc && st.r[13] == kStack &&
                sim.Mem.GetU32(kPartsArr + 0x00U) == kMushroomParts,
                "Super Star recovery from NrvDisablePatapataWing restores partsArr[0]");

        // Disabling Reserve item from P-Wing unpatches cleanly with no leftover latch.
        cheats.Update(sim.Mem, pwingCfg);
        sim.Mem.PutU32(kNerveKeeper + 0x04U, info.ItemStockNrvWait);
        sim.Mem.PutU32(kStockLayout + 0x38U, kPWingParts);
        st.r[0] = kStockLayout;
        Require(cheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                next == info.LayoutActorMovementPc,
                "P-Wing clears custom reserve latch when active");
        Sm3dlCheatConfig offCfg{};
        cheats.Update(sim.Mem, offCfg);
        Require(!cheats.HasActiveGameplayHooks() &&
                sim.Mem.GetU32(info.ItemStockLayoutMovementSlot) == info.LayoutActorMovementPc &&
                sim.Mem.GetU32(info.KinokoAppearFromStockSlot) == info.KinokoAppearFromStockPc,
                "disabling P-Wing restores ItemStockLayout vtable and returns to zero active hooks");
    }

    // 12. Repeat Star Medal HUD Pulse guest hook (kCoinCollectKillPc) and CurrentStageName
    //     across BOTH EU/JP (build 0) and NA v0.3.0 (build 1):
    //     - Verify NA v0.3.0 BuildInfo deltas (-8 code / +0 rodata-vtable).
    //     - Patched once alongside StageInit without counting in HasActiveGameplayHooks().
    //     - Pure read-only inspection: emits monotonic (seq << 2) | coinId for coinId 0..2
    //       when LR == CoinCollectReceiveMsgKillRetPc and alreadyGot != 0.
    //     - Ignores alreadyGot == 0, non-receiveMsg LR, and coinId >= 3 while always
    //       tail-branching cleanly to CoinCollectKillOrigPc.
    //     - NoteStateRestored() never regresses or re-fires RepeatStarMedalEvent().
    //     - CurrentStageName() tracks stage enter / exit / NoteStateRestored safely.
    {
        const auto& b0 = Sm3dlCheats::kKnownBuilds[0U];
        const auto& b1 = Sm3dlCheats::kKnownBuilds[1U];
        Require(b0.CoinCollectKillSlot == 0x003C5B18U &&
                b1.CoinCollectKillSlot == b0.CoinCollectKillSlot &&
                b0.CoinCollectKillOrigPc == 0x0027EBF0U &&
                b1.CoinCollectKillOrigPc + 8U == b0.CoinCollectKillOrigPc &&
                b0.CoinCollectReceiveMsgKillRetPc == 0x0012AB18U &&
                b1.CoinCollectReceiveMsgKillRetPc + 8U == b0.CoinCollectReceiveMsgKillRetPc,
                "NA v0.3.0 CoinCollect BuildInfo offsets must match -8 code / +0 rodata-vtable delta");
    }
    for (size_t build = 0U; build < Sm3dlCheats::kKnownBuilds.size(); ++build) {
        SyntheticSm3dl sim(build);
        const auto& info = Sm3dlCheats::kKnownBuilds[build];
        Sm3dlCheats cheats;
        Sm3dlCheatConfig offCfg{};
        Require(cheats.RepeatStarMedalEvent() == 0U &&
                std::string_view(cheats.CurrentStageName()).empty(),
                "fresh Sm3dlCheats starts with RepeatStarMedalEvent=0 and empty CurrentStageName");

        cheats.Update(sim.Mem, offCfg);
        Require(cheats.GetStats().CoinCollectKillHookPatched &&
                cheats.HasPatchedHooks() &&
                !cheats.HasActiveGameplayHooks() &&
                cheats.HandlesPc(Sm3dlCheats::kCoinCollectKillPc) &&
                cheats.HandlesPc(Sm3dlCheats::kHookAnalogPlayerControlPc) &&
                cheats.HandlesPc(Sm3dlCheats::kHookAnalogPostInputPc) &&
                cheats.HandlesPc(Sm3dlCheats::kHookViewCtrlAreaIsInVolumePc) &&
                cheats.HandlesPc(Sm3dlCheats::kHookViewCtrlAreaIsInVolumePostPc) &&
                !cheats.HandlesPc(Sm3dlCheats::kHookViewCtrlAreaIsInVolumePostPc + 4U) &&
                !cheats.HandlesPc(Sm3dlCheats::kCoinCollectKillPc + 1U) &&
                sim.Mem.GetU32(info.CoinCollectKillSlot) == Sm3dlCheats::kCoinCollectKillPc,
                "all-off boot must patch CoinCollectKillSlot without enabling active gameplay hooks");

        struct FakeState { std::array<uint32_t, 16> r{}; };
        const uint32_t kCoinActor = 0x09780000U;
        sim.Mem.MapRange(kCoinActor, 0xA0U);
        const uint64_t writesBefore = sim.Mem.Writes;

        // First-time gold Star Medal (alreadyGot == 0) for all 3 medals must NOT emit.
        for (uint32_t id = 0U; id < 3U; ++id) {
            sim.Mem.PutU32(kCoinActor + 0x84U, id);
            sim.Mem.PutU8(sim.SceneState + 0x0FU + id, 0U);
            FakeState st{};
            st.r[0] = kCoinActor;
            st.r[1] = 0x11112222U;
            st.r[14] = info.CoinCollectReceiveMsgKillRetPc;
            uint32_t next = 0U;
            Require(cheats.ExecuteHook(Sm3dlCheats::kCoinCollectKillPc, st, sim.Mem, &next) &&
                    next == info.CoinCollectKillOrigPc && st.r[15] == info.CoinCollectKillOrigPc &&
                    st.r[0] == kCoinActor && st.r[1] == 0x11112222U &&
                    cheats.RepeatStarMedalEvent() == 0U,
                    "first-time Star Medal (alreadyGot == 0) must not emit repeat event");
        }

        // Repeat Star Medal (alreadyGot == 1) with LR == CoinCollectReceiveMsgKillRetPc
        // for coinId 0, 1, 2 emits strictly monotonic (seq << 2) | coinId.
        for (uint32_t id = 0U; id < 3U; ++id) {
            sim.Mem.PutU32(kCoinActor + 0x84U, id);
            sim.Mem.PutU8(sim.SceneState + 0x0FU + id, 1U);
            FakeState st{};
            st.r[0] = kCoinActor;
            st.r[14] = info.CoinCollectReceiveMsgKillRetPc;
            uint32_t next = 0U;
            const uint64_t expectedSeq = static_cast<uint64_t>(id) + 1ULL;
            const uint64_t expectedEv = (expectedSeq << 2U) | static_cast<uint64_t>(id);
            Require(cheats.ExecuteHook(Sm3dlCheats::kCoinCollectKillPc, st, sim.Mem, &next) &&
                    next == info.CoinCollectKillOrigPc && st.r[15] == info.CoinCollectKillOrigPc &&
                    cheats.RepeatStarMedalEvent() == expectedEv,
                    "repeat Star Medal pickup must publish monotonic (seq << 2) | coinId");
        }
        const uint64_t evAfterThree = cheats.RepeatStarMedalEvent();
        Require(evAfterThree == ((3ULL << 2U) | 2ULL),
                "after 3 repeat pickups event must be (3 << 2) | 2");

        // Wrong LR (not CoinCollect::receiveMsg), invalid mCoinId >= 3, and invalid actor
        // pointer must NOT emit an event and must still tail-branch to CoinCollectKillOrigPc.
        {
            FakeState st{};
            uint32_t next = 0U;
            // Wrong LR with alreadyGot == 1 and valid coinId.
            sim.Mem.PutU32(kCoinActor + 0x84U, 0U);
            st.r[0] = kCoinActor;
            st.r[14] = info.CoinCollectReceiveMsgKillRetPc + 4U;
            Require(cheats.ExecuteHook(Sm3dlCheats::kCoinCollectKillPc, st, sim.Mem, &next) &&
                    next == info.CoinCollectKillOrigPc &&
                    cheats.RepeatStarMedalEvent() == evAfterThree,
                    "non-receiveMsg LR must not emit repeat Star Medal event");

            // mCoinId == 3 (out of bounds).
            sim.Mem.PutU32(kCoinActor + 0x84U, 3U);
            st.r[0] = kCoinActor;
            st.r[14] = info.CoinCollectReceiveMsgKillRetPc;
            next = 0U;
            Require(cheats.ExecuteHook(Sm3dlCheats::kCoinCollectKillPc, st, sim.Mem, &next) &&
                    next == info.CoinCollectKillOrigPc &&
                    cheats.RepeatStarMedalEvent() == evAfterThree,
                    "mCoinId >= 3 must not emit repeat Star Medal event");

            // Invalid actor pointer (r0 = 0).
            st.r[0] = 0U;
            st.r[14] = info.CoinCollectReceiveMsgKillRetPc;
            next = 0U;
            Require(cheats.ExecuteHook(Sm3dlCheats::kCoinCollectKillPc, st, sim.Mem, &next) &&
                    next == info.CoinCollectKillOrigPc &&
                    cheats.RepeatStarMedalEvent() == evAfterThree,
                    "null CoinCollect pointer must tail-branch safely without emitting");
        }
        Require(sim.Mem.Writes == writesBefore,
                "kCoinCollectKillPc hook must be purely read-only with zero guest writes");

        // NoteStateRestored must NOT regress or re-fire RepeatStarMedalEvent, and next
        // Update re-patches CoinCollectKillSlot cleanly with seq continuing at 4.
        cheats.NoteStateRestored();
        Require(cheats.RepeatStarMedalEvent() == evAfterThree,
                "NoteStateRestored must not reset or regress RepeatStarMedalEvent");
        sim.Mem.PutU32(info.CoinCollectKillSlot, info.CoinCollectKillOrigPc);
        cheats.Update(sim.Mem, offCfg);
        Require(cheats.GetStats().CoinCollectKillHookPatched &&
                sim.Mem.GetU32(info.CoinCollectKillSlot) == Sm3dlCheats::kCoinCollectKillPc &&
                cheats.RepeatStarMedalEvent() == evAfterThree,
                "post-savestate Update must re-patch CoinCollectKillSlot without re-firing event");
        {
            sim.Mem.PutU32(kCoinActor + 0x84U, 1U);
            sim.Mem.PutU8(sim.SceneState + 0x0FU + 1U, 1U);
            FakeState st{};
            st.r[0] = kCoinActor;
            st.r[14] = info.CoinCollectReceiveMsgKillRetPc;
            uint32_t next = 0U;
            Require(cheats.ExecuteHook(Sm3dlCheats::kCoinCollectKillPc, st, sim.Mem, &next) &&
                    next == info.CoinCollectKillOrigPc &&
                    cheats.RepeatStarMedalEvent() == ((4ULL << 2U) | 1ULL),
                    "repeat Star Medal after NoteStateRestored must continue monotonic seq=4");
        }

        // CurrentStageName tracks enter / transition / exit / NoteStateRestored cleanly.
        constexpr uint32_t kNameA = 0x09790000U;
        constexpr uint32_t kNameB = 0x09790040U;
        sim.Mem.PutCString(kNameA, "FirstStage");
        sim.Mem.PutCString(kNameB, "Special8CrownStage");
        sim.Mem.PutU32(sim.SceneState + 0x20U, kNameA);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 1);
        Require(cheats.ObserveStageTransition(sim.Mem) &&
                std::string_view(cheats.CurrentStageName()) == "FirstStage",
                "CurrentStageName must publish entered stage name");
        sim.Mem.PutU32(sim.SceneState + 0x20U, kNameB);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 95);
        Require(cheats.ObserveStageTransition(sim.Mem) &&
                std::string_view(cheats.CurrentStageName()) == "Special8CrownStage",
                "CurrentStageName must update on subsequent stage transition");
        sim.Mem.PutU32(sim.SceneState + 0x20U, 0U);
        Require(cheats.ObserveStageTransition(sim.Mem) &&
                std::string_view(cheats.CurrentStageName()).empty(),
                "CurrentStageName must clear to empty string on course exit");
        sim.Mem.PutU32(sim.SceneState + 0x20U, kNameA);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 1);
        Require(cheats.ObserveStageTransition(sim.Mem) &&
                std::string_view(cheats.CurrentStageName()) == "FirstStage",
                "CurrentStageName must re-publish on next stage entry");
        cheats.NoteStateRestored();
        Require(std::string_view(cheats.CurrentStageName()).empty(),
                "NoteStateRestored must clear CurrentStageName to empty string");
    }

    // 11. Korea / Taiwan / China build (build index 2): signature matching,
    //     per-build AppGlobalPtr (0x003E8D30), negative word-0 mismatch check,
    //     non-zero field verification, live cheats + Invincible + stage info.
    {
        const auto& kr = Sm3dlCheats::kKnownBuilds[2U];
        Require(kr.AppGlobalPtr == 0x003E8D30U &&
                kr.Words[0][0] == 0x0028D6C8U && kr.Words[0][1] == 0x003E8D30U &&
                kr.DeclareSuperStarPc == 0x0011C2F4U && kr.TryGetSuperStarPc == 0x00225B60U &&
                kr.PlayerNoDamageIsNoDamageSlot == 0x003CFB94U &&
                kr.PlayerNoDamageIsNoDamageOrigPc == 0x0032CB84U &&
                kr.CoinCollectKillSlot == 0x003C4D48U,
                "Korea/Taiwan/China build entry must carry verified addresses");

        // Negative signature check: Korea words 1..7 with EU value in word 0 must not match.
        {
            SyntheticSm3dl mismatch(2U);
            mismatch.Mem.PutU32(kr.Words[0][0], Sm3dlCheats::kAppGlobalPtr);
            Sm3dlCheats badCheats;
            Sm3dlCheatConfig cfg{};
            cfg.InfiniteLives = true;
            badCheats.Update(mismatch.Mem, cfg);
            Require(badCheats.GetStats().SignatureChecked && !badCheats.GetStats().SignatureMatches,
                    "Korea words 1..7 with EU word 0 must fail signature match");
        }

        // Full positive check on Korea/Taiwan/China synthetic memory (using 0x003E8D30, NOT 0x003E23C4).
        SyntheticSm3dl krSim(2U);
        Sm3dlCheats krCheats;
        Sm3dlCheatConfig krCfg{};
        krCfg.InfiniteLives = true;
        krCfg.FreezeTimer = true;
        krCfg.Invincible = true;
        krCheats.Update(krSim.Mem, krCfg);
        Require(krCheats.GetStats().SignatureMatches &&
                krSim.Mem.GetS16(krSim.FileSlot1 + 0x3EU) == Sm3dlCheats::kMinInfiniteLives &&
                krCheats.GetStats().InvincibleHookPatched &&
                krSim.Mem.GetU32(kr.PlayerNoDamageIsNoDamageSlot) == Sm3dlCheats::kHookPlayerNoDamageIsNoDamagePc,
                "Korea/Taiwan/China build must apply cheats and Invincible via 0x003E8D30");

        // Stage observation works on Korea/Taiwan/China even before Update() runs.
        constexpr uint32_t kKrStageName = 0x097A0000U;
        krSim.Mem.PutCString(kKrStageName, "FirstStage");
        krSim.Mem.PutU32(krSim.SceneState + 0x20U, kKrStageName);
        krSim.Mem.PutS32(krSim.SceneState + 0x24U, 1);
        Sm3dlCheats freshKr;
        Require(freshKr.ObserveStageTransition(krSim.Mem) &&
                std::string_view(freshKr.CurrentStageName()) == "FirstStage",
                "ObserveStageTransition must auto-detect Korea/Taiwan/China AppGlobalPtr");
    }

    // 12. Full 360-degree analog movement across EUR/JPN (0), USA (1), and KOR/TWN/CHN (2).
    for (size_t build = 0U; build < 3U; ++build) {
        SyntheticSm3dl sim(build);
        const auto& info = Sm3dlCheats::kKnownBuilds[build];
        // Pre-populate original vtable words so PatchSlot accepts them.
        sim.Mem.PutU32(info.PlayerControlSlot, info.PlayerControlOrigPc);
        sim.Mem.PutU32(info.AnalogPostInputSlot, info.AnalogPostInputOrigPc);

        Sm3dlCheats cheats;
        Sm3dlCheatConfig onCfg{};
        onCfg.AnalogMovement = true;
        cheats.Update(sim.Mem, onCfg);
        Require(cheats.GetStats().AnalogMovementHookPatched &&
                cheats.HasActiveGameplayHooks() &&
                sim.Mem.GetU32(info.PlayerControlSlot) == Sm3dlCheats::kHookAnalogPlayerControlPc &&
                sim.Mem.GetU32(info.AnalogPostInputSlot) == Sm3dlCheats::kHookAnalogPostInputPc,
                "AnalogMovement must patch both PlayerControlSlot and AnalogPostInputSlot");

        // Build synthetic PlayerActor (+0x70 -> PlayerInput, +0x98 -> PostInputTarget).
        constexpr uint32_t kPlayer = 0x09800000U;
        constexpr uint32_t kInput = 0x09800200U;
        constexpr uint32_t kTarget = 0x09800400U;
        constexpr uint32_t kOtherObj = 0x09800600U;
        sim.Mem.MapRange(kPlayer, 0x800U);
        sim.Mem.PutU32(kPlayer + 0x78U, kInput);
        sim.Mem.PutU32(kPlayer + 0x98U, kTarget);
        // Snapped 8-way move vector at +0x10..+0x18 (pure +X).
        const auto putF32 = [&](uint32_t addr, float v) {
            uint32_t bits = 0U;
            std::memcpy(&bits, &v, sizeof(bits));
            sim.Mem.PutU32(addr, bits);
        };
        const auto getF32 = [&](uint32_t addr) {
            const uint32_t bits = sim.Mem.GetU32(addr);
            float v = 0.0F;
            std::memcpy(&v, &bits, sizeof(v));
            return v;
        };
        putF32(kInput + 0x10U, 1.0F);
        putF32(kInput + 0x14U, 0.0F);
        putF32(kInput + 0x18U, 0.0F);
        // Unsnapped 360-degree move vector at +0x1C..+0x24 (~22.5 deg).
        putF32(kInput + 0x1CU, 0.92388F);
        putF32(kInput + 0x20U, 0.0F);
        putF32(kInput + 0x24U, 0.38268F);
        sim.Mem.PutU8(kInput + 0x0CU, 0U);

        struct FakeState { std::array<uint32_t, 16> r{}; };
        FakeState st{};
        uint32_t next = 0U;
        st.r[0] = kPlayer;
        Require(cheats.ExecuteHook(Sm3dlCheats::kHookAnalogPlayerControlPc, st, sim.Mem, &next) &&
                next == info.PlayerControlOrigPc,
                "PlayerControl hook must record pending player and chain to original");

        // Unrelated caller r0 must NOT touch PlayerInput or consume pending player.
        st.r[0] = kOtherObj;
        Require(cheats.ExecuteHook(Sm3dlCheats::kHookAnalogPostInputPc, st, sim.Mem, &next) &&
                next == info.AnalogPostInputOrigPc &&
                getF32(kInput + 0x10U) == 1.0F && getF32(kInput + 0x18U) == 0.0F,
                "PostInput hook must ignore unrelated object calls");

        // Matching [player+0x98] promotes unsnapped 360-degree vector and sets isMove=1.
        st.r[0] = kTarget;
        Require(cheats.ExecuteHook(Sm3dlCheats::kHookAnalogPostInputPc, st, sim.Mem, &next) &&
                next == info.AnalogPostInputOrigPc &&
                std::fabs(getF32(kInput + 0x10U) - 0.92388F) < 1e-4F &&
                std::fabs(getF32(kInput + 0x18U) - 0.38268F) < 1e-4F &&
                sim.Mem.GetU8(kInput + 0x0CU) == 1U,
                "PostInput hook must promote +0x1C..+0x24 into +0x10..+0x18 and update isMove");

        // Live toggle off must leave snapped vector untouched.
        Sm3dlCheatConfig offCfg{};
        cheats.Update(sim.Mem, offCfg);
        putF32(kInput + 0x10U, 1.0F);
        putF32(kInput + 0x18U, 0.0F);
        st.r[0] = kPlayer;
        Require(cheats.ExecuteHook(Sm3dlCheats::kHookAnalogPlayerControlPc, st, sim.Mem, &next),
                "PlayerControl hook must still chain when AnalogMovement disabled");
        st.r[0] = kTarget;
        Require(cheats.ExecuteHook(Sm3dlCheats::kHookAnalogPostInputPc, st, sim.Mem, &next) &&
                getF32(kInput + 0x10U) == 1.0F && getF32(kInput + 0x18U) == 0.0F,
                "Disabling AnalogMovement live must restore native 8-way snapping");
    }

    // 13. AreaObj::isInVolume global sticky ViewCtrlArea hysteresis (prevents
    //     distant vista pop-out on Propeller jumps / box-lip step-backs across all
    //     stages without inflating mFrustum->mFar or activating unvisited rooms)
    //     across ALL 3 build families: EUR/JPN (0), USA (1), and KOR/TWN/CHN (2).
    for (size_t build = 0U; build < Sm3dlCheats::kKnownBuilds.size(); ++build) {
        SyntheticSm3dl sim(build);
        const auto& info = Sm3dlCheats::kKnownBuilds[build];
        Sm3dlCheats cheats;
        Sm3dlCheatConfig offCfg{};
        cheats.Update(sim.Mem, offCfg);

        Require(cheats.GetStats().ViewCtrlAreaHookPatched &&
                !cheats.HasActiveGameplayHooks() &&
                cheats.HandlesPc(Sm3dlCheats::kHookViewCtrlAreaIsInVolumePc) &&
                cheats.HandlesPc(Sm3dlCheats::kHookViewCtrlAreaIsInVolumePostPc) &&
                sim.Mem.GetU32(info.AreaObjIsInVolumeSlot) ==
                    Sm3dlCheats::kHookViewCtrlAreaIsInVolumePc,
                "AreaObj::isInVolume hook must arm even when all cheats are off");

        constexpr uint32_t kStack = 0x09900080U;
        constexpr uint32_t kClipDirector = 0x09901000U;
        constexpr uint32_t kClipJudge = 0x09901100U;
        constexpr uint32_t kFrustum = 0x09901200U;
        constexpr uint32_t kAreaA = 0x09902000U;
        constexpr uint32_t kAreaB = 0x09902100U;
        constexpr uint32_t kPlayerPos = 0x09903000U;
        sim.Mem.MapRange(kStack - 0x80U, 0x180U);
        sim.Mem.MapRange(kClipDirector, 0x40U);
        sim.Mem.MapRange(kClipJudge, 0x40U);
        sim.Mem.MapRange(kFrustum, 0x80U);
        sim.Mem.MapRange(kAreaA, 0x60U);
        sim.Mem.MapRange(kAreaB, 0x60U);
        sim.Mem.MapRange(kPlayerPos, 0x10U);
        sim.Mem.PutU32(kStack + 0x00U, kClipDirector);
        sim.Mem.PutU32(kStack + 0x14U, info.ClippingDirectorAfterViewCtrlPc);
        sim.Mem.PutU32(kClipDirector + 0x04U, kClipJudge);
        sim.Mem.PutU32(kClipJudge + 0x00U, kFrustum);

        const auto putFar = [&](float v) {
            sim.Mem.PutU32(kFrustum + 0x58U, std::bit_cast<uint32_t>(v));
        };
        const auto getFar = [&]() {
            return std::bit_cast<float>(sim.Mem.GetU32(kFrustum + 0x58U));
        };
        const auto putPos = [&](float x, float y, float z) {
            sim.Mem.PutU32(kPlayerPos + 0x00U, std::bit_cast<uint32_t>(x));
            sim.Mem.PutU32(kPlayerPos + 0x04U, std::bit_cast<uint32_t>(y));
            sim.Mem.PutU32(kPlayerPos + 0x08U, std::bit_cast<uint32_t>(z));
        };

        struct FakeState { std::array<uint32_t, 16> r{}; };
        const auto runViewCtrlCheck = [&](uint32_t area, float x, float y, float z,
                                          uint32_t origResult) -> uint32_t {
            putPos(x, y, z);
            FakeState st{};
            st.r[0] = area;
            st.r[1] = kPlayerPos;
            st.r[13] = kStack;
            st.r[14] = info.ViewCtrlAreaUpdateRetPc;
            uint32_t next = 0U;
            Require(cheats.ExecuteHook(Sm3dlCheats::kHookViewCtrlAreaIsInVolumePc, st, sim.Mem, &next) &&
                    next == info.AreaObjIsInVolumeOrigPc &&
                    st.r[13] == kStack - Sm3dlCheats::kViewCtrlFrameBytes &&
                    st.r[14] == Sm3dlCheats::kHookViewCtrlAreaIsInVolumePostPc,
                    "ViewCtrlArea entry hook must push 16-byte post-hook frame and branch to orig");
            st.r[0] = origResult;
            next = 0U;
            Require(cheats.ExecuteHook(Sm3dlCheats::kHookViewCtrlAreaIsInVolumePostPc, st, sim.Mem, &next) &&
                    next == info.ViewCtrlAreaUpdateRetPc &&
                    st.r[13] == kStack,
                    "ViewCtrlArea post-hook must restore sp and return to ViewCtrlAreaUpdateRetPc");
            return st.r[0];
        };

        // Non-ViewCtrlArea caller (e.g. CameraArea / WaterArea) must tail-branch with zero stack mutation.
        putFar(13000.0F);
        putPos(0.0F, 24000.0F, -550.0F);
        {
            FakeState st{};
            st.r[0] = kAreaA;
            st.r[1] = kPlayerPos;
            st.r[13] = kStack;
            st.r[14] = 0x001A0000U;
            uint32_t next = 0U;
            Require(cheats.ExecuteHook(Sm3dlCheats::kHookViewCtrlAreaIsInVolumePc, st, sim.Mem, &next) &&
                    next == info.AreaObjIsInVolumeOrigPc &&
                    st.r[13] == kStack && st.r[14] == 0x001A0000U &&
                    getFar() == 13000.0F &&
                    cheats.GetStats().VistaViewCtrlStickyHolds == 0U,
                    "Non-ViewCtrlArea caller must tail-branch without pushing a post-hook frame");
        }

        // Unvisited ViewCtrlArea returning 0 must stay 0 (occluded rooms stay culled) and mFar stays 13000.0F.
        Require(runViewCtrlCheck(kAreaA, 0.0F, 24000.0F, 100.0F, 0U) == 0U &&
                getFar() == 13000.0F &&
                cheats.GetStats().VistaViewCtrlStickyHolds == 0U,
                "Unvisited ViewCtrlArea returning 0 must remain 0 and leave mFar untouched");

        // Enter AreaA at summit (Z = -550), even while CtrShadowMarginGate caps mFar at 6500.0F.
        putFar(6500.0F);
        Require(runViewCtrlCheck(kAreaA, 0.0F, 24000.0F, -550.0F, 1U) == 1U &&
                getFar() == 6500.0F,
                "Entering ViewCtrlArea must return 1 and leave 6500.0F far plane untouched");

        // Step south past box lip (Z = +50, dz = 600 <= 1500) and Propeller-jump upward
        // (Y = 25800, dy = +1800 <= +4500): AreaA stays sticky ON while unvisited AreaB stays OFF.
        Require(runViewCtrlCheck(kAreaA, 0.0F, 25800.0F, 50.0F, 0U) == 1U &&
                cheats.GetStats().VistaViewCtrlStickyHolds == 1U &&
                getFar() == 6500.0F,
                "Propeller-jumping / stepping past box lip must hold entered ViewCtrlArea active");
        Require(runViewCtrlCheck(kAreaB, 0.0F, 25800.0F, 50.0F, 0U) == 0U &&
                cheats.GetStats().VistaViewCtrlStickyHolds == 1U,
                "Unvisited sibling ViewCtrlArea must remain off while another area is sticky");

        // Dropping past downward margin (dy = -700 < -600) must evict AreaA and return 0.
        Require(runViewCtrlCheck(kAreaA, 0.0F, 23300.0F, -550.0F, 0U) == 0U &&
                cheats.GetStats().VistaViewCtrlStickyHolds == 1U,
                "Dropping below downward grace margin must evict sticky ViewCtrlArea");
        // Once evicted, returning inside the old grace box with orig == 0 must stay 0 until re-entered.
        Require(runViewCtrlCheck(kAreaA, 0.0F, 24000.0F, -500.0F, 0U) == 0U,
                "Evicted ViewCtrlArea must stay off until genuinely re-entered");

        // Re-enter AreaA and verify horizontal grace eviction (> 1500) and upward cap (> +4500).
        Require(runViewCtrlCheck(kAreaA, 100.0F, 1000.0F, 200.0F, 1U) == 1U,
                "Re-entering AreaA must re-record anchor");
        Require(runViewCtrlCheck(kAreaA, 1700.0F, 1000.0F, 200.0F, 0U) == 0U,
                "Moving beyond horizontal grace radius (1600 > 1500) must evict AreaA");
        Require(runViewCtrlCheck(kAreaA, 100.0F, 1000.0F, 200.0F, 1U) == 1U,
                "Re-entering AreaA before upward cap test must succeed");
        Require(runViewCtrlCheck(kAreaA, 100.0F, 5600.0F, 200.0F, 0U) == 0U,
                "Rising beyond upward grace cap (+4600 > +4500) must evict AreaA");

        // Stage transition (entering a new course) must clear all sticky ViewCtrlAreas.
        Require(runViewCtrlCheck(kAreaA, 0.0F, 1000.0F, 0.0F, 1U) == 1U,
                "Re-entering AreaA before stage transition must record anchor");
        constexpr uint32_t kStageNameKoopa = 0x09904000U;
        sim.Mem.PutCString(kStageNameKoopa, "KoopaSecondStage");
        sim.Mem.PutU32(sim.SceneState + 0x20U, kStageNameKoopa);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 25);
        Require(cheats.ObserveStageTransition(sim.Mem),
                "Stage transition to KoopaSecondStage must be observed");
        Require(runViewCtrlCheck(kAreaA, 0.0F, 1000.0F, 0.0F, 0U) == 0U,
                "Stage transition must clear prior stage sticky ViewCtrlAreas");

        // Savestate restore clears sticky state and cleanly re-arms the hook on next Update().
        Require(runViewCtrlCheck(kAreaA, 0.0F, 1000.0F, 0.0F, 1U) == 1U,
                "Recording AreaA before NoteStateRestored must succeed");
        cheats.NoteStateRestored();
        Require(!cheats.GetStats().ViewCtrlAreaHookPatched,
                "NoteStateRestored must clear ViewCtrlAreaHookPatched");
        cheats.Update(sim.Mem, offCfg);
        Require(cheats.GetStats().ViewCtrlAreaHookPatched &&
                sim.Mem.GetU32(info.AreaObjIsInVolumeSlot) ==
                    Sm3dlCheats::kHookViewCtrlAreaIsInVolumePc &&
                runViewCtrlCheck(kAreaA, 0.0F, 1000.0F, 0.0F, 0U) == 0U,
                "Update after NoteStateRestored must re-arm hook with cleared sticky ViewCtrlAreas");
    }

    // 14. Boot & TitleStage virtual RomFS preload ordering, expanded layout/localized/sound
    //     discovery, stream exclusion, and per-file / total budget safety.
    {
        Require(kSm3dlBootPreloadMaxLayoutFileBytes == 256U * 1024U &&
                kSm3dlBootPreloadMaxLocalizedFileBytes == 512U * 1024U &&
                kSm3dlBootPreloadMaxSoundArchiveBytes == 16U * 1024U * 1024U &&
                kSm3dlBootPreloadMaxTotalBytes == 24U * 1024U * 1024U,
                "Boot RomFS preload limits must cover 256 KiB layouts, 512 KiB localized fonts, 16 MiB BCSAR, and 24 MiB total cap");

        struct FakeRomFile {
            uint64_t Offset = 0U;
            std::vector<uint8_t> Bytes;
        };
        struct FakeRomCtx {
            std::unordered_map<std::string, FakeRomFile> Files;
            std::vector<uint64_t> ReadOffsets;
        } ctx;

        // Place files out of declaration order so we can assert strict ascending offset sweep.
        ctx.Files["StageData/TitleStageMap1.szs"] = {0x90000U, {0x59, 0x61, 0x7A, 0x30}};
        ctx.Files["LayoutData/TitleLogo.szs"] = {0x10000U, {0x11, 0x22, 0x33}};
        ctx.Files["LayoutData/WipeFadeBlack.szs"] = {0x15000U, {0x66, 0x77}};
        // 100 KiB Photo layout (<= 256 KiB cap) must now be preloaded.
        ctx.Files["LayoutData/PhotoOpening.szs"] = {
            0x18000U, std::vector<uint8_t>(100U * 1024U, 0x55U)};
        // Oversized layout (> 256 KiB) must still be skipped cleanly.
        ctx.Files["LayoutData/HugeLayout.szs"] = {
            0x1A000U, std::vector<uint8_t>(300U * 1024U, 0x66U)};
        ctx.Files["ObjectData/TitleField.szs"] = {0x40000U, {0xAA, 0xBB}};
        ctx.Files["ObjectData/BlockBrick.szs"] = {0x42000U, {0xCC, 0xDD}};
        // 300 KiB CJK font (<= 512 KiB localized cap) must be preloaded.
        ctx.Files["LocalizedData/JpJapanese/LayoutData/Font.szs"] = {
            0x20000U, std::vector<uint8_t>(300U * 1024U, 0x44U)};
        // Oversized localized file (> 512 KiB) must be skipped cleanly.
        ctx.Files["LocalizedData/JpJapanese/LayoutData/HugeUnused.szs"] = {
            0x25000U, std::vector<uint8_t>(600U * 1024U, 0x77U)};
        // SoundData archive (<= 16 MiB) and explicit boot/menu streams must be preloaded,
        // while arbitrary SoundData/stream/*.bcstm music tracks must NOT be auto-preloaded.
        ctx.Files["SoundData/RedPepperSound.bcsar"] = {
            0xB0000U, std::vector<uint8_t>(4U * 1024U, 0x33U)};
        ctx.Files["SoundData/stream/StmDummy.bcstm"] = {
            0xC0000U, std::vector<uint8_t>(2U * 1024U, 0x22U)};
        ctx.Files["SoundData/stream/STM_BGM_JG_COURSEIN.bcstm"] = {
            0xC8000U, std::vector<uint8_t>(4U * 1024U, 0x24U)};
        ctx.Files["SoundData/stream/STM_BGM_HURRY_UP.bcstm"] = {
            0xCA000U, std::vector<uint8_t>(6U * 1024U, 0x26U)};
        ctx.Files["SoundData/stream/STM_BGM_BEACH.bcstm"] = {
            0xD0000U, std::vector<uint8_t>(8U * 1024U, 0x11U)};
        ctx.Files["StageData/CourseSelectW5StageMap1.szs"] = {
            0x80000U, std::vector<uint8_t>(2U * 1024U, 0x28U)};
        ctx.Files["ObjectData/MarioFire.szs"] = {
            0x48000U, std::vector<uint8_t>(3U * 1024U, 0x2AU)};

        StarboardCtr::TitleRomFsReader reader{};
        reader.Context = &ctx;
        reader.LocateFile = [](void* raw, std::string_view path,
                               uint64_t* outOff, uint64_t* outSz) -> bool {
            auto* c = static_cast<FakeRomCtx*>(raw);
            while (!path.empty() && path.front() == '/') path.remove_prefix(1U);
            const auto it = c->Files.find(std::string(path));
            if (it == c->Files.end()) return false;
            *outOff = it->second.Offset;
            *outSz = it->second.Bytes.size();
            return true;
        };
        reader.ReadRange = [](void* raw, uint64_t absOff,
                              std::span<uint8_t> dst) -> bool {
            auto* c = static_cast<FakeRomCtx*>(raw);
            c->ReadOffsets.push_back(absOff);
            for (const auto& [k, f] : c->Files) {
                if (f.Offset == absOff && f.Bytes.size() == dst.size()) {
                    std::memcpy(dst.data(), f.Bytes.data(), dst.size());
                    return true;
                }
            }
            return false;
        };
        // Mirror CtrLayeredRomFs CollectBaseRomFsPaths: leading '/' on every emitted path.
        reader.ListFiles = [](void* raw, std::string_view dirPrefix,
                              std::vector<std::string>& outPaths) {
            auto* c = static_cast<FakeRomCtx*>(raw);
            for (const auto& [k, f] : c->Files) {
                const std::string full = "/" + k;
                if (dirPrefix.empty() || full.rfind(dirPrefix, 0U) == 0U) {
                    outPaths.push_back(full);
                }
            }
        };

        std::vector<StarboardCtr::TitleVirtualRomFsFile> outFiles;
        BuildSm3dlBootVirtualRomFsFiles(reader, outFiles);
        Require(outFiles.size() == 13U,
                "Boot RomFS preload must include valid boot/title/layout/localized/sound/common-gameplay files and skip oversized or non-boot streams");
        Require(ctx.ReadOffsets.size() == 13U &&
                ctx.ReadOffsets[0] == 0x10000U &&
                ctx.ReadOffsets[1] == 0x15000U &&
                ctx.ReadOffsets[2] == 0x18000U &&
                ctx.ReadOffsets[3] == 0x20000U &&
                ctx.ReadOffsets[4] == 0x40000U &&
                ctx.ReadOffsets[5] == 0x42000U &&
                ctx.ReadOffsets[6] == 0x48000U &&
                ctx.ReadOffsets[7] == 0x80000U &&
                ctx.ReadOffsets[8] == 0x90000U &&
                ctx.ReadOffsets[9] == 0xB0000U &&
                ctx.ReadOffsets[10] == 0xC0000U &&
                ctx.ReadOffsets[11] == 0xC8000U &&
                ctx.ReadOffsets[12] == 0xCA000U,
                "Boot RomFS preload must sweep base RomFS in strictly ascending byte offset order");
        Require(outFiles[0].Path == "LayoutData/TitleLogo.szs" &&
                outFiles[2].Path == "LayoutData/PhotoOpening.szs" &&
                outFiles[2].StaticData.size() == 100U * 1024U &&
                outFiles[3].Path == "LocalizedData/JpJapanese/LayoutData/Font.szs" &&
                outFiles[3].StaticData.size() == 300U * 1024U &&
                outFiles[5].Path == "ObjectData/BlockBrick.szs" &&
                outFiles[6].Path == "ObjectData/MarioFire.szs" &&
                outFiles[7].Path == "StageData/CourseSelectW5StageMap1.szs" &&
                outFiles[8].Path == "StageData/TitleStageMap1.szs" &&
                outFiles[9].Path == "SoundData/RedPepperSound.bcsar" &&
                outFiles[10].Path == "SoundData/stream/StmDummy.bcstm" &&
                outFiles[11].Path == "SoundData/stream/STM_BGM_JG_COURSEIN.bcstm" &&
                outFiles[12].Path == "SoundData/stream/STM_BGM_HURRY_UP.bcstm",
                "Boot RomFS preload output paths and static payload sizes must match");

        // Total RAM budget guard: even with a 15 MiB BCSAR + large layouts, total preloaded
        // bytes must never exceed kSm3dlBootPreloadMaxTotalBytes (24 MiB).
        FakeRomCtx budgetCtx;
        budgetCtx.Files["SoundData/RedPepperSound.bcsar"] = {
            0x200000U, std::vector<uint8_t>(15U * 1024U * 1024U, 0x11U)};
        budgetCtx.Files["ObjectData/MarioAnimation.szs"] = {
            0x100000U, std::vector<uint8_t>(2U * 1024U * 1024U, 0x22U)};
        budgetCtx.Files["ObjectData/MarioAnimationDemo.szs"] = {
            0x180000U, std::vector<uint8_t>(2U * 1024U * 1024U, 0x33U)};
        for (int i = 0; i < 40; ++i) {
            budgetCtx.Files["LayoutData/ExtraLayout" + std::to_string(i) + ".szs"] = {
                static_cast<uint64_t>(0x10000U + i * 0x1000U),
                std::vector<uint8_t>(250U * 1024U, 0x44U)};
        }
        StarboardCtr::TitleRomFsReader budgetReader = reader;
        budgetReader.Context = &budgetCtx;
        std::vector<StarboardCtr::TitleVirtualRomFsFile> budgetOut;
        BuildSm3dlBootVirtualRomFsFiles(budgetReader, budgetOut);
        uint64_t totalBudgetBytes = 0U;
        for (const auto& vf : budgetOut) {
            totalBudgetBytes += vf.StaticData.size();
        }
        Require(totalBudgetBytes > 0U && totalBudgetBytes <= kSm3dlBootPreloadMaxTotalBytes,
                "Boot RomFS preload must strictly enforce the 24 MiB total RAM budget cap");

        // 14b. RAM-tiered preload budget selection across Applet, Lean, Medium, and Full Switch RAM.
        Require(kSm3dlRomFsPreloadBudgetAppletBytes == 16ULL * 1024ULL * 1024ULL &&
                kSm3dlRomFsPreloadBudgetLeanBytes == 24ULL * 1024ULL * 1024ULL &&
                kSm3dlRomFsPreloadBudgetMediumBytes == 48ULL * 1024ULL * 1024ULL &&
                kSm3dlRomFsPreloadBudgetFullBytes == 128ULL * 1024ULL * 1024ULL,
                "SM3DL RAM tier RomFS preload budgets must be 16 / 24 / 48 / 128 MiB");
        Require(SelectSm3dlRomFsPreloadBudgetBytes(440ULL << 20, 380ULL << 20) ==
                    kSm3dlRomFsPreloadBudgetAppletBytes &&
                SelectSm3dlRomFsPreloadBudgetBytes(767ULL << 20, 767ULL << 20) ==
                    kSm3dlRomFsPreloadBudgetAppletBytes &&
                SelectSm3dlRomFsPreloadBudgetBytes(3285ULL << 20, 400ULL << 20) ==
                    kSm3dlRomFsPreloadBudgetAppletBytes &&
                SelectSm3dlRomFsPreloadBudgetBytes(768ULL << 20, 768ULL << 20) ==
                    kSm3dlRomFsPreloadBudgetLeanBytes &&
                SelectSm3dlRomFsPreloadBudgetBytes(1407ULL << 20, 1407ULL << 20) ==
                    kSm3dlRomFsPreloadBudgetLeanBytes &&
                SelectSm3dlRomFsPreloadBudgetBytes(0U, 0U) ==
                    kSm3dlRomFsPreloadBudgetLeanBytes &&
                SelectSm3dlRomFsPreloadBudgetBytes(1408ULL << 20, 1408ULL << 20) ==
                    kSm3dlRomFsPreloadBudgetMediumBytes &&
                SelectSm3dlRomFsPreloadBudgetBytes(3285ULL << 20, 1536ULL << 20) ==
                    kSm3dlRomFsPreloadBudgetMediumBytes &&
                SelectSm3dlRomFsPreloadBudgetBytes(2559ULL << 20, 2559ULL << 20) ==
                    kSm3dlRomFsPreloadBudgetMediumBytes &&
                SelectSm3dlRomFsPreloadBudgetBytes(2560ULL << 20, 2560ULL << 20) ==
                    kSm3dlRomFsPreloadBudgetFullBytes &&
                SelectSm3dlRomFsPreloadBudgetBytes(3189ULL << 20, 3159ULL << 20) ==
                    kSm3dlRomFsPreloadBudgetFullBytes,
                "SelectSm3dlRomFsPreloadBudgetBytes must honor Applet/Lean/Medium/Full thresholds");

        // Zero budget, null callbacks, and partial read failure handling.
        {
            std::vector<StarboardCtr::TitleVirtualRomFsFile> emptyOut;
            const auto zeroStats = BuildSm3dlBootVirtualRomFsFilesWithBudget(reader, emptyOut, 0U);
            Require(emptyOut.empty() && zeroStats.FilesLoaded == 0U && zeroStats.BytesLoaded == 0U,
                    "Zero budget must load 0 virtual RomFS files");

            StarboardCtr::TitleRomFsReader nullReader{};
            const auto nullStats = BuildSm3dlBootVirtualRomFsFilesWithBudget(
                nullReader, emptyOut, kSm3dlRomFsPreloadBudgetFullBytes);
            Require(emptyOut.empty() && nullStats.FilesLoaded == 0U,
                    "Null LocateFile/ReadRange reader must return cleanly with 0 files");

            StarboardCtr::TitleRomFsReader failOneReader = reader;
            failOneReader.ReadRange = [](void* raw, uint64_t absOff,
                                         std::span<uint8_t> dst) -> bool {
                if (absOff == 0x10000U) {
                    return false;
                }
                auto* c = static_cast<FakeRomCtx*>(raw);
                for (const auto& [k, f] : c->Files) {
                    if (f.Offset == absOff && f.Bytes.size() == dst.size()) {
                        std::memcpy(dst.data(), f.Bytes.data(), dst.size());
                        return true;
                    }
                }
                return false;
            };
            std::vector<StarboardCtr::TitleVirtualRomFsFile> partialOut;
            const auto partialStats = BuildSm3dlBootVirtualRomFsFilesWithBudget(
                failOneReader, partialOut, kSm3dlRomFsPreloadBudgetLeanBytes);
            Require(partialStats.FilesFailedRead == 1U && partialStats.FilesLoaded == 12U &&
                    partialOut.size() == 12U,
                    "Single read failure must increment FilesFailedRead without aborting other files");
        }

        // Synthetic 4-tier scaling: Applet (16 MiB) keeps BCSAR + core boot; Lean (24 MiB) stops
        // before Stage 3; Medium (48 MiB) adds Luigi, KoopaSecondStage, bosses & jingles;
        // Full (128 MiB) catches remaining ObjectData while keeping looping BGM streams streamed.
        {
            FakeRomCtx tierCtx;
            tierCtx.Files["SystemData/CreatorClassNameTable.szs"] = {0x01000U, {0x59, 0x61, 0x7A, 0x30}};
            tierCtx.Files["StageData/TitleStageMap1.szs"] = {0x02000U, {0x01, 0x02, 0x03, 0x04}};
            tierCtx.Files["StageData/KoopaSecondStageMap1.szs"] = {0x03000U, {0x11, 0x12, 0x13, 0x14}};
            tierCtx.Files["ObjectData/Mario.szs"] = {
                0x04000U, std::vector<uint8_t>(256U * 1024U, 0xAAU)};
            tierCtx.Files["ObjectData/TitleField.szs"] = {
                0x05000U, std::vector<uint8_t>(128U * 1024U, 0xABU)};
            tierCtx.Files["ObjectData/Luigi.szs"] = {
                0x06000U, std::vector<uint8_t>(256U * 1024U, 0xACU)};
            tierCtx.Files["ObjectData/KoopaFake.szs"] = {
                0x07000U, std::vector<uint8_t>(512U * 1024U, 0xADU)};
            tierCtx.Files["ObjectData/Dossun.szs"] = {
                0x08000U, std::vector<uint8_t>(256U * 1024U, 0xAEU)};
            tierCtx.Files["ObjectData/MiscZebra.szs"] = {
                0x09000U, std::vector<uint8_t>(1900U * 1024U, 0xAFU)};
            tierCtx.Files["SoundData/RedPepperSound.bcsar"] = {
                0x0A000U, std::vector<uint8_t>(15U * 1024U * 1024U, 0x5AU)};
            tierCtx.Files["SoundData/stream/STM_BGM_GOAL_01.bcstm"] = {
                0x0B000U, std::vector<uint8_t>(64U * 1024U, 0x6AU)};
            tierCtx.Files["SoundData/stream/STM_BGM_BEACH.bcstm"] = {
                0x0C000U, std::vector<uint8_t>(64U * 1024U, 0x7AU)};
            // Large non-core actors fill Medium (48 MiB) so MiscZebra stays Full-only.
            for (int i = 0; i < 20; ++i) {
                tierCtx.Files["ObjectData/FortressFiller" + std::to_string(i) + ".szs"] = {
                    static_cast<uint64_t>(0x10000U + i * 0x1000U),
                    std::vector<uint8_t>(1800U * 1024U, static_cast<uint8_t>(0x30U + i))};
            }

            StarboardCtr::TitleRomFsReader tierReader = reader;
            tierReader.Context = &tierCtx;
            const auto hasPath = [](const std::vector<StarboardCtr::TitleVirtualRomFsFile>& files,
                                    std::string_view p) {
                for (const auto& vf : files) {
                    if (vf.Path == p) return true;
                }
                return false;
            };

            std::vector<StarboardCtr::TitleVirtualRomFsFile> appletOut;
            const auto appletSt = BuildSm3dlBootVirtualRomFsFilesWithBudget(
                tierReader, appletOut, kSm3dlRomFsPreloadBudgetAppletBytes);
            Require(appletSt.BytesLoaded <= kSm3dlRomFsPreloadBudgetAppletBytes &&
                    hasPath(appletOut, "SystemData/CreatorClassNameTable.szs") &&
                    hasPath(appletOut, "SoundData/RedPepperSound.bcsar") &&
                    !hasPath(appletOut, "ObjectData/Luigi.szs") &&
                    !hasPath(appletOut, "SoundData/stream/STM_BGM_BEACH.bcstm"),
                    "Applet 16 MiB tier must retain core boot + BCSAR and stay strictly <= 16 MiB");

            std::vector<StarboardCtr::TitleVirtualRomFsFile> leanOut;
            const auto leanSt = BuildSm3dlBootVirtualRomFsFilesWithBudget(
                tierReader, leanOut, kSm3dlRomFsPreloadBudgetLeanBytes);
            Require(leanSt.BytesLoaded <= kSm3dlRomFsPreloadBudgetLeanBytes &&
                    hasPath(leanOut, "ObjectData/TitleField.szs") &&
                    !hasPath(leanOut, "ObjectData/Luigi.szs") &&
                    !hasPath(leanOut, "ObjectData/KoopaFake.szs") &&
                    !hasPath(leanOut, "StageData/KoopaSecondStageMap1.szs") &&
                    !hasPath(leanOut, "SoundData/stream/STM_BGM_GOAL_01.bcstm"),
                    "Lean 24 MiB tier must stay strictly scoped before Stage 3");

            std::vector<StarboardCtr::TitleVirtualRomFsFile> medOut;
            const auto medSt = BuildSm3dlBootVirtualRomFsFilesWithBudget(
                tierReader, medOut, kSm3dlRomFsPreloadBudgetMediumBytes);
            Require(medSt.BytesLoaded <= kSm3dlRomFsPreloadBudgetMediumBytes &&
                    hasPath(medOut, "ObjectData/Luigi.szs") &&
                    hasPath(medOut, "ObjectData/KoopaFake.szs") &&
                    hasPath(medOut, "ObjectData/Dossun.szs") &&
                    hasPath(medOut, "StageData/KoopaSecondStageMap1.szs") &&
                    !hasPath(medOut, "ObjectData/MiscZebra.szs") &&
                    !hasPath(medOut, "SoundData/stream/STM_BGM_BEACH.bcstm"),
                    "Medium 48 MiB tier must preload Luigi, Koopa/Dossun, and StageData while capping <= 48 MiB");

            tierCtx.ReadOffsets.clear();
            std::vector<StarboardCtr::TitleVirtualRomFsFile> fullOut;
            const auto fullSt = BuildSm3dlBootVirtualRomFsFilesWithBudget(
                tierReader, fullOut, kSm3dlRomFsPreloadBudgetFullBytes);
            Require(fullSt.BytesLoaded <= kSm3dlRomFsPreloadBudgetFullBytes &&
                    fullSt.FilesFailedRead == 0U &&
                    hasPath(fullOut, "ObjectData/MiscZebra.szs") &&
                    hasPath(fullOut, "SoundData/stream/STM_BGM_GOAL_01.bcstm") &&
                    !hasPath(fullOut, "SoundData/stream/STM_BGM_BEACH.bcstm"),
                    "Full 128 MiB tier must preload all remaining ObjectData + short jingles and keep looping BGM streamed");
            for (const auto& vf : fullOut) {
                const auto it = tierCtx.Files.find(vf.Path);
                Require(it != tierCtx.Files.end() &&
                        vf.VirtualSize == it->second.Bytes.size() &&
                        vf.StaticData == it->second.Bytes,
                        "Virtual RomFS files must preserve exact unmodified VirtualSize and StaticData");
            }
            for (size_t i = 1U; i < tierCtx.ReadOffsets.size(); ++i) {
                Require(tierCtx.ReadOffsets[i - 1U] < tierCtx.ReadOffsets[i],
                        "Full-tier preload must sweep RomFS in strictly ascending byte-offset order");
            }
        }

        // 14c. Optional real romfs.bin verification (enabled when SM3DL_TEST_ROMFS_PATH is set):
        //      parses the 3DS IVFC Level-3 RomFS directory tree, validates every explicit path
        //      and prefix against real non-empty files, and exercises all 4 RAM tiers.
        if (const char* romfsEnv = std::getenv("SM3DL_TEST_ROMFS_PATH");
            romfsEnv != nullptr && romfsEnv[0] != '\0') {
            std::ifstream f(romfsEnv, std::ios::binary);
            Require(f.good(), "SM3DL_TEST_ROMFS_PATH must open cleanly when set");
            if (f.good()) {
                auto readLe32 = [](const uint8_t* p) noexcept -> uint32_t {
                    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8U) |
                           (static_cast<uint32_t>(p[2]) << 16U) | (static_cast<uint32_t>(p[3]) << 24U);
                };
                auto readLe64 = [&](const uint8_t* p) noexcept -> uint64_t {
                    return static_cast<uint64_t>(readLe32(p)) |
                           (static_cast<uint64_t>(readLe32(p + 4U)) << 32U);
                };
                uint8_t magic[4]{};
                f.read(reinterpret_cast<char*>(magic), 4);
                const uint64_t l3Base =
                    (magic[0] == 'I' && magic[1] == 'V' && magic[2] == 'F' && magic[3] == 'C')
                        ? 0x1000ULL
                        : 0ULL;
                uint8_t hdr[0x28]{};
                f.seekg(static_cast<std::streamoff>(l3Base));
                f.read(reinterpret_cast<char*>(hdr), sizeof(hdr));
                const uint32_t hdrLen = readLe32(hdr + 0x00U);
                const uint32_t dirMetaOff = readLe32(hdr + 0x0CU);
                const uint32_t dirMetaLen = readLe32(hdr + 0x10U);
                const uint32_t fileMetaOff = readLe32(hdr + 0x1CU);
                const uint32_t fileMetaLen = readLe32(hdr + 0x20U);
                const uint32_t dataOff = readLe32(hdr + 0x24U);
                Require(hdrLen == 0x28U && dirMetaLen > 0U && fileMetaLen > 0U,
                        "Real SM3DL romfs.bin must have a valid Level-3 RomFS header");

                std::vector<uint8_t> dirMeta(dirMetaLen);
                std::vector<uint8_t> fileMeta(fileMetaLen);
                f.seekg(static_cast<std::streamoff>(l3Base + dirMetaOff));
                f.read(reinterpret_cast<char*>(dirMeta.data()), static_cast<std::streamsize>(dirMetaLen));
                f.seekg(static_cast<std::streamoff>(l3Base + fileMetaOff));
                f.read(reinterpret_cast<char*>(fileMeta.data()), static_cast<std::streamsize>(fileMetaLen));

                struct RealRomFsIndex {
                    std::unordered_map<std::string, std::pair<uint64_t, uint64_t>> Extents;
                    std::vector<uint64_t> ReadOffsets;
                    bool VerifyRealBytes = false;
                    std::ifstream* Stream = nullptr;
                } realIdx;
                realIdx.Stream = &f;

                constexpr uint32_t kInvalidOff = 0xFFFFFFFFU;
                auto walk = [&](auto& self, uint32_t off, const std::string& prefix) -> void {
                    if (off + 24U > dirMeta.size()) return;
                    const uint32_t childDir = readLe32(dirMeta.data() + off + 8U);
                    const uint32_t childFile = readLe32(dirMeta.data() + off + 12U);
                    const uint32_t nameLen = readLe32(dirMeta.data() + off + 20U);
                    std::string name;
                    for (uint32_t i = 0U; i + 1U < nameLen && off + 24U + i + 1U < dirMeta.size(); i += 2U) {
                        name.push_back(static_cast<char>(dirMeta[off + 24U + i]));
                    }
                    const std::string cur = name.empty()
                                                ? prefix
                                                : (prefix.empty() ? name : (prefix + "/" + name));
                    uint32_t foff = childFile;
                    while (foff != kInvalidOff && foff + 32U <= fileMeta.size()) {
                        const uint32_t fsib = readLe32(fileMeta.data() + foff + 4U);
                        const uint64_t fdataOff = readLe64(fileMeta.data() + foff + 8U);
                        const uint64_t fdataSz = readLe64(fileMeta.data() + foff + 16U);
                        const uint32_t fnameLen = readLe32(fileMeta.data() + foff + 28U);
                        std::string fname;
                        for (uint32_t i = 0U; i + 1U < fnameLen && foff + 32U + i + 1U < fileMeta.size(); i += 2U) {
                            fname.push_back(static_cast<char>(fileMeta[foff + 32U + i]));
                        }
                        const std::string fpath = cur.empty() ? fname : (cur + "/" + fname);
                        realIdx.Extents.emplace(fpath, std::make_pair(l3Base + dataOff + fdataOff, fdataSz));
                        foff = fsib;
                    }
                    uint32_t doff = childDir;
                    while (doff != kInvalidOff && doff + 24U <= dirMeta.size()) {
                        self(self, doff, cur);
                        doff = readLe32(dirMeta.data() + doff + 4U);
                    }
                };
                walk(walk, 0U, "");

                const auto checkRealList = [&](const auto& list, const char* label) {
                    for (std::string_view p : list) {
                        const auto it = realIdx.Extents.find(std::string(p));
                        if (it == realIdx.Extents.end() || it->second.second == 0U) {
                            std::fprintf(stderr, "MISSING in real romfs.bin (%s): %.*s\n",
                                         label, static_cast<int>(p.size()), p.data());
                            ++gFailures;
                        }
                    }
                };
                checkRealList(kSm3dlAppletCoreRomFsPaths, "kSm3dlAppletCoreRomFsPaths");
                checkRealList(kSm3dlTitleActorRomFsPaths, "kSm3dlTitleActorRomFsPaths");
                checkRealList(kSm3dlBootPreloadLargeRomFsPaths, "kSm3dlBootPreloadLargeRomFsPaths");
                checkRealList(kSm3dlBootPreloadSoundArchivePaths, "kSm3dlBootPreloadSoundArchivePaths");
                checkRealList(kSm3dlBootPreloadCommonGameplayPaths, "kSm3dlBootPreloadCommonGameplayPaths");
                checkRealList(kSm3dlCoopAndAnimRomFsPaths, "kSm3dlCoopAndAnimRomFsPaths");
                checkRealList(kSm3dlExtraJingleStreamPaths, "kSm3dlExtraJingleStreamPaths");

                for (std::string_view pref : kSm3dlHotObjectPrefixes) {
                    const std::string_view relPref = pref.substr(1U);
                    size_t hits = 0U;
                    for (const auto& [path, ext] : realIdx.Extents) {
                        if (path.starts_with(relPref) && ext.second > 0U) {
                            ++hits;
                        }
                    }
                    Require(hits > 0U, "Every SM3DL hot object prefix must match real non-empty files in romfs.bin");
                }

                size_t totalNonStreamFiles = 0U;
                for (const auto& [path, ext] : realIdx.Extents) {
                    if (!path.starts_with("SoundData/stream/") && ext.second > 0U) {
                        ++totalNonStreamFiles;
                    }
                }

                StarboardCtr::TitleRomFsReader realReader{};
                realReader.Context = &realIdx;
                realReader.LocateFile = [](void* raw, std::string_view path,
                                           uint64_t* outOff, uint64_t* outSz) -> bool {
                    auto* self = static_cast<RealRomFsIndex*>(raw);
                    while (!path.empty() && path.front() == '/') path.remove_prefix(1U);
                    const auto it = self->Extents.find(std::string(path));
                    if (it == self->Extents.end()) return false;
                    if (outOff != nullptr) *outOff = it->second.first;
                    if (outSz != nullptr) *outSz = it->second.second;
                    return true;
                };
                realReader.ReadRange = [](void* raw, uint64_t absOff,
                                          std::span<uint8_t> dst) -> bool {
                    auto* self = static_cast<RealRomFsIndex*>(raw);
                    self->ReadOffsets.push_back(absOff);
                    if (self->VerifyRealBytes) {
                        self->Stream->seekg(static_cast<std::streamoff>(absOff));
                        self->Stream->read(reinterpret_cast<char*>(dst.data()),
                                           static_cast<std::streamsize>(dst.size()));
                        return self->Stream->good();
                    }
                    return true;
                };
                realReader.ListFiles = [](void* raw, std::string_view dirPrefix,
                                          std::vector<std::string>& outPaths) {
                    auto* self = static_cast<RealRomFsIndex*>(raw);
                    for (const auto& [path, ext] : self->Extents) {
                        (void)ext;
                        std::string full = "/" + path;
                        if (dirPrefix.empty() || full.starts_with(dirPrefix)) {
                            outPaths.push_back(std::move(full));
                        }
                    }
                };

                const std::array<uint64_t, 4U> tiers{{
                    kSm3dlRomFsPreloadBudgetAppletBytes,
                    kSm3dlRomFsPreloadBudgetLeanBytes,
                    kSm3dlRomFsPreloadBudgetMediumBytes,
                    kSm3dlRomFsPreloadBudgetFullBytes,
                }};
                const std::array<const char*, 4U> tierNames{{"Applet", "Lean", "Medium", "Full"}};
                size_t prevLoaded = 0U;
                uint64_t prevBytes = 0U;
                for (size_t t = 0U; t < tiers.size(); ++t) {
                    realIdx.ReadOffsets.clear();
                    realIdx.VerifyRealBytes = (t == 0U);
                    std::vector<StarboardCtr::TitleVirtualRomFsFile> out;
                    const auto st = BuildSm3dlBootVirtualRomFsFilesWithBudget(realReader, out, tiers[t]);
                    std::printf("SM3DL_REAL_ROMFS[%s]: files=%zu bytes=%llu (%.3f MiB / %.0f MiB) skipped=%zu\n",
                                tierNames[t], st.FilesLoaded,
                                static_cast<unsigned long long>(st.BytesLoaded),
                                static_cast<double>(st.BytesLoaded) / (1024.0 * 1024.0),
                                static_cast<double>(tiers[t]) / (1024.0 * 1024.0),
                                st.FilesSkippedBudget);
                    Require(st.FilesLoaded > prevLoaded && st.BytesLoaded > prevBytes &&
                            st.BytesLoaded <= tiers[t] && st.FilesFailedRead == 0U,
                            "Real SM3DL romfs.bin preload must scale monotonically within every RAM tier cap");
                    for (size_t i = 1U; i < realIdx.ReadOffsets.size(); ++i) {
                        Require(realIdx.ReadOffsets[i - 1U] < realIdx.ReadOffsets[i],
                                "Real SM3DL romfs.bin preload must sweep strictly ascending byte offsets");
                    }
                    std::unordered_set<std::string_view> loadedSet;
                    loadedSet.reserve(out.size() * 2U);
                    for (const auto& vf : out) {
                        loadedSet.insert(vf.Path);
                    }
                    if (t == 0U) {
                        bool sawCsarMagic = false;
                        bool sawTitleYaz0 = false;
                        for (const auto& vf : out) {
                            if (vf.Path == "SoundData/RedPepperSound.bcsar" &&
                                vf.StaticData.size() >= 4U &&
                                vf.StaticData[0] == 'C' && vf.StaticData[1] == 'S' &&
                                vf.StaticData[2] == 'A' && vf.StaticData[3] == 'R') {
                                sawCsarMagic = true;
                            }
                            if (vf.Path == "StageData/TitleStageMap1.szs" &&
                                vf.StaticData.size() >= 4U &&
                                vf.StaticData[0] == 'Y' && vf.StaticData[1] == 'a' &&
                                vf.StaticData[2] == 'z' && vf.StaticData[3] == '0') {
                                sawTitleYaz0 = true;
                            }
                        }
                        Require(sawCsarMagic && sawTitleYaz0,
                                "Real romfs.bin Applet preload must read valid CSAR and Yaz0 payloads");
                    } else if (t == 1U) {
                        Require(st.FilesLoaded == 222U &&
                                st.BytesLoaded > 22ULL * 1024ULL * 1024ULL &&
                                st.BytesLoaded < 23ULL * 1024ULL * 1024ULL,
                                "Real romfs.bin Lean 24 MiB tier must preserve exact 222-file ~22.67 MiB set");
                    } else if (t == 2U) {
                        Require(loadedSet.contains("ObjectData/Luigi.szs") &&
                                loadedSet.contains("ObjectData/KoopaFake.szs") &&
                                loadedSet.contains("ObjectData/Dossun.szs") &&
                                loadedSet.contains("StageData/KoopaSecondStageMap1.szs") &&
                                !loadedSet.contains("SoundData/stream/STM_BGM_BEACH.bcstm"),
                                "Real romfs.bin Medium 48 MiB tier must cover Luigi, KoopaSecondStage, bosses, and skip looping BGM");
                    } else if (t == 3U) {
                        size_t nonStreamLoaded = 0U;
                        for (const auto& vf : out) {
                            if (!vf.Path.starts_with("SoundData/stream/")) {
                                ++nonStreamLoaded;
                            }
                        }
                        Require(nonStreamLoaded == totalNonStreamFiles &&
                                !loadedSet.contains("SoundData/stream/STM_BGM_BEACH.bcstm"),
                                "Real romfs.bin Full 128 MiB tier must cover 100% of all non-stream files and leave looping BGM streamed");
                    }
                    prevLoaded = st.FilesLoaded;
                    prevBytes = st.BytesLoaded;
                }
            }
        }
    }

    // 15. Boot prewarm HD texture seeds: unique hashes, valid PICA formats/dims,
    //     55 blocking UI seeds (<= 64 cap) followed by 105 non-blocking TitleStage,
    //     Castle/5-Castle, Creature, WorldMap, and common 3D seeds (<= 160 total cap).
    {
        Require(kSm3dlBlockingBootPrewarmCount == 55U &&
                kSm3dlBlockingBootPrewarmCount <= 64U &&
                kSm3dlBootPrewarmTextures.size() == 160U &&
                kSm3dlBootPrewarmTextures.size() <= 160U,
                "kSm3dlBootPrewarmTextures must fit 55 blocking UI seeds (<= 64) + 105 background world/castle seeds (<= 160)");
        std::unordered_set<uint64_t> seenHashes;
        for (size_t i = 0U; i < kSm3dlBootPrewarmTextures.size(); ++i) {
            const auto& seed = kSm3dlBootPrewarmTextures[i];
            const bool pow2W = seed.Width != 0U && (seed.Width & (seed.Width - 1U)) == 0U;
            const bool pow2H = seed.Height != 0U && (seed.Height & (seed.Height - 1U)) == 0U;
            const bool expectBlockingUi = i < kSm3dlBlockingBootPrewarmCount;
            Require(seed.Hash != 0ULL && seed.UseNewHash && pow2W && pow2H &&
                    seed.Width <= 1024U && seed.Height <= 1024U && seed.NativeFormat <= 13U &&
                    seed.UiTexture == expectBlockingUi && seed.Blocking == expectBlockingUi,
                    "Boot prewarm seeds must place blocking UI seeds first and non-blocking world seeds second");
            Require(seenHashes.insert(seed.Hash).second,
                    "kSm3dlBootPrewarmTextures must not contain duplicate hashes");
        }
        Require(seenHashes.contains(0x5811254e7d4f5210ULL) && // FileSelect / TitleStart MyButtonBasic16x64
                seenHashes.contains(0x984577c6a535afafULL) && // TitleLogo MyTitleDepth1
                seenHashes.contains(0x417005c674ff86f8ULL) && // TitleLogo MyTitleShadow
                seenHashes.contains(0xd38d928bfc5344dfULL) && // WorldMap MyIconGoldFlag
                seenHashes.contains(0x111d3258e1f6f1d2ULL) && // WorldMap MyMapPointBlue
                seenHashes.contains(0xaaf562a971b86089ULL) && // ButtonItemStock MyItemFrame
                seenHashes.contains(0x2f59a5d191b3c527ULL) && // Binoculars MYTelescopeArrow
                seenHashes.contains(0x660f89d824a98f25ULL) && // TitleStage HedgeLeefBasicNoPattern
                seenHashes.contains(0x1f7a3a26dcb0ebe4ULL) && // TitleStage SoilLayerB_LC_dif
                seenHashes.contains(0x21f90eb3b034368cULL) && // TitleStage FieldWalk_dif
                seenHashes.contains(0xce649e4b5c3c795cULL) && // TitleStage BlockBrick001_dif.0
                seenHashes.contains(0x694b11fe5b5d7c01ULL) && // TitleStage MarioBody_dif
                seenHashes.contains(0x72af8d125f5845d3ULL) && // TitleStage MarioHead_dif
                seenHashes.contains(0x3374fc3edefb9be4ULL) && // TitleStage sky001_dif
                seenHashes.contains(0xbdcbb2451f557651ULL) && // TitleStage TitleFlag pole
                seenHashes.contains(0x8e4b0e4851e34e12ULL) && // 5-Castle Dossun (Thwomp)
                seenHashes.contains(0x5e8e12285c64c9acULL) && // 5-Castle KoopaFake (Bowser) dif
                seenHashes.contains(0xf6d06c363619b53eULL) && // 5-Castle KoopaFake (Bowser) spc
                seenHashes.contains(0xe789aed640a8496aULL) && // 5-Castle Lava001_dif
                seenHashes.contains(0x87617ea9a9a6bcadULL),   // WorldMap BasicFloor001_dif
                "Boot prewarm seeds must cover TitleLogo, FileSelect, WorldMap, Binoculars, TitleStage 3D, and Castle/Boss/Enemy textures");
    }

    // 16. SyncRuntimeHooks dirty-mask skip (zero redundant vtable reads in steady state)
    //     and word-accelerated ReadGuestCString across aligned, unaligned, and page-edge strings.
    {
        SyntheticSm3dl sim(0U);
        const auto& info = Sm3dlCheats::kKnownBuilds[0];
        Sm3dlCheats cheats;
        Sm3dlCheatConfig cfg{};
        cfg.Invincible = true;
        cheats.Update(sim.Mem, cfg);
        Require(sim.Mem.GetU32(info.PlayerNoDamageIsNoDamageSlot) ==
                    Sm3dlCheats::kHookPlayerNoDamageIsNoDamagePc,
                "Invincible hook armed before steady-state read check");

        // Steady-state Update with unchanged hook desired mask must skip all mapped vtable slot reads.
        const uint64_t readsBefore = sim.Mem.Reads;
        const uint64_t writesBefore = sim.Mem.Writes;
        cheats.Update(sim.Mem, cfg);
        const uint64_t steadyReads = sim.Mem.Reads - readsBefore;
        // Changing a hook-driving setting triggers SyncRuntimeHooks, reading all 12 mapped vtable slots.
        Sm3dlCheatConfig toggleCfg = cfg;
        toggleCfg.HideTimer = true;
        const uint64_t readsBeforeToggle = sim.Mem.Reads;
        cheats.Update(sim.Mem, toggleCfg);
        const uint64_t toggleReads = sim.Mem.Reads - readsBeforeToggle;
        Require(sim.Mem.Writes >= writesBefore && steadyReads <= 15U &&
                    toggleReads >= steadyReads + 12U,
                "Steady-state SyncRuntimeHooks must skip redundant vtable reads via dirty-mask");
        cheats.Update(sim.Mem, cfg);

        // NoteStateRestored must invalidate dirty-mask so a stale vtable slot is immediately repaired.
        sim.Mem.PutU32(info.PlayerNoDamageIsNoDamageSlot, info.PlayerNoDamageIsNoDamageOrigPc);
        cheats.NoteStateRestored();
        cheats.Update(sim.Mem, cfg);
        Require(sim.Mem.GetU32(info.PlayerNoDamageIsNoDamageSlot) ==
                    Sm3dlCheats::kHookPlayerNoDamageIsNoDamagePc,
                "NoteStateRestored must re-arm SyncRuntimeHooks dirty-mask");

        // Word-accelerated ReadGuestCString: unaligned +1/+2/+3 and right up to an unmapped page boundary.
        constexpr uint32_t kEdgeBase = 0x09A00FF8U;
        sim.Mem.MapRange(kEdgeBase, 8U); // 0x09A00FF8..0x09A00FFF mapped; 0x09A01000 unmapped!
        sim.Mem.PutCString(kEdgeBase + 1U, "Bowser"); // 7 bytes including NUL at +1..+7 (ends exactly at 0x09A00FFF)
        sim.Mem.PutU32(sim.SceneState + 0x20U, kEdgeBase + 1U);
        sim.Mem.PutS32(sim.SceneState + 0x24U, 25);
        Require(cheats.ObserveStageTransition(sim.Mem) &&
                std::string_view(cheats.GetLastStageInfo().StageName.data()) == "Bowser",
                "ReadGuestCString must safely read unaligned strings terminating at an unmapped page edge");
    }

    // 16b. GitHub #106 graphics defaults & one-time safe OTA migration + GitHub #107c
    //      non-gameplay/cutscene stage name classification.
    {
        // Verify kSm3dlDefaultConfigFiles matches calibrated fxaa=1 and v2 post_tune.
        bool sawFxaa = false;
        bool sawPostTune = false;
        for (const auto& file : kSm3dlDefaultConfigFiles) {
            if (file.Filename == "fxaa") {
                sawFxaa = true;
                Require(file.Contents == "1\n",
                        "kSm3dlDefaultConfigFiles must default fxaa to 1");
            } else if (file.Filename == "post_tune") {
                sawPostTune = true;
                Require(file.Contents == kSm3dlDefaultPostTune &&
                            file.Contents.find("cas=0.20") != std::string_view::npos &&
                            file.Contents.find("edgeaa=0.85") != std::string_view::npos,
                        "kSm3dlDefaultConfigFiles must ship calibrated cas=0.20 + edgeaa=0.85 post_tune");
            }
        }
        Require(sawFxaa && sawPostTune,
                "kSm3dlDefaultConfigFiles must include both fxaa and post_tune");

        // Verify Sm3dlMigrateGraphicsDefaultsInDir edge cases, legacy upgrade,
        // custom post_tune preservation, and idempotency after marker creation.
        Require(!Sm3dlMigrateGraphicsDefaultsInDir(nullptr) &&
                !Sm3dlMigrateGraphicsDefaultsInDir(""),
                "graphics defaults migration must reject null/empty path");

        const auto readAll = [](const std::filesystem::path& p) {
            std::ifstream in(p, std::ios::in | std::ios::binary);
            return std::string((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
        };
        const auto writeAll = [](const std::filesystem::path& p, std::string_view s) {
            std::ofstream out(p, std::ios::out | std::ios::binary | std::ios::trunc);
            out.write(s.data(), static_cast<std::streamsize>(s.size()));
        };

        std::error_code ec;
        const std::filesystem::path tmpBase =
            std::filesystem::temp_directory_path(ec) / "sm3dl_gfx_defaults_test";
        std::filesystem::remove_all(tmpBase, ec);
        Require(!Sm3dlMigrateGraphicsDefaultsInDir(tmpBase.string().c_str()),
                "nonexistent config directory must return false without creating directories");

        // (a) Fresh empty config dir -> writes fxaa=1, v2 post_tune, and marker.
        const std::filesystem::path dirFresh = tmpBase / "fresh";
        std::filesystem::create_directories(dirFresh, ec);
        Require(Sm3dlMigrateGraphicsDefaultsInDir(dirFresh.string().c_str()),
                "fresh config dir must run migration once");
        Require(readAll(dirFresh / "fxaa") == "1\n" &&
                readAll(dirFresh / "post_tune") == std::string(kSm3dlDefaultPostTune) &&
                std::filesystem::exists(dirFresh / std::string(kSm3dlGraphicsMigrationMarker), ec),
                "fresh migration must seed fxaa=1, v2 post_tune, and marker");

        // (b) Legacy v0.4.2 OTA config dir (fxaa=0 + exact v1 post_tune with CRLF) -> upgrades both.
        const std::filesystem::path dirLegacy = tmpBase / "legacy";
        std::filesystem::create_directories(dirLegacy, ec);
        writeAll(dirLegacy / "fxaa", " 0 \r\n");
        writeAll(dirLegacy / "post_tune", std::string(kSm3dlLegacyPostTuneV1) + "\r\n");
        Require(Sm3dlMigrateGraphicsDefaultsInDir(dirLegacy.string().c_str()),
                "legacy OTA config dir must run migration once");
        Require(readAll(dirLegacy / "fxaa") == "1\n" &&
                readAll(dirLegacy / "post_tune") == std::string(kSm3dlDefaultPostTune),
                "legacy OTA migration must restore fxaa=1 and upgrade legacy v1 post_tune");

        // (c) Idempotency: user later disables fxaa=0 and edits post_tune -> never overwritten!
        writeAll(dirLegacy / "fxaa", "0\n");
        writeAll(dirLegacy / "post_tune", "look=warm cas=0.10\n");
        Require(!Sm3dlMigrateGraphicsDefaultsInDir(dirLegacy.string().c_str()),
                "marked config dir must skip migration on subsequent boots");
        Require(readAll(dirLegacy / "fxaa") == "0\n" &&
                readAll(dirLegacy / "post_tune") == "look=warm cas=0.10\n",
                "post-migration user Settings edits must never be overwritten");

        // (d) Custom user post_tune before migration -> preserved verbatim while fxaa=0 is fixed!
        const std::filesystem::path dirCustom = tmpBase / "custom";
        std::filesystem::create_directories(dirCustom, ec);
        writeAll(dirCustom / "fxaa", "0\n");
        writeAll(dirCustom / "post_tune", "look=vivid vib=0.25 cas=0.35\n");
        Require(Sm3dlMigrateGraphicsDefaultsInDir(dirCustom.string().c_str()),
                "custom post_tune dir must still run one-time migration");
        Require(readAll(dirCustom / "fxaa") == "1\n" &&
                readAll(dirCustom / "post_tune") == "look=vivid vib=0.25 cas=0.35\n",
                "migration must upgrade broken fxaa=0 while preserving custom user post_tune verbatim");

        std::filesystem::remove_all(tmpBase, ec);

        // GitHub #107c: non-gameplay / cutscene stage name classification.
        Require(Sm3dlCheats::IsNonGameplayStageName("") &&
                Sm3dlCheats::IsNonGameplayStageName("TitleStage") &&
                Sm3dlCheats::IsNonGameplayStageName("DemoOpeningStage") &&
                Sm3dlCheats::IsNonGameplayStageName("DemoEndingStage") &&
                Sm3dlCheats::IsNonGameplayStageName("DemoKoopaStage"),
                "empty, TitleStage, and Demo* stages must classify as non-gameplay");
        Require(!Sm3dlCheats::IsNonGameplayStageName("FirstStage") &&
                !Sm3dlCheats::IsNonGameplayStageName("GrassStage") &&
                !Sm3dlCheats::IsNonGameplayStageName("KoopaSecondStage") &&
                !Sm3dlCheats::IsNonGameplayStageName("MyDemoStage"),
                "playable stages must not classify as non-gameplay");
    }

    // 17. Optional real retail code.bin verification (enabled when SM3DL_TEST_CODE_DIR is set):
    //     loads every *.code.bin dump in SM3DL_TEST_CODE_DIR at 0x00100000 and verifies
    //     100% bit-exact signature match, pairwise exclusivity, all 17 vtable slots,
    //     string tables, runtime hook patch+restore, and fail-closed rejection on mutation.
    if (const char* codeDirEnv = std::getenv("SM3DL_TEST_CODE_DIR");
        codeDirEnv != nullptr && codeDirEnv[0] != '\0') {
        struct FlatCodeMemory {
            enum : uint32_t { kBase = 0x00100000U };
            std::vector<uint8_t> Bytes;
            uint64_t Writes = 0U;

            bool IsMapped(uint32_t addr, size_t size) const noexcept {
                if (addr < kBase) return false;
                const uint64_t off = static_cast<uint64_t>(addr - kBase);
                return off + size <= Bytes.size();
            }
            bool Read8(uint32_t addr, uint8_t* out) const noexcept {
                if (!IsMapped(addr, 1U)) return false;
                *out = Bytes[addr - kBase];
                return true;
            }
            bool Read16(uint32_t addr, uint16_t* out) const noexcept {
                if (!IsMapped(addr, 2U)) return false;
                std::memcpy(out, Bytes.data() + (addr - kBase), 2U);
                return true;
            }
            bool Read32(uint32_t addr, uint32_t* out) const noexcept {
                if (!IsMapped(addr, 4U)) return false;
                std::memcpy(out, Bytes.data() + (addr - kBase), 4U);
                return true;
            }
            bool Write8(uint32_t addr, uint8_t value) noexcept {
                if (!IsMapped(addr, 1U)) return false;
                Bytes[addr - kBase] = value;
                ++Writes;
                return true;
            }
            bool Write16(uint32_t addr, uint16_t value) noexcept {
                if (!IsMapped(addr, 2U)) return false;
                std::memcpy(Bytes.data() + (addr - kBase), &value, 2U);
                ++Writes;
                return true;
            }
            bool Write32(uint32_t addr, uint32_t value) noexcept {
                if (!IsMapped(addr, 4U)) return false;
                std::memcpy(Bytes.data() + (addr - kBase), &value, 4U);
                ++Writes;
                return true;
            }
            bool WriteHostBytes(uint32_t addr, std::span<const uint8_t> data) noexcept {
                if (!IsMapped(addr, data.size())) return false;
                std::memcpy(Bytes.data() + (addr - kBase), data.data(), data.size());
                ++Writes;
                return true;
            }
            uint32_t GetU32(uint32_t addr) const noexcept {
                uint32_t v = 0U;
                (void)Read32(addr, &v);
                return v;
            }
            std::string GetCStr(uint32_t addr, size_t maxLen = 48U) const {
                if (!IsMapped(addr, 1U)) return {};
                const size_t off = static_cast<size_t>(addr - kBase);
                size_t len = 0U;
                while (len < maxLen && off + len < Bytes.size() && Bytes[off + len] != 0U) {
                    ++len;
                }
                return std::string(reinterpret_cast<const char*>(Bytes.data() + off), len);
            }
        };

        std::vector<std::filesystem::path> codeFiles;
        for (const auto& entry : std::filesystem::directory_iterator(codeDirEnv)) {
            if (entry.is_regular_file() && entry.path().filename().string().ends_with(".code.bin")) {
                codeFiles.push_back(entry.path());
            }
        }
        std::sort(codeFiles.begin(), codeFiles.end());
        Require(!codeFiles.empty(), "SM3DL_TEST_CODE_DIR must contain at least one *.code.bin file");

        for (const auto& path : codeFiles) {
            std::ifstream f(path, std::ios::binary | std::ios::ate);
            Require(f.good(), "real code.bin file must open cleanly");
            const auto fileSize = static_cast<size_t>(f.tellg());
            f.seekg(0, std::ios::beg);
            FlatCodeMemory mem;
            mem.Bytes.resize(fileSize);
            f.read(reinterpret_cast<char*>(mem.Bytes.data()), static_cast<std::streamsize>(fileSize));
            Require(f.good() && mem.Bytes.size() >= 0x2F4000U, "real code.bin must read completely");

            // Pairwise signature exclusivity across kKnownBuilds.
            size_t matchCount = 0U;
            size_t matchedIdx = 0U;
            for (size_t b = 0U; b < Sm3dlCheats::kKnownBuilds.size(); ++b) {
                bool ok = true;
                for (const auto& [addr, word] : Sm3dlCheats::kKnownBuilds[b].Words) {
                    if (mem.GetU32(addr) != word) {
                        ok = false;
                        break;
                    }
                }
                if (ok) {
                    ++matchCount;
                    matchedIdx = b;
                }
            }
            Require(matchCount == 1U, "each real retail SM3DL code.bin must match exactly one kKnownBuilds entry");
            if (matchCount != 1U) continue;

            const auto& info = Sm3dlCheats::kKnownBuilds[matchedIdx];
            // Verify all 17 vtable slots hold their exact original function pointers.
            const std::array<std::pair<uint32_t, uint32_t>, 17> slots{{
                {info.PartsMakeActorDeadSlot, info.PartsMakeActorDeadPc},
                {info.KinokoAppearFromStockSlot, info.KinokoAppearFromStockPc},
                {info.BlockPropellerAttackSensorSlot, info.BlockPropellerAttackSensorPc},
                {info.BlockPropellerReceiveMsgSlot, info.BlockPropellerReceiveMsgPc},
                {info.CounterTimeLimitMovementSlot, info.LayoutActorMovementPc},
                {info.ItemStockLayoutMovementSlot, info.LayoutActorMovementPc},
                {info.CoinCounterNrvAppearSlot, info.CoinCounterNrvAppearPc},
                {info.CoinCounterNrvWaitSlot, info.CoinCounterNrvWaitPc},
                {info.CoinCounterNrvHideSlot, info.CoinCounterNrvHidePc},
                {info.PlayerNoDamageIsNoDamageSlot, info.PlayerNoDamageIsNoDamageOrigPc},
                {info.StageResultNrvAppearSlot, info.StageResultNrvAppearPc},
                {info.StageResultNrvCountDownSlot, info.StageResultNrvCountDownPc},
                {info.StageResultNrvEndSlot, info.StageResultNrvEndPc},
                {info.CoinCollectKillSlot, info.CoinCollectKillOrigPc},
                {info.PlayerControlSlot, info.PlayerControlOrigPc},
                {info.AnalogPostInputSlot, info.AnalogPostInputOrigPc},
                {info.AreaObjIsInVolumeSlot, info.AreaObjIsInVolumeOrigPc},
            }};
            for (const auto& [slot, orig] : slots) {
                Require(mem.GetU32(slot) == orig,
                        "real code.bin vtable slot must hold exact BuildInfo original PC");
            }

            // Verify embedded strings byte-for-byte.
            Require(mem.GetCStr(info.WaitCollisionStr) == "Wait" &&
                    mem.GetCStr(info.BlockPropellerStr) == "BlockPropeller" &&
                    mem.GetCStr(info.SuperStarStr) == "SuperStar" &&
                    mem.GetCStr(info.KinokoSuperStr) == "KinokoSuper" &&
                    mem.GetCStr(info.ItemStockNameStr).size() == 16U,
                    "real code.bin embedded strings must match BuildInfo pointers");

            // Fail-closed check: corrupting a single signature word rejects build with 0 writes.
            {
                FlatCodeMemory badMem = mem;
                const uint32_t sigAddr = info.Words[0][0];
                badMem.Write32(sigAddr, info.Words[0][1] ^ 1U);
                badMem.Writes = 0U;
                Sm3dlCheats badCheats;
                Sm3dlCheatConfig allOn{};
                allOn.InfiniteLives = true;
                allOn.FreezeTimer = true;
                allOn.HideTimer = true;
                allOn.ReserveItem = Sm3dlCheats::kReservePropellerBox;
                allOn.AlwaysShowCoins = true;
                allOn.AnalogMovement = true;
                allOn.Invincible = true;
                badCheats.Update(badMem, allOn);
                Require(badCheats.GetStats().SignatureChecked &&
                        !badCheats.GetStats().SignatureMatches &&
                        badMem.Writes == 0U,
                        "mutated signature word in real code.bin must fail closed with 0 writes");
            }

            // Live patch + restore check over the real binary image.
            Sm3dlCheats liveCheats;
            Sm3dlCheatConfig allOn{};
            allOn.InfiniteLives = true;
            allOn.FreezeTimer = true;
            allOn.HideTimer = true;
            allOn.ReserveItem = Sm3dlCheats::kReserveSuperStar;
            allOn.AlwaysShowCoins = true;
            allOn.AnalogMovement = true;
            allOn.Invincible = true;
            liveCheats.Update(mem, allOn);
            Require(liveCheats.GetStats().SignatureMatches &&
                    liveCheats.GetStats().StageInitHookPatched &&
                    liveCheats.GetStats().CoinCollectKillHookPatched &&
                    liveCheats.GetStats().ViewCtrlAreaHookPatched &&
                    liveCheats.GetStats().ReserveDropHookPatched &&
                    liveCheats.GetStats().TimerLayoutHookPatched &&
                    liveCheats.GetStats().StageResultHookPatched &&
                    liveCheats.GetStats().ItemStockLayoutHookPatched &&
                    liveCheats.GetStats().CoinCounterHookPatched &&
                    liveCheats.GetStats().InvincibleHookPatched &&
                    liveCheats.GetStats().AnalogMovementHookPatched,
                    "all cheats + ViewCtrlArea must arm cleanly on real retail code.bin");

            Sm3dlCheatConfig allOff{};
            liveCheats.Update(mem, allOff);
            Require(mem.GetU32(info.KinokoAppearFromStockSlot) == info.KinokoAppearFromStockPc &&
                    mem.GetU32(info.CounterTimeLimitMovementSlot) == info.LayoutActorMovementPc &&
                    mem.GetU32(info.StageResultNrvAppearSlot) == info.StageResultNrvAppearPc &&
                    mem.GetU32(info.StageResultNrvCountDownSlot) == info.StageResultNrvCountDownPc &&
                    mem.GetU32(info.StageResultNrvEndSlot) == info.StageResultNrvEndPc &&
                    mem.GetU32(info.ItemStockLayoutMovementSlot) == info.LayoutActorMovementPc &&
                    mem.GetU32(info.CoinCounterNrvAppearSlot) == info.CoinCounterNrvAppearPc &&
                    mem.GetU32(info.CoinCounterNrvWaitSlot) == info.CoinCounterNrvWaitPc &&
                    mem.GetU32(info.CoinCounterNrvHideSlot) == info.CoinCounterNrvHidePc &&
                    mem.GetU32(info.PlayerNoDamageIsNoDamageSlot) == info.PlayerNoDamageIsNoDamageOrigPc &&
                    mem.GetU32(info.PlayerControlSlot) == info.PlayerControlOrigPc &&
                    mem.GetU32(info.AnalogPostInputSlot) == info.AnalogPostInputOrigPc,
                    "disabling all cheats on real retail code.bin must restore every gameplay vtable slot");
            std::printf("  real code.bin verified (cheats): %s -> build[%zu]\n",
                        path.filename().string().c_str(), matchedIdx);
        }
    }

    if (gFailures == 0) std::printf("sm3dl_cheats_tests: all passed\n");
    return gFailures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
