// Fill out your copyright notice in the Description page of Project Settings.

#include "SDTChaseGroupSubsystem.h"

#include "BehaviorTree/BlackboardComponent.h"
#include "GameFramework/Character.h"
#include "Kismet/GameplayStatics.h"
#include "NavigationSystem.h"
#include "SDTAIController.h"
#include "SDTBlackboardKeys.h"
#include "SDTPursuitStrategy.h"
#include "SDTUtils.h"

namespace
{
    const TCHAR *GroupModeName(ESDTGroupMode Mode)
    {
        switch (Mode)
        {
        case ESDTGroupMode::Scatter:
            return TEXT("Scatter");
        case ESDTGroupMode::Chase:
            return TEXT("Chase");
        case ESDTGroupMode::Flee:
            return TEXT("Flee");
        default:
            return TEXT("?");
        }
    }
}

void USDTChaseGroupSubsystem::Initialize(FSubsystemCollectionBase &Collection)
{
    Super::Initialize(Collection);

    constexpr int32 RoleCount = static_cast<int32>(ESDTPursuitRole::Count);
    Groups.SetNum(RoleCount);

    for (int32 i = 0; i < RoleCount; ++i)
    {
        FSDTPursuitGroup &Group = Groups[i];
        Group.Role = static_cast<ESDTPursuitRole>(i);

        switch (Group.Role)
        {
        case ESDTPursuitRole::Direct:
            Group.Strategy = NewObject<USDTDirectStrategy>(this);
            break;
        case ESDTPursuitRole::Predictive:
            Group.Strategy = NewObject<USDTPredictiveStrategy>(this);
            break;
        case ESDTPursuitRole::Flanker:
            Group.Strategy = NewObject<USDTFlankerStrategy>(this);
            break;
        case ESDTPursuitRole::DistanceKeeper:
            Group.Strategy = NewObject<USDTDistanceKeeperStrategy>(this);
            break;
        default:
            break;
        }
    }
}

bool USDTChaseGroupSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
    // Game and PIE only: no ticking manager in editor preview worlds.
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId USDTChaseGroupSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(USDTChaseGroupSubsystem, STATGROUP_Tickables);
}

void USDTChaseGroupSubsystem::Tick(float DeltaTime)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(USDTChaseGroupSubsystem_Tick);

    const UWorld *World = GetWorld();
    if (!World)
    {
        return;
    }

    const float Now = World->GetTimeSeconds();
    UpdateMode(Now);

    if (Mode != ESDTGroupMode::Chase || Groups.IsEmpty())
    {
        return;
    }

    // Staggered refresh: one group per slice, so each group is refreshed
    // every ObjectiveUpdateInterval seconds (~5 Hz) and the cost is spread.
    const float Slice = ObjectiveUpdateInterval / Groups.Num();
    ObjectiveAccumulator = FMath::Min(ObjectiveAccumulator + DeltaTime, ObjectiveUpdateInterval);

    while (ObjectiveAccumulator >= Slice)
    {
        ObjectiveAccumulator -= Slice;
        UpdateGroupObjective(Groups[NextGroupToUpdate], Now);
        NextGroupToUpdate = (NextGroupToUpdate + 1) % Groups.Num();
    }
}

ESDTPursuitRole USDTChaseGroupSubsystem::RegisterAgent(ASDTAIController &Controller)
{
    if (const FSDTPursuitGroup *Existing = FindGroup(Controller))
    {
        return Existing->Role;
    }

    constexpr int32 RoleCount = static_cast<int32>(ESDTPursuitRole::Count);
    const ESDTPursuitRole Role = static_cast<ESDTPursuitRole>(NextPursuitRoleIndex % RoleCount);
    ++NextPursuitRoleIndex;

    FSDTPursuitGroup &Group = Groups[static_cast<int32>(Role)];
    Group.Members.Add(&Controller);
    if (!Group.Leader.IsValid())
    {
        Group.Leader = &Controller;
    }

    UE_LOG(LogTemp, Log, TEXT("TP3 Groupe | %s inscrit, role %s%s"),
           *Controller.GetName(), *UEnum::GetValueAsString(Role),
           Group.Leader.Get() == &Controller ? TEXT(" (chef)") : TEXT(""));

    return Role;
}

void USDTChaseGroupSubsystem::ReportPlayerSeen(const FVector &Location, const FVector &Velocity, float Now)
{
    // Discarded, not deferred: a sighting during the cooldown must not start
    // a chase the moment it ends. The chase needs a fresh sighting after it.
    if (IsInDeathCooldown(Now))
    {
        return;
    }

    LastKnownPlayerLocation = Location;
    LastKnownPlayerVelocity = Velocity;
    LastSightingTime = Now;

    // Enter chase on this very sighting rather than on the next tick.
    UpdateMode(Now);
}

void USDTChaseGroupSubsystem::OnPlayerDeath(float Now)
{
    LastPlayerDeathTime = Now;
    ForgetPlayer(TEXT("joueur mort"));
    UpdateMode(Now);
}

