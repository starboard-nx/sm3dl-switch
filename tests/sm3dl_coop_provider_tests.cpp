// provider_check.cpp: builds sm3dl_coop.h against the runtime's real
// starboard_title_hooks.h and drives the glue through a TitleCheatMemory
// made of the runtime's own function-pointer shape: settings, the update
// gate, install and uninstall of all 24 slots by the host write path, and a
// load with no block. Needs the runtime header folder (see build.sh).
#include "sm3dl_coop.h"
#include "sm3dl_coop_word_guest.h"
#include "starboard_coop_input.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

using namespace coop_check;

int gChecks = 0;
int gFailures = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        ++gChecks;                                                        \
        if (!(cond)) {                                                    \
            ++gFailures;                                                  \
            std::printf("  FAIL provider_check.cpp:%d: %s\n", __LINE__, #cond); \
        }                                                                 \
    } while (0)

void RunBuild(const co::CoopBuild& b) {
    std::printf("%s\n", b.Name);
    WordGuest g;
    g.Words[b.CtrlUpdate.Original] = b.CodeCheckWord;
    const std::vector<co::SlotHook> slots = AllSlots(b);
    for (const co::SlotHook& s : slots) {
        g.Words[s.Slot] = s.Original;
        CHECK(s.Slot >= kRodataBegin && s.Slot < kRodataEnd);
    }
    const std::size_t expectedSlots = co::CoopHooks::kSlotCount;
    CHECK(slots.size() == expectedSlots);
    const StarboardCtr::TitleCheatMemory mem = g.View();

    // Off by default: no update wanted, nothing patched, PCs still claimed.
    CHECK(!Sm3dlSwitch::Sm3dlCoopWantsUpdate());
    // The engine claims the PCs it uses, from the start of its reserved
    // range 0xFFFF0300..0xFFFF047F; the cheats' and the widescreen filter's
    // stay theirs.
    const uint32_t last = 0xFFFF0300U + 4U * (co::CoopHooks::kCount - 1U);
    CHECK(Sm3dlSwitch::Sm3dlCoopHandlesPc(0xFFFF0300U) && Sm3dlSwitch::Sm3dlCoopHandlesPc(last));
    CHECK(!Sm3dlSwitch::Sm3dlCoopHandlesPc(last + 4U) && !Sm3dlSwitch::Sm3dlCoopHandlesPc(0xFFFF0302U));
    CHECK(!Sm3dlSwitch::Sm3dlCoopHandlesPc(0xFFFF028CU) && !Sm3dlSwitch::Sm3dlCoopHandlesPc(0xFFFF0100U));
    CHECK(!Sm3dlSwitch::Sm3dlCoopOnSettingChanged("cheat_invincible", 1));

    // On with P2 unjoined: the next Update patches ONLY the minimal Standby tier
    // (6 slots) through the host path, and controller 2 is Player 2's.
    CHECK(Sm3dlSwitch::Sm3dlCoopOnSettingChanged("coop_enabled", 1));
    CHECK(Sm3dlSwitch::Sm3dlCoopWantsUpdate());
    Sm3dlSwitch::Sm3dlCoopUpdate(mem);
    CHECK(StarboardCtr::CoopExtraPorts() == 1U && Sm3dlSwitch::Sm3dlCoopReadHudSnapshot().Enabled);
    int patched = 0;
    for (const co::SlotHook& s : slots) {
        patched += Sm3dlSwitch::Sm3dlCoopHandlesPc(g.Words[s.Slot]) ? 1 : 0;
    }
    CHECK(patched == static_cast<int>(co::CoopHooks::kStandbySlotCount) &&
          g.GuestRodataWrites == 0 &&
          g.HostWrites == static_cast<int>(co::CoopHooks::kStandbySlotCount));

    // A hook with the engine's guest state view: the controller update for a
    // controller that is not controller 0 goes straight to the original.
    uint32_t regs[16] = {};
    regs[0] = 0x20000000U;
    StarboardCtr::TitleCheatGuestState state{regs};
    uint32_t next = 0U;
    CHECK(Sm3dlSwitch::Sm3dlCoopExecuteHook(g.Words[b.CtrlUpdate.Slot], state, mem, &next));
    CHECK(next == b.CtrlUpdate.Original && regs[15] == b.CtrlUpdate.Original);

    // P2 joining promotes immediately to all 57 slots on OnV1; P2 leaving demotes
    // cleanly back to the 6 Standby slots.
    {
        constexpr uint32_t kMgr = 0x00410000U;
        constexpr uint32_t kArr = 0x00410100U;
        constexpr uint32_t kCtrl0 = 0x00410200U;
        g.Words[b.ControllerManagerPtr] = kMgr;
        g.Words[kMgr + co::kMgrControllerArray] = kArr;
        g.Words[kArr] = kCtrl0;
        static co::Port1Frame sFeed{};
        sFeed = {0U, 0.0F, 0.0F, true, true, true};
        Sm3dlSwitch::Sm3dlCoopSetPort1Source(
            [](void*) noexcept { return sFeed; }, nullptr);
        regs[0] = kCtrl0;
        CHECK(Sm3dlSwitch::Sm3dlCoopExecuteHook(g.Words[b.CtrlUpdate.Slot], state, mem, &next));
        CHECK(next == b.CtrlUpdate.Original);
        int activePatched = 0;
        for (const co::SlotHook& s : slots) {
            activePatched += Sm3dlSwitch::Sm3dlCoopHandlesPc(g.Words[s.Slot]) ? 1 : 0;
        }
        CHECK(activePatched == static_cast<int>(expectedSlots) && g.GuestRodataWrites == 0);

        sFeed = {0U, 0.0F, 0.0F, false, false, false};
        regs[0] = kCtrl0;
        CHECK(Sm3dlSwitch::Sm3dlCoopExecuteHook(g.Words[b.CtrlUpdate.Slot], state, mem, &next));
        int demotedPatched = 0;
        for (const co::SlotHook& s : slots) {
            demotedPatched += Sm3dlSwitch::Sm3dlCoopHandlesPc(g.Words[s.Slot]) ? 1 : 0;
        }
        CHECK(demotedPatched == static_cast<int>(co::CoopHooks::kStandbySlotCount));
        Sm3dlSwitch::Sm3dlCoopSetPort1Source(nullptr, nullptr);
    }

    // Off with no Player 2 out: the next Update takes every slot back.
    CHECK(Sm3dlSwitch::Sm3dlCoopOnSettingChanged("coop_enabled", 0));
    Sm3dlSwitch::Sm3dlCoopUpdate(mem);
    int original = 0;
    for (const co::SlotHook& s : slots) {
        original += g.Words[s.Slot] == s.Original ? 1 : 0;
    }
    CHECK(original == static_cast<int>(expectedSlots) && g.GuestRodataWrites == 0 &&
          !Sm3dlSwitch::Sm3dlCoopWantsUpdate());
    CHECK(StarboardCtr::CoopExtraPorts() == 0U && !Sm3dlSwitch::Sm3dlCoopReadHudSnapshot().Enabled);

    // A load with no block while off: the hooks go in to look for a Player 2
    // and stay in until Player 1 has moved a few times without one or the
    // scene ends (here: no frames run, then the course scene is deleted).
    Sm3dlSwitch::Sm3dlCoopNoteStateRestored();
    CHECK(Sm3dlSwitch::Sm3dlCoopWantsUpdate());
    Sm3dlSwitch::Sm3dlCoopUpdate(mem);
    CHECK(g.Words[b.PlayerMovement.Slot] != b.PlayerMovement.Original);
    for (int i = 0; i < 6; ++i) {
        Sm3dlSwitch::Sm3dlCoopUpdate(mem);
    }
    CHECK(g.Words[b.PlayerMovement.Slot] != b.PlayerMovement.Original && Sm3dlSwitch::Sm3dlCoopWantsUpdate());
    uint32_t sceneRegs[16] = {};
    sceneRegs[0] = 0x30000000U;
    StarboardCtr::TitleCheatGuestState sceneState{sceneRegs};
    CHECK(Sm3dlSwitch::Sm3dlCoopExecuteHook(g.Words[b.StageSceneDelete.Slot], sceneState, mem, &next));
    CHECK(next == b.StageSceneDelete.Original);
    Sm3dlSwitch::Sm3dlCoopUpdate(mem);
    CHECK(g.Words[b.PlayerMovement.Slot] == b.PlayerMovement.Original && !Sm3dlSwitch::Sm3dlCoopWantsUpdate());
    CHECK(Sm3dlSwitch::Sm3dlCoopStats().Relearnt == 0U);
    CHECK(Sm3dlSwitch::Sm3dlCoopPlayer2State() == co::P2State::None);

    // The assist damage row (P2 automatically pairs as the other brother: Mario + Luigi).
    CHECK(!Sm3dlSwitch::Sm3dlCoopOnSettingChanged("coop_player2", 1));
    CHECK(Sm3dlSwitch::Sm3dlCoopOnSettingChanged("coop_p2_damage", 1));
    CHECK(Sm3dlSwitch::Sm3dlCoopOnSettingChanged("coop_p2_damage", 0));
    CHECK(Sm3dlSwitch::kSm3dlCoopRows.size() == 2U &&
          Sm3dlSwitch::kSm3dlCoopRows[0].Options.empty() &&
          Sm3dlSwitch::kSm3dlCoopRows[1].Options.size() == 2U);
}

