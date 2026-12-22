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
#include <cstring>
#include <algorithm>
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

// The allow objects keep their own receiveMsg; the trampoline stands for them.
constexpr uint32_t kTrampolineSlot = 0x003C55E4U;
constexpr uint32_t kTrampolineEu = 0x0012725CU;
constexpr uint32_t kTitleFromCourse = 0x00125AA8U - 0x0012355CU;  // offsets 3.1

// The read-only segment (exheader, same in all three regions): every patched
// vtable slot is in it.
constexpr uint32_t kRodataBegin = 0x003A2000U;
constexpr uint32_t kRodataEnd = 0x003A2000U + 0x0003EE50U;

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
            const sc::Vec3 focus = CourseLive ? Pos(P1) : sc::Vec3{100.0F, 0.0F, 0.0F};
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
        const uint32_t o = SceneAlloc(0x80U);
        M.S(o, receiveSlot - co::kVtReceiveMsg);
        return o;
    }

    void Def(uint32_t pc, std::function<uint32_t()> fn) { mFns[pc] = std::move(fn); }

  private:

    void Boot() {
        CtrlVt = B.CtrlUpdate.Slot - co::kVtCtrlUpdate;
        PlayerVt = B.PlayerInit.Slot - co::kVtInit;
        TrampolineOriginal = IsUsa() ? kTrampolineEu - 8U : kTrampolineEu;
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
        SceneVt = B.StageSceneDelete.Slot - co::kVtSceneDelete;
        for (const co::SlotHook& g : B.GrabFilter) {
            M.S(g.Slot, g.Original);
        }
        M.S(kTrampolineSlot, TrampolineOriginal);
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
            M.S(p + co::kActorPoseKeeper, SceneAlloc(0x20U));
            const uint32_t holder = SceneAlloc(0x40U);
            M.S(p + co::kPlayerStateHolder, holder);
            M.S(holder + co::kStateHolderNoDamage, SceneAlloc(12U));
            const uint32_t state = SceneAlloc(0x18U);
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
            if (Cpu[1] != co::kGrabMessageId) {
                return 0U;
            }
            M.S(o + kObjBound, M.W(M.W(B.AppPtr) + co::kAppPlayerActor));
            M.S(o + kObjGrabs, M.W(o + kObjGrabs) + 1U);
            return 1U;
        };
        for (const co::SlotHook& g : B.GrabFilter) {
            Def(g.Original, objReceive);
        }
        Def(TrampolineOriginal, objReceive);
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
    CHECK(all.size() == co::CoopHooks::kSlotCount);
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
    const uint32_t trampoline = g.MakeObject(kTrampolineSlot);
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
    // Player 1 still grabs every one of them, as itself.
    g.Touch.clear();
    for (uint32_t o : filtered) {
        g.Touch.emplace_back(g.P1, o);
    }
    g.Frame();
    for (uint32_t o : filtered) {
        CHECK(g.M.W(o + kObjBound) == g.P1 && g.M.W(o + kObjGrabs) == 1U);
    }
    CHECK(g.M.W(g.P1 + kRecHandled) == b.GrabFilter.size());
    CHECK(r.H.Stats().GrabsFiltered == b.GrabFilter.size());
    // Other messages from P2 still reach the filtered objects.
    g.Touch = {{p2, filtered[0]}};
    g.AttackMsg = 12U;
    g.Frame();
    CHECK(g.M.W(filtered[0] + kObjMsgs) == 2U && g.M.W(filtered[0] + kObjBound) == g.P1);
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
    g.M.SF(p2 + kRecFall, -3.0F);
    for (int i = 0; i < 12; ++i) {
        g.Frame();
        CHECK(g.Pos(p2).y >= g.DeathY);  // never reaches the death area
    }
    CHECK(g.Dead(p2) && r.H.State() == co::P2State::Hidden);
    CHECK(r.H.Stats().DeathAreaAhead == 1U && r.H.Stats().Hidden == 1U);
    CHECK(g.LastAreaPoint >= kStackBase && g.LastAreaPoint < kStackBase + kStackSize);
    CHECK(g.Lives() == 5);
    // Out of the bubble: not before the delay, then on P2's own button.
    g.M.SF(p2 + kRecFall, 0.0F);
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frame();
    r.H.SetPort1({});
    g.Frames(10);
    CHECK(g.Dead(p2));
    g.Frames(25);
    CHECK(g.Dead(p2));
    r.H.SetPort1({0x1U, 0.0F, 0.0F});
    g.Frame();
    CHECK(!g.Dead(p2) && r.H.State() == co::P2State::Active && r.H.Stats().Revived == 1U);
    CHECK(Near(g.Pos(p2), g.Pos(g.P1) + sc::Vec3{-2.0F, 0.0F, 0.0F}));
    CHECK(g.Lives() == 5 && r.H.Stats().LivesCharged == 0U);  // a pit is not a death
    g.Frame();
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
        CHECK(r.G.Dead(p2) && r.G.Pos(p2).y >= r.G.DeathY && Clean(r.G));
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
    const uint32_t pole = g.MakeObject(b.GrabFilter[9].Slot);  // the goal pole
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
// own, P2 keeps playing, nothing asks for a rescue; back in play, the
// framing and the leash come back.
void TestOutOfPlay(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    g.M.SV(g.Trans(p2), g.Pos(g.P1) + sc::Vec3{30.0F, 0.0F, 0.0F});
    g.Frames(60);
    const sc::Vec3 game = g.Pos(g.P1) + sc::Vec3{0.0F, 5.0F, 20.0F};
    auto eye = [&] { return g.M.V(g.BasisCam + co::kLookAtPos); };
    CHECK(sc::Length(eye() - game) > 10.0F);
    g.SetSceneNerve(b.CourseNervePlay + 4U);  // the next nerve object: not play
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
    CHECK(r.H.Stats().Warped == 1U && Near(g.Pos(p2), g.Pos(g.P1) + sc::Vec3{-2.0F, 0.0F, 0.0F}, 1.0F));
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
    g.SetSceneNerve(b.CourseNervePlay + 4U);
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
        m.G.M.S(m.G.M.W(m.G.SceneObj + co::kSceneNerveKeeper) + co::kKeeperNerve, b.CourseNervePlay + 4U);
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
    q.G.M.S(q.G.M.W(q.G.SceneObj + co::kSceneNerveKeeper) + co::kKeeperNerve, b.CourseNervePlay + 4U);
    q.G.Frames(60);
    const sc::Vec3 qGame = q.G.Pos(q.G.P1) + sc::Vec3{0.0F, 5.0F, 20.0F};
    CHECK(q.H.Stats().Relearnt == 1U && q.H.Scene() == 0U && q.H.Stats().CameraOutOfPlay == 0U);
    CHECK(sc::Length(q.G.M.V(q.G.BasisCam + co::kLookAtPos) - qGame) > 10.0F && Clean(q.G));
}

