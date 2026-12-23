// Read-only diagnostic probe logger for SM3DL co-op live verification.
// Enabled only when config/coop_probe == "1" or SM3DL_COOP_PROBE=1.
#pragma once

#include "sm3dl_coop_hooks.h"

#include <bit>
#include <cstdint>
#include <cstdio>

namespace sm3dl::coop {

struct ProbeSample {
    uint64_t Frame = 0;
    uint32_t RealTrigger = 0;
    uint32_t RealHold = 0;
    uint32_t ShadowTrigger = 0;
    uint32_t ShadowHold = 0;
    uint32_t P1 = 0;
    uint32_t P2 = 0;
    uint32_t Scene = 0;
    uint8_t P2DeadFlag = 0;
    uint32_t P2MissCount = 0;
    float P1X = 0.0F;
    float P1Y = 0.0F;
    float P1Z = 0.0F;
    float P2X = 0.0F;
    float P2Y = 0.0F;
    float P2Z = 0.0F;
    uint32_t MdlIdx = 0;
    uint32_t MdlPtr = 0;
    uint32_t MdlFlags = 0;
    float MdlX = 0.0F;
    float MdlY = 0.0F;
    float MdlZ = 0.0F;
    float BubX = 0.0F;
    float BubY = 0.0F;
    float BubZ = 0.0F;
    float CamEyeX = 0.0F;
    float CamEyeY = 0.0F;
    float CamEyeZ = 0.0F;
    float CamAtX = 0.0F;
    float CamAtY = 0.0F;
    float CamAtZ = 0.0F;
    float CamFovY = 0.0F;
    P2State State = P2State::None;
    BubbleReason Reason = BubbleReason::None;
    uint64_t Revived = 0;
    uint64_t TouchPops = 0;
    uint64_t ManualBubbles = 0;
    uint64_t LivesCharged = 0;
    uint64_t ScopeFaults = 0;
    uint64_t ChainFaults = 0;
    uint64_t Spawned = 0;
    uint64_t SceneEnded = 0;
    uint64_t SceneUnknown = 0;
    uint64_t SceneLost = 0;
    uint64_t Relearnt = 0;
    uint64_t Warped = 0;
    uint64_t PlayerBounces = 0;
    uint64_t PlayerBumps = 0;
    uint64_t GrabsFiltered = 0;
    bool TickFromP2 = false;
    bool OutOfPlay = false;
    uint64_t TicksFromP2 = 0;
    uint64_t OutOfPlayFrames = 0;
    float CamMaxStepDelta = 0.0F;
    uint64_t CamJumpEvents = 0;
    uint64_t CamJitterFlips = 0;

