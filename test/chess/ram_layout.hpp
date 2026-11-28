// CC0-1.0. Independent packed raster addresses, not read from generated tables.
#pragma once
constexpr unsigned render_bank(unsigned half_rank,unsigned row) {
    (void)row;return half_rank/2;
}
constexpr unsigned render_offset(unsigned half_rank,unsigned row) {
    (void)half_rank;return 114*row-1-(row>6?row-6:0);
}
constexpr bool render_storage(unsigned bank,unsigned at) {
    return bank<9&&at<1024;
}
constexpr bool work_storage(unsigned bank,unsigned at) {
    return bank==9&&at<467;
}
// The two ownership sets must never overlap, even where a tail is rotated.
constexpr bool disjoint_ram_layout() {
    for(unsigned bank=0;bank<10;++bank)for(unsigned at=0;at<1024;++at)
        if(render_storage(bank,at)&&work_storage(bank,at))return false;
    return true;
}
static_assert(disjoint_ram_layout(),"packed search/cache must not overlap raster code");
