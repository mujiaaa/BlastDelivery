#pragma once

#include "CoreMinimal.h"
#include "BDGameMode.h"
#include "BDPuzzleActors.h"
#include "BDPracticeLevels.generated.h"

// A slow, reversible shutter. Its clearance sweep never drives into a parked
// crate or courier; its visible wall and physical wall travel together.
UCLASS()
class BLASTDELIVERY568_API ABDPracticeMovingWall : public ABDBarrier
{
    GENERATED_BODY()
public:
    ABDPracticeMovingWall();
    virtual void Tick(float DeltaSeconds) override;
    void ConfigureRail(FVector Start, FVector End);
    FVector GetRailStart() const { return RailStart; }
    FVector GetRailEnd() const { return RailEnd; }
    float GetTravelSpeed() const { return TravelSpeed; }
private:
    FVector RailStart=FVector::ZeroVector;
    FVector RailEnd=FVector::ZeroVector;
    float TravelSpeed=70.f;
    float WaitRemaining=.9f;
    bool bTowardEnd=true;
};

UCLASS()
class BLASTDELIVERY568_API ABDPracticeGameMode : public ABDGameMode
{
    GENERATED_BODY()
public:
    ABDPracticeGameMode();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void RestartTutorial() override;
    virtual bool SupportsAlphaGuides() const override { return true; }
    virtual bool SupportsGoalAssist() const override { return true; }
    bool IsReady() const { return bReady; }
    uint8 GetPracticeKind() const { return PracticeKind; }
    UPROPERTY() TObjectPtr<ABDCharacter> Courier;
    UPROPERTY() TObjectPtr<ABDPracticeMovingWall> MovingWall;
protected:
    uint8 PracticeKind=0;
private:
    void BuildRoom();
    bool PossessCourier();
    bool bReady=false;
    FVector2D HalfRoom=FVector2D(650,400);
};

UCLASS()
class BLASTDELIVERY568_API ABDShortTossGameMode : public ABDPracticeGameMode
{
    GENERATED_BODY()
public:
    ABDShortTossGameMode() { PracticeKind=0; }
};

UCLASS()
class BLASTDELIVERY568_API ABDLongTossGameMode : public ABDPracticeGameMode
{
    GENERATED_BODY()
public:
    ABDLongTossGameMode() { PracticeKind=1; }
};

UCLASS()
class BLASTDELIVERY568_API ABDTimingPracticeGameMode : public ABDPracticeGameMode
{
    GENERATED_BODY()
public:
    ABDTimingPracticeGameMode() { PracticeKind=2; }
};