void USDTChaseGroupSubsystem::OnAgentDied(ASDTAIController &Controller)
{
    FSDTPursuitGroup *Group = FindGroup(Controller);
    if (!Group || Group->Leader.Get() != &Controller)
    {
        return;
    }

    // The agent respawns at its start point and stays in its group,
    // but it gives up leadership to a member that is still in the fight.
    ElectLeader(*Group, &Controller);

    UE_LOG(LogTemp, Log, TEXT("TP3 Groupe | chef %s mort, nouveau chef %s"),
           *Controller.GetName(),
           Group->Leader.IsValid() ? *Group->Leader->GetName() : TEXT("aucun"));

    // The flanker's objective depends on the Direct leader: refresh now, not in 0.2 s.
    if (Mode == ESDTGroupMode::Chase)
    {
        if (const UWorld *World = GetWorld())
        {
            UpdateAllObjectives(World->GetTimeSeconds());
        }
    }
}

TOptional<FVector> USDTChaseGroupSubsystem::GetLastKnownPlayerLocation() const
{
    const UWorld *World = GetWorld();
    if (World && HasRecentSighting(World->GetTimeSeconds()))
    {
        return LastKnownPlayerLocation;
    }
    return {};
}

TOptional<FVector> USDTChaseGroupSubsystem::GetGroupObjective(const ASDTAIController &Controller) const
{
    const FSDTPursuitGroup *Group = FindGroup(Controller);
    if (Mode == ESDTGroupMode::Chase && Group && Group->bHasObjective)
    {
        return Group->Objective;
    }
    return {};
}

USDTPursuitStrategy *USDTChaseGroupSubsystem::GetStrategy(ESDTPursuitRole Role) const
{
    const int32 Index = static_cast<int32>(Role);
    return Groups.IsValidIndex(Index) ? Groups[Index].Strategy.Get() : nullptr;
}

bool USDTChaseGroupSubsystem::IsLeader(const ASDTAIController &Controller) const
{
    const FSDTPursuitGroup *Group = FindGroup(Controller);
    return Group && Group->Leader.Get() == &Controller;
}

void USDTChaseGroupSubsystem::GetGroupMateDestinations(
    const ASDTAIController &Controller, TArray<FVector> &OutPoints) const
{
    const FSDTPursuitGroup *Group = FindGroup(Controller);
    if (!Group)
    {
        return;
    }

    for (const TWeakObjectPtr<ASDTAIController> &WeakMate : Group->Members)
    {
        const ASDTAIController *Mate = WeakMate.Get();
        if (!Mate || Mate == &Controller || !Mate->GetPawn())
        {
            continue;
        }

        const UBlackboardComponent *Blackboard = Mate->GetBlackboardComponent();
        if (Blackboard && Blackboard->IsVectorValueSet(SDTBlackboardKeys::PursuitTarget))
        {
            OutPoints.Add(Blackboard->GetValueAsVector(SDTBlackboardKeys::PursuitTarget));
        }
        else
        {
            OutPoints.Add(Mate->GetPawn()->GetActorLocation());
        }
    }
}

FSDTPursuitGroup *USDTChaseGroupSubsystem::FindGroup(const ASDTAIController &Controller)
{
    return const_cast<FSDTPursuitGroup *>(
        static_cast<const USDTChaseGroupSubsystem *>(this)->FindGroup(Controller));
}

const FSDTPursuitGroup *USDTChaseGroupSubsystem::FindGroup(const ASDTAIController &Controller) const
{
    // O(1): the controller flags itself as assigned only after RegisterAgent added
    // it to the group of its role, so no membership scan is needed. (The scan ran
    // several times per frame per agent: O(N^2) per frame in total.)
    if (!Controller.IsPursuitRoleAssigned())
    {
        return nullptr;
    }

    const int32 Index = static_cast<int32>(Controller.GetPursuitRole());
    return Groups.IsValidIndex(Index) ? &Groups[Index] : nullptr;
}

bool USDTChaseGroupSubsystem::HasRecentSighting(float Now) const
{
    return LastKnownPlayerLocation.IsSet() && LastSightingTime > LastPlayerDeathTime && Now - LastSightingTime <= PlayerMemoryDuration;
}

void USDTChaseGroupSubsystem::UpdateMode(float Now)
{
    ESDTGroupMode NewMode = ESDTGroupMode::Scatter;
    if (SDTUtils::IsPlayerPoweredUp(GetWorld()))
    {
        NewMode = ESDTGroupMode::Flee;
    }
    else if (!IsInDeathCooldown(Now) && HasRecentSighting(Now))
    {
        NewMode = ESDTGroupMode::Chase;
    }

    if (NewMode == Mode)
    {
        return;
    }

    UE_LOG(LogTemp, Log, TEXT("TP3 Groupe | mode %s -> %s"), GroupModeName(Mode), GroupModeName(NewMode));
    Mode = NewMode;

    if (Mode == ESDTGroupMode::Chase)
    {
        // Fresh objectives for every group as soon as the chase starts.
        UpdateAllObjectives(Now);
        ObjectiveAccumulator = 0.f;
    }
    else
    {
        for (FSDTPursuitGroup &Group : Groups)
        {
            Group.bHasObjective = false;
        }
    }
}

