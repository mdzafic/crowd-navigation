#include <cstdio>
#include <cstdlib>
#include <string>
#include "map.hpp"
#include "scenario.hpp"

using namespace crowd;

#define CHECK(cond) do { if (!(cond)) { \
    std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); std::exit(1); } } while (0)

static PolyMap mustParsePoly(const std::string& text)
{
    PolyMap pm; std::string err;
    if (!PolyMap::parse(text, pm, err)) { std::printf("parse: %s\n", err.c_str()); std::exit(1); }
    return pm;
}

static Map mustRaster(const PolyMap& pm)
{
    Map m; std::string err;
    if (!rasterize(pm, m, err)) { std::printf("rasterize: %s\n", err.c_str()); std::exit(1); }
    return m;
}

static std::size_t countFree(const Map& m)
{
    std::size_t n = 0;
    for (auto w : m.wall) n += (w == 0);
    return n;
}

// svaki segment: malo u smjeru slobodne strane = slobodno, suprotno = zid
static void checkOrientation(const Map& m)
{
    for (const Segment& s : m.segments)
    {
        const Vec2 d = s.b - s.a;
        const Vec2 mid = (s.a + s.b) * 0.5f;
        const Vec2 n{-d.y, d.x};
        const float eps = 0.1f / m.cell;
        CHECK(!m.blocked(mid.x + n.x * eps, mid.y + n.y * eps));
        CHECK(m.blocked(mid.x - n.x * eps, mid.y - n.y * eps));
    }
}

int main()
{
    // pointInPolygon: konkavni L oblik
    const std::vector<Vec2> L = {{0, 0}, {4, 0}, {4, 1}, {1, 1}, {1, 4}, {0, 4}};
    CHECK(pointInPolygon(L, 0.5f, 0.5f));
    CHECK(pointInPolygon(L, 3.5f, 0.5f));
    CHECK(pointInPolygon(L, 0.5f, 3.5f));
    CHECK(!pointInPolygon(L, 2.5f, 2.5f));   // u "udubljenju"
    CHECK(!pointInPolygon(L, -1.f, 0.5f));

    // pravougaonik do ruba mape: sve slobodno, rub dobija segmente
    {
        const Map m = mustRaster(mustParsePoly("size 10 5\nspace 0 0 10 0 10 5 0 5\n"));
        CHECK(m.w == 10 && m.h == 5);
        CHECK(countFree(m) == 50);
        CHECK(m.segments.size() == 2 * 10 + 2 * 5);
        CHECK(m.blocked(-0.1f, 2.f) && m.blocked(10.1f, 2.f));
        checkOrientation(m);
    }

    // ista soba kao u test_map (3x3 unutar zida) -> iste celije i segmenti
    {
        const Map p = mustRaster(mustParsePoly("size 5 5\nspace 1 1, 4 1, 4 4, 1 4\n"));
        Map t; std::string err;
        CHECK(Map::parse("#####\n#S..#\n#...#\n#..G#\n#####\n", t, err));
        CHECK(p.w == t.w && p.h == t.h);
        CHECK(p.wall == t.wall);
        CHECK(p.segments.size() == t.segments.size());
        checkOrientation(p);
    }

    // prepreka 2x2 u sredini, konkavni prostor, cell 0.5
    {
        const Map m = mustRaster(mustParsePoly(
            "# komentar\n"
            "size 10 10\ncell 0.5\n"
            "space 0 0 10 0 10 10 0 10\n"
            "obstacle 4 4 6 4 6 6 4 6\n"));
        CHECK(m.w == 20 && m.h == 20);
        CHECK(countFree(m) == 400 - 16);
        CHECK(m.blocked(5.f, 5.f));
        CHECK(!m.blocked(1.f, 1.f));
        checkOrientation(m);

        const Map l = mustRaster(mustParsePoly("size 4 4\nspace 0 0 4 0 4 1 1 1 1 4 0 4\n"));
        CHECK(countFree(l) == 7);
        CHECK(l.blocked(2.5f, 2.5f) && !l.blocked(0.5f, 3.5f));
        checkOrientation(l);
    }

    // start/cilj oblasti; bez njih su sve slobodne celije S i G
    {
        const PolyMap pm = mustParsePoly(
            "size 10 4\n"
            "space 0 0 10 0 10 4 0 4\n"
            "spawn 0 0 2 0 2 4 0 4\n"
            "goal 8 0 10 0 10 4 8 4\n");
        const Map m = mustRaster(pm);
        std::size_t ns = 0, ng = 0;
        for (std::size_t i = 0; i < m.spawn.size(); ++i) { ns += m.spawn[i]; ng += m.goal[i]; }
        CHECK(ns == 8 && ng == 8);

        Params p;
        const Scenario sc = make_spawn_goal_scenario(m, 100, p);
        CHECK(sc.agents.size() == 8);
        for (std::size_t i = 0; i < sc.agents.size(); ++i)
        {
            CHECK(sc.agents.x[i] < 2.f);
            CHECK(sc.agents.gx[i] > 8.f);
        }

        const Map all = mustRaster(mustParsePoly("size 3 3\nspace 0 0 3 0 3 3 0 3\n"));
        ns = 0;
        for (auto v : all.spawn) ns += v;
        CHECK(ns == 9);

        // toText -> parse daje istu mapu
        const Map again = mustRaster(mustParsePoly(pm.toText()));
        CHECK(again.wall == m.wall && again.spawn == m.spawn && again.goal == m.goal);
    }

    // neispravni ulazi
    {
        PolyMap pm; Map m; std::string err;
        CHECK(!PolyMap::parse("space 0 0 1 0 1 1\n", pm, err));               // nema size
        CHECK(!PolyMap::parse("size 5 5\nspace 0 0 1 0\n", pm, err));          // < 3 tacke
        CHECK(!PolyMap::parse("size 5 5\nspace 0 0 1 0 1\n", pm, err));        // neparan broj
        CHECK(!PolyMap::parse("size 5 5\nspace 0 0 1 x 1 1\n", pm, err));      // nije broj
        CHECK(!PolyMap::parse("size 5 5\nzid 0 0 1 0 1 1\n", pm, err));        // nepoznato
        CHECK(!PolyMap::parse("size 0 5\n", pm, err));
        CHECK(!rasterize(mustParsePoly("size 5 5\nobstacle 0 0 1 0 1 1\n"), m, err));   // nema prostora
        CHECK(!rasterize(mustParsePoly("size 5 5\nspace 0 0 5 0 5 5 0 5\n"
                                       "obstacle 0 0 5 0 5 5 0 5\n"), m, err));         // sve zid
        CHECK(!rasterize(mustParsePoly("size 5 5\nspace 0 0 2 0 2 2 0 2\n"
                                       "spawn 3 3 5 3 5 5 3 5\n"), m, err));            // S van prostora
    }

    std::printf("test_polymap OK\n");
    return 0;
}
