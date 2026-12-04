// Fill out your copyright notice in the Description page of Project Settings.

#include "SDTAIController.h"
#include "SoftDesignTraining.h"
#include "SDTCollectible.h"
#include "SDTFleeLocation.h"
#include "SDTPathFollowingComponent.h"
#include "DrawDebugHelpers.h"
#include "Kismet/KismetMathLibrary.h"
//#include "UnrealMathUtility.h"
#include "SDTUtils.h"
#include "EngineUtils.h"
#include "BehaviorTree/BehaviorTree.h"
#include "BehaviorTree/BlackboardComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Character.h"
#include "SDTBlackboardKeys.h"
#include "SDTChaseGroupSubsystem.h"
#include "SDTPursuitStrategy.h"
#include "SoftDesignTrainingMainCharacter.h"

// Throttle the expensive detection sweep. Stagger across AI so load is spread.
static constexpr int32 kDetectionSweepInterval = 3; // run sweep every N ticks per AI

// Cached, never-changing object-type query arrays (avoids per-call TArray alloc).
static const TArray<TEnumAsByte<EObjectTypeQuery>>& GetDetectionObjectTypes()
{
    static const TArray<TEnumAsByte<EObjectTypeQuery>> Types = []()
        {
            TArray<TEnumAsByte<EObjectTypeQuery>> T;
            T.Add(UEngineTypes::ConvertToObjectType(COLLISION_PLAYER));
            return T;
        }();
    return Types;
}

static const TArray<TEnumAsByte<EObjectTypeQuery>>& GetLoSTraceObjectTypes()
{
    static const TArray<TEnumAsByte<EObjectTypeQuery>> Types = []()
        {
            TArray<TEnumAsByte<EObjectTypeQuery>> T;
            T.Add(UEngineTypes::ConvertToObjectType(ECollisionChannel::ECC_WorldStatic));
            T.Add(UEngineTypes::ConvertToObjectType(COLLISION_PLAYER));
            return T;
        }();
    return Types;
}

static const TArray<TEnumAsByte<EObjectTypeQuery>>& GetLOSHitObjectTypes()
{
    static const TArray<TEnumAsByte<EObjectTypeQuery>> Types = []()
        {
            TArray<TEnumAsByte<EObjectTypeQuery>> T;
            T.Add(UEngineTypes::ConvertToObjectType(ECollisionChannel::ECC_WorldStatic));
            return T;
        }();
    return Types;
}

ASDTAIController::ASDTAIController(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer.SetDefaultSubobjectClass<USDTPathFollowingComponent>(TEXT("PathFollowingComponent")))
{
    m_PlayerInteractionBehavior = PlayerInteractionBehavior_Collect;
    PrimaryActorTick.bCanEverTick = true;
}

void ASDTAIController::Tick(float DeltaSeconds)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_Tick);

    Super::Tick(DeltaSeconds);

    if (!bDrawChaseGroup && !bDrawPursuitRole)
    {
        return;
    }

    const APawn* agent = GetPawn();
    UWorld* world = GetWorld();
    if (!agent || !world )
    {
        return;
    }

    const FVector marker = agent->GetActorLocation() + FVector(0.f, 0.f, 130.f);

    // Pursuit role: small box in the role's ghost color (12 lines, vs ~128 for a sphere).
    if (bDrawPursuitRole && m_bPursuitRoleAssigned)
    {
        DrawDebugBox(world, marker, FVector(15.f), GetPursuitRoleColor(PursuitRole),
            /*bPersistentLines=*/false, /*LifeTime=*/0.f, 0, 2.f);
    }

    if (!bDrawChaseGroup)
    {
        return;
    }

    // Cached subsystem pointer (resolved lazily; cheap after first hit).
    if (!CachedChaseGroupSubsystem.IsValid())
    {
        CachedChaseGroupSubsystem = world->GetSubsystem<USDTChaseGroupSubsystem>();
    }

    const USDTChaseGroupSubsystem* group = CachedChaseGroupSubsystem.Get();
    if (!group || !group->IsLeader(*this))
    {
        return;
    }

    // Group leader: white box around the role marker
    // (white, so it does not clash with the orange distance-keeper role).
    DrawDebugBox(world, marker, FVector(26.f), FColor::White,
        /*bPersistentLines=*/false, /*LifeTime=*/0.f, 0, 1.f);

    // The leader also draws its group's objective while the team chases
    // (one draw per group, not per agent): a single screen-space point.
    if (const TOptional<FVector> objective = group->GetGroupObjective(*this))
    {
        const FColor color = GetPursuitRoleColor(PursuitRole);
        DrawDebugPoint(world, objective.GetValue(), /*Size=*/16.f, color,
            /*bPersistentLines=*/false, /*LifeTime=*/0.f);
        DrawDebugLine(world, marker, objective.GetValue(), color,
            /*bPersistentLines=*/false, /*LifeTime=*/0.f, 0, 1.f);
    }
}