// A game build the engine has no addresses for (e.g. an unknown or modified
// image): switching co-op on changes nothing in the guest, and the second
// controller is not taken away for a Player 2 that cannot appear.
void TestUnsupportedBuild() {
    std::printf("a build without a co-op table\n");
    WordGuest g;
    // Readable code and data that match neither table: the words where the
    // known builds keep their code check word and slots hold something else.
    for (const co::CoopBuild& b : co::kCoopBuilds) {
        g.Words[b.CtrlUpdate.Original] = b.CodeCheckWord ^ 0x00010000U;
        for (const co::SlotHook& s : AllSlots(b)) {
            g.Words[s.Slot] = s.Original ^ 0x00000100U;
        }
    }
    const std::unordered_map<uint32_t, uint32_t> before = g.Words;
    const StarboardCtr::TitleCheatMemory mem = g.View();
    const StarboardCtr::TitleCheatsProvider provider = Sm3dlSwitch::WithSm3dlCoop({});

    CHECK(Sm3dlSwitch::Sm3dlCoopOnSettingChanged("coop_enabled", 1));
    for (int i = 0; i < 5; ++i) {
        Sm3dlSwitch::Sm3dlCoopUpdate(mem);
    }
    CHECK(g.Words == before && g.HostWrites == 0 && g.GuestWrites == 0 && g.GuestRodataWrites == 0);
    CHECK(StarboardCtr::CoopExtraPorts() == 0U);
    CHECK(!Sm3dlSwitch::Sm3dlCoopReadHudSnapshot().Enabled);
    CHECK(Sm3dlSwitch::Sm3dlCoopPlayer2State() == co::P2State::None);
    CHECK(provider.CurrentModeMarker != nullptr && std::string(provider.CurrentModeMarker()) == "solo");
    char line[128] = {};
    CHECK(provider.FormatPerfMetrics != nullptr && provider.FormatPerfMetrics(line, sizeof line) > 0U);
    CHECK(std::strstr(line, "coop_build=unsupported") != nullptr);

    // A hook PC reached anyway is declined, not run.
    uint32_t regs[16] = {};
    StarboardCtr::TitleCheatGuestState state{regs};
    uint32_t next = 0x1234U;
    CHECK(!Sm3dlSwitch::Sm3dlCoopExecuteHook(0xFFFF0300U, state, mem, &next) && next == 0x1234U);

    // A load in that state patches nothing either.
    Sm3dlSwitch::Sm3dlCoopNoteStateRestored();
    for (int i = 0; i < 3; ++i) {
        Sm3dlSwitch::Sm3dlCoopUpdate(mem);
    }
    CHECK(g.Words == before && g.HostWrites == 0 && g.GuestWrites == 0);

    // Off again: as it was.
    CHECK(Sm3dlSwitch::Sm3dlCoopOnSettingChanged("coop_enabled", 0));
    Sm3dlSwitch::Sm3dlCoopUpdate(mem);
    CHECK(StarboardCtr::CoopExtraPorts() == 0U && g.Words == before);

    // The same process on a known build afterwards: co-op runs.
    WordGuest known;
    const co::CoopBuild& b = co::kCoopBuilds[0];
    known.Words[b.CtrlUpdate.Original] = b.CodeCheckWord;
    for (const co::SlotHook& s : AllSlots(b)) {
        known.Words[s.Slot] = s.Original;
    }
    const StarboardCtr::TitleCheatMemory knownMem = known.View();
    CHECK(Sm3dlSwitch::Sm3dlCoopOnSettingChanged("coop_enabled", 1));
    Sm3dlSwitch::Sm3dlCoopUpdate(knownMem);
    CHECK(known.HostWrites == static_cast<int>(co::CoopHooks::kStandbySlotCount) &&
          StarboardCtr::CoopExtraPorts() == 1U);
    CHECK(Sm3dlSwitch::Sm3dlCoopReadHudSnapshot().Enabled);
    CHECK(Sm3dlSwitch::Sm3dlCoopOnSettingChanged("coop_enabled", 0));
    Sm3dlSwitch::Sm3dlCoopUpdate(knownMem);
    CHECK(StarboardCtr::CoopExtraPorts() == 0U && !Sm3dlSwitch::Sm3dlCoopWantsUpdate());
}

