/*--------------------------------------------------------------------------------------+
|
|     $Source: AnimTimelineActorTests.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#if WITH_DEV_AUTOMATION_TESTS

#include <AnimTimeline/ITwinTimelineActor.h>
#include <Tests/TestWorldHelpers.h>

#include <Misc/AutomationTest.h>

#include <string>

namespace ITwinTests
{
	//! Spawns a timeline actor and appends NbClips clips. Returns null when the sequencer
	//! is unavailable (level sequence asset not loadable in this environment).
	static AITwinTimelineActor* SpawnGenericTimeline(FScopedTestWorld const& World, int NbClips)
	{
		AITwinTimelineActor* Timeline = World.SpawnActorOfClass<AITwinTimelineActor>();
		if (!Timeline)
			return nullptr;
		Timeline->DispatchBeginPlay();
		for (int i = 0; i < NbClips; ++i)
			Timeline->AddClip();
		return Timeline->GetClipsNum() >= NbClips ? Timeline : nullptr;
	}

	static FAtmoAnimSettings MakeAtmo(float Seed)
	{
		FAtmoAnimSettings S;
		S.sunPitch = 10.f + Seed;
		S.sunAzimuth = 20.f + Seed;
		S.cloudCoverage = 0.1f * Seed;
		S.fog = 0.05f * Seed;
		S.sunIntensity = 30.f + Seed;
		S.exposure = 2.f + Seed;
		S.useHeliodon = true;
		S.heliodonDate = FDateTime(2025, 6, 1, 12);
		return S;
	}

	//! Binds the atmosphere delegates of the timeline to a mutable "live scene" value.
	static void BindAtmo(AITwinTimelineActor& Timeline, TSharedRef<FAtmoAnimSettings> Scene)
	{
		Timeline.GetAtmoSettingsDelegate.BindLambda([Scene](FAtmoAnimSettings& Out) { Out = *Scene; });
		Timeline.SetAtmoSettingsDelegate.BindLambda([Scene](FAtmoAnimSettings const& In) { *Scene = In; });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinTimelineActor_DuplicateClipCopiesKeyframesAndFlags,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.TimelineActor.DuplicateClipCopiesKeyframesAndFlags",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinTimelineActor_DuplicateClipCopiesKeyframesAndFlags::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	AITwinTimelineActor* Timeline = ITwinTests::SpawnGenericTimeline(World, 1);
	if (!Timeline)
	{
		AddInfo(TEXT("Timeline sequencer not available in this environment: skipping"));
		return true;
	}
	Timeline->SetCurrentClip(0, false);
	Timeline->AppendKeyFrame();
	Timeline->AppendKeyFrame();
	Timeline->AppendKeyFrame();
	const int SrcKFCount = Timeline->GetKeyframeCount();
	TestEqual(TEXT("Source keyframes"), SrcKFCount, 3);
	TArray<float> SrcTimes;
	Timeline->GetKeyFrameTimes(SrcTimes);
	Timeline->EnableAtmoAnim(0, false);
	Timeline->EnableSynchroAnim(0, true);
	const FString SrcName = Timeline->GetClipName(0);

	Timeline->DuplicateClip(0);
	if (!TestEqual(TEXT("Clip count"), Timeline->GetClipsNum(), 2))
		return false;
	const FString CopyName = Timeline->GetClipName(1);
	TestNotEqual(TEXT("Copy has a distinct name"), CopyName, SrcName);
	TestTrue(TEXT("Copy name derives from source"), CopyName.StartsWith(SrcName));

	Timeline->SetCurrentClip(1, false);
	TestEqual(TEXT("Copy keyframe count"), Timeline->GetKeyframeCount(), SrcKFCount);
	TArray<float> CopyTimes;
	Timeline->GetKeyFrameTimes(CopyTimes);
	if (TestEqual(TEXT("Copy time count"), CopyTimes.Num(), SrcTimes.Num()))
	{
		for (int i = 0; i < SrcTimes.Num(); ++i)
			TestTrue(TEXT("Copy keyframe time"), FMath::IsNearlyEqual(CopyTimes[i], SrcTimes[i], 0.01f));
	}
	TestFalse(TEXT("Atmo flag copied"), Timeline->IsAtmoAnimEnabled(1));
	TestTrue(TEXT("Synchro flag copied"), Timeline->IsSynchroAnimEnabled(1));
	TestEqual(TEXT("Copy duration"), Timeline->GetClipDuration(1), Timeline->GetClipDuration(0), 0.01f);

	// Duplicating twice must not reuse the first copy's name.
	Timeline->DuplicateClip(0);
	TestEqual(TEXT("Clip count after second duplicate"), Timeline->GetClipsNum(), 3);
	TestNotEqual(TEXT("Second copy has a unique name"), Timeline->GetClipName(2), CopyName);

	// Invalid index: no-op.
	Timeline->DuplicateClip(42);
	TestEqual(TEXT("Invalid duplicate ignored"), Timeline->GetClipsNum(), 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinTimelineActor_ClipsStartTimes,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.TimelineActor.ClipsStartTimes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinTimelineActor_ClipsStartTimes::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	AITwinTimelineActor* Timeline = ITwinTests::SpawnGenericTimeline(World, 3);
	if (!Timeline)
	{
		AddInfo(TEXT("Timeline sequencer not available in this environment: skipping"));
		return true;
	}
	// Clip 0: 2 keyframes, clip 1: 3 keyframes, clip 2: 2 keyframes.
	const int KFPerClip[] = { 2, 3, 2 };
	for (int Idx = 0; Idx < 3; ++Idx)
	{
		Timeline->SetCurrentClip(Idx, false);
		for (int k = 0; k < KFPerClip[Idx]; ++k)
			Timeline->AppendKeyFrame();
	}
	const float D0 = Timeline->GetClipDuration(0);
	const float D1 = Timeline->GetClipDuration(1);
	const float D2 = Timeline->GetClipDuration(2);
	TestTrue(TEXT("Clips have a duration"), D0 > 0.f && D1 > D0 && D2 > 0.f);

	TArray<float> Starts;
	Timeline->GetClipsStartTimes(Starts);
	if (!TestEqual(TEXT("One start per clip"), Starts.Num(), 3))
		return false;
	TestEqual(TEXT("Start 0"), Starts[0], 0.f, 0.01f);
	TestEqual(TEXT("Start 1"), Starts[1], D0, 0.01f);
	TestEqual(TEXT("Start 2"), Starts[2], D0 + D1, 0.01f);

	TArray<float> StartsWithEnd;
	Timeline->GetClipsStartTimes(StartsWithEnd, true);
	if (TestEqual(TEXT("Extra trailing entry"), StartsWithEnd.Num(), 4))
		TestEqual(TEXT("Trailing entry is total duration"), StartsWithEnd[3], D0 + D1 + D2, 0.01f);

	// A disabled clip does not push the following ones.
	Timeline->EnableClip(false, 1);
	Timeline->GetClipsStartTimes(Starts);
	if (TestEqual(TEXT("Start count with disabled clip"), Starts.Num(), 3))
		TestEqual(TEXT("Clip after disabled one"), Starts[2], D0, 0.01f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinTimelineActor_KeyFrameDatesAndCurrentDate,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.TimelineActor.KeyFrameDatesAndCurrentDate",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinTimelineActor_KeyFrameDatesAndCurrentDate::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	AITwinTimelineActor* Timeline = ITwinTests::SpawnGenericTimeline(World, 1);
	if (!Timeline)
	{
		AddInfo(TEXT("Timeline sequencer not available in this environment: skipping"));
		return true;
	}
	// Mock Synchro4D schedule: the "scene date" key-frames capture.
	TSharedRef<FDateTime> SceneDate = MakeShared<FDateTime>(2025, 3, 10, 8);
	Timeline->ConnectToSynchro(
		[SceneDate](FDateTime& Out, FString& ScheduleId) { Out = *SceneDate; ScheduleId = TEXT("mock-schedule"); return true; },
		[SceneDate](FDateTime const& Date) { *SceneDate = Date; });

	Timeline->SetCurrentClip(0, false);
	const FDateTime Date0(2025, 3, 10, 8);
	const FDateTime Date1 = Date0 + FTimespan::FromDays(2);
	*SceneDate = Date0;
	Timeline->AppendKeyFrame();
	*SceneDate = Date1;
	Timeline->AppendKeyFrame();

	TArray<FDateTime> Dates;
	Timeline->GetKeyFrameDates(Dates);
	if (!TestEqual(TEXT("One date per keyframe"), Dates.Num(), 2))
		return false;
	TestTrue(TEXT("Date 0"), FMath::Abs((Dates[0] - Date0).GetTotalSeconds()) < 60.);
	TestTrue(TEXT("Date 1"), FMath::Abs((Dates[1] - Date1).GetTotalSeconds()) < 60.);

	TArray<float> Times;
	Timeline->GetKeyFrameTimes(Times);
	if (!TestEqual(TEXT("Two keyframe times"), Times.Num(), 2))
		return false;
	Timeline->SetCurrentTime(Times[0]);
	TestTrue(TEXT("Current date at first keyframe"),
		FMath::Abs((Timeline->GetCurrentDate() - Date0).GetTotalSeconds()) < 60.);
	Timeline->SetCurrentTime(Times[1]);
	TestTrue(TEXT("Current date at second keyframe"),
		FMath::Abs((Timeline->GetCurrentDate() - Date1).GetTotalSeconds()) < 60.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinTimelineActor_ClipSnapshotId,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.TimelineActor.ClipSnapshotId",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinTimelineActor_ClipSnapshotId::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	AITwinTimelineActor* Timeline = ITwinTests::SpawnGenericTimeline(World, 2);
	if (!Timeline)
	{
		AddInfo(TEXT("Timeline sequencer not available in this environment: skipping"));
		return true;
	}
	// Lazily generated, then stable.
	const std::string Generated = Timeline->GetClipSnapshotID(0);
	TestFalse(TEXT("Generated id is not empty"), Generated.empty());
	TestTrue(TEXT("Generated id is stable"), Timeline->GetClipSnapshotID(0) == Generated);
	TestTrue(TEXT("Other clip gets a distinct id"), Timeline->GetClipSnapshotID(1) != Generated);

	// Explicit id wins over the generated one.
	Timeline->SetClipSnapshotID(0, "my-snapshot");
	TestTrue(TEXT("Explicit id returned"), Timeline->GetClipSnapshotID(0) == "my-snapshot");
	TestTrue(TEXT("Other clip unaffected"), Timeline->GetClipSnapshotID(1) != "my-snapshot");

	// Invalid clip.
	Timeline->SetClipSnapshotID(9, "ignored");
	TestTrue(TEXT("Invalid clip has no id"), Timeline->GetClipSnapshotID(9).empty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinTimelineActor_AtmoKeyframes,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.TimelineActor.AtmoKeyframes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinTimelineActor_AtmoKeyframes::RunTest(const FString&)
{
	ITwinTests::FScopedTestWorld World;
	AITwinTimelineActor* Timeline = ITwinTests::SpawnGenericTimeline(World, 1);
	if (!Timeline)
	{
		AddInfo(TEXT("Timeline sequencer not available in this environment: skipping"));
		return true;
	}
	TSharedRef<FAtmoAnimSettings> Scene = MakeShared<FAtmoAnimSettings>(ITwinTests::MakeAtmo(0.f));
	ITwinTests::BindAtmo(*Timeline, Scene);
	Timeline->SetCurrentClip(0, false);
	TestTrue(TEXT("Atmo animation enabled by default"), Timeline->IsAtmoAnimEnabled(0));

	auto ExpectScene = [&](FAtmoAnimSettings const& Expected, const TCHAR* What)
	{
		constexpr float Tol = 0.01f;
		TestEqual(FString::Printf(TEXT("%s: sun pitch"), What), Scene->sunPitch, Expected.sunPitch, Tol);
		TestEqual(FString::Printf(TEXT("%s: sun azimuth"), What), Scene->sunAzimuth, Expected.sunAzimuth, Tol);
		TestEqual(FString::Printf(TEXT("%s: clouds"), What), Scene->cloudCoverage, Expected.cloudCoverage, Tol);
		TestEqual(FString::Printf(TEXT("%s: fog"), What), Scene->fog, Expected.fog, Tol);
		TestEqual(FString::Printf(TEXT("%s: sun intensity"), What), Scene->sunIntensity, Expected.sunIntensity, Tol);
		TestEqual(FString::Printf(TEXT("%s: exposure"), What), Scene->exposure, Expected.exposure, Tol);
	};

	// Key-frame 0 captures atmosphere A, key-frame 1 captures B.
	const FAtmoAnimSettings A = ITwinTests::MakeAtmo(0.f);
	const FAtmoAnimSettings B = ITwinTests::MakeAtmo(5.f);
	*Scene = A;
	Timeline->AppendKeyFrame();
	*Scene = B;
	Timeline->AppendKeyFrame();
	TArray<float> Times;
	Timeline->GetKeyFrameTimes(Times);
	if (!TestEqual(TEXT("Two keyframes"), Times.Num(), 2))
		return false;

	// Scrubbing applies the stored atmosphere to the scene.
	*Scene = ITwinTests::MakeAtmo(99.f);
	Timeline->SetCurrentTime(Times[0]);
	ExpectScene(A, TEXT("scrub to KF0"));
	Timeline->SetCurrentTime(Times[1]);
	ExpectScene(B, TEXT("scrub to KF1"));

	// UpdateKeyFrame re-captures the live scene into the given key-frame.
	const FAtmoAnimSettings C = ITwinTests::MakeAtmo(12.f);
	*Scene = C;
	Timeline->UpdateKeyFrame(0);
	*Scene = ITwinTests::MakeAtmo(99.f);
	Timeline->SetCurrentTime(Times[0]);
	ExpectScene(C, TEXT("KF0 after update"));
	Timeline->SetCurrentTime(Times[1]);
	ExpectScene(B, TEXT("KF1 untouched by update of KF0"));

	// UpdateKeyFrame(-1) targets the key-frame at the current time.
	const FAtmoAnimSettings D = ITwinTests::MakeAtmo(20.f);
	*Scene = D;
	Timeline->UpdateKeyFrame(-1);
	*Scene = ITwinTests::MakeAtmo(99.f);
	Timeline->SetCurrentTime(Times[0]);
	Timeline->SetCurrentTime(Times[1]);
	ExpectScene(D, TEXT("KF1 after update at current time"));

	// AddKeyFrame at a time that already has a key-frame is ignored (no duplicate, no overwrite).
	*Scene = ITwinTests::MakeAtmo(30.f);
	Timeline->AddKeyFrame();
	TestEqual(TEXT("No duplicate keyframe"), Timeline->GetKeyframeCount(), 2);

	// AddKeyFrame between existing key-frames inserts a third one capturing the live scene.
	const float MidTime = 0.5f * (Times[0] + Times[1]);
	const FAtmoAnimSettings E = ITwinTests::MakeAtmo(40.f);
	Timeline->SetCurrentTime(MidTime);
	*Scene = E;
	Timeline->AddKeyFrame();
	TestEqual(TEXT("Inserted keyframe"), Timeline->GetKeyframeCount(), 3);
	*Scene = ITwinTests::MakeAtmo(99.f);
	Timeline->SetCurrentTime(Times[0]);
	Timeline->SetCurrentTime(MidTime);
	ExpectScene(E, TEXT("inserted KF"));

	// With atmosphere animation disabled the scene is left alone when scrubbing.
	Timeline->EnableAtmoAnim(0, false);
	const FAtmoAnimSettings Untouched = ITwinTests::MakeAtmo(77.f);
	*Scene = Untouched;
	Timeline->SetCurrentTime(Times[0]);
	ExpectScene(Untouched, TEXT("atmo anim disabled"));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
