#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "Editor.h"
#include "../BDJungle.h"
#include "../BDAlphaSession.h"
#include "../BDBomb.h"
#include "../BDCharacterMovement.h"
#include "../BDPlayerController.h"
#include "../BDThrowPreview.h"
#include "CanvasTypes.h"
#include "Engine/Canvas.h"
#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "RenderingThread.h"
#include "Slate/SceneViewport.h"
#include "TextureResource.h"
#include "UObject/StrongObjectPtr.h"

namespace BDJungleHUDTests
{
// Render the actual level's virtual DrawHUD dispatch, with a black background.
// This checks visible output without letting foliage, lighting, or animation
// create false positives in a whole-scene screenshot difference.
bool RenderHUD(UWorld* World, AHUD* HUD, TArray<FColor>& Pixels)
{
    FViewport* View=World->GetGameViewport()->Viewport;
    if (!View) return false;
    const FIntPoint Size=View->GetSizeXY();
    TStrongObjectPtr<UTextureRenderTarget2D> Target(NewObject<UTextureRenderTarget2D>());
    Target->ClearColor=FLinearColor::Black;
    Target->InitAutoFormat(Size.X,Size.Y);
    Target->UpdateResourceImmediate(true);
    FTextureRenderTargetResource* Resource=Target->GameThread_GetRenderTargetResource();
    FCanvas DrawCanvas(Resource,nullptr,World,World->GetFeatureLevel());
    DrawCanvas.Clear(FLinearColor::Black);
    TStrongObjectPtr<UCanvas> Canvas(NewObject<UCanvas>());
    Canvas->Init(Size.X,Size.Y,nullptr,&DrawCanvas);
    Canvas->Update();
    HUD->SetCanvas(Canvas.Get(),nullptr);
    HUD->DrawHUD();
    HUD->SetCanvas(nullptr,nullptr);
    DrawCanvas.Flush_GameThread();
    FlushRenderingCommands();
    return Resource->ReadPixels(Pixels);
}

int32 ChangedPixels(const TArray<FColor>& A,const TArray<FColor>& B)
{
    if (A.Num()!=B.Num() || A.IsEmpty()) return -1;
    int32 Count=0;
    for (int32 I=0;I<A.Num();++I)
        if (FMath::Abs(int32(A[I].R)-int32(B[I].R))>12
            || FMath::Abs(int32(A[I].G)-int32(B[I].G))>12
            || FMath::Abs(int32(A[I].B)-int32(B[I].B))>12) ++Count;
    return Count;
}

void Capture(UWorld* World,const TCHAR* Name)
{
    FViewport* View=World->GetGameViewport()->Viewport;
    TArray<FColor> Pixels;
    if (!View || !View->ReadPixels(Pixels)) return;
    const FString Folder=FPaths::ProjectSavedDir()/TEXT("Automation/JungleHUDShots");
    IFileManager::Get().MakeDirectory(*Folder,true);
    TArray64<uint8> PNG;
    const FIntPoint Size=View->GetSizeXY();
    FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,PNG);
    FFileHelper::SaveArrayToFile(PNG,*(Folder/Name));
}

