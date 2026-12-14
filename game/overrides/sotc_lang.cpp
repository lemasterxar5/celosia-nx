// v193: the PAL disc's languages in the NTSC-U port (the user's request 2026-12-11), chosen in the port's menu.
// The engine already selects language segments (sheetFsLoadSegmentIndex: entry (k & 0x7FFF) + language - 1 of the
// file system's variant table, language 0x0118FE10 = 1 here). The root index's file systems are read at boot into
// a descriptor table (*0x0121EC20, *0x0121EC18 of them, 0x1C bytes each: +0 name, +0x10 variant count, +0x18 the
// variant entries, 8 bytes each: sector relative to NICO.DAT, bytes), as manager_sub_0115B140 reads them. LANG.PAK
// (tools/switch/make-lang-pack.py, mapped after NICO.DAT by the CD layer) holds the PAL versions and, per language,
// the entries to write there; English is the NTSC-U entries themselves. The entries are rewritten in RAM when the
// language changes (and again if the game reads its index anew): the next load of each language segment (an
// area, a menu, a scene) comes in the chosen language. Nothing else of the game is touched; the language code
// stays 1 (each language's segment takes the single NTSC-U slot).
// Proof: "[lang]" lines in the log (the pack, the check of the RAM table against the NTSC-U entries, each switch).
#include "sotc_cheats.h"
#include "sotc_decomp.h"

