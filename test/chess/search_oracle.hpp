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
    constexpr int worth[]={0,100,500,300,310,900,0,0},threat[]={0,8,40,24,24,72,255,0};
    int value=0;unsigned king=64;
    for(unsigned at=0;at<64;++at){
        const auto piece=b[at];if(!piece)continue;
        const int sign=bool(piece&8)!=black?1:-1,type=piece&7;
        value+=sign*(worth[type]+(type==6?0:int(std::min({at%8,7-at%8,at/8,7-at/8}))));
        if(piece==(black?6:14))king=at;
        if(type!=2&&type!=4&&type!=5)continue;
        for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx){
            if((!dx&&!dy)||(type==2&&dx&&dy)||(type==4&&(!dx||!dy)))continue;
            unsigned first=0;
            for(int x=int(at%8)+dx,y=int(at/8)+dy;x>=0&&x<8&&y>=0&&y<8;x+=dx,y+=dy){
                const unsigned p=b[unsigned(y*8+x)];if(!p)continue;
                if((p&8)==(piece&8))break;
                if(!first){first=p;continue;}
                if((p&7)==6)value+=sign*threat[first&7];
                else if(threat[first&7]>threat[p&7])value+=sign*threat[p&7];
                break;
            }
        }
    }
    if(king<64&&rules_attacked(b,king,black?0:8))value-=20;
    return value;
}
static int search_node(const RulesBoard& b,bool black,unsigned rights,unsigned ep,unsigned remaining,unsigned ply,int alpha,int beta) {
    int best=-30001;bool found=false;
    for(unsigned from=0;from<64;++from)for(unsigned to=0;to<64;++to){
        if(!rules_legal(b,from,to,black,rights,ep))continue;
        found=true;if(!remaining)return search_evaluate(b,black);
        const auto move=SearchMove{from,to};
        const int score=-search_node(search_apply(b,move,ep),!black,search_rights(rights,move),search_ep(b,move),remaining-1,ply+1,-beta,-alpha);
        best=std::max(best,score);alpha=std::max(alpha,score);if(alpha>=beta)return best;
    }
    if(found)return best;
    unsigned king=64;for(unsigned at=0;at<64;++at)if(b[at]==(black?6:14))king=at;
    return rules_attacked(b,king,black?0:8)?-30000+int(ply):0;
}
static SearchMove search_best(const RulesBoard& b,bool black,unsigned rights,unsigned ep,unsigned level=1) {
    SearchMove best{64,64};int best_score=-30001;
    for(unsigned from=0;from<64;++from)for(unsigned to=0;to<64;++to){
        if(!rules_legal(b,from,to,black,rights,ep))continue;
        const auto move=SearchMove{from,to};
        const int score=-search_node(search_apply(b,move,ep),!black,search_rights(rights,move),search_ep(b,move),level-1,1,-30001,-best_score);
        if(score>best_score){best_score=score;best={from,to};}
    }
    return best;
}
