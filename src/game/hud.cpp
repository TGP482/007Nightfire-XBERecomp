#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <mutex>
#include <unordered_map>

#include "common/aspect.h"
#include "common/options.h"
#include "game/fpsfixes/animated_textures.h"
#include "xdk/hle.h"

// The 2D is laid out on the 640x480 frame, which a wider output shows at its own shape. While a player's view, the
// HUD's or the menus' draws its 2D layer, each sprite keeps its 4:3 shape at its panel's side of the view, with s the
// 4:3 share of the output's width: x' = left + (x - left) * s + anchor * width * (1 - s). A side of a sprite on a side
// of the view stays there and its other side goes where a centered sprite's would, so a full-screen overlay built
// from pieces still covers the view. Markers the HUD places on the world through the view's projection (0xDB230),
// which already fits the wide view, are moved out as far as their panel's placement brings them in, so only their
// width narrows. The grapple's icon is one, placed by the ammo panel on the right; near a side of the view it is no
// overlay piece, so it keeps its shape there.

namespace {

constexpr uint32_t kViews = 0x1F661C;  // one per player, then the other cameras
constexpr uint32_t kViewCount = 11;
constexpr uint32_t kPlayerViews = 5;  // the players, then the cutscene camera (4), which draws the subtitles
constexpr uint32_t kHudView = 5;   // the view id the HUD panels' items carry
constexpr uint32_t kMenuView = 7;  // the menus' items, built by 0x72D10
constexpr uint32_t kLoadingView = 10;  // the loading screen's picture and hint (0xBF9F0)
// byte: a level is loading, 0xBFA60 to 0xDFF90; the frames between file reads (0xDC8A0) draw its dots by themselves
constexpr uint32_t kLoading = 0x2ADF50;
// view: its rectangle on the frame, floats
constexpr uint32_t kViewLeft = 0xDC;
constexpr uint32_t kViewRight = 0xE0;

// 2D layer, cdecl (view, items, first, end)
constexpr uint32_t kLayerArgs = 4;
constexpr uint32_t kArgView = 0;
constexpr uint32_t kArgItems = 1;
constexpr uint32_t kArgFirst = 2;
constexpr uint32_t kArgEnd = 3;

// a player's HUD, built by 0xB6AA0 (player, from) unless from's +0xDB is 2 or 0x11
constexpr uint32_t kPlayerHud = 0x770;
constexpr uint32_t kFromKind = 0xDB;
// HUD: panel slots from +8; slot +0 descriptor, +8 its items, then the items the panel adds
constexpr uint32_t kHudSlots = 0x08;
constexpr uint32_t kSlotCount = 22;
constexpr uint32_t kSlotSize = 0x20;
constexpr uint32_t kSlotItems = 0x08;
constexpr uint32_t kSlotItemCount = 0x18;    // ushort
constexpr uint32_t kDescriptorExtra = 0x16;  // ushort

// sprite list, cdecl (records, count): what the 2D layer queued
constexpr uint32_t kRecordSize = 0x30;
constexpr uint32_t kRecordX = 0x10;
constexpr uint32_t kRecordW = 0x18;

// sprite queue, cdecl (x, y, w, h, u, v, uw, vh, colour): frame pixels
constexpr uint32_t kSpriteX = 4;
constexpr uint32_t kSpriteY = 8;
constexpr uint32_t kSpriteW = 0xC;
constexpr uint32_t kSpriteH = 0x10;
constexpr uint32_t kSpriteU = 0x14;
constexpr uint32_t kSpriteUw = 0x1C;

constexpr float kFrameMiddleX = 320;
constexpr float kFrameMiddleY = 240;
constexpr uint32_t kFmvFill = 0;
constexpr uint32_t kFmv43 = 1;
// a menu page's background film (page +0xC4) loops (0x93115); the menus stay 4:3, so it does too
constexpr uint32_t kFilmLoops = 8;  // 0xDCCD0's second argument, from the stack pointer
constexpr uint32_t kReplayFilm = 0x4E504C59;  // 0xDCCD0's "NPLY": the film playing again
// films FILL would cut: the EA and MGM logos (any language's, 0xDCCD0 picks it from this id) and the ending
constexpr uint32_t kEaFilm = 0x7370048;
constexpr uint32_t kMgmFilm = 0x7380048;
constexpr uint32_t kEndFilm = 0x73F0048;
// byte: 0xE8CF0 decodes no picture on the call after one that decoded, the console's next 60 Hz frame
constexpr uint32_t kFilmSkipDecode = 0x2FF761;
constexpr std::chrono::duration<double> kConsoleFrame{1.0 / 60};
constexpr uint32_t kSprite = 0xE6790;
constexpr float kFrameWidth = 640;
constexpr float kFrameHeight = 480;
constexpr uint32_t kBlack = 0xFF000000;  // the film's 0xFF808080 is full colour
constexpr float kSlack = 0.5f;
constexpr float kLeft = 0;
constexpr float kCenter = 0.5f;
constexpr float kRight = 1;
constexpr float kAuto = -1;  // the third of the view the item draws in

// HUD panel descriptors placed at a side; the other panels stay in the middle. The multiplayer panels hold their
// pieces anywhere on the screen and place them every frame
struct Panel {
    uint32_t descriptor;
    float anchor;
};
constexpr uint32_t kHealthRing = 0x17FDE8;
constexpr uint32_t kActionIcon = 18;  // the ring's item 0xB2B50 shows at the top right: grapple, hang...
constexpr uint32_t kGrappleMarker = 7;  // the ammo panel's item 0xB1F90 puts on the nearest grapple point
constexpr Panel kPanels[] = {{kHealthRing, kLeft},  // health ring
                             {0x17F930, kRight},  // ammo
                             {0x180FBC, kRight},  // ammo, multiplayer
                             {0x181138, kAuto},   // multiplayer health bar
                             {0x181180, kAuto},
                             {0x1812D4, kAuto},
                             {0x1806D8, kAuto},   // multiplayer radar
                             {0x180EC4, kRight}};  // Equinox's missile silos

uint32_t g_view = 0;  // while its 2D layer draws
// while a panel places its markers on the world, its anchor (0xB4760 its targets and 0xB4330 the flare in the middle,
// 0xB1F90 the grapple's icon on the right); kAuto while none does
float g_marker_anchor = kAuto;
bool g_film = false;  // the film player's frame draws
bool g_side_bars = false;  // DrawSideBars draws
bool g_film_43 = false;  // the film playing stays 4:3: a menu page's background, the EA logo or the ending
float g_anchor = kCenter;
bool g_marker = false;  // the run of items is placed on the world
std::mutex g_lock;
std::unordered_map<uint32_t, float> g_anchors;  // 2D item -> its panel's anchor
// 2D items placed on the world -> the anchor their place was moved out by, which places them in place of their panel's
std::unordered_map<uint32_t, float> g_markers;

float AnchorOf(uint32_t item) {
    std::lock_guard<std::mutex> lock(g_lock);
    auto marker = g_markers.find(item);
    if (marker != g_markers.end()) return marker->second;
    auto it = g_anchors.find(item);
    return it == g_anchors.end() ? kCenter : it->second;
}

bool IsMarker(uint32_t item) {
    std::lock_guard<std::mutex> lock(g_lock);
    return g_markers.contains(item);
}

float AnchorAt(uint32_t records, int32_t count) {
    if (count <= 0) return kAuto;
    float lo = kernel::G<float>(records + kRecordX);
    float hi = lo;
    for (int32_t i = 0; i < count; i++) {
        float x = kernel::G<float>(records + i * kRecordSize + kRecordX);
        lo = std::min(lo, x);
        hi = std::max(hi, x + kernel::G<float>(records + i * kRecordSize + kRecordW));
    }
    float left = kernel::G<float>(g_view + kViewLeft);
    float right = kernel::G<float>(g_view + kViewRight);
    float third = (right - left) / 3;
    float middle = (lo + hi) / 2;
    if (middle < left + third) return kLeft;
    return middle > right - third ? kRight : kCenter;
}

float Placed(float x, float anchor, float left, float right) {
    float share = game::NarrowShare();
    return left + (x - left) * share + anchor * (right - left) * (1 - share);
}

// both sides by the anchor, so the sprite keeps its shape
void PlaceBoth(float& x, float& w, float anchor, float left, float right) {
    float end = Placed(x + w, anchor, left, right);
    x = Placed(x, anchor, left, right);
    w = end - x;
}

// a side on a side of the view stays there, and the other goes where a centered sprite's would
void Place(float& x, float& w, float anchor, float left, float right) {
    bool at_left = x <= left + kSlack;
    bool at_right = x + w >= right - kSlack;
    if (at_left || at_right) anchor = kCenter;
    float x1 = at_left ? x : Placed(x, anchor, left, right);
    float x2 = at_right ? x + w : Placed(x + w, anchor, left, right);
    x = x1;
    w = x2 - x1;
}

// the sides beside a picture narrowed to 4:3, where older frames would show: its texture times black, as sprites so
// they keep their place among its draws
void DrawSideBars(X86Context& ctx, float width) {
    g_side_bars = true;
    for (float left : {0.0f, kFrameWidth - width}) {
        std::array<uint32_t, 9> args = {std::bit_cast<uint32_t>(left), 0, std::bit_cast<uint32_t>(width),
                                        std::bit_cast<uint32_t>(kFrameHeight), 0, 0, 0, 0, kBlack};
        kernel::CallGuest(ctx, kSprite, args.data(), args.size());
    }
    g_side_bars = false;
}

// a sprite into the 4:3 middle of the frame
void Narrow(X86Context& ctx) {
    float& x = kernel::G<float>(ctx.esp + kSpriteX);
    float& w = kernel::G<float>(ctx.esp + kSpriteW);
    float share = game::NarrowShare();
    x = kFrameMiddleX + (x - kFrameMiddleX) * share;
    w *= share;
}

void NarrowToMiddle(X86Context& ctx) {
    Narrow(ctx);
    DrawSideBars(ctx, (kFrameWidth - kernel::G<float>(ctx.esp + kSpriteW)) / 2);
}

// The film is one 640x480 sprite, which a wider frame would stretch: FILL widens its height with it, so the film
// keeps its shape and fills the screen (the letterbox bars go past the edges) up to 16:9, past which it fills a 16:9
// box in the middle; 4:3 narrows it into the middle.
void PlaceFilm(X86Context& ctx) {
    if (!game::Wide()) return;
    float& y = kernel::G<float>(ctx.esp + kSpriteY);
    float& h = kernel::G<float>(ctx.esp + kSpriteH);
    uint32_t scale = g_film_43 ? kFmv43 : game::Opt().fmv_scale;
    if (scale == kFmvFill) {
        float& x = kernel::G<float>(ctx.esp + kSpriteX);
        float& w = kernel::G<float>(ctx.esp + kSpriteW);
        float box = game::WideBoxWidth();
        float fill = box / game::NarrowShare();
        x = kFrameMiddleX + (x - kFrameMiddleX) * box;
        w *= box;
        y = kFrameMiddleY + (y - kFrameMiddleY) * fill;
        h *= fill;
        if (box < 1) DrawSideBars(ctx, (kFrameWidth - w) / 2);
        return;
    }
    NarrowToMiddle(ctx);
}

// a textured sprite over the whole frame in the menus' view (the title screen's picture) or the loading screen's
bool Background(X86Context& ctx) {
    bool menu = g_view == kernel::R32(kViews + kMenuView * 4);
    bool loading = g_view == kernel::R32(kViews + kLoadingView * 4);
    if (!g_view || !(menu || loading)) return false;
    float x = kernel::G<float>(ctx.esp + kSpriteX);
    float y = kernel::G<float>(ctx.esp + kSpriteY);
    float w = kernel::G<float>(ctx.esp + kSpriteW);
    float h = kernel::G<float>(ctx.esp + kSpriteH);
    bool covers = x <= kSlack && y <= kSlack && w >= kFrameWidth - kSlack && h >= kFrameHeight - kSlack;
    return covers && kernel::G<float>(ctx.esp + kSpriteUw) != 0.0f;
}

// the view's projection, cdecl (point, out x y depth, view index)
constexpr uint32_t kProjectOut = 8;
constexpr uint32_t kProjectView = 0xC;
constexpr uint32_t kViewWidth = 0xF8;

// x from the view's left, where the anchor's placement narrows it back to
void Unnarrow(float& x, uint32_t index, float anchor) {
    uint32_t view = index < kViewCount ? kernel::R32(kViews + index * 4) : 0;
    if (!view) return;
    float width = kernel::G<float>(view + kViewWidth);
    float share = game::NarrowShare();
    x = (x - anchor * width * (1 - share)) / share;
}

void PlaceMarkers(X86Context& ctx, uint8_t* base, void (*panel)(X86Context&, uint8_t*), float anchor) {
    g_marker_anchor = anchor;
    panel(ctx, base);
    g_marker_anchor = kAuto;
}

}  // namespace

