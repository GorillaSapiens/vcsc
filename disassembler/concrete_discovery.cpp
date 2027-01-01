#include "concrete_discovery.h"

#include <algorithm>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "../simulator/mos6502/mos6502.h"
#include "../simulator/mos6502/riot_timer.h"

namespace {
constexpr unsigned kMaxInstructions = 250000;
constexpr unsigned kOmniMaxInstructions = 500000; // Allow a full RAM clear and scan before the display loop.
constexpr unsigned kConvergenceInstructions = 16384;
constexpr unsigned kBaselineVblankAssertions = 10;
constexpr unsigned kButtonPhaseVblankAssertions = 10;
constexpr unsigned kButtonFallbackPressAt = 8192;
constexpr unsigned kButtonFallbackReleaseAt = 16384;
constexpr unsigned kWdMinTiaMirrorRegisters = 4u;
constexpr uint64_t kCyclesPerLine = 76;
constexpr int kMap1K = VCSC_VIDEO_MAP_1K;
constexpr int kMap2K = VCSC_VIDEO_MAP_2K;
constexpr int kMap4K = VCSC_VIDEO_MAP_4K;
constexpr int kMapF8 = VCSC_VIDEO_MAP_F8;
constexpr int kMapF6 = VCSC_VIDEO_MAP_F6;
constexpr int kMapF4 = VCSC_VIDEO_MAP_F4;
constexpr int kMapFA = VCSC_VIDEO_MAP_FA;
constexpr int kMapFA2 = VCSC_VIDEO_MAP_FA2;
constexpr int kMapDPC = VCSC_VIDEO_MAP_DPC;
constexpr int kMapWD = VCSC_VIDEO_MAP_WD;
constexpr int kMapWDSW = VCSC_VIDEO_MAP_WDSW;
constexpr int kMapFC = VCSC_VIDEO_MAP_FC;
constexpr int kMapF0 = VCSC_VIDEO_MAP_F0;
constexpr int kMapWF8 = VCSC_VIDEO_MAP_WF8;
constexpr int kMapE0 = VCSC_VIDEO_MAP_E0;
constexpr int kMapE7 = VCSC_VIDEO_MAP_E7;
constexpr int kMap3F = VCSC_VIDEO_MAP_3F;
constexpr int kMap3E = VCSC_VIDEO_MAP_3E;
constexpr int kMap3EX = VCSC_VIDEO_MAP_3EX;
constexpr int kMap3EPlus = VCSC_VIDEO_MAP_3EPLUS;
constexpr int kMapCV = VCSC_VIDEO_MAP_CV;
constexpr int kMapJANE = VCSC_VIDEO_MAP_JANE;
constexpr int kMap0840 = VCSC_VIDEO_MAP_0840;
constexpr int kMapUA = VCSC_VIDEO_MAP_UA;
constexpr int kMapUASW = VCSC_VIDEO_MAP_UASW;
constexpr int kMap0FA0 = VCSC_VIDEO_MAP_0FA0;
constexpr int kMapFE = VCSC_VIDEO_MAP_FE;
constexpr int kMapGL = VCSC_VIDEO_MAP_GL;

constexpr uint16_t kThreeERamFlag = 0x8000u;
constexpr unsigned kThreeERamBanks = 32u;
constexpr size_t kCartRamBytes = 32768u;

static const uint8_t kWdBankOrg[8][4] = {
   { 0, 0, 1, 3 }, { 0, 1, 2, 3 }, { 4, 5, 6, 7 }, { 7, 4, 2, 3 },
   { 0, 0, 6, 7 }, { 0, 1, 7, 6 }, { 2, 3, 4, 5 }, { 6, 0, 5, 1 }
};

constexpr uint32_t kInputSWCHA = 1u << 0;
constexpr uint32_t kInputSWCHB = 1u << 1;
constexpr uint32_t kInputINPT0 = 1u << 2;

struct PendingWrite {
   uint16_t address;
   uint8_t value;
};

static unsigned instruction_length(uint8_t opcode)
{
   const char *mode = mos6502::GetAddr(opcode);
   if (!mode || std::strcmp(mode, "(null)") == 0) return 1u;
   if (std::strcmp(mode, "IMP") == 0 || std::strcmp(mode, "ACC") == 0)
      return 1u;
   if (std::strcmp(mode, "IMM") == 0 || std::strcmp(mode, "ZER") == 0 ||
       std::strcmp(mode, "ZEX") == 0 || std::strcmp(mode, "ZEY") == 0 ||
       std::strcmp(mode, "REL") == 0 || std::strcmp(mode, "INX") == 0 ||
       std::strcmp(mode, "INY") == 0)
      return 2u;
   return 3u;
}

static bool conditional_branch_opcode(uint8_t opcode)
{
   switch (opcode) {
   case 0x10u: case 0x30u: case 0x50u: case 0x70u:
   case 0x90u: case 0xb0u: case 0xd0u: case 0xf0u:
      return true;
   default:
      return false;
   }
}

class DiscoveryMachine {
public:
   DiscoveryMachine(const uint8_t *rom, size_t rom_size, int mapper,
                    size_t bank_count, size_t reset_bank, bool superchip,
                    uint8_t swcha, uint8_t swchb, const uint8_t inpt[6],
                    uint8_t swchb_press_mask, unsigned press_at,
                    unsigned release_at, unsigned finish_at,
                    bool pulse_by_vblank, unsigned min_vblank_assertions,
                    const vcsc_concrete_seed_t *seed,
                    uint8_t *rom_exec_start, uint16_t *rom_exec_pc,
                    uint8_t *rom_data_read,
                    uint8_t *rom_branch_edges,
                    vcsc_concrete_rom_state_t *rom_exec_state,
                    vcsc_concrete_result_t *result)
      : rom_(rom), rom_size_(rom_size), mapper_(mapper), bank_count_(bank_count),
        bank_(reset_bank), superchip_(superchip), rom_exec_start_(rom_exec_start),
        rom_exec_pc_(rom_exec_pc), rom_data_read_(rom_data_read),
        rom_branch_edges_(rom_branch_edges),
        rom_exec_state_(rom_exec_state), result_(result),
        swcha_(swcha), swchb_(swchb),
        base_swchb_(swchb), swchb_press_mask_(swchb_press_mask),
        press_at_(press_at), release_at_(release_at), finish_at_(finish_at),
        pulse_by_vblank_(pulse_by_vblank),
        min_vblank_assertions_(min_vblank_assertions),
        cart_ram_(mapper == kMap3EX ? 1024u * (1u + rom[rom_size - 6u]) : kCartRamBytes),
        threee_written_(mapper == kMap3E || mapper == kMap3EX ? cart_ram_.size() : 0u),
        threee_shadow_(mapper == kMap3EX ? kCartRamBytes : 0u), seeded_(seed != nullptr),
        cpu_(read_thunk, write_thunk, nullptr)
   {
      active_ = this;
      std::memset(ram_, 0, sizeof(ram_));
      if (mapper_ == kMap3EPlus)
         three_config_ = 0x40u | (static_cast<uint32_t>(reset_bank) << 24);
      if (mapper_ == kMapCV && rom_size_ == 4096u)
         std::memcpy(cart_ram_.data(), rom_, 1024u);  // Stella 4K CV save-image RAM seed.
      if (mapper_ == kMapGL && rom_size_ == 6144u)
         std::memcpy(cart_ram_.data(), rom_ + 4096u, 2048u); // GameLine downloaded RAM seed.
      if (mapper_ == VCSC_VIDEO_MAP_OMNI)
         std::memcpy(cart_ram_.data(), rom_, 4096u); // Same initial RAM image as vcsc-sim.
      std::fill(ram_source_, ram_source_ + VCSC_CONCRETE_RIOT_RAM_SIZE, VCSC_CONCRETE_NO_SOURCE);
      std::memset(result_, 0, sizeof(*result_));
      for (unsigned i = 0; i < VCSC_CONCRETE_RIOT_RAM_SIZE; ++i)
         result_->ram_source_offset[i] = VCSC_CONCRETE_NO_SOURCE;
      for (unsigned i = 0; i < VCSC_CONCRETE_RIOT_RAM_SIZE * VCSC_CONCRETE_MAX_INSN_BYTES; ++i)
         result_->ram_exec_source[i] = VCSC_CONCRETE_NO_SOURCE;
      std::memset(rom_exec_start_, 0, rom_size_);
      std::memset(rom_exec_pc_, 0, rom_size_ * sizeof(*rom_exec_pc_));
      std::memset(rom_data_read_, 0, rom_size_);
      std::memset(rom_branch_edges_, 0, rom_size_);
      std::memset(rom_exec_state_, 0, rom_size_ * sizeof(*rom_exec_state_));
      std::memcpy(inpt_, inpt, sizeof(inpt_));
      cpu_.IRQ(true);
      cpu_.NMI(true);
      cpu_.Reset();
      if (seed) apply_seed(*seed);
   }

