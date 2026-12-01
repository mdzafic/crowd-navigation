#include "metrics.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace crowd
{
    std::size_t overlapCount(const Agents& state, float agent_radius)
    {
        std::size_t count = 0;
        const float diameter2 = 4.0f * agent_radius * agent_radius;
        for (std::size_t i = 0; i < state.size(); ++i)
            for (std::size_t j = i + 1; j < state.size(); ++j)
            {
                const float dx = state.x[i] - state.x[j];
                const float dy = state.y[i] - state.y[j];
                if (dx * dx + dy * dy < diameter2)
                    ++count;
            }
        return count;
    }

    float minPairDistance(const Agents& state)
    {
        if (state.size() < 2)
            return std::numeric_limits<float>::infinity();

        float min_distance2 = std::numeric_limits<float>::infinity();
        for (std::size_t i = 0; i < state.size(); ++i)
            for (std::size_t j = i + 1; j < state.size(); ++j)
            {
                const float dx = state.x[i] - state.x[j];
                const float dy = state.y[i] - state.y[j];
                min_distance2 = std::min(min_distance2, dx * dx + dy * dy);
            }
        return std::sqrt(min_distance2);
    }

    void pairStats(const Agents& state, float agent_radius, float range,
                   std::size_t& overlaps, float& min_dist)
    {
        overlaps = 0;
        min_dist = std::numeric_limits<float>::infinity();
        const std::size_t n = state.size();
        if (n < 2) return;

        float x0 = state.x[0], x1 = x0, y0 = state.y[0], y1 = y0;
        for (std::size_t i = 1; i < n; ++i)
        {
            x0 = std::min(x0, state.x[i]); x1 = std::max(x1, state.x[i]);
            y0 = std::min(y0, state.y[i]); y1 = std::max(y1, state.y[i]);
        }
        // broj celija ogranicen na ~4N da mreza ne bude ogromna za rijetke agente
        float cs = range;
        const double cells = (double(x1 - x0) / cs + 1.0) * (double(y1 - y0) / cs + 1.0);
        if (cells > 4.0 * double(n)) cs *= static_cast<float>(std::sqrt(cells / (4.0 * double(n))));
        const int W = static_cast<int>((x1 - x0) / cs) + 1;
        const int H = static_cast<int>((y1 - y0) / cs) + 1;
        auto cx = [&](float x) { return std::min(W - 1, static_cast<int>((x - x0) / cs)); };
        auto cy = [&](float y) { return std::min(H - 1, static_cast<int>((y - y0) / cs)); };

        // CSR: agenti sortirani po celiji (counting sort)
        std::vector<int> start(static_cast<std::size_t>(W) * H + 1, 0), ids(n);
        for (std::size_t i = 0; i < n; ++i) ++start[cy(state.y[i]) * W + cx(state.x[i]) + 1];
        for (std::size_t c = 1; c < start.size(); ++c) start[c] += start[c - 1];
        std::vector<int> fill(start.begin(), start.end() - 1);
        for (std::size_t i = 0; i < n; ++i)
            ids[fill[cy(state.y[i]) * W + cx(state.x[i])]++] = static_cast<int>(i);

        const float diameter2 = 4.0f * agent_radius * agent_radius;
        float best2 = std::numeric_limits<float>::infinity();
        for (std::size_t i = 0; i < n; ++i)
        {
            const int ax = cx(state.x[i]), ay = cy(state.y[i]);
            for (int yy = std::max(0, ay - 1); yy <= std::min(H - 1, ay + 1); ++yy)
                for (int xx = std::max(0, ax - 1); xx <= std::min(W - 1, ax + 1); ++xx)
                    for (int q = start[yy * W + xx]; q < start[yy * W + xx + 1]; ++q)
                    {
                        const std::size_t j = static_cast<std::size_t>(ids[q]);
                        if (j <= i) continue;   // svaki par jednom
                        const float dx = state.x[i] - state.x[j];
                        const float dy = state.y[i] - state.y[j];
                        const float d2 = dx * dx + dy * dy;
                        if (d2 < diameter2) ++overlaps;
                        if (d2 < best2) best2 = d2;
                    }
        }
        if (best2 < cs * cs) min_dist = std::sqrt(best2);   // cs >= range
    }

    std::size_t goalReachedCount(const Agents& state, float eps)
    {
        const float eps2 = eps * eps;
        std::size_t count = 0;
        for (std::size_t i = 0; i < state.size(); ++i)
        {
            const float dx = state.gx[i] - state.x[i];
            const float dy = state.gy[i] - state.y[i];
            if (dx * dx + dy * dy <= eps2)
                ++count;
        }
        return count;
    }

    float maxSpeed(const Agents& state)
    {
        float max_speed2 = 0.0f;
        for (std::size_t i = 0; i < state.size(); ++i)
            max_speed2 = std::max(max_speed2,
                                  state.vx[i] * state.vx[i] + state.vy[i] * state.vy[i]);
        return std::sqrt(max_speed2);
    }

    float averageSpeed(const Agents& state)
    {
        if (state.size() == 0)
            return 0.0f;

        float total_speed = 0.0f;
        for (std::size_t i = 0; i < state.size(); ++i)
            total_speed += std::sqrt(state.vx[i] * state.vx[i] + state.vy[i] * state.vy[i]);
        return total_speed / static_cast<float>(state.size());
    }

    float averageDistanceToGoal(const Agents& state)
    {
        if (state.size() == 0)
            return 0.0f;

        float total_distance = 0.0f;
        for (std::size_t i = 0; i < state.size(); ++i)
        {
            const float dx = state.gx[i] - state.x[i];
            const float dy = state.gy[i] - state.y[i];
            total_distance += std::sqrt(dx * dx + dy * dy);
        }
        return total_distance / static_cast<float>(state.size());
    }
}
