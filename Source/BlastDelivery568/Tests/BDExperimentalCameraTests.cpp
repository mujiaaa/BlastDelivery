#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "Editor.h"
#include "../BDAlphaPlayground.h"
#include "../BDAlphaSession.h"
#include "../BDBomb.h"
#include "../BDCharacter.h"
#include "../BDPlayerController.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Widgets/SWindow.h"

namespace BDExperimentalCameraTests
{
void Capture(UWorld* World,const TCHAR* Name)
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("BDAlphaScreenshots")) || !World || !World->GetGameViewport()) return;
    const auto Window=World->GetGameViewport()->GetWindow();
    if (!Window.IsValid()) return;
    TArray<FColor> Pixels;
    FIntVector Size=FIntVector::ZeroValue;
    if (!FSlateApplication::Get().TakeScreenshot(Window.ToSharedRef(),Pixels,Size)) return;
    const FString Folder=FPaths::ProjectSavedDir()/TEXT("Automation/ExperimentalShots");
    IFileManager::Get().MakeDirectory(*Folder,true);
    TArray64<uint8> PNG;
    FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,PNG);
    FFileHelper::SaveArrayToFile(PNG,*(Folder/Name));
}

class FCameras final : public IAutomationLatentCommand
{
    FAutomationTestBase* Test;
    int32 Stage=0;
    double Started=FPlatformTime::Seconds();
    uint64 Frame=GFrameCounter;
    TWeakObjectPtr<ACameraActor> OriginalCamera;
    FTransform OriginalTransform;
    float OriginalOrthoWidth=0.f;
    TWeakObjectPtr<UWorld> PreviousWorld;
    void Next() { ++Stage; Started=FPlatformTime::Seconds(); Frame=GFrameCounter; }
public:
    explicit FCameras(FAutomationTestBase* In):Test(In) {}
    bool Update() override
    {
        if (FPlatformTime::Seconds()-Started>25.)
        {
            Test->AddError(FString::Printf(TEXT("Experimental camera test timed out at stage %d"),Stage));
            return true;
        }
        UWorld* World=GEditor->PlayWorld;
        auto* Session=World ? World->GetGameInstance<UBDAlphaSession>() : nullptr;
        auto* PC=World ? Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(World,0)) : nullptr;
        if (!Session || !PC) return false;
        auto* Game=World->GetAuthGameMode<ABDAlphaPlaygroundGameMode>();
        auto* Player=Cast<ABDCharacter>(PC->GetPawn());
        auto Key=[PC](FKey Code)
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Code,IE_Pressed,1.f));
            PC->PlayerTick(PC->IsPaused() ? 0.f : 1.f/120.f);
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Code,IE_Released,0.f));
            PC->PlayerTick(PC->IsPaused() ? 0.f : 1.f/120.f);
        };
        if (Stage==0)
        {
            Session->StartPlayground(); Next(); return false;
        }
        if (!Game || !Game->IsRoomReady() || !Player) return false;
        if (Stage==1)
        {
            OriginalCamera=Cast<ACameraActor>(PC->GetViewTarget());
            if (!Test->TestTrue(TEXT("Default view is the original room camera"),OriginalCamera.IsValid())) return true;
            OriginalTransform=OriginalCamera->GetActorTransform();
            OriginalOrthoWidth=OriginalCamera->GetCameraComponent()->OrthoWidth;
            Test->TestEqual(TEXT("Every level starts overhead"),PC->GetCameraViewIndex(),0);
            Key(EKeys::Two);
            Test->TestTrue(TEXT("2 selects impact bombs"),Game->GetSelectedBombType(Player)==EBDBombType::Impact);
            Key(EKeys::Three);
            Test->TestTrue(TEXT("3 selects remote bombs"),Game->GetSelectedBombType(Player)==EBDBombType::Remote);
            Key(EKeys::One);
            Test->TestTrue(TEXT("1 restores timed bombs"),Game->GetSelectedBombType(Player)==EBDBombType::Timed);
            Session->TogglePause();
            Key(EKeys::C); Key(EKeys::Three);
            Test->TestEqual(TEXT("Paused C cannot change camera"),PC->GetCameraViewIndex(),0);
            Test->TestTrue(TEXT("Paused selection cannot change equipment"),Game->GetSelectedBombType(Player)==EBDBombType::Timed);
            Session->Resume();
            Session->SetScreen(EBDAlphaScreen::MainMenu);
            Key(EKeys::C); Key(EKeys::Two);
            Test->TestEqual(TEXT("Main-menu interaction keeps its existing camera"),PC->GetCameraViewIndex(),0);
            Test->TestTrue(TEXT("Main-menu number keys cannot change equipment"),Game->GetSelectedBombType(Player)==EBDBombType::Timed);
            Session->SetScreen(EBDAlphaScreen::Playing);
            // A safe held remote bomb makes the eye-level silhouette visible
            // without imposing a fuse deadline on offscreen capture latency.
            Key(EKeys::Three);
            Game->DrawBomb(Player);
            Next(); return false;
        }
        if (GFrameCounter<Frame+4 || FPlatformTime::Seconds()-Started<.3) return false;
        if (Stage==2)
        {
            Capture(World,TEXT("camera-0-overhead.png"));
            Key(EKeys::C);
            Test->TestEqual(TEXT("First C chooses behind-character perspective"),PC->GetCameraViewIndex(),1);
            auto* Camera=Cast<ACameraActor>(PC->GetViewTarget());
            if (!Test->TestNotNull(TEXT("Perspective camera exists"),Camera)) return true;
            Test->TestTrue(TEXT("Third-person view uses perspective"),Camera->GetCameraComponent()->ProjectionMode==ECameraProjectionMode::Perspective);
            Test->TestTrue(TEXT("Third-person position is behind player"),FVector::DotProduct(Camera->GetActorLocation()-Player->GetActorLocation(),Player->GetActorForwardVector())<0.f);
            Test->TestFalse(TEXT("Player remains visible in third person"),PC->HiddenActors.Contains(Player));
            Test->TestFalse(TEXT("Perspective mouse look hides the cursor"),PC->bShowMouseCursor);
            Test->TestTrue(TEXT("Perspective mouse look captures without holding a button"),
                World->GetGameViewport()->GetMouseCaptureMode()==EMouseCaptureMode::CapturePermanently_IncludingInitialMouseDown);
            Key(EKeys::G);
            Test->TestTrue(TEXT("G opens tuning and restores a usable cursor"),Session->IsTuningVisible() && PC->bShowMouseCursor);
            Test->TestTrue(TEXT("Tuning restores the existing UI capture mode"),
                World->GetGameViewport()->GetMouseCaptureMode()==EMouseCaptureMode::CaptureDuringMouseDown);
            Key(EKeys::G);
            Test->TestTrue(TEXT("Closing tuning resumes captured mouse look"),!Session->IsTuningVisible() && !PC->bShowMouseCursor
                && World->GetGameViewport()->GetMouseCaptureMode()==EMouseCaptureMode::CapturePermanently_IncludingInitialMouseDown);
            Session->TogglePause();
            Test->TestTrue(TEXT("Pause restores the cursor and UI input"),PC->bShowMouseCursor
                && World->GetGameViewport()->GetMouseCaptureMode()==EMouseCaptureMode::CaptureDuringMouseDown);
            Session->Resume();
            Test->TestTrue(TEXT("Resume restores continuous mouse look"),!PC->bShowMouseCursor
                && World->GetGameViewport()->GetMouseCaptureMode()==EMouseCaptureMode::CapturePermanently_IncludingInitialMouseDown);
            Next(); return false;
        }
        if (Stage==3)
        {
            Capture(World,TEXT("camera-1-third-person.png"));
            Key(EKeys::C);
            Test->TestEqual(TEXT("Second C chooses first person"),PC->GetCameraViewIndex(),2);
            Test->TestTrue(TEXT("First person hides only the local body"),PC->HiddenActors.Contains(Player));
            Test->TestFalse(TEXT("Held bomb is visible in first person"),PC->HiddenActors.Contains(Game->GetBombForPlayer(Player)));
            const FVector Relative=PC->GetViewTarget()->GetActorLocation()-Player->GetActorLocation();
            Test->TestTrue(TEXT("First-person camera is at face height"),Relative.Z>20.f && Relative.Z<110.f);
            Next(); return false;
        }
        if (Stage==4)
        {
            Capture(World,TEXT("camera-2-first-person.png"));
            Key(EKeys::C);
            Test->TestEqual(TEXT("Third C returns to overhead"),PC->GetCameraViewIndex(),0);
            Test->TestEqual(TEXT("Original camera actor is restored"),PC->GetViewTarget(),static_cast<AActor*>(OriginalCamera.Get()));
            Test->TestTrue(TEXT("Original overhead transform remains exact"),OriginalCamera->GetActorTransform().Equals(OriginalTransform));
            const float ReturnWidth=OriginalCamera->GetCameraComponent()->OrthoWidth;
            Test->TestTrue(TEXT("Original framing remains bounded while the held bomb receives subtle charge zoom"),
                ReturnWidth<=OriginalOrthoWidth+.1f && ReturnWidth>=OriginalOrthoWidth*.944f);
            Test->TestFalse(TEXT("Returning overhead restores player visibility"),PC->HiddenActors.Contains(Player));
            Test->TestTrue(TEXT("Returning overhead restores the original cursor and input mode"),PC->bShowMouseCursor
                && World->GetGameViewport()->GetMouseCaptureMode()==EMouseCaptureMode::CaptureDuringMouseDown);
            Key(EKeys::C); Key(EKeys::C);
            PreviousWorld=World;
            Session->Replay(); Next(); return false;
        }
        if (Stage==5)
        {
            if (World==PreviousWorld.Get()) return false;
            Test->TestEqual(TEXT("Replay resets experimental camera to overhead"),PC->GetCameraViewIndex(),0);
            Test->TestFalse(TEXT("Replayed player is visible"),PC->HiddenActors.Contains(Player));
            Test->TestTrue(TEXT("Replay resets equipment to timed bomb"),Game->GetSelectedBombType(Player)==EBDBombType::Timed);
            return true;
        }
        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDExperimentalCameraTest,"BlastDelivery.Experiments.CameraViewsAndSelection",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDExperimentalCameraTest::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDExperimentalCameraTests::FCameras>(this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
