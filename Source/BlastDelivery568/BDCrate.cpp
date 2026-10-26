#include "BDCrate.h"
#include "BDAudio.h"
#include "BDGameMode.h"
#include "BDVisuals.h"
#include "GameFramework/Pawn.h"
#include "PhysicsEngine/BodyInstance.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Kismet/GameplayStatics.h"
#include "TimerManager.h"

ABDCrate::ABDCrate()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
    Mesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("HeavyCrate"));
    SetRootComponent(Mesh);
    BDVisuals::Shape(Mesh,TEXT("Cube"));
    Mesh->SetRelativeScale3D(FVector(1.2f));
    Mesh->SetCollisionProfileName(TEXT("PhysicsActor"));
    Mesh->SetCollisionObjectType(ECC_PhysicsBody);
    Mesh->SetCollisionResponseToAllChannels(ECR_Block);
    Mesh->SetCollisionResponseToChannel(ECC_Camera,ECR_Ignore);
    Mesh->SetSimulatePhysics(true);
    Mesh->SetUseCCD(true);
    Mesh->SetNotifyRigidBodyCollision(true);
    Mesh->CanCharacterStepUpOn = ECB_No;
    Mesh->BodyInstance.bLockXRotation = true;
    Mesh->BodyInstance.bLockYRotation = true;
    Mesh->BodyInstance.bLockZRotation = false;
    Mesh->OnComponentHit.AddDynamic(this,&ABDCrate::OnSolidHit);
    for (int32 Index=0;Index<2;++Index)
    {
        auto* Strap = CreateDefaultSubobject<UStaticMeshComponent>(*FString::Printf(TEXT("Strap%d"),Index));
        Strap->SetupAttachment(Mesh);
        BDVisuals::Shape(Strap,TEXT("Cube"));
        Strap->SetRelativeScale3D(FVector(.10f,1.015f,1.015f));
        Strap->SetRelativeLocation(FVector(Index==0 ? -28 : 28,0,0));
        Straps.Add(Strap);
    }
}
void ABDCrate::OnConstruction(const FTransform& Transform)
{
    Super::OnConstruction(Transform);
    BDVisuals::Material(Mesh,TEXT("Crate"));
    for (auto& Strap:Straps) BDVisuals::Material(Strap,TEXT("CrateBand"));
}
void ABDCrate::BeginPlay()
{
    Super::BeginPlay();
    if (const auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>()) Profile = Mode->GetPhysicsSettings();
    // Saved actor instances may still contain the old all-axis rotation lock.
    Mesh->BodyInstance.bLockXRotation = true;
    Mesh->BodyInstance.bLockYRotation = true;
    Mesh->BodyInstance.bLockZRotation = false;
    Mesh->SetConstraintMode(EDOFMode::SixDOF);
    FrictionMaterial = NewObject<UPhysicalMaterial>(this);
    FrictionMaterial->Friction = FrictionMaterial->StaticFriction = .07f;
    FrictionMaterial->Restitution = .02f;
    FrictionMaterial->bOverrideFrictionCombineMode = true;
    FrictionMaterial->FrictionCombineMode = EFrictionCombineMode::Min;
    FrictionMaterial->bOverrideRestitutionCombineMode = true;
    FrictionMaterial->RestitutionCombineMode = EFrictionCombineMode::Min;
    Mesh->SetPhysMaterialOverride(FrictionMaterial);
    ApplySettings(Profile);
    // Bring legacy map spawns clear of the floor after changing the base edge to 120 cm.
    FHitResult Floor;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(CrateInitialFloor),false,this);
    if (GetWorld()->LineTraceSingleByChannel(Floor,GetActorLocation()+FVector(0,0,100),
        GetActorLocation()-FVector(0,0,200),ECC_Visibility,Query) && Floor.ImpactNormal.Z>.7f)
    {
        const float MinimumZ = Floor.ImpactPoint.Z+Mesh->Bounds.BoxExtent.Z+1.f;
        if (GetActorLocation().Z<MinimumZ)
            SetActorLocation(FVector(GetActorLocation().X,GetActorLocation().Y,MinimumZ),false,nullptr,ETeleportType::TeleportPhysics);
    }
    SpawnTransform = GetActorTransform();
    SpawnFloorZ = GetActorLocation().Z-Mesh->Bounds.BoxExtent.Z;
}
bool ABDCrate::ApplySettings(const FBDPhysicsSettings& Settings)
{
    const float Size = FMath::Clamp(Settings.CrateSize,.5f,2.f);
    const float Previous = GetActorScale3D().X/1.2f;
    const FVector Position = GetActorLocation()+FVector(0,0,60.f*(Size-Previous));
    if (Size>Previous+KINDA_SMALL_NUMBER && GetWorld())
    {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(CrateResize),false,this);
        if (GetWorld()->OverlapBlockingTestByChannel(Position,GetActorQuat(),ECC_PhysicsBody,
            FCollisionShape::MakeBox(FVector(60.f*Size-.5f)),Query)) return false;
    }
    const bool bSimulating = Mesh->IsSimulatingPhysics();
    const FVector Velocity = bSimulating ? Mesh->GetPhysicsLinearVelocity() : FVector::ZeroVector;
    const FVector Spin = bSimulating ? Mesh->GetPhysicsAngularVelocityInRadians() : FVector::ZeroVector;
    SetActorScale3D(FVector(1.2f*Size));
    SetActorLocation(Position,false,nullptr,ETeleportType::TeleportPhysics);
    Profile = Settings;
    Profile.CrateSize = Size;
    MassKg = Profile.CrateMass;
    LinearDamping = Profile.CrateDamping;
    Mesh->SetMassOverrideInKg(NAME_None,MassKg);
    Mesh->SetLinearDamping(LinearDamping);
    Mesh->SetAngularDamping(Profile.CrateAngularDamping);
    Mesh->SetPhysicsMaxAngularVelocityInRadians(Profile.CrateMaxAngularSpeed);
    if (bSimulating)
    {
        Mesh->SetPhysicsLinearVelocity(Velocity);
        Mesh->SetPhysicsAngularVelocityInRadians(Spin);
    }
    return true;
}
bool ABDCrate::IsSupported() const
{
    FHitResult Floor;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(CrateSupport),false,this);
    return GetWorld()->LineTraceSingleByChannel(Floor,GetActorLocation(),
        GetActorLocation()-FVector(0,0,Mesh->Bounds.BoxExtent.Z+12.f),ECC_Visibility,Query)
        && Floor.ImpactNormal.Z>.5f;
}
void ABDCrate::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    UpdateAudio();
    if (bRecovering) return;
    if (GetActorLocation().Z<Profile.FallKillHeight*100.f) { Respawn(); return; }
    if (!Mesh->IsSimulatingPhysics())
    {
        IncomingVelocity = FVector::ZeroVector;
        if (!IsSupported()) { Mesh->SetSimulatePhysics(true); Mesh->WakeAllRigidBodies(); StillTime=0.f; }
        return;
    }
    IncomingVelocity = Mesh->GetPhysicsLinearVelocity();
    if (MaxHorizontalSpeed>0.f && IncomingVelocity.Size2D()>MaxHorizontalSpeed)
    {
        const FVector XY = IncomingVelocity.GetSafeNormal2D()*MaxHorizontalSpeed;
        IncomingVelocity = FVector(XY.X,XY.Y,IncomingVelocity.Z);
        Mesh->SetPhysicsLinearVelocity(IncomingVelocity);
    }
    const bool bStill = IncomingVelocity.SizeSquared()<25.f
        && Mesh->GetPhysicsAngularVelocityInRadians().SizeSquared()<.0025f && IsSupported();
    StillTime = bStill ? StillTime+DeltaSeconds : 0.f;
    if (StillTime>.25f)
    {
        Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector);
        Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
        Mesh->SetSimulatePhysics(false);
        IncomingVelocity = FVector::ZeroVector;
    }
}
void ABDCrate::UpdateAudio()
{
    const auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>();
    const FVector Velocity=Mesh->IsSimulatingPhysics() ? Mesh->GetPhysicsLinearVelocity() : FVector::ZeroVector;
    const float Speed=Velocity.Size2D();
    const bool bSliding=!bRecovering && Mode && Mode->IsGameplayInputAllowed()
        && !UGameplayStatics::IsGamePaused(this) && Speed>8.f && FMath::Abs(Velocity.Z)<80.f && IsSupported();
    BDAudio::Loop(this,EBDSound::CrateSlide,bSliding,FMath::Clamp(Speed/650.f,.15f,.85f),
        FMath::Clamp(.8f+Speed/1200.f,.8f,1.4f));
}
void ABDCrate::EndPlay(const EEndPlayReason::Type Reason)
{
    BDAudio::Stop(this);
    Super::EndPlay(Reason);
}
void ABDCrate::ApplyBlast(const FVector& Origin,float Strength)
{
    if (bRecovering || Strength<=0.f) return;
    StillTime = 0.f;
    Mesh->SetSimulatePhysics(true);
    Mesh->WakeAllRigidBodies();
    FVector Direction = (GetActorLocation()-Origin).GetSafeNormal2D();
    if (Direction.IsNearlyZero()) Direction = FVector::ForwardVector;
    const FVector Impulse = Direction*Strength;
    FVector Contact = Mesh->GetCenterOfMass();
    Mesh->GetClosestPointOnCollision(Origin,Contact);
    Contact.Z = Mesh->GetCenterOfMass().Z;
    const FVector Lever = Contact-Mesh->GetCenterOfMass();
    const float YawImpulse = FVector::CrossProduct(Lever,Impulse).Z*Profile.CrateImpactTorqueScale;
    const float Inertia = FMath::Max(1.f,Mesh->GetInertiaTensor().Z);
    const float CurrentYaw = Mesh->GetPhysicsAngularVelocityInRadians().Z;
    const float DesiredYaw = FMath::Clamp(CurrentYaw+YawImpulse/Inertia,-Profile.CrateMaxAngularSpeed,Profile.CrateMaxAngularSpeed);
    IncomingVelocity = Mesh->GetPhysicsLinearVelocity()+Impulse/FMath::Max(Mesh->GetMass(),.01f);
    Mesh->AddImpulse(Impulse);
    Mesh->AddAngularImpulseInRadians(FVector(0,0,(DesiredYaw-CurrentYaw)*Inertia));
}
void ABDCrate::OnSolidHit(UPrimitiveComponent* HitComponent,AActor* OtherActor,
    UPrimitiveComponent* OtherComponent,FVector NormalImpulse,const FHitResult& Hit)
{
    // Character sweeps report hits despite their query-only capsules. They are
    // not moving walls: intentional courier force comes only from ApplyManualPush.
    if (Cast<APawn>(OtherActor)) return;
    if (!bRecovering && Mesh->IsSimulatingPhysics() && OtherComponent)
    {
        // Use approach speed, not support impulse: gravity repeatedly produces
        // floor contacts while a parked crate is completely silent.
        const float ContactSpeed=-FVector::DotProduct(IncomingVelocity-OtherComponent->GetComponentVelocity(),
            Hit.ImpactNormal.GetSafeNormal());
        const auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>();
        if (ContactSpeed>75.f && Mode && Mode->IsGameplayInputAllowed() && !UGameplayStatics::IsGamePaused(this))
            BDAudio::Play(this,EBDSound::CrateImpact,this,FMath::Clamp(ContactSpeed/800.f,.25f,1.f));
    }
    if (!Mesh->IsSimulatingPhysics() || !OtherComponent || OtherComponent->IsSimulatingPhysics()
        || FMath::Abs(Hit.ImpactNormal.Z)>.35f) return;
    const FVector Normal = Hit.ImpactNormal.GetSafeNormal2D();
    const FVector ObstacleVelocity = OtherComponent->GetComponentVelocity();
    const FVector RelativeIncoming = IncomingVelocity-ObstacleVelocity;
    const float Approach = -FVector::DotProduct(RelativeIncoming,Normal);
    if (Approach<=15.f) return;
    const FVector Velocity = Mesh->GetPhysicsLinearVelocity();
    const float Separating = FVector::DotProduct(Velocity-ObstacleVelocity,Normal);
    const float Missing = Approach*FMath::Clamp(Profile.CrateWallRestitution,0.f,1.f)-Separating;
    if (Missing<=0.f) return;
    FVector Rebound = Velocity+Normal*Missing;
    const FVector Planar = FVector(Rebound.X-ObstacleVelocity.X,Rebound.Y-ObstacleVelocity.Y,0.f);
    Rebound = Rebound-Planar+Planar.GetClampedToMaxSize(RelativeIncoming.Size2D());
    Mesh->SetPhysicsLinearVelocity(Rebound);
}
void ABDCrate::Respawn()
{
    if (bRecovering) return;
    if (auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>())
        if (Mode->RequestSceneReset()) return;
    bRecovering = true;
    BDAudio::Stop(this);
    Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector);
    Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    Mesh->SetSimulatePhysics(false);
    SetActorHiddenInGame(true);
    SetActorEnableCollision(false);
    GetWorldTimerManager().SetTimer(RespawnTimer,this,&ABDCrate::FinishRespawn,FMath::Max(.01f,Profile.RespawnDelay),false);
}
void ABDCrate::FinishRespawn()
{
    FVector Position = SpawnTransform.GetLocation();
    Position.Z = SpawnFloorZ+60.f*Profile.CrateSize;
    SetActorLocationAndRotation(Position,SpawnTransform.GetRotation(),false,nullptr,ETeleportType::TeleportPhysics);
    SetActorHiddenInGame(false);
    SetActorEnableCollision(true);
    Mesh->SetSimulatePhysics(true);
    Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector);
    Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    Mesh->WakeAllRigidBodies();
    IncomingVelocity = FVector::ZeroVector;
    StillTime = 0.f;
    bRecovering = false;
    BDAudio::Play(this,EBDSound::Respawn,this,.85f);
}