X86_EXTERN_FUNC(__imp__sub_000DB230);
X86_FUNC(sub_000DB230) {
    uint32_t out = kernel::R32(ctx.esp + kProjectOut);
    uint32_t index = kernel::G<uint16_t>(ctx.esp + kProjectView);
    __imp__sub_000DB230(ctx, base);
    if (g_marker_anchor != kAuto && game::Wide() && out) Unnarrow(kernel::G<float>(out), index, g_marker_anchor);
}

// manual aim's sight (eax the controller, esi its item): 0xB4B60 places it by the shown sight on the view's width,
// where the shot goes, so it moves out as far as its centered placement brings it in
constexpr uint32_t kControllerPlayer = 0x8DE;
constexpr uint32_t kItemX = 0x24;  // short, view pixels

X86_EXTERN_FUNC(__imp__sub_000B4B60);
X86_FUNC(sub_000B4B60) {
    uint32_t controller = ctx.eax;
    uint32_t item = ctx.esi;
    __imp__sub_000B4B60(ctx, base);
    if (!item || !game::Wide()) return;
    int16_t& item_x = kernel::G<int16_t>(item + kItemX);
    float x = item_x;
    Unnarrow(x, kernel::G<int8_t>(controller + kControllerPlayer), kCenter);
    item_x = int16_t(std::lround(x));
}

