#pragma once

#include <cstddef>
#include "agents.hpp"

namespace crowd
{
    std::size_t overlapCount(const Agents& state, float agent_radius);
    float minPairDistance(const Agents& state);

    // Isto kao overlapCount + minPairDistance, ali preko uniformne mreze, O(N)
    // umjesto O(N^2) (za HUD vizualizatora). Mreza ima celije velicine >= `range`:
    // min udaljenost je tacna ako je < range (cesto i vise), inace se vraca +inf.
    // range mora biti >= 2 * agent_radius.
    void pairStats(const Agents& state, float agent_radius, float range,
                   std::size_t& overlaps, float& min_dist);
    std::size_t goalReachedCount(const Agents& state, float eps);
    float maxSpeed(const Agents& state);
    float averageSpeed(const Agents& state);
    float averageDistanceToGoal(const Agents& state);
}
