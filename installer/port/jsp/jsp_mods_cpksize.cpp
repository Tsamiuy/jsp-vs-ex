// jsp_mods_cpksize.cpp -- ENHANCEMENT (grown archives): updates the US 1.00 image's CPK archive size table.
// Based on a patch from a community patch series shared with the project.
// Contributed under the project's MIT licence with the author's agreement.
//
// The US 1.00 image (BLUS31519) keeps one row per CPK archive at 0x0094FCB0, 7 rows of 0x18 bytes:
//   +0x00 u32 pointer to the archive's name ("partition_op_<x>_ps3.cpk"), +0x04 u32 0, +0x08 u64 byte size, +0x10 u32 file count, +0x14 u32 1
// in the order patch, game, character, map, battle, sound, progress. The game compares an archive's size with its row, so an archive the
// mods layer serves larger (jsp_mods_core.h, appended replacements) left the boot black. Here the row of that archive is set to the virtual
// size before the guest starts (jsp_mods_init). Nothing is written unless every row has a name pointer into the image, the named row exists
// and still holds the stock size the plan was made from; otherwise 0 is returned and the caller serves that archive stock. The file count is
// never changed (replacements add no rows).
// ASSUMPTION: this table is the one the game checks an archive's size against. Its rows and sizes match the disc archives, but only one
// reader was found (0x002FE558 stores the table's address into a config struct); the compare itself is not traced. The black boot of an
// archive that grew (GMOD R6) ending with the table set is a contributor's report, not yet a maintainer run.
// A failed write (return 0) refuses the whole set in jsp_mods_init, also a cosmetic-only one: the archive is read stock, so the set no longer
// runs as listed.
#include <cctype>
#include <cstdint>
#include <cstdio>

#include "ps3emu/ps3types.h"
#include "ppu_recomp.h"
#include "jsp_region.h"

#if JSP_US_CODE
namespace {
constexpr uint32_t kTable = 0x0094FCB0u, kRows = 7, kStride = 0x18;

bool same_name(uint32_t guest, const char* host)
{
    for (size_t i = 0;; ++i) {
        const char a = (char)vm_read8(guest + (uint32_t)i), b = host[i];
        if (std::tolower((unsigned char)a) != std::tolower((unsigned char)b)) return false;
        if (!a) return true;
        if (i > 64) return false;
    }
}
uint64_t read_u64(uint32_t a) { return ((uint64_t)vm_read32(a) << 32) | vm_read32(a + 4); }
}  // namespace

extern "C" int jsp_mods_set_cpk_size(const char* archive, uint64_t expect, uint64_t now)
{
    if (!archive || !*archive || now < expect) return 0;
    for (uint32_t i = 0; i < kRows; ++i) {   // the table's shape first: every row names an archive inside the image
        const uint32_t row = kTable + i * kStride;
        const uint32_t name = vm_read32(row);
        if (name < 0x10000u || name >= 0x01000000u || vm_read32(row + 0x04) != 0u || vm_read32(row + 0x14) != 1u) {
            std::fprintf(stderr, "[mods] grow: the archive size table at 0x%08X is not the expected one (row %u)\n", kTable, i);
            return 0;
        }
    }
    for (uint32_t i = 0; i < kRows; ++i) {
        const uint32_t row = kTable + i * kStride;
        if (!same_name(vm_read32(row), archive)) continue;
        const uint64_t cur = read_u64(row + 0x08);
        if (cur != expect) {
            std::fprintf(stderr, "[mods] grow %s: the size table holds %llu B, not the planned copy's %llu B\n", archive,
                         (unsigned long long)cur, (unsigned long long)expect);
            return 0;
        }
        vm_write32(row + 0x08, (uint32_t)(now >> 32));
        vm_write32(row + 0x0C, (uint32_t)now);
        return read_u64(row + 0x08) == now ? 1 : 0;
    }
    std::fprintf(stderr, "[mods] grow %s: no row of that name in the archive size table\n", archive);
    return 0;
}
#else
extern "C" int jsp_mods_set_cpk_size(const char*, uint64_t, uint64_t) { return 0; }
#endif
