#include "BDAudio.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundWaveProcedural.h"
#include "GameFramework/Actor.h"
#include "Engine/World.h"

namespace
{
constexpr float Tau = 2.f * PI;
constexpr int32 MaxVoices = 28;
constexpr int32 MaxLoops = 12;
float Duration(EBDSound Cue)
{
    static constexpr float Values[] = {.12f,1.f,.28f,1.f,.72f,1.f,.20f,.22f,.48f,.72f,.26f,.18f,1.f,.46f,1.2f,.43f,.28f,.8f};
    static_assert(UE_ARRAY_COUNT(Values)==static_cast<int32>(EBDSound::Count));
    return Values[static_cast<int32>(Cue)];
}
float Gain(EBDSound Cue)
{
    // Continuous layers stay below discrete gameplay events in the shared mix.
    static constexpr float Values[] = {.22f,.17f,.37f,.13f,.62f,.16f,.36f,.31f,.43f,.55f,.30f,.28f,.17f,.38f,.26f,.40f,.38f,.34f};
    static_assert(UE_ARRAY_COUNT(Values)==static_cast<int32>(EBDSound::Count));
    return Values[static_cast<int32>(Cue)];
}
float Cooldown(EBDSound Cue)
{
    switch (Cue)
    {
    case EBDSound::Footstep: return .12f;
    case EBDSound::CrateImpact: return .12f;
    case EBDSound::BananaLand: return .20f;
    case EBDSound::PlayerLand: return .18f;
    case EBDSound::GoalComplete: return .35f;
    case EBDSound::Respawn: return .25f;
    default: return .045f;
    }
}
float Envelope(float T,float D,float Attack=.008f,float Release=.04f)
{
    return FMath::Clamp(T/Attack,0.f,1.f)*FMath::Clamp((D-T)/Release,0.f,1.f);
}
float Ping(float Age,float Frequency,float Decay)
{
    if (Age<0.f) return 0.f;
    return FMath::Min(Age/.004f,1.f)*FMath::Exp(-Age*Decay)
        *(FMath::Sin(Tau*Frequency*Age)+.22f*FMath::Sin(Tau*Frequency*2.f*Age));
}
TArray<int16> Synthesize(EBDSound Cue)
{
    const float D=Duration(Cue);
    const int32 Count=FMath::RoundToInt(D*UBDAudioSubsystem::SampleRate);
    TArray<float> Raw; Raw.SetNumUninitialized(Count);
    FRandomStream Random(0xBD5000+static_cast<int32>(Cue)*7919);
    float Low=0.f,Soft=0.f,Phase=0.f,Peak=.001f;
    for (int32 I=0;I<Count;++I)
    {
        const float T=float(I)/UBDAudioSubsystem::SampleRate, U=T/D;
        const float White=Random.FRandRange(-1.f,1.f);
        Low=FMath::Lerp(Low,White,.12f); Soft=FMath::Lerp(Soft,White,.025f);
        const float Hiss=White-Low;
        float V=0.f;
        switch (Cue)
        {
        case EBDSound::Footstep:
            V=.7f*Ping(T,140.f,46.f)+Low*.55f*FMath::Exp(-T*35.f); break;
        case EBDSound::BombCharge:
            V=(FMath::Sin(Tau*144.f*T)+.28f*FMath::Sin(Tau*288.f*T)+.12f*FMath::Sin(Tau*432.f*T))
                *(.8f+.2f*FMath::Sin(Tau*6.f*T)); break;
        case EBDSound::BombThrow:
            Phase+=Tau*FMath::Lerp(720.f,190.f,U)/UBDAudioSubsystem::SampleRate;
            V=(Low*3.f+.12f*FMath::Sin(Phase))*FMath::Sin(PI*U)*FMath::Exp(-1.2f*U); break;
        case EBDSound::BombFuse:
            V=Hiss*.28f*(.7f+.3f*FMath::Sin(Tau*23.f*T))
                +Low*.6f*FMath::Pow(FMath::Max(0.f,FMath::Sin(Tau*11.f*T)),14.f); break;
        case EBDSound::BombExplosion:
            Phase+=Tau*(42.f+80.f*FMath::Exp(-T*18.f))/UBDAudioSubsystem::SampleRate;
            V=.8f*FMath::Sin(Phase)*FMath::Exp(-T*8.f)+Soft*4.f*FMath::Exp(-T*5.5f)
                +Low*1.2f*FMath::Exp(-T*22.f)+Hiss*.12f*FMath::Exp(-T*35.f); break;
        case EBDSound::CrateSlide:
            V=Low*(.7f+.2f*FMath::Sin(Tau*17.f*T))+.035f*FMath::Sin(Tau*126.f*T)
                +Soft*FMath::Pow(FMath::Max(0.f,FMath::Sin(Tau*7.f*T)),4.f); break;
        case EBDSound::CrateImpact:
            V=.75f*Ping(T,132.f,26.f)+.45f*Ping(T,211.f,35.f)+Low*FMath::Exp(-T*32.f); break;
        case EBDSound::PlayerLand:
            V=.8f*Ping(T,92.f,22.f)+.25f*Ping(T-.028f,166.f,30.f)+Soft*1.7f*FMath::Exp(-T*22.f); break;
        case EBDSound::Respawn:
            V=.7f*Ping(T,392.f,10.f)+.65f*Ping(T-.09f,523.25f,11.f)+.6f*Ping(T-.18f,784.f,13.f); break;
        case EBDSound::GoalComplete:
            V=.55f*Ping(T,523.25f,8.f)+.48f*Ping(T-.09f,659.25f,8.f)+.44f*Ping(T-.18f,783.99f,8.f)
                +.4f*Ping(T-.28f,1046.5f,9.f); break;
        case EBDSound::BananaDrop:
            Phase+=Tau*FMath::Lerp(580.f,220.f,U)/UBDAudioSubsystem::SampleRate;
            V=(.35f*FMath::Sin(Phase)+Low*.6f)*FMath::Sin(PI*U); break;
        case EBDSound::BananaLand:
            V=.75f*Ping(T,184.f,28.f)+Soft*2.f*FMath::Exp(-T*24.f); break;
        case EBDSound::BananaPush:
            V=Low*.55f+.10f*FMath::Sin(Tau*210.f*T+1.5f*FMath::Sin(Tau*7.f*T)); break;
        case EBDSound::KeyUnlock:
            V=.35f*Ping(T,1331.f,32.f)+.3f*Ping(T-.08f,1777.f,34.f)+.7f*Ping(T-.21f,190.f,30.f)
                +Low*.8f*FMath::Exp(-FMath::Abs(T-.22f)*80.f); break;
        case EBDSound::KeeperChew:
        {
            // Exaggerated soft mouth pops and wet crunch; intentionally cartoon Foley, not speech.
            const float Bite=FMath::Fmod(T,.4f);
            V=.65f*Ping(Bite,135.f,24.f)+.3f*Ping(Bite-.11f,220.f,30.f)
                +Low*1.2f*FMath::Exp(-Bite*15.f)+Hiss*.06f*FMath::Exp(-Bite*30.f); break;
        }
        case EBDSound::PeelSlip:
            Phase+=Tau*(360.f+650.f*FMath::Sin(PI*U))/UBDAudioSubsystem::SampleRate;
            V=(.5f*FMath::Sin(Phase)+.15f*FMath::Sin(Phase*2.f)+Low*.3f)*FMath::Sin(PI*U); break;
        case EBDSound::PeelCrush:
            Phase+=Tau*FMath::Lerp(430.f,120.f,U)/UBDAudioSubsystem::SampleRate;
            V=.7f*Ping(T,110.f,24.f)+Low*1.1f*FMath::Exp(-T*16.f)
                +.25f*FMath::Sin(Phase)*FMath::Sin(PI*U); break;
        case EBDSound::SpikeRetract:
            // Brief ratcheting scrape and descending servo, ending in a soft latch.
            Phase+=Tau*FMath::Lerp(250.f,85.f,U)/UBDAudioSubsystem::SampleRate;
            V=(Low*.9f*(.65f+.35f*FMath::Sin(Tau*37.f*T))+.18f*FMath::Sin(Phase)
                +Hiss*.045f)*FMath::Sin(PI*U)+.6f*Ping(T-.68f,120.f,32.f); break;
        default: break;
        }
        V*=Envelope(T,D,.006f,UBDAudioSubsystem::IsLoopCue(Cue)?.012f:.035f);
        Raw[I]=V; Peak=FMath::Max(Peak,FMath::Abs(V));
    }
    TArray<int16> Samples; Samples.SetNumUninitialized(Count);
    // Leave headroom before the per-cue mix gains; no clipping in source PCM.
    for (int32 I=0;I<Count;++I) Samples[I]=int16(FMath::Clamp(Raw[I]/Peak,-1.f,1.f)*22936.f);
    Samples[0]=Samples.Last()=0;
    return Samples;
}
}

