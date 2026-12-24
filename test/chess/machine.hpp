// Independent 6507/3E bus and scanline oracle; pixel evidence is separate.
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>
#include "mos6502.h"
#include "ram_layout.hpp"
#ifndef VCSC_CHESS_ROM_BYTES
#define VCSC_CHESS_ROM_BYTES 8192
#endif
struct Machine {
   // Nearest Stella 7.0 standard NTSC color to RGB #2040ff.
   static constexpr uint8_t progress_blue = 0x86;
   static Machine* active;
   std::array<uint8_t,VCSC_CHESS_ROM_BYTES> rom{};
   std::array<std::array<uint8_t,1024>,32> ram{};
    std::array<uint8_t,128> riot{};
    unsigned board_offset=128;
    void set_board_address(unsigned address) {
       check(address>=128&&address+32<=256,"board fits RIOT RAM");
       board_offset=address-128;
    }
    uint8_t* board_data() {
       check(board_offset+32<=riot.size(),"board symbol configured");
       return riot.data()+board_offset;
    }
   std::vector<std::pair<unsigned,uint8_t>> writes;
    unsigned bank=0,ram_bank=0,frames=0;
    uint8_t console_switches=255;
    uint8_t joystick=255,fire_button=255;
   bool ram_on=false,sync=false,timer=false;
   uint64_t clock=0,timer_start=0,last_start=0;
   unsigned loaded=0,divisor=64;
   unsigned ranks=0,boards=0,color_writes=0,resets=0,field_rows=0;
   unsigned bridge=0,fixture=0;
   uint64_t board_start=0;
    uint64_t cpu_frame_period=0;
    bool drawing=false;
     bool protect_gameplay_board=false;
     bool protect_render_code=false;
    unsigned splash_loop=0,bitmap_rows=0,bitmap_writes=0;
     uint64_t bitmap_start=0;
     unsigned loading_loop=0,loading_rows=0,loading_writes=0;
     uint64_t loading_start=0;
   static void check(bool ok,const char* message) {if(!ok){std::fprintf(stderr,"chess: %s\n",message);std::exit(1);}}
   static uint8_t rd(uint16_t a){return active->read(a);}
   static void wr(uint16_t a,uint8_t v){active->write(a,v);}
   static void tick(mos6502*){}
   uint8_t read(unsigned a) {
      a&=8191;
      if(a>=0x1800) return rom[rom.size()-2048+a-0x1800];
       if(a>=0x1000) {
         if(ram_on) {check(a<0x1400,"read from cartridge RAM write port");return ram[ram_bank][a-0x1000];}
         return rom[bank*2048+a-0x1000];
      }
       if((a&0x280)==0x280) {
          if(a==0x282)return console_switches;
          if(a==0x280)return joystick;
         if((a&7)==4||(a&7)==5) {
            uint64_t elapsed=timer?(clock-timer_start)/divisor:0;
            if((a&7)==5) return elapsed>loaded?128:0;
            return elapsed<=loaded?uint8_t(loaded-elapsed):uint8_t(255-((clock-timer_start-(loaded+1)*divisor)&255));
         }
         return 255;
      }
      if(a&0x80) return riot[a&127];
      if((a&63)==60)return fire_button;
      return 0;
   }
   void write(unsigned a,uint8_t v) {
      a&=8191;
       if(a>=0x1000) {
          check(!drawing,"visible cartridge RAM mutation");
          if(ram_on&&a>=0x1400&&a<0x1800){
             const unsigned at=a-0x1400;
             if(VCSC_CHESS_ROM_BYTES==16384){
                check(render_storage(ram_bank,at)||work_storage(ram_bank,at),"RAM writes stay within the packed allocation map");
                if(protect_render_code)check(work_storage(ram_bank,at),"search/cache never overwrites shared raster code");
             }
             ram[ram_bank][at]=v;
          }
          return;
       }
       if((a&0x3f)==0x3e&&!(a&0x80)) {
           if(VCSC_CHESS_ROM_BYTES==16384)check((v&63)<10,"production uses only ten cartridge RAM banks");
          ram_bank=v&31;ram_on=true;writes.emplace_back(0x3e,v);return;
       }
      if((a&0x3f)==0x3f&&!(a&0x80)) {bank=v%(rom.size()/2048-1);ram_on=false;return;}
      if((a&0x280)==0x280) {writes.emplace_back(a,v);return;}
       if(a&0x80) {check(!protect_gameplay_board||(board_offset+32<=riot.size()&&((a&127)<board_offset||(a&127)>=board_offset+32)),"search wrote the gameplay board");riot[a&127]=v;return;}
      writes.emplace_back(a&63,v);
   }
    void run(const char* path) {
       active=this;std::ifstream f(path,std::ios::binary);f.read(reinterpret_cast<char*>(rom.data()),rom.size());
       if(f.gcount()!=8192)std::exit(2);
       // Discover the six-cycle fixed-ROM bridge from its actual opcodes,
       // independently of source labels, map files, and generated offsets.
       for(unsigned p=6144;p+5<=rom.size();++p) {
          if(rom[p]==0x85&&rom[p+1]==0x3e&&rom[p+2]==0x4c&&rom[p+3]==4&&rom[p+4]==0x10) {
             check(!bridge,"ambiguous bank bridge");bridge=0x1800+p-6144;
          }
       }
       check(bridge!=0,"missing bank bridge");
       // Locate the live six-strip pipeline from its instruction sequence,
       // without trusting generated table addresses or linker symbols.
        for(unsigned p=2048;p+48<4096;++p) {
          if(rom[p]==0x85&&rom[p+1]==0x42&&rom[p+2]==0xb9&&
             rom[p+5]==0x85&&rom[p+6]==0x5b&&rom[p+7]==0xb9&&
             rom[p+10]==0x85&&rom[p+11]==0x5c&&rom[p+12]==0xb9&&
              rom[p+15]==0x85&&rom[p+16]==0x5b&&rom[p+44]==0xc0) {
              if(rom[p+45]==96){check(!splash_loop,"ambiguous bitmap pipeline");splash_loop=0x1000+p-2048+2;}
              if(rom[p+45]==101){check(!loading_loop,"ambiguous loading pipeline");loading_loop=0x1000+p-2048+2;}
          }
       }
        check(splash_loop!=0,"missing six-strip bitmap pipeline");
        check(loading_loop!=0,"missing loading caption pipeline");
      mos6502 cpu(rd,wr,tick);cpu.Reset();uint64_t cycles=0;
       for(unsigned n=0;n<12000000&&boards<7;++n) {
           unsigned pc=cpu.GetPC()&8191;
           if(!ram_on&&bank==1&&pc==splash_loop) {
              if(bitmap_rows%96)check(clock-bitmap_start==76,"bitmap row period");
               bitmap_start=clock;++bitmap_rows;
            }
            if(!ram_on&&bank==1&&pc==loading_loop) {
               if(loading_rows%5)check(clock-loading_start==76,"loading row period");
               loading_start=clock;++loading_rows;
            }
          if(ram_on&&(pc==0x1000||(drawing&&pc==0x1004&&ram_bank!=ranks-1))) {
             if(!drawing){drawing=true;ranks=0;color_writes=0;resets=0;field_rows=0;board_start=clock;}
             check(ram_bank==ranks,"rank bank order");
             check(clock-board_start==ranks*12*76+(ranks?6:0),"half-rank bridge / scanline budget");
             ++ranks;
          }
          if(drawing&&pc>=0x1800&&pc!=bridge&&pc!=bridge+2) {
             check(ranks==16&&clock-board_start==192*76,"board scanline budget");
             check(color_writes==768,"per-piece palette update count");
             check(resets==768,"player-reset count");
             check(field_rows==8,"rank PF2 update count");
            drawing=false;++boards;
         }
         writes.clear();auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);clock+=cycles-before;
          for(auto w:writes) {
             if(bitmap_rows&&!drawing&&clock-bitmap_start<76&&(w.first==27||w.first==28)) {
                auto c=clock-bitmap_start;
                check(w.first==27?(c==7||c==21||c==47||c==53):(c==14||c==44||c==50),
                   "six-strip graphics pipeline timing");
                 ++bitmap_writes;
              }
              if(loading_rows&&!drawing&&clock-loading_start<76&&(w.first==27||w.first==28)) {
                 auto c=clock-loading_start;
                 check(w.first==27?(c==7||c==21||c==47||c==53):(c==14||c==44||c==50),
                    "loading graphics pipeline timing");++loading_writes;
              }
            if(drawing&&(w.first==6||w.first==7)) {
               auto t=clock-board_start;auto line=(t-1)/76;auto c=t%76;
               auto player=w.first-6;
               auto first=line%2?(player?39u:27u):(player?36u:24u);
               auto last=line%2?(player?57u:54u):(player?60u:52u);
               check(c==first||c==last,"per-piece palette write timing");
               unsigned file=(line%2?1:0)+2*player+(c==last?4:0);
               auto rank=line/24;
               bool blue=rank>=6||(rank==3&&file==3);
               if(fixture)blue=(((rank+(fixture==2?8:0))>>(file/2))&1)^(file%2);
                unsigned expected=!fixture&&rank==3&&file==3?0xc3:(blue?0x88:0x46);
                check(w.second==expected,"per-square side / cursor color");
               ++color_writes;
            }
            if(drawing&&w.first==15) {
               auto t=clock-board_start;auto line=(t-1)/76;auto c=t%76;
               check(line%24==0&&c==21,"PF2 first-blank-row write cycle");
               check(w.second==((line/24)%2?0xc3:0x3c),"rank PF2 checker mask");
               ++field_rows;
            }
            if(drawing&&w.first==14) {
               auto t=clock-board_start;auto line=(t-1)/76;auto c=t%76;
               check(c==(line%2?10:16)||c==(line%2?43:44),"PF1 edge-mask write cycle");
            }
            if(drawing&&w.first==13) {
               auto t=clock-board_start;auto line=(t-1)/76;auto c=t%76;
               check(c==(line%2?5:11)||c==(line%2?70:65),"PF0 edge-mask write cycle");
            }
            if(drawing&&(w.first==16||w.first==17)) {
               auto t=clock-board_start;auto line=(t-1)/76;auto c=t%76;
               bool ok=w.first==16?(line%2?(c==36||c==62):(c==30||c==68)):
                  (line%2?(c==24||c==46||c==73):c==41);
               check(ok,"RESP copy-reuse / wrap timing");++resets;
            }
            if(drawing&&w.first==42)check(false,"unexpected HMOVE during drawing");
             // A write completing at cycle zero already reached the next
             // scanline; do not invent another full line of WSYNC stall.
             if(w.first==2) clock+=(76-clock%76)%76;
            if(w.first==0) {
               bool next=w.second&2;
               if(next&&!sync) {
                  ++frames;
                   // Native frame-length proof is separate, in Stella.
                    if(boards>1) {
                      if(cpu_frame_period)check(clock-last_start==cpu_frame_period,"CPU frame stability");
                      cpu_frame_period=clock-last_start;
                    }
                  last_start=clock;
               }
               sync=next;
            }
            if(w.first>=0x294&&w.first<=0x297) {const unsigned d[]={1,8,64,1024};timer=true;timer_start=clock;loaded=w.second;divisor=d[w.first-0x294];}
         }
      }
       check(frames>=8&&boards==7,"frame deadline / rendered boards");
       check(frames-boards>=60,"missing synchronized startup");
       check(bitmap_rows>=96*60&&bitmap_rows%96==0&&bitmap_writes==bitmap_rows*7,
           "bitmap row / latch-write count");
        check(loading_rows==bitmap_rows/96*5&&loading_writes==loading_rows*7,
           "loading row / latch-write count");
      std::printf("chess CPU ok\n");
   }
};
Machine* Machine::active=nullptr;
