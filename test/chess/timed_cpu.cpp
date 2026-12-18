// CC0-1.0. Independent cartridge CPU witness for turn budgets and iterative search.
#define VCSC_CHESS_ROM_BYTES 16384
#include "machine.hpp"
#include <algorithm>
#include <map>
#include <regex>
#include <string>
#include "rules_oracle.hpp"
#include "search_oracle.hpp"
int main(int argc,char**argv){
    if(argc!=3)return 2;
    Machine m;Machine::active=&m;std::ifstream rom(argv[1],std::ios::binary);
    rom.read(reinterpret_cast<char*>(m.rom.data()),m.rom.size());Machine::check(rom.gcount()==16384,"ROM size");
    std::map<std::string,unsigned> sy;std::ifstream map(argv[2]);std::string line;std::smatch match;
    const std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");
    while(std::getline(map,line))if(std::regex_search(line,match,symbol))sy[match[2]]=std::stoul(match[1],nullptr,16);
    sy["ai_stop"]=sy.at("ui_dirty_next");
    auto state=[&](const char*n)->uint8_t&{return m.riot.at(sy.at(n)-128);};
    m.set_board_address(sy.at("board"));
    mos6502 cpu(Machine::rd,Machine::wr,Machine::tick);uint64_t cycles=0;
    auto call=[&](const char*n,unsigned bank,unsigned *min_sp=nullptr,std::vector<unsigned>* root_writes=nullptr){
        m.ram_on=false;m.bank=bank;m.drawing=false;m.riot[127]=0x17;m.riot[126]=0xff;cpu.SetS(0xfd);cpu.SetPC(uint16_t(sy.at(n)));
        if(min_sp)*min_sp=cpu.GetS();
        std::array<uint8_t,34> root_bytes{};
        if(root_writes)std::copy_n(m.ram[9].begin(),root_bytes.size(),root_bytes.begin());
        m.timer=true;m.timer_start=m.clock;m.loaded=63;m.divisor=64;const auto start=cycles;
        for(unsigned i=0;cpu.GetPC()!=0x1800;++i){
            Machine::check(i<5000,"bounded timed-search slice");m.writes.clear();
            const auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;
            if(min_sp)*min_sp=std::min(*min_sp,unsigned(cpu.GetS()));
            if(root_writes)for(unsigned at=0;at<root_bytes.size();++at)if(root_bytes[at]!=m.ram[9][at]){
                root_writes->push_back(at);root_bytes[at]=m.ram[9][at];
            }
        }
        Machine::check(cycles-start<4100,"timed-search slice fits VBLANK");
    };
    const auto before_row_reader=m.riot;
    for(unsigned half=0;half<2;++half)for(unsigned row=0;row<256;++row)
    for(unsigned chunk=0;chunk<256;++chunk){
        const unsigned tile=sy.at("ui_pixels")-128;
        const unsigned row_base=2*2048+sy.at("ir_row")-0x1000;
        state("rank")=uint8_t(half|4);state("offset")=uint8_t(chunk);
        m.riot.at(sy.at("offset")-127)=uint8_t(row);
        auto expected=m.riot;
        expected[126]=0xff;expected[127]=0x17;
        const bool skip_padding=!half&&!row;
        for(unsigned i=0;i<8;++i)expected[tile+i]=m.rom.at(row_base+uint8_t(chunk+i+skip_padding));
        expected[sy.at("cell")-128]=uint8_t(row);
        expected[sy.at("value")-128]=uint8_t(half&&row==4?115:skip_padding||(half&&row>=2)?113:114);
        unsigned patch_count=8;
        if(chunk==112){
            patch_count=2;
            if(skip_padding) patch_count=1;
            if(half&&row>=2){
                patch_count=row==4?3:1;
                expected[tile]=uint8_t(row==4?0x4c:0x48);
                if(row==4){
                    expected[tile+1]=uint8_t(sy.at("ir_next"));
                    expected[tile+2]=uint8_t(sy.at("ir_next")>>8);
                }
            }
        }
        expected[sy.at("source")-128]=uint8_t(patch_count);
        unsigned min_sp=0;
        const auto start=cycles;
        call("ir_copy_read",2,&min_sp);
        Machine::check(m.riot==expected,"rank reader preserves source wrap, row length, patch bytes and other RIOT state");
        Machine::check(min_sp==0xfd&&cpu.GetS()==0xff&&m.bank==2&&!m.ram_on,
                       "rank reader preserves its mapper and return frame");
        Machine::check(cycles-start<=254,"rank reader fits its copy-slice cycle budget");
    }
    m.riot=before_row_reader;
    const auto before_mobility_riot=m.riot;
    const auto before_mobility_work=m.ram[9];
    constexpr std::array<unsigned,3> mobility_cycle_limits{{41,308,322}};
    for(unsigned mode=0;mode<3;++mode)for(unsigned sample=0;sample<256;++sample){
        constexpr unsigned cache=384,buffers=448,squares=464,phase=466;
        const unsigned native_buffers=sy.at("ui_colors")-128;
        for(unsigned i=0;i<m.ram[9].size();++i)m.ram[9][i]=uint8_t(sample+i*17);
        for(unsigned i=0;i<16;++i)m.riot.at(native_buffers+i)=uint8_t(231+sample+i*31);
        state("ui_cursor")=uint8_t(mode==0?64:sample==64?0:sample);
        state("ui_selected")=uint8_t(sample&63);
        state("ui_valid")=uint8_t(sample^0x5a);
        state("ui_reset")=uint8_t((sample&0xbf)|(mode==2?64:0));
        auto expected_work=m.ram[9];
        auto expected_riot=m.riot;
        expected_riot[126]=0xff;expected_riot[127]=0x17;
        const unsigned old_cursor=state("ui_cursor"),old_selected=state("ui_selected"),old_phase=state("ui_valid");
        if(mode==0){
            expected_work[cache+old_selected]=uint8_t(old_phase);
        } else {
            for(unsigned i=0;i<16;++i){
                if(mode==2)expected_work[buffers+i]=m.riot.at(native_buffers+i);
                else expected_riot.at(native_buffers+i)=m.ram[9][buffers+i];
            }
            for(const auto& field:std::array<std::pair<const char*,unsigned>,3>{{
                  {"ui_cursor",squares},{"ui_selected",squares+1},{"ui_valid",phase}}}){
                expected_work[field.second]=state(field.first);
                expected_riot.at(sy.at(field.first)-128)=m.ram[9][field.second];
            }
        }
        cpu.SetP(0x61);cpu.SetX(229);cpu.SetY(97);m.protect_gameplay_board=true;
        unsigned min_sp=0;
        const auto start=cycles;
        call("ui_mobility_swap",0,&min_sp);
        m.protect_gameplay_board=false;
        Machine::check(m.riot==expected_riot&&m.ram[9]==expected_work,
                       "mobility transfer only changes the intended buffers, context, or cache byte");
        Machine::check(cpu.GetA()==0&&cpu.GetX()==(mode==0?old_selected:255)&&cpu.GetY()==(mode==0?97:old_phase)&&
                       (cpu.GetP()&0xc3)==(2u|(old_cursor>=64?1u:0u)|(mode==1?0u:64u)),
                       "mobility transfer preserves its register and flag handoff");
        Machine::check(min_sp==0xfd&&cpu.GetS()==0xff&&m.ram_bank==9&&!m.ram_on&&m.bank==0,
                       "mobility transfer keeps its mapper and return frame");
        Machine::check(cycles-start<=mobility_cycle_limits[mode],"mobility transfer keeps the preceding path budget");
    }
    m.riot=before_mobility_riot;
    m.ram[9]=before_mobility_work;
    for(unsigned sample=0;sample<256;++sample){
        std::array<uint8_t,32> position{};
        for(unsigned i=0;i<position.size();++i)position[i]=uint8_t(sample+17*i);
        std::copy(position.begin(),position.end(),m.board_data());
        for(unsigned i=0;i<position.size();++i)m.ram[9][i]=uint8_t(~position[i]);
        state("ui_joy")=uint8_t(sample);state("ui_ep")=uint8_t(~sample);
        m.ram[9][32]=uint8_t(~sample);m.ram[9][33]=uint8_t(sample);
        const auto saved=m.ram[9];
        cpu.SetY(93);m.protect_gameplay_board=true;
        unsigned min_sp=0;
        std::vector<unsigned> writes;
        call("ai_root_save",4,&min_sp,&writes);
        m.protect_gameplay_board=false;
        Machine::check(std::equal(position.begin(),position.end(),m.ram[9].begin())&&
                       m.ram[9][32]==sample&&m.ram[9][33]==uint8_t(~sample),"root save copies every byte of the board and history");
        Machine::check(std::equal(saved.begin()+34,saved.end(),m.ram[9].begin()+34),"root save leaves the remainder of work RAM alone");
        Machine::check(writes.size()==34,"root save visits all 34 destination bytes");
        for(unsigned i=0;i<32;++i)Machine::check(writes[i]==31-i,"root save copies the board in descending order");
        Machine::check(writes[32]==32&&writes[33]==33,"root save copies history after the board");
        Machine::check(min_sp==0xfd&&!m.ram_on&&m.bank==4&&cpu.GetX()==255&&cpu.GetY()==93,
                       "root save preserves its stack, mapper and register contract");
    }
    for(unsigned byte=0;byte<256;++byte){
        m.ram[9][32]=uint8_t(byte);m.ram[9][33]=uint8_t(~byte);
        unsigned min_sp=0;
        call("ai_history_restore",4,&min_sp);
        Machine::check(state("ui_joy")==byte&&state("ui_ep")==uint8_t(~byte)&&!m.ram_on&&m.bank==4,
                       "root history restore reads both bytes and restores ROM 4");
        Machine::check(min_sp==0xfd&&cpu.GetS()==0xff,"root history restore uses only the original return address");
    }
    // Test byte arithmetic across its full input domain without dereferencing
    // addresses outside the seven live search slots.
    for(unsigned ply=0;ply<256;++ply)for(unsigned carry:{0u,1u}){
        state("ai_ply")=uint8_t(ply);
        cpu.SetX(42);cpu.SetY(35);cpu.SetP(uint8_t(0x20|carry));
        call("ai_map_context",4);
        const auto scratch=sy.at("startup_scratch")-128;
        const unsigned address=m.riot.at(scratch+1)|(unsigned(m.riot.at(scratch+2))<<8);
        Machine::check(m.ram_on&&m.ram_bank==9&&address==0x1000+64*ply,
                       "node mapper selects the work bank and computes the 64-byte slot address");
        Machine::check(cpu.GetX()==42&&cpu.GetY()==35&&(cpu.GetP()&1)==((ply>>2)&1),
                       "node mapper leaves both index registers alone and preserves its carry behavior");
    }
    for(unsigned ply=0;ply<6;++ply)for(unsigned sample=0;sample<256;++sample){
        const unsigned parent=64*ply,child=parent+64;
        for(unsigned i=0;i<34;++i){
            m.ram[9][parent+i]=uint8_t(sample+17*i);
            m.ram[9][child+i]=uint8_t(~(sample+17*i));
        }
        auto expected=m.ram[9];
        std::copy_n(expected.begin()+parent,34,expected.begin()+child);
        state("ai_ply")=uint8_t(ply);
        cpu.SetX(73);cpu.SetP(0x20);m.protect_gameplay_board=true;
        unsigned min_sp=0;
        const auto start=cycles;
        call("ai_child_begin",4,&min_sp);
        m.protect_gameplay_board=false;
        Machine::check(m.ram[9]==expected&&state("ai_ply")==ply+1,
                       "child begin copies board and history to the next slot only");
        Machine::check(cpu.GetX()==73&&cpu.GetY()==255&&cpu.GetA()==4&&!m.ram_on&&m.bank==4,
                       "child begin preserves its register and mapper contract");
        Machine::check(min_sp==0xfb&&cpu.GetS()==0xff&&cycles-start==631,
                       "child begin preserves the return frame and cycle count");
    }
    for(unsigned ply=0;ply<=6;++ply)for(unsigned sample=0;sample<256;++sample){
        const unsigned history=64*ply+32;
        m.ram[9][32]=0x36;m.ram[9][33]=0xc9;
        m.ram[9][history]=uint8_t(~sample);m.ram[9][history+1]=uint8_t(sample);
        auto expected=m.ram[9];
        expected[history]=uint8_t(sample);expected[history+1]=uint8_t(~sample);
        state("ui_joy")=uint8_t(sample);state("ui_ep")=uint8_t(~sample);
        state("ai_ply")=uint8_t(ply);
        cpu.SetX(61);cpu.SetP(0x20);m.protect_gameplay_board=true;
        unsigned min_sp=0;
        const auto start=cycles;
        call("ai_history_save",4,&min_sp);
        m.protect_gameplay_board=false;
        Machine::check(m.ram[9]==expected&&state("ai_ply")==ply,"save writes only the chosen slot's history");
        Machine::check(state("ui_joy")==expected[32]&&state("ui_ep")==expected[33]&&m.bank==4&&!m.ram_on,
                       "save restores the root history and ROM 4");
        Machine::check(min_sp==0xfb&&cpu.GetS()==0xff&&cpu.GetX()==61&&cpu.GetY()==33&&cpu.GetA()==4&&cycles-start==133,
                       "history save preserves its stack, register and cycle contract");
    }
    const unsigned context_fields[]={sy.at("ui_selected"),sy.at("ui_cursor"),sy.at("ui_pending"),sy.at("ui_promotion"),
        sy.at("offset"),sy.at("offset")+1,sy.at("operand"),sy.at("operand")+1,
        sy.at("write_port"),sy.at("write_port")+1,sy.at("ui_hover"),sy.at("ui_glyph")};
    for(unsigned ply=0;ply<=6;++ply)for(unsigned sample=0;sample<256;++sample){
        const unsigned frame=64*ply+34;
        auto expected=m.ram[9];
        for(unsigned i=0;i<12;++i){
            const uint8_t byte=uint8_t(sample+17*i);
            m.riot.at(context_fields[i]-128)=byte;
            m.ram[9][frame+i]=uint8_t(~byte);expected[frame+i]=byte;
        }
        state("ai_ply")=uint8_t(ply);
        cpu.SetP(0x20);m.protect_gameplay_board=true;
        unsigned min_sp=0;
        const auto start=cycles;
        call("ai_context_save",4,&min_sp);
        m.protect_gameplay_board=false;
        Machine::check(m.ram[9]==expected&&state("ai_ply")==ply,"context save writes exactly the chosen slot's 12 fields");
        for(unsigned i=0;i<12;++i)Machine::check(m.riot.at(context_fields[i]-128)==expected[frame+i],"context save only reads the frame fields");
        Machine::check(min_sp==0xfb&&cpu.GetS()==0xff&&cpu.GetX()==context_fields[0]&&cpu.GetY()==255&&cpu.GetA()==4&&
                       m.bank==4&&!m.ram_on&&cycles-start==312,"context save preserves its mapper, stack, registers and cycles");
        for(unsigned i=0;i<12;++i)m.riot.at(context_fields[i]-128)=uint8_t(~expected[frame+i]);
        const auto load_start=cycles;
        m.protect_gameplay_board=true;
        call("ai_context_load",4,&min_sp);
        m.protect_gameplay_board=false;
        Machine::check(m.ram[9]==expected&&state("ai_ply")==ply,"context load never writes cartridge RAM or advances the slot");
        for(unsigned i=0;i<12;++i)Machine::check(m.riot.at(context_fields[i]-128)==expected[frame+i],"context load restores all frame fields");
        Machine::check(min_sp==0xfb&&cpu.GetS()==0xff&&cpu.GetX()==context_fields[0]&&cpu.GetY()==255&&cpu.GetA()==4&&
                       m.bank==4&&!m.ram_on&&cycles-load_start==290,"context load preserves its mapper, stack, registers and cycles");
    }
    for(unsigned selector:{4u,5u})for(unsigned square=0;square<64;++square)for(unsigned packed=0;packed<256;++packed){
        const unsigned ply=(square+packed)%7;
        const unsigned address=64*ply+(square>>1);
        state("ai_ply")=uint8_t(ply);state("ui_square")=uint8_t(square);
        m.ram[9][address]=uint8_t(packed);
        cpu.SetX(91);cpu.SetY(uint8_t(selector));cpu.SetP(0x61);
        unsigned min_sp=0;
        const auto start=cycles;
        call("ai_read_piece",selector,&min_sp);
        const unsigned piece=(packed>>((square&1)*4))&15;
        const unsigned flags=(piece==0?2u:0u)|((square&1)?(packed>>3)&1:0u);
        Machine::check(state("ui_piece")==piece&&m.riot.at(sy.at("ui_pixels")+3-128)==piece&&
                       m.ram[9][address]==packed,"piece reader extracts the selected nibble without changing the board");
        Machine::check(cpu.GetA()==piece&&cpu.GetX()==91&&cpu.GetY()==selector&&(cpu.GetP()&0xc3)==flags&&
                       m.bank==selector&&!m.ram_on,"piece reader preserves its mapper, registers and flags");
        Machine::check(min_sp==0xfd&&cpu.GetS()==0xff&&cycles-start==((square&1)?78u:71u),
                       "piece reader preserves branch cycles and its original return address");
    }
    for(unsigned square=0;square<64;++square)for(unsigned packed=0;packed<256;++packed){
        const unsigned ply=(square+packed)%7;
        const unsigned address=64*ply+(square>>1);
        state("ai_ply")=uint8_t(ply);state("ui_square")=uint8_t(square);
        m.ram[9][address]=uint8_t(packed);
        cpu.SetX(92);cpu.SetY(91);cpu.SetP(0xe3);
        unsigned min_sp=0;
        const auto start=cycles;
        call("ai_read_byte",5,&min_sp);
        Machine::check(cpu.GetA()==packed&&cpu.GetX()==92&&cpu.GetY()==5&&(cpu.GetP()&0xc3)==(square&1)&&
                       m.bank==5&&!m.ram_on&&m.ram[9][address]==packed,"packed byte reader preserves its registers, flags and mapper");
        Machine::check(min_sp==0xfd&&cpu.GetS()==0xff&&cycles-start==60,"packed byte reader preserves its timing and return frame");
    }
    for(unsigned square=0;square<64;++square)for(unsigned packed=0;packed<256;++packed){
        const unsigned ply=(square+packed)%7;
        const unsigned address=64*ply+(square>>1),scratch=sy.at("startup_scratch")-128;
        state("ai_ply")=uint8_t(ply);state("ui_square")=uint8_t(square);
        m.riot.at(scratch+4)=uint8_t(packed);m.ram[9][address]=uint8_t(~packed);
        auto expected=m.ram[9];expected[address]=uint8_t(packed);
        cpu.SetX(92);cpu.SetY(91);cpu.SetP(0xe3);m.protect_gameplay_board=true;
        unsigned min_sp=0;
        const auto start=cycles;
        call("ai_write_byte",5,&min_sp);
        m.protect_gameplay_board=false;
        Machine::check(m.ram[9]==expected,"packed byte writer touches only the selected slot byte");
        Machine::check(cpu.GetA()==5&&cpu.GetX()==92&&cpu.GetY()==square/2&&(cpu.GetP()&0xc3)==(square&1)&&
                       m.bank==5&&!m.ram_on,"packed byte writer preserves its registers, flags and mapper");
        Machine::check(min_sp==0xfd&&cpu.GetS()==0xff&&cycles-start==74,"packed byte writer preserves its timing and return frame");
    }
    const auto before_rules_search_reset=state("ui_reset");
    for(bool dispatch:{false,true})for(unsigned square=0;square<64;++square)for(unsigned packed=0;packed<256;++packed){
        const unsigned ply=(square+packed)%7,pixels=sy.at("ui_pixels")-128;
        const unsigned address=64*ply+(square>>1),piece=(packed>>((square&1)*4))&15;
        state("ai_ply")=uint8_t(ply);state("ui_square")=255;state("ui_reset")=128;
        m.riot.at(pixels+2)=uint8_t(square);m.riot.at(pixels+3)=255;
        m.ram[9][address]=uint8_t(packed);
        cpu.SetX(91);cpu.SetY(0);cpu.SetP(0x61);m.protect_gameplay_board=true;
        unsigned min_sp=0;
        const auto start=cycles;
        call(dispatch?"ui_rules_physical":"ui_rules_search_read",6,&min_sp);
        m.protect_gameplay_board=false;
        const unsigned flags=(piece==0?2u:0u)|((square&1)?(packed>>3)&1:0u);
        Machine::check(state("ui_square")==square&&state("ui_piece")==piece&&m.riot.at(pixels+3)==piece&&
                       m.ram[9][address]==packed,"rules search bridge reads the selected nibble from the search slot");
        Machine::check(cpu.GetX()==91&&cpu.GetA()==piece&&cpu.GetY()==6&&m.bank==6&&!m.ram_on&&
                       (cpu.GetP()&0xc3)==flags,"rules search bridge restores the caller ROM and register handoff");
        Machine::check(min_sp==0xfd&&cpu.GetS()==0xff&&cycles-start==((square&1)?89u:82u)+(dispatch?8u:0u),
                       "rules search bridge keeps its cycle budget and original return frame");
    }
    state("ui_reset")=before_rules_search_reset;
    // Exercise the fixed-ROM reader's complete byte/flag ABI, not just the
    // individual flag combinations reached by the search callers.
    for(unsigned index=0;index<5;++index)for(unsigned byte=0;byte<256;++byte)
    for(unsigned incoming:{0x20u,0x61u,0xe2u,0xa3u}){
        m.ram[9][467+index]=uint8_t(byte);
        cpu.SetA(uint8_t(~byte));cpu.SetX(uint8_t(index));cpu.SetY(255);cpu.SetP(uint8_t(incoming));
        call("ai_time_read",2);
        Machine::check(cpu.GetA()==byte&&cpu.GetX()==index&&cpu.GetY()==2&&m.bank==2&&!m.ram_on,
                       "timing reader returns the mapped byte and restores the caller's ROM bank");
        const unsigned flags=(incoming&0x40)|(byte&0x80)|(byte==0?2u:0u)|1u;
        Machine::check((cpu.GetP()&0xc3)==flags,"timing reader returns N/Z from A, sets carry and preserves overflow");
    }
    for(unsigned index=0;index<5;++index)for(unsigned byte=0;byte<256;++byte)
    for(unsigned incoming:{0x20u,0x61u,0xe2u,0xa3u}){
        for(unsigned i=466;i<=472;++i)m.ram[9][i]=uint8_t(~byte);
        cpu.SetA(uint8_t(byte));cpu.SetX(uint8_t(index));cpu.SetY(255);cpu.SetP(uint8_t(incoming));
        call("ai_time_write",2);
        for(unsigned i=466;i<=472;++i)
            Machine::check(m.ram[9][i]==uint8_t(i==467+index?byte:~byte),"timing writer changes only the selected control byte");
        Machine::check(cpu.GetA()==byte&&cpu.GetX()==index&&cpu.GetY()==2&&m.bank==2&&!m.ram_on,
                       "timing writer preserves the transferred byte and restores the caller's ROM bank");
        const unsigned flags=(incoming&0x40)|(byte&0x80)|(byte==0?2u:0u)|1u;
        Machine::check((cpu.GetP()&0xc3)==flags,"timing writer returns N/Z from A, sets carry and preserves overflow");
    }
    const unsigned seconds[]={0,15,30,45,165,195,720};
    auto remaining=[&](){return unsigned(m.ram[9][467])+(unsigned(m.ram[9][468])<<8);};
    for(unsigned level=0;level<=6;++level){
        state("ai_stop")=255;state("ai_depth")=6;
        state("ui_level")=uint8_t(level);state("ui_game")=4;state("flipped")=1;call("ai_time_begin",2);
        Machine::check(state("ai_stop")==0&&state("ai_depth")==1,"new turn clears the stop flag and starts at depth one");
        Machine::check(remaining()==60*seconds[level],"exact independent time table");
        // Human turns, commit and terminal handling must not consume the budget.
        for(unsigned game:{0u,5u,12u,20u,68u}){state("ui_game")=uint8_t(game);call("ai_clock",2);Machine::check(remaining()==60*seconds[level],"clock runs only during computer search");}
        state("ui_game")=4;
        for(unsigned frame=0;frame<60*seconds[level];++frame){
            Machine::check(!state("ai_stop"),"no early expiration");call("ai_clock",2);
            Machine::check(remaining()==60*seconds[level]-frame-1,"one decrement per frame, including byte borrows");
        }
        Machine::check(bool(state("ai_stop"))==bool(level),"deadline expires on the exact final frame; random level has no clock");
        call("ai_clock",2);Machine::check(remaining()==0,"expired clock saturates");
    }
    const auto before_opening_write=m.ram[9];
    const auto before_opening_glyph=state("ui_glyph");
    for(unsigned selector:{1u,5u})for(unsigned square=0;square<64;++square)
    for(unsigned color:{0u,70u,198u,255u}){
        for(unsigned i=0;i<m.ram[9].size();++i)m.ram[9][i]=uint8_t(i*17+square);
        auto expected=m.ram[9];
        const bool fill=square==63;
        if(fill)std::fill_n(expected.begin()+384,64,uint8_t(color));
        else expected[384+square]=uint8_t(color);
        state("ui_glyph")=uint8_t(selector);
        cpu.SetA(uint8_t(color));cpu.SetX(uint8_t(square));cpu.SetY(93);cpu.SetP(0x61);
        unsigned min_sp=0;
        const auto start=cycles;
        call("ui_opening_write",7,&min_sp);
        Machine::check(m.ram[9]==expected&&m.ram_bank==9&&!m.ram_on&&m.bank==selector,
                       "opening writer touches only the requested cache entries and restores the caller's ROM");
        Machine::check(cpu.GetA()==color&&cpu.GetX()==(fill?0:square)&&cpu.GetY()==selector&&
                       (cpu.GetP()&0xc3)==(fill?0x41:0x40)&&min_sp==0xfd&&cpu.GetS()==0xff,
                       "opening writer keeps the call's register and flag handoff and original return frame");
        Machine::check(cycles-start<=(fill?663u:35u),"opening writer keeps both path cycle budgets");
    }
    for(unsigned sample=0;sample<256;++sample){
        for(unsigned i=0;i<m.ram[9].size();++i)m.ram[9][i]=uint8_t(sample+17*i);
        auto expected=m.ram[9];
        for(unsigned square=48;square<56;++square)expected[384+square]=198;
        expected[384+57]=expected[384+62]=198;
        state("ui_glyph")=uint8_t(sample);
        cpu.SetP(0x61);
        unsigned min_sp=0;
        const auto start=cycles;
        call("ui_opening_green",5,&min_sp);
        Machine::check(m.ram[9]==expected&&m.ram_bank==9&&!m.ram_on&&m.bank==5&&state("ui_glyph")==5,
                       "opening green writes only the eight pawns and two knights in the cache");
        Machine::check(cpu.GetA()==198&&cpu.GetX()==62&&cpu.GetY()==5&&(cpu.GetP()&0xc3)==0x40&&
                       min_sp==0xfb&&cpu.GetS()==0xff&&cycles-start==464,
                       "opening green keeps the direct-call frame, register handoff and cycle budget");
    }
    m.ram[9]=before_opening_write;
    state("ui_glyph")=before_opening_glyph;
    const auto before_reversal_clear=m.ram[9];
    for(unsigned sample=0;sample<256;++sample){
        for(unsigned i=0;i<m.ram[9].size();++i)m.ram[9][i]=uint8_t(sample+17*i);
        auto expected=m.ram[9];
        std::fill_n(expected.begin()+46,4,uint8_t(255));
        cpu.SetY(93);cpu.SetP(0x20);
        unsigned min_sp=0;
        const auto start=cycles;
        call("ai_reversal_clear",3,&min_sp);
        Machine::check(m.ram[9]==expected&&m.bank==3&&!m.ram_on&&cpu.GetA()==3&&cpu.GetX()==255&&cpu.GetY()==93,
                       "reversal clear only wipes both history pairs and restores ROM 3");
        Machine::check(min_sp==0xfd&&cpu.GetS()==0xff&&cycles-start<=63,"reversal clear preserves its frame and cycle budget");
    }
    m.ram[9]=before_reversal_clear;
    call("ai_reversal_clear",7);
    for(unsigned i=46;i<50;++i)Machine::check(m.ram[9][i]==255,"reset clears both computer-move histories");
    const auto before_reversal_remember=m.ram[9];
    for(unsigned game=0;game<256;++game){
        m.ram[9]=before_reversal_remember;
        auto expected=m.ram[9];
        const unsigned color_offset=(game&1)*2;
        expected[46+color_offset]=uint8_t(game^165);
        expected[47+color_offset]=uint8_t(game^90);
        state("ui_game")=uint8_t(game);
        state("ui_selected")=expected[46+color_offset];state("ui_cursor")=expected[47+color_offset];
        cpu.SetY(93);cpu.SetP(0xe3);
        unsigned min_sp=0;
        const auto start=cycles;
        call("ai_reversal_remember",3,&min_sp);
        Machine::check(m.ram[9]==expected&&m.bank==3&&!m.ram_on&&cpu.GetA()==3&&cpu.GetX()==color_offset&&cpu.GetY()==93,
                       "reversal remember updates only the mover's history and restores ROM 3");
        Machine::check(min_sp==0xfd&&cpu.GetS()==0xff&&(cpu.GetP()&0xc3)==0x40&&cycles-start<=45,
                       "reversal remember preserves its flags, frame and cycle budget");
    }
    m.ram[9]=before_reversal_remember;
    for(unsigned black=0;black<2;++black){
        const unsigned from=black?6:57,to=black?21:42;
        state("ui_game")=uint8_t(black);state("ui_selected")=uint8_t(from);state("ui_cursor")=uint8_t(to);
        call("ai_reversal_remember",7);
        Machine::check(m.ram[9][46+black*2]==from&&m.ram[9][47+black*2]==to,"committed computer move retains its own color's source/destination");
        Machine::check(m.ram[9][46+(1-black)*2]==(black?57:255),"committing one color does not overwrite the other color's history");
        for(unsigned ply=0;ply<2;++ply)for(int score:{100,-1,29999,-29999}){
            state("ai_ply")=uint8_t(ply);state("ui_selected")=uint8_t(to);state("ui_cursor")=uint8_t(from);
            m.riot.at(sy.at("ui_colors")-128)=uint8_t(score);
            m.riot.at(sy.at("ui_colors")-127)=uint8_t(unsigned(score)>>8);
            call("ai_reversal_score",7);
            const int actual=int16_t(unsigned(state("ui_colors"))+(unsigned(m.riot.at(sy.at("ui_colors")-127))<<8));
            const int expected=score-(!ply&&std::abs(score)<29000?16:0);
            Machine::check(actual==expected,"reversal penalty is modest, signed, root-only and preserves mate distances");
        }
        state("ai_ply")=0;state("ui_selected")=uint8_t(to+1);state("ui_cursor")=uint8_t(from);
        state("ui_colors")=100;m.riot.at(sy.at("ui_colors")-127)=0;
        call("ai_reversal_score",7);
        Machine::check(state("ui_colors")==100&&!m.riot.at(sy.at("ui_colors")-127),"ordinary development is not charged a reversal penalty");
    }
    for(unsigned color=0;color<2;++color)for(unsigned high=0;high<256;++high)
    for(unsigned ply:{0u,1u,6u})for(unsigned matched:{0u,1u,2u}){
        const unsigned pair=46+2*color, score=sy.at("ui_colors")-128;
        state("ai_ply")=uint8_t(ply);state("ui_game")=uint8_t(color|0xa4);
        state("ui_cursor")=31;state("ui_selected")=42;
        m.ram[9][pair]=uint8_t(matched>0?31:32);
        m.ram[9][pair+1]=uint8_t(matched>1?42:43);
        m.ram[9][48-2*color]=31;m.ram[9][49-2*color]=42;
        const uint8_t low=uint8_t(high^0xa5);
        m.riot.at(score)=low;m.riot.at(score+1)=uint8_t(high);
        const auto saved=m.ram[9];
        const bool eligible=!ply&&high!=117&&high!=138;
        const unsigned before=(high<<8)+low;
        const bool penalized=eligible&&matched==2;
        const unsigned expected=(before-(penalized?16u:0u))&65535u;
        const unsigned flags=(penalized?((before>=16?1u:0u)|(((before^expected)&0x8000)?0x40u:0u)):
                              (ply?0x40u:0x41u));
        cpu.SetX(71);cpu.SetY(93);cpu.SetP(0x60);
        unsigned min_sp=0;
        const auto start=cycles;
        call("ai_reversal_score",2,&min_sp);
        Machine::check(m.ram[9]==saved&&m.riot.at(score)==uint8_t(expected)&&m.riot.at(score+1)==expected>>8,
                       "reversal score changes only a matching root non-mate score, including low-byte borrow");
        Machine::check(m.bank==2&&!m.ram_on&&cpu.GetA()==2&&cpu.GetX()==(eligible?2*color:71)&&cpu.GetY()==93&&
                       min_sp==0xfd&&cpu.GetS()==0xff,"reversal score preserves the path-specific mapper, registers and stack");
        const unsigned budget=ply?17:high==117?24:high==138?28:matched==0?55:matched==1?64:81;
        Machine::check((cpu.GetP()&0xc3)==flags&&cycles-start<=budget,"reversal score preserves flags and path cycle budgets");
    }
    call("ai_reversal_clear",7);
    // Turn-entry visibility delay is separate from the engine's frame clock.
    state("ui_pause")=30;state("ui_dirty")=12;state("ui_dirty_next")=255;state("ui_ep")=255;
    call("ui_pause_tick",5);Machine::check(state("ui_pause")==30,"post-move pause waits for ordinary redraws");
    state("ui_dirty")=255;state("ui_dirty_next")=13;
    call("ui_pause_tick",5);Machine::check(state("ui_pause")==30,"post-move pause waits for queued redraws");
    state("ui_dirty_next")=255;state("ui_ep")=131;
    call("ui_pause_tick",5);Machine::check(state("ui_pause")==30&&!state("value"),"post-move pause lets special squares drain first");
    state("ui_ep")=255;
    for(unsigned frame=0;frame<30;++frame){call("ui_pause_tick",5);Machine::check(state("ui_pause")==29-frame&&state("value"),"post-move pause lasts exactly thirty complete board frames");}
    call("ui_pause_tick",5);Machine::check(!state("ui_pause"),"post-move pause saturates at zero");
    Machine::check(!m.ram[9][467]&&!m.ram[9][468],"post-move pause never starts or consumes the search clock");
    // Exhaustively compare the ROM generator with independent coordinate math.
    // It may yield on its timer floor, but may never jump over a candidate.
    for(unsigned black=0;black<2;++black)for(unsigned ply=0;ply<2;++ply)
    for(unsigned type=1;type<=6;++type)for(unsigned from=0;from<64;++from){
        auto geometric=[&](unsigned to){
            if(to==from)return false;
            const int dx=int(to%8)-int(from%8),dy=int(to/8)-int(from/8);
            const int x=std::abs(dx),y=std::abs(dy);
            switch(type){
                case 1:return (dy==(black?1:-1)&&x<=1)||(dy==(black?2:-2)&&!x);
                case 2:return !x||!y;
                case 3:return (x==1&&y==2)||(x==2&&y==1);
                case 4:return x==y;
                case 5:return !x||!y||x==y;
                case 6:return (x<=1&&y<=1)||(x==2&&!y);
            }return false;
        };
        state("ui_game")=uint8_t(4|(black^ply));state("ai_ply")=uint8_t(ply);
        state("ui_selected")=uint8_t(from);state("ui_cursor")=0;state("ui_hover")=uint8_t(type<<5);
        state("ai_stop")=0;state("startup_phase")=0;
        for(unsigned start=0;start<64;){
            unsigned expected=start;while(expected<64&&!geometric(expected))++expected;
            unsigned calls=0;do{call("ai_control",2);Machine::check(++calls<10,"geometry scan resumes within bounded slices");
                Machine::check(state("ui_cursor")>=start&&state("ui_cursor")<=expected,"generator never skips a geometrically reachable move");
            }while(state("ui_cursor")!=expected);
            start=expected+1;if(start<64)state("ui_cursor")=uint8_t(start);
        }
    }
    // Compare outward king probes independently at edges and in the center,
    // with either color and with friendly/enemy blockers on sliding rays.
    auto pixel=[&](unsigned i)->uint8_t&{return m.riot.at(sy.at("ui_pixels")-128+i);};
    auto color=[&](unsigned i)->uint8_t&{return m.riot.at(sy.at("ui_colors")-128+i);};
    for(unsigned king:{0u,4u,7u,27u,36u,56u,60u,63u})
    for(unsigned black=0;black<2;++black)for(unsigned type=1;type<=6;++type)
    for(unsigned enemy=0;enemy<64;++enemy)for(unsigned blocked=0;blocked<3;++blocked){
        if(enemy==king)continue;
        RulesBoard position{};position[king]=uint8_t(black?6:14);position[enemy]=uint8_t(type|(black?8:0));
        if(blocked){
            const unsigned middle=((king/8+enemy/8)/2)*8+(king%8+enemy%8)/2;
            if(middle!=king&&middle!=enemy)position[middle]=uint8_t(1|((bool(blocked==1)^bool(black))?8:0));
        }
        for(unsigned i=0;i<32;++i)m.board_data()[i]=uint8_t(position[2*i]|(position[2*i+1]<<4));
        state("ui_reset")=0;state("ui_valid")=2;
        pixel(0)=uint8_t(black?6:14);pixel(4)=uint8_t(black?0:63);color(4)=2;color(5)=0;
        for(unsigned slices=0;state("ui_valid")<64;++slices){
            Machine::check(slices<20,"bounded outward attack scan");call("ui_rules_step",6);
        }
        const bool attacked=rules_attacked(position,king,black?0:8);
        if((state("ui_valid")==70)!=attacked)std::fprintf(stderr,"attack mismatch: king %u black %u type %u enemy %u blocker %u valid %u expected %u\n",king,black,type,enemy,blocked,state("ui_valid"),unsigned(attacked));
        Machine::check((state("ui_valid")==70)==attacked,"outward king-safety probes match independent attack oracle");
    }
    // The occupancy/quiescence prefilter must preserve every independently
    // legal candidate, including both slot parities and special pawn moves.
    unsigned witnesses=0,promotions=0,en_passant=0;uint32_t seed=0x735291u;
    for(unsigned fixture=0;fixture<26;++fixture){
        RulesBoard position{};unsigned ep=255;
        if(fixture<24){
            position[4]=6;position[60]=14;
            for(unsigned at=0;at<64;++at){
                seed=seed*1664525u+1013904223u;
                if(at!=4&&at!=60&&(seed>>28)<5)position[at]=uint8_t(1+(seed%5)+((seed&256)?8:0));
            }
            // Explicit promotion opportunities in addition to random boards.
            position[8]=9;position[55]=1;
        }else{
            position[4]=6;position[60]=14;
            if(fixture==24){position[28]=9;position[27]=1;ep=27;}
            else{position[35]=1;position[36]=9;ep=36;}
        }
        for(unsigned black=0;black<2;++black)for(unsigned ply=0;ply<2;++ply){
            for(unsigned i=0;i<32;++i)m.ram[9][ply*64+i]=uint8_t(position[2*i]|(position[2*i+1]<<4));
            for(unsigned from=0;from<64;++from)for(unsigned to=0;to<64;++to){
                if(!rules_legal(position,from,to,black,15,ep))continue;
                const bool pawn=(position[from]&7)==1;
                const bool special=pawn&&!position[to]&&from%8!=to%8;
                for(unsigned quiet=0;quiet<2;++quiet){
                    if(quiet&&!position[to]&&!special)continue;
                    state("ui_game")=uint8_t(4|(black^ply));state("ai_ply")=uint8_t(ply);
                    state("ui_selected")=uint8_t(from);state("ui_cursor")=uint8_t(to);
                    state("ui_hover")=uint8_t(((position[from]&7)<<5)|(quiet?8:0));
                    state("ui_ep")=uint8_t(ep);state("ui_valid")=0;
                    state("ai_stop")=0;state("startup_phase")=0;
                    call("ai_control",2);
                    Machine::check(state("ui_cursor")==to&&state("ui_valid")==0,"prefilter preserves independently legal normal/capture candidates");
                    ++witnesses;if(pawn&&(to<8||to>=56))++promotions;if(special)++en_passant;
                }
            }
        }
    }
    Machine::check(witnesses>1000&&promotions&&en_passant>=8,"prefilter coverage includes promotions and both en-passant colors/parities");
    // Enter the actual inlined score update through the bank2 controller.
    // Ply one bypasses the root-only reversal penalty; cursor 17 advances once.
    const int scores[]={-32768,-257,-256,-1,0,1,255,256,32767};
    auto set_score=[&](const char*name,int score){
        const uint16_t word=uint16_t(score);
        state(name)=uint8_t(word);m.riot.at(sy.at(name)-127)=uint8_t(word>>8);
    };
    auto score_at=[&](const char*name){
        return int(int16_t(unsigned(state(name))+(unsigned(m.riot.at(sy.at(name)-127))<<8)));
    };
    for(int child:scores)for(int best:scores)for(int alpha:scores)for(int beta:scores){
        state("ai_ply")=1;state("ai_stop")=0;state("startup_phase")=10;
        state("ui_selected")=12;state("ui_cursor")=17;
        state("ui_pending")=42;state("ui_promotion")=43;
        set_score("ui_colors",child);set_score("offset",best);
        set_score("operand",alpha);set_score("write_port",beta);
        call("ai_control",2);
        const bool better=best<child;
        const int raised=std::max(alpha,child);
        Machine::check(score_at("offset")==std::max(best,child),"best-score update uses strict signed order");
        Machine::check(state("ui_pending")==unsigned(better?12:42)&&state("ui_promotion")==unsigned(better?17:43),
                       "worse or tied child preserves the move paired with the best score");
        Machine::check(score_at("operand")==raised&&score_at("write_port")==beta,"alpha raises independently and beta is unchanged");
        Machine::check(state("startup_phase")==unsigned(raised<beta?0:5)&&state("ui_cursor")==unsigned(raised<beta?18:17),
                       "alpha below beta advances once; alpha at or above beta cuts");
    }
    RulesBoard b{};b[4]=6;b[60]=14;b[8]=1;b[48]=9;b[57]=11;
    auto begin=[&](){
        for(unsigned i=0;i<32;++i)m.board_data()[i]=uint8_t(b[2*i]|(b[2*i+1]<<4));
        state("ui_level")=1;state("ui_game")=4;state("flipped")=1;state("ui_joy")=240;state("ui_ep")=255;state("ui_reset")=0;state("ui_repeat")=27;
        call("ui_search_begin",4);
    };
    auto retained=[&](){return SearchMove{m.ram[9][469],m.ram[9][470]};};
    auto step=[&](){
        call("ui_search_step",4);
        for(unsigned i=0;i<32;++i)Machine::check(m.board_data()[i]==uint8_t(b[2*i]|(b[2*i+1]<<4)),"search never changes the physical board");
        Machine::check(state("ui_joy")==240&&state("ui_ep")==255,"speculative history is restored");
    };
    auto evaluate=[&](RulesBoard position){
        const auto saved=b;b=position;begin();
        state("startup_phase")=4;state("offset")=0;m.riot.at(sy.at("offset")-127)=0;
        state("ui_hover")=0;state("ui_pixels")=0;m.riot.at(sy.at("ui_pixels")-127)=0;
        for(unsigned i=0;state("startup_phase")==4;++i){Machine::check(i<100,"bounded development evaluation");call("ai_evaluate",5);}
        const int score=int16_t(unsigned(state("offset"))+(unsigned(m.riot.at(sy.at("offset")-127))<<8));
        Machine::check(score==search_evaluate(position,false),"ROM development score agrees with independent positional evaluator");
        b=saved;return score;
    };
    RulesBoard development{};development[4]=6;development[60]=14;development[57]=11;development[62]=11;development[58]=12;development[61]=12;
    const auto developed=search_apply(development,{57,42},255);
    const auto redeveloped=search_apply(developed,{42,45},255);
    Machine::check(evaluate(developed)>evaluate(development),"developing a home knight earns a positional bonus");
    Machine::check(evaluate(redeveloped)==evaluate(developed),"repeated knight moves earn no additional development bonus");
    Machine::check(evaluate(search_apply(developed,{62,45},255))>evaluate(redeveloped),"developing the second knight beats shuffling the first");
    auto queen=development;queen[59]=13;
    Machine::check(evaluate(search_apply(queen,{59,43},255))==evaluate(queen),"early queen activity earns no center-development bonus");
    auto castle=development;castle[63]=10;castle[61]=castle[62]=0;
    Machine::check(evaluate(search_apply(castle,{60,62},255))>evaluate(castle),"castled king placement earns a positional bonus");
    begin();
    for(unsigned depth=1;depth<=2;++depth){
        unsigned slices=0;while(m.ram[9][471]<depth){Machine::check(++slices<100000,"small fixture completes iterative search");step();}
        Machine::check(retained()==search_best(b,false,0,255,depth),"completed iteration matches independent recursive minimax");
        Machine::check(state("ai_depth")==depth+1,"search deepens independently of selected level");
    }
    const auto saved=retained();
    // Interrupt a partially searched deeper tree, not merely its root setup.
    for(unsigned i=0;i<1000&&state("ai_ply")<2;++i)step();
    Machine::check(state("ai_ply")>=2,"deadline fixture interrupts a speculative subtree");
    state("ai_stop")=1;step();
    Machine::check((state("ui_game")&8)&&state("ui_selected")==saved.first&&state("ui_cursor")==saved.second,"timeout commits last completed iteration, not partial best");
    Machine::check(state("ai_ply")==0,"timeout discards speculative stack");
    begin();state("ai_stop")=1;
    for(unsigned i=0;!(state("ui_game")&8);++i){Machine::check(i<10000,"early deadline finds a legal fallback");step();}
    Machine::check(rules_legal(b,state("ui_selected"),state("ui_cursor"),false,0,255),"first-iteration timeout still commits only a validated legal move");
    // Level one's first completed iteration must resolve the rook recapture,
    // not greedily trade its queen for a defended pawn.
    b={};b[60]=14;b[4]=6;b[35]=13;b[27]=1;b[3]=2;
    begin();
    for(unsigned i=0;m.ram[9][471]<1;++i){Machine::check(i<100000,"capture extension terminates");step();}
    Machine::check(retained()==search_best(b,false,0,255,1),"quiescence agrees with independent recursive capture/evasion search");
    Machine::check(retained()!=SearchMove{35,27},"entry-level search rejects the poisoned pawn");
    // Check both views and every packed game state at the borrow and deadline
    // boundaries, including disabled and already-expired clocks.
    for(unsigned level:{0u,1u})for(unsigned view:{0u,1u,2u,255u})
    for(unsigned game=0;game<256;++game)for(unsigned frames:{0u,1u,256u,257u}){
        state("ui_level")=uint8_t(level);state("flipped")=uint8_t(view);
        state("ui_game")=uint8_t(game);state("ai_stop")=0;
        m.ram[9][467]=uint8_t(frames);m.ram[9][468]=uint8_t(frames>>8);
        call("ai_clock",2);
        const bool ticking=level&&(game&92)==4&&(game&1)!=view;
        Machine::check(remaining()==frames-unsigned(ticking&&frames),"clock gates and byte borrows preserve the exact budget");
        Machine::check(state("ai_stop")==unsigned(ticking&&frames<=1),"only an active exhausted clock sets the stop flag");
    }
    // Enter the deadline path with a speculative child still active. The
    // sentinel leaves it alone; any retained byte pair replaces that state.
    for(unsigned from=0;from<256;++from)for(unsigned to:{0u,1u,63u,255u}){
        state("ai_stop")=1;state("ai_ply")=2;state("startup_phase")=2;
        state("ui_pending")=42;state("ui_promotion")=43;
        m.ram[9][469]=uint8_t(from);m.ram[9][470]=uint8_t(to);
        call("ai_control",2);
        const bool retained_move=from!=255;
        Machine::check(state("ui_pending")==unsigned(retained_move?from:42)&&
                       state("ui_promotion")==unsigned(retained_move?to:43),
                       "deadline restores exactly the retained move unless its source is the sentinel");
        Machine::check(state("ai_ply")==unsigned(retained_move?0:2)&&
                       state("startup_phase")==unsigned(retained_move?5:2),
                       "deadline discards the speculative stack only when retaining a move");
    }
    // Phase one offers a validated fallback only at the root; it must never
    // overwrite an existing retained pair or mark an iteration as completed.
    for(unsigned ply:{0u,1u})for(unsigned existing=0;existing<256;++existing)
    for(const SearchMove& candidate:{SearchMove{0,63},SearchMove{57,42}}){
        state("ai_stop")=0;state("ai_ply")=uint8_t(ply);state("startup_phase")=1;
        state("ui_selected")=uint8_t(candidate.first);state("ui_cursor")=uint8_t(candidate.second);
        m.ram[9][469]=uint8_t(existing);m.ram[9][470]=17;m.ram[9][471]=3;
        call("ai_control",2);
        const SearchMove expected=(!ply&&existing==255)?candidate:SearchMove{existing,17};
        Machine::check(retained()==expected,"fallback fills only an empty retained slot at the root");
        Machine::check(m.ram[9][471]==3&&state("startup_phase")==1&&state("ai_ply")==ply,
                       "saving a fallback preserves the completed depth and search state");
    }
    // Finish an iteration at different depths and across the whole score
    // window around the mate band. Check retention before any restart.
    for(unsigned depth:{1u,5u,6u})for(unsigned pending:{14u,255u})
    for(unsigned hi:{116u,117u,118u,139u})for(unsigned lo=0;lo<256;++lo){
        state("ai_stop")=0;state("ai_ply")=0;state("startup_phase")=5;
        state("ui_pending")=uint8_t(pending);state("ui_promotion")=37;
        state("ai_depth")=uint8_t(depth);set_score("offset",int((hi<<8)|lo));
        m.ram[9][469]=12;m.ram[9][470]=17;m.ram[9][471]=0;
        call("ai_control",2);
        const bool valid=pending!=255;
        const unsigned score=(hi<<8)|lo;
        const bool deepen=valid&&depth<6&&(score<29994||score>30000);
        Machine::check(retained()==(valid?SearchMove{pending,37}:SearchMove{12,17})&&
                       m.ram[9][471]==(valid?depth:0),"only a validated iteration publishes its move and completed depth");
        Machine::check(state("ai_depth")==depth+unsigned(deepen)&&state("startup_phase")==unsigned(deepen?2:5),
                       "iteration deepens unless capped or the exact mate band was reached");
        if(deepen)Machine::check(score_at("operand")==-30001&&score_at("write_port")==30001,
                                  "a deeper iteration restarts with fresh search bounds");
    }
    std::puts("Timed CPU: exact six budgets, exhaustive geometry, gated saturating clock, independent completed iterations, interrupted-tree retention and legal fallback: ok");
}
