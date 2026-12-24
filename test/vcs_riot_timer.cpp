#include <cstdio>
#include <cstdlib>
#include <initializer_list>

#include "mos6502.h"
#include "riot_timer.h"

namespace {
void check(bool pass, const char *message) {
   if (!pass) {
      std::fprintf(stderr, "RIOT timer: %s\n", message);
      std::exit(1);
   }
}

uint8_t memory[65536];
mos6502 *running_cpu;
unsigned operand_cycle;

uint8_t read_bus(uint16_t address) {
   if (address == 0x0284) operand_cycle = running_cpu->GetOperandReadCycle();
   return memory[address];
}

void write_bus(uint16_t address, uint8_t value) { memory[address] = value; }
}

int main() {
   constexpr unsigned start = 100;
   for (unsigned divider : {1u, 8u, 64u, 1024u}) {
      RiotTimer timer;
      timer.load(start, divider, 2);
      check(timer.read(start) == 2, "loaded value on the write cycle");
      check(timer.read(start + 1) == 1, "first decrement one cycle after load");
      check(timer.read(start + divider) == 1, "first interval lasts a full divider");
      check(timer.read(start + divider + 1) == 0, "second decrement");
      const unsigned wrap = start + 2 * divider + 1;
      check(timer.read(wrap - 1) == 0 && !timer.interrupt(wrap - 1), "last zero cycle");
      check(timer.read(wrap) == 0xff && timer.interrupt(wrap), "underflow and coincident INTIM read");
      check(timer.interrupt(wrap + 2), "TIMINT read does not clear the timer flag");
      check(timer.read(wrap + 2) == 0xfd && !timer.interrupt(wrap + 2), "single-cycle countdown and flag clear");
      const unsigned resume = wrap + ((2 / divider) + 1) * divider;
      check(timer.read(resume - 1) == 0xfd && timer.read(resume) == 0xfc, "prescaled countdown resumes after INTIM read");

      timer.load(resume + 10, divider, 0);
      check(!timer.interrupt(resume + 10) && timer.read(resume + 10) == 0, "zero preload clears the timer flag");
      check(timer.interrupt(resume + 11) && timer.read(resume + 11) == 0xff, "zero preload underflows on the next cycle");
   }

   const uint8_t program[] = {0xa2, 0xff,        // LDX #$ff
                             0xad, 0x84, 0x02, // LDA $0284
                             0xbd, 0x85, 0x01, // LDA $0185,X (page crossing)
                             0xee, 0x84, 0x02};// INC $0284 (read two cycles before write)
   memory[0xfffd] = 0xf0;
   for (unsigned i = 0; i < sizeof(program); ++i) memory[0xf000 + i] = program[i];
   mos6502 cpu(read_bus, write_bus);
   running_cpu = &cpu;
   cpu.Reset();
   uint64_t cycles = 0;
   cpu.Run(1, cycles, mos6502::INST_COUNT);
   for (unsigned expected : {4u, 5u, 4u}) {
      operand_cycle = 0;
      cpu.Run(1, cycles, mos6502::INST_COUNT);
      check(operand_cycle == expected, "data operand offset from instruction start");
   }
   std::puts("RIOT timer ok");
}