// Past the leash: P2 is put next to P1 without a bubble.
void TestLeashWarp(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    g.M.SV(g.Trans(p2), g.Pos(g.P1) + sc::Vec3{55.0F, 0.0F, 0.0F});
    g.Frame();
    CHECK(r.H.Stats().Warped == 1U && !g.Dead(p2) && r.H.State() == co::P2State::Active);
    CHECK(Near(g.Pos(p2), g.Pos(g.P1) + sc::Vec3{-2.0F, 0.0F, 0.0F}));
    g.Frames(5);
    CHECK(r.H.Stats().Warped == 1U && r.H.Stats().Hidden == 0U && Clean(g));
}

// P1 hidden (in a pipe, or its miss): the executor still calls its
// movement, so the tick keeps running and P2 keeps playing; a rescue puts
// P2 next to where P1 is hidden.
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
    CHECK(r.H.Stats().Warped == 1U && Near(g.Pos(p2), p1At + sc::Vec3{-2.0F, 0.0F, 0.0F}, 1.0F));
    g.M.S(g.P1 + co::kActorDeadFlag, g.M.W(g.P1 + co::kActorDeadFlag) & ~0xFFU);
    r.H.SetPort1({});
    g.Frames(3);
    CHECK(r.H.Stats().Ticks == ticks + 8U && r.H.State() == co::P2State::Active && Clean(g));
}

