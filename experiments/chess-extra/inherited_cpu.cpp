// Independent schedule and per-square palette oracle for inherited labels.
#define VCSC_CHESS_MACHINE_ONLY
#include "../../test/vcs_chess.cpp"
struct InheritedMachine : Machine {
   void verify(const char* path,unsigned mixed,bool checker) {
      active=this;std::ifstream f(path,std::ios::binary);
      f.read(reinterpret_cast<char*>(rom.data()),rom.size());check(f.gcount()==8192,"inherited ROM size");
      for(unsigned p=6144;p+5<=rom.size();++p)if(rom[p]==0x85&&rom[p+1]==0x3e&&rom[p+2]==0x4c&&rom[p+3]==4&&rom[p+4]==0x10){check(!bridge,"ambiguous inherited bridge");bridge=0x1800+p-6144;}
      check(bridge!=0,"missing inherited bridge");
      unsigned moves=0,modes=0,glyphs=0,hmp0=0,hmp1=0;
      mos6502 cpu(rd,wr,tick);cpu.Reset();uint64_t cycles=0;
      for(unsigned n=0;n<14000000&&boards<7;++n){
         unsigned pc=cpu.GetPC()&8191;
         if(ram_on&&(pc==0x1000||(drawing&&pc==0x1004&&ram_bank!=ranks-1))){
            if(!drawing){drawing=true;ranks=0;color_writes=0;resets=0;moves=0;modes=0;glyphs=0;field_rows=0;board_start=clock;
               check(hmp0==0x10&&hmp1==0,"inherited motion preload");}
            check(ram_bank==ranks,"inherited bank order");
            check(clock-board_start==ranks*12*76+(ranks?6:0),"inherited bank bridge phase");++ranks;
         }
         if(drawing&&pc>=0x1800&&pc!=bridge&&pc!=bridge+2){
            check(ranks==16&&clock-board_start==192*76,"inherited drawing budget");
            check(color_writes==864&&resets==768&&moves==96&&modes==192&&glyphs==(checker?840u:864u)&&field_rows==(checker?24u:0u),"inherited strobe counts");drawing=false;++boards;
         }
         writes.clear();auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);clock+=cycles-before;
         for(auto w:writes){
            if(drawing){
               auto t=clock-board_start;auto line=(t-1)/76;auto c=t%76;bool odd=line%2;
               if(w.first==6||w.first==7){
                  if(odd&&c==16){check(w.first==6&&w.second==0xc3,"inherited green label");}
                  else{
                     unsigned file=0;
                     if(!odd){check(c==14||c==22||c==38||c==49,"inherited even colors");file=c==14?0:c==22?2:c==38?4:6;}
                     else{check(c==11||c==28||c==54||c==65,"inherited odd colors");file=c==11?3:c==28?1:c==54?5:7;}
                     check(w.first==((file%4)<2?6u:7u),"inherited palette register");
                     unsigned row=unsigned(line/24);bool blue=row>=6;
                     if(mixed)blue=(((row+(mixed==2?8:0))>>(file/2))&1)^(file%2);
                     check(w.second==(blue?0x88:0x46),"inherited independent side colors");
                  }++color_writes;
               }
               if(w.first==16||w.first==17){check(w.first==16?(odd?(c==36||c==62):(c==30||c==68)):(odd?(c==24||c==46||c==73):c==41),"inherited RESP schedule");++resets;}
               if(w.first==4){check(c==(odd?39u:65u)&&w.second==(odd?4:6),"inherited NUSIZ schedule");++modes;}
               if(w.first==42){check(odd&&c==3,"inherited early HMOVE");++moves;}
               if(w.first==27){check(odd?(c==31||c==51):(c==11||c==35||c==73),"inherited GRP0 timing");++glyphs;}
               if(w.first==28){check(odd?(c==8||c==59):(c==19||c==46),"inherited GRP1 timing");++glyphs;}
               if(w.first==13||w.first==14||w.first==15){
                  check(checker&&line%24==0,"inherited checker rank boundary");
                  check(c==(w.first==13?11u:w.first==14?19u:35u),"inherited checker write deadline");
                  bool dark=(line/24)%2;check(w.second==(w.first==13?(dark?0xc0:0):(dark?0xc3:0x3c)),"inherited checker masks");++field_rows;
               }
            }
            if(w.first==2)clock+=(76-clock%76)%76;
            if(w.first==32)hmp0=w.second;
            if(w.first==33)hmp1=w.second;
            if(w.first==43){hmp0=0;hmp1=0;}
            if(w.first==0){bool next=w.second&2;if(next&&!sync){++frames;if(boards>1){if(cpu_frame_period)check(clock-last_start==cpu_frame_period,"inherited CPU frame stability");cpu_frame_period=clock-last_start;}last_start=clock;}sync=next;}
            if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};timer=true;timer_start=clock;loaded=w.second;divisor=d[w.first-0x294];}
         }
      }
      check(boards==7&&frames-boards>=60,"inherited startup and seven boards");
      std::puts("inherited CPU ok");
   }
};
int main(int argc,char**argv){if(argc!=4)return 2;InheritedMachine m;m.verify(argv[1],unsigned(std::atoi(argv[2])),std::atoi(argv[3])!=0);}
