// Relocate actual compiled helper bodies through every possible page offset.
#include "mos6502.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

namespace {
std::array<uint8_t, 65536> memory{};
bool wsync = false;
bool invalid_write = false;

uint8_t read_bus(uint16_t address) {
   return memory[address];
}

void write_bus(uint16_t address, uint8_t value) {
   if (address == 2) {
      wsync = true;
      if (value != 0) invalid_write = true;
   }
   else if (address >= 0x80 && address < 0x100) memory[address] = value;
   else invalid_write = true;
}

unsigned instruction_size(uint8_t opcode) {
   switch (opcode) {
      case 0x60: case 0x88: case 0x98: case 0xa8: case 0xea: return 1;
      case 0x24: case 0x85: case 0xa4: case 0xa5: case 0xa9:
      case 0xc6: case 0xd0: case 0xf0: case 0xa0: return 2;
      case 0x4c: case 0xad: case 0x8d: return 3;
      default: return 0;
   }
}
}

int main(int argc, char **argv) {
   if (argc != 9) return 2;
   std::ifstream file(argv[1], std::ios::binary);
   const std::vector<uint8_t> rom((std::istreambuf_iterator<char>(file)), {});
   if (rom.size() != 4096) return 2;
   const auto count_address = static_cast<uint16_t>(std::strtoul(argv[2], nullptr, 0));
   unsigned cases = 0;
   for (unsigned helper = 0; helper < 3; ++helper) {
      const unsigned original = std::strtoul(argv[3 + 2 * helper], nullptr, 0);
      const unsigned size = std::strtoul(argv[4 + 2 * helper], nullptr, 0);
      if (original < 0xf000 || original + size > 0x10000 || !size) return 2;
      for (unsigned offset = 0; offset < 256; ++offset) {
         const unsigned base = 0x4000 + offset;
         for (unsigned i = 0; i < size;) {
            const uint8_t opcode = rom[original - 0xf000 + i];
            const unsigned length = instruction_size(opcode);
            if (!length || i + length > size) return 2;
            for (unsigned j = 0; j < length; ++j)
               memory[base + i + j] = rom[original - 0xf000 + i + j];
            if (opcode == 0x4c) {
               const unsigned target = memory[base + i + 1] | (memory[base + i + 2] << 8);
               if (target < original || target >= original + size) return 2;
               const unsigned relocated = base + target - original;
               memory[base + i + 1] = static_cast<uint8_t>(relocated);
               memory[base + i + 2] = static_cast<uint8_t>(relocated >> 8);
            }
            i += length;
         }
         for (unsigned count = 0; count < 256; ++count) {
            memory[count_address] = static_cast<uint8_t>(count);
            wsync = invalid_write = false;
            mos6502 cpu(read_bus, write_bus);
            cpu.Reset();
            cpu.SetPC(static_cast<uint16_t>(base));
            cpu.SetA(0xa5);
            cpu.SetX(0x5a);
            cpu.SetY(0x3c);
            uint64_t cycles = 0, wall_cycles = 0, last_boundary = 0;
            unsigned boundaries = 0;
            bool returned = false;
            for (unsigned instruction = 0; instruction < 10000; ++instruction) {
               const unsigned pc = cpu.GetPC();
               if (pc < base || pc >= base + size) break;
               if (memory[pc] == 0x60) {
                  returned = true;
                  break;
               }
               const uint64_t before = cycles;
               cpu.Run(1, cycles, mos6502::INST_COUNT);
               wall_cycles += cycles - before;
               if (wsync) {
                  // Four argument-copy instructions (12 cycles), then the
                  // historical ten-cycle path to the first boundary store.
                  if (!boundaries && wall_cycles != 22) invalid_write = true;
                  wall_cycles += 76 - wall_cycles % 76;
                  if (boundaries && wall_cycles - last_boundary != 76) invalid_write = true;
                  last_boundary = wall_cycles;
                  ++boundaries;
                  wsync = false;
               }
            }
            // With no WSYNC the historical zero-count path may pay a taken
            // branch page-cross cycle. Its wrapper contributes 12 cycles.
            const uint64_t phase = count ? wall_cycles - last_boundary : wall_cycles;
            if (!returned || invalid_write || boundaries != count ||
                (count ? phase != 35u : (phase != 39u && phase != 40u)) ||
                memory[count_address] != count ||
                cpu.GetA() != 0 || cpu.GetY() != 0 || cpu.GetX() != 0x5a) {
               std::fprintf(stderr, "visible tail helper=%u offset=%u count=%u: returned=%d WSYNC=%u phase=%llu A=%02x X=%02x Y=%02x invalid=%d\n",
                  helper, offset, count, returned, boundaries, static_cast<unsigned long long>(phase),
                  cpu.GetA(), cpu.GetX(), cpu.GetY(), invalid_write);
               return 1;
            }
            ++cases;
         }
      }
   }
   std::printf("visible tail phase checks passed: %u\n", cases);
}
