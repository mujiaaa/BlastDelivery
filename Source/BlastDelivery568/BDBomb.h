#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BDPhysicsSettings.h"
#include "BDBomb.generated.h"

class USphereComponent;
class UStaticMeshComponent;
class UProjectileMovementComponent;
class ABDCharacter;
class UPhysicalMaterial;
class UMaterialInstanceDynamic;

UCLASS()
class BLASTDELIVERY568_API ABDBomb : public AActor
{
    GENERATED_BODY()
public:
    ABDBomb();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    bool Ignite(ABDCharacter* Character, float Fuse);
    void Release(bool bThrow, bool bNotifyAction = true);
    void Nudge(const FVector& Direction);
    void Push(const FVector& DesiredVelocity, const FVector& Direction, float DeltaSeconds);
    bool TryPickup(ABDCharacter* Character);
    bool ApplySize(float Size);
    void ApplyExternalBlast(const FVector& VelocityChange);
    const FBDPhysicsSettings& GetProfile() const { return Profile; }
    float GetChargeFraction() const;
    float GetPowerFraction() const;
    bool UsesManualSize() const { return !bBanana && Profile.bManualBombSize; }
    bool SetManualSizeFraction(float Fraction);
    static bool FindClearHoldingPosition(const ABDCharacter* Character, float Radius, FVector& Position,
        const AActor* IgnoredActor = nullptr);
    FVector GetThrowVelocity(const FVector& Forward) const;
    FBDPhysicsSettings GetExplosionProfile() const;
    float GetChargeVisualScale() const;
    float GetWorldRadius() const;
    EBDBombType GetBombType() const { return BombType; }
    bool HasTimedFuse() const { return !bBanana && BombType == EBDBombType::Timed; }
    bool HasBeenDeployed() const { return bHasBeenDeployed; }
    bool IsDeployedRemote() const { return !bBanana && BombType == EBDBombType::Remote && bHasBeenDeployed && !IsHeld() && !bExploded; }
    void QueueChainExplosion();
    ABDCharacter* GetHolder() const;
    bool WasThrown() const { return bThrown; }
    bool HasCollisionFuseAccelerated() const { return bCollisionFuseAccelerated; }
    float GetFuseBurnRate() const { return bCollisionFuseAccelerated ? Profile.CollisionFuseMultiplier : 1.f; }
    void Explode();
    void MakeBanana();
    // Jungle fruit uses the existing physical body without consuming a bomb slot.
    void DropAsBananaFood();
    bool IsBanana() const { return bBanana; }
    bool IsBeingEaten() const { return Consumer.IsValid(); }
    ABDCharacter* GetConsumer() const;
    bool IsRestingBanana() const;
    bool PickUpBanana(ABDCharacter* Eater);
    bool IsHeld() const { return Holder.IsValid(); }
    float GetRemainingFuse() const { return RemainingFuse; }
    UPROPERTY(VisibleAnywhere) TObjectPtr<USphereComponent> Collision;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Mesh;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> FuseTip;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Wick;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UProjectileMovementComponent> Movement;
private:
    TWeakObjectPtr<ABDCharacter> Consumer;
    bool bBanana=false;
    TWeakObjectPtr<ABDCharacter> Holder;
    TWeakObjectPtr<ABDCharacter> IgnoredCharacter;
    UPROPERTY() TObjectPtr<UPhysicalMaterial> ContactMaterial;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> ShellMaterial;
    FBDPhysicsSettings Profile;
    EBDBombType BombType = EBDBombType::Timed;
    bool bHasBeenDeployed = false;
    bool bChainQueued = false;
    float RemainingFuse = 4.f;
    float InitialFuse = 4.f;
    float HeldChargeSeconds = 0.f;
    float ManualSizeFraction = 0.f;
    float AppliedChargeScale = 1.f;
    bool bExploded = false;
    bool bThrown = false;
    bool bCollisionFuseAccelerated = false;
    FVector AudioIncomingVelocity = FVector::ZeroVector;
    float BananaPushSoundUntil = 0.f;
    bool bBananaHasLanded = false;
    bool IsAudioGrounded() const;
    void UpdateAudio();
    void FollowHolder();
    void ClearCharacterIgnore();
    void UpdateChargeSize();
    void UpdatePresentation();
    UFUNCTION() void OnSolidHit(UPrimitiveComponent* HitComponent, AActor* OtherActor,
        UPrimitiveComponent* OtherComponent, FVector NormalImpulse, const FHitResult& Hit);
};
