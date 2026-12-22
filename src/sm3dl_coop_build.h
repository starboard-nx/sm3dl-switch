// sm3dl_coop_build.h: per-region guest addresses for 3D Land co-op.
//
// Generated from one table of Europe values and
// checked word by word against the Europe, Japan and North America code.bin
// images: every slot holds the listed original, every code address matches
// a 12-word signature, data is identical. Region rule: Japan equals Europe;
// North America code is Europe minus 8; data, bss and vtable slot addresses
// are the same in all three. docs/coop/README.md says what each group is for.
//
// Korea, Taiwan and China are one build: their code.bin images differ in
// three region words only (0x0010067C, 0x0011AE6C, 0x0011BC80), none of them
// in this table. That build links the same game code against newer system
// libraries, in another order, so it has no shift rule: each entry was found
// by its Europe signature (code), by the vtable around it (slots) or by the
// code that loads it (data), and each slot was read back from the image.
// Every hooked function is word for word the Europe one apart from branch
// targets and literal addresses, except: the controller sample reads the pad
// device 8 bytes further on (not a Controller field), the player init drops
// one call, and the course scene destructor makes one more call.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace sm3dl::coop {

struct SlotHook {
    uint32_t Slot = 0U;      // guest address of the vtable word
    uint32_t Original = 0U;  // what it must hold before we patch it
};

// Capacity bumps for SM3DL's static ExecuteTable player update/draw lists.
// Addr is the Europe address; CoopBuild::ExecuteTableShift moves the table.
// Single-player SM3DL sizes e.g. Player[Movement] to 1 and PlayerModel to 8
// (~7 models per player), which overflows the fixed array when P2 registers.
struct TableCapacityPatch {
    uint32_t Addr = 0U;      // guest .rodata address of entry's MaxCapacity word
    uint32_t Original = 0U;  // expected single-player capacity
    uint32_t Expanded = 0U;  // safe two-player capacity
};

inline constexpr std::array<TableCapacityPatch, 13> kExecuteTableCapacityPatches{{
    {0x003A916CU, 1U, 4U},   // Update[28]: Player[Movement]
    {0x003A917CU, 8U, 16U},  // Update[29]: Player
    {0x003A918CU, 8U, 24U},  // Update[30]: PlayerModel
    {0x003A919CU, 32U, 64U}, // Update[31]: PlayerDeco
    {0x003A91ACU, 8U, 24U},  // Update[32]: PlayerDeco2
    {0x003A924CU, 16U, 32U}, // Update[42]: SilhouetteModel
    {0x003A926CU, 8U, 16U},  // Update[44]: Shadow[Movement]
    {0x003A928CU, 8U, 24U},  // Update[46]: PlayerShadowVolume
    {0x003A94FCU, 8U, 24U},  // Draw3[21]:  PlayerShadowVolume
    {0x003A952CU, 8U, 16U},  // Draw3[24]:  Player
    {0x003A953CU, 8U, 24U},  // Draw3[25]:  PlayerModel
    {0x003A954CU, 32U, 64U}, // Draw3[26]:  PlayerDeco
    {0x003A955CU, 8U, 24U},  // Draw3[27]:  PlayerDeco2
}};

// Message id with which a player grabs or enters an object (docs/coop/README.md, grab objects).
inline constexpr uint32_t kGrabMessageId = 56U;

