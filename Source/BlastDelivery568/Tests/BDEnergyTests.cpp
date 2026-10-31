#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "Editor.h"
#include "../BDAlphaPlayground.h"
#include "../BDAlphaSession.h"
#include "../BDBomb.h"
#include "../BDCharacter.h"
#include "../BDCrate.h"
#include "../BDPlayerController.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "UnrealClient.h"
#include "Widgets/SWindow.h"

namespace BDEnergyTests
{
// Real input, actor ticks, and Chaos contacts are used below. Teleports only
// establish repeatable empty-floor fixtures; no push force is called by a test.
void Capture(UWorld* World, const TCHAR* Name)
{
    if (!FParse::Param(FCommandLine::Get(), TEXT("BDAlphaScreenshots")) || !World->GetGameViewport()) return;
    auto Window = World->GetGameViewport()->GetWindow();
    TArray<FColor> Pixels;
    FIntVector Size = FIntVector::ZeroValue;
    if (!Window.IsValid() || !FSlateApplication::Get().TakeScreenshot(Window.ToSharedRef(), Pixels, Size)) return;
    const FString Folder = FPaths::ProjectSavedDir() / TEXT("Automation/EnergyShots");
    IFileManager::Get().MakeDirectory(*Folder, true);
    TArray64<uint8> PNG;
    FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, PNG);
    FFileHelper::SaveArrayToFile(PNG, *(Folder / Name));
}
TSharedPtr<SWidget> FindTag(const TSharedRef<SWidget>& Widget, FName Tag)
{
    if (!Widget->GetVisibility().IsVisible()) return nullptr;
    if (Widget->GetTag() == Tag) return Widget;
    FChildren* Children = Widget->GetChildren();
    for (int32 I = 0; I < Children->Num(); ++I)
        if (auto Found = FindTag(Children->GetChildAt(I), Tag)) return Found;
    return nullptr;
}
int32 EnergyBarPixels(UWorld* World)
{
    FViewport* View = World && World->GetGameViewport() ? World->GetGameViewport()->Viewport : nullptr;
    TArray<FColor> Pixels;
    if (!View || !View->ReadPixels(Pixels)) return -1;
    const FIntPoint Size = View->GetSizeXY();
    const float Scale = FMath::Clamp(FMath::Min(Size.X / 1280.f, Size.Y / 800.f), .6f, 1.5f);
    // Sample only the primary player's fixed bottom-center HUD row. Background
    // floor/backdrop are gold/blue; the flat mint fill is greener than both R/B.
    const int32 Left = FMath::FloorToInt(Size.X * .5f - 140.f * Scale);
    const int32 Top = FMath::FloorToInt(Size.Y * .89f);
    int32 Count = 0;
    for (int32 Y = Top; Y < Top + FMath::CeilToInt(7.f * Scale); ++Y)
        for (int32 X = Left; X < Left + FMath::CeilToInt(280.f * Scale); ++X)
        {
            if (X < 0 || Y < 0 || X >= Size.X || Y >= Size.Y || !Pixels.IsValidIndex(Y * Size.X + X)) continue;
            const FColor& C = Pixels[Y * Size.X + X];
            if (int32(C.G) > int32(C.R) + 18 && int32(C.G) > int32(C.B) + 12) ++Count;
        }
    return Count;
}
struct FFixture
{
    FAutomationTestBase* Test;
    UWorld* World = nullptr;
    ABDAlphaPlaygroundGameMode* Mode = nullptr;
    ABDPlayerController* PC = nullptr;
    ABDCharacter* Player = nullptr;
    UBDAlphaSession* Session = nullptr;
    TWeakObjectPtr<ABDBomb> Bomb;
    bool Failed = false;
    float Mark = 0.f, Energy = 0.f, Charge = 0.f, Fuse = 0.f;
    FVector Position = FVector::ZeroVector;
    double RealMark = 0.;
    int32 VisibleBarPixels = 0;
    explicit FFixture(FAutomationTestBase* In) : Test(In) {}
    void Refresh()
    {
        World = GEditor->PlayWorld;
        Session = World ? World->GetGameInstance<UBDAlphaSession>() : nullptr;
        Mode = World ? World->GetAuthGameMode<ABDAlphaPlaygroundGameMode>() : nullptr;
        PC = World ? Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(World, 0)) : nullptr;
        Player = PC ? Cast<ABDCharacter>(PC->GetPawn()) : nullptr;
    }
    bool Ready() const { return Mode && Mode->IsRoomReady() && Mode->Crate && PC && Player && Session; }
    bool Require(bool Value, const TCHAR* Message)
    {
        if (!Test->TestTrue(Message, Value)) Failed = true;
        return Value;
    }
    bool LiveBomb() { return Require(Bomb.IsValid() && !Bomb->IsActorBeingDestroyed(), TEXT("Observation uses a live bomb")); }
    void Key(FKey Key, EInputEvent Event)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key, Event, Event == IE_Released ? 0.f : 1.f));
        PC->PlayerTick(PC->IsPaused() ? 0.f : 1.f / 120.f);
    }
    void ClearBombs()
    {
        Key(EKeys::LeftMouseButton, IE_Released);
        PC->ResetBombInput();
        for (TActorIterator<ABDBomb> It(World); It; ++It) It->Destroy();
        Bomb.Reset();
    }
    void PlacePlayer(FVector At = FVector(-700, 350, 95))
    {
        Key(EKeys::D, IE_Released);
        Player->MoveInRoom(FVector2D::ZeroVector);
        Player->GetCharacterMovement()->StopMovementImmediately();
        Player->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
        Player->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
        Player->FacePoint(At + FVector(400, 0, 0));
        FVector2D Screen;
        if (PC->ProjectWorldLocationToScreen(At + FVector(400, 0, 0), Screen))
            PC->SetMouseLocation(FMath::RoundToInt(Screen.X), FMath::RoundToInt(Screen.Y));
    }
    void PlaceCrate(FVector At = FVector(-450, 350, 61))
    {
        Mode->Crate->Mesh->SetSimulatePhysics(true);
        Mode->Crate->SetActorLocationAndRotation(At, FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
        Mode->Crate->Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector);
        Mode->Crate->Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
        Mode->Crate->Mesh->SetSimulatePhysics(false);
        Position = At;
    }
    void PressBomb()
    {
        Mode->SetSelectedBombType(Player, EBDBombType::Timed);
        Key(EKeys::LeftMouseButton, IE_Pressed);
        Bomb = Mode->GetBombForPlayer(Player);
        if (LiveBomb()) Require(Bomb->GetHolder() == Player, TEXT("LMB actually holds the bomb"));
    }
    void MarkNow() { Mark = World->GetTimeSeconds(); RealMark = FPlatformTime::Seconds(); }
    bool After(float Seconds) const { return World->GetTimeSeconds() - Mark >= Seconds; }
};
class FBoot final : public IAutomationLatentCommand
{
    TSharedRef<FFixture> F;
    bool Requested = false;
    double Started = FPlatformTime::Seconds();
public:
    explicit FBoot(TSharedRef<FFixture> In) : F(In) {}
    bool Update() override
    {
        F->Refresh();
        if (!Requested && F->World && F->Session) { Requested = true; F->Session->StartPlayground(); }
        if (Requested && F->Ready()) return true;
        if (FPlatformTime::Seconds() - Started > 25.) { F->Require(false, TEXT("Energy fixture opens Playground")); return true; }
        return false;
    }
};
using FAction = TFunction<void(FFixture&)>;
using FCondition = TFunction<bool(FFixture&)>;
class FStep final : public IAutomationLatentCommand
{
    TSharedRef<FFixture> F;
    FString Name;
    FAction Begin;
    FCondition Until;
    bool Entered = false;
    double Started = FPlatformTime::Seconds();
public:
    FStep(TSharedRef<FFixture> In, const TCHAR* Label, FAction Action, FCondition Condition)
        : F(In), Name(Label), Begin(MoveTemp(Action)), Until(MoveTemp(Condition)) {}
    bool Update() override
    {
        if (F->Failed) return true;
        F->Refresh();
        if (!Entered && F->Ready())
        {
            Entered = true; Started = FPlatformTime::Seconds(); F->MarkNow();
            F->Test->AddInfo(Name); if (Begin) Begin(*F);
        }
        if (F->Failed || (Entered && F->Ready() && Until(*F))) return true;
        if (FPlatformTime::Seconds() - Started > 12.)
        { F->Test->AddError(TEXT("Energy test timed out: ") + Name); F->Failed = true; return true; }
        return false;
    }
};
void Step(TSharedRef<FFixture> F, const TCHAR* Name, FAction Begin, FCondition Until = [](FFixture&) { return true; })
{
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FStep>(F, Name, MoveTemp(Begin), MoveTemp(Until)));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDEnergyChargeTest, "BlastDelivery.Energy.ChargeRecoveryAndPresentation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDEnergyChargeTest::RunTest(const FString& Parameters)
{
    using namespace BDEnergyTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    const auto F = MakeShared<FFixture>(this);
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FBoot>(F));
    Step(F, TEXT("Real held charge spends energy and stops growing when empty"), [](FFixture& X)
    {
        X.ClearBombs(); X.Session->ResetTuning(); X.PlacePlayer(); X.PlaceCrate(FVector(-500, -400, 61));
        X.Session->SetParameter(TEXT("EnergyCapacity"), 25.f);
        X.Session->SetParameter(TEXT("EnergyRegenRate"), 0.f);
        X.Session->SetParameter(TEXT("BombChargeEnergyPerSecond"), 80.f);
        X.Session->SetParameter(TEXT("FuseSeconds"), 8.f);
        X.Session->SetFeature(TEXT("fastFuse"), false);
        X.PressBomb();
    }, [](FFixture& X)
    {
        if (!X.LiveBomb()) return true;
        if (X.Player->GetEnergy() > .01f) return false;
        X.Charge = X.Bomb->GetChargeFraction(); X.Fuse = X.Bomb->GetRemainingFuse();
        X.Test->TestTrue(TEXT("A limited pool yields a real partial charge, not a free full charge"), X.Charge > .02f && X.Charge < .3f);
        return true;
    });
    Step(F, TEXT("An empty pool still burns the held fuse"), {}, [](FFixture& X)
    {
        if (!X.LiveBomb()) return true;
        if (!X.After(.3f)) return false;
        X.Test->TestTrue(TEXT("Exhausted holding keeps the previously paid charge"), FMath::IsNearlyEqual(X.Bomb->GetChargeFraction(), X.Charge, .001f));
        X.Test->TestTrue(TEXT("Energy exhaustion does not freeze the fuse"), X.Bomb->GetRemainingFuse() < X.Fuse - .2f);
        X.Fuse = X.Bomb->GetRemainingFuse(); X.Energy = X.Player->GetEnergy();
        X.Session->TogglePause();
        return true;
    });
    Step(F, TEXT("Pause freezes the resource and the live bomb"), {}, [](FFixture& X)
    {
        if (FPlatformTime::Seconds() - X.RealMark < .3) return false;
        if (!X.LiveBomb()) return true;
        X.Test->TestTrue(TEXT("Pause does not drain energy or burn the held fuse"),
            FMath::IsNearlyEqual(X.Player->GetEnergy(), X.Energy, .001f) && FMath::IsNearlyEqual(X.Bomb->GetRemainingFuse(), X.Fuse, .001f));
        X.Session->Resume();
        X.Key(EKeys::LeftMouseButton, IE_Released);
        X.Test->TestTrue(TEXT("An exhausted courier can still release the same charged bomb"), X.Bomb->WasThrown() && !X.Bomb->IsHeld());
        const float Fuse = X.Bomb->GetRemainingFuse();
        X.Bomb->SetActorLocation(X.Player->GetBombPosition(), false, nullptr, ETeleportType::TeleportPhysics);
        X.Test->TestTrue(TEXT("The exhausted courier can catch the same live bomb"), X.Bomb->TryPickup(X.Player));
        X.Test->TestTrue(TEXT("Catching neither refreshes fuse nor erases paid charge"),
            FMath::IsNearlyEqual(X.Bomb->GetRemainingFuse(), Fuse, .001f) && FMath::IsNearlyEqual(X.Bomb->GetChargeFraction(), X.Charge, .001f));
        X.ClearBombs();
        X.Session->SetParameter(TEXT("EnergyRegenDelay"), 1.5f);
        X.Session->SetParameter(TEXT("EnergyRegenRate"), 20.f);
        return true;
    });
    Step(F, TEXT("Recovery respects its delay after use"), {}, [](FFixture& X)
    {
        if (!X.After(.2f)) return false;
        X.Test->TestTrue(TEXT("The pool does not immediately refill after releasing a bomb"), X.Player->GetEnergy() < .1f);
        return true;
    });
    Step(F, TEXT("Idle recovery and live capacity tuning preserve resource meaning"), {}, [](FFixture& X)
    {
        if (X.Player->GetEnergy() < 10.f) return false;
        const float Fraction = X.Player->GetEnergyFraction();
        X.Session->SetParameter(TEXT("EnergyCapacity"), 200.f);
        X.Test->TestTrue(TEXT("Changing capacity preserves the current fraction rather than refilling"), FMath::IsNearlyEqual(X.Player->GetEnergyFraction(), Fraction, .001f));
        X.Session->SetParameter(TEXT("EnergyRegenRate"), 0.f);
        X.Energy = X.Player->GetEnergy();
        X.Session->SetFeature(TEXT("bombChargeEnergy"), false);
        X.Session->SetParameter(TEXT("ChargeSeconds"), .4f);
        X.Session->SetParameter(TEXT("PowerChargeSeconds"), .4f);
        X.PressBomb();
        return true;
    });
    Step(F, TEXT("Disabling charge cost restores the original charging behavior"), {}, [](FFixture& X)
    {
        if (!X.LiveBomb()) return true;
        if (X.Bomb->GetChargeFraction() < .999f) return false;
        X.Test->TestTrue(TEXT("Cost-off charging reaches full power without spending energy"), FMath::IsNearlyEqual(X.Player->GetEnergy(), X.Energy, .001f));
        X.Session->SetParameter(TEXT("EnergyRegenDelay"), 0.f);
        X.Session->SetParameter(TEXT("EnergyRegenRate"), 20.f);
        return true;
    });
    Step(F, TEXT("Cost-off bomb holding does not block recovery from other energy use"), {}, [](FFixture& X)
    {
        if (!X.LiveBomb()) return true;
        if (!X.After(.2f)) return false;
        X.Test->TestTrue(TEXT("Recovery continues while holding when the charging experiment is disabled"),
            X.Player->GetEnergy() > X.Energy + 2.f);
        X.Session->SetFeature(TEXT("bombChargeEnergy"), true);
        X.Energy = X.Player->GetEnergy();
        return true;
    });
    Step(F, TEXT("Full charge neither spends extra energy nor regenerates while held"), {}, [](FFixture& X)
    {
        if (!X.LiveBomb()) return true;
        if (!X.After(.3f)) return false;
        X.Test->TestTrue(TEXT("Full-charge holding keeps resource steady"), FMath::IsNearlyEqual(X.Player->GetEnergy(), X.Energy, .001f));
        Capture(X.World, TEXT("01-energy-horizontal.png"));
        X.Session->SetFeature(TEXT("energyBar"), false); X.Session->SetFeature(TEXT("energyArc"), true);
        return true;
    });
    Step(F, TEXT("Arc presentation and Energy tab are independently available"), {}, [](FFixture& X)
    {
        if (!X.After(.2f)) return false;
        Capture(X.World, TEXT("02-energy-arc.png"));
        X.Test->TestTrue(TEXT("HUD shape can change without changing gameplay experiment toggles"),
            !X.Session->GetFeature(TEXT("energyBar")) && X.Session->GetFeature(TEXT("energyArc"))
            && X.Session->GetFeature(TEXT("slowCratePush")) && X.Session->GetFeature(TEXT("bombChargeEnergy")));
        X.Session->TuningTab = 3;
        X.Key(EKeys::G, IE_Pressed); X.Key(EKeys::G, IE_Released);
        return true;
    });
    Step(F, TEXT("G opens the actual experiment controls"), {}, [](FFixture& X)
    {
        if (FPlatformTime::Seconds() - X.RealMark < .3) return false;
        X.Require(X.Session->IsTuningVisible(), TEXT("The normal G shortcut opens tuning"));
        auto Window = X.World->GetGameViewport()->GetWindow();
        if (X.Require(Window.IsValid(), TEXT("The tuning panel has a live Slate window")))
            for (const TCHAR* Id : {TEXT("slowCratePush"), TEXT("bombChargeEnergy"), TEXT("energyBar"), TEXT("energyArc")})
                X.Test->TestTrue(TEXT("Energy experiment has its visible checkbox: ") + FString(Id),
                    FindTag(Window.ToSharedRef(), FName(*FString::Printf(TEXT("AlphaFeature.%s"), Id))).IsValid());
        Capture(X.World, TEXT("03-energy-tuning.png"));
        X.Key(EKeys::G, IE_Pressed); X.Key(EKeys::G, IE_Released);
        X.ClearBombs(); X.Session->SetParameter(TEXT("EnergyRegenRate"), 0.f);
        X.Player->ConsumeBombChargeTime(100.f);
        X.Player->Respawn();
        return true;
    });
    Step(F, TEXT("Individual respawn restores a full energy pool"), {}, [](FFixture& X)
    {
        if (X.Player->IsRecovering()) return false;
        X.Test->TestTrue(TEXT("A respawn restores energy without a level reset"),
            X.Player->GetEnergyFraction() > .999f && X.Session->GetCurrentLevelIndex() == UBDAlphaSession::PlaygroundLevelIndex);
        return true;
    });
    Step(F, TEXT("A used energy bar appears at fixed screen-bottom coordinates"), [](FFixture& X)
    {
        X.Session->SetFeature(TEXT("energyBar"), true); X.Session->SetFeature(TEXT("energyArc"), false);
        X.Player->ConsumeBombChargeTime(.6f);
    }, [](FFixture& X)
    {
        if (!X.After(.15f)) return false;
        X.VisibleBarPixels = EnergyBarPixels(X.World);
        X.Test->TestTrue(TEXT("The horizontal fill renders at screen bottom rather than above the courier"), X.VisibleBarPixels > 80);
        Capture(X.World, TEXT("05-energy-screen-bottom.png"));
        X.Session->SetParameter(TEXT("EnergyRegenDelay"), 0.f);
        X.Session->SetParameter(TEXT("EnergyRegenRate"), 100.f);
        return true;
    });
    Step(F, TEXT("Recovery fills the bar before its idle fade"), {}, [](FFixture& X)
    {
        if (X.Player->GetEnergyFraction() < .9999f) return false;
        return true;
    });
    Step(F, TEXT("A full inactive bar fades away without toggling the feature"), {}, [](FFixture& X)
    {
        if (!X.After(1.8f)) return false;
        const int32 HiddenBarPixels = EnergyBarPixels(X.World);
        X.Test->TestTrue(TEXT("Full-idle opacity removes the lower bar while its checkbox stays enabled"),
            HiddenBarPixels >= 0 && HiddenBarPixels < X.VisibleBarPixels / 5 && X.Session->GetFeature(TEXT("energyBar")));
        Capture(X.World, TEXT("06-energy-full-idle-faded.png"));
        X.Session->ResetTuning(); return true;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDEnergyPushTest, "BlastDelivery.Energy.PhysicalPushAndBlast",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDEnergyPushTest::RunTest(const FString& Parameters)
{
    using namespace BDEnergyTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    const auto F = MakeShared<FFixture>(this);
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FBoot>(F));
    Step(F, TEXT("Walking into an offset face slowly nudges and turns the actual crate"), [](FFixture& X)
    {
        X.ClearBombs(); X.Session->ResetTuning();
        X.Session->SetParameter(TEXT("EnergyRegenRate"), 0.f);
        X.Session->SetParameter(TEXT("CratePushEnergyPerSecond"), 10.f);
        X.PlaceCrate(); X.PlacePlayer(FVector(-552, 385, 95));
        X.Energy = X.Player->GetEnergy();
        X.Key(EKeys::D, IE_Pressed);
    }, [](FFixture& X)
    {
        if (!X.After(.9f)) return false;
        const FVector Delta = X.Mode->Crate->GetActorLocation() - X.Position;
        X.Test->AddInfo(FString::Printf(TEXT("Push sample: elapsed=%.3fs start=%s current=%s delta=%s speed=%.2fcm/s yaw=%.2fdeg courier=%s energy=%.2f->%.2f target=%.2fcm/s"),
            X.World->GetTimeSeconds() - X.Mark, *X.Position.ToString(), *X.Mode->Crate->GetActorLocation().ToString(),
            *Delta.ToString(), X.Mode->Crate->Mesh->GetPhysicsLinearVelocity().Size2D(), X.Mode->Crate->GetActorRotation().Yaw,
            *X.Player->GetActorLocation().ToString(), X.Energy, X.Player->GetEnergy(), X.Mode->GetPhysicsSettings().CratePushSpeed * 100.f));
        X.Test->TestTrue(TEXT("Body contact physically moves the crate at micro-adjustment speed"), Delta.X > 1.f && Delta.Size2D() < 80.f);
        X.Test->TestTrue(TEXT("Off-center contact produces a small real yaw adjustment"),
            FMath::Abs(X.Mode->Crate->GetActorRotation().Yaw) > .1f && FMath::Abs(X.Mode->Crate->GetActorRotation().Yaw) < 40.f);
        X.Test->TestTrue(TEXT("Active effort spends energy and exposes its presentation signal"),
            X.Player->GetEnergy() < X.Energy - 1.f && X.Player->GetPushEffort() > .05f);
        Capture(X.World, TEXT("04-pushing-effort.png"));
        X.Key(EKeys::D, IE_Released);
        return true;
    });
    Step(F, TEXT("Disabling push restores immovable body contact"), [](FFixture& X)
    {
        X.Session->SetFeature(TEXT("slowCratePush"), false);
        X.PlaceCrate(); X.PlacePlayer(FVector(-552, 350, 95));
        X.Energy = X.Player->GetEnergy(); X.Key(EKeys::D, IE_Pressed);
    }, [](FFixture& X)
    {
        if (!X.After(.6f)) return false;
        X.Test->TestTrue(TEXT("Disabled experiment leaves the crate stationary under continued walking"), FVector::Dist2D(X.Mode->Crate->GetActorLocation(), X.Position) < 1.f);
        X.Test->TestTrue(TEXT("Disabled pushing spends no energy"), FMath::IsNearlyEqual(X.Player->GetEnergy(), X.Energy, .01f));
        X.Key(EKeys::D, IE_Released); return true;
    });
    Step(F, TEXT("Walking without contact does not spend pushing energy"), [](FFixture& X)
    {
        X.Session->SetFeature(TEXT("slowCratePush"), true);
        X.PlaceCrate(); X.PlacePlayer(FVector(-850, 650, 95));
        X.Energy = X.Player->GetEnergy(); X.Key(EKeys::D, IE_Pressed);
    }, [](FFixture& X)
    {
        if (!X.After(.5f)) return false;
        X.Test->TestTrue(TEXT("Walking away from cargo is free"), FMath::IsNearlyEqual(X.Player->GetEnergy(), X.Energy, .01f));
        X.Test->TestTrue(TEXT("The remote crate is not dragged by input"), FVector::Dist2D(X.Mode->Crate->GetActorLocation(), X.Position) < 1.f);
        X.Key(EKeys::D, IE_Released); return true;
    });
    Step(F, TEXT("Exhaustion prevents further manual displacement"), [](FFixture& X)
    {
        X.Player->ConsumeBombChargeTime(100.f);
        X.Require(X.Player->GetEnergy() < .01f, TEXT("The negative push fixture is exhausted"));
        X.PlaceCrate(); X.PlacePlayer(FVector(-552, 350, 95)); X.Key(EKeys::D, IE_Pressed);
    }, [](FFixture& X)
    {
        if (!X.After(.6f)) return false;
        X.Test->TestTrue(TEXT("A tired courier cannot continue pushing for free"), FVector::Dist2D(X.Mode->Crate->GetActorLocation(), X.Position) < 1.f);
        X.Key(EKeys::D, IE_Released); return true;
    });
    Step(F, TEXT("The manual push speed cap does not weaken bomb impulses"), [](FFixture& X)
    {
        X.PlaceCrate(); X.PlacePlayer(FVector(-800, -400, 95));
        X.Mode->SetSelectedBombType(X.Player, EBDBombType::Timed);
        X.Bomb = X.Mode->DrawBomb(X.Player);
        if (!X.LiveBomb()) return;
        X.Bomb->Release(false, false);
        X.Bomb->SetActorLocation(FVector(-620, 350, 50), false, nullptr, ETeleportType::TeleportPhysics);
        X.Bomb->Explode();
    }, [](FFixture& X)
    {
        // AddImpulse is deferred to Chaos; inspect actual travel after several
        // physics steps rather than querying velocity immediately after it.
        if (!X.After(.2f)) return false;
        X.Test->TestTrue(TEXT("A real explosion still propels the crate much farther than a manual nudge"),
            X.Mode->Crate->GetActorLocation().X - X.Position.X > 20.f);
        return true;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
