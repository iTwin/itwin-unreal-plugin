/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinPopulationColorVariationTest.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#if WITH_TESTS && WITH_EDITOR

#include <Components/HierarchicalInstancedStaticMeshComponent.h>
#include <Decoration/ITwinDecorationHelper.h>
#include <Engine/StaticMesh.h>
#include <Materials/Material.h>
#include <Materials/MaterialExpressionScalarParameter.h>
#include <Materials/MaterialInstanceConstant.h>
#include <Materials/MaterialInstanceDynamic.h>
#include <Misc/AutomationTest.h>
#include <Population/ITwinPopulation.h>
#include <Tests/TestWorldHelpers.h>
#include <UObject/Package.h>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FITwinPopulationColorVariationTest,
	"Bentley.ITwinForUnreal.ITwinRuntime.Population.ColorVariationOptOut",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinPopulationColorVariationTest::RunTest(const FString& Parameters)
{
	static const FName ParamName(TEXT("ColorVariationIntensity"));
	// Master exposing the parameter with default 1, like M_Content_Paint.
	auto* Master = NewObject<UMaterial>(GetTransientPackage());
	auto* Param = NewObject<UMaterialExpressionScalarParameter>(Master);
	Param->ParameterName = ParamName;
	Param->DefaultValue = 1.f;
	Master->GetExpressionCollection().AddExpression(Param);
	Master->UpdateCachedExpressionData();
	auto MakeMIC = [](UMaterialInterface* Parent, TOptional<float> Override)
	{
		auto* MIC = NewObject<UMaterialInstanceConstant>(GetTransientPackage());
		MIC->SetParentEditorOnly(Parent, /*RecacheShader*/false);
		if (Override)
			MIC->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(ParamName), *Override);
		return MIC;
	};
	auto* OptedOut = MakeMIC(Master, 0.f); // converted carpaint without colorvariation
	auto* Driven = MakeMIC(Master, {}); // legacy library material: no override
	auto* ReEnabled = MakeMIC(OptedOut, 1.f); // nearest explicit override wins

	ITwinTests::FScopedTestWorld World;
	auto* Helper = World.SpawnActorOfClass<AITwinDecorationHelper>();
	if (!TestNotNull(TEXT("Decoration helper"), Helper))
		return false;
	Helper->SetLoadedITwinId(TEXT("population-colorvariation-test"));
	const auto Group = Helper->AddNewCustomInstancesGroup("population-colorvariation-test");
	if (!TestTrue(TEXT("Instance group"), Group.IsValid()))
		return false;
	auto* Population = Helper->GetOrCreatePopulation(TEXT("/Engine/BasicShapes/Cube.Cube"), Group);
	if (!TestNotNull(TEXT("Population"), Population))
		return false;
	auto* Foliage = Population->FindComponentByClass<UHierarchicalInstancedStaticMeshComponent>();
	if (!TestNotNull(TEXT("Foliage"), Foliage))
		return false;
	// Transient mesh with 4 slots (no geometry nor instances: no render proxy is created).
	auto* Mesh = NewObject<UStaticMesh>(GetTransientPackage());
	for (int32 Slot = 0; Slot < 4; ++Slot)
		Mesh->GetStaticMaterials().Add(FStaticMaterial(Master));
	Foliage->SetCollisionEnabled(ECollisionEnabled::NoCollision); // the mesh has no body setup
	Foliage->SetStaticMesh(Mesh);
	auto* OptedOutMID = UMaterialInstanceDynamic::Create(OptedOut, Foliage);
	Foliage->SetMaterial(0, OptedOut);
	Foliage->SetMaterial(1, Driven);
	Foliage->SetMaterial(2, OptedOutMID); // MID created elsewhere: judged from its parent chain
	Foliage->SetMaterial(3, ReEnabled);
	if (!TestEqual(TEXT("Slot count"), Foliage->GetNumMaterials(), 4))
		return false;

	auto Override = [&](int32 Slot) -> TOptional<float>
	{
		float Value = 0.f;
		auto const* Mat = Foliage->GetMaterial(Slot);
		if (Mat && Mat->GetScalarParameterValue(FHashedMaterialParameterInfo(ParamName), Value, /*bOveriddenOnly*/true))
			return Value;
		return {};
	};
	auto DrivenMID = [&](int32 Slot, UMaterialInterface* ExpectedParent)
	{
		auto* MID = Cast<UMaterialInstanceDynamic>(Foliage->GetMaterial(Slot));
		return MID && MID->Parent == ExpectedParent;
	};

	TestEqual(TEXT("Initial value comes from the first driven slot (master default), not the opt-out"),
		Population->GetColorVariationIntensity(), 1.f);

	Population->SetColorVariationIntensity(0.25f);
	TestTrue(TEXT("Opted-out MIC is untouched (no MID)"), Foliage->GetMaterial(0) == OptedOut);
	TestTrue(TEXT("Driven slot gets a MID"), DrivenMID(1, Driven));
	TestTrue(TEXT("Driven slot value"), Override(1) == TOptional<float>(0.25f));
	TestTrue(TEXT("Opted-out MID is kept"), Foliage->GetMaterial(2) == OptedOutMID);
	TestTrue(TEXT("Opted-out MID gets no forced value"), OptedOutMID->ScalarParameterValues.IsEmpty());
	TestTrue(TEXT("Re-enabled child gets a MID"), DrivenMID(3, ReEnabled));
	TestTrue(TEXT("Re-enabled child value"), Override(3) == TOptional<float>(0.25f));
	TestEqual(TEXT("Getter skips opted-out slots"), Population->GetColorVariationIntensity(), 0.25f);

	// Slider-like sequence: a driven MID set to 0 must remain driven (judged from its parent chain).
	Population->SetColorVariationIntensity(0.f);
	TestEqual(TEXT("Driven slot can be set to 0"), Population->GetColorVariationIntensity(), 0.f);
	Population->SetColorVariationIntensity(1.f);
	TestTrue(TEXT("Driven slot back to 1"), Override(1) == TOptional<float>(1.f));
	TestTrue(TEXT("Re-enabled child back to 1"), Override(3) == TOptional<float>(1.f));
	TestTrue(TEXT("Opted-out MIC still untouched"), Foliage->GetMaterial(0) == OptedOut);
	TestTrue(TEXT("Opted-out MID still has no forced value"), OptedOutMID->ScalarParameterValues.IsEmpty());
	TestEqual(TEXT("Getter reports driven value"), Population->GetColorVariationIntensity(), 1.f);

	// Only opted-out slots: nothing is driven and the getter reports 0.
	for (int32 Slot = 0; Slot < 4; ++Slot)
		Foliage->SetMaterial(Slot, Slot == 2 ? static_cast<UMaterialInterface*>(OptedOutMID) : OptedOut);
	Population->SetColorVariationIntensity(1.f);
	TestTrue(TEXT("No MID created for opted-out MICs"), Foliage->GetMaterial(1) == OptedOut);
	TestEqual(TEXT("Getter returns 0 when no slot is driven"), Population->GetColorVariationIntensity(), 0.f);
	return true;
}

#endif
