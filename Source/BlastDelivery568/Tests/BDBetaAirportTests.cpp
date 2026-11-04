#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "Editor.h"
#include "../BDAirport.h"
#include "../BDAirportCharacter.h"
#include "../BDAlphaSession.h"
#include "../BDBomb.h"
#include "../BDCameraFeedback.h"
#include "../BDCrate.h"
#include "../BDPlayerController.h"
#include "../BDPuzzleActors.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Widgets/SWindow.h"

// Explicit fixture placements isolate the new level's contracts. Every camera
// capture, wind interruption, rail impulse and final ramp ascent uses gameplay
// code and live physics; the F8 scripted demonstration is never used here.
namespace BDBetaAirportTests
{
using FMode=ABDAlphaAirportGameMode;
// A glancing, legal shot spends part of its impulse against the locked axis.
// The direct shot reaches the upper stop and rebounds under current physics.
const FVector RailShot(-.5f,.4f,-6.7f);
bool Diagnostics() { return FParse::Param(FCommandLine::Get(),TEXT("BDAirportDiagnostics")); }
void Capture(UWorld* World,const TCHAR* Name)
{
    if ((!FParse::Param(FCommandLine::Get(),TEXT("BDAirportScreenshots"))
        && !FParse::Param(FCommandLine::Get(),TEXT("BDAlphaScreenshots")))
        || !World || !World->GetGameViewport()) return;
    const auto Window=World->GetGameViewport()->GetWindow();
    if (!Window.IsValid() || !FSlateApplication::IsInitialized()) return;
    TArray<FColor> Pixels;
    FIntVector Size=FIntVector::ZeroValue;
    if (!FSlateApplication::Get().TakeScreenshot(Window.ToSharedRef(),Pixels,Size)) return;
    const FString Folder=FPaths::ProjectSavedDir()/TEXT("Automation/BetaAirportShots");
    IFileManager::Get().MakeDirectory(*Folder,true);
    TArray64<uint8> PNG;
    FImageUtils::PNGCompressImageArray(Size.X,Size.Y,Pixels,PNG);
    FFileHelper::SaveArrayToFile(PNG,*(Folder/Name));
}
struct FFixture
{
    FAutomationTestBase* Test=nullptr;
    UWorld* World=nullptr;
    FMode* Mode=nullptr;
    UBDAlphaSession* Session=nullptr;
    bool Failed=false, Observed=false;
    float Mark=0.f, Scalar=0.f, PeakTravel=0.f, NextDiagnostic=0.f;
    int32 Count=0;
    uint64 CompletionFrame=0;
    FVector Position=FVector::ZeroVector;
    TWeakObjectPtr<FMode> PreviousMode;
    void Refresh()
    {
        World=GEditor ? GEditor->PlayWorld : nullptr;
        Mode=World ? World->GetAuthGameMode<FMode>() : nullptr;
        Session=World ? World->GetGameInstance<UBDAlphaSession>() : nullptr;
    }
    bool Ready() const { return World && Mode && Mode->IsRoomReady() && Session; }
    bool After(float Seconds) const { return World->GetTimeSeconds()-Mark>=Seconds; }
    ABDPlayerController* Controller() const { return Cast<ABDPlayerController>(Mode->AirportPlayer->GetController()); }
    void PlacePlayer(const FVector& P)
    {
        Mode->AirportPlayer->GetCharacterMovement()->StopMovementImmediately();
        Mode->AirportPlayer->SetActorLocation(FMode::FromUnity(P),false,nullptr,ETeleportType::TeleportPhysics);
    }
    void PlaceCrate(ABDCrate* Body,const FVector& P,float Yaw=0.f)
    {
        if (!Body) { Test->AddError(TEXT("Fixture requires an existing crate")); Failed=true; return; }
        Body->Mesh->SetSimulatePhysics(false);
        Body->SetActorLocationAndRotation(FMode::FromUnity(P),FRotator(0,Yaw,0),false,nullptr,ETeleportType::TeleportPhysics);
        Body->Mesh->SetSimulatePhysics(true);
        Body->Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector);
        Body->Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
        Body->Mesh->WakeAllRigidBodies();
    }
    ABDBomb* Draw()
    {
        ABDBomb* Bomb=Mode->DrawBomb(Mode->AirportPlayer);
        if (!Test->TestNotNull(TEXT("Current bomb system creates a held bomb"),Bomb)) Failed=true;
        return Bomb;
    }
    void Explode(const FVector& P)
    {
        if (ABDBomb* Bomb=Draw())
        {
            const FBDPhysicsSettings Effective=Bomb->GetExplosionProfile();
            if (Diagnostics()) UE_LOG(LogTemp,Display,TEXT("BETA_AIRPORT_SHOT position=%s radius=%.3f impulse=%.3f charge=%.3f"),
                *P.ToString(),Effective.BlastRadius,Effective.BlastImpulse,Bomb->GetPowerFraction());
            Bomb->Release(false);
            Bomb->SetActorLocation(FMode::FromUnity(P),false,nullptr,ETeleportType::TeleportPhysics);
            Bomb->Explode();
        }
    }
    void LogCart(const TCHAR* Phase) const
    {
        if (!Diagnostics()) return;
        const auto* Cart=Mode->DeflectorCart.Get();
        const auto& Body=Cart->Mesh->BodyInstance;
        const FVector Blast=FMode::FromUnity(RailShot);
        FHitResult Blocker;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(BetaAirportCartShot),false,Cart);
        World->LineTraceSingleByChannel(Blocker,Blast,Cart->GetActorLocation(),ECC_Visibility,Query);
        UE_LOG(LogTemp,Display,TEXT("BETA_AIRPORT_CART %s t=%.3f position=%s velocity=%s sim=%d mass=%.3f locks=%d%d%d/%d%d%d aligned=%d blastLOS=%d visibilityBlocker=%s peakTravel=%.3f"),
            Phase,World->GetTimeSeconds(),*FMode::ToUnity(Cart->GetActorLocation()).ToString(),
            *Cart->Mesh->GetPhysicsLinearVelocity().ToString(),Cart->Mesh->IsSimulatingPhysics(),
            Cart->Mesh->IsSimulatingPhysics() ? Cart->Mesh->GetMass() : -1.f,
            int32(Body.bLockXTranslation),int32(Body.bLockYTranslation),int32(Body.bLockZTranslation),
            int32(Body.bLockXRotation),int32(Body.bLockYRotation),int32(Body.bLockZRotation),
            Mode->IsCartAligned(),Mode->HasBlastLineOfSight(Blast,const_cast<ABDCrate*>(Cart),nullptr),
            Blocker.GetActor() ? *Blocker.GetActor()->GetActorNameOrLabel() : TEXT("none"),PeakTravel);
    }
    FVector CameraTarget(bool Secondary) const
    {
        const FVector Origin=Secondary ? FVector(-17.1f,1.35f,-3.3f) : FVector(-23.4f,1.35f,3.3f);
        const FVector Forward=Secondary ? FVector(-1,0,0) : FVector(1,0,0);
        FVector Target=Origin+Forward.RotateAngleAxis(42.f*FMath::Sin(World->GetTimeSeconds()*.75f),FVector(0,1,0))*3.f;
        Target.Y=.95f;
        return Target;
    }
};
using FAction=TFunction<void(FFixture&)>;
using FCondition=TFunction<bool(FFixture&)>;
class FBoot final : public IAutomationLatentCommand
{
    TSharedRef<FFixture> F;
    double Started=FPlatformTime::Seconds();
    bool Requested=false;
public:
    explicit FBoot(TSharedRef<FFixture> In):F(In) {}
    bool Update() override
    {
        F->Refresh();
        if (!Requested && F->Session)
        {
            Requested=true;
            F->Session->ResetTuning();
            F->Session->StartLevel(UBDAlphaSession::AirportLevelIndex);
        }
        if (Requested && F->Ready()) { F->Session->MarkPractice(); return true; }
        if (FPlatformTime::Seconds()-Started>35.)
        { F->Test->AddError(TEXT("Beta Airport did not open through the current level catalog")); F->Failed=true; return true; }
        return false;
    }
};
class FStep final : public IAutomationLatentCommand
{
    TSharedRef<FFixture> F;
    FString Name;
    FAction Begin;
    FCondition Until;
    bool Started=false, BeganAction=false;
    double Deadline=0.;
    float Timeout;
public:
    FStep(TSharedRef<FFixture> In,const TCHAR* Label,FAction Action,FCondition Condition,float Seconds=25.f)
        :F(In),Name(Label),Begin(MoveTemp(Action)),Until(MoveTemp(Condition)),Timeout(Seconds) {}
    bool Update() override
    {
        if (F->Failed) return true;
        F->Refresh();
        if (!Started)
        {
            Started=true; Deadline=FPlatformTime::Seconds()+Timeout;
        }
        if (F->Ready() && !BeganAction)
        {
            BeganAction=true;
            F->Mark=F->World->GetTimeSeconds();
            if (Begin) Begin(*F);
        }
        if (F->Ready() && Until(*F)) return true;
        if (FPlatformTime::Seconds()>Deadline)
        { F->Test->AddError(TEXT("Beta Airport timed out: ")+Name); F->Failed=true; return true; }
        return false;
    }
};
void Step(TSharedRef<FFixture> F,const TCHAR* Label,FAction Begin,FCondition Until,float Seconds=25.f)
{
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FStep>(F,Label,MoveTemp(Begin),MoveTemp(Until),Seconds));
}
TSharedRef<FFixture> Boot(FAutomationTestBase* Test)
{
    auto F=MakeShared<FFixture>(); F->Test=Test;
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FBoot>(F));
    return F;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDBetaAirportSecurity,"BlastDelivery.Beta.Airport.SecurityAndStages",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDBetaAirportSecurity::RunTest(const FString& Parameters)
{
    using namespace BDBetaAirportTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    auto F=Boot(this);
    Step(F,TEXT("New monitor-room spawn is safe"),{},[](FFixture& X)
    {
        if (!X.After(.7f)) return false;
        X.Test->TestEqual(TEXT("Airport uses the retained catalog slot"),X.Session->GetCurrentLevelIndex(),UBDAlphaSession::AirportLevelIndex);
        X.Test->TestEqual(TEXT("Safe spawn is outside both sweeps"),X.Mode->GetPlayerRespawns(),0);
        X.Test->TestTrue(TEXT("Cargo begins in the monitor room"),FVector::Dist2D(X.Mode->Crate->GetActorLocation(),FMode::FromUnity(FVector(-25.4f,.64f,0)))<15.f);
        X.Test->TestNull(TEXT("Retired counterweight is absent"),X.Mode->Counterweight.Get());
        X.Test->TestTrue(TEXT("Retired shuttle is absent"),X.Mode->GetShuttlePosition().IsNearlyZero());
        X.Mode->DeploySmoke(X.Mode->AirportPlayer->GetActorLocation());
        X.Test->TestEqual(TEXT("Retired smoke input does not create a bypass"),X.Mode->GetSmokeSeconds(),0.f);
        X.Test->TestTrue(TEXT("Airport keeps its isolated movement subclass"),X.Mode->AirportPlayer->GetCharacterMovement()->IsA<UBDAirportMovement>());
        X.Test->TestTrue(TEXT("Current energy-based pushing is retained"),X.Mode->GetPhysicsSettings().bSlowCratePush && X.Mode->GetPhysicsSettings().bBombChargeEnergy);
        Capture(X.World,TEXT("01_monitor_room.png"));
        return true;
    });
    Step(F,TEXT("First sweep captures and cancels the held bomb"),[](FFixture& X)
    { X.Count=X.Mode->GetPlayerRespawns(); X.Observed=false; X.Draw(); },[](FFixture& X)
    {
        X.Observed |= X.Mode->GetCameraExposureFraction()>0.f;
        if (X.Mode->GetPlayerRespawns()>X.Count)
        {
            X.Test->TestTrue(TEXT("First camera accumulated real exposure"),X.Observed);
            X.Test->TestEqual(TEXT("Camera recovery destroys the held bomb"),X.Mode->GetOwnedBombCount(X.Mode->AirportPlayer),0);
            return true;
        }
        X.PlacePlayer(X.CameraTarget(false));
        return false;
    });
    Step(F,TEXT("First recovery returns to the safe spawn"),{},[](FFixture& X)
    {
        if (!X.After(.85f) || X.Mode->AirportPlayer->IsRecovering()) return false;
        X.Test->TestTrue(TEXT("Recovery destination stays at the monitor entrance"),FVector::Dist2D(X.Mode->AirportPlayer->GetActorLocation(),X.Mode->GetPlayerCheckpoint())<15.f);
        return true;
    });
    Step(F,TEXT("Second sweep independently captures the courier"),[](FFixture& X)
    { X.Count=X.Mode->GetPlayerRespawns(); X.Observed=false; },[](FFixture& X)
    {
        X.Observed |= X.Mode->GetSecondCameraExposureFraction()>0.f;
        if (X.Mode->GetPlayerRespawns()>X.Count)
        { X.Test->TestTrue(TEXT("Second camera accumulated real exposure"),X.Observed); return true; }
        X.PlacePlayer(X.CameraTarget(true));
        return false;
    });
    Step(F,TEXT("Both cargo and courier must leave the monitor room"),{},[](FFixture& X)
    {
        if (!X.After(.85f) || X.Mode->AirportPlayer->IsRecovering()) return false;
        X.PlacePlayer(FVector(5.8f,.95f,-4.65f));
        X.Test->TestFalse(TEXT("Removed B console does not react to E"),X.Mode->PressEngineControl());
        X.PlacePlayer(FVector(-27.4f,.95f,0));
        X.PlaceCrate(X.Mode->Crate,FVector(-12.2f,.64f,0));
        return true;
    });
    Step(F,TEXT("Cargo alone does not clear security"),{},[](FFixture& X)
    {
        if (!X.After(.25f)) return false;
        X.Test->TestFalse(TEXT("Courier remains part of the exit gate"),X.Mode->IsCargoAccepted());
        X.PlacePlayer(FVector(-12.2f,.95f,-2.f));
        return true;
    });
    Step(F,TEXT("Both leaving advances the persistent checkpoint"),{},[](FFixture& X)
    {
        if (!X.After(.25f)) return false;
        X.Test->TestTrue(TEXT("Monitor-room exit accepts cargo"),X.Mode->IsCargoAccepted());
        X.Test->TestEqual(TEXT("The next phase is engine A"),X.Mode->GetAirportStage(),1);
        X.Test->TestEqual(TEXT("Monitor exit advances the player checkpoint"),X.Mode->GetCheckpointStage(),1);
        X.Test->TestTrue(TEXT("Acceptance shuts off both camera exposure counters"),X.Mode->GetCameraExposureFraction()==0.f && X.Mode->GetSecondCameraExposureFraction()==0.f);
        return true;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDBetaAirportDelivery,"BlastDelivery.Beta.Airport.EngineCartAndPhysicalDelivery",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDBetaAirportDelivery::RunTest(const FString& Parameters)
{
    using namespace BDBetaAirportTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    auto F=Boot(this);
    Step(F,TEXT("Reach engine A through the real stage gate"),[](FFixture& X)
    { X.PlacePlayer(FVector(-11,.95f,2)); X.PlaceCrate(X.Mode->Crate,FVector(-11,.64f,0)); },[](FFixture& X)
    {
        if (!X.After(.2f)) return false;
        X.Test->TestTrue(TEXT("The new A jet is live at x=-8.2"),X.Mode->WindAAt(FMode::FromUnity(FVector(-8.2f,.8f,0))).Y>2000.f);
        X.PlacePlayer(FVector(-6.8f,.95f,4.8f));
        X.Test->TestFalse(TEXT("A no longer reacts to E"),X.Mode->PressEngineControl());
        X.PlacePlayer(FVector(-11,.95f,2));
        X.Explode(FVector(-8.2f,.4f,-2.f));
        X.Test->TestTrue(TEXT("Real explosion interrupts the complete A jet"),X.Mode->GetWindAClearSeconds()>3.4f && X.Mode->WindAAt(FMode::FromUnity(FVector(-8.2f,.8f,0))).IsNearlyZero());
        X.Scalar=X.Mode->GetWindAClearSeconds();
        X.Session->TogglePause();
        return true;
    });
    Step(F,TEXT("Pause preserves the wind opening"),{},[](FFixture& X)
    {
        X.Test->TestTrue(TEXT("Pause does not spend the opening"),FMath::IsNearlyEqual(X.Scalar,X.Mode->GetWindAClearSeconds(),.03f));
        X.Session->Resume();
        X.PlacePlayer(FVector(-4.8f,.95f,4.8f));
        X.Explode(FMode::ToUnity(X.Mode->GetWindAControlPosition())+FVector(.7f,0,0));
        X.Test->TestTrue(TEXT("Bomb switches A off"),X.Mode->HasShutdownA() && !X.Mode->IsEngineARunning());
        X.Test->TestFalse(TEXT("E cannot toggle the bomb-operated A switch"),X.Mode->PressEngineControl());
        X.PlacePlayer(FVector(5.8f,.95f,-4.65f));
        X.Test->TestFalse(TEXT("Removed B switch remains inactive"),X.Mode->PressEngineControl());
        X.PlaceCrate(X.Mode->Crate,FVector(-5.5f,.64f,-1));
        return true;
    });
    Step(F,TEXT("B unlocks when both actors have crossed A"),{},[](FFixture& X)
    {
        if (!X.After(.2f)) return false;
        X.Test->TestEqual(TEXT("Crossing A advances to loading"),X.Mode->GetAirportStage(),2);
        X.Test->TestTrue(TEXT("B runs by default"),X.Mode->HasStartedB() && X.Mode->IsEngineBRunning());
        X.Test->TestFalse(TEXT("B remains running after another E"),X.Mode->PressEngineControl());
        return true;
    });
    Step(F,TEXT("The unlocked B bay is visible before the cart blast"),{},[](FFixture& X)
    {
        if (!X.After(.7f)) return false;
        Capture(X.World,TEXT("02_engine_b_unlocked.png"));
        X.Position=X.Mode->DeflectorCart->GetActorLocation();
        X.PeakTravel=0.f;
        X.PlacePlayer(FVector(-3,.95f,-6.9f));
        X.LogCart(TEXT("before shot"));
        X.Explode(RailShot);
        X.LogCart(TEXT("after shot"));
        X.NextDiagnostic=X.World->GetTimeSeconds()+.1f;
        X.Test->TestTrue(TEXT("Cart blast does not switch engine B off"),X.Mode->IsEngineBRunning());
        return true;
    });
    Step(F,TEXT("A real blast lifts the rail cart into the jet"),{},[](FFixture& X)
    {
        X.PeakTravel=FMath::Max(X.PeakTravel,float(X.Position.Y-X.Mode->DeflectorCart->GetActorLocation().Y));
        if (X.World->GetTimeSeconds()>=X.NextDiagnostic)
        { X.NextDiagnostic=X.World->GetTimeSeconds()+.2f; X.LogCart(TEXT("rail travel")); }
        if (!X.After(4.5f)) return false;
        X.LogCart(TEXT("settled sample"));
        const FVector Cart=X.Mode->DeflectorCart->GetActorLocation();
        Capture(X.World,TEXT("02b_cart_after_blast.png"));
        X.Test->TestTrue(TEXT("Cart travels upward in screen space"),Cart.Y<X.Position.Y-100.f);
        X.Test->TestTrue(TEXT("Rail keeps lateral and vertical translation fixed"),FMath::Abs(Cart.X-X.Position.X)<5.f && FMath::Abs(Cart.Z-X.Position.Z)<5.f);
        X.Test->TestTrue(TEXT("Cart reaches the deflector alignment threshold"),X.Mode->IsCartAligned());
        X.Test->TestTrue(TEXT("Compound cart retains current configured mass"),FMath::IsNearlyEqual(X.Mode->DeflectorCart->Mesh->GetMass(),X.Mode->GetPhysicsSettings().CrateMass,.02f));
        FVector Hit,Flow;
        X.Test->TestTrue(TEXT("Aligned deflector turns B toward the ramp"),X.Mode->TryGetDeflectedWind(Hit,Flow) && Flow.Z>.99f);
        X.PlacePlayer(FVector(3.5f,.95f,0));
        X.PlaceCrate(X.Mode->Crate,FVector(.1f,.64f,-1.2f),25.f);
        X.Observed=false;
        return true;
    });
    Step(F,TEXT("Only live wind and ramp collisions complete delivery"),{},[](FFixture& X)
    {
        if (Diagnostics() && X.World->GetTimeSeconds()>=X.NextDiagnostic)
        {
            X.NextDiagnostic=X.World->GetTimeSeconds()+2.f;
            UE_LOG(LogTemp,Display,TEXT("BETA_AIRPORT_CARGO t=%.3f position=%s velocity=%s wind=%s guided=%d complete=%d"),
                X.World->GetTimeSeconds(),*FMode::ToUnity(X.Mode->Crate->GetActorLocation()).ToString(),
                *X.Mode->Crate->Mesh->GetPhysicsLinearVelocity().ToString(),
                *X.Mode->WindBAt(X.Mode->Crate->GetActorLocation()).ToString(),X.Mode->HasGuidedCargo(),X.Mode->bCompleted);
        }
        if (!X.Observed && X.Mode->HasGuidedCargo())
        {
            X.Observed=true;
            Capture(X.World,TEXT("03_guided_cargo_on_ramp.png"));
            X.Test->TestTrue(TEXT("Cargo recovery point clears the raised deck"),FMode::ToUnity(X.Mode->GetCargoCheckpoint()).Y>1.95f);
            X.Test->TestTrue(TEXT("Courier recovery point clears the raised deck"),FMode::ToUnity(X.Mode->GetPlayerCheckpoint()).Y>2.2f);
            X.Mode->AirportPlayer->Respawn();
        }
        if (!X.Mode->bCompleted || X.Session->GetScreen()!=EBDAlphaScreen::Results) return false;
        if (X.CompletionFrame==0) { X.CompletionFrame=GFrameCounter; return false; }
        if (GFrameCounter<X.CompletionFrame+3) return false;
        X.Test->TestTrue(TEXT("Physical ramp traversal reached the guidance gate"),X.Observed);
        X.Test->TestTrue(TEXT("The entire settled cargo fits the goal"),X.Mode->Goal->ContainsCrate(X.Mode->Crate));
        X.Test->TestFalse(TEXT("No scripted demonstration was used"),X.Mode->IsAirportDemoActive());
        X.Test->TestFalse(TEXT("Courier finished recovery on the delivery deck"),X.Mode->AirportPlayer->IsRecovering());
        X.Test->TestTrue(TEXT("Recovered courier stands above the deck"),FMode::ToUnity(X.Mode->AirportPlayer->GetActorLocation()).Y>2.1f);
        Capture(X.World,TEXT("04_delivery_results.png"));
        return true;
    },40.f);
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDBetaAirportCompatibility,"BlastDelivery.Beta.Airport.CurrentControlsAndReplay",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDBetaAirportCompatibility::RunTest(const FString& Parameters)
{
    using namespace BDBetaAirportTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    auto F=Boot(this);
    Step(F,TEXT("Current always-held preview remains unlit"),{},[](FFixture& X)
    {
        if (!X.After(.35f)) return false;
        X.Test->TestTrue(TEXT("Airport retains the unlit ready preview"),X.Mode->AirportPlayer->HasReadyBombPreview());
        X.Test->TestNull(TEXT("Ready preview does not create a live bomb"),X.Mode->GetBombForPlayer(X.Mode->AirportPlayer));
        X.Draw();
        return true;
    });
    Step(F,TEXT("Full timed charge preserves the current lens feedback"),{},[](FFixture& X)
    {
        if (!X.After(2.65f)) return false;
        ABDBomb* Bomb=X.Mode->GetBombForPlayer(X.Mode->AirportPlayer);
        if (X.Test->TestNotNull(TEXT("Default fuse remains live at full charge"),Bomb))
        {
            X.Test->TestTrue(TEXT("Bomb reaches full current charge"),Bomb->GetPowerFraction()>.99f);
            X.Test->TestTrue(TEXT("Charging does not replace the independent timed fuse"),Bomb->HasTimedFuse() && Bomb->GetRemainingFuse()>0.f && Bomb->GetRemainingFuse()<1.5f);
        }
        auto* PC=X.Controller();
        auto* Feedback=PC->GetCameraFeedback();
        X.Test->TestTrue(TEXT("Airport follow permits sustained full-charge zoom"),Feedback->GetZoomFraction()>.6f);
        X.Test->TestTrue(TEXT("Current lens retains its bounded zoom"),PC->GetViewWidth()<PC->GetBaseViewWidth() && PC->GetViewWidth()>=PC->GetBaseViewWidth()*.944f);
        PC->NotifyExplosionFeedback(X.Mode->AirportPlayer->GetActorLocation(),400.f,1.f);
        const float Zoom=Feedback->GetZoomFraction(),Shake=Feedback->GetShakeStrength();
        X.Mode->Tick(1.f/120.f);
        X.Test->TestTrue(TEXT("A real shake pulse is available"),Shake>0.f);
        X.Test->TestEqual(TEXT("Airport camera update preserves charge zoom"),Feedback->GetZoomFraction(),Zoom);
        X.Test->TestEqual(TEXT("Airport camera update preserves explosion shake"),Feedback->GetShakeStrength(),Shake);
        Capture(X.World,TEXT("05_full_charge_feedback.png"));
        if (Bomb) Bomb->Destroy();
        return true;
    });
    Step(F,TEXT("Wind interruption uses current charged bomb radius"),[](FFixture& X)
    {
        FBDPhysicsSettings Settings=X.Mode->GetPhysicsSettings();
        Settings.bManualBombSize=true;
        X.Test->TestTrue(TEXT("Current tuning applies in Airport"),X.Mode->ApplyPhysicsSettings(Settings));
        X.PlacePlayer(FVector(-12,.95f,0));
        if (ABDBomb* Bomb=X.Draw())
        {
            X.Test->TestTrue(TEXT("Current manual sizing is available"),Bomb->SetManualSizeFraction(1.f));
            X.Test->TestTrue(TEXT("Effective radius exceeds the uncharged profile"),Bomb->GetExplosionProfile().BlastRadius>Bomb->GetProfile().BlastRadius);
            Bomb->Release(false);
            // The A field is 4.75 m away: outside base radius, inside full power.
            Bomb->SetActorLocation(FMode::FromUnity(FVector(-13.8f,.4f,0)),false,nullptr,ETeleportType::TeleportPhysics);
            Bomb->Explode();
            X.Test->TestTrue(TEXT("Expanded real blast interrupts A at expanded range"),X.Mode->GetWindAClearSeconds()>3.4f);
        }
        X.PlacePlayer(FVector(-27.4f,.95f,0));
        X.Controller()->CycleCameraView();
    },[](FFixture& X)
    {
        if (!X.After(.3f)) return false;
        X.Test->TestEqual(TEXT("Airport stage updates preserve the third-person C view"),X.Controller()->GetCameraViewIndex(),1);
        X.Controller()->CycleCameraView();
        return true;
    });
    Step(F,TEXT("The first-person C view also survives stage updates"),{},[](FFixture& X)
    {
        if (!X.After(.3f)) return false;
        X.Test->TestEqual(TEXT("Airport preserves the first-person C view"),X.Controller()->GetCameraViewIndex(),2);
        X.Controller()->CycleCameraView();
        X.PreviousMode=X.Mode;
        X.Session->Replay();
        return true;
    });
    Step(F,TEXT("Replay rebuilds the new level in its normal starting state"),{},[](FFixture& X)
    {
        if (X.Mode==X.PreviousMode.Get()) return false;
        X.Test->TestEqual(TEXT("Replay retains the Airport catalog slot"),X.Session->GetCurrentLevelIndex(),UBDAlphaSession::AirportLevelIndex);
        X.Test->TestEqual(TEXT("Replay clears stage progression"),X.Mode->GetAirportStage(),0);
        X.Test->TestEqual(TEXT("Replay clears the checkpoint"),X.Mode->GetCheckpointStage(),0);
        X.Test->TestTrue(TEXT("Replay resets both engines on"),X.Mode->IsEngineARunning() && X.Mode->IsEngineBRunning());
        X.Test->TestEqual(TEXT("Replay initializes the normal overhead view"),X.Controller()->GetCameraViewIndex(),0);
        return true;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
// Replaces the retired Alpha conveyor/counterweight/shuttle contracts. The
// preceding suites retain security, real blast/cart/ramp delivery and replay;
// this suite guards the new author's practice turbine and loading affordances.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDBetaAirportLayoutContracts,"BlastDelivery.Beta.Airport.NewLayoutContracts",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
bool FBDBetaAirportLayoutContracts::RunTest(const FString& Parameters)
{
    using namespace BDBetaAirportTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    auto F=Boot(this);
    Step(F,TEXT("New wind and receiving deck contracts"),{},[](FFixture& X)
    {
        if (!X.After(.4f)) return false;
        X.Test->TestTrue(TEXT("Both engines start running"),X.Mode->IsEngineARunning() && X.Mode->IsEngineBRunning());
        X.Test->TestEqual(TEXT("Default B cannot skip the initial checkpoint"),X.Mode->GetCheckpointStage(),0);
        X.Test->TestTrue(TEXT("Receiving area is a square deck"),FMath::IsNearlyEqual(X.Mode->Goal->Extent.X,X.Mode->Goal->Extent.Y,.01f));
        const FVector Gentle=X.Mode->IntroWindAt(FMode::FromUnity(FVector(-11.65f,.7f,0)));
        X.Test->TestTrue(TEXT("Practice wind is gentle and reaches the crossing"),Gentle.Y>0.f && Gentle.Size()<100.f);
        X.Test->TestFalse(TEXT("Practice jet reaches the far side of the hall"),X.Mode->IntroWindAt(FMode::FromUnity(FVector(-11.65f,.7f,-7.5f))).IsNearlyZero());
        FHitResult Hit;
        FCollisionQueryParams Query(SCENE_QUERY_STAT(BetaPracticeCasing),false,X.Mode->AirportPlayer);
        const bool Blocked=X.World->SweepSingleByChannel(Hit,FMode::FromUnity(FVector(-13.f,.7f,3.4f)),
            FMode::FromUnity(FVector(-10.f,.7f,3.4f)),FQuat::Identity,ECC_PhysicsBody,FCollisionShape::MakeBox(FVector(45)),Query);
        X.Test->TestTrue(TEXT("Practice turbine has an actual solid casing"),Blocked && Hit.GetActor() && Hit.GetActor()->ActorHasTag(TEXT("PracticeEngineCollision")));
        X.Test->TestFalse(TEXT("The trolley begins outside the full redirect zone"),X.Mode->IsCartAligned());
        const FVector Preview=X.Mode->WindBAt(FMode::FromUnity(FVector(-.5f,.7f,-2.f)));
        X.Test->TestTrue(TEXT("Unaligned trolley has only a weak local reflected preview"),Preview.Y<0.f && Preview.Size()<200.f);
        X.Test->TestTrue(TEXT("Weak preview cannot reach the loading ramp"),X.Mode->WindBAt(FMode::FromUnity(FVector(-.5f,.7f,1.f))).IsNearlyZero());
        X.PlacePlayer(FVector(-11.65f,.95f,0));
        X.PlaceCrate(X.Mode->Crate,FVector(-11.65f,.64f,-1.4f));
        X.Count=X.Mode->GetPlayerRespawns();
        return true;
    });
    Step(F,TEXT("Gentle wind moves live actors without throwing the courier away"),{},[](FFixture& X)
    {
        if (!X.After(1.f)) return false;
        const float Drift=FMode::ToUnity(X.Mode->AirportPlayer->GetActorLocation()).Z;
        X.Test->TestTrue(TEXT("Practice wind nudges the courier by a small amount"),Drift<-.1f && Drift>-1.5f);
        X.Test->TestEqual(TEXT("Practice wind does not cause a recovery"),X.Mode->GetPlayerRespawns(),X.Count);
        X.Test->TestTrue(TEXT("Practice wind also pushes the physical cargo"),FMode::ToUnity(X.Mode->Crate->GetActorLocation()).Z<-1.42f);
        X.PlacePlayer(FVector(-11.f,.95f,0));
        const FVector SwitchShot=FMode::ToUnity(X.Mode->GetWindAControlPosition())+FVector(.7f,0,0);
        X.Explode(SwitchShot);
        X.Test->TestTrue(TEXT("A blast switches A off"),!X.Mode->IsEngineARunning() && X.Mode->HasShutdownA());
        X.Explode(SwitchShot);
        X.Test->TestTrue(TEXT("A second blast switches A back on"),X.Mode->IsEngineARunning());
        X.Test->TestTrue(TEXT("Restarting A preserves completed shutdown history"),X.Mode->HasShutdownA());
        X.Test->TestTrue(TEXT("The switch blast also briefly interrupts nearby B airflow"),X.Mode->GetWindBClearSeconds()>0.f);
        X.Test->TestFalse(TEXT("E is not an alternative engine control"),X.Mode->PressEngineControl());
        X.PlaceCrate(X.Mode->DeflectorCart,FVector(-.5f,.6f,-5.9f));
        return true;
    });
    Step(F,TEXT("Rail lower end stops the cart"),{},[](FFixture& X)
    {
        if (!X.After(.2f)) return false;
        X.Test->TestTrue(TEXT("Cart cannot travel below the lower rail end"),FMode::ToUnity(X.Mode->DeflectorCart->GetActorLocation()).Z>=-5.56f);
        X.PlaceCrate(X.Mode->DeflectorCart,FVector(-.5f,.6f,-2.9f));
        return true;
    });
    Step(F,TEXT("Rail upper end and useful alignment tolerance"),{},[](FFixture& X)
    {
        if (!X.After(.2f)) return false;
        X.Test->TestTrue(TEXT("Cart cannot overshoot the upper jet alignment"),FMode::ToUnity(X.Mode->DeflectorCart->GetActorLocation()).Z<=-3.34f);
        X.PlaceCrate(X.Mode->DeflectorCart,FVector(-.5f,.6f,-4.15f));
        X.Test->TestTrue(TEXT("Near alignment gives the intended forgiving redirect"),X.Mode->IsCartAligned());
        // The earlier switch explosions overlap the wide reflected B field.
        // Alignment alone must not bypass that real temporary interruption.
        X.Scalar=X.Mode->GetWindBClearSeconds();
        const auto& Body=X.Mode->DeflectorCart->Mesh->BodyInstance;
        X.Test->TestTrue(TEXT("Rail keeps its single translation axis"),Body.bLockXTranslation && !Body.bLockYTranslation && Body.bLockZTranslation && Body.bLockXRotation && Body.bLockYRotation && Body.bLockZRotation);
        X.Test->TestFalse(TEXT("Contract checks never invoke the scripted demonstration"),X.Mode->IsAirportDemoActive());
        return true;
    });
    Step(F,TEXT("Aligned flow returns only after the blast gap rebuilds"),{},[](FFixture& X)
    {
        // The remaining gap plus 0.6 s allows the 24 m/s wind front to travel
        // the approximately 10.25 m outlet-to-ramp path, without mutating it.
        if (!X.After(X.Scalar+.6f)) return false;
        X.Test->TestTrue(TEXT("B remains powered throughout its temporary gap"),X.Mode->IsEngineBRunning());
        X.Test->TestEqual(TEXT("The B blast interruption expires naturally"),X.Mode->GetWindBClearSeconds(),0.f);
        X.Test->TestTrue(TEXT("Aligned trolley restores the full 19 m/s-squared redirect toward the ramp"),
            X.Mode->WindBAt(FMode::FromUnity(FVector(-.5f,.7f,1.f))).Equals(FMode::FromUnity(FVector(0,0,19.f)),1.f));
        return true;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
    return true;
}
#endif
