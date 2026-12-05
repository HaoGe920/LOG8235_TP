#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "SDTPursuitRole.h"
#include "SDTChaseGroupSubsystem.generated.h"

class ASDTAIController;
class USDTPursuitStrategy;

// One pursuit group: every agent of one role.
USTRUCT()
struct FSDTPursuitGroup
{
    GENERATED_BODY()

    ESDTPursuitRole Role = ESDTPursuitRole::Direct;

    // Permanent membership, in registration order.
    TArray<TWeakObjectPtr<ASDTAIController>> Members;

    TWeakObjectPtr<ASDTAIController> Leader;

    // Group objective, projected on the navmesh. Valid only in chase mode.
    FVector Objective = FVector::ZeroVector;
    bool bHasObjective = false;

    UPROPERTY()
    TObjectPtr<USDTPursuitStrategy> Strategy;
};

// Group manager: owns the team's shared knowledge of the player (last known
// position, velocity, sighting time), the team-wide Scatter/Chase/Flee mode,
// and the four role groups with their strategy, leader and objective.
UCLASS()
class SOFTDESIGNTRAINING_API USDTChaseGroupSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()

public:
    // UWorldSubsystem / FTickableGameObject
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
    virtual void Tick(float DeltaTime) override;
    virtual TStatId GetStatId() const override;

    // Assigns a role (in rotation) the first time, adds the agent to that role's
    // group and returns its role. Idempotent.
    ESDTPursuitRole RegisterAgent(ASDTAIController& Controller);

    // Any agent that sees the player reports it: one sighting puts the whole team in chase.
    void ReportPlayerSeen(const FVector& Location, const FVector& Velocity, float Now);

    void OnPlayerDeath(float Now);

    // An agent was killed (it respawns at its start point). Re-elects its group's
    // leader if needed and refreshes the objectives right away.
    void OnAgentDied(ASDTAIController& Controller);

    ESDTGroupMode GetMode() const { return Mode; }

    // Last known player position, if the team saw the player within the memory duration.
    TOptional<FVector> GetLastKnownPlayerLocation() const;

    // Objective of the agent's group (chase mode only).
    TOptional<FVector> GetGroupObjective(const ASDTAIController& Controller) const;

    USDTPursuitStrategy* GetStrategy(ESDTPursuitRole Role) const;

    bool IsLeader(const ASDTAIController& Controller) const;

    // Where the agent's group mates are heading (their PursuitTarget), or where
    // they are if they have none yet. Used by EQS to spread the group.
    void GetGroupMateDestinations(const ASDTAIController& Controller, TArray<FVector>& OutPoints) const;

    // How long a sighting is remembered, in seconds.
    float PlayerMemoryDuration = 3.f;

    // Each group objective is refreshed every ObjectiveUpdateInterval seconds,
    // one group at a time (staggered).
    float ObjectiveUpdateInterval = 0.2f;

    // After the player dies, the team cannot chase for this long, in seconds
    // (it collects). A power-up still puts the team in Flee.
    float PlayerDeathCooldown = 3.f;

    bool IsInDeathCooldown(float Now) const
    {
        return LastPlayerDeathTime >= 0.f && Now - LastPlayerDeathTime < PlayerDeathCooldown;
    }

private:
    FSDTPursuitGroup* FindGroup(const ASDTAIController& Controller);
    const FSDTPursuitGroup* FindGroup(const ASDTAIController& Controller) const;

    bool HasRecentSighting(float Now) const;
    void UpdateMode(float Now);
    void ForgetPlayer(const TCHAR* Reason);

    void UpdateAllObjectives(float Now);
    void UpdateGroupObjective(FSDTPursuitGroup& Group, float Now);
    void ElectLeader(FSDTPursuitGroup& Group, const ASDTAIController* Excluded = nullptr);
    FVector ProjectObjectiveOnNavmesh(const FVector& Objective, const FVector& Fallback) const;

    UPROPERTY()
    TArray<FSDTPursuitGroup> Groups; // indexed by ESDTPursuitRole

    int32 NextPursuitRoleIndex = 0;

    ESDTGroupMode Mode = ESDTGroupMode::Scatter;

    // Shared knowledge of the player (team-wide last known position).
    TOptional<FVector> LastKnownPlayerLocation;
    FVector LastKnownPlayerVelocity = FVector::ZeroVector;
    float LastSightingTime = 0.f;
    float LastPlayerDeathTime = -1.f;

    float ObjectiveAccumulator = 0.f;
    int32 NextGroupToUpdate = 0;
};
