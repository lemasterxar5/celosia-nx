// v192: Extras > hard mode (the user's request): half health, the grip spent 1.16 times faster (v192b; v192: 1.22), 30 % less damage
// to the colossi, and the health refilling at 0.6 times its speed. Nothing of it is written to the game's own
// stats (saves and states keep the true values): the maximum health is halved where it is read, the rest is
// applied to the live values.
//   - _gameFWorkChk (0x0134F120, the player's stat table getter: *(*0x01465B70 + index * 4)): index 0xB (maximum
//     health) is returned halved, except to setPlayerMaxHp / addPlayerMaxHp (0x01358410 - 0x013584E8), which
//     write the table back (a lizard's tail: the true maximum grows as without the mode).
//   - The boss damage step (0x01377480, SCRExecBossPreProcess's callee): a1 the colossus (0x40 maximum life,
//     0x44 life = maximum - the sum of its weak points' damage), a3 the hit weak point's record (+0 its damage
//     so far, +4 the last hit). After it, 30 % of the hit is given back (record and life alike), except the
//     blow that ends the colossus (its death already set off).
//   - Grip and health (0x011E3EE0 / 0x011E3EE4): per frame (sotc_cheats::frame), the grip lost since the last
//     frame is taken 0.16 times more, the health gained (its slow refill) is cut to 0.6 and the health is held
//     under the halved maximum.
// Proof: "[hard]" lines in the log every 600 frames with the mode on (hits scaled / left, grip and health
// changes made).
#include "sotc_decomp.h"
#include "sotc_cheats.h"

