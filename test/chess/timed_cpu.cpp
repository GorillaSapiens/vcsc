// CC0-1.0. Independent cartridge CPU witness for turn budgets and iterative search.
#define VCSC_CHESS_ROM_BYTES 16384
#include "machine.hpp"
#include <map>
#include <regex>
#include <string>
#include "rules_oracle.hpp"
#include "search_oracle.hpp"
int main(int argc,char**argv){
    if(argc!=3)return 2;
    Machine m;Machine::active=&m;std::ifstream rom(argv[1],std::ios::binary);
    rom.read(reinterpret_cast<char*>(m.rom.data()),m.rom.size());Machine::check(rom.gcount()==16384,"ROM size");
    std::map<std::string,unsigned> sy;std::ifstream map(argv[2]);std::string line;std::smatch match;
    const std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");
    while(std::getline(map,line))if(std::regex_search(line,match,symbol))sy[match[2]]=std::stoul(match[1],nullptr,16);
    sy["ai_stop"]=sy.at("ui_dirty_next");
    auto state=[&](const char*n)->uint8_t&{return m.riot.at(sy.at(n)-128);};
    mos6502 cpu(Machine::rd,Machine::wr,Machine::tick);uint64_t cycles=0;
    auto call=[&](const char*n,unsigned bank){
        m.ram_on=false;m.bank=bank;m.drawing=false;m.riot[127]=0x17;m.riot[126]=0xff;cpu.SetS(0xfd);cpu.SetPC(uint16_t(sy.at(n)));
        m.timer=true;m.timer_start=m.clock;m.loaded=63;m.divisor=64;const auto start=cycles;
        for(unsigned i=0;cpu.GetPC()!=0x1800;++i){Machine::check(i<5000,"bounded timed-search slice");m.writes.clear();const auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;}
        Machine::check(cycles-start<4100,"timed-search slice fits VBLANK");
    };
    const unsigned seconds[]={0,15,30,45,165,195,720};
    for(unsigned level=0;level<=6;++level){
        state("ui_level")=uint8_t(level);state("ui_game")=4;state("flipped")=1;call("ai_time_begin",2);
        auto remaining=[&](){return unsigned(m.ram[9][467])+(unsigned(m.ram[9][468])<<8);};
        Machine::check(remaining()==60*seconds[level],"exact independent time table");
        // Human turns, commit and terminal handling must not consume the budget.
        for(unsigned game:{0u,5u,12u,20u,68u}){state("ui_game")=uint8_t(game);call("ai_clock",2);Machine::check(remaining()==60*seconds[level],"clock runs only during computer search");}
        state("ui_game")=4;
        for(unsigned frame=0;frame<60*seconds[level];++frame){
            Machine::check(!state("ai_stop"),"no early expiration");call("ai_clock",2);
            Machine::check(remaining()==60*seconds[level]-frame-1,"one decrement per frame, including byte borrows");
        }
        Machine::check(bool(state("ai_stop"))==bool(level),"deadline expires on the exact final frame; random level has no clock");
        call("ai_clock",2);Machine::check(remaining()==0,"expired clock saturates");
    }
    // Exhaustively compare the ROM generator with independent coordinate math.
    // It may yield on its timer floor, but may never jump over a candidate.
    for(unsigned black=0;black<2;++black)for(unsigned ply=0;ply<2;++ply)
    for(unsigned type=1;type<=6;++type)for(unsigned from=0;from<64;++from){
        auto geometric=[&](unsigned to){
            if(to==from)return false;
            const int dx=int(to%8)-int(from%8),dy=int(to/8)-int(from/8);
            const int x=std::abs(dx),y=std::abs(dy);
            switch(type){
                case 1:return (dy==(black?1:-1)&&x<=1)||(dy==(black?2:-2)&&!x);
                case 2:return !x||!y;
                case 3:return (x==1&&y==2)||(x==2&&y==1);
                case 4:return x==y;
                case 5:return !x||!y||x==y;
                case 6:return (x<=1&&y<=1)||(x==2&&!y);
            }return false;
        };
        state("ui_game")=uint8_t(4|(black^ply));state("ai_ply")=uint8_t(ply);
        state("ui_selected")=uint8_t(from);state("ui_cursor")=0;state("ui_hover")=uint8_t(type<<5);
        state("ai_stop")=0;state("startup_phase")=0;
        for(unsigned start=0;start<64;){
            unsigned expected=start;while(expected<64&&!geometric(expected))++expected;
            unsigned calls=0;do{call("ai_control",2);Machine::check(++calls<10,"geometry scan resumes within bounded slices");
                Machine::check(state("ui_cursor")>=start&&state("ui_cursor")<=expected,"generator never skips a geometrically reachable move");
            }while(state("ui_cursor")!=expected);
            start=expected+1;if(start<64)state("ui_cursor")=uint8_t(start);
        }
    }
    RulesBoard b{};b[4]=6;b[60]=14;b[8]=1;b[48]=9;b[57]=11;
    auto begin=[&](){
        for(unsigned i=0;i<32;++i)m.riot[i]=uint8_t(b[2*i]|(b[2*i+1]<<4));
        state("ui_level")=1;state("ui_game")=4;state("flipped")=1;state("ui_joy")=240;state("ui_ep")=255;state("ui_reset")=0;state("ui_repeat")=27;
        call("ui_search_begin",2);
    };
    auto retained=[&](){return SearchMove{m.ram[9][469],m.ram[9][470]};};
    auto step=[&](){
        call("ui_search_step",4);
        for(unsigned i=0;i<32;++i)Machine::check(m.riot[i]==uint8_t(b[2*i]|(b[2*i+1]<<4)),"search never changes the physical board");
        Machine::check(state("ui_joy")==240&&state("ui_ep")==255,"speculative history is restored");
    };
    begin();
    for(unsigned depth=1;depth<=2;++depth){
        unsigned slices=0;while(m.ram[9][471]<depth){Machine::check(++slices<100000,"small fixture completes iterative search");step();}
        Machine::check(retained()==search_best(b,false,0,255,depth),"completed iteration matches independent recursive minimax");
        Machine::check(state("ai_depth")==depth+1,"search deepens independently of selected level");
    }
    const auto saved=retained();
    // Interrupt a partially searched deeper tree, not merely its root setup.
    for(unsigned i=0;i<1000&&state("ai_ply")<2;++i)step();
    Machine::check(state("ai_ply")>=2,"deadline fixture interrupts a speculative subtree");
    state("ai_stop")=1;step();
    Machine::check((state("ui_game")&8)&&state("ui_selected")==saved.first&&state("ui_cursor")==saved.second,"timeout commits last completed iteration, not partial best");
    Machine::check(state("ai_ply")==0,"timeout discards speculative stack");
    begin();state("ai_stop")=1;
    for(unsigned i=0;!(state("ui_game")&8);++i){Machine::check(i<10000,"early deadline finds a legal fallback");step();}
    Machine::check(rules_legal(b,state("ui_selected"),state("ui_cursor"),false,0,255),"first-iteration timeout still commits only a validated legal move");
    // Level one's first completed iteration must resolve the rook recapture,
    // not greedily trade its queen for a defended pawn.
    b={};b[60]=14;b[4]=6;b[35]=13;b[27]=1;b[3]=2;
    begin();
    for(unsigned i=0;m.ram[9][471]<1;++i){Machine::check(i<100000,"capture extension terminates");step();}
    Machine::check(retained()==search_best(b,false,0,255,1),"quiescence agrees with independent recursive capture/evasion search");
    Machine::check(retained()!=SearchMove{35,27},"entry-level search rejects the poisoned pawn");
    std::puts("Timed CPU: exact six budgets, exhaustive geometry, gated saturating clock, independent completed iterations, interrupted-tree retention and legal fallback: ok");
}
