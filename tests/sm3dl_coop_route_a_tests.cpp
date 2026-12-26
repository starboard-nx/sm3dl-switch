// route_a_check.cpp: WithSm3dlCoop around sm3dl-switch's real cheats
// provider (src/sm3dl_cheats.h, MakeSm3dlCheatsProvider) over the runtime's
// real hook header. Checks that the cheats keep their rows, keys, PCs,
// update test and restore notice, and that co-op rides alongside. Needs
// both header folders (see build.sh).
#include "sm3dl_cheats.h"
#include "sm3dl_coop.h"
#include "sm3dl_coop_word_guest.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <vector>

namespace {

int gChecks = 0;
int gFailures = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        ++gChecks;                                                           \
        if (!(cond)) {                                                       \
            ++gFailures;                                                     \
            std::printf("  FAIL route_a_check.cpp:%d: %s\n", __LINE__, #cond); \
        }                                                                    \
    } while (0)

using namespace coop_check;

int PatchedCoopSlots(WordGuest& g, const co::CoopBuild& b, const StarboardCtr::TitleCheatsProvider& p) {
    int n = 0;
    for (const co::SlotHook& s : AllSlots(b)) {
        n += (g.Words[s.Slot] != s.Original && Sm3dlSwitch::Sm3dlCoopHandlesPc(g.Words[s.Slot]) &&
              p.HandlesPc(g.Words[s.Slot]))
                 ? 1
                 : 0;
    }
    return n;
}

} // namespace

