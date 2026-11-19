// Independent 6507 timing check for the three-to-two-copy positioning probe.
#define VCSC_CHESS_MACHINE_ONLY
#include "../../test/vcs_chess.cpp"
struct ProbeMachine : Machine {
   void verify(const char* path,unsigned change,unsigned reuse,unsigned mode,unsigned second) {
      active=this;std::ifstream f(path,std::ios::binary);
      f.read(reinterpret_cast<char*>(rom.data()),4096);check(f.gcount()==4096,"probe ROM size");
      for(unsigned i=0;i<2048;++i)rom[6144+i]=rom[2048+i];
      unsigned entry=0;
      for(unsigned p=0;p+10<4096;++p) {
         if(rom[p]==0x85&&(rom[p+1]&63)==2&&rom[p+2]==0xa9&&rom[p+3]!=0&&
            rom[p+4]==0x85&&(rom[p+5]&63)==27&&rom[p+6]==0xa9&&rom[p+7]==0&&
            rom[p+8]==0x85&&(rom[p+9]&63)==28){check(!entry,"ambiguous probe entry");entry=0x1000+p+2;}
      }
      check(entry!=0,"missing probe entry");
      unsigned pairs=0,resp=0,nusiz=0;uint64_t start=0,previous=0;
      mos6502 cpu(rd,wr,tick);cpu.Reset();uint64_t cycles=0;
      for(unsigned n=0;n<2000000&&frames<8;++n) {
         if((cpu.GetPC()&8191)==entry) {
            if(pairs%96==0)start=clock;else check(clock-previous==152,"probe pair period");
            previous=clock;++pairs;
         }
         writes.clear();auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);clock+=cycles-before;
         for(auto w:writes) {
            if(pairs&&clock>=start&&clock-start<192*76) {
               auto t=clock-start,line=(t-1)/76,c=t%76;bool odd=line%2;
               if(w.first==16){check(c==25||(!odd&&c==reuse),"probe RESP0 timing");++resp;}
               if(w.first==17){check(c==41||(!odd&&c==73),"probe RESP1 timing");++resp;}
               if(w.first==4){
                  check(odd?(c==15&&w.second==6):
                     ((c==change&&w.second==mode)||(second&&c==second&&w.second==2)),"probe NUSIZ0 timing / value");++nusiz;
               }
               if(w.first==42)check(false,"probe unexpected HMOVE");
            }
            if(w.first==2)clock+=(76-clock%76)%76;
            if(w.first==0){bool next=w.second&2;if(next&&!sync){++frames;if(frames>2){if(cpu_frame_period)check(clock-last_start==cpu_frame_period,"probe CPU frame stability");cpu_frame_period=clock-last_start;}last_start=clock;}sync=next;}
            if(w.first>=0x294&&w.first<=0x297){const unsigned d[]={1,8,64,1024};timer=true;timer_start=clock;loaded=w.second;divisor=d[w.first-0x294];}
         }
      }
      check(frames==8&&pairs==7*96,"probe frame / pair count");
      check(resp==7*96*6,"probe reset count");
      check(nusiz==7*96*(second?3:2),"probe NUSIZ count");
      std::puts("switch probe CPU ok");
   }
};
int main(int argc,char**argv){if(argc!=6)return 2;ProbeMachine m;m.verify(argv[1],unsigned(std::atoi(argv[2])),unsigned(std::atoi(argv[3])),unsigned(std::atoi(argv[4])),unsigned(std::atoi(argv[5])));}
