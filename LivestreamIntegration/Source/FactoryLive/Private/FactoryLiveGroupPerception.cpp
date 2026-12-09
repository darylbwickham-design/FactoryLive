#include "FactoryLiveGroupPerception.h"

#include "AI/FGCreatureController.h"
#include "Creature/FGCreature.h"
#include "FGCharacterPlayer.h"
#include "FGHealthComponent.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense.h"
#include "Perception/AISense_Sight.h"

namespace
{
    constexpr int32 MembersPerFrame = 96;
    constexpr int32 GroupsPerFrame = 8;
    constexpr double UpdateInterval = 0.5;

    bool IsDeadPioneer(AActor* Actor)
    {
        const auto* Pioneer = Cast<AFGCharacterPlayer>(Actor);
        return Pioneer && Pioneer->GetHealthComponent() && Pioneer->GetHealthComponent()->IsDead();
    }

    UAIPerceptionComponent* GetPerception(AFGCreature* Creature)
    {
        auto* Controller = IsValid(Creature) ? Cast<AFGCreatureController>(Creature->GetController()) : nullptr;
        return IsValid(Controller) ? Controller->GetAIPerceptionComponent() : nullptr;
    }
}

void FFactoryLiveGroupPerception::AddCreature(const FGuid& GroupId, AFGCreature& Creature)
{
    if (!GroupId.IsValid() || !IsValid(&Creature)) return;
    FGroup* Group = Groups.Find(GroupId);
    if (!Group)
    {
        Order.Add(GroupId);
        Group = &Groups.Add(GroupId);
    }
    if (Group->Members.ContainsByPredicate([&Creature](const FMember& Member) { return Member.Creature.Get() == &Creature; }))
        return;
    FMember Member;
    Member.Creature = &Creature;
    Group->Members.Add(MoveTemp(Member));
}

void FFactoryLiveGroupPerception::Restore(FMember& Member)
{
    if (Member.bDisabledSight)
    {
        if (auto* Perception = Member.Perception.Get())
        {
            if (!Perception->IsSenseEnabled(UAISense_Sight::StaticClass()))
                Perception->SetSenseEnabled(UAISense_Sight::StaticClass(), true);
        }
    }
    Member.bDisabledSight = false;
    Member.Perception.Reset();
}

void FFactoryLiveGroupPerception::BeginBatch(FGroup& Group, double Now)
{
    AFGCreature* Leader = Group.Leader.Get();
    if (!IsValid(Leader) || !Leader->IsAliveAndWell() || !IsValid(GetPerception(Leader)))
    {
        Leader = nullptr;
        const FAISenseID SightId = UAISense::GetSenseID(UAISense_Sight::StaticClass());
        for (FMember& Member : Group.Members)
        {
            AFGCreature* Candidate = Member.Creature.Get();
            if (!IsValid(Candidate) || !Candidate->IsAliveAndWell() || !IsValid(GetPerception(Candidate))) continue;
            Restore(Member);
            UAIPerceptionComponent* CandidateSense = GetPerception(Candidate);
            if (!SightId.IsValid() || !CandidateSense->GetSenseConfig(SightId) ||
                !CandidateSense->IsSenseEnabled(UAISense_Sight::StaticClass())) continue;
            Leader = Candidate;
            break;
        }
        Group.Leader = Leader;
    }

    Group.Pending.Reset();
    UAIPerceptionComponent* LeaderSense = GetPerception(Leader);
    const FAISenseID SightId = UAISense::GetSenseID(UAISense_Sight::StaticClass());
    const bool bLeaderSight = IsValid(LeaderSense) && SightId.IsValid() &&
        LeaderSense->GetSenseConfig(SightId) && LeaderSense->IsSenseEnabled(UAISense_Sight::StaticClass());
    if (bLeaderSight)
    {
        TArray<AActor*> Actors;
        LeaderSense->GetCurrentlyPerceivedActors(UAISense_Sight::StaticClass(), Actors);
        TArray<FSharedStimulus> Visible;
        for (AActor* Actor : Actors)
        {
            if (!IsValid(Actor) || IsDeadPioneer(Actor) || Actor->IsPendingKillPending()) continue;
            const FActorPerceptionInfo* Info = LeaderSense->GetActorInfo(*Actor);
            if (!Info) continue;
            for (const FAIStimulus& Stimulus : Info->LastSensedStimuli)
            {
                if (Stimulus.Type != SightId || !Stimulus.IsActive()) continue;
                FSharedStimulus Shared;
                Shared.Source = Actor;
                Shared.Stimulus = Stimulus;
                Shared.Stimulus.SetStimulusAge(0.0f);
                Visible.Add(Shared);
                Group.Pending.Add(Shared);
                break;
            }
        }
        for (const FSharedStimulus& Previous : Group.Visible)
        {
            if (!Previous.Source.IsValid() || Visible.ContainsByPredicate([&Previous](const FSharedStimulus& Current) { return Current.Source == Previous.Source; })) continue;
            FSharedStimulus Lost = Previous;
            Lost.Stimulus.MarkNoLongerSensed();
            Lost.Stimulus.SetStimulusAge(0.0f);
            Group.Pending.Add(Lost);
        }
        Group.Visible = MoveTemp(Visible);
    }
    else
    {
        Group.Visible.Reset();
        Group.Leader.Reset();
    }
    Group.Cursor = 0;
    Group.bBatchActive = true;
    Group.NextUpdate = Now + UpdateInterval;
}