   int run()
   {
      unsigned instructions;
      unsigned executed = 0;
      unsigned stale = 0;
      const unsigned limit = mapper_ == VCSC_VIDEO_MAP_OMNI ? kOmniMaxInstructions : kMaxInstructions;
      for (instructions = 0; instructions < limit; ++instructions) {
         update_scripted_inputs(instructions);
         const unsigned starts_before = result_->rom_instruction_starts +
                                        result_->ram_instruction_starts;
         const uint16_t pc = cpu_.GetPC();
         current_pc_ = pc;
         fe_switch_bus_ = 0u;
         current_data_source_ = VCSC_CONCRETE_NO_SOURCE;
         current_data_value_ = 0;
         current_data_reads_ = 0;
         wd_current_ram_reads_ = 0u;
         current_cart_write_ = false;
         omni_ram_read_address_ = 0u;
         omni_readback_pending_ = false;
         omni_new_ram_access_ = false;
         threee_ram_read_ = false;
         threeex_different_read_ = false;
         pending_count_ = 0;
         uint8_t opcode = peek_opcode(pc);
         if (threeex_previous_distinct_read_ && opcode == 0xc9u &&
             cpu_.GetA() == peek_opcode(static_cast<uint16_t>(pc + 1u)))
            result_->threeex_distinct_ram = 1;
         threeex_previous_distinct_read_ = false;
         current_opcode_ = opcode;
         current_len_ = instruction_length(opcode);
         const char *mnemonic = mos6502::GetCode(opcode);
         if (!seeded_ && mnemonic &&
             ((std::strcmp(mnemonic, "RTS") == 0 && jsr_depth_ == 0u) ||
              (std::strcmp(mnemonic, "RTI") == 0 && interrupt_depth_ == 0u))) {
            result_->top_level_return = 1;
            break;
         }
         note_instruction(pc, opcode);
         if (mapper_ == kMapWF8 && wf8_pending_ && current_rom_physical_ < rom_size_) {
            const size_t off = current_rom_physical_ & 0x0fffu;
            if (off + current_len_ <= 4096u &&
                std::memcmp(rom_ + current_rom_physical_,
                            rom_ + (1u - bank_) * 4096u + off, current_len_) != 0) {
               wf8_fetch_banks_ |= 1u << bank_;
               wf8_pending_ = false;
            }
         }
         const bool fc_switched_fetch = fc_commit_fetch_pending_ &&
            current_rom_physical_ != static_cast<size_t>(-1) &&
            opcode != rom_[fc_bank_before_commit_ * 4096u + (pc & 0x0fffu)];
         if (fc_switched_fetch) fc_commit_fetch_pending_ = false;
         const uint16_t bus = bus_address(pc);
         const bool threef_switched_fetch = threef_rom_pending_ &&
            bus >= 0x1000u && bus < 0x1800u &&
            current_rom_physical_ != static_cast<size_t>(-1) &&
            (bus & 0x07ffu) + current_len_ <= 2048u &&
            std::memcmp(rom_ + current_rom_physical_,
                        rom_ + threef_previous_bank_ * 2048u + (bus & 0x07ffu),
                        current_len_) != 0;

         const uint64_t before = cpu_cycles_;
         const uint8_t sp_before = cpu_.GetS();
         cpu_.Run(1, cpu_cycles_, mos6502::INST_COUNT);
         const uint64_t delta = cpu_cycles_ - before;
         if (delta == 0) {
            result_->halted = 1;
            break;
         }
         ++executed;
         if (mapper_ == VCSC_VIDEO_MAP_OMNI && !seeded_) {
            note_omni_transfer(opcode);
            if (!current_cart_write_ && omni_readback_pending_)
               result_->omni.ram_readback = 1u;
         }
         if (mapper_ == kMapFE && !seeded_ && !result_->fe_stack_call)
            note_fe_stack_call(pc, opcode, sp_before);
         if (fc_switched_fetch) result_->fc_staged_commit = 1;
         if (threef_switched_fetch) threef_saw_rom_fetch_ = true;
         virtual_cycles_ += delta;
         apply_pending();
         /* Reads made by a store or RMW do not demonstrate RAM readback. */
         if (!current_cart_write_ && (wd_current_ram_reads_ & wd_ram_writes_) != 0u)
            wd_ram_readback_ = true;
         if (!current_cart_write_ && threee_ram_read_) threee_saw_readback_ = true;
         if (!current_cart_write_ && threeex_different_read_ && mnemonic &&
             std::strcmp(mnemonic, "LDA") == 0)
            threeex_previous_distinct_read_ = true;
         if (current_rom_physical_ != static_cast<size_t>(-1) &&
             current_rom_physical_ < rom_size_ &&
             conditional_branch_opcode(opcode) &&
             rom_exec_start_[current_rom_physical_] &&
             rom_exec_pc_[current_rom_physical_] == pc &&
             rom_exec_state_[current_rom_physical_].valid &&
             rom_exec_state_[current_rom_physical_].mapper_config ==
                current_mapper_config_at_fetch_) {
            const uint16_t fallthrough = static_cast<uint16_t>(pc + 2u);
            const uint8_t edge = cpu_.GetPC() == fallthrough ? 0x01u : 0x02u;
            rom_branch_edges_[current_rom_physical_] |= edge;
         }
         update_register_provenance(opcode);
         if (mnemonic) {
            if (std::strcmp(mnemonic, "JSR") == 0) ++jsr_depth_;
            else if (std::strcmp(mnemonic, "RTS") == 0 && jsr_depth_ != 0u) --jsr_depth_;
            else if (std::strcmp(mnemonic, "BRK") == 0) ++interrupt_depth_;
            else if (std::strcmp(mnemonic, "RTI") == 0 && interrupt_depth_ != 0u) --interrupt_depth_;
         }
         // Clearing or checking the entire OMNI RAM island can repeat the
         // same instructions thousands of times before reaching the program.
         if (!omni_new_ram_access_ &&
             result_->rom_instruction_starts + result_->ram_instruction_starts == starts_before)
            ++stale;
         else
            stale = 0;
         const bool vblank_minimum_met =
            min_vblank_assertions_ == 0u || vblank_assertions_ == 0u ||
            vblank_assertions_ >= min_vblank_assertions_;
         const unsigned script_clock = pulse_by_vblank_ ? vblank_assertions_ : instructions;
         const bool scripted_input_complete =
            swchb_press_mask_ == 0u || finish_at_ == 0u || script_clock >= finish_at_;
         if (stale >= kConvergenceInstructions && scripted_input_complete &&
             vblank_minimum_met) {
            result_->converged = 1;
            break;
         }
      }
      result_->instructions = executed;
      result_->wf8_value_switches = wf8_fetch_banks_ == 3u && !result_->halted;
      result_->e7_rom_and_ram = !seeded_ && !result_->halted && e7_switched_rom_ &&
         e7_lower_readback_ && (e7_page_readback_ & (e7_page_readback_ - 1u)) != 0u;
      if (mapper_ == VCSC_VIDEO_MAP_OMNI && !seeded_ && !result_->halted)
         rank_omni_trace();
      result_->canonical_selector_pair = saw_home_port_ && saw_away_fetch_;
      const auto &trace = result_->three_bus;
      result_->threef_rom_protocol = mapper_ == kMap3F && trace.ports == 2u &&
         (trace.sync_mirror_reads || trace.sync_mirror_writes) &&
         trace.max_value[1] < bank_count_ && threef_saw_rom_fetch_;
      result_->threee_ram_protocol = mapper_ == kMap3E && trace.ports == 3u && threee_saw_readback_;
      // Do not combine partial witnesses from different input scenarios.
      if ((e0_fetch_windows_ & (e0_fetch_windows_ - 1u)) && e0_exclusive_fetch_)
         result_->e0_switched_fetch_windows = e0_fetch_windows_;
      result_->wd_mirrors_and_ram = wd_config_changed_ && wd_ram_readback_ &&
                                   wd_tia_mirrors_.count() >= kWdMinTiaMirrorRegisters;
      if (instructions == limit) result_->instruction_limit = 1;
      result_->final_pc = cpu_.GetPC();
      result_->final_a = cpu_.GetA();
      result_->final_x = cpu_.GetX();
      result_->final_y = cpu_.GetY();
      result_->final_sp = cpu_.GetS();
      result_->final_p = cpu_.GetP();
      std::memcpy(result_->ram, ram_, sizeof(ram_));
      for (unsigned i = 0; i < VCSC_CONCRETE_RIOT_RAM_SIZE; ++i)
         result_->ram_source_offset[i] = ram_source_[i];
      return 1;
   }

private:
   const uint8_t *rom_;
   size_t rom_size_;
   int mapper_;
   size_t bank_count_;
   size_t bank_;
   bool superchip_;
   uint8_t *rom_exec_start_;
   uint16_t *rom_exec_pc_;
   uint8_t *rom_data_read_;
   uint8_t *rom_branch_edges_;
   vcsc_concrete_rom_state_t *rom_exec_state_;
   vcsc_concrete_result_t *result_;
   uint8_t swcha_ = 0xffu;
   uint8_t swchb_ = 0xffu;
   uint8_t base_swchb_ = 0xffu;
   uint8_t swchb_press_mask_ = 0u;
   unsigned press_at_ = 0u;
   unsigned release_at_ = 0u;
   unsigned finish_at_ = 0u;
   bool pulse_by_vblank_ = false;
   unsigned min_vblank_assertions_ = 0u;
   unsigned vblank_assertions_ = 0u;
   bool vblank_value_known_ = false;
   bool vblank_asserted_ = false;
   uint8_t inpt_[6] = { 0x80u, 0x80u, 0x80u, 0x80u, 0x80u, 0x80u };
   uint8_t ram_[VCSC_CONCRETE_RIOT_RAM_SIZE];
   uint32_t ram_source_[VCSC_CONCRETE_RIOT_RAM_SIZE];
   std::vector<uint8_t> cart_ram_;
   std::vector<uint8_t> threee_written_;
   // Value + validity bit for the matching byte in the 32-bank 3E model.
   std::vector<uint16_t> threee_shadow_;
   unsigned threee_selector_value_ = 0u;
   bool threeex_different_read_ = false;
   bool threeex_previous_distinct_read_ = false;
   bool seeded_ = false;
   mos6502 cpu_;
   uint64_t cpu_cycles_ = 0;
   uint64_t virtual_cycles_ = 0;
   RiotTimer timer_;
   PendingWrite pending_[8]{};
   unsigned pending_count_ = 0;
   uint16_t current_pc_ = 0;
   uint8_t current_opcode_ = 0;
   size_t current_rom_physical_ = static_cast<size_t>(-1);
   vcsc_mapper_config_t current_mapper_config_at_fetch_ = 0u;
   unsigned current_len_ = 1;
   unsigned wf8_fetch_banks_ = 0u;
   bool wf8_pending_ = false;
   std::bitset<4096> omni_ram_written_{};
   std::bitset<4096> omni_ram_read_{};
   uint16_t omni_ram_read_address_ = 0u;
   bool omni_readback_pending_ = false;
   bool omni_new_ram_access_ = false;
   size_t omni_transfer_from_ = 0u;
   size_t omni_transfer_to_ = 0u;
   uint8_t omni_transfer_opcode_ = 0u;
   uint32_t current_data_source_ = VCSC_CONCRETE_NO_SOURCE;
   uint8_t current_data_value_ = 0;
   unsigned current_data_reads_ = 0;
   uint32_t a_source_ = VCSC_CONCRETE_NO_SOURCE;
   uint32_t x_source_ = VCSC_CONCRETE_NO_SOURCE;
   uint32_t y_source_ = VCSC_CONCRETE_NO_SOURCE;
   unsigned jsr_depth_ = 0;
   unsigned interrupt_depth_ = 0;
   uint8_t wd_config_ = 0u;
   bool wd_pending_ = false;
   uint8_t wd_pending_config_ = 0u;
   bool wd_config_changed_ = false;
   std::bitset<64> wd_tia_mirrors_;
   uint64_t wd_current_ram_reads_ = 0u;
   uint64_t wd_ram_writes_ = 0u;
   bool current_cart_write_ = false;
   bool wd_ram_readback_ = false;
   uint16_t fc_pending_ = 0u;
   unsigned fc_staged_ports_ = 0u;
   bool fc_commit_fetch_pending_ = false;
   size_t fc_bank_before_commit_ = 0u;
   bool threef_rom_pending_ = false;
   bool threef_saw_rom_fetch_ = false;
   size_t threef_previous_bank_ = 0u;
   bool threee_ram_read_ = false;
   bool threee_saw_readback_ = false;
   uint8_t e0_segment_[3] = { 4u, 5u, 6u };
   unsigned e0_exclusive_windows_ = 0u;
   unsigned e0_fetch_windows_ = 0u;
   bool e0_exclusive_fetch_ = false;
   uint8_t gl_segment_[4] = { 0u, 0u, 0u, 0u };
   bool gl_write_mode_[4] = { false, false, false, false };
   bool gl_prom_enabled_ = false;
   unsigned e7_lower_ = 0u;
   unsigned e7_ram_block_ = 0u;
   std::bitset<2048> e7_written_{};
   bool e7_switched_rom_ = false;
   bool e7_lower_readback_ = false;
   unsigned e7_page_readback_ = 0u;
   vcsc_mapper_config_t three_config_ = 0u;
   bool fe_waiting_data_ = false;
   uint16_t fe_switch_bus_ = 0u;
   uint16_t fe_return_pc_ = 0u;
   bool fe_distinct_code_ = false;
   bool saw_home_port_ = false;
   bool pending_away_fetch_ = false;
   bool saw_away_fetch_ = false;

