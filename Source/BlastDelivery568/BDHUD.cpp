#include "BDHUD.h"
#include "BDAlphaSession.h"
#include "BDCharacter.h"
#include "BDPlayerController.h"
#include "EngineUtils.h"
#include "BDBomb.h"
#include "BDGameMode.h"
#include "BDPuzzleActors.h"
#include "BDThrowPreview.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Components/CapsuleComponent.h"
#include "Kismet/GameplayStatics.h"

void FBDEnergyDisplayState::Update(float ActualFraction, bool bUsingEnergy, float Now)
{
    ActualFraction=FMath::Clamp(ActualFraction,0.f,1.f);
    const bool bFirstUpdate=LastUpdate<0.f;
    const float Elapsed=bFirstUpdate ? 0.f : FMath::Clamp(Now-LastUpdate,0.f,.1f);
    LastUpdate=Now;
    if (bFirstUpdate) Fraction=ActualFraction;
    Fraction=FMath::Lerp(Fraction,ActualFraction,1.f-FMath::Exp(-Elapsed/.10f));
    if (FMath::Abs(Fraction-ActualFraction)<.0002f) Fraction=ActualFraction;

    const bool NeedsDisplay=ActualFraction<.9999f || bUsingEnergy;
    float TargetOpacity=0.f;
    if (NeedsDisplay)
    {
        FullIdleSince=-1.f;
        TargetOpacity=1.f;
    }
    else
    {
        if (FullIdleSince<0.f) FullIdleSince=Now;
        // A full, unused bar starts hidden. Once used, keep its current visibility
        // briefly after recovery; do not flash it at spawn or when toggled on.
        if (Now-FullIdleSince<.8f) TargetOpacity=Opacity;
    }
    const float FadeTime=TargetOpacity>Opacity ? .12f : .22f;
    Opacity=FMath::Lerp(Opacity,TargetOpacity,1.f-FMath::Exp(-Elapsed/FadeTime));
    if (Opacity<.005f && TargetOpacity==0.f) Opacity=0.f;
    else if (Opacity>.995f && TargetOpacity==1.f) Opacity=1.f;
}

void ABDHUD::Label(const FString& Text, const FVector& Location, const FLinearColor& Color)
{
    FVector2D Screen;
    if (GetOwningPlayerController()->ProjectWorldLocationToScreen(Location, Screen))
    {
        float W,H;
        const float Scale = FMath::Clamp(Canvas->SizeY / 900.f, .6f, 1.f);
        GetTextSize(Text,W,H,GEngine->GetSmallFont(),Scale);
        DrawText(Text,Color,Screen.X-W*.5f,Screen.Y,GEngine->GetSmallFont(),Scale);
    }
}

