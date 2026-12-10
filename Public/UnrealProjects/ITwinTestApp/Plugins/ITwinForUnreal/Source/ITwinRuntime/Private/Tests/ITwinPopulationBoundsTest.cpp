/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinPopulationBoundsTest.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#if WITH_TESTS && WITH_EDITOR

#include <Tests/ITwinAutomationTestBaseNoLogs.h>
#include <Population/ITwinPopulation.h>
#include <Editor.h>
#include <Engine/StaticMesh.h>
#include <Engine/World.h>
#include <UObject/UnrealType.h>

IMPLEMENT_CUSTOM_SIMPLE_AUTOMATION_TEST(FITwinPopulationBoundsTest, FITwinAutomationTestBaseNoLogs,
	"Bentley.ITwinForUnreal.ITwinRuntime.UserContent.PopulationBounds",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinPopulationBoundsTest::RunTest(const FString& Parameters)
{
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!TestNotNull(TEXT("Editor world"), World))
		return false;
	auto* Population = World->SpawnActor<AITwinPopulation>();
	if (!TestNotNull(TEXT("Population"), Population))
		return false;
	// Populate the reflected mesh list without importing assets or bypassing the real bounds code.
	auto* Property = FindFProperty<FArrayProperty>(AITwinPopulation::StaticClass(), TEXT("FoliageComponents"));
	if (!TestNotNull(TEXT("Mesh holders property"), Property))
	{
		Population->Destroy();
		return false;
	}
	auto& Holders = *Property->ContainerPtrToValuePtr<TArray<FITwinFoliageComponentHolder>>(Population);
	Holders.AddDefaulted(); // Missing mesh slots must not pull the union back to the origin.
	const FBox Opaque(FVector(100., 200., 30.), FVector(300., 900., 400.));
	const FBox Glass(FVector(120., 600., 300.), FVector(280., 950., 450.));
	FBox Expected(ForceInit);
	for (const FBox& Box : { Opaque, Glass })
	{
		auto* Mesh = NewObject<UStaticMesh>(Population);
		Mesh->SetExtendedBounds(FBoxSphereBounds(Box));
		Holders.AddDefaulted_GetRef().MasterMesh = Mesh;
		Expected += Box;
		const FBox Actual = Population->GetMasterMeshBounds().GetBox();
		TestTrue(TEXT("Population bounds contain exactly the mesh union, not an uninitialized or origin box"),
			Actual.Min.Equals(Expected.Min) && Actual.Max.Equals(Expected.Max));
	}
	Holders.Reset();
	const FBoxSphereBounds Empty = Population->GetMasterMeshBounds();
	TestTrue(TEXT("Empty population has initialized zero bounds"),
		Empty.Origin.IsZero() && Empty.BoxExtent.IsZero() && Empty.SphereRadius == 0.);
	Population->Destroy();
	return true;
}

#endif
