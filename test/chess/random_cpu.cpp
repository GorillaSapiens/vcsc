// Independent level-zero random-probe and exhaustive-fallback ROM witness.
#define VCSC_CHESS_ROM_BYTES 16384
#include "machine.hpp"
#include <map>
#include <regex>
#include <set>
#include <string>
#include "rules_oracle.hpp"
int main(int argc,char**argv){
    if(argc!=3)return 2;
    Machine m;Machine::active=&m;std::ifstream rom(argv[1],std::ios::binary);rom.read(reinterpret_cast<char*>(m.rom.data()),m.rom.size());Machine::check(rom.gcount()==16384,"production ROM size");
    std::map<std::string,unsigned> sy;std::ifstream map(argv[2]);std::string line;std::smatch match;const std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");
    while(std::getline(map,line))if(std::regex_search(line,match,symbol))sy[match[2]]=std::stoul(match[1],nullptr,16);
    auto state=[&](const char*n)->uint8_t&{return m.riot.at(sy.at(n)-128);};
    m.set_board_address(sy.at("board"));
    auto word=[&](const char*n)->unsigned{return state(n)|(unsigned(m.riot.at(sy.at(n)-127))<<8);};
    auto put_word=[&](const char*n,unsigned v){state(n)=uint8_t(v);m.riot.at(sy.at(n)-127)=uint8_t(v>>8);};
    mos6502 cpu(Machine::rd,Machine::wr,Machine::tick);uint64_t cycles=0;
    auto call=[&](const char*n,unsigned bank){
        m.ram_on=false;m.bank=bank;m.drawing=false;m.riot[127]=0x17;m.riot[126]=0xff;cpu.SetS(0xfd);cpu.SetPC(uint16_t(sy.at(n)));
        m.timer=true;m.timer_start=m.clock;m.loaded=63;m.divisor=64;const auto start=cycles;
        for(unsigned i=0;cpu.GetPC()!=0x1800;++i){Machine::check(i<5000,"bounded random/search slice");m.writes.clear();const auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;}
        Machine::check(cycles-start<4100,"random/search slice fits VBLANK");
    };
    // Check the ROM's bounded remainder for every byte pair, including the
    // historical zero-divisor case (return the dividend unchanged).
    for(unsigned divisor=0;divisor<256;++divisor)for(unsigned dividend=0;dividend<256;++dividend){
        state("value")=uint8_t(dividend);state("ui_glyph")=uint8_t(divisor);
        call("ai_remainder",4);
        Machine::check(state("value")==unsigned(divisor?dividend%divisor:dividend),"unsigned byte remainder matches arithmetic");
        Machine::check(state("ui_glyph")==divisor,"remainder preserves the divisor");
    }
    // Every nonzero 16-bit generator state occurs exactly once. Its accepted
    // 1..61440 interval maps to all 4096 pairs without modulo bias.
    put_word("operand",1);std::array<unsigned,4096> counts{};std::set<unsigned> seen;
    for(unsigned i=0;i<65535;++i){call("ai_random_draw",5);const unsigned rng=word("operand");
        Machine::check(rng&&seen.insert(rng).second,"maximal nonzero 16-bit LFSR period");
        if(rng<=61440){Machine::check(state("ui_selected")==((rng>>6)&63)&&state("ui_cursor")==unsigned(rng&63),"ROM pair extraction matches independent arithmetic");++counts[rng&4095];}
        else Machine::check(state("ui_selected")==255,"biased tail is rejected");
    }
    Machine::check(word("operand")==1,"generator completes its full period");
    for(auto count:counts)Machine::check(count==15,"each source/destination pair has equal multiplicity");
    unsigned searches=0,fast=0,fallbacks=0,max_slices=0;std::set<unsigned> choices;
    auto search=[&](const RulesBoard& b,bool black,unsigned seed,bool force_fallback,bool no_moves,unsigned rights=0,unsigned ep=255,unsigned forced_pair=4096){
        for(unsigned i=0;i<32;++i)m.board_data()[i]=uint8_t(b[i*2]|(b[i*2+1]<<4));
        state("ui_rng")=uint8_t(seed);state("ui_level")=0;state("ui_game")=uint8_t(4|unsigned(black));state("flipped")=uint8_t(!black);
        state("ui_joy")=uint8_t(240|rights);state("ui_ep")=uint8_t(ep);state("ui_reset")=0;state("ui_repeat")=27;
        call("ui_search_begin",4);Machine::check(state("startup_phase")==9&&word("write_port")==1024&&word("operand"),"level zero starts bounded random probing");
        if(force_fallback)put_word("write_port",0);
        if(forced_pair<4096){
            const unsigned previous=(forced_pair&32768)?((forced_pair^0xb400)<<1)|1:forced_pair<<1;
            put_word("operand",previous);put_word("write_port",1);
        }
        bool fallback=false;unsigned slices=0;
        while(state("startup_phase")!=5){Machine::check(++slices<10000,"bounded level-zero termination including no-move positions");
            if(state("startup_phase")!=9)fallback=true;
            call("ui_search_step",4);
            for(unsigned i=0;i<32;++i)Machine::check(m.board_data()[i]==uint8_t(b[i*2]|(b[i*2+1]<<4)),"random/fallback slices preserve physical board");
            Machine::check(state("ui_ep")==ep&&state("ui_joy")==unsigned(240|rights),"random/fallback slices preserve history");
        }
        if(no_moves){Machine::check(state("ui_pending")==255&&fallback,"no-move conclusion requires exhaustive fallback");
            bool any=false;for(unsigned from=0;from<64;++from)for(unsigned to=0;to<64;++to)any|=rules_legal(b,from,to,black,0,255);
            Machine::check(!any,"terminal fixture independently has no legal move");
        }else{const unsigned from=state("ui_pending"),to=state("ui_promotion");Machine::check(rules_legal(b,from,to,black,rights,ep),"random choice is fully king-safe and legal");choices.insert(from*64+to);
            if(forced_pair<4096&&rules_legal(b,forced_pair/64,forced_pair%64,black,rights,ep))Machine::check(!fallback&&from*64+to==forced_pair,"legal special candidate exits immediately without speculative board writes");}
        if(force_fallback)Machine::check(fallback,"forced budget exhaustion enters complete fallback");
        ++searches;if(fallback)++fallbacks;else ++fast;max_slices=std::max(max_slices,slices);
    };
    RulesBoard b{};b[4]=6;b[60]=14;b[8]=1;b[9]=1;b[48]=9;b[49]=9;
    for(unsigned black=0;black<2;++black)for(unsigned seed=1;seed<=255;++seed)search(b,black!=0,seed,false,false);
    search(b,false,1,true,false);search(b,true,255,true,false);
    RulesBoard pinned{};pinned[60]=14;pinned[52]=12;pinned[4]=2;pinned[0]=6;
    Machine::check(!rules_legal(pinned,52,43,false,0,255),"forced pinned-bishop probe is independently illegal");
    search(pinned,false,1,false,false,0,255,52*64+43);
    for(unsigned black=0;black<2;++black){
        RulesBoard special{};special[4]=6;special[60]=14;
        const unsigned king=black?4:60,rook=black?7:63,rights=black?3:12;
        special[rook]=uint8_t(black?2:10);search(special,black!=0,1,false,false,rights,255,king*64+king+2);
        special[rook]=0;const unsigned pawn=black?48:8,landing=black?56:0;
        special[pawn]=uint8_t(black?1:9);search(special,black!=0,1,false,false,0,255,pawn*64+landing);
        special[pawn]=0;const unsigned from=black?35:27,victim=from+1,to=black?44:20;
        special[from]=uint8_t(black?1:9);special[victim]=uint8_t(black?9:1);
        search(special,black!=0,1,false,false,0,victim,from*64+to);
    }
    // Black king a8, White king c6; queen b7 is mate, queen c7 is stalemate.
    for(unsigned mate=0;mate<2;++mate){RulesBoard terminal{};terminal[0]=6;terminal[18]=14;terminal[mate?9:10]=13;
        search(terminal,true,71,false,true);Machine::check((word("offset")!=0)==bool(mate),"fallback distinguishes mate score from stalemate");}
    Machine::check(fast>400&&choices.size()>8,"many seeds produce varied early legal choices rather than a fixed first move");
    std::printf("Random CPU: full 65535-state generator, unbiased 4096-pair mapping, %u searches, %u early exits, %u fallbacks, varied legal choices, mate/stalemate, max %u slices: ok\n",searches,fast,fallbacks,max_slices);
}
