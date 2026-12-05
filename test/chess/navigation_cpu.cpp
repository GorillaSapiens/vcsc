#define VCSC_CHESS_ROM_BYTES 16384
#include "machine.hpp"
#include "navigation_oracle.hpp"
int main(int argc,char**argv){
    if(argc!=3)return 2;
    Machine m;Machine::active=&m;std::ifstream rom(argv[1],std::ios::binary);rom.read(reinterpret_cast<char*>(m.rom.data()),m.rom.size());Machine::check(rom.gcount()==16384,"production ROM size");
    std::map<std::string,unsigned> sy;std::ifstream map(argv[2]);std::string line;std::smatch match;const std::regex symbol(R"(^\s+\$([0-9A-Fa-f]{4})\s+(\w+)\s+\/)");
    while(std::getline(map,line))if(std::regex_search(line,match,symbol))sy[match[2]]=std::stoul(match[1],nullptr,16);
    auto state=[&](const char* name)->uint8_t&{return m.riot.at(sy.at(name)-128);};NavigationOracle oracle;
    m.set_board_address(sy.at("board"));
    Machine::check(oracle.step(59,38,5,false,1)==45&&oracle.step(59,38,5,false,2)==45,"queen d1/g4 retraces to f3 on Down or Left");
    for(unsigned view=0;view<2;++view)for(unsigned type=1;type<=6;++type)for(unsigned source=0;source<64;++source)
        for(auto target:oracle.destinations(source,type,view!=0)){
            oracle.path(source,source,target,type,view!=0);oracle.path(source,target,source,type,view!=0);
        }
    mos6502 cpu(Machine::rd,Machine::wr,Machine::tick);uint64_t cycles=0,max_cycles=0;unsigned checks=0;
    for(unsigned view=0;view<2;++view)for(unsigned current=0;current<64;++current)for(unsigned dir=0;dir<4;++dir){
        state("flipped")=uint8_t(view);state("ui_cursor")=uint8_t(current);
        state("ui_selected")=255;state("ui_square")=99;const auto board=m.riot;
        const unsigned bits[]={16,32,64,128};state("value")=uint8_t(255^bits[dir]);
        m.ram_on=false;m.bank=3;m.drawing=false;m.riot[127]=0x17;m.riot[126]=0xff;cpu.SetS(0xfd);cpu.SetPC(uint16_t(sy.at("ui_cursor_step")));
        for(unsigned n=0;cpu.GetPC()!=0x1800;++n){Machine::check(n<300,"bounded idle cursor step");m.writes.clear();const auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;}
        const unsigned logical=dir^(view?1:0);unsigned expected=current;
        if(logical==0)expected=(current+56)%64;
        if(logical==1)expected=(current+8)%64;
        if(logical==2)expected=current/8*8+(current%8+7)%8;
        if(logical==3)expected=current/8*8+(current%8+1)%8;
        Machine::check(state("ui_cursor")==expected,"idle cursor wraps each axis square-by-square in either viewpoint");
        Machine::check(state("ui_selected")==255&&state("ui_square")==99&&std::equal(board.begin()+m.board_offset,board.begin()+m.board_offset+32,m.board_data()),"idle wrap preserves selection, old square and board");
    }
    for(unsigned view=0;view<2;++view)for(unsigned type=1;type<=6;++type)for(unsigned source=0;source<64;++source)for(unsigned current=0;current<64;++current)for(unsigned dir=0;dir<8;++dir){
        std::fill_n(m.board_data(),32,0);m.board_data()[source/2]=uint8_t((type|(view?0:8))<<(4*(source&1)));
        const auto board=m.riot;state("flipped")=uint8_t(view);state("ui_selected")=uint8_t(source);state("ui_cursor")=uint8_t(current);state("ui_square")=99;
        const unsigned bits[]={16,32,64,128,80,144,96,160};state("value")=uint8_t(255^bits[dir]);
        m.ram_on=false;m.bank=3;m.drawing=false;m.riot[127]=0x17;m.riot[126]=0xff;cpu.SetS(0xfd);cpu.SetPC(uint16_t(sy.at("ui_navigate")));const auto start=cycles;
        for(unsigned n=0;cpu.GetPC()!=0x1800;++n){Machine::check(n<3000,"bounded navigation step");m.writes.clear();const auto before=cycles;cpu.Run(1,cycles,mos6502::INST_COUNT);m.clock+=cycles-before;}
        const unsigned expected=oracle.step(source,current,type,view!=0,dir);
        if(state("ui_cursor")!=expected)std::fprintf(stderr,"navigation type%u view%u source%u current%u direction%u actual%u expected%u\n",type,view,source,current,dir,state("ui_cursor"),expected);
        Machine::check(state("ui_cursor")==expected,"navigation agrees with DOT graphs and cardinal staging");
        if((type==3||type==4)&&source==current&&dir<4){
            const unsigned origin=view?63-source:source;
            const int x=int(origin%8)+(dir==2?-1:dir==3?1:0),y=int(origin/8)+(dir==0?-1:dir==1?1:0);
            unsigned stage=current;if(x>=0&&x<8&&y>=0&&y<8){stage=unsigned(y*8+x);if(view)stage=63-stage;}
            Machine::check(state("ui_cursor")==stage,"knight and bishop start with an adjacent cardinal square, not a destination jump");
        }
        if(type==5&&dir<4){
            const unsigned origin=view?63-source:source,at=view?63-current:current;
            const int dx=int(at%8)-int(origin%8),dy=int(origin/8)-int(at/8);
            if(dx&&std::abs(dx)==std::abs(dy)){
                const bool outward=dir==0?dy>0:dir==1?dy<0:dir==2?dx<0:dx>0;
                const int step=outward?1:-1,x=int(at%8)+(dx>0?step:-step),y=int(at/8)-(dy>0?step:-step);
                unsigned ray_step=current;
                if(x>=0&&x<8&&y>=0&&y<8){ray_step=unsigned(y*8+x);if(view)ray_step=63-ray_step;}
                Machine::check(state("ui_cursor")==ray_step,"queen cardinal inputs stay on the current diagonal and step one square inward/outward");
            }
        }
        Machine::check(state("ui_square")==99&&state("ui_selected")==source&&std::equal(board.begin()+m.board_offset,board.begin()+m.board_offset+32,m.board_data()),"navigation preserves old square, selection and logical board");
        max_cycles=std::max(max_cycles,cycles-start);++checks;
    }
    Machine::check(max_cycles<=1100,"navigation leaves overscan time for input/audio/redraw scheduling");
    std::printf("Navigation CPU: 512 idle steps with edge wrapping, %u selected transitions, all pieces/origins/cursors/views/cardinal and diagonal inputs, off-board no-ops, max %llu cycles: ok\n",checks,static_cast<unsigned long long>(max_cycles));
}
