#include "../common/host_stdio.h"

#include <ctype.h>
#include <errno.h>
#include <getopt.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "version.h"
#include "dynamic_video_probe.h"
#include "concrete_discovery.h"

/*
 * vcsc-disas -- conservative Atari 2600 cartridge disassembler.
 *
 * The output contract is deliberately stronger than the analysis contract:
 * generated .s26 must reproduce the input bytes exactly.  Analysis may become
 * more ambitious over time; when it is uncertain, emission falls back to
 * .byte rather than inventing semantics.
 */

typedef enum {
   AM_IMPLIED,
   AM_ACCUMULATOR,
   AM_IMMEDIATE,
   AM_ZERO_PAGE,
   AM_ZERO_PAGE_X,
   AM_ZERO_PAGE_Y,
   AM_RELATIVE,
   AM_ABSOLUTE,
   AM_ABSOLUTE_X,
   AM_ABSOLUTE_Y,
   AM_INDIRECT,
   AM_INDEXED_INDIRECT,
   AM_INDIRECT_INDEXED
} address_mode_t;

#include "opcode_table.inc"

typedef enum {
   MAP_RAW = VCSC_VIDEO_MAP_RAW,
   MAP_1K = VCSC_VIDEO_MAP_1K,
   MAP_2K = VCSC_VIDEO_MAP_2K,
   MAP_4K = VCSC_VIDEO_MAP_4K,
   MAP_F8 = VCSC_VIDEO_MAP_F8,
   MAP_F6 = VCSC_VIDEO_MAP_F6,
   MAP_F4 = VCSC_VIDEO_MAP_F4,
   MAP_FA = VCSC_VIDEO_MAP_FA,
   MAP_DPC = VCSC_VIDEO_MAP_DPC,
   MAP_WD = VCSC_VIDEO_MAP_WD,
   MAP_WDSW = VCSC_VIDEO_MAP_WDSW,
   MAP_FC = VCSC_VIDEO_MAP_FC,
   MAP_E0 = VCSC_VIDEO_MAP_E0,
   MAP_E7 = VCSC_VIDEO_MAP_E7,
   MAP_3F = VCSC_VIDEO_MAP_3F,
   MAP_3E = VCSC_VIDEO_MAP_3E,
   MAP_3EX = VCSC_VIDEO_MAP_3EX,
   MAP_3EPLUS = VCSC_VIDEO_MAP_3EPLUS,
   MAP_CV = VCSC_VIDEO_MAP_CV,
   MAP_JANE = VCSC_VIDEO_MAP_JANE,
   MAP_0840 = VCSC_VIDEO_MAP_0840,
   MAP_UA = VCSC_VIDEO_MAP_UA,
   MAP_UASW = VCSC_VIDEO_MAP_UASW,
   MAP_0FA0 = VCSC_VIDEO_MAP_0FA0,
   MAP_FE = VCSC_VIDEO_MAP_FE,
   MAP_AR = VCSC_VIDEO_MAP_AR,
   MAP_FA2 = VCSC_VIDEO_MAP_FA2,
   MAP_F0 = VCSC_VIDEO_MAP_F0,
   MAP_WF8 = VCSC_VIDEO_MAP_WF8,
   MAP_GL = VCSC_VIDEO_MAP_GL,
   MAP_CM = VCSC_VIDEO_MAP_CM,
   MAP_BF = VCSC_VIDEO_MAP_BF,
   MAP_DF = VCSC_VIDEO_MAP_DF,
   MAP_EF = VCSC_VIDEO_MAP_EF,
   MAP_EFF = VCSC_VIDEO_MAP_EFF,
   MAP_X07 = VCSC_VIDEO_MAP_X07,
   MAP_SB = VCSC_VIDEO_MAP_SB,
   MAP_OMNI = VCSC_VIDEO_MAP_OMNI
} mapper_t;

static const struct {
   mapper_t mapper;
   const char *name, *cli, *tag, *sc_tag, *legacy_tag;
   size_t banks, reset_bank;
} large_4k_mappers[] = {
   { MAP_BF,  "BF",  "bf",  "BF\0\0", "BFSC", "BFBF", 64u,  1u },
   { MAP_DF,  "DF",  "df",  "DF\0\0", "DFSC", "DFDF", 32u, 15u },
   { MAP_EF,  "EF",  "ef",  "EF\0\0", "EFSC", "EFEF", 16u,  1u },
   { MAP_EFF, "EFF", "eff", "EFF\0",  NULL,   "EFFB", 16u,  1u },
   { MAP_X07, "X07", "x07", "X07\0",  NULL,   NULL,   16u,  0u },
   { MAP_SB,  "SB",  "sb",  "SB\0",   NULL,   NULL,   32u, 31u }
};

#define LARGE_4K_COUNT (sizeof(large_4k_mappers) / sizeof(large_4k_mappers[0]))

static size_t large_4k_index(mapper_t mapper)
{
   size_t i;
   for (i = 0; i < LARGE_4K_COUNT; ++i)
      if (large_4k_mappers[i].mapper == mapper) break;
   return i;
}

static mapper_t signed_large_4k_mapper(const uint8_t *rom, size_t size)
{
   size_t i;
   for (i = 0; i < LARGE_4K_COUNT; ++i) {
      if (size != large_4k_mappers[i].banks * 4096u &&
          !(large_4k_mappers[i].mapper == MAP_SB && size == 262144u)) continue;
      if (memcmp(rom + size - 8u, large_4k_mappers[i].tag, 4u) == 0 ||
          (large_4k_mappers[i].legacy_tag &&
           memcmp(rom + size - 8u, large_4k_mappers[i].legacy_tag, 4u) == 0) ||
          (large_4k_mappers[i].sc_tag &&
           memcmp(rom + size - 8u, large_4k_mappers[i].sc_tag, 4u) == 0))
         return large_4k_mappers[i].mapper;
   }
   return MAP_RAW;
}

#define MAPPER_HYPOTHESIS_MAX 32u

#define BANK_EVIDENCE_FETCH       0x01u
#define BANK_EVIDENCE_DATA_READ   0x02u
#define BANK_EVIDENCE_RAM_SOURCE  0x04u
#define BANK_EVIDENCE_DISPLAY     0x08u
#define BANK_EVIDENCE_DUPLICATE   0x10u
#define BANK_EVIDENCE_FILL        0x20u
#define BANK_EVIDENCE_MAX_BANKS   256u


typedef enum {
   MAPPER_HYPOTHESIS_CART,
   MAPPER_HYPOTHESIS_NIN1
} mapper_hypothesis_kind_t;

typedef enum {
   MAPPER_REJECT_NONE,
   MAPPER_REJECT_INIT_FAILED,
   MAPPER_REJECT_TRACE_FAILED,
   MAPPER_REJECT_NO_RESET_CODE,
   MAPPER_REJECT_NO_FAMILY_EVIDENCE,
   MAPPER_REJECT_HALT_WITHOUT_SWITCH,
   MAPPER_REJECT_SUBSUMED_BY_3E,
   MAPPER_REJECT_E0_PRECEDENCE,
   MAPPER_REJECT_FC_PRECEDENCE,
   MAPPER_REJECT_UA_VARIANT,
   MAPPER_REJECT_UA_FAMILY_PRECEDENCE,
   MAPPER_REJECT_WEAKER_HALT_SAVE,
   MAPPER_REJECT_NO_SPECIFIC_SWITCH,
   MAPPER_REJECT_A7_HARD_CONTRADICTION,
   MAPPER_REJECT_A7_WEAKER_SEMANTIC,
   MAPPER_REJECT_A7_BANK_INCOMPLETE,
   MAPPER_REJECT_A7_WEAKER_SIGNATURE,
   MAPPER_REJECT_A7_STRONGER_CONTAINER,
   MAPPER_REJECT_A7_UNSUPPORTED_FORMAT
} mapper_reject_reason_t;

typedef enum {
   MAPPER_SELECTION_NONE,
   MAPPER_SELECTION_SINGLE_VIABLE,
   MAPPER_SELECTION_EXPLICIT_SIGNATURE,
   MAPPER_SELECTION_LEGACY_AMBIGUOUS,
   MAPPER_SELECTION_REMAINING_AFTER_LEGACY_REJECTED,
   MAPPER_SELECTION_NO_VIABLE_LEGACY,
   MAPPER_SELECTION_NO_VIABLE_RAW,
   MAPPER_SELECTION_A7_POSITIVE_EVIDENCE,
   MAPPER_SELECTION_A7_DETECTOR_PRIOR,
   MAPPER_SELECTION_A7_AMBIGUOUS_RAW,
   MAPPER_SELECTION_A7_CONFLICT_RAW,
   MAPPER_SELECTION_A7_UNSUPPORTED_RAW,
   MAPPER_SELECTION_A7_UNSUPPORTED_DPCP_RAW,
   MAPPER_SELECTION_A7_NIN1,
   MAPPER_SELECTION_A7_NIN1_STRUCTURE,
   MAPPER_SELECTION_A7_EQUIVALENT_PRESENTATION,
   MAPPER_SELECTION_A7_BASELINE_TOPOLOGY
} mapper_selection_reason_t;

typedef struct {
   mapper_hypothesis_kind_t kind;
   mapper_t mapper;
   unsigned games;
   size_t slice_size;
   size_t bank_size;
   size_t bank_count;
   int forced;
   int evaluated;
   int viable;
   size_t instructions;
   size_t halts;
   int hotspots;
   size_t cross_bank_switches;
   size_t switch_avoided_halts;
   int split_ram_rmw_accesses;
   int threee_ram_select_refs;
   int e7_specific_refs;
   size_t three_specific_switches;
   size_t generated_mapper_selectors;
   int detector_signature;
   int explicit_signature;
   int state_space_evaluated;
   int state_space_viable;
   size_t state_space_startup_states;
   size_t state_space_live_startup_states;
   size_t state_space_contexts;
   size_t state_space_branch_forks;
   size_t state_space_instructions;
   size_t state_space_halts;
   size_t state_space_dead_startup_states;
   size_t state_space_weak_startup_states;
   size_t state_space_invalid_target_paths;
   size_t state_space_invalid_hardware_paths;
   size_t state_space_halt_paths;
   size_t state_space_ram_instructions;
   size_t state_space_ram_source_bytes;
   size_t state_space_grp_sources;
   size_t state_space_mapper_accesses;
   size_t state_space_specific_selectors;
   size_t state_space_bank_changes;
   size_t state_space_cart_ram_accesses;
   int cv_write_port;
   unsigned ua_evidence;
   unsigned canonical_selector_ports;
   unsigned e0_fetch_windows;
   int fc_staged_commit;
   int wf8_value_switches;
   int e7_rom_and_ram;
   int fe_stack_call;
   vcsc_omni_trace_t omni;
   vcsc_three_bus_trace_t three_bus;
   int threef_rom_protocol;
   int threee_ram_protocol;
   int threeex_extended_ram;
   int wd_mirrors_and_ram;
   size_t state_space_switch_saves;
   unsigned eff_ports;
   unsigned threeeplus_rom_windows;
   unsigned threeeplus_fetch_windows;
   size_t bank_account_size;
   size_t bank_account_count;
   size_t bank_account_required;
   size_t bank_account_explained;
   size_t bank_account_unexplained;
   int bank_account_complete;
   uint8_t bank_evidence[BANK_EVIDENCE_MAX_BANKS];
   mapper_reject_reason_t reject_reason;
} mapper_hypothesis_t;

typedef struct {
   mapper_t legacy;
   mapper_t winner;
   mapper_hypothesis_kind_t winner_kind;
   unsigned winner_games;
   mapper_selection_reason_t selection_reason;
   int refined;
   size_t tested;
   size_t survived;
   size_t hypothesis_count;
   size_t cart_hypothesis_count;
   size_t nin1_hypothesis_count;
   size_t physical_size;
   size_t analysis_size;
   int enumerated_before_selection;
   int ignore_signature;
   mapper_hypothesis_t hypotheses[MAPPER_HYPOTHESIS_MAX];
} mapper_refinement_t;

_Static_assert((int)MAP_FA == (int)VCSC_VIDEO_MAP_FA, "dynamic-probe mapper IDs drifted");
_Static_assert((int)MAP_0FA0 == (int)VCSC_VIDEO_MAP_0FA0, "dynamic-probe mapper IDs drifted");
_Static_assert((int)MAP_FA2 == (int)VCSC_VIDEO_MAP_FA2, "dynamic-probe mapper IDs drifted");

typedef enum {
   FLOW_NEXT,
   FLOW_BRANCH,
   FLOW_JSR,
   FLOW_JMP_ABSOLUTE,
   FLOW_JMP_INDIRECT,
   FLOW_RTS,
   FLOW_STOP
} flow_kind_t;

#define ROLE_CODE_START 0x01u
#define ROLE_CODE_BYTE  0x02u
#define ROLE_OPERAND    0x04u
#define ROLE_DATA_READ  0x08u
#define ROLE_POSSIBLE   0x10u
#define ROLE_LABEL      0x20u
#define ROLE_OVERLAP    0x40u
#define ROLE_VECTOR     0x80u

#define ACCESS_READ  0x01u
#define ACCESS_WRITE 0x02u

#define GRAPHICS_SINK_GRP0 0x01u
#define GRAPHICS_SINK_GRP1 0x02u
#define GRAPHICS_SINK_SPRITE (GRAPHICS_SINK_GRP0 | GRAPHICS_SINK_GRP1)
#define GRAPHICS_SINK_PF0 0x04u
#define GRAPHICS_SINK_PF1 0x08u
#define GRAPHICS_SINK_PF2 0x10u
#define GRAPHICS_SINK_PLAYFIELD \
   (GRAPHICS_SINK_PF0 | GRAPHICS_SINK_PF1 | GRAPHICS_SINK_PF2)

#define PHYSICAL_BANK_DUPLICATE 0x01u
#define PHYSICAL_BANK_FILL      0x02u

#define ZERO_PAGE_SIZE 256u
#define ZERO_PAGE_KNOWN_BYTES (ZERO_PAGE_SIZE / 8u)
#define FC_CONFIG_UNKNOWN 0xffffu

typedef uint32_t provenance_t;
#define PROVENANCE_NONE 0u
#define DISPLAY_PROVENANCE_CAP 4u

typedef struct {
   provenance_t source[DISPLAY_PROVENANCE_CAP];
   uint8_t overflow;
} display_provenance_t;

#define ZP_DISPLAY_PROVENANCE_SLOTS 32u
#define CART_PROVENANCE_SLOTS 32u

typedef vcsc_mapper_config_t mapper_config_t;

static unsigned opcode_memory_access(uint8_t opcode);

typedef struct {
   uint8_t a_known;
   uint8_t a;
   uint8_t a_known_mask;
   uint8_t x_known;
   uint8_t x;
   uint8_t x_known_mask;
   uint8_t y_known;
   uint8_t y;
   uint8_t y_known_mask;
   uint8_t sp_known;
   uint8_t sp;
   uint8_t carry_known;
   uint8_t carry;
   uint8_t zero_known;
   uint8_t zero;
   uint8_t negative_known;
   uint8_t negative;
   uint8_t overflow_known;
   uint8_t overflow;
   uint8_t decimal_known;
   uint8_t decimal;
   provenance_t a_source;
   provenance_t x_source;
   provenance_t y_source;
   /* G1 display provenance is a finite may-source set.  Core A4 provenance
    * above remains single-source because generated-code reconstruction and
    * mapper evidence require exact byte identity, while graphics discovery
    * wants every feasible ROM origin that can reach a display sink. */
   display_provenance_t a_display_source;
   display_provenance_t x_display_source;
   display_provenance_t y_display_source;
   uint8_t zp_known[ZERO_PAGE_KNOWN_BYTES];
   uint8_t zp_value[ZERO_PAGE_SIZE];
   provenance_t zp_source[ZERO_PAGE_SIZE];
   uint16_t zp_display_key[ZP_DISPLAY_PROVENANCE_SLOTS];
   display_provenance_t zp_display_source[ZP_DISPLAY_PROVENANCE_SLOTS];
   /* Sparse path-local cartridge-RAM provenance.  The key names a physical
    * mapper RAM byte, independent of its current read/write alias.  Zero key
    * means unused; source zero means that byte has no single known ROM source.
    * Only positive single-source facts are retained, so 32 slots are enough
    * for provenance without embedding every mapper's maximum RAM in every CFG
    * state.  Overflow conservatively drops new provenance facts. */
   uint32_t cartram_key[CART_PROVENANCE_SLOTS];
   provenance_t cartram_source[CART_PROVENANCE_SLOTS];
   /* Separate sparse may-source map so a merge may retain several display
    * origins even after exact A4 cartridge-RAM provenance becomes unknown. */
   uint32_t cartram_display_key[CART_PROVENANCE_SLOTS];
   display_provenance_t cartram_display_source[CART_PROVENANCE_SLOTS];
} abstract_state_t;

typedef struct {
   uint16_t pc;
   mapper_config_t mapper_config;
   size_t next;
   uint8_t queued;
   abstract_state_t state;
} context_state_t;

typedef struct {
   size_t file_offset;
   size_t size;
   uint16_t origin;
   int origin_score;
   int reset_vector_evidence;
   int origin_overridden;
   uint8_t *roles;
   uint8_t *established_roles;
   int established_roles_valid;
   uint8_t *inst_len;
   uint8_t *inst_opcode;
   uint8_t *visited;
   uint8_t *state_seen;
   uint8_t *graphics;
   /* Display sink(s) proven for each graphics byte.  GRAPHICS_SINK_* bits are
    * presentation evidence only; zero means graphics with no unique TIA sink
    * class (for example a structurally recognized font). */
   uint8_t *graphics_sink;
   /* Composite sprite metadata is stored at the first strip base.  A nonzero
    * strip count describes adjacent 8-bit-wide strips of composite_height rows;
    * composite_reverse_rows means the renderer consumes each strip from the
    * highest source row down to the lowest source row. */
   uint8_t *composite_strips;
   uint16_t *composite_height;
   uint8_t *composite_reverse_rows;
   /* Proven GRP0/GRP1 source span.  Zero means graphics without a proven
    * fixed sprite height; nonzero is the exact number of source rows starting
    * at this ROM byte.  Presentation annotations are intentionally deferred to
    * the graphics closeout pass. */
   uint16_t *sprite_height;
   /* Presentation-only provenance for correlating a sprite span with a
    * parallel per-row player-color table.  Load sites retain the established
    * indexed consumer that proved each table; pair arrays name the matching
    * source-table offset.  SIZE_MAX means no unique fact. */
   size_t *sprite_load_site;
   uint8_t *sprite_sink;
   size_t *sprite_color_pair;
   uint8_t *font_start;
   uint16_t *font_len;
   uint8_t *color_start;
   uint8_t *color_len;
   size_t *color_load_site;
   uint8_t *color_sink;
   size_t *color_sprite_pair;
   uint8_t *pointer_start;
   uint16_t *pointer_words;
   uint8_t *pointer_manual;
   uint8_t *manual_table_byte;
   uint8_t *manual_table_start;
   uint8_t *manual_pointer_byte;
   uint8_t *manual_pointer_start;
   uint8_t *force_raw;
   uint8_t *spec_rejected;
   uint8_t *spec_strong;
   uint16_t *spec_reject_end;
   uint8_t *spec_barrier;
   uint16_t *spec_barrier_end;
   uint8_t *spec_seed;
   size_t *context_state_head;
   uint8_t vector_tail_enabled;
   uint8_t cv_fixed_upper_half;
   uint8_t omni_island;
   abstract_state_t *states;
} bank_t;

typedef struct {
   size_t bank;
   size_t offset;
   uint16_t pc;
   mapper_config_t mapper_config;
   size_t context_state;
} work_item_t;

static int cart_target_offset(const bank_t *b, uint16_t address, size_t *off);
static void mark_label(bank_t *b, size_t off);
static int mapper_tail_signature_matches(const uint8_t *rom, size_t size,
                                         mapper_t mapper);

#define AR_LOAD_SIZE 8448u
#define AR_DATA_SIZE 8192u
#define AR_HEADER_SIZE 256u
#define AR_RAM_BANK_SIZE 2048u
#define AR_RAM_BANKS 3u
#define AR_RAM_SIZE (AR_RAM_BANK_SIZE * AR_RAM_BANKS)
#define AR_WINDOW_SIZE 4096u
#define AR_NO_SOURCE UINT32_MAX

typedef struct {
   size_t file_offset;
   uint16_t start;
   uint8_t control;
   uint8_t page_count;
   uint8_t load_id;
   int header_checksum_ok;
   int page_checksums_ok;
   uint8_t *ram;
   uint8_t *known;
   uint32_t *source;
   uint8_t *exec_start;
   uint8_t *exec_len;
   size_t instruction_count;
} ar_load_t;

typedef struct {
   uint16_t pc;
   uint8_t len;
   uint8_t bytes[VCSC_CONCRETE_MAX_INSN_BYTES];
   provenance_t sources[VCSC_CONCRETE_MAX_INSN_BYTES];
} provenance_ram_instruction_t;

typedef struct {
   uint8_t *rom;
   size_t rom_size;
   const uint8_t *physical_rom;
   size_t physical_size;
   size_t duplicate_unique_size;
   size_t duplicate_copy_count;
   size_t *duplicate_copy_offsets;
   int duplicate_view_active;
   size_t physical_account_bank_size;
   size_t physical_account_bank_count;
   uint8_t *physical_bank_explanation;
   uint8_t *physical_bank_fill_value;
   int odd_4k_dump;
   mapper_t mapper;
   size_t bank_size;
   size_t bank_count;
   bank_t *banks;
   size_t reset_bank;
   int mapper_overridden;
   int ignore_signature;
   int superchip_override;
   int reset_bank_overridden;
   const char *video_override;
   const char *input_name;
   const char *controller_override[2];
   int verbose;
   int wd_bad_dump;
   int doubled_2k_dump;
   int doubled_4k_dump;
   int hotspot_refs;
   size_t cross_bank_switches;
   int superchip_write_refs;
   int superchip_read_refs;
   uint8_t superchip_write_offsets[0x80];
   uint8_t superchip_read_offsets[0x80];
   int superchip_rmw_accesses;
   int superchip_exec_conflicts;
   int split_ram_rmw_accesses;
   int threee_ram_select_refs;
   int e7_specific_refs;
   size_t three_specific_switches;
   size_t generated_mapper_selectors;
   int dynamic_control_exits;
   int unresolved_indirect_jumps;
   size_t reachable_halts;
   size_t proven_brk_returns;
   int reset_open_bus_brk;
   mapper_refinement_t mapper_refinement;
   unsigned container_candidate_games;
   size_t container_candidate_slice_size;
   unsigned container_candidate_viable_slices;
   int container_ambiguous;
   size_t speculative_rejected_starts;
   size_t speculative_barriers;
   size_t speculative_islands;
   size_t speculative_fixed_states;
   size_t speculative_fixed_merges;
   size_t speculative_inconclusive_walks;
   size_t flow_switch_avoided_halts;
   size_t speculative_switch_avoided_halts;
   size_t static_branch_edges_checked;
   size_t static_branch_edges_rejected;
   size_t static_branch_edges_rejected_halt;
   size_t static_branch_edges_inconclusive;
   size_t static_branch_edges_concrete;
   size_t state_space_branch_forks;
   size_t provenance_ram_instructions;
   size_t provenance_ram_source_count;
   size_t provenance_grp_source_count;
   uint8_t *provenance_ram_sources;
   uint8_t *provenance_grp_sources;
   provenance_ram_instruction_t *provenance_ram_exec;
   size_t provenance_ram_exec_count;
   size_t provenance_ram_exec_cap;
   int speculative_phase;
   int speculative_superchip_active;
   int concrete_available;
   uint8_t *concrete_rom_exec;
   uint16_t *concrete_rom_pc;
   uint8_t *concrete_rom_data_read;
   uint8_t *concrete_rom_branch_edges;
   vcsc_concrete_rom_state_t *concrete_rom_state;
   vcsc_concrete_result_t concrete;
   vcsc_concrete_seed_t *h2_seeds;
   size_t h2_seed_count;
   size_t h2_seed_cap;
   size_t h2_seed_processed;
   unsigned h2_rounds;
   unsigned h2_seed_runs;
   unsigned h2_new_reachability;
   ar_load_t *ar_loads;
   size_t ar_load_count;
   size_t ar_instruction_count;
   work_item_t *work;
   size_t work_count;
   size_t work_cap;
   context_state_t *context_states;
   size_t context_state_count;
   size_t context_state_cap;
} analysis_t;

static size_t analysis_instruction_count(const analysis_t *a);
static int mapped_rom_byte(const analysis_t *a, size_t active_bank,
                           mapper_config_t mapper_config, uint16_t address,
                           uint8_t *value, size_t *bank_out, size_t *off_out);

/* Fields below describe established cartridge behavior.  Speculative-island
 * tracing is allowed to decode bytes for presentation, but any changes it
 * makes to these counters are rolled back before analysis leaves the
 * speculative phase. */
typedef struct {
   int hotspot_refs;
   size_t cross_bank_switches;
   int superchip_write_refs;
   int superchip_read_refs;
   uint8_t superchip_write_offsets[0x80];
   uint8_t superchip_read_offsets[0x80];
   int superchip_rmw_accesses;
   int superchip_exec_conflicts;
   int split_ram_rmw_accesses;
   int threee_ram_select_refs;
   int e7_specific_refs;
   size_t three_specific_switches;
   size_t generated_mapper_selectors;
   int dynamic_control_exits;
   int unresolved_indirect_jumps;
   size_t reachable_halts;
   size_t proven_brk_returns;
   size_t flow_switch_avoided_halts;
} established_evidence_snapshot_t;

static void save_established_evidence(const analysis_t *a,
                                      established_evidence_snapshot_t *s)
{
   s->hotspot_refs = a->hotspot_refs;
   s->cross_bank_switches = a->cross_bank_switches;
   s->superchip_write_refs = a->superchip_write_refs;
   s->superchip_read_refs = a->superchip_read_refs;
   memcpy(s->superchip_write_offsets, a->superchip_write_offsets,
          sizeof(s->superchip_write_offsets));
   memcpy(s->superchip_read_offsets, a->superchip_read_offsets,
          sizeof(s->superchip_read_offsets));
   s->superchip_rmw_accesses = a->superchip_rmw_accesses;
   s->superchip_exec_conflicts = a->superchip_exec_conflicts;
   s->split_ram_rmw_accesses = a->split_ram_rmw_accesses;
   s->threee_ram_select_refs = a->threee_ram_select_refs;
   s->e7_specific_refs = a->e7_specific_refs;
   s->three_specific_switches = a->three_specific_switches;
   s->generated_mapper_selectors = a->generated_mapper_selectors;
   s->dynamic_control_exits = a->dynamic_control_exits;
   s->unresolved_indirect_jumps = a->unresolved_indirect_jumps;
   s->reachable_halts = a->reachable_halts;
   s->proven_brk_returns = a->proven_brk_returns;
   s->flow_switch_avoided_halts = a->flow_switch_avoided_halts;
}

static void restore_established_evidence(analysis_t *a,
                                         const established_evidence_snapshot_t *s)
{
   a->hotspot_refs = s->hotspot_refs;
   a->cross_bank_switches = s->cross_bank_switches;
   a->superchip_write_refs = s->superchip_write_refs;
   a->superchip_read_refs = s->superchip_read_refs;
   memcpy(a->superchip_write_offsets, s->superchip_write_offsets,
          sizeof(a->superchip_write_offsets));
   memcpy(a->superchip_read_offsets, s->superchip_read_offsets,
          sizeof(a->superchip_read_offsets));
   a->superchip_rmw_accesses = s->superchip_rmw_accesses;
   a->superchip_exec_conflicts = s->superchip_exec_conflicts;
   a->split_ram_rmw_accesses = s->split_ram_rmw_accesses;
   a->threee_ram_select_refs = s->threee_ram_select_refs;
   a->e7_specific_refs = s->e7_specific_refs;
   a->three_specific_switches = s->three_specific_switches;
   a->generated_mapper_selectors = s->generated_mapper_selectors;
   a->dynamic_control_exits = s->dynamic_control_exits;
   a->unresolved_indirect_jumps = s->unresolved_indirect_jumps;
   a->reachable_halts = s->reachable_halts;
   a->proven_brk_returns = s->proven_brk_returns;
   a->flow_switch_avoided_halts = s->flow_switch_avoided_halts;
}

#define MAX_HINT_SPECS 128u

typedef struct {
   const char *input;
   const char *output;
   int output_explicit;
   unsigned container_override_games;
   int mapper_override_set;
   int ignore_signature;
   mapper_t mapper_override;
   int superchip_override;
   int reset_bank_override;
   const char *video_override;
   const char *controller_override[2];
   const char *origin_specs[MAX_HINT_SPECS];
   size_t origin_count;
   const char *entry_specs[MAX_HINT_SPECS];
   size_t entry_count;
   const char *code_specs[MAX_HINT_SPECS];
   size_t code_count;
   const char *data_specs[MAX_HINT_SPECS];
   size_t data_count;
   const char *table_specs[MAX_HINT_SPECS];
   size_t table_count;
   const char *pointer_specs[MAX_HINT_SPECS];
   size_t pointer_count;
   int verbose;
} options_t;

static int multicart_user_layout_override(const options_t *opt);

static int parse_container_name(const char *s, unsigned *games)
{
   if (strcmp(s, "2in1") == 0 || strcmp(s, "2IN1") == 0) *games = 2u;
   else if (strcmp(s, "4in1") == 0 || strcmp(s, "4IN1") == 0) *games = 4u;
   else if (strcmp(s, "8in1") == 0 || strcmp(s, "8IN1") == 0) *games = 8u;
   else if (strcmp(s, "32in1") == 0 || strcmp(s, "32IN1") == 0) *games = 32u;
   else return 0;
   return 1;
}

/* ----------------------------- SHA-256 ---------------------------------- */

typedef struct {
   uint32_t h[8];
   uint64_t bits;
   uint8_t block[64];
   size_t used;
} sha256_ctx_t;

static uint32_t rotr32(uint32_t x, unsigned n)
{
   return (x >> n) | (x << (32u - n));
}

static void sha256_transform(sha256_ctx_t *c, const uint8_t b[64])
{
   static const uint32_t k[64] = {
      0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,
      0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
      0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,
      0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
      0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,
      0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
      0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,
      0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
      0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,
      0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
      0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,
      0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
      0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,
      0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
      0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,
      0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
   };
   uint32_t w[64];
   uint32_t a, d, e, f, g, h, t1, t2, b0, c0;
   unsigned i;

   for (i = 0; i < 16; ++i) {
      size_t j = (size_t)i * 4u;
      w[i] = ((uint32_t)b[j] << 24) | ((uint32_t)b[j+1] << 16) |
             ((uint32_t)b[j+2] << 8) | (uint32_t)b[j+3];
   }
   for (i = 16; i < 64; ++i) {
      uint32_t s0 = rotr32(w[i-15],7) ^ rotr32(w[i-15],18) ^ (w[i-15] >> 3);
      uint32_t s1 = rotr32(w[i-2],17) ^ rotr32(w[i-2],19) ^ (w[i-2] >> 10);
      w[i] = w[i-16] + s0 + w[i-7] + s1;
   }

   a = c->h[0]; b0 = c->h[1]; c0 = c->h[2]; d = c->h[3];
   e = c->h[4]; f = c->h[5]; g = c->h[6]; h = c->h[7];
   for (i = 0; i < 64; ++i) {
      uint32_t s1 = rotr32(e,6) ^ rotr32(e,11) ^ rotr32(e,25);
      uint32_t ch = (e & f) ^ ((~e) & g);
      uint32_t s0 = rotr32(a,2) ^ rotr32(a,13) ^ rotr32(a,22);
      uint32_t maj = (a & b0) ^ (a & c0) ^ (b0 & c0);
      t1 = h + s1 + ch + k[i] + w[i];
      t2 = s0 + maj;
      h = g; g = f; f = e; e = d + t1;
      d = c0; c0 = b0; b0 = a; a = t1 + t2;
   }
   c->h[0] += a; c->h[1] += b0; c->h[2] += c0; c->h[3] += d;
   c->h[4] += e; c->h[5] += f; c->h[6] += g; c->h[7] += h;
}

static void sha256_init(sha256_ctx_t *c)
{
   static const uint32_t initial[8] = {
      0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
      0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u
   };
   memcpy(c->h, initial, sizeof(initial));
   c->bits = 0;
   c->used = 0;
}

static void sha256_update(sha256_ctx_t *c, const uint8_t *p, size_t n)
{
   while (n != 0) {
      size_t take = 64u - c->used;
      if (take > n) take = n;
      memcpy(c->block + c->used, p, take);
      c->used += take;
      p += take;
      n -= take;
      c->bits += (uint64_t)take * 8u;
      if (c->used == 64u) {
         sha256_transform(c, c->block);
         c->used = 0;
      }
   }
}

static void sha256_final(sha256_ctx_t *c, uint8_t out[32])
{
   uint64_t bits = c->bits;
   unsigned i;
   c->block[c->used++] = 0x80u;
   if (c->used > 56u) {
      while (c->used < 64u) c->block[c->used++] = 0;
      sha256_transform(c, c->block);
      c->used = 0;
   }
   while (c->used < 56u) c->block[c->used++] = 0;
   for (i = 0; i < 8; ++i)
      c->block[63u-i] = (uint8_t)(bits >> (i * 8u));
   sha256_transform(c, c->block);
   for (i = 0; i < 8; ++i) {
      out[i*4u] = (uint8_t)(c->h[i] >> 24);
      out[i*4u+1] = (uint8_t)(c->h[i] >> 16);
      out[i*4u+2] = (uint8_t)(c->h[i] >> 8);
      out[i*4u+3] = (uint8_t)c->h[i];
   }
}

static void sha256_hex(const uint8_t *p, size_t n, char out[65])
{
   static const char hex[] = "0123456789abcdef";
   sha256_ctx_t c;
   uint8_t digest[32];
   unsigned i;
   sha256_init(&c);
   sha256_update(&c, p, n);
   sha256_final(&c, digest);
   for (i = 0; i < 32; ++i) {
      out[i*2u] = hex[digest[i] >> 4];
      out[i*2u+1] = hex[digest[i] & 15u];
   }
   out[64] = '\0';
}

/* --------------------------- basic helpers ------------------------------ */

static int parse_mapper_name(const char *s, mapper_t *mapper, int *superchip)
{
   size_t i;
   *superchip = -1;
   for (i = 0; i < LARGE_4K_COUNT; ++i) {
      const char *name = large_4k_mappers[i].cli;
      if (strcmp(s, name) == 0 ||
          (large_4k_mappers[i].sc_tag && strncmp(s, name, 2u) == 0 &&
           strcmp(s + 2u, "sc") == 0)) {
         *mapper = large_4k_mappers[i].mapper;
         *superchip = large_4k_mappers[i].sc_tag && s[2] != '\0';
         return 1;
      }
   }
   if (strcmp(s, "1k") == 0) *mapper = MAP_1K;
   else if (strcmp(s, "2k") == 0) *mapper = MAP_2K;
   else if (strcmp(s, "4k") == 0) *mapper = MAP_4K;
   else if (strcmp(s, "4ksc") == 0) { *mapper = MAP_4K; *superchip = 1; }
   else if (strcmp(s, "f8") == 0) { *mapper = MAP_F8; *superchip = 0; }
   else if (strcmp(s, "f6") == 0) { *mapper = MAP_F6; *superchip = 0; }
   else if (strcmp(s, "f4") == 0) { *mapper = MAP_F4; *superchip = 0; }
   else if (strcmp(s, "f8sc") == 0) { *mapper = MAP_F8; *superchip = 1; }
   else if (strcmp(s, "f6sc") == 0) { *mapper = MAP_F6; *superchip = 1; }
   else if (strcmp(s, "f4sc") == 0) { *mapper = MAP_F4; *superchip = 1; }
   else if (strcmp(s, "fa") == 0) *mapper = MAP_FA;
   else if (strcmp(s, "fa2") == 0) *mapper = MAP_FA2;
   else if (strcmp(s, "dpc") == 0) *mapper = MAP_DPC;
   else if (strcmp(s, "wd") == 0) *mapper = MAP_WD;
   else if (strcmp(s, "wdsw") == 0) *mapper = MAP_WDSW;
   else if (strcmp(s, "fc") == 0) *mapper = MAP_FC;
   else if (strcmp(s, "f0") == 0) *mapper = MAP_F0;
   else if (strcmp(s, "wf8") == 0) *mapper = MAP_WF8;
   else if (strcmp(s, "gl") == 0) *mapper = MAP_GL;
   else if (strcmp(s, "cm") == 0) *mapper = MAP_CM;
   else if (strcmp(s, "e0") == 0) *mapper = MAP_E0;
   else if (strcmp(s, "e7") == 0) *mapper = MAP_E7;
   else if (strcmp(s, "3f") == 0) *mapper = MAP_3F;
   else if (strcmp(s, "3e") == 0) *mapper = MAP_3E;
   else if (strcmp(s, "3ex") == 0) *mapper = MAP_3EX;
   else if (strcmp(s, "3e+") == 0) *mapper = MAP_3EPLUS;
   else if (strcmp(s, "cv") == 0) *mapper = MAP_CV;
   else if (strcmp(s, "jane") == 0) *mapper = MAP_JANE;
   else if (strcmp(s, "0840") == 0) *mapper = MAP_0840;
   else if (strcmp(s, "ua") == 0) *mapper = MAP_UA;
   else if (strcmp(s, "uasw") == 0) *mapper = MAP_UASW;
   else if (strcmp(s, "0fa0") == 0) *mapper = MAP_0FA0;
   else if (strcmp(s, "fe") == 0) *mapper = MAP_FE;
   else if (strcmp(s, "ar") == 0) *mapper = MAP_AR;
   else if (strcmp(s, "omni") == 0) *mapper = MAP_OMNI;
   else return 0;
   return 1;
}

static int valid_video_override(const char *s)
{
   return strcmp(s, "ntsc") == 0 || strcmp(s, "pal") == 0 ||
          strcmp(s, "secam") == 0 || strcmp(s, "pal-family") == 0 ||
          strcmp(s, "unknown") == 0;
}

static int valid_controller_override(const char *s)
{
   return strcmp(s, "joystick") == 0 || strcmp(s, "paddles") == 0 ||
          strcmp(s, "keypad") == 0 || strcmp(s, "driving") == 0 ||
          strcmp(s, "unused") == 0 || strcmp(s, "unknown") == 0;
}

static int add_hint_spec(const char **array, size_t *count, const char *value,
                         const char *kind, const char *argv0)
{
   if (*count >= MAX_HINT_SPECS) {
      fprintf(stderr, "%s: too many --%s hints (maximum %u)\n",
              argv0, kind, (unsigned)MAX_HINT_SPECS);
      return 0;
   }
   array[(*count)++] = value;
   return 1;
}

static void usage(const char *argv0)
{
   fprintf(stderr,
      "usage: %s [options] cartridge.bin\n"
      "\n"
      "options:\n"
      "   -i, --input <file>       compatibility alias for positional input\n"
      "   -o, --output <file>      write generated VCSC assembly (.s26)\n"
      "       --container <name>   force 2IN1|4IN1|8IN1|32IN1 outer container topology\n"
      "       --mapper <name>      force 1k|2k|4k|4ksc|f8|f8sc|f6|f6sc|f4|f4sc|bf|bfsc|df|dfsc|ef|efsc|eff|x07|sb\n"
      "                           or fa|fa2|dpc|wd|wdsw|fc|f0|wf8|e0|e7|3e|3e+|3ex|3f|gl|cm|cv|jane|0840|ua|uasw|0fa0|fe|ar|omni\n"
      "       --reset-bank <n>     force power-on/reset physical bank\n"
      "       --ignore-signature  infer from RESET flow without mapper signature priors\n"
      "       --origin <b:addr>    force logical origin for a bank (repeatable)\n"
      "       --entry <b:addr>     add executable entry point (repeatable)\n"
      "       --code <b:a-b>       force a linear code range (repeatable)\n"
      "       --data <b:a-b>       mark a definite data range (repeatable)\n"
      "       --table <b:a-b>      mark/present a known generic data table\n"
      "       --pointer <b:a-b>    mark/present a little-endian pointer table\n"
      "       --video <name>       force ntsc|pal|secam|pal-family|unknown metadata\n"
      "       --controller0 <name> force joystick|paddles|keypad|driving|unused|unknown\n"
      "       --controller1 <name> force joystick|paddles|keypad|driving|unused|unknown\n"
      "       --verbose            include detailed inference evidence comments\n"
      "   -h, --help               show this help\n"
      "   -V, --version            show version information\n"
      "\n"
      "hint syntax:\n"
      "   addresses accept decimal, 0xFFFF, or $FFFF; bank may be omitted for\n"
      "   one-bank cartridges (for example --entry $F000 or --data $F200-$F2FF)\n"
      "\n"
      "notes:\n"
      "   without -o, output is derived from the input name with suffix .s26\n"
      "   -o - writes generated assembly to standard output\n"
      "   forced code/data/table/pointer roles may overlap executable bytes\n"
      "   --pointer ranges must contain an even number of bytes\n"
      "   exact bytes remain authoritative over presentation hints\n"
      "   exact byte reconstruction takes priority over speculative decoding\n"
      "\n"
      "example:\n"
      "   %s --origin 0:$D000 --entry 0:$D120 -o game.s26 game.bin\n",
      argv0, argv0);
}

static int parse_args(int argc, char **argv, options_t *opt)
{
   enum {
      OPT_CONTAINER = 256, OPT_MAPPER, OPT_RESET_BANK, OPT_ORIGIN, OPT_ENTRY,
      OPT_CODE, OPT_DATA, OPT_TABLE, OPT_POINTER, OPT_VIDEO, OPT_CONTROLLER0, OPT_CONTROLLER1,
      OPT_VERBOSE, OPT_IGNORE_SIGNATURE
   };
   int ch;
   int option_index = 0;
   const char *positional = NULL;
   static struct option long_options[] = {
      { "input", required_argument, NULL, 'i' },
      { "output", required_argument, NULL, 'o' },
      { "container", required_argument, NULL, OPT_CONTAINER },
      { "mapper", required_argument, NULL, OPT_MAPPER },
      { "ignore-signature", no_argument, NULL, OPT_IGNORE_SIGNATURE },
      { "reset-bank", required_argument, NULL, OPT_RESET_BANK },
      { "origin", required_argument, NULL, OPT_ORIGIN },
      { "entry", required_argument, NULL, OPT_ENTRY },
      { "code", required_argument, NULL, OPT_CODE },
      { "data", required_argument, NULL, OPT_DATA },
      { "table", required_argument, NULL, OPT_TABLE },
      { "pointer", required_argument, NULL, OPT_POINTER },
      { "video", required_argument, NULL, OPT_VIDEO },
      { "controller0", required_argument, NULL, OPT_CONTROLLER0 },
      { "controller1", required_argument, NULL, OPT_CONTROLLER1 },
      { "verbose", no_argument, NULL, OPT_VERBOSE },
      { "help", no_argument, NULL, 'h' },
      { "version", no_argument, NULL, 'V' },
      { NULL, 0, NULL, 0 }
   };

   memset(opt, 0, sizeof(*opt));
   opt->reset_bank_override = -1;
   opt->superchip_override = -1;
   opterr = 0;
   while ((ch = getopt_long(argc, argv, ":Vhi:o:", long_options,
                            &option_index)) != -1) {
      switch (ch) {
      case 'h': usage(argv[0]); exit(0);
      case 'V': puts(VERSION); exit(0);
      case 'i':
         if (opt->input) {
            fprintf(stderr, "%s: input file specified more than once\n", argv[0]);
            return 0;
         }
         opt->input = optarg;
         break;
      case 'o':
         if (opt->output_explicit) {
            fprintf(stderr, "%s: output file specified more than once\n", argv[0]);
            return 0;
         }
         opt->output = optarg;
         opt->output_explicit = 1;
         break;
      case OPT_CONTAINER:
         if (opt->container_override_games != 0u) {
            fprintf(stderr, "%s: --container specified more than once\n", argv[0]);
            return 0;
         }
         if (!parse_container_name(optarg, &opt->container_override_games)) {
            fprintf(stderr, "%s: unsupported container override '%s'\n",
                    argv[0], optarg);
            return 0;
         }
         break;
      case OPT_MAPPER:
         if (opt->mapper_override_set) {
            fprintf(stderr, "%s: --mapper specified more than once\n", argv[0]);
            return 0;
         }
         if (!parse_mapper_name(optarg, &opt->mapper_override,
                                &opt->superchip_override)) {
            fprintf(stderr, "%s: unsupported mapper override '%s'\n", argv[0], optarg);
            return 0;
         }
         opt->mapper_override_set = 1;
         break;
      case OPT_IGNORE_SIGNATURE:
         opt->ignore_signature = 1;
         break;
      case OPT_RESET_BANK: {
         char *endp;
         long n;
         if (opt->reset_bank_override >= 0) {
            fprintf(stderr, "%s: --reset-bank specified more than once\n", argv[0]);
            return 0;
         }
         errno = 0;
         n = strtol(optarg, &endp, 10);
         if (errno || *optarg == '\0' || *endp != '\0' || n < 0 || n > 65535) {
            fprintf(stderr, "%s: invalid --reset-bank value '%s'\n", argv[0], optarg);
            return 0;
         }
         opt->reset_bank_override = (int)n;
         break;
      }
      case OPT_ORIGIN:
         if (!add_hint_spec(opt->origin_specs, &opt->origin_count, optarg,
                            "origin", argv[0])) return 0;
         break;
      case OPT_ENTRY:
         if (!add_hint_spec(opt->entry_specs, &opt->entry_count, optarg,
                            "entry", argv[0])) return 0;
         break;
      case OPT_CODE:
         if (!add_hint_spec(opt->code_specs, &opt->code_count, optarg,
                            "code", argv[0])) return 0;
         break;
      case OPT_DATA:
         if (!add_hint_spec(opt->data_specs, &opt->data_count, optarg,
                            "data", argv[0])) return 0;
         break;
      case OPT_TABLE:
         if (!add_hint_spec(opt->table_specs, &opt->table_count, optarg,
                            "table", argv[0])) return 0;
         break;
      case OPT_POINTER:
         if (!add_hint_spec(opt->pointer_specs, &opt->pointer_count, optarg,
                            "pointer", argv[0])) return 0;
         break;
      case OPT_VIDEO:
         if (opt->video_override) {
            fprintf(stderr, "%s: --video specified more than once\n", argv[0]);
            return 0;
         }
         if (!valid_video_override(optarg)) {
            fprintf(stderr, "%s: invalid --video value '%s'\n", argv[0], optarg);
            return 0;
         }
         opt->video_override = optarg;
         break;
      case OPT_CONTROLLER0:
      case OPT_CONTROLLER1: {
         unsigned port = ch == OPT_CONTROLLER0 ? 0u : 1u;
         if (opt->controller_override[port]) {
            fprintf(stderr, "%s: --controller%u specified more than once\n",
                    argv[0], port);
            return 0;
         }
         if (!valid_controller_override(optarg)) {
            fprintf(stderr, "%s: invalid --controller%u value '%s'\n",
                    argv[0], port, optarg);
            return 0;
         }
         opt->controller_override[port] = optarg;
         break;
      }
      case OPT_VERBOSE:
         opt->verbose = 1;
         break;
      case ':':
         fprintf(stderr, "%s: missing argument for option '%s'\n",
                 argv[0], argv[optind - 1]);
         fprintf(stderr, "Try '%s --help' for a list of supported options.\n",
                 argv[0]);
         return 0;
      default:
         fprintf(stderr, "%s: unsupported option '%s'\n",
                 argv[0], argv[optind - 1]);
         fprintf(stderr, "Try '%s --help' for a list of supported options.\n",
                 argv[0]);
         return 0;
      }
   }

   while (optind < argc) {
      if (positional) {
         fprintf(stderr, "%s: unexpected positional argument '%s'\n",
                 argv[0], argv[optind]);
         return 0;
      }
      positional = argv[optind++];
   }
   if (positional) {
      if (opt->input) {
         fprintf(stderr, "%s: input file specified both positionally and with -i/--input\n",
                 argv[0]);
         return 0;
      }
      opt->input = positional;
   }
   if (!opt->input) {
      fprintf(stderr, "%s: input file is required\n", argv[0]);
      fprintf(stderr, "Try '%s --help' for a list of supported options.\n",
              argv[0]);
      return 0;
   }
   if (opt->container_override_games != 0u &&
       (opt->mapper_override_set || opt->reset_bank_override >= 0 ||
        opt->origin_count != 0u || opt->entry_count != 0u ||
        opt->code_count != 0u || opt->data_count != 0u ||
        opt->table_count != 0u || opt->pointer_count != 0u)) {
      fprintf(stderr,
              "%s: --container cannot be combined with --mapper, --reset-bank, or bank/address layout hints\n",
              argv[0]);
      return 0;
   }
   return 1;
}

static char *derived_output_name(const char *input)
{
   const char *slash = strrchr(input, '/');
#ifdef _WIN32
   const char *back = strrchr(input, '\\');
   if (!slash || (back && back > slash)) slash = back;
#endif
   const char *base = slash ? slash + 1 : input;
   const char *dot = strrchr(base, '.');
   size_t stem = dot ? (size_t)(dot - input) : strlen(input);
   char *out = (char *)malloc(stem + 5u);
   if (!out) return NULL;
   memcpy(out, input, stem);
   memcpy(out + stem, ".s26", 5u);
   return out;
}

static int read_file(const char *path, uint8_t **data, size_t *size)
{
   FILE *fp;
   long end;
   uint8_t *p;

   fp = fopen(path, "rb");
   if (!fp) {
      fprintf(stderr, "%s: %s\n", path, strerror(errno));
      return 0;
   }
   if (fseek(fp, 0, SEEK_END) != 0 || (end = ftell(fp)) < 0 ||
       fseek(fp, 0, SEEK_SET) != 0) {
      fprintf(stderr, "%s: cannot determine file size\n", path);
      fclose(fp);
      return 0;
   }
   if (end == 0) {
      fprintf(stderr, "%s: empty cartridge image\n", path);
      fclose(fp);
      return 0;
   }
   p = (uint8_t *)malloc((size_t)end);
   if (!p) {
      fprintf(stderr, "out of memory\n");
      fclose(fp);
      return 0;
   }
   if (fread(p, 1, (size_t)end, fp) != (size_t)end) {
      fprintf(stderr, "%s: short read\n", path);
      free(p);
      fclose(fp);
      return 0;
   }
   if (fclose(fp) != 0) {
      fprintf(stderr, "%s: close failed: %s\n", path, strerror(errno));
      free(p);
      return 0;
   }
   *data = p;
   *size = (size_t)end;
   return 1;
}

static unsigned instruction_length(address_mode_t mode)
{
   switch (mode) {
   case AM_IMPLIED:
   case AM_ACCUMULATOR: return 1;
   case AM_IMMEDIATE:
   case AM_ZERO_PAGE:
   case AM_ZERO_PAGE_X:
   case AM_ZERO_PAGE_Y:
   case AM_RELATIVE:
   case AM_INDEXED_INDIRECT:
   case AM_INDIRECT_INDEXED: return 2;
   case AM_ABSOLUTE:
   case AM_ABSOLUTE_X:
   case AM_ABSOLUTE_Y:
   case AM_INDIRECT: return 3;
   }
   return 1;
}

static flow_kind_t instruction_flow(uint8_t opcode)
{
   switch (opcode) {
   case 0x10: case 0x30: case 0x50: case 0x70:
   case 0x90: case 0xb0: case 0xd0: case 0xf0: return FLOW_BRANCH;
   case 0x20: return FLOW_JSR;
   case 0x4c: return FLOW_JMP_ABSOLUTE;
   case 0x6c: return FLOW_JMP_INDIRECT;
   case 0x60: return FLOW_RTS;
   case 0x00: case 0x40:
   case 0x02: case 0x12: case 0x22: case 0x32:
   case 0x42: case 0x52: case 0x62: case 0x72:
   case 0x92: case 0xb2: case 0xd2: case 0xf2: return FLOW_STOP;
   default: return FLOW_NEXT;
   }
}

static int opcode_is_cpu_halt(uint8_t opcode)
{
   switch (opcode) {
   case 0x02: case 0x12: case 0x22: case 0x32:
   case 0x42: case 0x52: case 0x62: case 0x72:
   case 0x92: case 0xb2: case 0xd2: case 0xf2:
      return 1;
   default:
      return 0;
   }
}

static int opcode_is_write_only(uint8_t opcode)
{
   switch (opcode) {
   case 0x81: case 0x85: case 0x8d: case 0x91: case 0x95: case 0x99: case 0x9d:
   case 0x84: case 0x8c: case 0x94:
   case 0x86: case 0x8e: case 0x96:
   case 0x83: case 0x87: case 0x8f: case 0x97:
   case 0x93: case 0x9b: case 0x9c: case 0x9e: case 0x9f:
      return 1;
   default:
      return 0;
   }
}

static int is_cart_address(uint16_t address)
{
   return (address & 0x1000u) != 0;
}

static int is_doubled_2k_dump(const uint8_t *rom, size_t size)
{
   return size == 4096u && memcmp(rom, rom + 2048u, 2048u) == 0;
}

static int is_doubled_4k_dump(const uint8_t *rom, size_t size)
{
   return size == 8192u && memcmp(rom, rom + 4096u, 4096u) == 0;
}

/* A1 duplicate-image analysis view.  Exact repeated halves are an analysis
 * property only: the physical image remains authoritative for reconstruction.
 * Recursive halving produces N contiguous byte-identical copies of the final
 * unique prefix, so provenance for unique offset U is exactly
 * copy_base[C] + U. */
static size_t duplicate_unique_prefix_size(const uint8_t *rom, size_t size)
{
   size_t unique = size;
   while (unique > 1u && (unique & 1u) == 0u) {
      size_t half = unique / 2u;
      if (memcmp(rom, rom + half, half) != 0) break;
      unique = half;
   }
   return unique;
}

static int bank_is_erased_fill(const uint8_t *p, size_t size, uint8_t *value)
{
   size_t i;
   uint8_t v;
   if (size == 0u) return 0;
   v = p[0];
   if (v != 0x00u && v != 0xffu) return 0;
   for (i = 1u; i < size; ++i)
      if (p[i] != v) return 0;
   if (value) *value = v;
   return 1;
}

static int attach_physical_analysis_view(analysis_t *a, const uint8_t *rom,
                                         size_t physical_size,
                                         size_t unique_size, int active)
{
   size_t i;
   if (unique_size == 0u || unique_size > physical_size ||
       (physical_size % unique_size) != 0u)
      return 0;
   a->physical_rom = rom;
   a->physical_size = physical_size;
   a->duplicate_unique_size = unique_size;
   a->duplicate_copy_count = physical_size / unique_size;
   a->duplicate_view_active = active && a->duplicate_copy_count > 1u;
   a->duplicate_copy_offsets = (size_t *)calloc(a->duplicate_copy_count,
                                                 sizeof(*a->duplicate_copy_offsets));
   if (!a->duplicate_copy_offsets) return 0;
   for (i = 0u; i < a->duplicate_copy_count; ++i)
      a->duplicate_copy_offsets[i] = i * unique_size;

   /* Keep the historical names while their presentation compatibility is
    * useful.  The generalized view below owns the actual duplicate model. */
   if (a->duplicate_view_active && unique_size == 2048u && physical_size == 4096u)
      a->doubled_2k_dump = 1;
   if (a->duplicate_view_active && unique_size == 4096u && physical_size == 8192u)
      a->doubled_4k_dump = 1;

   /* Record hypothesis-local physical-bank explanations for later A6 coverage.
    * Exact duplicate provenance itself is byte-granular above and therefore
    * remains valid even when a future mapper uses a different bank width. */
   if (a->bank_size != 0u && (physical_size % a->bank_size) == 0u) {
      a->physical_account_bank_size = a->bank_size;
      a->physical_account_bank_count = physical_size / a->bank_size;
      a->physical_bank_explanation = (uint8_t *)calloc(
         a->physical_account_bank_count, sizeof(*a->physical_bank_explanation));
      a->physical_bank_fill_value = (uint8_t *)calloc(
         a->physical_account_bank_count, sizeof(*a->physical_bank_fill_value));
      if (!a->physical_bank_explanation || !a->physical_bank_fill_value) return 0;
      for (i = 0u; i < a->physical_account_bank_count; ++i) {
         size_t off = i * a->bank_size;
         uint8_t fill = 0u;
         if (bank_is_erased_fill(rom + off, a->bank_size, &fill)) {
            a->physical_bank_explanation[i] |= PHYSICAL_BANK_FILL;
            a->physical_bank_fill_value[i] = fill;
         }
         if (off >= unique_size) {
            size_t j;
            int duplicate = 1;
            for (j = 0u; j < a->bank_size; ++j)
               if (rom[off + j] != rom[(off + j) % unique_size]) {
                  duplicate = 0;
                  break;
               }
            if (duplicate) a->physical_bank_explanation[i] |= PHYSICAL_BANK_DUPLICATE;
         }
      }
   }
   return 1;
}

static size_t duplicate_provenance_offset(const analysis_t *a, size_t unique_off,
                                          size_t copy)
{
   if (!a->duplicate_copy_offsets || copy >= a->duplicate_copy_count ||
       unique_off >= a->duplicate_unique_size)
      return SIZE_MAX;
   return a->duplicate_copy_offsets[copy] + unique_off;
}

static int mapper_is_wd_family(mapper_t mapper)
{
   return mapper == MAP_WD || mapper == MAP_WDSW;
}

static int mapper_dimensions(mapper_t mapper, size_t rom_size,
                             size_t *bank_size, size_t *bank_count)
{
   size_t large = large_4k_index(mapper);
   if (large < LARGE_4K_COUNT) {
      *bank_size = 4096u;
      *bank_count = mapper == MAP_SB && rom_size == 262144u ? 64u : large_4k_mappers[large].banks;
      return rom_size == *bank_size * *bank_count;
   }
   switch (mapper) {
   case MAP_RAW: *bank_size = rom_size; *bank_count = 1u; return 1;
   case MAP_1K: *bank_size = 1024u; *bank_count = 1u; return rom_size == 1024u;
   case MAP_2K: *bank_size = 2048u; *bank_count = 1u; return rom_size == 2048u;
   case MAP_4K: *bank_size = 4096u; *bank_count = 1u; return rom_size == 4096u;
   case MAP_F8: *bank_size = 4096u; *bank_count = 2u; return rom_size == 8192u;
   case MAP_WF8: *bank_size = 4096u; *bank_count = 2u; return rom_size == 8192u;
   case MAP_F6: *bank_size = 4096u; *bank_count = 4u; return rom_size == 16384u;
   case MAP_F4: *bank_size = 4096u; *bank_count = 8u; return rom_size == 32768u;
   case MAP_OMNI: *bank_size = 4096u; *bank_count = 8u; return rom_size == 32768u;
   case MAP_FA: *bank_size = 4096u; *bank_count = 3u; return rom_size == 12288u;
   case MAP_FA2: *bank_size = 4096u; *bank_count = rom_size / 4096u;
      return rom_size == 24576u || rom_size == 28672u;
   case MAP_DPC: *bank_size = 4096u; *bank_count = 2u;
      return rom_size == 10240u || rom_size == 10495u;
   case MAP_WD: *bank_size = 1024u; *bank_count = 8u; return rom_size == 8192u;
   case MAP_WDSW: *bank_size = 1024u; *bank_count = 8u; return rom_size == 8195u;
   case MAP_FC: *bank_size = 4096u; *bank_count = rom_size / 4096u;
      return rom_size >= 4096u && rom_size <= 1048576u &&
             (rom_size % 4096u) == 0u && *bank_count <= 256u;
   case MAP_F0: *bank_size = 4096u; *bank_count = 16u; return rom_size == 65536u;
   case MAP_GL: *bank_size = 1024u; *bank_count = 4u;
      return rom_size == 4096u || rom_size == 6144u;
   case MAP_CM: *bank_size = 4096u; *bank_count = 4u; return rom_size == 16384u;
   case MAP_E0: *bank_size = 1024u; *bank_count = 8u; return rom_size == 8192u;
   case MAP_E7: *bank_size = 2048u; *bank_count = rom_size / 2048u;
      return rom_size == 8192u || rom_size == 12288u || rom_size == 16384u;
   case MAP_3EPLUS:
      *bank_size = 1024u; *bank_count = rom_size / 1024u;
      return *bank_count >= 1u && *bank_count <= 64u && (rom_size % 1024u) == 0u;
   case MAP_3EX:
      *bank_size = 2048u; *bank_count = rom_size / 2048u;
      return rom_size >= 4096u && rom_size <= 524288u && (rom_size % 2048u) == 0u;
   case MAP_3F:
   case MAP_3E:
      *bank_size = 2048u; *bank_count = rom_size / 2048u;
      return rom_size >= 8192u && rom_size <= 524288u && (rom_size % 2048u) == 0u;
   case MAP_CV: *bank_size = 2048u; *bank_count = 1u;
      return rom_size == 2048u || rom_size == 4096u;
   case MAP_JANE: *bank_size = 4096u; *bank_count = 4u; return rom_size == 16384u;
   case MAP_0840: *bank_size = 4096u; *bank_count = 2u; return rom_size == 8192u;
   case MAP_UA: *bank_size = 4096u; *bank_count = 2u; return rom_size == 8192u;
   case MAP_UASW: *bank_size = 4096u; *bank_count = 2u; return rom_size == 8192u;
   case MAP_0FA0: *bank_size = 4096u; *bank_count = 2u; return rom_size == 8192u;
   case MAP_FE: *bank_size = 4096u; *bank_count = 2u; return rom_size == 8192u;
   case MAP_AR: *bank_size = rom_size; *bank_count = 1u;
      return rom_size >= 8448u && (rom_size % 8448u) == 0u;
   default: return 0;
   }
}

static int is_probably_cv(const uint8_t *rom, size_t size)
{
   size_t i;
   if (size != 2048u && size != 4096u) return 0;
   /* VCSC's common four-byte mapper signature occupies logical $FFF8-$FFFB.
    * A normal CV image is 2K.  Stella also accepts a 4K preservation image:
    * bytes $0000-$03FF seed cartridge RAM and the final 2K are the actual ROM.
    * A doubled 2K dump is another 4K storage form and is harmless here. */
   if (memcmp(rom + size - 8u, "CV\0\0", 4u) == 0) return 1;
   /* Stella's established CV heuristics: indexed stores into either edge of
    * the split write window.  Recognizing the same signatures also identifies
    * historical CV images that predate VCSC's tail signature convention. */
   for (i = 0; i + 2u < size; ++i) {
      if (rom[i] == 0x9du && rom[i + 1u] == 0xffu && rom[i + 2u] == 0xf3u)
         return 1;
      if (rom[i] == 0x99u && rom[i + 1u] == 0x00u && rom[i + 2u] == 0xf4u)
         return 1;
   }
   return 0;
}

static int is_probably_jane(const uint8_t *rom, size_t size)
{
   size_t i;
   if (size != 16384u) return 0;
   if (memcmp(rom + size - 8u, "JANE", 4u) == 0) return 1;
   /* Current Stella heuristic for the Tarzan prototype: LDA $FFF1; RTS. */
   for (i = 0; i + 3u < size; ++i)
      if (rom[i] == 0xADu && rom[i + 1u] == 0xF1u &&
          rom[i + 2u] == 0xFFu && rom[i + 3u] == 0x60u)
         return 1;
   return 0;
}


static int count_signature(const uint8_t *rom, size_t size, const uint8_t *sig, size_t siglen)
{
   size_t i;
   int count = 0;
   if (!siglen || siglen > size) return 0;
   for (i = 0; i + siglen <= size; ++i)
      if (memcmp(rom + i, sig, siglen) == 0) ++count;
   return count;
}

/* CDF/CDFJ/CDFJ+ are ARM-assisted cartridge formats that vcsc-disas does not
 * model yet.  Recognize Stella's established family fingerprint so a supported
 * 32K/64K/... fallback such as F4/F0 cannot masquerade as a successful decode.
 * This is a quarantine only; it deliberately does not claim CDF support. */
static int has_unsupported_cdf_family_signature(const uint8_t *rom, size_t size)
{
   static const uint8_t cdf[] = { 'C', 'D', 'F' };
   static const uint8_t cdfjplus[] = { 'P', 'L', 'U', 'S', 'C', 'D', 'F', 'J' };
   if (size != 32768u && size != 65536u && size != 131072u &&
       size != 262144u && size != 524288u)
      return 0;
   return count_signature(rom, size, cdf, sizeof(cdf)) >= 3 ||
          count_signature(rom, size, cdfjplus, sizeof(cdfjplus)) != 0;
}

/* DPC+ is also ARM-assisted and not modeled yet.  Stella's established
 * detector requires two literal "DPC+" markers in a 32K image.  Quarantine
 * that strong family fingerprint rather than letting the ordinary F4 topology
 * claim an executable-looking ARM/driver payload. */
static int has_unsupported_dpcplus_signature(const uint8_t *rom, size_t size)
{
   static const uint8_t dpcp[] = { 'D', 'P', 'C', '+' };
   return size == 32768u && count_signature(rom, size, dpcp, sizeof(dpcp)) >= 2;
}

static int is_probably_e0(const uint8_t *rom, size_t size)
{
   static const uint8_t signatures[][3] = {
      { 0x8Du, 0xE0u, 0x1Fu }, /* STA $1FE0 */
      { 0x8Du, 0xE0u, 0x5Fu }, /* STA $5FE0 */
      { 0x8Du, 0xE9u, 0xFFu }, /* STA $FFE9 */
      { 0x0Cu, 0xE0u, 0x1Fu }, /* NOP $1FE0 */
      { 0x1Cu, 0xE0u, 0x1Fu }, /* NOP $1FE0,X (VCSC pair switch) */
      { 0x1Cu, 0xE8u, 0x1Fu }, /* NOP $1FE8,X (VCSC pair switch) */
      { 0xADu, 0xE0u, 0x1Fu }, /* LDA $1FE0 */
      { 0xADu, 0xE9u, 0xFFu }, /* LDA $FFE9 */
      { 0xADu, 0xEDu, 0xFFu }, /* LDA $FFED */
      { 0xADu, 0xF3u, 0xBFu }  /* LDA $BFF3 */
   };
   size_t i;
   if (size != 8192u) return 0;
   for (i = 0; i < sizeof(signatures) / sizeof(signatures[0]); ++i)
      if (count_signature(rom, size, signatures[i], sizeof(signatures[i])))
         return 1;
   return 0;
}

static int is_probably_e7(const uint8_t *rom, size_t size)
{
   static const uint8_t sig8[][3] = {
      { 0xADu, 0xE4u, 0xFFu }, /* LDA $FFE4 */
      { 0xADu, 0xE5u, 0xFFu }, /* LDA $FFE5 */
      { 0xADu, 0xE6u, 0xFFu }  /* LDA $FFE6 */
   };
   static const uint8_t sig[][3] = {
      { 0xADu, 0xE2u, 0xFFu }, /* LDA $FFE2 */
      { 0xADu, 0xE5u, 0xFFu }, /* LDA $FFE5 */
      { 0xADu, 0xE5u, 0x1Fu }, /* LDA $1FE5 */
      { 0xADu, 0xE7u, 0x1Fu }, /* LDA $1FE7 */
      { 0x0Cu, 0xE7u, 0x1Fu }, /* NOP $1FE7 */
      { 0x8Du, 0xE7u, 0xFFu }, /* STA $FFE7 */
      { 0x8Du, 0xE7u, 0x1Fu }  /* STA $1FE7 */
   };
   size_t i;
   if (size == 8192u) {
      for (i = 0; i < sizeof(sig8) / sizeof(sig8[0]); ++i)
         if (count_signature(rom, size, sig8[i], sizeof(sig8[i]))) return 1;
      return 0;
   }
   if (size != 12288u && size != 16384u) return 0;
   for (i = 0; i < sizeof(sig) / sizeof(sig[0]); ++i)
      if (count_signature(rom, size, sig[i], sizeof(sig[i]))) return 1;
   return 0;
}

static int is_probably_cm(const uint8_t *rom, size_t size)
{
   static const uint8_t sta_swcha[]  = { 0x8du, 0x80u, 0x02u }; /* STA SWCHA */
   static const uint8_t lda_swcha[]  = { 0xadu, 0x80u, 0x02u }; /* LDA SWCHA */
   static const uint8_t sta_swacnt[] = { 0x8du, 0x81u, 0x02u }; /* STA SWACNT */
   if (size != 16384u) return 0;
   /* CompuMate uniquely drives controller-port A as a mapper/control bus.
    * Require a repeated read/write protocol, not a lone ordinary SWCHA access:
    * released NTSC/PAL images contain 14 STA SWCHA, 34 LDA SWCHA and two
    * STA SWACNT sites.  The deliberately lower threshold tolerates variants
    * without turning a normal joystick poll into CM evidence. */
   return count_signature(rom, size, sta_swcha, sizeof(sta_swcha)) >= 4 &&
          count_signature(rom, size, lda_swcha, sizeof(lda_swcha)) >= 4 &&
          count_signature(rom, size, sta_swacnt, sizeof(sta_swacnt)) >= 1;
}

static int is_probably_3e(const uint8_t *rom, size_t size)
{
   static const uint8_t sta3e[] = { 0x85u, 0x3eu }; /* STA $3E */
   static const uint8_t sta3f[] = { 0x85u, 0x3fu }; /* STA $3F */
   if (size < 8192u || size > 524288u || (size % 2048u) != 0u) return 0;
   /* 3E requires both mechanisms: at least one RAM-bank selection through
    * $3E and repeated ROM-bank selection through $3F.  This intentionally
    * matches Stella's current detector and also distinguishes 3E from 3F. */
   return count_signature(rom, size, sta3e, sizeof(sta3e)) >= 1 &&
          count_signature(rom, size, sta3f, sizeof(sta3f)) >= 2;
}

static int is_probably_3f(const uint8_t *rom, size_t size)
{
   static const uint8_t sta3f[] = { 0x85u, 0x3fu }; /* STA $3F */
   if (size < 8192u || size > 524288u || size == 16384u ||
       (size % 2048u) != 0u) return 0;
   return count_signature(rom, size, sta3f, sizeof(sta3f)) >= 2;
}

static int is_probably_3ex(const uint8_t *rom, size_t size)
{
   static const uint8_t marker[] = { '3', 'E', 'X' };
   size_t bank_size, bank_count, i;
   unsigned hits = 0u;
   if (!mapper_dimensions(MAP_3EX, size, &bank_size, &bank_count)) return 0;
   /* Stella advances one extra byte after each hit, so adjacent 3EX3EX
    * is not a declaration. */
   for (i = 0u; i + sizeof(marker) < size; ++i) {
      if (memcmp(rom + i, marker, sizeof(marker)) != 0) continue;
      if (++hits == 2u) return 1;
      i += sizeof(marker);
   }
   return 0;
}

static int is_probably_wd(const uint8_t *rom, size_t size)
{
   static const uint8_t signature[] = { 0xA5u, 0x39u, 0x4Cu }; /* LDA $39; JMP */
   if (size != 8192u) return 0;
   return count_signature(rom, size, signature, sizeof(signature)) != 0;
}

static int is_probably_0840(const uint8_t *rom, size_t size)
{
   static const uint8_t lda0800[] = { 0xADu, 0x00u, 0x08u };
   static const uint8_t lda0840[] = { 0xADu, 0x40u, 0x08u };
   static const uint8_t bit0800[] = { 0x2Cu, 0x00u, 0x08u };
   static const uint8_t nop0800jmp[] = { 0x0Cu, 0x00u, 0x08u, 0x4Cu };
   static const uint8_t nop0fffjmp[] = { 0x0Cu, 0xFFu, 0x0Fu, 0x4Cu };
   if (size != 8192u) return 0;
   if (memcmp(rom + size - 8u, "0840", 4u) == 0) return 1;
   /* Match Stella's established EconoBanking detector: repeated direct
      accesses to the below-window selectors, or repeated NOP-read/JMP
      sequences used by state-preserving switch stubs. */
   if (count_signature(rom, size, lda0800, sizeof(lda0800)) >= 2 ||
       count_signature(rom, size, lda0840, sizeof(lda0840)) >= 2 ||
       count_signature(rom, size, bit0800, sizeof(bit0800)) >= 2)
      return 1;
   return count_signature(rom, size, nop0800jmp, sizeof(nop0800jmp)) >= 2 ||
          count_signature(rom, size, nop0fffjmp, sizeof(nop0fffjmp)) >= 2;
}


static mapper_t infer_ua_variant(const uint8_t *rom, size_t size)
{
   static const uint8_t sta0240[] = { 0x8Du, 0x40u, 0x02u };
   static const uint8_t lda0240[] = { 0xADu, 0x40u, 0x02u };
   static const uint8_t lda021fx[] = { 0xBDu, 0x1Fu, 0x02u };
   static const uint8_t bit02c0[] = { 0x2Cu, 0xC0u, 0x02u };
   static const uint8_t sta02c0[] = { 0x8Du, 0xC0u, 0x02u };
   static const uint8_t lda02c0[] = { 0xADu, 0xC0u, 0x02u };
   static const uint8_t bit0fb0[] = { 0x2Cu, 0xB0u, 0x0Fu };
   if (size != 8192u) return MAP_RAW;
   if (memcmp(rom + size - 8u, "UASW", 4u) == 0) return MAP_UASW;
   if (memcmp(rom + size - 8u, "UA\0\0", 4u) == 0) return MAP_UA;
   /* Match current Stella UA inference for historical images. UASW cannot be
      distinguished reliably from UA by access opcodes alone, so only VCSC's
      explicit UASW signature selects the swapped variant automatically. */
   if (count_signature(rom, size, sta0240, sizeof(sta0240)) ||
       count_signature(rom, size, lda0240, sizeof(lda0240)) ||
       count_signature(rom, size, lda021fx, sizeof(lda021fx)) ||
       count_signature(rom, size, bit02c0, sizeof(bit02c0)) ||
       count_signature(rom, size, sta02c0, sizeof(sta02c0)) ||
       count_signature(rom, size, lda02c0, sizeof(lda02c0)) ||
       count_signature(rom, size, bit0fb0, sizeof(bit0fb0)))
      return MAP_UA;
   return MAP_RAW;
}

static int is_probably_0fa0(const uint8_t *rom, size_t size)
{
   static const uint8_t bit0fc0[] = { 0x2Cu, 0xC0u, 0x0Fu };
   static const uint8_t sta0fc0[] = { 0x8Du, 0xC0u, 0x0Fu };
   static const uint8_t lda0fc0[] = { 0xADu, 0xC0u, 0x0Fu };
   static const uint8_t bitefc0[] = { 0x2Cu, 0xC0u, 0xEFu };
   if (size != 8192u) return 0;
   if (memcmp(rom + size - 8u, "0FA0", 4u) == 0) return 1;
   /* Match current Stella's Fotomania/Brazilian detector. */
   return count_signature(rom, size, bit0fc0, sizeof(bit0fc0)) ||
          count_signature(rom, size, sta0fc0, sizeof(sta0fc0)) ||
          count_signature(rom, size, lda0fc0, sizeof(lda0fc0)) ||
          count_signature(rom, size, bitefc0, sizeof(bitefc0));
}


static int has_f8_selector_signature(const uint8_t *rom, size_t size)
{
   static const uint8_t sta1ff9[] = { 0x8Du, 0xF9u, 0x1Fu };
   static const uint8_t stafff9[] = { 0x8Du, 0xF9u, 0xFFu };
   if (size != 8192u) return 0;
   return count_signature(rom, size, sta1ff9, sizeof(sta1ff9)) >= 2 ||
          count_signature(rom, size, stafff9, sizeof(stafff9)) >= 2;
}

static int is_probably_fc(const uint8_t *rom, size_t size)
{
   static const uint8_t signatures[][6] = {
      { 0x8Du, 0xF8u, 0x1Fu, 0x4Au, 0x4Au, 0x8Du }, /* STA $1FF8; LSR; LSR; STA ... */
      { 0x8Du, 0xF8u, 0xFFu, 0x8Du, 0xFCu, 0xFFu }, /* Surf's Up: STA $FFF8; STA $FFFC */
      { 0x8Cu, 0xF9u, 0xFFu, 0xADu, 0xFCu, 0xFFu }  /* 3-D Havoc: STY $FFF9; LDA $FFFC */
   };
   size_t i;
   if (size < 4096u || size > 1048576u || (size % 4096u) != 0u)
      return 0;
   /* VCSC writes its explicit profile signature at $FFF8-$FFFB of the final
    * physical bank.  This safely identifies parameterized FC images beyond
    * the handful of sizes covered by Stella's historical byte signatures. */
   if (memcmp(rom + size - 8u, "FC\0\0", 4u) == 0)
      return 1;
   if (size != 4096u && size != 8192u && size != 16384u && size != 32768u)
      return 0;
   /* Match Stella's FC detector for legacy conventional-size images. */
   for (i = 0; i < sizeof(signatures) / sizeof(signatures[0]); ++i)
      if (count_signature(rom, size, signatures[i], sizeof(signatures[i])))
         return 1;
   return 0;
}

static int is_probably_f0(const uint8_t *rom, size_t size)
{
   static const uint8_t direct_hotspots[][3] = {
      { 0x8Du, 0xF0u, 0x1Fu }, /* STA $1FF0 */
      { 0x8Du, 0xF0u, 0xFFu }, /* STA $FFF0 */
      { 0xADu, 0xF0u, 0x1Fu }, /* LDA $1FF0 */
      { 0xADu, 0xF0u, 0xFFu }, /* LDA $FFF0 */
      { 0x2Cu, 0xF0u, 0x1Fu }, /* BIT $1FF0 */
      { 0x2Cu, 0xF0u, 0xFFu }, /* BIT $FFF0 */
      { 0x0Cu, 0xF0u, 0x1Fu }, /* NOP $1FF0 */
      { 0x0Cu, 0xF0u, 0xFFu }  /* NOP $FFF0 */
   };
   size_t i;
   int hits = 0;
   if (size != 65536u) return 0;
   if (memcmp(rom + size - 8u, "F0\0\0", 4u) == 0) return 1;

   /* Stella uses F0 as its final 64K fallback after rejecting the more
    * distinctive 64K schemes.  VCSC deliberately keeps unsupported 64K
    * layouts conservative/RAW instead of copying that blanket fallback, so
    * historical F0 ROMs need independent positive evidence.  F0 has one
    * exact selector: every access to $1FF0 advances the visible 4K bank.
    * Repeated non-indexed accesses are strong raw-image evidence and, unlike
    * an 8IN1 container split, describe CPU-visible switching. */
   for (i = 0u; i < sizeof(direct_hotspots) / sizeof(direct_hotspots[0]); ++i) {
      hits += count_signature(rom, size, direct_hotspots[i],
                              sizeof(direct_hotspots[i]));
      if (hits >= 2) return 1;
   }
   return 0;
}

static int is_probably_gl(const uint8_t *rom, size_t size)
{
   static const uint8_t signature[3] = { 0xADu, 0xB8u, 0x0Cu }; /* LDA $0CB8 */
   if (size != 4096u && size != 6144u) return 0;
   return count_signature(rom, size < 4096u ? size : 4096u,
                          signature, sizeof(signature)) != 0u;
}

static int is_probably_fe(const uint8_t *rom, size_t size)
{
   static const uint8_t signatures[][5] = {
      { 0x20u, 0x00u, 0xD0u, 0xC6u, 0xC5u }, /* Decathlon */
      { 0x20u, 0xC3u, 0xF8u, 0xA5u, 0x82u }, /* Robot Tank */
      { 0xD0u, 0xFBu, 0x20u, 0x73u, 0xFEu }, /* Space Shuttle NTSC/PAL */
      { 0xD0u, 0xFBu, 0x20u, 0x68u, 0xFEu }, /* Space Shuttle SECAM */
      { 0x20u, 0x00u, 0xF0u, 0x84u, 0xD6u }  /* Thwocker */
   };
   size_t i;
   if (size != 8192u) return 0;
   for (i = 0; i < sizeof(signatures) / sizeof(signatures[0]); ++i)
      if (count_signature(rom, size, signatures[i], sizeof(signatures[i])))
         return 1;
   return 0;
}

/* FE/SCABS monitors stack address $01FE and latches the next data-bus value.
 * For the JSR switching idiom used by released carts, the access to $01FE is
 * the low return-address push and the next bus value is the high byte of the
 * JSR target.  With two released 4K banks, D5 of that byte is sufficient:
 * high-byte ranges $E0-$FF select physical bank 0 and $C0-$DF select bank 1. */
static size_t fe_bank_from_data(uint8_t value)
{
   return (size_t)(((value >> 5) ^ 0x07u) & 0x01u);
}

static size_t fe_jsr_target_bank(uint16_t target)
{
   return fe_bank_from_data((uint8_t)(target >> 8));
}

static mapper_t declared_mapper(const uint8_t *rom, size_t size)
{
   size_t bank_size, bank_count;
   if (size == 8192u && memcmp(rom + size - 8u, "WF8", 4u) == 0)
      return MAP_WF8;
   if (mapper_dimensions(MAP_E7, size, &bank_size, &bank_count) &&
       memcmp(rom + size - 8u, "E7\0", 4u) == 0)
      return MAP_E7;
   if (size == 32768u && memcmp(rom + size - 8u, "OMNI", 4u) == 0)
      return MAP_OMNI;
   if (size >= 1024u &&
       memcmp(rom + size - 8u, "3E+\0", 4u) == 0 &&
       mapper_dimensions(MAP_3EPLUS, size, &bank_size, &bank_count))
      return MAP_3EPLUS;
   /* The 3EX format identifies itself with two Stella marker strings.
    * The tail's RAM count is runtime metadata, not a signature. */
   if (is_probably_3ex(rom, size)) return MAP_3EX;
   return signed_large_4k_mapper(rom, size);
}

static mapper_t infer_mapper(const uint8_t *rom, size_t size,
                             size_t *bank_size, size_t *bank_count)
{
   mapper_t mapper = declared_mapper(rom, size);
   if (mapper != MAP_RAW) {
      (void)mapper_dimensions(mapper, size, bank_size, bank_count);
      return mapper;
   }
   if (size >= 8448u && (size % 8448u) == 0u) {
      mapper = MAP_AR;
      (void)mapper_dimensions(mapper, size, bank_size, bank_count);
      return mapper;
   }
   switch (size) {
   case 1024u: mapper = MAP_1K; break;
   case 2048u: mapper = is_probably_cv(rom, size) ? MAP_CV : MAP_2K; break;
   case 4096u: mapper = is_probably_cv(rom, size) ? MAP_CV :
                         (is_doubled_2k_dump(rom, size) ? MAP_2K :
                         (is_probably_fc(rom, size) ? MAP_FC :
                         (is_probably_gl(rom, size) ? MAP_GL : MAP_4K))); break;
   case 6144u: mapper = is_probably_gl(rom, size) ? MAP_GL : MAP_RAW; break;
   case 8192u:
      if (is_doubled_4k_dump(rom, size)) { mapper = MAP_4K; break; }
      mapper = is_probably_e0(rom, size) ? MAP_E0 : MAP_RAW;
      if (mapper == MAP_RAW) mapper = is_probably_3e(rom, size) ? MAP_3E : MAP_RAW;
      if (mapper == MAP_RAW) mapper = is_probably_3f(rom, size) ? MAP_3F : MAP_RAW;
      if (mapper == MAP_RAW) mapper = infer_ua_variant(rom, size);
      if (mapper == MAP_RAW) mapper = is_probably_0fa0(rom, size) ? MAP_0FA0 : MAP_RAW;
      if (mapper == MAP_RAW && is_probably_fe(rom, size) &&
          !has_f8_selector_signature(rom, size)) mapper = MAP_FE;
      if (mapper == MAP_RAW) mapper = is_probably_0840(rom, size) ? MAP_0840 : MAP_RAW;
      if (mapper == MAP_RAW) mapper = is_probably_e7(rom, size) ? MAP_E7 : MAP_RAW;
      if (mapper == MAP_RAW) mapper = is_probably_wd(rom, size) ? MAP_WD : MAP_RAW;
      if (mapper == MAP_RAW) mapper = is_probably_fc(rom, size) ? MAP_FC : MAP_F8;
      break;
   case 12288u: mapper = is_probably_e7(rom, size) ? MAP_E7 : MAP_FA; break;
   case 24576u: case 28672u: mapper = MAP_FA2; break;
   case 16384u: mapper = is_probably_cm(rom, size) ? MAP_CM :
                         (is_probably_e7(rom, size) ? MAP_E7 :
                         (is_probably_fc(rom, size) ? MAP_FC :
                         (is_probably_3e(rom, size) ? MAP_3E :
                         (is_probably_jane(rom, size) ? MAP_JANE : MAP_F6)))); break;
   case 32768u: mapper = is_probably_3e(rom, size) ? MAP_3E :
                         (is_probably_3f(rom, size) ? MAP_3F :
                         (is_probably_fc(rom, size) ? MAP_FC : MAP_F4)); break;
   case 10240u: case 10495u: mapper = MAP_DPC; break;
   case 8195u: mapper = MAP_WDSW; break;
   case 65536u: mapper = is_probably_f0(rom, size) ? MAP_F0 :
                         (is_probably_3e(rom, size) ? MAP_3E :
                         (is_probably_3f(rom, size) ? MAP_3F :
                         (is_probably_fc(rom, size) ? MAP_FC : MAP_RAW))); break;
   default: mapper = is_probably_3e(rom, size) ? MAP_3E :
                    (is_probably_3f(rom, size) ? MAP_3F :
                    (is_probably_fc(rom, size) ? MAP_FC : MAP_RAW)); break;
   }
   if (mapper == MAP_2K && is_doubled_2k_dump(rom, size)) {
      *bank_size = 2048u;
      *bank_count = 1u;
   }
   else if (mapper == MAP_4K && is_doubled_4k_dump(rom, size)) {
      *bank_size = 4096u;
      *bank_count = 1u;
   }
   else
      (void)mapper_dimensions(mapper, size, bank_size, bank_count);
   return mapper;
}

static const char *mapper_name(mapper_t mapper)
{
   size_t large = large_4k_index(mapper);
   if (large < LARGE_4K_COUNT) return large_4k_mappers[large].name;
   switch (mapper) {
   case MAP_1K: return "unbanked 1K";
   case MAP_2K: return "unbanked 2K";
   case MAP_4K: return "unbanked 4K";
   case MAP_F8: return "F8";
   case MAP_F6: return "F6";
   case MAP_F4: return "F4";
   case MAP_FA: return "FA";
   case MAP_FA2: return "FA2";
   case MAP_DPC: return "DPC";
   case MAP_WD: return "WD";
   case MAP_WDSW: return "WDSW";
   case MAP_FC: return "FC";
   case MAP_F0: return "F0";
   case MAP_WF8: return "WF8";
   case MAP_GL: return "GL";
   case MAP_CM: return "CM";
   case MAP_E0: return "E0";
   case MAP_E7: return "E7";
   case MAP_3F: return "3F";
   case MAP_3E: return "3E";
   case MAP_3EX: return "3EX";
   case MAP_3EPLUS: return "3E+";
   case MAP_CV: return "CV";
   case MAP_JANE: return "JANE";
   case MAP_0840: return "0840";
   case MAP_UA: return "UA";
   case MAP_UASW: return "UASW";
   case MAP_0FA0: return "0FA0";
   case MAP_FE: return "FE";
   case MAP_AR: return "AR";
   case MAP_OMNI: return "OMNI";
   case MAP_RAW: return "unknown/raw";
   default: break;
   }
   return "unknown/raw";
}


static uint8_t ar_checksum8(const uint8_t *p, size_t n)
{
   unsigned sum = 0u;
   size_t i;
   for (i = 0; i < n; ++i) sum += p[i];
   return (uint8_t)sum;
}

static int ar_runtime_ram_offset(const ar_load_t *load, uint16_t address,
                                 size_t *ram_off)
{
   static const uint8_t lower_bank[8] = { 2, 0, 2, 0, 2, 1, 2, 1 };
   static const uint8_t upper_bank[8] = { 3, 3, 0, 2, 3, 3, 1, 2 };
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   unsigned cfg, bank;
   if ((bus & 0x1000u) == 0u) return 0;
   cfg = (unsigned)((load->control >> 2) & 7u);
   bank = (bus & 0x0800u) ? upper_bank[cfg] : lower_bank[cfg];
   if (bank >= AR_RAM_BANKS) return 0; /* Supercharger BIOS ROM window. */
   *ram_off = (size_t)bank * AR_RAM_BANK_SIZE + (size_t)(bus & 0x07ffu);
   return 1;
}

static int ar_fetch_byte(const ar_load_t *load, uint16_t address,
                         uint8_t *value, uint32_t *source)
{
   size_t off;
   if (!ar_runtime_ram_offset(load, address, &off) || !load->known[off])
      return 0;
   *value = load->ram[off];
   if (source) *source = load->source[off];
   return 1;
}

static uint16_t ar_canonical_address(uint16_t address)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   if ((bus & 0x1000u) == 0u) return address;
   return (uint16_t)(0xf000u | (bus & 0x0fffu));
}

static int ar_trace_load(ar_load_t *load)
{
   uint16_t queue[AR_WINDOW_SIZE];
   uint8_t queued[AR_WINDOW_SIZE];
   size_t qhead = 0u, qtail = 0u;
   uint16_t start = ar_canonical_address(load->start);
   size_t dummy;
   memset(queued, 0, sizeof(queued));
   if (!ar_runtime_ram_offset(load, start, &dummy)) return 1;
   queue[qtail++] = start;
   queued[start & 0x0fffu] = 1u;

   while (qhead < qtail) {
      uint16_t pc = queue[qhead++];
      size_t slot = (size_t)(pc & 0x0fffu);
      uint8_t bytes[3] = { 0, 0, 0 };
      uint8_t opcode;
      address_mode_t mode;
      flow_kind_t flow;
      unsigned len, j;
      uint16_t operand = 0u;
      int valid = 1;
      if (load->exec_start[slot]) continue;
      if (!ar_fetch_byte(load, pc, &opcode, NULL)) continue;
      mode = (address_mode_t)opcode_modes[opcode];
      len = instruction_length(mode);
      if (len == 0u || len > 3u) continue;
      for (j = 0u; j < len; ++j) {
         if (!ar_fetch_byte(load, (uint16_t)(pc + j), &bytes[j], NULL)) {
            valid = 0;
            break;
         }
      }
      if (!valid) continue;
      load->exec_start[slot] = 1u;
      load->exec_len[slot] = (uint8_t)len;
      ++load->instruction_count;
      if (opcode_is_cpu_halt(opcode)) continue;
      if (len >= 2u) operand = bytes[1];
      if (len >= 3u) operand |= (uint16_t)bytes[2] << 8;
      flow = instruction_flow(opcode);

#define AR_ENQUEUE(addr_) do { \
         uint16_t _a = ar_canonical_address((uint16_t)(addr_)); \
         size_t _off; \
         size_t _slot = (size_t)(_a & 0x0fffu); \
         if (qtail < AR_WINDOW_SIZE && !queued[_slot] && \
             ar_runtime_ram_offset(load, _a, &_off) && load->known[_off]) { \
            queued[_slot] = 1u; queue[qtail++] = _a; \
         } \
      } while (0)

      if (flow == FLOW_BRANCH) {
         int8_t disp = (int8_t)bytes[1];
         AR_ENQUEUE((uint16_t)(pc + 2u));
         AR_ENQUEUE((uint16_t)(pc + 2u + disp));
      }
      else if (flow == FLOW_JSR) {
         AR_ENQUEUE((uint16_t)(pc + len));
         AR_ENQUEUE(operand);
      }
      else if (flow == FLOW_JMP_ABSOLUTE) {
         AR_ENQUEUE(operand);
      }
      else if (flow == FLOW_NEXT) {
         /* Any direct access to $xFF8 changes the Supercharger mapping using
          * the address-bus data-hold latch.  Without a proven latch value the
          * safe choice is to stop this fixed-configuration path rather than
          * decode the fallthrough under a fabricated mapping. */
         if (mode == AM_ABSOLUTE && ((operand & 0x1fffu) == 0x1ff8u)) {
            /* mapping becomes unknown */
         }
         else {
            AR_ENQUEUE((uint16_t)(pc + len));
         }
      }
#undef AR_ENQUEUE
   }
   return 1;
}

static int ar_init_loads(analysis_t *a)
{
   size_t i, j, k;
   if (a->rom_size < AR_LOAD_SIZE || (a->rom_size % AR_LOAD_SIZE) != 0u)
      return 0;
   a->ar_load_count = a->rom_size / AR_LOAD_SIZE;
   a->ar_loads = (ar_load_t *)calloc(a->ar_load_count, sizeof(*a->ar_loads));
   if (!a->ar_loads) return 0;

   for (i = 0u; i < a->ar_load_count; ++i) {
      ar_load_t *load = &a->ar_loads[i];
      size_t base = i * AR_LOAD_SIZE;
      const uint8_t *header = a->rom + base + AR_DATA_SIZE;
      size_t pages = header[3] > 24u ? 24u : header[3];
      load->file_offset = base;
      load->start = (uint16_t)(header[0] | ((uint16_t)header[1] << 8));
      load->control = header[2];
      load->page_count = header[3];
      load->load_id = header[5];
      load->header_checksum_ok = ar_checksum8(header, 8u) == 0x55u;
      load->page_checksums_ok = 1;
      load->ram = (uint8_t *)calloc(AR_RAM_SIZE, 1);
      load->known = (uint8_t *)calloc(AR_RAM_SIZE, 1);
      load->source = (uint32_t *)malloc(AR_RAM_SIZE * sizeof(*load->source));
      load->exec_start = (uint8_t *)calloc(AR_WINDOW_SIZE, 1);
      load->exec_len = (uint8_t *)calloc(AR_WINDOW_SIZE, 1);
      if (!load->ram || !load->known || !load->source ||
          !load->exec_start || !load->exec_len) return 0;
      for (k = 0u; k < AR_RAM_SIZE; ++k) load->source[k] = AR_NO_SOURCE;

      /* A load-id 0 is an initial load after reset.  Nonzero multi-loads
       * overlay the current 6K RAM image, so inherit the preceding block's
       * reconstructed state when one exists. */
      if (i != 0u && load->load_id != 0u) {
         const ar_load_t *prev = &a->ar_loads[i - 1u];
         memcpy(load->ram, prev->ram, AR_RAM_SIZE);
         memcpy(load->known, prev->known, AR_RAM_SIZE);
         memcpy(load->source, prev->source, AR_RAM_SIZE * sizeof(*load->source));
      }
      else {
         memset(load->known, 1, AR_RAM_SIZE); /* Supercharger reset clears RAM. */
      }

      for (j = 0u; j < pages; ++j) {
         uint8_t map = header[16u + j];
         unsigned bank = map & 3u;
         unsigned page = (map >> 2) & 7u;
         const uint8_t *src = a->rom + base + j * 256u;
         uint8_t sum = (uint8_t)(ar_checksum8(src, 256u) + map + header[64u + j]);
         if (sum != 0x55u) load->page_checksums_ok = 0;
         if (bank >= AR_RAM_BANKS) continue;
         for (k = 0u; k < 256u; ++k) {
            size_t roff = (size_t)bank * AR_RAM_BANK_SIZE +
                          (size_t)page * 256u + k;
            load->ram[roff] = src[k];
            load->known[roff] = 1u;
            load->source[roff] = (uint32_t)(base + j * 256u + k);
         }
      }
      if (!ar_trace_load(load)) return 0;
      a->ar_instruction_count += load->instruction_count;
   }
   return 1;
}

/* Wickstead Design / Pursuit of the Pink Panther mapper.  Each configuration
 * maps four independently selected 1K ROM banks into $1000-$1FFF.  Stella calls
 * the corrected 8192-byte layout WD and the historical 8195-byte preservation
 * layout WDSW.  WDSW reverses physical 1K chunks 2/3 and carries three trailing
 * non-emulated bytes; keep file offsets unchanged for exact reconstruction but
 * translate logical bank numbers while analyzing runtime mappings. */
static const uint8_t wd_bank_org[8][4] = {
   { 0, 0, 1, 3 }, { 0, 1, 2, 3 }, { 4, 5, 6, 7 }, { 7, 4, 2, 3 },
   { 0, 0, 6, 7 }, { 0, 1, 7, 6 }, { 2, 3, 4, 5 }, { 6, 0, 5, 1 }
};

static size_t wd_logical_to_physical(const analysis_t *a, size_t logical)
{
   if (a->wd_bad_dump) {
      if (logical == 2u) return 3u;
      if (logical == 3u) return 2u;
   }
   return logical;
}

static size_t wd_physical_to_logical(const analysis_t *a, size_t physical)
{
   /* The historical bad dump swap is its own inverse. */
   return wd_logical_to_physical(a, physical);
}

static uint16_t wd_preferred_origin(const analysis_t *a, size_t physical)
{
   size_t logical = wd_physical_to_logical(a, physical);
   unsigned config, segment;
   for (config = 0; config < 8u; ++config) {
      for (segment = 0; segment < 4u; ++segment) {
         if (wd_bank_org[config][segment] == logical)
            return (uint16_t)(0xf000u + segment * 0x0400u);
      }
   }
   return 0xf000u;
}

static int wd_map_address(const analysis_t *a, uint8_t config,
                          uint16_t address, size_t *bank, size_t *off)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   unsigned segment;
   size_t logical;
   if (!mapper_is_wd_family(a->mapper) || bus < 0x1000u) return 0;
   if (bus < 0x1080u) return 0; /* 64-byte RAM read/write ports occupy $1000-$107F. */
   segment = (unsigned)((bus - 0x1000u) >> 10);
   if (segment >= 4u) return 0;
   logical = wd_bank_org[config & 7u][segment];
   *bank = wd_logical_to_physical(a, logical);
   *off = (size_t)(bus & 0x03ffu);
   return *bank < a->bank_count;
}

static int wd_hotspot_config(uint16_t address, uint8_t *config)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   if (bus >= 0x1000u) return 0;
   if ((bus & 0x00ffu) < 0x30u || (bus & 0x00ffu) > 0x3fu) return 0;
   *config = (uint8_t)(bus & 7u);
   return 1;
}

#define E0_RESET_CONFIG ((uint16_t)(4u | (5u << 3) | (6u << 6)))
#define THREEF_CONFIG_UNKNOWN ((uint16_t)0xffffu)
#define THREEE_CONFIG_RAM_FLAG ((uint16_t)0x8000u)
#define THREEE_RAM_BANK_COUNT 32u
#define THREEEPLUS_RAM_FLAG 0x40u
#define THREEEPLUS_RESET_CONFIG ((mapper_config_t)THREEEPLUS_RAM_FLAG)
#define THREEEPLUS_UNKNOWN_CONFIG UINT32_MAX

static int mapper_is_three_family(mapper_t mapper)
{
   return mapper == MAP_3F || mapper == MAP_3E || mapper == MAP_3EX || mapper == MAP_3EPLUS;
}

static int mapper_has_threee_lower_ram(mapper_t mapper)
{
   return mapper == MAP_3E || mapper == MAP_3EX;
}

static unsigned threee_ram_bank_count(const analysis_t *a)
{
   return a->mapper == MAP_3EX ? (unsigned)a->rom[a->rom_size - 6u] + 1u
                             : THREEE_RAM_BANK_COUNT;
}

/* Each independently selected 1K window uses one byte of configuration:
 * six physical-bank bits, a RAM bit, and $FF for an unproven selection. */
static unsigned threeeplus_slot(uint16_t address)
{
   return (unsigned)((address & 0x0c00u) >> 10);
}

static unsigned threeeplus_selection(mapper_config_t config, uint16_t address)
{
   return (unsigned)((config >> (threeeplus_slot(address) * 8u)) & 0xffu);
}

static mapper_config_t threeeplus_select(mapper_config_t config, unsigned segment,
                                          unsigned selection)
{
   unsigned shift = segment * 8u;
   return (config & ~(UINT32_C(0xff) << shift)) | ((mapper_config_t)selection << shift);
}

static mapper_config_t three_seed_config(const analysis_t *a, size_t bank, uint16_t pc)
{
   if (a->mapper == MAP_3EPLUS)
      return threeeplus_select(THREEEPLUS_UNKNOWN_CONFIG, threeeplus_slot(pc), (unsigned)bank);
   return (pc & 0x1fffu) < 0x1800u ? (mapper_config_t)bank : 0u;
}

static int threee_config_is_ram(uint16_t config)
{
   return config != THREEF_CONFIG_UNKNOWN &&
          (config & THREEE_CONFIG_RAM_FLAG) != 0u;
}

static uint16_t threee_ram_config(const analysis_t *a, uint8_t value)
{
   return (uint16_t)(THREEE_CONFIG_RAM_FLAG |
                     (uint16_t)(value % threee_ram_bank_count(a)));
}

static unsigned e0_config_bank(uint16_t config, unsigned segment)
{
   if (segment >= 3u) return 7u;
   return (unsigned)((config >> (segment * 3u)) & 7u);
}

static uint16_t e0_config_select(uint16_t config, unsigned segment,
                                 unsigned bank)
{
   uint16_t shift;
   uint16_t mask;
   if (segment >= 3u) return config;
   shift = (uint16_t)(segment * 3u);
   mask = (uint16_t)(7u << shift);
   return (uint16_t)((config & (uint16_t)~mask) |
                     (uint16_t)((bank & 7u) << shift));
}

static int e0_map_address(const analysis_t *a, uint16_t config,
                          uint16_t address, size_t *bank, size_t *off)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   unsigned segment;
   if (a->mapper != MAP_E0 || bus < 0x1000u) return 0;
   segment = (unsigned)((bus - 0x1000u) >> 10);
   if (segment >= 4u) return 0;
   *bank = (size_t)e0_config_bank(config, segment);
   *off = (size_t)(bus & 0x03ffu);
   return *bank < a->bank_count;
}

static int e0_selector_config(uint16_t address, uint16_t old_config,
                              uint16_t *new_config)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   unsigned segment;
   if (bus < 0x1fe0u || bus > 0x1ff7u) return 0;
   segment = (unsigned)((bus - 0x1fe0u) >> 3);
   if (segment >= 3u) return 0;
   *new_config = e0_config_select(old_config, segment, bus & 7u);
   return 1;
}

static uint16_t e0_seed_config(size_t bank, uint16_t pc)
{
   uint16_t bus = (uint16_t)(pc & 0x1fffu);
   unsigned segment;
   uint16_t config = E0_RESET_CONFIG;
   if (bus < 0x1000u) return config;
   segment = (unsigned)((bus - 0x1000u) >> 10);
   if (segment < 3u) return e0_config_select(config, segment, (unsigned)bank);
   return config;
}

#define GL_RESET_CONFIG ((mapper_config_t)0u)
#define GL_SLOT_BITS 5u
#define GL_SLOT_SELECT_MASK 0x0fu
#define GL_SLOT_WRITE_FLAG 0x10u
#define GL_PROM_FLAG ((mapper_config_t)1u << 20)

static unsigned gl_config_bank(mapper_config_t config, unsigned segment)
{
   if (segment >= 4u) return 0u;
   return (unsigned)((config >> (segment * GL_SLOT_BITS)) & GL_SLOT_SELECT_MASK);
}

static mapper_config_t gl_config_select(mapper_config_t config, unsigned segment,
                                        unsigned selection, int write_mode)
{
   unsigned shift;
   mapper_config_t mask, slot;
   if (segment >= 4u) return config;
   shift = segment * GL_SLOT_BITS;
   mask = (mapper_config_t)0x1fu << shift;
   slot = (mapper_config_t)(selection & GL_SLOT_SELECT_MASK);
   /* Bit 5 is meaningful only for RAM banks.  Canonicalize ROM selections so
    * selector addresses that differ only in that don't create fake contexts. */
   if (selection >= 4u && write_mode) slot |= GL_SLOT_WRITE_FLAG;
   return (config & ~mask) | (slot << shift);
}

static int gl_config_prom_enabled(mapper_config_t config)
{
   return (config & GL_PROM_FLAG) != 0u;
}

static mapper_config_t gl_config_set_prom(mapper_config_t config, int enabled)
{
   return enabled ? (config | GL_PROM_FLAG) : (config & ~GL_PROM_FLAG);
}

/* GameLine presents four independently selected 1K cartridge windows.
 * Selections 0..3 are the four physical ROM banks; 4..15 are cartridge RAM
 * banks and therefore have no physical ROM byte to classify.  PROM enable
 * overlays $1FC0-$1FDF, so that region is likewise not physical cartridge ROM
 * while the control latch is active. */
static int gl_map_address(const analysis_t *a, mapper_config_t config,
                          uint16_t address, size_t *bank, size_t *off)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   unsigned segment, selection;
   if (a->mapper != MAP_GL || bus < 0x1000u) return 0;
   if (gl_config_prom_enabled(config) && bus >= 0x1fc0u && bus <= 0x1fdfu)
      return 0;
   segment = (unsigned)((bus - 0x1000u) >> 10);
   if (segment >= 4u) return 0;
   selection = gl_config_bank(config, segment);
   if (selection >= 4u) return 0;
   *bank = (size_t)selection;
   *off = (size_t)(bus & 0x03ffu);
   return *bank < a->bank_count;
}

/* GameLine owns reads at these console mirror addresses and snoops the
 * address to change a later cartridge segment mapping.  The returned byte is
 * not a ROM byte and is not reliable RIOT/TIA data; keep it abstract.  Bit 5
 * selects RAM write direction.  Stella does not enforce that direction for
 * known ROMs, so we retain it in mapper context/provenance without using it to
 * reject otherwise executable RAM accesses. */
static int gl_selector_config(uint16_t address, mapper_config_t old_config,
                              mapper_config_t *new_config, unsigned *segment_out,
                              unsigned *selection_out, int *write_mode_out)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   unsigned segment, selection;
   int write_mode;
   switch (bus & 0x1f80u) {
   case 0x0480u: segment = 0u; break;
   case 0x0580u: segment = 1u; break;
   case 0x0880u: segment = 2u; break;
   case 0x0980u: segment = 3u; break;
   default: return 0;
   }
   selection = (unsigned)(bus & 0x0fu);
   write_mode = selection >= 4u && (bus & 0x20u) != 0u;
   if (new_config)
      *new_config = gl_config_select(old_config, segment, selection, write_mode);
   if (segment_out) *segment_out = segment;
   if (selection_out) *selection_out = selection;
   if (write_mode_out) *write_mode_out = write_mode;
   return 1;
}

/* $0C80-$0CFF is the only low-page control behavior that changes the visible
 * cartridge address space: bits 4 and 5 both set enable the 32-byte PROM at
 * $1FC0-$1FDF; every other address in that page disables it.  Other modem
 * pages remain intercepted/unknown and deliberately have no invented state. */
static int gl_control_config(uint16_t address, mapper_config_t old_config,
                             mapper_config_t *new_config, int *prom_enabled_out)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   int enabled;
   if ((bus & 0x1f80u) != 0x0c80u) return 0;
   enabled = (bus & 0x30u) == 0x30u;
   if (new_config) *new_config = gl_config_set_prom(old_config, enabled);
   if (prom_enabled_out) *prom_enabled_out = enabled;
   return 1;
}

static int gl_intercepted_read(uint16_t address)
{
   uint16_t page = (uint16_t)(address & 0x1f80u);
   return page == 0x0480u || page == 0x0580u || page == 0x0680u ||
          page == 0x0880u || page == 0x0980u ||
          page == 0x0c80u || page == 0x0d80u;
}

static mapper_config_t gl_seed_config(size_t bank, uint16_t pc)
{
   uint16_t bus = (uint16_t)(pc & 0x1fffu);
   mapper_config_t config = GL_RESET_CONFIG;
   unsigned segment;
   if (bus < 0x1000u || bank >= 4u) return config;
   segment = (unsigned)((bus - 0x1000u) >> 10);
   return gl_config_select(config, segment, (unsigned)bank, 0);
}

static int gl_ram_port(mapper_config_t config, uint16_t address)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   unsigned segment;
   if (bus < 0x1000u) return 0;
   segment = (unsigned)((bus - 0x1000u) >> 10);
   return segment < 4u && gl_config_bank(config, segment) >= 4u;
}

/* CompuMate's SWCHA latch may be only partly known: input bits can remain
 * unknown while software masks/sets the bank and RAM-control bits exactly.
 * Keep the byte value in bits 0..7 and a per-bit known mask in bits 8..15. */
#define CM_CONFIG_VALUE_MASK ((mapper_config_t)0x00ffu)
#define CM_CONFIG_KNOWN_SHIFT 8u
#define CM_RESET_CONFIG ((mapper_config_t)0xffffu)
#define CM_CONFIG_UNKNOWN ((mapper_config_t)0x0000u)

static mapper_config_t cm_config_make(uint8_t value, uint8_t known_mask)
{
   return (mapper_config_t)value | ((mapper_config_t)known_mask << CM_CONFIG_KNOWN_SHIFT);
}

static uint8_t cm_config_value(mapper_config_t config)
{
   return (uint8_t)(config & CM_CONFIG_VALUE_MASK);
}

static uint8_t cm_config_mask(mapper_config_t config)
{
   return (uint8_t)((config >> CM_CONFIG_KNOWN_SHIFT) & 0xffu);
}

static int cm_config_bits_known(mapper_config_t config, uint8_t bits)
{
   return (cm_config_mask(config) & bits) == bits;
}

static int cm_ram_enabled(mapper_config_t config)
{
   return cm_config_bits_known(config, 0x10u) &&
          (cm_config_value(config) & 0x10u) == 0u;
}

static int cm_ram_write_enabled(mapper_config_t config)
{
   return cm_config_bits_known(config, 0x30u) &&
          (cm_config_value(config) & 0x30u) == 0x20u;
}

/* CompuMate's controller-port latch selects one of four complete 4K ROM
 * banks with SWCHA D1:D0.  SWCHA D4 overlays the upper 2K with cartridge RAM;
 * the lower 2K remains ROM in every mode. */
static int cm_map_address(const analysis_t *a, mapper_config_t config,
                          uint16_t address, size_t *bank, size_t *off)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   if (a->mapper != MAP_CM || bus < 0x1000u ||
       !cm_config_bits_known(config, 0x03u))
      return 0;
   if (bus >= 0x1800u) {
      /* If D4 is unknown, this address may be RAM and cannot be claimed as a
       * definite ROM fetch.  If D4 is known low, it definitely is RAM. */
      if (!cm_config_bits_known(config, 0x10u) || cm_ram_enabled(config)) return 0;
   }
   *bank = (size_t)(cm_config_value(config) & 0x03u);
   *off = (size_t)(bus & 0x0fffu);
   return *bank < a->bank_count;
}

/* RIOT mirrors SWCHA through the A7/A9-selected I/O space.  The cartridge
 * observes the same Port-A write that RIOT sees, so normalize the mirrors the
 * same way as riot_symbol(). */
static int cm_swcha_address(uint16_t address)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   unsigned reg;
   if ((bus & 0x0280u) != 0x0280u) return 0;
   reg = bus & 0x001fu;
   return (reg & 0x04u) == 0u && (reg & 0x03u) == 0u;
}


#define E7_LOWER_MASK 0x000fu
#define E7_RAM_SHIFT 4u
#define E7_RAM_MASK 0x0030u

static uint16_t e7_config_make(unsigned lower, unsigned ram)
{
   return (uint16_t)((lower & E7_LOWER_MASK) | ((ram & 3u) << E7_RAM_SHIFT));
}

static unsigned e7_config_lower(uint16_t config)
{
   return (unsigned)(config & E7_LOWER_MASK);
}

static unsigned e7_config_ram(uint16_t config)
{
   return (unsigned)((config & E7_RAM_MASK) >> E7_RAM_SHIFT);
}

static int e7_lower_is_ram(const analysis_t *a, uint16_t config)
{
   return a->bank_count != 0u && e7_config_lower(config) == a->bank_count - 1u;
}

static int e7_map_address(const analysis_t *a, uint16_t config,
                          uint16_t address, size_t *bank, size_t *off)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   unsigned lower;
   if (a->mapper != MAP_E7 || bus < 0x1000u || a->bank_count < 4u) return 0;
   if (bus < 0x1800u) {
      if (e7_lower_is_ram(a, config)) return 0;
      lower = e7_config_lower(config);
      if (lower >= a->bank_count - 1u) return 0;
      *bank = lower;
      *off = (size_t)(bus & 0x07ffu);
      return 1;
   }
   if (bus < 0x1a00u) return 0; /* fixed 256-byte split RAM window */
   *bank = a->bank_count - 1u;
   *off = (size_t)(bus & 0x07ffu);
   return 1;
}

static int e7_selector_config(const analysis_t *a, uint16_t address,
                              uint16_t old_config, uint16_t *new_config,
                              int *specific)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   unsigned lower = e7_config_lower(old_config);
   unsigned ram = e7_config_ram(old_config);
   *specific = 0;
   if (bus >= 0x1fe8u && bus <= 0x1febu) {
      ram = (unsigned)(bus & 3u);
      /* On 8K E7 these addresses are also valid E0 selectors.  They are
       * mapper activity, but not family-specific execution evidence. */
      *specific = a->bank_count != 4u;
      *new_config = e7_config_make(lower, ram);
      return 1;
   }
   if (a->bank_count == 4u) {
      if (bus < 0x1fe4u || bus > 0x1fe7u) return 0;
      lower = (unsigned)(bus & 3u);
   }
   else if (a->bank_count == 6u) {
      static const uint8_t banks[8] = { 0, 1, 0, 1, 2, 3, 4, 5 };
      if (bus < 0x1fe0u || bus > 0x1fe7u) return 0;
      lower = banks[bus & 7u];
   }
   else if (a->bank_count == 8u) {
      if (bus < 0x1fe0u || bus > 0x1fe7u) return 0;
      lower = (unsigned)(bus & 7u);
   }
   else return 0;
   if (lower == a->bank_count - 1u && a->bank_count != 4u)
      *specific = 1; /* $1FE7 selects 1K RAM; 8K case overlaps E0 */
   *new_config = e7_config_make(lower, ram);
   return 1;
}

static int e7_ram_port(const analysis_t *a, uint16_t config, uint16_t address)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   if (a->mapper != MAP_E7) return 0;
   if (bus >= 0x1800u && bus < 0x1a00u) return 1;
   return e7_lower_is_ram(a, config) && bus >= 0x1000u && bus < 0x1800u;
}

static uint16_t e7_seed_config(size_t bank, uint16_t pc, size_t bank_count)
{
   uint16_t bus = (uint16_t)(pc & 0x1fffu);
   if (bus >= 0x1000u && bus < 0x1800u && bank < bank_count)
      return e7_config_make((unsigned)bank, 0u);
   return e7_config_make(0u, 0u);
}


static int threef_map_address(const analysis_t *a, mapper_config_t selected_bank,
                              uint16_t address, size_t *bank, size_t *off)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   if (!mapper_is_three_family(a->mapper) || bus < 0x1000u ||
       a->bank_count == 0u) return 0;
   if (a->mapper == MAP_3EPLUS) {
      unsigned selection = threeeplus_selection(selected_bank, bus);
      if (selection >= THREEEPLUS_RAM_FLAG || selection >= a->bank_count) return 0;
      *bank = selection;
      *off = bus & 0x03ffu;
      return 1;
   }
   if (bus < 0x1800u) {
      if (selected_bank == THREEF_CONFIG_UNKNOWN) return 0;
      /* 3E can replace the switchable 2K ROM window with one 1K RAM bank.
       * Neither RAM alias maps to bytes in the cartridge image, so there is no
       * physical ROM bank to return while RAM is selected. */
      if (mapper_has_threee_lower_ram(a->mapper) && threee_config_is_ram(selected_bank)) return 0;
      *bank = (size_t)(selected_bank % a->bank_count);
   }
   else
      *bank = a->bank_count - 1u;
   *off = (size_t)(bus & 0x07ffu);
   return *bank < a->bank_count;
}

static int threee_ram_port(uint16_t config, uint16_t address)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   return threee_config_is_ram(config) && bus >= 0x1000u && bus < 0x1800u;
}

static int origin_candidate_valid(uint16_t origin, size_t bank_size)
{
   if (!is_cart_address(origin)) return 0;
   if (bank_size == 4096u) return (origin & 0x0fffu) == 0;
   if (bank_size == 2048u) return (origin & 0x07ffu) == 0;
   if (bank_size == 1024u) return (origin & 0x03ffu) == 0;
   return 0;
}

static uint16_t origin_from_target(uint16_t target, size_t bank_size)
{
   uint16_t mask = (uint16_t)(bank_size - 1u);
   return (uint16_t)(target & (uint16_t)~mask);
}

static uint16_t read_word(const uint8_t *p)
{
   return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static int origin_index(uint16_t origin, size_t bank_size)
{
   if (bank_size == 4096u) return (int)(origin >> 12);
   if (bank_size == 2048u) return (int)(origin >> 11);
   if (bank_size == 1024u) return (int)(origin >> 10);
   return -1;
}

static uint16_t infer_bank_origin(const uint8_t *data, size_t size,
                                  size_t bank_size, int *score_out,
                                  int *reset_evidence)
{
   int scores[64];
   size_t i;
   int best_score = -1;
   uint16_t best = bank_size == 2048u ? 0xf800u :
                   (bank_size == 1024u ? 0xfc00u : 0xf000u);
   memset(scores, 0, sizeof(scores));
   *reset_evidence = 0;

   if (size >= 6u) {
      static const int weights[3] = { 12, 48, 12 };
      unsigned v;
      for (v = 0; v < 3; ++v) {
         uint16_t target = read_word(data + size - 6u + (size_t)v * 2u);
         if (is_cart_address(target)) {
            uint16_t origin = origin_from_target(target, bank_size);
            int idx = origin_index(origin, bank_size);
            if (idx >= 0 && idx < (int)(sizeof(scores)/sizeof(scores[0])) &&
                origin_candidate_valid(origin, bank_size)) {
               size_t off = (size_t)(target & (uint16_t)(bank_size - 1u));
               scores[idx] += weights[v];
               if (off < size && data[off] != 0x00u && data[off] != 0xffu)
                  scores[idx] += 4;
               if (v == 1) *reset_evidence = 1;
            }
         }
      }
   }

   for (i = 0; i + 2u < size; ++i) {
      if (data[i] == 0x4cu || data[i] == 0x20u) {
         uint16_t target = read_word(data + i + 1u);
         if (is_cart_address(target)) {
            uint16_t origin = origin_from_target(target, bank_size);
            int idx = origin_index(origin, bank_size);
            if (idx >= 0 && idx < (int)(sizeof(scores)/sizeof(scores[0])) &&
                origin_candidate_valid(origin, bank_size)) {
               size_t off = (size_t)(target & (uint16_t)(bank_size - 1u));
               scores[idx] += data[i] == 0x4cu ? 3 : 2;
               if (off < size && data[off] != 0x00u && data[off] != 0xffu)
                  scores[idx] += 1;
            }
         }
      }
   }

   for (i = 0; i < sizeof(scores)/sizeof(scores[0]); ++i) {
      uint16_t origin = bank_size == 4096u
         ? (uint16_t)(i << 12)
         : (bank_size == 2048u ? (uint16_t)(i << 11)
                               : (uint16_t)(i << 10));
      if (!origin_candidate_valid(origin, bank_size)) continue;
      if (scores[i] > best_score ||
          (scores[i] == best_score && origin > best)) {
         best_score = scores[i];
         best = origin;
      }
   }
   if (best_score < 0) best_score = 0;
   *score_out = best_score;
   return best;
}

static int allocate_bank(bank_t *b, size_t size)
{
   b->roles = (uint8_t *)calloc(size, 1);
   b->established_roles = (uint8_t *)calloc(size, 1);
   b->inst_len = (uint8_t *)calloc(size, 1);
   b->inst_opcode = (uint8_t *)calloc(size, 1);
   b->visited = (uint8_t *)calloc(size, 1);
   b->state_seen = (uint8_t *)calloc(size, 1);
   b->graphics = (uint8_t *)calloc(size, 1);
   b->graphics_sink = (uint8_t *)calloc(size, 1);
   b->composite_strips = (uint8_t *)calloc(size, 1);
   b->composite_height = (uint16_t *)calloc(size, sizeof(*b->composite_height));
   b->composite_reverse_rows = (uint8_t *)calloc(size, 1);
   b->sprite_height = (uint16_t *)calloc(size, sizeof(*b->sprite_height));
   b->sprite_load_site = (size_t *)malloc(size * sizeof(*b->sprite_load_site));
   b->sprite_sink = (uint8_t *)calloc(size, 1);
   b->sprite_color_pair = (size_t *)malloc(size * sizeof(*b->sprite_color_pair));
   b->font_start = (uint8_t *)calloc(size, 1);
   b->font_len = (uint16_t *)calloc(size, sizeof(*b->font_len));
   b->color_start = (uint8_t *)calloc(size, 1);
   b->color_len = (uint8_t *)calloc(size, 1);
   b->color_load_site = (size_t *)malloc(size * sizeof(*b->color_load_site));
   b->color_sink = (uint8_t *)calloc(size, 1);
   b->color_sprite_pair = (size_t *)malloc(size * sizeof(*b->color_sprite_pair));
   b->pointer_start = (uint8_t *)calloc(size, 1);
   b->pointer_words = (uint16_t *)calloc(size, sizeof(*b->pointer_words));
   b->pointer_manual = (uint8_t *)calloc(size, 1);
   b->manual_table_byte = (uint8_t *)calloc(size, 1);
   b->manual_table_start = (uint8_t *)calloc(size, 1);
   b->manual_pointer_byte = (uint8_t *)calloc(size, 1);
   b->manual_pointer_start = (uint8_t *)calloc(size, 1);
   b->force_raw = (uint8_t *)calloc(size, 1);
   b->spec_rejected = (uint8_t *)calloc(size, 1);
   b->spec_strong = (uint8_t *)calloc(size, 1);
   b->spec_reject_end = (uint16_t *)malloc(size * sizeof(*b->spec_reject_end));
   b->spec_barrier = (uint8_t *)calloc(size, 1);
   b->spec_barrier_end = (uint16_t *)malloc(size * sizeof(*b->spec_barrier_end));
   b->spec_seed = (uint8_t *)calloc(size, 1);
   b->context_state_head = (size_t *)malloc(size * sizeof(*b->context_state_head));
   b->states = (abstract_state_t *)calloc(size, sizeof(*b->states));
   if (b->context_state_head || b->sprite_load_site || b->sprite_color_pair ||
       b->color_load_site || b->color_sprite_pair) {
      size_t i;
      for (i = 0; i < size; ++i) {
         if (b->context_state_head) b->context_state_head[i] = SIZE_MAX;
         if (b->sprite_load_site) b->sprite_load_site[i] = SIZE_MAX;
         if (b->sprite_color_pair) b->sprite_color_pair[i] = SIZE_MAX;
         if (b->color_load_site) b->color_load_site[i] = SIZE_MAX;
         if (b->color_sprite_pair) b->color_sprite_pair[i] = SIZE_MAX;
      }
   }
   return b->roles && b->established_roles && b->inst_len && b->inst_opcode && b->visited &&
          b->state_seen && b->graphics && b->graphics_sink &&
          b->composite_strips && b->composite_height && b->composite_reverse_rows &&
          b->sprite_height && b->sprite_load_site && b->sprite_sink && b->sprite_color_pair &&
          b->font_start && b->font_len && b->color_start && b->color_len &&
          b->color_load_site && b->color_sink && b->color_sprite_pair &&
          b->pointer_start && b->pointer_words && b->pointer_manual &&
          b->manual_table_byte && b->manual_table_start &&
          b->manual_pointer_byte && b->manual_pointer_start &&
          b->force_raw && b->spec_rejected && b->spec_strong &&
          b->spec_reject_end && b->spec_barrier && b->spec_barrier_end && b->spec_seed &&
          b->context_state_head && b->states;
}

static void free_analysis(analysis_t *a)
{
   size_t i;
   if (a->banks) {
      for (i = 0; i < a->bank_count; ++i) {
         free(a->banks[i].roles);
         free(a->banks[i].established_roles);
         free(a->banks[i].inst_len);
         free(a->banks[i].inst_opcode);
         free(a->banks[i].visited);
         free(a->banks[i].state_seen);
         free(a->banks[i].graphics);
         free(a->banks[i].graphics_sink);
         free(a->banks[i].composite_strips);
         free(a->banks[i].composite_height);
         free(a->banks[i].composite_reverse_rows);
         free(a->banks[i].sprite_height);
         free(a->banks[i].sprite_load_site);
         free(a->banks[i].sprite_sink);
         free(a->banks[i].sprite_color_pair);
         free(a->banks[i].font_start);
         free(a->banks[i].font_len);
         free(a->banks[i].color_start);
         free(a->banks[i].color_len);
         free(a->banks[i].color_load_site);
         free(a->banks[i].color_sink);
         free(a->banks[i].color_sprite_pair);
         free(a->banks[i].pointer_start);
         free(a->banks[i].pointer_words);
         free(a->banks[i].pointer_manual);
         free(a->banks[i].manual_table_byte);
         free(a->banks[i].manual_table_start);
         free(a->banks[i].manual_pointer_byte);
         free(a->banks[i].manual_pointer_start);
         free(a->banks[i].force_raw);
         free(a->banks[i].spec_rejected);
         free(a->banks[i].spec_strong);
         free(a->banks[i].spec_reject_end);
         free(a->banks[i].spec_barrier);
         free(a->banks[i].spec_barrier_end);
         free(a->banks[i].spec_seed);
         free(a->banks[i].context_state_head);
         free(a->banks[i].states);
      }
   }
   free(a->banks);
   if (a->ar_loads) {
      for (i = 0; i < a->ar_load_count; ++i) {
         free(a->ar_loads[i].ram);
         free(a->ar_loads[i].known);
         free(a->ar_loads[i].source);
         free(a->ar_loads[i].exec_start);
         free(a->ar_loads[i].exec_len);
      }
   }
   free(a->ar_loads);
   free(a->concrete_rom_exec);
   free(a->concrete_rom_pc);
   free(a->concrete_rom_data_read);
   free(a->concrete_rom_branch_edges);
   free(a->concrete_rom_state);
   free(a->h2_seeds);
   free(a->provenance_ram_sources);
   free(a->provenance_grp_sources);
   free(a->provenance_ram_exec);
   free(a->work);
   free(a->context_states);
   free(a->duplicate_copy_offsets);
   free(a->physical_bank_explanation);
   free(a->physical_bank_fill_value);
   memset(a, 0, sizeof(*a));
}

static int init_analysis(analysis_t *a, uint8_t *rom, size_t rom_size,
                         const options_t *opt)
{
   size_t i;
   memset(a, 0, sizeof(*a));
   a->rom = rom;
   a->rom_size = rom_size;
   a->provenance_ram_sources = (uint8_t *)calloc(rom_size ? rom_size : 1u, 1);
   a->provenance_grp_sources = (uint8_t *)calloc(rom_size ? rom_size : 1u, 1);
   if (!a->provenance_ram_sources || !a->provenance_grp_sources) {
      fprintf(stderr, "out of memory while allocating provenance maps\n");
      free_analysis(a);
      return 0;
   }
   if (opt->mapper_override_set) {
      a->mapper = opt->mapper_override;
      if (a->mapper == MAP_2K && is_doubled_2k_dump(rom, rom_size)) {
         a->bank_size = 2048u;
         a->bank_count = 1u;
      }
      else if (a->mapper == MAP_4K && is_doubled_4k_dump(rom, rom_size)) {
         a->bank_size = 4096u;
         a->bank_count = 1u;
      }
      else if (!mapper_dimensions(a->mapper, rom_size, &a->bank_size, &a->bank_count)) {
         fprintf(stderr, "--mapper %s is incompatible with %zu-byte input\n",
                 mapper_name(a->mapper), rom_size);
         return 0;
      }
      a->mapper_overridden = 1;
      a->superchip_override = opt->superchip_override;
   }
   else if (opt->ignore_signature) {
      /* A2/A3 will select a model. Do not seed that selection with one of
       * the legacy byte-pattern guesses. */
      a->mapper = MAP_RAW;
      a->bank_size = rom_size;
      a->bank_count = 1u;
   }
   else {
      a->mapper = infer_mapper(rom, rom_size, &a->bank_size, &a->bank_count);
   }
   a->ignore_signature = opt->ignore_signature;
   a->wd_bad_dump = a->mapper == MAP_WDSW;
   a->doubled_2k_dump = a->mapper == MAP_2K && is_doubled_2k_dump(rom, rom_size);
   a->doubled_4k_dump = a->mapper == MAP_4K && is_doubled_4k_dump(rom, rom_size);
   a->video_override = opt->video_override;
   a->input_name = opt->input;
   a->controller_override[0] = opt->controller_override[0];
   a->controller_override[1] = opt->controller_override[1];
   a->verbose = opt->verbose;
   a->banks = (bank_t *)calloc(a->bank_count, sizeof(*a->banks));
   if (!a->banks) return 0;

   if (a->mapper == MAP_RAW) {
      a->banks[0].file_offset = 0;
      a->banks[0].size = rom_size;
      return allocate_bank(&a->banks[0], rom_size);
   }
   if (a->mapper == MAP_AR) {
      a->banks[0].file_offset = 0;
      a->banks[0].size = rom_size;
      a->banks[0].origin = 0;
      a->banks[0].vector_tail_enabled = 0u;
      if (!allocate_bank(&a->banks[0], rom_size)) return 0;
      return ar_init_loads(a);
   }

   for (i = 0; i < a->bank_count; ++i) {
      bank_t *b = &a->banks[i];
      b->file_offset = i * a->bank_size;
      if (a->mapper == MAP_CV && a->rom_size == 4096u)
         b->file_offset += 2048u;  /* Stella: final 2K are the CV ROM. */
      b->size = a->bank_size;
      if (a->mapper == MAP_OMNI) {
         b->origin = (uint16_t)(0x1000u + i * 0x2000u);
         b->origin_score = 100;
         b->omni_island = 1u;
         b->vector_tail_enabled = b->reset_vector_evidence = i == 7u;
         if (!allocate_bank(b, b->size)) return 0;
         continue;
      }
      b->origin = infer_bank_origin(rom + b->file_offset, b->size,
                                    b->size, &b->origin_score,
                                    &b->reset_vector_evidence);
      if (mapper_is_wd_family(a->mapper)) {
         b->origin = wd_preferred_origin(a, i);
         b->origin_score = 100;
         b->reset_vector_evidence = 0;
      }
      else if (a->mapper == MAP_FC) {
         /* Amiga Power Play FC always maps one complete 4K physical bank at
          * $F000-$FFFF.  Power-up starts in bank 0; bank changes are staged
          * separately and do not affect this physical bank origin. */
         b->origin = 0xf000u;
         b->origin_score = 100;
         b->reset_vector_evidence = i == 0u;
      }
      else if (a->mapper == MAP_F0) {
         /* Dynacom/Megaboy F0 always maps one complete 4K bank at
          * $F000-$FFFF and powers up in physical bank 15. */
         b->origin = 0xf000u;
         b->origin_score = 100;
         b->reset_vector_evidence = i == 15u;
      }
      else if (a->mapper == MAP_WF8) {
         b->origin = 0xf000u;
         b->origin_score = 100;
         b->reset_vector_evidence = i == 0u;
      }
      else if (a->mapper == MAP_CM) {
         /* CompuMate exposes one complete 4K ROM bank at $F000-$FFFF.
          * SWCHA powers up as $FF, selecting bank 3 with RAM disabled. */
         b->origin = 0xf000u;
         b->origin_score = 100;
         b->reset_vector_evidence = i == 3u;
      }
      else if (a->mapper == MAP_GL) {
         /* GameLine maps four independently selected 1K windows.  At reset
          * ROM bank 0 is mirrored into all four; its final copy therefore
          * supplies the vectors at $FC00-$FFFF.  The other banks get stable
          * canonical presentation windows only; runtime CFG state retains the
          * actual segment address independently. */
         static const uint16_t gl_origin[4] = { 0xfc00u, 0xf000u, 0xf400u, 0xf800u };
         b->origin = gl_origin[i & 3u];
         b->origin_score = 100;
         b->reset_vector_evidence = i == 0u;
      }
      else if (a->mapper == MAP_E0) {
         /* Physical bank 7 is permanently mapped into the top 1K and owns
          * all hardware vectors. Other 1K banks may appear in any of the
          * lower three windows; retain origin scoring for presentation. */
         if (i == 7u) {
            b->origin = 0xfc00u;
            b->origin_score = 100;
            b->reset_vector_evidence = 1;
         }
         else if (((b->origin & 0x1fffu) - 0x1000u) / 0x0400u >= 3u) {
            b->origin = 0xf000u;
         }
      }
      else if (a->mapper == MAP_E7) {
         /* E7 maps selectable 2K ROM/RAM at $F000-$F7FF and fixes the final
          * physical 2K at $F800-$FFFF; $F800-$F9FF is overlaid by RAM, so
          * executable fixed ROM begins at $FA00. */
         b->origin = i + 1u == a->bank_count ? 0xf800u : 0xf000u;
         b->origin_score = 100;
         b->reset_vector_evidence = i + 1u == a->bank_count;
      }
      else if (a->mapper == MAP_3EPLUS) {
         /* Only the reset bank has a known window before tracing selectors. */
         b->origin = i == 0u ? 0x1c00u : 0x1000u;
         b->origin_score = i == 0u ? 100 : 0;
         b->reset_vector_evidence = i == 0u;
      }
      else if (mapper_is_three_family(a->mapper) && a->mapper != MAP_3EPLUS) {
         /* 3F/3E map a selectable 2K bank at $F000-$F7FF and permanently
          * map the final physical 2K at $F800-$FFFF.  3E may replace the
          * switchable window with RAM, but that RAM is external to the ROM
          * image and does not change physical file-bank origins. */
         b->origin = i + 1u == a->bank_count ? 0xf800u : 0xf000u;
         b->origin_score = 100;
         b->reset_vector_evidence = i + 1u == a->bank_count;
      }
      else if (a->mapper == MAP_FE) {
         /* Released FE/SCABS carts use two 4K physical banks whose logical
          * high-byte encodings deliberately distinguish the bank: F/E selects
          * physical bank 0, D/C selects physical bank 1.  Stella starts FE in
          * bank 0, so only bank 0 supplies the hardware vectors at RESET. */
         b->origin = i == 0u ? 0xf000u : 0xd000u;
         b->origin_score = 100;
         b->reset_vector_evidence = i == 0u;
      }
      b->vector_tail_enabled = !mapper_is_wd_family(a->mapper) && a->mapper != MAP_E0 &&
                               (a->mapper != MAP_FC || i == 0u) &&
                               (a->mapper != MAP_F0 || i == 15u) &&
                               (a->mapper != MAP_GL || i == 0u) &&
                               (a->mapper != MAP_CM || i == 3u) &&
                               (a->mapper != MAP_E7 || i + 1u == a->bank_count) &&
                               (a->mapper != MAP_FE || i == 0u) &&
                               (!mapper_is_three_family(a->mapper) ||
                                (a->mapper == MAP_3EPLUS ? i == 0u : i + 1u == a->bank_count));
      b->cv_fixed_upper_half = a->mapper == MAP_CV;
      if (!allocate_bank(b, b->size)) return 0;
   }

   if (a->mapper == MAP_OMNI) {
      a->reset_bank = 7u; /* Vector owner, not a selected bank. */
      return 1;
   }

   if (a->mapper == MAP_FC) {
      /* FC powers up with physical bank 0 mapped and target latch 0. */
      a->reset_bank = 0u;
      a->banks[0].vector_tail_enabled = 1u;
      a->banks[0].reset_vector_evidence = 1;
      return 1;
   }

   if (a->mapper == MAP_F0) {
      a->reset_bank = 15u;
      a->banks[15].vector_tail_enabled = 1u;
      a->banks[15].reset_vector_evidence = 1;
      return 1;
   }
   if (a->mapper == MAP_WF8) {
      a->reset_bank = 0u;
      return 1;
   }

   if (a->mapper == MAP_CM) {
      a->reset_bank = 3u;
      a->banks[3].vector_tail_enabled = 1u;
      a->banks[3].reset_vector_evidence = 1;
      return 1;
   }

   if (a->mapper == MAP_GL) {
      /* Power-up maps GL ROM bank 0 in all four 1K windows, so the vector
       * bytes at physical bank 0 offsets $3FA-$3FF appear at $FFFA-$FFFF. */
      a->reset_bank = 0u;
      a->banks[0].vector_tail_enabled = 1u;
      a->banks[0].reset_vector_evidence = 1;
      return 1;
   }

   if (a->mapper == MAP_E0) {
      /* Parker Brothers E0 always fetches vectors from physical 1K bank 7.
       * Stella's deterministic reset arrangement maps banks 4,5,6 into the
       * lower three windows; bank 7 remains fixed at $xC00-$xFFF. */
      a->reset_bank = 7u;
      a->banks[7].vector_tail_enabled = 1u;
      a->banks[7].reset_vector_evidence = 1;
      return 1;
   }

   if (a->mapper == MAP_E7) {
      /* E7 vectors are in the fixed final 2K.  Deterministic reset selects
       * lower ROM bank 0 and fixed RAM block 0. */
      a->reset_bank = a->bank_count - 1u;
      a->banks[a->reset_bank].vector_tail_enabled = 1u;
      a->banks[a->reset_bank].reset_vector_evidence = 1;
      return 1;
   }

   if (mapper_is_three_family(a->mapper)) {
      /* 3F/3E own the final 2K. 3E+ instead starts with bank 0 in the top 1K. */
      a->reset_bank = a->mapper == MAP_3EPLUS ? 0u : a->bank_count - 1u;
      a->banks[a->reset_bank].vector_tail_enabled = 1u;
      a->banks[a->reset_bank].reset_vector_evidence = 1;
      return 1;
   }

   if (a->mapper == MAP_FE) {
      /* Stella deliberately starts released FE carts in physical bank 0.
       * The real hardware power-up state is not reliable enough to infer from
       * a preservation image, so use the emulator-compatible deterministic
       * start unless the user supplies --reset-bank. */
      a->reset_bank = 0u;
      a->banks[0].vector_tail_enabled = 1u;
      a->banks[0].reset_vector_evidence = 1;
      return 1;
   }

   if (mapper_is_wd_family(a->mapper)) {
      /* Configuration 0 is the fixed power-on mapping.  Its top 1K segment
       * supplies the hardware vectors; the RESET target itself may resolve to
       * any of the four segments in that configuration. */
      a->reset_bank = wd_logical_to_physical(a, wd_bank_org[0][3]);
      a->banks[a->reset_bank].vector_tail_enabled = 1u;
      a->banks[a->reset_bank].reset_vector_evidence = 1;
      return 1;
   }

   /* F8/F6/F4 conventionally power up/reset through the final physical bank.
    * Prefer a bank with a plausible reset vector; ties deliberately favor the
    * final bank.  This is analysis metadata, not an emitted-byte assumption. */
   a->reset_bank = a->bank_count - 1u;
   {
      int best = -1;
      for (i = 0; i < a->bank_count; ++i) {
         bank_t *b = &a->banks[i];
         int score = 0;
         if (b->size >= 4u) {
            uint16_t reset = read_word(rom + b->file_offset + b->size - 4u);
            if (is_cart_address(reset)) {
               size_t off = (size_t)(reset & (uint16_t)(b->size - 1u));
               score += 10;
               if (off < b->size && rom[b->file_offset + off] != 0x00u &&
                   rom[b->file_offset + off] != 0xffu)
                  score += 4;
            }
         }
         score += b->origin_score > 20 ? 2 : 0;
         if (score > best || (score == best && i > a->reset_bank)) {
            best = score;
            a->reset_bank = i;
         }
      }
   }
   /* CBS RAM Plus (FA) hardware powers up in physical bank 2. */
   if (a->mapper == MAP_FA) a->reset_bank = 2u;
   if (a->mapper == MAP_FA2) a->reset_bank = 0u;
   {
      size_t large = large_4k_index(a->mapper);
      if (large < LARGE_4K_COUNT)
         a->reset_bank = a->mapper == MAP_SB ? a->bank_count - 1u : large_4k_mappers[large].reset_bank;
   }
   if (a->mapper == MAP_JANE) a->reset_bank = 1u;
   if (a->mapper == MAP_0840) a->reset_bank = 0u;
   if (a->mapper == MAP_UA || a->mapper == MAP_UASW) a->reset_bank = 0u;
   if (a->mapper == MAP_0FA0) a->reset_bank = 1u;
   return 1;
}

static int parse_uint_text(const char *text, unsigned long max,
                           unsigned long *value)
{
   char *endp;
   int base = 0;
   const char *p = text;
   unsigned long v;
   if (*p == '$') { ++p; base = 16; }
   if (*p == '\0') return 0;
   errno = 0;
   v = strtoul(p, &endp, base);
   if (errno || *endp != '\0' || v > max) return 0;
   *value = v;
   return 1;
}

static int parse_bank_prefix(const analysis_t *a, const char *text,
                             size_t prefix_len, size_t *bank)
{
   char tmp[32];
   unsigned long value;
   if (prefix_len == 0u) {
      if (a->bank_count != 1u) return 0;
      *bank = 0u;
      return 1;
   }
   if (prefix_len >= sizeof(tmp)) return 0;
   memcpy(tmp, text, prefix_len);
   tmp[prefix_len] = '\0';
   if (!parse_uint_text(tmp, (unsigned long)(a->bank_count - 1u), &value))
      return 0;
   *bank = (size_t)value;
   return 1;
}

static int parse_bank_address(const analysis_t *a, const char *spec,
                              size_t *bank, uint16_t *address)
{
   const char *colon = strchr(spec, ':');
   const char *addr = spec;
   unsigned long value;
   if (colon) {
      if (!parse_bank_prefix(a, spec, (size_t)(colon - spec), bank)) return 0;
      addr = colon + 1;
   }
   else {
      if (a->bank_count != 1u) return 0;
      *bank = 0u;
   }
   if (!parse_uint_text(addr, 0xffffu, &value)) return 0;
   *address = (uint16_t)value;
   return 1;
}

static int parse_bank_range(const analysis_t *a, const char *spec,
                            size_t *bank, uint16_t *first, uint16_t *last)
{
   const char *colon = strchr(spec, ':');
   const char *body = spec;
   const char *dash;
   char left[32];
   unsigned long a0, a1;
   if (colon) {
      if (!parse_bank_prefix(a, spec, (size_t)(colon - spec), bank)) return 0;
      body = colon + 1;
   }
   else {
      if (a->bank_count != 1u) return 0;
      *bank = 0u;
   }
   dash = strchr(body, '-');
   if (!dash || strchr(dash + 1, '-')) return 0;
   if ((size_t)(dash - body) == 0u || (size_t)(dash - body) >= sizeof(left))
      return 0;
   memcpy(left, body, (size_t)(dash - body));
   left[dash - body] = '\0';
   if (!parse_uint_text(left, 0xffffu, &a0) ||
       !parse_uint_text(dash + 1, 0xffffu, &a1) || a1 < a0)
      return 0;
   *first = (uint16_t)a0;
   *last = (uint16_t)a1;
   return 1;
}

static int apply_layout_overrides(analysis_t *a, const options_t *opt)
{
   size_t i;
   if (a->mapper == MAP_OMNI && (opt->origin_count || opt->reset_bank_override >= 0)) {
      fprintf(stderr, "OMNI has fixed island origins and vector placement; --origin and --reset-bank do not apply\n");
      return 0;
   }
   if (a->mapper == MAP_RAW &&
       (opt->origin_count || opt->entry_count || opt->code_count || opt->data_count ||
        opt->table_count || opt->pointer_count || opt->reset_bank_override >= 0)) {
      fprintf(stderr, "analysis address hints require a supported/forced mapper, not raw mode\n");
      return 0;
   }
   for (i = 0; i < opt->origin_count; ++i) {
      size_t bank;
      uint16_t origin;
      if (!parse_bank_address(a, opt->origin_specs[i], &bank, &origin)) {
         fprintf(stderr, "invalid --origin hint '%s'\n", opt->origin_specs[i]);
         return 0;
      }
      if (!origin_candidate_valid(origin, a->banks[bank].size)) {
         fprintf(stderr, "--origin '%s' is not a valid page-aligned cartridge origin\n",
                 opt->origin_specs[i]);
         return 0;
      }
      if (a->banks[bank].origin_overridden && a->banks[bank].origin != origin) {
         fprintf(stderr, "conflicting --origin hints for bank %zu\n", bank);
         return 0;
      }
      a->banks[bank].origin = origin;
      a->banks[bank].origin_overridden = 1;
   }
   if (opt->reset_bank_override >= 0) {
      if ((size_t)opt->reset_bank_override >= a->bank_count) {
         fprintf(stderr, "--reset-bank %d is outside the %zu-bank cartridge\n",
                 opt->reset_bank_override, a->bank_count);
         return 0;
      }
      a->reset_bank = (size_t)opt->reset_bank_override;
      a->reset_bank_overridden = 1;
   }
   return 1;
}

static int hint_address_offset(const analysis_t *a, const char *kind,
                               const char *spec, size_t *bank, size_t *off)
{
   uint16_t address;
   if (!parse_bank_address(a, spec, bank, &address) ||
       !cart_target_offset(&a->banks[*bank], address, off) ||
       (uint16_t)(a->banks[*bank].origin + (uint16_t)*off) != address) {
      fprintf(stderr, "invalid --%s hint '%s' for inferred/forced bank origins\n",
              kind, spec);
      return 0;
   }
   return 1;
}

static int hint_range_offsets(const analysis_t *a, const char *kind,
                              const char *spec, size_t *bank,
                              size_t *first, size_t *last)
{
   uint16_t a0, a1;
   if (!parse_bank_range(a, spec, bank, &a0, &a1) ||
       !cart_target_offset(&a->banks[*bank], a0, first) ||
       !cart_target_offset(&a->banks[*bank], a1, last) ||
       (uint16_t)(a->banks[*bank].origin + (uint16_t)*first) != a0 ||
       (uint16_t)(a->banks[*bank].origin + (uint16_t)*last) != a1) {
      fprintf(stderr, "invalid --%s range '%s' for inferred/forced bank origins\n",
              kind, spec);
      return 0;
   }
   return 1;
}

static int state_zp_is_known(const abstract_state_t *state, uint8_t address)
{
   return (state->zp_known[address >> 3] &
           (uint8_t)(1u << (address & 7u))) != 0;
}

static display_provenance_t display_provenance_none(void)
{
   display_provenance_t result;
   memset(&result, 0, sizeof(result));
   return result;
}

static display_provenance_t display_provenance_single(provenance_t source)
{
   display_provenance_t result = display_provenance_none();
   if (source != PROVENANCE_NONE) result.source[0] = source;
   return result;
}

static unsigned display_provenance_count(const display_provenance_t *p)
{
   unsigned i;
   for (i = 0u; i < DISPLAY_PROVENANCE_CAP; ++i)
      if (p->source[i] == PROVENANCE_NONE) break;
   return i;
}

static int display_provenance_equal(const display_provenance_t *a,
                                    const display_provenance_t *b)
{
   return memcmp(a, b, sizeof(*a)) == 0;
}

/* G1 uses a finite may-source set.  Keep the lowest physical source ids so
 * union is deterministic regardless of traversal order.  Once more than the
 * cap is observed, overflow records that the set is incomplete; retained
 * members are still individually proven feasible origins. */
static display_provenance_t display_provenance_union(display_provenance_t a,
                                                       display_provenance_t b)
{
   unsigned bi;
   a.overflow = (uint8_t)(a.overflow || b.overflow);
   for (bi = 0u; bi < DISPLAY_PROVENANCE_CAP &&
                 b.source[bi] != PROVENANCE_NONE; ++bi) {
      provenance_t source = b.source[bi];
      unsigned count = display_provenance_count(&a);
      unsigned pos = 0u;
      while (pos < count && a.source[pos] < source) ++pos;
      if (pos < count && a.source[pos] == source) continue;
      if (count < DISPLAY_PROVENANCE_CAP) {
         unsigned j;
         for (j = count; j > pos; --j) a.source[j] = a.source[j - 1u];
         a.source[pos] = source;
      }
      else {
         unsigned j;
         a.overflow = 1u;
         if (pos >= DISPLAY_PROVENANCE_CAP) continue;
         for (j = DISPLAY_PROVENANCE_CAP - 1u; j > pos; --j)
            a.source[j] = a.source[j - 1u];
         a.source[pos] = source;
      }
   }
   return a;
}

static int state_zp_display_find(const abstract_state_t *state, uint8_t address)
{
   unsigned i;
   uint16_t key = (uint16_t)address + 1u;
   for (i = 0u; i < ZP_DISPLAY_PROVENANCE_SLOTS; ++i)
      if (state->zp_display_key[i] == key) return (int)i;
   return -1;
}

static display_provenance_t state_zp_get_display_source(
   const abstract_state_t *state, uint8_t address)
{
   int slot = state_zp_display_find(state, address);
   return slot >= 0 ? state->zp_display_source[slot]
                    : display_provenance_none();
}

static void state_zp_set_display_source(abstract_state_t *state, uint8_t address,
                                        display_provenance_t source)
{
   unsigned i;
   int slot = state_zp_display_find(state, address);
   int empty = display_provenance_count(&source) == 0u && !source.overflow;
   if (slot >= 0) {
      if (empty) {
         state->zp_display_key[slot] = 0u;
         state->zp_display_source[slot] = display_provenance_none();
      }
      else state->zp_display_source[slot] = source;
      return;
   }
   if (empty) return;
   for (i = 0u; i < ZP_DISPLAY_PROVENANCE_SLOTS; ++i) {
      if (state->zp_display_key[i] == 0u) {
         state->zp_display_key[i] = (uint16_t)address + 1u;
         state->zp_display_source[i] = source;
         return;
      }
   }
   /* Display provenance is optional presentation evidence.  If a path stages
    * more distinct RIOT bytes than fit in the sparse map, dropping the newest
    * fact is conservative and cannot invent a graphics source. */
}

static void state_zp_clear_display_range(abstract_state_t *state,
                                         uint8_t first, uint8_t last)
{
   unsigned i;
   for (i = 0u; i < ZP_DISPLAY_PROVENANCE_SLOTS; ++i) {
      uint16_t key = state->zp_display_key[i];
      uint8_t address;
      if (key == 0u) continue;
      address = (uint8_t)(key - 1u);
      if (address < first || address > last) continue;
      state->zp_display_key[i] = 0u;
      state->zp_display_source[i] = display_provenance_none();
   }
}

static void state_zp_set_known_source(abstract_state_t *state, uint8_t address,
                                      uint8_t value, provenance_t source)
{
   state->zp_known[address >> 3] |= (uint8_t)(1u << (address & 7u));
   state->zp_value[address] = value;
   state->zp_source[address] = source;
   state_zp_set_display_source(state, address,
                               display_provenance_single(source));
}

static void state_zp_set_unknown(abstract_state_t *state, uint8_t address)
{
   state->zp_known[address >> 3] &=
      (uint8_t)~(uint8_t)(1u << (address & 7u));
   state->zp_source[address] = PROVENANCE_NONE;
   state_zp_set_display_source(state, address, display_provenance_none());
}

static int state_zp_get_source(const abstract_state_t *state, uint8_t address,
                               uint8_t *value, provenance_t *source)
{
   if (!state_zp_is_known(state, address)) return 0;
   *value = state->zp_value[address];
   if (source) *source = state->zp_source[address];
   return 1;
}

static int state_zp_get(const abstract_state_t *state, uint8_t address,
                        uint8_t *value)
{
   return state_zp_get_source(state, address, value, NULL);
}

static provenance_t provenance_combine(provenance_t a, provenance_t b)
{
   if (a == PROVENANCE_NONE) return b;
   if (b == PROVENANCE_NONE || a == b) return a;
   return PROVENANCE_NONE;
}

static int state_cartram_find(const abstract_state_t *state, uint32_t key)
{
   unsigned i;
   if (key == 0u) return -1;
   for (i = 0; i < CART_PROVENANCE_SLOTS; ++i)
      if (state->cartram_key[i] == key) return (int)i;
   return -1;
}

static provenance_t state_cartram_get_source(const abstract_state_t *state,
                                              uint32_t key)
{
   int slot = state_cartram_find(state, key);
   return slot >= 0 ? state->cartram_source[slot] : PROVENANCE_NONE;
}

static void state_cartram_set_source(abstract_state_t *state, uint32_t key,
                                     provenance_t source)
{
   unsigned i;
   int slot;
   if (key == 0u) return;
   slot = state_cartram_find(state, key);
   if (slot >= 0) {
      if (source == PROVENANCE_NONE) {
         state->cartram_key[slot] = 0u;
         state->cartram_source[slot] = PROVENANCE_NONE;
      }
      else state->cartram_source[slot] = source;
      return;
   }
   if (source == PROVENANCE_NONE) return;
   for (i = 0; i < CART_PROVENANCE_SLOTS; ++i) {
      if (state->cartram_key[i] == 0u) {
         state->cartram_key[i] = key;
         state->cartram_source[i] = source;
         return;
      }
   }
   /* Provenance is optional evidence.  If a path touches more distinct
    * cartridge-RAM bytes than fit in the sparse state, dropping the newest
    * fact is conservative and cannot manufacture a source. */
}

static void state_cartram_clear_sources(abstract_state_t *state)
{
   memset(state->cartram_key, 0, sizeof(state->cartram_key));
   memset(state->cartram_source, 0, sizeof(state->cartram_source));
}

static int state_cartram_display_find(const abstract_state_t *state, uint32_t key)
{
   unsigned i;
   if (key == 0u) return -1;
   for (i = 0u; i < CART_PROVENANCE_SLOTS; ++i)
      if (state->cartram_display_key[i] == key) return (int)i;
   return -1;
}

static display_provenance_t state_cartram_get_display_source(
   const abstract_state_t *state, uint32_t key)
{
   int slot = state_cartram_display_find(state, key);
   return slot >= 0 ? state->cartram_display_source[slot]
                    : display_provenance_none();
}

static void state_cartram_set_display_source(abstract_state_t *state, uint32_t key,
                                             display_provenance_t source)
{
   unsigned i;
   int slot;
   if (key == 0u) return;
   slot = state_cartram_display_find(state, key);
   if (slot >= 0) {
      if (display_provenance_count(&source) == 0u && !source.overflow) {
         state->cartram_display_key[slot] = 0u;
         state->cartram_display_source[slot] = display_provenance_none();
      }
      else state->cartram_display_source[slot] = source;
      return;
   }
   if (display_provenance_count(&source) == 0u && !source.overflow) return;
   for (i = 0u; i < CART_PROVENANCE_SLOTS; ++i) {
      if (state->cartram_display_key[i] == 0u) {
         state->cartram_display_key[i] = key;
         state->cartram_display_source[i] = source;
         return;
      }
   }
   /* As with exact cartridge provenance, sparse-map overflow only loses
    * optional graphics evidence; it must never invent a source. */
}

static void state_cartram_clear_display_sources(abstract_state_t *state)
{
   memset(state->cartram_display_key, 0, sizeof(state->cartram_display_key));
   memset(state->cartram_display_source, 0, sizeof(state->cartram_display_source));
}

/* Meet two forward abstract states.  Concrete/exact facts only decrease at
 * joins.  G1 display provenance is deliberately a finite may-source lattice,
 * so those sets grow by union; both directions are finite and therefore safe
 * to re-run to a fixed point. */
static int state_merge(abstract_state_t *dst, const abstract_state_t *src)
{
   unsigned address;
   int changed = 0;

#define MERGE_SCALAR(name)                                                     \
   do {                                                                        \
      if (dst->name##_known &&                                                 \
          (!src->name##_known || dst->name != src->name)) {                   \
         dst->name##_known = 0;                                                \
         changed = 1;                                                          \
      }                                                                        \
   } while (0)
   /* Registers retain per-bit knowledge across joins.  A bit survives only
    * when every incoming path knows it and agrees on its value. */
#define MERGE_REGISTER_BITS(name)                                               \
   do {                                                                         \
      uint8_t agree = (uint8_t)~(uint8_t)(dst->name ^ src->name);              \
      uint8_t merged_mask = (uint8_t)(dst->name##_known_mask &                 \
                                      src->name##_known_mask & agree);          \
      uint8_t merged_value = (uint8_t)(dst->name & merged_mask);               \
      if (merged_mask != dst->name##_known_mask ||                             \
          (uint8_t)(dst->name & merged_mask) != merged_value) {                \
         dst->name##_known_mask = merged_mask;                                 \
         dst->name = (uint8_t)((dst->name & (uint8_t)~merged_mask) |           \
                               merged_value);                                   \
         changed = 1;                                                           \
      }                                                                         \
      dst->name##_known = (uint8_t)(merged_mask == 0xffu);                     \
   } while (0)
   MERGE_REGISTER_BITS(a);
   MERGE_REGISTER_BITS(x);
   MERGE_REGISTER_BITS(y);
#undef MERGE_REGISTER_BITS
   MERGE_SCALAR(sp);
   MERGE_SCALAR(carry);
   MERGE_SCALAR(zero);
   MERGE_SCALAR(negative);
   MERGE_SCALAR(overflow);
   MERGE_SCALAR(decimal);
#undef MERGE_SCALAR

#define MERGE_SOURCE(name)                                                        do {                                                                              if (dst->name##_source != PROVENANCE_NONE &&                                       dst->name##_source != src->name##_source) {                                   dst->name##_source = PROVENANCE_NONE;                                          changed = 1;                                                                }                                                                           } while (0)
   MERGE_SOURCE(a);
   MERGE_SOURCE(x);
   MERGE_SOURCE(y);
#undef MERGE_SOURCE

#define MERGE_DISPLAY_SOURCE(name)                                             \
   do {                                                                         \
      display_provenance_t merged = display_provenance_union(                  \
         dst->name##_display_source, src->name##_display_source);              \
      if (!display_provenance_equal(&merged, &dst->name##_display_source)) {   \
         dst->name##_display_source = merged;                                  \
         changed = 1;                                                           \
      }                                                                         \
   } while (0)
   MERGE_DISPLAY_SOURCE(a);
   MERGE_DISPLAY_SOURCE(x);
   MERGE_DISPLAY_SOURCE(y);
#undef MERGE_DISPLAY_SOURCE

   for (address = 0; address < ZERO_PAGE_SIZE; ++address) {
      uint8_t zp = (uint8_t)address;
      if (state_zp_is_known(dst, zp) &&
          (!state_zp_is_known(src, zp) || dst->zp_value[zp] != src->zp_value[zp])) {
         /* Exact-value/source facts meet downward, but G1 display provenance is
          * merged separately below and must not be erased by this transition. */
         dst->zp_known[zp >> 3] &=
            (uint8_t)~(uint8_t)(1u << (zp & 7u));
         dst->zp_source[zp] = PROVENANCE_NONE;
         changed = 1;
      }
      else if (dst->zp_source[zp] != PROVENANCE_NONE &&
               dst->zp_source[zp] != src->zp_source[zp]) {
         dst->zp_source[zp] = PROVENANCE_NONE;
         changed = 1;
      }
   }
   /* RIOT display provenance is sparse because only a handful of RAM bytes
    * normally stage display data.  Keeping it out of the dense 256-byte state
    * avoids multiplying every CFG state by several kilobytes. */
   for (address = 0u; address < ZP_DISPLAY_PROVENANCE_SLOTS; ++address) {
      uint16_t key = src->zp_display_key[address];
      uint8_t zp;
      display_provenance_t incoming, current, merged;
      if (key == 0u) continue;
      zp = (uint8_t)(key - 1u);
      incoming = src->zp_display_source[address];
      current = state_zp_get_display_source(dst, zp);
      merged = display_provenance_union(current, incoming);
      if (!display_provenance_equal(&merged, &current)) {
         int before = state_zp_display_find(dst, zp);
         state_zp_set_display_source(dst, zp, merged);
         if (before >= 0 || state_zp_display_find(dst, zp) >= 0) changed = 1;
      }
   }
   /* Sparse cartridge-RAM provenance uses the same meet: a source survives
    * only when every incoming path agrees on the physical source byte. */
   for (address = 0; address < CART_PROVENANCE_SLOTS; ++address) {
      uint32_t key = dst->cartram_key[address];
      int src_slot;
      if (key == 0u) continue;
      src_slot = state_cartram_find(src, key);
      if (src_slot < 0 ||
          dst->cartram_source[address] != src->cartram_source[src_slot]) {
         dst->cartram_key[address] = 0u;
         dst->cartram_source[address] = PROVENANCE_NONE;
         changed = 1;
      }
   }
   /* G1 cartridge-RAM display provenance is a may-map: keep every sparse key
    * seen on either incoming path and union its finite ROM-origin set. */
   for (address = 0; address < CART_PROVENANCE_SLOTS; ++address) {
      uint32_t key = src->cartram_display_key[address];
      display_provenance_t incoming, merged;
      int dst_slot;
      if (key == 0u) continue;
      incoming = src->cartram_display_source[address];
      dst_slot = state_cartram_display_find(dst, key);
      if (dst_slot < 0) {
         state_cartram_set_display_source(dst, key, incoming);
         if (state_cartram_display_find(dst, key) >= 0) changed = 1;
         continue;
      }
      merged = display_provenance_union(dst->cartram_display_source[dst_slot],
                                        incoming);
      if (!display_provenance_equal(&merged,
                                    &dst->cartram_display_source[dst_slot])) {
         dst->cartram_display_source[dst_slot] = merged;
         changed = 1;
      }
   }
   return changed;
}

static int push_work_state_ctx(analysis_t *a, size_t bank, size_t offset,
                               const abstract_state_t *state,
                               uint16_t pc, mapper_config_t mapper_config)
{
   bank_t *b;
   context_state_t *cs;
   work_item_t *nw;
   size_t state_index;
   int changed;

   if (bank >= a->bank_count) return 1;
   b = &a->banks[bank];
   if (offset >= b->size) return 1;

   /* A detached speculative island may terminate at already established code,
    * but it must never merge its unknown/guessed state back into that trusted
    * graph.  Otherwise one false island can erase register facts and alter
    * controller/video/data inference even if its own bytes are later treated
    * as low-confidence presentation only. */
   if (a->speculative_phase && b->established_roles_valid &&
       (b->established_roles[offset] & ROLE_CODE_START))
      return 1;

   /* Abstract CPU facts belong to a hardware execution context, not merely a
    * physical ROM byte.  The same byte may execute at another runtime address
    * or under another mapper selection with different A/X/Y/P/ZP facts.  Keep
    * a sparse list per physical byte so large mapper spaces do not require a
    * dense abstract_state_t matrix. */
   state_index = b->context_state_head[offset];
   while (state_index != SIZE_MAX) {
      cs = &a->context_states[state_index];
      if (cs->pc == pc && cs->mapper_config == mapper_config) break;
      state_index = cs->next;
   }

   if (state_index == SIZE_MAX) {
      if (a->context_state_count == a->context_state_cap) {
         size_t new_cap = a->context_state_cap ? a->context_state_cap * 2u : 256u;
         context_state_t *ns = (context_state_t *)realloc(
            a->context_states, new_cap * sizeof(*ns));
         if (!ns) return 0;
         a->context_states = ns;
         a->context_state_cap = new_cap;
      }
      state_index = a->context_state_count++;
      cs = &a->context_states[state_index];
      memset(cs, 0, sizeof(*cs));
      cs->pc = pc;
      cs->mapper_config = mapper_config;
      cs->next = b->context_state_head[offset];
      cs->state = *state;
      b->context_state_head[offset] = state_index;
      changed = 1;
   }
   else {
      cs = &a->context_states[state_index];
      changed = state_merge(&cs->state, state);
   }

   /* Retain the historical per-physical-byte meet as a conservative summary
    * for presentation-only post-passes.  Control-flow tracing itself always
    * consumes cs->state above, so facts from distinct mapper contexts never
    * contaminate successor selection. */
   if (!b->state_seen[offset]) {
      b->states[offset] = cs->state;
      b->state_seen[offset] = 1;
   }
   else {
      (void)state_merge(&b->states[offset], &cs->state);
   }

   if (!changed || cs->queued) return 1;
   if (a->work_count == a->work_cap) {
      size_t new_cap = a->work_cap ? a->work_cap * 2u : 256u;
      nw = (work_item_t *)realloc(a->work, new_cap * sizeof(*nw));
      if (!nw) return 0;
      a->work = nw;
      a->work_cap = new_cap;
   }
   cs->queued = 1u;
   a->work[a->work_count].bank = bank;
   a->work[a->work_count].offset = offset;
   a->work[a->work_count].pc = pc;
   a->work[a->work_count].mapper_config = mapper_config;
   a->work[a->work_count].context_state = state_index;
   ++a->work_count;
   return 1;
}

static int push_work_state(analysis_t *a, size_t bank, size_t offset,
                           const abstract_state_t *state)
{
   uint16_t pc = (uint16_t)(a->banks[bank].origin + (uint16_t)offset);
   mapper_config_t config = a->mapper == MAP_E0 ? e0_seed_config(bank, pc) :
                     (a->mapper == MAP_GL ? gl_seed_config(bank, pc) :
                     (a->mapper == MAP_CM ? cm_config_make((uint8_t)(0x10u | (bank & 3u)), 0x13u) :
                     (a->mapper == MAP_E7 ? e7_seed_config(bank, pc, a->bank_count) :
                     (mapper_is_three_family(a->mapper) ? three_seed_config(a, bank, pc) : 0u))));
   return push_work_state_ctx(a, bank, offset, state, pc, config);
}

static int push_wd_address_state(analysis_t *a, uint8_t config,
                                 uint16_t address,
                                 const abstract_state_t *state)
{
   size_t bank, off;
   if (!wd_map_address(a, config, address, &bank, &off)) return 1;
   return push_work_state_ctx(a, bank, off, state, address, config);
}

static int fc_map_address(const analysis_t *a, size_t active_bank,
                          uint16_t address, size_t *bank, size_t *off)
{
   if (a->mapper != MAP_FC || active_bank >= a->bank_count ||
       !cart_target_offset(&a->banks[active_bank], address, off))
      return 0;
   *bank = active_bank;
   return 1;
}

static int push_fc_address_state(analysis_t *a, size_t active_bank,
                                 uint16_t config, uint16_t address,
                                 const abstract_state_t *state)
{
   size_t bank, off;
   if (!fc_map_address(a, active_bank, address, &bank, &off)) return 1;
   return push_work_state_ctx(a, bank, off, state, address, config);
}

static int push_e0_address_state(analysis_t *a, uint16_t config,
                                 uint16_t address,
                                 const abstract_state_t *state)
{
   size_t bank, off;
   if (!e0_map_address(a, config, address, &bank, &off)) return 1;
   return push_work_state_ctx(a, bank, off, state, address, config);
}

static int push_gl_address_state(analysis_t *a, mapper_config_t config,
                                 uint16_t address,
                                 const abstract_state_t *state)
{
   size_t bank, off;
   /* A RAM-selected GL window is valid execution hardware but has no ROM byte
    * for the static disassembly graph.  Concrete discovery may traverse seeded
    * 6K RAM and later return to ROM; the static path simply stops here. */
   if (!gl_map_address(a, config, address, &bank, &off)) return 1;
   return push_work_state_ctx(a, bank, off, state, address, config);
}

static int push_cm_address_state(analysis_t *a, mapper_config_t config,
                                 uint16_t address,
                                 const abstract_state_t *state)
{
   size_t bank, off;
   /* RAM-selected upper 2K has no ROM instruction byte to enqueue. */
   if (!cm_map_address(a, config, address, &bank, &off)) return 1;
   return push_work_state_ctx(a, bank, off, state, address, config);
}

static int push_e7_address_state(analysis_t *a, uint16_t config,
                                 uint16_t address,
                                 const abstract_state_t *state)
{
   size_t bank, off;
   if (!e7_map_address(a, config, address, &bank, &off)) return 1;
   return push_work_state_ctx(a, bank, off, state, address, config);
}

static int threef_relative_branch_needs_raw(const analysis_t *a, size_t source_bank,
                                              size_t source_off, mapper_config_t config,
                                              uint16_t runtime_pc, int8_t displacement)
{
   size_t target_bank, target_off;
   uint16_t runtime_target;
   uint16_t presentation_pc;
   uint16_t presentation_target;
   uint16_t target_presentation;

   if (!mapper_is_three_family(a->mapper) || source_bank >= a->bank_count) return 0;
   runtime_target = (uint16_t)(runtime_pc + 2u + displacement);
   if (!threef_map_address(a, config, runtime_target, &target_bank, &target_off))
      return 0;

   /* A physical bank in the 3F/3E family can be visible in more than one runtime
    * window.  Most relative branches survive presentation under the bank's
    * canonical .rorg because source and target move by the same mirror delta.
    * The fixed final bank is the exception when it is also selected into the
    * lower window and a branch crosses the $x7FF->$x800 boundary: the runtime
    * branch is perfectly ordinary cartridge flow, but spelling the same bytes
    * at the fixed-bank .rorg can wrap $FFxx->$00xx and invent a non-cartridge
    * target.  In that case no symbolic relative operand represents the physical
    * source/target pair under this one-bank presentation, so preserve the bytes
    * raw instead of printing a misleading branch. */
   presentation_pc = (uint16_t)(a->banks[source_bank].origin + (uint16_t)source_off);
   presentation_target = (uint16_t)(presentation_pc + 2u + displacement);
   target_presentation =
      (uint16_t)(a->banks[target_bank].origin + (uint16_t)target_off);
   return presentation_target != target_presentation;
}

static int gl_relative_branch_needs_raw(const analysis_t *a, size_t source_bank,
                                         size_t source_off, mapper_config_t config,
                                         uint16_t runtime_pc, int8_t displacement)
{
   size_t target_bank, target_off;
   uint16_t runtime_target, presentation_pc, presentation_target, target_presentation;
   if (a->mapper != MAP_GL || source_bank >= a->bank_count) return 0;
   runtime_target = (uint16_t)(runtime_pc + 2u + displacement);
   if (!gl_map_address(a, config, runtime_target, &target_bank, &target_off))
      return 0;
   presentation_pc = (uint16_t)(a->banks[source_bank].origin + (uint16_t)source_off);
   presentation_target = (uint16_t)(presentation_pc + 2u + displacement);
   target_presentation = (uint16_t)(a->banks[target_bank].origin + (uint16_t)target_off);
   return presentation_target != target_presentation;
}

static int push_threef_address_state(analysis_t *a, mapper_config_t config,
                                     uint16_t address,
                                     const abstract_state_t *state)
{
   size_t bank, off;
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   if (a->mapper != MAP_3EPLUS && config == THREEF_CONFIG_UNKNOWN &&
       bus >= 0x1000u && bus < 0x1800u) {
      size_t i;
      for (i = 0; i < a->bank_count; ++i) {
         if (!threef_map_address(a, (uint16_t)i, address, &bank, &off) ||
             !push_work_state_ctx(a, bank, off, state, address, (uint16_t)i))
            return 0;
      }
      return 1;
   }
   if (!threef_map_address(a, config, address, &bank, &off)) return 1;
   return push_work_state_ctx(a, bank, off, state, address, config);
}

static int push_work(analysis_t *a, size_t bank, size_t offset)
{
   abstract_state_t state;
   memset(&state, 0, sizeof(state));
   return push_work_state(a, bank, offset, &state);
}

static int cart_target_offset(const bank_t *b, uint16_t address, size_t *off)
{
   uint16_t bus;
   if (!is_cart_address(address)) return 0;
   if (b->omni_island && (vcsc_omni_ram_address(address) || (address & 0xf000u) != b->origin))
      return 0;
   bus = (uint16_t)(address & 0x1fffu);
   /* CV devotes the lower half of the cartridge window to RAM; unlike a
    * conventional mirrored 2K ROM, its ROM exists only at $1800-$1FFF. */
   if (b->cv_fixed_upper_half && bus < 0x1800u) return 0;
   *off = (size_t)(address & (uint16_t)(b->size - 1u));
   return *off < b->size;
}

static int omni_map_rom(const analysis_t *a, uint16_t address,
                         size_t *bank, size_t *off)
{
   *bank = vcsc_omni_file_offset(address) >> 12;
   return cart_target_offset(&a->banks[*bank], address, off);
}

static int push_omni_address_state(analysis_t *a, uint16_t address,
                                   const abstract_state_t *state, int label)
{
   size_t bank, off;
   if (!omni_map_rom(a, address, &bank, &off)) return 1;
   if (label) mark_label(&a->banks[bank], off);
   return push_work_state_ctx(a, bank, off, state, address, 0u);
}

static int selector_bank(const analysis_t *a, uint16_t address, size_t active, size_t *bank)
{
   mapper_t mapper = a->mapper;
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   if (vcsc_large_4k_selector(mapper, bus, active, a->bank_count, bank)) return 1;
   switch (mapper) {
   case MAP_F8:
   case MAP_DPC:
      if (bus >= 0x1ff8u && bus <= 0x1ff9u) { *bank = bus - 0x1ff8u; return 1; }
      break;
   case MAP_F6:
      if (bus >= 0x1ff6u && bus <= 0x1ff9u) { *bank = bus - 0x1ff6u; return 1; }
      break;
   case MAP_F4:
      if (bus >= 0x1ff4u && bus <= 0x1ffbu) { *bank = bus - 0x1ff4u; return 1; }
      break;
   case MAP_FA:
      if (bus >= 0x1ff8u && bus <= 0x1ffau) { *bank = bus - 0x1ff8u; return 1; }
      break;
   case MAP_FA2:
      if (bus >= 0x1ff5u && bus <= 0x1ffbu) { *bank = bus - 0x1ff5u; return 1; }
      break;
   case MAP_JANE:
      if (bus == 0x1ff0u) { *bank = 0u; return 1; }
      if (bus == 0x1ff1u) { *bank = 1u; return 1; }
      if (bus == 0x1ff8u) { *bank = 2u; return 1; }
      if (bus == 0x1ff9u) { *bank = 3u; return 1; }
      break;
   case MAP_0840:
      switch (bus & 0x1840u) {
      case 0x0800u: *bank = 0u; return 1;
      case 0x0840u: *bank = 1u; return 1;
      default: break;
      }
      break;
   case MAP_UA:
   case MAP_UASW:
      switch (bus & 0x1260u) {
      case 0x0220u: *bank = mapper == MAP_UASW ? 1u : 0u; return 1;
      case 0x0240u: *bank = mapper == MAP_UASW ? 0u : 1u; return 1;
      default: break;
      }
      break;
   case MAP_0FA0:
      switch (bus & 0x16e0u) {
      case 0x06a0u: *bank = 0u; return 1;
      case 0x06c0u: *bank = 1u; return 1;
      default: break;
      }
      break;
   default:
      break;
   }
   return 0;
}

static int resolve_zp_word(const abstract_state_t *state, uint8_t pointer,
                           uint16_t *value)
{
   uint8_t lo, hi;
   if (!state_zp_get(state, pointer, &lo) ||
       !state_zp_get(state, (uint8_t)(pointer + 1u), &hi))
      return 0;
   *value = (uint16_t)(lo | ((uint16_t)hi << 8));
   return 1;
}

static int resolve_effective_address(const abstract_state_t *state,
                                     address_mode_t mode, uint16_t operand,
                                     uint16_t *address)
{
   uint16_t pointer;
   switch (mode) {
   case AM_ZERO_PAGE:
      *address = (uint8_t)operand;
      return 1;
   case AM_ZERO_PAGE_X:
      if (!state->x_known) return 0;
      *address = (uint8_t)((uint8_t)operand + state->x);
      return 1;
   case AM_ZERO_PAGE_Y:
      if (!state->y_known) return 0;
      *address = (uint8_t)((uint8_t)operand + state->y);
      return 1;
   case AM_ABSOLUTE:
      *address = operand;
      return 1;
   case AM_ABSOLUTE_X:
      if (!state->x_known) return 0;
      *address = (uint16_t)(operand + state->x);
      return 1;
   case AM_ABSOLUTE_Y:
      if (!state->y_known) return 0;
      *address = (uint16_t)(operand + state->y);
      return 1;
   case AM_INDEXED_INDIRECT:
      if (!state->x_known ||
          !resolve_zp_word(state,
                           (uint8_t)((uint8_t)operand + state->x), &pointer))
         return 0;
      *address = pointer;
      return 1;
   case AM_INDIRECT_INDEXED:
      if (!resolve_zp_word(state, (uint8_t)operand, &pointer) ||
          !state->y_known)
         return 0;
      *address = (uint16_t)(pointer + state->y);
      return 1;
   default:
      return 0;
   }
}

static int threef_store_value(const abstract_state_t *state, uint8_t opcode,
                              uint8_t *value);

/* Resolve a mapper selector from an instruction that actually performs a
 * memory access.  Keeping this in one place is important: ordinary recursive
 * tracing, speculative-island validation, and mapper-hypothesis testing all
 * need to agree about which physical bank supplies the *next* opcode fetch. */
static int instruction_selector_bank(const analysis_t *a,
                                     const abstract_state_t *state,
                                     uint8_t opcode, address_mode_t mode,
                                     uint16_t operand, size_t active, size_t *bank)
{
   uint16_t effective;
   if (instruction_flow(opcode) != FLOW_NEXT) return 0;
   if (!(opcode_memory_access(opcode) & (ACCESS_READ | ACCESS_WRITE))) return 0;
   if (!resolve_effective_address(state, mode, operand, &effective)) return 0;
   if (a->mapper == MAP_WF8) {
      uint8_t value;
      if ((effective & 0x1fffu) != 0x1ff8u || !threef_store_value(state, opcode, &value)) return 0;
      *bank = (value & 4u) >> 2u;
      return 1;
   }
   return selector_bank(a, effective, active, bank);
}

/* Broad partial-address decoders can be selected by an indexed access even
 * when the abstract index value has been lost at a join (or, notably, while
 * crossing VCSC's stack-based bankcall trampoline).  Ignoring that access
 * makes the hypothesis falsely bank-incomplete.  Do not guess one index:
 * enumerate all 256 hardware possibilities and let the fixed point fork the
 * distinct bank/no-switch continuations. Also allow this for the large 4K
 * mappers: their topology was declared by a tag or override, not inferred
 * from arbitrary indexed ROM traffic. */
static int broad_indexed_selector_possibilities(const analysis_t *a,
                                                const abstract_state_t *state,
                                                uint8_t opcode,
                                                address_mode_t mode,
                                                uint16_t operand, size_t active,
                                                uint64_t *bank_mask,
                                                int *no_selector)
{
   unsigned i;
   int unknown_index = 0;
   uint64_t mask = 0u;
   int none = 0;

   if (a->mapper == MAP_WF8) {
      uint8_t value;
      uint16_t effective;
      if (instruction_flow(opcode) != FLOW_NEXT || !(opcode_memory_access(opcode) & ACCESS_WRITE)) return 0;
      if (resolve_effective_address(state, mode, operand, &effective)) {
         if ((effective & 0x1fffu) != 0x1ff8u || threef_store_value(state, opcode, &value)) return 0;
         mask = 3u; /* Unknown value or RMW: either data bit is possible. */
      } else {
         if (mode != AM_ABSOLUTE_X && mode != AM_ABSOLUTE_Y) return 0;
         for (i = 0u; i < 256u; ++i)
            if (((operand + i) & 0x1fffu) == 0x1ff8u) { mask = 3u; break; }
         if (!mask) return 0;
         none = 1;
      }
      if (bank_mask) *bank_mask = mask;
      if (no_selector) *no_selector = none;
      return 1;
   }
   if (a->mapper != MAP_0840 && a->mapper != MAP_UA &&
       a->mapper != MAP_UASW && a->mapper != MAP_0FA0 &&
       large_4k_index(a->mapper) == LARGE_4K_COUNT)
      return 0;
   if (instruction_flow(opcode) != FLOW_NEXT ||
       !(opcode_memory_access(opcode) & (ACCESS_READ | ACCESS_WRITE)))
      return 0;
   if (mode == AM_ABSOLUTE_X) unknown_index = !state->x_known;
   else if (mode == AM_ABSOLUTE_Y) unknown_index = !state->y_known;
   if (!unknown_index) return 0;

   for (i = 0u; i < 256u; ++i) {
      size_t bank;
      uint16_t effective = (uint16_t)(operand + i);
      if (selector_bank(a, effective, active, &bank) && bank < a->bank_count) {
         if (bank < 64u) mask |= UINT64_C(1) << bank;
      }
      else none = 1;
   }
   if (mask == 0u) return 0;
   if (bank_mask) *bank_mask = mask;
   if (no_selector) *no_selector = none;
   return 1;
}

/* F0 is unlike the ordinary hotspot mappers: $1FF0 does not select a named
 * bank, it advances from the currently visible physical bank.  The value from
 * a read comes from the old bank and only the following CPU cycle sees the
 * incremented mapping. */
static int f0_instruction_transition(const analysis_t *a,
                                     const abstract_state_t *state,
                                     uint8_t opcode, address_mode_t mode,
                                     uint16_t operand, size_t current_bank,
                                     size_t *next_bank)
{
   uint16_t effective;
   if (a->mapper != MAP_F0 || current_bank >= 16u ||
       instruction_flow(opcode) != FLOW_NEXT ||
       !(opcode_memory_access(opcode) & (ACCESS_READ | ACCESS_WRITE)) ||
       !resolve_effective_address(state, mode, operand, &effective) ||
       (effective & 0x1fffu) != 0x1ff0u)
      return 0;
   *next_bank = (current_bank + 1u) & 0x0fu;
   return 1;
}

static int threef_store_value(const abstract_state_t *state, uint8_t opcode,
                              uint8_t *value)
{
   switch (opcode) {
   case 0x81: case 0x85: case 0x8d: case 0x91: case 0x95: case 0x99: case 0x9d:
      if (!state->a_known) return 0;
      *value = state->a;
      return 1;
   case 0x86: case 0x8e: case 0x96:
      if (!state->x_known) return 0;
      *value = state->x;
      return 1;
   case 0x84: case 0x8c: case 0x94:
      if (!state->y_known) return 0;
      *value = state->y;
      return 1;
   case 0x83: case 0x87: case 0x8f: case 0x97: /* SAX */
      if (!state->a_known || !state->x_known) return 0;
      *value = (uint8_t)(state->a & state->x); return 1;
   default:
      return 0;
   }
}

static int cm_instruction_transition(const analysis_t *a,
                                     const abstract_state_t *state,
                                     uint8_t opcode, address_mode_t mode,
                                     uint16_t operand,
                                     mapper_config_t *next_config)
{
   uint16_t effective;
   uint8_t value = 0u, mask = 0u;
   if (a->mapper != MAP_CM || instruction_flow(opcode) != FLOW_NEXT ||
       !(opcode_memory_access(opcode) & ACCESS_WRITE) ||
       !resolve_effective_address(state, mode, operand, &effective) ||
       !cm_swcha_address(effective))
      return 0;
   switch (opcode) {
   case 0x81: case 0x85: case 0x8d: case 0x91: case 0x95: case 0x99: case 0x9d:
      value = state->a; mask = state->a_known_mask; break;
   case 0x86: case 0x8e: case 0x96:
      value = state->x; mask = state->x_known_mask; break;
   case 0x84: case 0x8c: case 0x94:
      value = state->y; mask = state->y_known_mask; break;
   case 0x83: case 0x87: case 0x8f: case 0x97: /* SAX */
      value = (uint8_t)(state->a & state->x);
      /* A known zero or X known zero fixes a result bit at zero; a one is
       * known only when both source bits are known ones. */
      mask = (uint8_t)((state->a_known_mask & state->x_known_mask) |
                       (state->a_known_mask & (uint8_t)~state->a) |
                       (state->x_known_mask & (uint8_t)~state->x));
      break;
   default:
      break;
   }
   *next_config = cm_config_make(value, mask);
   return 1;
}

/* FC has a two-stage target latch.  Writes to $1FF8 replace the low two
 * bits; writes to $1FF9 add the high contribution when it is representable,
 * matching Stella's special fallback for oversized high values.  Nothing
 * becomes visible until an access (read or write) to $1FFC commits the target.
 * This function describes the mapper-state effect of one decoded instruction;
 * the caller decides which physical bank supplies the following opcode. */
static int fc_instruction_transition(const analysis_t *a,
                                     const abstract_state_t *state,
                                     uint8_t opcode, address_mode_t mode,
                                     uint16_t operand, uint16_t current_config,
                                     uint16_t *next_config, int *commit,
                                     int *value_known)
{
   uint16_t effective, bus;
   unsigned access;
   uint8_t value;
   unsigned high;

   if (a->mapper != MAP_FC || instruction_flow(opcode) != FLOW_NEXT)
      return 0;
   access = opcode_memory_access(opcode);
   if (!(access & (ACCESS_READ | ACCESS_WRITE)) ||
       !resolve_effective_address(state, mode, operand, &effective))
      return 0;
   bus = (uint16_t)(effective & 0x1fffu);
   *next_config = current_config;
   *commit = 0;
   *value_known = 0;

   if ((bus == 0x1ff8u || bus == 0x1ff9u) && (access & ACCESS_WRITE)) {
      *value_known = threef_store_value(state, opcode, &value);
      if (!*value_known) {
         *next_config = FC_CONFIG_UNKNOWN;
         return 1;
      }
      if (bus == 0x1ff8u) {
         *next_config = (uint16_t)(value & 0x03u);
         return 1;
      }
      high = (unsigned)value << 2;
      if (high < a->bank_count) {
         if (current_config == FC_CONFIG_UNKNOWN)
            *next_config = FC_CONFIG_UNKNOWN;
         else
            *next_config = (uint16_t)(((unsigned)current_config + high) % a->bank_count);
      }
      else
         *next_config = (uint16_t)(value % a->bank_count);
      return 1;
   }

   if (bus == 0x1ffcu) {
      *commit = 1;
      return 1;
   }
   return 0;
}

/* 3F hardware watches every poke in TIA $00-$3F and selects the lower 2K
 * ROM bank from the value on the data bus.  3E and 3EX narrow switching to the
 * exact $3F and $3E selectors; writing $3E maps one external 1K RAM bank
 * into the lower 2K as split read/write aliases. Ordinary TIA
 * traffic therefore changes state only for 3F.  exact_ref is mapper evidence;
 * ram_ref identifies the 3E RAM selector specifically. */
static int three_write_selector(const analysis_t *a,
                                const abstract_state_t *state,
                                uint8_t opcode, address_mode_t mode,
                                uint16_t operand, int *value_known,
                                mapper_config_t *new_config, int *exact_ref,
                                int *ram_ref)
{
   uint16_t effective;
   uint8_t value;
   uint16_t bus;
   if (!mapper_is_three_family(a->mapper) ||
       instruction_flow(opcode) != FLOW_NEXT) return 0;
   if (!(opcode_memory_access(opcode) & ACCESS_WRITE)) return 0;
   if (!resolve_effective_address(state, mode, operand, &effective)) return 0;
   bus = (uint16_t)(effective & 0x1fffu);
   *exact_ref = 0;
   *ram_ref = 0;
   if (a->mapper == MAP_3F) {
      if (bus > 0x003fu) return 0;
      *exact_ref = bus == 0x003fu;
   }
   else {
      if (bus != 0x003eu && bus != 0x003fu) return 0;
      *exact_ref = 1;
      *ram_ref = bus == 0x003eu;
   }
   *value_known = threef_store_value(state, opcode, &value);
   if (a->mapper == MAP_3EPLUS) {
      if (*value_known)
         *new_config = threeeplus_select(*new_config, value >> 6,
                                         (value & 0x3fu) | (*ram_ref ? THREEEPLUS_RAM_FLAG : 0u));
      else
         *new_config = THREEEPLUS_UNKNOWN_CONFIG;
      return 1;
   }
   if (!*value_known) *new_config = THREEF_CONFIG_UNKNOWN;
   if (*value_known) {
      if (mapper_has_threee_lower_ram(a->mapper) && *ram_ref)
         *new_config = threee_ram_config(a, value);
      else if (a->mapper == MAP_3EX && value >= a->bank_count)
         /* Stella's combined ROM/RAM bank index also handles high $3F values. */
         *new_config = threee_ram_config(a, (uint8_t)(value - a->bank_count));
      else
         *new_config = a->bank_count ? (uint16_t)(value % a->bank_count) : 0u;
   }
   return 1;
}

static int superchip_layout_signature(const analysis_t *a)
{
   size_t bank;

   /* F8SC/F6SC/F4SC dumps conventionally carry the 128 bytes hidden by the
    * write alias twice at the start of every 4K physical bank.  This is
    * structural evidence, not ordinary ROM-read evidence: require the pattern
    * in every bank, and do not use it for a lone 4K image where an unused
    * 256-byte prefix would be much easier to hit accidentally. */
   if (!(a->mapper == MAP_F8 || a->mapper == MAP_F6 || a->mapper == MAP_F4))
      return 0;
   if (a->bank_size != 0x1000u || a->bank_count < 2u) return 0;
   for (bank = 0; bank < a->bank_count; ++bank) {
      const uint8_t *p = a->rom + bank * a->bank_size;
      if (memcmp(p, p + 0x80u, 0x80u) != 0) return 0;
   }
   return 1;
}

static int superchip_tail_signature(const analysis_t *a)
{
   const uint8_t *p;
   size_t large = large_4k_index(a->mapper);
   if (a->ignore_signature || a->rom_size < 8u) return 0;
   p = a->rom + a->rom_size - 8u;
   if (large < LARGE_4K_COUNT)
      return large_4k_mappers[large].sc_tag && memcmp(p, large_4k_mappers[large].sc_tag, 4u) == 0;
   if (a->mapper == MAP_4K) {
      /* Stella's historical 4KSC convention stores ASCII "SC" in the
       * otherwise-unused 6507 NMI vector bytes at $FFFA-$FFFB.  VCSC's
       * newer "4KSC" declaration at $FFF8-$FFFB deliberately ends in the
       * same marker, so accept either spelling as explicit 4KSC metadata. */
      return memcmp(p, "4KSC", 4u) == 0 ||
             (p[2] == (uint8_t)'S' && p[3] == (uint8_t)'C');
   }
   if (a->mapper == MAP_F8) return memcmp(p, "F8SC", 4u) == 0;
   if (a->mapper == MAP_F6) return memcmp(p, "F6SC", 4u) == 0;
   if (a->mapper == MAP_F4) return memcmp(p, "F4SC", 4u) == 0;
   return 0;
}

static unsigned superchip_paired_offsets(const analysis_t *a)
{
   unsigned i, pairs = 0u;
   for (i = 0u; i < 0x80u; ++i)
      if (a->superchip_write_offsets[i] && a->superchip_read_offsets[i])
         ++pairs;
   return pairs;
}

static int superchip_active(const analysis_t *a)
{
   if (a->mapper == MAP_OMNI) return 0;
   /* Detached speculative code is analyzed under the cartridge hardware model
    * established before speculation began.  Speculative SC accesses/conflicts
    * may be useful for presentation, but may not change the RAM/ROM mapping of
    * later instructions in the same speculative phase. */
   if (a->speculative_phase)
      return a->speculative_superchip_active;

   if (a->mapper_overridden && a->superchip_override >= 0)
      return a->superchip_override != 0;

   /* Deliberate VCSC metadata is an explicit hardware declaration. */
   if (superchip_tail_signature(a)) return 1;
   /* For these mappers the plain tag declares the absence of an overlay. */
   if (large_4k_index(a->mapper) < LARGE_4K_COUNT) {
      /* The trace-only mode cannot rely on the tag. Require direction-correct
       * activity at a matching offset, not just two arbitrary cartridge reads. */
      return a->ignore_signature && (a->mapper == MAP_BF || a->mapper == MAP_DF ||
                                    a->mapper == MAP_EF) &&
             a->superchip_exec_conflicts == 0 && superchip_paired_offsets(a) != 0u;
   }

   /* Only established control flow contributes contradictions, so these cannot
    * be manufactured by a speculative interpretation of detached data.  Code
    * execution through the SC write alias is incompatible with an active RAM
    * overlay.  RMW is deliberately *not* contradictory: real split RAM permits
    * it, with alias-dependent side effects described below. */
   if (a->superchip_exec_conflicts != 0)
      return 0;

   /* The conventional duplicated hidden-window dump layout is strong raw-image
    * evidence for banked SC cartridges. */
   if (superchip_layout_signature(a)) return 1;

   /* A plain F8/F6/F4 ROM may legally write arbitrary cartridge addresses, so
    * a store into $x000-$x07F is not sufficient evidence by itself.  Semantic
    * SC inference requires established accesses to both halves of the split RAM:
    * at least one resolved write through $x000-$x07F and at least one resolved
    * read through $x080-$x0FF.  They need not touch the same byte; the paired
    * offset count is retained as stronger diagnostic evidence, not a requirement.
    * Speculative islands contribute neither positive nor negative SC evidence. */
   return a->superchip_write_refs != 0 && a->superchip_read_refs != 0;
}

typedef struct {
   uint16_t read_start;
   uint16_t write_start;
   uint16_t size;
} split_ram_layout_t;

/* Return the native split-address cartridge RAM layout for mappers where RAM
 * is an inherent part of the mapper.  Superchip is deliberately excluded:
 * F8/F6/F4/4K first need independent evidence before the optional SC overlay
 * is considered active. */
static int native_split_ram_layout(const analysis_t *a, split_ram_layout_t *ram)
{
   switch (a->mapper) {
   case MAP_FA:
   case MAP_FA2:
      ram->write_start = 0x1000u;
      ram->read_start = 0x1100u;
      ram->size = 0x0100u;
      return 1;
   case MAP_CV:
      ram->read_start = 0x1000u;
      ram->write_start = 0x1400u;
      ram->size = 0x0400u;
      return 1;
   case MAP_WD:
   case MAP_WDSW:
      ram->read_start = 0x1000u;
      ram->write_start = 0x1040u;
      ram->size = 0x0040u;
      return 1;
   default:
      return 0;
   }
}

static int split_ram_port_contains(const split_ram_layout_t *ram,
                                   uint16_t address)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   return (bus >= ram->read_start &&
           (uint32_t)bus < (uint32_t)ram->read_start + ram->size) ||
          (bus >= ram->write_start &&
           (uint32_t)bus < (uint32_t)ram->write_start + ram->size);
}

static int fa_ram_address(const analysis_t *a, uint16_t address)
{
   split_ram_layout_t ram;
   return (a->mapper == MAP_FA || a->mapper == MAP_FA2) && native_split_ram_layout(a, &ram) &&
          split_ram_port_contains(&ram, address);
}

typedef enum {
   CARTRAM_PORT_NONE,
   CARTRAM_PORT_READ_ALIAS,
   CARTRAM_PORT_WRITE_ALIAS,
   CARTRAM_PORT_SYMMETRIC
} cartram_port_kind_t;

/* Describe the physical cartridge-RAM byte selected by an address, independent
 * of the CPU operation currently using that address.  Split read/write aliases
 * collapse onto one backing key.  This is intentionally more precise than
 * cartram_provenance_key(): callers that model read-side effects need to know
 * whether the CPU touched the write alias even though the operation itself was
 * a read. */
static cartram_port_kind_t cartram_port_info(const analysis_t *a,
                                             mapper_config_t mapper_config,
                                             uint16_t address,
                                             uint32_t *key)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   uint32_t region = 0u, bank = 0u, off = 0u;
   split_ram_layout_t ram;
   cartram_port_kind_t kind = CARTRAM_PORT_NONE;

   if (a->mapper == MAP_OMNI) {
      if (!vcsc_omni_ram_address(address)) return CARTRAM_PORT_NONE;
      if (key) *key = 1u + (8u << 20) + (address & 0x0fffu);
      return CARTRAM_PORT_SYMMETRIC;
   }

   if (superchip_active(a)) {
      if (bus >= 0x1000u && bus <= 0x107fu) {
         region = 2u; off = (uint32_t)(bus - 0x1000u);
         kind = CARTRAM_PORT_WRITE_ALIAS;
      }
      else if (bus >= 0x1080u && bus <= 0x10ffu) {
         region = 2u; off = (uint32_t)(bus - 0x1080u);
         kind = CARTRAM_PORT_READ_ALIAS;
      }
   }

   if (kind == CARTRAM_PORT_NONE && native_split_ram_layout(a, &ram)) {
      if (bus >= ram.write_start &&
          (uint32_t)bus < (uint32_t)ram.write_start + ram.size) {
         region = 1u; off = (uint32_t)(bus - ram.write_start);
         kind = CARTRAM_PORT_WRITE_ALIAS;
      }
      else if (bus >= ram.read_start &&
               (uint32_t)bus < (uint32_t)ram.read_start + ram.size) {
         region = 1u; off = (uint32_t)(bus - ram.read_start);
         kind = CARTRAM_PORT_READ_ALIAS;
      }
   }

   if (kind == CARTRAM_PORT_NONE && a->mapper == MAP_E7) {
      if (e7_lower_is_ram(a, mapper_config)) {
         if (bus >= 0x1000u && bus < 0x1400u) {
            region = 3u; off = (uint32_t)(bus - 0x1000u);
            kind = CARTRAM_PORT_WRITE_ALIAS;
         }
         else if (bus >= 0x1400u && bus < 0x1800u) {
            region = 3u; off = (uint32_t)(bus - 0x1400u);
            kind = CARTRAM_PORT_READ_ALIAS;
         }
      }
      if (kind == CARTRAM_PORT_NONE) {
         if (bus >= 0x1800u && bus < 0x1900u) {
            region = 4u; bank = e7_config_ram(mapper_config);
            off = (uint32_t)(bus - 0x1800u);
            kind = CARTRAM_PORT_WRITE_ALIAS;
         }
         else if (bus >= 0x1900u && bus < 0x1a00u) {
            region = 4u; bank = e7_config_ram(mapper_config);
            off = (uint32_t)(bus - 0x1900u);
            kind = CARTRAM_PORT_READ_ALIAS;
         }
      }
   }

   if (kind == CARTRAM_PORT_NONE && mapper_has_threee_lower_ram(a->mapper) &&
       threee_config_is_ram(mapper_config)) {
      if (bus >= 0x1400u && bus < 0x1800u) {
         region = 5u; bank = (uint32_t)(mapper_config & 0x7fffu);
         off = (uint32_t)(bus - 0x1400u);
         kind = CARTRAM_PORT_WRITE_ALIAS;
      }
      else if (bus >= 0x1000u && bus < 0x1400u) {
         region = 5u; bank = (uint32_t)(mapper_config & 0x7fffu);
         off = (uint32_t)(bus - 0x1000u);
         kind = CARTRAM_PORT_READ_ALIAS;
      }
   }

   /* GL's selected RAM segment is not modeled as a split-direction alias in
    * the provenance engine.  Preserve its existing symmetric behavior. */
   if (kind == CARTRAM_PORT_NONE && a->mapper == MAP_GL && bus >= 0x1000u) {
      unsigned segment = (unsigned)((bus - 0x1000u) >> 10);
      if (segment < 4u) {
         unsigned selection = gl_config_bank(mapper_config, segment);
         if (selection >= 4u) {
            region = 6u; bank = (uint32_t)(selection - 4u);
            off = (uint32_t)(bus & 0x03ffu);
            kind = CARTRAM_PORT_SYMMETRIC;
         }
      }
   }

   if (kind == CARTRAM_PORT_NONE && a->mapper == MAP_3EPLUS && bus >= 0x1000u) {
      unsigned selection = threeeplus_selection(mapper_config, bus);
      if (selection >= THREEEPLUS_RAM_FLAG && selection < 0x80u) {
         region = 7u; bank = selection & 0x3fu;
         off = bus & 0x01ffu;
         kind = (bus & 0x0200u) ? CARTRAM_PORT_WRITE_ALIAS : CARTRAM_PORT_READ_ALIAS;
      }
   }

   if (kind == CARTRAM_PORT_NONE) return kind;
   if (key) *key = 1u + (region << 20) + (bank << 10) + off;
   return kind;
}

static size_t rom_hidden_prefix(const analysis_t *a)
{
   if (a->mapper == MAP_FA || a->mapper == MAP_FA2) return 0x200u;
   if (superchip_active(a)) return 0x100u;
   return 0u;
}

static int rom_offset_hidden(const analysis_t *a, size_t off)
{
   return off < rom_hidden_prefix(a);
}

static int dpc_register_address(const analysis_t *a, uint16_t address)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   return a->mapper == MAP_DPC && bus >= 0x1000u && bus <= 0x107fu;
}

static int eff_sda_address(const analysis_t *a, uint16_t address)
{
   return a->mapper == MAP_EFF && (address & 0x1fffu) == 0x1ff4u;
}

/* OMNI is direct-addressed. BF/DF/EF select before returning the ROM byte.
 * X07 switches on the console bus, so its selector reads are not ROM. */
static size_t rom_read_bank(const analysis_t *a, size_t bank, uint16_t address)
{
   size_t next;
   if (a->mapper == MAP_OMNI) return vcsc_omni_file_offset(address) >> 12;
   if (is_cart_address(address) && vcsc_large_4k_selector(a->mapper, address, bank, a->bank_count, &next))
      return next;
   return bank;
}

/* RIOT RAM occupies only the $80-$FF half of zero page and is mirrored into
 * the corresponding half of page one (and elsewhere through the 6507's
 * partial decode).  Keeping the abstract RAM image indexed by its canonical
 * $80-$FF address lets ordinary zero-page accesses and stack-page aliases
 * meet in the same state.  TIA registers at $00-$7F are deliberately *not*
 * abstract RAM. */
static int state_riot_ram_alias(uint16_t address, uint8_t *canonical)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   if ((bus & 0x1280u) != 0x0080u) return 0;
   *canonical = (uint8_t)(0x80u | (bus & 0x007fu));
   return 1;
}

static provenance_t provenance_rom_source(const analysis_t *a, size_t bank,
                                            size_t off)
{
   size_t analysis_off, physical_off;
   if (bank >= a->bank_count || off >= a->banks[bank].size) return PROVENANCE_NONE;
   analysis_off = a->banks[bank].file_offset + off;
   if (analysis_off >= a->rom_size) return PROVENANCE_NONE;
   physical_off = analysis_off;
   if (a->duplicate_copy_offsets && analysis_off < a->duplicate_unique_size) {
      size_t p = duplicate_provenance_offset(a, analysis_off, 0u);
      if (p != SIZE_MAX) physical_off = p;
   }
   if (physical_off >= (size_t)UINT32_MAX) return PROVENANCE_NONE;
   return (provenance_t)(physical_off + 1u);
}

/* Return a path-local key for a physical cartridge-RAM byte.  Read/write
 * aliases deliberately collapse to the same key.  This is provenance only:
 * it does not claim the RAM value itself is known. */
static int cartram_provenance_key(const analysis_t *a,
                                  mapper_config_t mapper_config,
                                  uint16_t address, int write,
                                  uint32_t *key)
{
   cartram_port_kind_t kind = cartram_port_info(a, mapper_config, address, key);
   if (write)
      return kind == CARTRAM_PORT_WRITE_ALIAS || kind == CARTRAM_PORT_SYMMETRIC;
   return kind == CARTRAM_PORT_READ_ALIAS || kind == CARTRAM_PORT_SYMMETRIC;
}


static provenance_t state_operand_provenance(const analysis_t *a, size_t bank,
                                             mapper_config_t mapper_config,
                                             const abstract_state_t *state,
                                             address_mode_t mode, uint16_t operand,
                                             provenance_t immediate_source)
{
   uint16_t address;
   uint8_t ram_address, value;
   size_t src_bank, src_off;
   uint16_t bus;
   if (mode == AM_IMMEDIATE) return immediate_source;
   if (!resolve_effective_address(state, mode, operand, &address)) return PROVENANCE_NONE;
   address = vcsc_mapper_device_bus(a->mapper, address, a->bank_count);
   if (state_riot_ram_alias(address, &ram_address))
      return state->zp_source[ram_address];
   bus = (uint16_t)(address & 0x1fffu);
   {
      uint32_t ram_key;
      cartram_port_kind_t ram_port =
         cartram_port_info(a, mapper_config, address, &ram_key);
      if (ram_port == CARTRAM_PORT_READ_ALIAS ||
          ram_port == CARTRAM_PORT_SYMMETRIC)
         return state_cartram_get_source(state, ram_key);
      /* A read from a split-RAM write alias is an RWP side effect, not a
       * fall-through ROM read.  Its value is unpredictable and the backing
       * RAM provenance is invalidated separately by the transfer step. */
      if (ram_port == CARTRAM_PORT_WRITE_ALIAS) return PROVENANCE_NONE;
   }
   if (dpc_register_address(a, address) || fa_ram_address(a, address) || eff_sda_address(a, address))
      return PROVENANCE_NONE;
   if (superchip_active(a) && bus >= 0x1080u && bus <= 0x10ffu)
      return PROVENANCE_NONE;
   if (a->mapper == MAP_E7 && e7_ram_port(a, mapper_config, address))
      return PROVENANCE_NONE;
   if (mapper_has_threee_lower_ram(a->mapper) && threee_config_is_ram(mapper_config) &&
       threee_ram_port(mapper_config, address))
      return PROVENANCE_NONE;
   if (a->mapper == MAP_GL && gl_intercepted_read(address))
      return PROVENANCE_NONE;
   if (!mapped_rom_byte(a, rom_read_bank(a, bank, address), mapper_config, address, &value, &src_bank, &src_off))
      return PROVENANCE_NONE;
   return provenance_rom_source(a, src_bank, src_off);
}

static display_provenance_t state_operand_display_provenance(
   const analysis_t *a, size_t bank, mapper_config_t mapper_config,
   const abstract_state_t *state, address_mode_t mode, uint16_t operand,
   provenance_t immediate_source)
{
   uint16_t address;
   uint8_t ram_address, value;
   size_t src_bank, src_off;
   uint16_t bus;
   if (mode == AM_IMMEDIATE)
      return display_provenance_single(immediate_source);
   if (!resolve_effective_address(state, mode, operand, &address))
      return display_provenance_none();
   address = vcsc_mapper_device_bus(a->mapper, address, a->bank_count);
   if (state_riot_ram_alias(address, &ram_address))
      return state_zp_get_display_source(state, ram_address);
   bus = (uint16_t)(address & 0x1fffu);
   {
      uint32_t ram_key;
      cartram_port_kind_t ram_port =
         cartram_port_info(a, mapper_config, address, &ram_key);
      if (ram_port == CARTRAM_PORT_READ_ALIAS ||
          ram_port == CARTRAM_PORT_SYMMETRIC)
         return state_cartram_get_display_source(state, ram_key);
      if (ram_port == CARTRAM_PORT_WRITE_ALIAS)
         return display_provenance_none();
   }
   if (dpc_register_address(a, address) || fa_ram_address(a, address) || eff_sda_address(a, address))
      return display_provenance_none();
   if (superchip_active(a) && bus >= 0x1080u && bus <= 0x10ffu)
      return display_provenance_none();
   if (a->mapper == MAP_E7 && e7_ram_port(a, mapper_config, address))
      return display_provenance_none();
   if (mapper_has_threee_lower_ram(a->mapper) && threee_config_is_ram(mapper_config) &&
       threee_ram_port(mapper_config, address))
      return display_provenance_none();
   if (a->mapper == MAP_GL && gl_intercepted_read(address))
      return display_provenance_none();
   if (!mapped_rom_byte(a, rom_read_bank(a, bank, address), mapper_config, address, &value, &src_bank, &src_off))
      return display_provenance_none();
   return display_provenance_single(provenance_rom_source(a, src_bank, src_off));
}

static int state_read_byte(const analysis_t *a, size_t bank,
                           mapper_config_t mapper_config,
                           const abstract_state_t *state, uint16_t address,
                           uint8_t *value)
{
   uint8_t ram_address;
   size_t off;
   address = vcsc_mapper_device_bus(a->mapper, address, a->bank_count);
   if ((a->mapper == MAP_GL && gl_intercepted_read(address)) || eff_sda_address(a, address))
      return 0;
   if (state_riot_ram_alias(address, &ram_address))
      return state_zp_get(state, ram_address, value);
   /* Cartridge RAM values are not tracked here.  In particular, a split-RAM
    * write alias must never fall through to physical ROM hidden beneath it:
    * an RWP read is unpredictable and destructive. */
   if (cartram_port_info(a, mapper_config, address, NULL) != CARTRAM_PORT_NONE)
      return 0;
   if (a->mapper == MAP_CM && (address & 0x1fffu) >= 0x1800u &&
       (!cm_config_bits_known(mapper_config, 0x10u) ||
        cm_ram_enabled(mapper_config)))
      return 0;
   if (mapper_is_wd_family(a->mapper) || a->mapper == MAP_FC ||
       a->mapper == MAP_E0 || a->mapper == MAP_GL || a->mapper == MAP_E7 ||
       mapper_is_three_family(a->mapper)) return 0;
   bank = rom_read_bank(a, bank, address);
   if (bank >= a->bank_count || !cart_target_offset(&a->banks[bank], address, &off))
      return 0;
   if (dpc_register_address(a, address) || fa_ram_address(a, address)) return 0;
   /* Once Superchip evidence exists, its read window is RAM rather than ROM. */
   if (superchip_active(a) && ((address & 0x1fffu) >= 0x1080u) &&
       ((address & 0x1fffu) <= 0x10ffu))
      return 0;
   *value = a->rom[a->banks[bank].file_offset + off];
   return 1;
}

static int state_read_operand(const analysis_t *a, size_t bank,
                              mapper_config_t mapper_config,
                              const abstract_state_t *state,
                              address_mode_t mode, uint16_t operand,
                              uint8_t *value)
{
   uint16_t address;
   if (mode == AM_IMMEDIATE) {
      *value = (uint8_t)operand;
      return 1;
   }
   if (!resolve_effective_address(state, mode, operand, &address)) return 0;
   return state_read_byte(a, bank, mapper_config, state, address, value);
}

static int known_store_value(uint8_t opcode, const abstract_state_t *state,
                             uint8_t *value)
{
   const char *mnemonic = opcode_mnemonics[opcode];
   if (strcmp(mnemonic, "STA") == 0) {
      if (!state->a_known) return 0;
      *value = state->a;
      return 1;
   }
   if (strcmp(mnemonic, "STX") == 0) {
      if (!state->x_known) return 0;
      *value = state->x;
      return 1;
   }
   if (strcmp(mnemonic, "STY") == 0) {
      if (!state->y_known) return 0;
      *value = state->y;
      return 1;
   }
   return 0;
}

static provenance_t known_store_provenance(uint8_t opcode,
                                             const abstract_state_t *state)
{
   const char *mnemonic = opcode_mnemonics[opcode];
   if (strcmp(mnemonic, "STA") == 0) return state->a_source;
   if (strcmp(mnemonic, "STX") == 0) return state->x_source;
   if (strcmp(mnemonic, "STY") == 0) return state->y_source;
   return PROVENANCE_NONE;
}

static display_provenance_t known_store_display_provenance(
   uint8_t opcode, const abstract_state_t *state)
{
   const char *mnemonic = opcode_mnemonics[opcode];
   if (strcmp(mnemonic, "STA") == 0) return state->a_display_source;
   if (strcmp(mnemonic, "STX") == 0) return state->x_display_source;
   if (strcmp(mnemonic, "STY") == 0) return state->y_display_source;
   return display_provenance_none();
}

static int cartram_has_read_from_write_side_effect(const analysis_t *a,
                                                   mapper_config_t mapper_config)
{
   split_ram_layout_t ram;
   if (superchip_active(a)) return 1;
   if (native_split_ram_layout(a, &ram)) return 1;
   if (a->mapper == MAP_E7) return 1;
   if (mapper_has_threee_lower_ram(a->mapper) && threee_config_is_ram(mapper_config)) return 1;
   return 0;
}

/* Reading a split-RAM write alias is not a harmless alternate spelling.  Real
 * hardware returns an unpredictable read-from-write-port value and stores that
 * value into the addressed RAM byte.  The read value therefore has no usable
 * provenance, and the previous backing-byte provenance is destroyed.  Writes
 * to the read alias are handled separately as ignored writes.
 *
 * If an absolute index is unknown, enumerate all 256 possible effective
 * addresses and invalidate only backing bytes whose write aliases are in that
 * range.  Unknown indirect addressing can reach any cartridge address, so an
 * active split-RAM mapper must conservatively lose all sparse cartridge-RAM
 * provenance. */
static void state_apply_memory_read_side_effect(const analysis_t *a,
                                                mapper_config_t mapper_config,
                                                const abstract_state_t *input,
                                                abstract_state_t *output,
                                                uint8_t opcode,
                                                address_mode_t mode,
                                                uint16_t operand)
{
   uint16_t address;
   uint32_t key;
   cartram_port_kind_t kind;
   unsigned access = opcode_memory_access(opcode);
   unsigned i;

   if (!(access & ACCESS_READ)) return;
   if (resolve_effective_address(input, mode, operand, &address)) {
      kind = cartram_port_info(a, mapper_config, address, &key);
      if (kind != CARTRAM_PORT_WRITE_ALIAS) return;
      state_cartram_set_source(output, key, PROVENANCE_NONE);
      state_cartram_set_display_source(output, key, display_provenance_none());
      return;
   }

   if (mode == AM_ABSOLUTE_X || mode == AM_ABSOLUTE_Y) {
      for (i = 0u; i < 256u; ++i) {
         address = (uint16_t)(operand + i);
         kind = cartram_port_info(a, mapper_config, address, &key);
         if (kind == CARTRAM_PORT_WRITE_ALIAS) {
            state_cartram_set_source(output, key, PROVENANCE_NONE);
            state_cartram_set_display_source(output, key,
                                              display_provenance_none());
         }
      }
      return;
   }

   if ((mode == AM_INDEXED_INDIRECT || mode == AM_INDIRECT_INDEXED) &&
       cartram_has_read_from_write_side_effect(a, mapper_config)) {
      state_cartram_clear_sources(output);
      state_cartram_clear_display_sources(output);
   }
}

static void state_apply_memory_write(const analysis_t *a,
                                     mapper_config_t mapper_config,
                                     const abstract_state_t *input,
                                     abstract_state_t *output,
                                     uint8_t opcode, address_mode_t mode,
                                     uint16_t operand)
{
   uint16_t address;
   uint8_t ram_address;
   uint8_t value;
   uint8_t old_value;
   unsigned access = opcode_memory_access(opcode);
   const char *m = opcode_mnemonics[opcode];
   if (!(access & ACCESS_WRITE)) return;
   if (!resolve_effective_address(input, mode, operand, &address)) {
      if (mode == AM_ABSOLUTE_X || mode == AM_ABSOLUTE_Y) {
         unsigned i;
         for (i = 0u; i < 256u; ++i) {
            uint8_t possible_riot;
            uint32_t possible_key;
            cartram_port_kind_t possible_port;
            uint16_t possible = (uint16_t)(operand + i);
            if (state_riot_ram_alias(possible, &possible_riot)) {
               state_zp_set_unknown(output, possible_riot);
               state_zp_set_display_source(output, possible_riot,
                                           display_provenance_none());
            }
            possible_port = cartram_port_info(a, mapper_config, possible,
                                              &possible_key);
            if (possible_port == CARTRAM_PORT_WRITE_ALIAS ||
                possible_port == CARTRAM_PORT_SYMMETRIC) {
               /* Exactly one unknown index is used at runtime; therefore no
                * possibly targeted backing byte retains a certain old source. */
               state_cartram_set_source(output, possible_key, PROVENANCE_NONE);
               state_cartram_set_display_source(output, possible_key,
                                                 display_provenance_none());
            }
         }
         return;
      }
      if (mode == AM_ZERO_PAGE_X || mode == AM_ZERO_PAGE_Y ||
          mode == AM_INDEXED_INDIRECT || mode == AM_INDIRECT_INDEXED) {
         memset(output->zp_known + (0x80u >> 3), 0,
                sizeof(output->zp_known) - (0x80u >> 3));
         memset(output->zp_source + 0x80u, 0,
                (ZERO_PAGE_SIZE - 0x80u) * sizeof(output->zp_source[0]));
         state_zp_clear_display_range(output, 0x80u, 0xffu);
         state_cartram_clear_sources(output);
         state_cartram_clear_display_sources(output);
      }
      return;
   }

   address = vcsc_mapper_device_bus(a->mapper, address, a->bank_count);
   if (!state_riot_ram_alias(address, &ram_address)) {
      uint32_t write_key;
      if (cartram_provenance_key(a, mapper_config, address, 1, &write_key)) {
         provenance_t source = known_store_provenance(opcode, input);
         display_provenance_t display_source =
            known_store_display_provenance(opcode, input);
         if (!(access & ACCESS_READ)) {
            state_cartram_set_source(output, write_key, source);
            state_cartram_set_display_source(output, write_key, display_source);
            return;
         }
         else {
            uint32_t read_key;
            if (cartram_provenance_key(a, mapper_config, address, 0, &read_key) &&
                read_key == write_key) {
               state_cartram_set_source(output, write_key,
                                        state_cartram_get_source(input, read_key));
               state_cartram_set_display_source(
                  output, write_key, state_cartram_get_display_source(input, read_key));
            }
            else {
               state_cartram_set_source(output, write_key, PROVENANCE_NONE);
               state_cartram_set_display_source(output, write_key,
                                                 display_provenance_none());
            }
            return;
         }
      }
      return;
   }

   if (!(access & ACCESS_READ)) {
      display_provenance_t display_source =
         known_store_display_provenance(opcode, input);
      if (known_store_value(opcode, input, &value))
         state_zp_set_known_source(output, ram_address, value,
                                   known_store_provenance(opcode, input));
      else
         state_zp_set_unknown(output, ram_address);
      state_zp_set_display_source(output, ram_address, display_source);
      return;
   }

   /* Preserve provable read-modify-write values.  This matters for stack-page
    * tricks such as DEC $FE changing the low return byte that BRK pushed at
    * $01FE. */
   if ((access & ACCESS_READ) && state_zp_get(input, ram_address, &old_value)) {
      int known = 1;
      if (strcmp(m, "INC") == 0) value = (uint8_t)(old_value + 1u);
      else if (strcmp(m, "DEC") == 0) value = (uint8_t)(old_value - 1u);
      else if (strcmp(m, "ASL") == 0) value = (uint8_t)(old_value << 1);
      else if (strcmp(m, "LSR") == 0) value = (uint8_t)(old_value >> 1);
      else if (strcmp(m, "ROL") == 0 && input->carry_known)
         value = (uint8_t)((old_value << 1) | input->carry);
      else if (strcmp(m, "ROR") == 0 && input->carry_known)
         value = (uint8_t)((old_value >> 1) | (input->carry << 7));
      else known = 0;
      if (known) {
         state_zp_set_known_source(output, ram_address, value,
                                   input->zp_source[ram_address]);
         state_zp_set_display_source(output, ram_address,
                                     state_zp_get_display_source(input, ram_address));
         return;
      }
   }
   {
      display_provenance_t display_source = state_zp_get_display_source(input, ram_address);
      state_zp_set_unknown(output, ram_address);
      state_zp_set_display_source(output, ram_address, display_source);
   }
}

/* A8 presentation roles follow proven provenance as well as direct ROM reads.
 * A byte copied into executable RAM is data at its ROM location even when the
 * same physical byte is also part of an instruction that constructs the RAM
 * routine.  Keep that dual role explicit so exact source emission can annotate
 * code-as-data rather than forcing one interpretation to erase the other. */
static void provenance_mark_presentation_source(analysis_t *a,
                                                provenance_t source,
                                                int graphics,
                                                unsigned sink_kind)
{
   size_t physical, bi;
   if (source == PROVENANCE_NONE) return;
   physical = (size_t)(source - 1u);
   if (physical >= a->rom_size) return;
   for (bi = 0u; bi < a->bank_count; ++bi) {
      bank_t *b = &a->banks[bi];
      if (physical >= b->file_offset && physical < b->file_offset + b->size) {
         size_t off = physical - b->file_offset;
         /* Presentation provenance says where a value originated; it does not
          * by itself prove a second ROM data access.  In particular, the byte
          * of `LDA #imm` is an ordinary instruction operand even when that
          * immediate value later reaches GRP/PF/audio.  Preserve a real
          * ROLE_DATA_READ established by an addressed ROM load, but do not
          * manufacture code/data overlap solely from instruction provenance. */
         if (!(b->roles[off] & ROLE_CODE_BYTE))
            b->roles[off] |= ROLE_DATA_READ;
         if (graphics) {
            b->graphics[off] = 1u;
            b->graphics_sink[off] |= (uint8_t)sink_kind;
         }
         break;
      }
   }
}

static void provenance_mark_presentation_sources(analysis_t *a,
                                                 display_provenance_t sources,
                                                 int graphics,
                                                 unsigned sink_kind)
{
   unsigned i;
   for (i = 0u; i < DISPLAY_PROVENANCE_CAP &&
                 sources.source[i] != PROVENANCE_NONE; ++i)
      provenance_mark_presentation_source(a, sources.source[i], graphics, sink_kind);
}

static void provenance_mark_source(analysis_t *a, provenance_t source,
                                   uint8_t *map, size_t *count, int graphics)
{
   size_t physical, bi;
   if (source == PROVENANCE_NONE) return;
   physical = (size_t)(source - 1u);
   /* A1's canonical source is copy zero, which is the analysis image itself.
    * Additional exact physical copies remain represented by the duplicate map. */
   if (physical >= a->rom_size) return;
   if (!map[physical]) {
      map[physical] = 1u;
      ++*count;
   }
   if (!graphics) return;
   for (bi = 0u; bi < a->bank_count; ++bi) {
      bank_t *b = &a->banks[bi];
      if (physical >= b->file_offset && physical < b->file_offset + b->size) {
         size_t off = physical - b->file_offset;
         b->graphics[off] = 1u;
         /* A proven display origin is not automatically a separate ROM read.
          * Immediate operands may legitimately be display values.  If this
          * byte was actually addressed as ROM data, that analysis has already
          * established ROLE_DATA_READ independently. */
         if (!(b->roles[off] & ROLE_CODE_BYTE))
            b->roles[off] |= ROLE_DATA_READ;
         break;
      }
   }
}

static void provenance_observe_write(analysis_t *a,
                                     const abstract_state_t *input,
                                     uint8_t opcode, address_mode_t mode,
                                     uint16_t operand)
{
   uint16_t address, bus;
   unsigned reg;
   provenance_t source;
   display_provenance_t display_sources;
   int graphics;
   unsigned graphics_sink = 0u;
   if (!(opcode_memory_access(opcode) & ACCESS_WRITE)) return;
   if (!resolve_effective_address(input, mode, operand, &address)) return;
   bus = (uint16_t)(address & 0x1fffu);
   if ((bus & 0x1000u) != 0u || (bus & 0x0080u) != 0u) return;
   reg = bus & 0x003fu;
   if (reg > 0x2cu) return;
   source = known_store_provenance(opcode, input);
   display_sources = known_store_display_provenance(opcode, input);
   graphics = (reg == 0x1bu || reg == 0x1cu ||
               reg == 0x0du || reg == 0x0eu || reg == 0x0fu);
   if (reg == 0x1bu) graphics_sink = GRAPHICS_SINK_GRP0;
   else if (reg == 0x1cu) graphics_sink = GRAPHICS_SINK_GRP1;
   else if (reg == 0x0du) graphics_sink = GRAPHICS_SINK_PF0;
   else if (reg == 0x0eu) graphics_sink = GRAPHICS_SINK_PF1;
   else if (reg == 0x0fu) graphics_sink = GRAPHICS_SINK_PF2;
   /* A8/G1: any proven ROM source consumed by a real TIA write is data-source
    * evidence.  The finite display set retains alternate feasible ROM origins
    * across joins; GRP0/GRP1 and PF0/PF1/PF2 additionally become graphics.
    * Core single-source provenance remains the A6/mapper-accounting channel. */
   provenance_mark_presentation_sources(a, display_sources, graphics, graphics_sink);
   if (reg == 0x1bu || reg == 0x1cu) {
      unsigned i;
      for (i = 0u; i < DISPLAY_PROVENANCE_CAP &&
                    display_sources.source[i] != PROVENANCE_NONE; ++i)
         provenance_mark_source(a, display_sources.source[i],
                                a->provenance_grp_sources,
                                &a->provenance_grp_source_count, 1);
      /* Preserve historical single-source behavior when display provenance is
       * absent (for example an older synthetic state). */
      if (display_provenance_count(&display_sources) == 0u)
         provenance_mark_source(a, source, a->provenance_grp_sources,
                                &a->provenance_grp_source_count, 1);
   }
}

static void state_riot_ram_set_all_unknown(abstract_state_t *state)
{
   unsigned address;
   for (address = 0x80u; address <= 0xffu; ++address)
      state_zp_set_unknown(state, (uint8_t)address);
}

static void state_stack_push_source(abstract_state_t *state, int value_known,
                                    uint8_t value, provenance_t source,
                                    display_provenance_t display_source)
{
   uint8_t ram_address;
   if (!state->sp_known) {
      state_riot_ram_set_all_unknown(state);
      return;
   }
   if (state_riot_ram_alias((uint16_t)(0x0100u | state->sp), &ram_address)) {
      if (value_known) state_zp_set_known_source(state, ram_address, value, source);
      else state_zp_set_unknown(state, ram_address);
      state_zp_set_display_source(state, ram_address, display_source);
   }
   state->sp = (uint8_t)(state->sp - 1u);
}

static void state_stack_push(abstract_state_t *state, int value_known,
                             uint8_t value)
{
   state_stack_push_source(state, value_known, value, PROVENANCE_NONE,
                           display_provenance_none());
}

static int state_stack_pop_source(abstract_state_t *state, uint8_t *value,
                                  provenance_t *source,
                                  display_provenance_t *display_source)
{
   uint8_t ram_address;
   int known = 0;
   if (source) *source = PROVENANCE_NONE;
   if (display_source) *display_source = display_provenance_none();
   if (!state->sp_known) {
      state_riot_ram_set_all_unknown(state);
      return 0;
   }
   state->sp = (uint8_t)(state->sp + 1u);
   if (state_riot_ram_alias((uint16_t)(0x0100u | state->sp), &ram_address)) {
      if (display_source) *display_source = state_zp_get_display_source(state, ram_address);
      known = state_zp_get_source(state, ram_address, value, source);
   }
   return known;
}

static int state_stack_pop(abstract_state_t *state, uint8_t *value)
{
   return state_stack_pop_source(state, value, NULL, NULL);
}

static void state_set_nz(abstract_state_t *state, int known, uint8_t value)
{
   state->zero_known = (uint8_t)(known != 0);
   state->negative_known = (uint8_t)(known != 0);
   if (known) {
      state->zero = (uint8_t)(value == 0u);
      state->negative = (uint8_t)((value & 0x80u) != 0u);
   }
}

static int mnemonic_affects_carry(const char *m)
{
   return strcmp(m,"ADC") == 0 || strcmp(m,"SBC") == 0 ||
          strcmp(m,"CMP") == 0 || strcmp(m,"CPX") == 0 ||
          strcmp(m,"CPY") == 0 || strcmp(m,"ASL") == 0 ||
          strcmp(m,"LSR") == 0 || strcmp(m,"ROL") == 0 ||
          strcmp(m,"ROR") == 0 || strcmp(m,"CLC") == 0 ||
          strcmp(m,"SEC") == 0 || strcmp(m,"PLP") == 0 ||
          strcmp(m,"RTI") == 0;
}

static void transfer_state(const analysis_t *a, size_t bank,
                           mapper_config_t mapper_config,
                           const abstract_state_t *input,
                           abstract_state_t *output, uint8_t opcode,
                           address_mode_t mode, uint16_t operand,
                           provenance_t immediate_source)
{
   const char *m = opcode_mnemonics[opcode];
   uint8_t value;
   provenance_t source = state_operand_provenance(a, bank, mapper_config, input,
                                                   mode, operand, immediate_source);
   display_provenance_t display_source = state_operand_display_provenance(
      a, bank, mapper_config, input, mode, operand, immediate_source);
   *output = *input;
   state_apply_memory_read_side_effect(a, mapper_config, input, output,
                                       opcode, mode, operand);
   state_apply_memory_write(a, mapper_config, input, output, opcode, mode, operand);

   /* Unofficial encodings are deliberately treated as opaque for abstract
    * register state.  Exact disassembly still uses the generated opcode table. */
   if (strncmp(m, "op", 2) == 0) {
      output->a_known = output->x_known = output->y_known = 0;
      output->a_known_mask = output->x_known_mask = output->y_known_mask = 0u;
      output->a_source = output->x_source = output->y_source = PROVENANCE_NONE;
      output->a_display_source = output->x_display_source =
         output->y_display_source = display_provenance_none();
      output->carry_known = 0;
      output->zero_known = output->negative_known = output->overflow_known = 0;
      return;
   }

   if (mnemonic_affects_carry(m)) output->carry_known = 0;

   if (strcmp(m,"LDA") == 0) {
      output->a_source = source;
      output->a_display_source = display_source;
      if (state_read_operand(a, bank, mapper_config, input, mode, operand, &value)) {
         output->a_known = 1; output->a_known_mask = 0xffu; output->a = value;
         state_set_nz(output, 1, value);
      } else { output->a_known = 0; output->a_known_mask = 0u; state_set_nz(output, 0, 0); }
   }
   else if (strcmp(m,"LDX") == 0) {
      output->x_source = source;
      output->x_display_source = display_source;
      if (state_read_operand(a, bank, mapper_config, input, mode, operand, &value)) {
         output->x_known = 1; output->x_known_mask = 0xffu; output->x = value;
         state_set_nz(output, 1, value);
      } else { output->x_known = 0; output->x_known_mask = 0u; state_set_nz(output, 0, 0); }
   }
   else if (strcmp(m,"LDY") == 0) {
      output->y_source = source;
      output->y_display_source = display_source;
      if (state_read_operand(a, bank, mapper_config, input, mode, operand, &value)) {
         output->y_known = 1; output->y_known_mask = 0xffu; output->y = value;
         state_set_nz(output, 1, value);
      } else { output->y_known = 0; output->y_known_mask = 0u; state_set_nz(output, 0, 0); }
   }
   else if (strcmp(m,"TAX") == 0) {
      output->x_known = input->a_known; output->x_known_mask = input->a_known_mask; output->x = input->a;
      output->x_source = input->a_source;
      output->x_display_source = input->a_display_source;
      state_set_nz(output, input->a_known, input->a);
   }
   else if (strcmp(m,"TAY") == 0) {
      output->y_known = input->a_known; output->y_known_mask = input->a_known_mask; output->y = input->a;
      output->y_source = input->a_source;
      output->y_display_source = input->a_display_source;
      state_set_nz(output, input->a_known, input->a);
   }
   else if (strcmp(m,"TXA") == 0) {
      output->a_known = input->x_known; output->a_known_mask = input->x_known_mask; output->a = input->x;
      output->a_source = input->x_source;
      output->a_display_source = input->x_display_source;
      state_set_nz(output, input->x_known, input->x);
   }
   else if (strcmp(m,"TYA") == 0) {
      output->a_known = input->y_known; output->a_known_mask = input->y_known_mask; output->a = input->y;
      output->a_source = input->y_source;
      output->a_display_source = input->y_display_source;
      state_set_nz(output, input->y_known, input->y);
   }
   else if (strcmp(m,"TSX") == 0) {
      output->x_known = input->sp_known;
      output->x_known_mask = input->sp_known ? 0xffu : 0u;
      output->x = input->sp;
      output->x_source = PROVENANCE_NONE;
      output->x_display_source = display_provenance_none();
      state_set_nz(output, input->sp_known, input->sp);
   }
   else if (strcmp(m,"TXS") == 0) {
      output->sp_known = input->x_known;
      output->sp = input->x;
   }
   else if (strcmp(m,"PHA") == 0) {
      state_stack_push_source(output, input->a_known, input->a, input->a_source,
                              input->a_display_source);
   }
   else if (strcmp(m,"PHP") == 0) {
      /* Branch-relevant status bits may be partially known, but unless all
       * status bits are represented it is safer to record an unknown byte. */
      state_stack_push(output, 0, 0);
   }
   else if (strcmp(m,"PLA") == 0) {
      uint8_t popped = 0;
      provenance_t popped_source = PROVENANCE_NONE;
      display_provenance_t popped_display = display_provenance_none();
      output->a_known = (uint8_t)state_stack_pop_source(
         output, &popped, &popped_source, &popped_display);
      output->a = popped;
      output->a_known_mask = output->a_known ? 0xffu : 0u;
      output->a_source = popped_source;
      output->a_display_source = popped_display;
      state_set_nz(output, output->a_known, popped);
   }
   else if (strcmp(m,"INX") == 0) {
      if (input->x_known) { output->x_known = 1; output->x_known_mask = 0xffu; output->x = (uint8_t)(input->x + 1u); state_set_nz(output, 1, output->x); }
      else { output->x_known = 0; output->x_known_mask = 0u; state_set_nz(output, 0, 0); }
   }
   else if (strcmp(m,"DEX") == 0) {
      if (input->x_known) { output->x_known = 1; output->x_known_mask = 0xffu; output->x = (uint8_t)(input->x - 1u); state_set_nz(output, 1, output->x); }
      else { output->x_known = 0; output->x_known_mask = 0u; state_set_nz(output, 0, 0); }
   }
   else if (strcmp(m,"INY") == 0) {
      if (input->y_known) { output->y_known = 1; output->y_known_mask = 0xffu; output->y = (uint8_t)(input->y + 1u); state_set_nz(output, 1, output->y); }
      else { output->y_known = 0; output->y_known_mask = 0u; state_set_nz(output, 0, 0); }
   }
   else if (strcmp(m,"DEY") == 0) {
      if (input->y_known) { output->y_known = 1; output->y_known_mask = 0xffu; output->y = (uint8_t)(input->y - 1u); state_set_nz(output, 1, output->y); }
      else { output->y_known = 0; output->y_known_mask = 0u; state_set_nz(output, 0, 0); }
   }
   else if (strcmp(m,"CLC") == 0) { output->carry_known = 1; output->carry = 0; }
   else if (strcmp(m,"SEC") == 0) { output->carry_known = 1; output->carry = 1; }
   else if (strcmp(m,"CLD") == 0) { output->decimal_known = 1; output->decimal = 0; }
   else if (strcmp(m,"SED") == 0) { output->decimal_known = 1; output->decimal = 1; }
   else if (strcmp(m,"CLV") == 0) { output->overflow_known = 1; output->overflow = 0; }
   else if (strcmp(m,"PLP") == 0) {
      uint8_t popped = 0;
      int known = state_stack_pop(output, &popped);
      output->carry_known = output->zero_known = output->negative_known =
         output->overflow_known = output->decimal_known = (uint8_t)known;
      if (known) {
         output->carry = popped & 0x01u;
         output->zero = (popped >> 1) & 0x01u;
         output->decimal = (popped >> 3) & 0x01u;
         output->overflow = (popped >> 6) & 0x01u;
         output->negative = (popped >> 7) & 0x01u;
      }
   }
   else if (strcmp(m,"RTI") == 0) {
      output->carry_known = output->zero_known = output->negative_known = 0;
      output->overflow_known = output->decimal_known = 0;
   }
   else if (strcmp(m,"AND") == 0 || strcmp(m,"ORA") == 0 ||
            strcmp(m,"EOR") == 0) {
      output->a_source = provenance_combine(input->a_source, source);
      output->a_display_source = display_provenance_union(
         input->a_display_source, display_source);
      if (state_read_operand(a, bank, mapper_config, input, mode, operand, &value)) {
         uint8_t mask;
         if (strcmp(m,"AND") == 0) {
            output->a = (uint8_t)(input->a & value);
            /* Constant zero bits are known zero even when the corresponding
             * input bits are unknown. */
            mask = (uint8_t)(input->a_known_mask | (uint8_t)~value);
         }
         else if (strcmp(m,"ORA") == 0) {
            output->a = (uint8_t)(input->a | value);
            /* Constant one bits are known one. */
            mask = (uint8_t)(input->a_known_mask | value);
         }
         else {
            output->a = (uint8_t)(input->a ^ value);
            mask = input->a_known_mask;
         }
         output->a_known_mask = mask;
         output->a_known = (uint8_t)(mask == 0xffu);
         state_set_nz(output, output->a_known, output->a);
      }
      else {
         output->a_known = 0;
         output->a_known_mask = 0u;
         state_set_nz(output, 0, 0);
      }
   }
   else if (strcmp(m,"ADC") == 0 || strcmp(m,"SBC") == 0) {
      output->a_source = provenance_combine(input->a_source, source);
      output->a_display_source = display_provenance_union(
         input->a_display_source, display_source);
      if (input->a_known && input->carry_known && input->decimal_known &&
          !input->decimal && state_read_operand(a, bank, mapper_config, input, mode, operand, &value)) {
         unsigned sum;
         if (strcmp(m,"ADC") == 0)
            sum = (unsigned)input->a + (unsigned)value + (unsigned)input->carry;
         else
            sum = (unsigned)input->a + (unsigned)(uint8_t)~value + (unsigned)input->carry;
         output->a_known = 1; output->a_known_mask = 0xffu; output->a = (uint8_t)sum;
         output->carry_known = 1; output->carry = sum > 0xffu;
         state_set_nz(output, 1, output->a);
         output->overflow_known = 1;
         if (strcmp(m,"ADC") == 0)
            output->overflow = (uint8_t)(((~(input->a ^ value) & (input->a ^ output->a)) & 0x80u) != 0u);
         else
            output->overflow = (uint8_t)((((input->a ^ value) & (input->a ^ output->a)) & 0x80u) != 0u);
      }
      else { output->a_known = 0; output->a_known_mask = 0u; output->carry_known = 0; output->overflow_known = 0; state_set_nz(output, 0, 0); }
   }
   else if ((strcmp(m,"ASL") == 0 || strcmp(m,"LSR") == 0 ||
             strcmp(m,"ROL") == 0 || strcmp(m,"ROR") == 0) &&
            mode == AM_ACCUMULATOR) {
      if (input->a_known &&
          ((strcmp(m,"ROL") != 0 && strcmp(m,"ROR") != 0) || input->carry_known)) {
         uint8_t old = input->a;
         output->a_known = 1;
         output->a_known_mask = 0xffu;
         output->carry_known = 1;
         if (strcmp(m,"ASL") == 0) { output->carry = old >> 7; output->a = (uint8_t)(old << 1); }
         else if (strcmp(m,"LSR") == 0) { output->carry = old & 1u; output->a = (uint8_t)(old >> 1); }
         else if (strcmp(m,"ROL") == 0) { output->carry = old >> 7; output->a = (uint8_t)((old << 1) | input->carry); }
         else { output->carry = old & 1u; output->a = (uint8_t)((old >> 1) | (input->carry << 7)); }
         state_set_nz(output, 1, output->a);
      }
      else { output->a_known = 0; output->a_known_mask = 0u; output->carry_known = 0; state_set_nz(output, 0, 0); }
   }
   else if (strcmp(m,"CMP") == 0 || strcmp(m,"CPX") == 0 || strcmp(m,"CPY") == 0) {
      uint8_t reg = 0;
      int known = strcmp(m,"CMP") == 0 ? input->a_known :
                  strcmp(m,"CPX") == 0 ? input->x_known : input->y_known;
      if (strcmp(m,"CMP") == 0) reg = input->a;
      else if (strcmp(m,"CPX") == 0) reg = input->x;
      else reg = input->y;
      if (known && state_read_operand(a, bank, mapper_config, input, mode, operand, &value)) {
         uint8_t diff = (uint8_t)(reg - value);
         output->carry_known = 1; output->carry = reg >= value;
         output->zero_known = 1; output->zero = reg == value;
         output->negative_known = 1; output->negative = (uint8_t)((diff & 0x80u) != 0u);
      }
      else state_set_nz(output, 0, 0);
   }
   else if (strcmp(m,"BIT") == 0) {
      if (state_read_operand(a, bank, mapper_config, input, mode, operand, &value)) {
         output->negative_known = 1; output->negative = (uint8_t)((value & 0x80u) != 0u);
         output->overflow_known = 1; output->overflow = (uint8_t)((value & 0x40u) != 0u);
         if (input->a_known) { output->zero_known = 1; output->zero = (uint8_t)((input->a & value) == 0u); }
         else output->zero_known = 0;
      }
      else output->zero_known = output->negative_known = output->overflow_known = 0;
   }
   else if (strcmp(m,"INC") == 0 || strcmp(m,"DEC") == 0) {
      if (state_read_operand(a, bank, mapper_config, input, mode, operand, &value)) {
         uint8_t changed = strcmp(m,"INC") == 0 ? (uint8_t)(value + 1u) : (uint8_t)(value - 1u);
         state_set_nz(output, 1, changed);
      }
      else state_set_nz(output, 0, 0);
   }
}

static void mark_instruction(bank_t *b, size_t off, uint8_t opcode,
                             unsigned len)
{
   unsigned i;
   b->roles[off] |= ROLE_CODE_START | ROLE_CODE_BYTE;
   b->inst_len[off] = (uint8_t)len;
   b->inst_opcode[off] = opcode;
   for (i = 1; i < len && off + i < b->size; ++i)
      b->roles[off+i] |= ROLE_CODE_BYTE | ROLE_OPERAND;
}

static void mark_label(bank_t *b, size_t off)
{
   if (off < b->size) b->roles[off] |= ROLE_LABEL;
}

/* VCSC banked images carry an explicit four-byte mapper signature in the final
 * physical bank.  The linker also emits a three-slot vector bridge: equal-size
 * NMI/RESET/IRQ slots, each containing the same mapper-entry prefix followed by
 * an absolute JMP.  RESET and IRQ vectors remain intact even though the final
 * bank's signature deliberately replaces the unbonded NMI vector bytes.
 *
 * Treat those bridge bytes as structurally established code only when the
 * explicit mapper signature and the complete bridge invariant agree.  This is
 * code classification, not an execution root: the 6507 still enters only RESET
 * initially, and IRQ/BRK is followed dynamically only after reachable BRK. */
static int mark_vcsc_vector_bridge(bank_t *b, const uint8_t *rom,
                                   size_t nmi_off, size_t slot_size)
{
   size_t slot;
   size_t entry_size = slot_size - 3u;

   for (slot = 0u; slot < 3u; ++slot) {
      size_t start = nmi_off + slot * slot_size;
      size_t p = start;
      size_t jmp = start + entry_size;
      while (p < jmp) {
         uint8_t opcode = rom[b->file_offset + p];
         unsigned len = instruction_length((address_mode_t)opcode_modes[opcode]);
         if (len == 0u || p + len > jmp || opcode_is_cpu_halt(opcode)) return 0;
         p += len;
      }
      if (p != jmp || rom[b->file_offset + jmp] != 0x4cu) return 0;
   }

   for (slot = 0u; slot < 3u; ++slot) {
      size_t start = nmi_off + slot * slot_size;
      size_t p = start;
      size_t end = start + slot_size;
      mark_label(b, start);
      while (p < end) {
         uint8_t opcode = rom[b->file_offset + p];
         unsigned len = instruction_length((address_mode_t)opcode_modes[opcode]);
         mark_instruction(b, p, opcode, len);
         p += len;
      }
   }
   return 1;
}

static void recognize_vcsc_vector_bridges(analysis_t *a)
{
   size_t bi;

   if (a->bank_count < 2u ||
        a->ignore_signature ||
        !mapper_tail_signature_matches(a->rom, a->rom_size, a->mapper))
      return;

   for (bi = 0u; bi < a->bank_count; ++bi) {
      bank_t *b = &a->banks[bi];
      size_t vector_off, reset_off, irq_off, nmi_off, slot_size, entry_size;
      uint16_t reset_target, irq_target;
      unsigned slot;
      int valid = 1;

      if (!b->vector_tail_enabled || b->size < 6u) continue;
      vector_off = b->size - 6u;
      reset_target = read_word(a->rom + b->file_offset + vector_off + 2u);
      irq_target = read_word(a->rom + b->file_offset + vector_off + 4u);
      if (!cart_target_offset(b, reset_target, &reset_off) ||
          !cart_target_offset(b, irq_target, &irq_off) ||
          irq_off <= reset_off)
         continue;

      slot_size = irq_off - reset_off;
      if (slot_size < 3u || reset_off < slot_size ||
          irq_off + slot_size > vector_off)
         continue;
      nmi_off = reset_off - slot_size;
      entry_size = slot_size - 3u;

      /* All three mapper-entry prefixes are byte-identical.  The handlers may
       * differ, but each slot must end in JMP absolute to cartridge space. */
      for (slot = 0u; slot < 3u && valid; ++slot) {
         size_t start = nmi_off + slot * slot_size;
         size_t jmp = start + entry_size;
         uint16_t handler;
         if (a->rom[b->file_offset + jmp] != 0x4cu) {
            valid = 0;
            break;
         }
         handler = read_word(a->rom + b->file_offset + jmp + 1u);
         if (!is_cart_address(handler)) {
            valid = 0;
            break;
         }
         if (slot != 0u && entry_size != 0u &&
             memcmp(a->rom + b->file_offset + nmi_off,
                    a->rom + b->file_offset + start, entry_size) != 0)
            valid = 0;
      }
      if (!valid) continue;

      /* In every non-final bank the NMI vector is still present and must point
       * at the inferred first slot.  The final VCSC signature is allowed to
       * replace those two bytes, by design. */
      if (b->file_offset + b->size != a->rom_size) {
         uint16_t nmi_target = read_word(a->rom + b->file_offset + vector_off);
         size_t vector_nmi_off;
         if (!cart_target_offset(b, nmi_target, &vector_nmi_off) ||
             vector_nmi_off != nmi_off)
            continue;
      }

      (void)mark_vcsc_vector_bridge(b, a->rom, nmi_off, slot_size);
   }
}

/* Speculative islands are a presentation aid, not cartridge evidence.  Freeze
 * every role established by vectors, user hints, static RESET flow, concrete
 * execution, and H2 feedback before detached-island promotion begins.  Later
 * semantic inference consults this snapshot while the normal role map remains
 * free to describe speculative instructions well enough for byte-exact source
 * emission. */
static void freeze_established_roles(analysis_t *a)
{
   size_t bi;
   for (bi = 0; bi < a->bank_count; ++bi) {
      bank_t *b = &a->banks[bi];
      memcpy(b->established_roles, b->roles, b->size);
      b->established_roles_valid = 1;
   }
}

static uint8_t established_role(const bank_t *b, size_t off)
{
   if (off >= b->size) return 0u;
   return b->established_roles_valid ? b->established_roles[off] : b->roles[off];
}

static int established_code_start(const bank_t *b, size_t off)
{
   return (established_role(b, off) & ROLE_CODE_START) != 0u;
}

static void detect_overlaps(analysis_t *a)
{
   size_t bi;
   for (bi = 0; bi < a->bank_count; ++bi) {
      bank_t *b = &a->banks[bi];
      size_t i;
      for (i = 0; i < b->size; ++i) {
         unsigned len;
         size_t j;
         if (!(b->roles[i] & ROLE_CODE_START)) continue;
         len = b->inst_len[i];
         for (j = i + 1u; j < b->size && j < i + len; ++j) {
            if (b->roles[j] & ROLE_CODE_START) {
               size_t k;
               for (k = i; k < b->size && k < i + len; ++k)
                  b->roles[k] |= ROLE_OVERLAP;
               for (k = j; k < b->size && k < j + b->inst_len[j]; ++k)
                  b->roles[k] |= ROLE_OVERLAP;
            }
         }
      }
   }
}

typedef enum {
   SPEC_SAFE_WEAK,
   SPEC_SAFE_STRONG,
   SPEC_REJECT
} spec_result_t;

typedef struct {
   uint8_t *counted;
   size_t steps;
   size_t fixed_states;
   size_t fixed_merges;
   int inconclusive;
   size_t instructions;
   size_t official_instructions;
   size_t stable_unofficial_instructions;
   size_t unstable_unofficial_instructions;
   size_t unofficial_instructions;
   size_t canonical_hardware_accesses;
   size_t mirrored_hardware_accesses;
   size_t mapper_hardware_accesses;
   int plausibility_score;
   size_t control_transfers;
   size_t mapper_switches;
   size_t switch_avoided_halts;
   size_t terminals;
   size_t unresolved_terminals;
   size_t joins;
   int strict_conflicts;
   int static_edge_validation;
   int hypothesis_viability;
   int hit_halt;
   int hit_invalid_target;
   int hit_invalid_hardware;
   size_t viable_mapper_accesses;
   size_t viable_specific_selectors;
   size_t viable_bank_changes;
   size_t viable_cart_ram_accesses;
   int viable_cv_write_port;
   int viable_ua_canonical_switch;
   unsigned viable_canonical_selector_ports;
   size_t viable_switch_saves;
   unsigned viable_eff_ports;
   unsigned viable_threeeplus_rom_windows;
   uint8_t *bank_evidence;
   size_t bank_evidence_count;
} spec_context_t;

static int mapper_has_precise_selector_edges(mapper_t mapper);

static int speculative_branch_outcome(uint8_t opcode,
                                      const abstract_state_t *state,
                                      int *taken)
{
   switch (opcode) {
   case 0x10: if (!state->negative_known) return 0; *taken = state->negative == 0u; return 1; /* BPL */
   case 0x30: if (!state->negative_known) return 0; *taken = state->negative != 0u; return 1; /* BMI */
   case 0x50: if (!state->overflow_known) return 0; *taken = state->overflow == 0u; return 1; /* BVC */
   case 0x70: if (!state->overflow_known) return 0; *taken = state->overflow != 0u; return 1; /* BVS */
   case 0x90: if (!state->carry_known) return 0; *taken = state->carry == 0u; return 1; /* BCC */
   case 0xb0: if (!state->carry_known) return 0; *taken = state->carry != 0u; return 1; /* BCS */
   case 0xd0: if (!state->zero_known) return 0; *taken = state->zero == 0u; return 1; /* BNE */
   case 0xf0: if (!state->zero_known) return 0; *taken = state->zero != 0u; return 1; /* BEQ */
   default: return 0;
   }
}

/* Constrain the abstract state separately on each conditional-branch edge.
 * A branch instruction does not change flags, but reaching a particular edge
 * proves the tested flag value.  Without this, sequences such as BMI followed
 * immediately by BPL can manufacture an impossible fallthrough path into data
 * and make a valid mapper hypothesis appear to reach JAM/KIL. */
static int state_constrain_branch_edge(uint8_t opcode,
                                       const abstract_state_t *input,
                                       int taken,
                                       abstract_state_t *output)
{
   uint8_t *known = NULL;
   uint8_t *value = NULL;
   uint8_t wanted = 0u;

   *output = *input;
   switch (opcode) {
   case 0x10: known = &output->negative_known; value = &output->negative; wanted = (uint8_t)!taken; break; /* BPL */
   case 0x30: known = &output->negative_known; value = &output->negative; wanted = (uint8_t)taken;  break; /* BMI */
   case 0x50: known = &output->overflow_known; value = &output->overflow; wanted = (uint8_t)!taken; break; /* BVC */
   case 0x70: known = &output->overflow_known; value = &output->overflow; wanted = (uint8_t)taken;  break; /* BVS */
   case 0x90: known = &output->carry_known;    value = &output->carry;    wanted = (uint8_t)!taken; break; /* BCC */
   case 0xb0: known = &output->carry_known;    value = &output->carry;    wanted = (uint8_t)taken;  break; /* BCS */
   case 0xd0: known = &output->zero_known;     value = &output->zero;     wanted = (uint8_t)!taken; break; /* BNE */
   case 0xf0: known = &output->zero_known;     value = &output->zero;     wanted = (uint8_t)taken;  break; /* BEQ */
   default: return 0;
   }
   if (*known && *value != wanted) return 0;
   *known = 1u;
   *value = wanted;
   return 1;
}

typedef enum {
   SPEC_OPCODE_HALT,
   SPEC_OPCODE_UNSTABLE,
   SPEC_OPCODE_STABLE,
   SPEC_OPCODE_OFFICIAL
} spec_opcode_class_t;

typedef enum {
   SPEC_HW_NONE,
   SPEC_HW_CANONICAL,
   SPEC_HW_MIRROR,
   SPEC_HW_INVALID
} spec_hw_class_t;

static spec_opcode_class_t speculative_opcode_class(uint8_t opcode)
{
   if (opcode_is_cpu_halt(opcode)) return SPEC_OPCODE_HALT;
   if (strncmp(opcode_mnemonics[opcode], "op", 2) != 0)
      return SPEC_OPCODE_OFFICIAL;

   /* Stable NMOS 6502 unofficial families: composite RMWs, SAX/LAX/DCP/ISC,
    * the deterministic immediate forms, and the well-known NOP variants.
    * The high-byte-masking stores, XAA/LXA, and LAS remain deliberately weak
    * because their results depend on silicon/bus details and are poor evidence
    * for detached code. */
   switch (opcode) {
   case 0x03: case 0x04: case 0x07: case 0x0b: case 0x0c: case 0x0f:
   case 0x13: case 0x14: case 0x17: case 0x1a: case 0x1b: case 0x1c: case 0x1f:
   case 0x23: case 0x27: case 0x2b: case 0x2f:
   case 0x33: case 0x34: case 0x37: case 0x3a: case 0x3b: case 0x3c: case 0x3f:
   case 0x43: case 0x44: case 0x47: case 0x4b: case 0x4f:
   case 0x53: case 0x54: case 0x57: case 0x5a: case 0x5b: case 0x5c: case 0x5f:
   case 0x63: case 0x64: case 0x67: case 0x6b: case 0x6f:
   case 0x73: case 0x74: case 0x77: case 0x7a: case 0x7b: case 0x7c: case 0x7f:
   case 0x80: case 0x82: case 0x83: case 0x87: case 0x89: case 0x8f:
   case 0x97:
   case 0xa3: case 0xa7: case 0xaf:
   case 0xb3: case 0xb7: case 0xbf:
   case 0xc2: case 0xc3: case 0xc7: case 0xcb: case 0xcf:
   case 0xd3: case 0xd4: case 0xd7: case 0xda: case 0xdb: case 0xdc: case 0xdf:
   case 0xe2: case 0xe3: case 0xe7: case 0xeb: case 0xef:
   case 0xf3: case 0xf4: case 0xf7: case 0xfa: case 0xfb: case 0xfc: case 0xff:
      return SPEC_OPCODE_STABLE;
   default:
      return SPEC_OPCODE_UNSTABLE;
   }
}

/* Classify the actual 6507 bus cycle, not merely the conventional symbol at
 * the operand.  Canonical addresses are stronger code evidence than mirrors.
 * TIA read registers decode by the low nibble and are conventionally named at
 * $30-$3D; TIA writes use the distinct $00-$2C register decode.  RIOT I/O uses
 * different read/write decoding too: e.g. a read of $296 is a legal mirror of
 * INTIM even though $296 is canonically named TIM64T for writes. */
static spec_hw_class_t speculative_hardware_access(uint16_t address,
                                                   unsigned access)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   int canonical = 1;
   if (bus & 0x1000u) return SPEC_HW_NONE;

   if ((bus & 0x0080u) == 0u) {
      unsigned reg = bus & 0x003fu;
      if (access & ACCESS_READ) {
         unsigned rr = reg & 0x0fu;
         uint16_t canon;
         if (rr > 0x0du) return SPEC_HW_INVALID;
         canon = (uint16_t)(0x0030u + rr);
         if (bus != canon) canonical = 0;
      }
      if (access & ACCESS_WRITE) {
         if (reg > 0x2cu) return SPEC_HW_INVALID;
         if (bus != (uint16_t)reg) canonical = 0;
      }
      return canonical ? SPEC_HW_CANONICAL : SPEC_HW_MIRROR;
   }

   /* RIOT I/O is selected when A9 and A7 are high.  The register-select bits
    * intentionally alias: reads with RS2=1 use RS0 for INTIM/TIMINT while
    * writes use RS4/RS1/RS0 for edge control or timer prescale.  Therefore a
    * direction-opposite canonical name is usually a legal mirror, not an
    * impossible bus cycle. */
   if ((bus & 0x0280u) == 0x0280u) {
      unsigned reg = bus & 0x001fu;
      if (access & ACCESS_READ) {
         uint16_t canon = (reg & 0x04u)
            ? (uint16_t)(0x0284u + (reg & 0x01u))
            : (uint16_t)(0x0280u + (reg & 0x03u));
         if (bus != canon) canonical = 0;
      }
      if (access & ACCESS_WRITE) {
         uint16_t canon;
         if ((reg & 0x04u) == 0u)
            canon = (uint16_t)(0x0280u + (reg & 0x03u));
         else if (reg & 0x10u)
            canon = (uint16_t)(0x0294u + (reg & 0x03u));
         else {
            /* PA7 edge-control writes are physically valid but not part of
             * VCSC's normal canonical symbol vocabulary. */
            canonical = 0;
            canon = bus;
         }
         if (bus != canon) canonical = 0;
      }
      return canonical ? SPEC_HW_CANONICAL : SPEC_HW_MIRROR;
   }

   return SPEC_HW_NONE;
}

static int speculative_target_is_riot_ram(uint16_t address)
{
   uint8_t canonical;
   return state_riot_ram_alias(address, &canonical);
}

static int speculative_target_can_execute(uint16_t address)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   return (bus & 0x1000u) != 0u || speculative_target_is_riot_ram(address);
}

/* Structural negative-evidence discovery needs to recognize the few mapper
 * schemes whose selectors deliberately live in otherwise odd TIA space.
 * This helper is intentionally narrow: it is only used when the effective
 * address is already known without speculative register values. */
static int speculative_direct_mapper_hardware_access(const analysis_t *a,
                                                      uint8_t opcode,
                                                      address_mode_t mode,
                                                      uint16_t operand)
{
   abstract_state_t state;
   uint16_t effective;
   uint16_t bus;
   size_t selected_bank;
   unsigned access = opcode_memory_access(opcode);
   memset(&state, 0, sizeof(state));
   if (instruction_flow(opcode) != FLOW_NEXT ||
       !(access & (ACCESS_READ | ACCESS_WRITE)) ||
       !resolve_effective_address(&state, mode, operand, &effective))
      return 0;
   bus = (uint16_t)(effective & 0x1fffu);

   /* Ordinary address-triggered bankswitchers consume either bus direction at
    * their selector.  Keep this ahead of the generic "no write sink" test so
    * a legitimate write-triggered switch is not mistaken for a store to ROM. */
   if (selector_bank(a, effective, 0u, &selected_bank)) return 1;
   if (a->mapper == MAP_F0 && bus == 0x1ff0u) return 1;
   if (a->mapper == MAP_WF8 && bus == 0x1ff8u && (access & ACCESS_WRITE)) return 1;
   if (a->mapper == MAP_EFF && bus >= 0x1ff0u && bus <= 0x1ff4u)
      return bus != 0x1ff4u || !(access & ACCESS_WRITE);

   if (a->mapper == MAP_FC) {
      uint16_t next_config = 0u;
      int commit = 0, value_known = 0;
      if (fc_instruction_transition(a, &state, opcode, mode, operand, 0u,
                                    &next_config, &commit, &value_known))
         return 1;
   }

   if (a->mapper == MAP_E0) {
      uint16_t next_config;
      if (e0_selector_config(effective, E0_RESET_CONFIG, &next_config)) return 1;
   }

   if (a->mapper == MAP_GL && (access & ACCESS_READ)) {
      mapper_config_t next_config;
      if (gl_selector_config(effective, GL_RESET_CONFIG, &next_config,
                             NULL, NULL, NULL) ||
          gl_control_config(effective, GL_RESET_CONFIG, &next_config, NULL))
         return 1;
   }

   if (a->mapper == MAP_CM && (access & ACCESS_WRITE) && cm_swcha_address(effective))
      return 1;

   if (a->mapper == MAP_E7) {
      uint16_t next_config;
      int specific = 0;
      if (e7_selector_config(a, effective, e7_config_make(0u, 0u),
                             &next_config, &specific))
         return 1;
   }

   if (mapper_is_wd_family(a->mapper) && (access & ACCESS_READ)) {
      uint8_t config;
      if (wd_hotspot_config(effective, &config)) return 1;
   }
   if (mapper_is_three_family(a->mapper) && (access & ACCESS_WRITE)) {
      int value_known = 0, exact_ref = 0, ram_ref = 0;
      mapper_config_t next_config = 0u;
      if (three_write_selector(a, &state, opcode, mode, operand,
                               &value_known, &next_config,
                               &exact_ref, &ram_ref))
         return 1;
   }
   return 0;
}

static int split_ram_write_port_contains(const split_ram_layout_t *ram,
                                         uint16_t address)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   return bus >= ram->write_start &&
          (uint32_t)bus < (uint32_t)ram->write_start + ram->size;
}

static int split_ram_read_port_contains(const split_ram_layout_t *ram,
                                        uint16_t address)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   return bus >= ram->read_start &&
          (uint32_t)bus < (uint32_t)ram->read_start + ram->size;
}

/* Symmetric companion to speculative_nonmapper_write_sink(): once an
 * effective address is known, require an actual source for each read phase.
 * Mapper selector/peripheral reads are handled by the caller before this test.
 * This is intentionally about physical bus semantics, not canonical spelling. */
static int speculative_nonmapper_read_source(const analysis_t *a,
                                              size_t active_bank,
                                              mapper_config_t mapper_config,
                                              int config_known,
                                              uint16_t address)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   uint8_t riot_ram;
   cartram_port_kind_t cart_port;

   if (state_riot_ram_alias(address, &riot_ram)) return 1;

   {
      spec_hw_class_t hc = speculative_hardware_access(address, ACCESS_READ);
      if (hc == SPEC_HW_CANONICAL || hc == SPEC_HW_MIRROR) return 1;
      if (hc == SPEC_HW_INVALID) return 0;
   }

   if ((bus & 0x1000u) == 0u) {
      /* GameLine's modem/control pages are mapper-owned read sources even when
       * the returned value remains abstract. */
      if (a->mapper == MAP_GL && gl_intercepted_read(address)) return 1;
      return 0;
   }

   /* The structural prefilter has no mapper configuration.  Any cartridge
    * address might be ROM or a configuration-selected RAM/peripheral source,
    * so keep it conservative; the stateful viability pass decides exactly. */
   if (!config_known) return 1;

   if (a->mapper == MAP_AR) return 1;

   /* Both aliases are readable bus sources.  A read through the normal read
    * alias returns RAM.  A read through the write alias returns an
    * unpredictable RWP value and also overwrites that RAM byte; provenance
    * destruction is modeled separately in transfer_state(). */
   cart_port = cartram_port_info(a, mapper_config, address, NULL);
   if (cart_port != CARTRAM_PORT_NONE) return 1;

   if (a->mapper == MAP_DPC && bus >= 0x1000u && bus <= 0x107fu)
      return bus <= 0x103fu;

   if (a->mapper == MAP_CM && bus >= 0x1800u && cm_ram_enabled(mapper_config))
      return 1;

   /* Anything still mapped as cartridge ROM has a real read source. */
   {
      size_t rb, ro;
      if (mapped_rom_byte(a, active_bank, mapper_config, address, NULL, &rb, &ro)) return 1;
   }
   return 0;
}

/* A detached candidate store needs a real destination in the currently known
 * hardware model.  TIA/RIOT register writes and mapper selectors are handled
 * by the callers; this helper covers RAM/peripheral sinks that otherwise look
 * like ordinary address space.  config_known is false in the structural
 * prefilter, where mapper-selected RAM must be treated conservatively as a
 * possible sink rather than manufacturing negative evidence from missing
 * runtime state. */
static int speculative_nonmapper_write_sink(const analysis_t *a,
                                            size_t active_bank,
                                            mapper_config_t mapper_config,
                                            int config_known,
                                            uint16_t address)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   uint8_t riot_ram;
   split_ram_layout_t ram;

   if (state_riot_ram_alias(address, &riot_ram)) return 1;

   /* Valid TIA/RIOT register destinations are genuine hardware sinks even
    * though they are not RAM. */
   {
      spec_hw_class_t hc = speculative_hardware_access(address, ACCESS_WRITE);
      if (hc == SPEC_HW_CANONICAL || hc == SPEC_HW_MIRROR) return 1;
   }

   if ((bus & 0x1000u) == 0u) return 0;
   if (a->mapper == MAP_EFF && bus >= 0x1ff0u && bus <= 0x1ff3u) return 1;

   /* Supercharger carts execute from cartridge RAM under a separately modeled
    * load state.  Detached-island analysis does not yet carry that full state,
    * so do not turn cartridge-space writes into false negative evidence. */
   if (a->mapper == MAP_AR) return 1;

   if (superchip_active(a) && bus >= 0x1000u && bus <= 0x107fu)
      return 1;

   if (native_split_ram_layout(a, &ram) &&
       split_ram_write_port_contains(&ram, address))
      return 1;

   /* DPC's upper register half is the write-side coprocessor register window.
    * It is a peripheral sink rather than cartridge ROM. */
   if (a->mapper == MAP_DPC && bus >= 0x1040u && bus <= 0x107fu) return 1;

   if (a->mapper == MAP_GL) {
      if (!config_known) return 1; /* any 1K slot can be RAM after a selector */
      return gl_ram_port(mapper_config, address);
   }

   if (a->mapper == MAP_CM && bus >= 0x1800u) {
      if (!config_known) return 1;
      if (cm_ram_write_enabled(mapper_config)) return 1;
   }

   if (a->mapper == MAP_E7) {
      if (bus >= 0x1800u && bus < 0x1900u) return 1;
      if (bus >= 0x1000u && bus < 0x1800u &&
          config_known && e7_lower_is_ram(a, mapper_config))
         return bus < 0x1400u;
   }

   if (mapper_has_threee_lower_ram(a->mapper) && bus >= 0x1000u && bus < 0x1800u &&
       config_known && threee_config_is_ram(mapper_config))
      return bus >= 0x1400u;
   if (a->mapper == MAP_3EPLUS && config_known)
      return cartram_port_info(a, mapper_config, address, NULL) == CARTRAM_PORT_WRITE_ALIAS;
   if (a->mapper == MAP_OMNI) return vcsc_omni_ram_address(address);

   /* This helper answers whether a detached store has a meaningful effect,
    * not whether the CPU bus cycle is legal.  Writes to mapped ROM (and to the
    * read aliases handled above) are electrically legal no-ops, so they must
    * not validate an otherwise detached speculative island.  A5 hypothesis
    * viability deliberately bypasses this sink requirement.  The structural
    * prefilter lacks mapper state and therefore stays conservative. */
   if (!config_known) return (bus & 0x1000u) != 0u;
   (void)active_bank;
   return 0;
}

/* Positive A7 evidence needs to distinguish a mapper's real cartridge-RAM
 * semantics from generic TIA/RIOT traffic.  This mirrors the legality rules
 * above, including split read/write ports, but answers only whether the
 * resolved access is specifically explained by cartridge RAM in this mapper
 * configuration. */
static int mapper_specific_cart_ram_access(const analysis_t *a,
                                           mapper_config_t mapper_config,
                                           uint16_t address,
                                           unsigned access)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   split_ram_layout_t ram;

   /* Split-RAM RMW is legal but neutral: one phase is meaningful and the
    * other has alias-specific side effects/no-op behavior, so it must neither
    * prove nor disprove a mapper.  Only pure direction-correct accesses count
    * as positive cartridge-RAM evidence. */
   if (superchip_active(a)) {
      if ((access & ACCESS_READ) && !(access & ACCESS_WRITE) &&
          bus >= 0x1080u && bus <= 0x10ffu) return 1;
      if ((access & ACCESS_WRITE) && !(access & ACCESS_READ) &&
          bus >= 0x1000u && bus <= 0x107fu) return 1;
   }
   if (native_split_ram_layout(a, &ram)) {
      if ((access & ACCESS_READ) && !(access & ACCESS_WRITE) &&
          split_ram_read_port_contains(&ram, address)) return 1;
      if ((access & ACCESS_WRITE) && !(access & ACCESS_READ) &&
          split_ram_write_port_contains(&ram, address)) return 1;
   }
   if (a->mapper == MAP_E7) {
      if ((access & ACCESS_READ) && !(access & ACCESS_WRITE) &&
          bus >= 0x1900u && bus < 0x1a00u) return 1;
      if ((access & ACCESS_WRITE) && !(access & ACCESS_READ) &&
          bus >= 0x1800u && bus < 0x1900u) return 1;
      if (e7_lower_is_ram(a, mapper_config)) {
         if ((access & ACCESS_READ) && !(access & ACCESS_WRITE) &&
             bus >= 0x1400u && bus < 0x1800u) return 1;
         if ((access & ACCESS_WRITE) && !(access & ACCESS_READ) &&
             bus >= 0x1000u && bus < 0x1400u) return 1;
      }
   }
   if (mapper_has_threee_lower_ram(a->mapper) && threee_config_is_ram(mapper_config)) {
      if ((access & ACCESS_READ) && !(access & ACCESS_WRITE) &&
          bus >= 0x1000u && bus < 0x1400u) return 1;
      if ((access & ACCESS_WRITE) && !(access & ACCESS_READ) &&
          bus >= 0x1400u && bus < 0x1800u) return 1;
   }
   if (a->mapper == MAP_GL && gl_ram_port(mapper_config, address)) return 1;
   if (a->mapper == MAP_3EPLUS) {
      cartram_port_kind_t port = cartram_port_info(a, mapper_config, address, NULL);
      return (access == ACCESS_READ && port == CARTRAM_PORT_READ_ALIAS) ||
             (access == ACCESS_WRITE && port == CARTRAM_PORT_WRITE_ALIAS);
   }
   if (a->mapper == MAP_CM && bus >= 0x1800u && cm_ram_enabled(mapper_config)) {
      if (access & ACCESS_READ) return 1;
      if ((access & ACCESS_WRITE) && cm_ram_write_enabled(mapper_config)) return 1;
   }
   return 0;
}

/* Prove mapper-specific cartridge-RAM semantics even when an absolute indexed
 * address has an unknown X/Y, but only when every possible effective address
 * is inside the same mapper RAM class.  This is useful positive A7 evidence
 * (for example CV STA $F400,Y) without sampling or inventing an index value. */
static int mapper_specific_cart_ram_access_proven(const analysis_t *a,
                                                  mapper_config_t mapper_config,
                                                  const abstract_state_t *state,
                                                  address_mode_t mode,
                                                  uint16_t operand,
                                                  unsigned access)
{
   uint16_t effective;
   unsigned i;
   if (resolve_effective_address(state, mode, operand, &effective))
      return mapper_specific_cart_ram_access(a, mapper_config, effective, access);
   if (mode != AM_ABSOLUTE_X && mode != AM_ABSOLUTE_Y) return 0;
   for (i = 0u; i < 256u; ++i) {
      effective = (uint16_t)(operand + i);
      if (!mapper_specific_cart_ram_access(a, mapper_config, effective, access))
         return 0;
   }
   return 1;
}

static int state_brk_enter(const abstract_state_t *input, uint16_t pc,
                           abstract_state_t *output)
{
   uint16_t ret = (uint16_t)(pc + 2u);
   if (!input->sp_known) return 0;
   *output = *input;
   /* NMOS 6502 BRK pushes PC+2 high, PC+2 low, then P.  We do not yet carry
    * every status bit, so the status byte is intentionally unknown while the
    * return address remains exact. */
   state_stack_push(output, 1, (uint8_t)(ret >> 8));
   state_stack_push(output, 1, (uint8_t)ret);
   state_stack_push(output, 0, 0);
   return output->sp_known;
}

static void state_jsr_enter(const abstract_state_t *input, uint16_t pc,
                            abstract_state_t *output)
{
   uint16_t ret = (uint16_t)(pc + 2u);
   *output = *input;
   state_stack_push(output, 1, (uint8_t)(ret >> 8));
   state_stack_push(output, 1, (uint8_t)ret);
}

static int state_rts_return(const abstract_state_t *input,
                            abstract_state_t *output, uint16_t *target)
{
   uint8_t lo = 0, hi = 0;
   int lo_known, hi_known;
   if (!input->sp_known) return 0;
   *output = *input;
   lo_known = state_stack_pop(output, &lo);
   hi_known = state_stack_pop(output, &hi);
   if (!lo_known || !hi_known) return 0;
   *target = (uint16_t)((uint16_t)(lo | ((uint16_t)hi << 8)) + 1u);
   return 1;
}

static int state_rti_return(const abstract_state_t *input,
                            abstract_state_t *output, uint16_t *target)
{
   uint8_t p = 0, lo = 0, hi = 0;
   int p_known, lo_known, hi_known;
   if (!input->sp_known) return 0;
   *output = *input;
   p_known = state_stack_pop(output, &p);
   lo_known = state_stack_pop(output, &lo);
   hi_known = state_stack_pop(output, &hi);
   if (p_known) {
      output->carry_known = output->zero_known = output->negative_known =
         output->overflow_known = output->decimal_known = 1u;
      output->carry = p & 0x01u;
      output->zero = (p >> 1) & 0x01u;
      output->decimal = (p >> 3) & 0x01u;
      output->overflow = (p >> 6) & 0x01u;
      output->negative = (p >> 7) & 0x01u;
   }
   else {
      output->carry_known = output->zero_known = output->negative_known = 0;
      output->overflow_known = output->decimal_known = 0;
   }
   if (!lo_known || !hi_known) return 0;
   *target = (uint16_t)(lo | ((uint16_t)hi << 8));
   return 1;
}

/* Resolve the IRQ/BRK vector through the cartridge mapping that is active at
 * the reachable BRK.  On the 6507 this vector is not a hardware entry point:
 * the package has no IRQ pin, so $FFFE/$FFFF becomes executable evidence only
 * after BRK itself is reachable. */
static int mapped_rom_byte(const analysis_t *a, size_t active_bank,
                           mapper_config_t mapper_config, uint16_t address,
                           uint8_t *value, size_t *bank_out, size_t *off_out)
{
   size_t bank, off;
   int mapped = 0;

   if (a->mapper == MAP_OMNI)
      mapped = omni_map_rom(a, address, &bank, &off);
   else if (mapper_is_wd_family(a->mapper))
      mapped = wd_map_address(a, (uint8_t)mapper_config, address, &bank, &off);
   else if (a->mapper == MAP_FC)
      mapped = fc_map_address(a, active_bank, address, &bank, &off);
   else if (a->mapper == MAP_E0)
      mapped = e0_map_address(a, mapper_config, address, &bank, &off);
   else if (a->mapper == MAP_GL)
      mapped = gl_map_address(a, mapper_config, address, &bank, &off);
   else if (a->mapper == MAP_CM)
      mapped = cm_map_address(a, mapper_config, address, &bank, &off);
   else if (a->mapper == MAP_E7)
      mapped = e7_map_address(a, mapper_config, address, &bank, &off);
   else if (mapper_is_three_family(a->mapper))
      mapped = threef_map_address(a, mapper_config, address, &bank, &off);
   else if (active_bank < a->bank_count &&
            cart_target_offset(&a->banks[active_bank], address, &off)) {
      bank = active_bank;
      mapped = 1;
   }

   if (!mapped || bank >= a->bank_count || rom_offset_hidden(a, off)) return 0;
   if (value) *value = a->rom[a->banks[bank].file_offset + off];
   if (bank_out) *bank_out = bank;
   if (off_out) *off_out = off;
   return 1;
}

static int resolve_brk_vector(const analysis_t *a, size_t active_bank,
                              mapper_config_t mapper_config, uint16_t *target,
                              size_t *target_bank, size_t *target_off)
{
   uint8_t lo, hi;
   uint16_t address;
   if (!mapped_rom_byte(a, active_bank, mapper_config, 0xfffeu, &lo, NULL, NULL) ||
       !mapped_rom_byte(a, active_bank, mapper_config, 0xffffu, &hi, NULL, NULL))
      return 0;
   address = (uint16_t)(lo | ((uint16_t)hi << 8));
   if (!mapped_rom_byte(a, active_bank, mapper_config, address, NULL,
                        target_bank, target_off))
      return 0;
   *target = address;
   return 1;
}

/* Some released cartridges deliberately store RESET=$0000.  The reset vector
 * fetch leaves $00 on the 6507 data bus; the following opcode fetch is from
 * TIA's write-only VSYNC address, so the undriven/open bus returns that same
 * $00.  $00 is BRK, which immediately transfers through the cartridge-backed
 * IRQ/BRK vector.  Treat that deterministic hardware bootstrap as a reachable
 * BRK rather than rejecting the cartridge merely because RESET itself does not
 * name ROM.  This is intentionally exact to RESET=$0000: other non-ROM reset
 * targets do not have a proven opcode value here. */
static int resolve_reset_open_bus_brk(const analysis_t *a, size_t active_bank,
                                      mapper_config_t mapper_config,
                                      uint16_t reset_target, uint16_t *target,
                                      size_t *target_bank, size_t *target_off)
{
   if (reset_target != 0x0000u) return 0;
   return resolve_brk_vector(a, active_bank, mapper_config, target,
                             target_bank, target_off);
}

/* Prove a BRK continuation without making the global IRQ entry context
 * sensitive.  The reachable BRK itself promotes the IRQ handler into the CFG;
 * this bounded local trace is used only to answer "what PC does this particular
 * BRK return to?".  It follows one uniquely provable interrupt path and gives
 * up on unknown branches, nested calls, indirect jumps, mapper changes, or any
 * other ambiguity. */
static int prove_brk_irq_rti_return(const analysis_t *a, size_t bank,
                                    uint16_t brk_pc,
                                    const abstract_state_t *input,
                                    uint16_t *return_pc,
                                    abstract_state_t *return_state)
{
   const bank_t *b;
   abstract_state_t state;
   uint16_t pc;
   size_t off;
   unsigned steps;

   if (bank >= a->bank_count) return 0;
   switch (a->mapper) {
   case MAP_1K: case MAP_2K: case MAP_4K:
   case MAP_F8: case MAP_F6: case MAP_F4: case MAP_FA: case MAP_FA2:
   case MAP_DPC: case MAP_CV:
      break;
   default:
      return 0;
   }
   b = &a->banks[bank];
   if (b->size < 2u || !state_brk_enter(input, brk_pc, &state)) return 0;
   {
      size_t irq_bank, irq_off;
      if (!resolve_brk_vector(a, bank, 0u, &pc, &irq_bank, &irq_off) ||
          irq_bank != bank)
         return 0;
      off = irq_off;
   }

   for (steps = 0; steps < 1024u; ++steps) {
      uint8_t opcode;
      address_mode_t mode;
      unsigned len;
      uint16_t operand = 0;
      abstract_state_t next;
      flow_kind_t flow;
      size_t successor_bank = bank;

      if (!cart_target_offset(b, pc, &off) || rom_offset_hidden(a, off)) return 0;
      opcode = a->rom[b->file_offset + off];
      if (opcode_is_cpu_halt(opcode)) return 0;
      mode = (address_mode_t)opcode_modes[opcode];
      len = instruction_length(mode);
      if (len == 0u || off + len > b->size) return 0;
      if (len >= 2u) operand = a->rom[b->file_offset + off + 1u];
      if (len >= 3u) operand |= (uint16_t)a->rom[b->file_offset + off + 2u] << 8;

      if (opcode == 0x40u)
         return state_rti_return(&state, return_state, return_pc);

      transfer_state(a, bank, 0u, &state, &next, opcode, mode, operand,
                     len >= 2u ? provenance_rom_source(a, bank, off + 1u) : PROVENANCE_NONE);
      flow = instruction_flow(opcode);

      /* A bank change inside the interrupt would require mapper-context
       * propagation through the local trace.  Refuse to guess. */
      if (instruction_selector_bank(a, &state, opcode, mode, operand, bank,
                                    &successor_bank) && successor_bank != bank)
         return 0;

      if (flow == FLOW_NEXT) {
         pc = (uint16_t)(pc + len);
         state = next;
         continue;
      }
      if (flow == FLOW_BRANCH) {
         int taken;
         int8_t disp = (int8_t)(uint8_t)operand;
         if (!speculative_branch_outcome(opcode, &next, &taken)) return 0;
         pc = taken ? (uint16_t)(pc + 2u + disp) : (uint16_t)(pc + 2u);
         state = next;
         continue;
      }
      if (flow == FLOW_JMP_ABSOLUTE) {
         pc = operand;
         state = next;
         continue;
      }
      return 0;
   }
   return 0;
}


typedef struct {
   uint16_t pc;
   size_t active_bank;
   mapper_config_t mapper_config;
   size_t next;
   uint8_t queued;
   abstract_state_t state;
} ram_exec_state_t;

typedef struct {
   ram_exec_state_t *states;
   size_t state_count;
   size_t state_cap;
   size_t *work;
   size_t work_count;
   size_t work_cap;
   size_t heads[VCSC_CONCRETE_RIOT_RAM_SIZE];
} ram_exec_fp_t;

static void ram_exec_fp_init(ram_exec_fp_t *fp)
{
   size_t i;
   memset(fp, 0, sizeof(*fp));
   for (i = 0u; i < VCSC_CONCRETE_RIOT_RAM_SIZE; ++i) fp->heads[i] = SIZE_MAX;
}

static void ram_exec_fp_destroy(ram_exec_fp_t *fp)
{
   free(fp->states);
   free(fp->work);
}

static int ram_exec_enqueue(ram_exec_fp_t *fp, uint16_t pc, size_t active_bank,
                            mapper_config_t mapper_config,
                            const abstract_state_t *state)
{
   uint8_t canonical;
   size_t slot, si;
   ram_exec_state_t *rs;
   int changed = 0;
   if (!state_riot_ram_alias(pc, &canonical)) return 1;
   slot = (size_t)(canonical - 0x80u);
   si = fp->heads[slot];
   while (si != SIZE_MAX) {
      rs = &fp->states[si];
      if (rs->pc == pc && rs->active_bank == active_bank &&
          rs->mapper_config == mapper_config)
         break;
      si = rs->next;
   }
   if (si == SIZE_MAX) {
      if (fp->state_count == fp->state_cap) {
         size_t nc = fp->state_cap ? fp->state_cap * 2u : 32u;
         ram_exec_state_t *ns = (ram_exec_state_t *)realloc(fp->states, nc * sizeof(*ns));
         if (!ns) return 0;
         fp->states = ns;
         fp->state_cap = nc;
      }
      si = fp->state_count++;
      rs = &fp->states[si];
      memset(rs, 0, sizeof(*rs));
      rs->pc = pc;
      rs->active_bank = active_bank;
      rs->mapper_config = mapper_config;
      rs->state = *state;
      rs->next = fp->heads[slot];
      fp->heads[slot] = si;
      changed = 1;
   }
   else changed = state_merge(&rs->state, state);
   if (!changed || rs->queued) return 1;
   if (fp->work_count == fp->work_cap) {
      size_t nc = fp->work_cap ? fp->work_cap * 2u : 32u;
      size_t *nw = (size_t *)realloc(fp->work, nc * sizeof(*nw));
      if (!nw) return 0;
      fp->work = nw;
      fp->work_cap = nc;
   }
   rs->queued = 1u;
   fp->work[fp->work_count++] = si;
   return 1;
}

static int ram_exec_push_target(analysis_t *a, ram_exec_fp_t *fp,
                                size_t active_bank, mapper_config_t mapper_config,
                                uint16_t address, const abstract_state_t *state)
{
   uint8_t ram;
   size_t off;
   if (state_riot_ram_alias(address, &ram))
      return ram_exec_enqueue(fp, address, active_bank, mapper_config, state);
   if (a->mapper == MAP_OMNI)
      return push_omni_address_state(a, address, state, 1);
   if (mapper_is_wd_family(a->mapper))
      return push_wd_address_state(a, (uint8_t)mapper_config, address, state);
   if (a->mapper == MAP_FC)
      return push_fc_address_state(a, active_bank, (uint16_t)mapper_config, address, state);
   if (a->mapper == MAP_E0)
      return push_e0_address_state(a, (uint16_t)mapper_config, address, state);
   if (a->mapper == MAP_GL)
      return push_gl_address_state(a, mapper_config, address, state);
   if (a->mapper == MAP_CM)
      return push_cm_address_state(a, mapper_config, address, state);
   if (a->mapper == MAP_E7)
      return push_e7_address_state(a, (uint16_t)mapper_config, address, state);
   if (mapper_is_three_family(a->mapper))
      return push_threef_address_state(a, mapper_config, address, state);
   if (active_bank < a->bank_count &&
       cart_target_offset(&a->banks[active_bank], address, &off)) {
      mark_label(&a->banks[active_bank], off);
      return push_work_state_ctx(a, active_bank, off, state, address, mapper_config);
   }
   return 1;
}

static int record_ram_exec_instruction(analysis_t *a, uint16_t pc,
                                       unsigned len, const uint8_t *bytes,
                                       const provenance_t *sources)
{
   size_t i, j;
   provenance_ram_instruction_t *r = NULL;
   for (i = 0u; i < a->provenance_ram_exec_count; ++i) {
      provenance_ram_instruction_t *candidate = &a->provenance_ram_exec[i];
      if (candidate->pc != pc || candidate->len != len) continue;
      if (memcmp(candidate->bytes, bytes, len) == 0) { r = candidate; break; }
   }
   if (!r) {
      if (a->provenance_ram_exec_count == a->provenance_ram_exec_cap) {
         size_t nc = a->provenance_ram_exec_cap ? a->provenance_ram_exec_cap * 2u : 8u;
         provenance_ram_instruction_t *nr = (provenance_ram_instruction_t *)realloc(
            a->provenance_ram_exec, nc * sizeof(*nr));
         if (!nr) return 0;
         a->provenance_ram_exec = nr;
         a->provenance_ram_exec_cap = nc;
      }
      r = &a->provenance_ram_exec[a->provenance_ram_exec_count++];
      memset(r, 0, sizeof(*r));
      r->pc = pc;
      r->len = (uint8_t)len;
      memcpy(r->bytes, bytes, len);
      for (j = 0u; j < len; ++j) r->sources[j] = sources[j];
      ++a->provenance_ram_instructions;
   }
   else {
      for (j = 0u; j < len; ++j)
         if (r->sources[j] != sources[j]) r->sources[j] = PROVENANCE_NONE;
   }
   for (j = 0u; j < len; ++j) {
      provenance_mark_source(a, sources[j], a->provenance_ram_sources,
                             &a->provenance_ram_source_count, 0);
      provenance_mark_presentation_source(a, sources[j], 0, 0u);
   }
   return 1;
}

static int trace_riot_ram_code(analysis_t *a, size_t start_bank,
                               mapper_config_t start_config, uint16_t start_pc,
                               const abstract_state_t *start_state)
{
   ram_exec_fp_t fp;
   ram_exec_fp_init(&fp);
   if (!ram_exec_enqueue(&fp, start_pc, start_bank, start_config, start_state)) {
      ram_exec_fp_destroy(&fp);
      return 0;
   }
   while (fp.work_count != 0u) {
      size_t si = fp.work[--fp.work_count];
      ram_exec_state_t item = fp.states[si];
      uint8_t bytes[VCSC_CONCRETE_MAX_INSN_BYTES] = {0,0,0};
      provenance_t sources[VCSC_CONCRETE_MAX_INSN_BYTES] = {0,0,0};
      uint8_t canonical;
      uint8_t opcode;
      address_mode_t mode;
      unsigned len, j;
      uint16_t operand = 0;
      abstract_state_t output;
      flow_kind_t flow;
      size_t next_bank = item.active_bank;
      mapper_config_t next_config = item.mapper_config;

      fp.states[si].queued = 0u;
      if (!state_riot_ram_alias(item.pc, &canonical)) continue;
      if (!state_zp_get_source(&item.state, canonical, &bytes[0], &sources[0])) continue;
      opcode = bytes[0];
      if (opcode_is_cpu_halt(opcode)) { ++a->reachable_halts; continue; }
      mode = (address_mode_t)opcode_modes[opcode];
      len = instruction_length(mode);
      if (len == 0u || len > VCSC_CONCRETE_MAX_INSN_BYTES) continue;
      for (j = 1u; j < len; ++j) {
         uint8_t ca;
         uint16_t p = (uint16_t)(item.pc + (uint16_t)j);
         if (!state_riot_ram_alias(p, &ca) ||
             !state_zp_get_source(&item.state, ca, &bytes[j], &sources[j]))
            break;
      }
      if (j != len) continue;
      if (len >= 2u) operand = bytes[1];
      if (len >= 3u) operand |= (uint16_t)bytes[2] << 8;
      if (!record_ram_exec_instruction(a, item.pc, len, bytes, sources)) goto oom;
      transfer_state(a, item.active_bank, item.mapper_config, &item.state, &output,
                     opcode, mode, operand, len >= 2u ? sources[1] : PROVENANCE_NONE);
      provenance_observe_write(a, &item.state, opcode, mode, operand);
      flow = instruction_flow(opcode);

      /* Mapper transitions caused by code fetched from RIOT RAM are just as
       * real as transitions caused by ROM code.  This is the Congo Bongo case. */
      if ((f0_instruction_transition(a, &item.state, opcode, mode, operand,
                                     item.active_bank, &next_bank) ||
           instruction_selector_bank(a, &item.state, opcode, mode, operand, item.active_bank,
                                     &next_bank)) && next_bank < a->bank_count) {
         ++a->hotspot_refs;
         ++a->generated_mapper_selectors;
         if (next_bank != item.active_bank) ++a->cross_bank_switches;
      }
      if (a->mapper == MAP_E0 && flow == FLOW_NEXT &&
          (opcode_memory_access(opcode) & (ACCESS_READ | ACCESS_WRITE))) {
         uint16_t effective, cfg;
         if (resolve_effective_address(&item.state, mode, operand, &effective) &&
             e0_selector_config(effective, item.mapper_config, &cfg)) {
            next_config = cfg;
            ++a->hotspot_refs;
            ++a->generated_mapper_selectors;
         }
      }
      else if (a->mapper == MAP_GL && flow == FLOW_NEXT &&
               (opcode_memory_access(opcode) & ACCESS_READ)) {
         uint16_t effective;
         mapper_config_t cfg;
         if (resolve_effective_address(&item.state, mode, operand, &effective) &&
             (gl_selector_config(effective, item.mapper_config, &cfg, NULL, NULL, NULL) ||
              gl_control_config(effective, item.mapper_config, &cfg, NULL))) {
            next_config = cfg;
            ++a->hotspot_refs;
            ++a->generated_mapper_selectors;
         }
      }
      else if (a->mapper == MAP_E7 && flow == FLOW_NEXT &&
               (opcode_memory_access(opcode) & (ACCESS_READ | ACCESS_WRITE))) {
         uint16_t effective, cfg;
         int specific = 0;
         if (resolve_effective_address(&item.state, mode, operand, &effective) &&
             e7_selector_config(a, effective, item.mapper_config, &cfg, &specific)) {
            next_config = cfg;
            ++a->hotspot_refs;
            ++a->generated_mapper_selectors;
            if (specific) ++a->e7_specific_refs;
         }
      }
      else if (mapper_is_three_family(a->mapper)) {
         int known = 0, explicit_ref = 0, ram_ref = 0;
         mapper_config_t cfg = item.mapper_config;
         if (three_write_selector(a, &item.state, opcode, mode, operand,
                                  &known, &cfg, &explicit_ref, &ram_ref)) {
            next_config = cfg;
            if (explicit_ref) {
               ++a->hotspot_refs;
               ++a->generated_mapper_selectors;
            }
            if (ram_ref) {
               ++a->threee_ram_select_refs;
               if (!explicit_ref) ++a->generated_mapper_selectors;
            }
         }
      }

      if (flow == FLOW_NEXT) {
         if (!ram_exec_push_target(a, &fp, next_bank, next_config,
                                   (uint16_t)(item.pc + len), &output)) goto oom;
      }
      else if (flow == FLOW_BRANCH) {
         int known = 0, taken = 0;
         int8_t disp = (int8_t)(uint8_t)operand;
         known = speculative_branch_outcome(opcode, &output, &taken);
         if (!known) ++a->state_space_branch_forks;
         if (!known || !taken) {
            abstract_state_t edge;
            if (state_constrain_branch_edge(opcode, &output, 0, &edge) &&
                !ram_exec_push_target(a, &fp, next_bank, next_config,
                                      (uint16_t)(item.pc + 2u), &edge)) goto oom;
         }
         if (!known || taken) {
            abstract_state_t edge;
            if (state_constrain_branch_edge(opcode, &output, 1, &edge) &&
                !ram_exec_push_target(a, &fp, next_bank, next_config,
                                      (uint16_t)(item.pc + 2u + disp), &edge)) goto oom;
         }
      }
      else if (flow == FLOW_JMP_ABSOLUTE) {
         if (!ram_exec_push_target(a, &fp, next_bank, next_config, operand, &output)) goto oom;
      }
      else if (flow == FLOW_JSR) {
         abstract_state_t call_state;
         state_jsr_enter(&output, item.pc, &call_state);
         if (!ram_exec_push_target(a, &fp, next_bank, next_config, operand, &call_state)) goto oom;
      }
      else if (flow == FLOW_RTS) {
         uint16_t target;
         abstract_state_t ret;
         if (state_rts_return(&output, &ret, &target) &&
             !ram_exec_push_target(a, &fp, next_bank, next_config, target, &ret)) goto oom;
      }
      else if (flow == FLOW_JMP_INDIRECT) {
         uint16_t ptr = operand;
         uint16_t hiaddr = (uint16_t)((ptr & 0xff00u) | ((ptr + 1u) & 0x00ffu));
         uint8_t lo, hi;
         if (state_read_byte(a, next_bank, next_config, &output, ptr, &lo) &&
             state_read_byte(a, next_bank, next_config, &output, hiaddr, &hi) &&
             !ram_exec_push_target(a, &fp, next_bank, next_config,
                                   (uint16_t)(lo | ((uint16_t)hi << 8)), &output)) goto oom;
      }
   }
   ram_exec_fp_destroy(&fp);
   return 1;
oom:
   ram_exec_fp_destroy(&fp);
   return 0;
}

typedef enum {
   SPEC_NODE_UNSET,
   SPEC_NODE_ANY,
   SPEC_NODE_ALL,
   SPEC_NODE_STRONG_TERMINAL,
   SPEC_NODE_WEAK_TERMINAL,
   SPEC_NODE_DEAD
} spec_node_kind_t;

#define SPEC_MAPPER_EVIDENCE_ACTIVITY      0x01u
#define SPEC_MAPPER_EVIDENCE_SPECIFIC      0x02u
#define SPEC_MAPPER_EVIDENCE_BANK_CHANGE   0x04u
#define SPEC_MAPPER_EVIDENCE_CART_RAM      0x08u
#define SPEC_MAPPER_EVIDENCE_SWITCH_SAVE   0x10u
#define SPEC_MAPPER_EVIDENCE_EFF_SCL       0x20u
#define SPEC_MAPPER_EVIDENCE_EFF_SDA       0x40u
#define SPEC_MAPPER_EVIDENCE_EFF_SAMPLE    0x80u
#define SPEC_MAPPER_EVIDENCE_EFF_PORTS     0xe0u
#define SPEC_MAPPER_EVIDENCE_CV_WRITE      0x100u
#define SPEC_MAPPER_EVIDENCE_UA_SWITCH     0x200u
#define SPEC_MAPPER_EVIDENCE_HOME_PORT     0x400u
#define SPEC_MAPPER_EVIDENCE_AWAY_PORT     0x800u
#define SPEC_MAPPER_EVIDENCE_PORT_PAIR     (SPEC_MAPPER_EVIDENCE_HOME_PORT | SPEC_MAPPER_EVIDENCE_AWAY_PORT)

/* Only called for a proven direction-correct cartridge RAM access. */
static unsigned spec_cart_ram_evidence(const analysis_t *a, unsigned access)
{
   return SPEC_MAPPER_EVIDENCE_CART_RAM |
      (a->mapper == MAP_CV && access == ACCESS_WRITE ? SPEC_MAPPER_EVIDENCE_CV_WRITE : 0u);
}

typedef struct {
   size_t to;
   size_t next;
} spec_fp_edge_t;

typedef struct {
   size_t bank;
   size_t off;
   uint16_t pc;
   mapper_config_t mapper_config;
   size_t next;
   size_t edge_head;
   size_t edge_count;
   uint8_t queued;
   uint8_t kind;
   uint8_t weak_exit;
   uint16_t mapper_evidence;
   uint8_t threeeplus_rom_window;
   abstract_state_t state;
} spec_fp_state_t;

typedef struct {
   spec_fp_state_t *states;
   size_t state_count;
   size_t state_cap;
   spec_fp_edge_t *edges;
   size_t edge_count;
   size_t edge_cap;
   size_t *heads;
   size_t *work;
   size_t work_count;
   size_t work_cap;
} spec_fp_t;

static void spec_fp_destroy(spec_fp_t *fp)
{
   free(fp->states);
   free(fp->edges);
   free(fp->heads);
   free(fp->work);
   memset(fp, 0, sizeof(*fp));
}

static int spec_fp_init(const analysis_t *a, spec_fp_t *fp)
{
   size_t i;
   memset(fp, 0, sizeof(*fp));
   fp->heads = (size_t *)malloc((a->rom_size ? a->rom_size : 1u) *
                                sizeof(*fp->heads));
   if (!fp->heads) return 0;
   for (i = 0; i < a->rom_size; ++i) fp->heads[i] = SIZE_MAX;
   return 1;
}

/* Queue one speculative abstract state.  The key is the physical instruction
 * byte plus the runtime PC and mapper configuration.  CPU facts form the same
 * finite decreasing-knowledge lattice used by the established analyzer: a
 * second arrival to the same hardware context is met into the stored state and
 * requeued only when that meet loses knowledge.  Therefore loops and diamonds
 * terminate by convergence rather than by a traversal counter. */
static int spec_fp_enqueue_index(const analysis_t *a, spec_fp_t *fp,
                                 size_t bank, size_t off, uint16_t pc,
                                 mapper_config_t mapper_config,
                                 const abstract_state_t *state,
                                 spec_context_t *ctx, size_t *index_out)
{
   const bank_t *b;
   size_t node, si;
   spec_fp_state_t *s;
   int changed = 0;

   if (bank >= a->bank_count) return 1;
   b = &a->banks[bank];
   if (off >= b->size || rom_offset_hidden(a, off)) return 1;
   node = b->file_offset + off;
   si = fp->heads[node];
   while (si != SIZE_MAX) {
      s = &fp->states[si];
      if (s->pc == pc && s->mapper_config == mapper_config) break;
      si = s->next;
   }

   if (si == SIZE_MAX) {
      if (fp->state_count == fp->state_cap) {
         size_t nc = fp->state_cap ? fp->state_cap * 2u : 64u;
         spec_fp_state_t *ns = (spec_fp_state_t *)realloc(
            fp->states, nc * sizeof(*ns));
         if (!ns) { ctx->inconclusive = 1; return 0; }
         fp->states = ns;
         fp->state_cap = nc;
      }
      si = fp->state_count++;
      s = &fp->states[si];
      memset(s, 0, sizeof(*s));
      s->bank = bank;
      s->off = off;
      s->pc = pc;
      s->mapper_config = mapper_config;
      s->state = *state;
      s->next = fp->heads[node];
      s->edge_head = SIZE_MAX;
      s->edge_count = 0u;
      s->kind = SPEC_NODE_UNSET;
      fp->heads[node] = si;
      changed = 1;
      ++ctx->fixed_states;
   }
   else {
      s = &fp->states[si];
      changed = state_merge(&s->state, state);
      if (changed) ++ctx->fixed_merges;
   }

   if (index_out) *index_out = si;
   if (!changed || s->queued) return 1;
   if (fp->work_count == fp->work_cap) {
      size_t nc = fp->work_cap ? fp->work_cap * 2u : 64u;
      size_t *nw = (size_t *)realloc(fp->work, nc * sizeof(*nw));
      if (!nw) { ctx->inconclusive = 1; return 0; }
      fp->work = nw;
      fp->work_cap = nc;
   }
   s->queued = 1u;
   fp->work[fp->work_count++] = si;
   return 1;
}

static int spec_fp_add_edge(spec_fp_t *fp, size_t from, size_t to)
{
   size_t ei;
   spec_fp_state_t *s;
   if (from >= fp->state_count || to >= fp->state_count) return 0;
   s = &fp->states[from];
   for (ei = s->edge_head; ei != SIZE_MAX; ei = fp->edges[ei].next)
      if (fp->edges[ei].to == to) return 1;
   if (fp->edge_count == fp->edge_cap) {
      size_t nc = fp->edge_cap ? fp->edge_cap * 2u : 128u;
      spec_fp_edge_t *ne = (spec_fp_edge_t *)realloc(fp->edges,
                                                      nc * sizeof(*ne));
      if (!ne) return 0;
      fp->edges = ne;
      fp->edge_cap = nc;
   }
   ei = fp->edge_count++;
   fp->edges[ei].to = to;
   fp->edges[ei].next = s->edge_head;
   s->edge_head = ei;
   ++s->edge_count;
   return 1;
}

static int spec_fp_link_enqueue(const analysis_t *a, spec_fp_t *fp,
                                size_t from, size_t bank, size_t off, uint16_t pc,
                                mapper_config_t mapper_config,
                                const abstract_state_t *state,
                                spec_context_t *ctx)
{
   size_t to = SIZE_MAX;
   if (!spec_fp_enqueue_index(a, fp, bank, off, pc, mapper_config, state, ctx,
                              &to))
      return 0;
   if (to == SIZE_MAX) return 1;
   if (!spec_fp_add_edge(fp, from, to)) {
      ctx->inconclusive = 1;
      return 0;
   }
   return 1;
}

static uint8_t spec_fp_root_viability(const spec_fp_t *fp, size_t root,
                                      int allow_closed_cycles,
                                      uint8_t **levels_out)
{
   uint8_t *level;
   size_t i;
   int changed;
   if (root >= fp->state_count) return 0u;
   level = (uint8_t *)calloc(fp->state_count ? fp->state_count : 1u, 1);
   if (!level) return 1u;

   if (allow_closed_cycles) {
      /* Hypothesis execution asks whether at least one feasible execution can
       * remain coherent indefinitely.  Start non-dead graph nodes optimistic
       * and monotonically remove viability when their required successors die.
       * This greatest fixed point keeps legitimate main loops alive while JAM
       * or impossible edges still propagate backwards. */
      for (i = 0; i < fp->state_count; ++i) {
         if (fp->states[i].kind == SPEC_NODE_DEAD) level[i] = 0u;
         else if (fp->states[i].kind == SPEC_NODE_WEAK_TERMINAL) level[i] = 1u;
         else level[i] = 2u;
      }
      do {
         changed = 0;
         for (i = 0; i < fp->state_count; ++i) {
            const spec_fp_state_t *s = &fp->states[i];
            uint8_t candidate = level[i];
            size_t ei;
            if (s->kind == SPEC_NODE_DEAD) candidate = 0u;
            else if (s->kind == SPEC_NODE_STRONG_TERMINAL) candidate = 2u;
            else if (s->kind == SPEC_NODE_WEAK_TERMINAL) candidate = 1u;
            else if (s->kind == SPEC_NODE_ANY) {
               candidate = s->weak_exit ? 1u : 0u;
               for (ei = s->edge_head; ei != SIZE_MAX; ei = fp->edges[ei].next)
                  if (level[fp->edges[ei].to] > candidate)
                     candidate = level[fp->edges[ei].to];
            }
            else if (s->kind == SPEC_NODE_ALL) {
               candidate = s->weak_exit ? 1u : 2u;
               if (s->edge_count == 0u && !s->weak_exit) candidate = 0u;
               for (ei = s->edge_head; ei != SIZE_MAX; ei = fp->edges[ei].next) {
                  uint8_t l = level[fp->edges[ei].to];
                  if (l < candidate) candidate = l;
               }
            }
            else candidate = 0u;
            if (candidate < level[i]) {
               level[i] = candidate;
               changed = 1;
            }
         }
      } while (changed);
   }
   else {
      /* Detached-island discovery is intentionally stricter: an isolated cycle
       * is not enough to promote bytes as code.  Grow viability outward from
       * established/terminal evidence instead. */
      for (i = 0; i < fp->state_count; ++i) {
         if (fp->states[i].kind == SPEC_NODE_STRONG_TERMINAL) level[i] = 2u;
         else if (fp->states[i].kind == SPEC_NODE_WEAK_TERMINAL) level[i] = 1u;
      }
      do {
         changed = 0;
         for (i = 0; i < fp->state_count; ++i) {
            const spec_fp_state_t *s = &fp->states[i];
            uint8_t candidate = level[i];
            size_t ei;
            if (s->kind == SPEC_NODE_ANY) {
               if (s->weak_exit && candidate < 1u) candidate = 1u;
               for (ei = s->edge_head; ei != SIZE_MAX; ei = fp->edges[ei].next)
                  if (level[fp->edges[ei].to] > candidate)
                     candidate = level[fp->edges[ei].to];
            }
            else if (s->kind == SPEC_NODE_ALL) {
               uint8_t min_level = s->weak_exit ? 1u : 2u;
               if (s->edge_count == 0u && !s->weak_exit) min_level = 0u;
               for (ei = s->edge_head; ei != SIZE_MAX; ei = fp->edges[ei].next) {
                  uint8_t l = level[fp->edges[ei].to];
                  if (l == 0u) { min_level = 0u; break; }
                  if (l < min_level) min_level = l;
               }
               if (min_level > candidate) candidate = min_level;
            }
            if (candidate > level[i]) {
               level[i] = candidate;
               changed = 1;
            }
         }
      } while (changed);
   }
   {
      uint8_t result = level[root];
      if (levels_out) *levels_out = level;
      else free(level);
      return result;
   }
}

static int provenance_source_bank(const analysis_t *a, provenance_t source,
                                  size_t *bank_out)
{
   size_t physical, bi;
   if (source == PROVENANCE_NONE) return 0;
   physical = (size_t)(source - 1u);
   for (bi = 0u; bi < a->bank_count; ++bi) {
      const bank_t *b = &a->banks[bi];
      if (physical >= b->file_offset && physical < b->file_offset + b->size) {
         if (bank_out) *bank_out = bi;
         return 1;
      }
   }
   return 0;
}

/* A6 coverage comes from the A5 viability fixed point, not merely from bytes
 * that the broader A3 tracer happened to visit.  Only nodes with nonzero
 * greatest-fixed-point viability may explain a bank. */
static void spec_mark_viable_bank_evidence(const analysis_t *a,
                                           const spec_fp_t *fp,
                                           const uint8_t *level,
                                           spec_context_t *ctx)
{
   size_t i;
   if (!ctx->bank_evidence || ctx->bank_evidence_count == 0u || !level) return;
   for (i = 0u; i < fp->state_count; ++i) {
      const spec_fp_state_t *st = &fp->states[i];
      const bank_t *b;
      size_t node, source_bank;
      uint8_t opcode;
      address_mode_t mode;
      unsigned len, access;
      uint16_t operand = 0u, effective, bus;
      provenance_t source;
      if (level[i] == 0u || st->bank >= a->bank_count ||
          st->bank >= ctx->bank_evidence_count) continue;
      b = &a->banks[st->bank];
      if (st->off >= b->size || rom_offset_hidden(a, st->off)) continue;
      ctx->bank_evidence[st->bank] |= BANK_EVIDENCE_FETCH;
      node = b->file_offset + st->off;
      opcode = a->rom[node];
      mode = (address_mode_t)opcode_modes[opcode];
      len = instruction_length(mode);
      if (len >= 2u && st->off + len <= b->size) operand = a->rom[node + 1u];
      if (len >= 3u && st->off + len <= b->size)
         operand |= (uint16_t)a->rom[node + 2u] << 8;
      access = opcode_memory_access(opcode);
      if ((access & ACCESS_READ) && len != 0u && mode != AM_IMMEDIATE &&
          mode != AM_ACCUMULATOR && mode != AM_IMPLIED && mode != AM_RELATIVE) {
         source = state_operand_provenance(a, st->bank, st->mapper_config,
                                           &st->state, mode, operand,
                                           len >= 2u ? provenance_rom_source(a, st->bank,
                                                                            st->off + 1u)
                                                     : PROVENANCE_NONE);
         if (provenance_source_bank(a, source, &source_bank) &&
             source_bank < ctx->bank_evidence_count)
            ctx->bank_evidence[source_bank] |= BANK_EVIDENCE_DATA_READ;
      }
      if ((access & ACCESS_WRITE) &&
          resolve_effective_address(&st->state, mode, operand, &effective)) {
         unsigned reg;
         bus = (uint16_t)(effective & 0x1fffu);
         if ((bus & 0x1000u) == 0u && (bus & 0x0080u) == 0u) {
            reg = bus & 0x003fu;
            if (reg == 0x1bu || reg == 0x1cu || (reg >= 0x15u && reg <= 0x1au)) {
               source = known_store_provenance(opcode, &st->state);
               if (provenance_source_bank(a, source, &source_bank) &&
                   source_bank < ctx->bank_evidence_count)
                  ctx->bank_evidence[source_bank] |= BANK_EVIDENCE_DISPLAY;
            }
         }
      }
   }
}

/* A7 comparison consumes only mapper evidence attached to states that remain
 * live in A5's greatest fixed point.  This keeps a dead speculative arm from
 * proving the mapper whose own decoding created that arm. */
static void spec_mark_viable_mapper_evidence(const spec_fp_t *fp,
                                             const uint8_t *level,
                                             spec_context_t *ctx)
{
   size_t i;
   if (!level) return;
   for (i = 0u; i < fp->state_count; ++i) {
      unsigned e;
      if (level[i] == 0u) continue;
      e = fp->states[i].mapper_evidence;
      if (e & SPEC_MAPPER_EVIDENCE_ACTIVITY) ++ctx->viable_mapper_accesses;
      if (e & SPEC_MAPPER_EVIDENCE_SPECIFIC) ++ctx->viable_specific_selectors;
      if (e & SPEC_MAPPER_EVIDENCE_BANK_CHANGE) ++ctx->viable_bank_changes;
      if (e & SPEC_MAPPER_EVIDENCE_CART_RAM) ++ctx->viable_cart_ram_accesses;
      if (e & SPEC_MAPPER_EVIDENCE_CV_WRITE) ctx->viable_cv_write_port = 1;
      if (e & SPEC_MAPPER_EVIDENCE_UA_SWITCH) ctx->viable_ua_canonical_switch = 1;
      ctx->viable_canonical_selector_ports |= e & SPEC_MAPPER_EVIDENCE_PORT_PAIR;
      if (e & SPEC_MAPPER_EVIDENCE_SWITCH_SAVE) ++ctx->viable_switch_saves;
      ctx->viable_eff_ports |= e & SPEC_MAPPER_EVIDENCE_EFF_PORTS;
      ctx->viable_threeeplus_rom_windows |= fp->states[i].threeeplus_rom_window;
   }
}

static spec_result_t speculative_flow_ctx(const analysis_t *a, size_t start_bank,
                                          size_t start_off, uint16_t start_pc,
                                          mapper_config_t start_config,
                                          const abstract_state_t *input_state,
                                          spec_context_t *ctx)
{
   spec_fp_t fp;
   spec_result_t result = SPEC_SAFE_WEAK;
   size_t root = SIZE_MAX;

   if (!spec_fp_init(a, &fp)) {
      ctx->inconclusive = 1;
      return SPEC_SAFE_WEAK;
   }
   if (!spec_fp_enqueue_index(a, &fp, start_bank, start_off, start_pc, start_config,
                              input_state, ctx, &root)) {
      spec_fp_destroy(&fp);
      return SPEC_SAFE_WEAK;
   }

   while (fp.work_count != 0u) {
      size_t si = fp.work[--fp.work_count];
      spec_fp_state_t item = fp.states[si];
      const bank_t *b;
      size_t bi, off, node;
      uint16_t runtime_pc, canonical_pc;
      mapper_config_t mapper_config;
      uint8_t opcode;
      address_mode_t mode;
      unsigned len;
      uint16_t operand = 0;
      abstract_state_t output_state;
      flow_kind_t flow;
      size_t successor_bank;
      uint64_t broad_selector_banks = 0u;
      int broad_selector_no_switch = 0;
      int broad_selector_ambiguous = 0;
      int switched = 0;
      int switched_specific = 0;
      int wd_switched = 0;
      uint8_t wd_successor_config = (uint8_t)mapper_config;
      int fc_changed = 0, fc_commit = 0, fc_value_known = 0;
      uint16_t fc_successor_config;
      int e0_switched = 0;
      uint16_t e0_successor_config;
      int gl_switched = 0, gl_access = 0;
      mapper_config_t gl_successor_config;
      int cm_changed = 0, cm_mapping_changed = 0;
      mapper_config_t cm_successor_config;
      int e7_switched = 0, e7_specific = 0;
      uint16_t e7_successor_config;
      int threef_switched = 0, threef_value_known = 0;
      int threef_explicit_ref = 0, threee_ram_ref = 0;
      mapper_config_t threef_successor_config;
      int first_count = 0;
      int mapper_access = 0;

      /* The state array may be reallocated while processing successors, so the
       * current item is copied above.  Mark the canonical slot unqueued before
       * processing so a self-edge that widens it can schedule another pass. */
      fp.states[si].queued = 0u;
      fp.states[si].kind = SPEC_NODE_UNSET;
      fp.states[si].threeeplus_rom_window = 0u;
      bi = item.bank;
      off = item.off;
      runtime_pc = item.pc;
      mapper_config = item.mapper_config;
      if (bi >= a->bank_count) continue;
      b = &a->banks[bi];
      if (off >= b->size || rom_offset_hidden(a, off)) continue;
      node = b->file_offset + off;
      ++ctx->steps;

      /* Established control flow is authoritative for detached-island
       * discovery.  Static branch-edge validation deliberately walks through
       * tentatively established static bytes because that is what it is
       * validating. */
      if (!ctx->static_edge_validation && !ctx->hypothesis_viability &&
          (b->roles[off] & ROLE_CODE_START)) {
         if (ctx->counted) ++ctx->joins;
         fp.states[si].kind = SPEC_NODE_STRONG_TERMINAL;
         continue;
      }

      if (ctx->strict_conflicts &&
          (b->roles[off] & (ROLE_CODE_BYTE | ROLE_DATA_READ | ROLE_POSSIBLE | ROLE_VECTOR))) {
         fp.states[si].kind = SPEC_NODE_DEAD;
         continue;
      }

      opcode = a->rom[node];
      if (opcode_is_cpu_halt(opcode)) {
         ctx->hit_halt = 1;
         fp.states[si].kind = SPEC_NODE_DEAD;
         continue;
      }

      mode = (address_mode_t)opcode_modes[opcode];
      len = instruction_length(mode);
      if (len == 0u || off + len > b->size) {
         fp.states[si].kind = SPEC_NODE_WEAK_TERMINAL;
         continue;
      }
      if (ctx->strict_conflicts) {
         unsigned i;
         for (i = 1u; i < len; ++i) {
            uint8_t rr = b->roles[off + i];
            if (rr & (ROLE_CODE_START | ROLE_DATA_READ | ROLE_POSSIBLE | ROLE_VECTOR)) {
               fp.states[si].kind = SPEC_NODE_DEAD;
               break;
            }
         }
         if (fp.states[si].kind == SPEC_NODE_DEAD) continue;
      }

      if (ctx->counted && !ctx->counted[node]) {
         spec_opcode_class_t oc = speculative_opcode_class(opcode);
         ctx->counted[node] = 1u;
         first_count = 1;
         ++ctx->instructions;
         if (oc == SPEC_OPCODE_OFFICIAL) {
            ++ctx->official_instructions;
            ctx->plausibility_score += 4;
         }
         else {
            ++ctx->unofficial_instructions;
            if (oc == SPEC_OPCODE_STABLE) {
               ++ctx->stable_unofficial_instructions;
               ctx->plausibility_score += 1;
            }
            else {
               ++ctx->unstable_unofficial_instructions;
               ctx->plausibility_score -= 4;
            }
         }
      }
      if (len >= 2u) operand = a->rom[node + 1u];
      if (len >= 3u) operand |= (uint16_t)a->rom[node + 2u] << 8;
      canonical_pc = (mapper_is_wd_family(a->mapper) || a->mapper == MAP_FC ||
                      a->mapper == MAP_E0 || a->mapper == MAP_GL ||
                      a->mapper == MAP_CM || a->mapper == MAP_E7 ||
                      mapper_is_three_family(a->mapper))
                        ? runtime_pc
                        : (uint16_t)(b->origin + (uint16_t)off);
      transfer_state(a, bi, mapper_config, &item.state, &output_state, opcode, mode, operand,
                     len >= 2u ? provenance_rom_source(a, bi, off + 1u) : PROVENANCE_NONE);
      flow = instruction_flow(opcode);
      successor_bank = bi;
      wd_successor_config = (uint8_t)mapper_config;
      fc_successor_config = mapper_config;
      e0_successor_config = mapper_config;
      gl_successor_config = mapper_config;
      cm_successor_config = mapper_config;
      e7_successor_config = mapper_config;
      threef_successor_config = mapper_config;

      if (mapper_is_wd_family(a->mapper) && flow == FLOW_NEXT &&
          (opcode_memory_access(opcode) & ACCESS_READ)) {
         uint16_t effective;
         if (resolve_effective_address(&item.state, mode, operand, &effective) &&
             wd_hotspot_config(effective, &wd_successor_config)) {
            wd_switched = 1;
            if (ctx->counted) ++ctx->mapper_switches;
         }
      }
      if (fc_instruction_transition(a, &item.state, opcode, mode, operand,
                                    mapper_config, &fc_successor_config,
                                    &fc_commit, &fc_value_known)) {
         fc_changed = 1;
         /* Individual FC accesses overlap ordinary ROM traffic and F4/F8
          * selectors. Only a whole staged commit can establish the protocol. */
         if (ctx->counted) ++ctx->mapper_switches;
      }
      else if (flow == FLOW_NEXT && a->mapper == MAP_E0 &&
               (opcode_memory_access(opcode) & (ACCESS_READ | ACCESS_WRITE))) {
         uint16_t effective;
         if (resolve_effective_address(&item.state, mode, operand, &effective) &&
             e0_selector_config(effective, mapper_config, &e0_successor_config)) {
            e0_switched = 1;
            if (ctx->counted) ++ctx->mapper_switches;
         }
      }
      else if (flow == FLOW_NEXT && a->mapper == MAP_GL &&
               (opcode_memory_access(opcode) & ACCESS_READ)) {
         uint16_t effective;
         if (resolve_effective_address(&item.state, mode, operand, &effective)) {
            if (gl_selector_config(effective, mapper_config, &gl_successor_config,
                                   NULL, NULL, NULL)) {
               gl_access = 1;
               gl_switched = gl_successor_config != mapper_config;
               if (ctx->counted) ++ctx->mapper_switches;
            }
            else if (gl_control_config(effective, mapper_config,
                                       &gl_successor_config, NULL)) {
               gl_access = 1;
               gl_switched = gl_successor_config != mapper_config;
               if (ctx->counted && gl_switched) ++ctx->mapper_switches;
            }
         }
      }
      else if (flow == FLOW_NEXT && a->mapper == MAP_CM &&
               cm_instruction_transition(a, &item.state, opcode, mode, operand,
                                         &cm_successor_config)) {
         size_t old_bank, old_off, new_bank, new_off;
         uint16_t next_pc = (uint16_t)(canonical_pc + len);
         cm_changed = 1;
         if (cm_map_address(a, mapper_config, next_pc, &old_bank, &old_off) &&
             cm_map_address(a, cm_successor_config, next_pc, &new_bank, &new_off) &&
             old_bank != new_bank)
            cm_mapping_changed = 1;
         if (ctx->counted) ++ctx->mapper_switches;
      }
      else if (flow == FLOW_NEXT && a->mapper == MAP_E7 &&
               (opcode_memory_access(opcode) & (ACCESS_READ | ACCESS_WRITE))) {
         uint16_t effective;
         if (resolve_effective_address(&item.state, mode, operand, &effective) &&
             e7_selector_config(a, effective, mapper_config,
                                &e7_successor_config, &e7_specific)) {
            e7_switched = 1;
            if (ctx->counted) ++ctx->mapper_switches;
         }
      }
      else if (flow == FLOW_NEXT && mapper_is_three_family(a->mapper) &&
               three_write_selector(a, &item.state, opcode, mode, operand,
                                    &threef_value_known, &threef_successor_config,
                                    &threef_explicit_ref, &threee_ram_ref)) {
         threef_switched = 1;
         if (a->mapper == MAP_3EPLUS && threef_value_known && !threee_ram_ref) {
            uint8_t selector;
            /* Only count proven, in-range ROM selections that actually change
             * a window. A 3E/3F-style write or a no-op is not enough. */
            if (threef_store_value(&item.state, opcode, &selector) &&
                (selector & 0x3fu) < a->bank_count &&
                threef_successor_config != mapper_config)
               fp.states[si].threeeplus_rom_window |= (uint8_t)(1u << (selector >> 6));
         }
         if (ctx->counted && threef_explicit_ref) ++ctx->mapper_switches;
      }
      else if (flow == FLOW_NEXT &&
               broad_indexed_selector_possibilities(
                  a, &item.state, opcode, mode, operand, bi,
                  &broad_selector_banks, &broad_selector_no_switch)) {
         broad_selector_ambiguous = 1;
         /* Only claim that a selector definitely executed when every possible
          * index value hits this broad decoder.  Either way the successor
          * forks below preserve all feasible hardware continuations. */
         if (!broad_selector_no_switch && ctx->counted) ++ctx->mapper_switches;
      }
      else if (flow == FLOW_NEXT &&
               ((f0_instruction_transition(a, &item.state, opcode, mode, operand,
                                           bi, &successor_bank)) ||
                instruction_selector_bank(a, &item.state, opcode, mode, operand, bi,
                                          &successor_bank)) &&
               successor_bank < a->bank_count) {
         uint16_t selector_effective;
         switched = 1;
         switched_specific = mapper_has_precise_selector_edges(a->mapper);
         if (a->mapper == MAP_X07 &&
             resolve_effective_address(&item.state, mode, operand, &selector_effective))
            switched_specific = (selector_effective & 0x180fu) == 0x080du &&
               (successor_bank != bi || mode == AM_ABSOLUTE);
         /* SB shares low-space decodes with smaller mappers. An explicit
          * read in its canonical selector block (including RESET's
          * same-bank strobe) is evidence; incidental aliases are not. */
         if (a->mapper == MAP_SB &&
             resolve_effective_address(&item.state, mode, operand, &selector_effective)) {
            uint16_t bus = (uint16_t)(selector_effective & 0x1fffu);
            switched_specific = (opcode_memory_access(opcode) & ACCESS_READ) &&
               bus >= 0x0800u && bus < 0x0800u + a->bank_count &&
               (successor_bank != bi || mode == AM_ABSOLUTE);
         }
         /* Only exact $0220/$0240 bus accesses get this vote. The full
          * hardware aliases can easily arise from ordinary console I/O. */
         if ((a->mapper == MAP_UA || a->mapper == MAP_UASW) && successor_bank != bi &&
             resolve_effective_address(&item.state, mode, operand, &selector_effective)) {
            uint16_t bus = (uint16_t)(selector_effective & 0x1fffu);
            if (bus == 0x0220u || bus == 0x0240u)
               fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_UA_SWITCH;
         }
         if ((a->mapper == MAP_0840 || a->mapper == MAP_0FA0) &&
             resolve_effective_address(&item.state, mode, operand, &selector_effective)) {
            vcsc_canonical_selector_role_t role = vcsc_canonical_selector_role(
               a->mapper, (uint16_t)(selector_effective & 0x1fffu));
            if (role == VCSC_CANONICAL_SELECTOR_HOME)
               fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_HOME_PORT;
            if (role == VCSC_CANONICAL_SELECTOR_AWAY && successor_bank != bi)
               fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_AWAY_PORT;
         }
         /* JANE overlaps ordinary F6 at $1FF8/$1FF9.  Those two addresses
          * cannot prove JANE merely because the JANE hypothesis interprets
          * them that way; only JANE's exclusive $1FF0/$1FF1 selectors are
          * execution-local family evidence. */
         if (switched_specific && a->mapper == MAP_JANE &&
             resolve_effective_address(&item.state, mode, operand, &selector_effective)) {
            uint16_t selector_bus = (uint16_t)(selector_effective & 0x1fffu);
            switched_specific = selector_bus == 0x1ff0u || selector_bus == 0x1ff1u;
         }
         if (ctx->counted) ++ctx->mapper_switches;
      }

      mapper_access = wd_switched || fc_changed || e0_switched || gl_access ||
                      cm_changed || e7_switched || threef_switched || switched ||
                      (broad_selector_ambiguous && !broad_selector_no_switch);
      if (mapper_access)
         fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_ACTIVITY;
      /* A7 keeps two distinct facts: executing a narrow mapper selector is
       * positive mapper evidence even when it re-selects the current bank;
       * an actual bank change is stronger continuation evidence recorded by
       * SPEC_MAPPER_EVIDENCE_BANK_CHANGE below.  Conflating the two made a
       * canonical F8 LDA $1FF8 disappear as evidence whenever bank 0 was
       * already active. */
      if (e0_switched && mode == AM_ABSOLUTE) {
         uint16_t e0_effective;
         if (resolve_effective_address(&item.state, mode, operand, &e0_effective)) {
            uint16_t e0_bus = (uint16_t)(e0_effective & 0x1fffu);
            /* E7 also decodes $1FE4-$1FEB on 8K images.  Executing one of
             * those addresses cannot be E0-specific merely because the E0
             * hypothesis assigns it a segment switch. */
            if (e0_bus >= 0x1fe4u && e0_bus <= 0x1febu) e0_switched = 2;
         }
      }
      if ((switched && switched_specific) ||
          (wd_switched && wd_successor_config != (uint8_t)mapper_config) ||
          (e0_switched == 1 && mode == AM_ABSOLUTE &&
           e0_successor_config != mapper_config) ||
          (e7_switched && e7_specific) ||
          (cm_changed && (a->ignore_signature ? cm_mapping_changed :
                          is_probably_cm(a->rom, a->rom_size))) ||
          (threef_switched && (threef_explicit_ref || threee_ram_ref)))
         fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_SPECIFIC;
      if ((switched && successor_bank != bi) ||
          (wd_switched && wd_successor_config != (uint8_t)mapper_config) ||
          (e0_switched && e0_successor_config != mapper_config) ||
          (gl_switched && gl_successor_config != mapper_config) ||
          (cm_changed && cm_mapping_changed) ||
          (e7_switched && e7_successor_config != mapper_config) ||
          (threef_switched && threef_value_known &&
           threef_successor_config != mapper_config))
         fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_BANK_CHANGE;

      if (flow == FLOW_NEXT && (opcode_memory_access(opcode) & (ACCESS_READ | ACCESS_WRITE))) {
         uint16_t effective;
         if (mapper_access) {
            if (first_count) {
               ++ctx->mapper_hardware_accesses;
               ctx->plausibility_score += 2;
            }
         }
         else if (resolve_effective_address(&item.state, mode, operand, &effective)) {
            unsigned access = opcode_memory_access(opcode);
            uint16_t bus = (uint16_t)(effective & 0x1fffu);
            spec_hw_class_t hc = speculative_hardware_access(
               effective, access);
            int read_source = 1;
            if (a->mapper == MAP_EFF) {
               if ((access & ACCESS_WRITE) && bus >= 0x1ff0u && bus <= 0x1ff3u)
                  fp.states[si].mapper_evidence |= bus < 0x1ff2u ?
                     SPEC_MAPPER_EVIDENCE_EFF_SCL : SPEC_MAPPER_EVIDENCE_EFF_SDA;
               if ((access & ACCESS_READ) && bus == 0x1ff4u)
                  fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_EFF_SAMPLE;
            }
            if (hc == SPEC_HW_INVALID && !ctx->hypothesis_viability) {
               ctx->hit_invalid_hardware = 1;
               fp.states[si].kind = SPEC_NODE_DEAD;
               continue;
            }
            /* Undefined TIA reads are open-bus-like and writes are harmless
             * no-ops on real hardware.  They remain useful negative evidence
             * for detached-island discovery, but are not a hard contradiction
             * when reached from an established RESET hypothesis. */
            if ((access & ACCESS_READ) && hc != SPEC_HW_INVALID)
               read_source = speculative_nonmapper_read_source(
                  a, bi, mapper_config, 1, effective);
            if (!ctx->hypothesis_viability && (access & ACCESS_READ) &&
                hc != SPEC_HW_INVALID && !read_source) {
               ctx->hit_invalid_hardware = 1;
               fp.states[si].kind = SPEC_NODE_DEAD;
               continue;
            }
            if (!ctx->hypothesis_viability && (access & ACCESS_WRITE) &&
                hc != SPEC_HW_INVALID &&
                !speculative_nonmapper_write_sink(a, bi, mapper_config, 1,
                                                  effective) &&
                !((access & ACCESS_READ) && read_source)) {
               ctx->hit_invalid_hardware = 1;
               fp.states[si].kind = SPEC_NODE_DEAD;
               continue;
            }
            if (mapper_specific_cart_ram_access(a, mapper_config, effective, access))
               fp.states[si].mapper_evidence |= spec_cart_ram_evidence(a, access);
            if (first_count && hc == SPEC_HW_CANONICAL) {
               ++ctx->canonical_hardware_accesses;
               ctx->plausibility_score += 2;
            }
            else if (first_count && hc == SPEC_HW_MIRROR) {
               ++ctx->mirrored_hardware_accesses;
               ctx->plausibility_score -= 1;
            }
         }
         else {
            unsigned access = opcode_memory_access(opcode);
            if (mapper_specific_cart_ram_access_proven(a, mapper_config,
                                                       &item.state, mode, operand,
                                                       access))
               fp.states[si].mapper_evidence |= spec_cart_ram_evidence(a, access);
         }
      }

      switch (flow) {
      case FLOW_NEXT:
         fp.states[si].kind = SPEC_NODE_ANY;
         if (mapper_is_wd_family(a->mapper)) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            size_t next_bank, next_off;
            /* WD selector reads take effect after a short hardware delay.
             * Instruction-level analysis cannot place that latch edge exactly,
             * so preserve both the old and new arrangement successors.  This
             * mirrors the established tracer and lets viability reject only
             * the arrangement whose continuation is actually dead. */
            if (wd_map_address(a, (uint8_t)mapper_config, next_pc,
                               &next_bank, &next_off)) {
               if (!spec_fp_link_enqueue(a, &fp, si, next_bank, next_off, next_pc,
                                         mapper_config, &output_state, ctx))
                  goto inconclusive;
            }
            if (wd_switched && wd_successor_config != (uint8_t)mapper_config &&
                wd_map_address(a, wd_successor_config, next_pc,
                               &next_bank, &next_off)) {
               if (!spec_fp_link_enqueue(a, &fp, si, next_bank, next_off, next_pc,
                                         wd_successor_config, &output_state, ctx))
                  goto inconclusive;
            }
         }
         else if (a->mapper == MAP_FC) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            uint16_t next_config = fc_changed ? fc_successor_config : mapper_config;
            size_t next_bank = bi, next_off;
            if (fc_commit) {
               if (next_config != FC_CONFIG_UNKNOWN) {
                  next_bank = (size_t)(next_config % a->bank_count);
                  if (cart_target_offset(&a->banks[next_bank], next_pc, &next_off)) {
                     size_t old_off;
                     if (next_bank != bi &&
                         cart_target_offset(&a->banks[bi], next_pc, &old_off) &&
                         opcode_is_cpu_halt(a->rom[a->banks[bi].file_offset + old_off]) &&
                         !opcode_is_cpu_halt(a->rom[a->banks[next_bank].file_offset + next_off])) {
                        ++ctx->switch_avoided_halts;
                        fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_SWITCH_SAVE;
                     }
                     if (!spec_fp_link_enqueue(a, &fp, si, next_bank, next_off, next_pc,
                                          next_config, &output_state, ctx))
                        goto inconclusive;
                  }
               }
            }
            else if (cart_target_offset(&a->banks[bi], next_pc, &next_off)) {
               if (!spec_fp_link_enqueue(a, &fp, si, bi, next_off, next_pc,
                                    next_config, &output_state, ctx))
                  goto inconclusive;
            }
         }
         else if (a->mapper == MAP_E0) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            uint16_t next_config = e0_switched ? e0_successor_config : mapper_config;
            size_t next_bank, next_off;
            if (e0_map_address(a, next_config, next_pc, &next_bank, &next_off)) {
               size_t old_bank, old_off;
               if (e0_switched &&
                   e0_map_address(a, mapper_config, next_pc, &old_bank, &old_off) &&
                   old_bank != next_bank &&
                   opcode_is_cpu_halt(a->rom[a->banks[old_bank].file_offset + old_off]) &&
                   !opcode_is_cpu_halt(a->rom[a->banks[next_bank].file_offset + next_off])) {
                  ++ctx->switch_avoided_halts;
                  fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_SWITCH_SAVE;
               }
               if (!spec_fp_link_enqueue(a, &fp, si, next_bank, next_off, next_pc,
                                    next_config, &output_state, ctx))
                  goto inconclusive;
            }
         }
         else if (a->mapper == MAP_GL) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            mapper_config_t next_config = gl_switched ? gl_successor_config : mapper_config;
            size_t next_bank, next_off;
            if (gl_map_address(a, next_config, next_pc, &next_bank, &next_off)) {
               size_t old_bank, old_off;
               if (gl_switched &&
                   gl_map_address(a, mapper_config, next_pc, &old_bank, &old_off) &&
                   old_bank != next_bank &&
                   opcode_is_cpu_halt(a->rom[a->banks[old_bank].file_offset + old_off]) &&
                   !opcode_is_cpu_halt(a->rom[a->banks[next_bank].file_offset + next_off])) {
                  ++ctx->switch_avoided_halts;
                  fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_SWITCH_SAVE;
               }
               if (!spec_fp_link_enqueue(a, &fp, si, next_bank, next_off, next_pc,
                                    next_config, &output_state, ctx))
                  goto inconclusive;
            }
            /* RAM-selected GameLine windows are valid but mutable; the local
             * speculative validator has no sound byte image for them. */
         }
         else if (a->mapper == MAP_CM) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            mapper_config_t next_config = cm_changed ? cm_successor_config : mapper_config;
            size_t next_bank, next_off;
            if (cm_map_address(a, next_config, next_pc, &next_bank, &next_off)) {
               size_t old_bank, old_off;
               if (cm_changed &&
                   cm_map_address(a, mapper_config, next_pc, &old_bank, &old_off) &&
                   old_bank != next_bank &&
                   opcode_is_cpu_halt(a->rom[a->banks[old_bank].file_offset + old_off]) &&
                   !opcode_is_cpu_halt(a->rom[a->banks[next_bank].file_offset + next_off])) {
                  ++ctx->switch_avoided_halts;
                  fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_SWITCH_SAVE;
               }
               if (!spec_fp_link_enqueue(a, &fp, si, next_bank, next_off, next_pc,
                                         next_config, &output_state, ctx))
                  goto inconclusive;
            }
            /* RAM-selected upper 2K or unknown SWCHA values are valid hardware
             * states but do not provide a trustworthy ROM byte continuation. */
         }
         else if (a->mapper == MAP_E7) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            uint16_t next_config = e7_switched ? e7_successor_config : mapper_config;
            size_t next_bank, next_off;
            if (e7_map_address(a, next_config, next_pc, &next_bank, &next_off)) {
               size_t old_bank, old_off;
               if (e7_switched &&
                   e7_map_address(a, mapper_config, next_pc, &old_bank, &old_off) &&
                   old_bank != next_bank &&
                   opcode_is_cpu_halt(a->rom[a->banks[old_bank].file_offset + old_off]) &&
                   !opcode_is_cpu_halt(a->rom[a->banks[next_bank].file_offset + next_off])) {
                  ++ctx->switch_avoided_halts;
                  fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_SWITCH_SAVE;
               }
               if (!spec_fp_link_enqueue(a, &fp, si, next_bank, next_off, next_pc,
                                    next_config, &output_state, ctx))
                  goto inconclusive;
            }
         }
         else if (mapper_is_three_family(a->mapper)) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            mapper_config_t next_config = threef_switched ? threef_successor_config : mapper_config;
            size_t next_bank, next_off;
            if (threef_map_address(a, next_config, next_pc, &next_bank, &next_off)) {
               size_t old_bank, old_off;
               if (threef_switched && threef_value_known &&
                   threef_map_address(a, mapper_config, next_pc, &old_bank, &old_off) &&
                   old_bank != next_bank &&
                   opcode_is_cpu_halt(a->rom[a->banks[old_bank].file_offset + old_off]) &&
                   !opcode_is_cpu_halt(a->rom[a->banks[next_bank].file_offset + next_off])) {
                  ++ctx->switch_avoided_halts;
                  fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_SWITCH_SAVE;
               }
               if (!spec_fp_link_enqueue(a, &fp, si, next_bank, next_off, next_pc,
                                    next_config, &output_state, ctx))
                  goto inconclusive;
            }
         }
         else if (a->mapper == MAP_OMNI) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            size_t nb, no;
            if (omni_map_rom(a, next_pc, &nb, &no) &&
                !spec_fp_link_enqueue(a, &fp, si, nb, no, next_pc, 0u, &output_state, ctx))
               goto inconclusive;
         }
         else if (off + len < b->size) {
            if (broad_selector_ambiguous) {
               size_t nb;
               if (broad_selector_no_switch &&
                   !spec_fp_link_enqueue(a, &fp, si, bi, off + len,
                                      (uint16_t)(a->banks[bi].origin +
                                                 (uint16_t)(off + len)),
                                      0u, &output_state, ctx))
                  goto inconclusive;
               for (nb = 0u; nb < a->bank_count && nb < 64u; ++nb) {
                  if (!(broad_selector_banks & (UINT64_C(1) << nb))) continue;
                  if (!spec_fp_link_enqueue(a, &fp, si, nb, off + len,
                                         (uint16_t)(a->banks[nb].origin +
                                                    (uint16_t)(off + len)),
                                         0u, &output_state, ctx))
                     goto inconclusive;
               }
            }
            else {
               size_t nb = switched ? successor_bank : bi;
               if (switched && successor_bank != bi &&
                   opcode_is_cpu_halt(a->rom[b->file_offset + off + len]) &&
                   !opcode_is_cpu_halt(a->rom[a->banks[successor_bank].file_offset + off + len])) {
                  ++ctx->switch_avoided_halts;
                  fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_SWITCH_SAVE;
               }
               if (!spec_fp_link_enqueue(a, &fp, si, nb, off + len,
                                    (uint16_t)(a->banks[nb].origin + (uint16_t)(off + len)),
                                    0u, &output_state, ctx))
                  goto inconclusive;
            }
         }
         if (fp.states[si].edge_count == 0u)
            fp.states[si].kind = SPEC_NODE_WEAK_TERMINAL;
         break;

      case FLOW_BRANCH: {
         int8_t disp = (int8_t)(uint8_t)operand;
         uint16_t target = (uint16_t)(canonical_pc + 2u + disp);
         int known = 0, taken = 0;
         if (ctx->counted) ++ctx->control_transfers;
         fp.states[si].kind = SPEC_NODE_ANY;
         known = speculative_branch_outcome(opcode, &output_state, &taken);

         /* Branch-edge validation is intentionally one unknown branch deep.
          * The unresolved branch itself remains inconclusive and each deeper
          * edge gets its own later confidence check in established analysis. */
         if (ctx->static_edge_validation && !known) {
            fp.states[si].kind = SPEC_NODE_WEAK_TERMINAL;
            break;
         }
         if ((!known || taken) && !is_cart_address(target) &&
             !speculative_target_is_riot_ram(target))
            ctx->hit_invalid_target = 1;
         if ((!known || taken) && speculative_target_is_riot_ram(target))
            fp.states[si].weak_exit = 1u;

#define ENQUEUE_BRANCH_EDGE(map_call, edge_pc, edge_taken)                    \
         do {                                                                  \
            size_t eb, eo;                                                     \
            abstract_state_t es;                                               \
            if (state_constrain_branch_edge(opcode, &output_state,             \
                                            (edge_taken), &es) &&              \
                (map_call)) {                                                  \
               if (!spec_fp_link_enqueue(a, &fp, si, eb, eo, (edge_pc), mapper_config, \
                                    &es, ctx))                                  \
                  goto inconclusive;                                           \
            }                                                                  \
         } while (0)

         if (mapper_is_wd_family(a->mapper)) {
            if (!known || !taken) {
               uint16_t ep = (uint16_t)(canonical_pc + 2u);
               ENQUEUE_BRANCH_EDGE(wd_map_address(a, (uint8_t)mapper_config, ep, &eb, &eo), ep, 0);
            }
            if ((!known || taken) && is_cart_address(target))
               ENQUEUE_BRANCH_EDGE(wd_map_address(a, (uint8_t)mapper_config, target, &eb, &eo), target, 1);
         }
         else if (a->mapper == MAP_FC) {
            if (!known || !taken) {
               uint16_t ep = (uint16_t)(canonical_pc + 2u);
               ENQUEUE_BRANCH_EDGE(fc_map_address(a, bi, ep, &eb, &eo), ep, 0);
            }
            if ((!known || taken) && is_cart_address(target))
               ENQUEUE_BRANCH_EDGE(fc_map_address(a, bi, target, &eb, &eo), target, 1);
         }
         else if (a->mapper == MAP_E0) {
            if (!known || !taken) {
               uint16_t ep = (uint16_t)(canonical_pc + 2u);
               ENQUEUE_BRANCH_EDGE(e0_map_address(a, mapper_config, ep, &eb, &eo), ep, 0);
            }
            if ((!known || taken) && is_cart_address(target))
               ENQUEUE_BRANCH_EDGE(e0_map_address(a, mapper_config, target, &eb, &eo), target, 1);
         }
         else if (a->mapper == MAP_GL) {
            if (!known || !taken) {
               uint16_t ep = (uint16_t)(canonical_pc + 2u);
               ENQUEUE_BRANCH_EDGE(gl_map_address(a, mapper_config, ep, &eb, &eo), ep, 0);
            }
            if ((!known || taken) && is_cart_address(target))
               ENQUEUE_BRANCH_EDGE(gl_map_address(a, mapper_config, target, &eb, &eo), target, 1);
         }
         else if (a->mapper == MAP_CM) {
            if (!known || !taken) {
               uint16_t ep = (uint16_t)(canonical_pc + 2u);
               ENQUEUE_BRANCH_EDGE(cm_map_address(a, mapper_config, ep, &eb, &eo), ep, 0);
            }
            if ((!known || taken) && is_cart_address(target))
               ENQUEUE_BRANCH_EDGE(cm_map_address(a, mapper_config, target, &eb, &eo), target, 1);
         }
         else if (a->mapper == MAP_E7) {
            if (!known || !taken) {
               uint16_t ep = (uint16_t)(canonical_pc + 2u);
               ENQUEUE_BRANCH_EDGE(e7_map_address(a, mapper_config, ep, &eb, &eo), ep, 0);
            }
            if ((!known || taken) && is_cart_address(target))
               ENQUEUE_BRANCH_EDGE(e7_map_address(a, mapper_config, target, &eb, &eo), target, 1);
         }
         else if (mapper_is_three_family(a->mapper)) {
            if (!known || !taken) {
               uint16_t ep = (uint16_t)(canonical_pc + 2u);
               ENQUEUE_BRANCH_EDGE(threef_map_address(a, mapper_config, ep, &eb, &eo), ep, 0);
            }
            if ((!known || taken) && is_cart_address(target))
               ENQUEUE_BRANCH_EDGE(threef_map_address(a, mapper_config, target, &eb, &eo), target, 1);
         }
         else if (a->mapper == MAP_OMNI) {
            if (!known || !taken) {
               uint16_t ep = (uint16_t)(canonical_pc + 2u);
               ENQUEUE_BRANCH_EDGE(omni_map_rom(a, ep, &eb, &eo), ep, 0);
            }
            if (!known || taken)
               ENQUEUE_BRANCH_EDGE(omni_map_rom(a, target, &eb, &eo), target, 1);
         }
         else {
            if (!known || !taken) {
               abstract_state_t es;
               if (off + 2u < b->size &&
                   state_constrain_branch_edge(opcode, &output_state, 0, &es) &&
                   !spec_fp_link_enqueue(a, &fp, si, bi, off + 2u,
                                    (uint16_t)(canonical_pc + 2u), 0u, &es, ctx))
                  goto inconclusive;
            }
            if (!known || taken) {
               abstract_state_t es;
               size_t toff;
               if (is_cart_address(target) && cart_target_offset(b, target, &toff) &&
                   state_constrain_branch_edge(opcode, &output_state, 1, &es) &&
                   !rom_offset_hidden(a, toff) &&
                   !spec_fp_link_enqueue(a, &fp, si, bi, toff, target, 0u, &es, ctx))
                  goto inconclusive;
            }
         }
#undef ENQUEUE_BRANCH_EDGE
         break;
      }

      case FLOW_JSR: {
         abstract_state_t after_call;
         uint16_t cont_pc = (uint16_t)(canonical_pc + 3u);
         int call_enqueued = 0;
         int cont_enqueued = 0;
         size_t tb, to, cb, co;
         if (ctx->counted) ++ctx->control_transfers;
         fp.states[si].kind = SPEC_NODE_ALL;
         memset(&after_call, 0, sizeof(after_call));

         if (a->mapper == MAP_FE) {
            tb = fe_jsr_target_bank(operand);
            if (tb < a->bank_count &&
                cart_target_offset(&a->banks[tb], operand, &to) &&
                !rom_offset_hidden(a, to)) {
               if (tb != bi) {
                  fp.states[si].mapper_evidence |=
                     SPEC_MAPPER_EVIDENCE_ACTIVITY |
                     SPEC_MAPPER_EVIDENCE_BANK_CHANGE;
                  /* Every JSR pushes through $01FE for one stack-pointer value;
                   * under an FE hypothesis that can reinterpret an otherwise
                   * ordinary target-high byte as a bankswitch.  Do not let that
                   * self-prove FE. Only credit established signatures here;
                   * the bounded RESET run can separately witness the latch.
                   * A switch-save remains stronger evidence below. */
                   if (!a->ignore_signature &&
                       (is_probably_fe(a->rom, a->rom_size) ||
                        mapper_tail_signature_matches(a->rom, a->rom_size, MAP_FE)))
                     fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_SPECIFIC;
                  if (ctx->counted) ++ctx->mapper_switches;
                  if (opcode_is_cpu_halt(a->rom[b->file_offset + to]) &&
                      !opcode_is_cpu_halt(a->rom[a->banks[tb].file_offset + to])) {
                     ++ctx->switch_avoided_halts;
                     fp.states[si].mapper_evidence |= SPEC_MAPPER_EVIDENCE_SWITCH_SAVE;
                  }
               }
               if (!spec_fp_link_enqueue(a, &fp, si, tb, to, operand, 0u,
                                         &output_state, ctx))
                  goto inconclusive;
               call_enqueued = 1;
            }
            if (off + 3u < b->size) {
               if (!spec_fp_link_enqueue(a, &fp, si, bi, off + 3u, cont_pc, 0u,
                                         &after_call, ctx))
                  goto inconclusive;
               cont_enqueued = 1;
            }
         }
         else {
            if (mapped_rom_byte(a, bi, mapper_config, operand, NULL, &tb, &to)) {
               if (!spec_fp_link_enqueue(a, &fp, si, tb, to, operand,
                                         mapper_config, &output_state, ctx))
                  goto inconclusive;
               call_enqueued = 1;
            }
            if (mapped_rom_byte(a, bi, mapper_config, cont_pc, NULL, &cb, &co)) {
               if (!spec_fp_link_enqueue(a, &fp, si, cb, co, cont_pc,
                                         mapper_config, &after_call, ctx))
                  goto inconclusive;
               cont_enqueued = 1;
            }
         }

         if (!call_enqueued) {
            if (speculative_target_is_riot_ram(operand) || is_cart_address(operand)) {
               fp.states[si].weak_exit = 1u;
            }
            else {
               ctx->hit_invalid_target = 1;
               fp.states[si].kind = SPEC_NODE_DEAD;
            }
         }
         if (fp.states[si].kind != SPEC_NODE_DEAD && !cont_enqueued) {
            if (speculative_target_is_riot_ram(cont_pc) || is_cart_address(cont_pc)) {
               fp.states[si].weak_exit = 1u;
            }
            else {
               ctx->hit_invalid_target = 1;
               fp.states[si].kind = SPEC_NODE_DEAD;
            }
         }
         break;
      }

      case FLOW_JMP_ABSOLUTE: {
         size_t tb, to;
         int mapped = 0;
         if (ctx->counted) ++ctx->control_transfers;
         fp.states[si].kind = SPEC_NODE_ANY;

         if (a->mapper == MAP_FE) {
            if (bi < a->bank_count && cart_target_offset(b, operand, &to)) {
               tb = bi;
               mapped = 1;
            }
         }
         else {
            mapped = mapped_rom_byte(a, bi, mapper_config, operand,
                                     NULL, &tb, &to);
         }

         if (mapped && !rom_offset_hidden(a, to)) {
            if (!spec_fp_link_enqueue(a, &fp, si, tb, to, operand,
                                      mapper_config, &output_state, ctx))
               goto inconclusive;
         }
         else if (speculative_target_is_riot_ram(operand) || is_cart_address(operand)) {
            fp.states[si].kind = SPEC_NODE_WEAK_TERMINAL;
         }
         else {
            ctx->hit_invalid_target = 1;
            fp.states[si].kind = SPEC_NODE_DEAD;
         }
         break;
      }

      case FLOW_JMP_INDIRECT:
         if (a->mapper == MAP_OMNI) {
            uint16_t hi_addr = (uint16_t)((operand & 0xff00u) | ((operand + 1u) & 0xffu));
            uint8_t lo, hi;
            if (state_read_byte(a, bi, 0u, &item.state, operand, &lo) &&
                state_read_byte(a, bi, 0u, &item.state, hi_addr, &hi)) {
               uint16_t target = (uint16_t)(lo | ((uint16_t)hi << 8));
               size_t tb, to;
               if (omni_map_rom(a, target, &tb, &to)) {
                  fp.states[si].kind = SPEC_NODE_ANY;
                  if (!spec_fp_link_enqueue(a, &fp, si, tb, to, target, 0u, &output_state, ctx))
                     goto inconclusive;
                  break;
               }
            }
         }
         if (ctx->counted) {
            ++ctx->control_transfers;
            ++ctx->terminals;
            ++ctx->unresolved_terminals;
         }
         fp.states[si].kind = SPEC_NODE_WEAK_TERMINAL;
         break;

      case FLOW_RTS:
         if (ctx->counted) ++ctx->terminals;
         fp.states[si].kind = SPEC_NODE_STRONG_TERMINAL;
         break;

      case FLOW_STOP:
         if (ctx->counted) ++ctx->terminals;
         fp.states[si].kind = SPEC_NODE_STRONG_TERMINAL;
         break;
      }
   }

   if (ctx->inconclusive) result = SPEC_SAFE_WEAK;
   else {
      uint8_t *levels = NULL;
      uint8_t viability = spec_fp_root_viability(&fp, root,
                                                 ctx->hypothesis_viability,
                                                 ctx->bank_evidence ? &levels : NULL);
      if (levels) {
         spec_mark_viable_bank_evidence(a, &fp, levels, ctx);
         spec_mark_viable_mapper_evidence(&fp, levels, ctx);
         free(levels);
      }
      result = viability >= 2u ? SPEC_SAFE_STRONG :
               (viability == 1u ? SPEC_SAFE_WEAK : SPEC_REJECT);
   }
   spec_fp_destroy(&fp);
   return result;

inconclusive:
   ctx->inconclusive = 1;
   spec_fp_destroy(&fp);
   return SPEC_SAFE_WEAK;
}


static spec_result_t speculative_flow(const analysis_t *a, size_t bi,
                                      size_t off,
                                      const abstract_state_t *input_state,
                                      spec_context_t *ctx)
{
   uint16_t pc = (uint16_t)(a->banks[bi].origin + (uint16_t)off);
   mapper_config_t config = a->mapper == MAP_FC ? FC_CONFIG_UNKNOWN : 0u;
   if (a->mapper == MAP_E0) config = e0_seed_config(bi, pc);
   else if (a->mapper == MAP_GL) config = gl_seed_config(bi, pc);
   else if (a->mapper == MAP_CM) config = (mapper_config_t)(0xfcu | (bi & 3u));
   else if (a->mapper == MAP_E7) config = e7_seed_config(bi, pc, a->bank_count);
   else if (mapper_is_three_family(a->mapper)) config = three_seed_config(a, bi, pc);
   return speculative_flow_ctx(a, bi, off, pc, config, input_state, ctx);
}

/* Static analysis deliberately over-approximates an unknown conditional
 * branch by considering both arms.  Concrete startup/H2 discovery gives us a
 * useful confidence boundary: an arm observed concretely from this same
 * physical branch/runtime-PC/mapper context is established immediately; an arm
 * never observed from that source context gets a local,
 * mapper-aware sanity walk before it is allowed to become established-static
 * code.  The walk follows deterministic instructions and mapper transitions,
 * including a hotspot that changes the bank supplying the very next opcode.
 * It rejects HLT/JAM/KIL (and impossible low-memory execution), but stops
 * inconclusively at a second unresolved branch rather than letting uncertainty
 * snowball backwards and reject the original edge.
 *
 * This is negative evidence only.  An unresolved continuation or allocation
 * failure keeps the edge; lack of proof must never erase valid code. */
static int static_branch_successor_allowed(analysis_t *a, size_t bi, size_t off,
                                           uint16_t runtime_pc,
                                           mapper_config_t mapper_config,
                                           const abstract_state_t *state)
{
   spec_context_t ctx;
   spec_result_t result;
   if (!a->concrete_available || bi >= a->bank_count) return 1;
   if (off >= a->banks[bi].size || rom_offset_hidden(a, off)) return 1;

   memset(&ctx, 0, sizeof(ctx));
   ctx.static_edge_validation = 1;
   ++a->static_branch_edges_checked;
   result = speculative_flow_ctx(a, bi, off, runtime_pc, mapper_config,
                                 state, &ctx);

   if (ctx.inconclusive) {
      ++a->static_branch_edges_inconclusive;
      return 1;
   }
   if (result == SPEC_REJECT) {
      ++a->static_branch_edges_rejected;
      if (ctx.hit_halt) ++a->static_branch_edges_rejected_halt;
      return 0;
   }
   return 1;
}

static int concrete_branch_edge_observed(const analysis_t *a, size_t bank,
                                         size_t off, uint16_t runtime_pc,
                                         mapper_config_t mapper_config, int taken)
{
   size_t physical;
   uint8_t bit = taken ? 0x02u : 0x01u;
   if (!a->concrete_available || !a->concrete_rom_branch_edges ||
       !a->concrete_rom_pc || !a->concrete_rom_state ||
       bank >= a->bank_count || off >= a->banks[bank].size)
      return 0;
   physical = a->banks[bank].file_offset + off;
   return physical < a->rom_size &&
          a->concrete_rom_state[physical].valid &&
          a->concrete_rom_pc[physical] == runtime_pc &&
          a->concrete_rom_state[physical].mapper_config == mapper_config &&
          (a->concrete_rom_branch_edges[physical] & bit) != 0u;
}

static int push_static_branch_candidate(analysis_t *a, size_t bank, size_t off,
                                        uint16_t pc, mapper_config_t mapper_config,
                                        const abstract_state_t *state,
                                        int validate, int label,
                                        int branch_target)
{
   bank_t *b;
   if (bank >= a->bank_count) return 1;
   b = &a->banks[bank];
   if (off >= b->size) return 1;
   if (rom_offset_hidden(a, off)) {
      if (branch_target) ++a->dynamic_control_exits;
      return 1;
   }
   if (validate &&
       !static_branch_successor_allowed(a, bank, off, pc, mapper_config, state))
      return 1;
   if (label) mark_label(b, off);
   if (branch_target && !a->speculative_phase && off < 0x80u &&
       (a->mapper == MAP_4K || a->mapper == MAP_F8 ||
        a->mapper == MAP_F6 || a->mapper == MAP_F4))
      ++a->superchip_exec_conflicts;
   return push_work_state_ctx(a, bank, off, state, pc, mapper_config);
}

/* Map one conditional-branch successor exactly as the normal static tracer
 * would, then apply the confidence gate above before queueing it.  3F/3E with
 * unknown lower-window selection preserves all possible ROM banks; each gets
 * validated independently so one bad bank does not suppress a good one. */
static int push_static_branch_address_state(analysis_t *a, size_t active_bank,
                                            mapper_config_t mapper_config,
                                            uint16_t address,
                                            const abstract_state_t *state,
                                            int validate, int label,
                                            int branch_target)
{
   size_t bank, off;

   if (mapper_is_wd_family(a->mapper)) {
      if (!wd_map_address(a, (uint8_t)mapper_config, address, &bank, &off)) return 1;
      return push_static_branch_candidate(a, bank, off, address, mapper_config,
                                          state, validate,
                                          label || bank != active_bank,
                                          branch_target);
   }
   if (a->mapper == MAP_FC) {
      if (!fc_map_address(a, active_bank, address, &bank, &off)) return 1;
      return push_static_branch_candidate(a, bank, off, address, mapper_config,
                                          state, validate,
                                          label || bank != active_bank,
                                          branch_target);
   }
   if (a->mapper == MAP_E0) {
      if (!e0_map_address(a, mapper_config, address, &bank, &off)) return 1;
      return push_static_branch_candidate(a, bank, off, address, mapper_config,
                                          state, validate,
                                          label || bank != active_bank,
                                          branch_target);
   }
   if (a->mapper == MAP_GL) {
      if (!gl_map_address(a, mapper_config, address, &bank, &off)) return 1;
      return push_static_branch_candidate(a, bank, off, address, mapper_config,
                                          state, validate,
                                          label || bank != active_bank,
                                          branch_target);
   }
   if (a->mapper == MAP_E7) {
      if (!e7_map_address(a, mapper_config, address, &bank, &off)) return 1;
      return push_static_branch_candidate(a, bank, off, address, mapper_config,
                                          state, validate,
                                          label || bank != active_bank,
                                          branch_target);
   }
   if (mapper_is_three_family(a->mapper)) {
      uint16_t bus = (uint16_t)(address & 0x1fffu);
      if (a->mapper != MAP_3EPLUS && mapper_config == THREEF_CONFIG_UNKNOWN &&
          bus >= 0x1000u && bus < 0x1800u) {
         size_t i;
         for (i = 0; i < a->bank_count; ++i) {
            if (!threef_map_address(a, (uint16_t)i, address, &bank, &off)) continue;
            if (!push_static_branch_candidate(a, bank, off, address, (uint16_t)i,
                                              state, validate,
                                              label || bank != active_bank,
                                              branch_target))
               return 0;
         }
         return 1;
      }
      if (!threef_map_address(a, mapper_config, address, &bank, &off)) return 1;
      return push_static_branch_candidate(a, bank, off, address, mapper_config,
                                          state, validate,
                                          label || bank != active_bank,
                                          branch_target);
   }

   if (a->mapper == MAP_OMNI) {
      if (!omni_map_rom(a, address, &bank, &off)) return 1;
      return push_static_branch_candidate(a, bank, off, address, 0u,
                                          state, validate, label || bank != active_bank,
                                          branch_target);
   }
   if (active_bank >= a->bank_count ||
       !cart_target_offset(&a->banks[active_bank], address, &off))
      return 1;
   return push_static_branch_candidate(a, active_bank, off,
      (uint16_t)(a->banks[active_bank].origin + (uint16_t)off), 0u,
      state, validate, label, branch_target);
}

static int speculative_linear_jam_end(const analysis_t *a, size_t bi,
                                      size_t start, uint16_t *end_out)
{
   const bank_t *b = &a->banks[bi];
   abstract_state_t state;
   size_t off = start;
   uint16_t pc = (uint16_t)(b->origin + (uint16_t)start);
   mapper_config_t mapper_config = a->mapper == MAP_FC ? FC_CONFIG_UNKNOWN :
                            (a->mapper == MAP_E0 ? e0_seed_config(bi, pc) :
                            (a->mapper == MAP_GL ? gl_seed_config(bi, pc) :
                            (a->mapper == MAP_E7 ? e7_seed_config(bi, pc, a->bank_count) :
                            (mapper_is_three_family(a->mapper) ? three_seed_config(a, bi, pc) : 0u))));
   memset(&state, 0, sizeof(state));

   /* This walk is strictly linear and advances by at least one byte on every
    * iteration, so a separate instruction budget is unnecessary. */
   while (off < b->size) {
      uint8_t opcode;
      address_mode_t mode;
      unsigned len;
      uint16_t operand = 0;
      abstract_state_t next;
      flow_kind_t flow;

      if (rom_offset_hidden(a, off)) return 0;
      if (b->roles[off] & ROLE_CODE_START) return 0;
      opcode = a->rom[b->file_offset + off];
      if (opcode_is_cpu_halt(opcode)) {
         *end_out = (uint16_t)off;
         return 1;
      }
      mode = (address_mode_t)opcode_modes[opcode];
      len = instruction_length(mode);
      if (len == 0u || off + len > b->size) return 0;
      if (len >= 2u) operand = a->rom[b->file_offset + off + 1u];
      if (len >= 3u) operand |= (uint16_t)a->rom[b->file_offset + off + 2u] << 8;
      transfer_state(a, bi, mapper_config, &state, &next, opcode, mode, operand,
                     len >= 2u ? provenance_rom_source(a, bi, off + 1u) : PROVENANCE_NONE);
      flow = instruction_flow(opcode);

      if (flow == FLOW_NEXT) {
         if (a->mapper == MAP_FC) {
            uint16_t next_pc = (uint16_t)(pc + len);
            uint16_t next_config = mapper_config;
            int commit = 0, value_known = 0;
            size_t next_bank = bi, next_off;
            if (fc_instruction_transition(a, &state, opcode, mode, operand,
                                          mapper_config, &next_config,
                                          &commit, &value_known)) {
               (void)value_known;
            }
            if (commit) {
               if (next_config == FC_CONFIG_UNKNOWN) return 0;
               next_bank = (size_t)(next_config % a->bank_count);
            }
            if (!cart_target_offset(&a->banks[next_bank], next_pc, &next_off) ||
                next_bank != bi)
               return 0;
            state = next;
            mapper_config = next_config;
            pc = next_pc;
            off = next_off;
            continue;
         }
         else if (a->mapper == MAP_E0) {
            uint16_t next_pc = (uint16_t)(pc + len);
            uint16_t next_config = mapper_config;
            uint16_t effective;
            size_t next_bank, next_off;
            if ((opcode_memory_access(opcode) & (ACCESS_READ | ACCESS_WRITE)) &&
                resolve_effective_address(&state, mode, operand, &effective))
               (void)e0_selector_config(effective, mapper_config, &next_config);
            if (!e0_map_address(a, next_config, next_pc, &next_bank, &next_off) ||
                next_bank != bi)
               return 0;
            state = next;
            mapper_config = next_config;
            pc = next_pc;
            off = next_off;
            continue;
         }
         else if (a->mapper == MAP_GL) {
            uint16_t next_pc = (uint16_t)(pc + len);
            mapper_config_t next_config = mapper_config;
            uint16_t effective;
            size_t next_bank, next_off;
            if ((opcode_memory_access(opcode) & ACCESS_READ) &&
                resolve_effective_address(&state, mode, operand, &effective)) {
               if (!gl_selector_config(effective, mapper_config, &next_config,
                                       NULL, NULL, NULL))
                  (void)gl_control_config(effective, mapper_config, &next_config, NULL);
            }
            if (!gl_map_address(a, next_config, next_pc, &next_bank, &next_off) ||
                next_bank != bi)
               return 0;
            state = next;
            mapper_config = next_config;
            pc = next_pc;
            off = next_off;
            continue;
         }
         else if (a->mapper == MAP_E7) {
            uint16_t next_pc = (uint16_t)(pc + len);
            uint16_t next_config = mapper_config;
            uint16_t effective;
            int specific = 0;
            size_t next_bank, next_off;
            if ((opcode_memory_access(opcode) & (ACCESS_READ | ACCESS_WRITE)) &&
                resolve_effective_address(&state, mode, operand, &effective))
               (void)e7_selector_config(a, effective, mapper_config,
                                        &next_config, &specific);
            if (!e7_map_address(a, next_config, next_pc, &next_bank, &next_off) ||
                next_bank != bi)
               return 0;
            state = next;
            mapper_config = next_config;
            pc = next_pc;
            off = next_off;
            continue;
         }
         else if (mapper_is_three_family(a->mapper)) {
            uint16_t next_pc = (uint16_t)(pc + len);
            int value_known = 0, explicit_ref = 0, ram_ref = 0;
            mapper_config_t next_config = mapper_config;
            size_t next_bank, next_off;
            if (three_write_selector(a, &state, opcode, mode, operand,
                                    &value_known, &next_config, &explicit_ref, &ram_ref)) {
               (void)explicit_ref;
               if (!value_known) return 0;
            }
            if (!threef_map_address(a, next_config, next_pc, &next_bank, &next_off) ||
                next_bank != bi)
               return 0;
            state = next;
            mapper_config = next_config;
            pc = next_pc;
            off = next_off;
            continue;
         }
         else {
            size_t successor_bank = bi;
            if ((f0_instruction_transition(a, &state, opcode, mode, operand,
                                            bi, &successor_bank) ||
                 instruction_selector_bank(a, &state, opcode, mode, operand, bi,
                                           &successor_bank)) &&
                successor_bank != bi)
               return 0;
            state = next;
            off += len;
            continue;
         }
      }
      if (flow == FLOW_BRANCH) {
         int known = 0, taken = 0;
         known = speculative_branch_outcome(opcode, &next, &taken);
         /* Only a proved not-taken branch remains a straight-line decode.
          * A taken/unknown branch makes the interval between start and a later
          * JAM non-contiguous, so it cannot justify the user's "everything up
          * to the JAM is non-code" barrier span. */
         if (known && !taken) {
            state = next;
            off += 2u;
            continue;
         }
      }
      return 0;
   }
   return 0;
}

static size_t speculative_inbound_references(const analysis_t *a,
                                             size_t bi, size_t target_off)
{
   const bank_t *b = &a->banks[bi];
   uint16_t target_addr = (uint16_t)(b->origin + (uint16_t)target_off);
   size_t off, count = 0;
   for (off = 0; off < b->size; ++off) {
      uint8_t opcode = a->rom[b->file_offset + off];
      address_mode_t mode = (address_mode_t)opcode_modes[opcode];
      unsigned len = instruction_length(mode);
      flow_kind_t flow;
      uint16_t operand = 0;
      uint16_t dest;
      if (off + len > b->size) continue;
      flow = instruction_flow(opcode);
      if (flow == FLOW_BRANCH) {
         dest = (uint16_t)(b->origin + (uint16_t)off + 2u +
                          (int8_t)a->rom[b->file_offset + off + 1u]);
      }
      else if (flow == FLOW_JSR || flow == FLOW_JMP_ABSOLUTE) {
         if (len < 3u) continue;
         operand = (uint16_t)(a->rom[b->file_offset + off + 1u] |
                   ((uint16_t)a->rom[b->file_offset + off + 2u] << 8));
         dest = operand;
      }
      else continue;
      if (dest == target_addr) ++count;
   }
   return count;
}

static int speculative_candidate_credible(analysis_t *a,
                                          size_t bi, size_t off,
                                          size_t *switch_saves_out)
{
   uint8_t *counted = NULL;
   abstract_state_t initial;
   spec_context_t ctx;
   spec_result_t result;
   size_t inbound;
   int credible = 0;
   if (switch_saves_out) *switch_saves_out = 0u;

   counted = (uint8_t *)calloc(a->rom_size, 1);
   if (!counted) goto done;
   memset(&initial, 0, sizeof(initial));
   memset(&ctx, 0, sizeof(ctx));
   ctx.counted = counted;
   ctx.strict_conflicts = 1;
   result = speculative_flow(a, bi, off, &initial, &ctx);
   /* Allocation failure is deliberately inconclusive: inability to finish the
    * fixed point is neither positive nor negative evidence. */
   if (ctx.inconclusive) goto done;
   if (result != SPEC_SAFE_STRONG || ctx.instructions < 4u) goto done;
   /* For segmented E0, an unreferenced physical 1K chunk has no unique
    * runtime address/configuration.  Promote only speculative routines that
    * actually exercise an E0 selector; those are the bank-aware islands whose
    * validity can contribute mapper evidence without manufacturing dozens of
    * ordinary-code islands from an arbitrary presentation mapping. */
   if (a->mapper == MAP_E0 && ctx.mapper_switches == 0u) goto done;
   if (a->mapper == MAP_E7 && bi + 1u != a->bank_count &&
       ctx.mapper_switches == 0u) goto done;
   if (ctx.terminals == 0u && ctx.joins == 0u) goto done;
   if (ctx.unresolved_terminals != 0u &&
       ctx.terminals == ctx.unresolved_terminals && ctx.joins == 0u)
      goto done;

   /* Opcode plausibility is intentionally graded rather than binary.  Official
    * opcodes are strong evidence, stable NMOS unofficials are possible code,
    * and unstable silicon-dependent unofficials count against promotion. */
   if (ctx.plausibility_score < (int)(ctx.instructions * 2u)) goto done;
   if (ctx.unstable_unofficial_instructions > 1u &&
       ctx.unstable_unofficial_instructions * 4u > ctx.instructions) goto done;

   inbound = speculative_inbound_references(a, bi, off);
   if (inbound == 0u && ctx.control_transfers == 0u && ctx.instructions < 8u)
      goto done;
   credible = 1;
   if (switch_saves_out) *switch_saves_out = ctx.switch_avoided_halts;

done:
   a->speculative_fixed_states += ctx.fixed_states;
   a->speculative_fixed_merges += ctx.fixed_merges;
   if (ctx.inconclusive) ++a->speculative_inconclusive_walks;
   free(counted);
   return credible;
}

typedef struct {
   size_t from;
   size_t next;
} spec_reverse_edge_t;

static int spec_reverse_add_edge(size_t *heads, spec_reverse_edge_t *edges,
                                 size_t edge_cap, size_t *edge_count,
                                 size_t from, size_t to)
{
   if (*edge_count >= edge_cap) return 0;
   edges[*edge_count].from = from;
   edges[*edge_count].next = heads[to];
   heads[to] = *edge_count;
   ++*edge_count;
   return 1;
}

/* Fast structural prefilter for the expensive stateful viability walk.
 * Build a conservative speculative CFG once, reverse it, and mark starts from
 * which a definite dead instruction is structurally reachable: JAM/KIL/HLT, a
 * direct transfer into non-executable hardware space, or a directly-resolved
 * impossible TIA/RIOT bus cycle.  Branch-state analysis still gets the final
 * say, so one dead branch arm does not reject a start whose other feasible arm
 * remains viable. */
static uint8_t *speculative_dead_reachability(const analysis_t *a)
{
   size_t n = a->rom_size;
   uint8_t *may = NULL;
   size_t *heads = NULL;
   spec_reverse_edge_t *edges = NULL;
   size_t *queue = NULL;
   size_t edge_count = 0u;
   size_t qhead = 0u, qtail = 0u;
   size_t bi;

   may = (uint8_t *)calloc(n, 1);
   heads = (size_t *)malloc(n * sizeof(*heads));
   edges = (spec_reverse_edge_t *)malloc((n * 2u + 1u) * sizeof(*edges));
   queue = (size_t *)malloc(n * sizeof(*queue));
   if (!may || !heads || !edges || !queue) goto fail;
   for (bi = 0; bi < n; ++bi) heads[bi] = SIZE_MAX;

   for (bi = 0; bi < a->bank_count; ++bi) {
      const bank_t *b = &a->banks[bi];
      size_t off;
      for (off = 0; off < b->size; ++off) {
         size_t node = b->file_offset + off;
         uint8_t opcode;
         address_mode_t mode;
         unsigned len;
         flow_kind_t flow;
         uint16_t operand = 0;
         if (b->roles[off] & ROLE_CODE_START) continue;
         if (rom_offset_hidden(a, off)) continue;
         opcode = a->rom[node];
         if (opcode_is_cpu_halt(opcode)) {
            may[node] = 1u;
            queue[qtail++] = node;
            continue;
         }
         mode = (address_mode_t)opcode_modes[opcode];
         len = instruction_length(mode);
         if (len == 0u || off + len > b->size) continue;
         if (len >= 2u) operand = a->rom[node + 1u];
         if (len >= 3u) operand |= (uint16_t)a->rom[node + 2u] << 8;
         flow = instruction_flow(opcode);

         if ((flow == FLOW_JSR || flow == FLOW_JMP_ABSOLUTE) &&
             !speculative_target_can_execute(operand)) {
            if (!may[node]) {
               may[node] = 1u;
               queue[qtail++] = node;
            }
            continue;
         }
         if (flow == FLOW_NEXT &&
             (opcode_memory_access(opcode) & (ACCESS_READ | ACCESS_WRITE))) {
            abstract_state_t unknown;
            uint16_t effective;
            unsigned access = opcode_memory_access(opcode);
            memset(&unknown, 0, sizeof(unknown));
            if (resolve_effective_address(&unknown, mode, operand, &effective) &&
                !speculative_direct_mapper_hardware_access(a, opcode, mode, operand)) {
               spec_hw_class_t hc = speculative_hardware_access(effective, access);
               int read_source = !(access & ACCESS_READ) ||
                  speculative_nonmapper_read_source(a, bi, 0u, 0, effective);
               int write_sink = !(access & ACCESS_WRITE) ||
                  speculative_nonmapper_write_sink(a, bi, 0u, 0, effective);
               if (hc == SPEC_HW_INVALID || !read_source ||
                   (!write_sink && !((access & ACCESS_READ) && read_source))) {
                  if (!may[node]) {
                     may[node] = 1u;
                     queue[qtail++] = node;
                  }
                  continue;
               }
            }
         }

         if (flow == FLOW_NEXT) {
            size_t successor_bank = bi;
            size_t tooff = off + len;
            size_t to;
            /* The structural prefilter has no incoming abstract register
             * state, so only directly encoded absolute selector accesses are
             * recognized here.  Missing an indexed selector merely makes the
             * prefilter conservative; speculative_flow() does the stateful
             * final check. */
            if (mode == AM_ABSOLUTE &&
                selector_bank(a, operand, bi, &successor_bank) &&
                successor_bank >= a->bank_count)
               successor_bank = bi;
            if (tooff < a->banks[successor_bank].size &&
                !(a->banks[successor_bank].roles[tooff] & ROLE_CODE_START) &&
                !(rom_offset_hidden(a, tooff))) {
               to = a->banks[successor_bank].file_offset + tooff;
               if (!spec_reverse_add_edge(heads, edges, n * 2u + 1u,
                                          &edge_count, node, to))
                  goto fail;
            }
         }
         else if (flow == FLOW_BRANCH) {
            size_t fall = off + 2u;
            int8_t disp = (int8_t)(uint8_t)operand;
            uint16_t pc = (uint16_t)(b->origin + (uint16_t)off);
            uint16_t target = (uint16_t)(pc + 2u + disp);
            if (fall < b->size && !(b->roles[fall] & ROLE_CODE_START) &&
                !(rom_offset_hidden(a, fall))) {
               size_t to = b->file_offset + fall;
               if (!spec_reverse_add_edge(heads, edges, n * 2u + 1u,
                                          &edge_count, node, to))
                  goto fail;
            }
            if (target >= b->origin &&
                (uint32_t)target < (uint32_t)b->origin + (uint32_t)b->size) {
               size_t tooff = (size_t)(target - b->origin);
               if (!(b->roles[tooff] & ROLE_CODE_START) &&
                   !(rom_offset_hidden(a, tooff))) {
                  size_t to = b->file_offset + tooff;
                  if (!spec_reverse_add_edge(heads, edges, n * 2u + 1u,
                                             &edge_count, node, to))
                     goto fail;
               }
            }
         }
         else if (flow == FLOW_JSR) {
            size_t tooff;
            size_t cont = off + 3u;
            if (cont < b->size && !(b->roles[cont] & ROLE_CODE_START) &&
                !(rom_offset_hidden(a, cont))) {
               size_t to = b->file_offset + cont;
               if (!spec_reverse_add_edge(heads, edges, n * 2u + 1u,
                                          &edge_count, node, to))
                  goto fail;
            }
            if (cart_target_offset(b, operand, &tooff) &&
                !(b->roles[tooff] & ROLE_CODE_START) &&
                !(rom_offset_hidden(a, tooff))) {
               size_t to = b->file_offset + tooff;
               if (!spec_reverse_add_edge(heads, edges, n * 2u + 1u,
                                          &edge_count, node, to))
                  goto fail;
            }
         }
         /* JMP/RTS/RTI/BRK terminate the local speculative candidate exactly
          * as speculative_flow() does, so no reverse edge crosses them. */
      }
   }

   while (qhead < qtail) {
      size_t to = queue[qhead++];
      size_t ei;
      for (ei = heads[to]; ei != SIZE_MAX; ei = edges[ei].next) {
         size_t from = edges[ei].from;
         if (!may[from]) {
            may[from] = 1u;
            queue[qtail++] = from;
         }
      }
   }

   free(heads);
   free(edges);
   free(queue);
   return may;

fail:
   free(may);
   free(heads);
   free(edges);
   free(queue);
   return NULL;
}

static int speculative_candidate_promotable(analysis_t *a,
                                             size_t bi, size_t off,
                                             size_t *switch_saves_out)
{
   const bank_t *b = &a->banks[bi];
   flow_kind_t flow;
   uint8_t r;
   if (switch_saves_out) *switch_saves_out = 0u;
   if (off >= b->size || b->spec_rejected[off]) return 0;
   if (rom_offset_hidden(a, off)) return 0;
   r = b->roles[off];
   if (r & (ROLE_CODE_BYTE | ROLE_DATA_READ | ROLE_POSSIBLE | ROLE_VECTOR)) return 0;
   flow = instruction_flow(a->rom[b->file_offset + off]);
   /* Do not manufacture one-byte "islands" from random terminator bytes. */
   if (flow == FLOW_RTS || flow == FLOW_JMP_ABSOLUTE ||
       flow == FLOW_JMP_INDIRECT || flow == FLOW_STOP)
      return 0;
   return speculative_candidate_credible(a, bi, off, switch_saves_out);
}

static int discover_speculative_islands(analysis_t *a)
{
   size_t bi;
   uint8_t *dead_reachable = NULL;
   a->speculative_rejected_starts = 0;
   a->speculative_barriers = 0;
   a->speculative_islands = 0;
   a->speculative_fixed_states = 0;
   a->speculative_fixed_merges = 0;
   a->speculative_inconclusive_walks = 0;

   dead_reachable = speculative_dead_reachability(a);
   if (!dead_reachable) return 0;

   for (bi = 0; bi < a->bank_count; ++bi) {
      bank_t *b = &a->banks[bi];
      size_t off;
      abstract_state_t initial;

      memset(b->spec_rejected, 0, b->size);
      memset(b->spec_strong, 0, b->size);
      memset(b->spec_reject_end, 0xff, b->size * sizeof(*b->spec_reject_end));
      memset(b->spec_barrier, 0, b->size);
      memset(b->spec_barrier_end, 0xff, b->size * sizeof(*b->spec_barrier_end));
      memset(b->spec_seed, 0, b->size);
      memset(&initial, 0, sizeof(initial));

      /* Negative evidence is computed for every not-yet-established start,
       * including operand/data bytes.  It remains non-exclusive metadata and
       * never erases a definite role discovered by ordinary control flow. */
      for (off = 0; off < b->size; ++off) {
         spec_context_t ctx;
         spec_result_t r;
         /* Large linked cartridges can leave tens of thousands of erased
          * bytes between short routines and replicated tail bridges. Do not
          * rerun the detached-code fixed point from every byte of that fill.
          * RESET, explicit hints and real incoming edges were traced above
          * and are unaffected; unreferenced fill stays raw. */
         if (large_4k_index(a->mapper) < LARGE_4K_COUNT) {
            const uint8_t *bytes = a->rom + b->file_offset;
            if (b->size - off >= 32u && (bytes[off] == 0xffu || bytes[off] == 0u)) {
               size_t end = off + 1u;
               while (end < b->size && bytes[end] == bytes[off]) ++end;
               if (end - off >= 32u) {
                  off = end - 1u;
                  continue;
               }
            }
         }
         if (b->roles[off] & ROLE_CODE_START) continue;
         if (rom_offset_hidden(a, off)) continue;
         if (!dead_reachable[b->file_offset + off]) continue;
         memset(&ctx, 0, sizeof(ctx));
         r = speculative_flow(a, bi, off, &initial, &ctx);
         a->speculative_fixed_states += ctx.fixed_states;
         a->speculative_fixed_merges += ctx.fixed_merges;
         if (ctx.inconclusive) ++a->speculative_inconclusive_walks;
         if (r == SPEC_REJECT) {
            uint16_t reject_end;
            b->spec_rejected[off] = 1u;
            ++a->speculative_rejected_starts;
            if (speculative_linear_jam_end(a, bi, off, &reject_end))
               b->spec_reject_end[off] = reject_end;
         }
         else if (r == SPEC_SAFE_STRONG) {
            b->spec_strong[off] = 1u;
         }
      }

      /* Three consecutive rejected instruction starts are a sequential-flow
       * barrier because no 6502/6507 instruction is longer than three bytes.
       * This never forbids an explicit control-transfer entry on either side. */
      for (off = 0; off + 2u < b->size; ++off) {
         if (b->spec_rejected[off] && b->spec_rejected[off + 1u] &&
             b->spec_rejected[off + 2u] &&
             !(b->roles[off] & ROLE_CODE_START) &&
             !(b->roles[off + 1u] & ROLE_CODE_START) &&
             !(b->roles[off + 2u] & ROLE_CODE_START)) {
            b->spec_barrier[off] = 1u;
            ++a->speculative_barriers;
            /* The barrier itself follows solely from three impossible starts.
             * A contiguous non-code span through a particular JAM endpoint is
             * stronger evidence and is recorded only when all three rejections
             * were proved by straight-line fallthrough. */
            if (b->spec_reject_end[off] != UINT16_MAX &&
                b->spec_reject_end[off + 1u] != UINT16_MAX &&
                b->spec_reject_end[off + 2u] != UINT16_MAX) {
               uint16_t end = b->spec_reject_end[off];
               if (b->spec_reject_end[off + 1u] > end) end = b->spec_reject_end[off + 1u];
               if (b->spec_reject_end[off + 2u] > end) end = b->spec_reject_end[off + 2u];
               b->spec_barrier_end[off] = end;
            }
         }
      }

      /* Promote only the first safe, nontrivial candidate immediately after a
       * rejected-start barrier.  This is deliberately much more conservative
       * than treating every legal decode as unreachable utility code. */
      for (off = 0; off + 2u < b->size; ++off) {
         size_t candidate;
         size_t switch_saves = 0u;
         if (!b->spec_barrier[off] || b->spec_barrier_end[off] == UINT16_MAX) continue;
         candidate = (size_t)b->spec_barrier_end[off] + 1u;
         if (candidate >= b->size) continue;
         if (!speculative_candidate_promotable(a, bi, candidate,
                                               &switch_saves))
            continue;
         b->spec_seed[candidate] = 1u;
         a->speculative_switch_avoided_halts += switch_saves;
         mark_label(b, candidate);
         if (!push_work(a, bi, candidate)) {
            free(dead_reachable);
            return 0;
         }
         ++a->speculative_islands;
      }
   }
   free(dead_reachable);
   return 1;
}

#define H2_MAX_STATIC_SEEDS 64u
#define H2_MAX_ROUNDS 8u

static int h2_mapper_seedable(const analysis_t *a)
{
   if (!a->concrete_available || superchip_active(a)) return 0;
   switch (a->mapper) {
   case MAP_1K:
   case MAP_2K:
   case MAP_4K:
   case MAP_F8:
   case MAP_F6:
   case MAP_F4:
   case MAP_FC:
   case MAP_E0:
   case MAP_3F:
   case MAP_JANE:
   case MAP_0840:
   case MAP_UA:
   case MAP_UASW:
   case MAP_0FA0:
      return 1;
   default:
      /* FA/CV/WD/E7/3E have cartridge RAM whose exact contents are not yet
       * represented by abstract_state_t; FE has a transient post-$01FE data
       * latch.  Do not manufacture a concrete continuation without that state. */
      return 0;
   }
}

static int h2_state_is_exact(const abstract_state_t *state)
{
   unsigned address;
   if (!state->a_known || !state->x_known || !state->y_known || !state->sp_known ||
       !state->carry_known || !state->zero_known || !state->negative_known ||
       !state->overflow_known || !state->decimal_known)
      return 0;
   for (address = 0x80u; address <= 0xffu; ++address)
      if (!state_zp_is_known(state, (uint8_t)address)) return 0;
   return 1;
}

static uint8_t h2_status_byte(const abstract_state_t *state)
{
   uint8_t p = 0x24u; /* bit 5 is fixed high; keep IRQ-disable set as after RESET */
   if (state->carry) p |= 0x01u; else p &= (uint8_t)~0x01u;
   if (state->zero) p |= 0x02u; else p &= (uint8_t)~0x02u;
   if (state->decimal) p |= 0x08u; else p &= (uint8_t)~0x08u;
   if (state->overflow) p |= 0x40u; else p &= (uint8_t)~0x40u;
   if (state->negative) p |= 0x80u; else p &= (uint8_t)~0x80u;
   return p;
}

static int h2_seed_equal(const vcsc_concrete_seed_t *a,
                         const vcsc_concrete_seed_t *b)
{
   return a->pc == b->pc && a->mapper_config == b->mapper_config &&
          a->bank == b->bank && a->a == b->a && a->x == b->x &&
          a->y == b->y && a->sp == b->sp && a->p == b->p &&
          memcmp(a->ram, b->ram, sizeof(a->ram)) == 0;
}

static int h2_record_static_seed(analysis_t *a, const work_item_t *item,
                                 uint16_t pc, const abstract_state_t *state)
{
   vcsc_concrete_seed_t seed;
   size_t physical;
   size_t i;
   vcsc_concrete_seed_t *ns;
   if (!h2_mapper_seedable(a) || !h2_state_is_exact(state) ||
       a->h2_seed_count >= H2_MAX_STATIC_SEEDS)
      return 1;
   physical = a->banks[item->bank].file_offset + item->offset;
   if (physical >= a->rom_size || a->concrete_rom_exec[physical]) return 1;
   memset(&seed, 0, sizeof(seed));
   seed.pc = pc;
   seed.mapper_config = item->mapper_config;
   seed.bank = (uint16_t)item->bank;
   seed.a = state->a;
   seed.x = state->x;
   seed.y = state->y;
   seed.sp = state->sp;
   seed.p = h2_status_byte(state);
   for (i = 0; i < VCSC_CONCRETE_RIOT_RAM_SIZE; ++i)
      seed.ram[i] = state->zp_value[0x80u + i];
   for (i = 0; i < a->h2_seed_count; ++i)
      if (h2_seed_equal(&a->h2_seeds[i], &seed)) return 1;
   if (a->h2_seed_count == a->h2_seed_cap) {
      size_t nc = a->h2_seed_cap ? a->h2_seed_cap * 2u : 8u;
      if (nc > H2_MAX_STATIC_SEEDS) nc = H2_MAX_STATIC_SEEDS;
      ns = (vcsc_concrete_seed_t *)realloc(a->h2_seeds, nc * sizeof(*ns));
      if (!ns) return 0;
      a->h2_seeds = ns;
      a->h2_seed_cap = nc;
   }
   a->h2_seeds[a->h2_seed_count++] = seed;
   return 1;
}

static int h2_run_new_static_seeds(analysis_t *a, unsigned *new_reachability)
{
   unsigned added = 0u;
   if (!new_reachability) return 0;
   while (a->h2_seed_processed < a->h2_seed_count) {
      const vcsc_concrete_seed_t *seed = &a->h2_seeds[a->h2_seed_processed++];
      int n = vcsc_concrete_discover_seed(a->rom, a->rom_size, (int)a->mapper,
                                          a->bank_count, superchip_active(a), seed,
                                          a->concrete_rom_exec, a->concrete_rom_pc,
                                          a->concrete_rom_data_read,
                                          a->concrete_rom_branch_edges,
                                          a->concrete_rom_state,
                                          &a->concrete);
      if (n < 0) return 0;
      ++a->h2_seed_runs;
      added += (unsigned)n;
   }
   a->h2_new_reachability += added;
   *new_reachability = added;
   return 1;
}

static void abstract_state_from_concrete_start(
   abstract_state_t *state, const vcsc_concrete_rom_state_t *concrete)
{
   memset(state, 0, sizeof(*state));
   if (!concrete || !concrete->valid) return;
   state->a_known = state->x_known = state->y_known = state->sp_known = 1u;
   state->a_known_mask = state->x_known_mask = state->y_known_mask = 0xffu;
   state->a = concrete->a;
   state->x = concrete->x;
   state->y = concrete->y;
   state->sp = concrete->sp;
   state->carry_known = state->zero_known = state->decimal_known = 1u;
   state->overflow_known = state->negative_known = 1u;
   state->carry = (uint8_t)((concrete->p >> 0) & 1u);
   state->zero = (uint8_t)((concrete->p >> 1) & 1u);
   state->decimal = (uint8_t)((concrete->p >> 3) & 1u);
   state->overflow = (uint8_t)((concrete->p >> 6) & 1u);
   state->negative = (uint8_t)((concrete->p >> 7) & 1u);
}

static int seed_missing_concrete_code(analysis_t *a)
{
   size_t physical;
   int queued = 0;
   for (physical = 0; physical < a->rom_size; ++physical) {
      size_t cb;
      if (!a->concrete_rom_exec[physical]) continue;
      for (cb = 0; cb < a->bank_count; ++cb) {
         bank_t *b = &a->banks[cb];
         if (physical >= b->file_offset && physical < b->file_offset + b->size) {
            size_t off = physical - b->file_offset;
            uint16_t pc = a->concrete_rom_pc[physical];
            if (!(b->roles[off] & ROLE_CODE_START) && !rom_offset_hidden(a, off)) {
               abstract_state_t state;
               uint16_t config = 0u;
               if (a->concrete_rom_state) {
                  abstract_state_from_concrete_start(&state, &a->concrete_rom_state[physical]);
                  if (a->concrete_rom_state[physical].valid)
                     config = a->concrete_rom_state[physical].mapper_config;
               }
               else
                  memset(&state, 0, sizeof(state));
               if (!push_work_state_ctx(a, cb, off, &state, pc, config)) return -1;
               queued = 1;
            }
            break;
         }
      }
   }
   return queued;
}

/* Mark one logical cartridge address as possible ROM data under the
 * mapper/configuration active at the referencing instruction.  This is
 * intentionally conservative: ROLE_POSSIBLE means "a reachable unresolved
 * data access may read this byte", not "this byte was observed at runtime". */
static void mark_possible_rom_address(analysis_t *a, size_t current_bank,
                                      mapper_config_t mapper_config,
                                      uint16_t address)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   size_t bank, off;
   split_ram_layout_t ram;

   /* These address ranges are RAM/register overlays, not cartridge ROM. */
   if (superchip_active(a) && bus >= 0x1080u && bus <= 0x10ffu) return;
   if (dpc_register_address(a, address) || fa_ram_address(a, address) || eff_sda_address(a, address)) return;
   if (native_split_ram_layout(a, &ram) && split_ram_port_contains(&ram, address)) return;
   if (a->mapper == MAP_GL && gl_ram_port(mapper_config, address)) return;
   if (a->mapper == MAP_E7 && e7_ram_port(a, mapper_config, address)) return;
   if (mapper_has_threee_lower_ram(a->mapper) && threee_ram_port(mapper_config, address)) return;

   if (mapper_is_wd_family(a->mapper)) {
      if (wd_map_address(a, (uint8_t)mapper_config, address, &bank, &off))
         a->banks[bank].roles[off] |= ROLE_POSSIBLE;
      return;
   }
   if (a->mapper == MAP_FC) {
      if (fc_map_address(a, current_bank, address, &bank, &off))
         a->banks[bank].roles[off] |= ROLE_POSSIBLE;
      return;
   }
   if (a->mapper == MAP_E0) {
      if (e0_map_address(a, mapper_config, address, &bank, &off))
         a->banks[bank].roles[off] |= ROLE_POSSIBLE;
      return;
   }
   if (a->mapper == MAP_GL) {
      if (gl_map_address(a, mapper_config, address, &bank, &off))
         a->banks[bank].roles[off] |= ROLE_POSSIBLE;
      return;
   }
   if (a->mapper == MAP_E7) {
      if (e7_map_address(a, mapper_config, address, &bank, &off))
         a->banks[bank].roles[off] |= ROLE_POSSIBLE;
      return;
   }
   if (mapper_is_three_family(a->mapper)) {
      if (bus < 0x1000u) return;
      if (a->mapper != MAP_3EPLUS && bus < 0x1800u && mapper_config == THREEF_CONFIG_UNKNOWN) {
         size_t sel;
         /* Unknown 3F/3E ROM selection means any physical ROM bank can supply
          * the lower 2K window.  3E RAM is also possible, but RAM has no ROM
          * byte to classify. */
         for (sel = 0; sel < a->bank_count; ++sel)
            if (threef_map_address(a, (uint16_t)sel, address, &bank, &off))
               a->banks[bank].roles[off] |= ROLE_POSSIBLE;
      }
      else if (threef_map_address(a, mapper_config, address, &bank, &off))
         a->banks[bank].roles[off] |= ROLE_POSSIBLE;
      return;
   }

   current_bank = rom_read_bank(a, current_bank, address);
   if (current_bank < a->bank_count &&
       cart_target_offset(&a->banks[current_bank], address, &off))
      a->banks[current_bank].roles[off] |= ROLE_POSSIBLE;
}

static void mark_possible_rom_range(analysis_t *a, size_t current_bank,
                                    mapper_config_t mapper_config,
                                    uint16_t base, unsigned count)
{
   unsigned i;
   for (i = 0; i < count; ++i)
      mark_possible_rom_address(a, current_bank, mapper_config,
                                (uint16_t)(base + (uint16_t)i));
}

static void mark_possible_any_cart_address(analysis_t *a, size_t current_bank,
                                           mapper_config_t mapper_config)
{
   unsigned bus;
   if (a->mapper == MAP_OMNI) {
      size_t bank, off;
      for (bank = 1u; bank < a->bank_count; ++bank)
         for (off = 0u; off < a->banks[bank].size; ++off)
            a->banks[bank].roles[off] |= ROLE_POSSIBLE;
      return;
   }
   /* A completely unresolved zero-page pointer can address any 6507-visible
    * cartridge byte.  Enumerating the 4K cartridge window is cheap and avoids
    * falsely calling mapper-dependent table bytes "unreferenced". */
   for (bus = 0x1000u; bus <= 0x1fffu; ++bus)
      mark_possible_rom_address(a, current_bank, mapper_config, (uint16_t)bus);
}

static int trace_analysis_internal(analysis_t *a, const options_t *opt,
                                   int reset_only, int run_speculative)
{
   size_t bi;
   int speculative_done = 0;
   int speculative_evidence_saved = 0;
   int concrete_done = 0;
   int reset_seeded = 0;
   established_evidence_snapshot_t established_evidence = {0};
   if (a->mapper == MAP_RAW) return 1;
   a->reachable_halts = 0u;

   /* All six bytes remain vector data for exact presentation, but on a stock
    * 6507 only RESET is an initial executable root.  NMI is not bonded out and
    * IRQ/BRK is promoted only when a reachable BRK is decoded below. */
   for (bi = 0; bi < a->bank_count; ++bi) {
      bank_t *vb = &a->banks[bi];
      size_t voff;
      if (!vb->vector_tail_enabled || vb->size < 6u) continue;
      voff = vb->size - 6u;
      vb->roles[voff] |= ROLE_VECTOR;
      vb->roles[voff + 1u] |= ROLE_VECTOR;
      vb->roles[voff + 2u] |= ROLE_VECTOR;
      vb->roles[voff + 3u] |= ROLE_VECTOR;
      vb->roles[voff + 4u] |= ROLE_VECTOR;
      vb->roles[voff + 5u] |= ROLE_VECTOR;
   }

   /* VCSC's explicit mapper metadata plus its complete linker bridge shape is
    * positive structural evidence that all three generated bridge slots are
    * code, even when NMI is unbonded and no reachable BRK exercises IRQ. */
   if (a->mapper != MAP_OMNI) recognize_vcsc_vector_bridges(a);

   if (a->mapper == MAP_CM) {
      bank_t *vb = &a->banks[3];
      size_t voff = vb->size - 4u;
      uint16_t target = read_word(a->rom + vb->file_offset + voff);
      size_t tbank, toff;
      int mapped;
      int via_open_bus_brk = 0;
      mapped = cm_map_address(a, CM_RESET_CONFIG, target, &tbank, &toff);
      if (!mapped)
         via_open_bus_brk = resolve_reset_open_bus_brk(
            a, 3u, CM_RESET_CONFIG, target, &target, &tbank, &toff);
      if (mapped || via_open_bus_brk) {
         abstract_state_t state;
         mark_label(&a->banks[tbank], toff);
         memset(&state, 0, sizeof(state));
         if (!push_work_state_ctx(a, tbank, toff, &state, target,
                                  CM_RESET_CONFIG)) return 0;
         reset_seeded = 1;
         if (via_open_bus_brk) a->reset_open_bus_brk = 1;
      }
   }
   else if (a->mapper == MAP_GL) {
      /* GameLine power-on mirrors ROM bank 0 into all four 1K windows.
       * The RESET vector is therefore bank 0's final two bytes as seen at
       * $FFFC/$FFFD, and its target resolves through the all-zero selection. */
      bank_t *vb = &a->banks[0];
      size_t voff = vb->size - 4u;
      uint16_t target = read_word(a->rom + vb->file_offset + voff);
      size_t tbank, toff;
      int mapped;
      int via_open_bus_brk = 0;
      mapped = gl_map_address(a, GL_RESET_CONFIG, target, &tbank, &toff);
      if (!mapped)
         via_open_bus_brk = resolve_reset_open_bus_brk(
            a, 0u, GL_RESET_CONFIG, target, &target, &tbank, &toff);
      if (mapped || via_open_bus_brk) {
         abstract_state_t state;
         mark_label(&a->banks[tbank], toff);
         memset(&state, 0, sizeof(state));
         if (!push_work_state_ctx(a, tbank, toff, &state, target,
                                  GL_RESET_CONFIG)) return 0;
         reset_seeded = 1;
         if (via_open_bus_brk) a->reset_open_bus_brk = 1;
      }
   }
   else if (a->mapper == MAP_E0) {
      /* E0 hardware vectors are always in fixed physical 1K bank 7.
       * Power-on maps banks 4,5,6 into the lower three runtime windows. */
      bank_t *vb = &a->banks[7];
      unsigned v;
      unsigned first_v = 1u;
      unsigned last_v = 1u; /* RESET is the only hardware execution root. */
      for (v = first_v; v <= last_v; ++v) {
         size_t voff = vb->size - 6u + (size_t)v * 2u;
         uint16_t target = read_word(a->rom + vb->file_offset + voff);
         size_t tbank, toff;
         int mapped;
         int via_open_bus_brk = 0;
         mapped = e0_map_address(a, E0_RESET_CONFIG, target, &tbank, &toff);
         if (!mapped)
            via_open_bus_brk = resolve_reset_open_bus_brk(
               a, 7u, E0_RESET_CONFIG, target, &target, &tbank, &toff);
         if (mapped || via_open_bus_brk) {
            abstract_state_t state;
            mark_label(&a->banks[tbank], toff);
            memset(&state, 0, sizeof(state));
            if (!push_work_state_ctx(a, tbank, toff, &state, target,
                                     E0_RESET_CONFIG)) return 0;
            if (v == 1u) reset_seeded = 1;
            if (via_open_bus_brk && v == 1u) a->reset_open_bus_brk = 1;
         }
      }
   }
   else if (a->mapper == MAP_E7) {
      /* E7 vectors always come from the fixed final physical 2K.  Reset
       * selects lower ROM bank 0 and fixed 256-byte RAM block 0. */
      bank_t *vb = &a->banks[a->bank_count - 1u];
      unsigned v;
      unsigned first_v = 1u;
      unsigned last_v = 1u;
      uint16_t reset_config = e7_config_make(0u, 0u);
      for (v = first_v; v <= last_v; ++v) {
         size_t voff = vb->size - 6u + (size_t)v * 2u;
         uint16_t target = read_word(a->rom + vb->file_offset + voff);
         size_t tbank, toff;
         int mapped;
         int via_open_bus_brk = 0;
         mapped = e7_map_address(a, reset_config, target, &tbank, &toff);
         if (!mapped)
            via_open_bus_brk = resolve_reset_open_bus_brk(
               a, a->bank_count - 1u, reset_config, target,
               &target, &tbank, &toff);
         if (mapped || via_open_bus_brk) {
            abstract_state_t state;
            mark_label(&a->banks[tbank], toff);
            memset(&state, 0, sizeof(state));
            if (!push_work_state_ctx(a, tbank, toff, &state, target,
                                     reset_config)) return 0;
            if (v == 1u) reset_seeded = 1;
            if (via_open_bus_brk && v == 1u) a->reset_open_bus_brk = 1;
         }
      }
   }
   else if (mapper_is_three_family(a->mapper)) {
      size_t vector_bank = a->mapper == MAP_3EPLUS ? a->reset_bank : a->bank_count - 1u;
      mapper_config_t config = a->mapper == MAP_3EPLUS
         ? threeeplus_select(THREEEPLUS_RESET_CONFIG, 3u, (unsigned)vector_bank) : 0u;
      bank_t *vb = &a->banks[vector_bank];
      unsigned v;
      unsigned first_v = 1u;
      unsigned last_v = 1u;
      for (v = first_v; v <= last_v; ++v) {
         size_t voff = vb->size - 6u + (size_t)v * 2u;
         uint16_t target = read_word(a->rom + vb->file_offset + voff);
         size_t tbank, toff;
         int mapped;
         int via_open_bus_brk = 0;
         mapped = threef_map_address(a, config, target, &tbank, &toff);
         if (!mapped)
            via_open_bus_brk = resolve_reset_open_bus_brk(
               a, vector_bank, config, target, &target, &tbank, &toff);
         if (mapped || via_open_bus_brk) {
            abstract_state_t state;
            mark_label(&a->banks[tbank], toff);
            memset(&state, 0, sizeof(state));
            if (!push_work_state_ctx(a, tbank, toff, &state, target, config)) return 0;
            if (v == 1u) reset_seeded = 1;
            if (via_open_bus_brk && v == 1u) a->reset_open_bus_brk = 1;
         }
      }
   }
   else if (mapper_is_wd_family(a->mapper)) {
      /* WD powers up in arrangement 0.  Only its top 1K segment supplies the
       * hardware vectors.  Resolve the vector targets through that complete
       * four-segment arrangement rather than pretending a 1K physical bank
       * owns the entire cartridge window. */
      bank_t *vb = &a->banks[a->reset_bank];
      unsigned v;
      unsigned first_v = 1u;
      unsigned last_v = 1u;
      for (v = first_v; v <= last_v; ++v) {
         size_t voff = vb->size - 6u + (size_t)v * 2u;
         uint16_t target = read_word(a->rom + vb->file_offset + voff);
         size_t tbank, toff;
         int mapped;
         int via_open_bus_brk = 0;
         mapped = wd_map_address(a, 0u, target, &tbank, &toff);
         if (!mapped)
            via_open_bus_brk = resolve_reset_open_bus_brk(
               a, a->reset_bank, 0u, target, &target, &tbank, &toff);
         if (mapped || via_open_bus_brk) {
            mark_label(&a->banks[tbank], toff);
            {
               abstract_state_t state;
               memset(&state, 0, sizeof(state));
               if (!push_work_state_ctx(a, tbank, toff, &state, target, 0u)) return 0;
               if (v == 1u) reset_seeded = 1;
               if (via_open_bus_brk && v == 1u) a->reset_open_bus_brk = 1;
            }
         }
      }
   }
   else {
      /* RESET is the only stock-6507 hardware execution root.  NMI is not
       * bonded out, and $FFFE/$FFFF is followed only after an actually
       * reachable BRK is decoded below.  Mapper-hypothesis validation remains
       * RESET-only. */
      int single_vector_source = reset_only || a->mapper == MAP_OMNI || a->mapper == MAP_WF8;
      size_t first_bank = single_vector_source ? a->reset_bank : 0u;
      size_t last_bank = single_vector_source ? a->reset_bank : a->bank_count - 1u;
      for (bi = first_bank; bi <= last_bank; ++bi) {
         bank_t *b = &a->banks[bi];
         unsigned v;
         unsigned first_v = 1u;
         unsigned last_v = 1u;
         for (v = first_v; v <= last_v; ++v) {
            size_t voff = b->size - 6u + (size_t)v * 2u;
            uint16_t target = read_word(a->rom + b->file_offset + voff);
            size_t tbank = bi, toff;
            int mapped;
            int via_open_bus_brk = 0;
            mapped = a->mapper == MAP_OMNI ? omni_map_rom(a, target, &tbank, &toff)
                                          : cart_target_offset(b, target, &toff);
            if (!mapped)
               via_open_bus_brk = resolve_reset_open_bus_brk(
                  a, bi, 0u, target, &target, &tbank, &toff);
            if (mapped || via_open_bus_brk) {
               if (!speculative_done && v == 1u && bi == a->reset_bank && toff < 0x80u)
                  ++a->superchip_exec_conflicts;
               if (rom_offset_hidden(a, toff)) continue;
               mark_label(&a->banks[tbank], toff);
               if (!push_work(a, tbank, toff)) return 0;
               if (v == 1u && bi == a->reset_bank) reset_seeded = 1;
               if (via_open_bus_brk && v == 1u && bi == a->reset_bank)
                  a->reset_open_bus_brk = 1;
            }
         }
      }
   }

   /* A mapper hypothesis must have a cartridge-backed RESET entry.
    * Speculative islands are allowed to extend a valid RESET-reachable graph,
    * but they must never resurrect a hypothesis that cannot boot at all.
    * This also keeps arbitrary same-sized 6502 blobs from looking viable just
    * because some detached byte run happens to decode cleanly. */
   if (reset_only && !reset_seeded) return 1;

   /* Manual data roles are deliberately non-exclusive with code. */
   for (bi = 0; bi < opt->data_count; ++bi) {
      size_t bank, first, last, off;
      if (!hint_range_offsets(a, "data", opt->data_specs[bi],
                              &bank, &first, &last)) return 0;
      mark_label(&a->banks[bank], first);
      for (off = first; off <= last; ++off)
         a->banks[bank].roles[off] |= ROLE_DATA_READ;
   }

   /* Extra entry points participate in the same recursive analysis as vectors. */
   for (bi = 0; bi < opt->entry_count; ++bi) {
      size_t bank, off;
      if (!hint_address_offset(a, "entry", opt->entry_specs[bi], &bank, &off))
         return 0;
      mark_label(&a->banks[bank], off);
      if (!push_work(a, bank, off)) return 0;
   }

   /* A forced code range is a linear decode assertion.  Seed every sequential
    * instruction start so a deliberate RTS/JMP inside the range does not stop
    * the human's explicit code declaration.  Normal recursive edges are still
    * followed from each seed, and data roles may overlap this range. */
   for (bi = 0; bi < opt->code_count; ++bi) {
      size_t bank, first, last, off;
      bank_t *b;
      if (!hint_range_offsets(a, "code", opt->code_specs[bi],
                              &bank, &first, &last)) return 0;
      b = &a->banks[bank];
      mark_label(b, first);
      off = first;
      while (off <= last) {
         unsigned len = instruction_length((address_mode_t)
                           opcode_modes[a->rom[b->file_offset + off]]);
         if (len == 0u || off + len - 1u > last) {
            fprintf(stderr, "--code range '%s' ends inside an instruction at $%04X\n",
                    opt->code_specs[bi],
                    (unsigned)(b->origin + (uint16_t)off));
            return 0;
         }
         if (!push_work(a, bank, off)) return 0;
         off += len;
      }
   }

drain_work:
   while (a->work_count != 0) {
      work_item_t item = a->work[--a->work_count];
      bank_t *b = &a->banks[item.bank];
      context_state_t *context_state;
      size_t off = item.offset;
      uint8_t opcode;
      address_mode_t mode;
      unsigned len;
      flow_kind_t flow;
      uint16_t operand = 0;
      uint16_t canonical_pc;
      size_t successor_bank = item.bank;
      uint64_t selector_banks = 0u;
      int selector_no_switch = 0;
      int switched = 0;
      int wd_switched = 0;
      uint8_t wd_successor_config = (uint8_t)item.mapper_config;
      int fc_changed = 0;
      int fc_commit = 0;
      int fc_value_known = 0;
      uint16_t fc_successor_config = item.mapper_config;
      int e0_switched = 0;
      uint16_t e0_successor_config = item.mapper_config;
      int gl_switched = 0;
      mapper_config_t gl_successor_config = item.mapper_config;
      int cm_changed = 0;
      
      mapper_config_t cm_successor_config = item.mapper_config;
      int e7_switched = 0;
      int e7_specific = 0;
      uint16_t e7_successor_config = item.mapper_config;
      int threef_switched = 0;
      int threef_value_known = 0;
      int threef_explicit_ref = 0;
      int threee_ram_ref = 0;
      mapper_config_t threef_successor_config = item.mapper_config;
      abstract_state_t input_state;
      abstract_state_t output_state;

      if (item.context_state >= a->context_state_count) continue;
      context_state = &a->context_states[item.context_state];
      context_state->queued = 0u;
      if (rom_offset_hidden(a, off)) continue;
      input_state = context_state->state;
      b->visited[off] = 1;
      opcode = a->rom[b->file_offset + off];
      if (opcode_is_cpu_halt(opcode)) ++a->reachable_halts;
      mode = (address_mode_t)opcode_modes[opcode];
      len = instruction_length(mode);
      if (off + len > b->size) continue;
      mark_instruction(b, off, opcode, len);
      canonical_pc = (mapper_is_wd_family(a->mapper) || a->mapper == MAP_FC ||
                      a->mapper == MAP_E0 || a->mapper == MAP_GL || a->mapper == MAP_CM ||
                      a->mapper == MAP_E7 || mapper_is_three_family(a->mapper)) ? item.pc
                       : (uint16_t)(b->origin + (uint16_t)off);
      if (!reset_only && !speculative_done &&
          !h2_record_static_seed(a, &item, canonical_pc, &input_state))
         return 0;
      flow = instruction_flow(opcode);

      if (len >= 2u) operand = a->rom[b->file_offset + off + 1u];
      if (len >= 3u) operand |= (uint16_t)a->rom[b->file_offset + off + 2u] << 8;
      /* vcsc-as deliberately rejects JMP ($xxFF) because the NMOS CPU fetches
       * the vector high byte from $xx00.  Preserve a real cartridge using that
       * silicon behavior as raw bytes rather than emitting source the assembler
       * refuses to accept. */
      if (opcode == 0x6cu && (operand & 0x00ffu) == 0x00ffu)
         b->force_raw[off] = 1u;
      if (mode == AM_RELATIVE &&
          (threef_relative_branch_needs_raw(a, item.bank, off, item.mapper_config,
                                            canonical_pc, (int8_t)(operand & 0xffu)) ||
           gl_relative_branch_needs_raw(a, item.bank, off, item.mapper_config,
                                        canonical_pc, (int8_t)(operand & 0xffu))))
         b->force_raw[off] = 1u;
      transfer_state(a, item.bank, item.mapper_config,
                     &input_state, &output_state, opcode, mode, operand,
                     len >= 2u ? provenance_rom_source(a, item.bank, off + 1u)
                               : PROVENANCE_NONE);
      if (!a->speculative_phase)
         provenance_observe_write(a, &input_state, opcode, mode, operand);

      /* Superchip RAM aliases write $x000-$x07F and read $x080-$x0FF.
       * Plain ROM writes are legal bus activity, so a store alone is not SC
       * evidence.  Record established use of both aliases and exact offsets;
       * superchip_active() requires both aliases, while matching offsets provide
       * an additional diagnostic strength signal.  Speculative islands must not
       * decide mapper hardware.  RMW is legal on either alias but has
       * alias-dependent side effects, so it is diagnostic rather than a veto. */
      if (!speculative_done) {
         unsigned access = opcode_memory_access(opcode);
         uint16_t effective;
         if ((a->mapper == MAP_4K || a->mapper == MAP_F8 ||
              a->mapper == MAP_F6 || a->mapper == MAP_F4 ||
              (a->ignore_signature && (a->mapper == MAP_BF || a->mapper == MAP_DF ||
                                       a->mapper == MAP_EF))) &&
             resolve_effective_address(&input_state, mode, operand, &effective)) {
            uint16_t bus = (uint16_t)(effective & 0x1fffu);
            if (opcode_is_write_only(opcode) &&
                bus >= 0x1000u && bus <= 0x107fu) {
               ++a->superchip_write_refs;
               a->superchip_write_offsets[bus - 0x1000u] = 1u;
            }
            if ((access & ACCESS_READ) && !(access & ACCESS_WRITE) &&
                bus >= 0x1080u && bus <= 0x10ffu) {
               ++a->superchip_read_refs;
               a->superchip_read_offsets[bus - 0x1080u] = 1u;
            }
            if ((access & (ACCESS_READ | ACCESS_WRITE)) ==
                   (ACCESS_READ | ACCESS_WRITE) &&
                bus >= 0x1000u && bus <= 0x10ffu)
               ++a->superchip_rmw_accesses;
         }
      }

      /* FA/RAM Plus, CommaVid CV, and WD use disjoint read/write RAM aliases.
       * A 6502 RMW is legal on either alias: reading a write alias randomizes the
       * backing byte before the write phase, while writing a read alias is
       * ignored.  Count established RMW only as a diagnostic; it is not negative
       * mapper evidence. */
      {
         split_ram_layout_t ram;
         unsigned access = opcode_memory_access(opcode);
         uint16_t effective;
         if (native_split_ram_layout(a, &ram) &&
             (access & (ACCESS_READ | ACCESS_WRITE)) ==
                (ACCESS_READ | ACCESS_WRITE) &&
             resolve_effective_address(&input_state, mode, operand, &effective) &&
             split_ram_port_contains(&ram, effective))
            ++a->split_ram_rmw_accesses;
      }

      /* 3E RAM is conditional on the current lower-window selection.  While
       * a RAM bank is mapped, $F000-$F3FF is its read alias and $F400-$F7FF
       * is its write alias.  RMW on either half is legal but alias-dependent,
       * so retain it only as a diagnostic access count. */
      if (mapper_has_threee_lower_ram(a->mapper) && threee_config_is_ram(item.mapper_config)) {
         unsigned access = opcode_memory_access(opcode);
         uint16_t effective;
         if ((access & (ACCESS_READ | ACCESS_WRITE)) ==
                (ACCESS_READ | ACCESS_WRITE) &&
             resolve_effective_address(&input_state, mode, operand, &effective) &&
             threee_ram_port(item.mapper_config, effective))
            ++a->split_ram_rmw_accesses;
      }

      /* E7 has two split-RAM regions: the conditional 1K lower window and a
       * fixed 256-byte upper-window block.  RMW on either alias is legal with
       * the same read-from-write / ignored-write side effects as other split
       * RAM, so count it as diagnostic rather than contradictory evidence. */
      if (a->mapper == MAP_E7) {
         unsigned access = opcode_memory_access(opcode);
         uint16_t effective;
         if ((access & (ACCESS_READ | ACCESS_WRITE)) ==
                (ACCESS_READ | ACCESS_WRITE) &&
             resolve_effective_address(&input_state, mode, operand, &effective) &&
             e7_ram_port(a, item.mapper_config, effective))
            ++a->split_ram_rmw_accesses;
      }

      /* Definite ROM reads are independent from executable-byte roles.  Use
       * abstract register/pointer state where available; otherwise keep the
       * conservative possible-range semantics below. */
      if (flow != FLOW_JSR && flow != FLOW_JMP_ABSOLUTE &&
          flow != FLOW_JMP_INDIRECT &&
          (opcode_memory_access(opcode) & ACCESS_READ)) {
         uint16_t effective;
         int exact = resolve_effective_address(&input_state, mode, operand,
                                               &effective);
         if (mode == AM_ABSOLUTE) exact = 1, effective = operand;
         if (exact) {
            size_t doff;
            uint16_t bus = (uint16_t)(effective & 0x1fffu);
            int sc_read = superchip_active(a) &&
                          bus >= 0x1080u && bus <= 0x10ffu;
            int dpc_reg = dpc_register_address(a, effective);
            int fa_ram = fa_ram_address(a, effective);
            if (!sc_read && !dpc_reg && !fa_ram && !eff_sda_address(a, effective)) {
               if (mapper_is_wd_family(a->mapper)) {
                  size_t dbank;
                  if (wd_map_address(a, (uint8_t)item.mapper_config, effective, &dbank, &doff)) {
                     a->banks[dbank].roles[doff] |= ROLE_DATA_READ;
                     mark_label(&a->banks[dbank], doff);
                  }
               }
               else if (a->mapper == MAP_FC) {
                  uint16_t bus = (uint16_t)(effective & 0x1fffu);
                  if (bus == 0x1ffcu) {
                     /* FC commits before the ROM read at $1FFC, so the byte
                      * comes from the newly selected physical bank. */
                     if (item.mapper_config == FC_CONFIG_UNKNOWN) {
                        size_t sel;
                        for (sel = 0; sel < a->bank_count; ++sel)
                           if (cart_target_offset(&a->banks[sel], effective, &doff))
                              a->banks[sel].roles[doff] |= ROLE_POSSIBLE;
                     }
                     else {
                        size_t dbank = (size_t)(item.mapper_config % a->bank_count);
                        if (cart_target_offset(&a->banks[dbank], effective, &doff)) {
                           a->banks[dbank].roles[doff] |= ROLE_DATA_READ;
                           mark_label(&a->banks[dbank], doff);
                        }
                     }
                  }
                  else {
                     size_t dbank;
                     if (fc_map_address(a, item.bank, effective, &dbank, &doff)) {
                        a->banks[dbank].roles[doff] |= ROLE_DATA_READ;
                        mark_label(&a->banks[dbank], doff);
                     }
                  }
               }
               else if (a->mapper == MAP_E0) {
                  size_t dbank;
                  if (e0_map_address(a, item.mapper_config, effective, &dbank, &doff)) {
                     a->banks[dbank].roles[doff] |= ROLE_DATA_READ;
                     mark_label(&a->banks[dbank], doff);
                  }
               }
               else if (a->mapper == MAP_GL) {
                  size_t dbank;
                  if (gl_map_address(a, item.mapper_config, effective, &dbank, &doff)) {
                     a->banks[dbank].roles[doff] |= ROLE_DATA_READ;
                     mark_label(&a->banks[dbank], doff);
                  }
               }
               else if (a->mapper == MAP_CM) {
                  size_t dbank;
                  if (cm_map_address(a, item.mapper_config, effective, &dbank, &doff)) {
                     a->banks[dbank].roles[doff] |= ROLE_DATA_READ;
                     mark_label(&a->banks[dbank], doff);
                  }
               }
               else if (a->mapper == MAP_E7) {
                  size_t dbank;
                  if (e7_map_address(a, item.mapper_config, effective, &dbank, &doff)) {
                     a->banks[dbank].roles[doff] |= ROLE_DATA_READ;
                     mark_label(&a->banks[dbank], doff);
                  }
               }
               else if (mapper_is_three_family(a->mapper)) {
                  uint16_t bus_addr = (uint16_t)(effective & 0x1fffu);
                  if (a->mapper != MAP_3EPLUS && item.mapper_config == THREEF_CONFIG_UNKNOWN &&
                      bus_addr >= 0x1000u && bus_addr < 0x1800u) {
                     size_t sel;
                     for (sel = 0; sel < a->bank_count; ++sel) {
                        size_t dbank, xoff;
                        if (threef_map_address(a, (uint16_t)sel, effective, &dbank, &xoff))
                           a->banks[dbank].roles[xoff] |= ROLE_POSSIBLE;
                     }
                  }
                  else {
                     size_t dbank;
                     if (threef_map_address(a, item.mapper_config, effective, &dbank, &doff)) {
                        a->banks[dbank].roles[doff] |= ROLE_DATA_READ;
                        mark_label(&a->banks[dbank], doff);
                     }
                  }
               }
               else {
                  size_t dbank = rom_read_bank(a, item.bank, effective);
                  if (cart_target_offset(&a->banks[dbank], effective, &doff)) {
                     a->banks[dbank].roles[doff] |= ROLE_DATA_READ;
                     mark_label(&a->banks[dbank], doff);
                  }
               }
            }
         }
         else if (mode == AM_ABSOLUTE_X || mode == AM_ABSOLUTE_Y) {
            mark_possible_rom_range(a, item.bank, item.mapper_config,
                                    operand, 256u);
            if (!mapper_is_wd_family(a->mapper) && a->mapper != MAP_FC &&
                a->mapper != MAP_E0 && a->mapper != MAP_GL && a->mapper != MAP_E7 &&
                !mapper_is_three_family(a->mapper)) {
               size_t baseoff;
               size_t dbank = a->mapper == MAP_OMNI ? rom_read_bank(a, item.bank, operand) : item.bank;
               if (cart_target_offset(&a->banks[dbank], operand, &baseoff))
                  mark_label(&a->banks[dbank], baseoff);
            }
         }
         else if (mode == AM_INDIRECT_INDEXED) {
            uint16_t pointer;
            if (resolve_zp_word(&input_state, (uint8_t)operand, &pointer)) {
               mark_possible_rom_range(a, item.bank, item.mapper_config,
                                       pointer, 256u);
               if (!mapper_is_wd_family(a->mapper) && a->mapper != MAP_FC &&
                   a->mapper != MAP_E0 && a->mapper != MAP_E7 &&
                   !mapper_is_three_family(a->mapper)) {
                  size_t baseoff;
                  size_t dbank = a->mapper == MAP_OMNI ? rom_read_bank(a, item.bank, pointer) : item.bank;
                  if (cart_target_offset(&a->banks[dbank], pointer, &baseoff))
                     mark_label(&a->banks[dbank], baseoff);
               }
            }
            else
               mark_possible_any_cart_address(a, item.bank, item.mapper_config);
         }
         else if (mode == AM_INDEXED_INDIRECT)
            mark_possible_any_cart_address(a, item.bank, item.mapper_config);
      }

      /* Any statically resolved memory access to a mapper selector changes
       * which physical bank supplies the following opcode fetch. */
      if ((f0_instruction_transition(a, &input_state, opcode, mode, operand,
                                     item.bank, &successor_bank) ||
           instruction_selector_bank(a, &input_state, opcode, mode, operand, item.bank,
                                     &successor_bank)) &&
          successor_bank < a->bank_count) {
         switched = 1;
         ++a->hotspot_refs;
         if (successor_bank != item.bank) ++a->cross_bank_switches;
      }
      else if (large_4k_index(a->mapper) < LARGE_4K_COUNT || a->mapper == MAP_WF8) {
         (void)broad_indexed_selector_possibilities(a, &input_state, opcode,
            mode, operand, item.bank, &selector_banks, &selector_no_switch);
      }
      if (fc_instruction_transition(a, &input_state, opcode, mode, operand,
                                    item.mapper_config, &fc_successor_config,
                                    &fc_commit, &fc_value_known)) {
         fc_changed = 1;
         ++a->hotspot_refs;
      }
      if (mapper_is_wd_family(a->mapper) && flow == FLOW_NEXT &&
          (opcode_memory_access(opcode) & ACCESS_READ)) {
         uint16_t effective;
         if ((mode == AM_ZERO_PAGE || mode == AM_ABSOLUTE) &&
             resolve_effective_address(&input_state, mode, operand, &effective) &&
             wd_hotspot_config(effective, &wd_successor_config)) {
            wd_switched = 1;
            ++a->hotspot_refs;
         }
      }
      if (a->mapper == MAP_E0 && flow == FLOW_NEXT &&
          (opcode_memory_access(opcode) & (ACCESS_READ | ACCESS_WRITE))) {
         uint16_t effective;
         if (resolve_effective_address(&input_state, mode, operand, &effective) &&
             e0_selector_config(effective, item.mapper_config,
                                &e0_successor_config)) {
            e0_switched = 1;
            ++a->hotspot_refs;
         }
      }
      if (a->mapper == MAP_GL && flow == FLOW_NEXT &&
          (opcode_memory_access(opcode) & ACCESS_READ)) {
         uint16_t effective;
         if (resolve_effective_address(&input_state, mode, operand, &effective)) {
            if (gl_selector_config(effective, item.mapper_config,
                                   &gl_successor_config, NULL, NULL, NULL)) {
               gl_switched = gl_successor_config != item.mapper_config;
               ++a->hotspot_refs;
            }
            else if (gl_control_config(effective, item.mapper_config,
                                       &gl_successor_config, NULL))
               gl_switched = gl_successor_config != item.mapper_config;
         }
      }
      if (a->mapper == MAP_CM && flow == FLOW_NEXT &&
          cm_instruction_transition(a, &input_state, opcode, mode, operand,
                                    &cm_successor_config)) {
         cm_changed = 1;
         ++a->hotspot_refs;
      }
      if (a->mapper == MAP_E7 && flow == FLOW_NEXT &&
          (opcode_memory_access(opcode) & (ACCESS_READ | ACCESS_WRITE))) {
         uint16_t effective;
         if (resolve_effective_address(&input_state, mode, operand, &effective) &&
             e7_selector_config(a, effective, item.mapper_config,
                                &e7_successor_config, &e7_specific)) {
            e7_switched = 1;
            ++a->hotspot_refs;
            if (e7_specific) ++a->e7_specific_refs;
         }
      }
      if (three_write_selector(a, &input_state, opcode, mode, operand,
                               &threef_value_known, &threef_successor_config,
                               &threef_explicit_ref, &threee_ram_ref)) {
         threef_switched = 1;
         if (threef_explicit_ref) ++a->hotspot_refs;
         if (threee_ram_ref) ++a->threee_ram_select_refs;
         if (threef_explicit_ref && threef_value_known &&
             threef_successor_config != item.mapper_config)
            ++a->three_specific_switches;
      }

      switch (flow) {
      case FLOW_NEXT:
         if (a->mapper == MAP_FC) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            uint16_t next_config = fc_changed ? fc_successor_config : item.mapper_config;
            if (fc_commit) {
               if (next_config == FC_CONFIG_UNKNOWN) {
                  size_t sel;
                  /* Unknown pending selector: the commit can map any physical
                   * bank.  Preserve all continuations rather than guessing. */
                  for (sel = 0; sel < a->bank_count; ++sel) {
                     size_t noff;
                     if (cart_target_offset(&a->banks[sel], next_pc, &noff))
                        mark_label(&a->banks[sel], noff);
                     if (!push_fc_address_state(a, sel, FC_CONFIG_UNKNOWN,
                                                next_pc, &output_state))
                        return 0;
                  }
               }
               else {
                  size_t next_bank = (size_t)(next_config % a->bank_count);
                  size_t old_off, new_off;
                  if (next_bank != item.bank) {
                     ++a->cross_bank_switches;
                     if (cart_target_offset(&a->banks[item.bank], next_pc, &old_off) &&
                         cart_target_offset(&a->banks[next_bank], next_pc, &new_off)) {
                        mark_label(&a->banks[next_bank], new_off);
                        if (opcode_is_cpu_halt(a->rom[a->banks[item.bank].file_offset + old_off]) &&
                            !opcode_is_cpu_halt(a->rom[a->banks[next_bank].file_offset + new_off]))
                           ++a->flow_switch_avoided_halts;
                     }
                  }
                  if (!push_fc_address_state(a, next_bank, next_config,
                                             next_pc, &output_state))
                     return 0;
               }
            }
            else if (!push_fc_address_state(a, item.bank, next_config,
                                            next_pc, &output_state))
               return 0;
         }
         else if (a->mapper == MAP_E0) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            uint16_t next_config = e0_switched ? e0_successor_config
                                               : item.mapper_config;
            if (e0_switched) {
               size_t old_bank, old_off, next_bank, next_off;
               if (e0_map_address(a, item.mapper_config, next_pc, &old_bank, &old_off) &&
                   e0_map_address(a, next_config, next_pc, &next_bank, &next_off) &&
                   old_bank != next_bank) {
                  ++a->cross_bank_switches;
                  mark_label(&a->banks[next_bank], next_off);
                  if (opcode_is_cpu_halt(a->rom[a->banks[old_bank].file_offset + old_off]) &&
                      !opcode_is_cpu_halt(a->rom[a->banks[next_bank].file_offset + next_off]))
                     ++a->flow_switch_avoided_halts;
               }
            }
            if (!push_e0_address_state(a, next_config, next_pc, &output_state))
               return 0;
         }
         else if (a->mapper == MAP_GL) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            mapper_config_t next_config = gl_switched ? gl_successor_config
                                                      : item.mapper_config;
            if (gl_switched) {
               size_t old_bank, old_off, next_bank, next_off;
               int old_rom = gl_map_address(a, item.mapper_config, next_pc,
                                            &old_bank, &old_off);
               int new_rom = gl_map_address(a, next_config, next_pc,
                                            &next_bank, &next_off);
               if (old_rom && new_rom && old_bank != next_bank) {
                  ++a->cross_bank_switches;
                  mark_label(&a->banks[next_bank], next_off);
                  if (opcode_is_cpu_halt(a->rom[a->banks[old_bank].file_offset + old_off]) &&
                      !opcode_is_cpu_halt(a->rom[a->banks[next_bank].file_offset + next_off]))
                     ++a->flow_switch_avoided_halts;
               }
               else if (old_rom != new_rom)
                  ++a->cross_bank_switches;
            }
            if (!push_gl_address_state(a, next_config, next_pc, &output_state))
               return 0;
         }
         else if (a->mapper == MAP_CM) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            mapper_config_t next_config = cm_changed ? cm_successor_config
                                                     : item.mapper_config;
            if (cm_changed) {
               size_t old_bank, old_off, next_bank, next_off;
               int old_rom = cm_map_address(a, item.mapper_config, next_pc,
                                            &old_bank, &old_off);
               int new_rom = cm_map_address(a, next_config, next_pc,
                                            &next_bank, &next_off);
               if (old_rom && new_rom && old_bank != next_bank) {
                  ++a->cross_bank_switches;
                  mark_label(&a->banks[next_bank], next_off);
                  if (opcode_is_cpu_halt(a->rom[a->banks[old_bank].file_offset + old_off]) &&
                      !opcode_is_cpu_halt(a->rom[a->banks[next_bank].file_offset + next_off]))
                     ++a->flow_switch_avoided_halts;
               }
               else if (old_rom != new_rom)
                  ++a->cross_bank_switches;
            }
            if (!push_cm_address_state(a, next_config, next_pc, &output_state))
               return 0;
         }
         else if (a->mapper == MAP_E7) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            uint16_t next_config = e7_switched ? e7_successor_config
                                               : item.mapper_config;
            if (e7_switched) {
               size_t old_bank, old_off, next_bank, next_off;
               if (e7_map_address(a, item.mapper_config, next_pc, &old_bank, &old_off) &&
                   e7_map_address(a, next_config, next_pc, &next_bank, &next_off) &&
                   old_bank != next_bank) {
                  ++a->cross_bank_switches;
                  mark_label(&a->banks[next_bank], next_off);
                  if (opcode_is_cpu_halt(a->rom[a->banks[old_bank].file_offset + old_off]) &&
                      !opcode_is_cpu_halt(a->rom[a->banks[next_bank].file_offset + next_off]))
                     ++a->flow_switch_avoided_halts;
               }
            }
            if (!push_e7_address_state(a, next_config, next_pc, &output_state))
               return 0;
         }
         else if (mapper_is_three_family(a->mapper)) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            mapper_config_t next_config = threef_switched ? threef_successor_config
                                                          : item.mapper_config;
            if (threef_switched && threef_value_known) {
               size_t old_bank, old_off, next_bank, next_off;
               if (threef_map_address(a, item.mapper_config, next_pc, &old_bank, &old_off) &&
                   threef_map_address(a, next_config, next_pc, &next_bank, &next_off) &&
                   old_bank != next_bank) {
                  ++a->cross_bank_switches;
                  mark_label(&a->banks[next_bank], next_off);
                  if (opcode_is_cpu_halt(a->rom[a->banks[old_bank].file_offset + old_off]) &&
                      !opcode_is_cpu_halt(a->rom[a->banks[next_bank].file_offset + next_off]))
                     ++a->flow_switch_avoided_halts;
               }
            }
            if (!push_threef_address_state(a, next_config, next_pc, &output_state))
               return 0;
         }
         else if (mapper_is_wd_family(a->mapper)) {
            uint16_t next_pc = (uint16_t)(canonical_pc + len);
            if (wd_switched && wd_successor_config != item.mapper_config) {
               size_t old_bank, old_off, new_bank, new_off;
               if (wd_map_address(a, (uint8_t)item.mapper_config, next_pc, &old_bank, &old_off) &&
                   wd_map_address(a, wd_successor_config, next_pc, &new_bank, &new_off) &&
                   old_bank != new_bank)
                  ++a->cross_bank_switches;
            }
            if (!push_wd_address_state(a, item.mapper_config, next_pc, &output_state))
               return 0;
            /* WD latches a TIA $30-$3F read and applies the new arrangement
             * after a short hardware delay.  Static analysis deliberately
             * keeps both old and new arrangement successors so a routine is
             * never lost merely because instruction-level cycle placement is
             * ambiguous. */
            if (wd_switched && wd_successor_config != item.mapper_config &&
                !push_wd_address_state(a, wd_successor_config, next_pc, &output_state))
               return 0;
         }
         else if (a->mapper == MAP_OMNI) {
            if (!push_omni_address_state(a, (uint16_t)(canonical_pc + len), &output_state, 0))
               return 0;
         }
         else if (off + len < b->size) {
            if (selector_banks) {
               size_t nb;
               if (selector_no_switch) selector_banks |= UINT64_C(1) << item.bank;
               for (nb = 0; nb < a->bank_count && nb < 64u; ++nb) {
                  if (!(selector_banks & (UINT64_C(1) << nb))) continue;
                  if (nb != item.bank) mark_label(&a->banks[nb], off + len);
                  if (!push_work_state(a, nb, off + len, &output_state)) return 0;
               }
               break;
            }
            if (switched && successor_bank != item.bank) {
               if (opcode_is_cpu_halt(a->rom[b->file_offset + off + len]) &&
                   !opcode_is_cpu_halt(a->rom[a->banks[successor_bank].file_offset + off + len]))
                  ++a->flow_switch_avoided_halts;
               mark_label(&a->banks[successor_bank], off + len);
            }
            if (!push_work_state(a, switched ? successor_bank : item.bank,
                                 off + len, &output_state))
               return 0;
         }
         break;
      case FLOW_BRANCH: {
         int8_t disp = (int8_t)(uint8_t)operand;
         uint16_t target = (uint16_t)(canonical_pc + 2u + disp);
         int known = 0, taken = 0;
         int validate_fall = 0, validate_taken = 0;
         known = speculative_branch_outcome(opcode, &output_state, &taken);
         if (!known && !a->speculative_phase)
            ++a->state_space_branch_forks;
         if (!known && !speculative_done && a->concrete_available) {
            if (concrete_branch_edge_observed(a, item.bank, off, canonical_pc,
                                              item.mapper_config, 0))
               ++a->static_branch_edges_concrete;
            else
               validate_fall = 1;
            if (concrete_branch_edge_observed(a, item.bank, off, canonical_pc,
                                              item.mapper_config, 1))
               ++a->static_branch_edges_concrete;
            else
               validate_taken = 1;
         }

         if (!known || !taken) {
            abstract_state_t fall_state;
            if (state_constrain_branch_edge(opcode, &output_state, 0, &fall_state) &&
                !push_static_branch_address_state(a, item.bank, item.mapper_config,
                   (uint16_t)(canonical_pc + 2u), &fall_state,
                   validate_fall, 0, 0))
               return 0;
         }
         if (!known || taken) {
            abstract_state_t branch_state;
            if (state_constrain_branch_edge(opcode, &output_state, 1, &branch_state) &&
                !push_static_branch_address_state(a, item.bank, item.mapper_config,
                   target, &branch_state, validate_taken, 1, 1))
               return 0;
         }
         break;
      }
      case FLOW_JSR: {
         size_t toff;
         abstract_state_t after_call;
         abstract_state_t call_state;
         memset(&after_call, 0, sizeof(after_call));
         /* The long-standing optimistic continuation says only that a call may
          * return; do not assume an arbitrary callee preserved SP.  Exact SP
          * reaches the continuation through a proven RTS edge below. */
         state_jsr_enter(&output_state, canonical_pc, &call_state);
         if (a->mapper == MAP_FC) {
            uint16_t cont_pc = (uint16_t)(canonical_pc + 3u);
            size_t tbank, toff;
            if (fc_map_address(a, item.bank, operand, &tbank, &toff))
               mark_label(&a->banks[tbank], toff);
            if (!push_fc_address_state(a, item.bank, item.mapper_config,
                                       cont_pc, &after_call) ||
                !push_fc_address_state(a, item.bank, item.mapper_config,
                                       operand, &call_state))
               return 0;
         }
         else if (a->mapper == MAP_E0) {
            uint16_t cont_pc = (uint16_t)(canonical_pc + 3u);
            size_t tbank, toff, cbank, coff;
            if (e0_map_address(a, item.mapper_config, operand, &tbank, &toff))
               mark_label(&a->banks[tbank], toff);
            if (e0_map_address(a, item.mapper_config, cont_pc, &cbank, &coff) &&
                cbank != item.bank)
               mark_label(&a->banks[cbank], coff);
            if (!push_e0_address_state(a, item.mapper_config, cont_pc, &after_call) ||
                !push_e0_address_state(a, item.mapper_config, operand, &call_state))
               return 0;
         }
         else if (a->mapper == MAP_GL) {
            uint16_t cont_pc = (uint16_t)(canonical_pc + 3u);
            size_t tbank, toff, cbank, coff;
            if (gl_map_address(a, item.mapper_config, operand, &tbank, &toff))
               mark_label(&a->banks[tbank], toff);
            if (gl_map_address(a, item.mapper_config, cont_pc, &cbank, &coff) &&
                cbank != item.bank)
               mark_label(&a->banks[cbank], coff);
            if (!push_gl_address_state(a, item.mapper_config, cont_pc, &after_call) ||
                !push_gl_address_state(a, item.mapper_config, operand, &call_state))
               return 0;
         }
         else if (a->mapper == MAP_E7) {
            uint16_t cont_pc = (uint16_t)(canonical_pc + 3u);
            size_t tbank, toff, cbank, coff;
            if (e7_map_address(a, item.mapper_config, operand, &tbank, &toff))
               mark_label(&a->banks[tbank], toff);
            if (e7_map_address(a, item.mapper_config, cont_pc, &cbank, &coff) &&
                cbank != item.bank)
               mark_label(&a->banks[cbank], coff);
            if (!push_e7_address_state(a, item.mapper_config, cont_pc, &after_call) ||
                !push_e7_address_state(a, item.mapper_config, operand, &call_state))
               return 0;
         }
         else if (mapper_is_three_family(a->mapper)) {
            size_t tbank, toff;
            if (threef_map_address(a, item.mapper_config, operand, &tbank, &toff))
               mark_label(&a->banks[tbank], toff);
            if (!push_threef_address_state(a, item.mapper_config,
                                           (uint16_t)(canonical_pc + 3u), &after_call) ||
                !push_threef_address_state(a, item.mapper_config, operand, &call_state))
               return 0;
         }
         else if (mapper_is_wd_family(a->mapper)) {
            if (!push_wd_address_state(a, (uint8_t)item.mapper_config,
                                       (uint16_t)(canonical_pc + 3u), &after_call) ||
                !push_wd_address_state(a, (uint8_t)item.mapper_config, operand, &call_state))
               return 0;
         }
         else if (a->mapper == MAP_OMNI) {
            if (!push_omni_address_state(a, (uint16_t)(canonical_pc + 3u), &after_call, 0) ||
                !push_omni_address_state(a, operand, &call_state, 1))
               return 0;
         }
         else if (a->mapper == MAP_FE) {
            size_t tbank = fe_jsr_target_bank(operand);
            if (off + 3u < b->size &&
                !push_work_state(a, item.bank, off + 3u, &after_call)) return 0;
            if (tbank < a->bank_count &&
                cart_target_offset(&a->banks[tbank], operand, &toff)) {
               ++a->hotspot_refs;
               if (tbank != item.bank) {
                  ++a->cross_bank_switches;
                  if (opcode_is_cpu_halt(a->rom[b->file_offset + toff]) &&
                      !opcode_is_cpu_halt(a->rom[a->banks[tbank].file_offset + toff]))
                     ++a->flow_switch_avoided_halts;
               }
               if (!speculative_done && toff < 0x80u)
                  ++a->superchip_exec_conflicts;
               if (rom_offset_hidden(a, toff)) { ++a->dynamic_control_exits; break; }
               mark_label(&a->banks[tbank], toff);
               if (!push_work_state(a, tbank, toff, &call_state)) return 0;
            }
            else ++a->dynamic_control_exits;
         }
         else {
         if (off + 3u < b->size &&
             !push_work_state(a, item.bank, off + 3u, &after_call)) return 0;
         if (cart_target_offset(b, operand, &toff)) {
            if (!speculative_done && toff < 0x80u)
               ++a->superchip_exec_conflicts;
            if (rom_offset_hidden(a, toff)) { ++a->dynamic_control_exits; break; }
            mark_label(b, toff);
            if (!push_work_state(a, item.bank, toff, &call_state)) return 0;
         }
         else ++a->dynamic_control_exits;
         }
         break;
      }
      case FLOW_JMP_ABSOLUTE: {
         size_t toff;
         uint8_t ram_target;
         if (state_riot_ram_alias(operand, &ram_target)) {
            if (!trace_riot_ram_code(a, item.bank, item.mapper_config,
                                     operand, &output_state))
               return 0;
            break;
         }
         if (a->mapper == MAP_FC) {
            size_t tbank, toff;
            if (fc_map_address(a, item.bank, operand, &tbank, &toff))
               mark_label(&a->banks[tbank], toff);
            if (!push_fc_address_state(a, item.bank, item.mapper_config,
                                       operand, &output_state))
               return 0;
         }
         else if (a->mapper == MAP_E0) {
            size_t tbank, toff;
            if (e0_map_address(a, item.mapper_config, operand, &tbank, &toff))
               mark_label(&a->banks[tbank], toff);
            if (!push_e0_address_state(a, item.mapper_config, operand, &output_state))
               return 0;
         }
         else if (a->mapper == MAP_GL) {
            size_t tbank, toff;
            if (gl_map_address(a, item.mapper_config, operand, &tbank, &toff))
               mark_label(&a->banks[tbank], toff);
            if (!push_gl_address_state(a, item.mapper_config, operand, &output_state))
               return 0;
         }
         else if (a->mapper == MAP_E7) {
            size_t tbank, toff;
            if (e7_map_address(a, item.mapper_config, operand, &tbank, &toff))
               mark_label(&a->banks[tbank], toff);
            if (!push_e7_address_state(a, item.mapper_config, operand, &output_state))
               return 0;
         }
         else if (mapper_is_three_family(a->mapper)) {
            size_t tbank, toff;
            if (threef_map_address(a, item.mapper_config, operand, &tbank, &toff))
               mark_label(&a->banks[tbank], toff);
            if (!push_threef_address_state(a, item.mapper_config, operand, &output_state))
               return 0;
         }
         else if (mapper_is_wd_family(a->mapper)) {
            if (!push_wd_address_state(a, (uint8_t)item.mapper_config, operand, &output_state))
               return 0;
         }
         else if (a->mapper == MAP_OMNI) {
            if (!push_omni_address_state(a, operand, &output_state, 1)) return 0;
         }
         else if (cart_target_offset(b, operand, &toff)) {
            if (!speculative_done && toff < 0x80u)
               ++a->superchip_exec_conflicts;
            if (rom_offset_hidden(a, toff)) { ++a->dynamic_control_exits; break; }
            mark_label(b, toff);
            if (!push_work_state(a, item.bank, toff, &output_state)) return 0;
         }
         else ++a->dynamic_control_exits;
         break;
      }
      case FLOW_JMP_INDIRECT: {
         if (a->mapper == MAP_OMNI) {
            uint16_t hi_addr = (uint16_t)((operand & 0xff00u) | ((operand + 1u) & 0xffu));
            uint8_t lo, hi;
            size_t pb, po;
            if (omni_map_rom(a, operand, &pb, &po)) a->banks[pb].roles[po] |= ROLE_DATA_READ;
            if (omni_map_rom(a, hi_addr, &pb, &po)) a->banks[pb].roles[po] |= ROLE_DATA_READ;
            if (state_read_byte(a, item.bank, 0u, &input_state, operand, &lo) &&
                state_read_byte(a, item.bank, 0u, &input_state, hi_addr, &hi)) {
               if (!push_omni_address_state(a, (uint16_t)(lo | ((uint16_t)hi << 8)), &output_state, 1))
                  return 0;
            }
            else ++a->unresolved_indirect_jumps;
            break;
         }
         if (a->mapper == MAP_FC) {
            uint16_t ptr = operand;
            uint16_t high_addr = (uint16_t)((ptr & 0xff00u) |
                                 ((uint16_t)(ptr + 1u) & 0x00ffu));
            size_t lbank, loff, hbank, hoff;
            if (fc_map_address(a, item.bank, ptr, &lbank, &loff) &&
                fc_map_address(a, item.bank, high_addr, &hbank, &hoff)) {
               uint16_t target = (uint16_t)(a->rom[a->banks[lbank].file_offset + loff] |
                                 ((uint16_t)a->rom[a->banks[hbank].file_offset + hoff] << 8));
               size_t tbank, toff;
               a->banks[lbank].roles[loff] |= ROLE_DATA_READ;
               a->banks[hbank].roles[hoff] |= ROLE_DATA_READ;
               if (fc_map_address(a, item.bank, target, &tbank, &toff))
                  mark_label(&a->banks[tbank], toff);
               if (!push_fc_address_state(a, item.bank, item.mapper_config,
                                          target, &output_state))
                  return 0;
            }
            else ++a->unresolved_indirect_jumps;
            break;
         }
         if (a->mapper == MAP_E0) {
            uint16_t ptr = operand;
            uint16_t high_addr = (uint16_t)((ptr & 0xff00u) |
                                 ((uint16_t)(ptr + 1u) & 0x00ffu));
            size_t lbank, loff, hbank, hoff;
            if (e0_map_address(a, item.mapper_config, ptr, &lbank, &loff) &&
                e0_map_address(a, item.mapper_config, high_addr, &hbank, &hoff)) {
               uint16_t target = (uint16_t)(a->rom[a->banks[lbank].file_offset + loff] |
                                 ((uint16_t)a->rom[a->banks[hbank].file_offset + hoff] << 8));
               size_t tbank, toff;
               a->banks[lbank].roles[loff] |= ROLE_DATA_READ;
               a->banks[hbank].roles[hoff] |= ROLE_DATA_READ;
               if (e0_map_address(a, item.mapper_config, target, &tbank, &toff))
                  mark_label(&a->banks[tbank], toff);
               if (!push_e0_address_state(a, item.mapper_config, target, &output_state))
                  return 0;
            }
            else ++a->unresolved_indirect_jumps;
            break;
         }
         if (a->mapper == MAP_GL) {
            uint16_t ptr = operand;
            uint16_t high_addr = (uint16_t)((ptr & 0xff00u) |
                                 ((uint16_t)(ptr + 1u) & 0x00ffu));
            size_t lbank, loff, hbank, hoff;
            if (gl_map_address(a, item.mapper_config, ptr, &lbank, &loff) &&
                gl_map_address(a, item.mapper_config, high_addr, &hbank, &hoff)) {
               uint16_t target = (uint16_t)(a->rom[a->banks[lbank].file_offset + loff] |
                                 ((uint16_t)a->rom[a->banks[hbank].file_offset + hoff] << 8));
               size_t tbank, toff;
               a->banks[lbank].roles[loff] |= ROLE_DATA_READ;
               a->banks[hbank].roles[hoff] |= ROLE_DATA_READ;
               if (gl_map_address(a, item.mapper_config, target, &tbank, &toff))
                  mark_label(&a->banks[tbank], toff);
               if (!push_gl_address_state(a, item.mapper_config, target, &output_state))
                  return 0;
            }
            else ++a->unresolved_indirect_jumps;
            break;
         }
         if (a->mapper == MAP_E7) {
            uint16_t ptr = operand;
            uint16_t high_addr = (uint16_t)((ptr & 0xff00u) |
                                 ((uint16_t)(ptr + 1u) & 0x00ffu));
            size_t lbank, loff, hbank, hoff;
            if (e7_map_address(a, item.mapper_config, ptr, &lbank, &loff) &&
                e7_map_address(a, item.mapper_config, high_addr, &hbank, &hoff)) {
               uint16_t target = (uint16_t)(a->rom[a->banks[lbank].file_offset + loff] |
                                 ((uint16_t)a->rom[a->banks[hbank].file_offset + hoff] << 8));
               size_t tbank, toff;
               a->banks[lbank].roles[loff] |= ROLE_DATA_READ;
               a->banks[hbank].roles[hoff] |= ROLE_DATA_READ;
               if (e7_map_address(a, item.mapper_config, target, &tbank, &toff))
                  mark_label(&a->banks[tbank], toff);
               if (!push_e7_address_state(a, item.mapper_config, target, &output_state))
                  return 0;
            }
            else ++a->unresolved_indirect_jumps;
            break;
         }
         if (mapper_is_three_family(a->mapper)) {
            uint16_t ptr = operand;
            uint16_t high_addr = (uint16_t)((ptr & 0xff00u) |
                                 ((uint16_t)(ptr + 1u) & 0x00ffu));
            size_t lbank, loff, hbank, hoff;
            if (threef_map_address(a, item.mapper_config, ptr, &lbank, &loff) &&
                threef_map_address(a, item.mapper_config, high_addr, &hbank, &hoff)) {
               uint16_t target = (uint16_t)(a->rom[a->banks[lbank].file_offset + loff] |
                                 ((uint16_t)a->rom[a->banks[hbank].file_offset + hoff] << 8));
               size_t tbank, toff;
               a->banks[lbank].roles[loff] |= ROLE_DATA_READ;
               a->banks[hbank].roles[hoff] |= ROLE_DATA_READ;
               if (threef_map_address(a, item.mapper_config, target, &tbank, &toff))
                  mark_label(&a->banks[tbank], toff);
               if (!push_threef_address_state(a, item.mapper_config, target, &output_state))
                  return 0;
            }
            else ++a->unresolved_indirect_jumps;
            break;
         }
         if (mapper_is_wd_family(a->mapper)) {
            ++a->unresolved_indirect_jumps;
            break;
         }
         uint16_t ptr = operand;
         uint16_t high_addr = (uint16_t)((ptr & 0xff00u) |
                              ((uint16_t)(ptr + 1u) & 0x00ffu));
         size_t loff, hoff;
         if (cart_target_offset(b, ptr, &loff) &&
             cart_target_offset(b, high_addr, &hoff)) {
            uint16_t target = (uint16_t)(a->rom[b->file_offset + loff] |
                              ((uint16_t)a->rom[b->file_offset + hoff] << 8));
            size_t toff;
            b->roles[loff] |= ROLE_DATA_READ;
            b->roles[hoff] |= ROLE_DATA_READ;
            if (cart_target_offset(b, target, &toff)) {
               if (!speculative_done && toff < 0x80u)
                  ++a->superchip_exec_conflicts;
               if (rom_offset_hidden(a, toff)) { ++a->dynamic_control_exits; break; }
               mark_label(b, toff);
               if (!push_work_state(a, item.bank, toff, &output_state)) return 0;
            }
            else ++a->dynamic_control_exits;
         }
         else ++a->unresolved_indirect_jumps;
         break;
      }
      case FLOW_RTS: {
         uint16_t return_pc;
         abstract_state_t return_state;
         size_t return_off;
         if (state_rts_return(&output_state, &return_state, &return_pc)) {
            if (a->mapper == MAP_OMNI) {
               if (!push_omni_address_state(a, return_pc, &return_state, 1)) return 0;
            }
            else if (cart_target_offset(b, return_pc, &return_off) &&
                     !rom_offset_hidden(a, return_off)) {
               mark_label(b, return_off);
               if (!push_work_state_ctx(a, item.bank, return_off, &return_state,
                                        return_pc, item.mapper_config))
                  return 0;
            }
         }
         break;
      }
      case FLOW_STOP:
         if (opcode == 0x00u) {
            uint16_t irq_pc, return_pc;
            size_t irq_bank, irq_off;
            abstract_state_t irq_state, return_state;
            size_t return_off;

            /* BRK is the only stock-6507 path through $FFFE/$FFFF.  Promote
             * the handler exactly here, using the mapper state active at the
             * reachable BRK and the architectural stack pushes. */
            irq_state = output_state;
            if (!state_brk_enter(&output_state, canonical_pc, &irq_state)) {
               /* BRK reaches the vector even when SP is abstractly unknown.
                * Preserve A/X/Y/flags, but the three stack writes could alias
                * any RIOT-RAM bytes, so discard RAM precision. */
               irq_state = output_state;
               irq_state.sp_known = 0u;
               state_riot_ram_set_all_unknown(&irq_state);
            }
            if (resolve_brk_vector(a, item.bank, item.mapper_config, &irq_pc,
                                   &irq_bank, &irq_off)) {
               mark_label(&a->banks[irq_bank], irq_off);
               if (!push_work_state_ctx(a, irq_bank, irq_off, &irq_state, irq_pc,
                                        item.mapper_config))
                  return 0;
            }

            if (prove_brk_irq_rti_return(a, item.bank, canonical_pc,
                                         &output_state, &return_pc,
                                         &return_state) &&
                cart_target_offset(b, return_pc, &return_off) &&
                !rom_offset_hidden(a, return_off)) {
               mark_label(b, return_off);
               ++a->proven_brk_returns;
               if (!push_work_state_ctx(a, item.bank, return_off, &return_state,
                                        return_pc, item.mapper_config))
                  return 0;
            }
         }
         break;
      }
   }

   /* Concrete RESET execution supplements, rather than dilutes, the static
    * graph.  Let the ordinary vector/manual CFG reach a fixed point first,
    * preserving all abstract register facts on code it already understands.
    * Only then seed instruction starts that were observed concretely but are
    * still absent from the static graph.  This is especially important for
    * BRK/RTI and other dynamic continuations: seeding every observed address
    * up front with an unknown state would meet away useful pointer/flag facts. */
   if (!reset_only && !concrete_done && a->concrete_available) {
      int seeded;
      concrete_done = 1;
      seeded = seed_missing_concrete_code(a);
      if (seeded < 0) return 0;
      if (seeded && a->work_count != 0) goto drain_work;
   }

   /* H2: static and concrete discovery meet at a deterministic fixed point.
    * A static state may continue concretely only when every CPU register/flag
    * we model and all RIOT RAM bytes are exact.  New concrete targets are then
    * fed back to the static work list.  Newly decoded static paths can in turn
    * expose another exact seed.  Stop when no unprocessed exact seed adds new
    * reachability, or at the hard round bound. */
   if (!reset_only && !speculative_done && concrete_done && a->concrete_available &&
       a->h2_rounds < H2_MAX_ROUNDS && a->h2_seed_processed < a->h2_seed_count) {
      unsigned added = 0u;
      int seeded;
      ++a->h2_rounds;
      if (!h2_run_new_static_seeds(a, &added)) return 0;
      if (added != 0u) {
         seeded = seed_missing_concrete_code(a);
         if (seeded < 0) return 0;
         if (seeded && a->work_count != 0) goto drain_work;
      }
   }

   if (run_speculative && !speculative_done) {
      /* Snapshot the entire trusted role/evidence model before detached code
       * is allowed to execute through the static tracer.  The speculative
       * phase may improve source presentation, but must not change what we
       * believe about mapper hardware, RAM, controllers, video, or established
       * reachability. */
      detect_overlaps(a);
      freeze_established_roles(a);
      save_established_evidence(a, &established_evidence);
      speculative_evidence_saved = 1;
      speculative_done = 1;
      a->speculative_superchip_active = superchip_active(a);
      a->speculative_phase = 1;
      if (!discover_speculative_islands(a)) return 0;
      if (a->work_count != 0) goto drain_work;
   }

   if (speculative_evidence_saved) {
      restore_established_evidence(a, &established_evidence);
      a->speculative_phase = 0;
   }
   detect_overlaps(a);
   return 1;
}

/* The bounded H0/H2 runner is no longer the mapper-hypothesis engine; A3's
 * abstract fixed-point executor fills that role for every A2 candidate.  Keep
 * this older sampled helper behind a presentation-safety predicate so a weak
 * legacy size-default winner (notably an unsupported 32K cart misread as F4)
 * cannot manufacture thousands of code starts.  Crucially this predicate does
 * not inspect mapper_overridden: --mapper constrains the A3 hypothesis set but
 * does not secretly turn on a stronger helper for the same mapper/bytes. */
static int sampled_concrete_presentation_safe(const analysis_t *a)
{
   /* Once OMNI is declared, forced, or independently corroborated by RESET
    * execution, its fixed address map is known even without a signature. */
   if (a->mapper == MAP_OMNI || a->mapper == MAP_WF8 || a->mapper == MAP_E7) return 1;
   if (a->ignore_signature) return 0;
   switch (a->mapper) {
   case MAP_1K:
   case MAP_2K:
   case MAP_4K:
      return 1;
   case MAP_F8:
      return mapper_tail_signature_matches(a->rom, a->rom_size, a->mapper) ||
             has_f8_selector_signature(a->rom, a->rom_size);
   case MAP_F6:
   case MAP_F4:
   case MAP_FA:
   case MAP_FA2:
   case MAP_BF:
   case MAP_DF:
   case MAP_EF:
   case MAP_X07:
   case MAP_SB:
      return mapper_tail_signature_matches(a->rom, a->rom_size, a->mapper);
   case MAP_3EPLUS:
      return 1;
   case MAP_CV:
   case MAP_WD:
   case MAP_WDSW:
   case MAP_F0:
   case MAP_E0:
   case MAP_GL:
   case MAP_3F:
   case MAP_3E:
   case MAP_3EX:
   case MAP_JANE:
   case MAP_0840:
   case MAP_UA:
   case MAP_UASW:
   case MAP_0FA0:
   case MAP_FE:
      /* These mapper identities are not ordinary size fallbacks in the legacy
       * selector. Automatic selection already required family-specific
       * structure/bytes or control flow; a forced mapper gets the same helper
       * behavior because this decision never inspects mapper_overridden. */
      return 1;
   case MAP_CM:
      /* CompuMate's controller-port-driven bank/RAM state is modeled by the
       * abstract mapper tracer.  Keep sampled concrete presentation disabled
       * until the concrete machine carries the same SWCHA latch semantics. */
      return 0;
   case MAP_DPC:
      /* DPC's data-fetcher/register window still needs a faithful coprocessor
       * model before sampled execution is safe presentation evidence. */
      return 0;
   default:
      return 0;
   }
}

static int collect_concrete_discovery(analysis_t *a)
{
   size_t bi;
   if (a->concrete_rom_exec) return 1;
   a->concrete_rom_exec = (uint8_t *)calloc(a->rom_size, 1);
   a->concrete_rom_pc = (uint16_t *)calloc(a->rom_size, sizeof(*a->concrete_rom_pc));
   a->concrete_rom_data_read = (uint8_t *)calloc(a->rom_size, 1);
   a->concrete_rom_branch_edges = (uint8_t *)calloc(a->rom_size, 1);
   a->concrete_rom_state = (vcsc_concrete_rom_state_t *)calloc(
      a->rom_size, sizeof(*a->concrete_rom_state));
   if (!a->concrete_rom_exec || !a->concrete_rom_pc ||
       !a->concrete_rom_data_read || !a->concrete_rom_branch_edges ||
       !a->concrete_rom_state)
      return 0;
   a->concrete_available = vcsc_concrete_discover(
      a->rom, a->rom_size, (int)a->mapper, a->bank_count, a->reset_bank,
      superchip_active(a), a->concrete_rom_exec, a->concrete_rom_pc,
      a->concrete_rom_data_read, a->concrete_rom_branch_edges,
      a->concrete_rom_state,
      &a->concrete);
   if (a->concrete_available) {
      for (bi = 0; bi < a->bank_count; ++bi) {
         bank_t *b = &a->banks[bi];
         size_t off;
         for (off = 0; off < b->size; ++off) {
            size_t physical = b->file_offset + off;
            if (a->mapper == MAP_3EPLUS && b->origin_score == 0 && !b->origin_overridden &&
                a->concrete_rom_exec[physical]) {
               b->origin = origin_from_target(a->concrete_rom_pc[physical], b->size);
               b->origin_score = 100;
            }
            if (physical < a->rom_size && a->concrete_rom_data_read[physical])
               b->roles[off] |= ROLE_DATA_READ;
         }
      }
   }
   return 1;
}

static int run_concrete_discovery(analysis_t *a)
{
   return !sampled_concrete_presentation_safe(a) || collect_concrete_discovery(a);
}

static int multiple_windows(unsigned mask)
{
   return (mask & (mask - 1u)) != 0u;
}

static unsigned threeeplus_switched_fetch_windows(const analysis_t *a)
{
   unsigned windows = 0u;
   size_t i;
   if (!a->concrete_available) return 0u;
   /* Every ROM window initially holds bank 0 (or RAM). Fetches from other
    * banks prove that the executable's selector values control those slots. */
   for (i = a->bank_size; i < a->rom_size; ++i)
      if (a->concrete_rom_exec[i])
         windows |= 1u << threeeplus_slot(a->concrete_rom_pc[i]);
   return windows;
}

static int trace_analysis(analysis_t *a, const options_t *opt)
{
   if (a->mapper == MAP_AR) return 1;
   /* Detached F4 fallback trailers in an OMNI image are not OMNI startup
    * code. Require mapped reachability or an explicit entry/code hint. */
   return trace_analysis_internal(a, opt, 0, a->mapper != MAP_OMNI);
}

static size_t mapper_candidates_for_size(size_t size, mapper_t *out,
                                         size_t capacity)
{
   size_t n = 0u;
#define ADD_MAPPER(m) do { if (n < capacity) out[n] = (m); ++n; } while (0)
   switch (size) {
   case 1024u:
      ADD_MAPPER(MAP_1K);
      break;
   case 2048u:
      ADD_MAPPER(MAP_2K); ADD_MAPPER(MAP_CV);
      break;
   case 4096u:
      ADD_MAPPER(MAP_4K); ADD_MAPPER(MAP_CV); ADD_MAPPER(MAP_FC); ADD_MAPPER(MAP_GL);
      break;
   case 6144u:
      ADD_MAPPER(MAP_GL);
      break;
   case 8192u:
      ADD_MAPPER(MAP_F8); ADD_MAPPER(MAP_E0); ADD_MAPPER(MAP_E7); ADD_MAPPER(MAP_3E); ADD_MAPPER(MAP_3F); ADD_MAPPER(MAP_FE); ADD_MAPPER(MAP_0840);
      ADD_MAPPER(MAP_UA); ADD_MAPPER(MAP_UASW); ADD_MAPPER(MAP_0FA0);
      ADD_MAPPER(MAP_WD); ADD_MAPPER(MAP_FC);
      break;
   case 12288u:
      ADD_MAPPER(MAP_FA); ADD_MAPPER(MAP_E7);
      break;
   case 16384u:
      ADD_MAPPER(MAP_F6); ADD_MAPPER(MAP_CM); ADD_MAPPER(MAP_JANE); ADD_MAPPER(MAP_E7); ADD_MAPPER(MAP_3E); ADD_MAPPER(MAP_3F); ADD_MAPPER(MAP_FC);
      break;
   case 24576u: case 28672u:
      ADD_MAPPER(MAP_FA2);
      break;
   case 32768u:
      ADD_MAPPER(MAP_F4); ADD_MAPPER(MAP_3E); ADD_MAPPER(MAP_3F); ADD_MAPPER(MAP_FC);
      break;
   case 65536u:
      ADD_MAPPER(MAP_F0); ADD_MAPPER(MAP_3E); ADD_MAPPER(MAP_3F); ADD_MAPPER(MAP_FC);
      break;
   case 10240u: case 10495u:
      ADD_MAPPER(MAP_DPC);
      break;
   case 8195u:
      ADD_MAPPER(MAP_WDSW);
      break;
   default:
      if (size >= 8192u && size <= 524288u && (size % 2048u) == 0u) {
         ADD_MAPPER(MAP_3E); ADD_MAPPER(MAP_3F);
      }
      break;
   }
#undef ADD_MAPPER
   return n;
}

static int mapper_tail_signature_matches(const uint8_t *rom, size_t size,
                                         mapper_t mapper)
{
   const uint8_t *p;
   if (large_4k_index(mapper) < LARGE_4K_COUNT)
      return signed_large_4k_mapper(rom, size) == mapper;
   if (size < 8u) return 0;
   p = rom + size - 8u;
   switch (mapper) {
   case MAP_2K: return size == 2048u && memcmp(p, "2K\0\0", 4u) == 0;
   case MAP_4K: return size == 4096u && memcmp(p, "4K\0\0", 4u) == 0;
   case MAP_CV: return memcmp(p, "CV\0\0", 4u) == 0;
   case MAP_F8: return memcmp(p, "F8\0\0", 4u) == 0 ||
                       memcmp(p, "F8SC", 4u) == 0;
   case MAP_F6: return memcmp(p, "F6\0\0", 4u) == 0 ||
                       memcmp(p, "F6SC", 4u) == 0;
   case MAP_F4: return memcmp(p, "F4\0\0", 4u) == 0 ||
                       memcmp(p, "F4SC", 4u) == 0;
   case MAP_FA: return memcmp(p, "FA\0\0", 4u) == 0;
   case MAP_FA2: return memcmp(p, "FA2\0", 4u) == 0;
   case MAP_WD: return memcmp(p, "WD\0\0", 4u) == 0;
   case MAP_JANE: return memcmp(p, "JANE", 4u) == 0;
   case MAP_E0: return memcmp(p, "E0\0\0", 4u) == 0;
   case MAP_E7: return memcmp(p, "E7\0\0", 4u) == 0;
   case MAP_FE: return memcmp(p, "FE\0\0", 4u) == 0;
   case MAP_OMNI: return declared_mapper(rom, size) == MAP_OMNI;
   case MAP_3E: return memcmp(p, "3E\0\0", 4u) == 0;
   case MAP_3EX: return is_probably_3ex(rom, size);
   case MAP_3EPLUS: return declared_mapper(rom, size) == MAP_3EPLUS;
   case MAP_3F: return memcmp(p, "3F\0\0", 4u) == 0;
   case MAP_0840: return memcmp(p, "0840", 4u) == 0;
   case MAP_UA: return memcmp(p, "UA\0\0", 4u) == 0;
   case MAP_UASW: return memcmp(p, "UASW", 4u) == 0;
   case MAP_0FA0: return memcmp(p, "0FA0", 4u) == 0;
   case MAP_FC: return memcmp(p, "FC\0\0", 4u) == 0;
   case MAP_F0: return memcmp(p, "F0\0\0", 4u) == 0;
   case MAP_WF8: return declared_mapper(rom, size) == MAP_WF8;
   default: return 0;
   }
}

static int mapper_detector_signature(const uint8_t *rom, size_t size,
                                     mapper_t mapper)
{
   switch (mapper) {
   case MAP_CV: return is_probably_cv(rom, size);
   case MAP_E0: return is_probably_e0(rom, size);
   case MAP_E7: return is_probably_e7(rom, size);
   case MAP_3E: return is_probably_3e(rom, size);
   case MAP_3F: return is_probably_3f(rom, size);
   case MAP_FE: return is_probably_fe(rom, size);
   case MAP_JANE: return is_probably_jane(rom, size);
   case MAP_0840: return is_probably_0840(rom, size);
   case MAP_UA:
   case MAP_UASW: return infer_ua_variant(rom, size) != MAP_RAW;
   case MAP_0FA0: return is_probably_0fa0(rom, size);
   case MAP_WD: return is_probably_wd(rom, size);
   case MAP_FC: return is_probably_fc(rom, size);
   case MAP_F0: return is_probably_f0(rom, size);
   case MAP_GL: return is_probably_gl(rom, size);
   case MAP_CM: return is_probably_cm(rom, size);
   default: return 0;
   }
}

static int nin1_slice_dimensions(size_t size, unsigned games, size_t *slice_size)
{
   size_t slice;
   if (games == 0u || (size % games) != 0u) return 0;
   slice = size / games;
   if (slice != 2048u && slice != 4096u &&
       slice != 8192u && slice != 16384u) return 0;
   if (slice_size) *slice_size = slice;
   return 1;
}

static int nin1_slice_reset_vector(const uint8_t *rom, size_t size, int *blank)
{
   uint16_t reset;
   if (size < 6u) return 0;
   reset = (uint16_t)rom[size - 4u] | ((uint16_t)rom[size - 3u] << 8);
   *blank = reset == 0xffffu;
   return reset >= 0xf000u;
}

/* A2 structural N-in-1 enumeration deliberately does no component execution.
 * It answers only whether this physical topology is worth carrying as an
 * isolated mapper hypothesis into A3.  A3 executes every constituent state;
 * this helper remains structure-only. */
static int nin1_structurally_possible(const uint8_t *rom, size_t size,
                                      unsigned games, int forced,
                                      size_t *slice_size_out,
                                      unsigned *real_vectors_out,
                                      unsigned *blank_vectors_out,
                                      unsigned *required_viable_out)
{
   size_t slice_size;
   unsigned i, real_vectors = 0u, blank_vectors = 0u, required_viable = 0u;
   if (!nin1_slice_dimensions(size, games, &slice_size)) return 0;
   if (forced) {
      if (slice_size_out) *slice_size_out = slice_size;
      if (real_vectors_out) *real_vectors_out = 0u;
      if (blank_vectors_out) *blank_vectors_out = 0u;
      if (required_viable_out) *required_viable_out = 0u;
      return 1;
   }

   for (i = 0u; i < games; ++i) {
      int blank = 0;
      const uint8_t *slice = rom + (size_t)i * slice_size;
      if (nin1_slice_reset_vector(slice, slice_size, &blank)) {
         if (blank) ++blank_vectors;
         else ++real_vectors;
      }
   }

   if (games == 32u) {
      if (real_vectors != 32u) return 0;
      required_viable = 32u;
   }
   else if (games == 8u) {
      if (real_vectors < 6u || real_vectors + blank_vectors != 8u) return 0;
      required_viable = 7u;
   }
   else if (games == 4u) {
      if (real_vectors != 4u) return 0;
      required_viable = 4u;
   }
   else if (games == 2u) {
      if (slice_size != 4096u || real_vectors != 2u) return 0;
      required_viable = 2u;
   }
   else return 0;

   /* Exact duplicate constituents are preservation/mirroring evidence, not
    * automatic multi-game evidence.  An explicit override may still request
    * such a topology. */
   for (i = 0u; i < games; ++i) {
      unsigned j;
      for (j = i + 1u; j < games; ++j)
         if (memcmp(rom + (size_t)i * slice_size,
                    rom + (size_t)j * slice_size, slice_size) == 0)
            return 0;
   }

   if (slice_size_out) *slice_size_out = slice_size;
   if (real_vectors_out) *real_vectors_out = real_vectors;
   if (blank_vectors_out) *blank_vectors_out = blank_vectors;
   if (required_viable_out) *required_viable_out = required_viable;
   return 1;
}

static int mapper_hypothesis_add_cart(mapper_refinement_t *detail,
                                      mapper_t mapper,
                                      const uint8_t *analysis_rom,
                                      size_t analysis_size, int forced)
{
   mapper_hypothesis_t *h;
   size_t bank_size = 0u, bank_count = 0u;
   if (!mapper_dimensions(mapper, analysis_size, &bank_size, &bank_count)) return 1;
   if (detail->hypothesis_count >= MAPPER_HYPOTHESIS_MAX) return 0;
   h = &detail->hypotheses[detail->hypothesis_count++];
   memset(h, 0, sizeof(*h));
   h->kind = MAPPER_HYPOTHESIS_CART;
   h->mapper = mapper;
   h->bank_size = bank_size;
   h->bank_count = bank_count;
   h->forced = forced;
   if (!detail->ignore_signature) {
      h->detector_signature = mapper_detector_signature(analysis_rom, analysis_size,
                                                        mapper);
      h->explicit_signature =
         mapper_tail_signature_matches(analysis_rom, analysis_size, mapper);
   }
   ++detail->cart_hypothesis_count;
   return 1;
}

static int mapper_hypothesis_add_nin1(mapper_refinement_t *detail,
                                      const uint8_t *physical_rom,
                                      size_t physical_size,
                                      unsigned games, int forced)
{
   mapper_hypothesis_t *h;
   size_t slice_size = 0u;
   if (!nin1_structurally_possible(physical_rom, physical_size, games, forced,
                                   &slice_size, NULL, NULL, NULL)) return 1;
   if (detail->hypothesis_count >= MAPPER_HYPOTHESIS_MAX) return 0;
   h = &detail->hypotheses[detail->hypothesis_count++];
   memset(h, 0, sizeof(*h));
   h->kind = MAPPER_HYPOTHESIS_NIN1;
   h->mapper = MAP_RAW; /* N-in-1 has its own parameterized topology kind. */
   h->games = games;
   h->slice_size = slice_size;
   h->forced = forced;
   ++detail->nin1_hypothesis_count;
   return 1;
}

static int mapper_hypothesis_has_cart(const mapper_refinement_t *detail,
                                      mapper_t mapper)
{
   size_t i;
   for (i = 0u; i < detail->cart_hypothesis_count; ++i)
      if (detail->hypotheses[i].kind == MAPPER_HYPOTHESIS_CART &&
          detail->hypotheses[i].mapper == mapper)
         return 1;
   return 0;
}

/* A2: build the complete structural hypothesis set before any legacy/default
 * mapper is chosen.  This is intentionally selection-free.  A3 will execute
 * every entry; until then the existing flow evaluator consumes the cart subset
 * and the existing independent-slice evaluator consumes the N-in-1 subset. */
static int threeex_has_ram_selector_candidate(const uint8_t *rom, size_t size)
{
   size_t i;
   for (i = 0u; i + 1u < size; ++i) {
      uint8_t opcode = rom[i];
      if (rom[i + 1u] != 0x3eu || !(opcode_memory_access(opcode) & ACCESS_WRITE)) continue;
      if (opcode_modes[opcode] == AM_ZERO_PAGE) return 1;
      if (opcode_modes[opcode] == AM_ABSOLUTE && i + 2u < size &&
          (rom[i + 2u] & 0x1fu) == 0u) return 1;
   }
   return 0;
}

static int enumerate_mapper_hypotheses(const uint8_t *physical_rom,
                                       size_t physical_size,
                                       const uint8_t *analysis_rom,
                                       size_t analysis_size,
                                       const options_t *opt,
                                       int include_nin1,
                                       mapper_refinement_t *detail)
{
   static const mapper_t cart_models[] = {
      MAP_1K, MAP_2K, MAP_4K, MAP_F8, MAP_F6, MAP_F4, MAP_FA, MAP_FA2,
      MAP_DPC, MAP_WD, MAP_WDSW, MAP_FC, MAP_F0, MAP_WF8, MAP_GL, MAP_CM, MAP_E0, MAP_E7,
      MAP_3F, MAP_3E, MAP_CV, MAP_JANE, MAP_0840, MAP_UA, MAP_UASW,
      MAP_0FA0, MAP_FE, MAP_AR, MAP_3EPLUS, MAP_3EX, MAP_OMNI
   };
   static const unsigned nin1_games[] = { 32u, 8u, 4u, 2u };
   size_t i;

   memset(detail, 0, sizeof(*detail));
   detail->physical_size = physical_size;
   detail->analysis_size = analysis_size;
   detail->enumerated_before_selection = 1;
   detail->ignore_signature = opt->ignore_signature;
   detail->winner_kind = MAPPER_HYPOTHESIS_CART;

   if (opt->container_override_games != 0u) {
      if (!include_nin1 ||
          !mapper_hypothesis_add_nin1(detail, physical_rom, physical_size,
                                      opt->container_override_games, 1))
         return 0;
      detail->winner_kind = MAPPER_HYPOTHESIS_NIN1;
      detail->winner_games = opt->container_override_games;
      return detail->hypothesis_count != 0u;
   }

   if (opt->mapper_override_set) {
      if (!mapper_hypothesis_add_cart(detail, opt->mapper_override,
                                      analysis_rom, analysis_size, 1) ||
          detail->hypothesis_count == 0u)
         return 0;
      detail->legacy = opt->mapper_override;
      detail->winner = opt->mapper_override;
      return 1;
   }

   /* A size-matched cartridge declaration supplies the layout, not a guess
    * at a collection of independently selectable games. Still execute the
    * hypothesis to validate RESET and control flow. */
   if (!opt->ignore_signature) {
      mapper_t declared = declared_mapper(analysis_rom, analysis_size);
      if (declared != MAP_RAW)
         return mapper_hypothesis_add_cart(detail, declared, analysis_rom,
                                          analysis_size, 0);
   }

   /* Keep the legacy evaluator's historical order at the front so A2 is an
    * architectural migration, not an accidental tie-break rewrite.  Then add
    * every other structurally compatible mapper that the old size table never
    * admitted; A3 will execute those extra hypotheses too. */
   {
      mapper_t legacy_flow[16];
      size_t legacy_count = mapper_candidates_for_size(analysis_size, legacy_flow,
         sizeof(legacy_flow) / sizeof(legacy_flow[0]));
      for (i = 0u; i < legacy_count; ++i)
         if (!mapper_hypothesis_add_cart(detail, legacy_flow[i], analysis_rom,
                                         analysis_size, 0))
            return 0;
   }
   for (i = 0u; i < sizeof(cart_models) / sizeof(cart_models[0]); ++i) {
      size_t bs = 0u, bc = 0u;
      if (mapper_hypothesis_has_cart(detail, cart_models[i])) continue;
      if (!mapper_dimensions(cart_models[i], analysis_size, &bs, &bc)) continue;
      if (cart_models[i] == MAP_OMNI && physical_size != 32768u) continue;
      /* 3E+ starts in physical bank 0 in the top 1K window. Inference
       * without a declaration needs a RESET entry in that window. */
      if (cart_models[i] == MAP_3EPLUS) {
         uint16_t reset = (uint16_t)(read_word(analysis_rom + 0x03fcu) & 0x1fffu);
         if (reset < 0x1c00u || reset >= 0x1ffau) continue;
      }
      if (cart_models[i] == MAP_3EX) {
         /* Nomination only: a declared extended RAM count and a possible
          * direct selector store are cheap to check before exploring another
          * full 3E-family model. Neither identifies a cart on its own. */
         if (analysis_rom[analysis_size - 6u] < THREEE_RAM_BANK_COUNT ||
             !threeex_has_ram_selector_candidate(analysis_rom, analysis_size))
            continue;
      }
      if (!mapper_hypothesis_add_cart(detail, cart_models[i], analysis_rom,
                                      analysis_size, 0))
         return 0;
   }
   for (i = 0u; i < LARGE_4K_COUNT; ++i)
      if (opt->ignore_signature || large_4k_mappers[i].mapper == MAP_SB)
         if (!mapper_hypothesis_add_cart(detail, large_4k_mappers[i].mapper,
                                         analysis_rom, analysis_size, 0))
            return 0;
   /* RAW is the conservative structural fallback for unsupported/degenerate
    * unique views.  It is not a positive mapper claim; it keeps the exact-byte
    * failure path alive so zero-code inputs still fail for the right reason. */
   if (detail->cart_hypothesis_count == 0u &&
       !mapper_hypothesis_add_cart(detail, MAP_RAW, analysis_rom,
                                   analysis_size, 0))
      return 0;

   if (include_nin1 && !multicart_user_layout_override(opt))
      for (i = 0u; i < sizeof(nin1_games) / sizeof(nin1_games[0]); ++i)
         if (!mapper_hypothesis_add_nin1(detail, physical_rom, physical_size,
                                         nin1_games[i], 0))
            return 0;

   return detail->hypothesis_count != 0u;
}

/* A3 mapper execution is an abstract state-space walk, not a sampled input
 * run.  The established static tracer already has the essential fixed-point
 * machinery we need: mapper-qualified execution contexts, monotone state
 * merging, exact branch pruning when flags are known, and both-edge forking
 * when they are not.  Run that engine independently for every A2 hypothesis
 * before legacy/default selection gets a vote.  These results are deliberately
 * diagnostic/execution facts only until A7 replace the old rejection and
 * ranking heuristics. */
static size_t mapper_state_space_startup_banks(const analysis_t *probe,
                                               const options_t *opt,
                                               size_t *banks,
                                               size_t capacity)
{
   size_t n = 0u, i;
   if (capacity == 0u) return 0u;
   if (opt && opt->reset_bank_override >= 0) {
      size_t bank = (size_t)opt->reset_bank_override;
      if (bank < probe->bank_count) banks[n++] = bank;
      return n;
   }

   /* The ordinary F8/F6/F4 latch has no reset input in the mapper model.  Do
    * not let the presentation-oriented "best RESET vector" choice silently
    * become an execution assumption: every physical bank is a legal startup
    * latch state.  Mappers with specified reset/power-on arrangements retain
    * the single state established by init_analysis(). */
   if (probe->mapper == MAP_F8 || probe->mapper == MAP_F6 ||
       probe->mapper == MAP_F4) {
      for (i = 0u; i < probe->bank_count && n < capacity; ++i)
         banks[n++] = i;
      return n;
   }
   banks[n++] = probe->reset_bank;
   return n;
}

/* Resolve the single architectural RESET root for one already-initialized
 * mapper hypothesis/startup mapping.  A3 may enumerate several legal power-on
 * latch banks by rebuilding the analysis with a different reset_bank; this
 * helper resolves the corresponding runtime PC/config without adding any new
 * mapper heuristics. */
static int hypothesis_reset_entry(const analysis_t *a, size_t *bank_out,
                                  size_t *off_out, uint16_t *pc_out,
                                  mapper_config_t *config_out)
{
   const bank_t *vb;
   uint16_t target;
   size_t bank = 0u, off = 0u;
   mapper_config_t config = 0u;

   if (a->bank_count == 0u || a->mapper == MAP_RAW || a->mapper == MAP_AR)
      return 0;

   if (a->mapper == MAP_CM) {
      vb = &a->banks[3];
      config = CM_RESET_CONFIG;
      if (vb->size < 4u) return 0;
      target = read_word(a->rom + vb->file_offset + vb->size - 4u);
      if (!cm_map_address(a, config, target, &bank, &off) &&
          !resolve_reset_open_bus_brk(a, 3u, config, target,
                                      &target, &bank, &off)) return 0;
   }
   else if (a->mapper == MAP_GL) {
      vb = &a->banks[0];
      config = GL_RESET_CONFIG;
      if (vb->size < 4u) return 0;
      target = read_word(a->rom + vb->file_offset + vb->size - 4u);
      if (!gl_map_address(a, config, target, &bank, &off) &&
          !resolve_reset_open_bus_brk(a, 0u, config, target,
                                      &target, &bank, &off)) return 0;
   }
   else if (a->mapper == MAP_E0) {
      if (a->bank_count <= 7u) return 0;
      vb = &a->banks[7];
      config = E0_RESET_CONFIG;
      if (vb->size < 4u) return 0;
      target = read_word(a->rom + vb->file_offset + vb->size - 4u);
      if (!e0_map_address(a, config, target, &bank, &off) &&
          !resolve_reset_open_bus_brk(a, 7u, config, target,
                                      &target, &bank, &off)) return 0;
   }
   else if (a->mapper == MAP_E7) {
      vb = &a->banks[a->bank_count - 1u];
      config = e7_config_make(0u, 0u);
      if (vb->size < 4u) return 0;
      target = read_word(a->rom + vb->file_offset + vb->size - 4u);
      if (!e7_map_address(a, config, target, &bank, &off) &&
          !resolve_reset_open_bus_brk(a, a->bank_count - 1u, config, target,
                                      &target, &bank, &off)) return 0;
   }
   else if (mapper_is_three_family(a->mapper)) {
      size_t vector_bank = a->mapper == MAP_3EPLUS ? a->reset_bank : a->bank_count - 1u;
      vb = &a->banks[vector_bank];
      config = a->mapper == MAP_3EPLUS
         ? threeeplus_select(THREEEPLUS_RESET_CONFIG, 3u, (unsigned)vector_bank) : 0u;
      if (vb->size < 4u) return 0;
      target = read_word(a->rom + vb->file_offset + vb->size - 4u);
      if (!threef_map_address(a, config, target, &bank, &off) &&
          !resolve_reset_open_bus_brk(a, vector_bank, config, target,
                                      &target, &bank, &off)) return 0;
   }
   else if (mapper_is_wd_family(a->mapper)) {
      if (a->reset_bank >= a->bank_count) return 0;
      vb = &a->banks[a->reset_bank];
      config = 0u;
      if (vb->size < 4u) return 0;
      target = read_word(a->rom + vb->file_offset + vb->size - 4u);
      if (!wd_map_address(a, 0u, target, &bank, &off) &&
          !resolve_reset_open_bus_brk(a, a->reset_bank, config, target,
                                      &target, &bank, &off)) return 0;
   }
   else {
      if (a->reset_bank >= a->bank_count) return 0;
      vb = &a->banks[a->reset_bank];
      if (vb->size < 4u) return 0;
      target = read_word(a->rom + vb->file_offset + vb->size - 4u);
      if (a->mapper == MAP_FC) {
         if (!fc_map_address(a, a->reset_bank, target, &bank, &off) &&
             !resolve_reset_open_bus_brk(a, a->reset_bank, config, target,
                                         &target, &bank, &off)) return 0;
      }
      else {
         int mapped;
         bank = a->reset_bank;
         mapped = a->mapper == MAP_OMNI ? omni_map_rom(a, target, &bank, &off)
                                        : cart_target_offset(vb, target, &off);
         if (!mapped &&
             !resolve_reset_open_bus_brk(a, a->reset_bank, config, target,
                                         &target, &bank, &off)) return 0;
      }
   }

   if (bank >= a->bank_count || off >= a->banks[bank].size ||
       rom_offset_hidden(a, off)) return 0;
   *bank_out = bank;
   *off_out = off;
   *pc_out = target;
   *config_out = config;
   return 1;
}

/* A mirrored RESET stub that strobes a canonical port, then jumps to the
 * real startup code, sets a known home bank. Do not interpret this particular
 * self-select as evidence for the opposite polarity. */
static int ua_reset_selects_home(const analysis_t *a, size_t root_off, uint16_t root_pc)
{
   const bank_t *home = &a->banks[0], *other = &a->banks[1];
   const uint8_t *stub = a->rom + home->file_offset + root_off;
   const uint8_t *mirror = a->rom + other->file_offset;
   uint16_t port;
   size_t dest, target;
   if (root_off + 6u > home->size || root_off + 6u > other->size ||
       read_word(a->rom + home->file_offset + home->size - 4u) != root_pc ||
       read_word(mirror + other->size - 4u) != root_pc ||
       memcmp(stub, mirror + root_off, 6u) != 0 || stub[0] != 0x0cu || stub[3] != 0x4cu)
      return 0;
   port = (uint16_t)(read_word(stub + 1u) & 0x1fffu);
   return (port == 0x0220u || port == 0x0240u) &&
          selector_bank(a, port, 0u, &dest) && dest == 0u &&
          cart_target_offset(home, read_word(stub + 4u), &target) && target != root_off;
}

enum { UA_NO_EVIDENCE, UA_CANONICAL_SWITCH, UA_RESET_HOME };

static void bank_account_seed_content(const analysis_t *a,
                                      uint8_t evidence[BANK_EVIDENCE_MAX_BANKS])
{
   size_t i, j;
   for (i = 0u; i < a->bank_count && i < BANK_EVIDENCE_MAX_BANKS; ++i) {
      const bank_t *b = &a->banks[i];
      uint8_t fill = 0u;
      if (bank_is_erased_fill(a->rom + b->file_offset, b->size, &fill))
         evidence[i] |= BANK_EVIDENCE_FILL;
      for (j = 0u; j < i; ++j) {
         const bank_t *p = &a->banks[j];
         if (p->size == b->size &&
             memcmp(a->rom + p->file_offset, a->rom + b->file_offset, b->size) == 0) {
            evidence[i] |= BANK_EVIDENCE_DUPLICATE;
            break;
         }
      }
   }
}

static void bank_account_add_provenance(const analysis_t *a,
                                        uint8_t evidence[BANK_EVIDENCE_MAX_BANKS])
{
   size_t bi, off;
   for (bi = 0u; bi < a->bank_count && bi < BANK_EVIDENCE_MAX_BANKS; ++bi) {
      const bank_t *b = &a->banks[bi];
      for (off = 0u; off < b->size; ++off) {
         size_t roff = b->file_offset + off;
         if (roff >= a->rom_size) break;
         if (a->provenance_ram_sources && a->provenance_ram_sources[roff])
            evidence[bi] |= BANK_EVIDENCE_RAM_SOURCE;
         if (a->provenance_grp_sources && a->provenance_grp_sources[roff])
            evidence[bi] |= BANK_EVIDENCE_DISPLAY;
      }
   }
}

static void bank_account_finalize(mapper_hypothesis_t *h)
{
   size_t i;
   h->bank_account_required = 0u;
   h->bank_account_explained = 0u;
   h->bank_account_unexplained = 0u;
   for (i = 0u; i < h->bank_account_count && i < BANK_EVIDENCE_MAX_BANKS; ++i) {
      unsigned e = h->bank_evidence[i];
      if (e & (BANK_EVIDENCE_FILL | BANK_EVIDENCE_DUPLICATE)) {
         ++h->bank_account_explained;
         continue;
      }
      ++h->bank_account_required;
      if (e & (BANK_EVIDENCE_FETCH | BANK_EVIDENCE_DATA_READ |
               BANK_EVIDENCE_RAM_SOURCE | BANK_EVIDENCE_DISPLAY))
         ++h->bank_account_explained;
      else
         ++h->bank_account_unexplained;
   }
   h->bank_account_complete = h->bank_account_unexplained == 0u;
}

static int explore_cart_hypothesis_state_space(const uint8_t *rom, size_t size,
                                               const uint8_t *physical_rom,
                                               size_t physical_size,
                                               const options_t *parent_opt,
                                               mapper_hypothesis_t *h)
{
   options_t probe_opt;
   analysis_t shape;
   size_t startup_banks[256];
   size_t startup_count, si;

   memset(&probe_opt, 0, sizeof(probe_opt));
   probe_opt.mapper_override_set = 1;
   probe_opt.mapper_override = h->mapper;
   probe_opt.ignore_signature = parent_opt && parent_opt->ignore_signature;
   probe_opt.superchip_override = parent_opt ? parent_opt->superchip_override : -1;
   probe_opt.reset_bank_override = -1;

   h->state_space_evaluated = 1;
   h->state_space_viable = 0;
   h->state_space_startup_states = 0u;
   h->state_space_live_startup_states = 0u;
   h->state_space_contexts = 0u;
   h->state_space_branch_forks = 0u;
   h->state_space_instructions = 0u;
   h->state_space_halts = 0u;
   h->state_space_dead_startup_states = 0u;
   h->state_space_weak_startup_states = 0u;
   h->state_space_invalid_target_paths = 0u;
   h->state_space_invalid_hardware_paths = 0u;
   h->state_space_halt_paths = 0u;
   h->state_space_ram_instructions = 0u;
   h->state_space_ram_source_bytes = 0u;
   h->state_space_grp_sources = 0u;
   h->state_space_mapper_accesses = 0u;
   h->state_space_specific_selectors = 0u;
   h->state_space_bank_changes = 0u;
   h->state_space_cart_ram_accesses = 0u;
   h->cv_write_port = 0;
   h->ua_evidence = UA_NO_EVIDENCE;
   h->canonical_selector_ports = 0u;
   h->e0_fetch_windows = 0u;
   h->fc_staged_commit = 0;
   h->wf8_value_switches = 0;
   h->e7_rom_and_ram = 0;
   h->fe_stack_call = 0;
   memset(&h->omni, 0, sizeof(h->omni));
   memset(&h->three_bus, 0, sizeof(h->three_bus));
   h->threef_rom_protocol = 0;
   h->threee_ram_protocol = 0;
   h->threeex_extended_ram = 0;
   h->wd_mirrors_and_ram = 0;
   h->state_space_switch_saves = 0u;
   h->threeeplus_rom_windows = 0u;
   h->threeeplus_fetch_windows = 0u;
   h->generated_mapper_selectors = 0u;
   h->evaluated = 0;
   h->viable = 0;
   h->instructions = 0u;
   h->halts = 0u;
   h->hotspots = 0;
   h->cross_bank_switches = 0u;
   h->switch_avoided_halts = 0u;
   h->split_ram_rmw_accesses = 0;
   h->threee_ram_select_refs = 0;
   h->e7_specific_refs = 0;
   h->three_specific_switches = 0u;
   h->reject_reason = MAPPER_REJECT_NONE;
   h->bank_account_size = 0u;
   h->bank_account_count = 0u;
   h->bank_account_required = 0u;
   h->bank_account_explained = 0u;
   h->bank_account_unexplained = 0u;
   h->bank_account_complete = 0;
   memset(h->bank_evidence, 0, sizeof(h->bank_evidence));

   memset(&shape, 0, sizeof(shape));
   if (!init_analysis(&shape, (uint8_t *)rom, size, &probe_opt))
      return 1; /* structurally enumerated but not executable under this model */
   /* Supercharger images use a load/header model rather than an ordinary
    * cartridge RESET vector.  Successful structural initialization is the
    * mapper-specific viability proof here; the selected AR analyzer owns the
    * per-load execution graph later. */
   /* A banked Superchip dump can be recognized structurally before RESET
    * execution: every 4K bank duplicates the hidden 128-byte write window at
    * +$080.  A5 must therefore evaluate F8/F6/F4 with that already-established
    * overlay instead of hard-rejecting legal reads/writes as plain-ROM bus
    * contradictions.  An explicit caller override still wins. */
   if (probe_opt.superchip_override < 0 &&
       (h->mapper == MAP_F8 || h->mapper == MAP_F6 || h->mapper == MAP_F4 ||
        large_4k_index(h->mapper) < LARGE_4K_COUNT) &&
       (superchip_tail_signature(&shape) || superchip_layout_signature(&shape)))
      probe_opt.superchip_override = 1;

   if (h->mapper == MAP_AR) {
      h->state_space_startup_states = 1u;
      h->state_space_live_startup_states = 1u;
      h->state_space_contexts = shape.ar_load_count;
      h->state_space_viable = 1;
      h->bank_account_size = shape.rom_size;
      h->bank_account_count = 0u;
      h->bank_account_complete = 1;
      free_analysis(&shape);
      return 1;
   }
   startup_count = mapper_state_space_startup_banks(
      &shape, parent_opt, startup_banks,
      sizeof(startup_banks) / sizeof(startup_banks[0]));
   h->bank_account_size = shape.bank_size;
   h->bank_account_count = shape.bank_count < BANK_EVIDENCE_MAX_BANKS
                           ? shape.bank_count : BANK_EVIDENCE_MAX_BANKS;
   bank_account_seed_content(&shape, h->bank_evidence);
   free_analysis(&shape);

   for (si = 0u; si < startup_count; ++si) {
      analysis_t probe;
      size_t instructions;
      memset(&probe, 0, sizeof(probe));
      ++h->state_space_startup_states;
      if (!init_analysis(&probe, (uint8_t *)rom, size, &probe_opt)) continue;
      {
         const uint8_t *prov_rom = physical_rom ? physical_rom : rom;
         size_t prov_size = physical_size ? physical_size : size;
         /* Preservation forms such as 4094-byte short 4K dumps use a padded
          * analysis image that is not an exact divisor of the physical file.
          * A1 duplicate provenance is inapplicable there; keep hypothesis-local
          * provenance on the normalized analysis bytes rather than failing the
          * entire mapper exploration.  Exact physical reconstruction remains
          * owned by the outer analysis. */
         if (prov_size < size || (prov_size % size) != 0u) {
            prov_rom = rom;
            prov_size = size;
         }
         if (!attach_physical_analysis_view(&probe, prov_rom, prov_size, size,
                                            prov_size > size)) {
            free_analysis(&probe);
            return 0;
         }
      }
      if (startup_banks[si] >= probe.bank_count) {
         free_analysis(&probe);
         continue;
      }
      probe.reset_bank = startup_banks[si];
      if (!trace_analysis_internal(&probe, &probe_opt, 1, 0)) {
         free_analysis(&probe);
         continue;
      }
      instructions = analysis_instruction_count(&probe);
      h->state_space_contexts += probe.context_state_count;
      h->state_space_branch_forks += probe.state_space_branch_forks;
      h->state_space_instructions += instructions;
      h->state_space_halts += probe.reachable_halts;
      h->state_space_ram_instructions += probe.provenance_ram_instructions;
      h->state_space_ram_source_bytes += probe.provenance_ram_source_count;
      h->state_space_grp_sources += probe.provenance_grp_source_count;

      {
         size_t root_bank, root_off;
         uint16_t root_pc;
         mapper_config_t root_config;
         abstract_state_t root_state;
         spec_context_t vctx;
         spec_result_t viability = SPEC_REJECT;
         uint8_t startup_evidence[BANK_EVIDENCE_MAX_BANKS];
         memset(&root_state, 0, sizeof(root_state));
         memset(&vctx, 0, sizeof(vctx));
         memcpy(startup_evidence, h->bank_evidence, sizeof(startup_evidence));
         vctx.hypothesis_viability = 1;
         vctx.bank_evidence = startup_evidence;
         vctx.bank_evidence_count = h->bank_account_count;
         if (hypothesis_reset_entry(&probe, &root_bank, &root_off,
                                    &root_pc, &root_config))
            viability = speculative_flow_ctx(&probe, root_bank, root_off, root_pc,
                                             root_config, &root_state, &vctx);
         if (vctx.hit_invalid_target) ++h->state_space_invalid_target_paths;
         if (vctx.hit_invalid_hardware) ++h->state_space_invalid_hardware_paths;
         if (vctx.hit_halt) ++h->state_space_halt_paths;
         if (viability == SPEC_REJECT)
            ++h->state_space_dead_startup_states;
         else {
            size_t bi;
            ++h->state_space_live_startup_states;
            if (viability == SPEC_SAFE_WEAK) ++h->state_space_weak_startup_states;
            h->state_space_mapper_accesses += vctx.viable_mapper_accesses;
            h->state_space_specific_selectors += vctx.viable_specific_selectors;
            h->state_space_bank_changes += vctx.viable_bank_changes;
            h->state_space_cart_ram_accesses += vctx.viable_cart_ram_accesses;
            h->cv_write_port |= vctx.viable_cv_write_port;
            h->canonical_selector_ports |= vctx.viable_canonical_selector_ports;
            if (h->mapper == MAP_UA || h->mapper == MAP_UASW) {
               if (root_bank == 0u && ua_reset_selects_home(&probe, root_off, root_pc))
                  h->ua_evidence = UA_RESET_HOME;
               else if (vctx.viable_ua_canonical_switch && h->ua_evidence == UA_NO_EVIDENCE)
                  h->ua_evidence = UA_CANONICAL_SWITCH;
            }
            h->state_space_switch_saves += vctx.viable_switch_saves;
            h->eff_ports |= vctx.viable_eff_ports;
            h->threeeplus_rom_windows |= vctx.viable_threeeplus_rom_windows;
            /* An indexed bank-call trampoline may lose its exact selector
             * operand in the abstract walk. Ask for both canonical addresses
             * and a switched fetch in one sampled execution, but only after
             * a live RESET path has established part of the evidence. */
            if (!h->explicit_signature && !h->forced &&
                h->canonical_selector_ports != 0u &&
                h->canonical_selector_ports != SPEC_MAPPER_EVIDENCE_PORT_PAIR) {
               if (!collect_concrete_discovery(&probe)) {
                  free_analysis(&probe);
                  return 0;
               }
               if (probe.concrete_available && probe.concrete.canonical_selector_pair)
                  h->canonical_selector_ports = SPEC_MAPPER_EVIDENCE_PORT_PAIR;
            }
            /* A WD selector alone can be ordinary TIA traffic. A bounded
             * run can corroborate a live RESET path that reaches a selector,
             * even when abstract flow can't follow the delayed bankcall. */
            if (h->mapper == MAP_WD && !h->explicit_signature && !h->forced &&
                vctx.viable_specific_selectors != 0u) {
               if (!collect_concrete_discovery(&probe)) {
                  free_analysis(&probe);
                  return 0;
               }
               h->wd_mirrors_and_ram = probe.concrete_available && probe.concrete.wd_mirrors_and_ram;
            }
            /* Indexed selectors in an indirect bank-call trampoline may
             * escape abstract analysis. A sampled run can corroborate a
             * live RESET path that already reaches an E0 selector. */
            if (h->mapper == MAP_E0 && !h->explicit_signature && !h->forced &&
                vctx.viable_mapper_accesses != 0u) {
               if (!collect_concrete_discovery(&probe)) {
                  free_analysis(&probe);
                  return 0;
               }
               if (probe.concrete_available)
                  h->e0_fetch_windows |= probe.concrete.e0_switched_fetch_windows;
            }
            if (h->mapper == MAP_E7 && vctx.viable_mapper_accesses != 0u) {
               if (!collect_concrete_discovery(&probe)) {
                  free_analysis(&probe);
                  return 0;
               }
               if (probe.concrete_available && probe.concrete.e7_rom_and_ram) {
                  h->e7_rom_and_ram = 1;
                  for (bi = 0u; bi < h->bank_account_count; ++bi) {
                     const bank_t *b = &probe.banks[bi];
                     size_t off;
                     for (off = 0u; off < b->size; ++off) {
                        if (probe.concrete_rom_exec[b->file_offset + off]) {
                           startup_evidence[bi] |= BANK_EVIDENCE_FETCH;
                           break;
                        }
                     }
                  }
               }
            }
            if (h->mapper == MAP_FC && h->bank_count > 1u &&
                !h->explicit_signature && !h->forced && vctx.viable_mapper_accesses != 0u) {
               /* The bounded RESET run preserves the entire staging
                * sequence even if an indirect bank call limits A5. */
               if (!collect_concrete_discovery(&probe)) {
                  free_analysis(&probe);
                  return 0;
               }
               h->fc_staged_commit |= probe.concrete_available && probe.concrete.fc_staged_commit;
            }
            if (h->mapper == MAP_WF8 && !h->explicit_signature && !h->forced) {
               if (!collect_concrete_discovery(&probe)) {
                  free_analysis(&probe);
                  return 0;
               }
               h->wf8_value_switches = probe.concrete_available && probe.concrete.wf8_value_switches;
            }
            if (h->mapper == MAP_FE && !h->explicit_signature && !h->forced &&
                root_bank == 0u && (root_pc & 0xf000u) == 0xf000u &&
                vctx.viable_bank_changes != 0u) {
               if (!collect_concrete_discovery(&probe)) {
                  free_analysis(&probe);
                  return 0;
               }
               h->fe_stack_call = probe.concrete_available && probe.concrete.fe_stack_call;
            }
            if (h->mapper == MAP_OMNI && !h->explicit_signature && !h->forced) {
               if (!collect_concrete_discovery(&probe)) {
                  free_analysis(&probe);
                  return 0;
               }
               if (probe.concrete_available) h->omni = probe.concrete.omni;
            }
            /* All of these mappers start from a single RESET mapping.
             * Indirect bank calls can stop abstract analysis before the
             * program uses the selected bank or begins its display loop. */
            if (mapper_is_three_family(h->mapper) && !h->explicit_signature && !h->forced &&
                vctx.viable_specific_selectors != 0u) {
               if (!collect_concrete_discovery(&probe)) {
                  free_analysis(&probe);
                  return 0;
               }
               if (probe.concrete_available) {
                  h->three_bus = probe.concrete.three_bus;
                  h->threef_rom_protocol = probe.concrete.threef_rom_protocol &&
                     h->three_bus.ports == 2u && h->three_bus.max_value[1] < h->bank_count;
                  h->threee_ram_protocol = probe.concrete.threee_ram_protocol &&
                     h->three_bus.max_value[0] < THREEE_RAM_BANK_COUNT;
                  h->threeex_extended_ram = probe.concrete.threeex_distinct_ram;
                  if (h->mapper == MAP_3EPLUS)
                     h->threeeplus_fetch_windows |= threeeplus_switched_fetch_windows(&probe);
               }
            }
            h->hotspots += (int)vctx.viable_mapper_accesses;
            h->cross_bank_switches += vctx.viable_bank_changes;
            h->switch_avoided_halts += vctx.viable_switch_saves;
            h->generated_mapper_selectors += probe.generated_mapper_selectors;
            h->split_ram_rmw_accesses += probe.split_ram_rmw_accesses;
            h->threee_ram_select_refs += probe.threee_ram_select_refs;
            h->e7_specific_refs += probe.e7_specific_refs;
            h->three_specific_switches += probe.three_specific_switches;
            bank_account_add_provenance(&probe, startup_evidence);
            for (bi = 0u; bi < h->bank_account_count; ++bi)
               h->bank_evidence[bi] |= startup_evidence[bi];
         }
      }
      free_analysis(&probe);
   }
   h->state_space_viable = h->state_space_live_startup_states != 0u;
   bank_account_finalize(h);
   return 1;
}

static int explore_nin1_hypothesis_state_space(const uint8_t *physical_rom,
                                               size_t physical_size,
                                               int ignore_signature,
                                               mapper_hypothesis_t *h)
{
   unsigned game;
   h->state_space_evaluated = 1;
   h->state_space_viable = 0;
   h->state_space_startup_states = h->games;
   h->state_space_live_startup_states = 0u;
   h->state_space_contexts = 0u;
   h->state_space_branch_forks = 0u;
   h->state_space_instructions = 0u;
   h->state_space_halts = 0u;
   h->state_space_dead_startup_states = 0u;
   h->state_space_weak_startup_states = 0u;
   h->state_space_invalid_target_paths = 0u;
   h->state_space_invalid_hardware_paths = 0u;
   h->state_space_halt_paths = 0u;
   h->state_space_ram_instructions = 0u;
   h->state_space_ram_source_bytes = 0u;
   h->state_space_grp_sources = 0u;
   h->state_space_mapper_accesses = 0u;
   h->state_space_specific_selectors = 0u;
   h->state_space_bank_changes = 0u;
   h->state_space_cart_ram_accesses = 0u;
   h->state_space_switch_saves = 0u;
   h->generated_mapper_selectors = 0u;
   h->evaluated = 0;
   h->viable = 0;
   h->reject_reason = MAPPER_REJECT_NONE;
   h->bank_account_size = h->slice_size;
   h->bank_account_count = h->games < BANK_EVIDENCE_MAX_BANKS
                           ? h->games : BANK_EVIDENCE_MAX_BANKS;
   h->bank_account_required = 0u;
   h->bank_account_explained = 0u;
   h->bank_account_unexplained = 0u;
   h->bank_account_complete = 0;
   memset(h->bank_evidence, 0, sizeof(h->bank_evidence));

   if (h->games == 0u || h->slice_size == 0u ||
       (size_t)h->games * h->slice_size > physical_size)
      return 1;

   /* N-in-1 external selector state is itself unknown at analysis entry, so
    * every constituent is one feasible startup state.  A constituent may be
    * an ordinary banked cart; enumerate and execute all of its structural cart
    * interpretations too, but never recurse into another outer N-in-1 layer. */
   for (game = 0u; game < h->games; ++game) {
      const uint8_t *slice = physical_rom + (size_t)game * h->slice_size;
      size_t unique = duplicate_unique_prefix_size(slice, h->slice_size);
      mapper_refinement_t inner;
      options_t inner_opt;
      size_t i;
      int live = 0;
      int strong = 0;
      int complete = 0;
      uint8_t game_evidence = 0u;
      uint8_t fill = 0u;
      unsigned prev;

      if (game < h->bank_account_count) {
         if (bank_is_erased_fill(slice, h->slice_size, &fill))
            h->bank_evidence[game] |= BANK_EVIDENCE_FILL;
         for (prev = 0u; prev < game; ++prev)
            if (memcmp(slice, physical_rom + (size_t)prev * h->slice_size,
                       h->slice_size) == 0) {
               h->bank_evidence[game] |= BANK_EVIDENCE_DUPLICATE;
               break;
            }
      }

      memset(&inner_opt, 0, sizeof(inner_opt));
      inner_opt.ignore_signature = ignore_signature;
      inner_opt.superchip_override = -1;
      inner_opt.reset_bank_override = -1;
      if (!enumerate_mapper_hypotheses(slice, h->slice_size, slice, unique,
                                       &inner_opt, 0, &inner))
         continue;
      for (i = 0u; i < inner.cart_hypothesis_count; ++i) {
         mapper_hypothesis_t *ih = &inner.hypotheses[i];
         if (!explore_cart_hypothesis_state_space(slice, unique, slice,
                                                  h->slice_size, &inner_opt, ih))
            return 0;
         h->state_space_contexts += ih->state_space_contexts;
         h->state_space_branch_forks += ih->state_space_branch_forks;
         h->state_space_instructions += ih->state_space_instructions;
         h->state_space_halts += ih->state_space_halts;
         h->state_space_invalid_target_paths += ih->state_space_invalid_target_paths;
         h->state_space_invalid_hardware_paths += ih->state_space_invalid_hardware_paths;
         h->state_space_halt_paths += ih->state_space_halt_paths;
         h->state_space_ram_instructions += ih->state_space_ram_instructions;
         h->state_space_ram_source_bytes += ih->state_space_ram_source_bytes;
         h->state_space_grp_sources += ih->state_space_grp_sources;
         if (ih->state_space_viable) {
            size_t ib;
            live = 1;
            if (ih->state_space_live_startup_states > ih->state_space_weak_startup_states)
               strong = 1;
            if (ih->bank_account_complete) {
               complete = 1;
               for (ib = 0u; ib < ih->bank_account_count; ++ib)
                  game_evidence |= ih->bank_evidence[ib] &
                     (BANK_EVIDENCE_FETCH | BANK_EVIDENCE_DATA_READ |
                      BANK_EVIDENCE_RAM_SOURCE | BANK_EVIDENCE_DISPLAY);
            }
         }
      }
      if (live) {
         ++h->state_space_live_startup_states;
         if (!strong) ++h->state_space_weak_startup_states;
         if (complete && game < h->bank_account_count)
            h->bank_evidence[game] |= game_evidence ? game_evidence : BANK_EVIDENCE_FETCH;
      }
      else ++h->state_space_dead_startup_states;
   }
   h->state_space_viable = h->state_space_live_startup_states != 0u;
   bank_account_finalize(h);
   return 1;
}

static int explore_mapper_hypotheses_state_space(const uint8_t *physical_rom,
                                                 size_t physical_size,
                                                 const uint8_t *analysis_rom,
                                                 size_t analysis_size,
                                                 const options_t *opt,
                                                 mapper_refinement_t *detail)
{
   size_t i;
   for (i = 0u; i < detail->hypothesis_count; ++i) {
      mapper_hypothesis_t *h = &detail->hypotheses[i];
      if (h->kind == MAPPER_HYPOTHESIS_CART) {
         if (!explore_cart_hypothesis_state_space(analysis_rom, analysis_size,
                                                  physical_rom, physical_size,
                                                  opt, h))
            return 0;
      }
      else if (!explore_nin1_hypothesis_state_space(physical_rom, physical_size,
                                                    opt->ignore_signature,
                                                    h))
         return 0;
   }
   return 1;
}

/* A8 keeps the exhaustive execution result of the selected hardware model as
 * trusted presentation evidence instead of throwing it away after A7 mapper
 * selection.  A3 may have several legal power-on latch states (notably
 * F8/F6/F4); replay each state independently, retain only A5-viable executions,
 * and union their code/data/provenance roles into the final analysis before
 * detached-island discovery.  Hardware/evidence counters deliberately do not
 * merge here: A7 has already chosen the mapper and this pass is presentation,
 * not a second inference vote. */
static int merge_selected_execution_presentation(analysis_t *dst,
                                                 const analysis_t *src)
{
   size_t bi, off, i;
   const uint8_t role_mask = ROLE_CODE_START | ROLE_CODE_BYTE | ROLE_OPERAND |
                             ROLE_DATA_READ | ROLE_LABEL | ROLE_OVERLAP |
                             ROLE_VECTOR;
   if (dst->bank_count != src->bank_count || dst->rom_size != src->rom_size)
      return 0;
   for (bi = 0u; bi < dst->bank_count; ++bi) {
      bank_t *db = &dst->banks[bi];
      const bank_t *sb = &src->banks[bi];
      if (db->size != sb->size || db->file_offset != sb->file_offset) return 0;
      for (off = 0u; off < db->size; ++off) {
         db->roles[off] |= sb->roles[off] & role_mask;
         db->visited[off] |= sb->visited[off];
         db->force_raw[off] |= sb->force_raw[off];
         db->graphics[off] |= sb->graphics[off];
         db->graphics_sink[off] |= sb->graphics_sink[off];
         if (sb->composite_strips[off]) {
            if (!db->composite_strips[off] ||
                (db->composite_strips[off] == sb->composite_strips[off] &&
                 db->composite_height[off] == sb->composite_height[off] &&
                 db->composite_reverse_rows[off] == sb->composite_reverse_rows[off])) {
               db->composite_strips[off] = sb->composite_strips[off];
               db->composite_height[off] = sb->composite_height[off];
               db->composite_reverse_rows[off] = sb->composite_reverse_rows[off];
            }
            else {
               db->composite_strips[off] = 0u;
               db->composite_height[off] = 0u;
               db->composite_reverse_rows[off] = 0u;
            }
         }
         if (sb->sprite_height[off]) {
            if (!db->sprite_height[off] ||
                db->sprite_height[off] == sb->sprite_height[off])
               db->sprite_height[off] = sb->sprite_height[off];
            else
               db->sprite_height[off] = 0u;
         }
         if (sb->roles[off] & ROLE_CODE_START) {
            db->inst_len[off] = sb->inst_len[off];
            db->inst_opcode[off] = sb->inst_opcode[off];
         }
         if (sb->state_seen[off]) {
            if (!db->state_seen[off]) {
               db->states[off] = sb->states[off];
               db->state_seen[off] = 1u;
            }
            else
               (void)state_merge(&db->states[off], &sb->states[off]);
         }
      }
   }

   /* Rebuild provenance as a union across viable startup states.  Generated
    * RAM instruction records retain byte provenance when every occurrence
    * agrees; the source maps themselves remain a union even when two startup
    * states disagree about one generated instruction's exact source. */
   for (i = 0u; i < src->provenance_ram_exec_count; ++i) {
      const provenance_ram_instruction_t *r = &src->provenance_ram_exec[i];
      if (!record_ram_exec_instruction(dst, r->pc, r->len, r->bytes, r->sources))
         return 0;
   }
   for (i = 0u; i < src->rom_size; ++i) {
      provenance_t source = (provenance_t)(i + 1u);
      if (src->provenance_ram_sources && src->provenance_ram_sources[i]) {
         provenance_mark_source(dst, source, dst->provenance_ram_sources,
                                &dst->provenance_ram_source_count, 0);
         provenance_mark_presentation_source(dst, source, 0, 0u);
      }
      if (src->provenance_grp_sources && src->provenance_grp_sources[i])
         provenance_mark_source(dst, source, dst->provenance_grp_sources,
                                &dst->provenance_grp_source_count, 1);
   }
   return 1;
}

static int feed_selected_hypothesis_execution(analysis_t *a,
                                              const options_t *opt)
{
   options_t probe_opt;
   size_t startup_banks[256];
   size_t startup_count, si;

   if (a->mapper == MAP_RAW || a->mapper == MAP_AR) return 1;
   probe_opt = *opt;
   probe_opt.mapper_override_set = 1;
   probe_opt.mapper_override = a->mapper;
   probe_opt.container_override_games = 0u;
   startup_count = mapper_state_space_startup_banks(
      a, opt, startup_banks, sizeof(startup_banks) / sizeof(startup_banks[0]));

   for (si = 0u; si < startup_count; ++si) {
      analysis_t probe;
      const uint8_t *prov_rom = a->physical_rom ? a->physical_rom : a->rom;
      size_t prov_size = a->physical_size ? a->physical_size : a->rom_size;
      size_t root_bank, root_off;
      uint16_t root_pc;
      mapper_config_t root_config;
      abstract_state_t root_state;
      spec_context_t vctx;
      spec_result_t viability = SPEC_REJECT;

      memset(&probe, 0, sizeof(probe));
      if (!init_analysis(&probe, a->rom, a->rom_size, &probe_opt)) return 0;
      if (prov_size < a->rom_size || (prov_size % a->rom_size) != 0u) {
         prov_rom = a->rom;
         prov_size = a->rom_size;
      }
      if (!attach_physical_analysis_view(&probe, prov_rom, prov_size,
                                         a->rom_size, prov_size > a->rom_size)) {
         free_analysis(&probe);
         return 0;
      }
      if (!apply_layout_overrides(&probe, &probe_opt)) {
         free_analysis(&probe);
         return 0;
      }
      if (startup_banks[si] >= probe.bank_count) {
         free_analysis(&probe);
         continue;
      }
      probe.reset_bank = startup_banks[si];
      if (!trace_analysis_internal(&probe, &probe_opt, 1, 0)) {
         free_analysis(&probe);
         return 0;
      }

      memset(&root_state, 0, sizeof(root_state));
      memset(&vctx, 0, sizeof(vctx));
      vctx.hypothesis_viability = 1;
      if (hypothesis_reset_entry(&probe, &root_bank, &root_off,
                                 &root_pc, &root_config))
         viability = speculative_flow_ctx(&probe, root_bank, root_off, root_pc,
                                          root_config, &root_state, &vctx);
      if (viability != SPEC_REJECT &&
          !merge_selected_execution_presentation(a, &probe)) {
         free_analysis(&probe);
         return 0;
      }
      free_analysis(&probe);
   }
   return 1;
}

/* A decoded bank-changing edge is especially strong mapper evidence when the
 * hardware selects banks through a narrow, cartridge-specific address set.
 * Broad partial-address decoders such as 0840/UA/0FA0 can be triggered by
 * otherwise ordinary accesses, so merely observing a modeled bank change under
 * those hypotheses must not outrank a competing mapper by itself. */
static int mapper_has_precise_selector_edges(mapper_t mapper)
{
   switch (mapper) {
   case MAP_F8:
   case MAP_F6:
   case MAP_F4:
   case MAP_FA:
   case MAP_FA2:
   case MAP_F0:
   case MAP_BF:
   case MAP_DF:
   case MAP_EF:
   case MAP_EFF:
   case MAP_JANE:
   case MAP_E0:
   case MAP_E7:
   case MAP_3E:
   case MAP_WD:
      return 1;
   default:
      return 0;
   }
}

static size_t analysis_instruction_count(const analysis_t *a)
{
   size_t bi, off, count = 0u;
   for (bi = 0; bi < a->bank_count; ++bi)
      for (off = 0; off < a->banks[bi].size; ++off)
         if (a->banks[bi].roles[off] & ROLE_CODE_START) ++count;
   return count;
}

/* A7 consumes the common A3/A5/A6 hypothesis results directly.  It never
 * reruns a privileged legacy candidate set and never uses instruction count as
 * mapper evidence.  Hard contradictions come from A5 viability; positive
 * evidence then narrows the survivors in decreasing semantic strength.  When
 * the remaining models cannot be distinguished on those facts, RAW is an
 * intentional presentation choice rather than a hidden size/default vote. */
static size_t mapper_a7_survivor_count(const mapper_refinement_t *detail)
{
   size_t i, n = 0u;
   for (i = 0u; i < detail->hypothesis_count; ++i)
      if (detail->hypotheses[i].viable) ++n;
   return n;
}

static int mapper_a7_specific_semantics(const mapper_hypothesis_t *h)
{
   /* A state-changing WD read can be a normal TIA read on competing carts. */
   return (!mapper_is_wd_family(h->mapper) && h->state_space_specific_selectors != 0u) ||
          h->generated_mapper_selectors != 0u;
}

/* Some detector signatures encode a multi-access hardware protocol rather
 * than a loose byte coincidence.  FC's staged $1FF8/$1FF9/$1FFC sequence is
 * such a signature and must outrank an overlapping F4/F8 interpretation of
 * the same addresses once both hypotheses have survived A5. */
static int mapper_a7_strong_protocol_signature(const mapper_hypothesis_t *h)
{
   if (h->kind != MAPPER_HYPOTHESIS_CART || !h->detector_signature) return 0;
   /* These recognizers encode a multi-access protocol, not a lone overlapping
    * address.  3E requires both RAM selection through $3E and repeated ROM
    * selection through $3F; FC requires its staged-selector byte pattern. */
   return h->mapper == MAP_FC || h->mapper == MAP_3E;
}

/* Generic cartridge RAM accesses in these models require corroboration:
 * an ordinary ROM read should not become evidence just by relabeling it as
 * RAM. CV write-port stores are tracked separately and ranked below explicit
 * mapper declarations. */
static int mapper_a7_cart_ram_semantics(const mapper_hypothesis_t *h)
{
   if (h->state_space_cart_ram_accesses == 0u) return 0;
   if (h->kind != MAPPER_HYPOTHESIS_CART) return 1;
   if (h->mapper == MAP_WD)
      return h->detector_signature || h->explicit_signature ||
             h->state_space_switch_saves != 0u || h->generated_mapper_selectors != 0u;
   if (h->mapper == MAP_CV || h->mapper == MAP_E7 || h->mapper == MAP_GL)
      return h->detector_signature || h->explicit_signature ||
             h->state_space_switch_saves != 0u ||
             h->state_space_specific_selectors != 0u ||
             h->generated_mapper_selectors != 0u;
   return 1;
}

/* A6 coverage is meaningful only when the hypothesis did not manufacture that
 * coverage from a broad partial-address decoder.  UA/UASW/0840/0FA0 overlap
 * ordinary TIA/RIOT/cart traffic heavily enough that complete coverage is not
 * independent mapper evidence until some other family evidence establishes the
 * decoder. */
static int mapper_a7_credible_complete_coverage(const mapper_hypothesis_t *h)
{
   if (!h->bank_account_complete) return 0;
   if (h->kind != MAPPER_HYPOTHESIS_CART) return 1;
   switch (h->mapper) {
   case MAP_UA:
   case MAP_UASW:
   case MAP_0840:
   case MAP_0FA0:
      return h->detector_signature || h->explicit_signature ||
             h->state_space_switch_saves != 0u ||
             h->generated_mapper_selectors != 0u;
   default:
      return 1;
   }
}

/* Positive evidence must come from the surviving mapper itself.  Merely being
 * the last A5-live size topology is not affirmative mapper evidence, especially
 * when a rejected alternative still carries a well-established family
 * fingerprint. */
static int mapper_a7_is_baseline_topology(const mapper_hypothesis_t *h)
{
   if (h->kind != MAPPER_HYPOTHESIS_CART) return 0;
   switch (h->mapper) {
   case MAP_1K:
   case MAP_2K:
   case MAP_4K:
   case MAP_F8:
   case MAP_F6:
   case MAP_F4:
   case MAP_FA:
   case MAP_FA2:
   case MAP_DPC:
      return 1;
   default:
      return 0;
   }
}

/* Evidence that establishes the *family*, excluding whole-image coverage.
 * Coverage is valuable after a family has a reason to exist, but a hypothetical
 * mapper can otherwise manufacture complete coverage from its own decoder.
 * WD is especially prone to this because its $30-$3F selectors overlap ordinary
 * TIA mirrors, so model-local selector activity is not independent WD evidence. */
static int mapper_a7_strong_nin1_structure(const mapper_hypothesis_t *h)
{
   if (h->kind != MAPPER_HYPOTHESIS_NIN1 || h->games < 4u) return 0;
   return h->bank_account_complete &&
          h->state_space_startup_states >= (size_t)h->games &&
          h->state_space_live_startup_states == h->state_space_startup_states &&
          h->state_space_weak_startup_states == 0u;
}

static int mapper_a7_canonical_selector_pair(const mapper_hypothesis_t *h)
{
   /* Both exact bus addresses, including an actual switch away from the
    * home bank, are stronger than a lone mirror or broad decoder coincidence. */
   return h->canonical_selector_ports == SPEC_MAPPER_EVIDENCE_PORT_PAIR;
}

static int mapper_a7_has_family_evidence(const mapper_hypothesis_t *h)
{
   if (h->kind == MAPPER_HYPOTHESIS_NIN1)
      return mapper_a7_strong_nin1_structure(h);
   if (h->explicit_signature || h->detector_signature || h->cv_write_port ||
      h->fc_staged_commit || h->fe_stack_call ||
       h->wf8_value_switches ||
       h->omni.rank != 0u ||
       h->threef_rom_protocol || h->threee_ram_protocol ||
       h->e0_fetch_windows != 0u || h->e7_rom_and_ram ||
       h->wd_mirrors_and_ram ||
       h->ua_evidence != UA_NO_EVIDENCE ||
       mapper_a7_canonical_selector_pair(h) ||
       h->generated_mapper_selectors != 0u ||
       h->state_space_switch_saves != 0u)
      return 1;
   if (h->mapper == MAP_WD || h->mapper == MAP_WDSW ||
       h->mapper == MAP_CV || h->mapper == MAP_GL)
      return mapper_a7_cart_ram_semantics(h);
   return h->state_space_specific_selectors != 0u ||
          mapper_a7_cart_ram_semantics(h);
}

/* Positive evidence must come from the surviving mapper itself.  Merely being
 * the last A5-live size topology is not affirmative mapper evidence, especially
 * when a rejected alternative still carries a well-established family
 * fingerprint. */
static int mapper_a7_has_independent_positive_evidence(const mapper_hypothesis_t *h)
{
   return h->state_space_switch_saves != 0u ||
          mapper_a7_specific_semantics(h) ||
          mapper_a7_cart_ram_semantics(h) ||
          h->cv_write_port ||
          h->fc_staged_commit || h->fe_stack_call ||
          h->wf8_value_switches ||
          h->omni.rank != 0u ||
          h->threef_rom_protocol || h->threee_ram_protocol ||
          h->e0_fetch_windows != 0u || h->e7_rom_and_ram ||
          h->wd_mirrors_and_ram ||
          h->ua_evidence != UA_NO_EVIDENCE ||
          mapper_a7_canonical_selector_pair(h) ||
          mapper_a7_credible_complete_coverage(h) ||
          h->explicit_signature ||
          h->detector_signature;
}

static int mapper_a7_has_rejected_detector_conflict(const mapper_refinement_t *detail)
{
   size_t i;
   for (i = 0u; i < detail->hypothesis_count; ++i) {
      const mapper_hypothesis_t *h = &detail->hypotheses[i];
      if (!h->viable && h->state_space_evaluated && h->detector_signature &&
          h->reject_reason == MAPPER_REJECT_A7_HARD_CONTRADICTION)
         return 1;
   }
   return 0;
}

static mapper_hypothesis_t *mapper_a7_unique_survivor(mapper_refinement_t *detail)
{
   mapper_hypothesis_t *only = NULL;
   size_t i;
   for (i = 0u; i < detail->hypothesis_count; ++i) {
      if (!detail->hypotheses[i].viable) continue;
      if (only) return NULL;
      only = &detail->hypotheses[i];
   }
   return only;
}

static int mapper_a7_clean_reset(const mapper_hypothesis_t *h)
{
   return h->state_space_startup_states != 0u &&
          h->state_space_live_startup_states == h->state_space_startup_states &&
          h->state_space_weak_startup_states == 0u;
}

static mapper_t mapper_a7_finish_unique(mapper_refinement_t *detail,
                                        mapper_selection_reason_t reason,
                                        mapper_t legacy)
{
   size_t i;
   for (i = 0u; i < detail->hypothesis_count; ++i) {
      mapper_hypothesis_t *h = &detail->hypotheses[i];
      if (!h->viable) continue;
      detail->winner_kind = h->kind;
      detail->winner_games = h->kind == MAPPER_HYPOTHESIS_NIN1 ? h->games : 0u;
      detail->winner = h->kind == MAPPER_HYPOTHESIS_CART ? h->mapper : MAP_RAW;
      detail->selection_reason = h->kind == MAPPER_HYPOTHESIS_NIN1
                                 ? (reason == MAPPER_SELECTION_A7_NIN1_STRUCTURE
                                    ? reason : MAPPER_SELECTION_A7_NIN1)
                                 : reason;
      detail->survived = 1u;
      detail->refined = h->kind == MAPPER_HYPOTHESIS_NIN1 || h->mapper != legacy ||
                        reason != MAPPER_SELECTION_NONE;
      return h->kind == MAPPER_HYPOTHESIS_CART ? h->mapper : legacy;
   }
   return legacy;
}

static mapper_t refine_mapper_by_control_flow(const uint8_t *rom, size_t size,
                                              mapper_t legacy,
                                              mapper_refinement_t *detail)
{
   mapper_hypothesis_t *h = detail->hypotheses;
   size_t i, survivors;
   int any;
   detail->legacy = legacy;
   detail->winner = legacy;
   detail->winner_kind = MAPPER_HYPOTHESIS_CART;
   detail->winner_games = 0u;
   detail->selection_reason = MAPPER_SELECTION_NONE;
   detail->refined = 0;
   detail->tested = 0u;
   detail->survived = 0u;

   /* First reject only actual A5 contradictions.  Counts of dead alternate
    * paths are diagnostics; a hypothesis survives when at least one legal
    * RESET/startup state has a nonzero greatest-fixed-point continuation. */
   for (i = 0u; i < detail->hypothesis_count; ++i) {
      h[i].evaluated = h[i].state_space_evaluated;
      h[i].viable = 0;
      h[i].reject_reason = MAPPER_REJECT_NONE;
      if (h[i].evaluated) ++detail->tested;
      if (!h[i].state_space_evaluated || !h[i].state_space_viable) {
         h[i].reject_reason = MAPPER_REJECT_A7_HARD_CONTRADICTION;
         continue;
      }
      /* Without a declaration, require evidence of independent 1K windows.
       * A single $3F port write also fits legacy 3F/3E or unused TIA space. */
      if (h[i].mapper == MAP_3EPLUS && !h[i].explicit_signature &&
          !multiple_windows(h[i].threeeplus_rom_windows) &&
          !multiple_windows(h[i].threeeplus_fetch_windows)) {
         h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
         continue;
      }
      if (h[i].mapper == MAP_3EX && !h[i].explicit_signature && !h[i].forced &&
          !h[i].threeex_extended_ram) {
         h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
         continue;
      }
      if (h[i].mapper == MAP_OMNI && !h[i].explicit_signature && !h[i].forced && !h[i].omni.rank) {
         h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
         continue;
      }
      if (h[i].mapper == MAP_WF8 && !h[i].explicit_signature && !h[i].forced && !h[i].wf8_value_switches) {
         h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
         continue;
      }
      h[i].viable = 1;
   }

   /* Known ARM-assisted CDF-family images are outside the current execution
    * model.  Do not let one coincidentally executable supported hypothesis turn
    * an unsupported cartridge into a confident F4/F0/etc. declaration. */
   if (!detail->ignore_signature && declared_mapper(rom, size) == MAP_RAW &&
       has_unsupported_cdf_family_signature(rom, size)) {
      for (i = 0u; i < detail->hypothesis_count; ++i) {
         if (!h[i].viable) continue;
         h[i].viable = 0;
         h[i].reject_reason = MAPPER_REJECT_A7_UNSUPPORTED_FORMAT;
      }
      detail->winner = MAP_RAW;
      detail->winner_kind = MAPPER_HYPOTHESIS_CART;
      detail->winner_games = 0u;
      detail->survived = 0u;
      detail->selection_reason = MAPPER_SELECTION_A7_UNSUPPORTED_RAW;
      detail->refined = legacy != MAP_RAW;
      return MAP_RAW;
   }

   if (!detail->ignore_signature && declared_mapper(rom, size) == MAP_RAW &&
       has_unsupported_dpcplus_signature(rom, size)) {
      for (i = 0u; i < detail->hypothesis_count; ++i) {
         if (!h[i].viable) continue;
         h[i].viable = 0;
         h[i].reject_reason = MAPPER_REJECT_A7_UNSUPPORTED_FORMAT;
      }
      detail->winner = MAP_RAW;
      detail->winner_kind = MAPPER_HYPOTHESIS_CART;
      detail->winner_games = 0u;
      detail->survived = 0u;
      detail->selection_reason = MAPPER_SELECTION_A7_UNSUPPORTED_DPCP_RAW;
      detail->refined = legacy != MAP_RAW;
      return MAP_RAW;
   }

   {
      mapper_hypothesis_t *extended = NULL;
      int explicit_other = 0;
      for (i = 0u; i < detail->cart_hypothesis_count; ++i) if (h[i].viable) {
         if (h[i].threeex_extended_ram) extended = &h[i];
         else if (h[i].explicit_signature) explicit_other = 1;
      }
      /* A checked readback that needs the extended banks discriminates
       * between 3EX and 3E, even if the code uses the legacy 3E protocol. */
      if (extended && !explicit_other) {
         for (i = 0u; i < detail->hypothesis_count; ++i)
            if (h[i].viable && &h[i] != extended) {
               h[i].viable = 0;
               h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
            }
         return mapper_a7_finish_unique(detail, MAPPER_SELECTION_A7_POSITIVE_EVIDENCE,
                                        legacy);
      }
   }

   if (detail->ignore_signature) {
      mapper_hypothesis_t *ef = NULL, *eff = NULL;
      for (i = 0u; i < detail->cart_hypothesis_count; ++i) if (h[i].viable) {
         if (h[i].mapper == MAP_EF) ef = &h[i];
         if (h[i].mapper == MAP_EFF) eff = &h[i];
      }
      /* EF and EFF have identical ROM switching. Only a reachable clock
       * write, data write and SDA read justify reporting the extension. */
      if (eff && eff->eff_ports == SPEC_MAPPER_EVIDENCE_EFF_PORTS &&
          eff->state_space_specific_selectors != 0u) {
         for (i = 0u; i < detail->hypothesis_count; ++i)
            if (h[i].viable && &h[i] != eff) {
               h[i].viable = 0;
               h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
            }
         return mapper_a7_finish_unique(detail, MAPPER_SELECTION_A7_POSITIVE_EVIDENCE,
                                        legacy);
      }
      if (ef && eff && eff->eff_ports != SPEC_MAPPER_EVIDENCE_EFF_PORTS) {
         eff->viable = 0;
         eff->reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
      }
   }

   survivors = mapper_a7_survivor_count(detail);
   if (survivors == 0u) {
      detail->winner = MAP_RAW;
      detail->selection_reason = MAPPER_SELECTION_NO_VIABLE_RAW;
      detail->refined = legacy != MAP_RAW;
      return MAP_RAW;
   }
   /* Do not let special hardware hypotheses self-confirm.  When at least one
    * conventional structural topology remains viable, a special mapper must
    * have independent evidence for its family before it can participate in the
    * final comparison.  This removes pathological ties such as plain 2K vs CV,
    * plain 4K vs CV/FC, F6 vs evidence-free FC, and F8 vs WD triggered only by
    * ordinary TIA-mirror traffic.  A two-way container is likewise not
    * independently identifiable from an ordinary F8 image: two valid 4K
    * RESET vectors are common in real F8 banks.  Do not prune N-in-1
    * hypotheses in this special-hardware pass: 2IN1 must remain tied with F8
    * until real selector evidence resolves it, while strong >=4-way constituent
    * structure can establish itself later as positive container evidence. */
   if (survivors > 1u) {
      int have_baseline = 0;
      for (i = 0u; i < detail->hypothesis_count; ++i)
         if (h[i].viable && mapper_a7_is_baseline_topology(&h[i]))
            have_baseline = 1;
      if (have_baseline) {
         int removed_special = 0;
         for (i = 0u; i < detail->hypothesis_count; ++i)
            if (h[i].viable && !mapper_a7_is_baseline_topology(&h[i]) &&
                h[i].kind == MAPPER_HYPOTHESIS_CART &&
                !mapper_a7_has_family_evidence(&h[i])) {
               h[i].viable = 0;
               h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
               removed_special = 1;
            }
         survivors = mapper_a7_survivor_count(detail);
         if (removed_special && survivors == 1u) {
            mapper_hypothesis_t *only = mapper_a7_unique_survivor(detail);
            if (only && !mapper_a7_has_independent_positive_evidence(only) &&
                mapper_a7_has_rejected_detector_conflict(detail)) {
               detail->winner = MAP_RAW;
               detail->winner_kind = MAPPER_HYPOTHESIS_CART;
               detail->winner_games = 0u;
               detail->survived = 1u;
               detail->selection_reason = MAPPER_SELECTION_A7_CONFLICT_RAW;
               detail->refined = 1;
               return MAP_RAW;
            }
            return mapper_a7_finish_unique(detail,
               MAPPER_SELECTION_A7_BASELINE_TOPOLOGY, legacy);
         }
      }
   }

   if (survivors == 1u) {
      mapper_hypothesis_t *only = mapper_a7_unique_survivor(detail);
      /* A hard contradiction removes that mapper, but it does not magically
       * prove an otherwise evidence-free size fallback.  When an established
       * detector fingerprint conflicts with a weak lone survivor, preserve the
       * disagreement as RAW instead of manufacturing confidence. */
      if (only && !mapper_a7_has_independent_positive_evidence(only) &&
          mapper_a7_has_rejected_detector_conflict(detail)) {
         detail->winner = MAP_RAW;
         detail->winner_kind = MAPPER_HYPOTHESIS_CART;
         detail->winner_games = 0u;
         detail->survived = 1u;
         detail->selection_reason = MAPPER_SELECTION_A7_CONFLICT_RAW;
         detail->refined = 1;
         return MAP_RAW;
      }
      return mapper_a7_finish_unique(detail, MAPPER_SELECTION_SINGLE_VIABLE, legacy);
   }

   /* A complete FC transaction or WF8's value-dependent bidirectional
    * switched fetches distinguish these protocols from address-only F8. */
   for (i = 0u; i < detail->cart_hypothesis_count; ++i) {
      size_t j;
      if (!h[i].viable || !(h[i].fc_staged_commit || h[i].wf8_value_switches)) continue;
      for (j = 0u; j < detail->cart_hypothesis_count; ++j)
         if (j != i && h[j].viable && h[j].explicit_signature) break;
      if (j != detail->cart_hypothesis_count) continue;
      for (j = 0u; j < detail->hypothesis_count; ++j)
         if (j != i && h[j].viable) {
            h[j].viable = 0;
            h[j].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
         }
      return mapper_a7_finish_unique(detail, MAPPER_SELECTION_A7_POSITIVE_EVIDENCE,
                                     legacy);
   }

   /* The OMNI diagnostic's F4 fallback deliberately exercises a selector
    * when its address-island checks fail. Strong evidence for direct islands
    * can outweigh that path, but not an explicit layout or a switch that
    * demonstrably avoids a halt. Weaker traces must not override real
    * selector, cartridge-RAM, or independently executable container evidence. */
   for (i = 0u; i < detail->cart_hypothesis_count; ++i) {
      size_t j;
      if (!h[i].viable || !h[i].omni.rank) continue;
      for (j = 0u; j < detail->hypothesis_count; ++j) {
         if (i == j || !h[j].viable) continue;
         if (h[j].explicit_signature || h[j].state_space_switch_saves ||
             mapper_a7_strong_protocol_signature(&h[j]) ||
             (h[i].omni.rank == 1u && (mapper_a7_specific_semantics(&h[j]) ||
              mapper_a7_cart_ram_semantics(&h[j]) || mapper_a7_strong_nin1_structure(&h[j])))) break;
      }
      if (j != detail->hypothesis_count) {
         h[i].viable = 0;
         h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
         continue;
      }
      for (j = 0u; j < detail->hypothesis_count; ++j)
         if (i != j && h[j].viable) {
            h[j].viable = 0;
            h[j].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
         }
      return mapper_a7_finish_unique(detail, MAPPER_SELECTION_A7_POSITIVE_EVIDENCE, legacy);
   }
   survivors = mapper_a7_survivor_count(detail);

   /* A distinctive multi-access protocol signature is independent evidence,
    * unlike a candidate model reinterpreting a single overlapping hotspot. */
   any = 0;
   for (i = 0u; i < detail->hypothesis_count; ++i)
      if (h[i].viable && mapper_a7_strong_protocol_signature(&h[i])) any = 1;
   if (any) {
      for (i = 0u; i < detail->hypothesis_count; ++i)
         if (h[i].viable && !mapper_a7_strong_protocol_signature(&h[i])) {
            h[i].viable = 0;
            h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SIGNATURE;
         }
      survivors = mapper_a7_survivor_count(detail);
      if (survivors == 1u)
         return mapper_a7_finish_unique(detail, MAPPER_SELECTION_A7_DETECTOR_PRIOR,
                                        legacy);
   }

   /* A switch that makes a coherent non-HLT continuation possible is the
    * strongest execution-local discriminator we currently have. */
   any = 0;
   for (i = 0u; i < detail->hypothesis_count; ++i)
      if (h[i].viable && h[i].state_space_switch_saves != 0u) any = 1;
   if (any) {
      for (i = 0u; i < detail->hypothesis_count; ++i)
         if (h[i].viable && h[i].state_space_switch_saves == 0u) {
            h[i].viable = 0;
            h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
         }
      survivors = mapper_a7_survivor_count(detail);
      if (survivors == 1u)
         return mapper_a7_finish_unique(detail, MAPPER_SELECTION_A7_POSITIVE_EVIDENCE,
                                        legacy);
   }

   /* Narrow mapper selectors and selectors executed from proven generated RAM
    * are semantic evidence.  Broad partial-address decoders are deliberately
    * excluded from the "specific" bit so ordinary bus traffic cannot prove
    * its own mapper model. */
   any = 0;
   for (i = 0u; i < detail->hypothesis_count; ++i)
      if (h[i].viable && mapper_a7_specific_semantics(&h[i])) any = 1;
   if (any) {
      for (i = 0u; i < detail->hypothesis_count; ++i)
         if (h[i].viable && !mapper_a7_specific_semantics(&h[i])) {
            h[i].viable = 0;
            h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
         }
      survivors = mapper_a7_survivor_count(detail);
      if (survivors == 1u)
         return mapper_a7_finish_unique(detail, MAPPER_SELECTION_A7_POSITIVE_EVIDENCE,
                                        legacy);
   }

   /* Direction-correct cartridge-RAM traffic is positive hardware evidence.
    * It is considered only after distinctive selector semantics, because some
    * broad mapper models can otherwise reinterpret ordinary cartridge-space
    * accesses as RAM. */
   any = 0;
   for (i = 0u; i < detail->hypothesis_count; ++i)
      if (h[i].viable && mapper_a7_cart_ram_semantics(&h[i])) any = 1;
   if (any) {
      for (i = 0u; i < detail->hypothesis_count; ++i)
         if (h[i].viable && !mapper_a7_cart_ram_semantics(&h[i])) {
            h[i].viable = 0;
            h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
         }
      survivors = mapper_a7_survivor_count(detail);
      if (survivors == 1u)
         return mapper_a7_finish_unique(detail, MAPPER_SELECTION_A7_POSITIVE_EVIDENCE,
                                        legacy);
   }

   /* An exact VCSC tail signature is explicit format metadata, not a detector
    * heuristic.  Once stronger execution-local selector/RAM evidence has tied,
    * honor that declaration before A6 coverage: coverage is unioned across legal
    * startup states, so an F8/F4 model can otherwise appear complete solely by
    * exploring mutually exclusive power-on latch values and outvote the mapper
    * that the linker explicitly declared. */
   {
      size_t signed_count = 0u;
      for (i = 0u; i < detail->hypothesis_count; ++i)
         if (h[i].viable && h[i].explicit_signature) ++signed_count;
      if (signed_count != 0u) {
         for (i = 0u; i < detail->hypothesis_count; ++i)
            if (h[i].viable && !h[i].explicit_signature) {
               h[i].viable = 0;
               h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SIGNATURE;
            }
         survivors = mapper_a7_survivor_count(detail);
         if (survivors == 1u)
            return mapper_a7_finish_unique(detail, MAPPER_SELECTION_EXPLICIT_SIGNATURE,
                                           legacy);
      }
   }

   /* Prefer these I/O patterns after stronger selector evidence and exact
    * declarations. A tie is not a reason to choose a mapper or eliminate F8. */
   {
      size_t best = detail->hypothesis_count;
      unsigned best_rank = 0u;
      for (i = 0u; i < detail->cart_hypothesis_count; ++i) if (h[i].viable) {
         unsigned rank = h[i].cv_write_port || h[i].wd_mirrors_and_ram || h[i].e0_fetch_windows != 0u ||
                         h[i].fe_stack_call || h[i].e7_rom_and_ram ||
                         h[i].threef_rom_protocol || h[i].threee_ram_protocol ||
                         mapper_a7_canonical_selector_pair(&h[i])
            ? 1u : h[i].ua_evidence;
         if (rank > best_rank) {
            best = i;
            best_rank = rank;
         } else if (rank != 0u && rank == best_rank) {
            best = detail->hypothesis_count;
         }
      }
      if (best < detail->hypothesis_count) {
         for (i = 0u; i < detail->hypothesis_count; ++i)
            if (i != best && h[i].viable) {
               h[i].viable = 0;
               h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
            }
         return mapper_a7_finish_unique(detail, MAPPER_SELECTION_A7_POSITIVE_EVIDENCE,
                                        legacy);
      }
   }

   /* Four or more independently executable constituents are positive container
    * structure, not merely another hypothetical decoder.  Prefer the finest
    * strong N-in-1 topology after mapper-specific selector/RAM/signature
    * evidence has had its chance to decide.  Deliberately exclude 2IN1 here:
    * two valid 4K halves are too easily indistinguishable from ordinary F8
    * banks without real F8 hotspot evidence. */
   if (survivors > 1u) {
      unsigned strongest_games = 0u;
      size_t strongest_count = 0u;
      for (i = 0u; i < detail->hypothesis_count; ++i)
         if (h[i].viable && mapper_a7_strong_nin1_structure(&h[i])) {
            if (h[i].games > strongest_games) {
               strongest_games = h[i].games;
               strongest_count = 1u;
            }
            else if (h[i].games == strongest_games) ++strongest_count;
         }
      if (strongest_games >= 4u && strongest_count == 1u) {
         for (i = 0u; i < detail->hypothesis_count; ++i)
            if (h[i].viable &&
                !(h[i].kind == MAPPER_HYPOTHESIS_NIN1 &&
                  h[i].games == strongest_games &&
                  mapper_a7_strong_nin1_structure(&h[i]))) {
               h[i].viable = 0;
               h[i].reject_reason = MAPPER_REJECT_A7_STRONGER_CONTAINER;
            }
         return mapper_a7_finish_unique(detail, MAPPER_SELECTION_A7_NIN1_STRUCTURE, legacy);
      }
   }

   /* A6 completeness is a whole-image discriminator: if at least one remaining
    * model explains every meaningful bank/constituent, incomplete models no
    * longer get to survive merely because one RESET path looked plausible. */
   any = 0;
   for (i = 0u; i < detail->hypothesis_count; ++i)
      if (h[i].viable && mapper_a7_credible_complete_coverage(&h[i])) any = 1;
   if (any) {
      for (i = 0u; i < detail->hypothesis_count; ++i)
         if (h[i].viable && !mapper_a7_credible_complete_coverage(&h[i])) {
            h[i].viable = 0;
            h[i].reject_reason = MAPPER_REJECT_A7_BANK_INCOMPLETE;
         }
      survivors = mapper_a7_survivor_count(detail);
      if (survivors == 1u)
         return mapper_a7_finish_unique(detail, MAPPER_SELECTION_A7_POSITIVE_EVIDENCE,
                                        legacy);
   }

   /* Reset quality is comparable only when the remaining hypotheses expose the
    * same number of legal startup states.  This avoids declaring a one-state
    * mapper superior merely because an unrelated mapper has several legal
    * power-on latch states to test. */
   if (survivors > 1u) {
      size_t startup_states = 0u;
      int comparable = 1;
      int have_clean = 0;
      for (i = 0u; i < detail->hypothesis_count; ++i) if (h[i].viable) {
         if (startup_states == 0u) startup_states = h[i].state_space_startup_states;
         else if (startup_states != h[i].state_space_startup_states) comparable = 0;
         if (mapper_a7_clean_reset(&h[i])) have_clean = 1;
      }
      if (comparable && have_clean) {
         for (i = 0u; i < detail->hypothesis_count; ++i)
            if (h[i].viable && !mapper_a7_clean_reset(&h[i])) {
               h[i].viable = 0;
               h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SEMANTIC;
            }
         survivors = mapper_a7_survivor_count(detail);
         if (survivors == 1u)
            return mapper_a7_finish_unique(detail, MAPPER_SELECTION_A7_POSITIVE_EVIDENCE,
                                           legacy);
      }
   }

   /* Established detector signatures are migration priors, not execution
    * prerequisites.  Unlike explicit VCSC tail metadata above, they get a vote
    * only after execution/completeness evidence has failed to decide. */
   {
      size_t signed_count = 0u;
      int legacy_signed = 0;
      for (i = 0u; i < detail->hypothesis_count; ++i)
         if (h[i].viable && h[i].detector_signature) {
            ++signed_count;
            if (h[i].kind == MAPPER_HYPOTHESIS_CART && h[i].mapper == legacy)
               legacy_signed = 1;
         }
      if (signed_count != 0u) {
         for (i = 0u; i < detail->hypothesis_count; ++i)
            if (h[i].viable && !h[i].detector_signature) {
               h[i].viable = 0;
               h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SIGNATURE;
            }
         survivors = mapper_a7_survivor_count(detail);
         if (survivors == 1u)
            return mapper_a7_finish_unique(detail, MAPPER_SELECTION_A7_DETECTOR_PRIOR,
                                           legacy);
         /* Some established detectors deliberately have overlapping byte
          * signatures (notably E0/E7).  Preserve that detector's published
          * precedence only as a final static prior, never as a size default. */
         if (legacy_signed) {
            for (i = 0u; i < detail->hypothesis_count; ++i)
               if (h[i].viable &&
                   !(h[i].kind == MAPPER_HYPOTHESIS_CART && h[i].mapper == legacy)) {
                  h[i].viable = 0;
                  h[i].reject_reason = MAPPER_REJECT_A7_WEAKER_SIGNATURE;
               }
            return mapper_a7_finish_unique(detail, MAPPER_SELECTION_A7_DETECTOR_PRIOR,
                                           legacy);
         }
      }
   }

   /* A one-bank FC model and plain 4K are observationally identical when no
    * FC selector/RAM behavior was reached.  Mapper identity remains unknown,
    * but normal 4K code presentation is conservative because both hypotheses
    * map every observed fetch/data byte identically.  Do not throw that useful
    * presentation away merely to spell the identity tie as RAW. */
   if (survivors == 2u) {
      mapper_hypothesis_t *plain = NULL, *fc = NULL;
      for (i = 0u; i < detail->hypothesis_count; ++i) if (h[i].viable) {
         if (h[i].kind == MAPPER_HYPOTHESIS_CART && h[i].mapper == MAP_4K)
            plain = &h[i];
         else if (h[i].kind == MAPPER_HYPOTHESIS_CART && h[i].mapper == MAP_FC &&
                  h[i].bank_count == 1u)
            fc = &h[i];
      }
      if (plain && fc && fc->state_space_specific_selectors == 0u &&
          fc->generated_mapper_selectors == 0u &&
          fc->state_space_cart_ram_accesses == 0u) {
         detail->winner = MAP_4K;
         detail->winner_kind = MAPPER_HYPOTHESIS_CART;
         detail->winner_games = 0u;
         detail->survived = 2u;
         detail->selection_reason = MAPPER_SELECTION_A7_EQUIVALENT_PRESENTATION;
         detail->refined = legacy != MAP_4K;
         return MAP_4K;
      }
   }

   /* No principled discriminator remains.  Keep every tied hypothesis visible
    * in the header, but render exact bytes under RAW so neither the old size
    * default nor a self-confirming model can masquerade as a conclusion. */
   detail->survived = mapper_a7_survivor_count(detail);
   detail->winner = MAP_RAW;
   detail->winner_kind = MAPPER_HYPOTHESIS_CART;
   detail->winner_games = 0u;
   detail->selection_reason = MAPPER_SELECTION_A7_AMBIGUOUS_RAW;
   detail->refined = 1;
   return MAP_RAW;
}

static void apply_superchip_window_semantics(analysis_t *a)
{
   size_t bi;
   if (!superchip_active(a)) return;
   for (bi = 0; bi < a->bank_count; ++bi) {
      bank_t *b = &a->banks[bi];
      size_t off;
      size_t end = b->size < 0x100u ? b->size : 0x100u;
      for (off = 0; off < end; ++off) {
         b->roles[off] = 0;
         b->inst_len[off] = 0;
         b->inst_opcode[off] = 0;
         b->graphics[off] = 0;
         b->graphics_sink[off] = 0u;
         b->composite_strips[off] = 0u;
         b->composite_height[off] = 0u;
         b->composite_reverse_rows[off] = 0u;
         b->sprite_height[off] = 0u;
         b->force_raw[off] = 0;
      }
   }
}

static int instruction_can_emit(const bank_t *b, size_t off)
{
   unsigned len;
   size_t i;
   if (!(b->roles[off] & ROLE_CODE_START)) return 0;
   if (b->force_raw[off]) return 0;
   len = b->inst_len[off];
   if (len == 0 || off + len > b->size) return 0;

   /*
    * A reachable entry inside this instruction means the outer spelling cannot
    * own those operand bytes in source.  Emit the bytes before the inner entry
    * raw and let the inner instruction become the primary source spelling.
    * This naturally represents BIT-skip and other overlapping streams without
    * special-casing opcode $2c.
    */
   for (i = off + 1u; i < off + len; ++i)
      if (b->roles[i] & ROLE_CODE_START) return 0;
   return 1;
}


static int emitted_instruction_owns_byte(const bank_t *b, size_t off)
{
   size_t i;
   size_t begin = off >= 2u ? off - 2u : 0u;
   for (i = begin; i < off; ++i) {
      unsigned len;
      if (!instruction_can_emit(b, i)) continue;
      len = b->inst_len[i];
      if (i + len > off) return 1;
   }
   return 0;
}

static int emitted_container_start(const bank_t *b, size_t off, size_t *start)
{
   size_t i;
   size_t begin = off >= 2u ? off - 2u : 0u;
   for (i = begin; i < off; ++i) {
      unsigned len;
      if (!instruction_can_emit(b, i)) continue;
      len = b->inst_len[i];
      if (i + len > off) {
         *start = i;
         return 1;
      }
   }

   /* The three cartridge vectors are normally emitted as two-byte .word
    * containers.  A vector can legally point at the high byte of another
    * vector (or even its own high byte), so that interior address cannot own
    * a standalone source label while the .word spelling is in use.  Treat it
    * exactly like an instruction operand: promote the label to the emitted
    * container and reference it as label + 1.
    *
    * Do NOT do that when either vector byte is established executable code.
    * Real cartridges can deliberately execute bytes in the vector table
    * (Stellar Track uses the NMI bytes as LSR A / RTS and JSRs the high byte).
    * In that case emit the executable spelling instead of an indivisible
    * .word, so every real instruction entry can own its source label. */
   if (b->size >= 6u) {
      size_t base = b->size - 6u;
      if (off >= base && off < b->size && ((off - base) & 1u)) {
         size_t low = off - 1u;
         if (!emitted_instruction_owns_byte(b, low) &&
             !(b->roles[low] & ROLE_CODE_START) &&
             !(b->roles[off] & ROLE_CODE_START)) {
            *start = low;
            return 1;
         }
      }
   }
   return 0;
}

static void promote_interior_reference_labels(analysis_t *a)
{
   size_t bi;
   for (bi = 0; bi < a->bank_count; ++bi) {
      bank_t *b = &a->banks[bi];
      size_t off;
      for (off = 0; off < b->size; ++off) {
         size_t start;
         if ((b->roles[off] & ROLE_LABEL) &&
             emitted_container_start(b, off, &start))
            b->roles[start] |= ROLE_LABEL;
      }
   }
}

static void print_label_name(FILE *fp, const analysis_t *a, size_t bi, size_t off)
{
   const bank_t *b = &a->banks[bi];
   uint16_t addr = (uint16_t)(b->origin + (uint16_t)off);
   if (a->bank_count == 1u)
      fprintf(fp, "L_%04X", addr);
   else
      fprintf(fp, "B%zu_%04X", bi, addr);
}


static void print_exact_cart_reference(FILE *fp, const analysis_t *a,
                                       size_t bi, size_t toff)
{
   const bank_t *b = &a->banks[bi];
   size_t start;
   if (emitted_container_start(b, toff, &start)) {
      print_label_name(fp, a, bi, start);
      fprintf(fp, " + %zu", toff - start);
   }
   else {
      print_label_name(fp, a, bi, toff);
   }
}

static int raw_opcode_mnemonic(const char *mnemonic)
{
   return mnemonic[0] == 'o' && mnemonic[1] == 'p' &&
          isxdigit((unsigned char)mnemonic[2]) &&
          isxdigit((unsigned char)mnemonic[3]) && mnemonic[4] == '\0';
}

static const char *mode_suffix(uint8_t opcode, address_mode_t mode,
                               uint16_t operand)
{
   int raw = raw_opcode_mnemonic(opcode_mnemonics[opcode]);
   switch (mode) {
   /* Ordinary mnemonics relax naturally to zero page when the resolved operand
      fits.  Raw opXX spellings are intentionally different: vcsc-as requires
      an explicit suffix for ambiguous raw-opcode operand shapes. */
   case AM_ZERO_PAGE: return raw ? ".z" : "";
   case AM_ZERO_PAGE_X: return raw ? ".zx" : "";
   case AM_ZERO_PAGE_Y: return raw ? ".zy" : "";
   /* Preserve an originally wide encoding when its value could otherwise relax
      to zero page.  Values above $ff already select the wide form unambiguously. */
   case AM_ABSOLUTE: return raw || operand <= 0xffu ? ".a" : "";
   case AM_ABSOLUTE_X: return raw || operand <= 0xffu ? ".ax" : "";
   case AM_ABSOLUTE_Y: return raw || operand <= 0xffu ? ".ay" : "";
   case AM_INDIRECT: return ".i";
   case AM_INDEXED_INDIRECT: return ".ix";
   case AM_INDIRECT_INDEXED: return ".iy";
   default: return "";
   }
}



typedef struct {
   const char *name;
   uint16_t canonical;
   int mirrored;
} hw_symbol_t;

static unsigned opcode_memory_access(uint8_t opcode)
{
   if (opcode_is_write_only(opcode)) return ACCESS_WRITE;
   switch (opcode) {
   /* Official read-modify-write families. */
   case 0x06: case 0x0e: case 0x16: case 0x1e:
   case 0x26: case 0x2e: case 0x36: case 0x3e:
   case 0x46: case 0x4e: case 0x56: case 0x5e:
   case 0x66: case 0x6e: case 0x76: case 0x7e:
   case 0xc6: case 0xce: case 0xd6: case 0xde:
   case 0xe6: case 0xee: case 0xf6: case 0xfe:
   /* Common unofficial RMW composite families. */
   case 0x03: case 0x07: case 0x0f: case 0x13: case 0x17: case 0x1b: case 0x1f:
   case 0x23: case 0x27: case 0x2f: case 0x33: case 0x37: case 0x3b: case 0x3f:
   case 0x43: case 0x47: case 0x4f: case 0x53: case 0x57: case 0x5b: case 0x5f:
   case 0x63: case 0x67: case 0x6f: case 0x73: case 0x77: case 0x7b: case 0x7f:
   case 0xc3: case 0xc7: case 0xcf: case 0xd3: case 0xd7: case 0xdb: case 0xdf:
   case 0xe3: case 0xe7: case 0xef: case 0xf3: case 0xf7: case 0xfb: case 0xff:
      return ACCESS_READ | ACCESS_WRITE;
   default:
      return ACCESS_READ;
   }
}

static int tia_write_symbol(unsigned reg, const char **name)
{
   static const char *const names[0x2d] = {
      "VSYNC","VBLANK","WSYNC","RSYNC","NUSIZ0","NUSIZ1","COLUP0","COLUP1",
      "COLUPF","COLUBK","CTRLPF","REFP0","REFP1","PF0","PF1","PF2",
      "RESP0","RESP1","RESM0","RESM1","RESBL","AUDC0","AUDC1","AUDF0",
      "AUDF1","AUDV0","AUDV1","GRP0","GRP1","ENAM0","ENAM1","ENABL",
      "HMP0","HMP1","HMM0","HMM1","HMBL","VDELP0","VDELP1","VDELBL",
      "RESMP0","RESMP1","HMOVE","HMCLR","CXCLR"
   };
   if (reg > 0x2cu) return 0;
   *name = names[reg];
   return 1;
}

static int tia_read_symbol(unsigned reg, const char **name)
{
   static const char *const names[14] = {
      "CXM0P","CXM1P","CXP0FB","CXP1FB","CXM0FB","CXM1FB","CXBLPF",
      "CXPPMM","INPT0","INPT1","INPT2","INPT3","INPT4","INPT5"
   };
   if (reg < 0x30u || reg > 0x3du) return 0;
   *name = names[reg - 0x30u];
   return 1;
}

static int riot_symbol(uint16_t bus, unsigned access, const char **name,
                       uint16_t *canonical)
{
   unsigned reg;
   if ((bus & 0x0280u) != 0x0280u) return 0;
   reg = bus & 0x001fu;

   if (access == ACCESS_READ) {
      if ((reg & 0x04u) == 0u) {
         switch (reg & 0x03u) {
         case 0: *name="SWCHA";  *canonical=0x0280u; return 1;
         case 1: *name="SWACNT"; *canonical=0x0281u; return 1;
         case 2: *name="SWCHB";  *canonical=0x0282u; return 1;
         case 3: *name="SWBCNT"; *canonical=0x0283u; return 1;
         }
      }
      if ((reg & 0x01u) == 0u) {
         *name="INTIM"; *canonical=0x0284u; return 1;
      }
      *name="TIMINT"; *canonical=0x0285u; return 1;
   }

   if (access == ACCESS_WRITE) {
      if ((reg & 0x04u) == 0u) {
         switch (reg & 0x03u) {
         case 0: *name="SWCHA";  *canonical=0x0280u; return 1;
         case 1: *name="SWACNT"; *canonical=0x0281u; return 1;
         case 2: *name="SWCHB";  *canonical=0x0282u; return 1;
         case 3: *name="SWBCNT"; *canonical=0x0283u; return 1;
         }
      }
      if (reg & 0x10u) {
         switch (reg & 0x03u) {
         case 0: *name="TIM1T";  *canonical=0x0294u; return 1;
         case 1: *name="TIM8T";  *canonical=0x0295u; return 1;
         case 2: *name="TIM64T"; *canonical=0x0296u; return 1;
         case 3: *name="T1024T"; *canonical=0x0297u; return 1;
         }
      }
      /* $284-$287 and mirrors are valid PA7 edge-control writes, but VCSC has
       * no canonical public symbol names for those controls. */
      return 0;
   }
   return 0;
}

static int hardware_symbol(uint8_t opcode, address_mode_t mode,
                           uint16_t operand, hw_symbol_t *out)
{
   unsigned access;
   uint16_t bus;
   const char *name = NULL;
   uint16_t canonical = 0;

   if (mode != AM_ZERO_PAGE && mode != AM_ABSOLUTE) return 0;
   if (instruction_flow(opcode) == FLOW_JSR ||
       instruction_flow(opcode) == FLOW_JMP_ABSOLUTE ||
       instruction_flow(opcode) == FLOW_JMP_INDIRECT)
      return 0;
   access = opcode_memory_access(opcode);
   if (access == (ACCESS_READ | ACCESS_WRITE))
      return 0;
   bus = (uint16_t)(operand & 0x1fffu);
   if (bus & 0x1000u) return 0;

   if ((bus & 0x0080u) == 0) {
      unsigned reg = bus & 0x003fu;
      if (access == ACCESS_WRITE) {
         if (!tia_write_symbol(reg, &name)) return 0;
         canonical = (uint16_t)reg;
      }
      else if (access == ACCESS_READ) {
         if (!tia_read_symbol(reg, &name)) return 0;
         canonical = (uint16_t)reg;
      }
      else {
         /* TIA read-modify-write semantics are not represented by one honest
          * canonical symbol because read and write register meanings differ. */
         return 0;
      }
   }
   else {
      if (!riot_symbol(bus, access, &name, &canonical)) return 0;
   }

   out->name = name;
   out->canonical = canonical;
   out->mirrored = operand != canonical;
   return 1;
}

static void emit_hardware_rmw_comment(FILE *fp, uint8_t opcode,
                                      address_mode_t mode, uint16_t operand)
{
   unsigned access = opcode_memory_access(opcode);
   uint16_t bus;
   if (access != (ACCESS_READ | ACCESS_WRITE) ||
       (mode != AM_ZERO_PAGE && mode != AM_ABSOLUTE))
      return;
   bus = (uint16_t)(operand & 0x1fffu);
   if (bus & 0x1000u) return;

   if ((bus & 0x0080u) == 0) {
      unsigned reg = bus & 0x003fu;
      const char *read_name = NULL;
      const char *write_name = NULL;
      int have_read = tia_read_symbol(reg, &read_name);
      int have_write = tia_write_symbol(reg, &write_name);
      if (!have_read && !have_write) return;
      fputs("    ; TIA read-modify-write: ", fp);
      if (have_read) fprintf(fp, "reads %s ($%04X)", read_name, reg);
      else fprintf(fp, "read side $%04X has no canonical readable register", reg);
      fputs(", ", fp);
      if (have_write) fprintf(fp, "writes %s ($%04X)", write_name, reg);
      else fprintf(fp, "write side $%04X has no canonical writable register", reg);
      if (operand != reg) fprintf(fp, "; mirrored operand $%04X", operand);
      return;
   }
   else {
      const char *read_name = NULL;
      const char *write_name = NULL;
      uint16_t read_canon = 0, write_canon = 0;
      int have_read = riot_symbol(bus, ACCESS_READ, &read_name, &read_canon);
      int have_write = riot_symbol(bus, ACCESS_WRITE, &write_name, &write_canon);
      if (!have_read && !have_write) return;
      fputs("    ; RIOT read-modify-write: ", fp);
      if (have_read) fprintf(fp, "reads %s ($%04X)", read_name, read_canon);
      else fputs("read side has no canonical register", fp);
      fputs(", ", fp);
      if (have_write) fprintf(fp, "writes %s ($%04X)", write_name, write_canon);
      else fputs("write side has no canonical register", fp);
      if ((have_read && operand != read_canon) ||
          (have_write && operand != write_canon))
         fprintf(fp, "; mirrored operand $%04X", operand);
   }
}

static void emit_hw_operand(FILE *fp, const hw_symbol_t *sym, uint16_t operand)
{
   if (!sym->mirrored) {
      fputs(sym->name, fp);
   }
   else {
      uint16_t delta = (uint16_t)(operand - sym->canonical);
      if (delta <= 0xffu)
         fprintf(fp, "%s + $%02X", sym->name, delta);
      else
         fprintf(fp, "%s + $%04X", sym->name, delta);
   }
}

/* Presentation may name the literal base operand of an indexed access without
 * claiming that the unknown runtime index selects one fixed hardware register.
 * Keep this separate from hardware_symbol(), which is also used by analysis. */
static int presentation_hardware_symbol(uint8_t opcode, address_mode_t mode,
                                        uint16_t operand, hw_symbol_t *out)
{
   uint16_t bus, lane;
   unsigned reg;
   const char *name = NULL;

   if (hardware_symbol(opcode, mode, operand, out)) return 1;
   if (opcode_memory_access(opcode) != ACCESS_WRITE) return 0;
   if (mode != AM_ZERO_PAGE_X && mode != AM_ZERO_PAGE_Y &&
       mode != AM_ABSOLUTE_X && mode != AM_ABSOLUTE_Y)
      return 0;

   bus = (uint16_t)(operand & 0x1fffu);
   if ((bus & 0x1080u) != 0u) return 0;
   lane = bus & 0x007fu;
   if (lane < 0x40u || lane > 0x6cu) return 0;
   reg = lane - 0x40u;
   if (!tia_write_symbol(reg, &name)) return 0;

   out->name = name;
   out->canonical = (uint16_t)reg;
   out->mirrored = operand != out->canonical;
   return 1;
}

static int analysis_uses_hardware_symbols(const analysis_t *a)
{
   size_t bi;
   for (bi = 0; bi < a->bank_count; ++bi) {
      const bank_t *b = &a->banks[bi];
      size_t off;
      for (off = 0; off < b->size; ++off) {
         uint8_t opcode;
         address_mode_t mode;
         uint16_t operand;
         hw_symbol_t sym;
         if (!instruction_can_emit(b, off)) continue;
         opcode = b->inst_opcode[off];
         mode = (address_mode_t)opcode_modes[opcode];
         if (b->inst_len[off] < 2u) continue;
         operand = a->rom[b->file_offset + off + 1u];
         if (b->inst_len[off] >= 3u)
            operand |= (uint16_t)a->rom[b->file_offset + off + 2u] << 8;
         if (presentation_hardware_symbol(opcode, mode, operand, &sym)) return 1;
      }
   }
   return 0;
}

#define GRAPHICS_TAINT_A 0x01u
#define GRAPHICS_TAINT_X 0x02u
#define GRAPHICS_TAINT_Y 0x04u
#define GRAPHICS_DEPENDENCY_STEPS 8u
#define GRAPHICS_COMPOSITE_DEPENDENCY_STEPS 20u

#define COLOR_SINK_COLUP0 0x01u
#define COLOR_SINK_COLUP1 0x02u
#define COLOR_SINK_OTHER  0x04u

/* Presentation-only table recovery does not carry a mapper configuration for
 * every merged instruction site.  Never let that lack of state turn a RAM or
 * coprocessor overlay into apparent ROM graphics.  Returning false here may
 * lose an optional annotation; returning true for an overlay would invent a
 * source that the 6507 cannot actually read as ROM.
 *
 * Context-sensitive mappers are therefore conservative in windows that can be
 * RAM in any legal configuration.  The execution/provenance engine can still
 * recover graphics there when a concrete mapper state proves a ROM source. */
static int graphics_definite_rom_offset(const analysis_t *a, const bank_t *b,
                                        uint16_t address, size_t *off)
{
   uint16_t bus = (uint16_t)(address & 0x1fffu);
   split_ram_layout_t ram;
   if (!cart_target_offset(b, address, off)) return 0;
   if (a->mapper == MAP_AR) return 0;
   if (superchip_active(a) && bus >= 0x1000u && bus <= 0x10ffu) return 0;
   if (native_split_ram_layout(a, &ram) && split_ram_port_contains(&ram, address))
      return 0;
   if (dpc_register_address(a, address)) return 0;
   if (a->mapper == MAP_E7 && bus < 0x1a00u) return 0;
   if (mapper_has_threee_lower_ram(a->mapper) && bus < 0x1800u) return 0;
   if (a->mapper == MAP_GL) return 0;
   if (a->mapper == MAP_CM && bus >= 0x1800u) return 0;
   return 1;
}

static unsigned graphics_store_source(const analysis_t *a, size_t bi,
                                      size_t off, unsigned *sink_kind)
{
   const bank_t *b = &a->banks[bi];
   uint8_t opcode;
   address_mode_t mode;
   uint16_t operand;
   hw_symbol_t hw;
   const char *mnemonic;
   unsigned source;
   if (sink_kind) *sink_kind = 0u;
   if (off >= b->size || !(b->roles[off] & ROLE_CODE_START)) return 0;
   opcode = b->inst_opcode[off];
   mnemonic = opcode_mnemonics[opcode];
   if (strcmp(mnemonic, "STA") == 0) source = GRAPHICS_TAINT_A;
   else if (strcmp(mnemonic, "STX") == 0) source = GRAPHICS_TAINT_X;
   else if (strcmp(mnemonic, "STY") == 0) source = GRAPHICS_TAINT_Y;
   else return 0;
   mode = (address_mode_t)opcode_modes[opcode];
   operand = b->inst_len[off] >= 2u ? a->rom[b->file_offset + off + 1u] : 0u;
   if (b->inst_len[off] >= 3u)
      operand |= (uint16_t)a->rom[b->file_offset + off + 2u] << 8;
   if (!hardware_symbol(opcode, mode, operand, &hw)) return 0;
   if (strcmp(hw.name, "GRP0") == 0) {
      if (sink_kind) *sink_kind = GRAPHICS_SINK_GRP0;
      return source;
   }
   if (strcmp(hw.name, "GRP1") == 0) {
      if (sink_kind) *sink_kind = GRAPHICS_SINK_GRP1;
      return source;
   }
   if (strcmp(hw.name, "PF0") == 0) {
      if (sink_kind) *sink_kind = GRAPHICS_SINK_PF0;
      return source;
   }
   if (strcmp(hw.name, "PF1") == 0) {
      if (sink_kind) *sink_kind = GRAPHICS_SINK_PF1;
      return source;
   }
   if (strcmp(hw.name, "PF2") == 0) {
      if (sink_kind) *sink_kind = GRAPHICS_SINK_PF2;
      return source;
   }
   return 0;
}

static unsigned graphics_load_destination(uint8_t opcode, address_mode_t mode)
{
   const char *mnemonic = opcode_mnemonics[opcode];
   if (strcmp(mnemonic, "LDA") == 0) {
      if (mode == AM_ABSOLUTE || mode == AM_ABSOLUTE_X ||
          mode == AM_ABSOLUTE_Y || mode == AM_INDEXED_INDIRECT ||
          mode == AM_INDIRECT_INDEXED)
         return GRAPHICS_TAINT_A;
   }
   else if (strcmp(mnemonic, "LDX") == 0) {
      if (mode == AM_ABSOLUTE || mode == AM_ABSOLUTE_Y)
         return GRAPHICS_TAINT_X;
   }
   else if (strcmp(mnemonic, "LDY") == 0) {
      if (mode == AM_ABSOLUTE || mode == AM_ABSOLUTE_X)
         return GRAPHICS_TAINT_Y;
   }
   return 0;
}

/* Advance a tiny dependency state used only for graphics provenance.  A source
 * byte stays graphics evidence through deterministic register transfers and
 * simple ALU/shift transforms because the eventual TIA byte still depends on
 * that source.  Loads/PLA overwrite their destination dependency.  Unknown
 * raw opcodes terminate provenance rather than guessing. */
static int advance_graphics_taint(uint8_t opcode, address_mode_t mode,
                                  unsigned *taint)
{
   const char *mnemonic = opcode_mnemonics[opcode];
   unsigned t = *taint;
   if (strncmp(mnemonic, "op", 2) == 0) return 0;

   if (strcmp(mnemonic, "LDA") == 0 || strcmp(mnemonic, "PLA") == 0)
      t &= ~GRAPHICS_TAINT_A;
   else if (strcmp(mnemonic, "LDX") == 0 || strcmp(mnemonic, "TSX") == 0)
      t &= ~GRAPHICS_TAINT_X;
   else if (strcmp(mnemonic, "LDY") == 0)
      t &= ~GRAPHICS_TAINT_Y;
   else if (strcmp(mnemonic, "TAX") == 0)
      t = (t & ~GRAPHICS_TAINT_X) |
          ((t & GRAPHICS_TAINT_A) ? GRAPHICS_TAINT_X : 0u);
   else if (strcmp(mnemonic, "TAY") == 0)
      t = (t & ~GRAPHICS_TAINT_Y) |
          ((t & GRAPHICS_TAINT_A) ? GRAPHICS_TAINT_Y : 0u);
   else if (strcmp(mnemonic, "TXA") == 0)
      t = (t & ~GRAPHICS_TAINT_A) |
          ((t & GRAPHICS_TAINT_X) ? GRAPHICS_TAINT_A : 0u);
   else if (strcmp(mnemonic, "TYA") == 0)
      t = (t & ~GRAPHICS_TAINT_A) |
          ((t & GRAPHICS_TAINT_Y) ? GRAPHICS_TAINT_A : 0u);
   else if ((strcmp(mnemonic, "ASL") == 0 || strcmp(mnemonic, "LSR") == 0 ||
             strcmp(mnemonic, "ROL") == 0 || strcmp(mnemonic, "ROR") == 0) &&
            mode != AM_ACCUMULATOR) {
      /* Memory shifts do not affect A/X/Y dependencies. */
   }
   /* ADC/SBC/AND/ORA/EOR and accumulator shifts transform A in place, so an
    * existing A dependency remains.  INX/DEX/INY/DEY likewise transform their
    * register in place.  Stores, compares, BIT, flag operations, and stack
    * pushes do not destroy register provenance. */
   *taint = t;
   return 1;
}

static unsigned load_feeds_graphics_store_steps(const analysis_t *a, size_t bi,
                                                size_t off, unsigned initial_taint,
                                                unsigned max_steps)
{
   const bank_t *b = &a->banks[bi];
   size_t p = off;
   unsigned steps;
   unsigned taint = initial_taint;
   unsigned sinks = 0u;
   int staged_valid = 0;
   uint8_t staged_address = 0u;
   unsigned staged_taint = 0u;
   for (steps = 0; steps < max_steps; ++steps) {
      unsigned len;
      uint8_t opcode;
      address_mode_t mode;
      flow_kind_t flow;
      unsigned store_source;
      unsigned sink_kind = 0u;
      uint16_t operand = 0u;
      const char *mnemonic;
      if (p >= b->size || !(b->roles[p] & ROLE_CODE_START)) return sinks;
      len = b->inst_len[p];
      if (len == 0u || p + len >= b->size) return sinks;
      p += len;
      if (!(b->roles[p] & ROLE_CODE_START)) return sinks;
      opcode = b->inst_opcode[p];
      mode = (address_mode_t)opcode_modes[opcode];
      mnemonic = opcode_mnemonics[opcode];
      if (b->inst_len[p] >= 2u) operand = a->rom[b->file_offset + p + 1u];
      if (b->inst_len[p] >= 3u)
         operand |= (uint16_t)a->rom[b->file_offset + p + 2u] << 8;
      store_source = graphics_store_source(a, bi, p, &sink_kind);
      if (store_source && (store_source & taint)) sinks |= sink_kind;

      /* G1's executor already carries display provenance through RIOT RAM.
       * Mirror the simplest straight-line staging form here so a not-yet-
       * resolved indirect pointer can still be recognized as a graphics
       * consumer before G2 recovers its target.  One staged byte is enough for
       * the common LDA (...) ; STA tmp ; LDA tmp ; STA GRP sequence; anything
       * more complicated remains the executor's job rather than a static guess. */
      if (mode == AM_ZERO_PAGE && (uint8_t)operand >= 0x80u) {
         unsigned source = 0u;
         if (strcmp(mnemonic, "STA") == 0) source = GRAPHICS_TAINT_A;
         else if (strcmp(mnemonic, "STX") == 0) source = GRAPHICS_TAINT_X;
         else if (strcmp(mnemonic, "STY") == 0) source = GRAPHICS_TAINT_Y;
         if (source) {
            staged_valid = 1;
            staged_address = (uint8_t)operand;
            staged_taint = taint & source;
         }
         else if ((strcmp(mnemonic, "LDA") == 0 || strcmp(mnemonic, "LDX") == 0 ||
                   strcmp(mnemonic, "LDY") == 0) &&
                  staged_valid && staged_address == (uint8_t)operand) {
            unsigned dest = strcmp(mnemonic, "LDA") == 0 ? GRAPHICS_TAINT_A :
                            strcmp(mnemonic, "LDX") == 0 ? GRAPHICS_TAINT_X :
                                                           GRAPHICS_TAINT_Y;
            taint = (taint & ~dest) | (staged_taint ? dest : 0u);
            continue;
         }
      }

      flow = instruction_flow(opcode);
      if (flow != FLOW_NEXT || !advance_graphics_taint(opcode, mode, &taint) ||
          taint == 0u)
         return sinks;
   }
   return sinks;
}

static unsigned load_feeds_graphics_store(const analysis_t *a, size_t bi,
                                          size_t off, unsigned initial_taint)
{
   return load_feeds_graphics_store_steps(a, bi, off, initial_taint,
                                          GRAPHICS_DEPENDENCY_STEPS);
}

static void mark_graphics_range_sink(bank_t *b, size_t start, size_t limit,
                                     unsigned sink_kind)
{
   size_t off;
   size_t end = start;
   if (start >= b->size) return;
   while (end < b->size && end - start < limit) {
      if (end != start && (b->roles[end] & (ROLE_CODE_START | ROLE_VECTOR | ROLE_LABEL)))
         break;
      if (b->roles[end] & (ROLE_CODE_START | ROLE_VECTOR)) break;
      ++end;
   }
   for (off = start; off < end; ++off) {
      b->graphics[off] = 1u;
      b->graphics_sink[off] |= (uint8_t)sink_kind;
   }
}

static void mark_graphics_count_sink(bank_t *b, size_t start, unsigned count,
                                     unsigned sink_kind)
{
   unsigned i;
   for (i = 0u; i < count && start + i < b->size; ++i) {
      b->graphics[start + i] = 1u;
      b->graphics_sink[start + i] |= (uint8_t)sink_kind;
   }
}

static void mark_sprite_count(bank_t *b, size_t start, unsigned count,
                              size_t load_site, unsigned sink_kind)
{
   if (!count || count > UINT16_MAX || start + count > b->size) return;
   mark_graphics_count_sink(b, start, count, sink_kind);
   if (!b->sprite_height[start] || b->sprite_height[start] == count) {
      b->sprite_height[start] = (uint16_t)count;
      if (sink_kind == GRAPHICS_SINK_GRP0 || sink_kind == GRAPHICS_SINK_GRP1) {
         if (b->sprite_load_site[start] == SIZE_MAX && b->sprite_sink[start] == 0u) {
            b->sprite_load_site[start] = load_site;
            b->sprite_sink[start] = (uint8_t)sink_kind;
         }
         else if (b->sprite_sink[start] == 0xffu) {
            /* Conflicting established consumers: keep the sprite annotation,
             * but do not manufacture a unique parallel-color relationship. */
         }
         else if (b->sprite_load_site[start] != load_site ||
                  b->sprite_sink[start] != sink_kind) {
            b->sprite_load_site[start] = SIZE_MAX;
            b->sprite_sink[start] = 0xffu;
         }
      }
   }
   else {
      b->sprite_height[start] = 0u;
      b->sprite_load_site[start] = SIZE_MAX;
      b->sprite_sink[start] = 0xffu;
   }
}

#define GRAPHICS_POINTER_DOMAIN_CAP 16u

typedef struct {
   uint8_t value[GRAPHICS_POINTER_DOMAIN_CAP];
   uint8_t count;
   uint8_t overflow;
} graphics_byte_domain_t;

typedef struct {
   uint16_t value[GRAPHICS_POINTER_DOMAIN_CAP];
   uint8_t count;
   uint8_t overflow;
} graphics_pointer_domain_t;

static graphics_byte_domain_t graphics_byte_domain_none(void)
{
   graphics_byte_domain_t d;
   memset(&d, 0, sizeof(d));
   return d;
}

static graphics_pointer_domain_t graphics_pointer_domain_none(void)
{
   graphics_pointer_domain_t d;
   memset(&d, 0, sizeof(d));
   return d;
}

static void graphics_byte_domain_add(graphics_byte_domain_t *d, uint8_t value)
{
   unsigned i, pos = 0u;
   for (i = 0u; i < d->count; ++i) {
      if (d->value[i] == value) return;
      if (d->value[i] < value) ++pos;
   }
   if (d->count >= GRAPHICS_POINTER_DOMAIN_CAP) {
      d->overflow = 1u;
      return;
   }
   for (i = d->count; i > pos; --i) d->value[i] = d->value[i - 1u];
   d->value[pos] = value;
   ++d->count;
}

static void graphics_byte_domain_union(graphics_byte_domain_t *dst,
                                       const graphics_byte_domain_t *src)
{
   unsigned i;
   if (src->overflow) dst->overflow = 1u;
   for (i = 0u; i < src->count; ++i)
      graphics_byte_domain_add(dst, src->value[i]);
}

static void graphics_pointer_domain_add(graphics_pointer_domain_t *d,
                                        uint16_t value)
{
   unsigned i, pos = 0u;
   for (i = 0u; i < d->count; ++i) {
      if (d->value[i] == value) return;
      if (d->value[i] < value) ++pos;
   }
   if (d->count >= GRAPHICS_POINTER_DOMAIN_CAP) {
      d->overflow = 1u;
      return;
   }
   for (i = d->count; i > pos; --i) d->value[i] = d->value[i - 1u];
   d->value[pos] = value;
   ++d->count;
}

/* G2 recognizes the common startup memcpy used to seed zero-page pointer
 * blocks.  The loop is deliberately structural and mapper-local: every source
 * byte must come from this physical bank's selected presentation mapping, and
 * every destination must be real RIOT RAM.  This avoids teaching ordinary
 * abstract execution to carry a 28-element X domain around a loop header. */
static void graphics_collect_pointer_block_seeds(
   analysis_t *a, size_t bi, graphics_byte_domain_t seed[ZERO_PAGE_SIZE])
{
   bank_t *b = &a->banks[bi];
   size_t off;
   for (off = 0u; off + 10u <= b->size; ++off) {
      size_t loop, store, dec, branch, table_off;
      uint8_t count, zp_base;
      uint16_t table_addr, branch_pc, target;
      unsigned i;
      if (!(b->roles[off] & ROLE_CODE_START) || b->inst_opcode[off] != 0xa2u ||
          b->inst_len[off] != 2u)
         continue; /* LDX #count */
      count = a->rom[b->file_offset + off + 1u];
      if (count >= 64u) continue;
      loop = off + 2u;
      if (!(b->roles[loop] & ROLE_CODE_START) || b->inst_opcode[loop] != 0xbdu ||
          b->inst_len[loop] != 3u)
         continue; /* LDA abs,X */
      store = loop + 3u;
      if (store >= b->size || !(b->roles[store] & ROLE_CODE_START) ||
          b->inst_opcode[store] != 0x95u || b->inst_len[store] != 2u)
         continue; /* STA zp,X */
      dec = store + 2u;
      branch = dec + 1u;
      if (branch + 1u >= b->size || !(b->roles[dec] & ROLE_CODE_START) ||
          b->inst_opcode[dec] != 0xcau || b->inst_len[dec] != 1u ||
          !(b->roles[branch] & ROLE_CODE_START) ||
          b->inst_opcode[branch] != 0x10u || b->inst_len[branch] != 2u)
         continue; /* DEX ; BPL loop */
      branch_pc = (uint16_t)(b->origin + (uint16_t)branch);
      target = (uint16_t)(branch_pc + 2u +
               (int8_t)a->rom[b->file_offset + branch + 1u]);
      if (target != (uint16_t)(b->origin + (uint16_t)loop)) continue;
      table_addr = read_word(a->rom + b->file_offset + loop + 1u);
      if (!graphics_definite_rom_offset(a, b, table_addr, &table_off) ||
          table_off + (size_t)count >= b->size)
         continue;
      zp_base = a->rom[b->file_offset + store + 1u];
      mark_label(b, table_off);
      for (i = 0u; i <= (unsigned)count; ++i) {
         uint8_t address = (uint8_t)(zp_base + (uint8_t)i);
         uint8_t canonical;
         if (!state_riot_ram_alias(address, &canonical) || canonical != address)
            continue;
         graphics_byte_domain_add(&seed[address],
            a->rom[b->file_offset + table_off + i]);
         b->roles[table_off + i] |= ROLE_DATA_READ;
      }
   }
}

static void graphics_collect_direct_zp_constants_before(
   const analysis_t *a, size_t bi, size_t before, uint8_t address,
   graphics_byte_domain_t *out)
{
   const bank_t *b = &a->banks[bi];
   size_t off;
   for (off = 0u; off + 3u < before && off < b->size; ++off) {
      uint8_t load, want_store;
      size_t next;
      if (!(b->roles[off] & ROLE_CODE_START) || b->inst_len[off] != 2u)
         continue;
      load = b->inst_opcode[off];
      if (load == 0xa9u) want_store = 0x85u;      /* LDA # ; STA zp */
      else if (load == 0xa2u) want_store = 0x86u; /* LDX # ; STX zp */
      else if (load == 0xa0u) want_store = 0x84u; /* LDY # ; STY zp */
      else continue;
      next = off + 2u;
      if (next + 1u >= before || !(b->roles[next] & ROLE_CODE_START) ||
          b->inst_opcode[next] != want_store || b->inst_len[next] != 2u ||
          a->rom[b->file_offset + next + 1u] != address)
         continue;
      graphics_byte_domain_add(out, a->rom[b->file_offset + off + 1u]);
   }
}

static size_t graphics_prev_instruction(const bank_t *b, size_t off);
static int graphics_relative_target(const analysis_t *a, size_t bi, size_t off,
                                    size_t *target_off);

static graphics_byte_domain_t graphics_domain_after_unknown_and_or(
   uint8_t mask, uint8_t or_value)
{
   graphics_byte_domain_t out = graphics_byte_domain_none();
   unsigned value;
   for (value = 0u; value <= 0xffu; ++value) {
      if (((uint8_t)value & (uint8_t)~mask) != 0u) continue;
      graphics_byte_domain_add(&out, (uint8_t)value | or_value);
      if (out.overflow) return out;
   }
   return out;
}

/* A common selector variable is written once from an otherwise unknown byte
 * constrained by an immediate AND (and occasionally ORA).  This is stronger
 * than appearance inference: every possible value of the stored byte is
 * enumerated exactly, subject to the small-domain cap.  If some other
 * established write to the same zero-page byte is not one of these finite
 * forms, abandon this supplementary inference and let the ordinary pointer
 * update analysis decide it instead. */
static graphics_byte_domain_t graphics_collect_masked_zp_constants_before(
   const analysis_t *a, size_t bi, size_t before, uint8_t address)
{
   const bank_t *b = &a->banks[bi];
   graphics_byte_domain_t out = graphics_byte_domain_none();
   size_t off;
   int saw_write = 0;
   for (off = 0u; off < before && off < b->size; ++off) {
      size_t p;
      uint8_t op;
      uint8_t or_value = 0u;
      graphics_byte_domain_t d;
      if (!(b->roles[off] & ROLE_CODE_START) || b->inst_len[off] != 2u)
         continue;
      op = b->inst_opcode[off];
      if ((op != 0x85u && op != 0x86u && op != 0x84u) ||
          a->rom[b->file_offset + off + 1u] != address)
         continue;
      saw_write = 1;
      p = graphics_prev_instruction(b, off);
      if (p == SIZE_MAX) return graphics_byte_domain_none();

      if (op == 0x86u || op == 0x84u) {
         uint8_t load = op == 0x86u ? 0xa2u : 0xa0u;
         if (b->inst_opcode[p] != load || b->inst_len[p] != 2u) {
            return graphics_byte_domain_none();
         }
         graphics_byte_domain_add(&out, a->rom[b->file_offset + p + 1u]);
         continue;
      }

      if (b->inst_opcode[p] == 0xa9u && b->inst_len[p] == 2u) {
         graphics_byte_domain_add(&out, a->rom[b->file_offset + p + 1u]);
         continue;
      }
      if (b->inst_opcode[p] == 0x09u && b->inst_len[p] == 2u) { /* ORA # */
         or_value = a->rom[b->file_offset + p + 1u];
         p = graphics_prev_instruction(b, p);
         if (p == SIZE_MAX) return graphics_byte_domain_none();
      }
      if (b->inst_opcode[p] != 0x29u || b->inst_len[p] != 2u) {
         return graphics_byte_domain_none();
      }
      d = graphics_domain_after_unknown_and_or(
         a->rom[b->file_offset + p + 1u], or_value);
      if (d.overflow) return d;
      graphics_byte_domain_union(&out, &d);
      if (out.overflow) return out;
   }
   if (!saw_write) return graphics_byte_domain_none();
   return out;
}

static graphics_byte_domain_t graphics_zp_static_domain_before(
   const analysis_t *a, size_t bi,
   const graphics_byte_domain_t seed[ZERO_PAGE_SIZE],
   uint8_t address, size_t before)
{
   const bank_t *b = &a->banks[bi];
   graphics_byte_domain_t direct = graphics_byte_domain_none();
   graphics_byte_domain_t masked;
   graphics_collect_direct_zp_constants_before(a, bi, before, address, &direct);
   if (direct.count || direct.overflow) return direct;
   masked = graphics_collect_masked_zp_constants_before(a, bi, before, address);
   if (masked.count || masked.overflow) return masked;
   /* ROM address order is not execution order.  A bounded selector can be
    * refreshed by game logic placed after the display kernel in the image and
    * then consumed on the next pass through that kernel.  If no earlier
    * lexical write established the value, accept a whole-bank finite domain
    * only when every established write of this masked form is bounded. */
   masked = graphics_collect_masked_zp_constants_before(a, bi, b->size, address);
   if (masked.count || masked.overflow) return masked;
   return seed[address];
}

typedef enum {
   GRAPHICS_INDEX_NONE = 0,
   GRAPHICS_INDEX_X,
   GRAPHICS_INDEX_Y
} graphics_index_reg_t;

static size_t graphics_prev_instruction(const bank_t *b, size_t off)
{
   unsigned back;
   for (back = 1u; back <= 3u && back <= off; ++back) {
      size_t p = off - back;
      if ((b->roles[p] & ROLE_CODE_START) && b->inst_len[p] == back)
         return p;
   }
   return SIZE_MAX;
}

static graphics_byte_domain_t graphics_accumulator_domain_before_transfer(
   const analysis_t *a, size_t bi,
   const graphics_byte_domain_t seed[ZERO_PAGE_SIZE], size_t transfer)
{
   const bank_t *b = &a->banks[bi];
   graphics_byte_domain_t source = graphics_byte_domain_none();
   graphics_byte_domain_t out = graphics_byte_domain_none();
   size_t p;
   int have_mask = 0, have_or = 0;
   uint8_t mask = 0xffu, or_value = 0u;
   unsigned i;

   p = graphics_prev_instruction(b, transfer);
   if (p == SIZE_MAX) return out;
   if (b->inst_opcode[p] == 0x09u && b->inst_len[p] == 2u) { /* ORA # */
      or_value = a->rom[b->file_offset + p + 1u];
      have_or = 1;
      p = graphics_prev_instruction(b, p);
      if (p == SIZE_MAX) return out;
   }
   if (b->inst_opcode[p] == 0x29u && b->inst_len[p] == 2u) { /* AND # */
      mask = a->rom[b->file_offset + p + 1u];
      have_mask = 1;
      p = graphics_prev_instruction(b, p);
      if (p == SIZE_MAX) return out;
   }

   if (b->inst_opcode[p] == 0xa9u && b->inst_len[p] == 2u) {
      graphics_byte_domain_add(&source, a->rom[b->file_offset + p + 1u]);
   }
   else if (b->inst_opcode[p] == 0xa5u && b->inst_len[p] == 2u) {
      source = graphics_zp_static_domain_before(a, bi, seed,
               a->rom[b->file_offset + p + 1u], p);
   }

   if (source.count && !source.overflow) {
      for (i = 0u; i < source.count; ++i) {
         uint8_t value = source.value[i];
         if (have_mask) value &= mask;
         if (have_or) value |= or_value;
         graphics_byte_domain_add(&out, value);
      }
      return out;
   }

   /* If the source itself is unknown, an immediate mask still provides an
    * exact finite domain. */
   if (have_mask) return graphics_domain_after_unknown_and_or(mask, or_value);
   return out;
}

static int graphics_index_instruction_writes(uint8_t op,
                                             graphics_index_reg_t reg)
{
   if (reg == GRAPHICS_INDEX_X)
      return op == 0xa2u || op == 0xaau || op == 0xbau ||
             op == 0xe8u || op == 0xcau;
   if (reg == GRAPHICS_INDEX_Y)
      return op == 0xa0u || op == 0xa8u || op == 0xc8u || op == 0x88u;
   return 0;
}

static graphics_byte_domain_t graphics_index_definition_value(
   const analysis_t *a, size_t bi,
   const graphics_byte_domain_t seed[ZERO_PAGE_SIZE], size_t off,
   graphics_index_reg_t reg)
{
   const bank_t *b = &a->banks[bi];
   graphics_byte_domain_t out = graphics_byte_domain_none();
   uint8_t op = b->inst_opcode[off];
   if ((reg == GRAPHICS_INDEX_X && op == 0xa2u) ||
       (reg == GRAPHICS_INDEX_Y && op == 0xa0u)) {
      if (b->inst_len[off] == 2u)
         graphics_byte_domain_add(&out, a->rom[b->file_offset + off + 1u]);
      return out;
   }
   if ((reg == GRAPHICS_INDEX_X && op == 0xaau) ||
       (reg == GRAPHICS_INDEX_Y && op == 0xa8u))
      return graphics_accumulator_domain_before_transfer(a, bi, seed, off);
   out.overflow = 1u; /* register write exists, but its value is not bounded */
   return out;
}

/* Follow only established, forward control-flow predecessors while looking
 * for the definitions of X/Y that can reach one indexed graphics-table use.
 * This intentionally ignores back edges: selector-family recovery needs joins
 * such as several forward branches converging on one table lookup, not a
 * general range analysis of loop induction variables. */
static graphics_byte_domain_t graphics_finite_index_cfg_before(
   const analysis_t *a, size_t bi,
   const graphics_byte_domain_t seed[ZERO_PAGE_SIZE], size_t before,
   graphics_index_reg_t reg, unsigned depth)
{
   const bank_t *b = &a->banks[bi];
   graphics_byte_domain_t out = graphics_byte_domain_none();
   size_t prev, p;
   int have_predecessor = 0;

   if (depth > 48u || before > b->size) {
      out.overflow = 1u;
      return out;
   }
   if (before < b->size && b->state_seen[before]) {
      if (reg == GRAPHICS_INDEX_X && b->states[before].x_known) {
         graphics_byte_domain_add(&out, b->states[before].x);
         return out;
      }
      if (reg == GRAPHICS_INDEX_Y && b->states[before].y_known) {
         graphics_byte_domain_add(&out, b->states[before].y);
         return out;
      }
   }

   prev = graphics_prev_instruction(b, before);
   if (prev != SIZE_MAX) {
      flow_kind_t flow = instruction_flow(b->inst_opcode[prev]);
      if (flow == FLOW_NEXT || flow == FLOW_BRANCH) {
         graphics_byte_domain_t d;
         have_predecessor = 1;
         if (graphics_index_instruction_writes(b->inst_opcode[prev], reg))
            d = graphics_index_definition_value(a, bi, seed, prev, reg);
         else
            d = graphics_finite_index_cfg_before(a, bi, seed, prev,
                                                 reg, depth + 1u);
         if (d.overflow || d.count == 0u) {
            out.overflow = 1u;
            return out;
         }
         graphics_byte_domain_union(&out, &d);
      }
   }

   for (p = 0u; p < before; ++p) {
      size_t target;
      graphics_byte_domain_t d;
      if (!(b->roles[p] & ROLE_CODE_START) ||
          instruction_flow(b->inst_opcode[p]) != FLOW_BRANCH ||
          !graphics_relative_target(a, bi, p, &target) || target != before)
         continue;
      have_predecessor = 1;
      d = graphics_finite_index_cfg_before(a, bi, seed, p, reg, depth + 1u);
      if (d.overflow || d.count == 0u) {
         out.overflow = 1u;
         return out;
      }
      graphics_byte_domain_union(&out, &d);
      if (out.overflow) return out;
   }

   if (!have_predecessor) out.overflow = 1u;
   return out;
}

/* G4: recover a small, finite selector domain for an indexed ROM table.
 * Keep this deliberately local and straight-line.  The common form is an
 * unknown runtime byte masked to a low contiguous field, optionally ORed with
 * a constant group selector, then transferred to X/Y immediately before the
 * table load:
 *
 *     LDA runtime
 *     AND #$03
 *     ORA #$08       ; optional
 *     TAX
 *     LDA table,X
 *
 * An unknown accumulator constrained by AND #((2^n)-1) has exactly 2^n
 * possible values; the domain cap keeps enumeration bounded.  We intentionally
 * do not infer arbitrary ranges from nearby bytes or table appearance. */
static graphics_byte_domain_t graphics_finite_index_domain_before(
   const analysis_t *a, size_t bi,
   const graphics_byte_domain_t seed[ZERO_PAGE_SIZE], size_t before,
   graphics_index_reg_t reg)
{
   return graphics_finite_index_cfg_before(a, bi, seed, before, reg, 0u);
}

static graphics_byte_domain_t graphics_finite_indexed_rom_domain(
   const analysis_t *a, size_t bi,
   const graphics_byte_domain_t seed[ZERO_PAGE_SIZE], size_t off,
   address_mode_t mode, uint16_t operand)
{
   const bank_t *b = &a->banks[bi];
   graphics_byte_domain_t out = graphics_byte_domain_none();
   graphics_index_reg_t reg;
   graphics_byte_domain_t indices;
   unsigned i;
   reg = mode == AM_ABSOLUTE_X ? GRAPHICS_INDEX_X :
         mode == AM_ABSOLUTE_Y ? GRAPHICS_INDEX_Y : GRAPHICS_INDEX_NONE;
   if (reg == GRAPHICS_INDEX_NONE) return out;
   indices = graphics_finite_index_domain_before(a, bi, seed, off, reg);
   if (indices.overflow || indices.count == 0u) return out;
   for (i = 0u; i < indices.count; ++i) {
      uint16_t effective = (uint16_t)(operand + indices.value[i]);
      size_t source_off;
      if (!graphics_definite_rom_offset(a, b, effective, &source_off)) {
         out.overflow = 1u;
         out.count = 0u;
         return out;
      }
      /* Family expansion is presentation inference, not permission to turn an
       * established instruction/vector byte into a new selector-table member.
       * Real code/data overlap is retained when execution/provenance establishes
       * it elsewhere; this guard prevents a finite mask from swallowing adjacent
       * code as a synthetic table entry. */
      if (b->roles[source_off] & (ROLE_CODE_START | ROLE_VECTOR)) continue;
      graphics_byte_domain_add(&out, a->rom[b->file_offset + source_off]);
      if (out.overflow) return out;
   }
   return out;
}

static graphics_byte_domain_t graphics_recent_zp_domain_before(
   const analysis_t *a, size_t bi,
   const graphics_byte_domain_t seed[ZERO_PAGE_SIZE], uint8_t address,
   size_t before)
{
   const bank_t *b = &a->banks[bi];
   graphics_byte_domain_t none = graphics_byte_domain_none();
   size_t cursor = before;
   unsigned steps;

   for (steps = 0u; steps < 16u; ++steps) {
      size_t p = graphics_prev_instruction(b, cursor);
      uint8_t op;
      if (p == SIZE_MAX) return none;
      op = b->inst_opcode[p];

      if (b->inst_len[p] == 2u &&
          (op == 0x85u || op == 0x86u || op == 0x84u) &&
          a->rom[b->file_offset + p + 1u] == address) {
         graphics_byte_domain_t out = graphics_byte_domain_none();
         size_t q = graphics_prev_instruction(b, p);
         uint8_t or_value = 0u;
         if (q == SIZE_MAX) { out.overflow = 1u; return out; }

         if (op == 0x86u || op == 0x84u) {
            uint8_t load = op == 0x86u ? 0xa2u : 0xa0u;
            if (b->inst_opcode[q] == load && b->inst_len[q] == 2u)
               graphics_byte_domain_add(&out,
                  a->rom[b->file_offset + q + 1u]);
            else
               out.overflow = 1u;
            return out;
         }

         if (b->inst_opcode[q] == 0xa9u && b->inst_len[q] == 2u) {
            graphics_byte_domain_add(&out, a->rom[b->file_offset + q + 1u]);
            return out;
         }
         if (b->inst_opcode[q] == 0x09u && b->inst_len[q] == 2u) {
            or_value = a->rom[b->file_offset + q + 1u];
            q = graphics_prev_instruction(b, q);
            if (q == SIZE_MAX) { out.overflow = 1u; return out; }
         }

         if (b->inst_opcode[q] == 0x29u && b->inst_len[q] == 2u) {
            return graphics_domain_after_unknown_and_or(
               a->rom[b->file_offset + q + 1u], or_value);
         }
         if (strcmp(opcode_mnemonics[b->inst_opcode[q]], "AND") == 0 &&
             ((address_mode_t)opcode_modes[b->inst_opcode[q]] == AM_ABSOLUTE_X ||
              (address_mode_t)opcode_modes[b->inst_opcode[q]] == AM_ABSOLUTE_Y) &&
             b->inst_len[q] == 3u) {
            graphics_byte_domain_t masks;
            uint16_t operand = read_word(a->rom + b->file_offset + q + 1u);
            unsigned i;
            masks = graphics_finite_indexed_rom_domain(a, bi, seed, q,
                     (address_mode_t)opcode_modes[b->inst_opcode[q]], operand);
            if (masks.overflow || masks.count == 0u) {
               out.overflow = 1u;
               return out;
            }
            for (i = 0u; i < masks.count; ++i) {
               graphics_byte_domain_t d = graphics_domain_after_unknown_and_or(
                  masks.value[i], or_value);
               if (d.overflow) return d;
               graphics_byte_domain_union(&out, &d);
               if (out.overflow) return out;
            }
            return out;
         }
         out.overflow = 1u;
         return out;
      }

      /* A non-fallthrough instruction is a basic-block boundary.  Do not use
       * an older store that need not reach this operand. */
      if (instruction_flow(op) != FLOW_NEXT) return none;
      cursor = p;
   }
   return none;
}

static graphics_byte_domain_t graphics_finite_operand_domain(
   const analysis_t *a, size_t bi,
   const graphics_byte_domain_t seed[ZERO_PAGE_SIZE],
   size_t off, address_mode_t mode, uint16_t operand)
{
   const bank_t *b = &a->banks[bi];
   graphics_byte_domain_t d = graphics_byte_domain_none();
   uint8_t value;
   uint16_t effective;
   size_t source_off;
   uint8_t ram_address;

   if (mode == AM_IMMEDIATE) {
      graphics_byte_domain_add(&d, (uint8_t)operand);
      return d;
   }
   if (mode == AM_ZERO_PAGE) {
      d = graphics_recent_zp_domain_before(a, bi, seed,
                                           (uint8_t)operand, off);
      if (d.count || d.overflow) return d;
      return graphics_zp_static_domain_before(a, bi, seed,
                                              (uint8_t)operand, off);
   }
   if (off < b->size && b->state_seen[off] &&
       state_read_operand(a, bi, 0u, &b->states[off], mode, operand, &value)) {
      graphics_byte_domain_add(&d, value);
      return d;
   }
   if (mode == AM_ABSOLUTE_X || mode == AM_ABSOLUTE_Y) {
      d = graphics_finite_indexed_rom_domain(a, bi, seed, off, mode, operand);
      if (d.count || d.overflow) return d;
   }
   if (!resolve_effective_address(&b->states[off], mode, operand, &effective))
      return d;
   if (state_riot_ram_alias(effective, &ram_address))
      return graphics_zp_static_domain_before(a, bi, seed, ram_address, off);
   if (graphics_definite_rom_offset(a, b, effective, &source_off))
      graphics_byte_domain_add(&d, a->rom[b->file_offset + source_off]);
   return d;
}

static graphics_byte_domain_t graphics_apply_addsub_domain(
   const graphics_byte_domain_t *left, const graphics_byte_domain_t *right,
   int subtract, unsigned carry)
{
   graphics_byte_domain_t out = graphics_byte_domain_none();
   unsigned i, j;
   if (left->overflow || right->overflow) {
      out.overflow = 1u;
      return out;
   }
   for (i = 0u; i < left->count; ++i) {
      for (j = 0u; j < right->count; ++j) {
         unsigned sum;
         if (!subtract)
            sum = (unsigned)left->value[i] + (unsigned)right->value[j] + carry;
         else
            sum = (unsigned)left->value[i] +
                  (unsigned)(uint8_t)~right->value[j] + carry;
         graphics_byte_domain_add(&out, (uint8_t)sum);
         if (out.overflow) return out;
      }
   }
   return out;
}

static uint8_t graphics_decimal_adc(uint8_t left, uint8_t right,
                                    unsigned carry)
{
   unsigned sum = (unsigned)(left & 0x0fu) +
                  (unsigned)(right & 0x0fu) + carry;
   if (sum >= 0x0au) sum = ((sum + 0x06u) & 0x0fu) + 0x10u;
   sum += (unsigned)(left & 0xf0u) + (unsigned)(right & 0xf0u);
   if (sum >= 0xa0u) sum += 0x60u;
   return (uint8_t)sum;
}

static graphics_byte_domain_t graphics_apply_decimal_adc_domain(
   const graphics_byte_domain_t *left, const graphics_byte_domain_t *right,
   unsigned carry)
{
   graphics_byte_domain_t out = graphics_byte_domain_none();
   unsigned i, j;
   if (left->overflow || right->overflow) {
      out.overflow = 1u;
      return out;
   }
   for (i = 0u; i < left->count; ++i) {
      for (j = 0u; j < right->count; ++j) {
         graphics_byte_domain_add(&out,
            graphics_decimal_adc(left->value[i], right->value[j], carry));
         if (out.overflow) return out;
      }
   }
   return out;
}

/* Collect finite values written to one pointer byte before an established
 * indirect graphics consumer.  Only short straight-line A dataflow is
 * accepted.  Indexed ROM loads may contribute a small G4 selector domain when
 * nearby dataflow proves the finite index set.  ADC/SBC requires an explicit
 * CLC/SEC and a proven binary-decimal
 * state, otherwise the result is intentionally left unknown. */
static graphics_byte_domain_t graphics_collect_pointer_updates(
   const analysis_t *a, size_t bi,
   const graphics_byte_domain_t seed[ZERO_PAGE_SIZE],
   uint8_t address, size_t before)
{
   const bank_t *b = &a->banks[bi];
   graphics_byte_domain_t out = graphics_byte_domain_none();
   size_t off;
   (void)before;
   /* ROM layout is not execution order.  A display kernel can live below the
    * game logic that prepares its pointer (Pitfall is a classic example), so
    * collect finite writes from every established straight-line writer in the
    * bank rather than only lower file offsets.  The pointer is already proven
    * to feed a graphics consumer; this pass merely enumerates bounded values
    * written to that same pointer byte. */
   for (off = 0u; off < b->size; ++off) {
      address_mode_t mode;
      uint16_t operand;
      graphics_byte_domain_t acc;
      size_t p;
      unsigned steps;
      int carry_known = 0;
      unsigned carry = 0u;
      if (!(b->roles[off] & ROLE_CODE_START) || !b->state_seen[off] ||
          strcmp(opcode_mnemonics[b->inst_opcode[off]], "LDA") != 0)
         continue;
      mode = (address_mode_t)opcode_modes[b->inst_opcode[off]];
      operand = b->inst_len[off] >= 2u ? a->rom[b->file_offset + off + 1u] : 0u;
      if (b->inst_len[off] >= 3u)
         operand |= (uint16_t)a->rom[b->file_offset + off + 2u] << 8;
      acc = graphics_finite_operand_domain(a, bi, seed, off, mode, operand);
      if (acc.count == 0u || acc.overflow) continue;
      p = off + b->inst_len[off];
      for (steps = 0u; steps < 8u && p < b->size; ++steps) {
         uint8_t opcode;
         const char *mnemonic;
         unsigned len;
         address_mode_t pmode;
         uint16_t poperand = 0u;
         if (!(b->roles[p] & ROLE_CODE_START)) break;
         opcode = b->inst_opcode[p];
         mnemonic = opcode_mnemonics[opcode];
         len = b->inst_len[p];
         if (len == 0u || p + len > b->size || instruction_flow(opcode) != FLOW_NEXT)
            break;
         pmode = (address_mode_t)opcode_modes[opcode];
         if (len >= 2u) poperand = a->rom[b->file_offset + p + 1u];
         if (len >= 3u)
            poperand |= (uint16_t)a->rom[b->file_offset + p + 2u] << 8;

         if (strcmp(mnemonic, "CLC") == 0) {
            carry_known = 1; carry = 0u;
         }
         else if (strcmp(mnemonic, "SEC") == 0) {
            carry_known = 1; carry = 1u;
         }
         else if (strcmp(mnemonic, "ADC") == 0 || strcmp(mnemonic, "SBC") == 0) {
            graphics_byte_domain_t rhs;
            graphics_byte_domain_t binary;
            int subtract = strcmp(mnemonic, "SBC") == 0;
            if (!carry_known) break;
            rhs = graphics_finite_operand_domain(a, bi, seed, p, pmode, poperand);
            if (rhs.count == 0u || rhs.overflow) break;
            binary = graphics_apply_addsub_domain(&acc, &rhs, subtract, carry);
            if (binary.count == 0u || binary.overflow) break;
            if (b->states[p].decimal_known) {
               if (!b->states[p].decimal)
                  acc = binary;
               else if (!subtract)
                  acc = graphics_apply_decimal_adc_domain(&acc, &rhs, carry);
               else
                  break; /* decimal SBC is deliberately not approximated */
            }
            else if (!subtract) {
               graphics_byte_domain_t decimal =
                  graphics_apply_decimal_adc_domain(&acc, &rhs, carry);
               acc = binary;
               if (decimal.overflow) break;
               graphics_byte_domain_union(&acc, &decimal);
            }
            else {
               break; /* unknown decimal mode + SBC: do not guess */
            }
            if (acc.count == 0u || acc.overflow) break;
            carry_known = 0; /* result carry is value-dependent; do not guess */
         }
         else if (strcmp(mnemonic, "STA") == 0 && pmode == AM_ZERO_PAGE) {
            if ((uint8_t)poperand == address)
               graphics_byte_domain_union(&out, &acc);
         }
         else if (strcmp(mnemonic, "NOP") != 0) {
            break;
         }
         p += len;
      }
   }
   return out;
}

static graphics_pointer_domain_t graphics_recover_pointer_domain(
   const analysis_t *a, size_t bi,
   const graphics_byte_domain_t seed[ZERO_PAGE_SIZE],
   size_t consumer_off, uint8_t pointer)
{
   const bank_t *b = &a->banks[bi];
   graphics_pointer_domain_t result = graphics_pointer_domain_none();
   graphics_byte_domain_t low_static, high_static, low_update, high_update;
   const graphics_byte_domain_t *low, *high;
   uint16_t exact;
   unsigned i, j;

   if (resolve_zp_word(&b->states[consumer_off], pointer, &exact))
      graphics_pointer_domain_add(&result, exact);

   low_static = graphics_zp_static_domain_before(a, bi, seed,
                                                 pointer, consumer_off);
   high_static = graphics_zp_static_domain_before(a, bi, seed,
                    (uint8_t)(pointer + 1u), consumer_off);
   low_update = graphics_collect_pointer_updates(a, bi, seed,
                                                 pointer, consumer_off);
   high_update = graphics_collect_pointer_updates(a, bi, seed,
                    (uint8_t)(pointer + 1u), consumer_off);
   low = (low_update.count || low_update.overflow) ? &low_update : &low_static;
   high = (high_update.count || high_update.overflow) ? &high_update : &high_static;

   if (low->overflow || high->overflow || low->count == 0u || high->count == 0u) {
      if (low->overflow || high->overflow) result.overflow = 1u;
      return result;
   }
   if ((unsigned)low->count * (unsigned)high->count > GRAPHICS_POINTER_DOMAIN_CAP) {
      result.overflow = 1u;
      return result;
   }
   /* If both bytes independently vary, their correlation is unknown.  Do not
    * manufacture cross-product targets.  A singleton inherited high (the
    * overwhelmingly common 2600 pattern) or singleton low is safe. */
   if (low->count > 1u && high->count > 1u) return result;
   for (i = 0u; i < low->count; ++i)
      for (j = 0u; j < high->count; ++j)
         graphics_pointer_domain_add(&result,
            (uint16_t)(low->value[i] | ((uint16_t)high->value[j] << 8)));
   return result;
}


static unsigned graphics_buffer_stage_sink(const analysis_t *a, size_t bi,
                                           size_t load_off,
                                           unsigned initial_taint);

static unsigned graphics_pointer_sink_mask_steps(const analysis_t *a, size_t bi,
                                                 uint8_t pointer,
                                                 unsigned max_steps)
{
   const bank_t *b = &a->banks[bi];
   size_t off;
   unsigned sinks = 0u;
   for (off = 0; off < b->size; ++off) {
      uint8_t opcode;
      address_mode_t mode;
      unsigned taint;
      unsigned sink;
      if (!(b->roles[off] & ROLE_CODE_START) || b->inst_len[off] < 2u) continue;
      opcode = b->inst_opcode[off];
      mode = (address_mode_t)opcode_modes[opcode];
      if (mode != AM_INDIRECT_INDEXED) continue;
      if (a->rom[b->file_offset + off + 1u] != pointer) continue;
      taint = graphics_load_destination(opcode, mode);
      if (!taint) continue;
      sink = load_feeds_graphics_store_steps(a, bi, off, taint, max_steps);
      if (!sink) sink = graphics_buffer_stage_sink(a, bi, off, taint);
      sinks |= sink;
   }
   return sinks;
}

static unsigned graphics_pointer_sink_mask(const analysis_t *a, size_t bi,
                                           uint8_t pointer)
{
   return graphics_pointer_sink_mask_steps(a, bi, pointer,
                                           GRAPHICS_DEPENDENCY_STEPS);
}

/* Recognize a common 2600 graphics-pointer construction:
 *
 *     LDA low_table,X/Y
 *     STA ptr
 *     LDA #high
 *     STA ptr+1
 *
 * when ptr is subsequently used by an indirect-indexed load that feeds a TIA
 * graphics register. Enumerating the low-byte table recovers animation-frame
 * bases even when the runtime index is not statically known. A constant stride
 * between low bytes is strong evidence for the frame height. */
static void detect_graphics_low_pointer_tables(analysis_t *a, size_t bi)
{
   bank_t *b = &a->banks[bi];
   size_t off;
   for (off = 0; off < b->size; ++off) {
      uint8_t opcode;
      address_mode_t mode;
      uint16_t table_addr;
      size_t table_off;
      size_t p1, p2, p3;
      uint8_t pointer, high;
      size_t count, i;
      unsigned pointer_sinks;
      unsigned stride = 0;
      uint8_t first_low;

      if (!(b->roles[off] & ROLE_CODE_START) || b->inst_len[off] != 3u) continue;
      opcode = b->inst_opcode[off];
      if (strcmp(opcode_mnemonics[opcode], "LDA") != 0) continue;
      mode = (address_mode_t)opcode_modes[opcode];
      if (mode != AM_ABSOLUTE_X && mode != AM_ABSOLUTE_Y) continue;
      table_addr = (uint16_t)(a->rom[b->file_offset + off + 1u] |
                    ((uint16_t)a->rom[b->file_offset + off + 2u] << 8));
      if (!graphics_definite_rom_offset(a, b, table_addr, &table_off)) continue;

      p1 = off + 3u;
      if (p1 >= b->size || !(b->roles[p1] & ROLE_CODE_START) ||
          b->inst_len[p1] != 2u || b->inst_opcode[p1] != 0x85u)
         continue; /* STA zp */
      pointer = a->rom[b->file_offset + p1 + 1u];
      pointer_sinks = graphics_pointer_sink_mask(a, bi, pointer);
      if (!pointer_sinks) continue;

      p2 = p1 + 2u;
      p3 = p2 + 2u;
      if (p3 >= b->size || !(b->roles[p2] & ROLE_CODE_START) ||
          b->inst_len[p2] != 2u || b->inst_opcode[p2] != 0xa9u ||
          !(b->roles[p3] & ROLE_CODE_START) || b->inst_len[p3] != 2u ||
          b->inst_opcode[p3] != 0x85u ||
          a->rom[b->file_offset + p3 + 1u] != (uint8_t)(pointer + 1u))
         continue;
      high = a->rom[b->file_offset + p2 + 1u];

      count = 0;
      while (table_off + count < b->size && count < 32u) {
         size_t q = table_off + count;
         if (count != 0u &&
             (b->roles[q] & (ROLE_CODE_START | ROLE_VECTOR | ROLE_LABEL)))
            break;
         ++count;
      }
      if (count < 2u) continue;
      first_low = a->rom[b->file_offset + table_off];
      stride = (unsigned)(uint8_t)(a->rom[b->file_offset + table_off + 1u] - first_low);
      if (stride == 0u || stride > 64u) stride = 0u;
      if (stride) {
         for (i = 2u; i < count; ++i) {
            uint8_t prev = a->rom[b->file_offset + table_off + i - 1u];
            uint8_t cur = a->rom[b->file_offset + table_off + i];
            if ((unsigned)(uint8_t)(cur - prev) != stride) {
               stride = 0u;
               break;
            }
         }
      }

      for (i = 0u; i < count; ++i) {
         uint8_t low = a->rom[b->file_offset + table_off + i];
         uint16_t target = (uint16_t)(low | ((uint16_t)high << 8));
         size_t target_off;
         if (!graphics_definite_rom_offset(a, b, target, &target_off)) continue;
         mark_label(b, target_off);
         mark_graphics_count_sink(b, target_off, stride ? stride : 8u,
                                  pointer_sinks);
      }
   }
}

/* A six-character score renderer can also be used as a wide bitmap renderer:
 * an initialization loop writes evenly spaced low bytes into an interleaved
 * zero-page pointer block, while the corresponding high bytes remain fixed.
 * When every pointer is later consumed through (zp),Y into GRP0/GRP1, the ROM
 * bytes are not independent glyphs: they are vertical 8-bit strips of one
 * wider composite image.  Recover that stronger structure so presentation can
 * show the whole image and can classify every byte as player graphics. */
static int composite_rows_descend(const analysis_t *a, size_t bi,
                                  uint8_t pointer_base, unsigned strips)
{
   const bank_t *b = &a->banks[bi];
   size_t off;
   for (off = 0u; off < b->size; ++off) {
      uint8_t counter;
      size_t p;
      unsigned steps;
      int saw_group_load = 0;
      if (!(b->roles[off] & ROLE_CODE_START) || b->inst_len[off] != 2u ||
          b->inst_opcode[off] != 0xa4u) /* LDY zp */
         continue;
      counter = a->rom[b->file_offset + off + 1u];
      p = off + 2u;
      for (steps = 0u; steps < 48u && p < b->size; ++steps) {
         uint8_t op;
         address_mode_t mode;
         unsigned len;
         uint16_t operand = 0u;
         if (!(b->roles[p] & ROLE_CODE_START)) break;
         op = b->inst_opcode[p];
         len = b->inst_len[p];
         if (!len || p + len > b->size) break;
         mode = (address_mode_t)opcode_modes[op];
         if (len >= 2u) operand = a->rom[b->file_offset + p + 1u];
         if (mode == AM_INDIRECT_INDEXED &&
             (uint8_t)operand >= pointer_base &&
             (uint8_t)operand <= (uint8_t)(pointer_base + 2u * (strips - 1u)) &&
             (((uint8_t)operand - pointer_base) & 1u) == 0u)
            saw_group_load = 1;
         if (op == 0xc6u && len == 2u &&
             a->rom[b->file_offset + p + 1u] == counter) { /* DEC counter */
            size_t branch = p + 2u;
            size_t target;
            if (saw_group_load && branch < b->size &&
                (b->roles[branch] & ROLE_CODE_START) &&
                b->inst_opcode[branch] == 0x10u && /* BPL */
                graphics_relative_target(a, bi, branch, &target) && target == off)
               return 1;
         }
         if (instruction_flow(op) != FLOW_NEXT) break;
         p += len;
      }
   }
   return 0;
}

static void detect_composite_sprite_groups(
   analysis_t *a, size_t bi,
   const graphics_byte_domain_t seed[ZERO_PAGE_SIZE])
{
   bank_t *b = &a->banks[bi];
   size_t store_off;
   for (store_off = 0u; store_off < b->size; ++store_off) {
      size_t sec_off, sbc_off, dex1_off, dex2_off, branch_off, loop_start;
      size_t ldx_off, adc_off;
      uint8_t pointer_base, last_x, stride, last_low, first_low;
      unsigned strips, i;
      uint8_t high = 0u;
      size_t first_source = SIZE_MAX;
      int valid = 1;

      if (!(b->roles[store_off] & ROLE_CODE_START) ||
          b->inst_len[store_off] != 2u || b->inst_opcode[store_off] != 0x95u)
         continue; /* STA zp,X */
      pointer_base = a->rom[b->file_offset + store_off + 1u];
      sec_off = store_off + 2u;
      sbc_off = sec_off + 1u;
      dex1_off = sbc_off + 2u;
      dex2_off = dex1_off + 1u;
      branch_off = dex2_off + 1u;
      if (branch_off + 2u > b->size ||
          !(b->roles[sec_off] & ROLE_CODE_START) || b->inst_opcode[sec_off] != 0x38u ||
          !(b->roles[sbc_off] & ROLE_CODE_START) || b->inst_len[sbc_off] != 2u ||
          b->inst_opcode[sbc_off] != 0xe9u ||
          !(b->roles[dex1_off] & ROLE_CODE_START) || b->inst_opcode[dex1_off] != 0xcau ||
          !(b->roles[dex2_off] & ROLE_CODE_START) || b->inst_opcode[dex2_off] != 0xcau ||
          !(b->roles[branch_off] & ROLE_CODE_START) || b->inst_opcode[branch_off] != 0x10u ||
          !graphics_relative_target(a, bi, branch_off, &loop_start) ||
          loop_start > store_off || store_off - loop_start > 8u)
         continue;
      stride = a->rom[b->file_offset + sbc_off + 1u];
      if (stride < 8u || stride > 64u) continue;

      ldx_off = graphics_prev_instruction(b, loop_start);
      if (ldx_off == SIZE_MAX || b->inst_len[ldx_off] != 2u ||
          b->inst_opcode[ldx_off] != 0xa2u)
         continue; /* LDX #last-even-offset */
      last_x = a->rom[b->file_offset + ldx_off + 1u];
      if ((last_x & 1u) != 0u) continue;
      strips = (unsigned)last_x / 2u + 1u;
      if (strips < 2u || strips > 16u ||
          (unsigned)pointer_base + 2u * (strips - 1u) + 1u > 0xffu)
         continue;

      adc_off = graphics_prev_instruction(b, ldx_off);
      if (adc_off == SIZE_MAX || b->inst_len[adc_off] != 2u ||
          b->inst_opcode[adc_off] != 0x69u)
         continue; /* ADC #last-strip-low, after a bounded/common offset */
      last_low = a->rom[b->file_offset + adc_off + 1u];
      if ((unsigned)last_low < stride * (strips - 1u)) continue;
      first_low = (uint8_t)(last_low - stride * (strips - 1u));
      if ((unsigned)last_low + stride > 0x100u) continue;

      for (i = 0u; i < strips; ++i) {
         uint8_t pointer = (uint8_t)(pointer_base + 2u * i);
         graphics_byte_domain_t hd = graphics_zp_static_domain_before(
            a, bi, seed, (uint8_t)(pointer + 1u), store_off);
         unsigned sinks = graphics_pointer_sink_mask_steps(a, bi, pointer,
                                      GRAPHICS_COMPOSITE_DEPENDENCY_STEPS);
         uint16_t address;
         size_t source_off;
         if (hd.overflow || hd.count != 1u ||
             !(sinks & GRAPHICS_SINK_SPRITE) ||
             (sinks & GRAPHICS_SINK_PLAYFIELD)) {
            valid = 0;
            break;
         }
         if (i == 0u) high = hd.value[0];
         else if (hd.value[0] != high) {
            valid = 0;
            break;
         }
         address = (uint16_t)(((uint16_t)high << 8) |
                              (uint8_t)(first_low + stride * i));
         if (!graphics_definite_rom_offset(a, b, address, &source_off) ||
             source_off + stride > b->size) {
            valid = 0;
            break;
         }
         if (i == 0u) first_source = source_off;
      }
      if (!valid || first_source == SIZE_MAX) continue;

      for (i = 0u; i < strips; ++i) {
         uint8_t pointer = (uint8_t)(pointer_base + 2u * i);
         unsigned sinks = graphics_pointer_sink_mask(a, bi, pointer);
         uint16_t address = (uint16_t)(((uint16_t)high << 8) |
                            (uint8_t)(first_low + stride * i));
         size_t source_off;
         if (!graphics_definite_rom_offset(a, b, address, &source_off)) break;
         mark_label(b, source_off);
         mark_graphics_count_sink(b, source_off, stride,
                                  sinks & GRAPHICS_SINK_SPRITE);
      }
      if (i != strips) continue;
      b->composite_strips[first_source] = (uint8_t)strips;
      b->composite_height[first_source] = stride;
      b->composite_reverse_rows[first_source] =
         composite_rows_descend(a, bi, pointer_base, strips) ? 1u : 0u;
   }
}

static unsigned popcount8(uint8_t value)
{
   unsigned n = 0;
   while (value) {
      n += value & 1u;
      value >>= 1;
   }
   return n;
}

static int looks_like_8x8_glyph(const analysis_t *a, const bank_t *b,
                                size_t start)
{
   unsigned i;
   unsigned nontrivial = 0;
   unsigned repeated = 0;
   unsigned transitions = 0;
   unsigned pixels = 0;
   if (start + 8u > b->size) return 0;
   for (i = 0; i < 8u; ++i) {
      uint8_t v = a->rom[b->file_offset + start + i];
      if ((b->roles[start + i] & ROLE_VECTOR) || instruction_can_emit(b, start + i)) return 0;
      if (v != 0x00u && v != 0xffu) ++nontrivial;
      pixels += popcount8(v);
      if (i) {
         uint8_t prev = a->rom[b->file_offset + start + i - 1u];
         transitions += popcount8((uint8_t)(prev ^ v));
         if (prev == v) ++repeated;
      }
   }
   return nontrivial >= 6u && repeated >= 1u && repeated <= 5u &&
          pixels >= 10u && pixels <= 48u &&
          transitions >= 4u && transitions <= 20u;
}

/* Provenance is preferable, but long fixed-height font tables can be
 * unmistakable even when their runtime pointer arithmetic is too dynamic to
 * recover statically. Require at least eight consecutive address-aligned 8x8
 * glyph-like blocks. Bytes already proven as graphics are allowed inside the
 * run: partial pointer provenance must not prevent structural recognition from
 * extending through the rest of one coherent table. This is deliberately much
 * stricter than recognizing one bitmap-shaped object and has negligible
 * random-data false positives. */
static void detect_structural_8x8_fonts(analysis_t *a, size_t bi)
{
   bank_t *b = &a->banks[bi];
   size_t off;
   for (off = 0; off + 64u <= b->size; ) {
      size_t run = 0;
      uint16_t address = (uint16_t)(b->origin + (uint16_t)off);
      if ((address & 7u) != 0u ||
          !looks_like_8x8_glyph(a, b, off)) {
         ++off;
         continue;
      }
      while (off + (run + 1u) * 8u <= b->size &&
             looks_like_8x8_glyph(a, b, off + run * 8u))
         ++run;
      if (run >= 8u) {
         size_t i;
         b->font_start[off] = 1;
         b->font_len[off] = (uint16_t)(run * 8u);
         for (i = 0; i < run * 8u; ++i) b->graphics[off + i] = 1;
         off += run * 8u;
      }
      else ++off;
   }
}

typedef struct {
   uint8_t known;
   uint8_t first_index;
   uint16_t count;
} graphics_index_span_t;

static graphics_index_reg_t graphics_source_index(address_mode_t mode)
{
   if (mode == AM_ABSOLUTE_X || mode == AM_INDEXED_INDIRECT)
      return GRAPHICS_INDEX_X;
   if (mode == AM_ABSOLUTE_Y || mode == AM_INDIRECT_INDEXED)
      return GRAPHICS_INDEX_Y;
   return GRAPHICS_INDEX_NONE;
}

static int graphics_reg_write_kind(uint8_t opcode, graphics_index_reg_t reg)
{
   if (reg == GRAPHICS_INDEX_X) {
      if (opcode == 0xa2u || opcode == 0xa6u || opcode == 0xb6u ||
          opcode == 0xaeu || opcode == 0xbeu || opcode == 0xaau ||
          opcode == 0xbau || opcode == 0xe8u || opcode == 0xcau)
         return 1;
   }
   else if (reg == GRAPHICS_INDEX_Y) {
      if (opcode == 0xa0u || opcode == 0xa4u || opcode == 0xb4u ||
          opcode == 0xacu || opcode == 0xbcu || opcode == 0xa8u ||
          opcode == 0xc8u || opcode == 0x88u)
         return 1;
   }
   return 0;
}

static int graphics_immediate_index_before(const analysis_t *a, size_t bi,
                                           size_t before,
                                           graphics_index_reg_t reg,
                                           uint8_t *value)
{
   const bank_t *b = &a->banks[bi];
   size_t begin = before > 32u ? before - 32u : 0u;
   size_t off;
   int known = 0;
   uint8_t v = 0u;
   for (off = begin; off < before; ++off) {
      uint8_t op;
      if (!(b->roles[off] & ROLE_CODE_START) || !b->inst_len[off] ||
          off + b->inst_len[off] > before)
         continue;
      op = b->inst_opcode[off];
      if ((reg == GRAPHICS_INDEX_X && op == 0xa2u) ||
          (reg == GRAPHICS_INDEX_Y && op == 0xa0u)) {
         if (b->inst_len[off] != 2u) continue;
         v = a->rom[b->file_offset + off + 1u];
         known = 1;
      }
      else if (graphics_reg_write_kind(op, reg))
         known = 0;
   }
   if (known && value) *value = v;
   return known;
}

static int graphics_relative_target(const analysis_t *a, size_t bi, size_t off,
                                    size_t *target_off)
{
   const bank_t *b = &a->banks[bi];
   uint16_t pc, target;
   if (off + 1u >= b->size || !(b->roles[off] & ROLE_CODE_START) ||
       b->inst_len[off] != 2u ||
       (address_mode_t)opcode_modes[b->inst_opcode[off]] != AM_RELATIVE)
      return 0;
   pc = (uint16_t)(b->origin + (uint16_t)off);
   target = (uint16_t)(pc + 2u +
            (int8_t)a->rom[b->file_offset + off + 1u]);
   if (target < b->origin ||
       (uint32_t)target >= (uint32_t)b->origin + (uint32_t)b->size)
      return 0;
   *target_off = (size_t)(target - b->origin);
   return 1;
}

static int graphics_find_back_edge(const analysis_t *a, size_t bi,
                                   size_t load_off, size_t *loop_start,
                                   size_t *branch_off)
{
   const bank_t *b = &a->banks[bi];
   size_t p = load_off;
   unsigned steps;
   for (steps = 0u; steps < 24u && p < b->size; ++steps) {
      unsigned len;
      size_t target;
      if (!(b->roles[p] & ROLE_CODE_START)) return 0;
      len = b->inst_len[p];
      if (!len || p + len > b->size) return 0;
      if (instruction_flow(b->inst_opcode[p]) == FLOW_BRANCH &&
          graphics_relative_target(a, bi, p, &target) &&
          target <= load_off && load_off - target <= 24u) {
         *loop_start = target;
         *branch_off = p;
         return 1;
      }
      p += len;
   }
   return 0;
}

static int graphics_loop_control_count(const analysis_t *a, size_t bi,
                                       size_t loop_start, size_t branch_off,
                                       uint16_t *count)
{
   const bank_t *b = &a->banks[bi];
   size_t prev = graphics_prev_instruction(b, branch_off);
   uint8_t bop = b->inst_opcode[branch_off];
   uint8_t init;
   graphics_index_reg_t reg = GRAPHICS_INDEX_NONE;
   int direction = 0;
   if (prev == SIZE_MAX) return 0;
   if (b->inst_opcode[prev] == 0xcau || b->inst_opcode[prev] == 0x88u) {
      reg = b->inst_opcode[prev] == 0xcau ? GRAPHICS_INDEX_X : GRAPHICS_INDEX_Y;
      direction = -1;
      if (!graphics_immediate_index_before(a, bi, loop_start, reg, &init)) return 0;
      if (bop == 0x10u && init <= 0x7fu) {
         *count = (uint16_t)init + 1u;
         return *count != 0u;
      }
      if (bop == 0xd0u && init != 0u) {
         *count = init;
         return 1;
      }
   }
   if ((b->inst_opcode[prev] == 0xe0u || b->inst_opcode[prev] == 0xc0u) &&
       b->inst_len[prev] == 2u) {
      size_t update = graphics_prev_instruction(b, prev);
      uint8_t limit = a->rom[b->file_offset + prev + 1u];
      if (update == SIZE_MAX) return 0;
      if (b->inst_opcode[prev] == 0xe0u) reg = GRAPHICS_INDEX_X;
      else reg = GRAPHICS_INDEX_Y;
      if ((reg == GRAPHICS_INDEX_X && b->inst_opcode[update] == 0xe8u) ||
          (reg == GRAPHICS_INDEX_Y && b->inst_opcode[update] == 0xc8u))
         direction = 1;
      else if ((reg == GRAPHICS_INDEX_X && b->inst_opcode[update] == 0xcau) ||
               (reg == GRAPHICS_INDEX_Y && b->inst_opcode[update] == 0x88u))
         direction = -1;
      else return 0;
      if (!graphics_immediate_index_before(a, bi, loop_start, reg, &init)) return 0;
      if (direction > 0 && limit > init && (bop == 0xd0u || bop == 0x90u)) {
         *count = (uint16_t)(limit - init);
         return 1;
      }
      if (direction < 0 && init > limit && bop == 0xd0u) {
         *count = (uint16_t)(init - limit);
         return 1;
      }
   }
   return 0;
}

static int graphics_source_update(const bank_t *b, size_t load_off,
                                  size_t branch_off,
                                  graphics_index_reg_t reg, int *direction)
{
   size_t p = load_off;
   int found = 0;
   int dir = 0;
   while (p < branch_off) {
      uint8_t op;
      unsigned len;
      if (!(b->roles[p] & ROLE_CODE_START)) return 0;
      len = b->inst_len[p];
      if (!len || p + len > b->size) return 0;
      op = b->inst_opcode[p];
      if ((reg == GRAPHICS_INDEX_X && (op == 0xe8u || op == 0xcau)) ||
          (reg == GRAPHICS_INDEX_Y && (op == 0xc8u || op == 0x88u))) {
         int this_dir = (op == 0xe8u || op == 0xc8u) ? 1 : -1;
         if (found || (dir && dir != this_dir)) return 0;
         found = 1;
         dir = this_dir;
      }
      else if (p != load_off && graphics_reg_write_kind(op, reg))
         return 0;
      p += len;
   }
   if (!found) return 0;
   *direction = dir;
   return 1;
}

static int graphics_source_forward_exit_count(const analysis_t *a, size_t bi,
                                              size_t load_off,
                                              size_t back_branch_off,
                                              graphics_index_reg_t reg,
                                              uint8_t init, uint16_t *count)
{
   const bank_t *b = &a->banks[bi];
   size_t p = load_off;
   while (p < back_branch_off) {
      unsigned len;
      uint8_t op;
      size_t next, target;
      int dec = 0, inc = 0;
      if (!(b->roles[p] & ROLE_CODE_START)) return 0;
      len = b->inst_len[p];
      if (!len || p + len > b->size) return 0;
      op = b->inst_opcode[p];
      dec = (reg == GRAPHICS_INDEX_X && op == 0xcau) ||
            (reg == GRAPHICS_INDEX_Y && op == 0x88u);
      inc = (reg == GRAPHICS_INDEX_X && op == 0xe8u) ||
            (reg == GRAPHICS_INDEX_Y && op == 0xc8u);
      next = p + len;
      if ((dec || inc) && next < b->size &&
          (b->roles[next] & ROLE_CODE_START) &&
          instruction_flow(b->inst_opcode[next]) == FLOW_BRANCH &&
          graphics_relative_target(a, bi, next, &target) &&
          target > back_branch_off) {
         uint8_t bop = b->inst_opcode[next];
         if (dec && bop == 0x30u && init <= 0x7fu) {
            *count = (uint16_t)init + 1u;
            return 1;
         }
         if (dec && bop == 0xf0u && init != 0u) {
            *count = init;
            return 1;
         }
         if (inc && bop == 0x30u && init < 0x80u) {
            *count = (uint16_t)(0x80u - init);
            return 1;
         }
      }
      p = next;
   }
   return 0;
}

static graphics_index_span_t infer_graphics_index_span(const analysis_t *a,
                                                        size_t bi,
                                                        size_t load_off,
                                                        address_mode_t mode)
{
   const bank_t *b = &a->banks[bi];
   graphics_index_span_t span;
   graphics_index_reg_t source_reg = graphics_source_index(mode);
   size_t loop_start, branch_off;
   uint8_t init;
   uint16_t count = 0u;
   int direction;
   memset(&span, 0, sizeof(span));
   if (source_reg == GRAPHICS_INDEX_NONE) return span;
   if (!graphics_find_back_edge(a, bi, load_off, &loop_start, &branch_off)) return span;
   if (!graphics_immediate_index_before(a, bi, loop_start, source_reg, &init)) return span;
   if (!graphics_source_update(b, load_off, branch_off, source_reg, &direction)) return span;
   if (!graphics_source_forward_exit_count(a, bi, load_off, branch_off,
                                           source_reg, init, &count) &&
       !graphics_loop_control_count(a, bi, loop_start, branch_off, &count))
      return span;
   if (!count || count > 256u) return span;
   if (direction < 0) {
      if ((uint16_t)init + 1u < count) return span;
      span.first_index = (uint8_t)(init - (uint8_t)(count - 1u));
   }
   else {
      if ((uint16_t)init + count - 1u > 255u) return span;
      span.first_index = init;
   }
   span.count = count;
   span.known = 1u;
   return span;
}

static int graphics_riot_buffer_feeds_sprite(const analysis_t *a, size_t bi,
                                             uint8_t address)
{
   const bank_t *b = &a->banks[bi];
   size_t off;
   for (off = 0u; off < b->size; ++off) {
      uint8_t op;
      address_mode_t mode;
      uint16_t operand;
      unsigned taint = 0u;
      const char *mnemonic;
      if (!(b->roles[off] & ROLE_CODE_START) || b->inst_len[off] < 2u) continue;
      op = b->inst_opcode[off];
      mode = (address_mode_t)opcode_modes[op];
      if (mode != AM_ZERO_PAGE && mode != AM_ZERO_PAGE_X && mode != AM_ZERO_PAGE_Y)
         continue;
      operand = a->rom[b->file_offset + off + 1u];
      if ((uint8_t)operand != address) continue;
      mnemonic = opcode_mnemonics[op];
      if (strcmp(mnemonic, "LDA") == 0) taint = GRAPHICS_TAINT_A;
      else if (strcmp(mnemonic, "LDX") == 0) taint = GRAPHICS_TAINT_X;
      else if (strcmp(mnemonic, "LDY") == 0) taint = GRAPHICS_TAINT_Y;
      if (taint && (load_feeds_graphics_store(a, bi, off, taint) &
                    GRAPHICS_SINK_SPRITE))
         return 1;
   }
   return 0;
}

static unsigned graphics_buffer_stage_sink(const analysis_t *a, size_t bi,
                                           size_t load_off,
                                           unsigned initial_taint)
{
   const bank_t *b = &a->banks[bi];
   size_t p = load_off;
   unsigned taint = initial_taint;
   unsigned steps;
   for (steps = 0u; steps < 6u; ++steps) {
      unsigned len;
      uint8_t op;
      address_mode_t mode;
      uint16_t operand = 0u;
      const char *mnemonic;
      unsigned source = 0u;
      if (p >= b->size || !(b->roles[p] & ROLE_CODE_START)) return 0u;
      len = b->inst_len[p];
      if (!len || p + len >= b->size) return 0u;
      p += len;
      if (!(b->roles[p] & ROLE_CODE_START)) return 0u;
      op = b->inst_opcode[p];
      mode = (address_mode_t)opcode_modes[op];
      mnemonic = opcode_mnemonics[op];
      if (b->inst_len[p] >= 2u) operand = a->rom[b->file_offset + p + 1u];
      if (mode == AM_ZERO_PAGE || mode == AM_ZERO_PAGE_X || mode == AM_ZERO_PAGE_Y) {
         if (strcmp(mnemonic, "STA") == 0) source = GRAPHICS_TAINT_A;
         else if (strcmp(mnemonic, "STX") == 0) source = GRAPHICS_TAINT_X;
         else if (strcmp(mnemonic, "STY") == 0) source = GRAPHICS_TAINT_Y;
         if (source && (source & taint) && (uint8_t)operand >= 0x80u &&
             graphics_riot_buffer_feeds_sprite(a, bi, (uint8_t)operand))
            return GRAPHICS_SINK_SPRITE;
      }
      if (instruction_flow(op) != FLOW_NEXT ||
          !advance_graphics_taint(op, mode, &taint) || !taint)
         return 0u;
   }
   return 0u;
}

/* Mark raw bytes with strong graphics provenance.  This is intentionally not a
 * blind bitmap-shape guess: an indexed/indirect ROM load into A/X/Y must feed
 * GRP0/GRP1 or PF0/PF1/PF2 along a short straight-line dependency chain.
 * Transfers and simple ALU/shift transforms retain provenance; calls, branches,
 * unknown opcodes, and unrelated loads stop it.  Exact index state marks one
 * byte; unresolved indices mark a bounded table candidate ending at the next
 * known code/vector/label boundary. */
static void detect_graphics_data(analysis_t *a)
{
   size_t bi;
   for (bi = 0; bi < a->bank_count; ++bi) {
      bank_t *b = &a->banks[bi];
      graphics_byte_domain_t pointer_seed[ZERO_PAGE_SIZE];
      size_t off;
      memset(pointer_seed, 0, sizeof(pointer_seed));
      graphics_collect_pointer_block_seeds(a, bi, pointer_seed);
      for (off = 0; off < b->size; ++off) {
         uint8_t opcode;
         address_mode_t mode;
         uint16_t operand;
         uint16_t effective;
         size_t source_off;
         int exact;
         unsigned load_taint;
         unsigned sink_kind;
         graphics_index_span_t span;
         if (!(b->roles[off] & ROLE_CODE_START) || !b->state_seen[off]) continue;
         opcode = b->inst_opcode[off];
         mode = (address_mode_t)opcode_modes[opcode];
         load_taint = graphics_load_destination(opcode, mode);
         if (!load_taint) continue;
         sink_kind = load_feeds_graphics_store(a, bi, off, load_taint);
         if (!sink_kind)
            sink_kind = graphics_buffer_stage_sink(a, bi, off, load_taint);
         if (!sink_kind) continue;
         operand = a->rom[b->file_offset + off + 1u];
         if (b->inst_len[off] >= 3u)
            operand |= (uint16_t)a->rom[b->file_offset + off + 2u] << 8;
         span = infer_graphics_index_span(a, bi, off, mode);

         /* Prefer a proven loop span over one path-local exact index value.  A
          * selected-hypothesis state can know the first iteration while the
          * loop as a whole consumes N rows. */
         if (span.known && (mode == AM_ABSOLUTE_X || mode == AM_ABSOLUTE_Y)) {
            uint16_t target = (uint16_t)(operand + span.first_index);
            if (graphics_definite_rom_offset(a, b, target, &source_off)) {
               if (sink_kind & GRAPHICS_SINK_SPRITE)
                  mark_sprite_count(b, source_off, span.count, off, sink_kind);
               else
                  mark_graphics_count_sink(b, source_off, span.count, sink_kind);
            }
            continue;
         }
         if (span.known && mode == AM_INDIRECT_INDEXED) {
            graphics_pointer_domain_t pointers = graphics_recover_pointer_domain(
               a, bi, pointer_seed, off, (uint8_t)operand);
            unsigned pi;
            for (pi = 0u; pi < pointers.count; ++pi) {
               uint16_t target = (uint16_t)(pointers.value[pi] + span.first_index);
               if (!graphics_definite_rom_offset(a, b, target, &source_off)) continue;
               mark_label(b, source_off);
               if (sink_kind & GRAPHICS_SINK_SPRITE)
                  mark_sprite_count(b, source_off, span.count, off, sink_kind);
               else
                  mark_graphics_count_sink(b, source_off, span.count, sink_kind);
            }
            continue;
         }

         exact = resolve_effective_address(&b->states[off], mode, operand, &effective);
         if (mode == AM_ABSOLUTE) { exact = 1; effective = operand; }
         if (exact && graphics_definite_rom_offset(a, b, effective, &source_off)) {
            b->graphics[source_off] = 1u;
            b->graphics_sink[source_off] |= (uint8_t)sink_kind;
            continue;
         }
         if (mode == AM_ABSOLUTE_X || mode == AM_ABSOLUTE_Y) {
            if (graphics_definite_rom_offset(a, b, operand, &source_off))
               mark_graphics_range_sink(b, source_off, 32u, sink_kind);
         }
         else if (mode == AM_INDIRECT_INDEXED) {
            graphics_pointer_domain_t pointers = graphics_recover_pointer_domain(
               a, bi, pointer_seed, off, (uint8_t)operand);
            unsigned pi;
            for (pi = 0u; pi < pointers.count; ++pi) {
               uint16_t pointer = pointers.value[pi];
               uint16_t target = pointer;
               if (b->states[off].y_known)
                  target = (uint16_t)(pointer + b->states[off].y);
               if (!graphics_definite_rom_offset(a, b, target, &source_off)) continue;
               mark_label(b, source_off);
               if (b->states[off].y_known) {
                  b->graphics[source_off] = 1u;
                  b->graphics_sink[source_off] |= (uint8_t)sink_kind;
               }
               else mark_graphics_range_sink(b, source_off, 32u, sink_kind);
            }
         }
      }
      detect_graphics_low_pointer_tables(a, bi);
      detect_composite_sprite_groups(a, bi, pointer_seed);
      detect_structural_8x8_fonts(a, bi);
   }
}


static unsigned color_store_source(const analysis_t *a, size_t bi,
                                   size_t off, unsigned *sink_kind)
{
   const bank_t *b = &a->banks[bi];
   uint8_t opcode;
   address_mode_t mode;
   uint16_t operand;
   hw_symbol_t hw;
   const char *mnemonic;
   unsigned source;
   if (sink_kind) *sink_kind = 0u;
   if (off >= b->size || !(b->roles[off] & ROLE_CODE_START)) return 0;
   opcode = b->inst_opcode[off];
   mnemonic = opcode_mnemonics[opcode];
   if (strcmp(mnemonic, "STA") == 0) source = GRAPHICS_TAINT_A;
   else if (strcmp(mnemonic, "STX") == 0) source = GRAPHICS_TAINT_X;
   else if (strcmp(mnemonic, "STY") == 0) source = GRAPHICS_TAINT_Y;
   else return 0;
   mode = (address_mode_t)opcode_modes[opcode];
   operand = b->inst_len[off] >= 2u ? a->rom[b->file_offset + off + 1u] : 0u;
   if (b->inst_len[off] >= 3u)
      operand |= (uint16_t)a->rom[b->file_offset + off + 2u] << 8;
   if (!hardware_symbol(opcode, mode, operand, &hw)) return 0;
   if (strcmp(hw.name, "COLUP0") == 0) {
      if (sink_kind) *sink_kind = COLOR_SINK_COLUP0;
   }
   else if (strcmp(hw.name, "COLUP1") == 0) {
      if (sink_kind) *sink_kind = COLOR_SINK_COLUP1;
   }
   else if (strcmp(hw.name, "COLUPF") == 0 || strcmp(hw.name, "COLUBK") == 0) {
      if (sink_kind) *sink_kind = COLOR_SINK_OTHER;
   }
   else return 0;
   return source;
}

static unsigned load_feeds_color_store(const analysis_t *a, size_t bi,
                                       size_t off, unsigned initial_taint)
{
   const bank_t *b = &a->banks[bi];
   size_t p = off;
   unsigned steps;
   unsigned taint = initial_taint;
   for (steps = 0; steps < 8u; ++steps) {
      unsigned len;
      uint8_t opcode;
      address_mode_t mode;
      flow_kind_t flow;
      unsigned store_source;
      unsigned sink_kind = 0u;
      if (p >= b->size || !(b->roles[p] & ROLE_CODE_START)) return 0;
      len = b->inst_len[p];
      if (len == 0u || p + len >= b->size) return 0;
      p += len;
      if (!(b->roles[p] & ROLE_CODE_START)) return 0;
      store_source = color_store_source(a, bi, p, &sink_kind);
      if (store_source && (store_source & taint)) return sink_kind;
      opcode = b->inst_opcode[p];
      mode = (address_mode_t)opcode_modes[opcode];
      flow = instruction_flow(opcode);
      if (flow != FLOW_NEXT || !advance_graphics_taint(opcode, mode, &taint) ||
          taint == 0u)
         return 0;
   }
   return 0;
}

/* Mark color tables only when an indexed ROM load can be followed along a
 * short straight-line dependency chain into a TIA COLU* register.  Unlike
 * graphics rows, arbitrary palette-looking bytes are never enough by
 * themselves. */
static void detect_color_tables(analysis_t *a)
{
   size_t bi;
   for (bi = 0; bi < a->bank_count; ++bi) {
      bank_t *b = &a->banks[bi];
      size_t off;
      for (off = 0; off < b->size; ++off) {
         uint8_t opcode;
         address_mode_t mode;
         uint16_t operand;
         size_t source_off;
         unsigned span;
         graphics_index_span_t graphics_span;
         unsigned taint;
         unsigned color_sink;
         if (!(b->roles[off] & ROLE_CODE_START) || !b->state_seen[off]) continue;
         opcode = b->inst_opcode[off];
         mode = (address_mode_t)opcode_modes[opcode];
         if (mode != AM_ABSOLUTE_X && mode != AM_ABSOLUTE_Y) continue;
         taint = graphics_load_destination(opcode, mode);
         if (!taint) continue;
         color_sink = load_feeds_color_store(a, bi, off, taint);
         if (!color_sink) continue;
         operand = (uint16_t)(a->rom[b->file_offset + off + 1u] |
                  ((uint16_t)a->rom[b->file_offset + off + 2u] << 8));
         graphics_span = infer_graphics_index_span(a, bi, off, mode);
         if (!graphics_span.known) continue;
         span = graphics_span.count;
         if (!graphics_definite_rom_offset(
                a, b, (uint16_t)(operand + graphics_span.first_index),
                &source_off))
            continue;
         if (span < 3u || span > 32u || source_off + span > b->size) continue;
         if (b->roles[source_off] & (ROLE_CODE_START | ROLE_VECTOR)) continue;
         {
            unsigned i;
            int interior_boundary = 0;
            for (i = 1u; i < span; ++i) {
               if ((b->roles[source_off + i] & (ROLE_VECTOR | ROLE_CODE_START)) ||
                   b->graphics[source_off + i] || b->font_start[source_off + i]) {
                  interior_boundary = 1;
                  break;
               }
            }
            if (interior_boundary) continue;
         }
         b->color_start[source_off] = 1u;
         b->color_len[source_off] = (uint8_t)span;
         if (b->color_load_site[source_off] == SIZE_MAX &&
             b->color_sink[source_off] == 0u) {
            b->color_load_site[source_off] = off;
            b->color_sink[source_off] = (uint8_t)color_sink;
         }
         else if (b->color_sink[source_off] == 0xffu) {
            /* Already known ambiguous. */
         }
         else if (b->color_load_site[source_off] != off ||
                  b->color_sink[source_off] != color_sink) {
            b->color_load_site[source_off] = SIZE_MAX;
            b->color_sink[source_off] = 0xffu;
         }
         mark_label(b, source_off);
      }
   }
}

typedef struct {
   uint8_t known;
   graphics_index_reg_t reg;
   size_t loop_start;
   size_t branch_off;
   uint8_t first_index;
   uint16_t count;
} graphics_loop_signature_t;

static graphics_loop_signature_t graphics_loop_signature(const analysis_t *a,
                                                          size_t bi,
                                                          size_t load_off)
{
   graphics_loop_signature_t sig;
   const bank_t *b = &a->banks[bi];
   address_mode_t mode;
   graphics_index_span_t span;
   memset(&sig, 0, sizeof(sig));
   if (load_off >= b->size || !(b->roles[load_off] & ROLE_CODE_START)) return sig;
   mode = (address_mode_t)opcode_modes[b->inst_opcode[load_off]];
   sig.reg = graphics_source_index(mode);
   if (sig.reg == GRAPHICS_INDEX_NONE) return sig;
   span = infer_graphics_index_span(a, bi, load_off, mode);
   if (!span.known ||
       !graphics_find_back_edge(a, bi, load_off, &sig.loop_start, &sig.branch_off))
      return sig;
   sig.first_index = span.first_index;
   sig.count = span.count;
   sig.known = 1u;
   return sig;
}

static int player_color_sinks_match(unsigned sprite_sink, unsigned color_sink)
{
   return (sprite_sink == GRAPHICS_SINK_GRP0 && color_sink == COLOR_SINK_COLUP0) ||
          (sprite_sink == GRAPHICS_SINK_GRP1 && color_sink == COLOR_SINK_COLUP1);
}

/* Associate a sprite bitmap with a per-row player-color table only when both
 * independent provenance passes describe the same indexed kernel loop.  This
 * is deliberately stronger than equal length or physical adjacency: the same
 * X/Y register, back-edge, row interval, and corresponding player TIA sinks
 * must all agree.  Ambiguous many-to-one cases stay independently annotated. */
static void detect_parallel_sprite_color_tables(analysis_t *a)
{
   size_t bi;
   for (bi = 0u; bi < a->bank_count; ++bi) {
      bank_t *b = &a->banks[bi];
      size_t *sprite_list;
      uint16_t *sprite_match_count;
      size_t sprite_count = 0u;
      size_t color_off;
      size_t i;

      sprite_list = (size_t *)malloc(b->size * sizeof(*sprite_list));
      sprite_match_count = (uint16_t *)calloc(b->size, sizeof(*sprite_match_count));
      if (!sprite_list || !sprite_match_count) {
         free(sprite_list);
         free(sprite_match_count);
         continue;
      }
      for (i = 0u; i < b->size; ++i) {
         if (b->sprite_height[i] && b->sprite_load_site[i] != SIZE_MAX &&
             (b->sprite_sink[i] == GRAPHICS_SINK_GRP0 ||
              b->sprite_sink[i] == GRAPHICS_SINK_GRP1))
            sprite_list[sprite_count++] = i;
      }
      for (color_off = 0u; color_off < b->size; ++color_off) {
         graphics_loop_signature_t color_sig;
         size_t match = SIZE_MAX;
         unsigned matches = 0u;
         if (!b->color_start[color_off] ||
             b->color_load_site[color_off] == SIZE_MAX ||
             (b->color_sink[color_off] != COLOR_SINK_COLUP0 &&
              b->color_sink[color_off] != COLOR_SINK_COLUP1))
            continue;
         color_sig = graphics_loop_signature(a, bi, b->color_load_site[color_off]);
         if (!color_sig.known || color_sig.count != b->color_len[color_off]) continue;
         for (i = 0u; i < sprite_count; ++i) {
            graphics_loop_signature_t sprite_sig;
            size_t sprite_off = sprite_list[i];
            if (!player_color_sinks_match(b->sprite_sink[sprite_off],
                                          b->color_sink[color_off]) ||
                b->sprite_height[sprite_off] != b->color_len[color_off])
               continue;
            sprite_sig = graphics_loop_signature(a, bi, b->sprite_load_site[sprite_off]);
            if (!sprite_sig.known || sprite_sig.reg != color_sig.reg ||
                sprite_sig.loop_start != color_sig.loop_start ||
                sprite_sig.branch_off != color_sig.branch_off ||
                sprite_sig.first_index != color_sig.first_index ||
                sprite_sig.count != color_sig.count)
               continue;
            match = sprite_off;
            ++matches;
            if (sprite_match_count[sprite_off] != UINT16_MAX)
               ++sprite_match_count[sprite_off];
         }
         if (matches == 1u && match != SIZE_MAX)
            b->color_sprite_pair[color_off] = match;
      }

      /* Require mutual uniqueness.  A color table that could describe two
       * sprites, or a sprite that could use two color tables, remains useful
       * independent evidence but is not called a pair. */
      for (color_off = 0u; color_off < b->size; ++color_off) {
         size_t match = b->color_sprite_pair[color_off];
         if (match >= b->size) continue;
         if (sprite_match_count[match] == 1u) {
            b->sprite_color_pair[match] = color_off;
            mark_label(b, match);
            mark_label(b, color_off);
         }
         else
            b->color_sprite_pair[color_off] = SIZE_MAX;
      }
      free(sprite_list);
      free(sprite_match_count);
   }
}

/* Require real pointer-construction data flow before presenting bytes as an
 * interleaved little-endian pointer table.  The conservative pattern is the
 * common 6502 sequence
 *
 *     LDA table,X/Y ; STA zp
 *     LDA table+1,X/Y ; STA zp+1
 *
 * (or the high/low stores in the reverse order).  Merely finding words whose
 * numeric values happen to name meaningful ROM addresses is not sufficient;
 * ordinary byte tables routinely contain such coincidences. */
static int pointer_table_has_builder(const analysis_t *a, size_t bi, size_t table_off)
{
   const bank_t *b = &a->banks[bi];
   uint16_t base = (uint16_t)(b->origin + (uint16_t)table_off);
   size_t pc;
   for (pc = 0; pc + 10u <= b->size; ++pc) {
      uint8_t load1, load2, store1, store2;
      uint16_t op1, op2;
      uint8_t zp1, zp2;
      size_t p1, p2, p3;
      if (!(b->roles[pc] & ROLE_CODE_START)) continue;
      load1 = b->inst_opcode[pc];
      if (load1 != 0xbdu && load1 != 0xb9u) continue; /* LDA abs,X/Y */
      if (b->inst_len[pc] != 3u) continue;
      op1 = read_word(a->rom + b->file_offset + pc + 1u);
      p1 = pc + 3u;
      if (p1 >= b->size || !(b->roles[p1] & ROLE_CODE_START)) continue;
      store1 = b->inst_opcode[p1];
      if (store1 != 0x85u || b->inst_len[p1] != 2u) continue; /* STA zp */
      zp1 = a->rom[b->file_offset + p1 + 1u];
      p2 = p1 + 2u;
      if (p2 >= b->size || !(b->roles[p2] & ROLE_CODE_START)) continue;

      /* Explicit table/table+1 accesses.  This proves pointer construction,
       * although presentation may still decline the .word form when the +1
       * operand creates an interior source label. */
      load2 = b->inst_opcode[p2];
      if (load2 == load1 && b->inst_len[p2] == 3u) {
         op2 = read_word(a->rom + b->file_offset + p2 + 1u);
         p3 = p2 + 3u;
         if (p3 < b->size && (b->roles[p3] & ROLE_CODE_START)) {
            store2 = b->inst_opcode[p3];
            if (store2 == 0x85u && b->inst_len[p3] == 2u) {
               zp2 = a->rom[b->file_offset + p3 + 1u];
               if (op1 == base && op2 == (uint16_t)(base + 1u) &&
                   zp2 == (uint8_t)(zp1 + 1u))
                  return 1;
               if (op1 == (uint16_t)(base + 1u) && op2 == base &&
                   zp1 == (uint8_t)(zp2 + 1u))
                  return 1;
            }
         }
      }

      /* Interleaved .word tables are commonly consumed by incrementing the
       * same index between low and high byte loads.  This form names only the
       * table boundary, so it is especially safe to present as .word data. */
      if ((load1 == 0xbdu && b->inst_opcode[p2] == 0xe8u) || /* INX */
          (load1 == 0xb9u && b->inst_opcode[p2] == 0xc8u)) { /* INY */
         size_t p_load2 = p2 + 1u;
         size_t p_store2;
         if (p_load2 >= b->size || !(b->roles[p_load2] & ROLE_CODE_START) ||
             b->inst_opcode[p_load2] != load1 || b->inst_len[p_load2] != 3u)
            continue;
         op2 = read_word(a->rom + b->file_offset + p_load2 + 1u);
         if (op1 != base || op2 != base) continue;
         p_store2 = p_load2 + 3u;
         if (p_store2 >= b->size || !(b->roles[p_store2] & ROLE_CODE_START) ||
             b->inst_opcode[p_store2] != 0x85u || b->inst_len[p_store2] != 2u)
            continue;
         zp2 = a->rom[b->file_offset + p_store2 + 1u];
         if (zp2 == (uint8_t)(zp1 + 1u)) return 1;
      }
   }
   return 0;
}

/* Conservative little-endian pointer-table recognition.  Require at least
 * three consecutive words, an independently established table boundary, real
 * low/high pointer-construction data flow, and every word to resolve exactly
 * into this bank's runtime mapping. */
static void detect_pointer_tables(analysis_t *a)
{
   size_t bi;
   for (bi = 0; bi < a->bank_count; ++bi) {
      bank_t *b = &a->banks[bi];
      size_t off;
      for (off = 0; off + 6u <= b->size; ++off) {
         size_t words = 0;
         int referenced = 0;
         size_t p;
         /* A pointer table must begin at an independently established source
          * boundary.  ROLE_POSSIBLE alone is not enough: an indexed access to
          * the preceding table can make every following byte look possible and
          * otherwise lets a one-byte-shifted interpretation swallow a real
          * label inside a .word container. */
         if (!(b->roles[off] & ROLE_LABEL) ||
             b->pointer_start[off] || b->graphics[off] || b->color_start[off] ||
             instruction_can_emit(b, off) || (b->roles[off] & ROLE_VECTOR) ||
             !pointer_table_has_builder(a, bi, off))
            continue;
         for (p = off; p + 1u < b->size && words < 32u; p += 2u) {
            uint16_t value;
            size_t toff;
            uint16_t canonical;
            /* emit_pointer_table() emits each word as one indivisible source
             * container.  Never recognize a table across a label that must be
             * emitted at an interior byte or at a later word boundary. */
            if ((p != off && (b->roles[p] & ROLE_LABEL)) ||
                (b->roles[p + 1u] & ROLE_LABEL) ||
                b->graphics[p] || b->graphics[p + 1u] ||
                instruction_can_emit(b, p) || instruction_can_emit(b, p + 1u) ||
                (b->roles[p] & ROLE_VECTOR) || (b->roles[p + 1u] & ROLE_VECTOR))
               break;
            value = read_word(a->rom + b->file_offset + p);
            if (!cart_target_offset(b, value, &toff)) break;
            canonical = (uint16_t)(b->origin + (uint16_t)toff);
            if (canonical != value) break;
            /* A table may not create the evidence for its own targets.  Every
             * destination must already be independently meaningful; otherwise
             * random words in a cartridge window generate convincing nonsense. */
            if (!(b->roles[toff] & (ROLE_CODE_START | ROLE_DATA_READ | ROLE_LABEL)) &&
                !b->graphics[toff] && !b->font_start[toff])
               break;
            if ((b->roles[p] | b->roles[p + 1u]) & (ROLE_DATA_READ | ROLE_POSSIBLE))
               referenced = 1;
            ++words;
         }
         if (words >= 3u && referenced) {
            size_t i;
            b->pointer_start[off] = 1u;
            b->pointer_words[off] = (uint16_t)words;
            mark_label(b, off);
            for (i = 0; i < words; ++i) {
               uint16_t value = read_word(a->rom + b->file_offset + off + i * 2u);
               size_t toff;
               if (cart_target_offset(b, value, &toff)) mark_label(b, toff);
            }
            off += words * 2u - 1u;
         }
      }
   }
}

static void detect_analysis_tables(analysis_t *a)
{
   detect_color_tables(a);
   detect_parallel_sprite_color_tables(a);
   detect_pointer_tables(a);
}

static int ranges_overlap(size_t a0, size_t a1, size_t b0, size_t b1)
{
   return a0 <= b1 && b0 <= a1;
}

/* Manual presentation hints are authoritative over automatic pretty-printing,
 * but never over established executable bytes.  Cancel any inferred table that
 * would otherwise swallow a manual range; the underlying roles/bytes remain. */
static void cancel_auto_presentations(bank_t *b, size_t first, size_t last)
{
   size_t p;
   for (p = 0; p < b->size; ++p) {
      if (b->pointer_start[p] && !b->pointer_manual[p]) {
         size_t end = p + (size_t)b->pointer_words[p] * 2u;
         if (end != 0u && ranges_overlap(first, last, p, end - 1u)) {
            b->pointer_start[p] = 0u;
            b->pointer_words[p] = 0u;
         }
      }
      if (b->color_start[p]) {
         size_t end = p + (size_t)b->color_len[p];
         if (end != 0u && ranges_overlap(first, last, p, end - 1u)) {
            if (b->color_sprite_pair[p] < b->size)
               b->sprite_color_pair[b->color_sprite_pair[p]] = SIZE_MAX;
            b->color_start[p] = 0u;
            b->color_len[p] = 0u;
            b->color_load_site[p] = SIZE_MAX;
            b->color_sink[p] = 0u;
            b->color_sprite_pair[p] = SIZE_MAX;
         }
      }
   }
   for (p = first; p <= last; ++p) {
      if (b->sprite_color_pair[p] < b->size)
         b->color_sprite_pair[b->sprite_color_pair[p]] = SIZE_MAX;
      b->graphics[p] = 0u;
      b->sprite_height[p] = 0u;
      b->sprite_load_site[p] = SIZE_MAX;
      b->sprite_sink[p] = 0u;
      b->sprite_color_pair[p] = SIZE_MAX;
      b->font_start[p] = 0u;
      b->font_len[p] = 0u;
   }
}

static int manual_pointer_can_emit(const bank_t *b, size_t first, size_t last)
{
   size_t p;
   for (p = first; p <= last; ++p) {
      if (b->roles[p] & (ROLE_CODE_BYTE | ROLE_VECTOR)) return 0;
      /* Labels on word boundaries can be emitted between .word directives.
       * A label on the high byte of a word cannot be represented without
       * splitting the user's pointer-table presentation, so keep raw bytes. */
      if (p != first && (b->roles[p] & ROLE_LABEL) && ((p - first) & 1u))
         return 0;
   }
   return 1;
}

/* Apply semantic/presentation hints after automatic recognizers.  --table is a
 * generic definite-data table hint; --pointer additionally requests
 * little-endian .word presentation when that does not hide executable/vector
 * bytes or an odd-byte label.  Code and data remain non-exclusive. */
static int apply_semantic_hints(analysis_t *a, const options_t *opt)
{
   size_t i;
   for (i = 0; i < opt->table_count; ++i) {
      size_t bank, first, last, p;
      bank_t *b;
      if (!hint_range_offsets(a, "table", opt->table_specs[i],
                              &bank, &first, &last)) return 0;
      b = &a->banks[bank];
      for (p = first; p <= last; ++p) {
         if (b->manual_table_byte[p] || b->manual_pointer_byte[p]) {
            fprintf(stderr, "overlapping manual table/pointer hint '%s' in bank %zu\n",
                    opt->table_specs[i], bank);
            return 0;
         }
      }
      cancel_auto_presentations(b, first, last);
      mark_label(b, first);
      b->manual_table_start[first] = 1u;
      for (p = first; p <= last; ++p) {
         b->manual_table_byte[p] = 1u;
         b->roles[p] |= ROLE_DATA_READ;
      }
   }

   for (i = 0; i < opt->pointer_count; ++i) {
      size_t bank, first, last, p;
      size_t bytes;
      bank_t *b;
      if (!hint_range_offsets(a, "pointer", opt->pointer_specs[i],
                              &bank, &first, &last)) return 0;
      bytes = last - first + 1u;
      if (bytes < 2u || (bytes & 1u)) {
         fprintf(stderr,
                 "--pointer range '%s' must contain an even number of bytes\n",
                 opt->pointer_specs[i]);
         return 0;
      }
      b = &a->banks[bank];
      for (p = first; p <= last; ++p) {
         if (b->manual_table_byte[p] || b->manual_pointer_byte[p]) {
            fprintf(stderr, "overlapping manual table/pointer hint '%s' in bank %zu\n",
                    opt->pointer_specs[i], bank);
            return 0;
         }
      }
      cancel_auto_presentations(b, first, last);
      mark_label(b, first);
      b->manual_pointer_start[first] = 1u;
      for (p = first; p <= last; ++p) {
         b->manual_pointer_byte[p] = 1u;
         b->roles[p] |= ROLE_DATA_READ;
      }
      if (manual_pointer_can_emit(b, first, last)) {
         b->pointer_start[first] = 1u;
         b->pointer_words[first] = (uint16_t)(bytes / 2u);
         b->pointer_manual[first] = 1u;
      }
   }
   return 1;
}

static void emit_dynamic_control_comment(FILE *fp, const analysis_t *a,
                                         size_t bi, uint8_t opcode,
                                         uint16_t operand)
{
   const bank_t *b = &a->banks[bi];
   flow_kind_t flow = instruction_flow(opcode);
   if (a->mapper == MAP_OMNI) {
      uint16_t target = operand;
      size_t bank, off;
      if (flow == FLOW_JMP_INDIRECT) {
         uint16_t hi_addr = (uint16_t)((operand & 0xff00u) | ((operand + 1u) & 0xffu));
         uint8_t lo, hi;
         if (!mapped_rom_byte(a, bi, 0u, operand, &lo, NULL, NULL) ||
             !mapped_rom_byte(a, bi, 0u, hi_addr, &hi, NULL, NULL)) {
            fputs("    ; indirect control-transfer destination not fixed in ROM", fp);
            return;
         }
         target = (uint16_t)(lo | ((uint16_t)hi << 8));
      }
      if ((flow == FLOW_JSR || flow == FLOW_JMP_ABSOLUTE || flow == FLOW_JMP_INDIRECT) &&
          !omni_map_rom(a, target, &bank, &off))
         fputs("    ; control transfer leaves statically decoded cartridge ROM", fp);
      return;
   }
   if (flow == FLOW_JSR || flow == FLOW_JMP_ABSOLUTE) {
      size_t toff;
      if (!cart_target_offset(b, operand, &toff) ||
          (rom_offset_hidden(a, toff)))
         fputs("    ; control transfer leaves statically decoded cartridge ROM", fp);
   }
   else if (flow == FLOW_JMP_INDIRECT) {
      uint16_t ptr = operand;
      uint16_t high_addr = (uint16_t)((ptr & 0xff00u) |
                           ((uint16_t)(ptr + 1u) & 0x00ffu));
      size_t loff, hoff;
      if (cart_target_offset(b, ptr, &loff) &&
          cart_target_offset(b, high_addr, &hoff)) {
         uint16_t target = (uint16_t)(a->rom[b->file_offset + loff] |
                           ((uint16_t)a->rom[b->file_offset + hoff] << 8));
         size_t toff;
         if (!cart_target_offset(b, target, &toff) ||
             (rom_offset_hidden(a, toff)))
            fputs("    ; indirect control transfer leaves statically decoded cartridge ROM", fp);
      }
      else {
         fputs("    ; indirect control-transfer destination unresolved", fp);
      }
   }
}

static void emit_omni_operand(FILE *fp, const analysis_t *a, uint16_t address)
{
   size_t bank, off;
   if (omni_map_rom(a, address, &bank, &off) && (a->banks[bank].roles[off] & ROLE_LABEL))
      print_exact_cart_reference(fp, a, bank, off);
   else
      fprintf(fp, "$%04X", address);
}

static void emit_instruction(FILE *fp, const analysis_t *a, size_t bi, size_t off)
{
   const bank_t *b = &a->banks[bi];
   uint8_t opcode = b->inst_opcode[off];
   address_mode_t mode = (address_mode_t)opcode_modes[opcode];
   const char *mn = opcode_mnemonics[opcode];
   const uint8_t *p = a->rom + b->file_offset + off;
   uint16_t operand = b->inst_len[off] >= 2u ? p[1] : 0;
   hw_symbol_t hw;
   int have_hw = 0;
   if (b->inst_len[off] >= 3u) operand |= (uint16_t)p[2] << 8;
   have_hw = presentation_hardware_symbol(opcode, mode, operand, &hw);

   fprintf(fp, "    %s", mn);
   if (mode == AM_RELATIVE) {
      uint16_t pc = (uint16_t)(b->origin + (uint16_t)off);
      uint16_t after = (uint16_t)(pc + 2u);
      uint16_t target = (uint16_t)(after + (int8_t)p[1]);
      int same = (after & 0xff00u) == (target & 0xff00u);
      fprintf(fp, ".%s $%04X", same ? "same" : "cross", target);
      /* Keep the target numeric even when we have a label.  vcsc-as starts
         forward conditional branches in long form and relaxes them later; a
         target at original displacement +125..+127 moves three bytes farther
         away while that provisional long form is present, so a label can make
         an originally valid short branch self-prevent relaxation.  The numeric
         runtime target is fixed and therefore preserves the original two-byte
         branch and its hard page contract exactly. */
      if (target >= b->origin &&
          (uint32_t)target < (uint32_t)b->origin + (uint32_t)b->size &&
          (b->roles[target - b->origin] & ROLE_LABEL)) {
         fputs("    ; target ", fp);
         print_label_name(fp, a, bi, (size_t)(target - b->origin));
      }
   }
   else {
      fprintf(fp, "%s", mode_suffix(opcode, mode, operand));
      switch (mode) {
      case AM_IMPLIED:
         break;
      case AM_ACCUMULATOR:
         fprintf(fp, " A");
         break;
      case AM_IMMEDIATE:
         fprintf(fp, " #$%02X", (unsigned)operand);
         break;
      case AM_ZERO_PAGE:
         fputc(' ', fp);
         if (have_hw) emit_hw_operand(fp, &hw, operand);
         else fprintf(fp, "$%02X", (unsigned)operand);
         break;
      case AM_ZERO_PAGE_X:
      case AM_ZERO_PAGE_Y:
         fputc(' ', fp);
         if (have_hw) emit_hw_operand(fp, &hw, operand);
         else fprintf(fp, "$%02X", (unsigned)operand);
         fprintf(fp, ",%c", mode == AM_ZERO_PAGE_X ? 'X' : 'Y');
         break;
      case AM_ABSOLUTE:
         fputc(' ', fp);
         if (have_hw) {
            emit_hw_operand(fp, &hw, operand);
         }
         else if (a->mapper == MAP_OMNI)
            emit_omni_operand(fp, a, operand);
         else if ((opcode == 0x4cu || opcode == 0x20u) &&
                  is_cart_address(operand)) {
            size_t toff = (size_t)(operand & (uint16_t)(b->size - 1u));
            uint16_t canonical = (uint16_t)(b->origin + (uint16_t)toff);
            if (toff < b->size && canonical == operand &&
                (b->roles[toff] & ROLE_LABEL))
               print_exact_cart_reference(fp, a, bi, toff);
            else
               fprintf(fp, "$%04X", operand);
         }
         else {
            size_t toff;
            uint16_t canonical;
            if (cart_target_offset(b, operand, &toff) &&
                (b->roles[toff] & ROLE_LABEL) &&
                (canonical = (uint16_t)(b->origin + (uint16_t)toff)) == operand)
               print_exact_cart_reference(fp, a, bi, toff);
            else
               fprintf(fp, "$%04X", operand);
         }
         break;
      case AM_ABSOLUTE_X:
      case AM_ABSOLUTE_Y: {
         size_t toff;
         uint16_t canonical;
         fputc(' ', fp);
         if (have_hw)
            emit_hw_operand(fp, &hw, operand);
         else if (a->mapper == MAP_OMNI)
            emit_omni_operand(fp, a, operand);
         else if (cart_target_offset(b, operand, &toff) &&
                  (b->roles[toff] & ROLE_LABEL) &&
                  (canonical = (uint16_t)(b->origin + (uint16_t)toff)) == operand)
            print_exact_cart_reference(fp, a, bi, toff);
         else
            fprintf(fp, "$%04X", operand);
         fprintf(fp, ",%c", mode == AM_ABSOLUTE_X ? 'X' : 'Y');
         break;
      }
      case AM_INDIRECT:
         if (a->mapper == MAP_OMNI) {
            fputs(" (", fp);
            emit_omni_operand(fp, a, operand);
            fputc(')', fp);
         }
         else fprintf(fp, " ($%04X)", operand);
         break;
      case AM_INDEXED_INDIRECT:
         fprintf(fp, " ($%02X,X)", (unsigned)operand);
         break;
      case AM_INDIRECT_INDEXED:
         fprintf(fp, " ($%02X),Y", (unsigned)operand);
         break;
      case AM_RELATIVE:
         break;
      }
   }
   if (have_hw && hw.mirrored)
      fprintf(fp, "    ; mirror of %s ($%04X)", hw.name, hw.canonical);
   else if (!have_hw)
      emit_hardware_rmw_comment(fp, opcode, mode, operand);
   if (a->mapper == MAP_GL && mode == AM_ABSOLUTE &&
       (opcode_memory_access(opcode) & ACCESS_READ)) {
      unsigned segment = 0u, selection = 0u;
      int write_mode = 0, prom_enabled = 0;
      if (gl_selector_config(operand, 0u, NULL, &segment, &selection, &write_mode)) {
         if (selection < 4u)
            fprintf(fp, "    ; GameLine read snoop: RIOT RAM mirror address; return value unknown; segment %u -> ROM bank %u",
                    segment, selection);
         else
            fprintf(fp, "    ; GameLine read snoop: RIOT RAM mirror address; return value unknown; segment %u -> RAM bank %u (%s mode)",
                    segment, selection - 4u, write_mode ? "write" : "read");
      }
      else if (gl_control_config(operand, 0u, NULL, &prom_enabled))
         fprintf(fp, "    ; GameLine control read: return value unknown; PROM overlay $1FC0-$1FDF %s",
                 prom_enabled ? "enabled" : "disabled");
   }
   if (mapper_is_wd_family(a->mapper) &&
       (mode == AM_ZERO_PAGE || mode == AM_ABSOLUTE) &&
       (opcode_memory_access(opcode) & ACCESS_READ)) {
      uint8_t config;
      if (wd_hotspot_config(operand, &config))
         fprintf(fp, "    ; %s selector -> arrangement %u (hardware-delayed)",
                 mapper_name(a->mapper),
                 (unsigned)config);
   }
   if (a->mapper == MAP_FC && mode == AM_ABSOLUTE) {
      uint16_t bus = (uint16_t)(operand & 0x1fffu);
      unsigned access = opcode_memory_access(opcode);
      if (bus == 0x1ff8u && (access & ACCESS_WRITE))
         fprintf(fp, "    ; FC stage low bank bits");
      else if (bus == 0x1ff9u && (access & ACCESS_WRITE))
         fprintf(fp, "    ; FC stage high bank bits");
      else if (bus == 0x1ffcu && (access & (ACCESS_READ | ACCESS_WRITE)))
         fprintf(fp, "    ; FC commit pending bank");
   }
   emit_dynamic_control_comment(fp, a, bi, opcode, operand);
   if (b->roles[off] & ROLE_OVERLAP)
      fprintf(fp, "    ; overlaps another reachable instruction stream");
   {
      unsigned k;
      unsigned code_data_mask = 0u;
      unsigned len = b->inst_len[off];
      for (k = 0; k < len; ++k)
         if (b->roles[off + k] & ROLE_DATA_READ)
            code_data_mask |= 1u << k;
      if (code_data_mask) {
         if (len <= 1u || code_data_mask == 1u)
            fprintf(fp, "    ; opcode byte also read as data");
         else if (len == 2u) {
            if (code_data_mask == 2u)
               fprintf(fp, "    ; operand byte also read as data");
            else
               fprintf(fp, "    ; opcode + operand byte also read as data");
         }
         else {
            switch (code_data_mask & 7u) {
            case 2u:
               fprintf(fp, "    ; low operand byte also read as data");
               break;
            case 4u:
               fprintf(fp, "    ; high operand byte also read as data");
               break;
            case 6u:
               fprintf(fp, "    ; operand bytes also read as data");
               break;
            case 3u:
               fprintf(fp, "    ; opcode + low operand byte also read as data");
               break;
            case 5u:
               fprintf(fp, "    ; opcode + high operand byte also read as data");
               break;
            default:
               fprintf(fp, "    ; opcode + operand bytes also read as data");
               break;
            }
         }
      }
   }
   fputc('\n', fp);
}

static int raw_run_end(const bank_t *b, size_t start)
{
   size_t end = start;
   while (end < b->size && end - start < 16u) {
      if (end != start && ((b->roles[end] & ROLE_LABEL) ||
                           b->graphics[end] || b->font_start[end] ||
                           b->color_start[end] || b->pointer_start[end] ||
                           b->manual_table_start[end] || b->manual_pointer_start[end] ||
                           b->manual_table_byte[end] != b->manual_table_byte[start] ||
                           b->manual_pointer_byte[end] != b->manual_pointer_byte[start] ||
                           instruction_can_emit(b, end)))
         break;
      if (b->graphics[end] || b->font_start[end] || b->color_start[end] ||
          b->pointer_start[end] || instruction_can_emit(b, end)) break;
      ++end;
   }
   return (int)end;
}

static void emit_raw_run(FILE *fp, const analysis_t *a, size_t bi,
                         size_t start, size_t end)
{
   const bank_t *b = &a->banks[bi];
   size_t i;
   int unclassified = 1;
   int overlap = 0;
   int sc_hidden = superchip_active(a) && start < 0x100u && end <= 0x100u;
   for (i = start; i < end; ++i) {
      uint8_t r = b->roles[i];
      if (r & (ROLE_CODE_BYTE | ROLE_DATA_READ | ROLE_POSSIBLE | ROLE_VECTOR))
         unclassified = 0;
      if (r & ROLE_OVERLAP) overlap = 1;
   }
   if (overlap) fprintf(fp, "    ; overlapping executable bytes; exact raw spelling\n");
   else if (sc_hidden) fprintf(fp, "    ; physical ROM bytes hidden by Superchip RAM window\n");
   else if (unclassified) fprintf(fp, "    ; ROM bytes not classified by discovered code/data references\n");
   fprintf(fp, "    .byte ");
   for (i = start; i < end; ++i) {
      if (i != start) fputs(", ", fp);
      fprintf(fp, "$%02X", a->rom[b->file_offset + i]);
   }
   fputc('\n', fp);
}


static void emit_label_role_comment(FILE *fp, const bank_t *b, size_t off);

static void emit_color_table(FILE *fp, const analysis_t *a, size_t bi,
                             size_t off)
{
   const bank_t *b = &a->banks[bi];
   unsigned count = b->color_len[off];
   unsigned seg = 0u;
   unsigned i;
   fputs("    ; probable TIA color table (proven COLU* data flow)\n", fp);
   if (b->color_sprite_pair[off] < b->size) {
      const char *sink = b->color_sink[off] == COLOR_SINK_COLUP0 ? "COLUP0" :
                         b->color_sink[off] == COLOR_SINK_COLUP1 ? "COLUP1" :
                                                                  "COLU*";
      fprintf(fp, "    ; parallel %u-row %s colors for sprite ", count, sink);
      print_label_name(fp, a, bi, b->color_sprite_pair[off]);
      fputc('\n', fp);
   }
   for (i = 1u; i <= count; ++i) {
      int boundary = i == count || (b->roles[off + i] & ROLE_LABEL);
      unsigned j;
      if (!boundary) continue;
      fputs("    .byte ", fp);
      for (j = seg; j < i; ++j) {
         if (j != seg) fputs(", ", fp);
         fprintf(fp, "$%02X", a->rom[b->file_offset + off + j]);
      }
      fputc('\n', fp);
      if (i < count) {
         emit_label_role_comment(fp, b, off + i);
         print_label_name(fp, a, bi, off + i);
         fputs(":\n", fp);
      }
      seg = i;
   }
}

static void emit_pointer_table(FILE *fp, const analysis_t *a, size_t bi,
                               size_t off)
{
   const bank_t *b = &a->banks[bi];
   unsigned words = b->pointer_words[off];
   unsigned i;
   if (b->pointer_manual[off])
      fputs("    ; manual little-endian pointer table hint\n", fp);
   else
      fputs("    ; probable little-endian ROM pointer table\n", fp);
   for (i = 0; i < words; ++i) {
      size_t word_off = off + (size_t)i * 2u;
      uint16_t value = read_word(a->rom + b->file_offset + word_off);
      size_t toff;
      if (i != 0u && (b->roles[word_off] & ROLE_LABEL)) {
         emit_label_role_comment(fp, b, word_off);
         print_label_name(fp, a, bi, word_off);
         fputs(":\n", fp);
      }
      fputs("    .word ", fp);
      if (cart_target_offset(b, value, &toff) &&
          (uint16_t)(b->origin + (uint16_t)toff) == value &&
          (b->roles[toff] & ROLE_LABEL))
         print_exact_cart_reference(fp, a, bi, toff);
      else
         fprintf(fp, "$%04X", value);
      fputc('\n', fp);
   }
}

static void emit_label_role_comment(FILE *fp, const bank_t *b, size_t off)
{
   uint8_t role = b->roles[off];
   if ((role & ROLE_CODE_START) && (role & ROLE_DATA_READ))
      fputs("    ; executable entry also referenced as ROM data\n", fp);
   else if (!(role & ROLE_CODE_START) && (role & ROLE_DATA_READ))
      fputs("    ; definite ROM-data target\n", fp);
   else if (!(role & ROLE_CODE_START) && (role & ROLE_POSSIBLE))
      fputs("    ; possible ROM-data target\n", fp);
}

static void emit_sprite_annotation(FILE *fp, const analysis_t *a, size_t bi,
                                   size_t off)
{
   const bank_t *b = &a->banks[bi];
   unsigned height;
   if (off >= b->size) return;
   height = b->sprite_height[off];
   if (!height) return;
   fprintf(fp, "    ; probable 8x%u sprite\n", height);
   if (b->sprite_color_pair[off] < b->size) {
      size_t color_off = b->sprite_color_pair[off];
      const char *sink = b->color_sink[color_off] == COLOR_SINK_COLUP0 ? "COLUP0" :
                         b->color_sink[color_off] == COLOR_SINK_COLUP1 ? "COLUP1" :
                                                                       "COLU*";
      fprintf(fp, "    ; parallel %u-row %s color table at ", height, sink);
      print_label_name(fp, a, bi, color_off);
      fputc('\n', fp);
   }
}

static void emit_graphics_byte(FILE *fp, uint8_t value, unsigned sink_kind)
{
   char binary[9];
   char picture[9];
   unsigned bit;
   for (bit = 0; bit < 8u; ++bit) {
      unsigned mask = 0x80u >> bit;
      binary[bit] = (value & mask) ? '1' : '0';
      picture[bit] = (value & mask) ? 'X' : '.';
   }
   binary[8] = '\0';
   picture[8] = '\0';
   /* vcsc-as currently accepts %01 binary literals.  Keep the human bitmap
    * spelling beside it rather than inventing unparseable X/dot syntax. */
   fprintf(fp, "    .byte %%%s    ; %s", binary, picture);
   if (sink_kind & (GRAPHICS_SINK_SPRITE | GRAPHICS_SINK_PLAYFIELD)) {
      unsigned sprite = sink_kind & GRAPHICS_SINK_SPRITE;
      unsigned pf = sink_kind & GRAPHICS_SINK_PLAYFIELD;
      unsigned emitted = 0u;
      if (sprite && pf) fputs("    display data -> ", fp);
      else if (pf) fputs("    playfield data -> ", fp);
      else fputs("    sprite data -> ", fp);
      if (sprite & GRAPHICS_SINK_GRP0) {
         fputs("GRP0", fp);
         emitted = 1u;
      }
      if (sprite & GRAPHICS_SINK_GRP1) {
         if (emitted) fputc('/', fp);
         fputs("GRP1", fp);
         emitted = 1u;
      }
      if (pf) {
         unsigned pf_emitted = 0u;
         if (emitted) fputs(" and ", fp);
         if (pf & GRAPHICS_SINK_PF0) {
            fputs("PF0", fp);
            pf_emitted = 1u;
         }
         if (pf & GRAPHICS_SINK_PF1) {
            if (pf_emitted) fputc('/', fp);
            fputs("PF1", fp);
            pf_emitted = 1u;
         }
         if (pf & GRAPHICS_SINK_PF2) {
            if (pf_emitted) fputc('/', fp);
            fputs("PF2", fp);
         }
      }
   }
   fputc('\n', fp);
}

static void emit_composite_sprite_annotation(FILE *fp, const analysis_t *a,
                                             size_t bi, size_t off)
{
   const bank_t *b = &a->banks[bi];
   unsigned strips, height, row, strip, bit;
   if (off >= b->size || !b->composite_strips[off]) return;
   strips = b->composite_strips[off];
   height = b->composite_height[off];
   if (!height || off + (size_t)strips * height > b->size) return;
   fprintf(fp, "    ; probable %ux%u composite sprite assembled from %u adjacent 8x%u GRP strips\n",
           strips * 8u, height, strips, height);
   fputs("    ; strip bases:", fp);
   for (strip = 0u; strip < strips; ++strip) {
      fputc(' ', fp);
      print_label_name(fp, a, bi, off + (size_t)strip * height);
   }
   fputc('\n', fp);
   if (b->composite_reverse_rows[off])
      fputs("    ; display-order preview (top to bottom; source rows inverted because the renderer counts Y down):\n", fp);
   else
      fputs("    ; display-order preview (top to bottom):\n", fp);
   for (row = 0u; row < height; ++row) {
      unsigned source_row = b->composite_reverse_rows[off] ? height - 1u - row : row;
      fputs("    ; |", fp);
      for (strip = 0u; strip < strips; ++strip) {
         uint8_t value = a->rom[b->file_offset + off +
                                (size_t)strip * height + source_row];
         for (bit = 0u; bit < 8u; ++bit)
            fputc((value & (0x80u >> bit)) ? 'X' : '.', fp);
      }
      fputs("|\n", fp);
   }
}


typedef struct {
   unsigned inpt[6];
   unsigned swcha_read;
   unsigned swcha_unqualified_read;
   unsigned swcha_write;
   unsigned swcha_port_read[2];
   unsigned joystick_direction[2];
   unsigned vblank_write;
   unsigned vsync_write;
   unsigned driving_left;
   unsigned driving_right;
   unsigned tim64_42;
   unsigned tim64_34;
   unsigned tim64_52;
   unsigned tim64_41;
   unsigned tim64_known[256];
   unsigned tim64_known_total;
   unsigned wsync_3;
   unsigned wsync_30;
   unsigned wsync_36;
   unsigned wsync_37;
   unsigned wsync_45;
   unsigned wsync_192;
   unsigned wsync_228;
   unsigned wsync_ntsc_visible;
   unsigned wsync_pal_visible;
   unsigned wsync_ntsc_blank;
   unsigned wsync_pal_blank;
   int dynamic_probe_attempted;
   int dynamic_probe_available;
   vcsc_video_probe_result_t dynamic_probe;
} inference_evidence_t;

static int decoded_instruction_at(const analysis_t *a, size_t bi, size_t off,
                                  uint8_t *opcode, address_mode_t *mode,
                                  uint16_t *operand)
{
   const bank_t *b = &a->banks[bi];
   unsigned len;
   if (off >= b->size || !established_code_start(b, off)) return 0;
   len = b->inst_len[off];
   if (len == 0u || off + len > b->size) return 0;
   *opcode = b->inst_opcode[off];
   *mode = (address_mode_t)opcode_modes[*opcode];
   *operand = len >= 2u ? a->rom[b->file_offset + off + 1u] : 0u;
   if (len >= 3u)
      *operand |= (uint16_t)a->rom[b->file_offset + off + 2u] << 8;
   return 1;
}

static int next_code_start(const bank_t *b, size_t off, size_t *next)
{
   unsigned len;
   if (off >= b->size || !established_code_start(b, off)) return 0;
   len = b->inst_len[off];
   if (len == 0u || off + len >= b->size) return 0;
   *next = off + len;
   return established_code_start(b, *next);
}

static int immediate_before_store(const analysis_t *a, size_t bi, size_t off,
                                  uint8_t *value)
{
   const bank_t *b = &a->banks[bi];
   size_t prev;
   if (off < 2u) return 0;
   prev = off - 2u;
   if (!established_code_start(b, prev) || b->inst_len[prev] != 2u)
      return 0;
   if (b->inst_opcode[prev] != 0xa9u || prev + 2u != off) return 0;
   *value = a->rom[b->file_offset + prev + 1u];
   return 1;
}

static int counted_wsync_loop(const analysis_t *a, size_t bi, size_t off,
                              uint16_t *scanlines)
{
   const bank_t *b = &a->banks[bi];
   uint8_t opcode;
   address_mode_t mode;
   uint16_t operand;
   uint8_t dec_opcode;
   size_t p;
   unsigned steps;
   unsigned wsyncs = 0;
   int saw_dec = 0;
   uint8_t count;

   if (!decoded_instruction_at(a, bi, off, &opcode, &mode, &operand) ||
       mode != AM_IMMEDIATE || (opcode != 0xa2u && opcode != 0xa0u))
      return 0;
   count = (uint8_t)operand;
   if (count == 0u) return 0;
   dec_opcode = opcode == 0xa2u ? 0xcau : 0x88u; /* DEX / DEY */
   if (!next_code_start(b, off, &p)) return 0;

   /* Commercial kernels can do a great deal of work between the counter load
    * and the loop-closing branch.  Sixty-four decoded instructions is still a
    * deliberately bounded recognizer, but is much less VCSC-shaped than the
    * old eight-instruction window. */
   for (steps = 0; steps < 64u; ++steps) {
      hw_symbol_t hw;
      unsigned access;
      uint16_t pc;
      int8_t disp;
      uint16_t target;

      if (!decoded_instruction_at(a, bi, p, &opcode, &mode, &operand)) return 0;
      access = opcode_memory_access(opcode);
      if (hardware_symbol(opcode, mode, operand, &hw) &&
          strcmp(hw.name, "WSYNC") == 0 && (access & ACCESS_WRITE))
         ++wsyncs;
      if (opcode == dec_opcode) saw_dec = 1;
      if (opcode == 0xd0u && mode == AM_RELATIVE && wsyncs && saw_dec) {
         pc = (uint16_t)(b->origin + (uint16_t)p);
         disp = (int8_t)(uint8_t)operand;
         target = (uint16_t)(pc + 2u + disp);
         if (target >= (uint16_t)(b->origin + (uint16_t)(off + 2u)) &&
             target <= pc) {
            unsigned total = (unsigned)count * wsyncs;
            if (total > 0xffffu) total = 0xffffu;
            *scanlines = (uint16_t)total;
            return 1;
         }
      }
      if (!next_code_start(b, p, &p)) return 0;
   }
   return 0;
}

static int swcha_port_mask_pattern(const analysis_t *a, size_t bi, size_t off,
                                   int *port)
{
   const bank_t *b = &a->banks[bi];
   size_t p = off;
   uint8_t opcode;
   address_mode_t mode;
   uint16_t operand;
   hw_symbol_t hw;

   if (!decoded_instruction_at(a, bi, p, &opcode, &mode, &operand) ||
       !hardware_symbol(opcode, mode, operand, &hw) ||
       strcmp(hw.name, "SWCHA") != 0 ||
       !(opcode_memory_access(opcode) & ACCESS_READ))
      return 0;
   if (!next_code_start(b, p, &p)) return 0;
   if (b->inst_opcode[p] != 0x29u || b->inst_len[p] != 2u) return 0;
   if (a->rom[b->file_offset + p + 1u] == 0xf0u) { *port = 0; return 1; }
   if (a->rom[b->file_offset + p + 1u] == 0x0fu) { *port = 1; return 1; }
   return 0;
}

static int swcha_joystick_direction_pattern(const analysis_t *a, size_t bi,
                                             size_t off, int *port)
{
   const bank_t *b = &a->banks[bi];
   size_t p = off;
   uint8_t opcode;
   address_mode_t mode;
   uint16_t operand;
   hw_symbol_t hw;
   uint8_t mask;

   if (!decoded_instruction_at(a, bi, p, &opcode, &mode, &operand) ||
       !hardware_symbol(opcode, mode, operand, &hw) ||
       strcmp(hw.name, "SWCHA") != 0 ||
       !(opcode_memory_access(opcode) & ACCESS_READ))
      return 0;
   if (!next_code_start(b, p, &p)) return 0;
   if (b->inst_opcode[p] != 0x29u || b->inst_len[p] != 2u) return 0;
   mask = a->rom[b->file_offset + p + 1u];
   if (mask == 0x10u || mask == 0x20u || mask == 0x40u || mask == 0x80u) {
      *port = 0;
      return 1;
   }
   if (mask == 0x01u || mask == 0x02u || mask == 0x04u || mask == 0x08u) {
      *port = 1;
      return 1;
   }
   return 0;
}

static int swcha_driving_pattern(const analysis_t *a, size_t bi, size_t off,
                                 int *port)
{
   const bank_t *b = &a->banks[bi];
   size_t p = off;
   uint8_t opcode;
   address_mode_t mode;
   uint16_t operand;
   hw_symbol_t hw;
   unsigned shifts = 0;

   if (!decoded_instruction_at(a, bi, p, &opcode, &mode, &operand) ||
       !hardware_symbol(opcode, mode, operand, &hw) ||
       strcmp(hw.name, "SWCHA") != 0 ||
       !(opcode_memory_access(opcode) & ACCESS_READ))
      return 0;
   if (!next_code_start(b, p, &p)) return 0;
   while (shifts < 4u && b->inst_opcode[p] == 0x4au && b->inst_len[p] == 1u) {
      ++shifts;
      if (!next_code_start(b, p, &p)) return 0;
   }
   if (b->inst_opcode[p] != 0x29u || b->inst_len[p] != 2u ||
       a->rom[b->file_offset + p + 1u] != 0x03u)
      return 0;
   if (shifts == 4u) { *port = 0; return 1; }
   if (shifts == 0u) { *port = 1; return 1; }
   return 0;
}

static int callee_tim64_register(const analysis_t *a, size_t bi,
                                  size_t off, char *reg)
{
   const bank_t *b = &a->banks[bi];
   size_t p = off;
   unsigned steps;
   int a_ok = 1, x_ok = 1, y_ok = 1;

   /* Recognize small timer helper routines that preserve one incoming register
    * until storing it to TIM64T.  This recovers call-site constants that the
    * normal meet-at-join abstract state intentionally discards. */
   for (steps = 0; steps < 24u; ++steps) {
      uint8_t opcode;
      address_mode_t mode;
      uint16_t operand;
      hw_symbol_t hw;
      const char *m;
      unsigned access;

      if (!decoded_instruction_at(a, bi, p, &opcode, &mode, &operand)) return 0;
      m = opcode_mnemonics[opcode];
      access = opcode_memory_access(opcode);
      if (hardware_symbol(opcode, mode, operand, &hw) &&
          strcmp(hw.name, "TIM64T") == 0 && (access & ACCESS_WRITE)) {
         if (strcmp(m, "STA") == 0 && a_ok) { *reg = 'A'; return 1; }
         if (strcmp(m, "STX") == 0 && x_ok) { *reg = 'X'; return 1; }
         if (strcmp(m, "STY") == 0 && y_ok) { *reg = 'Y'; return 1; }
         return 0;
      }

      /* Only track whether the incoming value survives.  Loads/transfers and
       * arithmetic into the corresponding register invalidate that argument;
       * compares, stores, branches, and unrelated register operations do not. */
      if (strcmp(m, "LDA") == 0 || strcmp(m, "TXA") == 0 ||
          strcmp(m, "TYA") == 0 || strcmp(m, "PLA") == 0 ||
          strcmp(m, "ADC") == 0 || strcmp(m, "SBC") == 0 ||
          strcmp(m, "AND") == 0 || strcmp(m, "ORA") == 0 ||
          strcmp(m, "EOR") == 0 ||
          ((strcmp(m, "ASL") == 0 || strcmp(m, "LSR") == 0 ||
            strcmp(m, "ROL") == 0 || strcmp(m, "ROR") == 0) &&
           mode == AM_ACCUMULATOR))
         a_ok = 0;
      if (strcmp(m, "LDX") == 0 || strcmp(m, "TAX") == 0 ||
          strcmp(m, "TSX") == 0 || strcmp(m, "INX") == 0 ||
          strcmp(m, "DEX") == 0)
         x_ok = 0;
      if (strcmp(m, "LDY") == 0 || strcmp(m, "TAY") == 0 ||
          strcmp(m, "INY") == 0 || strcmp(m, "DEY") == 0)
         y_ok = 0;

      if (!next_code_start(b, p, &p)) return 0;
   }
   return 0;
}

static void add_tim64_value(inference_evidence_t *e, uint8_t value)
{
   ++e->tim64_known[value];
   ++e->tim64_known_total;
   if (value == 42u) ++e->tim64_42;
   if (value == 34u) ++e->tim64_34;
   if (value == 52u) ++e->tim64_52;
   if (value == 41u) ++e->tim64_41;
}

static void collect_inference_evidence(const analysis_t *a,
                                       inference_evidence_t *e)
{
   size_t bi;
   memset(e, 0, sizeof(*e));
   for (bi = 0; bi < a->bank_count; ++bi) {
      const bank_t *b = &a->banks[bi];
      size_t off;
      for (off = 0; off < b->size; ++off) {
         uint8_t opcode;
         address_mode_t mode;
         uint16_t operand;
         hw_symbol_t hw;
         unsigned access;
         int drive_port;
         if (!decoded_instruction_at(a, bi, off, &opcode, &mode, &operand))
            continue;
         {
            uint16_t lines;
            if (counted_wsync_loop(a, bi, off, &lines)) {
               if (lines == 3u) ++e->wsync_3;
               if (lines == 30u) ++e->wsync_30;
               if (lines == 36u) ++e->wsync_36;
               if (lines == 37u) ++e->wsync_37;
               if (lines == 45u) ++e->wsync_45;
               if (lines == 192u) ++e->wsync_192;
               if (lines == 228u) ++e->wsync_228;
               if (lines >= 176u && lines <= 208u) ++e->wsync_ntsc_visible;
               if (lines >= 216u && lines <= 244u) ++e->wsync_pal_visible;
               if (lines >= 24u && lines <= 39u) ++e->wsync_ntsc_blank;
               if (lines >= 40u && lines <= 56u) ++e->wsync_pal_blank;
            }
         }
         access = opcode_memory_access(opcode);

         /* A common commercial idiom passes a timer value in A/X/Y to a tiny
          * wait helper.  Preserve call-site alternatives as inference evidence
          * even when the helper entry's joined abstract state is unknown. */
         if (opcode == 0x20u && mode == AM_ABSOLUTE && b->state_seen[off]) {
            size_t toff;
            char reg;
            uint8_t value;
            int known = 0;
            if (cart_target_offset(b, operand, &toff) &&
                callee_tim64_register(a, bi, toff, &reg)) {
               if (reg == 'A' && b->states[off].a_known)
                  value = b->states[off].a, known = 1;
               else if (reg == 'X' && b->states[off].x_known)
                  value = b->states[off].x, known = 1;
               else if (reg == 'Y' && b->states[off].y_known)
                  value = b->states[off].y, known = 1;
               if (known) add_tim64_value(e, value);
            }
         }

         if (!hardware_symbol(opcode, mode, operand, &hw)) continue;
         if (strcmp(hw.name, "SWCHA") == 0) {
            if (access & ACCESS_READ) {
               int mask_port;
               int qualified = 0;
               ++e->swcha_read;
               if (swcha_port_mask_pattern(a, bi, off, &mask_port)) {
                  ++e->swcha_port_read[mask_port];
                  qualified = 1;
               }
               if (swcha_joystick_direction_pattern(a, bi, off, &mask_port)) {
                  ++e->swcha_port_read[mask_port];
                  ++e->joystick_direction[mask_port];
                  qualified = 1;
               }
               if (swcha_driving_pattern(a, bi, off, &drive_port)) {
                  if (drive_port == 0) ++e->driving_left;
                  else ++e->driving_right;
                  if (!qualified || mask_port != drive_port)
                     ++e->swcha_port_read[drive_port];
                  qualified = 1;
               }
               if (!qualified) ++e->swcha_unqualified_read;
            }
            if (access & ACCESS_WRITE) ++e->swcha_write;
         }
         else if (strcmp(hw.name, "VBLANK") == 0 && (access & ACCESS_WRITE)) {
            ++e->vblank_write;
         }
         else if (strcmp(hw.name, "VSYNC") == 0 && (access & ACCESS_WRITE)) {
            ++e->vsync_write;
         }
         else if (strncmp(hw.name, "INPT", 4) == 0 &&
                  hw.name[4] >= '0' && hw.name[4] <= '5' &&
                  (access & ACCESS_READ)) {
            ++e->inpt[(unsigned)(hw.name[4] - '0')];
         }
         else if (strcmp(hw.name, "TIM64T") == 0 && (access & ACCESS_WRITE)) {
            uint8_t value;
            int known = 0;
            if (b->state_seen[off])
               known = known_store_value(opcode, &b->states[off], &value);
            if (!known) known = immediate_before_store(a, bi, off, &value);
            if (known) add_tim64_value(e, value);
         }
      }
   }
   if (e->vsync_write && a->mapper != MAP_DPC && !mapper_is_wd_family(a->mapper) &&
       a->mapper != MAP_FE && a->mapper != MAP_EFF) {
      e->dynamic_probe_attempted = 1;
      e->dynamic_probe_available = vcsc_dynamic_video_probe(
         a->rom, a->rom_size, (int)a->mapper, a->bank_count, a->reset_bank,
         superchip_active(a), &e->dynamic_probe);
   }
}

static int filename_video_hint(const char *path, const char **kind)
{
   const char *base = strrchr(path, '/');
   const char *p;
   char lower[512];
   size_t i, n;
   if (!path) return 0;
   base = base ? base + 1 : path;
   n = strlen(base);
   if (n >= sizeof(lower)) n = sizeof(lower) - 1u;
   for (i = 0; i < n; ++i) lower[i] = (char)tolower((unsigned char)base[i]);
   lower[n] = '\0';

   /* Match format names as tokens, not arbitrary substrings ("pal" in a game
    * title is not evidence).  This mirrors Stella's useful filename-hint idea
    * while keeping it below actual timing evidence. */
   for (p = lower; *p; ++p) {
      if ((p == lower || !isalnum((unsigned char)p[-1])) &&
          strncmp(p, "secam50", 7) == 0 && !isalnum((unsigned char)p[7])) {
         *kind = "SECAM (filename hint)";
         return 1;
      }
      if ((p == lower || !isalnum((unsigned char)p[-1])) &&
          strncmp(p, "pal50", 5) == 0 && !isalnum((unsigned char)p[5])) {
         *kind = "PAL (filename hint)";
         return 1;
      }
      if ((p == lower || !isalnum((unsigned char)p[-1])) &&
          strncmp(p, "ntsc60", 6) == 0 && !isalnum((unsigned char)p[6])) {
         *kind = "NTSC (filename hint)";
         return 1;
      }
      if ((p == lower || !isalnum((unsigned char)p[-1])) &&
          strncmp(p, "secam", 5) == 0 && !isalnum((unsigned char)p[5])) {
         *kind = "SECAM (filename hint)";
         return 1;
      }
      if ((p == lower || !isalnum((unsigned char)p[-1])) &&
          strncmp(p, "ntsc", 4) == 0 && !isalnum((unsigned char)p[4])) {
         *kind = "NTSC (filename hint)";
         return 1;
      }
      if ((p == lower || !isalnum((unsigned char)p[-1])) &&
          strncmp(p, "pal", 3) == 0 && !isalnum((unsigned char)p[3])) {
         *kind = "PAL (filename hint)";
         return 1;
      }
   }
   return 0;
}

static void infer_video(const inference_evidence_t *e, const char *input,
                        const char **kind, const char **confidence)
{
   static char dynamic_kind[160];
   int dynamic_class = 0;
   const vcsc_video_probe_result_t *probe = &e->dynamic_probe;

   if (e->dynamic_probe_available && probe->stable) {
      if (probe->stable_lines >= 240u && probe->stable_lines <= 285u)
         dynamic_class = 1;
      else if (probe->stable_lines >= 290u && probe->stable_lines <= 340u)
         dynamic_class = 2;
   }

   if (dynamic_class == 1) {
      snprintf(dynamic_kind, sizeof(dynamic_kind),
               "NTSC (dynamic stable frame measurement: %u raw line intervals)",
               probe->stable_lines);
      *kind = dynamic_kind;
      *confidence = "high";
      return;
   }
   if (dynamic_class == 2) {
      const char *hint = NULL;
      if (filename_video_hint(input, &hint) &&
          (strncmp(hint, "PAL ", 4) == 0 || strncmp(hint, "SECAM ", 6) == 0)) {
         snprintf(dynamic_kind, sizeof(dynamic_kind),
                  "%.*s (filename hint; dynamic %u-interval 50 Hz confirmation)",
                  strncmp(hint, "PAL ", 4) == 0 ? 3 : 5, hint,
                  probe->stable_lines);
         *kind = dynamic_kind;
         *confidence = "medium";
      }
      else {
         snprintf(dynamic_kind, sizeof(dynamic_kind),
                  "PAL-family (PAL/SECAM ambiguous; dynamic stable frame measurement: %u raw line intervals)",
                  probe->stable_lines);
         *kind = dynamic_kind;
         *confidence = "high";
      }
      return;
   }
   unsigned ntsc_timer = (e->tim64_42 ? 1u : 0u) + (e->tim64_34 ? 1u : 0u);
   unsigned pal_timer = (e->tim64_52 ? 1u : 0u) + (e->tim64_41 ? 1u : 0u);
   unsigned ntsc_scan = (e->wsync_192 ? 2u : 0u) +
                        (e->wsync_37 ? 1u : 0u) + (e->wsync_30 ? 1u : 0u);
   unsigned pal_scan = (e->wsync_228 ? 2u : 0u) +
                       (e->wsync_45 ? 1u : 0u) + (e->wsync_36 ? 1u : 0u);
   unsigned ntsc_score = ntsc_timer * 2u + ntsc_scan;
   unsigned pal_score = pal_timer * 2u + pal_scan;
   unsigned v;
   unsigned ntsc_blank_values = 0;
   unsigned pal_blank_values = 0;

   /* Treat all statically-known timer values as timing evidence, not only the
    * handful used by VCSC's maintained schedulers.  TIM64T ticks are 64 CPU
    * clocks; a 228-tick wait is exactly 192 nominal 76-cycle scanlines and is
    * particularly strong NTSC evidence.  Short blanking timers are deliberately
    * weak because real kernels vary and their ranges overlap. */
   for (v = 1u; v < 256u; ++v) {
      if (!e->tim64_known[v]) continue;
      if (v >= 220u && v <= 240u) ntsc_score += 5u;
      if (v >= 30u && v <= 45u) ++ntsc_blank_values;
      if (v >= 48u && v <= 66u) ++pal_blank_values;
   }
   if (ntsc_blank_values >= 2u) ntsc_score += 2u;
   else if (ntsc_blank_values) ++ntsc_score;
   if (pal_blank_values >= 2u) pal_score += 2u;
   else if (pal_blank_values) ++pal_score;

   ntsc_score += e->wsync_ntsc_visible * 4u + e->wsync_ntsc_blank;
   pal_score += e->wsync_pal_visible * 4u + e->wsync_pal_blank;

   if (ntsc_timer == 2u && pal_timer == 0u) {
      *kind = "NTSC (RIOT 42/34 frame-timer signature)";
      *confidence = "high";
   }
   else if (pal_timer == 2u && ntsc_timer == 0u) {
      *kind = "PAL-family (PAL/SECAM ambiguous; RIOT 52/41 frame-timer signature)";
      *confidence = "high";
   }
   else if (ntsc_scan >= 3u && pal_scan == 0u) {
      *kind = "NTSC (counted WSYNC frame signature)";
      *confidence = "high";
   }
   else if (pal_scan >= 3u && ntsc_scan == 0u) {
      *kind = "PAL-family (PAL/SECAM ambiguous; counted WSYNC frame signature)";
      *confidence = "high";
   }
   else if (ntsc_score >= pal_score + 4u && ntsc_score >= 5u) {
      *kind = "NTSC (general frame-timing evidence)";
      *confidence = "high";
   }
   else if (pal_score >= ntsc_score + 4u && pal_score >= 5u) {
      *kind = "PAL-family (PAL/SECAM ambiguous; general frame-timing evidence)";
      *confidence = "high";
   }
   else if (ntsc_score >= pal_score + 2u && ntsc_score >= 2u) {
      *kind = "NTSC";
      *confidence = "medium";
   }
   else if (pal_score >= ntsc_score + 2u && pal_score >= 2u) {
      *kind = "PAL-family (PAL/SECAM ambiguous)";
      *confidence = "medium";
   }
   else if ((ntsc_timer != 0u || ntsc_scan != 0u) &&
            pal_timer == 0u && pal_scan == 0u) {
      *kind = "NTSC";
      *confidence = "medium";
   }
   else if ((pal_timer != 0u || pal_scan != 0u) &&
            ntsc_timer == 0u && ntsc_scan == 0u) {
      *kind = "PAL-family (PAL/SECAM ambiguous)";
      *confidence = "medium";
   }
   else {
      const char *hint;
      if (filename_video_hint(input, &hint)) {
         *kind = hint;
         *confidence = "medium";
      }
      else {
         *kind = "unknown";
         *confidence = "unknown";
      }
   }
}

static void infer_controller_port(const inference_evidence_t *e, int port,
                                  const char **kind, const char **confidence)
{
   unsigned a = port == 0 ? e->inpt[0] : e->inpt[2];
   unsigned b = port == 0 ? e->inpt[1] : e->inpt[3];
   unsigned fire = port == 0 ? e->inpt[4] : e->inpt[5];
   unsigned drive = port == 0 ? e->driving_left : e->driving_right;

   if (e->swcha_write && a && b && fire) {
      *kind = "keypad";
      *confidence = "high";
   }
   else if (a && b && e->vblank_write) {
      *kind = "paddles";
      *confidence = "high";
   }
   else if (drive && fire) {
      *kind = "driving controller";
      *confidence = "high";
   }
   else if (drive) {
      *kind = "driving controller";
      *confidence = "medium";
   }
   else if (e->swcha_port_read[port] && fire) {
      *kind = "joystick";
      *confidence = "medium";
   }
   else if (e->joystick_direction[port]) {
      *kind = "joystick";
      *confidence = "medium";
   }
   else if (e->swcha_unqualified_read && fire &&
            e->swcha_port_read[0] == 0u && e->swcha_port_read[1] == 0u) {
      *kind = "joystick";
      *confidence = "medium";
   }
   else if (e->swcha_unqualified_read && fire) {
      *kind = "joystick/driving/keypad ambiguous";
      *confidence = "low";
   }
   else if (a || b) {
      *kind = "paddles/keypad ambiguous";
      *confidence = "low";
   }
   else if (fire) {
      *kind = "joystick/driving/keypad ambiguous";
      *confidence = "low";
   }
   else if (e->swcha_port_read[port]) {
      *kind = "joystick/driving ambiguous";
      *confidence = "low";
   }
   else if (e->swcha_unqualified_read) {
      *kind = "joystick/driving ambiguous";
      *confidence = "low";
   }
   else {
      *kind = "unused or unknown";
      *confidence = "low";
   }
}


static void emit_usage_summary(FILE *fp, const analysis_t *a)
{
   size_t bi;
   size_t established_code = 0, speculative_code = 0;
   size_t data = 0, exec_data = 0, overlap = 0;
   size_t possible = 0, unclassified = 0, vectors = 0, sc_hidden = 0, fa_hidden = 0;
   for (bi = 0; bi < a->bank_count; ++bi) {
      const bank_t *b = &a->banks[bi];
      size_t off;
      for (off = 0; off < b->size; ++off) {
         uint8_t r = established_role(b, off);
         uint8_t presentation = b->roles[off];
         int ex = (r & ROLE_CODE_BYTE) != 0;
         int dr = (r & ROLE_DATA_READ) != 0;
         int sx = !ex && (presentation & ROLE_CODE_BYTE) != 0;
         if (ex) ++established_code;
         if (sx) ++speculative_code;
         if (dr) ++data;
         if (ex && dr) ++exec_data;
         if (r & ROLE_OVERLAP) ++overlap;
         if (r & ROLE_POSSIBLE) ++possible;
         if (r & ROLE_VECTOR) ++vectors;
         if ((a->mapper == MAP_FA || a->mapper == MAP_FA2) && off < 0x200u) ++fa_hidden;
         else if (superchip_active(a) && off < 0x100u) ++sc_hidden;
         else if (!sx &&
                  !(r & (ROLE_CODE_BYTE | ROLE_DATA_READ | ROLE_POSSIBLE | ROLE_VECTOR)))
            ++unclassified;
      }
   }
   fprintf(fp,
      "; usage bytes: established-code=%zu speculative-code=%zu data-read=%zu exec+data=%zu overlap=%zu possible=%zu vectors=%zu sc-hidden=%zu fa-hidden=%zu unclassified=%zu\n",
      established_code, speculative_code, data, exec_data, overlap, possible,
      vectors, sc_hidden, fa_hidden, unclassified);
   fprintf(fp,
      "; static branch confidence: checked=%zu concrete-edges=%zu rejected=%zu rejected-halt=%zu inconclusive=%zu\n",
      a->static_branch_edges_checked, a->static_branch_edges_concrete,
      a->static_branch_edges_rejected, a->static_branch_edges_rejected_halt,
      a->static_branch_edges_inconclusive);
   fprintf(fp,
      "; speculative analysis: rejected-starts=%zu barriers=%zu islands=%zu fixed-point-states=%zu state-merges=%zu inconclusive=%zu\n",
      a->speculative_rejected_starts, a->speculative_barriers,
      a->speculative_islands, a->speculative_fixed_states,
      a->speculative_fixed_merges, a->speculative_inconclusive_walks);
}

static const char *video_override_display(const char *s)
{
   if (strcmp(s, "ntsc") == 0) return "NTSC";
   if (strcmp(s, "pal") == 0) return "PAL";
   if (strcmp(s, "secam") == 0) return "SECAM";
   if (strcmp(s, "pal-family") == 0) return "PAL-family (PAL/SECAM ambiguous)";
   return "unknown";
}

static const char *controller_override_display(const char *s)
{
   if (strcmp(s, "driving") == 0) return "driving controller";
   if (strcmp(s, "unused") == 0) return "unused";
   return s;
}

static const char *mapper_precise_selector_description(mapper_t mapper)
{
   switch (mapper) {
   case MAP_F8: return "$1FF8/$1FF9";
   case MAP_F6: return "$1FF6-$1FF9";
   case MAP_F4: return "$1FF4-$1FFB";
   case MAP_FA: return "$1FF8-$1FFA";
   default: return NULL;
   }
}

static void emit_mapper_hypothesis_name(FILE *fp,
                                         const mapper_hypothesis_t *h)
{
   if (h->kind == MAPPER_HYPOTHESIS_NIN1) fprintf(fp, "%uIN1", h->games);
   else fputs(mapper_name(h->mapper), fp);
}

static void emit_mapper_hypothesis_evidence(FILE *fp,
                                            const mapper_hypothesis_t *h)
{
   const char *selector = h->kind == MAPPER_HYPOTHESIS_CART
                          ? mapper_precise_selector_description(h->mapper) : NULL;
   int hard = h->reject_reason == MAPPER_REJECT_A7_HARD_CONTRADICTION;
   int unsupported = h->reject_reason == MAPPER_REJECT_A7_UNSUPPORTED_FORMAT;
   fputs(";   ", fp);
   emit_mapper_hypothesis_name(fp, h);
   fprintf(fp, ": %s", h->viable ? "survives" :
           (hard ? "contradicted" : (unsupported ? "suppressed" : "outcompeted")));
   if (h->omni.jump_windows || h->omni.call_windows || h->omni.read_windows || h->omni.write_windows)
      fprintf(fp, "; OMNI direct-island trace (JMP=$%02X, JSR=$%02X, reads=$%02X, writes=$%02X; RAM readback=%s, RAM RMW=%s; rank=%u)",
              h->omni.jump_windows, h->omni.call_windows, h->omni.read_windows,
              h->omni.write_windows, h->omni.ram_readback ? "yes" : "no",
              h->omni.ram_rmw ? "yes" : "no", h->omni.rank);
   if (h->viable) {
      int said = 0;
      if (h->mapper == MAP_3EPLUS && multiple_windows(h->threeeplus_rom_windows)) {
         fprintf(fp, "; viable ROM switches in multiple 1K windows (mask $%X)",
                 h->threeeplus_rom_windows);
         said = 1;
      }
      else if (h->mapper == MAP_3EPLUS && multiple_windows(h->threeeplus_fetch_windows)) {
         fprintf(fp, "; observed switched ROM fetches in multiple 1K windows (mask $%X)",
                 h->threeeplus_fetch_windows);
         said = 1;
      }
      if (h->state_space_switch_saves != 0u) {
         fprintf(fp, "; %zu viable bank switch%s avoid HLT/JAM/KIL",
                 h->state_space_switch_saves,
                 h->state_space_switch_saves == 1u ? "" : "es");
         said = 1;
      }
      if (h->state_space_specific_selectors != 0u) {
         if (selector && h->state_space_bank_changes != 0u)
            fprintf(fp, "; viable bank-changing %s selector observed", selector);
         else
            fprintf(fp, "; %zu viable mapper-specific selector access%s",
                    h->state_space_specific_selectors,
                    h->state_space_specific_selectors == 1u ? "" : "es");
         said = 1;
      }
      if (h->generated_mapper_selectors != 0u) {
         fprintf(fp, "; %zu mapper selector%s executed from generated RIOT RAM",
                 h->generated_mapper_selectors,
                 h->generated_mapper_selectors == 1u ? "" : "s");
         said = 1;
      }
      if (h->state_space_cart_ram_accesses != 0u) {
         fprintf(fp, "; %zu direction-correct cartridge-RAM access%s",
                 h->state_space_cart_ram_accesses,
                 h->state_space_cart_ram_accesses == 1u ? "" : "es");
         said = 1;
      }
      if (h->cv_write_port) {
         fputs("; viable CV write to $1400-$17FF", fp);
         said = 1;
      }
      if (h->ua_evidence != UA_NO_EVIDENCE) {
         fputs(h->ua_evidence == UA_RESET_HOME ? "; mirrored RESET stub selects physical bank 0" :
               "; viable bank change at canonical UA port $0220/$0240", fp);
         said = 1;
      }
      if (mapper_a7_canonical_selector_pair(h)) {
         fputs(h->mapper == MAP_0840 ? "; viable canonical 0840 ports $0800/$0840 switch to bank 1" :
               "; viable canonical 0FA0 ports $0FA0/$0FC0 switch to bank 0", fp);
         said = 1;
      }
      if (h->wd_mirrors_and_ram) {
         fputs("; WD arrangement change, mirrored TIA I/O and split-RAM readback observed", fp);
         said = 1;
      }
      if (h->threeex_extended_ram) {
         fputs("; extended RAM readback distinguishes 3EX from 32-bank 3E", fp);
         said = 1;
      }
      if (h->e0_fetch_windows != 0u) {
         fprintf(fp, "; E0 switched instruction fetches in multiple 1K windows (mask=$%X)",
                 h->e0_fetch_windows);
         said = 1;
      }
      if (h->e7_rom_and_ram) {
         fputs("; E7 switched lower ROM fetch and split-alias readback in both RAM windows", fp);
         said = 1;
      }
      if (h->fc_staged_commit) {
         fputs("; FC staging writes to $1FF8/$1FF9 followed by a switched fetch after $1FFC", fp);
         said = 1;
      }
      if (h->wf8_value_switches) {
         fputs("; WF8 bit-2 writes to $1FF8 changed instruction fetches in both directions", fp);
         said = 1;
      }
      if (h->fe_stack_call) {
         fputs("; FE $01FE latch switches on JSR $Dxxx from $Fxxx and restores caller bank on RTS", fp);
         said = 1;
      }
      if (h->three_bus.ports) {
         unsigned port;
         for (port = 0u; port < 2u; ++port) if (h->three_bus.ports & (1u << port))
            fprintf(fp, "; $%02X selector values $%02X-$%02X", 0x3eu + port,
                    h->three_bus.min_value[port], h->three_bus.max_value[port]);
         if (h->three_bus.sync_mirror_reads || h->three_bus.sync_mirror_writes)
            fprintf(fp, "; TIA VBLANK/WSYNC mirror offsets observed (reads=$%X, writes=$%X; bits 0/1)",
                    h->three_bus.sync_mirror_reads, h->three_bus.sync_mirror_writes);
         said = 1;
      }
      if (h->threef_rom_protocol) {
         fputs("; 3F $3F ROM switching with mirrored sync I/O and no observed $3E writes", fp);
         said = 1;
      }
      if (h->threee_ram_protocol) {
         fputs("; 3E split-RAM readback after $3E selection", fp);
         said = 1;
      }
      if (h->state_space_mapper_accesses != 0u &&
          h->state_space_specific_selectors == 0u) {
         fprintf(fp, "; %zu viable mapper-owned access%s",
                 h->state_space_mapper_accesses,
                 h->state_space_mapper_accesses == 1u ? "" : "es");
         said = 1;
      }
      if (h->bank_account_complete) {
         fprintf(fp, "; complete bank/constituent coverage");
         said = 1;
      }
      if (mapper_a7_clean_reset(h)) {
         fprintf(fp, "; all %zu legal startup state%s strong",
                 h->state_space_startup_states,
                 h->state_space_startup_states == 1u ? "" : "s");
         said = 1;
      }
      if (h->explicit_signature) {
         fprintf(fp, "; explicit VCSC mapper tail signature present");
         said = 1;
      }
      else if (h->detector_signature) {
         fprintf(fp, "; established mapper detector signature present");
         said = 1;
      }
      if (!said) fprintf(fp, "; mapper-aware RESET/startup execution remains viable");
   }
   else {
      switch (h->reject_reason) {
      case MAPPER_REJECT_A7_HARD_CONTRADICTION:
         fprintf(fp, "; no viable mapper-aware RESET/startup state (dead=%zu invalid-targets=%zu invalid-bus=%zu halt-paths=%zu)",
                 h->state_space_dead_startup_states,
                 h->state_space_invalid_target_paths,
                 h->state_space_invalid_hardware_paths,
                 h->state_space_halt_paths);
         if (h->detector_signature)
            fputs("; established mapper detector signature is present but does not override the contradiction", fp);
         break;
      case MAPPER_REJECT_A7_WEAKER_SEMANTIC:
         fprintf(fp, "; another viable hypothesis has stronger mapper-specific execution evidence");
         if (h->state_space_cart_ram_accesses != 0u)
            fprintf(fp, "; %zu direction-correct cartridge-RAM access%s observed but not independently family-establishing",
                    h->state_space_cart_ram_accesses,
                    h->state_space_cart_ram_accesses == 1u ? "" : "es");
         if (h->state_space_specific_selectors != 0u &&
             (h->mapper == MAP_WD || h->mapper == MAP_WDSW))
            fprintf(fp, "; %zu WD selector-like access%s overlap ordinary TIA mirrors",
                    h->state_space_specific_selectors,
                    h->state_space_specific_selectors == 1u ? "" : "es");
         break;
      case MAPPER_REJECT_A7_BANK_INCOMPLETE:
         fprintf(fp, "; incomplete bank coverage while a competing viable hypothesis is complete");
         break;
      case MAPPER_REJECT_A7_WEAKER_SIGNATURE:
         fprintf(fp, "; lost only after execution evidence tied and a stronger static/signature prior remained");
         break;
      case MAPPER_REJECT_A7_STRONGER_CONTAINER:
         fprintf(fp, "; strong multi-constituent container structure provides the better explanation");
         break;
      case MAPPER_REJECT_A7_UNSUPPORTED_FORMAT:
         fprintf(fp, "; supported mapper model suppressed by recognized unsupported CDF-family format");
         break;
      case MAPPER_REJECT_INIT_FAILED:
         fprintf(fp, "; mapper model could not be initialized");
         break;
      case MAPPER_REJECT_TRACE_FAILED:
         fprintf(fp, "; RESET flow analysis failed");
         break;
      case MAPPER_REJECT_NO_RESET_CODE:
         fprintf(fp, "; no reachable RESET instructions");
         break;
      case MAPPER_REJECT_NONE:
         fprintf(fp, "; remains execution-viable but is not the selected presentation");
         break;
      default:
         fprintf(fp, "; superseded by stronger mapper-comparison evidence");
         break;
      }
   }
   fputc('\n', fp);
}


static void emit_bank_evidence(FILE *fp, unsigned e)
{
   int said = 0;
#define SAY_BANK_EVIDENCE(bit, text) do { \
   if (e & (bit)) { if (said) fputc('+', fp); fputs((text), fp); said = 1; } \
} while (0)
   SAY_BANK_EVIDENCE(BANK_EVIDENCE_FETCH, "instruction-fetch");
   SAY_BANK_EVIDENCE(BANK_EVIDENCE_DATA_READ, "data-read");
   SAY_BANK_EVIDENCE(BANK_EVIDENCE_RAM_SOURCE, "RAM-code-source");
   SAY_BANK_EVIDENCE(BANK_EVIDENCE_DISPLAY, "display/audio-source");
   SAY_BANK_EVIDENCE(BANK_EVIDENCE_DUPLICATE, "duplicate");
   SAY_BANK_EVIDENCE(BANK_EVIDENCE_FILL, "fill");
#undef SAY_BANK_EVIDENCE
   if (!said) fputs("unexplained", fp);
}

static void emit_mapper_hypothesis_enumeration(FILE *fp, const analysis_t *a)
{
   const mapper_refinement_t *r = &a->mapper_refinement;
   size_t i;
   if (a->ignore_signature)
      fputs("; mapper inference: ROM signature priors disabled; tracing from RESET\n", fp);
   if (!r->enumerated_before_selection || r->hypothesis_count == 0u) return;
   fprintf(fp, "; mapper hypotheses enumerated before selection: %zu",
           r->hypothesis_count);
   for (i = 0u; i < r->hypothesis_count; ++i) {
      const mapper_hypothesis_t *h = &r->hypotheses[i];
      if (i == 0u) fputs(" [", fp);
      else fputs(", ", fp);
      if (h->kind == MAPPER_HYPOTHESIS_NIN1)
         fprintf(fp, "%uIN1", h->games);
      else
         fputs(mapper_name(h->mapper), fp);
   }
   fprintf(fp, "]; analysis-bytes=%zu physical-bytes=%zu\n",
           r->analysis_size, r->physical_size);
   for (i = 0u; i < r->hypothesis_count; ++i) {
      const mapper_hypothesis_t *h = &r->hypotheses[i];
      if (!h->state_space_evaluated) continue;
      fputs("; hypothesis state-space: ", fp);
      if (h->kind == MAPPER_HYPOTHESIS_NIN1)
         fprintf(fp, "%uIN1", h->games);
      else
         fputs(mapper_name(h->mapper), fp);
      fprintf(fp,
              " startups=%zu live=%zu contexts=%zu unknown-branch-forks=%zu instructions=%zu halts=%zu%s\n",
              h->state_space_startup_states,
              h->state_space_live_startup_states,
              h->state_space_contexts,
              h->state_space_branch_forks,
              h->state_space_instructions,
              h->state_space_halts,
              h->state_space_viable ? "" : "; no RESET-reachable state");
      fputs("; hypothesis viability: ", fp);
      if (h->kind == MAPPER_HYPOTHESIS_NIN1) fprintf(fp, "%uIN1", h->games);
      else fputs(mapper_name(h->mapper), fp);
      fprintf(fp,
              " live=%zu dead=%zu weak=%zu invalid-targets=%zu invalid-bus=%zu halt-paths=%zu\n",
              h->state_space_live_startup_states,
              h->state_space_dead_startup_states,
              h->state_space_weak_startup_states,
              h->state_space_invalid_target_paths,
              h->state_space_invalid_hardware_paths,
              h->state_space_halt_paths);
      if (h->state_space_ram_instructions != 0u ||
          h->state_space_ram_source_bytes != 0u || h->state_space_grp_sources != 0u) {
         fputs("; hypothesis provenance: ", fp);
         if (h->kind == MAPPER_HYPOTHESIS_NIN1) fprintf(fp, "%uIN1", h->games);
         else fputs(mapper_name(h->mapper), fp);
         fprintf(fp, " RAM-insns=%zu RAM-ROM-sources=%zu GRP-sources=%zu\n",
                 h->state_space_ram_instructions,
                 h->state_space_ram_source_bytes,
                 h->state_space_grp_sources);
      }
      if (h->bank_account_count != 0u) {
         size_t bi;
         fputs("; hypothesis bank coverage: ", fp);
         if (h->kind == MAPPER_HYPOTHESIS_NIN1) fprintf(fp, "%uIN1", h->games);
         else fputs(mapper_name(h->mapper), fp);
         fprintf(fp, " %s required=%zu explained=%zu unexplained=%zu bank-size=%zu\n",
                 h->bank_account_complete ? "complete" : "incomplete",
                 h->bank_account_required, h->bank_account_explained,
                 h->bank_account_unexplained, h->bank_account_size);
         for (bi = 0u; bi < h->bank_account_count; ++bi) {
            fprintf(fp, ";   %s %zu: ",
                    h->kind == MAPPER_HYPOTHESIS_NIN1 ? "constituent" : "bank", bi);
            emit_bank_evidence(fp, h->bank_evidence[bi]);
            fputc('\n', fp);
         }
      }
   }
}
static void emit_mapper_refinement_evidence(FILE *fp, const analysis_t *a)
{
   const mapper_refinement_t *r = &a->mapper_refinement;
   size_t i;
   if (a->mapper_overridden || r->tested <= 1u) return;

   fprintf(fp, "; mapper hypothesis comparison: %zu tested, %zu remain after execution/signature comparison\n",
           r->tested, r->survived);
   switch (r->selection_reason) {
   case MAPPER_SELECTION_SINGLE_VIABLE:
      fputs("; mapper evidence: ", fp);
      if (r->winner_kind == MAPPER_HYPOTHESIS_NIN1) fprintf(fp, "%uIN1", r->winner_games);
      else fputs(mapper_name(r->winner), fp);
      fputs(" selected after hard contradictions eliminated every alternative\n", fp);
      break;
   case MAPPER_SELECTION_A7_POSITIVE_EVIDENCE:
      fputs("; mapper evidence: ", fp);
      if (r->winner_kind == MAPPER_HYPOTHESIS_NIN1) fprintf(fp, "%uIN1", r->winner_games);
      else fputs(mapper_name(r->winner), fp);
      fputs(" selected by mapper-specific execution/bank-completeness evidence\n", fp);
      break;
   case MAPPER_SELECTION_EXPLICIT_SIGNATURE:
      fprintf(fp, "; mapper evidence: %s selected by explicit VCSC mapper signature after execution tied\n",
              mapper_name(r->winner));
      break;
   case MAPPER_SELECTION_A7_DETECTOR_PRIOR:
      fprintf(fp, "; mapper evidence: %s selected by established static detector prior after execution tied\n",
              mapper_name(r->winner));
      break;
   case MAPPER_SELECTION_A7_NIN1:
      fprintf(fp, "; mapper evidence: %uIN1 selected by exhaustive cart/container hypothesis comparison\n",
              r->winner_games);
      break;
   case MAPPER_SELECTION_A7_NIN1_STRUCTURE:
      fprintf(fp, "; mapper evidence: %uIN1 selected by strong independently executable constituent structure\n",
              r->winner_games);
      break;
   case MAPPER_SELECTION_A7_EQUIVALENT_PRESENTATION:
      fputs("; mapper evidence: mapper identity remains ambiguous between plain 4K and one-bank FC; observed mapping is equivalent, so plain 4K code presentation is conservative\n", fp);
      break;
   case MAPPER_SELECTION_A7_BASELINE_TOPOLOGY:
      fputs("; mapper evidence: conventional structural topology selected after evidence-free special-hardware hypotheses were eliminated\n", fp);
      break;
   case MAPPER_SELECTION_A7_AMBIGUOUS_RAW:
      fprintf(fp, "; mapper evidence: %zu hypotheses remain genuinely ambiguous; using exact unknown/raw presentation (no size/default tie-break)\n",
              r->survived);
      break;
   case MAPPER_SELECTION_A7_CONFLICT_RAW:
      fputs("; mapper evidence: sole execution-viable hypothesis has no independent mapper evidence while a contradicted alternative has an established family signature; using exact unknown/raw presentation\n", fp);
      break;
   case MAPPER_SELECTION_A7_UNSUPPORTED_RAW:
      fputs("; mapper evidence: recognized unsupported CDF/CDFJ-family fingerprint; preserving exact bytes as unknown/raw pending CDF-family support\n", fp);
      break;
   case MAPPER_SELECTION_A7_UNSUPPORTED_DPCP_RAW:
      fputs("; mapper evidence: recognized unsupported DPC+ fingerprint; preserving exact bytes as unknown/raw pending DPC+ support\n", fp);
      break;
   case MAPPER_SELECTION_NO_VIABLE_RAW:
      fputs("; mapper evidence: every executable mapper hypothesis has a hard contradiction; using unknown/raw pending the normal zero-code failure check\n", fp);
      break;
   case MAPPER_SELECTION_LEGACY_AMBIGUOUS:
   case MAPPER_SELECTION_REMAINING_AFTER_LEGACY_REJECTED:
   case MAPPER_SELECTION_NO_VIABLE_LEGACY:
      fputs("; mapper evidence: legacy compatibility selection reason remained unexpectedly active\n", fp);
      break;
   case MAPPER_SELECTION_NONE:
   default:
      fprintf(fp, "; mapper evidence: %s retained after exhaustive hypothesis comparison\n",
              mapper_name(r->winner));
      break;
   }
   for (i = 0u; i < r->hypothesis_count; ++i)
      if (r->hypotheses[i].evaluated)
         emit_mapper_hypothesis_evidence(fp, &r->hypotheses[i]);
}


static void emit_header(FILE *fp, const analysis_t *a, const char *input,
                        const char sha[65])
{
   size_t i;
   fprintf(fp, "; generated by vcsc-disas %s\n", VERSION);
   fprintf(fp, "; input: %s\n", input);
   fprintf(fp, "; input bytes: %zu\n", a->physical_size ? a->physical_size : a->rom_size);
   fprintf(fp, "; input sha256: %s\n", sha);
   if (a->duplicate_copy_count > 1u) {
      fprintf(fp,
              "; duplicate analysis view: %zu unique bytes x %zu exact physical copies%s\n",
              a->duplicate_unique_size, a->duplicate_copy_count,
              a->duplicate_view_active ? "" : "; explicit layout keeps physical mapper analysis");
      fprintf(fp,
              "; duplicate provenance: unique byte U maps to physical U + N*$%zX for N=0..%zu\n",
              a->duplicate_unique_size, a->duplicate_copy_count - 1u);
   }
   if (a->physical_account_bank_count != 0u) {
      size_t duplicate_banks = 0u, fill_banks = 0u;
      for (i = 0u; i < a->physical_account_bank_count; ++i) {
         if (a->physical_bank_explanation[i] & PHYSICAL_BANK_DUPLICATE)
            ++duplicate_banks;
         if (a->physical_bank_explanation[i] & PHYSICAL_BANK_FILL)
            ++fill_banks;
      }
      if (duplicate_banks != 0u || fill_banks != 0u)
         fprintf(fp,
                 "; physical bank accounting: %zu x %zu bytes; %zu exact duplicate bank%s; %zu erased/fill bank%s\n",
                 a->physical_account_bank_count, a->physical_account_bank_size,
                 duplicate_banks, duplicate_banks == 1u ? "" : "s",
                 fill_banks, fill_banks == 1u ? "" : "s");
   }
   emit_mapper_hypothesis_enumeration(fp, a);
   {
      const char *mname = mapper_name(a->mapper);
      char scname[32];
      if (superchip_active(a) && a->mapper == MAP_4K) {
         mname = "4KSC";
      }
      else if (superchip_active(a) &&
               (a->mapper == MAP_F8 || a->mapper == MAP_F6 || a->mapper == MAP_F4 ||
                a->mapper == MAP_BF || a->mapper == MAP_DF || a->mapper == MAP_EF)) {
         snprintf(scname, sizeof(scname), "%sSC", mname);
         mname = scname;
      }
      if (a->mapper_overridden)
         fprintf(fp, "; mapper: %s (override; %d decoded hotspot access%s, "
                     "%d SC write%s, %d SC RMW access%s, %d SC read%s, %u SC paired offset%s, %d native split-RAM RMW access%s)\n",
                 mname, a->hotspot_refs, a->hotspot_refs == 1 ? "" : "es",
                 a->superchip_write_refs, a->superchip_write_refs == 1 ? "" : "s",
                 a->superchip_rmw_accesses,
                 a->superchip_rmw_accesses == 1 ? "" : "es",
                 a->superchip_read_refs, a->superchip_read_refs == 1 ? "" : "s",
                 superchip_paired_offsets(a), superchip_paired_offsets(a) == 1u ? "" : "s",
                 a->split_ram_rmw_accesses,
                 a->split_ram_rmw_accesses == 1 ? "" : "es");
      else
         fprintf(fp, "; mapper: %s (%s confidence; %d decoded hotspot access%s, "
                     "%d SC write%s, %d SC RMW access%s, %d SC read%s, %u SC paired offset%s, %d native split-RAM RMW access%s)\n",
                 mname,
                 a->mapper == MAP_RAW ? "unknown" :
                    (a->mapper == MAP_DPC || a->mapper == MAP_FA || a->mapper == MAP_FA2 || mapper_is_wd_family(a->mapper) || a->mapper == MAP_E0 || a->mapper == MAP_3EX || a->mapper == MAP_OMNI ||
                     (!a->ignore_signature &&
                      ((a->mapper == MAP_E7 && is_probably_e7(a->rom, a->rom_size)) ||
                       (a->mapper == MAP_3E && is_probably_3e(a->rom, a->rom_size)) ||
                       (a->mapper == MAP_FE && is_probably_fe(a->rom, a->rom_size)) ||
                       (a->mapper == MAP_FC && is_probably_fc(a->rom, a->rom_size)) ||
                       (a->mapper == MAP_F0 && is_probably_f0(a->rom, a->rom_size)))) ||
                     a->mapper == MAP_CV || a->mapper == MAP_JANE || a->mapper == MAP_0840 || a->mapper == MAP_UA || a->mapper == MAP_UASW || a->mapper == MAP_0FA0 || a->mapper == MAP_AR ? "high" :
                     ((a->hotspot_refs || superchip_active(a)) ? "high" : "medium")),
                 a->hotspot_refs, a->hotspot_refs == 1 ? "" : "es",
                 a->superchip_write_refs, a->superchip_write_refs == 1 ? "" : "s",
                 a->superchip_rmw_accesses,
                 a->superchip_rmw_accesses == 1 ? "" : "es",
                 a->superchip_read_refs, a->superchip_read_refs == 1 ? "" : "s",
                 superchip_paired_offsets(a), superchip_paired_offsets(a) == 1u ? "" : "s",
                 a->split_ram_rmw_accesses,
                 a->split_ram_rmw_accesses == 1 ? "" : "es");
   }
   emit_mapper_refinement_evidence(fp, a);
   if (a->container_ambiguous) {
      fprintf(fp,
              "; container evidence: %uIN1 viable; %u/%u independent %zu-byte slices have real RESET roots and established code\n",
              a->container_candidate_games,
              a->container_candidate_viable_slices,
              a->container_candidate_games,
              a->container_candidate_slice_size);
      fprintf(fp,
              "; container result: ambiguous %s vs %uIN1; retained %s as the conventional whole-image interpretation\n",
              mapper_name(a->mapper), a->container_candidate_games,
              mapper_name(a->mapper));
   }
   if (superchip_layout_signature(a))
      fprintf(fp, "; Superchip structural evidence: first 128 bytes duplicated at +$080 in every 4K bank\n");
   if (a->mapper == MAP_AR) {
      fprintf(fp, "; Starpath/Arcadia Supercharger fast-load image: %zu load%s x 8448 bytes (8192 page-data bytes + 256-byte header each)\n",
              a->ar_load_count, a->ar_load_count == 1u ? "" : "s");
      fprintf(fp, "; Supercharger runtime: 6K RAM in three 2K banks plus 2K BIOS ROM; two independent 2K cartridge windows are selected by header/control state\n");
      fprintf(fp, "; reconstructed payload instruction starts: %zu; physical load bytes remain raw for byte-exact round trip\n",
              a->ar_instruction_count);
      for (i = 0u; i < a->ar_load_count; ++i) {
         const ar_load_t *load = &a->ar_loads[i];
         fprintf(fp, "; AR load %zu: file $%04zX..$%04zX, load-id=$%02X, start=$%04X, control=$%02X, pages=%u, header-checksum=%s, page-checksums=%s\n",
                 i, load->file_offset, load->file_offset + AR_LOAD_SIZE - 1u,
                 load->load_id, load->start, load->control, (unsigned)load->page_count,
                 load->header_checksum_ok ? "ok" : "BAD",
                 load->page_checksums_ok ? "ok" : "BAD");
      }
   }
   else if (a->mapper != MAP_RAW) {
      fprintf(fp, "; %s banks: %zu x %zu bytes\n",
              a->duplicate_view_active ? "analysis" : "physical",
              a->bank_count, a->bank_size);
      if (a->doubled_2k_dump) {
         if (a->mapper == MAP_CV)
            fprintf(fp, "; preservation image: CV 2K ROM duplicated byte-for-byte to 4K; final copy retained raw for exact round trip\n");
         else
            fprintf(fp, "; preservation image: 2K ROM duplicated byte-for-byte to 4K; second copy retained raw for exact round trip\n");
      }
      if (a->doubled_4k_dump)
         fprintf(fp, "; preservation image: 4K ROM duplicated byte-for-byte to 8K; second copy retained raw for exact round trip\n");
      if (a->mapper == MAP_CV && a->rom_size == 4096u &&
          a->physical_size == 4096u) {
         if (memcmp(a->physical_rom, a->physical_rom + 2048u, 2048u) == 0)
            fprintf(fp, "; preservation image: CV 2K ROM duplicated byte-for-byte to 4K; final 2K are analyzed as ROM\n");
         else
            fprintf(fp, "; preservation image: Stella 4K CV save form; first 1K seeds cartridge RAM, middle 1K is preserved storage, final 2K are ROM\n");
      }
      if (a->odd_4k_dump) {
         if (a->physical_size < 4096u)
            fprintf(fp, "; preservation image: %zu-byte short 4K dump; Stella-compatible analysis zero-fills %zu missing tail byte%s, but generated source preserves the original file length\n",
                    a->physical_size, 4096u - a->physical_size,
                    4096u - a->physical_size == 1u ? "" : "s");
         else
            fprintf(fp, "; preservation image: %zu-byte overlong 4K dump; Stella-compatible analysis ignores %zu trailing byte%s, retained raw for exact round trip\n",
                    a->physical_size, a->physical_size - 4096u,
                    a->physical_size - 4096u == 1u ? "" : "s");
      }
      if (a->mapper == MAP_OMNI)
         fputs("; OMNI: fixed vectors in file chunk 7 at $FFFA-$FFFF; no startup bank latch\n"
               "; OMNI: $1000-$1FFF is writable cartridge RAM; $3000,$5000,$7000,$9000,$B000,$D000,$F000 are direct 4K ROM islands\n", fp);
      else fprintf(fp, "; reset/power-on bank: %zu (%s)\n", a->reset_bank,
              a->reset_bank_overridden ? "override" :
              (large_4k_index(a->mapper) < LARGE_4K_COUNT || a->mapper == MAP_3EPLUS) ? "mapper default" :
              (a->mapper == MAP_FA ? "FA hardware default" :
               (a->mapper == MAP_FA2 ? "FA2 hardware bank 0" :
               (a->mapper == MAP_JANE ? "JANE hardware default" :
               (a->mapper == MAP_0840 ? "0840 hardware default" :
               ((a->mapper == MAP_UA || a->mapper == MAP_UASW) ? "UA hardware default" :
               (a->mapper == MAP_0FA0 ? "0FA0 hardware default" :
                (a->mapper == MAP_E0 ? "E0 fixed vector bank" :
                 (a->mapper == MAP_GL ? "GL ROM bank 0 mirrored into all four 1K segments" :
                 (a->mapper == MAP_CM ? "CM hardware bank 3; RAM disabled" :
                 (a->mapper == MAP_E7 ? "E7 fixed final-2K vector bank; lower ROM bank 0 and RAM block 0 at power-on" :
                 (a->mapper == MAP_3EX ? "3EX fixed final-2K vector bank; lower ROM bank 0 at power-on" :
                  a->mapper == MAP_3E ? "3E fixed final-2K vector bank; lower ROM bank 0 at power-on" :
                  (a->mapper == MAP_3F ? "3F fixed final-2K vector bank; lower bank 0 at power-on" :
                   (a->mapper == MAP_FE ? "FE deterministic bank 0" :
                    (a->mapper == MAP_FC ? "FC hardware bank 0; pending target 0" :
                     (a->mapper == MAP_F0 ? "F0 hardware bank 15" :
                  (mapper_is_wd_family(a->mapper) ? "WD configuration-0 vector bank" : "heuristic")))))))))))))))));
      if (a->reset_open_bus_brk)
         fprintf(fp, "; reset bootstrap: RESET=$0000 leaves $00 on the data bus; opcode fetch from write-only TIA $0000 returns open-bus $00 (BRK), so startup continues through the IRQ/BRK vector\n");
      for (i = 0; i < a->bank_count; ++i) {
         const bank_t *b = &a->banks[i];
         if (b->origin_overridden)
            fprintf(fp, "; bank %zu: file $%04zX..$%04zX, origin $%04X, override\n",
                    i, b->file_offset, b->file_offset + b->size - 1u, b->origin);
         else
            fprintf(fp, "; bank %zu: file $%04zX..$%04zX, origin $%04X, score %d%s\n",
                    i, b->file_offset, b->file_offset + b->size - 1u,
                    b->origin, b->origin_score,
                    b->reset_vector_evidence ? ", RESET-vector evidence" : "");
      }
      if (a->mapper == MAP_FA)
         fprintf(fp, "; FA cartridge RAM: write $1000-$10FF, read $1100-$11FF; bank 2 powers up\n");
      if (a->mapper == MAP_FA2)
         fprintf(fp, "; FA2 cartridge RAM: write $1000-$10FF, read $1100-$11FF; $1FF5-$1FFA/$1FFB select six/seven 4K banks; bank 0 powers up; Harmony $1FF4 persistence is not modeled\n");
      if (a->mapper == MAP_CV)
         fprintf(fp, "; CV cartridge RAM: read $1000-$13FF, write $1400-$17FF (1024 bytes)\n");
      if (a->mapper == MAP_3E)
         fprintf(fp, "; 3E cartridge RAM: $3E selects one of 32 RAM banks; read $F000-$F3FF, write $F400-$F7FF; $3F restores a 2K ROM bank\n");
      if (a->mapper == MAP_3EX)
         fprintf(fp, "; 3EX cartridge RAM: %u x 1 KiB banks declared at file size-6; $3E selects RAM (read $1000-$13FF, write $1400-$17FF), $3F selects the combined ROM/RAM index\n",
                 threee_ram_bank_count(a));
      if (a->mapper == MAP_JANE)
         fprintf(fp, "; JANE selectors: $1FF0->$0, $1FF1->$1, $1FF8->$2, $1FF9->$3; bank 1 powers up\n");
      if (a->mapper == MAP_0840)
         fprintf(fp, "; 0840 selectors: below-window accesses with A11=1 use A6 ($0800->$0, $0840->$1); bank 0 powers up\n");
      if (a->mapper == MAP_UA)
         fprintf(fp, "; UA selectors: (A & $1260)==$0220->$0, ==$0240->$1; aliases include $02A0/$02C0; bank 0 powers up\n");
      if (a->mapper == MAP_UASW)
         fprintf(fp, "; UASW selectors: UA alias decoder with swapped association ($0220->$1, $0240->$0); bank 0 powers up\n");
      if (a->mapper == MAP_0FA0)
         fprintf(fp, "; 0FA0 selectors: (A & $16E0)==$06A0->$0, ==$06C0->$1; canonical aliases $0FA0/$0FC0; bank 1 powers up\n");
      if (a->mapper == MAP_E0) {
         fprintf(fp, "; E0 segments: $1000-$13FF, $1400-$17FF, $1800-$1BFF are independently banked 1K windows; $1C00-$1FFF is fixed physical bank 7\n");
         fprintf(fp, "; E0 selectors: $1FE0-$1FE7 select segment 0, $1FE8-$1FEF segment 1, $1FF0-$1FF7 segment 2; reset maps physical banks 4,5,6,7\n");
      }
      if (a->mapper == MAP_GL) {
         fprintf(fp, "; GL segments: four independently selected 1K cartridge windows at $1000,$1400,$1800,$1C00; ROM bank 0 is mirrored into all four at reset\n");
         fprintf(fp, "; GL selector snoops: reads from RIOT-RAM mirror addresses $0480+x/$0580+x/$0880+x/$0980+x select segments 0..3; low nibble 0..3=ROM bank, 4..F=RAM bank; bit 5 denotes RAM read/write mode\n");
         fprintf(fp, "; GL RAM selections retain bit-5 read/write direction as mapper context; direction is provenance only and does not reject otherwise executable RAM accesses\n");
         fprintf(fp, "; GL intercepted low-address reads have an unspecified/open-bus-like return value; VCSC keeps that value abstract while applying the mapper side effect\n");
         fprintf(fp, "; GL modem/control handling stays conservative: only the known $0C80-page PROM latch is modeled; $0680/$0D80 remain intercepted with unknown returns\n");
         fprintf(fp, "; GL PROM enable overlays $1FC0-$1FDF; disabling it restores the selected segment backing\n");
         if (a->physical_size == 6144u)
            fprintf(fp, "; GL 6K preservation form: file $1000-$17FF is the 2K initial-RAM image copied to the start of 12K GameLine RAM; retained raw for exact reconstruction\n");
      }
      if (a->mapper == MAP_E7) {
         fprintf(fp, "; E7 segments: $1000-$17FF is selectable 2K ROM or 1K split RAM; $1800-$19FF is fixed 256-byte split RAM; $1A00-$1FFF is fixed final ROM\n");
         fprintf(fp, "; E7 selectors: $1FE0-$1FE7 select lower ROM/RAM (8K uses $1FE4-$1FE7; 12K remaps $1FE0/$1FE1); $1FE8-$1FEB select one of four fixed 256-byte RAM blocks\n");
         fprintf(fp, "; E7 RAM aliases: lower RAM write $1000-$13FF/read $1400-$17FF; fixed RAM write $1800-$18FF/read $1900-$19FF\n");
      }
      if (a->mapper == MAP_3F) {
         fprintf(fp, "; 3F segments: $1000-$17FF is a value-selected 2K bank; $1800-$1FFF is the fixed final physical 2K\n");
         fprintf(fp, "; 3F selector semantics: every write to TIA $00-$3F selects lower bank = written value modulo physical-bank count; power-on lower bank is 0; explicit $3F writes are mapper-identification evidence\n");
      }
      if (a->mapper == MAP_3EPLUS) {
         fprintf(fp, "; 3E+ selectors: writes to $3F (ROM) or $3E (RAM); bits 7-6 select a 1K CPU window, bits 5-0 select a physical bank\n");
         fprintf(fp, "; 3E+ RAM aliases within a selected window: read +$000-$1FF, write +$200-$3FF\n");
      }
      if (a->mapper == MAP_FC) {
         fprintf(fp, "; FC switching: write low selector to $1FF8, write high selector to $1FF9, then access $1FFC to commit; code remains in the old bank until commit; bank 0 and pending target 0 power up\n");
      }
      if (a->mapper == MAP_F0) {
         fprintf(fp, "; F0 switching: every read or write of $1FF0 advances physical bank (bank+1)&15; physical bank 15 powers up\n");
      }
      if (a->mapper == MAP_WF8)
         fputs("; WF8 switching: writes to $1FF8 select physical bank by bit 2 ($00 / $04); reads and $1FF9 accesses do not switch; bank 0 powers up\n", fp);
      if (a->mapper == MAP_FE) {
         fprintf(fp, "; FE/SCABS switching: stack access to $01FE arms a one-cycle delayed bank latch; released two-bank JSR idiom uses the following target-high data byte (E/F -> bank 0, C/D -> bank 1); deterministic reset bank is 0\n");
      }
      if (mapper_is_wd_family(a->mapper)) {
         fprintf(fp, "; %s cartridge RAM: read $1000-$103F, write $1040-$107F (64 bytes)\n", mapper_name(a->mapper));
         fprintf(fp, "; %s selector reads: TIA $30-$3F choose one of eight four-segment 1K arrangements\n", mapper_name(a->mapper));
         fprintf(fp, "; %s power-on arrangement 0: logical 1K banks 0,0,1,3 at $1000,$1400,$1800,$1C00\n", mapper_name(a->mapper));
         if (a->wd_bad_dump)
            fprintf(fp, "; WDSW 8195-byte preservation form: logical 1K banks 2 and 3 are reversed in the file; final 3 bytes are non-emulated trailing dump data\n");
      }
      if (a->mapper == MAP_DPC) {
         fprintf(fp, "; DPC auxiliary data ROM: file $2000..$27FF (2048 bytes)\n");
         if (a->rom_size > 10240u)
            fprintf(fp, "; DPC RNG table: file $2800..$%04zX (%zu bytes)\n",
                    a->rom_size - 1u, a->rom_size - 10240u);
      }
   }
   else {
      fprintf(fp, "; physical layout: unsupported size; exact raw fallback\n");
   }
   if (a->proven_brk_returns)
      fprintf(fp, "; static interrupt analysis: %zu provable BRK/IRQ/RTI continuation%s\n",
              a->proven_brk_returns, a->proven_brk_returns == 1u ? "" : "s");
   if (a->concrete_available) {
      fprintf(fp,
              "; concrete RESET discovery: scenarios=%u productive=%u instructions=%u ROM-starts=%u ROM-data-bytes=%u RIOT-RAM-starts=%u RAM-bytes-written=%u%s%s\n",
              a->concrete.scenarios_run, a->concrete.scenarios_with_new_reachability,
              a->concrete.instructions, a->concrete.rom_instruction_starts,
              a->concrete.rom_data_bytes_read,
              a->concrete.ram_instruction_starts, a->concrete.ram_bytes_written,
              a->concrete.halted ? "; CPU halted" : "",
              a->concrete.instruction_limit ? "; bounded instruction limit reached" :
                 (a->concrete.converged ? "; reachability converged" :
                  (a->concrete.top_level_return ? "; top-level return reached" : "")));
      fprintf(fp,
              "; concrete neutral final CPU: PC=$%04X A=$%02X X=$%02X Y=$%02X SP=$%02X P=$%02X; startup first explores COLOR/BW+difficulty baselines with SELECT/RESET released and requires 10 VBLANK assertions before convergence once VBLANK is used; when SWCHB is read, each SELECT/RESET scenario runs 10 VBLANK frames released, 10 pressed, then 10 released (instruction-timed fallback only when no VBLANK clock exists)\n",
              a->concrete.final_pc, a->concrete.final_a, a->concrete.final_x,
              a->concrete.final_y, a->concrete.final_sp, a->concrete.final_p);
      if (a->h2_seed_runs)
         fprintf(fp, "; iterative static/concrete discovery feedback: rounds=%u exact-static-seeds=%u new-reachability=%u\n",
                 a->h2_rounds, a->h2_seed_runs, a->h2_new_reachability);
   }

   {
      inference_evidence_t e;
      const char *video, *vconf, *ctl0, *c0conf, *ctl1, *c1conf;
      collect_inference_evidence(a, &e);
      infer_video(&e, a->input_name, &video, &vconf);
      infer_controller_port(&e, 0, &ctl0, &c0conf);
      infer_controller_port(&e, 1, &ctl1, &c1conf);
      if (a->video_override)
         fprintf(fp, "; video: %s (override)\n",
                 video_override_display(a->video_override));
      else
         fprintf(fp, "; video: %s (%s confidence)\n", video, vconf);
      if (a->controller_override[0])
         fprintf(fp, "; controller port 0: %s (override)\n",
                 controller_override_display(a->controller_override[0]));
      else
         fprintf(fp, "; controller port 0: %s (%s confidence)\n", ctl0, c0conf);
      if (a->controller_override[1])
         fprintf(fp, "; controller port 1: %s (override)\n",
                 controller_override_display(a->controller_override[1]));
      else
         fprintf(fp, "; controller port 1: %s (%s confidence)\n", ctl1, c1conf);
      if (a->verbose) {
         fprintf(fp, "; evidence: SWCHA read=%u unqualified=%u write=%u port0=%u port1=%u\n",
                 e.swcha_read, e.swcha_unqualified_read, e.swcha_write,
                 e.swcha_port_read[0], e.swcha_port_read[1]);
         fprintf(fp, "; evidence: INPT0..5=%u,%u,%u,%u,%u,%u VBLANK-write=%u driving=%u,%u\n",
                 e.inpt[0], e.inpt[1], e.inpt[2], e.inpt[3], e.inpt[4], e.inpt[5],
                 e.vblank_write, e.driving_left, e.driving_right);
         {
            unsigned v;
            fprintf(fp, "; evidence: TIM64T known values");
            if (e.tim64_known_total == 0u) fputs(" none", fp);
            for (v = 0; v < 256u; ++v)
               if (e.tim64_known[v]) fprintf(fp, " %u(x%u)", v, e.tim64_known[v]);
            fputc('\n', fp);
         }
         fprintf(fp, "; evidence: WSYNC loops exact 3=%u 30=%u 36=%u 37=%u 45=%u 192=%u 228=%u broad Nvis=%u Pvis=%u Nblank=%u Pblank=%u\n",
                 e.wsync_3, e.wsync_30, e.wsync_36, e.wsync_37, e.wsync_45,
                 e.wsync_192, e.wsync_228, e.wsync_ntsc_visible,
                 e.wsync_pal_visible, e.wsync_ntsc_blank, e.wsync_pal_blank);
         if (e.dynamic_probe_attempted) {
            fprintf(fp, "; evidence: dynamic frame probe frames=%u stable=%s lines=%u range=%u..%u halted=%s limit=%s\n",
                    e.dynamic_probe.frames, e.dynamic_probe.stable ? "yes" : "no",
                    e.dynamic_probe.stable_lines, e.dynamic_probe.min_lines,
                    e.dynamic_probe.max_lines, e.dynamic_probe.halted ? "yes" : "no",
                    e.dynamic_probe.instruction_limit ? "yes" : "no");
         }
         fprintf(fp, "; evidence: dynamic control exits=%d unresolved indirect JMP=%d\n",
                 a->dynamic_control_exits, a->unresolved_indirect_jumps);
      }
   }
   emit_usage_summary(fp, a);
   fprintf(fp, "; exact-byte fallback is authoritative where analysis is uncertain\n\n");
}

static void emit_hardware_equates(FILE *fp)
{
   static const char *const lines[] = {
      "VSYNC=$00","VBLANK=$01","WSYNC=$02","RSYNC=$03","NUSIZ0=$04","NUSIZ1=$05",
      "COLUP0=$06","COLUP1=$07","COLUPF=$08","COLUBK=$09","CTRLPF=$0A","REFP0=$0B",
      "REFP1=$0C","PF0=$0D","PF1=$0E","PF2=$0F","RESP0=$10","RESP1=$11","RESM0=$12",
      "RESM1=$13","RESBL=$14","AUDC0=$15","AUDC1=$16","AUDF0=$17","AUDF1=$18",
      "AUDV0=$19","AUDV1=$1A","GRP0=$1B","GRP1=$1C","ENAM0=$1D","ENAM1=$1E",
      "ENABL=$1F","HMP0=$20","HMP1=$21","HMM0=$22","HMM1=$23","HMBL=$24",
      "VDELP0=$25","VDELP1=$26","VDELBL=$27","RESMP0=$28","RESMP1=$29","HMOVE=$2A",
      "HMCLR=$2B","CXCLR=$2C","CXM0P=$30","CXM1P=$31","CXP0FB=$32","CXP1FB=$33",
      "CXM0FB=$34","CXM1FB=$35","CXBLPF=$36","CXPPMM=$37","INPT0=$38","INPT1=$39",
      "INPT2=$3A","INPT3=$3B","INPT4=$3C","INPT5=$3D","SWCHA=$0280","SWACNT=$0281",
      "SWCHB=$0282","SWBCNT=$0283","INTIM=$0284","TIMINT=$0285","TIM1T=$0294",
      "TIM8T=$0295","TIM64T=$0296","T1024T=$0297",
      NULL
   };
   const char *const *line;
   fputs("; TIA/RIOT symbols used by this disassembly\n", fp);
   for (line = lines; *line; ++line) fprintf(fp, "%s\n", *line);
   fputc('\n', fp);
}


static int vector_slot(const bank_t *b, size_t off, unsigned *slot)
{
   size_t base;
   if (!b->vector_tail_enabled) return 0;
   if (b->size < 6u) return 0;
   base = b->size - 6u;
   if (off < base || off >= b->size || ((off - base) & 1u)) return 0;
   *slot = (unsigned)((off - base) / 2u);
   return *slot < 3u;
}

static int vector_word_can_emit(const bank_t *b, size_t off, unsigned *slot)
{
   if (!vector_slot(b, off, slot)) return 0;
   /* Executable vector bytes must remain independently addressable source.
      Merely having a label on the high byte is not enough to split the word:
      print_exact_cart_reference() can spell that case as low_label + 1. */
   if (b->roles[off] & ROLE_CODE_START) return 0;
   if (b->roles[off + 1u] & ROLE_CODE_START) return 0;
   return 1;
}

static void emit_split_vector_comment(FILE *fp, const analysis_t *a,
                                      size_t bi, size_t off, unsigned slot)
{
   static const char *const names[3] = { "NMI", "RESET", "IRQ/BRK" };
   const bank_t *b = &a->banks[bi];
   uint16_t value = read_word(a->rom + b->file_offset + off);
   fprintf(fp,
           "    ; %s vector = $%04X; vector bytes also participate in executable code\n",
           names[slot], value);
}

static void emit_vector(FILE *fp, const analysis_t *a, size_t bi, size_t off)
{
   static const char *const names[3] = { "NMI", "RESET", "IRQ/BRK" };
   const bank_t *b = &a->banks[bi];
   uint16_t value = read_word(a->rom + b->file_offset + off);
   size_t toff;
   unsigned slot = 0;
   (void)vector_slot(b, off, &slot);
   if (a->mapper == MAP_3EX && slot == 0u) {
      fprintf(fp, "    .byte $%02X, $%02X    ; 3EX RAM bank count minus one, then preserved byte\n",
              value & 0xffu, value >> 8);
      return;
   }
   fprintf(fp, "    .word ");
   if (a->mapper == MAP_OMNI)
      emit_omni_operand(fp, a, value);
   else if (cart_target_offset(b, value, &toff) &&
       (uint16_t)(b->origin + (uint16_t)toff) == value &&
       (b->roles[toff] & ROLE_LABEL))
      print_exact_cart_reference(fp, a, bi, toff);
   else
      fprintf(fp, "$%04X", value);
   fprintf(fp, "    ; %s vector\n", names[slot]);
}

static void emit_physical_raw_range(FILE *fp, const analysis_t *a,
                                    size_t first, size_t last)
{
   const uint8_t *src = a->physical_rom ? a->physical_rom : a->rom;
   size_t off = first;
   while (off < last) {
      size_t end = off + 16u;
      size_t i;
      if (end > last) end = last;
      fputs("    .byte ", fp);
      for (i = off; i < end; ++i) {
         if (i != off) fputs(", ", fp);
         fprintf(fp, "$%02X", src[i]);
      }
      fputc('\n', fp);
      off = end;
   }
}

static void emit_observed_instruction_operand(FILE *fp, uint8_t opcode,
                                              address_mode_t mode,
                                              uint16_t operand, uint16_t pc,
                                              uint8_t relative_byte)
{
   hw_symbol_t hw;
   int have_hw = hardware_symbol(opcode, mode, operand, &hw);
   if (!have_hw && (mode == AM_ZERO_PAGE_X || mode == AM_ZERO_PAGE_Y))
      have_hw = hardware_symbol(opcode, AM_ZERO_PAGE, operand, &hw);
   else if (!have_hw && (mode == AM_ABSOLUTE_X || mode == AM_ABSOLUTE_Y))
      have_hw = hardware_symbol(opcode, AM_ABSOLUTE, operand, &hw);

   switch (mode) {
   case AM_ACCUMULATOR: fputs(" A", fp); break;
   case AM_IMMEDIATE: fprintf(fp, " #$%02X", (unsigned)(operand & 0xffu)); break;
   case AM_ZERO_PAGE:
      fputc(' ', fp);
      if (have_hw) emit_hw_operand(fp, &hw, operand);
      else fprintf(fp, "$%02X", (unsigned)(operand & 0xffu));
      break;
   case AM_ZERO_PAGE_X:
   case AM_ZERO_PAGE_Y:
      fputc(' ', fp);
      if (have_hw) emit_hw_operand(fp, &hw, operand);
      else fprintf(fp, "$%02X", (unsigned)(operand & 0xffu));
      fprintf(fp, ",%c", mode == AM_ZERO_PAGE_X ? 'X' : 'Y');
      break;
   case AM_RELATIVE: {
      uint16_t target = (uint16_t)(pc + 2u + (int8_t)relative_byte);
      fprintf(fp, " $%04X", target);
      break;
   }
   case AM_ABSOLUTE:
      fputc(' ', fp);
      if (have_hw) emit_hw_operand(fp, &hw, operand);
      else fprintf(fp, "$%04X", operand);
      break;
   case AM_ABSOLUTE_X:
   case AM_ABSOLUTE_Y:
      fputc(' ', fp);
      if (have_hw) emit_hw_operand(fp, &hw, operand);
      else fprintf(fp, "$%04X", operand);
      fprintf(fp, ",%c", mode == AM_ABSOLUTE_X ? 'X' : 'Y');
      break;
   case AM_INDIRECT: fprintf(fp, " ($%04X)", operand); break;
   case AM_INDEXED_INDIRECT: fprintf(fp, " ($%02X,X)", (unsigned)(operand & 0xffu)); break;
   case AM_INDIRECT_INDEXED: fprintf(fp, " ($%02X),Y", (unsigned)(operand & 0xffu)); break;
   case AM_IMPLIED: break;
   }
}

static void emit_concrete_ram_instruction(FILE *fp, const analysis_t *a,
                                          unsigned idx)
{
   const vcsc_concrete_result_t *r = &a->concrete;
   uint16_t pc = r->ram_exec_pc[idx];
   unsigned len = r->ram_exec_len[idx];
   const uint8_t *bytes = r->ram_exec_bytes + idx * VCSC_CONCRETE_MAX_INSN_BYTES;
   uint8_t opcode = bytes[0];
   address_mode_t mode = (address_mode_t)opcode_modes[opcode];
   const char *mn = opcode_mnemonics[opcode];
   uint16_t operand = len >= 2u ? bytes[1] : 0u;
   unsigned j;
   int contiguous_source = 1;
   uint32_t source = r->ram_exec_source[idx * VCSC_CONCRETE_MAX_INSN_BYTES];
   if (len >= 3u) operand |= (uint16_t)bytes[2] << 8;

   fprintf(fp, "; $%04X: ", pc);
   for (j = 0; j < VCSC_CONCRETE_MAX_INSN_BYTES; ++j) {
      if (j < len) fprintf(fp, "%02X ", bytes[j]);
      else fputs("   ", fp);
   }
   fprintf(fp, "  %s", mn);
   emit_observed_instruction_operand(fp, opcode, mode, operand, pc,
                                     len >= 2u ? bytes[1] : 0u);
   if (source != VCSC_CONCRETE_NO_SOURCE) {
      for (j = 1; j < len; ++j) {
         uint32_t sj = r->ram_exec_source[idx * VCSC_CONCRETE_MAX_INSN_BYTES + j];
         if (sj != source + j) { contiguous_source = 0; break; }
      }
      if (contiguous_source)
         fprintf(fp, "    ; copied from ROM file $%04" PRIX32, source);
      else
         fprintf(fp, "    ; first byte copied from ROM file $%04" PRIX32, source);
   }
   fputc('\n', fp);
}


static void emit_provenance_ram_execution(FILE *fp, const analysis_t *a)
{
   size_t i;
   if (a->provenance_ram_exec_count == 0u) return;
   fputs("\n; ---- RIOT RAM execution discovered by mapper-local provenance ----\n", fp);
   fputs("; Each distinct byte pattern at a RAM PC is retained; ROM sources are physical file offsets.\n", fp);
   for (i = 0u; i < a->provenance_ram_exec_count; ++i) {
      const provenance_ram_instruction_t *r = &a->provenance_ram_exec[i];
      uint8_t opcode = r->bytes[0];
      address_mode_t mode = (address_mode_t)opcode_modes[opcode];
      uint16_t operand = r->len >= 2u ? r->bytes[1] : 0u;
      unsigned j;
      if (r->len >= 3u) operand |= (uint16_t)r->bytes[2] << 8;
      fprintf(fp, "; $%04X: ", r->pc);
      for (j = 0u; j < VCSC_CONCRETE_MAX_INSN_BYTES; ++j) {
         if (j < r->len) fprintf(fp, "%02X ", r->bytes[j]);
         else fputs("   ", fp);
      }
      fprintf(fp, "  %s", opcode_mnemonics[opcode]);
      emit_observed_instruction_operand(fp, opcode, mode, operand, r->pc,
                                        r->len >= 2u ? r->bytes[1] : 0u);
      fputs("    ; ROM sources", fp);
      for (j = 0u; j < r->len; ++j) {
         provenance_t src = r->sources[j];
         if (src == PROVENANCE_NONE) fputs(" --", fp);
         else fprintf(fp, " $%04" PRIX32, (uint32_t)(src - 1u));
      }
      fputc('\n', fp);
   }
}

static void emit_concrete_ram_execution(FILE *fp, const analysis_t *a)
{
   unsigned i;
   if (!a->concrete_available || a->concrete.ram_instruction_starts == 0u) return;
   fputs("\n; ---- concrete RIOT RAM execution (comment-only discovery) ----\n", fp);
   fputs("; These bytes were observed executing from RIOT RAM during the bounded RESET run.\n", fp);
   fputs("; They do not add output bytes; ROM provenance is shown when the write path is known.\n", fp);
   for (i = 0; i < VCSC_CONCRETE_RIOT_RAM_SIZE; ++i)
      if (a->concrete.ram_exec_start[i]) emit_concrete_ram_instruction(fp, a, i);
}


static void emit_ar_payload_instruction(FILE *fp, const ar_load_t *load,
                                        uint16_t pc)
{
   size_t slot = (size_t)(pc & 0x0fffu);
   unsigned len = load->exec_len[slot];
   uint8_t bytes[3] = { 0, 0, 0 };
   uint32_t sources[3] = { AR_NO_SOURCE, AR_NO_SOURCE, AR_NO_SOURCE };
   uint8_t opcode;
   address_mode_t mode;
   const char *mn;
   uint16_t operand = 0u;
   unsigned j;
   int contiguous = 1;
   if (len == 0u || len > 3u) return;
   for (j = 0u; j < len; ++j)
      if (!ar_fetch_byte(load, (uint16_t)(pc + j), &bytes[j], &sources[j])) return;
   opcode = bytes[0];
   mode = (address_mode_t)opcode_modes[opcode];
   mn = opcode_mnemonics[opcode];
   if (len >= 2u) operand = bytes[1];
   if (len >= 3u) operand |= (uint16_t)bytes[2] << 8;

   fprintf(fp, "; $%04X: ", pc);
   for (j = 0u; j < 3u; ++j) {
      if (j < len) fprintf(fp, "%02X ", bytes[j]);
      else fputs("   ", fp);
   }
   fprintf(fp, "  %s", mn);
   emit_observed_instruction_operand(fp, opcode, mode, operand, pc,
                                     len >= 2u ? bytes[1] : 0u);
   if (sources[0] != AR_NO_SOURCE) {
      for (j = 1u; j < len; ++j)
         if (sources[j] != sources[0] + j) contiguous = 0;
      if (contiguous)
         fprintf(fp, "    ; loaded from file $%04" PRIX32, sources[0]);
      else
         fprintf(fp, "    ; first byte loaded from file $%04" PRIX32, sources[0]);
   }
   fputc('\n', fp);
}

static void emit_ar_payloads(FILE *fp, const analysis_t *a)
{
   size_t i, slot;
   fputs("\n; ---- Starpath/Arcadia Supercharger reconstructed RAM payloads ----\n", fp);
   fputs("; Comment-only runtime view: physical 8448-byte load images above remain the exact output bytes.\n", fp);
   fputs("; Each load is reconstructed from its page map; nonzero multi-load IDs inherit the previous RAM image.\n", fp);
   fputs("; Static flow begins at the header start address under the header's initial bank configuration.\n", fp);
   fputs("; A path stops when it changes the $FFF8 configuration without a proven data-hold value.\n", fp);
   for (i = 0u; i < a->ar_load_count; ++i) {
      const ar_load_t *load = &a->ar_loads[i];
      fprintf(fp,
              "\n; load %zu: file $%04zX, load-id=$%02X, start=$%04X, control=$%02X, pages=%u, header-checksum=%s, page-checksums=%s, decoded-starts=%zu\n",
              i, load->file_offset, load->load_id, load->start, load->control,
              (unsigned)load->page_count,
              load->header_checksum_ok ? "ok" : "BAD",
              load->page_checksums_ok ? "ok" : "BAD",
              load->instruction_count);
      for (slot = 0u; slot < AR_WINDOW_SIZE; ++slot)
         if (load->exec_start[slot])
            emit_ar_payload_instruction(fp, load, (uint16_t)(0xf000u + slot));
   }
}

static int emit_source(FILE *fp, const analysis_t *a, const char *input,
                       const char sha[65])
{
   size_t bi;
   emit_header(fp, a, input, sha);
   {
      size_t physical_size = a->physical_size ? a->physical_size : a->rom_size;
      if (physical_size > 0x10000u) {
         /* Direct assembler output uses physical file offsets as .org values.
          * Widen the default segment beyond the 16-bit CPU address space so
          * large 3F and preservation images can still round-trip through Intel
          * HEX while .rorg keeps every runtime address strictly 16-bit.  Leave
          * one extra 64K page of layout headroom for intermediate relaxation
          * passes; it emits no bytes. */
         fprintf(fp, ".segmentdef \"__default__\", $0000, $%zX\n",
                 physical_size + 0x10000u);
      }
   }
   if (a->mapper == MAP_AR) {
      size_t li;
      for (li = 0u; li < a->ar_load_count; ++li) {
         size_t begin = li * AR_LOAD_SIZE;
         size_t end = begin + AR_LOAD_SIZE;
         fprintf(fp, "; ---- Supercharger load %zu physical image ----\n", li);
         fprintf(fp, ".org $%04zX\n", begin);
         emit_physical_raw_range(fp, a, begin, end);
      }
      emit_ar_payloads(fp, a);
      return ferror(fp) == 0;
   }
   if (analysis_uses_hardware_symbols(a))
      emit_hardware_equates(fp);
   if (a->mapper == MAP_RAW) {
      size_t raw_size = a->physical_size ? a->physical_size : a->rom_size;
      fprintf(fp, ".org $0000\n");
      emit_physical_raw_range(fp, a, 0u, raw_size);
      return ferror(fp) == 0;
   }

   if (a->mapper == MAP_CV && a->rom_size == 4096u &&
       a->physical_size == 4096u) {
      fputs("; ---- CV preservation prefix (saved RAM/padding or duplicate ROM) ----\n", fp);
      fputs(".org $0000\n", fp);
      emit_physical_raw_range(fp, a, 0u, 2048u);
      fputc('\n', fp);
   }

   for (bi = 0; bi < a->bank_count; ++bi) {
      const bank_t *b = &a->banks[bi];
      size_t off = 0;
      if (a->mapper == MAP_OMNI && bi == 0u)
         fputs("; ---- OMNI cartridge RAM file chunk (not executable ROM) ----\n", fp);
      else fprintf(fp, "; ---- physical bank %zu ----\n", bi);
      fprintf(fp, ".org $%04zX\n", b->file_offset);
      fprintf(fp, ".rorg $%04X\n", b->origin);
      if (a->mapper == MAP_OMNI && bi == 0u) {
         emit_physical_raw_range(fp, a, b->file_offset, b->file_offset + b->size);
         fputs(".rend\n\n", fp);
         continue;
      }
      {
         size_t emit_size = b->size;
         size_t font_group_start = SIZE_MAX;
         size_t font_group_end = 0u;
         if (a->odd_4k_dump && bi == 0u && a->physical_size < emit_size)
            emit_size = a->physical_size;
         while (off < emit_size) {
         if (font_group_start != SIZE_MAX && off < font_group_end &&
             off > font_group_start && ((off - font_group_start) & 7u) == 0u)
            fputc('\n', fp);
         if (b->manual_table_start[off])
            fputs("    ; manual generic data-table hint\n", fp);
         if (b->manual_pointer_start[off] && !b->pointer_start[off])
            fputs("    ; manual pointer-table data role; primary code/vector/raw representation preserved\n", fp);
         if (b->font_start[off]) {
            fputs("    ; probable 8x8 font/graphics table\n", fp);
            font_group_start = off;
            font_group_end = off + b->font_len[off];
            if (font_group_end > emit_size) font_group_end = emit_size;
         }
         emit_composite_sprite_annotation(fp, a, bi, off);
         emit_sprite_annotation(fp, a, bi, off);
         if (b->spec_seed[off])
            fputs("    ; speculative instruction island validated by negative-evidence barrier\n", fp);
         if (b->roles[off] & ROLE_LABEL) {
            emit_label_role_comment(fp, b, off);
            print_label_name(fp, a, bi, off);
            fputs(":\n", fp);
         }
         {
            unsigned vslot;
            if (vector_word_can_emit(b, off, &vslot)) {
               emit_vector(fp, a, bi, off);
               off += 2u;
               continue;
            }
            if (vector_slot(b, off, &vslot))
               emit_split_vector_comment(fp, a, bi, off, vslot);
         }
         if (b->pointer_start[off]) {
            unsigned words = b->pointer_words[off];
            emit_pointer_table(fp, a, bi, off);
            off += (size_t)words * 2u;
         }
         else if (b->color_start[off]) {
            unsigned count = b->color_len[off];
            emit_color_table(fp, a, bi, off);
            off += count;
         }
         else if (instruction_can_emit(b, off)) {
            unsigned len = b->inst_len[off];
            emit_instruction(fp, a, bi, off);
            off += len;
         }
         else if (b->graphics[off]) {
            emit_graphics_byte(fp, a->rom[b->file_offset + off],
                               b->graphics_sink[off]);
            ++off;
         }
         else {
            int end = raw_run_end(b, off);
            {
               size_t hidden = rom_hidden_prefix(a);
               if (off < hidden && (size_t)end > hidden) end = (int)hidden;
               if ((a->mapper == MAP_3EX || a->mapper == MAP_OMNI) && b->vector_tail_enabled &&
                   off < b->size - 6u && (size_t)end > b->size - 6u)
                  end = (int)(b->size - 6u);
               if ((size_t)end > emit_size) end = (int)emit_size;
            }
            if ((size_t)end <= off) end = (int)(off + 1u);
            emit_raw_run(fp, a, bi, off, (size_t)end);
            off = (size_t)end;
         }
         }
      }
      fprintf(fp, ".rend\n\n");
   }
   if (a->mapper == MAP_GL && a->physical_size == 6144u) {
      fputs("; ---- GameLine initial 2K RAM image ----\n", fp);
      fputs("; Loaded into the start of 12K cartridge RAM at power-on; retained raw for exact reconstruction.\n", fp);
      fputs(".org $1000\n", fp);
      emit_physical_raw_range(fp, a, 4096u, 6144u);
      fputc('\n', fp);
   }
   if (a->doubled_2k_dump) {
      fputs("; ---- duplicated second 2K copy from preservation image ----\n", fp);
      fputs(".org $0800\n", fp);
      emit_physical_raw_range(fp, a, 2048u, 4096u);
      fputc('\n', fp);
   }
   if (a->doubled_4k_dump) {
      fputs("; ---- duplicated second 4K copy from preservation image ----\n", fp);
      fputs(".org $1000\n", fp);
      emit_physical_raw_range(fp, a, 4096u, 8192u);
      fputc('\n', fp);
   }
   if (a->mapper == MAP_DPC) {
      fputs("; ---- DPC auxiliary 2K display/data ROM ----\n", fp);
      fputs(".org $2000\n", fp);
      emit_physical_raw_range(fp, a, 8192u, a->rom_size < 10240u ? a->rom_size : 10240u);
      if (a->rom_size > 10240u) {
         fputs("\n; ---- DPC random-number table ----\n", fp);
         fprintf(fp, ".org $2800\n");
         emit_physical_raw_range(fp, a, 10240u, a->rom_size);
      }
   }
   if (a->mapper == MAP_WDSW) {
      fputs("; ---- trailing bytes from 8195-byte WDSW preservation dump ----\n", fp);
      fputs("; Stella truncates these three bytes for emulation; retain them for exact reconstruction.\n", fp);
      fputs(".org $2000\n", fp);
      emit_physical_raw_range(fp, a, 8192u, a->rom_size);
   }
   if (a->odd_4k_dump && a->physical_size > 4096u) {
      fputs("; ---- trailing bytes from overlong 4K preservation dump ----\n", fp);
      fputs("; Stella ignores these bytes for emulation; retain them for exact reconstruction.\n", fp);
      fputs(".org $1000\n", fp);
      emit_physical_raw_range(fp, a, 4096u, a->physical_size);
   }
   if (a->duplicate_view_active && a->duplicate_copy_count > 1u &&
       !a->doubled_2k_dump && !a->doubled_4k_dump) {
      size_t first_duplicate = duplicate_provenance_offset(a, 0u, 1u);
      if (first_duplicate != SIZE_MAX && first_duplicate < a->physical_size) {
         fputs("; ---- exact duplicate physical copies excluded from analysis view ----\n", fp);
         fprintf(fp, ".org $%04zX\n", first_duplicate);
         emit_physical_raw_range(fp, a, first_duplicate, a->physical_size);
         fputc('\n', fp);
      }
   }
   emit_provenance_ram_execution(fp, a);
   emit_concrete_ram_execution(fp, a);
   return ferror(fp) == 0;
}

static size_t established_instruction_count(const analysis_t *a)
{
   size_t bi, off, count = 0u;
   if (a->mapper == MAP_AR) return a->ar_instruction_count;
   for (bi = 0; bi < a->bank_count; ++bi)
      for (off = 0; off < a->banks[bi].size; ++off)
         if (established_code_start(&a->banks[bi], off)) ++count;
   return count;
}

static int multicart_2in1_slice_has_strong_reset(const analysis_t *a,
                                                  const uint8_t *slice,
                                                  size_t slice_size)
{
   uint16_t reset;
   size_t off;
   uint8_t opcode;
   flow_kind_t flow;

   /* Merely pointing RESET at a NOP-filled bank or an immediate RTS is far too
    * weak to make every ordinary F8 bank look like an independent game.  The
    * 2IN1 ambiguity detector is intentionally conservative: require a real
    * established startup path with several instructions and a nontrivial first
    * instruction.  Tiny/odd genuine containers remain representable through
    * --container 2IN1 rather than weakening automatic inference. */
   if (!a || a->bank_count != 1u || established_instruction_count(a) < 3u ||
       slice_size < 6u)
      return 0;
   reset = read_word(slice + slice_size - 4u);
   if (!cart_target_offset(&a->banks[0], reset, &off) ||
       !established_code_start(&a->banks[0], off))
      return 0;
   opcode = slice[off];
   flow = instruction_flow(opcode);
   if (opcode == 0xeau || flow == FLOW_RTS || flow == FLOW_STOP) return 0;
   return 1;
}

typedef struct {
   unsigned games;
   size_t slice_size;
   unsigned viable_slices;
   unsigned real_reset_vectors;
   unsigned blank_reset_vectors;
   int forced;
   int selected_by_whole_rejection;
   analysis_t *slice_analysis;
   uint8_t *slice_analyzed;
} multicart_info_t;

static void free_multicart_info(multicart_info_t *mc)
{
   unsigned i;
   if (mc->slice_analysis && mc->slice_analyzed)
      for (i = 0u; i < mc->games; ++i)
         if (mc->slice_analyzed[i]) free_analysis(&mc->slice_analysis[i]);
   free(mc->slice_analysis);
   free(mc->slice_analyzed);
   memset(mc, 0, sizeof(*mc));
}

static int multicart_user_layout_override(const options_t *opt)
{
   return opt->mapper_override_set || opt->reset_bank_override >= 0 ||
          opt->origin_count != 0u || opt->entry_count != 0u ||
          opt->code_count != 0u || opt->data_count != 0u ||
          opt->table_count != 0u || opt->pointer_count != 0u;
}


/* Analyze one independently selected multicart component.  This deliberately
 * bypasses multicart detection itself: once the outer selector has chosen a
 * component, the 2600 sees an ordinary cartridge image and normal mapper
 * inference applies to that slice alone. */
static int analyze_multicart_slice(analysis_t *a, uint8_t *rom, size_t size,
                                   const options_t *parent)
{
   options_t opt = *parent;
   mapper_refinement_t refinement;
   mapper_t legacy, selected;
   size_t unique_size = duplicate_unique_prefix_size(rom, size);
   uint8_t *analysis_rom = rom;
   size_t analysis_size = unique_size;
   int duplicate_view_active = unique_size < size;

   memset(a, 0, sizeof(*a));
   opt.output = NULL;
   opt.output_explicit = 0;
   opt.container_override_games = 0u;
   opt.mapper_override_set = 0;
   opt.superchip_override = -1;
   opt.reset_bank_override = -1;
   opt.origin_count = opt.entry_count = opt.code_count = opt.data_count = 0u;
   opt.table_count = opt.pointer_count = 0u;

   if (!enumerate_mapper_hypotheses(rom, size, analysis_rom, analysis_size,
                                    &opt, 0, &refinement))
      return 0;
   if (!explore_mapper_hypotheses_state_space(rom, size, analysis_rom,
                                              analysis_size, &opt, &refinement))
      return 0;
   if (!init_analysis(a, analysis_rom, analysis_size, &opt)) return 0;
   refinement.legacy = a->mapper;
   refinement.winner = a->mapper;
   a->mapper_refinement = refinement;
   if (!attach_physical_analysis_view(a, rom, size, unique_size,
                                      duplicate_view_active)) {
      free_analysis(a);
      memset(a, 0, sizeof(*a));
      return 0;
   }
   legacy = a->mapper;
   if (refinement.hypothesis_count != 0u) {
      selected = refine_mapper_by_control_flow(analysis_rom, analysis_size, legacy,
                                               &refinement);
      if (selected != legacy) {
         options_t selected_opt = opt;
         free_analysis(a);
         selected_opt.mapper_override_set = 1;
         selected_opt.mapper_override = selected;
         selected_opt.superchip_override = -1;
         if (!init_analysis(a, analysis_rom, analysis_size, &selected_opt)) return 0;
         if (!attach_physical_analysis_view(a, rom, size, unique_size,
                                            duplicate_view_active)) {
            free_analysis(a);
            memset(a, 0, sizeof(*a));
            return 0;
         }
         a->mapper_overridden = 0;
         a->superchip_override = -1;
      }
      a->mapper_refinement = refinement;
   }
   if (!apply_layout_overrides(a, &opt) || !run_concrete_discovery(a) ||
       !feed_selected_hypothesis_execution(a, &opt) ||
       !trace_analysis(a, &opt)) {
      free_analysis(a);
      memset(a, 0, sizeof(*a));
      return 0;
   }
   apply_superchip_window_semantics(a);
   promote_interior_reference_labels(a);
   detect_graphics_data(a);
   detect_analysis_tables(a);
   if (!apply_semantic_hints(a, &opt)) {
      free_analysis(a);
      memset(a, 0, sizeof(*a));
      return 0;
   }
   promote_interior_reference_labels(a);
   return 1;
}

static int multicart_candidate(const uint8_t *rom, size_t size,
                               unsigned games, const options_t *opt,
                               multicart_info_t *info, int forced)
{
   size_t slice_size;
   unsigned i, real_vectors = 0u, blank_vectors = 0u, viable = 0u;
   unsigned required_viable = 0u;

   if (!nin1_structurally_possible(rom, size, games, forced, &slice_size,
                                   &real_vectors, &blank_vectors,
                                   &required_viable))
      return 0;

   info->slice_analysis = (analysis_t *)calloc(games, sizeof(*info->slice_analysis));
   info->slice_analyzed = (uint8_t *)calloc(games, 1u);
   if (!info->slice_analysis || !info->slice_analyzed) {
      free_multicart_info(info);
      return 0;
   }
   info->games = games;
   info->slice_size = slice_size;
   info->real_reset_vectors = real_vectors;
   info->blank_reset_vectors = blank_vectors;
   info->forced = forced;
   for (i = 0u; i < games; ++i) {
      uint8_t *slice = (uint8_t *)rom + (size_t)i * slice_size;
      if (analyze_multicart_slice(&info->slice_analysis[i], slice, slice_size, opt)) {
         info->slice_analyzed[i] = 1u;
         if (established_instruction_count(&info->slice_analysis[i]) != 0u ||
             (info->slice_analysis[i].mapper_refinement.survived != 0u &&
              info->slice_analysis[i].mapper_refinement.selection_reason ==
                 MAPPER_SELECTION_A7_AMBIGUOUS_RAW))
            ++viable;
      }
   }
   if (viable < required_viable) {
      free_multicart_info(info);
      return 0;
   }

   info->viable_slices = viable;
   if (!forced && games == 2u) {
      for (i = 0u; i < games; ++i) {
         const uint8_t *slice = rom + (size_t)i * slice_size;
         if (!info->slice_analyzed[i] ||
             !multicart_2in1_slice_has_strong_reset(&info->slice_analysis[i],
                                                     slice, slice_size)) {
            free_multicart_info(info);
            return 0;
         }
      }
   }
   return 1;
}

static mapper_hypothesis_t *nin1_hypothesis(mapper_refinement_t *r,
                                               unsigned games)
{
   size_t i;
   for (i = r->cart_hypothesis_count; i < r->hypothesis_count; ++i)
      if (r->hypotheses[i].kind == MAPPER_HYPOTHESIS_NIN1 &&
          r->hypotheses[i].games == games)
         return &r->hypotheses[i];
   return NULL;
}

/* A7 already chose among cart and N-in-1 hypotheses.  This routine now has
 * exactly one job: materialize the selected external-container topology so the
 * ordinary per-slice analyzer can emit the combined source and sidecars.  It
 * must not perform a second mapper ranking pass. */
static int evaluate_nin1_hypotheses(const uint8_t *rom, size_t size,
                                    analysis_t *whole, const options_t *opt,
                                    multicart_info_t *info)
{
   mapper_refinement_t *r = &whole->mapper_refinement;
   mapper_hypothesis_t *h;
   unsigned games;
   int forced;

   memset(info, 0, sizeof(*info));
   if (opt->container_override_games != 0u) {
      games = opt->container_override_games;
      forced = 1;
   }
   else {
      if (multicart_user_layout_override(opt) ||
          r->winner_kind != MAPPER_HYPOTHESIS_NIN1 || r->winner_games == 0u)
         return 0;
      games = r->winner_games;
      forced = 0;
   }

   h = nin1_hypothesis(r, games);
   if (!h) {
      fprintf(stderr, "%s%uIN1 hypothesis is incompatible with %zu-byte input\n",
              forced ? "--container " : "selected ", games, size);
      return -1;
   }
   if (!multicart_candidate(rom, size, games, opt, info, forced)) {
      if (forced)
         fprintf(stderr, "could not analyze --container %uIN1 component layout\n",
                 games);
      else
         fprintf(stderr, "mapper comparison selected %uIN1 but component analysis could not materialize it\n",
                 games);
      return -1;
   }

   h->evaluated = 1;
   h->viable = 1;
   r->winner_kind = MAPPER_HYPOTHESIS_NIN1;
   r->winner_games = games;
   if (forced || r->selection_reason == MAPPER_SELECTION_NONE)
      r->selection_reason = MAPPER_SELECTION_A7_NIN1;
   r->refined = 1;
   return 1;
}

static char *multicart_sidecar_name(const char *output, unsigned game)
{
   size_t len, stem;
   char *name;
   if (!output || strcmp(output, "-") == 0) return NULL;
   len = strlen(output);
   stem = len;
   if (len >= 4u && strcmp(output + len - 4u, ".s26") == 0) stem = len - 4u;
   name = (char *)malloc(stem + 32u);
   if (!name) return NULL;
   memcpy(name, output, stem);
   snprintf(name + stem, 32u, ".game%02u.s26", game);
   return name;
}

static int emit_multicart_raw_sidecar(FILE *fp, const uint8_t *rom, size_t size,
                                      const char *input, unsigned game,
                                      unsigned games)
{
   size_t off;
   fprintf(fp, "; generated by vcsc-disas %s\n", VERSION);
   fprintf(fp, "; input: %s [game %u/%u]\n", input, game, games);
   fprintf(fp, "; input bytes: %zu\n", size);
   fputs("; mapper: raw (component could not be established automatically)\n", fp);
   fputs("; exact-byte fallback is authoritative\n\n.org $0000\n", fp);
   for (off = 0u; off < size; off += 16u) {
      size_t end = off + 16u, i;
      if (end > size) end = size;
      fputs("    .byte ", fp);
      for (i = off; i < end; ++i) {
         if (i != off) fputs(", ", fp);
         fprintf(fp, "$%02X", rom[i]);
      }
      fputc('\n', fp);
   }
   return ferror(fp) == 0;
}

static int emit_multicart_sidecars(const char *output, const uint8_t *rom,
                                   const multicart_info_t *mc,
                                   const options_t *opt)
{
   unsigned i;
   if (!output || strcmp(output, "-") == 0) return 1;
   for (i = 0u; i < mc->games; ++i) {
      char *name = multicart_sidecar_name(output, i + 1u);
      char input_label[1024];
      char sha[65];
      FILE *fp;
      uint8_t *slice = (uint8_t *)rom + (size_t)i * mc->slice_size;
      analysis_t *a = &mc->slice_analysis[i];
      int analyzed = mc->slice_analyzed[i] != 0u;
      int ok;
      if (!name) return 0;
      fp = fopen(name, "wb");
      if (!fp) {
         fprintf(stderr, "%s: %s\n", name, strerror(errno));
         free(name);
         return 0;
      }
      snprintf(input_label, sizeof(input_label), "%s [game %u/%u]",
               opt->input, i + 1u, mc->games);
      if (analyzed && established_instruction_count(a) != 0u) {
         sha256_hex(slice, mc->slice_size, sha);
         ok = emit_source(fp, a, input_label, sha);
      }
      else {
         ok = emit_multicart_raw_sidecar(fp, slice, mc->slice_size,
                                         opt->input, i + 1u, mc->games);
      }
      if (fclose(fp) != 0) ok = 0;
      if (!ok) {
         fprintf(stderr, "%s: write failed\n", name);
         free(name);
         return 0;
      }
      free(name);
   }
   return 1;
}

static int emit_multicart_source(FILE *fp, const analysis_t *whole,
                                 size_t size,
                                 const multicart_info_t *mc,
                                 const options_t *opt, const char sha[65])
{
   unsigned i;
   fprintf(fp, "; generated by vcsc-disas %s\n", VERSION);
   fprintf(fp, "; input: %s\n", opt->input);
   fprintf(fp, "; input bytes: %zu\n", size);
   fprintf(fp, "; input sha256: %s\n", sha);
   emit_mapper_hypothesis_enumeration(fp, whole);
   fprintf(fp, "; mapper: %uIN1 (container; %u independently selected games x %zu bytes)\n",
           mc->games, mc->games, mc->slice_size);
   emit_mapper_refinement_evidence(fp, whole);
   fputs("; mapper topology: first-class N-in-1 hypothesis; component sidecars are compatibility presentation\n", fp);
   fprintf(fp, "; container analysis: %u/%u component slices established independently\n",
           mc->viable_slices, mc->games);
   if (mc->forced)
      fprintf(fp, "; container selection: explicit --container %uIN1 override\n",
              mc->games);
   else if (mc->games == 2u && mc->selected_by_whole_rejection)
      fprintf(fp,
              "; container selection: 2IN1 selected by structural/control-flow elimination; whole-image %s interpretation was contradicted\n",
              mapper_name(whole->mapper));
   else
      fprintf(fp,
              "; container selection: %uIN1 inferred from independent component structure\n",
              mc->games);
   fputs("; component selection is external to the 6507 address space; no control-flow edge crosses game boundaries\n", fp);
   fputs("; the outer source preserves exact bytes; when -o names a file, .gameNN.s26 sidecars contain independent component disassemblies\n\n", fp);

   for (i = 0u; i < mc->games; ++i) {
      analysis_t *a = &mc->slice_analysis[i];
      int analyzed = mc->slice_analyzed[i] != 0u;
      size_t starts = analyzed ? established_instruction_count(a) : 0u;
      if (analyzed && starts != 0u)
         fprintf(fp, "; game %02u: file $%04zX..$%04zX, mapper=%s, established-starts=%zu\n",
                 i + 1u, (size_t)i * mc->slice_size,
                 (size_t)(i + 1u) * mc->slice_size - 1u,
                 mapper_name(a->mapper), starts);
      else
         fprintf(fp, "; game %02u: file $%04zX..$%04zX, mapper=unknown/raw (no established root)\n",
                 i + 1u, (size_t)i * mc->slice_size,
                 (size_t)(i + 1u) * mc->slice_size - 1u);
   }
   fputc('\n', fp);

   if (size > 0x10000u)
      fprintf(fp, ".segmentdef \"__default__\", $0000, $%zX\n", size + 0x10000u);
   for (i = 0u; i < mc->games; ++i) {
      size_t first = (size_t)i * mc->slice_size;
      size_t last = first + mc->slice_size;
      fprintf(fp, "; ---- game %02u physical slice ----\n", i + 1u);
      fprintf(fp, ".org $%04zX\n", first);
      emit_physical_raw_range(fp, whole, first, last);
      fputc('\n', fp);
   }
   return ferror(fp) == 0;
}

static int disassembly_failure(int status)
{
   fputs("Failure, disassembly not written\n", stderr);
   return status;
}

int main(int argc, char **argv)
{
   options_t opt;
   char *derived = NULL;
   uint8_t *rom = NULL;
   size_t rom_size = 0;
   uint8_t *logical_rom = NULL;
   uint8_t *analysis_rom = NULL;
   size_t analysis_size = 0;
   size_t duplicate_unique_size = 0u;
   int duplicate_view_active = 0;
   int odd_4k_dump = 0;
   analysis_t analysis;
   mapper_refinement_t preselection;
   multicart_info_t multicart;
   int is_multicart = 0;
   memset(&multicart, 0, sizeof(multicart));
   char sha[65];
   FILE *out = NULL;
   int ok = 0;

   if (!parse_args(argc, argv, &opt)) return disassembly_failure(2);
   if (!read_file(opt.input, &rom, &rom_size)) return disassembly_failure(1);
   duplicate_unique_size = duplicate_unique_prefix_size(rom, rom_size);
   analysis_rom = rom;
   analysis_size = rom_size;
   if (duplicate_unique_size < rom_size &&
       (opt.ignore_signature || declared_mapper(rom, rom_size) == MAP_RAW) &&
       opt.container_override_games == 0u &&
       !multicart_user_layout_override(&opt)) {
      analysis_size = duplicate_unique_size;
      duplicate_view_active = 1;
   }
   if (!duplicate_view_active && (rom_size == 4094u || rom_size == 4098u)) {
      size_t copy = rom_size < 4096u ? rom_size : 4096u;
      logical_rom = (uint8_t *)calloc(4096u, 1u);
      if (!logical_rom) {
         fprintf(stderr, "out of memory\n");
         free(rom);
         return disassembly_failure(1);
      }
      memcpy(logical_rom, rom, copy);
      analysis_rom = logical_rom;
      analysis_size = 4096u;
      odd_4k_dump = 1;
   }
   if (!enumerate_mapper_hypotheses(rom, rom_size, analysis_rom, analysis_size,
                                    &opt, 1, &preselection)) {
      if (opt.mapper_override_set)
         fprintf(stderr, "--mapper %s is incompatible with %zu-byte input\n",
                 mapper_name(opt.mapper_override), analysis_size);
      else if (opt.container_override_games != 0u)
         fprintf(stderr, "--container %uIN1 is incompatible with %zu-byte input\n",
                 opt.container_override_games, rom_size);
      else
         fprintf(stderr, "no structurally compatible mapper hypothesis for %zu-byte input\n",
                 rom_size);
      free(logical_rom);
      free(rom);
      return disassembly_failure(1);
   }
   if (!explore_mapper_hypotheses_state_space(rom, rom_size,
                                              analysis_rom, analysis_size,
                                              &opt, &preselection)) {
      fprintf(stderr, "mapper hypothesis state-space exploration failed\n");
      free(logical_rom);
      free(rom);
      return disassembly_failure(1);
   }
   if (!init_analysis(&analysis, analysis_rom, analysis_size, &opt)) {
      free(logical_rom);
      free(rom);
      return disassembly_failure(1);
   }
   if (preselection.winner_kind == MAPPER_HYPOTHESIS_CART) {
      preselection.legacy = analysis.mapper;
      if (!opt.mapper_override_set) preselection.winner = analysis.mapper;
   }
   analysis.mapper_refinement = preselection;
   if (!attach_physical_analysis_view(&analysis, rom, rom_size,
                                      duplicate_unique_size, duplicate_view_active)) {
      fprintf(stderr, "out of memory while recording duplicate-image provenance\n");
      free_analysis(&analysis);
      free(logical_rom);
      free(rom);
      return disassembly_failure(1);
   }
   analysis.odd_4k_dump = odd_4k_dump;
   if (!opt.mapper_override_set && analysis.mapper_refinement.hypothesis_count != 0u) {
      mapper_refinement_t refinement = analysis.mapper_refinement;
      mapper_t legacy = analysis.mapper;
      mapper_t selected = refine_mapper_by_control_flow(
         analysis_rom, analysis_size, legacy, &refinement);
      if (selected != legacy) {
         options_t selected_opt = opt;
         free_analysis(&analysis);
         selected_opt.mapper_override_set = 1;
         selected_opt.mapper_override = selected;
         selected_opt.superchip_override = -1;
         if (!init_analysis(&analysis, analysis_rom, analysis_size, &selected_opt)) {
            free(logical_rom);
            free(rom);
            return disassembly_failure(1);
         }
         if (!attach_physical_analysis_view(&analysis, rom, rom_size,
                                            duplicate_unique_size, duplicate_view_active)) {
            fprintf(stderr, "out of memory while recording duplicate-image provenance\n");
            free_analysis(&analysis);
            free(logical_rom);
            free(rom);
            return disassembly_failure(1);
         }
         analysis.odd_4k_dump = odd_4k_dump;
         /* This was automatic inference, not a user --mapper override. */
         analysis.mapper_overridden = 0;
         analysis.superchip_override = -1;
      }
      analysis.mapper_refinement = refinement;
   }
   if (!apply_layout_overrides(&analysis, &opt)) {
      free_analysis(&analysis);
      free(logical_rom);
      free(rom);
      return disassembly_failure(1);
   }
   if (!run_concrete_discovery(&analysis)) {
      fprintf(stderr, "concrete discovery setup failed\n");
      free_analysis(&analysis);
      free(logical_rom);
      free(rom);
      return disassembly_failure(1);
   }
   if (!feed_selected_hypothesis_execution(&analysis, &opt)) {
      fprintf(stderr, "selected mapper execution feedback failed\n");
      free_analysis(&analysis);
      free(logical_rom);
      free(rom);
      return disassembly_failure(1);
   }
   if (!trace_analysis(&analysis, &opt)) {
      fprintf(stderr, "analysis failed\n");
      free_analysis(&analysis);
      free(logical_rom);
      free(rom);
      return disassembly_failure(1);
   }
   apply_superchip_window_semantics(&analysis);
   promote_interior_reference_labels(&analysis);
   detect_graphics_data(&analysis);
   detect_analysis_tables(&analysis);
   if (!apply_semantic_hints(&analysis, &opt)) {
      free_analysis(&analysis);
      free(logical_rom);
      free(rom);
      return disassembly_failure(1);
   }
   promote_interior_reference_labels(&analysis);
   is_multicart = evaluate_nin1_hypotheses(rom, rom_size, &analysis, &opt, &multicart);
   if (is_multicart < 0) {
      free_analysis(&analysis);
      free(logical_rom);
      free(rom);
      return disassembly_failure(1);
   }
   if (established_instruction_count(&analysis) == 0u && !is_multicart &&
       analysis.mapper_refinement.selection_reason !=
          MAPPER_SELECTION_A7_AMBIGUOUS_RAW &&
       analysis.mapper_refinement.selection_reason !=
          MAPPER_SELECTION_A7_CONFLICT_RAW &&
       analysis.mapper_refinement.selection_reason !=
          MAPPER_SELECTION_A7_UNSUPPORTED_RAW &&
       analysis.mapper_refinement.selection_reason !=
          MAPPER_SELECTION_A7_UNSUPPORTED_DPCP_RAW) {
      fprintf(stderr, "%s: no established instructions found; refusing speculative-only disassembly\n",
              opt.input);
      free_analysis(&analysis);
      free(logical_rom);
      free(rom);
      return disassembly_failure(1);
   }
   sha256_hex(rom, rom_size, sha);

   if (!opt.output) {
      derived = derived_output_name(opt.input);
      if (!derived) {
         fprintf(stderr, "out of memory\n");
         goto done;
      }
      opt.output = derived;
   }
   if (strcmp(opt.output, "-") == 0)
      out = stdout;
   else {
      out = fopen(opt.output, "wb");
      if (!out) {
         fprintf(stderr, "%s: %s\n", opt.output, strerror(errno));
         goto done;
      }
   }

   if (!(is_multicart ?
         emit_multicart_source(out, &analysis, rom_size, &multicart, &opt, sha) :
         emit_source(out, &analysis, opt.input, sha))) {
      fprintf(stderr, "%s: write failed\n", opt.output);
      goto done;
   }
   if (out != stdout && fclose(out) != 0) {
      out = NULL;
      fprintf(stderr, "%s: close failed: %s\n", opt.output, strerror(errno));
      goto done;
   }
   out = NULL;
   if (is_multicart && !emit_multicart_sidecars(opt.output, rom, &multicart, &opt))
      goto done;
   if (strcmp(opt.output, "-") == 0)
      fprintf(stderr, "Success, output written to stdout\n");
   else
      fprintf(stderr, "Success, output written to %s\n", opt.output);
   ok = 1;

done:
   if (out && out != stdout) fclose(out);
   free(derived);
   free_multicart_info(&multicart);
   free_analysis(&analysis);
   free(logical_rom);
   free(rom);
   return ok ? 0 : disassembly_failure(1);
}
