// Independent real-input turn/computer witness against the production ROM.
#define VCSC_CHESS_ROM_BYTES 16384
#include "machine.hpp"
#include <map>
#include <regex>
#include <string>
#include "rules_oracle.hpp"
#include "search_oracle.hpp"
#include "navigation_oracle.hpp"
#include "ram_layout.hpp"
int main(int argc,char**argv){
    if(argc!=4)return 2;
    Machine m;Machine::active=&m;std::ifstream rom(argv[1],std::ios::binary);
    rom.read(reinterpret_cast<char*>(m.rom.data()),m.rom.size());Machine::check(rom.gcount()==16384,"production ROM size");
    std::map<std::string,unsigned> sy;std::ifstream map(argv[2]);std::string line;std::smatch match;
    const std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");
    while(std::getline(map,line))if(std::regex_search(line,match,symbol))sy[match[2]]=std::stoul(match[1],nullptr,16);
    auto state=[&](const char*n)->uint8_t&{return m.riot.at(sy.at(n)-128);};
    m.set_board_address(sy.at("board"));
    const bool view=std::atoi(argv[3])!=0;m.console_switches=view?247:255;
    mos6502 cpu(Machine::rd,Machine::wr,Machine::tick);cpu.Reset();uint64_t cycles=0,last=0;unsigned periods=0,thinking_writes=0,mate_music=0,draw_music=0,audio_control=0,audio_volume=0;
      bool solid_frame=false,gameplay_started=false;unsigned mobility_exchanges=0,status_scans=0;
      bool watch_reset=false;unsigned reset_thinking=0,reset_exchanges=0,reset_scans=0;
      bool watching_pause=false;unsigned pause_ready_frame=0,pause_witnesses=0;
      SearchMove root_previous[2]={{64,64},{64,64}};
      auto frames=[&](unsigned n){const unsigned target=m.frames+n;unsigned instructions=0;
        while(m.frames<target){
              m.protect_gameplay_board=(state("ui_game")&28)==4;
              m.protect_render_code=m.protect_gameplay_board;
            Machine::check(++instructions<30000000,"bounded computer work");
             if(cpu.GetPC()==sy.at("ui_mobility_swap"))++mobility_exchanges;
             if(m.bank==0&&!m.ram_on&&cpu.GetPC()==sy.at("ui_status_scan"))++status_scans;
              if(watch_reset&&m.bank==3&&!m.ram_on&&cpu.GetPC()==sy.at("ui_initialize")){watch_reset=false;reset_thinking=thinking_writes;reset_exchanges=mobility_exchanges;reset_scans=status_scans;}
               if(m.bank==5&&!m.ram_on&&cpu.GetPC()==sy.at("ui_pause_tick")&&state("ui_pause")==30&&state("ui_dirty")==255&&state("ui_dirty_next")==255&&(state("ui_ep")==255||state("ui_ep")<64)){watching_pause=true;pause_ready_frame=m.frames;}
              if(m.bank==4&&!m.ram_on&&cpu.GetPC()==sy.at("ui_search_begin")){
                  const unsigned side=state("ui_game")&1;root_previous[side]={m.ram[9][46+side*2],m.ram[9][47+side*2]};
                   if(watching_pause){Machine::check(!state("ui_pause")&&m.frames>=pause_ready_frame+30,"human move remains visible for half a second before search entry");watching_pause=false;++pause_witnesses;}
              }
             m.writes.clear();auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
            for(auto w:m.writes){
                if(w.first==0x15)audio_control=w.second;
                 if(w.first==0x19)audio_volume=w.second;
                 if(w.first==0x19&&(state("ui_game")&4))Machine::check(w.second==0,"computer search, commit and response caching remain silent until ready");
                if(w.first==0x17&&(state("ui_game")&2)){
                    const unsigned victory[]={29,23,19,14,19,14,11,7},wah[]={14,15,19,23,14,15,23,29};
                    const unsigned pos=state("ui_fire");const bool mate=state("ui_game")&64;
                    Machine::check(pos<128&&w.second==(mate?victory:wah)[pos>>4],"terminal score plays the exact fanfare or wah-wah notes");
                    Machine::check(audio_control==4&&audio_volume==unsigned((pos&15)==15?0:(pos&8)?4:6),"terminal note envelope and inter-note silence");
                    if(mate)++mate_music;else ++draw_music;
                }
                 if(w.first==9&&(state("ui_game")&4))++thinking_writes;
                if(w.first==2)m.clock+=(76-m.clock%76)%76;
                if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};m.timer=true;m.timer_start=m.clock;m.loaded=w.second;m.divisor=d[w.first-0x294];}
                 if(w.first==1){
                      if(!(w.second&2)){solid_frame=!state("refreshing")&&(state("ui_game")&68)==4;Machine::check(!state("ui_pause")||!solid_frame,"post-move pause displays the board, not the thinking screen");}
                     m.drawing=!(w.second&2)&&!state("refreshing")&&!solid_frame;
                 }
                  if(w.first==0){bool next=w.second&2;if(next&&!m.sync){
                     Machine::check(!(state("ui_reset")&128),"search-board rules mode never leaks into frame/input handling");
                    if((state("ui_game")&92)==4&&(state("ui_game")&1)!=state("flipped")){
                          for(unsigned at=0;at<32;++at)Machine::check(m.board_data()[at]==m.ram[9][at],"every thinking frame leaves the gameplay board at the exact root position");
                         Machine::check(state("ui_ep")==m.ram[9][33]&&state("ui_joy")==m.ram[9][32],"speculative history never leaks across a frame");
                        for(unsigned depth=1;depth<=state("ai_ply");++depth){
                            Machine::check(depth<=6,"bounded six-ply cartridge stack");
                             const auto* parent=m.ram[9].data()+64*(depth-1);const auto* cached=m.ram[9].data()+64*depth;
                            RulesBoard root{};for(unsigned at=0;at<64;++at)root[at]=uint8_t((parent[at/2]>>(4*(at&1)))&15);
                            const SearchMove move{parent[34],parent[35]};
                            const bool black=bool(state("ui_game")&1)!=bool((depth-1)&1);
                            Machine::check(rules_legal(root,move.first,move.second,black,parent[32]&15,parent[33]),"every searched tree edge is independently legal");
                            if(depth==state("ai_ply")&&state("startup_phase")==8){
                                for(unsigned at=0;at<34;++at)Machine::check(cached[at]==parent[at],"new search child is copied exactly before its move is made");
                                continue;
                            }
                            const auto child=search_apply(root,move,parent[33]);
                            for(unsigned at=0;at<32;++at){
                                if(cached[at]!=unsigned(child[2*at]|(child[2*at+1]<<4)))std::fprintf(stderr,"node frame%u depth%u phase%u move%u/%u byte%u got%02x expected%02x\n",m.frames,depth,state("startup_phase"),move.first,move.second,at,cached[at],unsigned(child[2*at]|(child[2*at+1]<<4)));
                                Machine::check(cached[at]==unsigned(child[2*at]|(child[2*at+1]<<4)),"cached node matches independent move application, including special moves");
                            }
                            Machine::check((cached[32]&15)==search_rights(parent[32]&15,move)&&cached[33]==search_ep(root,move),"tree node uses independently predicted castling rights and en-passant history");
                        }
                    }
                     // This instruction-level timer model adds one line per
                     // visible quantum; native Stella independently requires
                     // exactly 262 lines in BOTH paths, including transitions.
                      const unsigned raw_lines=solid_frame?266:264;
                     if(last&&gameplay_started&&!state("refreshing")&&state("rank")==18){if(m.clock-last!=raw_lines*76)std::fprintf(stderr,"frame %u period %llu game %u dirty %u phase%u root%u/%u candidate%u/%u valid%u\n",m.frames,static_cast<unsigned long long>(m.clock-last),state("ui_game"),state("ui_dirty"),state("startup_phase"),state("ui_pending"),state("ui_promotion"),state("ui_selected"),state("ui_cursor"),state("ui_valid"));Machine::check(m.clock-last==raw_lines*76,"stable CPU frame through computer work");++periods;}
                     // Skip only the splash-to-game boundary, not a fixed
                     // number of boot frames; all later gameplay is checked.
                     if(!state("refreshing")&&state("rank")==18)gameplay_started=true;
                     last=m.clock;++m.frames;
                }m.sync=next;}
            }
        }
    };
    auto board=[&](){RulesBoard b{};for(unsigned at=0;at<64;++at)b[at]=uint8_t((m.board_data()[at/2]>>(4*(at&1)))&15);return b;};
    auto cache=[&](bool black){
        Machine::check((state("ui_game")&36)==32,"human turn has a complete availability cache");
        const auto b=board();
        for(unsigned from=0;from<64;++from){bool legal=false;
            if((b[from]&7)&&bool(b[from]&8)!=black)for(unsigned to=0;to<64&&!legal;++to)legal=rules_legal(b,from,to,black,state("ui_joy")&15,state("ui_ep"));
            Machine::check(m.ram[9][384+from]==unsigned(legal?198:70),"turn-entry cache tracks actual committed position, castling rights and en-passant history");
        }
    };
    auto settled=[&](){return !state("ui_pause")&&!state("refreshing")&&state("ui_dirty")==255&&!(state("ui_game")&28)&&(state("ui_ep")==255||state("ui_ep")<64)&&((state("ui_reset")&2)||(state("ui_game")&2)||(state("ui_game")&1)!=state("flipped")||(state("ui_game")&32));};
    auto wait=[&](){for(unsigned n=0;n<50000&&!settled();++n)frames(1);
        if(!settled())std::fprintf(stderr,"wait frame%u game%u reset%u dirty%u next%u cursor%u selected%u valid%u check%u cache%u/%u/%u pending%u phase%u\n",m.frames,state("ui_game"),state("ui_reset"),state("ui_dirty"),state("ui_dirty_next"),state("ui_cursor"),state("ui_selected"),state("ui_valid"),state("ui_check"),m.ram[9][464],m.ram[9][465],m.ram[9][466],state("ui_pending"),state("startup_phase"));
        Machine::check(settled(),"bounded computer search/commit/redraw");};
    auto tap=[&](unsigned bit){m.joystick=uint8_t(255^bit);frames(1);m.joystick=255;frames(16);wait();};
    NavigationOracle navigation;
    auto go=[&](unsigned to){
        if(state("ui_selected")!=255){const unsigned from=state("ui_selected"),piece=(m.board_data()[from/2]>>(4*(from&1)))&7;const unsigned bits[]={16,32,64,128,80,144,96,160};for(auto d:navigation.path(from,state("ui_cursor"),to,piece,state("flipped")!=0))tap(bits[d]);return;}
        while(state("ui_cursor")/8!=to/8)tap(state("ui_cursor")/8>to/8?(view?32:16):(view?16:32));
        while(state("ui_cursor")%8!=to%8)tap(state("ui_cursor")%8>to%8?(view?128:64):(view?64:128));};
    auto fire=[&](){m.fire_button=0;frames(1);m.fire_button=255;frames(16);wait();};
    auto first=[&](RulesBoard b,bool black,unsigned rights,unsigned ep){for(unsigned from=0;from<64;++from)for(unsigned to=0;to<64;++to)if(rules_legal(b,from,to,black,rights,ep))return std::pair<unsigned,unsigned>{from,to};return std::pair<unsigned,unsigned>{64,64};};
    // Difficulty now selects elapsed time, not depth. Independently rate the
    // completed depth; depth zero denotes the validated first-legal fallback.
    auto rated=[&](RulesBoard b,bool black,unsigned rights,unsigned ep){const unsigned depth=m.ram[9][471];if(depth)return search_best(b,black,rights,ep,depth,root_previous[unsigned(black)]);for(unsigned index=0;index<64;++index)for(unsigned to=0;to<64;++to){const unsigned from=index^(black?6:57);if(rules_legal(b,from,to,black,rights,ep))return SearchMove{from,to};}return SearchMove{64,64};};
    auto expected=[&](RulesBoard b,std::pair<unsigned,unsigned> move,unsigned ep){
        if(move.first==64)return b;
        const unsigned from=move.first,to=move.second,p=b[from];b[from]=0;
        if((p&7)==1){if((from%8)!=(to%8)&&!b[to])b.at(ep)=0;if(to<8||to>=56)b[to]=uint8_t((p&8)|5);else b[to]=uint8_t(p);}
        else{b[to]=uint8_t(p);if((p&7)==6&&(int(to)-int(from)==2||int(from)-int(to)==2)){b[from+(to>from?3:-4)]=0;b[(from+to)/2]=uint8_t((p&8)|2);}}
        return b;
    };
    frames(1000);wait();Machine::check(!(state("ui_game")&128),"unmodified production turn mode");
    std::printf("Initial turn ready: view %u, frame %u\n",unsigned(view),m.frames);
    Machine::check((state("ui_game")&1)==unsigned(view),"White starts and computer White opens for Black player");
    cache(view);
    if(!view){
        if(thinking_writes||mobility_exchanges||status_scans)std::fprintf(stderr,"opening counters: thinking%u exchange%u status%u check%u game%u\n",thinking_writes,mobility_exchanges,status_scans,state("ui_check"),state("ui_game"));
        Machine::check(!thinking_writes&&!mobility_exchanges&&!status_scans,"White opening uses the compiled cache without thinking, status scans or mobility validation");
        const auto opening=board();unsigned moves=0;for(unsigned from=0;from<64;++from)for(unsigned to=0;to<64;++to)moves+=rules_legal(opening,from,to,false,15,255);
        Machine::check(moves==20&&state("ui_check")==124,"compiled opening agrees with all twenty independent legal moves and both safe kings");
    }else Machine::check(thinking_writes&&mobility_exchanges&&status_scans,"Black opening still computes fresh responses after computer White's move");
    if(view){
        Machine::check(m.ram[9][471]>=1,"entry-level opening completes a rated iteration within its budget");
        RulesBoard opening{};const unsigned back[]={2,3,4,5,6,4,3,2};
        for(unsigned file=0;file<8;++file){opening[file]=uint8_t(back[file]);opening[8+file]=1;opening[48+file]=9;opening[56+file]=uint8_t(back[file]|8);}
        const auto move=rated(opening,false,15,255);
        Machine::check((state("ui_last")&63)==move.first&&state("ui_last_to")==move.second,"computer White opens with independently rated move");
    }
    go(view?60:4);fire();Machine::check(state("ui_selected")==255&&(state("ui_game")&1)==unsigned(view),"opponent piece cannot be selected on human turn");
    // Three full human/computer turns, independently predicting each reply.
    auto destination_ink=[&](unsigned square,unsigned ink){
        const unsigned color[]={12,73,2,57,28,89,35,101};
        const unsigned screen=view?63-square:square,col=screen%8,rank=screen/8*2;
        for(unsigned row=0;row<9;++row)Machine::check(m.ram[render_bank(rank,row)][render_offset(rank,row)+color[col]]==ink,"last destination has exact expected ink on every louvre");
    };
    for(unsigned turn=0;turn<3;++turn){
        auto b=board();auto move=first(b,view,state("ui_joy")&15,state("ui_ep"));Machine::check(move.first<64,"human has legal move");
        go(move.first);fire();Machine::check(state("ui_selected")==move.first,"human selects only on own turn");
        auto before=board();fire();Machine::check(board()==before&&(state("ui_game")&1)==unsigned(view),"cancel does not consume turn");
        fire();unsigned rejected=64;
        for(unsigned to=0;to<64;++to){if(to==move.first||rules_legal(before,move.first,to,view,state("ui_joy")&15,state("ui_ep")))continue;
            try{navigation.path(move.first,move.first,to,before[move.first]&7,view);rejected=to;break;}catch(const std::runtime_error&){}
        }
        Machine::check(rejected<64,"human fixture has an on-graph illegal destination");go(rejected);fire();
        Machine::check(board()==before&&state("ui_selected")==move.first&&(state("ui_game")&1)==unsigned(view),"rejected illegal destination does not consume turn or selection");
        go(move.second);
        const unsigned ep=state("ui_ep");b=expected(b,move,ep);
        unsigned next_ep=255;if((before[move.first]&7)==1&&std::abs(int(move.second)-int(move.first))==16)next_ep=move.second;
        // Rights are consumed on real commit; the opening sequence avoids castling.
        const auto reply_rights=state("ui_joy")&15;
        m.fire_button=0;frames(1);m.fire_button=255;
        bool saw_computer=false;
        for(unsigned n=0;n<50000;++n){frames(1);if(state("ui_game")&28)saw_computer=true;if(saw_computer&&settled()&&(state("ui_game")&1)==unsigned(view))break;}
        Machine::check(m.ram[9][471]>=1,"entry-level alternating-turn corpus completes a rated iteration within fifteen seconds");
        auto reply=rated(b,!view,reply_rights,next_ep);auto result=expected(b,reply,next_ep);
        if(board()!=result){std::fprintf(stderr,"turn %u expected %u -> %u actual %u -> %u depth%u ply%u candidate%u/%u valid%u phase%u frames%u rights%u ep%u board ",turn,reply.first,reply.second,state("ui_last")&63,state("ui_last_to"),m.ram[9][471],state("ai_ply"),state("ui_selected"),state("ui_cursor"),state("ui_valid"),state("startup_phase"),m.frames,reply_rights,next_ep);for(auto p:b)std::fprintf(stderr,"%x",p);std::fputc('\n',stderr);}
        Machine::check(saw_computer&&settled()&&board()==result,"alternating human/computer moves match independent legal oracle");
        cache(view);
        Machine::check(state("ui_cursor")==reply.first,"cursor relocates to computer move's source square");
        Machine::check(m.ram[9][46+unsigned(!view)*2]==reply.first&&m.ram[9][47+unsigned(!view)*2]==reply.second,"only the committed computer reply replaces its color's reversal history");
        const auto last=state("ui_last");
        Machine::check(state("ui_last_to")==reply.second,"destination accent remains while cursor is parked at origin");
         destination_ink(reply.second,(result[reply.second]&8)?0x8e:0x80);
         destination_ink(reply.first,(result[reply.second]&8)?0x8e:0x80);
        tap(reply.first<56?(view?16:32):(view?32:16));
        Machine::check(state("ui_last_to")==255&&state("ui_last")==last,"leaving origin retires destination accent but preserves last-mover cursor tint");
         destination_ink(reply.second,(result[reply.second]&8)?14:0);
         go(reply.first);
         destination_ink(reply.first,0x46);
         Machine::check(state("ui_last_to")==255&&state("ui_last")==last,"revisiting empty origin keeps accents retired and uses red cursor ink");
    }
    Machine::check(pause_witnesses>=3,"real human turns exercise the full post-move pause");
    auto terminal_origin=[&](unsigned square,bool white){
        const unsigned glyph[]={8,69,16,4,24,83,37,91},ink[]={12,73,2,57,28,89,35,101};
        const unsigned cross[]={0,102,66,24,60,24,66,102,0};
        const unsigned screen=state("flipped")?63-square:square,col=screen%8,rank=screen/8*2;
        for(unsigned row=0;row<9;++row){
            unsigned bits=cross[row];if(col%4==1)bits<<=1;else if(col%4==0||col%4==3)bits>>=1;
            const unsigned bank=render_bank(rank,row),offset=render_offset(rank,row);
            Machine::check(m.ram[bank][offset+glyph[col]]==(bits&255),"terminal position retains the last move's origin cross");
            Machine::check(m.ram[bank][offset+ink[col]]==unsigned(white?0x8e:0x80),"terminal origin retains the last mover's blue shade");
        }
    };
    // Human special moves must drain extra-square redraws after the turn flips,
    // even though human input is now disabled. Check actual cartridge glyphs.
    auto extra_square=[&](unsigned square,unsigned piece){
        const unsigned glyph[]={8,69,16,4,24,83,37,91};
        const unsigned color[]={12,73,2,57,28,89,35,101};
        const unsigned rook[]={90,90,60,60,60,60,60,126,126};
        const unsigned screen=view?63-square:square,col=screen%8,rank=screen/8*2;
        for(unsigned row=0;row<9;++row){
            unsigned bits=piece?rook[row]:0;if(col%4==1)bits<<=1;else if(col%4==0||col%4==3)bits>>=1;
            const unsigned bank=render_bank(rank,row),offset=render_offset(rank,row)+glyph[col];
            Machine::check(m.ram[bank][offset]==(bits&255),"human special move redraws rook/captured-square glyph");
            Machine::check(m.ram[bank][render_offset(rank,row)+color[col]]==unsigned(piece?piece&8?14:0:Machine::progress_blue),"human special extra square retains ordinary piece/blank color");
        }
    };
    for(unsigned mode=0;mode<4;++mode){
        const unsigned color=view?0:8;RulesBoard b{};b[4]=6;b[60]=14;
        unsigned from,to,ep=255,rook=0,landing=0,victim=0,rights=15;
        if(mode<2){from=view?4:60;to=mode==0?from+2:from-2;rook=mode==0?from+3:from-4;landing=(from+to)/2;b[rook]=uint8_t(color|2);rights&=~(view?3u:12u);}
        else{from=view?35:27;victim=mode==2?from-1:from+1;ep=victim;to=view?victim+8:victim-8;b[from]=uint8_t(color|1);b[victim]=uint8_t((color^8)|1);}
        wait();for(unsigned at=0;at<32;++at)m.board_data()[at]=uint8_t(b[at*2]|(b[at*2+1]<<4));
        state("ui_cursor")=uint8_t(from);state("ui_selected")=state("ui_last")=state("ui_last_to")=255;
        state("ui_ep")=uint8_t(ep);state("ui_joy")=255;state("ui_pending")=state("ui_promotion")=state("ui_reset")=0;
        state("ui_game")=uint8_t(view);state("ui_check")=192;state("ui_hover")=255;state("ui_valid")=0;
        state("flipped")=uint8_t(view);m.console_switches=view?247:255;
        state("refreshing")=1;state("rank")=state("startup_phase")=state("offset")=0;m.riot.at(sy.at("offset")-127)=0;
        frames(30);wait();fire();Machine::check(state("ui_selected")==from,"production human special-move selection");go(to);
        Machine::check(state("ui_valid")==0xc6,"production human castle/en-passant destination is legal");
        auto after_human=expected(b,{from,to},ep);
        m.fire_button=0;frames(1);m.fire_button=255;bool saw_computer=false;
        for(unsigned n=0;n<50000;++n){frames(1);if(state("ui_game")&28)saw_computer=true;if(saw_computer&&settled()&&(state("ui_game")&1)==unsigned(view))break;}
        auto reply=rated(after_human,!view,rights,255);auto result=expected(after_human,reply,255);
        if(!(saw_computer&&settled()&&board()==result))std::fprintf(stderr,"special mode%u saw%u settled%u pause%u game%u dirty%u next%u ep%u pending%u check%u expected%u/%u actual%u/%u depth%u\n",mode,unsigned(saw_computer),unsigned(settled()),state("ui_pause"),state("ui_game"),state("ui_dirty"),state("ui_dirty_next"),state("ui_ep"),state("ui_pending"),state("ui_check"),reply.first,reply.second,state("ui_last")&63,state("ui_last_to"),m.ram[9][471]);
        Machine::check(saw_computer&&settled()&&board()==result,"human castle/en-passant completes redraws and hands turn to computer");
        Machine::check(state("ui_cursor")==reply.first&&state("ui_selected")==255,"special move leaves usable cursor on computer reply's source");
        if(mode<2){extra_square(rook,0);extra_square(landing,color|2);}else{extra_square(victim,0);}
        const auto before=state("ui_cursor");tap(64);Machine::check(state("ui_cursor")!=before,"cursor responds after human special move and computer reply");
    }
    // Deliver mate and bishop stalemate through real input, then rebuild the
    // opposite viewpoint: both terminal paths must retain the final origin.
    for(unsigned stale=0;stale<2;++stale){
        RulesBoard b{};const unsigned from=stale?(view?39:24):(view?41:22),to=stale?(view?46:17):(view?49:14),king=stale?(view?63:0):(view?56:7);
        b[stale?(view?53:10):(view?42:21)]=uint8_t(view?6:14);b[from]=uint8_t((view?0:8)|(stale?4:5));b[king]=uint8_t(view?14:6);
        wait();for(unsigned at=0;at<32;++at)m.board_data()[at]=uint8_t(b[at*2]|(b[at*2+1]<<4));
        state("ui_cursor")=uint8_t(from);state("ui_selected")=state("ui_last")=state("ui_last_to")=state("ui_ep")=255;
        state("ui_joy")=255;state("ui_pending")=state("ui_promotion")=state("ui_reset")=0;
        state("ui_game")=uint8_t(view);state("ui_check")=192;state("ui_hover")=255;state("ui_valid")=0;state("flipped")=uint8_t(view);m.console_switches=view?247:255;
        state("refreshing")=1;state("rank")=state("startup_phase")=state("offset")=0;m.riot.at(sy.at("offset")-127)=0;
        frames(30);wait();fire();go(to);fire();wait();
        for(unsigned n=0;n<5000&&(!(state("ui_game")&2)||!settled());++n)frames(1);
        Machine::check((state("ui_game")&66)==unsigned(stale?2:66)&&state("ui_promotion")==king&&board()==expected(b,{from,to},255),"real mating/stalemating move reaches visible terminal result without computer reply");
        terminal_origin(from,!view);
        m.console_switches^=8;frames(30);wait();terminal_origin(from,!view);
    }
    // Force isolated production positions, then let the actual computer search.
    auto fixture=[&](RulesBoard b,bool black,unsigned ep=255,unsigned interrupt=0,bool human=false,unsigned level=1,SearchMove previous=SearchMove{64,64}){
        const unsigned music_begin=mate_music+draw_music;
        wait();for(unsigned at=0;at<32;++at)m.board_data()[at]=uint8_t(b[at*2]|(b[at*2+1]<<4));
        state("ui_cursor")=27;state("ui_selected")=state("ui_last")=state("ui_last_to")=255;
        state("ui_ep")=uint8_t(ep);state("ui_joy")=255;state("ui_pending")=state("ui_promotion")=state("ui_reset")=0;
        state("ui_game")=uint8_t(black);state("ui_check")=192;state("ui_hover")=255;state("ui_valid")=0;
        state("ui_level")=uint8_t(level);state("ui_notice")=0;
        for(unsigned i=46;i<50;++i)m.ram[9][i]=255;
        m.ram[9][46+unsigned(black)*2]=uint8_t(previous.first);m.ram[9][47+unsigned(black)*2]=uint8_t(previous.second);
        const bool facing=human?black:!black;
        state("flipped")=uint8_t(facing);m.console_switches=facing?247:255;
        state("refreshing")=1;state("rank")=state("startup_phase")=state("offset")=0;m.riot.at(sy.at("offset")-127)=0;
        auto move=first(b,black,15,ep);auto result=human?b:expected(b,move,ep);
        for(unsigned n=0;n<30&&state("refreshing");++n)frames(1);
        Machine::check(!state("refreshing"),"bounded production fixture rebuild");
        for(unsigned n=0;!human&&n<1000&&!(state("ui_game")&4)&&!(state("ui_game")&2);++n)frames(1);
        if(interrupt){
            if(interrupt>=3){
                const unsigned depth=interrupt==5?2:1;
                for(unsigned n=0;n<10000&&!(state("ai_ply")==depth&&state("ui_valid")==3);++n)frames(1);
                Machine::check(state("ai_ply")==depth&&state("ui_valid")==3,"interrupt a suspended child-node king-safety scan at requested depth");
            }
            Machine::check(state("ui_game")&4,"interrupt live computer search");
            if(interrupt==5){
                m.console_switches&=253;frames(1);
                Machine::check(state("ui_level")==unsigned((level+1)%7)&&state("ui_notice")&&board()==b&&!(state("ui_game")&28),"SELECT cancels deep search without changing board/turn and debounces held switch");
                frames(34);Machine::check(state("ui_level")==unsigned((level+1)%7),"held SELECT does not repeat after corner update");
                m.console_switches|=2;m.console_switches^=8;frames(150);wait();
            }else if(interrupt&1){
                m.console_switches^=8;frames(30);wait();
                Machine::check(board()==b&&state("ui_cursor")==27&&state("ui_selected")==255&&!(state("ui_game")&28)&&(state("ui_game")&1)==unsigned(black),"view handoff aborts search, restores cursor and preserves turn/board");
            }else{
                m.console_switches&=254;frames(60);m.console_switches|=1;frames(30);wait();
                Machine::check(!(state("ui_reset")&2)&&!(state("ui_game")&28)&&state("ui_selected")==255&&state("ui_level")==level,"RESET safely interrupts search into a normal game, preserving level");
            }
            return;
        }
        // A pending human Fire/direction during thinking must not become an AI move.
        if(state("ui_game")&4){m.fire_button=0;m.joystick=127;frames(3);m.fire_button=255;m.joystick=255;}
        for(unsigned n=0;n<50000;++n){frames(1);if(settled()&&((state("ui_game")&2)||(human&&(state("ui_game")&32))||(state("ui_game")&1)!=unsigned(black)))break;}
        if(level&&!human){move=rated(b,black,15,ep);result=expected(b,move,ep);}
        if(!level&&!human&&move.first<64){
            move={state("ui_last")&63,state("ui_last_to")};
            Machine::check(rules_legal(b,move.first,move.second,black,15,ep),"random level chooses an independently legal move");result=expected(b,move,ep);
        }
        if(board()!=result)std::fprintf(stderr,"fixture side%u expected %u -> %u actual %u -> %u\n",unsigned(black),move.first,move.second,state("ui_last")&63,state("ui_last_to"));
        Machine::check(settled()&&board()==result,"computer fixture chooses independently predicted rated/minimax move");
        Machine::check(state("ui_cursor")==unsigned(move.first==64||human?27:move.first),"completed computer move relocates cursor to source; no-move result preserves cursor");
        const bool reply_end=!human&&move.first<64&&first(result,!black,search_rights(15,move),search_ep(b,move)).first==64;
        Machine::check(bool(state("ui_game")&2)==(move.first==64||reply_end),"no legal move or a mating computer move reaches terminal state");
        if(move.first==64){
            unsigned king=64;for(unsigned at=0;at<64;++at)if(b[at]==(black?6:14))king=at;
             const bool mate=rules_attacked(b,king,black?0:8);
             if(bool(state("ui_game")&64)!=mate||state("ui_promotion")!=king)std::fprintf(stderr,"terminal mismatch side%u human%u mate%u king%u game%u promotion%u check%u valid%u\n",unsigned(black),unsigned(human),unsigned(mate),king,state("ui_game"),state("ui_promotion"),state("ui_check"),state("ui_valid"));
            Machine::check(bool(state("ui_game")&64)==mate&&state("ui_promotion")==king,"physical attack scan distinguishes mate from stalemate for either player");
            const unsigned glyph[]={8,69,16,4,24,83,37,91},color[]={12,73,2,57,28,89,35,101};
             const unsigned mate_art[]={10,4,10,24,126,24,24,24,126};
             const unsigned stale_art[]={14,10,14,24,126,24,24,24,126};
            auto verify_king=[&](){
            const unsigned screen=state("flipped")?63-king:king,col=screen%8,rank=screen/8*2;
            for(unsigned row=0;row<9;++row){
                 unsigned bits=mate?mate_art[row]:stale_art[row];
                if(col%4==1)bits<<=1;else if(col%4==0||col%4==3)bits>>=1;
                const unsigned bank=render_bank(rank,row),base=render_offset(rank,row);
                 Machine::check(m.ram[bank][base+glyph[col]]==(bits&255),"terminal king matches supplied mate/stalemate artwork");
                 Machine::check(m.ram[bank][base+color[col]]==unsigned(row<3?0x46:black?0:14),"terminal king has red marker and normal player-colored body");
            }
            };
            verify_king();
            auto before=board();m.fire_button=0;m.joystick=127;frames(80);m.fire_button=255;m.joystick=255;
            Machine::check(board()==before&&(state("ui_game")&2)&&settled(),"terminal state remains stable and ignores move input");
            m.console_switches^=8;frames(30);wait();Machine::check(board()==before&&bool(state("ui_game")&64)==mate,"terminal result survives viewpoint flip");
            verify_king();
             m.console_switches^=8;frames(30);wait();verify_king();
             m.console_switches&=253;frames(1);m.console_switches|=2;frames(150);wait();
             Machine::check(board()==before&&state("ui_promotion")==king,"level selection preserves terminal king identity and final position");verify_king();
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
    // A full opening position, not a sparse tactical puzzle: after
    // 1.e4 e5 2.Qf3 Nc6 3.Bc4, Black must prevent Qxf7# within Level 1's
    // actual frame budget. Checking only the oracle's chosen depth could bless
    // a first-legal fallback that shuffles a rook and ignores the mate threat.
    RulesBoard scholar{};const unsigned scholar_back[]={2,3,4,5,6,4,3,2};
    for(unsigned file=0;file<8;++file){scholar[file]=uint8_t(scholar_back[file]);scholar[8+file]=1;scholar[48+file]=9;scholar[56+file]=uint8_t(scholar_back[file]|8);}
    scholar=search_apply(scholar,{52,36},255);
    scholar=search_apply(scholar,{12,28},255);
    scholar=search_apply(scholar,{59,45},255);
    scholar=search_apply(scholar,{1,18},255);
    scholar=search_apply(scholar,{61,34},255);
    RulesBoard defended_knight{};
    for(unsigned file=0;file<8;++file){defended_knight[file]=uint8_t(scholar_back[file]);defended_knight[8+file]=1;defended_knight[48+file]=9;defended_knight[56+file]=uint8_t(scholar_back[file]|8);}
    defended_knight=search_apply(defended_knight,{52,36},255);
    defended_knight=search_apply(defended_knight,{6,21},255);
    auto unattacked_knight=search_apply(defended_knight,{48,40},255);
    Machine::check(!rules_attacked(unattacked_knight,21,0),"quiet reversal fixture's knight is not attacked");
    fixture(unattacked_knight,true,255,0,false,2,{6,21});
    Machine::check(m.ram[9][471]>=1&&SearchMove{state("ui_last")&63,state("ui_last_to")}!=SearchMove{21,6},"Level 2 does not undo development of an unattacked knight");
    defended_knight=search_apply(defended_knight,{59,45},255);
    fixture(defended_knight,true,255,0,false,2,{6,21});
    Machine::check(m.ram[9][471]>=1,"Level 2 completes a rated pass after e4 Nf6 Qf3");
    Machine::check(SearchMove{state("ui_last")&63,state("ui_last_to")}!=SearchMove{21,6},"Level 2 does not unnecessarily undevelop the pawn-defended knight");
    RulesBoard mirrored_knight{};for(unsigned at=0;at<64;++at)if(defended_knight[at])mirrored_knight[63-at]=uint8_t(defended_knight[at]^8);
    fixture(mirrored_knight,false,255,0,false,2,{57,42});
    Machine::check(m.ram[9][471]>=1&&SearchMove{state("ui_last")&63,state("ui_last_to")}!=SearchMove{42,57},"reversal preference also protects White's development in the rotated threat");
    RulesBoard necessary_retreat{};necessary_retreat[1]=6;necessary_retreat[2]=4;necessary_retreat[18]=14;necessary_retreat[17]=13;
    fixture(necessary_retreat,true,255,0,false,1,{0,1});
    Machine::check(SearchMove{state("ui_last")&63,state("ui_last_to")}==SearchMove{1,0},"reversal preference still permits the necessary king retreat rather than mate");
    Machine::check(rules_legal(scholar,45,13,false,0,255),"Scholar fixture permits the threatening Qxf7");
    const auto scholar_mate=search_apply(scholar,{45,13},255);
    Machine::check(rules_attacked(scholar_mate,4,0)&&first(scholar_mate,true,0,255).first==64,"undefended Scholar fixture really contains mate in one");
    auto defend_scholar=[&](RulesBoard position,bool black){
        fixture(position,black);
        Machine::check(m.ram[9][471]>=1,"Level 1 completes a rated pass against Scholar's Mate in a full opening");
        const auto defended=board();
        for(unsigned from=0;from<64;++from)for(unsigned to=0;to<64;++to){
            if(!rules_legal(defended,from,to,!black,state("ui_joy")&15,state("ui_ep")))continue;
            const SearchMove attack{from,to};const auto after=search_apply(defended,attack,state("ui_ep"));
            unsigned king=64;for(unsigned at=0;at<64;++at)if(after[at]==(black?6:14))king=at;
            const bool mate=rules_attacked(after,king,black?0:8)&&first(after,black,search_rights(state("ui_joy")&15,attack),search_ep(defended,attack)).first==64;
            Machine::check(!mate,"Level 1 does not allow an immediate mate when defending Scholar's Mate");
        }
    };
    defend_scholar(scholar,true);
    RulesBoard mirrored_scholar{};for(unsigned at=0;at<64;++at)if(scholar[at])mirrored_scholar[63-at]=uint8_t(scholar[at]^8);
    defend_scholar(mirrored_scholar,false);
    // Tactical witnesses are not merely legality checks: win the free queen,
    // reject poisoned material, and prefer a forced mate over quiet moves.
    RulesBoard prize{};prize[60]=14;prize[4]=6;prize[35]=10;prize[27]=5;
    Machine::check(search_best(prize,false,15,255)==SearchMove{35,27},"reference wins the undefended queen");
    RulesBoard bait{};bait[60]=14;bait[4]=6;bait[35]=13;bait[27]=1;bait[3]=2;
    Machine::check(search_best(bait,false,15,255,2)!=SearchMove{35,27},"level-two reference rejects queen-for-pawn recapture trap");
    RulesBoard mate_one{};mate_one[21]=14;mate_one[22]=13;mate_one[7]=6;
    Machine::check(search_best(mate_one,false,15,255)==SearchMove{22,14},"reference finds mate in one");
    for(auto position:{prize,bait,mate_one}){
        const unsigned level=position==bait?2:1;
        fixture(position,false,255,0,false,level);
        RulesBoard mirrored{};for(unsigned at=0;at<64;++at)if(position[at])mirrored[63-at]=uint8_t(position[at]^8);
        fixture(mirrored,true,255,0,false,level);
    }
    RulesBoard castle_search{};castle_search[60]=14;castle_search[4]=6;castle_search[56]=castle_search[63]=10;
    fixture(castle_search,false);
    RulesBoard castle_black{};for(unsigned at=0;at<64;++at)if(castle_search[at])castle_black[at^56]=uint8_t(castle_search[at]^8);
    fixture(castle_black,true);
    fixture(prize,false,255,3);
    fixture(prize,false,255,4);
    fixture(stale,true,255,1);
    fixture(stale,true,255,2);
    RulesBoard sparse{};sparse[0]=6;sparse[63]=14;
    fixture(sparse,false,255,0,false,3);
    fixture(sparse,true,255,0,false,4);
    for(unsigned level=3;level<=6;++level)fixture(prize,false,255,5,false,level);
    fixture(prize,false,255,0,false,0);
    fixture(prize,true,255,0,false,0);
    // RESET no longer exposes a promotion shortcut, and retains difficulty.
    m.console_switches|=9;frames(40);
    watch_reset=true;
    m.console_switches&=254;frames(30);m.console_switches|=1;wait();
    Machine::check(!(state("ui_reset")&2)&&state("ui_level")==0,"RESET starts a normal White-first game and retains difficulty");
    auto b=board();frames(300);Machine::check(board()==b&&!(state("ui_game")&28),"reset opening awaits the White human, without a sandbox");
    cache(false);Machine::check(!watch_reset&&thinking_writes==reset_thinking&&mobility_exchanges==reset_exchanges&&status_scans==reset_scans,"White RESET reloads the compiled cache without thinking or legality scans");
    for(unsigned press=1;press<=7;++press){
        m.console_switches&=253;frames(35);
        Machine::check(state("ui_level")==press%7&&!state("ui_notice")&&board()==b,"SELECT cycles every level exactly once while held, preserving board and completing corner update");
        m.console_switches|=2;frames(150);wait();
        Machine::check(!state("ui_notice")&&state("ui_selected")==255&&board()==b,"persistent level corner leaves board playable");
    }
    Machine::check(mate_music&&draw_music,"both terminal scores have been exercised");
     Machine::check(thinking_writes,"thinking writes background colors during bounded work");
     // Normal board colors/scanline phase are independent of search state.
    for(unsigned phase=0;phase<256;++phase)for(unsigned flags:{4u,0u,32u,66u}){
         state("ui_game")=uint8_t(flags);state("ui_flash")=uint8_t(phase%160);
        m.drawing=false;m.ram_on=false;m.bank=4;m.riot[127]=0x17;m.riot[126]=0xff;
        cpu.SetS(0xfd);cpu.SetPC(uint16_t(sy.at("prepare_board")));unsigned background=0;
        for(unsigned n=0;cpu.GetPC()!=0x1800;++n){
            Machine::check(n<10000,"bounded board palette setup");m.writes.clear();const auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
            for(auto w:m.writes){if(w.first==9)background=w.second;if(w.first==2)m.clock+=(76-m.clock%76)%76;}
     }
         Machine::check(background==0xf8,"raster setup always starts with normal beige");
         m.ram_on=false;m.bank=4;m.riot[127]=0x17;m.riot[126]=0xff;
         cpu.SetS(0xfd);cpu.SetPC(uint16_t(sy.at("draw_board")));
         std::vector<std::pair<uint64_t,unsigned>> bands;
         for(unsigned n=0;cpu.GetPC()!=0x1800;++n){
             Machine::check(n<20000,"bounded band raster");m.writes.clear();const auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
             for(auto w:m.writes){if(w.first==9)bands.push_back({m.clock,w.second});if(w.first==2)m.clock+=(76-m.clock%76)%76;}
         }
         Machine::check(bands.size()==10&&bands.back().second==0xf8,"nine rank colors and final background restoration");
         for(unsigned rank=0;rank<9;++rank){
              Machine::check(bands[rank].second==0xf8,"normal board always uses beige, without the obsolete thinking band");
             if(rank)Machine::check(bands[rank].first-bands[rank-1].first==20*76,"band transitions keep exact scanline phase, without seams");
         }
    }
     state("ui_flash")=0;state("ui_rng")=165;
     unsigned rng=165,color_changes=0;
     const auto before_palette=board();
     for(unsigned frame=0;frame<180;++frame){
         std::map<unsigned,unsigned> tia;
          m.drawing=false;m.ram_on=false;m.bank=3;m.riot[127]=0x17;m.riot[126]=0xff;
         cpu.SetS(0xfd);cpu.SetPC(uint16_t(sy.at("ui_thinking_prepare")));
         for(unsigned n=0;cpu.GetPC()!=0x1800;++n){
             Machine::check(n<1000,"bounded solid-screen setup");m.writes.clear();const auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
             for(auto w:m.writes)tia[w.first]=w.second;
         }
         for(unsigned reg:{0x0du,0x0eu,0x0fu,0x1bu,0x1cu,0x1du,0x1eu,0x1fu,0x25u,0x26u,0x27u})
             Machine::check(tia.count(reg)&&tia[reg]==0,"solid screen disables every playfield, player, missile, ball and delay latch");
         Machine::check(tia.count(9)==unsigned(frame%60==0),"BK changes only once per 60 thinking frames");
         if(frame%60==0){rng=(rng>>1)^((rng&1)?184:0);Machine::check(tia[9]==(rng&254),"BK uses the next LFSR color");++color_changes;}
         Machine::check(state("ui_rng")==rng&&state("ui_flash")==((frame+1)%60)&&state("requested_view")==2,"bounded cadence and two visible quanta");
         Machine::check(board()==before_palette,"thinking colors never alter the chess position");
     }
     Machine::check(color_changes==3,"three randomized colors in three seconds");
     // Direct evaluator witnesses isolate pin/skewer/check terms from tree
    // ordering. The host uses coordinates and whole boards, not ROM ray state.
    RulesBoard pin{};pin[0]=2;pin[24]=11;pin[56]=14;pin[7]=6;
    RulesBoard skewer{};skewer[0]=2;skewer[24]=13;skewer[56]=10;skewer[60]=14;skewer[7]=6;
    for(auto position:{pin,skewer,prize,bait,mate_one})for(unsigned black=0;black<2;++black){
        const auto gameplay=board();
        for(unsigned at=0;at<32;++at)m.ram[9][at]=uint8_t(position[at*2]|(position[at*2+1]<<4));
        m.protect_gameplay_board=true;
        state("ui_game")=uint8_t(black);state("ai_ply")=0;state("startup_phase")=4;
        state("offset")=0;m.riot.at(sy.at("offset")-127)=0;
        state("ui_pixels")=0;m.riot.at(sy.at("ui_pixels")-127)=0;
        unsigned king=64;for(unsigned at=0;at<64;++at)if(position[at]==(black?6:14))king=at;
        state("ui_hover")=uint8_t(king<64&&rules_attacked(position,king,black?0:8)?2:0);
        for(unsigned slice=0;state("startup_phase")==4;++slice){
            Machine::check(slice<100,"bounded sliced position evaluation");
            m.drawing=false;m.ram_on=false;m.bank=5;m.riot[127]=0x17;m.riot[126]=0xff;
            m.timer=true;m.timer_start=m.clock;m.loaded=100;m.divisor=64;
            cpu.SetS(0xfd);cpu.SetPC(uint16_t(sy.at("ai_evaluate")));
            for(unsigned n=0;cpu.GetPC()!=0x1800;++n){
                Machine::check(n<10000,"bounded evaluator slice");const auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
            }
        }
        const unsigned packed=state("offset")|(unsigned(m.riot.at(sy.at("offset")-127))<<8);
        const int score=packed>=32768?int(packed)-65536:int(packed);
        Machine::check(score==search_evaluate(position,black!=0),"material/development/check rating matches independent geometry for either side");
        Machine::check(board()==gameplay,"evaluator reads its separate position without touching gameplay");
    }
     std::printf("computer CPU: view %u, independent rated minimax, queen capture, poisoned pawn, mate in one, random legal moves, six-ply descent and SELECT cancellation, speculative castle/en-passant/promotion, immutable gameplay board and exact frame-boundary history, reply-scan interruptions, three alternating turns, cancel, human castles/en-passant with extra-square pixels and responsive cursor, source-cursor relocation, promotion, mate/stalemate scores on either side, real mating input, rotated king, solid random thinking colors, opening-only RESET, %u stable periods: ok\n",unsigned(view),periods);
}