// the HUD's panels that place world markers, cdecl (player, slot, descriptor)
X86_EXTERN_FUNC(__imp__sub_000B4760);
X86_FUNC(sub_000B4760) { PlaceMarkers(ctx, base, __imp__sub_000B4760, kCenter); }

X86_EXTERN_FUNC(__imp__sub_000B4330);
X86_FUNC(sub_000B4330) { PlaceMarkers(ctx, base, __imp__sub_000B4330, kCenter); }

X86_EXTERN_FUNC(__imp__sub_000B1F90);
X86_FUNC(sub_000B1F90) {
    uint32_t slot = kernel::R32(ctx.esp + 8);
    PlaceMarkers(ctx, base, __imp__sub_000B1F90, kRight);
    uint32_t items = slot ? kernel::R32(slot + kSlotItems) : 0;
    uint32_t marker = items ? kernel::R32(items + kGrappleMarker * 4) : 0;
    if (!marker) return;
    std::lock_guard<std::mutex> lock(g_lock);
    g_markers[marker] = kRight;
}

// The multiplayer names and the assassination target's icon (0xB54D0) are placed on the projected point less half
// their width, from the view's left. Their center moves out as far as a centered placement brings it in.
namespace {

// slot: the items the panel adds, as many as its descriptor's +0x16; a name may be another item next frame
constexpr uint32_t kSlotAdded = 0x04;
constexpr uint32_t kDescriptorAdded = 0x16;
constexpr uint32_t kNameHalfWidth = 0x54;  // from the stack pointer at 0xB5A11, the name's item in ecx
constexpr uint32_t kTargetWidth = 0x20;    // from the stack pointer at 0xB5BB9, the target's item in esi
int g_names_view = 0;  // the player whose names 0xB54D0 places

void CenterOnWorld(uint32_t item, float half) {
    uint32_t view = kernel::R32(kViews + uint32_t(g_names_view) * 4);
    if (!item || !view) return;
    int16_t& x = kernel::G<int16_t>(item + kItemX);
    float left = kernel::G<float>(view + kViewLeft);
    float center = float(x) - left + half;
    Unnarrow(center, uint32_t(g_names_view), kCenter);
    x = int16_t(std::lround(left + center - half));
    std::lock_guard<std::mutex> lock(g_lock);
    g_markers[item] = kCenter;
}

}  // namespace

