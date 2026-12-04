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
#include "SDTBlackboardKeys.h"
#include "SDTPursuitStrategy.h"
#include "DrawDebugHelpers.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryManager.h"

namespace
{
    const FName& CollectKey = SDTBlackboardKeys::CollectibleDestination;
    const FName& FleeKey = SDTBlackboardKeys::FleeDestination;

    // The agent's strategy, as associated through the blackboard; falls back to
    // the group manager if the PursuitStrategy key is missing from the asset.
    const USDTPursuitStrategy* GetAgentStrategy(
        const UBlackboardComponent& Blackboard, const ASDTAIController& Controller,
        const USDTChaseGroupSubsystem* Group)
    {
        if (const USDTPursuitStrategy* Strategy = Cast<USDTPursuitStrategy>(
            Blackboard.GetValueAsObject(SDTBlackboardKeys::PursuitStrategy)))
        {
            return Strategy;
        }
        return Group ? Group->GetStrategy(Controller.GetPursuitRole()) : nullptr;
    }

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

namespace
{
    // Per-agent memory of UBTTask_SDTFindDestination.
    struct FSDTFindDestinationMemory
    {
        // World time before which the agent does not search again.
        double NextSearchTime = 0.0;
    };

    double GetWorldTime(const UBehaviorTreeComponent& OwnerComp)
    {
        const UWorld* world = OwnerComp.GetWorld();
        return world ? world->GetTimeSeconds() : 0.0;
    }
}

UBTTask_SDTFindDestination::UBTTask_SDTFindDestination()
{
    NodeName = TEXT("SDT Find Destination");
    INIT_TASK_NODE_NOTIFY_FLAGS(); // TickTask, used while waiting
}

uint16 UBTTask_SDTFindDestination::GetInstanceMemorySize() const
{
    return sizeof(FSDTFindDestinationMemory);
}

void UBTTask_SDTFindDestination::InitializeMemory(
    UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, EBTMemoryInit::Type InitType) const
{
    InitializeNodeMemory<FSDTFindDestinationMemory>(NodeMemory, InitType);
}

void UBTTask_SDTFindDestination::CleanupMemory(
    UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, EBTMemoryClear::Type CleanupType) const
{
    CleanupNodeMemory<FSDTFindDestinationMemory>(NodeMemory, CleanupType);
}

EBTNodeResult::Type UBTTask_SDTFindDestination::ExecuteTask(
    UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(UBTTask_SDTFindDestination_ExecuteTask);

    FSDTFindDestinationMemory* memory = CastInstanceNodeMemory<FSDTFindDestinationMemory>(NodeMemory);
    const double now = GetWorldTime(OwnerComp);

    if (now < memory->NextSearchTime)
    {
        // Searched too recently: the branch is looping (no candidate, unreachable
        // or already reached destination). Wait in TickTask instead of searching
        // and path finding again on this frame.
        return EBTNodeResult::InProgress;
    }

    memory->NextSearchTime = now + MinSearchInterval;
    return FindAndStoreDestination(OwnerComp) ? EBTNodeResult::Succeeded : EBTNodeResult::Failed;
}

void UBTTask_SDTFindDestination::TickTask(
    UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds)
{
    FSDTFindDestinationMemory* memory = CastInstanceNodeMemory<FSDTFindDestinationMemory>(NodeMemory);
    const double now = GetWorldTime(OwnerComp);
    if (now < memory->NextSearchTime)
    {
        return;
    }

    memory->NextSearchTime = now + MinSearchInterval;
    FinishLatentTask(OwnerComp, FindAndStoreDestination(OwnerComp)
        ? EBTNodeResult::Succeeded
        : EBTNodeResult::Failed);
}

bool UBTTask_SDTFindDestination::FindAndStoreDestination(UBehaviorTreeComponent& OwnerComp) const
{
    TRACE_CPUPROFILER_EVENT_SCOPE(UBTTask_SDTFindDestination_Search);

    const AAIController* controller = OwnerComp.GetAIOwner();
    const APawn* agent = controller ? controller->GetPawn() : nullptr;
    UBlackboardComponent* blackboard = OwnerComp.GetBlackboardComponent();
    if (!agent || !blackboard)
    {
        return false;
    }

    UWorld* world = agent->GetWorld();
    const bool fleeing = DestinationType == ESDTDestinationType::FleeLocation;
    const FName destinationKey = fleeing ? FleeKey : CollectKey;
    const FVector origin = agent->GetActorLocation();
    const double minDistanceSq = FMath::Square(MinCandidateDistance);
    const AActor* destination = nullptr;

    if (fleeing)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(UBTTask_SDTFindDestination_FleeScoring);

        const ACharacter* player = UGameplayStatics::GetPlayerCharacter(world, 0);
        if (player)
        {
            const FVector playerLocation = player->GetActorLocation();
            const FVector towardPlayer = (playerLocation - origin).GetSafeNormal();

            // First pass: candidates and the largest distance to the player,
            // used to bring the distance term into [0, 1] like the angle term.
            // (Before, 100 * angle in degrees reached 18000 and drowned out the distance.)
            TArray<const ASDTFleeLocation*, TInlineAllocator<16>> candidates;
            double maxDistanceToPlayer = 0.0;
            for (TActorIterator<ASDTFleeLocation> it(world); it; ++it)
            {
                maxDistanceToPlayer = FMath::Max(
                    maxDistanceToPlayer, FVector::Dist(it->GetActorLocation(), playerLocation));

                // The spot the agent stands on would end the MoveTo at once.
                if (FVector::DistSquared(it->GetActorLocation(), origin) > minDistanceSq)
                {
                    candidates.Add(*it);
                }
            }

            double bestScore = -1.0;
            for (const ASDTFleeLocation* candidateActor : candidates)
            {
                const FVector candidate = candidateActor->GetActorLocation();
                const FVector direction = (candidate - origin).GetSafeNormal();
                const double cosine = FMath::Clamp(
                    FVector::DotProduct(towardPlayer, direction), -1.0, 1.0);

                const double angleTerm = FMath::Acos(cosine) / PI; // 0 = toward the player, 1 = opposite
                const double distanceTerm = maxDistanceToPlayer > KINDA_SMALL_NUMBER
                    ? FVector::Dist(candidate, playerLocation) / maxDistanceToPlayer
                    : 0.0;

                const double score = FleeDistanceWeight * distanceTerm + FleeAngleWeight * angleTerm;
                if (score > bestScore)
                {
                    bestScore = score;
                    destination = candidateActor;
                }
            }
        }
    }
    else
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(UBTTask_SDTFindDestination_CollectScan);