    [[nodiscard]] bool SameShape(const ProbeSample& o) const noexcept {
        return RealTrigger == o.RealTrigger && RealHold == o.RealHold &&
               ShadowTrigger == o.ShadowTrigger && ShadowHold == o.ShadowHold && P2 == o.P2 &&
               P2DeadFlag == o.P2DeadFlag && P2MissCount == o.P2MissCount && State == o.State &&
               Reason == o.Reason && Revived == o.Revived && TouchPops == o.TouchPops &&
               ManualBubbles == o.ManualBubbles && LivesCharged == o.LivesCharged &&
               ScopeFaults == o.ScopeFaults && ChainFaults == o.ChainFaults && Scene == o.Scene &&
               Spawned == o.Spawned && SceneEnded == o.SceneEnded &&
               SceneUnknown == o.SceneUnknown && SceneLost == o.SceneLost && Relearnt == o.Relearnt &&
               Warped == o.Warped && PlayerBounces == o.PlayerBounces &&
               PlayerBumps == o.PlayerBumps && GrabsFiltered == o.GrabsFiltered &&
               TickFromP2 == o.TickFromP2 && OutOfPlay == o.OutOfPlay;
    }
};

class CoopProbe {
  public:
    template <typename Memory>
    [[nodiscard]] ProbeSample Sample(Memory& m, const CoopHooks& engine) noexcept {
        ProbeSample s;
        s.Frame = ++mFrame;
        const CoopBuild* b = engine.Build();
        const auto& snap = engine.HudSnapshot();
        s.State = engine.State();
        s.Reason = engine.CurrentBubbleReason();
        s.Revived = engine.Stats().Revived;
        s.TouchPops = engine.Stats().TouchPops;
        s.ManualBubbles = engine.Stats().ManualBubbles;
        s.LivesCharged = engine.Stats().LivesCharged;
        s.ScopeFaults = engine.Stats().ScopeFaults;
        s.ChainFaults = engine.Stats().ChainFaults;
        s.Spawned = engine.Stats().Spawned;
        s.SceneEnded = engine.Stats().SceneEnded;
        s.SceneUnknown = engine.Stats().SceneUnknown;
        s.SceneLost = engine.Stats().SceneLost;
        s.Relearnt = engine.Stats().Relearnt;
        s.Warped = engine.Stats().Warped;
        s.PlayerBounces = engine.Stats().PlayerBounces;
        s.PlayerBumps = engine.Stats().PlayerBumps;
        s.GrabsFiltered = engine.Stats().GrabsFiltered;
        s.TicksFromP2 = engine.Stats().TicksFromP2;
        s.OutOfPlayFrames = engine.Stats().CameraOutOfPlay;
        const auto& cj = engine.CameraJitter();
        s.CamMaxStepDelta = cj.MaxStepDelta;
        s.CamJumpEvents = cj.JumpEvents;
        s.CamJitterFlips = cj.JitterFlips;
        s.TickFromP2 = s.TicksFromP2 != mLastTicksFromP2;
        s.OutOfPlay = s.OutOfPlayFrames != mLastOutOfPlay;
        mLastTicksFromP2 = s.TicksFromP2;
        mLastOutOfPlay = s.OutOfPlayFrames;
        s.P1 = engine.Player1();
        s.P2 = engine.Player2();
        s.Scene = engine.Scene();
        if (snap.P1PosValid) {
            s.P1X = snap.P1Pos.x;
            s.P1Y = snap.P1Pos.y;
            s.P1Z = snap.P1Pos.z;
        }
        if (snap.CamValid) {
            s.CamEyeX = snap.CamEye.x;
            s.CamEyeY = snap.CamEye.y;
            s.CamEyeZ = snap.CamEye.z;
            s.CamAtX = snap.CamTarget.x;
            s.CamAtY = snap.CamTarget.y;
            s.CamAtZ = snap.CamTarget.z;
            s.CamFovY = snap.CamFovY;
        }
        if (b == nullptr) {
            return s;
        }
        const uint32_t mgr = Word(m, b->ControllerManagerPtr);
        const uint32_t arr = mgr == 0U ? 0U : Word(m, mgr + kMgrControllerArray);
        const uint32_t real = arr == 0U ? 0U : Word(m, arr);
        if (real != 0U) {
            s.RealTrigger = Word(m, real + kCtrlTrigger);
            s.RealHold = Word(m, real + kCtrlHold);
        }
        if (const uint32_t shadow = engine.Shadow(); shadow != 0U) {
            s.ShadowTrigger = Word(m, shadow + kCtrlTrigger);
            s.ShadowHold = Word(m, shadow + kCtrlHold);
        }
        if (s.P2 != 0U) {
            uint32_t flagWord = 0U;
            if (m.Read32(s.P2 + (kActorDeadFlag & ~3U), &flagWord)) {
                s.P2DeadFlag = static_cast<uint8_t>(flagWord >> (8U * (kActorDeadFlag & 3U)));
            }
            const uint32_t state = Word(m, s.P2 + kPlayerStateObject);
            const uint32_t counter = state == 0U ? 0U : Word(m, state + 0x10U);
            s.P2MissCount = counter == 0U ? 0U : Word(m, counter + 0x4U);
            const uint32_t pose = Word(m, s.P2 + kActorPoseKeeper);
            if (pose != 0U) {
                s.P2X = std::bit_cast<float>(Word(m, pose + kPoseTrans));
                s.P2Y = std::bit_cast<float>(Word(m, pose + kPoseTrans + 4U));
                s.P2Z = std::bit_cast<float>(Word(m, pose + kPoseTrans + 8U));
            }
            const uint32_t mh = Word(m, s.P2 + kPlayerModelHolder);
            if (mh != 0U) {
                s.MdlIdx = Word(m, mh + kModelHolderActiveIndex);
                if (s.MdlIdx < 8U) {
                    s.MdlPtr = Word(m, mh + kModelHolderArray + s.MdlIdx * 4U);
                    if (s.MdlPtr != 0U) {
                        const uint32_t f84 = Word(m, s.MdlPtr + 0x54U);
                        const uint32_t f108 = Word(m, s.MdlPtr + 0x6CU) & 0xFFU;
                        const uint32_t mh48 = Word(m, mh + 0x30U) & 0xFFFFU;
                        s.MdlFlags = (f84 & 0xFFFFU) | ((f108 & 0xFFU) << 16U) | ((mh48 & 0xFFU) << 24U);
                        const uint32_t mpose = Word(m, s.MdlPtr + kActorPoseKeeper);
                        if (mpose != 0U) {
                            s.MdlX = std::bit_cast<float>(Word(m, mpose + kPoseTrans));
                            s.MdlY = std::bit_cast<float>(Word(m, mpose + kPoseTrans + 4U));
                            s.MdlZ = std::bit_cast<float>(Word(m, mpose + kPoseTrans + 8U));
                        }
                    }
                }
            }
            if (snap.BubblePosValid) {
                s.BubX = snap.BubblePos.x;
                s.BubY = snap.BubblePos.y;
                s.BubZ = snap.BubblePos.z;
            }
        }
        return s;
    }

