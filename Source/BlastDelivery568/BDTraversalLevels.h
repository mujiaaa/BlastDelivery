#pragma once

#include "CoreMinimal.h"
#include "BDGameMode.h"
#include "BDPuzzleActors.h"
#include "BDTutorialHUD.h"
#include "BDTraversalLevels.generated.h"

// These mechanisms opt into new behavior without changing the original gates/plates.
UCLASS()
class BLASTDELIVERY568_API ABDSpikeBarrier : public ABDBarrier
{
    GENERATED_BODY()
public:
    ABDSpikeBarrier();
    void Build(float Length, FLinearColor Color);
    void Retract();
    virtual void Tick(float DeltaSeconds) override;
    bool IsRetracted() const { return Retraction >= 1.f; }
    bool IsActivated() const { return bActivated; }
private:
    FVector RaisedPosition = FVector::ZeroVector;
    float Retraction = 0.f;
    bool bActivated = false;
};

UCLASS()
class BLASTDELIVERY568_API ABDSettledCrateButton : public ABDPressurePlate
{
    GENERATED_BODY()
public:
    void ConfigureButton(ABDSpikeBarrier* InSpikes, FLinearColor Color, FVector2D InHalfSize);
    virtual void Tick(float DeltaSeconds) override;
    bool OverlapsSupportedCrate(const ABDCrate* Box) const;
    UPROPERTY() TObjectPtr<ABDSpikeBarrier> Spikes;
    FVector2D HalfSize = FVector2D(100,100);
private:
    float SettledFor = 0.f;
    TWeakObjectPtr<ABDCrate> SettlingCrate;
};

UCLASS(Abstract)
class BLASTDELIVERY568_API ABDTraversalGameMode : public ABDGameMode
{
    GENERATED_BODY()
public:
    ABDTraversalGameMode();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void RestartTutorial() override;
    virtual bool SupportsAlphaGuides() const override { return true; }
    bool IsReady() const { return bReady; }
    bool IsSpikeLevel() const { return bSpikeLevel; }
    FVector DoodlePosition(int32 Index) const;
    FVector JumpTakeoff(int32 Index) const;
    FVector JumpDirection(int32 Index) const;
    FVector PlatformCenter(int32 Index) const;
    FVector ShortThrowPosition() const { return FVector(128,-570,94); }
    FVector ShortThrowDirection() const { return FVector(510,720,0).GetSafeNormal(); }
    FVector LongThrowPosition() const { return FVector(-71,904,94); }
    FVector LongThrowDirection() const { return FVector(.52f,-.854f,0).GetSafeNormal(); }
    UPROPERTY() TObjectPtr<ABDCharacter> Courier;
    UPROPERTY() TObjectPtr<ABDSettledCrateButton> BlueButton;
    UPROPERTY() TObjectPtr<ABDSettledCrateButton> PinkButton;
protected:
    bool bSpikeLevel = false;
private:
    void BuildCliff();
    void BuildSpikes();
    bool PossessCourier();
    void UpdateSafeRespawns(float DeltaSeconds);
    bool SafeCheckpoint(AActor* Actor, FVector Position, FVector& SafePosition) const;
    bool FindNearbyCheckpoint(AActor* Actor, FVector Near, FVector& SafePosition) const;
    TArray<FVector> PlayerSafeHistory, CrateSafeHistory;
    float PlayerGroundedFor = 0.f, CrateStableFor = 0.f;
    bool bReady = false;
};

UCLASS()
class BLASTDELIVERY568_API ABDCliffGameMode : public ABDTraversalGameMode
{
    GENERATED_BODY()
};

UCLASS()
class BLASTDELIVERY568_API ABDSpikeGameMode : public ABDTraversalGameMode
{
    GENERATED_BODY()
public:
    ABDSpikeGameMode() { bSpikeLevel = true; }
};

UCLASS()
class BLASTDELIVERY568_API ABDTraversalHUD : public ABDTutorialHUD
{
    GENERATED_BODY()
public:
    ABDTraversalHUD();
    virtual void DrawHUD() override;
private:
    UPROPERTY() TObjectPtr<class UTexture2D> BlastJumpDoodle;
    UPROPERTY() TObjectPtr<class UTexture2D> PushDoodle;
};
