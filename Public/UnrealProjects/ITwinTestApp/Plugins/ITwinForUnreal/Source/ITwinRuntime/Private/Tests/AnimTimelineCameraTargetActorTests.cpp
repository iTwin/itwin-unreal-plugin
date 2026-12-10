/*--------------------------------------------------------------------------------------+
|
|     $Source: AnimTimelineCameraTargetActorTests.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#if WITH_DEV_AUTOMATION_TESTS

#include <AnimTimeline/ITwinCameraTargetActor.h>
#include <AnimTimeline/ITwinCameraTargetModifier.h>
#include <AnimTimeline/ITwinTimelineActor.h>
#include <Decoration/ITwinDecorationHelper.h>
#include <Population/ITwinPopulation.h>
#include <Tests/TestWorldHelpers.h>
#include <Tests/WebTestHelpers.h>

#include <CineCameraActor.h>
#include <Engine/World.h>
#include <Misc/AutomationTest.h>
#include <UObject/Package.h>

#include <Compil/BeforeNonUnrealIncludes.h>
#	include <SDK/Core/Visualization/RefID.h>
#include <Compil/AfterNonUnrealIncludes.h>

namespace ITwinTests
{
	//! Real (in-memory) population flagged as path-animated, with deterministic instances.
	struct FAnimatedPopulationFixture
	{
		AITwinDecorationHelper* Helper = nullptr;
		AITwinPopulation* Population = nullptr;

		bool Init(FScopedTestWorld const& World, TArray<FTransform> const& Transforms)
		{
			Helper = World.SpawnActorOfClass<AITwinDecorationHelper>();
			if (!Helper)
				return false;
			Helper->SetLoadedITwinId(TEXT("camera-target-test"));
			const auto Group = Helper->AddNewCustomInstancesGroup("camera-target-test");
			if (!Group.IsValid())
				return false;
			Population = Helper->GetOrCreatePopulation(TEXT("/Engine/BasicShapes/Cube.Cube"), Group);
			if (!Population)
				return false;
			Population->DispatchBeginPlay();
			Population->SetPartOfPathAnimation(true);
			for (FTransform const& Tm : Transforms)
			{
				AITwinPopulation::FInteractiveTransformationScope Placement(*Population);
				const int32 Index = Population->AddInstance(FTransform::Identity,
					AITwinPopulation::EAddInstanceContext::InteractivePlacement);
				Population->FinalizeAddedInstance(Index, &Tm);
			}
			return Population->GetNumberOfInstances() == Transforms.Num();
		}
	};
}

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinCameraTargetActor_InstanceTargetTracksAnimatedInstance,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.CameraTargetActor.InstanceTargetTracksAnimatedInstance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinCameraTargetActor_InstanceTargetTracksAnimatedInstance::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	ITwinTests::FAnimatedPopulationFixture Fixture;
	const FTransform Tm0(FRotator(0., 90., 0.), FVector(1000., 0., 0.));
	const FTransform Tm1(FRotator::ZeroRotator, FVector(0., 2000., 0.));
	if (!TestTrue(TEXT("Animated population created"), Fixture.Init(World, { Tm0, Tm1 })))
		return false;
	TestTrue(TEXT("Population is path-animated"), Fixture.Population->IsPartOfPathAnimation());

	AITwinCameraTargetActor* Target = World.SpawnActorOfClass<AITwinCameraTargetActor>();
	if (!TestNotNull(TEXT("Target actor spawned"), Target))
		return false;
	TestFalse(TEXT("No target yet"), Target->IsInstanceTarget());
	TestFalse(TEXT("No target yet: invalid"), Target->IsTargetValid());

	Target->SetTarget(*Fixture.Population, 1);
	TestTrue(TEXT("Instance target"), Target->IsInstanceTarget());
	TestFalse(TEXT("Not a fixed target"), Target->IsFixedWorldTarget());
	TestTrue(TEXT("Instance target valid"), Target->IsTargetValid());
	TestTrue(TEXT("Actor mirrors instance location"),
		Target->GetActorLocation().Equals(Tm1.GetLocation(), 0.01));

	// Animate the instance: the proxy must follow after a refresh.
	const FTransform Moved(FRotator::ZeroRotator, FVector(500., 600., 700.));
	Fixture.Population->SetInstanceTransformUEOnly(1, Moved);
	Target->RefreshFromInstance();
	TestTrue(TEXT("Actor follows animated instance"),
		Target->GetActorLocation().Equals(Moved.GetLocation(), 0.01));

	// Retarget to the other instance.
	Target->SetTarget(*Fixture.Population, 0);
	TestTrue(TEXT("Retargeted location"), Target->GetActorLocation().Equals(Tm0.GetLocation(), 0.01));

	// Switching to a fixed target leaves instance mode.
	Target->SetFixedWorldTarget(FVector(1., 2., 3.));
	TestFalse(TEXT("Fixed target is not an instance target"), Target->IsInstanceTarget());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinCameraTargetActor_InstanceTargetFollowTransform,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.CameraTargetActor.InstanceTargetFollowTransform",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinCameraTargetActor_InstanceTargetFollowTransform::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	ITwinTests::FAnimatedPopulationFixture Fixture;
	const FTransform InstTm(FRotator(0., 90., 0.), FVector(1000., 0., 0.));
	if (!TestTrue(TEXT("Animated population created"), Fixture.Init(World, { InstTm })))
		return false;
	AITwinCameraTargetActor* Target = World.SpawnActorOfClass<AITwinCameraTargetActor>();
	if (!TestNotNull(TEXT("Target actor spawned"), Target))
		return false;
	Target->SetTarget(*Fixture.Population, 0);

	TestFalse(TEXT("No follow transform without offset"), Target->GetFollowWorldTransform().IsSet());

	const FTransform Offset(FRotator::ZeroRotator, FVector(100., 0., 50.));
	Target->SetFollowOffset(Offset, AITwinCameraTargetActor::EFollowSpace::FullRelative);
	TOptional<FTransform> const Full = Target->GetFollowWorldTransform();
	if (!TestTrue(TEXT("Full relative follow available"), Full.IsSet()))
		return false;
	// Yaw 90: local +X maps to world +Y.
	TestTrue(TEXT("Full relative location"),
		Full->GetLocation().Equals(FVector(1000., 100., 50.), 0.01));

	Target->SetFollowOffset(Offset, AITwinCameraTargetActor::EFollowSpace::LocationOnly);
	TOptional<FTransform> const LocOnly = Target->GetFollowWorldTransform();
	if (!TestTrue(TEXT("Location-only follow available"), LocOnly.IsSet()))
		return false;
	TestTrue(TEXT("Location-only ignores instance rotation"),
		LocOnly->GetLocation().Equals(FVector(1100., 0., 50.), 0.01));

	// MakeFollowOffsetFromWorld must invert GetFollowWorldTransform.
	FTransform const Recovered = Target->MakeFollowOffsetFromWorld(*LocOnly,
		AITwinCameraTargetActor::EFollowSpace::LocationOnly);
	TestTrue(TEXT("Offset round trip"), Recovered.GetLocation().Equals(Offset.GetLocation(), 0.01));

	// Target-space conversions round trip.
	const FTransform World0(FRotator::ZeroRotator, FVector(7., 8., 9.));
	FTransform const Back = Target->TargetSpaceToWorld(Target->WorldToTargetSpace(World0));
	TestTrue(TEXT("Target space round trip"), Back.GetLocation().Equals(World0.GetLocation(), 0.01));

	Target->ClearFollowOffset();
	TestFalse(TEXT("Follow cleared"), Target->GetFollowWorldTransform().IsSet());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinCameraTargetModifier_FollowsInstanceTarget,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.CameraTargetModifier.FollowsInstanceTarget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinCameraTargetModifier_FollowsInstanceTarget::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	ITwinTests::FAnimatedPopulationFixture Fixture;
	const FTransform InstTm(FRotator::ZeroRotator, FVector(1000., 0., 0.));
	if (!TestTrue(TEXT("Animated population created"), Fixture.Init(World, { InstTm })))
		return false;

	AITwinCameraTargetActor* FollowProxy = World.SpawnActorOfClass<AITwinCameraTargetActor>();
	ACineCameraActor* Cam = World.SpawnActorOfClass<ACineCameraActor>();
	if (!TestNotNull(TEXT("Proxy"), FollowProxy) || !TestNotNull(TEXT("Camera"), Cam))
		return false;
	FollowProxy->SetTarget(*Fixture.Population, 0);
	FollowProxy->SetFollowOffset(FTransform(FRotator::ZeroRotator, FVector(0., 0., 100.)),
		AITwinCameraTargetActor::EFollowSpace::LocationOnly);

	UITwinCameraTargetModifier* Modifier = NewObject<UITwinCameraTargetModifier>(GetTransientPackage());
	Modifier->CineCam = Cam;
	Modifier->FollowProxy = FollowProxy;

	FMinimalViewInfo POV;
	POV.Location = FVector(-1., -1., -1.);
	POV.Rotation = FRotator(0., 33., 0.);

	TestFalse(TEXT("Inactive modifier leaves POV alone"), Modifier->ModifyCamera(0.f, POV));
	TestTrue(TEXT("POV untouched when inactive"), POV.Location.Equals(FVector(-1., -1., -1.)));

	Modifier->bActiveForPlayback = true;
	TestTrue(TEXT("Active modifier applies"), Modifier->ModifyCamera(0.f, POV));
	TestTrue(TEXT("POV rides instance"), POV.Location.Equals(FVector(1000., 0., 100.), 0.01));
	TestTrue(TEXT("Location-only keeps keyframed heading"), FMath::IsNearlyEqual(POV.Rotation.Yaw, 33.));

	// Animated instance moves: modifier refreshes the proxy itself, without any tick.
	Fixture.Population->SetInstanceTransformUEOnly(0,
		FTransform(FRotator::ZeroRotator, FVector(0., 3000., 0.)));
	Modifier->ModifyCamera(0.f, POV);
	TestTrue(TEXT("POV follows moved instance"), POV.Location.Equals(FVector(0., 3000., 100.), 0.01));

	// Look-at proxy on the instance re-aims the POV from the eye position.
	AITwinCameraTargetActor* LookProxy = World.SpawnActorOfClass<AITwinCameraTargetActor>();
	if (!TestNotNull(TEXT("Look proxy"), LookProxy))
		return false;
	LookProxy->SetTarget(*Fixture.Population, 0);
	Cam->LookatTrackingSettings.bEnableLookAtTracking = true;
	Cam->LookatTrackingSettings.ActorToTrack = LookProxy;
	Modifier->Proxy = LookProxy;
	Modifier->ModifyCamera(0.f, POV);
	// Eye is 100 above the instance: the aim must pitch downward.
	TestTrue(TEXT("Look-at pitches toward the instance"), POV.Rotation.Pitch < 0.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinTimelineActor_ClipFollowAndTrackingInstanceTargets,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.TimelineActor.ClipFollowAndTrackingInstanceTargets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinTimelineActor_ClipFollowAndTrackingInstanceTargets::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	ITwinTests::FAnimatedPopulationFixture Fixture;
	if (!TestTrue(TEXT("Animated population created"),
		Fixture.Init(World, { FTransform(FVector(1000., 0., 0.)), FTransform(FVector(0., 1000., 0.)) })))
		return false;

	AITwinTimelineActor* Timeline = World.SpawnActorOfClass<AITwinTimelineActor>();
	if (!TestNotNull(TEXT("Timeline actor"), Timeline))
		return false;
	Timeline->DispatchBeginPlay();
	Timeline->AddClip();
	if (Timeline->GetClipsNum() < 1)
	{
		AddInfo(TEXT("Timeline sequencer not available in this environment: skipping"));
		return true;
	}

	// Rejections.
	TestFalse(TEXT("Follow: null population"), Timeline->SetClipFollowTarget(0, nullptr, 0));
	TestFalse(TEXT("Follow: index out of range"), Timeline->SetClipFollowTarget(0, Fixture.Population, 5));
	TestFalse(TEXT("Follow: bad clip"), Timeline->SetClipFollowTarget(7, Fixture.Population, 0));
	TestFalse(TEXT("Tracking: index out of range"), Timeline->SetClipTrackingTarget(0, Fixture.Population, 5));
	TestFalse(TEXT("No follow yet"), Timeline->HasClipFollowTarget(0));
	TestFalse(TEXT("No tracking yet"), Timeline->HasClipTrackingTarget(0));

	const FTransform Offset(FRotator::ZeroRotator, FVector(0., 0., 100.));
	TestTrue(TEXT("Follow instance 0"),
		Timeline->SetClipFollowTarget(0, Fixture.Population, 0, /*bFollowRotation*/false, Offset));
	TestTrue(TEXT("Has follow"), Timeline->HasClipFollowTarget(0));
	// Retarget reuses the proxy.
	TestTrue(TEXT("Retarget follow to instance 1"),
		Timeline->SetClipFollowTarget(0, Fixture.Population, 1, true, Offset));
	TestTrue(TEXT("Still has follow"), Timeline->HasClipFollowTarget(0));

	TestTrue(TEXT("Track instance 1"), Timeline->SetClipTrackingTarget(0, Fixture.Population, 1));
	TestTrue(TEXT("Has tracking"), Timeline->HasClipTrackingTarget(0));
	AITwinPopulation* OutPop = nullptr;
	int32 OutIdx = INDEX_NONE;
	TestTrue(TEXT("Tracking target queryable"), Timeline->GetClipTrackingTarget(0, OutPop, OutIdx));
	TestTrue(TEXT("Tracking population"), OutPop == Fixture.Population);
	TestEqual(TEXT("Tracking index"), OutIdx, 1);

	Timeline->ClearClipFollowTarget(0);
	TestFalse(TEXT("Follow cleared"), Timeline->HasClipFollowTarget(0));
	TestTrue(TEXT("Tracking independent of follow"), Timeline->HasClipTrackingTarget(0));
	Timeline->ClearClipTrackingTarget(0);
	TestFalse(TEXT("Tracking cleared"), Timeline->HasClipTrackingTarget(0));
	return true;
}

