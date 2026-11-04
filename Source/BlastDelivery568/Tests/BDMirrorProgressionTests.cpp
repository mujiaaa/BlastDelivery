#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "Editor.h"
#include "../BDAlphaSession.h"
#include "../BDMirrorLab.h"
#include "../BDCharacter.h"
#include "../BDCrate.h"
#include "../BDBomb.h"
#include "../BDPuzzleActors.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/GameViewportClient.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "UnrealClient.h"

namespace BDMirrorReferenceTests
{
// Real geometry, optical tracing, explosion notifications and Chaos delivery.
// Bomb placements and the final cargo shot are controlled fixtures, not an
// assertion that an unaided player walkthrough has been automated.
class FRun final : public IAutomationLatentCommand
{
    FAutomationTestBase* Test;
    int32 Phase=0;
    double Started=FPlatformTime::Seconds();
    float Mark=0;
    FVector CargoStart,DeliveryStart;

    static void Shot(UWorld* World,const TCHAR* Name)
    {
        if (!FParse::Param(FCommandLine::Get(),TEXT("BDAlphaScreenshots"))
            || !World->GetGameViewport() || !World->GetGameViewport()->Viewport) return;
        const FString Folder=FPaths::ProjectSavedDir()/TEXT("Automation/MirrorReferenceShots");
        IFileManager::Get().MakeDirectory(*Folder,true);
        FViewport* Viewport=World->GetGameViewport()->Viewport;
        TArray<FColor> Pixels;
        if (!Viewport->ReadPixels(Pixels)) return;
        const FIntPoint Size=Viewport->GetSizeXY(); TArray64<uint8> PNG;
        FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,PNG);
        FFileHelper::SaveArrayToFile(PNG,*(Folder/FString::Printf(TEXT("%s.png"),Name)));
    }
    static void Refresh(ABDAlphaMirrorGameMode* Mode)
    { for (ABDMirrorLaser* Laser:Mode->GetLasers()) if (IsValid(Laser)) Laser->RefreshPath(); }
    static bool Settled(ABDAlphaMirrorGameMode* Mode)
    {
        for (ABDRotatingLaserMirror* Mirror:Mode->GetMirrors())
            if (Mirror->IsTurning() || Mirror->GetPendingTurns()>0) return false;
        return true;
    }
    static bool BeamAt(ABDAlphaMirrorGameMode* Mode,FVector A,FVector B,float Radius=60.f)
    {
        A.Z=B.Z=75;
        for (ABDMirrorLaser* Laser:Mode->GetLasers()) if (Laser->IntersectsBeam(A,B,Radius)) return true;
        return false;
    }
    bool Blast(ABDAlphaMirrorGameMode* Mode,ABDCharacter* Player,FVector Position)
    {
        Position.Z=57; Refresh(Mode);
        Test->TestFalse(TEXT("Real bomb fixture is outside the active laser beams"),BeamAt(Mode,Position,Position,57));
        Mode->SetSelectedBombType(Player,EBDBombType::Timed);
        Player->FacePoint(Player->GetActorLocation()+FVector(0,-200,0));
        ABDBomb* Bomb=Mode->DrawBomb(Player);
        if (!Test->TestNotNull(TEXT("A current timed bomb can be drawn at the safe spawn"),Bomb)) return false;
        Bomb->Release(false,false);
        Bomb->SetActorLocation(Position,false,nullptr,ETeleportType::TeleportPhysics);
        Bomb->Collision->SetPhysicsLinearVelocity(FVector::ZeroVector);
        Test->TestEqual(TEXT("Switch and delivery fixtures use an uncharged bomb"),Bomb->GetChargeFraction(),0.f);
        Bomb->Explode();
        return true;
    }
    static void SetCargo(ABDAlphaMirrorGameMode* Mode,FVector Position,bool Simulate=false)
    {
        Mode->Crate->Mesh->SetSimulatePhysics(false);
        Mode->Crate->SetActorLocationAndRotation(Position,FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
        Mode->Crate->Mesh->UpdateBounds();
        Mode->Crate->Mesh->SetSimulatePhysics(Simulate);
        if (Simulate)
        {
            Mode->Crate->Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector);
            Mode->Crate->Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
        }
    }
    void CheckCargoClearance(UWorld* World,ABDAlphaMirrorGameMode* Mode,ABDCharacter* Player)
    {
        // The oversized cargo uses the roomy bottom/right lanes. The narrow
        // diagonal gap between the two bases is deliberately not assumed to fit.
        const TArray<FVector> Path={FVector(-520,520,96),FVector(600,520,96),FVector(600,-550,96)};
        FCollisionQueryParams Query(SCENE_QUERY_STAT(MirrorReferenceCargoClearance),false,Player);
        Query.AddIgnoredActor(Mode->Crate);
        for (int32 I=1;I<Path.Num();++I)
        {
            FHitResult Hit;
            Test->TestFalse(TEXT("Outer delivery lanes physically fit the enlarged 180cm crate"),
                World->SweepSingleByChannel(Hit,Path[I-1],Path[I],FQuat::Identity,ECC_Visibility,
                    FCollisionShape::MakeBox(FVector(90)),Query));
        }
    }
    void CheckEmitterClicks(ABDAlphaMirrorGameMode* Mode,UBDAlphaSession* Session)
    {
        for (ABDMirrorLaser* Laser:Mode->GetLasers())
        {
            const FVector Old=Laser->GetActorLocation(),Facing=Laser->GetBeamDirection();
            auto Click=[&]() {return Mode->TrySwapEdgeEmitterAtRay(Laser->GetActorLocation()+FVector(0,0,1000),FVector(0,0,-1));};
            Test->TestTrue(TEXT("Each edge emitter still responds to debug clicks"),Click());
            Test->TestTrue(TEXT("Debug click moves the emitter to its alternate wall"),FVector::DistSquared(Old,Laser->GetActorLocation())>100);
            Test->TestTrue(TEXT("Alternate emitter remains within the room"),
                FMath::Abs(Laser->GetActorLocation().X)<=Mode->GetRoomHalfExtent()
                && FMath::Abs(Laser->GetActorLocation().Y)<=Mode->GetRoomHalfExtent());
            Test->TestTrue(TEXT("Second click restores the emitter"),Click());
            Test->TestTrue(TEXT("Emitter position and direction survive a debug round trip"),
                Laser->GetActorLocation().Equals(Old,.01f) && Laser->GetBeamDirection().Equals(Facing,.001f));
        }
        Session->TogglePause();
        auto* Mirror=Mode->GetMirrors()[0].Get();
        Test->TestFalse(TEXT("Paused gameplay cannot rotate a debug base"),
            Mode->TryRotateBaseAtRay(Mirror->GetSwitchPosition()+FVector(0,0,1000),FVector(0,0,-1)));
        Session->Resume(); Refresh(Mode);
    }
public:
    explicit FRun(FAutomationTestBase* In):Test(In) {}
    bool Update() override
    {
        if (FPlatformTime::Seconds()-Started>50)
        { Test->AddError(FString::Printf(TEXT("Reference mirror validation timed out at phase %d"),Phase)); return true; }
        UWorld* World=GEditor->PlayWorld;
        auto* Session=World?World->GetGameInstance<UBDAlphaSession>():nullptr;
        if (!Session) return false;
        if (Phase==0) { Session->ResetTuning(); Session->StartLevel(UBDAlphaSession::FirstMirrorLevelIndex); ++Phase; return false; }
        auto* Mode=World->GetAuthGameMode<ABDAlphaMirrorGameMode>();
        auto* Player=Cast<ABDCharacter>(UGameplayStatics::GetPlayerPawn(World,0));
        if (!Mode || !Mode->IsRoomReady() || !Player || !Mode->Crate || !Mode->Goal) return false;
        if (Phase==1) { Mark=World->GetTimeSeconds(); ++Phase; return false; }
        if (Phase==2)
        {
            if (World->GetTimeSeconds()-Mark<1) return false;
            Test->TestEqual(TEXT("Only one Mirror is offered in the catalog"),UBDAlphaSession::MirrorLevelCount,1);
            Test->TestEqual(TEXT("The catalog retains the seven existing levels and three practice rooms"),UBDAlphaSession::LevelCount,10);
            Test->TestEqual(TEXT("The active Mirror uses the reference layout"),Mode->GetStageLayout(),3);
            Test->TestEqual(TEXT("Reference room has exactly two mirrors"),Mode->GetMirrors().Num(),2);
            Test->TestEqual(TEXT("Reference room has exactly two edge lasers"),Mode->GetLasers().Num(),2);
            if (Mode->GetMirrors().Num()!=2 || Mode->GetLasers().Num()!=2) return true;
            Test->TestNull(TEXT("Reference room has no central emitter"),Mode->GetCentralEmitter());
            Test->TestEqual(TEXT("Reference room has no glass walls"),Mode->GetGlassWalls().Num(),0);
            Test->TestEqual(TEXT("Reference room retains its 18m square footprint"),Mode->GetRoomHalfExtent(),900.f);
            Test->TestEqual(TEXT("Courier keeps the current enlarged physics profile"),Mode->GetPhysicsSettings().PlayerSize,1.5f);
            Test->TestTrue(TEXT("Goal is relocated to the northeast"),Mode->Goal->GetActorLocation().Equals(FVector(600,-550,180),.01));
            Test->TestTrue(TEXT("Large goal remains fully inside the boundary"),Mode->Goal->Extent.Equals(FVector(230,230,180),.01));
            Test->TestTrue(TEXT("Upper-left mirror matches the reference"),Mode->GetMirrors()[0]->GetActorLocation().Equals(FVector(-100,-200,0),.01));
            Test->TestTrue(TEXT("Lower-right mirror matches the reference"),Mode->GetMirrors()[1]->GetActorLocation().Equals(FVector(200,100,0),.01));
            CargoStart=Mode->Crate->GetActorLocation(); Refresh(Mode);
            for (int32 I=0;I<2;++I)
            {
                Test->TestEqual(TEXT("Both mirror panes start in the reference slash orientation"),Mode->GetMirrors()[I]->GetCurrentYaw(),135.f);
                const auto& Points=Mode->GetLasers()[I]->GetBeamPoints();
                Test->TestEqual(TEXT("Each initial beam has an incoming and a reflected segment"),Points.Num(),3);
                if (Points.Num()==3)
                {
                    Test->TestTrue(TEXT("Initial ray reflects at its own mirror"),Points[1].Equals(Mode->GetMirrors()[I]->GetActorLocation()+FVector(0,0,75),.1));
                    Test->TestTrue(TEXT("Left beam exits north and right beam exits south"),I==0?Points[2].Y<-800:Points[2].Y>800);
                }
            }
            Test->TestFalse(TEXT("Courier has a laser-safe initial position"),BeamAt(Mode,Player->GetActorLocation(),Player->GetActorLocation()));
            Test->TestFalse(TEXT("Cargo has a laser-safe initial position"),BeamAt(Mode,CargoStart,CargoStart,90));
            Test->TestTrue(TEXT("Initial right-hand reflection crosses the bottom delivery lane"),BeamAt(Mode,CargoStart,FVector(600,520,96)));
            CheckCargoClearance(World,Mode,Player); Shot(World,TEXT("01-reference-layout"));
            if (!Blast(Mode,Player,FVector(400,400,57))) return true;
            ++Phase; return false;
        }
        if (!Settled(Mode)) return false;
        if (Phase==3)
        {
            Refresh(Mode);
            Test->TestEqual(TEXT("An isolated real blast leaves mirror A unchanged"),Mode->GetMirrors()[0]->GetActivationCount(),0);
            Test->TestEqual(TEXT("An isolated real blast rotates mirror B exactly once"),Mode->GetMirrors()[1]->GetActivationCount(),1);
            Test->TestFalse(TEXT("Turning B opens the lower delivery lane for cargo and courier"),BeamAt(Mode,CargoStart,FVector(600,520,96)));
            // Cargo may cross a beam: it blocks that beam rather than dying.
            // Verify the existing shield interaction at the right-hand crossing.
            SetCargo(Mode,FVector(600,100,92)); Refresh(Mode);
            Test->TestFalse(TEXT("Crate blocks the incoming beam and gives shelter on its west side"),BeamAt(Mode,FVector(450,100,92),FVector(450,100,92)));
            Test->TestFalse(TEXT("The beam does not destroy the delivery crate"),Mode->Crate->IsActorBeingDestroyed());
            SetCargo(Mode,CargoStart); Refresh(Mode); Shot(World,TEXT("02-lower-lane-open"));
            if (!Blast(Mode,Player,FVector(50,-50,57))) return true;
            ++Phase; return false;
        }
        if (Phase==4)
        {
            Test->TestEqual(TEXT("A shared explosion activates mirror A once"),Mode->GetMirrors()[0]->GetActivationCount(),1);
            Test->TestEqual(TEXT("The same shared explosion also activates mirror B once"),Mode->GetMirrors()[1]->GetActivationCount(),2);
            if (!Blast(Mode,Player,FVector(50,-50,57))) return true;
            ++Phase; return false;
        }
        if (Phase==5)
        {
            CheckEmitterClicks(Mode,Session);
            for (auto* Mirror:{Mode->GetMirrors()[0].Get(),Mode->GetMirrors()[1].Get()})
                Test->TestTrue(TEXT("Each mirror base retains its temporary click rotation"),Mode->TryRotateBaseAtRay(Mirror->GetSwitchPosition()+FVector(0,0,1000),FVector(0,0,-1)));
            ++Phase; return false;
        }
        if (Phase==6)
        {
            for (auto* Mirror:{Mode->GetMirrors()[0].Get(),Mode->GetMirrors()[1].Get()})
                Test->TestTrue(TEXT("Second base click restores the same optical plane"),Mode->TryRotateBaseAtRay(Mirror->GetSwitchPosition()+FVector(0,0,1000),FVector(0,0,-1)));
            ++Phase; return false;
        }
        if (Phase==7)
        {
            Refresh(Mode);
            Test->TestFalse(TEXT("Click round trips preserve the open lower lane"),BeamAt(Mode,CargoStart,FVector(600,520,96)));
            DeliveryStart=FVector(600,-150,92); SetCargo(Mode,DeliveryStart,true);
            if (!Blast(Mode,Player,DeliveryStart+FVector(0,170,0))) return true;
            Mark=World->GetTimeSeconds(); ++Phase; return false;
        }
        if (Phase==8)
        {
            if (!Mode->bCompleted)
            {
                if (World->GetTimeSeconds()-Mark<10) return false;
                Test->AddError(FString::Printf(TEXT("Physical final delivery did not settle in NE goal: cargo=%s goal=%s"),
                    *Mode->Crate->GetActorLocation().ToString(),*Mode->Goal->GetActorLocation().ToString()));
                return true;
            }
            Test->TestTrue(TEXT("Real bomb impulse physically transports cargo toward the new goal"),DeliveryStart.Y-Mode->Crate->GetActorLocation().Y>250);
            Test->TestTrue(TEXT("Delivery completes through the shared settled-goal rule"),Mode->Goal->ContainsSettledCrate(Mode->Crate));
            Shot(World,TEXT("03-physical-delivery"));
            return true;
        }
        return false;
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDMirrorReferenceTest,"BlastDelivery.MirrorDelivery.ReferenceLayout",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDMirrorReferenceTest::RunTest(const FString& Parameters)
{
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<BDMirrorReferenceTests::FRun>(this));
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
