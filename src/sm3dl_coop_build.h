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

// Message ids with which a player asks to grab or enters an object (docs/coop/README.md, grab objects).
inline constexpr uint32_t kMsgPlayerFloorTouch = 27U;  // Dokan floor-touch pre-arm (0x273318 EU)
inline constexpr uint32_t kMsgPlayerWallTouch = 29U;   // Dokan wall/side-touch pre-arm (0x21E76C EU)
inline constexpr uint32_t kMsgPlayerDokanAsk = 54U;    // Dokan/GyroLauncher bind ask (0x26AB48 EU)
inline constexpr uint32_t kGrabAskMessageId = 55U;     // isMsgPlayerBindAsk
inline constexpr uint32_t kGrabMessageId = 56U;        // isMsgPlayerBindStart
inline constexpr uint32_t kSensorHostActor = 0x28U;    // HitSensor::mHostActor (0x26EC28 EU)

// Struct offsets and sizes: identical in all three regions. All verified in
// the code except where marked [inferred].
inline constexpr uint32_t kAppHeapHolder = 0x18U;      // app: SystemKit* (*sysKit+0x00 = HeapHolder*, +0x04 = FileLoader*)
inline constexpr uint32_t kSystemKitFileLoader = 0x04U;      // SystemKit: FileLoader* (0x28C2D8 EU)
inline constexpr uint32_t kFileLoaderRequestList = 0x04U;    // FileLoader: archive RequestList* (0x109270 EU)
inline constexpr uint32_t kFileReqListCapacity = 0x00U;      // RequestList: capacity (0x289E38 EU)
inline constexpr uint32_t kFileReqListEntries = 0x04U;       // RequestList: Entry* array (0x289E48 EU)
inline constexpr uint32_t kFileReqListCount = 0x08U;         // RequestList: active count (0x289E28 EU)
inline constexpr uint32_t kFileReqEntrySize = 0xBCU;         // RequestList Entry stride (188 bytes, 0x289E4C EU)
inline constexpr uint32_t kFileReqEntryNameBuf = 0x08U;      // Entry: mName.mStringTop char* (0x2896A4 EU)
inline constexpr uint32_t kFileReqEntryState = 0x50U;        // Entry: load state (3 = loaded, 0x109288 EU)
inline constexpr uint32_t kFileReqEntryHeapA = 0x94U;        // Entry: target heap A (0x288D20 EU)
inline constexpr uint32_t kFileReqEntryHeapB = 0x98U;        // Entry: target heap B (0x288D28 EU)
inline constexpr uint32_t kFileReqEntryArchive = 0xB8U;      // Entry: cached SharcArchiveRes* (0x289E14 EU)
inline constexpr uint32_t kFileReqStateLoaded = 3U;          // Entry loaded state (0x10928C EU)
inline constexpr uint32_t kHeapHolderSceneResource = 0x0CU; // HeapHolder: SceneHeapResource*
inline constexpr uint32_t kHeapHolderScene = 0x10U;         // HeapHolder: SceneHeap* (remaining SequenceHeap FCRAM)
inline constexpr uint32_t kHeapHolderCourseSelectResource = 0x18U; // HeapHolder: CourseSelectHeapResource*
inline constexpr uint32_t kCourseSelectScenePlayerOffset = 0x40U;  // CourseSelectScene: CourseSelectPlayer*
inline constexpr uint32_t kCourseSelectSceneLiveOffset = 0x30U;    // CourseSelectScene: live flag byte
inline constexpr uint32_t kCourseSelectPlayerSize = 0x40U;         // CourseSelectPlayer object size
inline constexpr uint32_t kMapPlayerModel = 0x08U;                 // CourseSelectPlayer: PlayerModel*
inline constexpr uint32_t kMapTargetPos = 0x0CU;                   // CourseSelectPlayer: target Vec3 (+0x0C..+0x14)
inline constexpr uint32_t kMapCurNode = 0x18U;                     // CourseSelectPlayer: current node index
inline constexpr uint32_t kMapMoveStep = 0x30U;                    // CourseSelectPlayer: move step counter
inline constexpr uint32_t kMapWaitAction = 0x34U;                  // CourseSelectPlayer: wait action name ptr
inline constexpr uint32_t kMapSpecAction = 0x38U;                  // CourseSelectPlayer: special action name ptr
inline constexpr uint32_t kMapFastMove = 0x3CU;                    // CourseSelectPlayer: fast-move flag byte
inline constexpr uint32_t kPlayerModelAppearSlotOff = 0x0CU;       // PlayerModel vtable: appear
inline constexpr uint32_t kLiveActorMakeAliveOff = 0x10U;          // LiveActor vtable: makeActorAlive
inline constexpr uint32_t kLiveActorMakeDeadOff = 0x18U;           // LiveActor vtable: makeActorDead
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
inline constexpr uint32_t kPoseVelocity = 0x28U;       // pose keeper: velocity (Vec3, vt+0x20 = add r0,#40)
inline constexpr uint32_t kActorCollider = 0x20U;      // LiveActor: Collider* (Collider::reset)
inline constexpr uint32_t kActorNerveKeeper = 0x2CU;   // LiveActor: NerveKeeper* (getNerveKeeper 0x3375F4 EU)
inline constexpr uint32_t kActorSeKeeper = 0x38U;      // LiveActor: AudioKeeper/SeKeeper*
inline constexpr uint32_t kActorDeadFlag = 0x54U;      // LiveActor: dead flag (byte)
inline constexpr uint32_t kActorNoCollideFlag = 0x56U; // LiveActor: no-collide/off-ground flag (byte)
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
inline constexpr uint32_t kPlayerBindRecvSensor = 0x8CU; // PlayerActor: active bind receive sensor (non-null ONLY while bound)
inline constexpr uint32_t kPlayerBinder = 0x94U;       // PlayerActor: permanent PlayerBind* allocated in init (identity key only)
inline constexpr uint32_t kPlayerStateObject = 0x98U;  // PlayerActor: state object; vtable +0x4 = is dead
inline constexpr uint32_t kPoleBinder = 0x60U;         // Pole: bound player binder pointer (+0x60)
inline constexpr uint32_t kRopeBinder = 0x114U;        // Rope: bound player binder pointer (+0x114)
inline constexpr uint32_t kTreeAChild = 0x60U;         // TreeA: child climbable trunk/pole (+0x60)
inline constexpr uint32_t kTreeAChildBinder = 0x10U;   // TreeA child: bound player binder pointer (+0x10)
inline constexpr uint32_t kTelescopeBinder = 0x60U;    // Telescope: bound player binder pointer (+0x60)
inline constexpr uint32_t kDokanBinder = 0x60U;        // Dokan: bound player binder pointer (+0x60)
inline constexpr uint32_t kDokanTouchTimer = 0xB4U;    // Dokan: entry touch pre-arm timer (+0xB4)
inline constexpr uint32_t kDokanWorldWarpBinder = 0x64U; // DokanWorldWarp: bound player binder pointer (+0x64)
inline constexpr uint32_t kDokanWorldWarpTouchTimer = 0xB0U; // DokanWorldWarp: entry touch timer (+0xB0)
inline constexpr uint32_t kWarpCubeBinder = 0x60U;     // WarpCube: bound player binder pointer (+0x60)
inline constexpr uint32_t kWarpDoorBinder = 0x60U;     // WarpDoor: bound player binder pointer (+0x60)
inline constexpr uint32_t kWarpDoorTouchTimer = 0xA4U; // WarpDoor: entry touch pre-arm timer (+0xA4)
inline constexpr uint32_t kTrampolineBinder = 0x64U;   // Trampoline: bound player binder pointer (+0x64)
inline constexpr uint32_t kTrampolineTouchTimer = 0x68U; // Trampoline: floor-touch pre-arm timer (+0x68)
inline constexpr uint32_t kBlockNoteChild = 0x90U;     // BlockNote: child bounce helper (+0x90)
inline constexpr uint32_t kBlockNoteChildBinder = 0x10U; // BlockNote child: bound player binder (+0x10)
inline constexpr uint32_t kGoalPoleBinder = 0x68U;     // GoalPole: bound player binder pointer (+0x68)
inline constexpr uint32_t kFigureNextOffset = 0x4U;    // PlayerFigureDirector: pending next figure enum
inline constexpr uint32_t kFigureChangeTypeOffset = 0x10U; // PlayerFigureDirector: change type byte (1 = silent instant)
inline constexpr uint32_t kSeSystemSub4 = 4U;          // SeSystem: voice dispatch sub-object (+0x04)
inline constexpr uint32_t kSeSystemSub20 = 20U;        // SeSystem: voice table holder A (+0x14)
inline constexpr uint32_t kSeSystemSub40 = 40U;        // SeSystem: voice table holder B (+0x28)
inline constexpr uint32_t kSeSub4VoiceFn = 32U;        // [[sys+4]+32]: active character voice resolver fn
inline constexpr uint32_t kSeSub40VoiceTbl = 20U;      // [[sys+40]+20]: active character voice table
inline constexpr uint32_t kSeSub20VoiceTbl = 24U;      // [[sys+20]+24]: active character voice table
inline constexpr uint32_t kSeKeeperEmitterHolder = 0x08U; // SeKeeper: SeEmitterHolder* (+0x08)
inline constexpr uint32_t kSeRequestPlayParamOff = 0x14U; // SeRequest: play param offset passed to voice apply
inline constexpr uint32_t kSeRequestEmitterOff = 0x24U;   // SeRequest: SeEmitter* stored by SeSystem::requestSe
inline constexpr uint32_t kSoundGroupMario = 0x03000000U;  // Mario voice sound group id 1
inline constexpr uint32_t kSoundGroupMario2 = 0x0300000CU; // Mario voice sound group id 2
inline constexpr uint32_t kSoundGroupMario3 = 0x03000017U; // Mario voice sound group id 3
inline constexpr uint32_t kSoundGroupLuigi = 0x03000001U;  // Luigi voice sound group id 1
inline constexpr uint32_t kSoundGroupLuigi2 = 0x0300000DU; // Luigi voice sound group id 2
inline constexpr uint32_t kSoundGroupLuigi3 = 0x03000018U; // Luigi voice sound group id 3
inline constexpr uint32_t kStateIsDeadSlot = 0x4U;     // state object vtable: is dead
inline constexpr uint32_t kStateIsJumpSlot = 0x8U;     // state object vtable: is jump (Flip-Swap panels)
inline constexpr uint32_t kStateIsJumpSub = 0x4U;      // state object +0x04: sub-state pointer
inline constexpr uint32_t kStateIsJumpFlag1 = 0x18U;   // state object +0x18: active byte
inline constexpr uint32_t kStateIsJumpFlag2 = 0x64U;   // sub-state +0x64: jump byte
inline constexpr uint32_t kPlayerModelHolder = 0xA4U;  // PlayerActor: PlayerModelHolder*
inline constexpr uint32_t kModelHolderShowSlot = 0x4U; // PlayerModelHolder vtable: showModel
inline constexpr uint32_t kModelHolderHideSlot = 0x8U; // PlayerModelHolder vtable: hideModel
inline constexpr uint32_t kModelHolderArray = 0x10U;   // PlayerModelHolder: PlayerModel* array
inline constexpr uint32_t kModelHolderActiveIndex = 0x2CU; // PlayerModelHolder: active model index
inline constexpr uint32_t kModelHolderHiddenFlag = 0x31U; // PlayerModelHolder: mIsHidden byte (+49)
inline constexpr uint32_t kConstHolderActive = 0x10U;  // PlayerConst holder: active constants pointer
inline constexpr uint32_t kSaveFigure = 0x06U;         // save file: saved power-up figure (int8; 0x25B7CC EU)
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
    uint32_t GetSeSystemPc = 0U;  // SeSystem* ()
    uint32_t LoadSoundGroupPc = 0U;  // void (uint32_t soundGroupId)
    uint32_t LuigiVoiceFn = 0U;  // voice fn pointer for Luigi
    uint32_t LuigiVoiceTbl = 0U;  // voice table pointer for Luigi
    uint32_t MarioVoiceFn = 0U;  // voice fn pointer for Mario
    uint32_t MarioVoiceTbl = 0U;  // voice table pointer for Mario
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
    SlotHook PoleMove{};  // Pole vtable +0x1C movement (scoped to P2 while P2 climbs)
    SlotHook RopeMove{};  // Rope vtable +0x1C movement (scoped to P2 while P2 climbs)
    SlotHook TreeAMove{};  // TreeA vtable +0x1C movement (scoped to P2 while P2 climbs)
    // V3 and V6: return addresses that identify the calls we act on.
    uint32_t CourseInitReturnPc = 0U;  // V3: lr of the course scene init call; P2 spawns only here
    uint32_t TitleInitReturnPc = 0U;  // V3: lr of the title demo scene init call (a new scene)
    uint32_t ToadHouseInitReturnPc = 0U;  // V3: lr of the Toad House scene init call (a new scene)
    uint32_t CinemaInitReturnPc = 0U;  // V3: lr of the cinema scene init call (a new scene)
    uint32_t CameraBasisReturnPc = 0U;  // V6: lr of the stick-basis camera calcViewMtx call
    uint32_t CameraMainReturnPc = 0U;  // V6: lr of the main camera calcViewMtx call
    // V7: receiveMsg slots of the objects whose grab P2 must not trigger.
    // Telescope, GoalPole, and warp pipes/doors/boxes are NOT filtered so P1 & P2 share them equally.
    std::array<SlotHook, 9> GrabFilter{};
    // Tells the builds apart when every slot holds a synthetic PC: the first
    // code word of CtrlUpdate.Original in this build (code is readable).
    uint32_t CodeCheckWord = 0U;
    // Added to every kExecuteTableCapacityPatches address in this build.
    int32_t ExecuteTableShift = 0;
    // World Map partner follow (CourseSelectPlayer clone). Slot == 0 skips patching.
    SlotHook PlayerModelAppear{};       // PlayerModel vtable +0x0C appear
    SlotHook CourseSelectMove{};        // CourseSelectScene vtable +0x18 movement
    SlotHook CourseSelectDtor{};        // CourseSelectScene vtable +0x08 deleting destructor
    uint32_t CourseSelectAppearReturnPc = 0U;  // lr in CourseSelectPlayer::init calling appear
    uint32_t CourseSelectPlayerCtorPc = 0U;    // CourseSelectPlayer::CourseSelectPlayer(this, name, node, 800)
    uint32_t CourseSelectPlayerInitPc = 0U;    // CourseSelectPlayer::init(this, initInfo)
    uint32_t CourseSelectPlayerUpdatePc = 0U;  // CourseSelectPlayer::update(this)
    uint32_t SetNervePc = 0U;                  // al::setNerve(IUseNerve*, const Nerve*)
    uint32_t CourseSelectNrvWait = 0U;         // NrvWait (+4 Move, +8 MoveEnd, +C ActionLoop, +10 ActionOnce, +1C MoveWorldIn, +20 Hide)
    // Co-op polish pass hooks & helpers (verified across EU/JP, NA, KR/TW/CN).
    uint32_t ColliderResetPc = 0U;       // Collider::reset(Collider*) after bubble makeActorAlive
    uint32_t SeRequestVt = 0U;           // SeRequest vtable at [req+0x00] for deferred voice routing
    SlotHook TreeAChildUpdate{};         // TreeAChild vtable +0x18 update (exeClimb)
    SlotHook TreeACalcAnim{};            // TreeA vtable +0x20 calcAnim
    SlotHook TelescopeMove{};            // Telescope vtable +0x1C movement
    SlotHook TelescopeCalcAnim{};        // Telescope vtable +0x20 calcAnim
    SlotHook StateIsJump{};              // PlayerStateObject vtable +0x08 isJump (Flip-Swap panels)
    SlotHook LuigiVoiceApply{};          // LuigiVoiceTbl vtable +0x08 deferred voice wave remap
    SlotHook MarioVoiceApply{};          // MarioVoiceTbl vtable +0x08 deferred voice wave remap
    SlotHook KillerGeneratorMove{};      // KillerGenerator vtable +0x1C movement (3-Airship Cannons)
    // Equal P1 & P2 warp pipes, doors, and warp boxes + reserve item requester routing.
    SlotHook DokanMove{};                // Dokan vtable +0x1C movement
    SlotHook DokanReceiveMsg{};          // Dokan vtable +0x34 receiveMsg
    SlotHook DokanWorldWarpMove{};       // DokanWorldWarp vtable +0x1C movement
    SlotHook DokanWorldWarpReceiveMsg{}; // DokanWorldWarp vtable +0x34 receiveMsg
    SlotHook WarpCubeMove{};             // WarpCube vtable +0x1C movement
    SlotHook WarpCubeReceiveMsg{};       // WarpCube vtable +0x34 receiveMsg
    SlotHook WarpDoorMove{};             // WarpDoor vtable +0x1C movement
    SlotHook WarpDoorReceiveMsg{};       // WarpDoor vtable +0x34 receiveMsg
    SlotHook ItemStockNrvWait{};         // ItemStockLayout::NrvWait::execute (vtable +0x00)
    // Build 6: equal Rope/Pole/Tree/Telescope/Trampoline/BlockNote/GoalPole + per-player SE haptics.
    SlotHook RopeReceiveMsg{};           // Rope vtable +0x34 receiveMsg
    SlotHook PoleReceiveMsg{};           // Pole vtable +0x34 receiveMsg
    SlotHook TreeAReceiveMsg{};          // TreeA vtable +0x34 receiveMsg
    SlotHook TelescopeReceiveMsg{};      // Telescope vtable +0x34 receiveMsg
    SlotHook TrampolineMove{};           // Trampoline vtable +0x1C movement
    SlotHook TrampolineReceiveMsg{};     // Trampoline vtable +0x34 receiveMsg
    SlotHook TrampolineControl{};        // Trampoline vtable +0x4C control
    SlotHook BlockNoteMove{};            // BlockNote vtable +0x1C movement
    SlotHook BlockNoteReceiveMsg{};      // BlockNote vtable +0x34 receiveMsg
    SlotHook GoalPoleMove{};             // GoalPole vtable +0x1C movement
    SlotHook GoalPoleReceiveMsg{};       // GoalPole vtable +0x34 receiveMsg
    SlotHook PlayerSeStartSe{};          // PlayerSeKeeper vtable +0x0C startSe
    // Co-op triggered/stepping moving platforms (wait for both alive unbubbled players).
    SlotHook RailMoveMove{};             // RailMoveMapParts vtable +0x1C movement (LiftRailMove, etc.)
    SlotHook KeyMoveMove{};              // KeyMoveMapParts vtable +0x1C movement
    SlotHook SwingLiftReceiveMsg{};      // SwingLift vtable +0x34 receiveMsg
    SlotHook BoneCoasterReceiveMsg{};    // BoneRollerCoaster vtable +0x34 receiveMsg
    uint32_t RailMoveNrvStandBy = 0U;    // RailMoveMapParts NrvStandBy BSS address
    uint32_t KeyMoveNrvStandBy = 0U;     // KeyMoveMapParts NrvStandBy BSS address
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
        0x00268E64U,  // GetSeSystemPc
        0x001BBB9CU,  // LoadSoundGroupPc
        0x002F5478U,  // LuigiVoiceFn
        0x0041E270U,  // LuigiVoiceTbl
        0x002D2A44U,  // MarioVoiceFn
        0x003E2700U,  // MarioVoiceTbl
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
        SlotHook{0x003D2158U, 0x0026DF44U},  // PoleMove
        SlotHook{0x003D21F0U, 0x0026DF08U},  // RopeMove
        SlotHook{0x003D2768U, 0x0026DF44U},  // TreeAMove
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
            SlotHook{0x003D3F44U, 0x00315730U},  // Toad House door
            SlotHook{0x003D453CU, 0x00319B64U},  // WarpLift
            SlotHook{0x003D4E14U, 0x0031EB2CU},  // KoopaDoor
        }},
        0xE92D47F0U,  // CodeCheckWord
        0,  // ExecuteTableShift
        SlotHook{0x003C6A20U, 0x0027FF70U},  // PlayerModelAppear
        SlotHook{0x003CD234U, 0x0013E2CCU},  // CourseSelectMove
        SlotHook{0x003CD224U, 0x0017D930U},  // CourseSelectDtor
        0x00188E3CU,  // CourseSelectAppearReturnPc
        0x00188F20U,  // CourseSelectPlayerCtorPc
        0x00188DB0U,  // CourseSelectPlayerInitPc
        0x00188F10U,  // CourseSelectPlayerUpdatePc
        0x00280610U,  // SetNervePc
        0x003F1564U,  // CourseSelectNrvWait
        0x0024C9ECU,  // ColliderResetPc
        0x003D61D8U,  // SeRequestVt
        SlotHook{0x003CCC58U, 0x001E2DBCU},  // TreeAChildUpdate
        SlotHook{0x003D276CU, 0x00177B60U},  // TreeACalcAnim
        SlotHook{0x003D56B8U, 0x0026DF44U},  // TelescopeMove
        SlotHook{0x003D56BCU, 0x0025AA34U},  // TelescopeCalcAnim
        SlotHook{0x003CF14CU, 0x0032CB0CU},  // StateIsJump
        SlotHook{0x003D189CU, 0x003448D0U},  // LuigiVoiceApply
        SlotHook{0x003D18B4U, 0x003449B0U},  // MarioVoiceApply
        SlotHook{0x003CA824U, 0x0026DF44U},  // KillerGeneratorMove
        SlotHook{0x003D2288U, 0x0026DF44U},  // DokanMove
        SlotHook{0x003D22A0U, 0x002F5670U},  // DokanReceiveMsg
        SlotHook{0x003C8DD8U, 0x0026DF44U},  // DokanWorldWarpMove
        SlotHook{0x003C8DF0U, 0x0014A878U},  // DokanWorldWarpReceiveMsg
        SlotHook{0x003D43F4U, 0x0026DF44U},  // WarpCubeMove
        SlotHook{0x003D440CU, 0x00318C60U},  // WarpCubeReceiveMsg
        SlotHook{0x003D448CU, 0x0026DF44U},  // WarpDoorMove
        SlotHook{0x003D44A4U, 0x0031947CU},  // WarpDoorReceiveMsg
        SlotHook{0x003B2188U, 0x0035E738U},  // ItemStockNrvWait
        SlotHook{0x003D2208U, 0x002D8578U},  // RopeReceiveMsg
        SlotHook{0x003D2170U, 0x002D6FF0U},  // PoleReceiveMsg
        SlotHook{0x003D2780U, 0x002F9538U},  // TreeAReceiveMsg
        SlotHook{0x003D56D0U, 0x00323FC8U},  // TelescopeReceiveMsg
        SlotHook{0x003C55CCU, 0x0026DF44U},  // TrampolineMove
        SlotHook{0x003C55E4U, 0x0012725CU},  // TrampolineReceiveMsg
        SlotHook{0x003C55FCU, 0x001274D8U},  // TrampolineControl
        SlotHook{0x003D4750U, 0x0026DF44U},  // BlockNoteMove
        SlotHook{0x003D4768U, 0x00147D40U},  // BlockNoteReceiveMsg
        SlotHook{0x003D4164U, 0x0026DF44U},  // GoalPoleMove
        SlotHook{0x003D417CU, 0x00316788U},  // GoalPoleReceiveMsg
        SlotHook{0x003C6950U, 0x00326C30U},  // PlayerSeStartSe
        SlotHook{0x003CCA94U, 0x0026DF44U},  // RailMoveMove
        SlotHook{0x003CA6E8U, 0x0026DF44U},  // KeyMoveMove
        SlotHook{0x003D5638U, 0x00323C14U},  // SwingLiftReceiveMsg
        SlotHook{0x003CCE6CU, 0x00178EE0U},  // BoneCoasterReceiveMsg
        0x003F2B1CU,  // RailMoveNrvStandBy
        0x003F28A4U,  // KeyMoveNrvStandBy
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
        0x00268E5CU,  // GetSeSystemPc
        0x001BBB94U,  // LoadSoundGroupPc
        0x002F5470U,  // LuigiVoiceFn
        0x0041E270U,  // LuigiVoiceTbl
        0x002D2A3CU,  // MarioVoiceFn
        0x003E2700U,  // MarioVoiceTbl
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
        SlotHook{0x003D2158U, 0x0026DF3CU},  // PoleMove
        SlotHook{0x003D21F0U, 0x0026DF00U},  // RopeMove
        SlotHook{0x003D2768U, 0x0026DF3CU},  // TreeAMove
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
            SlotHook{0x003D3F44U, 0x00315728U},  // Toad House door
            SlotHook{0x003D453CU, 0x00319B5CU},  // WarpLift
            SlotHook{0x003D4E14U, 0x0031EB24U},  // KoopaDoor
        }},
        0xE92D47F0U,  // CodeCheckWord
        0,  // ExecuteTableShift
        SlotHook{0x003C6A20U, 0x0027FF68U},  // PlayerModelAppear
        SlotHook{0x003CD234U, 0x0013E2C4U},  // CourseSelectMove
        SlotHook{0x003CD224U, 0x0017D928U},  // CourseSelectDtor
        0x00188E34U,  // CourseSelectAppearReturnPc
        0x00188F18U,  // CourseSelectPlayerCtorPc
        0x00188DA8U,  // CourseSelectPlayerInitPc
        0x00188F08U,  // CourseSelectPlayerUpdatePc
        0x00280608U,  // SetNervePc
        0x003F1564U,  // CourseSelectNrvWait
        0x0024C9E4U,  // ColliderResetPc
        0x003D61D8U,  // SeRequestVt
        SlotHook{0x003CCC58U, 0x001E2DB4U},  // TreeAChildUpdate
        SlotHook{0x003D276CU, 0x00177B58U},  // TreeACalcAnim
        SlotHook{0x003D56B8U, 0x0026DF3CU},  // TelescopeMove
        SlotHook{0x003D56BCU, 0x0025AA2CU},  // TelescopeCalcAnim
        SlotHook{0x003CF14CU, 0x0032CB04U},  // StateIsJump
        SlotHook{0x003D189CU, 0x003448C8U},  // LuigiVoiceApply
        SlotHook{0x003D18B4U, 0x003449A8U},  // MarioVoiceApply
        SlotHook{0x003CA824U, 0x0026DF3CU},  // KillerGeneratorMove
        SlotHook{0x003D2288U, 0x0026DF3CU},  // DokanMove
        SlotHook{0x003D22A0U, 0x002F5668U},  // DokanReceiveMsg
        SlotHook{0x003C8DD8U, 0x0026DF3CU},  // DokanWorldWarpMove
        SlotHook{0x003C8DF0U, 0x0014A870U},  // DokanWorldWarpReceiveMsg
        SlotHook{0x003D43F4U, 0x0026DF3CU},  // WarpCubeMove
        SlotHook{0x003D440CU, 0x00318C58U},  // WarpCubeReceiveMsg
        SlotHook{0x003D448CU, 0x0026DF3CU},  // WarpDoorMove
        SlotHook{0x003D44A4U, 0x00319474U},  // WarpDoorReceiveMsg
        SlotHook{0x003B2188U, 0x0035E730U},  // ItemStockNrvWait
        SlotHook{0x003D2208U, 0x002D8570U},  // RopeReceiveMsg
        SlotHook{0x003D2170U, 0x002D6FE8U},  // PoleReceiveMsg
        SlotHook{0x003D2780U, 0x002F9530U},  // TreeAReceiveMsg
        SlotHook{0x003D56D0U, 0x00323FC0U},  // TelescopeReceiveMsg
        SlotHook{0x003C55CCU, 0x0026DF3CU},  // TrampolineMove
        SlotHook{0x003C55E4U, 0x00127254U},  // TrampolineReceiveMsg
        SlotHook{0x003C55FCU, 0x001274D0U},  // TrampolineControl
        SlotHook{0x003D4750U, 0x0026DF3CU},  // BlockNoteMove
        SlotHook{0x003D4768U, 0x00147D38U},  // BlockNoteReceiveMsg
        SlotHook{0x003D4164U, 0x0026DF3CU},  // GoalPoleMove
        SlotHook{0x003D417CU, 0x00316780U},  // GoalPoleReceiveMsg
        SlotHook{0x003C6950U, 0x00326C28U},  // PlayerSeStartSe
        SlotHook{0x003CCA94U, 0x0026DF3CU},  // RailMoveMove
        SlotHook{0x003CA6E8U, 0x0026DF3CU},  // KeyMoveMove
        SlotHook{0x003D5638U, 0x00323C0CU},  // SwingLiftReceiveMsg
        SlotHook{0x003CCE6CU, 0x00178ED8U},  // BoneCoasterReceiveMsg
        0x003F2B1CU,  // RailMoveNrvStandBy
        0x003F28A4U,  // KeyMoveNrvStandBy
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
        0x00268444U,  // GetSeSystemPc
        0x001BC2B8U,  // LoadSoundGroupPc
        0x002F3C34U,  // LuigiVoiceFn
        0x0041E888U,  // LuigiVoiceTbl
        0x002D11CCU,  // MarioVoiceFn
        0x003E90F8U,  // MarioVoiceTbl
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
        SlotHook{0x003D1390U, 0x0026D530U},  // PoleMove
        SlotHook{0x003D1428U, 0x0026D4F4U},  // RopeMove
        SlotHook{0x003D19A0U, 0x0026D530U},  // TreeAMove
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
            SlotHook{0x003D317CU, 0x00313D48U},  // Toad House door
            SlotHook{0x003D3774U, 0x003181ACU},  // WarpLift
            SlotHook{0x003D404CU, 0x0031D174U},  // KoopaDoor
        }},
        0xE92D47F0U,  // CodeCheckWord
        -0xEA0,  // ExecuteTableShift
        SlotHook{0x003C5C50U, 0x0027F384U},  // PlayerModelAppear
        SlotHook{0x003CC46CU, 0x0013E864U},  // CourseSelectMove
        SlotHook{0x003CC45CU, 0x0017E094U},  // CourseSelectDtor
        0x00189650U,  // CourseSelectAppearReturnPc
        0x00189734U,  // CourseSelectPlayerCtorPc
        0x001895C4U,  // CourseSelectPlayerInitPc
        0x00189724U,  // CourseSelectPlayerUpdatePc
        0x0027FA24U,  // SetNervePc
        0x003F824CU,  // CourseSelectNrvWait
        0x0024C01CU,  // ColliderResetPc
        0x003D5410U,  // SeRequestVt
        SlotHook{0x003CBE90U, 0x001E3590U},  // TreeAChildUpdate
        SlotHook{0x003D19A4U, 0x001782C4U},  // TreeACalcAnim
        SlotHook{0x003D48F0U, 0x0026D530U},  // TelescopeMove
        SlotHook{0x003D48F4U, 0x00259E9CU},  // TelescopeCalcAnim
        SlotHook{0x003CE384U, 0x0032B2E0U},  // StateIsJump
        SlotHook{0x003D0AD4U, 0x00342E50U},  // LuigiVoiceApply
        SlotHook{0x003D0AECU, 0x00342F30U},  // MarioVoiceApply
        SlotHook{0x003C9A54U, 0x0026D530U},  // KillerGeneratorMove
        SlotHook{0x003D14C0U, 0x0026D530U},  // DokanMove
        SlotHook{0x003D14D8U, 0x002F3E2CU},  // DokanReceiveMsg
        SlotHook{0x003C8008U, 0x0026D530U},  // DokanWorldWarpMove
        SlotHook{0x003C8020U, 0x0014AE60U},  // DokanWorldWarpReceiveMsg
        SlotHook{0x003D362CU, 0x0026D530U},  // WarpCubeMove
        SlotHook{0x003D3644U, 0x003172A8U},  // WarpCubeReceiveMsg
        SlotHook{0x003D36C4U, 0x0026D530U},  // WarpDoorMove
        SlotHook{0x003D36DCU, 0x00317AC4U},  // WarpDoorReceiveMsg
        SlotHook{0x003B135CU, 0x0035CC50U},  // ItemStockNrvWait
        SlotHook{0x003D1440U, 0x002D6D00U},  // RopeReceiveMsg
        SlotHook{0x003D13A8U, 0x002D5778U},  // PoleReceiveMsg
        SlotHook{0x003D19B8U, 0x002F7D08U},  // TreeAReceiveMsg
        SlotHook{0x003D4908U, 0x00322610U},  // TelescopeReceiveMsg
        SlotHook{0x003C47FCU, 0x0026D530U},  // TrampolineMove
        SlotHook{0x003C4814U, 0x001277E8U},  // TrampolineReceiveMsg
        SlotHook{0x003C482CU, 0x00127A64U},  // TrampolineControl
        SlotHook{0x003D3988U, 0x0026D530U},  // BlockNoteMove
        SlotHook{0x003D39A0U, 0x00148328U},  // BlockNoteReceiveMsg
        SlotHook{0x003D339CU, 0x0026D530U},  // GoalPoleMove
        SlotHook{0x003D33B4U, 0x00314DA0U},  // GoalPoleReceiveMsg
        SlotHook{0x003C5B80U, 0x00325404U},  // PlayerSeStartSe
        SlotHook{0x003CBCCCU, 0x0026D530U},  // RailMoveMove
        SlotHook{0x003C9918U, 0x0026D530U},  // KeyMoveMove
        SlotHook{0x003D4870U, 0x0032225CU},  // SwingLiftReceiveMsg
        SlotHook{0x003CC0A4U, 0x00179644U},  // BoneCoasterReceiveMsg
        0x003F9820U,  // RailMoveNrvStandBy
        0x003F95A8U,  // KeyMoveNrvStandBy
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
static_assert(detail::kNa.GetSeSystemPc == detail::kEu.GetSeSystemPc - 8U);
static_assert(detail::kNa.LoadSoundGroupPc == detail::kEu.LoadSoundGroupPc - 8U);
static_assert(detail::kNa.LuigiVoiceFn == detail::kEu.LuigiVoiceFn - 8U);
static_assert(detail::kNa.LuigiVoiceTbl == detail::kEu.LuigiVoiceTbl);
static_assert(detail::kNa.MarioVoiceFn == detail::kEu.MarioVoiceFn - 8U);
static_assert(detail::kNa.MarioVoiceTbl == detail::kEu.MarioVoiceTbl);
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
static_assert(detail::kNa.PoleMove.Slot == detail::kEu.PoleMove.Slot && detail::kNa.PoleMove.Original == detail::kEu.PoleMove.Original - 8U);
static_assert(detail::kNa.RopeMove.Slot == detail::kEu.RopeMove.Slot && detail::kNa.RopeMove.Original == detail::kEu.RopeMove.Original - 8U);
static_assert(detail::kNa.TreeAMove.Slot == detail::kEu.TreeAMove.Slot && detail::kNa.TreeAMove.Original == detail::kEu.TreeAMove.Original - 8U);
static_assert(detail::kNa.CourseInitReturnPc == detail::kEu.CourseInitReturnPc - 8U);
static_assert(detail::kNa.TitleInitReturnPc == detail::kEu.TitleInitReturnPc - 8U);
static_assert(detail::kNa.ToadHouseInitReturnPc == detail::kEu.ToadHouseInitReturnPc - 8U);
static_assert(detail::kNa.CinemaInitReturnPc == detail::kEu.CinemaInitReturnPc - 8U);
static_assert(detail::kNa.CameraBasisReturnPc == detail::kEu.CameraBasisReturnPc - 8U);
static_assert(detail::kNa.CameraMainReturnPc == detail::kEu.CameraMainReturnPc - 8U);
static_assert(detail::kNa.PlayerModelAppear.Slot == detail::kEu.PlayerModelAppear.Slot &&
              detail::kNa.PlayerModelAppear.Original == detail::kEu.PlayerModelAppear.Original - 8U);