   static DiscoveryMachine *active_;
   static uint8_t read_thunk(uint16_t address) { return active_->read(address); }
   static void write_thunk(uint16_t address, uint8_t value) { active_->write(address, value); }

   void apply_seed(const vcsc_concrete_seed_t &seed)
   {
      std::memcpy(ram_, seed.ram, sizeof(ram_));
      std::fill(ram_source_, ram_source_ + VCSC_CONCRETE_RIOT_RAM_SIZE,
                VCSC_CONCRETE_NO_SOURCE);
      bank_ = bank_count_ ? static_cast<size_t>(seed.bank) % bank_count_ : 0u;
      if (mapper_is_wd()) {
         wd_config_ = static_cast<uint8_t>(seed.mapper_config & 7u);
         wd_pending_ = false;
      }
      if (mapper_ == kMapFC && seed.mapper_config != 0xffffu)
         fc_pending_ = static_cast<uint16_t>(seed.mapper_config % bank_count_);
      if (mapper_ == kMapE0) {
         e0_segment_[0] = static_cast<uint8_t>(seed.mapper_config & 7u);
         e0_segment_[1] = static_cast<uint8_t>((seed.mapper_config >> 3) & 7u);
         e0_segment_[2] = static_cast<uint8_t>((seed.mapper_config >> 6) & 7u);
      }
      if (mapper_ == kMapGL) {
         for (unsigned seg = 0; seg < 4u; ++seg) {
            const unsigned slot = static_cast<unsigned>(
               (seed.mapper_config >> (seg * 5u)) & 0x1fu);
            gl_segment_[seg] = static_cast<uint8_t>(slot & 0x0fu);
            gl_write_mode_[seg] = (slot & 0x10u) != 0u;
         }
         gl_prom_enabled_ = (seed.mapper_config & (1u << 20)) != 0u;
      }
      if (mapper_ == kMapE7) {
         e7_lower_ = static_cast<unsigned>(seed.mapper_config & 0x0fu);
         e7_ram_block_ = static_cast<unsigned>((seed.mapper_config >> 4) & 3u);
      }
      if (mapper_ == kMap3F || mapper_ == kMap3E || mapper_ == kMap3EX || mapper_ == kMap3EPlus)
         three_config_ = seed.mapper_config;
      fe_waiting_data_ = false;
      cpu_.SetPC(seed.pc);
      cpu_.SetA(seed.a);
      cpu_.SetX(seed.x);
      cpu_.SetY(seed.y);
      cpu_.SetS(seed.sp);
      cpu_.SetP(seed.p);
   }

   void update_scripted_inputs(unsigned instruction_index)
   {
      swchb_ = base_swchb_;
      const unsigned script_clock = pulse_by_vblank_ ? vblank_assertions_ : instruction_index;
      if (swchb_press_mask_ != 0u && script_clock >= press_at_ &&
          (release_at_ == 0u || script_clock < release_at_))
         swchb_ = static_cast<uint8_t>(base_swchb_ & ~swchb_press_mask_);
   }

public:
   unsigned vblank_assertions() const { return vblank_assertions_; }

private:

   uint16_t bus_address(uint16_t address) const {
      if (mapper_ == VCSC_VIDEO_MAP_OMNI && (address & 0x1000u)) return address;
      return static_cast<uint16_t>(address & 0x1fffu);
   }

   bool tia_selected(uint16_t bus) const { return (bus & 0x1080u) == 0u; }
   bool riot_ram_selected(uint16_t bus) const { return (bus & 0x1280u) == 0x0080u; }
   bool riot_io_selected(uint16_t bus) const { return (bus & 0x1280u) == 0x0280u; }

   bool mapper_is_wd() const { return mapper_ == kMapWD || mapper_ == kMapWDSW; }

   size_t wd_physical_bank(size_t logical) const
   {
      if (mapper_ == kMapWDSW) {
         if (logical == 2u) return 3u;
         if (logical == 3u) return 2u;
      }
      return logical;
   }

   bool select_simple_bank(uint16_t bus)
   {
      size_t next = bank_;
      if (vcsc_large_4k_selector(mapper_, bus, bank_, bank_count_, &next)) {
         if (next < bank_count_) bank_ = next;
         return true;
      }
      bool hit = false;
      if (mapper_ == kMapF8 && bus >= 0x1ff8u && bus <= 0x1ff9u) {
         next = static_cast<size_t>(bus - 0x1ff8u); hit = true;
      }
      else if (mapper_ == kMapF6 && bus >= 0x1ff6u && bus <= 0x1ff9u) {
         next = static_cast<size_t>(bus - 0x1ff6u); hit = true;
      }
      else if (mapper_ == kMapF4 && bus >= 0x1ff4u && bus <= 0x1ffbu) {
         next = static_cast<size_t>(bus - 0x1ff4u); hit = true;
      }
      else if (mapper_ == kMapFA && bus >= 0x1ff8u && bus <= 0x1ffau) {
         next = static_cast<size_t>(bus - 0x1ff8u); hit = true;
      }
      else if (mapper_ == kMapFA2 && bus >= 0x1ff5u && bus <= 0x1ffbu) {
         next = static_cast<size_t>(bus - 0x1ff5u); hit = true;
      }
      else if (mapper_ == kMapJANE) {
         if (bus == 0x1ff0u) { next = 0u; hit = true; }
         else if (bus == 0x1ff1u) { next = 1u; hit = true; }
         else if (bus == 0x1ff8u) { next = 2u; hit = true; }
         else if (bus == 0x1ff9u) { next = 3u; hit = true; }
      }
      else if (mapper_ == kMap0840) {
         switch (bus & 0x1840u) {
         case 0x0800u: next = 0u; hit = true; break;
         case 0x0840u: next = 1u; hit = true; break;
         default: break;
         }
      }
      else if (mapper_ == kMapUA || mapper_ == kMapUASW) {
         switch (bus & 0x1260u) {
         case 0x0220u: next = mapper_ == kMapUASW ? 1u : 0u; hit = true; break;
         case 0x0240u: next = mapper_ == kMapUASW ? 0u : 1u; hit = true; break;
         default: break;
         }
      }
      else if (mapper_ == kMap0FA0) {
         switch (bus & 0x16e0u) {
         case 0x06a0u: next = 0u; hit = true; break;
         case 0x06c0u: next = 1u; hit = true; break;
         default: break;
         }
      }
      if (hit && next < bank_count_) {
         const auto role = vcsc_canonical_selector_role(mapper_, bus);
         if (role == VCSC_CANONICAL_SELECTOR_HOME) saw_home_port_ = true;
         if (next != bank_) pending_away_fetch_ = role == VCSC_CANONICAL_SELECTOR_AWAY;
         bank_ = next;
      }
      return hit;
   }

   void fc_write_selector(uint16_t bus, uint8_t value)
   {
      if (mapper_ != kMapFC || bank_count_ == 0u) return;
      if (bus == 0x1ff8u) {
         fc_staged_ports_ |= 1u;
         fc_pending_ = static_cast<uint16_t>(value & 3u);
      }
      else if (bus == 0x1ff9u) {
         fc_staged_ports_ |= 2u;
         const unsigned high = static_cast<unsigned>(value) << 2;
         if (high < bank_count_)
            fc_pending_ = static_cast<uint16_t>((fc_pending_ + high) % bank_count_);
         else
            fc_pending_ = static_cast<uint16_t>(value % bank_count_);
      }
   }

   void fc_commit_if_needed(uint16_t bus)
   {
      if (mapper_ != kMapFC || bus != 0x1ffcu || bank_count_ == 0u) return;
      const size_t target = fc_pending_ % bank_count_;
      fc_commit_fetch_pending_ = fc_staged_ports_ == 3u && target != bank_;
      fc_bank_before_commit_ = bank_;
      fc_staged_ports_ = 0u;
      bank_ = target;
   }

   void e0_select(uint16_t bus)
   {
      if (mapper_ != kMapE0 || bus < 0x1fe0u || bus > 0x1ff7u) return;
      const unsigned segment = static_cast<unsigned>((bus - 0x1fe0u) >> 3);
      const uint8_t next = static_cast<uint8_t>(bus & 7u);
      if (next == e0_segment_[segment]) return;
      e0_segment_[segment] = next;
      // 8K E7 also decodes $1FE4-$1FEB. At least one witnessed remap
      // must come from outside those overlapping ports.
      const unsigned bit = 1u << segment;
      if (bus < 0x1fe4u || bus > 0x1febu) e0_exclusive_windows_ |= bit;
      else e0_exclusive_windows_ &= ~bit;
   }

   void gl_select(uint16_t bus)
   {
      if (mapper_ != kMapGL) return;
      unsigned segment;
      switch (bus & 0x1f80u) {
      case 0x0480u: segment = 0u; break;
      case 0x0580u: segment = 1u; break;
      case 0x0880u: segment = 2u; break;
      case 0x0980u: segment = 3u; break;
      default: return;
      }
      gl_segment_[segment] = static_cast<uint8_t>(bus & 0x0fu);
      gl_write_mode_[segment] = (bus & 0x20u) != 0u;
   }

   bool gl_intercepted_read(uint16_t bus) const
   {
      if (mapper_ != kMapGL) return false;
      const uint16_t page = static_cast<uint16_t>(bus & 0x1f80u);
      return page == 0x0480u || page == 0x0580u || page == 0x0680u ||
             page == 0x0880u || page == 0x0980u ||
             page == 0x0c80u || page == 0x0d80u;
   }

   void gl_control(uint16_t bus)
   {
      if (mapper_ == kMapGL && (bus & 0x1f80u) == 0x0c80u)
         gl_prom_enabled_ = (bus & 0x30u) == 0x30u;
   }

