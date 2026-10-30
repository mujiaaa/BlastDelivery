#include "BDAirport.h"
#include "BDAudio.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/PlatformMisc.h"
#include "BDAirportCharacter.h"
#include "BDAirportMesh.h"
#include "BDAlphaLook.h"
#include "BDAlphaSession.h"
#include "BDBomb.h"
#include "BDCharacter.h"
#include "BDCrate.h"
#include "BDPlayerController.h"
#include "BDPuzzleActors.h"
#include "BDVisuals.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Components/AudioComponent.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerStart.h"
#include "Kismet/GameplayStatics.h"
#include "Math/RotationMatrix.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Sound/SoundGroups.h"
#include "Sound/SoundWaveProcedural.h"
#include "TimerManager.h"

namespace BDAirport
{
constexpr float WindX=-8.2f, RampX=-.5f, RampStart=-3.f, RampEnd=3.5f, PlaneX=RampX, PlaneZ=5.5f;
constexpr float RampHeight=0.f, HoldHeight=1.3f, AStart=WindX-.85f, AEnd=WindX+.85f;
const float BMaxReach=18.f;
constexpr float ClearDuration=3.5f, RebuildSpeed=24.f, SmokeRadius=0.f;
const FVector CargoStart(-25.4f,.64f,0), WeightStart(-25.4f,.64f,0), PlayerStart(-27.4f,.95f,0);
const FVector Plate(-17.7f,.08f,10.7f), CarStart(16.5f,0,0), CarEnd(28.5f,0,0);
const FVector ControlA(-5.6f,.65f,4.8f), ControlB(7.3f,.8f,-4.65f);
const FVector EngineA(WindX,1.38f,7.0f), EngineB(5.4f,1.38f,-3.35f);

FActorSpawnParameters Spawn()
{
    FActorSpawnParameters P;
    P.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    return P;
}
void Identify(AActor* Actor,const TCHAR* Name)
{
    if (!Actor) return;
    Actor->Tags.Add(TEXT("AlphaAirport"));
#if WITH_EDITOR
    Actor->SetActorLabel(Name);
#endif
}
FVector Dimensions(const FVector& S) { return FVector(FMath::Abs(S.X),FMath::Abs(S.Z),FMath::Abs(S.Y)); }
void Tint(UStaticMeshComponent* Mesh,const TCHAR* Name)
{
    if (FCString::Strcmp(Name,TEXT("AirportCream"))==0) { BDVisuals::Tint(Mesh,FLinearColor(.87f,.73f,.44f)); return; }
    if (FCString::Strcmp(Name,TEXT("AirportBlue"))==0) { BDVisuals::Tint(Mesh,FLinearColor(.025f,.20f,.34f)); return; }
    if (FCString::Strcmp(Name,TEXT("AirportTeal"))==0) { BDVisuals::Tint(Mesh,FLinearColor(.004f,.043f,.059f)); return; }
    if (FCString::Strcmp(Name,TEXT("AirportGrey"))==0) { BDVisuals::Tint(Mesh,FLinearColor(.18f,.23f,.30f)); return; }
    if (FCString::Strcmp(Name,TEXT("AirportPale"))==0) { BDVisuals::Tint(Mesh,FLinearColor(.76f,.81f,.85f)); return; }
    if (FCString::Strcmp(Name,TEXT("AirportAirflow"))==0) { BDVisuals::Tint(Mesh,FLinearColor(.20f,.76f,.96f)); return; }
    if (FCString::Strcmp(Name,TEXT("Smoke"))==0) { BDVisuals::Tint(Mesh,FLinearColor(.33f,.22f,.52f)); return; }
    BDAlphaLook::Material(Mesh,Name);
}
}
using namespace BDAirport;

ABDAlphaAirportGameMode::ABDAlphaAirportGameMode()
{
    DefaultPawnClass=nullptr;
    PrimaryActorTick.TickGroup=TG_PrePhysics;
    PlayerCheckpoint=FromUnity(PlayerStart);
    CargoCheckpoint=FromUnity(CargoStart);
}

float ABDAlphaAirportGameMode::Now() const { return GetWorld() ? GetWorld()->GetTimeSeconds() : 0.f; }

AStaticMeshActor* ABDAlphaAirportGameMode::Box(const TCHAR* Name,const FVector& P,const FVector& Size,const TCHAR* Material,bool bSolid,float UnityYaw)
{
    // Unity +Y yaw maps to Unreal +Z yaw under (x,-z,y). Inverting this
    // sign mirrors both the rebound wall and the diagonal conveyor artwork.
    auto* Actor=GetWorld()->SpawnActor<AStaticMeshActor>(FromUnity(P),FRotator(0,UnityYaw,0),Spawn());
    Identify(Actor,Name);
    auto* Mesh=Actor->GetStaticMeshComponent();
    Mesh->SetMobility(EComponentMobility::Movable);
    BDVisuals::Shape(Mesh,TEXT("Cube"));
    Actor->SetActorScale3D(Dimensions(Size));
    Tint(Mesh,Material);
    if (bSolid)
    {
        Mesh->SetCollisionProfileName(TEXT("BlockAll"));
        Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Mesh->SetCollisionObjectType(ECC_WorldStatic);
    }
    else Mesh->SetCastShadow(false);
    RoomActors.Add(Actor);
    return Actor;
}
AStaticMeshActor* ABDAlphaAirportGameMode::Shape(const TCHAR* Name,const TCHAR* ShapeName,const FVector& P,const FVector& Size,const TCHAR* Material)
{
    auto* Actor=Box(Name,P,Size,Material);
    BDVisuals::Shape(Actor->GetStaticMeshComponent(),ShapeName);
    return Actor;
}
AActor* ABDAlphaAirportGameMode::Root(const TCHAR* Name,const FVector& P)
{
    AActor* Actor=GetWorld()->SpawnActor<AActor>(FromUnity(P),FRotator::ZeroRotator,Spawn());
    auto* Component=NewObject<USceneComponent>(Actor);
    Component->SetMobility(EComponentMobility::Movable);
    Actor->SetRootComponent(Component);
    Component->RegisterComponent();
    Actor->SetActorLocation(FromUnity(P));
    Identify(Actor,Name);
    RoomActors.Add(Actor);
    return Actor;
}
void ABDAlphaAirportGameMode::Floor(const TCHAR* Name,const FVector& P,const FVector2D& Size,const TCHAR* Material,bool bGrid)
{
    const int32 FirstGroundActor=RoomActors.Num();
    Box(Name,P-FVector(0,.2f,0),FVector(Size.X,.4f,Size.Y),Material,true);
    if (bGrid)
    {
        for (float X=-Size.X*.5f+1;X<Size.X*.5f;X+=2)
            Box(TEXT("Airport floor seam"),P+FVector(X,.008f,0),FVector(.018f,.014f,Size.Y),TEXT("AirportCream"));
        for (float Z=-Size.Y*.5f+1;Z<Size.Y*.5f;Z+=2)
            Box(TEXT("Airport floor seam"),P+FVector(0,.009f,Z),FVector(Size.X,.014f,.018f),TEXT("AirportCream"));
    }
    for (int32 I=FirstGroundActor;I<RoomActors.Num();++I) AirportGroundActors.Add(RoomActors[I]);
}
void ABDAlphaAirportGameMode::Wall(const TCHAR* Name,const FVector& P,const FVector& Size)
{
    MarkHardWall(Box(Name,P,Size,TEXT("Wall"),true));
    Box(TEXT("Airport wall cap"),P+FVector(0,Size.Y*.5f+.02f,0),FVector(Size.X+.07f,.12f,Size.Z+.07f),TEXT("Ink"));
}
AStaticMeshActor* ABDAlphaAirportGameMode::MarkHardWall(AStaticMeshActor* Actor)
{
    if (Actor) { Actor->Tags.Add(TEXT("AirportHardWall")); HardWalls.Add(Actor->GetStaticMeshComponent()); }
    return Actor;
}
bool ABDAlphaAirportGameMode::TraceHardWall(const FVector& Start,const FVector& End,FHitResult* Nearest) const
{
    bool bBlocked=false;
    float Distance=TNumericLimits<float>::Max();
    FCollisionQueryParams Q(SCENE_QUERY_STAT(AirportHardWall),false);
    for (UStaticMeshComponent* WallMesh:HardWalls)
    {
        if (!IsValid(WallMesh) || !WallMesh->IsCollisionEnabled()) continue;
        FHitResult Hit;
        if (WallMesh->LineTraceComponent(Hit,Start,End,Q) && Hit.Distance<Distance)
        { Distance=Hit.Distance; bBlocked=true; if (Nearest) *Nearest=Hit; }
    }
    return bBlocked;
}
bool ABDAlphaAirportGameMode::HasBlastLineOfSight(const FVector& From,AActor* Target,AActor* Bomb) const
{
    return Target && !TraceHardWall(From,Target->GetActorLocation());
}
AStaticMeshActor* ABDAlphaAirportGameMode::Line(const TCHAR* Name,const FVector& A,const FVector& B,float Width,const TCHAR* Material)
{
    auto* Actor=Box(Name,(A+B)*.5f,FVector(.01f),Material);
    PlaceLine(Actor,A,B,Width);
    return Actor;
}
void ABDAlphaAirportGameMode::PlaceLine(AStaticMeshActor* Actor,const FVector& A,const FVector& B,float Width)
{
    const FVector Start=FromUnity(A), End=FromUnity(B);
    Actor->SetActorLocationAndRotation((Start+End)*.5f,(End-Start).Rotation());
    Actor->SetActorScale3D(FVector(FMath::Max(.005f,(B-A).Size()),Width,Width));
}
TArray<TObjectPtr<AStaticMeshActor>> ABDAlphaAirportGameMode::Ring(const TCHAR* Name,const FVector& P,float Radius,const TCHAR* Material,int32 Segments)
{
    TArray<TObjectPtr<AStaticMeshActor>> Parts;
    for (int32 I=0;I<Segments;++I)
    {
        const float A=2*PI*I/Segments,B=2*PI*(I+1)/Segments;
        Parts.Add(Line(Name,P+FVector(FMath::Cos(A)*Radius,0,FMath::Sin(A)*Radius),
            P+FVector(FMath::Cos(B)*Radius,0,FMath::Sin(B)*Radius),.045f,Material));
    }
    return Parts;
}
UTextRenderComponent* ABDAlphaAirportGameMode::Label(const FString& Text,const FVector& P,float Size)
{
    auto* Actor=Root(TEXT("Airport marker"),P);
    auto* Label=NewObject<UTextRenderComponent>(Actor);
    Label->SetupAttachment(Actor->GetRootComponent());
    Label->SetText(FText::FromString(Text));
    Label->SetWorldSize(Size);
    Label->SetHorizontalAlignment(EHTA_Center);
    Label->SetVerticalAlignment(EVRTA_TextCenter);
    Label->SetTextRenderColor(FColor(237,244,215));
    Label->SetRelativeRotation(FRotator(65,90,0));
    Label->RegisterComponent();
    return Label;
}
AActor* ABDAlphaAirportGameMode::Glyph(const TCHAR* Kind,const FVector& P,float Size,const TCHAR* Mat,float Yaw)
{
    AActor* Icon=Root(Kind,P);
    auto Point=[&](float X,float Z) { return P+FVector(X,0,Z).RotateAngleAxis(Yaw,FVector(0,1,0))*Size; };
    auto Stroke=[&](float X,float Z,float X2,float Z2)
    { Line(Kind,Point(X,Z),Point(X2,Z2),.045f*Size,Mat)->AttachToActor(Icon,FAttachmentTransformRules::KeepWorldTransform); };
    auto Circle=[&](float X,float Z,float R,float Begin=0.f,float End=360.f)
    { for(int32 I=0;I<24;++I) { const float A=FMath::DegreesToRadians(FMath::Lerp(Begin,End,I/24.f)),B=FMath::DegreesToRadians(FMath::Lerp(Begin,End,(I+1)/24.f)); Stroke(X+FMath::Cos(A)*R,Z+FMath::Sin(A)*R,X+FMath::Cos(B)*R,Z+FMath::Sin(B)*R); } };
    const FString Type(Kind);
    if (Type==TEXT("Bomb")) { Circle(0,-.06f,.28f); Stroke(.12f,.19f,.18f,.34f); Stroke(.18f,.34f,.32f,.39f); Stroke(.32f,.39f,.4f,.35f); }
    else if (Type==TEXT("Agent")) { Circle(0,.25f,.12f); Stroke(0,.12f,0,-.15f); Stroke(-.25f,0,.25f,0); Stroke(0,-.15f,-.2f,-.4f); Stroke(0,-.15f,.2f,-.4f); }
    else if (Type==TEXT("Crate")) { Stroke(-.3f,-.3f,.3f,-.3f); Stroke(.3f,-.3f,.3f,.3f); Stroke(.3f,.3f,-.3f,.3f); Stroke(-.3f,.3f,-.3f,-.3f); Stroke(-.3f,-.3f,.3f,.3f); }
    else if (Type==TEXT("Power")) { Circle(0,0,.3f,130,410); Stroke(0,.1f,0,.42f); }
    else if (Type==TEXT("Lock")) { Circle(0,.13f,.19f,0,180); Stroke(-.19f,.13f,-.19f,-.08f); Stroke(.19f,.13f,.19f,-.08f); Stroke(-.3f,-.08f,.3f,-.08f); Stroke(.3f,-.08f,.3f,-.38f); Stroke(.3f,-.38f,-.3f,-.38f); Stroke(-.3f,-.38f,-.3f,-.08f); }
    else if (Type==TEXT("Check")) { Stroke(-.3f,0,-.07f,-.23f); Stroke(-.07f,-.23f,.36f,.28f); }
    else if (Type==TEXT("Smoke")) { Circle(-.18f,0,.22f); Circle(.12f,.16f,.26f); Circle(.32f,-.1f,.19f); }
    else if (Type==TEXT("Aim")) { Circle(0,0,.25f); Stroke(-.42f,0,-.15f,0); Stroke(.15f,0,.42f,0); Stroke(0,-.42f,0,-.15f); Stroke(0,.15f,0,.42f); }
    else if (Type==TEXT("MouseRight")) { Circle(0,0,.33f); Stroke(0,0,0,.3f); Stroke(-.3f,0,.3f,0); Stroke(.1f,.15f,.22f,.15f); }
    else if (Type==TEXT("Return")) { Circle(0,0,.3f,25,315); Stroke(.21f,-.21f,.04f,-.23f); Stroke(.21f,-.21f,.21f,-.04f); }
    else if (Type==TEXT("Shuttle")) { Stroke(-.4f,-.22f,.4f,-.22f); Stroke(-.4f,-.22f,-.4f,.28f); Stroke(-.4f,.28f,.4f,.28f); Stroke(.4f,.28f,.4f,-.22f); Circle(-.23f,-.28f,.08f); Circle(.23f,-.28f,.08f); }
    else { Stroke(-.35f,0,.35f,0); Stroke(.35f,0,.1f,.22f); Stroke(.35f,0,.1f,-.22f); }
    return Icon;
}
void ABDAlphaAirportGameMode::Belt(const FVector& A,const FVector& B,const TCHAR* Material,float Width)
{
    const FVector D=B-A;
    const float Yaw=FMath::RadiansToDegrees(FMath::Atan2(D.X,D.Z));
    if (B.X>9)
        Box(TEXT("Cargo dock conveyor deck"),(A+B)*.5f+FVector(0,.035f,0),FVector(Width,.07f,D.Size()+.3f),TEXT("AirportTeal"),true,Yaw);
    Box(TEXT("Conveyor surface"),(A+B)*.5f+FVector(0,B.X>9 ? .075f : .035f,0),FVector(Width,.01f,D.Size()+.3f),TEXT("AirportTeal"),false,Yaw);
    const FVector Forward=D.GetSafeNormal(),Side=FVector::CrossProduct(FVector(0,1,0),Forward);
    for (float T=.4f;T<D.Size();T+=1.2f)
    {
        const FVector Tip=A+Forward*T+FVector(0,B.X>9 ? .1f : .06f,0);
        for (int32 Sign : {-1,1}) Line(TEXT("Conveyor direction"),Tip,Tip-Forward*.38f+Side*(Sign*.36f),.07f,Material);
    }
}