// Struct offsets and sizes: identical in all three regions. All verified in
// the code except where marked [inferred].
inline constexpr uint32_t kAppHeapHolder = 0x18U;      // app: HeapHolder** (*(*app+0x18)+0x0C = SceneHeapResource)
inline constexpr uint32_t kHeapHolderSceneResource = 0x0CU; // HeapHolder: SceneHeapResource*
inline constexpr uint32_t kAppSceneHolder = 0x54U;     // app: SceneHolder
inline constexpr uint32_t kAppPlayerActor = 0x5CU;     // app: the PlayerActor pointer ("the player")
inline constexpr uint32_t kMgrControllerCount = 0xD0U; // ControllerManager: controller count
inline constexpr uint32_t kMgrControllerArray = 0xD8U; // ControllerManager: Controller** array
inline constexpr uint32_t kControllerSize = 0x15CU;    // Controller object size
inline constexpr uint32_t kCtrlTrigger = 0x4U;         // Controller: trigger mask
inline constexpr uint32_t kCtrlRelease = 0x8U;         // Controller: release mask [inferred]
inline constexpr uint32_t kCtrlHold = 0x110U;          // Controller: hold mask (game bits)
inline constexpr uint32_t kCtrlStickX = 0x11CU;        // Controller: left stick x (float)
inline constexpr uint32_t kCtrlStickY = 0x120U;        // Controller: left stick y (float)
inline constexpr uint32_t kCtrlClearBegin = 0x124U;    // Controller: first word V2 zeroes
inline constexpr uint32_t kCtrlClearEnd = 0x130U;      // Controller: last word V2 zeroes (inclusive)
inline constexpr uint32_t kCtrlManager = 0x138U;       // Controller: its manager, stored by the ctor (0x002D9778)
inline constexpr uint32_t kPlayerActorSize = 0x15CU;   // PlayerActor object size
inline constexpr uint32_t kActorPoseKeeper = 0x14U;    // LiveActor: pose keeper; trans at *(actor+0x14)+4
inline constexpr uint32_t kPoseTrans = 0x4U;           // pose keeper: trans (Vec3)
inline constexpr uint32_t kActorDeadFlag = 0x54U;      // LiveActor: dead flag (byte)
inline constexpr uint32_t kPlayerStateHolder = 0x74U;  // PlayerActor: state holder; +0x38 is PlayerNoDamage
inline constexpr uint32_t kStateHolderProp = 0x00U;    // state holder: PlayerProperty* (+0 trans, +0x24 vel)
inline constexpr uint32_t kPropVelocity = 0x24U;       // PlayerProperty: velocity (Vec3)
inline constexpr uint32_t kStateHolderTrigger = 0x20U; // state holder: PlayerTrigger* (+0 bitmask)
inline constexpr uint32_t kTriggerTrampleBit = 1U;     // PlayerTrigger bit 1: native TrampleJump bounce
inline constexpr uint32_t kStateHolderNoDamage = 0x38U; // state holder: PlayerNoDamage component
inline constexpr uint32_t kStateHolderFigureDirector = 0x40U; // state holder: PlayerFigureDirector (+0 = figure enum)
inline constexpr uint32_t kPlayerAnimator = 0x7CU;     // PlayerActor: PlayerAnimator*
inline constexpr uint32_t kAnimatorStartActionSlot = 0x08U; // PlayerAnimator vtable: startAction(&SafeString)
inline constexpr uint32_t kPlayerSeKeeper = 0x80U;     // PlayerActor: PlayerSeKeeper*
inline constexpr uint32_t kSeKeeperStartSeSlot = 0x0CU; // PlayerSeKeeper vtable: startSe(&SafeString)
inline constexpr uint32_t kNoDamageFlagsOffset = 0x4U; // PlayerNoDamage: 3 bool flags (+4..+6)
inline constexpr uint32_t kNoDamageTimerOffset = 0x8U; // PlayerNoDamage: blink/invuln timer
inline constexpr uint32_t kFigureMini = 1U;            // PlayerFigure enum: Small Mario/Luigi
inline constexpr uint32_t kMsgEnemyAttack = 45U;       // receiveMsg: enemy contact attack
inline constexpr uint32_t kMsgEnemyAttackNeedle = 50U; // receiveMsg: needle/spike attack
inline constexpr uint32_t kMsgPlayerDamage = 53U;      // receiveMsg: general player damage
inline constexpr uint32_t kPlayerCameraBasis = 0x84U;  // PlayerActor: camera basis passed to the ctor
inline constexpr uint32_t kPlayerStateObject = 0x98U;  // PlayerActor: state object; vtable +0x4 = is dead
inline constexpr uint32_t kStateIsDeadSlot = 0x4U;     // state object vtable: is dead
inline constexpr uint32_t kPlayerModelHolder = 0xA4U;  // PlayerActor: PlayerModelHolder*
inline constexpr uint32_t kModelHolderShowSlot = 0x4U; // PlayerModelHolder vtable: showModel
inline constexpr uint32_t kModelHolderHideSlot = 0x8U; // PlayerModelHolder vtable: hideModel
inline constexpr uint32_t kModelHolderArray = 0x10U;   // PlayerModelHolder: PlayerModel* array
inline constexpr uint32_t kModelHolderActiveIndex = 0x2CU; // PlayerModelHolder: active model index
inline constexpr uint32_t kModelHolderHiddenFlag = 0x31U; // PlayerModelHolder: mIsHidden byte (+49)
inline constexpr uint32_t kConstHolderActive = 0x10U;  // PlayerConst holder: active constants pointer
inline constexpr uint32_t kSaveLuigiFlag = 0x10U;      // save file: playing as Luigi (int8; setter 0x00251CC0)
inline constexpr uint32_t kSaveLives = 0x3EU;          // save file: lives (int16)
inline constexpr uint32_t kLookAtPos = 0x34U;          // LookAtCamera: eye position
inline constexpr uint32_t kLookAtAt = 0x40U;           // LookAtCamera: target
inline constexpr uint32_t kLookAtUp = 0x4CU;           // LookAtCamera: up
inline constexpr uint32_t kActorMakeAliveSlot = 0x10U; // LiveActor vtable: makeActorAlive
inline constexpr uint32_t kActorMakeDeadSlot = 0x18U;  // LiveActor vtable: makeActorDead
inline constexpr uint32_t kVtSceneDelete = 0x8U;       // course scene vtable: deleting destructor
inline constexpr uint32_t kSceneNerveKeeper = 0x4U;    // course scene: its nerve keeper (vtable slot 0 returns it)
inline constexpr uint32_t kKeeperNerve = 0x4U;         // nerve keeper: the current nerve
inline constexpr uint32_t kKeeperNextNerve = 0x8U;     // nerve keeper: pending next nerve

