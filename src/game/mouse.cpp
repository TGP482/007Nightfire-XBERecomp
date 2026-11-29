#include <algorithm>
#include <iterator>
#include <utility>

#include "common/menu.h"
#include "common/mouse_keyboard.h"
#include "common/options.h"
#include "xdk/hle.h"

// The mouse turns the view itself: the game's turn and look are stick rates, ramped and capped by 0xB7420.
namespace {

using kernel::G;

constexpr uint32_t kPlayerState = 0xD2;  // u16; 8 to 12 and 16 have no look, 0xB7610 leaves them
constexpr uint16_t kHanging = 6;         // on a cable; 0xAFB50 turns Bond round if his yaw is 0.0002 off the cable's
constexpr uint16_t kLedge = 7;           // 0xAEFD0 sets his yaw to the ledge's every frame, then the turn adds on
constexpr uint16_t kZipline = 15;        // 0xB0180 slides him down it, facing as he got on (0xAF5A0)
constexpr uint32_t kPlayerWeapon = 0xB8;
constexpr uint32_t kWeaponFlags = 0x50;  // bit 0 set by the manual aim button, 0xBA8F0
constexpr uint8_t kManualAim = 1;
constexpr uint32_t kWeaponRecord = 0x52;  // byte: its record, 0x18CFA0 on, 0x10C apart
constexpr uint32_t kRecords = 0x18CFA0;
constexpr uint32_t kRecordSize = 0x10C;
constexpr uint32_t kRecordFlags = 0x68;
constexpr uint8_t kSightStays = 0x40;  // manual aim keeps the sight in the middle and looks instead
constexpr uint32_t kPlayerController = 0xBC;
constexpr uint32_t kControllerPlayer = 0x8DE;
constexpr int8_t kPlayer1 = 0;  // the gyro turns this player alone
// radians this frame, right negative, zeroed at its start; the stick's turn is in it once the look has run, then
// 0xAD520 turns the player by it
constexpr uint32_t kControllerYawStep = 0x28;
// quarter turns, up positive; 0xB7A50 clamps it to -1..1 after the look
constexpr uint32_t kControllerPitch = 0x838;
constexpr uint32_t kControllerZoom = 0x860;  // the view's magnification, 1 unzoomed; the stick's look divides by it
// zero gravity's turn this frame (0xAA6F0), radians, down positive; its yaw is the yaw step
constexpr uint32_t kControllerPitchStep = 0x24;
constexpr uint32_t kControllerLooking = 0xF0;  // set while the stick moves the view up or down
// manual aim's sight on the view, right and up positive, which the sticks move (0xB764E) up to its reach and the
// sight's pull (0xB9950) eases the drawn one towards
constexpr uint32_t kControllerSightX = 0xD8;
constexpr uint32_t kControllerSightY = 0xDC;
constexpr uint32_t kControllerShownX = 0xE0;
constexpr uint32_t kControllerShownY = 0xE4;
constexpr uint32_t kSightReachX = 0x161B40;  // 0.296
constexpr uint32_t kSightReachY = 0x15D590;  // 0.4

constexpr float kRadiansPerDegree = 0.017453292f;
constexpr float kRadiansPerCount = 0.04f * kRadiansPerDegree;  // at sensitivity 1, as the other recomps
constexpr float kQuarterTurnsPerRadian = 0.63661975f;

// the game's Auto Aim setting, player 1's; the second while 0x260018 is set
constexpr uint32_t kAutoAim[] = {0x1FE6D1, 0x1FE6D2};
constexpr uint32_t kPlayerSettings = 0x158;  // apart, as the players' action blocks

// the guided missile (0x23670): its owner and that player's controller
constexpr uint32_t kMissileData = 0xBC;
constexpr uint32_t kMissileOwner = 0x24;
// its turn this frame at 0x23838, radians: across right positive, up and down up negative
constexpr uint32_t kMissileTurnAcross = 0x3C;
constexpr uint32_t kMissileTurnUpDown = 0x38;

// a mini helicopter's flight (0x26F50, the helicopter in edi): its pilot and, at 0x27601 from the stack pointer, its
// turn this frame as the missile's
constexpr uint32_t kCopterPilot = 0xD2;  // s16
constexpr uint32_t kCopterTurnAcross = 0x34;
constexpr uint32_t kCopterTurnUpDown = 0x30;

// a mounted turret (kind 0x47, 0x27FC0): the controller's +0x808 while the player uses it, and its aim in radians,
// right lower and down higher, as its sticks move it
constexpr uint32_t kControllerMounted = 0x808;
constexpr uint32_t kObjectKind = 0xDB;
constexpr uint8_t kTurret = 0x47;
constexpr uint32_t kObjectState = 0xD0;
constexpr uint16_t kTurretManned = 1;
constexpr uint32_t kTurretPlayer = 0xD2;
constexpr uint32_t kObjectData = 0xBC;
constexpr uint32_t kTurretPitch = 0x5C;
constexpr uint32_t kTurretYaw = 0x60;

// a Phoenix Ronin set down (0x9AA90): state 7 while its owner aims it by remote (0x9A790), and its aim in radians,
// right lower and down higher, as the look stick moves it
constexpr uint16_t kRoninAimed = 7;
constexpr uint32_t kRoninOwner = 0xA8;
constexpr uint32_t kRoninPitch = 0x84;
constexpr uint32_t kRoninYaw = 0x88;

// mouse counts the player's look took while it had no look, for what the player steers
float g_steer_dx = 0.0f;
float g_steer_dy = 0.0f;

bool Looks(uint16_t state) { return state < 8 || (state > 12 && state != 16); }

// the sticks never turn Bond on a cable, a ledge or a zipline, only look up and down
bool Turns(uint16_t state) { return state != kHanging && state != kLedge && state != kZipline; }

bool ManualAim(uint32_t player) {
    return G<uint8_t>(kernel::R32(player + kPlayerWeapon) + kWeaponFlags) & kManualAim;
}

uint8_t& RecordFlags(uint32_t player) {
    int8_t index = G<int8_t>(kernel::R32(player + kPlayerWeapon) + kWeaponRecord);
    return G<uint8_t>(kRecords + uint32_t(index) * kRecordSize + kRecordFlags);
}

// manual aim with a weapon whose own sight moves
bool WeaponSightMoves(uint32_t player) { return ManualAim(player) && !(RecordFlags(player) & kSightStays); }

// the static manual aim setting of the input the player uses now
bool StaticAim(uint32_t player) {
    uint32_t controller = kernel::R32(player + kPlayerController);
    bool keyboard = G<int8_t>(controller + kControllerPlayer) == input::KeyboardPlayer() && input::KeyboardActive();
    return keyboard ? game::Opt().mouse_static_aim : game::Opt().pad_static_aim;
}

// static manual aim gives every weapon the look of those whose sight stays in the middle
bool HoldsSight(uint32_t player) { return StaticAim(player) && WeaponSightMoves(player); }

bool SightMoves(uint32_t player) { return !StaticAim(player) && WeaponSightMoves(player); }

// in manual aim or zoomed in
bool Aiming(uint32_t player, uint32_t controller) {
    return ManualAim(player) || G<float>(controller + kControllerZoom) > 1.0f;
}

// the value moved by step within its reach; what is left over
float StepWithin(float& value, float step, float reach) {
    float moved = std::clamp(value + step, -reach, reach);
    float rest = value + step - moved;
    value = moved;
    return rest;
}

// the sight moves by the mouse, and past its reach the view turns by the rest, as the sticks turn it at the edge
void MoveSight(uint32_t controller, float across, float up) {
    float turn_across = StepWithin(G<float>(controller + kControllerSightX), across, G<float>(kSightReachX));
    float turn_up = StepWithin(G<float>(controller + kControllerSightY), up, G<float>(kSightReachY));
    G<float>(controller + kControllerYawStep) -= turn_across;
    G<float>(controller + kControllerPitch) += turn_up * kQuarterTurnsPerRadian;
    if (turn_up != 0.0f) G<uint8_t>(controller + kControllerLooking) = 1;
}

// the look adds the stick's pitch to the pitch the frame started with
void ScalePadLook(uint32_t controller, bool aim, float pitch_before) {
    const game::Options& o = game::Opt();
    float x = aim ? o.pad_aim_horizontal_sensitivity : o.pad_horizontal_sensitivity;
    float y = aim ? o.pad_aim_vertical_sensitivity : o.pad_vertical_sensitivity;
    G<float>(controller + kControllerYawStep) *= x;
    float& pitch = G<float>(controller + kControllerPitch);
    pitch = pitch_before + (pitch - pitch_before) * y;
}

bool OnTurret(uint32_t controller) {
    uint32_t mounted = kernel::R32(controller + kControllerMounted);
    return mounted && G<uint8_t>(mounted + kObjectKind) == kTurret;
}

void MouseLook(uint32_t player, uint32_t controller, bool aim) {
    if (OnTurret(controller)) return;  // the turret takes the mouse
    float dx;
    float dy;
    if (!input::TakeMouse(dx, dy, aim)) return;
    uint16_t state = G<uint16_t>(player + kPlayerState);
    if (!Looks(state)) {
        g_steer_dx += dx;
        g_steer_dy += dy;
        return;
    }
    if (!Turns(state)) dx = 0.0f;
    g_steer_dx = 0.0f;
    g_steer_dy = 0.0f;
    float per_count = kRadiansPerCount / std::max(G<float>(controller + kControllerZoom), 1.0f);
    if (SightMoves(player)) {
        MoveSight(controller, dx * per_count, -dy * per_count);
        return;
    }
    G<float>(controller + kControllerYawStep) -= dx * per_count;
    G<float>(controller + kControllerPitch) -= dy * per_count * kQuarterTurnsPerRadian;
    if (dy != 0.0f) G<uint8_t>(controller + kControllerLooking) = 1;
}

// The gyro turns player 1's view beside the stick, as the mouse does: degrees for degrees times its sensitivity,
// narrowed by the zoom. The game clamps the pitch after the look.
void GyroLook(uint32_t player, uint32_t controller) {
    const game::Options& o = game::Opt();
    gyro::Turn turn = gyro::Take(o.gyro);
    uint16_t state = G<uint16_t>(player + kPlayerState);
    if (app::MenuOpen() || !Looks(state)) return;
    float& pitch = G<float>(controller + kControllerPitch);
    if (turn.recenter) pitch = 0;
    // the gyro's yaw is left positive, as the yaw step, and its pitch down positive
    float yaw = o.invert_pad_x ? -turn.yaw : turn.yaw;
    if (!Turns(state)) yaw = 0.0f;
    float per_degree = kRadiansPerDegree / std::max(G<float>(controller + kControllerZoom), 1.0f);
    G<float>(controller + kControllerYawStep) += yaw * per_degree;
    pitch -= turn.pitch * per_degree * kQuarterTurnsPerRadian;
    if (turn.pitch != 0.0f) G<uint8_t>(controller + kControllerLooking) = 1;
}

// the mouse turns what the player steers beside the sticks, across right positive and up and down up negative
void Steer(float& across, float& up_down) {
    float dx;
    float dy;
    if (input::TakeMouse(dx, dy)) {
        g_steer_dx += dx;
        g_steer_dy += dy;
    }
    across += g_steer_dx * kRadiansPerCount;
    up_down += g_steer_dy * kRadiansPerCount;
    g_steer_dx = 0.0f;
    g_steer_dy = 0.0f;
}

}  // namespace

