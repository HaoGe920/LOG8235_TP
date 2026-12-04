#pragma once

#include "CoreMinimal.h"
#include "BehaviorTree/BTService.h"
#include "BehaviorTree/BTTaskNode.h"
#include "SDTBehaviorTreeNodes.generated.h"

class UEnvQuery;

UENUM()
enum class ESDTDestinationType : uint8
{
    Collectible,
    FleeLocation
};

UCLASS()
class SOFTDESIGNTRAINING_API UBTTask_SDTFindDestination : public UBTTaskNode
{
    GENERATED_BODY()

public:
    UBTTask_SDTFindDestination();

protected:
    EBTNodeResult::Type ExecuteTask(
        UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory) override;
    void TickTask(
        UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds) override;
    uint16 GetInstanceMemorySize() const override;
    void InitializeMemory(
        UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, EBTMemoryInit::Type InitType) const override;
    void CleanupMemory(
        UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, EBTMemoryClear::Type CleanupType) const override;

    // Picks the destination and writes it to the blackboard. False if none.
    bool FindAndStoreDestination(UBehaviorTreeComponent& OwnerComp) const;

    UPROPERTY(EditAnywhere, Category = "Destination")
    ESDTDestinationType DestinationType = ESDTDestinationType::Collectible;

    // Minimum time between two searches by the same agent. If the branch comes
    // back sooner (no candidate, unreachable destination, destination already
    // reached), the task waits instead of searching again on the very next
    // frame: the search, and the MoveTo path search after it, run at most
    // 1 / MinSearchInterval times per second per agent.
    UPROPERTY(EditAnywhere, Category = "Destination", meta = (ClampMin = "0.0"))
    float MinSearchInterval = 0.5f;

    // Candidates closer than this to the agent are skipped: picking the spot the
    // agent stands on made MoveTo succeed instantly and the branch loop every frame.
    UPROPERTY(EditAnywhere, Category = "Destination", meta = (ClampMin = "0.0"))
    float MinCandidateDistance = 150.f;

    // Flee score = DistanceWeight * (distance to player / farthest candidate's distance)
    //            + AngleWeight    * (angle between agent->player and agent->candidate / 180).
    // Both terms are in [0, 1], so neither dominates unless weighted to.
    UPROPERTY(EditAnywhere, Category = "Destination",
        meta = (ClampMin = "0.0", EditCondition = "DestinationType == ESDTDestinationType::FleeLocation"))
    float FleeDistanceWeight = 1.f;

    UPROPERTY(EditAnywhere, Category = "Destination",
        meta = (ClampMin = "0.0", EditCondition = "DestinationType == ESDTDestinationType::FleeLocation"))
    float FleeAngleWeight = 1.f;
};

// Detects the player, reports sightings to the group manager, and mirrors the
// manager's state into the blackboard: GroupMode, ChaseAction, ChaseDestination
// (last known player position), plus the legacy ShouldFlee / CanChase bools.
UCLASS()
class SOFTDESIGNTRAINING_API UBTService_SDTDetectPlayer : public UBTService
{
    GENERATED_BODY()

public:
    explicit UBTService_SDTDetectPlayer(const FObjectInitializer& ObjectInitializer);

protected:
    void TickNode(
        UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds) override;

    // ChaseDestination is rewritten only when the last known position moved
    // farther than this from it. The chase MoveTo observes that key, and each
    // change it sees triggers a synchronous path search: this caps the re-paths.
    UPROPERTY(EditAnywhere, Category = "Chase", meta = (ClampMin = "0.0"))
    float ChaseDestinationUpdateDistance = 100.f;
};

// Chase branch, ChaseAction == Strategy: picks this agent's slot around its
// group objective with EQS and writes it to PursuitTarget.
// Without a query, PursuitTarget is the group objective itself.
UCLASS()
class SOFTDESIGNTRAINING_API UBTService_SDTPursuitTarget : public UBTService
{
    GENERATED_BODY()

public:
    explicit UBTService_SDTPursuitTarget(const FObjectInitializer& ObjectInitializer);

protected:
    void TickNode(
        UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds) override;

    // Query used unless the agent's strategy has its own SlotQueryOverride.
    UPROPERTY(EditAnywhere, Category = "EQS")
    TObjectPtr<UEnvQuery> SlotQuery;
};

// Kept for the existing tree: membership is now permanent, so this only makes
// sure the agent is registered (idempotent).
UCLASS()
class SOFTDESIGNTRAINING_API UBTTask_SDTRegisterWithChaseGroup : public UBTTaskNode
{
    GENERATED_BODY()

public:
    UBTTask_SDTRegisterWithChaseGroup();

protected:
    EBTNodeResult::Type ExecuteTask(
        UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory) override;
};