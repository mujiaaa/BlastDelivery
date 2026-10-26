#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BDPhysicsSettings.h"
#include "BDCrate.generated.h"

class UStaticMeshComponent;
class UPhysicalMaterial;

UCLASS()
class BLASTDELIVERY568_API ABDCrate : public AActor
{
    GENERATED_BODY()
public:
    ABDCrate();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void OnConstruction(const FTransform& Transform) override;
    void ApplyBlast(const FVector& Origin, float Strength);
    void ApplyExternalAcceleration(const FVector& Acceleration);
    // Intentional courier effort only; never clamps or replaces existing blast velocity.
    bool ApplyManualPush(const FVector& Direction, const FVector& ContactPoint,
        float EffortFraction, float DeltaSeconds, const FBDPhysicsSettings& PushSettings);
    void Respawn();
    bool ApplySettings(const FBDPhysicsSettings& Settings);
    bool IsRecovering() const { return bRecovering; }
    void SetRespawnCheckpoint(FVector WorldPosition);
    FVector GetSpawnPosition() const { return SpawnTransform.GetLocation(); }
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) TObjectPtr<UStaticMeshComponent> Mesh;
    UPROPERTY(EditAnywhere, Category="Physics") float MassKg = 30.f;
    UPROPERTY(EditAnywhere, Category="Physics") float MaxHorizontalSpeed = 0.f;
    UPROPERTY(EditAnywhere, Category="Physics") float LinearDamping = 1.15f;
private:
    UPROPERTY() TObjectPtr<UPhysicalMaterial> FrictionMaterial;
    UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> Straps;
    FTransform SpawnTransform;
    FBDPhysicsSettings Profile;
    FVector IncomingVelocity = FVector::ZeroVector;
    // Several couriers may push before Chaos applies this frame's impulses.
    uint64 ManualPushFrame = MAX_uint64;
    FVector QueuedManualVelocity = FVector::ZeroVector;
    float QueuedManualYaw = 0.f;
    float StillTime = 0.f;
    float SpawnFloorZ = 0.f;
    bool bRecovering = false;
    FTimerHandle RespawnTimer;
    bool IsSupported() const;
    void UpdateAudio();
    void FinishRespawn();
    UFUNCTION() void OnSolidHit(UPrimitiveComponent* HitComponent, AActor* OtherActor,
        UPrimitiveComponent* OtherComponent, FVector NormalImpulse, const FHitResult& Hit);
};