        // Inline storage: no heap allocation per search.
        TArray<ASDTCollectible*, TInlineAllocator<32>> available;
        for (TActorIterator<ASDTCollectible> it(world); it; ++it)
        {
            if (!it->IsOnCooldown()
                && FVector::DistSquared(it->GetActorLocation(), origin) > minDistanceSq)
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
        return false;
    }

    blackboard->SetValueAsVector(destinationKey, destination->GetActorLocation());
    return true;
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

    if (controller->AtJumpSegment)
    {
        return;
    }

    const ACharacter* player = UGameplayStatics::GetPlayerCharacter(world, 0);

    // ---------------------------------------------------------------------
    // Detection. While the team chases, the player's whereabouts are known,
    // so a line of sight is enough to report a sighting; otherwise the agent
    // must first catch the player in its forward detection capsule.
    // ---------------------------------------------------------------------
    bool seesPlayer = false;
    if (player)
    {
        const bool teamChasing = Group && Group->GetMode() == ESDTGroupMode::Chase;
        const FVector origin = agent->GetActorLocation();
        FVector traceStart = origin;
        bool inDetectionRange = teamChasing;

        FCollisionQueryParams queryParams;
        queryParams.AddIgnoredActor(agent);

        if (!teamChasing)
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

    if (seesPlayer)
    {
        blackboard->SetValueAsFloat(SDTBlackboardKeys::LastSeenTime, now);
        if (Group)
        {
            // One sighting puts the whole team in chase (and refreshes it during Flee).
            Group->ReportPlayerSeen(player->GetActorLocation(), player->GetVelocity(), now);
        }
    }

    // ---------------------------------------------------------------------
    // Mirror the group manager's state into the blackboard.
    // ---------------------------------------------------------------------
    ESDTGroupMode mode = ESDTGroupMode::Scatter;
    TOptional<FVector> lastKnownPlayerLocation;
    if (Group)
    {
        mode = Group->GetMode();
        lastKnownPlayerLocation = Group->GetLastKnownPlayerLocation();
    }
    else if (SDTUtils::IsPlayerPoweredUp(world))
    {
        mode = ESDTGroupMode::Flee;
    }
    else if (seesPlayer)
    {
        mode = ESDTGroupMode::Chase;
        lastKnownPlayerLocation = player->GetActorLocation();
    }

    blackboard->SetValueAsEnum(SDTBlackboardKeys::GroupMode, static_cast<uint8>(mode));
    blackboard->SetValueAsBool(SDTBlackboardKeys::ShouldFlee, mode == ESDTGroupMode::Flee);
    blackboard->SetValueAsBool(SDTBlackboardKeys::CanChase, mode == ESDTGroupMode::Chase);

    if (mode != ESDTGroupMode::Chase || !lastKnownPlayerLocation.IsSet())
    {
        blackboard->SetValueAsEnum(SDTBlackboardKeys::ChaseAction, static_cast<uint8>(ESDTChaseAction::Strategy));
        blackboard->ClearValue(SDTBlackboardKeys::PursuitTarget);
        return;
    }

    {
        // Hysteresis: small moves of the last known position do not re-path the chase MoveTo.
        const FVector newDestination = lastKnownPlayerLocation.GetValue();
        const bool isSet = blackboard->IsVectorValueSet(SDTBlackboardKeys::ChaseDestination);
        if (!isSet || FVector::DistSquared(
                blackboard->GetValueAsVector(SDTBlackboardKeys::ChaseDestination), newDestination)
            > FMath::Square(ChaseDestinationUpdateDistance))
        {
            blackboard->SetValueAsVector(SDTBlackboardKeys::ChaseDestination, newDestination);
        }
    }

    // ---------------------------------------------------------------------
    // Close-range switch, with hysteresis: enter below Enter, leave above Exit.
    // Direct / Predictive / Flanker chase the player directly;
    // the Distance Keeper goes back to collectible wandering.
    // ---------------------------------------------------------------------
    ESDTChaseAction action = ESDTChaseAction::Strategy;
    if (const USDTPursuitStrategy* strategy = GetAgentStrategy(*blackboard, *controller, Group))
    {
        const ESDTChaseAction current = static_cast<ESDTChaseAction>(
            blackboard->GetValueAsEnum(SDTBlackboardKeys::ChaseAction));
        const float distance = FVector::Dist2D(agent->GetActorLocation(), lastKnownPlayerLocation.GetValue());

        const bool wasClose = current != ESDTChaseAction::Strategy;
        const bool isClose = wasClose
            ? distance < strategy->CloseRangeExitDistance
            : distance < strategy->CloseRangeEnterDistance;

        if (isClose)
        {
            action = strategy->CloseRangeBehavior == ESDTCloseRangeBehavior::Wander
                ? ESDTChaseAction::Wander
                : ESDTChaseAction::Direct;
        }
    }

    blackboard->SetValueAsEnum(SDTBlackboardKeys::ChaseAction, static_cast<uint8>(action));
}

UBTService_SDTPursuitTarget::UBTService_SDTPursuitTarget(
    const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer)
{
    NodeName = TEXT("SDT Pursuit Target");
    Interval = 0.2f;
    RandomDeviation = 0.05f;
    bCallTickOnSearchStart = true; // have a target before the MoveTo below starts
    INIT_SERVICE_NODE_NOTIFY_FLAGS();
}

void UBTService_SDTPursuitTarget::TickNode(
    UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory, float DeltaSeconds)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(UBTService_SDTPursuitTarget_TickNode);

