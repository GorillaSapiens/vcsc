// Independent bus-driven UI checks: no software input hooks in the ROM.
#define VCSC_CHESS_MACHINE_ONLY
#define VCSC_CHESS_ROM_BYTES 12288
#include "../../test/vcs_chess.cpp"
#include <map>
#include <regex>
#include <string>
int main(int argc,char**argv) {
    if(argc!=3)return 2;
    Machine m;Machine::active=&m;
    std::ifstream rom(argv[1],std::ios::binary);rom.read(reinterpret_cast<char*>(m.rom.data()),m.rom.size());
    Machine::check(rom.gcount()==12288,"UI ROM size");
    std::ifstream mapfile(argv[2]);std::string line;std::map<std::string,unsigned> symbols;
    std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");std::smatch match;
    while(std::getline(mapfile,line))if(std::regex_search(line,match,symbol))symbols[match[2]]=std::stoul(match[1],nullptr,16);
    auto state=[&](const char*name)->uint8_t& {Machine::check(symbols.count(name),"missing map symbol");return m.riot.at(symbols.at(name)-128);};
    mos6502 cpu(Machine::rd,Machine::wr,Machine::tick);cpu.Reset();uint64_t cycles=0,last=0;unsigned periods=0;
    bool last_refresh=false;
    auto frames=[&](unsigned count) {
        const unsigned target=m.frames+count;unsigned instructions=0;
        while(m.frames<target) {
            if(++instructions==20000000)std::fprintf(stderr,"stalled frame=%u PC=%04x bank=%u ram=%u on=%u cursor=%u dirty=%u fire=%u\n",m.frames,cpu.GetPC(),m.bank,m.ram_bank,m.ram_on,state("ui_cursor"),state("ui_dirty"),state("ui_fire"));
            Machine::check(instructions<20000000,"UI execution stalled");
            m.writes.clear();auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
            for(auto w:m.writes) {
                if(w.first==2)m.clock+=(76-m.clock%76)%76;
                if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};m.timer=true;m.timer_start=m.clock;m.loaded=w.second;m.divisor=d[w.first-0x294];}
                if(w.first==1&&m.frames>1000)m.drawing=!(w.second&2)&&!state("refreshing");
                if(w.first==0){bool next=w.second&2;if(next&&!m.sync){
                    if(m.frames>1000&&!state("refreshing")&&!last_refresh) {
                        if(m.clock-last!=264*76)std::fprintf(stderr,"frame=%u cycles=%llu cursor=%u dirty=%u fire=%u\n",m.frames,static_cast<unsigned long long>(m.clock-last),state("ui_cursor"),state("ui_dirty"),state("ui_fire"));
                        Machine::check(m.clock-last==264*76,"UI board frame period");++periods;
                    }
                    last_refresh=state("refreshing")!=0;
                    last=m.clock;++m.frames;
                }m.sync=next;}
            }
        }
    };
    auto direction=[&](uint8_t bit){m.joystick=uint8_t(255^bit);frames(1);m.joystick=255;frames(16);};
    auto fire=[&](){m.fire_button=0;frames(1);m.fire_button=255;frames(10);};
    const unsigned glyph_offsets[]={8,71,14,61,22,93,35,99};
    const unsigned color_deltas[]={3,7,3,3,8,3,3,5};
    const uint8_t art[63]={0,0,0,0,0,0,0,0,0,
        0,0,0,0x18,0x3c,0x3c,0x18,0x3c,0x7e,
        0x5a,0x5a,0x3c,0x3c,0x3c,0x3c,0x3c,0x7e,0x7e,
        0x1c,0x3e,0x7e,0x6e,0x1e,0x3e,0x3c,0x7e,0x7e,
        0x10,0x30,0x34,0x3c,0x3c,0x18,0x18,0x3c,0x7e,
        0x18,0x5a,0x3c,0x18,0x18,0x3c,0x18,0x3c,0x7e,
        0x18,0x18,0x7e,0x7e,0x18,0x3c,0x18,0x3c,0x7e};
    auto verify=[&](){
        Machine::check(state("ui_dirty")==255,"UI patch queue drained");
        for(unsigned square=0;square<64;++square){
            unsigned screen=state("flipped")?63-square:square,col=screen%8;
            unsigned piece=(m.riot[square/2]>>(4*(square&1)))&15;
            for(unsigned row=0;row<10;++row){
                const unsigned source=(col&1)?row:row-1;
                unsigned expected=source<9?art[(piece&7)*9+source]:square==state("ui_cursor")?0x7e:square==state("ui_selected")?0x24:0;
                if(source==0&&!(col&1)&&col<6){if(square==state("ui_cursor"))expected|=0x42;else if(square==state("ui_selected"))expected|=0x24;}
                if(col%4==1)expected<<=1;else if(col%4==0||col%4==3)expected>>=1;
                if(!row&&!(col&1)&&col<6)expected=col==4?((screen&8)?0x3c:0xc3):col==2?((screen&8)?0x3c:3):(screen&8)?0:2;
                unsigned rank=screen/8*2+row/5,bank=rank<2?rank+16:rank-2;
                unsigned offset=glyph_offsets[col]+114*(row%5);
                if(m.ram[bank][offset]!=(expected&255))std::fprintf(stderr,"square=%u row=%u bank=%u offset=%u actual=%02x expected=%02x cursor=%u selected=%u frame=%u\n",square,row,bank,offset,m.ram[bank][offset],expected&255,state("ui_cursor"),state("ui_selected"),m.frames);
                Machine::check(m.ram[bank][offset]==(expected&255),"patched piece/marker artwork");
                if(expected&&(piece&7))Machine::check(m.ram[bank][offset+color_deltas[col]]==((piece&8)?0x84:0x86),"patched piece side color");
            }
        }
    };
    frames(1800);
    Machine::check(state("ui_cursor")==27,"initial cursor");
    verify();
    direction(32);Machine::check(state("ui_cursor")==35,"cursor down");
    direction(32);direction(32);Machine::check(state("ui_cursor")==51,"cursor on white pawn");
    fire();Machine::check(state("ui_selected")==51,"select bottom-side white pawn");
    verify();
    fire();Machine::check(state("ui_selected")==255,"cancel with second fire");
    fire();direction(16);fire();
    Machine::check((m.riot[51/2]>>4)==0,"source cleared");
    Machine::check((m.riot[43/2]>>4)==9,"destination receives pawn");
    verify();
    direction(16);direction(16);direction(16);direction(16);fire();
    Machine::check(state("ui_selected")==255,"cannot select top-side piece");
    m.console_switches=247;frames(330);
    Machine::check(state("flipped")==1&&!state("refreshing"),"B&W becomes black player view");
    verify();
    // Same logical cursor, reversed screen directions.
    const auto old=state("ui_cursor");direction(32);
    Machine::check(state("ui_cursor")==old-8,"flipped down");
    direction(128);Machine::check(state("ui_cursor")==old-9,"flipped right");
    verify();
    m.fire_button=0;frames(30);m.fire_button=255;frames(16);
    Machine::check(state("ui_selected")==2,"held fire selects black bishop only once");
    direction(16);fire();
    Machine::check(state("ui_selected")==2,"cannot capture another player piece");
    direction(16);fire();
    Machine::check((m.riot[1]&15)==0&&(m.riot[9]&15)==4,"black player can move bishop");
    verify();
    // Manual capture (legality is intentionally not enforced yet).
    fire(); // Select the bishop now at square 18.
    direction(16);direction(16);direction(16);direction(64);fire();
    Machine::check((m.riot[43/2]>>4)==4,"black bishop captures white pawn");
    verify();
    m.console_switches=255;frames(360);verify();
    Machine::check(!state("flipped")&&!state("refreshing"),"COLOR returns white player view");
    for(unsigned i=0;i<8;++i)direction(64);
    Machine::check((state("ui_cursor")&7)==0,"left edge clamp");
    for(unsigned i=0;i<8;++i)direction(16);
    Machine::check(state("ui_cursor")==0,"top edge clamp");verify();
    m.joystick=127;frames(90);m.joystick=255;frames(18);
    Machine::check(state("ui_cursor")>=3&&state("ui_cursor")<=7,"held direction repeats");
    for(unsigned i=0;i<8;++i)direction(128);
    Machine::check(state("ui_cursor")==7,"right edge clamp");
    for(unsigned i=0;i<8;++i)direction(32);
    Machine::check(state("ui_cursor")==63,"bottom edge clamp");verify();
    std::printf("UI CPU input, move/cancel, ownership, orientation and %u frame periods: ok\n",periods);
}
