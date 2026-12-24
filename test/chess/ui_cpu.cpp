// CC0-1.0. Independent 6507/3E integration oracle.
#define VCSC_CHESS_MACHINE_ONLY
#define VCSC_CHESS_ROM_BYTES 16384
#include "machine.hpp"
#include "ram_layout.hpp"
#include <map>
#include <regex>
#include <string>
#include "rules_oracle.hpp"
#include "navigation_oracle.hpp"
int main(int argc,char**argv){
    if(argc!=3&&argc!=4)return 2;
    const bool bishop_only=argc==4&&std::string(argv[3])=="--bishop-only";
    const bool selection_only=argc==4&&std::string(argv[3])=="--selection-only";
    const bool audio_only=argc==4&&std::string(argv[3])=="--audio-only";
    const bool hover_cache_only=argc==4&&std::string(argv[3])=="--hover-cache-only";
    const bool joystick_only=argc==4&&std::string(argv[3])=="--joystick-only";
    const bool focused=bishop_only||selection_only||audio_only||hover_cache_only||joystick_only;
    if(argc==4&&!focused)return 2;
    Machine m;Machine::active=&m;std::ifstream rom(argv[1],std::ios::binary);
    rom.read(reinterpret_cast<char*>(m.rom.data()),m.rom.size());Machine::check(rom.gcount()==16384,"ROM size");
    std::map<std::string,unsigned> sy;std::ifstream map(argv[2]);std::string line;std::smatch match;
    const std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");
    while(std::getline(map,line))if(std::regex_search(line,match,symbol))sy[match[2]]=std::stoul(match[1],nullptr,16);
    auto state=[&](const char*n)->uint8_t&{return m.riot.at(sy.at(n)-128);};
    m.set_board_address(sy.at("board"));
    mos6502 cpu(Machine::rd,Machine::wr,Machine::tick);cpu.Reset();uint64_t cycles=0,store_start=0,max_store=0,last_frame=0;unsigned boards=0,periods=0;
    bool previous_board=false,solid_frame=false;std::vector<unsigned> tones,volumes,controls;unsigned volume=0,control=0;
    unsigned bar_level=0,last_bar_level=0,bar_writes=16,bar_frames=0,bar_steps=0,pf_ink=0,rules_calls=0;
    auto frames=[&](unsigned n){const unsigned target=m.frames+n;unsigned instructions=0;
        while(m.frames<target){
            if(++instructions>=20000000){std::fprintf(stderr,"stalled pc=%04x bank=%u ram=%u frame=%u rank=%u phase=%u offset=%u\n",cpu.GetPC(),m.bank,m.ram_bank,m.frames,state("rank"),state("startup_phase"),state("offset"));Machine::check(false,"bounded frame work");}
             const unsigned pc=cpu.GetPC()&8191;
             if(!m.ram_on&&m.bank==6&&pc==sy.at("ui_rules_step"))++rules_calls;
             if(!m.ram_on&&m.bank==1&&pc==sy.at("ir_splash_progress")){
                 Machine::check(pf_ink==Machine::progress_blue,"opening progress blue matches ordinary blank ink");
                Machine::check(bar_writes==16,"complete eight-line splash bar");
                bar_level=state("ui_repeat");
                Machine::check(bar_level<=16&&bar_level>=last_bar_level&&bar_level<=last_bar_level+1,"splash progress never retreats or skips cells");
                if(bar_level!=last_bar_level)++bar_steps;
                last_bar_level=bar_level;bar_writes=0;++bar_frames;
            }
            if(pc==sy.at("draw_board")){++boards;}
            if(pc==sy.at("ui_store"))store_start=m.clock;
            if(store_start&&pc>=0x1800&&m.read(pc)==0x60){max_store=std::max(max_store,m.clock-store_start);store_start=0;}
            if(m.read(pc)==0x91){
                const unsigned zp=m.read(pc+1),base=m.read(zp)|(m.read(uint8_t(zp+1))<<8),dest=base+cpu.GetY();
                if(dest>=0x1400&&dest<0x1800)Machine::check((base&255)+cpu.GetY()<256,"3E patch writes must not page-cross (dummy-read corruption)");
            }
            m.writes.clear();auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
             for(auto w:m.writes){
                 if(w.first==8)pf_ink=w.second;
                if(bar_writes<16&&(w.first==14||w.first==15)){
                    const unsigned expected=w.first==14?(bar_level>=8?255:(255u<<(8-bar_level))&255):(bar_level<=8?0:(1u<<(bar_level-8))-1);
                    Machine::check(w.first==(bar_writes%2?15u:14u)&&w.second==expected,"actual TIA splash bar matches monotonic progress");++bar_writes;
                }
                if(w.first==0x19)volume=w.second;
                if(w.first==0x15)control=w.second;
                if(w.first==0x17&&volume){tones.push_back(w.second);volumes.push_back(volume);controls.push_back(control);}
                if(w.first==2)m.clock+=(76-m.clock%76)%76;
                if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};m.timer=true;m.timer_start=m.clock;m.loaded=w.second;m.divisor=d[w.first-0x294];}
                if(w.first==1){
                    if(!(w.second&2))solid_frame=(state("ui_game")&68)==4;
                    m.drawing=boards&&!(w.second&2)&&!state("refreshing")&&!solid_frame;
                }
                if(w.first==0){bool next=w.second&2;if(next&&!m.sync){
                    const bool board=boards&&!state("refreshing")&&!solid_frame;
                    if(board&&previous_board){
                        if(m.clock-last_frame!=264*76)std::fprintf(stderr,"frame %u period %llu dirty %u phase %u\n",m.frames,static_cast<unsigned long long>(m.clock-last_frame),state("ui_dirty"),state("startup_phase"));
                        Machine::check(m.clock-last_frame==264*76,"stable independent CPU board period");++periods;
                    }
                    previous_board=board;last_frame=m.clock;++m.frames;
                }m.sync=next;}
            }
        }
    };
    auto pending=[&](){return state("ui_dirty")!=255||(state("ui_ep")>=64&&state("ui_ep")!=255)||(state("ui_pending")==1&&state("ui_selected")!=255&&state("ui_valid")==0xc6);};
    auto settle=[&](){for(unsigned i=0;i<160&&pending();++i)frames(1);if(pending())std::fprintf(stderr,"patch timeout frame%u game%u dirty%u next%u phase%u valid%u selected%u cursor%u ep%u pending%u rank%u\n",m.frames,state("ui_game"),state("ui_dirty"),state("ui_dirty_next"),state("startup_phase"),state("ui_valid"),state("ui_selected"),state("ui_cursor"),state("ui_ep"),state("ui_pending"),state("rank"));Machine::check(!pending(),"bounded live patch queue, including special moves");};
    auto direction=[&](unsigned bit){m.joystick=uint8_t(255^bit);frames(1);m.joystick=255;frames(16);settle();};
    auto fire=[&](){m.fire_button=0;frames(1);m.fire_button=255;frames(16);settle();};
    NavigationOracle navigation;
    auto go=[&](unsigned square){
        if(state("ui_selected")!=255){const unsigned from=state("ui_selected"),piece=(m.board_data()[from/2]>>(4*(from&1)))&7;const unsigned bits[]={16,32,64,128,80,144,96,160};
            for(auto d:navigation.path(from,state("ui_cursor"),square,piece,state("flipped")!=0))direction(bits[d]);
            return;}
        while(state("ui_cursor")/8!=square/8)direction(state("ui_cursor")/8>square/8?(state("flipped")?32:16):(state("flipped")?16:32));
        while(state("ui_cursor")%8!=square%8)direction(state("ui_cursor")%8>square%8?(state("flipped")?128:64):(state("flipped")?64:128));
    };
    // Independent operand locations for the rescheduled 114-byte pair.
    const unsigned glyph[]={8,69,16,4,24,83,37,91};
    const unsigned color[]={12,73,2,57,28,89,35,101};
    const unsigned art[8][9]={
        {0,0,0,0,0,0,0,0,0},{0,0,0,24,60,60,24,60,126},
        {90,90,60,60,60,60,60,126,126},{28,62,126,110,30,62,60,126,126},
        {16,48,52,60,60,24,24,60,126},{24,90,60,24,24,60,24,60,126},
        {24,24,126,126,24,60,24,60,126},{0,102,66,24,60,24,66,102,0}};
    unsigned checks=0;
    auto verify=[&](){settle();const bool hidden=state("ui_flash")&128;
        bool movable=false;
        if(state("ui_selected")==255){
            RulesBoard b{};for(unsigned at=0;at<64;++at)b[at]=uint8_t((m.board_data()[at/2]>>(4*(at&1)))&15);
            for(unsigned to=0;to<64&&!movable;++to)movable=rules_legal(b,state("ui_cursor"),to,state("flipped")!=0,state("ui_joy")&15,state("ui_ep"),state("ui_reset")&2);
            Machine::check(state("ui_valid")==unsigned(movable?0xc6:0x46),"hover availability matches independent full legal-move search");
        }
        for(unsigned square=0;square<64;++square){
            const unsigned screen=state("flipped")?63-square:square,col=screen%8,rank=screen/8*2;
            const unsigned piece=(m.board_data()[square/2]>>(4*(square&1)))&15;
            unsigned tint=piece?piece&8?14:0:Machine::progress_blue;
            if(state("ui_last")!=255&&square==state("ui_last_to"))tint=state("ui_last")&64?0x8e:0x80;
            const unsigned selected=state("ui_selected"),cursor=state("ui_cursor");
            const unsigned carried=selected==255?0:(m.board_data()[selected/2]>>(4*(selected&1)))&7;
            const bool overlay=square==cursor&&selected!=255;
            if(square==selected)tint=(square!=cursor||hidden)?(piece&8?0x8e:0x80):0xc6;
            if(square==cursor&&square!=selected){
                if(overlay)tint=state("ui_valid");
                else if(!hidden){
                     tint=!(piece&7)?0x46:state("ui_valid");
                    if(!(piece&7)&&state("ui_last")!=255&&square==(state("ui_last")&63))tint=state("ui_last_to")==255?0x46:(state("ui_last")&64?0x8e:0x80);
                }
            }
            for(unsigned row=0;row<9;++row){
                const unsigned row_tint=tint;
                unsigned kind=piece&7;
                if(square==selected)kind=(square!=cursor||hidden)?7:piece&7;
                else if(overlay)kind=state("ui_promotion")&&state("ui_valid")==0xc6?state("ui_promotion"):carried;
                else if(!hidden&&square==cursor)kind=7;
                unsigned bits=art[kind][row];
                if(col%4==1)bits<<=1;else if(col%4==0||col%4==3)bits>>=1;
                const unsigned bank=render_bank(rank,row),offset=render_offset(rank,row)+glyph[col];
                if(m.ram[bank][offset]!=(bits&255))std::fprintf(stderr,"glyph square%u row%u actual%02x expected%02x cursor%u hidden%u frame%u\n",square,row,m.ram[bank][offset],bits&255,state("ui_cursor"),hidden,m.frames);
                Machine::check(m.ram[bank][offset]==(bits&255),"full nine-row live artwork without source stipple");
                const unsigned at=render_offset(rank,row)+color[col];
                if(m.ram[bank][at]!=row_tint)std::fprintf(stderr,"color square%u row%u actual%02x expected%02x frame%u\n",square,row,m.ram[bank][at],row_tint,m.frames);
                Machine::check(m.ram[bank][at]==row_tint,"whole-glyph blink ink without selected stripes and unchanged neighbors");++checks;
            }
        }
    };
    auto flip=[&](bool view){const unsigned cursor=state("ui_cursor"),selected=state("ui_selected"),last=state("ui_last"),to=state("ui_last_to");
        m.console_switches=view?247:255;unsigned elapsed=0;
        do{frames(1);++elapsed;}while(elapsed<25&&(state("flipped")!=view||state("refreshing")));
        Machine::check(elapsed<=24&&state("flipped")==view&&!state("refreshing"),"bounded fast flip");
        Machine::check(cursor==state("ui_cursor")&&selected==state("ui_selected")&&last==state("ui_last")&&to==state("ui_last_to"),"flip preserves logical state");verify();
    };
    auto blink=[&](){bool seen[2]={false,false};for(unsigned i=0;i<110;++i){frames(1);if(state("ui_dirty")==255){seen[!!(state("ui_flash")&128)]=true;verify();}}Machine::check(seen[0]&&seen[1],"both live flash phases");};
    frames(1000);
    Machine::check(bar_frames>100&&bar_steps==16&&last_bar_level==16&&bar_writes==16,"splash visibly fills all sixteen cells before gameplay");
    std::printf("Splash progress: %u displayed frames, all 16 cells in order, no backwards steps: ok\n",bar_frames);
    if(joystick_only){
        unsigned presses=0;
        for(unsigned view=0;view<2;++view){
            state("ui_game")=128;state("ui_reset")=2;m.console_switches=view?247:255;frames(40);settle();
            state("ui_game")=uint8_t(view);state("ui_reset")=0;state("ui_check")=192;
            for(unsigned n=0;n<1200&&(state("ui_game")&36)!=32;++n)frames(1);
            Machine::check((state("ui_game")&36)==32,"joystick timing uses the normal cached human-turn input path");settle();
            for(unsigned bit:{16u,32u,64u,128u})for(unsigned hold:{1u,4u,8u,12u,18u})for(unsigned phase:{0u,1u,3u,5u,7u}){
                go(27);settle();frames(24);
                state("ui_flash")=32;state("ui_dirty")=27;state("ui_valid")=70;state("startup_phase")=0;
                frames(phase);const unsigned from=state("ui_cursor");
                m.joystick=uint8_t(255^bit);frames(hold);m.joystick=255;frames(60);settle();
                const int delta=(bit==16?-8:bit==32?8:bit==64?-1:1)*(view?-1:1);
                if(state("ui_cursor")!=unsigned(int(from)+delta))std::fprintf(stderr,"joystick view%u bit%u hold%u phase%u from%u got%u expected%d\n",view,bit,hold,phase,from,state("ui_cursor"),int(from)+delta);
                Machine::check(state("ui_cursor")==unsigned(int(from)+delta),"short joystick press moves exactly once across redraw phases");++presses;
            }
            go(27);settle();frames(24);unsigned previous=state("ui_cursor");std::vector<unsigned> steps;
            m.joystick=127;
            for(unsigned n=0;n<120;++n){frames(1);if(state("ui_cursor")!=previous){steps.push_back(m.frames);previous=state("ui_cursor");}}
            m.joystick=255;frames(40);settle();
            Machine::check(steps.size()>=3,"holding a direction still auto-repeats");
            Machine::check(steps[1]-steps[0]>=20,"first repeat waits a full twenty frames after the initial step");
            for(unsigned i=2;i<steps.size();++i)Machine::check(steps[i]-steps[i-1]>=8,"held repeats retain their eight-frame minimum across redraws");
            const unsigned stopped=state("ui_cursor");frames(60);Machine::check(state("ui_cursor")==stopped,"release stops auto-repeat without phantom queued movement");
        }
        std::printf("Joystick CPU: %u short presses, both views, four directions, redraw phase sweep, initial/repeat delays and release: ok\n",presses);return 0;
    }
    if(hover_cache_only){
        for(unsigned view=0;view<2;++view){
            state("ui_game")=128;m.console_switches=view?247:255;frames(40);settle();
            RulesBoard b{};b[4]=6;b[60]=14;
            const unsigned queen=view?0:56;b[queen]=uint8_t(view?5:13);b[view?12:52]=uint8_t(view?10:2);
            for(unsigned i=0;i<32;++i)m.board_data()[i]=uint8_t(b[2*i]|(b[2*i+1]<<4));
            state("ui_game")=uint8_t(view);state("ui_reset")=0;state("ui_check")=192;
            state("ui_valid")=0;state("ui_hover")=255;state("ui_selected")=255;state("ui_cursor")=uint8_t(queen+1);
            state("ui_pending")=0;state("ui_last")=state("ui_last_to")=state("ui_ep")=255;
            state("ui_dirty")=state("ui_dirty_next")=255;state("ui_joy")=240;
            state("flipped")=uint8_t(view);state("refreshing")=1;state("rank")=state("offset")=state("startup_phase")=0;
            m.riot.at(sy.at("offset")-127)=0;
            unsigned elapsed=0;do{frames(1);++elapsed;}while(elapsed<1200&&(state("refreshing")||(state("ui_game")&36)!=32));
            Machine::check(elapsed<1200,"bounded complete human-turn mobility precomputation");settle();
            for(unsigned from=0;from<64;++from){
                bool legal=false;
                if((b[from]&7)&&bool(b[from]&8)!=bool(view))for(unsigned to=0;to<64&&!legal;++to)legal=rules_legal(b,from,to,view!=0,0,255,false);
                Machine::check(m.ram[9][384+from]==unsigned(legal?198:70),"all 64 cached source colors match independent king-safe legality");
            }
            const unsigned before=rules_calls;
            for(unsigned revisit=0;revisit<3;++revisit){
                const unsigned start=m.frames;direction(view?128:64);
                Machine::check(m.frames-start<=24&&state("ui_cursor")==queen&&state("ui_valid")==70,"checked immobile queen cursor/red highlight is bounded on first visit and revisits");
                Machine::check(state("ui_selected")==255&&rules_calls==before,"hover uses cache without running the legal-move validator");
                direction(view?64:128);
            }
            std::printf("Hover cache: view %u, 64 exact source colors, three responsive immobile-queen visits, zero hover rule calls: ok\n",view);
        }
        return 0;
    }
    if(audio_only){
        auto clear_audio=[&](){tones.clear();controls.clear();volumes.clear();};
        auto buzz=[&](unsigned length){
            Machine::check(tones.size()==length&&controls==std::vector<unsigned>(length,8)&&volumes==std::vector<unsigned>(length,4)&&volume==0,"low rejection/check buzz duration, waveform, volume and final silence");
            for(auto pitch:tones)Machine::check(pitch==24||pitch==28,"low buzz divider");
        };
        for(unsigned view=0;view<2;++view){
            state("ui_game")=128;m.console_switches=view?247:255;frames(40);
            for(unsigned square:{view?56u:0u,view?0u:56u}){
                go(square);frames(100);Machine::check(state("ui_valid")!=198,"opponent or immobile rook cannot be picked up");
                clear_audio();m.fire_button=0;frames(80);m.fire_button=255;frames(20);
                Machine::check(state("ui_selected")==255,"rejected pickup leaves selection empty");buzz(12);
            }
        }
        for(unsigned view=0;view<2;++view){
            state("ui_game")=128;m.console_switches=view?247:255;frames(40);settle();
            for(unsigned i=0;i<32;++i)m.board_data()[i]=0;
            auto piece=[&](unsigned square,unsigned kind){m.board_data()[square/2]|=uint8_t(kind<<(4*(square&1)));};
            piece(4,6);piece(60,14);piece(view?12:52,view?10:2);
            state("ui_game")=uint8_t(view);state("ui_reset")=0;state("ui_check")=192;
            state("ui_valid")=0;state("ui_hover")=255;state("ui_selected")=255;
            state("ui_dirty")=255;state("ui_dirty_next")=255;state("ui_ep")=255;
            state("ui_pending")=0;state("ui_sound")=0;clear_audio();frames(600);
            Machine::check(state("ui_check")==unsigned(view?4:60),"independent rook position detects the human king in check");buzz(31);
            clear_audio();frames(120);Machine::check(tones.empty(),"check buzz plays once, not continuously while checked");
        }
        // Execute the production audio worker once per simulated audio frame,
        // holding every thinking/handoff phase longer than either whole cue.
        Machine probe;probe.rom=m.rom;Machine::active=&probe;
        mos6502 audio_cpu(Machine::rd,Machine::wr,Machine::tick);uint64_t audio_cycles=0;
        auto audio_state=[&](const char*n)->uint8_t&{return probe.riot.at(sy.at(n)-128);};
        unsigned audio_volume=0;std::vector<unsigned> deferred_tones;
        auto audio_frame=[&](){
            probe.bank=6;probe.ram_on=false;probe.riot[127]=0x17;probe.riot[126]=0xff;
            audio_cpu.SetS(0xfd);audio_cpu.SetPC(uint16_t(sy.at("ui_audio")));
            for(unsigned n=0;audio_cpu.GetPC()!=0x1800;++n){
                Machine::check(n<200,"bounded production audio worker");probe.writes.clear();const auto before=audio_cycles;
                audio_cpu.Run(1,audio_cycles,mos6502::INST_COUNT);probe.clock+=audio_cycles-before;
                for(auto w:probe.writes){if(w.first==0x19)audio_volume=w.second;if(w.first==0x17)deferred_tones.push_back(w.second);}
            }
        };
        for(unsigned view=0;view<2;++view)for(unsigned cue:{88u,127u}){
            audio_state("ui_sound")=uint8_t(cue);audio_volume=4;deferred_tones.clear();
            for(unsigned phase:{4u,12u,20u,36u,64u}){
                audio_state("ui_game")=uint8_t(phase|view);
                for(unsigned n=0;n<80;++n){audio_frame();
                    Machine::check(audio_volume==0&&deferred_tones.empty()&&audio_state("ui_sound")==cue,"thinking stays silent and preserves the entire queued placement/check cue");}
            }
            audio_state("ui_game")=uint8_t(32|view);
            const unsigned duration=cue==88?24:31;
            for(unsigned n=0;n<duration;++n){audio_frame();Machine::check(audio_volume==4,"queued cue plays at full volume after response caching");}
            Machine::check(deferred_tones.size()==duration&&audio_state("ui_sound")==0,"queued cue retains its full duration after thinking");
            for(unsigned n=0;n<duration;++n)Machine::check(cue==88?deferred_tones[n]==8+n:(deferred_tones[n]==24||deferred_tones[n]==28),"deferred placement sweep and check buzz retain their distinct pitches");
            audio_frame();Machine::check(audio_volume==0,"deferred cue ends in silence");
        }
        Machine::active=&m;
        std::puts("Audio CPU: both views, rejected ownership/immobility, held-Fire edge, 31-frame low check buzz, silent thinking and full deferred cues: ok");return 0;
    }
    if(!focused){
    verify();go(51);tones.clear();fire();frames(32);Machine::check(state("ui_selected")==51,"real-input white selection");
    Machine::check(tones.size()==24&&volume==0,"selection sweep duration");for(unsigned i=0;i<24;++i)Machine::check(tones[i]==24-i,"rising selection pitch");
    tones.clear();controls.clear();volumes.clear();direction(32);
    Machine::check(state("ui_cursor")==51&&state("ui_selected")==51,"unavailable pawn direction preserves cursor and selection");
    Machine::check(tones.size()==8&&controls==std::vector<unsigned>(8,8)&&volumes==std::vector<unsigned>(8,4)&&volume==0,"blocked graph direction gives a brief eight-frame buzz");
    go(35);direction(64);Machine::check(state("ui_cursor")==42,"pawn double-forward Left selects left capture");
    go(35);direction(128);Machine::check(state("ui_cursor")==44,"pawn double-forward Right selects right capture");
    go(51);
    blink();flip(true);flip(false);
    tones.clear();volumes.clear();controls.clear();fire();Machine::check(state("ui_selected")==255,"cancel selection");
    Machine::check(tones==std::vector<unsigned>(6,12)&&volumes==std::vector<unsigned>(6,3),"accepted neutral cancellation sound");
    fire();go(43);Machine::check(state("ui_valid")==198,"legal destination green");blink();tones.clear();fire();frames(32);verify();
    Machine::check(tones.size()==24&&volume==0,"placement sweep duration");for(unsigned i=0;i<24;++i)Machine::check(tones[i]==8+i,"falling placement pitch");
    Machine::check(state("ui_last")==115&&state("ui_last_to")==43,"white move metadata");
    go(42);verify();flip(true);go(10);fire();go(18);fire();verify();
    Machine::check(state("ui_last")==10&&state("ui_last_to")==18,"black move replaces both marks");
    go(1);fire();go(11);tones.clear();controls.clear();volumes.clear();fire();
    Machine::check(state("ui_selected")==1&&state("ui_last")==10,"illegal drop preserves selection and marks");
    Machine::check(tones.size()==12&&controls==std::vector<unsigned>(12,8)&&volumes==std::vector<unsigned>(12,4),"accepted rejection buzz");
    go(1);fire();flip(false);
    // Every file exercises live glyph/color writes, blinking, and retained
    // source/destination tints while the cursor visits their neighbors.
    for(unsigned file=0;file<8;++file){if(file==3)continue;go(48+file);fire();go(40+file);verify();fire();verify();flip(true);flip(false);}
    for(unsigned view=0;view<2;++view){
        if(state("flipped")!=view)flip(view!=0);
        // Include an active selection, and hold Fire through the reset.
        go(view?8:40);fire();m.fire_button=0;m.console_switches&=254;frames(50);settle();
        Machine::check((state("ui_reset")&3)==1,"held RESET restores opening only once");
        Machine::check(state("flipped")==view&&state("ui_selected")==255&&state("ui_last")==255&&state("ui_last_to")==255&&state("ui_ep")==255&&state("ui_pending")==0&&state("ui_sound")==0,"RESET clears controller and move history while preserving view");
        Machine::check((state("ui_joy")&15)==15&&state("ui_cursor")==27,"RESET restores castling rights and startup cursor");
        const unsigned opening[]={0x32,0x54,0x46,0x23,0x11,0x11,0x11,0x11,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0x99,0x99,0x99,0x99,0xba,0xdc,0xce,0xab};
        for(unsigned at=0;at<32;++at)Machine::check(m.board_data()[at]==opening[at],"RESET always restores complete opening board");
        verify();m.fire_button=255;m.console_switches|=1;frames(2);
        flip(!view);flip(view!=0);Machine::check(state("ui_reset")==0,"view changes do not enable a promotion sandbox");
        m.console_switches&=254;frames(50);settle();verify();
        Machine::check(state("ui_reset")==1&&(state("ui_joy")&15)==15,"next RESET restores standard setup and castling rights");
        for(unsigned at=0;at<32;++at)Machine::check(m.board_data()[at]==opening[at],"second RESET restores complete opening board");
        m.console_switches|=1;frames(2);
    }
    std::puts("RESET: both views, held-switch debounce, opening-only boards, held Fire, cleared selection/history and flip preservation: ok");
    }
    auto fixture=[&](const RulesBoard& b,bool black,unsigned rights=15,unsigned ep=255){
        settle();for(unsigned i=0;i<32;++i)m.board_data()[i]=uint8_t(b[i*2]|(b[i*2+1]<<4));
        state("ui_last")=state("ui_last_to")=state("ui_selected")=255;state("ui_cursor")=27;
        state("ui_ep")=uint8_t(ep);state("ui_joy")=uint8_t(240|rights);state("ui_pending")=0;state("ui_valid")=0;state("ui_flash")=32;
        state("ui_promotion")=state("ui_reset")=0;state("ui_hover")=255;
        if(focused){state("ui_game")=128;state("ui_reset")=2;}
        state("flipped")=uint8_t(black);m.console_switches=black?247:255;state("refreshing")=1;state("rank")=state("offset")=state("startup_phase")=0;
        m.riot.at(sy.at("offset")-127)=0;
        for(unsigned i=0;i<25&&state("refreshing");++i)frames(1);
        Machine::check(!state("refreshing"),"bounded special fixture rebuild");verify();
    };
    auto piece_at=[&](unsigned at)->unsigned{return (m.board_data()[at/2]>>(4*(at&1)))&15;};
    for(unsigned black=0;black<2;++black){
        RulesBoard opening{};const unsigned back[]={2,3,4,5,6,4,3,2};
        for(unsigned file=0;file<8;++file){opening[file]=uint8_t(back[file]);opening[8+file]=1;opening[48+file]=9;opening[56+file]=uint8_t(back[file]|8);}
        fixture(opening,black!=0);
        for(unsigned file=0;file<8;++file){
            const unsigned home=(black?0:56)+file;go(home);verify();blink();
            const bool can_move=file==1||file==6;
            Machine::check(state("ui_valid")==unsigned(can_move?0xc6:0x46),"opening hover: only knights can move from back rank");
            fire();Machine::check(state("ui_selected")==unsigned(can_move?home:255),"blocked opening pieces cannot be selected");if(can_move)fire();
            go((black?8:48)+file);verify();Machine::check(state("ui_valid")==0xc6,"opening pawns have legal moves");
        }
        RulesBoard pinned{};const unsigned from=black?12:52;
        pinned[4]=6;pinned[60]=14;pinned[from]=uint8_t((black?0:8)|3);pinned[black?60:4]=uint8_t((black?8:0)|2);pinned[black?63:0]=uint8_t((black?8:0)|6);
        fixture(pinned,black!=0);go(from);verify();blink();
        Machine::check(state("ui_valid")==0x46,"pinned knight with pseudo-legal moves but no king-safe move stays red X");
        fire();Machine::check(state("ui_selected")==255,"pinned immobile piece cannot be selected");
    }
    std::puts("Hover mobility: every opening piece and pawn in both views, blocked selection, and king-safety-pinned knights: ok");
    if(!bishop_only)for(unsigned black=0;black<2;++black)for(unsigned type=1;type<=6;++type){
        RulesBoard b{};b[4]=6;b[60]=14;const unsigned color=black?0:8;
        if(type==6)b[black?4:60]=0;
        b[27]=uint8_t(color|type);fixture(b,black!=0);go(28);go(27);verify();blink();
        Machine::check(state("ui_selected")==255,"hovering over an owned piece does not select it");
        const unsigned target=unsigned(27+(black?1:-1)*(type==3?17:type==4?9:8));
        fire();verify();blink();go(target);verify();blink();
        Machine::check(piece_at(27)==(color|type)&&!piece_at(target),"carried cursor and blinking source do not mutate the board");
        go(27);verify();blink();fire();verify();blink();
    }
    std::puts("Piece cursor: all six kinds and both colors, normal-color idle pieces, source blink while occupied and solid blue X while away, carried legal/illegal glyphs and cancellation: ok");
    if(selection_only){
        for(unsigned view=0;view<2;++view){
            RulesBoard b{};b[4]=6;b[60]=14;b[28]=uint8_t(view?2:10);fixture(b,view!=0);
            state("ui_last")=uint8_t(27|(view?0:64));state("ui_last_to")=28;
            state("ui_dirty")=27;state("ui_dirty_next")=28;state("ui_valid")=0;settle();verify();
            direction(64);verify();
            Machine::check(state("ui_last_to")==255,"origin departure retires the move accent");
            go(27);verify();frames(80);verify();
            Machine::check(state("ui_last")==unsigned(27|(view?0:64)),"revisited empty origin retains move history but shows an unselectable red X");
        }
        std::printf("Selection CPU: both phases, all six pieces and both views, revisited-origin red ink, %u pixel/ink checks: ok\n",checks);return 0;
    }
    for(unsigned black=0;black<2;++black){
        RulesBoard b{};b[4]=6;b[60]=14;const unsigned source=black?2:61,color=black?0:8;
        b[source]=uint8_t(color|3);fixture(b,black!=0);go(source);fire();frames(32);
        direction(16);
        Machine::check(state("ui_cursor")==unsigned(black?source+8:source-8)&&state("ui_selected")==source,"knight Up enters cardinal stage in either view");
        Machine::check(state("ui_valid")!=0xc6,"knight cardinal intermediate square is illegal");
        fire();Machine::check(state("ui_selected")==source&&piece_at(source)==(color|3),"Fire rejects knight intermediate square without committing");
        direction(64);
        Machine::check(state("ui_cursor")==unsigned(black?source+17:source-17)&&state("ui_valid")==0xc6,"knight Up then Left reaches legal L-shaped destination in either view");
        go(source);direction(128);
        Machine::check(state("ui_cursor")==unsigned(black?source-1:source+1),"knight Right enters horizontal cardinal stage");
        direction(16);
        Machine::check(state("ui_cursor")==unsigned(black?source+6:source-6)&&state("ui_valid")==0xc6,"knight Right then Up reaches the other L-shaped destination");
        go(source);tones.clear();controls.clear();direction(32);
        Machine::check(state("ui_cursor")==source&&tones.size()==8,"off-board knight stage buzzes without an alternate jump");
        fire();verify();
        Machine::check(state("ui_selected")==255&&piece_at(source)==(color|3),"knight staging and cancellation preserve the gameplay board");
    }
    std::puts("Knight CPU: both views, cardinal staging, illegal Fire rejection, both L-shaped entry paths, boundary buzz and cancellation: ok");
    for(unsigned black=0;black<2;++black){
        RulesBoard b{};b[4]=6;b[60]=14;const unsigned source=black?2:61,color=black?0:8;
        b[source]=uint8_t(color|4);fixture(b,black!=0);go(source);fire();frames(32);
        const unsigned target=black?source+9:source-9;
        tones.clear();controls.clear();direction(16);
        Machine::check(state("ui_cursor")==unsigned(black?source+8:source-8)&&state("ui_selected")==source,"bishop cardinal input reaches intermediate square in either view");
        Machine::check(state("ui_valid")!=0xc6,"bishop cardinal intermediate square is illegal");
        fire();Machine::check(state("ui_selected")==source&&piece_at(source)==(color|4),"Fire rejects bishop intermediate square without committing");
        direction(64);
        Machine::check(state("ui_cursor")==target,"bishop perpendicular input joins diagonal in either view");
        direction(16);Machine::check(state("ui_cursor")==unsigned(black?target+9:target-9),"bishop cardinal input advances along diagonal");
        go(source);tones.clear();controls.clear();direction(32);
        Machine::check(state("ui_cursor")==source&&tones.size()==8,"off-board bishop cardinal target buzzes without switching rays");
        go(source);fire();verify();
    }
    if(bishop_only){std::puts("Bishop CPU: both views, cardinal staging, illegal Fire rejection, diagonal travel, boundary buzz and cancellation: ok");return 0;}
    auto move=[&](unsigned from,unsigned to){go(from);fire();Machine::check(state("ui_selected")==from,"special fixture real selection");go(to);if(state("ui_valid")!=0xc6)std::fprintf(stderr,"integration move %u -> %u invalid, selected%u cursor%u rights%x ep%u\n",from,to,state("ui_selected"),state("ui_cursor"),state("ui_joy")&15,state("ui_ep"));Machine::check(state("ui_valid")==0xc6,"special fixture legal destination");fire();verify();Machine::check(state("ui_selected")==255&&state("ui_cursor")==from,"special move completed with cursor on source");};
    for(unsigned black=0;black<2;++black)for(unsigned kingside=0;kingside<2;++kingside){
        const unsigned home=black?4:60,color=black?0:8,rook=home+(kingside?3:-4),landing=home+(kingside?1:-1),destination=home+(kingside?2:-2);
        RulesBoard b{};b[home]=uint8_t(color|6);b[rook]=uint8_t(color|2);b[black?60:4]=uint8_t((color^8)|6);
        fixture(b,black!=0);go(home);fire();go(destination);verify();blink();
        flip(!black);flip(black!=0);Machine::check(state("ui_valid")==0xc6,"castle remains legal after flip round trip");fire();verify();
        Machine::check(!piece_at(home)&&!piece_at(rook)&&piece_at(destination)==(color|6)&&piece_at(landing)==(color|2),"castling relocates both pieces and redraws all four squares");
        Machine::check(!(state("ui_joy")&(black?3:12)),"castling consumes both king rights");flip(!black);flip(black!=0);verify();
        fixture(b,black!=0);move(rook,rook+(black?8:-8));move(rook+(black?8:-8),rook);
        go(home);fire();go(destination);Machine::check(state("ui_valid")==0x46,"returning rook does not restore castling rights");go(home);fire();
        fixture(b,black!=0);move(home,home+(black?8:-8));move(home+(black?8:-8),home);
        go(home);fire();go(destination);Machine::check(state("ui_valid")==0x46,"returning king does not restore castling rights");go(home);fire();
        const unsigned attacker=rook+(black?8:-8);b[attacker]=uint8_t((color^8)|2);
        fixture(b,!black);move(attacker,rook);
        Machine::check(!(state("ui_joy")&((black?1u:4u)*(kingside?2u:1u))),"capturing original rook revokes its castling right");
    }
    for(unsigned black=0;black<2;++black)for(int dx:{-1,1}){
        const unsigned color=black?0:8,from=black?35:27,victim=unsigned(int(from)+dx),to=unsigned(int(victim)+(black?8:-8));
        RulesBoard b{};b[60]=14;b[4]=6;b[from]=uint8_t(color|1);b[victim]=uint8_t((color^8)|1);
        fixture(b,black!=0,15,victim);go(from);fire();go(to);Machine::check(state("ui_valid")==0xc6,"en passant legal before cancellation");
        go(from+(black?16:-16));fire();Machine::check(state("ui_selected")==from&&state("ui_ep")==victim,"rejected move preserves en passant opportunity");go(from);fire();
        Machine::check(state("ui_ep")==victim,"cancel does not expire en passant");flip(!black);flip(black!=0);move(from,to);
        Machine::check(!piece_at(from)&&!piece_at(victim)&&piece_at(to)==(color|1)&&state("ui_ep")==255,"en passant removes captured pawn and redraws all three squares");flip(!black);flip(black!=0);verify();
        fixture(b,black!=0,15,victim);const unsigned king=black?4:60;move(king,king+(black?8:-8));
        Machine::check(state("ui_ep")==255,"other successful move expires en passant");go(from);fire();go(to);Machine::check(state("ui_valid")==0x46,"expired en passant rejected");go(from);fire();
        // Create the opportunity through an actual opposing double step.
        b[victim]=0;const unsigned start=unsigned(int(victim)+(black?16:-16));b[start]=uint8_t((color^8)|1);
        fixture(b,!black);move(start,victim);Machine::check(state("ui_ep")==victim,"double pawn advance records en passant opportunity");flip(black!=0);move(from,to);
        Machine::check(!piece_at(victim)&&piece_at(to)==(color|1),"real double-step followed by en passant");
    }
    std::puts("Special moves: both castles/colors, moved-and-returned rights, en passant both directions/colors, expiry, cancel, flips, real double steps and extra-square redraws: ok");
    const unsigned promotion_order[]={5,2,4,3};
    for(unsigned black=0;black<2;++black)for(int capture:{-1,0,1})for(unsigned choice=0;choice<4;++choice){
        const unsigned color=black?0:8,from=black?52:12,to=unsigned(int(from)+(black?8:-8)+capture);
        RulesBoard b{};b[56]=14;b[7]=6;b[from]=uint8_t(color|1);if(capture)b[to]=uint8_t((color^8)|2);
        fixture(b,black!=0);
        if(!capture&&choice==3){state("ui_last")=uint8_t(to);state("ui_last_to")=35;state("ui_dirty")=uint8_t(to);state("ui_dirty_next")=35;settle();verify();}
        go(from);fire();verify();
        if(!capture&&choice==0){m.joystick=239;frames(60);m.joystick=255;frames(16);settle();}else{go(to);}
        Machine::check(state("ui_valid")==0xc6&&state("ui_promotion")==5,"back-rank forward/capture defaults to green Queen preview");verify();
        for(unsigned i=0;i<choice;++i){direction(16);Machine::check(state("ui_cursor")==to&&state("ui_promotion")==promotion_order[i+1],"Up cycles promotion without moving the cursor");verify();}
        Machine::check(piece_at(from)==(color|1)&&piece_at(to)==unsigned(capture?((color^8)|2):0),"preview and cycling do not mutate board or capture victim");
        if(choice==0){for(unsigned i=0;i<4;++i)direction(16);Machine::check(state("ui_promotion")==5,"promotion cycle wraps Knight to Queen");m.joystick=239;frames(60);m.joystick=255;frames(16);settle();Machine::check(state("ui_promotion")==2,"held Up cycles only once; further choices require new presses");for(unsigned i=0;i<3;++i)direction(16);blink();flip(!black);flip(black!=0);Machine::check(state("ui_promotion")==5,"flip preserves pending promotion choice");}
        fire();Machine::check(!piece_at(from)&&piece_at(to)==(color|promotion_order[choice])&&state("ui_promotion")==0&&state("ui_selected")==255,"Fire commits exact promotion choice and capture");verify();
    }
    for(unsigned black=0;black<2;++black){
        const unsigned color=black?0:8,from=black?52:12,to=black?60:4;
        RulesBoard b{};b[12]=9;b[52]=1;fixture(b,black!=0,0);state("ui_reset")=2;
        go(from);fire();go(to);Machine::check(state("ui_valid")==0xc6&&state("ui_promotion")==5,"RESET two-pawn kingless position permits promotion");
        direction(16);verify();go(from);verify();Machine::check(!state("ui_promotion")&&state("ui_selected")==from,"return to pawn exits promotion preview");fire();
        Machine::check(piece_at(from)==(color|1)&&!piece_at(to)&&state("ui_selected")==255&&state("ui_last")==255,"Fire on pawn cancels promotion without moving or recording a move");
        go(from);fire();go(to);Machine::check(state("ui_promotion")==5,"re-entering promotion begins again with Queen");fire();verify();
        Machine::check(piece_at(to)==(color|5),"promotion commits in RESET test position");
    }
    std::puts("Promotion: all four choices/colors, forward and both captures, green source cancellation, unchanged preview board, cycle wrap, flips, move metadata and RESET kingless setup: ok");
    // Explicit same-rank color-collision fixtures, in both orientations.
    // Rebuild through the real flip worker, not by patching renderer RAM.
    for(unsigned view=0;view<2;++view)for(unsigned side=0;side<2;++side)for(unsigned from=0;from<8;++from)for(unsigned to=0;to<8;++to){
        if(from==to)continue;
        for(unsigned i=0;i<32;++i)m.board_data()[i]=0;
        const unsigned sq=24+to;const unsigned piece=side?10:2;
        m.board_data()[sq/2]|=uint8_t(piece<<(4*(sq&1)));
        state("ui_last")=uint8_t(24+from+(side?64:0));state("ui_last_to")=uint8_t(sq);
        state("ui_cursor")=uint8_t(24+(to+1)%8);state("ui_selected")=255;state("ui_flash")=32;state("ui_valid")=0;
        state("flipped")=uint8_t(view);m.console_switches=view?247:255;state("refreshing")=1;state("rank")=0;state("offset")=0;
        m.riot.at(sy.at("offset")-127)=0;state("startup_phase")=0;
        for(unsigned i=0;i<25&&state("refreshing");++i)frames(1);
        Machine::check(!state("refreshing"),"bounded collision fixture rebuild");verify();
        if(from==0&&to==1){
            go(24);verify();frames(40);verify();
            go(26);verify();frames(40);verify();
        }
    }
    RulesBoard empty{};fixture(empty,false);go(63);verify();frames(40);verify();
    check_rules_rom(m,cpu,sy);
    std::printf("independent UI CPU: %u glyph/color pairs, %u steady periods, max atomic store %llu cycles; real input, sounds, flips, all same-rank file pairs: ok\n",checks,periods,static_cast<unsigned long long>(max_store));
}