static_assert(detail::kNa.CourseSelectMove.Slot == detail::kEu.CourseSelectMove.Slot &&
              detail::kNa.CourseSelectMove.Original == detail::kEu.CourseSelectMove.Original - 8U);
static_assert(detail::kNa.CourseSelectDtor.Slot == detail::kEu.CourseSelectDtor.Slot &&
              detail::kNa.CourseSelectDtor.Original == detail::kEu.CourseSelectDtor.Original - 8U);
static_assert(detail::kNa.CourseSelectAppearReturnPc == detail::kEu.CourseSelectAppearReturnPc - 8U);
static_assert(detail::kNa.CourseSelectPlayerCtorPc == detail::kEu.CourseSelectPlayerCtorPc - 8U);
static_assert(detail::kNa.CourseSelectPlayerInitPc == detail::kEu.CourseSelectPlayerInitPc - 8U);
static_assert(detail::kNa.CourseSelectPlayerUpdatePc == detail::kEu.CourseSelectPlayerUpdatePc - 8U);
static_assert(detail::kNa.SetNervePc == detail::kEu.SetNervePc - 8U);
static_assert(detail::kNa.CourseSelectNrvWait == detail::kEu.CourseSelectNrvWait);
static_assert(detail::kNa.ColliderResetPc == detail::kEu.ColliderResetPc - 8U);
static_assert(detail::kNa.SeRequestVt == detail::kEu.SeRequestVt);
static_assert(detail::kNa.TreeAChildUpdate.Slot == detail::kEu.TreeAChildUpdate.Slot &&
              detail::kNa.TreeAChildUpdate.Original == detail::kEu.TreeAChildUpdate.Original - 8U);
