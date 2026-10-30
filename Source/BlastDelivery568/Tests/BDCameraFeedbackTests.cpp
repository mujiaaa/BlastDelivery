#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "Editor.h"
#include "../BDAlphaPlayground.h"
#include "../BDAlphaSession.h"
#include "../BDCameraFeedback.h"
#include "../BDPlayerController.h"
#include "../BDCharacter.h"
#include "../BDBomb.h"
#include "../BDVisuals.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Widgets/SWindow.h"
#include "Kismet/GameplayStatics.h"

namespace BDCameraFeedbackTests
{
void Capture(UWorld* World,const TCHAR* Name)
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("BDAlphaScreenshots")) || !World || !World->GetGameViewport()) return;
    const auto Window=World->GetGameViewport()->GetWindow();
    if (!Window.IsValid()) return;
    TArray<FColor> Pixels; FIntVector Size=FIntVector::ZeroValue;
    if (!FSlateApplication::Get().TakeScreenshot(Window.ToSharedRef(),Pixels,Size)) return;
    const FString Folder=FPaths::ProjectSavedDir()/TEXT("Automation/CameraFeedbackShots");
    IFileManager::Get().MakeDirectory(*Folder,true);
    TArray64<uint8> PNG; FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,PNG);
    FFileHelper::SaveArrayToFile(PNG,*(Folder/Name));
}
class FPresentation final : public IAutomationLatentCommand
{
    FAutomationTestBase* Test;
    int32 Stage=0;
    double Started=FPlatformTime::Seconds();
    uint64 Frame=GFrameCounter;
    FVector AimPoint=FVector::ZeroVector;
    TWeakObjectPtr<AStaticMeshActor> Wall;
    TWeakObjectPtr<UMaterialInterface> WallMaterial;
    float Width=0.f;
    void Next() { ++Stage; Started=FPlatformTime::Seconds(); Frame=GFrameCounter; }
    FVector Aim(ABDPlayerController* PC)
    {
        int32 W=0,H=0; PC->GetViewportSize(W,H);
        FVector Start,Direction;
        Test->TestTrue(TEXT("Stable aim projection is available"),
            PC->GetCameraFeedback()->DeprojectStableScreenPosition(FVector2D(W*.66,H*.58),Start,Direction));
        return Start+Direction*((100.f-Start.Z)/Direction.Z);
    }
public:
    explicit FPresentation(FAutomationTestBase* In):Test(In) {}
    bool Update() override
    {
        if (FPlatformTime::Seconds()-Started>25.) { Test->AddError(TEXT("Camera feedback timed out")); return true; }
        UWorld* World=GEditor->PlayWorld;
        auto* Session=World ? World->GetGameInstance<UBDAlphaSession>() : nullptr;
        auto* PC=World ? Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(World,0)) : nullptr;
        if (!Session || !PC) return false;
        if (Stage==0) { Session->StartPlayground(); Next(); return false; }
        auto* Game=World->GetAuthGameMode<ABDAlphaPlaygroundGameMode>();
        auto* Player=Cast<ABDCharacter>(PC->GetPawn());
        auto* Camera=Cast<ACameraActor>(PC->GetViewTarget());
        if (!Game || !Game->IsRoomReady() || !Player || !Camera) return false;
        auto* Feedback=PC->GetCameraFeedback();
        if (Stage==1)
        {
            Width=Camera->GetCameraComponent()->OrthoWidth;
            AimPoint=Aim(PC);
            Capture(World,TEXT("01-before-charge.png"));
            auto Settings=Game->GetPhysicsSettings();
            Settings.ChargeSeconds=.35f; Settings.bBombChargeEnergy=false;
            Game->ApplyPhysicsSettings(Settings);
            Game->SetSelectedBombType(Player,EBDBombType::Remote);
            Game->DrawBomb(Player);
            Next(); return false;
        }
        if (GFrameCounter<Frame+6 || FPlatformTime::Seconds()-Started<.6) return false;
        if (Stage==2)
        {
            Test->TestTrue(TEXT("Holding a charging bomb smoothly zooms the lens"),Feedback->GetZoomFraction()>.25f);
            Test->TestTrue(TEXT("Charge zoom is limited to a small part of room framing"),
                Camera->GetCameraComponent()->OrthoWidth>=Width*.944f && Camera->GetCameraComponent()->OrthoWidth<Width);
            Test->TestTrue(TEXT("Stationary screen aim does not drift when the lens zooms"),Aim(PC).Equals(AimPoint,.5f));
            Capture(World,TEXT("02-charge-zoom.png"));
            for (int32 I=0;I<20;++I) PC->NotifyExplosionFeedback(Player->GetActorLocation(),400.f,2.f);
            Test->TestTrue(TEXT("Many explosions cannot stack beyond the shake cap"),Feedback->GetShakeStrength()<=1.f);
            Test->TestTrue(TEXT("Nearby explosion produces a pulse"),Feedback->GetShakeStrength()>0.f);
            Test->TestTrue(TEXT("Explosion shake leaves intended aim stable"),Aim(PC).Equals(AimPoint,.5f));
            Game->CancelHeldBomb(Player);
            Next(); return false;
        }
        if (Stage==3)
        {
            Test->TestTrue(TEXT("Lens smoothly restores after releasing/cancelling"),Feedback->GetZoomFraction()<.15f);
            Test->TestEqual(TEXT("Shake ends promptly"),Feedback->GetShakeStrength(),0.f);
            auto Settings=Game->GetPhysicsSettings(); Settings.bCameraShake=false; Game->ApplyPhysicsSettings(Settings);
            PC->NotifyExplosionFeedback(Player->GetActorLocation(),400.f,2.f);
            Test->TestEqual(TEXT("Disabling shake blocks further pulses"),Feedback->GetShakeStrength(),0.f);
            // A decorative wall with no collision reproduces the room's visible
            // masonry, independently of the much taller hidden physical barrier.
            Wall=World->SpawnActor<AStaticMeshActor>();
            Wall->Tags.Add(TEXT("CameraFeedbackTestWall"));
            auto* Mesh=Wall->GetStaticMeshComponent();
            Mesh->SetMobility(EComponentMobility::Movable); BDVisuals::Shape(Mesh,TEXT("Cube"));
            BDVisuals::Tint(Mesh,FLinearColor(.35,.25,.18)); WallMaterial=Mesh->GetMaterial(0);
            Wall->SetActorScale3D(FVector(2,2,2));
            Wall->SetActorLocation(Player->GetActorLocation()+FVector(0,0,20)-Camera->GetActorForwardVector()*200.f);
            Next(); return false;
        }
        if (Stage==4)
        {
            if (Feedback->GetFadedWallCount()==0 && FPlatformTime::Seconds()-Started<2.) return false;
            Test->TestTrue(TEXT("Visible wall obstructing player fades"),Feedback->GetFadedWallCount()>0);
            Test->TestTrue(TEXT("Occlusion uses an actual transparent replacement material"),Wall->GetStaticMeshComponent()->GetMaterial(0)!=WallMaterial.Get());
            Test->TestTrue(TEXT("Readability leaves collision unchanged"),Wall->GetStaticMeshComponent()->GetCollisionEnabled()==ECollisionEnabled::NoCollision);
            Capture(World,TEXT("03-occluding-wall-faded.png"));
            auto Settings=Game->GetPhysicsSettings(); Settings.bOcclusionFade=false; Game->ApplyPhysicsSettings(Settings);
            Next(); return false;
        }
        if (Stage==5)
        {
            if (Feedback->GetFadedWallCount()>0 && FPlatformTime::Seconds()-Started<2.) return false;
            Test->TestEqual(TEXT("Leaving occlusion restores every original material"),Wall->GetStaticMeshComponent()->GetMaterial(0),WallMaterial.Get());
            Test->TestEqual(TEXT("No faded state remains"),Feedback->GetFadedWallCount(),0);
            Capture(World,TEXT("04-wall-restored.png"));
            Wall->Destroy(); return true;
        }
        return false;
    }
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDCameraFeedbackTest,"BlastDelivery.Presentation.CameraAndOcclusion",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDCameraFeedbackTest::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDCameraFeedbackTests::FPresentation>(this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
