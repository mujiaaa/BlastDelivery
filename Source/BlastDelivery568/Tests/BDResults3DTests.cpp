#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "Editor.h"
#include "../BDAlphaSession.h"
#include "../BDAlphaPlayground.h"
#include "../BDGameMode.h"
#include "../BDBomb.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"
#include "Slate/SceneViewport.h"
#include "TextureResource.h"
#include "UObject/UObjectIterator.h"
#include "Kismet/GameplayStatics.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "UnrealClient.h"

namespace BDResults3DTests
{
TSharedPtr<SWidget> Find(const TSharedRef<SWidget>& W, FName Type, const FString& Text = FString())
{
    if (!W->GetVisibility().IsVisible()) return nullptr;
    if (W->GetType() == Type && (Text.IsEmpty()
        || (Type == FName(TEXT("STextBlock")) && StaticCastSharedRef<STextBlock>(W)->GetText().ToString() == Text))) return W;
    FChildren* C = W->GetChildren();
    for (int32 I = 0; I < C->Num(); ++I)
        if (auto Match = Find(C->GetChildAt(I), Type, Text)) return Match;
    return nullptr;
}

TSharedPtr<SWidget> ReplayButton(const TSharedRef<SWidget>& W)
{
    if (!W->GetVisibility().IsVisible()) return nullptr;
    if (W->GetType() == FName(TEXT("SButton")) && Find(W, TEXT("STextBlock"), TEXT("Replay"))) return W;
    FChildren* C = W->GetChildren();
    for (int32 I = 0; I < C->Num(); ++I)
        if (auto Match = ReplayButton(C->GetChildAt(I))) return Match;
    return nullptr;
}

USceneCaptureComponent2D* Capture()
{
    for (TObjectIterator<USceneCaptureComponent2D> It; It; ++It)
        if (IsValid(*It) && It->IsRegistered() && It->ComponentHasTag(TEXT("BDResults3D"))) return *It;
    return nullptr;
}

int32 VisibleSphereBodies(UWorld* Stage)
{
    int32 Count = 0;
    for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
        if (It->GetWorld() == Stage && It->IsRegistered() && It->IsVisible()
            && !It->IsA<UInstancedStaticMeshComponent>() && It->GetStaticMesh()
            && It->GetStaticMesh()->GetName() == TEXT("Sphere") && It->GetComponentScale().X > 1.f) ++Count;
    return Count;
}

class FResultsLifecycle final : public IAutomationLatentCommand
{
public:
    explicit FResultsLifecycle(FAutomationTestBase* In) : Test(In) {}
    virtual bool Update() override
    {
        UWorld* World = GEditor ? GEditor->PlayWorld : nullptr;
        auto* Session = World ? World->GetGameInstance<UBDAlphaSession>() : nullptr;
        auto* Mode = World ? World->GetAuthGameMode<ABDAlphaPlaygroundGameMode>() : nullptr;
        const double Now = FPlatformTime::Seconds();
        if (Now - Started > 45.)
        {
            Test->AddError(FString::Printf(TEXT("3D results lifecycle timed out at stage %d"), Stage));
            return true;
        }
        if (!World || !Session) return false;
        if (Stage == 0)
        {
            Session->StartPlayground();
            Stage = 1;
            return false;
        }
        if (!Mode || !Mode->IsRoomReady()) return false;
        const auto View = World->GetGameViewport() ? World->GetGameViewport()->GetGameViewportWidget() : nullptr;
        if (!View) return false;
        if (Stage == 1)
        {
            if (Session->GetScreen() != EBDAlphaScreen::Playing) return false;
            World->GetGameViewport()->GetGameViewport()->SetFixedViewportSize(1280, 720);
            Mode->BombsUsed = 12; Mode->ElapsedSeconds = 83; Mode->bCompleted = true;
            Stage = 2;
            return false;
        }
        if (Stage == 2)
        {
            if (Session->GetScreen() != EBDAlphaScreen::Results || !Capture()) return false;
            ResultStart = Now;
            PausedTime = World->GetTimeSeconds();
            GameplayBombs = BombCount(World);
            StarMask = Session->GetResultStarMask();
            Test->TestEqual(TEXT("Usage remains the recorded twelve throws"), Session->GetResultBombsUsed(), 12);
            Test->TestEqual(TEXT("Real score still awards the earned three stars"), StarMask, 7);
            Stage = 3;
        }
        if (Stage >= 3 && Stage <= 6)
        {
            const double Times[] = {.8, 2., 3.5, 6.5};
            const TCHAR* Names[] = {TEXT("01-falling-0.8s.png"), TEXT("02-pile-2s.png"), TEXT("03-fuses-bursts-3.5s.png"), TEXT("04-cleared-6.5s.png")};
            if (Now - ResultStart < Times[Stage - 3]) return false;
            USceneCaptureComponent2D* C = Capture();
            Test->AddInfo(FString::Printf(TEXT("Results3D sample stage=%d seconds=%.2f screen=%d revision=%d capture=%s"),
                Stage, Now - ResultStart, int32(Session->GetScreen()), Session->GetResultsRevision(), *GetNameSafe(C)));
            if (!Test->TestNotNull(TEXT("Results own an actual registered 3D scene capture"), C)) return true;
            Test->TestTrue(TEXT("Presentation scene is separate from the gameplay world"), C->GetWorld() != World && C->GetWorld()->WorldType == EWorldType::GamePreview);
            Test->TestTrue(TEXT("Completed gameplay remains paused while results animate"), UGameplayStatics::IsGamePaused(World));
            Test->TestEqual(TEXT("Presentation cannot advance paused gameplay time"), World->GetTimeSeconds(), PausedTime);
            Test->TestEqual(TEXT("Presentation cannot spawn real gameplay bombs"), BombCount(World), GameplayBombs);
            Test->TestEqual(TEXT("Presentation preserves usage"), Mode->BombsUsed, 12);
            Test->TestEqual(TEXT("Presentation preserves earned stars"), Session->GetResultStarMask(), StarMask);
            const auto Rain = Find(View.ToSharedRef(), TEXT("SAlphaResultsBombRain"));
            Test->TestTrue(TEXT("Foreground 3D layer cannot intercept menu clicks"), Rain && Rain->GetVisibility() == EVisibility::HitTestInvisible);
            if (Stage == 3 || Stage == 4)
            {
                Test->TestTrue(TEXT("Visible bombs use full-size real sphere meshes"), VisibleSphereBodies(C->GetWorld()) > 0);
                CheckPixels(C);
            }
            if (Stage == 6) Test->TestEqual(TEXT("Spent result spheres disappear after their fuses expire"), VisibleSphereBodies(C->GetWorld()), 0);
            Shot(View.ToSharedRef(), Names[Stage - 3]);
            ++Stage;
            if (Stage == 7)
            {
                if (!ClickReplay(View.ToSharedRef())) return true;
                PhaseStart = Now;
            }
            return false;
        }
        if (Stage == 7)
        {
            if (Session->GetScreen() != EBDAlphaScreen::Playing || Now - PhaseStart < .25) return false;
            Mode->BombsUsed = 12; Mode->ElapsedSeconds = 83; Mode->bCompleted = true;
            Stage = 8;
            return false;
        }
        if (Stage == 8)
        {
            if (Session->GetScreen() != EBDAlphaScreen::Results || !Capture()) return false;
            ResultStart = Now; Stage = 9;
            return false;
        }
        if (Stage == 9)
        {
            if (Now - ResultStart < .8) return false;
            Test->TestTrue(TEXT("Replay is exercised while 3D bombs are still falling"), Capture() && VisibleSphereBodies(Capture()->GetWorld()) > 0);
            if (!ClickReplay(View.ToSharedRef())) return true;
            Stage = 10; PhaseStart = Now;
            return false;
        }
        if (Stage == 10)
        {
            if (Session->GetScreen() != EBDAlphaScreen::Playing || Now - PhaseStart < .25) return false;
            Test->TestFalse(TEXT("Replay immediately resumes gameplay without waiting for the celebration"), UGameplayStatics::IsGamePaused(World));
            Test->TestNull(TEXT("Replay releases the old isolated capture"), Capture());
            Mode->BombsUsed = 0; Mode->ElapsedSeconds = 83; Mode->bCompleted = true;
            Stage = 11; PhaseStart = Now;
            return false;
        }
        if (Stage == 11)
        {
            if (Session->GetScreen() != EBDAlphaScreen::Results || Now - PhaseStart < .5) return false;
            Test->TestEqual(TEXT("Zero-use delivery preserves zero in results"), Session->GetResultBombsUsed(), 0);
            Test->TestNull(TEXT("Zero-use delivery allocates no pointless 3D scene or render target"), Capture());
            Test->TestTrue(TEXT("Stars and Replay remain present for a zero-bomb result"), Find(View.ToSharedRef(), TEXT("SAlphaResultsEffect")) && ReplayButton(View.ToSharedRef()));
            Shot(View.ToSharedRef(), TEXT("05-zero-bombs.png"));
            ClickReplay(View.ToSharedRef());
            return true;
        }
        return false;
    }

private:
    FAutomationTestBase* Test;
    int32 Stage = 0;
    int32 GameplayBombs = 0;
    int32 StarMask = 0;
    double PausedTime = 0;
    double Started = FPlatformTime::Seconds();
    double ResultStart = 0;
    double PhaseStart = 0;