// a player's multiplayer names and radar, cdecl (player, slot, descriptor)
X86_EXTERN_FUNC(__imp__sub_000B54D0);
X86_FUNC(sub_000B54D0) {
    uint32_t controller = kernel::R32(ctx.esp + 4);
    uint32_t slot = kernel::R32(ctx.esp + 8);
    uint32_t descriptor = slot ? kernel::R32(slot) : 0;
    uint32_t added = slot ? kernel::R32(slot + kSlotAdded) : 0;
    if (added && descriptor) {
        uint32_t count = kernel::G<uint16_t>(descriptor + kDescriptorAdded);
        std::lock_guard<std::mutex> lock(g_lock);
        for (uint32_t i = 0; i < count; i++) g_markers.erase(kernel::R32(added + i * 4));
    }
    g_names_view = controller ? kernel::G<int8_t>(controller + kControllerPlayer) : 0;
    __imp__sub_000B54D0(ctx, base);
}

void NameOnWorld(X86Context& ctx, uint8_t*) { CenterOnWorld(ctx.ecx, kernel::G<float>(ctx.esp + kNameHalfWidth)); }

void TargetOnWorld(X86Context& ctx, uint8_t*) {
    CenterOnWorld(ctx.esi, kernel::G<float>(ctx.esp + kTargetWidth) / 2);
}

