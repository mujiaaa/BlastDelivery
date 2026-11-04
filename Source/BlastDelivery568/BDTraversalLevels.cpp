#include "BDTraversalLevels.h"
#include "BDAlphaLook.h"
#include "BDAlphaSession.h"
#include "BDAudio.h"
#include "BDBomb.h"
#include "BDCharacter.h"
#include "BDCrate.h"
#include "BDPlayerController.h"
#include "BDVisuals.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Canvas.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
const FLinearColor Blue(.08f,.55f,.82f), Pink(.87f,.24f,.38f);
FActorSpawnParameters SpawnParams()
{
    FActorSpawnParameters P;
    P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    return P;
}
void Identify(AActor* Actor, const TCHAR* Name)
{
    Actor->Tags.Add(TEXT("TraversalLevel"));
    Actor->Tags.Add(FName(Name));
#if WITH_EDITOR
    Actor->SetActorLabel(Name);
#endif
}
AStaticMeshActor* Box(UWorld* World, const TCHAR* Name, FVector Center, FVector Size,
    const TCHAR* Material, bool bSolid = false, float Yaw = 0.f)
{
    auto* A = World->SpawnActor<AStaticMeshActor>(Center,FRotator(0,Yaw,0),SpawnParams());
    Identify(A,Name);
    auto* M = A->GetStaticMeshComponent();
    M->SetMobility(EComponentMobility::Movable);
    BDVisuals::Shape(M,TEXT("Cube"));
    BDAlphaLook::Material(M,Material);
    M->SetWorldScale3D(Size/100.f);
    if (bSolid)
    {
        M->SetCollisionProfileName(TEXT("BlockAll"));
        M->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
    }
    return A;
}
void Platform(UWorld* World, const TCHAR* Name, FVector Center, FVector2D Size)
{
    Box(World,Name,Center-FVector(0,0,95),FVector(Size.X,Size.Y,190),TEXT("Floor"),true);
    // Inset tiles are decorative; the full slab supplies one continuous collider.
    for (float X=-Size.X*.5f; X<Size.X*.5f-1; X+=100)
        for (float Y=-Size.Y*.5f; Y<Size.Y*.5f-1; Y+=100)
        {
            const float W=FMath::Min(100.f,Size.X*.5f-X), H=FMath::Min(100.f,Size.Y*.5f-Y);
            Box(World,TEXT("Traversal floor tile"),Center+FVector(X+W*.5f,Y+H*.5f,.6f),
                FVector(W-3,H-3,1.2f),TEXT("FloorLight"));
        }
}
void Path(UWorld* World, const TCHAR* Name, FVector A, FVector B, float Width)
{
    const FVector D=B-A;
    Box(World,Name,(A+B)*.5f-FVector(0,0,95),FVector(D.Size2D()+60,Width,190),TEXT("Floor"),true,D.Rotation().Yaw);
    Box(World,TEXT("Traversal path surface"),(A+B)*.5f+FVector(0,0,.6f),
        FVector(D.Size2D()+57,Width-3,1.2f),TEXT("FloorLight"),false,D.Rotation().Yaw);
    // Fine seams keep the same tiled floor language along the diagonal paths.
    for (float T=65; T<D.Size2D(); T+=100)
        Box(World,TEXT("Traversal path seam"),A+D.GetSafeNormal2D()*T+FVector(0,0,1.4f),
            FVector(2,Width-6,1),TEXT("Floor"),false,D.Rotation().Yaw);
}
void FinishCargo(ABDCrate* Crate)
{
    TArray<UStaticMeshComponent*> Parts;
    Crate->GetComponents(Parts);
    for (auto* M:Parts) BDAlphaLook::Material(M,M==Crate->Mesh ? TEXT("Crate") : TEXT("CrateBand"));
}
ABDGoal* DeliveryGoal(UWorld* World, FVector Center, FVector2D HalfSize)
{
    auto* G=World->SpawnActor<ABDGoal>(Center+FVector(0,0,100),FRotator::ZeroRotator,SpawnParams());
    Identify(G,TEXT("Traversal delivery goal"));
    G->Extent=FVector(HalfSize.X,HalfSize.Y,100);
    G->OnConstruction(G->GetActorTransform());
    BDAlphaLook::Material(G->Mesh,TEXT("Goal"));
    for (int32 Axis=0; Axis<2; ++Axis) for (float Sign:{-1.f,1.f})
    {
        FVector P=Center+FVector(0,0,7), S(HalfSize.X*2,HalfSize.Y*2,2);
        P[Axis]+=Sign*HalfSize[Axis]; S[Axis]=4;
        Box(World,TEXT("Traversal goal outline"),P,S,TEXT("GoalOutline"));
    }
    return G;
}
}