    static int32 BombCount(UWorld* World)
    {
        int32 Count = 0;
        for (TActorIterator<ABDBomb> It(World); It; ++It) ++Count;
        return Count;
    }

    bool ClickReplay(const TSharedRef<SWidget>& View)
    {
        auto Button = ReplayButton(View);
        if (!Test->TestTrue(TEXT("Replay is an enabled real results button"), Button && Button->IsEnabled())) return false;
        auto& App = FSlateApplication::Get();
        FWidgetPath Path;
        if (!Test->TestTrue(TEXT("Replay has a live native Slate path"), App.GeneratePathToWidgetUnchecked(Button.ToSharedRef(), Path))) return false;
        const FGeometry G = Button->GetCachedGeometry();
        const FVector2D P = G.LocalToAbsolute(G.GetLocalSize() * .5);
        TSet<FKey> Keys; Keys.Add(EKeys::LeftMouseButton);
        const FPointerEvent Down(0, P, P, Keys, EKeys::LeftMouseButton, 0, FModifierKeysState());
        const bool bAllowed = App.GetHandleDeviceInputWhenApplicationNotActive();
        App.SetHandleDeviceInputWhenApplicationNotActive(true);
        Button->OnMouseEnter(G, Down);
        const FReply DownReply = Button->OnMouseButtonDown(G, Down);
        App.ProcessReply(Path, DownReply, &Path, &Down);
        Keys.Reset();
        const FPointerEvent Up(0, P, P, Keys, EKeys::LeftMouseButton, 0, FModifierKeysState());
        const FReply UpReply = Button->OnMouseButtonUp(G, Up);
        App.ProcessReply(Path, UpReply, &Path, &Up);
        App.SetHandleDeviceInputWhenApplicationNotActive(bAllowed);
        return Test->TestTrue(TEXT("Native mouse down/up activates Replay through the decoration"), DownReply.IsEventHandled() && UpReply.IsEventHandled());
    }

