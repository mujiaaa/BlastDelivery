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
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"

namespace BDExperimentalBombTests
{
bool Alive(const TWeakObjectPtr<ABDBomb>& Bomb)
{
    return Bomb.IsValid() && !Bomb->IsActorBeingDestroyed();
}

struct FFixture
{
    FAutomationTestBase* Test = nullptr;
    UWorld* World = nullptr;
    ABDAlphaPlaygroundGameMode* Mode = nullptr;
    ABDPlayerController* PC = nullptr;
    ABDCharacter* Player = nullptr;
    UBDAlphaSession* Session = nullptr;
    bool Failed = false;
    float Mark = 0.f, Fuse = 0.f;
    int32 Used = 0;
    TWeakObjectPtr<ABDBomb> A, B, C;
    TWeakObjectPtr<ABDCharacter> Other;
    TWeakObjectPtr<AStaticMeshActor> Blocker;
    void Refresh()
    {
        World = GEditor->PlayWorld;
        Mode = World ? World->GetAuthGameMode<ABDAlphaPlaygroundGameMode>() : nullptr;
        PC = World ? Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(World, 0)) : nullptr;
        Player = PC ? Cast<ABDCharacter>(PC->GetPawn()) : nullptr;
        Session = World ? World->GetGameInstance<UBDAlphaSession>() : nullptr;
    }
    bool Ready() const { return Mode && Mode->IsRoomReady() && PC && Player && Session; }
    bool Require(bool Value, const TCHAR* Message)
    {
        if (!Test->TestTrue(Message, Value)) Failed = true;
        return Value;
    }
    void Key(FKey Key, EInputEvent Event)
    {
        PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key, Event, Event == IE_Released ? 0.f : 1.f));
        PC->PlayerTick(1.f / 120.f);
    }
    void Tap(FKey Code) { Key(Code, IE_Pressed); Key(Code, IE_Released); }
    void Clear()
    {
        Key(EKeys::LeftMouseButton, IE_Released);
        Key(EKeys::RightMouseButton, IE_Released);
        PC->ResetBombInput();
        for (TActorIterator<ABDBomb> It(World); It; ++It) It->Destroy();
        A.Reset(); B.Reset(); C.Reset();
        if (Blocker.IsValid()) Blocker->Destroy();
    }
    void Setup()
    {
        Clear(); Session->ResetTuning();
        Session->SetParameter(TEXT("FuseSeconds"), 8.f);
        Player->GetCharacterMovement()->StopMovementImmediately();
        Player->SetActorLocation(FVector(-700, 350, 95), false, nullptr, ETeleportType::TeleportPhysics);
        Player->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
        Player->FacePoint(Player->GetActorLocation() + FVector(400, 0, 0));
        FVector2D Screen;
        if (PC->ProjectWorldLocationToScreen(Player->GetActorLocation() + FVector(400, 0, 0), Screen))
            PC->SetMouseLocation(FMath::RoundToInt(Screen.X), FMath::RoundToInt(Screen.Y));
        if (Mode->Crate) Mode->Crate->SetActorLocation(FVector(-500, 650, 65), false, nullptr, ETeleportType::TeleportPhysics);
    }
    ABDBomb* Press(FKey Selection)
    {
        Tap(Selection); Key(EKeys::LeftMouseButton, IE_Pressed);
        ABDBomb* Bomb = Mode->GetBombForPlayer(Player);
        return Require(IsValid(Bomb) && Bomb->GetHolder() == Player, TEXT("Real LMB holds the selected bomb")) ? Bomb : nullptr;
    }
    ABDBomb* Deploy(EBDBombType Type, const FVector& Position, ABDCharacter* Owner = nullptr)
    {
        if (!Owner) Owner = Player;
        Mode->SetSelectedBombType(Owner, Type);
        ABDBomb* Bomb = Mode->DrawBomb(Owner);
        if (!Require(IsValid(Bomb), TEXT("Controlled blast fixture creates a real owned bomb"))) return nullptr;
        Bomb->Release(false, false);
        Bomb->SetActorLocation(Position, false, nullptr, ETeleportType::TeleportPhysics);
        Bomb->Collision->SetEnableGravity(false);
        Bomb->Collision->SetPhysicsLinearVelocity(FVector::ZeroVector);
        Bomb->Collision->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
        return Bomb;
    }
    void Pair()
    {
        Clear();
        A = Deploy(EBDBombType::Remote, FVector(-800, -400, 42));
        B = Deploy(EBDBombType::Timed, FVector(-600, -400, 42));
        if (Require(Alive(A) && Alive(B), TEXT("Blast pair exists")))
            Require(Mode->HasBlastLineOfSight(A->GetActorLocation(), B.Get(), A.Get()), TEXT("Blast fixture begins with unobstructed line of sight"));
    }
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
        if (FPlatformTime::Seconds() - Started > 25.)
        {
            F->Require(false, TEXT("Experimental bomb fixture opens Playground")); return true;
        }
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
    double Started = FPlatformTime::Seconds();
    bool Entered = false;
