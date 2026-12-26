// coop_hooks_test.cpp: host tests for sm3dl_coop_hooks.h.
//
// A model guest stands in for the recompiled game: guest memory regions, an
// ARM register file and a dispatch loop that, like the runtime, sends a
// synthetic PC to ExecuteHook and any other PC to the function at that
// address. Every guest function the hooks reach is modelled at its real
// address (from sm3dl_coop_build.h) with the behaviour docs/coop/README.md
// describes, so the hooks run through the same calls, return addresses and
// vtable slots as in the game. Each scenario runs on both builds.
#include "sm3dl_coop_hooks.h"
#include "sm3dl_coop_probe.h"

#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <limits>
#include <new>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace co = sm3dl::coop;
namespace sc = starboard::coop;

// The PCs a patched vtable slot holds are part of a full save state, so the
// entry hooks keep their places; new chain steps go after the grab filter.
static_assert(co::CoopHooks::kV1 == 0U && co::CoopHooks::kV2 == 1U && co::CoopHooks::kV3 == 2U);
static_assert(co::CoopHooks::kV4 == 14U && co::CoopHooks::kV5Attack == 15U && co::CoopHooks::kV5Receive == 16U);
static_assert(co::CoopHooks::kV6 == 38U && co::CoopHooks::kV8 == 39U && co::CoopHooks::kV7First == 41U);
static_assert(co::CoopHooks::kTickAfterHolder == co::CoopHooks::kV7First + 15U);

namespace {

int gChecks = 0;
int gFailures = 0;

#define CHECK(cond)                                                                     \
    do {                                                                                \
        ++gChecks;                                                                      \
        if (!(cond)) {                                                                  \
            ++gFailures;                                                                \
            std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
        }                                                                               \
    } while (0)

constexpr uint32_t kImageBase = 0x00100000U;
constexpr uint32_t kImageSize = 0x00400000U;
constexpr uint32_t kHeapBase = 0x20000000U;
constexpr uint32_t kHeapSize = 0x00100000U;
constexpr uint32_t kStackBase = 0x0FF00000U;
constexpr uint32_t kStackSize = 0x00010000U;
constexpr uint32_t kStackTop = kStackBase + kStackSize - 0x100U;
// Each scene gets a fresh heap at the same base, as the game's scene heap
// does, so a new scene's objects land where the old one's were.
constexpr uint32_t kSceneHeapBase = 0x30000000U;
constexpr uint32_t kSceneHeapSize = 0x00100000U;
constexpr uint8_t kPoisonByte = 0xA5U;

// Model-only functions, at addresses no build entry uses.
constexpr uint32_t kFnMakeAlive = 0x00100010U;
constexpr uint32_t kFnMakeDead = 0x00100014U;
constexpr uint32_t kFnIsDead = 0x00100018U;
constexpr uint32_t kStateVt = 0x00100100U;

// Model-only fields, inside the 0x15C-byte objects but clear of known offsets.
constexpr uint32_t kRecInit = 0x100U;       // PlayerActor: init ran
constexpr uint32_t kRecLuigi = 0x104U;      // PlayerActor: save flag seen by init
constexpr uint32_t kRecInfo = 0x108U;       // PlayerActor: init info pointer
constexpr uint32_t kRecBlock = 0x10CU;      // PlayerActor: first block word
constexpr uint32_t kRecPad = 0x110U;        // PlayerActor: pad 0 seen by movement
constexpr uint32_t kRecPlayer = 0x114U;     // PlayerActor: "the player" seen by movement
constexpr uint32_t kRecConst = 0x118U;      // PlayerActor: constants seen by movement
constexpr uint32_t kRecHandled = 0x120U;    // PlayerActor: grabs handled by attackSensor
constexpr uint32_t kRecMsg = 0x124U;        // PlayerActor: last message received
constexpr uint32_t kRecMsgPlayer = 0x128U;  // PlayerActor: "the player" seen by receiveMsg
constexpr uint32_t kRecAtkPlayer = 0x12CU;  // PlayerActor: "the player" seen by attackSensor
constexpr uint32_t kSceneBaseVt = 0x00100240U;   // model: a base scene class's vtable
constexpr uint32_t kWorldSceneVt = 0x00100280U;  // model: the world map scene's vtable
constexpr uint32_t kRecFall = 0x130U;       // PlayerActor: vertical speed (model)
constexpr uint32_t kRecMsgPad = 0x134U;     // PlayerActor: pad 0 seen by receiveMsg
constexpr uint32_t kRecMsgConst = 0x138U;   // PlayerActor: constants seen by receiveMsg
constexpr uint32_t kRecDeadPad = 0x13CU;    // PlayerActor: pad 0 seen by movement while dead
constexpr uint32_t kObjBound = 0x68U;       // grab object: bound player (goal pole +0x68)
constexpr uint32_t kObjGrabs = 0x6CU;       // grab object: message 56 handled
constexpr uint32_t kObjMsgs = 0x70U;        // grab object: any message
constexpr uint32_t kCamViewEye = 0x80U;     // LookAtCamera: eye the original used

constexpr uint32_t kTitleFromCourse = 0x00125AA8U - 0x0012355CU;  // offsets 3.1

// The read-only segment (exheader: 0x3A2000..0x3E1000 EU/JP/NA, 0x3A1000..0x3E1000 KR/TW/CN):
// every patched vtable slot is in it.
constexpr uint32_t kRodataBegin = 0x003A1000U;
constexpr uint32_t kRodataEnd = 0x003E1000U;

struct Region {
    uint32_t Base = 0;
    std::vector<uint8_t> Bytes;
};

class GuestMemory {
  public:
    GuestMemory() {
        mRegions.push_back({kImageBase, std::vector<uint8_t>(kImageSize)});
        mRegions.push_back({kHeapBase, std::vector<uint8_t>(kHeapSize)});
        mRegions.push_back({kStackBase, std::vector<uint8_t>(kStackSize)});
        mRegions.push_back({kSceneHeapBase, std::vector<uint8_t>(kSceneHeapSize)});
    }
    bool Read32(uint32_t a, uint32_t* out) noexcept {
        ++ReadCount;
        NotePoison(a);
        const uint8_t* p = At(a);
        if (p == nullptr) {
            ++Faults;
            return false;
        }
        std::memcpy(out, p, 4);
        return true;
    }
    // Guest writes: the read-only segment refuses them, as in the game.
    bool Write32(uint32_t a, uint32_t v) noexcept {
        ++GuestWriteCount;
        NotePoison(a);
        if (a >= kRodataBegin && a < kRodataEnd) {
            ++RodataGuestWrites;
            return false;
        }
        return Host32(a, v);
    }
    // Host writes reach any mapped page (the runtime's WriteHostBytes).
    bool WriteHostBytes(uint32_t a, std::span<const uint8_t> bytes) noexcept {
        if (bytes.size() != 4U) {
            return false;
        }
        uint32_t v = 0;
        std::memcpy(&v, bytes.data(), 4U);
        ++HostWrites;
        NotePoison(a);
        return Host32(a, v);
    }
    bool Host32(uint32_t a, uint32_t v) noexcept {
        uint8_t* p = At(a);
        if (p == nullptr) {
            ++Faults;
            return false;
        }
        std::memcpy(p, &v, 4);
        return true;
    }
    // A fast save state leaves out the read-only segment: the live bytes stay.
    void LoadFrom(const GuestMemory& saved, bool withRodata) {
        std::vector<uint8_t> live(mRegions[0].Bytes.begin() + (kRodataBegin - kImageBase),
                                  mRegions[0].Bytes.begin() + (kRodataEnd - kImageBase));
        const uint64_t ro = RodataGuestWrites;
        const uint64_t hw = HostWrites;
        const uint64_t pt = PoisonTouches;
        *this = saved;
        RodataGuestWrites = ro;
        HostWrites = hw;
        PoisonTouches = pt;
        if (!withRodata) {
            std::copy(live.begin(), live.end(), mRegions[0].Bytes.begin() + (kRodataBegin - kImageBase));
        }
    }
    // The model's own reads and writes (game code): never counted as poison.
    uint32_t W(uint32_t a) noexcept {
        uint32_t v = 0;
        const uint8_t* p = At(a);
        if (p == nullptr) {
            ++Faults;
            return 0U;
        }
        std::memcpy(&v, p, 4);
        return v;
    }
    void S(uint32_t a, uint32_t v) noexcept { (void)Host32(a, v); }  // model setup and game code
    // Freed memory: filled with a pattern, and any access through the hook
    // interface (Read32, Write32, WriteHostBytes) is counted.
    void Poison(uint32_t lo, uint32_t hi) noexcept {
        for (uint32_t a = lo; a < hi; a += 4U) {
            S(a, 0x01010101U * kPoisonByte);
        }
        mPoisonLo = lo;
        mPoisonHi = hi;
    }
    void ClearPoison() noexcept { mPoisonLo = mPoisonHi = 0U; }
    float F(uint32_t a) noexcept { return std::bit_cast<float>(W(a)); }
    void SF(uint32_t a, float f) noexcept { S(a, std::bit_cast<uint32_t>(f)); }
    sc::Vec3 V(uint32_t a) noexcept { return {F(a), F(a + 4U), F(a + 8U)}; }
    void SV(uint32_t a, sc::Vec3 v) noexcept {
        SF(a, v.x);
        SF(a + 4U, v.y);
        SF(a + 8U, v.z);
    }
    [[nodiscard]] bool SameAs(const GuestMemory& o, std::size_t region) const {
        return mRegions[region].Bytes == o.mRegions[region].Bytes;
    }
    uint64_t Faults = 0;
    uint64_t RodataGuestWrites = 0;
    uint64_t HostWrites = 0;
    uint64_t PoisonTouches = 0;
    uint64_t ReadCount = 0;
    uint64_t GuestWriteCount = 0;

  private:
    void NotePoison(uint32_t a) noexcept {
        if (a >= mPoisonLo && a < mPoisonHi) {
            ++PoisonTouches;
        }
    }
    uint32_t mPoisonLo = 0U;
    uint32_t mPoisonHi = 0U;
    uint8_t* At(uint32_t a) noexcept {
        for (Region& r : mRegions) {
            if (a >= r.Base && a - r.Base <= r.Bytes.size() - 4U) {
                return r.Bytes.data() + (a - r.Base);
            }
        }
        return nullptr;
    }
    std::vector<Region> mRegions;
};

class Guest {
  public:
    explicit Guest(const co::CoopBuild& build) : B(build) { Boot(); }

    const co::CoopBuild& B;
    GuestMemory M;
    co::CoopHooks* H = nullptr;
    uint32_t Cpu[16]{};

    // Model knobs.
    uint32_t HwBits = 0;        // hardware buttons on the real pad (game bits)
    float HwStickX = 0.0F;
    float DeathY = -10.0F;
    bool NestedReceive = false;
    uint32_t AttackMsg = co::kGrabMessageId;
    int FailHeapAllocAfter = -1;  // operator new returns 0 once this many succeed
    bool FailSaveGetter = false;
    uint32_t ForwardGrabTo = 0;  // P1's receiveMsg passes a grab (56) on to this object
    bool AliveClearsDeath = true;  // probe P5: does makeActorAlive reset the miss counter?
    std::vector<std::pair<uint32_t, uint32_t>> Touch;  // (player, object) contacts
    std::set<uint32_t> Paused;  // actors whose execute group does not run this frame
    std::function<void()> AfterCamera;  // run between the camera and the execute groups
    std::function<void()> DuringAreaTest;  // run inside the death-area call (a tick chain step)

    // Guest state the real game keeps in RAM (part of a snapshot).
    std::vector<uint32_t> Actors;
    uint32_t HeapTop = kHeapBase;
    uint32_t SceneTop = kSceneHeapBase;
    bool CourseLive = false;  // a course scene runs its update each frame
    bool WorldLive = false;   // the world map does (a camera, no PlayerActor)

    // Addresses set up at boot.
    uint32_t CtrlVt = 0, PlayerVt = 0;
    uint32_t App = 0, Mgr = 0, Arr = 0, Real = 0, Holder = 0, Save = 0;
    uint32_t SeSys = 0, SeSub4 = 0, SeSub20 = 0, SeSub40 = 0;
    uint32_t BasisCam = 0, MainCam = 0, SceneHeap = 0, Info = 0, P1 = 0;
    uint32_t CurrentHeap = 0;  // the heap operator new uses (0x002932B0 takes none)
    uint32_t SceneObj = 0, SceneVt = 0;  // the course scene object (sequence heap, one address)
    uint32_t Keeper = 0;                 // its nerve keeper (scene heap)
    uint32_t TrampolineOriginal = 0;

    // Counters.
    uint64_t Unknown = 0, HookFalse = 0, SpErrors = 0, RegErrors = 0, WrongHeap = 0, ScenesDeleted = 0;
    uint64_t OtherScenesDeleted = 0;
    uint32_t LastNewSize = 0;
    uint64_t CtrlAllocs = 0, HeapAllocs = 0, AreaCalls = 0, LivesHudRefreshes = 0;
    uint64_t SeSystemCalls = 0, ClimbMoveCalls = 0, ColliderResetCalls = 0;
    uint32_t LastClimbPad = 0, LastClimbPlayer = 0, LastClimbVoiceFn = 0, LastColliderReset = 0;
    uint32_t LastItemStockPlayer = 0, ItemStockConsumeNerve = 0;
    uint64_t ItemStockWaitCalls = 0;
    uint64_t LuigiVoiceApplyCalls = 0, MarioVoiceApplyCalls = 0;
    uint32_t LastLuigiVoiceTbl = 0, LastLuigiVoiceParam = 0;
    std::vector<uint32_t> LoadedSoundGroups;
    uint32_t LastAreaPoint = 0;
    int HeapAllocsOk = 0;

    [[nodiscard]] bool IsUsa() const noexcept { return &B == &co::kCoopBuilds[1]; }
    uint32_t Alloc(uint32_t size) noexcept {
        HeapTop = (HeapTop + 7U) & ~7U;
        const uint32_t a = HeapTop;
        HeapTop += size;
        return a;
    }
    // Zeroed, standing in for constructors that set every field.
    uint32_t SceneAlloc(uint32_t size) noexcept {
        SceneTop = (SceneTop + 7U) & ~7U;
        const uint32_t a = SceneTop;
        SceneTop += size;
        for (uint32_t w = a; w < SceneTop; w += 4U) {
            M.S(w, 0U);
        }
        return a;
    }
    uint32_t Trans(uint32_t actor) noexcept { return M.W(actor + co::kActorPoseKeeper) + co::kPoseTrans; }
    sc::Vec3 Pos(uint32_t actor) noexcept { return M.V(Trans(actor)); }
    bool Dead(uint32_t actor) noexcept { return (M.W(actor + co::kActorDeadFlag) & 0xFFU) != 0U; }
    int Lives() noexcept { return static_cast<int16_t>(M.W(Save + 0x3CU) >> 16); }
    void SetLives(int v) noexcept {
        M.S(Save + 0x3CU, (static_cast<uint32_t>(static_cast<uint16_t>(v)) << 16) | (M.W(Save + 0x3CU) & 0xFFFFU));
    }

    // ------------------------------------------------------------ CPU
    void Run(uint32_t pc, uint32_t stop) {
        for (int guard = 0; guard < 100000; ++guard) {
            if (pc == stop) {
                return;
            }
            if (H != nullptr && H->HandlesPc(pc)) {
                uint32_t next = 0;
                if (!H->ExecuteHook(pc, Cpu, M, &next)) {
                    ++HookFalse;
                    return;
                }
                pc = next;
                continue;
            }
            const auto it = mFns.find(pc);
            if (it == mFns.end()) {
                ++Unknown;
                std::printf("  unknown pc 0x%08X\n", pc);
                return;
            }
            const uint32_t ret = Cpu[14];
            // A callee may use the stack below sp and leaves r1-r3 and r12
            // undefined (AAPCS); only r0, r4-r11 and sp mean anything after.
            for (uint32_t a = Cpu[13] - 64U; a < Cpu[13]; a += 4U) {
                M.S(a, 0x5CA77E00U);
            }
            Cpu[0] = it->second();
            Cpu[1] = 0xDEAD0001U;
            Cpu[2] = 0xDEAD0002U;
            Cpu[3] = 0xDEAD0003U;
            Cpu[12] = 0xDEAD000CU;
            pc = ret;
        }
        ++Unknown;
    }

    uint32_t CallGuest(uint32_t target, std::initializer_list<uint32_t> args, uint32_t ret = 0U) {
        uint32_t saved[16];
        std::memcpy(saved, Cpu, sizeof saved);
        ++mDepth;
        if (ret == 0U) {
            ret = 0xEE000000U + 16U * mDepth;
        }
        uint32_t i = 0;
        for (uint32_t a : args) {
            Cpu[i++] = a;
        }
        Cpu[14] = ret;
        Run(target, ret);
        const uint32_t result = Cpu[0];
        if (Cpu[13] != saved[13]) {
            ++SpErrors;
        }
        for (int reg = 4; reg <= 11; ++reg) {
            if (Cpu[reg] != saved[reg]) {
                ++RegErrors;  // a callee-saved register came back changed
            }
        }
        std::memcpy(Cpu, saved, sizeof saved);
        --mDepth;
        return result;
    }

    uint32_t CallVirtual(uint32_t obj, uint32_t offset, std::initializer_list<uint32_t> rest, uint32_t ret = 0U) {
        const uint32_t target = M.W(M.W(obj) + offset);
        uint32_t args[4] = {obj, 0, 0, 0};
        uint32_t n = 1;
        for (uint32_t a : rest) {
            args[n++] = a;
        }
        switch (n) {
            case 1: return CallGuest(target, {args[0]}, ret);
            case 2: return CallGuest(target, {args[0], args[1]}, ret);
            case 3: return CallGuest(target, {args[0], args[1], args[2]}, ret);
            default: return CallGuest(target, {args[0], args[1], args[2], args[3]}, ret);
        }
    }

    // ------------------------------------------------------------ scene
    // A fresh scene heap: its cameras come first, so every scene's cameras
    // land at the same addresses.
    void NewSceneHeap() {
        Actors.clear();
        Touch.clear();
        M.ClearPoison();
        SceneTop = kSceneHeapBase;
        SceneHeap = Alloc(0x20U);
        BasisCam = SceneAlloc(0x100U);
        M.S(BasisCam, B.LookAtCalcView.Slot - co::kVtCalcView);
        MainCam = SceneAlloc(0x100U);
        M.S(MainCam, B.LookAtCalcViewSub.Slot - co::kVtCalcView);
    }
    // A scene that makes the player. Without EndScene first it is a restart
    // in place: the new player lands where the old one was.
    void CreateScene(uint32_t initReturn) {
        NewSceneHeap();
        const bool course = initReturn == B.CourseInitReturnPc;
        M.S(SceneObj, course ? SceneVt : 0x00100200U);  // the course scene's own vtable, or another
        Keeper = SceneAlloc(0x10U);
        M.S(Keeper, SceneObj);
        M.S(SceneObj + co::kSceneNerveKeeper, Keeper);
        SetSceneNerve(B.CourseNervePlay);
        CurrentHeap = SceneHeap;  // the scene's creation runs on its heap
        const uint32_t p = CallGuest(B.OperatorNewHeapPc, {co::kPlayerActorSize});
        CallGuest(B.PlayerActorCtorPc, {p, BasisCam});
        const uint32_t block = SceneAlloc(0x10U);
        CallGuest(B.BuildPlayerInitBlockPc, {block});
        Info = SceneAlloc(0x40U);
        Cpu[6] = SceneObj;   // the scene, live in r6 at the init call, as in the game
        Cpu[8] = SceneHeap;  // and the heap in r8
        CallVirtual(p, co::kVtInit, {Info, block}, initReturn);
        Cpu[6] = Cpu[8] = 0U;
        CurrentHeap = 0U;
        M.S(App + co::kAppPlayerActor, p);  // setPlayerActor
        P1 = p;
        CourseLive = true;
        WorldLive = false;
    }
    void CreateCourse() { CreateScene(B.CourseInitReturnPc); }
    // The scene's nerve: its play nerve, or another (the intro, a miss, the goal).
    void SetSceneNerve(uint32_t nerve) { M.S(Keeper + co::kKeeperNerve, nerve); }
    // The sequence deletes the course scene through its vtable: the scene
    // heap goes with it. "The player" keeps pointing at the old P1, as in
    // the game (setPlayerActor is never called with 0).
    void EndScene() {
        CallVirtual(SceneObj, co::kVtSceneDelete, {});
    }
    // The world map: a camera at the old camera's address, no PlayerActor,
    // and the rest of the old course's memory still freed.
    void CreateWorldMap() {
        const uint32_t oldTop = SceneTop;
        NewSceneHeap();
        M.Poison(SceneTop, oldTop > SceneTop ? oldTop : SceneTop);
        M.S(SceneObj, kWorldSceneVt);  // the sequence's next scene, at the same address
        CourseLive = false;
        WorldLive = true;
    }

    // The game's order [offsets 6.1]: the controllers, then the scene update,
    // which applies the camera (from last frame's positions) before the
    // execute groups move the actors; collisions after that.
    void Frame() {
        const uint32_t count = M.W(Mgr + co::kMgrControllerCount);
        for (uint32_t i = 0; i < count; ++i) {
            CallVirtual(M.W(M.W(Mgr + co::kMgrControllerArray) + 4U * i), co::kVtCtrlUpdate, {});
        }
        if (CourseLive || WorldLive) {
            const uint32_t focusActor = M.W(App + co::kAppPlayerActor);
            const sc::Vec3 focus =
                CourseLive ? Pos(focusActor != 0U ? focusActor : P1) : sc::Vec3{100.0F, 0.0F, 0.0F};
            for (uint32_t cam : {BasisCam, MainCam}) {
                M.SV(cam + co::kLookAtPos, focus + sc::Vec3{0.0F, 5.0F, 20.0F});
                M.SV(cam + co::kLookAtAt, focus);
                M.SV(cam + co::kLookAtUp, {0.0F, 1.0F, 0.0F});
            }
            CallVirtual(BasisCam, co::kVtCalcView, {}, B.CameraBasisReturnPc);
            CallVirtual(MainCam, co::kVtCalcView, {}, B.CameraMainReturnPc);
        }
        if (AfterCamera) {
            AfterCamera();
        }
        // The executor calls movement on every actor it holds, dead or not:
        // makeActorDead switches off sensors, collision and drawing but not
        // the execute entry, and movement checks the dead flag itself
        // [offsets 8.3, the tick while P1 is hidden].
        const std::vector<uint32_t> actors = Actors;
        for (uint32_t a : actors) {
            if (Paused.count(a) == 0U) {
                CallVirtual(a, co::kVtMovement, {});
            }
        }
        for (uint32_t a : actors) {
            if (!Dead(a)) {
                CallVirtual(a, co::kVtAttackSensor, {});
            }
        }
        if (H != nullptr) {
            H->Update(M);  // the provider's Update: after the guest frame, as in the runtime
        }
    }
    void Frames(int n) {
        for (int i = 0; i < n; ++i) {
            Frame();
        }
    }

    struct Snapshot {
        GuestMemory Mem;
        std::vector<uint32_t> Actors;
        uint32_t HeapTop = 0;
        uint32_t SceneTop = 0;
        uint32_t P1 = 0, BasisCam = 0, MainCam = 0;
        bool CourseLive = false, WorldLive = false;
    };
    Snapshot Take() const { return {M, Actors, HeapTop, SceneTop, P1, BasisCam, MainCam, CourseLive, WorldLive}; }
    // withRodata: a full state; the default is the runtime's fast state.
    void Restore(const Snapshot& s, bool withRodata = false) {
        M.LoadFrom(s.Mem, withRodata);
        Actors = s.Actors;
        HeapTop = s.HeapTop;
        SceneTop = s.SceneTop;
        P1 = s.P1;
        BasisCam = s.BasisCam;
        MainCam = s.MainCam;
        CourseLive = s.CourseLive;
        WorldLive = s.WorldLive;
    }

    uint32_t MakeObject(uint32_t receiveSlot) noexcept {
        const uint32_t o = SceneAlloc(0xC0U);
        M.S(o, receiveSlot - co::kVtReceiveMsg);
        return o;
    }

    void Def(uint32_t pc, std::function<uint32_t()> fn) { mFns[pc] = std::move(fn); }

  private:

    void Boot() {
        CtrlVt = B.CtrlUpdate.Slot - co::kVtCtrlUpdate;
        PlayerVt = B.PlayerInit.Slot - co::kVtInit;
        TrampolineOriginal = B.TrampolineReceiveMsg.Original;
        M.S(B.CtrlUpdate.Original, B.CodeCheckWord);  // the code is readable, as in the game
        M.S(B.CtrlUpdate.Slot, B.CtrlUpdate.Original);
        M.S(B.CtrlSample.Slot, B.CtrlSample.Original);
        M.S(B.PlayerInit.Slot, B.PlayerInit.Original);
        M.S(B.PlayerMovement.Slot, B.PlayerMovement.Original);
        M.S(B.PlayerAttackSensor.Slot, B.PlayerAttackSensor.Original);
        M.S(B.PlayerReceiveMsg.Slot, B.PlayerReceiveMsg.Original);
        M.S(PlayerVt + co::kActorMakeAliveSlot, kFnMakeAlive);
        M.S(PlayerVt + co::kActorMakeDeadSlot, kFnMakeDead);
        M.S(B.LookAtCalcView.Slot, B.LookAtCalcView.Original);
        M.S(B.LookAtCalcViewSub.Slot, B.LookAtCalcViewSub.Original);
        M.S(B.PlayerNoDamage.Slot, B.PlayerNoDamage.Original);
        M.S(B.StageSceneDelete.Slot, B.StageSceneDelete.Original);
        M.S(B.PoleMove.Slot, B.PoleMove.Original);
        M.S(B.RopeMove.Slot, B.RopeMove.Original);
        M.S(B.TreeAMove.Slot, B.TreeAMove.Original);
        M.S(B.TreeAChildUpdate.Slot, B.TreeAChildUpdate.Original);
        M.S(B.TreeACalcAnim.Slot, B.TreeACalcAnim.Original);
        M.S(B.TelescopeMove.Slot, B.TelescopeMove.Original);
        M.S(B.TelescopeCalcAnim.Slot, B.TelescopeCalcAnim.Original);
        M.S(B.StateIsJump.Slot, B.StateIsJump.Original);
        M.S(B.LuigiVoiceApply.Slot, B.LuigiVoiceApply.Original);
        M.S(B.MarioVoiceApply.Slot, B.MarioVoiceApply.Original);
        M.S(B.KillerGeneratorMove.Slot, B.KillerGeneratorMove.Original);
        M.S(B.DokanMove.Slot, B.DokanMove.Original);
        M.S(B.DokanReceiveMsg.Slot, B.DokanReceiveMsg.Original);
        M.S(B.DokanWorldWarpMove.Slot, B.DokanWorldWarpMove.Original);
        M.S(B.DokanWorldWarpReceiveMsg.Slot, B.DokanWorldWarpReceiveMsg.Original);
        M.S(B.WarpCubeMove.Slot, B.WarpCubeMove.Original);
        M.S(B.WarpCubeReceiveMsg.Slot, B.WarpCubeReceiveMsg.Original);
        M.S(B.WarpDoorMove.Slot, B.WarpDoorMove.Original);
        M.S(B.WarpDoorReceiveMsg.Slot, B.WarpDoorReceiveMsg.Original);
        M.S(B.ItemStockNrvWait.Slot, B.ItemStockNrvWait.Original);
        const co::SlotHook build6[] = {
            B.RopeReceiveMsg,      B.PoleReceiveMsg,       B.TreeAReceiveMsg,    B.TelescopeReceiveMsg,
            B.TrampolineMove,      B.TrampolineReceiveMsg, B.TrampolineControl,  B.BlockNoteMove,
            B.BlockNoteReceiveMsg, B.GoalPoleMove,         B.GoalPoleReceiveMsg, B.PlayerSeStartSe,
            B.RailMoveMove,        B.KeyMoveMove,          B.SwingLiftReceiveMsg, B.BoneCoasterReceiveMsg,
        };
        for (const co::SlotHook& h : build6) {
            if (h.Slot != 0U) {
                M.S(h.Slot, h.Original);
            }
        }
        if (B.PlayerModelAppear.Slot != 0U) {
            M.S(B.PlayerModelAppear.Slot, B.PlayerModelAppear.Original);
        }
        if (B.CourseSelectMove.Slot != 0U) {
            M.S(B.CourseSelectMove.Slot, B.CourseSelectMove.Original);
        }
        if (B.CourseSelectDtor.Slot != 0U) {
            M.S(B.CourseSelectDtor.Slot, B.CourseSelectDtor.Original);
        }
        SceneVt = B.StageSceneDelete.Slot - co::kVtSceneDelete;
        for (const co::SlotHook& g : B.GrabFilter) {
            M.S(g.Slot, g.Original);
        }
        M.S(kStateVt + co::kStateIsDeadSlot, kFnIsDead);

        App = Alloc(0x80U);
        M.S(B.AppPtr, App);
        Mgr = Alloc(0x100U);
        M.S(B.ControllerManagerPtr, Mgr);
        Arr = Alloc(0x10U);
        M.S(Mgr + co::kMgrControllerArray, Arr);
        M.S(Mgr + co::kMgrControllerCount, 1U);
        Real = Alloc(co::kControllerSize);
        M.S(Real, CtrlVt);
        M.S(Arr, Real);
        Holder = Alloc(0x40U);
        Save = Alloc(0x60U);
        M.S(Save + co::kSaveLuigiFlag, 0x11223300U);  // flag byte 0, neighbours set
        M.S(Save + 0x3CU, 0x0005BEEFU);             // lives 5 in the upper half
        SeSys = Alloc(0x40U);
        SeSub4 = Alloc(0x30U);
        SeSub20 = Alloc(0x30U);
        SeSub40 = Alloc(0x30U);
        M.S(SeSys + co::kSeSystemSub4, SeSub4);
        M.S(SeSys + co::kSeSystemSub20, SeSub20);
        M.S(SeSys + co::kSeSystemSub40, SeSub40);
        M.S(SeSub4 + co::kSeSub4VoiceFn, B.MarioVoiceFn);
        M.S(SeSub40 + co::kSeSub40VoiceTbl, B.MarioVoiceTbl);
        M.S(SeSub20 + co::kSeSub20VoiceTbl, B.MarioVoiceTbl);
        SceneObj = Alloc(0x9CU);  // the sequence makes each course scene here
        Cpu[13] = kStackTop;
        for (int i = 4; i <= 11; ++i) {
            Cpu[i] = 0xC0DE0000U + static_cast<uint32_t>(i);  // callee-saved values to watch
        }

        Def(B.CtrlUpdate.Original, [this] {
            const uint32_t self = Cpu[0];
            const uint32_t prev = M.W(self + co::kCtrlHold);
            CallVirtual(self, co::kVtCtrlSample, {});
            const uint32_t hold = M.W(self + co::kCtrlHold);
            M.S(self + co::kCtrlTrigger, hold & ~prev);
            M.S(self + co::kCtrlRelease, prev & ~hold);
            return 0U;
        });
        Def(B.CtrlSample.Original, [this] {
            const uint32_t self = Cpu[0];
            M.S(self + co::kCtrlHold, HwBits);
            M.SF(self + co::kCtrlStickX, HwStickX);
            M.SF(self + co::kCtrlStickY, 0.0F);
            return 0U;
        });
        Def(B.ControllerAllocPc, [this] {  // the "current heap" allocator: never to be used
            ++CtrlAllocs;
            return Alloc(Cpu[0]);
        });
        Def(B.ControllerCtorPc, [this] {
            CHECK(Cpu[1] == Mgr);
            M.S(Cpu[0], CtrlVt);
            M.S(Cpu[0] + co::kCtrlManager, Cpu[1]);
            return Cpu[0];
        });
        Def(B.OperatorNewHeapPc, [this] {
            if (CurrentHeap != SceneHeap) {
                ++WrongHeap;  // called outside the scene's creation
            }
            ++HeapAllocs;
            LastNewSize = Cpu[0];
            if (FailHeapAllocAfter >= 0 && HeapAllocsOk >= FailHeapAllocAfter) {
                return 0U;
            }
            ++HeapAllocsOk;
            return SceneAlloc(Cpu[0]);
        });
        Def(B.StageSceneDelete.Original, [this] {
            if (Cpu[0] != SceneObj) {
                ++OtherScenesDeleted;  // some other course scene object: not this frame's
                return 0U;
            }
            ++ScenesDeleted;
            M.S(SceneObj, kSceneBaseVt);  // as 0x002743F0 does [offsets 5]
            M.Poison(kSceneHeapBase, SceneTop);
            Actors.clear();
            Touch.clear();
            CourseLive = false;
            WorldLive = false;
            return 0U;
        });
        Def(B.PlayerActorCtorPc, [this] {
            const uint32_t p = Cpu[0];
            M.S(p, PlayerVt);
            M.S(p + co::kPlayerCameraBasis, Cpu[1]);
            M.S(p + co::kActorPoseKeeper, SceneAlloc(0x40U));
            M.S(p + co::kActorCollider, SceneAlloc(0x10U));
            const uint32_t holder = SceneAlloc(0x40U);
            M.S(p + co::kPlayerStateHolder, holder);
            M.S(holder + co::kStateHolderNoDamage, SceneAlloc(12U));
            const uint32_t state = SceneAlloc(0x20U);
            M.S(state, kStateVt);
            const uint32_t counter = SceneAlloc(8U);  // {owner, count}: the miss count [offsets P5]
            M.S(counter, state);
            M.S(state + 0x10U, counter);
            M.S(p + co::kPlayerStateObject, state);
            return p;
        });
        Def(B.BuildPlayerInitBlockPc, [this] {
            M.S(Cpu[0], 0xB10C0001U);
            M.S(Cpu[0] + 4U, 0xB10C0002U);
            M.S(Cpu[0] + 8U, 0xB10C0003U);
            return Cpu[0];
        });
        Def(B.PlayerInit.Original, [this] {
            const uint32_t p = Cpu[0];
            const uint32_t luigi = M.W(Save + co::kSaveLuigiFlag) & 0xFFU;
            if (M.W(B.PlayerConstHolderPtr) == 0U) {  // 0x002CC99C: only if still null
                const uint32_t h = Alloc(0x14U);
                M.S(h + co::kConstHolderActive, luigi != 0U ? B.LuigiConst : B.MarioConst);
                M.S(B.PlayerConstHolderPtr, h);
            }
            M.S(p + kRecInit, 1U);
            M.S(p + kRecLuigi, luigi);
            M.S(p + kRecInfo, Cpu[1]);
            M.S(p + kRecBlock, M.W(Cpu[2]));
            Actors.push_back(p);
            return 0U;
        });
        Def(B.PlayerMovement.Original, [this] {
            const uint32_t p = Cpu[0];
            // Model SM3DL's PlayerFigureDirector::update (runs on both live and dead paths).
            if (const uint32_t holder = M.W(p + co::kPlayerStateHolder); holder != 0U) {
                if (const uint32_t figDir = M.W(holder + co::kStateHolderFigureDirector); figDir != 0U) {
                    const uint32_t curFig = M.W(figDir);
                    const uint32_t nextFig = M.W(figDir + co::kFigureNextOffset);
                    const uint32_t changeWord = M.W(figDir + co::kFigureChangeTypeOffset);
                    if (curFig != nextFig && (changeWord & 0xFFU) == 1U) {
                        M.S(figDir, nextFig);
                        M.S(figDir + co::kFigureChangeTypeOffset, (changeWord & ~0xFFFFU) | 0x0100U);
                    }
                }
            }
            const uint32_t pad = M.W(M.W(M.W(B.ControllerManagerPtr) + co::kMgrControllerArray));
            if (Dead(p)) {
                // PlayerActor::movement runs its state update first; only the
                // LiveActor::movement it ends in checks the dead flag [offsets 5]
                M.S(p + kRecDeadPad, pad);
                return 0U;
            }
            M.S(p + kRecPad, pad);
            M.S(p + kRecPlayer, M.W(M.W(B.AppPtr) + co::kAppPlayerActor));
            M.S(p + kRecConst, M.W(M.W(B.PlayerConstHolderPtr) + co::kConstHolderActive));
            sc::Vec3 at = Pos(p);
            at.x += M.F(pad + co::kCtrlStickX) * 0.5F;
            at.y += M.F(p + kRecFall);
            M.SV(Trans(p), at);
            if (NestedReceive) {
                CallVirtual(p, co::kVtReceiveMsg, {7U, 0U, 0U});
            }
            return 0U;
        });
        Def(B.PlayerAttackSensor.Original, [this] {
            const uint32_t p = Cpu[0];
            M.S(p + kRecAtkPlayer, M.W(M.W(B.AppPtr) + co::kAppPlayerActor));
            uint32_t handled = 0;
            const auto touch = Touch;
            for (const auto& [player, obj] : touch) {
                if (player == p) {
                    handled += CallVirtual(obj, co::kVtReceiveMsg, {AttackMsg, p, obj});
                }
            }
            M.S(p + kRecHandled, handled);
            return 0U;
        });
        Def(B.PlayerReceiveMsg.Original, [this] {
            const uint32_t self = Cpu[0];
            M.S(self + kRecMsg, Cpu[1]);
            M.S(self + kRecMsgPlayer, M.W(M.W(B.AppPtr) + co::kAppPlayerActor));
            M.S(self + kRecMsgPad, M.W(M.W(M.W(B.ControllerManagerPtr) + co::kMgrControllerArray)));
            M.S(self + kRecMsgConst, M.W(M.W(B.PlayerConstHolderPtr) + co::kConstHolderActive));
            if (ForwardGrabTo != 0U && self == P1) {
                CallVirtual(ForwardGrabTo, co::kVtReceiveMsg, {co::kGrabMessageId, self, ForwardGrabTo});
            }
            return 1U;
        });
        auto objReceive = [this] {
            const uint32_t o = Cpu[0];
            M.S(o + kObjMsgs, M.W(o + kObjMsgs) + 1U);
            if (Cpu[1] != co::kGrabMessageId && Cpu[1] != co::kGrabAskMessageId) {
                return 0U;
            }
            M.S(o + kObjBound, M.W(M.W(B.AppPtr) + co::kAppPlayerActor));
            M.S(o + kObjGrabs, M.W(o + kObjGrabs) + 1U);
            return 1U;
        };
        for (const co::SlotHook& g : B.GrabFilter) {
            Def(g.Original, objReceive);
        }
        auto makeWarpReceive = [this](uint32_t binderOff) {
            return [this, binderOff] {
                const uint32_t o = Cpu[0];
                M.S(o + kObjMsgs, M.W(o + kObjMsgs) + 1U);
                if (Cpu[1] != co::kGrabMessageId && Cpu[1] != co::kGrabAskMessageId) {
                    return 0U;
                }
                const uint32_t actor = M.W(M.W(B.AppPtr) + co::kAppPlayerActor);
                M.S(o + kObjBound, actor);
                M.S(o + kObjGrabs, M.W(o + kObjGrabs) + 1U);
                if (Cpu[1] == co::kGrabMessageId && actor != 0U) {
                    const uint32_t binder = M.W(actor + co::kPlayerBinder);
                    if (binder != 0U) {
                        M.S(o + binderOff, binder);
                        M.S(actor + co::kPlayerBindRecvSensor, o);
                    }
                }
                return 1U;
            };
        };
        Def(B.DokanReceiveMsg.Original, makeWarpReceive(co::kDokanBinder));
        Def(B.DokanWorldWarpReceiveMsg.Original, makeWarpReceive(co::kDokanWorldWarpBinder));
        Def(B.WarpCubeReceiveMsg.Original, makeWarpReceive(co::kWarpCubeBinder));
        Def(B.WarpDoorReceiveMsg.Original, makeWarpReceive(co::kWarpDoorBinder));
        Def(B.ItemStockNrvWait.Original, [this] {
            ++ItemStockWaitCalls;
            LastItemStockPlayer = M.W(M.W(B.AppPtr) + co::kAppPlayerActor);
            if (ItemStockConsumeNerve != 0U && Cpu[1] != 0U) {
                M.S(Cpu[1] + co::kKeeperNextNerve, ItemStockConsumeNerve);
                ItemStockConsumeNerve = 0U;
            }
            return 0U;
        });
        Def(TrampolineOriginal, objReceive);
        if (B.RopeReceiveMsg.Original != 0U) Def(B.RopeReceiveMsg.Original, objReceive);
        if (B.PoleReceiveMsg.Original != 0U) Def(B.PoleReceiveMsg.Original, objReceive);
        if (B.TreeAReceiveMsg.Original != 0U) Def(B.TreeAReceiveMsg.Original, objReceive);
        if (B.TelescopeReceiveMsg.Original != 0U) Def(B.TelescopeReceiveMsg.Original, objReceive);
        if (B.BlockNoteReceiveMsg.Original != 0U) Def(B.BlockNoteReceiveMsg.Original, objReceive);
        if (B.GoalPoleReceiveMsg.Original != 0U) Def(B.GoalPoleReceiveMsg.Original, objReceive);
        if (B.TrampolineControl.Original != 0U) {
            Def(B.TrampolineControl.Original, [&] {
                LastClimbPad = M.W(Arr);
                LastClimbPlayer = M.W(App + co::kAppPlayerActor);
                return 0U;
            });
        }
        if (B.PlayerSeStartSe.Original != 0U) {
            Def(B.PlayerSeStartSe.Original, [] { return 0U; });
        }
        auto climbMove = [this] {
            ++ClimbMoveCalls;
            LastClimbPad = M.W(M.W(M.W(B.ControllerManagerPtr) + co::kMgrControllerArray));
            LastClimbPlayer = M.W(M.W(B.AppPtr) + co::kAppPlayerActor);
            LastClimbVoiceFn = M.W(SeSub4 + co::kSeSub4VoiceFn);
            return 0U;
        };
        Def(B.PoleMove.Original, climbMove);
        Def(B.RopeMove.Original, climbMove);
        Def(B.TreeAMove.Original, climbMove);
        Def(B.TreeAChildUpdate.Original, climbMove);
        Def(B.TreeACalcAnim.Original, climbMove);
        Def(B.TelescopeCalcAnim.Original, climbMove);
        Def(B.ColliderResetPc, [this] {
            ++ColliderResetCalls;
            LastColliderReset = Cpu[0];
            return 0U;
        });
        Def(B.StateIsJump.Original, [this] {
            const uint32_t st = Cpu[0];
            if (st == 0U || (M.W(st + co::kStateIsJumpFlag1) & 0xFFU) == 0U) {
                return 0U;
            }
            const uint32_t sub = M.W(st + co::kStateIsJumpSub);
            return (sub != 0U && (M.W(sub + co::kStateIsJumpFlag2) & 0xFFU) != 0U) ? 1U : 0U;
        });
        Def(B.LuigiVoiceApply.Original, [this] {
            ++LuigiVoiceApplyCalls;
            LastLuigiVoiceTbl = Cpu[0];
            LastLuigiVoiceParam = Cpu[1];
            return 0U;
        });
        Def(B.MarioVoiceApply.Original, [this] {
            ++MarioVoiceApplyCalls;
            return 0U;
        });
        Def(B.GetSeSystemPc, [this] {
            ++SeSystemCalls;
            return SeSys;
        });
        Def(B.LoadSoundGroupPc, [this] {
            LoadedSoundGroups.push_back(Cpu[0]);
            return 0U;
        });
        Def(B.LookAtCalcView.Original, [this] {
            M.SV(Cpu[0] + kCamViewEye, M.V(Cpu[0] + co::kLookAtPos));
            return 0U;
        });
        Def(B.DeathAreaTestPc, [this] {
            ++AreaCalls;
            if (DuringAreaTest) {
                DuringAreaTest();
            }
            LastAreaPoint = Cpu[0];
            return M.V(Cpu[0]).y < DeathY ? 1U : 0U;
        });
        Def(B.GetLivesPc, [this] { return static_cast<uint32_t>(Lives() < 0 ? 0 : Lives()); });
        Def(B.DecLivesPc, [this] {
            SetLives(Lives() > 0 ? Lives() - 1 : 0);
            return 0U;
        });
        Def(B.RefreshLivesHudPc, [this] {
            ++LivesHudRefreshes;
            return 0U;
        });
        Def(B.GetGameDataHolderPc, [this] { return Holder; });
        Def(B.GetCurrentSaveFilePc, [this] {
            CHECK(Cpu[0] == Holder);
            return FailSaveGetter ? 0U : Save;
        });
        Def(kFnMakeAlive, [this] {
            const uint32_t p = Cpu[0];
            M.S(p + co::kActorDeadFlag, M.W(p + co::kActorDeadFlag) & ~0xFFU);
            if (AliveClearsDeath) {
                M.S(M.W(p + co::kPlayerStateObject) + 8U, 0U);
            }
            return 0U;
        });
        Def(kFnMakeDead, [this] {
            const uint32_t p = Cpu[0];
            M.S(p + co::kActorDeadFlag, (M.W(p + co::kActorDeadFlag) & ~0xFFU) | 1U);
            return 0U;
        });
        Def(kFnIsDead, [this] { return M.W(Cpu[0] + 8U); });
    }

    std::unordered_map<uint32_t, std::function<uint32_t()>> mFns;
    uint32_t mDepth = 0;
};

bool Near(float a, float b, float eps = 1e-4F) { return std::fabs(a - b) <= eps; }
bool Near(sc::Vec3 a, sc::Vec3 b, float eps = 1e-4F) {
    return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps);
}
bool Clean(const Guest& g) {
    return g.Unknown == 0U && g.HookFalse == 0U && g.SpErrors == 0U && g.RegErrors == 0U &&
           g.M.RodataGuestWrites == 0U && g.M.PoisonTouches == 0U && g.CtrlAllocs == 0U;
}

// The model's world is small (its camera sits 20 units back, a player is
// about 1 across), so the tests use distances to match; the engine's own
// defaults are in the game's units (TestGameScale).
co::HookConfig ModelConfig() {
    co::HookConfig c;
    c.SpawnOffsetX = 2.0F;
    c.ReviveOffsetX = -2.0F;
    c.ReviveSideOffset = 0.0F;
    c.ReviveOffsetY = 0.0F;
    c.ReviveGraceSteps = 0U;
    c.FallExtraDrop = 1.0F;
    c.FallDropMinSpeed = 0.5F;
    c.PlayerRadius = 1.0F;
    c.EnablePlayerInteraction = false;  // tested at game scale in TestPlayerBounceSolidBumpAndCharacterScope
    c.Framing = sc::FramingParams{};  // eye back at most 30, leash 40
    return c;
}

// A state from a build that kept no copy of the engine's block in the guest:
// a load only finds Player 2 again.
co::HookConfig LegacyConfig() {
    co::HookConfig c = ModelConfig();
    c.GuestMirror = false;
    return c;
}

// A guest with the hooks installed and a course scene created.
struct Rig {
    explicit Rig(const co::CoopBuild& b, co::HookConfig cfg = ModelConfig()) : G(b), H(cfg) {
        G.H = &H;
        CHECK(H.Install(G.M));
    }
    Guest G;
    co::CoopHooks H;
};

// ------------------------------------------------------------ cases
// The ExecuteTable capacity words sit at another address in the Korea /
// Taiwan / China build: installing widens this build's words and no other
// build's, and uninstalling puts them back.
void TestCapacityTable(const co::CoopBuild& b) {
    Guest g(b);
    const auto shift = static_cast<uint32_t>(b.ExecuteTableShift);
    for (const co::TableCapacityPatch& p : co::kExecuteTableCapacityPatches) {
        g.M.S(p.Addr + shift, p.Original);
    }
    // Where another build keeps its first entry: the same value there is not ours to change.
    const uint32_t otherShift = shift == 0U ? static_cast<uint32_t>(co::kCoopBuilds[2].ExecuteTableShift) : 0U;
    const uint32_t other = co::kExecuteTableCapacityPatches[0].Addr + otherShift;
    CHECK(shift != otherShift);
    g.M.S(other, co::kExecuteTableCapacityPatches[0].Original);
    co::CoopHooks h{ModelConfig()};
    CHECK(h.Install(g.M));
    for (const co::TableCapacityPatch& p : co::kExecuteTableCapacityPatches) {
        CHECK(g.M.W(p.Addr + shift) == p.Expanded);
    }
    CHECK(g.M.W(other) == co::kExecuteTableCapacityPatches[0].Original);
    CHECK(h.Uninstall(g.M));
    for (const co::TableCapacityPatch& p : co::kExecuteTableCapacityPatches) {
        CHECK(g.M.W(p.Addr + shift) == p.Original);
    }
    CHECK(g.M.W(other) == co::kExecuteTableCapacityPatches[0].Original);
}

// No two build tables can be taken for one another: the engine picks the
// build whose code check word and slots the guest holds, and only that one.
void TestBuildsAreDistinct(const co::CoopBuild& b) {
    Guest g(b);
    co::CoopHooks h{ModelConfig()};
    CHECK(h.Install(g.M) && h.Build() == &b);
    for (const co::CoopBuild& o : co::kCoopBuilds) {
        if (&o == &b) {
            continue;
        }
        CHECK(o.CtrlUpdate.Original != b.CtrlUpdate.Original);
        CHECK(o.PlayerInit.Original != b.PlayerInit.Original);
        CHECK(o.CourseInitReturnPc != b.CourseInitReturnPc);
    }
    CHECK(h.Uninstall(g.M));
}

void TestInstall(const co::CoopBuild& b) {
    Guest g(b);
    co::CoopHooks h{ModelConfig()};
    std::vector<uint32_t> before;
    const uint32_t slots[] = {b.CtrlUpdate.Slot, b.CtrlSample.Slot, b.PlayerInit.Slot, b.PlayerMovement.Slot,
                              b.PlayerAttackSensor.Slot, b.PlayerReceiveMsg.Slot, b.LookAtCalcView.Slot,
                              b.LookAtCalcViewSub.Slot, b.StageSceneDelete.Slot};
    std::vector<uint32_t> all(std::begin(slots), std::end(slots));
    for (const co::SlotHook& f : b.GrabFilter) {
        all.push_back(f.Slot);
    }
    all.push_back(b.PoleMove.Slot);
    all.push_back(b.RopeMove.Slot);
    all.push_back(b.TreeAMove.Slot);
    if (b.PlayerModelAppear.Slot != 0U) {
        all.push_back(b.PlayerModelAppear.Slot);
    }
    if (b.CourseSelectMove.Slot != 0U) {
        all.push_back(b.CourseSelectMove.Slot);
    }
    if (b.CourseSelectDtor.Slot != 0U) {
        all.push_back(b.CourseSelectDtor.Slot);
    }
    all.push_back(b.TreeAChildUpdate.Slot);
    all.push_back(b.TreeACalcAnim.Slot);
    all.push_back(b.TelescopeMove.Slot);
    all.push_back(b.TelescopeCalcAnim.Slot);
    all.push_back(b.StateIsJump.Slot);
    all.push_back(b.LuigiVoiceApply.Slot);
    all.push_back(b.MarioVoiceApply.Slot);
    all.push_back(b.KillerGeneratorMove.Slot);
    all.push_back(b.DokanMove.Slot);
    all.push_back(b.DokanReceiveMsg.Slot);
    all.push_back(b.DokanWorldWarpMove.Slot);
    all.push_back(b.DokanWorldWarpReceiveMsg.Slot);
    all.push_back(b.WarpCubeMove.Slot);
    all.push_back(b.WarpCubeReceiveMsg.Slot);
    all.push_back(b.WarpDoorMove.Slot);
    all.push_back(b.WarpDoorReceiveMsg.Slot);
    all.push_back(b.ItemStockNrvWait.Slot);
    const co::SlotHook build6[] = {
        b.RopeReceiveMsg,      b.PoleReceiveMsg,       b.TreeAReceiveMsg,    b.TelescopeReceiveMsg,
        b.TrampolineMove,      b.TrampolineReceiveMsg, b.TrampolineControl,  b.BlockNoteMove,
        b.BlockNoteReceiveMsg, b.GoalPoleMove,         b.GoalPoleReceiveMsg, b.PlayerSeStartSe,
        b.RailMoveMove,        b.KeyMoveMove,          b.SwingLiftReceiveMsg, b.BoneCoasterReceiveMsg,
    };
    for (const co::SlotHook& h : build6) {
        if (h.Slot != 0U) {
            all.push_back(h.Slot);
        }
    }
    for (uint32_t s : all) {
        before.push_back(g.M.W(s));
    }
    CHECK(h.Install(g.M));
    CHECK(h.Build() == &b);
    for (uint32_t s : all) {
        CHECK(h.HandlesPc(g.M.W(s)));
    }
    CHECK(g.M.W(b.PlayerNoDamage.Slot) == b.PlayerNoDamage.Original);  // not ours
    CHECK(h.Install(g.M));                                               // idempotent
    CHECK(h.Uninstall(g.M));
    for (std::size_t i = 0; i < all.size(); ++i) {
        CHECK(g.M.W(all[i]) == before[i]);
    }
    // One slot already taken by someone else: nothing is patched.
    g.M.S(b.GrabFilter[7].Slot, 0x12345678U);
    co::CoopHooks h2{ModelConfig()};
    CHECK(!h2.Install(g.M));
    const std::size_t expectedSlots = co::CoopHooks::kSlotCount;
    CHECK(all.size() == expectedSlots);
    for (std::size_t i = 0; i < 9; ++i) {
        CHECK(g.M.W(all[i]) == before[i]);
    }
    for (std::size_t i = 0; i < b.GrabFilter.size(); ++i) {
        CHECK(g.M.W(b.GrabFilter[i].Slot) == (i == 7 ? 0x12345678U : b.GrabFilter[i].Original));
    }
    // A build whose slots do not match is not picked.
    g.M.S(b.GrabFilter[7].Slot, b.GrabFilter[7].Original);
    g.M.S(b.CtrlSample.Slot, b.CtrlSample.Original + 4U);
    co::CoopHooks h3{ModelConfig()};
    CHECK(!h3.Install(g.M) && h3.Build() == nullptr);
    CHECK(h3.Support() == co::BuildSupport::Unsupported);
    CHECK(h.Support() == co::BuildSupport::Supported);
    CHECK(co::CoopHooks{ModelConfig()}.Support() == co::BuildSupport::NotChecked);
}

void TestOffIsTransparent(const co::CoopBuild& b) {
    auto script = [](Guest& g, int i) {
        g.HwBits = static_cast<uint32_t>((i * 37) & 0xFF);
        g.HwStickX = static_cast<float>((i % 7) - 3) * 0.25F;
    };
    Guest plain(b);
    plain.CreateCourse();
    Rig off(b);
    off.H.SetEnabled(false);
    off.G.CreateCourse();
    Rig on(b);
    on.G.CreateCourse();
    for (int i = 0; i < 60; ++i) {
        for (Guest* g : {&plain, &off.G, &on.G}) {
            script(*g, i);
        }
        on.H.SetPort1({static_cast<uint32_t>(i * 11) & 0xFFU, 0.75F, 0.0F});
        plain.Frame();
        off.G.Frame();
        on.G.Frame();
        // Player 1 and the real pad are the same with co-op off, on, or absent.
        CHECK(Near(off.G.Pos(off.G.P1), plain.Pos(plain.P1), 0.0F));
        CHECK(Near(on.G.Pos(on.G.P1), plain.Pos(plain.P1), 0.0F));
        for (uint32_t w : {co::kCtrlHold, co::kCtrlTrigger, co::kCtrlRelease, co::kCtrlStickX}) {
            CHECK(off.G.M.W(off.G.Real + w) == plain.M.W(plain.Real + w));
            CHECK(on.G.M.W(on.G.Real + w) == plain.M.W(plain.Real + w));
        }
        CHECK(on.G.M.W(on.G.P1 + kRecPad) == on.G.Real);
        // The game's camera is untouched while nobody else plays.
        CHECK(off.G.M.W(off.G.BasisCam + co::kLookAtPos) == plain.M.W(plain.BasisCam + co::kLookAtPos));
    }
    CHECK(off.H.Player2() == 0U && off.G.Actors.size() == 1U && off.G.CtrlAllocs == 0U);
    CHECK(off.H.Stats().Frames == 0U);
    CHECK(on.H.Player2() != 0U && on.G.Actors.size() == 2U);
    CHECK(Clean(plain) && Clean(off.G) && Clean(on.G));
}

void TestSpawn(const co::CoopBuild& b) {
    {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        const uint32_t p2 = r.H.Player2();
        CHECK(p2 != 0U && r.H.State() == co::P2State::Active);
        CHECK(g.Actors.size() == 2U && g.Actors[0] == g.P1 && g.Actors[1] == p2);
        CHECK(g.M.W(p2) == g.PlayerVt);
        CHECK(g.M.W(p2 + kRecInit) == 1U);
        CHECK(g.M.W(p2 + kRecLuigi) == 1U && g.M.W(g.P1 + kRecLuigi) == 0U);
        CHECK(g.M.W(g.Save + co::kSaveLuigiFlag) == 0x11223300U);  // byte and neighbours back
        CHECK(g.M.W(p2 + kRecInfo) == g.Info);
        CHECK(g.M.W(p2 + kRecBlock) == 0xB10C0001U);
        CHECK(g.M.W(p2 + co::kPlayerCameraBasis) == g.M.W(g.P1 + co::kPlayerCameraBasis));
        CHECK(g.WrongHeap == 0U && g.HeapAllocs == 2U && g.LastNewSize == co::kP2AllocSize);
        // Its shadow is the controller V3 built right behind it, in the same block.
        const uint32_t shadow = r.H.Shadow();
        CHECK(shadow == p2 + co::kPlayerActorSize && g.M.W(shadow) == g.CtrlVt);
        CHECK(g.M.W(shadow + co::kCtrlManager) == g.Mgr && g.CtrlAllocs == 0U);
        CHECK(r.H.Player1() == g.P1 && r.H.Scene() == g.SceneObj);
        CHECK(Near(g.Pos(p2), g.Pos(g.P1) + sc::Vec3{2.0F, 0.0F, 0.0F}));
        CHECK(g.M.W(g.M.W(b.PlayerConstHolderPtr) + co::kConstHolderActive) == b.MarioConst);
        CHECK(g.M.W(g.App + co::kAppPlayerActor) == g.P1);
        CHECK(r.H.Stats().Spawned == 1U && Clean(g));
        // A player init from anywhere but a scene creation leaves P2 alone.
        const uint32_t extra = g.SceneAlloc(co::kPlayerActorSize);
        g.M.S(extra, g.PlayerVt);
        g.CallVirtual(extra, co::kVtInit, {g.Info, g.Info}, 0x00101234U);
        CHECK(r.H.Player2() == p2 && r.H.Stats().Spawned == 1U);
        g.Actors.pop_back();
        // A restart in place: the scene makes its player again, at the same
        // address; the old P2 is forgotten and a new one is made where it was.
        g.M.S(g.M.W(p2 + co::kPlayerStateObject) + 8U, 1U);
        g.Frame();
        CHECK(r.H.State() == co::P2State::Hidden);
        const uint32_t oldP1 = g.P1;
        g.CreateCourse();
        CHECK(g.P1 == oldP1 && r.H.Player2() == p2 && r.H.Stats().Spawned == 2U);
        CHECK(r.H.State() == co::P2State::Active && !g.Dead(p2) && g.Actors.size() == 2U && Clean(g));
    }
    {
        Rig r(b);  // other scenes stay single-player
        r.G.CreateScene(b.CourseInitReturnPc + kTitleFromCourse);
        CHECK(r.H.Player2() == 0U && r.G.Actors.size() == 1U);
        CHECK(r.H.Stats().SpawnSkippedScene == 1U && Clean(r.G));
    }
    {
        co::HookConfig cfg = ModelConfig();
        cfg.Player2Luigi = false;  // low-memory fallback: two Marios
        Rig r(b, cfg);
        r.G.CreateCourse();
        r.G.Frame();
        const uint32_t p2 = r.H.Player2();
        CHECK(p2 != 0U && r.G.M.W(p2 + kRecLuigi) == 0U);
        CHECK(r.G.M.W(p2 + kRecConst) == b.MarioConst && Clean(r.G));
    }
    {
        // The setting changes mid-course: the P2 that is out keeps its own
        // constants; the next one is made with the new choice.
        Rig r(b);
        r.G.CreateCourse();
        r.G.Frame();
        const uint32_t p2 = r.H.Player2();
        r.H.SetPlayer2Luigi(false);
        r.G.Frame();
        CHECK(r.G.M.W(p2 + kRecConst) == b.LuigiConst && r.H.SaveState().Luigi);
        r.G.CreateCourse();
        r.G.Frame();
        const uint32_t next = r.H.Player2();
        CHECK(r.H.Stats().Spawned == 2U && r.G.M.W(next + kRecLuigi) == 0U && r.G.M.W(next + kRecConst) == b.MarioConst);
        CHECK(!r.H.SaveState().Luigi && Clean(r.G));
        // Loaded into a session whose setting says Luigi: still Mario.
        const Guest::Snapshot snap = r.G.Take();
        const co::PersistBlock block = r.H.SaveState();
        Rig other(b);
        other.G.Restore(snap);
        other.H.NoteStateRestored(other.G.M, &block);
        other.G.Frame();
        CHECK(other.H.Player2() == next && other.G.M.W(next + kRecConst) == b.MarioConst && Clean(other.G));
    }
    {
        Rig r(b);  // no memory for P2
        r.G.FailHeapAllocAfter = 1;
        r.G.CreateCourse();
        CHECK(r.H.Player2() == 0U && r.G.Actors.size() == 1U);
        CHECK(r.G.M.W(r.G.Save + co::kSaveLuigiFlag) == 0x11223300U && Clean(r.G));
        r.G.Frames(3);
        CHECK(r.G.M.W(r.G.P1 + kRecPad) == r.G.Real && Clean(r.G));
    }
    {
        Rig r(b);  // a step fails half way: the scene still completes
        r.G.FailSaveGetter = true;
        r.G.CreateCourse();
        CHECK(r.H.Player2() == 0U && r.G.Actors.size() == 1U);
        CHECK(r.H.Stats().ChainFaults == 1U);
        CHECK(r.G.M.W(r.G.Save + co::kSaveLuigiFlag) == 0x11223300U);
        CHECK(r.G.M.W(r.G.App + co::kAppPlayerActor) == r.G.P1 && Clean(r.G));
    }
}

void TestInputAndScopes(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    const uint32_t p2 = r.H.Player2();
    const sc::Vec3 p1Start = g.Pos(g.P1);
    const sc::Vec3 p2Start = g.Pos(p2);
    const uint32_t constHolder = g.M.W(b.PlayerConstHolderPtr);
    g.HwBits = 0x2U;
    g.HwStickX = -0.25F;
    r.H.SetPort1({0x81U, 0.5F, 0.0F});
    g.Frame();
    const uint32_t shadow = r.H.Shadow();
    CHECK(shadow == p2 + co::kPlayerActorSize && g.M.W(shadow) == g.CtrlVt);
    CHECK(g.M.W(g.Arr) == g.Real && g.M.W(g.Mgr + co::kMgrControllerCount) == 1U);
    CHECK(g.M.W(shadow + co::kCtrlHold) == 0x81U && g.M.W(shadow + co::kCtrlTrigger) == 0x81U);
    CHECK(g.M.W(shadow + co::kCtrlRelease) == 0U);
    CHECK(g.M.W(g.Real + co::kCtrlHold) == 0x2U && g.M.W(g.Real + co::kCtrlTrigger) == 0x2U);
    // What each player's movement saw.
    CHECK(g.M.W(g.P1 + kRecPad) == g.Real && g.M.W(g.P1 + kRecPlayer) == g.P1);
    CHECK(g.M.W(g.P1 + kRecConst) == b.MarioConst);
    CHECK(g.M.W(p2 + kRecPad) == shadow && g.M.W(p2 + kRecPlayer) == p2);
    CHECK(g.M.W(p2 + kRecConst) == b.LuigiConst);
    CHECK(g.M.W(p2 + kRecAtkPlayer) == p2 && g.M.W(g.P1 + kRecAtkPlayer) == g.P1);
    // And everything is back after the frame.
    CHECK(g.M.W(g.App + co::kAppPlayerActor) == g.P1);
    CHECK(g.M.W(constHolder + co::kConstHolderActive) == b.MarioConst);
    CHECK(r.H.Scope().Depth() == 0U && r.H.Stats().ScopeFaults == 0U);
    CHECK(Near(g.Pos(p2).x, p2Start.x + 0.25F) && Near(g.Pos(g.P1).x, p1Start.x - 0.125F));
    // Edges on the shadow come from the game's own update.
    r.H.SetPort1({0x80U, 0.0F, 0.0F});
    g.Frame();
    CHECK(g.M.W(shadow + co::kCtrlTrigger) == 0U && g.M.W(shadow + co::kCtrlRelease) == 0x01U);
    r.H.SetPort1({});
    g.Frame();
    CHECK(g.M.W(shadow + co::kCtrlRelease) == 0x80U);
    // Long run: the real pad only ever holds what the hardware said.
    sc::SplitMix64 rng(17);
    for (int i = 0; i < 200; ++i) {
        g.HwBits = static_cast<uint32_t>(rng.Next()) & 0xFFFU;
        const uint32_t bits = static_cast<uint32_t>(rng.Next()) & 0xFFFU;
        r.H.SetPort1({bits, 0.0F, 0.0F});
        g.Frame();
        CHECK(g.M.W(g.Real + co::kCtrlHold) == g.HwBits);
        CHECK(g.M.W(shadow + co::kCtrlHold) == bits);
    }
    CHECK(r.H.Stats().ShadowCreated == 1U && r.H.Stats().Ticks == 203U);
    // Nested: P2's movement sends P2 a message; both scopes unwind in order.
    g.NestedReceive = true;
    const uint64_t entered = r.H.Stats().ScopesEntered;
    g.Frame();
    CHECK(r.H.Stats().ScopesEntered == entered + 3U);
    CHECK(g.M.W(p2 + kRecMsg) == 7U && g.M.W(p2 + kRecMsgPlayer) == p2);
    CHECK(g.M.W(g.P1 + kRecMsg) == 7U && g.M.W(g.P1 + kRecMsgPlayer) == g.P1);
    CHECK(g.M.W(g.App + co::kAppPlayerActor) == g.P1 && g.M.W(g.Arr) == g.Real);
    CHECK(r.H.Scope().Depth() == 0U && r.H.Stats().ScopeFaults == 0U && Clean(g));
}

// Port 1's frame pulled once per game frame at V1.
struct PortFeed {
    co::Port1Frame Next{};
    int Calls = 0;
    static co::Port1Frame Get(void* self) noexcept {
        auto* f = static_cast<PortFeed*>(self);
        ++f->Calls;
        return f->Next;
    }
};

void TestPortSource(const co::CoopBuild& b) {
    Rig r(b);
    PortFeed feed;
    r.H.SetPort1Source(&PortFeed::Get, &feed);
    r.G.CreateCourse();
    r.G.Frame();
    const uint32_t p2 = r.H.Player2();
    feed.Next = {0x6U, -0.25F, 0.0F};
    const int before = feed.Calls;
    r.G.Frames(3);
    CHECK(feed.Calls == before + 3);
    CHECK(r.G.M.W(r.H.Shadow() + co::kCtrlHold) == 0x6U);
    CHECK(r.G.M.F(r.H.Shadow() + co::kCtrlStickX) == -0.25F && !r.G.Dead(p2) && Clean(r.G));
    // Co-op off: P2 in its bubble and the source not asked (the hooks stay
    // in until the course ends, for P2's movement calls).
    r.H.SetEnabled(false);
    r.G.Frames(2);
    const int off = feed.Calls;
    r.G.Frames(5);
    CHECK(feed.Calls == off && r.H.Installed() && r.G.Dead(p2));
}

// Co-op on with nobody on port 1: P2 is made with the course but waits in
// its bubble, and the game's own camera is left alone. Presses that reach
// the frame while nobody is there do nothing. Someone joins: their first
// press brings P2 out, at no cost. They leave: P2 goes back in.
void TestDropIn(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    PortFeed feed;
    feed.Next = {0U, 0.0F, 0.0F, false};
    r.H.SetPort1Source(&PortFeed::Get, &feed);
    g.CreateCourse();
    g.Frames(2);
    const uint32_t p2 = r.H.Player2();
    CHECK(p2 != 0U && r.H.Stats().Spawned == 1U);
    CHECK(g.Dead(p2) && r.H.State() == co::P2State::Hidden);
    const int lives = g.Lives();
    feed.Next = {0x1U, 0.5F, 0.0F, false};
    g.Frames(60);
    CHECK(g.Dead(p2) && r.H.Stats().Revived == 0U);
    CHECK(r.G.M.W(r.H.Shadow() + co::kCtrlHold) == 0U && r.G.M.F(r.H.Shadow() + co::kCtrlStickX) == 0.0F);
    bool gameCamera = true;
    for (int i = 0; i < 30; ++i) {
        g.Frame();
        const sc::Vec3 game = g.Pos(g.P1) + sc::Vec3{0.0F, 5.0F, 20.0F};
        gameCamera = gameCamera && Near(g.M.V(g.BasisCam + co::kLookAtPos), game, 0.0F);
    }
    CHECK(gameCamera);
    feed.Next = {0U, 0.0F, 0.0F, true};  // joined, the join press already let go
    g.Frames(3);
    CHECK(g.Dead(p2) && r.H.State() == co::P2State::Hidden);
    feed.Next = {0x1U, 0.0F, 0.0F, true};
    g.Frame();
    feed.Next = {0U, 0.0F, 0.0F, true};
    g.Frames(2);
    CHECK(!g.Dead(p2) && r.H.State() == co::P2State::Active && r.H.Stats().Revived == 1U);
    CHECK(g.Lives() == lives);
    feed.Next = {0x4U, -0.5F, 0.0F, true};
    g.Frames(2);
    CHECK(r.G.M.W(r.H.Shadow() + co::kCtrlHold) == 0x4U && r.G.M.F(r.H.Shadow() + co::kCtrlStickX) == -0.5F);
    feed.Next = {0U, 0.0F, 0.0F, false};  // left, or the controller went away
    g.Frames(2);
    CHECK(g.Dead(p2) && r.H.State() == co::P2State::Hidden && g.Lives() == lives);
    CHECK(r.H.Installed() && r.H.Player2() == p2 && Clean(g));
}

void TestGrabObjects(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    std::vector<uint32_t> filtered;
    for (const co::SlotHook& f : b.GrabFilter) {
        filtered.push_back(g.MakeObject(f.Slot));
    }
    const uint32_t trampoline = g.MakeObject(b.TrampolineReceiveMsg.Slot);
    for (uint32_t o : filtered) {
        g.Touch.emplace_back(p2, o);
    }
    g.Touch.emplace_back(p2, trampoline);
    g.Frame();
    for (uint32_t o : filtered) {
        CHECK(g.M.W(o + kObjBound) == 0U && g.M.W(o + kObjGrabs) == 0U && g.M.W(o + kObjMsgs) == 0U);
    }
    CHECK(r.H.Stats().GrabsFiltered == b.GrabFilter.size());
    CHECK(g.M.W(trampoline + kObjBound) == p2);  // allow objects work for P2
    CHECK(g.M.W(p2 + kRecHandled) == 1U);
    // Message 55 (isMsgPlayerBindAsk) from P2 is ALSO filtered on Dokan/Telescope/etc.
    // to prevent bind-wait paralysis!
    g.AttackMsg = co::kGrabAskMessageId;
    g.Frame();
    for (uint32_t o : filtered) {
        CHECK(g.M.W(o + kObjBound) == 0U && g.M.W(o + kObjGrabs) == 0U && g.M.W(o + kObjMsgs) == 0U);
    }
    CHECK(r.H.Stats().GrabsFiltered == 2U * b.GrabFilter.size());
    CHECK(g.M.W(trampoline + kObjGrabs) == 2U);
    // Player 1 still grabs every one of them (both 55 and 56), as itself.
    g.Touch.clear();
    for (uint32_t o : filtered) {
        g.Touch.emplace_back(g.P1, o);
    }
    g.AttackMsg = co::kGrabAskMessageId;
    g.Frame();
    for (uint32_t o : filtered) {
        CHECK(g.M.W(o + kObjBound) == g.P1 && g.M.W(o + kObjGrabs) == 1U);
    }
    g.AttackMsg = co::kGrabMessageId;
    g.Frame();
    for (uint32_t o : filtered) {
        CHECK(g.M.W(o + kObjBound) == g.P1 && g.M.W(o + kObjGrabs) == 2U);
    }
    CHECK(g.M.W(g.P1 + kRecHandled) == b.GrabFilter.size());
    CHECK(r.H.Stats().GrabsFiltered == 2U * b.GrabFilter.size());
    // Other messages from P2 still reach the filtered objects.
    g.Touch = {{p2, filtered[0]}};
    g.AttackMsg = 12U;
    g.Frame();
    CHECK(g.M.W(filtered[0] + kObjMsgs) == 3U && g.M.W(filtered[0] + kObjBound) == g.P1);
    CHECK(Clean(g));
}

void TestCamera(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    g.M.SV(g.Trans(p2), {30.0F, 0.0F, 0.0F});
    for (int i = 0; i < 90; ++i) {
        g.Frame();
    }
    const sc::Vec3 game = g.Pos(g.P1) + sc::Vec3{0.0F, 5.0F, 20.0F};
    const sc::Vec3 eye = g.M.V(g.BasisCam + co::kLookAtPos);
    const sc::Vec3 at = g.M.V(g.BasisCam + co::kLookAtAt);
    CHECK(!Near(eye, game, 0.5F));
    CHECK(at.x > 1.0F && at.x < 29.0F);                    // between the two players
    CHECK(std::sqrt(sc::Dot(eye - at, eye - at)) > 20.0F);  // and further back
    CHECK(Near(g.M.V(g.MainCam + co::kLookAtPos), eye));    // the main camera follows
    CHECK(Near(g.M.V(g.MainCam + co::kLookAtAt), at));
    CHECK(Near(g.M.V(g.BasisCam + kCamViewEye), eye, 0.0F));  // before the view is built
    CHECK(r.H.Stats().CameraFramed == 91U);
    // Two consoles with the same inputs frame the same picture, bit for bit.
    Rig r2(b);
    r2.G.CreateCourse();
    r2.G.Frame();
    r2.G.M.SV(r2.G.Trans(r2.H.Player2()), {30.0F, 0.0F, 0.0F});
    for (int i = 0; i < 90; ++i) {
        r2.G.Frame();
    }
    CHECK(r2.G.M.W(r2.G.BasisCam + co::kLookAtPos) == g.M.W(g.BasisCam + co::kLookAtPos));
    CHECK(r2.G.M.W(r2.G.MainCam + co::kLookAtAt + 8U) == g.M.W(g.MainCam + co::kLookAtAt + 8U));
    CHECK(Clean(g) && Clean(r2.G));
}

void TestPitLookAhead(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    // Authentic 3D World pit death: NO free look-ahead rescue while still above DeathY!
    g.M.SF(p2 + kRecFall, -3.0F);
    for (int i = 0; i < 3; ++i) {
        g.Frame();
        CHECK(!g.Dead(p2) && r.H.State() == co::P2State::Active);  // still at y = -3, -6, -9 >= DeathY (-10)
    }
    // Crossing into DeathArea (y = -12 < -10): immediate pit death on actual pos!
    g.Frame(); // moves to -12
    g.Frame(); // tick checks actual pos (-12 < -10) -> pit death!
    CHECK(g.Dead(p2) && r.H.State() == co::P2State::Hidden);
    CHECK(r.H.Stats().DeathAreaAhead == 1U && r.H.Stats().Hidden == 1U);
    CHECK(g.LastAreaPoint >= kStackBase && g.LastAreaPoint < kStackBase + kStackSize);
    CHECK(g.Lives() == 4 && r.H.Stats().LivesCharged == 1U);  // 1 life deducted immediately!
    // During the 2.0s pit hide wait: NO mid-fall bubble shown and button cannot pop early.
    g.M.SF(p2 + kRecFall, 0.0F);
    CHECK(r.H.HudSnapshot().BubbledPlayer == 0U && !r.H.HudSnapshot().BubblePosValid);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frames(30);
    CHECK(g.Dead(p2) && r.H.HudSnapshot().BubbledPlayer == 0U);
    r.H.SetPort1({});
    // After 2.0s (60 steps at 30 Hz), bubble spawns high above P1 and descends!
    g.Frames(35);
    CHECK(g.Dead(p2) && r.H.HudSnapshot().BubbledPlayer == 2U && r.H.HudSnapshot().BubblePosValid);
    CHECK(r.H.BubblePos().y > g.Pos(g.P1).y + 250.0F);
    // Out of the bubble: not before revive delay, then on P2's own button (no second life charge!).
    g.Frames(35);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frame();
    r.H.SetPort1({});
    CHECK(!g.Dead(p2) && r.H.State() == co::P2State::Active && r.H.Stats().Revived == 1U);
    CHECK(Near(g.Pos(p2), g.Pos(g.P1) + sc::Vec3{-2.0F, 0.0F, 0.0F}));
    g.Frame();
    CHECK(g.Lives() == 4 && r.H.Stats().LivesCharged == 1U);  // no double charge!
    CHECK(g.M.W(p2 + kRecPad) == r.H.Shadow() && Clean(g));
}

void TestDeathAndLives(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    const uint32_t state = g.M.W(p2 + co::kPlayerStateObject);
    for (int death = 0; death < 6; ++death) {
        g.M.S(state + 8U, 1U);  // lava: the game's own death
        g.Frame();
        CHECK(g.Dead(p2) && r.H.State() == co::P2State::Hidden);
        g.Frames(30);
        r.H.SetPort1({0x1U, 0.0F, 0.0F});
        g.Frame();
        r.H.SetPort1({});
        CHECK(!g.Dead(p2) && r.H.State() == co::P2State::Active);
        CHECK(g.Lives() == (death < 5 ? 5 - death : 1));  // not yet: the revive must hold
        g.Frame();
        CHECK(g.Lives() == (death < 4 ? 4 - death : 1));  // never the last one
    }
    CHECK(r.H.Stats().DeadSeen == 6U && r.H.Stats().LivesCharged == 4U);
    CHECK((g.M.W(g.Save + 0x3CU) & 0xFFFFU) == 0xBEEFU && Clean(g));
}

void TestSitsOut(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.AliveClearsDeath = false;  // the pessimistic outcome of probe P5
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    g.M.S(g.M.W(p2 + co::kPlayerStateObject) + 8U, 1U);
    g.Frame();
    g.Frames(30);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frame();
    r.H.SetPort1({});
    CHECK(!g.Dead(p2) && r.H.Stats().Revived == 1U);
    g.Frame();  // still dead to the game: back in the bubble for good
    CHECK(g.Dead(p2) && r.H.State() == co::P2State::Hidden && r.H.Stats().SatOut == 1U);
    CHECK(g.Lives() == 5 && r.H.Stats().LivesCharged == 0U);
    for (int i = 0; i < 4; ++i) {
        g.Frames(40);
        r.H.SetPort1({0x1U, 0.0F, 0.0F});
        g.Frame();
        r.H.SetPort1({});
    }
    CHECK(g.Dead(p2) && r.H.Stats().Revived == 1U && g.Lives() == 5);
    // The next course brings a fresh P2.
    g.CreateCourse();
    CHECK(r.H.Stats().Spawned == 2U && r.H.State() == co::P2State::Active);
    g.Frame();
    CHECK(!g.Dead(r.H.Player2()) && Clean(g));
}

void TestDisableAndUninstall(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    CHECK(!r.H.Uninstall(g.M));  // P2 is out: refused
    r.H.SetEnabled(false);
    g.Frame();
    // Bubbled. The hooks stay in while P2 is in the scene: its movement call
    // runs code before the game's dead check, so it stays in P2's scope.
    CHECK(g.Dead(p2) && r.H.Installed() && r.H.Player2() == p2);
    CHECK(!r.H.Uninstall(g.M));  // refused while a P2 is in the scene
    const sc::Vec3 parked = g.Pos(p2);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.HwStickX = 1.0F;
    g.Frames(40);
    CHECK(g.Dead(p2) && Near(g.Pos(p2), parked, 0.0F));  // no way out while off; never copies P1
    CHECK(g.M.W(p2 + kRecDeadPad) == r.H.Shadow());     // its own pad, never P1's
    CHECK(r.H.Scope().Depth() == 0U && Clean(g));
    // The course ends: the hooks come out and every slot is the game's again.
    g.EndScene();
    g.CreateWorldMap();
    g.Frame();
    CHECK(!r.H.Installed() && !r.H.WantsUpdate() && r.H.Player2() == 0U);
    CHECK(g.M.W(b.PlayerMovement.Slot) == b.PlayerMovement.Original && Clean(g));
    // Off and on again while the game is paused in the menu (no frame between):
    // nothing changes.
    Rig r2(b);
    r2.G.CreateCourse();
    r2.G.Frame();
    const uint32_t p2b = r2.H.Player2();
    r2.H.SetEnabled(false);
    r2.H.SetEnabled(true);
    r2.G.Frame();
    CHECK(!r2.G.Dead(p2b) && r2.H.State() == co::P2State::Active && Clean(r2.G));
    // Off for a frame: the tick bubbles P2, which stays known. On again, its
    // own button brings it out after the delay, at no cost (it did not die).
    r2.H.SetEnabled(false);
    r2.G.Frame();
    CHECK(r2.H.Installed() && r2.G.Dead(p2b) && r2.H.Player2() == p2b);
    r2.H.SetEnabled(true);
    const int lives = r2.G.Lives();
    r2.G.Frames(40);
    r2.H.SetPort1({0x1U, 0.0F, 0.0F});
    r2.G.Frame();
    r2.H.SetPort1({});
    r2.G.Frames(2);
    CHECK(r2.H.Installed() && !r2.G.Dead(p2b) && r2.G.Lives() == lives);
    r2.G.CreateCourse();
    r2.G.Frame();
    CHECK(r2.H.Player2() != 0U && r2.H.Stats().Spawned == 2U && !r2.G.Dead(r2.H.Player2()));
    CHECK(Clean(r2.G));
}

void TestSaveState(const co::CoopBuild& b) {
    auto script = [](Rig& r, int i) {
        r.G.HwBits = static_cast<uint32_t>(i * 5) & 0x3FU;
        r.G.HwStickX = static_cast<float>(i % 5 - 2) * 0.3F;
        r.H.SetPort1({static_cast<uint32_t>(i * 3) & 0x3FU, static_cast<float>(i % 3 - 1) * 0.9F, 0.0F});
        if (i == 25) {
            r.G.M.S(r.G.M.W(r.H.Player2() + co::kPlayerStateObject) + 8U, 1U);  // a death mid-way
        }
    };
    Rig r(b);
    r.G.CreateCourse();
    for (int i = 0; i < 20; ++i) {
        script(r, i);
        r.G.Frame();
    }
    const Guest::Snapshot snap = r.G.Take();
    const co::PersistBlock block = r.H.SaveState();
    for (int i = 20; i < 80; ++i) {
        script(r, i);
        r.G.Frame();
    }
    const Guest::Snapshot straight = r.G.Take();
    // Load the state with its block and guest memory at hand (a runtime
    // restore callback with both): the next 60 frames are identical.
    r.G.Restore(snap);
    r.H.NoteStateRestored(r.G.M, &block);
    for (int i = 20; i < 80; ++i) {
        script(r, i);
        r.G.Frame();
    }
    for (std::size_t region = 0; region < 4; ++region) {
        CHECK(r.G.M.SameAs(straight.Mem, region));
    }
    CHECK(r.H.Stats().RestoreRejected == 0U);
    // Without a block: P2 re-learnt with its own shadow, still driven by port 1
    // (the tick runs from the next P1 movement on).
    r.G.Restore(snap);
    r.H.NoteStateRestored(r.G.M, nullptr);
    r.H.SetPort1({0x4U, 0.0F, 0.0F});
    r.G.Frames(2);
    const uint32_t p2 = r.G.Actors[1];
    CHECK(r.H.Player2() == p2 && r.H.Shadow() == p2 + co::kPlayerActorSize && r.H.Player1() == r.G.P1);
    CHECK(r.G.M.W(p2 + kRecPad) == r.H.Shadow() && r.G.M.W(r.H.Shadow() + co::kCtrlHold) == 0x4U);
    // Blocks that do not fit the guest are refused.
    co::PersistBlock bad = block;
    bad.P2 = r.G.P1;  // a PlayerActor, but no shadow behind it
    r.H.NoteStateRestored(r.G.M, &bad);
    co::PersistBlock old = block;
    old.Version = 1U;
    r.H.NoteStateRestored(r.G.M, &old);
    CHECK(r.H.Stats().RestoreRejected == 2U && r.H.Shadow() == 0U);
    CHECK(Clean(r.G));
}

// Save states taken in one session and loaded in another. The runtime's fast
// states leave out the read-only segment, so the slots are what the loading
// session has; full states bring the saved slots back. "Route B" hands the
// block over with guest memory at load time; "route A" (today's cheats
// callback) only at the next hook or Update.
// The course ends: the hooks come out and the game's slots are back.
bool EndsClean(const co::CoopBuild& b, Guest& g, co::CoopHooks& h) {
    g.EndScene();
    g.CreateWorldMap();
    g.Frame();
    return !h.Installed() && !h.WantsUpdate() && h.Player2() == 0U &&
           g.M.W(b.PlayerMovement.Slot) == b.PlayerMovement.Original && Clean(g);
}

void TestStateAcrossSessions(const co::CoopBuild& b) {
    Rig a(b);
    a.G.CreateCourse();
    a.H.SetPort1({0x3U, 0.5F, 0.0F});
    a.G.Frames(10);
    const Guest::Snapshot snap = a.G.Take();
    const co::PersistBlock block = a.H.SaveState();
    const uint32_t p2 = a.H.Player2();
    const sc::Vec3 parked = a.G.Pos(p2);

    for (const bool full : {false, true}) {
        // Saved with co-op on, loaded with co-op off, route B: P2 is bubbled
        // before it moves; the hooks stay in, P2's calls in its own scope,
        // until the course ends.
        Guest g(b);
        co::CoopHooks h{ModelConfig()};
        h.SetEnabled(false);
        g.H = &h;
        g.Restore(snap, full);
        h.NoteStateRestored(g.M, &block);
        CHECK(h.Installed() && h.Player2() == p2);
        g.HwStickX = 1.0F;
        g.Frame();
        CHECK(g.Dead(p2) && Near(g.Pos(p2), parked, 0.0F));
        CHECK(h.Installed() && g.M.W(p2 + kRecDeadPad) == h.Shadow());
        g.Frames(10);
        CHECK(g.Dead(p2) && Near(g.Pos(p2), parked, 0.0F) && Clean(g));
        CHECK(EndsClean(b, g, h));
    }
    {
        // The same with route A: until the Update after the first frame every
        // hook runs its original, so P2 runs that one frame unscoped, then is
        // bubbled.
        Guest g(b);
        co::CoopHooks h{ModelConfig()};
        h.SetEnabled(false);
        g.H = &h;
        CHECK(!h.WantsUpdate());
        g.Restore(snap);
        h.NoteStateRestored(&block);
        CHECK(h.WantsUpdate());  // so the provider's ShouldUpdate lets Update run
        g.HwStickX = 1.0F;
        g.Frame();
        CHECK(!g.Dead(p2) && h.Installed());
        const sc::Vec3 after1 = g.Pos(p2);
        g.Frame();
        CHECK(g.Dead(p2) && Near(g.Pos(p2), after1, 0.0F) && h.Installed() && Clean(g));
        CHECK(h.WantsUpdate() && EndsClean(b, g, h));
    }
    {
        // No block (today's states), co-op off: V4 finds P2 and the tick
        // bubbles it the frame after; the hooks stay in until the course ends.
        Guest g(b);
        co::CoopHooks h{ModelConfig()};
        h.SetEnabled(false);
        g.H = &h;
        g.Restore(snap);
        h.NoteStateRestored(g.M, nullptr);
        g.Frames(2);
        CHECK(g.Dead(p2) && h.Stats().Relearnt == 1U);
        g.Frames(4);
        CHECK(h.Installed() && g.M.W(p2 + kRecDeadPad) == h.Shadow() && Clean(g));
        CHECK(EndsClean(b, g, h));
    }
    {
        // No block and route A (today's runtime), co-op off: P2 runs one frame
        // on Player 1's input; in the next, V4 finds it and its own call runs
        // the tick (P2 is not known when P1 moves), which bubbles it.
        Guest g(b);
        co::CoopHooks h{ModelConfig()};
        h.SetEnabled(false);
        g.H = &h;
        g.Restore(snap);
        h.NoteStateRestored(nullptr);
        g.HwStickX = 1.0F;
        g.Frame();
        CHECK(!g.Dead(p2) && g.Pos(p2).x > parked.x);
        const sc::Vec3 after1 = g.Pos(p2);
        g.Frame();
        CHECK(g.Dead(p2) && Near(g.Pos(p2), after1, 0.0F) && h.Stats().TicksFromP2 == 1U);
        g.Frames(4);
        CHECK(h.Installed() && g.M.W(p2 + kRecDeadPad) == h.Shadow() && Clean(g));
        CHECK(EndsClean(b, g, h));
    }
    {
        // No block, co-op on: P2 is found at once and keeps playing on its
        // own shadow, which sits right behind it.
        Rig r(b);
        r.G.Restore(snap);
        r.H.NoteStateRestored(r.G.M, nullptr);
        r.H.SetPort1({0x4U, 0.0F, 0.0F});
        r.G.Frames(2);
        CHECK(r.H.Player2() == p2 && r.H.State() == co::P2State::Active && r.H.Stats().Relearnt == 1U);
        // the state's own copy of the block names the course scene too
        CHECK(r.H.Shadow() == p2 + co::kPlayerActorSize && r.H.Scene() == r.G.SceneObj);
        CHECK(r.H.Stats().MirrorRestored == 1U);
        CHECK(r.G.M.W(p2 + kRecPad) == r.H.Shadow() && r.G.M.W(r.H.Shadow() + co::kCtrlHold) == 0x4U);
        CHECK(!r.G.Dead(p2) && Clean(r.G));
    }
    {
        // The same into an engine that reads no copy: found, scene not known.
        Rig r(b, LegacyConfig());
        r.G.Restore(snap);
        r.H.NoteStateRestored(r.G.M, nullptr);
        r.H.SetPort1({0x4U, 0.0F, 0.0F});
        r.G.Frames(2);
        CHECK(r.H.Player2() == p2 && r.H.State() == co::P2State::Active && r.H.Stats().Relearnt == 1U);
        CHECK(r.H.Scene() == 0U && r.H.Stats().MirrorRestored == 0U);
        CHECK(r.G.M.W(p2 + kRecPad) == r.H.Shadow() && !r.G.Dead(p2) && Clean(r.G));
    }
    {
        // Saved without co-op, loaded with co-op on: the hooks are in, P2
        // joins at the next course.
        Guest plain(b);
        plain.CreateCourse();
        plain.Frames(5);
        for (const bool full : {false, true}) {
            Rig r(b);
            r.G.Restore(plain.Take(), full);
            r.H.NoteStateRestored(nullptr);
            r.G.Frames(3);
            CHECK(r.H.Installed() && r.H.Player2() == 0U && r.G.Actors.size() == 1U);
            r.G.CreateCourse();
            r.G.Frame();
            CHECK(r.H.Player2() != 0U && r.G.Actors.size() == 2U && Clean(r.G));
        }
    }
    {
        // A full state into a fresh engine that never saw a restore notice:
        // the PCs in the slots are still served.
        Guest g(b);
        co::CoopHooks h{ModelConfig()};
        g.H = &h;
        g.Restore(snap, true);
        CHECK(h.HandlesPc(h.Pc(co::CoopHooks::kV4)));
        g.Frame();
        CHECK(h.Build() == &b && h.Installed() && Clean(g));
    }
}

void TestNoDamageQuery(const co::CoopBuild& b) {
    for (bool takes : {true, false}) {
        co::HookConfig cfg = ModelConfig();
        cfg.Player2TakesDamage = takes;
        Rig r(b, cfg);
        r.G.CreateCourse();
        const uint32_t p2 = r.H.Player2();
        auto component = [&](uint32_t p) {
            return r.G.M.W(r.G.M.W(p + co::kPlayerStateHolder) + co::kStateHolderNoDamage);
        };
        bool answer = !takes;
        CHECK(r.H.QueryNoDamage(r.G.M, component(p2), &answer) && answer == !takes);
        CHECK(!r.H.QueryNoDamage(r.G.M, component(r.G.P1), &answer));
        CHECK(!r.H.QueryNoDamage(r.G.M, 0U, &answer));
    }
}

void TestFaults(const co::CoopBuild& b) {
    {
        Rig r(b);  // a call target missing mid-chain: P1 still gets its movement
        r.G.CreateCourse();
        r.G.Frame();
        r.G.M.S(kStateVt + co::kStateIsDeadSlot, 0U);
        r.G.HwBits = 0x5U;
        r.G.HwStickX = 1.0F;
        const float x = r.G.Pos(r.G.P1).x;
        r.G.Frame();
        CHECK(r.H.Stats().ChainFaults == 1U && r.G.M.W(r.G.Real + co::kCtrlHold) == 0x5U);
        CHECK(Near(r.G.Pos(r.G.P1).x, x + 0.5F) && r.G.M.W(r.G.P1 + kRecPlayer) == r.G.P1);
        CHECK(r.G.M.W(r.G.Arr) == r.G.Real && Clean(r.G));
        r.G.M.S(kStateVt + co::kStateIsDeadSlot, kFnIsDead);
        r.G.Frame();
        CHECK(r.H.Stats().ChainFaults == 1U && Clean(r.G));
    }
    {
        Rig r(b);  // P2 without a state object: still checked for pits
        r.G.CreateCourse();
        r.G.Frame();
        const uint32_t p2 = r.H.Player2();
        r.G.M.S(p2 + co::kPlayerStateObject, 0U);
        r.G.M.SF(p2 + kRecFall, -3.0F);
        r.G.Frames(12);
        CHECK(r.G.Dead(p2) && r.H.Stats().DeathAreaAhead >= 1U && Clean(r.G));
    }
}

// The course scene ends: P2 and its shadow go with its heap, and the world
// map that follows puts its camera where the course's was.
void TestSceneLifetime(const co::CoopBuild& b) {
    {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        r.H.SetPort1({0x1U, 0.5F, 0.0F});
        g.Frames(3);
        const uint32_t p2 = r.H.Player2();
        const uint32_t basis = g.BasisCam;
        CHECK(p2 != 0U && r.H.Scene() == g.SceneObj && r.H.Stats().Ticks == 3U);
        // Some other course scene object going away is not this one.
        const uint32_t other = g.Alloc(0x9CU);
        g.M.S(other, g.SceneVt);
        g.CallVirtual(other, co::kVtSceneDelete, {});
        CHECK(g.OtherScenesDeleted == 1U && r.H.Player2() == p2);
        // The course ends: the engine forgets P2 and its shadow first.
        g.EndScene();
        CHECK(g.ScenesDeleted == 1U && r.H.Stats().SceneEnded == 1U);
        CHECK(r.H.Player2() == 0U && r.H.Shadow() == 0U && r.H.Player1() == 0U);
        CHECK(g.M.W(g.App + co::kAppPlayerActor) == g.P1);  // stale, as in the game
        // The world map: nothing of the old course is touched, and its
        // camera (at the old camera's address) is the game's own.
        g.CreateWorldMap();
        CHECK(g.BasisCam == basis);
        const uint64_t framed = r.H.Stats().CameraFramed;
        for (int i = 0; i < 30; ++i) {
            g.Frame();
            CHECK(Near(g.M.V(g.BasisCam + co::kLookAtPos), sc::Vec3{100.0F, 5.0F, 20.0F}, 0.0F));
        }
        CHECK(r.H.Stats().CameraFramed == framed && r.H.Stats().Ticks == 3U);
        CHECK(g.M.PoisonTouches == 0U && Clean(g));
        // The next course: a new P2 in the new scene heap.
        g.CreateCourse();
        g.Frame();
        CHECK(r.H.Player2() != 0U && r.H.Stats().Spawned == 2U && !g.Dead(r.H.Player2()) && Clean(g));
    }
    {
        // Re-learnt after a load without a block or a guest copy of it, the
        // scene is not known: any course scene's end then ends P2.
        Rig r(b, LegacyConfig());
        r.G.CreateCourse();
        r.G.Frames(2);
        const Guest::Snapshot snap = r.G.Take();
        r.G.Restore(snap);
        r.H.NoteStateRestored(r.G.M, nullptr);
        r.G.Frames(2);
        CHECK(r.H.Stats().Relearnt == 1U && r.H.Scene() == 0U && r.H.Player2() != 0U);
        const uint32_t other = r.G.Alloc(0x9CU);
        r.G.M.S(other, r.G.SceneVt);
        r.G.CallVirtual(other, co::kVtSceneDelete, {});
        CHECK(r.H.Player2() == 0U && Clean(r.G));
    }
    {
        // With the guest copy the scene is known again after the load: some
        // other course scene's end leaves P2 alone, its own ends it.
        Rig r(b);
        r.G.CreateCourse();
        r.G.Frames(2);
        const Guest::Snapshot snap = r.G.Take();
        r.G.Restore(snap);
        r.H.NoteStateRestored(r.G.M, nullptr);
        r.G.Frames(2);
        CHECK(r.H.Stats().MirrorRestored == 1U && r.H.Scene() == r.G.SceneObj && r.H.Player2() != 0U);
        const uint32_t other = r.G.Alloc(0x9CU);
        r.G.M.S(other, r.G.SceneVt);
        r.G.CallVirtual(other, co::kVtSceneDelete, {});
        CHECK(r.H.Player2() != 0U);
        r.G.EndScene();
        CHECK(r.H.Player2() == 0U && r.H.Stats().SceneEnded == 1U && Clean(r.G));
    }
}

// P2 touches P1: P1's handler runs inside P2's call, and must see P1's world.
void TestP2TouchesP1(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    const uint32_t pole = g.MakeObject(b.GrabFilter[7].Slot);  // the goal pole
    g.Touch = {{p2, g.P1}};
    g.AttackMsg = 3U;
    g.ForwardGrabTo = pole;
    g.Frame();
    CHECK(g.M.W(g.P1 + kRecMsg) == 3U && g.M.W(g.P1 + kRecMsgPlayer) == g.P1);
    CHECK(g.M.W(g.P1 + kRecMsgPad) == g.Real && g.M.W(g.P1 + kRecMsgConst) == b.MarioConst);
    CHECK(r.H.Stats().P1ScopesEntered == 1U && g.M.W(p2 + kRecHandled) == 1U);
    // A grab P1's handler passes on is P1's own: not filtered.
    CHECK(g.M.W(pole + kObjBound) == g.P1 && g.M.W(pole + kObjGrabs) == 1U);
    CHECK(r.H.Stats().GrabsFiltered == 0U);
    // P2's own attack ran in P2's world, and everything is back after.
    CHECK(g.M.W(p2 + kRecAtkPlayer) == p2);
    CHECK(g.M.W(g.App + co::kAppPlayerActor) == g.P1 && g.M.W(g.Arr) == g.Real);
    CHECK(r.H.Scope().Depth() == 0U && r.H.Stats().ScopeFaults == 0U && Clean(g));
}

// P2 into its bubble and out again: the view eases, it never jumps.
void TestBubbleCamera(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    g.M.SV(g.Trans(p2), g.Pos(g.P1) + sc::Vec3{30.0F, 0.0F, 0.0F});
    g.Frames(60);
    const sc::Vec3 game = g.Pos(g.P1) + sc::Vec3{0.0F, 5.0F, 20.0F};
    auto eye = [&] { return g.M.V(g.BasisCam + co::kLookAtPos); };
    CHECK(sc::Length(eye() - game) > 10.0F);  // framed wide for two
    g.M.S(g.M.W(p2 + co::kPlayerStateObject) + 8U, 1U);
    float worst = 0.0F;
    sc::Vec3 last = eye();
    for (int i = 0; i < 150; ++i) {
        g.Frame();
        worst = std::max(worst, sc::Length(eye() - last));
        last = eye();
    }
    CHECK(r.H.State() == co::P2State::Hidden && worst < 3.0F);
    CHECK(sc::Length(eye() - game) < 0.5F);  // back to P1's own view
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    worst = 0.0F;
    for (int i = 0; i < 30; ++i) {
        g.Frame();
        worst = std::max(worst, sc::Length(eye() - last));
        last = eye();
    }
    CHECK(r.H.State() == co::P2State::Active && r.H.Stats().Revived == 1U && worst < 3.0F && Clean(g));
}

// Out of normal play (a miss, the goal): the view eases back to the game's
// own, P2 keeps playing, nothing asks for a rescue; brief in-play hit-stop
// nerves (+4 / +8) keep P2 framed without camera oscillation.
void TestOutOfPlay(const co::CoopBuild& b) {
    const uint32_t outNerve = b.CourseNervePlay + 12U;
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    g.M.SV(g.Trans(p2), g.Pos(g.P1) + sc::Vec3{30.0F, 0.0F, 0.0F});
    g.Frames(60);
    const sc::Vec3 game = g.Pos(g.P1) + sc::Vec3{0.0F, 5.0F, 20.0F};
    auto eye = [&] { return g.M.V(g.BasisCam + co::kLookAtPos); };
    const sc::Vec3 steadyEye = eye();
    CHECK(sc::Length(steadyEye - game) > 10.0F);
    // Hit-stop / brick-break nerves (+4 and +8) keep p2Active true (zero camera oscillation!).
    g.SetSceneNerve(b.CourseNervePlay + 4U);
    g.Frames(10);
    CHECK(r.H.Stats().CameraOutOfPlay == 0U && sc::Length(eye() - steadyEye) < 0.25F);
    g.SetSceneNerve(b.CourseNervePlay + 8U);
    g.Frames(10);
    CHECK(r.H.Stats().CameraOutOfPlay == 0U && sc::Length(eye() - steadyEye) < 0.25F);
    // Real out-of-play nerve (+12): view eases back to P1 alone.
    g.SetSceneNerve(outNerve);
    float worst = 0.0F;
    sc::Vec3 last = eye();
    for (int i = 0; i < 150; ++i) {
        g.Frame();
        worst = std::max(worst, sc::Length(eye() - last));
        last = eye();
    }
    CHECK(worst < 3.0F && sc::Length(eye() - game) < 0.5F);
    CHECK(r.H.State() == co::P2State::Active && r.H.Stats().CameraOutOfPlay >= 150U);
    g.M.SV(g.Trans(p2), g.Pos(g.P1) + sc::Vec3{55.0F, 0.0F, 0.0F});  // past the leash
    g.Frames(3);
    CHECK(r.H.Stats().Warped == 0U && r.H.Stats().Hidden == 0U && !g.Dead(p2));
    g.SetSceneNerve(b.CourseNervePlay);
    g.Frames(2);
    // Normal leash enters a Rescue Bubble instead of instant Warp.
    CHECK(r.H.State() == co::P2State::Hidden && r.H.CurrentBubbleReason() == co::BubbleReason::Rescue);
    g.Frames(35);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frame();
    r.H.SetPort1({});
    CHECK(r.H.State() == co::P2State::Active);
    g.M.SV(g.Trans(p2), g.Pos(g.P1) + sc::Vec3{30.0F, 0.0F, 0.0F});
    g.Frames(60);
    CHECK(sc::Length(eye() - game) > 10.0F && Clean(g));
    // A P2 in its bubble stays there through the game's staging (P1's miss,
    // the goal): its button waits for normal play.
    r.H.SetEnabled(false);
    g.Frame();
    r.H.SetEnabled(true);
    CHECK(g.Dead(p2) && r.H.State() == co::P2State::Hidden);
    const uint64_t revived = r.H.Stats().Revived;
    g.SetSceneNerve(outNerve);
    g.Frames(40);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frame();
    r.H.SetPort1({});
    g.Frames(2);
    CHECK(g.Dead(p2) && r.H.Stats().Revived == revived);
    g.SetSceneNerve(b.CourseNervePlay);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frame();
    r.H.SetPort1({});
    g.Frame();
    CHECK(!g.Dead(p2) && r.H.Stats().Revived == revived + 1U && Clean(g));
    g.M.SV(g.Trans(p2), g.Pos(g.P1) + sc::Vec3{30.0F, 0.0F, 0.0F});
    g.Frames(60);
    // After a load with the guest copy the scene is known, and its staging
    // is still Player 1's alone.
    {
        Rig m(b);
        m.G.Restore(g.Take());
        m.H.NoteStateRestored(m.G.M, nullptr);
        m.G.M.S(m.G.M.W(m.G.SceneObj + co::kSceneNerveKeeper) + co::kKeeperNerve, outNerve);
        m.G.Frames(200);
        const sc::Vec3 mGame = m.G.Pos(m.G.P1) + sc::Vec3{0.0F, 5.0F, 20.0F};
        CHECK(m.H.Stats().MirrorRestored == 1U && m.H.Scene() == m.G.SceneObj);
        CHECK(m.H.Stats().CameraOutOfPlay >= 190U);
        CHECK(sc::Length(m.G.M.V(m.G.BasisCam + co::kLookAtPos) - mGame) < 0.5F && Clean(m.G));
    }
    // After a relearn without the copy the scene is not known: whatever its
    // nerve, it counts as in play, as before the gate.
    Rig q(b, LegacyConfig());
    q.G.Restore(g.Take());
    q.H.NoteStateRestored(q.G.M, nullptr);
    q.G.M.S(q.G.M.W(q.G.SceneObj + co::kSceneNerveKeeper) + co::kKeeperNerve, outNerve);
    q.G.Frames(60);
    const sc::Vec3 qGame = q.G.Pos(q.G.P1) + sc::Vec3{0.0F, 5.0F, 20.0F};
    CHECK(q.H.Stats().Relearnt == 1U && q.H.Scene() == 0U && q.H.Stats().CameraOutOfPlay == 0U);
    CHECK(sc::Length(q.G.M.V(q.G.BasisCam + co::kLookAtPos) - qGame) > 10.0F && Clean(q.G));
}

// Normal leash (no P1 warp lead): P2 enters a 3D World Rescue Bubble instead of instant Warp.
void TestLeashWarp(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    g.M.SV(g.Trans(p2), g.Pos(g.P1) + sc::Vec3{55.0F, 0.0F, 0.0F});
    g.Frame();
    CHECK(r.H.Stats().Warped == 0U && g.Dead(p2) && r.H.State() == co::P2State::Hidden);
    CHECK(r.H.CurrentBubbleReason() == co::BubbleReason::Rescue);
    g.Frames(35);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frame();
    r.H.SetPort1({});
    CHECK(!g.Dead(p2) && r.H.State() == co::P2State::Active);
    CHECK(Near(g.Pos(p2), g.Pos(g.P1) + sc::Vec3{-2.0F, 0.0F, 0.0F}));
    CHECK(r.H.Stats().Warped == 0U && r.H.Stats().Hidden == 1U && Clean(g));
}

// P1 hidden (in a pipe, or its miss): the executor still calls its
// movement, so the tick keeps running and P2 keeps playing; past the leash
// P2 enters a Rescue Bubble cleanly.
void TestP1Hidden(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    g.M.S(g.P1 + co::kActorDeadFlag, (g.M.W(g.P1 + co::kActorDeadFlag) & ~0xFFU) | 1U);
    const sc::Vec3 p1At = g.Pos(g.P1);
    const uint64_t ticks = r.H.Stats().Ticks;
    const sc::Vec3 p2At = g.Pos(p2);
    r.H.SetPort1({0x0U, 1.0F, 0.0F});
    g.Frames(4);
    CHECK(r.H.Stats().Ticks == ticks + 4U && Near(g.Pos(g.P1), p1At, 0.0F));
    CHECK(g.Pos(p2).x > p2At.x + 1.5F && r.H.State() == co::P2State::Active);
    g.M.SV(g.Trans(p2), p1At + sc::Vec3{55.0F, 0.0F, 0.0F});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Hidden && r.H.CurrentBubbleReason() == co::BubbleReason::Rescue);
    g.M.S(g.P1 + co::kActorDeadFlag, g.M.W(g.P1 + co::kActorDeadFlag) & ~0xFFU);
    r.H.SetPort1({});
    g.Frames(35);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frame();
    r.H.SetPort1({});
    CHECK(r.H.State() == co::P2State::Active && Clean(g));
}

// The engine's defaults are in the game's units (a player about 100 tall),
// and the tuned 3D World bubble/bounce/framing settings match specification.
void TestGameScale(const co::CoopBuild& b) {
    const co::HookConfig game;
    CHECK(game.SpawnOffsetX >= 60.0F && game.ReviveOffsetX == 0.0F &&
          Near(game.ReviveSideOffset, 0.0F) && Near(game.ReviveOffsetY, 24.0F) &&
          game.ReviveGraceSteps >= 8U && game.PlayerRadius >= 40.0F);
    CHECK(Near(game.BubbleHoverHeight, 190.0F) && Near(game.BubbleHoverSideOffset, -142.0F));
    CHECK(Near(game.BubbleTouchRadius, 114.0F) && Near(game.BubbleTouchVerticalReach, 60.0F) &&
          Near(game.TouchPopDelaySeconds, 0.85F) && Near(game.BubbleJumpMinRise, 72.0F));
    CHECK(Near(game.MaxVerticalSep, 760.0F) && Near(game.SubAreaWarpDistance, 1200.0F) &&
          Near(game.P1WarpLeadSeconds, 3.5F) && Near(game.Framing.OffscreenGraceSeconds, 1.35F));
    CHECK(Near(game.PlayerBounceRadiusXZ, 46.0F));
    CHECK(game.Framing.LeashDistance >= 1000.0F && game.Framing.MaxExtraDistance >= 500.0F);
    co::HookConfig cfg = ModelConfig();
    cfg.Framing.LeashDistance = 10.0F;
    Rig r(b, cfg);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    g.M.SV(g.Trans(p2), g.Pos(g.P1) + sc::Vec3{12.0F, 0.0F, 0.0F});  // inside the default 40
    g.Frame();
    CHECK(r.H.Stats().Warped == 0U && g.Dead(p2) && r.H.State() == co::P2State::Hidden &&
          r.H.CurrentBubbleReason() == co::BubbleReason::Rescue && Clean(g));
}

// The frame's tick runs from P2's movement when P1 has not moved first: P1
// frozen (out of the execute list), or moving after P2. Once a frame either way.
void TestTickFromP2(const co::CoopBuild& b) {
    {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p2 = r.H.Player2();
        const uint32_t shadow = r.H.Shadow();
        g.Paused.insert(g.P1);
        const uint64_t ticks = r.H.Stats().Ticks;
        r.H.SetPort1({0x1U, 0.0F, 0.0F});
        g.Frame();
        CHECK(g.M.W(shadow + co::kCtrlTrigger) == 0x1U && g.M.W(p2 + kRecPad) == shadow);
        g.Frame();
        CHECK(g.M.W(shadow + co::kCtrlTrigger) == 0U && g.M.W(shadow + co::kCtrlHold) == 0x1U);
        CHECK(r.H.Stats().Ticks == ticks + 2U && r.H.Stats().TicksFromP2 == 2U);
        r.H.SetPort1({});
        g.M.SF(p2 + kRecFall, -3.0F);
        g.Frames(6);
        CHECK(g.Dead(p2) && r.H.State() == co::P2State::Hidden && r.H.Stats().DeathAreaAhead == 1U);
        g.M.SF(p2 + kRecFall, 0.0F);
        g.Frames(65);  // wait out 2.0s pit hide so bubble descends
        g.Frames(35);  // wait out revive delay
        r.H.SetPort1({0x1U, 0.0F, 0.0F});
        g.Frames(2);
        CHECK(!g.Dead(p2) && r.H.State() == co::P2State::Active && r.H.Stats().Revived == 1U);
        CHECK(r.H.Stats().Ticks == ticks + 110U && r.H.Stats().TicksFromP2 == 110U && Clean(g));
    }
    {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p2 = r.H.Player2();
        const uint32_t shadow = r.H.Shadow();
        std::reverse(g.Actors.begin(), g.Actors.end());  // P2 moves first
        const uint64_t ticks = r.H.Stats().Ticks;
        r.H.SetPort1({0x1U, 0.5F, 0.0F});
        g.HwStickX = -0.5F;
        const sc::Vec3 p1At = g.Pos(g.P1);
        const sc::Vec3 p2At = g.Pos(p2);
        g.Frame();
        CHECK(g.M.W(shadow + co::kCtrlTrigger) == 0x1U);  // this frame's edge, not last frame's
        g.Frames(9);
        CHECK(r.H.Stats().Ticks == ticks + 10U && r.H.Stats().TicksFromP2 == 10U);
        CHECK(g.Pos(p2).x > p2At.x + 2.0F && g.Pos(g.P1).x < p1At.x - 2.0F);
        CHECK(g.M.W(g.P1 + kRecPad) == g.Real && g.M.W(p2 + kRecPad) == shadow && Clean(g));
    }
}

// Route A: a course made in the frame before the Update that takes the load
// still gets its P2 (the new scene supersedes the loaded one).
void TestCreationDuringLoad(const co::CoopBuild& b) {
    Rig a(b);
    a.G.CreateCourse();
    a.G.Frames(3);
    const Guest::Snapshot snap = a.G.Take();
    Rig r(b);
    r.G.Restore(snap);
    r.H.NoteStateRestored(nullptr);
    r.G.EndScene();
    r.G.CreateCourse();
    CHECK(r.H.Player2() != 0U && r.H.Stats().Spawned == 1U && r.H.Scene() == r.G.SceneObj);
    r.G.Frames(3);
    CHECK(r.H.State() == co::P2State::Active && !r.G.Dead(r.H.Player2()) && r.H.Stats().Relearnt == 0U);
    CHECK(Clean(r.G));
}

// A state saved after a load but before the engine has looked at it holds
// what the load held.
void TestSaveWhileLoading(const co::CoopBuild& b) {
    Rig a(b);
    a.G.CreateCourse();
    a.H.SetPort1({0x3U, 0.5F, 0.0F});
    a.G.Frames(5);
    const co::PersistBlock block = a.H.SaveState();
    const Guest::Snapshot snap = a.G.Take();
    const uint32_t p2 = a.H.Player2();
    Rig r(b);
    r.G.CreateCourse();
    r.G.Frames(2);
    r.G.Restore(snap);
    r.H.NoteStateRestored(&block);
    const co::PersistBlock again = r.H.SaveState();
    CHECK(std::memcmp(&again, &block, sizeof block) == 0);
    r.H.NoteStateRestored(nullptr);
    const co::PersistBlock none = r.H.SaveState();
    CHECK(none.P2 == 0U && none.Magic == co::PersistBlock::kMagic);
    // loading that empty block still finds P2
    Rig q(b);
    q.G.Restore(snap);
    q.H.NoteStateRestored(q.G.M, &none);
    q.G.Frames(2);
    CHECK(q.H.Player2() == p2 && q.H.Stats().Relearnt == 1U && q.H.Stats().RestoreRejected == 0U && Clean(q.G));
}

// Route A, no block, co-op off: a session whose read-only segment still has
// the hooks in and one that never had them play the same state the same way.
void TestRestoreDeterminism(const co::CoopBuild& b) {
    Rig a(b);
    a.G.CreateCourse();
    a.H.SetPort1({0x3U, 0.5F, 0.0F});
    a.G.Frames(10);
    const Guest::Snapshot snap = a.G.Take();
    const uint32_t p2 = a.H.Player2();
    Rig in(b);
    in.H.SetEnabled(false);
    Guest out(b);
    co::CoopHooks h{ModelConfig()};
    h.SetEnabled(false);
    out.H = &h;
    in.G.Restore(snap);
    out.Restore(snap);
    in.H.NoteStateRestored(nullptr);
    h.NoteStateRestored(nullptr);
    in.G.HwStickX = out.HwStickX = 1.0F;
    for (int i = 0; i < 8; ++i) {
        in.G.Frame();
        out.Frame();
        CHECK(in.G.M.SameAs(out.M, 1) && in.G.M.SameAs(out.M, 3));
    }
    CHECK(in.G.Dead(p2) && in.H.Installed() && h.Installed());
    CHECK(Clean(in.G) && Clean(out));
}

// Equal states are equal bytes: the block has no padding to differ in.
void TestPersistBytes(const co::CoopBuild& b) {
    auto run = [](Rig& r) {
        r.G.CreateCourse();
        for (int i = 0; i < 40; ++i) {
            r.G.HwStickX = static_cast<float>(i % 3 - 1) * 0.5F;
            r.H.SetPort1({static_cast<uint32_t>(i) & 0x7U, 0.25F, 0.0F});
            r.G.Frame();
        }
    };
    Rig x(b);
    Rig y(b);
    run(x);
    run(y);
    const co::PersistBlock bx = x.H.SaveState();
    const co::PersistBlock by = y.H.SaveState();
    CHECK(std::memcmp(&bx, &by, sizeof bx) == 0);
    alignas(co::PersistBlock) unsigned char dirty[sizeof(co::PersistBlock)];
    std::memset(dirty, 0xCC, sizeof dirty);
    const auto* p = new (dirty) co::PersistBlock(x.H.SaveState());
    CHECK(std::memcmp(p, &bx, sizeof bx) == 0);
    CHECK(Clean(x.G) && Clean(y.G));
}

// After a load without a block the engine looks for P2 until it finds it or
// the scene ends. A P2 in its bubble still gets movement calls, so it is
// found, and comes back in its bubble with a free rescue. A P2 that does not
// move for a while (a pause) is found once it moves again; with co-op off the
// engine stops looking once P1 has moved a few times without it.
void TestRelearnWindow(const co::CoopBuild& b) {
    Rig a(b);
    a.G.CreateCourse();
    a.G.Frame();
    const uint32_t p2 = a.H.Player2();
    a.G.M.S(a.G.M.W(p2 + co::kPlayerStateObject) + 8U, 1U);
    a.G.Frame();
    a.G.M.S(a.G.M.W(p2 + co::kPlayerStateObject) + 8U, 0U);  // hidden, not a real death now
    CHECK(a.G.Dead(p2) && a.H.State() == co::P2State::Hidden);
    const Guest::Snapshot snap = a.G.Take();  // P2 in its bubble
    {
        Rig r(b);
        r.G.Restore(snap);
        r.H.NoteStateRestored(r.G.M, nullptr);
        const int lives = r.G.Lives();
        r.G.Frames(2);
        CHECK(r.H.Player2() == p2 && r.H.Stats().Relearnt == 1U && r.H.State() == co::P2State::Hidden);
        CHECK(r.G.Dead(p2) && r.H.Shadow() == p2 + co::kPlayerActorSize);
        r.G.Frames(40);  // past the revive delay
        CHECK(r.H.State() == co::P2State::Hidden);
        r.H.SetPort1({0x1U, 0.0F, 0.0F});
        r.G.Frames(3);
        CHECK(r.H.State() == co::P2State::Active && !r.G.Dead(p2) && r.H.Stats().Revived == 1U);
        CHECK(Near(r.G.Pos(p2), r.G.Pos(r.G.P1) + sc::Vec3{-2.0F, 0.0F, 0.0F}, 1.0F));
        r.G.Frames(3);
        // the state's copy of the block says P2 died: the rescue costs its life
        CHECK(r.G.Lives() == lives - 1 && r.H.Stats().LivesCharged == 1U && Clean(r.G));
    }
    {
        // Without the copy what put P2 there is not known: that rescue is free.
        Rig r(b, LegacyConfig());
        r.G.Restore(snap);
        r.H.NoteStateRestored(r.G.M, nullptr);
        const int lives = r.G.Lives();
        r.G.Frames(42);
        r.H.SetPort1({0x1U, 0.0F, 0.0F});
        r.G.Frames(6);
        CHECK(r.H.State() == co::P2State::Active && !r.G.Dead(p2) && r.H.Stats().Revived == 1U);
        CHECK(r.G.Lives() == lives && r.H.Stats().LivesCharged == 0U && Clean(r.G));
    }
    {
        Rig r(b);
        r.G.Restore(snap);
        r.H.NoteStateRestored(r.G.M, nullptr);
        r.G.Paused.insert(p2);
        r.G.Paused.insert(r.G.P1);  // the whole course paused
        r.G.Frames(30);
        CHECK(r.H.Player2() == 0U && r.H.Stats().Relearnt == 0U && r.H.Installed());
        r.G.Paused.clear();
        r.G.Frames(2);
        CHECK(r.H.Player2() == p2 && r.H.Stats().Relearnt == 1U && r.H.State() == co::P2State::Hidden);
        CHECK(Clean(r.G));
    }
    {
        // co-op on, P1 moving, P2 not (left out of the execute list for a while)
        Rig r(b);
        r.G.Restore(snap);
        r.H.NoteStateRestored(r.G.M, nullptr);
        r.G.Paused.insert(p2);
        r.G.Frames(12);
        CHECK(r.H.Player2() == 0U && r.H.Installed());
        r.G.Paused.clear();
        r.G.Frame();
        CHECK(r.H.Player2() == p2 && r.H.Stats().Relearnt == 1U && Clean(r.G));
    }
    {
        // co-op off, P1 moving, P2 not (left out of the execute list)
        Rig r(b);
        r.H.SetEnabled(false);
        r.G.Restore(snap);
        r.H.NoteStateRestored(r.G.M, nullptr);
        r.G.Paused.insert(p2);
        r.G.Frames(3);
        CHECK(r.H.Installed() && r.H.WantsUpdate());
        r.G.Frames(3);
        CHECK(!r.H.Installed() && !r.H.WantsUpdate() && r.H.Stats().Relearnt == 0U && Clean(r.G));
    }
    {
        // co-op on: the scene's end stops the search too
        Rig r(b);
        r.G.Restore(snap);
        r.H.NoteStateRestored(r.G.M, nullptr);
        r.G.Paused.insert(p2);
        r.G.Frames(10);
        r.G.EndScene();
        r.G.CreateWorldMap();
        r.G.Paused.clear();
        r.H.SetEnabled(false);
        r.G.Frames(3);
        CHECK(r.H.Stats().Relearnt == 0U && !r.H.Installed() && !r.H.WantsUpdate() && Clean(r.G));
    }
}

// The read-only probe sampler: what it reports, and that it never writes.
void TestProbe(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    co::CoopProbe probe;
    char line[640];
    const co::ProbeSample s0 = probe.Sample(g.M, r.H);
    CHECK(s0.P2 == 0U && probe.FormatIfChanged(s0, line, sizeof line) > 0);
    CHECK(probe.FormatIfChanged(probe.Sample(g.M, r.H), line, sizeof line) == 0);  // no change, no line
    g.CreateCourse();
    g.HwBits = 0x2U;
    r.H.SetPort1({0x81U, 0.0F, 0.0F});
    g.Frame();
    const co::ProbeSample s = probe.Sample(g.M, r.H);
    CHECK(s.P2 == r.H.Player2() && s.State == co::P2State::Active && s.P2DeadFlag == 0U);
    CHECK(s.RealHold == 0x2U && s.RealTrigger == 0x2U && s.ShadowHold == 0x81U && s.ShadowTrigger == 0x81U);
    CHECK(s.P2X == g.Pos(s.P2).x && s.P2Y == g.Pos(s.P2).y);
    CHECK(probe.FormatIfChanged(s, line, sizeof line) > 0 && std::strstr(line, "shadow t=00000081") != nullptr);
    CHECK(s.Scene == g.SceneObj && s.Spawned == 1U && s.SceneEnded == 0U);
    CHECK(!s.TickFromP2 && !s.OutOfPlay);
    g.Paused.insert(g.P1);  // the execute order: P2 ran the tick
    g.Frame();
    const co::ProbeSample t = probe.Sample(g.M, r.H);
    CHECK(t.TickFromP2 && t.TicksFromP2 == 1U && probe.FormatIfChanged(t, line, sizeof line) > 0);
    CHECK(std::strstr(line, "p2tick=1 ") != nullptr && std::strstr(line, "p2ticks=1 ") != nullptr);
    g.Paused.clear();
    // CourseNervePlay + 4 is SM3DL's brief in-play hit-stop nerve (brick break): stays in play!
    g.SetSceneNerve(b.CourseNervePlay + 4U);
    g.Frame();
    CHECK(!probe.Sample(g.M, r.H).OutOfPlay);
    g.SetSceneNerve(b.CourseNervePlay + 12U);  // genuine out-of-play nerve (pause/goal/intro)
    g.Frame();
    const co::ProbeSample o = probe.Sample(g.M, r.H);
    CHECK(!o.TickFromP2 && o.OutOfPlay && probe.FormatIfChanged(o, line, sizeof line) > 0);
    CHECK(std::strstr(line, "p2tick=0 outplay=1 ") != nullptr);
    g.SetSceneNerve(b.CourseNervePlay);
    const uint32_t state = g.M.W(s.P2 + co::kPlayerStateObject);
    g.M.S(g.M.W(state + 0x10U) + 4U, 91U);  // the count "is dead" compares with 90
    g.M.S(state + 8U, 1U);                  // the model's own answer
    g.Frame();
    const Guest::Snapshot before = g.Take();
    const co::ProbeSample d = probe.Sample(g.M, r.H);
    CHECK(d.P2MissCount == 91U && d.P2DeadFlag == 1U && d.State == co::P2State::Hidden);
    for (std::size_t region = 0; region < 4; ++region) {
        CHECK(g.M.SameAs(before.Mem, region));
    }
    // The course ends: one line says so, with the scene and P2 gone.
    (void)probe.FormatIfChanged(probe.Sample(g.M, r.H), line, sizeof line);
    g.EndScene();
    const co::ProbeSample e = probe.Sample(g.M, r.H);
    CHECK(e.SceneEnded == 1U && e.Scene == 0U && e.P2 == 0U);
    CHECK(probe.FormatIfChanged(e, line, sizeof line) > 0 && std::strstr(line, "ended=1") != nullptr &&
          std::strstr(line, " lost=0 ") != nullptr);
    CHECK(std::strlen(line) < sizeof line - 1U && Clean(g));
    // Every counter at its widest still fits, and a short buffer is cut.
    co::ProbeSample wide = e;
    wide.Frame = wide.Revived = wide.LivesCharged = wide.ScopeFaults = wide.ChainFaults = ~0ULL;
    wide.Spawned = wide.SceneEnded = wide.SceneUnknown = wide.SceneLost = wide.Relearnt = wide.Warped = ~0ULL;
    wide.TicksFromP2 = wide.OutOfPlayFrames = ~0ULL;
    wide.TickFromP2 = wide.OutOfPlay = true;
    wide.P2X = wide.P2Y = wide.P2Z = -std::numeric_limits<float>::max();
    wide.P2MissCount = ~0U;
    co::CoopProbe fresh;
    const int n = fresh.FormatIfChanged(wide, line, sizeof line);
    CHECK(n == 636 && static_cast<std::size_t>(n) == std::strlen(line) && static_cast<std::size_t>(n) < sizeof line - 1U);
    char small[16];
    co::CoopProbe again;
    CHECK(again.FormatIfChanged(wide, small, sizeof small) == 15 && std::strlen(small) == 15U);
}

// Walking down a slope or falling just above DeathY never falsely triggers
// pit death: actual pos must cross below DeathY.
void TestSlopeIsNotAFall(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    g.DeathY = g.Pos(p2).y - 0.9F;
    g.M.SF(p2 + kRecFall, -0.02F);
    g.Frames(8);
    CHECK(!g.Dead(p2) && r.H.Stats().DeathAreaAhead == 0U);
    // Still above DeathY even while falling faster: no premature rescue!
    g.DeathY = g.Pos(p2).y - 2.0F;
    g.M.SF(p2 + kRecFall, -0.6F);
    g.Frames(2);
    CHECK(!g.Dead(p2) && r.H.Stats().DeathAreaAhead == 0U);
    // Crossing below DeathY triggers actual pit death.
    g.Frames(4);
    CHECK(g.Dead(p2) && r.H.Stats().DeathAreaAhead == 1U);
    g.M.SF(p2 + kRecFall, 0.0F);
    CHECK(Clean(g));
}

// A load without a block on the world map with co-op off: no player moves
// there, so the hooks stay in and pass every call through until the next
// scene with a player, where they come out.
void TestWorldMapLoadOff(const co::CoopBuild& b) {
    Rig a(b);
    a.G.CreateCourse();
    a.G.Frames(3);
    a.G.EndScene();
    a.G.CreateWorldMap();
    a.G.Frames(2);
    const Guest::Snapshot snap = a.G.Take();
    Guest g(b);
    co::CoopHooks h{ModelConfig()};
    h.SetEnabled(false);
    g.H = &h;
    g.Restore(snap);
    h.NoteStateRestored(nullptr);
    g.Frames(300);
    CHECK(h.Installed() && h.WantsUpdate() && h.Player2() == 0U && h.Stats().Ticks == 0U);
    g.CreateCourse();
    g.Frame();
    CHECK(!h.Installed() && !h.WantsUpdate() && h.Player2() == 0U && h.Stats().Spawned == 0U && Clean(g));
    // A build the engine does not know (a slot word that is neither ours
    // nor the game's): nothing to look with, so nothing waits.
    Guest f(b);
    co::CoopHooks hf{ModelConfig()};
    hf.SetEnabled(false);
    f.H = &hf;
    f.M.S(b.GrabFilter[3].Slot, 0x12345678U);
    hf.NoteStateRestored(nullptr);
    f.Frames(10);
    CHECK(!hf.WantsUpdate() && !hf.Installed());
}

// P2 first in the execute list: a load with the block into an engine with
// another history plays out byte for byte like the run that never stopped.
void TestP2FirstBlockLoad(const co::CoopBuild& b) {
    auto script = [](Rig& r, int i) {
        r.G.HwStickX = static_cast<float>(i % 5 - 2) * 0.3F;
        r.H.SetPort1({static_cast<uint32_t>(i * 3) & 0x3FU, static_cast<float>(i % 3 - 1) * 0.9F, 0.0F});
        if (i == 25) {
            r.G.M.S(r.G.M.W(r.H.Player2() + co::kPlayerStateObject) + 8U, 1U);
        }
    };
    Rig r(b);
    r.G.CreateCourse();
    std::reverse(r.G.Actors.begin(), r.G.Actors.end());
    for (int i = 0; i < 20; ++i) {
        script(r, i);
        r.G.Frame();
    }
    const Guest::Snapshot snap = r.G.Take();
    const co::PersistBlock block = r.H.SaveState();
    for (int i = 20; i < 80; ++i) {
        script(r, i);
        r.G.Frame();
    }
    const Guest::Snapshot straight = r.G.Take();
    Rig q(b);
    q.G.CreateCourse();
    q.G.Frames(7);  // its own history (P1 first)
    q.G.Restore(snap);
    q.H.NoteStateRestored(q.G.M, &block);
    for (int i = 20; i < 80; ++i) {
        script(q, i);
        q.G.Frame();
    }
    bool same = true;
    for (std::size_t region = 0; region < 4; ++region) {
        same = same && q.G.M.SameAs(straight.Mem, region);
    }
    CHECK(same && r.H.Stats().TicksFromP2 > 0U && Clean(r.G) && Clean(q.G));
}

// A load taken at V3 (a course made in the frame the load is waiting in),
// with P2 moving first in that same frame: where the tick runs depends on
// the guest only, not on what this session ran before the load.
sc::Vec3 CreationFrameAfterLoad(Rig& r, const Guest::Snapshot& snap) {
    r.G.Restore(snap);
    r.H.NoteStateRestored(nullptr);
    const uint32_t count = r.G.M.W(r.G.Mgr + co::kMgrControllerCount);
    for (uint32_t i = 0; i < count; ++i) {
        r.G.CallVirtual(r.G.M.W(r.G.M.W(r.G.Mgr + co::kMgrControllerArray) + 4U * i), co::kVtCtrlUpdate, {});
    }
    r.G.CreateCourse();
    std::reverse(r.G.Actors.begin(), r.G.Actors.end());
    r.H.SetPort1({0x1U, 1.0F, 0.0F});
    const std::vector<uint32_t> actors = r.G.Actors;
    for (uint32_t a : actors) {
        r.G.CallVirtual(a, co::kVtMovement, {});
    }
    r.H.Update(r.G.M);
    return r.G.Pos(r.H.Player2());
}

void TestLoadAtCreationHistory(const co::CoopBuild& b) {
    Rig a(b);
    a.G.CreateCourse();
    a.G.Frames(3);
    a.G.EndScene();
    a.G.CreateWorldMap();
    a.G.Frames(2);
    const Guest::Snapshot snap = a.G.Take();
    Rig x(b);  // its last frame before the load ran a tick
    x.G.CreateCourse();
    x.G.Frames(3);
    Rig y(b);  // its last frames before the load had no course
    y.G.CreateCourse();
    y.G.Frames(3);
    y.G.EndScene();
    y.G.CreateWorldMap();
    y.G.Frames(2);
    const sc::Vec3 px = CreationFrameAfterLoad(x, snap);
    const sc::Vec3 py = CreationFrameAfterLoad(y, snap);
    CHECK(Near(px, py, 0.0F) && x.H.Stats().TicksFromP2 == y.H.Stats().TicksFromP2);
    CHECK(Clean(x.G) && Clean(y.G));
}

// P1's movement called twice in a frame: one tick, so this frame's trigger
// edge is still on P2's pad when P2 moves.
void TestP1MovesTwice(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    const uint32_t shadow = r.H.Shadow();
    const uint64_t ticks = r.H.Stats().Ticks;
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    const uint32_t count = g.M.W(g.Mgr + co::kMgrControllerCount);
    for (uint32_t i = 0; i < count; ++i) {
        g.CallVirtual(g.M.W(g.M.W(g.Mgr + co::kMgrControllerArray) + 4U * i), co::kVtCtrlUpdate, {});
    }
    g.CallVirtual(g.P1, co::kVtMovement, {});
    g.CallVirtual(g.P1, co::kVtMovement, {});
    const uint32_t trigAtP2 = g.M.W(shadow + co::kCtrlTrigger);
    g.CallVirtual(p2, co::kVtMovement, {});
    CHECK(r.H.Stats().Ticks == ticks + 1U && trigAtP2 == 0x1U && Clean(g));
}

// A chain fault in a tick run from P2's call: P2 still moves, in its scope.
void TestFaultInP2Tick(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    const uint32_t shadow = r.H.Shadow();
    g.Paused.insert(g.P1);
    const uint32_t state = g.M.W(p2 + co::kPlayerStateObject);
    g.M.S(state, 0x00100300U);  // a state vtable whose "is dead" slot is 0
    const uint64_t faults = r.H.Stats().ChainFaults;
    g.M.S(p2 + kRecPad, 0U);
    g.Frame();
    CHECK(r.H.Stats().ChainFaults == faults + 1U && g.M.W(p2 + kRecPad) == shadow);
    CHECK(r.H.Scope().Depth() == 0U && r.H.Stats().TicksFromP2 >= 1U && Clean(g));
}

// A P1-warp lead pull asked for just before the scene leaves active play
// waits for play to come back (and drops if P2 walks back in range meanwhile).
void TestWarpWaitsForPlay(const co::CoopBuild& b) {
    const uint32_t outNerve = b.CourseNervePlay + 12U;
    co::HookConfig cfg = ModelConfig();
    cfg.P1WarpStepDistance = 20.0F;
    cfg.P1WarpLeadSteps = 40U;
    Rig r(b, cfg);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    // P1 warps through a pipe (+60 > LeashDistance 40), then scene leaves play right after camera.
    const sc::Vec3 exit1 = g.Pos(g.P1) + sc::Vec3{60.0F, 0.0F, 0.0F};
    g.M.SV(g.Trans(g.P1), exit1);
    g.AfterCamera = [&g, outNerve] { g.SetSceneNerve(outNerve); };
    g.Frame();
    g.AfterCamera = nullptr;
    CHECK(r.H.Stats().Warped == 0U && !g.Dead(p2));
    g.Frames(3);
    CHECK(r.H.Stats().Warped == 0U && !g.Dead(p2));
    g.SetSceneNerve(b.CourseNervePlay);
    g.Frame();
    CHECK(r.H.Stats().Warped == 1U && Near(g.Pos(p2), g.Pos(g.P1) + sc::Vec3{-2.0F, 0.0F, 0.0F}, 1.0F) && Clean(g));
    // Asked for just before staging, and P2 walks back meanwhile: request is dropped.
    const sc::Vec3 exit2 = g.Pos(g.P1) + sc::Vec3{60.0F, 0.0F, 0.0F};
    g.M.SV(g.Trans(g.P1), exit2);
    g.AfterCamera = [&g, outNerve] { g.SetSceneNerve(outNerve); };
    g.Frame();
    g.AfterCamera = nullptr;
    g.Frames(5);
    const sc::Vec3 back = g.Pos(g.P1) + sc::Vec3{3.0F, 0.0F, 0.0F};
    g.M.SV(g.Trans(p2), back);
    g.Frames(2);
    g.SetSceneNerve(b.CourseNervePlay);
    g.Frames(2);
    CHECK(r.H.Stats().Warped == 1U && Near(g.Pos(p2), back, 0.0F) && Clean(g));
}

// A course end V8 sees while a chain runs is kept and taken at the next
// frame marker, once the chain is done. One V8 never sees (the destructor
// called past the slot) is found by the camera from the scene object's
// vtable word, also after the view was handed back, whether that memory
// was reused or still holds the base vtable. Either way nothing of the
// freed course is touched, and with co-op off the hooks come out.
void TestLostCourse(const co::CoopBuild& b) {
    for (const bool on : {false, true}) {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frames(3);
        bool seen = false;
        g.DuringAreaTest = [&] {
            if (seen) {
                return;
            }
            seen = true;
            uint32_t regs[16]{};
            regs[0] = g.SceneObj;
            regs[14] = 0x00100400U;
            uint32_t next = 0U;
            CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kV8), regs, g.M, &next));
            CHECK(next == b.StageSceneDelete.Original && r.H.Player2() != 0U);  // not inside the chain
        };
        g.Frame();
        g.DuringAreaTest = nullptr;
        CHECK(seen && r.H.Stats().SceneEndDeferred == 1U && r.H.Player2() != 0U);
        r.H.SetEnabled(on);
        g.CallGuest(b.StageSceneDelete.Original, {g.SceneObj});  // the rest of the delete
        g.CreateWorldMap();
        const uint64_t touches = g.M.PoisonTouches;
        g.Frames(3);
        CHECK(g.M.PoisonTouches == touches && r.H.Player2() == 0U);
        CHECK(r.H.Stats().SceneEnded == 1U && r.H.Stats().SceneLost == 0U && r.H.Installed() == on);
        g.CreateCourse();
        g.Frames(3);
        CHECK(Clean(g) && (r.H.Player2() != 0U) == on);
    }
    for (int variant = 0; variant < 4; ++variant) {
        const bool on = (variant & 1) != 0;
        const bool reused = (variant & 2) != 0;
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frames(3);
        if (!on) {
            r.H.SetEnabled(false);
            for (int i = 0; i < 600 && r.H.Stats().CameraSettled == 0U; ++i) {
                g.Frame();
            }
            CHECK(r.H.Stats().CameraSettled == 1U);  // the view already handed back
        }
        const uint32_t p2 = r.H.Player2();
        CHECK(p2 != 0U && r.H.Installed() && g.Dead(p2) == !on);
        g.CallGuest(b.StageSceneDelete.Original, {g.SceneObj});  // the destructor, past V8
        g.CreateWorldMap();
        if (!reused) {
            g.M.S(g.SceneObj, kSceneBaseVt);  // the next scene made elsewhere: the word as freed
        }
        const uint64_t touches = g.M.PoisonTouches;
        const uint64_t framed = r.H.Stats().CameraFramed;
        g.Frames(5);
        CHECK(g.M.PoisonTouches == touches);  // the model keeps the scene object at one address
        CHECK(r.H.Player2() == 0U && r.H.Stats().SceneLost == 1U && r.H.Stats().CameraFramed == framed &&
              r.H.Stats().SceneEnded == 0U);  // the probe's `ended` counts V8's ends only
        CHECK(r.H.Installed() == on);
        const sc::Vec3 game{100.0F, 5.0F, 20.0F};
        CHECK(Near(g.M.V(g.BasisCam + co::kLookAtPos), game, 0.0F) &&
              Near(g.M.V(g.MainCam + co::kLookAtPos), game, 0.0F));
        g.CreateCourse();
        g.Frames(3);
        CHECK(Clean(g) && r.H.Stats().SceneLost == 1U);
        CHECK((r.H.Player2() != 0U) == on && r.H.Installed() == on);
    }
}

// Co-op off after the view had widened for P2: the view eases back, then
// is handed back to the game bit for bit for the rest of the course, while
// P2 in its bubble keeps its own scope.
void TestCoopOffCamera(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    g.M.SV(g.Trans(p2), g.Pos(g.P1) + sc::Vec3{30.0F, 0.0F, 0.0F});
    g.Frames(60);
    const sc::Vec3 widened = g.M.V(g.BasisCam + co::kLookAtPos);
    CHECK(!Near(widened, g.Pos(g.P1) + sc::Vec3{0.0F, 5.0F, 20.0F}, 0.5F));
    r.H.SetEnabled(false);
    g.Frame();
    CHECK(g.Dead(p2) && r.H.Installed());
    CHECK(!Near(g.M.V(g.BasisCam + co::kLookAtPos), g.Pos(g.P1) + sc::Vec3{0.0F, 5.0F, 20.0F}, 0.5F));  // no snap
    int settled = -1;
    for (int i = 0; i < 1200 && settled < 0; ++i) {
        g.Frame();
        if (r.H.Stats().CameraSettled == 1U) {
            settled = i;
        }
    }
    CHECK(settled > 0);
    const uint64_t framed = r.H.Stats().CameraFramed;
    bool exact = true;
    for (int i = 0; i < 300; ++i) {
        g.Frame();
        const sc::Vec3 game = g.Pos(g.P1) + sc::Vec3{0.0F, 5.0F, 20.0F};
        exact = exact && Near(g.M.V(g.BasisCam + co::kLookAtPos), game, 0.0F) &&
                Near(g.M.V(g.MainCam + co::kLookAtPos), game, 0.0F) &&
                Near(g.M.V(g.BasisCam + co::kLookAtAt), g.Pos(g.P1), 0.0F);
    }
    CHECK(exact && r.H.Stats().CameraFramed == framed && r.H.Stats().CameraSettled == 1U);
    CHECK(g.Dead(p2) && r.H.Installed() && r.H.Player2() == p2);
    // On again: P2's own button brings it out after the delay, at no cost,
    // and the view frames both once more.
    r.H.SetEnabled(true);
    const int lives = g.Lives();
    g.Frames(40);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frame();
    r.H.SetPort1({});
    g.Frames(2);
    CHECK(!g.Dead(p2) && g.Lives() == lives && r.H.State() == co::P2State::Active);
    g.M.SV(g.Trans(p2), g.Pos(g.P1) + sc::Vec3{30.0F, 0.0F, 0.0F});
    g.Frames(60);
    CHECK(r.H.Stats().CameraFramed > framed &&
          !Near(g.M.V(g.BasisCam + co::kLookAtPos), g.Pos(g.P1) + sc::Vec3{0.0F, 5.0F, 20.0F}, 0.5F));
    g.EndScene();
    g.CreateWorldMap();
    g.Frame();
    CHECK(r.H.Player2() == 0U && Clean(g));
}

// A scope frame still open when a state is loaded (a call the load cut
// short) is dropped: nothing of the old session is written into the
// loaded RAM.
void TestLoadWithScopeOpen(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frames(3);
    const Guest::Snapshot snap = g.Take();
    const uint32_t player = g.M.W(g.App + co::kAppPlayerActor);
    g.EndScene();
    g.CreateCourse();
    g.Frame();
    uint32_t regs[16]{};
    regs[0] = r.H.Player2();
    regs[14] = 0x00100400U;
    uint32_t next = 0U;
    CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kV4), regs, g.M, &next) && r.H.Scope().Depth() == 1U);
    CHECK(g.M.W(g.App + co::kAppPlayerActor) == r.H.Player2());  // P2's world, never closed
    g.Restore(snap);
    r.H.NoteStateRestored(g.M, nullptr);
    CHECK(r.H.Scope().Depth() == 0U && r.H.Scope().Orphans() == 0U);
    g.Frames(2);
    CHECK(g.M.W(g.App + co::kAppPlayerActor) == player && r.H.Stats().Relearnt == 1U && Clean(g));
}

void TestManualBubbleAndTouchPop(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    CHECK(p2 != 0U && r.H.State() == co::P2State::Active);
    // Manual L+R bubble-up.
    r.H.SetPort1({co::kGameBubbleChordMask, 0.0F, 0.0F, true, true, true});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Hidden && r.H.CurrentBubbleReason() == co::BubbleReason::Manual);
    CHECK(r.H.Stats().ManualBubbles == 1U && g.Dead(p2));
    // Release L+R; let bubble glide overhead for 40 frames while P1 stands on the ground.
    r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
    g.Frames(40);
    r.H.Update(g.M);
    CHECK(r.H.State() == co::P2State::Hidden && r.H.Stats().TouchPops == 0U);
    const auto snap = r.H.HudSnapshot();
    CHECK(snap.InCourse && snap.CamValid && snap.BubblePosValid);
    CHECK(snap.BubblePos.y > snap.P1Pos.y + 180.0F);
    // Jumping straight up at P1's standing spot (142 units away horizontally > 104 touch radius)
    // does NOT accidentally pop the bubble; jumping toward the bubble DOES touch-pop!
    const sc::Vec3 p1Base = g.Pos(g.P1);
    g.M.SV(g.Trans(g.P1), {p1Base.x, p1Base.y + 95.0F, p1Base.z});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Hidden && r.H.Stats().TouchPops == 0U);
    const sc::Vec3 bub = r.H.BubblePos();
    g.M.SV(g.Trans(g.P1), {bub.x, bub.y - 55.0F, bub.z});
    g.Frame();
    r.H.Update(g.M);
    CHECK(r.H.State() == co::P2State::Active && !g.Dead(p2));
    CHECK(r.H.Stats().TouchPops == 1U && r.H.Stats().Revived == 1U);
    CHECK(r.H.HudSnapshot().PopBurstSeq == 1U && Clean(g));
}

// Akokoo rc.9 item 5: the touch pop takes the partner's torso point (feet +
// ActorTorsoOffset) within 104 units horizontally and 60 units vertically of
// the bubble's centre, not one torso point within 54 units in 3D, and not the
// whole feet-to-head segment (which popped Death/Rescue bubbles on any hop).
void TestBubbleTouchesTorsoGeometry(const co::CoopBuild& /*b*/) {
    const sc::Vec3 bubble{0.0F, 190.0F, 0.0F}; // Death/Rescue: centred 190 above the feet
    // Visible touches the old 54-unit test missed.
    CHECK(co::BubbleTouchesTorso(bubble, {90.0F, 135.0F, 0.0F}, 84.0F, 104.0F, 60.0F));   // side touch
    CHECK(co::BubbleTouchesTorso(bubble, {60.0F, 120.0F, 60.0F}, 56.0F, 104.0F, 60.0F));  // small partner, diagonal
    CHECK(co::BubbleTouchesTorso(bubble, {0.0F, 150.0F, 0.0F}, 84.0F, 104.0F, 60.0F));    // falling onto it
    CHECK(co::BubbleTouchesTorso(bubble, {0.0F, 110.0F, 0.0F}, 84.0F, 104.0F, 60.0F));    // real jump into it
    // Standing or hopping under a Death/Rescue bubble never pops it (the segment test did).
    CHECK(!co::BubbleTouchesTorso(bubble, {0.0F, 0.0F, 0.0F}, 84.0F, 104.0F, 60.0F));     // standing, big
    CHECK(!co::BubbleTouchesTorso(bubble, {0.0F, 0.0F, 0.0F}, 56.0F, 104.0F, 60.0F));     // standing, small
    CHECK(!co::BubbleTouchesTorso(bubble, {0.0F, 30.0F, 0.0F}, 84.0F, 104.0F, 60.0F));    // small hop, big
    CHECK(!co::BubbleTouchesTorso(bubble, {0.0F, 50.0F, 0.0F}, 56.0F, 104.0F, 60.0F));    // small hop, small
    CHECK(!co::BubbleTouchesTorso({0.0F, 180.0F, 0.0F}, {0.0F, 30.0F, 0.0F}, 84.0F, 104.0F, 60.0F)); // bob low
    // Still no pop from far away, from above, or with no reach.
    CHECK(!co::BubbleTouchesTorso(bubble, {142.0F, 95.0F, 0.0F}, 84.0F, 104.0F, 60.0F));  // straight jump 142 away
    CHECK(!co::BubbleTouchesTorso(bubble, {0.0F, 300.0F, 0.0F}, 84.0F, 104.0F, 60.0F));   // torso 194 above centre
    CHECK(!co::BubbleTouchesTorso(bubble, {0.0F, 106.0F, 0.0F}, 84.0F, 0.0F, 60.0F));
    CHECK(!co::BubbleTouchesTorso(bubble, {0.0F, 106.0F, 0.0F}, 84.0F, 104.0F, -1.0F));
    // Negative torso offsets collapse to the feet point.
    CHECK(co::BubbleTouchesTorso(bubble, {0.0F, 150.0F, 0.0F}, -5.0F, 104.0F, 60.0F));
    CHECK(!co::BubbleTouchesTorso(bubble, {0.0F, 50.0F, 0.0F}, -5.0F, 104.0F, 60.0F));
}

// Fable review of rc.9 item 5, in the engine: under a Death bubble (centred
// 190 above the partner's feet) a small hop that counts as a jump does NOT pop
// it; a real jump that brings the torso to the bubble's centre DOES.
void TestDeathBubbleSmallHopVersusRealJump(const co::CoopBuild& b) {
    co::HookConfig cfg = ModelConfig();
    cfg.BubbleJumpMinRise = 1.0F; // any rise counts as a jump: only the touch geometry decides
    Rig r(b, cfg);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    CHECK(p2 != 0U && r.H.State() == co::P2State::Active);
    const uint32_t holder = g.M.W(p2 + co::kPlayerStateHolder);
    const uint32_t noDamage = g.M.W(holder + co::kStateHolderNoDamage);
    const uint32_t figDir = g.Alloc(8U);
    const uint32_t recvSensor = g.Alloc(16U);
    g.M.S(holder + co::kStateHolderFigureDirector, figDir);
    g.M.S(recvSensor + 4U, 1U);
    g.M.S(figDir, co::kFigureMini);
    g.M.S(noDamage + co::kNoDamageTimerOffset, 0U);
    r.H.SetPlayer2TakesDamage(true);
    {
        uint32_t regs[16]{};
        regs[0] = p2;
        regs[1] = co::kMsgEnemyAttack;
        regs[3] = recvSensor;
        regs[14] = 0x00100500U;
        uint32_t next = 0U;
        CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kV5Receive), regs, g.M, &next));
        CHECK(next == 0x00100500U && regs[0] == 0U);
    }
    g.Frame();
    CHECK(r.H.State() == co::P2State::Hidden && r.H.CurrentBubbleReason() == co::BubbleReason::Death);
    g.Frames(40);
    r.H.Update(g.M);
    CHECK(r.H.State() == co::P2State::Hidden && r.H.Stats().TouchPops == 0U);
    const sc::Vec3 base = g.Pos(g.P1);
    const sc::Vec3 bub = r.H.BubblePos();
    CHECK(Near(bub.x, base.x, 1.0F) && Near(bub.z, base.z, 1.0F));
    CHECK(bub.y > base.y + 180.0F && bub.y < base.y + 200.0F);
    // Small hop (30 units): the old feet-to-head segment reached 198 here and popped it.
    g.M.SV(g.Trans(g.P1), {base.x, base.y + 30.0F, base.z});
    g.Frame();
    r.H.Update(g.M);
    CHECK(r.H.State() == co::P2State::Hidden && r.H.Stats().TouchPops == 0U);
    g.M.SV(g.Trans(g.P1), base);
    g.Frames(2);
    r.H.Update(g.M);
    CHECK(r.H.State() == co::P2State::Hidden && r.H.Stats().TouchPops == 0U);
    // Real jump: the feet rise until the torso is at the bubble's centre.
    const sc::Vec3 bub2 = r.H.BubblePos();
    g.M.SV(g.Trans(g.P1), {base.x, bub2.y - 70.0F, base.z});
    g.Frame();
    r.H.Update(g.M);
    CHECK(r.H.State() == co::P2State::Active && !g.Dead(p2));
    CHECK(r.H.Stats().TouchPops == 1U && r.H.Stats().Revived == 1U);
}

// Akokoo rc.9 item 5, in the engine: a jump that passes 90 units beside the
// bubble's centre (visibly through its side) pops it; before, it needed to be
// within 54 units of the torso point.
void TestTouchPopGenerousSideHit(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    CHECK(p2 != 0U && r.H.State() == co::P2State::Active);
    r.H.SetPort1({co::kGameBubbleChordMask, 0.0F, 0.0F, true, true, true});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Hidden);
    r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
    g.Frames(40);
    r.H.Update(g.M);
    CHECK(r.H.State() == co::P2State::Hidden && r.H.Stats().TouchPops == 0U);
    const sc::Vec3 bub = r.H.BubblePos();
    g.M.SV(g.Trans(g.P1), {bub.x + 90.0F, bub.y - 55.0F, bub.z});
    g.Frame();
    r.H.Update(g.M);
    CHECK(r.H.State() == co::P2State::Active && !g.Dead(p2));
    CHECK(r.H.Stats().TouchPops == 1U && r.H.Stats().Revived == 1U && Clean(g));
}

// Akokoo rc.9 item 5b: Luigi's model sits higher in the bubble than Mario's
// (calibrated 24u big / 15u Mini from live Ryujinx bubble capture); Mario
// keeps the torso offset; the feet never rise above the centre.
void TestBubbleSeatOffsetPerCharacter(const co::CoopBuild&) {
    const co::HookConfig cfg{};
    CHECK(co::BubbleSeatOffset(84.0F, false, false, cfg.LuigiBubbleSeatLift, cfg.LuigiMiniBubbleSeatLift) == 84.0F);
    CHECK(co::BubbleSeatOffset(56.0F, false, true, cfg.LuigiBubbleSeatLift, cfg.LuigiMiniBubbleSeatLift) == 56.0F);
    CHECK(co::BubbleSeatOffset(84.0F, true, false, cfg.LuigiBubbleSeatLift, cfg.LuigiMiniBubbleSeatLift) == 74.0F);
    CHECK(co::BubbleSeatOffset(56.0F, true, true, cfg.LuigiBubbleSeatLift, cfg.LuigiMiniBubbleSeatLift) == 50.0F);
    CHECK(co::BubbleSeatOffset(84.0F, true, false, 500.0F, 0.0F) == 0.0F);
    CHECK(co::BubbleSeatOffset(84.0F, true, false, -500.0F, 0.0F) == 168.0F);
    CHECK(co::BubbleSeatOffset(84.0F, true, false, 0.0F, 0.0F) == 84.0F);
}

// Akokoo rc.9 item 6: P2's startSe enters the P2 scope only when it is not
// already inside it, P2 is active, and the switch is on.
void TestScopeP2PlayerSeGate(const co::CoopBuild&) {
    constexpr uint32_t p2 = 0x20001000U;
    CHECK(co::HookConfig{}.ScopeP2PlayerSe);
    CHECK(co::ShouldScopeP2PlayerSe(true, true, 0U, 0U, p2));
    CHECK(co::ShouldScopeP2PlayerSe(true, true, 1U, 0x20002000U, p2)); // inside P1's scope
    CHECK(!co::ShouldScopeP2PlayerSe(true, true, 1U, p2, p2));         // P2's own update
    CHECK(!co::ShouldScopeP2PlayerSe(false, true, 0U, 0U, p2));
    CHECK(!co::ShouldScopeP2PlayerSe(true, false, 0U, 0U, p2));
    CHECK(!co::ShouldScopeP2PlayerSe(true, true, 0U, 0U, 0U));
}

void TestFatalEnemyHitInterceptAndRevive(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    CHECK(p2 != 0U && r.H.State() == co::P2State::Active);

    // Wire synthetic PlayerFigureDirector (+0x40 on state holder) and valid receiver sensor.
    const uint32_t holder = g.M.W(p2 + co::kPlayerStateHolder);
    const uint32_t noDamage = g.M.W(holder + co::kStateHolderNoDamage);
    const uint32_t figDir = g.Alloc(8U);
    const uint32_t recvSensor = g.Alloc(16U);
    g.M.S(holder + co::kStateHolderFigureDirector, figDir);
    g.M.S(recvSensor + 4U, 1U); // valid sensor host pointer

    auto sendEnemyHit = [&]() {
        uint32_t regs[16]{};
        regs[0] = p2;
        regs[1] = co::kMsgEnemyAttack;
        regs[2] = 0U;
        regs[3] = recvSensor;
        regs[14] = 0x00100500U;
        uint32_t next = 0U;
        CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kV5Receive), regs, g.M, &next));
        return std::pair<uint32_t, uint32_t>{next, regs[0]};
    };

    // 1. Big P2 (Figure=0): hit passes straight through to PlayerReceiveMsg (normal shrink).
    g.M.S(figDir, 0U);
    {
        const auto [next, ret] = sendEnemyHit();
        (void)ret;
        CHECK(next == b.PlayerReceiveMsg.Original);
        CHECK(r.H.Scope().Depth() == 1U);
        // Unwind scope cleanly.
        uint32_t postRegs[16]{};
        uint32_t postNext = 0U;
        CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kScopePost), postRegs, g.M, &postNext));
        CHECK(postNext == 0x00100500U && r.H.Stats().DeadSeen == 0U);
    }

    // 2. Small P2 with active invulnerability timer: passes through without death-bubbling.
    g.M.S(figDir, co::kFigureMini);
    g.M.S(noDamage + co::kNoDamageTimerOffset, 30U);
    {
        const auto [next, ret] = sendEnemyHit();
        (void)ret;
        CHECK(next == b.PlayerReceiveMsg.Original);
        uint32_t postRegs[16]{};
        uint32_t postNext = 0U;
        CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kScopePost), postRegs, g.M, &postNext));
        CHECK(r.H.Stats().DeadSeen == 0U);
    }

    // 3. Assist No-Damage mode: absorbs hit with zero death/bubble!
    g.M.S(noDamage + co::kNoDamageTimerOffset, 0U);
    r.H.SetPlayer2TakesDamage(false);
    {
        const auto [next, ret] = sendEnemyHit();
        CHECK(next == 0x00100500U && ret == 0U && r.H.Stats().DeadSeen == 0U);
    }
    g.Frame();
    CHECK(r.H.State() == co::P2State::Active && !g.Dead(p2));

    // 4. Normal damage mode + Small P2 + vulnerable: intercepts fatal hit into Death Bubble,
    //    charges one shared life on pop-out, and revives P2 cleanly (zero SitsOut)!
    r.H.SetPlayer2TakesDamage(true);
    {
        const auto [next, ret] = sendEnemyHit();
        CHECK(next == 0x00100500U && ret == 0U && r.H.Stats().DeadSeen == 1U);
    }
    g.Frame();
    CHECK(r.H.State() == co::P2State::Hidden && r.H.CurrentBubbleReason() == co::BubbleReason::Death);
    CHECK(g.Dead(p2));
    // Wait out revive delay and pop back in with A.
    const int livesBefore = g.Lives();
    g.Frames(35);
    r.H.SetPort1({1U, 0.0F, 0.0F, true, true, true});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Active && !g.Dead(p2) && r.H.Stats().Revived == 1U);
    r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Active && !g.Dead(p2));
    CHECK(r.H.Stats().LivesCharged == 1U && r.H.Stats().SatOut == 0U);
    CHECK(g.Lives() == livesBefore - 1 && g.LivesHudRefreshes == 1U && Clean(g));
}

void TestReviveGraceBlinkVisibilityAndHudRefresh(const co::CoopBuild& b) {
    co::HookConfig cfg = ModelConfig();
    cfg.ReviveGraceSteps = 4U;
    cfg.ReviveInvulnSteps = 30U;
    Rig r(b, cfg);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    CHECK(p2 != 0U && r.H.State() == co::P2State::Active);

    // Wire a synthetic PlayerModelHolder with showModel/hideModel virtual slots.
    const uint32_t mhVt = g.Alloc(0x20U);
    const uint32_t mh = g.Alloc(0x40U);
    const uint32_t fnShow = 0x00100900U;
    const uint32_t fnHide = 0x00100904U;
    g.M.S(mhVt + co::kModelHolderShowSlot, fnShow);
    g.M.S(mhVt + co::kModelHolderHideSlot, fnHide);
    g.M.S(mh, mhVt);
    g.M.S(p2 + co::kPlayerModelHolder, mh);
    uint32_t showCalls = 0U;
    uint32_t hideCalls = 0U;
    g.Def(fnShow, [&]() {
        ++showCalls;
        const uint32_t addr = mh + (co::kModelHolderHiddenFlag & ~3U);
        const uint32_t shift = 8U * (co::kModelHolderHiddenFlag & 3U);
        g.M.S(addr, g.M.W(addr) & ~(0xFFU << shift));
        return 0U;
    });
    g.Def(fnHide, [&]() {
        ++hideCalls;
        const uint32_t addr = mh + (co::kModelHolderHiddenFlag & ~3U);
        const uint32_t shift = 8U * (co::kModelHolderHiddenFlag & 3U);
        g.M.S(addr, (g.M.W(addr) & ~(0xFFU << shift)) | (1U << shift));
        return 0U;
    });

    // Simulate blink-off state ([nd+8]=40, [mh+49]=1) right as P2 enters a manual bubble.
    const uint32_t holder = g.M.W(p2 + co::kPlayerStateHolder);
    const uint32_t nd = g.M.W(holder + co::kStateHolderNoDamage);
    g.M.S(nd + co::kNoDamageTimerOffset, 40U);
    const uint32_t hiddenWordAddr = mh + (co::kModelHolderHiddenFlag & ~3U);
    const uint32_t hiddenShift = 8U * (co::kModelHolderHiddenFlag & 3U);
    g.M.S(hiddenWordAddr, (g.M.W(hiddenWordAddr) & ~(0xFFU << hiddenShift)) | (1U << hiddenShift));

    r.H.SetPort1({co::kGameBubbleChordMask, 0.0F, 0.0F, true, true, true});
    g.Frame();
    // Entering a live bubble clears invuln blink and forces showModel() so 3D Luigi stays visible.
    CHECK(r.H.State() == co::P2State::Hidden && r.H.CurrentBubbleReason() == co::BubbleReason::Manual);
    CHECK(g.M.W(nd + co::kNoDamageTimerOffset) == 0U);
    CHECK(showCalls == 1U && hideCalls == 0U);
    CHECK(((g.M.W(hiddenWordAddr) >> hiddenShift) & 0xFFU) == 0U);
    CHECK(r.H.HudSnapshot().BubbleHas3DModel);

    // Pop out from Manual bubble: NO 2s invulnerability blink granted, while revive grace
    // still skips DeathAreaTest for 4 steps.
    r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
    g.Frames(35);
    r.H.SetPort1({1U, 0.0F, 0.0F, true, true, true});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Active && r.H.Stats().Revived == 1U);
    CHECK(g.M.W(nd + co::kNoDamageTimerOffset) == 0U);  // no blink on manual bubble pop!
    r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
    // Place only P2 inside DeathArea while P1 stays safe above DeathY: P2 skips
    // DeathAreaTest for 4 grace steps (only P1's safe position is queried).
    g.M.SV(g.Trans(p2), {g.Pos(p2).x, g.DeathY - 5.0F, g.Pos(p2).z});
    for (int i = 0; i < 4; ++i) {
        const uint64_t areaBefore = g.AreaCalls;
        g.Frame();
        CHECK(r.H.State() == co::P2State::Active && r.H.Stats().DeathAreaAhead == 0U &&
              g.AreaCalls == areaBefore + 1U);
    }
    // On step 5 (grace expired), actual pos inside DeathArea triggers pit death.
    const uint64_t areaBeforePit = g.AreaCalls;
    g.Frame();
    CHECK(g.AreaCalls == areaBeforePit + 1U && r.H.Stats().DeathAreaAhead == 1U);
    CHECK(r.H.State() == co::P2State::Hidden && Clean(g));
}

// Long on-screen bubble distances glide smoothly without single-frame teleports,
// while extreme sub-area warp distances (> BubbleSnapDistance) pull nearer.
void TestSmoothBubbleGlideAndSubAreaSnap(const co::CoopBuild& b) {
    co::HookConfig cfg{};
    cfg.BubbleGlideFactor = 0.095F;
    cfg.BubbleMaxGlideSpeed = 62.0F;
    cfg.BubbleSnapDistance = 2600.0F;
    Rig r(b, cfg);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    const sc::Vec3 p1Pos = g.Pos(g.P1);
    // Place P2 900 units away (on-screen distance, far above old 650 snap threshold).
    g.M.SV(g.Trans(p2), p1Pos + sc::Vec3{900.0F, 0.0F, 0.0F});
    r.H.SetPort1({co::kGameBubbleChordMask, 0.0F, 0.0F, true, true, true});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Hidden && r.H.CurrentBubbleReason() == co::BubbleReason::Manual);
    r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
    sc::Vec3 prevBub = r.H.BubblePos();
    float maxStep = 0.0F;
    for (int i = 0; i < 40; ++i) {
        g.Frame();
        const sc::Vec3 curBub = r.H.BubblePos();
        maxStep = std::max(maxStep, sc::Length(curBub - prevBub));
        prevBub = curBub;
    }
    // Every glide step stays capped at BubbleMaxGlideSpeed (+tiny float slack), never teleporting.
    CHECK(maxStep <= 62.5F && maxStep >= 50.0F);
    CHECK(sc::Length(r.H.BubblePos() - p1Pos) < 400.0F);

    // Now simulate P1 warping to a distant sub-area 5000 units away: snap pulls bubble nearer.
    const sc::Vec3 farP1 = p1Pos + sc::Vec3{5000.0F, 0.0F, 0.0F};
    g.M.SV(g.Trans(g.P1), farP1);
    g.Frame();
    const float postSnapDist = sc::Length(r.H.BubblePos() - farP1);
    CHECK(postSnapDist < 1500.0F && postSnapDist > 800.0F && Clean(g));
}

// Verify P2 opposite-character ResourceCategory lifecycle (add on SceneHeap with
// SceneHeapResource fallback in V3, remove + surgically prune ONLY SceneHeap
// entries from FileLoader::mRequestList before StageSceneDelete in V8, and
// preserve cleanup across early SceneLost), P1-dead HUD hiding, and CoopProbe.
void TestResourceCategoryAndP1DeadHud(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    // Wire App + 0x18 -> SystemKit (+0x00 HeapHolder -> +0x0C SceneHeapResource,
    // +0x10 SceneHeap; +0x04 FileLoader -> +0x04 RequestList).
    const uint32_t sysKit = g.Alloc(0x10U);
    const uint32_t hh = g.Alloc(0x20U);
    const uint32_t fileLoader = g.Alloc(0x10U);
    const uint32_t reqList = g.Alloc(0x10U);
    const uint32_t reqEntries = g.Alloc(4U * co::kFileReqEntrySize);
    const uint32_t sceneResHeap = 0x1A2B3C40U;
    g.M.S(g.App + co::kAppHeapHolder, sysKit);
    g.M.S(sysKit, hh);
    g.M.S(sysKit + co::kSystemKitFileLoader, fileLoader);
    g.M.S(fileLoader + co::kFileLoaderRequestList, reqList);
    g.M.S(reqList + co::kFileReqListCapacity, 4U);
    g.M.S(reqList + co::kFileReqListEntries, reqEntries);
    g.M.S(reqList + co::kFileReqListCount, 0U);
    g.M.S(hh + co::kHeapHolderSceneResource, sceneResHeap);

    auto seedReqEntry = [&](uint32_t idx, uint32_t heap, uint32_t archive, uint32_t state) {
        const uint32_t e = reqEntries + idx * co::kFileReqEntrySize;
        const uint32_t nameBuf = e + 0x10U;
        g.M.S(e + co::kFileReqEntryNameBuf, nameBuf);
        g.M.S(nameBuf, 0x69754C4FU);  // "OLui" non-empty name bytes
        g.M.S(e + co::kFileReqEntryState, state);
        g.M.S(e + co::kFileReqEntryHeapA, heap);
        g.M.S(e + co::kFileReqEntryHeapB, heap);
        g.M.S(e + co::kFileReqEntryArchive, archive);
    };

    uint32_t addCalls = 0U, removeCalls = 0U;
    uint32_t lastAddStr = 0U, lastAddMax = 0U, lastAddHeap = 0U, lastRemoveStr = 0U;
    g.Def(b.AddResourceCategoryPc, [&] {
        ++addCalls;
        CHECK(g.M.W(g.Cpu[0]) == b.SafeStringVtable);
        lastAddStr = g.M.W(g.Cpu[0] + 4U);
        lastAddMax = g.Cpu[1];
        lastAddHeap = g.Cpu[2];
        return 0U;
    });
    g.Def(b.RemoveResourceCategoryPc, [&] {
        ++removeCalls;
        CHECK(g.M.W(g.Cpu[0]) == b.SafeStringVtable);
        lastRemoveStr = g.M.W(g.Cpu[0] + 4U);
        return 0U;
    });

    // Case 1: P1 = Mario (save flag 0), P2 = Luigi -> adds Luigi category in V3, removes in V8.
    // CourseIntroHudDelaySteps holds co-op HUD during the yellow intro curtain slide.
    g.CreateCourse();
    CHECK(addCalls == 1U && lastAddStr == b.LuigiCategoryStr && lastAddMax == 24U &&
          lastAddHeap == sceneResHeap && removeCalls == 0U);
    g.Frame();
    CHECK(!r.H.HudSnapshot().HudInPlay);
    g.Frames(30);
    CHECK(r.H.HudSnapshot().HudInPlay);

    // FormatLiveLine produces a non-empty COOP_PROBE line with expected fields.
    co::CoopProbe probe;
    const auto sample = probe.Sample(g.M, r.H);
    char line[512]{};
    const int n = probe.FormatLiveLine(sample, line, sizeof(line), 60U);
    CHECK(n > 20 && std::string_view(line).find("COOP_PROBE ") == 0U);

    // P1 death / Miss hides co-op HUD AND hides a bubbled P2's 3D model so no
    // frozen character hangs mid-air over TOO BAD! or Goal cutscenes.
    r.H.SetPort1({0x6000U, 0.0F, 0.0F});  // L+R manual bubble
    g.Frame();
    r.H.SetPort1({0U, 0.0F, 0.0F});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Hidden && r.H.HudSnapshot().BubbleHas3DModel);

    const uint32_t p1DeadWord = g.M.W(g.P1 + (co::kActorDeadFlag & ~3U));
    g.M.S(g.P1 + (co::kActorDeadFlag & ~3U),
          p1DeadWord | (1U << (8U * (co::kActorDeadFlag & 3U))));
    g.Frame();
    CHECK(!r.H.HudSnapshot().HudInPlay && !r.H.HudSnapshot().BubbleHas3DModel);
    g.M.S(g.P1 + (co::kActorDeadFlag & ~3U), p1DeadWord);
    g.Frame();
    CHECK(r.H.HudSnapshot().HudInPlay && r.H.HudSnapshot().BubbleHas3DModel);

    g.EndScene();
    CHECK(removeCalls == 1U && lastRemoveStr == b.LuigiCategoryStr && Clean(g));

    // Case 2: P1 = Mario, P2 = Mario (Player2Luigi = false) -> skips add/remove entirely.
    r.H.SetPlayer2Luigi(false);
    g.CreateCourse();
    CHECK(addCalls == 1U && removeCalls == 1U);
    g.EndScene();
    CHECK(removeCalls == 1U && Clean(g));

    // Case 3: P1 = Luigi (save flag 1), P2 = Mario -> adds Mario category in V3, removes in V8,
    // and preserves P1Luigi + P2CategoryAdded across save/restore.
    g.M.S(g.Save + co::kSaveLuigiFlag, 0x11223301U);
    g.CreateCourse();
    g.Frame();
    CHECK(addCalls == 2U && lastAddStr == b.MarioCategoryStr && lastAddHeap == sceneResHeap);
    CHECK(r.H.HudSnapshot().P1Luigi && !r.H.HudSnapshot().P2Luigi);
    const co::PersistBlock saved = r.H.SaveState();
    r.H.NoteStateRestored(g.M, &saved);
    CHECK(r.H.HudSnapshot().P1Luigi && !r.H.HudSnapshot().P2Luigi);
    g.EndScene();
    CHECK(removeCalls == 2U && lastRemoveStr == b.MarioCategoryStr && Clean(g));

    // Case 4: When SceneHeap (+0x10) is present alongside SceneHeapResource (+0x0C),
    // P2 registers its category on SceneHeap. On StageSceneDelete (death/respawn),
    // FileLoader entries targeting SceneHeap are pruned and tail-trimmed while
    // SceneHeapResource stage archives remain untouched (preventing both UAF and OOM).
    const uint32_t sceneObjHeap = 0x1B3C4D50U;
    g.M.S(hh + co::kHeapHolderScene, sceneObjHeap);
    g.M.S(g.Save + co::kSaveLuigiFlag, 0x11223300U);
    r.H.SetPlayer2Luigi(true);
    g.CreateCourse();
    CHECK(addCalls == 3U && lastAddStr == b.LuigiCategoryStr && lastAddHeap == sceneObjHeap);
    seedReqEntry(0U, sceneResHeap, 0x16401000U, co::kFileReqStateLoaded);
    seedReqEntry(1U, sceneObjHeap, 0x16E7D880U, co::kFileReqStateLoaded);
    g.M.S(reqList + co::kFileReqListCount, 2U);
    g.EndScene();
    CHECK(removeCalls == 3U && lastRemoveStr == b.LuigiCategoryStr && Clean(g));
    CHECK(g.M.W(reqList + co::kFileReqListCount) == 1U);
    CHECK(g.M.W(reqEntries + co::kFileReqEntryArchive) == 0x16401000U);
    CHECK(g.M.W(reqEntries + co::kFileReqEntryState) == co::kFileReqStateLoaded);
    CHECK(g.M.W(reqEntries + co::kFileReqEntrySize + co::kFileReqEntryArchive) == 0U);
    CHECK(g.M.W(reqEntries + co::kFileReqEntrySize + co::kFileReqEntryState) == 0U);
    CHECK((g.M.W(reqEntries + co::kFileReqEntrySize + 0x10U) & 0xFFU) == 0U);

    // Case 5: Early SceneLost (vtable cleared before StageSceneDelete) must NOT drop
    // mP2CategoryAdded: the subsequent StageSceneDelete still removes the category and
    // prunes SceneHeap FileLoader entries before SceneHeap is freed.
    g.CreateCourse();
    CHECK(addCalls == 4U && lastAddHeap == sceneObjHeap);
    seedReqEntry(1U, sceneObjHeap, 0x16E7D880U, co::kFileReqStateLoaded);
    g.M.S(reqList + co::kFileReqListCount, 2U);
    const uint32_t lostScene = g.SceneObj;
    const uint32_t savedVt = g.M.W(lostScene);
    g.M.S(lostScene, 0U);
    g.Frame();  // triggers V6 SceneLost -> EndScene(false)
    CHECK(r.H.Stats().SceneLost == 1U && removeCalls == 3U);
    g.M.S(lostScene, savedVt);
    g.EndScene();  // StageSceneDelete still sees mP2CategoryAdded != 0
    CHECK(removeCalls == 4U && lastRemoveStr == b.LuigiCategoryStr && Clean(g));
    CHECK(g.M.W(reqList + co::kFileReqListCount) == 1U);
    CHECK(g.M.W(reqEntries + co::kFileReqEntryArchive) == 0x16401000U);
    CHECK(r.H.CourseCategoryAdded() == 0U);

    // Case 6: Corrupt PersistBlock carrying invalid category tag 3 is rejected so
    // an unremovable tag can never wedge Uninstall() or OnV8().
    g.CreateCourse();
    CHECK(r.H.CourseCategoryAdded() == 1U);
    co::PersistBlock badCat = r.H.SaveState();
    badCat.Luigi = static_cast<uint8_t>((badCat.Luigi & ~6U) | (3U << 1U));
    r.H.NoteStateRestored(g.M, &badCat);
    CHECK(r.H.CourseCategoryAdded() == 0U);
    g.EndScene();
    CHECK(Clean(g));
}

// Verify Super Mario 3D World player-to-player head-stomp bounce (native PlayerTrigger
// Trample bit 1 + SeSyBeatEnemySequentially + bottom SePvSquat & SquatLand anim + HD Rumble
// event + cooldown), side-by-side solid push-out, and ScopeP2 SaveFile::mIsLuigi swapping.
void TestPlayerBounceSolidBumpAndCharacterScope(const co::CoopBuild& b) {
    co::HookConfig cfg{};  // real SM3DL game scale
    cfg.ReviveGraceSteps = 0U;
    Rig r(b, cfg);
    Guest& g = r.G;

    // Track SaveFile::mIsLuigi observed inside P1 vs P2 movement (checks ScopeP2 swap).
    uint32_t seenP1LuigiByte = 0xFFU;
    uint32_t seenP2LuigiByte = 0xFFU;
    const uint32_t origMove = b.PlayerMovement.Original;
    g.Def(origMove, [&] {
        const uint32_t self = g.Cpu[0];
        const uint32_t flag = g.M.W(g.Save + co::kSaveLuigiFlag) & 0xFFU;
        if (self == g.P1) {
            seenP1LuigiByte = flag;
        } else if (self == r.H.Player2()) {
            seenP2LuigiByte = flag;
        }
        return 0U;
    });

    // Helper to read a null-terminated ASCII string from a guest sead::SafeString*.
    auto readSafeString = [&](uint32_t ssAddr) {
        CHECK(g.M.W(ssAddr) == b.SafeStringVtable);
        const uint32_t strPtr = g.M.W(ssAddr + 4U);
        std::string out;
        for (uint32_t i = 0U; i < 48U; ++i) {
            const uint32_t w = g.M.W(strPtr + (i & ~3U));
            const char ch = static_cast<char>((w >> (8U * (i & 3U))) & 0xFFU);
            if (ch == '\0') {
                break;
            }
            out.push_back(ch);
        }
        return out;
    };

    constexpr uint32_t kSeVt = 0x00100300U;
    constexpr uint32_t kAnimVt = 0x00100340U;
    constexpr uint32_t kFnStartSe = 0x00100020U;
    constexpr uint32_t kFnStartAnim = 0x00100024U;
    g.M.S(kSeVt + co::kSeKeeperStartSeSlot, kFnStartSe);
    g.M.S(kAnimVt + co::kAnimatorStartActionSlot, kFnStartAnim);

    std::vector<std::tuple<uint32_t, std::string, uint32_t, uint32_t>> seLog;
    std::vector<std::tuple<uint32_t, std::string, uint32_t>> animLog;
    g.Def(kFnStartSe, [&] {
        seLog.emplace_back(g.Cpu[0], readSafeString(g.Cpu[1]),
                           g.M.W(g.Save + co::kSaveLuigiFlag) & 0xFFU,
                           g.M.W(g.SeSub4 + co::kSeSub4VoiceFn));
        return 0U;
    });
    g.Def(kFnStartAnim, [&] {
        animLog.emplace_back(g.Cpu[0], readSafeString(g.Cpu[1]), g.M.W(g.Save + co::kSaveLuigiFlag) & 0xFFU);
        return 0U;
    });

    uint32_t bounceEvents = 0U;
    r.H.SetEventCallback(
        [](co::CoopEvent ev, void* ctx) noexcept {
            if (ev == co::CoopEvent::PlayerBounce) {
                ++(*static_cast<uint32_t*>(ctx));
            }
        },
        &bounceEvents);

    g.CreateCourse();
    const uint32_t p1 = g.P1;
    const uint32_t p2 = r.H.Player2();
    CHECK(p1 != 0U && p2 != 0U);

    // Wire PlayerProperty (+0x00), PlayerTrigger (+0x20), PlayerAnimator (+0x7C), PlayerSeKeeper (+0x80).
    auto wireActor = [&](uint32_t actor) {
        const uint32_t holder = g.M.W(actor + co::kPlayerStateHolder);
        const uint32_t prop = g.SceneAlloc(0x40U);
        const uint32_t trig = g.SceneAlloc(8U);
        const uint32_t se = g.SceneAlloc(16U);
        const uint32_t anim = g.SceneAlloc(16U);
        g.M.S(holder + co::kStateHolderProp, prop);
        g.M.S(holder + co::kStateHolderTrigger, trig);
        g.M.S(se, kSeVt);
        g.M.S(anim, kAnimVt);
        g.M.S(actor + co::kPlayerSeKeeper, se);
        g.M.S(actor + co::kPlayerAnimator, anim);
        return std::tuple{prop, trig, se, anim};
    };
    const auto [p1Prop, p1Trig, p1Se, p1Anim] = wireActor(p1);
    const auto [p2Prop, p2Trig, p2Se, p2Anim] = wireActor(p2);

    // Step 1: First frame applies SpawnOffsetX and verifies ScopeP2 Luigi flag swap + restore.
    g.M.SV(g.Trans(p1), sc::Vec3{0.0F, 0.0F, 0.0F});
    g.M.SV(g.Trans(p2), sc::Vec3{200.0F, 0.0F, 0.0F});
    g.Frame();
    CHECK(seenP1LuigiByte == 0U && seenP2LuigiByte == 1U);
    CHECK(g.M.W(g.Save + co::kSaveLuigiFlag) == 0x11223300U);

    // Step 2: Side-by-side overlap smoothly separates P1 & P2 and damps closing velocity.
    g.M.SV(g.Trans(p1), sc::Vec3{100.0F, 0.0F, 0.0F});
    g.M.SV(p1Prop, sc::Vec3{100.0F, 0.0F, 0.0F});
    g.M.SV(p1Prop + co::kPropVelocity, sc::Vec3{8.0F, 2.5F, 0.0F});
    g.M.SV(g.Trans(p2), sc::Vec3{120.0F, 0.0F, 0.0F});
    g.M.SV(p2Prop, sc::Vec3{120.0F, 0.0F, 0.0F});
    g.M.SV(p2Prop + co::kPropVelocity, sc::Vec3{-8.0F, -1.5F, 0.0F});
    g.Frame();
    CHECK(g.Pos(p1).x < 100.0F && g.Pos(p2).x > 120.0F);
    CHECK(Near(g.M.V(p1Prop + co::kPropVelocity).y, 2.5F));
    CHECK(Near(g.M.V(p2Prop + co::kPropVelocity).y, -1.5F));
    CHECK(g.M.V(p1Prop + co::kPropVelocity).x < 8.0F && g.M.V(p2Prop + co::kPropVelocity).x > -8.0F);
    CHECK(r.H.Stats().PlayerBumps >= 1U && r.H.Stats().PlayerBounces == 0U);

    // Step 2b: Stationary partner (spd < 1.5) gets a gentle positional shove (<= 2.4u)
    // with ZERO velocity added so they can be pushed a bit cleanly without ice-skating/sliding!
    g.M.SV(g.Trans(p1), sc::Vec3{200.0F, 0.0F, 0.0F});
    g.M.SV(p1Prop, sc::Vec3{200.0F, 0.0F, 0.0F});
    g.M.SV(p1Prop + co::kPropVelocity, sc::Vec3{0.0F, 0.0F, 0.0F});  // P1 standing still
    g.M.SV(g.Trans(p2), sc::Vec3{230.0F, 0.0F, 0.0F});
    g.M.SV(p2Prop, sc::Vec3{230.0F, 0.0F, 0.0F});
    g.M.SV(p2Prop + co::kPropVelocity, sc::Vec3{-6.0F, 0.0F, 0.0F}); // P2 running into P1
    g.Frame();
    CHECK(g.Pos(p1).x < 200.0F && g.Pos(p1).x >= 197.5F);            // gently shoved positionally!
    CHECK(g.Pos(p2).x > 230.0F);                                     // moving P2 resisted!
    CHECK(Near(g.M.V(p1Prop + co::kPropVelocity).x, 0.0F, 0.001F));  // ZERO slide velocity!
    CHECK(g.M.V(p2Prop + co::kPropVelocity).x > -6.0F);
    // Symmetric: P2 standing still, P1 running into P2 -> gentle positional shove, zero slide!
    g.M.SV(g.Trans(p1), sc::Vec3{200.0F, 0.0F, 0.0F});
    g.M.SV(p1Prop, sc::Vec3{200.0F, 0.0F, 0.0F});
    g.M.SV(p1Prop + co::kPropVelocity, sc::Vec3{6.0F, 0.0F, 0.0F});
    g.M.SV(g.Trans(p2), sc::Vec3{230.0F, 0.0F, 0.0F});
    g.M.SV(p2Prop, sc::Vec3{230.0F, 0.0F, 0.0F});
    g.M.SV(p2Prop + co::kPropVelocity, sc::Vec3{0.0F, 0.0F, 0.0F});
    g.Frame();
    CHECK(g.Pos(p2).x > 230.0F && g.Pos(p2).x <= 232.5F);            // gently shoved positionally!
    CHECK(Near(g.M.V(p2Prop + co::kPropVelocity).x, 0.0F, 0.001F));  // ZERO slide velocity!
    CHECK(g.Pos(p1).x < 200.0F);                                     // moving P1 resisted!

    // Step 3: Both brothers falling together off a ledge (relVy == 0) must NOT falsely bounce.
    g.M.SV(g.Trans(p1), sc::Vec3{300.0F, 95.0F, 0.0F});
    g.M.SV(p1Prop + co::kPropVelocity, sc::Vec3{0.0F, -12.0F, 0.0F});
    g.M.SV(g.Trans(p2), sc::Vec3{300.0F, 0.0F, 0.0F});
    g.M.SV(p2Prop + co::kPropVelocity, sc::Vec3{0.0F, -12.0F, 0.0F});
    g.Frame();
    CHECK(r.H.Stats().PlayerBounces == 0U && g.M.W(p1Trig) == 0U);

    // Step 3b: Outside tightened XZ radius (52 > 46) or in old air-bounce gap (dy=96 > botH-2=90) must NOT bounce!
    g.M.SV(g.Trans(p1), sc::Vec3{400.0F, 80.0F, 0.0F});
    g.M.SV(p1Prop + co::kPropVelocity, sc::Vec3{0.0F, -14.0F, 0.0F});
    g.M.SV(g.Trans(p2), sc::Vec3{452.0F, 0.0F, 0.0F});
    g.M.SV(p2Prop + co::kPropVelocity, sc::Vec3{0.0F, 0.0F, 0.0F});
    g.Frame();
    CHECK(r.H.Stats().PlayerBounces == 0U && g.M.W(p1Trig) == 0U);
    g.M.SV(g.Trans(p1), sc::Vec3{400.0F, 96.0F, 0.0F});
    g.M.SV(p2Prop, sc::Vec3{410.0F, 0.0F, 0.0F});
    g.M.SV(g.Trans(p2), sc::Vec3{410.0F, 0.0F, 0.0F});
    g.Frame();
    CHECK(r.H.Stats().PlayerBounces == 0U && g.M.W(p1Trig) == 0U);

    // Step 4: P1 (Mario) head-stomps P2 (Luigi) while P2 stands grounded!
    // Uses true-cap-contact hitbox (botH=92, dy in [41.4, 90.0], dxz <= 46), NO air bounce,
    // and authentic SePvDamageS played under Luigi's voice!
    seLog.clear();
    animLog.clear();
    g.M.S(p1Trig, 0U);
    g.M.SV(g.Trans(p1), sc::Vec3{400.0F, 80.0F, 0.0F});
    g.M.SV(p1Prop, sc::Vec3{400.0F, 80.0F, 0.0F});
    g.M.SV(p1Prop + co::kPropVelocity, sc::Vec3{0.0F, -14.0F, 0.0F});
    g.M.SV(g.Trans(p2), sc::Vec3{410.0F, 0.0F, 0.0F});
    g.M.SV(p2Prop, sc::Vec3{410.0F, 0.0F, 0.0F});
    g.M.SV(p2Prop + co::kPropVelocity, sc::Vec3{0.0F, 0.0F, 0.0F});
    g.Frame();
    CHECK(r.H.Stats().PlayerBounces == 1U && bounceEvents == 1U);
    CHECK((g.M.W(p1Trig) & (1U << co::kTriggerTrampleBit)) != 0U);
    CHECK(animLog.size() == 1U && std::get<0>(animLog[0]) == p2Anim &&
          std::get<1>(animLog[0]) == "SquatLand" && std::get<2>(animLog[0]) == 1U);
    CHECK(g.M.W(g.Save + co::kSaveLuigiFlag) == 0x11223300U);
    CHECK(g.M.W(g.SeSub4 + co::kSeSub4VoiceFn) == b.MarioVoiceFn);
    // Delayed SePvDamageS fires 4 steps later so the jumper's TrampleJump voice cannot cut it off!
    g.M.S(p1Trig, 0U);
    g.M.SV(g.Trans(p1), sc::Vec3{400.0F, 220.0F, 0.0F});
    g.M.SV(p1Prop + co::kPropVelocity, sc::Vec3{0.0F, 0.0F, 0.0F});
    g.Frames(4);
    CHECK(seLog.size() == 1U && std::get<0>(seLog[0]) == p2Se &&
          std::get<1>(seLog[0]) == "SePvDamageS" && std::get<2>(seLog[0]) == 1U &&
          std::get<3>(seLog[0]) == b.MarioVoiceFn);
    CHECK(r.H.Stats().PlayerBounces == 1U && g.M.W(p1Trig) == 0U);

    // Step 6: After cooldown expires, P2 (Luigi) head-stomps P1 (Mario) cleanly!
    g.M.SV(g.Trans(p1), sc::Vec3{500.0F, 0.0F, 0.0F});
    g.M.SV(p1Prop + co::kPropVelocity, sc::Vec3{0.0F, 0.0F, 0.0F});
    g.M.SV(g.Trans(p2), sc::Vec3{700.0F, 0.0F, 0.0F});
    g.M.SV(p2Prop + co::kPropVelocity, sc::Vec3{0.0F, 0.0F, 0.0F});
    g.Frames(16);
    seLog.clear();
    animLog.clear();
    g.M.S(p2Trig, 0U);
    g.M.SV(g.Trans(p1), sc::Vec3{500.0F, 0.0F, 0.0F});
    g.M.SV(p1Prop, sc::Vec3{500.0F, 0.0F, 0.0F});
    g.M.SV(p1Prop + co::kPropVelocity, sc::Vec3{0.0F, 0.0F, 0.0F});
    g.M.SV(g.Trans(p2), sc::Vec3{505.0F, 82.0F, 0.0F});
    g.M.SV(p2Prop, sc::Vec3{505.0F, 82.0F, 0.0F});
    g.M.SV(p2Prop + co::kPropVelocity, sc::Vec3{0.0F, -10.0F, 0.0F});
    g.Frame();
    CHECK(r.H.Stats().PlayerBounces == 2U && bounceEvents == 2U);
    CHECK((g.M.W(p2Trig) & (1U << co::kTriggerTrampleBit)) != 0U);
    CHECK(animLog.size() == 1U && std::get<0>(animLog[0]) == p1Anim &&
          std::get<1>(animLog[0]) == "SquatLand" && std::get<2>(animLog[0]) == 0U);
    g.M.SV(g.Trans(p2), sc::Vec3{505.0F, 220.0F, 0.0F});
    g.M.SV(p2Prop + co::kPropVelocity, sc::Vec3{0.0F, 0.0F, 0.0F});
    g.Frames(4);
    CHECK(seLog.size() == 1U && std::get<0>(seLog[0]) == p1Se &&
          std::get<1>(seLog[0]) == "SePvDamageS" && std::get<2>(seLog[0]) == 0U &&
          std::get<3>(seLog[0]) == b.MarioVoiceFn);
    CHECK(g.M.W(g.Save + co::kSaveLuigiFlag) == 0x11223300U && Clean(g));

    // Step 7: Manual bubble (L+R) plays SM3DL's bubbly tuck-in SFX; popping out (A)
    // plays SM3DL's bubbly pop-out SFX + P2's vocal line (routed by deferred OnVoiceApply;
    // obsolete synchronous SeSub4 patching is removed from BeginBounceCharFlag).
    seLog.clear();
    r.H.SetPort1({co::kGameBubbleChordMask, 0.0F, 0.0F});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Hidden && r.H.Stats().ManualBubbles == 1U);
    CHECK(seLog.size() == 1U && std::get<0>(seLog[0]) == p2Se &&
          std::get<1>(seLog[0]) == "SeSyItemGoIntoStock" && std::get<2>(seLog[0]) == 1U &&
          std::get<3>(seLog[0]) == b.MarioVoiceFn);
    CHECK(g.M.W(g.Save + co::kSaveLuigiFlag) == 0x11223300U);

    seLog.clear();
    r.H.SetPort1({0U, 0.0F, 0.0F});
    g.Frames(40);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Active && r.H.Stats().Revived >= 1U);
    CHECK(seLog.size() == 2U && std::get<0>(seLog[0]) == p2Se &&
          std::get<1>(seLog[0]) == "SeSyItemGoOutOfStock" && std::get<2>(seLog[0]) == 1U);
    CHECK(std::get<0>(seLog[1]) == p2Se && std::get<1>(seLog[1]) == "SePvWarpStart" &&
          std::get<2>(seLog[1]) == 1U && std::get<3>(seLog[1]) == b.MarioVoiceFn);
    CHECK(g.M.W(g.Save + co::kSaveLuigiFlag) == 0x11223300U && Clean(g));
    g.EndScene();
}

// Verify Super Mario 3D World equal-player symmetry and zero 1-frame camera snaps:
// - Secondary camera calcViewMtx & repeated MainCam calls never drop mEyeDelta/mTargetDelta.
// - Equal 50/50 midpoint framing preserves native elevation/lead.
// - P1 manual L+R bubble, P1 fatal enemy-hit Death Bubble, P2 camera focus while P1 is bubbled,
//   zero-jump ShiftAnchor on P1 pop-out, dynamic P2 leadership when P2 runs ahead, and safe P1
//   auto-wake when co-op is disabled while P1 is bubbled.
void TestEqualPlayersAndZeroCameraSnap(const co::CoopBuild& b) {
    co::HookConfig cfg = ModelConfig();
    cfg.Framing.FollowWeight = 1.0F;
    cfg.Framing.PreserveAnchorOffset = true;
    Rig r(b, cfg);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p1 = g.P1;
    const uint32_t p2 = r.H.Player2();
    CHECK(p1 != 0U && p2 != 0U);

    // 1. Place P1 at x=0 and P2 at x=24 -> 50/50 midpoint target converges to x=12!
    g.M.SV(g.Trans(p1), {0.0F, 0.0F, 0.0F});
    g.M.SV(g.Trans(p2), {24.0F, 0.0F, 0.0F});
    g.Frames(90);
    const sc::Vec3 midAt = g.M.V(g.MainCam + co::kLookAtAt);
    const sc::Vec3 midEye = g.M.V(g.MainCam + co::kLookAtPos);
    CHECK(Near(midAt.x, 12.0F, 0.25F) && Near(midAt.y, 0.0F, 0.1F));

    // 2. Secondary camera hitting CameraBasisReturnPc + repeated MainCam pass MUST NOT snap!
    const uint32_t extraCam = g.SceneAlloc(0x100U);
    g.M.S(extraCam, b.LookAtCalcView.Slot - co::kVtCalcView);
    g.M.SV(extraCam + co::kLookAtPos, {0.0F, 5.0F, 20.0F});
    g.M.SV(extraCam + co::kLookAtAt, {0.0F, 0.0F, 0.0F});
    g.M.SV(extraCam + co::kLookAtUp, {0.0F, 1.0F, 0.0F});
    g.CallVirtual(extraCam, co::kVtCalcView, {}, b.CameraBasisReturnPc);
    g.M.SV(g.MainCam + co::kLookAtPos, {0.0F, 5.0F, 20.0F});
    g.M.SV(g.MainCam + co::kLookAtAt, {0.0F, 0.0F, 0.0F});
    g.CallVirtual(g.MainCam, co::kVtCalcView, {}, b.CameraMainReturnPc);
    CHECK(Near(g.M.V(g.MainCam + co::kLookAtAt), midAt, 0.05F));
    CHECK(Near(g.M.V(g.MainCam + co::kLookAtPos), midEye, 0.05F));
    // Second MainCam pass in same frame also preserves exact co-op delta!
    g.M.SV(g.MainCam + co::kLookAtPos, {0.0F, 5.0F, 20.0F});
    g.M.SV(g.MainCam + co::kLookAtAt, {0.0F, 0.0F, 0.0F});
    g.CallVirtual(g.MainCam, co::kVtCalcView, {}, b.CameraMainReturnPc);
    CHECK(Near(g.M.V(g.MainCam + co::kLookAtAt), midAt, 0.05F));

    // 3. P1 manual L+R bubble while P2 is active: P1 bubbles, camera smoothly centres on P2 (x=24)!
    g.HwBits = co::kGameBubbleChordMask;
    g.Frame();
    g.HwBits = 0U;
    CHECK(r.H.Player1Bubbled() && g.Dead(p1) && !g.Dead(p2));
    CHECK(r.H.HudSnapshot().BubbledPlayer == 1U && r.H.HudSnapshot().BubblePosValid);
    g.Frames(90);
    const sc::Vec3 p2CamAt = g.M.V(g.MainCam + co::kLookAtAt);
    CHECK(Near(p2CamAt.x, 24.0F, 0.5F));

    // 4. P1 presses A to pop out beside P2: zero camera jump (ShiftAnchor keeps target near P2)!
    g.HwBits = 0x1U;
    g.Frame();
    g.HwBits = 0U;
    CHECK(!r.H.Player1Bubbled() && !g.Dead(p1));
    CHECK(Near(g.Pos(p1).x, g.Pos(p2).x - 2.0F, 0.25F));
    g.Frame();
    const sc::Vec3 afterPopAt = g.M.V(g.MainCam + co::kLookAtAt);
    CHECK(std::fabs(afterPopAt.x - p2CamAt.x) < 2.0F);

    // 5. Small P1 takes a fatal enemy hit while P2 is active -> Death Bubble, 1 shared life charged on pop!
    const uint32_t p1Holder = g.M.W(p1 + co::kPlayerStateHolder);
    const uint32_t figDir = g.Alloc(8U);
    const uint32_t recvSensor = g.Alloc(16U);
    g.M.S(figDir, co::kFigureMini);
    g.M.S(p1Holder + co::kStateHolderFigureDirector, figDir);
    g.M.S(recvSensor + 4U, 1U);
    {
        uint32_t regs[16]{};
        regs[0] = p1;
        regs[1] = co::kMsgEnemyAttack;
        regs[3] = recvSensor;
        regs[14] = 0x00100600U;
        uint32_t next = 0U;
        CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kV5Receive), regs, g.M, &next));
        CHECK(next == 0x00100600U && regs[0] == 0U);
    }
    const int livesBefore = g.Lives();
    g.Frame();
    CHECK(r.H.Player1Bubbled() && r.H.CurrentBubbleReason() == co::BubbleReason::Death && g.Dead(p1));
    g.Frames(35);
    g.HwBits = 0x1U;
    g.Frame();
    g.HwBits = 0U;
    CHECK(!r.H.Player1Bubbled() && !g.Dead(p1));
    g.Frame();
    CHECK(g.Lives() == livesBefore - 1 && r.H.Stats().LivesCharged >= 1U);

    // 6. P2 runs ahead with stick while P1 stands still past leash -> P1 enters Rescue Bubble
    //    (NEVER forcefully warps P1 back)!
    g.HwStickX = 0.0F;
    r.H.SetPort1({0U, 1.0F, 0.0F, true, true, true});
    g.M.SV(g.Trans(p2), g.Pos(p1) + sc::Vec3{55.0F, 0.0F, 0.0F});
    const uint64_t warpsBefore = r.H.Stats().Warped;
    g.Frames(2);
    CHECK(r.H.Stats().Warped == warpsBefore);
    CHECK(r.H.Player1Bubbled() && r.H.CurrentBubbleReason() == co::BubbleReason::Rescue && g.Dead(p1));
    r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
    g.Frames(35);
    g.HwBits = 0x1U;
    g.Frame();
    g.HwBits = 0U;
    CHECK(!r.H.Player1Bubbled() && !g.Dead(p1));
    CHECK(std::fabs(g.Pos(p1).x - g.Pos(p2).x) < 5.0F);

    // 7. Co-op turned off while P1 is in a bubble -> P1 wakes immediately (zero softlock)!
    g.HwBits = co::kGameBubbleChordMask;
    g.Frame();
    g.HwBits = 0U;
    CHECK(r.H.Player1Bubbled() && g.Dead(p1));
    r.H.SetEnabled(false);
    g.Frames(2);
    CHECK(!r.H.Player1Bubbled() && !g.Dead(p1) && g.Dead(p2) && Clean(g));
    g.EndScene();
}

// A save state carries the engine's block in the guest, behind Player 2 and
// its shadow, so today's runtime (which hands no block over at a load)
// continues the course as it was saved.
void TestStateCarriesBlock(const co::CoopBuild& b) {
    const uint32_t mirrorAt = co::kP2MirrorOffset;
    {
        // Player 1 in its bubble when the state is saved. Without the copy
        // the loading engine would not know, and Player 1 would stay hidden
        // for the rest of the course.
        Rig a(b);
        a.G.CreateCourse();
        a.G.Frames(3);
        a.G.HwBits = co::kGameBubbleChordMask;
        a.G.Frame();
        a.G.HwBits = 0U;
        a.G.Frames(5);
        const uint32_t p1 = a.G.P1;
        const uint32_t p2 = a.H.Player2();
        CHECK(a.H.Player1Bubbled() && a.G.Dead(p1) && !a.G.Dead(p2));
        CHECK(a.G.M.W(p2 + mirrorAt) == co::PersistBlock::kMagic && a.G.M.W(p2 + mirrorAt + 8U) == p2);
        const Guest::Snapshot snap = a.G.Take();
        {
            // today's runtime: the notice carries nothing, the hooks pass one frame
            Rig r(b);
            r.G.Restore(snap);
            r.H.NoteStateRestored(nullptr);
            r.G.Frames(3);
            CHECK(r.H.Player2() == p2 && r.H.Player1() == p1 && r.H.Stats().MirrorRestored == 1U);
            CHECK(r.H.Player1Bubbled() && r.G.Dead(p1) && r.H.State() == co::P2State::Active);
            CHECK(r.H.HudSnapshot().BubbledPlayer == 1U);
            r.G.Frames(40);  // past the revive delay
            CHECK(r.H.Player1Bubbled() && r.G.Dead(p1));
            r.G.HwBits = 0x1U;
            r.G.Frame();
            r.G.HwBits = 0U;
            r.G.Frame();
            CHECK(!r.H.Player1Bubbled() && !r.G.Dead(p1) && r.H.Stats().Revived == 1U);
            CHECK(Near(r.G.Pos(p1).x, r.G.Pos(p2).x - 2.0F, 1.0F) && Clean(r.G));
            r.G.EndScene();
            CHECK(r.H.Player2() == 0U && r.H.Stats().SceneEnded == 1U && Clean(r.G));
        }
        {
            // loaded with co-op off: Player 1 wakes at once, Player 2 waits in its bubble
            Rig r(b);
            r.H.SetEnabled(false);
            r.G.Restore(snap);
            r.H.NoteStateRestored(nullptr);
            r.G.Frames(4);
            CHECK(!r.H.Player1Bubbled() && !r.G.Dead(p1) && r.G.Dead(p2));
            CHECK(r.H.State() == co::P2State::Hidden && Clean(r.G));
            CHECK(EndsClean(b, r.G, r.H));
        }
        {
            // loaded with Player 2's controller gone: the same
            Rig r(b);
            r.H.SetPort1({0U, 0.0F, 0.0F, false, true, false});
            r.G.Restore(snap);
            r.H.NoteStateRestored(r.G.M, nullptr);
            r.G.Frames(4);
            CHECK(!r.H.Player1Bubbled() && !r.G.Dead(p1) && r.G.Dead(p2) && Clean(r.G));
        }
        {
            // an engine that reads no copy leaves Player 1 where the state had it
            Rig r(b, LegacyConfig());
            r.G.Restore(snap);
            r.H.NoteStateRestored(r.G.M, nullptr);
            r.G.Frames(3);
            CHECK(r.H.Player2() == p2 && !r.H.Player1Bubbled() && r.H.Stats().MirrorRestored == 0U);
        }
    }
    {
        // The characters and what the course owes. Player 1 is Luigi, so
        // Player 2 is Mario; Player 2 dies and waits in its bubble.
        Rig a(b);
        Guest& g = a.G;
        const uint32_t hhPtr = g.Alloc(8U);
        const uint32_t hh = g.Alloc(0x20U);
        g.M.S(g.App + co::kAppHeapHolder, hhPtr);
        g.M.S(hhPtr, hh);
        g.M.S(hh + co::kHeapHolderSceneResource, 0x1A2B3C40U);
        g.Def(b.AddResourceCategoryPc, [] { return 0U; });
        g.M.S(g.Save + co::kSaveLuigiFlag, 0x11223301U);
        g.CreateCourse();
        g.Frames(2);
        const uint32_t p2 = a.H.Player2();
        g.M.S(g.M.W(p2 + co::kPlayerStateObject) + 8U, 1U);
        g.Frame();
        g.M.S(g.M.W(p2 + co::kPlayerStateObject) + 8U, 0U);
        CHECK(a.H.State() == co::P2State::Hidden && a.H.HudSnapshot().P1Luigi && !a.H.HudSnapshot().P2Luigi);
        const Guest::Snapshot snap = g.Take();

        Rig r(b);
        uint32_t removeCalls = 0U, lastRemoveStr = 0U;
        r.G.Def(b.AddResourceCategoryPc, [] { return 0U; });
        r.G.Def(b.RemoveResourceCategoryPc, [&] {
            ++removeCalls;
            lastRemoveStr = r.G.M.W(r.G.Cpu[0] + 4U);
            return 0U;
        });
        r.G.Restore(snap);
        r.H.NoteStateRestored(nullptr);
        const int lives = r.G.Lives();
        r.G.Frames(45);
        CHECK(r.H.Stats().MirrorRestored == 1U && r.H.State() == co::P2State::Hidden);
        CHECK(r.H.HudSnapshot().P1Luigi && !r.H.HudSnapshot().P2Luigi);
        r.H.SetPort1({0x1U, 0.0F, 0.0F});
        r.G.Frame();
        r.H.SetPort1({});
        r.G.Frames(3);
        CHECK(r.H.State() == co::P2State::Active && !r.G.Dead(p2));
        CHECK(r.G.Lives() == lives - 1 && r.H.Stats().LivesCharged == 1U);
        // Player 2 moves on Mario's constants, Player 1 on Luigi's
        CHECK(r.G.M.W(p2 + kRecConst) == b.MarioConst && r.G.M.W(r.G.P1 + kRecConst) == b.LuigiConst);
        // and the course's end takes Mario's resource category out again
        r.G.EndScene();
        CHECK(removeCalls == 1U && lastRemoveStr == b.MarioCategoryStr && Clean(r.G));
    }
    {
        // A Player 2 with no copy behind it (an older layout, or bytes that
        // are not this Player 2's block): found as before, and the engine
        // never writes there.
        Rig a(b);
        a.G.CreateCourse();
        a.G.Frames(4);
        const uint32_t p2 = a.H.Player2();
        Guest::Snapshot snap = a.G.Take();
        for (uint32_t w = 0; w < co::kP2MirrorWords; ++w) {
            (void)snap.Mem.Host32(p2 + mirrorAt + 4U * w, 0xFEEDF00DU);
        }
        Rig r(b);
        r.G.Restore(snap);
        r.H.NoteStateRestored(nullptr);
        r.H.SetPort1({0x4U, 0.5F, 0.0F});
        r.G.Frames(20);
        CHECK(r.H.Player2() == p2 && r.H.Stats().Relearnt == 1U && r.H.Stats().MirrorRestored == 0U);
        CHECK(r.H.Scene() == 0U && r.H.State() == co::P2State::Active);
        bool untouched = true;
        for (uint32_t w = 0; w < co::kP2MirrorWords; ++w) {
            untouched = untouched && r.G.M.W(p2 + mirrorAt + 4U * w) == 0xFEEDF00DU;
        }
        CHECK(untouched && Clean(r.G));
        // a copy that names another address is not this Player 2's either
        Guest::Snapshot moved = a.G.Take();
        (void)moved.Mem.Host32(p2 + mirrorAt + 8U, p2 + 4U);
        Rig q(b);
        q.G.Restore(moved);
        q.H.NoteStateRestored(nullptr);
        q.G.Frames(3);
        CHECK(q.H.Player2() == p2 && q.H.Stats().MirrorRestored == 0U && Clean(q.G));
    }
    {
        // The copy follows the engine: every frame's block is what a load
        // would read back.
        Rig r(b);
        r.G.CreateCourse();
        bool same = true;
        for (int i = 0; i < 60; ++i) {
            r.G.HwStickX = static_cast<float>(i % 5 - 2) * 0.3F;
            r.H.SetPort1({i == 30 ? co::kGameBubbleChordMask : 0U, static_cast<float>(i % 3 - 1) * 0.9F, 0.0F});
            r.G.Frame();
            const co::PersistBlock block = r.H.SaveState();
            std::array<uint32_t, co::kP2MirrorWords> words{};
            std::memcpy(words.data(), &block, sizeof block);
            for (uint32_t w = 0; w < co::kP2MirrorWords; ++w) {
                same = same && r.G.M.W(r.H.Player2() + mirrorAt + 4U * w) == words[w];
            }
        }
        CHECK(same && r.H.State() == co::P2State::Hidden && Clean(r.G));
        // and nothing is written once the course is gone
        r.G.EndScene();
        r.G.CreateWorldMap();
        r.G.Frames(3);
        CHECK(r.G.M.PoisonTouches == 0U && Clean(r.G));
    }
}

// Pipes, warp boxes and doors only take Player 1. When Player 1 comes out
// far away while Player 2 is the one moving, Player 2 is brought along; the
// leash must not pull Player 1 back out of its trip.
// Player 1 is never put into a bubble once the course has left play: a hit
// on the goal pole goes to the game's own handler, and a bubble that was
// owed when Player 1 took the pole (or that the camera asks for during the
// goal sequence) is dropped. In a bubble there Player 1 could not pop out.
void TestNoPlayer1BubbleOutOfPlay(const co::CoopBuild& b) {
    const uint32_t goalNerve = b.CourseNervePlay + 12U;  // neither play nor its two hit-stop nerves
    auto makeSmall = [](Guest& g) {
        const uint32_t holder = g.M.W(g.P1 + co::kPlayerStateHolder);
        const uint32_t figDir = g.Alloc(8U);
        g.M.S(figDir, co::kFigureMini);
        g.M.S(holder + co::kStateHolderFigureDirector, figDir);
    };
    auto hitP1 = [](Rig& r, uint32_t* nextOut, uint32_t* r0Out) {
        Guest& g = r.G;
        const uint32_t recvSensor = g.Alloc(16U);
        g.M.S(recvSensor + 4U, 1U);
        uint32_t regs[16]{};
        regs[0] = g.P1;
        regs[1] = co::kMsgEnemyAttack;
        regs[3] = recvSensor;
        regs[14] = 0x00100600U;
        CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kV5Receive), regs, g.M, nextOut));
        *r0Out = regs[0];
    };
    {
        // The hit and the goal pole in one frame: the hit was swallowed while
        // the course was still in play, the pole then ended play.
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frames(3);
        makeSmall(g);
        const int lives = g.Lives();
        uint32_t next = 0U;
        uint32_t r0 = 1U;
        hitP1(r, &next, &r0);
        CHECK(next == 0x00100600U && r0 == 0U);  // swallowed
        g.SetSceneNerve(goalNerve);
        g.Frames(4);
        CHECK(!r.H.Player1Bubbled() && !g.Dead(g.P1) && r.H.Stats().P1BubblesDropped == 1U);
        CHECK(r.H.State() == co::P2State::Active && r.H.Stats().Hidden == 0U);
        // Back in play (the model has no course end): nothing is owed any more.
        g.SetSceneNerve(b.CourseNervePlay);
        g.Frames(4);
        CHECK(!r.H.Player1Bubbled() && !g.Dead(g.P1) && g.Lives() == lives);
        CHECK(r.H.Stats().LivesCharged == 0U && Clean(g));
    }
    {
        // A hit while Player 1 is already on the pole: not swallowed, the
        // game's handler gets the message as it does in single player.
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frames(3);
        makeSmall(g);
        g.SetSceneNerve(goalNerve);
        uint32_t next = 0U;
        uint32_t r0 = 0U;
        hitP1(r, &next, &r0);
        CHECK(next == b.PlayerReceiveMsg.Original && r0 == g.P1);
        g.Frames(4);
        CHECK(!r.H.Player1Bubbled() && !g.Dead(g.P1) && r.H.Stats().DeadSeen == 0U);
        CHECK(r.H.Stats().P1BubblesDropped == 0U);
    }
    {
        // The hit-stop nerves still count as play: the death bubble is kept.
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frames(3);
        makeSmall(g);
        uint32_t next = 0U;
        uint32_t r0 = 1U;
        hitP1(r, &next, &r0);
        g.SetSceneNerve(b.CourseNervePlay + 4U);
        g.Frames(2);
        CHECK(r.H.Player1Bubbled() && g.Dead(g.P1) && r.H.Stats().P1BubblesDropped == 0U);
        // Pause (CourseNervePlay + 0x10) keeps P1 bubbled without popping early.
        g.SetSceneNerve(b.CourseNervePlay + 0x10U);
        g.Frames(3);
        CHECK(r.H.Player1Bubbled() && g.Dead(g.P1));
        // Leaving play (Mystery Box end, Time Up, or boss victory) wakes a bubbled
        // Player 1 beside Player 2 so the end sequence cannot hang on a dead P1.
        g.SetSceneNerve(goalNerve);
        g.Frames(2);
        CHECK(!r.H.Player1Bubbled() && !g.Dead(g.P1) && Clean(g));
    }
}

// The shipped threshold for a jump of Player 1's own: above the fastest
// player constant with room to spare, and below the leash, so a jump that is
// missed cannot by itself put the players past the leash.
inline constexpr float kFastestPlayerStep = 100.0F;  // largest speed-like player constant
static_assert(co::HookConfig{}.P1WarpStepDistance >= 4.0F * kFastestPlayerStep);
static_assert(co::HookConfig{}.P1WarpStepDistance < co::kGameFraming.LeashDistance);
static_assert(co::HookConfig{}.P1WarpLeadSteps <= 255U);

void TestPlayer1WarpLeads(const co::CoopBuild& b) {
    co::HookConfig cfg = ModelConfig();
    cfg.P1WarpStepDistance = 20.0F;
    cfg.P1WarpLeadSteps = 30U;
    {
        Rig r(b, cfg);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        // Player 2 runs about, Player 1 stands in the pipe with its stick let go.
        g.HwStickX = 0.0F;
        r.H.SetPort1({0U, 1.0F, 0.0F, true, true, true});
        g.Frames(4);
        CHECK(r.H.Stats().Warped == 0U && r.H.Stats().P1Jumps == 0U);
        const sc::Vec3 exit = g.Pos(p1) + sc::Vec3{200.0F, 0.0F, 0.0F};
        g.M.SV(g.Trans(p1), exit);  // the pipe's other end, past the leash
        g.Frame();
        // On the warp frame: mCamera.Reset() runs and distant P2 is ignored so camera locks cleanly to P1!
        CHECK(Near(g.M.V(g.MainCam + co::kLookAtAt), exit, 0.25F));
        g.Frame();
        CHECK(r.H.Stats().P1Jumps == 1U && r.H.Stats().Warped == 1U);
        CHECK(Near(g.Pos(p1), exit, 0.0F));  // Player 1 stays where the pipe put it
        CHECK(std::fabs(g.Pos(p2).x - exit.x) < 5.0F && r.H.State() == co::P2State::Active);
        CHECK(!r.H.Player1Bubbled() && !g.Dead(p1) && !g.Dead(p2));
        // While Player 1 leads, Player 2 running past the leash is the one warped back.
        g.M.SV(g.Trans(p2), g.Pos(p1) + sc::Vec3{55.0F, 0.0F, 0.0F});
        g.Frames(2);
        CHECK(r.H.Stats().Warped == 2U && Near(g.Pos(p1), exit, 0.0F));
        CHECK(std::fabs(g.Pos(p2).x - exit.x) < 5.0F);
        // After the lead time, normal leash enters a Rescue Bubble (NEVER warps P1 back!).
        r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
        g.Frames(40);
        r.H.SetPort1({0U, 1.0F, 0.0F, true, true, true});
        g.Frames(2);  // the shadow controller holds Player 2's stick from here
        g.M.SV(g.Trans(p2), g.Pos(p1) + sc::Vec3{55.0F, 0.0F, 0.0F});
        g.Frames(2);
        CHECK(r.H.Stats().Warped == 2U && r.H.Player1Bubbled() &&
              r.H.CurrentBubbleReason() == co::BubbleReason::Rescue);
        // Pop P1 out beside P2: that move is the engine's, not a P1 pipe jump.
        r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
        g.Frames(35);
        g.HwBits = 0x1U;
        g.Frame();
        g.HwBits = 0U;
        CHECK(!r.H.Player1Bubbled() && std::fabs(g.Pos(p1).x - g.Pos(p2).x) < 5.0F);
        CHECK(r.H.Stats().P1Jumps == 1U && Clean(g));
    }
    {
        // Popping out of a bubble next to a far Player 2 is the engine's move too.
        Rig r(b, cfg);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        g.HwBits = co::kGameBubbleChordMask;
        g.Frame();
        g.HwBits = 0U;
        CHECK(r.H.Player1Bubbled());
        g.M.SV(g.Trans(p2), g.Pos(p1) + sc::Vec3{30.0F, 0.0F, 0.0F});
        g.Frames(40);
        g.HwBits = 0x1U;
        g.Frame();
        g.HwBits = 0U;
        g.Frames(3);
        CHECK(!r.H.Player1Bubbled() && std::fabs(g.Pos(p1).x - g.Pos(p2).x) < 5.0F);
        CHECK(r.H.Stats().P1Jumps == 0U && Clean(g));
    }
    {
        // The lead time is part of the block a save state carries.
        Rig r(b, cfg);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frames(3);
        g.M.SV(g.Trans(g.P1), g.Pos(g.P1) + sc::Vec3{30.0F, 0.0F, 0.0F});
        g.Frames(2);
        CHECK(r.H.Stats().P1Jumps == 1U);
        const co::PersistBlock block = r.H.SaveState();
        CHECK(block.P1LeadSteps == 28U);
        co::CoopHooks h{cfg};
        Guest q(b);
        q.H = &h;
        q.Restore(g.Take());
        h.NoteStateRestored(q.M, &block);
        CHECK(h.SaveState().P1LeadSteps == 28U && Clean(q));
    }
    {
        // Off: P1Jump disabled, and mWantP1Warp is STILL never set (P1 enters Rescue Bubble instead of warping back).
        co::HookConfig off = cfg;
        off.P1WarpStepDistance = 0.0F;
        Rig r(b, off);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        g.HwStickX = 0.0F;
        r.H.SetPort1({0U, 1.0F, 0.0F, true, true, true});
        g.Frames(4);
        const sc::Vec3 farPos = g.Pos(g.P1) + sc::Vec3{200.0F, 0.0F, 0.0F};
        g.M.SV(g.Trans(g.P1), farPos);
        g.Frames(2);
        CHECK(r.H.Stats().P1Jumps == 0U && r.H.Stats().Warped == 0U);
        CHECK(r.H.Player1Bubbled() && r.H.CurrentBubbleReason() == co::BubbleReason::Rescue);
        CHECK(Near(g.Pos(g.P1), farPos, 0.0F));  // P1 was NOT yanked back!
    }
    // The default is in the game's units and far above a player's own speed.
    CHECK(co::HookConfig{}.P1WarpStepDistance >= 300.0F && co::HookConfig{}.P1WarpLeadSteps <= 255U);
}

// Requests that meet in one frame. Player 1's bubble needs Player 2 out, so
// a request left open when Player 2 goes into its own bubble must not wait
// there and fire when Player 2 comes back; and a life owed is still owed.
void TestRequestsInOneFrame(const co::CoopBuild& b) {
    // A small Player 1 takes a fatal hit (the engine swallows the message
    // and owes Player 1 a death bubble at the next tick).
    auto fatalHitOnP1 = [&](Rig& r) {
        Guest& g = r.G;
        const uint32_t holder = g.M.W(g.P1 + co::kPlayerStateHolder);
        const uint32_t figDir = g.Alloc(8U);
        const uint32_t recvSensor = g.Alloc(16U);
        g.M.S(figDir, co::kFigureMini);
        g.M.S(holder + co::kStateHolderFigureDirector, figDir);
        g.M.S(recvSensor + 4U, 1U);
        uint32_t regs[16]{};
        regs[0] = g.P1;
        regs[1] = co::kMsgEnemyAttack;
        regs[3] = recvSensor;
        regs[14] = 0x00100600U;
        uint32_t next = 0U;
        CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kV5Receive), regs, g.M, &next));
        CHECK(next == 0x00100600U && regs[0] == 0U);
    };
    {
        // Player 2 asks for its own bubble in the same frame: Player 1's
        // death bubble comes first and Player 2 stays out to pop it.
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frames(3);
        const uint32_t p2 = r.H.Player2();
        fatalHitOnP1(r);
        r.H.SetPort1({co::kGameBubbleChordMask, 0.0F, 0.0F});
        g.Frame();
        r.H.SetPort1({});
        CHECK(r.H.Player1Bubbled() && r.H.CurrentBubbleReason() == co::BubbleReason::Death);
        CHECK(r.H.State() == co::P2State::Active && !g.Dead(p2) && g.Dead(g.P1));
        const int lives = g.Lives();
        g.Frames(40);
        g.HwBits = 0x1U;
        g.Frame();
        g.HwBits = 0U;
        g.Frames(3);
        CHECK(!r.H.Player1Bubbled() && !g.Dead(g.P1) && g.Lives() == lives - 1 && Clean(g));
    }
    {
        // Player 2's controller goes away in that frame instead: Player 2
        // waits in its bubble, and Player 1's request is dropped with it.
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frames(3);
        const uint32_t p2 = r.H.Player2();
        const int lives = g.Lives();
        fatalHitOnP1(r);
        r.H.SetPort1({0U, 0.0F, 0.0F, false, true, false});
        g.Frames(3);
        CHECK(r.H.State() == co::P2State::Hidden && g.Dead(p2) && !r.H.Player1Bubbled() && !g.Dead(g.P1));
        // The controller is back and Player 2 pops out: Player 1 plays on.
        r.H.SetPort1({});
        g.Frames(40);
        r.H.SetPort1({0x1U, 0.0F, 0.0F});
        g.Frame();
        r.H.SetPort1({});
        g.Frames(5);
        CHECK(r.H.State() == co::P2State::Active && !g.Dead(p2));
        CHECK(!r.H.Player1Bubbled() && !g.Dead(g.P1) && r.H.Stats().Hidden == 1U);
        CHECK(g.Lives() == lives && r.H.Stats().LivesCharged == 0U && Clean(g));
    }
    {
        // Player 2 dies, pops out, and goes back into a bubble of its own
        // before the life is taken: the life is taken after the next pop.
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frames(3);
        const uint32_t p2 = r.H.Player2();
        const int lives = g.Lives();
        g.M.S(g.M.W(p2 + co::kPlayerStateObject) + 8U, 1U);
        g.Frame();
        CHECK(r.H.State() == co::P2State::Hidden && r.H.CurrentBubbleReason() == co::BubbleReason::Death);
        g.Frames(40);
        r.H.SetPort1({0x1U, 0.0F, 0.0F});
        g.Frame();  // pops out; the model's makeActorAlive clears the death
        CHECK(r.H.State() == co::P2State::Active && g.Lives() == lives);
        r.H.SetPort1({co::kGameBubbleChordMask, 0.0F, 0.0F});
        g.Frame();  // back in, before the charge tick
        r.H.SetPort1({});
        CHECK(r.H.State() == co::P2State::Hidden && r.H.CurrentBubbleReason() == co::BubbleReason::Manual);
        CHECK(g.Lives() == lives);
        g.Frames(40);
        r.H.SetPort1({0x1U, 0.0F, 0.0F});
        g.Frame();
        r.H.SetPort1({});
        g.Frames(4);
        CHECK(r.H.State() == co::P2State::Active && !g.Dead(p2));
        CHECK(g.Lives() == lives - 1 && r.H.Stats().LivesCharged == 1U && Clean(g));
    }
}

// After a load the engine asks the game for the save file again, once, so
// Player 2 keeps running under its own character flag (its animations and
// voice), and Player 1 under its own.
void TestCharacterFlagAfterLoad(const co::CoopBuild& b) {
    auto watch = [&](Guest& g, co::CoopHooks& h, uint32_t* seenP1, uint32_t* seenP2) {
        g.Def(b.PlayerMovement.Original, [&g, &h, seenP1, seenP2] {
            const uint32_t flag = g.M.W(g.Save + co::kSaveLuigiFlag) & 0xFFU;
            if (g.Cpu[0] == g.P1) {
                *seenP1 = flag;
            } else if (g.Cpu[0] == h.Player2()) {
                *seenP2 = flag;
            }
            return 0U;
        });
    };
    for (const uint32_t p1Flag : {0U, 1U}) {  // Player 1 Mario, then Luigi
        Rig a(b);
        a.G.M.S(a.G.Save + co::kSaveLuigiFlag, 0x11223300U | p1Flag);
        a.G.CreateCourse();
        a.G.Frames(3);
        const uint32_t p2 = a.H.Player2();
        const Guest::Snapshot snap = a.G.Take();
        for (const bool mirror : {true, false}) {
            Rig r(b, mirror ? ModelConfig() : LegacyConfig());
            uint32_t seenP1 = 0xFFU, seenP2 = 0xFFU;
            uint64_t holderCalls = 0U;
            r.G.Def(b.GetGameDataHolderPc, [&] {
                ++holderCalls;
                return r.G.Holder;
            });
            watch(r.G, r.H, &seenP1, &seenP2);
            r.G.Restore(snap);
            r.H.NoteStateRestored(nullptr);
            r.G.Frames(4);
            CHECK(r.H.Player2() == p2 && r.H.Stats().Relearnt == 1U);
            CHECK(r.H.HudSnapshot().P1Luigi == (p1Flag != 0U) && r.H.HudSnapshot().P2Luigi == (p1Flag == 0U));
            CHECK(seenP1 == p1Flag && seenP2 == (p1Flag ^ 1U));
            r.G.Frames(20);
            CHECK(holderCalls == 1U);  // asked once, not every tick
            CHECK(r.G.M.W(r.G.Save + co::kSaveLuigiFlag) == (0x11223300U | p1Flag) && Clean(r.G));
        }
        {
            // The game has no save file to give: asked once, nothing swapped.
            Rig r(b);
            uint32_t seenP1 = 0xFFU, seenP2 = 0xFFU;
            uint64_t holderCalls = 0U;
            r.G.Def(b.GetGameDataHolderPc, [&] {
                ++holderCalls;
                return r.G.Holder;
            });
            r.G.FailSaveGetter = true;
            watch(r.G, r.H, &seenP1, &seenP2);
            r.G.Restore(snap);
            r.H.NoteStateRestored(nullptr);
            r.G.Frames(10);
            CHECK(holderCalls == 1U && seenP1 == p1Flag && seenP2 == p1Flag);
            CHECK(r.H.Stats().ChainFaults == 0U && Clean(r.G));
        }
    }
    {
        // Both players the same character: there is no flag to swap, and no call.
        co::HookConfig cfg = ModelConfig();
        cfg.Player2Luigi = false;
        Rig a(b, cfg);
        a.G.CreateCourse();
        a.G.Frames(3);
        Rig r(b, cfg);
        uint64_t holderCalls = 0U;
        r.G.Def(b.GetGameDataHolderPc, [&] {
            ++holderCalls;
            return r.G.Holder;
        });
        r.G.Restore(a.G.Take());
        r.H.NoteStateRestored(nullptr);
        r.G.Frames(6);
        CHECK(r.H.Player2() != 0U && holderCalls == 0U && Clean(r.G));
    }
}

// Climbing Pole, Rope, and TreeA: when the climbable object's binder matches
// Word(m, mP2 + 0x94), its movement runs inside ScopeP2 (P2's pad, actor, and voice).
// When P1 climbs (or nobody climbs), movement runs unscoped in P1's world.
void TestClimbObjectsScopeP2(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    const uint32_t shadow = r.H.Shadow();
    const uint32_t p2Binder = g.SceneAlloc(0x20U);
    const uint32_t p1Binder = g.SceneAlloc(0x20U);

    // Build Pole (+0x60 = binder), Rope (+0x114 = binder), TreeA (+0x60 -> child +0x10 = binder).
    const uint32_t pole = g.SceneAlloc(0x80U);
    g.M.S(pole, b.PoleMove.Slot - co::kVtMovement);
    const uint32_t rope = g.SceneAlloc(0x140U);
    g.M.S(rope, b.RopeMove.Slot - co::kVtMovement);
    const uint32_t tree = g.SceneAlloc(0x80U);
    g.M.S(tree, b.TreeAMove.Slot - co::kVtMovement);
    const uint32_t treeChild = g.SceneAlloc(0x40U);
    g.M.S(tree + co::kTreeAChild, treeChild);

    // 1. P2 not climbing (mP2 + 0x94 == 0): all 3 climb objects run in P1's world.
    g.M.S(p2 + co::kPlayerBinder, 0U);
    g.M.S(pole + co::kPoleBinder, p1Binder);
    g.M.S(rope + co::kRopeBinder, p1Binder);
    g.M.S(treeChild + co::kTreeAChildBinder, p1Binder);
    for (uint32_t obj : {pole, rope, tree}) {
        g.CallVirtual(obj, co::kVtMovement, {});
        CHECK(g.LastClimbPad == g.Real && g.LastClimbPlayer == g.P1 &&
              g.LastClimbVoiceFn == b.MarioVoiceFn);
    }

    // 2. P2 climbs Pole, then Rope, then TreeA: each matches Word(m, mP2 + 0x94) -> ScopeP2!
    g.M.S(p2 + co::kPlayerBinder, p2Binder);
    g.M.S(pole + co::kPoleBinder, p2Binder);
    g.CallVirtual(pole, co::kVtMovement, {});
    CHECK(g.LastClimbPad == shadow && g.LastClimbPlayer == p2 &&
          g.LastClimbVoiceFn == b.LuigiVoiceFn);
    CHECK(r.H.Scope().Depth() == 0U && g.M.W(g.SeSub4 + co::kSeSub4VoiceFn) == b.MarioVoiceFn);

    g.M.S(rope + co::kRopeBinder, p2Binder);
    g.CallVirtual(rope, co::kVtMovement, {});
    CHECK(g.LastClimbPad == shadow && g.LastClimbPlayer == p2 &&
          g.LastClimbVoiceFn == b.LuigiVoiceFn);
    CHECK(r.H.Scope().Depth() == 0U && g.M.W(g.SeSub4 + co::kSeSub4VoiceFn) == b.MarioVoiceFn);

    g.M.S(treeChild + co::kTreeAChildBinder, p2Binder);
    g.CallVirtual(tree, co::kVtMovement, {});
    CHECK(g.LastClimbPad == shadow && g.LastClimbPlayer == p2 &&
          g.LastClimbVoiceFn == b.LuigiVoiceFn);
    CHECK(r.H.Scope().Depth() == 0U && g.M.W(g.SeSub4 + co::kSeSub4VoiceFn) == b.MarioVoiceFn);

    // 3. TreeA with null child pointer safely skips ScopeP2 without faulting.
    g.M.S(tree + co::kTreeAChild, 0U);
    g.CallVirtual(tree, co::kVtMovement, {});
    CHECK(g.LastClimbPad == g.Real && g.LastClimbPlayer == g.P1 && Clean(g));
}

// Simultaneous authentic Mario & Luigi voices across all 6 regions:
// - V3 calls GetSeSystem and preloads the partner bank via LoadSoundGroup
//   (0x03000001 for Luigi P2, 0x03000000 for Mario P2).
// - EnterScope/ExitTop swaps & restores [[sys+4]+32], [[sys+40]+20], [[sys+20]+24].
// - Corrupted/null/unaligned SeSystem pointers are rejected safely without corruption.
// - Savestate restore recovers mSeSystem once via GetSeSystem.
void TestSimultaneousVoicesAndSafety(const co::CoopBuild& b) {
    // 1. Mario P1 + Luigi P2: V3 preloads Luigi bank (0x03000001) and scopes all 3 slots.
    {
        Rig r(b);
        Guest& g = r.G;
        uint32_t p1Fn = 0U, p1Tbl1 = 0U, p1Tbl2 = 0U;
        uint32_t p2Fn = 0U, p2Tbl1 = 0U, p2Tbl2 = 0U;
        g.Def(b.PlayerMovement.Original, [&] {
            if (g.Cpu[0] == g.P1) {
                p1Fn = g.M.W(g.SeSub4 + co::kSeSub4VoiceFn);
                p1Tbl1 = g.M.W(g.SeSub40 + co::kSeSub40VoiceTbl);
                p1Tbl2 = g.M.W(g.SeSub20 + co::kSeSub20VoiceTbl);
            } else if (g.Cpu[0] == r.H.Player2()) {
                p2Fn = g.M.W(g.SeSub4 + co::kSeSub4VoiceFn);
                p2Tbl1 = g.M.W(g.SeSub40 + co::kSeSub40VoiceTbl);
                p2Tbl2 = g.M.W(g.SeSub20 + co::kSeSub20VoiceTbl);
            }
            return 0U;
        });
        g.CreateCourse();
        CHECK(g.SeSystemCalls == 1U && g.LoadedSoundGroups.size() == 3U &&
              g.LoadedSoundGroups[0] == co::kSoundGroupLuigi &&
              g.LoadedSoundGroups[1] == co::kSoundGroupLuigi2 &&
              g.LoadedSoundGroups[2] == co::kSoundGroupLuigi3);
        g.Frame();
        CHECK(p1Fn == b.MarioVoiceFn && p1Tbl1 == b.MarioVoiceTbl && p1Tbl2 == b.MarioVoiceTbl);
        CHECK(p2Fn == b.LuigiVoiceFn && p2Tbl1 == b.LuigiVoiceTbl && p2Tbl2 == b.LuigiVoiceTbl);
        // Restored back to P1 (Mario) outside scope!
        CHECK(g.M.W(g.SeSub4 + co::kSeSub4VoiceFn) == b.MarioVoiceFn);
        CHECK(g.M.W(g.SeSub40 + co::kSeSub40VoiceTbl) == b.MarioVoiceTbl);
        CHECK(g.M.W(g.SeSub20 + co::kSeSub20VoiceTbl) == b.MarioVoiceTbl);

        // Savestate restore recovers mSeSystem once via GetSeSystem and resumes swapping!
        const Guest::Snapshot snap = g.Take();
        Rig q(b);
        uint32_t qP2Fn = 0U;
        q.G.Def(b.PlayerMovement.Original, [&] {
            if (q.G.Cpu[0] == q.H.Player2()) {
                qP2Fn = q.G.M.W(q.G.SeSub4 + co::kSeSub4VoiceFn);
            }
            return 0U;
        });
        q.G.Restore(snap);
        q.G.SeSystemCalls = 0U;
        q.H.NoteStateRestored(nullptr);
        q.G.Frames(4);
        CHECK(q.G.SeSystemCalls == 1U && qP2Fn == b.LuigiVoiceFn && Clean(q.G));
        CHECK(Clean(g));
    }
    // 2. Luigi P1 + Mario P2: V3 preloads Mario bank (0x03000000) and swaps to Mario for P2!
    {
        Rig r(b);
        Guest& g = r.G;
        g.M.S(g.Save + co::kSaveLuigiFlag, 0x11223301U);
        g.M.S(g.SeSub4 + co::kSeSub4VoiceFn, b.LuigiVoiceFn);
        g.M.S(g.SeSub40 + co::kSeSub40VoiceTbl, b.LuigiVoiceTbl);
        g.M.S(g.SeSub20 + co::kSeSub20VoiceTbl, b.LuigiVoiceTbl);
        uint32_t p2Fn = 0U, p2Tbl1 = 0U, p2Tbl2 = 0U;
        g.Def(b.PlayerMovement.Original, [&] {
            if (g.Cpu[0] == r.H.Player2()) {
                p2Fn = g.M.W(g.SeSub4 + co::kSeSub4VoiceFn);
                p2Tbl1 = g.M.W(g.SeSub40 + co::kSeSub40VoiceTbl);
                p2Tbl2 = g.M.W(g.SeSub20 + co::kSeSub20VoiceTbl);
            }
            return 0U;
        });
        g.CreateCourse();
        CHECK(g.LoadedSoundGroups.size() == 3U &&
              g.LoadedSoundGroups[0] == co::kSoundGroupMario &&
              g.LoadedSoundGroups[1] == co::kSoundGroupMario2 &&
              g.LoadedSoundGroups[2] == co::kSoundGroupMario3);
        g.Frame();
        CHECK(p2Fn == b.MarioVoiceFn && p2Tbl1 == b.MarioVoiceTbl && p2Tbl2 == b.MarioVoiceTbl);
        CHECK(g.M.W(g.SeSub4 + co::kSeSub4VoiceFn) == b.LuigiVoiceFn && Clean(g));
    }
    // 3. Corrupted / unexpected SeSystem table values or null SeSystem never crash or overwrite memory!
    {
        Rig r(b);
        Guest& g = r.G;
        g.M.S(g.SeSub4 + co::kSeSub4VoiceFn, 0xCAFEBABEU);
        g.CreateCourse();
        g.Frames(3);
        CHECK(g.M.W(g.SeSub4 + co::kSeSub4VoiceFn) == 0xCAFEBABEU);
        CHECK(r.H.Stats().ScopeFaults == 0U && Clean(g));
    }
    {
        Rig r(b);
        Guest& g = r.G;
        g.SeSys = 0U; // GetSeSystem returns null
        g.CreateCourse();
        g.Frames(3);
        CHECK(g.LoadedSoundGroups.empty() && r.H.Stats().ScopeFaults == 0U && Clean(g));
    }
}

// Authentic 3D World pit death & invulnerability discipline:
// - Falling into DeathArea plays SePvFallDown in the falling player's voice, immediately
//   deducts 1 life, shrinks power-up to Small, hides for ~2.0s (no mid-fall bubble), and
//   respawns in a descending bubble high above the partner ONLY if partner is alive and lives > 0.
// - Manual L+R bubble is blocked while falling fast (vel.y < -10.0F).
// - Post-pop invulnerability blink is granted ONLY on Death respawn (never join/manual/rescue).
void TestPitDeathAndNoJoinRescueInvuln(const co::CoopBuild& b) {
    co::HookConfig cfg = ModelConfig();
    cfg.ReviveInvulnSteps = 60U;
    cfg.PitRespawnDelaySeconds = 2.0F;
    cfg.PitBubbleDropHeight = 280.0F;
    Rig r(b, cfg);
    Guest& g = r.G;

    auto readSafeString = [&](uint32_t ssAddr) {
        const uint32_t strPtr = g.M.W(ssAddr + 4U);
        std::string out;
        for (uint32_t i = 0U; i < 48U; ++i) {
            const uint32_t w = g.M.W(strPtr + (i & ~3U));
            const char ch = static_cast<char>((w >> (8U * (i & 3U))) & 0xFFU);
            if (ch == '\0') break;
            out.push_back(ch);
        }
        return out;
    };
    constexpr uint32_t kSeVt = 0x00100300U;
    constexpr uint32_t kFnStartSe = 0x00100020U;
    g.M.S(kSeVt + co::kSeKeeperStartSeSlot, kFnStartSe);
    std::vector<std::tuple<uint32_t, std::string, uint32_t>> seLog;
    g.Def(kFnStartSe, [&] {
        seLog.emplace_back(g.Cpu[0], readSafeString(g.Cpu[1]),
                           g.M.W(g.SeSub4 + co::kSeSub4VoiceFn));
        return 0U;
    });

    g.CreateCourse();
    g.Frame();
    const uint32_t p1 = g.P1;
    const uint32_t p2 = r.H.Player2();

    auto wireActor = [&](uint32_t actor) {
        const uint32_t holder = g.M.W(actor + co::kPlayerStateHolder);
        const uint32_t prop = g.SceneAlloc(0x40U);
        const uint32_t figDir = g.SceneAlloc(0x20U);
        const uint32_t se = g.SceneAlloc(0x10U);
        const uint32_t nd = g.M.W(holder + co::kStateHolderNoDamage);
        g.M.S(holder + co::kStateHolderProp, prop);
        g.M.S(holder + co::kStateHolderFigureDirector, figDir);
        g.M.S(figDir, 2U); // Fire Mario / Fire Luigi (powered up!)
        g.M.S(se, kSeVt);
        g.M.S(actor + co::kPlayerSeKeeper, se);
        return std::tuple{prop, figDir, se, nd};
    };
    const auto [p1Prop, p1Fig, p1Se, p1Nd] = wireActor(p1);
    const auto [p2Prop, p2Fig, p2Se, p2Nd] = wireActor(p2);

    // 1. Block manual L+R bubble while falling fast (vel.y < -10.0F).
    g.M.SV(p2Prop + co::kPropVelocity, {0.0F, -12.0F, 0.0F});
    r.H.SetPort1({co::kGameBubbleChordMask, 0.0F, 0.0F});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Active && r.H.Stats().ManualBubbles == 0U);
    r.H.SetPort1({});
    g.Frame();

    // 2. Manual bubble while NOT falling -> pop does NOT grant 2s invuln blink!
    g.M.SV(p2Prop + co::kPropVelocity, {0.0F, 0.0F, 0.0F});
    r.H.SetPort1({co::kGameBubbleChordMask, 0.0F, 0.0F});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Hidden && r.H.CurrentBubbleReason() == co::BubbleReason::Manual);
    r.H.SetPort1({});
    g.Frames(35);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frame();
    r.H.SetPort1({});
    CHECK(r.H.State() == co::P2State::Active && g.M.W(p2Nd + co::kNoDamageTimerOffset) == 0U);

    // 3. Leash Rescue bubble -> pop does NOT grant 2s invuln blink!
    g.M.SV(g.Trans(p2), g.Pos(p1) + sc::Vec3{55.0F, 0.0F, 0.0F});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Hidden && r.H.CurrentBubbleReason() == co::BubbleReason::Rescue);
    g.Frames(35);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frame();
    r.H.SetPort1({});
    CHECK(r.H.State() == co::P2State::Active && g.M.W(p2Nd + co::kNoDamageTimerOffset) == 0U);

    // 4. P2 falls into DeathArea (lives=5): plays SePvFallDown under Luigi voice, deducts 1 life
    //    immediately (lives=4), shrinks Fire Luigi -> Small Luigi, hides for ~2.0s with no bubble,
    //    then spawns descending bubble high above P1, and popping grants 2.0s Death invuln blink!
    seLog.clear();
    g.SetLives(5);
    g.M.S(p2Fig, 2U); // Fire Luigi
    g.M.SV(g.Trans(p2), {0.0F, g.DeathY - 5.0F, 0.0F});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Hidden && g.Dead(p2));
    CHECK(g.Lives() == 4 && r.H.Stats().LivesCharged == 1U);
    CHECK(!seLog.empty() && std::get<0>(seLog[0]) == p2Se &&
          std::get<1>(seLog[0]) == "SePvFallDown");
    CHECK(g.M.W(p2Fig) == co::kFigureMini); // PlayerFigureDirector::update shrunk Luigi to Small!
    CHECK(r.H.HudSnapshot().BubbledPlayer == 0U && !r.H.HudSnapshot().BubblePosValid);
    g.Frames(61); // 2.0s elapsed -> bubble descends from high above P1!
    CHECK(r.H.HudSnapshot().BubbledPlayer == 2U && r.H.HudSnapshot().BubblePosValid);
    CHECK(r.H.BubblePos().y > g.Pos(p1).y + cfg.BubbleHoverHeight + 200.0F);
    g.Frames(35);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frame();
    r.H.SetPort1({});
    CHECK(r.H.State() == co::P2State::Active && g.M.W(p2Nd + co::kNoDamageTimerOffset) == 60U);
    g.Frame();
    CHECK(g.Lives() == 4); // no double charge!

    // 5. P1 falls into DeathArea while P2 is alive & lives=4: SePvFallDown under Mario voice,
    //    immediate life deduct (lives=3), shrinks Fire Mario -> Small Mario, 2.0s hide, descending bubble!
    seLog.clear();
    g.M.S(p1Fig, 2U); // Fire Mario
    g.M.SV(g.Trans(p1), {0.0F, g.DeathY - 5.0F, 0.0F});
    g.Frame();
    CHECK(r.H.Player1Bubbled() && g.Dead(p1) && g.Lives() == 3);
    CHECK(!seLog.empty() && std::get<0>(seLog[0]) == p1Se &&
          std::get<1>(seLog[0]) == "SePvFallDown" && std::get<2>(seLog[0]) == b.MarioVoiceFn);
    CHECK(g.M.W(p1Fig) == co::kFigureMini);
    CHECK(r.H.HudSnapshot().BubbledPlayer == 0U);
    g.Frames(61);
    CHECK(r.H.HudSnapshot().BubbledPlayer == 1U && r.H.HudSnapshot().BubblePosValid);
    g.Frames(35);
    g.HwBits = 0x1U;
    g.Frame();
    g.HwBits = 0U;
    CHECK(!r.H.Player1Bubbled() && g.M.W(p1Nd + co::kNoDamageTimerOffset) == 60U && g.Lives() == 3);

    // 6. P1 falls into pit when lives == 1: NOT intercepted (lets SM3DL run native death, zero softlock).
    g.SetLives(1);
    g.M.SV(g.Trans(p1), {0.0F, g.DeathY - 5.0F, 0.0F});
    g.Frame();
    CHECK(!r.H.Player1Bubbled() && !g.Dead(p1) && g.Lives() == 1);
    g.M.SV(g.Trans(p1), {0.0F, 0.0F, 0.0F});

    // 7. P2 falls into pit when lives == 1: deducts to 0, sits out, NO respawn bubble!
    g.M.SV(g.Trans(p2), {0.0F, g.DeathY - 5.0F, 0.0F});
    g.Frame();
    CHECK(g.Lives() == 0 && r.H.State() == co::P2State::Hidden && r.H.HudSnapshot().SitsOut);
    g.Frames(90);
    CHECK(r.H.HudSnapshot().BubbledPlayer == 0U && r.H.State() == co::P2State::Hidden && Clean(g));
}

// World Map P2 Partner Follow (CourseSelectPlayer clone):
// - Hook A spawns P2 on PlayerModel::appear from CourseSelectPlayer::init with opposite
//   brother flag, registers partner category on CourseSelectHeapResource (+0x18), places
//   P2 behind P1, and hides P2 if unjoined.
// - Hook B drives dynamic join/leave show/hide, trail following (NrvWait -> NrvMove,
//   direction tracking with deadband, >1200 teleport), cheer mirroring (DemoStageStart,
//   DemoStageEnd, Surprise), and pipe/mystery-box/change-player hiding.
// - Hook C removes the partner resource category and resets map state on dtor.
// - Savestate persistence retains MapP1, MapP2, MapCategoryAdded, MapFlags.
// - All 3 build families (EU/JP, NA, KOR/TW/CN) have full World Map hooks.
void TestWorldMapPartnerFollow(const co::CoopBuild& b) {
    CHECK(b.PlayerModelAppear.Slot != 0U && b.CourseSelectMove.Slot != 0U &&
          b.CourseSelectDtor.Slot != 0U && b.CourseSelectPlayerCtorPc != 0U);

    constexpr uint32_t kMapPlayerVt = 0x00100380U;
    constexpr uint32_t kFnMapModelAlive = 0x00100040U;
    constexpr uint32_t kFnMapModelDead = 0x00100044U;
    const uint32_t kPlayerModelVt = b.PlayerModelAppear.Slot - co::kPlayerModelAppearSlotOff;
    const uint32_t kCourseSelectVt = b.CourseSelectDtor.Slot - 0x08U;
    CHECK(kCourseSelectVt == b.CourseSelectMove.Slot - 0x18U);
    const uint32_t kNrvWait = b.CourseSelectNrvWait;
    const uint32_t kNrvMove = kNrvWait + 0x04U;
    const uint32_t kNrvActionLoop = kNrvWait + 0x0CU;
    const uint32_t kNrvActionOnce = kNrvWait + 0x10U;

    auto writeGuestString = [](Guest& g, uint32_t addr, const char* s) {
        const std::size_t len = std::strlen(s);
        for (std::size_t off = 0U; off <= len; off += 4U) {
            uint32_t word = 0U;
            for (std::size_t i = 0U; i < 4U && (off + i) < len; ++i) {
                word |= static_cast<uint32_t>(static_cast<uint8_t>(s[off + i])) << (8U * i);
            }
            g.M.S(addr + static_cast<uint32_t>(off), word);
        }
    };

    struct MapEnv {
        uint32_t SceneResHeap = 0x11110000U;
        uint32_t CourseSelectResHeap = 0x22220000U;
        uint32_t WaitActionDefault = 0U;
        uint32_t StrDemoStageStart = 0U;
        uint32_t StrDemoStageEnd = 0U;
        uint32_t StrSurprise = 0U;
        uint32_t StrDemoDokan = 0U;
        uint32_t StrDemoDokanWorld = 0U;
        uint32_t StrDemoMysteryBox = 0U;
        uint32_t StrDemoChangePlayer = 0U;
        uint32_t MapScene = 0U;
        uint32_t InitInfo = 0U;
        uint32_t AppearCalls = 0U;
        uint32_t AliveCalls = 0U;
        uint32_t DeadCalls = 0U;
        uint32_t AddCatCalls = 0U;
        uint32_t RemoveCatCalls = 0U;
        uint32_t LastAddStr = 0U;
        uint32_t LastAddMax = 0U;
        uint32_t LastAddHeap = 0U;
        uint32_t LastRemoveStr = 0U;
        uint32_t MapUpdateCalls = 0U;
        uint32_t LastUpdatedMapPlayer = 0U;
        uint32_t SceneMoveCalls = 0U;
        uint32_t SceneDtorCalls = 0U;
        std::vector<std::pair<uint32_t, uint32_t>> InitLuigiSeen;
        std::vector<std::pair<uint32_t, uint32_t>> SetNerveLog;
    };

    auto wireWorldMap = [&](Guest& g, MapEnv& env) {
        g.NewSceneHeap();
        g.CurrentHeap = g.SceneHeap;
        const uint32_t hhPtr = g.Alloc(8U);
        const uint32_t hh = g.Alloc(0x28U);
        g.M.S(g.App + co::kAppHeapHolder, hhPtr);
        g.M.S(hhPtr, hh);
        g.M.S(hh + co::kHeapHolderSceneResource, env.SceneResHeap);
        g.M.S(hh + co::kHeapHolderCourseSelectResource, env.CourseSelectResHeap);

        g.M.S(kPlayerModelVt + co::kLiveActorMakeAliveOff, kFnMapModelAlive);
        g.M.S(kPlayerModelVt + co::kLiveActorMakeDeadOff, kFnMapModelDead);

        env.WaitActionDefault = g.Alloc(24U);
        writeGuestString(g, env.WaitActionDefault, "WaitCourseSelect");
        env.StrDemoStageStart = g.Alloc(24U);
        writeGuestString(g, env.StrDemoStageStart, "DemoStageStart");
        env.StrDemoStageEnd = g.Alloc(24U);
        writeGuestString(g, env.StrDemoStageEnd, "DemoStageEnd");
        env.StrSurprise = g.Alloc(16U);
        writeGuestString(g, env.StrSurprise, "Surprise");
        // Put DemoDokan at an unaligned (+1) offset to test byte-accurate C-string reading.
        const uint32_t dokanBuf = g.Alloc(32U);
        env.StrDemoDokan = dokanBuf + 1U;
        g.M.S(dokanBuf, 0x6D654458U);       // 'X','D','e','m'
        g.M.S(dokanBuf + 4U, 0x6B6F446FU);  // 'o','D','o','k'
        g.M.S(dokanBuf + 8U, 0x00006E61U);  // 'a','n','\0'
        env.StrDemoDokanWorld = g.Alloc(32U);
        writeGuestString(g, env.StrDemoDokanWorld, "DemoDokanToWorldIn");
        env.StrDemoMysteryBox = g.Alloc(32U);
        writeGuestString(g, env.StrDemoMysteryBox, "DemoMysteryBoxIn");
        env.StrDemoChangePlayer = g.Alloc(32U);
        writeGuestString(g, env.StrDemoChangePlayer, "DemoChangePlayer");

        env.MapScene = g.SceneAlloc(0x60U);
        g.M.S(env.MapScene, kCourseSelectVt);
        g.M.S(env.MapScene + co::kCourseSelectSceneLiveOffset, 1U);
        env.InitInfo = g.SceneAlloc(0x40U);

        g.Def(b.PlayerModelAppear.Original, [&] {
            ++env.AppearCalls;
            const uint32_t mdl = g.Cpu[0];
            g.M.S(mdl + co::kActorDeadFlag, g.M.W(mdl + co::kActorDeadFlag) & ~0xFFU);
            return 0U;
        });
        g.Def(kFnMapModelAlive, [&] {
            ++env.AliveCalls;
            const uint32_t mdl = g.Cpu[0];
            g.M.S(mdl + co::kActorDeadFlag, g.M.W(mdl + co::kActorDeadFlag) & ~0xFFU);
            return 0U;
        });
        g.Def(kFnMapModelDead, [&] {
            ++env.DeadCalls;
            const uint32_t mdl = g.Cpu[0];
            g.M.S(mdl + co::kActorDeadFlag, (g.M.W(mdl + co::kActorDeadFlag) & ~0xFFU) | 1U);
            return 0U;
        });
        g.Def(b.AddResourceCategoryPc, [&] {
            ++env.AddCatCalls;
            CHECK(g.M.W(g.Cpu[0]) == b.SafeStringVtable);
            env.LastAddStr = g.M.W(g.Cpu[0] + 4U);
            env.LastAddMax = g.Cpu[1];
            env.LastAddHeap = g.Cpu[2];
            return 0U;
        });
        g.Def(b.RemoveResourceCategoryPc, [&] {
            ++env.RemoveCatCalls;
            CHECK(g.M.W(g.Cpu[0]) == b.SafeStringVtable);
            env.LastRemoveStr = g.M.W(g.Cpu[0] + 4U);
            return 0U;
        });
        g.Def(b.CourseSelectPlayerCtorPc, [&] {
            const uint32_t self = g.Cpu[0];
            CHECK(g.Cpu[1] == b.MarioCategoryStr);
            CHECK(g.Cpu[3] == 800U);
            g.M.S(self, kMapPlayerVt);
            const uint32_t nk = g.SceneAlloc(0x10U);
            g.M.S(nk, self);
            g.M.S(nk + co::kKeeperNerve, kNrvWait);
            g.M.S(nk + co::kKeeperNextNerve, 0U);
            g.M.S(self + 4U, nk);
            g.M.S(self + co::kMapCurNode, g.Cpu[2]);
            g.M.S(self + co::kMapMoveStep, 0U);
            g.M.S(self + co::kMapWaitAction, env.WaitActionDefault);
            g.M.S(self + co::kMapSpecAction, 0U);
            g.M.S(self + co::kMapFastMove, 0U);
            return self;
        });
        g.Def(b.CourseSelectPlayerInitPc, [&] {
            const uint32_t self = g.Cpu[0];
            const uint32_t info = g.Cpu[1];
            const uint32_t luigi = g.M.W(g.Save + co::kSaveLuigiFlag) & 0xFFU;
            env.InitLuigiSeen.emplace_back(self, luigi);
            const uint32_t mdl = g.SceneAlloc(0x60U);
            g.M.S(mdl, kPlayerModelVt);
            const uint32_t pose = g.SceneAlloc(0x20U);
            g.M.S(mdl + co::kActorPoseKeeper, pose);
            const float startX = static_cast<float>(static_cast<int32_t>(g.M.W(self + co::kMapCurNode))) * 800.0F;
            g.M.SV(pose + co::kPoseTrans, {startX, 0.0F, 0.0F});
            g.M.S(self + co::kMapPlayerModel, mdl);
            const uint32_t prevR4 = g.Cpu[4];
            const uint32_t prevR6 = g.Cpu[6];
            g.Cpu[4] = self;
            g.Cpu[6] = info;
            g.CallVirtual(mdl, co::kPlayerModelAppearSlotOff, {}, b.CourseSelectAppearReturnPc);
            g.Cpu[4] = prevR4;
            g.Cpu[6] = prevR6;
            const uint32_t nk = g.M.W(self + 4U);
            g.M.S(nk + co::kKeeperNerve, kNrvWait);
            g.M.S(nk + co::kKeeperNextNerve, 0U);
            return 0U;
        });
        g.Def(b.SetNervePc, [&] {
            const uint32_t self = g.Cpu[0];
            const uint32_t nrv = g.Cpu[1];
            env.SetNerveLog.emplace_back(self, nrv);
            const uint32_t nk = g.M.W(self + 4U);
            g.M.S(nk + co::kKeeperNextNerve, nrv);
            return 0U;
        });
        g.Def(b.CourseSelectPlayerUpdatePc, [&] {
            const uint32_t self = g.Cpu[0];
            ++env.MapUpdateCalls;
            env.LastUpdatedMapPlayer = self;
            const uint32_t nk = g.M.W(self + 4U);
            const uint32_t nextNrv = g.M.W(nk + co::kKeeperNextNerve);
            if (nextNrv != 0U) {
                g.M.S(nk + co::kKeeperNerve, nextNrv);
                g.M.S(nk + co::kKeeperNextNerve, 0U);
            }
            if (g.M.W(nk + co::kKeeperNerve) == kNrvMove) {
                const uint32_t mdl = g.M.W(self + co::kMapPlayerModel);
                const sc::Vec3 target = g.M.V(self + co::kMapTargetPos);
                g.M.SV(g.Trans(mdl), target);
                g.M.S(nk + co::kKeeperNerve, kNrvWait);
            }
            return 0U;
        });
        g.Def(b.CourseSelectMove.Original, [&] {
            CHECK(g.Cpu[0] == env.MapScene);
            ++env.SceneMoveCalls;
            return 0U;
        });
        g.Def(b.CourseSelectDtor.Original, [&] {
            CHECK(g.Cpu[0] == env.MapScene);
            ++env.SceneDtorCalls;
            return 0U;
        });
    };

    auto spawnMapP1 = [&](Guest& g, MapEnv& env, uint32_t nodeIdx) -> uint32_t {
        const uint32_t p1 = g.CallGuest(b.OperatorNewHeapPc, {co::kCourseSelectPlayerSize});
        g.CallGuest(b.CourseSelectPlayerCtorPc, {p1, b.MarioCategoryStr, nodeIdx, 800U});
        g.M.S(env.MapScene + co::kCourseSelectScenePlayerOffset, p1);
        g.CallGuest(b.CourseSelectPlayerInitPc, {p1, env.InitInfo});
        return p1;
    };

    // 1. Spawn Mario P1 -> Luigi P2 (joined), trail follow, cheer mirror, demo hide, teardown.
    {
        Rig r(b);
        Guest& g = r.G;
        MapEnv env;
        wireWorldMap(g, env);
        g.M.S(g.Save + co::kSaveLuigiFlag, 0x11223300U); // Mario P1
        r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});

        const uint32_t p1 = spawnMapP1(g, env, 2U);
        const uint32_t p2 = r.H.MapPlayer2();
        CHECK(p2 != 0U && p2 != p1 && r.H.MapPlayer1() == p1 && r.H.MapPlayer2Visible());
        CHECK(env.AppearCalls == 2U); // P1 + P2, zero recursion
        CHECK(env.InitLuigiSeen.size() == 2U && env.InitLuigiSeen[0] == std::make_pair(p1, 0U) &&
              env.InitLuigiSeen[1] == std::make_pair(p2, 1U));
        CHECK(g.M.W(g.Save + co::kSaveLuigiFlag) == 0x11223300U); // restored intact
        CHECK(env.AddCatCalls == 1U && env.LastAddStr == b.LuigiCategoryStr &&
              env.LastAddMax == 24U && env.LastAddHeap == env.CourseSelectResHeap);
        CHECK(r.H.MapCategoryAdded() == b.LuigiCategoryStr);
        const uint32_t p1Model = g.M.W(p1 + co::kMapPlayerModel);
        const uint32_t p2Model = g.M.W(p2 + co::kMapPlayerModel);
        CHECK(!g.Dead(p2Model) && Near(g.Pos(p2Model), {1514.0F, 0.0F, 0.0F}));

        // Stray PlayerModel::appear from a different caller passes straight through.
        g.CallVirtual(p1Model, co::kPlayerModelAppearSlotOff, {}, 0x00109999U);
        CHECK(env.AppearCalls == 3U && r.H.MapPlayer2() == p2 && env.AddCatCalls == 1U);

        // Trail follow right on non-zero rail Z: copies exact p1Pos.z and 86u standing offset.
        g.M.SV(g.Trans(p1Model), {1720.0F, 0.0F, 35.0F});
        g.M.S(p1 + co::kMapFastMove, 1U);
        const uint32_t customWait = g.Alloc(16U);
        g.M.S(p1 + co::kMapWaitAction, customWait);
        g.M.S(p2 + co::kMapMoveStep, 99U);
        g.CallVirtual(env.MapScene, 0x18U, {});
        CHECK(env.SceneMoveCalls == 1U && env.MapUpdateCalls == 1U && env.LastUpdatedMapPlayer == p2);
        CHECK(Near(g.M.V(p2 + co::kMapTargetPos), {1634.0F, 0.0F, 35.0F}));
        CHECK((g.M.W(p2 + co::kMapFastMove) & 0xFFU) == 1U &&
              g.M.W(p2 + co::kMapWaitAction) == customWait);
        CHECK(g.M.W(p2 + co::kMapMoveStep) == 0U);
        CHECK(env.SetNerveLog.size() == 1U && env.SetNerveLog[0] == std::make_pair(p2, kNrvMove));
        CHECK(Near(g.Pos(p2Model), {1634.0F, 0.0F, 35.0F}));

        // Running follow offset tightens to 62u while P1 is in NrvMove!
        const uint32_t p1NkMove = g.M.W(p1 + 4U);
        g.M.S(p1NkMove + co::kKeeperNerve, kNrvMove);
        g.M.SV(g.Trans(p1Model), {1740.0F, 0.0F, 35.0F});
        g.CallVirtual(env.MapScene, 0x18U, {});
        CHECK(Near(g.M.V(p2 + co::kMapTargetPos), {1678.0F, 0.0F, 35.0F}));
        g.M.S(p1NkMove + co::kKeeperNerve, kNrvWait);

        // Trail follow left: move P1 by -170 (normal walk <= 200) -> mMapDirX flips to -1.0F (target = p1.x + 86).
        g.M.SV(g.Trans(p1Model), {1570.0F, 0.0F, 35.0F});
        g.CallVirtual(env.MapScene, 0x18U, {});
        CHECK(Near(g.M.V(p2 + co::kMapTargetPos), {1656.0F, 0.0F, 35.0F}));
        // Move P1 further left (-180) -> triggers NrvMove to p1.x + 86.
        g.M.SV(g.Trans(p1Model), {1390.0F, 0.0F, 35.0F});
        g.CallVirtual(env.MapScene, 0x18U, {});
        CHECK(Near(g.M.V(p2 + co::kMapTargetPos), {1476.0F, 0.0F, 35.0F}));
        CHECK(env.SetNerveLog.size() >= 2U && env.SetNerveLog.back() == std::make_pair(p2, kNrvMove));

        // Deadband check (dx = +1.0F <= 2.0F): keeps mMapDirX = -1.0F.
        g.M.SV(g.Trans(p1Model), {1391.0F, 0.0F, 35.0F});
        g.CallVirtual(env.MapScene, 0x18U, {});
        CHECK(Near(g.M.V(p2 + co::kMapTargetPos), {1477.0F, 0.0F, 35.0F}));

        // World transition jump (|dx| > 200, e.g. W2->W3 reset to x=4000 or x=0):
        // snaps mMapDirX back to +1.0F and snaps P2 directly behind P1 on p1Pos.z (no backward walk!).
        const std::size_t nrvCountBeforeWarp = env.SetNerveLog.size();
        g.M.SV(g.Trans(p1Model), {4000.0F, 25.0F, 12.0F});
        g.CallVirtual(env.MapScene, 0x18U, {});
        CHECK(Near(g.Pos(p2Model), {3914.0F, 25.0F, 12.0F}));
        CHECK(env.SetNerveLog.size() == nrvCountBeforeWarp); // teleported directly, no NrvMove
        // Negative world-switch jump (W2 x=4000 -> W3 x=0): resets mMapDirX = +1.0F (target = -86, NOT +86!).
        g.M.SV(g.Trans(p1Model), {0.0F, 10.0F, 0.0F});
        g.CallVirtual(env.MapScene, 0x18U, {});
        CHECK(Near(g.Pos(p2Model), {-86.0F, 10.0F, 0.0F}));
        CHECK(env.SetNerveLog.size() == nrvCountBeforeWarp);

        // Course entry hide: NrvHide (nrvWait + 0x20) AND p1Model dead flag immediately hide P2!
        const uint32_t p1Nk = g.M.W(p1 + 4U);
        {
            const uint32_t deadBefore = env.DeadCalls;
            g.M.S(p1Nk + co::kKeeperNerve, kNrvWait + 0x20U);
            g.CallVirtual(env.MapScene, 0x18U, {});
            CHECK(g.Dead(p2Model) && !r.H.MapPlayer2Visible() && env.DeadCalls == deadBefore + 1U);
            g.M.S(p1Nk + co::kKeeperNerve, kNrvWait);
            g.CallVirtual(env.MapScene, 0x18U, {});
            CHECK(!g.Dead(p2Model) && r.H.MapPlayer2Visible());
            // Also p1Model dead flag alone hides P2 immediately.
            g.M.S(p1Model + co::kActorDeadFlag, 1U);
            g.CallVirtual(env.MapScene, 0x18U, {});
            CHECK(g.Dead(p2Model) && !r.H.MapPlayer2Visible());
            g.M.S(p1Model + co::kActorDeadFlag, 0U);
            g.CallVirtual(env.MapScene, 0x18U, {});
            CHECK(!g.Dead(p2Model) && r.H.MapPlayer2Visible());
        }

        // Cheer mirroring: DemoStageStart (NrvActionOnce), no redundant re-trigger on next frame.
        g.M.S(p1Nk + co::kKeeperNerve, kNrvActionOnce);
        g.M.S(p1 + co::kMapSpecAction, env.StrDemoStageStart);
        g.CallVirtual(env.MapScene, 0x18U, {});
        CHECK(g.M.W(p2 + co::kMapSpecAction) == env.StrDemoStageStart);
        CHECK(env.SetNerveLog.size() == nrvCountBeforeWarp + 1U &&
              env.SetNerveLog.back() == std::make_pair(p2, kNrvActionOnce));
        g.CallVirtual(env.MapScene, 0x18U, {});
        CHECK(env.SetNerveLog.size() == nrvCountBeforeWarp + 1U); // already in NrvActionOnce

        // DemoStageEnd (NrvActionLoop) and Surprise (NrvActionOnce).
        g.M.S(p1Nk + co::kKeeperNerve, kNrvActionLoop);
        g.M.S(p1 + co::kMapSpecAction, env.StrDemoStageEnd);
        g.CallVirtual(env.MapScene, 0x18U, {});
        CHECK(g.M.W(p2 + co::kMapSpecAction) == env.StrDemoStageEnd &&
              env.SetNerveLog.back() == std::make_pair(p2, kNrvActionLoop));

        g.M.S(p1Nk + co::kKeeperNerve, kNrvActionOnce);
        g.M.S(p1 + co::kMapSpecAction, env.StrSurprise);
        g.CallVirtual(env.MapScene, 0x18U, {});
        CHECK(g.M.W(p2 + co::kMapSpecAction) == env.StrSurprise &&
              env.SetNerveLog.back() == std::make_pair(p2, kNrvActionOnce));

        // Hide demos: DemoDokan (unaligned C-string!), DemoDokanToWorldIn, DemoMysteryBoxIn, DemoChangePlayer.
        for (uint32_t hideStr : {env.StrDemoDokan, env.StrDemoDokanWorld,
                                 env.StrDemoMysteryBox, env.StrDemoChangePlayer}) {
            const uint32_t deadBefore = env.DeadCalls;
            const uint32_t aliveBefore = env.AliveCalls;
            g.M.S(p1Nk + co::kKeeperNerve, kNrvActionOnce);
            g.M.S(p1 + co::kMapSpecAction, hideStr);
            g.CallVirtual(env.MapScene, 0x18U, {});
            CHECK(g.Dead(p2Model) && !r.H.MapPlayer2Visible() && env.DeadCalls == deadBefore + 1U);
            // Second frame in same hide demo stays hidden without flapping.
            g.CallVirtual(env.MapScene, 0x18U, {});
            CHECK(g.Dead(p2Model) && !r.H.MapPlayer2Visible() && env.AliveCalls == aliveBefore);
            // Leaving demo nerve brings P2 back cleanly behind P1.
            g.M.S(p1Nk + co::kKeeperNerve, kNrvWait);
            g.M.S(p1 + co::kMapSpecAction, 0U);
            g.CallVirtual(env.MapScene, 0x18U, {});
            CHECK(!g.Dead(p2Model) && r.H.MapPlayer2Visible() && env.AliveCalls == aliveBefore + 1U);
        }

        // Teardown removes Luigi category, clears map state, and tail-calls original dtor.
        g.CallVirtual(env.MapScene, 0x08U, {});
        CHECK(env.RemoveCatCalls == 1U && env.LastRemoveStr == b.LuigiCategoryStr);
        CHECK(env.SceneDtorCalls == 1U && r.H.MapPlayer1() == 0U && r.H.MapPlayer2() == 0U &&
              r.H.MapCategoryAdded() == 0U && !r.H.MapPlayer2Visible() && Clean(g));
    }

    // 2. Luigi P1 -> Mario P2, spawn unjoined -> dynamic join/leave, savestate persistence, and disable-on-map.
    {
        Rig r(b);
        Guest& g = r.G;
        MapEnv env;
        wireWorldMap(g, env);
        g.M.S(g.Save + co::kSaveLuigiFlag, 0x44556601U); // Luigi P1
        r.H.SetPort1({0U, 0.0F, 0.0F, false, false, false}); // P2 not joined yet

        const uint32_t p1 = spawnMapP1(g, env, 3U);
        const uint32_t p2 = r.H.MapPlayer2();
        const uint32_t p1Model = g.M.W(p1 + co::kMapPlayerModel);
        const uint32_t p2Model = g.M.W(p2 + co::kMapPlayerModel);
        CHECK(p2 != 0U && !r.H.MapPlayer2Visible() && g.Dead(p2Model) && env.DeadCalls == 1U);
        CHECK(env.InitLuigiSeen.size() == 2U && env.InitLuigiSeen[0] == std::make_pair(p1, 1U) &&
              env.InitLuigiSeen[1] == std::make_pair(p2, 0U));
        CHECK(g.M.W(g.Save + co::kSaveLuigiFlag) == 0x44556601U);
        CHECK(env.AddCatCalls == 1U && env.LastAddStr == b.MarioCategoryStr &&
              env.LastAddHeap == env.CourseSelectResHeap);

        // Live flag == 0 skips Hook B completely.
        g.M.S(env.MapScene + co::kCourseSelectSceneLiveOffset, 0U);
        r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
        g.CallVirtual(env.MapScene, 0x18U, {});
        CHECK(!r.H.MapPlayer2Visible() && env.MapUpdateCalls == 0U && env.SceneMoveCalls == 1U);

        // Live flag == 1 with P2 joined shows P2 snapped behind P1 on p1Pos.z!
        g.M.S(env.MapScene + co::kCourseSelectSceneLiveOffset, 1U);
        g.M.SV(g.Trans(p1Model), {2600.0F, 12.0F, 18.0F});
        g.CallVirtual(env.MapScene, 0x18U, {});
        CHECK(r.H.MapPlayer2Visible() && !g.Dead(p2Model) && env.AliveCalls == 1U);
        CHECK(Near(g.Pos(p2Model), {2514.0F, 12.0F, 18.0F}) && env.MapUpdateCalls == 1U);

        // Savestate persistence on World Map: save and restore into a fresh engine!
        const co::PersistBlock saved = r.H.SaveState();
        CHECK(saved.MapP1 == p1 && saved.MapP2 == p2 &&
              saved.MapCategoryAdded == b.MarioCategoryStr && (saved.MapFlags & 1U) == 1U);

        // Invalid map blocks are rejected safely.
        co::PersistBlock badCat = saved;
        badCat.MapCategoryAdded = 0xDEADBEEFU;
        r.H.NoteStateRestored(g.M, &badCat);
        CHECK(r.H.Stats().RestoreRejected == 1U && r.H.MapPlayer2() == 0U);

        co::PersistBlock badVtable = saved;
        badVtable.MapP2 = env.InitInfo; // wrong vtable (0)
        r.H.NoteStateRestored(g.M, &badVtable);
        CHECK(r.H.Stats().RestoreRejected == 2U && r.H.MapPlayer2() == 0U);

        // Valid restore preserves follower & teardown state!
        r.H.NoteStateRestored(g.M, &saved);
        CHECK(r.H.Stats().RestoreRejected == 2U && r.H.MapPlayer1() == p1 &&
              r.H.MapPlayer2() == p2 && r.H.MapCategoryAdded() == b.MarioCategoryStr &&
              r.H.MapPlayer2Visible());

        // Dynamic leave hides P2; disabling co-op keeps hooks until dtor, then uninstalls cleanly.
        r.H.SetPort1({0U, 0.0F, 0.0F, false, false, false});
        g.CallVirtual(env.MapScene, 0x18U, {});
        CHECK(!r.H.MapPlayer2Visible() && g.Dead(p2Model) && env.DeadCalls == 2U);
        r.H.SetEnabled(false);
        r.H.Update(g.M);
        CHECK(r.H.Installed()); // kept until dtor removes Mario resource category
        g.CallVirtual(env.MapScene, 0x08U, {});
        CHECK(env.RemoveCatCalls == 1U && env.LastRemoveStr == b.MarioCategoryStr);
        r.H.Update(g.M);
        CHECK(!r.H.Installed() && r.H.MapPlayer2() == 0U && Clean(g));
    }
}

// Polish pass: Vertical leash (MaxVerticalSep) + time-based P1 pipe bind leadership (3.5s at 60 Hz).
void TestVerticalLeashAndPipeBindLead(const co::CoopBuild& b) {
    // 1. Vertical separation > MaxVerticalSep (520u) bubbles the lower player immediately
    //    instead of dragging the shared camera downward!
    {
        co::HookConfig cfg{};
        cfg.GameStepSeconds = 1.0F / 30.0F;
        cfg.MaxVerticalSep = 520.0F;
        Rig r(b, cfg);
        Guest& g = r.G;
        g.DeathY = -2000.0F;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        g.M.SV(g.Trans(p1), {0.0F, 600.0F, 0.0F});
        g.M.SV(g.Trans(p2), {60.0F, 20.0F, 0.0F}); // dy = 580 > 520, P2 is lower
        g.Frame();
        CHECK(r.H.State() == co::P2State::Hidden && r.H.CurrentBubbleReason() == co::BubbleReason::Rescue);
        CHECK(r.H.Stats().Warped == 0U && !r.H.Player1Bubbled());
        // Pop P2 back out, then drop P1 580 units below P2 -> P1 bubbles!
        g.Frames(35);
        r.H.SetPort1({0x1U, 0.0F, 0.0F});
        g.Frame();
        r.H.SetPort1({});
        CHECK(r.H.State() == co::P2State::Active);
        g.M.SV(g.Trans(p1), {0.0F, 20.0F, 0.0F});
        g.M.SV(g.Trans(p2), {60.0F, 600.0F, 0.0F});
        g.Frame();
        CHECK(r.H.Player1Bubbled() && r.H.CurrentBubbleReason() == co::BubbleReason::Rescue && Clean(g));
    }
    // 2. Time-based P1 pipe bind leadership (3.5s at Enhanced 60 Hz):
    //    While p1Bound != 0, P1 NEVER bubbles even when P2 runs far ahead;
    //    and for 3.5s (~210 frames at 60 Hz) AFTER exiting the pipe, P1 keeps camera lead.
    {
        co::HookConfig cfg = ModelConfig();
        cfg.GameStepSeconds = 1.0F / 60.0F;
        cfg.P1WarpLeadSeconds = 3.5F;
        cfg.P1WarpLeadSteps = 0U;
        Rig r(b, cfg);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        const uint32_t p1BindSensor = g.SceneAlloc(0x10U);
        g.M.S(p1 + co::kPlayerBindRecvSensor, p1BindSensor); // P1 actively inside pipe (+0x8C)!
        r.H.SetPort1({0U, 1.0F, 0.0F});
        g.M.SV(g.Trans(p2), g.Pos(p1) + sc::Vec3{60.0F, 0.0F, 0.0F});
        g.Frames(120); // 2.0s at 60 Hz while still bound: P1 never bounces back!
        CHECK(!r.H.Player1Bubbled() && !g.Dead(p1));
        // P1 exits pipe -> SM3DW bring-along snaps active P2 cleanly beside P1 (not trapped in bubble)!
        g.M.S(p1 + co::kPlayerBindRecvSensor, 0U);
        g.Frames(2);
        CHECK(!r.H.Player1Bubbled() && r.H.State() == co::P2State::Active &&
              r.H.Stats().Warped == 1U && std::fabs(g.Pos(p2).x - g.Pos(p1).x) < 5.0F);
        // For > 180 frames at 60 Hz (3.0s < 3.5s) P1 STILL leads (cannot be bubbled!).
        g.Frames(70);
        g.M.SV(g.Trans(p2), g.Pos(p1) + sc::Vec3{60.0F, 0.0F, 0.0F});
        g.Frame();
        CHECK(!r.H.Player1Bubbled() && r.H.State() == co::P2State::Hidden && Clean(g));
    }
}

// Polish pass: TreeAChild climbing, Dokan sensor-host/touch filtering, and P2 Telescope + camera bypass.
void TestTreeAChildTelescopeAndPipeFilter(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p1 = g.P1;
    const uint32_t p2 = r.H.Player2();
    const uint32_t shadow = r.H.Shadow();
    const uint32_t p2Binder = g.SceneAlloc(0x20U);
    const uint32_t p1Binder = g.SceneAlloc(0x20U);

    // 1. TreeAChild::update (+0x18) and TreeA::calcAnim (+0x20) scope to P2 when P2 climbs TreeA.
    const uint32_t tree = g.SceneAlloc(0x80U);
    g.M.S(tree, b.TreeAMove.Slot - co::kVtMovement);
    const uint32_t treeChild = g.SceneAlloc(0x40U);
    g.M.S(treeChild, b.TreeAChildUpdate.Slot - co::kVtTreeAChildUpdate);
    g.M.S(tree + co::kTreeAChild, treeChild);
    g.M.S(p2 + co::kPlayerBinder, p2Binder);
    g.M.S(treeChild + co::kTreeAChildBinder, p2Binder);

    g.CallVirtual(treeChild, co::kVtTreeAChildUpdate, {});
    CHECK(g.LastClimbPad == shadow && g.LastClimbPlayer == p2 &&
          g.LastClimbVoiceFn == b.LuigiVoiceFn && r.H.Scope().Depth() == 0U);
    g.CallVirtual(tree, co::kVtCalcAnim, {});
    CHECK(g.LastClimbPad == shadow && g.LastClimbPlayer == p2 && r.H.Scope().Depth() == 0U);

    // When P1 climbs TreeA instead, TreeAChild & TreeA::calcAnim stay in P1's world.
    g.M.S(treeChild + co::kTreeAChildBinder, p1Binder);
    g.CallVirtual(treeChild, co::kVtTreeAChildUpdate, {});
    CHECK(g.LastClimbPad == g.Real && g.LastClimbPlayer == p1);

    // 2. GrabFilter sensor-host identification (r[2] + 0x28 == mP2) + floor/wall/dokan-ask msgs (27/29/54)
    //    blocked even outside ScopeP2 on GyroLauncher, while P1's sensor passes through cleanly.
    const uint32_t launcher = g.MakeObject(b.GrabFilter[3].Slot);
    const uint32_t p2Sensor = g.SceneAlloc(0x40U);
    const uint32_t p1Sensor = g.SceneAlloc(0x40U);
    g.M.S(p2Sensor + co::kSensorHostActor, p2);
    g.M.S(p1Sensor + co::kSensorHostActor, p1);
    const uint64_t filteredBefore = r.H.Stats().GrabsFiltered;
    for (uint32_t msg : {co::kMsgPlayerFloorTouch, co::kMsgPlayerWallTouch, co::kMsgPlayerDokanAsk,
                         co::kGrabAskMessageId, co::kGrabMessageId}) {
        CHECK(g.CallVirtual(launcher, co::kVtReceiveMsg, {msg, p2Sensor, launcher}) == 0U);
    }
    CHECK(r.H.Stats().GrabsFiltered == filteredBefore + 5U && g.M.W(launcher + kObjMsgs) == 0U);
    CHECK(g.CallVirtual(launcher, co::kVtReceiveMsg, {co::kGrabMessageId, p1Sensor, launcher}) == 1U);
    CHECK(g.M.W(launcher + kObjBound) == p1 && g.M.W(launcher + kObjMsgs) == 1U);

    // 3. Telescope: NOT in GrabFilter, movement + calcAnim scoped to P2 when P2 binds it,
    //    and OnV6 bypasses SharedCamera for EITHER player while Telescope is active!
    const uint32_t telescope = g.SceneAlloc(0x80U);
    g.M.S(telescope, b.TelescopeMove.Slot - co::kVtMovement);
    g.M.S(telescope + co::kTelescopeBinder, p2Binder);
    g.CallVirtual(telescope, co::kVtMovement, {});
    CHECK(g.LastClimbPad == shadow && g.LastClimbPlayer == p2 && r.H.Scope().Depth() == 0U);
    g.CallVirtual(telescope, co::kVtCalcAnim, {});
    CHECK(g.LastClimbPad == shadow && g.LastClimbPlayer == p2 && r.H.Scope().Depth() == 0U);

    // With Telescope active, SharedCamera is bypassed even when P1 & P2 are far apart.
    g.M.SV(g.Trans(p1), {0.0F, 0.0F, 0.0F});
    g.M.SV(g.Trans(p2), {24.0F, 0.0F, 0.0F});
    g.Frame();
    CHECK(Near(g.M.V(g.MainCam + co::kLookAtAt), {0.0F, 0.0F, 0.0F}, 0.01F));
    CHECK(Near(g.M.V(g.MainCam + co::kLookAtPos), {0.0F, 5.0F, 20.0F}, 0.01F));

    // P1 using binoculars also bypasses SharedCamera cleanly; exiting resumes framing.
    g.M.S(telescope + co::kTelescopeBinder, p1Binder);
    g.CallVirtual(telescope, co::kVtMovement, {});
    CHECK(g.LastClimbPad == g.Real && g.LastClimbPlayer == p1);
    g.Frame();
    CHECK(Near(g.M.V(g.MainCam + co::kLookAtAt), {0.0F, 0.0F, 0.0F}, 0.01F));
    g.M.S(telescope + co::kTelescopeBinder, 0U);
    g.CallVirtual(telescope, co::kVtMovement, {});
    g.Frames(30);
    CHECK(g.M.V(g.MainCam + co::kLookAtAt).x > 5.0F && Clean(g));
}

// Polish pass: Flip-Swap Panel isJump hook, P2-only stage triggers when P1 is bubbled,
// and KillerGenerator (3-Airship Cannons) nearest active player targeting.
void TestFlipSwapStageTriggersAndCannons(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p1 = g.P1;
    const uint32_t p2 = r.H.Player2();

    // Wire PlayerStateObject real vtable (with StateIsJump slot) + jump sub-objects.
    const uint32_t stateVt = b.StateIsJump.Slot - co::kStateIsJumpSlot;
    g.M.S(stateVt + co::kStateIsDeadSlot, kFnIsDead);
    const uint32_t p1State = g.M.W(p1 + co::kPlayerStateObject);
    const uint32_t p2State = g.M.W(p2 + co::kPlayerStateObject);
    const uint32_t p1Sub = g.SceneAlloc(0x80U);
    const uint32_t p2Sub = g.SceneAlloc(0x80U);
    g.M.S(p1State, stateVt);
    g.M.S(p2State, stateVt);
    g.M.S(p1State + co::kStateIsJumpSub, p1Sub);
    g.M.S(p2State + co::kStateIsJumpSub, p2Sub);

    // 1. Neither jumping -> isJump(p1State) == 0; P2 jumps -> isJump(p1State) == 1!
    CHECK(g.CallVirtual(p1State, co::kStateIsJumpSlot, {}) == 0U);
    g.M.S(p2State + co::kStateIsJumpFlag1, 1U);
    g.M.S(p2Sub + co::kStateIsJumpFlag2, 1U);
    CHECK(g.CallVirtual(p1State, co::kStateIsJumpSlot, {}) == 1U);
    g.M.S(p2Sub + co::kStateIsJumpFlag2, 0U);
    CHECK(g.CallVirtual(p1State, co::kStateIsJumpSlot, {}) == 0U);

    // 2. KillerGeneratorMove (3-Airship Cannons): targets closer active player!
    const uint32_t cannon = g.SceneAlloc(0x80U);
    g.M.S(cannon, b.KillerGeneratorMove.Slot - co::kVtMovement);
    const uint32_t cannonPose = g.SceneAlloc(0x40U);
    g.M.S(cannon + co::kActorPoseKeeper, cannonPose);
    g.M.SV(cannonPose + co::kPoseTrans, {500.0F, 0.0F, 0.0F});
    g.M.SV(g.Trans(p1), {0.0F, 0.0F, 0.0F});
    g.M.SV(g.Trans(p2), {480.0F, 0.0F, 0.0F}); // P2 much closer to cannon
    g.CallVirtual(cannon, co::kVtMovement, {});
    CHECK(g.LastClimbPlayer == p2 && g.M.W(g.App + co::kAppPlayerActor) == p1);
    g.M.SV(g.Trans(p1), {490.0F, 0.0F, 0.0F});
    g.M.SV(g.Trans(p2), {0.0F, 0.0F, 0.0F});   // P1 closer to cannon
    g.CallVirtual(cannon, co::kVtMovement, {});
    CHECK(g.LastClimbPlayer == p1 && g.M.W(g.App + co::kAppPlayerActor) == p1);

    // 3. While P1 is bubbled: [App + kAppPlayerActor] == mP2 so ALL stage triggers & cannons see P2,
    //    isJump(p1State) ignores stale P1 jump flag and returns P2's jump flag,
    //    savestate Relearn still succeeds, and unbubbling restores [App + kAppPlayerActor] == mP1!
    g.M.SV(g.Trans(p1), {0.0F, 0.0F, 0.0F});
    g.M.SV(g.Trans(p2), {4.0F, 0.0F, 0.0F});
    g.Frame();
    g.M.S(p1State + co::kStateIsJumpFlag1, 1U);
    g.M.S(p1Sub + co::kStateIsJumpFlag2, 1U); // stale P1 jump bit
    g.M.S(p2State + co::kStateIsJumpFlag1, 1U);
    g.M.S(p2Sub + co::kStateIsJumpFlag2, 0U);
    g.HwBits = co::kGameBubbleChordMask;
    g.Frame();
    g.HwBits = 0U;
    CHECK(r.H.Player1Bubbled() && g.M.W(g.App + co::kAppPlayerActor) == p2);
    CHECK(g.CallVirtual(p1State, co::kStateIsJumpSlot, {}) == 0U);
    g.M.S(p2Sub + co::kStateIsJumpFlag2, 1U);
    CHECK(g.CallVirtual(p1State, co::kStateIsJumpSlot, {}) == 1U);

    // Savestate restore while P1 is bubbled (AppPlayerActor == mP2) still relearns cleanly!
    {
        const Guest::Snapshot snap = g.Take();
        Rig q(b);
        q.G.Restore(snap);
        q.H.NoteStateRestored(nullptr);
        q.G.Frames(3);
        CHECK(q.H.Player1Bubbled() && q.H.Player1() == p1 && q.H.Player2() == p2 &&
              q.G.M.W(q.G.App + co::kAppPlayerActor) == p2 && Clean(q.G));
    }

    // Pop P1 out -> [App + kAppPlayerActor] restored to mP1!
    g.Frames(35);
    g.HwBits = 0x1U;
    g.Frame();
    g.HwBits = 0U;
    CHECK(!r.H.Player1Bubbled() && g.M.W(g.App + co::kAppPlayerActor) == p1 && Clean(g));
}

// Polish pass: Deferred SeRequest Mario/Luigi voice routing via OnVoiceApply (both vtables).
void TestDeferredVoiceRouting(const co::CoopBuild& b) {
    auto wireModelEmitter = [](Guest& g, uint32_t actor, uint32_t emitterObj) {
        const uint32_t mh = g.SceneAlloc(0x40U);
        const uint32_t mdl = g.SceneAlloc(0x60U);
        const uint32_t seKeeper = g.SceneAlloc(0x20U);
        const uint32_t eh = g.SceneAlloc(0x10U);
        const uint32_t arr = g.SceneAlloc(0x10U);
        const uint32_t wrapper = g.SceneAlloc(0x10U);
        g.M.S(wrapper, emitterObj); // [entry] -> SeEmitter* (as in 0x250000: ldr r1, [r0])
        g.M.S(arr, wrapper);
        g.M.S(eh, 1U);
        g.M.S(eh + 0x08U, arr);
        g.M.S(seKeeper + co::kSeKeeperEmitterHolder, eh);
        g.M.S(mdl + co::kActorSeKeeper, seKeeper);
        g.M.S(mh + co::kModelHolderArray, mdl);
        g.M.S(actor + co::kPlayerModelHolder, mh);
    };

    // 1. Mario P1 + Luigi P2:
    {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1Emitter = g.SceneAlloc(0x10U);
        const uint32_t p2Emitter = g.SceneAlloc(0x10U);
        wireModelEmitter(g, g.P1, p1Emitter);
        wireModelEmitter(g, r.H.Player2(), p2Emitter);

        const uint32_t marioTblObj = g.SceneAlloc(0x10U);
        const uint32_t luigiTblObj = g.SceneAlloc(0x10U);
        g.M.S(marioTblObj, b.MarioVoiceApply.Slot - 0x08U);
        g.M.S(luigiTblObj, b.LuigiVoiceApply.Slot - 0x08U);

        const uint32_t req = g.SceneAlloc(0x40U);
        g.M.S(req, b.SeRequestVt);
        // Deferred Luigi request processed while SeSystem holds MarioVoiceTbl -> routed to LuigiVoiceApply!
        g.M.S(req + co::kSeRequestEmitterOff, p2Emitter);
        g.LuigiVoiceApplyCalls = 0U;
        g.MarioVoiceApplyCalls = 0U;
        g.CallVirtual(marioTblObj, 0x08U, {req + co::kSeRequestPlayParamOff});
        CHECK(g.LuigiVoiceApplyCalls == 1U && g.MarioVoiceApplyCalls == 0U &&
              g.LastLuigiVoiceTbl == b.LuigiVoiceTbl &&
              g.LastLuigiVoiceParam == req + co::kSeRequestPlayParamOff);

        // Deferred Mario request processed while SeSystem holds LuigiVoiceTbl -> skipped (pure Mario voice)!
        g.M.S(req + co::kSeRequestEmitterOff, p1Emitter);
        g.LuigiVoiceApplyCalls = 0U;
        g.CallVirtual(luigiTblObj, 0x08U, {req + co::kSeRequestPlayParamOff});
        CHECK(g.LuigiVoiceApplyCalls == 0U && g.MarioVoiceApplyCalls == 0U && Clean(g));
    }

    // 2. Reverse pairing (Luigi P1 + Mario P2): P1 routes to Luigi, P2 skips remap (Mario)!
    {
        Rig r(b);
        Guest& g = r.G;
        g.M.S(g.Save + co::kSaveLuigiFlag, 0x11223301U);
        g.M.S(g.SeSub4 + co::kSeSub4VoiceFn, b.LuigiVoiceFn);
        g.M.S(g.SeSub40 + co::kSeSub40VoiceTbl, b.LuigiVoiceTbl);
        g.M.S(g.SeSub20 + co::kSeSub20VoiceTbl, b.LuigiVoiceTbl);
        g.CreateCourse();
        g.Frame();
        const uint32_t p1Emitter = g.SceneAlloc(0x10U);
        const uint32_t p2Emitter = g.SceneAlloc(0x10U);
        wireModelEmitter(g, g.P1, p1Emitter);
        wireModelEmitter(g, r.H.Player2(), p2Emitter);

        const uint32_t marioTblObj = g.SceneAlloc(0x10U);
        const uint32_t luigiTblObj = g.SceneAlloc(0x10U);
        g.M.S(marioTblObj, b.MarioVoiceApply.Slot - 0x08U);
        g.M.S(luigiTblObj, b.LuigiVoiceApply.Slot - 0x08U);

        const uint32_t req = g.SceneAlloc(0x40U);
        g.M.S(req, b.SeRequestVt);
        g.M.S(req + co::kSeRequestEmitterOff, p1Emitter);
        g.LuigiVoiceApplyCalls = 0U;
        g.CallVirtual(marioTblObj, 0x08U, {req + co::kSeRequestPlayParamOff});
        CHECK(g.LuigiVoiceApplyCalls == 1U && g.LastLuigiVoiceTbl == b.LuigiVoiceTbl);

        g.M.S(req + co::kSeRequestEmitterOff, p2Emitter);
        g.LuigiVoiceApplyCalls = 0U;
        g.CallVirtual(luigiTblObj, 0x08U, {req + co::kSeRequestPlayParamOff});
        CHECK(g.LuigiVoiceApplyCalls == 0U && Clean(g));
    }
}

// Polish pass + 234413 Addendum:
// - Uphill walk never accidentally touch-pops bubble; true jump does touch-pop.
// - Bubble respawn places directly over safe grounded partner (zero lateral throw),
//   zeroes BOTH PoseKeeper+0x28 and PlayerProperty+0x24 velocity, clears actor+0x56
//   no-collide byte and dead counter, and calls Collider::reset after makeActorAlive.
// - Double-death deducts both lives (-2 total, zero double charge).
// - CameraBasisReturnPc never overwrites mLastCam* / mCamValid (exclusively CameraMainReturnPc).
void TestSafeRespawnColliderDoubleDeathAndCamMainOnly(const co::CoopBuild& b) {
    // 1. Uphill walk vs jump touch-pop + safe-ground fallback + PoseKeeper/Collider::reset tunneling fix.
    {
        co::HookConfig cfg{};
        cfg.ReviveOffsetX = 0.0F;
        cfg.ReviveSideOffset = 0.0F;
        cfg.ReviveOffsetY = 24.0F;
        Rig r(b, cfg);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();

        const uint32_t p1Prop = g.SceneAlloc(0x40U);
        const uint32_t p2Prop = g.SceneAlloc(0x40U);
        g.M.S(g.M.W(p1 + co::kPlayerStateHolder) + co::kStateHolderProp, p1Prop);
        g.M.S(g.M.W(p2 + co::kPlayerStateHolder) + co::kStateHolderProp, p2Prop);
        const uint32_t p1Sub = g.SceneAlloc(0x80U);
        const uint32_t p1State = g.M.W(p1 + co::kPlayerStateObject);
        g.M.S(p1State + co::kStateIsJumpSub, p1Sub);

        // Establish grounded safe ground for P1 at (100, 0, 0).
        g.M.SV(g.Trans(p1), {100.0F, 0.0F, 0.0F});
        g.M.SV(p1Prop, {100.0F, 0.0F, 0.0F});
        g.M.SV(p1Prop + co::kPropVelocity, {0.0F, 0.0F, 0.0F});
        g.Frame();

        // Put P2 in a Death/Rescue bubble and inject leftover -35 pit-fall velocity + no-collide byte!
        r.H.SetPort1({co::kGameBubbleChordMask, 0.0F, 0.0F});
        g.Frame();
        r.H.SetPort1({});
        CHECK(r.H.State() == co::P2State::Hidden);
        const uint32_t p2Pose = g.M.W(p2 + co::kActorPoseKeeper);
        g.M.SV(p2Pose + co::kPoseVelocity, {0.0F, -35.0F, 0.0F});
        g.M.SV(p2Prop + co::kPropVelocity, {0.0F, -35.0F, 0.0F});
        g.M.S(p2 + (co::kActorNoCollideFlag & ~3U), 0x00010000U); // +0x56 = 1
        g.M.S(g.M.W(g.M.W(p2 + co::kPlayerStateObject) + 0x10U) + 0x04U, 1U);

        g.Frames(35);
        // Walking uphill while grounded (vel.y = 0, !IsStateJump) right through bubble position
        // MUST NOT accidentally touch-pop!
        const sc::Vec3 bub = r.H.BubblePos();
        g.M.SV(g.Trans(p1), {bub.x, bub.y - 55.0F, bub.z});
        g.M.SV(p1Prop, {bub.x, bub.y - 55.0F, bub.z});
        g.M.SV(p1Prop + co::kPropVelocity, {0.0F, 0.0F, 0.0F});
        g.Frame();
        CHECK(r.H.State() == co::P2State::Hidden && r.H.Stats().TouchPops == 0U);

        // Move P1 back to safe ground (100, 0, 0), then jump mid-air over void (300, 120, 0):
        // P2 button-pop falls back to P1's safe ground (100, 24, 0), zeroes BOTH velocities,
        // clears +0x56 & dead counter, and calls Collider::reset after makeActorAlive!
        g.M.SV(g.Trans(p1), {100.0F, 0.0F, 0.0F});
        g.M.SV(p1Prop, {100.0F, 0.0F, 0.0F});
        g.M.SV(p1Prop + co::kPropVelocity, {0.0F, 0.0F, 0.0F});
        g.Frame();
        g.M.SV(g.Trans(p1), {300.0F, 120.0F, 0.0F});
        g.M.SV(p1Prop, {300.0F, 120.0F, 0.0F});
        g.M.SV(p1Prop + co::kPropVelocity, {0.0F, 12.0F, 0.0F}); // mid-air!
        g.M.S(p1State + co::kStateIsJumpFlag1, 1U);
        g.M.S(p1Sub + co::kStateIsJumpFlag2, 1U);
        const uint64_t resetsBefore = g.ColliderResetCalls;
        r.H.SetPort1({0x1U, 0.0F, 0.0F});
        g.Frame();
        r.H.SetPort1({});
        CHECK(r.H.State() == co::P2State::Active);
        CHECK(Near(g.Pos(p2), {100.0F, 24.0F, 0.0F}, 0.5F));
        CHECK(Near(g.M.V(p2Pose + co::kPoseVelocity), {0.0F, 0.0F, 0.0F}, 0.001F));
        CHECK(Near(g.M.V(p2Prop + co::kPropVelocity), {0.0F, 0.0F, 0.0F}, 0.001F));
        CHECK(((g.M.W(p2 + (co::kActorNoCollideFlag & ~3U)) >> 16U) & 0xFFU) == 0U);
        CHECK(g.M.W(g.M.W(g.M.W(p2 + co::kPlayerStateObject) + 0x10U) + 0x04U) == 0U);
        CHECK(g.ColliderResetCalls == resetsBefore + 1U &&
              g.LastColliderReset == g.M.W(p2 + co::kActorCollider) && Clean(g));
    }

    // 2. Double-death (-2 total):
    //    (a) P2 dies from enemy hit (deferred charge, in Death Bubble), then P1 dies -> P2's life deducted!
    {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        g.SetLives(5);
        g.M.S(g.M.W(p2 + co::kPlayerStateObject) + 8U, 1U); // P2 dies from enemy hit
        g.Frame();
        CHECK(r.H.State() == co::P2State::Hidden && g.Lives() == 5);
        // Now P1 dies too (before P2 pops): P2's uncharged death deducts 1 life immediately (5->4);
        // SM3DL's native P1 miss deducts the 2nd life (4->3) -> -2 total, zero double charge!
        g.M.S(g.M.W(g.M.W(p1 + co::kPlayerStateObject) + 0x10U) + 0x04U, 1U);
        g.Frames(3);
        CHECK(g.Lives() == 4 && r.H.Stats().LivesCharged == 1U && Clean(g));
    }
    //    (b) P1 dies from enemy hit (deferred charge, in Death Bubble), then P2 dies -> P1's life deducted!
    {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        g.SetLives(5);
        const uint32_t p1Holder = g.M.W(p1 + co::kPlayerStateHolder);
        const uint32_t figDir = g.Alloc(8U);
        const uint32_t recvSensor = g.Alloc(16U);
        g.M.S(figDir, co::kFigureMini);
        g.M.S(p1Holder + co::kStateHolderFigureDirector, figDir);
        g.M.S(recvSensor + 4U, 1U);
        uint32_t regs[16]{};
        regs[0] = p1;
        regs[1] = co::kMsgEnemyAttack;
        regs[3] = recvSensor;
        regs[14] = 0x00100600U;
        uint32_t next = 0U;
        CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kV5Receive), regs, g.M, &next));
        g.Frame();
        CHECK(r.H.Player1Bubbled() && g.Lives() == 5);
        // P2 dies while P1 is dead-bubbled -> P1's uncharged death is deducted once (5->4)!
        g.M.S(g.M.W(g.M.W(p2 + co::kPlayerStateObject) + 0x10U) + 0x04U, 1U);
        g.Frame();
        CHECK(!r.H.Player1Bubbled() && g.Lives() == 4 && r.H.Stats().LivesCharged == 1U && Clean(g));
    }

    // 3. Addendum #3: CameraBasisReturnPc NEVER populates or overwrites mLastCam* / mCamValid!
    {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        r.H.Update(g.M);
        CHECK(!r.H.HudSnapshot().CamValid);
        g.M.SV(g.BasisCam + co::kLookAtPos, {999.0F, 888.0F, 777.0F});
        g.M.SV(g.BasisCam + co::kLookAtAt, {111.0F, 222.0F, 333.0F});
        g.M.SV(g.BasisCam + co::kLookAtUp, {0.0F, 1.0F, 0.0F});
        g.CallVirtual(g.BasisCam, co::kVtCalcView, {}, b.CameraBasisReturnPc);
        r.H.Update(g.M);
        CHECK(!r.H.HudSnapshot().CamValid);
        // MainCam populates mLastCam* / mCamValid; a subsequent BasisCam call does NOT overwrite them!
        g.M.SV(g.MainCam + co::kLookAtPos, {10.0F, 20.0F, 30.0F});
        g.M.SV(g.MainCam + co::kLookAtAt, {1.0F, 2.0F, 3.0F});
        g.M.SV(g.MainCam + co::kLookAtUp, {0.0F, 1.0F, 0.0F});
        g.CallVirtual(g.MainCam, co::kVtCalcView, {}, b.CameraMainReturnPc);
        r.H.Update(g.M);
        const sc::Vec3 mainEye = r.H.HudSnapshot().CamEye;
        const sc::Vec3 mainTarget = r.H.HudSnapshot().CamTarget;
        CHECK(r.H.HudSnapshot().CamValid && mainEye.x < 200.0F && mainTarget.x < 100.0F);
        g.M.SV(g.BasisCam + co::kLookAtPos, {5000.0F, 4000.0F, 3000.0F});
        g.M.SV(g.BasisCam + co::kLookAtAt, {2000.0F, 1000.0F, 500.0F});
        g.CallVirtual(g.BasisCam, co::kVtCalcView, {}, b.CameraBasisReturnPc);
        r.H.Update(g.M);
        CHECK(Near(r.H.HudSnapshot().CamEye, mainEye, 0.001F) &&
              Near(r.H.HudSnapshot().CamTarget, mainTarget, 0.001F) && Clean(g));
    }
}

// Build 5: Active bind (+0x8C) vs permanent PlayerBind* (+0x94), and HandlePlayerInteraction gating.
void TestBuild5ActiveBindAndInteractionGate(const co::CoopBuild& b) {
    // 1. Permanent non-null [actor + 0x94] (kPlayerBinder) MUST NOT falsely mark P1 as bound
    //    or pin P1 camera lead forever!
    {
        co::HookConfig cfg = ModelConfig();
        Rig r(b, cfg);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        const uint32_t permBindP1 = g.SceneAlloc(0x20U);
        const uint32_t permBindP2 = g.SceneAlloc(0x20U);
        g.M.S(p1 + co::kPlayerBinder, permBindP1); // permanent non-null pointer allocated in init
        g.M.S(p2 + co::kPlayerBinder, permBindP2);
        g.M.S(p1 + co::kPlayerBindRecvSensor, 0U); // NOT actively bound (+0x8C == 0)
        g.M.S(p2 + co::kPlayerBindRecvSensor, 0U);
        // P2 moves far ahead while P1 stands still -> P1 MUST rescue-bubble (not falsely pinned as leader!).
        r.H.SetPort1({0U, 1.0F, 0.0F});
        g.M.SV(g.Trans(p2), g.Pos(p1) + sc::Vec3{60.0F, 0.0F, 0.0F});
        g.Frames(3);
        CHECK(r.H.Player1Bubbled() && r.H.CurrentBubbleReason() == co::BubbleReason::Rescue && Clean(g));
    }

    // 2. HandlePlayerInteraction (solid bump AND head-bounce) is strictly gated off whenever
    //    EITHER player has active bind [actor + 0x8C] != 0U!
    {
        co::HookConfig cfg{};
        cfg.EnablePlayerInteraction = true;
        cfg.ReviveGraceSteps = 0U;
        Rig r(b, cfg);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        const uint32_t p1Prop = g.SceneAlloc(0x40U);
        const uint32_t p2Prop = g.SceneAlloc(0x40U);
        const uint32_t p1Trig = g.SceneAlloc(0x10U);
        g.M.S(g.M.W(p1 + co::kPlayerStateHolder) + co::kStateHolderProp, p1Prop);
        g.M.S(g.M.W(p2 + co::kPlayerStateHolder) + co::kStateHolderProp, p2Prop);
        g.M.S(g.M.W(p1 + co::kPlayerStateHolder) + co::kStateHolderTrigger, p1Trig);

        // Stand overlapping at pipe mouth while P1 is actively bound (+0x8C != 0): ZERO push-out!
        const uint32_t recvSensor = g.SceneAlloc(0x10U);
        g.M.S(p1 + co::kPlayerBindRecvSensor, recvSensor);
        g.M.SV(g.Trans(p1), {100.0F, 0.0F, 0.0F});
        g.M.SV(p1Prop, {100.0F, 0.0F, 0.0F});
        g.M.SV(g.Trans(p2), {110.0F, 0.0F, 0.0F});
        g.M.SV(p2Prop, {110.0F, 0.0F, 0.0F});
        g.Frame();
        CHECK(r.H.Stats().PlayerBumps == 0U && Near(g.Pos(p1), {100.0F, 0.0F, 0.0F}, 0.01F));

        // While P2 is actively bound (+0x8C != 0), P1 falling onto P2's head MUST NOT bounce!
        g.M.S(p1 + co::kPlayerBindRecvSensor, 0U);
        g.M.S(p2 + co::kPlayerBindRecvSensor, recvSensor);
        g.M.SV(g.Trans(p1), {110.0F, 80.0F, 0.0F});
        g.M.SV(p1Prop, {110.0F, 80.0F, 0.0F});
        g.M.SV(p1Prop + co::kPropVelocity, {0.0F, -14.0F, 0.0F});
        g.M.SV(g.Trans(p2), {110.0F, 0.0F, 0.0F});
        g.M.SV(p2Prop, {110.0F, 0.0F, 0.0F});
        g.M.SV(p2Prop + co::kPropVelocity, {0.0F, 0.0F, 0.0F});
        g.Frame();
        CHECK(r.H.Stats().PlayerBounces == 0U && g.M.W(p1Trig) == 0U);

        // Unbind P2 -> now interaction resumes cleanly!
        g.M.S(p2 + co::kPlayerBindRecvSensor, 0U);
        g.Frame();
        CHECK(r.H.Stats().PlayerBounces == 1U && (g.M.W(p1Trig) & (1U << co::kTriggerTrampleBit)) != 0U && Clean(g));
    }
}

// Build 5: Equal P1 & P2 Dokan / DokanWorldWarp / WarpCube / WarpDoor + mutex + CameraArea + bring-along.
void TestBuild5EqualWarpPipesDoorsAndBoxes(const co::CoopBuild& b) {
    // 1. All 4 warp actors accept BOTH P1 and P2, enforce mutex, scope P2 receiveMsg & movement,
    //    keep [App+0x5C] = mP2 during CameraDirector while P2 warps, snap P1 with zeroVelocity +
    //    safe side offset, clear Dokan mTouchTimer (+0xB4), set cooldown, and restore [App+0x5C] = mP1.
    {
        co::HookConfig cfg{};
        cfg.EnablePlayerInteraction = true;
        cfg.ReviveOffsetX = 0.0F;
        cfg.WarpSideOffset = 88.0F;
        cfg.WarpCooldownSteps = 20U;
        cfg.P1WarpStepDistance = 400.0F;
        cfg.WarpBringAlongDistance = 350.0F;
        Rig r(b, cfg);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        const uint32_t shadow = r.H.Shadow();
        const uint32_t p1Binder = g.SceneAlloc(0x20U);
        const uint32_t p2Binder = g.SceneAlloc(0x20U);
        const uint32_t p1Sensor = g.SceneAlloc(0x40U);
        const uint32_t p2Sensor = g.SceneAlloc(0x40U);
        const uint32_t p1Prop = g.SceneAlloc(0x40U);
        g.M.S(p1 + co::kPlayerBinder, p1Binder);
        g.M.S(p2 + co::kPlayerBinder, p2Binder);
        g.M.S(p1Sensor + co::kSensorHostActor, p1);
        g.M.S(p2Sensor + co::kSensorHostActor, p2);
        g.M.S(g.M.W(p1 + co::kPlayerStateHolder) + co::kStateHolderProp, p1Prop);

        const uint32_t dokan = g.MakeObject(b.DokanReceiveMsg.Slot);
        const uint32_t worldPipe = g.MakeObject(b.DokanWorldWarpReceiveMsg.Slot);
        const uint32_t warpCube = g.MakeObject(b.WarpCubeReceiveMsg.Slot);
        const uint32_t warpDoor = g.MakeObject(b.WarpDoorReceiveMsg.Slot);

        // P2 enters Dokan: receiveMsg scopes to P2, binds P2 (+0x60 & +0x8C), and leaves [App+0x5C] = mP2!
        g.M.S(dokan + co::kDokanTouchTimer, 3U);
        CHECK(g.CallVirtual(dokan, co::kVtReceiveMsg, {co::kGrabMessageId, p2Sensor, dokan}) == 1U);
        CHECK(g.M.W(dokan + kObjBound) == p2);
        CHECK(g.M.W(dokan + co::kDokanBinder) == p2Binder &&
              g.M.W(p2 + co::kPlayerBindRecvSensor) == dokan);
        CHECK(g.M.W(g.App + co::kAppPlayerActor) == p2);

        // Mutex blocks P1 from entering Dokan (or WarpCube) while P2 is bound!
        for (uint32_t msg : {co::kMsgPlayerFloorTouch, co::kMsgPlayerWallTouch, co::kMsgPlayerDokanAsk,
                             co::kGrabAskMessageId, co::kGrabMessageId}) {
            CHECK(g.CallVirtual(dokan, co::kVtReceiveMsg, {msg, p1Sensor, dokan}) == 0U);
            CHECK(g.CallVirtual(warpCube, co::kVtReceiveMsg, {msg, p1Sensor, warpCube}) == 0U);
        }

        // Dokan::movement runs scoped to P2 (Pad = mShadow, Player = mP2)!
        g.CallVirtual(dokan, co::kVtMovement, {});
        CHECK(g.LastClimbPad == shadow && g.LastClimbPlayer == p2 && r.H.Scope().Depth() == 0U);
        CHECK(g.M.W(g.App + co::kAppPlayerActor) == p2); // stays mP2 for CameraDirector!

        // Also verify DokanWorldWarp uses +0x64 (NOT +0x60!), WarpCube +0x60, WarpDoor +0x60.
        g.M.S(worldPipe + co::kDokanWorldWarpBinder, p2Binder);
        g.LastClimbPad = 0U;
        g.LastClimbPlayer = 0U;
        g.CallVirtual(worldPipe, co::kVtMovement, {});
        CHECK(g.LastClimbPad == shadow && g.LastClimbPlayer == p2);
        g.M.S(worldPipe + co::kDokanWorldWarpBinder, 0U);

        g.M.S(warpCube + co::kWarpCubeBinder, p2Binder);
        g.LastClimbPad = 0U;
        g.CallVirtual(warpCube, co::kVtMovement, {});
        CHECK(g.LastClimbPad == shadow && g.LastClimbPlayer == p2);
        g.M.S(warpCube + co::kWarpCubeBinder, 0U);

        g.M.S(warpDoor + co::kWarpDoorBinder, p2Binder);
        g.LastClimbPad = 0U;
        g.CallVirtual(warpDoor, co::kVtMovement, {});
        CHECK(g.LastClimbPad == shadow && g.LastClimbPlayer == p2);
        g.M.S(warpDoor + co::kWarpDoorBinder, 0U);

        // Re-anchor active warp object on dokan and teleport P2 > 400u into destination room!
        g.CallVirtual(dokan, co::kVtMovement, {});
        g.M.SV(g.Trans(p1), {0.0F, 0.0F, 0.0F});
        g.M.SV(p1Prop, {0.0F, 0.0F, 0.0F});
        g.M.SV(p1Prop + co::kPropVelocity, {12.0F, -20.0F, 0.0F});
        g.M.SV(g.Trans(p2), {10.0F, 0.0F, 0.0F});
        g.Frame(); // establish track pos
        const sc::Vec3 dest{1000.0F, 0.0F, 0.0F};
        g.M.SV(g.Trans(p2), dest);
        g.M.S(dokan + co::kDokanBinder, 0U);
        g.M.S(p2 + co::kPlayerBindRecvSensor, 0U);
        g.Frames(2);
        // P1 snapped to safe side-offset beside P2 with zero velocity, Dokan +0xB4 cleared,
        // [App+0x5C] restored to mP1, and cooldown blocks immediate re-entry & bump!
        CHECK(r.H.Stats().Warped == 1U);
        CHECK(std::fabs(g.Pos(p1).x - dest.x) >= 60.0F && std::fabs(g.Pos(p1).x - dest.x) <= 100.0F);
        CHECK(Near(g.M.V(p1Prop + co::kPropVelocity), {0.0F, 0.0F, 0.0F}, 0.001F));
        CHECK(g.M.W(dokan + co::kDokanTouchTimer) == 0U);
        CHECK(g.M.W(g.App + co::kAppPlayerActor) == p1);
        CHECK(g.CallVirtual(dokan, co::kVtReceiveMsg, {co::kGrabMessageId, p1Sensor, dokan}) == 0U);
        // After 20-step cooldown expires, P1 can enter Dokan normally.
        g.Frames(21);
        CHECK(g.CallVirtual(dokan, co::kVtReceiveMsg, {co::kGrabMessageId, p1Sensor, dokan}) == 1U);
        CHECK(g.M.W(dokan + kObjBound) == p1 && Clean(g));
    }

    // 2. Bubbled partner bring-along: P1 bubbled -> P2 enters Dokan & warps > 400u ->
    //    P1 STAYS bubbled, bubble relocates immediately to P2 destination + torsoOff (66.0F),
    //    and [App+0x5C] stays mP2!
    {
        co::HookConfig cfg{};
        cfg.WarpLeaderJumpDistance = 400.0F;
        cfg.WarpBringAlongDistance = 350.0F;
        Rig r(b, cfg);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p2 = r.H.Player2();
        const uint32_t p2Binder = g.SceneAlloc(0x20U);
        const uint32_t p2Sensor = g.SceneAlloc(0x40U);
        g.M.S(p2 + co::kPlayerBinder, p2Binder);
        g.M.S(p2Sensor + co::kSensorHostActor, p2);
        const uint32_t dokan = g.MakeObject(b.DokanReceiveMsg.Slot);
        g.HwBits = co::kGameBubbleChordMask;
        g.Frame();
        g.HwBits = 0U;
        CHECK(r.H.Player1Bubbled() && g.M.W(g.App + co::kAppPlayerActor) == p2);
        g.M.SV(g.Trans(p2), {0.0F, 0.0F, 0.0F});
        CHECK(g.CallVirtual(dokan, co::kVtReceiveMsg, {co::kGrabMessageId, p2Sensor, dokan}) == 1U);
        g.Frame();
        sc::Vec3 afterReloc{};
        g.AfterCamera = [&] { afterReloc = r.H.BubblePos(); };
        g.M.SV(g.Trans(p2), {1200.0F, 100.0F, 0.0F});
        g.M.S(dokan + co::kDokanBinder, 0U);
        g.M.S(p2 + co::kPlayerBindRecvSensor, 0U);
        g.Frame();
        g.AfterCamera = nullptr;
        CHECK(r.H.Player1Bubbled() && g.M.W(g.App + co::kAppPlayerActor) == p2);
        CHECK(std::fabs(afterReloc.x - 1200.0F) < 0.01F &&
              std::fabs(afterReloc.y - 184.0F) < 0.01F);
        CHECK(sc::Length(r.H.BubblePos() - sc::Vec3{1200.0F, 184.0F, 0.0F}) < 65.0F && Clean(g));
    }
}

// Build 5: Reserve item requester routing + SeRequestVt fix + O(1) cached Mario/Luigi voice routing.
void TestBuild5ReserveItemAndCachedVoices(const co::CoopBuild& b) {
    // 1. Verify exact SeRequestVt across all 3 builds.
    if (b.AppPtr == co::kCoopBuilds[2].AppPtr) {
        CHECK(b.SeRequestVt == 0x003D5410U);
    } else {
        CHECK(b.SeRequestVt == 0x003D61D8U);
    }

    // 2. OnItemStockWait scopes [App+0x5C] = mP2 when CoopReserveItemRequester() == 2,
    //    restores [App+0x5C] = mP1 on return, and clears requester when stock is consumed.
    {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        const uint32_t nrvObj = g.SceneAlloc(0x10U);
        const uint32_t keeper = g.SceneAlloc(0x10U);
        g.M.S(nrvObj, b.ItemStockNrvWait.Slot); // vtable + 0 is execute!

        // Requester == 1 (P1): [App+0x5C] remains P1.
        StarboardCtr::SetCoopReserveItemRequester(1U);
        g.LastItemStockPlayer = 0U;
        g.CallVirtual(nrvObj, 0x00U, {keeper});
        CHECK(g.LastItemStockPlayer == p1 && g.M.W(g.App + co::kAppPlayerActor) == p1);

        // Requester == 2 (P2) + stock consumed (keeper+8 != 0): scoped to P2 and cleared to 0!
        StarboardCtr::SetCoopReserveItemRequester(2U);
        g.M.S(keeper + co::kKeeperNextNerve, 0U);
        g.ItemStockConsumeNerve = 0x003F10D8U;
        g.LastItemStockPlayer = 0U;
        g.CallVirtual(nrvObj, 0x00U, {keeper});
        CHECK(g.LastItemStockPlayer == p2 && g.M.W(g.App + co::kAppPlayerActor) == p1);
        CHECK(StarboardCtr::CoopReserveItemRequester() == 0U && r.H.Scope().Depth() == 0U);

        // When P2 is hidden/bubbled, requester == 2 does NOT scope to dead P2!
        r.H.SetPort1({co::kGameBubbleChordMask, 0.0F, 0.0F});
        g.Frame();
        r.H.SetPort1({});
        CHECK(r.H.State() == co::P2State::Hidden);
        StarboardCtr::SetCoopReserveItemRequester(2U);
        g.LastItemStockPlayer = 0U;
        g.CallVirtual(nrvObj, 0x00U, {keeper});
        CHECK(g.LastItemStockPlayer == p1);
        StarboardCtr::SetCoopReserveItemRequester(0U);
        CHECK(Clean(g));
    }

    // 3. Cached O(1) emitter lookup (i < 7U, invalidates on mActiveIndex change) + Mario
    //    defensive zero write to [r[1] + 0x14U] (= [SeRequest + 0x28]).
    {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();

        auto makeSeKeeper = [&](uint32_t emitter) {
            const uint32_t seKeeper = g.SceneAlloc(0x20U);
            const uint32_t eh = g.SceneAlloc(0x10U);
            const uint32_t arr = g.SceneAlloc(0x10U);
            const uint32_t wrapper = g.SceneAlloc(0x10U);
            g.M.S(wrapper, emitter);
            g.M.S(arr, wrapper);
            g.M.S(eh, 1U);
            g.M.S(eh + 0x08U, arr);
            g.M.S(seKeeper + co::kSeKeeperEmitterHolder, eh);
            return seKeeper;
        };
        const uint32_t mh1 = g.SceneAlloc(0x40U);
        const uint32_t mh2 = g.SceneAlloc(0x40U);
        const uint32_t mdl1 = g.SceneAlloc(0x60U);
        const uint32_t mdl2a = g.SceneAlloc(0x60U);
        const uint32_t mdl2b = g.SceneAlloc(0x60U);
        const uint32_t eP1 = g.SceneAlloc(0x10U);
        const uint32_t eP2a = g.SceneAlloc(0x10U);
        const uint32_t eP2b = g.SceneAlloc(0x10U);
        g.M.S(mdl1 + co::kActorSeKeeper, makeSeKeeper(eP1));
        g.M.S(mdl2a + co::kActorSeKeeper, makeSeKeeper(eP2a));
        g.M.S(mdl2b + co::kActorSeKeeper, makeSeKeeper(eP2b));
        g.M.S(mh1 + co::kModelHolderArray, mdl1);
        g.M.S(mh2 + co::kModelHolderArray, mdl2a);
        g.M.S(p1 + co::kPlayerModelHolder, mh1);
        g.M.S(p2 + co::kPlayerModelHolder, mh2);

        const uint32_t marioTblObj = g.SceneAlloc(0x10U);
        const uint32_t luigiTblObj = g.SceneAlloc(0x10U);
        g.M.S(marioTblObj, b.MarioVoiceApply.Slot - 0x08U);
        g.M.S(luigiTblObj, b.LuigiVoiceApply.Slot - 0x08U);

        const uint32_t req = g.SceneAlloc(0x40U);
        g.M.S(req, b.SeRequestVt);

        // Mario path defensively zeroes [SeRequest + 0x28] (= [r1 + 0x14])!
        g.M.S(req + co::kSeRequestEmitterOff, eP1);
        g.M.S(req + co::kSeRequestPlayParamOff + 0x14U, 0xDEADBEEFU);
        g.LuigiVoiceApplyCalls = 0U;
        g.CallVirtual(luigiTblObj, 0x08U, {req + co::kSeRequestPlayParamOff});
        CHECK(g.LuigiVoiceApplyCalls == 0U &&
              g.M.W(req + co::kSeRequestPlayParamOff + 0x14U) == 0U);

        // Luigi path routes via cached emitter; power-up model index change (+0x2C) refreshes cache!
        g.M.S(req + co::kSeRequestEmitterOff, eP2a);
        g.LuigiVoiceApplyCalls = 0U;
        g.CallVirtual(marioTblObj, 0x08U, {req + co::kSeRequestPlayParamOff});
        CHECK(g.LuigiVoiceApplyCalls == 1U);

        // Add model slot 1 and bump mActiveIndex (+0x2C = 1) -> cache rebuilds and finds eP2b!
        g.M.S(mh2 + co::kModelHolderArray + 4U, mdl2b);
        g.M.S(mh2 + co::kModelHolderActiveIndex, 1U);
        g.M.S(req + co::kSeRequestEmitterOff, eP2b);
        g.LuigiVoiceApplyCalls = 0U;
        g.CallVirtual(marioTblObj, 0x08U, {req + co::kSeRequestPlayParamOff});
        CHECK(g.LuigiVoiceApplyCalls == 1U && Clean(g));
    }
}

// Build 6: Trampoline/BlockNote mutex & non-warp bind, Rope/Pole/Tree receiveMsg scoping,
// native P2 Pause Controller0 joystick merge, 3D World dual-player GoalPole grace window,
// Telescope SixAxis motion owner port, P2 CrouchJumpBuffer, and persistent P2-only DSP haptics.
void TestBuild6CoopFixes(const co::CoopBuild& b) {
    // 1. Native P2 Pause Controller0 merge (stick + D-pad + buttons routed into Controller0::sample).
    {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        g.SetSceneNerve(b.CourseNervePlay + 0x10U); // Pause nerve
        g.HwBits = 0U;
        r.H.SetPort1({0x1U, 0.0F, -0.85F}); // P2 holds stick Down + A
        g.Frame();
        const uint32_t c0Hold = g.M.W(g.Real + co::kCtrlHold);
        CHECK((c0Hold & 0x200001U) == 0x200001U); // Circle Pad Down (0x200000) + A (0x1)
        CHECK(Near(g.M.F(g.Real + co::kCtrlStickY), -0.85F, 0.01F));
        // Resume play: P2 no longer merges into Controller0.
        g.SetSceneNerve(b.CourseNervePlay);
        r.H.SetPort1({0x1U, 0.0F, -0.85F});
        g.Frame();
        CHECK(g.M.W(g.Real + co::kCtrlHold) == 0U && Clean(g));
    }

    // 2. P2 running Long Jump 1-step CrouchJumpBuffer (ZL/L + A together while running & grounded).
    {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t sh = r.H.Shadow();
        r.H.SetPort1({0x2001U, 0.9F, 0.0F}); // L + A rising together while running
        g.Frame();
        CHECK(g.M.W(sh + co::kCtrlHold) == 0x2000U); // step 0: crouch enters first
        r.H.SetPort1({0x2000U, 0.9F, 0.0F});
        g.Frame();
        CHECK((g.M.W(sh + co::kCtrlHold) & 0x2001U) == 0x2001U); // step 1: buffered A fires Long Jump!
        // Single L tap is NEVER delayed!
        r.H.SetPort1({0U, 0.0F, 0.0F});
        g.Frame();
        r.H.SetPort1({0x2000U, 0.9F, 0.0F});
        g.Frame();
        CHECK(g.M.W(sh + co::kCtrlHold) == 0x2000U && Clean(g));
    }

    // 3. GoalPole (ALL builds including KR!): P2 grab + 2.5s grace window + best-height merge.
    {
        co::HookConfig cfg = ModelConfig();
        cfg.Framing.LeashDistance = 2300.0F;
        cfg.MaxVerticalSep = 760.0F;
        Rig r(b, cfg);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        const uint32_t p1Binder = g.SceneAlloc(0x20U);
        const uint32_t p2Binder = g.SceneAlloc(0x20U);
        const uint32_t p1Sensor = g.SceneAlloc(0x40U);
        const uint32_t p2Sensor = g.SceneAlloc(0x40U);
        g.M.S(p1 + co::kPlayerBinder, p1Binder);
        g.M.S(p2 + co::kPlayerBinder, p2Binder);
        g.M.S(p1Sensor + co::kSensorHostActor, p1);
        g.M.S(p2Sensor + co::kSensorHostActor, p2);
        const uint32_t pole = g.MakeObject(b.GoalPoleReceiveMsg.Slot);
        const uint32_t polePose = g.SceneAlloc(0x40U);
        g.M.S(pole + co::kActorPoseKeeper, polePose);
        g.M.SV(polePose + co::kPoseTrans, {500.0F, 0.0F, 0.0F});
        g.M.SV(g.Trans(p1), {400.0F, 0.0F, 0.0F});
        g.M.SV(g.Trans(p2), {500.0F, 320.0F, 0.0F}); // P2 hits the TOP of GoalPole!

        // P2 hits GoalPole while P1 is nearby -> enters 2.5s grace window (returns 0 so P1 can jump too).
        CHECK(g.CallVirtual(pole, co::kVtReceiveMsg, {co::kGrabMessageId, p2Sensor, pole}) == 0U);
        g.Frames(10);
        // P1 jumps onto pole at lower Y=120 -> takes max(320, 120) = 320 and commits immediately!
        g.M.SV(g.Trans(p1), {500.0F, 120.0F, 0.0F});
        CHECK(g.CallVirtual(pole, co::kVtReceiveMsg, {co::kGrabMessageId, p1Sensor, pole}) == 1U);
        CHECK(Near(g.Pos(p1).y, 320.0F, 0.1F) && Clean(g));
    }
    // 3b. Akokoo rc.9 Video 1: P1 grabs first at Y=120, P2 grabs ABOVE at Y=340 ->
    //     P2 never binds/clings stuck to pole (lands beside pole base), P1 commits at
    //     P2's winning height Y=340, and SaveFile::mIsLuigi never flips Mario -> Luigi.
    {
        co::HookConfig cfg = ModelConfig();
        cfg.Framing.LeashDistance = 2300.0F;
        cfg.MaxVerticalSep = 760.0F;
        Rig r(b, cfg);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        const uint32_t p1Binder = g.SceneAlloc(0x20U);
        const uint32_t p2Binder = g.SceneAlloc(0x20U);
        const uint32_t p1Sensor = g.SceneAlloc(0x40U);
        const uint32_t p2Sensor = g.SceneAlloc(0x40U);
        g.M.S(p1 + co::kPlayerBinder, p1Binder);
        g.M.S(p2 + co::kPlayerBinder, p2Binder);
        g.M.S(p1Sensor + co::kSensorHostActor, p1);
        g.M.S(p2Sensor + co::kSensorHostActor, p2);
        const uint32_t pole = g.MakeObject(b.GoalPoleReceiveMsg.Slot);
        const uint32_t polePose = g.SceneAlloc(0x40U);
        g.M.S(pole + co::kActorPoseKeeper, polePose);
        g.M.SV(polePose + co::kPoseTrans, {500.0F, 0.0F, 0.0F});
        g.M.SV(g.Trans(p1), {500.0F, 120.0F, 0.0F});
        g.M.SV(g.Trans(p2), {420.0F, 0.0F, 0.0F});
        // P1 grabs first -> opens grace window.
        CHECK(g.CallVirtual(pole, co::kVtReceiveMsg, {co::kGrabMessageId, p1Sensor, pole}) == 0U);
        g.Frames(5);
        // P2 leaps higher (Y=340) -> returns 0 to P2 (never binds), moves P2 beside pole base,
        // lifts P1 to Y=340, and P1 commits cleanly on the next grab message!
        g.M.SV(g.Trans(p2), {500.0F, 340.0F, 0.0F});
        CHECK(g.CallVirtual(pole, co::kVtReceiveMsg, {co::kGrabMessageId, p2Sensor, pole}) == 0U);
        CHECK(Near(g.Pos(p2).x, 404.0F, 0.1F) && Near(g.Pos(p1).y, 340.0F, 0.1F));
        CHECK(g.CallVirtual(pole, co::kVtReceiveMsg, {co::kGrabMessageId, p1Sensor, pole}) == 1U);
        CHECK((g.M.W(g.Save + co::kSaveLuigiFlag) & 0xFFU) == 0U && Clean(g));
    }

    // 4. Build 6 hooks (ALL 3 builds: EU/JP, NA, KOR/TW/CN): Trampoline mutex + non-warp bind,
    //    Rope/TreeA receiveMsg scoping, Telescope SetCoopMotionOwnerPort, and PlayerSeStartSe.
    CHECK(b.TrampolineReceiveMsg.Slot != 0U && b.PlayerSeStartSe.Slot != 0U);
    {
        Rig r(b);
        Guest& g = r.G;
        uint8_t lastMask = 0U;
        r.H.SetHapticMaskCallback(
            [](uint8_t mask, void* ctx) noexcept { *static_cast<uint8_t*>(ctx) = mask; }, &lastMask);
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        const uint32_t shadow = r.H.Shadow();
        const uint32_t p1Binder = g.SceneAlloc(0x20U);
        const uint32_t p2Binder = g.SceneAlloc(0x20U);
        const uint32_t p1Sensor = g.SceneAlloc(0x40U);
        const uint32_t p2Sensor = g.SceneAlloc(0x40U);
        g.M.S(p1 + co::kPlayerBinder, p1Binder);
        g.M.S(p2 + co::kPlayerBinder, p2Binder);
        g.M.S(p1Sensor + co::kSensorHostActor, p1);
        g.M.S(p2Sensor + co::kSensorHostActor, p2);

        // Trampoline mutex + control scoping + non-warp bind (NEVER teleports partner on jump off!).
        const uint32_t tramp = g.MakeObject(b.TrampolineReceiveMsg.Slot);
        g.M.S(tramp + co::kTrampolineTouchTimer, 3U);
        (void)g.CallVirtual(tramp, co::kVtReceiveMsg, {co::kMsgPlayerFloorTouch, p2Sensor, tramp});
        CHECK(g.M.W(tramp + kObjMsgs) == 1U);
        (void)g.CallVirtual(tramp, co::kVtReceiveMsg, {co::kMsgPlayerFloorTouch, p1Sensor, tramp});
        CHECK(g.M.W(tramp + kObjMsgs) == 1U); // P1 FloorTouch blocked while P2 owns trampoline!
        CHECK(g.CallVirtual(tramp, co::kVtReceiveMsg, {co::kGrabMessageId, p2Sensor, tramp}) == 1U);
        g.M.S(tramp + co::kTrampolineBinder, p2Binder);
        // P1 attempting to bind the occupied Trampoline is strictly rejected (zero softlock!).
        CHECK(g.CallVirtual(tramp, co::kVtReceiveMsg, {co::kGrabMessageId, p1Sensor, tramp}) == 0U);
        // Trampoline::control (+0x4C) reads P2's pad (shadow), NOT P1's pad!
        g.LastClimbPad = 0U;
        g.CallVirtual(tramp, 0x4CU, {});
        CHECK(g.LastClimbPad == shadow && g.LastClimbPlayer == p2);
        // P2 bound on Trampoline does NOT trigger WarpBringAlong when exiting bind!
        g.M.S(p2 + co::kPlayerBindRecvSensor, p2Sensor);
        g.M.SV(g.Trans(p2), {600.0F, 200.0F, 0.0F});
        g.Frame();
        g.M.S(p2 + co::kPlayerBindRecvSensor, 0U);
        g.M.S(tramp + co::kTrampolineBinder, 0U);
        g.Frames(2);
        CHECK(r.H.Stats().Warped == 0U);

        // Rope & TreeA receiveMsg scope to P2 so getPlayerVelocity()/isOnGround() read P2, not P1!
        const uint32_t rope = g.MakeObject(b.RopeReceiveMsg.Slot);
        CHECK(g.CallVirtual(rope, co::kVtReceiveMsg, {co::kGrabMessageId, p2Sensor, rope}) == 1U);
        CHECK(g.M.W(rope + kObjBound) == p2);
        g.M.S(rope + co::kRopeBinder, p2Binder);
        CHECK(g.CallVirtual(rope, co::kVtReceiveMsg, {co::kGrabAskMessageId, p1Sensor, rope}) == 0U);

        const uint32_t tree = g.MakeObject(b.TreeAReceiveMsg.Slot);
        CHECK(g.CallVirtual(tree, co::kVtReceiveMsg, {co::kGrabMessageId, p2Sensor, tree}) == 1U);
        CHECK(g.M.W(tree + kObjBound) == p2);

        // Telescope receiveMsg sets SixAxis motion owner port to 1 for P2 and resets to 0 on exit!
        const uint32_t scope = g.MakeObject(b.TelescopeReceiveMsg.Slot);
        CHECK(g.CallVirtual(scope, co::kVtReceiveMsg, {co::kGrabMessageId, p2Sensor, scope}) == 1U);
        CHECK(StarboardCtr::CoopMotionOwnerPort() == 1U);
        g.M.S(scope + co::kTelescopeBinder, 0U);
        g.CallVirtual(scope, co::kVtMovement, {});
        CHECK(StarboardCtr::CoopMotionOwnerPort() == 0U);

        // PlayerSeStartSe: P2-only SE keeps persistent DSP haptic mask = 2U AFTER ScopeP2 exits!
        const uint32_t p1Se = g.SceneAlloc(0x20U);
        const uint32_t p2Se = g.SceneAlloc(0x20U);
        g.M.S(p1Se, b.PlayerSeStartSe.Slot - co::kSeKeeperStartSeSlot);
        g.M.S(p2Se, b.PlayerSeStartSe.Slot - co::kSeKeeperStartSeSlot);
        g.M.S(p1 + co::kPlayerSeKeeper, p1Se);
        g.M.S(p2 + co::kPlayerSeKeeper, p2Se);
        g.CallVirtual(p2Se, co::kSeKeeperStartSeSlot, {0U});
        CHECK(r.H.Scope().Depth() == 0U && lastMask == 2U);
        g.CallVirtual(p1Se, co::kSeKeeperStartSeSlot, {0U});
        CHECK(lastMask == 3U && Clean(g));
    }
}

void TestAuditSafetyNullAndTeardownPruning(const co::CoopBuild& b) {
    // 1. Null GameDataHolder in kV3AfterHolder aborts V3 cleanly without calling
    // GetCurrentSaveFilePc(0).
    {
        Rig r(b);
        Guest& g = r.G;
        bool saveFileCalledWithNull = false;
        g.Def(b.GetGameDataHolderPc, [&] { return 0U; });
        g.Def(b.GetCurrentSaveFilePc, [&] {
            if (g.Cpu[0] == 0U) {
                saveFileCalledWithNull = true;
            }
            return g.Save;
        });
        g.CreateCourse();
        CHECK(!saveFileCalledWithNull && r.H.Player2() == 0U &&
              r.H.Stats().ChainFaults > 0U && Clean(g));
    }

    // 2. Unjoined P2 spawn when PlayerActor MakeDead vtable slot is 0 completes
    // hide cleanly without jumping to address 0.
    {
        Rig r(b);
        Guest& g = r.G;
        r.H.SetPort1({0U, 0.0F, 0.0F, false, false, false});  // unjoined
        const uint32_t origInit = b.PlayerInit.Original;
        uint32_t initCount = 0U;
        g.Def(origInit, [&] {
            ++initCount;
            const uint32_t p = g.Cpu[0];
            if (initCount == 2U) {
                const uint32_t badVt = g.SceneAlloc(0x80U);
                g.M.S(p, badVt);  // zeroed MakeDead slot -> Virtual() returns 0
            }
            return 0U;
        });
        g.CreateCourse();
        CHECK(r.H.Player2() != 0U && r.H.State() == co::P2State::Hidden && Clean(g));
        g.EndScene();
        CHECK(r.H.Player2() == 0U && Clean(g));
    }

    // 3. New scene creation (OnV3) without V8 firing prunes stale SceneHeap
    // FileLoader entries even if HeapHolder+0x10 was already cleared to 0.
    {
        Rig r(b);
        Guest& g = r.G;
        const uint32_t sysKit = g.Alloc(0x10U);
        const uint32_t hh = g.Alloc(0x20U);
        const uint32_t fileLoader = g.Alloc(0x10U);
        const uint32_t reqList = g.Alloc(0x10U);
        const uint32_t reqEntries = g.Alloc(2U * co::kFileReqEntrySize);
        const uint32_t sceneHeap = 0x1A2B4000U;
        g.M.S(g.App + co::kAppHeapHolder, sysKit);
        g.M.S(sysKit, hh);
        g.M.S(sysKit + co::kSystemKitFileLoader, fileLoader);
        g.M.S(fileLoader + co::kFileLoaderRequestList, reqList);
        g.M.S(reqList + co::kFileReqListCapacity, 2U);
        g.M.S(reqList + co::kFileReqListEntries, reqEntries);
        g.M.S(reqList + co::kFileReqListCount, 1U);
        g.M.S(hh + co::kHeapHolderScene, sceneHeap);
        g.Def(b.AddResourceCategoryPc, [&] { return 0U; });
        g.Def(b.RemoveResourceCategoryPc, [&] { return 0U; });

        const uint32_t e0 = reqEntries;
        const uint32_t nameBuf = e0 + 0x10U;
        g.M.S(e0 + co::kFileReqEntryNameBuf, nameBuf);
        g.M.S(nameBuf, 0x69754C4FU);
        g.M.S(e0 + co::kFileReqEntryState, co::kFileReqStateLoaded);
        g.M.S(e0 + co::kFileReqEntryHeapA, sceneHeap);
        g.M.S(e0 + co::kFileReqEntryHeapB, sceneHeap);
        g.M.S(e0 + co::kFileReqEntryArchive, 0x1A2B4100U);

        g.CreateCourse();
        CHECK(r.H.CourseCategoryAdded() != 0U);
        // Simulate game clearing HeapHolder->SceneHeap and starting Title scene without V8.
        g.M.S(hh + co::kHeapHolderScene, 0U);
        g.CreateScene(b.TitleInitReturnPc);
        CHECK(r.H.CourseCategoryAdded() == 0U &&
              g.M.W(e0 + co::kFileReqEntryState) == 0U &&
              g.M.W(e0 + co::kFileReqEntryArchive) == 0U &&
              g.M.W(reqList + co::kFileReqListCount) == 0U && Clean(g));
    }

    // 4. V8 arriving while mTick is active still dispatches RemoveResourceCategory
    // and prunes FileLoader entries immediately, deferring only EndScene.
    {
        Rig r(b);
        Guest& g = r.G;
        const uint32_t sysKit = g.Alloc(0x10U);
        const uint32_t hh = g.Alloc(0x20U);
        const uint32_t fileLoader = g.Alloc(0x10U);
        const uint32_t reqList = g.Alloc(0x10U);
        const uint32_t reqEntries = g.Alloc(2U * co::kFileReqEntrySize);
        const uint32_t sceneHeap = 0x1A2B5000U;
        g.M.S(g.App + co::kAppHeapHolder, sysKit);
        g.M.S(sysKit, hh);
        g.M.S(sysKit + co::kSystemKitFileLoader, fileLoader);
        g.M.S(fileLoader + co::kFileLoaderRequestList, reqList);
        g.M.S(reqList + co::kFileReqListCapacity, 2U);
        g.M.S(reqList + co::kFileReqListEntries, reqEntries);
        g.M.S(reqList + co::kFileReqListCount, 1U);
        g.M.S(hh + co::kHeapHolderScene, sceneHeap);
        g.Def(b.AddResourceCategoryPc, [&] { return 0U; });
        g.Def(b.RemoveResourceCategoryPc, [&] { return 0U; });

        const uint32_t e0 = reqEntries;
        g.M.S(e0 + co::kFileReqEntryState, co::kFileReqStateLoaded);
        g.M.S(e0 + co::kFileReqEntryHeapA, sceneHeap);
        g.M.S(e0 + co::kFileReqEntryHeapB, sceneHeap);
        g.M.S(e0 + co::kFileReqEntryArchive, 0x1A2B5100U);

        g.CreateCourse();
        CHECK(r.H.CourseCategoryAdded() != 0U);
        // Trigger V8 via ExecuteHook from inside mTick (DuringAreaTest).
        bool nestedV8DispatchedRemove = false;
        bool nestedV8ReturnedOrig = false;
        g.DuringAreaTest = [&] {
            if (!nestedV8DispatchedRemove) {
                uint32_t regs[16]{};
                regs[0] = g.SceneObj;
                regs[13] = g.Cpu[13] - 0x200U;
                regs[14] = 0x00100400U;
                uint32_t next = 0U;
                CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kV8), regs, g.M, &next));
                nestedV8DispatchedRemove = (next == b.RemoveResourceCategoryPc);
                // Simulate RemoveResourceCategory returning to kV8AfterRemoveCategory.
                const uint32_t retPc = regs[14];
                regs[0] = 0U;
                next = 0U;
                CHECK(r.H.ExecuteHook(retPc, regs, g.M, &next));
                nestedV8ReturnedOrig = (next == b.StageSceneDelete.Original);
            }
        };
        g.Frame();
        g.DuringAreaTest = nullptr;
        CHECK(nestedV8DispatchedRemove && nestedV8ReturnedOrig &&
              r.H.CourseCategoryAdded() == 0U &&
              g.M.W(e0 + co::kFileReqEntryState) == 0U &&
              g.M.W(reqList + co::kFileReqListCount) == 0U &&
              r.H.Stats().SceneEndDeferred >= 1U && r.H.Player2() != 0U && Clean(g));
    }
}

void TestTriggeredPlatformsWaitForBothPlayers(const co::CoopBuild& b) {
    // Pure proximity & sibling checks apply to all builds.
    CHECK(co::PlayerStandingOnTriggeredPlatform({-350.0F, -450.0F, -300.0F}, {-350.0F, -450.0F, -300.0F}));
    CHECK(!co::PlayerStandingOnTriggeredPlatform({-850.0F, -450.0F, -300.0F}, {-350.0F, -450.0F, -300.0F}));
    CHECK(co::TriggeredPlatformsAreSiblings({3050.0F, -450.0F, -5050.0F}, {3650.0F, -450.0F, -5050.0F}));
    CHECK(!co::TriggeredPlatformsAreSiblings({-350.0F, -450.0F, -300.0F}, {50.0F, -450.0F, -1850.0F}));
    CHECK(b.RailMoveMove.Slot != 0U && b.KeyMoveMove.Slot != 0U &&
          b.SwingLiftReceiveMsg.Slot != 0U && b.BoneCoasterReceiveMsg.Slot != 0U);

    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    CHECK(r.H.Player2() != 0U && r.H.State() == co::P2State::Active);

    auto putPos = [&](uint32_t actor, sc::Vec3 v) {
        const uint32_t pose = g.M.W(actor + co::kActorPoseKeeper);
        g.M.S(pose + co::kPoseTrans + 0U, std::bit_cast<uint32_t>(v.x));
        g.M.S(pose + co::kPoseTrans + 4U, std::bit_cast<uint32_t>(v.y));
        g.M.S(pose + co::kPoseTrans + 8U, std::bit_cast<uint32_t>(v.z));
    };

    // 1. RailMoveMapParts (SkyLiftStage LiftRailMove): P2 steps on while P1 is still on
    //    the ledge -> platform MUST stay held in StandBy until P1 also steps on!
    const uint32_t lift = g.Alloc(0x80U);
    const uint32_t liftPose = g.Alloc(0x40U);
    const uint32_t liftKeeper = g.Alloc(0x20U);
    const uint32_t kMoveSignNerve = b.RailMoveNrvStandBy + 8U;
    g.M.S(lift + co::kActorPoseKeeper, liftPose);
    g.M.S(lift + co::kActorNerveKeeper, liftKeeper);
    putPos(lift, {-350.0F, -450.0F, -300.0F});
    g.M.S(liftKeeper + co::kKeeperNerve, b.RailMoveNrvStandBy);
    g.M.S(liftKeeper + co::kKeeperNextNerve, 0U);

    auto stepLift = [&](uint32_t actor) {
        uint32_t regs[16]{};
        regs[0] = actor;
        regs[14] = 0x00100500U;
        uint32_t next = 0U;
        CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kRailMoveMove), regs, g.M, &next) &&
              next == b.RailMoveMove.Original);
    };

    // Initial StandBy frame registers the platform.
    putPos(g.P1, {-900.0F, -450.0F, -300.0F});
    putPos(r.H.Player2(), {-800.0F, -450.0F, -300.0F});
    stepLift(lift);

    // P2 steps onto the platform while P1 stays on the approach ledge; SwitchOnArea triggers MoveSign.
    putPos(r.H.Player2(), {-340.0F, -440.0F, -300.0F});
    g.M.S(liftKeeper + co::kKeeperNextNerve, kMoveSignNerve);
    stepLift(lift);
    CHECK(g.M.W(liftKeeper + co::kKeeperNerve) == b.RailMoveNrvStandBy &&
          g.M.W(liftKeeper + co::kKeeperNextNerve) == 0U);

    // Still held while P1 approaches but hasn't boarded.
    putPos(g.P1, {-720.0F, -450.0F, -300.0F});
    stepLift(lift);
    CHECK(g.M.W(liftKeeper + co::kKeeperNerve) == b.RailMoveNrvStandBy &&
          g.M.W(liftKeeper + co::kKeeperNextNerve) == 0U);

    // P1 boards the platform -> platform releases into MoveSign!
    putPos(g.P1, {-360.0F, -440.0F, -290.0F});
    stepLift(lift);
    CHECK(g.M.W(liftKeeper + co::kKeeperNextNerve) == kMoveSignNerve);

    // 2. Distant-switch RailMoveMapParts (neither player on platform): starts immediately!
    const uint32_t distantLift = g.Alloc(0x80U);
    const uint32_t distantPose = g.Alloc(0x40U);
    const uint32_t distantKeeper = g.Alloc(0x20U);
    g.M.S(distantLift + co::kActorPoseKeeper, distantPose);
    g.M.S(distantLift + co::kActorNerveKeeper, distantKeeper);
    putPos(distantLift, {7150.0F, 350.0F, -14500.0F});
    g.M.S(distantKeeper + co::kKeeperNerve, b.RailMoveNrvStandBy);
    g.M.S(distantKeeper + co::kKeeperNextNerve, 0U);
    stepLift(distantLift);
    g.M.S(distantKeeper + co::kKeeperNextNerve, kMoveSignNerve);
    stepLift(distantLift);
    CHECK(g.M.W(distantKeeper + co::kKeeperNextNerve) == kMoveSignNerve);

    // 3. SwingLift floor-touch trigger: waits for both players when both alive & unbubbled,
    //    and fires immediately once both stand on it!
    const uint32_t swing = g.Alloc(0x80U);
    const uint32_t swingPose = g.Alloc(0x40U);
    g.M.S(swing + co::kActorPoseKeeper, swingPose);
    putPos(swing, {1000.0F, 0.0F, 0.0F});
    const uint32_t p1Sensor = g.Alloc(0x40U);
    const uint32_t p2Sensor = g.Alloc(0x40U);
    g.M.S(p1Sensor + co::kSensorHostActor, g.P1);
    g.M.S(p2Sensor + co::kSensorHostActor, r.H.Player2());

    auto sendSwingFloorTouch = [&](uint32_t senderSensor) -> uint32_t {
        uint32_t regs[16]{};
        regs[0] = swing;
        regs[1] = co::kMsgPlayerFloorTouch;
        regs[2] = senderSensor;
        regs[14] = 0x00100600U;
        uint32_t next = 0U;
        CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kSwingLiftRecv), regs, g.M, &next));
        return next;
    };

    putPos(g.P1, {1000.0F, 10.0F, 0.0F});
    putPos(r.H.Player2(), {200.0F, 10.0F, 0.0F});
    CHECK(sendSwingFloorTouch(p1Sensor) == 0x00100600U); // held: only P1 on SwingLift
    putPos(r.H.Player2(), {1010.0F, 10.0F, 0.0F});
    CHECK(sendSwingFloorTouch(p2Sensor) == b.SwingLiftReceiveMsg.Original); // both aboard -> starts!

    // 4. When P2 is bubbled/dead, 1 player triggers SwingLift & RailMove immediately!
    g.M.S(r.H.Player2() + (co::kActorDeadFlag & ~3U), 1U << (8U * (co::kActorDeadFlag & 3U)));
    putPos(r.H.Player2(), {200.0F, 10.0F, 0.0F});
    CHECK(sendSwingFloorTouch(p1Sensor) == b.SwingLiftReceiveMsg.Original);
}

// Per-frame performance fast-paths when coop_enabled=1 with P2 idle/unjoined
// (real-Switch KoopaSecondStage bottleneck) and active P2 emitter/platform hot paths.
void TestPerfFastPaths(const co::CoopBuild& b) {
    // 1. Idle unjoined P2 fast-path: skips GuestCallChain + CtrlUpdate(mShadow), stops
    //    dirtying guest mirror RAM after hiddenFrames > 60, still counts ticks & clears
    //    CourseIntroHudSteps, and wakes immediately when P2 joins!
    {
        co::HookConfig cfg = ModelConfig();
        cfg.CourseIntroHudDelaySteps = 5U;
        Rig r(b, cfg);
        Guest& g = r.G;
        r.H.SetPort1({0U, 0.0F, 0.0F, false, false, false});
        uint64_t shadowCtrlUpdates = 0U;
        const uint32_t origCtrlUpdate = b.CtrlUpdate.Original;
        g.Def(origCtrlUpdate, [&] {
            const uint32_t ctrl = g.Cpu[0];
            if (ctrl == r.H.Shadow()) {
                ++shadowCtrlUpdates;
            }
            const uint32_t prev = g.M.W(ctrl + co::kCtrlHold);
            g.CallVirtual(ctrl, co::kVtCtrlSample, {});
            const uint32_t hold = g.M.W(ctrl + co::kCtrlHold);
            g.M.S(ctrl + co::kCtrlTrigger, hold & ~prev);
            g.M.S(ctrl + co::kCtrlRelease, prev & ~hold);
            return 0U;
        });

        g.CreateCourse();
        // Run 65 idle frames: intro delay clears, shadow pad clears once, then fast-path takes over.
        g.Frames(65);
        CHECK(r.H.State() == co::P2State::Hidden && r.H.HudSnapshot().HudInPlay);
        const uint64_t shadowBefore = shadowCtrlUpdates;
        const uint64_t ticksBefore = r.H.Stats().Ticks;
        const uint64_t mirrorWritesBefore = g.M.GuestWriteCount;
        g.Frames(10);
        CHECK(shadowCtrlUpdates == shadowBefore && r.H.Stats().Ticks == ticksBefore + 10U);
        // Zero guest writes during idle Update() after mHiddenFrames > 60 (mirror stops dirtying).
        const uint64_t writesBeforeUpdate = g.M.GuestWriteCount;
        r.H.Update(g.M);
        CHECK(g.M.GuestWriteCount == writesBeforeUpdate && mirrorWritesBefore <= g.M.GuestWriteCount);

        // Triggered platform hook must perform ZERO guest reads while P2 is idle/unjoined
        // and no platform is held waiting.
        if (b.RailMoveMove.Slot != 0U) {
            const uint32_t lift = g.Alloc(0x80U);
            uint32_t regs[16]{};
            regs[0] = lift;
            regs[14] = 0x00100500U;
            uint32_t next = 0U;
            const uint64_t readsBefore = g.M.ReadCount;
            CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kRailMoveMove), regs, g.M, &next) &&
                  next == b.RailMoveMove.Original && g.M.ReadCount == readsBefore);
        }

        // P2 joins on controller 2 -> immediately exits idle fast-path and pops in!
        r.H.SetPort1({0x1U, 0.0F, 0.0F, true, true, true});
        g.Frames(2);
        CHECK(r.H.State() == co::P2State::Active && shadowCtrlUpdates > shadowBefore && Clean(g));
    }

    // 2. Cached player voice emitter hit path performs zero extra ModelHolder/ActiveIndex reads
    //    once warmed, while still refreshing immediately on a mid-frame active-model change.
    if (b.MarioVoiceApply.Slot != 0U && b.SeRequestVt != 0U) {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        auto makeSeKeeper = [&](uint32_t emitter) {
            const uint32_t seKeeper = g.SceneAlloc(0x20U);
            const uint32_t eh = g.SceneAlloc(0x10U);
            const uint32_t arr = g.SceneAlloc(0x10U);
            const uint32_t wrapper = g.SceneAlloc(0x10U);
            g.M.S(wrapper, emitter);
            g.M.S(arr, wrapper);
            g.M.S(eh, 1U);
            g.M.S(eh + 0x08U, arr);
            g.M.S(seKeeper + co::kSeKeeperEmitterHolder, eh);
            return seKeeper;
        };
        const uint32_t mh1 = g.SceneAlloc(0x40U);
        const uint32_t mh2 = g.SceneAlloc(0x40U);
        const uint32_t mdl1 = g.SceneAlloc(0x60U);
        const uint32_t mdl2 = g.SceneAlloc(0x60U);
        const uint32_t eP1 = g.SceneAlloc(0x10U);
        const uint32_t eP2 = g.SceneAlloc(0x10U);
        g.M.S(mdl1 + co::kActorSeKeeper, makeSeKeeper(eP1));
        g.M.S(mdl2 + co::kActorSeKeeper, makeSeKeeper(eP2));
        g.M.S(mh1 + co::kModelHolderArray, mdl1);
        g.M.S(mh2 + co::kModelHolderArray, mdl2);
        g.M.S(p1 + co::kPlayerModelHolder, mh1);
        g.M.S(p2 + co::kPlayerModelHolder, mh2);

        const uint32_t marioTblObj = g.SceneAlloc(0x10U);
        g.M.S(marioTblObj, b.MarioVoiceApply.Slot - 0x08U);
        const uint32_t req = g.SceneAlloc(0x40U);
        g.M.S(req, b.SeRequestVt);
        g.M.S(req + co::kSeRequestEmitterOff, eP2);

        // First call populates cache; second call hits cache with only 2 reads (vtable + emitter)!
        g.CallVirtual(marioTblObj, 0x08U, {req + co::kSeRequestPlayParamOff});
        const uint64_t readsBeforeHit = g.M.ReadCount;
        uint32_t regs[16]{};
        regs[0] = marioTblObj;
        regs[1] = req + co::kSeRequestPlayParamOff;
        regs[14] = 0x00100700U;
        uint32_t next = 0U;
        CHECK(r.H.ExecuteHook(r.H.Pc(co::CoopHooks::kVoiceMarioApply), regs, g.M, &next) &&
              next == b.LuigiVoiceApply.Original && (g.M.ReadCount - readsBeforeHit) == 2U &&
              Clean(g));
    }
}

// GBAtemp #7: P1 as Small Mario must NEVER pitch up P2 Super Luigi's voice,
// both when PlayerSeKeeper::startSe runs outside P2's scope and when nested
// inside P2's own PlayerActor::movement scope (and symmetrically for P1).
void TestVoicePitchIsolationGbaTemp7(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p1 = g.P1;
    const uint32_t p2 = r.H.Player2();
    const uint32_t p1Holder = g.M.W(p1 + co::kPlayerStateHolder);
    const uint32_t p2Holder = g.M.W(p2 + co::kPlayerStateHolder);
    const uint32_t p1FigDir = g.SceneAlloc(0x10U);
    const uint32_t p2FigDir = g.SceneAlloc(0x10U);
    const uint32_t p1Se = g.SceneAlloc(0x20U);
    const uint32_t p2Se = g.SceneAlloc(0x20U);
    g.M.S(p1Holder + co::kStateHolderFigureDirector, p1FigDir);
    g.M.S(p2Holder + co::kStateHolderFigureDirector, p2FigDir);
    g.M.S(p1Se, b.PlayerSeStartSe.Slot - co::kSeKeeperStartSeSlot);
    g.M.S(p2Se, b.PlayerSeStartSe.Slot - co::kSeKeeperStartSeSlot);
    g.M.S(p1 + co::kPlayerSeKeeper, p1Se);
    g.M.S(p2 + co::kPlayerSeKeeper, p2Se);

    // P1 = Small Mario (kFigureMini = 1), P2 = Super Luigi (0).
    // Seed SaveFile word at +0x04 with sentinel sibling bytes (0xAA, 0xBB, 0xCC)
    // and byte +0x06 (kSaveFigure) = kFigureMini (1) so we verify surgical byte swap.
    const uint32_t figWordAddr = g.Save + (co::kSaveFigure & ~3U);
    const uint32_t figShift = 8U * (co::kSaveFigure & 3U);
    const uint32_t kSiblingMask = ~(0xFFU << figShift);
    const uint32_t kInitialFigWord = 0xCC00BBAAU | (co::kFigureMini << figShift);
    g.M.S(p1FigDir, co::kFigureMini);
    g.M.S(p2FigDir, 0U);
    g.M.S(figWordAddr, kInitialFigWord);

    struct SeCapture {
        uint32_t GlobalPlayer = 0U;
        uint32_t SaveFigure = 0xFFU;
        uint32_t SiblingBits = 0U;
        uint32_t SaveLuigi = 0xFFU;
        uint32_t VoiceFn = 0U;
        uint32_t ScopeDepth = 0U;
    };
    SeCapture cap{};
    g.Def(b.PlayerSeStartSe.Original, [&] {
        const uint32_t figWord = g.M.W(figWordAddr);
        cap.GlobalPlayer = g.M.W(g.App + co::kAppPlayerActor);
        cap.SaveFigure = (figWord >> figShift) & 0xFFU;
        cap.SiblingBits = figWord & kSiblingMask;
        cap.SaveLuigi = g.M.W(g.Save + co::kSaveLuigiFlag) & 0xFFU;
        cap.VoiceFn = g.M.W(g.SeSub4 + co::kSeSub4VoiceFn);
        cap.ScopeDepth = r.H.Scope().Depth();
        return 0U;
    });

    // 1. Outside P2's scope: P2 Super Luigi startSe sees mP2, SaveFigure=0 (Super),
    //    Luigi voice, and preserves sibling SaveFile bytes; restores cleanly on return.
    g.CallVirtual(p2Se, co::kSeKeeperStartSeSlot, {0U});
    CHECK(cap.GlobalPlayer == p2 && cap.SaveFigure == 0U &&
          cap.SiblingBits == (kInitialFigWord & kSiblingMask) &&
          cap.SaveLuigi == 1U && cap.VoiceFn == b.LuigiVoiceFn);
    CHECK(g.M.W(g.App + co::kAppPlayerActor) == p1 && g.M.W(figWordAddr) == kInitialFigWord &&
          r.H.Scope().Depth() == 0U);

    // 2. Nested INSIDE P2's own PlayerActor::movement scope (mScope.TopId() == mP2):
    //    ScopeLeafPlayerAudio still swaps SaveFile::mFigure from P1's kFigureMini (1)
    //    to P2's Super (0) for the leaf audio call, then restores cleanly!
    bool calledNested = false;
    uint32_t expectedPreWord = kInitialFigWord;
    g.Def(b.PlayerMovement.Original, [&] {
        if (g.Cpu[0] == p2 && !calledNested) {
            calledNested = true;
            // Inside P2 movement, SaveFile::mFigure is untouched by movement itself.
            CHECK(g.M.W(figWordAddr) == expectedPreWord);
            cap = {};
            g.CallVirtual(p2Se, co::kSeKeeperStartSeSlot, {0U});
            // Restored immediately after startSe returns (while still inside P2 movement).
            CHECK(g.M.W(figWordAddr) == expectedPreWord);
        }
        return 0U;
    });
    g.Frame();
    CHECK(calledNested && cap.GlobalPlayer == p2 && cap.SaveFigure == 0U &&
          cap.SiblingBits == (kInitialFigWord & kSiblingMask) &&
          cap.SaveLuigi == 1U && cap.VoiceFn == b.LuigiVoiceFn && cap.ScopeDepth == 2U);
    CHECK(g.M.W(figWordAddr) == kInitialFigWord && Clean(g));

    // 3. Same figure (both Super) inside P2 movement pushes ZERO extra leaf scope!
    g.M.S(p1FigDir, 0U);
    expectedPreWord = 0xCC00BBAAU;
    g.M.S(figWordAddr, expectedPreWord);
    calledNested = false;
    g.Frame();
    CHECK(calledNested && cap.GlobalPlayer == p2 && cap.SaveFigure == 0U &&
          cap.ScopeDepth == 1U && Clean(g));

    // 4. Symmetric: P1 Super Mario calling startSe inside P2 Small Luigi's movement scope
    //    restores [App + kAppPlayerActor] = p1 and SaveFile::mFigure = 0 (Super), while
    //    SaveFile holds Small (1) beforehand!
    const uint32_t kSmallWord = 0xCC00BBAAU | (co::kFigureMini << figShift);
    g.M.S(p1FigDir, 0U);
    g.M.S(p2FigDir, co::kFigureMini);
    g.M.S(figWordAddr, kSmallWord);
    bool calledP1Nested = false;
    g.Def(b.PlayerMovement.Original, [&] {
        if (g.Cpu[0] == p2 && !calledP1Nested) {
            calledP1Nested = true;
            cap = {};
            g.CallVirtual(p1Se, co::kSeKeeperStartSeSlot, {0U});
        }
        return 0U;
    });
    g.Frame();
    CHECK(calledP1Nested && cap.GlobalPlayer == p1 && cap.SaveFigure == 0U &&
          cap.SiblingBits == (kSmallWord & kSiblingMask) &&
          cap.SaveLuigi == 0U && cap.VoiceFn == b.MarioVoiceFn);
    CHECK(g.M.W(figWordAddr) == kSmallWord && Clean(g));
}

// GBAtemp #9 & #10: entry-frame Luigi bubble centering (zero 1-frame snap),
// steady manual bubble anchor while partner jumps, boots/upper-hemisphere
// BubbleTouchesTorso reach, and falling/post-apex touch-pop!
void TestBubbleCenteringAndPopGbaTemp9And10(const co::CoopBuild& b) {
    // 1. BubbleTouchesTorso geometry: upper-hemisphere boots drop & 114u radius pop cleanly,
    //    while standing, small hops under 190u Death bubbles, and 142u straight jumps stay safe.
    const sc::Vec3 bubble{0.0F, 190.0F, 0.0F};
    CHECK(co::BubbleTouchesTorso(bubble, {0.0F, 240.0F, 0.0F}, 84.0F, 114.0F, 60.0F));  // boots drop onto upper half
    CHECK(!co::BubbleTouchesTorso(bubble, {0.0F, 260.0F, 0.0F}, 84.0F, 114.0F, 60.0F)); // too high (70u > 60u)
    CHECK(co::BubbleTouchesTorso(bubble, {110.0F, 135.0F, 0.0F}, 84.0F, 114.0F, 60.0F)); // 110u <= 114u side touch
    CHECK(!co::BubbleTouchesTorso(bubble, {142.0F, 95.0F, 0.0F}, 84.0F, 114.0F, 60.0F)); // 142u > 114u straight jump
    CHECK(!co::BubbleTouchesTorso(bubble, {0.0F, 30.0F, 0.0F}, 84.0F, 114.0F, 60.0F));   // small hop under Death bubble

    // 2. Entry-frame centering: P2 Super Luigi enters manual bubble at feet (100, 50, 0).
    //    CompleteTickHide places bubble at feet.y + 74 (ActorBubbleSeatOffset, NOT 84!)
    //    and leaves P2's model feet at exact y=50 (zero 10u entry-frame snap).
    {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p2 = r.H.Player2();
        const uint32_t mh = g.SceneAlloc(0x40U);
        const uint32_t mdl = g.SceneAlloc(0x60U);
        const uint32_t mdlPose = g.SceneAlloc(0x40U);
        g.M.S(mdl + co::kActorPoseKeeper, mdlPose);
        g.M.S(mh + co::kModelHolderArray, mdl);
        g.M.S(mh + co::kModelHolderActiveIndex, 0U);
        g.M.S(p2 + co::kPlayerModelHolder, mh);
        g.M.SV(g.Trans(p2), {100.0F, 50.0F, 0.0F});
        g.M.SV(mdlPose + co::kPoseTrans, {100.0F, 50.0F, 0.0F});

        r.H.SetPort1({co::kGameBubbleChordMask, 0.0F, 0.0F, true, true, true});
        g.Frame();
        CHECK(r.H.State() == co::P2State::Hidden && r.H.CurrentBubbleReason() == co::BubbleReason::Manual);
        CHECK(Near(r.H.BubblePos().y, 124.0F, 0.1F)); // 50 + 74 (Super Luigi seat offset)
        CHECK(Near(g.M.V(mdlPose + co::kPoseTrans).y, 50.0F, 0.1F) && Clean(g));
    }

    // 3. Manual bubble stays anchored to takeoff ground while P1 jumps (never flees upward)
    //    AND pops cleanly when P1 descends/falls past jump apex (vel.y < -2.5F, !IsStateJump)!
    {
        Rig r(b);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        const uint32_t p1 = g.P1;
        const uint32_t p2 = r.H.Player2();
        const uint32_t p1Holder = g.M.W(p1 + co::kPlayerStateHolder);
        const uint32_t p1Prop = g.SceneAlloc(0x40U);
        const uint32_t p1State = g.M.W(p1 + co::kPlayerStateObject);
        const uint32_t p1StateSub = g.M.W(p1State + 0x10U);
        g.M.S(p1Holder + co::kStateHolderProp, p1Prop);
        g.M.SV(g.Trans(p1), {0.0F, 0.0F, 0.0F});
        g.M.SV(p1Prop + co::kPropVelocity, {0.0F, 0.0F, 0.0F});
        g.M.S(p1StateSub + 0x08U, 0U); // grounded (isJump == 0)

        // Manual bubble + wait 45 frames for glide to settle at (-142, 190, 0).
        r.H.SetPort1({co::kGameBubbleChordMask, 0.0F, 0.0F, true, true, true});
        g.Frame();
        r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
        g.Frames(45);
        CHECK(r.H.State() == co::P2State::Hidden && r.H.Stats().TouchPops == 0U);
        const sc::Vec3 settledBub = r.H.BubblePos();
        CHECK(settledBub.y > 180.0F && settledBub.y < 200.0F);

        // P1 jumps upward (vel.y = +12, pos = (+20, 120, 0), 162u from bubble > 114u radius):
        // Manual bubble MUST stay anchored to takeoff ground y=0 (not flee upward to y=310)!
        g.M.SV(g.Trans(p1), {20.0F, 120.0F, 0.0F});
        g.M.SV(p1Prop + co::kPropVelocity, {0.0F, 12.0F, 0.0F});
        g.Frames(6);
        CHECK(r.H.State() == co::P2State::Hidden && r.H.Stats().TouchPops == 0U &&
              r.H.BubblePos().y < 210.0F);

        // Grounded walk directly under bubble (vel.y == 0) must NOT pop!
        const sc::Vec3 curBub = r.H.BubblePos();
        g.M.SV(g.Trans(p1), {curBub.x, 0.0F, curBub.z});
        g.M.SV(p1Prop + co::kPropVelocity, {0.0F, 0.0F, 0.0F});
        g.Frame();
        CHECK(r.H.State() == co::P2State::Hidden && r.H.Stats().TouchPops == 0U);

        // P1 drops/falls past jump apex (IsStateJump == 0, vel.y = -4.0F) into bubble -> POPS!
        const sc::Vec3 dropBub = r.H.BubblePos();
        g.M.SV(g.Trans(p1), {dropBub.x, dropBub.y + 40.0F, dropBub.z}); // boots above center, descending
        g.M.SV(p1Prop + co::kPropVelocity, {0.0F, -4.0F, 0.0F});
        g.Frame();
        r.H.Update(g.M);
        CHECK(r.H.State() == co::P2State::Active && !g.Dead(p2) &&
              r.H.Stats().TouchPops == 1U && Clean(g));
    }
}

void TestRealCodeBinParity() {
    const char* dirEnv = std::getenv("SM3DL_TEST_CODE_DIR");
    if (dirEnv == nullptr || dirEnv[0] == '\0') {
        return;
    }
    struct RealCodeMemory {
        enum : uint32_t { kBase = 0x00100000U };
        std::vector<uint8_t> Bytes;
        uint64_t GuestRodataWrites = 0U;
        uint64_t HostWrites = 0U;

        bool Read32(uint32_t a, uint32_t* out) const noexcept {
            if (a < kBase || static_cast<uint64_t>(a - kBase) + 4U > Bytes.size()) return false;
            std::memcpy(out, Bytes.data() + (a - kBase), 4U);
            return true;
        }
        bool Write32(uint32_t a, uint32_t v) noexcept {
            if (a >= kRodataBegin && a < kRodataEnd) {
                ++GuestRodataWrites;
                return false;
            }
            if (a < kBase || static_cast<uint64_t>(a - kBase) + 4U > Bytes.size()) return false;
            std::memcpy(Bytes.data() + (a - kBase), &v, 4U);
            return true;
        }
        bool WriteHostBytes(uint32_t a, std::span<const uint8_t> data) noexcept {
            if (a < kBase || static_cast<uint64_t>(a - kBase) + data.size() > Bytes.size()) return false;
            std::memcpy(Bytes.data() + (a - kBase), data.data(), data.size());
            ++HostWrites;
            return true;
        }
        uint32_t W(uint32_t a) const noexcept {
            uint32_t v = 0U;
            (void)Read32(a, &v);
            return v;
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
        RealCodeMemory mem;
        mem.Bytes.resize(sz);
        f.read(reinterpret_cast<char*>(mem.Bytes.data()), static_cast<std::streamsize>(sz));
        CHECK(f.good() && mem.Bytes.size() >= 0x2F4000U);
        const std::vector<uint8_t> origBytes = mem.Bytes;

        co::CoopHooks h{ModelConfig()};
        CHECK(h.Install(mem));
        CHECK(h.Support() == co::BuildSupport::Supported && h.Build() != nullptr);
        CHECK(mem.GuestRodataWrites == 0U);
        const co::CoopBuild& b = *h.Build();

        // Pairwise exclusivity: no other build's CtrlUpdate + PlayerInit + StageSceneDelete match.
        int matchedBuilds = 0;
        for (const co::CoopBuild& cand : co::kCoopBuilds) {
            uint32_t wCtrl = 0U, wInit = 0U, wDel = 0U, wCode = 0U;
            std::memcpy(&wCtrl, origBytes.data() + (cand.CtrlUpdate.Slot - RealCodeMemory::kBase), 4U);
            std::memcpy(&wInit, origBytes.data() + (cand.PlayerInit.Slot - RealCodeMemory::kBase), 4U);
            std::memcpy(&wDel, origBytes.data() + (cand.StageSceneDelete.Slot - RealCodeMemory::kBase), 4U);
            std::memcpy(&wCode, origBytes.data() + (cand.CtrlUpdate.Original - RealCodeMemory::kBase), 4U);
            if (wCtrl == cand.CtrlUpdate.Original && wInit == cand.PlayerInit.Original &&
                wDel == cand.StageSceneDelete.Original && wCode == cand.CodeCheckWord) {
                ++matchedBuilds;
            }
        }
        CHECK(matchedBuilds == 1);

        // Verify all 13 ExecuteTable capacity patches expanded cleanly.
        for (const co::TableCapacityPatch& cap : co::kExecuteTableCapacityPatches) {
            const uint32_t addr = static_cast<uint32_t>(static_cast<int64_t>(cap.Addr) + b.ExecuteTableShift);
            CHECK(mem.W(addr) == cap.Expanded);
        }
        // Verify Luigi / Mario category strings are non-empty Shift-JIS strings.
        CHECK(origBytes[b.LuigiCategoryStr - RealCodeMemory::kBase] != 0U &&
              origBytes[b.MarioCategoryStr - RealCodeMemory::kBase] != 0U);

        // Uninstall must restore the real retail code.bin byte-for-byte!
        CHECK(h.Uninstall(mem));
        CHECK(mem.Bytes == origBytes && mem.GuestRodataWrites == 0U);

        // Fail-closed check: corrupting a single slot leaves the image byte-for-byte untouched.
        RealCodeMemory badMem;
        badMem.Bytes = origBytes;
        const uint32_t badOff = b.BoneCoasterReceiveMsg.Slot - RealCodeMemory::kBase;
        badMem.Bytes[badOff] ^= 0xFFU;
        const std::vector<uint8_t> badBefore = badMem.Bytes;
        co::CoopHooks badH{ModelConfig()};
        CHECK(!badH.Install(badMem) && badH.Build() == nullptr &&
              badH.Support() == co::BuildSupport::Unsupported &&
              badMem.Bytes == badBefore && badMem.HostWrites == 0U && badMem.GuestRodataWrites == 0U);

        std::printf("  real code.bin verified (co-op 57 slots + 13 ExecuteTable): %s -> %s\n",
                    path.filename().string().c_str(), b.Name);
    }
}

struct Case {
    const char* Name;
    void (*Fn)(const co::CoopBuild&);
};

}  // namespace

int main() {
    const Case cases[] = {
        {"install and uninstall", TestInstall},
        {"capacity table of the build", TestCapacityTable},
        {"build tables are distinct", TestBuildsAreDistinct},
        {"off is transparent", TestOffIsTransparent},
        {"spawn", TestSpawn},
        {"input and scopes", TestInputAndScopes},
        {"port source", TestPortSource},
        {"drop in and out", TestDropIn},
        {"grab objects", TestGrabObjects},
        {"camera", TestCamera},
        {"pit look-ahead", TestPitLookAhead},
        {"death and shared lives", TestDeathAndLives},
        {"P2 sits out", TestSitsOut},
        {"disable and uninstall", TestDisableAndUninstall},
        {"save state", TestSaveState},
        {"states across sessions", TestStateAcrossSessions},
        {"no-damage query", TestNoDamageQuery},
        {"faults", TestFaults},
        {"scene lifetime", TestSceneLifetime},
        {"P2 touches P1", TestP2TouchesP1},
        {"bubble camera", TestBubbleCamera},
        {"leash warp", TestLeashWarp},
        {"P1 hidden", TestP1Hidden},
        {"out of play", TestOutOfPlay},
        {"game scale", TestGameScale},
        {"tick from P2", TestTickFromP2},
        {"creation during a load", TestCreationDuringLoad},
        {"save while loading", TestSaveWhileLoading},
        {"restore determinism", TestRestoreDeterminism},
        {"block bytes", TestPersistBytes},
        {"relearn window", TestRelearnWindow},
        {"probe sampler", TestProbe},
        {"slope is not a fall", TestSlopeIsNotAFall},
        {"world map load, co-op off", TestWorldMapLoadOff},
        {"P2 first, block load", TestP2FirstBlockLoad},
        {"load at creation, any history", TestLoadAtCreationHistory},
        {"P1 moves twice", TestP1MovesTwice},
        {"fault in a P2 tick", TestFaultInP2Tick},
        {"warp waits for play", TestWarpWaitsForPlay},
        {"course lost without V8", TestLostCourse},
        {"co-op off hands the camera back", TestCoopOffCamera},
        {"load with a scope open", TestLoadWithScopeOpen},
        {"manual bubble and touch-pop", TestManualBubbleAndTouchPop},
        {"bubble touch geometry (torso window)", TestBubbleTouchesTorsoGeometry},
        {"death bubble: small hop vs real jump", TestDeathBubbleSmallHopVersusRealJump},
        {"touch-pop generous side hit", TestTouchPopGenerousSideHit},
        {"fatal enemy hit intercept and revive", TestFatalEnemyHitInterceptAndRevive},
        {"revive grace, blink visibility, and HUD refresh", TestReviveGraceBlinkVisibilityAndHudRefresh},
        {"smooth bubble glide and sub-area snap", TestSmoothBubbleGlideAndSubAreaSnap},
        {"resource category lifecycle and P1-dead HUD", TestResourceCategoryAndP1DeadHud},
        {"player bounce, solid bump, and Luigi scope", TestPlayerBounceSolidBumpAndCharacterScope},
        {"equal players and zero camera snap", TestEqualPlayersAndZeroCameraSnap},
        {"a save state carries the block", TestStateCarriesBlock},
        {"Player 1 leads after a warp of its own", TestPlayer1WarpLeads},
        {"no Player 1 bubble once the course left play", TestNoPlayer1BubbleOutOfPlay},
        {"requests that meet in one frame", TestRequestsInOneFrame},
        {"character flag after a load", TestCharacterFlagAfterLoad},
        {"climb objects scope P2", TestClimbObjectsScopeP2},
        {"simultaneous Mario & Luigi voices and safety", TestSimultaneousVoicesAndSafety},
        {"pit death and no join/rescue invuln", TestPitDeathAndNoJoinRescueInvuln},
        {"world map P2 partner follow", TestWorldMapPartnerFollow},
        {"vertical leash and pipe bind lead", TestVerticalLeashAndPipeBindLead},
        {"TreeAChild, Telescope, and pipe filter", TestTreeAChildTelescopeAndPipeFilter},
        {"Flip-Swap, stage triggers, and cannons", TestFlipSwapStageTriggersAndCannons},
        {"deferred Mario and Luigi voice routing", TestDeferredVoiceRouting},
        {"safe respawn, Collider::reset, double death, and CamMain-only",
         TestSafeRespawnColliderDoubleDeathAndCamMainOnly},
        {"Build 5: active bind (+0x8C) and interaction gating",
         TestBuild5ActiveBindAndInteractionGate},
        {"Build 5: equal warp pipes/doors/boxes, mutex, CameraArea, and bring-along",
         TestBuild5EqualWarpPipesDoorsAndBoxes},
        {"Build 5: reserve item requester routing and cached O(1) Mario/Luigi voices",
         TestBuild5ReserveItemAndCachedVoices},
        {"Build 6: Trampoline/Rope/Tree/GoalPole/Pause/LongJump/Telescope/Haptics",
         TestBuild6CoopFixes},
        {"Audit safety: null checks, deferred V8 category removal, and teardown pruning",
         TestAuditSafetyNullAndTeardownPruning},
        {"bubble seat offset per character", TestBubbleSeatOffsetPerCharacter},
        {"P2 player SE scope gate", TestScopeP2PlayerSeGate},
        {"triggered platforms wait for both players", TestTriggeredPlatformsWaitForBothPlayers},
        {"per-frame idle and hot-hook fast paths", TestPerfFastPaths},
        {"GBAtemp #7 voice pitch isolation across Small/Super co-op", TestVoicePitchIsolationGbaTemp7},
        {"GBAtemp #9/#10 bubble entry centering, steady anchor, and drop pop",
         TestBubbleCenteringAndPopGbaTemp9And10},
    };
    for (const co::CoopBuild& build : co::kCoopBuilds) {
        for (const Case& c : cases) {
            const int before = gFailures;
            std::printf("%s: %s\n", build.Name, c.Name);
            c.Fn(build);
            std::printf("  %s\n", gFailures == before ? "ok" : "FAILED");
        }
    }
    TestRealCodeBinParity();
    std::printf("%d checks, %d failures\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
