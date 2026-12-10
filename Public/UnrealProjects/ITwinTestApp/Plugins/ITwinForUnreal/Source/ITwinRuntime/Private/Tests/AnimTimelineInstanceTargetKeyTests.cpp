/*--------------------------------------------------------------------------------------+
|
|     $Source: AnimTimelineInstanceTargetKeyTests.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#if WITH_DEV_AUTOMATION_TESTS

#include <AnimTimeline/ITwinInstanceTargetKey.h>

#include <Misc/AutomationTest.h>

namespace
{
	FITwinInstanceTargetKey MakeKey(int32 Lane, TCHAR const* Asset, int32 Index)
	{
		FITwinInstanceTargetKey Key;
		Key.AnimPathRefIdValue = 1;
		Key.Lane = Lane;
		Key.AssetPath = Asset;
		Key.IndexInLane = Index;
		return Key;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinInstanceTargetKey_RankInLane,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.InstanceTargetKey.RankInLane",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinInstanceTargetKey_RankInLane::RunTest(const FString&)
{
	// Other lanes must not influence the rank; ties are broken by array order.
	TArray<FITwinInstanceCandidate> C = {
		{ 0, TEXT("A"), 30.f }, { 1, TEXT("A"), 1.f }, { 0, TEXT("A"), 10.f }, { 0, TEXT("A"), 10.f } };
	TestEqual(TEXT("Farthest of lane 0"), ITwinInstanceTargetKey::RankInLane(C, 0), 2);
	TestEqual(TEXT("Alone in lane 1"), ITwinInstanceTargetKey::RankInLane(C, 1), 0);
	TestEqual(TEXT("First of the tie"), ITwinInstanceTargetKey::RankInLane(C, 2), 0);
	TestEqual(TEXT("Second of the tie"), ITwinInstanceTargetKey::RankInLane(C, 3), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinInstanceTargetKey_LanePriority,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.InstanceTargetKey.LanePriority",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinInstanceTargetKey_LanePriority::RunTest(const FString&)
{
	// The lane wins over the asset, even if the asset only exists in another lane.
	TArray<FITwinInstanceCandidate> C = {
		{ 0, TEXT("Car"), 0.f }, { 1, TEXT("Truck"), 0.f } };
	TestEqual(TEXT("Same lane, other asset"),
		ITwinInstanceTargetKey::FindBestCandidate(MakeKey(1, TEXT("Car"), 0), C), 1);
	// Removed lane: closest lane is used.
	TestEqual(TEXT("Closest lane when missing"),
		ITwinInstanceTargetKey::FindBestCandidate(MakeKey(5, TEXT("Car"), 0), C), 1);
	TestEqual(TEXT("No candidate"),
		ITwinInstanceTargetKey::FindBestCandidate(MakeKey(0, TEXT("Car"), 0), {}), INDEX_NONE);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FITwinInstanceTargetKey_AssetThenIndex,
	"Bentley.ITwinForUnreal.ITwinRuntime.AnimTimeline.InstanceTargetKey.AssetThenIndex",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinInstanceTargetKey_AssetThenIndex::RunTest(const FString&)
{
	// Lane 0, by progress: Car(0) Truck(1) Car(2) Truck(3)
	TArray<FITwinInstanceCandidate> C = {
		{ 0, TEXT("Car"), 0.f }, { 0, TEXT("Truck"), 10.f }, { 0, TEXT("Car"), 20.f }, { 0, TEXT("Truck"), 30.f } };
	TestEqual(TEXT("Same asset and index"),
		ITwinInstanceTargetKey::FindBestCandidate(MakeKey(0, TEXT("Truck"), 3), C), 3);
	TestEqual(TEXT("Asset wins over exact index"),
		ITwinInstanceTargetKey::FindBestCandidate(MakeKey(0, TEXT("Truck"), 2), C), 1);
	TestEqual(TEXT("Closest index among same asset"),
		ITwinInstanceTargetKey::FindBestCandidate(MakeKey(0, TEXT("Car"), 3), C), 2);
	TestEqual(TEXT("Unknown asset falls back to index"),
		ITwinInstanceTargetKey::FindBestCandidate(MakeKey(0, TEXT("Bus"), 1), C), 1);
	// Fewer instances after recomputation: the closest index is the last one.
	TArray<FITwinInstanceCandidate> Fewer = { { 0, TEXT("Car"), 0.f }, { 0, TEXT("Car"), 5.f } };
	TestEqual(TEXT("Index beyond the end"),
		ITwinInstanceTargetKey::FindBestCandidate(MakeKey(0, TEXT("Car"), 7), Fewer), 1);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
