#pragma once

#include "CoreMinimal.h"
#include "BehaviorTree/BTService.h"
#include "BehaviorTree/BTTaskNode.h"
#include "SDTBehaviorTreeNodes.generated.h"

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

    UPROPERTY(EditAnywhere, Category = "Destination")
    ESDTDestinationType DestinationType = ESDTDestinationType::Collectible;
};

UCLASS()
class SOFTDESIGNTRAINING_API UBTService_SDTDetectPlayer : public UBTService
{
    GENERATED_BODY()

public:
    explicit UBTService_SDTDetectPlayer(const FObjectInitializer& ObjectInitializer);

protected:
    void TickNode(
        UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds) override;
};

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