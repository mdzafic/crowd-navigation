#include "map.hpp"

#include <cmath>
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

    bool Map::blocked(float x, float y) const noexcept
    {
        return isWall(static_cast<int>(std::floor(x / cell)),
                      static_cast<int>(std::floor(y / cell)));
    }
    bool Map::blocked(float x, float y, float r) const noexcept
    {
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
            else if (key == "spawn")    s.kind = PolyKind::Spawn;
            else if (key == "goal")     s.kind = PolyKind::Goal;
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
        static const char* const names[] = {"space", "obstacle", "spawn", "goal"};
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

    bool rasterize(const PolyMap& pm, Map& out, std::string& err)
    {
        if (!(pm.width > 0.f && pm.height > 0.f)) { err = "velicina mape mora biti > 0"; return false; }
        if (!(pm.cell > 0.f)) { err = "velicina celije mora biti > 0"; return false; }
        const double wc = std::ceil(pm.width / pm.cell - 1e-4);
        const double hc = std::ceil(pm.height / pm.cell - 1e-4);
        if (wc * hc > 16e6) { err = "previse celija (smanji mapu ili povecaj cell)"; return false; }

        bool any_space = false, any_spawn = false, any_goal = false;
        struct Box { float x0, y0, x1, y1; };
        std::vector<Box> box;
        for (const PolyShape& s : pm.shapes)
        {
            if (s.pts.size() < 3) { err = "poligon ima manje od 3 tacke"; return false; }
            any_space |= s.kind == PolyKind::Space;
            any_spawn |= s.kind == PolyKind::Spawn;
            any_goal  |= s.kind == PolyKind::Goal;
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

        std::size_t nfree = 0, nspawn = 0, ngoal = 0;
        for (int cy = 0; cy < m.h; ++cy)
            for (int cx = 0; cx < m.w; ++cx)
            {
                const float px = (cx + 0.5f) * m.cell, py = (cy + 0.5f) * m.cell;
                bool space = false, obstacle = false, sp = false, gl = false;
                for (std::size_t k = 0; k < pm.shapes.size(); ++k)
                {
                    const Box& b = box[k];
                    if (px < b.x0 || px > b.x1 || py < b.y0 || py > b.y1) continue;
                    if (!pointInPolygon(pm.shapes[k].pts, px, py)) continue;
                    switch (pm.shapes[k].kind)
                    {
                        case PolyKind::Space:    space = true; break;
                        case PolyKind::Obstacle: obstacle = true; break;
                        case PolyKind::Spawn:    sp = true; break;
                        case PolyKind::Goal:     gl = true; break;
                    }
                }
                if (!space || obstacle) continue;
                const std::size_t i = static_cast<std::size_t>(cy) * m.w + cx;
                m.wall[i] = 0;
                ++nfree;
                if (!any_spawn || sp) { m.spawn[i] = 1; ++nspawn; }
                if (!any_goal || gl)  { m.goal[i] = 1;  ++ngoal; }
            }
        if (nfree == 0)  { err = "nijedna celija nije slobodna (prostor je premali ili prekriven preprekama)"; return false; }
        if (nspawn == 0) { err = "start oblast ne pokriva nijednu slobodnu celiju"; return false; }
        if (ngoal == 0)  { err = "ciljna oblast ne pokriva nijednu slobodnu celiju"; return false; }

        buildSegments(m);
        out = std::move(m);
        return true;
    }
}
