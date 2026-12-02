// Fill out your copyright notice in the Description page of Project Settings.

#include "SDTChaseGroupSubsystem.h"

#include "AIController.h"
#include "SDTUtils.h"

bool USDTChaseGroupSubsystem::CanJoin() const
{
    const UWorld* World = GetWorld();
    return World && !SDTUtils::IsPlayerPoweredUp(const_cast<UWorld*>(World));
}

void USDTChaseGroupSubsystem::RegisterAgent(AAIController& Controller)
{
    if (!CanJoin())
    {
        return;   // no new group while the player is powered up
    }

    const TWeakObjectPtr<AAIController> Member(&Controller);
    if (Members.Contains(Member))
    {
        return;
    }

    Members.Add(Member);
    UE_LOG(LogTemp, Log, TEXT("TP3 Groupe | %s inscrit"), *Controller.GetName());
}

void USDTChaseGroupSubsystem::ReportPlayerSeen(
    const AAIController& Controller, const FVector& Location, float Now)
{
    if (!CanJoin())
    {
        return;   // no new group while the player is powered up
    }
    // Auto-join: any agent that reports a sighting becomes a member.
    // This removes the ordering dependency between registration and the first
    // sighting, so the group reforms immediately after any DissolveGroup
    // (power-up / player death / lost-sight) as soon as one agent re-acquires LoS.
    Members.Add(TWeakObjectPtr<AAIController>(
        const_cast<AAIController*>(&Controller)));

    LastKnownPlayerLocation = Location;
    LastGroupSightingTime = Now;
}

TOptional<FVector> USDTChaseGroupSubsystem::GetRecentPlayerLocation(
    const AAIController& Controller, float Now) const
{
    if (Members.Contains(TWeakObjectPtr<AAIController>(
        const_cast<AAIController*>(&Controller)))
        && LastKnownPlayerLocation.IsSet()
        && Now - LastGroupSightingTime <= 3.f)
    {
        return LastKnownPlayerLocation;
    }

    return {};
}

void USDTChaseGroupSubsystem::ExpireIfPlayerLost(float Now)
{
    if (Members.IsEmpty() || !LastKnownPlayerLocation.IsSet()
        || Now - LastGroupSightingTime <= 3.f)
    {
        return;
    }

    DissolveGroup(TEXT("joueur perdu"));
}

void USDTChaseGroupSubsystem::DissolveGroup(const TCHAR* Reason)
{
    if (!Members.IsEmpty())
    {
        UE_LOG(LogTemp, Log, TEXT("TP3 Groupe | %s | %d membres retires"),
            Reason, Members.Num());
    }

    Members.Reset();
    LastKnownPlayerLocation.Reset();
    LastGroupSightingTime = 0.f;
}

void USDTChaseGroupSubsystem::OnPlayerDeath(float Now)
{
    LastPlayerDeathTime = Now;
    DissolveGroup(TEXT("joueur mort"));
}

bool USDTChaseGroupSubsystem::IsMember(AAIController& Controller) const
{
    return Members.Contains(TWeakObjectPtr<AAIController>(&Controller));
}