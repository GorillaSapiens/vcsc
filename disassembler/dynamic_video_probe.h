#ifndef VCSC_DYNAMIC_VIDEO_PROBE_H
#define VCSC_DYNAMIC_VIDEO_PROBE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
   unsigned frames;
   unsigned stable_lines;
   unsigned min_lines;
   unsigned max_lines;
   int stable;
   int halted;
   int instruction_limit;
} vcsc_video_probe_result_t;

/* Shared mapper IDs for the C/C++ dynamic-probe boundary.  Keep the private
 * disassembler enum pinned to these values so adding a mapper cannot silently
 * reinterpret an existing mapper inside the probe. */
enum {
   VCSC_VIDEO_MAP_RAW = 0,
   VCSC_VIDEO_MAP_1K,
   VCSC_VIDEO_MAP_2K,
   VCSC_VIDEO_MAP_4K,
   VCSC_VIDEO_MAP_F8,
   VCSC_VIDEO_MAP_F6,
   VCSC_VIDEO_MAP_F4,
   VCSC_VIDEO_MAP_FA,
   VCSC_VIDEO_MAP_DPC,
   VCSC_VIDEO_MAP_WD,
   VCSC_VIDEO_MAP_WDSW,
   VCSC_VIDEO_MAP_FC,
   VCSC_VIDEO_MAP_E0,
   VCSC_VIDEO_MAP_E7,
   VCSC_VIDEO_MAP_3F,
   VCSC_VIDEO_MAP_3E,
   VCSC_VIDEO_MAP_CV,
   VCSC_VIDEO_MAP_JANE,
   VCSC_VIDEO_MAP_0840,
   VCSC_VIDEO_MAP_UA,
   VCSC_VIDEO_MAP_UASW,
   VCSC_VIDEO_MAP_0FA0,
   VCSC_VIDEO_MAP_FE,
   VCSC_VIDEO_MAP_AR,
   VCSC_VIDEO_MAP_FA2,
   VCSC_VIDEO_MAP_F0,
   VCSC_VIDEO_MAP_GL,
   VCSC_VIDEO_MAP_CM,
   VCSC_VIDEO_MAP_BF,
   VCSC_VIDEO_MAP_DF,
   VCSC_VIDEO_MAP_EF,
   VCSC_VIDEO_MAP_EFF,
   VCSC_VIDEO_MAP_X07,
   VCSC_VIDEO_MAP_SB,
   VCSC_VIDEO_MAP_3EPLUS,
   VCSC_VIDEO_MAP_3EX,
   VCSC_VIDEO_MAP_OMNI,
   VCSC_VIDEO_MAP_WF8
};

/* OMNI recovers the upper address bits when A12 selects the cartridge.
 * A12-clear accesses still use the console's normal mirror decoding. */
static inline int vcsc_omni_ram_address(uint16_t address)
{
   return (address & 0xf000u) == 0x1000u;
}

static inline size_t vcsc_omni_file_offset(uint16_t address)
{
   return (size_t)(((address & 0xe000u) >> 1) | (address & 0x0fffu));
}

/* Shared decoder for the large, directly selected 4K ROM mappers. The
 * caller supplies the active physical bank for X07's conditional decoder. */
static inline int vcsc_large_4k_selector(int mapper, uint16_t bus,
                                         size_t active, size_t count, size_t *next)
{
   uint16_t base, end;
   bus &= 0x1fffu;
   switch (mapper) {
   case VCSC_VIDEO_MAP_BF: base = 0x1f80u; end = 0x1fc0u; break;
   case VCSC_VIDEO_MAP_DF: base = 0x1fc0u; end = 0x1fe0u; break;
   case VCSC_VIDEO_MAP_EF:
   case VCSC_VIDEO_MAP_EFF: base = 0x1fe0u; end = 0x1ff0u; break;
   case VCSC_VIDEO_MAP_SB:
      if ((bus & 0x1800u) != 0x0800u) return 0;
      *next = bus & (count - 1u);
      return 1;
   case VCSC_VIDEO_MAP_X07:
      if ((bus & 0x180fu) == 0x080du) {
         *next = (bus >> 4) & 15u;
         return 1;
      }
      if (active >= 14u && (bus & 0x1880u) == 0u) {
         *next = 14u + ((bus >> 6) & 1u);
         return 1;
      }
      return 0;
   default: return 0;
   }
   if (bus < base || bus >= end) return 0;
   *next = bus - base;
   return 1;
}

/* SB forwards selector accesses to the console with the address masked. */
static inline uint16_t vcsc_mapper_device_bus(int mapper, uint16_t bus, size_t count)
{
   return mapper == VCSC_VIDEO_MAP_SB && (bus & 0x1800u) == 0x0800u
          ? (uint16_t)(bus & (0x17ffu + count)) : bus;
}

int vcsc_dynamic_video_probe(const uint8_t *rom, size_t rom_size,
                             int mapper, size_t bank_count,
                             size_t reset_bank, int superchip,
                             vcsc_video_probe_result_t *result);

#ifdef __cplusplus
}
#endif

#endif
