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
    bool board_seen=false,last_board_seen=false;
    std::vector<unsigned> tones;
    unsigned audio_control=0,audio_volume=0;
    auto frames=[&](unsigned count) {
        const unsigned target=m.frames+count;unsigned instructions=0;
        while(m.frames<target) {
            if(++instructions==20000000)std::fprintf(stderr,"stalled frame=%u PC=%04x bank=%u ram=%u on=%u cursor=%u dirty=%u fire=%u\n",m.frames,cpu.GetPC(),m.bank,m.ram_bank,m.ram_on,state("ui_cursor"),state("ui_dirty"),state("ui_fire"));
            Machine::check(instructions<20000000,"UI execution stalled");
            if(state("refreshing")&&!m.ram_on){
                Machine::check(!(m.bank==4&&(cpu.GetPC()&8191)==symbols.at("copy_program_chunk")),"flip must not copy RAM templates");
                Machine::check(!(m.bank==2&&(cpu.GetPC()&8191)==symbols.at("initialize_raster_step")),"flip must not run startup reinitialization");
            }
            if((cpu.GetPC()&8191)==symbols.at("draw_board"))board_seen=true;
            m.writes.clear();auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
            for(auto w:m.writes) {
                if(w.first==0x15)audio_control=w.second;
                if(w.first==0x19)audio_volume=w.second;
                if(w.first==0x17&&audio_volume){
                    Machine::check(audio_control==4&&audio_volume==4&&w.second<32,"bounded pure-tone UI audio");
                    tones.push_back(w.second);
                }
                if(w.first==2)m.clock+=(76-m.clock%76)%76;
                if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};m.timer=true;m.timer_start=m.clock;m.loaded=w.second;m.divisor=d[w.first-0x294];}
                if(w.first==1)m.drawing=board_seen&&!(w.second&2)&&!state("refreshing");
                if(w.first==0){bool next=w.second&2;if(next&&!m.sync){
                    if(board_seen&&last_board_seen&&!state("refreshing")&&!last_refresh) {
                        if(m.clock-last!=264*76)std::fprintf(stderr,"frame=%u cycles=%llu cursor=%u dirty=%u fire=%u\n",m.frames,static_cast<unsigned long long>(m.clock-last),state("ui_cursor"),state("ui_dirty"),state("ui_fire"));
                        Machine::check(m.clock-last==264*76,"UI board frame period");
                        ++periods;
                    }
                    last_refresh=state("refreshing")!=0;
                    last_board_seen=board_seen;
                    last=m.clock;++m.frames;
                }m.sync=next;}
            }
        }
    };
    auto direction=[&](uint8_t bit){m.joystick=uint8_t(255^bit);frames(1);m.joystick=255;frames(16);};
    auto fire=[&](){m.fire_button=0;frames(1);m.fire_button=255;frames(16);};
    const unsigned glyph_offsets[]={9,72,15,62,23,96,36,102};
    const unsigned color_deltas[]={3,8,3,3,8,3,3,5};
    const uint8_t cursor_art[]={0x42,0x24,0x24,0x18,0,0x18,0x24,0x24,0x42};
    const uint8_t art[63]={0,0,0,0,0,0,0,0,0,
        0,0,0,0x18,0x3c,0x3c,0x18,0x3c,0x7e,
        0x5a,0x5a,0x3c,0x3c,0x3c,0x3c,0x3c,0x7e,0x7e,
        0x1c,0x3e,0x7e,0x6e,0x1e,0x3e,0x3c,0x7e,0x7e,
        0x10,0x30,0x34,0x3c,0x3c,0x18,0x18,0x3c,0x7e,
        0x18,0x5a,0x3c,0x18,0x18,0x3c,0x18,0x3c,0x7e,
        0x18,0x18,0x7e,0x7e,0x18,0x3c,0x18,0x3c,0x7e};
    auto verify=[&](){
        for(unsigned i=0;i<20&&state("ui_dirty")!=255;++i)frames(1);
        Machine::check(state("ui_dirty")==255,"UI patch queue drained");
        const bool hidden=state("ui_flash")&128;
        for(unsigned square=0;square<64;++square){
            unsigned screen=state("flipped")?63-square:square,col=screen%8;
            unsigned piece=(m.riot[square/2]>>(4*(square&1)))&15;
            for(unsigned row=0;row<10;++row){
                const unsigned source=(col&1)?row:row-1;
                unsigned expected=source<9?(square==state("ui_cursor")&&!hidden?cursor_art[source]:hidden&&square==state("ui_selected")&&square!=state("ui_cursor")?0:art[(piece&7)*9+source]):0;
                if(col%4==1)expected<<=1;else if(col%4==0||col%4==3)expected>>=1;
                if(!row&&!(col&1)&&col<6)expected=col==4?((screen&8)?0x3c:0xc3):col==2?((screen&8)?0x3c:3):(screen&8)?0:2;
                unsigned rank=screen/8*2+row/5,bank=rank<2?rank+16:rank-2;
                unsigned offset=glyph_offsets[col]+117*(row%5);
                if(m.ram[bank][offset]!=(expected&255))std::fprintf(stderr,"square=%u row=%u bank=%u offset=%u actual=%02x expected=%02x cursor=%u selected=%u frame=%u\n",square,row,bank,offset,m.ram[bank][offset],expected&255,state("ui_cursor"),state("ui_selected"),m.frames);
                Machine::check(m.ram[bank][offset]==(expected&255),"patched piece/marker artwork");
            }
        }
        // Independently execute the raster's register allocation, following
        // its real bank-entry bridges. Check the color at every piece slot.
        unsigned a=0,x=0,y=14;
        for(unsigned rank=0;rank<16;++rank){
            unsigned bank=rank<2?rank+16:rank-2;
            const auto&code=m.ram[bank];unsigned screen_row=rank/2;
            unsigned cursor_screen=state("flipped")?63-state("ui_cursor"):state("ui_cursor");
            unsigned mode=!hidden&&cursor_screen/8==screen_row?cursor_screen%8:8;
            unsigned other=mode==5?7:5,other_square=screen_row*8+other;
            if(state("flipped"))other_square=63-other_square;
            bool entry_swap=(mode==5||mode==7)&&((m.riot[other_square/2]>>(4*(other_square&1)))&8);
            std::map<unsigned,unsigned> slots;
            for(unsigned row=0;row<5;++row)for(unsigned col=0;col<8;++col){
                unsigned pc=glyph_offsets[col]+color_deltas[col]+row*117;
                if(col==4&&(mode==0||mode==2||(entry_swap&&!row)))pc+=2;
                slots[pc]=col;
            }
            unsigned pc=rank==0?0:rank==1?8:6;
            while(pc<586){
                unsigned start=pc,op=code[pc++],v=code[pc++];
                if(op==0x4c)break;
                if(op==0xa9)a=v;else if(op==0xa2)x=v;else if(op==0xa0)y=v;
                else if(op==0xa6)x=m.riot[v&127];else if(op==0xa4)y=m.riot[v&127];
                else if(op==0x24){}else if(op==0x85||op==0x86||op==0x84||op==0x8d){
                    if(op==0x8d)++pc;
                    if(slots.count(start)){
                        unsigned col=slots[start],row=start/117;
                        unsigned square=screen_row*8+col;if(state("flipped"))square=63-square;
                        unsigned piece=(m.riot[square/2]>>(4*(square&1)))&15;
                        unsigned expected=square==state("ui_cursor")&&!hidden?0x46:(piece&8)?14:0;
                        unsigned actual=(op==0x86?x:op==0x84?y:a)&254;
                        unsigned source=(rank&1)*5+row-(!(col&1));
                        unsigned ink=source<9?(square==state("ui_cursor")&&!hidden?cursor_art[source]:hidden&&square==state("ui_selected")&&square!=state("ui_cursor")?0:art[(piece&7)*9+source]):0;
                        if(ink&&!(!(rank&1)&&!row&&!(col&1))){
                            if(actual!=expected)std::fprintf(stderr,"palette rank%u row%u col%u actual%02x expected%02x\n",rank,row,col,actual,expected);
                            Machine::check(actual==expected,"red X / independent piece colors");
                        }
                    }
                }else Machine::check(false,"unrecognized UI raster opcode");
            }
        }
    };
    auto blink=[&](){
        bool seen[2]={false,false};
        for(unsigned i=0;i<110;++i){frames(1);if(state("ui_dirty")==255){seen[!!(state("ui_flash")&128)]=true;verify();}}
        Machine::check(seen[0]&&seen[1],"both exact flash phases displayed");
    };
    auto flip=[&](bool reversed){
        const auto ram=m.ram;const auto cursor=state("ui_cursor"),selected=state("ui_selected");
        std::array<uint8_t,32> board{};std::copy_n(m.riot.begin(),32,board.begin());
        m.console_switches=reversed?247:255;
        unsigned elapsed=0;
        do {frames(1);++elapsed;}while(elapsed<25&&(state("flipped")!=reversed||state("refreshing")));
        Machine::check(elapsed<=24&&!state("refreshing")&&state("flipped")==reversed,"bounded fast orientation change");
        Machine::check(cursor==state("ui_cursor")&&selected==state("ui_selected"),"flip preserves logical cursor and selection");
        Machine::check(std::equal(board.begin(),board.end(),m.riot.begin()),"flip preserves logical board");
        for(unsigned rank=0;rank<18;++rank){
            unsigned bank=rank<2?rank+16:rank-2;
            for(unsigned row=0;row<5;++row)for(unsigned offset:{46u,110u})
                Machine::check(ram[bank][offset+117*row]==m.ram[bank][offset+117*row],"flip preserves edge masks and bank links");
            for(unsigned offset:{584u,585u})Machine::check(ram[bank][offset]==m.ram[bank][offset],"flip preserves return targets");
            if(!(rank&1))for(unsigned offset:{9u,15u,23u})Machine::check(ram[bank][offset]==m.ram[bank][offset],"flip preserves playfield initialization");
        }
        verify();
    };
    frames(1800);
    Machine::check(state("ui_cursor")==27,"initial cursor");
    verify();
    direction(32);Machine::check(state("ui_cursor")==35,"cursor down");
    direction(32);direction(32);Machine::check(state("ui_cursor")==51,"cursor on white pawn");
    blink();
    tones.clear();
    fire();Machine::check(state("ui_selected")==51,"select bottom-side white pawn");
    frames(32);
    Machine::check(tones.size()==24&&audio_volume==0,"selection sweep duration and silence");
    for(unsigned i=0;i<24;++i)Machine::check(tones[i]==24-i,"selection pitch rises");
    blink();
    flip(true);flip(false); // A selected source survives either viewpoint.
    verify();
    fire();Machine::check(state("ui_selected")==255,"cancel with second fire");
    fire();direction(16);blink();
    tones.clear();fire();frames(32);
    Machine::check(tones.size()==24&&audio_volume==0,"placement sweep duration and silence");
    for(unsigned i=0;i<24;++i)Machine::check(tones[i]==8+i,"placement pitch falls");
    Machine::check((m.riot[51/2]>>4)==0,"source cleared");
    Machine::check((m.riot[43/2]>>4)==9,"destination receives pawn");
    verify();
    direction(16);direction(16);direction(16);direction(16);fire();
    Machine::check(state("ui_selected")==255,"cannot select top-side piece");
    flip(true);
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
    // Visit every displayed file in the reversed view too, checking each
    // palette allocation and restoration rather than just the final edge.
    for(unsigned i=0;i<8;++i){direction(64);verify();}
    for(unsigned i=0;i<8;++i){direction(128);verify();}
    flip(false);
    Machine::check(!state("flipped")&&!state("refreshing"),"COLOR returns white player view");
    for(unsigned i=0;i<8;++i){direction(64);verify();}
    Machine::check((state("ui_cursor")&7)==0,"left edge clamp");
    for(unsigned i=0;i<8;++i)direction(16);
    Machine::check(state("ui_cursor")==0,"top edge clamp");verify();
    m.joystick=127;frames(90);m.joystick=255;frames(18);
    Machine::check(state("ui_cursor")>=3&&state("ui_cursor")<=7,"held direction repeats");
    for(unsigned i=0;i<8;++i){direction(128);verify();}
    Machine::check(state("ui_cursor")==7,"right edge clamp");
    for(unsigned i=0;i<8;++i)direction(32);
    Machine::check(state("ui_cursor")==63,"bottom edge clamp");verify();
    tones.clear();direction(16);frames(8);
    Machine::check(tones.size()==3&&audio_volume==0,"brief movement blip then silence");
    for(auto pitch:tones)Machine::check(pitch==8,"movement blip pitch");
    direction(32); // Return to the intact white back rank.
    for(unsigned view=0;view<2;++view){
        if(view){flip(true);}
        for(unsigned i=0;i<8;++i)direction(64);
        blink();
        for(unsigned i=0;i<7;++i){direction(128);blink();}
    }
    std::printf("UI CPU input, move/cancel, ownership, orientation and %u frame periods: ok\n",periods);
}
