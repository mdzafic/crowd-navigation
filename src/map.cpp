#include "map.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace crowd
{
    bool Map::isWall(int cx, int cy) const noexcept
    {
        if (cx < 0 || cy < 0 || cx >= w || cy >= h)
            return true;
        return wall[static_cast<std::size_t>(cy) * w + cx] != 0;
    }

    bool Map::freeAt(float x, float y) const noexcept
    {
        if (!(x >= 0.f && y >= 0.f && x <= widthWorld() && y <= heightWorld()))
            return false;
        bool in = false;
        for (const auto& p : free_polys)
            if (pointInPolygon(p, x, y)) { in = true; break; }
        if (!in) return false;
        for (const auto& p : obstacle_polys)
            if (pointInPolygon(p, x, y)) return false;
        return true;
    }

    bool Map::blocked(float x, float y) const noexcept
    {
        if (exact) return !freeAt(x, y);
        return isWall(static_cast<int>(std::floor(x / cell)),
                      static_cast<int>(std::floor(y / cell)));
    }
    bool Map::blocked(float x, float y, float r) const noexcept
    {
        if (exact)
        {
            // centar u slobodnom prostoru i krug ne dodiruje nijednu ivicu
            // -> cijeli krug je u slobodnom prostoru
            if (!freeAt(x, y)) return true;
            const Vec2 p{x, y};
            for (const Segment& s : segments)
            {
                const Vec2 e = s.b - s.a;
                const float l2 = lengthSq(e);
                const float t = l2 > 1e-12f ? std::clamp(dot(p - s.a, e) / l2, 0.f, 1.f) : 0.f;
                if (lengthSq(p - (s.a + e * t)) < r * r) return true;
            }
            return false;
        }
        const int x0 = static_cast<int>(std::floor((x - r) / cell));
        const int x1 = static_cast<int>(std::floor((x + r) / cell));
        const int y0 = static_cast<int>(std::floor((y - r) / cell));
        const int y1 = static_cast<int>(std::floor((y + r) / cell));
        for (int cy = y0; cy <= y1; ++cy)
            for (int cx = x0; cx <= x1; ++cx)
            {
                if (!isWall(cx, cy)) continue;
                const float qx = std::fmin(std::fmax(x, cx * cell), (cx + 1) * cell);
                const float qy = std::fmin(std::fmax(y, cy * cell), (cy + 1) * cell);
                const float dx = x - qx, dy = y - qy;
                if (dx * dx + dy * dy < r * r) return true;
            }
        return false;
    }

    namespace
    {
        void buildSegments(Map& m)
        {
            // TODO: spajanje kolinearnih segmenata (smanjuje broj za 5-10x).
            m.segments.clear();
            const float c = m.cell;
            for (int cy = 0; cy < m.h; ++cy)
                for (int cx = 0; cx < m.w; ++cx)
                {
                    if (!m.isWall(cx, cy)) continue;
                    const float x0 = cx * c, x1 = (cx + 1) * c;
                    const float y0 = cy * c, y1 = (cy + 1) * c;

                    // slobodan susjed = unutar mape i nije zid
                    const auto freeCell = [&](int x, int y) {
                        return x >= 0 && y >= 0 && x < m.w && y < m.h && !m.isWall(x, y);
                    };
                    // orijentacija: det(b-a, p-a) > 0 za slobodnu stranu
                    if (freeCell(cx, cy - 1)) m.segments.push_back({{x1, y0}, {x0, y0}}); // gore
                    if (freeCell(cx, cy + 1)) m.segments.push_back({{x0, y1}, {x1, y1}}); // dolje
                    if (freeCell(cx - 1, cy)) m.segments.push_back({{x0, y0}, {x0, y1}}); // lijevo
                    if (freeCell(cx + 1, cy)) m.segments.push_back({{x1, y1}, {x1, y0}}); // desno
                }

            // Slobodna celija na rubu mape granici sa zidom izvan mape, pa i tu
            // treba segment. Kod .txt mapa rub je uvijek '#', pa ovo nista ne
            // dodaje; bitno je za mape iz poligona koji idu do ruba.
            for (int cy = 0; cy < m.h; ++cy)
                for (int cx = 0; cx < m.w; ++cx)
                {
                    if (m.isWall(cx, cy)) continue;
                    const float x0 = cx * c, x1 = (cx + 1) * c;
                    const float y0 = cy * c, y1 = (cy + 1) * c;
                    if (cy == 0)       m.segments.push_back({{x0, y0}, {x1, y0}});   // gornji rub
                    if (cy == m.h - 1) m.segments.push_back({{x1, y1}, {x0, y1}});   // donji rub
                    if (cx == 0)       m.segments.push_back({{x0, y1}, {x0, y0}});   // lijevi rub
                    if (cx == m.w - 1) m.segments.push_back({{x1, y0}, {x1, y1}});   // desni rub
                }
        }
    }

    bool Map::parse(const std::string& text, Map& out, std::string& err, float cell)
    {
        std::vector<std::string> rows;
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line))
        {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            rows.push_back(line);
        }
        while (!rows.empty() && rows.back().empty()) rows.pop_back();

        if (rows.empty()) { err = "mapa je prazna"; return false; }
        const std::size_t width = rows[0].size();
        if (width == 0) { err = "prvi red je prazan"; return false; }

        Map m;
        m.w = static_cast<int>(width);
        m.h = static_cast<int>(rows.size());
        m.cell = cell;
        const std::size_t n = width * rows.size();
        m.wall.assign(n, 0);
        m.spawn.assign(n, 0);
        m.goal.assign(n, 0);

        std::size_t spawnCount = 0, goalCount = 0;
        for (std::size_t y = 0; y < rows.size(); ++y)
        {
            if (rows[y].size() != width)
            {
                err = "red " + std::to_string(y + 1) + " ima drugaèiju dužinu";
                return false;
            }
            for (std::size_t x = 0; x < width; ++x)
            {
                const std::size_t i = y * width + x;
                switch (rows[y][x])
                {
                    case '#': m.wall[i] = 1; break;
                    case '.': break;
                    case 'S': m.spawn[i] = 1; ++spawnCount; break;
                    case 'G': m.goal[i] = 1; ++goalCount; break;
                    default:
                        err = std::string("nepoznat znak '") + rows[y][x] + "' u redu " +
                              std::to_string(y + 1) + ", koloni " + std::to_string(x + 1);
                        return false;
                }
            }
        }
        if (spawnCount == 0) { err = "mapa nema S æelija"; return false; }
        if (goalCount == 0)  { err = "mapa nema G æelija"; return false; }

        buildSegments(m);
        out = std::move(m);
        return true;
    }

    bool Map::load(const std::string& path, Map& out, std::string& err, float cell)
    {
        if (path.size() > 5 && path.compare(path.size() - 5, 5, ".poly") == 0)
        {
            PolyMap pm;
            if (!PolyMap::load(path, pm, err)) return false;
            return rasterize(pm, out, err);
        }
        std::ifstream f(path);
        if (!f) { err = "ne mogu otvoriti " + path; return false; }
        std::stringstream ss;
        ss << f.rdbuf();
        return parse(ss.str(), out, err, cell);
    }

    // ---------------- PolyMap ----------------

    bool PolyMap::parse(const std::string& text, PolyMap& out, std::string& err)
    {
        PolyMap pm;
        bool have_size = false;
        std::istringstream in(text);
        std::string line;
        int ln = 0;
        while (std::getline(in, line))
        {
            ++ln;
            const std::string at = "red " + std::to_string(ln) + ": ";
            if (const std::size_t hash = line.find('#'); hash != std::string::npos)
                line.erase(hash);
            for (char& ch : line)
                if (ch == ',' || ch == ';' || ch == '\t' || ch == '\r') ch = ' ';
            std::istringstream ls(line);
            std::string key;
            if (!(ls >> key)) continue;

            std::vector<float> v;
            for (std::string tok; ls >> tok;)
            {
                char* end = nullptr;
                const float f = std::strtof(tok.c_str(), &end);
                if (end == tok.c_str() || *end != '\0' || !std::isfinite(f))
                {
                    err = at + "neispravan broj '" + tok + "'";
                    return false;
                }
                v.push_back(f);
            }

            if (key == "size")
            {
                if (v.size() != 2 || !(v[0] > 0.f) || !(v[1] > 0.f))
                {
                    err = at + "size ocekuje dva broja W H > 0";
                    return false;
                }
                pm.width = v[0];
                pm.height = v[1];
                have_size = true;
                continue;
            }
            if (key == "cell")
            {
                if (v.size() != 1 || !(v[0] > 0.f))
                {
                    err = at + "cell ocekuje jedan broj > 0";
                    return false;
                }
                pm.cell = v[0];
                continue;
            }

            PolyShape s;
            if (key == "space")         s.kind = PolyKind::Space;
            else if (key == "obstacle") s.kind = PolyKind::Obstacle;
            else if (key == "spawn" || key == "goal") continue;   // stari format, ignorise se
            else
            {
                err = at + "nepoznata naredba '" + key + "'";
                return false;
            }
            if (v.size() % 2 != 0 || v.size() < 6)
            {
                err = at + "poligon treba bar 3 tacke (parovi x y)";
                return false;
            }
            for (std::size_t i = 0; i < v.size(); i += 2)
                s.pts.push_back({v[i], v[i + 1]});
            pm.shapes.push_back(std::move(s));
        }
        if (!have_size) { err = "nedostaje red 'size W H'"; return false; }
        out = std::move(pm);
        return true;
    }

    bool PolyMap::load(const std::string& path, PolyMap& out, std::string& err)
    {
        std::ifstream f(path);
        if (!f) { err = "ne mogu otvoriti " + path; return false; }
        std::stringstream ss;
        ss << f.rdbuf();
        if (!parse(ss.str(), out, err)) { err = path + ": " + err; return false; }
        return true;
    }

    std::string PolyMap::toText() const
    {
        static const char* const names[] = {"space", "obstacle"};
        std::ostringstream o;
        o << "# crowd-navigation: mapa zadana poligonima (metri, x udesno, y prema dolje)\n";
        o << "size " << width << ' ' << height << '\n';
        o << "cell " << cell << '\n';
        for (const PolyShape& s : shapes)
        {
            o << names[static_cast<int>(s.kind)];
            for (const Vec2& q : s.pts) o << "  " << q.x << ' ' << q.y;
            o << '\n';
        }
        return o.str();
    }

    bool PolyMap::save(const std::string& path, std::string& err) const
    {
        std::ofstream f(path, std::ios::binary);
        if (!f) { err = "ne mogu pisati u " + path; return false; }
        f << toText();
        if (!f) { err = "greska pri pisanju u " + path; return false; }
        return true;
    }

    bool pointInPolygon(const std::vector<Vec2>& poly, float x, float y) noexcept
    {
        bool in = false;
        const std::size_t n = poly.size();
        for (std::size_t i = 0, j = n - 1; i < n; j = i++)
        {
            const Vec2 a = poly[i], b = poly[j];
            if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x)
                in = !in;
        }
        return in;
    }

    namespace
    {
        // Tacne ivice slobodnog prostora (exact mapa): svaka ivica poligona (i
        // ruba mape) se sijece na mjestima gdje je sijeku druge ivice; komad
        // ostaje zid samo ako je s jedne strane slobodno, a s druge nije.
        // Orijentacija kao u buildSegments: slobodna strana ima det > 0.
        void buildExactSegments(Map& m)
        {
            std::vector<Segment> edges;
            auto add_poly = [&](const std::vector<Vec2>& p) {
                for (std::size_t i = 0; i < p.size(); ++i)
                    edges.push_back({p[i], p[(i + 1) % p.size()]});
            };
            for (const auto& p : m.free_polys) add_poly(p);
            for (const auto& p : m.obstacle_polys) add_poly(p);
            const float W = m.widthWorld(), H = m.heightWorld();
            add_poly({{0.f, 0.f}, {W, 0.f}, {W, H}, {0.f, H}});

            m.segments.clear();
            std::set<std::pair<std::pair<long, long>, std::pair<long, long>>> seen;
            auto key = [](Vec2 v) {
                return std::pair<long, long>{std::lround(v.x * 1e4f), std::lround(v.y * 1e4f)};
            };
            for (const Segment& e : edges)
            {
                const Vec2 d = e.b - e.a;
                const float L2 = lengthSq(d);
                if (L2 < 1e-12f) continue;
                const float L = std::sqrt(L2);

                std::vector<float> ts = {0.f, 1.f};
                for (const Segment& f : edges)
                {
                    const Vec2 fd = f.b - f.a;
                    const float den = det(d, fd);
                    if (std::fabs(den) > 1e-9f)
                    {
                        const float t = det(f.a - e.a, fd) / den;
                        const float u = det(f.a - e.a, d) / den;
                        if (t > 0.f && t < 1.f && u >= -1e-6f && u <= 1.f + 1e-6f)
                            ts.push_back(t);
                    }
                    // krajevi druge ivice koji leze na ovoj (preklapanja, T-spojevi)
                    for (const Vec2 q : {f.a, f.b})
                    {
                        const float t = dot(q - e.a, d) / L2;
                        if (t > 0.f && t < 1.f && std::fabs(det(d, q - e.a)) / L < 1e-4f)
                            ts.push_back(t);
                    }
                }
                std::sort(ts.begin(), ts.end());

                const Vec2 n{-d.y / L, d.x / L};   // strana sa det > 0
                const float eps = 1e-3f;
                for (std::size_t k = 0; k + 1 < ts.size(); ++k)
                {
                    if ((ts[k + 1] - ts[k]) * L < 1e-4f) continue;
                    const Vec2 p0 = e.a + d * ts[k], p1 = e.a + d * ts[k + 1];
                    const Vec2 mid = (p0 + p1) * 0.5f;
                    const bool fl = m.freeAt(mid.x + n.x * eps, mid.y + n.y * eps);
                    const bool fr = m.freeAt(mid.x - n.x * eps, mid.y - n.y * eps);
                    if (fl == fr) continue;
                    const Segment s = fl ? Segment{p0, p1} : Segment{p1, p0};
                    if (seen.insert({key(s.a), key(s.b)}).second)
                        m.segments.push_back(s);
                }
            }
        }
    }

    std::vector<Vec2> triangulate(const std::vector<Vec2>& poly)
    {
        std::vector<Vec2> out;
        const int n = static_cast<int>(poly.size());
        if (n < 3) return out;
        float area = 0.f;
        for (int i = 0; i < n; ++i)
            area += det(poly[i], poly[(i + 1) % n]);
        std::vector<int> v(n);
        for (int i = 0; i < n; ++i) v[i] = area > 0.f ? i : n - 1 - i;   // det > 0 za "ispupcene" uglove

        auto inside_tri = [](Vec2 p, Vec2 a, Vec2 b, Vec2 c) {
            const float d1 = det(b - a, p - a), d2 = det(c - b, p - b), d3 = det(a - c, p - c);
            return d1 >= 0.f && d2 >= 0.f && d3 >= 0.f;
        };
        while (v.size() > 3)
        {
            const int m = static_cast<int>(v.size());
            bool cut = false;
            for (int i = 0; i < m && !cut; ++i)
            {
                const int ia = v[(i + m - 1) % m], ib = v[i], ic = v[(i + 1) % m];
                const Vec2 a = poly[ia], b = poly[ib], c = poly[ic];
                if (det(b - a, c - a) <= 1e-9f) continue;        // konkavan ili ravan ugao
                bool ear = true;
                for (int j = 0; j < m && ear; ++j)
                {
                    const int q = v[j];
                    if (q == ia || q == ib || q == ic) continue;
                    if (inside_tri(poly[q], a, b, c)) ear = false;
                }
                if (!ear) continue;
                out.push_back(a); out.push_back(b); out.push_back(c);
                v.erase(v.begin() + i);
                cut = true;
            }
            if (!cut) return out;   // samopresijecajuci ili degenerisan poligon
        }
        out.push_back(poly[v[0]]); out.push_back(poly[v[1]]); out.push_back(poly[v[2]]);
        return out;
    }

    namespace
    {
        // segmenti p0-p1 i q0-q1 se sijeku ili dodiruju
        bool segmentsTouch(Vec2 p0, Vec2 p1, Vec2 q0, Vec2 q1)
        {
            constexpr float eps = 1e-6f;
            const Vec2 r = p1 - p0, s = q1 - q0;
            const float d1 = det(r, q0 - p0), d2 = det(r, q1 - p0);
            const float d3 = det(s, p0 - q0), d4 = det(s, p1 - q0);
            if ((d1 > eps && d2 > eps) || (d1 < -eps && d2 < -eps)) return false;
            if ((d3 > eps && d4 > eps) || (d3 < -eps && d4 < -eps)) return false;
            if (std::fabs(d1) <= eps && std::fabs(d2) <= eps)   // kolinearni
            {
                const float L2 = lengthSq(r);
                if (L2 < 1e-12f) return false;
                const float t0 = dot(q0 - p0, r) / L2, t1 = dot(q1 - p0, r) / L2;
                return std::fmax(t0, t1) >= 0.f && std::fmin(t0, t1) <= 1.f;
            }
            return true;
        }

        // Map::cross: za svaki segment zida provjeri poteze iz celija cija su
        // centri blizu segmenta (potez je dug najvise sqrt(2) celije).
        void buildCrossMask(Map& m)
        {
            m.cross.assign(static_cast<std::size_t>(m.w) * m.h, 0);
            const float c = m.cell;
            for (const Segment& s : m.segments)
            {
                const int x0 = std::max(0, static_cast<int>(std::floor(std::fmin(s.a.x, s.b.x) / c)) - 1);
                const int x1 = std::min(m.w - 1, static_cast<int>(std::floor(std::fmax(s.a.x, s.b.x) / c)) + 1);
                const int y0 = std::max(0, static_cast<int>(std::floor(std::fmin(s.a.y, s.b.y) / c)) - 1);
                const int y1 = std::min(m.h - 1, static_cast<int>(std::floor(std::fmax(s.a.y, s.b.y) / c)) + 1);
                const Vec2 e = s.b - s.a;
                const float L2 = lengthSq(e);
                for (int cy = y0; cy <= y1; ++cy)
                    for (int cx = x0; cx <= x1; ++cx)
                    {
                        const Vec2 p{(cx + 0.5f) * c, (cy + 0.5f) * c};
                        const float t = L2 > 1e-12f ? std::clamp(dot(p - s.a, e) / L2, 0.f, 1.f) : 0.f;
                        if (lengthSq(p - (s.a + e * t)) > 2.1f * c * c) continue;
                        std::uint8_t& bits = m.cross[static_cast<std::size_t>(cy) * m.w + cx];
                        for (int k = 0; k < 8; ++k)
                        {
                            const int nx = cx + NB_DX[k], ny = cy + NB_DY[k];
                            if (nx < 0 || ny < 0 || nx >= m.w || ny >= m.h) continue;
                            const Vec2 q{(nx + 0.5f) * c, (ny + 0.5f) * c};
                            if (segmentsTouch(p, q, s.a, s.b))
                                bits = static_cast<std::uint8_t>(bits | (1u << k));
                        }
                    }
            }
        }
    }

    bool rasterize(const PolyMap& pm, Map& out, std::string& err)
    {
        if (!(pm.width > 0.f && pm.height > 0.f)) { err = "velicina mape mora biti > 0"; return false; }
        if (!(pm.cell > 0.f)) { err = "velicina celije mora biti > 0"; return false; }
        const double wc = std::ceil(pm.width / pm.cell - 1e-4);
        const double hc = std::ceil(pm.height / pm.cell - 1e-4);
        if (wc * hc > 16e6) { err = "previse celija (smanji mapu ili povecaj cell)"; return false; }

        bool any_space = false;
        struct Box { float x0, y0, x1, y1; };
        std::vector<Box> box;
        for (const PolyShape& s : pm.shapes)
        {
            if (s.pts.size() < 3) { err = "poligon ima manje od 3 tacke"; return false; }
            any_space |= s.kind == PolyKind::Space;
            Box b{s.pts[0].x, s.pts[0].y, s.pts[0].x, s.pts[0].y};
            for (const Vec2& q : s.pts)
            {
                b.x0 = std::fmin(b.x0, q.x); b.x1 = std::fmax(b.x1, q.x);
                b.y0 = std::fmin(b.y0, q.y); b.y1 = std::fmax(b.y1, q.y);
            }
            box.push_back(b);
        }
        if (!any_space) { err = "nema nijednog poligona prostora (space)"; return false; }

        Map m;
        m.w = static_cast<int>(wc);
        m.h = static_cast<int>(hc);
        m.cell = pm.cell;
        const std::size_t n = static_cast<std::size_t>(m.w) * m.h;
        m.wall.assign(n, 1);
        m.spawn.assign(n, 0);
        m.goal.assign(n, 0);

        m.exact = true;
        for (const PolyShape& s : pm.shapes)
        {
            if (s.kind == PolyKind::Space)    m.free_polys.push_back(s.pts);
            if (s.kind == PolyKind::Obstacle) m.obstacle_polys.push_back(s.pts);
        }

        std::size_t nfree = 0;
        for (int cy = 0; cy < m.h; ++cy)
            for (int cx = 0; cx < m.w; ++cx)
            {
                const float px = (cx + 0.5f) * m.cell, py = (cy + 0.5f) * m.cell;
                bool space = false, obstacle = false;
                for (std::size_t k = 0; k < pm.shapes.size(); ++k)
                {
                    const Box& b = box[k];
                    if (px < b.x0 || px > b.x1 || py < b.y0 || py > b.y1) continue;
                    if (!pointInPolygon(pm.shapes[k].pts, px, py)) continue;
                    if (pm.shapes[k].kind == PolyKind::Space) space = true;
                    else obstacle = true;
                }
                if (!space || obstacle) continue;
                const std::size_t i = static_cast<std::size_t>(cy) * m.w + cx;
                m.wall[i] = 0;
                m.spawn[i] = m.goal[i] = 1;
                ++nfree;
            }
        if (nfree == 0)  { err = "nijedna celija nije slobodna (prostor je premali ili prekriven preprekama)"; return false; }

        buildExactSegments(m);
        buildCrossMask(m);
        out = std::move(m);
        return true;
    }
}
