#include "navfield.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <queue>
#include <utility>
#ifdef _OPENMP
#include <omp.h>
#endif

namespace crowd
{
    namespace
    {
        constexpr float INF = 1e30f;
        const int DX[8] = {1, -1, 0, 0, 1, 1, -1, -1};
        const int DY[8] = {0, 0, 1, -1, 1, -1, 1, -1};

        // k >= 4 je dijagonala: zabrani rezanje kroz ugao zida
        bool move_ok(const Map& m, int x, int y, int k)
        {
            const int nx = x + DX[k], ny = y + DY[k];
            if (m.isWall(nx, ny)) return false;
            if (k >= 4 && (m.isWall(nx, y) || m.isWall(x, ny))) return false;
            if (m.crossesWall(x, y, k)) return false;   // tacni zid izmedju centara
            return true;
        }

        // Udaljenost (u svjetskim jedinicama) od centra celije do najblize celije zida.
        // Kod exact mape se dodatno uzima tacna udaljenost do segmenata zida
        // (+ pola celije, jer dijkstra oduzima pola celije za "lice" zida), da
        // i prepreka tanja od celije dobije penalizaciju u okolini `reach`.
        std::vector<float> wall_distance(const Map& m, float reach)
        {
            const int W = m.w, H = m.h;
            std::vector<int> d(static_cast<std::size_t>(W) * H, -1);
            std::queue<int> q;
            for (int i = 0; i < W * H; ++i)
                if (m.wall[i]) { d[i] = 0; q.push(i); }
            while (!q.empty())
            {
                const int i = q.front(); q.pop();
                const int x = i % W, y = i / W;
                for (int k = 0; k < 8; ++k)
                {
                    const int nx = x + DX[k], ny = y + DY[k];
                    if (nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                    const int j = ny * W + nx;
                    if (d[j] >= 0) continue;
                    d[j] = d[i] + 1;
                    q.push(j);
                }
            }
            std::vector<float> out(d.size());
            for (std::size_t i = 0; i < d.size(); ++i)
                out[i] = static_cast<float>(d[i]) * m.cell;
            if (!m.exact) return out;

            const float c = m.cell;
            const int pad = static_cast<int>(std::ceil(reach / c)) + 1;
            for (const Segment& s : m.segments)
            {
                const int x0 = std::max(0, static_cast<int>(std::floor(std::fmin(s.a.x, s.b.x) / c)) - pad);
                const int x1 = std::min(W - 1, static_cast<int>(std::floor(std::fmax(s.a.x, s.b.x) / c)) + pad);
                const int y0 = std::max(0, static_cast<int>(std::floor(std::fmin(s.a.y, s.b.y) / c)) - pad);
                const int y1 = std::min(H - 1, static_cast<int>(std::floor(std::fmax(s.a.y, s.b.y) / c)) + pad);
                const Vec2 e = s.b - s.a;
                const float L2 = lengthSq(e);
                for (int cy = y0; cy <= y1; ++cy)
                    for (int cx = x0; cx <= x1; ++cx)
                    {
                        const std::size_t i = static_cast<std::size_t>(cy) * W + cx;
                        if (m.wall[i]) continue;
                        const Vec2 p{(cx + 0.5f) * c, (cy + 0.5f) * c};
                        const float t = L2 > 1e-12f ? std::clamp(dot(p - s.a, e) / L2, 0.f, 1.f) : 0.f;
                        const float dd = std::sqrt(lengthSq(p - (s.a + e * t))) + 0.5f * c;
                        if (dd < out[i]) out[i] = dd;
                    }
            }
            return out;
        }

        using QE = std::pair<float, int>;
        using MinQueue = std::priority_queue<QE, std::vector<QE>, std::greater<QE>>;

        // Dijkstra sa vise izvora (cost[izvor] = 0 vec postavljen i izvori u pq).
        // in(j) ogranicava pretragu (npr. samo celije komponente);
        // cost_of(j) -> referenca na cijenu celije j.
        template <class In, class Cost>
        void dijkstra(const Map& m, MinQueue& pq, const std::vector<float>& wd,
                      float margin, In in, Cost cost_of)
        {
            // penalizacija celija blizu zida (udaljenost do LICA zida)
            auto pen = [&](int idx) {
                const float d = wd[idx] - 0.5f * m.cell;
                return d >= margin ? 1.f : 1.f + 2.f * (1.f - d / margin);
            };
            while (!pq.empty())
            {
                const auto [c, i] = pq.top(); pq.pop();
                if (c > cost_of(i)) continue;
                const int x = i % m.w, y = i / m.w;
                for (int k = 0; k < 8; ++k)
                {
                    if (!move_ok(m, x, y, k)) continue;
                    const int j = (y + DY[k]) * m.w + (x + DX[k]);
                    if (!in(j)) continue;
                    const float step = (k < 4 ? 1.f : 1.41421356f) * m.cell;
                    const float nc = c + step * pen(j);
                    float& cj = cost_of(j);
                    if (nc < cj) { cj = nc; pq.push({nc, j}); }
                }
            }
        }

        // smjer = ponderisan zbir jedinicnih vektora prema jeftinijim susjedima,
        // kvantizovan u int8 (x127); (0, 0) ako nema jeftinijeg susjeda
        template <class In, class Cost>
        void cell_direction(const Map& m, int i, In in, Cost cost_of,
                            std::int8_t& qx, std::int8_t& qy)
        {
            const int x = i % m.w, y = i / m.w;
            const float ci = cost_of(i);
            float sx = 0.f, sy = 0.f;
            for (int k = 0; k < 8; ++k)
            {
                if (!move_ok(m, x, y, k)) continue;
                const int j = (y + DY[k]) * m.w + (x + DX[k]);
                if (!in(j)) continue;
                const float gain = ci - cost_of(j);
                if (gain <= 0.f) continue;
                const float len = (k < 4) ? 1.f : 1.41421356f;
                sx += gain * DX[k] / len;
                sy += gain * DY[k] / len;
            }
            const float l = std::sqrt(sx * sx + sy * sy);
            qx = qy = 0;
            if (l > 1e-6f)
            {
                qx = static_cast<std::int8_t>(std::lround(127.f * sx / l));
                qy = static_cast<std::int8_t>(std::lround(127.f * sy / l));
            }
        }
    }