void ABDCrate::SetRespawnCheckpoint(FVector WorldPosition)
{
    SpawnTransform.SetLocation(WorldPosition);
    SpawnFloorZ=WorldPosition.Z-(60.f*GetActorScale3D().Z/1.2f);
}

void ABDCrate::ApplyExternalAcceleration(const FVector& Acceleration)
{
    if (bRecovering || Acceleration.IsNearlyZero() || Acceleration.ContainsNaN()) return;
    // Conveyors / fans are intentional forces, so release the parked-cargo lock
    // before Chaos integrates this frame. Courier pushing uses its own bounded effort below.
    StillTime=0.f;
    Mesh->SetSimulatePhysics(true);
    Mesh->WakeAllRigidBodies();
    Mesh->AddForce(Acceleration*Mesh->GetMass());
}

bool ABDCrate::ApplyManualPush(const FVector& Direction,const FVector& ContactPoint,
    float EffortFraction,float DeltaSeconds,const FBDPhysicsSettings& PushSettings)
{
    if (bRecovering || !PushSettings.bSlowCratePush || DeltaSeconds<=0.f || EffortFraction<=0.f
        || Direction.ContainsNaN() || ContactPoint.ContainsNaN() || !IsSupported()) return false;
    const FVector Forward=Direction.GetSafeNormal2D();
    if (Forward.IsNearlyZero()) return false;
    const float Effort=FMath::Clamp(EffortFraction,0.f,1.f);
    const float TargetSpeed=FMath::Max(0.f,PushSettings.CratePushSpeed)*100.f*Effort;
    if (ManualPushFrame!=GFrameCounter)
    {
        ManualPushFrame=GFrameCounter;
        QueuedManualVelocity=FVector::ZeroVector;
        QueuedManualYaw=0.f;
    }
    const FVector Velocity=(Mesh->IsSimulatingPhysics() ? Mesh->GetPhysicsLinearVelocity() : FVector::ZeroVector)
        +QueuedManualVelocity;
    // Do not drag, brake or clamp a crate already travelling under an explosion,
    // conveyor or fan. Only add a small courier impulse while it is slow enough.
    if (TargetSpeed<=0.f || Velocity.Size2D()>=TargetSpeed) return false;
    // A parked crate has simulation disabled; GetMass() is only valid after waking it.
    Mesh->SetSimulatePhysics(true);
    Mesh->WakeAllRigidBodies();
    const float Mass=FMath::Max(.01f,Mesh->GetMass());
    const float ManualForce=30.f*FMath::Max(0.f,PushSettings.CratePushAcceleration)*100.f*Effort;
    // Solve the remaining speed-circle distance along this push direction. This
    // bounds this added impulse without overwriting sideways momentum.
    const FVector Planar(Velocity.X,Velocity.Y,0.f);
    const float Along=FVector::DotProduct(Planar,Forward);
    const float Headroom=FMath::Max(0.f,-Along+FMath::Sqrt(FMath::Max(0.f,
        Along*Along+TargetSpeed*TargetSpeed-Planar.SizeSquared())));
    const float AddedSpeed=FMath::Min(ManualForce*DeltaSeconds/Mass,Headroom);
    if (AddedSpeed<=0.f) return false;
    StillTime=0.f;
    const FVector Impulse=Forward*(AddedSpeed*Mass);
    FVector Lever=ContactPoint-Mesh->GetCenterOfMass();
    Lever.Z=0.f;
    const float Inertia=FMath::Max(1.f,Mesh->GetInertiaTensor().Z);
    const float CurrentYaw=Mesh->GetPhysicsAngularVelocityInRadians().Z+QueuedManualYaw;
    const float Limit=FMath::Max(0.f,PushSettings.CratePushMaxAngularSpeed);
    if (FMath::Abs(CurrentYaw)<Limit)
    {
        const float AddedYaw=FVector::CrossProduct(Lever,Impulse).Z/Inertia;
        const float TargetYaw=FMath::Clamp(CurrentYaw+AddedYaw,-Limit,Limit);
        Mesh->AddAngularImpulseInRadians(FVector(0,0,(TargetYaw-CurrentYaw)*Inertia));
        QueuedManualYaw+=TargetYaw-CurrentYaw;
    }
    IncomingVelocity=Velocity+Impulse/Mass;
    QueuedManualVelocity+=Impulse/Mass;
    Mesh->AddImpulse(Impulse);
    return true;
}
