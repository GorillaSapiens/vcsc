// This file is covered under CC0-1.0. See examples/LICENSE.txt.
// Independent, recursive host reference. ROM uses an explicit cartridge-RAM
// stack; this model makes whole board copies and evaluates geometric rays.
using SearchMove = std::pair<unsigned,unsigned>;
static RulesBoard search_apply(RulesBoard b,SearchMove move,unsigned ep) {
    const auto [from,to]=move;if(from==64)return b;
    const unsigned piece=b[from];b[from]=0;
    if((piece&7)==1){
        if(from%8!=to%8&&!b[to])b.at(ep)=0;
        b[to]=uint8_t((to<8||to>=56)?((piece&8)|5):piece);
    }else{
        b[to]=uint8_t(piece);
        if((piece&7)==6&&std::abs(int(to)-int(from))==2){b[from+(to>from?3:-4)]=0;b[(from+to)/2]=uint8_t((piece&8)|2);}
    }
    return b;
}
static unsigned search_rights(unsigned rights,SearchMove move) {
    for(unsigned square:{move.first,move.second}){
        if(square==0)rights&=~1u;
        if(square==7)rights&=~2u;
        if(square==4)rights&=~3u;
        if(square==56)rights&=~4u;
        if(square==63)rights&=~8u;
        if(square==60)rights&=~12u;
    }
    return rights;
}
static unsigned search_ep(const RulesBoard& b,SearchMove move) {
    return (b[move.first]&7)==1&&std::abs(int(move.second)-int(move.first))==16?move.second:255;
}
static int search_evaluate(const RulesBoard& b,bool black) {
    constexpr int worth[]={0,100,500,300,310,900,0,0},weight[]={0,2,0,8,4,1,0,0};
    int value=0;unsigned king=64;
    for(unsigned at=0;at<64;++at){
        const auto piece=b[at];if(!piece)continue;
        const int sign=bool(piece&8)!=black?1:-1,type=piece&7;
        const int center=int(std::min({at%8,7-at%8,at/8,7-at/8}));
        const int progress=type==1?2*int((piece&8)?7-at/8:at/8):0;
        const unsigned home=(piece&8)?at^56:at;
        const int development=((type==3&&home!=1&&home!=6)||(type==4&&home!=2&&home!=5)||(type==6&&(home==2||home==6)))?24:0;
        value+=sign*(worth[type]+(type==5?0:weight[type]*center)+progress+development);
        if(piece==(black?6:14))king=at;
    }
    if(king<64&&rules_attacked(b,king,black?0:8))value-=20;
    return value;
}
static int search_node(const RulesBoard& b,bool black,unsigned rights,unsigned ep,unsigned remaining,unsigned ply,int alpha,int beta,unsigned horizon=6) {
    int best=-30001;bool found=false;
    unsigned king=64;for(unsigned at=0;at<64;++at)if(b[at]==(black?6:14))king=at;
    const bool checked=rules_attacked(b,king,black?0:8);
    if(!remaining){
        bool legal=false;for(unsigned from=0;from<64&&!legal;++from)for(unsigned to=0;to<64&&!legal;++to)legal=rules_legal(b,from,to,black,rights,ep);
        if(!legal)return checked?-30000+int(ply):0;
        if(ply>=6||ply>=horizon)return search_evaluate(b,black);
        found=true;
        if(!checked){best=search_evaluate(b,black);if(best>=beta)return best;alpha=std::max(alpha,best);}
    }
    for(unsigned index=0;index<64;++index)for(unsigned to=0;to<64;++to){
        const unsigned from=index^(black?6:57);
        if(!rules_legal(b,from,to,black,rights,ep))continue;
        found=true;
        const bool pawn=(b[from]&7)==1;
        if(!remaining&&!checked&&!b[to]&&!(pawn&&(to<8||to>=56||from%8!=to%8)))continue;
        const auto move=SearchMove{from,to};
        const int score=-search_node(search_apply(b,move,ep),!black,search_rights(rights,move),search_ep(b,move),remaining?remaining-1:0,ply+1,-beta,-alpha,horizon);
        best=std::max(best,score);alpha=std::max(alpha,score);if(alpha>=beta)return best;
    }
    if(found)return best;
    return checked?-30000+int(ply):0;
}
static SearchMove search_best(const RulesBoard& b,bool black,unsigned rights,unsigned ep,unsigned level=1,SearchMove previous={64,64}) {
    SearchMove best{64,64};int best_score=-30001;
    for(unsigned index=0;index<64;++index)for(unsigned to=0;to<64;++to){
        const unsigned from=index^(black?6:57);
        if(!rules_legal(b,from,to,black,rights,ep))continue;
        const auto move=SearchMove{from,to};
        int score=-search_node(search_apply(b,move,ep),!black,search_rights(rights,move),search_ep(b,move),level-1,1,-30001,-best_score,level+2);
        if(from==previous.second&&to==previous.first&&std::abs(score)<29000)score-=16;
        if(score>best_score){best_score=score;best={from,to};}
    }
    return best;
}
