// v209 (the user's picks 2026-12-12 from the proposal list): Graphics > field of view and aspect ratio; Extras > one hit.
//   - Field of view: update_clip_screen (0x01164710, a0 the clip screen) builds the projection from +0xC, the
//     horizontal view angle in degrees (manager_sub_01164858: half of it x pi / 180, tan, the screen's half width
//     over it, over the aspect factor 0x0118FE64). The angle is widened (or narrowed) for that call only, through its
//     tangent (factor 0.8 .. 1.4), and put back: the game's cameras keep their own angle, its culling uses the
//     projection built here.
//   - Aspect: the game's own widescreen option (_optionWork 2: 0x011DF750; 6 progressive: 0x011DF760) and the
//     factor set_screen_wide_and_progressive (0x01164468) gives it (wide: progressive ? 1 : 4/3; 4:3: progressive ?
//     0.75 : 1) at 0x0118FE64, kept as the menu says once a frame (the game's options screen or a loaded save may
//     change it). The 4:3 picture's black bars are the renderer's (deko3d postQuad, live aspect43).
//   - One hit: addPlayerHp (0x013582D8, f12 the change; damage negative, then scaled and clamped to 0 .. maximum)
//     with any damage made larger than any health: the health reaches 0 through the game's own path.
// v210/v211: Cheats > slow motion (v211: every ChangeGameTimeScaleRatio request scaled while on): with it on, L3 (the PS2 pad's bit 1, active low: ps2_stats::padButtons) turns the game's
// own time scale (ChangeGameTimeScaleRatio 0x01345D20, f12; its value at 0x014657EC) to 0.4 of what it was and back;
// called on the game thread from the clip screen's hook (a guest call as a jal would, the whole context put back).
// v211: Cheats > Agro x2: Agro's motion play speed (GAMEUTIL_get_horse_obj 0x01343718 -> the object; its character
// class at +0x90 for object types 9 / 0x16 (GetCharacterClass 0x010C0A70); the class's +0x524 the play speed ratio,
// SCRSetCharaMotionPlaySpeedRatioDirect's) kept at twice the game's own value: his gallop comes from the motion, so
// he runs twice as far in the same time. The game's own changes are taken as the new base.
// v212: Extras > Agro always near: when Wander whistles (SCRPlayerCallHorse 0x013B60F0) and is not riding
// (GAMEUTIL_get_riding_horse_object 0x013437B8 of the player 0), Agro (GAMEUTIL_get_horse_obj) is put three of
// Wander's radii from him, on the side he was, facing him, by gameflowSetPos (0x013522A0: a0 the object, f12 / f13 /
// f14 the position with x and z negated, f16 the yaw negated; the game's own scene set-up call). Positions: the layout
// class (GetLayoutClass 0x010F1A20) +0x134 -> the centre; the radius as first person read it. At most once in 3 s.
// Proof: "[extras209]" lines (the option seen at start and each change, the angle once, hits made lethal).
#include "sotc_decomp.h"

#include "ps2_runtime_macros.h"
#include "runtime/ps2_memory.h"

#include "../../PS2Recomp/ps2xRuntime/platform/switch/hybrid/live_settings.hpp"
#include "runtime/ps2_stats.h"