void ABDAlphaAirportGameMode::RemoveMapGameplay()
{
    TArray<AActor*> Remove;
    for (TActorIterator<AActor> It(GetWorld());It;++It)
        if (It->IsA<ABDCharacter>() || It->IsA<ABDBomb>() || It->IsA<ABDCrate>() || It->IsA<ABDBarrier>()
            || It->IsA<ABDPressurePlate>() || It->IsA<ABDGoal>() || It->IsA<AStaticMeshActor>() || It->IsA<APlayerStart>()) Remove.Add(*It);
    for (AActor* Actor:Remove) Actor->Destroy();
    Crate=nullptr; Goal=nullptr; Gate=nullptr; ActiveBomb=nullptr;
}
void ABDAlphaAirportGameMode::BeginPlay()
{
    Super::BeginPlay();
    RemoveMapGameplay();
    BDAlphaLook::ConfigurePlaygroundLighting(GetWorld());
    // One connected airport interior spans the monitor room and the engine bay.
    auto* Backdrop=Box(TEXT("Airport distant teal backdrop"),FVector(-2,-7,3),FVector(150,.04f,120),TEXT("Backdrop"));
    BDVisuals::Tint(Backdrop->GetStaticMeshComponent(),BDAlphaLook::Color(TEXT("Backdrop")),true);
    BuildSecurity(); BuildLoading(); BuildActors(); BuildWindVisuals();
    UpdateFocusSections();
    TryPossessPlayer();
#if !UE_BUILD_SHIPPING
    // Exercise the normal exposure timer and player recovery in the packaged game.
    int32 CameraCheck=-1;
    if (FParse::Value(FCommandLine::Get(),TEXT("BDAirportCameraCheck="),CameraCheck))
    {
        FTimerHandle CameraCheckHandle;
        GetWorldTimerManager().SetTimer(CameraCheckHandle,FTimerDelegate::CreateWeakLambda(this,
            [this,CameraCheck,Age=0.f,Seen=false]() mutable
        {
            Age+=.05f;
            if (Age<=.5f)
            {
                if (bCameraDetecting || bCameraSecondaryDetecting || AirportPlayer->IsRecovering())
                {
                    UE_LOG(LogTemp,Error,TEXT("CAMERA_CHECK FAIL safe spawn detected"));
                    FPlatformMisc::RequestExitWithStatus(false,1);
                }
                return;
            }
            Seen |= CameraCheck==0 ? bCameraDetecting : bCameraSecondaryDetecting;
            if (AirportPlayer->IsRecovering())
            {
                UE_LOG(LogTemp,Display,TEXT("CAMERA_CHECK %s camera=%d safeSpawn=1 detected=%d recovery=1"),
                    Seen ? TEXT("PASS") : TEXT("FAIL"),CameraCheck,Seen);
                FPlatformMisc::RequestExitWithStatus(false,Seen ? 0 : 1);
                return;
            }
            FVector Target=(CameraCheck==0 ? CameraPosition+CameraDirection*3.f : CameraPositionSecondary+CameraDirectionSecondary*3.f);
            Target.Y=.95f;
            AirportPlayer->SetActorLocation(FromUnity(Target),false,nullptr,ETeleportType::TeleportPhysics);
            AirportPlayer->GetCharacterMovement()->StopMovementImmediately();
            if (Age>3.f)
            {
                UE_LOG(LogTemp,Error,TEXT("CAMERA_CHECK FAIL camera=%d detected=%d exposure=%.2f/%.2f"),
                    CameraCheck,Seen,CameraExposure,CameraExposureSecondary);
                FPlatformMisc::RequestExitWithStatus(false,1);
            }
        }),.05f,true);
    }
    // Opt-in packaged physics regression; deliberately does not use the scripted F8 tour.
    if (FParse::Param(FCommandLine::Get(),TEXT("BDAirportRampCheck")))
    {
        float Offset=.6f;
        FParse::Value(FCommandLine::Get(),TEXT("BDAirportRampOffset="),Offset);
        bCargoAccepted=bArrived=bHasShutdown=bHasStartedB=true;
        bEngineA=false; bEngineB=true; BInterruptedUntil=-100.f;
        AirportPlayer->SetActorLocation(FromUnity(FVector(RampX+4,.95f,0)));
        ResetCrate(DeflectorCart,FVector(RampX,.6f,EngineB.Z));
        bool Continuous=true;
        for (float X=RampX+.3f;X<EngineB.X;X+=.25f)
            Continuous &= !WindBAt(FromUnity(FVector(X,.7f,EngineB.Z))).IsNearlyZero();
        UE_LOG(LogTemp,Display,TEXT("AIRPORT_CHECK horizontalContinuity=%d offset=%.2f"),Continuous,Offset);
        if (!Continuous) { FPlatformMisc::RequestExitWithStatus(false,1); return; }
        ResetCrate(Crate,FVector(RampX+Offset,.64f,-1.2f));
        Crate->SetActorRotation(FRotator(0,25,0),ETeleportType::TeleportPhysics);
        UpdateFocusSections();
        FTimerHandle CheckHandle;
        GetWorldTimerManager().SetTimer(CheckHandle,FTimerDelegate::CreateWeakLambda(this,[this,Age=0.f,Reached=false]() mutable
        {
            Age+=.1f;
            const FVector C=ToUnity(Crate->GetActorLocation());
            if (!Reached && C.Z>PlaneZ-1.3f && C.Y>HoldHeight+.45f)
            {
                UE_LOG(LogTemp,Display,TEXT("AIRPORT_CHECK reached deck in %.1fs at %s"),Age,*C.ToString());
                Reached=true;
            }
            else if (Age>=15.f)
            {
                UE_LOG(LogTemp,Error,TEXT("AIRPORT_CHECK FAIL crate stalled at %s"),*C.ToString());
                FPlatformMisc::RequestExitWithStatus(false,1);
            }
        }),.1f,true);
    }
#endif
}
bool ABDAlphaAirportGameMode::TryPossessPlayer()
{
    auto* PC=Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(this,0));
    if (!PC || !AirportPlayer) return false;
    if (PC->GetPawn()!=AirportPlayer) PC->Possess(AirportPlayer);
    PC->ResetBombInput();
    PC->SetPlaygroundView(FromUnity(CameraCenter),CameraHalfHeight*200.f,CameraHalfHeight*200.f);
    AirportPlayer->FacePoint(FromUnity(FVector(-15,.95f,0)));
    bReady=true;
    return true;
}
bool ABDAlphaAirportGameMode::CanRun() const
{
    if (!bReady || bCompleted || UGameplayStatics::IsGamePaused(this)) return false;
    if (const auto* Session=GetGameInstance<UBDAlphaSession>()) return Session->GetScreen()==EBDAlphaScreen::Playing;
    return true;
}
void ABDAlphaAirportGameMode::ToggleAirportDemo()
{
    if (!bReady || bCompleted || UGameplayStatics::IsGamePaused(this)) return;
    if (const auto* Session=GetGameInstance<UBDAlphaSession>())
        if (Session->GetScreen()!=EBDAlphaScreen::Playing) return;
    if (bAirportDemoActive)
    {
        bAirportDemoActive=false; UpdateFocusSections(); return;
    }
    if (auto* Session=GetGameInstance<UBDAlphaSession>()) Session->MarkPractice();
    bAirportDemoActive=true; AirportDemoStage=0; AirportDemoElapsed=0.f; AirportCameraStage=0;
    bCargoAccepted=bArrived=bHasShutdown=bHasStartedB=bHasGuidedCargo=false;
    bEngineA=true; bEngineB=false; AInterruptedUntil=BInterruptedUntil=-100.f;
    WindPinnedTime=0.f; CheckpointStage=0;
    PlayerCheckpoint=FromUnity(PlayerStart); CargoCheckpoint=FromUnity(CargoStart);
    AirportPlayer->SetActorLocation(FromUnity(PlayerStart),false,nullptr,ETeleportType::TeleportPhysics);
    AirportPlayer->GetCharacterMovement()->StopMovementImmediately();
    AirportPlayer->SetRespawnCheckpoint(PlayerCheckpoint+FVector(0,0,90.f*(GetPhysicsSettings().PlayerSize-1.f)));
    ResetCrate(Crate,CargoStart);
    ResetCrate(DeflectorCart,FVector(RampX,.6f,-5.55f));
    UpdateFocusSections();
}