static_assert(detail::kNa.TreeACalcAnim.Slot == detail::kEu.TreeACalcAnim.Slot &&
              detail::kNa.TreeACalcAnim.Original == detail::kEu.TreeACalcAnim.Original - 8U);
static_assert(detail::kNa.TelescopeMove.Slot == detail::kEu.TelescopeMove.Slot &&
              detail::kNa.TelescopeMove.Original == detail::kEu.TelescopeMove.Original - 8U);
static_assert(detail::kNa.TelescopeCalcAnim.Slot == detail::kEu.TelescopeCalcAnim.Slot &&
              detail::kNa.TelescopeCalcAnim.Original == detail::kEu.TelescopeCalcAnim.Original - 8U);
static_assert(detail::kNa.StateIsJump.Slot == detail::kEu.StateIsJump.Slot &&
              detail::kNa.StateIsJump.Original == detail::kEu.StateIsJump.Original - 8U);
static_assert(detail::kNa.LuigiVoiceApply.Slot == detail::kEu.LuigiVoiceApply.Slot &&
              detail::kNa.LuigiVoiceApply.Original == detail::kEu.LuigiVoiceApply.Original - 8U);
static_assert(detail::kNa.MarioVoiceApply.Slot == detail::kEu.MarioVoiceApply.Slot &&
              detail::kNa.MarioVoiceApply.Original == detail::kEu.MarioVoiceApply.Original - 8U);
