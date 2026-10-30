#include "BDCharacter.h"
#include "BDAudio.h"
#include "BDBomb.h"
#include "BDCrate.h"
#include "AIController.h"
#include "BDCharacterMovement.h"
#include "BDAlphaLook.h"
#include "BDAlphaSession.h"
#include "BDGameMode.h"
#include "BDJungle.h"
#include "BDVisuals.h"
#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "TimerManager.h"

ABDCharacter::ABDCharacter(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer.SetDefaultSubobjectClass<UBDCharacterMovement>(ACharacter::CharacterMovementComponentName))
{
    PrimaryActorTick.bCanEverTick = true;
    GetCapsuleComponent()->InitCapsuleSize(40.f, 90.f);
    // Swept movement blocks cargo without imparting contact impulses.
    GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Visibility, ECR_Ignore);
    bUseControllerRotationYaw = false;
    UCharacterMovementComponent* Move = GetCharacterMovement();
    Move->bOrientRotationToMovement = false;
    Move->bEnablePhysicsInteraction = false;
    Move->PushForceFactor = Move->InitialPushForceFactor = Move->TouchForceFactor = 0.f;
    Move->RepulsionForce = Move->StandingDownwardForceScale = 0.f;
    Move->GravityScale = 1.f;
    Move->MaxStepHeight = 12.f;
    Move->PerchRadiusThreshold = 12.f;
    Move->bCanWalkOffLedges = true;
    Move->MaxSimulationTimeStep = 1.f / 60.f;
    Move->MaxSimulationIterations = 12;
    // Unity's visual-only hierarchy: local (right,up,forward) becomes UE
    // (forward,right,up). Collision and aiming remain on the unchanged capsule.
    VisualRoot=CreateDefaultSubobject<USceneComponent>(TEXT("FacingVisual"));
    VisualRoot->SetupAttachment(GetCapsuleComponent());
    AddSoftCapsule(TEXT("RoundSuit"),FVector(0,0,-15),FVector(.83,.57,.75));
    AddPart(TEXT("Head"),FVector(0,0,42),FVector(.96));
    AddPart(TEXT("SoftFace"),FVector(34,0,43),FVector(.27,.70,.55),false,true);
    AddPart(TEXT("LeftEye"),FVector(47.5,-15,48),FVector(.045,.095,.19),true);
    AddPart(TEXT("RightEye"),FVector(47.5,15,48),FVector(.045,.095,.19),true);
    auto* Tuft=AddSoftCapsule(TEXT("Tuft"),FVector(0,-10,91),FVector(.13,.16,.13));
    Tuft->SetRelativeRotation(FQuat(FVector::ForwardVector,FMath::DegreesToRadians(35.f)));
    LeftHand=AddPart(TEXT("LeftArm"),FVector(12,-43,2),FVector(.30));
    RightHand=AddPart(TEXT("RightArm"),FVector(12,43,2),FVector(.30));
    LeftFoot=AddPart(TEXT("LeftFoot"),FVector(0,-24,-76),FVector(.45,.30,.22));
    RightFoot=AddPart(TEXT("RightFoot"),FVector(0,24,-76),FVector(.45,.30,.22));
    for (int32 Index=0; Index<3; ++Index)
    {
        auto* Drop=CreateDefaultSubobject<UStaticMeshComponent>(*FString::Printf(TEXT("EffortSweat%d"),Index));
        Drop->SetupAttachment(VisualRoot);
        BDVisuals::Shape(Drop,TEXT("Sphere"));
        Drop->SetRelativeScale3D(FVector(.08f,.08f,.15f));
        Drop->SetCastShadow(false);
        Drop->SetVisibility(false);
        SweatDrops.Add(Drop);
    }
    // A ready bomb is only a costume until LMB starts a real bomb. It owns no
    // collision, fuse, resource slot, or independent actor lifetime.
    ReadyBombShell=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ReadyBombShell"));
    ReadyBombWick=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ReadyBombWick"));
    ReadyBombTip=CreateDefaultSubobject<UStaticMeshComponent>(TEXT("ReadyBombTip"));
    for (UStaticMeshComponent* Part:{ReadyBombShell.Get(),ReadyBombWick.Get(),ReadyBombTip.Get()})
    {
        Part->SetupAttachment(GetCapsuleComponent());
        BDVisuals::Shape(Part,Part==ReadyBombWick ? TEXT("Cylinder") : TEXT("Sphere"));
        Part->SetCanEverAffectNavigation(false);
        Part->SetVisibility(false);
    }
}
UStaticMeshComponent* ABDCharacter::AddPart(const FName Name, const FVector& Location, const FVector& Scale,
    bool bEye, bool bLight, USceneComponent* Parent, const TCHAR* Shape)
{
    auto* Part = CreateDefaultSubobject<UStaticMeshComponent>(Name);
    Part->SetupAttachment(Parent ? Parent : VisualRoot.Get());
    BDVisuals::Shape(Part, Shape);
    Part->SetRelativeLocation(Location);
    Part->SetRelativeScale3D(Scale);
    if (bEye) Eyes.Add(Part); else if (bLight) LightParts.Add(Part); else BodyParts.Add(Part);
    return Part;
}
USceneComponent* ABDCharacter::AddSoftCapsule(const FName Name,const FVector& Location,const FVector& UnityScale)
{
    auto* Root=CreateDefaultSubobject<USceneComponent>(Name);
    Root->SetupAttachment(VisualRoot);
    Root->SetRelativeLocation(Location);
    // Unity's primitive capsule is one metre wide and two metres high: a
    // one-metre cylinder with hemispherical ends. Reproduce it with stock meshes.
    const FVector Scale(UnityScale.Z,UnityScale.X,UnityScale.Y);
    AddPart(FName(*(Name.ToString()+TEXT("Middle"))),FVector::ZeroVector,Scale,false,false,Root,TEXT("Cylinder"));
    AddPart(FName(*(Name.ToString()+TEXT("Top"))),FVector(0,0,50.f*UnityScale.Y),Scale,false,false,Root);
    AddPart(FName(*(Name.ToString()+TEXT("Bottom"))),FVector(0,0,-50.f*UnityScale.Y),Scale,false,false,Root);
    return Root;
}
void ABDCharacter::BeginPlay()
{
    Super::BeginPlay();
    if (const auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>()) Profile = Mode->GetPhysicsSettings();
    // Saved maps used a shorter capsule. Correct existing feet penetrating the floor.
    FHitResult Floor;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(CharacterInitialFloor), false, this);
    if (GetWorld()->LineTraceSingleByChannel(Floor, GetActorLocation()+FVector(0,0,100),
        GetActorLocation()-FVector(0,0,300), ECC_Visibility, Query) && Floor.ImpactNormal.Z > .7f)
    {
        const float MinimumZ = Floor.ImpactPoint.Z + GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 1.f;
        if (GetActorLocation().Z < MinimumZ) SetActorLocation(FVector(GetActorLocation().X,GetActorLocation().Y,MinimumZ));
    }
    ApplySettings(Profile);
    SpawnTransform = GetActorTransform();
    SpawnFloorZ = GetActorLocation().Z - GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    const auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>();
    const auto* Session=GetGameInstance<UBDAlphaSession>();
    const bool bAlphaPalette=Session ? (!Session->IsTutorial() || Session->GetScreen()==EBDAlphaScreen::MainMenu) : Mode && Mode->IsPlayground();
    auto ApplyMaterial=[bAlphaPalette](UStaticMeshComponent* Part,const TCHAR* Name)
    {
        if (bAlphaPalette) BDAlphaLook::Material(Part,Name);
        else BDVisuals::Material(Part,Name);
    };
    // Donor maps saved an older procedural mesh list. Rebuild runtime references
    // from the current native hierarchy rather than trust serialized old pointers.
    BodyParts.Reset(); Eyes.Reset(); LightParts.Reset();
    TArray<UStaticMeshComponent*> VisualMeshes; GetComponents(VisualMeshes);
    for (UStaticMeshComponent* Part:VisualMeshes)
    {
        if (!IsValid(Part) || !VisualRoot || !Part->IsAttachedTo(VisualRoot)) continue;
        if (Part->GetName().StartsWith(TEXT("EffortSweat"))) continue;
        if (Part->GetFName()==TEXT("LeftEye") || Part->GetFName()==TEXT("RightEye")) Eyes.Add(Part);
        else if (Part->GetFName()==TEXT("SoftFace")) LightParts.Add(Part);
        else BodyParts.Add(Part);
    }
    for (auto& Part : BodyParts) ApplyMaterial(Part,TEXT("Player"));
    for (auto& Eye : Eyes) ApplyMaterial(Eye,TEXT("Ink"));
    // The old tutorial palette has no Light asset; the new face uses its own
    // Alpha material in either room, without replacing any tutorial material.
    for (auto& Part : LightParts) BDAlphaLook::Material(Part,TEXT("Light"));
    for (auto& Drop : SweatDrops) BDVisuals::Tint(Drop,FLinearColor(.22f,.75f,1.f),true);
    ReadyBombMaterial=BDVisuals::Tint(ReadyBombShell,FLinearColor(.10f,.14f,.20f));
    BDVisuals::Tint(ReadyBombWick,FLinearColor(.65f,.48f,.25f));
    BDVisuals::Tint(ReadyBombTip,FLinearColor(.65f,.48f,.25f));
    ResetPresentation();
}
bool ABDCharacter::ApplySettings(const FBDPhysicsSettings& Settings)
{
    const float Size = FMath::Clamp(Settings.PlayerSize, .5f, 2.f);
    const float Previous = GetActorScale3D().X;
    const FVector Position = GetActorLocation() + FVector(0,0,90.f*(Size-Previous));
    if (Size > Previous + KINDA_SMALL_NUMBER && GetWorld() && bLocalConnected)
    {
        FCollisionQueryParams Query(SCENE_QUERY_STAT(PlayerResize), false, this);
        for (TActorIterator<ABDBomb> It(GetWorld()); It; ++It) if (It->IsHeld()) Query.AddIgnoredActor(*It);
        if (GetWorld()->OverlapBlockingTestByChannel(Position, GetActorQuat(), ECC_Pawn,
            FCollisionShape::MakeCapsule(FMath::Max(1.f,40.f*Size-.5f),90.f*Size-.5f), Query)) return false;
    }
    SetActorScale3D(FVector(Size));
    SetActorLocation(Position, false, nullptr, ETeleportType::TeleportPhysics);
    const float PreviousEnergyFraction=GetEnergyFraction();
    const bool bCapacityChanged=!FMath::IsNearlyEqual(GetEnergyCapacity(),FMath::Max(1.f,Settings.EnergyCapacity));
    Profile = Settings;
    Profile.PlayerSize = Size;
    if (!bEnergyInitialized) ResetEnergy();
    else if (bCapacityChanged) Energy=PreviousEnergyFraction*GetEnergyCapacity();
    WalkSpeed = Profile.MoveSpeed * 100.f;
    CastChecked<UBDCharacterMovement>(GetCharacterMovement())->Configure(Profile);
    return true;
}
void ABDCharacter::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    UpdateReadyBombPreview();
    if (IsRecovering()) return;
    if (GetActorLocation().Z < Profile.FallKillHeight*100.f) { Respawn(); return; }
    const auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>();
    if (!Mode || !Mode->IsGameplayInputAllowed() || UGameplayStatics::IsGamePaused(this))
    {
        bAttemptingCratePush=false;
        PushEffort=0.f;
        for (auto& Drop:SweatDrops) Drop->SetVisibility(false);
        return;
    }
    UpdateEnergyAndCratePush(DeltaSeconds);
    UpdatePresentation(DeltaSeconds);
    const bool bRecoiling = CastChecked<UBDCharacterMovement>(GetCharacterMovement())->IsBlastLocked();
    const FVector Velocity = bRecoiling ? GetVelocity() : FVector(MoveIntent.X,MoveIntent.Y,0.f)*WalkSpeed;
    if (Velocity.SizeSquared2D() < 1.f) return;
    for (TActorIterator<ABDBomb> It(GetWorld()); It; ++It)
    {
        if (It->IsHeld()) continue;
        const FVector Delta = It->GetActorLocation() - GetActorLocation();
        const float Reach = GetCapsuleComponent()->GetScaledCapsuleRadius() + It->GetWorldRadius() + 5.f;
        if (Delta.Size2D() <= Reach && FMath::Abs(Delta.Z) < GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+It->GetWorldRadius()
            && FVector::DotProduct(Velocity, Delta.GetSafeNormal2D()) > 0.f)
        {
            FHitResult Hit;
            FCollisionQueryParams Query(SCENE_QUERY_STAT(BombPushReach), false, this);
            Query.AddIgnoredActor(*It);
            if (!GetWorld()->LineTraceSingleByChannel(Hit, GetActorLocation(), It->GetActorLocation(), ECC_Visibility, Query))
                It->Push(Velocity, Delta.GetSafeNormal2D(), DeltaSeconds);
        }
    }
}
bool ABDCharacter::IsMenuToy() const
{
    const auto* Session=GetGameInstance<UBDAlphaSession>();
    return Session && Session->GetScreen()==EBDAlphaScreen::MainMenu;
}
bool ABDCharacter::IsEnergyGameplayActive() const
{
    if (const auto* Session=GetGameInstance<UBDAlphaSession>())
        if (Session->GetScreen()!=EBDAlphaScreen::Playing && Session->GetScreen()!=EBDAlphaScreen::MainMenu) return false;
    const auto* Mode=GetWorld() ? GetWorld()->GetAuthGameMode<ABDGameMode>() : nullptr;
    return Mode && !IsRecovering() && !GetController<AAIController>()
        && Mode->IsGameplayInputAllowed() && !UGameplayStatics::IsGamePaused(this);
}
void ABDCharacter::ResetEnergy()
{
    Energy=GetEnergyCapacity();
    SecondsSinceEnergyUse=0.f;
    PushEffort=0.f;
    bAttemptingCratePush=false;
    bEnergyInitialized=true;
}
float ABDCharacter::ConsumeEnergyTime(float Seconds,float CostPerSecond)
{
    if (!FMath::IsFinite(Seconds) || Seconds<=0.f) return 0.f;
    if (IsMenuToy()) return Seconds;
    if (CostPerSecond<=KINDA_SMALL_NUMBER) return Seconds;
    SecondsSinceEnergyUse=0.f;
    const float AffordableSeconds=FMath::Min(Seconds,Energy/CostPerSecond);
    Energy=FMath::Max(0.f,Energy-AffordableSeconds*CostPerSecond);
    return AffordableSeconds;
}
float ABDCharacter::ConsumeBombChargeTime(float Seconds)
{
    if (!IsEnergyGameplayActive() || !FMath::IsFinite(Seconds) || Seconds<=0.f) return 0.f;
    return Profile.bBombChargeEnergy ? ConsumeEnergyTime(Seconds,Profile.BombChargeEnergyPerSecond) : Seconds;
}
bool ABDCharacter::IsEnergyActionActive() const
{
    if (!IsEnergyGameplayActive() || IsMenuToy()) return false;
    const auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>();
    const ABDBomb* Held=Mode ? Mode->GetBombForPlayer(this) : nullptr;
    return (bAttemptingCratePush && Profile.CratePushEnergyPerSecond>KINDA_SMALL_NUMBER)
        || (Profile.bBombChargeEnergy && Profile.BombChargeEnergyPerSecond>KINDA_SMALL_NUMBER
            && IsValid(Held) && Held->GetHolder()==this && !Held->IsBanana());
}
float ABDCharacter::GetManualBombSizeFraction() const
{
    const auto* Mode=GetWorld() ? GetWorld()->GetAuthGameMode<ABDGameMode>() : nullptr;
    const ABDBomb* Held=Mode ? Mode->GetBombForPlayer(this) : nullptr;
    if (IsValid(Held) && Held->GetHolder()==this) return Held->UsesManualSize() ? Held->GetPowerFraction() : 0.f;
    return Profile.bManualBombSize ? ReadyBombSizeFraction : 0.f;
}
void ABDCharacter::ResetReadyBombSize()
{
    ReadyBombSizeFraction=0.f;
    UpdateReadyBombPreview();
}
bool ABDCharacter::CanShowReadyBomb() const
{
    if (!Profile.bAlwaysHoldBomb || IsRecovering() || !IsEnergyGameplayActive()) return false;
    const auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>();
    if (const ABDBomb* Bomb=Mode->GetBombForPlayer(this)) if (Bomb->GetHolder()==this) return false;
    // The donor Jungle selects banana bait by location. Never advertise a
    // grenade in its banana zone or put a ready bomb in an NPC's hands.
    const auto* Jungle=Cast<ABDJungleGameMode>(Mode);
    return !Jungle || !Jungle->ZoneAt(GetActorLocation());
}
void ABDCharacter::AdjustManualBombSize(float Steps)
{
    if (!FMath::IsFinite(Steps) || FMath::IsNearlyZero(Steps) || !IsEnergyGameplayActive()) return;
    auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>();
    ABDBomb* Held=Mode->GetBombForPlayer(this);
    const float Delta=Steps*FMath::Clamp(Profile.ManualBombSizeStep,.01f,1.f);
    if (IsValid(Held) && Held->GetHolder()==this)
    {
        if (Held->UsesManualSize()) Held->SetManualSizeFraction(Held->GetPowerFraction()+Delta);
        return;
    }
    // With the empty-hands experiment there is no invisible size preset.
    if (!Profile.bManualBombSize || !CanShowReadyBomb()) return;
    const float Desired=FMath::Clamp(ReadyBombSizeFraction+Delta,0.f,1.f);
    if (Desired>ReadyBombSizeFraction)
    {
        const float Scale=FMath::Lerp(1.f,FMath::Max(1.f,Profile.MaxChargeVisualScale),Desired);
        FVector Grip;
        if (!ABDBomb::FindClearHoldingPosition(this,Profile.BombRadius*100.f*Profile.BombSize*Scale,Grip)) return;
    }
    ReadyBombSizeFraction=Desired;
    UpdateReadyBombPreview();
}
void ABDCharacter::UpdateReadyBombPreview()
{
    if (!ReadyBombShell || !ReadyBombWick || !ReadyBombTip) return;
    bReadyBombVisible=CanShowReadyBomb();
    const float Fraction=Profile.bManualBombSize ? ReadyBombSizeFraction : 0.f;
    const float ChargeScale=FMath::Lerp(1.f,FMath::Max(1.f,Profile.MaxChargeVisualScale),Fraction);
    const float Scale=Profile.BombSize*ChargeScale;
    FVector Grip;
    if (bReadyBombVisible)
        bReadyBombVisible=ABDBomb::FindClearHoldingPosition(this,Profile.BombRadius*100.f*Scale,Grip);
    ReadyBombShell->SetVisibility(bReadyBombVisible);
    ReadyBombWick->SetVisibility(false);
    ReadyBombTip->SetVisibility(false);
    if (!bReadyBombVisible) return;
    const auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>();
    const EBDBombType Type=Mode->GetSelectedBombType(this);
    const bool bRemote=Type==EBDBombType::Remote;
    if (bReadyBombWasRemote!=bRemote)
    {
        BDVisuals::Shape(ReadyBombShell,bRemote ? TEXT("Cube") : TEXT("Sphere"));
        bReadyBombWasRemote=bRemote;
    }
    ReadyBombShell->SetWorldLocationAndRotation(Grip,GetActorRotation());
    ReadyBombShell->SetWorldScale3D(FVector(Profile.BombRadius*(bRemote ? 1.15f : 2.f)*Scale));
    if (ReadyBombMaterial)
        ReadyBombMaterial->SetVectorParameterValue(TEXT("Color"),Type==EBDBombType::Impact
            ? FLinearColor(1.f,.38f,.06f) : bRemote ? FLinearColor(.12f,.55f,.32f) : FLinearColor(.10f,.14f,.20f));
    if (Type!=EBDBombType::Impact)
    {
        const float Top=Profile.BombRadius*(bRemote ? 57.5f : 100.f);
        ReadyBombWick->SetWorldLocationAndRotation(Grip+FVector(0,0,(Top+8.f)*Scale),FRotator::ZeroRotator);
        ReadyBombWick->SetWorldScale3D(FVector(.075f,.075f,.18f)*Scale);
        ReadyBombTip->SetWorldLocationAndRotation(Grip+FVector(0,0,(Top+18.f)*Scale),FRotator::ZeroRotator);
        ReadyBombTip->SetWorldScale3D(FVector(.10f)*Scale);
        ReadyBombWick->SetVisibility(true);
        ReadyBombTip->SetVisibility(true);
    }
}
void ABDCharacter::UpdateEnergyAndCratePush(float DeltaSeconds)
{
    bAttemptingCratePush=false;
    if (!IsEnergyGameplayActive() || DeltaSeconds<=0.f) return;
    auto* Move=CastChecked<UBDCharacterMovement>(GetCharacterMovement());
    const float InputAmount=MoveIntent.Size();
    if (Profile.bSlowCratePush && InputAmount>.05f && Move->IsMovingOnGround() && !Move->IsBlastLocked())
    {
        const FVector Direction=FVector(MoveIntent.X,MoveIntent.Y,0.f).GetSafeNormal();
        const float Radius=GetCapsuleComponent()->GetScaledCapsuleRadius();
        const float HalfHeight=GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        const FVector Start=GetActorLocation()+FVector(0,0,2.f);
        FHitResult Contact;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(ManualCrateContact),false,this);
        // The first blocking sweep hit supplies the actual rotated-box surface.
        // A wall or another object in front prevents pushing through it.
        const bool bHit=GetWorld()->SweepSingleByChannel(Contact,Start,Start+Direction*8.f,
            FQuat::Identity,ECC_Pawn,FCollisionShape::MakeCapsule(FMath::Max(1.f,Radius-1.f),
                FMath::Max(Radius,HalfHeight-2.f)),Query);
        auto* Crate=bHit ? Cast<ABDCrate>(Contact.GetActor()) : nullptr;
        if (Crate && !Crate->IsRecovering() && FMath::Abs(Contact.ImpactNormal.Z)<.35f
            && FVector::DotProduct(Direction,-Contact.ImpactNormal)>.08f)
        {
            bAttemptingCratePush=true;
            PushDirection=Direction;
            const float AffordableSeconds=ConsumeEnergyTime(DeltaSeconds,Profile.CratePushEnergyPerSecond*InputAmount);
            if (AffordableSeconds>0.f)
                Crate->ApplyManualPush(Direction,Contact.ImpactPoint,InputAmount*AffordableSeconds/DeltaSeconds,
                    DeltaSeconds,Profile);
        }
    }
    PushEffort=FMath::FInterpTo(PushEffort,bAttemptingCratePush ? 1.f : 0.f,DeltaSeconds,12.f);
    const auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>();
    const ABDBomb* HeldBomb=Mode ? Mode->GetBombForPlayer(this) : nullptr;
    const bool bHoldingBomb=Profile.bBombChargeEnergy && Profile.BombChargeEnergyPerSecond>KINDA_SMALL_NUMBER
        && IsValid(HeldBomb) && HeldBomb->GetHolder()==this && !HeldBomb->IsBanana();
    // Holding a fully charged bomb or pushing on an empty tank still blocks recovery.
    if ((!bAttemptingCratePush || Profile.CratePushEnergyPerSecond<=KINDA_SMALL_NUMBER) && !bHoldingBomb)
    {
        const float PreviousIdle=SecondsSinceEnergyUse;
        SecondsSinceEnergyUse+=DeltaSeconds;
        const float RegenSeconds=FMath::Max(0.f,SecondsSinceEnergyUse-FMath::Max(PreviousIdle,Profile.EnergyRegenDelay));
        Energy=FMath::Min(GetEnergyCapacity(),Energy+RegenSeconds*Profile.EnergyRegenRate);
    }
}
void ABDCharacter::UpdateSweat(float DeltaSeconds)
{
    SweatPhase+=DeltaSeconds*1.5f;
    for (int32 Index=0;Index<SweatDrops.Num();++Index)
    {
        const float Phase=FMath::Frac(SweatPhase+Index/3.f);
        const float Pulse=FMath::Sin(Phase*PI);
        const float Side=Index%2==0 ? -1.f : 1.f;
        auto* Drop=SweatDrops[Index].Get();
        Drop->SetVisibility(PushEffort>.08f && Phase<.9f);
        Drop->SetRelativeLocation(FVector(-3.f-Phase*12.f,Side*(46.f+Phase*23.f),83.f-Phase*56.f));
        Drop->SetRelativeScale3D(FVector(.09f,.09f,.17f)*Pulse*PushEffort);
        Drop->SetRelativeRotation(FRotator(0,0,-Side*22.f));
    }
}
void ABDCharacter::ResetPresentation()
{
    WalkPhase=LandingPose=ThrowPose=0.f;
    StepSoundCooldown=AirborneSoundSeconds=AirborneDownSpeed=0.f;
    bWasAirborne=bWasHolding=false;
    VisualFacing=GetActorQuat();
    VisualRoot->SetRelativeLocation(FVector::ZeroVector);
    VisualRoot->SetRelativeScale3D(FVector::OneVector);
    VisualRoot->SetWorldRotation(VisualFacing);
    LeftFoot->SetRelativeLocation(FVector(0,-24,-76));
    RightFoot->SetRelativeLocation(FVector(0,24,-76));
    LeftHand->SetRelativeLocation(FVector(12,-43,2));
    RightHand->SetRelativeLocation(FVector(12,43,2));
    SweatPhase=PushEffort=0.f;
    bAttemptingCratePush=false;
    for (auto& Drop:SweatDrops) Drop->SetVisibility(false);
}
void ABDCharacter::UpdatePresentation(float DeltaSeconds)
{
    const auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>();
    const ABDBomb* Bomb=Mode ? Mode->GetBombForPlayer(this) : nullptr;
    const float Walking=FMath::Max(PushEffort*.45f,FMath::Clamp(GetVelocity().Size2D()/FMath::Max(1.f,WalkSpeed),0.f,1.f));
    const bool bAirborne=GetCharacterMovement()->IsFalling();
    const bool bActualHolding=IsValid(Bomb) && Bomb->GetHolder()==this;
    const bool bHolding=bActualHolding || bReadyBombVisible;
    // Only courier motion gets footsteps; the keeper's inherited animation
    // must not emit a second stream of player sounds.
    const bool bCourier=IsPlayerControlled() || (LocalPlayerSeat>0 && bLocalConnected);
    if (bAirborne)
    {
        AirborneSoundSeconds+=DeltaSeconds;
        AirborneDownSpeed=FMath::Max(AirborneDownSpeed,-GetVelocity().Z);
    }
    if (bWasAirborne && !bAirborne)
    {
        LandingPose=1.f;
        // Initial spawn/respawn's tiny settle is not a blast-jump landing.
        if (bCourier && AirborneSoundSeconds>.12f && AirborneDownSpeed>150.f)
            BDAudio::Play(this,EBDSound::PlayerLand,this,FMath::Clamp(AirborneDownSpeed/750.f,.35f,1.f));
        AirborneSoundSeconds=AirborneDownSpeed=0.f;
    }
    if (bWasHolding && !bActualHolding && IsValid(Bomb) && Bomb->WasThrown()) ThrowPose=1.f;
    bWasAirborne=bAirborne;
    bWasHolding=bActualHolding;
    const int32 PreviousStep=FMath::FloorToInt(WalkPhase/PI);
    WalkPhase+=DeltaSeconds*(5.f+Walking*8.f);
    StepSoundCooldown=FMath::Max(0.f,StepSoundCooldown-DeltaSeconds);
    if (bCourier && GetCharacterMovement()->IsMovingOnGround() && GetVelocity().SizeSquared2D()>FMath::Square(35.f)
        && PreviousStep!=FMath::FloorToInt(WalkPhase/PI) && StepSoundCooldown<=0.f)
    {
        BDAudio::Play(this,EBDSound::Footstep,this,IsMenuToy() ? .45f : FMath::Lerp(.45f,.8f,Walking));
        StepSoundCooldown=.16f;
    }
    LandingPose=FMath::Max(0.f,LandingPose-DeltaSeconds*4.f);
    ThrowPose=FMath::Max(0.f,ThrowPose-DeltaSeconds*4.f);
    const float Wobble=FMath::Sin(WalkPhase)*Walking;
    const FQuat IntendedFacing=!bHolding && PushEffort>.1f ? PushDirection.Rotation().Quaternion() : GetActorQuat();
    VisualFacing=FQuat::Slerp(VisualFacing,IntendedFacing,1.f-FMath::Exp(-12.f*DeltaSeconds)).GetNormalized();
    const float Lean=(bAirborne ? -18.f : bHolding ? -7.f : Walking*9.f+PushEffort*18.f)-ThrowPose*18.f;
    const float Roll=bAirborne ? FMath::Sin(WalkPhase*.5f)*12.f : -Wobble*8.f;
    const FQuat Pose=FQuat(FVector::RightVector,FMath::DegreesToRadians(Lean))
        *FQuat(FVector::ForwardVector,FMath::DegreesToRadians(Roll));
    VisualRoot->SetWorldRotation(VisualFacing*Pose);
    VisualRoot->SetRelativeLocation(FVector(0,0,bAirborne ? 0.f : FMath::Abs(Wobble)*6.5f-LandingPose*8.f));
    VisualRoot->SetRelativeScale3D(FVector(1.f+LandingPose*.14f,1.f+LandingPose*.20f,1.f-LandingPose*.25f));
    LeftFoot->SetRelativeLocation(FVector(Wobble*13.f,-24.f,-76.f+FMath::Max(0.f,Wobble)*10.f));
    RightFoot->SetRelativeLocation(FVector(-Wobble*13.f,24.f,-76.f+FMath::Max(0.f,-Wobble)*10.f));
    const float ArmsForward=bHolding ? 57.f : ThrowPose>0.f ? 60.f : FMath::Lerp(12.f,57.f,PushEffort);
    const float ArmHeight=bAirborne ? 45.f : bHolding ? 10.f : FMath::Lerp(2.f,15.f,PushEffort);
    LeftHand->SetRelativeLocation(FVector(ArmsForward,bAirborne ? -68.f : -43.f,ArmHeight-Wobble*7.f));
    RightHand->SetRelativeLocation(FVector(ArmsForward,bAirborne ? 68.f : 43.f,ArmHeight+Wobble*7.f));
    UpdateSweat(DeltaSeconds);
}
void ABDCharacter::MoveInRoom(const FVector2D& Input)
{
    if (IsRecovering()) return;
    const FVector2D Clamped = Input.GetClampedToMaxSize(1.f);
    MoveIntent = Clamped;
    AddMovementInput(FVector(Clamped.X,Clamped.Y,0.f).GetSafeNormal(), Clamped.Size());
}
void ABDCharacter::FacePoint(const FVector& Point)
{
    FVector Direction = Point - GetActorLocation();
    Direction.Z = 0.f;
    if (!Direction.IsNearlyZero()) SetActorRotation(Direction.Rotation());
}
FVector ABDCharacter::GetBombPosition() const
{
    float Radius = Profile.BombRadius * Profile.BombSize * 100.f;
    if (const auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>())
        if (const ABDBomb* Bomb=Mode->GetBombForPlayer(this)) if (Bomb->GetHolder()==this) Radius=Bomb->GetWorldRadius();
    FVector Grip=GetActorLocation()+GetActorForwardVector()*(GetCapsuleComponent()->GetScaledCapsuleRadius()+Radius+12.f)
        +FVector(0,0,15.f*Profile.PlayerSize);
    const float Feet=GetActorLocation().Z-GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    Grip.Z=FMath::Max(Grip.Z,Feet+Radius+4.f);
    return Grip;
}
void ABDCharacter::ApplyBlastVelocity(const FVector& VelocityChange)
{
    if (IsRecovering()) return;
    auto* Move = CastChecked<UBDCharacterMovement>(GetCharacterMovement());
    FVector NewVelocity = Move->Velocity + FVector(VelocityChange.X,VelocityChange.Y,0.f);
    NewVelocity.Z = FMath::Max(Move->Velocity.Z,VelocityChange.Z);
    Move->StartBlastLock();
    LaunchCharacter(NewVelocity, true, true);
}
void ABDCharacter::DrawBomb()
{
    if (!IsRecovering()) if (auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>()) Mode->DrawBomb(this);
}
void ABDCharacter::DropBomb()
{
    if (auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>())
        if (ABDBomb* Bomb=Mode->GetBombForPlayer(this)) if (!IsRecovering() && Bomb->GetHolder()==this) Bomb->Release(false);
}
void ABDCharacter::ThrowBomb()
{
    if (auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>())
    {
        if (IsRecovering() || !Mode->IsGameplayInputAllowed()) return;
        if (ABDBomb* Bomb=Mode->GetBombForPlayer(this)) if (Bomb->GetHolder()==this) Bomb->Release(true);
    }
}
void ABDCharacter::Respawn()
{
    if (IsRecovering()) return;
    if (auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>())
    {
        if (Mode->RequestSceneReset()) return;
        if (ABDBomb* Bomb=Mode->GetBombForPlayer(this)) if (Bomb->GetHolder()==this) Bomb->Release(false,false);
    }
    bRecovering = true;
    BDAudio::Stop(this);
    MoveIntent = FVector2D::ZeroVector;
    GetCharacterMovement()->StopMovementImmediately();
    GetCharacterMovement()->DisableMovement();
    SetActorHiddenInGame(true);
    SetActorEnableCollision(false);
    GetWorldTimerManager().SetTimer(RespawnTimer,this,&ABDCharacter::FinishRespawn,FMath::Max(.01f,Profile.RespawnDelay),false);
}
void ABDCharacter::FinishRespawn()
{
    FVector Position = SpawnTransform.GetLocation();
    Position.Z = SpawnFloorZ + GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    SetActorLocationAndRotation(Position,SpawnTransform.GetRotation(),false,nullptr,ETeleportType::TeleportPhysics);
    SetActorHiddenInGame(false);
    SetActorEnableCollision(true);
    auto* Move = CastChecked<UBDCharacterMovement>(GetCharacterMovement());
    Move->ClearBlastLock();
    Move->StopMovementImmediately();
    Move->SetMovementMode(MOVE_Falling);
    bRecovering = false;
    ResetEnergy();
    ResetReadyBombSize();
    ResetPresentation();
    BDAudio::Play(this,EBDSound::Respawn,this);
}
void ABDCharacter::SetLocalPlayerSeat(int32 Index)
{
    LocalPlayerSeat=FMath::Clamp(Index,0,3);
    const FLinearColor Colors[]={FLinearColor(.08f,.78f,.68f),FLinearColor(1.f,.36f,.28f),
        FLinearColor(.33f,.57f,1.f),FLinearColor(1.f,.78f,.18f)};
    auto Linear=[](float V){ return V<=.04045f ? V/12.92f : FMath::Pow((V+.055f)/1.055f,2.4f); };
    const FLinearColor C=Colors[LocalPlayerSeat];
    for (auto& Part:BodyParts) BDVisuals::Tint(Part,FLinearColor(Linear(C.R),Linear(C.G),Linear(C.B)));
    GetCharacterMovement()->bRunPhysicsWithNoController=LocalPlayerSeat>0;
}
void ABDCharacter::SetLocalPlayerConnected(bool bConnected,const FVector& SpawnPosition)
{
    GetWorldTimerManager().ClearTimer(RespawnTimer);
    bLocalConnected=bConnected;
    bRecovering=false;
    MoveIntent=FVector2D::ZeroVector;
    auto* Move=CastChecked<UBDCharacterMovement>(GetCharacterMovement());
    Move->StopMovementImmediately();
    Move->ClearBlastLock();
    SetActorHiddenInGame(!bConnected);
    SetActorEnableCollision(bConnected);
    if (!bConnected) { Move->DisableMovement(); return; }
    SetActorLocation(SpawnPosition,false,nullptr,ETeleportType::TeleportPhysics);
    SpawnTransform=GetActorTransform();
    SpawnFloorZ=SpawnPosition.Z-GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    Move->SetMovementMode(MOVE_Falling);
    ResetEnergy();
    ResetReadyBombSize();
    ResetPresentation();
}

void ABDCharacter::SetRespawnCheckpoint(FVector WorldPosition)
{
    SpawnTransform.SetLocation(WorldPosition);
    SpawnFloorZ=WorldPosition.Z-(GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
}
