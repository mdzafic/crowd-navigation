// Navigacijska polja (grupisana po blokovima) i pairStats.
//  1. Tacka bez ORCA-e koja prati NavFields::steer mora stici do cilja sa
//     nasumicnih startova (lavirint + zid koji se zavrsava usred bloka).
//  2. pairStats mora dati isto sto i brute force overlapCount/minPairDistance.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>
#include "map.hpp"
#include "metrics.hpp"
#include "navfield.hpp"

#ifndef CROWD_MAPS_DIR
#define CROWD_MAPS_DIR "maps"
#endif

using namespace crowd;

#define CHECK(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

// kinematicko pracenje polja: korak 0.25, pravo na cilj kad steer vrati false
static bool reaches(const NavFields& nf, int t, float x, float y, float gx, float gy, int max_steps)
{
    const float step = 0.25f;
    for (int s = 0; s < max_steps; ++s)
    {
        const float dx = gx - x, dy = gy - y, d = std::sqrt(dx * dx + dy * dy);
        if (d < 0.25f) return true;
        float ox, oy;
        if (!nf.steer(t, x, y, ox, oy)) { ox = dx / d; oy = dy / d; }
        const float l = std::min(step, d);
        x += ox * l; y += oy * l;
    }
    return false;
}

static int run_map(const Map& m, int n_goals, int starts_per_goal, unsigned seed, const char* name)
{
    std::vector<int> free_cells;
    for (int i = 0; i < m.w * m.h; ++i) if (!m.wall[i]) free_cells.push_back(i);
    std::mt19937 rng(seed);
    std::vector<float> gx, gy, sx, sy;
    for (int g = 0; g < n_goals; ++g)
    {
        const int gc = free_cells[rng() % free_cells.size()];
        for (int k = 0; k < starts_per_goal; ++k)
        {
            const int sc = free_cells[rng() % free_cells.size()];
            gx.push_back((gc % m.w + 0.5f) * m.cell); gy.push_back((gc / m.w + 0.5f) * m.cell);
            sx.push_back((sc % m.w + 0.5f) * m.cell); sy.push_back((sc / m.w + 0.5f) * m.cell);
        }
    }
    NavFields nf;
    const std::vector<int> t = nf.build(m, gx, gy, 0.5f);
    CHECK(nf.global_count() <= static_cast<std::size_t>(n_goals));
    int fails = 0;
    const int max_steps = 40 * (m.w + m.h);
    for (std::size_t a = 0; a < gx.size(); ++a)
        if (!reaches(nf, t[a], sx[a], sy[a], gx[a], gy[a], max_steps))
        {
            if (fails < 5)
                std::printf("  %s: nije stigao (%.1f,%.1f) -> (%.1f,%.1f)\n",
                            name, sx[a], sy[a], gx[a], gy[a]);
            ++fails;
        }
    std::printf("%s: %zu putanja, %zu polja, %d neuspjelih\n",
                name, gx.size(), nf.global_count(), fails);
    return fails;
}

int main()
{
    int fails = 0;

    // zid na x = 20 od vrha do y = 10 zavrsava usred bloka 16x16 (x 16..31, y 0..15):
    // start i cilj su u istoj komponenti bloka, ali pravac izmedju njih sijece zid
    {
        std::string text;
        for (int y = 0; y < 20; ++y)
        {
            std::string row(40, '.');
            row[0] = row[39] = '#';
            if (y == 0 || y == 19) row.assign(40, '#');
            if (y < 10) row[20] = '#';
            if (y == 17) { row[2] = 'S'; row[37] = 'G'; }   // parser trazi S i G
            text += row + "\n";
        }
        Map m; std::string err;
        CHECK(Map::parse(text, m, err));
        NavFields nf;
        const std::vector<int> t = nf.build(m, {21.5f}, {2.5f}, 0.5f);
        CHECK(reaches(nf, t[0], 18.5f, 2.5f, 21.5f, 2.5f, 400));
        fails += run_map(m, 20, 20, 7, "zid usred bloka");
    }

    for (const char* file : {"labirint_mini.txt", "stubovi_mini.txt", "raskrsnica_mini.txt"})
    {
        Map m; std::string err;
        CHECK(Map::load(std::string(CROWD_MAPS_DIR) + "/" + file, m, err));
        fails += run_map(m, 40, 25, 11, file);
    }
    CHECK(fails == 0);

    // pairStats naspram brute force
    std::mt19937 rng(3);
    for (int n : {0, 1, 2, 50, 3000})
        for (float spread : {5.f, 60.f, 2000.f})
        {
            Agents a;
            a.resize(static_cast<std::size_t>(n));
            std::uniform_real_distribution<float> u(0.f, spread);
            for (int i = 0; i < n; ++i) { a.x[i] = u(rng); a.y[i] = u(rng); }
            std::size_t ov = 0; float md = 0.f;
            pairStats(a, 0.5f, 2.f, ov, md);
            CHECK(ov == overlapCount(a, 0.5f));
            const float ref = minPairDistance(a);
            if (ref < 2.f) CHECK(md == ref);
            else CHECK(!std::isfinite(md) || md == ref);
        }
    std::printf("pairStats OK\n");
    return 0;
}
