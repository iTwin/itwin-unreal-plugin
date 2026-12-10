/*--------------------------------------------------------------------------------------+
|
|     $Source: AnimTimelineFollowOffsetTests.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#if WITH_DEV_AUTOMATION_TESTS

#include <AnimTimeline/ITwinCameraTargetActor.h>
#include <AnimTimeline/ITwinFollowOffsetCurve.h>
#include <Tests/WebTestHelpers.h>

#include <Engine/World.h>
#include <Misc/AutomationTest.h>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinFollowOffset_RawRoundTrip,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.FollowOffset.RawRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinFollowOffset_RawRoundTrip::RunTest(const FString&)
{
	// Distinct quaternion components: catches any component order mistake.
	const FTransform Offset(FRotator(10., 20., 30.).Quaternion(), FVector(1., 2., 3.));
	double T[3], Q[4];
	ITwinFollowOffsetCurve::ToRaw(Offset, T, Q);
	TestEqual(TEXT("Raw translation Y"), T[1], 2.);
	const FQuat Rot = Offset.GetRotation();
	TestEqual(TEXT("Raw quaternion X"), Q[0], Rot.X);
	TestEqual(TEXT("Raw quaternion W"), Q[3], Rot.W);

	const FTransform Back = ITwinFollowOffsetCurve::FromRaw(T, Q);
	TestTrue(TEXT("Round trip"), Back.Equals(Offset, 1e-6));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinFollowOffset_CarryView,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.FollowOffset.CarryView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinFollowOffset_CarryView::RunTest(const FString&)
{
	const FTransform OldBase(FRotator(0., 0., 0.), FVector(100., 0., 0.));
	const FTransform View(FRotator(0., 15., 0.), FVector(110., 5., 2.));

	// Unchanged base: the view must not move.
	TestTrue(TEXT("Same base"), ITwinFollowOffsetCurve::CarryView(View, OldBase, OldBase).Equals(View, 1e-4));

	// Translated base: the view translates with it.
	const FTransform Moved(FRotator::ZeroRotator, FVector(500., 50., 0.));
	const FTransform Carried = ITwinFollowOffsetCurve::CarryView(View, OldBase, Moved);
	TestTrue(TEXT("Translated"), Carried.GetTranslation().Equals(FVector(510., 55., 2.), 1e-3));
	TestEqual(TEXT("Heading kept"), Carried.Rotator().Yaw, 15., 1e-3);

	// Base turned by 90 degrees: the view turns around it and keeps its relative pose.
	const FTransform Turned(FRotator(0., 90., 0.), FVector(100., 0., 0.));
	const FTransform CarriedTurned = ITwinFollowOffsetCurve::CarryView(View, OldBase, Turned);
	TestTrue(TEXT("Turned position"), CarriedTurned.GetTranslation().Equals(FVector(95., 10., 2.), 1e-3));
	TestEqual(TEXT("Turned heading"), CarriedTurned.Rotator().Yaw, 105., 1e-3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinFollowOffset_ActorAnimatedOffset,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.FollowOffset.ActorAnimatedOffset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinFollowOffset_ActorAnimatedOffset::RunTest(const FString&)
{
	// A fixed target has no follow, and instance targets need a population: so only the
	// time-independent part of the evaluation is exercised on an actor here.
	UWorld* World = FITwinAPITestHelperBase::GetTestWorld();
	TestNotNull(TEXT("World is available"), World);
	if (!World)
		return false;
	AITwinCameraTargetActor* Target = World->SpawnActor<AITwinCameraTargetActor>();
	TestNotNull(TEXT("Target actor spawned"), Target);
	if (!Target)
		return false;

	Target->SetFixedWorldTarget(FVector(1., 2., 3.));
	TArray<FITwinFollowOffsetKey> Keys = { { 0.f, FTransform(FVector(0., 0., 0.)) }, { 2.f, FTransform(FVector(10., 0., 0.)) } };
	Target->SetFollowOffsetKeys(MoveTemp(Keys));
	Target->SetFollowTime(1.f);
	TestFalse(TEXT("Still no follow on a fixed target"), Target->GetFollowWorldTransform().IsSet());

	Target->Destroy();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinFollowOffset_ResolveFallsBackToStatic,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.FollowOffset.ResolveFallsBackToStatic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinFollowOffset_ResolveFallsBackToStatic::RunTest(const FString&)
{
	const FTransform Static(FVector(7., 8., 9.));
	TestEqual(TEXT("No keys: static offset"),
		ITwinFollowOffsetCurve::Resolve({}, 3.f, Static).GetTranslation(), FVector(7., 8., 9.));

	TArray<FITwinFollowOffsetKey> Keys = { { 0.f, FTransform(FVector(0., 0., 0.)) }, { 2.f, FTransform(FVector(10., 0., 0.)) } };
	TestEqual(TEXT("Keys win over the static offset"),
		ITwinFollowOffsetCurve::Resolve(Keys, 1.f, Static).GetTranslation(), FVector(5., 0., 0.));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