static_assert(detail::kNa.KillerGeneratorMove.Slot == detail::kEu.KillerGeneratorMove.Slot &&
              detail::kNa.KillerGeneratorMove.Original == detail::kEu.KillerGeneratorMove.Original - 8U);
static_assert(detail::kNa.DokanMove.Slot == detail::kEu.DokanMove.Slot &&
              detail::kNa.DokanMove.Original == detail::kEu.DokanMove.Original - 8U);
static_assert(detail::kNa.DokanReceiveMsg.Slot == detail::kEu.DokanReceiveMsg.Slot &&
              detail::kNa.DokanReceiveMsg.Original == detail::kEu.DokanReceiveMsg.Original - 8U);
static_assert(detail::kNa.DokanWorldWarpMove.Slot == detail::kEu.DokanWorldWarpMove.Slot &&
              detail::kNa.DokanWorldWarpMove.Original == detail::kEu.DokanWorldWarpMove.Original - 8U);
static_assert(detail::kNa.DokanWorldWarpReceiveMsg.Slot == detail::kEu.DokanWorldWarpReceiveMsg.Slot &&
              detail::kNa.DokanWorldWarpReceiveMsg.Original == detail::kEu.DokanWorldWarpReceiveMsg.Original - 8U);
static_assert(detail::kNa.WarpCubeMove.Slot == detail::kEu.WarpCubeMove.Slot &&
              detail::kNa.WarpCubeMove.Original == detail::kEu.WarpCubeMove.Original - 8U);