   bool gl_ram_address(uint16_t bus, size_t *index) const
   {
      if (mapper_ != kMapGL || bus < 0x1000u) return false;
      const unsigned segment = static_cast<unsigned>((bus - 0x1000u) >> 10);
      if (segment >= 4u || gl_segment_[segment] < 4u) return false;
      *index = static_cast<size_t>(gl_segment_[segment] - 4u) * 1024u +
               static_cast<size_t>(bus & 0x03ffu);
      return *index < kCartRamBytes;
   }

   void e7_select(uint16_t bus)
   {
      if (mapper_ != kMapE7) return;
      if (bus >= 0x1fe8u && bus <= 0x1febu) {
         e7_ram_block_ = static_cast<unsigned>(bus & 3u);
         return;
      }
      if (bank_count_ == 4u) {
         if (bus >= 0x1fe4u && bus <= 0x1fe7u) e7_lower_ = static_cast<unsigned>(bus & 3u);
      }
      else if (bank_count_ == 6u) {
         static const uint8_t banks[8] = { 0, 1, 0, 1, 2, 3, 4, 5 };
         if (bus >= 0x1fe0u && bus <= 0x1fe7u) e7_lower_ = banks[bus & 7u];
      }
      else if (bank_count_ == 8u) {
         if (bus >= 0x1fe0u && bus <= 0x1fe7u) e7_lower_ = static_cast<unsigned>(bus & 7u);
      }
   }

   bool threee_ram_selected() const
   {
      return (mapper_ == kMap3E || mapper_ == kMap3EX) &&
             (three_config_ & kThreeERamFlag) != 0u;
   }

   unsigned threee_ram_bank() const { return static_cast<unsigned>(three_config_ & 0xffu); }

   size_t threee_ram_index(uint16_t bus) const
   {
      return (threee_ram_bank() << 10) | (bus & 0x03ffu);
   }

   size_t threee_shadow_index(uint16_t bus) const
   {
      return ((threee_selector_value_ % kThreeERamBanks) << 10) | (bus & 0x03ffu);
   }

   unsigned threeeplus_selection(uint16_t bus) const
   {
      return (three_config_ >> (((bus >> 10) & 3u) * 8u)) & 0xffu;
   }

   bool threeeplus_ram_address(uint16_t bus, size_t *index) const
   {
      if (mapper_ != kMap3EPlus) return false;
      const unsigned selection = threeeplus_selection(bus);
      if (selection < 0x40u || selection >= 0x80u) return false;
      *index = (selection & 0x3fu) * 512u + (bus & 0x01ffu);
      return true;
   }

   void three_write_selector(uint16_t bus, uint8_t value)
   {
      if ((bus == 0x003eu || bus == 0x003fu) && three_family()) {
         auto &trace = result_->three_bus;
         const unsigned port = bus & 1u;
         const unsigned bit = 1u << port;
         if (!(trace.ports & bit)) trace.min_value[port] = trace.max_value[port] = value;
         else {
            trace.min_value[port] = std::min(trace.min_value[port], value);
            trace.max_value[port] = std::max(trace.max_value[port], value);
         }
         trace.ports |= bit;
      }
      if (mapper_ == kMap3F) {
         if (bus <= 0x003fu && bank_count_ != 0u) {
            const auto next = static_cast<uint16_t>(value % bank_count_);
            if (next != three_config_) {
               // Model all low-page writes, but use only $3F as evidence.
               threef_rom_pending_ = bus == 0x003fu;
               threef_previous_bank_ = three_config_;
            }
            three_config_ = next;
         }
         return;
      }
      if (mapper_ == kMap3EPlus && (bus == 0x003eu || bus == 0x003fu)) {
         const unsigned shift = (value >> 6) * 8u;
         const uint32_t selection = (value & 0x3fu) | (bus == 0x003eu ? 0x40u : 0u);
         three_config_ = (three_config_ & ~(UINT32_C(0xff) << shift)) | (selection << shift);
         return;
      }
      if (mapper_ != kMap3E && mapper_ != kMap3EX) return;
      if (bus == 0x003eu || (mapper_ == kMap3EX && bus == 0x003fu && value >= bank_count_)) {
         const size_t ram_banks = mapper_ == kMap3EX ? cart_ram_.size() / 1024u : kThreeERamBanks;
         threee_selector_value_ = bus == 0x003eu ? value : value - bank_count_;
         three_config_ = static_cast<uint16_t>(kThreeERamFlag | (threee_selector_value_ % ram_banks));
      }
      else if (bus == 0x003fu && bank_count_ != 0u)
         three_config_ = static_cast<uint16_t>(value % bank_count_);
   }

   bool three_family() const
   {
      return mapper_ == kMap3F || mapper_ == kMap3E || mapper_ == kMap3EX || mapper_ == kMap3EPlus;
   }

   void note_three_sync_mirror(uint16_t bus, bool write)
   {
      const unsigned reg = bus & 0x3fu;
      if (!three_family() || bus < 0x40u || (reg != 1u && reg != 2u)) return;
      auto &mask = write ? result_->three_bus.sync_mirror_writes : result_->three_bus.sync_mirror_reads;
      mask |= 1u << (reg - 1u);
   }

   static size_t fe_bank_from_data(uint8_t value)
   {
      return static_cast<size_t>(((value >> 5) ^ 0x07u) & 1u);
   }

   void fe_observe_access(uint16_t bus, uint8_t value)
   {
      if (mapper_ != kMapFE) return;
      const bool was_waiting = fe_waiting_data_;
      if (was_waiting && bank_count_ >= 2u) {
         const size_t next = fe_bank_from_data(value);
         if (next != bank_) {
            bank_ = next;
            fe_switch_bus_ = bus;
         }
         fe_waiting_data_ = false;
      }
      if (bus == 0x01feu) fe_waiting_data_ = true;
   }

   void note_fe_stack_call(uint16_t pc, uint8_t opcode, uint8_t sp_before)
   {
      const size_t physical = current_rom_physical_;
      const uint16_t next_pc = cpu_.GetPC();
      if (opcode == 0x20u && jsr_depth_ == 0u && sp_before == 0xffu &&
          pc >= 0xf000u && pc <= 0xfffcu && physical < 4096u &&
          fe_switch_bus_ == bus_address(static_cast<uint16_t>(pc + 2u)) &&
          bank_ == 1u && (next_pc & 0xf000u) == 0xd000u) {
         fe_return_pc_ = static_cast<uint16_t>(pc + 3u);
         fe_distinct_code_ = false;
      } else if (fe_return_pc_ != 0u) {
         // Identical code in both banks is indistinguishable from a ROM mirror.
         if (physical >= 4096u && physical < rom_size_ && current_len_ <= rom_size_ - physical &&
             std::memcmp(rom_ + physical, rom_ + physical - 4096u, current_len_) != 0)
            fe_distinct_code_ = true;
         if (opcode == 0x60u && jsr_depth_ == 1u) {
            // The high byte popped from $01FF, after the low byte at
            // $01FE, must switch back to the caller's bank.
            result_->fe_stack_call = fe_distinct_code_ && physical >= 4096u && physical < rom_size_ &&
               sp_before == 0xfdu && cpu_.GetS() == 0xffu && fe_switch_bus_ == 0x01ffu &&
               bank_ == 0u && next_pc == fe_return_pc_;
            fe_return_pc_ = 0u;
         }
      }
   }

   bool map_cart(uint16_t bus, size_t *physical) const
   {
      if (!(bus & 0x1000u)) return false;
      if (mapper_ == VCSC_VIDEO_MAP_OMNI) {
         if (vcsc_omni_ram_address(bus)) return false;
         *physical = vcsc_omni_file_offset(bus);
         return *physical < rom_size_;
      }

      if (mapper_ == kMap1K) {
         *physical = static_cast<size_t>(bus & 0x03ffu);
         return *physical < rom_size_;
      }
      if (mapper_ == kMap2K) {
         *physical = static_cast<size_t>(bus & 0x07ffu);
         return *physical < rom_size_;
      }
      if (mapper_ == kMapCV) {
         if (bus < 0x1800u) return false;
         const size_t base = rom_size_ == 4096u ? 2048u : 0u;
         *physical = base + static_cast<size_t>(bus & 0x07ffu);
         return *physical < rom_size_;
      }
      if (mapper_is_wd()) {
         if (bus < 0x1080u) return false;
         const unsigned segment = static_cast<unsigned>((bus - 0x1000u) >> 10);
         if (segment >= 4u) return false;
         const size_t logical = kWdBankOrg[wd_config_ & 7u][segment];
         const size_t physical_bank = wd_physical_bank(logical);
         *physical = physical_bank * 1024u + static_cast<size_t>(bus & 0x03ffu);
         return *physical < std::min<size_t>(rom_size_, 8192u);
      }
      if (mapper_ == kMapE0) {
         const unsigned segment = static_cast<unsigned>((bus - 0x1000u) >> 10);
         if (segment >= 4u) return false;
         const size_t pb = segment < 3u ? e0_segment_[segment] : 7u;
         *physical = pb * 1024u + static_cast<size_t>(bus & 0x03ffu);
         return pb < bank_count_ && *physical < rom_size_;
      }
      if (mapper_ == kMapGL) {
         if (gl_prom_enabled_ && bus >= 0x1fc0u && bus <= 0x1fdfu) return false;
         const unsigned segment = static_cast<unsigned>((bus - 0x1000u) >> 10);
         if (segment >= 4u || gl_segment_[segment] >= 4u) return false;
         *physical = static_cast<size_t>(gl_segment_[segment]) * 1024u +
                     static_cast<size_t>(bus & 0x03ffu);
         return *physical < std::min<size_t>(rom_size_, 4096u);
      }
      if (mapper_ == kMapE7) {
         size_t pb;
         if (bus < 0x1800u) {
            if (e7_lower_ == bank_count_ - 1u) return false;
            pb = e7_lower_;
         }
         else {
            if (bus < 0x1a00u || bank_count_ == 0u) return false;
            pb = bank_count_ - 1u;
         }
         *physical = pb * 2048u + static_cast<size_t>(bus & 0x07ffu);
         return pb < bank_count_ && *physical < rom_size_;
      }
      if (mapper_ == kMap3EPlus) {
         const size_t pb = threeeplus_selection(bus);
         if (pb >= 64u || pb >= bank_count_) return false;
         *physical = pb * 1024u + (bus & 0x03ffu);
         return *physical < rom_size_;
      }
      if (mapper_ == kMap3F || mapper_ == kMap3E || mapper_ == kMap3EX) {
         size_t pb;
         if (bus < 0x1800u) {
            if (threee_ram_selected()) return false;
            pb = bank_count_ ? static_cast<size_t>(three_config_ % bank_count_) : 0u;
         }
         else
            pb = bank_count_ ? bank_count_ - 1u : 0u;
         *physical = pb * 2048u + static_cast<size_t>(bus & 0x07ffu);
         return pb < bank_count_ && *physical < rom_size_;
      }

      /* FA and Superchip hide their RAM aliases rather than exposing the ROM
       * bytes underneath them to the CPU. */
      if ((mapper_ == kMapFA || mapper_ == kMapFA2) && bus < 0x1200u) return false;
      if (superchip_ && bus < 0x1100u) return false;

      const size_t off = static_cast<size_t>(bus & 0x0fffu);
      *physical = bank_ * 4096u + off;
      return bank_ < bank_count_ && *physical < rom_size_;
   }

