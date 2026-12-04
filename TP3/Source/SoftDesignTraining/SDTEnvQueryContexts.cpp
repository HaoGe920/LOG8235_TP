#include "SDTEnvQueryContexts.h"

#include "EnvironmentQuery/EnvQueryTypes.h"
#include "EnvironmentQuery/Items/EnvQueryItemType_Point.h"
#include "GameFramework/Pawn.h"
#include "SDTAIController.h"
#include "SDTChaseGroupSubsystem.h"

namespace
{
    const APawn* GetQuerierPawn(const FEnvQueryInstance& QueryInstance)
    {
        return Cast<APawn>(QueryInstance.Owner.Get());
    }

    const ASDTAIController* GetQuerierController(const FEnvQueryInstance& QueryInstance)
    {
        const APawn* Pawn = GetQuerierPawn(QueryInstance);
        return Pawn ? Cast<ASDTAIController>(Pawn->GetController()) : nullptr;
    }

    const USDTChaseGroupSubsystem* GetGroupManager(const FEnvQueryInstance& QueryInstance)
    {
        const UWorld* World = QueryInstance.World;
        return World ? World->GetSubsystem<USDTChaseGroupSubsystem>() : nullptr;
    }
}

void UEnvQueryContext_SDTGroupObjective::ProvideContext(
    FEnvQueryInstance& QueryInstance, FEnvQueryContextData& ContextData) const
{
    const APawn* Pawn = GetQuerierPawn(QueryInstance);
    const ASDTAIController* Controller = GetQuerierController(QueryInstance);
    const USDTChaseGroupSubsystem* Group = GetGroupManager(QueryInstance);
    if (!Pawn)
    {
        return;
    }

    FVector Location = Pawn->GetActorLocation();
    if (Group && Controller)
    {
        if (const TOptional<FVector> Objective = Group->GetGroupObjective(*Controller))
        {
            Location = Objective.GetValue();
        }
        else if (const TOptional<FVector> LastKnown = Group->GetLastKnownPlayerLocation())
        {
            Location = LastKnown.GetValue();
        }
    }

    UEnvQueryItemType_Point::SetContextHelper(ContextData, Location);
}

void UEnvQueryContext_SDTGroupMates::ProvideContext(
    FEnvQueryInstance& QueryInstance, FEnvQueryContextData& ContextData) const
{
    const ASDTAIController* Controller = GetQuerierController(QueryInstance);
    const USDTChaseGroupSubsystem* Group = GetGroupManager(QueryInstance);
    if (!Controller || !Group)
    {
        return;
    }

    TArray<FVector> Points;
    Group->GetGroupMateDestinations(*Controller, Points);
    if (!Points.IsEmpty())
    {
        UEnvQueryItemType_Point::SetContextHelper(ContextData, Points);
    }
}
