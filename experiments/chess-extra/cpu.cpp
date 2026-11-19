// Independent instruction/bus checks for the experimental schedule.
// Reuse only the baseline 6507/3E machine, not its rendering expectations.
#define VCSC_CHESS_MACHINE_ONLY
#include "../../test/vcs_chess.cpp"
struct ExtraMachine : Machine {
   void verify(const char* path,bool shortened,unsigned mixed) {
      active=this;std::ifstream f(path,std::ios::binary);
      f.read(reinterpret_cast<char*>(rom.data()),rom.size());check(f.gcount()==8192,"ROM size");
      for(unsigned p=6144;p+5<=rom.size();++p) {
         if(rom[p]==0x85&&rom[p+1]==0x3e&&rom[p+2]==0x4c&&rom[p+3]==4&&rom[p+4]==0x10) {
            check(!bridge,"ambiguous bridge");bridge=0x1800+p-6144;
         }
      }
      check(bridge!=0,"missing bridge");
      unsigned half=shortened?10:12,banks=shortened?18:16;
      mos6502 cpu(rd,wr,tick);cpu.Reset();uint64_t cycles=0;
      for(unsigned n=0;n<12000000&&boards<7;++n) {
         unsigned pc=cpu.GetPC()&8191;
         if(ram_on&&(pc==0x1000||(drawing&&pc==0x1004&&ram_bank!=ranks-1))) {
            if(!drawing){drawing=true;ranks=0;color_writes=0;resets=0;field_rows=0;board_start=clock;}
            check(ram_bank==ranks,"extra bank order");
            check(clock-board_start==ranks*half*76+(ranks?6:0),"extra bank bridge phase");++ranks;
         }
         if(drawing&&pc>=0x1800&&pc!=bridge&&pc!=bridge+2) {
            check(ranks==banks&&clock-board_start==banks*half*76,"extra drawing budget");
            check(color_writes==banks*half*4+banks*half/2,"extra color count");
            check(resets==banks*half*2,"extra RESP count");
            check(field_rows==banks/2,"extra PF2 count");drawing=false;++boards;
         }
         writes.clear();auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);clock+=cycles-before;
         for(auto w:writes) {
            if(drawing) {
               auto t=clock-board_start+1;auto line=(t-1)/76;auto c=t%76;bool odd=line%2;
               bool first=line%half==0,last=line%half==half-1;
               if(w.first==6||w.first==7) {
                  if((!odd&&!first&&c==6)||(odd&&last&&c==67)) {
                     check(w.first==6&&w.second==0xc3,"extra green label preload");++color_writes;continue;
                  }
                  unsigned file=0;
                  if(!odd){check(w.first==6,"P0 line palette register");check(c==28||c==44||c==57||c==65,"five-copy color timing");file=c==28?1:c==44?3:c==57?5:7;}
                  else{check(w.first==7,"P1 line palette register");check(c==21||c==35||c==49||c==(last?62u:60u),"four-copy color timing");file=c==21?0:c==35?2:c==49?4:6;}
                  auto row=line/(2*half);bool blue=row>=6;
                  if(mixed&&row<8)blue=(((row+(mixed==2?8:0))>>(file/2))&1)^(file%2);
                  check(w.second==(row>=8?0xc3:blue?0x88:0x46),"extra per-piece palette");++color_writes;
               }
               if(w.first==16||w.first==17){check(w.first==16?(c==(odd?25u:47u)):(c==(odd?41u:73u)),"extra RESP timing");++resets;}
               if(w.first==13)check(c==(odd?5u:first?12u:11u)||c==(odd?(last?54u:65u):70u),"extra PF0 timing");
               if(w.first==14)check(c==(odd?13u:first?17u:16u)||c==(odd?30u:36u),"extra PF1 timing");
               if(w.first==15){check(line%(2*half)==0&&c==22,"extra PF2 timing");++field_rows;}
               if(w.first==27)check(odd?c==8:(c==(first?22u:21u)||c==31||c==41||c==54||c==62),"extra P0 glyph timing");
               if(w.first==28)check(odd&&(c==18||c==38||c==46||c==(last?59u:57u)||c==(last?72u:71u)),"extra P1 glyph timing");
               if(w.first==42)check(false,"extra unexpected HMOVE");
            }
            if(w.first==2)clock+=(76-clock%76)%76;
            if(w.first==0){bool next=w.second&2;if(next&&!sync){++frames;if(boards>1){if(cpu_frame_period)check(clock-last_start==cpu_frame_period,"extra CPU frame stability");cpu_frame_period=clock-last_start;}last_start=clock;}sync=next;}
            if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};timer=true;timer_start=clock;loaded=w.second;divisor=d[w.first-0x294];}
         }
      }
      check(boards==7&&frames-boards>=60,"extra startup / seven boards");
      std::puts("extra CPU ok");
   }
};
int main(int argc,char**argv){if(argc<3||argc>4)return 2;ExtraMachine m;m.verify(argv[1],std::atoi(argv[2])!=0,argc==4?unsigned(std::atoi(argv[3])):0);}