void ABDAlphaAirportGameMode::UpdateAirportDemo(float DeltaSeconds)
{
    static constexpr float StageDurations[]={3.8f,4.7f,3.6f,4.2f,3.8f};
    if (!bAirportDemoActive || AirportDemoStage<0 || AirportDemoStage>=5) return;
    AirportDemoElapsed+=DeltaSeconds;
    const float Alpha=FMath::Clamp(AirportDemoElapsed/StageDurations[AirportDemoStage],0.f,1.f);
    auto MovePlayer=[&](const FVector& A,const FVector& B)
    {
        AirportPlayer->SetActorLocation(FromUnity(FMath::Lerp(A,B,Alpha)),false,nullptr,ETeleportType::TeleportPhysics);
        AirportPlayer->GetCharacterMovement()->StopMovementImmediately();
    };
    auto MoveCrate=[&](ABDCrate* Body,const FVector& A,const FVector& B)
    {
        if (!Body) return;
        Body->SetActorLocation(FromUnity(FMath::Lerp(A,B,Alpha)),false,nullptr,ETeleportType::TeleportPhysics);
        Body->Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector);
        Body->Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    };
    switch (AirportDemoStage)
    {
    case 0:
        MovePlayer(PlayerStart,FVector(-12.2f,.95f,0));
        MoveCrate(Crate,CargoStart,FVector(-11.8f,.64f,0));
        if (Alpha>=1.f) bCargoAccepted=true;
        break;
    case 1:
        MovePlayer(FVector(-12.2f,.95f,0),FVector(ControlA.X,.95f,ControlA.Z-.35f));
        MoveCrate(Crate,FVector(-11.8f,.64f,0),FVector(1.2f,.64f,0));
        if (AirportDemoElapsed<=DeltaSeconds)
        { AInterruptedUntil=Now()+2.8f; AGapCenter=FVector(WindX,.65f,3.4f); PulseATime=Now(); }
        if (Alpha>=.78f) { bEngineA=false; bHasShutdown=true; }
        if (Alpha>=1.f) bArrived=true;
        break;
    case 2:
        bHasShutdown=true; bEngineA=false; bArrived=true;
        MovePlayer(FVector(ControlA.X,.95f,ControlA.Z-.35f),FVector(ControlB.X-1.5f,.95f,ControlB.Z));
        MoveCrate(Crate,FVector(1.2f,.64f,0),FVector(RampX+2.f,.64f,-4.2f));
        break;
    case 3:
        bHasShutdown=true; bEngineA=false; bArrived=true; bHasStartedB=true; bEngineB=true;
        MovePlayer(FVector(ControlB.X-1.5f,.95f,ControlB.Z),FVector(RampX+1.8f,.95f,-4.3f));
        MoveCrate(Crate,FVector(RampX+2.f,.64f,-4.2f),FVector(RampX,.64f,-1.6f));
        MoveCrate(DeflectorCart,FVector(RampX,.6f,-5.55f),FVector(RampX,.6f,EngineB.Z));
        if (AirportDemoElapsed<=DeltaSeconds)
        { BInterruptedUntil=Now()+.9f; BGapCenter=FVector(RampX,.65f,-4.8f); PulseBTime=Now(); }
        if (Alpha>=1.f) bHasGuidedCargo=true;
        break;
    case 4:
        bHasShutdown=true; bEngineA=false; bArrived=true; bHasStartedB=true; bEngineB=true; bHasGuidedCargo=true;
        MovePlayer(FVector(RampX+1.8f,.95f,-4.3f),FVector(PlaneX,.95f,PlaneZ-2.1f));
        MoveCrate(Crate,FVector(RampX,.64f,-1.6f),FVector(PlaneX,HoldHeight+.62f,PlaneZ));
        if (Alpha>=1.f)
        {
            bEngineB=false;
            Crate->Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector);
            Crate->Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
            AirportDemoStage=4; AirportCameraStage=4; bAirportDemoActive=false; return;
        }
        break;
    }
    if (AirportDemoElapsed>=StageDurations[AirportDemoStage])
    { AirportDemoElapsed=0.f; if (AirportDemoStage<4) ++AirportDemoStage; }
}
void ABDAlphaAirportGameMode::BuildSecurity()
{
    const int32 FirstSectionActor=RoomActors.Num();
    Floor(TEXT("Monitor room floor"),FVector(-22,0,0),FVector2D(16,8.4f),TEXT("AirportTeal"),false);
    Wall(TEXT("Monitor west wall"),FVector(-30,1,0),FVector(.5f,2,8.4f));
    Wall(TEXT("Monitor north wall"),FVector(-22,1,4.2f),FVector(16,2,.5f));
    Wall(TEXT("Monitor south wall"),FVector(-22,1,-4.2f),FVector(16,2,.5f));
    Wall(TEXT("Monitor exit wall north"),FVector(-14,1,3.f),FVector(.5f,2,2.4f));
    Wall(TEXT("Monitor exit wall south"),FVector(-14,1,-3.f),FVector(.5f,2,2.4f));
    Box(TEXT("Monitor threshold"),FVector(-13.7f,.02f,0),FVector(.9f,.04f,2.7f),TEXT("GoalOutline"));
    Label(TEXT("WAIT FOR THE SWEEP"),FVector(-22,1.9f,3.8f),28);
    Glyph(TEXT("Arrow"),FVector(-14.8f,.12f,0),.85f,TEXT("Light"));

    CameraPosition=FVector(-23.4f,1.35f,3.3f);
    CameraPositionSecondary=FVector(-17.1f,1.35f,-3.3f);
    Wall(TEXT("Camera A wall mount"),FVector(-23.4f,.65f,3.7f),FVector(1.1f,1.3f,1.f));
    Wall(TEXT("Camera B wall mount"),FVector(-17.1f,.65f,-3.7f),FVector(1.1f,1.3f,1.f));
    CameraDirection=FVector(1,0,0);
    CameraDirectionSecondary=FVector(-1,0,0);
    CameraPivot=Root(TEXT("Security camera head A"),CameraPosition);
    auto* CameraHousing=Box(TEXT("Security camera A housing"),CameraPosition+FVector(0,.16f,0),FVector(.9f,.45f,.55f),TEXT("AirportCream"));
    CameraHousing->AttachToActor(CameraPivot,FAttachmentTransformRules::KeepWorldTransform);
    auto* CameraLens=Shape(TEXT("Security camera A lens"),TEXT("Sphere"),CameraPosition+FVector(.48f,.12f,0),FVector(.2f),TEXT("Ink"));
    CameraLens->AttachToActor(CameraPivot,FAttachmentTransformRules::KeepWorldTransform);
    CameraLamp=Shape(TEXT("Camera A status lamp"),TEXT("Sphere"),CameraPosition+FVector(0,.48f,0),FVector(.16f),TEXT("Plate"))->GetStaticMeshComponent();
    CameraLamp->GetOwner()->AttachToActor(CameraPivot,FAttachmentTransformRules::KeepWorldTransform);
    CameraPivotSecondary=Root(TEXT("Security camera head B"),CameraPositionSecondary);
    auto* CameraHousingB=Box(TEXT("Security camera B housing"),CameraPositionSecondary+FVector(0,.16f,0),FVector(.9f,.45f,.55f),TEXT("AirportCream"));
    CameraHousingB->AttachToActor(CameraPivotSecondary,FAttachmentTransformRules::KeepWorldTransform);
    auto* CameraLensB=Shape(TEXT("Security camera B lens"),TEXT("Sphere"),CameraPositionSecondary+FVector(.48f,.12f,0),FVector(.2f),TEXT("Ink"));
    CameraLensB->AttachToActor(CameraPivotSecondary,FAttachmentTransformRules::KeepWorldTransform);
    CameraLampSecondary=Shape(TEXT("Camera B status lamp"),TEXT("Sphere"),CameraPositionSecondary+FVector(0,.48f,0),FVector(.16f),TEXT("Plate"))->GetStaticMeshComponent();
    CameraLampSecondary->GetOwner()->AttachToActor(CameraPivotSecondary,FAttachmentTransformRules::KeepWorldTransform);
    for (int32 I=0;I<16;++I) CameraBeams.Add(Line(TEXT("Camera sector ray"),CameraPosition,CameraPosition+CameraDirection*6.2f,.035f,TEXT("Plate")));
    for (int32 I=FirstSectionActor;I<RoomActors.Num();++I)
    {
        if (IsValid(RoomActors[I])) MonitorSectionActors.Add(RoomActors[I]);
    }
}

void ABDAlphaAirportGameMode::BuildDock()
{
    const int32 FirstSectionActor=RoomActors.Num();
    Floor(TEXT("Agent dock access"),FVector(8,0,-5),FVector2D(7,3),TEXT("AirportBlue"),false);
    Floor(TEXT("Agent blast-jump dock"),FVector(9,0,-1.325f),FVector2D(3,4.35f),TEXT("AirportBlue"),false);
    Floor(TEXT("Cargo receiving island"),FVector(12.8f,0,0),FVector2D(3,3),TEXT("AirportTeal"));
    CargoAgentGate=Box(TEXT("Cargo only lane / player barrier"),FVector(12.6f,2.7f,0),FVector(3.7f,10.4f,4.2f),TEXT("Ink"),true);
    auto* Restriction=CargoAgentGate->GetStaticMeshComponent();
    Restriction->SetVisibility(false);
    Restriction->SetCollisionResponseToAllChannels(ECR_Ignore);
    Restriction->SetCollisionResponseToChannel(ECC_Pawn,ECR_Block);
    for (int32 S:{-1,1}) Box(TEXT("Cargo lane warning post"),FVector(10.75f,.5f,S*1.05f),FVector(.14f,1,.14f),TEXT("Plate"));
    Line(TEXT("Cargo only warning rail"),FVector(10.75f,.45f,-1.05f),FVector(10.75f,.45f,1.05f),.07f,TEXT("Plate"));
    Floor(TEXT("Bomb landing chute"),FVector(11.05f,0,0),FVector2D(1.5f,1.8f),TEXT("AirportBlue"),false);
    MarkHardWall(Box(TEXT("Bomb catcher canopy"),FVector(11.6f,1.84f,0),FVector(.3f,.55f,1),TEXT("AirportCream"),true));
    Box(TEXT("Bomb landing backstop"),FVector(10.5f,.18f,0),FVector(.15f,.36f,1),TEXT("AirportTeal"),true);
    Box(TEXT("Blast jump takeoff"),FVector(9.8f,.075f,-1.2f),FVector(.85f,.04f,1.1f),TEXT("Plate"));
    Ring(TEXT("Shuttle boarding cue"),FVector(9.8f,.10f,-1.2f),.78f,TEXT("GoalOutline"),28);
    Ring(TEXT("Blast jump takeoff ring"),FVector(9,.06f,-2.5f),.6f,TEXT("Plate"));
    Label(TEXT("RMB"),FVector(8.8f,.12f,-3.3f),26);
    Glyph(TEXT("Agent"),FVector(10.5f,.17f,1.65f),.75f,TEXT("Indicator"));
    Line(TEXT("No walking slash"),FVector(10.12f,.19f,1.28f),FVector(10.88f,.19f,2.02f),.06f,TEXT("Indicator"));
    Glyph(TEXT("Bomb"),FVector(11,.12f,.7f),.45f);
    Glyph(TEXT("Crate"),FVector(12.8f,.15f,1),.65f);
    Glyph(TEXT("Agent"),FVector(9,.13f,-4.5f));
    Glyph(TEXT("Aim"),FVector(8.1f,.14f,-2.5f),.55f);
    Glyph(TEXT("Arrow"),FVector(7.5f,.14f,-2.5f),.55f,TEXT("Light"),180);
    Glyph(TEXT("MouseRight"),FVector(9.15f,.14f,-2.5f),.65f);
    // The shuttle stops at x=28.5. Keep its exit pad level with the deck and
    // overlap both the shuttle footprint and loading apron so the courier has
    // a continuous, clearly visible route into the third bay.
    Floor(TEXT("Arrival agent dock"),FVector(31.1f,0,0),FVector2D(5.2f,4.4f),TEXT("AirportBlue"),false);

    Shuttle=Root(TEXT("Cargo shuttle"),CarStart);
    auto Part=[&](const TCHAR* Name,const FVector& P,const FVector& Size,const TCHAR* Mat,bool Solid=false)
    {
        auto* Actor=Box(Name,CarStart+P,Size,Mat,Solid);
        Actor->AttachToActor(Shuttle,FAttachmentTransformRules::KeepWorldTransform);
        return Actor;
    };
    Part(TEXT("Shuttle deck"),FVector(0,-.16f,0),FVector(4.4f,.32f,3.6f),TEXT("AirportCream"),true);
    Part(TEXT("Shuttle cargo bay"),FVector(.45f,.012f,.3f),FVector(1.8f,.02f,1.7f),TEXT("Plate"));
    for (int32 S:{-1,1}) Part(TEXT("Shuttle mint safety edge"),FVector(0,.19f,S*1.84f),FVector(4.25f,.08f,.055f),TEXT("GoalOutline"));
    Part(TEXT("Shuttle player foothold"),FVector(-1.25f,.02f,-.4f),FVector(1.25f,.025f,2),TEXT("AirportBlue"));
    for (int32 S:{-1,1})
    {
        Part(TEXT("Shuttle side rail"),FVector(0,.3f,S*1.75f),FVector(4.4f,.6f,.13f),TEXT("AirportTeal"),true);
        for (int32 E:{-1,1})
        {
            auto* Wheel=Shape(TEXT("Shuttle wheel"),TEXT("Sphere"),CarStart+FVector(E*1.4f,-.35f,S*1.65f),FVector(.55f,.55f,.3f),TEXT("Ink"));
            Wheel->AttachToActor(Shuttle,FAttachmentTransformRules::KeepWorldTransform);
        }
    }
    ShuttleEndGate=Part(TEXT("Shuttle end gate"),FVector(2.15f,.38f,0),FVector(.15f,.76f,3.6f),TEXT("Plate"),true);
    auto* Departure=Shape(TEXT("Shuttle departure lamp"),TEXT("Sphere"),CarStart+FVector(0,.4f,1.5f),FVector(.25f),TEXT("GoalOutline"));
    Departure->AttachToActor(Shuttle,FAttachmentTransformRules::KeepWorldTransform);
    ShuttleLamp=Departure->GetStaticMeshComponent();
    for (float X=15;X<30;X+=2.4f) Box(TEXT("Apron lane dash"),FVector(X,-1.1f,0),FVector(1,.025f,.1f),TEXT("AirportCream"));
    Box(TEXT("Airport pit backdrop"),FVector(22,-3,0),FVector(29,.3f,16),TEXT("AirportTeal"));
    Glyph(TEXT("Shuttle"),FVector(22,.14f,5),1.6f);
    for (int32 I=FirstSectionActor;I<RoomActors.Num();++I) DockSectionActors.Add(RoomActors[I]);
}

AActor* ABDAlphaAirportGameMode::Engine(const TCHAR* Name,const FVector& Outlet,const FVector& Direction)
{
    const FVector Side=FVector::CrossProduct(FVector(0,1,0),Direction).GetSafeNormal();
    // Same five-ring, 48-slice closed hollow nacelle as AirportLoading.BuildEngine.
    constexpr int32 Slices=48;
    const float Radii[]={1.04f,1.32f,1.10f,.79f,.79f};
    const float Depths[]={0,-1.5f,-3.3f,-3.3f,0};
    TArray<FVector> Vertices; TArray<int32> Triangles;
    for (int32 Row=0;Row<5;++Row) for (int32 I=0;I<Slices;++I)
    {
        const float Angle=I*2*PI/Slices;
        Vertices.Add(FromUnity(Side*(FMath::Cos(Angle)*Radii[Row])+FVector(0,FMath::Sin(Angle)*Radii[Row],0)+Direction*Depths[Row]));
    }
    for (int32 Row=0;Row<5;++Row) for (int32 I=0;I<Slices;++I)
    {
        const int32 Next=(I+1)%Slices,NextRow=(Row+1)%5;
        const int32 A=Row*Slices+I,B=Row*Slices+Next,C=NextRow*Slices+I,D=NextRow*Slices+Next;
        Triangles.Append({A,C,B,B,C,D});
    }
    auto* Shell=Box(TEXT("Hollow aircraft engine nacelle"),Outlet,FVector(1),TEXT("Light"));
    Shell->GetStaticMeshComponent()->SetStaticMesh(BDAirportMesh::Build(Shell,Vertices,Triangles));
    BDVisuals::Tint(Shell->GetStaticMeshComponent(),FLinearColor(.48f,.54f,.59f));
    auto* Disk=Shape(TEXT("Dark recessed turbine inlet"),TEXT("Cylinder"),Outlet-Direction*.13f,FVector(1.53f,.16f,1.53f),TEXT("AirportGrey"));
    Disk->SetActorScale3D(FVector(1.53f,1.53f,.16f));
    Disk->SetActorRotation(FQuat::FindBetweenNormals(FVector::UpVector,FromUnity(Direction).GetSafeNormal()));
    Box(TEXT("Engine mounting pylon"),Outlet+FVector(0,1.05f,0)-Direction*1.7f,FVector(.32f,.95f,1.2f),TEXT("AirportCream"),false,Direction.X<-.5f ? 90.f : 0.f);
    AActor* Rotor=Root(Name,Outlet-Direction*.03f);
    for (int32 I=0;I<16;++I)
    {
        const float A=I*2*PI/16;
        const FVector Radial=Side*FMath::Cos(A)+FVector(0,FMath::Sin(A),0);
        auto* Blade=Line(TEXT("Turbine rotating blade"),Outlet+Radial*.19f,Outlet+Radial*.72f+Direction*.08f,.11f,TEXT("AirportCream"));
        Blade->AttachToActor(Rotor,FAttachmentTransformRules::KeepWorldTransform);
    }
    auto* Spinner=Shape(TEXT("Turbine spinner"),TEXT("Sphere"),Outlet,FVector(.43f),TEXT("AirportTeal"));
    Spinner->AttachToActor(Rotor,FAttachmentTransformRules::KeepWorldTransform);
    return Rotor;
}