class FCurrentGuides final : public IAutomationLatentCommand
{
    FAutomationTestBase* Test;
    int32 Stage=0;
    double Started=FPlatformTime::Seconds();
    uint64 Frame=GFrameCounter;
    TWeakObjectPtr<ABDBomb> Bomb;
    void Next() { ++Stage; Started=FPlatformTime::Seconds(); Frame=GFrameCounter; }
public:
    explicit FCurrentGuides(FAutomationTestBase* In):Test(In) {}
    bool Update() override
    {
        if (FPlatformTime::Seconds()-Started>25.)
        {
            Test->AddError(FString::Printf(TEXT("Jungle HUD timed out at stage %d"),Stage));
            return true;
        }
        UWorld* World=GEditor->PlayWorld;
        auto* Session=World ? World->GetGameInstance<UBDAlphaSession>() : nullptr;
        auto* PC=World ? Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(World,0)) : nullptr;
        if (!Session || !PC) return false;
        if (Stage==0) { Session->StartLevel(UBDAlphaSession::JungleLevelIndex); Next(); return false; }
        auto* Mode=World->GetAuthGameMode<ABDJungleGameMode>();
        auto* Player=Cast<ABDJungleCharacter>(PC->GetPawn());
        if (!Mode || !Player || Session->GetScreen()!=EBDAlphaScreen::Playing) return false;
        if (GFrameCounter<Frame+6 || FPlatformTime::Seconds()-Started<.4) return false;
        auto Key=[PC](FKey Code)
        {
            for (EInputEvent Event:{IE_Pressed,IE_Released})
            {
                PC->InputKey(FInputKeyEventArgs::CreateSimulated(Code,Event,Event==IE_Pressed ? 1.f : 0.f));
                PC->PlayerTick(1.f/120.f);
            }
        };
        auto Guides=[Session](bool Trajectory,bool Landing,bool Blast)
        {
            Session->SetFeature(TEXT("trajectory"),Trajectory);
            Session->SetFeature(TEXT("landingPoint"),Landing);
            Session->SetFeature(TEXT("blastPreview"),Blast);
        };
        if (Stage==1)
        {
            Test->TestTrue(TEXT("Jungle selects its level HUD"),PC->GetHUD() && PC->GetHUD()->IsA<ABDJungleHUD>());
            if (!Test->TestTrue(TEXT("Jungle HUD inherits current shared presentation"),PC->GetHUD() && PC->GetHUD()->IsA<ABDHUD>())) return true;
            Test->TestTrue(TEXT("Jungle keeps the current movement component"),Player->GetCharacterMovement()->IsA<UBDCharacterMovement>());
            World->GetGameViewport()->GetGameViewport()->SetFixedViewportSize(1280,800);
            // Test-only placement on the lower room's clear floor. Current
            // selection, charge, preview, and physics implementations stay live.
            Player->GetCharacterMovement()->StopMovementImmediately();
            Player->SetActorLocation(FVector(-620,330,95),false,nullptr,ETeleportType::TeleportPhysics);
            Player->FacePoint(FVector(900,330,95));
            FVector2D Aim;
            PC->ProjectWorldLocationToScreen(FVector(900,330,95),Aim);
            PC->SetMouseLocation(FMath::RoundToInt(Aim.X),FMath::RoundToInt(Aim.Y));
            for (TActorIterator<ABDWildMan> It(World);It;++It)
            {
                It->SetActorTickEnabled(false);
                It->GetCharacterMovement()->StopMovementImmediately();
                It->GetCharacterMovement()->SetComponentTickEnabled(false);
            }
            Session->SetFeature(TEXT("energyBar"),false);
            Session->SetFeature(TEXT("energyArc"),false);
            Session->SetFeature(TEXT("bombChargeEnergy"),false);
            Mode->SetSelectedBombType(Player,EBDBombType::Remote);
            Bomb=Mode->DrawBomb(Player);
            if (!Test->TestTrue(TEXT("Current C4 is held with no fuse deadline"),Bomb.IsValid() && Bomb->IsHeld() && !Bomb->HasTimedFuse())) return true;
            Guides(false,false,false);
            Next(); return false;
        }
        if (!Test->TestTrue(TEXT("Guide checks retain the same held bomb"),Bomb.IsValid() && Mode->GetBombForPlayer(Player)==Bomb.Get() && Bomb->IsHeld())) return true;
        if (Stage==2)
        {
            if (Bomb->GetChargeFraction()<.999f) return false;
            PC->SetActorTickEnabled(false);
            Player->SetActorTickEnabled(false);
            Player->GetCharacterMovement()->StopMovementImmediately();
            Player->GetCharacterMovement()->SetComponentTickEnabled(false);
            Bomb->SetActorTickEnabled(false);
            const FBDThrowPreview Preview=BDThrowPreview::Calculate(Bomb.Get(),Player);
            if (!Test->TestTrue(TEXT("Jungle's current throw preview hits the scene"),Preview.bHit && Preview.Points.Num()>4)) return true;
            Key(EKeys::G);
            Test->TestTrue(TEXT("G opens the shared tuning controls in Jungle"),Session->IsTuningVisible());
            TArray<FColor> Baseline,Visible,Disabled;
            if (!Test->TestTrue(TEXT("Jungle HUD renders to the observation canvas"),RenderHUD(World,PC->GetHUD(),Baseline))) return true;
            const FName Features[]={TEXT("trajectory"),TEXT("landingPoint"),TEXT("blastPreview")};
            for (FName Feature:Features)
            {
                Session->SetFeature(Feature,true);
                if (!Test->TestTrue(TEXT("Enabled guide renders"),RenderHUD(World,PC->GetHUD(),Visible))) return true;
                const int32 Added=ChangedPixels(Baseline,Visible);
                Test->AddInfo(FString::Printf(TEXT("Jungle %s adds %d HUD pixels"),*Feature.ToString(),Added));
                Test->TestTrue(*FString::Printf(TEXT("%s draws visible geometry through Jungle HUD"),*Feature.ToString()),Added>12);
                Session->SetFeature(Feature,false);
                if (!Test->TestTrue(TEXT("Disabled guide renders"),RenderHUD(World,PC->GetHUD(),Disabled))) return true;
                Test->TestEqual(*FString::Printf(TEXT("%s toggle removes its geometry"),*Feature.ToString()),ChangedPixels(Baseline,Disabled),0);
            }
            Key(EKeys::G);
            Test->TestFalse(TEXT("G closes tuning without releasing the bomb"),Session->IsTuningVisible());
            Next(); return false;
        }
        if (Stage==3) { Capture(World,TEXT("01-guides-off.png")); Guides(true,true,true); Next(); return false; }
        if (Stage==4) { Capture(World,TEXT("02-all-guides.png")); Guides(true,false,false); Next(); return false; }
        if (Stage==5) { Capture(World,TEXT("03-trajectory-only.png")); Guides(false,true,false); Next(); return false; }
        if (Stage==6) { Capture(World,TEXT("04-landing-only.png")); Guides(false,false,true); Next(); return false; }
        if (Stage==7)
        {
            Capture(World,TEXT("05-blast-only.png"));
            Guides(true,true,true);
            Key(EKeys::H);
            Test->TestFalse(TEXT("H still hides the shared HUD"),Session->IsHUDVisible());
            TArray<FColor> Hidden;
            if (Test->TestTrue(TEXT("Hidden HUD renders"),RenderHUD(World,PC->GetHUD(),Hidden)))
            {
                int32 Lit=0;
                for (const FColor& Pixel:Hidden) if (Pixel.R>12 || Pixel.G>12 || Pixel.B>12) ++Lit;
                Test->TestEqual(TEXT("Hidden HUD suppresses all guide geometry"),Lit,0);
            }
            Key(EKeys::H);
            Test->TestTrue(TEXT("H restores the shared HUD"),Session->IsHUDVisible());
            Test->TestEqual(TEXT("HUD settings preserve the selected C4 type"),Bomb->GetBombType(),EBDBombType::Remote);
            Test->TestEqual(TEXT("HUD settings preserve the current throw speed"),Bomb->GetProfile().ThrowSpeed,Mode->GetPhysicsSettings().ThrowSpeed);
            return true;
        }
        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDJungleHUDTest,"BlastDelivery.Redesign.JungleCurrentHUD",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDJungleHUDTest::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/JungleBananaTrap")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDJungleHUDTests::FCurrentGuides>(this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