#if defined(__SWITCH__)
#include <switch.h>
#endif
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace sotc_extras
{
    namespace
    {
        constexpr uint32_t kUpdateClipScreen = 0x01164710u, kAddPlayerHp = 0x013582D8u;
        constexpr uint32_t kOptionWide = 0x011DF750u, kOptionProgressive = 0x011DF760u, kAspectFactor = 0x0118FE64u;
        constexpr uint32_t kRam = 32u << 20;
        constexpr float kFovFactor[7] = {0.8f, 0.9f, 1.0f, 1.1f, 1.2f, 1.3f, 1.4f};

        celosia::live::Settings &live() { return celosia::live::settings(); }
        uint32_t ru(const uint8_t *rdram, uint32_t a)
        {
            uint32_t v;
            std::memcpy(&v, rdram + a, 4);
            return v;
        }
        float rf(const uint8_t *rdram, uint32_t a)
        {
            float v;
            std::memcpy(&v, rdram + a, 4);
            return v;
        }

        constexpr uint32_t kTimeScaleRatio = 0x014657ECu, kChangeTimeScaleRatio = 0x01345D20u;
        constexpr float kSlow = 0.4f;
        // v211 (user: v210's slow motion does nothing; log: set to 0.4, back at 1 by the next toggle): the game sets
        // its time scale itself (gamecore_sub_01425E70's tail calls ChangeGameTimeScaleRatio, each frame): every
        // request goes through changeRatio below, scaled by kSlow while slow motion is on.
        bool g_slow = false, g_l3Was = false, g_gameRatioSeen = false;
        float g_gameRatio = 1.0f;
        uint32_t g_slowRequests = 0;
        void changeRatio(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            g_gameRatio = ctx->f[12];
            g_gameRatioSeen = true;
            if (g_slow)
            {
                ctx->f[12] *= kSlow;
                ++g_slowRequests;
            }
            sotc_decomp::recompiled(kChangeTimeScaleRatio)(rdram, ctx, runtime);
        }
        void setTimeScale(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, float ratio)
        {
            R5900Context saved;
            std::memcpy(&saved, ctx, sizeof(saved));
            ctx->f[12] = ratio;
            sotc_decomp::callGuest(rdram, ctx, runtime, kChangeTimeScaleRatio, GPR_U32(ctx, 31), GPR_U32(ctx, 29) - 0x80u);
            std::memcpy(ctx, &saved, sizeof(saved));
        }
        void slowMotion(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const bool on = live().slowMotion.load(std::memory_order_relaxed) && !live().menuOpen.load(std::memory_order_relaxed);
            const bool l3 = (ps2_stats::padButtons.load(std::memory_order_relaxed) & 0x0002u) == 0u;
            const bool pressed = l3 && !g_l3Was;
            g_l3Was = l3;
            const bool want = on && (pressed ? !g_slow : g_slow);
            if (want == g_slow)
                return;
            if (!g_gameRatioSeen)
                g_gameRatio = rf(rdram, kTimeScaleRatio); // (no request seen yet: the value as it is, not slowed)
            g_slow = want;
            setTimeScale(rdram, ctx, runtime, g_gameRatio); // (through changeRatio: scaled while slow)
            std::fprintf(stderr, "[extras211] slow motion %s: game ratio %g, now %g (%u slowed requests so far)\n", want ? "on" : "off", g_gameRatio,
                         rf(rdram, kTimeScaleRatio), g_slowRequests);
        }

        constexpr uint32_t kGetHorseObj = 0x01343718u;
        uint32_t guestCall0(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t target)
        {
            R5900Context saved;
            std::memcpy(&saved, ctx, sizeof(saved));
            sotc_decomp::callGuest(rdram, ctx, runtime, target, GPR_U32(ctx, 31), GPR_U32(ctx, 29) - 0x80u);
            const uint32_t v0 = GPR_U32(ctx, 2);
            std::memcpy(ctx, &saved, sizeof(saved));
            return v0;
        }
        bool g_agroActive = false;
        uint32_t g_agroAt = 0;
        float g_agroBase = 1.0f, g_agroWritten = 0.0f;
        void agroSpeed(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const bool on = live().agroFast.load(std::memory_order_relaxed);
            if (!on && !g_agroActive)
                return;
            const uint32_t horse = guestCall0(rdram, ctx, runtime, kGetHorseObj) & PS2_RAM_MASK;
            const bool valid = horse >= 0x00100000u && horse + 0x600u < kRam && (rdram[horse + 8u] == 9u || rdram[horse + 8u] == 0x16u);
            const uint32_t at = valid ? horse + 0x90u + 0x524u : 0u;
            if (g_agroActive && (!valid || at != g_agroAt || !on))
            {
                if (g_agroAt && rf(rdram, g_agroAt) == g_agroWritten)
                    std::memcpy(rdram + g_agroAt, &g_agroBase, 4);
                g_agroActive = false;
                std::fprintf(stderr, "[extras211] Agro x2 off (speed back to %g)\n", g_agroBase);
            }
            if (!on || !valid)
                return;
            const float now = rf(rdram, at);
            if (!(now > 0.0f && now < 8.0f))
                return;
            if (!g_agroActive || now != g_agroWritten)
                g_agroBase = now;
            g_agroWritten = g_agroBase * 2.0f;
            std::memcpy(rdram + at, &g_agroWritten, 4);
            if (!g_agroActive)
                std::fprintf(stderr, "[extras211] Agro x2 on: horse %08x speed %g -> %g\n", horse, g_agroBase, g_agroWritten);
            g_agroActive = true;
            g_agroAt = at;
        }

        constexpr uint32_t kCallHorse = 0x013B60F0u, kRidingHorse = 0x013437B8u, kPlayerObj = 0x01343410u, kLayoutClass = 0x010F1A20u,
                           kSetPos = 0x013522A0u;
        bool okAt(uint32_t a, uint32_t bytes) { return a >= 0x00100000u && a + bytes <= kRam; }
        uint32_t guestCallA0(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t target, uint32_t a0)
        {
            R5900Context saved;
            std::memcpy(&saved, ctx, sizeof(saved));
            SET_GPR_U32(ctx, 4, a0);
            sotc_decomp::callGuest(rdram, ctx, runtime, target, GPR_U32(ctx, 31), GPR_U32(ctx, 29) - 0x80u);
            const uint32_t v0 = GPR_U32(ctx, 2);
            std::memcpy(ctx, &saved, sizeof(saved));
            return v0;
        }
        bool centreOf(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t obj, float out[3], float *radius)
        {
            const uint32_t cls = guestCallA0(rdram, ctx, runtime, kLayoutClass, obj) & PS2_RAM_MASK;
            if (!okAt(cls, 0x200u))
                return false;
            const uint32_t centre = ru(rdram, cls + 0x134u) & PS2_RAM_MASK;
            if (!okAt(centre, 16u))
                return false;
            for (int i = 0; i < 3; ++i)
                out[i] = rf(rdram, centre + 4u * i);
            if (radius)
            {
                *radius = 0.0f;
                const uint32_t rec = ru(rdram, cls + 0x184u) & PS2_RAM_MASK;
                if (okAt(rec + 0x20u, 4u))
                {
                    const uint32_t db = ru(rdram, rec + 0x20u) & PS2_RAM_MASK;
                    if (okAt(db + 0x2Cu, 4u))
                        *radius = rf(rdram, db + 0x2Cu) * rf(rdram, cls + 0x90u);
                }
            }
            return std::isfinite(out[0] + out[1] + out[2]);
        }
        uint64_t g_lastCall = 0;
        uint32_t g_brought = 0;
        void callHorse(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            sotc_decomp::recompiled(kCallHorse)(rdram, ctx, runtime);
            if (!live().agroNear.load(std::memory_order_relaxed))
                return;
            const uint64_t now = armGetSystemTick();
            if (g_lastCall && now - g_lastCall < armNsToTicks(3000000000ull))
                return;
            g_lastCall = now;
            const uint32_t player = guestCall0(rdram, ctx, runtime, kPlayerObj) & PS2_RAM_MASK;
            if (!okAt(player, 0x40u) || guestCallA0(rdram, ctx, runtime, kRidingHorse, player) != 0u)
                return;
            const uint32_t horse = guestCall0(rdram, ctx, runtime, kGetHorseObj) & PS2_RAM_MASK;
            if (!okAt(horse, 0x40u))
                return;
            float p[3], h[3], radius = 0.0f;
            if (!centreOf(rdram, ctx, runtime, player, p, &radius) || !centreOf(rdram, ctx, runtime, horse, h, nullptr))
                return;
            if (!(radius > 0.0f && radius < 1e4f))
                return;
            float dx = h[0] - p[0], dz = h[2] - p[2];
            const float far = std::sqrt(dx * dx + dz * dz);
            if (far < radius * 6.0f) // (already near)
                return;
            dx /= far, dz /= far;
            const float to[3] = {p[0] + dx * radius * 3.0f, p[1], p[2] + dz * radius * 3.0f};
            const float yaw = std::atan2(-dx, -dz); // (facing Wander)
            R5900Context saved;
            std::memcpy(&saved, ctx, sizeof(saved));
            SET_GPR_U32(ctx, 4, horse);
            ctx->f[12] = -to[0], ctx->f[13] = to[1], ctx->f[14] = -to[2], ctx->f[15] = 0.0f, ctx->f[16] = -yaw, ctx->f[17] = 0.0f;
            sotc_decomp::callGuest(rdram, ctx, runtime, kSetPos, GPR_U32(ctx, 31), GPR_U32(ctx, 29) - 0x80u);
            std::memcpy(ctx, &saved, sizeof(saved));
            if (++g_brought <= 20u)
                std::fprintf(stderr, "[extras212] Agro brought from %.1f %.1f %.1f to %.1f %.1f %.1f (Wander %.1f %.1f %.1f, radius %.2f)\n", h[0], h[1], h[2], to[0],
                             to[1], to[2], p[0], p[1], p[2], radius);
        }

        void updateClipScreen(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const auto original = sotc_decomp::recompiled(kUpdateClipScreen);
            if (!original)
                return;
            slowMotion(rdram, ctx, runtime); // v210
            agroSpeed(rdram, ctx, runtime);  // v211
            const int index = std::clamp(live().fov.load(std::memory_order_relaxed), 0, 6);
            const uint32_t screen = GPR_U32(ctx, 4) & PS2_RAM_MASK;
            if (index == 2 || screen < 0x00100000u || screen + 0x10u > kRam)
            {
                original(rdram, ctx, runtime);
                return;
            }
            float angle;
            std::memcpy(&angle, rdram + screen + 0xCu, 4);
            if (!(angle > 1.0f && angle < 170.0f))
            {
                original(rdram, ctx, runtime);
                return;
            }
            constexpr float kRad = 3.14159265f / 180.0f;
            float wide = 2.0f * std::atan(std::tan(angle * 0.5f * kRad) * kFovFactor[index]) / kRad;
            wide = std::clamp(wide, 10.0f, 150.0f);
            static int told = 0;
            if (told < 4)
            {
                ++told;
                std::fprintf(stderr, "[extras209] field of view %.2f -> %.2f degrees (screen %08x)\n", angle, wide, screen);
            }
            std::memcpy(rdram + screen + 0xCu, &wide, 4);
            original(rdram, ctx, runtime);
            float now;
            std::memcpy(&now, rdram + screen + 0xCu, 4);
            if (now == wide) // (a write of the game's own while it ran kept)
                std::memcpy(rdram + screen + 0xCu, &angle, 4);
        }

        uint32_t g_lethal = 0;
        void addPlayerHp(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (live().oneHit.load(std::memory_order_relaxed) && ctx->f[12] < 0.0f)
            {
                ctx->f[12] = -1.0e7f;
                if (++g_lethal <= 20u)
                    std::fprintf(stderr, "[extras209] one hit: damage made lethal (#%u, from %08x)\n", g_lethal, GPR_U32(ctx, 31));
            }
            sotc_decomp::recompiled(kAddPlayerHp)(rdram, ctx, runtime);
        }
    }

    // Once a frame on the game thread (sotc_hard::frame).
    void frame(uint8_t *rdram)
    {
        static bool told = false;
        const uint32_t wide = ru(rdram, kOptionWide), progressive = ru(rdram, kOptionProgressive);
        if (!told)
        {
            told = true;
            std::fprintf(stderr, "[extras209] game widescreen option %u, progressive %u, aspect factor %g\n", wide, progressive, rf(rdram, kAspectFactor));
        }
        const bool want = !live().aspect43.load(std::memory_order_relaxed);
        if ((wide != 0u) == want)
            return;
        const uint32_t value = want ? 1u : 0u;
        std::memcpy(rdram + kOptionWide, &value, 4);
        const float factor = want ? (progressive ? 1.0f : 4.0f / 3.0f) : (progressive ? 0.75f : 1.0f);
        std::memcpy(rdram + kAspectFactor, &factor, 4);
        std::fprintf(stderr, "[extras209] aspect %s: option %u -> %u, factor %g\n", want ? "16:9" : "4:3", wide, value, factor);
    }
}

SOTC_DECOMP_UNCHECKED(0x01164710u, update_clip_screen, sotc_extras::updateClipScreen);
SOTC_DECOMP_UNCHECKED(0x013582D8u, addPlayerHp, sotc_extras::addPlayerHp);
SOTC_DECOMP_UNCHECKED(0x01345D20u, ChangeGameTimeScaleRatio, sotc_extras::changeRatio);
SOTC_DECOMP_UNCHECKED(0x013B60F0u, SCRPlayerCallHorse, sotc_extras::callHorse);