    int FormatIfChanged(const ProbeSample& s, char* out, std::size_t size) noexcept {
        if (mHaveLast && s.SameShape(mLast)) {
            return 0;
        }
        mLast = s;
        mHaveLast = true;
        const int n = std::snprintf(
            out, size,
            "coop f=%llu real t=%08x h=%08x shadow t=%08x h=%08x p2=%08x scene=%08x st=%u dead=%u "
            "miss=%u pos=%.2f,%.2f,%.2f revived=%llu charged=%llu scopef=%llu chainf=%llu "
            "spawned=%llu ended=%llu unknown=%llu lost=%llu relearnt=%llu warped=%llu p2tick=%u outplay=%u "
            "p2ticks=%llu outframes=%llu",
            static_cast<unsigned long long>(s.Frame), s.RealTrigger, s.RealHold, s.ShadowTrigger,
            s.ShadowHold, s.P2, s.Scene, static_cast<unsigned>(s.State),
            static_cast<unsigned>(s.P2DeadFlag),
            s.P2MissCount, static_cast<double>(s.P2X), static_cast<double>(s.P2Y),
            static_cast<double>(s.P2Z), static_cast<unsigned long long>(s.Revived),
            static_cast<unsigned long long>(s.LivesCharged),
            static_cast<unsigned long long>(s.ScopeFaults),
            static_cast<unsigned long long>(s.ChainFaults),
            static_cast<unsigned long long>(s.Spawned),
            static_cast<unsigned long long>(s.SceneEnded),
            static_cast<unsigned long long>(s.SceneUnknown),
            static_cast<unsigned long long>(s.SceneLost),
            static_cast<unsigned long long>(s.Relearnt),
            static_cast<unsigned long long>(s.Warped), s.TickFromP2 ? 1U : 0U, s.OutOfPlay ? 1U : 0U,
            static_cast<unsigned long long>(s.TicksFromP2),
            static_cast<unsigned long long>(s.OutOfPlayFrames));
        if (n < 0 || size == 0U) {
            return 0;
        }
        return static_cast<std::size_t>(n) < size ? n : static_cast<int>(size - 1U);
    }