#include "../../PS2Recomp/ps2xRuntime/platform/switch/hybrid/live_settings.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace sotc_lang
{
    namespace
    {
        constexpr const char *kPack = "sdmc:/switch/celosia_nx/assets/LANG.PAK";
        constexpr uint32_t kRam = 32u << 20, kFsCount = 0x0121EC18u, kFsTable = 0x0121EC20u, kFsStride = 0x1Cu;
        constexpr int kLanguages = 5;
        // The menu's order (English, French, German, Spanish, Italian) -> the pack's (the PAL disc's: en fr es de it).
        constexpr int kMenuToPack[kLanguages] = {0, 1, 3, 2, 4};
        const char *const kNames[kLanguages] = {"English", "French", "Spanish", "German", "Italian"}; // pack order

        bool g_loaded = false, g_failed = false, g_verified = false;
        uint32_t g_nv = 0, g_table = 0, g_entries = 0;
        int g_applied = 0; // pack language in RAM now (0: the NTSC-U entries)
        std::vector<uint32_t> g_rows; // [language][variant] (sector, bytes) of fs 0
        // v193d: entries kept in NTSC-U English whatever the language: segments whose PAL version does not fit the
        // NTSC-U code. 115 (segment 1888, the boot's language choice: the PAL one has 5 languages and NTSC / PAL)
        // hung v193c at boot; 1 and 44 share least with the NTSC-U ones. assets/LANG.SKIP (entry numbers, any
        // separators), when present, replaces this list: changed by FTP between tests, no build.
        std::vector<bool> g_skip;
        int g_decodeLog = 0; // v193f diagnosis: DecodeSection calls still to log
        void loadSkip(uint32_t nv)
        {
            g_skip.assign(nv, false);
            std::vector<uint32_t> list = {1u, 44u, 115u};
            if (FILE *f = std::fopen("sdmc:/switch/celosia_nx/assets/LANG.SKIP", "r"))
            {
                list.clear();
                char line[512];
                while (std::fgets(line, sizeof(line), f))
                {
                    if (line[0] == '#')
                        continue;
                    for (char *p = line; *p;)
                    {
                        if (*p >= '0' && *p <= '9')
                        {
                            list.push_back(uint32_t(std::strtoul(p, &p, 10)));
                            continue;
                        }
                        ++p;
                    }
                }
                std::fclose(f);
            }
            std::string shown;
            for (uint32_t k : list)
                if (k < nv)
                {
                    g_skip[k] = true;
                    shown += (shown.empty() ? "" : ",") + std::to_string(k);
                }
            std::fprintf(stderr, "[lang] entries kept in NTSC-U English: %s\n", shown.empty() ? "none" : shown.c_str());
        }

        uint32_t ru(const uint8_t *rdram, uint32_t a)
        {
            uint32_t v = 0;
            if (a < kRam - 4u)
                std::memcpy(&v, rdram + a, 4);
            return v;
        }

        bool load()
        {
            if (g_loaded || g_failed)
                return g_loaded;
            FILE *f = std::fopen(kPack, "rb");
            if (!f)
            {
                g_failed = true;
                std::fprintf(stderr, "[lang] no LANG.PAK (%s): English only\n", kPack);
                return false;
            }
            uint8_t head[64] = {};
            uint32_t version = 0, languages = 0, systems = 0, nv = 0, offset = 0;
            bool ok = std::fread(head, 1, sizeof(head), f) == sizeof(head) && std::memcmp(head, "CNXLANG1", 8) == 0;
            if (ok)
            {
                std::memcpy(&version, head + 8, 4);
                std::memcpy(&languages, head + 12, 4);
                std::memcpy(&systems, head + 16, 4);
                ok = version == 1u && languages == uint32_t(kLanguages) && systems >= 1u && std::fseek(f, 32, SEEK_SET) == 0 && // v193c: the fs list follows the 32-byte head (v193 read at 64)
                     
                     std::fread(&nv, 4, 1, f) == 1 && std::fread(&offset, 4, 1, f) == 1 && nv > 0u && nv < 4096u;
            }
            if (ok)
            {
                g_rows.resize(size_t(kLanguages) * nv * 2u);
                ok = std::fseek(f, long(offset), SEEK_SET) == 0 && std::fread(g_rows.data(), 4, g_rows.size(), f) == g_rows.size();
            }
            std::fclose(f);
            if (!ok)
            {
                g_failed = true;
                std::fprintf(stderr, "[lang] LANG.PAK unreadable or of another version: English only\n");
                return false;
            }
            g_nv = nv;
            g_loaded = true;
            loadSkip(nv);
            std::fprintf(stderr, "[lang] LANG.PAK: %u language segments x %d languages\n", nv, kLanguages);
            return true;
        }

        const uint32_t *row(int language, uint32_t k) { return &g_rows[(size_t(language) * g_nv + k) * 2u]; }
    }

    // Once a frame on the game thread (sotc_hard::frame).
    void frame(uint8_t *rdram)
    {
        if (!rdram)
            return;
        const int menu = celosia::live::settings().gameLanguage.load(std::memory_order_relaxed);
        const int want = menu >= 0 && menu < kLanguages ? kMenuToPack[menu] : 0;
        if (want == 0 && !g_verified && g_applied == 0)
            return; // English and nothing changed yet: the pack is not even opened
        if (!load())
            return;
        const uint32_t count = ru(rdram, kFsCount), table = ru(rdram, kFsTable);
        if (count < 1u || count > 8u || table < 0x00100000u || table >= kRam)
            return; // the index not read yet
        const uint32_t nv = ru(rdram, table + 0x10u), entries = ru(rdram, table + 0x18u);
        if (nv != g_nv || entries < 0x00100000u || entries + nv * 8u >= kRam)
        {
            static bool told = false;
            if (!told)
                std::fprintf(stderr, "[lang] the game's language table (%u at %08X) is not the pack's (%u): English only\n", nv, entries, g_nv);
            told = true;
            return;
        }
        if (entries != g_entries || table != g_table)
        {
            // A new table (boot, or the index read again): it must hold exactly the NTSC-U entries.
            uint32_t mismatches = 0;
            for (uint32_t k = 0; k < nv; ++k)
                mismatches += ru(rdram, entries + k * 8u) != row(0, k)[0] || ru(rdram, entries + k * 8u + 4u) != row(0, k)[1];
            g_table = table;
            g_entries = entries;
            g_applied = 0;
            g_verified = mismatches == 0u;
            std::fprintf(stderr, "[lang] game language table at %08X: %u entries, %u differ from the NTSC-U disc's%s\n", entries, nv, mismatches,
                         g_verified ? "" : " -> not touched");
        }
        if (!g_verified || want == g_applied)
            return;
        for (uint32_t k = 0; k < nv; ++k)
            std::memcpy(rdram + entries + k * 8u, row(g_skip[k] ? 0 : want, k), 8);
        std::fprintf(stderr, "[lang] language segments now %s (was %s): the next load of each comes in it\n", kNames[want], kNames[g_applied]);
        g_applied = want;
    }
}