static_assert(detail::kNa.WarpCubeReceiveMsg.Slot == detail::kEu.WarpCubeReceiveMsg.Slot &&
              detail::kNa.WarpCubeReceiveMsg.Original == detail::kEu.WarpCubeReceiveMsg.Original - 8U);
static_assert(detail::kNa.WarpDoorMove.Slot == detail::kEu.WarpDoorMove.Slot &&
              detail::kNa.WarpDoorMove.Original == detail::kEu.WarpDoorMove.Original - 8U);
static_assert(detail::kNa.WarpDoorReceiveMsg.Slot == detail::kEu.WarpDoorReceiveMsg.Slot &&
              detail::kNa.WarpDoorReceiveMsg.Original == detail::kEu.WarpDoorReceiveMsg.Original - 8U);
static_assert(detail::kNa.ItemStockNrvWait.Slot == detail::kEu.ItemStockNrvWait.Slot &&
              detail::kNa.ItemStockNrvWait.Original == detail::kEu.ItemStockNrvWait.Original - 8U);
static_assert(detail::kNa.RopeReceiveMsg.Slot == detail::kEu.RopeReceiveMsg.Slot &&
              detail::kNa.RopeReceiveMsg.Original == detail::kEu.RopeReceiveMsg.Original - 8U);
static_assert(detail::kNa.PoleReceiveMsg.Slot == detail::kEu.PoleReceiveMsg.Slot &&
              detail::kNa.PoleReceiveMsg.Original == detail::kEu.PoleReceiveMsg.Original - 8U);
