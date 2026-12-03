#include "Born2FlapCharacterPreview.h"
#include "Components/PoseableMeshComponent.h"

void UBorn2FlapCharacterPreview::RefreshPose(UPoseableMeshComponent* Component)
{
    if (IsValid(Component))
    {
        Component->RefreshBoneTransforms();
    }
}