namespace ITwinTests
{
	//! Spawns a timeline actor and appends NbClips clips. Returns null when the sequencer
	//! is unavailable (level sequence asset not loadable in this environment).
	static AITwinTimelineActor* SpawnTimelineWithClips(FScopedTestWorld const& World, int NbClips)
	{
		AITwinTimelineActor* Timeline = World.SpawnActorOfClass<AITwinTimelineActor>();
		if (!Timeline)
			return nullptr;
		Timeline->DispatchBeginPlay();
		for (int i = 0; i < NbClips; ++i)
			Timeline->AddClip();
		return Timeline->GetClipsNum() >= NbClips ? Timeline : nullptr;
	}

	static AITwinCameraTargetActor* FindProxyOtherThan(UWorld* W, AActor const* Excluded)
	{
		for (TActorIterator<AITwinCameraTargetActor> It(W); It; ++It)
		{
			if (*It != Excluded)
				return *It;
		}
		return nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinTimelineActor_FollowEditModeTogglesFollowProxy,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.TimelineActor.FollowEditModeTogglesFollowProxy",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinTimelineActor_FollowEditModeTogglesFollowProxy::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	ITwinTests::FAnimatedPopulationFixture Fixture;
	if (!TestTrue(TEXT("Animated population created"), Fixture.Init(World, { FTransform(FVector(1000., 0., 0.)) })))
		return false;
	AITwinTimelineActor* Timeline = ITwinTests::SpawnTimelineWithClips(World, 1);
	if (!Timeline)
	{
		AddInfo(TEXT("Timeline sequencer not available in this environment: skipping"));
		return true;
	}
	Timeline->SetFollowEditMode(true); // before any proxy exists: must not crash, applies at creation
	TestTrue(TEXT("Follow"), Timeline->SetClipFollowTarget(0, Fixture.Population, 0, true,
		FTransform(FVector(0., 0., 100.))));
	AITwinCameraTargetActor* Follow = ITwinTests::FindProxyOtherThan(World.Get(), nullptr);
	if (!TestNotNull(TEXT("Follow proxy"), Follow))
		return false;
	TestTrue(TEXT("New follow proxy inherits edit mode"), Follow->IsFreeView());
	Timeline->SetFollowEditMode(false);
	TestFalse(TEXT("Edit mode off clears free view"), Follow->IsFreeView());
	Timeline->SetFollowEditMode(true);
	TestTrue(TEXT("Edit mode on sets free view"), Follow->IsFreeView());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinTimelineActor_UnfollowUntrackCurrentClip,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.TimelineActor.UnfollowUntrackCurrentClip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinTimelineActor_UnfollowUntrackCurrentClip::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	ITwinTests::FAnimatedPopulationFixture Fixture;
	if (!TestTrue(TEXT("Animated population created"), Fixture.Init(World, { FTransform(FVector(1000., 0., 0.)) })))
		return false;
	AITwinTimelineActor* Timeline = ITwinTests::SpawnTimelineWithClips(World, 2);
	if (!Timeline)
	{
		AddInfo(TEXT("Timeline sequencer not available in this environment: skipping"));
		return true;
	}
	const int Cur = Timeline->GetCurrentClipIndex();
	TestTrue(TEXT("Valid current clip"), Cur >= 0);
	const int Other = Cur == 0 ? 1 : 0;
	for (int Idx : { Cur, Other })
	{
		TestTrue(TEXT("Follow"), Timeline->SetClipFollowTarget(Idx, Fixture.Population, 0, true,
			FTransform(FVector(0., 0., 100.))));
		TestTrue(TEXT("Track"), Timeline->SetClipTrackingTarget(Idx, Fixture.Population, 0));
	}

	Timeline->UnfollowTarget();
	TestFalse(TEXT("Current clip unfollowed"), Timeline->HasClipFollowTarget(Cur));
	TestTrue(TEXT("Current clip still tracks"), Timeline->HasClipTrackingTarget(Cur));
	TestTrue(TEXT("Other clip still follows"), Timeline->HasClipFollowTarget(Other));

	Timeline->UntrackTarget();
	TestFalse(TEXT("Current clip untracked"), Timeline->HasClipTrackingTarget(Cur));
	TestTrue(TEXT("Other clip still tracks"), Timeline->HasClipTrackingTarget(Other));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinTimelineActor_TrackingWorldTargetAndInterpSpeed,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.TimelineActor.TrackingWorldTargetAndInterpSpeed",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinTimelineActor_TrackingWorldTargetAndInterpSpeed::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	ITwinTests::FAnimatedPopulationFixture Fixture;
	if (!TestTrue(TEXT("Animated population created"), Fixture.Init(World, { FTransform(FVector(1000., 0., 0.)) })))
		return false;
	AITwinTimelineActor* Timeline = ITwinTests::SpawnTimelineWithClips(World, 1);
	if (!Timeline)
	{
		AddInfo(TEXT("Timeline sequencer not available in this environment: skipping"));
		return true;
	}
	auto* Cam = Cast<ACineCameraActor>(Timeline->GetClipCamera(0));
	if (!TestNotNull(TEXT("Clip camera"), Cam))
		return false;

	TestFalse(TEXT("Bad clip rejected"), Timeline->SetClipTrackingWorldTarget(9, FVector::ZeroVector));
	const FVector Pos(100., 200., 300.);
	TestTrue(TEXT("World target"), Timeline->SetClipTrackingWorldTarget(0, Pos));
	TestTrue(TEXT("Has tracking"), Timeline->HasClipTrackingTarget(0));
	TestTrue(TEXT("Look-at enabled"), Cam->LookatTrackingSettings.bEnableLookAtTracking);
	AActor* Tracked = Cam->LookatTrackingSettings.ActorToTrack.Get();
	if (TestNotNull(TEXT("Tracked proxy"), Tracked))
	{
		auto* Proxy = Cast<AITwinCameraTargetActor>(Tracked);
		if (TestNotNull(TEXT("Proxy type"), Proxy))
		{
			TestTrue(TEXT("Fixed target"), Proxy->IsFixedWorldTarget());
			TestFalse(TEXT("Not an instance target"), Proxy->IsInstanceTarget());
		}
		TestTrue(TEXT("Proxy at world position"), Tracked->GetActorLocation().Equals(Pos, 0.01));
	}
	AITwinPopulation* OutPop = nullptr;
	int32 OutIdx = INDEX_NONE;
	TestFalse(TEXT("Fixed target has no instance"), Timeline->GetClipTrackingTarget(0, OutPop, OutIdx));

	// Retarget to an instance reuses the same proxy.
	TestTrue(TEXT("Instance target"), Timeline->SetClipTrackingTarget(0, Fixture.Population, 0));
	TestTrue(TEXT("Same proxy reused"), Cam->LookatTrackingSettings.ActorToTrack.Get() == Tracked);
	TestTrue(TEXT("Now instance target"), Timeline->GetClipTrackingTarget(0, OutPop, OutIdx));

	Timeline->SetClipTrackingInterpSpeed(0, 7.5f);
	TestEqual(TEXT("Interp speed"), Cam->LookatTrackingSettings.LookAtTrackingInterpSpeed, 7.5f);
	Timeline->SetClipTrackingInterpSpeed(9, 1.f); // invalid clip: no-op
	TestEqual(TEXT("Interp speed unchanged"), Cam->LookatTrackingSettings.LookAtTrackingInterpSpeed, 7.5f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinTimelineActor_CutTrackLinkUnlinkAndCameraCut,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.TimelineActor.CutTrackLinkUnlinkAndCameraCut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinTimelineActor_CutTrackLinkUnlinkAndCameraCut::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	ITwinTests::FAnimatedPopulationFixture Fixture;
	if (!TestTrue(TEXT("Animated population created"), Fixture.Init(World, { FTransform(FVector(1000., 0., 0.)) })))
		return false;
	AITwinTimelineActor* Timeline = ITwinTests::SpawnTimelineWithClips(World, 2);
	if (!Timeline)
	{
		AddInfo(TEXT("Timeline sequencer not available in this environment: skipping"));
		return true;
	}
	// New clips are empty (zero duration), which makes the cut-track range invalid: give each clip
	// two key-frames with a non-zero transition time first.
	for (int Idx = 0; Idx < 2; ++Idx)
	{
		Timeline->SetCurrentClip(Idx, /*updateSceneFromTimeline*/false);
		Timeline->AppendKeyFrame();
		Timeline->AppendKeyFrame();
		Timeline->SetPerFrameDuration(Idx, 1.f);
		if (!TestTrue(TEXT("Clip has a non-zero duration"), Timeline->GetClipDuration(Idx) > 0.f))
			return false;
	}
	TestTrue(TEXT("Follow"), Timeline->SetClipFollowTarget(0, Fixture.Population, 0, true,
		FTransform(FVector(0., 0., 100.))));
	TestTrue(TEXT("Track"), Timeline->SetClipTrackingTarget(1, Fixture.Population, 0));

	TestTrue(TEXT("Link all clips"), Timeline->LinkClipsToCutTrack());
	TestTrue(TEXT("Proxies survive linking"), Timeline->HasClipFollowTarget(0) && Timeline->HasClipTrackingTarget(1));

	// A null camera component (cut to nothing) must be handled: every clip leaves playback mode.
	// A non-null component is not exercised here: it requires a player controller, absent in the test world.
	Timeline->OnCameraCutHandler(nullptr);
	TestTrue(TEXT("Targets kept after camera cut"), Timeline->HasClipFollowTarget(0) && Timeline->HasClipTrackingTarget(1));

	TestTrue(TEXT("Unlink"), Timeline->UnlinkClipsFromCutTrack());
	TestTrue(TEXT("Link single clip"), Timeline->LinkClipsToCutTrack(1));
	TestEqual(TEXT("Linking a clip selects it"), Timeline->GetCurrentClipIndex(), 1);
	TestTrue(TEXT("Unlink again"), Timeline->UnlinkClipsFromCutTrack());
	TestTrue(TEXT("Targets kept after unlink"), Timeline->HasClipFollowTarget(0) && Timeline->HasClipTrackingTarget(1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinTimelineActor_DuplicateClipCopiesTargets,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.TimelineActor.DuplicateClipCopiesTargets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinTimelineActor_DuplicateClipCopiesTargets::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	ITwinTests::FAnimatedPopulationFixture Fixture;
	if (!TestTrue(TEXT("Animated population created"),
		Fixture.Init(World, { FTransform(FVector(1000., 0., 0.)), FTransform(FVector(0., 1000., 0.)) })))
		return false;
	AITwinTimelineActor* Timeline = ITwinTests::SpawnTimelineWithClips(World, 2);
	if (!Timeline)
	{
		AddInfo(TEXT("Timeline sequencer not available in this environment: skipping"));
		return true;
	}

	// Clip 0 follows instance 0 and tracks instance 1; clip 1 has no link.
	TestTrue(TEXT("Follow"), Timeline->SetClipFollowTarget(0, Fixture.Population, 0, false,
		FTransform(FVector(0., 0., 100.))));
	TestTrue(TEXT("Track"), Timeline->SetClipTrackingTarget(0, Fixture.Population, 1));
	Timeline->SetClipTrackingInterpSpeed(0, 7.f);

	Timeline->DuplicateClip(0);
	if (!TestEqual(TEXT("Clip count"), Timeline->GetClipsNum(), 3))
		return false;
	TestTrue(TEXT("Copy follows"), Timeline->HasClipFollowTarget(2));
	TestTrue(TEXT("Copy tracks"), Timeline->HasClipTrackingTarget(2));
	TestTrue(TEXT("Source still follows"), Timeline->HasClipFollowTarget(0));
	TestTrue(TEXT("Source still tracks"), Timeline->HasClipTrackingTarget(0));
	TestFalse(TEXT("Unrelated clip unchanged"), Timeline->HasClipFollowTarget(1));

	AITwinPopulation* Pop = nullptr;
	int32 Idx = INDEX_NONE;
	if (TestTrue(TEXT("Copy tracking target queryable"), Timeline->GetClipTrackingTarget(2, Pop, Idx)))
	{
		TestTrue(TEXT("Copy tracks the same population"), Pop == Fixture.Population);
		TestEqual(TEXT("Copy tracks the same instance"), Idx, 1);
	}

	// Proxies are independent: clearing the source must not affect the copy.
	Timeline->ClearClipFollowTarget(0);
	Timeline->ClearClipTrackingTarget(0);
	TestTrue(TEXT("Copy keeps follow"), Timeline->HasClipFollowTarget(2));
	TestTrue(TEXT("Copy keeps tracking"), Timeline->HasClipTrackingTarget(2));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinTimelineActor_MoveClipKeepsTargets,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.TimelineActor.MoveClipKeepsTargets",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinTimelineActor_MoveClipKeepsTargets::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	ITwinTests::FAnimatedPopulationFixture Fixture;
	if (!TestTrue(TEXT("Animated population created"),
		Fixture.Init(World, { FTransform(FVector(1000., 0., 0.)), FTransform(FVector(0., 1000., 0.)) })))
		return false;
	AITwinTimelineActor* Timeline = ITwinTests::SpawnTimelineWithClips(World, 3);
	if (!Timeline)
	{
		AddInfo(TEXT("Timeline sequencer not available in this environment: skipping"));
		return true;
	}

	// Clip 0 follows, clip 1 tracks instance 1, clip 2 has no link.
	TestTrue(TEXT("Follow"), Timeline->SetClipFollowTarget(0, Fixture.Population, 0));
	TestTrue(TEXT("Track"), Timeline->SetClipTrackingTarget(1, Fixture.Population, 1));
	const FString Name0 = Timeline->GetClipName(0);

	Timeline->MoveClip(0, 2);
	TestEqual(TEXT("Clip count"), Timeline->GetClipsNum(), 3);
	TestEqual(TEXT("Moved clip is now last"), Timeline->GetClipName(2), Name0);
	TestTrue(TEXT("Followed clip carries its follow link"), Timeline->HasClipFollowTarget(2));
	TestFalse(TEXT("No follow on the first clip"), Timeline->HasClipFollowTarget(0));
	TestFalse(TEXT("No follow on the second clip"), Timeline->HasClipFollowTarget(1));
	TestTrue(TEXT("Tracking clip shifted to index 0"), Timeline->HasClipTrackingTarget(0));
	TestFalse(TEXT("Moved clip has no tracking"), Timeline->HasClipTrackingTarget(2));
	AITwinPopulation* Pop = nullptr;
	int32 Idx = INDEX_NONE;
	if (TestTrue(TEXT("Tracking target queryable"), Timeline->GetClipTrackingTarget(0, Pop, Idx)))
		TestEqual(TEXT("Tracked instance preserved"), Idx, 1);

	// Move back up.
	Timeline->MoveClip(2, 0);
	TestTrue(TEXT("Follow back on clip 0"), Timeline->HasClipFollowTarget(0));
	TestTrue(TEXT("Tracking back on clip 1"), Timeline->HasClipTrackingTarget(1));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
