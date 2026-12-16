#include "sm3dl_cheats.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>
#include <unordered_map>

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
    uint32_t FileSlot1 = 0x09001000U + 1U * Sm3dlCheats::kFileStride;
    uint32_t SceneState = 0x09002000U;

    explicit SyntheticSm3dl(size_t buildIndex) {
        for (const auto& [addr, word] : Sm3dlCheats::kKnownBuilds[buildIndex].Words) {
            Mem.PutU32(addr, word);
        }
        const uint32_t app = 0x08100000U;
        const uint32_t a1 = 0x08200000U;
        const uint32_t a2 = 0x08300000U;
        const uint32_t a3 = 0x08400000U;
        const uint32_t gameSys = 0x08500000U;
        const uint32_t holder = 0x08600000U;
        const uint32_t fileArray = 0x09001000U;
        Mem.PutU32(Sm3dlCheats::kAppGlobalPtr, app);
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
};

} // namespace

int main() {
    // 1. Default config (all off) performs zero reads and zero writes.
    {
        SyntheticSm3dl sim(0U);
        Sm3dlCheats cheats;
        Sm3dlCheatConfig off{};
        Require(!off.AnyEnabled(), "default cheat config must have AnyEnabled == false");
        cheats.Update(sim.Mem, off);
        Require(sim.Mem.Reads == 0U && sim.Mem.Writes == 0U,
                "disabled cheats must not read or write guest memory");
        Require(!cheats.GetStats().SignatureChecked,
                "disabled cheats must not even probe signature");
    }

    // 2. Both EUR/JPN (build 0) and USA (build 1) verify and apply all cheats cleanly.
    for (size_t build = 0U; build < 2U; ++build) {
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

            // Drop Super Star.
            st.r[13] = kStack;
            st.r[14] = info.UseStockItemAfterMushroomPc;
            st.r[5] = kItemStockRaw - 8U;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropPrePc, st, sim.Mem, &next) &&
                    next == info.AppearSuperStarPc, "Super Star drop calls appearSuperStar");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropPostPc, st, sim.Mem, &next) &&
                    next == info.UseStockItemAfterMushroomPc && st.r[13] == kStack,
                    "Super Star drop restores stack and returns");

            // Switch to Propeller Box: HUD swaps live to 3D Propeller Box icon, and drop equips it.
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

            const uint32_t kPosAddr = 0x09400000U;
            sim.Mem.PutU32(kPosAddr + 0U, std::bit_cast<uint32_t>(10.0F));
            sim.Mem.PutU32(kPosAddr + 4U, std::bit_cast<uint32_t>(200.0F));
            sim.Mem.PutU32(kPosAddr + 8U, std::bit_cast<uint32_t>(30.0F));

            const uint32_t kPlayer = 0x09500000U;
            const uint32_t kPlayerKeeper = 0x09500100U;
            const uint32_t kPlayerArr = 0x09500120U;
            const uint32_t kPlayerSensor = 0x09500200U;
            const uint32_t kPropKeeper = 0x09500300U;
            const uint32_t kPropArr = 0x09500320U;
            const uint32_t kPropSensor = 0x09500400U;
            const uint32_t kBodyStr = 0x003BEF4CU;
            sim.Mem.PutU32(kPlayer + 0x30U, kPlayerKeeper);
            sim.Mem.PutU32(kPlayerKeeper + 0x04U, 1U);
            sim.Mem.PutU32(kPlayerKeeper + 0x08U, kPlayerArr);
            sim.Mem.PutU32(kPlayerArr, kPlayerSensor);
            sim.Mem.PutU32(kPlayerSensor + 0x04U, 1U);
            sim.Mem.PutU32(kProp0 + 0x30U, kPropKeeper);
            sim.Mem.PutU32(kPropKeeper + 0x04U, 1U);
            sim.Mem.PutU32(kPropKeeper + 0x08U, kPropArr);
            sim.Mem.PutU32(kPropArr, kPropSensor);
            sim.Mem.PutU32(kPropSensor + 0x00U, kBodyStr);
            const char bodyName[] = "Body";
            for (uint32_t i = 0U; i < sizeof(bodyName); ++i) {
                sim.Mem.Bytes[kBodyStr + i] = static_cast<uint8_t>(bodyName[i]);
            }

            st.r[13] = kStack;
            st.r[14] = info.UseStockItemAfterMushroomPc;
            st.r[1] = kPosAddr;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropPrePc, st, sim.Mem, &next) &&
                    next == info.SetTransPc && st.r[0] == kProp0,
                    "Propeller drop positions ready BlockPropeller");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterSetTransPc, st, sim.Mem, &next) &&
                    next == info.BlockPropellerAppearPc && st.r[0] == kProp0 &&
                    st.r[14] == Sm3dlCheats::kReserveDropAfterPropAppearPc,
                    "Propeller drop calls BlockPropeller::appear");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterPropAppearPc, st, sim.Mem, &next) &&
                    next == info.GetPlayerActorPc &&
                    st.r[14] == Sm3dlCheats::kReserveDropAfterPropPlayerPc,
                    "Propeller drop queries PlayerActor after appear");
            st.r[0] = kPlayer;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterPropPlayerPc, st, sim.Mem, &next) &&
                    next == info.BlockPropellerReceiveMsgPc && st.r[0] == kProp0 && st.r[1] == 3U &&
                    st.r[2] == kPlayerSensor && st.r[3] == kPropSensor &&
                    st.r[14] == Sm3dlCheats::kReserveDropPostPc,
                    "Propeller drop delivers PlayerTouch msg=3 to equip immediately");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropPostPc, st, sim.Mem, &next) &&
                    next == info.UseStockItemAfterMushroomPc && st.r[13] == kStack,
                    "Propeller drop restores stack and returns");

            // Turning Reserve item OFF while Propeller Box is still sitting in the slot keeps
            // it latched so using it still equips the shown Propeller Box once (not a Mushroom),
            // hides the companion blades immediately on NrvUseItem, never refills, and restores
            // all original vtable entries once consumed.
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
            // Using the stored Propeller Box after toggle-off still equips a Propeller Box!
            st.r[13] = kStack;
            st.r[14] = info.UseStockItemAfterMushroomPc;
            st.r[1] = kPosAddr;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropPrePc, st, sim.Mem, &next) &&
                    next == info.SetTransPc && st.r[0] == kProp0,
                    "stored Propeller Box still drops BlockPropeller once after cheat toggled off");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterSetTransPc, st, sim.Mem, &next) &&
                    next == info.BlockPropellerAppearPc, "latched Propeller Box calls appear");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterPropAppearPc, st, sim.Mem, &next) &&
                    next == info.GetPlayerActorPc, "latched Propeller Box queries PlayerActor");
            st.r[0] = kPlayer;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropAfterPropPlayerPc, st, sim.Mem, &next) &&
                    next == info.BlockPropellerReceiveMsgPc, "latched Propeller Box delivers PlayerTouch");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kReserveDropPostPc, st, sim.Mem, &next) &&
                    next == info.UseStockItemAfterMushroomPc && st.r[13] == kStack,
                    "latched Propeller Box drop returns cleanly");
            // On NrvUseItem (0x3F10D8), blades vanish immediately before NrvNoItem!
            sim.Mem.PutU32(kNerveKeeper + 0x04U, 0x003F10D8U);
            st.r[0] = kStockLayout;
            st.r[13] = kStack;
            st.r[14] = 0x00222222U;
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockMovementPrePc, st, sim.Mem, &next) &&
                    next == info.PartsMakeActorDeadPc && st.r[0] == kPropBladesIcon,
                    "Propeller blades hide immediately on NrvUseItem when box is dropped");
            Require(customCheats.ExecuteHook(Sm3dlCheats::kItemStockAfterBladesPc, st, sim.Mem, &next) &&
                    next == info.LayoutActorMovementPc,
                    "blades hide finishes cleanly");
            // Next Update restores every original vtable entry and returns HasPatchedHooks to false.
            customCheats.Update(sim.Mem, offCfg);
            Require(!customCheats.HasPatchedHooks() &&
                    sim.Mem.GetU32(info.PartsMakeActorDeadSlot) == info.PartsMakeActorDeadPc &&
                    sim.Mem.GetU32(info.KinokoAppearFromStockSlot) == info.KinokoAppearFromStockPc &&
                    sim.Mem.GetU32(info.ItemStockLayoutMovementSlot) == info.LayoutActorMovementPc,
                    "once stored custom item is dropped and blades hidden, all vtables restore cleanly");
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

    // 6. TitleCheatsProvider bridge exposes 4 rows (Always show coins under Display + 3 cheats).
    {
        const auto provider = MakeSm3dlCheatsProvider();
        Require(provider.Rows.size() == 4U && provider.OnSettingChanged != nullptr &&
                provider.ShouldUpdate != nullptr && provider.Update != nullptr &&
                provider.HandlesPc != nullptr && provider.ExecuteHook != nullptr,
                "SM3DL cheats provider must expose 4 rows and hooks");
        Require(provider.Rows[0].Key == "always_show_coins" &&
                provider.Rows[0].Category == "Display",
                "Always show coins must be registered under Display");
        Require(provider.Rows[2].Key == "cheat_freeze_timer" &&
                provider.Rows[2].Options.size() == 3U &&
                provider.Rows[2].Options[2].Name == "Freeze + hide",
                "Freeze timer row must expose off / Freeze / Freeze + hide");
        provider.NoteStateRestored();
        provider.OnSettingChanged("always_show_coins", 0);
        provider.OnSettingChanged("cheat_inf_lives", 0);
        provider.OnSettingChanged("cheat_freeze_timer", 0);
        provider.OnSettingChanged("cheat_reserve_item", 0);
        Require(!provider.ShouldUpdate(), "provider must stay idle when all options are off");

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
    }

    if (gFailures == 0) std::printf("sm3dl_cheats_tests: all passed\n");
    return gFailures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