namespace sotc_lang
{
    namespace
    {
        // v193c: also right before each segment load (sheetFsLoadSegmentIndex), so that a segment loaded before the
        // next frame (the title's, at boot) already comes in the chosen language.
        void loadSegment(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            frame(rdram);
            const uint32_t index = GPR_U32(ctx, 6) & 0xFFFFu, table = ru(rdram, kFsTable);
            if (g_applied != 0 && table >= 0x00100000u && table < kRam)
            {
                // The language segments loaded (the first 64): which entry, and where it points now.
                const uint32_t shorts = ru(rdram, table + 8u);
                int16_t code = 0;
                if (shorts >= 0x00100000u && shorts + index * 2u + 2u < kRam)
                    std::memcpy(&code, rdram + shorts + index * 2u, 2);
                static uint32_t logged = 0;
                if (code < 0 && ++logged <= 64u)
                {
                    const uint32_t k = uint32_t(code) & 0x7FFFu, at = ru(rdram, table + 0x18u) + k * 8u;
                    std::fprintf(stderr, "[lang] language segment %u (entry %u) loaded in %s: sector 0x%X, %u bytes\n", index, k, kNames[g_applied],
                                 ru(rdram, at), ru(rdram, at + 4u));
                }
                // v194: the v193f [lang-dec] log (g_decodeLog) no longer started: the hang it chased is fixed (pal_data_to_us).
            }
            sotc_decomp::recompiled(0x0115BC98u)(rdram, ctx, runtime);
        }

        // v193f diagnosis: DecodeSection (0x100278, a0 = an xff2 module in memory): which module, its section table, and
        // the sections' (data, bytes) the copy will use; the name is the string the segment stores right before the
        // module ("[u32 name bytes][u32 module bytes][name][xff2...]").
        void decodeSection(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
        {
            if (g_decodeLog > 0)
            {
                --g_decodeLog;
                const uint32_t m = GPR_U32(ctx, 4);
                char name[96] = "?";
                uint32_t magic = 0, secs = 0, count = 0, size = 0, nl = 0;
                if (m >= 0x00100000u && m + 0x48u < kRam)
                {
                    magic = ru(rdram, m);
                    secs = ru(rdram, m + 0x30u);
                    count = ru(rdram, m + 0x40u);
                    size = ru(rdram, m - 4u);
                    nl = ru(rdram, m - 8u);
                    // the name: back from m-1 to the previous NUL
                    uint32_t e = m - 1u, s = e;
                    while (s > m - 90u && rdram[s - 1u] >= 0x20u && rdram[s - 1u] < 0x7fu)
                        --s;
                    if (rdram[e] == 0u && e > s)
                    {
                        std::memcpy(name, rdram + s, e - s);
                        name[e - s] = 0;
                    }
                }
                std::fprintf(stderr, "[lang-dec] module %08x magic %08x name '%s' (nl %u size %x) sections %08x count %u", m, magic, name, nl, size, secs,
                             count);
                const uint32_t base = secs + 0x20u;
                for (uint32_t i = 0; i < 4u && i + 2u < count && base >= 0x00100000u && base + 0x20u * (i + 1u) < kRam; ++i)
                    std::fprintf(stderr, " [%u: type %x data %08x bytes %x]", i, ru(rdram, base + 0x20u * i + 0x10u), ru(rdram, base + 0x20u * i + 4u),
                                 ru(rdram, base + 0x20u * i + 8u));
                std::fprintf(stderr, "\n");
            }
            sotc_decomp::recompiled(0x00100278u)(rdram, ctx, runtime);
        }
    }
}

SOTC_DECOMP_FUNCTION(0x0115BC98u, sheetFsLoadSegmentIndex_lang, sotc_lang::loadSegment);
SOTC_DECOMP_FUNCTION(0x00100278u, DecodeSection_lang, sotc_lang::decodeSection);
