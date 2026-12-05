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
        if(ax==1)return dy==forward&&b[to]!=0;
        if(dx||b[to])return false;
        if(dy==forward)return true;
        return dy==2*forward&&from/8==((b[from]&8)?6u:1u)&&!b[int(from)+8*forward];
    }
    if(p==3)return (ax==1&&ay==2)||(ax==2&&ay==1);
    if(p==6)return ax<=1&&ay<=1;
    if(p==2&&dx&&dy)return false;
    if(p==4&&ax!=ay)return false;
    if(p==5&&dx&&dy&&ax!=ay)return false;
    if(p!=2&&p!=4&&p!=5)return false;
    const int step=(dx>0)-(dx<0)+8*((dy>0)-(dy<0));
    for(int at=int(from)+step;at!=int(to);at+=step)if(b[unsigned(at)])return false;
    return true;
}
static bool rules_attacked(const RulesBoard& b,unsigned square,unsigned color) {
    for(unsigned at=0;at<64;++at)
        if(b[at]&&(b[at]&8)!=color&&rules_shape(b,at,square,true))return true;
    return false;
}
static bool rules_legal(RulesBoard b,unsigned from,unsigned to,bool black,unsigned rights=0,unsigned ep=255,bool sandbox=false) {
    if(!b[from]||bool(b[from]&8)==black||from==to)return false;
    if(b[to]&&((b[from]&8)==(b[to]&8)||(b[to]&7)==6))return false;
    const unsigned color=b[from]&8;
    if((b[from]&7)==6&&std::abs(int(to)-int(from))==2){
        const unsigned home=color?60:4;
        const bool kingside=to>from;
        const unsigned rook=home+(kingside?3:-4),landing=home+(kingside?1:-1);
        const unsigned bit=(color?4:1)*(kingside?2:1);
        if(from!=home||!(rights&bit)||b[rook]!=(color|2))return false;
        for(int at=int(home)+(kingside?1:-1);at!=int(rook);at+=kingside?1:-1)if(b[unsigned(at)])return false;
        if(rules_attacked(b,home,color))return false;
        RulesBoard transit=b;transit[home]=0;transit[landing]=uint8_t(color|6);
        if(rules_attacked(transit,landing,color))return false;
        b[rook]=0;b[landing]=uint8_t(color|2);
    }else if((b[from]&7)==1&&!b[to]&&from%8!=to%8){
        const int forward=color?-8:8;
        if(ep>=64||ep/8!=from/8||std::abs(int(ep)-int(from))!=1||int(to)!=int(ep)+forward||b[ep]!=(b[from]^8))return false;
        b[ep]=0;
    }else if(!rules_shape(b,from,to,false))return false;
    b[to]=b[from];b[from]=0;
    unsigned king=64;
    for(unsigned at=0;at<64;++at)if(b[at]==((b[to]&8)|6))king=at;
    if(king==64)return sandbox;
    return !rules_attacked(b,king,color);
}
[[maybe_unused]] static void check_rules_rom(Machine& m,mos6502& cpu,const std::map<std::string,unsigned>& symbols) {
    auto state=[&](const char* name)->uint8_t&{return m.riot.at(symbols.at(name)-128);};
    struct Fixture { RulesBoard board;unsigned rights=0,ep=255;bool sandbox=false; };
    std::vector<Fixture> fixtures;
    RulesBoard opening{};
    const unsigned back[]={2,3,4,5,6,4,3,2};
    for(unsigned f=0;f<8;++f){opening[f]=uint8_t(back[f]);opening[8+f]=1;opening[48+f]=9;opening[56+f]=uint8_t(back[f]|8);}
    fixtures.push_back({opening});
    for(unsigned piece=1;piece<=6;++piece){
        RulesBoard b{};b[60]=14;b[4]=6;b[36]=uint8_t(piece|8);b[19]=1;b[27]=3;b[45]=9;
        if(piece==6)b[60]=0;
        fixtures.push_back({b});
        // Mirror and exchange sides to cover black pawn direction and ranks.
        RulesBoard reversed{};
        for(unsigned at=0;at<64;++at)if(b[at])reversed[63-at]=uint8_t(b[at]^8);
        fixtures.push_back({reversed});
    }
    for(unsigned attacker:{1u,2u,3u,4u,5u,6u}){
        RulesBoard b{};b[60]=14;b[0]=6;b[52]=10;b[4]=uint8_t(attacker);b[43]=1;b[59]=9;
        if(attacker==6)b[0]=0;
        fixtures.push_back({b}); // Pins, captures, interpositions and king escapes.
    }
    RulesBoard adjacent{};adjacent[36]=14;adjacent[20]=6;adjacent[27]=1;adjacent[44]=9;fixtures.push_back({adjacent});
    RulesBoard promotion{};promotion[60]=14;promotion[4]=6;promotion[8]=9;promotion[55]=1;fixtures.push_back({promotion});
    RulesBoard sandbox{};sandbox[12]=9;sandbox[52]=1;fixtures.push_back({sandbox,0,255,true});fixtures.push_back({sandbox});
    for(unsigned color:{0u,8u})for(unsigned file=0;file<8;++file){
        RulesBoard b{};b[60]=14;b[4]=6;const unsigned from=(color?8:48)+file;b[from]=uint8_t(color|1);
        for(int dx:{-1,1})if(int(file)+dx>=0&&int(file)+dx<8)b[unsigned(int(from)+(color?-8:8)+dx)]=uint8_t((color^8)|2);
        fixtures.push_back({b});
    }
    RulesBoard pinned_promotion{};pinned_promotion[60]=14;pinned_promotion[7]=6;pinned_promotion[12]=9;pinned_promotion[4]=2;pinned_promotion[3]=4;fixtures.push_back({pinned_promotion});
    for(unsigned color:{0u,8u}){
        RulesBoard castle{};const unsigned home=color?60:4;
        castle[home]=uint8_t(color|6);castle[color?4:60]=uint8_t((color^8)|6);
        castle[home-4]=castle[home+3]=uint8_t(color|2);
        for(unsigned rights:{0u,1u,2u,4u,8u,15u})fixtures.push_back({castle,rights});
        for(unsigned file=0;file<8;++file){
            auto blocked=castle;blocked[home/8*8+file]=uint8_t(color|3);fixtures.push_back({blocked,15});
            auto attacked=castle;attacked[(color?16:40)+file]=uint8_t((color^8)|2);fixtures.push_back({attacked,15});
        }
        auto missing=castle;missing[home-4]=missing[home+3]=0;fixtures.push_back({missing,15});
        for(unsigned from:{26u,27u,28u,29u})for(int direction:{-1,1}){
            RulesBoard ep{};ep[60]=14;ep[4]=6;ep[from]=9;const unsigned victim=unsigned(int(from)+direction);ep[victim]=1;
            if(!color){RulesBoard mirrored{};for(unsigned at=0;at<64;++at)if(ep[at])mirrored[at^56]=uint8_t(ep[at]^8);ep=mirrored;}
            const unsigned target=color?victim:victim^56;
            fixtures.push_back({ep,0,target});fixtures.push_back({ep}); // Available and expired.
            // Removing both pawns may expose a horizontal rook attack.
            auto pinned=ep;pinned[color?60:4]=0;pinned[color?24:32]=uint8_t(color|6);pinned[color?31:39]=uint8_t((color^8)|2);
            fixtures.push_back({pinned,0,target});
        }
    }
    unsigned checks=0,max_cycles=0;
    for(const auto& fixture:fixtures)for(unsigned side=0;side<2;++side)for(unsigned from=0;from<64;++from){
        const auto& board=fixture.board;
        if(!board[from]||bool(board[from]&8)==bool(side))continue;
        for(unsigned to=0;to<64;++to){
            for(unsigned at=0;at<32;++at)m.board_data()[at]=uint8_t(board[at*2]|(board[at*2+1]<<4));
            state("ui_selected")=uint8_t(from);state("ui_cursor")=uint8_t(to);state("flipped")=uint8_t(side);state("ui_valid")=0;
            state("ui_joy")=uint8_t(240|fixture.rights);state("ui_ep")=uint8_t(fixture.ep);
            state("ui_reset")=fixture.sandbox?2:0;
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
                if(m.clock-start>2800)std::fprintf(stderr,"rules budget fixture%u from%u to%u cycles%llu\n",unsigned(&fixture-fixtures.data()),from,to,static_cast<unsigned long long>(m.clock-start));
                Machine::check(m.clock-start<=2800,"rules blank-interval cycle budget");
            }
            const bool expected=rules_legal(board,from,to,side!=0,fixture.rights,fixture.ep,fixture.sandbox);
            if(state("ui_valid")!=(expected?0xc6:0x46))std::fprintf(stderr,"rules fixture%u side%u from%u to%u actual%02x expected%02x\n",unsigned(&fixture-fixtures.data()),side,from,to,state("ui_valid"),expected?0xc6:0x46);
            Machine::check(state("ui_valid")==unsigned(expected?0xc6:0x46),"ROM legality versus independent model");
            for(unsigned at=0;at<32;++at)Machine::check(m.board_data()[at]==unsigned(board[at*2]|(board[at*2+1]<<4)),"rules evaluation leaves board unchanged");
            Machine::check((state("ui_joy")&15)==fixture.rights&&state("ui_ep")==fixture.ep,"validation preserves special-move history");
            ++checks;
        }
    }
    std::printf("Rules ROM: %u candidate moves, max %u cycles per slice: ok\n",checks,max_cycles);
}
