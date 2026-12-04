#pragma once

#include "CoreMinimal.h"
#include "EnvironmentQuery/EnvQueryContext.h"
#include "SDTEnvQueryContexts.generated.h"

// The querier's group objective (falls back to the player's last known
// position, then to the querier itself).
UCLASS(meta = (DisplayName = "SDT Group Objective"))
class SOFTDESIGNTRAINING_API UEnvQueryContext_SDTGroupObjective : public UEnvQueryContext
{
    GENERATED_BODY()

public:
    virtual void ProvideContext(FEnvQueryInstance& QueryInstance, FEnvQueryContextData& ContextData) const override;
};

// Where the querier's group mates are heading (their PursuitTarget), or where
// they stand if they have none. Score "far from" this to spread the group.
UCLASS(meta = (DisplayName = "SDT Group Mates"))
class SOFTDESIGNTRAINING_API UEnvQueryContext_SDTGroupMates : public UEnvQueryContext
{
    GENERATED_BODY()

public:
    virtual void ProvideContext(FEnvQueryInstance& QueryInstance, FEnvQueryContextData& ContextData) const override;
};