   void note_omni_transfer(uint8_t opcode)
   {
      const size_t physical = current_rom_physical_;
      if (omni_transfer_opcode_) {
         if ((physical >> 12) != omni_transfer_to_) omni_transfer_opcode_ = 0u;
         else {
            // Calls may enter identical prologues. Look for an executed byte
            // that differs before leaving this island, not just at its entry.
            const size_t off = physical & 0x0fffu;
            if (off + current_len_ <= 4096u &&
                std::memcmp(rom_ + physical, rom_ + omni_transfer_from_ * 4096u + off, current_len_) != 0) {
               auto &mask = omni_transfer_opcode_ == 0x20u ? result_->omni.call_windows
                                                          : result_->omni.jump_windows;
               mask |= 1u << omni_transfer_to_;
               omni_transfer_opcode_ = 0u;
            }
         }
      }
      if (opcode == 0x20u || opcode == 0x4cu || opcode == 0x6cu) {
         size_t to;
         if (physical < rom_size_ && map_cart(cpu_.GetPC(), &to) && (physical >> 12) != (to >> 12)) {
            omni_transfer_from_ = physical >> 12;
            omni_transfer_to_ = to >> 12;
            omni_transfer_opcode_ = opcode;
         }
      }
   }

   void rank_omni_trace()
   {
      auto &t = result_->omni;
      const unsigned code = t.jump_windows | t.call_windows;
      const unsigned reads = t.read_windows & 0xfeu;
      const unsigned windows = code | reads;
      const bool multiple = (windows & (windows - 1u)) != 0u;
      const bool paired_ram = t.ram_readback || t.ram_rmw;
      if (multiple && code && (paired_ram || ((code & (code - 1u)) && (reads & (reads - 1u)))))
         t.rank = 2u;
      else if ((code && (reads || paired_ram)) ||
               (multiple && (code || paired_ram || (t.write_windows & 1u))) ||
               std::bitset<8>(reads).count() >= 3u)
         t.rank = 1u;
   }

   uint8_t cart_peek(uint16_t bus) const
   {
      if (mapper_ == VCSC_VIDEO_MAP_OMNI && vcsc_omni_ram_address(bus))
         return cart_ram_[bus & 0x0fffu];
      if (mapper_ == kMapFA || mapper_ == kMapFA2) {
         if (bus >= 0x1100u && bus <= 0x11ffu) return cart_ram_[bus & 0xffu];
         if (bus >= 0x1000u && bus <= 0x10ffu) return 0u;
      }
      if (superchip_) {
         if (bus >= 0x1080u && bus <= 0x10ffu) return cart_ram_[bus & 0x7fu];
         if (bus >= 0x1000u && bus <= 0x107fu) return 0u;
      }
      if (mapper_ == kMapCV) {
         if (bus >= 0x1000u && bus <= 0x13ffu) return cart_ram_[bus & 0x03ffu];
         if (bus >= 0x1400u && bus <= 0x17ffu) return 0u;
      }
      if (mapper_is_wd()) {
         if (bus >= 0x1000u && bus <= 0x103fu) return cart_ram_[bus & 0x3fu];
         if (bus >= 0x1040u && bus <= 0x107fu) return 0u;
      }
      if (mapper_ == kMapGL) {
         if (gl_prom_enabled_ && bus >= 0x1fc0u && bus <= 0x1fdfu) return 0u;
         size_t ri;
         if (gl_ram_address(bus, &ri)) return cart_ram_[ri];
      }
      if (mapper_ == kMapE7) {
         if (e7_lower_ == bank_count_ - 1u && bus >= 0x1000u && bus < 0x1800u) {
            if (bus >= 0x1400u) return cart_ram_[bus & 0x03ffu];
            return 0u;
         }
         if (bus >= 0x1800u && bus < 0x1a00u) {
            if (bus >= 0x1900u)
               return cart_ram_[1024u + e7_ram_block_ * 256u + (bus & 0xffu)];
            return 0u;
         }
      }
      if (threee_ram_selected() && bus >= 0x1000u && bus < 0x1800u) {
         if (bus < 0x1400u) return cart_ram_[threee_ram_index(bus)];
         return 0u;
      }
      size_t ri;
      if (threeeplus_ram_address(bus, &ri))
         return (bus & 0x0200u) ? 0u : cart_ram_[ri];
      size_t physical;
      if (map_cart(bus, &physical)) return rom_[physical];
      return 0xffu;
   }

   uint8_t peek_opcode(uint16_t address) const
   {
      const uint16_t bus = bus_address(address);
      if (bus & 0x1000u) return cart_peek(bus);
      if (riot_ram_selected(bus)) return ram_[bus & 0x7fu];
      return 0u;
   }

   vcsc_mapper_config_t current_mapper_config() const
   {
      if (mapper_is_wd()) return wd_config_;
      if (mapper_ == kMapFC) return fc_pending_;
      if (mapper_ == kMapE0)
         return static_cast<uint16_t>((e0_segment_[0] & 7u) |
                ((e0_segment_[1] & 7u) << 3) | ((e0_segment_[2] & 7u) << 6));
      if (mapper_ == kMapGL) {
         vcsc_mapper_config_t config = gl_prom_enabled_ ? (1u << 20) : 0u;
         for (unsigned seg = 0; seg < 4u; ++seg) {
            unsigned slot = static_cast<unsigned>(gl_segment_[seg] & 0x0fu);
            if (slot >= 4u && gl_write_mode_[seg]) slot |= 0x10u;
            config |= static_cast<vcsc_mapper_config_t>(slot) << (seg * 5u);
         }
         return config;
      }
      if (mapper_ == kMapE7)
         return static_cast<uint16_t>((e7_lower_ & 0x0fu) | ((e7_ram_block_ & 3u) << 4));
      if (mapper_ == kMap3F || mapper_ == kMap3E || mapper_ == kMap3EX || mapper_ == kMap3EPlus)
         return three_config_;
      return 0u;
   }

   void note_instruction(uint16_t pc, uint8_t opcode)
   {
      const uint16_t bus = bus_address(pc);
      current_rom_physical_ = static_cast<size_t>(-1);
      current_mapper_config_at_fetch_ = current_mapper_config();
      if (bus & 0x1000u) {
         size_t physical;
         if (map_cart(bus, &physical)) {
            current_rom_physical_ = physical;
            if (mapper_ == kMapE7 && bus < 0x1800u && e7_lower_ != 0u &&
                (bus & 0x07ffu) + current_len_ <= 2048u &&
                std::memcmp(rom_ + physical, rom_ + (bus & 0x07ffu), current_len_) != 0)
               e7_switched_rom_ = true;
            if (mapper_ == kMapE0 && bus < 0x1c00u) {
               const unsigned segment = (bus - 0x1000u) >> 10;
               const size_t reset_byte = (segment + 4u) * 1024u + (bus & 0x03ffu);
               // Identical opcodes in a reset bank do not demonstrate
               // that the program depends on this window's new mapping.
               if (opcode != rom_[reset_byte]) {
                  const unsigned bit = 1u << segment;
                  e0_fetch_windows_ |= bit;
                  e0_exclusive_fetch_ |= (e0_exclusive_windows_ & bit) != 0u;
               }
            }
            if (pending_away_fetch_) {
               saw_away_fetch_ = true;
               pending_away_fetch_ = false;
            }
            if (!rom_exec_start_[physical]) {
               vcsc_concrete_rom_state_t &st = rom_exec_state_[physical];
               rom_exec_start_[physical] = 1;
               rom_exec_pc_[physical] = pc;
               st.mapper_config = current_mapper_config_at_fetch_;
               st.a = cpu_.GetA();
               st.x = cpu_.GetX();
               st.y = cpu_.GetY();
               st.sp = cpu_.GetS();
               st.p = cpu_.GetP();
               st.valid = 1u;
               ++result_->rom_instruction_starts;
            }
         }
         return;
      }
      if (riot_ram_selected(bus)) {
         const unsigned idx = static_cast<unsigned>(bus & 0x7fu);
         if (!result_->ram_exec_start[idx]) {
            result_->ram_exec_start[idx] = 1;
            result_->ram_exec_pc[idx] = pc;
            const unsigned len = instruction_length(opcode);
            result_->ram_exec_len[idx] = static_cast<uint8_t>(len);
            for (unsigned j = 0; j < len && j < VCSC_CONCRETE_MAX_INSN_BYTES; ++j) {
               const uint16_t a = static_cast<uint16_t>(pc + j);
               const uint16_t ab = bus_address(a);
               uint8_t v = 0;
               if (riot_ram_selected(ab)) {
                  const unsigned ri = static_cast<unsigned>(ab & 0x7fu);
                  v = ram_[ri];
                  result_->ram_exec_source[idx * VCSC_CONCRETE_MAX_INSN_BYTES + j] = ram_source_[ri];
               }
               result_->ram_exec_bytes[idx * VCSC_CONCRETE_MAX_INSN_BYTES + j] = v;
            }
            ++result_->ram_instruction_starts;
         }
      }
   }

   uint8_t timer_value()
   {
      return timer_.read(virtual_cycles_);
   }

   bool timer_underflowed()
   {
      return timer_.interrupt(virtual_cycles_);
   }

