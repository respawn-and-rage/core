#include "Misc/AutomationTest.h"
#include "ERResolutionPolicy.h"
#include "ERViewMotion.h"
#include "ERCharacter.h"
#include "ERWounds.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERResolutionTest,"EclipseRecoil.Player.ResolutionHysteresis",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERResolutionTest::RunTest(const FString&)
{
    for(float Dt:{1.f/30,1.f/60,1.f/144})
    {
        FERResolutionPolicy P;
        float SecondsSinceChange=1.f;
        bool ChangesAreSpaced=true;
        auto Update=[&](float Ms)
        {
            const float Before=P.Fraction;
            SecondsSinceChange+=Dt;
            P.Update(Dt,Ms);
            if(P.Fraction!=Before)
            {
                ChangesAreSpaced &= SecondsSinceChange>=.130f;
                SecondsSinceChange=0;
            }
        };
        auto Run=[&](float Seconds,float Ms){for(int32 I=0;I<FMath::RoundToInt(Seconds/Dt);++I)Update(Ms);};
        Run(15,1000.f/59);TestEqual(TEXT("59 FPS stays at full quality"),P.Fraction,1.f);
        Run(1,30);Run(3,1000.f/60);TestEqual(TEXT("Brief dip does not trigger adjustment"),P.Fraction,1.f);
        Run(2,25);TestEqual(TEXT("Sustained load waits three seconds"),P.Fraction,1.f);
        Run(2,25);TestTrue(TEXT("Sustained overload starts bounded adaptation"),P.Fraction<1 && P.Fraction>.8f);
        for(int32 I=0;I<int32(20/Dt);++I)Update(25*P.Fraction*P.Fraction);
        TestTrue(TEXT("Quality converges then holds"),P.Direction==0 && P.Fraction>.75f && P.Fraction<.87f);
        const float Held=P.Fraction;P.HoldSeconds=4;
        Run(3.5,10);TestEqual(TEXT("Cooldown freezes quality even with spare GPU budget"),P.Fraction,Held);
        Run(2,10);TestEqual(TEXT("Recovery waits after cooldown"),P.Fraction,Held);
        Run(3,10);TestTrue(TEXT("Sustained headroom restores quality gradually"),P.Fraction>Held && P.Fraction<=1);
        P.Reset();
        Run(2,27);
        TestEqual(TEXT("Startup still rejects a short overload"),P.Fraction,1.f);
        for(int32 I=0;I<FMath::RoundToInt(5.f/Dt);++I)Update(10.f + 17.f*P.Fraction*P.Fraction);
        TestTrue(TEXT("GPU-heavy startup reaches budget without losing excess resolution"),
            P.Fraction>.55f && P.Fraction<.65f && P.FilteredMs<17.2f);
        const float Settled=P.Fraction;
        Update(0);Update(500);
        TestEqual(TEXT("Missing and outlier samples do not move the scale"),P.Fraction,Settled);
        TestTrue(TEXT("Automatic scale changes are at least 130 ms apart"),ChangesAreSpaced);
        FERResolutionPolicy Competitive;
        const auto Run90=[&](float Seconds,float Ms)
        {
            for(int32 I=0;I<FMath::RoundToInt(Seconds/Dt);++I)
                Competitive.Update(Dt,Ms,.4f,1.f,90.f);
        };
        Run90(6,1000.f/85);
        TestEqual(TEXT("Competitive tolerates 85 FPS"),Competitive.Fraction,1.f);
        Run90(2,1000.f/75);
        TestEqual(TEXT("Competitive rejects short overloads"),Competitive.Fraction,1.f);
        Run90(3,1000.f/75);
        TestTrue(TEXT("Competitive adapts when a 60 FPS target would hold"),Competitive.Fraction<1.f);
        Competitive.Reset();
        for(int32 I=0;I<FMath::RoundToInt(15.f/Dt);++I)
            Competitive.Update(Dt,20.f*Competitive.Fraction*Competitive.Fraction,.4f,1.f,90.f);
        TestTrue(TEXT("Competitive reaches the 90 FPS GPU budget"),
            Competitive.Fraction>.68f && Competitive.Fraction<.78f && Competitive.Direction==0);
        Run90(10,8.f);
        TestTrue(TEXT("Competitive recovers with sustained headroom"),Competitive.Fraction>.85f);
        Run90(12,25);
        TestEqual(TEXT("Competitive can reach its primary floor"),Competitive.Fraction,.4f);
        TestEqual(TEXT("Competitive keeps full history under sustained load"),Competitive.OutputScale,1.f);
        {
            FERResolutionPolicy Output;
            constexpr float Reduced=900.f/1080.f;
            const auto Sustain=[&](float Seconds,float Ms)
            {
                for(int32 I=0;I<FMath::RoundToInt(Seconds/Dt);++I)
                    Output.Update(Dt,Ms,.4f,1.f,60.f,Reduced);
            };
            Output.Fraction=.4f;
            Sustain(2,25);
            TestEqual(TEXT("Short overload keeps the full history"),Output.OutputScale,1.f);
            Sustain(2,25);
            TestEqual(TEXT("Sustained overload trims history"),Output.OutputScale,Reduced);
            Sustain(8,25);
            // Scaling down and back can round by one float ULP.
            constexpr float ScaleTolerance=1.e-7f;
            TestEqual(TEXT("History reduction preserves internal pixels"),Output.Fraction*Output.OutputScale,.4f,ScaleTolerance);
            Sustain(2,5);
            TestEqual(TEXT("Short headroom cannot toggle history"),Output.OutputScale,Reduced);
            FERResolutionPolicy Resized=Output;
            Resized.Update(Dt,5,.4f,1.f,60.f);
            TestEqual(TEXT("A smaller viewport restores normal history"),Resized.OutputScale,1.f);
            TestEqual(TEXT("Resize restores the original primary fraction"),Resized.Fraction,.4f,ScaleTolerance);
            FERResolutionPolicy Switched=Output;
            Switched.Update(Dt,25,.4f,1.f,90.f);
            TestEqual(TEXT("Switching from reduced Balanced to Competitive restores full history"),Switched.OutputScale,1.f);
            TestEqual(TEXT("Switching preserves internal pixels"),Switched.Fraction,.4f,ScaleTolerance);
            Sustain(18,5);
            TestEqual(TEXT("Sustained headroom restores full history"),Output.OutputScale,1.f);
            Output.Reset();
            TestEqual(TEXT("Reset restores default history"),Output.OutputPendingSeconds,0.f);
        }
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERViewMotionTest,"EclipseRecoil.Player.ViewMotion",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERViewMotionTest::RunTest(const FString&)
{
    for (float Speed : {150.f, 388.89f, 694.44f})
    {
        float Phase = 0;
        FVector Expected = FVector::ZeroVector;
        ERViewMotion::AdvanceStep(Phase, Expected, .5f, Speed, false);
        for (int32 FPS : {30, 60, 90, 144})
        {
            float StepPhase = 0;
            FVector Offset = FVector::ZeroVector;
            for (int32 Frame = 0; Frame < FPS / 2; ++Frame)
                ERViewMotion::AdvanceStep(StepPhase, Offset, 1.f/FPS, Speed, false);
            TestTrue(TEXT("Equal ground travel gives the same camera offset"),Offset.Equals(Expected,.0001));
            ERViewMotion::AdvanceStep(StepPhase, Offset, 1.f, 0, false);
            TestTrue(TEXT("Rest resets the step cycle"),Offset.IsZero() && StepPhase==0);
        }
    }
    for (float Speed : {14.f, 18.f, 22.f, 44.f})
    {
        const float At60=ERViewMotion::Retention(Speed,1.f/60);
        TestTrue(TEXT("Response matches the reference at 60 Hz"),FMath::IsNearlyEqual(At60,1.f-Speed/60,.00001f));
        const float Split=ERViewMotion::Retention(Speed,.006f)*ERViewMotion::Retention(Speed,1.f/30-.006f);
        TestTrue(TEXT("Uneven frames preserve decay without snapping"), Split>0 && FMath::IsNearlyEqual(Split,At60*At60,.00001f));
    }
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERFallTest,"EclipseRecoil.Player.FallDamage",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERFallTest::RunTest(const FString&)
{
    const float Gravity=1764;
    auto Damage=[&](float Height, float Depth = 0)
    {return AERCharacter::FallDamage(FMath::Sqrt(2*Gravity*Height),Gravity,Depth);};
    TestEqual(TEXT("Normal jump is harmless"),Damage(60),0.f);
    TestTrue(TEXT("Three meters remains safe"),Damage(300)<.001f);
    TestTrue(TEXT("Six meter fall costs 37.5 HP"),FMath::IsNearlyEqual(Damage(600),37.5f,.001f));
    TestTrue(TEXT("Eleven meters is lethal"),FMath::IsNearlyEqual(Damage(1100),100.f,.001f));
    TestTrue(TEXT("Shallow water reduces fall damage"), FMath::IsNearlyEqual(Damage(600,20),27.5f,.001f));
    TestEqual(TEXT("A deep pool absorbs a six metre fall"), Damage(600,210),0.f);
    TestTrue(TEXT("Deep water softens an eleven metre fall"), Damage(1100,210)<.001f);
    TestTrue(TEXT("A very high fall is still lethal in deep water"), FMath::IsNearlyEqual(Damage(2100,210),100.f,.001f));
    TestEqual(TEXT("Upward velocity never damages"),AERCharacter::FallDamage(-2000,Gravity),0.f);
    TestEqual(TEXT("Invalid gravity never damages"),AERCharacter::FallDamage(2000,0),0.f);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERWoundOrientationTest,"EclipseRecoil.Player.WoundDecalOrientation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FERWoundOrientationTest::RunTest(const FString&)
{
    TestEqual(TEXT("wound1 keeps authored orientation"),UERWounds::RollForVariant(0),0.f);
    TestEqual(TEXT("last attachment wound2 rotates 180 degrees"),UERWounds::RollForVariant(1),180.f);
    TestEqual(TEXT("wound3 keeps authored orientation"),UERWounds::RollForVariant(2),0.f);
    TestEqual(TEXT("wound4 keeps authored orientation"),UERWounds::RollForVariant(3),0.f);
    return true;
}
#endif
