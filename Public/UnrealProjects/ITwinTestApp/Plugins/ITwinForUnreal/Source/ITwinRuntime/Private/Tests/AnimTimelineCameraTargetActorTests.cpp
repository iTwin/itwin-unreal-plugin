/*--------------------------------------------------------------------------------------+
|
|     $Source: AnimTimelineCameraTargetActorTests.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#if WITH_DEV_AUTOMATION_TESTS

#include <AnimTimeline/ITwinCameraTargetActor.h>
#include <Tests/WebTestHelpers.h>

#include <Engine/World.h>
#include <Misc/AutomationTest.h>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinCameraTargetActor_FixedWorldTargetIsValid,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.CameraTargetActor.FixedWorldTargetIsValid",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinCameraTargetActor_FixedWorldTargetIsValid::RunTest(const FString&)
{
	UWorld* World = FITwinAPITestHelperBase::GetTestWorld();
	TestNotNull(TEXT("World is available"), World);
	if (!World)
		return false;

	AITwinCameraTargetActor* Target = World->SpawnActor<AITwinCameraTargetActor>();
	TestNotNull(TEXT("Target actor spawned"), Target);
	if (!Target)
		return false;

	const FVector FixedPos(123.0, 456.0, 789.0);
	Target->SetFixedWorldTarget(FixedPos);

	TestTrue(TEXT("Fixed world target must be valid"), Target->IsTargetValid());
	TestTrue(TEXT("Target mode must be fixed world"), Target->IsFixedWorldTarget());
	TestEqual(TEXT("Actor location must match fixed position"), Target->GetActorLocation(), FixedPos);

	Target->Destroy();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinCameraTargetActor_FixedWorldTargetDisablesFollowOffset,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.CameraTargetActor.FixedWorldTargetDisablesFollow",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinCameraTargetActor_FixedWorldTargetDisablesFollowOffset::RunTest(const FString&)
{
	UWorld* World = FITwinAPITestHelperBase::GetTestWorld();
	TestNotNull(TEXT("World is available"), World);
	if (!World)
		return false;

	AITwinCameraTargetActor* Target = World->SpawnActor<AITwinCameraTargetActor>();
	TestNotNull(TEXT("Target actor spawned"), Target);
	if (!Target)
		return false;

	Target->SetFixedWorldTarget(FVector(10.0, 20.0, 30.0));
	Target->SetFollowOffset(FTransform(FRotator::ZeroRotator, FVector(1.0, 2.0, 3.0)),
		AITwinCameraTargetActor::EFollowSpace::FullRelative);

	const TOptional<FTransform> FollowWorld = Target->GetFollowWorldTransform();
	TestFalse(TEXT("Follow transform must be unavailable for fixed targets"), FollowWorld.IsSet());

	const FTransform Offset = Target->MakeFollowOffsetFromWorld(
		FTransform(FRotator::ZeroRotator, FVector(5.0, 6.0, 7.0)),
		AITwinCameraTargetActor::EFollowSpace::FullRelative);
	TestEqual(TEXT("Follow offset should fallback to identity on fixed targets"), Offset, FTransform::Identity);

	Target->Destroy();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
