#include "BDPracticeLevels.h"
#include "BDAlphaLook.h"
#include "BDAlphaSession.h"
#include "BDBomb.h"
#include "BDCharacter.h"
#include "BDCrate.h"
#include "BDPlayerController.h"
#include "BDVisuals.h"
#include "Components/BoxComponent.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#include "Kismet/GameplayStatics.h"

namespace BDPractice
{
FActorSpawnParameters Spawn()
{
    FActorSpawnParameters P;
    P.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    return P;
}
void Identify(AActor* A,const TCHAR* Name)
{
    A->Tags.AddUnique(TEXT("PracticeRoom"));
    A->Tags.AddUnique(FName(Name));
#if WITH_EDITOR
    A->SetActorLabel(Name);
#endif
}
AStaticMeshActor* Box(UWorld* World,const TCHAR* Name,FVector P,FVector Size,const TCHAR* Material,bool Solid=false)
{
    auto* A=World->SpawnActor<AStaticMeshActor>(P,FRotator::ZeroRotator,Spawn());
    Identify(A,Name);
    auto* M=A->GetStaticMeshComponent();
    M->SetMobility(EComponentMobility::Movable);
    BDVisuals::Shape(M,TEXT("Cube"));
    BDAlphaLook::Material(M,Material);
    M->SetWorldScale3D(Size/100.f);
    if (Solid) { M->SetCollisionProfileName(TEXT("BlockAll")); M->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics); }
    else M->SetCastShadow(false);
    return A;
}
void Line(UWorld* W,FVector A,FVector B,float Width,const TCHAR* Material)
{
    auto* Part=Box(W,TEXT("Practice floor marking"),(A+B)*.5f,FVector(FVector::Dist(A,B),Width,1),Material);
    Part->SetActorRotation((B-A).Rotation());
}
void Ring(UWorld* W,FVector P,float Radius,const TCHAR* Material)
{
    for (int32 I=0;I<36;++I)
    {
        const float A=2*PI*I/36.f, B=2*PI*(I+1)/36.f;
        Line(W,P+FVector(FMath::Cos(A),FMath::Sin(A),0)*Radius,
            P+FVector(FMath::Cos(B),FMath::Sin(B),0)*Radius,3,Material);
    }
}
void Perimeter(UWorld* W,FVector P,FVector Size)
{
    auto* Barrier=W->SpawnActor<ABDBarrier>(P,FRotator::ZeroRotator,Spawn());
    Identify(Barrier,TEXT("Practice perimeter"));
    Barrier->Configure(Size);
    Barrier->Mesh->SetVisibility(false);
    const bool AlongX=Size.X>Size.Y;
    const float Length=AlongX?Size.X:Size.Y;
    const int32 Count=FMath::CeilToInt(Length/100.f);
    for (int32 I=0;I<Count;++I)
    {
        FVector Center=P+FVector(0,0,85);
        (AlongX?Center.X:Center.Y)+=-Length*.5f+(I+.5f)*Length/Count;
        auto* Block=Box(W,TEXT("Practice wall block"),Center,
            AlongX?FVector(Length/Count-2,Size.Y,170):FVector(Size.X,Length/Count-2,170),TEXT("Stone"),false);
        Block->GetStaticMeshComponent()->SetCastShadow(true);
    }
}
}

