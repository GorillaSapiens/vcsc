// CC0-1.0. Real-input witness: an unresolved check scan never owns the cursor.
#define VCSC_CHESS_ROM_BYTES 16384
#include "machine.hpp"
#include <map>
#include <regex>
#include <string>
#include "rules_oracle.hpp"

int main(int argc,char**argv){
    if(argc!=4)return 2;
    Machine m;Machine::active=&m;std::ifstream rom(argv[1],std::ios::binary);
    rom.read(reinterpret_cast<char*>(m.rom.data()),m.rom.size());Machine::check(rom.gcount()==16384,"mobility ROM size");
    std::map<std::string,unsigned> sy;std::ifstream map(argv[2]);std::string line;std::smatch match;
    const std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");
    while(std::getline(map,line))if(std::regex_search(line,match,symbol))sy[match[2]]=std::stoul(match[1],nullptr,16);
    auto state=[&](const char*n)->uint8_t&{return m.riot.at(sy.at(n)-128);};
    const bool view=std::atoi(argv[3])!=0;m.console_switches=view?247:255;
    mos6502 cpu(Machine::rd,Machine::wr,Machine::tick);cpu.Reset();uint64_t cycles=0,last=0;bool checking=false;
    auto frames=[&](unsigned n){const unsigned target=m.frames+n;unsigned instructions=0;
        while(m.frames<target){
            Machine::check(++instructions<30000000,"bounded mobility frames");m.writes.clear();const auto before=cycles;
            cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
            for(const auto&w:m.writes){
                if(w.first==2)m.clock+=(76-m.clock%76)%76;
                if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};m.timer=true;m.timer_start=m.clock;m.loaded=w.second;m.divisor=d[w.first-0x294];}
                if(w.first==0){const bool next=w.second&2;if(next&&!m.sync){
                    if(checking){
                        if(m.clock-last!=264*76)std::fprintf(stderr,"mobility frame%u period%llu flags%u candidate%u/%u valid%u\n",m.frames,static_cast<unsigned long long>(m.clock-last),state("ui_game"),state("ui_selected"),state("ui_cursor"),state("ui_valid"));
                        Machine::check(m.clock-last==264*76,"stable board frames during concurrent mobility/input");
                        Machine::check(!(state("ui_game")&4),"human mobility never locks UI as computer search");
                    }
                    last=m.clock;++m.frames;
                }m.sync=next;}
            }
        }
    };
    frames(1000);
    // Put the human in a rook check. Earlier source squares have many rejected
    // candidates; only a king escape is legal. No turn-status proof is cached.
    RulesBoard b{};const unsigned king=view?3:60,rook=view?7:56,attacker=view?59:4,enemy=view?63:0;
    const unsigned color=view?0:8;b[king]=uint8_t(color|6);b[rook]=uint8_t(color|2);
    b[attacker]=uint8_t((color^8)|2);b[enemy]=uint8_t((color^8)|6);
    Machine::check(rules_attacked(b,king,color),"fixture actually checks human king");
    Machine::check(rules_legal(b,king,view?2:61,view),"fixture has a legal king escape");
    for(unsigned i=0;i<32;++i)m.riot[i]=uint8_t(b[2*i]|(b[2*i+1]<<4));
    const unsigned start=view?4:59;state("ui_cursor")=uint8_t(start);
    state("ui_selected")=state("ui_last")=state("ui_last_to")=state("ui_ep")=255;
    state("ui_joy")=255;state("ui_pending")=state("ui_promotion")=state("ui_reset")=0;
    state("ui_game")=uint8_t(view);state("ui_check")=192;state("ui_hover")=255;state("ui_valid")=0;
    state("flipped")=uint8_t(view);state("refreshing")=1;
    state("rank")=state("startup_phase")=state("offset")=0;m.riot.at(sy.at("offset")-127)=0;
    for(unsigned n=0;n<100&&state("refreshing");++n)frames(1);
    Machine::check(!state("refreshing"),"fixture rebuild finishes");
    for(unsigned n=0;n<500&&(state("ui_dirty")!=255||state("ui_check")>=128);++n)frames(1);
    Machine::check(state("ui_check")==king,"physical status probe identifies the checked human king");
    const unsigned banks[]={16,1,17,3,0,5,2,7,4,9,6,11,8,13,10,14,12,15};
    const unsigned base[]={1,118,235,352,469,0,117,234,351},glyph[]={9,70,17,5,25,85,38,93},ink[]={13,74,3,58,29,91,36,103};
    const unsigned check_art[]={2,20,8,24,126,24,24,24,126};
    const unsigned screen=view?63-king:king,col=screen%8,rank=screen/8*2;
    for(unsigned row=0;row<9;++row){
        unsigned bits=check_art[row];if(col%4==1)bits<<=1;else if(col%4==0||col%4==3)bits>>=1;
        Machine::check(m.ram[banks[rank+(row>=4)]][base[row]+glyph[col]]==(bits&255),"checked king uses supplied marker and body glyph");
        if(m.ram[banks[rank+(row>=4)]][base[row]+ink[col]]!=unsigned(row<3?0x46:color?14:0))std::fprintf(stderr,"king ink row%u actual%u expected%u\n",row,m.ram[banks[rank+(row>=4)]][base[row]+ink[col]],unsigned(row<3?0x46:color?14:0));
        Machine::check(m.ram[banks[rank+(row>=4)]][base[row]+ink[col]]==unsigned(row<3?0x46:color?14:0),"check marker is red and body retains player color");
    }
    Machine::check(state("ui_dirty")==255,"initial cursor redraw finishes");frames(1);checking=true;m.protect_gameplay_board=true;
    // Pin the independent probe to a known unresolved candidate; its next
    // slice must not replace the user's cursor or consume joystick input.
    state("ui_reset")|=32;m.ram[24][0x90]=0;m.ram[24][0x91]=uint8_t(view?0:rook);m.ram[24][0x92]=0;
    state("ui_game")&=223;
    m.joystick=127;frames(2);m.joystick=255;
    if(state("ui_cursor")!=king)std::fprintf(stderr,"checked input cursor%u expected%u dirty%u game%u check%u reset%u selected%u valid%u\n",state("ui_cursor"),king,state("ui_dirty"),state("ui_game"),state("ui_check"),state("ui_reset"),state("ui_selected"),state("ui_valid"));
    Machine::check(state("ui_cursor")==king,"cursor responds within two frames while checked and scan unresolved");
    for(unsigned n=0;n<200&&(state("ui_dirty")!=255||state("ui_valid")!=0xc6);++n)frames(1);
    Machine::check(state("ui_valid")==0xc6,"checked king can be selected after ordinary hover validation");
    m.fire_button=0;frames(1);m.fire_button=255;frames(1);
    Machine::check(state("ui_selected")==king,"Fire selects the checked king without waiting for whole-position mobility");
    const unsigned illegal=view?11:52;
    Machine::check(!rules_legal(b,king,illegal,view),"staying on the checking file is independently illegal");
    for(unsigned n=0;n<200&&state("ui_dirty")!=255;++n)frames(1);
    m.joystick=239;frames(2);m.joystick=255;
    for(unsigned n=0;n<300&&state("ui_dirty")!=255;++n)frames(1);
    Machine::check(state("ui_cursor")==illegal&&state("ui_valid")==0x46,"destination that leaves king in check remains red/illegal");
    m.fire_button=0;frames(1);m.fire_button=255;frames(1);
    Machine::check(state("ui_selected")==king,"illegal checked move is rejected without losing selection");
    for(unsigned n=0;n<5000&&!(state("ui_game")&34);++n)frames(1);
    if((state("ui_game")&34)!=32)std::fprintf(stderr,"mobility stalled flags%u reset%u dirty%u pending%u candidate%u/%u valid%u\n",state("ui_game"),state("ui_reset"),state("ui_dirty"),state("ui_pending"),m.ram[24][0x91],m.ram[24][0x90],m.ram[24][0x92]);
    Machine::check((state("ui_game")&34)==32,"background scan eventually proves a legal escape without reporting mate");
    for(unsigned i=0;i<32;++i)Machine::check(m.riot[i]==unsigned(b[2*i]|(b[2*i+1]<<4)),"input and status scan never mutate gameplay position");
    // A non-king block/capture can end check while the king stays put. Replay
    // that turn-boundary invalidation and require the old marker to be erased.
    b[attacker]=0;
    for(unsigned i=0;i<32;++i)m.riot[i]=uint8_t(b[2*i]|(b[2*i+1]<<4));
    state("ui_selected")=255;state("ui_game")=uint8_t(view);state("ui_check")|=128;
    state("ui_reset")&=223;state("ui_pending")=0;
    for(unsigned n=0;n<1000&&(state("ui_check")>=128||state("ui_dirty")!=255||!(state("ui_game")&32));++n)frames(1);
    Machine::check(state("ui_check")==unsigned(king|64),"safe king is detected after the checking piece disappears");
    const unsigned normal_art[]={24,24,126,126,24,60,24,60,126};
    for(unsigned row=0;row<9;++row){
        unsigned bits=normal_art[row];if(col%4==1)bits<<=1;else if(col%4==0||col%4==3)bits>>=1;
        Machine::check(m.ram[banks[rank+(row>=4)]][base[row]+glyph[col]]==(bits&255),"ending check restores the unmoved king's normal artwork");
        Machine::check(m.ram[banks[rank+(row>=4)]][base[row]+ink[col]]==unsigned(color?14:0),"ending check removes the red marker ink");
    }
    std::printf("Mobility CPU: view %u, checked cursor and selection remain live, illegal escape rejected, status completes, stable frames: ok\n",unsigned(view));
}
