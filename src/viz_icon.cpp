#include "viz_icon.hpp"
#include "raylib.h"

// tamni krug, nekoliko agenata (cijan) s tragom koji idu prema cilju (crvena meta)
void set_app_icon(bool three_d)
{
    constexpr int S = 64;
    Image img = GenImageColor(S, S, BLANK);
    const Color bg     = {24, 28, 44, 255};
    const Color rim    = three_d ? Color{230, 140, 40, 255} : Color{70, 110, 200, 255};
    const Color agent  = {80, 220, 235, 255};
    const Color trail  = {80, 220, 235, 110};
    const Color target = {235, 70, 70, 255};

    ImageDrawCircle(&img, S / 2, S / 2, 31, rim);
    ImageDrawCircle(&img, S / 2, S / 2, 28, bg);

    // meta (cilj)
    ImageDrawCircle(&img, 45, 32, 10, target);
    ImageDrawCircle(&img, 45, 32, 7, bg);
    ImageDrawCircle(&img, 45, 32, 4, target);

    // agenti s tragovima, konvergiraju prema meti
    struct A { int x, y, dx, dy; };
    const A agents[] = {{24, 21, -4, -2}, {19, 32, -4, 0}, {24, 43, -4, 2}};
    for (const A& a : agents)
    {
        ImageDrawCircle(&img, a.x + 2 * a.dx, a.y + 2 * a.dy, 2, trail);
        ImageDrawCircle(&img, a.x + a.dx, a.y + a.dy, 2, trail);
        ImageDrawCircle(&img, a.x, a.y, 4, agent);
    }

    SetWindowIcon(img);
    UnloadImage(img);
}
