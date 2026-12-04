#include "SDTPursuitStrategy.h"

FVector USDTDirectStrategy::ComputeObjective(const FSDTStrategyContext& Context) const
{
    return Context.PlayerLocation;
}

FVector USDTPredictiveStrategy::ComputeObjective(const FSDTStrategyContext& Context) const
{
    return Context.DeadReckoning(LookAhead, MaxPredictionDistance);
}

FVector USDTFlankerStrategy::ComputeObjective(const FSDTStrategyContext& Context) const
{
    const FVector Pivot = Context.DeadReckoning(PivotLookAhead, MaxPredictionDistance);

    if (!Context.bHasDirectLeader)
    {
        // No Direct leader to flank from: behave like the predictive group.
        return Pivot;
    }

    // Leader + Scale * (Pivot - Leader), i.e. the part past the pivot is
    // (Scale - 1) * (Pivot - Leader), capped.
    FVector PastPivot = (Pivot - Context.DirectLeaderLocation) * (VectorScale - 1.f);
    PastPivot.Z = 0.f;
    return Pivot + PastPivot.GetClampedToMaxSize2D(MaxFlankDistance);
}

USDTDistanceKeeperStrategy::USDTDistanceKeeperStrategy()
{
    CloseRangeBehavior = ESDTCloseRangeBehavior::Wander;
    CloseRangeEnterDistance = KeepDistance * 0.65f;
    CloseRangeExitDistance = KeepDistance;
}

FVector USDTDistanceKeeperStrategy::ComputeObjective(const FSDTStrategyContext& Context) const
{
    // Ring point on the side where the group already is, so it does not cross the player.
    FVector Side = Context.bHasGroupCentroid
        ? (Context.GroupCentroid - Context.PlayerLocation).GetSafeNormal2D()
        : FVector::ZeroVector;

    if (Side.IsNearlyZero())
    {
        // Group right on top of the player (or empty): back off against its movement.
        Side = (-Context.PlayerVelocity).GetSafeNormal2D();
        if (Side.IsNearlyZero())
        {
            Side = FVector::ForwardVector;
        }
    }

    return Context.PlayerLocation + Side * KeepDistance;
}
