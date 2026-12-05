// CC0-1.0. Independently certify the completed depth used by a scripted native
// capture. Native pixels are still predicted by the host rules/search oracle.
#define VCSC_CHESS_ROM_BYTES 16384
#include "machine.hpp"
#include <map>
#include <regex>
#include <string>
#include "rules_oracle.hpp"
#include "search_oracle.hpp"
int main(int argc,char**argv){
    if(argc!=4)return 2;
    Machine m;Machine::active=&m;std::ifstream rom(argv[1],std::ios::binary);
    rom.read(reinterpret_cast<char*>(m.rom.data()),m.rom.size());Machine::check(rom.gcount()==16384,"native reference ROM size");
    std::map<std::string,unsigned> sy;std::ifstream map(argv[2]);std::string line;std::smatch match;
    const std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");
    while(std::getline(map,line))if(std::regex_search(line,match,symbol))sy[match[2]]=std::stoul(match[1],nullptr,16);
    auto state=[&](const char*n){return m.riot.at(sy.at(n)-128);};
    m.set_board_address(sy.at("board"));
    m.console_switches=std::atoi(argv[3])?247:255;
    mos6502 cpu(Machine::rd,Machine::wr,Machine::tick);cpu.Reset();uint64_t cycles=0;
    RulesBoard root{};bool started=false,black=false;unsigned rights=0,ep=255;SearchMove previous{64,64};
    for(unsigned long instructions=0;m.frames<25000;++instructions){
        Machine::check(instructions<150000000,"bounded native search reference");
        if(!started&&m.bank==4&&!m.ram_on&&cpu.GetPC()==sy.at("ui_search_begin")){
            for(unsigned at=0;at<64;++at)root[at]=uint8_t((m.board_data()[at/2]>>(4*(at&1)))&15);
            black=state("ui_game")&1;rights=state("ui_joy")&15;ep=state("ui_ep");started=true;
            previous={m.ram[9][46+unsigned(black)*2],m.ram[9][47+unsigned(black)*2]};
        }
        m.writes.clear();const auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
        for(const auto&w:m.writes){
            if(w.first==2)m.clock+=(76-m.clock%76)%76;
            if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};m.timer=true;m.timer_start=m.clock;m.loaded=w.second;m.divisor=d[w.first-0x294];}
            if(w.first==0){const bool next=w.second&2;if(next&&!m.sync){
                ++m.frames;
                if(started&&!(state("ui_game")&28)&&bool(state("ui_game")&1)!=black){
                    const unsigned depth=m.ram[9][471];SearchMove expected{64,64};
                    if(depth)expected=search_best(root,black,rights,ep,depth,previous);
                    else for(unsigned index=0;index<64&&expected.first==64;++index)for(unsigned to=0;to<64&&expected.first==64;++to){const unsigned from=index^(black?6:57);if(rules_legal(root,from,to,black,rights,ep))expected={from,to};}
                    Machine::check(expected==SearchMove{state("ui_last")&63,state("ui_last_to")},"native capture search agrees with independent completed-depth minimax");
                    std::printf("%u\n",depth);return 0;
                }
            }m.sync=next;}
        }
    }
    Machine::check(false,"native fixture completes a computer turn");
}