void FFactoryLiveGroupPerception::ProcessMember(FGroup& Group, FMember& Member)
{
    AFGCreature* Creature = Member.Creature.Get();
    UAIPerceptionComponent* Perception = GetPerception(Creature);
    if (!Group.Leader.IsValid() || Creature == Group.Leader.Get() || !IsValid(Creature) ||
        !Creature->IsAliveAndWell() || !IsValid(Perception))
    {
        Restore(Member);
        return;
    }
    if (Member.Perception.Get() != Perception) Restore(Member);
    const FAISenseID SightId = UAISense::GetSenseID(UAISense_Sight::StaticClass());
    if (!SightId.IsValid() || !Perception->GetSenseConfig(SightId)) return;
    if (!Member.bDisabledSight)
    {
        if (!Perception->IsSenseEnabled(UAISense_Sight::StaticClass())) return;
        Member.Perception = Perception;
        Member.bDisabledSight = true;
        Perception->SetSenseEnabled(UAISense_Sight::StaticClass(), false);
    }

    const FVector ReceiverLocation = Creature->GetActorLocation();
    bool bRegistered = false;
    for (const FSharedStimulus& Shared : Group.Pending)
    {
        AActor* Source = Shared.Source.Get();
        if (!IsValid(Source) || Shared.Stimulus.Type != SightId) continue;
        FAIStimulus Stimulus = Shared.Stimulus;
        // A batch may span the entire respawn. Send a loss if its old target died.
        if (Stimulus.WasSuccessfullySensed() && IsDeadPioneer(Source)) Stimulus.MarkNoLongerSensed();
        Stimulus.ReceiverLocation = ReceiverLocation;
        Perception->RegisterStimulus(Source, Stimulus);
        bRegistered = true;
    }
    if (bRegistered) Perception->ProcessStimuli();
}

void FFactoryLiveGroupPerception::Process()
{
    if (Order.IsEmpty()) return;
    const double Now = FPlatformTime::Seconds();
    const double Deadline = Now + 0.001;
    int32 Budget = MembersPerFrame;
    int32 Visits = FMath::Min(GroupsPerFrame, Order.Num());
    while (!Order.IsEmpty() && Visits-- > 0 && Budget > 0 && FPlatformTime::Seconds() < Deadline)
    {
        if (NextGroup >= Order.Num()) NextGroup = 0;
        const FGuid Id = Order[NextGroup];
        FGroup* Group = Groups.Find(Id);
        if (!Group)
        {
            Order.RemoveAt(NextGroup);
            continue;
        }
        if (!Group->bBatchActive && Now >= Group->NextUpdate) BeginBatch(*Group, Now);
        while (Group->bBatchActive && Group->Cursor < Group->Members.Num() &&
            Budget > 0 && FPlatformTime::Seconds() < Deadline)
        {
            ProcessMember(*Group, Group->Members[Group->Cursor++]);
            --Budget;
        }
        if (Group->Cursor >= Group->Members.Num())
        {
            Group->bBatchActive = false;
            Group->Members.RemoveAll([this](FMember& Member)
            {
                AFGCreature* Creature = Member.Creature.Get();
                if (IsValid(Creature) && Creature->IsAliveAndWell()) return false;
                Restore(Member);
                return true;
            });
        }
        if (Group->Members.IsEmpty())
        {
            Groups.Remove(Id);
            Order.RemoveAt(NextGroup);
            continue;
        }
        NextGroup = (NextGroup + 1) % Order.Num();
    }
}

void FFactoryLiveGroupPerception::Reset()
{
    for (auto& Pair : Groups)
        for (FMember& Member : Pair.Value.Members) Restore(Member);
    Groups.Reset();
    Order.Reset();
    NextGroup = 0;
}
