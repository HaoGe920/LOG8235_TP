// Fill out your copyright notice in the Description page of Project Settings.

#pragma once

#include "CoreMinimal.h"
#include "SoftDesignTrainingCharacter.h"
#include "SoftDesignTrainingMainCharacter.generated.h"

/**
 * 
 */
UCLASS()
class SOFTDESIGNTRAINING_API ASoftDesignTrainingMainCharacter : public ASoftDesignTrainingCharacter
{
    GENERATED_BODY()
public:
    ASoftDesignTrainingMainCharacter();

    virtual void OnCollectPowerUp() override;
    virtual void Die() override;

    bool IsPoweredUp() { return m_IsPoweredUp; }

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
    float m_DebugCircleRadius = 1500.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Debug")
    FColor m_DebugCircleColor = FColor::Cyan;

    void Tick(float DeltaSeconds);

    /** True if WorldLocation is horizontally within m_DebugCircleRadius of the player. */
    UFUNCTION(BlueprintCallable, Category = "Debug")
    bool IsInsideDebugCircle(const FVector& WorldLocation) const;

    float GetDebugCircleRadius() const { return m_DebugCircleRadius; }

protected:
    virtual void OnBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComponent, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult) override;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Camera, meta = (AllowPrivateAccess = "true"))
        class UCameraComponent* m_TopDownCameraComponent;

    UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = Camera, meta = (AllowPrivateAccess = "true"))
        class USpringArmComponent* m_CameraBoom;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AI)
        float m_PowerUpDuration = 10.f;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = AI)
        UMaterialInterface* m_PoweredUpMaterial;

    void OnPowerUpDone();

    bool m_IsPoweredUp;
    FTimerHandle m_PowerUpTimer;
};
