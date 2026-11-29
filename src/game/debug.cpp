#include "app/app.h"
#include "common/guest_call.h"
#include "common/mouse_keyboard.h"
#include "common/options.h"
#include "xdk/hle.h"

// The debug page runs what the game's own debug menu (0x81B50 to 0x81C10) does, which the release never opens. Bond's
// damage (0xAC0A0) leaves his health while 0x1F65DC is set, and taking ammo (0xB6F40) leaves the count while 0x1F65E4
// is; a profile load (0x7F090) and the game's reset (0x197D0) clear them, so they are set every frame. Its noclip
// (0x81A50) puts Bond in the fly movement (0xAAC40), which a level's start (0xE032F) ends; with NOCLIP on, the noclip
// key flips it. Its level load (0x81979) asks the level change (0xBDDF0) for the level and fades out to it.
namespace {

using kernel::G;
using kernel::R32;

constexpr uint32_t kInvincible = 0x1F65DC;
constexpr uint32_t kInfiniteAmmo = 0x1F65E4;

// noclip
constexpr uint32_t kFlying = 0x1FEC49;  // byte, with a copy beside it
constexpr uint32_t kFlyingCopy = 0x1FEC4A;
constexpr uint32_t kPlayer1 = 0x1F6654;     // player 1's character, null outside a level
constexpr uint32_t kSetMovement = 0xA9720;  // cdecl (character, movement)
constexpr uint32_t kFly = 5;
constexpr uint32_t kWalk = 0;

// level load
constexpr uint32_t kGameState = 0x6AA70;
constexpr uint32_t kInLevel = 2;  // the main menu is a level too
constexpr uint32_t kDifficulty = 0x1F65A8;
constexpr uint32_t kAgent = 1;
constexpr uint32_t k00Agent = 3;
constexpr uint32_t kFreshStart = 0x260044;
constexpr uint32_t kChangeLevel = 0xBDDF0;  // cdecl (level, keep the inventory, no loading screen)
constexpr uint32_t kQueueState = 0x6ABF0;   // cdecl (state, fade time, alpha)
constexpr uint32_t kFadeOut = 7;
constexpr float kFadeTime = 80.0f;
constexpr uint32_t kOpaque = 0xFF;
constexpr uint32_t kStopMusic = 0xC5030;   // cdecl (1)
constexpr uint32_t kCloseMenus = 0x942B0;  // cdecl (player)

bool g_noclip = false;  // the noclip key's

void UpdateNoclip(X86Context& ctx) {
    static bool was_held = false;
    bool held = input::Held("noclip");
    if (!game::Opt().noclip) g_noclip = false;
    else if (held && !was_held) g_noclip = !g_noclip;
    was_held = held;
    bool on = g_noclip;
    uint32_t player = R32(kPlayer1);
    bool flying = G<uint8_t>(kFlying) != 0;
    if (!player || flying == on) return;
    G<uint8_t>(kFlying) = on;
    G<uint8_t>(kFlyingCopy) = on;
    kernel::CallGuest(ctx, kSetMovement, {player, on ? kFly : kWalk});
}

void LoadLevel(X86Context& ctx, uint32_t level) {
    uint32_t difficulty = R32(kDifficulty);
    if (difficulty < kAgent || difficulty > k00Agent) kernel::W32(kDifficulty, kAgent);
    kernel::W32(kFreshStart, 1);
    kernel::CallGuest(ctx, kChangeLevel, {level, 0, 0});
    kernel::CallGuest(ctx, kQueueState, {kFadeOut, game::Bits(kFadeTime), kOpaque});
    kernel::CallGuest(ctx, kStopMusic, {1});
    kernel::CallGuest(ctx, kCloseMenus, {0});
}

}  // namespace

bool game::HasNoclip() { return true; }

// at 0x6ACA0, the frame's start
void DebugFrame(X86Context& ctx, uint8_t*) {
    if (!game::kDebug) return;
    game::Options& o = game::Opt();
    kernel::W32(kInvincible, o.invincibility);
    kernel::W32(kInfiniteAmmo, o.infinite_ammo);
    if (kernel::CallGuest(ctx, kGameState, {}) != kInLevel) return;
    UpdateNoclip(ctx);
    uint32_t level = o.debug_level;
    if (!level) return;
    o.debug_level = 0;
    app::Save();
    LoadLevel(ctx, level);
}
