// route_a_check.cpp: WithSm3dlCoop around sm3dl-switch's real cheats
// provider (src/sm3dl_cheats.h, MakeSm3dlCheatsProvider) over the runtime's
// real hook header. Checks that the cheats keep their rows, keys, PCs,
// update test and restore notice, and that co-op rides alongside. Needs
// both header folders (see build.sh).
#include "sm3dl_cheats.h"
#include "sm3dl_coop.h"
#include "sm3dl_coop_word_guest.h"

#include <cstdio>
#include <string_view>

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

    // One frame's Update on a guest holding the North America build: the
    // cheats look for their own build (not seeded here) and co-op installs.
    WordGuest g;
    const co::CoopBuild& na = co::kCoopBuilds[1];
    SeedBuild(g, na);
    const StarboardCtr::TitleCheatMemory mem = g.View();
    CHECK(p.ShouldUpdate());
    p.Update(mem);
    CHECK(cheats.Engine.GetStats().SignatureChecked && !cheats.Engine.GetStats().SignatureMatches);
    CHECK(PatchedCoopSlots(g, na, p) == static_cast<int>(co::CoopHooks::kSlotCount) &&
          g.GuestRodataWrites == 0);

    // The cheats are idle now; co-op alone keeps the update going, and the
    // cheats get their idle call instead of their update.
    CHECK(!base.ShouldUpdate() && p.ShouldUpdate());
    p.Update(mem);
    CHECK(PatchedCoopSlots(g, na, p) == static_cast<int>(co::CoopHooks::kSlotCount));

    // A cheats PC goes to the cheats (no build matched: not handled), a
    // co-op PC to co-op.
    uint32_t regs[16] = {};
    StarboardCtr::TitleCheatGuestState state{regs};
    uint32_t next = 0U;
    CHECK(!p.ExecuteHook(0xFFFF028CU, state, mem, &next));
    regs[0] = 0x20000000U;
    CHECK(p.ExecuteHook(g.Words[na.CtrlUpdate.Slot], state, mem, &next) && next == na.CtrlUpdate.Original);

    // Off: the next Update takes co-op's slots out; nobody wants updates.
    p.OnSettingChanged("coop_enabled", 0);
    p.Update(mem);
    CHECK(PatchedCoopSlots(g, na, p) == 0 && !p.ShouldUpdate());

    // A load: both hear of it; the cheats re-check their build and co-op
    // looks for a Player 2 until Player 1 has moved a few times without one
    // or the scene ends (here: no frames, then the course scene's delete).
    p.NoteStateRestored();
    CHECK(!cheats.Engine.GetStats().SignatureChecked && Sm3dlSwitch::Sm3dlCoopWantsUpdate());
    CHECK(p.ShouldUpdate());
    for (int i = 0; i < 6; ++i) {
        p.Update(mem);
    }
    CHECK(PatchedCoopSlots(g, na, p) == static_cast<int>(co::CoopHooks::kSlotCount) &&
          g.GuestRodataWrites == 0);
    regs[0] = 0x30000000U;
    CHECK(p.ExecuteHook(g.Words[na.StageSceneDelete.Slot], state, mem, &next) && next == na.StageSceneDelete.Original);
    p.Update(mem);
    CHECK(PatchedCoopSlots(g, na, p) == 0 && g.GuestRodataWrites == 0);
    // Co-op idle again: the gate is the cheats' own (here still on, since
    // their restore work waits for a build this guest does not hold).
    CHECK(!Sm3dlSwitch::Sm3dlCoopWantsUpdate() && p.ShouldUpdate() == base.ShouldUpdate());

    std::printf("%d checks, %d failures\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
