#pragma once

#include "CoreMinimal.h"
#include "Perception/AIPerceptionTypes.h"

class AFGCreature;
class UAIPerceptionComponent;

// One sight listener per multiplier group. Each creature keeps its own brain,
// movement, pathfinding, damage, and action state.
class FFactoryLiveGroupPerception
{
public:
    void AddCreature(const FGuid& GroupId, AFGCreature& Creature);
    void Process();
    void Reset();

private:
    struct FMember
    {
        TWeakObjectPtr<AFGCreature> Creature;
        TWeakObjectPtr<UAIPerceptionComponent> Perception;
        bool bDisabledSight = false;
    };

    struct FSharedStimulus
    {
        TWeakObjectPtr<AActor> Source;
        FAIStimulus Stimulus;
    };

    struct FGroup
    {
        TArray<FMember> Members;
        TWeakObjectPtr<AFGCreature> Leader;
        TArray<FSharedStimulus> Visible;
        TArray<FSharedStimulus> Pending;
        double NextUpdate = 0.0;
        int32 Cursor = 0;
        bool bBatchActive = false;
    };

    void Restore(FMember& Member);
    void BeginBatch(FGroup& Group, double Now);
    void ProcessMember(FGroup& Group, FMember& Member);

    TMap<FGuid, FGroup> Groups;
    TArray<FGuid> Order;
    int32 NextGroup = 0;
};