ABDPracticeMovingWall::ABDPracticeMovingWall()
{
    PrimaryActorTick.bCanEverTick=true;
    PrimaryActorTick.TickGroup=TG_PrePhysics;
    Collision->SetMobility(EComponentMobility::Movable);
    Mesh->SetMobility(EComponentMobility::Movable);
}
void ABDPracticeMovingWall::ConfigureRail(FVector Start,FVector End)
{
    // Ordinary barrier roots extend below the floor. This root starts 2 cm
    // above it, so sweeps test real obstacles rather than its supporting slab.
    RailStart=Start+FVector(0,0,1002);
    RailEnd=End+FVector(0,0,1002);
    Size=FVector(72,180,160);
    Collision->SetBoxExtent(FVector(36,90,1000));
    Mesh->SetRelativeScale3D(Size/100.f);
    Mesh->SetRelativeLocation(FVector(0,0,-922));
    BDAlphaLook::Material(Mesh,TEXT("Wall"));
    SetActorLocation(RailStart,false,nullptr,ETeleportType::TeleportPhysics);
    bTowardEnd=true; WaitRemaining=.9f;
}
void ABDPracticeMovingWall::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    const auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>();
    if (!Mode || !Mode->IsGameplayInputAllowed() || UGameplayStatics::IsGamePaused(this)) return;
    if (WaitRemaining>0) { WaitRemaining-=DeltaSeconds; return; }
    const FVector Target=bTowardEnd?RailEnd:RailStart;
    const FVector Current=GetActorLocation();
    const FVector Next=FMath::VInterpConstantTo(Current,Target,DeltaSeconds,TravelSpeed);
    const FVector Direction=(Next-Current).GetSafeNormal();
    // Check slightly ahead of actual motion before moving the kinematic body.
    // This also detects settled crates whose physics simulation is asleep/off.
    FHitResult Hit;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(PracticeWallClearance),false,this);
    const bool SolidBlocked=GetWorld()->SweepSingleByChannel(Hit,Current,Next+Direction*5,GetActorQuat(),
        ECC_Visibility,FCollisionShape::MakeBox(Collision->GetScaledBoxExtent()),Query);
    // Couriers intentionally ignore Visibility for aiming. Query their object
    // type separately so the early-clearance rule protects them as well.
    FCollisionObjectQueryParams Bodies;
    Bodies.AddObjectTypesToQuery(ECC_Pawn);
    Bodies.AddObjectTypesToQuery(ECC_PhysicsBody);
    const bool BodyBlocked=GetWorld()->SweepSingleByObjectType(Hit,Current,Next+Direction*5,GetActorQuat(),
        Bodies,FCollisionShape::MakeBox(Collision->GetScaledBoxExtent()),Query);
    if (SolidBlocked || BodyBlocked)
    {
        bTowardEnd=!bTowardEnd; WaitRemaining=.45f;
        return;
    }
    FHitResult MovementHit;
    SetActorLocation(Next,true,&MovementHit,ETeleportType::None);
    if (MovementHit.bBlockingHit || Next.Equals(Target,.1f))
    { bTowardEnd=!bTowardEnd; WaitRemaining=.9f; }
}