void ABDAlphaAirportGameMode::BuildLoading()
{
    const int32 ShellFirst=RoomActors.Num();
    Box(TEXT("Continuous airport floor"),FVector(-1.75f,-.22f,0),FVector(25.5f,.44f,16.4f),TEXT("AirportTeal"),true);
    Wall(TEXT("Engine hall south wall"),FVector(-1.75f,.675f,-8.2f),FVector(25.5f,1.35f,.3f));
    Wall(TEXT("Engine hall north wall"),FVector(-1.75f,.675f,8.2f),FVector(25.5f,1.35f,.3f));
    Wall(TEXT("Engine hall east wall"),FVector(11.f,.675f,0),FVector(.3f,1.35f,16.4f));
    const int32 ShellEnd=RoomActors.Num();
    for (int32 I=ShellFirst;I<ShellEnd;++I) LoadingShellActors.Add(RoomActors[I]);

    const int32 AFirst=RoomActors.Num();
    Shape(TEXT("Engine A exhaust"),TEXT("Cylinder"),EngineA,FVector(1.55f,.72f,1.55f),TEXT("AirportCream"));
    Label(TEXT("ENGINE A"),EngineA+FVector(0,1.8f,0),42);
    RotorA=Engine(TEXT("Engine A turbine"),EngineA,FVector(0,0,-1));
    Box(TEXT("Turbine A control"),ControlA,FVector(.55f,1.3f,.75f),TEXT("Wall"),true);
    Ring(TEXT("Console A interaction halo"),ControlA+FVector(0,.04f,0),.82f,TEXT("GoalOutline"),28);
    ConsoleALamp=Box(TEXT("Turbine A screen"),ControlA+FVector(0,.7f,0),FVector(.5f,.1f,.58f),TEXT("GoalOutline"))->GetStaticMeshComponent();
    ConsoleAHint=Label(TEXT(""),ControlA+FVector(.1f,1.05f,-.85f),40);
    Label(TEXT("A"),ControlA+FVector(0,.9f,0),38);
    Line(TEXT("A engine cable"),ControlA+FVector(0,.04f,0),EngineA+FVector(0,.16f,0),.055f,TEXT("GoalOutline"));
    WindACountdown=Label(TEXT(""),FVector(WindX,2,4.6f),35);
    const int32 AActorEnd=RoomActors.Num();

    const int32 BFirst=RoomActors.Num();
    Box(TEXT("Turbine B control"),ControlB,FVector(.72f,1.5f,.7f),TEXT("Wall"),true);
    Ring(TEXT("Console B interaction halo"),ControlB+FVector(0,.04f,0),.86f,TEXT("GoalOutline"),28);
    ConsoleBLamp=Box(TEXT("Turbine B screen"),ControlB+FVector(0,.82f,0),FVector(.54f,.1f,.54f),TEXT("GoalOutline"))->GetStaticMeshComponent();
    ConsoleBHint=Label(TEXT(""),ControlB+FVector(0,1,-.82f),38);
    Label(TEXT("B"),ControlB+FVector(0,1.02f,0),36);
    BLockSymbol.Add(Glyph(TEXT("Lock"),ControlB+FVector(0,.9f,0),.36f));
    BPowerSymbol.Add(Glyph(TEXT("Power"),ControlB+FVector(0,.9f,0),.36f,TEXT("Ink")));
    Line(TEXT("B switch cable"),ControlB+FVector(0,.08f,0),EngineB+FVector(0,.08f,0),.055f,TEXT("GoalOutline"));
    const int32 BControlEnd=RoomActors.Num();
    WindBCountdown=Label(TEXT(""),EngineB+FVector(-1.7f,1.8f,.9f),32);

    auto* BodyB=Box(TEXT("Turbine B solid casing"),EngineB+FVector(1.75f,0,0),FVector(3.3f,2.f,2.15f),TEXT("AirportCream"),true);
    MarkHardWall(BodyB); BodyB->GetStaticMeshComponent()->SetVisibility(false);
    BodyB->GetStaticMeshComponent()->SetCollisionResponseToChannel(ECC_Pawn,ECR_Ignore);
    RotorB=Engine(TEXT("Engine B turbine"),EngineB,FVector(-1,0,0));
    Label(TEXT("B ENGINE"),EngineB+FVector(0,1.85f,1.3f),42);
    const int32 BEnd=RoomActors.Num();

    const int32 CartFirst=RoomActors.Num();
    for (int32 Side:{-1,1})
        Box(TEXT("Deflector rail"),FVector(RampX+Side*.88f,.22f,-4.51f),FVector(.14f,.42f,3.58f),TEXT("AirportPale"),true);
    Box(TEXT("Deflector rail upper stop"),FVector(RampX,.22f,-2.72f),FVector(1.9f,.42f,.14f),TEXT("AirportGrey"),true);
    Box(TEXT("Deflector rail lower stop"),FVector(RampX,.22f,-6.3f),FVector(1.9f,.42f,.14f),TEXT("AirportGrey"),true);
    Ring(TEXT("Deflector upper target"),FVector(RampX,.07f,EngineB.Z),.72f,TEXT("GoalOutline"),32);
    Line(TEXT("Deflector travel arrow"),FVector(RampX,.12f,-5.9f),FVector(RampX,.12f,-4.0f),.10f,TEXT("GoalOutline"));
    Glyph(TEXT("Bomb"),FVector(RampX,.15f,-6.95f),.62f);
    const int32 CartEnd=RoomActors.Num();

    const int32 DeliveryFirst=RoomActors.Num();
    // Keep the ramp straight in screen space and connect it to a broad, level approach pad.
    const float RampLaneX=RampX;
    const FVector RampLow(RampLaneX,0.f,.65f);
    const FVector RampHigh(RampLaneX,HoldHeight+.05f,PlaneZ-1.7f);
    const FVector RampDelta=RampHigh-RampLow;
    const float RampLength=RampDelta.Size();
    const FVector PlanarDelta(RampDelta.X,0,RampDelta.Z);
    const FVector RampSide(-PlanarDelta.Z,0,PlanarDelta.X);
    const FVector RampSideNormal=RampSide.GetSafeNormal();
    const FVector RampWorldAxis=FromUnity(RampDelta).GetSafeNormal();
    const FVector RampWorldWidth=FromUnity(RampSideNormal).GetSafeNormal();
    // A non-colliding color inset over the continuous floor: no step and no coplanar flicker.
    Box(TEXT("Wide level blue staging pad"),FVector(RampLaneX,.008f,-.98f),FVector(5.8f,.012f,3.3f),TEXT("AirportBlue"));
    // Convex wedge with a zero-height toe; a tilted box would leave a vertical lip.
    const float HalfWidth=1.7f;
    TArray<FVector> V;
    for (float Y:{-.18f,0.f}) for (float Z:{RampLow.Z,RampHigh.Z}) for (float X:{RampX-HalfWidth,RampX+HalfWidth})
        V.Add(FromUnity(FVector(X,Y<0 ? Y : (Z==RampLow.Z ? 0.f : RampHigh.Y),Z)));
    const TArray<int32> T={0,1,2,1,3,2,4,6,5,5,6,7,0,4,1,1,4,5,2,3,6,3,7,6,0,2,4,2,6,4,1,5,3,3,5,7};
    auto* RampSurface=Box(TEXT("Flush convex loading ramp"),FVector::ZeroVector,FVector(1),TEXT("AirportGrey"),true);
    RampSurface->GetStaticMeshComponent()->SetStaticMesh(BDAirportMesh::Build(RampSurface,V,T,true));
    const FRotator RampRotation=FRotationMatrix::MakeFromXY(RampWorldAxis,RampWorldWidth).Rotator();
    for (int32 Side:{-1,1})
    {
        const FVector Offset=RampSideNormal*(Side*1.8f)+FVector(0,.45f,0);
        auto* Guard=Box(TEXT("Raised ramp crate guard"),(RampLow+RampHigh)*.5f+Offset,
            FVector(RampLength,.78f,.16f),TEXT("AirportPale"),true);
        Guard->SetActorRotation(RampRotation);
        Line(TEXT("Mint ramp guard edge"),RampLow+Offset+FVector(0,.38f,0),RampHigh+Offset+FVector(0,.38f,0),.055f,TEXT("GoalOutline"));
    }
    for (int32 I=1;I<7;++I)
    {
        const FVector P=FMath::Lerp(RampLow,RampHigh,I/7.f)+FVector(0,.10f,0);
        Line(TEXT("Ramp grip strip"),P-RampSideNormal*.88f,P+RampSideNormal*.88f,.045f,TEXT("AirportPale"));
    }

    // A single clean receiving bay, with a low plinth, mint landing inset and a marked hatch.
    Box(TEXT("Delivery platform plinth"),FVector(PlaneX,HoldHeight-.20f,PlaneZ),FVector(7.1f,.4f,3.4f),TEXT("AirportGrey"),true);
    Box(TEXT("Delivery platform deck"),FVector(PlaneX,HoldHeight+.025f,PlaneZ),FVector(6.8f,.05f,3.4f),TEXT("AirportCream"),true);
    Box(TEXT("Cargo landing inset"),FVector(PlaneX,HoldHeight+.055f,PlaneZ),FVector(4.45f,.035f,2.25f),TEXT("AirportBlue"));
    Box(TEXT("Cargo landing target"),FVector(PlaneX,HoldHeight+.078f,PlaneZ),FVector(3.25f,.025f,1.52f),TEXT("Goal"));
    const float DeckY=HoldHeight+.11f;
    const FVector BayCorners[]={FVector(PlaneX-3.16f,DeckY,PlaneZ-1.34f),FVector(PlaneX+3.16f,DeckY,PlaneZ-1.34f),
        FVector(PlaneX+3.16f,DeckY,PlaneZ+1.34f),FVector(PlaneX-3.16f,DeckY,PlaneZ+1.34f)};
    for (int32 I=0;I<4;++I) Line(TEXT("Delivery bay mint border"),BayCorners[I],BayCorners[(I+1)%4],.08f,TEXT("GoalOutline"));
    for (int32 I=-2;I<=2;++I)
        Line(TEXT("Cargo position stripe"),FVector(PlaneX+I*.42f,DeckY+.012f,PlaneZ-.48f),
            FVector(PlaneX+I*.42f,DeckY+.012f,PlaneZ+.48f),.065f,TEXT("AirportAirflow"));

    Box(TEXT("Aircraft bay back wall"),FVector(PlaneX,2.25f,PlaneZ+1.82f),FVector(7.1f,4.5f,.32f),TEXT("AirportGrey"),true);
    Box(TEXT("Delivery hatch inset"),FVector(PlaneX,2.05f,PlaneZ+1.64f),FVector(4.9f,2.6f,.055f),TEXT("AirportBlue"));
    Box(TEXT("Mint cargo hatch"),FVector(PlaneX,1.98f,PlaneZ+1.60f),FVector(4.15f,1.5f,.035f),TEXT("Goal"));
    for (int32 I=-2;I<=2;++I)
        Box(TEXT("Cargo hatch guide stripe"),FVector(PlaneX+I*.72f,1.98f,PlaneZ+1.575f),FVector(.12f,1.18f,.025f),TEXT("AirportPale"));
    Label(TEXT("DELIVERY"),FVector(PlaneX,3.25f,PlaneZ+1.48f),32);
    const int32 DeliveryEnd=RoomActors.Num();

    for (int32 I=AFirst;I<AActorEnd;++I) LoadingSectionActors.Add(RoomActors[I]);
    for (int32 I=BFirst;I<DeliveryEnd;++I) LoadingLaterActors.Add(RoomActors[I]);
    for (int32 I=BFirst;I<BControlEnd;++I) LoadingConsoleBActors.Add(RoomActors[I]);
    for (int32 I=CartFirst;I<CartEnd;++I) LoadingCartActors.Add(RoomActors[I]);
    for (int32 I=DeliveryFirst;I<DeliveryEnd;++I) LoadingDeliveryActors.Add(RoomActors[I]);
}

