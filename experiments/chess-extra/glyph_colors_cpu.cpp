// CC0-1.0. Execute the real diagnostic ROM through the independent 6507 bus.
#define VCSC_CHESS_MACHINE_ONLY
#define VCSC_CHESS_ROM_BYTES 12288
#include "../../test/vcs_chess.cpp"
#include <map>
#include <regex>
#include <string>
int main(int argc,char**argv){
    if(argc!=4)return 2;
    Machine m;Machine::active=&m;
    std::ifstream rom(argv[1],std::ios::binary);rom.read(reinterpret_cast<char*>(m.rom.data()),m.rom.size());
    Machine::check(rom.gcount()==12288,"diagnostic ROM size");
    std::map<std::string,unsigned> symbols;std::ifstream map(argv[2]);std::string line;
    const std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");std::smatch match;
    while(std::getline(map,line))if(std::regex_search(line,match,symbol))symbols[match[2]]=std::stoul(match[1],nullptr,16);
    const auto state=[&](const char* name){return m.riot.at(symbols.at(name)-128);};
    std::array<unsigned,81> palette{};std::ifstream colors(argv[3]);
    for(auto& color:palette)Machine::check(bool(colors>>std::hex>>color),"81 palette entries");
    const unsigned order[]={0,2,4,6,3,8,1,5,7};
    mos6502 cpu(Machine::rd,Machine::wr,Machine::tick);cpu.Reset();uint64_t cycles=0,start=0,last_rank=0,last_frame=0,period=0;
    unsigned active=99,previous=99,writes=0,boards=0,ranks=0,frames=0,board_frames=0;
    bool seen=false;
    for(unsigned instruction=0;boards<24;++instruction){
        Machine::check(instruction<20000000,"bounded diagnostic boot/draw");
        const unsigned pc=cpu.GetPC()&8191;
        if(m.ram_on&&pc==0x1000){
            active=m.ram_bank;Machine::check(active<9,"nine diagnostic ranks");
            Machine::check(previous==99||active==(previous+1)%9,"rank order");
            if(active&&previous<9)Machine::check(m.clock-last_rank==20*76,"unchanged twenty-line square height");
            last_rank=m.clock;previous=active;start=m.clock;writes=0;seen=true;++ranks;
        }
        if(!m.ram_on&&pc==symbols.at("draw_board"))Machine::check(state("load_rank")==9,"draw only after all RAM kernels copied");
        if(active<9&&(pc==symbols.at("diag_tail_edge")||pc==symbols.at("diag_tail_plain")||pc==symbols.at("diag_tail_footer")||pc==symbols.at("diag_tail_done"))){
            Machine::check(m.clock-start==16*76,"eight two-line louvres per active rank");
            Machine::check(writes==72,"nine independently colored glyphs in every louvre");
            if(active==8)++boards;
            active=99;
        }
        m.writes.clear();const auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
        for(auto w:m.writes){
            if((w.first==6||w.first==7)&&active<9){
                Machine::check(writes<72&&w.second==palette[active*9+order[writes%9]],"actual TIA color at every glyph write");++writes;
            }
            if(w.first==2)m.clock+=(76-m.clock%76)%76;
            if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};m.timer=true;m.timer_start=m.clock;m.loaded=w.second;m.divisor=d[w.first-0x294];}
            if(w.first==1)m.drawing=seen&&!(w.second&2);
            if(w.first==0){const bool next=w.second&2;if(next&&!m.sync){
                if(seen&&board_frames){const auto delta=m.clock-last_frame;if(!period)period=delta;Machine::check(delta==period,"steady CPU frame period");}
                if(seen)++board_frames;
                last_frame=m.clock;++frames;
            }m.sync=next;}
        }
    }
    Machine::check(ranks==24*9&&board_frames>20,"complete diagnostic coverage");
    Machine::check(period==264*76,"independent bus-model frame period");
    std::printf("81-color CPU: %u ranks, %u color writes, %u frames, %llu-cycle board period: ok\n",ranks,ranks*72,frames,static_cast<unsigned long long>(period));
}