bool ASDTAIController::RegisterWithGroupManager()
{
    UWorld* world = GetWorld();
    if (!CachedChaseGroupSubsystem.IsValid() && world)
    {
        CachedChaseGroupSubsystem = world->GetSubsystem<USDTChaseGroupSubsystem>();
    }

    USDTChaseGroupSubsystem* group = CachedChaseGroupSubsystem.Get();
    if (!group)
    {
        return false;
    }

    // Idempotent: the role is handed out the first time only and kept for good.
    PursuitRole = group->RegisterAgent(*this);
    m_bPursuitRoleAssigned = true;
    return true;
}

void ASDTAIController::OnPossess(APawn* InPawn)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_OnPossess);

    Super::OnPossess(InPawn);

    // Cache the subsystem and player pointer up-front.
    if (UWorld* world = GetWorld())
    {
        CachedChaseGroupSubsystem = world->GetSubsystem<USDTChaseGroupSubsystem>();
        CachedPlayerCharacter = UGameplayStatics::GetPlayerCharacter(world, 0);
    }

    // Cheaper animation when the agent is not rendered. Not OnlyTickPoseWhenRendered:
    // the jump depends on anim notifies, which would never fire offscreen.
    if (bReduceOffscreenAnimation)
    {
        if (const ACharacter* character = Cast<ACharacter>(InPawn))
        {
            if (USkeletalMeshComponent* mesh = character->GetMesh())
            {
                mesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPose;
            }
        }
    }

    // Join the group of our role (role assigned in rotation by the group manager).
    RegisterWithGroupManager();

    // Populate cached collectible / flee-location lists once (they are static level actors).
    RefreshCachedLevelActors();

    if (AgentBehaviorTree)
    {
        RunBehaviorTree(AgentBehaviorTree);
    }

    // Associate the group's strategy with this agent through the blackboard,
    // so the behavior tree nodes can read it (key "PursuitStrategy").
    if (UBlackboardComponent* blackboard = GetBlackboardComponent())
    {
        if (const USDTChaseGroupSubsystem* group = CachedChaseGroupSubsystem.Get())
        {
            blackboard->SetValueAsObject(SDTBlackboardKeys::PursuitStrategy, group->GetStrategy(PursuitRole));
        }
    }
}

void ASDTAIController::OnUnPossess()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_OnUnPossess);

    CachedPlayerCharacter = nullptr;
    CachedCollectibles.Reset();
    CachedFleeLocations.Reset();
    CachedChaseGroupSubsystem = nullptr;

    Super::OnUnPossess();
}

void ASDTAIController::RefreshCachedLevelActors()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_RefreshCachedLevelActors);

    UWorld* world = GetWorld();
    if (!world)
    {
        return;
    }

    CachedCollectibles.Reset();
    CachedFleeLocations.Reset();

    for (TActorIterator<ASDTCollectible> it(world); it; ++it)
    {
        if (ASDTCollectible* c = *it)
        {
            CachedCollectibles.Add(c);
        }
    }

    for (TActorIterator<ASDTFleeLocation> it(world); it; ++it)
    {
        if (ASDTFleeLocation* f = *it)
        {
            CachedFleeLocations.Add(f);
        }
    }
}