struct CoopBuild {
    const char* Name = "";
    // Globals and data.
    uint32_t AppPtr = 0U;  // application singleton pointer (app)
    uint32_t ControllerManagerPtr = 0U;  // *(u32*) = ControllerManager
    uint32_t PlayerConstHolderPtr = 0U;  // *(u32*) = PlayerConst holder; +0x10 = active constants
    uint32_t LuigiConst = 0U;  // Luigi movement constants object
    uint32_t MarioConst = 0U;  // Mario movement constants object
    uint32_t CourseNervePlay = 0U;  // course scene play nerve object (built by 0x00382C14)
    uint32_t SafeStringVtable = 0U;  // sead::FixedSafeString vtable for ResourceSystem calls
    uint32_t LuigiCategoryStr = 0U;  // Shift-JIS "Luigi" resource category name
    uint32_t MarioCategoryStr = 0U;  // Shift-JIS "Mario" resource category name
    // Guest functions called through GuestCallChain.
    uint32_t GetGameDataHolderPc = 0U;  // GameDataHolder getter
    uint32_t GetCurrentSaveFilePc = 0U;  // current save file (fileArray + slot * 0x60)
    uint32_t ControllerAllocPc = 0U;  // allocator used for controllers: (size, 0, align)
    uint32_t ControllerCtorPc = 0U;  // Controller::Controller(ctrl, manager)
    uint32_t OperatorNewHeapPc = 0U;  // operator new(size): current heap, r1 unused
    uint32_t PlayerActorCtorPc = 0U;  // PlayerActor::PlayerActor(p, cameraBasis)
    uint32_t BuildPlayerInitBlockPc = 0U;  // fills the 3-word model/anim/param init block
    uint32_t AddResourceCategoryPc = 0U;  // al::addResourceCategory(&SafeString, maxCount, heap)
    uint32_t RemoveResourceCategoryPc = 0U;  // al::removeResourceCategory(&SafeString)
    uint32_t DeathAreaTestPc = 0U;  // bool (const Vec3* pos): inside a DeathArea
    uint32_t GetLivesPc = 0U;  // clamped lives of the current save file
    uint32_t DecLivesPc = 0U;  // lives - 1, clamped at 0
    uint32_t RefreshLivesHudPc = 0U;  // CounterMarioD flash+refresh from GetLives()
    uint32_t IsPlayingLuigiPc = 0U;  // informational: direct calls only, never hooked
    uint32_t GoalPoleCtorPc = 0U;  // informational: goal pole ctor
    // Hooks V1 to V6 and V8, and the shared damage-check slot (V7 below).
    SlotHook CtrlUpdate{};  // V1 Controller vtable +0xC update
    SlotHook CtrlSample{};  // V2 Controller vtable +0x14 sample
    SlotHook PlayerInit{};  // V3 PlayerActor vtable +0x60 init
    SlotHook PlayerMovement{};  // V4 PlayerActor vtable +0x1C movement
    SlotHook PlayerAttackSensor{};  // V5 PlayerActor vtable +0x30 attackSensor
    SlotHook PlayerReceiveMsg{};  // V5 PlayerActor vtable +0x34 receiveMsg
    SlotHook LookAtCalcView{};  // V6 LookAtCamera vtable +0x4 calcViewMtx
    SlotHook LookAtCalcViewSub{};  // V6 same, LookAtCamera subclass
    SlotHook PlayerNoDamage{};  // shared with the invincibility cheat: one dispatcher
    SlotHook StageSceneDelete{};  // V8 course scene vtable +0x8 deleting destructor
    // V3 and V6: return addresses that identify the calls we act on.
    uint32_t CourseInitReturnPc = 0U;  // V3: lr of the course scene init call; P2 spawns only here
    uint32_t TitleInitReturnPc = 0U;  // V3: lr of the title demo scene init call (a new scene)
    uint32_t ToadHouseInitReturnPc = 0U;  // V3: lr of the Toad House scene init call (a new scene)
    uint32_t CinemaInitReturnPc = 0U;  // V3: lr of the cinema scene init call (a new scene)
    uint32_t CameraBasisReturnPc = 0U;  // V6: lr of the stick-basis camera calcViewMtx call
    uint32_t CameraMainReturnPc = 0U;  // V6: lr of the main camera calcViewMtx call
    // V7: receiveMsg slots of the objects whose grab P2 must not trigger.
    std::array<SlotHook, 15> GrabFilter{};
    // Tells the builds apart when every slot holds a synthetic PC: the first
    // code word of CtrlUpdate.Original in this build (code is readable).
    uint32_t CodeCheckWord = 0U;
    // Added to every kExecuteTableCapacityPatches address in this build.
    int32_t ExecuteTableShift = 0;
};

