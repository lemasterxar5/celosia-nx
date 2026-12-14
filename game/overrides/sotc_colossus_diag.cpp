// v192b: diagnostics for Extras > colossi in the open world (the user's go-ahead 2026-12-10). Nothing changes in
// the game: each function below runs as before (its recompiled code), the call is only logged ("[colossus]"):
// the arguments, a name found at them, the result and the game's free memory (iosGetMallocRootPtnRemainSize:
// *0x001E0BF0 * 4). Wanted: which stage / segment a colossus's area loads, which object is its colossus
// (SCRCharaInitBossWork's a0, its first 0x100 bytes dumped at its start and later, to find its position) and how
// much memory is left in the open world.
#include "sotc_decomp.h"
#include "sotc_cheats.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace sotc_colossus_diag
{
    namespace
    {
        constexpr uint32_t kRam = 32u << 20;
        uint32_t ru(const uint8_t *rdram, uint32_t a)
        {
            uint32_t v = 0;
            if (a < kRam - 4u)
                std::memcpy(&v, rdram + a, 4);
            return v;
        }
        uint32_t freeBytes(const uint8_t *rdram) { return ru(rdram, 0x001E0BF0u) << 2; }

        // A printable name at p (3..47 characters, NUL-ended), else at *p; "" if neither.
        const char *nameAt(const uint8_t *rdram, uint32_t p, char (&out)[48])
        {
            out[0] = 0;
            for (int pass = 0; pass < 2; ++pass)
            {
                if (p < 0x00100000u || p >= kRam - 48u)
                    return out;
                int n = 0;
                while (n < 47 && rdram[p + n] >= 0x20 && rdram[p + n] < 0x7F)
                    ++n;
                if (n >= 3 && rdram[p + n] == 0)
                {
                    std::memcpy(out, rdram + p, n);
                    out[n] = 0;
                    return out;
                }
                p = ru(rdram, p);
            }
            return out;
        }

        struct Hook
        {
            uint32_t address;
            const char *name;
            uint32_t limit, calls;
        };
        Hook g_hooks[] = {
            {0x01366478u, "stagemanager_loadstagecore", 400, 0},
            {0x01366598u, "stagemanager_unloadstagecore", 400, 0},
            {0x01366BF0u, "stagemanager_loadstage_nowait_norefcount", 200, 0},
            {0x01365B90u, "stagemanager_loadstageByStrptrWithTargetObjectAreaCenter", 200, 0},
            {0x01359A90u, "EntrySeamlessStageObject", 300, 0},
            {0x0135B578u, "SeamlessStageLoadComplete", 300, 0},
            {0x01349A98u, "bossStatStartDemo", 64, 0},
            {0x0110CD90u, "CreateScriptLayoutObj", 600, 0},
        };

        template <int I>
        void logged(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            Hook &h = g_hooks[I];
            const uint32_t a0 = GPR_U32(ctx, 4), a1 = GPR_U32(ctx, 5), a2 = GPR_U32(ctx, 6), a3 = GPR_U32(ctx, 7),
                           ra = GPR_U32(ctx, 31);
            char n0[48], n1[48], n2[48];
            nameAt(rdram, a0, n0);
            nameAt(rdram, a1, n1);
            nameAt(rdram, a2, n2);
            sotc_decomp::recompiled(h.address)(rdram, ctx, runtime);
            if (++h.calls <= h.limit)
                std::fprintf(stderr, "[colossus] %s #%u a0=%08X'%s' a1=%08X'%s' a2=%08X'%s' a3=%08X from %08X -> v0=%08X free %u KB\n",
                             h.name, h.calls, a0, n0, a1, n1, a2, n2, a3, ra, GPR_U32(ctx, 2), freeBytes(rdram) >> 10);
        }

        uint32_t g_boss = 0, g_bossFrame = 0, g_frame = 0;
        void dump(const uint8_t *rdram, uint32_t object, const char *when)
        {
            std::fprintf(stderr, "[colossus] boss object %08X %s (frame %u):", object, when, g_frame);
            for (uint32_t o = 0; o < 0x100u; o += 4u)
                std::fprintf(stderr, "%s%08X", (o & 0x1Fu) == 0u ? "\n[colossus]   " : " ", ru(rdram, object + o));
            std::fprintf(stderr, "\n");
        }

        void bossInit(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            static uint32_t calls = 0;
            const uint32_t a0 = GPR_U32(ctx, 4), a1 = GPR_U32(ctx, 5), ra = GPR_U32(ctx, 31);
            char n0[48], n1[48];
            nameAt(rdram, a0, n0);
            nameAt(rdram, a1, n1);
            sotc_decomp::recompiled(0x01376840u)(rdram, ctx, runtime);
            if (++calls <= 32u)
            {
                std::fprintf(stderr, "[colossus] SCRCharaInitBossWork #%u a0=%08X'%s' a1=%08X'%s' from %08X -> v0=%08X free %u KB\n", calls, a0,
                             n0, a1, n1, ra, GPR_U32(ctx, 2), freeBytes(rdram) >> 10);
                dump(rdram, a0, "at init");
                g_boss = a0;
                g_bossFrame = g_frame;
            }
        }
    }

    // Once a frame (sotc_hard::frame): the colossus object again 5 and 15 s after its start (what moved: its position).
    void frame(uint8_t *rdram)
    {
        ++g_frame;
        if (g_boss && rdram && (g_frame == g_bossFrame + 300u || g_frame == g_bossFrame + 900u))
            dump(rdram, g_boss, g_frame == g_bossFrame + 300u ? "5 s later" : "15 s later");
        if (rdram && g_frame % 1800u == 1u)
            std::fprintf(stderr, "[colossus] frame %u free %u KB\n", g_frame, freeBytes(rdram) >> 10);
    }
}

SOTC_DECOMP_FUNCTION(0x01366478u, diag_loadstagecore, sotc_colossus_diag::logged<0>);
SOTC_DECOMP_FUNCTION(0x01366598u, diag_unloadstagecore, sotc_colossus_diag::logged<1>);
SOTC_DECOMP_FUNCTION(0x01366BF0u, diag_loadstage_nowait, sotc_colossus_diag::logged<2>);
SOTC_DECOMP_FUNCTION(0x01365B90u, diag_loadstage_target, sotc_colossus_diag::logged<3>);
SOTC_DECOMP_FUNCTION(0x01359A90u, diag_EntrySeamlessStageObject, sotc_colossus_diag::logged<4>);
SOTC_DECOMP_FUNCTION(0x0135B578u, diag_SeamlessStageLoadComplete, sotc_colossus_diag::logged<5>);
SOTC_DECOMP_FUNCTION(0x01349A98u, diag_bossStatStartDemo, sotc_colossus_diag::logged<6>);
SOTC_DECOMP_FUNCTION(0x0110CD90u, diag_CreateScriptLayoutObj, sotc_colossus_diag::logged<7>);
SOTC_DECOMP_FUNCTION(0x01376840u, diag_SCRCharaInitBossWork, sotc_colossus_diag::bossInit);
