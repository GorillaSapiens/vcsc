// CC0-1.0. Independent real-input, persistent level-corner witness.
#define VCSC_CHESS_ROM_BYTES 16384
#include "machine.hpp"
#include <map>
#include <regex>
#include <string>

int main(int argc,char**argv){
    if(argc!=4)return 2;
    Machine m;Machine::active=&m;std::ifstream rom(argv[1],std::ios::binary);
    rom.read(reinterpret_cast<char*>(m.rom.data()),m.rom.size());Machine::check(rom.gcount()==16384,"level ROM size");
    std::map<std::string,unsigned> sy;std::ifstream map(argv[2]);std::string line;std::smatch match;
    const std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");
    while(std::getline(map,line))if(std::regex_search(line,match,symbol))sy[match[2]]=std::stoul(match[1],nullptr,16);
    auto state=[&](const char*n)->uint8_t&{return m.riot.at(sy.at(n)-128);};
    m.set_board_address(sy.at("board"));
    m.console_switches=std::atoi(argv[3])?247:255;
    mos6502 cpu(Machine::rd,Machine::wr,Machine::tick);cpu.Reset();uint64_t cycles=0,last=0;
    unsigned stores=0;bool checking=false,solid_frame=false;
    auto frames=[&](unsigned n){unsigned target=m.frames+n,instructions=0;
        while(m.frames<target){
            Machine::check(++instructions<30000000,"bounded level frames");
            if(checking){
                Machine::check(!state("refreshing"),"level never enters PLEASE WAIT refresh");
                if(state("ui_notice")&&(cpu.GetPC()&8191)==sy.at("ui_store")){
                    Machine::check(state("rank")==16&&state("slot")==8,"only the lower-left corner is patched");++stores;
                }
            }
            m.writes.clear();const auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
            for(const auto&w:m.writes){
                if(w.first==2)m.clock+=(76-m.clock%76)%76;
                 if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};m.timer=true;m.timer_start=m.clock;m.loaded=w.second;m.divisor=d[w.first-0x294];}
                 if(w.first==1&&!(w.second&2))solid_frame=(state("ui_game")&68)==4;
                if(w.first==0){const bool next=w.second&2;if(next&&!m.sync){
                    // Native captures require 262 lines in both paths; this
                    // instruction timer adds one extra line per visible quantum.
                    if(checking)Machine::check(m.clock-last==(solid_frame?266:264)*76,"stable CPU level board/thinking frames");
                    last=m.clock;++m.frames;
                }m.sync=next;}
            }
        }
    };
    const unsigned rows[][5]={{15,9,9,9,15},{6,6,6,6,6},{15,1,15,8,15},
        {15,1,15,1,15},{9,9,15,1,1},{15,8,15,1,15},{15,8,15,9,15}};
    auto artwork=[&](){for(unsigned row=0;row<9;++row){
        const unsigned bits=row<4?unsigned(row==3?0:row==2?56:32):rows[state("ui_level")][row-4]<<2;
        const unsigned bank=8,base=render_offset(16,row);
        Machine::check(m.ram[bank][base+53]==((bits<<2)&255),"exact supplied nine-row L/digit artwork");
        Machine::check(m.ram[bank][base+65]==Machine::progress_blue,"corner ink matches blank-square blue");
    }};
    frames(1100);
    // Black-bottom starts with a computer move. Wait for its actual completion
    // rather than assuming that search finishes within the boot-frame delay.
    for(unsigned n=0;n<50000&&((state("ui_game")&28)||state("ui_dirty")!=255||state("refreshing"));++n)frames(1);
    Machine::check(!(state("ui_game")&28)&&state("ui_dirty")==255&&!state("refreshing"),"bounded initial turn before level-only checks");
    const auto board=m.riot;checking=true;artwork();
    for(unsigned press=1;press<=7;++press){
        const auto first=m.ram[4],second=m.ram[13];
        m.console_switches|=2;frames(1);m.console_switches&=253;frames(100);
        Machine::check(state("ui_level")==((1+press)%7)&&!state("ui_notice")&&!state("refreshing"),"corner updates once while SELECT held");
        for(unsigned i=0;i<32;++i)Machine::check(m.board_data()[i]==board[m.board_offset+i],"level preserves board");
        Machine::check(stores==press,"one corner write per level change");artwork();
        for(unsigned bank:{4u,13u})for(unsigned at=0;at<1024;++at){
            bool corner=false;for(unsigned row=0;row<9;++row)if(bank==8&&(at==render_offset(16,row)+53||at==render_offset(16,row)+65))corner=true;
            if(!corner)Machine::check(m.ram[bank][at]==(bank==4?first:second)[at],"corner update preserves every file-label/kernel byte");
        }
    }
    // View changes legitimately use the wait screen. Interrupt a built glyph
    // and compare its corner/file-label RAM with a fresh full draw.
    checking=false;state("ui_reset")|=2;state("ui_cursor")=0;
    for(unsigned phase:{144u}){
        m.console_switches|=2;frames(1);m.console_switches&=253;
        for(unsigned n=0;n<100&&state("ui_notice")!=phase;++n)frames(1);
        Machine::check(state("ui_notice")==phase,"reach built corner awaiting storage");
        m.console_switches^=8;frames(300);
        Machine::check(!state("ui_notice")&&!state("refreshing"),"view interruption drains corner update");artwork();
        const auto first=m.ram[4],second=m.ram[13];
        state("rank")=0;state("refreshing")=1;state("offset")=0;state("startup_phase")=0;
        frames(300);
        Machine::check(m.ram[4]==first&&m.ram[13]==second,"interrupted corner matches exact full-rebuild rank bytes");
    }
    std::puts("Level CPU: persistent blue corner and held SELECT: ok");
}
