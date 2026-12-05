// CC0-1.0. Independent truth table for cached native-fixture controls.
#define VCSC_CHESS_ROM_BYTES 16384
#include "machine.hpp"
#include <algorithm>
#include <map>
#include <regex>
#include <string>

int main(int argc,char**argv){
    if(argc!=4)return 2;
    Machine m;Machine::active=&m;
    std::ifstream rom(argv[1],std::ios::binary);
    rom.read(reinterpret_cast<char*>(m.rom.data()),m.rom.size());
    Machine::check(rom.gcount()==16384,"script fixture retains 16K cartridge");
    std::map<std::string,unsigned> sy;std::ifstream map(argv[2]);std::string line;std::smatch match;
    const std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");
    while(std::getline(map,line))if(std::regex_search(line,match,symbol))sy[match[2]]=std::stoul(match[1],nullptr,16);
    auto state=[&](const char*n)->uint8_t&{return m.riot.at(sy.at(n)-128);};
    m.set_board_address(sy.at("board"));
    const std::string mode=argv[3];const bool special=mode=="special",game=mode=="game";
    const bool promotion=mode.size()==11&&mode.substr(0,10)=="promotion-"&&mode[10]>='1'&&mode[10]<='4';
    const unsigned choice=promotion?unsigned(mode[10]-'0'):0;
    Machine::check(special||game||mode=="manual"||promotion,"known script fixture mode");
    const unsigned clock_index=sy.at(promotion?"offset":"ui_script_clock")-128;
    mos6502 cpu(Machine::rd,Machine::wr,Machine::tick);uint64_t cycles=0;unsigned checked=0;
    for(unsigned flags=0;flags<256;++flags)for(unsigned clock=0;clock<256;++clock){
        for(unsigned i=0;i<32;++i)m.board_data()[i]=uint8_t(i*7+3);
        state("ui_game")=uint8_t(flags);m.riot[clock_index]=uint8_t(clock);state("requested_view")=0xa5;
        if(promotion)m.riot[clock_index+1]=uint8_t(flags);
        const auto before=m.riot;
        const unsigned initial=promotion?flags*256+clock:clock;
        const bool advance=promotion?initial<300:clock<250&&(!game||((flags&32)&&!(flags&28)));
        const unsigned next=initial+unsigned(advance);
        unsigned expected=special?1:255;
        if(special){if(next==40)expected=0;}
        else if(promotion){
            for(unsigned step=0;step+1<choice;++step)if(next==60+40*step)expected=239;
        }else{
            if(next==12||next==30||next==48)expected=223;
            if(next==148)expected=239;
            if(next==66||next==230)expected&=254;
        }
        m.drawing=false;m.ram_on=false;m.bank=0;
        m.riot[127]=0x17;m.riot[126]=0xff;cpu.SetS(0xfd);
        unsigned stack_low=0xfd;
        cpu.SetPC(uint16_t(sy.at(special?"ui_special_input":promotion?"ui_promotion_input":"ui_script_input")));
        for(unsigned n=0;cpu.GetPC()!=0x1800;++n){
            Machine::check(n<200,"bounded cached-input setup");m.writes.clear();const auto old=cycles;
            cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-old;
            stack_low=std::min(stack_low,unsigned(cpu.GetS()));
            Machine::check(m.writes.empty(),"input setup never touches TIA, timers or RAM mapper");
        }
        const unsigned actual=m.riot[clock_index]+(promotion?unsigned(m.riot[clock_index+1])*256:0);
        Machine::check(actual==next,"exact saturating clock and original turn gating");
        Machine::check(state("requested_view")==expected,"exact joystick nibble and active-low Fire pulse");
        Machine::check(stack_low>=0xea,"scripted controls fit the production 21-byte hardware-stack reservation");
        for(unsigned i=0;i<((stack_low+1)&127);++i)if(i!=clock_index&&!(promotion&&i==clock_index+1)&&i!=sy.at("requested_view")-128)
        {
            if(m.riot[i]!=before[i])std::fprintf(stderr,"script changed $%02x: %02x -> %02x flags%u clock%u\n",i+128,before[i],m.riot[i],flags,clock);
            Machine::check(m.riot[i]==before[i],"script preserves board, history and suspended scratch");
        }
        ++checked;
    }
    std::printf("Fixture controls: %s, %u state combinations, exact inputs and preserved scratch: ok\n",mode.c_str(),checked);
}