inline constexpr std::array<CoopBuild, 3> kCoopBuilds{{
    CoopBuild{
        "Europe v0 / Japan v0",
        0x003E23C4U,  // AppPtr
        0x003E26BCU,  // ControllerManagerPtr
        0x003EFF44U,  // PlayerConstHolderPtr
        0x003EFF54U,  // LuigiConst
        0x003EFF50U,  // MarioConst
        0x003F1024U,  // CourseNervePlay
        0x003D9C3CU,  // SafeStringVtable
        0x003A8F38U,  // LuigiCategoryStr
        0x003A8F44U,  // MarioCategoryStr
        0x002913CCU,  // GetGameDataHolderPc
        0x0025BB50U,  // GetCurrentSaveFilePc
        0x002913E4U,  // ControllerAllocPc
        0x002DB26CU,  // ControllerCtorPc
        0x002932B0U,  // OperatorNewHeapPc
        0x002768ACU,  // PlayerActorCtorPc
        0x00276884U,  // BuildPlayerInitBlockPc
        0x00290834U,  // AddResourceCategoryPc
        0x001CADB8U,  // RemoveResourceCategoryPc
        0x0026D26CU,  // DeathAreaTestPc
        0x00277224U,  // GetLivesPc
        0x00138C40U,  // DecLivesPc
        0x00136818U,  // RefreshLivesHudPc
        0x00277CECU,  // IsPlayingLuigiPc
        0x00318144U,  // GoalPoleCtorPc
        SlotHook{0x003D97F0U, 0x002D9648U},  // CtrlUpdate
        SlotHook{0x003D97F8U, 0x002DB008U},  // CtrlSample
        SlotHook{0x003C6888U, 0x00131ABCU},  // PlayerInit
        SlotHook{0x003C6844U, 0x00132A60U},  // PlayerMovement
        SlotHook{0x003C6858U, 0x00130438U},  // PlayerAttackSensor
        SlotHook{0x003C685CU, 0x001302CCU},  // PlayerReceiveMsg
        SlotHook{0x003D962CU, 0x0036DE88U},  // LookAtCalcView
        SlotHook{0x003D95A8U, 0x0036DE88U},  // LookAtCalcViewSub
        SlotHook{0x003D095CU, 0x0032E3B0U},  // PlayerNoDamage
        SlotHook{0x003C52D0U, 0x001246B8U},  // StageSceneDelete
        0x0012355CU,  // CourseInitReturnPc
        0x00125AA8U,  // TitleInitReturnPc
        0x0017F3B4U,  // ToadHouseInitReturnPc
        0x0031B0F4U,  // CinemaInitReturnPc
        0x002777A0U,  // CameraBasisReturnPc
        0x00277870U,  // CameraMainReturnPc
        {{
            SlotHook{0x003C4EB4U, 0x001209FCU},  // PhotoAlbum
            SlotHook{0x003C57ACU, 0x00127C84U},  // WarpPorter
            SlotHook{0x003C6464U, 0x0012E4BCU},  // KoopaSwitch
            SlotHook{0x003C7164U, 0x0013A480U},  // GyroLauncher
            SlotHook{0x003C80F0U, 0x00141900U},  // KoopaDoorLast
            SlotHook{0x003C8740U, 0x00145530U},  // WarpAreaPoint
            SlotHook{0x003C8DF0U, 0x0014A878U},  // world warp pipe
            SlotHook{0x003D22A0U, 0x002F5670U},  // Dokan
            SlotHook{0x003D3F44U, 0x00315730U},  // Toad House door
            SlotHook{0x003D417CU, 0x00316788U},  // GoalPole
            SlotHook{0x003D440CU, 0x00318C60U},  // WarpCube
            SlotHook{0x003D44A4U, 0x0031947CU},  // WarpDoor
            SlotHook{0x003D453CU, 0x00319B64U},  // WarpLift
            SlotHook{0x003D4E14U, 0x0031EB2CU},  // KoopaDoor
            SlotHook{0x003D56D0U, 0x00323FC8U},  // Telescope
        }},
        0xE92D47F0U,  // CodeCheckWord
        0,  // ExecuteTableShift
    },
    CoopBuild{
        "North America",
        0x003E23C4U,  // AppPtr
        0x003E26BCU,  // ControllerManagerPtr
        0x003EFF44U,  // PlayerConstHolderPtr
        0x003EFF54U,  // LuigiConst
        0x003EFF50U,  // MarioConst
        0x003F1024U,  // CourseNervePlay
        0x003D9C3CU,  // SafeStringVtable
        0x003A8F38U,  // LuigiCategoryStr
        0x003A8F44U,  // MarioCategoryStr
        0x002913C4U,  // GetGameDataHolderPc
        0x0025BB48U,  // GetCurrentSaveFilePc
        0x002913DCU,  // ControllerAllocPc
        0x002DB264U,  // ControllerCtorPc
        0x002932A8U,  // OperatorNewHeapPc
        0x002768A4U,  // PlayerActorCtorPc
        0x0027687CU,  // BuildPlayerInitBlockPc
        0x0029082CU,  // AddResourceCategoryPc
        0x001CADB0U,  // RemoveResourceCategoryPc
        0x0026D264U,  // DeathAreaTestPc
        0x0027721CU,  // GetLivesPc
        0x00138C38U,  // DecLivesPc
        0x00136810U,  // RefreshLivesHudPc
        0x00277CE4U,  // IsPlayingLuigiPc
        0x0031813CU,  // GoalPoleCtorPc
        SlotHook{0x003D97F0U, 0x002D9640U},  // CtrlUpdate
        SlotHook{0x003D97F8U, 0x002DB000U},  // CtrlSample
        SlotHook{0x003C6888U, 0x00131AB4U},  // PlayerInit
        SlotHook{0x003C6844U, 0x00132A58U},  // PlayerMovement
        SlotHook{0x003C6858U, 0x00130430U},  // PlayerAttackSensor
        SlotHook{0x003C685CU, 0x001302C4U},  // PlayerReceiveMsg
        SlotHook{0x003D962CU, 0x0036DE80U},  // LookAtCalcView
        SlotHook{0x003D95A8U, 0x0036DE80U},  // LookAtCalcViewSub
        SlotHook{0x003D095CU, 0x0032E3A8U},  // PlayerNoDamage
        SlotHook{0x003C52D0U, 0x001246B0U},  // StageSceneDelete
        0x00123554U,  // CourseInitReturnPc
        0x00125AA0U,  // TitleInitReturnPc
        0x0017F3ACU,  // ToadHouseInitReturnPc
        0x0031B0ECU,  // CinemaInitReturnPc
        0x00277798U,  // CameraBasisReturnPc
        0x00277868U,  // CameraMainReturnPc
        {{
            SlotHook{0x003C4EB4U, 0x001209F4U},  // PhotoAlbum
            SlotHook{0x003C57ACU, 0x00127C7CU},  // WarpPorter
            SlotHook{0x003C6464U, 0x0012E4B4U},  // KoopaSwitch
            SlotHook{0x003C7164U, 0x0013A478U},  // GyroLauncher
            SlotHook{0x003C80F0U, 0x001418F8U},  // KoopaDoorLast
            SlotHook{0x003C8740U, 0x00145528U},  // WarpAreaPoint
            SlotHook{0x003C8DF0U, 0x0014A870U},  // world warp pipe
            SlotHook{0x003D22A0U, 0x002F5668U},  // Dokan
            SlotHook{0x003D3F44U, 0x00315728U},  // Toad House door
            SlotHook{0x003D417CU, 0x00316780U},  // GoalPole
            SlotHook{0x003D440CU, 0x00318C58U},  // WarpCube
            SlotHook{0x003D44A4U, 0x00319474U},  // WarpDoor
            SlotHook{0x003D453CU, 0x00319B5CU},  // WarpLift
            SlotHook{0x003D4E14U, 0x0031EB24U},  // KoopaDoor
            SlotHook{0x003D56D0U, 0x00323FC0U},  // Telescope
        }},
        0xE92D47F0U,  // CodeCheckWord
        0,  // ExecuteTableShift
    },
    CoopBuild{
        "Korea / Taiwan / China",
        0x003E8D30U,  // AppPtr
        0x003E90B8U,  // ControllerManagerPtr
        0x003F6B8CU,  // PlayerConstHolderPtr
        0x003F6B9CU,  // LuigiConst
        0x003F6B98U,  // MarioConst
        0x003F7CA0U,  // CourseNervePlay
        0x003D8EDCU,  // SafeStringVtable
        0x003A8098U,  // LuigiCategoryStr
        0x003A80A4U,  // MarioCategoryStr
        0x0029070CU,  // GetGameDataHolderPc
        0x0025AFB8U,  // GetCurrentSaveFilePc
        0x00290724U,  // ControllerAllocPc
        0x002D99F0U,  // ControllerCtorPc
        0x002926F8U,  // OperatorNewHeapPc
        0x00275ED8U,  // PlayerActorCtorPc
        0x00275EB0U,  // BuildPlayerInitBlockPc
        0x0028FACCU,  // AddResourceCategoryPc
        0x001CB5E0U,  // RemoveResourceCategoryPc
        0x0026C858U,  // DeathAreaTestPc
        0x00276850U,  // GetLivesPc
        0x001391B8U,  // DecLivesPc
        0x00136D90U,  // RefreshLivesHudPc
        0x00277318U,  // IsPlayingLuigiPc
        0x0031675CU,  // GoalPoleCtorPc
        SlotHook{0x003D8A8CU, 0x002D7DD0U},  // CtrlUpdate
        SlotHook{0x003D8A94U, 0x002D9790U},  // CtrlSample
        SlotHook{0x003C5AB8U, 0x00132040U},  // PlayerInit
        SlotHook{0x003C5A74U, 0x00132FD8U},  // PlayerMovement
        SlotHook{0x003C5A88U, 0x001309BCU},  // PlayerAttackSensor
        SlotHook{0x003C5A8CU, 0x00130850U},  // PlayerReceiveMsg
        SlotHook{0x003D88C8U, 0x0036C454U},  // LookAtCalcView
        SlotHook{0x003D8844U, 0x0036C454U},  // LookAtCalcViewSub
        SlotHook{0x003CFB94U, 0x0032CB84U},  // PlayerNoDamage
        SlotHook{0x003C4500U, 0x00124A24U},  // StageSceneDelete
        0x00123860U,  // CourseInitReturnPc
        0x00125E54U,  // TitleInitReturnPc
        0x0017FB10U,  // ToadHouseInitReturnPc
        0x0031973CU,  // CinemaInitReturnPc
        0x00276DCCU,  // CameraBasisReturnPc
        0x00276E9CU,  // CameraMainReturnPc
        {{
            SlotHook{0x003C40E4U, 0x00120CF4U},  // PhotoAlbum
            SlotHook{0x003C49DCU, 0x00128210U},  // WarpPorter
            SlotHook{0x003C5694U, 0x0012EA40U},  // KoopaSwitch
            SlotHook{0x003C6394U, 0x0013AA18U},  // GyroLauncher
            SlotHook{0x003C7320U, 0x00141EE8U},  // KoopaDoorLast
            SlotHook{0x003C7970U, 0x00145B20U},  // WarpAreaPoint
            SlotHook{0x003C8020U, 0x0014AE60U},  // world warp pipe
            SlotHook{0x003D14D8U, 0x002F3E2CU},  // Dokan
            SlotHook{0x003D317CU, 0x00313D48U},  // Toad House door
            SlotHook{0x003D33B4U, 0x00314DA0U},  // GoalPole
            SlotHook{0x003D3644U, 0x003172A8U},  // WarpCube
            SlotHook{0x003D36DCU, 0x00317AC4U},  // WarpDoor
            SlotHook{0x003D3774U, 0x003181ACU},  // WarpLift
            SlotHook{0x003D404CU, 0x0031D174U},  // KoopaDoor
            SlotHook{0x003D4908U, 0x00322610U},  // Telescope
        }},
        0xE92D47F0U,  // CodeCheckWord
        -0xEA0,  // ExecuteTableShift
    },
}};

