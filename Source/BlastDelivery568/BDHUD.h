#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "BDHUD.generated.h"

// Visual state only: never changes gameplay energy or regeneration.
struct FBDEnergyDisplayState
{
    float Opacity = 0.f;
    float Fraction = 1.f;
    void Update(float ActualFraction, bool bUsingEnergy, float Now);
private:
    float FullIdleSince = -1.f;
    float LastUpdate = -1.f;
};

UCLASS()
class BLASTDELIVERY568_API ABDHUD : public AHUD
{
    GENERATED_BODY()
public:
    virtual void DrawHUD() override;
private:
    TMap<TWeakObjectPtr<const class ABDCharacter>,FBDEnergyDisplayState> EnergyDisplay;
    void DrawAlphaGuides();
    void DrawEnergy(const class ABDCharacter* Player);
    void DrawThrowGuide(const class ABDCharacter* Player, const class ABDBomb* Bomb, float Width);
    void WorldLine(const FVector& A, const FVector& B, const FLinearColor& Color, float Width);
    void Label(const FString& Text, const FVector& Location, const FLinearColor& Color);
};