    std::vector<int> NavFields::build(const Map& m, const std::vector<float>& gx,
                                      const std::vector<float>& gy, float radius,
                                      NavProgress* progress)
    {
        w_ = m.w; h_ = m.h; cell_ = m.cell;
        const int ncell = w_ * h_;
        const float margin = 3.f * radius;
        const std::vector<float> wd = wall_distance(m, margin);

        // slobodne celije
        free_idx_.assign(static_cast<std::size_t>(ncell), -1);
        int nfree = 0;
        for (int i = 0; i < ncell; ++i)
            if (!m.wall[i]) free_idx_[i] = nfree++;

        // komponente: slobodne celije povezane unutar svog bloka
        comp_of_.assign(static_cast<std::size_t>(ncell), -1);
        comp_pos_.assign(static_cast<std::size_t>(ncell), -1);
        comp_start_.assign(1, 0);
        comp_cells_.clear();
        comp_cells_.reserve(static_cast<std::size_t>(nfree));
        for (int s = 0; s < ncell; ++s)
        {
            if (m.wall[s] || comp_of_[s] >= 0) continue;
            const int k = static_cast<int>(comp_start_.size()) - 1;
            const int bx = (s % w_) / BLOCK, by = (s / w_) / BLOCK;
            const std::size_t first = comp_cells_.size();
            comp_of_[s] = k;
            comp_cells_.push_back(s);
            for (std::size_t q = first; q < comp_cells_.size(); ++q)   // BFS
            {
                const int i = comp_cells_[q];
                const int x = i % w_, y = i / w_;
                for (int d = 0; d < 8; ++d)
                {
                    if (!move_ok(m, x, y, d)) continue;
                    const int nx = x + DX[d], ny = y + DY[d];
                    if (nx / BLOCK != bx || ny / BLOCK != by) continue;
                    const int j = ny * w_ + nx;
                    if (comp_of_[j] >= 0) continue;
                    comp_of_[j] = k;
                    comp_cells_.push_back(j);
                }
            }
            for (std::size_t q = first; q < comp_cells_.size(); ++q)
                comp_pos_[comp_cells_[q]] = static_cast<int>(q - first);
            comp_start_.push_back(static_cast<int>(comp_cells_.size()));
        }
        const int ncomp = static_cast<int>(comp_start_.size()) - 1;

        // cilj po agentu -> jedinstvene ciljne celije (target) i komponente (globalno polje)
        std::vector<int> cell_to_target(static_cast<std::size_t>(ncell), -1);
        std::vector<int> comp_to_field(static_cast<std::size_t>(ncomp), -1);
        std::vector<int> field_comp;
        std::vector<int> per_agent(gx.size(), -1);
        targets_.clear();
        for (std::size_t a = 0; a < gx.size(); ++a)
        {
            const int cx = std::clamp(static_cast<int>(std::floor(gx[a] / m.cell)), 0, w_ - 1);
            const int cy = std::clamp(static_cast<int>(std::floor(gy[a] / m.cell)), 0, h_ - 1);
            const int c = cy * w_ + cx;
            if (cell_to_target[c] < 0)
            {
                Target t;
                t.goal_cell = c;
                const int k = comp_of_[c];
                if (k >= 0)   // cilj u zidu ostaje bez polja (comp = field = -1): ide pravo
                {
                    if (comp_to_field[k] < 0)
                    {
                        comp_to_field[k] = static_cast<int>(field_comp.size());
                        field_comp.push_back(k);
                    }
                    t.comp = k;
                    t.field = comp_to_field[k];
                }
                cell_to_target[c] = static_cast<int>(targets_.size());
                targets_.push_back(std::move(t));
            }
            per_agent[a] = cell_to_target[c];
        }

        // globalna polja: nezavisna, svako pise samo svoj element -> paralelno
        const int nfield = static_cast<int>(field_comp.size());
        global_.assign(static_cast<std::size_t>(nfield), {});
        if (progress)
        {
            long long total = static_cast<long long>(nfield) * ncell;
            for (const Target& t : targets_)
                if (t.comp >= 0) total += comp_start_[t.comp + 1] - comp_start_[t.comp];
            progress->done = 0;
            progress->total = total;
            progress->fields_done = 0;
            progress->fields_total = nfield;
            progress->started = true;
        }
#pragma omp parallel
        {
            std::vector<float> cost(static_cast<std::size_t>(ncell));
            MinQueue pq;
            auto all = [](int) { return true; };
            auto cost_of = [&](int j) -> float& { return cost[static_cast<std::size_t>(j)]; };
#pragma omp for schedule(dynamic, 1)
            for (int f = 0; f < nfield; ++f)
            {
                const int k = field_comp[f];
                std::fill(cost.begin(), cost.end(), INF);
                for (int q = comp_start_[k]; q < comp_start_[k + 1]; ++q)
                {
                    cost[comp_cells_[q]] = 0.f;
                    pq.push({0.f, comp_cells_[q]});
                }
                dijkstra(m, pq, wd, margin, all, cost_of);

                std::vector<std::int8_t>& dir = global_[f];
                dir.assign(2 * static_cast<std::size_t>(nfree), 0);
                for (int i = 0; i < ncell; ++i)
                {
                    const int fi = free_idx_[i];
                    if (fi < 0) continue;
                    if (cost[i] >= INF) { dir[2 * fi] = DIR_NONE; continue; }
                    if (cost[i] == 0.f) continue;           // u komponenti cilja
                    cell_direction(m, i, all, cost_of, dir[2 * fi], dir[2 * fi + 1]);
                }
                if (progress)
                {
                    progress->done.fetch_add(ncell, std::memory_order_relaxed);
                    progress->fields_done.fetch_add(1, std::memory_order_relaxed);
                }
            }

            // lokalna polja: Dijkstra samo po celijama komponente (<= BLOCK^2)
            std::vector<float> lcost;
            const int ntarget = static_cast<int>(targets_.size());
#pragma omp for schedule(dynamic, 16)
            for (int ti = 0; ti < ntarget; ++ti)
            {
                Target& t = targets_[ti];
                const int k = t.comp;
                if (k < 0) continue;
                const int size = comp_start_[k + 1] - comp_start_[k];
                lcost.assign(static_cast<std::size_t>(size), INF);
                auto in = [&](int j) { return comp_of_[j] == k; };
                auto lcost_of = [&](int j) -> float& { return lcost[comp_pos_[j]]; };
                lcost[comp_pos_[t.goal_cell]] = 0.f;
                pq.push({0.f, t.goal_cell});
                dijkstra(m, pq, wd, margin, in, lcost_of);

                t.dir.assign(2 * static_cast<std::size_t>(size), 0);
                for (int q = comp_start_[k]; q < comp_start_[k + 1]; ++q)
                {
                    const int i = comp_cells_[q], p = q - comp_start_[k];
                    if (i == t.goal_cell) continue;
                    cell_direction(m, i, in, lcost_of, t.dir[2 * p], t.dir[2 * p + 1]);
                }
                if (progress) progress->done.fetch_add(size, std::memory_order_relaxed);
            }
        }
        return per_agent;
    }