#include "../../PS2Recomp/ps2xRuntime/platform/switch/hybrid/live_settings.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace sotc_hard
{
    namespace
    {
        constexpr uint32_t kStatTable = 0x01465B70u, kGrip = 0x011E3EE0u, kHp = 0x011E3EE4u;
        constexpr uint32_t kMaxHpWritersFrom = 0x01358410u, kMaxHpWritersTo = 0x013584E8u;
        constexpr uint32_t kBossDamage = 0x01377480u;
        constexpr float kHealth = 0.5f, kGripDrain = 1.16f, kDamage = 0.7f, kRefill = 0.6f;

        uint32_t g_scaled = 0, g_left = 0, g_gripFrames = 0, g_refillFrames = 0, g_capped = 0, g_frames = 0;
        float g_lastGrip = -1.0f, g_lastHp = -1.0f;

        bool on() { return celosia::live::settings().hardMode.load(std::memory_order_relaxed); }
        constexpr uint32_t kRam = 32u << 20;
        bool ok(uint32_t a) { return a < kRam - 4u; }
        float rf(const uint8_t *rdram, uint32_t a)
        {
            float v;
            std::memcpy(&v, rdram + a, 4);
            return v;
        }
        void wf(uint8_t *rdram, uint32_t a, float v) { std::memcpy(rdram + a, &v, 4); }
        uint32_t ru(const uint8_t *rdram, uint32_t a)
        {
            uint32_t v;
            std::memcpy(&v, rdram + a, 4);
            return v;
        }

        // _gameFWorkChk, as the game's (lui v0 0x146; sll a0 2; lw v1; addu a0; lwc1 f0), the maximum health halved.
        void statGetter(uint8_t *rdram, R5900Context *ctx, PS2Runtime *)
        {
            const uint32_t index = GPR_U32(ctx, 4), table = ru(rdram, kStatTable), at = (index << 2) + table;
            SET_GPR_U32(ctx, 2, 0x01460000u);
            SET_GPR_U32(ctx, 3, table);
            SET_GPR_U32(ctx, 4, at);
            float v = 0.0f;
            std::memcpy(&v, rdram + (at & PS2_RAM_MASK), 4);
            const uint32_t ra = GPR_U32(ctx, 31);
            if (index == 0xBu && on() && (ra < kMaxHpWritersFrom || ra >= kMaxHpWritersTo))
                v *= kHealth;
            ctx->f[0] = v;
            sotc_decomp::returnTo(ctx);
        }

        void bossDamage(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            const bool hard = on();
            // v209: Cheats > colossi with half health (never with the hard mode: the menu turns the cheats off)
            const bool half = !hard && celosia::live::settings().bossHalf.load(std::memory_order_relaxed);
            const uint32_t boss = GPR_U32(ctx, 5), record = GPR_U32(ctx, 7), ra = GPR_U32(ctx, 31);
            const bool valid = (hard || half) && ok(boss + 0x44u) && ok(record + 4u) && boss >= 0x00100000u && record >= 0x00100000u;
            const float lifeBefore = valid ? rf(rdram, boss + 0x44u) : 0.0f, doneBefore = valid ? rf(rdram, record) : 0.0f;
            sotc_decomp::recompiled(kBossDamage)(rdram, ctx, runtime);
            if (!valid || ctx->pc != ra) // (not returned to its caller: a coroutine switch, nothing touched)
                return;
            const float life = rf(rdram, boss + 0x44u), done = rf(rdram, record), hit = done - doneBefore,
                        lost = lifeBefore - life, most = rf(rdram, boss + 0x40u);
            // Only a plain hit: the record grew by what the life lost, the colossus still alive.
            if (half && hit > 0.0f && life > 0.0f && most > 0.0f && std::fabs(lost - hit) <= most * 1e-3f + 1e-4f)
            {
                // The hit taken once more (record and life alike), the life kept just above 0: the blow that ends the
                // colossus stays the game's own (its death set off in the step).
                const float extra = std::min(hit, life - most * 1e-3f);
                if (extra > 0.0f)
                {
                    wf(rdram, record, done + extra);
                    wf(rdram, record + 4u, rf(rdram, record + 4u) + extra);
                    wf(rdram, boss + 0x44u, life - extra);
                    static uint32_t doubled = 0;
                    if (++doubled <= 20u)
                        std::fprintf(stderr, "[extras209] colossus hit %.2f doubled (life %.2f -> %.2f of %.2f)\n", hit, life, life - extra, most);
                }
            }
            else if (hit > 0.0f && life > 0.0f && most > 0.0f && std::fabs(lost - hit) <= most * 1e-3f + 1e-4f)
            {
                const float back = hit * (1.0f - kDamage);
                wf(rdram, record, done - back);
                wf(rdram, record + 4u, rf(rdram, record + 4u) * kDamage);
                wf(rdram, boss + 0x44u, life + back);
                ++g_scaled;
            }
            else if (hit > 0.0f)
                ++g_left;
        }

        // Groundwork for Extras > colossi in the open world (not offered yet): which colossus the game makes active,
        // and from where, logged (the first 64 calls) to learn how a colossus is brought in.
        void activeBoss(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            static uint32_t calls = 0;
            const uint32_t a0 = GPR_U32(ctx, 4), a1 = GPR_U32(ctx, 5), ra = GPR_U32(ctx, 31);
            sotc_decomp::recompiled(0x013494D8u)(rdram, ctx, runtime);
            if (++calls <= 64u)
                std::fprintf(stderr, "[colossus] bossStatSetActiveBoss #%u a0=%08X a1=%08X from %08X -> v0=%08X\n", calls, a0, a1, ra,
                             GPR_U32(ctx, 2));
        }
    }

    void frame(uint8_t *rdram)
    {
        if (!rdram)
            return;
        sotc_colossus_diag::frame(rdram); // v192b
        sotc_lang::frame(rdram);          // v193
        sotc_extras::frame(rdram);        // v209
        if (!on())
        {
            g_lastGrip = g_lastHp = -1.0f;
            return;
        }
        const uint32_t table = ru(rdram, kStatTable);
        if (table < 0x00100000u || !ok(table + 0xCu * 4u))
            return;
        const float maxHp = rf(rdram, table + 0xBu * 4u) * kHealth, maxGrip = rf(rdram, table + 0xCu * 4u);
        float hp = rf(rdram, kHp), grip = rf(rdram, kGrip);
        if (!(maxHp > 0.0f && maxHp < 1e6f && maxGrip > 0.0f && maxGrip < 1e6f))
            return;
        // The grip lost this frame (a small step: not a reload or a reset), 0.16 times more.
        if (g_lastGrip >= 0.0f && grip < g_lastGrip && g_lastGrip - grip < maxGrip * 0.3f)
        {
            grip = std::max(0.0f, grip - (g_lastGrip - grip) * (kGripDrain - 1.0f));
            wf(rdram, kGrip, grip);
            ++g_gripFrames;
        }
        // The health's slow refill (alive, a small step) at 0.6.
        if (g_lastHp > 0.0f && hp > g_lastHp && hp - g_lastHp < maxHp * 0.05f)
        {
            hp = g_lastHp + (hp - g_lastHp) * kRefill;
            wf(rdram, kHp, hp);
            ++g_refillFrames;
        }
        if (hp > maxHp)
        {
            hp = maxHp;
            wf(rdram, kHp, hp);
            ++g_capped;
        }
        g_lastGrip = grip;
        g_lastHp = hp;
        if (++g_frames % 600u == 1u)
            std::fprintf(stderr, "[hard] %u frames: hits scaled %u left %u, grip frames %u, refill frames %u, capped %u, hp %.1f/%.1f grip %.1f/%.1f\n",
                         g_frames, g_scaled, g_left, g_gripFrames, g_refillFrames, g_capped, hp, maxHp, grip, maxGrip);
    }
}

SOTC_DECOMP_FUNCTION(0x0134F120u, _gameFWorkChk, sotc_hard::statGetter);
SOTC_DECOMP_FUNCTION(0x01377480u, bossDamageStep, sotc_hard::bossDamage);
SOTC_DECOMP_FUNCTION(0x013494D8u, bossStatSetActiveBoss, sotc_hard::activeBoss);