ABDSpikeBarrier::ABDSpikeBarrier()
{
    PrimaryActorTick.bCanEverTick=true;
}
void ABDSpikeBarrier::Build(float Length, FLinearColor Color)
{
    RaisedPosition=GetActorLocation();
    Mesh->SetVisibility(false);
    // Only couriers are blocked. Physical bombs, grip-clearance visibility
    // sweeps, and the PhysicsBody trajectory preview all ignore this barrier.
    Collision->SetBoxExtent(FVector(Length*.5f,18,32));
    Collision->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
    Collision->SetCollisionObjectType(ECC_WorldDynamic);
    Collision->SetCollisionResponseToAllChannels(ECR_Ignore);
    Collision->SetCollisionResponseToChannel(ECC_Pawn,ECR_Block);
    Collision->CanCharacterStepUpOn=ECB_No;
    SetActorLocation(RaisedPosition+FVector(0,0,32));
    RaisedPosition=GetActorLocation();
    const int32 Count=FMath::CeilToInt(Length/38.f);
    for (int32 I=0; I<Count; ++I)
    {
        auto* Spike=NewObject<UStaticMeshComponent>(this);
        AddInstanceComponent(Spike);
        Spike->SetupAttachment(Collision);
        BDVisuals::Shape(Spike,TEXT("Cone"));
        Spike->SetRelativeLocation(FVector((I+.5f)*Length/Count-Length*.5f,0,0));
        Spike->SetRelativeScale3D(FVector(.38f,.38f,.64f));
        BDVisuals::Tint(Spike,Color);
        Spike->RegisterComponent();
    }
}
void ABDSpikeBarrier::Retract()
{
    if (bActivated) return;
    bActivated=true;
    BDAudio::Play(this,EBDSound::SpikeRetract,this);
}
void ABDSpikeBarrier::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bActivated || IsRetracted()) return;
    Retraction=FMath::Min(1.f,Retraction+DeltaSeconds/.8f);
    const float Ease=Retraction*Retraction*(3-2*Retraction);
    SetActorLocation(RaisedPosition-FVector(0,0,90*Ease));
    if (IsRetracted()) Collision->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}
