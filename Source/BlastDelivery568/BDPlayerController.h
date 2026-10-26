#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "BDPlayerController.generated.h"

class ACameraActor;
class ABDCharacter;
class SWidget;
class UBDLocalMultiplayer;
class UBDCameraFeedback;

UCLASS()
class BLASTDELIVERY568_API ABDPlayerController : public APlayerController
{
    GENERATED_BODY()
public:
    ABDPlayerController();
    virtual void BeginPlay() override;
    virtual void SetupInputComponent() override;
    virtual bool InputKey(const FInputKeyEventArgs& Params) override;
    virtual void PlayerTick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    void TogglePause();
    void Restart();
    void PressBomb();
    void ReleaseBomb();
    void ThrowBomb();
    void SetTutorialView(const FVector& Center);
    void SetPlaygroundView(const FVector& Center, float Width, float Height);
    // Follow an initialized room view while retaining the active camera mode and feedback.
    void FollowPlaygroundView(const FVector& Center, float Width, float Height);
    // Translate the initialized room view without changing camera mode or feedback.
    void FollowTutorialView(const FVector& Center);
    float GetBaseViewWidth() const;
    void RefreshAlphaInput();
    float GetViewWidth() const;
    void CycleCameraView();
    int32 GetCameraViewIndex() const { return CameraViewIndex; }
    void ResetBombInput();
    UBDLocalMultiplayer* GetLocalMultiplayer() const { return LocalMultiplayer; }
    void NotifyExplosionFeedback(const FVector& Center, float Radius, float Strength = 1.f);
    UBDCameraFeedback* GetCameraFeedback() const { return CameraFeedback; }
private:
    bool CanUseGameplayInput() const;
    bool CanUseExperimentInput() const;
    void UpdateCameraFraming();
    void UpdateCameraPresentation(float DeltaSeconds, bool bGameplay);
    void UpdateExperimentalCamera(ABDCharacter* Courier);
    void RestoreOverheadCamera();
    void UpdateMouseAim(ABDCharacter* Courier);
    UPROPERTY(EditDefaultsOnly, Category="Camera") float OverheadPitch = -65.f;
    UPROPERTY(EditDefaultsOnly, Category="Camera") float CameraDistance = 3100.f;
    // The small left offset leaves room for the existing tutorial HUD.
    UPROPERTY(EditDefaultsOnly, Category="Camera") FVector ViewCenter = FVector(-250, 0, 65);
    UPROPERTY(EditDefaultsOnly, Category="Camera") float MinimumViewWidth = 2600.f;
    UPROPERTY(EditDefaultsOnly, Category="Camera") float MinimumViewHeight = 2350.f;
    UPROPERTY() TObjectPtr<ACameraActor> RoomCamera;
    UPROPERTY() TObjectPtr<ACameraActor> ExperimentalCamera;
    TWeakObjectPtr<ABDCharacter> FirstPersonHiddenPawn;
    int32 CameraViewIndex = 0;
    UPROPERTY() TObjectPtr<UBDLocalMultiplayer> LocalMultiplayer;
    UPROPERTY() TObjectPtr<UBDCameraFeedback> CameraFeedback;
    bool bBombButtonDown = false;
    bool bLeftBombButtonDown = false;
    bool bMirrorBaseClickDown = false;
    void LeftPressed();
    void LeftReleased();
    void ToggleHUD();
    void GamepadBack();
    void ToggleTuning();
    void DebugComplete();
    void AirportSmoke();
    void AirportEngine();
    void ToggleAirportDemo();
    void SelectTimedBomb();
    void SelectImpactBomb();
    void SelectRemoteBomb();
    void AdjustBombSize(float Steps);
    TSharedPtr<SWidget> AlphaWidget;
    TSharedPtr<SWidget> ViewportWidget;
};
