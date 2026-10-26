#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "Editor.h"
#include "../BDAlphaPlayground.h"
#include "../BDAlphaSession.h"
#include "../BDBomb.h"
#include "../BDCharacter.h"
#include "../BDCrate.h"
#include "../BDLocalMultiplayer.h"
#include "../BDPlayerController.h"
#include "Components/SphereComponent.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

namespace BDBombABTests
{
bool Alive(const TWeakObjectPtr<ABDBomb>& B) { return B.IsValid() && !B->IsActorBeingDestroyed(); }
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
    float Mark = 0.f, Fuse = 0.f, Energy = 0.f, Charge = 0.f, Power = 0.f;
    int32 Used = 0;
    explicit FFixture(FAutomationTestBase* In) : Test(In) {}
    void Refresh()
    {
        World = GEditor->PlayWorld;
        Mode = World ? World->GetAuthGameMode<ABDAlphaPlaygroundGameMode>() : nullptr;
        Session = World ? World->GetGameInstance<UBDAlphaSession>() : nullptr;
        PC = World ? Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(World, 0)) : nullptr;
        Player = PC ? Cast<ABDCharacter>(PC->GetPawn()) : nullptr;
    }
    bool Ready() const { return Mode && Mode->IsRoomReady() && PC && Player && Session; }
    bool Require(bool Value, const TCHAR* Message)
    { if (!Test->TestTrue(Message, Value)) Failed = true; return Value; }
    bool HasBomb() { return Require(Alive(Bomb), TEXT("The observed bomb remains live")); }
    void Key(FKey Code, EInputEvent Event)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(Code, Event, Event == IE_Released ? 0.f : 1.f));
        PC->PlayerTick(PC->IsPaused() ? 0.f : 1.f / 120.f);
    }
    void Tap(FKey Code) { Key(Code, IE_Pressed); Key(Code, IE_Released); }
    bool SlateWheel(float Delta, FVector2D Fraction = FVector2D(.45, .6))
    {
        const auto View = World->GetGameViewport()->GetGameViewportWidget();
        if (!Require(View.IsValid(), TEXT("Wheel fixture has a real rendered game viewport"))) return false;
        auto& App = FSlateApplication::Get();
        const FVector2D Point = View->GetCachedGeometry().LocalToAbsolute(View->GetCachedGeometry().GetLocalSize() * Fraction);
        const FPointerEvent Wheel(0, Point, Point, TSet<FKey>(), EKeys::Invalid, Delta, FModifierKeysState());
        const bool PreviouslyAllowed = App.GetHandleDeviceInputWhenApplicationNotActive();
        App.SetHandleDeviceInputWhenApplicationNotActive(true);
        const FWidgetPath Path = App.LocateWindowUnderMouse(Point, App.GetInteractiveTopLevelWindows(), false, Wheel.GetUserIndex());
        Test->AddInfo(FString::Printf(TEXT("Real wheel delta=%.1f at=%s path=%s"), Delta, *Point.ToString(),
            Path.IsValid() ? *Path.Widgets.Last().Widget->GetTypeAsString() : TEXT("INVALID")));
        const bool Handled = App.ProcessMouseWheelOrGestureEvent(Wheel, nullptr);
        App.SetHandleDeviceInputWhenApplicationNotActive(PreviouslyAllowed);
        // Do not call PC->InputKey or tick between the press, release and axis
        // events: FSceneViewport must deliver the same frame batch as a real wheel.
        return Require(Path.IsValid() && Handled, TEXT("Slate hit testing routes the real wheel event"));
    }
    void Clear()
    {
        Key(EKeys::LeftMouseButton, IE_Released); PC->ResetBombInput();
        for (TActorIterator<ABDBomb> It(World); It; ++It) It->Destroy();
        Bomb.Reset();
    }
    void Setup()
    {
        Clear(); Session->ResetTuning();
        Session->SetParameter(TEXT("FuseSeconds"), 8.f);
        Session->SetFeature(TEXT("bombChargeEnergy"), false);
        Player->GetCharacterMovement()->StopMovementImmediately();
        Player->SetActorLocation(FVector(-700, 350, 95), false, nullptr, ETeleportType::TeleportPhysics);
        Player->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
        Player->FacePoint(Player->GetActorLocation() + FVector(400, 0, 0));
        FVector2D Screen;
        if (PC->ProjectWorldLocationToScreen(Player->GetActorLocation() + FVector(400, 0, 0), Screen))
            PC->SetMouseLocation(FMath::RoundToInt(Screen.X), FMath::RoundToInt(Screen.Y));
        if (Mode->Crate) Mode->Crate->SetActorLocation(FVector(-500, -400, 65), false, nullptr, ETeleportType::TeleportPhysics);
        Mode->SetSelectedBombType(Player, EBDBombType::Timed);
    }
    void Press()
    {
        Key(EKeys::LeftMouseButton, IE_Pressed); Bomb = Mode->GetBombForPlayer(Player);
        if (HasBomb()) Require(Bomb->GetHolder() == Player, TEXT("LMB holds the intended actor"));
        Mark = World->GetTimeSeconds();
    }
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
        if (FPlatformTime::Seconds() - Started > 25.) { F->Require(false, TEXT("A/B fixture opens Playground")); return true; }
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
        { Entered = true; Started = FPlatformTime::Seconds(); F->Mark = F->World->GetTimeSeconds(); F->Test->AddInfo(Name); if (Begin) Begin(*F); }
        if (F->Failed || (Entered && F->Ready() && Until(*F))) return true;
        if (FPlatformTime::Seconds() - Started > 12.)
        { F->Test->AddError(TEXT("Bomb A/B step timed out: ") + Name); F->Failed = true; return true; }
        return false;
    }
};
void Step(TSharedRef<FFixture> F, const TCHAR* Name, FAction Begin, FCondition Until = [](FFixture&) { return true; })
{ FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FStep>(F, Name, MoveTemp(Begin), MoveTemp(Until))); }
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDBombABChargeTest, "BlastDelivery.BombAB.IndependentChargeTimes",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDBombABChargeTest::RunTest(const FString& Parameters)
{
    using namespace BDBombABTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    const auto F = MakeShared<FFixture>(this);
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FBoot>(F));
    Step(F, TEXT("Throw distance can fill before explosive power"), [](FFixture& X)
    {
        X.Setup(); X.Session->SetParameter(TEXT("ChargeSeconds"), .4f);
        X.Session->SetParameter(TEXT("PowerChargeSeconds"), 2.f); X.Press();
        if (X.HasBomb()) X.Fuse = X.Bomb->GetRemainingFuse();
    }, [](FFixture& X)
    {
        if (!X.HasBomb()) return true;
        if (!X.After(.65f)) return false;
        X.Test->TestTrue(TEXT("Fast throw charge reaches maximum while power remains partial"),
            X.Bomb->GetChargeFraction() > .999f && X.Bomb->GetPowerFraction() > .2f && X.Bomb->GetPowerFraction() < .55f);
        X.Test->TestTrue(TEXT("Independent rate tuning never stops the fuse"), X.Bomb->GetRemainingFuse() < X.Fuse - .5f);
        X.Power = X.Bomb->GetPowerFraction();
        return true;
    });
    Step(F, TEXT("Power keeps growing after the throw channel is full"), {}, [](FFixture& X)
    {
        if (!X.HasBomb()) return true;
        if (!X.After(.3f)) return false;
        X.Test->TestTrue(TEXT("Throw completion does not prematurely cap slower power growth"),
            X.Bomb->GetChargeFraction() > .999f && X.Bomb->GetPowerFraction() > X.Power + .1f);
        X.Clear(); return true;
    });
    Step(F, TEXT("Explosive power can fill before throw distance"), [](FFixture& X)
    {
        X.Session->SetParameter(TEXT("ChargeSeconds"), 2.f);
        X.Session->SetParameter(TEXT("PowerChargeSeconds"), .4f); X.Press();
    }, [](FFixture& X)
    {
        if (!X.HasBomb()) return true;
        if (!X.After(.65f)) return false;
        X.Test->TestTrue(TEXT("Fast power reaches its limit while throw remains partial"),
            X.Bomb->GetPowerFraction() > .999f && X.Bomb->GetChargeFraction() > .2f && X.Bomb->GetChargeFraction() < .55f);
        const auto& Profile = X.Bomb->GetProfile();
        const auto Blast = X.Bomb->GetExplosionProfile();
        X.Test->TestTrue(TEXT("Full power controls the real blast and visible shell independently of throw"),
            FMath::IsNearlyEqual(Blast.BlastImpulse, Profile.BlastImpulse * Profile.MaxChargeImpulseMultiplier, .1f)
            && FMath::IsNearlyEqual(Blast.BlastRadius, Profile.BlastRadius * Profile.MaxChargeRadiusMultiplier, .01f)
            && FMath::IsNearlyEqual(X.Bomb->GetChargeVisualScale(), Profile.MaxChargeVisualScale, .01f));
        const FVector Expected = X.Bomb->GetThrowVelocity(X.Player->GetActorForwardVector());
        X.Key(EKeys::LeftMouseButton, IE_Released);
        X.Test->TestTrue(TEXT("Physical launch still uses the partial throw channel"),
            X.Bomb->Collision->GetPhysicsLinearVelocity().Equals(Expected, .1f));
        X.Clear(); X.Session->ResetTuning(); return true;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDBombABManualTest, "BlastDelivery.BombAB.ManualSizeInput",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDBombABManualTest::RunTest(const FString& Parameters)
{
    using namespace BDBombABTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    const auto F = MakeShared<FFixture>(this);
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FBoot>(F));
    Step(F, TEXT("Wheel steps independently size the ready bomb within existing limits"), [](FFixture& X)
    {
        X.Setup(); X.Session->SetFeature(TEXT("alwaysHoldBomb"), true);
        X.Session->SetFeature(TEXT("manualBombSize"), true); X.Session->SetParameter(TEXT("ManualBombSizeStep"), .2f);
        X.Session->SetParameter(TEXT("ChargeSeconds"), .4f);
    }, [](FFixture& X)
    {
        if (!X.After(.15f)) return false;
        X.Require(X.Player->HasReadyBombPreview(), TEXT("The manual-size fixture has its ready preview"));
        for (int32 I = 0; I < 8; ++I) X.Tap(EKeys::MouseScrollUp);
        X.Test->TestTrue(TEXT("Scrolling up clamps at the existing maximum"), FMath::IsNearlyEqual(X.Player->GetManualBombSizeFraction(), 1.f));
        for (int32 I = 0; I < 8; ++I) X.Tap(EKeys::MouseScrollDown);
        X.Test->TestTrue(TEXT("Scrolling down clamps at base power"), FMath::IsNearlyZero(X.Player->GetManualBombSizeFraction()));
        for (int32 I = 0; I < 3; ++I) X.Tap(EKeys::MouseScrollUp);
        X.Test->TestTrue(TEXT("Configured wheel step reaches the selected power"), FMath::IsNearlyEqual(X.Player->GetManualBombSizeFraction(), .6f, .001f));
        X.Press(); return true;
    });
    Step(F, TEXT("Charging affects distance only in manual mode"), {}, [](FFixture& X)
    {
        if (!X.HasBomb()) return true;
        if (!X.After(.6f)) return false;
        X.Test->TestTrue(TEXT("Maximum throw does not inflate the manually selected bomb"),
            X.Bomb->GetChargeFraction() > .999f && FMath::IsNearlyEqual(X.Bomb->GetPowerFraction(), .6f, .001f));
        const float Radius = X.Bomb->GetWorldRadius();
        X.Tap(EKeys::MouseScrollDown);
        X.Test->TestTrue(TEXT("A burning held bomb can shrink physically as well as in power"),
            FMath::IsNearlyEqual(X.Bomb->GetPowerFraction(), .4f, .001f) && X.Bomb->GetWorldRadius() < Radius - 1.f);
        const FVector Expected = X.Bomb->GetThrowVelocity(X.Player->GetActorForwardVector());
        X.Key(EKeys::LeftMouseButton, IE_Released);
        X.Test->TestTrue(TEXT("Small power can still produce a full-distance launch"), X.Bomb->Collision->GetPhysicsLinearVelocity().Equals(Expected, .1f));
        X.Tap(EKeys::MouseScrollUp);
        X.Test->TestTrue(TEXT("Released bombs freeze their selected power"), FMath::IsNearlyEqual(X.Bomb->GetPowerFraction(), .4f, .001f));
        X.Clear(); return true;
    });
    Step(F, TEXT("The tuning panel and pause consume wheel input instead of resizing gameplay"), [](FFixture& X)
    {
        X.Player->AdjustManualBombSize(-100.f); X.Power = X.Player->GetManualBombSizeFraction();
        float MouseX = 0.f, MouseY = 0.f; X.PC->GetMousePosition(MouseX, MouseY);
        int32 Width = 0, Height = 0; X.PC->GetViewportSize(Width, Height);
        X.PC->SetMouseLocation(Width - 30, Height / 2);
        X.Session->ToggleTuning(); X.Tap(EKeys::MouseScrollUp);
        X.Test->TestEqual(TEXT("Scrolling a tuning panel does not resize the next bomb"), X.Player->GetManualBombSizeFraction(), X.Power);
        X.Session->ToggleTuning(); X.Session->TogglePause(); X.Tap(EKeys::MouseScrollUp);
        X.Test->TestEqual(TEXT("Paused wheel input does not resize the next bomb"), X.Player->GetManualBombSizeFraction(), X.Power);
        X.Session->Resume();
        X.PC->SetMouseLocation(FMath::RoundToInt(MouseX), FMath::RoundToInt(MouseY));
        auto* Router = X.PC->GetLocalMultiplayer();
        if (!X.Require(Router != nullptr, TEXT("Playground owns its local controller router"))) return;
        const FInputDeviceId Device = FInputDeviceId::CreateFromInternalId(1801);
        Router->SetDeviceConnected(Device, true);
        ABDCharacter* PadPlayer = Router->GetPlayerForDevice(Device);
        if (!X.Require(PadPlayer != nullptr, TEXT("Synthetic controller receives a separate courier"))) return;
        Router->TickComponent(1.f / 60.f, LEVELTICK_All, nullptr); // Neutral triggers arm the physical device route.
        PadPlayer->AdjustManualBombSize(-100.f);
        auto Send = [Router, Device](FKey Code, EInputEvent Event)
        { Router->RouteInput(FInputKeyEventArgs::CreateSimulated(Code, Event, Event == IE_Released ? 0.f : 1.f, 1, Device)); };
        Send(EKeys::Gamepad_RightShoulder, IE_Pressed); Send(EKeys::Gamepad_RightShoulder, IE_Released);
        X.Test->TestTrue(TEXT("RB increases only that gamepad courier's selection"),
            FMath::IsNearlyEqual(PadPlayer->GetManualBombSizeFraction(), .2f, .001f)
            && FMath::IsNearlyEqual(X.Player->GetManualBombSizeFraction(), X.Power, .001f));
        Send(EKeys::Gamepad_RightShoulder, IE_Repeat);
        X.Test->TestTrue(TEXT("OS repeats do not add unintended size steps"), FMath::IsNearlyEqual(PadPlayer->GetManualBombSizeFraction(), .2f, .001f));
        Send(EKeys::Gamepad_LeftShoulder, IE_Pressed); Send(EKeys::Gamepad_LeftShoulder, IE_Released);
        X.Test->TestTrue(TEXT("LB returns the owned selection to base power"), FMath::IsNearlyZero(PadPlayer->GetManualBombSizeFraction()));
        Router->SetDeviceConnected(Device, false);
        X.Clear(); X.Session->ResetTuning();
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDBombABReadyTest, "BlastDelivery.BombAB.ReadyPreviewAndPickup",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDBombABReadyTest::RunTest(const FString& Parameters)
{
    using namespace BDBombABTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    const auto F = MakeShared<FFixture>(this);
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FBoot>(F));
    Step(F, TEXT("A ready bomb is visible but is neither ignited nor spent"), [](FFixture& X)
    {
        X.Setup(); X.Session->SetFeature(TEXT("bombChargeEnergy"), true);
        X.Session->SetFeature(TEXT("alwaysHoldBomb"), true); X.Session->SetFeature(TEXT("manualBombSize"), true);
        X.Session->SetParameter(TEXT("EnergyRegenRate"), 0.f);
        X.Energy = X.Player->GetEnergy(); X.Used = X.Mode->BombsUsed;
    }, [](FFixture& X)
    {
        if (!X.After(.5f)) return false;
        X.Test->TestTrue(TEXT("Idle courier shows the ready bomb"), X.Player->HasReadyBombPreview());
        X.Test->TestNull(TEXT("Idle preview never becomes a ticking explosive actor"), X.Mode->GetBombForPlayer(X.Player));
        X.Test->TestEqual(TEXT("Ready preview spends no usage"), X.Mode->BombsUsed, X.Used);
        X.Test->TestEqual(TEXT("Ready preview spends no energy"), X.Player->GetEnergy(), X.Energy);
        X.Player->AdjustManualBombSize(5.f); X.Press();
        if (X.HasBomb()) { X.Fuse = X.Bomb->GetRemainingFuse(); X.Power = X.Bomb->GetPowerFraction(); }
        return true;
    });
    Step(F, TEXT("LMB ignites the preview selection and pickup preserves it"), {}, [](FFixture& X)
    {
        if (!X.HasBomb()) return true;
        if (!X.After(.3f)) return false;
        X.Test->TestFalse(TEXT("Real held bomb replaces the cosmetic preview"), X.Player->HasReadyBombPreview());
        X.Test->TestTrue(TEXT("Ignition starts the fuse and energy use"),
            X.Bomb->GetRemainingFuse() < X.Fuse - .2f && X.Player->GetEnergy() < X.Energy - 1.f);
        X.Test->TestEqual(TEXT("Ignition spends exactly one bomb"), X.Mode->BombsUsed, X.Used + 1);
        X.Charge = X.Bomb->GetChargeFraction(); X.Fuse = X.Bomb->GetRemainingFuse();
        X.Key(EKeys::LeftMouseButton, IE_Released);
        X.Test->TestTrue(TEXT("After release the next selection starts small"), FMath::IsNearlyZero(X.Player->GetManualBombSizeFraction()));
        X.Bomb->SetActorLocation(X.Player->GetBombPosition(), false, nullptr, ETeleportType::TeleportPhysics);
        X.Bomb->Collision->SetPhysicsLinearVelocity(FVector::ZeroVector);
        const auto Original = X.Bomb;
        X.Key(EKeys::LeftMouseButton, IE_Pressed);
        X.Test->TestTrue(TEXT("Nearby live bomb wins over drawing another ready bomb"), X.Mode->GetBombForPlayer(X.Player) == Original.Get() && Original->IsHeld());
        X.Test->TestTrue(TEXT("Pickup preserves fuse, paid throw charge, and selected power"),
            FMath::IsNearlyEqual(Original->GetRemainingFuse(), X.Fuse, .001f)
            && FMath::IsNearlyEqual(Original->GetChargeFraction(), X.Charge, .001f)
            && FMath::IsNearlyEqual(Original->GetPowerFraction(), X.Power, .001f));
        X.Test->TestEqual(TEXT("Pickup does not count a second bomb"), X.Mode->BombsUsed, X.Used + 1);
        X.Clear(); X.Mode->SetSelectedBombType(X.Player, EBDBombType::Remote); X.Press();
        if (!X.HasBomb()) return true;
        X.Key(EKeys::LeftMouseButton, IE_Released);
        X.Bomb->SetActorLocation(FVector(-800, -450, 60), false, nullptr, ETeleportType::TeleportPhysics);
        X.Bomb->Collision->SetPhysicsLinearVelocity(FVector::ZeroVector);
        X.Used = X.Mode->BombsUsed; return true;
    });
    Step(F, TEXT("The replacement preview does not intercept deployed C4 detonation"), {}, [](FFixture& X)
    {
        if (!X.HasBomb()) return true;
        if (!X.After(.2f)) return false;
        X.Test->TestTrue(TEXT("Ready C4 reappears while the deployed pack remains remote"), X.Player->HasReadyBombPreview() && X.Bomb->IsDeployedRemote());
        X.Tap(EKeys::RightMouseButton);
        X.Test->TestFalse(TEXT("RMB detonates the deployed C4 despite the ready preview"), Alive(X.Bomb));
        X.Test->TestEqual(TEXT("A ready replacement neither spends nor refunds deployed usage"), X.Mode->BombsUsed, X.Used);
        X.Clear(); X.Session->ResetTuning(); return true;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDBombABSlateWheelTest, "BlastDelivery.BombAB.SlateMouseWheel",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDBombABSlateWheelTest::RunTest(const FString& Parameters)
{
    using namespace BDBombABTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    const auto F = MakeShared<FFixture>(this);
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FBoot>(F));
    Step(F, TEXT("Prepare the visible ready bomb for real Slate wheel input"), [](FFixture& X)
    {
        X.Setup(); X.Session->SetFeature(TEXT("alwaysHoldBomb"), true);
        X.Session->SetFeature(TEXT("manualBombSize"), true);
        X.Session->SetParameter(TEXT("ManualBombSizeStep"), .1f);
    }, [](FFixture& X)
    {
        if (!X.After(.2f)) return false;
        X.Require(X.Player->HasReadyBombPreview(), TEXT("Ready bomb is visible before the wheel test"));
        X.SlateWheel(1.f); return true;
    });
    Step(F, TEXT("Each separate physical notch advances exactly one step"), {}, [](FFixture& X)
    {
        if (!X.After(.1f)) return false;
        X.Test->TestTrue(TEXT("First real wheel notch produces one size step"), FMath::IsNearlyEqual(X.Player->GetManualBombSizeFraction(), .1f, .001f));
        X.SlateWheel(1.f); return true;
    });
    Step(F, TEXT("A second wheel notch is not lost to analog key state"), {}, [](FFixture& X)
    {
        if (!X.After(.1f)) return false;
        X.Test->TestTrue(TEXT("Consecutive real wheel notches remain effective"), FMath::IsNearlyEqual(X.Player->GetManualBombSizeFraction(), .2f, .001f));
        X.SlateWheel(-1.f); return true;
    });
    Step(F, TEXT("Downwards and batched wheel events retain one action per notch"), {}, [](FFixture& X)
    {
        if (!X.After(.1f)) return false;
        X.Test->TestTrue(TEXT("Real wheel down shrinks one step"), FMath::IsNearlyEqual(X.Player->GetManualBombSizeFraction(), .1f, .001f));
        X.SlateWheel(1.f); X.SlateWheel(1.f); X.SlateWheel(1.f);
        return true;
    });
    Step(F, TEXT("Several wheel events in one input frame are not merged or doubled"), {}, [](FFixture& X)
    {
        if (!X.After(.1f)) return false;
        X.Test->TestTrue(TEXT("Three same-frame wheel events add exactly three steps"), FMath::IsNearlyEqual(X.Player->GetManualBombSizeFraction(), .4f, .001f));
        X.Press(); return true;
    });
    Step(F, TEXT("Real wheel input also adjusts a burning held bomb"), {}, [](FFixture& X)
    {
        if (!X.HasBomb()) return true;
        if (!X.After(.1f)) return false;
        X.Power = X.Bomb->GetPowerFraction(); X.SlateWheel(-1.f); return true;
    });
    Step(F, TEXT("Held size and actual collision shrink through Slate routing"), {}, [](FFixture& X)
    {
        if (!X.HasBomb()) return true;
        if (!X.After(.1f)) return false;
        X.Test->TestTrue(TEXT("Real wheel down changes held power rather than the next bomb"),
            FMath::IsNearlyEqual(X.Bomb->GetPowerFraction(), X.Power - .1f, .001f));
        X.Power = X.Bomb->GetPowerFraction(); X.Session->TuningTab = 1;
        X.Session->ToggleTuning(); return true;
    });
    Step(F, TEXT("Panel scroll stays in the UI while adjacent playfield wheel remains usable"), {}, [](FFixture& X)
    {
        if (!X.After(.2f)) return false;
        X.SlateWheel(-1.f, FVector2D(.92, .65));
        X.SlateWheel(1.f, FVector2D(.35, .6)); return true;
    });
    Step(F, TEXT("Closing tuning restores normal wheel behavior"), {}, [](FFixture& X)
    {
        if (!X.HasBomb()) return true;
        if (!X.After(.1f)) return false;
        X.Test->TestTrue(TEXT("Only the gameplay-region wheel changes held size while tuning stays open"),
            FMath::IsNearlyEqual(X.Bomb->GetPowerFraction(), X.Power + .1f, .001f));
        X.Power = X.Bomb->GetPowerFraction();
        X.Session->ToggleTuning(); return true;
    });
    Step(F, TEXT("Wheel operation resumes after the settings overlay closes"), {}, [](FFixture& X)
    {
        if (!X.After(.2f)) return false;
        X.SlateWheel(1.f); return true;
    });
    Step(F, TEXT("Final real wheel step reaches the held bomb exactly once"), {}, [](FFixture& X)
    {
        if (!X.HasBomb()) return true;
        if (!X.After(.1f)) return false;
        X.Test->TestTrue(TEXT("Post-tuning wheel adds one held size step"),
            FMath::IsNearlyEqual(X.Bomb->GetPowerFraction(), X.Power + .1f, .001f));
        X.Clear(); X.Session->ResetTuning(); return true;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
