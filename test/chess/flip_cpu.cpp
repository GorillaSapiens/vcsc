// Production-ROM regression: carry a piece, change viewpoint, do not commit.
#define VCSC_CHESS_ROM_BYTES 16384
#include "machine.hpp"
#include <map>
#include <regex>
#include <string>
#include "navigation_oracle.hpp"
int main(int argc,char**argv){
    if(argc!=3)return 2;
    Machine m;Machine::active=&m;std::ifstream rom(argv[1],std::ios::binary);
    rom.read(reinterpret_cast<char*>(m.rom.data()),m.rom.size());Machine::check(rom.gcount()==16384,"production ROM size");
    std::map<std::string,unsigned> sy;std::ifstream map(argv[2]);std::string line;std::smatch match;
    const std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");
    while(std::getline(map,line))if(std::regex_search(line,match,symbol))sy[match[2]]=std::stoul(match[1],nullptr,16);
    auto state=[&](const char*n)->uint8_t&{return m.riot.at(sy.at(n)-128);};
    mos6502 cpu(Machine::rd,Machine::wr,Machine::tick);cpu.Reset();uint64_t cycles=0;
    auto frames=[&](unsigned count){const unsigned target=m.frames+count;unsigned instructions=0;
        while(m.frames<target){
            Machine::check(++instructions<30000000,"bounded flip witness");m.writes.clear();const auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
            for(auto w:m.writes){
                if(w.first==2)m.clock+=(76-m.clock%76)%76;
                if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};m.timer=true;m.timer_start=m.clock;m.loaded=w.second;m.divisor=d[w.first-0x294];}
                if(w.first==0){const bool next=w.second&2;if(next&&!m.sync)++m.frames;m.sync=next;}
            }
        }
    };
    auto settle=[&](){for(unsigned n=0;n<1000;++n){frames(1);if(!state("refreshing")&&state("ui_dirty")==255&&!(state("ui_game")&28))return;}Machine::check(false,"bounded input settle");};
    auto tap=[&](unsigned bit){m.joystick=uint8_t(255^bit);frames(1);m.joystick=255;frames(16);settle();};
    NavigationOracle navigation;
    auto go=[&](unsigned to){if(state("ui_selected")!=255){const unsigned from=state("ui_selected"),piece=(m.riot[from/2]>>(4*(from&1)))&7;const unsigned bits[]={16,32,64,128,80,144,96,160};for(auto d:navigation.path(from,state("ui_cursor"),to,piece,state("flipped")!=0))tap(bits[d]);return;}while(state("ui_cursor")/8!=to/8)tap(state("ui_cursor")/8>to/8?16:32);while(state("ui_cursor")%8!=to%8)tap(state("ui_cursor")%8>to%8?64:128);};
    auto fire=[&](){m.fire_button=0;frames(1);m.fire_button=255;frames(16);settle();};
    frames(1000);settle();
    m.console_switches&=254;frames(4);m.console_switches|=1;frames(40);settle();
    std::array<uint8_t,32> original{};std::copy_n(m.riot.begin(),32,original.begin());
    go(52);fire();Machine::check(state("ui_selected")==52,"select e2 pawn");go(44);
    Machine::check(state("ui_selected")==52&&state("ui_cursor")==44,"carry pawn without placing");
    Machine::check(std::equal(original.begin(),original.end(),m.riot.begin()),"carrying does not alter logical board");
    m.console_switches^=8;
    for(unsigned n=0;n<40;++n){frames(1);if(state("flipped")==1&&!state("refreshing")&&state("rank")==18)break;}
    Machine::check(state("flipped")==1&&!state("refreshing"),"view flip completes");
    Machine::check(std::equal(original.begin(),original.end(),m.riot.begin()),"flip preserves all pieces in logical board");
    const unsigned banks[]={16,1,17,3,0,5,2,7,4,9,6,11,8,13,10,14,12,15};
    const unsigned base[]={1,118,235,352,469,0,117,234,351},glyph[]={10,72,16,62,24,96,37,102};
    const unsigned pawn[]={0,0,0,24,60,60,24,60,126};
    const unsigned screen=63-52,col=screen%8,rank=screen/8*2;
    for(unsigned row=0;row<9;++row){unsigned bits=pawn[row];if(col%4==1)bits<<=1;else if(col%4==0||col%4==3)bits>>=1;
        const auto actual=m.ram[banks[rank+(row>=4)]][base[row]+glyph[col]];
        if(actual!=(bits&255))std::fprintf(stderr,"source row %u: actual %u expected %u, selected %u game %u glyph %u phase %u\n",row,actual,bits&255,state("ui_selected"),state("ui_game"),state("ui_glyph"),state("startup_phase"));
        Machine::check(actual==(bits&255),"flipped source still displays original pawn");
    }
    std::puts("production carry/flip: logical board and source artwork preserved: ok");
}