ACharacter* ASDTAIController::GetCachedPlayerCharacter()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_GetCachedPlayerCharacter);

    if (!CachedPlayerCharacter.IsValid())
    {
        CachedPlayerCharacter = UGameplayStatics::GetPlayerCharacter(GetWorld(), 0);
    }
    return CachedPlayerCharacter.Get();
}

void ASDTAIController::GoToBestTarget(float deltaTime)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_GoToBestTarget);

    switch (m_PlayerInteractionBehavior)
    {
    case PlayerInteractionBehavior_Collect:
        MoveToRandomCollectible();
        break;

    case PlayerInteractionBehavior_Chase:
        MoveToPlayer();
        break;

    case PlayerInteractionBehavior_Flee:
        MoveToBestFleeLocation();
        break;
    }
}

void ASDTAIController::MoveToRandomCollectible()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_MoveToRandomCollectible);

    // Use the cached list; prune stale entries lazily.
    for (int32 i = CachedCollectibles.Num() - 1; i >= 0; --i)
    {
        if (!CachedCollectibles[i].IsValid())
        {
            CachedCollectibles.RemoveAtSwap(i, 1, EAllowShrinking::No);
        }
    }

    const int32 num = CachedCollectibles.Num();
    if (num == 0)
    {
        return;
    }

    // Random start index; linearly probe (not O(n^2) removal) for first available.
    const int32 start = FMath::RandRange(0, num - 1);
    for (int32 offset = 0; offset < num; ++offset)
    {
        ASDTCollectible* collectibleActor = CachedCollectibles[(start + offset) % num].Get();
        if (!collectibleActor)
        {
            continue;
        }

        if (!collectibleActor->IsOnCooldown())
        {
            MoveToLocation(collectibleActor->GetActorLocation(), 0.5f, false, true, true, false, NULL, false);
            OnMoveToTarget();
            return;
        }
    }
}

void ASDTAIController::MoveToPlayer()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_MoveToPlayer);

    ACharacter* playerCharacter = GetCachedPlayerCharacter();
    if (!playerCharacter)
    {
        return;
    }

    MoveToActor(playerCharacter, 0.5f, false, true, true, NULL, false);
    OnMoveToTarget();
}

void ASDTAIController::PlayerInteractionLoSUpdate()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_PlayerInteractionLoSUpdate);

    ACharacter* playerCharacter = GetCachedPlayerCharacter();
    const APawn* pawn = GetPawn();
    if (!playerCharacter || !pawn)
    {
        return;
    }

    FHitResult losHit;
    GetWorld()->LineTraceSingleByObjectType(
        losHit,
        pawn->GetActorLocation(),
        playerCharacter->GetActorLocation(),
        GetLoSTraceObjectTypes());

    const bool hasLosOnPlayer = losHit.GetComponent() &&
        losHit.GetComponent()->GetCollisionObjectType() == COLLISION_PLAYER;

    // Only touch the timer on state transitions.
    if (hasLosOnPlayer != m_bHadLoSLastFrame)
    {
        if (hasLosOnPlayer)
        {
            if (GetWorld()->GetTimerManager().IsTimerActive(m_PlayerInteractionNoLosTimer))
            {
                GetWorld()->GetTimerManager().ClearTimer(m_PlayerInteractionNoLosTimer);
                m_PlayerInteractionNoLosTimer.Invalidate();
            }
            if (IsInsidePlayerDebugCircle())
            {
                DrawDebugString(GetWorld(), FVector(0.f, 0.f, 10.f), TEXT("Got LoS"),
                    GetPawn(), FColor::Red, 5.f, false);
            }
        }
        else
        {
            if (!GetWorld()->GetTimerManager().IsTimerActive(m_PlayerInteractionNoLosTimer))
            {
                GetWorld()->GetTimerManager().SetTimer(
                    m_PlayerInteractionNoLosTimer,
                    this,
                    &ASDTAIController::OnPlayerInteractionNoLosDone,
                    3.f, false);
            }
            if (IsInsidePlayerDebugCircle())
            {
                DrawDebugString(GetWorld(), FVector(0.f, 0.f, 10.f), TEXT("Lost LoS"),
                    GetPawn(), FColor::Red, 5.f, false);
            }
        }
        m_bHadLoSLastFrame = hasLosOnPlayer;
    }
}

