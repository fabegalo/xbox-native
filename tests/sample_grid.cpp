#include "../src/aot/sample_grid.h"

static bool check(uint32_t format, uint32_t x, uint32_t y) {
    uint32_t box[] = {7, 11, 407, 311};
    if (sample_box(format, box, 0) || !sample_box(format, box, 1)) return false;
    return box[0] == 7 * x && box[1] == 11 * y &&
           box[2] == 407 * x && box[3] == 311 * y;
}

int main() {
    return check(0x0128, 1, 1) && check(0x1128, 2, 1) &&
           check(0x2128, 2, 2) && check(0x3128, 1, 1) ? 0 : 1;
}
