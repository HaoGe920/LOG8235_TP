#pragma once

#include "CoreMinimal.h"

// Names of the BB_SDTAgent keys used from C++. They must exist in the asset.
namespace SDTBlackboardKeys
{
    inline const FName CollectibleDestination(TEXT("CollectibleDestination")); // Vector
    inline const FName FleeDestination(TEXT("FleeDestination"));               // Vector
    inline const FName ChaseDestination(TEXT("ChaseDestination"));             // Vector, last known player position
    inline const FName LastSeenTime(TEXT("LastSeenTime"));                     // Float
    inline const FName ShouldFlee(TEXT("ShouldFlee"));                         // Bool (legacy, = GroupMode == Flee)
    inline const FName CanChase(TEXT("CanChase"));                             // Bool (legacy, = GroupMode == Chase)

    inline const FName GroupMode(TEXT("GroupMode"));             // Enum ESDTGroupMode
    inline const FName ChaseAction(TEXT("ChaseAction"));         // Enum ESDTChaseAction
    inline const FName PursuitTarget(TEXT("PursuitTarget"));     // Vector, EQS slot around the group objective
    inline const FName PursuitStrategy(TEXT("PursuitStrategy")); // Object, base class USDTPursuitStrategy
}
