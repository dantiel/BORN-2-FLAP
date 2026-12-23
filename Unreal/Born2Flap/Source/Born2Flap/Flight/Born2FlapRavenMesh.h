#pragma once
#include "CoreMinimal.h"
#include "Math/Color.h"

class AActor;
class USceneComponent;
class UProceduralMeshComponent;

// Undeformed geometry of the flexible manta tail's procedural mesh section.
// Positions and Normals are rebuilt every frame from the physics bend mode;
// Triangles, UV and Colors are static and passed through unchanged.
struct FMantaTailMeshData
{
    TArray<FVector> Positions;
    TArray<int32> Triangles;
    TArray<FVector> Normals;
    TArray<FVector2D> UV;
    TArray<FLinearColor> Colors;
};

// Procedural raven-crow airframe shared by the player pawn and the replay
// spirits, so every shadow doppelgänger uses the exact same model as the original.
namespace Born2FlapRaven
{
    // Builds the folded-shard raven-crow mesh under Parent. Creates its own
    // "RavenCrow" scene root (returned). OutLeftShoulder/OutRightShoulder
    // receive the two components that drive wing flap. Safe to call once per
    // owner; returns nullptr when Owner or Parent is null.
    // OutMantaTailMesh/OutMantaTailData receive the flexible tail's procedural
    // mesh and its undeformed geometry (design 6 only), so the pawn can bend it.
    USceneComponent* Build(AActor* Owner, USceneComponent* Parent,
                           TObjectPtr<USceneComponent>& OutLeftShoulder,
                           TObjectPtr<USceneComponent>& OutRightShoulder,
                           TObjectPtr<USceneComponent>& OutTailPivot, int32 Design=0,
                           TArray<TObjectPtr<USceneComponent>>* OutTailSegments=nullptr,
                           UProceduralMeshComponent** OutMantaTailMesh=nullptr,
                           FMantaTailMeshData* OutMantaTailData=nullptr,
                           TObjectPtr<USceneComponent>* OutLeftWrist=nullptr,
                           TObjectPtr<USceneComponent>* OutRightWrist=nullptr,
                           TObjectPtr<USceneComponent>* OutLeftTailV=nullptr,
                           TObjectPtr<USceneComponent>* OutRightTailV=nullptr,
                           TObjectPtr<USceneComponent>* OutLeftElevon=nullptr,
                           TObjectPtr<USceneComponent>* OutRightElevon=nullptr);

    // Builds the Dune ornithopter (a four-wing helicopter-dragonfly): a long
    // narrow dragonfly fuselage (large compound eyes, tapered abdomen, NO tail
    // fan) plus two wing pairs — front (back-swept, mounted forward) and back
    // (forward-swept, mounted aft). Each pair owns its left/right shoulder so
    // the pawn can flap them independently (front/back phase shift).
    USceneComponent* BuildDune(AActor* Owner, USceneComponent* Parent,
                               TObjectPtr<USceneComponent>& OutFrontLeftShoulder,
                               TObjectPtr<USceneComponent>& OutFrontRightShoulder,
                               TObjectPtr<USceneComponent>& OutBackLeftShoulder,
                               TObjectPtr<USceneComponent>& OutBackRightShoulder);

    // Builds the Arthurdactylus — a giant 4.5 m forward-swept gearbox
    // ornithopter: a long crest-and-beak head on a servo-yawed neck, a gearbox
    // thorax + tapering abdomen, two broad forward-swept membrane wings on
    // flapping shoulders, and two servo legs for weight-shift pitch/roll.
    USceneComponent* BuildArthur(AActor* Owner, USceneComponent* Parent,
                                 TObjectPtr<USceneComponent>& OutLeftShoulder,
                                 TObjectPtr<USceneComponent>& OutRightShoulder,
                                 TObjectPtr<USceneComponent>& OutNeckPivot,
                                 TObjectPtr<USceneComponent>& OutLeftLeg,
                                 TObjectPtr<USceneComponent>& OutRightLeg,
                                 UProceduralMeshComponent** OutLeftWing=nullptr,
                                 UProceduralMeshComponent** OutRightWing=nullptr,
                                 FMantaTailMeshData* OutLeftWingData=nullptr,
                                 FMantaTailMeshData* OutRightWingData=nullptr,
                                 TArray<float>* OutLeftWingWeight=nullptr,
                                 TArray<float>* OutRightWingWeight=nullptr,
                                 UProceduralMeshComponent** OutLeftArmFoam=nullptr,
                                 UProceduralMeshComponent** OutRightArmFoam=nullptr,
                                 FMantaTailMeshData* OutLeftArmFoamData=nullptr,
                                 FMantaTailMeshData* OutRightArmFoamData=nullptr);

    // Builds the Ravenstone experimental airframe — the man-carrying ribbed
    // membrane ornithopter from the Ravenstone works hangar: a wooden-spar
    // fuselage with a seated pilot, one pair of cambered swept membrane wings on
    // flapping shoulders, and a tail empennage (horizontal elevator + vertical
    // fin). Shared source: the flyable model (design 12) and the hangar's static
    // exhibits both call this builder; consumers scale it 8.5× to full size.
    USceneComponent* BuildRavenstone(AActor* Owner, USceneComponent* Parent,
                                     TObjectPtr<USceneComponent>& OutLeftShoulder,
                                     TObjectPtr<USceneComponent>& OutRightShoulder,
                                     TObjectPtr<USceneComponent>& OutTailPivot);
}