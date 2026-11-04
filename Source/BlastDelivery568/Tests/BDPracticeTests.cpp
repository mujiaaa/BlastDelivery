#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "Editor.h"
#include "../BDPracticeLevels.h"
#include "../BDAlphaSession.h"
#include "../BDBomb.h"
#include "../BDCharacter.h"
#include "../BDCrate.h"
#include "../BDPlayerController.h"
#include "../BDPuzzleActors.h"
#include "../BDThrowPreview.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "UnrealClient.h"

namespace BDPracticeTests
{
class FStart final : public IAutomationLatentCommand
{
public:
    bool Update() override
    {
        FRequestPlaySessionParams Params;
        auto* Settings=NewObject<ULevelEditorPlaySettings>();
        Settings->NewWindowWidth=1600; Settings->NewWindowHeight=1000;
        Params.EditorPlaySettings=Settings;
        GEditor->RequestPlaySession(Params);
        return true;
    }
};
void Shot(UWorld* World,const FString& Name)
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("BDPracticeScreenshots"))) return;
    FViewport* View=World->GetGameViewport() ? World->GetGameViewport()->Viewport : nullptr;
    TArray<FColor> Pixels;
    if (!View || !View->ReadPixels(Pixels)) return;
    const FIntPoint Size=View->GetSizeXY();
    TArray64<uint8> PNG;
    FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,PNG);
    const FString Folder=FPaths::ProjectSavedDir()/TEXT("Automation/PracticeShots");
    IFileManager::Get().MakeDirectory(*Folder,true);
    FFileHelper::SaveArrayToFile(PNG,*(Folder/Name));
}
void Key(ABDPlayerController* PC,FKey Code,EInputEvent Event)
{
    PC->InputKey(FInputKeyEventArgs::CreateSimulated(Code,Event,Event==IE_Released ? 0.f : 1.f));
    PC->PlayerTick(PC->IsPaused() ? 0.f : 1.f/120.f);
}
void Face(ABDPlayerController* PC,ABDCharacter* Player,const FVector& Direction)
{
    const FVector Target=Player->GetActorLocation()+Direction*300.f;
    Player->FacePoint(Target);
    FVector2D Screen;
    if (PC->ProjectWorldLocationToScreen(Target,Screen))
        PC->SetMouseLocation(FMath::RoundToInt(Screen.X),FMath::RoundToInt(Screen.Y));
}
class FThrowTrial final : public IAutomationLatentCommand
{
    FAutomationTestBase* Test;
    uint8 Kind;
    int32 Phase=0;
    float Mark=0, LastLog=0;
    double Deadline=FPlatformTime::Seconds()+90;
    FVector CrateStart=FVector::ZeroVector, Aim=FVector::ForwardVector, LastBombPosition=FVector::ZeroVector;
    TWeakObjectPtr<ABDBomb> Bomb;
    bool bBlastObserved=false;
public:
    FThrowTrial(FAutomationTestBase* In,uint8 InKind):Test(In),Kind(InKind) {}
    bool Update() override
    {
        if (FPlatformTime::Seconds()>Deadline)
        { Test->AddError(FString::Printf(TEXT("Practice throw trial timed out in phase %d"),Phase)); return true; }
        UWorld* W=GEditor->PlayWorld;
        auto* S=W ? W->GetGameInstance<UBDAlphaSession>() : nullptr;
        if (!S) return false;
        if (Phase==0)
        {
            S->ResetTuning();
            S->StartLevel(Kind==2 ? UBDAlphaSession::TimingLevelIndex :
                (Kind==1 ? UBDAlphaSession::LongTossLevelIndex : UBDAlphaSession::ShortTossLevelIndex));
            Phase=1; return false;
        }
        auto* M=W->GetAuthGameMode<ABDPracticeGameMode>();
        auto* PC=Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(W,0));
        if (!M || !M->IsReady() || !M->Courier || !M->Crate || !M->Goal || !PC) return false;
        ABDCharacter* Player=M->Courier;
        const float Now=W->GetTimeSeconds();
        const bool bLong=Kind!=0;
        const FString Prefix=Kind==2 ? TEXT("timing") : (bLong ? TEXT("long") : TEXT("short"));
        if (Phase==1)
        {
            Test->TestEqual(TEXT("Practice uses the existing player class"),Player->GetClass(),ABDCharacter::StaticClass());
            Test->TestEqual(TEXT("Practice uses the existing physical crate class"),M->Crate->GetClass(),ABDCrate::StaticClass());
            Test->TestEqual(TEXT("Crate mass remains shared"),M->Crate->MassKg,30.f);
            Test->TestEqual(TEXT("Fuse remains four seconds"),M->GetPhysicsSettings().FuseSeconds,4.f);
            Test->TestTrue(TEXT("Ordinary aiming aids remain available"),M->SupportsAlphaGuides());
            Test->TestFalse(TEXT("Cargo does not start inside the goal"),M->Goal->ContainsCrate(M->Crate));
            Aim=(M->Crate->GetActorLocation()-Player->GetActorLocation()).GetSafeNormal2D();
            CrateStart=M->Crate->GetActorLocation();
            Mark=Now; Phase=2; return false;
        }
        Face(PC,Player,Aim);
        float Delay=Kind==2 ? 3.5f : .65f;
        if (Kind==2) FParse::Value(FCommandLine::Get(),TEXT("BDPracticeTimingDelay="),Delay);
        if (Phase==2 && Now-Mark>Delay)
        {
            Shot(W,Prefix+TEXT("-start.png"));
            Key(PC,EKeys::LeftMouseButton,IE_Pressed);
            Bomb=M->GetBombForPlayer(Player);
            if (!Test->TestTrue(TEXT("Holding actual LMB lights and holds a standard bomb"),Bomb.IsValid() && Bomb->IsHeld())) return true;
            Mark=Now; Phase=3; return false;
        }
        float Hold=bLong ? 2.4f : .12f;
        FParse::Value(FCommandLine::Get(),Kind==2 ? TEXT("BDPracticeTimingHold=") :
            (bLong ? TEXT("BDPracticeLongHold=") : TEXT("BDPracticeShortHold=")),Hold);
        if (Phase==3 && Now-Mark>=Hold)
        {
            if (!Test->TestTrue(TEXT("The bomb survives the intended charge"),Bomb.IsValid() && Bomb->IsHeld())) return true;
            const FBDThrowPreview Preview=BDThrowPreview::Calculate(Bomb.Get(),Player);
            Test->TestTrue(TEXT("Aiming has a collision-aware trajectory before release"),Preview.Points.Num()>1 && Preview.bHit);
            Test->TestTrue(bLong ? TEXT("Long toss has substantial charge") : TEXT("Short toss stays near base power"),
                bLong ? Bomb->GetChargeFraction()>.7f : Bomb->GetChargeFraction()<.2f);
            Test->AddInfo(FString::Printf(TEXT("%s release: hold %.3f, charge %.3f, position %s, velocity %s, first contact %s"),
                *Prefix,Now-Mark,Bomb->GetChargeFraction(),*Bomb->GetActorLocation().ToString(),
                *Bomb->GetThrowVelocity(Player->GetActorForwardVector()).ToString(),*Preview.ContactPoint.ToString()));
            if (M->MovingWall)
                Test->AddInfo(FString::Printf(TEXT("Timing release after %.2f s wait; wall at %s"),Delay,*M->MovingWall->GetActorLocation().ToString()));
            Shot(W,Prefix+TEXT("-charge.png"));
            Key(PC,EKeys::LeftMouseButton,IE_Released);
            Test->TestTrue(TEXT("Releasing actual LMB throws the bomb"),Bomb.IsValid() && !Bomb->IsHeld() && Bomb->WasThrown());
            LastBombPosition=Bomb->GetActorLocation();
            Mark=LastLog=Now; Phase=4; return false;
        }
        if (Phase==4)
        {
            if (Bomb.IsValid() && !Bomb->IsActorBeingDestroyed()) LastBombPosition=Bomb->GetActorLocation();
            else if (!bBlastObserved)
            {
                bBlastObserved=true;
                Test->AddInfo(FString::Printf(TEXT("%s natural detonation near %s; cargo %s"),*Prefix,
                    *LastBombPosition.ToString(),*M->Crate->GetActorLocation().ToString()));
            }
            if (Now-LastLog>.75f)
            {
                Test->AddInfo(FString::Printf(TEXT("%s t=%.2f bomb=%s cargo=%s velocity=%s wall=%s"),*Prefix,Now-Mark,
                    Bomb.IsValid()?*LastBombPosition.ToString():TEXT("exploded"),
                    *M->Crate->GetActorLocation().ToString(),*M->Crate->Mesh->GetPhysicsLinearVelocity().ToString(),
                    M->MovingWall ? *M->MovingWall->GetActorLocation().ToString() : TEXT("none")));
                LastLog=Now;
            }
            if (!M->bCompleted && Now-Mark<9.f) return false;
            if (M->bCompleted && S->GetScreen()!=EBDAlphaScreen::Results) return false;
            Test->TestTrue(TEXT("The bomb detonates through its ordinary fuse"),bBlastObserved);
            const FVector Delta=M->Crate->GetActorLocation()-CrateStart;
            Test->TestTrue(TEXT("The real blast moves cargo toward the delivery end of the room"),FVector::DotProduct(Delta,Aim)>40.f);
            Test->TestEqual(TEXT("Exactly one bomb was used for the practice shot"),M->BombsUsed,1);
            Shot(W,Prefix+TEXT("-after-throw.png"));
            Test->TestTrue(TEXT("The opening throw delivers and settles cargo without a teleport fixture"),M->bCompleted);
            Test->TestEqual(TEXT("Natural delivery opens the existing results screen"),S->GetScreen(),EBDAlphaScreen::Results);
            if (M->bCompleted) Test->AddInfo(TEXT("The opening shot delivered and settled the cargo without a fixture."));
            Shot(W,Prefix+TEXT("-results.png"));
            return true;
        }
        return false;
    }
};

