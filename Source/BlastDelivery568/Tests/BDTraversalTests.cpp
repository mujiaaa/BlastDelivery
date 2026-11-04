#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "Editor.h"
#include "../BDTraversalLevels.h"
#include "../BDPracticeLevels.h"
#include "../BDAlphaSession.h"
#include "../BDAlphaPlayground.h"
#include "../BDBomb.h"
#include "../BDCharacter.h"
#include "../BDCrate.h"
#include "../BDPlayerController.h"
#include "../BDAudio.h"
#include "../BDThrowPreview.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "ImageUtils.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "UnrealClient.h"

namespace BDTraversalTests
{
class FStart final : public IAutomationLatentCommand
{
public:
    bool Update() override
    {
        FRequestPlaySessionParams P;
        auto* Settings=NewObject<ULevelEditorPlaySettings>();
        Settings->NewWindowWidth=1600; Settings->NewWindowHeight=1000;
        P.EditorPlaySettings=Settings;
        GEditor->RequestPlaySession(P);
        return true;
    }
};
void Shot(UWorld* World,const TCHAR* Name)
{
    if (!FParse::Param(FCommandLine::Get(),TEXT("BDTraversalScreenshots"))) return;
    FViewport* View=World->GetGameViewport() ? World->GetGameViewport()->Viewport : nullptr;
    TArray<FColor> Pixels;
    if (!View || !View->ReadPixels(Pixels)) return;
    const FIntPoint Size=View->GetSizeXY();
    TArray64<uint8> PNG; FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,PNG);
    const FString Folder=FPaths::ProjectSavedDir()/TEXT("Automation/TraversalShots");
    IFileManager::Get().MakeDirectory(*Folder,true);
    FFileHelper::SaveArrayToFile(PNG,*(Folder/Name));
}
class FTrial final : public IAutomationLatentCommand
{
    FAutomationTestBase* Test;
    bool bSpike;
    int32 Phase=0, Jump=0;
    double Started=FPlatformTime::Seconds();
    float Mark=0, LastLog=0;
    FVector Start=FVector::ZeroVector, Aim=FVector::ForwardVector;
    TWeakObjectPtr<ABDBomb> Bomb;
    bool bAirborne=false;
public:
    FTrial(FAutomationTestBase* In,bool bInSpike):Test(In),bSpike(bInSpike) {}
    bool Update() override
    {
        if (FPlatformTime::Seconds()-Started>100) { Test->AddError(TEXT("Traversal physics trial timed out")); return true; }
        UWorld* World=GEditor->PlayWorld;
        auto* Session=World ? World->GetGameInstance<UBDAlphaSession>() : nullptr;
        if (!Session) return false;
        if (Phase==0)
        {
            Session->ResetTuning(); Session->StartLevel(bSpike ? UBDAlphaSession::SpikeLevelIndex : UBDAlphaSession::CliffLevelIndex);
            ++Phase; return false;
        }
        auto* Mode=World->GetAuthGameMode<ABDTraversalGameMode>();
        auto* PC=Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(World,0));
        if (!Mode || !Mode->IsReady() || !PC || !Mode->Courier) return false;
        auto* Player=Mode->Courier.Get();
        auto* Move=Player->GetCharacterMovement();
        const float Now=World->GetTimeSeconds();
        auto Key=[&](FKey K,EInputEvent Event)
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(K,Event,Event==IE_Released?0.f:1.f));
            PC->PlayerTick(1.f/120.f);
        };
        auto Face=[&]()
        {
            Player->FacePoint(Player->GetActorLocation()+Aim*300);
            FVector2D Screen;
            if (PC->ProjectWorldLocationToScreen(Player->GetActorLocation()+Aim*300,Screen))
                PC->SetMouseLocation(FMath::RoundToInt(Screen.X),FMath::RoundToInt(Screen.Y));
        };
        auto Place=[&](FVector P,FVector D)
        {
            Move->StopMovementImmediately();
            Player->SetActorLocation(P,false,nullptr,ETeleportType::TeleportPhysics);
            Move->SetMovementMode(MOVE_Falling); Aim=D; Face(); Mark=Now;
        };
        auto Press=[&]()
        {
            Face(); Key(EKeys::LeftMouseButton,IE_Pressed);
            Bomb=Mode->GetBombForPlayer(Player); Mark=Now;
            Test->TestTrue(TEXT("Real LMB input draws the standard bomb"),Bomb.IsValid() && Bomb->IsHeld());
        };
        Face();
        if (Phase==1)
        {
            Test->TestTrue(TEXT("Shared body pushing remains enabled"),Mode->GetPhysicsSettings().bSlowCratePush);
            Test->TestEqual(TEXT("Uses the ordinary crate class"),Mode->Crate->GetClass(),ABDCrate::StaticClass());
            Test->TestEqual(TEXT("Unchanged shared crate mass"),Mode->Crate->MassKg,30.f);
            Test->TestEqual(TEXT("Unchanged shared crate damping"),Mode->Crate->LinearDamping,1.15f);
            if (bSpike)
            {
                FVector Pad=Mode->ShortThrowPosition(), Direction(1,.43f,0);
                FParse::Value(FCommandLine::Get(),TEXT("BDTraversalShortX="),Pad.X);
                FParse::Value(FCommandLine::Get(),TEXT("BDTraversalShortY="),Pad.Y);
                FParse::Value(FCommandLine::Get(),TEXT("BDTraversalShortAimX="),Direction.X);
                FParse::Value(FCommandLine::Get(),TEXT("BDTraversalShortAimY="),Direction.Y);
                Place(Pad,Direction.GetSafeNormal2D());
            }
            else Place(Mode->JumpTakeoff(Jump),-Mode->JumpDirection(Jump));
            ++Phase; return false;
        }
        if (!bSpike)
        {
            if (Phase==2 && Now-Mark>.6f)
            {
                if (Jump==0)
                {
                    Test->TestFalse(TEXT("Half-overlapping cliff crate does not win"),Mode->Goal->ContainsCrate(Mode->Crate));
                    Shot(World,TEXT("cliff-start.png"));
                }
                Start=Player->GetActorLocation(); Press(); bAirborne=false; LastLog=Now; Phase=3; return false;
            }
            if (Phase==3)
            {
                if (Now-LastLog>.5f)
                {
                    Test->AddInfo(FString::Printf(TEXT("JUMP %d t=%.2f player=%s velocity=%s facing=%s held=%d"),Jump+1,Now-Mark,
                        *Player->GetActorLocation().ToString(),*Player->GetVelocity().ToString(),*Player->GetActorForwardVector().ToString(),Bomb.IsValid())); LastLog=Now;
                }
                if (Bomb.IsValid()) return false;
                Key(EKeys::LeftMouseButton,IE_Released); bAirborne|=Move->IsFalling();
                if (!bAirborne || !Move->IsMovingOnGround()) return false;
                const FVector End=Player->GetActorLocation();
                Test->AddInfo(FString::Printf(TEXT("Jump %d: natural held detonation, flight displacement %.1f cm; landing %s"),Jump+1,FVector::Dist2D(Start,End),*End.ToString()));
                FHitResult Floor; FCollisionQueryParams Q(SCENE_QUERY_STAT(TraversalLanding),false,Player);
                World->LineTraceSingleByChannel(Floor,End,End-FVector(0,0,150),ECC_Visibility,Q);
                const FName Expected(*FString::Printf(TEXT("Cliff platform %d"),Jump+1));
                if (!Test->TestTrue(TEXT("One unmodified held bomb lands on the next platform"),Floor.GetActor() && Floor.GetActor()->ActorHasTag(Expected))) return true;
                ++Jump;
                if (Jump<3) { Place(Mode->JumpTakeoff(Jump),-Mode->JumpDirection(Jump)); Phase=2; }
                else { Place(FVector(4690,-320,94),FVector(-1,0,0)); Phase=4; }
                return false;
            }
            if (Phase==4 && Now-Mark>.5f)
            {
                Shot(World,TEXT("cliff-push.png"));
                Test->TestTrue(TEXT("The final crate has not moved during the jumps"),Mode->Crate->GetActorLocation().Equals(FVector(4550,-320,61),4));
                Test->TestTrue(TEXT("Cliff goal surface is approximately doubled"),FMath::IsNearlyEqual(Mode->Goal->Extent.X*Mode->Goal->Extent.Y/(70.f*70.f),2.f,.05f));
                Test->TestEqual(TEXT("Enlarged goal remains flush with the cliff edge"),Mode->Goal->GetActorLocation().X-Mode->Goal->Extent.X,4350.0);
                Key(EKeys::A,IE_Pressed); Phase=5; Mark=Now;
            }
            if (Phase==5)
            {
                if (Mode->Crate->GetActorLocation().X<=4482)
                { Key(EKeys::A,IE_Released); Phase=6; Mark=Now; }
                else if (Now-Mark>9) { Key(EKeys::A,IE_Released); Test->AddError(TEXT("Body contact did not move cliff cargo into the goal")); return true; }
            }
            if (Phase==6 && (Mode->bCompleted || Now-Mark>1.5f))
            {
                Test->TestTrue(TEXT("Gentle body push and settling complete Cliff"),Mode->bCompleted);
                Test->TestEqual(TEXT("Cliff needs only its three jumping bombs"),Mode->BombsUsed,3);
                Shot(World,TEXT("cliff-complete.png")); return true;
            }
            return false;
        }
        if (Phase==2 && Now-Mark>.6f)
        { Shot(World,TEXT("spikes-start.png")); Press(); Phase=3; return false; }
        float ShortHold=.2f;
        FParse::Value(FCommandLine::Get(),TEXT("BDTraversalShortHold="),ShortHold);
        if (Phase==3 && Now-Mark>=ShortHold)
        {
            if (!Bomb.IsValid()) { Test->AddError(TEXT("Missing short-charge bomb")); return true; }
            Test->AddInfo(FString::Printf(TEXT("Short release: charge %.3f, position %s, velocity %s"),Bomb->GetChargeFraction(),*Bomb->GetActorLocation().ToString(),*Bomb->GetThrowVelocity(Player->GetActorForwardVector()).ToString()));
            Key(EKeys::LeftMouseButton,IE_Released); Phase=4; Mark=Now; LastLog=Now;
        }
        if (Phase==4 || Phase==7)
        {
            if (Now-LastLog>.5f)
            {
                Test->AddInfo(FString::Printf(TEXT("%s t=%.2f bomb=%s crate=%s velocity=%s blue=%d pink=%d"),Phase==4?TEXT("SHORT"):TEXT("LONG"),Now-Mark,
                    Bomb.IsValid()?*Bomb->GetActorLocation().ToString():TEXT("exploded"),*Mode->Crate->GetActorLocation().ToString(),
                    *Mode->Crate->Mesh->GetPhysicsLinearVelocity().ToString(),Mode->BlueButton->bActivated,Mode->PinkButton->bActivated));
                LastLog=Now;
            }
            if (Now-Mark<8) return false;
            if (Phase==4)
            {
                Shot(World,TEXT("spikes-blue.png"));
                if (!Test->TestTrue(TEXT("Short throw pushes and settles cargo on blue"),Mode->BlueButton->bActivated)) return true;
                Test->TestFalse(TEXT("Blue never opens pink"),Mode->PinkButton->bActivated);
                FVector Pad=Mode->LongThrowPosition();
                FVector Direction=Mode->LongThrowDirection();
                FParse::Value(FCommandLine::Get(),TEXT("BDTraversalLongY="),Pad.Y);
                FParse::Value(FCommandLine::Get(),TEXT("BDTraversalLongX="),Pad.X);
                FParse::Value(FCommandLine::Get(),TEXT("BDTraversalLongAimX="),Direction.X);
                FParse::Value(FCommandLine::Get(),TEXT("BDTraversalLongAimY="),Direction.Y);
                Place(Pad,Direction.GetSafeNormal2D()); Phase=5;
            }
            else
            {
                Shot(World,TEXT("spikes-pink.png"));
                if (!Test->TestTrue(TEXT("Maximum throw pushes and settles cargo on pink"),Mode->PinkButton->bActivated)) return true;
                Test->TestTrue(TEXT("Blue stays latched after the crate leaves"),Mode->BlueButton->bActivated && Mode->BlueButton->Spikes->IsRetracted());
                const FVector D=(Mode->Goal->GetActorLocation()-Mode->Crate->GetActorLocation()).GetSafeNormal2D();
                FVector At=Mode->Crate->GetActorLocation()-D*320; At.Z=94;
                Place(At,D); Phase=8;
            }
        }
        if (Phase==5 && Now-Mark>1) { Press(); Phase=6; }
        if (Phase==6 && Bomb.IsValid() && Bomb->GetChargeFraction()>=1)
        {
            Test->AddInfo(FString::Printf(TEXT("Long release: position %s velocity %s"),*Bomb->GetActorLocation().ToString(),*Bomb->GetThrowVelocity(Player->GetActorForwardVector()).ToString()));
            Key(EKeys::LeftMouseButton,IE_Released); Phase=7; Mark=Now; LastLog=Now;
        }
        if (Phase==8 && Now-Mark>.6f) { Press(); Key(EKeys::LeftMouseButton,IE_Released); Phase=9; Mark=Now; LastLog=Now; }
        if (Phase==9)
        {
            if (Now-LastLog>.5f)
            {
                Test->AddInfo(FString::Printf(TEXT("DELIVERY t=%.2f bomb=%s crate=%s"),Now-Mark,
                    Bomb.IsValid()?*Bomb->GetActorLocation().ToString():TEXT("exploded"),*Mode->Crate->GetActorLocation().ToString())); LastLog=Now;
            }
            if (Mode->bCompleted || Now-Mark>9)
            {
                Test->TestTrue(TEXT("The same crate can be delivered and settled in the final green goal"),Mode->bCompleted);
                Shot(World,TEXT("spikes-complete.png")); return true;
            }
        }
        return false;
    }
};

