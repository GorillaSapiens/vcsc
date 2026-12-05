// CC0-1.0. Execute the production cached-hover routine against independent gates.
#define VCSC_CHESS_ROM_BYTES 16384
#include "machine.hpp"
#include <map>
#include <regex>
#include <string>

int main(int argc, char **argv) {
   if (argc != 3) return 2;
   Machine m;
   Machine::active = &m;
   std::ifstream rom(argv[1], std::ios::binary);
   rom.read(reinterpret_cast<char *>(m.rom.data()), m.rom.size());
   Machine::check(rom.gcount() == 16384, "cached-hover ROM size");
   std::ifstream map(argv[2]);
   std::map<std::string, unsigned> symbols;
   std::string line;
   std::smatch match;
   unsigned work_bank = 32;
   const std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");
   const std::regex work(R"(BSS\.swapram\.__vcsc_noinit\$\.__vcsc_object\$chess_work\s+logical=\$[0-9A-Fa-f]+ swapram-bank=(\d+) swapram-offset=\$0000)");
   while (std::getline(map, line)) {
      if (std::regex_search(line, match, symbol))
         symbols[match[2]] = std::stoul(match[1], nullptr, 16);
      if (std::regex_search(line, match, work))
         work_bank = std::stoul(match[1]);
   }
   Machine::check(work_bank < 32, "linker-owned work bank");
   m.set_board_address(symbols.at("board"));
   auto state = [&](const char *name) -> uint8_t & {
      return m.riot.at(symbols.at(name) - 128);
   };
   mos6502 cpu(Machine::rd, Machine::wr, Machine::tick);
   uint64_t cycles = 0;
   unsigned checks = 0;
   for (unsigned game = 0; game < 256; game++) {
      for (unsigned view = 0; view < 2; view++) {
         for (unsigned square = 0; square < 64; square++) {
            for (unsigned i = 0; i < 32; i++) m.board_data()[i] = uint8_t(i * 7 + game);
            state("ui_game") = uint8_t(game);
            state("flipped") = uint8_t(view);
            state("ui_cursor") = uint8_t(square);
            state("ui_valid") = 13;
            state("ui_square") = 201;
            state("ai_ply") = 5;
            const uint8_t cached = uint8_t(game * 3 + square * 5);
            m.ram[work_bank][384 + square] = cached;
            m.ram_on = false;
            m.bank = 2;
            m.riot[127] = 0x17;
            m.riot[126] = 0xff;
            cpu.SetS(0xfd);
            cpu.SetPC(uint16_t(symbols.at("ui_rules_cached_hover")));
            for (unsigned step = 0; cpu.GetPC() != 0x1800; step++) {
               Machine::check(step < 1000, "bounded cached-hover call and bank bridge");
               m.writes.clear();
               const auto before = cycles;
               cpu.Run(1, cycles, mos6502::INST_COUNT);
               m.clock += cycles - before;
            }
            // Decode flags independently, not by repeating the source masks.
            const bool reject = bool(game & 1) != bool(view) ||
               bool(game & 2) || bool(game & 8) || bool(game & 16);
            const bool ready = !reject && bool(game & 32) && !(game & 4);
            Machine::check(state("ui_valid") == (reject ? 70 : ready ? cached : 13),
                           "exact rejection/idle/cache value across every flag/view/square");
            Machine::check(state("ui_square") == (ready ? square * 2 : 201) &&
                           state("ai_ply") == (ready ? 6 : 5), "setup only on ready path");
            Machine::check(state("ui_game") == game && state("flipped") == view &&
                           state("ui_cursor") == square, "preserved gameplay inputs");
            for (unsigned i = 0; i < 32; i++)
               Machine::check(m.board_data()[i] == uint8_t(i * 7 + game), "unchanged gameplay board");
            Machine::check(m.bank == 2 && !m.ram_on, "safe caller ROM mapping on return");
            checks++;
         }
      }
   }
   std::printf("cached hover actual-code checks passed: %u\n", checks);
}