// The Settings rows and their translations: every string a row shows has an
// entry in each of the eleven translated languages, in valid UTF-8, and the
// co-op row says that it is experimental.
void TestSettingsText() {
    std::printf("settings text\n");
    const char* const langs[] = {"de", "fr", "es", "it", "nl", "pt", "ru", "ja", "ko", "zh-Hans", "zh-Hant"};
    auto validUtf8 = [](const char* s) {
        const auto* p = reinterpret_cast<const unsigned char*>(s);
        while (*p != 0U) {
            int extra = 0;
            if (*p < 0x80U) {
                extra = 0;
            } else if ((*p & 0xE0U) == 0xC0U) {
                extra = 1;
            } else if ((*p & 0xF0U) == 0xE0U) {
                extra = 2;
            } else if ((*p & 0xF8U) == 0xF0U) {
                extra = 3;
            } else {
                return false;
            }
            ++p;
            for (int i = 0; i < extra; ++i, ++p) {
                if ((*p & 0xC0U) != 0x80U) {
                    return false;
                }
            }
        }
        return true;
    };
    CHECK(Sm3dlSwitch::kSm3dlCoopRows[0].Label == std::string_view("Two-player co-op (Experimental)"));
    for (const auto& row : Sm3dlSwitch::kSm3dlCoopRows) {
        std::vector<std::string_view> texts{row.Label, row.Description};
        for (const auto& option : row.Options) {
            texts.push_back(option.Name);
        }
        for (const std::string_view text : texts) {
            if (text == "Normal") {
                continue;  // translated by the runtime's shared table
            }
            CHECK(!text.empty());
            for (const char c : text) {
                CHECK(static_cast<unsigned char>(c) < 0x80U);  // English keys are plain ASCII
            }
            CHECK(Sm3dlSwitch::TranslateSm3dlUiText(text, "en") == nullptr);
            for (const char* lang : langs) {
                const char* t = Sm3dlSwitch::TranslateSm3dlUiText(text, lang);
                CHECK(t != nullptr && t[0] != '\0');
                CHECK(t == nullptr || (validUtf8(t) && std::string_view(t) != text));
            }
        }
    }
    // The old label is gone from every table, so no row falls back to English.
    for (const char* lang : langs) {
        CHECK(Sm3dlSwitch::TranslateSm3dlUiText("Two-player co-op", lang) == nullptr);
    }
}

