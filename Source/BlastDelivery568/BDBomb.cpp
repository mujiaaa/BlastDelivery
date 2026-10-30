#include "BDBomb.h"
#include "BDAudio.h"
#include "BDCharacter.h"
#include "BDGameMode.h"
#include "BDVisuals.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Kismet/GameplayStatics.h"
#include "TimerManager.h"

bool ABDBomb::FindClearHoldingPosition(const ABDCharacter* Character, float Radius, FVector& Position,
    const AActor* IgnoredActor)
{
    if (!IsValid(Character) || !Character->GetWorld()) return false;
    const FVector CharacterPosition=Character->GetActorLocation();
    const float CapsuleRadius=Character->GetCapsuleComponent()->GetScaledCapsuleRadius();
    const float Feet=CharacterPosition.Z-Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    FVector Desired=CharacterPosition+Character->GetActorForwardVector()*(CapsuleRadius+Radius+12.f)
        +FVector(0,0,15.f*Character->GetActorScale3D().Z);
    Desired.Z=FMath::Max(Desired.Z,Feet+Radius+4.f);
    FVector Start(CharacterPosition.X,CharacterPosition.Y,Desired.Z);
    const FVector OriginalStart=Start;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(HeldBombGrip),false,IgnoredActor);
    Query.AddIgnoredActor(Character);
    const FCollisionShape Shape=FCollisionShape::MakeSphere(Radius);
    UWorld* World=Character->GetWorld();
    // A large held bomb can start a sweep inside a wall even though its smaller
    // carrier fits. Resolve only a bounded local penetration before sweeping;
    // never accept Hit.Location while that hit still starts in solid geometry.
    for (int32 Attempt=0;Attempt<4;++Attempt)
    {
        FHitResult Hit;
        const bool bHit=World->SweepSingleByChannel(Hit,Start,Desired,FQuat::Identity,ECC_Visibility,Shape,Query);
        if (!bHit) { Position=Desired; return true; }
        if (!Hit.bStartPenetrating)
        {
            const FVector Candidate=Hit.Location+Hit.Normal*.5f;
            if (World->OverlapBlockingTestByChannel(Candidate,FQuat::Identity,ECC_Visibility,
                FCollisionShape::MakeSphere(FMath::Max(1.f,Radius-.25f)),Query)) return false;
            Position=Candidate;
            return true;
        }
        if (Hit.PenetrationDepth<=KINDA_SMALL_NUMBER || Hit.Normal.IsNearlyZero()) return false;
        Start+=Hit.Normal*(Hit.PenetrationDepth+.5f);
        if (FVector::DistSquared(Start,OriginalStart)>FMath::Square(Radius+CapsuleRadius+16.f)) return false;
    }
    return false;
}
namespace
{
bool FindClearGrip(const ABDBomb* Bomb, const ABDCharacter* Character, float Radius, FVector& Position)
{
    return ABDBomb::FindClearHoldingPosition(Character,Radius,Position,Bomb);
}
}

