#include "solid_world.h"

#include <algorithm>
#include <cmath>

namespace Native
{
    // 827A7740
    SolidSteps StepsFor(float seconds, float longest, int32_t most)
    {
        constexpr float kShortest = 0x1.47ae14p-9f;
        const int32_t count = std::clamp(int32_t(std::ceil(seconds / longest)), 1, std::max(most, 1));
        const float each = seconds / float(count);
        return { count, each < kShortest ? kShortest : each < longest ? each : longest };
    }
}
