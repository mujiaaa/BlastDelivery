#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "Editor.h"
#include "../BDTutorialGameMode.h"
#include "../BDAlphaSession.h"
#include "../BDCameraFeedback.h"
#include "../BDPlayerController.h"
#include "../BDCharacter.h"
#include "../BDBomb.h"
#include "../BDVisuals.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/StaticMeshActor.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"

namespace BDBetaTutorialTests
{
class FCurrentPresentation final : public IAutomationLatentCommand
{
    FAutomationTestBase* Test;
    int32 Stage=0;
    double Started=FPlatformTime::Seconds();
    uint64 Frame=GFrameCounter;
    TWeakObjectPtr<ACameraActor> RoomCamera;
    TWeakObjectPtr<AStaticMeshActor> Wall;
    FVector OriginalCameraLocation=FVector::ZeroVector;
    void Next() { ++Stage; Started=FPlatformTime::Seconds(); Frame=GFrameCounter; }
public:
    explicit FCurrentPresentation(FAutomationTestBase* In):Test(In) {}
    bool Update() override
    {
        if (FPlatformTime::Seconds()-Started>25.)
        {
            Test->AddError(FString::Printf(TEXT("Corridor presentation timed out at stage %d"),Stage));
            return true;
        }
        UWorld* World=GEditor->PlayWorld;
        auto* Session=World ? World->GetGameInstance<UBDAlphaSession>() : nullptr;
        auto* PC=World ? Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(World,0)) : nullptr;
        if (!Session || !PC) return false;
        if (Stage==0) { Session->StartTutorial(); Next(); return false; }
        auto* Mode=World->GetAuthGameMode<ABDTutorialGameMode>();
        auto* Player=Cast<ABDCharacter>(PC->GetPawn());
        if (!Mode || !Player || Session->GetScreen()!=EBDAlphaScreen::Playing) return false;
        if (GFrameCounter<Frame+6 || FPlatformTime::Seconds()-Started<.4) return false;
        auto* Feedback=PC->GetCameraFeedback();
        auto Key=[PC](FKey Code,EInputEvent Event)
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Code,Event,Event==IE_Pressed ? 1.f : 0.f));
            PC->PlayerTick(1.f/120.f);
        };
        auto Cycle=[&]() { Key(EKeys::C,IE_Pressed); Key(EKeys::C,IE_Released); };
        if (Stage==1)
        {
            Test->TestEqual(TEXT("Current presentation runs in the corridor"),Mode->GetScene(),EBDTutorialScene::ChargeCorridor);
            auto Settings=Mode->GetPhysicsSettings();
            Settings.bAlwaysHoldBomb=true;
            Settings.bChargeCameraZoom=Settings.bCameraShake=Settings.bOcclusionFade=true;
            Settings.bBombChargeEnergy=false;
            Settings.ChargeSeconds=.35f;
            Test->TestTrue(TEXT("Presentation fixture settings apply"),Mode->ApplyPhysicsSettings(Settings));
            RoomCamera=Cast<ACameraActor>(PC->GetViewTarget());
            if (!Test->TestTrue(TEXT("Corridor initializes a room camera"),RoomCamera.IsValid())) return true;
            OriginalCameraLocation=RoomCamera->GetActorLocation();
            Next(); return false;
        }
        if (Stage==2)
        {
            Test->TestTrue(TEXT("Corridor preserves the always-held unlit bomb preview"),Player->HasReadyBombPreview());
            Test->TestNull(TEXT("Ready preview does not ignite or count a live bomb"),Mode->GetBombForPlayer(Player));
            Test->TestEqual(TEXT("Ready preview leaves bomb count at zero"),Mode->BombsUsed,0);
            // A safe remote bomb has no fuse deadline while testing camera modes.
            Mode->SetSelectedBombType(Player,EBDBombType::Remote);
            if (!Test->TestNotNull(TEXT("Current remote bomb can charge in tutorial"),Mode->DrawBomb(Player))) return true;
            Next(); return false;
        }
        if (Stage==3)
        {
            Test->TestTrue(TEXT("Corridor follow allows charge zoom to accumulate"),Feedback->GetZoomFraction()>.35f);
            Test->TestTrue(TEXT("Charge lens remains within its existing bounded zoom"),
                PC->GetViewWidth()<PC->GetBaseViewWidth() && PC->GetViewWidth()>=PC->GetBaseViewWidth()*.944f);
            PC->NotifyExplosionFeedback(Player->GetActorLocation(),400.f,1.f);
            const float Zoom=Feedback->GetZoomFraction(), Shake=Feedback->GetShakeStrength();
            Test->TestTrue(TEXT("Current explosion feedback starts a shake pulse"),Shake>0.f);
            Player->GetCharacterMovement()->StopMovementImmediately();
            Player->SetActorLocation(Player->GetActorLocation()+FVector(100,0,0),false,nullptr,ETeleportType::TeleportPhysics);
            Mode->Tick(1.f/120.f);
            Test->TestEqual(TEXT("Following does not clear accumulated zoom"),Feedback->GetZoomFraction(),Zoom);
            Test->TestEqual(TEXT("Following does not clear explosion shake"),Feedback->GetShakeStrength(),Shake);
            Test->TestTrue(TEXT("The room camera follows the courier horizontally"),
                FMath::IsNearlyEqual(RoomCamera->GetActorLocation().X-OriginalCameraLocation.X,100.,1.));
            Wall=World->SpawnActor<AStaticMeshActor>();
            Wall->Tags.Add(TEXT("BetaTutorialCameraTestWall"));
            auto* Mesh=Wall->GetStaticMeshComponent();
            Mesh->SetMobility(EComponentMobility::Movable);
            BDVisuals::Shape(Mesh,TEXT("Cube"));
            BDVisuals::Tint(Mesh,FLinearColor(.35,.25,.18));
            Wall->SetActorScale3D(FVector(2,2,2));
            Wall->SetActorLocation(Player->GetActorLocation()+FVector(0,0,20)-RoomCamera->GetActorForwardVector()*200.f);
            Next(); return false;
        }
        if (Stage==4)
        {
            if (Feedback->GetFadedWallCount()==0 && FPlatformTime::Seconds()-Started<2.) return false;
            const int32 Faded=Feedback->GetFadedWallCount();
            Test->TestTrue(TEXT("Corridor preserves wall occlusion feedback"),Faded>0);
            Mode->Tick(1.f/120.f);
            Test->TestEqual(TEXT("Following does not discard faded walls"),Feedback->GetFadedWallCount(),Faded);
            if (Wall.IsValid()) Wall->Destroy();
            Cycle(); Next(); return false;
        }
        if (Stage==5)
        {
            Test->TestEqual(TEXT("Following preserves C-selected third person across ticks"),PC->GetCameraViewIndex(),1);
            Test->TestTrue(TEXT("Third person keeps its perspective view target"),PC->GetViewTarget()!=RoomCamera.Get());
            Test->TestFalse(TEXT("Third person retains mouse look"),PC->bShowMouseCursor);
            Cycle(); Next(); return false;
        }
        if (Stage==6)
        {
            Test->TestEqual(TEXT("Following preserves C-selected first person across ticks"),PC->GetCameraViewIndex(),2);
            Test->TestTrue(TEXT("First person still hides the local courier body"),PC->HiddenActors.Contains(Player));
            Cycle(); Next(); return false;
        }
        if (Stage==7)
        {
            Test->TestEqual(TEXT("C returns to the followed room camera"),PC->GetViewTarget(),static_cast<AActor*>(RoomCamera.Get()));
            Test->TestEqual(TEXT("Overhead mode remains selected"),PC->GetCameraViewIndex(),0);
            Test->TestFalse(TEXT("Returning overhead restores courier visibility"),PC->HiddenActors.Contains(Player));
            Test->TestTrue(TEXT("Current safe-bomb cancellation still works"),Mode->CancelHeldBomb(Player));
            FVector2D Aim;
            PC->ProjectWorldLocationToScreen(Player->GetActorLocation()+FVector(500,0,0),Aim);
            PC->SetMouseLocation(FMath::RoundToInt(Aim.X),FMath::RoundToInt(Aim.Y));
            Key(EKeys::LeftMouseButton,IE_Pressed);
            auto* Bomb=Mode->GetBombForPlayer(Player);
            if (!Test->TestNotNull(TEXT("LMB ignites the current held bomb"),Bomb)) return true;
            Test->TestTrue(TEXT("LMB press holds the bomb"),Bomb->IsHeld());
            Key(EKeys::LeftMouseButton,IE_Released);
            Test->TestTrue(TEXT("LMB release throws the same bomb"),Bomb->WasThrown() && !Bomb->IsHeld());
            Next(); return false;
        }
        if (Stage==8)
        {
            Test->TestTrue(TEXT("Ready bomb returns after throwing while the remote remains deployed"),Player->HasReadyBombPreview());
            return true;
        }
        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDBetaTutorialPresentationTest,"BlastDelivery.Redesign.CorridorCurrentPresentation",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDBetaTutorialPresentationTest::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/FiveSceneTutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDBetaTutorialTests::FCurrentPresentation>(this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