int main() {
    const StarboardCtr::TitleCheatsProvider base = Sm3dlSwitch::MakeSm3dlCheatsProvider();
    const StarboardCtr::TitleCheatsProvider p = Sm3dlSwitch::WithSm3dlCoop(base);
    auto& cheats = Sm3dlSwitch::detail::CheatsState();

    // Rows: the cheats' own first, in order, then co-op's two (Mario & Luigi pairing + P2 damage).
    CHECK(p.Rows.size() == base.Rows.size() + 2U);
    for (std::size_t i = 0; i < base.Rows.size(); ++i) {
        CHECK(p.Rows[i].Key == base.Rows[i].Key && p.Rows[i].Category == base.Rows[i].Category);
    }
    CHECK(p.Rows[base.Rows.size()].Key == "coop_enabled" &&
          p.Rows[base.Rows.size() + 1U].Key == "coop_p2_damage");

    // Keys: the cheats' reach the cheats, co-op's stay with co-op.
    p.OnSettingChanged("cheat_inf_lives", 1);
    CHECK(cheats.Config.InfiniteLives);
    p.OnSettingChanged("cheat_inf_lives", 0);
    CHECK(!cheats.Config.InfiniteLives);
    CHECK(!Sm3dlSwitch::Sm3dlCoopWantsUpdate());
    p.OnSettingChanged("coop_enabled", 1);
    CHECK(Sm3dlSwitch::Sm3dlCoopWantsUpdate() && !cheats.Config.AnyEnabled());

    // PCs: both sets claimed; the cheats' answer is unchanged for theirs.
    for (uint32_t pc = 0xFFFF0200U; pc < 0xFFFF0300U; pc += 4U) {
        CHECK(p.HandlesPc(pc) == base.HandlesPc(pc));
    }
    // And the cheats claim nothing in co-op's range, which co-op would take over.
    for (uint32_t pc = 0xFFFF0300U; pc < 0xFFFF0480U; pc += 4U) {
        CHECK(!base.HandlesPc(pc));
    }
    CHECK(p.HandlesPc(0xFFFF028CU) && p.HandlesPc(0xFFFF0300U));

    // Every build family (EU/JP, NA, KOR/TW/CN): co-op installs all 57 slots,
    // handles hooks, uninstalls cleanly, and handles NoteStateRestored + StageSceneDelete.
    for (std::size_t buildIdx = 0U; buildIdx < co::kCoopBuilds.size(); ++buildIdx) {
        cheats.Engine.NoteStateRestored();
        cheats.Engine.NoteStateRestored();
        WordGuest g;
        const co::CoopBuild& b = co::kCoopBuilds[buildIdx];
        SeedBuild(g, b);
        const StarboardCtr::TitleCheatMemory mem = g.View();
        p.OnSettingChanged("coop_enabled", 1);
        CHECK(p.ShouldUpdate());
        p.Update(mem);
        CHECK(cheats.Engine.GetStats().SignatureChecked && !cheats.Engine.GetStats().SignatureMatches);
        CHECK(PatchedCoopSlots(g, b, p) == static_cast<int>(co::CoopHooks::kSlotCount) &&
              g.GuestRodataWrites == 0);

        // The cheats are idle now; co-op alone keeps the update going, and the
        // cheats get their idle call instead of their update.
        CHECK(!base.ShouldUpdate() && p.ShouldUpdate());
        p.Update(mem);
        CHECK(PatchedCoopSlots(g, b, p) == static_cast<int>(co::CoopHooks::kSlotCount));

        // A cheats PC goes to the cheats (no build matched: not handled), a
        // co-op PC to co-op.
        uint32_t regs[16] = {};
        StarboardCtr::TitleCheatGuestState state{regs};
        uint32_t next = 0U;
        CHECK(!p.ExecuteHook(0xFFFF028CU, state, mem, &next));
        regs[0] = 0x20000000U;
        CHECK(p.ExecuteHook(g.Words[b.CtrlUpdate.Slot], state, mem, &next) && next == b.CtrlUpdate.Original);

        // Off: the next Update takes co-op's slots out; nobody wants updates.
        p.OnSettingChanged("coop_enabled", 0);
        p.Update(mem);
        CHECK(PatchedCoopSlots(g, b, p) == 0 && !p.ShouldUpdate());

        // A load: both hear of it; the cheats re-check their build and co-op
        // looks for a Player 2 until Player 1 has moved a few times without one
        // or the scene ends (here: no frames, then the course scene's delete).
        p.NoteStateRestored();
        CHECK(!cheats.Engine.GetStats().SignatureChecked && Sm3dlSwitch::Sm3dlCoopWantsUpdate());
        CHECK(p.ShouldUpdate());
        for (int i = 0; i < 6; ++i) {
            p.Update(mem);
        }
        CHECK(PatchedCoopSlots(g, b, p) == static_cast<int>(co::CoopHooks::kSlotCount) &&
              g.GuestRodataWrites == 0);
        regs[0] = 0x30000000U;
        CHECK(p.ExecuteHook(g.Words[b.StageSceneDelete.Slot], state, mem, &next) &&
              next == b.StageSceneDelete.Original);
        p.Update(mem);
        CHECK(PatchedCoopSlots(g, b, p) == 0 && g.GuestRodataWrites == 0);
        // Co-op idle again: the gate is the cheats' own (here still on, since
        // their restore work waits for a build this guest does not hold).
        CHECK(!Sm3dlSwitch::Sm3dlCoopWantsUpdate() && p.ShouldUpdate() == base.ShouldUpdate());
    }

    // Optional real retail code.bin verification (SM3DL_TEST_CODE_DIR): verifies
    // cheats + co-op coexist cleanly on EVERY real retail binary with zero slot collisions.
    if (const char* dirEnv = std::getenv("SM3DL_TEST_CODE_DIR");
        dirEnv != nullptr && dirEnv[0] != '\0') {
        struct RealImageGuest {
            enum : uint32_t { kBase = 0x00100000U };
            std::vector<uint8_t> Bytes;
            int GuestRodataWrites = 0;

            static RealImageGuest& Self(void* ctx) noexcept { return *static_cast<RealImageGuest*>(ctx); }
            StarboardCtr::TitleCheatMemory View() noexcept {
                StarboardCtr::TitleCheatMemory m{};
                m.Context = this;
                m.IsMappedFn = [](void* ctx, uint32_t addr, size_t sz) noexcept {
                    return addr >= kBase &&
                           static_cast<uint64_t>(addr - kBase) + sz <= Self(ctx).Bytes.size();
                };
                m.Read32Fn = [](void* ctx, uint32_t addr, uint32_t* out) noexcept {
                    auto& s = Self(ctx);
                    if (addr < kBase || static_cast<uint64_t>(addr - kBase) + 4U > s.Bytes.size()) {
                        return false;
                    }
                    std::memcpy(out, s.Bytes.data() + (addr - kBase), 4U);
                    return true;
                };
                m.Write32Fn = [](void* ctx, uint32_t addr, uint32_t v) noexcept {
                    auto& s = Self(ctx);
                    if (addr >= kRodataBegin && addr < kRodataEnd) {
                        ++s.GuestRodataWrites;
                        return false;
                    }
                    if (addr < kBase || static_cast<uint64_t>(addr - kBase) + 4U > s.Bytes.size()) {
                        return false;
                    }
                    std::memcpy(s.Bytes.data() + (addr - kBase), &v, 4U);
                    return true;
                };
                m.WriteHostBytesFn = [](void* ctx, uint32_t addr, std::span<const uint8_t> d) noexcept {
                    auto& s = Self(ctx);
                    if (addr < kBase || static_cast<uint64_t>(addr - kBase) + d.size() > s.Bytes.size()) {
                        return false;
                    }
                    std::memcpy(s.Bytes.data() + (addr - kBase), d.data(), d.size());
                    return true;
                };
                return m;
            }
        };

        std::vector<std::filesystem::path> files;
        for (const auto& entry : std::filesystem::directory_iterator(dirEnv)) {
            if (entry.is_regular_file() && entry.path().filename().string().ends_with(".code.bin")) {
                files.push_back(entry.path());
            }
        }
        std::sort(files.begin(), files.end());
        CHECK(!files.empty());

        for (const auto& path : files) {
            std::ifstream f(path, std::ios::binary | std::ios::ate);
            CHECK(f.good());
            const auto sz = static_cast<std::size_t>(f.tellg());
            f.seekg(0, std::ios::beg);
            RealImageGuest rg;
            rg.Bytes.resize(sz);
            f.read(reinterpret_cast<char*>(rg.Bytes.data()), static_cast<std::streamsize>(sz));
            CHECK(f.good() && rg.Bytes.size() >= 0x2F4000U);
            const StarboardCtr::TitleCheatMemory mem = rg.View();

            cheats.Engine.NoteStateRestored();
            cheats.Engine.NoteStateRestored();
            p.OnSettingChanged("cheat_invincible", 1);
            p.OnSettingChanged("coop_enabled", 1);
            p.Update(mem);
            CHECK(cheats.Engine.GetStats().SignatureMatches &&
                  cheats.Engine.GetStats().InvincibleHookPatched &&
                  cheats.Engine.GetStats().ViewCtrlAreaHookPatched &&
                  Sm3dlSwitch::Sm3dlCoopReadHudSnapshot().Enabled &&
                  rg.GuestRodataWrites == 0);
            p.OnSettingChanged("cheat_invincible", 0);
            p.OnSettingChanged("coop_enabled", 0);
            p.Update(mem);
            CHECK(!cheats.Engine.GetStats().InvincibleHookPatched &&
                  !Sm3dlSwitch::Sm3dlCoopWantsUpdate() && rg.GuestRodataWrites == 0);
            std::printf("  real code.bin verified (route-A cheats + co-op): %s\n",
                        path.filename().string().c_str());
        }
    }

    std::printf("%d checks, %d failures\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