ABDBomb::ABDBomb()
{
    PrimaryActorTick.bCanEverTick = true;
    Collision = CreateDefaultSubobject<USphereComponent>(TEXT("BombCollision"));
    SetRootComponent(Collision);
    Collision->InitSphereRadius(38.f);
    Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Collision->SetCollisionObjectType(ECC_PhysicsBody);
    Collision->SetCollisionResponseToAllChannels(ECR_Block);
    Collision->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
    Collision->SetNotifyRigidBodyCollision(true);
    Collision->SetUseCCD(true);
    // A moving throwable is not level geometry. In particular, banana bait
    // must not carve a hole in the navigation surface at its own destination.
    Collision->SetCanEverAffectNavigation(false);
    Collision->SetLinearDamping(.8f);
    Collision->SetAngularDamping(.5f);
    Collision->CanCharacterStepUpOn = ECB_No;
    Collision->OnComponentHit.AddDynamic(this,&ABDBomb::OnSolidHit);
    Mesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Bomb"));
    Mesh->SetupAttachment(Collision);
    BDVisuals::Shape(Mesh, TEXT("Sphere"));
    Mesh->SetRelativeScale3D(FVector(.76));
    Wick=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Wick"));
    Wick->SetupAttachment(Collision);
    BDVisuals::Shape(Wick,TEXT("Cylinder"));
    Wick->SetRelativeLocation(FVector(0,0,46));
    Wick->SetRelativeScale3D(FVector(.075,.075,.18));
    FuseTip = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Fuse"));
    FuseTip->SetupAttachment(Collision);
    BDVisuals::Shape(FuseTip, TEXT("Sphere"));
    FuseTip->SetRelativeLocation(FVector(0,0,56));
    FuseTip->SetRelativeScale3D(FVector(.13));
    // Retained for existing API/test consumers; Chaos owns movement and collisions.
    Movement = CreateDefaultSubobject<UProjectileMovementComponent>(TEXT("Movement"));
    Movement->SetUpdatedComponent(Collision);
    Movement->bAutoActivate = false;
    Movement->bSimulationEnabled = false;
    Movement->PrimaryComponentTick.bStartWithTickEnabled = false;
}
void ABDBomb::BeginPlay()
{
    Super::BeginPlay();
    BDVisuals::Material(Mesh, TEXT("Ink"));
    BDVisuals::Material(Wick,TEXT("CrateBand"));
    BDVisuals::Material(FuseTip, TEXT("BombGlow"));
    ShellMaterial=BDVisuals::Tint(Mesh,FLinearColor(.10f,.14f,.20f));
    BDVisuals::Tint(Wick,FLinearColor(1.f,.64f,.25f));
    BDVisuals::Tint(FuseTip,FLinearColor(1.f,.64f,.25f),true);
    ContactMaterial = NewObject<UPhysicalMaterial>(this);
    ContactMaterial->Friction = ContactMaterial->StaticFriction = .45f;
    ContactMaterial->Restitution = .28f;
    ContactMaterial->bOverrideFrictionCombineMode = true;
    ContactMaterial->FrictionCombineMode = EFrictionCombineMode::Min;
    ContactMaterial->bOverrideRestitutionCombineMode = true;
    ContactMaterial->RestitutionCombineMode = EFrictionCombineMode::Max;
    Collision->SetPhysMaterialOverride(ContactMaterial);
}
bool ABDBomb::Ignite(ABDCharacter* Character, float Fuse)
{
    if (!IsValid(Character)) return false;
    if (const auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>())
    {
        Profile = Mode->GetPhysicsSettings();
        BombType = Mode->GetSelectedBombType(Character);
    }
    Profile.CollisionFuseMultiplier = FMath::Clamp(Profile.CollisionFuseMultiplier,2.f,20.f);
    Holder = Character;
    RemainingFuse = Fuse;
    InitialFuse=FMath::Max(.01f,Fuse);
    HeldChargeSeconds = 0.f;
    ManualSizeFraction = Profile.bManualBombSize ? Character->GetManualBombSizeFraction() : 0.f;
    AppliedChargeScale = FMath::Lerp(1.f,FMath::Max(1.f,Profile.MaxChargeVisualScale),ManualSizeFraction);
    bThrown = bExploded = bCollisionFuseAccelerated = false;
    bHasBeenDeployed = bChainQueued = false;
    BDVisuals::Shape(Mesh, BombType == EBDBombType::Remote ? TEXT("Cube") : TEXT("Sphere"));
    Collision->SetSphereRadius(Profile.BombRadius*100.f*AppliedChargeScale);
    Collision->SetMassOverrideInKg(NAME_None,Profile.BombMass);
    Mesh->SetRelativeScale3D(FVector(Profile.BombRadius*2.f));
    Wick->SetRelativeLocation(FVector(0,0,Profile.BombRadius*100.f+8.f));
    FuseTip->SetRelativeLocation(FVector(0,0,Profile.BombRadius*100.f+18.f));
    FVector Grip;
    if (!FindClearGrip(this,Character,Profile.BombRadius*100.f*AppliedChargeScale*FMath::Clamp(Profile.BombSize,.5f,2.f),Grip)
        || !ApplySize(Profile.BombSize))
    {
        Holder.Reset();
        return false;
    }
    AddTickPrerequisiteActor(Character);
    FollowHolder();
    UpdatePresentation();
    return true;
}
float ABDBomb::GetWorldRadius() const
{
    return Collision->GetScaledSphereRadius();
}
ABDCharacter* ABDBomb::GetHolder() const
{
    return Holder.Get();
}
float ABDBomb::GetChargeFraction() const
{
    return bBanana ? 0.f : FMath::Clamp(HeldChargeSeconds/FMath::Max(.01f,Profile.ChargeSeconds),0.f,1.f);
}
float ABDBomb::GetPowerFraction() const
{
    if (bBanana) return 0.f;
    return Profile.bManualBombSize ? ManualSizeFraction
        : FMath::Clamp(HeldChargeSeconds/FMath::Max(.01f,Profile.PowerChargeSeconds),0.f,1.f);
}
bool ABDBomb::SetManualSizeFraction(float Fraction)
{
    if (!UsesManualSize() || !IsHeld() || !FMath::IsFinite(Fraction)) return false;
    Fraction=FMath::Clamp(Fraction,0.f,1.f);
    const float Scale=FMath::Lerp(1.f,FMath::Max(1.f,Profile.MaxChargeVisualScale),Fraction);
    const float LocalRadius=Profile.BombRadius*100.f*Scale;
    const float WorldScale=GetActorScale3D().GetAbsMax();
    FVector Grip=GetActorLocation();
    // Reject a larger selection if the real held sphere cannot fit. Keep the
    // previous power as well, so the manual size never lies about its strength.
    if (Scale>AppliedChargeScale && !FindClearGrip(this,Holder.Get(),LocalRadius*WorldScale,Grip)) return false;
    ManualSizeFraction=Fraction;
    AppliedChargeScale=Scale;
    Collision->SetSphereRadius(LocalRadius);
    SetActorLocation(Grip,false,nullptr,ETeleportType::TeleportPhysics);
    FollowHolder();
    UpdatePresentation();
    return true;
}
FVector ABDBomb::GetThrowVelocity(const FVector& Forward) const
{
    const FVector Direction=Forward.GetSafeNormal2D();
    // Jungle bait keeps its original throw, independent of the new bomb charge settings.
    if (bBanana) return Direction*520.f+FVector(0,0,270.f);
    const float Alpha=FMath::Pow(GetChargeFraction(),FMath::Max(.01f,Profile.ChargeThrowExponent));
    const float Speed=FMath::Lerp(Profile.MinThrowSpeed,Profile.ThrowSpeed,Alpha);
    const float Lift=FMath::Lerp(Profile.MinThrowLift,Profile.ThrowLift,Alpha);
    const bool bImpact = BombType == EBDBombType::Impact;
    return Direction*Speed*100.f*(bImpact ? 1.3f : 1.f)+FVector(0,0,Lift*100.f*(bImpact ? .65f : 1.f));
}
FBDPhysicsSettings ABDBomb::GetExplosionProfile() const
{
    FBDPhysicsSettings Result=Profile;
    if (bBanana) return Result;
    const float Charge=GetPowerFraction();
    const bool bImpact = BombType == EBDBombType::Impact;
    const float RadiusPower=Profile.bManualBombSize ? Charge
        : FMath::Pow(Charge,FMath::Max(.01f,Profile.ChargeRadiusExponent));
    const float ImpulsePower=Profile.bManualBombSize ? Charge
        : FMath::Pow(Charge,FMath::Max(.01f,Profile.ChargeImpulseExponent));
    const float RadiusMultiplier=FMath::Lerp(1.f,FMath::Max(1.f,Profile.MaxChargeRadiusMultiplier),
        RadiusPower)*(bImpact ? .72f : 1.f);
    const float ImpulseMultiplier=FMath::Lerp(1.f,FMath::Max(1.f,Profile.MaxChargeImpulseMultiplier),
        ImpulsePower)*(bImpact ? .7f : 1.f);
    // Derive every effect from the ignition snapshot; repeated reads and pickups never compound it.
    Result.BlastRadius*=RadiusMultiplier;
    Result.BlastImpulse*=ImpulseMultiplier;
    Result.PlayerBlastSpeed*=ImpulseMultiplier;
    Result.HeldRecoilSpeed*=ImpulseMultiplier;
    Result.HeldBlastLift*=ImpulseMultiplier;
    Result.GroundBlastLift*=ImpulseMultiplier;
    return Result;
}
float ABDBomb::GetChargeVisualScale() const
{
    return AppliedChargeScale;
}
bool ABDBomb::ApplySize(float Size)
{
    Size = FMath::Clamp(Size,.5f,2.f);
    const float OldRadius = GetWorldRadius();
    const float NewRadius = Collision->GetUnscaledSphereRadius()*Size;
    FVector Position = GetActorLocation();
    if (IsHeld() && NewRadius>OldRadius && !FindClearGrip(this,Holder.Get(),NewRadius,Position)) return false;
    if (!IsHeld() && NewRadius > OldRadius)
    {
        FHitResult Floor;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(BombResize),false,this);
        if (GetWorld()->LineTraceSingleByChannel(Floor,Position,Position-FVector(0,0,OldRadius+5.f),ECC_Visibility,Query)
            && Floor.ImpactNormal.Z > .7f)
            Position.Z += NewRadius-OldRadius;
        if (GetWorld()->OverlapBlockingTestByChannel(Position,FQuat::Identity,ECC_PhysicsBody,
            FCollisionShape::MakeSphere(FMath::Max(1.f,NewRadius-.5f)),Query)) return false;
    }
    const FVector Velocity = Collision->IsSimulatingPhysics() ? Collision->GetPhysicsLinearVelocity() : FVector::ZeroVector;
    const FVector Spin = Collision->IsSimulatingPhysics() ? Collision->GetPhysicsAngularVelocityInRadians() : FVector::ZeroVector;
    SetActorScale3D(FVector(Size));
    SetActorLocation(Position,false,nullptr,ETeleportType::TeleportPhysics);
    if (Collision->IsSimulatingPhysics())
    {
        Collision->SetMassOverrideInKg(NAME_None,Profile.BombMass);
        Collision->SetPhysicsLinearVelocity(Velocity);
        Collision->SetPhysicsAngularVelocityInRadians(Spin);
    }
    if (IsHeld()) FollowHolder();
    return true;
}
void ABDBomb::FollowHolder()
{
    if (!Holder.IsValid()) return;
    FVector Position;
    if (FindClearGrip(this,Holder.Get(),GetWorldRadius(),Position))
        SetActorLocation(Position,false,nullptr,ETeleportType::TeleportPhysics);
}
void ABDBomb::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (Consumer.IsValid())
    {
        SetActorLocation(Consumer->GetBombPosition()+FVector(0,0,3.f*FMath::Sin(GetWorld()->GetTimeSeconds()*5.f)));
        SetActorRotation(Consumer->GetActorRotation());
        return;
    }
    if (bExploded) return;
    if (auto* Game=GetWorld()->GetAuthGameMode<ABDGameMode>()) Game->PrepareBomb(this,Holder.Get());
    if (IsHeld()) FollowHolder();
    else
    {
        Movement->Velocity = Collision->GetPhysicsLinearVelocity();
        if (IgnoredCharacter.IsValid())
        {
            FVector Closest;
            const float Distance = IgnoredCharacter->GetCapsuleComponent()->GetClosestPointOnCollision(GetActorLocation(),Closest);
            if (Distance > GetWorldRadius()+4.f || IgnoredCharacter->IsRecovering()) ClearCharacterIgnore();
        }
    }
    AudioIncomingVelocity=Collision->IsSimulatingPhysics() ? Collision->GetPhysicsLinearVelocity() : FVector::ZeroVector;
    if (bBanana) { UpdateAudio(); return; }
    if (!IsHeld() && !HasTimedFuse() && GetActorLocation().Z<Profile.FallKillHeight*100.f)
    {
        // Unlike a timed fuse, a lost remote pack has no natural expiry.
        // Clear fallen experimental bombs using the existing level fall plane.
        Destroy();
        return;
    }
    const float Elapsed=FMath::Max(0.f,DeltaSeconds);
    const float BurnRate=GetFuseBurnRate();
    if (IsHeld())
    {
        // Charging and burning run together. Even a long frame cannot add charge after detonation.
        const float LiveElapsed=HasTimedFuse() ? FMath::Min(Elapsed,RemainingFuse/FMath::Max(.01f,BurnRate)) : Elapsed;
        // Energy limits additional charge, never the existing charge or fuse.
        // Consult the current holder so passing and live A/B switches work.
        const float ChargeLimit=FMath::Max(.01f,Profile.bManualBombSize ? Profile.ChargeSeconds
            : FMath::Max(Profile.ChargeSeconds,Profile.PowerChargeSeconds));
        const float Requested=FMath::Min(LiveElapsed,FMath::Max(0.f,ChargeLimit-HeldChargeSeconds));
        const float PaidSeconds=Holder->ConsumeBombChargeTime(Requested);
        HeldChargeSeconds=FMath::Min(ChargeLimit,HeldChargeSeconds+PaidSeconds);
        UpdateChargeSize();
    }
    if (HasTimedFuse()) RemainingFuse = FMath::Max(0.f,RemainingFuse-Elapsed*BurnRate);
    UpdatePresentation();
    UpdateAudio();
    if (HasTimedFuse() && RemainingFuse <= 0.f) Explode();
}
bool ABDBomb::IsAudioGrounded() const
{
    FHitResult Floor;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(BombAudioSupport),false,this);
    return GetWorld()->LineTraceSingleByChannel(Floor,GetActorLocation(),
        GetActorLocation()-FVector(0,0,GetWorldRadius()+10.f),ECC_Visibility,Query)
        && Floor.ImpactNormal.Z>.45f;
}
void ABDBomb::UpdateAudio()
{
    const auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>();
    const bool bLive=!bExploded && !IsBeingEaten() && Mode && !Mode->bCompleted
        && !UGameplayStatics::IsGamePaused(this);
    const float Charge=GetChargeFraction();
    BDAudio::Loop(this,EBDSound::BombCharge,bLive && Mode->IsGameplayInputAllowed() && !bBanana && IsHeld(),
        FMath::Lerp(.45f,.8f,Charge),FMath::Lerp(.8f,1.65f,Charge));
    // Catching a burning grenade never resets this urgency. Short fuse on
    // impact also raises its sizzle immediately rather than waiting for expiry.
    const float Urgency=FMath::Clamp(1.f-RemainingFuse/FMath::Max(.01f,InitialFuse),0.f,1.f);
    const float Acceleration=FMath::Clamp((GetFuseBurnRate()-1.f)/8.f,0.f,1.f);
    BDAudio::Loop(this,EBDSound::BombFuse,bLive && HasTimedFuse() && RemainingFuse>0.f,
        FMath::Lerp(.45f,.9f,Urgency),FMath::Clamp(.8f+Urgency*.85f+Acceleration*.35f,.8f,2.f));
    const float Speed=Collision->IsSimulatingPhysics() ? Collision->GetPhysicsLinearVelocity().Size2D() : 0.f;
    const bool bPushing=bLive && bBanana && !IsHeld() && GetWorld()->GetTimeSeconds()<BananaPushSoundUntil
        && Speed>8.f && IsAudioGrounded();
    BDAudio::Loop(this,EBDSound::BananaPush,bPushing,FMath::Clamp(Speed/420.f,.2f,.7f));
}
void ABDBomb::UpdateChargeSize()
{
    if (bBanana || !IsHeld() || Profile.bManualBombSize) return;
    const float DesiredScale=FMath::Lerp(1.f,FMath::Max(1.f,Profile.MaxChargeVisualScale),GetPowerFraction());
    if (DesiredScale<=AppliedChargeScale+KINDA_SMALL_NUMBER) return;
    const float LocalRadius=Profile.BombRadius*100.f*DesiredScale;
    const float WorldScale=GetWorldRadius()/FMath::Max(KINDA_SMALL_NUMBER,Collision->GetUnscaledSphereRadius());
    FVector Grip;
    // Retain the last safe size in a tight space. Charge and fuse still advance;
    // retry growth when the holder has more clearance, never grow during flight.
    if (!FindClearGrip(this,Holder.Get(),LocalRadius*WorldScale,Grip)) return;
    AppliedChargeScale=DesiredScale;
    Collision->SetSphereRadius(LocalRadius);
    Collision->SetMassOverrideInKg(NAME_None,Profile.BombMass);
    SetActorLocation(Grip,false,nullptr,ETeleportType::TeleportPhysics);
}
void ABDBomb::UpdatePresentation()
{
    if (bBanana) return;
    // The shell and spherical collision grow together so the thrown shell rests on the floor.
    // Actor scale remains the independent BombSize tuning and mass is preserved.
    const float VisualScale=GetChargeVisualScale();
    // A remote pack's corners fit inside the same physical sphere, so it can
    // roll and be launched without a separate collision implementation.
    const bool bRemote = BombType == EBDBombType::Remote;
    Mesh->SetRelativeScale3D(FVector(Profile.BombRadius*(bRemote ? 1.15f : 2.f)*VisualScale));
    Wick->SetVisibility(BombType != EBDBombType::Impact);
    FuseTip->SetVisibility(BombType != EBDBombType::Impact);
    Wick->SetRelativeLocation(FVector(0,0,(Profile.BombRadius*100.f+8.f)*VisualScale));
    Wick->SetRelativeScale3D(FVector(.075f,.075f,.18f)*VisualScale);
    FuseTip->SetRelativeLocation(FVector(0,0,(Profile.BombRadius*100.f+18.f)*VisualScale));
    // Unity's fuse warning is driven by the original fuse fraction, so catching
    // or resizing a live bomb never makes its visual warning start over.
    const float Urgency=HasTimedFuse() ? FMath::Clamp(1.f-RemainingFuse/InitialFuse,0.f,1.f) : 0.f;
    const float Pulse=.5f+.5f*FMath::Sin(GetWorld()->GetTimeSeconds()*FMath::Lerp(9.f,35.f,Urgency));
    if (ShellMaterial)
    {
        const FLinearColor Base = BombType == EBDBombType::Impact ? FLinearColor(1.f,.38f,.06f)
            : (bRemote ? FLinearColor(.12f,.55f,.32f) : FLinearColor(.10f,.14f,.20f));
        ShellMaterial->SetVectorParameterValue(TEXT("Color"),FMath::Lerp(Base,FLinearColor(1.f,.20f,.04f),Urgency*Pulse));
        ShellMaterial->SetVectorParameterValue(TEXT("EmissionColor"),FLinearColor(1.f,.19f,.01f)*(Pulse*Urgency*.6f));
    }
    FuseTip->SetRelativeScale3D(FVector((.11f+Pulse*.05f)*VisualScale));
    if (bRemote)
    {
        Wick->SetRelativeLocation(FVector(0,0,(Profile.BombRadius*57.5f+6.f)*VisualScale));
        FuseTip->SetRelativeLocation(FVector(0,0,(Profile.BombRadius*57.5f+16.f)*VisualScale));
    }
}
void ABDBomb::ClearCharacterIgnore()
{
    if (IgnoredCharacter.IsValid())
    {
        Collision->IgnoreActorWhenMoving(IgnoredCharacter.Get(),false);
        IgnoredCharacter->GetCapsuleComponent()->IgnoreActorWhenMoving(this,false);
    }
    IgnoredCharacter.Reset();
}
void ABDBomb::Release(bool bThrow, bool bNotifyAction)
{
    if (!Holder.IsValid()) return;
    ABDCharacter* Character = Holder.Get();
    if (auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>()) Mode->PrepareBomb(this,Character);
    FollowHolder();
    FVector Position = GetActorLocation();
    if (!bThrow)
    {
        const float FloorZ = Character->GetActorLocation().Z-Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        const FVector Desired(Position.X,Position.Y,FloorZ+GetWorldRadius()+3.f);
        FHitResult Hit;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(BombDrop),false,this);
        Query.AddIgnoredActor(Character);
        const bool bHit = GetWorld()->SweepSingleByChannel(Hit,Position,Desired,FQuat::Identity,ECC_Visibility,
            FCollisionShape::MakeSphere(GetWorldRadius()),Query);
        Position = bHit ? Hit.Location : Desired;
    }
    const FVector Velocity = bThrow ? GetThrowVelocity(Character->GetActorForwardVector()) : FVector::ZeroVector;
    RemoveTickPrerequisiteActor(Character);
    ClearCharacterIgnore();
    IgnoredCharacter = Character;
    Collision->IgnoreActorWhenMoving(Character,true);
    Character->GetCapsuleComponent()->IgnoreActorWhenMoving(this,true);
    Holder.Reset();
    BDAudio::Loop(this,EBDSound::BombCharge,false);
    bThrown = bThrow;
    bHasBeenDeployed = true;
    SetActorLocation(Position,false,nullptr,ETeleportType::TeleportPhysics);
    Collision->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Collision->SetSimulatePhysics(true);
    Collision->SetMassOverrideInKg(NAME_None,Profile.BombMass);
    Collision->SetPhysicsLinearVelocity(Velocity);
    Collision->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    Collision->WakeAllRigidBodies();
    Movement->Velocity = Velocity;
    AudioIncomingVelocity=Velocity;
    bBananaHasLanded=false;
    if (bThrow && bNotifyAction)
        BDAudio::Play(this,EBDSound::BombThrow,this,FMath::Lerp(.5f,1.f,GetChargeFraction()));
    if (auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>())
        if (bNotifyAction) Mode->OnBombReleased(this,bThrow);
}
bool ABDBomb::TryPickup(ABDCharacter* Character)
{
    auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>();
    if (!IsValid(Character) || Character->IsRecovering() || IsHeld() || IsBeingEaten() || bExploded || (HasTimedFuse() && RemainingFuse<=0.f)
        || !Mode || !Mode->IsGameplayInputAllowed()) return false;
    if (FVector::Dist(GetActorLocation(),Character->GetActorLocation()) > Mode->GetPhysicsSettings().PickupRadius*100.f
        || !Mode->HasBlastLineOfSight(Character->GetActorLocation(),this,Character)) return false;
    FVector Grip;
    if (!FindClearGrip(this,Character,GetWorldRadius(),Grip)) return false;
    BDAudio::Loop(this,EBDSound::BananaPush,false);
    BananaPushSoundUntil=0.f;
    ClearCharacterIgnore();
    Collision->SetPhysicsLinearVelocity(FVector::ZeroVector);
    Collision->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    Collision->SetSimulatePhysics(false);
    Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Movement->Velocity = FVector::ZeroVector;
    Holder = Character;
    bThrown = false;
    AddTickPrerequisiteActor(Character);
    FollowHolder();
    // Charge, remaining fuse, profile and first-contact acceleration deliberately survive pickup.
    Mode->AssignBomb(this,Character);
    return true;
}
void ABDBomb::Push(const FVector& DesiredVelocity,const FVector& Direction,float DeltaSeconds)
{
    if (IsHeld() || bExploded || !Collision->IsSimulatingPhysics()) return;
    const FVector Planar = Direction.GetSafeNormal2D();
    const float DesiredSpeed = FMath::Max(0.f,FVector::DotProduct(DesiredVelocity,Planar));
    const float Delta = FMath::Clamp(DesiredSpeed-FVector::DotProduct(Collision->GetPhysicsLinearVelocity(),Planar),
        0.f,Profile.BombPushAcceleration*100.f*DeltaSeconds);
    if (Delta <= 0.f) return;
    Collision->AddImpulse(Planar*Delta,NAME_None,true);
    Collision->AddAngularImpulseInRadians(FVector::CrossProduct(FVector::UpVector,Planar)*(Delta/100.f),NAME_None,true);
    if (bBanana) BananaPushSoundUntil=GetWorld()->GetTimeSeconds()+.18f;
}
void ABDBomb::Nudge(const FVector& Direction)
{
    Push(Direction.GetSafeNormal2D()*520.f,Direction,GetWorld()->GetDeltaSeconds());
}
void ABDBomb::ApplyExternalBlast(const FVector& VelocityChange)
{
    if (IsHeld() || bExploded || !Collision->IsSimulatingPhysics()) return;
    Collision->WakeAllRigidBodies();
    // Velocity change avoids dividing a crate-scale impulse by a very light
    // bomb mass. Bound stacked shots so CCD remains useful in a small room.
    const FVector Velocity = (Collision->GetPhysicsLinearVelocity()+VelocityChange).GetClampedToMaxSize(4500.f);
    Collision->SetPhysicsLinearVelocity(Velocity);
    Movement->Velocity = Velocity;
}
void ABDBomb::OnSolidHit(UPrimitiveComponent* HitComponent,AActor* OtherActor,
    UPrimitiveComponent* OtherComponent,FVector NormalImpulse,const FHitResult& Hit)
{
    if (bBanana && !IsHeld() && !IsBeingEaten() && OtherComponent && Hit.ImpactNormal.Z>.45f)
    {
        const float LandingSpeed=FMath::Max(0.f,-FVector::DotProduct(AudioIncomingVelocity,Hit.ImpactNormal));
        if (!bBananaHasLanded || LandingSpeed>100.f)
            BDAudio::Play(this,EBDSound::BananaLand,this,FMath::Clamp(LandingSpeed/500.f,.35f,.9f));
        bBananaHasLanded=true;
    }
    const bool bSolidContact = !bExploded && !bBanana && !IsHeld() && bHasBeenDeployed
        && OtherComponent && OtherActor != this && OtherActor != IgnoredCharacter.Get()
        && OtherComponent->GetCollisionResponseToChannel(Collision->GetCollisionObjectType()) == ECR_Block;
    if (!bSolidContact) return;
    if (BombType == EBDBombType::Impact)
    {
        Explode();
        return;
    }
    if (HasTimedFuse() && bThrown && Profile.bFastCollisionFuse && !bCollisionFuseAccelerated)
        bCollisionFuseAccelerated = true;
}
void ABDBomb::QueueChainExplosion()
{
    if (bChainQueued || bExploded || bBanana || IsHeld()) return;
    bChainQueued = true;
    // Never mutate the mode's overlap/ownership iteration from inside it.
    GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this,[this]()
    {
        if (!IsHeld() && !bExploded && !bBanana) Explode();
        else bChainQueued = false;
    }));
}
void ABDBomb::Explode()
{
    if (bExploded || bBanana) return;
    if (auto* Game=GetWorld()->GetAuthGameMode<ABDGameMode>()) Game->PrepareBomb(this,Holder.Get());
    if (bBanana) return;
    if (IsHeld()) FollowHolder();
    bExploded = true;
    BDAudio::Stop(this);
    BDAudio::Play(this,EBDSound::BombExplosion,this,FMath::Lerp(.7f,1.f,GetPowerFraction()));
    if (auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>())
    {
        Mode->ResolveBombExplosion(GetActorLocation(),Holder.Get(),this);
        Mode->OnBombExploded(this);
        Mode->ClearBomb(this);
    }
    Destroy();
}
void ABDBomb::EndPlay(const EEndPlayReason::Type Reason)
{
    BDAudio::Stop(this);
    ClearCharacterIgnore();
    if (Holder.IsValid()) RemoveTickPrerequisiteActor(Holder.Get());
    if (auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>()) Mode->ClearBomb(this);
    Super::EndPlay(Reason);
}

