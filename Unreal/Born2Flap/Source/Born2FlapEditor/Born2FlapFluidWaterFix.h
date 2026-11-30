#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "Born2FlapFluidWaterFix.generated.h"

// Probes (and optionally repairs) the Niagara Fluids Shallow-Water system
// NS_ShiomoriFluidWater: dumps each emitter's renderers + material bindings so
// we can pin the missing foam / transparency to the exact renderer + material.
UCLASS()
class UBorn2FlapFluidWaterFixCommandlet : public UCommandlet
{
    GENERATED_BODY()

public:
    UBorn2FlapFluidWaterFixCommandlet();

    virtual int32 Main(const FString& Params) override;
};
