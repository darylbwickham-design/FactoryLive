#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace FactoryLiveCrowdAI
{
    struct FCandidate
    {
        int Record;
        double DistanceSquared;
        bool bCurrentChunk;

        bool operator<(const FCandidate& Other) const
        {
            if (bCurrentChunk != Other.bCurrentChunk) return bCurrentChunk;
            if (DistanceSquared != Other.DistanceSquared) return DistanceSquared < Other.DistanceSquared;
            return Record < Other.Record;
        }
    };

    inline bool TryCandidate(int Record, double X, double Y, double Z, double PlayerX, double PlayerY,
        double PlayerZ, double ChunkSize, double Radius, bool bActive, FCandidate& Out)
    {
        const double DX = X - PlayerX, DY = Y - PlayerY, DZ = Z - PlayerZ;
        const double Distance = DX * DX + DY * DY + DZ * DZ;
        const double Reach = Radius + (bActive ? 400.0 : 0.0);
        if (Distance > Reach * Reach) return false;
        const bool bCurrentChunk = std::floor(X / ChunkSize) == std::floor(PlayerX / ChunkSize) &&
            std::floor(Y / ChunkSize) == std::floor(PlayerY / ChunkSize);
        // Prefer retaining an incumbent over switching repeatedly between nearly equal distances.
        Out = {Record, Distance * (bActive ? 0.81 : 1.0), bCurrentChunk};
        return true;
    }

    inline void KeepClosest(std::vector<FCandidate>& Candidates, const FCandidate& New, std::size_t Limit)
    {
        if (Limit == 0) return;
        if (Candidates.size() == Limit)
        {
            if (!(New < Candidates.front())) return;
            std::pop_heap(Candidates.begin(), Candidates.end());
            Candidates.back() = New;
        }
        else Candidates.push_back(New);
        std::push_heap(Candidates.begin(), Candidates.end());
    }
}