    int FormatLiveLine(const ProbeSample& s, char* out, std::size_t size,
                       uint64_t periodicEvery = 60U) noexcept {
        const bool periodic = (periodicEvery > 0U && s.P2 != 0U && (s.Frame % periodicEvery) == 0U);
        if (mHaveLast && s.SameShape(mLast) && !periodic) {
            return 0;
        }
        mLast = s;
        mHaveLast = true;
        const int n = std::snprintf(
            out, size,
            "COOP_PROBE f=%llu p1=%08x p2=%08x scene=%08x st=%u rsn=%u dead=%u miss=%u "
            "p1pos=%.1f,%.1f,%.1f p2pos=%.1f,%.1f,%.1f m=%u:%08x:%08x@%.1f,%.1f,%.1f b=%.1f,%.1f,%.1f "
            "camE=%.1f,%.1f,%.1f camA=%.1f,%.1f,%.1f fov=%.3f "
            "real=%06x/%06x shdw=%06x/%06x sp=%llu end=%llu rev=%llu tpop=%llu mbub=%llu "
            "bnc=%llu bmp=%llu chg=%llu warp=%llu grab=%llu sf=%llu cf=%llu out=%u "
            "cmax=%.1f cjmp=%llu cjit=%llu",
            static_cast<unsigned long long>(s.Frame), s.P1, s.P2, s.Scene,
            static_cast<unsigned>(s.State), static_cast<unsigned>(s.Reason),
            static_cast<unsigned>(s.P2DeadFlag), s.P2MissCount,
            static_cast<double>(s.P1X), static_cast<double>(s.P1Y), static_cast<double>(s.P1Z),
            static_cast<double>(s.P2X), static_cast<double>(s.P2Y), static_cast<double>(s.P2Z),
            s.MdlIdx, s.MdlPtr, s.MdlFlags,
            static_cast<double>(s.MdlX), static_cast<double>(s.MdlY), static_cast<double>(s.MdlZ),
            static_cast<double>(s.BubX), static_cast<double>(s.BubY), static_cast<double>(s.BubZ),
            static_cast<double>(s.CamEyeX), static_cast<double>(s.CamEyeY), static_cast<double>(s.CamEyeZ),
            static_cast<double>(s.CamAtX), static_cast<double>(s.CamAtY), static_cast<double>(s.CamAtZ),
            static_cast<double>(s.CamFovY),
            s.RealTrigger, s.RealHold, s.ShadowTrigger, s.ShadowHold,
            static_cast<unsigned long long>(s.Spawned), static_cast<unsigned long long>(s.SceneEnded),
            static_cast<unsigned long long>(s.Revived), static_cast<unsigned long long>(s.TouchPops),
            static_cast<unsigned long long>(s.ManualBubbles),
            static_cast<unsigned long long>(s.PlayerBounces),
            static_cast<unsigned long long>(s.PlayerBumps),
            static_cast<unsigned long long>(s.LivesCharged),
            static_cast<unsigned long long>(s.Warped), static_cast<unsigned long long>(s.GrabsFiltered),
            static_cast<unsigned long long>(s.ScopeFaults), static_cast<unsigned long long>(s.ChainFaults),
            s.OutOfPlay ? 1U : 0U,
            static_cast<double>(s.CamMaxStepDelta),
            static_cast<unsigned long long>(s.CamJumpEvents),
            static_cast<unsigned long long>(s.CamJitterFlips));
        if (n < 0 || size == 0U) {
            return 0;
        }
        return static_cast<std::size_t>(n) < size ? n : static_cast<int>(size - 1U);
    }

  private:
    template <typename Memory>
    static uint32_t Word(Memory& m, uint32_t addr) noexcept {
        uint32_t v = 0U;
        return addr != 0U && m.Read32(addr, &v) ? v : 0U;
    }

    uint64_t mFrame = 0;
    uint64_t mLastTicksFromP2 = 0;
    uint64_t mLastOutOfPlay = 0;
    ProbeSample mLast{};
    bool mHaveLast = false;
};

} // namespace sm3dl::coop
