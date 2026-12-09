#pragma once

#include <cmath>

namespace FactoryLiveAIChunks
{
    // Distance to the closest point of a 2D chunk, in centimetres. Using the
    // whole chunk keeps creatures active conservatively at its near edge.
    inline double DistanceSquared(double X, double Y, double PlayerX, double PlayerY, double Size)
    {
        const double MinX = std::floor(X / Size) * Size;
        const double MinY = std::floor(Y / Size) * Size;
        const auto AxisDistance = [Size](double Player, double Min)
        {
            if (Player < Min) return Min - Player;
            if (Player > Min + Size) return Player - (Min + Size);
            return 0.0;
        };
        const double DX = AxisDistance(PlayerX, MinX);
        const double DY = AxisDistance(PlayerY, MinY);
        return DX * DX + DY * DY;
    }
}
