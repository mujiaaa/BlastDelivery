#include "BDAlphaSession.h"
#include "BDGameMode.h"
#include "BDAlphaMenu.h"
#include "TimerManager.h"
#include "BDPlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Engine/World.h"
#include "AudioDevice.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ConfigCacheIni.h"

namespace
{
constexpr const TCHAR* AlphaPreferences = TEXT("BlastDelivery.AlphaPreferences");
constexpr float TimeTargets[] = {120.f,150.f,240.f,180.f,300.f,420.f,420.f};
constexpr int32 BombTargets[] = {8,3,6,12,20,24,24};
static_assert(UE_ARRAY_COUNT(TimeTargets)==UBDAlphaSession::LevelCount);
static_assert(UE_ARRAY_COUNT(BombTargets)==UBDAlphaSession::LevelCount);
const TCHAR* StarSaveKey(int32 Index)
{
    // Stable identifiers keep stars with their level when the catalog expands.
    static const TCHAR* Keys[] = {TEXT("TutorialStars"),TEXT("CliffStars"),TEXT("SpikeStars"),TEXT("PlaygroundStars"),
        TEXT("MirrorDeliveryStars"),
        TEXT("AirportStars"),TEXT("JungleStars")};
    static_assert(UE_ARRAY_COUNT(Keys)==UBDAlphaSession::LevelCount);
    return Keys[Index];
}
int32 LegacyStarLevel(int32 Index)
{
    // The rebuilt mirror puzzle starts fresh; other levels retain their original saves.
    static constexpr int32 OldIndices[] = {0,-1,-1,1,-1,3,4};
    static_assert(UE_ARRAY_COUNT(OldIndices)==UBDAlphaSession::LevelCount);
    return OldIndices[Index];
}
bool UseSavedControlPreference()
{
    return !GIsAutomationTesting && !FParse::Param(FCommandLine::Get(), TEXT("BDAlphaAutomation"));
}
}

void UBDAlphaSession::Init()
{
    Super::Init();
    PlaygroundSettings = FBDPhysicsSettings();
    MirrorSizes.Init(FVector(1.5),MirrorLevelCount);
    if (GConfig && UseSavedControlPreference())
        GConfig->GetBool(AlphaPreferences, TEXT("SimpleControls"), bSimpleControls, GGameUserSettingsIni);
    if (FParse::Param(FCommandLine::Get(),TEXT("BDAlphaAutomation"))) Screen=EBDAlphaScreen::Playing;
}