static_assert(detail::kNa.TreeAReceiveMsg.Slot == detail::kEu.TreeAReceiveMsg.Slot &&
              detail::kNa.TreeAReceiveMsg.Original == detail::kEu.TreeAReceiveMsg.Original - 8U);
static_assert(detail::kNa.TelescopeReceiveMsg.Slot == detail::kEu.TelescopeReceiveMsg.Slot &&
              detail::kNa.TelescopeReceiveMsg.Original == detail::kEu.TelescopeReceiveMsg.Original - 8U);
static_assert(detail::kNa.TrampolineMove.Slot == detail::kEu.TrampolineMove.Slot &&
              detail::kNa.TrampolineMove.Original == detail::kEu.TrampolineMove.Original - 8U);
static_assert(detail::kNa.TrampolineReceiveMsg.Slot == detail::kEu.TrampolineReceiveMsg.Slot &&
              detail::kNa.TrampolineReceiveMsg.Original == detail::kEu.TrampolineReceiveMsg.Original - 8U);
static_assert(detail::kNa.TrampolineControl.Slot == detail::kEu.TrampolineControl.Slot &&
              detail::kNa.TrampolineControl.Original == detail::kEu.TrampolineControl.Original - 8U);
static_assert(detail::kNa.BlockNoteMove.Slot == detail::kEu.BlockNoteMove.Slot &&
              detail::kNa.BlockNoteMove.Original == detail::kEu.BlockNoteMove.Original - 8U);