void ABDHUD::DrawHUD()
{
    Super::DrawHUD();
    // The Alpha's separate Slate overlay owns menus and the minimal HUD.
    if (GetGameInstance<UBDAlphaSession>()) { DrawAlphaGuides(); return; }
    const auto* Mode = GetWorld()->GetAuthGameMode<ABDGameMode>();
    if (!Canvas || !Mode) return;
    const float S = FMath::Clamp(Canvas->SizeY / 800.f, .65f, 1.5f);
    const FLinearColor Ink(.91f,.95f,.94f);
    const FLinearColor Muted(.59f,.7f,.71f);
    const FLinearColor Cyan(.18f,.91f,.93f);
    const FLinearColor Panel(.025f,.06f,.075f,.94f);
    auto Text = [&](const FString& T,float X,float Y,float Scale,const FLinearColor& C)
    { DrawText(T,C,X*S,Y*S,GEngine->GetMediumFont(),Scale*S); };
    DrawRect(Panel,16*S,16*S,262*S,113*S);
    Text(TEXT("BLAST DELIVERY"),30,27,1.1f,Cyan);
    Text(TEXT("TUTORIAL  /  First delivery"),30,55,.68f,Muted);
    const int32 Seconds = FMath::FloorToInt(Mode->ElapsedSeconds);
    Text(FString::Printf(TEXT("BOMBS  %02d      TIME  %02d:%02d"),Mode->BombsUsed,Seconds/60,Seconds%60),30,88,.78f,Ink);

    const bool bWide = float(Canvas->SizeX)/Canvas->SizeY > 1.5f;
    if (bWide)
    {
        DrawRect(Panel,16*S,150*S,262*S,405*S);
        Text(TEXT("YOUR DELIVERY ROUTE"),30,165,.77f,Cyan);
        const bool Open = Mode->Gate && Mode->Gate->bOpen;
        Text(Open ? TEXT("Gate open! Return to the crate.") : TEXT("1  Cross the lower pit."),30,202,.70f,Ink);
        Text(Open ? TEXT("Blast it up, then right through") : TEXT("Face LEFT on the launch pad."),30,229,.67f,Ink);
        Text(Open ? TEXT("the upper passage to the goal.") : TEXT("Hold LMB until the bomb bursts."),30,252,.67f,Ink);
        Text(Open ? TEXT("Leave it fully inside and still.") : TEXT("2  Step on the plate on the right."),30,285,.67f,Ink);
        Text(Open ? TEXT("Only explosions move the crate.") : TEXT("The gate stays open until R."),30,308,.67f,Muted);
        Text(TEXT("CONTROLS"),30,353,.77f,Cyan);
        Text(TEXT("WASD   Move     Mouse   Aim"),30,386,.66f,Ink);
        Text(TEXT("Hold LMB   Charge / burn fuse"),30,413,.66f,Ink);
        Text(TEXT("Release LMB   Throw"),30,440,.66f,Ink);
        Text(TEXT("Tap LMB   Short toss"),30,467,.66f,Ink);
        Text(TEXT("R   Restart     Esc   Pause"),30,504,.66f,Muted);
        Text(TEXT("1 Timed   2 Impact   3 C4   C View"),30,532,.59f,Muted);
    }
    else
    {
        DrawRect(Panel,0,Canvas->SizeY-74*S,Canvas->SizeX,74*S);
        const float Y=Canvas->SizeY/S-66;
        Text(TEXT("WASD move | Mouse aim | Hold LMB: charge | Release: throw | R reset | Esc pause"),12,Y,.55f,Ink);
        Text(Mode->Gate && Mode->Gate->bOpen ? TEXT("Gate open: blast the crate through the upper passage into the green goal.")
            : TEXT("On the lower launch pad, face LEFT and hold LMB to jump. Then step on the right plate."),12,Y+30,.55f,Cyan);
    }
    Label(TEXT("DELIVER HERE"),FVector(665,-700,8),FLinearColor(.04f,.22f,.13f));
    Label(Mode->Gate && Mode->Gate->bOpen ? TEXT("OPEN") : TEXT("GATE"),FVector(-100,-735,140),Ink);
    Label(Mode->Gate && Mode->Gate->bOpen ? TEXT("ACTIVATED") : TEXT("STEP HERE"),FVector(300,-555,15),FLinearColor(.05f,.25f,.18f));
    Label(TEXT("FACE LEFT  <"),FVector(65,600,8),FLinearColor(.35f,.22f,.04f));
    Label(TEXT("HOLD LMB"),FVector(65,735,8),FLinearColor(.35f,.22f,.04f));
    Label(TEXT("PIT"),FVector(400,675,10),Muted);
    if (IsValid(Mode->ActiveBomb) && Mode->ActiveBomb->HasTimedFuse())
    {
        const float Remaining = Mode->ActiveBomb->GetRemainingFuse();
        const float Width = 235*S;
        DrawRect(Panel,16*S,Canvas->SizeY-76*S,262*S,60*S);
        DrawText(FString::Printf(TEXT("FUSE  %.1fs%s"),Remaining,Mode->ActiveBomb->IsHeld()?TEXT("  /  holding"):TEXT("")),
            Ink,30*S,Canvas->SizeY-67*S,GEngine->GetMediumFont(),.7f*S);
        DrawRect(FLinearColor(.2f,.25f,.26f),30*S,Canvas->SizeY-35*S,Width,6*S);
        DrawRect(FLinearColor(1.f,.49f,.07f),30*S,Canvas->SizeY-35*S,Width*FMath::Clamp(Remaining/Mode->FuseSeconds,0.f,1.f),6*S);
    }
    if (UGameplayStatics::IsGamePaused(this) || Mode->bCompleted)
    {
        DrawRect(FLinearColor(0,0,0,.5f),0,0,Canvas->SizeX,Canvas->SizeY);
        const float X=Canvas->SizeX*.5f-240*S, Y=Canvas->SizeY*.5f-80*S;
        DrawRect(Panel,X,Y,480*S,160*S);
        DrawText(Mode->bCompleted?TEXT("DELIVERY COMPLETE!"):TEXT("PAUSED"),Cyan,X+28*S,Y+25*S,GEngine->GetMediumFont(),1.4f*S);
        DrawText(Mode->bCompleted?FString::Printf(TEXT("%d bombs  /  %02d:%02d   -   Press R to replay"),Mode->BombsUsed,Seconds/60,Seconds%60)
            :TEXT("Esc to resume    /    R to restart"),Ink,X+28*S,Y+90*S,GEngine->GetMediumFont(),.8f*S);
    }
}