void ABDSettledCrateButton::ConfigureButton(ABDSpikeBarrier* InSpikes,FLinearColor Color,FVector2D InHalfSize)
{
    Spikes=InSpikes;
    HalfSize=InHalfSize;
    Trigger->SetBoxExtent(FVector(HalfSize.X,HalfSize.Y,80));
    Trigger->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetRelativeScale3D(FVector(HalfSize.X*.02f,HalfSize.Y*.02f,.05f));
    Mesh->SetRelativeLocation(FVector(0,0,3));
    BDVisuals::Tint(Mesh,Color);
}
bool ABDSettledCrateButton::OverlapsSupportedCrate(const ABDCrate* Box) const
{
    if (!IsValid(Box) || Box->IsRecovering()) return false;
    // The plates are axis aligned, but cargo can yaw after a blast. Test both
    // rectangles' axes so a rotated crate's empty bounding-box corner cannot
    // activate a plate. Full containment belongs only to green delivery goals.
    const FBox Bounds=Box->Mesh->Bounds.GetBox();
    const FVector P=GetActorLocation();
    FHitResult Floor;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(SpikeButtonSupport),false,Box);
    if (!GetWorld()->LineTraceSingleByChannel(Floor,Box->GetActorLocation(),
        Box->GetActorLocation()-FVector(0,0,Bounds.GetExtent().Z+12),ECC_Visibility,Query)
        || Floor.ImpactNormal.Z<.5f) return false;
    if (FMath::Abs(Bounds.Min.Z-P.Z)>=12.f) return false;
    const FVector Delta=Box->GetActorLocation()-P;
    const FVector Forward=Box->GetActorForwardVector(), Right=Box->GetActorRightVector();
    const FVector Half=Box->Mesh->GetComponentScale().GetAbs()*50.f;
    for (const FVector Axis:{FVector::ForwardVector,FVector::RightVector,Forward,Right})
    {
        const float Radius=HalfSize.X*FMath::Abs(Axis.X)+HalfSize.Y*FMath::Abs(Axis.Y)
            +Half.X*FMath::Abs(FVector::DotProduct(Axis,Forward))+Half.Y*FMath::Abs(FVector::DotProduct(Axis,Right));
        if (FMath::Abs(FVector::DotProduct(Delta,Axis))>=Radius) return false;
    }
    return true;
}
void ABDSettledCrateButton::Tick(float DeltaSeconds)
{
    // Do not run ABDPressurePlate's immediate/player-operated activation policy.
    AActor::Tick(DeltaSeconds);
    if (bActivated) return;
    const auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>();
    if (!Mode || !Mode->IsGameplayInputAllowed()) return;
    ABDCrate* Candidate=nullptr;
    for (TActorIterator<ABDCrate> It(GetWorld()); It; ++It)
        if (OverlapsSupportedCrate(*It)
            && It->Mesh->GetPhysicsLinearVelocity().Size()<=Mode->GetPhysicsSettings().GoalSpeedLimit*100.f
            && It->Mesh->GetPhysicsAngularVelocityInRadians().Size()<=Mode->GetPhysicsSettings().GoalAngularSpeedLimit)
        { Candidate=*It; break; }
    if (!Candidate) { SettledFor=0; SettlingCrate.Reset(); return; }
    if (SettlingCrate.Get()!=Candidate) { SettledFor=0; SettlingCrate=Candidate; }
    SettledFor+=DeltaSeconds;
    if (SettledFor>=Mode->GetPhysicsSettings().GoalSettleSeconds)
    {
        bActivated=true;
        Mesh->SetRelativeLocation(FVector(0,0,1.5f));
        if (Spikes) Spikes->Retract();
    }
}