// Player 2's pad: the runtime's port 1 in the guest pad's HID layout ->
// the game's own controller bits and stick floats.
void TestPort1Input() {
    using namespace Sm3dlSwitch;
    std::printf("port 1 input\n");
    CHECK(Sm3dlCoopGameBitsFromHid(0U) == 0U);
    CHECK(Sm3dlCoopGameBitsFromHid(1U << 0U) == 0x1U);       // A
    CHECK(Sm3dlCoopGameBitsFromHid(1U << 1U) == 0x2U);       // B
    CHECK(Sm3dlCoopGameBitsFromHid(1U << 10U) == 0x8U);      // X
    CHECK(Sm3dlCoopGameBitsFromHid(1U << 11U) == 0x10U);     // Y
    CHECK(Sm3dlCoopGameBitsFromHid(1U << 3U) == 0x800U);     // Start
    CHECK(Sm3dlCoopGameBitsFromHid(1U << 2U) == 0x1000U);    // Select
    CHECK(Sm3dlCoopGameBitsFromHid(1U << 9U) == 0x2000U);    // L
    CHECK(Sm3dlCoopGameBitsFromHid(1U << 8U) == 0x4000U);    // R
    CHECK(Sm3dlCoopGameBitsFromHid(1U << 14U) == 0x2000U);   // ZL as L
    CHECK(Sm3dlCoopGameBitsFromHid(1U << 15U) == 0x4000U);   // ZR as R
    CHECK(Sm3dlCoopGameBitsFromHid((1U << 6U) | (1U << 7U) | (1U << 5U) | (1U << 4U)) == 0xF0000U);
    CHECK(Sm3dlCoopGameBitsFromHid(0xF0000000U) == 0xF00000U);  // circle pad directions
    CHECK(Sm3dlCoopGameBitsFromHid(1U << 30U) == 0x100000U && Sm3dlCoopGameBitsFromHid(1U << 28U) == 0x800000U);
    CHECK(Sm3dlCoopGameBitsFromHid((1U << 13U) | (1U << 20U)) == 0U);  // nothing else maps

    auto near = [](float a, float b) { return a - b < 1e-4F && b - a < 1e-4F; };
    CHECK(near(Sm3dlCoopStickFromCirclePad(0, 0).X, 0.0F));
    CHECK(near(Sm3dlCoopStickFromCirclePad(40, 0).X, 0.0F));         // inside the inner radius
    CHECK(near(Sm3dlCoopStickFromCirclePad(145, 0).X, 1.0F));
    CHECK(near(Sm3dlCoopStickFromCirclePad(154, 0).X, 1.0F));        // clipped
    CHECK(near(Sm3dlCoopStickFromCirclePad(-154, 0).X, -1.0F));
    CHECK(near(Sm3dlCoopStickFromCirclePad(0, 154).Y, 1.0F));
    const auto half = Sm3dlCoopStickFromCirclePad(0, -92);              // (92 - 40) / 105, about 0.5
    CHECK(half.X == 0.0F && half.Y < -0.49F && half.Y > -0.51F);
    const auto diag = Sm3dlCoopStickFromCirclePad(109, 109);           // full along the diagonal
    CHECK(near(diag.X, diag.Y) && diag.X * diag.X + diag.Y * diag.Y > 0.99F &&
          diag.X * diag.X + diag.Y * diag.Y < 1.01F);

    StarboardCtr::CoopPortInput in;
    in.GuestButtons = 1U;
    in.CirclePadX = 154;
    auto f = Sm3dlCoopPort1FromInput(in);
    CHECK(!f.Present && f.GameBits == 0U && f.StickX == 0.0F);  // nobody joined: nothing
    in.Joined = true;
    f = Sm3dlCoopPort1FromInput(in);
    CHECK(!f.Present && f.GameBits == 0U);  // joined but the controller is away
    in.Connected = true;
    f = Sm3dlCoopPort1FromInput(in);
    CHECK(f.Present && f.GameBits == 0x1U && near(f.StickX, 1.0F) && f.StickY == 0.0F);

    // The co-op row asks the runtime for one extra port, and gives it back.
    CHECK(Sm3dlCoopOnSettingChanged("coop_enabled", 1) && StarboardCtr::CoopExtraPorts() == 1U);
    StarboardCtr::TitleCheatsProvider base{};
    static int sBaseRestoredCalls = 0;
    sBaseRestoredCalls = 0;
    base.NoteStateRestored = []() noexcept { ++sBaseRestoredCalls; };
    auto wrapped = WithSm3dlCoop(base);
    CHECK(wrapped.SaveStateBlob != nullptr && wrapped.NoteStateRestoredWithBlob != nullptr);
    uint8_t blob[sizeof(co::PersistBlock)]{};
    CHECK(wrapped.SaveStateBlob(blob, sizeof(blob)) == 0U);  // outside a course: nothing to persist
    // Restoring a valid PersistBlock with P2 hidden/waiting must restore P2 on frame 0
    // directly via Update without waiting for kV4 (which dead/hidden actors never run).
    {
        const co::CoopBuild& b = co::kCoopBuilds[0];
        WordGuest g;
        g.Words[b.CtrlUpdate.Original] = b.CodeCheckWord;
        for (const co::SlotHook& s : AllSlots(b)) {
            g.Words[s.Slot] = s.Original;
        }
        constexpr uint32_t kMgr = 0x00410000U;
        constexpr uint32_t kP1 = 0x00420000U;
        constexpr uint32_t kP2 = 0x00430000U;
        constexpr uint32_t kScene = 0x00440000U;
        constexpr uint32_t kBasis = 0x00450000U;
        g.Words[b.ControllerManagerPtr] = kMgr;
        g.Words[kP1] = b.PlayerInit.Slot - co::kVtInit;
        g.Words[kP2] = b.PlayerInit.Slot - co::kVtInit;
        g.Words[kP2 + co::kPlayerActorSize] = b.CtrlUpdate.Slot - co::kVtCtrlUpdate;
        g.Words[kP2 + co::kPlayerActorSize + co::kCtrlManager] = kMgr;
        g.Words[kScene] = b.StageSceneDelete.Slot - co::kVtSceneDelete;
        co::PersistBlock saved{};
        saved.P1 = kP1;
        saved.P2 = kP2;
        saved.Scene = kScene;
        saved.Basis = kBasis;
        saved.State = static_cast<uint8_t>(co::P2State::Hidden);
        std::memcpy(blob, &saved, sizeof(saved));
        wrapped.NoteStateRestoredWithBlob(blob, sizeof(blob));
        CHECK(sBaseRestoredCalls == 1);
        wrapped.Update(g.View());
        CHECK(Sm3dlCoopPlayer2State() == co::P2State::Hidden);
        const auto snap = Sm3dlCoopReadHudSnapshot();
        CHECK(snap.InCourse && snap.State == co::P2State::Hidden);
        uint8_t roundTrip[sizeof(co::PersistBlock)]{};
        CHECK(wrapped.SaveStateBlob(roundTrip, sizeof(roundTrip)) == sizeof(co::PersistBlock));
        co::PersistBlock out{};
        std::memcpy(&out, roundTrip, sizeof(out));
        CHECK(out.P1 == kP1 && out.P2 == kP2 && out.Scene == kScene &&
              out.State == static_cast<uint8_t>(co::P2State::Hidden));
        // World Map PersistBlock round-trips through SaveStateBlob even when P2 == 0.
        constexpr uint32_t kMapP1 = 0x00460000U;
        constexpr uint32_t kMapP2 = 0x00460080U;
        g.Words[kMapP1] = 0x003CDFCCU;
        g.Words[kMapP2] = 0x003CDFCCU;
        co::PersistBlock mapSaved{};
        mapSaved.MapP1 = kMapP1;
        mapSaved.MapP2 = kMapP2;
        mapSaved.MapCategoryAdded = b.LuigiCategoryStr;
        mapSaved.MapFlags = 1U;
        std::memcpy(blob, &mapSaved, sizeof(mapSaved));
        wrapped.NoteStateRestoredWithBlob(blob, sizeof(blob));
        wrapped.Update(g.View());
        CHECK(wrapped.SaveStateBlob(roundTrip, sizeof(roundTrip)) == sizeof(co::PersistBlock));
        std::memcpy(&out, roundTrip, sizeof(out));
        CHECK(out.MapP1 == kMapP1 && out.MapP2 == kMapP2 &&
              out.MapCategoryAdded == b.LuigiCategoryStr && out.MapFlags == 1U);
        // Clean up host state back to outside-course.
        wrapped.NoteStateRestored();
        CHECK(sBaseRestoredCalls == 3);
        wrapped.Update(g.View());
        CHECK(Sm3dlCoopPlayer2State() == co::P2State::None);
    }
    CHECK(wrapped.CurrentModeMarker != nullptr &&
          std::string_view(wrapped.CurrentModeMarker()) == "coop_enabled");
    char perfBuf[256]{};
    CHECK(wrapped.FormatPerfMetrics != nullptr &&
          wrapped.FormatPerfMetrics(perfBuf, sizeof(perfBuf)) > 0U &&
          std::string_view(perfBuf).find("coop=1 coop_cam_steps=") != std::string_view::npos);
    CHECK(Sm3dlCoopOnSettingChanged("coop_enabled", 0) && StarboardCtr::CoopExtraPorts() == 0U);
    CHECK(std::string_view(wrapped.CurrentModeMarker()) == "solo");
    CHECK(!Sm3dlCoopReadPort1(nullptr).Present);
}