// the player's look each frame, from 0xAD520 (player)
X86_EXTERN_FUNC(__imp__sub_000B7610);
X86_FUNC(sub_000B7610) {
    uint32_t player = kernel::R32(ctx.esp + 4);
    uint32_t controller = kernel::R32(player + kPlayerController);
    float pitch = G<float>(controller + kControllerPitch);
    // the flag is only the look's here: the weapon's other rules for it stay
    bool hold = HoldsSight(player);
    if (hold) RecordFlags(player) |= kSightStays;
    __imp__sub_000B7610(ctx, base);
    if (hold) RecordFlags(player) &= uint8_t(~kSightStays);
    bool aim = Aiming(player, controller);
    bool keyboard = G<int8_t>(controller + kControllerPlayer) == input::KeyboardPlayer();
    if (!keyboard || !input::KeyboardActive()) ScalePadLook(controller, aim, pitch);
    if (keyboard) MouseLook(player, controller, aim);
    if (G<int8_t>(controller + kControllerPlayer) == kPlayer1) GyroLook(player, controller);
}

// the sight's pull onto targets each frame (player): the mouse aims for itself, so on the keyboard and mouse it runs
// as with Auto Aim off, whatever the setting, and the drawn sight is where the mouse put it
X86_EXTERN_FUNC(__imp__sub_000B9950);
X86_FUNC(sub_000B9950) {
    uint32_t player_object = kernel::R32(ctx.esp + 4);
    uint32_t controller = kernel::R32(player_object + kPlayerController);
    int player = G<int8_t>(controller + kControllerPlayer);
    if (player != input::KeyboardPlayer() || !input::KeyboardActive()) {
        __imp__sub_000B9950(ctx, base);
        return;
    }
    uint32_t own = uint32_t(player) * kPlayerSettings;
    uint8_t setting[std::size(kAutoAim)];
    for (size_t i = 0; i < std::size(kAutoAim); i++) setting[i] = std::exchange(G<uint8_t>(kAutoAim[i] + own), 0);
    __imp__sub_000B9950(ctx, base);
    for (size_t i = 0; i < std::size(kAutoAim); i++) G<uint8_t>(kAutoAim[i] + own) = setting[i];
    if (!SightMoves(player_object)) return;
    G<float>(controller + kControllerShownX) = G<float>(controller + kControllerSightX);
    G<float>(controller + kControllerShownY) = G<float>(controller + kControllerSightY);
}