    void CheckPixels(USceneCaptureComponent2D* C)
    {
        if (!Test->TestNotNull(TEXT("Capture has a real render target"), C->TextureTarget.Get())) return;
        TArray<FLinearColor> Pixels;
        if (!Test->TestTrue(TEXT("3D scene produces readable HDR pixels"), C->TextureTarget->GameThread_GetRenderTargetResource()->ReadLinearColorPixels(Pixels))) return;
        int32 Opaque = 0, Transparent = 0, Lit = 0;
        for (int32 I = 0; I < Pixels.Num(); I += 4)
        {
            const FLinearColor& P = Pixels[I];
            if (P.A > .99f) ++Transparent; // capture stores inverse opacity
            if (P.A < .1f)
            {
                ++Opaque;
                if (P.R + P.G + P.B > .02f) ++Lit;
            }
        }
        Test->TestTrue(TEXT("Capture contains visible opaque sphere pixels"), Opaque > 500);
        Test->TestTrue(TEXT("Scene lighting produces color on the 3D mesh"), Lit > 500);
        Test->TestTrue(TEXT("Unused stage pixels stay transparent for the results UI"), Transparent > Pixels.Num() / 16);
    }

    void Shot(const TSharedRef<SWidget>& View, const TCHAR* Name)
    {
        TArray<FColor> Pixels;
        FIntVector Size = FIntVector::ZeroValue;
        if (!Test->TestTrue(TEXT("Composited results screenshot captured"), FSlateApplication::Get().TakeScreenshot(View, Pixels, Size))) return;
        for (FColor& P : Pixels) P.A = 255;
        TArray64<uint8> PNG;
        FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, PNG);
        const FString Folder = FPaths::ProjectSavedDir() / TEXT("Automation/Results3DShots");
        IFileManager::Get().MakeDirectory(*Folder, true);
        Test->TestTrue(TEXT("Result QA frame saved"), FFileHelper::SaveArrayToFile(PNG, *(Folder / Name)));
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDResults3DLifecycleTest, "BlastDelivery.Results3D.Lifecycle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDResults3DLifecycleTest::RunTest(const FString&)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/FiveSceneTutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDResults3DTests::FResultsLifecycle>(this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