// a film starts, cdecl (film, loops, volume)
X86_EXTERN_FUNC(__imp__sub_000DCCD0);
X86_FUNC(sub_000DCCD0) {
    uint32_t film = kernel::R32(ctx.esp + 4);
    bool loops = kernel::G<uint8_t>(ctx.esp + kFilmLoops) != 0;
    if (film != kReplayFilm) g_film_43 = loops || film == kEaFilm || film == kMgmFilm || film == kEndFilm;
    __imp__sub_000DCCD0(ctx, base);
}

// the film player's frame
X86_EXTERN_FUNC(__imp__sub_000E8CF0);
X86_FUNC(sub_000E8CF0) {
    using Clock = std::chrono::steady_clock;
    static Clock::time_point decoded;
    // the skip lasts that frame's time only, so a capped frame rate still shows every picture
    uint8_t& skip = kernel::G<uint8_t>(kFilmSkipDecode);
    if (skip && Clock::now() - decoded >= kConsoleFrame) skip = 0;
    g_film = true;
    __imp__sub_000E8CF0(ctx, base);
    g_film = false;
    if (skip) decoded = Clock::now();
}

X86_EXTERN_FUNC(__imp__sub_000B6AA0);
X86_FUNC(sub_000B6AA0) {
    uint32_t player = kernel::R32(ctx.esp + 4);
    uint32_t from = kernel::R32(ctx.esp + 8);
    __imp__sub_000B6AA0(ctx, base);
    uint8_t kind = from ? kernel::G<uint8_t>(from + kFromKind) : 0;
    uint32_t hud = kind == 0x02 || kind == 0x11 ? 0 : kernel::R32(player + kPlayerHud);
    if (!hud) return;
    std::lock_guard<std::mutex> lock(g_lock);
    for (uint32_t s = 0; s < kSlotCount; s++) {
        uint32_t slot = hud + kHudSlots + s * kSlotSize;
        uint32_t descriptor = kernel::R32(slot);
        for (const Panel& panel : kPanels) {
            if (panel.descriptor != descriptor) continue;
            uint32_t items = kernel::R32(slot + kSlotItems);
            uint32_t count = kernel::G<uint16_t>(slot + kSlotItemCount);
            count += kernel::G<uint16_t>(descriptor + kDescriptorExtra);
            for (uint32_t i = 0; i < count; i++) {
                uint32_t item = kernel::R32(items + i * 4);
                if (!item) continue;
                bool icon = descriptor == kHealthRing && i == kActionIcon;
                g_anchors[item] = icon ? kRight : panel.anchor;
            }
        }
    }
}

// a new 2D item, eax
X86_EXTERN_FUNC(__imp__sub_000CEC90);
X86_FUNC(sub_000CEC90) {
    __imp__sub_000CEC90(ctx, base);
    std::lock_guard<std::mutex> lock(g_lock);
    g_anchors.erase(ctx.eax);
    g_markers.erase(ctx.eax);
}