void USDTChaseGroupSubsystem::ForgetPlayer(const TCHAR *Reason)
{
    UE_LOG(LogTemp, Log, TEXT("TP3 Groupe | position du joueur oubliee (%s)"), Reason);
    LastKnownPlayerLocation.Reset();
    LastKnownPlayerVelocity = FVector::ZeroVector;
}

void USDTChaseGroupSubsystem::UpdateAllObjectives(float Now)
{
    // Direct first: its leader is the flanker's reference.
    for (FSDTPursuitGroup &Group : Groups)
    {
        UpdateGroupObjective(Group, Now);
    }
}

void USDTChaseGroupSubsystem::UpdateGroupObjective(FSDTPursuitGroup &Group, float Now)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(USDTChaseGroupSubsystem_UpdateGroupObjective);

    Group.Members.RemoveAll([](const TWeakObjectPtr<ASDTAIController> &Member)
                            { return !Member.IsValid(); });

    if (!Group.Leader.IsValid() || !Group.Leader->GetPawn())
    {
        ElectLeader(Group);
    }

    if (!Group.Strategy || Group.Members.IsEmpty() || !LastKnownPlayerLocation.IsSet())
    {
        Group.bHasObjective = false;
        return;
    }

    FSDTStrategyContext Context;
    Context.PlayerLocation = LastKnownPlayerLocation.GetValue();
    Context.PlayerVelocity = LastKnownPlayerVelocity;
    Context.SightingAge = Now - LastSightingTime;

    const FSDTPursuitGroup &DirectGroup = Groups[static_cast<int32>(ESDTPursuitRole::Direct)];
    if (const ASDTAIController *DirectLeader = DirectGroup.Leader.Get())
    {
        if (const APawn *LeaderPawn = DirectLeader->GetPawn())
        {
            Context.bHasDirectLeader = true;
            Context.DirectLeaderLocation = LeaderPawn->GetActorLocation();
        }
    }

    FVector Sum = FVector::ZeroVector;
    int32 Count = 0;
    for (const TWeakObjectPtr<ASDTAIController> &Member : Group.Members)
    {
        if (const APawn *Pawn = Member.IsValid() ? Member->GetPawn() : nullptr)
        {
            Sum += Pawn->GetActorLocation();
            ++Count;
        }
    }
    if (Count > 0)
    {
        Context.bHasGroupCentroid = true;
        Context.GroupCentroid = Sum / Count;
    }

    const FVector RawObjective = Group.Strategy->ComputeObjective(Context);
    Group.Objective = ProjectObjectiveOnNavmesh(RawObjective, Context.PlayerLocation);
    Group.bHasObjective = true;
}

void USDTChaseGroupSubsystem::ElectLeader(FSDTPursuitGroup &Group, const ASDTAIController *Excluded)
{
    // Closest member to the player's last known position, otherwise the first valid one.
    ASDTAIController *Best = nullptr;
    double BestDistSq = TNumericLimits<double>::Max();

    for (const TWeakObjectPtr<ASDTAIController> &WeakMember : Group.Members)
    {
        ASDTAIController *Member = WeakMember.Get();
        const APawn *Pawn = Member ? Member->GetPawn() : nullptr;
        if (!Pawn || Member == Excluded)
        {
            continue;
        }

        const double DistSq = LastKnownPlayerLocation.IsSet()
                                  ? FVector::DistSquared(Pawn->GetActorLocation(), LastKnownPlayerLocation.GetValue())
                                  : 0.0;

        if (!Best || DistSq < BestDistSq)
        {
            Best = Member;
            BestDistSq = DistSq;
        }
    }

    // A group of one keeps its (respawned) leader.
    Group.Leader = Best ? Best : const_cast<ASDTAIController *>(Excluded);
}

FVector USDTChaseGroupSubsystem::ProjectObjectiveOnNavmesh(const FVector &Objective, const FVector &Fallback) const
{
    UWorld *World = GetWorld();
    UNavigationSystemV1 *NavSys = World ? Cast<UNavigationSystemV1>(World->GetNavigationSystem()) : nullptr;
    if (!NavSys)
    {
        return Objective;
    }

    // Predicted points often land in walls: walk back toward the player until one projects.
    const FVector Extent(150.f, 150.f, 300.f);
    static constexpr float Steps[] = {1.f, 0.75f, 0.5f, 0.25f};

    for (const float Alpha : Steps)
    {
        FNavLocation Projected;
        const FVector Candidate = FMath::Lerp(Fallback, Objective, Alpha);
        if (NavSys->ProjectPointToNavigation(Candidate, Projected, Extent))
        {
            return Projected.Location;
        }
    }

    return Fallback;
}
