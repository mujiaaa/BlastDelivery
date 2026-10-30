#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "../BDHUD.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBDEnergyPresentationTest,
    "BlastDelivery.EnergyPresentation.SmoothLifecycle",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBDEnergyPresentationTest::RunTest(const FString& Parameters)
{
    FBDEnergyDisplayState Display;
    float Time=0.f;
    auto Advance=[&](float Seconds,float Fraction,bool Active)
    {
        const int32 Frames=FMath::Max(1,FMath::CeilToInt(Seconds/.02f));
        for (int32 I=0;I<Frames;++I)
        {
            Time+=Seconds/Frames;
            Display.Update(Fraction,Active,Time);
        }
    };
    Display.Update(1.f,false,Time);
    Advance(2.f,1.f,false);
    TestEqual(TEXT("A full unused energy display never flashes at spawn"),Display.Opacity,0.f);
    Advance(.02f,1.f,true);
    TestTrue(TEXT("Starting energy use gently fades in instead of snapping"),Display.Opacity>0.f && Display.Opacity<.5f);
    Advance(.4f,.8f,true);
    TestTrue(TEXT("The display becomes readable during continuous use"),Display.Opacity>.9f);
    const float BeforeDrop=Display.Fraction;
    Advance(.02f,.35f,true);
    TestTrue(TEXT("Gauge length eases toward the actual energy"),Display.Fraction<BeforeDrop && Display.Fraction>.35f);
    Advance(.6f,.35f,false);
    TestTrue(TEXT("A deficit keeps the display visible while waiting for recovery"),Display.Opacity>.99f);
    for (int32 I=1;I<=50;++I) Advance(.02f,FMath::Lerp(.35f,1.f,I/50.f),false);
    TestTrue(TEXT("Regeneration remains visible until full"),Display.Opacity>.99f);
    Advance(.5f,1.f,false);
    TestTrue(TEXT("Full idle retains the display briefly"),Display.Opacity>.99f);
    Advance(.5f,1.f,false);
    TestTrue(TEXT("After the hold, visibility fades rather than abruptly vanishing"),Display.Opacity>0.f && Display.Opacity<.9f);
    const float FadingOpacity=Display.Opacity;
    Advance(.02f,.7f,true);
    TestTrue(TEXT("New consumption reverses fade-out continuously"),Display.Opacity>FadingOpacity && Display.Opacity<.99f);
    Advance(2.5f,1.f,false);
    TestEqual(TEXT("Fully recovered and idle eventually becomes completely hidden"),Display.Opacity,0.f);
    return true;
}
#endif
