#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BDAudio.generated.h"

class UAudioComponent;
class USoundWaveProcedural;

// Original, locally synthesized cartoon Foley. No external samples or downloads.
enum class EBDSound : uint8
{
    Footstep, BombCharge, BombThrow, BombFuse, BombExplosion, CrateSlide,
    CrateImpact, PlayerLand, Respawn, GoalComplete, BananaDrop, BananaLand,
    BananaPush, KeyUnlock, KeeperChew, PeelSlip, PeelCrush, SpikeRetract, Count
};

USTRUCT()
struct FBDAudioVoice
{
    GENERATED_BODY()
    UPROPERTY(Transient) TObjectPtr<UAudioComponent> Component;
    UPROPERTY(Transient) TObjectPtr<USoundWaveProcedural> Wave;
    TWeakObjectPtr<AActor> Source;
    EBDSound Cue = EBDSound::Footstep;
    float Age = 0.f, Duration = 0.f, Volume = 0.f, TargetVolume = 0.f;
    float Pitch = 1.f, TargetPitch = 1.f, FadeRemaining = 0.f;
    double LastRefresh = 0.;
    bool bLoop = false, bEnding = false, bPaused = false;
};

UCLASS()
class BLASTDELIVERY568_API UBDAudioSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()
public:
    static UBDAudioSubsystem* Get(const UObject* Context);
    virtual void Tick(float DeltaSeconds) override;
    virtual TStatId GetStatId() const override;
    virtual bool IsTickableWhenPaused() const override { return true; }
    virtual void Deinitialize() override;
    void Play(EBDSound Cue, AActor* Source = nullptr, float Strength = 1.f);
    void SetLoop(EBDSound Cue, AActor* Source, bool bActive, float Intensity = 1.f, float Pitch = 1.f);
    // Stop continuous activity, never cut off a just-triggered explosion/impact.
    void StopSource(AActor* Source);
    void StopAllLoops();
    int32 GetPlayCount(EBDSound Cue) const;
    int32 GetActiveLoopCount() const;
    int32 GetActiveVoiceCount() const { return Voices.Num(); }
    float GetLoopPitch(EBDSound Cue, const AActor* Source) const;
    bool IsPlaybackPaused() const { return bPlaybackPaused; }
    static const TArray<int16>& GetSynthSamples(EBDSound Cue);
    static const TCHAR* CueName(EBDSound Cue);
    static bool IsLoopCue(EBDSound Cue);
    static constexpr int32 SampleRate = 32000;
protected:
    virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
private:
    UPROPERTY(Transient) TArray<FBDAudioVoice> Voices;
    TMap<TWeakObjectPtr<AActor>, TMap<EBDSound, double>> LastEvents;
    TMap<EBDSound, int32> PlayCounts;
    bool bPlaybackPaused = false;
    float CleanupTime = 0.f;
    double LastTickTime = 0.;
    FRandomStream PitchRandom = FRandomStream(0xBD5017);
    FBDAudioVoice* AddVoice(EBDSound Cue, AActor* Source, bool bLoop, float Strength, float Pitch);
    void RemoveVoice(int32 Index);
    static void EndLoop(FBDAudioVoice& Voice);
};

namespace BDAudio
{
    BLASTDELIVERY568_API void Play(const UObject* Context, EBDSound Cue, AActor* Source = nullptr, float Strength = 1.f);
    BLASTDELIVERY568_API void Loop(AActor* Source, EBDSound Cue, bool bActive, float Intensity = 1.f, float Pitch = 1.f);
    BLASTDELIVERY568_API void Stop(AActor* Source);
}