// Visual-frame commit sync (zero-lag 60 Hz 3D World bubble):
// - Sm3dlCoopUpdate writes Latest only (never shifting VisPrev/VisCurr early).
// - When delayedPipeline == false, Sm3dlCoopReadHudSnapshot returns Latest immediately.
// - When delayedPipeline == true, Sm3dlCoopOnVisualFrameCommitted shifts VisPrev = VisCurr,
//   VisCurr = Latest, and Sm3dlCoopReadHudSnapshot(alpha) interpolates VisPrev -> VisCurr
//   even while Latest advances to the next logical step.
void TestVisualFrameCommittedSync() {
    std::printf("visual frame committed sync\n");
    using namespace Sm3dlSwitch;
    const co::CoopBuild& b = co::kCoopBuilds[0];
    WordGuest g;
    SeedBuild(g, b);
    constexpr uint32_t kApp = 0x00405000U;
    constexpr uint32_t kMgr = 0x00410000U;
    constexpr uint32_t kP1 = 0x00420000U;
    constexpr uint32_t kP2 = 0x00430000U;
    constexpr uint32_t kP1Pose = 0x00421000U;
    constexpr uint32_t kP2Pose = 0x00431000U;
    constexpr uint32_t kScene = 0x00440000U;
    constexpr uint32_t kBasis = 0x00450000U;
    constexpr uint32_t kMainCam = 0x00452000U;
    g.Words[b.AppPtr] = kApp;
    g.Words[kApp + co::kAppPlayerActor] = kP1;
    g.Words[b.ControllerManagerPtr] = kMgr;
    g.Words[kP1] = b.PlayerInit.Slot - co::kVtInit;
    g.Words[kP2] = b.PlayerInit.Slot - co::kVtInit;
    g.Words[kP1 + co::kActorPoseKeeper] = kP1Pose;
    g.Words[kP2 + co::kActorPoseKeeper] = kP2Pose;
    g.Words[kP2 + co::kPlayerActorSize] = b.CtrlUpdate.Slot - co::kVtCtrlUpdate;
    g.Words[kP2 + co::kPlayerActorSize + co::kCtrlManager] = kMgr;
    g.Words[kScene] = b.StageSceneDelete.Slot - co::kVtSceneDelete;

    auto putVec = [&](uint32_t addr, starboard::coop::Vec3 v) {
        g.Words[addr + 0U] = std::bit_cast<uint32_t>(v.x);
        g.Words[addr + 4U] = std::bit_cast<uint32_t>(v.y);
        g.Words[addr + 8U] = std::bit_cast<uint32_t>(v.z);
    };
    auto setCam = [&](float eyeX, float atX) {
        putVec(kMainCam + co::kLookAtPos, {eyeX, 100.0F, 500.0F});
        putVec(kMainCam + co::kLookAtAt, {atX, 0.0F, 0.0F});
        putVec(kMainCam + co::kLookAtUp, {0.0F, 1.0F, 0.0F});
        uint32_t regs[16] = {};
        regs[0] = kMainCam;
        regs[14] = b.CameraMainReturnPc;
        StarboardCtr::TitleCheatGuestState st{regs};
        uint32_t next = 0U;
        CHECK(Sm3dlCoopExecuteHook(g.Words[b.LookAtCalcView.Slot], st, g.View(), &next));
    };

    CHECK(Sm3dlCoopOnSettingChanged("coop_enabled", 1));
    co::PersistBlock saved{};
    saved.P1 = kP1;
    saved.P2 = kP2;
    saved.Scene = kScene;
    saved.Basis = kBasis;
    saved.State = static_cast<uint8_t>(co::P2State::Active);
    uint8_t blob[sizeof(co::PersistBlock)]{};
    std::memcpy(blob, &saved, sizeof(saved));
    Sm3dlCoopNoteStateRestoredWithBlob(blob, sizeof(blob));

    // Step 1: P1 at x=100, CamEye.x=100 -> commit into delayed pipeline.
    putVec(kP1Pose + co::kPoseTrans, {100.0F, 0.0F, 0.0F});
    putVec(kP2Pose + co::kPoseTrans, {120.0F, 0.0F, 0.0F});
    Sm3dlCoopUpdate(g.View());
    setCam(100.0F, 100.0F);
    Sm3dlCoopUpdate(g.View());
    Sm3dlCoopOnVisualFrameCommitted(true);

    // Step 2: P1 moves to x=200, CamEye.x=200 -> commit into delayed pipeline (VisPrev=100, VisCurr=200).
    putVec(kP1Pose + co::kPoseTrans, {200.0F, 0.0F, 0.0F});
    putVec(kP2Pose + co::kPoseTrans, {220.0F, 0.0F, 0.0F});
    setCam(200.0F, 200.0F);
    Sm3dlCoopUpdate(g.View());
    Sm3dlCoopOnVisualFrameCommitted(true);

    // Step 3: Game thread advances Latest to x=300 WITHOUT committing yet!
    // Delayed pipeline read at alpha=0.5 MUST still interpolate VisPrev(100) -> VisCurr(200) = 150!
    putVec(kP1Pose + co::kPoseTrans, {300.0F, 0.0F, 0.0F});
    putVec(kP2Pose + co::kPoseTrans, {320.0F, 0.0F, 0.0F});
    setCam(300.0F, 300.0F);
    Sm3dlCoopUpdate(g.View());

    auto near = [](float a, float b) { return a - b < 0.5F && b - a < 0.5F; };
    const auto midDelayed = Sm3dlCoopReadHudSnapshot(0.5F);
    CHECK(midDelayed.CamValid && near(midDelayed.CamEye.x, 150.0F) && near(midDelayed.P1Pos.x, 150.0F));
    const auto endDelayed = Sm3dlCoopReadHudSnapshot(1.0F);
    CHECK(near(endDelayed.CamEye.x, 200.0F) && near(endDelayed.P1Pos.x, 200.0F));
    const auto fastActive = Sm3dlCoopReadHudFastFlags();
    CHECK(fastActive.Enabled && fastActive.InCourse && fastActive.CamValid && !fastActive.InPause);

    // Step 3 commit (VisPrev=200, VisCurr=300), followed by a duplicate/stationary
    // commit with no new OnV6 snapshot: VisPrev must collapse to VisCurr (300) so
    // alpha=0.5 holds monotonically at 300 instead of snapping backward to 250!
    Sm3dlCoopOnVisualFrameCommitted(true);
    const auto midStep3 = Sm3dlCoopReadHudSnapshot(0.5F);
    CHECK(near(midStep3.CamEye.x, 250.0F) && near(midStep3.P1Pos.x, 250.0F));
    Sm3dlCoopOnVisualFrameCommitted(true);
    const auto dupHold = Sm3dlCoopReadHudSnapshot(0.5F);
    CHECK(near(dupHold.CamEye.x, 300.0F) && near(dupHold.P1Pos.x, 300.0F) && near(dupHold.P2Pos.x, 320.0F));

    // Camera cut (> 600u CamEye/CamTarget jump while P1/P2 move only +40u):
    // 3D actor positions must stay locked to the post-cut camera (340/360), not
    // half-blended (320/340) against the snapped camera!
    putVec(kP1Pose + co::kPoseTrans, {340.0F, 0.0F, 0.0F});
    putVec(kP2Pose + co::kPoseTrans, {360.0F, 0.0F, 0.0F});
    setCam(1300.0F, 1300.0F);
    Sm3dlCoopUpdate(g.View());
    Sm3dlCoopOnVisualFrameCommitted(true);
    const auto cutSnap = Sm3dlCoopReadHudSnapshot(0.5F);
    CHECK(near(cutSnap.CamEye.x, 1300.0F) && near(cutSnap.P1Pos.x, 340.0F) && near(cutSnap.P2Pos.x, 360.0F));

    // Direct (non-delayed) mode returns Latest (1300/340) immediately at any alpha!
    Sm3dlCoopOnVisualFrameCommitted(false);
    const auto direct = Sm3dlCoopReadHudSnapshot(0.25F);
    CHECK(near(direct.CamEye.x, 1300.0F) && near(direct.P1Pos.x, 340.0F));

    // Clean up back to idle and verify lock-free fast flags clear cleanly.
    Sm3dlCoopNoteStateRestored();
    CHECK(Sm3dlCoopOnSettingChanged("coop_enabled", 0));
    Sm3dlCoopUpdate(g.View());
    {
        uint32_t sceneRegs[16] = {};
        sceneRegs[0] = kScene;
        StarboardCtr::TitleCheatGuestState sceneState{sceneRegs};
        uint32_t next = 0U;
        CHECK(Sm3dlCoopExecuteHook(g.Words[b.StageSceneDelete.Slot], sceneState, g.View(), &next));
        CHECK(next == b.StageSceneDelete.Original);
        Sm3dlCoopUpdate(g.View());
        CHECK(!Sm3dlCoopWantsUpdate());
    }
    const auto fastOff = Sm3dlCoopReadHudFastFlags();
    CHECK(!fastOff.Enabled && !fastOff.InCourse && !fastOff.InMap);
}