static_assert(detail::kNa.BlockNoteReceiveMsg.Slot == detail::kEu.BlockNoteReceiveMsg.Slot &&
              detail::kNa.BlockNoteReceiveMsg.Original == detail::kEu.BlockNoteReceiveMsg.Original - 8U);
static_assert(detail::kNa.GoalPoleMove.Slot == detail::kEu.GoalPoleMove.Slot &&
              detail::kNa.GoalPoleMove.Original == detail::kEu.GoalPoleMove.Original - 8U);
static_assert(detail::kNa.GoalPoleReceiveMsg.Slot == detail::kEu.GoalPoleReceiveMsg.Slot &&
              detail::kNa.GoalPoleReceiveMsg.Original == detail::kEu.GoalPoleReceiveMsg.Original - 8U);
static_assert(detail::kNa.PlayerSeStartSe.Slot == detail::kEu.PlayerSeStartSe.Slot &&
              detail::kNa.PlayerSeStartSe.Original == detail::kEu.PlayerSeStartSe.Original - 8U);
static_assert(detail::kNa.RailMoveMove.Slot == detail::kEu.RailMoveMove.Slot &&
              detail::kNa.RailMoveMove.Original == detail::kEu.RailMoveMove.Original - 8U);
static_assert(detail::kNa.KeyMoveMove.Slot == detail::kEu.KeyMoveMove.Slot &&
              detail::kNa.KeyMoveMove.Original == detail::kEu.KeyMoveMove.Original - 8U);
static_assert(detail::kNa.SwingLiftReceiveMsg.Slot == detail::kEu.SwingLiftReceiveMsg.Slot &&
              detail::kNa.SwingLiftReceiveMsg.Original == detail::kEu.SwingLiftReceiveMsg.Original - 8U);
static_assert(detail::kNa.BoneCoasterReceiveMsg.Slot == detail::kEu.BoneCoasterReceiveMsg.Slot &&
              detail::kNa.BoneCoasterReceiveMsg.Original == detail::kEu.BoneCoasterReceiveMsg.Original - 8U);
static_assert(detail::kNa.RailMoveNrvStandBy == detail::kEu.RailMoveNrvStandBy &&
              detail::kNa.KeyMoveNrvStandBy == detail::kEu.KeyMoveNrvStandBy);