   uint8_t cart_read(uint16_t bus)
   {
      /* Immediate/simple hotspot families switch on the access before the
       * returned ROM byte is observed, matching the established probe model.
       * Segmented/staged families below update after the current access so the
       * next CPU cycle sees the new mapping. */
      (void)select_simple_bank(bus);

      size_t physical = 0u;
      const bool rom_value = map_cart(bus, &physical);
      const uint8_t value = cart_peek(bus);
      const uint16_t delta = static_cast<uint16_t>(bus - bus_address(current_pc_));
      const bool fetch_byte = delta < current_len_;
      if (mapper_ == kMapE7 && !fetch_byte) {
         if (e7_lower_ == bank_count_ - 1u && bus >= 0x1400u && bus < 0x1800u &&
             e7_written_.test(bus & 0x03ffu))
            e7_lower_readback_ = true;
         if (bus >= 0x1900u && bus < 0x1a00u &&
             e7_written_.test(1024u + e7_ram_block_ * 256u + (bus & 0xffu)))
            e7_page_readback_ |= 1u << e7_ram_block_;
      }
      if (mapper_ == VCSC_VIDEO_MAP_OMNI && !seeded_ && !fetch_byte &&
          current_rom_physical_ < rom_size_) {
         const size_t from = current_rom_physical_ & ~size_t(0x0fffu);
         const size_t to = vcsc_omni_file_offset(bus);
         const size_t off = to & 0x0fffu;
         const bool different = value != rom_[from + off];
         if (different && (to >> 12) != (from >> 12))
            result_->omni.read_windows |= 1u << (to >> 12);
         if (vcsc_omni_ram_address(bus)) {
            omni_ram_read_address_ = bus;
            omni_readback_pending_ |= different && omni_ram_written_.test(off);
            omni_new_ram_access_ |= !omni_ram_read_.test(off);
            omni_ram_read_.set(off);
         }
      }
      if (threee_ram_selected() && bus < 0x1800u) {
         const size_t index = threee_ram_index(bus);
         if (bus >= 0x1400u) {
            // Read from the write port: open-bus value, not a known write.
            cart_ram_[index] = value;
            threee_written_[index] = 0u;
            if (mapper_ == kMap3EX) threee_shadow_[threee_shadow_index(bus)] = 0u;
         } else if (!fetch_byte && threee_written_[index]) {
            threee_ram_read_ = true;
            if (mapper_ == kMap3EX) {
               const auto shadow = threee_shadow_[threee_shadow_index(bus)];
               threeex_different_read_ |= (shadow & 0x100u) && static_cast<uint8_t>(shadow) != value;
            }
         }
      }
      if (mapper_is_wd() && bus <= 0x103fu && !fetch_byte)
         wd_current_ram_reads_ |= UINT64_C(1) << (bus & 0x3fu);
      if (rom_value && !fetch_byte) {
         rom_data_read_[physical] = 1u;
         current_data_source_ = static_cast<uint32_t>(physical);
         current_data_value_ = value;
         ++current_data_reads_;
      }

      if (mapper_ == kMapFC) fc_commit_if_needed(bus);
      else if (mapper_ == kMapF0 && bus == 0x1ff0u && bank_count_ == 16u)
         bank_ = (bank_ + 1u) & 0x0fu;
      else if (mapper_ == kMapE0) e0_select(bus);
      else if (mapper_ == kMapE7) e7_select(bus);
      fe_observe_access(bus, value);
      return value;
   }

   void cart_write(uint16_t bus, uint8_t value)
   {
      if (mapper_ == kMapWF8 && bus == 0x1ff8u) {
         const size_t next = (value & 4u) >> 2u;
         if (next != bank_) wf8_pending_ = true;
         bank_ = next;
         return;
      }
      if (mapper_ == VCSC_VIDEO_MAP_OMNI) {
         const size_t to = vcsc_omni_file_offset(bus);
         const size_t off = to & 0x0fffu;
         const bool ram = vcsc_omni_ram_address(bus);
         current_cart_write_ = true;
         if (!seeded_ && current_rom_physical_ < rom_size_) {
            const size_t from = current_rom_physical_ & ~size_t(0x0fffu);
            if ((to >> 12) != (from >> 12))
               result_->omni.write_windows |= 1u << (to >> 12);
            if (ram) {
               if (omni_ram_read_address_ == bus && cart_ram_[off] != value && value != rom_[from + off])
                  result_->omni.ram_rmw = 1u;
               omni_new_ram_access_ |= !omni_ram_written_.test(off);
               omni_ram_written_.set(off);
            }
         }
         if (ram) cart_ram_[off] = value;
         return;
      }
      size_t threeeplus_index;
      if (mapper_is_wd() || three_family()) current_cart_write_ = true;
      if ((mapper_ == kMapFA || mapper_ == kMapFA2) && bus >= 0x1000u && bus <= 0x10ffu) {
         cart_ram_[bus & 0xffu] = value;
      }
      else if (superchip_ && bus >= 0x1000u && bus <= 0x107fu) {
         cart_ram_[bus & 0x7fu] = value;
      }
      else if (mapper_ == kMapCV && bus >= 0x1400u && bus <= 0x17ffu) {
         cart_ram_[bus & 0x03ffu] = value;
      }
      else if (mapper_is_wd() && bus >= 0x1040u && bus <= 0x107fu) {
         cart_ram_[bus & 0x3fu] = value;
         const char *m = mos6502::GetCode(current_opcode_);
         /* An RMW of either alias is not a normal split-port store. */
         if (m && (std::strcmp(m, "STA") == 0 || std::strcmp(m, "STX") == 0 ||
                   std::strcmp(m, "STY") == 0 || std::strcmp(m, "SAX") == 0))
            wd_ram_writes_ |= UINT64_C(1) << (bus & 0x3fu);
      }
      else if (mapper_ == kMapGL) {
         size_t ri;
         if (gl_ram_address(bus, &ri)) cart_ram_[ri] = value;
      }
      else if (mapper_ == kMapE7) {
         size_t offset = 2048u;
         if (e7_lower_ == bank_count_ - 1u && bus >= 0x1000u && bus < 0x1400u)
            offset = bus & 0x03ffu;
         else if (bus >= 0x1800u && bus < 0x1900u)
            offset = 1024u + e7_ram_block_ * 256u + (bus & 0xffu);
         if (offset < 2048u) {
            cart_ram_[offset] = value;
            e7_written_.set(offset);
         }
      }
      else if (threee_ram_selected() && bus >= 0x1400u && bus < 0x1800u) {
         const size_t index = threee_ram_index(bus);
         cart_ram_[index] = value;
         const char *m = mos6502::GetCode(current_opcode_);
         const bool store = m && (std::strcmp(m, "STA") == 0 || std::strcmp(m, "STX") == 0 ||
                                  std::strcmp(m, "STY") == 0 || std::strcmp(m, "SAX") == 0);
         threee_written_[index] = store;
         if (mapper_ == kMap3EX)
            threee_shadow_[threee_shadow_index(bus)] = store ? (0x100u | value) : 0u;
      }
      else if ((bus & 0x0200u) && threeeplus_ram_address(bus, &threeeplus_index)) {
         cart_ram_[threeeplus_index] = value;
      }

      (void)select_simple_bank(bus);
      if (mapper_ == kMapFC) {
         fc_write_selector(bus, value);
         fc_commit_if_needed(bus);
      }
      else if (mapper_ == kMapF0 && bus == 0x1ff0u && bank_count_ == 16u)
         bank_ = (bank_ + 1u) & 0x0fu;
      else if (mapper_ == kMapE0) e0_select(bus);
      else if (mapper_ == kMapE7) e7_select(bus);
      fe_observe_access(bus, value);
   }

   uint8_t read(uint16_t address)
   {
      uint16_t bus = bus_address(address);
      if (bus & 0x1000u) return cart_read(bus);

      /* GameLine owns selected low-address read cycles that overlap normal
       * console mirrors.  The address still identifies the RIOT/TIA mirror,
       * but the returned byte is unspecified; only the mapper side effect is
       * reliable. */
      gl_select(bus);
      gl_control(bus);
      if (gl_intercepted_read(bus)) {
         /* The GameLine device owns these read cycles.  Stella models the
          * returned byte as per-address random/undefined data; zero is merely
          * a deterministic concrete placeholder.  Static analysis keeps the
          * value unknown, so this cannot become proof of a branch condition. */
         return 0u;
      }
      (void)select_simple_bank(bus);
      bus = vcsc_mapper_device_bus(mapper_, bus, bank_count_);
      uint8_t value = 0u;
      if (tia_selected(bus)) {
         const uint8_t reg = static_cast<uint8_t>(bus & 0x3fu);
         note_three_sync_mirror(bus, false);
         if (reg >= 0x08u && reg <= 0x0du) {
            result_->input_read_mask |= kInputINPT0 << (reg - 0x08u);
            value = inpt_[reg - 0x08u];
         }
         if (mapper_is_wd()) {
            const uint16_t page_offset = bus & 0xffu;
            if (page_offset >= 0x30u && page_offset <= 0x3fu) {
               wd_pending_ = true;
               wd_pending_config_ = static_cast<uint8_t>(reg & 7u);
            } else if (bus >= 0x40u && (reg & 0x0fu) <= 0x0du) {
               wd_tia_mirrors_.set(reg & 0x0fu);
            }
         }
         fe_observe_access(bus, value);
         return value;
      }
      if (riot_ram_selected(bus)) {
         const unsigned idx = static_cast<unsigned>(bus & 0x7fu);
         current_data_source_ = ram_source_[idx];
         current_data_value_ = ram_[idx];
         ++current_data_reads_;
         value = ram_[idx];
         fe_observe_access(bus, value);
         return value;
      }
      if (riot_io_selected(bus)) {
         const uint16_t reg = static_cast<uint16_t>(0x0280u | (bus & 0x1fu));
         if (reg == 0x0280u) {
            result_->input_read_mask |= kInputSWCHA;
            value = swcha_;
         }
         else if (reg == 0x0282u) {
            result_->input_read_mask |= kInputSWCHB;
            value = swchb_;
         }
         else if (reg == 0x0284u) value = timer_value();
         else if (reg == 0x0285u) value = timer_underflowed() ? 0x80u : 0u;
         fe_observe_access(bus, value);
         return value;
      }
      fe_observe_access(bus, value);
      return value;
   }

   uint32_t store_source() const
   {
      const char *m = mos6502::GetCode(current_opcode_);
      if (!m) return VCSC_CONCRETE_NO_SOURCE;
      if (std::strcmp(m, "STA") == 0) return a_source_;
      if (std::strcmp(m, "STX") == 0) return x_source_;
      if (std::strcmp(m, "STY") == 0) return y_source_;
      return VCSC_CONCRETE_NO_SOURCE;
   }

   void queue_write(uint16_t bus, uint8_t value)
   {
      if (pending_count_ < sizeof(pending_) / sizeof(pending_[0]))
         pending_[pending_count_++] = { bus, value };
   }

   void write(uint16_t address, uint8_t value)
   {
      uint16_t bus = bus_address(address);
      if (bus & 0x1000u) { cart_write(bus, value); return; }

      (void)select_simple_bank(bus);
      bus = vcsc_mapper_device_bus(mapper_, bus, bank_count_);
      three_write_selector(bus, value);
      if (tia_selected(bus)) {
         const uint16_t reg = static_cast<uint16_t>(bus & 0x3fu);
         note_three_sync_mirror(bus, true);
         if (mapper_is_wd() && bus >= 0x40u && reg <= 0x2cu)
            wd_tia_mirrors_.set(reg);
         if (reg == 0x01u) {
            const bool asserted = (value & 0x02u) != 0u;
            if (asserted && (!vblank_value_known_ || !vblank_asserted_))
               ++vblank_assertions_;
            vblank_asserted_ = asserted;
            vblank_value_known_ = true;
         }
         if (reg == 0x02u) queue_write(reg, value);
         fe_observe_access(bus, value);
         return;
      }
      if (riot_ram_selected(bus)) {
         const unsigned idx = static_cast<unsigned>(bus & 0x7fu);
         if (!result_->ram_written[idx]) {
            result_->ram_written[idx] = 1;
            ++result_->ram_bytes_written;
         }
         ram_[idx] = value;
         ram_source_[idx] = store_source();
         fe_observe_access(bus, value);
         return;
      }
      if (riot_io_selected(bus)) {
         const uint16_t reg = static_cast<uint16_t>(0x0280u | (bus & 0x1fu));
         if (reg >= 0x0294u && reg <= 0x0297u) queue_write(reg, value);
      }
      fe_observe_access(bus, value);
   }