class FMovingWallTrial final : public IAutomationLatentCommand
{
    FAutomationTestBase* Test;
    int32 Phase=0;
    float Mark=0, Closest=BIG_NUMBER;
    double Deadline=FPlatformTime::Seconds()+100, PauseMark=0;
    FVector Initial=FVector::ZeroVector, Paused=FVector::ZeroVector, CargoStart=FVector::ZeroVector, CargoFixture=FVector::ZeroVector;
    FVector PlayerStart=FVector::ZeroVector, PlayerFixture=FVector::ZeroVector;
    TWeakObjectPtr<ABDPracticeGameMode> OldMode;
    bool bOverlap=false;
public:
    explicit FMovingWallTrial(FAutomationTestBase* In):Test(In) {}
    bool Update() override
    {
        if (FPlatformTime::Seconds()>Deadline)
        { Test->AddError(FString::Printf(TEXT("Moving-wall trial timed out in phase %d"),Phase)); return true; }
        UWorld* W=GEditor->PlayWorld;
        auto* S=W ? W->GetGameInstance<UBDAlphaSession>() : nullptr;
        if (!S) return false;
        if (Phase==0) { S->ResetTuning(); S->StartLevel(UBDAlphaSession::TimingLevelIndex); Phase=1; return false; }
        auto* M=W->GetAuthGameMode<ABDPracticeGameMode>();
        if (!M || !M->IsReady() || !M->MovingWall || !M->Crate || !M->Courier) return false;
        auto* Wall=M->MovingWall.Get();
        const float Now=W->GetTimeSeconds();
        if (Phase==6)
        {
            if (M==OldMode.Get()) return false;
            Test->TestTrue(TEXT("Replay restores the original cargo position"),M->Crate->GetActorLocation().Equals(CargoStart,3.f));
            Test->TestFalse(TEXT("Replay starts an incomplete delivery"),M->bCompleted);
            Test->TestEqual(TEXT("Replay clears bomb count"),M->BombsUsed,0);
            Test->TestTrue(TEXT("Replay rebuilds the wall near its starting endpoint"),FVector::Dist2D(Wall->GetActorLocation(),Initial)<20.f);
            Shot(W,TEXT("timing-restarted.png")); return true;
        }
        if (Phase==1)
        {
            Initial=Wall->GetActorLocation(); CargoStart=M->Crate->GetActorLocation(); PlayerStart=M->Courier->GetActorLocation(); Mark=Now;
            Test->TestEqual(TEXT("Moving wall blocks characters"),Wall->Collision->GetCollisionResponseToChannel(ECC_Pawn),ECR_Block);
            Test->TestEqual(TEXT("Moving wall blocks bombs and crates"),Wall->Collision->GetCollisionResponseToChannel(ECC_PhysicsBody),ECR_Block);
            Test->TestEqual(TEXT("Moving wall participates in blast shielding and aim traces"),Wall->Collision->GetCollisionResponseToChannel(ECC_Visibility),ECR_Block);
            FHitResult Hit;
            FCollisionQueryParams Q(SCENE_QUERY_STAT(PracticeWallTrace),false);
            const FVector Center(Initial.X,Initial.Y,80.f);
            W->LineTraceSingleByChannel(Hit,Center-FVector(200,0,0),Center+FVector(200,0,0),ECC_Visibility,Q);
            Test->TestEqual(TEXT("A real visibility trace hits the moving wall"),Hit.GetActor(),static_cast<AActor*>(Wall));
            Shot(W,TEXT("timing-start.png")); Phase=2; return false;
        }
        if (Phase==2 && Now-Mark>2.f)
        {
            Test->TestTrue(TEXT("Moving wall travels during normal gameplay"),FVector::Dist2D(Initial,Wall->GetActorLocation())>25.f);
            Paused=Wall->GetActorLocation();
            S->TogglePause();
            Test->TestTrue(TEXT("The standard pause screen pauses the world"),UGameplayStatics::IsGamePaused(W));
            PauseMark=FPlatformTime::Seconds(); Phase=3; return false;
        }
        if (Phase==3 && FPlatformTime::Seconds()-PauseMark>.25)
        {
            Test->TestTrue(TEXT("The moving wall stays still while paused"),Wall->GetActorLocation().Equals(Paused,.01f));
            S->Resume();
            const FVector A=Wall->GetRailStart(), B=Wall->GetRailEnd();
            PlayerFixture=FVector::Dist2D(Wall->GetActorLocation(),A)>FVector::Dist2D(Wall->GetActorLocation(),B) ? A : B;
            PlayerFixture.Z=PlayerStart.Z;
            M->Courier->GetCharacterMovement()->StopMovementImmediately();
            M->Courier->SetActorLocation(PlayerFixture,false,nullptr,ETeleportType::TeleportPhysics);
            M->Courier->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
            Mark=Now; Phase=4; return false;
        }
        if (Phase==4)
        {
            const FVector Along=(Wall->GetRailEnd()-Wall->GetRailStart()).GetSafeNormal2D();
            const float Clearance=FVector::DotProduct(Wall->Collision->GetScaledBoxExtent().GetAbs(),Along.GetAbs())
                +M->Courier->GetCapsuleComponent()->GetScaledCapsuleRadius();
            const float Separation=FMath::Abs(FVector::DotProduct(Wall->GetActorLocation()-PlayerFixture,Along));
            Closest=FMath::Min(Closest,Separation);
            bOverlap|=Separation<Clearance-.5f;
            const float Travel=FVector::Dist2D(Wall->GetRailStart(),Wall->GetRailEnd())/FMath::Max(1.f,Wall->GetTravelSpeed());
            if (Now-Mark<Travel*2.f+3.f) return false;
            Test->TestFalse(TEXT("Moving wall never penetrates the idle courier"),bOverlap);
            Test->TestTrue(TEXT("Moving wall approaches the courier before reversing"),Closest<Clearance+50.f);
            Test->TestTrue(TEXT("Moving wall does not sweep the courier away"),FVector::Dist2D(M->Courier->GetActorLocation(),PlayerFixture)<3.f);
            Test->AddInfo(FString::Printf(TEXT("Timing courier: closest centre distance %.2f, required clearance %.2f"),Closest,Clearance));
            Shot(W,TEXT("timing-courier-blocker.png"));
            M->Courier->GetCharacterMovement()->StopMovementImmediately();
            M->Courier->SetActorLocation(PlayerStart,false,nullptr,ETeleportType::TeleportPhysics);
            M->Courier->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
            const FVector A=Wall->GetRailStart(), B=Wall->GetRailEnd();
            CargoFixture=FVector::Dist2D(Wall->GetActorLocation(),A)>FVector::Dist2D(Wall->GetActorLocation(),B) ? A : B;
            CargoFixture.Z=M->Crate->Mesh->Bounds.BoxExtent.Z+1.f;
            M->Crate->Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector);
            M->Crate->Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
            M->Crate->Mesh->SetSimulatePhysics(false);
            M->Crate->SetActorLocationAndRotation(CargoFixture,FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
            Mark=Now; Closest=BIG_NUMBER; bOverlap=false; Phase=5; return false;
        }
        if (Phase==5)
        {
            const FVector Along=(Wall->GetRailEnd()-Wall->GetRailStart()).GetSafeNormal2D();
            const FVector Extent=Wall->Collision->GetScaledBoxExtent();
            const float Clearance=FVector::DotProduct(Extent.GetAbs(),Along.GetAbs())
                +FVector::DotProduct(M->Crate->Mesh->Bounds.BoxExtent,Along.GetAbs());
            const float Separation=FMath::Abs(FVector::DotProduct(Wall->GetActorLocation()-CargoFixture,Along));
            Closest=FMath::Min(Closest,Separation);
            bOverlap|=Separation<Clearance-.5f;
            const float Travel=FVector::Dist2D(Wall->GetRailStart(),Wall->GetRailEnd())/FMath::Max(1.f,Wall->GetTravelSpeed());
            if (Now-Mark<Travel*2.f+3.f) return false;
            Test->TestFalse(TEXT("Moving wall never penetrates the parked physical crate"),bOverlap);
            Test->TestTrue(TEXT("The blocker was approached during the observation window"),Closest<Clearance+50.f);
            Test->TestTrue(TEXT("Moving wall does not drag or launch stationary cargo"),M->Crate->GetActorLocation().Equals(CargoFixture,3.f));
            Test->AddInfo(FString::Printf(TEXT("Timing blocker: closest centre distance %.2f, required clearance %.2f, cargo %s"),Closest,Clearance,*M->Crate->GetActorLocation().ToString()));
            Shot(W,TEXT("timing-blocker.png"));
            OldMode=M; S->Replay(); Phase=6; return false;
        }
        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDPracticeShortThrow,"BlastDelivery.Practice.ShortThrowAndDelivery",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDPracticeShortThrow::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDPracticeTests::FStart>());
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDPracticeTests::FThrowTrial>(this,0));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand()); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDPracticeLongThrow,"BlastDelivery.Practice.LongThrowAndDelivery",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDPracticeLongThrow::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDPracticeTests::FStart>());
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDPracticeTests::FThrowTrial>(this,1));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand()); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDPracticeTimedThrow,"BlastDelivery.Practice.TimedThrowAndDelivery",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDPracticeTimedThrow::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDPracticeTests::FStart>());
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDPracticeTests::FThrowTrial>(this,2));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand()); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDPracticeMovingWall,"BlastDelivery.Practice.MovingWallPauseObstructionAndReplay",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDPracticeMovingWall::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDPracticeTests::FStart>());
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDPracticeTests::FMovingWallTrial>(this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand()); return true;
}
#endif