// The region rule, checked at compile time.
namespace detail {
inline constexpr const CoopBuild& kEu = kCoopBuilds[0];
inline constexpr const CoopBuild& kNa = kCoopBuilds[1];
}  // namespace detail
static_assert(detail::kNa.AppPtr == detail::kEu.AppPtr);
static_assert(detail::kNa.ControllerManagerPtr == detail::kEu.ControllerManagerPtr);
static_assert(detail::kNa.PlayerConstHolderPtr == detail::kEu.PlayerConstHolderPtr);
static_assert(detail::kNa.LuigiConst == detail::kEu.LuigiConst);
static_assert(detail::kNa.MarioConst == detail::kEu.MarioConst);
static_assert(detail::kNa.CourseNervePlay == detail::kEu.CourseNervePlay);
static_assert(detail::kNa.SafeStringVtable == detail::kEu.SafeStringVtable);
static_assert(detail::kNa.LuigiCategoryStr == detail::kEu.LuigiCategoryStr);
static_assert(detail::kNa.MarioCategoryStr == detail::kEu.MarioCategoryStr);
static_assert(detail::kNa.GetGameDataHolderPc == detail::kEu.GetGameDataHolderPc - 8U);
static_assert(detail::kNa.GetCurrentSaveFilePc == detail::kEu.GetCurrentSaveFilePc - 8U);
static_assert(detail::kNa.ControllerAllocPc == detail::kEu.ControllerAllocPc - 8U);
static_assert(detail::kNa.ControllerCtorPc == detail::kEu.ControllerCtorPc - 8U);
static_assert(detail::kNa.OperatorNewHeapPc == detail::kEu.OperatorNewHeapPc - 8U);
static_assert(detail::kNa.PlayerActorCtorPc == detail::kEu.PlayerActorCtorPc - 8U);
static_assert(detail::kNa.BuildPlayerInitBlockPc == detail::kEu.BuildPlayerInitBlockPc - 8U);
static_assert(detail::kNa.AddResourceCategoryPc == detail::kEu.AddResourceCategoryPc - 8U);
static_assert(detail::kNa.RemoveResourceCategoryPc == detail::kEu.RemoveResourceCategoryPc - 8U);
static_assert(detail::kNa.DeathAreaTestPc == detail::kEu.DeathAreaTestPc - 8U);
static_assert(detail::kNa.GetLivesPc == detail::kEu.GetLivesPc - 8U);
static_assert(detail::kNa.DecLivesPc == detail::kEu.DecLivesPc - 8U);
static_assert(detail::kNa.RefreshLivesHudPc == detail::kEu.RefreshLivesHudPc - 8U);
static_assert(detail::kNa.IsPlayingLuigiPc == detail::kEu.IsPlayingLuigiPc - 8U);
static_assert(detail::kNa.GoalPoleCtorPc == detail::kEu.GoalPoleCtorPc - 8U);
static_assert(detail::kNa.CtrlUpdate.Slot == detail::kEu.CtrlUpdate.Slot && detail::kNa.CtrlUpdate.Original == detail::kEu.CtrlUpdate.Original - 8U);
static_assert(detail::kNa.CtrlSample.Slot == detail::kEu.CtrlSample.Slot && detail::kNa.CtrlSample.Original == detail::kEu.CtrlSample.Original - 8U);
static_assert(detail::kNa.PlayerInit.Slot == detail::kEu.PlayerInit.Slot && detail::kNa.PlayerInit.Original == detail::kEu.PlayerInit.Original - 8U);
static_assert(detail::kNa.PlayerMovement.Slot == detail::kEu.PlayerMovement.Slot && detail::kNa.PlayerMovement.Original == detail::kEu.PlayerMovement.Original - 8U);
static_assert(detail::kNa.PlayerAttackSensor.Slot == detail::kEu.PlayerAttackSensor.Slot && detail::kNa.PlayerAttackSensor.Original == detail::kEu.PlayerAttackSensor.Original - 8U);
static_assert(detail::kNa.PlayerReceiveMsg.Slot == detail::kEu.PlayerReceiveMsg.Slot && detail::kNa.PlayerReceiveMsg.Original == detail::kEu.PlayerReceiveMsg.Original - 8U);
static_assert(detail::kNa.LookAtCalcView.Slot == detail::kEu.LookAtCalcView.Slot && detail::kNa.LookAtCalcView.Original == detail::kEu.LookAtCalcView.Original - 8U);
static_assert(detail::kNa.LookAtCalcViewSub.Slot == detail::kEu.LookAtCalcViewSub.Slot && detail::kNa.LookAtCalcViewSub.Original == detail::kEu.LookAtCalcViewSub.Original - 8U);
static_assert(detail::kNa.PlayerNoDamage.Slot == detail::kEu.PlayerNoDamage.Slot && detail::kNa.PlayerNoDamage.Original == detail::kEu.PlayerNoDamage.Original - 8U);
static_assert(detail::kNa.StageSceneDelete.Slot == detail::kEu.StageSceneDelete.Slot && detail::kNa.StageSceneDelete.Original == detail::kEu.StageSceneDelete.Original - 8U);
static_assert(detail::kNa.CourseInitReturnPc == detail::kEu.CourseInitReturnPc - 8U);
static_assert(detail::kNa.TitleInitReturnPc == detail::kEu.TitleInitReturnPc - 8U);
static_assert(detail::kNa.ToadHouseInitReturnPc == detail::kEu.ToadHouseInitReturnPc - 8U);
static_assert(detail::kNa.CinemaInitReturnPc == detail::kEu.CinemaInitReturnPc - 8U);
static_assert(detail::kNa.CameraBasisReturnPc == detail::kEu.CameraBasisReturnPc - 8U);
static_assert(detail::kNa.CameraMainReturnPc == detail::kEu.CameraMainReturnPc - 8U);
static_assert([] {
    for (std::size_t i = 0; i < detail::kEu.GrabFilter.size(); ++i) {
        if (detail::kNa.GrabFilter[i].Slot != detail::kEu.GrabFilter[i].Slot) return false;
        if (detail::kNa.GrabFilter[i].Original != detail::kEu.GrabFilter[i].Original - 8U) return false;
    }
    return true;
}());

