// This file is covered under CC0-1.0. See examples/LICENSE.txt.
// Host-only prediction for the native captures; no ROM/map data is consulted.
#include "machine.hpp"
#include <map>
#include <string>
#include "rules_oracle.hpp"
#include "search_oracle.hpp"
int main(int argc,char** argv) {
    if(argc!=5)return 2;
    const std::string text=argv[1];if(text.size()!=64)return 2;
    RulesBoard board{};
    for(unsigned at=0;at<64;++at){
        const auto p=std::string("0123456789abcdef").find(text[at]);if(p>15)return 2;
        board[at]=uint8_t(p);
    }
    const auto move=search_best(board,std::atoi(argv[2])!=0,unsigned(std::atoi(argv[3])),unsigned(std::atoi(argv[4])));
    std::printf("%u %u\n",move.first,move.second);
}