void ASDTAIController::OnPlayerInteractionNoLosDone()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_OnPlayerInteractionNoLosDone);

    GetWorld()->GetTimerManager().ClearTimer(m_PlayerInteractionNoLosTimer);

    if (IsInsidePlayerDebugCircle())
    {
        DrawDebugString(GetWorld(), FVector(0.f, 0.f, 10.f), TEXT("TIMER DONE"),
            GetPawn(), FColor::Red, 5.f, false);
    }

    if (!AtJumpSegment)
    {
        AIStateInterrupted();
        m_PlayerInteractionBehavior = PlayerInteractionBehavior_Collect;
    }
}

void ASDTAIController::MoveToBestFleeLocation()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_MoveToBestFleeLocation);

    const APawn* pawn = GetPawn();
    ACharacter* playerCharacter = GetCachedPlayerCharacter();
    if (!pawn || !playerCharacter)
    {
        return;
    }

    const FVector pawnLocation = pawn->GetActorLocation();
    const FVector playerLocation = playerCharacter->GetActorLocation();

    FVector selfToPlayer = playerLocation - pawnLocation;
    const float selfToPlayerLen = selfToPlayer.Size();
    if (selfToPlayerLen > KINDA_SMALL_NUMBER)
    {
        selfToPlayer /= selfToPlayerLen;
    }

    ASDTFleeLocation* bestFleeLocation = nullptr;
    float bestDot = -1.f;      // score proxy: higher dot => better alignment
    float bestDist = 0.f;

    // First pass: pick the best by distance + alignment using dot (no acos).
    for (const TWeakObjectPtr<ASDTFleeLocation>& weakLoc : CachedFleeLocations)
    {
        ASDTFleeLocation* fleeLocation = weakLoc.Get();
        if (!fleeLocation)
        {
            continue;
        }

        const FVector loc = fleeLocation->GetActorLocation();
        const float distToFleeLocation = FVector::Dist(loc, playerLocation);

        FVector selfToFleeLocation = loc - pawnLocation;
        const float len = selfToFleeLocation.Size();
        if (len <= KINDA_SMALL_NUMBER)
        {
            continue;
        }
        selfToFleeLocation /= len;

        const float dot = FVector::DotProduct(selfToPlayer, selfToFleeLocation);

        // We need to maximize (dist + angle*100). Compare via a cheap score
        // that preserves ordering without acos: dist + (1 - dot) * 100 * K.
        // (1 - dot) is monotonic in the angle over [0, pi].
        const float score = distToFleeLocation + (1.f - dot) * 100.f;

        if (score > bestDist)
        {
            bestDist = score;
            bestDot = dot;
            bestFleeLocation = fleeLocation;
        }
    }

    if (bestFleeLocation)
    {
        MoveToLocation(bestFleeLocation->GetActorLocation(), 0.5f, false, true, false, false, NULL, false);
        OnMoveToTarget();
    }
}

void ASDTAIController::OnMoveToTarget()
{
    m_ReachedTarget = false;
}

void ASDTAIController::RotateTowards(const FVector& targetLocation)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_RotateTowards);

    if (!targetLocation.IsZero())
    {
        FVector direction = targetLocation - GetPawn()->GetActorLocation();
        FRotator targetRotation = direction.Rotation();

        targetRotation.Yaw = FRotator::ClampAxis(targetRotation.Yaw);

        SetControlRotation(targetRotation);
    }
}

