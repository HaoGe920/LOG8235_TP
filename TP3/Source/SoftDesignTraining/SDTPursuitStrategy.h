#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "SDTPursuitRole.h"
#include "SDTPursuitStrategy.generated.h"

class UEnvQuery;

// Everything a strategy needs to compute its group objective.
// Built by the group manager from the team's shared knowledge of the player.
struct FSDTStrategyContext
{
    FVector PlayerLocation = FVector::ZeroVector; // last known position (LKP)
    FVector PlayerVelocity = FVector::ZeroVector; // velocity at the last sighting
    float   SightingAge = 0.f;                    // seconds since the last sighting

    bool    bHasDirectLeader = false;             // leader of the Direct group, for the flanker
    FVector DirectLeaderLocation = FVector::ZeroVector;

    bool    bHasGroupCentroid = false;            // average position of this group's members
    FVector GroupCentroid = FVector::ZeroVector;

    // Dead reckoning: last known position extrapolated by LookAhead seconds
    // past "now", capped at MaxDistance from the last known position.
    FVector DeadReckoning(float LookAhead, float MaxDistance) const
    {
        FVector Offset = PlayerVelocity * (SightingAge + LookAhead);
        Offset.Z = 0.f; // ignore jumps/falls: stay on the player's floor
        return PlayerLocation + Offset.GetClampedToMaxSize2D(MaxDistance);
    }
};

// Base class of the per-group pursuit strategies. One instance per group,
// owned by the group manager, and given to each agent's blackboard
// (key "PursuitStrategy") so the behavior tree nodes can read it.
UCLASS(Abstract)
class SOFTDESIGNTRAINING_API USDTPursuitStrategy : public UObject
{
    GENERATED_BODY()

public:
    // Group objective, before navmesh projection. Called ~5 times per second per group.
    virtual FVector ComputeObjective(const FSDTStrategyContext& Context) const
        PURE_VIRTUAL(USDTPursuitStrategy::ComputeObjective, return Context.PlayerLocation;);

    // What the agent does when it gets close to the player.
    UPROPERTY(EditAnywhere, Category = "Pursuit")
    ESDTCloseRangeBehavior CloseRangeBehavior = ESDTCloseRangeBehavior::DirectChase;

    // Close range starts below Enter and ends above Exit (hysteresis).
    UPROPERTY(EditAnywhere, Category = "Pursuit")
    float CloseRangeEnterDistance = 350.f;

    UPROPERTY(EditAnywhere, Category = "Pursuit")
    float CloseRangeExitDistance = 500.f;

    // Optional EQS query replacing the one set on the behavior tree service.
    UPROPERTY(EditAnywhere, Category = "Pursuit")
    TObjectPtr<UEnvQuery> SlotQueryOverride;
};

// Targets the player's last known position.
UCLASS()
class SOFTDESIGNTRAINING_API USDTDirectStrategy : public USDTPursuitStrategy
{
    GENERATED_BODY()

public:
    virtual FVector ComputeObjective(const FSDTStrategyContext& Context) const override;
};

// Targets the player's dead reckoning point.
UCLASS()
class SOFTDESIGNTRAINING_API USDTPredictiveStrategy : public USDTPursuitStrategy
{
    GENERATED_BODY()

public:
    virtual FVector ComputeObjective(const FSDTStrategyContext& Context) const override;

    UPROPERTY(EditAnywhere, Category = "Pursuit")
    float LookAhead = 1.f;

    UPROPERTY(EditAnywhere, Category = "Pursuit")
    float MaxPredictionDistance = 800.f;
};

// Doubles the vector from the Direct group's leader to a short dead reckoning
// point, so it arrives from the side opposite the Direct group.
UCLASS()
class SOFTDESIGNTRAINING_API USDTFlankerStrategy : public USDTPursuitStrategy
{
    GENERATED_BODY()

public:
    virtual FVector ComputeObjective(const FSDTStrategyContext& Context) const override;

    UPROPERTY(EditAnywhere, Category = "Pursuit")
    float PivotLookAhead = 0.5f;

    UPROPERTY(EditAnywhere, Category = "Pursuit")
    float MaxPredictionDistance = 600.f;

    // 2 = the leader -> pivot vector is doubled.
    UPROPERTY(EditAnywhere, Category = "Pursuit")
    float VectorScale = 2.f;

    // Caps how far past the pivot the objective can be.
    UPROPERTY(EditAnywhere, Category = "Pursuit")
    float MaxFlankDistance = 1000.f;
};

// Stays on a ring of fixed radius around the player, on the group's side.
// Falls back to collectible wandering when it gets too close.
UCLASS()
class SOFTDESIGNTRAINING_API USDTDistanceKeeperStrategy : public USDTPursuitStrategy
{
    GENERATED_BODY()

public:
    USDTDistanceKeeperStrategy();

    virtual FVector ComputeObjective(const FSDTStrategyContext& Context) const override;

    UPROPERTY(EditAnywhere, Category = "Pursuit")
    float KeepDistance = 900.f;
};