const TCHAR* UBDAudioSubsystem::CueName(EBDSound Cue)
{
    static const TCHAR* Names[]={TEXT("Footstep"),TEXT("BombCharge"),TEXT("BombThrow"),TEXT("BombFuse"),TEXT("BombExplosion"),
        TEXT("CrateSlide"),TEXT("CrateImpact"),TEXT("PlayerLand"),TEXT("Respawn"),TEXT("GoalComplete"),TEXT("BananaDrop"),
        TEXT("BananaLand"),TEXT("BananaPush"),TEXT("KeyUnlock"),TEXT("KeeperChew"),TEXT("PeelSlip"),TEXT("PeelCrush"),TEXT("SpikeRetract")};
    static_assert(UE_ARRAY_COUNT(Names)==static_cast<int32>(EBDSound::Count));
    return Cue<EBDSound::Count?Names[static_cast<int32>(Cue)]:TEXT("Invalid");
}
bool UBDAudioSubsystem::IsLoopCue(EBDSound Cue)
{
    return Cue==EBDSound::BombCharge || Cue==EBDSound::BombFuse || Cue==EBDSound::CrateSlide
        || Cue==EBDSound::BananaPush || Cue==EBDSound::KeeperChew;
}
const TArray<int16>& UBDAudioSubsystem::GetSynthSamples(EBDSound Cue)
{
    static const TArray<TArray<int16>> Cache=[]()
    {
        TArray<TArray<int16>> Result;
        for (int32 I=0;I<static_cast<int32>(EBDSound::Count);++I) Result.Add(Synthesize(static_cast<EBDSound>(I)));
        return Result;
    }();
    static const TArray<int16> Empty;
    return Cue<EBDSound::Count?Cache[static_cast<int32>(Cue)]:Empty;
}
UBDAudioSubsystem* UBDAudioSubsystem::Get(const UObject* Context)
{
    UWorld* World=IsValid(Context)?Context->GetWorld():nullptr;
    return World && World->IsGameWorld()?World->GetSubsystem<UBDAudioSubsystem>():nullptr;
}
bool UBDAudioSubsystem::DoesSupportWorldType(const EWorldType::Type Type) const
{ return Type==EWorldType::Game || Type==EWorldType::PIE || Type==EWorldType::GamePreview; }
TStatId UBDAudioSubsystem::GetStatId() const
{ RETURN_QUICK_DECLARE_CYCLE_STAT(UBDAudioSubsystem,STATGROUP_Tickables); }
FBDAudioVoice* UBDAudioSubsystem::AddVoice(EBDSound Cue,AActor* Source,bool bLoop,float Strength,float Pitch)
{
    if (Voices.Num()>=MaxVoices || (bLoop && GetActiveLoopCount()>=MaxLoops)) return nullptr;
    const auto& Samples=GetSynthSamples(Cue);
    if (Samples.IsEmpty()) return nullptr;
    FBDAudioVoice Voice;
    Voice.Cue=Cue; Voice.Source=Source; Voice.bLoop=bLoop; Voice.Duration=Duration(Cue);
    Voice.LastRefresh=GetWorld()->GetTimeSeconds();
    Voice.Pitch=Voice.TargetPitch=FMath::Clamp(Pitch,.5f,2.8f);
    Voice.TargetVolume=Gain(Cue)*FMath::Clamp(Strength,0.f,1.3f);
    Voice.Volume=bLoop?0.f:Voice.TargetVolume;
    Voice.Wave=NewObject<USoundWaveProcedural>(this);
    Voice.Wave->SetSampleRate(SampleRate);
    Voice.Wave->NumChannels=1;
    Voice.Wave->Duration=bLoop?INDEFINITELY_LOOPING_DURATION:Voice.Duration;
    Voice.Wave->SoundGroup=Cue==EBDSound::GoalComplete?SOUNDGROUP_UI:SOUNDGROUP_Effects;
    Voice.Wave->bLooping=bLoop;
    // A separate FIFO per voice; the PCM recipe is cached, never the consuming wave.
    const int32 Bytes=Samples.Num()*sizeof(int16);
    Voice.Wave->QueueAudio(reinterpret_cast<const uint8*>(Samples.GetData()),Bytes);
    if (bLoop) Voice.Wave->QueueAudio(reinterpret_cast<const uint8*>(Samples.GetData()),Bytes);
    Voice.Component=NewObject<UAudioComponent>(GetWorld());
    Voice.Component->bAutoActivate=false;
    Voice.Component->bAutoDestroy=false;
    Voice.Component->bAllowSpatialization=false;
    // Explicit pausing below lets the success cue finish over the paused results UI.
    // A screen-space mix is intentional: orthographic camera height must not mute Foley.
    Voice.Component->bIsUISound=true;
    Voice.Component->RegisterComponentWithWorld(GetWorld());
    Voice.Component->SetSound(Voice.Wave);
    Voice.Component->SetVolumeMultiplier(Voice.Volume);
    Voice.Component->SetPitchMultiplier(Voice.Pitch);
    Voice.Component->Play();
    PlayCounts.FindOrAdd(Cue)++;
    return &Voices.Add_GetRef(MoveTemp(Voice));
}
void UBDAudioSubsystem::Play(EBDSound Cue,AActor* Source,float Strength)
{
    if (Cue>=EBDSound::Count || IsLoopCue(Cue) || Strength<=0.f || !GetWorld()
        || (GetWorld()->IsPaused() && Cue!=EBDSound::GoalComplete)) return;
    const double Now=GetWorld()->GetTimeSeconds();
    auto& Events=LastEvents.FindOrAdd(Source);
    if (const double* Last=Events.Find(Cue)) if (Now-*Last<Cooldown(Cue)) return;
    const int32 Limit=Cue==EBDSound::BombExplosion?3:(Cue==EBDSound::Footstep?4:6);
    int32 Concurrent=0;
    for (const auto& Voice:Voices) if (Voice.Cue==Cue) ++Concurrent;
    if (Concurrent>=Limit) return;
    const float Variation=(Cue==EBDSound::GoalComplete || Cue==EBDSound::Respawn)?1.f:PitchRandom.FRandRange(.94f,1.06f);
    if (AddVoice(Cue,Source,false,Strength,Variation)) Events.Add(Cue,Now);
}
void UBDAudioSubsystem::SetLoop(EBDSound Cue,AActor* Source,bool bActive,float Intensity,float Pitch)
{
    if (!IsLoopCue(Cue) || !Source || !GetWorld()) return;
    FBDAudioVoice* Found=Voices.FindByPredicate([&](const auto& V){return V.bLoop && V.Source==Source && V.Cue==Cue;});
    if (!bActive || Intensity<=0.f || !IsValid(Source) || Source->IsActorBeingDestroyed())
    { if (Found) EndLoop(*Found); return; }
    if (GetWorld()->IsPaused()) return;
    if (!Found) Found=AddVoice(Cue,Source,true,Intensity,Pitch);
    if (!Found) return;
    Found->bEnding=false; Found->FadeRemaining=0.f;
    Found->TargetVolume=Gain(Cue)*FMath::Clamp(Intensity,0.f,1.3f);
    Found->TargetPitch=FMath::Clamp(Pitch,.5f,2.8f);
    Found->LastRefresh=GetWorld()->GetTimeSeconds();
}
void UBDAudioSubsystem::EndLoop(FBDAudioVoice& Voice)
{
    if (Voice.bEnding) return;
    Voice.bEnding=true; Voice.FadeRemaining=.08f; Voice.TargetVolume=0.f;
}
void UBDAudioSubsystem::StopSource(AActor* Source)
{ for (auto& Voice:Voices) if (Voice.bLoop && Voice.Source==Source) EndLoop(Voice); }
void UBDAudioSubsystem::StopAllLoops()
{ for (auto& Voice:Voices) if (Voice.bLoop) EndLoop(Voice); }
int32 UBDAudioSubsystem::GetPlayCount(EBDSound Cue) const
{ const int32* Found=PlayCounts.Find(Cue); return Found?*Found:0; }
int32 UBDAudioSubsystem::GetActiveLoopCount() const
{ int32 Count=0; for (const auto& Voice:Voices) if (Voice.bLoop && !Voice.bEnding) ++Count; return Count; }
float UBDAudioSubsystem::GetLoopPitch(EBDSound Cue,const AActor* Source) const
{ for (const auto& Voice:Voices) if (Voice.bLoop && !Voice.bEnding && Voice.Cue==Cue && Voice.Source==Source) return Voice.Pitch; return 0.f; }
void UBDAudioSubsystem::RemoveVoice(int32 Index)
{
    auto& Voice=Voices[Index];
    if (IsValid(Voice.Component)) { Voice.Component->Stop(); Voice.Component->DestroyComponent(); }
    if (IsValid(Voice.Wave)) Voice.Wave->ResetAudio();
    Voices.RemoveAtSwap(Index);
}
void UBDAudioSubsystem::Tick(float DeltaSeconds)
{
    if (!GetWorld()) return;
    // Audio devices advance in real time, including the success cue over paused results.
    const double RealNow=FPlatformTime::Seconds();
    const float AudioDelta=LastTickTime>0.?float(RealNow-LastTickTime):DeltaSeconds;
    LastTickTime=RealNow;
    bPlaybackPaused=GetWorld()->IsPaused();
    const double Now=GetWorld()->GetTimeSeconds();
    for (int32 I=Voices.Num()-1;I>=0;--I)
    {
        auto& Voice=Voices[I];
        if (!IsValid(Voice.Component) || !IsValid(Voice.Wave)) { RemoveVoice(I); continue; }
        const bool Paused=bPlaybackPaused && Voice.Cue!=EBDSound::GoalComplete;
        if (Paused!=Voice.bPaused) { Voice.Component->SetPaused(Paused); Voice.bPaused=Paused; }
        // A destroyed owner cannot strand a continuous sound, even inside a pause menu.
        if (Voice.bLoop && (!Voice.Source.IsValid() || Voice.Source->IsActorBeingDestroyed()))
        { RemoveVoice(I); continue; }
        if (Paused && Voice.bLoop && Voice.bEnding) { RemoveVoice(I); continue; }
        if (Paused) continue;
        Voice.Age+=AudioDelta*Voice.Pitch;
        if (!Voice.bLoop && Voice.Age>=Voice.Duration+.06f) { RemoveVoice(I); continue; }
        if (Voice.bLoop)
        {
            if (Now-Voice.LastRefresh>.25) EndLoop(Voice);
            if (Voice.bEnding)
            {
                Voice.FadeRemaining-=AudioDelta;
                if (Voice.FadeRemaining<=0.f) { RemoveVoice(I); continue; }
                Voice.Volume=FMath::Min(Voice.Volume,Gain(Voice.Cue)*Voice.FadeRemaining/.08f);
            }
            else Voice.Volume=FMath::FInterpTo(Voice.Volume,Voice.TargetVolume,AudioDelta,14.f);
            Voice.Pitch=FMath::FInterpTo(Voice.Pitch,Voice.TargetPitch,AudioDelta,12.f);
            // Refill only when needed. QueueAudio is thread-safe; no actor access on audio thread.
            if (Voice.Wave->GetAvailableAudioByteCount()<int32(SampleRate*2*.4f*Voice.Pitch))
            {
                const auto& Samples=GetSynthSamples(Voice.Cue);
                Voice.Wave->QueueAudio(reinterpret_cast<const uint8*>(Samples.GetData()),Samples.Num()*sizeof(int16));
            }
        }
        Voice.Component->SetVolumeMultiplier(Voice.Volume);
        Voice.Component->SetPitchMultiplier(Voice.Pitch);
    }
    CleanupTime+=DeltaSeconds;
    if (CleanupTime>2.f)
    {
        CleanupTime=0.f;
        for (auto It=LastEvents.CreateIterator();It;++It) if (!It.Key().IsValid()) It.RemoveCurrent();
    }
}
void UBDAudioSubsystem::Deinitialize()
{
    for (int32 I=Voices.Num()-1;I>=0;--I) RemoveVoice(I);
    LastEvents.Empty(); PlayCounts.Empty(); Super::Deinitialize();
}
namespace BDAudio
{
void Play(const UObject* Context,EBDSound Cue,AActor* Source,float Strength)
{ if (auto* Audio=UBDAudioSubsystem::Get(Context)) Audio->Play(Cue,Source,Strength); }
void Loop(AActor* Source,EBDSound Cue,bool bActive,float Intensity,float Pitch)
{ if (auto* Audio=UBDAudioSubsystem::Get(Source)) Audio->SetLoop(Cue,Source,bActive,Intensity,Pitch); }
void Stop(AActor* Source)
{ if (auto* Audio=UBDAudioSubsystem::Get(Source)) Audio->StopSource(Source); }
}
