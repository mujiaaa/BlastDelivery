#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "BDCameraFeedback.generated.h"

class ACameraActor;
class ABDCharacter;
class UStaticMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;

USTRUCT()
struct FBDFadedWall
{
    GENERATED_BODY()
    UPROPERTY() TWeakObjectPtr<UStaticMeshComponent> Mesh;
    UPROPERTY() TArray<TObjectPtr<UMaterialInterface>> Originals;
    UPROPERTY() TArray<TObjectPtr<UMaterialInstanceDynamic>> Fades;
    float Opacity = 1.f;
    bool bOccluding = false;
};

// Presentation only: never changes collision, camera actors' transforms or forces.
UCLASS()
class BLASTDELIVERY568_API UBDCameraFeedback : public UActorComponent
{
    GENERATED_BODY()
public:
    UBDCameraFeedback();
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    void Update(float DeltaSeconds, ACameraActor* Camera, ABDCharacter* Player,
        float BaseOrthoWidth, float BaseFOV, bool bGameplay);
    void NotifyExplosion(const FVector& Position, float Radius, float Strength);
    void ResetPresentation();
    float GetZoomFraction() const { return ZoomFraction; }
    float GetShakeStrength() const { return ShakeStrength; }
    int32 GetFadedWallCount() const { return FadedWalls.Num(); }
    // The aim projection uses this unmodified lens, so charge zoom and screen
    // shake never move the mouse's intended point in the world.
    bool DeprojectStableScreenPosition(const FVector2D& Pixel, FVector& Origin, FVector& Direction) const;
private:
    UPROPERTY() TWeakObjectPtr<ACameraActor> ActiveCamera;
    UPROPERTY() TArray<FBDFadedWall> FadedWalls;
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Candidates;
    float BaseWidth = 3000.f;
    float BaseFieldOfView = 75.f;
    float ZoomFraction = 0.f;
    float ShakeRemaining = 0.f;
    float ShakeStrength = 0.f;
    float Phase = 0.f;
    float ScanCountdown = 0.f;
    float CandidatesCountdown = 0.f;
    void UpdateOcclusion(float DeltaSeconds, ACameraActor* Camera, ABDCharacter* Player, bool bEnabled);
    void RestoreWall(FBDFadedWall& Wall);
    void ClearLens();
};