    Super::TickNode(OwnerComp, NodeMemory, DeltaSeconds);

    const ASDTAIController* controller = Cast<ASDTAIController>(OwnerComp.GetAIOwner());
    APawn* agent = controller ? controller->GetPawn() : nullptr;
    UBlackboardComponent* blackboard = OwnerComp.GetBlackboardComponent();
    UWorld* world = OwnerComp.GetWorld();
    if (!agent || !blackboard || !world)
    {
        return;
    }

    const USDTChaseGroupSubsystem* Group = world->GetSubsystem<USDTChaseGroupSubsystem>();
    const TOptional<FVector> objective = Group ? Group->GetGroupObjective(*controller) : TOptional<FVector>();
    if (!objective.IsSet())
    {
        return;
    }

    // Never leave the MoveTo without a target while the query runs.
    if (!blackboard->IsVectorValueSet(SDTBlackboardKeys::PursuitTarget))
    {
        blackboard->SetValueAsVector(SDTBlackboardKeys::PursuitTarget, objective.GetValue());
    }

    const USDTPursuitStrategy* strategy = GetAgentStrategy(*blackboard, *controller, Group);
    const UEnvQuery* query = (strategy && strategy->SlotQueryOverride)
        ? strategy->SlotQueryOverride.Get()
        : SlotQuery.Get();

    if (!query)
    {
        blackboard->SetValueAsVector(SDTBlackboardKeys::PursuitTarget, objective.GetValue());
        return;
    }

    // The querier is the pawn: the SDT EQS contexts find its group from it.
    FEnvQueryRequest request(query, agent);
    request.Execute(EEnvQueryRunMode::SingleResult, FQueryFinishedSignature::CreateWeakLambda(
        blackboard,
        [blackboard, fallback = objective.GetValue()](TSharedPtr<FEnvQueryResult> result)
        {
            // The chase may have ended while the query ran.
            if (blackboard->GetValueAsEnum(SDTBlackboardKeys::GroupMode) != static_cast<uint8>(ESDTGroupMode::Chase))
            {
                return;
            }

            const bool found = result.IsValid() && result->IsSuccessful() && result->Items.Num() > 0;
            blackboard->SetValueAsVector(SDTBlackboardKeys::PursuitTarget,
                found ? result->GetItemAsLocation(0) : fallback);
        }));
}

UBTTask_SDTRegisterWithChaseGroup::UBTTask_SDTRegisterWithChaseGroup()
{
    NodeName = TEXT("Register With Chase Group");
}

EBTNodeResult::Type UBTTask_SDTRegisterWithChaseGroup::ExecuteTask(
    UBehaviorTreeComponent& OwnerComp, uint8* NodeMemory)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(UBTTask_SDTRegisterWithChaseGroup_ExecuteTask);

    ASDTAIController* Controller = Cast<ASDTAIController>(OwnerComp.GetAIOwner());
    if (!Controller || !Controller->GetPawn())
    {
        return EBTNodeResult::Failed;
    }

    return Controller->RegisterWithGroupManager()
        ? EBTNodeResult::Succeeded
        : EBTNodeResult::Failed;
}
