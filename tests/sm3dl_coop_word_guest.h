// word_guest.h: a sparse guest behind the runtime's TitleCheatMemory
// function-pointer shape, for the provider checks. Its read-only segment
// refuses guest writes, as the game's does; host writes reach it.
#pragma once

#include "sm3dl_coop_hooks.h"
#include "starboard_title_hooks.h"

#include <cstring>
#include <span>
#include <unordered_map>
#include <vector>

namespace coop_check {

namespace co = sm3dl::coop;

inline constexpr uint32_t kRodataBegin = 0x003A2000U;
inline constexpr uint32_t kRodataEnd = 0x003A2000U + 0x0003EE50U;

// Sparse guest words; every image address reads, unknown ones as 0.
struct WordGuest {
    std::unordered_map<uint32_t, uint32_t> Words;
    int GuestRodataWrites = 0;
    int GuestWrites = 0;
    int HostWrites = 0;

    static WordGuest& Self(void* ctx) noexcept { return *static_cast<WordGuest*>(ctx); }
    StarboardCtr::TitleCheatMemory View() noexcept {
        StarboardCtr::TitleCheatMemory m{};
        m.Context = this;
        m.IsMappedFn = [](void*, uint32_t addr, size_t) noexcept { return addr >= 0x00100000U && addr < 0x00500000U; };
        m.Read32Fn = [](void* ctx, uint32_t addr, uint32_t* out) noexcept {
            if (addr < 0x00100000U || addr >= 0x00500000U) {
                return false;
            }
            const auto it = Self(ctx).Words.find(addr);
            *out = it == Self(ctx).Words.end() ? 0U : it->second;
            return true;
        };
        m.Write32Fn = [](void* ctx, uint32_t addr, uint32_t value) noexcept {
            if (addr >= kRodataBegin && addr < kRodataEnd) {
                ++Self(ctx).GuestRodataWrites;
                return false;
            }
            Self(ctx).Words[addr] = value;
            ++Self(ctx).GuestWrites;
            return true;
        };
        m.WriteHostBytesFn = [](void* ctx, uint32_t addr, std::span<const uint8_t> bytes) noexcept {
            if (bytes.size() != 4U) {
                return false;
            }
            uint32_t v = 0U;
            std::memcpy(&v, bytes.data(), 4U);
            Self(ctx).Words[addr] = v;
            ++Self(ctx).HostWrites;
            return true;
        };
        return m;
    }
};

inline std::vector<co::SlotHook> AllSlots(const co::CoopBuild& b) {
    std::vector<co::SlotHook> s{b.CtrlUpdate,         b.CtrlSample,       b.PlayerInit,
                                b.PlayerMovement,     b.PlayerAttackSensor, b.PlayerReceiveMsg,
                                b.LookAtCalcView,     b.LookAtCalcViewSub, b.StageSceneDelete};
    s.insert(s.end(), b.GrabFilter.begin(), b.GrabFilter.end());
    s.push_back(b.PoleMove);
    s.push_back(b.RopeMove);
    s.push_back(b.TreeAMove);
    if (b.PlayerModelAppear.Slot != 0U) {
        s.push_back(b.PlayerModelAppear);
    }
    if (b.CourseSelectMove.Slot != 0U) {
        s.push_back(b.CourseSelectMove);
    }
    if (b.CourseSelectDtor.Slot != 0U) {
        s.push_back(b.CourseSelectDtor);
    }
    s.push_back(b.TreeAChildUpdate);
    s.push_back(b.TreeACalcAnim);
    s.push_back(b.TelescopeMove);
    s.push_back(b.TelescopeCalcAnim);
    s.push_back(b.StateIsJump);
    s.push_back(b.LuigiVoiceApply);
    s.push_back(b.MarioVoiceApply);
    s.push_back(b.KillerGeneratorMove);
    s.push_back(b.DokanMove);
    s.push_back(b.DokanReceiveMsg);
    s.push_back(b.DokanWorldWarpMove);
    s.push_back(b.DokanWorldWarpReceiveMsg);
    s.push_back(b.WarpCubeMove);
    s.push_back(b.WarpCubeReceiveMsg);
    s.push_back(b.WarpDoorMove);
    s.push_back(b.WarpDoorReceiveMsg);
    s.push_back(b.ItemStockNrvWait);
    const co::SlotHook build6[] = {
        b.RopeReceiveMsg,      b.PoleReceiveMsg,     b.TreeAReceiveMsg,  b.TelescopeReceiveMsg,
        b.TrampolineMove,      b.TrampolineReceiveMsg, b.TrampolineControl, b.BlockNoteMove,
        b.BlockNoteReceiveMsg, b.GoalPoleMove,       b.GoalPoleReceiveMsg, b.PlayerSeStartSe,
        b.RailMoveMove,        b.KeyMoveMove,        b.SwingLiftReceiveMsg, b.BoneCoasterReceiveMsg,
    };
    for (const co::SlotHook& h : build6) {
        if (h.Slot != 0U) {
            s.push_back(h);
        }
    }
    return s;
}

// Every slot of a build at its original, plus the build's code check word.
inline void SeedBuild(WordGuest& g, const co::CoopBuild& b) {
    g.Words[b.CtrlUpdate.Original] = b.CodeCheckWord;
    for (const co::SlotHook& s : AllSlots(b)) {
        g.Words[s.Slot] = s.Original;
    }
}

} // namespace coop_check