ABDTraversalGameMode::ABDTraversalGameMode()
{
    DefaultPawnClass=nullptr;
    HUDClass=ABDTraversalHUD::StaticClass();
}
void ABDTraversalGameMode::BeginPlay()
{
    Super::BeginPlay();
    TArray<AActor*> Remove;
    for (TActorIterator<AActor> It(GetWorld()); It; ++It)
        if (It->IsA<ABDCharacter>() || It->IsA<ABDBomb>() || It->IsA<ABDCrate>() || It->IsA<ABDBarrier>()
            || It->IsA<ABDPressurePlate>() || It->IsA<ABDGoal>() || It->IsA<AStaticMeshActor>() || It->IsA<APlayerStart>()) Remove.Add(*It);
    for (AActor* A:Remove) A->Destroy();
    Crate=nullptr; Goal=nullptr; Gate=nullptr; ActiveBomb=nullptr;
    BDAlphaLook::ConfigurePlaygroundLighting(GetWorld());
    // The backdrop has no collision. All unbuilt space is a real fall, including
    // below the low slab sides; the standard character/crate recovery handles it.
    Box(GetWorld(),TEXT("Traversal void"),FVector(1000,0,-650),FVector(10000,10000,4),TEXT("Backdrop"));
    if (bSpikeLevel) BuildSpikes(); else BuildCliff();
    FinishCargo(Crate);
    FVector Safe=FVector::ZeroVector;
    if (FindNearbyCheckpoint(Courier,Courier->GetActorLocation(),Safe))
    { PlayerSafeHistory.Add(Safe); Courier->SetRespawnCheckpoint(Safe); }
    if (FindNearbyCheckpoint(Crate,Crate->GetActorLocation(),Safe))
    { CrateSafeHistory.Add(Safe); Crate->SetRespawnCheckpoint(Safe); }
    PossessCourier();
}
bool ABDTraversalGameMode::PossessCourier()
{
    auto* PC=Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(this,0));
    if (!PC || !Courier) return false;
    PC->Possess(Courier);
    PC->ResetBombInput();
    PC->SetPlaygroundView(bSpikeLevel ? FVector(900,-60,0) : FVector(900,0,0),bSpikeLevel?2700.f:3000.f,bSpikeLevel?2200.f:2100.f);
    Courier->FacePoint(Courier->GetActorLocation()+(bSpikeLevel ? ShortThrowDirection() : -JumpDirection(0))*300);
    bReady=true;
    return true;
}
void ABDTraversalGameMode::Tick(float DeltaSeconds)
{
    if (!bReady && !PossessCourier()) return;
    if (!bCompleted) UpdateSafeRespawns(DeltaSeconds);
    if (!bSpikeLevel)
        if (auto* PC=Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(this,0)))
            PC->FollowTutorialView(FVector(FMath::Clamp(Courier->GetActorLocation().X+550.f,900.f,4150.f),0,0));
    // Opening both barriers is part of delivery even if cargo is blasted over one.
    if (bSpikeLevel && (!BlueButton->bActivated || !PinkButton->bActivated))
    {
        AGameModeBase::Tick(DeltaSeconds);
        ElapsedSeconds+=DeltaSeconds;
    }
    else Super::Tick(DeltaSeconds);
}
bool ABDTraversalGameMode::SafeCheckpoint(AActor* Actor,FVector Position,FVector& SafePosition) const
{
    const bool bPlayer=Actor==Courier;
    if (!IsValid(Actor) || (!bPlayer && Actor!=Crate)) return false;
    const float Radius=Courier->GetCapsuleComponent()->GetScaledCapsuleRadius();
    const float HalfHeight=bPlayer ? Courier->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 60.f*Crate->GetActorScale3D().Z/1.2f;
    // Cargo respawns in its original orientation. Reserve its current rotated
    // footprint as well as that original cube, plus 30 cm of edge clearance.
    const FVector CargoHalf=Crate->Mesh->Bounds.BoxExtent.ComponentMax(FVector(HalfHeight));
    const FVector Footprint=bPlayer ? FVector(Radius+30,Radius+30,0) : CargoHalf+FVector(30,30,0);
    FCollisionQueryParams GroundQuery(SCENE_QUERY_STAT(TraversalSafeGround),false,Actor);
    GroundQuery.AddIgnoredActor(Courier); GroundQuery.AddIgnoredActor(Crate);
    const float Feet=Position.Z-HalfHeight;
    float FloorZ=0;
    for (int32 I=0; I<9; ++I)
    {
        FVector Offset=FVector::ZeroVector;
        if (bPlayer && I>0)
        {
            const float Angle=(I-1)*PI/4;
            Offset=FVector(FMath::Cos(Angle)*Footprint.X,FMath::Sin(Angle)*Footprint.Y,0);
        }
        else if (!bPlayer)
        {
            // Centre first, then all four corners and edge midpoints.
            static const FVector2D Samples[]={{0,0},{-1,-1},{-1,0},{-1,1},{0,-1},{0,1},{1,-1},{1,0},{1,1}};
            Offset=FVector(Samples[I].X*Footprint.X,Samples[I].Y*Footprint.Y,0);
        }
        const FVector Top(Position.X+Offset.X,Position.Y+Offset.Y,Feet+12);
        FHitResult Hit;
        if (!GetWorld()->LineTraceSingleByChannel(Hit,Top,Top-FVector(0,0,32),ECC_Visibility,GroundQuery)
            || Hit.ImpactNormal.Z<.9f || !Hit.GetComponent() || Hit.GetComponent()->IsSimulatingPhysics()
            || Cast<ABDBomb>(Hit.GetActor())) return false;
        if (I==0) FloorZ=Hit.ImpactPoint.Z;
        else if (FMath::Abs(Hit.ImpactPoint.Z-FloorZ)>3.f) return false;
    }
    SafePosition=FVector(Position.X,Position.Y,FloorZ+HalfHeight+2.f);
    FCollisionQueryParams Clearance(SCENE_QUERY_STAT(TraversalRespawnClearance),false,Actor);
    const FCollisionShape Shape=bPlayer ? FCollisionShape::MakeCapsule(Radius,HalfHeight-1.f)
        : FCollisionShape::MakeBox(FVector(CargoHalf.X,CargoHalf.Y,HalfHeight-1.f));
    if (GetWorld()->OverlapBlockingTestByChannel(SafePosition,FQuat::Identity,bPlayer ? ECC_Pawn : ECC_PhysicsBody,Shape,Clearance)) return false;
    // Hidden recovering actors have collision disabled. Reserve their own
    // checkpoint too, so simultaneous falls cannot respawn the pair intersecting.
    if ((bPlayer && Crate->IsRecovering()) || (!bPlayer && Courier->IsRecovering()))
    {
        const FVector Other=bPlayer ? Crate->GetSpawnPosition() : Courier->GetSpawnPosition();
        const FVector Delta=(SafePosition-Other).GetAbs();
        const FVector Extent=Crate->Mesh->Bounds.BoxExtent+FVector(Radius+4,Radius+4,Courier->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+4);
        if (Delta.X<Extent.X && Delta.Y<Extent.Y && Delta.Z<Extent.Z) return false;
    }
    return true;
}
bool ABDTraversalGameMode::FindNearbyCheckpoint(AActor* Actor,FVector Near,FVector& SafePosition) const
{
    if (SafeCheckpoint(Actor,Near,SafePosition)) return true;
    // Stay on the same floor elevation and prefer a small local correction to
    // losing platform progress when the other object occupies a saved position.
    for (float Radius=25; Radius<=200; Radius+=25)
        for (int32 I=0; I<16; ++I)
        {
            const float Angle=I*PI/8;
            if (SafeCheckpoint(Actor,Near+FVector(FMath::Cos(Angle)*Radius,FMath::Sin(Angle)*Radius,0),SafePosition)) return true;
        }
    return false;
}
void ABDTraversalGameMode::UpdateSafeRespawns(float DeltaSeconds)
{
    auto Remember=[](TArray<FVector>& History,FVector Point)
    {
        if (History.IsEmpty() || FVector::Dist2D(History.Last(),Point)>25.f) History.Add(Point);
        if (History.Num()>64) History.RemoveAt(0);
    };
    FVector Safe=FVector::ZeroVector;
    if (Courier->IsRecovering())
    {
        PlayerGroundedFor=0;
        if (FindNearbyCheckpoint(Courier,Courier->GetSpawnPosition(),Safe)) Courier->SetRespawnCheckpoint(Safe);
        else for (int32 I=PlayerSafeHistory.Num()-1; I>=0; --I)
            if (FindNearbyCheckpoint(Courier,PlayerSafeHistory[I],Safe)) { Courier->SetRespawnCheckpoint(Safe); break; }
    }
    else
    {
        const bool bGrounded=Courier->GetCharacterMovement()->IsMovingOnGround()
            && FMath::Abs(Courier->GetVelocity().Z)<20.f && SafeCheckpoint(Courier,Courier->GetActorLocation(),Safe);
        PlayerGroundedFor=bGrounded ? PlayerGroundedFor+DeltaSeconds : 0.f;
        if (bGrounded && PlayerGroundedFor>=.25f) { Remember(PlayerSafeHistory,Safe); Courier->SetRespawnCheckpoint(Safe); }
    }
    if (Crate->IsRecovering())
    {
        CrateStableFor=0;
        if (FindNearbyCheckpoint(Crate,Crate->GetSpawnPosition(),Safe)) Crate->SetRespawnCheckpoint(Safe);
        else for (int32 I=CrateSafeHistory.Num()-1; I>=0; --I)
            if (FindNearbyCheckpoint(Crate,CrateSafeHistory[I],Safe)) { Crate->SetRespawnCheckpoint(Safe); break; }
    }
    else
    {
        const bool bStable=Crate->Mesh->GetPhysicsLinearVelocity().SizeSquared()<25.f
            && Crate->Mesh->GetPhysicsAngularVelocityInRadians().SizeSquared()<.0025f
            && SafeCheckpoint(Crate,Crate->GetActorLocation(),Safe);
        CrateStableFor=bStable ? CrateStableFor+DeltaSeconds : 0.f;
        if (bStable && CrateStableFor>=.35f) { Remember(CrateSafeHistory,Safe); Crate->SetRespawnCheckpoint(Safe); }
    }
}
void ABDTraversalGameMode::RestartTutorial()
{
    if (auto* Session=GetGameInstance<UBDAlphaSession>())
        Session->StartLevel(bSpikeLevel ? UBDAlphaSession::SpikeLevelIndex : UBDAlphaSession::CliffLevelIndex);
}
FVector ABDTraversalGameMode::PlatformCenter(int32 Index) const
{
    // PIE/Chaos calibration: a naturally detonating fully charged held bomb
    // travels 1409 cm from rest at 60 Hz with the shared damping and no steering.
    // The second crossing is longer; each slab still provides landing margin.
    static const FVector Centers[]={{0,0,0},{1540,-720,0},{3040,330,0},{4700,-100,0}};
    return Centers[FMath::Clamp(Index,0,3)];
}
FVector ABDTraversalGameMode::JumpDirection(int32 Index) const
{
    return (PlatformCenter(Index+1)-PlatformCenter(Index)).GetSafeNormal2D();
}
FVector ABDTraversalGameMode::JumpTakeoff(int32 Index) const
{
    return PlatformCenter(Index)+JumpDirection(Index)*(Index==0?180.f:210.f)+FVector(0,0,94);
}
FVector ABDTraversalGameMode::DoodlePosition(int32 Index) const
{
    return Index==0 ? FVector(0,-440,30) : FVector(4730,-760,30);
}
void ABDTraversalGameMode::BuildCliff()
{
    for (int32 I=0; I<4; ++I)
        Platform(GetWorld(),*FString::Printf(TEXT("Cliff platform %d"),I),PlatformCenter(I),
            I==3 ? FVector2D(700,1000) : FVector2D(500,500));
    // 200 x 200 cm is approximately twice the old 140 x 140 cm surface area.
    // Keep the left edge at x=4350 and the crate half inside the inner edge.
    Goal=DeliveryGoal(GetWorld(),FVector(4450,-320,0),FVector2D(100,100));
    Crate=GetWorld()->SpawnActor<ABDCrate>(FVector(4550,-320,63),FRotator::ZeroRotator,SpawnParams());
    Identify(Crate,TEXT("Cliff standard delivery crate"));
    Courier=GetWorld()->SpawnActor<ABDCharacter>(JumpTakeoff(0),FRotator::ZeroRotator,SpawnParams());
}
void ABDTraversalGameMode::BuildSpikes()
{
    Platform(GetWorld(),TEXT("Spikes left branch"),FVector(0,175,0),FVector2D(380,1650));
    Path(GetWorld(),TEXT("Spikes descending branch"),FVector(190,-480,0),FVector(700,240,0),340);
    Path(GetWorld(),TEXT("Spikes lower-left branch"),FVector(0,850,0),FVector(600,50,0),380);
    Path(GetWorld(),TEXT("Spikes rising branch"),FVector(600,50,0),FVector(1950,-800,0),380);
    Platform(GetWorld(),TEXT("Spikes goal island"),FVector(1950,-800,0),FVector2D(500,650));
    auto* BlueSpikes=GetWorld()->SpawnActor<ABDSpikeBarrier>(FVector(0,-260,0),FRotator::ZeroRotator,SpawnParams());
    Identify(BlueSpikes,TEXT("Blue spikes")); BlueSpikes->Build(380,Blue);
    auto* PinkSpikes=GetWorld()->SpawnActor<ABDSpikeBarrier>(FVector(190,175,0),FRotator(0,90,0),SpawnParams());
    Identify(PinkSpikes,TEXT("Pink spikes")); PinkSpikes->Build(1650,Pink);
    BlueButton=GetWorld()->SpawnActor<ABDSettledCrateButton>(FVector(620,100,0),FRotator::ZeroRotator,SpawnParams());
    Identify(BlueButton,TEXT("Blue settled cargo button")); BlueButton->ConfigureButton(BlueSpikes,Blue,FVector2D(105,105));
    PinkButton=GetWorld()->SpawnActor<ABDSettledCrateButton>(FVector(1610,-630,0),FRotator::ZeroRotator,SpawnParams());
    Identify(PinkButton,TEXT("Pink settled cargo button")); PinkButton->ConfigureButton(PinkSpikes,Pink,FVector2D(105,105));
    Goal=DeliveryGoal(GetWorld(),FVector(1950,-800,0),FVector2D(210,270));
    Crate=GetWorld()->SpawnActor<ABDCrate>(FVector(440,-250,63),FRotator::ZeroRotator,SpawnParams());
    Identify(Crate,TEXT("Spikes standard delivery crate"));
    Courier=GetWorld()->SpawnActor<ABDCharacter>(ShortThrowPosition(),FRotator::ZeroRotator,SpawnParams());
}

