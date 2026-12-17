/* CC0-1.0. Conservative fixed-resident tail-chain abstract interpretation.
   Included after the pre-placement relocation helpers in vcsc_ld.c. */
typedef struct {
   unsigned int low, high;
} resident_tail_byte_t;

typedef struct {
   const object_layout_t *object;
   uint16_t offset;
   resident_tail_byte_t value;
} resident_tail_cell_t;

typedef struct {
   resident_tail_byte_t a, x, y;
   int carry, mapping, followed_tail, must_restore_mapping;
   size_t count;
   resident_tail_cell_t cells[16];
} resident_tail_state_t;

/* The caller-dependent proof starts at its entry and permits no jumps. A
   null caller instead proves a chain independently from the callee entry. */
typedef struct {
   const object_layout_t *caller, *callee;
   unsigned int call_pc;
} resident_local_tail_t;

static resident_tail_byte_t resident_tail_unknown(void)
{
   resident_tail_byte_t value = { 0, 255 };
   return value;
}

static resident_tail_byte_t resident_tail_memory(const resident_tail_state_t *state,
                                                const object_layout_t *object,
                                                uint16_t offset)
{
   size_t i;
   for (i = 0; i < state->count; ++i)
      if (state->cells[i].object == object && state->cells[i].offset == offset)
         return state->cells[i].value;
   return resident_tail_unknown();
}

static int resident_tail_store(resident_tail_state_t *state,
                               const object_layout_t *object, uint16_t offset,
                               resident_tail_byte_t value)
{
   size_t i;
   for (i = 0; i < state->count; ++i)
      if (state->cells[i].object == object && state->cells[i].offset == offset) break;
   if (i == sizeof(state->cells) / sizeof(state->cells[0])) return 0;
   if (i == state->count) state->count++;
   state->cells[i].object = object;
   state->cells[i].offset = offset;
   state->cells[i].value = value;
   return 1;
}

/* Match the ordinary BSS/ZP allocation in layout_objects. Activation storage
   has different rules and is not needed by the local proof. */
static const memory_region_t *resident_local_tail_ram(const linker_config_t *cfg,
                                                     const object_layout_t *lay)
{
   char suffix_buf[MAX_NAME];
   const char *suffix, *region;
   const memory_region_t *mem;
   if (!lay || strstr(lay->name, ACTIVATION_SEGMENT_MARKER)) return NULL;
   suffix = segment_name_suffix(lay->name, suffix_buf, sizeof(suffix_buf));
   if (lay->segid == O26_SEG_BSS) {
      region = suffix && segment_name_matches_prefix(lay->name, "BSS") ? suffix :
         rule_run_region_name(find_segment_rule(cfg, "BSS"));
   } else if (lay->segid == O26_SEG_ZP) {
      region = suffix && (segment_name_matches_prefix(lay->name, "ZEROPAGE") ||
                          segment_name_matches_prefix(lay->name, "ZP") ||
                          segment_name_matches_prefix(lay->name, "ZERO")) ? suffix :
         rule_run_region_name(find_segment_rule(cfg, "ZEROPAGE"));
   } else return NULL;
   mem = region ? find_memory(cfg, region) : NULL;
   return mem && !mem->swapram && !mem->has_write_start ? mem : NULL;
}

/* Ordinary objects allocated by one RAM cursor cannot overlap. Do not use
   that fact for alternate regions, port aliases, or reusable allocations. */
static int resident_tail_distinct_cells(const linker_config_t *cfg,
                                        const object_layout_t *a, const object_layout_t *b)
{
   const memory_region_t *mem;
   if (!a || !b || a == b || a->phase_overlay_eligible || b->phase_overlay_eligible) return 0;
   mem = resident_local_tail_ram(cfg, a);
   return mem && mem == resident_local_tail_ram(cfg, b);
}

