#include "SDTBehaviorTreeNodes.h"

#include "BehaviorTree/BehaviorTreeComponent.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "CollisionShape.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "Kismet/GameplayStatics.h"
#include "SDTAIController.h"
#include "SDTCollectible.h"
#include "SDTFleeLocation.h"
#include "SDTUtils.h"
#include "SDTChaseGroupSubsystem.h"
#include "DrawDebugHelpers.h"

namespace
{
    const FName CollectKey(TEXT("CollectibleDestination"));
    const FName FleeKey(TEXT("FleeDestination"));
    const FName ChaseKey(TEXT("ChaseDestination"));
    const FName LastSeenKey(TEXT("LastSeenTime"));
    const FName ShouldFleeKey(TEXT("ShouldFlee"));
    const FName CanChaseKey(TEXT("CanChase"));

    // Cached, never-changing query params (avoid per-call TArray/params construction).
    const FCollisionObjectQueryParams& GetPlayerObjectsQuery()
    {
        static const FCollisionObjectQueryParams Objs = []()
            {
                FCollisionObjectQueryParams O;
                O.AddObjectTypesToQuery(COLLISION_PLAYER);
                return O;
            }();
        return Objs;
    }

    const FCollisionObjectQueryParams& GetWorldStaticQuery()
    {
        static const FCollisionObjectQueryParams Objs = []()
            {
                FCollisionObjectQueryParams O;
                O.AddObjectTypesToQuery(ECC_WorldStatic);
                return O;
            }();
        return Objs;
    }
}

UBTTask_SDTFindDestination::UBTTask_SDTFindDestination()
{
    NodeName = TEXT("SDT Find Destination");
}

EBTNodeResult::Type UBTTask_SDTFindDestination::ExecuteTask(
    UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(UBTTask_SDTFindDestination_ExecuteTask);

    const AAIController* controller = OwnerComp.GetAIOwner();
    const APawn* agent = controller ? controller->GetPawn() : nullptr;
    UBlackboardComponent* blackboard = OwnerComp.GetBlackboardComponent();
    if (!agent || !blackboard)
    {
        return EBTNodeResult::Failed;
    }

    UWorld* world = agent->GetWorld();
    const bool fleeing = DestinationType == ESDTDestinationType::FleeLocation;
    const FName destinationKey = fleeing ? FleeKey : CollectKey;
    const AActor* destination = nullptr;

    if (fleeing)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(UBTTask_SDTFindDestination_FleeScoring);

        const ACharacter* player = UGameplayStatics::GetPlayerCharacter(world, 0);
        if (player)
        {
            const FVector origin = agent->GetActorLocation();
            const FVector playerLocation = player->GetActorLocation();
            const FVector towardPlayer = (playerLocation - origin).GetSafeNormal();

            double bestScore = -1.0;
            for (TActorIterator<ASDTFleeLocation> it(world); it; ++it)
            {
                const FVector candidate = it->GetActorLocation();
                const FVector direction = (candidate - origin).GetSafeNormal();
                const double cosine = FMath::Clamp(
                    FVector::DotProduct(towardPlayer, direction), -1.0, 1.0);

                const double angle = FMath::RadiansToDegrees(FMath::Acos(cosine));
                const double score = FVector::Dist(candidate, playerLocation) + 100.0 * angle;
                if (score > bestScore)
                {
                    bestScore = score;
                    destination = *it;
                }
            }
        }
    }
    else
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(UBTTask_SDTFindDestination_CollectScan);

        TArray<ASDTCollectible*> available;
        for (TActorIterator<ASDTCollectible> it(world); it; ++it)
        {
            if (!it->IsOnCooldown())
            {
                available.Add(*it);
            }
        }

        if (!available.IsEmpty())
        {
            destination = available[FMath::RandRange(0, available.Num() - 1)];
        }
    }

    if (!destination)
    {
        blackboard->ClearValue(destinationKey);
        return EBTNodeResult::Failed;
    }

    blackboard->SetValueAsVector(destinationKey, destination->GetActorLocation());

    return EBTNodeResult::Succeeded;
}

UBTService_SDTDetectPlayer::UBTService_SDTDetectPlayer(
    const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    NodeName = TEXT("SDT Detect Player");
    Interval = 0.2f;
    RandomDeviation = 0.05f;
    INIT_SERVICE_NODE_NOTIFY_FLAGS();
}