    bool NavFields::dir_at(const Target& t, int c, float& dx, float& dy) const
    {
        std::int8_t qx, qy;
        if (comp_of_[c] == t.comp)
        {
            const int p = comp_pos_[c];
            qx = t.dir[2 * p]; qy = t.dir[2 * p + 1];
        }
        else
        {
            const int fi = free_idx_[c];
            if (fi < 0) return false;                          // zid
            const std::vector<std::int8_t>& g = global_[t.field];
            qx = g[2 * fi]; qy = g[2 * fi + 1];
            if (qx == DIR_NONE) return false;                  // nedostizno
        }
        dx = qx * (1.f / 127.f);
        dy = qy * (1.f / 127.f);
        return true;
    }

    bool NavFields::steer(int ti, float x, float y, float& ox, float& oy) const
    {
        const Target& t = targets_[static_cast<std::size_t>(ti)];
        const int cx = static_cast<int>(std::floor(x / cell_));
        const int cy = static_cast<int>(std::floor(y / cell_));
        if (t.field < 0 || cy * w_ + cx == t.goal_cell) return false;

        // bilinearno izgladjen smjer iz 4 susjedna centra celija
        const float fx = x / cell_ - 0.5f, fy = y / cell_ - 0.5f;
        const int x0 = static_cast<int>(std::floor(fx));
        const int y0 = static_cast<int>(std::floor(fy));
        const float tx = fx - x0, ty = fy - y0;
        float sx = 0.f, sy = 0.f, ws = 0.f;
        for (int j = 0; j < 2; ++j)
            for (int i = 0; i < 2; ++i)
            {
                const int ccx = x0 + i, ccy = y0 + j;
                if (ccx < 0 || ccy < 0 || ccx >= w_ || ccy >= h_) continue;
                float dx, dy;
                if (!dir_at(t, ccy * w_ + ccx, dx, dy)) continue;
                const float wt = (i ? tx : 1.f - tx) * (j ? ty : 1.f - ty);
                sx += dx * wt; sy += dy * wt; ws += wt;
            }
        // Kod mape sa tacnim zidovima agent moze biti u celiji ciji je centar
        // u zidu (uz kosi zid), a sva 4 okolna centra nevalidna. Tada ide prema
        // centru najblize validne celije u okolini 5x5. Kod .txt mapa agent je
        // uvijek u slobodnoj celiji, pa se ovo tamo ne desava.
        if (ws <= 0.f && (cx < 0 || cy < 0 || cx >= w_ || cy >= h_ || free_idx_[cy * w_ + cx] < 0))
        {
            float best = INF;
            for (int j = -2; j <= 2; ++j)
                for (int i = -2; i <= 2; ++i)
                {
                    const int ccx = cx + i, ccy = cy + j;
                    if (ccx < 0 || ccy < 0 || ccx >= w_ || ccy >= h_) continue;
                    float dx, dy;
                    if (!dir_at(t, ccy * w_ + ccx, dx, dy)) continue;
                    const float px = (ccx + 0.5f) * cell_ - x, py = (ccy + 0.5f) * cell_ - y;
                    const float d2 = px * px + py * py;
                    if (d2 < best) { best = d2; sx = px; sy = py; ws = 1.f; }
                }
        }
        const float l = std::sqrt(sx * sx + sy * sy);
        if (ws <= 0.f || l < 1e-6f) return false;
        ox = sx / l; oy = sy / l;
        return true;
    }

    bool NavFields::cell_dir(int ti, int c, float& dx, float& dy) const
    {
        const Target& t = targets_[static_cast<std::size_t>(ti)];
        if (t.field < 0 || !dir_at(t, c, dx, dy)) return false;
        return dx != 0.f || dy != 0.f;
    }

    std::size_t NavFields::bytes() const noexcept
    {
        std::size_t b = 0;
        for (const auto& g : global_) b += g.size();
        for (const auto& t : targets_) b += t.dir.size() + sizeof(Target);
        return b;
    }
}
