// Independent real-input turn/computer witness against the production ROM.
#define VCSC_CHESS_ROM_BYTES 16384
#include "machine.hpp"
#include <map>
#include <regex>
#include <string>
#include "rules_oracle.hpp"
int main(int argc,char**argv){
    if(argc!=4)return 2;
    Machine m;Machine::active=&m;std::ifstream rom(argv[1],std::ios::binary);
    rom.read(reinterpret_cast<char*>(m.rom.data()),m.rom.size());Machine::check(rom.gcount()==16384,"production ROM size");
    std::map<std::string,unsigned> sy;std::ifstream map(argv[2]);std::string line;std::smatch match;
    const std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");
    while(std::getline(map,line))if(std::regex_search(line,match,symbol))sy[match[2]]=std::stoul(match[1],nullptr,16);
    auto state=[&](const char*n)->uint8_t&{return m.riot.at(sy.at(n)-128);};
    const bool view=std::atoi(argv[3])!=0;m.console_switches=view?247:255;
    mos6502 cpu(Machine::rd,Machine::wr,Machine::tick);cpu.Reset();uint64_t cycles=0,last=0;unsigned periods=0,thinking_writes=0,mate_music=0,draw_music=0,audio_control=0,audio_volume=0;
    auto frames=[&](unsigned n){const unsigned target=m.frames+n;unsigned instructions=0;
        while(m.frames<target){
            Machine::check(++instructions<30000000,"bounded computer work");
            m.writes.clear();auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
            for(auto w:m.writes){
                if(w.first==0x15)audio_control=w.second;
                if(w.first==0x19)audio_volume=w.second;
                if(w.first==0x17&&(state("ui_game")&2)){
                    const unsigned victory[]={29,23,19,14,19,14,11,7},wah[]={14,15,19,23,14,15,23,29};
                    const unsigned pos=state("ui_fire");const bool mate=state("ui_game")&64;
                    Machine::check(pos<128&&w.second==(mate?victory:wah)[pos>>4],"terminal score plays the exact fanfare or wah-wah notes");
                    Machine::check(audio_control==4&&audio_volume==unsigned((pos&15)==15?0:(pos&8)?4:6),"terminal note envelope and inter-note silence");
                    if(mate)++mate_music;else ++draw_music;
                }
                if(w.first==9&&(state("ui_game")&4)){Machine::check((w.second&0xf1)==0xf0,"thinking changes only beige BK luminance");++thinking_writes;}
                if(w.first==2)m.clock+=(76-m.clock%76)%76;
                if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};m.timer=true;m.timer_start=m.clock;m.loaded=w.second;m.divisor=d[w.first-0x294];}
                if(w.first==1)m.drawing=!(w.second&2)&&!state("refreshing");
                if(w.first==0){bool next=w.second&2;if(next&&!m.sync){
                    if(last&&m.frames>700&&!state("refreshing")&&state("rank")==18){if(m.clock-last!=264*76)std::fprintf(stderr,"frame %u period %llu game %u dirty %u\n",m.frames,static_cast<unsigned long long>(m.clock-last),state("ui_game"),state("ui_dirty"));Machine::check(m.clock-last==264*76,"stable CPU frame through computer work");++periods;}
                    last=m.clock;++m.frames;
                }m.sync=next;}
            }
        }
    };
    auto board=[&](){RulesBoard b{};for(unsigned at=0;at<64;++at)b[at]=uint8_t((m.riot[at/2]>>(4*(at&1)))&15);return b;};
    auto settled=[&](){return !state("refreshing")&&state("ui_dirty")==255&&!(state("ui_game")&28)&&(state("ui_ep")==255||state("ui_ep")<64)&&((state("ui_reset")&2)||(state("ui_game")&2)||(state("ui_game")&1)!=state("flipped")||(state("ui_game")&32));};
    auto wait=[&](){for(unsigned n=0;n<5000&&!settled();++n)frames(1);Machine::check(settled(),"bounded computer search/commit/redraw");};
    auto tap=[&](unsigned bit){m.joystick=uint8_t(255^bit);frames(1);m.joystick=255;frames(16);wait();};
    auto go=[&](unsigned to){while(state("ui_cursor")/8!=to/8)tap(state("ui_cursor")/8>to/8?(view?32:16):(view?16:32));while(state("ui_cursor")%8!=to%8)tap(state("ui_cursor")%8>to%8?(view?128:64):(view?64:128));};
    auto fire=[&](){m.fire_button=0;frames(1);m.fire_button=255;frames(16);wait();};
    auto first=[&](RulesBoard b,bool black,unsigned rights,unsigned ep){for(unsigned from=0;from<64;++from)for(unsigned to=0;to<64;++to)if(rules_legal(b,from,to,black,rights,ep))return std::pair<unsigned,unsigned>{from,to};return std::pair<unsigned,unsigned>{64,64};};
    auto expected=[&](RulesBoard b,std::pair<unsigned,unsigned> move,unsigned ep){
        if(move.first==64)return b;
        const unsigned from=move.first,to=move.second,p=b[from];b[from]=0;
        if((p&7)==1){if((from%8)!=(to%8)&&!b[to])b.at(ep)=0;if(to<8||to>=56)b[to]=uint8_t((p&8)|5);else b[to]=uint8_t(p);}
        else{b[to]=uint8_t(p);if((p&7)==6&&(int(to)-int(from)==2||int(from)-int(to)==2)){b[from+(to>from?3:-4)]=0;b[(from+to)/2]=uint8_t((p&8)|2);}}
        return b;
    };
    frames(1000);wait();Machine::check(!(state("ui_game")&128),"unmodified production turn mode");
    Machine::check((state("ui_game")&1)==unsigned(view),"White starts and computer White opens for Black player");
    if(view)Machine::check(state("ui_last")==112&&state("ui_last_to")==32,"computer White opens with first legal pawn double step");
    go(view?60:4);fire();Machine::check(state("ui_selected")==255&&(state("ui_game")&1)==unsigned(view),"opponent piece cannot be selected on human turn");
    // Three full human/computer turns, independently predicting each reply.
    for(unsigned turn=0;turn<3;++turn){
        auto b=board();auto move=first(b,view,state("ui_joy")&15,state("ui_ep"));Machine::check(move.first<64,"human has legal move");
        go(move.first);fire();Machine::check(state("ui_selected")==move.first,"human selects only on own turn");
        auto before=board();fire();Machine::check(board()==before&&(state("ui_game")&1)==unsigned(view),"cancel does not consume turn");
        fire();go(view?60:4);fire();
        Machine::check(board()==before&&state("ui_selected")==move.first&&(state("ui_game")&1)==unsigned(view),"rejected king capture does not consume turn or selection");
        go(move.second);
        const unsigned ep=state("ui_ep");b=expected(b,move,ep);
        unsigned next_ep=255;if((before[move.first]&7)==1&&std::abs(int(move.second)-int(move.first))==16)next_ep=move.second;
        // Rights are consumed on real commit; the opening sequence avoids castling.
        auto reply=first(b,!view,state("ui_joy")&15,next_ep);auto result=expected(b,reply,next_ep);
        m.fire_button=0;frames(1);m.fire_button=255;
        bool saw_computer=false;
        for(unsigned n=0;n<5000;++n){frames(1);if(state("ui_game")&28)saw_computer=true;if(saw_computer&&settled()&&(state("ui_game")&1)==unsigned(view))break;}
        Machine::check(saw_computer&&settled()&&board()==result,"alternating human/computer moves match independent legal oracle");
        Machine::check(state("ui_cursor")==reply.first,"cursor relocates to computer move's source square");
    }
    // Human special moves must drain extra-square redraws after the turn flips,
    // even though human input is now disabled. Check actual cartridge glyphs.
    auto extra_square=[&](unsigned square,unsigned piece){
        const unsigned banks[]={16,1,17,3,0,5,2,7,4,9,6,11,8,13,10,14,12,15};
        const unsigned base[]={1,118,235,352,469,0,117,234,351};
        const unsigned glyph[]={10,72,16,62,24,96,37,102};
        const unsigned color[]={8,74,3,0,28,79,35,92};
        const unsigned rook[]={90,90,60,60,60,60,60,126,126};
        const unsigned screen=view?63-square:square,col=screen%8,rank=screen/8*2;
        for(unsigned row=0;row<9;++row){
            unsigned bits=piece?rook[row]:0;if(col%4==1)bits<<=1;else if(col%4==0||col%4==3)bits>>=1;
            const unsigned bank=banks[rank+(row>=4)],offset=base[row]+glyph[col];
            Machine::check(m.ram[bank][offset]==(bits&255),"human special move redraws rook/captured-square glyph");
            Machine::check(m.ram[bank][col==3?1000:base[row]+color[col]]==unsigned(piece&8?14:0),"human special extra square retains ordinary piece color");
        }
    };
    for(unsigned mode=0;mode<4;++mode){
        const unsigned color=view?0:8;RulesBoard b{};b[4]=6;b[60]=14;
        unsigned from,to,ep=255,rook=0,landing=0,victim=0,rights=15;
        if(mode<2){from=view?4:60;to=mode==0?from+2:from-2;rook=mode==0?from+3:from-4;landing=(from+to)/2;b[rook]=uint8_t(color|2);rights&=~(view?3u:12u);}
        else{from=view?35:27;victim=mode==2?from-1:from+1;ep=victim;to=view?victim+8:victim-8;b[from]=uint8_t(color|1);b[victim]=uint8_t((color^8)|1);}
        wait();for(unsigned at=0;at<32;++at)m.riot[at]=uint8_t(b[at*2]|(b[at*2+1]<<4));
        state("ui_cursor")=uint8_t(from);state("ui_selected")=state("ui_last")=state("ui_last_to")=255;
        state("ui_ep")=uint8_t(ep);state("ui_joy")=255;state("ui_pending")=state("ui_promotion")=state("ui_reset")=0;
        state("ui_game")=uint8_t(view);state("ui_hover")=255;state("ui_valid")=0;
        state("flipped")=uint8_t(view);m.console_switches=view?247:255;
        state("refreshing")=1;state("rank")=state("startup_phase")=state("offset")=0;m.riot.at(sy.at("offset")-127)=0;
        frames(30);wait();fire();Machine::check(state("ui_selected")==from,"production human special-move selection");go(to);
        Machine::check(state("ui_valid")==0xc6,"production human castle/en-passant destination is legal");
        auto after_human=expected(b,{from,to},ep);auto reply=first(after_human,!view,rights,255);auto result=expected(after_human,reply,255);
        m.fire_button=0;frames(1);m.fire_button=255;bool saw_computer=false;
        for(unsigned n=0;n<5000;++n){frames(1);if(state("ui_game")&28)saw_computer=true;if(saw_computer&&settled()&&(state("ui_game")&1)==unsigned(view))break;}
        Machine::check(saw_computer&&settled()&&board()==result,"human castle/en-passant completes redraws and hands turn to computer");
        Machine::check(state("ui_cursor")==reply.first&&state("ui_selected")==255,"special move leaves usable cursor on computer reply's source");
        if(mode<2){extra_square(rook,0);extra_square(landing,color|2);}else{extra_square(victim,0);}
        const auto before=state("ui_cursor");tap(64);Machine::check(state("ui_cursor")!=before,"cursor responds after human special move and computer reply");
    }
    // Deliver mate through real human input, not just an already-terminal board.
    {
        RulesBoard b{};const unsigned from=view?41:22,to=view?49:14,king=view?56:7;
        b[view?42:21]=uint8_t(view?6:14);b[from]=uint8_t(view?5:13);b[king]=uint8_t(view?14:6);
        wait();for(unsigned at=0;at<32;++at)m.riot[at]=uint8_t(b[at*2]|(b[at*2+1]<<4));
        state("ui_cursor")=uint8_t(from);state("ui_selected")=state("ui_last")=state("ui_last_to")=state("ui_ep")=255;
        state("ui_joy")=255;state("ui_pending")=state("ui_promotion")=state("ui_reset")=0;
        state("ui_game")=uint8_t(view);state("ui_hover")=255;state("ui_valid")=0;state("flipped")=uint8_t(view);m.console_switches=view?247:255;
        state("refreshing")=1;state("rank")=state("startup_phase")=state("offset")=0;m.riot.at(sy.at("offset")-127)=0;
        frames(30);wait();fire();go(to);fire();wait();
        for(unsigned n=0;n<5000&&(!(state("ui_game")&2)||!settled());++n)frames(1);
        Machine::check((state("ui_game")&66)==66&&state("ui_promotion")==king&&board()==expected(b,{from,to},255),"real mating move reaches visible terminal result without computer reply");
    }
    // Force isolated production positions, then let the actual computer search.
    auto fixture=[&](RulesBoard b,bool black,unsigned ep=255,unsigned interrupt=0,bool human=false){
        const unsigned music_begin=mate_music+draw_music;
        wait();for(unsigned at=0;at<32;++at)m.riot[at]=uint8_t(b[at*2]|(b[at*2+1]<<4));
        state("ui_cursor")=27;state("ui_selected")=state("ui_last")=state("ui_last_to")=255;
        state("ui_ep")=uint8_t(ep);state("ui_joy")=255;state("ui_pending")=state("ui_promotion")=state("ui_reset")=0;
        state("ui_game")=uint8_t(black);state("ui_hover")=255;state("ui_valid")=0;
        const bool facing=human?black:!black;
        state("flipped")=uint8_t(facing);m.console_switches=facing?247:255;
        state("refreshing")=1;state("rank")=state("startup_phase")=state("offset")=0;m.riot.at(sy.at("offset")-127)=0;
        auto move=first(b,black,15,ep);auto result=human?b:expected(b,move,ep);
        for(unsigned n=0;n<30&&state("refreshing");++n)frames(1);
        Machine::check(!state("refreshing"),"bounded production fixture rebuild");
        for(unsigned n=0;n<10&&!(state("ui_game")&4);++n)frames(1);
        if(interrupt){
            Machine::check(state("ui_game")&4,"interrupt live computer search");
            if(interrupt==1){
                m.console_switches^=8;frames(30);wait();
                Machine::check(board()==b&&state("ui_cursor")==27&&state("ui_selected")==255&&!(state("ui_game")&28)&&(state("ui_game")&1)==unsigned(black),"view handoff aborts search, restores cursor and preserves turn/board");
            }else{
                m.console_switches&=254;frames(60);m.console_switches|=1;frames(30);wait();
                Machine::check((state("ui_reset")&2)&&!(state("ui_game")&28)&&state("ui_selected")==255,"RESET safely interrupts computer search into manual sandbox");
            }
            return;
        }
        // A pending human Fire/direction during thinking must not become an AI move.
        if(state("ui_game")&4){m.fire_button=0;m.joystick=127;frames(3);m.fire_button=255;m.joystick=255;}
        for(unsigned n=0;n<5000;++n){frames(1);if(settled()&&((state("ui_game")&2)||(human&&(state("ui_game")&32))||(state("ui_game")&1)!=unsigned(black)))break;}
        Machine::check(settled()&&board()==result,"computer fixture chooses independently predicted legal move");
        Machine::check(state("ui_cursor")==unsigned(move.first==64?27:move.first),"completed computer move relocates cursor to source; no-move result preserves cursor");
        Machine::check(bool(state("ui_game")&2)==(move.first==64),"no legal move stops computer without mutating board");
        if(move.first==64){
            unsigned king=64;for(unsigned at=0;at<64;++at)if(b[at]==(black?6:14))king=at;
            const bool mate=rules_attacked(b,king,black?0:8);
            Machine::check(bool(state("ui_game")&64)==mate&&state("ui_promotion")==king,"physical attack scan distinguishes mate from stalemate for either player");
            const unsigned banks[]={16,1,17,3,0,5,2,7,4,9,6,11,8,13,10,14,12,15};
            const unsigned base[]={1,118,235,352,469,0,117,234,351},glyph[]={10,72,16,62,24,96,37,102},color[]={8,74,3,0,28,79,35,92};
            const unsigned upright[]={24,24,126,126,24,60,24,60,126};
            auto verify_king=[&](){
            const unsigned screen=state("flipped")?63-king:king,col=screen%8,rank=screen/8*2;
            for(unsigned row=0;row<9;++row){
                unsigned bits=upright[row];
                if(mate){bits=0;if(row)for(unsigned y=0;y<8;++y)bits|=((upright[8-y]>>(8-row))&1)<<(7-y);}
                if(col%4==1)bits<<=1;else if(col%4==0||col%4==3)bits>>=1;
                const unsigned bank=banks[rank+(row>=4)];
                Machine::check(m.ram[bank][base[row]+glyph[col]]==(bits&255),"terminal king has rotated mate or upright stalemate artwork");
                Machine::check(m.ram[bank][col==3?1000:base[row]+color[col]]==unsigned(mate?0x46:0x22),"terminal king status color");
            }
            };
            verify_king();
            auto before=board();m.fire_button=0;m.joystick=127;frames(80);m.fire_button=255;m.joystick=255;
            Machine::check(board()==before&&(state("ui_game")&2)&&settled(),"terminal state remains stable and ignores move input");
            m.console_switches^=8;frames(30);wait();Machine::check(board()==before&&bool(state("ui_game")&64)==mate,"terminal result survives viewpoint flip");
            verify_king();
            m.console_switches^=8;frames(30);wait();verify_king();
            frames(160);Machine::check(state("ui_sound")==0&&audio_volume==0&&mate_music+draw_music-music_begin==128,"result tune plays once for 128 frames, survives flips, then becomes silent");
            const unsigned music_end=mate_music+draw_music;frames(32);Machine::check(mate_music+draw_music==music_end,"terminal tune does not restart");
        }
    };
    for(unsigned black=0;black<2;++black){
        RulesBoard promotion{};promotion[black?0:60]=14;promotion[black?62:63]=6;promotion[black?55:8]=uint8_t(black?1:9);fixture(promotion,black!=0);
        RulesBoard ep{};ep[black?0:60]=14;ep[black?63:4]=6;ep[black?35:27]=uint8_t(black?1:9);ep[black?34:26]=uint8_t(black?9:1);fixture(ep,black!=0,black?34:26);
    }
    RulesBoard stale{};stale[0]=6;stale[18]=14;stale[17]=13;fixture(stale,true);
    stale[17]=0;stale[9]=13;fixture(stale,true);
    for(unsigned black=0;black<2;++black)for(unsigned mate=0;mate<2;++mate){
        RulesBoard end{};end[black?0:63]=uint8_t(black?6:14);end[black?18:45]=uint8_t(black?14:6);end[black?(mate?9:17):(mate?54:46)]=uint8_t(black?13:5);
        fixture(end,black!=0,255,0,true);
        fixture(end,black!=0);
    }
    fixture(stale,true,255,1);
    fixture(stale,true,255,2);
    // RESET keeps the interactive promotion fixture in manual test mode.
    m.console_switches|=1;frames(60);wait();
    Machine::check(state("ui_reset")&2,"RESET enters manual promotion sandbox");
    auto b=board();frames(300);Machine::check(board()==b&&!(state("ui_game")&28),"sandbox does not launch computer");
    Machine::check(mate_music&&draw_music,"both terminal scores have been exercised");
    Machine::check(thinking_writes,"thinking writes beige BK during bounded work");
    // Exercise the actual palette-selection routine at every phase, including
    // two complete wraps. No legal-search duration is assumed by this test.
    const unsigned palette[]={0xf8,0xfa,0xf0,0xf2,0xf4,0xf6};
    for(unsigned phase=0;phase<256;++phase)for(unsigned flags:{4u,0u,32u,66u}){
        state("ui_game")=uint8_t(flags);state("ui_flash")=uint8_t(phase%96);
        m.drawing=false;m.ram_on=false;m.bank=4;m.riot[127]=0x17;m.riot[126]=0xff;
        cpu.SetS(0xfd);cpu.SetPC(uint16_t(sy.at("prepare_board")));unsigned background=0;
        for(unsigned n=0;cpu.GetPC()!=0x1800;++n){
            Machine::check(n<10000,"bounded board palette setup");m.writes.clear();const auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
            for(auto w:m.writes){if(w.first==9)background=w.second;if(w.first==2)m.clock+=(76-m.clock%76)%76;}
        }
        Machine::check(background==unsigned(flags==4?palette[(phase%96)>>4]:0xf8),"exact six-color thinking cycle, 16 frames per color, idle/human/mate beige restoration");
    }
    std::printf("computer CPU: view %u, three alternating turns, cancel, human castles/en-passant with extra-square pixels and responsive cursor, source-cursor relocation, promotion, mate/stalemate scores on either side, real mating input, rotated king, six-color thinking BK, RESET sandbox, %u stable periods: ok\n",unsigned(view),periods);
}
