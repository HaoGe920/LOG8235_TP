// Fill out your copyright notice in the Description page of Project Settings.

#include "SoftDesignTrainingMainCharacter.h"
#include "SoftDesignTraining.h"

#include "Camera/CameraComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "SDTChaseGroupSubsystem.h"
#include "Engine/World.h"

ASoftDesignTrainingMainCharacter::ASoftDesignTrainingMainCharacter()
{
    m_IsPoweredUp = false;

    // Create a camera boom...
    m_CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
    m_CameraBoom->SetupAttachment(RootComponent);
    m_CameraBoom->SetUsingAbsoluteRotation(true); // Don't want arm to rotate when character does
    m_CameraBoom->TargetArmLength = 800.f;
    m_CameraBoom->SetRelativeRotation(FRotator(-60.f, 0.f, 0.f));
    m_CameraBoom->bDoCollisionTest = false; // Don't want to pull camera in when it collides with level

                                            // Create a camera...
    m_TopDownCameraComponent = CreateDefaultSubobject<UCameraComponent>(TEXT("TopDownCamera"));
    m_TopDownCameraComponent->SetupAttachment(m_CameraBoom, USpringArmComponent::SocketName);
    m_TopDownCameraComponent->bUsePawnControlRotation = false; // Camera does not rotate relative to arm;
}

void ASoftDesignTrainingMainCharacter::OnBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComponent, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
{
    Super::OnBeginOverlap(OverlappedComponent, OtherActor, OtherComponent, OtherBodyIndex, bFromSweep, SweepResult);

    if (ASoftDesignTrainingCharacter* character = Cast<ASoftDesignTrainingCharacter>(OtherActor))
    {
        if (!IsPoweredUp())
        {
            if (USDTChaseGroupSubsystem* Group =
                GetWorld()->GetSubsystem<USDTChaseGroupSubsystem>())
            {
                Group->OnPlayerDeath(GetWorld()->GetTimeSeconds());
            }
            SetActorLocation(m_StartingPosition);
        }
    }
}

void ASoftDesignTrainingMainCharacter::OnCollectPowerUp()
{
    m_IsPoweredUp = true;
    if (USDTChaseGroupSubsystem* Group =
        GetWorld()->GetSubsystem<USDTChaseGroupSubsystem>())
    {
        Group->DissolveGroup(TEXT("power-up"));
    }

    GetMesh()->SetMaterial(0, m_PoweredUpMaterial);

    GetWorld()->GetTimerManager().SetTimer(m_PowerUpTimer, this, &ASoftDesignTrainingMainCharacter::OnPowerUpDone, m_PowerUpDuration, false);
}

void ASoftDesignTrainingMainCharacter::OnPowerUpDone()
{
    m_IsPoweredUp = false;

    GetMesh()->SetMaterial(0, nullptr);

    GetWorld()->GetTimerManager().ClearTimer(m_PowerUpTimer);
}

// Fill out your copyright notice in the Description page of Project Settings.
#include "DrawDebugHelpers.h"

// ... your existing constructor, OnBeginOverlap, OnCollectPowerUp, Die, etc. ...

void ASoftDesignTrainingMainCharacter::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);

    // Always-on debug circle around the player.
    // No master switch — this is intentionally unconditional so the AI debug
    // filter below is always meaningful.
    if (UWorld* World = GetWorld())
    {
        const FVector Center = GetActorLocation();

        // Flat circle on the ground plane so it reads as a gameplay radius.
        DrawDebugCircle(
            World,
            Center,
            m_DebugCircleRadius,
            /*Segments=*/64,
            m_DebugCircleColor,
            /*bPersistentLines=*/false,
            /*LifeTime=*/0.f,          // re-issued every frame
            /*DepthPriority=*/0,
            /*Thickness=*/2.f,
            FVector(1.f, 0.f, 0.f),    // X axis of the circle
            FVector(0.f, 1.f, 0.f),    // Y axis of the circle
            /*bDrawAxis=*/false);
    }
}

bool ASoftDesignTrainingMainCharacter::IsInsideDebugCircle(const FVector& WorldLocation) const
{
    // Horizontal (2D) distance so vertical offset (jump height) doesn't matter.
    const FVector Delta = WorldLocation - GetActorLocation();
    return Delta.SizeSquared2D() <= (m_DebugCircleRadius * m_DebugCircleRadius);
}