void ABDAlphaAirportGameMode::BuildActors()
{
    Crate=GetWorld()->SpawnActor<ABDCrate>(FromUnity(CargoStart),FRotator::ZeroRotator,Spawn());
    Identify(Crate,TEXT("Airport contraband delivery cargo"));
    Counterweight=nullptr;
    const FVector CartStart(RampX,.6f,-5.55f);
    DeflectorCart=GetWorld()->SpawnActor<ABDCrate>(FromUnity(CartStart),FRotator::ZeroRotator,Spawn());
    Identify(DeflectorCart,TEXT("Airport airflow deflector cart"));
    Tint(DeflectorCart->Mesh,TEXT("AirportPale"));
    auto* Deflector=Box(TEXT("Sliding 45 degree airflow deflector"),CartStart+FVector(0,1.044f,0),FVector(.192f,1.26f,1.86f),TEXT("AirportPale"),true,-45);
    // Chaos adds welded child masses even when the parent has a mass override.
    // The Unity prop's 30 kg budget already includes its plate; keep this shape
    // as a negligible-mass collider instead of silently adding 64.8 kg of metal.
    DeflectorSurface=Deflector->GetStaticMeshComponent();
    DeflectorSurface->SetMassOverrideInKg(NAME_None,.001f);
    Deflector->AttachToActor(DeflectorCart,FAttachmentTransformRules(EAttachmentRule::KeepWorld,true));
    DeflectorCart->Mesh->SetMassOverrideInKg(NAME_None,GetPhysicsSettings().CrateMass);
    // Weld the plate into the trolley's compound body. It can slide only along
    // the vertical screen rail; bombs below it push it upward into the B jet.
    for (int32 S:{-1,1}) for (int32 E:{-1,1})
    {
        auto* Wheel=Shape(TEXT("Deflector cart wheel"),TEXT("Sphere"),CartStart+FVector(S*.66f,-.456f,E*.42f),FVector(.336f),TEXT("AirportGrey"));
        Wheel->AttachToActor(DeflectorCart,FAttachmentTransformRules::KeepWorldTransform);
    }
    auto& CartBody=DeflectorCart->Mesh->BodyInstance;
    CartBody.bLockXTranslation=true;
    CartBody.bLockYTranslation=false;
    CartBody.bLockZTranslation=true;
    CartBody.bLockXRotation=CartBody.bLockYRotation=CartBody.bLockZRotation=true;
    DeflectorCart->Mesh->SetConstraintMode(EDOFMode::SixDOF);
    AirportPlayer=GetWorld()->SpawnActor<ABDAirportCharacter>(FromUnity(PlayerStart),FRotator::ZeroRotator,Spawn());
    Identify(AirportPlayer,TEXT("Airport courier"));
    Goal=GetWorld()->SpawnActor<ABDGoal>(FromUnity(FVector(PlaneX,HoldHeight+.65f,PlaneZ)),FRotator::ZeroRotator,Spawn());
    Identify(Goal,TEXT("Aircraft cargo delivery goal"));
    Goal->Extent=FVector(310,170,102);
    Goal->OnConstruction(Goal->GetActorTransform());
    Tint(Goal->Mesh,TEXT("Goal"));
    Goal->Mesh->SetVisibility(false);
    Goal->Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Ring(TEXT("Aircraft delivery symbol"),FVector(PlaneX,HoldHeight+.18f,PlaneZ),.65f,TEXT("GoalOutline"));
    AirportPlayer->AddTickPrerequisiteActor(this);
    AirportPlayer->GetCharacterMovement()->AddTickPrerequisiteActor(this);
    for (ABDCrate* Body : {Crate.Get(),DeflectorCart.Get()}) Body->AddTickPrerequisiteActor(this);
    AirportPlayer->SetRespawnCheckpoint(PlayerCheckpoint+FVector(0,0,90.f*(GetPhysicsSettings().PlayerSize-1.f)));
    Crate->SetRespawnCheckpoint(CargoCheckpoint+FVector(0,0,60.f*(GetPhysicsSettings().CrateSize-1.f)));
    DeflectorCart->SetRespawnCheckpoint(FromUnity(CartStart)+FVector(0,0,60.f*(GetPhysicsSettings().CrateSize-1.f)));
}

void ABDAlphaAirportGameMode::BuildWindVisuals()
{
    for (int32 Strand=0;Strand<3;++Strand) for (int32 I=0;I<10;++I)
    {
        const float Z=6.5f-I*1.45f;
        const float X=WindX+(Strand-1)*.43f;
        WindArrowsA.Add(Glyph(TEXT("Arrow"),FVector(X,.34f,Z),.64f,TEXT("AirportAirflow"),90.f));
    }
    for (int32 Strand=0;Strand<3;++Strand)
    {
        for (int32 I=0;I<7;++I)
        {
            const float X=EngineB.X-.45f-I*.82f;
            const float Z=EngineB.Z+(Strand-1)*.44f;
            WindArrowsB.Add(Glyph(TEXT("Arrow"),FVector(X,.38f,Z),.60f,TEXT("AirportAirflow"),180.f));
        }
    }
    for (int32 Strand=0;Strand<3;++Strand)
    {
        for (int32 I=0;I<10;++I)
        {
            const float Z=EngineB.Z+.65f+I*.85f;
            const float X=RampX+(Strand-1)*.44f;
            WindArrowsB.Add(Glyph(TEXT("Arrow"),FVector(X,.4f,Z),.60f,TEXT("AirportAirflow"),-90.f));
        }
    }
    for (int32 I=0;I<4;++I) CrossingGlow.Add(Line(TEXT("Timed crossing highlight"),FVector::ZeroVector,FVector(.01f,0,0),.17f,TEXT("GoalOutline")));
    WindPulseA=Ring(TEXT("A blast clearance pulse"),FVector(WindX,.12f,4.6f),.1f,TEXT("Landing"));
    WindPulseB=Ring(TEXT("B blast clearance pulse"),FVector(RampX,.12f,EngineB.Z),.1f,TEXT("Landing"));
}

bool ABDAlphaAirportGameMode::IsWeightOnPlate() const
{
    if (!Counterweight || Counterweight->IsRecovering()) return false;
    const FVector P=ToUnity(Counterweight->GetActorLocation());
    return FMath::Abs(P.X-Plate.X)<.9f && FMath::Abs(P.Z-Plate.Z)<.9f && P.Y<1.15f;
}
bool ABDAlphaAirportGameMode::InCameraCone(const FVector& WorldTarget) const
{
    const FVector P=ToUnity(WorldTarget);
    auto Sees=[&](const FVector& Origin,const FVector& Direction)
    {
        FVector D=P-Origin; D.Y=0;
        return P.Y<3.f && D.Size()<6.2f && !D.IsNearlyZero()
            && FVector::DotProduct(D.GetSafeNormal(),Direction.GetSafeNormal())>FMath::Cos(FMath::DegreesToRadians(14.5f));
    };
    return Sees(CameraPosition,CameraDirection) || Sees(CameraPositionSecondary,CameraDirectionSecondary);
}
bool ABDAlphaAirportGameMode::IsCameraOccluded(const FVector& WorldTarget) const
{
    return false;
}
void ABDAlphaAirportGameMode::DeploySmokeTowardAim()
{
    // The monitor room is now a timing challenge; the old smoke tool is retired.
}
void ABDAlphaAirportGameMode::DeploySmoke(const FVector& WorldPosition)
{
    // Retained as a no-op for old saved input bindings and test fixtures.
}
void ABDAlphaAirportGameMode::ClearSmoke()
{
    for (AActor* Actor:SmokeActors) if (IsValid(Actor)) Actor->Destroy();
    SmokeActors.Empty(); SmokeRemaining=0;
}
void ABDAlphaAirportGameMode::UpdateSmoke(float DeltaSeconds)
{
    if (SmokeRemaining<=0) return;
    SmokeRemaining=FMath::Max(0.f,SmokeRemaining-DeltaSeconds);
    if (SmokeRemaining<=0) ClearSmoke();
}
void ABDAlphaAirportGameMode::UpdateSecurity(float DeltaSeconds)
{
    bXrayPowered=!bCargoAccepted;
    const float SweepAngle=42.f*FMath::Sin(Now()*.75f);
    CameraDirection=FVector(1,0,0).RotateAngleAxis(SweepAngle,FVector(0,1,0));
    CameraDirectionSecondary=FVector(-1,0,0).RotateAngleAxis(SweepAngle,FVector(0,1,0));
    const float YawA=FMath::RadiansToDegrees(FMath::Atan2(-CameraDirection.Z,CameraDirection.X));
    const float YawB=FMath::RadiansToDegrees(FMath::Atan2(-CameraDirectionSecondary.Z,CameraDirectionSecondary.X));
    CameraPivot->SetActorRotation(FRotator(0,YawA,0));
    CameraPivotSecondary->SetActorRotation(FRotator(0,YawB,0));
    auto UpdateFan=[&](const FVector& Origin,const FVector& Direction,int32 First)
    {
        const float Length=6.2f;
        const FVector Left=Direction.RotateAngleAxis(-14.5f,FVector(0,1,0));
        const FVector Right=Direction.RotateAngleAxis(14.5f,FVector(0,1,0));
        PlaceLine(CameraBeams[First],Origin,Origin+Left*Length,.038f);
        PlaceLine(CameraBeams[First+1],Origin,Origin+Right*Length,.038f);
        const float ArcStep=(14.5f*2.f)/6.f;
        for (int32 I=0;I<6;++I)
        {
            const FVector A=Direction.RotateAngleAxis(-14.5f+ArcStep*I,FVector(0,1,0));
            const FVector B=Direction.RotateAngleAxis(-14.5f+ArcStep*(I+1),FVector(0,1,0));
            PlaceLine(CameraBeams[First+2+I],Origin+A*Length,Origin+B*Length,.038f);
        }
    };
    UpdateFan(CameraPosition,CameraDirection,0);
    UpdateFan(CameraPositionSecondary,CameraDirectionSecondary,8);
    if (AirportPlayer->IsRecovering())
    {
        CameraExposure=CameraExposureSecondary=0;
        bCameraDetecting=bCameraSecondaryDetecting=false;
        return;
    }
    const FVector Position=AirportPlayer->GetActorLocation();
    const bool InsideMonitor=ToUnity(Position).X<-14.f;
    FVector DA=ToUnity(Position)-CameraPosition; DA.Y=0;
    bCameraDetecting=!bCargoAccepted && InsideMonitor && DA.Size()<6.2f
        && FVector::DotProduct(DA.GetSafeNormal(),CameraDirection.GetSafeNormal())>FMath::Cos(FMath::DegreesToRadians(14.5f))
        && !TraceHardWall(FromUnity(CameraPosition+CameraDirection*.48f+FVector(0,.12f,0)),Position);
    FVector D=ToUnity(Position)-CameraPositionSecondary; D.Y=0;
    bCameraSecondaryDetecting=!bCargoAccepted && InsideMonitor && D.Size()<6.2f
        && FVector::DotProduct(D.GetSafeNormal(),CameraDirectionSecondary.GetSafeNormal())>FMath::Cos(FMath::DegreesToRadians(14.5f))
        && !TraceHardWall(FromUnity(CameraPositionSecondary+CameraDirectionSecondary*.48f+FVector(0,.12f,0)),Position);
    CameraExposure=bCameraDetecting ? CameraExposure+DeltaSeconds : FMath::Max(0.f,CameraExposure-DeltaSeconds*2.8f);
    CameraExposureSecondary=bCameraSecondaryDetecting ? CameraExposureSecondary+DeltaSeconds : FMath::Max(0.f,CameraExposureSecondary-DeltaSeconds*2.8f);
    Tint(CameraLamp,bCameraDetecting ? TEXT("Indicator") : TEXT("GoalOutline"));
    Tint(CameraLampSecondary,bCameraSecondaryDetecting ? TEXT("Indicator") : TEXT("GoalOutline"));
    if (CameraExposure>=.55f || CameraExposureSecondary>=.55f)
    {
        CameraExposure=CameraExposureSecondary=0;
        RecoverPlayer();
    }
}

void ABDAlphaAirportGameMode::BeginConveyor()
{
    const FVector P=ToUnity(Crate->GetActorLocation());
    RouteKind=0; bReturning=false; bScanDecided=false;
    BeltRoute={FVector(-10,0,FMath::Clamp(P.Z,-6.8f,-5.55f)),FVector(-10,0,-4.5f),FVector(-10,0,0)};
    BeltSegment=0;
    Crate->Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector);
    Crate->Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    Crate->Mesh->SetSimulatePhysics(false);
    Crate->SetActorRotation(FRotator::ZeroRotator);
}
void ABDAlphaAirportGameMode::ResetCrate(ABDCrate* Box,const FVector& UnityPosition)
{
    if (!Box) return;
    Box->Mesh->SetSimulatePhysics(false);
    FVector Position=FromUnity(UnityPosition);
    // Keep designer coordinates at base size, and raise a resized crate off its floor.
    Position.Z+=60.f*(GetPhysicsSettings().CrateSize-1.f);
    Box->SetActorLocationAndRotation(Position,FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
    Box->Mesh->SetSimulatePhysics(true);
    Box->Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector);
    Box->Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    Box->Mesh->WakeAllRigidBodies();
}
void ABDAlphaAirportGameMode::UpdateConveyor(float DeltaSeconds)
{
    if (!Crate || Crate->IsRecovering()) { BeltSegment=-1; return; }
    if (BeltSegment<0)
    {
        if (bCargoAccepted) return;
        const FBox B=Crate->Mesh->Bounds.GetBox();
        const FVector P=ToUnity(Crate->GetActorLocation());
        const float OverlapX=FMath::Min(B.Max.X,-860.)-FMath::Max(B.Min.X,-1140.);
        // Unity Z [-7.8,-5.4] becomes Unreal Y [540,780].
        const float OverlapDepth=FMath::Min(B.Max.Y,780.)-FMath::Max(B.Min.Y,540.);
        if (OverlapX>=25 && OverlapDepth>=25 && P.Z>-7.8f && P.Z<-5.15f && B.Min.Z<35 && B.Max.Z>40)
            BeginConveyor();
        return;
    }
    Crate->Mesh->SetSimulatePhysics(false);
    FVector Target=BeltRoute[BeltSegment]; Target.Y=.07f+Crate->Mesh->Bounds.BoxExtent.Z/100.f;
    const FVector Next=FMath::VInterpConstantTo(Crate->GetActorLocation(),FromUnity(Target),DeltaSeconds,170);
    Crate->SetActorLocationAndRotation(Next,FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
    if (FVector::Dist(Next,FromUnity(Target))>3.5f) return;
    ++BeltSegment;
    if (RouteKind==0 && BeltSegment==2)
    {
        bScanDecided=true; bReturning=bXrayPowered;
        if (bReturning) ++Rejections;
    }
    if (BeltSegment<BeltRoute.Num()) return;
    if (RouteKind==0)
    {
        RouteKind=bReturning ? 1 : 2;
        if (bReturning) BeltRoute={FVector(-12.8f,0,2.5f),FVector(-12.8f,0,-8.6f),FVector(-10,0,-8.6f)};
        else BeltRoute={FVector(-5,0,1.5f),FVector(5,0,0),FVector(12.8f,0,0)};
        BeltSegment=0;
        return;
    }
    BeltSegment=-1;
    Crate->Mesh->SetSimulatePhysics(true);
    Crate->Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector);
    if (RouteKind==1) { ResetCrate(Crate,CargoStart); bReturning=false; }
    else { bCargoAccepted=true; SetCargoCheckpoint(FVector(12.8f,.64f,0)); }
}