ABDTraversalHUD::ABDTraversalHUD()
{
    static ConstructorHelpers::FObjectFinder<UTexture2D> Blast(TEXT("/Game/Traversal/Doodles/T_CliffBlastJump.T_CliffBlastJump"));
    static ConstructorHelpers::FObjectFinder<UTexture2D> Push(TEXT("/Game/Traversal/Doodles/T_CliffPush.T_CliffPush"));
    BlastJumpDoodle=Blast.Object;
    PushDoodle=Push.Object;
}
void ABDTraversalHUD::DrawHUD()
{
    ABDHUD::DrawHUD();
    const auto* Mode=GetWorld()->GetAuthGameMode<ABDTraversalGameMode>();
    const auto* Session=GetGameInstance<UBDAlphaSession>();
    if (!Canvas || !Mode || Mode->IsSpikeLevel() || (Session && (Session->GetScreen()!=EBDAlphaScreen::Playing || !Session->IsHUDVisible()))) return;
    const auto* PC=Cast<ABDPlayerController>(GetOwningPlayerController());
    const float ImageScale=Canvas->SizeX/FMath::Max(1.f,PC ? PC->GetViewWidth() : 3000.f)*2.f;
    for (int32 I=0; I<2; ++I)
    {
        UTexture2D* Texture=I==0 ? BlastJumpDoodle.Get() : PushDoodle.Get();
        FVector2D Screen;
        if (!Texture || !GetOwningPlayerController()->ProjectWorldLocationToScreen(Mode->DoodlePosition(I),Screen)) continue;
        // Keep the existing anchors and lower edge. Fit the supplied square
        // images without stretching, cropping, or editing their artwork.
        const float Side=200.f*ImageScale;
        DrawTexture(Texture,Screen.X-Side*.5f,Screen.Y-143.f*ImageScale,Side,Side,
            0,0,1,1,FLinearColor::White,BLEND_Translucent);
    }
}
