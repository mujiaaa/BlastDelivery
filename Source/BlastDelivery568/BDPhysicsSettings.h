#pragma once

#include "CoreMinimal.h"
#include "BDPhysicsSettings.generated.h"

UENUM(BlueprintType)
enum class EBDBombType : uint8
{
    Timed,
    Impact,
    Remote
};

// Designer values use the Unity Alpha's metres, seconds, kilograms and radians.
// Conversion to Unreal centimetres happens at the simulation boundary, not in UI.
USTRUCT(BlueprintType)
struct BLASTDELIVERY568_API FBDPhysicsSettings
{
    GENERATED_BODY()
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float PlayerSize = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float BombSize = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float CrateSize = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float MoveSpeed = 5.2f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float MovementAcceleration = 14.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float MovementBraking = 10.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float BlastControlLock = .48f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float AirDrag = 1.15f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float AirSteering = 2.f;
    // Independent playtest switches share one energy pool per courier.
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bSlowCratePush = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bBombChargeEnergy = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bShowEnergyBar = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bShowEnergyArc = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float EnergyCapacity = 100.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float EnergyRegenRate = 22.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float EnergyRegenDelay = .8f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float BombChargeEnergyPerSecond = 18.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float CratePushEnergyPerSecond = 24.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float CratePushSpeed = .35f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float CratePushAcceleration = 1.8f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float CratePushMaxAngularSpeed = .6f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float FuseSeconds = 4.f;
    // The default ready bomb is unlit; holding LMB lights and grows it.
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bAlwaysHoldBomb = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bManualBombSize = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bCameraShake = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bChargeCameraZoom = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bOcclusionFade = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float ChargeSeconds = 2.4f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float PowerChargeSeconds = 2.4f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float ManualBombSizeStep = .1f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float MinThrowSpeed = .8f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float MinThrowLift = .3f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float ThrowSpeed = 10.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float ThrowLift = 2.7f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float ChargeThrowExponent = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float ChargeRadiusExponent = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float ChargeImpulseExponent = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float MaxChargeRadiusMultiplier = 2.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float MaxChargeImpulseMultiplier = 2.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float MaxChargeVisualScale = 2.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bShowTrajectory = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bShowLandingPoint = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bShowBlastRadius = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bAllowMultipleBombs = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bBombBlastTransfer = true;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bChainDetonation = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float BombBlastTransferMultiplier = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float BombRadius = .38f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float BombMass = .7f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float BombPushAcceleration = 35.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float BlastRadius = 3.6f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float BlastImpulse = 340.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float PlayerBlastSpeed = 17.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float HeldRecoilSpeed = 8.5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float HeldBlastLift = 6.5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float GroundBlastLift = 7.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float PickupRadius = 1.8f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float RespawnDelay = .65f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float FallKillHeight = -4.5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float CrateMass = 30.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float CrateDamping = 1.15f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float CrateWallRestitution = .45f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float CrateAngularDamping = 2.5f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float CrateImpactTorqueScale = .7f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float CrateMaxAngularSpeed = 3.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float GoalSpeedLimit = .25f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float GoalAngularSpeedLimit = .2f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float GoalSettleSeconds = 1.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bFastCollisionFuse = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float CollisionFuseMultiplier = 8.f;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) bool bGoalAssist = false;
    UPROPERTY(EditAnywhere, BlueprintReadWrite) float GoalAssistRange = .75f;
};

struct FBDTuningParameter
{
    FName Id;
    FString Label;
    int32 Group;
    float Min;
    float Max;
    float FBDPhysicsSettings::* Field;
};
