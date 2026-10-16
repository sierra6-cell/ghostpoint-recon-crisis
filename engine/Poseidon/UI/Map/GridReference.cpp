#include <Poseidon/UI/Map/GridReference.hpp>

#include <cmath>
#include <cstdio>

namespace Poseidon::GridReference
{
int SquareIndex(float coord, float step, int modulus)
{
    int i = static_cast<int>(std::floor(coord / step));
    int m = i % modulus;
    return m < 0 ? m + modulus : m;
}

void Format6(float worldX, float worldZ, char* out)
{
    int easting = SquareIndex(worldX, SquareSize, 1000);
    int northing = SquareIndex(worldZ, SquareSize, 1000);
    std::snprintf(out, 7, "%03d%03d", easting, northing);
}

void FormatAxisLabel(int index, float step, char* out)
{
    if (step >= MajorSize)
    {
        int i = index % 100;
        std::snprintf(out, 4, "%02d", i < 0 ? i + 100 : i);
    }
    else
    {
        int i = index % 1000;
        std::snprintf(out, 4, "%03d", i < 0 ? i + 1000 : i);
    }
}

float LineStep(float pixelsPerMetre, float minPixels)
{
    return SquareSize * pixelsPerMetre >= minPixels ? SquareSize : MajorSize;
}
} // namespace Poseidon::GridReference