// Korea / Taiwan / China has no shift rule. What can be checked here: no
// code address or slot is shared with another build (so one image can never
// pass for two tables), and the two camera slots hold one function.
static_assert([] {
    const CoopBuild& k = kCoopBuilds[2];
    for (std::size_t b = 0; b < 2; ++b) {
        const CoopBuild& o = kCoopBuilds[b];
        if (k.CtrlUpdate.Slot == o.CtrlUpdate.Slot || k.CtrlUpdate.Original == o.CtrlUpdate.Original ||
            k.PlayerInit.Slot == o.PlayerInit.Slot || k.StageSceneDelete.Slot == o.StageSceneDelete.Slot ||
            k.AppPtr == o.AppPtr || k.ControllerManagerPtr == o.ControllerManagerPtr) {
            return false;
        }
        for (std::size_t i = 0; i < k.GrabFilter.size(); ++i) {
            if (k.GrabFilter[i].Slot == o.GrabFilter[i].Slot) return false;
        }
    }
    return k.LookAtCalcView.Original == k.LookAtCalcViewSub.Original && k.LuigiConst == k.MarioConst + 4U &&
           k.PlayerConstHolderPtr + 0xCU == k.MarioConst;
}());
static_assert(detail::kEu.LuigiConst == detail::kEu.MarioConst + 4U &&
              detail::kEu.PlayerConstHolderPtr + 0xCU == detail::kEu.MarioConst);

// Grab objects left unpatched on purpose (P2 may use them): Trampoline,
// BlockNoteSuper, Pole, Rope, TreeA (docs/coop/README.md, grab objects).

}  // namespace sm3dl::coop
