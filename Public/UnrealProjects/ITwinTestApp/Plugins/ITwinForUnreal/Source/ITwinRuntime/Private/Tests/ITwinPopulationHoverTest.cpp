/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinPopulationHoverTest.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include <Decoration/ITwinDecorationHelper.h>
#include <Population/ITwinPopulation.h>
#include <Tests/TestWorldHelpers.h>

#include <Misc/AutomationTest.h>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FITwinPopulationHoverTest,
	"Bentley.ITwinForUnreal.ITwinRuntime.Population.Hover",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinPopulationHoverTest::RunTest(const FString& Parameters)
{
	ITwinTests::FScopedTestWorld World;
	auto* Helper = World.SpawnActorOfClass<AITwinDecorationHelper>();
	if (!TestNotNull(TEXT("Decoration helper"), Helper))
		return false;
	Helper->SetLoadedITwinId(TEXT("population-hover-test"));
	const auto Group = Helper->AddNewCustomInstancesGroup("population-hover-test");
	if (!TestTrue(TEXT("Instance group"), Group.IsValid()))
		return false;
	auto* Population = Helper->GetOrCreatePopulation(TEXT("/Engine/BasicShapes/Cube.Cube"), Group);
	if (!TestNotNull(TEXT("Population"), Population))
		return false;
	Population->DispatchBeginPlay();

	for (int32 Position = 0; Position < 3; ++Position)
	{
		const int32 Index = Population->AddInstance(FTransform::Identity,
			AITwinPopulation::EAddInstanceContext::InteractivePlacement);
		const FTransform Transform(FVector(Position * 1000.0, 0.0, 0.0));
		Population->FinalizeAddedInstance(Index, &Transform);
	}
	if (!TestEqual(TEXT("Instance count"), Population->GetNumberOfInstances(), 3))
		return false;

	TestFalse(TEXT("Nothing hovered initially"), Population->HasHoveredInstance());
	TestEqual(TEXT("Initial hovered index"), Population->GetHoveredInstanceIndex(), (int32)INDEX_NONE);

	Population->SetHoveredInstanceIndex(1);
	TestTrue(TEXT("Instance hovered"), Population->HasHoveredInstance());
	TestEqual(TEXT("Hovered index"), Population->GetHoveredInstanceIndex(), 1);

	// Hovering the same instance again is a no-op.
	Population->SetHoveredInstanceIndex(1);
	TestEqual(TEXT("Hovered index unchanged"), Population->GetHoveredInstanceIndex(), 1);

	// Only one instance can be hovered at a time.
	Population->SetHoveredInstanceIndex(2);
	TestEqual(TEXT("Hover moved to another instance"), Population->GetHoveredInstanceIndex(), 2);

	Population->SetHoveredInstanceIndex(INDEX_NONE);
	TestFalse(TEXT("Hover cleared"), Population->HasHoveredInstance());

	// Hovering does not alter selection, and unhovering keeps the selected instance selected.
	Population->SetSelectedInstanceIndex(0);
	Population->SetHoveredInstanceIndex(0);
	TestEqual(TEXT("Hovered selected instance"), Population->GetHoveredInstanceIndex(), 0);
	TestEqual(TEXT("Selection preserved while hovering"), Population->GetSelectedInstanceIndex(), 0);
	Population->SetHoveredInstanceIndex(INDEX_NONE);
	TestFalse(TEXT("Hover cleared on selected instance"), Population->HasHoveredInstance());
	TestEqual(TEXT("Selection preserved after unhovering"), Population->GetSelectedInstanceIndex(), 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FITwinPopulationHoverRemovalTest,
	"Bentley.ITwinForUnreal.ITwinRuntime.Population.HoverResetOnRemoval",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinPopulationHoverRemovalTest::RunTest(const FString& Parameters)
{
	ITwinTests::FScopedTestWorld World;
	auto* Helper = World.SpawnActorOfClass<AITwinDecorationHelper>();
	if (!TestNotNull(TEXT("Decoration helper"), Helper))
		return false;
	Helper->SetLoadedITwinId(TEXT("population-hover-removal-test"));
	const auto Group = Helper->AddNewCustomInstancesGroup("population-hover-removal-test");
	if (!TestTrue(TEXT("Instance group"), Group.IsValid()))
		return false;
	auto* Population = Helper->GetOrCreatePopulation(TEXT("/Engine/BasicShapes/Cube.Cube"), Group);
	if (!TestNotNull(TEXT("Population"), Population))
		return false;
	Population->DispatchBeginPlay();

	auto AddInstances = [&](int32 Count)
	{
		for (int32 Position = 0; Position < Count; ++Position)
		{
			const int32 Index = Population->AddInstance(FTransform::Identity,
				AITwinPopulation::EAddInstanceContext::InteractivePlacement);
			const FTransform Transform(FVector(Position * 1000.0, 0.0, 0.0));
			Population->FinalizeAddedInstance(Index, &Transform);
		}
	};
	AddInstances(5);
	if (!TestEqual(TEXT("Instance count"), Population->GetNumberOfInstances(), 5))
		return false;

	// Single removal, hovered instance is not the removed one (indices may shift anyway).
	Population->SetHoveredInstanceIndex(1);
	Population->RemoveInstance(3);
	TestFalse(TEXT("Hover reset by RemoveInstance"), Population->HasHoveredInstance());
	TestEqual(TEXT("Instance count after RemoveInstance"), Population->GetNumberOfInstances(), 4);

	// Single removal of the hovered instance.
	Population->SetHoveredInstanceIndex(0);
	Population->RemoveInstance(0);
	TestFalse(TEXT("Hover reset when removing the hovered instance"), Population->HasHoveredInstance());
	TestEqual(TEXT("Instance count after second RemoveInstance"), Population->GetNumberOfInstances(), 3);

	// Batch removal, with a hover but no selection.
	Population->SetHoveredInstanceIndex(1);
	TestFalse(TEXT("No selection"), Population->HasSelectedInstance());
	TArray<int32> Indices = { 0, 2 };
	Population->RemoveInstances(Indices);
	TestFalse(TEXT("Hover reset by RemoveInstances"), Population->HasHoveredInstance());
	TestEqual(TEXT("Instance count after RemoveInstances"), Population->GetNumberOfInstances(), 1);

	// Batch removal, with both a hover and a selection.
	AddInstances(2);
	Population->SetSelectedInstanceIndex(0);
	Population->SetHoveredInstanceIndex(1);
	Indices = { 2 };
	Population->RemoveInstances(Indices);
	TestFalse(TEXT("Selection reset by RemoveInstances"), Population->HasSelectedInstance());
	TestFalse(TEXT("Hover reset by RemoveInstances with selection"), Population->HasHoveredInstance());

	return true;
}

#endif