const TArray<FBDTuningParameter>& UBDAlphaSession::Parameters()
{
    static const TArray<FBDTuningParameter> Values = {
        {TEXT("PlayerSize"),TEXT("Character size"),0,.5f,2.f,&FBDPhysicsSettings::PlayerSize},
        {TEXT("MoveSpeed"),TEXT("Move speed"),0,2.5f,8.5f,&FBDPhysicsSettings::MoveSpeed},
        {TEXT("MovementAcceleration"),TEXT("Acceleration"),0,6.f,28.f,&FBDPhysicsSettings::MovementAcceleration},
        {TEXT("MovementBraking"),TEXT("Braking"),0,4.f,24.f,&FBDPhysicsSettings::MovementBraking},
        {TEXT("AirSteering"),TEXT("Air steering"),0,.5f,5.f,&FBDPhysicsSettings::AirSteering},
        {TEXT("HeldRecoilSpeed"),TEXT("Held-blast recoil"),0,4.f,14.f,&FBDPhysicsSettings::HeldRecoilSpeed},
        {TEXT("HeldBlastLift"),TEXT("Held-blast lift"),0,3.f,10.f,&FBDPhysicsSettings::HeldBlastLift},
        {TEXT("BombSize"),TEXT("Bomb size"),1,.5f,2.f,&FBDPhysicsSettings::BombSize},
        {TEXT("FuseSeconds"),TEXT("Fuse duration"),1,1.5f,8.f,&FBDPhysicsSettings::FuseSeconds},
        {TEXT("ChargeSeconds"),TEXT("Throw charge time (s)"),1,.25f,6.f,&FBDPhysicsSettings::ChargeSeconds},
        {TEXT("PowerChargeSeconds"),TEXT("Power charge time (s)"),1,.25f,6.f,&FBDPhysicsSettings::PowerChargeSeconds},
        {TEXT("ManualBombSizeStep"),TEXT("Manual size step"),1,.025f,.5f,&FBDPhysicsSettings::ManualBombSizeStep},
        {TEXT("MinThrowSpeed"),TEXT("Minimum throw speed"),1,0.f,2.f,&FBDPhysicsSettings::MinThrowSpeed},
        {TEXT("ThrowSpeed"),TEXT("Maximum throw speed"),1,2.f,12.f,&FBDPhysicsSettings::ThrowSpeed},
        {TEXT("MinThrowLift"),TEXT("Minimum throw lift"),1,0.f,.5f,&FBDPhysicsSettings::MinThrowLift},
        {TEXT("ThrowLift"),TEXT("Maximum throw lift"),1,.5f,6.f,&FBDPhysicsSettings::ThrowLift},
        {TEXT("ChargeThrowExponent"),TEXT("Throw charge curve"),1,.25f,3.f,&FBDPhysicsSettings::ChargeThrowExponent},
        {TEXT("BlastRadius"),TEXT("Base blast radius"),1,1.5f,6.f,&FBDPhysicsSettings::BlastRadius},
        {TEXT("MaxChargeRadiusMultiplier"),TEXT("Maximum radius multiplier"),1,1.f,3.f,&FBDPhysicsSettings::MaxChargeRadiusMultiplier},
        {TEXT("ChargeRadiusExponent"),TEXT("Radius charge curve"),1,.25f,3.f,&FBDPhysicsSettings::ChargeRadiusExponent},
        {TEXT("BlastImpulse"),TEXT("Base crate blast impulse"),1,140.f,650.f,&FBDPhysicsSettings::BlastImpulse},
        {TEXT("MaxChargeImpulseMultiplier"),TEXT("Maximum force multiplier"),1,1.f,3.f,&FBDPhysicsSettings::MaxChargeImpulseMultiplier},
        {TEXT("ChargeImpulseExponent"),TEXT("Force charge curve"),1,.25f,3.f,&FBDPhysicsSettings::ChargeImpulseExponent},
        {TEXT("PlayerBlastSpeed"),TEXT("Ground-blast recoil"),1,8.f,26.f,&FBDPhysicsSettings::PlayerBlastSpeed},
        {TEXT("MaxChargeVisualScale"),TEXT("Maximum bomb growth"),1,1.f,2.f,&FBDPhysicsSettings::MaxChargeVisualScale},
        {TEXT("CollisionFuseMultiplier"),TEXT("Collision fuse speed"),1,2.f,20.f,&FBDPhysicsSettings::CollisionFuseMultiplier},
        {TEXT("BombBlastTransferMultiplier"),TEXT("Bomb-to-bomb launch strength"),1,0.f,3.f,&FBDPhysicsSettings::BombBlastTransferMultiplier},
        {TEXT("CrateSize"),TEXT("Crate size"),2,.5f,2.f,&FBDPhysicsSettings::CrateSize},
        {TEXT("CrateMass"),TEXT("Mass"),2,10.f,60.f,&FBDPhysicsSettings::CrateMass},
        {TEXT("CrateDamping"),TEXT("Linear damping"),2,0.f,3.f,&FBDPhysicsSettings::CrateDamping},
        {TEXT("CrateWallRestitution"),TEXT("Wall rebound"),2,0.f,1.f,&FBDPhysicsSettings::CrateWallRestitution},
        {TEXT("CrateAngularDamping"),TEXT("Angular damping"),2,0.f,6.f,&FBDPhysicsSettings::CrateAngularDamping},
        {TEXT("CrateImpactTorqueScale"),TEXT("Impact rotation"),2,0.f,1.f,&FBDPhysicsSettings::CrateImpactTorqueScale},
        {TEXT("CrateMaxAngularSpeed"),TEXT("Maximum spin speed"),2,.1f,6.f,&FBDPhysicsSettings::CrateMaxAngularSpeed},
        {TEXT("GoalAssistRange"),TEXT("Goal assist range"),2,.1f,3.f,&FBDPhysicsSettings::GoalAssistRange},
        {TEXT("EnergyCapacity"),TEXT("Energy capacity"),3,25.f,250.f,&FBDPhysicsSettings::EnergyCapacity},
        {TEXT("EnergyRegenRate"),TEXT("Recovery (energy / s)"),3,0.f,100.f,&FBDPhysicsSettings::EnergyRegenRate},
        {TEXT("EnergyRegenDelay"),TEXT("Recovery delay (s)"),3,0.f,5.f,&FBDPhysicsSettings::EnergyRegenDelay},
        {TEXT("BombChargeEnergyPerSecond"),TEXT("Charging cost (energy / s)"),3,0.f,80.f,&FBDPhysicsSettings::BombChargeEnergyPerSecond},
        {TEXT("CratePushEnergyPerSecond"),TEXT("Pushing cost (energy / s)"),3,0.f,80.f,&FBDPhysicsSettings::CratePushEnergyPerSecond},
        {TEXT("CratePushSpeed"),TEXT("Push speed (m / s)"),3,.05f,1.f,&FBDPhysicsSettings::CratePushSpeed},
        {TEXT("CratePushAcceleration"),TEXT("Push acceleration (m / s2)"),3,.2f,5.f,&FBDPhysicsSettings::CratePushAcceleration},
        {TEXT("CratePushMaxAngularSpeed"),TEXT("Push turn limit (rad / s)"),3,.1f,1.5f,&FBDPhysicsSettings::CratePushMaxAngularSpeed}
    };
    return Values;
}
bool UBDAlphaSession::UsesMirrorSizes() const
{
    // The last selected level must not change the main-menu room or its settings.
    const EBDAlphaScreen Context = Screen == EBDAlphaScreen::Settings ? ReturnScreen : Screen;
    return IsMirrorLevelIndex(CurrentLevelIndex) && (Context == EBDAlphaScreen::Playing
        || Context == EBDAlphaScreen::Pause || Context == EBDAlphaScreen::Results);
}
FBDPhysicsSettings UBDAlphaSession::GetPlaygroundSettings() const
{
    FBDPhysicsSettings Settings = PlaygroundSettings;
    if (UsesMirrorSizes())
    {
        const int32 Stage = CurrentLevelIndex - FirstMirrorLevelIndex;
        const FVector Sizes = MirrorSizes.IsValidIndex(Stage) ? MirrorSizes[Stage] : FVector(1.5);
        Settings.PlayerSize = Sizes.X;
        Settings.BombSize = Sizes.Y;
        Settings.CrateSize = Sizes.Z;
    }
    return Settings;
}
FBDPhysicsSettings UBDAlphaSession::GetAuthoredSettings() const
{
    FBDPhysicsSettings Defaults;
    if (UsesMirrorSizes()) Defaults.PlayerSize = Defaults.BombSize = Defaults.CrateSize = 1.5f;
    return Defaults;
}
float UBDAlphaSession::GetParameter(FName Id) const
{
    const FBDPhysicsSettings Settings = GetPlaygroundSettings();
    for (const auto& P : Parameters()) if (P.Id == Id) return Settings.*(P.Field);
    return 0.f;
}
void UBDAlphaSession::SetParameter(FName Id, float Value)
{
    if (!FMath::IsFinite(Value)) return;
    for (const auto& P : Parameters()) if (P.Id == Id)
    {
        FBDPhysicsSettings Candidate = GetPlaygroundSettings();
        Candidate.*(P.Field) = FMath::Clamp(Value,P.Min,P.Max);
        auto* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<ABDGameMode>() : nullptr;
        if (Mode && !Mode->ApplyPhysicsSettings(Candidate))
        {
            TuningNotice = TEXT("Move into an open area to grow.");
            return;
        }
        bPracticeRun = true;
        // Commit only the edited field so a shared mass/fuse edit cannot copy
        // Mirror's sizes into the other levels' settings.
        const int32 Stage = CurrentLevelIndex - FirstMirrorLevelIndex;
        if (UsesMirrorSizes() && P.Field == &FBDPhysicsSettings::PlayerSize) MirrorSizes[Stage].X = Candidate.PlayerSize;
        else if (UsesMirrorSizes() && P.Field == &FBDPhysicsSettings::BombSize) MirrorSizes[Stage].Y = Candidate.BombSize;
        else if (UsesMirrorSizes() && P.Field == &FBDPhysicsSettings::CrateSize) MirrorSizes[Stage].Z = Candidate.CrateSize;
        else PlaygroundSettings.*(P.Field) = Candidate.*(P.Field);
        TuningNotice.Reset();
        return;
    }
}
bool UBDAlphaSession::GetFeature(FName Id) const
{
    if (Id == TEXT("cameraShake")) return PlaygroundSettings.bCameraShake;
    if (Id == TEXT("alwaysHoldBomb")) return PlaygroundSettings.bAlwaysHoldBomb;
    if (Id == TEXT("manualBombSize")) return PlaygroundSettings.bManualBombSize;
    if (Id == TEXT("fastFuse")) return PlaygroundSettings.bFastCollisionFuse;
    if (Id == TEXT("goalAssist")) return PlaygroundSettings.bGoalAssist;
    if (Id == TEXT("trajectory")) return PlaygroundSettings.bShowTrajectory;
    if (Id == TEXT("landingPoint")) return PlaygroundSettings.bShowLandingPoint;
    if (Id == TEXT("blastPreview")) return PlaygroundSettings.bShowBlastRadius;
    if (Id == TEXT("allowMultipleBombs")) return PlaygroundSettings.bAllowMultipleBombs;
    if (Id == TEXT("bombBlastTransfer")) return PlaygroundSettings.bBombBlastTransfer;
    if (Id == TEXT("chainDetonation")) return PlaygroundSettings.bChainDetonation;
    if (Id == TEXT("slowCratePush")) return PlaygroundSettings.bSlowCratePush;
    if (Id == TEXT("bombChargeEnergy")) return PlaygroundSettings.bBombChargeEnergy;
    if (Id == TEXT("energyBar")) return PlaygroundSettings.bShowEnergyBar;
    if (Id == TEXT("energyArc")) return PlaygroundSettings.bShowEnergyArc;
    if (Id == TEXT("tutorialAssist")) return bTutorialAssist;
    return false;
}
void UBDAlphaSession::SetFeature(FName Id, bool Value)
{
    if (Id == TEXT("tutorialAssist")) { bTutorialAssist = Value; return; }
    bool FBDPhysicsSettings::* Field = nullptr;
    if (Id == TEXT("cameraShake")) Field = &FBDPhysicsSettings::bCameraShake;
    else if (Id == TEXT("alwaysHoldBomb")) Field = &FBDPhysicsSettings::bAlwaysHoldBomb;
    else if (Id == TEXT("manualBombSize")) Field = &FBDPhysicsSettings::bManualBombSize;
    else if (Id == TEXT("fastFuse")) Field = &FBDPhysicsSettings::bFastCollisionFuse;
    else if (Id == TEXT("goalAssist")) Field = &FBDPhysicsSettings::bGoalAssist;
    else if (Id == TEXT("trajectory")) Field = &FBDPhysicsSettings::bShowTrajectory;
    else if (Id == TEXT("landingPoint")) Field = &FBDPhysicsSettings::bShowLandingPoint;
    else if (Id == TEXT("blastPreview")) Field = &FBDPhysicsSettings::bShowBlastRadius;
    else if (Id == TEXT("allowMultipleBombs")) Field = &FBDPhysicsSettings::bAllowMultipleBombs;
    else if (Id == TEXT("bombBlastTransfer")) Field = &FBDPhysicsSettings::bBombBlastTransfer;
    else if (Id == TEXT("chainDetonation")) Field = &FBDPhysicsSettings::bChainDetonation;
    else if (Id == TEXT("slowCratePush")) Field = &FBDPhysicsSettings::bSlowCratePush;
    else if (Id == TEXT("bombChargeEnergy")) Field = &FBDPhysicsSettings::bBombChargeEnergy;
    else if (Id == TEXT("energyBar")) Field = &FBDPhysicsSettings::bShowEnergyBar;
    else if (Id == TEXT("energyArc")) Field = &FBDPhysicsSettings::bShowEnergyArc;
    if (!Field) return;
    FBDPhysicsSettings Candidate = GetPlaygroundSettings();
    Candidate.*Field = Value;
    if (auto* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<ABDGameMode>() : nullptr)
        if (!Mode->ApplyPhysicsSettings(Candidate)) return;
    PlaygroundSettings.*Field = Value;
    // A camera comfort preference does not change the run's gameplay rules.
    if (Id != TEXT("cameraShake")) bPracticeRun = true;
}
void UBDAlphaSession::ResetTuning()
{
    bPracticeRun = true;
    const FBDPhysicsSettings Defaults = GetAuthoredSettings();
    if (auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>())
        if (!Mode->ApplyPhysicsSettings(Defaults)) { TuningNotice=TEXT("Move into an open area to restore sizes."); return; }
    PlaygroundSettings = FBDPhysicsSettings();
    if (UsesMirrorSizes()) MirrorSizes[CurrentLevelIndex - FirstMirrorLevelIndex] = FVector(1.5);
    TuningNotice.Reset();
}
void UBDAlphaSession::SetScreen(EBDAlphaScreen Value)
{
    Screen = Value;
    if (GetWorld()) UGameplayStatics::SetGamePaused(this,Value != EBDAlphaScreen::Playing && Value != EBDAlphaScreen::MainMenu);
    if (auto* PC = Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(this,0)))
        PC->RefreshAlphaInput();
}
FString UBDAlphaSession::LevelTitle(int32 Index)
{
    static const TCHAR* Titles[] = {TEXT("Tutorial"),TEXT("Cliff"),TEXT("Spikes"),TEXT("Playground"),TEXT("Mirror"),TEXT("Airport"),TEXT("Jungle")};
    static_assert(UE_ARRAY_COUNT(Titles)==LevelCount);
    return Index >= 0 && Index < LevelCount ? Titles[Index] : TEXT("");
}
bool UBDAlphaSession::IsTuningVisible() const
{
    return bTuningVisible && (Screen==EBDAlphaScreen::Playing || Screen==EBDAlphaScreen::Settings || Screen==EBDAlphaScreen::Pause);
}
void UBDAlphaSession::ToggleTuning()
{
    if (Screen!=EBDAlphaScreen::Playing && Screen!=EBDAlphaScreen::Settings && Screen!=EBDAlphaScreen::Pause) return;
    bTuningVisible=!bTuningVisible;
    if (auto* PC=Cast<ABDPlayerController>(UGameplayStatics::GetPlayerController(this,0))) PC->RefreshAlphaInput();
}
void UBDAlphaSession::ShowMainMenu()
{
    bShowHelp=false; bTuningVisible=false;
    SetScreen(EBDAlphaScreen::MainMenu);
    if (!GetWorld()->GetAuthGameMode<ABDAlphaMenuGameMode>() && !bLoadingLevel)
    {
        bLoadingLevel=true;
        UGameplayStatics::OpenLevel(this,TEXT("/Game/Maps/Tutorial"),true,TEXT("game=/Script/BlastDelivery568.BDAlphaMenuGameMode"));
    }
}
void UBDAlphaSession::ShowLevelSelect() { bShowHelp=false; bTuningVisible=false; SetScreen(EBDAlphaScreen::LevelSelect); }
void UBDAlphaSession::StartTutorial() { StartLevel(0); }
void UBDAlphaSession::StartPlayground() { StartLevel(PlaygroundLevelIndex); }
void UBDAlphaSession::StartLevel(int32 Index)
{
    if (Index<0 || Index>=LevelCount) return;
    CurrentLevelIndex=Index; bPlayground=Index==PlaygroundLevelIndex;
    if (Index==0) bSimpleControls=true;
    bShowHelp=false; bShowHUD=true; bTuningVisible=false; bLoadingLevel=true;
    bPracticeRun=false;
    SetScreen(EBDAlphaScreen::Playing);
    const FBDPhysicsSettings Settings = GetPlaygroundSettings();
    const FBDPhysicsSettings Defaults = GetAuthoredSettings();
    for (const auto& P : Parameters()) if (!FMath::IsNearlyEqual(Settings.*P.Field,Defaults.*P.Field)) bPracticeRun=true;
    bPracticeRun |= Settings.bAlwaysHoldBomb != Defaults.bAlwaysHoldBomb
        || Settings.bManualBombSize != Defaults.bManualBombSize
        || Settings.bFastCollisionFuse != Defaults.bFastCollisionFuse
        || Settings.bGoalAssist != Defaults.bGoalAssist
        || Settings.bShowTrajectory != Defaults.bShowTrajectory
        || Settings.bShowLandingPoint != Defaults.bShowLandingPoint
        || Settings.bShowBlastRadius != Defaults.bShowBlastRadius
        || Settings.bAllowMultipleBombs != Defaults.bAllowMultipleBombs
        || Settings.bBombBlastTransfer != Defaults.bBombBlastTransfer
        || Settings.bChainDetonation != Defaults.bChainDetonation
        || Settings.bSlowCratePush != Defaults.bSlowCratePush
        || Settings.bBombChargeEnergy != Defaults.bBombChargeEnergy
        || Settings.bShowEnergyBar != Defaults.bShowEnergyBar
        || Settings.bShowEnergyArc != Defaults.bShowEnergyArc;
    const TCHAR* Maps[] = {TEXT("/Game/Maps/FiveSceneTutorial"),TEXT("/Game/Maps/Tutorial"),TEXT("/Game/Maps/Tutorial"),TEXT("/Game/Maps/Tutorial"),
        TEXT("/Game/Maps/Tutorial"),
        TEXT("/Game/Maps/Tutorial"),TEXT("/Game/Maps/JungleBananaTrap")};
    const TCHAR* Modes[] = {TEXT(""),TEXT("game=/Script/BlastDelivery568.BDCliffGameMode"),TEXT("game=/Script/BlastDelivery568.BDSpikeGameMode"),TEXT("game=/Script/BlastDelivery568.BDAlphaPlaygroundGameMode"),
        TEXT("game=/Script/BlastDelivery568.BDAlphaMirrorComboGameMode"),
        TEXT("game=/Script/BlastDelivery568.BDAlphaAirportGameMode"),TEXT("game=/Script/BlastDelivery568.BDJungleGameMode")};
    static_assert(UE_ARRAY_COUNT(Maps)==LevelCount);
    static_assert(UE_ARRAY_COUNT(Modes)==LevelCount);
    UGameplayStatics::OpenLevel(this,FName(Maps[Index]),true,Modes[Index]);
}
void UBDAlphaSession::Replay() { StartLevel(CurrentLevelIndex); }
void UBDAlphaSession::NextLevel() { if (HasNextLevel()) StartLevel(CurrentLevelIndex+1); else ShowLevelSelect(); }
void UBDAlphaSession::OpenSettings() { ReturnScreen=Screen; SetScreen(EBDAlphaScreen::Settings); }
void UBDAlphaSession::Back()
{
    if (bTuningVisible) { ToggleTuning(); return; }
    if (Screen == EBDAlphaScreen::Settings) SetScreen(ReturnScreen);
    else if (Screen == EBDAlphaScreen::Pause) Resume();
    else if (Screen == EBDAlphaScreen::LevelSelect) ShowMainMenu();
    else if (Screen == EBDAlphaScreen::Results) ShowLevelSelect();
}
void UBDAlphaSession::TogglePause()
{
    if (bTuningVisible) { ToggleTuning(); return; }
    if (Screen == EBDAlphaScreen::Playing) SetScreen(EBDAlphaScreen::Pause);
    else if (Screen == EBDAlphaScreen::Pause) Resume();
    else Back();
}
void UBDAlphaSession::Resume() { SetScreen(EBDAlphaScreen::Playing); }
int32 UBDAlphaSession::GetSavedStarMask(int32 Level) const
{
    if (Level<0 || Level>=LevelCount || !GConfig || !UseSavedControlPreference()) return 0;
    int32 Saved=0;
    if (!GConfig->GetInt(AlphaPreferences,StarSaveKey(Level),Saved,GGameUserSettingsIni))
    {
        const int32 LegacyLevel = LegacyStarLevel(Level);
        if (LegacyLevel >= 0)
            GConfig->GetInt(AlphaPreferences,*FString::Printf(TEXT("Level%dStars"),LegacyLevel),Saved,GGameUserSettingsIni);
    }
    return Saved & 7;
}
float UBDAlphaSession::GetResultTimeTarget() const
{
    return TimeTargets[FMath::Clamp(CurrentLevelIndex,0,LevelCount-1)];
}
int32 UBDAlphaSession::GetResultBombTarget() const
{
    return BombTargets[FMath::Clamp(CurrentLevelIndex,0,LevelCount-1)];
}
void UBDAlphaSession::ShowResults()
{
    if (Screen!=EBDAlphaScreen::Playing) return;
    const auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>();
    if (!Mode || !Mode->bCompleted) return;
    ResultBombs=Mode->BombsUsed; ResultTime=Mode->ElapsedSeconds;
    // Provisional playtest targets; always award the delivery star.
    ResultStars=1 | (ResultTime<=GetResultTimeTarget()?2:0) | (ResultBombs<=GetResultBombTarget()?4:0);
    bResultPractice=bPracticeRun; ++ResultsRevision; bTuningVisible=false;
    if (!bResultPractice && GConfig && UseSavedControlPreference())
    {
        const int32 Best=GetSavedStarMask(CurrentLevelIndex);
        GConfig->SetInt(AlphaPreferences,StarSaveKey(CurrentLevelIndex),Best|ResultStars,GGameUserSettingsIni);
        GConfig->Flush(false,GGameUserSettingsIni);
    }
    SetScreen(EBDAlphaScreen::Results);
}
void UBDAlphaSession::Quit()
{
    UKismetSystemLibrary::QuitGame(this,UGameplayStatics::GetPlayerController(this,0),EQuitPreference::Quit,false);
}
void UBDAlphaSession::SetSimpleControls(bool Value)
{
    if (IsTutorialControlsLocked()) return;
    if (bSimpleControls==Value) return;
    bSimpleControls=Value;
    // Only an explicit settings change persists. StartTutorial's temporary
    // Simple mode must not replace the player's saved preference.
    if (GConfig && UseSavedControlPreference())
    {
        GConfig->SetBool(AlphaPreferences, TEXT("SimpleControls"), Value, GGameUserSettingsIni);
        GConfig->Flush(false, GGameUserSettingsIni);
    }
    // A held gesture still belongs to the button that began it. In particular,
    // changing modes while paused must not erase a pending Simple left release:
    // the controller completes its original throw/drop intent after resuming.
}
bool UBDAlphaSession::IsTutorialControlsLocked() const
{
    return IsTutorial() && (Screen==EBDAlphaScreen::Playing || Screen==EBDAlphaScreen::Pause
        || (Screen==EBDAlphaScreen::Settings && (ReturnScreen==EBDAlphaScreen::Playing || ReturnScreen==EBDAlphaScreen::Pause)));
}
void UBDAlphaSession::SetVolume(float Value)
{
    Volume=FMath::Clamp(Value,0.f,1.f);
    if (GetWorld()) if (FAudioDevice* Device=GetWorld()->GetAudioDeviceRaw()) Device->SetTransientPrimaryVolume(Volume);
}
void UBDAlphaSession::OnLevelReady()
{
    bLoadingLevel=false;
    if (Screen==EBDAlphaScreen::MainMenu && !GetWorld()->GetAuthGameMode<ABDAlphaMenuGameMode>())
        GetWorld()->GetTimerManager().SetTimerForNextTick(this,&UBDAlphaSession::ShowMainMenu);
    SetVolume(Volume);
    SetScreen(Screen);
}