static object_file_t *resident_tail_owner(input_set_t *in, const object_layout_t *layout)
{
   size_t i, j;
   for (i = 0; i < in->object_count; ++i)
      for (j = 0; j < in->objects[i].layout_count; ++j)
         if (&in->objects[i].layouts[j] == layout) return &in->objects[i];
   return NULL;
}

static object_layout_t *resident_tail_operand(input_set_t *in, object_file_t *obj,
                                             const reloc_t *rel, uint16_t word,
                                             uint16_t *delta)
{
   object_layout_t *target = NULL;
   uint16_t value = word;
   if (rel->segid == O26_SEG_UNDEF) {
      const symbol_t *symbol = NULL;
      if (rel->undef_index >= obj->undef_count) return NULL;
      target = read_hazard_export_layout(in, obj->undefs[rel->undef_index], &symbol);
      if (!target || !symbol) return NULL;
      value = (uint16_t)(symbol->value + word);
   }
   else if (rel->has_layout_index) {
      if (rel->layout_index >= obj->layout_count) return NULL;
      target = &obj->layouts[rel->layout_index];
   }
   else if (rel->segid != O26_SEG_ABS) {
      const object_layout_t *found = find_layout_for_value(obj, rel->segid, word);
      if (found) target = &obj->layouts[(size_t)(found - obj->layouts)];
   }
   if (target) *delta = (uint16_t)(value - target->packed_base);
   return target;
}

static int resident_tail_boundary(const object_layout_t *layout,
                                  const o26_segment_t *image, unsigned int pc)
{
   unsigned int at = 0;
   if (pc >= layout->size || (uint32_t)layout->image_base + layout->size > image->length) return 0;
   while (at < pc) {
      uint8_t op = image->data[layout->image_base + at];
      if (nmos6502_is_kil(op)) return 0;
      at += nmos6502_instruction_size(op);
   }
   return at == pc;
}

/* No JSR, stack operations, indirect control transfer, raw stack addresses or
   unknown writes. Ordinary symbolic object reads keep their existing object
   access contract. An indirect read additionally needs a locally established
   high-byte range excluding the CPU stack and wraparound. */