void ASDTAIController::SetActorLocation(const FVector& targetLocation)
{
    GetPawn()->SetActorLocation(targetLocation);
}

void ASDTAIController::OnMoveCompleted(FAIRequestID RequestID, const FPathFollowingResult& Result)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_OnMoveCompleted);

    Super::OnMoveCompleted(RequestID, Result);

    m_ReachedTarget = true;
}

void ASDTAIController::ShowNavigationPath()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_ShowNavigationPath);

    if (!IsInsidePlayerDebugCircle())
    {
        return;
    }

    if (UPathFollowingComponent* pathFollowingComponent = GetPathFollowingComponent())
    {
        if (pathFollowingComponent->HasValidPath())
        {
            const FNavPathSharedPtr path = pathFollowingComponent->GetPath();
            const TArray<FNavPathPoint>& pathPoints = path->GetPathPoints(); // no copy

            for (int32 i = 0; i < pathPoints.Num(); ++i)
            {
                DrawDebugSphere(GetWorld(), pathPoints[i].Location, 10.f, 8, FColor::Yellow);

                if (i != 0)
                {
                    DrawDebugLine(GetWorld(), pathPoints[i].Location, pathPoints[i - 1].Location, FColor::Yellow);
                }
            }
        }
    }
}

void ASDTAIController::UpdatePlayerInteraction(float deltaTime)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_UpdatePlayerInteraction);

    // Finish jump before updating AI state.
    if (AtJumpSegment)
    {
        return;
    }

    APawn* selfPawn = GetPawn();
    if (!selfPawn)
    {
        return;
    }

    ACharacter* playerCharacter = GetCachedPlayerCharacter();
    if (!playerCharacter)
    {
        return;
    }

    // Throttle the expensive sweep. Stagger per-AI so the load is spread.
    m_DetectionTickCounter = (m_DetectionTickCounter + 1) % kDetectionSweepInterval;
    const bool bRunSweep = (m_DetectionTickCounter == (GetUniqueID() % kDetectionSweepInterval));

    if (bRunSweep)
    {
        TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_UpdatePlayerInteraction_Sweep);

        const FVector detectionStartLocation = selfPawn->GetActorLocation() +
            selfPawn->GetActorForwardVector() * m_DetectionCapsuleForwardStartingOffset;
        const FVector detectionEndLocation = detectionStartLocation +
            selfPawn->GetActorForwardVector() * m_DetectionCapsuleHalfLength * 2;

        TArray<FHitResult> allDetectionHits;
        GetWorld()->SweepMultiByObjectType(
            allDetectionHits,
            detectionStartLocation,
            detectionEndLocation,
            FQuat::Identity,
            GetDetectionObjectTypes(),
            FCollisionShape::MakeSphere(m_DetectionCapsuleRadius));

        GetHightestPriorityDetectionHit(allDetectionHits, m_LastDetectionHit);

        if (IsInsidePlayerDebugCircle())
        {
            DrawDebugCapsule(
                GetWorld(),
                detectionStartLocation + m_DetectionCapsuleHalfLength * selfPawn->GetActorForwardVector(),
                m_DetectionCapsuleHalfLength,
                m_DetectionCapsuleRadius,
                selfPawn->GetActorQuat() * selfPawn->GetActorUpVector().ToOrientationQuat(),
                FColor::Blue);
        }
    }

    // Use the last cached hit on non-sweep frames.
    UpdatePlayerInteractionBehavior(m_LastDetectionHit, deltaTime);

    if (GetMoveStatus() == EPathFollowingStatus::Idle)
    {
        m_ReachedTarget = true;
    }

    if (IsInsidePlayerDebugCircle())
    {
        const TCHAR* debugString = TEXT("");
        switch (m_PlayerInteractionBehavior)
        {
        case PlayerInteractionBehavior_Chase:   debugString = TEXT("Chase");   break;
        case PlayerInteractionBehavior_Flee:    debugString = TEXT("Flee");    break;
        case PlayerInteractionBehavior_Collect: debugString = TEXT("Collect"); break;
        }
        DrawDebugString(GetWorld(), FVector(0.f, 0.f, 5.f), debugString, GetPawn(), FColor::Orange, 0.f, false);
    }
}