bool ABDAlphaAirportGameMode::OnShuttle(const FVector& WorldPosition,float Margin) const
{
    if (!Shuttle) return false;
    const FVector P=ToUnity(WorldPosition),Car=ToUnity(Shuttle->GetActorLocation());
    return FMath::Abs(P.X-Car.X)<2.1f+Margin && FMath::Abs(P.Z)<1.65f+Margin && P.Y>-.3f && P.Y<3.3f;
}
bool ABDAlphaAirportGameMode::IsCargoAboard() const { return Crate && !Crate->IsRecovering() && OnShuttle(Crate->GetActorLocation(),-.3f); }
bool ABDAlphaAirportGameMode::IsPlayerAboard() const { return AirportPlayer && !AirportPlayer->IsRecovering() && OnShuttle(AirportPlayer->GetActorLocation()); }
FVector ABDAlphaAirportGameMode::GetShuttlePosition() const { return Shuttle ? Shuttle->GetActorLocation() : FVector::ZeroVector; }
void ABDAlphaAirportGameMode::UpdateShuttle(float DeltaSeconds)
{
    const bool CargoAboard=IsCargoAboard(),PlayerAboard=IsPlayerAboard();
    Tint(ShuttleLamp,bShuttleMoving ? TEXT("Plate") : TEXT("GoalOutline"));
    const bool GateClosed=bShuttleToEnd || bShuttleMoving;
    ShuttleEndGate->SetActorHiddenInGame(!GateClosed);
    ShuttleEndGate->SetActorEnableCollision(GateClosed);
    if (!bShuttleMoving)
    {
        ShuttleDwell+=DeltaSeconds;
        if (bShuttleToEnd && !CargoAboard) { ShuttleDwell=0; return; }
        const float Wait=bShuttleToEnd ? (PlayerAboard ? 4.f : 10.f) : 20.f;
        const bool PlayerNearby=AirportPlayer && (PlayerAboard
            || FVector::Dist2D(AirportPlayer->GetActorLocation(),Shuttle->GetActorLocation())<480.f);
        if (!bShuttleDepartureWarned && PlayerNearby && Wait-ShuttleDwell<1.25f)
        {
            bShuttleDepartureWarned=true;
            PlayAirportCue(Shuttle->GetActorLocation(),520.f,.12f,.12f);
            if (APlayerController* PC=Cast<APlayerController>(AirportPlayer->GetController()))
                PC->PlayDynamicForceFeedback(.08f,.16f,true,true,false,false,EDynamicForceFeedbackAction::Start);
        }
        if (ShuttleDwell>=Wait) bShuttleMoving=true;
    }
    if (bShuttleMoving)
    {
        const FVector Old=Shuttle->GetActorLocation();
        const FVector Destination=FromUnity(bShuttleToEnd ? CarEnd : CarStart);
        const FVector Next=FMath::VInterpConstantTo(Old,Destination,DeltaSeconds,210);
        const FVector Delta=Next-Old;
        Shuttle->SetActorLocation(Next);
        if (CargoAboard) Crate->SetActorLocation(Crate->GetActorLocation()+Delta,false,nullptr,ETeleportType::TeleportPhysics);
        if (PlayerAboard)
        {
            AirportPlayer->SetBase(static_cast<UPrimitiveComponent*>(nullptr)); // Manual carrier offset is applied exactly once.
            AirportPlayer->AddActorWorldOffset(Delta,true);
        }
        if (FVector::Dist(Next,Destination)<2)
        { bShuttleMoving=false; ShuttleDwell=0; bShuttleDepartureWarned=false; bShuttleToEnd=!bShuttleToEnd; }
    }
    const FVector Cargo=ToUnity(Crate->GetActorLocation());
    if (!bArrived && bCargoAccepted && Cargo.X>31.1f && Cargo.Y>.2f && Cargo.Y<1.5f) SetCargoCheckpoint(FVector(33,.64f,0));
}

float ABDAlphaAirportGameMode::AReach() const { return bEngineA ? FMath::Clamp((Now()-AInterruptedUntil)*RebuildSpeed,0.f,15.3f) : 0.f; }
float ABDAlphaAirportGameMode::BReach() const { return bEngineB ? FMath::Clamp((Now()-BInterruptedUntil)*RebuildSpeed,0.f,BMaxReach) : 0.f; }
float ABDAlphaAirportGameMode::GetWindAClearSeconds() const { return bEngineA ? FMath::Max(0.f,AInterruptedUntil-Now()) : 0.f; }
float ABDAlphaAirportGameMode::GetWindBClearSeconds() const { return bEngineB ? FMath::Max(0.f,BInterruptedUntil-Now()) : 0.f; }
bool ABDAlphaAirportGameMode::IsCartAligned() const
{
    if (!DeflectorCart) return false;
    const FVector C=ToUnity(DeflectorCart->GetActorLocation());
    return FMath::Abs(C.X-RampX)<1.15f && C.Z>=EngineB.Z-.6f;
}
FVector ABDAlphaAirportGameMode::ReflectionPoint() const
{
    FVector Hit,Direction;
    return TryGetDeflectedWind(Hit,Direction) ? Hit : EngineB+FVector(-12,0,0);
}
bool ABDAlphaAirportGameMode::TryGetDeflectedWind(FVector& Hit,FVector& Direction) const
{
    if (!IsCartAligned()) return false;
    Hit=FVector(RampX,EngineB.Y,EngineB.Z);
    Direction=FVector(0,0,1);
    return true;
}
float ABDAlphaAirportGameMode::BHeight(float Z) const { return EngineB.Y; }
bool ABDAlphaAirportGameMode::WindLineClear(const FVector& Start,const FVector& End) const
{
    return !TraceHardWall(FromUnity(Start),FromUnity(End));
}
FVector ABDAlphaAirportGameMode::WindAAt(const FVector& WorldPoint) const
{
    const FVector P=ToUnity(WorldPoint);
    if (!bEngineA || AReach()<=0 || P.X<AStart || P.X>AEnd || FMath::Abs(P.Z)>7.65f || P.Y<-.1f || P.Y>3.4f || EngineA.Z-P.Z>AReach()) return FVector::ZeroVector;
    return FromUnity(FVector(0,0,-28));
}
FVector ABDAlphaAirportGameMode::WindBAt(const FVector& WorldPoint) const
{
    if (!bEngineB || BReach()<=0) return FVector::ZeroVector;
    const FVector P=ToUnity(WorldPoint);
    FVector Origin,Flow;
    const bool Redirected=TryGetDeflectedWind(Origin,Flow);
    if (P.X>RampX+.9f || !Redirected)
    {
        const FVector HorizontalOutlet=EngineB;
        if (P.X<RampX+.2f || P.X>HorizontalOutlet.X || FMath::Abs(P.Z-EngineB.Z)>1.6f || P.Y<-.1f || P.Y>3.2f) return FVector::ZeroVector;
        if (HorizontalOutlet.X-P.X>BReach() || !WindLineClear(HorizontalOutlet,FVector(P.X,P.Y,EngineB.Z))) return FVector::ZeroVector;
        return FromUnity(FVector(-13.f,0,0));
    }
    const FVector D=P-Origin;
    const float Along=D.Z;
    const float Across=FMath::Abs(D.X);
    if (Along<-.8f || Along>12.4f || Across>1.9f || P.Y<-.2f || P.Y>3.5f
        || FVector::Dist(EngineB,Origin)+Along>BReach()) return FVector::ZeroVector;
    if (!WindLineClear(Origin+FVector(0,0,.15f),P)) return FVector::ZeroVector;
    return FromUnity(FVector(0,0,19.f));
}
bool ABDAlphaAirportGameMode::BlastHitsBeam(const FVector& Blast,float Radius,const FVector& Start,const FVector& End,float Width) const
{
    FVector Nearest=FMath::ClosestPointOnSegment(Blast,Start,End);
    FVector Side=Blast-Nearest; Side.Y=0;
    Nearest+=Side.GetClampedToMaxSize(Width);
    Nearest.Y=FMath::Clamp(Blast.Y,FMath::Min(Start.Y,End.Y)-1.65,FMath::Max(Start.Y,End.Y)+1.65);
    return FVector::Dist(Blast,Nearest)<=Radius && WindLineClear(Blast,Nearest);
}
bool ABDAlphaAirportGameMode::BlastDrivesCart(const FVector& Blast,float Radius) const
{
    if (!DeflectorCart || Blast.X<RampX-2.1f || Blast.X>RampX+2.1f || Blast.Z>ToUnity(DeflectorCart->GetActorLocation()).Z-.25f) return false;
    const FVector Center=ToUnity(DeflectorCart->Mesh->GetCenterOfMass());
    const FVector Delta=Center-Blast;
    return Delta.Size()<Radius+.55f && FMath::Abs(Delta.Z)>FMath::Abs(Delta.X) && WindLineClear(Blast,Center);
}

void ABDAlphaAirportGameMode::PlayAirportCue(const FVector& Position,float Frequency,float Duration,float Gain,bool bNoise)
{
    if (!GetWorld() || Duration<=0.f) return;
    constexpr int32 SampleRate=24000;
    const int32 Count=FMath::CeilToInt(SampleRate*Duration);
    TArray<int16> Samples; Samples.SetNumUninitialized(Count);
    for (int32 I=0;I<Count;++I)
    {
        const float T=float(I)/SampleRate;
        const float Envelope=FMath::Min(T/.006f,1.f)*FMath::Clamp((Duration-T)/.025f,0.f,1.f);
        const float Tone=FMath::Sin(2.f*PI*Frequency*T);
        const float Grit=bNoise ? FMath::FRandRange(-1.f,1.f)*.48f : 0.f;
        Samples[I]=int16(FMath::Clamp((Tone*.72f+Grit)*Envelope*Gain,-1.f,1.f)*32767.f);
    }
    USoundWaveProcedural* Sound=NewObject<USoundWaveProcedural>(this);
    Sound->SetSampleRate(SampleRate); Sound->NumChannels=1; Sound->Duration=Duration;
    Sound->SoundGroup=SOUNDGROUP_Effects; Sound->bLooping=false;
    Sound->QueueAudio(reinterpret_cast<const uint8*>(Samples.GetData()),Samples.Num()*sizeof(int16));
    FeedbackSounds.Add(Sound);
    TWeakObjectPtr<UAudioComponent> Audio=UGameplayStatics::SpawnSoundAtLocation(this,Sound,Position,FRotator::ZeroRotator,1.f);
    TWeakObjectPtr<USoundWaveProcedural> WeakSound=Sound;
    FTimerHandle StopHandle;
    GetWorldTimerManager().SetTimer(StopHandle,FTimerDelegate::CreateLambda([this,Audio,WeakSound]()
    {
        if (Audio.IsValid()) Audio->Stop();
        FeedbackSounds.RemoveAll([&](const TObjectPtr<USoundWaveProcedural>& Item){return !Item || Item==WeakSound.Get();});
    }),Duration+.08f,false);
}

void ABDAlphaAirportGameMode::AddBombScorch(const FVector& WorldPosition)
{
    FVector P=ToUnity(WorldPosition); P.Y=.035f;
    auto* Mark=Shape(TEXT("Short blast scorch"),TEXT("Cylinder"),P,FVector(1.15f,.018f,.88f),TEXT("AirportTeal"));
    Mark->SetActorScale3D(FVector(1.15f,.018f,.88f));
    auto Marks=Ring(TEXT("Short blast crater rim"),P+FVector(0,.025f,0),.62f,TEXT("AirportGrey"),20);
    TArray<TWeakObjectPtr<AActor>> WeakMarks; WeakMarks.Add(Mark);
    for (AStaticMeshActor* Segment:Marks) WeakMarks.Add(Segment);
    FTimerHandle FadeHandle;
    GetWorldTimerManager().SetTimer(FadeHandle,FTimerDelegate::CreateLambda([this,WeakMarks]()
    {
        for (const auto& Weak:WeakMarks) if (Weak.IsValid()) Weak->Destroy();
        RoomActors.RemoveAll([&](const TObjectPtr<AActor>& Item)
        { return !Item || WeakMarks.Contains(TWeakObjectPtr<AActor>(Item.Get())); });
    }),1.15f,false);
}

void ABDAlphaAirportGameMode::AddCargoDust()
{
    if (!Crate) return;
    const FVector Velocity=Crate->Mesh->GetPhysicsLinearVelocity();
    if (Velocity.Size2D()<100.f || Now()<NextDustPuff) return;
    NextDustPuff=Now()+.14f;
    const FVector Back=-Velocity.GetSafeNormal2D();
    for (int32 I=0;I<2;++I)
    {
        const FVector World=Crate->GetActorLocation()+Back*(70.f+I*28.f)+FVector(0,0,-Crate->Mesh->Bounds.BoxExtent.Z+5.f);
        const FVector P=ToUnity(World);
        auto* Puff=Shape(TEXT("Cargo slide dust"),TEXT("Sphere"),P,FVector(.11f+I*.025f,.055f,.08f),TEXT("AirportCream"));
        Puff->SetActorScale3D(FVector(.11f+I*.025f,.055f,.08f));
        TWeakObjectPtr<AActor> WeakPuff=Puff;
        FTimerHandle PuffHandle;
        GetWorldTimerManager().SetTimer(PuffHandle,FTimerDelegate::CreateLambda([this,WeakPuff]()
        {
            if (WeakPuff.IsValid()) WeakPuff->Destroy();
            RoomActors.RemoveAll([&](const TObjectPtr<AActor>& Item){return !Item || Item==WeakPuff.Get();});
        }),.42f,false);
    }
}