static int resident_tail_walk(const linker_config_t *cfg, input_set_t *in,
                              object_file_t *obj, const object_layout_t *layout,
                              unsigned int pc, const cartridge_bank_t *source_bank,
                              resident_tail_state_t state, int depth, int *budget,
                              const resident_local_tail_t *local)
{
   const o26_segment_t *image = object_image_segment(obj, layout->image_segid);
   const reloc_t *rel = NULL;
   object_layout_t *operand_object = NULL;
   const memory_region_t *memory = NULL;
   resident_tail_byte_t value = resident_tail_unknown();
   uint16_t operand_delta = 0;
   unsigned int at, size, word = 0;
   uint8_t op;
   size_t i;
   int immediate, write;
   if (!image || depth >= 128 || --*budget < 0 ||
       !c26_bank_directly_visible(cfg, NULL, bank_placement_layout_bank(cfg, layout)) ||
       find_replica_group_by_layout(in, obj, (uint16_t)(layout - obj->layouts), NULL) ||
       !resident_tail_boundary(layout, image, pc)) return 0;
   at = layout->image_base + pc;
   op = image->data[at];
   size = nmos6502_instruction_size(op);
   if (pc + size > layout->size) return 0;
   for (i = 0; i < image->reloc_count; ++i)
      if (image->relocs[i].offset == at + 1u) {
         if (rel) return 0;
         rel = &image->relocs[i];
      }
   if (size > 1) word = image->data[at + 1];
   if (size > 2) word |= image->data[at + 2] << 8;
   if (rel) {
      operand_object = resident_tail_operand(in, obj, rel,
         replica_reloc_word(image, rel), &operand_delta);
      memory = local ? resident_local_tail_ram(cfg, operand_object) :
         (operand_object ? bank_placement_layout_memory(cfg, operand_object) : NULL);
   }
   if (local && op == 0x20) {
      if (layout != local->caller || pc != local->call_pc ||
          operand_object != local->callee || operand_delta) return 0;
      return resident_tail_walk(cfg, in, obj, local->callee, 0, source_bank,
                                state, depth + 1, budget, local);
   }
   if (op == 0x60) {
       if (!local || state.must_restore_mapping) return state.mapping;
      return local->caller ? layout == local->callee : state.followed_tail;
   }
   if (op == 0x4c || nmos6502_is_branch(op)) {
      object_file_t *next_obj = obj;
      const object_layout_t *next_layout = layout;
      int next_pc;
      if (local && op == 0x4c) {
         /* A caller-independent proof never consumes caller pointer facts.
            Each jump must be a whole-function tail in
            the same resident window, with no interior-entry assumptions. */
         if (local->caller || op != 0x4c || !rel ||
             (rel->type & ~O26_RTYPE_LAYOUT) != (O26_RTYPE_WORD | O26_RTYPE_CONTROL_JMP) ||
             !operand_object || operand_object == layout || operand_delta ||
             pc + 4u != layout->size || image->data[at + 3u] != 0x60 ||
             bank_placement_layout_bank(cfg, operand_object) != source_bank ||
             resident_tail_owner(in, operand_object) != obj) return 0;
         state.followed_tail = 1;
      }
      if (rel) {
         if (!operand_object) return 0;
         next_layout = operand_object;
         next_obj = resident_tail_owner(in, next_layout);
         next_pc = operand_delta;
      }
      else {
         if (op == 0x4c) return 0;
         next_pc = (int)pc + 2 + (int8_t)word;
         for (i = 0; i < obj->branch_count; ++i) {
            const branch_t *branch = &obj->branches[i];
            if (branch->segid == layout->segid && branch->source == layout->packed_base + pc) {
               const object_layout_t *destination = find_layout_for_value(obj, branch->segid, branch->target);
               if (!destination || branch->opcode != op) return 0;
               next_layout = destination;
               next_pc = branch->target - destination->packed_base;
               break;
            }
         }
      }
      if (local && op != 0x4c &&
          ((local->caller && layout == local->caller) || next_layout != layout || next_pc <= (int)pc))
         return 0;
      if (!next_obj || next_pc < 0 ||
          !resident_tail_walk(cfg, in, next_obj, next_layout, (unsigned int)next_pc,
             source_bank, state, depth + 1, budget, local)) return 0;
      if (op == 0x4c) return 1;
      return resident_tail_walk(cfg, in, obj, layout, pc + size,
         source_bank, state, depth + 1, budget, local);
   }
   immediate = nmos6502_addr_mode[op] == NMOS_IMM;
   write = op == 0x85 || op == 0x8d || op == 0x86 || op == 0x8e || op == 0x84 || op == 0x8c;
   if (!immediate && rel &&
       (rel->type & (O26_RTYPE_LOW | O26_RTYPE_HIGH | O26_RTYPE_WORD)) !=
          (size == 2 ? O26_RTYPE_LOW : O26_RTYPE_WORD)) return 0;
   if (immediate) {
      /* Relocated immediates are addresses/parts, never the object's contents. */
      if (!rel) value.low = value.high = word;
      else if ((rel->type & ~O26_RTYPE_LAYOUT) ==
                  (O26_RTYPE_SWAPRAM_READ_ADDR | O26_RTYPE_AUX | O26_RTYPE_INDIRECT_JMP) &&
               operand_object && operand_object->segid == O26_SEG_BSS &&
               operand_delta < operand_object->size) {
         /* A mapped read pointer has a bounded CPU high byte before placement.
            The object cannot cross a logical RAM bank and the linker checks
            the complete CPU window when it accepts mapper metadata. */
         const memory_region_t *ram = startup_simple_layout_run_memory(cfg, operand_object);
         if (ram && ram->swapram && ram->has_swapram_windows &&
             operand_object->size <= ram->bank_size) {
            uint32_t first = (uint32_t)ram->swapram_read_window + operand_delta;
            uint32_t last = first + ram->bank_size - operand_object->size;
            value.low = first >> 8;
            value.high = last >> 8;
         }
      }
   }
   else if (operand_object && memory && memory->start >= 0x80 &&
            (uint32_t)memory->start + memory->size <= 0x100 &&
            operand_delta < operand_object->size) {
      value = resident_tail_memory(&state, operand_object, operand_delta);
      if (nmos6502_addr_mode[op] == NMOS_INDY) {
         resident_tail_byte_t high = resident_tail_memory(&state, operand_object, operand_delta + 1u);
         if (operand_delta + 1u >= operand_object->size || high.low < 2 || high.high > 254) return 0;
         if (local) {
            resident_tail_byte_t low = value;
            /* Both the effective read and the pre-carry bus read must stay
               in cartridge space, outside all mirrors of the RIOT stack. */
            if (high.low < 0x10 || 256u * high.high + low.high + state.y.high >= 0x2000u) return 0;
         }
         value = resident_tail_unknown();
      }
      else if (nmos6502_addr_mode[op] != NMOS_ZP && nmos6502_addr_mode[op] != NMOS_ABS) {
         if (local) return 0;
         value = resident_tail_unknown();
      }
   }
   else if (size > 1 && !immediate && !write) return 0;
   if (write) {
      resident_tail_byte_t stored = (op == 0x86 || op == 0x8e) ? state.x :
         (op == 0x84 || op == 0x8c) ? state.y : state.a;
      if (!rel && word == 0x3e && (c26_topology_is_3e(cfg) || c26_topology_is_3ex(cfg)))
         state.mapping = 0;
      else if (!rel && word == 0x3f) {
         state.mapping = source_bank->has_bankcall_descriptor &&
            source_bank->bankcall_descriptor != 0xff && stored.low == stored.high &&
            stored.low == source_bank->bankcall_descriptor;
      }
      else {
         if (local) {
            /* Distinct symbols can alias a shared workspace. Keep a fact
               only when the ordinary allocation rules exclude that alias. */
            size_t keep = 0;
            for (i = 0; i < state.count; ++i)
               if (state.cells[i].object == operand_object ||
                   resident_tail_distinct_cells(cfg, state.cells[i].object, operand_object))
                  state.cells[keep++] = state.cells[i];
            state.count = keep;
         }
         if (!operand_object || !memory || memory->start < 0x80 ||
             (uint32_t)memory->start + memory->size > 0x100 ||
             operand_delta >= operand_object->size ||
             !resident_tail_store(&state, operand_object, operand_delta, stored)) return 0;
      }
   }
   else switch (op) {
      case 0xa9: case 0xa5: case 0xad: case 0xb5: case 0xbd: case 0xb9: case 0xb1:
         state.a = value;
         break;
      case 0xa2: case 0xa6: case 0xae: state.x = value; break;
       case 0xa0: case 0xa4: case 0xac: state.y = value; break;
       case 0xc8:
          if (!local) return 0;
          if (state.y.low == 255) state.y.low = state.y.high = 0;
          else if (state.y.high == 255) state.y = resident_tail_unknown();
          else { state.y.low++; state.y.high++; }
          break;
      case 0xaa: state.x = state.a; break;
      case 0xa8: state.y = state.a; break;
      case 0x8a: state.a = state.x; break;
      case 0x98: state.a = state.y; break;
      case 0x18: state.carry = 0; break;
      case 0x38: state.carry = 1; break;
      case 0x4a:
         state.carry = state.a.low == state.a.high ? (int)(state.a.low & 1u) : -1;
         state.a.low >>= 1;
         state.a.high >>= 1;
         break;
       case 0x69: {
          const unsigned int carry_hi = state.carry == 0 ? 0 : 1;
          const unsigned int carry_lo = state.carry > 0 ? 1 : 0;
          /* Within one valid decimal decade, and with no low-digit carry,
             binary and decimal mode agree even when the incoming C is unknown. */
          const int decimal_neutral = state.a.high <= 9 && (value.low >> 4) == (value.high >> 4) &&
             (value.high >> 4) <= 9 && state.a.high + (value.high & 15) + carry_hi <= 9;
          if (local && !decimal_neutral) return 0;
          if ((!decimal_neutral && state.carry < 0) || state.a.high + value.high + carry_hi > 255)
             state.a = resident_tail_unknown();
          else {
             state.a.low += value.low + carry_lo;
             state.a.high += value.high + carry_hi;
          }
          state.carry = -1;
          break;
       }
      case 0x29:
         if (state.a.low == state.a.high && value.low == value.high)
            state.a.low = state.a.high = state.a.low & value.low;
         else {
            state.a.low = 0;
            state.a.high = value.high;
         }
         break;
       case 0x09: case 0x49: state.a = resident_tail_unknown(); break;
       case 0x0a: case 0x2a: case 0x6a:
         state.a = resident_tail_unknown();
         state.carry = -1;
         break;
      case 0xc9: case 0xc5: case 0xcd: state.carry = -1; break;
      case 0x24: case 0x2c: case 0xea: break;
      default: return 0;
   }
   return resident_tail_walk(cfg, in, obj, layout, pc + size,
      source_bank, state, depth + 1, budget, local);
}

