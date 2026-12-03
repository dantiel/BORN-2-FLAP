#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Born2FlapCharacterPreview.generated.h"

class UPoseableMeshComponent;

/** Explicit refresh for deterministic editor Python character pose reviews. */
UCLASS()
class BORN2FLAP_API UBorn2FlapCharacterPreview : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintCallable, Category="Born2Flap|Diagnostics")
    static void RefreshPose(UPoseableMeshComponent* Component);
};