// The engine's defaults are in the game's units (a player about 100 tall),
// and the framing settings reach the shared camera.
void TestGameScale(const co::CoopBuild& b) {
    const co::HookConfig game;
    CHECK(game.SpawnOffsetX >= 60.0F && game.ReviveOffsetX == 0.0F &&
          game.ReviveOffsetY >= 0.0F && game.ReviveGraceSteps >= 8U && game.PlayerRadius >= 40.0F);
    CHECK(game.FallExtraDrop >= 20.0F && game.Framing.LeashDistance >= 1000.0F);
    CHECK(game.Framing.MaxExtraDistance >= 500.0F);
    co::HookConfig cfg = ModelConfig();
    cfg.Framing.LeashDistance = 10.0F;
    Rig r(b, cfg);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    g.M.SV(g.Trans(p2), g.Pos(g.P1) + sc::Vec3{12.0F, 0.0F, 0.0F});  // inside the default 40
    g.Frame();
    CHECK(r.H.Stats().Warped == 1U && !g.Dead(p2) && Clean(g));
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
        for (int i = 0; i < 12; ++i) {
            g.Frame();
            CHECK(g.Pos(p2).y >= g.DeathY);
        }
        CHECK(g.Dead(p2) && r.H.State() == co::P2State::Hidden && r.H.Stats().DeathAreaAhead == 1U);
        g.M.SF(p2 + kRecFall, 0.0F);
        g.Frames(40);
        r.H.SetPort1({0x1U, 0.0F, 0.0F});
        g.Frames(2);
        CHECK(!g.Dead(p2) && r.H.State() == co::P2State::Active && r.H.Stats().Revived == 1U);
        CHECK(r.H.Stats().Ticks == ticks + 56U && r.H.Stats().TicksFromP2 == 56U && Clean(g));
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
    g.SetSceneNerve(b.CourseNervePlay + 4U);  // the play gate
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

// Walking down a slope just above a death area is not a fall: the extra
// drop waits for a fall speed (FallDropMinSpeed); a real fall still gets it.
void TestSlopeIsNotAFall(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    g.DeathY = g.Pos(p2).y - 0.9F;  // within the extra drop, beyond the look-ahead
    g.M.SF(p2 + kRecFall, -0.02F);
    g.Frames(8);
    CHECK(!g.Dead(p2) && r.H.Stats().DeathAreaAhead == 0U);
    // A real fall (0.6 a step, over the 0.5 threshold) with the area 2.0
    // below: the look-ahead alone reaches 1.2, so only the extra drop (1.0)
    // sees it this frame.
    g.DeathY = g.Pos(p2).y - 100.0F;
    g.M.SF(p2 + kRecFall, -0.6F);
    g.Frame();
    CHECK(!g.Dead(p2) && r.H.Stats().DeathAreaAhead == 0U);
    g.DeathY = g.Pos(p2).y - 2.0F;
    g.Frame();
    CHECK(g.Dead(p2) && r.H.Stats().DeathAreaAhead == 1U && g.Pos(p2).y >= g.DeathY);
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

// A warp the camera asked for just before the scene left normal play
// waits for play to come back.
void TestWarpWaitsForPlay(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    g.CreateCourse();
    g.Frame();
    const uint32_t p2 = r.H.Player2();
    g.M.SV(g.Trans(p2), g.Pos(g.P1) + sc::Vec3{55.0F, 0.0F, 0.0F});  // past the leash
    g.AfterCamera = [&g, &b] { g.SetSceneNerve(b.CourseNervePlay + 4U); };
    g.Frame();
    g.AfterCamera = nullptr;
    CHECK(r.H.Stats().Warped == 0U && !g.Dead(p2));
    g.Frames(3);
    CHECK(r.H.Stats().Warped == 0U && !g.Dead(p2));
    g.SetSceneNerve(b.CourseNervePlay);
    g.Frame();
    CHECK(r.H.Stats().Warped == 1U && Near(g.Pos(p2), g.Pos(g.P1) + sc::Vec3{-2.0F, 0.0F, 0.0F}, 1.0F) && Clean(g));
    // Asked for just before the staging, and P2 walks back meanwhile: the
    // request is dropped, so play resumes with P2 where it stands.
    g.M.SV(g.Trans(p2), g.Pos(g.P1) + sc::Vec3{55.0F, 0.0F, 0.0F});
    g.AfterCamera = [&g, &b] { g.SetSceneNerve(b.CourseNervePlay + 4U); };
    g.Frame();
    g.AfterCamera = nullptr;
    g.Frames(20);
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
    // Release L+R; let bubble glide overhead for 25 frames while P1 stands on the ground.
    r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
    g.Frames(25);
    r.H.Update(g.M);
    CHECK(r.H.State() == co::P2State::Hidden && r.H.Stats().TouchPops == 0U);
    const auto snap = r.H.HudSnapshot();
    CHECK(snap.InCourse && snap.CamValid && snap.BubblePosValid);
    CHECK(snap.BubblePos.y > snap.P1Pos.y + 100.0F);
    // P1 jumps up into the hovering bubble -> touch-to-pop!
    const sc::Vec3 p1Base = g.Pos(g.P1);
    g.M.SV(g.Trans(g.P1), {p1Base.x, p1Base.y + 95.0F, p1Base.z});
    g.Frame();
    r.H.Update(g.M);
    CHECK(r.H.State() == co::P2State::Active && !g.Dead(p2));
    CHECK(r.H.Stats().TouchPops == 1U && r.H.Stats().Revived == 1U);
    CHECK(r.H.HudSnapshot().PopBurstSeq == 1U && Clean(g));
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

    // Pop out: revive grace skips look-ahead DeathAreaTest for 4 steps even if P2 drops near DeathY.
    r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
    g.Frames(35);
    r.H.SetPort1({1U, 0.0F, 0.0F, true, true, true});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Active && r.H.Stats().Revived == 1U);
    r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
    const uint64_t areaBefore = g.AreaCalls;
    g.DeathY = g.Pos(p2).y + 5.0F; // would falsely trigger look-ahead without grace
    for (int i = 0; i < 4; ++i) {
        g.Frame();
        CHECK(r.H.State() == co::P2State::Active && g.AreaCalls == areaBefore);
    }
    // On step 5 (grace expired), look-ahead resumes and catches the death area.
    g.Frame();
    CHECK(g.AreaCalls == areaBefore + 1U && r.H.Stats().DeathAreaAhead == 1U);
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

// Verify P2 opposite-character ResourceCategory lifecycle (add on SceneHeapResource in V3,
// remove before StageSceneDelete in V8), P1-dead HUD hiding (TOO BAD! screen), and
// CoopProbe::FormatLiveLine output.
void TestResourceCategoryAndP1DeadHud(const co::CoopBuild& b) {
    Rig r(b);
    Guest& g = r.G;
    // Wire App + 0x18 -> HeapHolderPtr -> HeapHolder -> SceneResourceHeap (+0x0C).
    const uint32_t hhPtr = g.Alloc(8U);
    const uint32_t hh = g.Alloc(0x20U);
    const uint32_t sceneResHeap = 0x1A2B3C40U;
    g.M.S(g.App + co::kAppHeapHolder, hhPtr);
    g.M.S(hhPtr, hh);
    g.M.S(hh + co::kHeapHolderSceneResource, sceneResHeap);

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

    std::vector<std::tuple<uint32_t, std::string, uint32_t>> seLog;
    std::vector<std::tuple<uint32_t, std::string, uint32_t>> animLog;
    g.Def(kFnStartSe, [&] {
        seLog.emplace_back(g.Cpu[0], readSafeString(g.Cpu[1]), g.M.W(g.Save + co::kSaveLuigiFlag) & 0xFFU);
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

    // Step 3: Both brothers falling together off a ledge (relVy == 0) must NOT falsely bounce.
    g.M.SV(g.Trans(p1), sc::Vec3{300.0F, 120.0F, 0.0F});
    g.M.SV(p1Prop + co::kPropVelocity, sc::Vec3{0.0F, -12.0F, 0.0F});
    g.M.SV(g.Trans(p2), sc::Vec3{300.0F, 0.0F, 0.0F});
    g.M.SV(p2Prop + co::kPropVelocity, sc::Vec3{0.0F, -12.0F, 0.0F});
    g.Frame();
    CHECK(r.H.Stats().PlayerBounces == 0U && g.M.W(p1Trig) == 0U);

    // Step 4: P1 (Mario) head-stomps P2 (Luigi) while P2 stands grounded!
    seLog.clear();
    animLog.clear();
    g.M.S(p1Trig, 0U);
    g.M.SV(g.Trans(p1), sc::Vec3{400.0F, 125.0F, 0.0F});
    g.M.SV(p1Prop, sc::Vec3{400.0F, 125.0F, 0.0F});
    g.M.SV(p1Prop + co::kPropVelocity, sc::Vec3{0.0F, -14.0F, 0.0F});
    g.M.SV(g.Trans(p2), sc::Vec3{410.0F, 0.0F, 0.0F});
    g.M.SV(p2Prop, sc::Vec3{410.0F, 0.0F, 0.0F});
    g.M.SV(p2Prop + co::kPropVelocity, sc::Vec3{0.0F, 0.0F, 0.0F});
    g.Frame();
    CHECK(r.H.Stats().PlayerBounces == 1U && bounceEvents == 1U);
    CHECK((g.M.W(p1Trig) & (1U << co::kTriggerTrampleBit)) != 0U);
    CHECK(seLog.size() == 2U && std::get<0>(seLog[0]) == p1Se &&
          std::get<1>(seLog[0]) == "SeSyBeatEnemySequentially" && std::get<2>(seLog[0]) == 0U);
    CHECK(std::get<0>(seLog[1]) == p2Se && std::get<1>(seLog[1]) == "SePvSquat" &&
          std::get<2>(seLog[1]) == 1U);
    CHECK(animLog.size() == 1U && std::get<0>(animLog[0]) == p2Anim &&
          std::get<1>(animLog[0]) == "SquatLand" && std::get<2>(animLog[0]) == 1U);
    CHECK(g.M.W(g.Save + co::kSaveLuigiFlag) == 0x11223300U);

    // Step 5: Cooldown blocks immediate double-bounce on the very next frame.
    g.M.S(p1Trig, 0U);
    g.Frame();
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
    g.M.SV(g.Trans(p2), sc::Vec3{505.0F, 130.0F, 0.0F});
    g.M.SV(p2Prop, sc::Vec3{505.0F, 130.0F, 0.0F});
    g.M.SV(p2Prop + co::kPropVelocity, sc::Vec3{0.0F, -10.0F, 0.0F});
    g.Frame();
    CHECK(r.H.Stats().PlayerBounces == 2U && bounceEvents == 2U);
    CHECK((g.M.W(p2Trig) & (1U << co::kTriggerTrampleBit)) != 0U);
    CHECK(seLog.size() == 2U && std::get<0>(seLog[0]) == p2Se &&
          std::get<1>(seLog[0]) == "SeSyBeatEnemySequentially" && std::get<2>(seLog[0]) == 1U);
    CHECK(std::get<0>(seLog[1]) == p1Se && std::get<1>(seLog[1]) == "SePvSquat" &&
          std::get<2>(seLog[1]) == 0U);
    CHECK(animLog.size() == 1U && std::get<0>(animLog[0]) == p1Anim &&
          std::get<1>(animLog[0]) == "SquatLand" && std::get<2>(animLog[0]) == 0U);
    CHECK(g.M.W(g.Save + co::kSaveLuigiFlag) == 0x11223300U && Clean(g));

    // Step 7: Manual bubble (L+R) plays SM3DL's bubbly tuck-in SFX; popping out (A)
    // plays SM3DL's bubbly pop-out SFX + P2's real character voice (Luigi flag=1).
    seLog.clear();
    r.H.SetPort1({co::kGameBubbleChordMask, 0.0F, 0.0F});
    g.Frame();
    CHECK(r.H.State() == co::P2State::Hidden && r.H.Stats().ManualBubbles == 1U);
    CHECK(seLog.size() == 1U && std::get<0>(seLog[0]) == p2Se &&
          std::get<1>(seLog[0]) == "SeSyItemGoIntoStock" && std::get<2>(seLog[0]) == 1U);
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
          std::get<2>(seLog[1]) == 1U);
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

    // 6. P2 runs ahead with stick while P1 stands still past leash -> P1 warps to P2 (equal leadership)!
    g.HwStickX = 0.0F;
    r.H.SetPort1({0U, 1.0F, 0.0F, true, true, true});
    g.M.SV(g.Trans(p2), g.Pos(p1) + sc::Vec3{55.0F, 0.0F, 0.0F});
    const uint64_t warpsBefore = r.H.Stats().Warped;
    g.Frames(2);
    CHECK(r.H.Stats().Warped == warpsBefore + 1U);
    CHECK(std::fabs(g.Pos(p1).x - g.Pos(p2).x) < 5.0F);
    r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});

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
        g.Frames(2);
        CHECK(r.H.Stats().P1Jumps == 1U && r.H.Stats().Warped == 1U);
        CHECK(Near(g.Pos(p1), exit, 0.0F));  // Player 1 stays where the pipe put it
        CHECK(std::fabs(g.Pos(p2).x - exit.x) < 5.0F && r.H.State() == co::P2State::Active);
        CHECK(!r.H.Player1Bubbled() && !g.Dead(p1) && !g.Dead(p2));
        // While Player 1 leads, Player 2 running past the leash is the one brought back.
        g.M.SV(g.Trans(p2), g.Pos(p1) + sc::Vec3{55.0F, 0.0F, 0.0F});
        g.Frames(2);
        CHECK(r.H.Stats().Warped == 2U && Near(g.Pos(p1), exit, 0.0F));
        CHECK(std::fabs(g.Pos(p2).x - exit.x) < 5.0F);
        // After the lead time the players are equal again: Player 2 moving,
        // Player 1 idle and past the leash, Player 1 is brought to Player 2.
        r.H.SetPort1({0U, 0.0F, 0.0F, true, true, true});
        g.Frames(40);
        r.H.SetPort1({0U, 1.0F, 0.0F, true, true, true});
        g.Frames(2);  // the shadow controller holds Player 2's stick from here
        g.M.SV(g.Trans(p2), g.Pos(p1) + sc::Vec3{55.0F, 0.0F, 0.0F});
        g.Frames(2);
        CHECK(r.H.Stats().Warped == 3U && std::fabs(g.Pos(p1).x - g.Pos(p2).x) < 5.0F);
        CHECK(g.Pos(p1).x > exit.x + 40.0F);
        // That move was the engine's: it is not taken for a trip of Player 1's.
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
        // Off: the old rule, whoever moves leads.
        co::HookConfig off = cfg;
        off.P1WarpStepDistance = 0.0F;
        Rig r(b, off);
        Guest& g = r.G;
        g.CreateCourse();
        g.Frame();
        g.HwStickX = 0.0F;
        r.H.SetPort1({0U, 1.0F, 0.0F, true, true, true});
        g.Frames(4);
        g.M.SV(g.Trans(g.P1), g.Pos(g.P1) + sc::Vec3{200.0F, 0.0F, 0.0F});
        g.Frames(2);
        CHECK(r.H.Stats().P1Jumps == 0U && r.H.Stats().Warped == 1U);
        CHECK(std::fabs(g.Pos(g.P1).x - g.Pos(r.H.Player2()).x) < 5.0F && g.Pos(g.P1).x < 100.0F);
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
    };
    for (const co::CoopBuild& build : co::kCoopBuilds) {
        for (const Case& c : cases) {
            const int before = gFailures;
            std::printf("%s: %s\n", build.Name, c.Name);
            c.Fn(build);
            std::printf("  %s\n", gFailures == before ? "ok" : "FAILED");
        }
    }
    std::printf("%d checks, %d failures\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
