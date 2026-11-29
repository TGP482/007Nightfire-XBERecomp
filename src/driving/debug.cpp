#include "common/guest_call.h"
#include "common/options.h"
#include "xdk/hle.h"

// The debug page in Driving.xbe, which has no debug menu of its own. The player's health (+0x49C) is what the car's
// damage (0x6F470, 0x6F780) takes from through its health pointer (+0x58, which 0x6F7E0 points there); invincibility
// leaves it. A shot (0xBB2B0) takes its count off the weapon's ammo and its clip; infinite ammo skips both for the
// player's weapons. A level asked for ends the mission as failed and goes back to default.xbe (0x130740), which
// loads it from its menus.
namespace {

using kernel::R32;

constexpr uint32_t kPlayer = 0x239220;
constexpr uint32_t kPlayerHealth = 0x49C;
constexpr uint32_t kCarHealth = 0x58;  // pointer
constexpr uint32_t kPlayerWeapons = 0x23923C;
// the launch data, as default.xbe handed it over and reads it back
constexpr uint32_t kLaunchData = 0x243B90;
constexpr uint32_t kResult = 0x244508;
constexpr uint32_t kFailed = 1;
constexpr uint32_t kReturn = 0x130740;  // thiscall (launch data, image)
constexpr uint32_t kDefaultXbe = 0;

bool KeepsHealth(uint32_t car) {
    uint32_t player = R32(kPlayer);
    bool own = player && R32(car + kCarHealth) == player + kPlayerHealth;
    return game::kDebug && game::Opt().invincibility && own;
}

}  // namespace

bool game::HasNoclip() { return false; }

// at 0xBB8F5 and 0xBB92B, in place of the ammo's and the clip's update; the weapons in edi
bool DrivingKeepAmmo(X86Context& ctx, uint8_t*) {
    return game::kDebug && game::Opt().infinite_ammo && ctx.edi == R32(kPlayerWeapons);
}

// at 0x5BA80, the main loop's frame
void DrivingDebugFrame(X86Context& ctx, uint8_t*) {
    if (!game::kDebug || !game::Opt().debug_level) return;
    kernel::W32(kResult, kFailed);
    game::CallThis(ctx, kReturn, kLaunchData, {kDefaultXbe});
}

// a car's damage, thiscall (amount)
X86_EXTERN_FUNC(__imp__sub_0006F470);
X86_FUNC(sub_0006F470) {
    if (KeepsHealth(ctx.ecx)) return kernel::Return(ctx, 0, 1);
    __imp__sub_0006F470(ctx, base);
}

// a car's hit, thiscall with six arguments, the amount third; 0x20 back
X86_EXTERN_FUNC(__imp__sub_0006F780);
X86_FUNC(sub_0006F780) {
    constexpr uint32_t kHitResult = 0x20;
    if (KeepsHealth(ctx.ecx)) return kernel::Return(ctx, kHitResult, 6);
    __imp__sub_0006F780(ctx, base);
}
