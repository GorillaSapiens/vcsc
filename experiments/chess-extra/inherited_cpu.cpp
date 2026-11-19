// Independent schedule and per-square palette oracle for inherited labels.
#define VCSC_CHESS_MACHINE_ONLY
#include "../../test/vcs_chess.cpp"
struct InheritedMachine : Machine {
   void verify(const char* path,unsigned mixed,bool checker,bool style,bool flipped,bool test_flip) {
       console_switches=flipped?247:255;
      active=this;std::ifstream f(path,std::ios::binary);
      f.read(reinterpret_cast<char*>(rom.data()),rom.size());check(f.gcount()==8192,"inherited ROM size");
       for(unsigned p=6144;p+7<=rom.size();++p)if(rom[p]==0x85&&rom[p+1]==0x3e&&(style?(rom[p+2]==0x86&&rom[p+3]==0x4d&&rom[p+4]==0x4c&&rom[p+5]==6&&rom[p+6]==0x10):(rom[p+2]==0x4c&&rom[p+3]==4&&rom[p+4]==0x10))){check(!bridge,"ambiguous inherited bridge");bridge=0x1800+p-6144;}
       check(bridge!=0,"missing inherited bridge");
       unsigned high_bridge=0;
       if(style){for(unsigned p=6144;p+9<=rom.size();++p)if(rom[p]==0x09&&rom[p+1]==0x10&&rom[p+2]==0x85&&rom[p+3]==0x3e&&rom[p+4]==0x86&&rom[p+5]==0x4d&&rom[p+6]==0x4c&&rom[p+7]==7&&rom[p+8]==0x10){check(!high_bridge,"ambiguous high bank bridge");high_bridge=0x1800+p-6144;}check(high_bridge!=0,"missing high bank bridge");}
      unsigned moves=0,modes=0,glyphs=0,hmp0=0,hmp1=0;
       unsigned half=style?10:12,banks=style?18:16;
       unsigned previous_frame_boards=0;bool previous_board_frame=false;
      mos6502 cpu(rd,wr,tick);cpu.Reset();uint64_t cycles=0;
      for(unsigned n=0;n<14000000&&boards<7;++n){
         unsigned pc=cpu.GetPC()&8191;
          if(ram_on&&(pc==0x1000||(drawing&&pc==(style?(ranks==1?0x1007:0x1006):0x1004)&&ram_bank!=(style?(ranks+15)%18:ranks-1)))){
            if(!drawing){drawing=true;ranks=0;color_writes=0;resets=0;moves=0;modes=0;glyphs=0;field_rows=0;board_start=clock;
               check(hmp0==0x10&&hmp1==0,"inherited motion preload");}
             check(ram_bank==(style?(ranks+16)%18:ranks),"inherited bank order");
             check(clock-board_start==ranks*half*76+(ranks?(style?(ranks==1?11:9):6):0),"inherited bank bridge phase");++ranks;
         }
          if(drawing&&pc>=0x1800&&pc!=bridge&&pc!=bridge+2&&(!style||(pc!=bridge+4&&pc!=high_bridge&&pc!=high_bridge+2&&pc!=high_bridge+4&&pc!=high_bridge+6))){
            check(ranks==banks&&clock-board_start==banks*half*76,"inherited drawing budget");
            check(color_writes==banks*half/2*9&&resets==banks*half*4&&moves==(style?0:banks*half/2)&&modes==banks*half&&glyphs==banks*half/2*9-(checker?banks/2*3:0)&&field_rows==(checker?banks/2*3:0),"inherited strobe counts");drawing=false;++boards;
            if(style&&(boards==2||boards==4)){if(!test_flip)console_switches^=8;flipped=!flipped;}
         }
         writes.clear();auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);clock+=cycles-before;
         for(auto w:writes){
            if(drawing){
               auto t=clock-board_start;auto line=(t-1)/76;auto c=t%76;bool odd=line%2;
               if(w.first==6||w.first==7){
                   if(odd&&c==16){check(w.first==6&&w.second==(style?0x46:0xc3),"inherited label color");}
                  else{
                     unsigned file=0;
                      if(!odd){check(c==(style?19u:14u)||c==(style?27u:22u)||c==(style?44u:38u)||c==(style?54u:49u),"inherited even colors");file=c==(style?19u:14u)?0:c==(style?27u:22u)?2:c==(style?44u:38u)?4:6;}
                     else{check(c==11||c==(style?29u:28u)||c==54||c==65,"inherited odd colors");file=c==11?3:c==(style?29u:28u)?1:c==54?5:7;}
                     check(w.first==((file%4)<2?6u:7u),"inherited palette register");
                      unsigned row=unsigned(line/(2*half)),square=row*8+file;
                      if(style&&flipped&&row<8)square=63-square;
                      unsigned source_row=square/8,source_file=square%8;bool blue=source_row>=6;
                      if(mixed)blue=(((source_row+(mixed==2?8:0))>>(source_file/2))&1)^(source_file%2);
                      unsigned expected=style?(row>=8||square==27?0x46:blue?0x0e:0):(blue?0x88:0x46);
                      if(style&&line==160&&(file==0||file==2))expected=0x0e; // Footer lead-in glyphs are blank.
                     if(w.second!=expected)std::fprintf(stderr,"palette line %llu cycle %llu file %u got %02x expected %02x\n",static_cast<unsigned long long>(line),static_cast<unsigned long long>(c),file,w.second,expected);
                     check(w.second==expected,"inherited independent side colors");
                  }++color_writes;
               }
               if(w.first==16||w.first==17){check(w.first==16?(odd?(c==36||c==62):(c==30||c==68)):(odd?(c==24||c==46||c==73):c==41),"inherited RESP schedule");++resets;}
                if(w.first==4){check(c==(odd?(style?41u:39u):(style?59u:65u))&&w.second==(odd?4:6),"inherited NUSIZ schedule");++modes;}
               if(w.first==42){check(odd&&c==3,"inherited early HMOVE");++moves;}
                if(w.first==27){check(odd?(c==(style?32u:31u)||c==51):(c==(style?16u:11u)||c==35||c==(style?74u:73u)),"inherited GRP0 timing");++glyphs;}
                if(w.first==28){check(odd?(c==8||c==59):(c==(style?24u:19u)||c==(style?51u:46u)),"inherited GRP1 timing");++glyphs;}
                if(style&&w.first==13){
                   bool dark=line<160&&(line/20)%2==0;
                   check(c==(odd?3u:9u)||(!odd&&(c==6||c==8))||c==(odd?70u:64u),"plain margin PF0 timing");
                   check((w.second&0xf0)==(c<=9?0:dark?0xc0:0),"plain margin PF0 mask");
                }else if(w.first==13||w.first==14||w.first==15||(style&&w.first==31)){
                   if(line%(2*half))std::fprintf(stderr,"checker transition boards=%u line=%llu c=%llu reg=%u value=%u pc=%04x bank=%u\n",boards,static_cast<unsigned long long>(line),static_cast<unsigned long long>(c),w.first,w.second,cpu.GetPC(),ram_bank);
                  check(checker&&line%(2*half)==0,"inherited checker rank boundary");
                   check(c==(w.first==13||w.first==31?(style?16u:11u):w.first==14?(style?24u:19u):35u),"inherited checker write deadline");
                   bool dark=((line/(2*half))%2)^(style?1:0);unsigned expected=w.first==13?(dark?0xc0:0):(dark?0xc3:0x3c);
                   if(style&&line>=160)expected=0;
                   else if(style&&w.first==31)expected=dark?2:0;
                   else if(style&&w.first==14&&dark)expected=3;
                  check(w.second==expected,"inherited checker masks");++field_rows;
               }
            }
            if(w.first==2)clock+=(76-clock%76)%76;
            if(w.first==32)hmp0=w.second;
            if(w.first==33)hmp1=w.second;
            if(w.first==43){hmp0=0;hmp1=0;}
             if(w.first==0){bool next=w.second&2;if(next&&!sync){++frames;bool board_frame=boards>previous_frame_boards;if(boards>1&&board_frame&&previous_board_frame){if(cpu_frame_period)check(clock-last_start==cpu_frame_period,"inherited CPU board frame stability");cpu_frame_period=clock-last_start;}previous_frame_boards=boards;previous_board_frame=board_frame;last_start=clock;}sync=next;}
            if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};timer=true;timer_start=clock;loaded=w.second;divisor=d[w.first-0x294];}
         }
      }
       if(boards!=7)std::fprintf(stderr,"startup boards=%u frames=%u bank=%u ram=%u pc=%04x\n",boards,frames,bank,ram_on?ram_bank:255,cpu.GetPC());
       check(boards==7&&frames-boards>=60,"inherited startup and seven boards");
      std::puts("inherited CPU ok");
   }
};
int main(int argc,char**argv){if(argc<4||argc>7)return 2;InheritedMachine m;m.verify(argv[1],unsigned(std::atoi(argv[2])),std::atoi(argv[3])!=0,argc>=5&&std::atoi(argv[4])!=0,argc>=6&&std::atoi(argv[5])!=0,argc==7&&std::atoi(argv[6])!=0);}