static_assert([] {
    for (const CoopBuild& b : kCoopBuilds) {
        const auto okSlot = [](const SlotHook& h) constexpr { return h.Slot != 0U && h.Original != 0U; };
        if (!okSlot(b.CtrlUpdate) || !okSlot(b.CtrlSample) || !okSlot(b.PlayerInit) ||
            !okSlot(b.PlayerMovement) || !okSlot(b.PlayerAttackSensor) || !okSlot(b.PlayerReceiveMsg) ||
            !okSlot(b.LookAtCalcView) || !okSlot(b.LookAtCalcViewSub) || !okSlot(b.PlayerNoDamage) ||
            !okSlot(b.StageSceneDelete) || !okSlot(b.PoleMove) || !okSlot(b.RopeMove) || !okSlot(b.TreeAMove) ||
            !okSlot(b.PlayerModelAppear) || !okSlot(b.CourseSelectMove) || !okSlot(b.CourseSelectDtor) ||
            !okSlot(b.TreeAChildUpdate) || !okSlot(b.TreeACalcAnim) || !okSlot(b.TelescopeMove) ||
            !okSlot(b.TelescopeCalcAnim) || !okSlot(b.StateIsJump) || !okSlot(b.LuigiVoiceApply) ||
            !okSlot(b.MarioVoiceApply) || !okSlot(b.KillerGeneratorMove) || !okSlot(b.DokanMove) ||
            !okSlot(b.DokanReceiveMsg) || !okSlot(b.DokanWorldWarpMove) || !okSlot(b.DokanWorldWarpReceiveMsg) ||
            !okSlot(b.WarpCubeMove) || !okSlot(b.WarpCubeReceiveMsg) || !okSlot(b.WarpDoorMove) ||
            !okSlot(b.WarpDoorReceiveMsg) || !okSlot(b.ItemStockNrvWait) || !okSlot(b.RopeReceiveMsg) ||
            !okSlot(b.PoleReceiveMsg) || !okSlot(b.TreeAReceiveMsg) || !okSlot(b.TelescopeReceiveMsg) ||
            !okSlot(b.TrampolineMove) || !okSlot(b.TrampolineReceiveMsg) || !okSlot(b.TrampolineControl) ||
            !okSlot(b.BlockNoteMove) || !okSlot(b.BlockNoteReceiveMsg) || !okSlot(b.GoalPoleMove) ||
            !okSlot(b.GoalPoleReceiveMsg) || !okSlot(b.PlayerSeStartSe) || !okSlot(b.RailMoveMove) ||
            !okSlot(b.KeyMoveMove) || !okSlot(b.SwingLiftReceiveMsg) || !okSlot(b.BoneCoasterReceiveMsg)) {
            return false;
        }
        for (const SlotHook& g : b.GrabFilter) {
            if (!okSlot(g)) return false;
        }
        if (b.CourseSelectAppearReturnPc == 0U || b.CourseSelectPlayerCtorPc == 0U ||
            b.CourseSelectPlayerInitPc == 0U || b.CourseSelectPlayerUpdatePc == 0U ||
            b.SetNervePc == 0U || b.CourseSelectNrvWait == 0U ||
            b.RailMoveNrvStandBy == 0U || b.KeyMoveNrvStandBy == 0U) {
            return false;
        }
        // Within-vtable offset invariants across all builds.
        if (b.CourseSelectMove.Slot != b.CourseSelectDtor.Slot + 0x10U ||
            b.RopeReceiveMsg.Slot != b.RopeMove.Slot + 0x18U ||
            b.PoleReceiveMsg.Slot != b.PoleMove.Slot + 0x18U ||
            b.TreeAReceiveMsg.Slot != b.TreeAMove.Slot + 0x18U ||
            b.TelescopeReceiveMsg.Slot != b.TelescopeMove.Slot + 0x18U ||
            b.TrampolineReceiveMsg.Slot != b.TrampolineMove.Slot + 0x18U ||
            b.TrampolineControl.Slot != b.TrampolineMove.Slot + 0x30U ||
            b.BlockNoteReceiveMsg.Slot != b.BlockNoteMove.Slot + 0x18U ||
            b.GoalPoleReceiveMsg.Slot != b.GoalPoleMove.Slot + 0x18U) {
            return false;
        }
    }
    return true;
}());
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
            k.PoleMove.Slot == o.PoleMove.Slot || k.RopeMove.Slot == o.RopeMove.Slot ||
            k.TreeAMove.Slot == o.TreeAMove.Slot || k.TreeAChildUpdate.Slot == o.TreeAChildUpdate.Slot ||
            k.TreeACalcAnim.Slot == o.TreeACalcAnim.Slot || k.TelescopeMove.Slot == o.TelescopeMove.Slot ||
            k.TelescopeCalcAnim.Slot == o.TelescopeCalcAnim.Slot ||
            k.StateIsJump.Slot == o.StateIsJump.Slot ||
            k.LuigiVoiceApply.Slot == o.LuigiVoiceApply.Slot ||
            k.MarioVoiceApply.Slot == o.MarioVoiceApply.Slot ||
            k.KillerGeneratorMove.Slot == o.KillerGeneratorMove.Slot ||
            k.DokanMove.Slot == o.DokanMove.Slot || k.DokanReceiveMsg.Slot == o.DokanReceiveMsg.Slot ||
            k.DokanWorldWarpMove.Slot == o.DokanWorldWarpMove.Slot ||
            k.DokanWorldWarpReceiveMsg.Slot == o.DokanWorldWarpReceiveMsg.Slot ||
            k.WarpCubeMove.Slot == o.WarpCubeMove.Slot || k.WarpCubeReceiveMsg.Slot == o.WarpCubeReceiveMsg.Slot ||
            k.WarpDoorMove.Slot == o.WarpDoorMove.Slot || k.WarpDoorReceiveMsg.Slot == o.WarpDoorReceiveMsg.Slot ||
            k.ItemStockNrvWait.Slot == o.ItemStockNrvWait.Slot ||
            k.PlayerModelAppear.Slot == o.PlayerModelAppear.Slot ||
            k.CourseSelectMove.Slot == o.CourseSelectMove.Slot ||
            k.CourseSelectDtor.Slot == o.CourseSelectDtor.Slot ||
            k.RopeReceiveMsg.Slot == o.RopeReceiveMsg.Slot ||
            k.PoleReceiveMsg.Slot == o.PoleReceiveMsg.Slot ||
            k.TreeAReceiveMsg.Slot == o.TreeAReceiveMsg.Slot ||
            k.TelescopeReceiveMsg.Slot == o.TelescopeReceiveMsg.Slot ||
            k.TrampolineMove.Slot == o.TrampolineMove.Slot ||
            k.TrampolineReceiveMsg.Slot == o.TrampolineReceiveMsg.Slot ||
            k.TrampolineControl.Slot == o.TrampolineControl.Slot ||
            k.BlockNoteMove.Slot == o.BlockNoteMove.Slot ||
            k.BlockNoteReceiveMsg.Slot == o.BlockNoteReceiveMsg.Slot ||
            k.GoalPoleMove.Slot == o.GoalPoleMove.Slot || k.GoalPoleReceiveMsg.Slot == o.GoalPoleReceiveMsg.Slot ||
            k.PlayerSeStartSe.Slot == o.PlayerSeStartSe.Slot ||
            k.RailMoveMove.Slot == o.RailMoveMove.Slot || k.KeyMoveMove.Slot == o.KeyMoveMove.Slot ||
            k.SwingLiftReceiveMsg.Slot == o.SwingLiftReceiveMsg.Slot ||
            k.BoneCoasterReceiveMsg.Slot == o.BoneCoasterReceiveMsg.Slot ||
            k.CourseSelectNrvWait == o.CourseSelectNrvWait ||
            k.RailMoveNrvStandBy == o.RailMoveNrvStandBy || k.KeyMoveNrvStandBy == o.KeyMoveNrvStandBy ||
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
// BlockNoteSuper, Pole, Rope, TreeA, Telescope (docs/coop/README.md, grab objects).

}  // namespace sm3dl::coop
