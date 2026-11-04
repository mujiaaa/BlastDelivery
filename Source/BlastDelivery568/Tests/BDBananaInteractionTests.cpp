#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "Editor.h"
#include "../BDAlphaSession.h"
#include "../BDBomb.h"
#include "../BDJungle.h"
#include "../BDPlayerController.h"
#include "AIController.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"

namespace BDBananaInteractionTests
{
struct FFixture
{
    FAutomationTestBase* Test=nullptr;
    UWorld* World=nullptr;
    ABDJungleGameMode* Mode=nullptr;
    ABDPlayerController* PC=nullptr;
    ABDCharacter* Player=nullptr;
    ABDWildMan* Keeper=nullptr;
    TWeakObjectPtr<ABDBomb> Near, Far, Shielded, Source;
    TWeakObjectPtr<AStaticMeshActor> Blocker;
    FVector NearStart, FarStart, ShieldedStart;
    double Started=0;
    bool Failed=false;
    int32 Used=0;

    void Refresh()
    {
        World=GEditor->PlayWorld;
        Mode=World ? World->GetAuthGameMode<ABDJungleGameMode>() : nullptr;
        PC=World ? Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(World,0)) : nullptr;
        Player=PC ? Cast<ABDCharacter>(PC->GetPawn()) : nullptr;
        Keeper=nullptr;
        if (World) for (TActorIterator<ABDWildMan> It(World);It;++It) { Keeper=*It; break; }
    }
    bool Require(bool Value,const TCHAR* Message)
    {
        if (!Test->TestTrue(Message,Value)) Failed=true;
        return Value;
    }
    bool After(float Seconds) const { return FPlatformTime::Seconds()-Started>Seconds; }
    AStaticMeshActor* Cube(const FVector& Position,const FVector& Scale)
    {
        auto* Actor=World->SpawnActor<AStaticMeshActor>(Position,FRotator::ZeroRotator);
        auto* Mesh=Actor->GetStaticMeshComponent();
        Mesh->SetMobility(EComponentMobility::Movable);
        Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Cube.Cube")));
        Mesh->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Mesh->SetCollisionResponseToAllChannels(ECR_Block);
        Actor->SetActorScale3D(Scale);
        return Actor;
    }
    ABDBomb* Fruit(const FVector& Position,bool bGravity)
    {
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* Banana=World->SpawnActor<ABDBomb>(Position,FRotator::ZeroRotator,Params);
        Banana->DropAsBananaFood();
        Banana->Collision->SetEnableGravity(bGravity);
        Banana->Collision->SetPhysicsLinearVelocity(FVector::ZeroVector);
        return Banana;
    }
    void ClearBombs()
    {
        for (TActorIterator<ABDBomb> It(World);It;++It) It->Destroy();
        Near.Reset(); Far.Reset(); Shielded.Reset(); Source.Reset();
        if (Blocker.IsValid()) Blocker->Destroy();
    }
    void PlaceCharacter(ABDCharacter* Character,const FVector2D& XY)
    {
        Character->MoveInRoom(FVector2D::ZeroVector);
        Character->GetCharacterMovement()->StopMovementImmediately();
        Character->SetActorLocation(FVector(XY.X,XY.Y,5000.f+Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+3.f),false,nullptr,ETeleportType::TeleportPhysics);
        Character->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
    }
};
using FAction=TFunction<void(FFixture&)>;
using FCondition=TFunction<bool(FFixture&)>;
class FStep:public IAutomationLatentCommand
{
    TSharedRef<FFixture> Fixture;
    FString Name;
    FAction Begin;
    FCondition Until;
    double Waiting=0;
    bool Entered=false;
public:
    FStep(TSharedRef<FFixture> In,FString Label,FAction Action,FCondition Condition)
        :Fixture(In),Name(Label),Begin(MoveTemp(Action)),Until(MoveTemp(Condition)){}
    virtual bool Update() override
    {
        if (Fixture->Failed) return true;
        if (Waiting==0) Waiting=FPlatformTime::Seconds();
        Fixture->Refresh();
        if (!Entered && Fixture->Mode && Fixture->Mode->Settings && Fixture->PC && Fixture->Player && Fixture->Keeper)
        {
            Entered=true;
            Fixture->Started=Waiting=FPlatformTime::Seconds();
            Fixture->Test->AddInfo(Name);
            if (Begin) Begin(*Fixture);
        }
        if (Fixture->Failed) return true;
        if (Entered && Fixture->Mode && Fixture->Player && Fixture->Keeper && Until(*Fixture)) return true;
        if (FPlatformTime::Seconds()-Waiting>15.f)
        {
            Fixture->Test->AddError(TEXT("Timed out: ")+Name);
            Fixture->Failed=true;
            return true;
        }
        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDBananaInteractionTest,"BlastDelivery.Jungle.BananaInteractions",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDBananaInteractionTest::RunTest(const FString& Parameters)
{
    using namespace BDBananaInteractionTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/JungleBananaTrap")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    auto F=MakeShared<FFixture>(); F->Test=this;
    auto Step=[&](const TCHAR* Name,FAction Begin,FCondition Until)
    { FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FStep>(F,Name,MoveTemp(Begin),MoveTemp(Until))); };
    Step(TEXT("Enter the actual Jungle game mode"),[](FFixture& X)
    { X.World->GetGameInstance<UBDAlphaSession>()->StartLevel(UBDAlphaSession::JungleLevelIndex); },[](FFixture& X)
    { return X.After(.5f) && X.World->GetGameInstance<UBDAlphaSession>()->GetScreen()==EBDAlphaScreen::Playing; });
    Step(TEXT("Isolate physics checks from the puzzle layout"),[](FFixture& X)
    {
        X.ClearBombs();
        X.PC->ResetBombInput(); X.PC->SetActorTickEnabled(false);
        X.Keeper->SetActorTickEnabled(false);
        if (auto* AI=Cast<AAIController>(X.Keeper->GetController())) AI->StopMovement();
        X.Keeper->GetCharacterMovement()->StopMovementImmediately();
        // A temporary platform in the live PIE world keeps collision and ticking real,
        // without making these regressions depend on the designer's room coordinates.
        X.Cube(FVector(0,0,4950),FVector(20,20,1));
        X.PlaceCharacter(X.Player,FVector2D(-600,0));
    },[](FFixture& X){ return X.After(.2f); });
    for (bool bChain:{false,true})
    {
        Step(bChain ? TEXT("Banana fixture: chain enabled, bomb transfer disabled") : TEXT("Banana fixture: chain and bomb transfer disabled"),[bChain](FFixture& X)
        {
            X.ClearBombs();
            FBDPhysicsSettings Settings=X.Mode->GetPhysicsSettings();
            Settings.bBombBlastTransfer=false; Settings.bChainDetonation=bChain;
            Settings.BlastImpulse=20.f; Settings.BlastRadius=3.6f;
            if (!X.Require(X.Mode->ApplyPhysicsSettings(Settings),TEXT("Fixture physics accepted"))) return;
            X.NearStart=FVector(120,0,5500); X.FarStart=FVector(0,260,5500); X.ShieldedStart=FVector(-120,0,5500);
            X.Near=X.Fruit(X.NearStart,false); X.Far=X.Fruit(X.FarStart,false); X.Shielded=X.Fruit(X.ShieldedStart,false);
            X.Blocker=X.Cube(FVector(-60,0,5500),FVector(.2f,.6f,1.f));
            X.Used=X.Mode->BombsUsed;
            X.Test->TestEqual(TEXT("Fruit does not consume bomb ownership"),X.Mode->GetOwnedBombCount(X.Player),0);
            X.Mode->SetSelectedBombType(X.Player,EBDBombType::Remote);
            X.Source=X.Mode->DrawBomb(X.Player);
            if (!X.Require(X.Source.IsValid(),TEXT("A real player-owned bomb was drawn"))) return;
            X.Source->Release(false,false);
            X.Source->SetActorLocation(FVector(0,0,5500),false,nullptr,ETeleportType::TeleportPhysics);
            X.Source->Collision->SetEnableGravity(false);
            X.Source->Collision->SetPhysicsLinearVelocity(FVector::ZeroVector);
        },[](FFixture& X){ return X.After(.1f); });
        Step(TEXT("Explode through Jungle dispatch and observe simulated fruit"),[](FFixture& X)
        { if (X.Require(X.Source.IsValid(),TEXT("Source survived until detonation"))) X.Source->Explode(); },[](FFixture& X)
        {
            if (!X.After(.15f)) return false;
            if (!X.Require(X.Near.IsValid() && X.Far.IsValid() && X.Shielded.IsValid(),TEXT("Bananas survive the blast and any queued chain reaction"))) return true;
            const float NearDistance=FVector::Dist(X.NearStart,X.Near->GetActorLocation());
            const float FarDistance=FVector::Dist(X.FarStart,X.Far->GetActorLocation());
            X.Test->TestTrue(TEXT("Unshielded fruit moves away from the explosion"),X.Near->GetActorLocation().X>X.NearStart.X+2.f);
            X.Test->TestTrue(TEXT("Far fruit also receives a physical impulse"),FarDistance>1.f);
            X.Test->TestTrue(TEXT("Distance falloff makes the nearer fruit travel farther"),NearDistance>FarDistance*1.25f);
            X.Test->TestTrue(TEXT("A solid wall shields fruit from the blast"),FVector::Dist(X.ShieldedStart,X.Shielded->GetActorLocation())<1.f);
            X.Test->TestFalse(TEXT("Fruit never gains an explosive fuse"),X.Near->HasTimedFuse());
            X.Test->TestNull(TEXT("Blasted fruit remains unowned"),X.Near->GetOwner());
            X.Test->TestEqual(TEXT("Only the actual bomb was counted"),X.Mode->BombsUsed,X.Used+1);
            X.Test->TestEqual(TEXT("Fruit leaves no player bomb slot"),X.Mode->GetOwnedBombCount(X.Player),0);
            return true;
        });
    }
    Step(TEXT("Settle a banana inside player pickup range"),[](FFixture& X)
    {
        X.ClearBombs(); X.PlaceCharacter(X.Player,FVector2D(0,0));
        X.Player->FacePoint(FVector(500,0,5093));
        X.Near=X.Fruit(FVector(-100,0,5025),true);
        X.Used=X.Mode->BombsUsed;
    },[](FFixture& X){ return X.Near.IsValid() && X.Near->IsRestingBanana(); });
    Step(TEXT("Player cannot select or directly pick up fruit"),[](FFixture& X)
    {
        for (EBDBombType Type:{EBDBombType::Timed,EBDBombType::Impact,EBDBombType::Remote})
        {
            X.Mode->SetSelectedBombType(X.Player,Type);
            X.Test->TestNull(TEXT("Fruit excluded from all player bomb selections"),X.Mode->FindNearbyBomb(X.Player));
        }
        X.Test->TestFalse(TEXT("Direct player pickup is rejected"),X.Near->TryPickup(X.Player));
        X.Test->TestFalse(TEXT("Rejected fruit remains unheld"),X.Near->IsHeld());
        X.Test->TestTrue(TEXT("Rejected fruit keeps its physical body"),X.Near->Collision->IsSimulatingPhysics());
        X.Test->TestEqual(TEXT("Rejected pickup does not change usage"),X.Mode->BombsUsed,X.Used);
        X.Test->TestEqual(TEXT("Rejected pickup does not gain ownership"),X.Mode->GetOwnedBombCount(X.Player),0);
        X.Source=X.Mode->DrawBomb(X.Player);
        if (X.Require(X.Source.IsValid(),TEXT("Bomb action beside fruit still draws equipment")))
        {
            X.Test->TestFalse(TEXT("New equipment is not a banana"),X.Source->IsBanana());
            X.Test->TestTrue(TEXT("The actual bomb is held by the player"),X.Source->GetHolder()==X.Player);
            X.Test->TestEqual(TEXT("Only the new bomb is counted"),X.Mode->BombsUsed,X.Used+1);
            X.Source->Destroy();
        }
    },[](FFixture& X){ return true; });
    Step(TEXT("Keeper uses its existing food and eating behavior"),[](FFixture& X)
    {
        X.PlaceCharacter(X.Player,FVector2D(-600,-600));
        X.Keeper->bGateOpener=false;
        X.PlaceCharacter(X.Keeper,FVector2D(-180,0));
        X.Mode->Settings->EatingSeconds=1.2f;
        X.Keeper->AttractBanana(X.Near.Get());
        X.Keeper->SetActorTickEnabled(true);
    },[](FFixture& X)
    {
        if (!X.Keeper->IsEating()) return false;
        X.Test->TestTrue(TEXT("Keeper acquired the same physical banana"),X.Near.IsValid() && X.Near->GetConsumer()==X.Keeper);
        X.Test->TestEqual(TEXT("Eating never occupies the player's bomb slot"),X.Mode->GetOwnedBombCount(X.Player),0);
        X.Source=X.Mode->DrawBomb(X.Player);
        if (!X.Require(X.Source.IsValid(),TEXT("A second real blast can test carried food"))) return true;
        X.Source->Release(false,false);
        X.Source->SetActorLocation(X.Near->GetActorLocation()+FVector(180,0,0),false,nullptr,ETeleportType::TeleportPhysics);
        X.Source->Explode();
        X.Test->TestTrue(TEXT("Blasting a meal does not detach or detonate consumed fruit"),X.Near.IsValid() && X.Near->GetConsumer()==X.Keeper && X.Near->IsBeingEaten());
        X.Test->TestFalse(TEXT("Carried food stays outside physics impulse dispatch"),X.Near->Collision->IsSimulatingPhysics());
        return true;
    });
    Step(TEXT("Keeper finishes and consumes the meal"),{},[](FFixture& X)
    {
        if (X.Near.IsValid() && !X.Near->IsActorBeingDestroyed()) return false;
        X.Test->TestFalse(TEXT("Keeper leaves eating state after consumption"),X.Keeper->IsEating());
        X.Test->TestEqual(TEXT("Only the two real bombs add usage; food consumption does not"),X.Mode->BombsUsed,X.Used+2);
        X.PC->SetActorTickEnabled(true);
        return true;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