ABDPracticeGameMode::ABDPracticeGameMode()
{
    DefaultPawnClass=nullptr;
}
void ABDPracticeGameMode::BeginPlay()
{
    Super::BeginPlay();
    // Tutorial supplies the shared light/camera environment only. Runtime
    // geometry belongs to this mode; no teammate map asset is edited.
    TArray<AActor*> Remove;
    for (TActorIterator<AActor> It(GetWorld());It;++It)
        if (It->IsA<ABDCharacter>() || It->IsA<ABDBomb>() || It->IsA<ABDCrate>() || It->IsA<ABDBarrier>()
            || It->IsA<ABDPressurePlate>() || It->IsA<ABDGoal>() || It->IsA<AStaticMeshActor>() || It->IsA<APlayerStart>()) Remove.Add(*It);
    for (AActor* A:Remove) A->Destroy();
    Crate=nullptr; Goal=nullptr; Gate=nullptr; ActiveBomb=nullptr;
    BDAlphaLook::ConfigurePlaygroundLighting(GetWorld());
    BuildRoom();
    PossessCourier();
}
bool ABDPracticeGameMode::PossessCourier()
{
    auto* PC=Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(this,0));
    if (!PC || !Courier) return false;
    PC->Possess(Courier);
    PC->ResetBombInput();
    PC->SetPlaygroundView(FVector(0,0,0),HalfRoom.X*2+260,HalfRoom.Y*2+390);
    Courier->FacePoint(Courier->GetActorLocation()+FVector(300,0,0));
    bReady=true;
    return true;
}
void ABDPracticeGameMode::Tick(float DeltaSeconds)
{
    if (!bReady && !PossessCourier()) return;
    Super::Tick(DeltaSeconds);
}
void ABDPracticeGameMode::RestartTutorial()
{
    if (auto* Session=GetGameInstance<UBDAlphaSession>()) Session->Replay();
    else UGameplayStatics::OpenLevel(this,FName(*UGameplayStatics::GetCurrentLevelName(this,true)),true,
        FString::Printf(TEXT("game=%s"),*GetClass()->GetPathName()));
}
void ABDPracticeGameMode::BuildRoom()
{
    using namespace BDPractice;
    UWorld* W=GetWorld();
    HalfRoom=PracticeKind==0?FVector2D(650,400):(PracticeKind==1?FVector2D(850,450):FVector2D(800,500));
    const float LaneY=PracticeKind==0?100.f:0.f;
    const FVector PlayerPosition(PracticeKind==0?-470.f:(PracticeKind==1?-670.f:-620.f),LaneY,96);
    const FVector CratePosition(PracticeKind==0?-100.f:(PracticeKind==1?180.f:160.f),LaneY,62);
    const FVector GoalPosition(PracticeKind==0?360.f:(PracticeKind==1?560.f:500.f),LaneY,150);
    const FVector GoalHalf(220,PracticeKind==2?220.f:190.f,150);
    Box(W,TEXT("Practice backdrop"),FVector(0,0,-300),FVector(8000,8000,4),TEXT("Backdrop"));
    Box(W,TEXT("Practice continuous floor"),FVector(0,0,-24),FVector(HalfRoom.X*2+90,HalfRoom.Y*2+90,48),TEXT("Floor"),true);
    for (float X=-HalfRoom.X;X<HalfRoom.X;X+=100)
        for (float Y=-HalfRoom.Y;Y<HalfRoom.Y;Y+=100)
            Box(W,TEXT("Practice tile"),FVector(X+50,Y+50,.3f),FVector(98,98,.5f),TEXT("FloorLight"));
    Perimeter(W,FVector(0,-HalfRoom.Y-32,0),FVector(HalfRoom.X*2+128,64,170));
    Perimeter(W,FVector(0,HalfRoom.Y+32,0),FVector(HalfRoom.X*2+128,64,170));
    Perimeter(W,FVector(-HalfRoom.X-32,0,0),FVector(64,HalfRoom.Y*2,170));
    Perimeter(W,FVector(HalfRoom.X+32,0,0),FVector(64,HalfRoom.Y*2,170));

    Goal=W->SpawnActor<ABDGoal>(GoalPosition,FRotator::ZeroRotator,Spawn());
    Identify(Goal,TEXT("Practice delivery goal"));
    Goal->Extent=GoalHalf;
    Goal->OnConstruction(Goal->GetActorTransform());
    BDAlphaLook::Material(Goal->Mesh,TEXT("Goal"));
    Goal->Mesh->SetRelativeScale3D(FVector(GoalHalf.X/50,GoalHalf.Y/50,.04f));
    Goal->Mesh->SetRelativeLocation(FVector(0,0,-147));
    for (float Sign:{-1.f,1.f})
    {
        Box(W,TEXT("Practice goal outline"),FVector(GoalPosition.X+Sign*GoalHalf.X,LaneY,5),FVector(6,GoalHalf.Y*2,2),TEXT("GoalOutline"));
        Box(W,TEXT("Practice goal outline"),FVector(GoalPosition.X,LaneY+Sign*GoalHalf.Y,5),FVector(GoalHalf.X*2,6,2),TEXT("GoalOutline"));
    }
    Ring(W,FVector(GoalPosition.X,LaneY,6),60,TEXT("GoalSymbol"));

    // A start ring and a few understated chevrons communicate the throw lane
    // without constraining the courier or adding an instruction panel.
    Ring(W,FVector(PlayerPosition.X,LaneY,2),55,TEXT("Landing"));
    for (int32 I=0;I<(PracticeKind==0?1:3);++I)
    {
        const FVector P(PlayerPosition.X+150+I*135,LaneY,2);
        Line(W,P-FVector(16,17,0),P,4,TEXT("Takeoff"));
        Line(W,P-FVector(16,-17,0),P,4,TEXT("Takeoff"));
    }
    if (PracticeKind==2)
    {
        const FVector A(-130,-200,0), B(-130,200,0);
        for (float Side:{-1.f,1.f})
            Line(W,A+FVector(Side*45,-100,2),B+FVector(Side*45,100,2),3,TEXT("Stone"));
        MovingWall=W->SpawnActor<ABDPracticeMovingWall>(FVector::ZeroVector,FRotator::ZeroRotator,Spawn());
        Identify(MovingWall,TEXT("Practice moving wall"));
        MovingWall->ConfigureRail(A,B);
        // Amber top inset and twin arrows make the translating obstacle legible.
        auto* Stripe=Box(W,TEXT("Moving wall top stripe"),FVector(-130,-200,161),FVector(55,166,3),TEXT("Takeoff"));
        Stripe->AttachToActor(MovingWall,FAttachmentTransformRules::KeepWorldTransform);
        for (float Sign:{-1.f,1.f})
        {
            const FVector Tip(-130,Sign*330,3);
            Line(W,Tip-FVector(16,Sign*18,0),Tip,4,TEXT("Takeoff"));
            Line(W,Tip-FVector(-16,Sign*18,0),Tip,4,TEXT("Takeoff"));
        }
    }
    Crate=W->SpawnActor<ABDCrate>(CratePosition,FRotator::ZeroRotator,Spawn());
    Identify(Crate,TEXT("Practice delivery crate"));
    TArray<UStaticMeshComponent*> Parts;
    Crate->GetComponents<UStaticMeshComponent>(Parts);
    for (auto* Part:Parts) BDAlphaLook::Material(Part,Part==Crate->Mesh?TEXT("Crate"):TEXT("CrateBand"));
    Courier=W->SpawnActor<ABDCharacter>(PlayerPosition,FRotator::ZeroRotator,Spawn());
    Identify(Courier,TEXT("Practice courier"));
}