void ABDAlphaAirportGameMode::UpdateEdgeWarning()
{
    bEdgeWarning=false;
    if (!AirportPlayer || AirportPlayer->IsRecovering() || !AirportPlayer->GetCharacterMovement()->IsMovingOnGround()) return;
    const FVector Velocity=AirportPlayer->GetVelocity().GetSafeNormal2D();
    if (Velocity.IsNearlyZero() || AirportPlayer->GetVelocity().Size2D()<60.f) return;
    const FVector Start=AirportPlayer->GetActorLocation()+Velocity*95.f+FVector(0,0,45.f);
    const FVector End=Start-FVector(0,0,165.f);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(AirportEdgeWarning),false,AirportPlayer);
    FHitResult Hit;
    if (GetWorld()->LineTraceSingleByChannel(Hit,Start,End,ECC_Visibility,Query)) return;
    bEdgeWarning=true;
    AirportPlayer->GetCharacterMovement()->StopMovementImmediately();
    if (Now()<NextEdgeCue) return;
    NextEdgeCue=Now()+.75f;
    PlayAirportCue(AirportPlayer->GetActorLocation(),185.f,.11f,.16f);
    if (APlayerController* PC=Cast<APlayerController>(AirportPlayer->GetController()))
        PC->PlayDynamicForceFeedback(.13f,.13f,false,true,false,false,EDynamicForceFeedbackAction::Start);
}

void ABDAlphaAirportGameMode::UpdateFocusSections()
{
    const bool Demo=bAirportDemoActive;
    const bool ShowMonitor=Demo ? AirportDemoStage==0 : !bCargoAccepted;
    const bool ShowA=Demo ? AirportDemoStage==1 : bCargoAccepted;
    const bool ShowB=Demo ? AirportDemoStage>=1 : (bArrived || bCargoAccepted);
    for (AActor* A:MonitorSectionActors) if (IsValid(A)) A->SetActorHiddenInGame(!ShowMonitor);
    for (AActor* A:LoadingShellActors) if (IsValid(A)) A->SetActorHiddenInGame(!ShowA);
    for (AActor* A:LoadingSectionActors) if (IsValid(A)) A->SetActorHiddenInGame(!ShowA);
    for (AActor* A:LoadingLaterActors) if (IsValid(A)) A->SetActorHiddenInGame(!ShowB);
    for (AActor* A:AirportGroundActors) if (IsValid(A)) A->SetActorHiddenInGame(false);
    if (Crate) Crate->SetActorHiddenInGame(false);
    if (DeflectorCart) DeflectorCart->SetActorHiddenInGame(!ShowB);
}
void ABDAlphaAirportGameMode::OnBombExploded(ABDBomb* Bomb)
{
    Super::OnBombExploded(Bomb);
    if (!CanRun() || !Bomb) return;
    AddBombScorch(Bomb->GetActorLocation());
    const FVector Blast=ToUnity(Bomb->GetActorLocation());
    const float Radius=Bomb->GetExplosionProfile().BlastRadius;
    if (bEngineA)
    {
        const FVector Near(FMath::Clamp(Blast.X,double(AStart),double(AEnd)),FMath::Clamp(Blast.Y,-.1,3.4),FMath::Clamp(Blast.Z,-7.65,7.65));
        if (FVector::Dist(Blast,Near)<=Radius && WindLineClear(Blast,Near))
        { AInterruptedUntil=Now()+ClearDuration; AGapCenter=Blast; PulseATime=Now(); }
    }
    if (bEngineB && !BlastDrivesCart(Blast,Radius))
    {
        FVector Origin,Flow;
        const bool Reflected=TryGetDeflectedWind(Origin,Flow);
        if (!Reflected) Origin=EngineB+FVector(-12,0,0);
        bool Hit=BlastHitsBeam(Blast,Radius,EngineB,Origin,1.25f);
        FVector Previous=Origin;
        for (int32 I=1;Reflected && !Hit && I<=24;++I)
        {
            FVector Point=Origin+Flow*(I*.5f); Point.Y=BHeight(Point.Z);
            if (!WindLineClear(Previous,Point)) break;
            Hit=BlastHitsBeam(Blast,Radius,Previous,Point,1.85f); Previous=Point;
        }
        if (Hit) { BInterruptedUntil=Now()+ClearDuration; BGapCenter=Blast; PulseBTime=Now(); }
    }
}
FVector ABDAlphaAirportGameMode::GetWindAControlPosition() const { return FromUnity(ControlA); }
FVector ABDAlphaAirportGameMode::GetWindBControlPosition() const { return FromUnity(ControlB); }
bool ABDAlphaAirportGameMode::PressEngineControl()
{
    if (!CanRun() || !AirportPlayer || AirportPlayer->IsRecovering()) return false;
    const FVector P=ToUnity(AirportPlayer->GetActorLocation());
    const float DistanceA=FVector::Dist(P,ControlA), DistanceB=FVector::Dist(P,ControlB);
    const bool CanUseA=bCargoAccepted && !bHasShutdown && P.X>-5.2f && DistanceA<2.2f;
    const bool CanUseB=bArrived && bHasShutdown && !bHasStartedB && DistanceB<2.2f;
    if (!CanUseA && !CanUseB && FMath::Min(DistanceA,DistanceB)<5.0f && Now()>=NextFailedControlCue)
    {
        NextFailedControlCue=Now()+.45f;
        PlayAirportCue(AirportPlayer->GetActorLocation(),240.f,.075f,.12f);
        if (APlayerController* PC=Cast<APlayerController>(AirportPlayer->GetController()))
            PC->PlayDynamicForceFeedback(.10f,.10f,false,true,false,false,EDynamicForceFeedbackAction::Start);
        if (DistanceA<DistanceB && ConsoleALamp) ConsoleAFlashUntil=Now()+.2f;
        else if (ConsoleBLamp) ConsoleBFlashUntil=Now()+.2f;
    }
    if (CanUseA)
    {
        bEngineA=false; bHasShutdown=true;
        return true;
    }
    if (CanUseB)
    {
        bEngineB=true; BInterruptedUntil=-100; bHasStartedB=true;
        return true;
    }
    return false;
}
void ABDAlphaAirportGameMode::ApplyWind(ABDCrate* Box,const FVector& Acceleration)
{
    if (!Box || Box->IsRecovering() || Acceleration.IsNearlyZero()) return;
    // Reset the crate's contact-push rest lock as well as waking Chaos. Otherwise
    // its later pre-physics Tick can disable simulation before this force runs.
    Box->ApplyExternalAcceleration(Acceleration);
}
void ABDAlphaAirportGameMode::UpdateLoading(float DeltaSeconds)
{
    const FVector P=ToUnity(AirportPlayer->GetActorLocation()),Cargo=ToUnity(Crate->GetActorLocation());
    if (!bCargoAccepted && P.X>-14.f && Cargo.X>-14.f) bCargoAccepted=true;
    if (!bArrived && bCargoAccepted && bHasShutdown && P.X>WindX+2.f && Cargo.X>WindX+2.f) bArrived=true;
    // The final checkpoint sits on the raised deck, above its 1.35 m surface.
    if (bHasGuidedCargo) SetCargoCheckpoint(FVector(RampX,HoldHeight+.69f,5.f));
    else if (bArrived && Cargo.X>RampX-1.5f && Cargo.Z>-5.f) SetCargoCheckpoint(FVector(RampX+2.5f,.64f,-4.5f));
    Tint(ConsoleALamp,Now()<ConsoleAFlashUntil ? TEXT("Indicator") : bEngineA ? TEXT("Plate") : TEXT("GoalOutline"));
    Tint(ConsoleBLamp,Now()<ConsoleBFlashUntil ? TEXT("Indicator")
        : bHasShutdown ? (bEngineB ? TEXT("GoalOutline") : TEXT("Plate")) : TEXT("Wall"));
    ConsoleAHint->SetText(FText::FromString(bCargoAccepted && !bHasShutdown && FVector::Dist(P,ControlA)<2.2f ? TEXT("E") : TEXT("")));
    ConsoleBHint->SetText(FText::FromString(bArrived && bHasShutdown && !bHasStartedB && FVector::Dist(P,ControlB)<2.2f ? TEXT("E") : TEXT("")));
    auto ShowGlyph=[](AActor* Root,bool bVisible)
    { TArray<AActor*> Parts; Root->GetAttachedActors(Parts); for (AActor* Part:Parts) Part->SetActorHiddenInGame(!bVisible); };
    for (AActor* Icon:BLockSymbol) ShowGlyph(Icon,!bArrived);
    for (AActor* Icon:BPowerSymbol) ShowGlyph(Icon,bArrived);
    if (AReach()>0) RotorA->AddActorWorldRotation(FQuat(FVector::RightVector,FMath::DegreesToRadians(650*DeltaSeconds)));
    if (BReach()>0) RotorB->AddActorWorldRotation(FQuat(FVector::ForwardVector,FMath::DegreesToRadians(650*DeltaSeconds)));

    if (!AirportPlayer->IsRecovering())
    {
        const FVector A=WindAAt(AirportPlayer->GetActorLocation()),B=WindBAt(AirportPlayer->GetActorLocation());
        FVector Flow=FVector(A.X+B.X,A.Y+B.Y,0);
        if (!Flow.IsNearlyZero())
        {
            // Active jets overpower walking input. The swept displacement gives an immediate
            // readable shove while the movement velocity keeps the player from walking back in.
            Flow.Normalize();
            UCharacterMovementComponent* Movement=AirportPlayer->GetCharacterMovement();
            const float VerticalSpeed=Movement->Velocity.Z;
            Movement->Velocity=Flow*620.f+FVector(0,0,VerticalSpeed);
            AirportPlayer->AddActorWorldOffset(Flow*(360.f*DeltaSeconds),true);
        }
        const auto* AirportMovement=Cast<UBDAirportMovement>(AirportPlayer->GetCharacterMovement());
        const float Speed=AirportMovement ? AirportMovement->ActualPlanarVelocity.Size() : AirportPlayer->GetVelocity().Size2D();
        WindPinnedTime=!A.IsNearlyZero() && Speed<80 ? WindPinnedTime+DeltaSeconds : 0;
        if (!A.IsNearlyZero() && (ToUnity(AirportPlayer->GetActorLocation()).Z<-6.65f || WindPinnedTime>.5f))
        { WindPinnedTime=0; RecoverPlayer(); }
    }
    if (BeltSegment<0)
    {
        const FVector A=WindAAt(Crate->GetActorLocation()),B=WindBAt(Crate->GetActorLocation());
        ApplyWind(Crate,A*1.12f+B);
        if (!bHasGuidedCargo && !B.IsNearlyZero() && bHasShutdown && bHasStartedB && B.Y<0
            && Cargo.X>RampX-1.8f && Cargo.X<RampX+1.8f && Cargo.Z>PlaneZ-1.2f)
        {
            bHasGuidedCargo=true;
            // Recovery must use the newly reached deck during this frame too.
            SetCargoCheckpoint(FVector(RampX,HoldHeight+.69f,5.f));
        }
    }
    // Reassert only this prop's rail constraint after live crate settings change.
    auto& Body=DeflectorCart->Mesh->BodyInstance;
    if (!Body.bLockXRotation || !Body.bLockYRotation || !Body.bLockZRotation
        || !Body.bLockXTranslation || Body.bLockYTranslation || !Body.bLockZTranslation)
    {
        Body.bLockXRotation=Body.bLockYRotation=Body.bLockZRotation=true;
        Body.bLockXTranslation=true; Body.bLockYTranslation=false; Body.bLockZTranslation=true;
        DeflectorCart->Mesh->SetConstraintMode(EDOFMode::SixDOF);
    }
}

void ABDAlphaAirportGameMode::ResolveBombExplosion(const FVector& Position,ABDCharacter* Holder,ABDBomb* Bomb)
{
    ResolvingBombHolder=Holder;
    Super::ResolveBombExplosion(Position,Holder,Bomb);
    ResolvingBombHolder.Reset();
}
void ABDAlphaAirportGameMode::OnPlayerBlasted(ABDCharacter* Player)
{
    Super::OnPlayerBlasted(Player);
    if (!CanRun() || Player!=AirportPlayer || !CargoAgentGate) return;
    if (ResolvingBombHolder.Get()!=Player) return;
    const FVector P=ToUnity(Player->GetActorLocation());
    if (P.X<7.4f || P.X>10.6f || P.Z<-4.6f || P.Z>.85f) return;
    bDockBlastFlight=true; DockFlightBegan=Now();
    Player->GetCapsuleComponent()->IgnoreActorWhenMoving(CargoAgentGate,true);
}
void ABDAlphaAirportGameMode::AdvancePlayerCheckpoint(int32 Stage,const FVector& Position)
{
    if (Stage<=CheckpointStage) return;
    CheckpointStage=Stage; PlayerCheckpoint=FromUnity(Position);
    if (!AirportPlayer->IsRecovering()) AirportPlayer->SetRespawnCheckpoint(PlayerCheckpoint+FVector(0,0,90.f*(GetPhysicsSettings().PlayerSize-1.f)));
}
void ABDAlphaAirportGameMode::NotifyAirportRecovery(bool bPlayer)
{
    if (bPlayer) ++PlayerRespawns; else ++CargoRespawns;
}
void ABDAlphaAirportGameMode::SetCargoCheckpoint(const FVector& Position)
{
    CargoCheckpoint=FromUnity(Position);
    Crate->SetRespawnCheckpoint(CargoCheckpoint+FVector(0,0,60.f*(GetPhysicsSettings().CrateSize-1.f)));
}
void ABDAlphaAirportGameMode::RecoverPlayer()
{
    if (!AirportPlayer || AirportPlayer->IsRecovering()) return;
    AirportPlayer->SetRespawnCheckpoint(PlayerCheckpoint+FVector(0,0,90.f*(GetPhysicsSettings().PlayerSize-1.f)));
    AirportPlayer->Respawn();
}
void ABDAlphaAirportGameMode::UpdateCheckpoints()
{
    if (bCargoAccepted) AdvancePlayerCheckpoint(1,FVector(WindX-2.8f,.95f,0));
    if (bArrived) AdvancePlayerCheckpoint(2,FVector(RampX+2.5f,.95f,-5.2f));
    if (bHasStartedB) AdvancePlayerCheckpoint(3,ControlB+FVector(0,.15f,-1.2f));
    if (bHasStartedB && IsCartAligned()) AdvancePlayerCheckpoint(4,FVector(RampX+1.65f,.95f,-5.25f));
    if (bHasGuidedCargo) AdvancePlayerCheckpoint(5,FVector(PlaneX,HoldHeight+1.f,5.8f));
    if (!AirportPlayer->IsRecovering()) AirportPlayer->SetRespawnCheckpoint(PlayerCheckpoint+FVector(0,0,90.f*(GetPhysicsSettings().PlayerSize-1.f)));
}

