/*--------------------------------------------------------------------------------------+
|
|     $Source: AnimTimelineFollowOffsetCurveTests.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#if WITH_DEV_AUTOMATION_TESTS

#include <AnimTimeline/ITwinFollowOffsetCurve.h>

#include <Misc/AutomationTest.h>

namespace
{
	FITwinFollowOffsetKey MakeKey(float Time, FVector const& Pos, double YawDegrees = 0.)
	{
		return { Time, FTransform(FRotator(0., YawDegrees, 0.), Pos) };
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinFollowOffsetCurve_HoldAndEmpty,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.FollowOffsetCurve.HoldAndEmpty",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinFollowOffsetCurve_HoldAndEmpty::RunTest(const FString&)
{
	TestFalse(TEXT("No key: unset"), ITwinFollowOffsetCurve::Evaluate({}, 1.f).IsSet());

	TArray<FITwinFollowOffsetKey> Keys = { MakeKey(2.f, FVector(10, 0, 0)), MakeKey(4.f, FVector(30, 0, 0)) };
	TestEqual(TEXT("Held before the first key"),
		ITwinFollowOffsetCurve::Evaluate(Keys, 0.f)->GetTranslation(), FVector(10, 0, 0));
	TestEqual(TEXT("Held after the last key"),
		ITwinFollowOffsetCurve::Evaluate(Keys, 9.f)->GetTranslation(), FVector(30, 0, 0));
	TestEqual(TEXT("Exact key"),
		ITwinFollowOffsetCurve::Evaluate(Keys, 4.f)->GetTranslation(), FVector(30, 0, 0));

	// A single key is held everywhere.
	TArray<FITwinFollowOffsetKey> Single = { MakeKey(3.f, FVector(5, 6, 7)) };
	TestEqual(TEXT("Single key"),
		ITwinFollowOffsetCurve::Evaluate(Single, 100.f)->GetTranslation(), FVector(5, 6, 7));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinFollowOffsetCurve_Interpolation,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.FollowOffsetCurve.Interpolation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinFollowOffsetCurve_Interpolation::RunTest(const FString&)
{
	TArray<FITwinFollowOffsetKey> Keys = {
		MakeKey(0.f, FVector(0, 0, 0), 0.), MakeKey(2.f, FVector(100, 200, 0), 90.), MakeKey(6.f, FVector(100, 200, 40), 90.) };

	auto Mid = ITwinFollowOffsetCurve::Evaluate(Keys, 1.f);
	TestTrue(TEXT("Evaluated"), Mid.IsSet());
	TestTrue(TEXT("Translation halfway"), Mid->GetTranslation().Equals(FVector(50, 100, 0), 0.01));
	TestEqual(TEXT("Yaw halfway"), Mid->Rotator().Yaw, 45., 0.01);

	// Uses the right segment when there are more than two keys.
	auto Late = ITwinFollowOffsetCurve::Evaluate(Keys, 5.f);
	TestTrue(TEXT("Second segment"), Late->GetTranslation().Equals(FVector(100, 200, 30), 0.01));

	// Rotation takes the shortest path.
	TArray<FITwinFollowOffsetKey> Wrap = { MakeKey(0.f, FVector::ZeroVector, 170.), MakeKey(1.f, FVector::ZeroVector, -170.) };
	TestEqual(TEXT("Shortest rotation path"), FMath::Abs(ITwinFollowOffsetCurve::Evaluate(Wrap, 0.5f)->Rotator().Yaw), 180., 0.01);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinFollowOffsetCurve_LocationOnly,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.FollowOffsetCurve.LocationOnly",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinFollowOffsetCurve_LocationOnly::RunTest(const FString&)
{
	const FTransform Offset(FRotator(0., 90., 0.), FVector(1, 2, 3));
	const FTransform Loc = ITwinFollowOffsetCurve::ApplyLocationOnly(Offset, true);
	TestEqual(TEXT("Translation kept"), Loc.GetTranslation(), FVector(1, 2, 3));
	TestTrue(TEXT("Rotation ignored"), Loc.GetRotation().Equals(FQuat::Identity));
	TestTrue(TEXT("Full relative untouched"),
		ITwinFollowOffsetCurve::ApplyLocationOnly(Offset, false).Equals(Offset));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