void ABDHUD::WorldLine(const FVector& A, const FVector& B, const FLinearColor& Color, float Width)
{
    FVector2D Start,End;
    auto* PC=GetOwningPlayerController();
    if (PC && PC->ProjectWorldLocationToScreen(A,Start,true) && PC->ProjectWorldLocationToScreen(B,End,true))
        DrawLine(Start.X,Start.Y,End.X,End.Y,Color,Width);
}
void ABDHUD::DrawAlphaGuides()
{
    const auto* Session=GetGameInstance<UBDAlphaSession>();
    const auto* Mode=GetWorld()->GetAuthGameMode<ABDGameMode>();
    auto* PC=Cast<ABDPlayerController>(GetOwningPlayerController());
    if (!Canvas || !Session || !Mode || !PC
        || !Session->IsHUDVisible() || Session->GetScreen()!=EBDAlphaScreen::Playing) return;
    const float Width=FMath::Max(1.f,4.5f*Canvas->SizeX/FMath::Max(1.f,PC->GetViewWidth()));
    for (TActorIterator<ABDCharacter> PlayerIt(GetWorld());PlayerIt;++PlayerIt)
    {
    const auto* Player=*PlayerIt;
    if (Player->IsRecovering() || Player->IsHidden()) continue;
    DrawEnergy(Player);
    FVector P=Player->GetActorLocation(); P.Z=6.f;
    const FVector Forward=Player->GetActorForwardVector().GetSafeNormal2D();
    const FVector Side=FVector::CrossProduct(FVector::UpVector,Forward);
    const FVector End=P+Forward*200.f;
    const FLinearColor Mint(.37f,.95f,.85f,.65f);
    if (Mode->SupportsAlphaGuides())
    {
        WorldLine(P+Forward*60.f,End,Mint,Width);
        WorldLine(End,End-Forward*32.f+Side*18.f,Mint,Width);
        WorldLine(End,End-Forward*32.f-Side*18.f,Mint,Width);
    }

    const ABDBomb* Held=Mode->GetBombForPlayer(Player);
    if (Held && Held->GetHolder()!=Player) Held=nullptr;
    if (Held) DrawThrowGuide(Player,Held,Width);
    }
    // The tutorial keeps its own existing fuse indicator.
    if (!Mode->SupportsAlphaGuides()) return;
    for (TActorIterator<ABDBomb> It(GetWorld());It;++It)
    {
        if (!It->HasTimedFuse()) continue;
        const float Fraction=FMath::Clamp(It->GetRemainingFuse()/FMath::Max(.01f,It->GetProfile().FuseSeconds),0.f,1.f);
        const float Size=It->GetWorldRadius()/FMath::Max(1.f,It->GetProfile().BombRadius*100.f);
        const FVector Center=It->GetActorLocation()+FVector(0,0,63.f*Size);
        FVector Previous=Center+FVector(55.f*Size,0,0);
        for (int32 I=1;I<=40;++I)
        {
            const float Angle=2.f*PI*Fraction*I/40.f;
            const FVector Point=Center+FVector(FMath::Cos(Angle),FMath::Sin(Angle),0)*55.f*Size;
            WorldLine(Previous,Point,FLinearColor(1.f,.61f,.17f),Width);
            Previous=Point;
        }
    }
}

