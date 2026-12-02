#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SDTChaseGroupSubsystem.generated.h"

class AAIController;

UCLASS()
class SOFTDESIGNTRAINING_API USDTChaseGroupSubsystem : public UWorldSubsystem
{
    GENERATED_BODY()

public:
    void RegisterAgent(AAIController& Controller);
    void ReportPlayerSeen(const AAIController& Controller, const FVector& Location, float Now);
    TOptional<FVector> GetRecentPlayerLocation(const AAIController& Controller, float Now) const;
    void ExpireIfPlayerLost(float Now);
    void DissolveGroup(const TCHAR* Reason);
    bool WasSeenAfterLastDeath(float SeenTime) const
    {
        return SeenTime > LastPlayerDeathTime;
    }
    void OnPlayerDeath(float Now);
    bool IsMember(AAIController& Controller) const;
    bool CanJoin() const;

private:
    TSet<TWeakObjectPtr<AAIController>> Members;
    TOptional<FVector> LastKnownPlayerLocation;
    float LastGroupSightingTime = 0.f;
    float LastPlayerDeathTime = -1.f;
};