void ABDAlphaAirportGameMode::UpdateWindVisuals(float DeltaSeconds)
{
    const float Time=Now();
    for (int32 I=0;I<WindArrowsA.Num();++I)
    {
        const int32 Strand=I/10, ArrowInStrand=I%10;
        const float Phase=FMath::Frac(Time*.30f+float(ArrowInStrand)/10.f+Strand*.31f);
        const float Z=7.5f-Phase*15.f;
        const float X=WindX+(Strand-1)*.43f;
        AActor* Arrow=WindArrowsA[I];
        const bool bFlowing=!WindAAt(FromUnity(FVector(X,.34f,Z))).IsNearlyZero();
        Arrow->SetActorLocation(FromUnity(FVector(X,.34f,Z)));
        Arrow->SetActorHiddenInGame(!bFlowing);
        TArray<AActor*> Strokes; Arrow->GetAttachedActors(Strokes);
        for (AActor* Stroke:Strokes) if (IsValid(Stroke)) Stroke->SetActorHiddenInGame(!bFlowing);
    }
    constexpr int32 BHorizontalCount=21;
    for (int32 I=0;I<WindArrowsB.Num();++I)
    {
        FVector P;
        if (I<BHorizontalCount)
        {
            const int32 Strand=I/7, ArrowInStrand=I%7;
            const float Phase=FMath::Frac(Time*.30f+float(ArrowInStrand)/7.f+Strand*.31f);
            const float BOutletX=EngineB.X-.12f;
            const float X=BOutletX-Phase*(BOutletX-RampX-.3f);
            const float Z=EngineB.Z+(Strand-1)*.44f;
            P=FVector(X,.38f,Z);
        }
        else
        {
            const int32 LocalIndex=I-BHorizontalCount;
            const int32 Strand=LocalIndex/10, ArrowInStrand=LocalIndex%10;
            const float Phase=FMath::Frac(Time*.28f+float(ArrowInStrand)/10.f+Strand*.31f);
            const float X=RampX+(Strand-1)*.44f;
            const float Z=EngineB.Z+.35f+Phase*(PlaneZ+1.1f-EngineB.Z);
            P=FVector(X,.4f,Z);
        }
        const bool bPowered=bArrived && bEngineB && GetWindBClearSeconds()<=0.f;
        const bool bFlowing=bPowered && (I<BHorizontalCount || !WindBAt(FromUnity(P)).IsNearlyZero());
        WindArrowsB[I]->SetActorLocation(FromUnity(P));
        WindArrowsB[I]->SetActorHiddenInGame(!bFlowing);
        TArray<AActor*> Strokes; WindArrowsB[I]->GetAttachedActors(Strokes);
        for (AActor* Stroke:Strokes) if (IsValid(Stroke)) Stroke->SetActorHiddenInGame(!bFlowing);
    }
    for (const TObjectPtr<AStaticMeshActor>& L:WindTrailsA) if (IsValid(L.Get())) L->SetActorHiddenInGame(true);
    for (const TObjectPtr<AStaticMeshActor>& L:WindTrailsB) if (IsValid(L.Get())) L->SetActorHiddenInGame(true);
    for (const TObjectPtr<AStaticMeshActor>& L:WindRibbon) if (IsValid(L.Get())) L->SetActorHiddenInGame(true);
    if (IncomingWindLine) IncomingWindLine->SetActorHiddenInGame(true);

    const bool Highlight=GetWindAClearSeconds()>0 || (bArrived && !bEngineA);
    const float CrossingZ=GetWindAClearSeconds()>0 ? AGapCenter.Z : 4.6f;
    const float Low=FMath::Max(-7.6f,CrossingZ-.8f),High=FMath::Min(7.6f,CrossingZ+.8f);
    const FVector Corners[]={FVector(AStart,.18f,Low),FVector(AEnd,.18f,Low),FVector(AEnd,.18f,High),FVector(AStart,.18f,High)};
    for (int32 I=0;I<4;++I) { CrossingGlow[I]->SetActorHiddenInGame(!Highlight); PlaceLine(CrossingGlow[I],Corners[I],Corners[(I+1)%4],.14f); }
    WindACountdown->GetOwner()->SetActorLocation(FromUnity((GetWindAClearSeconds()>0 ? AGapCenter : FVector(WindX,.4f,4.6f))+FVector(0,1.4f,.85f)));
    WindBCountdown->GetOwner()->SetActorLocation(FromUnity(FVector(RampX,2,EngineB.Z+.8f)));
    WindACountdown->SetText(FText::FromString(GetWindAClearSeconds()>0 ? FString::Printf(TEXT("%.1fs"),GetWindAClearSeconds()) : TEXT("")));
    WindBCountdown->SetText(FText::FromString(GetWindBClearSeconds()>0 ? FString::Printf(TEXT("%.1fs"),GetWindBClearSeconds()) : TEXT("")));
    auto Pulse=[&](TArray<TObjectPtr<AStaticMeshActor>>& Segments,const FVector& Center,float Began)
    {
        const float Age=Time-Began,Radius=.6f+Age*3.5f;
        for (int32 I=0;I<Segments.Num();++I)
        {
            Segments[I]->SetActorHiddenInGame(Age<0 || Age>=1);
            if (Age<0 || Age>=1) continue;
            const float A=I*2*PI/Segments.Num(),B=(I+1)*2*PI/Segments.Num();
            PlaceLine(Segments[I],FVector(Center.X+FMath::Cos(A)*Radius,.15f,Center.Z+FMath::Sin(A)*Radius),
                FVector(Center.X+FMath::Cos(B)*Radius,.15f,Center.Z+FMath::Sin(B)*Radius),.1f);
        }
    };
    Pulse(WindPulseA,AGapCenter,PulseATime); Pulse(WindPulseB,BGapCenter,PulseBTime);
}
void ABDAlphaAirportGameMode::UpdateCamera(float DeltaSeconds)
{
    auto* PC=Cast<ABDPlayerController>(AirportPlayer->GetController());
    if (!PC) return;
    const FVector P=ToUnity(AirportPlayer->GetActorLocation());
    if (!bAirportDemoActive)
    {
        if (AirportCameraStage==0 && bCargoAccepted && P.X>=-14.f) AirportCameraStage=1;
        if (AirportCameraStage==1 && bArrived && bHasShutdown && P.X>=WindX+2.f) AirportCameraStage=2;
        if (AirportCameraStage==2 && bHasGuidedCargo && P.Z>=4.f) AirportCameraStage=3;
    }
    static const FVector Centers[]={FVector(-22,0,0),FVector(-2.8f,0,0),FVector(3.f,0,0),FVector(-1.f,0,0),FVector(-.8f,0,4.f)};
    static const float Heights[]={5.7f,9.6f,8.5f,8.5f,10.5f};
    const int32 Stage=FMath::Clamp(bAirportDemoActive ? AirportDemoStage : AirportCameraStage,0,4);
    CameraCenter=FMath::VInterpTo(CameraCenter,Centers[Stage],DeltaSeconds,2.8f);
    CameraHalfHeight=FMath::FInterpTo(CameraHalfHeight,Heights[Stage],DeltaSeconds,2.5f);
    PC->FollowPlaygroundView(FromUnity(CameraCenter),CameraHalfHeight*200.f,CameraHalfHeight*200.f);
}
FString ABDAlphaAirportGameMode::GetStageStatus() const
{
    if (!bCargoAccepted) return TEXT("01  /  CAMERA BLINDSPOTS");
    if (!bArrived) return FString::Printf(TEXT("02  /  ENGINE A %s"),bEngineA ? (GetWindAClearSeconds()>0 ? TEXT("CLEAR") : TEXT("ON")) : TEXT("OFF"));
    return FString::Printf(TEXT("03  /  A %s  |  B %s"),bEngineA ? TEXT("ON") : TEXT("OFF"),bEngineB ? (GetWindBClearSeconds()>0 ? TEXT("CLEAR") : TEXT("ON")) : TEXT("OFF"));
}
FString ABDAlphaAirportGameMode::GetAirportObjective() const
{
    if (bAirportDemoActive)
    {
        static const TCHAR* Demo[]={TEXT("Slip past the cameras"),TEXT("Clear A and reach its switch"),TEXT("Move into the B engine bay"),TEXT("Start B and lift the deflector"),TEXT("Ride the wind to the aircraft")};
        const int32 I=FMath::Clamp(AirportDemoStage,0,4);
        return FString::Printf(TEXT("AUTO CLEAR %d/5: %s. F8 stops."),I+1,Demo[I]);
    }
    if (bEdgeWarning) return TEXT("Edge ahead. Stop and find the marked safe route.");
    if (!bCargoAccepted) return TEXT("Wait for both cameras to turn away, then guide the crate through the exit.");
    if (!bHasShutdown) return TEXT("Cross the downward A airflow and reach Console A. The crate must come through too.");
    if (!bArrived) return TEXT("Lead the crate and yourself past the A engine to reveal the next bay.");
    if (!bHasStartedB) return TEXT("Activate engine B, then blast the pale deflector up its vertical rail.");
    if (!IsCartAligned()) return TEXT("The deflector is below the jet. Blast it upward to the mint target.");
    if (!bHasGuidedCargo) return TEXT("The redirected airflow will lift the crate toward the aircraft.");
    return TEXT("Delivery in progress. Let the crate settle in the aircraft hold.");
}
void ABDAlphaAirportGameMode::Tick(float DeltaSeconds)
{
    if (!bReady && !TryPossessPlayer()) return;
    if (bAirportDemoActive)
    {
        UpdateAirportDemo(DeltaSeconds);
        UpdateFocusSections(); UpdateWindVisuals(DeltaSeconds); UpdateCamera(DeltaSeconds);
        if (bAirportDemoActive) return;
    }
    if (!CanRun()) return;
    const FVector Cart=ToUnity(DeflectorCart->GetActorLocation());
    if (!DeflectorCart->IsRecovering() && (Cart.X<RampX-2.f || Cart.X>RampX+5.f || Cart.Z<-6.5f || Cart.Z>-2.f || Cart.Y<-2.f || Cart.Y>8.f))
        ResetCrate(DeflectorCart,FVector(RampX,.6f,-5.55f));
    if (Crate->IsRecovering() && !bCargoWasRecovering) NotifyAirportRecovery(false);
    bCargoWasRecovering=Crate->IsRecovering();
    if (!Crate->IsRecovering())
    {
        const FVector C=ToUnity(Crate->GetActorLocation());
        const bool Escaped=C.X<-31.f || C.X>31.f || C.Z<-10.f || C.Z>15.f || C.Y<-3.f || C.Y>15.f;
        if (Escaped)
        {
            NotifyAirportRecovery(false);
            ResetCrate(Crate,ToUnity(CargoCheckpoint));
            BDAudio::Play(this,EBDSound::Respawn,Crate,.85f);
        }
    }
    UpdateSecurity(DeltaSeconds);
    UpdateLoading(DeltaSeconds);
    UpdateFocusSections();
    UpdateEdgeWarning();
    if (Crate && !Crate->IsRecovering())
    {
        const float Speed=Crate->Mesh->GetPhysicsLinearVelocity().Size2D();
        if (Speed>95.f)
        {
            AddCargoDust();
        }
    }
    UpdateCheckpoints(); UpdateWindVisuals(DeltaSeconds); UpdateCamera(DeltaSeconds);
    ABDGoal* SavedGoal=Goal;
    const FVector C=ToUnity(Crate->GetActorLocation());
    const float Speed=Crate->Mesh->GetPhysicsLinearVelocity().Size();
    const bool Delivered=C.X>PlaneX-2.8f && C.X<PlaneX+2.8f && C.Z>PlaneZ-.9f && C.Y>.7f && C.Y<2.7f && Speed<170.f
        && bCargoAccepted && bHasShutdown && bHasStartedB && bHasGuidedCargo;
    if (!Delivered) Goal=nullptr;
    SettleSeconds=1.2f;
    Super::Tick(DeltaSeconds);
    Goal=SavedGoal;
#if !UE_BUILD_SHIPPING
    if (bCompleted && FParse::Param(FCommandLine::Get(),TEXT("BDAirportRampCheck")))
    {
        UE_LOG(LogTemp,Display,TEXT("AIRPORT_CHECK PASS actual delivery completed at %s"),*C.ToString());
        FPlatformMisc::RequestExitWithStatus(false,0);
    }
#endif
}
void ABDAlphaAirportGameMode::DebugCompleteDelivery()
{
    if (!CanRun() || !Crate || !Goal) return;
    if (auto* Session=GetGameInstance<UBDAlphaSession>()) Session->MarkPractice();
    bCargoAccepted=bArrived=bHasShutdown=bHasStartedB=bHasGuidedCargo=true;
    bEngineA=bEngineB=false; BeltSegment=-1;
    ResetCrate(Crate,FVector(PlaneX,HoldHeight+.62f,PlaneZ));
    AirportPlayer->SetActorLocation(FromUnity(FVector(PlaneX+2.5f,HoldHeight+1.f,PlaneZ)));
    AirportCameraStage=3;
    CameraCenter=FVector(-1,0,0); CameraHalfHeight=8.5f;
}
void ABDAlphaAirportGameMode::RestartTutorial()
{
    if (auto* Session=GetGameInstance<UBDAlphaSession>()) { Session->Replay(); return; }
    Super::RestartTutorial();
}