static int resident_checked_tail(const linker_config_t *cfg, input_set_t *in,
                                  object_file_t *obj, const object_layout_t *target,
                                  const cartridge_bank_t *source_bank, uint16_t delta)
{
   resident_tail_state_t state;
   int budget = 256;
   if (!source_bank || delta ||
       !(c26_topology_is_3f(cfg) || c26_topology_is_3e(cfg) || c26_topology_is_3ex(cfg))) return 0;
   memset(&state, 0, sizeof(state));
   state.a = state.x = state.y = resident_tail_unknown();
   state.carry = -1;
   state.mapping = 1;
   return resident_tail_walk(cfg, in, obj, target, 0, source_bank, state, 0, &budget, NULL);
}

/* Prove the fixed body from an independently established incoming Y, while
   still demanding the stricter local pointer/alias checks on every path. */
static int resident_checked_y_restore(const linker_config_t *cfg, input_set_t *in,
                                      object_file_t *obj, const object_layout_t *target,
                                      const cartridge_bank_t *source_bank, uint8_t y)
{
   resident_tail_state_t state = {0};
   const resident_local_tail_t local = {NULL, target, 0};
   int budget = 256;
   state.a = state.x = resident_tail_unknown();
   state.y.low = state.y.high = y;
   state.carry = -1;
   state.mapping = state.must_restore_mapping = 1;
   return resident_tail_walk(cfg, in, obj, target, 0, source_bank, state, 0, &budget, &local);
}

static int resident_checked_local_tail(const linker_config_t *cfg, input_set_t *in,
                                        object_file_t *obj, const resident_local_tail_t *local,
                                        const cartridge_bank_t *bank)
{
   resident_tail_state_t state;
   int budget = 256;
   memset(&state, 0, sizeof(state));
   state.a = state.x = state.y = resident_tail_unknown();
   state.carry = -1;
   return resident_tail_walk(cfg, in, obj, local->caller, 0, bank, state, 0, &budget, local);
}

/* A fully resident chain that establishes all its own memory facts may be
   tail-entered after an opaque caller prefix. Ordinary single-routine proofs
   keep their previous caller-side restrictions. */
static int resident_checked_local_chain(const linker_config_t *cfg, input_set_t *in,
                                        object_file_t *obj, const object_layout_t *target,
                                        const cartridge_bank_t *bank)
{
   resident_tail_state_t state = {0};
   const resident_local_tail_t local = { NULL, target, 0 };
   int budget = 256;
   state.a = state.x = state.y = resident_tail_unknown();
   state.carry = -1;
   return resident_tail_walk(cfg, in, obj, target, 0, bank, state, 0, &budget, &local);
}