   void load_timer(uint16_t reg, uint8_t value)
   {
      const uint16_t divisor = reg == 0x0294u ? 1u : reg == 0x0295u ? 8u :
                               reg == 0x0296u ? 64u : 1024u;
      timer_.load(virtual_cycles_, divisor, value);
   }

   void apply_pending()
   {
      for (unsigned i = 0; i < pending_count_; ++i) {
         const uint16_t reg = pending_[i].address;
         if (reg == 0x02u) {
            const uint64_t within = virtual_cycles_ % kCyclesPerLine;
            virtual_cycles_ += within ? kCyclesPerLine - within : kCyclesPerLine;
         }
         else if (reg >= 0x0294u && reg <= 0x0297u)
            load_timer(reg, pending_[i].value);
      }
      pending_count_ = 0;
      if (wd_pending_) {
         wd_config_changed_ |= wd_config_ != wd_pending_config_;
         wd_config_ = wd_pending_config_;
         wd_pending_ = false;
      }
   }

   uint32_t immediate_source(uint16_t pc) const
   {
      const uint16_t bus = bus_address(static_cast<uint16_t>(pc + 1u));
      size_t physical;
      if ((bus & 0x1000u) && map_cart(bus, &physical))
         return static_cast<uint32_t>(physical);
      if (riot_ram_selected(bus)) return ram_source_[bus & 0x7fu];
      return VCSC_CONCRETE_NO_SOURCE;
   }

   void update_register_provenance(uint8_t opcode)
   {
      const char *m = mos6502::GetCode(opcode);
      const char *mode = mos6502::GetAddr(opcode);
      if (!m) { a_source_ = x_source_ = y_source_ = VCSC_CONCRETE_NO_SOURCE; return; }
      uint32_t load_source = current_data_reads_ ? current_data_source_ : VCSC_CONCRETE_NO_SOURCE;
      if (mode && std::strcmp(mode, "IMM") == 0) load_source = immediate_source(current_pc_);
      if (std::strcmp(m, "LDA") == 0) a_source_ = load_source;
      else if (std::strcmp(m, "LDX") == 0) x_source_ = load_source;
      else if (std::strcmp(m, "LDY") == 0) y_source_ = load_source;
      else if (std::strcmp(m, "TAX") == 0) x_source_ = a_source_;
      else if (std::strcmp(m, "TAY") == 0) y_source_ = a_source_;
      else if (std::strcmp(m, "TXA") == 0) a_source_ = x_source_;
      else if (std::strcmp(m, "TYA") == 0) a_source_ = y_source_;
      else if (std::strcmp(m, "PLA") == 0) a_source_ = load_source;
      else if (std::strcmp(m, "INX") == 0 || std::strcmp(m, "DEX") == 0) x_source_ = VCSC_CONCRETE_NO_SOURCE;
      else if (std::strcmp(m, "INY") == 0 || std::strcmp(m, "DEY") == 0) y_source_ = VCSC_CONCRETE_NO_SOURCE;
      else if (std::strcmp(m, "ADC") == 0 || std::strcmp(m, "SBC") == 0 ||
               std::strcmp(m, "AND") == 0 || std::strcmp(m, "ORA") == 0 ||
               std::strcmp(m, "EOR") == 0 || std::strcmp(m, "ASL") == 0 ||
               std::strcmp(m, "LSR") == 0 || std::strcmp(m, "ROL") == 0 ||
               std::strcmp(m, "ROR") == 0)
         a_source_ = VCSC_CONCRETE_NO_SOURCE;
   }
};

DiscoveryMachine *DiscoveryMachine::active_ = nullptr;

static unsigned merge_run(size_t rom_size,
                          uint8_t *rom_exec_start, uint16_t *rom_exec_pc,
                          uint8_t *rom_data_read,
                          uint8_t *rom_branch_edges,
                          vcsc_concrete_rom_state_t *rom_exec_state,
                          vcsc_concrete_result_t *dst,
                          const uint8_t *run_exec_start,
                          const uint16_t *run_exec_pc,
                          const uint8_t *run_data_read,
                          const uint8_t *run_branch_edges,
                          const vcsc_concrete_rom_state_t *run_exec_state,
                          const vcsc_concrete_result_t &src,
                          bool keep_final_cpu)
{
   unsigned new_reachability = 0;
   dst->instructions += src.instructions;
   dst->input_read_mask |= src.input_read_mask;
   dst->canonical_selector_pair |= src.canonical_selector_pair;
   dst->e0_switched_fetch_windows |= src.e0_switched_fetch_windows;
   dst->fc_staged_commit |= src.fc_staged_commit;
   dst->wf8_value_switches |= src.wf8_value_switches;
   dst->e7_rom_and_ram |= src.e7_rom_and_ram;
   dst->fe_stack_call |= src.fe_stack_call;
   dst->omni.jump_windows |= src.omni.jump_windows;
   dst->omni.call_windows |= src.omni.call_windows;
   dst->omni.read_windows |= src.omni.read_windows;
   dst->omni.write_windows |= src.omni.write_windows;
   dst->omni.ram_readback |= src.omni.ram_readback;
   dst->omni.ram_rmw |= src.omni.ram_rmw;
   dst->omni.rank = std::max(dst->omni.rank, src.omni.rank);
   for (unsigned port = 0u; port < 2u; ++port) {
      const unsigned bit = 1u << port;
      if (!(src.three_bus.ports & bit)) continue;
      auto &dest = dst->three_bus;
      if (!(dest.ports & bit)) {
         dest.min_value[port] = src.three_bus.min_value[port];
         dest.max_value[port] = src.three_bus.max_value[port];
      } else {
         dest.min_value[port] = std::min(dest.min_value[port], src.three_bus.min_value[port]);
         dest.max_value[port] = std::max(dest.max_value[port], src.three_bus.max_value[port]);
      }
      dest.ports |= bit;
   }
   dst->three_bus.sync_mirror_reads |= src.three_bus.sync_mirror_reads;
   dst->three_bus.sync_mirror_writes |= src.three_bus.sync_mirror_writes;
   dst->threef_rom_protocol |= src.threef_rom_protocol;
   dst->threee_ram_protocol |= src.threee_ram_protocol;
   dst->wd_mirrors_and_ram |= src.wd_mirrors_and_ram;
   dst->threeex_distinct_ram |= src.threeex_distinct_ram;
   dst->halted |= src.halted;
   dst->instruction_limit |= src.instruction_limit;
   dst->converged |= src.converged;
   dst->top_level_return |= src.top_level_return;
   ++dst->scenarios_run;

   if (keep_final_cpu) {
      dst->final_pc = src.final_pc;
      dst->final_a = src.final_a;
      dst->final_x = src.final_x;
      dst->final_y = src.final_y;
      dst->final_sp = src.final_sp;
      dst->final_p = src.final_p;
   }

   for (size_t i = 0; i < rom_size; ++i) {
      if (run_data_read[i] && !rom_data_read[i]) {
         rom_data_read[i] = 1u;
         ++dst->rom_data_bytes_read;
      }
      if (!run_exec_start[i]) continue;
      if (!rom_exec_start[i]) {
         rom_exec_start[i] = 1;
         rom_exec_pc[i] = run_exec_pc[i];
         rom_exec_state[i] = run_exec_state[i];
         rom_branch_edges[i] = run_branch_edges[i];
         ++dst->rom_instruction_starts;
         ++new_reachability;
      }
      else if (rom_exec_pc[i] == run_exec_pc[i] &&
               rom_exec_state[i].valid && run_exec_state[i].valid &&
               rom_exec_state[i].mapper_config == run_exec_state[i].mapper_config) {
         /* Preserve branch outcomes only for the concrete physical-PC/mapper
          * context represented by the aggregate state.  If the same physical
          * byte also executes through another mapper alias, that other context
          * remains uncorroborated and static analysis must validate it rather
          * than borrowing an edge observed elsewhere. */
         rom_branch_edges[i] |= run_branch_edges[i];
      }
   }

   for (unsigned i = 0; i < VCSC_CONCRETE_RIOT_RAM_SIZE; ++i) {
      if (src.ram_written[i] && !dst->ram_written[i]) {
         dst->ram_written[i] = 1;
         ++dst->ram_bytes_written;
      }
      if (dst->ram_source_offset[i] == VCSC_CONCRETE_NO_SOURCE &&
          src.ram_source_offset[i] != VCSC_CONCRETE_NO_SOURCE)
         dst->ram_source_offset[i] = src.ram_source_offset[i];
      if (!src.ram_exec_start[i] || dst->ram_exec_start[i]) continue;
      dst->ram_exec_start[i] = 1;
      dst->ram_exec_pc[i] = src.ram_exec_pc[i];
      dst->ram_exec_len[i] = src.ram_exec_len[i];
      for (unsigned j = 0; j < VCSC_CONCRETE_MAX_INSN_BYTES; ++j) {
         const unsigned di = i * VCSC_CONCRETE_MAX_INSN_BYTES + j;
         dst->ram_exec_bytes[di] = src.ram_exec_bytes[di];
         dst->ram_exec_source[di] = src.ram_exec_source[di];
      }
      ++dst->ram_instruction_starts;
      ++new_reachability;
   }
   if (new_reachability) ++dst->scenarios_with_new_reachability;
   return new_reachability;
}
}