void UBTService_SDTDetectPlayer::TickNode(
    UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(UBTService_SDTDetectPlayer_TickNode);

    Super::TickNode(OwnerComp, NodeMemory, DeltaSeconds);

    ASDTAIController* controller = Cast<ASDTAIController>(OwnerComp.GetAIOwner());
    const APawn* agent = controller ? controller->GetPawn() : nullptr;
    UBlackboardComponent* blackboard = OwnerComp.GetBlackboardComponent();
    if (!agent || !blackboard)
    {
        return;
    }

    UWorld* world = agent->GetWorld();
    const float now = world->GetTimeSeconds();

    USDTChaseGroupSubsystem* Group = world->GetSubsystem<USDTChaseGroupSubsystem>();

    if (Group)
    {
        Group->ExpireIfPlayerLost(now);
    }

    if (controller->AtJumpSegment)
    {
        return;
    }
    const ACharacter* player = UGameplayStatics::GetPlayerCharacter(world, 0);
    const float lastSeenTime = blackboard->GetValueAsFloat(LastSeenKey);
    const bool wasTracking = player
        && blackboard->IsVectorValueSet(ChaseKey)
        && now - lastSeenTime <= 3.f
        && (!Group || Group->WasSeenAfterLastDeath(lastSeenTime));

    bool seesPlayer = false;
    if (player)
    {
        const FVector origin = agent->GetActorLocation();
        FVector traceStart = origin;
        bool inDetectionRange = wasTracking;

        FCollisionQueryParams queryParams;
        queryParams.AddIgnoredActor(agent);

        if (!wasTracking)
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(UBTService_SDTDetectPlayer_Sweep);

            const FVector forward = agent->GetActorForwardVector();
            traceStart = origin + forward * controller->m_DetectionCapsuleForwardStartingOffset;
            const FVector end = traceStart
                + forward * (2.0f * controller->m_DetectionCapsuleHalfLength);

            TArray<FHitResult> hits;
            world->SweepMultiByObjectType(
                hits, traceStart, end, FQuat::Identity, GetPlayerObjectsQuery(),
                FCollisionShape::MakeSphere(controller->m_DetectionCapsuleRadius),
                queryParams);

            inDetectionRange = hits.ContainsByPredicate(
                [player](const FHitResult& hit) { return hit.GetActor() == player; });
        }

        if (inDetectionRange)
        {
            TRACE_CPUPROFILER_EVENT_SCOPE(UBTService_SDTDetectPlayer_LoSTrace);

            FHitResult wallHit;
            seesPlayer = !world->LineTraceSingleByObjectType(
                wallHit, traceStart, player->GetActorLocation(), GetWorldStaticQuery(), queryParams);
        }
    }

    TOptional<FVector> sharedLocation;

    if (seesPlayer)
    {
        const FVector playerLocation = player->GetActorLocation();
        blackboard->SetValueAsVector(ChaseKey, playerLocation);
        blackboard->SetValueAsFloat(LastSeenKey, now);

        if (Group)
        {
            Group->ReportPlayerSeen(*controller, playerLocation, now);
        }
    }

    else if (Group)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(UBTService_SDTDetectPlayer_GroupLookup);

        sharedLocation = Group->GetRecentPlayerLocation(*controller, now);
        if (sharedLocation.IsSet())
        {
            blackboard->SetValueAsVector(ChaseKey, sharedLocation.GetValue());
        }
    }

    const bool hasTarget = seesPlayer || wasTracking || sharedLocation.IsSet();
    const bool shouldFlee = hasTarget && SDTUtils::IsPlayerPoweredUp(world);
    blackboard->SetValueAsBool(ShouldFleeKey, shouldFlee);
    blackboard->SetValueAsBool(CanChaseKey, hasTarget && !shouldFlee);

}

UBTTask_SDTRegisterWithChaseGroup::UBTTask_SDTRegisterWithChaseGroup()
{
    NodeName = TEXT("Register With Chase Group");
}

EBTNodeResult::Type UBTTask_SDTRegisterWithChaseGroup::ExecuteTask(
    UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(UBTTask_SDTRegisterWithChaseGroup_ExecuteTask);

    AAIController* Controller = OwnerComp.GetAIOwner();
    UWorld* World = OwnerComp.GetWorld();
    if (!Controller || !Controller->GetPawn() || !World)
    {
        return EBTNodeResult::Failed;
    }

    USDTChaseGroupSubsystem* Group = World->GetSubsystem<USDTChaseGroupSubsystem>();
    if (!Group)
    {
        return EBTNodeResult::Failed;
    }

    Group->RegisterAgent(*Controller);
    return EBTNodeResult::Succeeded;
}