#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include "map.hpp"
#include "metrics.hpp"
#include "navfield.hpp"
#include "scenario.hpp"
#include "sim.hpp"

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
        CHECK(m.exact);
        CHECK(m.segments.size() == 4);   // tacni zidovi: 4 stranice, ne 30 ivica celija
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
        CHECK(p.segments.size() == 4);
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
        CHECK(m.segments.size() == 8);
        CHECK(m.blocked(5.f, 5.f));
        CHECK(!m.blocked(1.f, 1.f));
        checkOrientation(m);

        const Map l = mustRaster(mustParsePoly("size 4 4\nspace 0 0 4 0 4 1 1 1 1 4 0 4\n"));
        CHECK(countFree(l) == 7);
        CHECK(l.segments.size() == 6);
        CHECK(l.blocked(2.5f, 2.5f) && !l.blocked(0.5f, 3.5f));
        checkOrientation(l);
    }

    // kosi zid: tacna geometrija, ne stepenice
    {
        const Map m = mustRaster(mustParsePoly("size 10 10\nspace 0 0 10 0 0 10\n"));
        CHECK(m.segments.size() == 3);
        CHECK(!m.blocked(2.f, 2.f) && m.blocked(6.f, 6.f));
        CHECK(!m.blocked(4.9f, 4.9f) && m.blocked(5.1f, 5.1f));     // tacno na liniji x + y = 10
        CHECK(m.blocked(4.8f, 4.8f, 0.5f));                          // udaljenost 0.28 < r
        CHECK(!m.blocked(4.f, 4.f, 0.5f));                           // udaljenost 1.41
        checkOrientation(m);

        // agenti se ne postavljaju preblizu kosom zidu
        Params p;
        const Scenario sc = make_map_scenario(m, 1000, p);
        CHECK(sc.agents.size() > 10);
        for (std::size_t i = 0; i < sc.agents.size(); ++i)
        {
            CHECK(!m.blocked(sc.agents.x[i], sc.agents.y[i], p.radius));
            CHECK(!m.blocked(sc.agents.gx[i], sc.agents.gy[i], p.radius));
        }
    }

    // preklopljeni prostori: unutrasnje ivice nisu zid
    {
        const Map m = mustRaster(mustParsePoly(
            "size 10 4\nspace 0 0 6 0 6 4 0 4\nspace 4 0 10 0 10 4 4 4\n"));
        CHECK(countFree(m) == 40);
        CHECK(m.segments.size() == 8);   // gore i dolje po 3 komada, lijevo i desno po 1
        for (const Segment& s : m.segments)
            CHECK(std::fabs(s.a.x - s.b.x) > 1e-4f || s.a.x < 1e-4f || s.a.x > 10.f - 1e-4f);
        checkOrientation(m);

        // prepreka koja izlazi van prostora i van mape
        const Map o = mustRaster(mustParsePoly(
            "size 10 10\nspace 0 0 10 0 10 10 0 10\nobstacle 8 4 12 4 12 6 8 6\n"));
        CHECK(o.blocked(9.f, 5.f) && !o.blocked(7.f, 5.f));
        checkOrientation(o);
    }

    // triangulacija: zbir povrsina trouglova = povrsina poligona
    {
        const std::vector<Vec2> tri = triangulate(L);
        CHECK(tri.size() == 3 * (L.size() - 2));
        float area = 0.f;
        for (std::size_t i = 0; i < tri.size(); i += 3)
            area += 0.5f * std::fabs(det(tri[i + 1] - tri[i], tri[i + 2] - tri[i]));
        CHECK(std::fabs(area - 7.f) < 1e-4f);
        std::vector<Vec2> Lr(L.rbegin(), L.rend());   // suprotna orijentacija
        CHECK(triangulate(Lr).size() == tri.size());
    }

    // sve slobodne celije su S i G; stari redovi spawn/goal se preskacu
    {
        const PolyMap pm = mustParsePoly(
            "size 10 4\n"
            "space 0 0 10 0 10 4 0 4\n"
            "obstacle 4 0 6 0 6 2 4 2\n"
            "spawn 0 0 2 0 2 4 0 4\n"
            "goal 8 0 10 0 10 4 8 4\n");
        CHECK(pm.shapes.size() == 2);
        const Map m = mustRaster(pm);
        std::size_t ns = 0, ng = 0;
        for (std::size_t i = 0; i < m.spawn.size(); ++i) { ns += m.spawn[i]; ng += m.goal[i]; }
        CHECK(countFree(m) == 36 && ns == 36 && ng == 36);

        // toText -> parse daje istu mapu
        const Map again = mustRaster(mustParsePoly(pm.toText()));
        CHECK(again.wall == m.wall && again.segments.size() == m.segments.size());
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
    }

    // simulacija na mapi s kosim zidovima: niko ne ulazi u zid, svi stignu
    {
        const Map m = mustRaster(mustParsePoly(
            "size 60 40\n"
            "space 2 2  58 2  58 14  24 14  16 22  16 38  2 38\n"
            "obstacle 20 6  23 6  23 9  20 9\n"
            "obstacle 6 20  10 24  9 25  5 21\n"));
        Params p;
        // start desno gore, cilj lijevo dolje (kao oblasti iz panela simulacije)
        const Scenario sc = make_region_scenario(40, p, Region{44, 2, 58, 14},
                                                 Region{2, 28, 16, 38}, &m);
        CHECK(sc.agents.size() == 40);
        Sim sim(sc.agents, sc.world, p, &m);
        std::size_t reached = 0;
        int steps = 0;
        for (; steps < 3000 && reached < sc.agents.size(); ++steps)
        {
            sim.step();
            const Agents& a = sim.state();
            for (std::size_t i = 0; i < a.size(); ++i)
                if (m.blocked(a.x[i], a.y[i], 0.85f * p.radius))
                {
                    std::printf("agent %zu u zidu: (%.3f, %.3f), korak %d\n", i, a.x[i], a.y[i], steps);
                    std::exit(1);
                }
            reached = goalReachedCount(a, 0.25f);
        }
        std::printf("kosi zidovi: %zu/%zu na cilju za %d koraka\n", reached, sc.agents.size(), steps);
        CHECK(reached == sc.agents.size());
    }

    // tanka kosa prepreka (uza od celije prema vrhovima): navigacijsko polje
    // ne smije voditi kroz nju. Start iznad, cilj ispod tankog dijela; tacka
    // koja prati polje mora zaobici vrh (35, 3) i nikad ne udje u prepreku.
    {
        const Map m = mustRaster(mustParsePoly(
            "size 40 20\nspace 0 0 40 0 40 20 0 20\nobstacle 5 15  35 3  20 10\n"));
        const float sx = 28.f, sy = 4.f, gx = 28.f, gy = 10.f;
        CHECK(!m.blocked(sx, sy) && !m.blocked(gx, gy));
        NavFields nf;
        const std::vector<int> t = nf.build(m, {gx}, {gy}, 0.3f);
        float x = sx, y = sy;
        bool ok = false;
        for (int s = 0; s < 4000 && !ok; ++s)
        {
            const float dx = gx - x, dy = gy - y, d = std::sqrt(dx * dx + dy * dy);
            if (d < 0.25f) { ok = true; break; }
            float ox, oy;
            if (!nf.steer(t[0], x, y, ox, oy)) { ox = dx / d; oy = dy / d; }
            const float l = std::fmin(0.25f, d);
            for (int k = 1; k <= 5; ++k)   // pod-koraci: prepreka je mjestimicno tanja od koraka
                if (m.blocked(x + ox * l * k / 5.f, y + oy * l * k / 5.f))
                {
                    std::printf("tanka prepreka: polje vodi kroz zid kod (%.2f, %.2f)\n", x, y);
                    std::exit(1);
                }
            x += ox * l; y += oy * l;
        }
        CHECK(ok);
    }

    std::printf("test_polymap OK\n");
    return 0;
}
