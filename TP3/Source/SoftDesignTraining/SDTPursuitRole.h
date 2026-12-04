#pragma once

#include "CoreMinimal.h"
#include "SDTPursuitRole.generated.h"

// Pursuit role of an agent while chasing the player (Pac-Man ghost style).
// Each role is one group of the group manager (USDTChaseGroupSubsystem).
UENUM(BlueprintType)
enum class ESDTPursuitRole : uint8
{
    Direct          UMETA(DisplayName = "Direct"),          // targets the player
    Predictive      UMETA(DisplayName = "Predictive"),      // targets the dead reckoning point
    Flanker         UMETA(DisplayName = "Flanker"),         // Direct leader -> dead reckoning vector, doubled
    DistanceKeeper  UMETA(DisplayName = "Distance Keeper"), // stays at a fixed distance

    Count           UMETA(Hidden)
};

// Team-wide mode, owned by the group manager. Blackboard key "GroupMode".
UENUM(BlueprintType)
enum class ESDTGroupMode : uint8
{
    Scatter UMETA(DisplayName = "Scatter"), // collectible wandering
    Chase   UMETA(DisplayName = "Chase"),   // role strategies
    Flee    UMETA(DisplayName = "Flee")     // player powered up
};

// What an agent does inside the chase mode. Blackboard key "ChaseAction".
UENUM(BlueprintType)
enum class ESDTChaseAction : uint8
{
    Strategy UMETA(DisplayName = "Strategy"), // EQS slot around the group objective
    Direct   UMETA(DisplayName = "Direct"),   // close to the player: chase it directly
    Wander   UMETA(DisplayName = "Wander")    // close to the player: back to collectibles
};

// What a strategy does once its agent is close to the player.
UENUM(BlueprintType)
enum class ESDTCloseRangeBehavior : uint8
{
    DirectChase UMETA(DisplayName = "Direct Chase"),
    Wander      UMETA(DisplayName = "Wander")
};

// Debug color of each role, after the original ghosts.
inline FColor GetPursuitRoleColor(ESDTPursuitRole Role)
{
    switch (Role)
    {
    case ESDTPursuitRole::Direct:         return FColor::Red;
    case ESDTPursuitRole::Predictive:     return FColor(255, 105, 180); // pink
    case ESDTPursuitRole::Flanker:        return FColor::Cyan;
    case ESDTPursuitRole::DistanceKeeper: return FColor::Orange;
    default:                              return FColor::White;
    }
}
