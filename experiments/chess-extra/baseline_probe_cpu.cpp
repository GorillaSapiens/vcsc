// Independent bus/timing oracle for the original-schedule label experiment.
#define VCSC_CHESS_MACHINE_ONLY
#include "../../test/vcs_chess.cpp"
struct BaselineProbe : Machine {
   void verify(const char* path,unsigned pattern,bool motion) {
      active=this;std::ifstream f(path,std::ios::binary);
      f.read(reinterpret_cast<char*>(rom.data()),rom.size());check(f.gcount()==8192,"baseline probe ROM size");
      for(unsigned p=6144;p+6<=rom.size();++p) {
         if(rom[p]==0xe8&&rom[p+1]==0x86&&rom[p+2]==0x3e&&rom[p+3]==0x4c&&rom[p+4]==5&&rom[p+5]==0x10) {
            check(!bridge,"ambiguous baseline bridge");bridge=0x1800+p-6144;
         }
      }
      check(bridge!=0,"missing baseline bridge");
      unsigned pairs=0,modes=0,graphics=0,moves=0,hmp0=0,hmp1=0;
      mos6502 cpu(rd,wr,tick);cpu.Reset();uint64_t cycles=0;
      for(unsigned n=0;n<16000000&&boards<7;++n) {
         unsigned pc=cpu.GetPC()&8191;
         if(ram_on&&(pc==0x1000||(drawing&&pc==0x1005))) {
            // Internal pair starts are JMPs to offsets other than $1000.
            if(!drawing){drawing=true;board_start=clock;pairs=0;modes=0;graphics=0;resets=0;moves=0;
               check(hmp0==(motion?0x10u:0u)&&hmp1==0,"baseline motion preload");}
            check(ram_bank==pairs/6,"baseline bank order");
            check(clock-board_start==pairs*152+(pc==0x1005?8:0),"baseline bank entry phase");
         }
         if(drawing&&pc>=0x1800&&pc!=bridge&&pc!=bridge+1&&pc!=bridge+3) {
            check(clock-board_start==192*76,"baseline drawing budget");
            check(pairs==96&&resets==768&&modes==192&&graphics==384&&moves==(motion?48u:0u),"baseline strobe counts");
            drawing=false;++boards;
         }
         writes.clear();auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);clock+=cycles-before;
         for(auto w:writes) {
            if(drawing) {
               auto t=clock-board_start;auto line=(t-1)/76;auto c=t%76;bool odd=line%2;
               unsigned bank=unsigned(line/12),late=motion?68:65+bank%8;
               bool moved=motion&&bank>=8;
               if(w.first==16||w.first==17) {
                  bool ok=w.first==16?(odd?(c==36||c==62):(c==30||c==late)):
                     (odd?(c==24||c==46||c==73):c==41);
                  check(ok,"baseline RESP schedule");++resets;
               }
               if(w.first==4){check(c==(odd?31u:60u)&&w.second==(odd||(!motion&&bank>=8)?4:6),"baseline NUSIZ phase/value");++modes;}
               if(w.first==27||w.first==28){
                  check(c==(odd?(w.first==27?5u:10u)+(moved?3u:0u):(w.first==27?13u:18u)),"baseline graphics timing");
                  check(w.second==(line%12<4?0:pattern),"baseline graphics/settling pattern");++graphics;
               }
               if(w.first==17&&odd&&c==73)++pairs;
               if(w.first==13||w.first==14||w.first==15)check(false,"baseline playfield changed inside bands");
               if(w.first==42){check(moved&&odd&&c==3,"baseline HMOVE phase");++moves;}
            }
            if(w.first==2)clock+=(76-clock%76)%76;
            if(w.first==32)hmp0=w.second;
            if(w.first==33)hmp1=w.second;
            if(w.first==43){hmp0=0;hmp1=0;}
            if(w.first==0){bool next=w.second&2;if(next&&!sync){++frames;if(boards>1){if(cpu_frame_period)check(clock-last_start==cpu_frame_period,"baseline CPU frame stability");cpu_frame_period=clock-last_start;}last_start=clock;}sync=next;}
            if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};timer=true;timer_start=clock;loaded=w.second;divisor=d[w.first-0x294];}
         }
      }
      check(boards==7,"baseline seven-board coverage");
      // The reused Machine has an instruction-granular RIOT timer, not a
      // native TIA/RIOT model. Verify exact drawing cycles here; absolute
      // 262-line frame timing is checked independently in Stella's stream.
      check(cpu_frame_period!=0,"baseline CPU frame coverage");
      std::puts("baseline label CPU ok");
   }
};
int main(int argc,char**argv){if(argc<3||argc>4)return 2;BaselineProbe m;m.verify(argv[1],unsigned(std::atoi(argv[2])),argc==4&&std::atoi(argv[3])!=0);}