void ABDHUD::DrawEnergy(const ABDCharacter* Player)
{
    const auto* Session=GetGameInstance<UBDAlphaSession>();
    auto* PC=Cast<ABDPlayerController>(GetOwningPlayerController());
    if (!Canvas || !Session || !PC || !Player || Player->IsRecovering()) return;
    const bool bOwner=PC->GetPawn()==Player;
    // Jungle NPCs also derive from BDCharacter; only couriers have energy displays.
    if (!bOwner && Player->GetLocalPlayerSeat()<=0) return;
    const bool bBar=Session->GetFeature(TEXT("energyBar"));
    const bool bArc=Session->GetFeature(TEXT("energyArc"));
    if (!bBar && !bArc) return;

    const float Fraction=FMath::Clamp(Player->GetEnergyFraction(),0.f,1.f);
    const float Now=GetWorld()->GetTimeSeconds();
    FBDEnergyDisplayState& Display=EnergyDisplay.FindOrAdd(TWeakObjectPtr<const ABDCharacter>(Player));
    Display.Update(Fraction,Player->IsEnergyActionActive(),Now);
    const float Opacity=Display.Opacity;
    const float VisibleFraction=Display.Fraction;
    if (Opacity<=0.f) return;
    const float Scale=FMath::Clamp(FMath::Min(Canvas->SizeX/1280.f,Canvas->SizeY/800.f),.6f,1.5f);
    const FLinearColor Mint(.16f,.9f,.68f,.72f*Opacity);
    const FLinearColor Track(.03f,.10f,.12f,.34f*Opacity);

    if (bBar)
    {
        // Screen-space, with a stable row per local courier; it never follows the head.
        const float Width=280.f*Scale, Height=7.f*Scale;
        const float X=Canvas->SizeX*.5f-Width*.5f;
        const float Y=Canvas->SizeY*.89f-Player->GetLocalPlayerSeat()*16.f*Scale;
        DrawRect(Track,X,Y,Width,Height);
        if (VisibleFraction>0.f) DrawRect(Mint,X,Y,Width*VisibleFraction,Height);
    }
    if (!bArc) return;

    const float HalfHeight=Player->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    FVector2D Center=FVector2D::ZeroVector,Top=FVector2D::ZeroVector,Bottom=FVector2D::ZeroVector;
    const bool bProjected=PC->ProjectWorldLocationToScreen(Player->GetActorLocation(),Center,true)
        && PC->ProjectWorldLocationToScreen(Player->GetActorLocation()+FVector(0,0,HalfHeight),Top,true)
        && PC->ProjectWorldLocationToScreen(Player->GetActorLocation()-FVector(0,0,HalfHeight),Bottom,true);
    const bool bOnScreen=bProjected && Center.X>20*Scale && Center.X<Canvas->SizeX-20*Scale
        && Center.Y>20*Scale && Center.Y<Canvas->SizeY-20*Scale;
    const bool bCameraFallback=bOwner && (PC->GetCameraViewIndex()==2 || !bOnScreen);
    if (!bOnScreen && !bCameraFallback) return;
    float Radius=FMath::Clamp(FMath::Abs(Bottom.Y-Top.Y)*.6f+10.f*Scale,32.f*Scale,82.f*Scale);
    if (bCameraFallback)
    {
        Center=FVector2D(Canvas->SizeX*.5f,Canvas->SizeY*.78f);
        Radius=48.f*Scale;
    }
    Center.X=FMath::Clamp(Center.X,Radius+6.f*Scale,Canvas->SizeX-Radius-6.f*Scale);
    Center.Y=FMath::Clamp(Center.Y,8.f*Scale,Canvas->SizeY-Radius-8.f*Scale);
    auto Arc=[&](float Part,const FLinearColor& Color,float Thickness)
    {
        if (Part<=0.f) return;
        constexpr int32 Segments=48;
        FVector2D Previous=Center+FVector2D(-Radius,0);
        for (int32 I=1;I<=Segments;++I)
        {
            const float Angle=PI-PI*Part*I/Segments;
            const FVector2D Next=Center+FVector2D(FMath::Cos(Angle),FMath::Sin(Angle))*Radius;
            DrawLine(Previous.X,Previous.Y,Next.X,Next.Y,Color,Thickness);
            Previous=Next;
        }
    };
    Arc(1.f,Track,7.f*Scale);
    Arc(VisibleFraction,Mint,5.f*Scale);
}

void ABDHUD::DrawThrowGuide(const ABDCharacter* Player,const ABDBomb* Bomb,float Width)
{
    const auto* Session=GetGameInstance<UBDAlphaSession>();
    if (!Session) return;
    // Display options are live even when this bomb keeps its ignition profile.
    const bool Trajectory=Session->GetFeature(TEXT("trajectory"));
    const bool Landing=Session->GetFeature(TEXT("landingPoint"));
    const bool Blast=Session->GetFeature(TEXT("blastPreview")) && !Bomb->IsBanana();
    if (!Trajectory && !Landing && !Blast) return;
    const FBDThrowPreview Preview=BDThrowPreview::Calculate(Bomb,Player);
    if (Trajectory)
        for (int32 I=1;I<Preview.Points.Num();++I)
            if ((I/4)%2==0) WorldLine(Preview.Points[I-1],Preview.Points[I],FLinearColor(1.f,.78f,.40f,.85f),Width*1.3f);
    auto Ring=[&](const FVector& Center,const FVector& Normal,float Radius,const FLinearColor& Color,bool Dashed)
    {
        FVector U,V;
        Normal.FindBestAxisVectors(U,V);
        for (int32 I=0;I<64;++I)
        {
            if (Dashed && (I/2)%2) continue;
            const float A=2.f*PI*I/64.f, B=2.f*PI*(I+1)/64.f;
            WorldLine(Center+(U*FMath::Cos(A)+V*FMath::Sin(A))*Radius,
                Center+(U*FMath::Cos(B)+V*FMath::Sin(B))*Radius,Color,Width*1.25f);
        }
    };
    if (Landing && Preview.bHit)
        Ring(Preview.ContactPoint+Preview.ContactNormal*3.f,Preview.ContactNormal,
            FMath::Max(18.f,Bomb->GetWorldRadius()*.75f),FLinearColor(.18f,1.f,.77f,.95f),false);
    if (Blast && (Preview.bHit || Preview.bFuseExpired))
        Ring(Preview.ContactPoint+FVector(0,0,5),FVector::UpVector,
            Bomb->GetExplosionProfile().BlastRadius*100.f,FLinearColor(1.f,.55f,.16f,.6f),true);
}
