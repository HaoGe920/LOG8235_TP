// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "SDTBaseAIController.h"
#include "SDTPursuitRole.h"
#include "SDTAIController.generated.h"

class UBehaviorTree;
class ASDTCollectible;
class ASDTFleeLocation;
class USDTChaseGroupSubsystem;

UCLASS(ClassGroup = AI, config = Game)
class SOFTDESIGNTRAINING_API ASDTAIController : public ASDTBaseAIController
{
    GENERATED_BODY()

public:
    ASDTAIController(const FObjectInitializer &ObjectInitializer = FObjectInitializer::Get());

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AI)
    float m_DetectionCapsuleHalfLength = 500.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AI)
    float m_DetectionCapsuleRadius = 250.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AI)
    float m_DetectionCapsuleForwardStartingOffset = 100.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AI)
    UCurveFloat *JumpCurve;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AI)
    float JumpApexHeight = 300.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AI)
    float JumpSpeed = 1.f;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = AI)
    bool AtJumpSegment = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = AI)
    bool InAir = false;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = AI)
    bool Landing = false;

    virtual void OnPossess(APawn *InPawn) override;

    UPROPERTY(EditDefaultsOnly, Category = "AI")
    TObjectPtr<UBehaviorTree> AgentBehaviorTree;

    UFUNCTION(BlueprintCallable, Category = "AI")
    void MoveToRandomCollectible();

    UPROPERTY(EditAnywhere, Category = "Debug")
    bool bDrawChaseGroup = true;

    UPROPERTY(EditAnywhere, Category = "Debug")
    bool bDrawPursuitRole = true;

    // Offscreen, keep ticking the animation graph (the jump anim notifies drive
    // InAir / Landing) but skip bone refresh and skinning. Applied in OnPossess.
    UPROPERTY(EditAnywhere, Category = "Performance")
    bool bReduceOffscreenAnimation = true;

    // Joins the group manager (role assigned once, in rotation). Idempotent.
    bool RegisterWithGroupManager();

    // Assigned once by the group manager (USDTChaseGroupSubsystem) in OnPossess.
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "AI|Pursuit")
    ESDTPursuitRole PursuitRole = ESDTPursuitRole::Direct;

    ESDTPursuitRole GetPursuitRole() const { return PursuitRole; }

    // True once the group manager has added this agent to its role's group.
    bool IsPursuitRoleAssigned() const { return m_bPursuitRoleAssigned; }

protected:
    enum PlayerInteractionBehavior
    {
        PlayerInteractionBehavior_Collect,
        PlayerInteractionBehavior_Chase,
        PlayerInteractionBehavior_Flee
    };

    void GetHightestPriorityDetectionHit(const TArray<FHitResult> &hits, FHitResult &outDetectionHit);
    void UpdatePlayerInteractionBehavior(const FHitResult &detectionHit, float deltaTime);
    PlayerInteractionBehavior GetCurrentPlayerInteractionBehavior(const FHitResult &hit);
    bool HasLoSOnHit(const FHitResult &hit);
    void MoveToPlayer();
    void MoveToBestFleeLocation();
    void PlayerInteractionLoSUpdate();
    void OnPlayerInteractionNoLosDone();
    void OnMoveToTarget();
    bool IsInsidePlayerDebugCircle() const;

public:
    virtual void OnMoveCompleted(FAIRequestID RequestID, const FPathFollowingResult &Result) override;
    void RotateTowards(const FVector &targetLocation);
    void SetActorLocation(const FVector &targetLocation);
    void AIStateInterrupted();
    void Tick(float DeltaSeconds) override;

private:
    virtual void GoToBestTarget(float deltaTime) override;
    virtual void UpdatePlayerInteraction(float deltaTime) override;
    virtual void ShowNavigationPath() override;

protected:
    FVector m_JumpTarget;
    FRotator m_ObstacleAvoidanceRotation;
    FTimerHandle m_PlayerInteractionNoLosTimer;
    PlayerInteractionBehavior m_PlayerInteractionBehavior;

    // -----------------------------------------------------------------------
    // Cached lookups (populated in OnPossess, cleared in OnUnPossess)
    // -----------------------------------------------------------------------
    TWeakObjectPtr<ACharacter> CachedPlayerCharacter;
    TWeakObjectPtr<USDTChaseGroupSubsystem> CachedChaseGroupSubsystem;
    TArray<TWeakObjectPtr<ASDTCollectible>> CachedCollectibles;
    TArray<TWeakObjectPtr<ASDTFleeLocation>> CachedFleeLocations;

    // -----------------------------------------------------------------------
    // Detection sweep throttle / LoS transition tracking
    // -----------------------------------------------------------------------
    int32 m_DetectionTickCounter = 0;
    FHitResult m_LastDetectionHit;
    bool m_bHadLoSLastFrame = false;

    // Guards against consuming a second role if the pawn is re-possessed.
    bool m_bPursuitRoleAssigned = false;

    // -----------------------------------------------------------------------
    // Helpers
    // -----------------------------------------------------------------------
    void RefreshCachedLevelActors();
    ACharacter *GetCachedPlayerCharacter();

    virtual void OnUnPossess() override;
};