public:
    FStep(TSharedRef<FFixture> In, const TCHAR* Label, FAction Action, FCondition Condition)
        : F(In), Name(Label), Begin(MoveTemp(Action)), Until(MoveTemp(Condition)) {}
    bool Update() override
    {
        if (F->Failed) return true;
        F->Refresh();
        if (!Entered && F->Ready())
        {
            Entered = true; Started = FPlatformTime::Seconds();
            F->Test->AddInfo(Name); if (Begin) Begin(*F);
        }
        if (F->Failed || (Entered && F->Ready() && Until(*F))) return true;
        if (FPlatformTime::Seconds() - Started > 15.)
        {
            F->Test->AddError(TEXT("Experimental bomb step timed out: ") + Name); F->Failed = true; return true;
        }
        return false;
    }
};
void Enqueue(TSharedRef<FFixture> F, const TCHAR* Name, FAction Begin, FCondition Until = [](FFixture&) { return true; })
{
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FStep>(F, Name, MoveTemp(Begin), MoveTemp(Until)));
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDExperimentalBombInputTest, "BlastDelivery.ExperimentalBombs.InputAndDetonation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDExperimentalBombInputTest::RunTest(const FString& Parameters)
{
    using namespace BDExperimentalBombTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    const auto F = MakeShared<FFixture>(); F->Test = this;
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FBoot>(F));
    Enqueue(F, TEXT("Number keys select future bombs without replacing an already lit timed bomb"), [](FFixture& X)
    {
        X.Setup(); X.A = X.Press(EKeys::One); if (!Alive(X.A)) return;
        X.Fuse = X.A->GetRemainingFuse();
        X.Tap(EKeys::Two); X.Test->TestEqual(TEXT("2 selects Impact"), X.Mode->GetSelectedBombType(X.Player), EBDBombType::Impact);
        X.Tap(EKeys::Three); X.Test->TestEqual(TEXT("3 selects C4"), X.Mode->GetSelectedBombType(X.Player), EBDBombType::Remote);
        X.Test->TestEqual(TEXT("Held type remains Timed"), X.A->GetBombType(), EBDBombType::Timed);
        X.Tap(EKeys::RightMouseButton);
        X.Test->TestTrue(TEXT("RMB cannot cancel or reset a burning fuse"), Alive(X.A) && X.A->IsHeld() && X.A->GetRemainingFuse() == X.Fuse);
        X.Clear(); X.Session->SetParameter(TEXT("FuseSeconds"), 1.5f); X.Session->SetParameter(TEXT("ChargeSeconds"), 6.f);
        X.A = X.Press(EKeys::Two); if (!Alive(X.A)) return;
        X.Fuse = X.A->GetRemainingFuse(); X.Mark = X.World->GetTimeSeconds();
    }, [](FFixture& X)
    {
        if (!X.Require(Alive(X.A), TEXT("Held impact grenade survives"))) return true;
        if (X.World->GetTimeSeconds() - X.Mark < 1.8f) return false;
        X.Test->TestFalse(TEXT("Impact grenade has no timed fuse"), X.A->HasTimedFuse());
        X.Test->TestEqual(TEXT("Holding Impact past the old fuse duration is safe"), X.A->GetRemainingFuse(), X.Fuse);
        X.Key(EKeys::LeftMouseButton, IE_Released);
        X.Test->TestTrue(TEXT("Impact grenade is live immediately after release"), Alive(X.A) && X.A->HasBeenDeployed());
        X.Mark = X.World->GetTimeSeconds(); return true;
    });
    Enqueue(F, TEXT("Impact grenade detonates on a real floor collision"), {}, [](FFixture& X)
    {
        if (Alive(X.A)) return false;
        X.Test->TestTrue(TEXT("Impact resolves soon after the physical throw, without a fuse"), X.World->GetTimeSeconds() - X.Mark < 2.f);
        X.Setup(); X.Session->SetParameter(TEXT("FuseSeconds"), 1.5f); X.Session->SetParameter(TEXT("ChargeSeconds"), 6.f);
        X.A = X.Press(EKeys::Three); if (!Alive(X.A)) return true;
        X.Fuse = X.A->GetRemainingFuse(); X.Used = X.Mode->BombsUsed; X.Mark = X.World->GetTimeSeconds(); return true;
    });
    Enqueue(F, TEXT("New held C4 has no fuse and RMB safely cancels its pending LMB gesture"), {}, [](FFixture& X)
    {
        if (!X.Require(Alive(X.A), TEXT("Held C4 survives"))) return true;
        if (X.World->GetTimeSeconds() - X.Mark < 1.8f) return false;
        X.Test->TestFalse(TEXT("C4 has no timed fuse"), X.A->HasTimedFuse());
        X.Test->TestEqual(TEXT("C4 never burns the inherited timer"), X.A->GetRemainingFuse(), X.Fuse);
        X.Tap(EKeys::RightMouseButton);
        X.Test->TestFalse(TEXT("RMB puts away only the undeployed C4"), Alive(X.A));
        X.Test->TestEqual(TEXT("Putting away a new C4 refunds its one usage"), X.Mode->BombsUsed, X.Used - 1);
        X.Key(EKeys::LeftMouseButton, IE_Released);
        X.Test->TestNull(TEXT("The cancelled LMB release creates or throws nothing"), X.Mode->GetBombForPlayer(X.Player));
        X.A = X.Press(EKeys::One);
        X.Test->TestTrue(TEXT("The next LMB gesture works normally after cancellation"), Alive(X.A) && X.A->HasTimedFuse());
        X.Clear(); X.Session->ResetTuning(); return true;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDExperimentalBombOwnershipTest, "BlastDelivery.ExperimentalBombs.OwnershipAndCancellation",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDExperimentalBombOwnershipTest::RunTest(const FString& Parameters)
{
    using namespace BDExperimentalBombTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    const auto F = MakeShared<FFixture>(); F->Test = this;
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FBoot>(F));
    Enqueue(F, TEXT("RMB detonates the owner's deployed C4 group even with Timed selected"), [](FFixture& X)
    {
        X.Setup();
        FActorSpawnParameters Spawn; Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        X.Other = X.World->SpawnActor<ABDCharacter>(FVector(-750, 650, 95), FRotator::ZeroRotator, Spawn);
        if (!X.Require(X.Other.IsValid(), TEXT("A separate player owns the control C4"))) return;
        X.A = X.Deploy(EBDBombType::Remote, FVector(-800, -400, 42));
        X.B = X.Deploy(EBDBombType::Remote, FVector(-400, -400, 42));
        X.C = X.Deploy(EBDBombType::Remote, FVector(700, 450, 42), X.Other.Get());
        X.Tap(EKeys::One); X.Tap(EKeys::RightMouseButton);
        X.Test->TestTrue(TEXT("Both owned deployed C4 packs detonate"), !Alive(X.A) && !Alive(X.B));
        X.Test->TestTrue(TEXT("Another player's remote bomb is untouched"), Alive(X.C));
        X.Test->TestEqual(TEXT("Primary ownership is fully cleared after the group blast"), X.Mode->GetOwnedBombCount(X.Player), 0);
    });
    Enqueue(F, TEXT("A previously deployed C4 cannot be erased or refunded by catching and cancelling"), [](FFixture& X)
    {
        X.Clear(); X.A = X.Deploy(EBDBombType::Remote, X.Player->GetActorLocation() + FVector(90, 0, 0));
        const auto Original = X.A; X.Used = X.Mode->BombsUsed;
        X.B = X.Press(EKeys::Three);
        if (!X.Require(Alive(X.A) && X.A == X.B, TEXT("LMB catches the original remote pack"))) return;
        X.Test->TestTrue(TEXT("Caught pack remembers deployment"), X.A->HasBeenDeployed());
        X.Tap(EKeys::RightMouseButton);
        X.Test->TestTrue(TEXT("RMB neither cancels nor remotely detonates a held deployed pack"), Alive(Original) && Original->IsHeld());
        X.Test->TestEqual(TEXT("Caught C4 cannot refund spent usage"), X.Mode->BombsUsed, X.Used);
        X.Key(EKeys::LeftMouseButton, IE_Released);
        X.Test->TestTrue(TEXT("Original LMB release still throws the caught C4"), Alive(Original) && Original->IsDeployedRemote());
    });
    Enqueue(F, TEXT("An older explosion preserves the currently held bomb alias"), [](FFixture& X)
    {
        X.Clear(); X.A = X.Deploy(EBDBombType::Timed, X.Player->GetActorLocation() + FVector(120, 0, -45));
        X.B = X.Press(EKeys::Two);
        if (!X.Require(Alive(X.A) && Alive(X.B), TEXT("Mixed-type combination setup has two actors"))) return;
        X.Test->TestTrue(TEXT("Selecting Impact beside a live Timed bomb draws Impact instead of catching Timed"),
            X.A != X.B && X.B->GetBombType() == EBDBombType::Impact && !X.A->IsHeld());
        X.Tap(EKeys::RightMouseButton);
        X.Test->TestTrue(TEXT("Cancelling the unused Impact leaves the grounded timed bomb alone"), !Alive(X.B) && Alive(X.A));
        X.Clear(); X.A = X.Deploy(EBDBombType::Timed, FVector(-800, -400, 42));
        X.B = X.Press(EKeys::One); if (!X.Require(Alive(X.A) && Alive(X.B) && X.A != X.B, TEXT("Multiple bombs may coexist"))) return;
        X.A->Explode();
        X.Test->TestTrue(TEXT("Removing older ownership does not replace the held bomb"), X.Mode->GetBombForPlayer(X.Player) == X.B.Get() && X.B->IsHeld());
        X.Key(EKeys::LeftMouseButton, IE_Released);
        X.Test->TestTrue(TEXT("LMB releases the newer held actor"), Alive(X.B) && X.B->WasThrown());
        X.Clear(); X.A = X.Deploy(EBDBombType::Timed, FVector(-800, -400, 42));
        X.Session->SetFeature(TEXT("allowMultipleBombs"), false); X.Used = X.Mode->BombsUsed;
        X.Tap(EKeys::One); X.Key(EKeys::LeftMouseButton, IE_Pressed);
        X.Test->TestEqual(TEXT("Multiple-bomb toggle restores the single-live-bomb limit"), X.Mode->GetOwnedBombCount(X.Player), 1);
        X.Test->TestEqual(TEXT("A blocked new draw does not spend usage"), X.Mode->BombsUsed, X.Used);
        X.Clear(); X.Session->ResetTuning();
        if (X.Other.IsValid()) X.Other->Destroy();
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDExperimentalBombInteractionsTest, "BlastDelivery.ExperimentalBombs.BlastInteractions",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDExperimentalBombInteractionsTest::RunTest(const FString& Parameters)
{
    using namespace BDExperimentalBombTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    const auto F = MakeShared<FFixture>(); F->Test = this;
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FBoot>(F));
    Enqueue(F, TEXT("C4 launches a grounded timed bomb while preserving its burning fuse"), [](FFixture& X)
    {
        X.Setup(); X.Pair(); X.Mark = X.World->GetTimeSeconds();
    }, [](FFixture& X)
    {
        if (!X.Require(Alive(X.A) && Alive(X.B), TEXT("Both bombs survive the fuse observation window"))) return true;
        if (X.World->GetTimeSeconds() - X.Mark < .2f) return false;
        X.Fuse = X.B->GetRemainingFuse(); X.A->Explode();
        X.Test->TestTrue(TEXT("With chain disabled the target remains a live timed bomb"), Alive(X.B));
        X.Test->TestTrue(TEXT("The target gains an actual outward/upward physics velocity"), X.B->Collision->GetPhysicsLinearVelocity().X > 100.f && X.B->Collision->GetPhysicsLinearVelocity().Z > 20.f);
        X.Test->TestEqual(TEXT("Blast launch does not reset or shorten the target's fuse"), X.B->GetRemainingFuse(), X.Fuse);
        X.Mark = X.World->GetTimeSeconds(); return true;
    });
    Enqueue(F, TEXT("Transferred bomb continues burning in flight"), {}, [](FFixture& X)
    {
        if (!X.Require(Alive(X.B), TEXT("Launched target remains alive without chain detonation"))) return true;
        if (X.World->GetTimeSeconds() - X.Mark < .15f) return false;
        X.Test->TestTrue(TEXT("Original fuse continues after the shot"), X.B->GetRemainingFuse() < X.Fuse);
        X.Session->SetFeature(TEXT("bombBlastTransfer"), false); X.Pair(); if (X.Failed) return true;
        X.A->Explode();
        X.Test->TestTrue(TEXT("Disabled transfer applies no bomb velocity"), Alive(X.B) && X.B->Collision->GetPhysicsLinearVelocity().IsNearlyZero(.01f));
        X.Session->SetFeature(TEXT("chainDetonation"), true); X.Pair(); if (X.Failed) return true;
        X.A->Explode();
        X.Test->TestTrue(TEXT("Chain explosion is queued instead of recursively destroying overlaps"), Alive(X.B));
        return true;
    });
    Enqueue(F, TEXT("Enabled chain resolves the exposed target on the following world tick"), {}, [](FFixture& X)
    {
        if (Alive(X.B)) return false;
        X.Test->TestEqual(TEXT("Queued chain releases both ownership entries"), X.Mode->GetOwnedBombCount(X.Player), 0);
        X.Session->SetFeature(TEXT("bombBlastTransfer"), true); X.Pair(); if (X.Failed) return true;
        FActorSpawnParameters Spawn; Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        X.Blocker = X.World->SpawnActor<AStaticMeshActor>(FVector(-700, -400, 120), FRotator::ZeroRotator, Spawn);
        if (!X.Require(X.Blocker.IsValid(), TEXT("Occlusion fixture creates a solid wall"))) return true;
        UStaticMeshComponent* Wall = X.Blocker->GetStaticMeshComponent();
        Wall->SetMobility(EComponentMobility::Movable);
        Wall->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
        Wall->SetWorldScale3D(FVector(.3, 2, 3));
        Wall->SetCollisionProfileName(TEXT("BlockAll")); Wall->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        X.Require(!X.Mode->HasBlastLineOfSight(X.A->GetActorLocation(), X.B.Get(), X.A.Get()), TEXT("Solid wall actually blocks blast line of sight"));
        X.Fuse = X.B->GetRemainingFuse(); X.A->Explode(); X.Mark = X.World->GetTimeSeconds(); return true;
    });
    Enqueue(F, TEXT("Occlusion blocks both transfer and chain detonation"), {}, [](FFixture& X)
    {
        if (!X.Require(Alive(X.B), TEXT("Bomb behind wall survives the chain window"))) return true;
        if (X.World->GetTimeSeconds() - X.Mark < .2f) return false;
        X.Test->TestTrue(TEXT("Occluded target receives no physical launch"), X.B->Collision->GetPhysicsLinearVelocity().IsNearlyZero(.1f));
        X.Test->TestTrue(TEXT("Occluded bomb retains its original running fuse"), X.B->GetRemainingFuse() > 0.f && X.B->GetRemainingFuse() < X.Fuse);
        X.Clear(); X.Session->ResetTuning();
        X.Test->TestTrue(TEXT("Defaults restore independent experiment toggles"), X.Session->GetFeature(TEXT("allowMultipleBombs")) && X.Session->GetFeature(TEXT("bombBlastTransfer")) && !X.Session->GetFeature(TEXT("chainDetonation")));
        return true;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