extern "C" int vcsc_concrete_discover(const uint8_t *rom, size_t rom_size,
                                        int mapper, size_t bank_count,
                                        size_t reset_bank, int superchip,
                                        uint8_t *rom_exec_start,
                                        uint16_t *rom_exec_pc,
                                        uint8_t *rom_data_read,
                                        uint8_t *rom_branch_edges,
                                        vcsc_concrete_rom_state_t *rom_exec_state,
                                        vcsc_concrete_result_t *result)
{
   if (!rom || !rom_exec_start || !rom_exec_pc || !rom_data_read || !rom_branch_edges ||
       !rom_exec_state || !result ||
       bank_count == 0u || reset_bank >= bank_count) return 0;
   switch (mapper) {
   case kMap1K:
   case kMap2K:
   case kMap4K:
   case kMapF8:
   case kMapF6:
   case kMapF4:
   case kMapFA:
   case kMapFA2:
   case kMapWD:
   case kMapWDSW:
   case kMapFC:
   case kMapF0:
   case kMapWF8:
   case kMapE0:
   case kMapE7:
   case kMap3F:
   case kMap3E:
   case kMap3EX:
   case kMap3EPlus:
   case kMapCV:
   case kMapJANE:
   case kMap0840:
   case kMapUA:
   case kMapUASW:
   case kMap0FA0:
   case kMapFE:
   case kMapGL:
   case VCSC_VIDEO_MAP_BF:
   case VCSC_VIDEO_MAP_DF:
   case VCSC_VIDEO_MAP_EF:
   case VCSC_VIDEO_MAP_X07:
   case VCSC_VIDEO_MAP_SB:
      break;
   case VCSC_VIDEO_MAP_OMNI:
      if (rom_size != 32768u || bank_count != 8u || reset_bank != 7u) return 0;
      break;
   case kMapDPC:
      /* DPC register/data-fetcher semantics remain intentionally outside the
       * concrete pass; static analysis is authoritative for DPC until that
       * coprocessor model is faithful. */
      std::memset(result, 0, sizeof(*result));
      return 0;
   default:
      std::memset(result, 0, sizeof(*result));
      return 0;
   }

   std::memset(result, 0, sizeof(*result));
   std::memset(rom_exec_start, 0, rom_size);
   std::memset(rom_exec_pc, 0, rom_size * sizeof(*rom_exec_pc));
   std::memset(rom_data_read, 0, rom_size);
   std::memset(rom_branch_edges, 0, rom_size);
   std::memset(rom_exec_state, 0, rom_size * sizeof(*rom_exec_state));
   for (unsigned i = 0; i < VCSC_CONCRETE_RIOT_RAM_SIZE; ++i)
      result->ram_source_offset[i] = VCSC_CONCRETE_NO_SOURCE;
   for (unsigned i = 0; i < VCSC_CONCRETE_RIOT_RAM_SIZE * VCSC_CONCRETE_MAX_INSN_BYTES; ++i)
      result->ram_exec_source[i] = VCSC_CONCRETE_NO_SOURCE;

   auto run_one = [&](uint8_t swcha, uint8_t swchb, const uint8_t inpt[6],
                      bool keep_final_cpu, uint8_t swchb_press_mask,
                      unsigned press_at, unsigned release_at, unsigned finish_at,
                      bool pulse_by_vblank, unsigned min_vblank_assertions,
                      unsigned *vblank_assertions_out) -> int {
      std::vector<uint8_t> run_exec(rom_size, 0);
      std::vector<uint16_t> run_pc(rom_size, 0);
      std::vector<uint8_t> run_data(rom_size, 0);
      std::vector<uint8_t> run_branch_edges(rom_size, 0);
      std::vector<vcsc_concrete_rom_state_t> run_state(rom_size);
      vcsc_concrete_result_t run_result{};
      DiscoveryMachine machine(rom, rom_size, mapper, bank_count, reset_bank,
                               superchip != 0, swcha, swchb, inpt,
                               swchb_press_mask, press_at, release_at, finish_at,
                               pulse_by_vblank, min_vblank_assertions, nullptr,
                               run_exec.data(), run_pc.data(), run_data.data(),
                               run_branch_edges.data(),
                               run_state.data(), &run_result);
      if (!machine.run()) return 0;
      if (vblank_assertions_out) *vblank_assertions_out = machine.vblank_assertions();
      merge_run(rom_size, rom_exec_start, rom_exec_pc, rom_data_read, rom_branch_edges,
                rom_exec_state, result, run_exec.data(), run_pc.data(), run_data.data(),
                run_branch_edges.data(), run_state.data(), run_result,
                keep_final_cpu);
      return 1;
   };

   uint8_t neutral_inpt[6] = { 0x80u, 0x80u, 0x80u, 0x80u, 0x80u, 0x80u };

   /* The two momentary console switches have known startup state (released),
    * but the three maintained switches do not.  Semantically exhaust all eight
    * startup combinations of COLOR/BW and the left/right difficulty switches
    * on the first pass.  Bits 3,6,7 are the maintained SWCHB inputs;
    * SELECT/RESET remain released/high and the unused bits remain high.
    *
    * Run all-high first.  If that complete bounded execution never reads
    * SWCHB, the other seven maintained-switch settings are provably
    * execution-equivalent: before the first SWCHB read there is no CPU-visible
    * mechanism by which those bits can affect execution.  Count those seven
    * equivalent scenarios as covered without paying seven redundant emulator
    * runs.  Once SWCHB is observed, run the remaining seven combinations for
    * real.  Baseline convergence is additionally held off until at least ten
    * VBLANK assertion edges have been observed once the program demonstrates
    * that it uses VBLANK; non-VBLANK programs retain the ordinary reachability
    * convergence rule.  This keeps the exhaustive startup-state contract
    * without turning mapper fuzz and bulk corpora into an 8x concrete-execution
    * tax. */
   unsigned baseline_vblank_assertions[8] = { 0u };
   if (!run_one(0xffu, 0xffu, neutral_inpt, true, 0u, 0u, 0u, 0u, false,
                kBaselineVblankAssertions, &baseline_vblank_assertions[0])) return 0;
   if (result->input_read_mask & kInputSWCHB) {
      for (unsigned combo = 1u; combo < 8u; ++combo) {
         uint8_t swchb = 0xffu;
         if (combo & 1u) swchb = static_cast<uint8_t>(swchb & ~(1u << 3));
         if (combo & 2u) swchb = static_cast<uint8_t>(swchb & ~(1u << 6));
         if (combo & 4u) swchb = static_cast<uint8_t>(swchb & ~(1u << 7));
         if (!run_one(0xffu, swchb, neutral_inpt, false, 0u, 0u, 0u, 0u, false,
                      kBaselineVblankAssertions, &baseline_vblank_assertions[combo])) return 0;
      }
   } else {
      result->scenarios_run += 7u;
   }

   /* H1/H2 alternate-input discovery.  Controller inputs remain demand-driven,
    * but console startup switch positions above are exhaustive.  If software
    * actually reads SWCHB, exercise SELECT and RESET independently under every
    * maintained-switch combination.  Video programs use the cartridge's own
    * VBLANK assertion edges as the clock: ten frames released, ten frames held
    * pressed, then ten frames released again.  This gives frame-polling and
    * debounce logic enough time in every phase.  If a baseline never asserts
    * VBLANK, there is no observable frame clock; retain the historical bounded
    * instruction-timed pulse as a non-video fallback rather than forcing that
    * scenario to the hard instruction ceiling. */
   if (result->input_read_mask & kInputSWCHB) {
      for (unsigned combo = 0; combo < 8u; ++combo) {
         uint8_t swchb = 0xffu;
         if (combo & 1u) swchb = static_cast<uint8_t>(swchb & ~(1u << 3));
         if (combo & 2u) swchb = static_cast<uint8_t>(swchb & ~(1u << 6));
         if (combo & 4u) swchb = static_cast<uint8_t>(swchb & ~(1u << 7));
         const bool frame_timed = baseline_vblank_assertions[combo] != 0u;
         const unsigned press_at = frame_timed ? kButtonPhaseVblankAssertions
                                               : kButtonFallbackPressAt;
         const unsigned release_at = frame_timed ? 2u * kButtonPhaseVblankAssertions
                                                 : kButtonFallbackReleaseAt;
         const unsigned finish_at = frame_timed ? 3u * kButtonPhaseVblankAssertions
                                                : kButtonFallbackReleaseAt +
                                                     kConvergenceInstructions;
         if (!run_one(0xffu, swchb, neutral_inpt, false, 1u << 1,
                      press_at, release_at, finish_at, frame_timed, 0u, nullptr)) return 0;
         if (!run_one(0xffu, swchb, neutral_inpt, false, 1u << 0,
                      press_at, release_at, finish_at, frame_timed, 0u, nullptr)) return 0;
      }
   }
   if (result->input_read_mask & kInputSWCHA) {
      for (unsigned bit = 0; bit < 8u; ++bit) {
         uint8_t swcha = (uint8_t)(0xffu & ~(1u << bit));
         if (!run_one(swcha, 0xffu, neutral_inpt, false, 0u, 0u, 0u, 0u, false, 0u, nullptr)) return 0;
      }
   }
   for (unsigned input = 0; input < 6u; ++input) {
      if (!(result->input_read_mask & (kInputINPT0 << input))) continue;
      uint8_t active_inpt[6] = { 0x80u, 0x80u, 0x80u, 0x80u, 0x80u, 0x80u };
      active_inpt[input] = 0x00u;
      if (!run_one(0xffu, 0xffu, active_inpt, false, 0u, 0u, 0u, 0u, false, 0u, nullptr)) return 0;
   }
   return 1;
}


extern "C" int vcsc_concrete_discover_seed(const uint8_t *rom, size_t rom_size,
                                              int mapper, size_t bank_count,
                                              int superchip,
                                              const vcsc_concrete_seed_t *seed,
                                              uint8_t *rom_exec_start,
                                              uint16_t *rom_exec_pc,
                                              uint8_t *rom_data_read,
                                              uint8_t *rom_branch_edges,
                                              vcsc_concrete_rom_state_t *rom_exec_state,
                                              vcsc_concrete_result_t *result)
{
   if (!rom || !seed || !rom_exec_start || !rom_exec_pc || !rom_data_read ||
       !rom_branch_edges || !rom_exec_state || !result ||
       bank_count == 0u || seed->bank >= bank_count) return -1;
   std::vector<uint8_t> run_exec(rom_size, 0);
   std::vector<uint16_t> run_pc(rom_size, 0);
   std::vector<uint8_t> run_data(rom_size, 0);
   std::vector<uint8_t> run_branch_edges(rom_size, 0);
   std::vector<vcsc_concrete_rom_state_t> run_state(rom_size);
   vcsc_concrete_result_t run_result{};
   uint8_t neutral_inpt[6] = { 0x80u, 0x80u, 0x80u, 0x80u, 0x80u, 0x80u };
   DiscoveryMachine machine(rom, rom_size, mapper, bank_count, seed->bank,
                            superchip != 0, 0xffu, 0xffu, neutral_inpt,
                            0u, 0u, 0u, 0u, false, 0u, seed,
                            run_exec.data(), run_pc.data(), run_data.data(),
                            run_branch_edges.data(),
                            run_state.data(), &run_result);
   if (!machine.run()) return -1;
   return static_cast<int>(merge_run(rom_size, rom_exec_start, rom_exec_pc,
                                     rom_data_read, rom_branch_edges, rom_exec_state, result,
                                     run_exec.data(), run_pc.data(), run_data.data(),
                                     run_branch_edges.data(), run_state.data(), run_result,
                                     false));
}
