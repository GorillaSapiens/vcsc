// CC0-1.0. Independent packed raster addresses, not read from generated tables.
#pragma once
constexpr unsigned render_bank(unsigned half_rank,unsigned row) {
    const unsigned rank=half_rank/2,head_rows=(rank&1)?3:4;
    return row<head_rows?rank/2:5+rank;
}
constexpr unsigned render_offset(unsigned half_rank,unsigned row) {
    const unsigned rank=half_rank/2,head_rows=(rank&1)?3:4;
    const unsigned start=(rank&1)?473:1;
    return row<head_rows?start+117*row:
        row==head_rows?start+117*head_rows:117*(row-head_rows-1);
}
constexpr bool render_storage(unsigned bank,unsigned at) {
    if(bank<5)return (at>=1&&at<472)||(bank<4&&at>=473&&at<827);
    if(bank>=14)return false;
    return ((bank-5)&1)?at<586||(at>=824&&at<942):at<587;
}
constexpr bool work_storage(unsigned bank,unsigned at) {
    return (bank>=5&&bank<=11&&at>=0x280&&at<0x2ad)||
        (bank==11&&((at>=0x280&&at<0x2c0)||(at>=0x300&&at<0x313)));
}
// The two ownership sets must never overlap, even where a tail is rotated.
constexpr bool disjoint_ram_layout() {
    for(unsigned bank=0;bank<14;++bank)for(unsigned at=0;at<1024;++at)
        if(render_storage(bank,at)&&work_storage(bank,at))return false;
    return true;
}
static_assert(disjoint_ram_layout(),"packed search/cache must not overlap raster code");