void TestRealCodeBinProvider() {
    const char* dirEnv = std::getenv("SM3DL_TEST_CODE_DIR");
    if (dirEnv == nullptr || dirEnv[0] == '\0') {
        return;
    }
    std::printf("real code.bin provider parity\n");
    struct FlatGuest {
        enum : uint32_t { kBase = 0x00100000U };
        std::vector<uint8_t> Bytes;
        int GuestRodataWrites = 0;
        int HostWrites = 0;

        static FlatGuest& Self(void* ctx) noexcept { return *static_cast<FlatGuest*>(ctx); }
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
                ++s.HostWrites;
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
        FlatGuest g;
        g.Bytes.resize(sz);
        f.read(reinterpret_cast<char*>(g.Bytes.data()), static_cast<std::streamsize>(sz));
        CHECK(f.good() && g.Bytes.size() >= 0x2F4000U);
        const std::vector<uint8_t> orig = g.Bytes;
        const StarboardCtr::TitleCheatMemory mem = g.View();

        CHECK(Sm3dlSwitch::Sm3dlCoopOnSettingChanged("coop_enabled", 1));
        Sm3dlSwitch::Sm3dlCoopUpdate(mem);
        CHECK(StarboardCtr::CoopExtraPorts() == 1U && Sm3dlSwitch::Sm3dlCoopReadHudSnapshot().Enabled &&
              g.GuestRodataWrites == 0 &&
              g.HostWrites == static_cast<int>(co::CoopHooks::kStandbySlotCount +
                                               co::kExecuteTableCapacityPatches.size()));

        CHECK(Sm3dlSwitch::Sm3dlCoopOnSettingChanged("coop_enabled", 0));
        Sm3dlSwitch::Sm3dlCoopUpdate(mem);
        CHECK(StarboardCtr::CoopExtraPorts() == 0U && !Sm3dlSwitch::Sm3dlCoopWantsUpdate() &&
              g.Bytes == orig && g.GuestRodataWrites == 0);
        std::printf("  real code.bin verified (provider 57 slots + 13 ExecuteTable): %s\n",
                    path.filename().string().c_str());
    }
}

} // namespace

int main() {
    // One engine per process, as in the port: the builds run one after the
    // other on fresh guests, and the engine finds each build again.
    RunBuild(co::kCoopBuilds[0]);
    RunBuild(co::kCoopBuilds[1]);
    RunBuild(co::kCoopBuilds[2]);
    TestUnsupportedBuild();
    TestSettingsText();
    TestPort1Input();
    TestVisualFrameCommittedSync();
    TestRealCodeBinProvider();
    std::printf("%d checks, %d failures\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