void ABDBomb::MakeBanana()
{
    if (bBanana) return;
    bBanana=true;
    BDAudio::Stop(this);
    BDVisuals::Shape(Mesh,TEXT("Sphere"));
    AppliedChargeScale=1.f;
    Collision->SetSphereRadius(Profile.BombRadius*100.f);
    Collision->SetMassOverrideInKg(NAME_None,Profile.BombMass);
    BDVisuals::Material(Mesh,TEXT("JungleBanana"));
    Mesh->SetRelativeScale3D(FVector(.56,.22,.26));
    Mesh->SetRelativeRotation(FRotator(25,0,0));
    Wick->SetVisibility(false); FuseTip->SetVisibility(false);
}
void ABDBomb::DropAsBananaFood()
{
    // Level-only fruit: no player ownership, usage count, or explosive fuse.
    MakeBanana();
    Tags.AddUnique(TEXT("TreeBanana"));
    Collision->SetSphereRadius(24.f);
    Collision->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Collision->SetSimulatePhysics(true);
    Collision->SetMassOverrideInKg(NAME_None,2.f);
    Collision->SetLinearDamping(2.f);
    Collision->SetPhysicsLinearVelocity(FVector(0,0,-40));
    bBananaHasLanded=false;
    AudioIncomingVelocity=FVector(0,0,-40);
    BDAudio::Play(this,EBDSound::BananaDrop,this,.7f);
}
bool ABDBomb::IsRestingBanana() const
{
    if (!bBanana || IsHeld() || IsBeingEaten() || IsActorBeingDestroyed()) return false;
    if (Collision->GetPhysicsLinearVelocity().SizeSquared()>FMath::Square(30.f)) return false;
    FHitResult Hit; FCollisionQueryParams Q(SCENE_QUERY_STAT(BananaSupport),false,this);
    return GetWorld()->LineTraceSingleByChannel(Hit,GetActorLocation(),GetActorLocation()-FVector(0,0,GetWorldRadius()+10.f),ECC_Visibility,Q) && Hit.ImpactNormal.Z>.4f;
}
void ABDBomb::DropAsBananaFood()
{
    // Tree fruit shares the existing pushable Chaos body and eating lifecycle,
    // but never claims a player's active bomb slot or starts an explosive fuse.
    MakeBanana();
    Tags.AddUnique(TEXT("TreeBanana"));
    Collision->SetSphereRadius(24.f);
    Collision->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    Collision->SetSimulatePhysics(true);
    Collision->SetMassOverrideInKg(NAME_None,2.f);
    Collision->SetLinearDamping(2.f);
    Collision->SetPhysicsLinearVelocity(FVector(0,0,-40));
}
bool ABDBomb::PickUpBanana(ABDCharacter* Eater)
{
    if (!IsValid(Eater) || !IsRestingBanana()) return false;
    BDAudio::Stop(this);
    Consumer=Eater; SetOwner(Eater);
    Collision->SetPhysicsLinearVelocity(FVector::ZeroVector);
    Collision->SetSimulatePhysics(false);
    Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Movement->Velocity=FVector::ZeroVector;
    AddTickPrerequisiteActor(Eater);
    if (auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>()) Mode->ClearBomb(this);
    return true;
}

ABDCharacter* ABDBomb::GetConsumer() const { return Consumer.Get(); }
