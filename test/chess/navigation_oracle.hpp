// Host navigation model reads the approved DOT graphs, not cartridge tables.
#pragma once
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <map>
#include <queue>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>
class NavigationOracle {
    struct Graph {std::map<std::string,std::pair<int,int>> positions;std::map<std::string,std::array<std::string,8>> edges;};
    std::array<Graph,7> graphs;
public:
    NavigationOracle(){
        const char* names[]={"","pawn","rook","knight","bishop","queen","king"};
        const std::regex point(R"re((\w+)\s*\[pos="(-?\d+),(-?\d+)!"\])re"),edge(R"re((.+)\[label="(up(?:-left|-right)?|down(?:-left|-right)?|left|right)"\])re"),word(R"(\w+)");
        for(unsigned type=1;type<=6;++type){
            std::ifstream f(std::filesystem::path(__FILE__).parent_path()/"../../examples/06_games/chess/navigation"/(std::string(names[type])+".dot"));
            if(!f)throw std::runtime_error("cannot read navigation DOT");
            std::vector<std::string> lines;std::string line;std::smatch m;
            while(std::getline(f,line)){lines.push_back(line);if(std::regex_search(line,m,point))graphs[type].positions[m[1]]={std::stoi(m[2]),std::stoi(m[3])};}
            auto& g=graphs[type];for(auto& p:g.positions)g.edges[p.first].fill(p.first);
            for(auto& l:lines)if(l.find("->")!=std::string::npos&&std::regex_search(l,m,edge)){
                std::string chain=m[1],direction=m[2];const std::array<std::string,8> labels={"up","down","left","right","up-left","up-right","down-left","down-right"};
                const unsigned d=unsigned(std::find(labels.begin(),labels.end(),direction)-labels.begin());
                std::vector<std::vector<std::string>> sets;
                for(size_t at=0;;){const auto next=chain.find("->",at);const auto part=chain.substr(at,next==std::string::npos?next:next-at);std::vector<std::string> nodes;
                    for(std::sregex_iterator i(part.begin(),part.end(),word),end;i!=end;++i)nodes.push_back(i->str());
                    sets.push_back(nodes);if(next==std::string::npos)break;at=next+2;
                }
                for(size_t i=1;i<sets.size();++i)for(auto& a:sets[i-1])for(auto& b:sets[i])g.edges.at(a)[d]=b;
            }
        }
    }
    unsigned step(unsigned source,unsigned current,unsigned type,bool flipped,unsigned direction)const{
        const auto& g=graphs.at(type);const unsigned origin=flipped?63-source:source,screen=flipped?63-current:current;
        const std::pair<int,int> offset={int(screen%8)-int(origin%8),int(origin/8)-int(screen/8)};
        std::string node;for(auto& p:g.positions)if(p.second==offset){node=p.first;break;}
        if(node.empty())return current;
        if(direction>=4&&!(type==4&&node=="o"))direction=direction<6?0:1;
        auto project=[&](const std::string& target){const auto delta=g.positions.at(target);const int x=int(origin%8)+delta.first,y=int(origin/8)-delta.second;
            if(x<0||x>=8||y<0||y>=8)return 64u;
            const auto square=unsigned(y*8+x);return flipped?63-square:square;};
        unsigned next=project(g.edges.at(node).at(direction));
        if(next==64&&type==3&&node=="o"){const char* alternate[]={"nur","ndl","nlu","nrd"};next=project(alternate[direction]);}
        return next==64?current:next;
    }
    std::vector<unsigned> destinations(unsigned source,unsigned type,bool flipped)const{
        std::vector<unsigned> result;const unsigned origin=flipped?63-source:source;
        for(auto& p:graphs.at(type).positions){const int x=int(origin%8)+p.second.first,y=int(origin/8)-p.second.second;
            if(x>=0&&x<8&&y>=0&&y<8){const unsigned square=unsigned(y*8+x);result.push_back(flipped?63-square:square);}}
        return result;
    }
    std::vector<unsigned> path(unsigned source,unsigned current,unsigned target,unsigned type,bool flipped)const{
        std::array<int,64> previous;previous.fill(-1);std::array<unsigned,64> directions{};std::queue<unsigned> pending;pending.push(current);previous[current]=int(current);
        while(!pending.empty()){const auto at=pending.front();pending.pop();if(at==target)break;
            for(unsigned d=0;d<8;++d){const auto next=step(source,at,type,flipped,d);if(previous[next]<0){previous[next]=int(at);directions[next]=d;pending.push(next);}}
        }
        if(previous[target]<0)throw std::runtime_error("target "+std::to_string(target)+" outside piece navigation graph from "+std::to_string(source));
        std::vector<unsigned> result;for(unsigned at=target;at!=current;at=unsigned(previous[at]))result.push_back(directions[at]);return {result.rbegin(),result.rend()};
    }
};