X86_EXTERN_FUNC(__imp__sub_000D9410);
X86_FUNC(sub_000D9410) {
    game::EndScene();  // TAA resolves the scene before a 2D layer goes over it
    uint32_t args[kLayerArgs];
    for (uint32_t i = 0; i < kLayerArgs; i++) args[i] = kernel::R32(ctx.esp + 4 + i * 4);
    uint32_t index = 0;
    while (index < kViewCount && kernel::R32(kViews + index * 4) != args[kArgView]) index++;
    if (index == kHudView && game::g_hud_hidden) {
        kernel::Return(ctx, 0, 0);
        return;
    }
    bool narrowed = index < kPlayerViews || index == kHudView || index == kMenuView || index == kLoadingView;
    uint32_t first = args[kArgFirst];
    uint32_t end = args[kArgEnd];
    if (!narrowed || !game::Wide() || first >= end) return __imp__sub_000D9410(ctx, base);
    // runs of items with one anchor: each call flushes its sprites before it returns
    uint32_t ret = kernel::R32(ctx.esp);
    g_view = args[kArgView];
    for (uint32_t i = first; i < end;) {
        uint32_t item = kernel::R32(args[kArgItems] + i * 4);
        float anchor = AnchorOf(item);
        bool marker = IsMarker(item);
        uint32_t next = i + 1;
        while (anchor != kAuto && next < end) {
            uint32_t other = kernel::R32(args[kArgItems] + next * 4);
            if (AnchorOf(other) != anchor || IsMarker(other) != marker) break;
            next++;
        }
        if (i != first) {
            ctx.esp -= 4;  // the previous call's ret took the return address
            kernel::W32(ctx.esp, ret);
        }
        args[kArgFirst] = i;
        args[kArgEnd] = next;
        for (uint32_t a = 0; a < kLayerArgs; a++) kernel::W32(ctx.esp + 4 + a * 4, args[a]);
        g_anchor = anchor;
        g_marker = marker;
        __imp__sub_000D9410(ctx, base);
        i = next;
    }
    g_view = 0;
    g_marker = false;
}

// an auto item takes its side from the first sprites it flushes; the sprites' animated textures read their own clock
X86_EXTERN_FUNC(__imp__sub_000DE3D0);
X86_FUNC(sub_000DE3D0) {
    game::TextureClock clock;
    if (g_view && g_anchor == kAuto) g_anchor = AnchorAt(kernel::R32(ctx.esp + 4), kernel::G<int16_t>(ctx.esp + 8));
    __imp__sub_000DE3D0(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_000E6790);
X86_FUNC(sub_000E6790) {
    if (g_side_bars) return __imp__sub_000E6790(ctx, base);
    if (g_film) PlaceFilm(ctx);
    // the menus and the loading screen stay 4:3, so their full screen picture does too
    if (!g_film && game::Wide() && Background(ctx)) {
        NarrowToMiddle(ctx);
        return __imp__sub_000E6790(ctx, base);
    }
    if (!g_film && !g_view && game::Wide() && kernel::G<uint8_t>(kLoading)) {
        Narrow(ctx);
        return __imp__sub_000E6790(ctx, base);
    }
    if (!g_view) return __imp__sub_000E6790(ctx, base);
    float left = kernel::G<float>(g_view + kViewLeft);
    float right = kernel::G<float>(g_view + kViewRight);
    float middle = (left + right) / 2;
    float& x = kernel::G<float>(ctx.esp + kSpriteX);
    float& w = kernel::G<float>(ctx.esp + kSpriteW);
    float& u = kernel::G<float>(ctx.esp + kSpriteU);
    float& uw = kernel::G<float>(ctx.esp + kSpriteUw);
    if (g_marker) {
        PlaceBoth(x, w, g_anchor, left, right);
        return __imp__sub_000E6790(ctx, base);
    }
    bool at_left = x <= left + kSlack;
    bool at_right = x + w >= right - kSlack;
    // the menus stay 4:3, so a picture at one side of the frame narrows with the rest
    if (at_left != at_right && g_view == kernel::R32(kViews + kMenuView * 4)) {
        PlaceBoth(x, w, kCenter, left, right);
        return __imp__sub_000E6790(ctx, base);
    }
    // a picture from one side past the middle (a band whose ring frames another picture): split there, so the
    // far part narrows with what is drawn over it and the rest still reaches the side
    if (at_left != at_right && x < middle && x + w > middle) {
        uint32_t ret = kernel::R32(ctx.esp);
        float end = x + w;
        float u_end = u + uw;
        float u_middle = u + uw * (middle - x) / w;
        w = middle - x;
        uw = u_middle - u;
        Place(x, w, kCenter, left, right);
        __imp__sub_000E6790(ctx, base);
        ctx.esp -= 4;  // its ret took the return address
        kernel::W32(ctx.esp, ret);
        x = middle;
        w = end - middle;
        u = u_middle;
        uw = u_end - u_middle;
        Place(x, w, kCenter, left, right);
        return __imp__sub_000E6790(ctx, base);
    }
    Place(x, w, g_anchor == kAuto ? kCenter : g_anchor, left, right);
    __imp__sub_000E6790(ctx, base);
}
