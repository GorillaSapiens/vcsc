// This file is covered under CC0-1.0. See examples/LICENSE.txt.
// Host-only prediction for the native captures; no ROM/map data is consulted.
#include "machine.hpp"
#include <map>
#include <string>
#include "rules_oracle.hpp"
#include "search_oracle.hpp"
int main(int argc,char** argv) {
    if(argc!=5&&argc!=6)return 2;
    const std::string text=argv[1];if(text.size()!=64)return 2;
    RulesBoard board{};
    for(unsigned at=0;at<64;++at){
        const auto p=std::string("0123456789abcdef").find(text[at]);if(p>15)return 2;
        board[at]=uint8_t(p);
    }
    const bool black=std::atoi(argv[2])!=0;const unsigned rights=unsigned(std::atoi(argv[3])),ep=unsigned(std::atoi(argv[4]));
    const unsigned depth=argc==6?unsigned(std::atoi(argv[5])):1;
    SearchMove move{64,64};
    if(depth)move=search_best(board,black,rights,ep,depth);
    else for(unsigned index=0;index<64&&move.first==64;++index)for(unsigned to=0;to<64&&move.first==64;++to){const unsigned from=index^(black?6:57);if(rules_legal(board,from,to,black,rights,ep))move={from,to};}
    std::printf("%u %u\n",move.first,move.second);
}