// a turret's frame (turret): the mouse aims it beside the sticks, before the frame clamps the aim
X86_EXTERN_FUNC(__imp__sub_00027FC0);
X86_FUNC(sub_00027FC0) {
    uint32_t turret = kernel::R32(ctx.esp + 4);
    bool manned = G<uint16_t>(turret + kObjectState) == kTurretManned;
    float dx;
    float dy;
    if (manned && G<int16_t>(turret + kTurretPlayer) == input::KeyboardPlayer() && input::TakeMouse(dx, dy)) {
        uint32_t data = kernel::R32(turret + kObjectData);
        G<float>(data + kTurretYaw) -= dx * kRadiansPerCount;
        G<float>(data + kTurretPitch) += dy * kRadiansPerCount;
    }
    __imp__sub_00027FC0(ctx, base);
}

// a Phoenix Ronin's frame (Ronin): the mouse aims it beside the sticks, before the frame clamps the aim
X86_EXTERN_FUNC(__imp__sub_0009AA90);
X86_FUNC(sub_0009AA90) {
    uint32_t ronin = kernel::R32(ctx.esp + 4);
    uint32_t data = kernel::R32(ronin + kObjectData);
    uint32_t owner = kernel::R32(data + kRoninOwner);
    bool aimed = owner && G<uint16_t>(ronin + kObjectState) == kRoninAimed;
    uint32_t controller = aimed ? kernel::R32(owner + kPlayerController) : 0;
    if (controller && G<int8_t>(controller + kControllerPlayer) == input::KeyboardPlayer()) {
        float across = 0.0f;
        float up_down = 0.0f;
        Steer(across, up_down);
        G<float>(data + kRoninYaw) -= across;
        G<float>(data + kRoninPitch) += up_down;
    }
    __imp__sub_0009AA90(ctx, base);
}

