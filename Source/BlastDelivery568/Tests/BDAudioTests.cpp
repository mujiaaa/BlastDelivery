#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "Editor.h"
#include "../BDAudio.h"
#include "../BDAlphaSession.h"
#include "../BDAlphaPlayground.h"
#include "../BDBomb.h"
#include "../BDCharacter.h"
#include "../BDCrate.h"
#include "../BDJungle.h"
#include "../BDJungleProps.h"
#include "../BDPlayerController.h"
#include "../BDPuzzleActors.h"
#include "Components/CapsuleComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Crc.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"

// These tests validate real gameplay hooks and PCM/voice lifetimes, not a claim
// about subjective sound quality. Teleports establish small repeatable fixtures.
namespace BDAudioTests
{
bool SavePreview(const FString& Path,const TArray<int16>& Samples)
{
    TArray<uint8> Bytes;Bytes.Reserve(44+Samples.Num()*2);
    auto Word=[&](uint16 Value){Bytes.Add(uint8(Value));Bytes.Add(uint8(Value>>8));};
    auto DWord=[&](uint32 Value){Word(uint16(Value));Word(uint16(Value>>16));};
    auto Tag=[&](const ANSICHAR* Value){for(int32 I=0;I<4;++I)Bytes.Add(uint8(Value[I]));};
    Tag("RIFF");DWord(36+Samples.Num()*2);Tag("WAVE");Tag("fmt ");DWord(16);
    Word(1);Word(1);DWord(UBDAudioSubsystem::SampleRate);DWord(UBDAudioSubsystem::SampleRate*2);Word(2);Word(16);
    Tag("data");DWord(Samples.Num()*2);for(int16 Sample:Samples)Word(uint16(Sample));
    return FFileHelper::SaveArrayToFile(Bytes,*Path);
}
struct FFixture
{
    FAutomationTestBase* Test;
    UWorld* World=nullptr;
    UBDAlphaSession* Session=nullptr;
    UBDAudioSubsystem* Audio=nullptr;
    ABDGameMode* Mode=nullptr;
    ABDPlayerController* PC=nullptr;
    ABDCharacter* Player=nullptr;
    TWeakObjectPtr<ABDBomb> Bomb;
    TWeakObjectPtr<UBDAudioSubsystem> PreviousAudio;
    ABDWildMan* Keeper=nullptr;
    ABDBananaTree* Tree=nullptr;
    ABDBananaPeel* Peel=nullptr;
    bool Failed=false;
    double Mark=0.;
    float Fuse=0.f, Pitch=0.f;
    int32 Count=0, Count2=0;
    FVector Direction=FVector::ZeroVector;
    explicit FFixture(FAutomationTestBase* In):Test(In){}
    void Refresh()
    {
        World=GEditor->PlayWorld;
        Session=World?World->GetGameInstance<UBDAlphaSession>():nullptr;
        Mode=World?World->GetAuthGameMode<ABDGameMode>():nullptr;
        Audio=World?UBDAudioSubsystem::Get(World):nullptr;
        PC=World?Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(World,0)):nullptr;
        Player=PC?Cast<ABDCharacter>(PC->GetPawn()):nullptr;
        Keeper=nullptr;Tree=nullptr;Peel=nullptr;
        if(World) {
            for(TActorIterator<ABDWildMan> It(World);It;++It)if(It->bGateOpener)Keeper=*It;
            for(TActorIterator<ABDBananaTree> It(World);It;++It)if(It->bHasBananas && It->GetActorLocation().X<0)Tree=*It;
            for(TActorIterator<ABDBananaPeel> It(World);It;++It)if(It->GetActorLocation().Y>0 && !It->IsConsumed())Peel=*It;
        }
    }
    bool Ready() const {return World && Session && Audio && Mode && Mode->Crate && PC && Player;}
    bool After(float Seconds) const{return FPlatformTime::Seconds()-Mark>=Seconds;}
    bool Require(bool Value,const TCHAR* Text){if(!Test->TestTrue(Text,Value))Failed=true;return Value;}
    int32 Heard(EBDSound Cue) const{return Audio->GetPlayCount(Cue);}
    void Key(FKey K,EInputEvent E){PC->InputKey(FInputKeyEventArgs::CreateSimulated(K,E,E==IE_Released?0.f:1.f));PC->PlayerTick(PC->IsPaused()?0.f:1.f/120.f);}
    void PlacePlayer(FVector P)
    {
        Player->MoveInRoom(FVector2D::ZeroVector);Player->GetCharacterMovement()->StopMovementImmediately();
        P.Z=Player->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()+3.f;
        Player->SetActorLocation(P,false,nullptr,ETeleportType::TeleportPhysics);
        Player->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
        Player->FacePoint(P+FVector(400,0,0));
        FVector2D Aim;if(PC->ProjectWorldLocationToScreen(P+FVector(400,0,0),Aim))PC->SetMouseLocation(FMath::RoundToInt(Aim.X),FMath::RoundToInt(Aim.Y));
    }
    void PlaceCrate(FVector P,FVector Velocity=FVector::ZeroVector)
    {
        auto* Box=Mode->Crate.Get();Box->Mesh->SetSimulatePhysics(true);
        Box->SetActorLocationAndRotation(P,FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
        Box->Mesh->SetPhysicsLinearVelocity(Velocity);Box->Mesh->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
        if(Velocity.IsNearlyZero())Box->Mesh->SetSimulatePhysics(false);
    }
};
using FAction=TFunction<void(FFixture&)>;
using FCondition=TFunction<bool(FFixture&)>;
class FStep final:public IAutomationLatentCommand
{
    TSharedRef<FFixture> F;FString Name;FAction Begin;FCondition Until;
    bool Entered=false;double Started=FPlatformTime::Seconds();
public:
    FStep(TSharedRef<FFixture> In,const TCHAR* Label,FAction B,FCondition U):F(In),Name(Label),Begin(MoveTemp(B)),Until(MoveTemp(U)){}
    bool Update()override
    {
        if(F->Failed)return true;F->Refresh();
        if(!Entered && F->Ready()){Entered=true;Started=F->Mark=FPlatformTime::Seconds();F->Test->AddInfo(Name);if(Begin)Begin(*F);}
        if(F->Failed || (Entered && F->Ready() && Until(*F)))return true;
        if(FPlatformTime::Seconds()-Started>18.){F->Test->AddError(TEXT("Audio fixture timed out: ")+Name);F->Failed=true;return true;}
        return false;
    }
};
void Step(TSharedRef<FFixture> F,const TCHAR* Name,FAction Begin,FCondition Until=[](FFixture&){return true;})
{FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FStep>(F,Name,MoveTemp(Begin),MoveTemp(Until)));}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDAudioPCMTest,"BlastDelivery.Audio.SynthIntegrity",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDAudioPCMTest::RunTest(const FString& Parameters)
{
    TSet<uint32> Hashes;
    const bool bPreviews=FParse::Param(FCommandLine::Get(),TEXT("BDAudioPreviews"));
    const FString Folder=FPaths::ProjectSavedDir()/TEXT("AudioPreview");
    TArray<int16> Reel;
    FString Index=TEXT("Original synthesized sound previews. Mono 32 kHz / 16-bit PCM.\n")
        TEXT("These are isolated source sounds; in-game volume, charge pitch, layering and timing are applied separately.\n\n")
        TEXT("AllCues.wav order and start times (0.3 s silence between clips):\n");
    if(bPreviews)TestTrue(TEXT("Create opt-in preview directory"),IFileManager::Get().MakeDirectory(*Folder,true));
    for(uint8 I=0;I<uint8(EBDSound::Count);++I)
    {
        const auto Cue=static_cast<EBDSound>(I);const auto& Samples=UBDAudioSubsystem::GetSynthSamples(Cue);
        const FString Name=UBDAudioSubsystem::CueName(Cue);
        TestTrue(Name+TEXT(" has a bounded nonempty PCM clip"),Samples.Num()>320 && Samples.Num()<UBDAudioSubsystem::SampleRate*5);
        double Energy=0.;int32 Clipped=0;
        for(int16 S:Samples){Energy+=double(S)*double(S);if(FMath::Abs(int32(S))>=32760)++Clipped;}
        TestTrue(Name+TEXT(" is audible data, not silence"),Samples.Num()>0 && FMath::Sqrt(Energy/FMath::Max(1,Samples.Num()))>30.);
        TestEqual(Name+TEXT(" avoids full-scale clipping"),Clipped,0);
        if(Samples.Num()>0)Hashes.Add(FCrc::MemCrc32(Samples.GetData(),Samples.Num()*sizeof(int16)));
        if(bPreviews)
        {
            const FString File=FString::Printf(TEXT("%02d_%s.wav"),I+1,*Name);
            TestTrue(Name+TEXT(" exports a preview WAV"),BDAudioTests::SavePreview(Folder/File,Samples));
            Index+=FString::Printf(TEXT("%05.2f s   %s\n"),double(Reel.Num())/UBDAudioSubsystem::SampleRate,*File);
            Reel.Append(Samples);
            if(I+1<uint8(EBDSound::Count))Reel.AddZeroed(UBDAudioSubsystem::SampleRate*3/10);
        }
    }
    TestEqual(TEXT("Every sound cue has a distinct waveform"),Hashes.Num(),int32(EBDSound::Count));
    if(bPreviews)
    {
        TestTrue(TEXT("Export combined cue preview reel"),BDAudioTests::SavePreview(Folder/TEXT("AllCues.wav"),Reel));
        TestTrue(TEXT("Export preview time index"),FFileHelper::SaveStringToFile(Index,*(Folder/TEXT("PreviewIndex.txt"))));
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDAudioCoreTest,"BlastDelivery.Audio.CoreEventsAndLifecycle",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDAudioCoreTest::RunTest(const FString& Parameters)
{
    using namespace BDAudioTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/Tutorial")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    const auto F=MakeShared<FFixture>(this);
    Step(F,TEXT("Load current Playground"),[](FFixture& X){X.Session->StartPlayground();},[](FFixture& X){auto* P=Cast<ABDAlphaPlaygroundGameMode>(X.Mode);return X.After(.5f) && P && P->IsRoomReady() && X.Session->GetCurrentLevelIndex()==UBDAlphaSession::PlaygroundLevelIndex;});
    Step(F,TEXT("Real grounded walking triggers footsteps"),[](FFixture& X){
        X.Session->ResetTuning();X.Session->SetParameter(TEXT("FuseSeconds"),3.f);X.Session->SetParameter(TEXT("ChargeSeconds"),1.1f);
        X.Session->SetFeature(TEXT("bombChargeEnergy"),false);X.Session->SetFeature(TEXT("fastFuse"),false);
        X.PlaceCrate(FVector(-500,-350,61));X.PlacePlayer(FVector(-730,350,95));X.Count=X.Heard(EBDSound::Footstep);X.Key(EKeys::D,IE_Pressed);
    },[](FFixture& X){if(!X.After(.65f))return false;X.Key(EKeys::D,IE_Released);X.Require(X.Heard(EBDSound::Footstep)>X.Count,TEXT("Moving on the floor schedules footfalls"));return true;});
    Step(F,TEXT("Blast-jump landing has one impact cue"),[](FFixture& X){X.Count=X.Heard(EBDSound::PlayerLand);X.Player->ApplyBlastVelocity(FVector(0,0,470));},[](FFixture& X){
        if(!X.After(.5f) || X.Player->GetCharacterMovement()->IsFalling())return false;
        X.Require(X.Heard(EBDSound::PlayerLand)>X.Count,TEXT("Actual airborne-to-ground contact triggers landing"));return true;
    });
    Step(F,TEXT("LMB starts charge and timed fuse loops"),[](FFixture& X){X.PlacePlayer(FVector(-650,350,95));X.Mode->SetSelectedBombType(X.Player,EBDBombType::Timed);X.Key(EKeys::LeftMouseButton,IE_Pressed);X.Bomb=X.Mode->GetBombForPlayer(X.Player);},[](FFixture& X){
        if(!X.After(.2f))return false;if(!X.Require(X.Bomb.IsValid(),TEXT("Real input created the held bomb")))return true;
        X.Pitch=X.Audio->GetLoopPitch(EBDSound::BombCharge,X.Bomb.Get());
        X.Require(X.Pitch>0.f && X.Audio->GetLoopPitch(EBDSound::BombFuse,X.Bomb.Get())>0.f,TEXT("Both live bomb loops are active"));return true;
    });
    Step(F,TEXT("Charge pitch rises with held charge"),{},[](FFixture& X){
        if(!X.After(.5f))return false;if(!X.Require(X.Bomb.IsValid(),TEXT("Bomb survives the short charge")))return true;
        X.Require(X.Audio->GetLoopPitch(EBDSound::BombCharge,X.Bomb.Get())>X.Pitch+.1f,TEXT("Rising charge changes the actual voice pitch"));
        X.Fuse=X.Bomb->GetRemainingFuse();X.Session->TogglePause();return true;
    });
    Step(F,TEXT("Pause suspends voices and the same fuse"),{},[](FFixture& X){
        if(!X.After(.35f))return false;X.Require(X.Audio->IsPlaybackPaused(),TEXT("Audio manager recognizes pause"));
        X.Require(X.Bomb.IsValid() && FMath::IsNearlyEqual(X.Bomb->GetRemainingFuse(),X.Fuse,.01f),TEXT("Paused audio does not advance gameplay fuse"));
        X.Session->Resume();X.Count=X.Heard(EBDSound::BombThrow);X.Count2=X.Heard(EBDSound::BombExplosion);X.Key(EKeys::LeftMouseButton,IE_Released);return true;
    });
    Step(F,TEXT("Release plays throw, ends charge, retains fuse"),{},[](FFixture& X){
        if(!X.After(.2f))return false;if(!X.Require(X.Bomb.IsValid(),TEXT("Released bomb is still burning")))return true;
        X.Require(X.Heard(EBDSound::BombThrow)==X.Count+1,TEXT("One release produces one throw cue"));
        X.Require(X.Audio->GetLoopPitch(EBDSound::BombCharge,X.Bomb.Get())<=0.f && X.Audio->GetLoopPitch(EBDSound::BombFuse,X.Bomb.Get())>0.f,TEXT("Only fuse persists after release"));return true;
    });
    Step(F,TEXT("Natural detonation survives source teardown"),{},[](FFixture& X){
        if(X.Bomb.IsValid() && !X.Bomb->IsActorBeingDestroyed())return false;
        X.Require(X.Heard(EBDSound::BombExplosion)==X.Count2+1,TEXT("Fuse expiry emits exactly one explosion"));
        X.Require(X.Audio->GetActiveVoiceCount()>0,TEXT("Explosion voice survives bomb destruction"));return true;
    });
    Step(F,TEXT("Completed bomb activity frees its loops"),{},[](FFixture& X){if(!X.After(.6f))return false;X.Require(X.Audio->GetActiveLoopCount()==0,TEXT("No orphan charge or fuse loop remains"));return true;});
    Step(F,TEXT("Physical floor slide and wall impact trigger crate sounds"),[](FFixture& X){
        X.PlacePlayer(FVector(-400,-350,95));X.Count=X.Heard(EBDSound::CrateSlide);X.Count2=X.Heard(EBDSound::CrateImpact);X.PlaceCrate(FVector(-800,350,61),FVector(-650,0,0));
    },[](FFixture& X){if(!X.After(.8f))return false;X.Require(X.Heard(EBDSound::CrateSlide)>X.Count,TEXT("A supported moving box starts friction audio"));X.Require(X.Heard(EBDSound::CrateImpact)>X.Count2,TEXT("A real wall contact produces impact audio"));return true;});
    Step(F,TEXT("Independent respawns play on return"),[](FFixture& X){X.Count=X.Heard(EBDSound::Respawn);X.Player->Respawn();X.Mode->Crate->Respawn();},[](FFixture& X){
        if(!X.After(.3f) || X.Player->IsRecovering() || X.Mode->Crate->IsRecovering())return false;
        X.Require(X.Heard(EBDSound::Respawn)==X.Count+2,TEXT("Player and cargo each announce their return once"));return true;
    });
    Step(F,TEXT("Settled delivery produces one success cue"),[](FFixture& X){X.Count=X.Heard(EBDSound::GoalComplete);FVector P=X.Mode->Goal->GetActorLocation();P.Z=61;X.PlaceCrate(P);},[](FFixture& X){
        if(!X.Mode->bCompleted)return false;X.Require(X.Heard(EBDSound::GoalComplete)==X.Count+1,TEXT("Actual goal settling triggers success"));return true;
    });
    Step(F,TEXT("Success finishes and frees voices over paused results"),{},[](FFixture& X){
        if(!X.After(1.1f))return false;
        X.Require(X.Heard(EBDSound::GoalComplete)==X.Count+1,TEXT("Completion is edge-triggered"));
        X.Require(X.Session->GetScreen()==EBDAlphaScreen::Results && UGameplayStatics::IsGamePaused(X.World),TEXT("The voice cleanup is exercised while results pauses gameplay"));
        X.Require(X.Audio->GetActiveVoiceCount()==0,TEXT("Finished success and ended loops are released even while paused"));
        X.PreviousAudio=X.Audio;X.Session->Replay();return true;
    });
    Step(F,TEXT("Replay owns a clean world audio manager"),{},[](FFixture& X){
        if(!X.After(.5f) || X.Audio==X.PreviousAudio.Get() || X.Mode->bCompleted)return false;
        X.Require(X.Audio->GetActiveLoopCount()==0 && X.Heard(EBDSound::BombCharge)==0,TEXT("Replay does not retain old continuous voices"));
        X.PreviousAudio=X.Audio;X.Session->StartLevel(UBDAlphaSession::FirstMirrorLevelIndex);return true;
    });
    Step(F,TEXT("Changing levels does not retain prior voices"),{},[](FFixture& X){
        if(!X.After(.5f) || X.Audio==X.PreviousAudio.Get() || X.Session->GetCurrentLevelIndex()!=UBDAlphaSession::FirstMirrorLevelIndex)return false;
        X.Require(X.Audio->GetActiveLoopCount()==0 && X.Heard(EBDSound::GoalComplete)==0,TEXT("Mirror begins with a fresh audio lifetime"));return true;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDAudioJungleTest,"BlastDelivery.Audio.JungleEvents",EAutomationTestFlags::EditorContext|EAutomationTestFlags::ProductFilter)
bool FBDAudioJungleTest::RunTest(const FString& Parameters)
{
    using namespace BDAudioTests;
    ADD_LATENT_AUTOMATION_COMMAND(FEditorLoadMap(TEXT("/Game/Maps/JungleBananaTrap")));
    ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
    const auto F=MakeShared<FFixture>(this);
    Step(F,TEXT("Load current Jungle"),[](FFixture& X){X.Session->StartLevel(UBDAlphaSession::JungleLevelIndex);},[](FFixture& X){return X.After(.6f) && Cast<ABDJungleGameMode>(X.Mode) && X.Keeper && X.Tree && X.Peel;});
    Step(F,TEXT("A real explosion harvests and drops fruit"),[](FFixture& X){
        X.PC->SetActorTickEnabled(false);X.Keeper->SetActorTickEnabled(false);Cast<ABDJungleGameMode>(X.Mode)->Settings->DetectionRange=0.f;
        X.PlacePlayer(X.Tree->GetActorLocation()+FVector(-155,-80,93));X.Mode->SetSelectedBombType(X.Player,EBDBombType::Remote);X.Player->DrawBomb();
        ABDBomb* B=X.Mode->GetBombForPlayer(X.Player);if(!X.Require(B!=nullptr,TEXT("Harvest fixture creates a current bomb")))return;
        X.Player->ThrowBomb();B->Explode();X.PlacePlayer(FVector(-720,390,93));
    },[](FFixture& X){
        for(TActorIterator<ABDBomb> It(X.World);It;++It)if(It->IsRestingBanana())X.Bomb=*It;
        if(!X.Bomb.IsValid())return false;
        X.Require(X.Heard(EBDSound::BananaDrop)>0 && X.Heard(EBDSound::BananaLand)>0,TEXT("Harvest and actual ground contact both have cues"));
        X.Direction=(FVector(0,165,24)-X.Bomb->GetActorLocation()).GetSafeNormal2D();X.PlacePlayer(X.Bomb->GetActorLocation()-X.Direction*68.f);return true;
    });
    Step(F,TEXT("Body pushing fruit refreshes friction audio"),{},[](FFixture& X){
        X.Player->FacePoint(X.Player->GetActorLocation()+X.Direction*100.f);X.Player->MoveInRoom(FVector2D(X.Direction.X,X.Direction.Y)*.35f);
        if(!X.After(.7f))return false;X.Player->MoveInRoom(FVector2D::ZeroVector);X.Require(X.Heard(EBDSound::BananaPush)>0,TEXT("The banana body-push event starts its scrape loop"));return true;
    });
    Step(F,TEXT("Valid keeper approach unlocks the physical gate"),[](FFixture& X){
        auto* J=Cast<ABDJungleGameMode>(X.Mode);X.PlacePlayer(FVector(-620,390,93));
        X.Bomb->SetActorLocation(FVector(0,165,24),false,nullptr,ETeleportType::TeleportPhysics);
        X.Bomb->Collision->SetPhysicsLinearVelocity(FVector::ZeroVector);X.Bomb->Collision->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
        X.Keeper->GetCharacterMovement()->StopMovementImmediately();X.Keeper->SetActorLocation(J->GetGateApproach(),false,nullptr,ETeleportType::TeleportPhysics);
        X.Keeper->SetActorTickEnabled(true);X.Keeper->AttractBanana(X.Bomb.Get());
    },[](FFixture& X){
        auto* J=Cast<ABDJungleGameMode>(X.Mode);if(!J->Passage->bOpen)return false;
        X.Require(X.Heard(EBDSound::KeyUnlock)==1,TEXT("One gate opening produces one key/lock cue"));return true;
    });
    Step(F,TEXT("Actual banana consumption starts chew audio"),{},[](FFixture& X){
        if(!X.Keeper->IsEating())return false;X.Require(X.Heard(EBDSound::KeeperChew)>0 && X.Audio->GetLoopPitch(EBDSound::KeeperChew,X.Keeper)>0.f,TEXT("Keeper chewing is tied to a real meal"));
        X.Count=X.Heard(EBDSound::PeelSlip);X.PlacePlayer(X.Peel->GetActorLocation());return true;
    });
    Step(F,TEXT("Player crossing peel triggers slip without consuming it"),{},[](FFixture& X){
        if(X.Heard(EBDSound::PeelSlip)<=X.Count)return false;X.Require(!X.Peel->IsConsumed(),TEXT("Sound addition preserves the existing reusable player peel"));
        X.PlacePlayer(FVector(-620,390,93));X.Direction=X.Peel->GetActorLocation();X.Count=X.Heard(EBDSound::PeelCrush);
        X.PlaceCrate(X.Direction+FVector(-120,0,61),FVector(220,0,0));return true;
    });
    Step(F,TEXT("Moving cargo crushes a peel once"),{},[](FFixture& X){
        if(X.Heard(EBDSound::PeelCrush)<=X.Count)return false;X.Require(X.Heard(EBDSound::PeelCrush)==X.Count+1,TEXT("Peel crushing is a single event"));X.Mode->RestartTutorial();return true;
    });
    Step(F,TEXT("Jungle reset removes the previous meal loop"),{},[](FFixture& X){
        if(!X.After(.4f))return false;X.Require(!X.Keeper->IsEating() && X.Audio->GetLoopPitch(EBDSound::KeeperChew,X.Keeper)<=0.f,TEXT("Reset stops chewing and restores the keeper"));X.PC->SetActorTickEnabled(true);return true;
    });
    ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());return true;
}
#endif
