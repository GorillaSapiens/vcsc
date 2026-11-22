// Independent host-side rules model versus the actual bank-6 6507 routines.
// Fixture setup writes logical board RAM only; each validation runs ROM code.
#include <algorithm>
#include <cmath>

using RulesBoard = std::array<uint8_t,64>;
static bool rules_shape(const RulesBoard& b,unsigned from,unsigned to,bool attack) {
    if(from==to)return false;
    const unsigned p=b[from]&7;
    const int dx=int(to%8)-int(from%8),dy=int(to/8)-int(from/8);
    const int ax=std::abs(dx),ay=std::abs(dy);
    if(p==1){
        const int forward=(b[from]&8)?-1:1;
        if(attack)return ax==1&&dy==forward;
        if(to/8==0||to/8==7)return false; // No promotion UI yet.
        if(ax==1)return dy==forward&&b[to]!=0;
        if(dx||b[to])return false;
        if(dy==forward)return true;
        return dy==2*forward&&from/8==((b[from]&8)?6u:1u)&&!b[int(from)+8*forward];
    }
    if(p==3)return (ax==1&&ay==2)||(ax==2&&ay==1);
    if(p==6)return ax<=1&&ay<=1; // No castling history/UI yet.
    if(p==2&&dx&&dy)return false;
    if(p==4&&ax!=ay)return false;
    if(p==5&&dx&&dy&&ax!=ay)return false;
    if(p!=2&&p!=4&&p!=5)return false;
    const int step=(dx>0)-(dx<0)+8*((dy>0)-(dy<0));
    for(int at=int(from)+step;at!=int(to);at+=step)if(b[unsigned(at)])return false;
    return true;
}
static bool rules_legal(RulesBoard b,unsigned from,unsigned to,bool black) {
    if(!b[from]||bool(b[from]&8)==black||from==to)return false;
    if(b[to]&&((b[from]&8)==(b[to]&8)||(b[to]&7)==6))return false;
    if(!rules_shape(b,from,to,false))return false;
    b[to]=b[from];b[from]=0;
    unsigned king=64;
    for(unsigned at=0;at<64;++at)if(b[at]==((b[to]&8)|6))king=at;
    if(king==64)return false;
    for(unsigned at=0;at<64;++at)
        if(b[at]&&(b[at]&8)!=(b[to]&8)&&rules_shape(b,at,king,true))return false;
    return true;
}
static void check_rules_rom(Machine& m,mos6502& cpu,const std::map<std::string,unsigned>& symbols) {
    auto state=[&](const char* name)->uint8_t&{return m.riot.at(symbols.at(name)-128);};
    std::vector<RulesBoard> fixtures;
    RulesBoard opening{};
    const unsigned back[]={2,3,4,5,6,4,3,2};
    for(unsigned f=0;f<8;++f){opening[f]=uint8_t(back[f]);opening[8+f]=1;opening[48+f]=9;opening[56+f]=uint8_t(back[f]|8);}
    fixtures.push_back(opening);
    for(unsigned piece=1;piece<=6;++piece){
        RulesBoard b{};b[60]=14;b[4]=6;b[36]=uint8_t(piece|8);b[19]=1;b[27]=3;b[45]=9;
        if(piece==6)b[60]=0;
        fixtures.push_back(b);
        // Mirror and exchange sides to cover black pawn direction and ranks.
        RulesBoard reversed{};
        for(unsigned at=0;at<64;++at)if(b[at])reversed[63-at]=uint8_t(b[at]^8);
        fixtures.push_back(reversed);
    }
    for(unsigned attacker:{1u,2u,3u,4u,5u,6u}){
        RulesBoard b{};b[60]=14;b[0]=6;b[52]=10;b[4]=uint8_t(attacker);b[43]=1;b[59]=9;
        if(attacker==6)b[0]=0;
        fixtures.push_back(b); // Pins, captures, interpositions and king escapes.
    }
    RulesBoard adjacent{};adjacent[36]=14;adjacent[20]=6;adjacent[27]=1;adjacent[44]=9;fixtures.push_back(adjacent);
    RulesBoard promotion{};promotion[60]=14;promotion[4]=6;promotion[8]=9;promotion[55]=1;fixtures.push_back(promotion);
    unsigned checks=0,max_cycles=0;
    for(const auto& board:fixtures)for(unsigned side=0;side<2;++side)for(unsigned from=0;from<64;++from){
        if(!board[from]||bool(board[from]&8)==bool(side))continue;
        for(unsigned to=0;to<64;++to){
            for(unsigned at=0;at<32;++at)m.riot[at]=uint8_t(board[at*2]|(board[at*2+1]<<4));
            state("ui_selected")=uint8_t(from);state("ui_cursor")=uint8_t(to);state("flipped")=uint8_t(side);state("ui_valid")=0;
            m.drawing=false;m.ram_on=false;m.bank=6;
            for(unsigned chunk=0;chunk<100&&state("ui_valid")<64;++chunk){
                m.timer=true;m.timer_start=m.clock;m.loaded=52;m.divisor=64;
                m.riot[127]=0x17;m.riot[126]=0xff;cpu.SetS(0xfd);cpu.SetPC(uint16_t(symbols.at("ui_rules_step")));
                const uint64_t start=m.clock;uint64_t cycles=0;
                for(unsigned n=0;cpu.GetPC()!=0x1800;++n){
                    Machine::check(n<10000,"bounded rules instruction count");
                    const uint64_t before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
                }
                max_cycles=std::max(max_cycles,unsigned(m.clock-start));
                Machine::check(m.clock-start<=2800,"rules blank-interval cycle budget");
            }
            const bool expected=rules_legal(board,from,to,side!=0);
            if(state("ui_valid")!=(expected?0xc6:0x46))std::fprintf(stderr,"rules fixture%u side%u from%u to%u actual%02x expected%02x\n",unsigned(&board-fixtures.data()),side,from,to,state("ui_valid"),expected?0xc6:0x46);
            Machine::check(state("ui_valid")==unsigned(expected?0xc6:0x46),"ROM legality versus independent model");
            for(unsigned at=0;at<32;++at)Machine::check(m.riot[at]==unsigned(board[at*2]|(board[at*2+1]<<4)),"rules evaluation leaves board unchanged");
            ++checks;
        }
    }
    std::printf("Rules ROM: %u candidate moves, max %u cycles per slice: ok\n",checks,max_cycles);
}