// at 0x23838 in a guided missile's flight (the missile in edi): the mouse turns it beside the sticks
void GuidedMissileMouse(X86Context& ctx, uint8_t*) {
    uint32_t owner = kernel::R32(kernel::R32(ctx.edi + kMissileData) + kMissileOwner);
    uint32_t controller = kernel::R32(owner + kPlayerController);
    if (G<int8_t>(controller + kControllerPlayer) != input::KeyboardPlayer()) return;
    Steer(G<float>(ctx.esp + kMissileTurnAcross), G<float>(ctx.esp + kMissileTurnUpDown));
}

// at 0x27601 in a mini helicopter's flight while a player flies it
void CopterMouse(X86Context& ctx, uint8_t*) {
    if (G<int16_t>(ctx.edi + kCopterPilot) != input::KeyboardPlayer()) return;
    Steer(G<float>(ctx.esp + kCopterTurnAcross), G<float>(ctx.esp + kCopterTurnUpDown));
}

namespace {

// the mouse turns a move that sets its own turn steps from the sticks, before it applies them
void TurnStepsByMouse(uint32_t player, uint32_t controller) {
    if (G<int8_t>(controller + kControllerPlayer) != input::KeyboardPlayer()) return;
    bool aim = Aiming(player, controller);
    float dx;
    float dy;
    if (!input::TakeMouse(dx, dy, aim)) return;
    float per_count = kRadiansPerCount / std::max(G<float>(controller + kControllerZoom), 1.0f);
    G<float>(controller + kControllerYawStep) -= dx * per_count;
    G<float>(controller + kControllerPitchStep) += dy * per_count;
}

}  // namespace

// at 0xAA805 in zero gravity's move (Bond's states 8 and 9, Equinox), the controller in esi
void ZeroGravityMouse(X86Context& ctx, uint8_t*) {
    constexpr uint32_t kPlayer = 0x94;  // from the stack pointer
    TurnStepsByMouse(kernel::R32(ctx.esp + kPlayer), ctx.esi);
}

// at 0xAAE6E in the debug fly move (state 5, 0xAAC40), the player in ebx and the controller in esi
void FlyMouse(X86Context& ctx, uint8_t*) { TurnStepsByMouse(ctx.ebx, ctx.esi); }