class FMechanisms final : public IAutomationLatentCommand
{
    FAutomationTestBase* Test;
    int32 Phase=0;
    float Mark=0;
    double Started=FPlatformTime::Seconds();
public:
    explicit FMechanisms(FAutomationTestBase* In):Test(In) {}
    bool Update() override
    {
        if (FPlatformTime::Seconds()-Started>30) { Test->AddError(TEXT("Spike mechanism fixture timed out")); return true; }
        UWorld* W=GEditor->PlayWorld;
        auto* S=W ? W->GetGameInstance<UBDAlphaSession>() : nullptr;
        if (!S) return false;
        if (Phase==0) { S->StartLevel(UBDAlphaSession::SpikeLevelIndex); Phase=1; return false; }
        auto* M=W->GetAuthGameMode<ABDSpikeGameMode>();
        if (!M || !M->IsReady()) return false;
        if (Phase==4)
        {
            Test->TestFalse(TEXT("Restart resets blue latch"),M->BlueButton->bActivated);
            Test->TestFalse(TEXT("Restart resets pink latch"),M->PinkButton->bActivated);
            Test->TestFalse(TEXT("Restart raises blue spikes"),M->BlueButton->Spikes->IsRetracted());
            Test->TestFalse(TEXT("Restart raises pink spikes"),M->PinkButton->Spikes->IsRetracted());
            return true;
        }
        auto* PC=Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(W,0));
        auto Key=[&](FKey K,EInputEvent E) { PC->InputKey(FInputKeyEventArgs::CreateSimulated(K,E,E==IE_Released?0.f:1.f)); PC->PlayerTick(1.f/120.f); };
        if (Phase==1) { Key(EKeys::S,IE_Pressed); Mark=W->GetTimeSeconds(); Phase=2; return false; }
        if (Phase==2)
        {
            if (W->GetTimeSeconds()-Mark<1.1f) return false;
            Key(EKeys::S,IE_Released);
            Test->TestTrue(TEXT("Raised blue spikes block actual walking input"),M->Courier->GetActorLocation().Y<-290);
            Key(EKeys::D,IE_Pressed); Mark=W->GetTimeSeconds(); Phase=3; return false;
        }
        if (W->GetTimeSeconds()-Mark<.5f) return false;
        Key(EKeys::D,IE_Released);
        Test->TestTrue(TEXT("Raised pink spikes block actual walking input"),M->Courier->GetActorLocation().X<160);
        int32 HintCircles=0;
        for (TActorIterator<AActor> It(W); It; ++It) if (It->ActorHasTag(TEXT("Traversal floor marker"))) ++HintCircles;
        Test->TestEqual(TEXT("Only the decorative ground circles were removed"),HintCircles,0);
        for (auto* B:{M->BlueButton.Get(),M->PinkButton.Get()})
        {
            const FVector Center=B->Spikes->GetActorLocation(), Across=B->Spikes->GetActorRightVector()*140;
            for (ECollisionChannel Channel:{ECC_PhysicsBody,ECC_Visibility})
            {
                FHitResult H; FCollisionQueryParams Q(SCENE_QUERY_STAT(SpikeBombPass),false,M->Courier);
                Test->TestFalse(TEXT("Bomb and grip/preview queries pass through raised spikes"),W->SweepSingleByChannel(H,
                    Center-Across,Center+Across,FQuat::Identity,Channel,FCollisionShape::MakeSphere(12),Q));
            }
        }
        for (FVector P:{FVector(700,-600,200),FVector(800,800,200)})
        {
            FHitResult H;
            Test->TestFalse(TEXT("White sketch areas have no supporting collision"),W->LineTraceSingleByChannel(H,P,P-FVector(0,0,2200),ECC_Visibility));
        }
        for (const auto* B:{M->BlueButton.Get(),M->PinkButton.Get()})
            for (float X:{-1.f,1.f}) for (float Y:{-1.f,1.f})
            {
                const FVector P=B->GetActorLocation()+FVector(X*B->HalfSize.X,Y*B->HalfSize.Y,200);
                FHitResult H;
                Test->TestTrue(TEXT("Every button corner is over walkable floor"),W->LineTraceSingleByChannel(H,P,P-FVector(0,0,220),ECC_Visibility) && H.ImpactNormal.Z>.9f);
            }
        auto* C=M->Crate.Get();
        auto Place=[&](FVector P,FVector Velocity=FVector::ZeroVector)
        {
            C->Mesh->SetSimulatePhysics(true);
            C->SetActorLocationAndRotation(P,FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
            C->Mesh->SetPhysicsLinearVelocity(Velocity); C->Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
        };
        const FVector Original=C->GetActorLocation();
        Place(M->Goal->GetActorLocation()+FVector(0,0,-39)); M->Tick(2.f);
        Test->TestFalse(TEXT("Cargo at the goal cannot skip either spike latch"),M->bCompleted);
        Place(Original);
        M->Courier->SetActorLocation(M->BlueButton->GetActorLocation()+FVector(0,0,94),false,nullptr,ETeleportType::TeleportPhysics);
        M->BlueButton->Tick(2.f);
        Test->TestFalse(TEXT("Standing on a button cannot activate it"),M->BlueButton->bActivated);
        for (auto* B:{M->BlueButton.Get(),M->PinkButton.Get()})
        {
            auto* Audio=UBDAudioSubsystem::Get(W);
            const int32 SoundsBefore=Audio->GetPlayCount(EBDSound::SpikeRetract);
            const FVector Partial=B->GetActorLocation()+FVector(B->HalfSize.X+55,0,61);
            Place(Partial,FVector(100,0,0));
            Test->TestTrue(TEXT("Only five centimetres of cargo overlap is sufficient spatially"),B->OverlapsSupportedCrate(C));
            B->Tick(2.f); Test->TestFalse(TEXT("Moving cargo never activates a button"),B->bActivated);
            Place(Partial); B->Tick(.6f); Test->TestFalse(TEXT("Settling timer must elapse"),B->bActivated);
            Place(Original); B->Tick(.1f); Place(Partial); B->Tick(.5f);
            Test->TestFalse(TEXT("Leaving a button resets its settling timer"),B->bActivated);
            B->Tick(.51f); Test->TestTrue(TEXT("Settled partial overlap latches the button"),B->bActivated);
            Test->TestEqual(TEXT("Retraction plays its mechanical sound once"),Audio->GetPlayCount(EBDSound::SpikeRetract),SoundsBefore+1);
            B->Spikes->Retract();
            const float Z=B->Spikes->GetActorLocation().Z;
            B->Spikes->Tick(.4f);
            Test->TestTrue(TEXT("Retraction animates downward before opening"),B->Spikes->GetActorLocation().Z<Z && !B->Spikes->IsRetracted());
            B->Spikes->Tick(.41f);
            Test->TestEqual(TEXT("Repeated activation and animation ticks cannot repeat the sound"),Audio->GetPlayCount(EBDSound::SpikeRetract),SoundsBefore+1);
            Test->TestTrue(TEXT("Fully retracted spikes have no blocking collision"),B->Spikes->Collision->GetCollisionEnabled()==ECollisionEnabled::NoCollision);
            Place(Original); B->Tick(2.f);
            Test->TestTrue(TEXT("Latch persists after cargo leaves"),B->bActivated);
            if (B==M->BlueButton) Test->TestFalse(TEXT("Blue button cannot activate pink spikes"),M->PinkButton->Spikes->IsActivated());
        }
        S->Replay(); Phase=4; return false;
    }
};
class FRecovery final : public IAutomationLatentCommand
{
    FAutomationTestBase* Test;
    bool bSpike;
    int32 Phase=0;
    float Mark=0;
    double Deadline=FPlatformTime::Seconds()+35;
    FVector PlayerSafe, CargoSafe, OtherPosition;
public:
    FRecovery(FAutomationTestBase* In,bool Spike):Test(In),bSpike(Spike) {}
    bool Update() override
    {
        if (FPlatformTime::Seconds()>Deadline) { Test->AddError(TEXT("Safe respawn test timed out")); return true; }
        UWorld* W=GEditor->PlayWorld;
        auto* S=W ? W->GetGameInstance<UBDAlphaSession>() : nullptr;
        if (!S) return false;
        if (Phase==0) { S->StartLevel(bSpike?UBDAlphaSession::SpikeLevelIndex:UBDAlphaSession::CliffLevelIndex); Phase=1; return false; }
        auto* M=W->GetAuthGameMode<ABDTraversalGameMode>();
        if (!M || !M->IsReady()) return false;
        auto* P=M->Courier.Get(); auto* C=M->Crate.Get(); auto* Move=P->GetCharacterMovement();
        const float Now=W->GetTimeSeconds();
        auto PlaceCargo=[&](FVector At)
        {
            C->Mesh->SetSimulatePhysics(true);
            C->SetActorLocationAndRotation(At,FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
            C->Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector); C->Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
        };
        auto DropPlayer=[&]()
        {
            P->SetActorLocation(P->GetActorLocation()+FVector(0,0,-800),false,nullptr,ETeleportType::TeleportPhysics);
            Move->SetMovementMode(MOVE_Falling); Move->Velocity=FVector(200,100,-900); Mark=Now;
        };
        if (Phase==1)
        {
            const FVector At=bSpike ? FVector(-70,400,94) : M->PlatformCenter(1)+FVector(0,0,94);
            Move->StopMovementImmediately(); P->SetActorLocation(At,false,nullptr,ETeleportType::TeleportPhysics); Move->SetMovementMode(MOVE_Falling);
            PlaceCargo(bSpike ? FVector(1050,-230,63) : M->PlatformCenter(2)+FVector(0,0,63));
            if (bSpike) { M->BlueButton->bActivated=true; M->BlueButton->Spikes->Retract(); }
            Mark=Now; Phase=2; return false;
        }
        if (Now-Mark<1.3f) return false;
        if (Phase==2)
        {
            PlayerSafe=P->GetSpawnPosition(); CargoSafe=C->GetSpawnPosition();
            Test->TestTrue(TEXT("Player checkpoint follows stable ground on the later platform/path"),FVector::Dist2D(PlayerSafe,P->GetActorLocation())<4);
            Test->TestTrue(TEXT("Crate checkpoint independently follows its settled position"),FVector::Dist2D(CargoSafe,C->GetActorLocation())<4);
            // Reject an edge even while the character's centre still has support.
            const FVector Edge=bSpike ? FVector(-180,400,94) : M->PlatformCenter(1)+FVector(240,0,94);
            P->SetActorLocation(Edge,false,nullptr,ETeleportType::TeleportPhysics); Move->SetMovementMode(MOVE_Walking);
            M->Tick(.5f);
            Test->TestTrue(TEXT("A supported centre near a cliff is not a safe checkpoint"),P->GetSpawnPosition().Equals(PlayerSafe,.1));
            OtherPosition=C->GetActorLocation(); DropPlayer(); Phase=3; return false;
        }
        if (Phase==3)
        {
            Test->TestFalse(TEXT("Player finishes its independent respawn"),P->IsRecovering());
            Test->TestTrue(TEXT("Player returns to its last safe position"),FVector::Dist2D(P->GetActorLocation(),PlayerSafe)<4);
            Test->TestTrue(TEXT("Player respawn clears velocity"),P->GetVelocity().Size()<3);
            Test->TestTrue(TEXT("Player falling does not move the crate"),C->GetActorLocation().Equals(OtherPosition,3));
            Test->TestTrue(TEXT("Player falling preserves the crate checkpoint"),C->GetSpawnPosition().Equals(CargoSafe,.1));
            if (bSpike) Test->TestTrue(TEXT("Falling preserves the blue spike latch"),M->BlueButton->bActivated && M->BlueButton->Spikes->IsRetracted());
            OtherPosition=P->GetActorLocation();
            const FVector CargoEdge=bSpike ? CargoSafe+FVector(.532f,.846f,0)*170.f
                : M->PlatformCenter(2)+FVector(240,0,62);
            PlaceCargo(CargoEdge); M->Tick(.5f);
            Test->TestTrue(TEXT("Cargo with an unsafe footprint at the edge cannot replace its checkpoint"),C->GetSpawnPosition().Equals(CargoSafe,.1));
            // A fast-moving crate must not replace its settled checkpoint.
            PlaceCargo(CargoSafe+FVector(25,0,0)); C->Mesh->SetPhysicsLinearVelocity(FVector(200,0,0)); M->Tick(.5f);
            Test->TestTrue(TEXT("Sliding cargo cannot write a stable checkpoint"),C->GetSpawnPosition().Equals(CargoSafe,.1));
            PlaceCargo(CargoSafe-FVector(0,0,800)); C->Mesh->SetPhysicsLinearVelocity(FVector(100,0,-900));
            Mark=Now; Phase=4; return false;
        }
        if (Phase==4)
        {
            Test->TestFalse(TEXT("Cargo finishes its independent respawn"),C->IsRecovering());
            Test->TestTrue(TEXT("Cargo returns to its own last settled position"),FVector::Dist2D(C->GetActorLocation(),CargoSafe)<4);
            Test->TestTrue(TEXT("Cargo respawn clears linear and angular velocity"),C->Mesh->GetPhysicsLinearVelocity().Size()<3 && C->Mesh->GetPhysicsAngularVelocityInRadians().Size()<.01f);
            Test->TestTrue(TEXT("Cargo falling leaves the player where they were"),P->GetActorLocation().Equals(OtherPosition,3));
            // Occupy the saved player position before its next fall. Recovery
            // must find nearby clear ground instead of intersecting the cargo.
            PlaceCargo(FVector(PlayerSafe.X,PlayerSafe.Y,62)); DropPlayer(); Phase=5; return false;
        }
        Test->TestTrue(TEXT("Occupied checkpoint is resolved locally"),FVector::Dist2D(P->GetActorLocation(),PlayerSafe)<=201
            && FVector::Dist2D(P->GetActorLocation(),PlayerSafe)>100);
        Test->TestTrue(TEXT("Resolved respawn remains grounded"),Move->IsMovingOnGround());
        Test->TestTrue(TEXT("Respawn does not displace the occupying crate"),FVector::Dist2D(C->GetActorLocation(),PlayerSafe)<3);
        return true;
    }
};
class FProgression final : public IAutomationLatentCommand
{
    FAutomationTestBase* Test;
    int32 Stage=-1;
    double Started=FPlatformTime::Seconds();
public:
    explicit FProgression(FAutomationTestBase* In):Test(In) {}
    bool Update() override
    {
        if (FPlatformTime::Seconds()-Started>60) { Test->AddError(TEXT("New level progression timed out")); return true; }
        UWorld* W=GEditor->PlayWorld;
        auto* S=W ? W->GetGameInstance<UBDAlphaSession>() : nullptr;
        if (!S) return false;
        if (Stage<0) { S->StartTutorial(); Stage=0; return false; }
        auto* M=W->GetAuthGameMode<ABDGameMode>();
        if (!M || !UGameplayStatics::GetPlayerPawn(W,0)) return false;
        if (Stage==0 && Cast<ABDTutorialGameMode>(M))
        {
            Test->TestEqual(TEXT("Existing corridor remains the tutorial"),CastChecked<ABDTutorialGameMode>(M)->GetScene(),EBDTutorialScene::ChargeCorridor);
            S->NextLevel(); ++Stage;
        }
        else if (Stage==1 && Cast<ABDShortTossGameMode>(M) && Cast<ABDPracticeGameMode>(M)->IsReady())
        { Test->TestEqual(TEXT("Tutorial advances to Short Toss"),S->GetCurrentLevelIndex(),UBDAlphaSession::ShortTossLevelIndex); S->NextLevel(); ++Stage; }
        else if (Stage==2 && Cast<ABDLongTossGameMode>(M) && Cast<ABDPracticeGameMode>(M)->IsReady())
        { Test->TestEqual(TEXT("Short Toss advances to Long Toss"),S->GetCurrentLevelIndex(),UBDAlphaSession::LongTossLevelIndex); S->NextLevel(); ++Stage; }
        else if (Stage==3 && Cast<ABDTimingPracticeGameMode>(M) && Cast<ABDPracticeGameMode>(M)->IsReady())
        { Test->TestEqual(TEXT("Long Toss advances to Timing"),S->GetCurrentLevelIndex(),UBDAlphaSession::TimingLevelIndex); S->NextLevel(); ++Stage; }
        else if (Stage==4 && Cast<ABDCliffGameMode>(M))
        { Test->TestEqual(TEXT("Timing advances to the original Cliff"),S->GetCurrentLevelIndex(),UBDAlphaSession::CliffLevelIndex); S->NextLevel(); ++Stage; }
        else if (Stage==5 && Cast<ABDSpikeGameMode>(M))
        { Test->TestEqual(TEXT("Cliff advances to Spikes"),S->GetCurrentLevelIndex(),UBDAlphaSession::SpikeLevelIndex); S->NextLevel(); ++Stage; }
        else if (Stage==6 && Cast<ABDAlphaPlaygroundGameMode>(M))
        { Test->TestEqual(TEXT("Spikes advances to the original Playground"),S->GetCurrentLevelIndex(),UBDAlphaSession::PlaygroundLevelIndex); return true; }
        return false;
    }
};
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDCliffTrial,"BlastDelivery.Traversal.CliffPhysicalSolution",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDCliffTrial::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDTraversalTests::FStart>());
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDTraversalTests::FTrial>(this,false));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand()); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDSpikeTrial,"BlastDelivery.Traversal.SpikePhysicalSolution",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDSpikeTrial::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDTraversalTests::FStart>());
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDTraversalTests::FTrial>(this,true));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand()); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDSpikeMechanisms,"BlastDelivery.Traversal.SpikeMechanismsAndRestart",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDSpikeMechanisms::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDTraversalTests::FStart>());
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDTraversalTests::FMechanisms>(this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand()); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDTraversalProgression,"BlastDelivery.Traversal.CatalogProgression",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDTraversalProgression::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDTraversalTests::FStart>());
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDTraversalTests::FProgression>(this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand()); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDCliffRecovery,"BlastDelivery.Traversal.CliffSafeRespawn",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDCliffRecovery::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDTraversalTests::FStart>());
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDTraversalTests::FRecovery>(this,false));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand()); return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDSpikeRecovery,"BlastDelivery.Traversal.SpikeSafeRespawn",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDSpikeRecovery::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDTraversalTests::FStart>());
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDTraversalTests::FRecovery>(this,true));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand()); return true;
}
#endif