bool ASDTAIController::HasLoSOnHit(const FHitResult& hit)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_HasLoSOnHit);

    if (!hit.GetComponent())
    {
        return false;
    }

    FVector hitDirection = hit.ImpactPoint - hit.TraceStart;
    hitDirection.Normalize();

    FHitResult losHit;
    FCollisionQueryParams queryParams = FCollisionQueryParams();
    queryParams.AddIgnoredActor(hit.GetActor());

    GetWorld()->LineTraceSingleByObjectType(
        losHit,
        hit.TraceStart,
        hit.ImpactPoint + hitDirection,
        GetLOSHitObjectTypes(),
        queryParams);

    return losHit.GetActor() == nullptr;
}

void ASDTAIController::AIStateInterrupted()
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_AIStateInterrupted);

    StopMovement();
    m_ReachedTarget = true;
}

ASDTAIController::PlayerInteractionBehavior ASDTAIController::GetCurrentPlayerInteractionBehavior(const FHitResult& hit)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_GetCurrentPlayerInteractionBehavior);

    if (m_PlayerInteractionBehavior == PlayerInteractionBehavior_Collect)
    {
        if (!hit.GetComponent())
        {
            return PlayerInteractionBehavior_Collect;
        }

        if (hit.GetComponent()->GetCollisionObjectType() != COLLISION_PLAYER)
        {
            return PlayerInteractionBehavior_Collect;
        }

        if (!HasLoSOnHit(hit))
        {
            return PlayerInteractionBehavior_Collect;
        }

        return SDTUtils::IsPlayerPoweredUp(GetWorld())
            ? PlayerInteractionBehavior_Flee
            : PlayerInteractionBehavior_Chase;
    }
    else
    {
        PlayerInteractionLoSUpdate();

        return SDTUtils::IsPlayerPoweredUp(GetWorld())
            ? PlayerInteractionBehavior_Flee
            : PlayerInteractionBehavior_Chase;
    }
}

void ASDTAIController::GetHightestPriorityDetectionHit(const TArray<FHitResult>& hits, FHitResult& outDetectionHit)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_GetHightestPriorityDetectionHit);

    for (const FHitResult& hit : hits)
    {
        if (UPrimitiveComponent* component = hit.GetComponent())
        {
            if (component->GetCollisionObjectType() == COLLISION_PLAYER)
            {
                // Can't get more important than the player.
                outDetectionHit = hit;
                return;
            }
            else if (component->GetCollisionObjectType() == COLLISION_COLLECTIBLE)
            {
                outDetectionHit = hit;
            }
        }
    }
}

void ASDTAIController::UpdatePlayerInteractionBehavior(const FHitResult& detectionHit, float deltaTime)
{
    TRACE_CPUPROFILER_EVENT_SCOPE(ASDTAIController_UpdatePlayerInteractionBehavior);

    PlayerInteractionBehavior currentBehavior = GetCurrentPlayerInteractionBehavior(detectionHit);

    if (currentBehavior != m_PlayerInteractionBehavior)
    {
        m_PlayerInteractionBehavior = currentBehavior;
        AIStateInterrupted();
    }
}

bool ASDTAIController::IsInsidePlayerDebugCircle() const
{
    if (!CachedPlayerCharacter.IsValid())
    {
        return false;
    }

    const ASoftDesignTrainingMainCharacter* Player =
        Cast<ASoftDesignTrainingMainCharacter>(CachedPlayerCharacter.Get());
    if (!Player)
    {
        return false;
    }

    const APawn* MyPawn = GetPawn();
    if (!MyPawn)
    {
        return false;
    }

    return Player->IsInsideDebugCircle(MyPawn->GetActorLocation());
}