#include "ERMouseResponse.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FERMouseResponseTest, "FDM.Input.MouseResponse",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FERMouseResponseTest::RunTest(const FString& Parameters)
{
    const FVector2D Delta(5.76, -2.88);
    TestTrue(TEXT("Midpoint preserves the authored sensitivity"),
        ERMouseResponse::Apply(Delta, .5f, 1.f).Equals(FVector2D(5.12, -2.56), .00001));
    TestTrue(TEXT("Slider minimum is one quarter of midpoint"),
        ERMouseResponse::Apply(Delta, 0.f, 1.f).Equals(FVector2D(1.28, -.64), .00001));
    TestTrue(TEXT("Slider maximum is four times midpoint"),
        ERMouseResponse::Apply(Delta, 1.f, 1.f).Equals(FVector2D(20.48, -10.24), .00001));
    for (float Sensitivity : {0.f, .36f, .5f, 1.f})
    {
        const FVector2D FullTurn = ERMouseResponse::Apply(Delta, Sensitivity, 1.f);
        for (float Zoom : {.25f, .7f, 1.f})
        {
            FVector2D Total = FVector2D::ZeroVector;
            for (double Part : {.01, .79, .05, .15})
                Total += ERMouseResponse::Apply(Delta * Part, Sensitivity, Zoom);
            TestTrue(TEXT("Uneven input steps preserve distance and zoom on both axes"),
                Total.Equals(FullTurn * Zoom, .00001));
            TestTrue(TEXT("Reversing the motion returns to the origin"),
                (Total + ERMouseResponse::Apply(-Delta, Sensitivity, Zoom)).IsNearlyZero(.00001));
        }
    }
    return true;
}
#endif
