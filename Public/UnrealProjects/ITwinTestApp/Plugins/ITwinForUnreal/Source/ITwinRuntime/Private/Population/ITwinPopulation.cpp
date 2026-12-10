/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinPopulation.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#include "Population/ITwinPopulation.h"
#include "Population/ITwinPopulation.inl"
#include "Population/ITwinPopulationWithPathExt.h"
#include <Clipping/ITwinClippingTool.h>
#include <Decoration/ITwinContentLibrarySettings.h>
#include <Helpers/WorldSingleton.h>
#include "ITwinPopulationFoliage.h"
#include <Math/UEMathConversion.h>


#include <Blueprint/WidgetLayoutLibrary.h>
#include <DrawDebugHelpers.h>
#include <Engine/StaticMesh.h>
#include <Engine/StaticMeshActor.h>
#include <EngineUtils.h> // for TActorIterator
#include <HttpModule.h>
#include <Interfaces/IHttpResponse.h>
#include <Kismet/GameplayStatics.h>
#include <Kismet/KismetSystemLibrary.h>
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MeshDescription.h"
#include <Misc/EngineVersionComparison.h>
#include <Policies/CondensedJsonPrintPolicy.h>
#include <Policies/PrettyJsonPrintPolicy.h>
#include <Serialization/JsonReader.h>
#include <Serialization/JsonWriter.h>
#include <Serialization/JsonSerializer.h>
#include <UObject/Package.h>


#include <Compil/BeforeNonUnrealIncludes.h>
#	include <BeHeaders/Compil/EnumSwitchCoverage.h>
#	include <SDK/Core/Tools/Assert.h>
#	include <SDK/Core/Tools/Log.h>
#	include <SDK/Core/Visualization/InstancesGroup.h>
#	include <SDK/Core/Visualization/InstancesManager.h>
#	include <string_view>
#	include <numeric>
#	include <array>
#include <Compil/AfterNonUnrealIncludes.h>


namespace ITwin::Clipping
{
	void ConfigureNewInstanceAsDisabled(const AdvViz::SDK::IInstancePtr& AVizInstance);
}

//---------------------------------------------------------------------------------------
// struct FITwinFoliageComponentHolder
//---------------------------------------------------------------------------------------

namespace
{
	bool RemovePopulationMeshInstances(UInstancedStaticMeshComponent& MeshComponent,
		const TArray<int32>& IndicesInReverseOrder)
	{
		if (auto* Foliage = Cast<UITwinInstancedStaticMeshComponent>(&MeshComponent))
		{
			// UE 5.6's legacy HISM proxy remaps sparse render indices twice when computing
			// visibility after removal. Unrelated instances can disappear until the async
			// tree build completes. Publish a compact tree before the next render update.
			// Suppress the automatic async build so we only build once per removal batch.
			const bool bAutoRebuild = Foliage->bAutoRebuildTreeOnInstanceChanges;
			Foliage->bAutoRebuildTreeOnInstanceChanges = false;
			const bool bRemoved = Foliage->RemoveInstances(IndicesInReverseOrder, true);
			Foliage->bAutoRebuildTreeOnInstanceChanges = bAutoRebuild;
			if (bRemoved)
			{
				Foliage->BuildTreeIfOutdated(/*Async*/false, /*ForceUpdate*/false);
			}
			return bRemoved;
		}
		return MeshComponent.RemoveInstances(IndicesInReverseOrder, true);
	}

	FString BuildPopulationLoadingErrorMessage(const FString& BaseMessage,
		const FString& AssetPath,
		int32 MeshIndex = -1)
	{
		FString Error = BaseMessage;
		if (MeshIndex >= 0)
		{
			Error += FString::Printf(TEXT(" (mesh index: %d)"), MeshIndex);
		}
		Error += FString::Printf(TEXT(" from %s"), *AssetPath);
		return Error;
	}
}

bool FITwinFoliageComponentHolder::InitWithMasterMesh(AITwinPopulation& PopulationActor,
	UStaticMesh* Mesh,
	const FString& AssetPath,
	int32 MeshIndex /*= -1*/)
{
	bool bInitSuccess = false;
	if (ensure(Mesh))
	{
		MasterMesh = Mesh;

		bInitSuccess = InitFoliageMeshComponent(PopulationActor, AssetPath, MeshIndex);

		for (int32 i = 0; i < Mesh->GetStaticMaterials().Num(); ++i)
		{
			InstancedMeshComponent->SetMaterial(i, Mesh->GetMaterial(i));
		}
	}
	else
	{
		FString const Error = BuildPopulationLoadingErrorMessage(
			TEXT("Failed to load master mesh"), AssetPath, MeshIndex);
		PopulationActor.AddLoadingError(Error);
		BE_LOGE("ContentHelper", TCHAR_TO_ANSI(*Error));
	}
	return bInitSuccess;
}

bool FITwinFoliageComponentHolder::InitFoliageMeshComponent(AITwinPopulation& PopulationActor,
	const FString& AssetPath,
	int32 MeshIndex /*= -1*/)
{
	bool bInitSuccess = false;
	if (!InstancedMeshComponent)
	{
		// There will be a very limited number of clipping primitives: simplify things (and avoid render
		// issues - ADO#1973505) by instantiating a more basic component. In the future, we could probably
		// get rid of UFoliageInstancedStaticMeshComponent totally, as we now activate Nanite, but this
		// has to be tested carefully... By the way, vehicles do *not* activate Nanite on the glass parts, so
		// we would need to test performance carefully with them.
		if (PopulationActor.IsClippingPrimitive())
		{
			InstancedMeshComponent = NewObject<UInstancedStaticMeshComponent>(&PopulationActor, UInstancedStaticMeshComponent::StaticClass());
			bIsFoliageComponent = false;
		}
		else
		{
			InstancedMeshComponent = NewObject<UITwinInstancedStaticMeshComponent>(&PopulationActor, UITwinInstancedStaticMeshComponent::StaticClass());
			bIsFoliageComponent = true;
		}
		if (InstancedMeshComponent)
		{
			InstancedMeshComponent->SetupAttachment(PopulationActor.K2_GetRootComponent());
			bInitSuccess = true;
		}
		else
		{
			FString const Error = BuildPopulationLoadingErrorMessage(
				TEXT("Failed to create instanced mesh component"), AssetPath, MeshIndex);
			PopulationActor.AddLoadingError(Error);
			BE_LOGE("ContentHelper", TCHAR_TO_ANSI(*Error));
		}
		//PopulationActor.SetRootComponent(InstancedMeshComponent.Get());
	}
	else
	{
		bInitSuccess = true; // already initialized
	}
	return bInitSuccess;
}

void FITwinFoliageComponentHolder::BeginPlay(AITwinPopulation& PopulationActor,
	int32 MeshIndex /*= -1*/)
{
	if (!InstancedMeshComponent)
	{
		InitFoliageMeshComponent(PopulationActor, PopulationActor.GetAssetPath(), MeshIndex);
	}
	if (InstancedMeshComponent && MasterMesh)
	{
		InstancedMeshComponent->RegisterComponent();

		// Set the mesh (the movable mobility is needed to avoid a warning
		// when playing in the editor).
		InstancedMeshComponent->SetMobility(EComponentMobility::Movable);
		InstancedMeshComponent->SetStaticMesh(MasterMesh.Get());
		InstancedMeshComponent->SetMobility(EComponentMobility::Static);

		InstancedMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		InstancedMeshComponent->SetEnableGravity(false);

		// Disable AO to get a better framerate (the unreal editor disables it
		// when instantiating a mesh with foliage)
		InstancedMeshComponent->bAffectDistanceFieldLighting = false;
	}
}

int32 FITwinFoliageComponentHolder::GetInstanceCount() const
{
	return InstancedMeshComponent ? InstancedMeshComponent->GetInstanceCount() : 0;
}

FBox FITwinFoliageComponentHolder::GetMasterMeshBoundingBox() const
{
	if (InstancedMeshComponent && InstancedMeshComponent->GetStaticMesh())
	{
		return InstancedMeshComponent->GetStaticMesh()->GetBoundingBox();
	}
	else
	{
		return FBox(); // return an invalid box
	}
}

FBoxSphereBounds FITwinFoliageComponentHolder::GetMasterMeshBounds() const
{
	if (MasterMesh)
	{
		return MasterMesh->GetBounds();
	}
	else
	{
		return {};
	}
}

bool FITwinFoliageComponentHolder::IsTreeFullyBuilt() const
{
	if (GetInstanceCount() == 0
		|| !(InstancedMeshComponent && InstancedMeshComponent->GetStaticMesh()))
	{
		return false;
	}
	if (bIsFoliageComponent)
	{
		return Cast<UITwinInstancedStaticMeshComponent const>(InstancedMeshComponent)->IsTreeFullyBuilt();
	}
	else
	{
		// For non-foliage components, we can consider the tree as fully built if the instanced mesh
		// component is valid and has a static mesh assigned.
		return true;
	}
}


//---------------------------------------------------------------------------------------
// class AITwinPopulation
//---------------------------------------------------------------------------------------
 
FInteractiveInstancePlacementEvent AITwinPopulation::InteractiveInstancePlacementEvent;

struct AITwinPopulation::FImpl
{
	std::shared_ptr<AdvViz::SDK::IInstancesManager> instancesManager_;
	// whether an interactive transformation is currently happening on this population.
	bool bBeingTransformed_ = false;
	// Error messages that occurred during the loading of this population (e.g. missing assets, etc.)
	TArray<FString> LoadingErrors;
	// Display name of the asset used to create this population.
	FString DisplayName;


	AdvViz::SDK::RefID GetGpId() const
	{
		return gpId_;
	}
	void SetInstancesGroup(AdvViz::SDK::IInstancesGroupPtr const& group)
	{
		instancesGroup_ = group;
		if (instancesGroup_)
		{
			auto gp = instancesGroup_->GetRAutoLock();
			gpId_ = gp->GetId();
		}
		else
			gpId_ = AdvViz::SDK::RefID::Invalid();
	}
	
	AdvViz::SDK::IInstancesGroupPtr const& GetInstancesGroup() const
	{
		return instancesGroup_;
	}

private:
	AdvViz::SDK::IInstancesGroupPtr instancesGroup_; // the group to which this population belongs
	AdvViz::SDK::RefID gpId_; // cached group id
};

namespace
{
	//! Creates an empty UStaticMesh with no geometry, but with a valid mesh description and section info map.
	UStaticMesh* CreateEmptyMesh(UObject* InOuter, FName InName)
	{
		TArray<FStaticMaterial> Materials;
		FStaticMeshComponentRecreateRenderStateContext RecreateRenderStateContext(FindObject<UStaticMesh>(InOuter, *InName.ToString()));
		auto StaticMesh = NewObject<UStaticMesh>(InOuter, InName, RF_Public | RF_Standalone);

		// Add one LOD for the base mesh
#if WITH_EDITOR
		StaticMesh->AddSourceModel();
#endif
#if WITH_EDITORONLY_DATA
		StaticMesh->CreateMeshDescription(0);
		//Set the Imported version before calling the build
	#if UE_VERSION_OLDER_THAN(5, 7, 0)
		StaticMesh->ImportVersion =
	#else
		StaticMesh->SetImportVersion
	#endif
			(EImportStaticMeshVersion::LastVersion);
#endif
		StaticMesh->SetStaticMaterials(Materials);
		StaticMesh->Build();
		StaticMesh->MarkPackageDirty();
		return StaticMesh;
	}
}

/* static */
AITwinPopulation* AITwinPopulation::CreatePopulation(const UObject* WorldContextObject, const FString& AssetPath, 
	const FString& ObjectPath,
	AVizInstancesManagerPtr const& AvizInstanceManager,
	AVizInstancesGroupPtr const& AvizInstanceGroup)
{
	// Spawn a new actor with a deferred call in order to be able
	// to set the static mesh before BeginPlay is called.
	FTransform SpawnTransform;
	AActor* NewActor = UGameplayStatics::BeginDeferredActorSpawnFromClass(
		WorldContextObject, AITwinPopulation::StaticClass(), SpawnTransform,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);

	AITwinPopulation* Population = Cast<AITwinPopulation>(NewActor);

	if (!Population)
	{
		return nullptr;
	}

	// Clipping primitive property must be set *before* creating the UE instanced mesh component
	if (AssetPath.Contains(TEXT("ClippingPlane")))
		Population->objectType = EITwinInstantiatedObjectType::ClippingPlane;
	else if (AssetPath.Contains(TEXT("ClippingBox")))
		Population->objectType = EITwinInstantiatedObjectType::ClippingBox;

	UStaticMesh* Mesh = GUsingNullRHI
		? CreateEmptyMesh(GetTransientPackage(), NAME_None)
		: LoadObject<UStaticMesh>(nullptr, *ObjectPath);
	if (Mesh)
	{
		FITwinFoliageComponentHolder& FoliageHolder = Population->FoliageComponents.AddDefaulted_GetRef();
		FoliageHolder.InitWithMasterMesh(*Population, Mesh, AssetPath);
	}
	else
	{
		// We now support Blueprint format, to handle groups of meshes (introduced to fix Nanite limitations,
		// as translucent materials cannot be rendered with Nanite, so we separate the opaque mesh parts from
		// the translucent ones, and save them as a blueprint).
		FString BPLoadPath = FString::Printf(TEXT("Blueprint'%s.%s_C'"), *ObjectPath, *FPaths::GetPathLeaf(ObjectPath));

		// from https://dev.epicgames.com/community/snippets/d5R/load-spawn-blueprint-actor-asset-from-c-w-o-prev-ref?locale=pt-br
		TSoftClassPtr<AActor> ActorBpClass = TSoftClassPtr<AActor>(FSoftObjectPath(BPLoadPath));

		// The actual loading.
		UClass* LoadedBpAsset = ActorBpClass.LoadSynchronous();
		if (!LoadedBpAsset)
		{
			BE_LOGE("ContentHelper", "Failed to load 3D Object from " << TCHAR_TO_ANSI(*AssetPath));
			return nullptr;
		}

		// (Optional, depends on how you continue using it)
		// Make sure GC doesn't steal it away from us, again
		LoadedBpAsset->AddToRoot();

		// From here on, it's business as usual, common actor spawning, just using the BP asset we loaded
		// above.
		FVector Loc = FVector::ZeroVector;
		FRotator Rot = FRotator::ZeroRotator;
		FActorSpawnParameters SpawnParams = FActorSpawnParameters();
		AActor* BP_Actor = WorldContextObject->GetWorld()->SpawnActor(LoadedBpAsset, &Loc, &Rot, SpawnParams);
		if (!BP_Actor)
		{
			BE_LOGE("ContentHelper", "Failed to spawn BP actor from " << TCHAR_TO_ANSI(*AssetPath));
			return nullptr;
		}
		TArray<UActorComponent*> BP_Meshes = BP_Actor->K2_GetComponentsByClass(UStaticMeshComponent::StaticClass());
		BE_LOGI("ContentHelper", "Loaded " << BP_Meshes.Num() << " meshes from " << TCHAR_TO_ANSI(*AssetPath));

		// Create foliage components from loaded meshes:
		for (int32 i = 0; i < BP_Meshes.Num(); ++i)
		{
			UStaticMeshComponent* MeshComp = Cast<UStaticMeshComponent>(BP_Meshes[i]);
			FITwinFoliageComponentHolder& FoliageHolder = Population->FoliageComponents.AddDefaulted_GetRef();
			FoliageHolder.InitWithMasterMesh(*Population, MeshComp->GetStaticMesh().Get(), AssetPath, i);
		}

		// Make sure the actor created at world's zero will not be visible (fortunately, this does not also
		// hide the meshes managed by the UHierarchicalInstancedStaticMeshComponent!)
		BP_Actor->SetActorHiddenInGame(true);
	}

	UGameplayStatics::FinishSpawningActor(NewActor, SpawnTransform);

	Population->SetInstancesManager(AvizInstanceManager);
	Population->SetInstancesGroup(AvizInstanceGroup);
	Population->SetObjectRef(TCHAR_TO_UTF8(*AssetPath));

	return Population;
}

/*static*/ void AITwinPopulation::EnableCollisions(UWorld* InWorld,
	std::optional<bool> EnableForObjectsOpt,
	std::optional<bool> EnableForClippingOpt)
{
	// If both options are not set, this is a no-op...
	if (!ensureMsgf(EnableForObjectsOpt || EnableForClippingOpt,
		TEXT("At least one of EnableForObjectsOpt or EnableForClippingOpt must be provided.")))
	{
		return;
	}

	if (!InWorld)
	{
		BE_LOGE("AITwinPopulation", "EnableCollisions: InWorld is null");
		return;
	}
	// Distinguish between cutout (clipping primitives) and other populations.
	ECollisionEnabled::Type const CollisionType_Standard = EnableForObjectsOpt.value_or(false)
		? ECollisionEnabled::QueryOnly
		: ECollisionEnabled::NoCollision;
	ECollisionEnabled::Type const CollisionType_Clipping = EnableForClippingOpt.value_or(false)
		? ECollisionEnabled::QueryOnly
		: ECollisionEnabled::NoCollision;
	for (TActorIterator<AITwinPopulation> It(InWorld); It; ++It)
	{
		if (It->IsClippingPrimitive())
		{
			if (EnableForClippingOpt)
				It->SetCollisionEnabled(CollisionType_Clipping);
		}
		else
		{
			if (EnableForObjectsOpt)
				It->SetCollisionEnabled(CollisionType_Standard);
		}
	}
}


AITwinPopulation::AITwinPopulation()
	: Impl(MakePimpl<FImpl>())
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	PrimaryActorTick.bTickEvenWhenPaused = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;

	SquareSideLength = 100000;
}

inline bool AITwinPopulation::CheckInstanceCount() const
{
	int32 InstCount_UE = -1;
	for (auto const& FoliageComp : FoliageComponents)
	{
		ensure(FoliageComp.InstancedMeshComponent);
		if (!ensureMsgf(InstCount_UE == -1 ||
			InstCount_UE == FoliageComp.GetInstanceCount(),
			TEXT("All foliage components should have the same number of instances.")))
		{
			return false;
		}
		InstCount_UE = FoliageComp.GetInstanceCount();
	}

	if (Impl->instancesManager_)
	{
		uint64_t InstCount_Aviz = Impl->instancesManager_->GetInstanceCountByObjectRef(decoObjectRef, Impl->GetGpId());
		if (!ensureMsgf((int32)InstCount_Aviz == InstCount_UE,
			TEXT("The UE and AdvViz::SDK population should have the same number of instances.")))
		{
			return false;
		}
	}

	return true;
}

FBox AITwinPopulation::GetMasterMeshBoundingBox() const
{
	FBox Box;
	for (auto const& FoliageComp : FoliageComponents)
	{
		Box += FoliageComp.GetMasterMeshBoundingBox();
	}
	return Box;
}

FBoxSphereBounds AITwinPopulation::GetMasterMeshBounds() const
{
	FBoxSphereBounds Bounds(ForceInit);
	bool bHasBounds = false;
	for (auto const& FoliageComp : FoliageComponents)
	{
		if (!FoliageComp.MasterMesh)
			continue;
		// Seed from actual geometry, not an uninitialized box or the world origin:
		// static population meshes need not be centered on their placement pivot.
		const FBoxSphereBounds MeshBounds = FoliageComp.GetMasterMeshBounds();
		Bounds = bHasBounds ? Bounds + MeshBounds : MeshBounds;
		bHasBounds = true;
	}
	return Bounds;
}

FString AITwinPopulation::GetAssetPath() const
{
	// Only valid after decoObjectRef is set.
	return UTF8_TO_TCHAR(decoObjectRef.c_str());
}

const FString& AITwinPopulation::GetAssetDisplayName() const
{
	return Impl->DisplayName;
}

const TArray<FString>& AITwinPopulation::GetLoadingErrors() const
{
	return Impl->LoadingErrors;
}

void AITwinPopulation::AddLoadingError(const FString& ErrorMessage)
{
	Impl->LoadingErrors.Add(ErrorMessage);
}

namespace
{
	struct UnrealInstanceInfo
	{
		FString name;
		FTransform transform;
		FVector colorShift;
	};

	const float convRGBToDouble = 0.003921568627450980f; // 1/255

	void UpdateAVizInstanceTransform(
		AdvViz::SDK::IInstancePtr& dstInstance, const FTransform& srcInstanceTransform)
	{
		const AdvViz::SDK::dmat3x4 m(FITwinMathConversion::UEtoSDK(srcInstanceTransform)); //LC: don't know exactly why but using a temporary variable removes warning C4686: 'FITwinMathConversion::UEtoSDK': possible change in behavior, change in UDT return calling convention 
		auto inst = dstInstance->GetAutoLock();
		inst->SetTransform(m);
	}

	void UpdateAVizInstanceColorShift(
		AdvViz::SDK::IInstancePtr& dstInstance, const FVector& srcColorShift)
	{
		AdvViz::SDK::float3 color = { (srcColorShift.X + 0.5), (srcColorShift.Y + 0.5), (srcColorShift.Z + 0.5) };
		auto inst = dstInstance->GetAutoLock();
		inst->SetColorShift(color);
	}

	void UpdateAVizInstance(
		AdvViz::SDK::IInstancePtr& dstInstance, const UnrealInstanceInfo& srcInstance,
		AITwinPopulation* OwnerPopulation)
	{
		UpdateAVizInstanceTransform(dstInstance, srcInstance.transform);
		UpdateAVizInstanceColorShift(dstInstance, srcInstance.colorShift);
		auto inst = dstInstance->GetAutoLock();
		inst->SetName(TCHAR_TO_UTF8(*srcInstance.name));
		if (FITwinInstance* ueInst = AdvViz::SDK::Tools::DynamicCast<FITwinInstance>(inst.GetPtr()))
		{
			ueInst->population_ = OwnerPopulation;
		}
	}

	void UpdateUnrealInstance(
		UnrealInstanceInfo& dstInstance, const AdvViz::SDK::IInstance& srcInstance)
	{
		using namespace AdvViz::SDK;
		const dmat3x4& srcMat = srcInstance.GetTransform();
		dstInstance.transform =	FITwinMathConversion::SDKtoUE(srcMat);
		
		if (srcInstance.GetColorShift().has_value())
		{
			AdvViz::SDK::float3 color = srcInstance.GetColorShift().value();
			dstInstance.colorShift.X = color[0] - 0.5;
			dstInstance.colorShift.Y = color[1] - 0.5;
			dstInstance.colorShift.Z = color[2] - 0.5;
		}

		dstInstance.name = FString(srcInstance.GetName().c_str());
	}
}


AdvViz::SDK::IInstancePtr AITwinPopulation::GetAVizInstance(int32 instanceIndex) const
{
	auto gp = Impl->GetInstancesGroup()->GetRAutoLock();
	const AdvViz::SDK::SharedInstVect& instances = Impl->instancesManager_->GetInstancesByObjectRef(decoObjectRef, gp->GetId());
	if (instanceIndex >= 0 && instanceIndex < instances.size())
	{
		return instances[instanceIndex];
	}
	return {};
}

bool AITwinPopulation::IsTreeFullyBuilt() const
{
	if (FoliageComponents.IsEmpty())
	{
		return false;
	}
	for (auto const& FoliageComp : FoliageComponents)
	{
		if (!FoliageComp.IsTreeFullyBuilt())
		{
			return false;
		}
	}
	return true;
}

bool AITwinPopulation::ToggleAutoRebuildTree(std::optional<bool> const& bSuspendAutoRebuildOpt /*= std::nullopt*/)
{
	if (FoliageComponents.IsEmpty())
	{
		return false;
	}
	if (!FoliageComponents[0].bIsFoliageComponent)
	{
		return false;
	}
	UFoliageInstancedStaticMeshComponent* Foliage0 = Cast<UFoliageInstancedStaticMeshComponent>(FoliageComponents[0].InstancedMeshComponent.Get());
	bool const bPreviousValue = Foliage0->bAutoRebuildTreeOnInstanceChanges;
	bool const bNewValue = bSuspendAutoRebuildOpt.value_or(!bPreviousValue);
	for (auto& FoliageComp : FoliageComponents)
	{
		BE_ASSERT(FoliageComp.bIsFoliageComponent);
		UFoliageInstancedStaticMeshComponent* Foliage =
			Cast<UFoliageInstancedStaticMeshComponent>(FoliageComp.InstancedMeshComponent.Get());

		// All foliage components should have the same value...
		BE_ASSERT(bPreviousValue == Foliage->bAutoRebuildTreeOnInstanceChanges);

		Foliage->bAutoRebuildTreeOnInstanceChanges = bNewValue;

		if (bNewValue)
		{
			// When re-enabling automatic rebuild, we should also invalidate tree if needed.
			Foliage->BuildTreeIfOutdated(/*Async*/true, /*ForceUpdate*/false);
		}
	}
	return bPreviousValue;
}

AITwinPopulation::FAutoRebuildTreeDisabler::FAutoRebuildTreeDisabler(AITwinPopulation& InPopulation)
	: Population(&InPopulation)
{
	bAutoRebuildTreeOnInstanceChanges_Old = InPopulation.ToggleAutoRebuildTree(false);
}

AITwinPopulation::FAutoRebuildTreeDisabler::~FAutoRebuildTreeDisabler()
{
	if (Population.IsValid())
	{
		Population->ToggleAutoRebuildTree(bAutoRebuildTreeOnInstanceChanges_Old);
	}
}

bool AITwinPopulation::IsBeingInteractivelyTransformed() const
{
	return Impl->bBeingTransformed_;
}

void AITwinPopulation::SetBeingInteractivelyTransformed(bool bBeingTransformed)
{
	Impl->bBeingTransformed_ = bBeingTransformed;
}

AITwinPopulation::FInteractiveTransformationScope::FInteractiveTransformationScope(AITwinPopulation& InPopulation)
	: FAutoRebuildTreeDisabler(InPopulation)
	, bBeingTransformed_Old(InPopulation.IsBeingInteractivelyTransformed())
{
	InPopulation.SetBeingInteractivelyTransformed(true);
}

AITwinPopulation::FInteractiveTransformationScope::~FInteractiveTransformationScope()
{
	if (Population.IsValid())
	{
		Population->SetBeingInteractivelyTransformed(bBeingTransformed_Old);
	}
}

FTransform AITwinPopulation::GetInstanceTransform(int32 instanceIndex) const
{
	FTransform instTM;

	if (instanceIndex >= 0 && instanceIndex < GetNumberOfInstances())
	{
		FoliageComponents[0].InstancedMeshComponent->GetInstanceTransform(instanceIndex, instTM, true);
	}

	return instTM;
}

void AITwinPopulation::NotifyClippingToolOfTransform(int32 instanceIndex, bool bTriggeredFromITS /*= false*/)
{
	if (IsClippingPrimitive())
	{
		// Notify the Clipping Tool.
		auto ClippingActor = TWorldSingleton<AITwinClippingTool>().Get(GetWorld());
		if (ensure(ClippingActor))
		{
			ClippingActor->OnClippingInstanceModified(objectType, instanceIndex, bTriggeredFromITS);
		}
	}
}

void AITwinPopulation::SetInstanceTransform(int32 instanceIndex, const FTransform& tm,
	bool bTriggeredFromITS /*= false*/)
{
	if (SetInstanceTransformUEOnly(instanceIndex, tm))
	{
		const AdvViz::SDK::SharedInstVect& instances = Impl->instancesManager_->GetInstancesByObjectRef(decoObjectRef, Impl->GetGpId());
		if (instanceIndex < instances.size())
		{
			AdvViz::SDK::IInstancePtr instPtr = instances[instanceIndex]; 
			UpdateAVizInstanceTransform(instPtr, tm);
			auto inst = instPtr->GetAutoLock();
			inst->SetShouldSave(true);
		}

		// Notify the Clipping Tool if this is a clipping primitive. This must be called *after* the AdvViz
		// instance is updated, as the Clipping Tool will read the instance transform from the AdvViz
		// instance.
		NotifyClippingToolOfTransform(instanceIndex, bTriggeredFromITS);
	}
}

void AITwinPopulation::MarkFoliageRenderStateDirty()
{
	for (auto& FoliageComp : FoliageComponents)
	{
		FoliageComp.InstancedMeshComponent->MarkRenderStateDirty();
	}
}

FBox AITwinPopulation::GetInstanceBoundingBox(int32 instanceIndex) const
{
	FBox Box;
	if (ensure(instanceIndex >= 0 && instanceIndex < GetNumberOfInstances()))
	{
		const FTransform InstTransform = GetInstanceTransform(instanceIndex);
		for (auto const& FoliageComp : FoliageComponents)
		{
			if (FoliageComp.InstancedMeshComponent)
			{
				Box += FoliageComp.GetMasterMeshBoundingBox().TransformBy(InstTransform);
			}
		}
	}
	return Box;
}

FVector AITwinPopulation::GetInstanceColorVariation(int32 instanceIndex) const
{
	FVector instColVar(0.5);

	if (instanceIndex >= 0 && instanceIndex < GetNumberOfInstances())
	{
		float const* colorVar = nullptr;
		auto const* meshComp(FoliageComponents[0].InstancedMeshComponent.Get());
		BE_ASSERT(meshComp->NumCustomDataFloats == NUM_CUSTOM_FLOATS_PER_INSTANCE);
		if (meshComp->NumCustomDataFloats >= 3)
		{
			colorVar = &meshComp->PerInstanceSMCustomData[instanceIndex * NUM_CUSTOM_FLOATS_PER_INSTANCE];
		}
		if (colorVar)
		{
			instColVar.X = colorVar[0];
			instColVar.Y = colorVar[1];
			instColVar.Z = colorVar[2];
		}
	}

	return instColVar;
}

void AITwinPopulation::SetInstanceColorVariation(int32 instanceIndex, const FVector& v)
{
	if (SetInstanceColorVariationUEOnly(instanceIndex, v))
	{
		const AdvViz::SDK::SharedInstVect& instances = Impl->instancesManager_->GetInstancesByObjectRef(decoObjectRef, Impl->GetGpId());
		if (instanceIndex < instances.size())
		{
			AdvViz::SDK::IInstancePtr instPtr = instances[instanceIndex]; 
			UpdateAVizInstanceColorShift(instPtr, v);
			auto inst = instPtr->GetAutoLock();
			inst->SetShouldSave(true);
		}
	}
}

void AITwinPopulation::SetSelectedInstanceIndex(int32 InstanceIndex)
{
	// For now, we only handle one selected instance at a given time.
	if (this->SelectedInstanceIndex == InstanceIndex)
		return;
	if (HasSelectedInstance())
	{
		// The previously selected instance is no longer selected.
		SetInstanceSelectedUEOnly(this->SelectedInstanceIndex, false);
		this->SelectedInstanceIndex = INDEX_NONE;
	}
	if (InstanceIndex != INDEX_NONE
		&& ensure(SetInstanceSelectedUEOnly(InstanceIndex, true)))
	{
		this->SelectedInstanceIndex = InstanceIndex;
	}
}

void AITwinPopulation::SetHoveredInstanceIndex(int32 InstanceIndex)
{
	// For now, we only handle one hovered instance at a given time.
	if (this->HoveredInstanceIndex == InstanceIndex)
		return;
	if (HasHoveredInstance())
	{
		// The previously hovered instance is no longer hovered (but could still be selected).
		SetInstanceSelectionFloatValue(this->HoveredInstanceIndex,
			this->SelectedInstanceIndex == this->HoveredInstanceIndex ? 1.0f : 0.0f);
		this->HoveredInstanceIndex = INDEX_NONE;
	}
	if (InstanceIndex != INDEX_NONE
		&& ensure(SetInstanceSelectionFloatValue(InstanceIndex,
			this->SelectedInstanceIndex == InstanceIndex ? 1.0f : 0.5f)))
	{
		this->HoveredInstanceIndex = InstanceIndex;
	}
}

void AITwinPopulation::ResetSelectionAndHovering()
{
	if (HasSelectedInstance())
	{
		SetSelectedInstanceIndex(INDEX_NONE);
	}
	if (HasHoveredInstance())
	{
		SetHoveredInstanceIndex(INDEX_NONE);
	}
}

AdvViz::SDK::RefID AITwinPopulation::GetInstanceRefId(int32 instanceIndex) const
{
	if (instanceIndex >= 0 && instanceIndex < GetNumberOfInstances())
	{
		const AdvViz::SDK::SharedInstVect& instances =
			Impl->instancesManager_->GetInstancesByObjectRef(decoObjectRef, Impl->GetGpId());
		if (ensure(instanceIndex < instances.size()))
		{
			AdvViz::SDK::IInstancePtr instPtr = instances[instanceIndex];
			auto inst = instPtr->GetRAutoLock();
			return inst->GetRefId();
		}
	}
	return AdvViz::SDK::RefID::Invalid();
}

int32 AITwinPopulation::GetInstanceIndexFromRefId(const AdvViz::SDK::RefID& refId) const
{
	if (Impl->instancesManager_ && Impl->GetInstancesGroup())
	{
		const AdvViz::SDK::SharedInstVect& instances =
			Impl->instancesManager_->GetInstancesByObjectRef(decoObjectRef, Impl->GetGpId());
		auto it = std::find_if(instances.begin(), instances.end(),
			[&refId](auto&& instPtr) { auto inst = instPtr->GetRAutoLock(); return inst->GetRefId() == refId; });
		if (it != instances.end())
		{
			return static_cast<int32>(std::distance(instances.begin(), it));
		}
	}
	return INDEX_NONE;
}

namespace
{
	struct RgbColor
	{
		int r,g,b;
		float metallic;
	};

	std::array<RgbColor, 125> carColors // from LumenRT
	{{
		{0, 0, 0,0.0}, {0, 0, 0,0.0}, {0, 0, 0,0.0}, {0, 0, 0,0.0}, {0, 0, 0,0.0}, {0, 0, 0,0.0}, {102, 86, 81,0.0},
		{12, 12, 12,1.0}, {12, 12, 12,1.0}, {12, 12, 12,1.0}, {35, 35, 35,1.0}, {35, 35, 35,1.0}, {255, 221, 188,0.0},
		{35, 35, 35,1.0}, {150, 150, 150,0.0}, {150, 150, 150,0.0}, {150, 150, 150,0.0}, {255, 216, 178,0.0},
		{150, 150, 150,0.0}, {105, 105, 105,0.0}, {105, 105, 105,0.0}, {105, 105, 105,0.0}, {239, 219, 229,0.0},
		{105, 105, 105,0.0}, {105, 105, 105,0.0}, {14, 10, 6,0.0}, {14, 10, 6,0.0}, {14, 10, 6,0.0}, {65, 24, 10,0.0},
		{229, 229, 229,0.0}, {229, 229, 229,0.0}, {229, 229, 229,0.0}, {229, 229, 229,0.0}, {132, 87, 71, 0.0},
		{58, 58, 58,0.0}, {58, 58, 58,0.0}, {58, 58, 58,0.0}, {58, 58, 58,0.0}, {47, 42, 28,0.0}, {4, 21, 5,0.0},
		{91, 102, 81,0.0},{150, 150, 150,0.0}, {150, 150, 150,0.0}, {150, 150, 150,0.0}, {20, 10, 0,0.0},
		{105, 105, 105,0.0}, {105, 105, 105,0.0}, {105, 105, 105,0.0}, {105, 105, 105,0.0}, {204, 153, 0,0.0},
		{105, 105, 105,0.0}, {14, 10, 6,0.0}, {14, 10, 6,0.0}, {91, 102, 81,0.0}, {7, 17, 13,0.0}, {204, 183, 163,0.0},
		{12, 12, 12,1.0}, {12, 12, 12,1.0}, {35, 35, 35,1.0}, {35, 35, 35,1.0}, {35, 35, 35,1.0}, {255, 152, 50,0.0},
		{150, 150, 150,0.0}, {150, 150, 150,0.0}, {150, 150, 150,0.0}, {150, 150, 150,0.0}, {123, 83, 49,0.0},
		{105, 105, 105,0.0}, {105, 105, 105,0.0}, {105, 105, 105,0.0}, {105, 105, 105,0.0}, {30, 11, 0,0.0},
		{105, 105, 105,0.0}, {14, 10, 6,0.0}, {14, 10, 6,0.0}, {12, 12, 12,1.0}, {12, 12, 12,1.0}, {204, 183, 122,0.0},
		{12, 12, 12,1.0}, {35, 35, 35,1.0}, {35, 35, 35,1.0}, {35, 35, 35,1.0}, {150, 150, 150,0.0}, {102, 81, 81,0.0},
		{150, 150, 150,0.0}, {150, 150, 150,0.0}, {105, 105, 105,0.0}, 	{105, 105, 105,0.0}, {228, 218, 194,0.0},
		{30, 10, 30, 0.0}, {14, 10, 6,0.0}, {14, 10, 6,0.0}, {14, 10, 6, 0.0}, {229, 229, 229, 0.0}, {209, 228, 194,0.0},
		{229, 229, 229,0.0}, {229, 229, 229,0.0}, {229, 229, 229,0.0}, {58, 58, 58,0.0}, {68, 7, 7,0.0}, {19, 2, 0,0.0},
		{58, 58, 58,0.0}, {58, 58, 58,0.0}, {58, 58, 58,0.0}, {47, 42, 28,0.0}, {91, 102, 81,0.0}, {51, 0, 0,0.0},
		{91, 102, 81,0.0}, {7, 17, 13,0.0}, {4, 22, 56,0.0}, {60, 94, 133,0.0}, {33, 49, 79,0.0}, {127, 0, 1,0.0},
		{6, 47, 105,0.0}, {7, 10, 33,0.0}, {9, 9, 15,0.0}, {40, 102, 102,0.0}, {126, 160, 177,0.0}, {127, 0, 1,0.0},
		{28, 20, 12,0.0}, {28, 20, 12,0.0}, {51, 106, 56,0.0}, {15, 50, 31,0.0}, {102, 0, 0,0.0}
	}};
}

/*static*/ FVector AITwinPopulation::GetRandomColorShift(const EITwinInstantiatedObjectType type)
{
	FVector colorShift(0.0, 0.0, 0.0);
	if (type == EITwinInstantiatedObjectType::Vehicle)
	{
		int32 index = FMath::RandRange((int32)0, (int32)(carColors.size() - 1));
		const RgbColor& color = carColors[index];
		colorShift.X = color.r * convRGBToDouble - 0.5;
		colorShift.Y = color.g * convRGBToDouble - 0.5;
		colorShift.Z = color.b * convRGBToDouble - 0.5;
	}
	else if (type == EITwinInstantiatedObjectType::Vegetation
		|| type == EITwinInstantiatedObjectType::ClippingBox
		|| type == EITwinInstantiatedObjectType::ClippingPlane)
	{
	}
	else
	{
		colorShift.X = FMath::RandRange(-0.5, 0.5);
		colorShift.Y = FMath::RandRange(-0.5, 0.5);
		colorShift.Z = FMath::RandRange(-0.5, 0.5);
	}
	return colorShift;
}

void AITwinPopulation::FinalizeAddedInstance(int32 instIndex, const FTransform* FinalTransform /*= nullptr*/,
	const AdvViz::SDK::RefID* EnforcedRefID /*= nullptr*/)
{
	if (EnforcedRefID
		&& ensureMsgf(GetInstanceIndexFromRefId(*EnforcedRefID) == INDEX_NONE,
					TEXT("cannot have duplicated ref ID!")))
	{
		auto AVizInstPtr = GetAVizInstance(instIndex);
		if (ensure(AVizInstPtr))
		{
			auto AVizInst = AVizInstPtr->GetAutoLock();
			AVizInst->SetRefId(*EnforcedRefID);
		}
	}
	if (IsClippingPrimitive())
	{
		// Notify the Clipping Tool.
		auto ClippingActor = TWorldSingleton<AITwinClippingTool>().Get(GetWorld());
		if (ensure(ClippingActor))
		{
			ClippingActor->OnClippingInstanceAdded(this, objectType, instIndex);
		}
	}
	if (FinalTransform)
	{
		SetInstanceTransform(instIndex, *FinalTransform);
	}
}


int32 AITwinPopulation::AddInstance(const FTransform& Transform, EAddInstanceContext Context /*= Default*/)
{
	// This function is used for the manual addition of a single instance.
	// The current position will be used later for the automatic filling of
	// a square with instances if the user changes their number. This is 
	// temporary for testing, before we have a better manner to do this...
	SquareCenter = Transform.GetLocation();

	// Create a local UnrealInstanceInfo
	UnrealInstanceInfo ueInstanceInfo;
	if (Context == EAddInstanceContext::LoadScene)
	{
		// When loading a scene, we need to keep the transform as it is, without applying the base transform,
		// which has *already* been applied upon creation, in an earlier session.
		ueInstanceInfo.transform = Transform;
	}
	else
	{
		ueInstanceInfo.transform = BaseTransform * Transform;
	}
	static FVector colorShift(0.0, 0.0, 0.0);
	if (Context != EAddInstanceContext::Copy)
		colorShift = GetRandomColorShift(objectType);
	ueInstanceInfo.colorShift = colorShift;
	ueInstanceInfo.name = TEXT("inst");

	// Add an UE instance and apply the transform and color shift
	int32 instIndex = INDEX_NONE;
	for (auto& FoliageComp : FoliageComponents)
	{
		auto* meshComp(FoliageComp.InstancedMeshComponent.Get());
		int32 instIndexInUE = meshComp->AddInstance(ueInstanceInfo.transform, false);
		ensure(instIndex == INDEX_NONE || instIndex == instIndexInUE);
		instIndex = instIndexInUE;

		CheckNumCustomDataFloats(*meshComp);
		meshComp->SetCustomDataValue(instIndex, 0, ueInstanceInfo.colorShift.X);
		meshComp->SetCustomDataValue(instIndex, 1, ueInstanceInfo.colorShift.Y);
		meshComp->SetCustomDataValue(instIndex, 2, ueInstanceInfo.colorShift.Z);
		meshComp->SetCustomDataValue(instIndex, CUSTOM_FLOAT_SELECTION_INDEX,	0.f);
		meshComp->SetCustomDataValue(instIndex, CUSTOM_FLOAT_OPACITY_INDEX,		1.f);
	}
	if (instIndex == INDEX_NONE)
	{
		ensureMsgf(false, TEXT("no instance added"));
		return INDEX_NONE;
	}

	auto gp = Impl->GetInstancesGroup()->GetRAutoLock();
	// Add the same instance in the manager of the SDK core.
	// It must be done before FinalizeAddedInstance, as we need the RefID for the influence mapping in the
	// MPC (see FITwinClippingModelGroups).
	auto AvizInstance = Impl->instancesManager_->AddInstance(decoObjectRef, gp->GetId());

	if (IsClippingPrimitive() && (Context == EAddInstanceContext::Default
								|| Context == EAddInstanceContext::LoadScene))
	{
		// Perform additional operations for the clipping tool.
		FinalizeAddedInstance(instIndex);
	}

	if (AvizInstance)
	{
		UpdateAVizInstance(AvizInstance, ueInstanceInfo, this);
	}
	if (Context == EAddInstanceContext::Default)
	{
		SignalInstanceCreation( UTF8_TO_TCHAR(GetObjectRef().c_str()));
	}

	// For cutout primitives, we notify the clipping tool now, to add the splines used to visualize the edges
	// - but we disable the effect to make it easier for the user to see where he is placing the cube/plane.
	if (Context == EAddInstanceContext::InteractivePlacement && IsClippingPrimitive())
	{
		if (AvizInstance)
		{
			ITwin::Clipping::ConfigureNewInstanceAsDisabled(AvizInstance);
		}
		FinalizeAddedInstance(instIndex);
	}
	return instIndex;
}

void AITwinPopulation::UpdateInstanceIndicesAfterRemoval(std::vector<int32_t> const& IndicesInReversedOrder,
														 AdvViz::SDK::RefID const& GroupId,
														 bool bHasUsedRemoveAtSwap)
{
	if (bHasUsedRemoveAtSwap)
	{
		// When using removed with swap pattern, the indices are updated from the manager, through calls to
		// IInstance::#OnIndexChanged.
	}
	else if (!IndicesInReversedOrder.empty())
	{
		const AdvViz::SDK::SharedInstVect& instances = Impl->instancesManager_->GetInstancesByObjectRef(decoObjectRef, GroupId);
		for (size_t i = IndicesInReversedOrder.back(); i < instances.size(); ++i)
		{
			AdvViz::SDK::IInstancePtr instPtr = instances[i];
			auto inst = instPtr->GetAutoLock();
			if (FITwinInstance* ueInst = AdvViz::SDK::Tools::DynamicCast<FITwinInstance>(inst.GetPtr()))
			{
				ueInst->instanceIndex_ = i;
			}
		}
	}
	BE_ASSERT(CheckInstanceIndices(GroupId));
	BE_ASSERT(CheckInstanceCount());
}

bool AITwinPopulation::CheckInstanceIndices(AdvViz::SDK::RefID const& GroupId) const
{
	const AdvViz::SDK::SharedInstVect& instances = Impl->instancesManager_->GetInstancesByObjectRef(decoObjectRef, GroupId);
	for (size_t i = 0; i < instances.size(); ++i)
	{
		AdvViz::SDK::IInstancePtr instPtr = instances[i];
		auto inst = instPtr->GetRAutoLock();
		if (FITwinInstance const* ueInst = AdvViz::SDK::Tools::DynamicCast<FITwinInstance const>(inst.GetPtr()))
		{
			BE_ASSERT(ueInst->population_ == this);
			if (static_cast<size_t>(ueInst->instanceIndex_) != i)
			{
				return false;
			}
		}
	}
	return true;
}

void AITwinPopulation::SignalInstanceCreation(const FString& decoObjectRef)
{
  InteractiveInstancePlacementEvent.Broadcast(decoObjectRef);
}

void AITwinPopulation::RemoveInstance(int32 instIndex)
{
	AITwinClippingTool* ClippingActor = IsClippingPrimitive()
		? TWorldSingleton<AITwinClippingTool>().Get(GetWorld()) : nullptr;
	if (ClippingActor)
	{
		// 2 notifications are needed in some cases: *before* and *after* the actual removal:
		// - before the event so that we can notify anyone with valid RefID
		// - after the event to let the cutout manager reconstruct its list of cutouts.
		ClippingActor->BeforeRemoveClippingInstances(objectType, { instIndex });
	}

	// Clear selection/hover if any instance is removed (even if the removed instance is not selected, as the
	// removal might modify indices...)
	if (instIndex >= 0)
	{
		ResetSelectionAndHovering();
	}

	bool bValidIndex = false;
	std::optional<bool> UseRemoveAtSwapOpt;
	if (instIndex >= 0)
	{
		for (auto& FoliageComp : FoliageComponents)
		{
			if (instIndex < FoliageComp.GetInstanceCount())
			{
				RemovePopulationMeshInstances(*FoliageComp.InstancedMeshComponent, { instIndex });

				const bool bMeshSupportsRemoveSwap = FoliageComp.InstancedMeshComponent->SupportsRemoveSwap();
				BE_ASSERT(!UseRemoveAtSwapOpt || UseRemoveAtSwapOpt.value() == bMeshSupportsRemoveSwap);
				UseRemoveAtSwapOpt = bMeshSupportsRemoveSwap;

				bValidIndex = true;
			}
		}
	}

	if (!bValidIndex)
		return;

	const bool bUseRemoveAtSwap = UseRemoveAtSwapOpt.value_or(false);

	if (ClippingActor)
	{
		// Second notification for the Clipping Tool.
		ClippingActor->OnClippingInstancesRemoved(objectType, { instIndex }, bUseRemoveAtSwap);
	}

	auto gp = Impl->GetInstancesGroup()->GetRAutoLock();

	std::vector<int32_t> indices;
	indices.push_back(instIndex);
	Impl->instancesManager_->RemoveInstancesByObjectRef(decoObjectRef, gp->GetId(),
		indices, bUseRemoveAtSwap);

	UpdateInstanceIndicesAfterRemoval(indices, gp->GetId(), bUseRemoveAtSwap);
}

void AITwinPopulation::RemoveInstances(TArray<int32>& InstanceIndices)
{
	if (InstanceIndices.IsEmpty())
		return;

	// Sort in decreasing order.
	InstanceIndices.Sort([](const int32& a, const int32& b) { return a > b; } );

	AITwinClippingTool* ClippingActor = IsClippingPrimitive()
		? TWorldSingleton<AITwinClippingTool>().Get(GetWorld()) : nullptr;
	if (ClippingActor)
	{
		// Same remark as for #RemoveInstance: two-step notification
		ClippingActor->BeforeRemoveClippingInstances(objectType, InstanceIndices);
	}

	// Clear selection/hover if any instance is removed.
	ResetSelectionAndHovering();

	std::optional<bool> UseRemoveAtSwapOpt;
	for (auto& FoliageComp : FoliageComponents)
	{
		RemovePopulationMeshInstances(*FoliageComp.InstancedMeshComponent, InstanceIndices);

		const bool bMeshSupportsRemoveSwap = FoliageComp.InstancedMeshComponent->SupportsRemoveSwap();
		BE_ASSERT(!UseRemoveAtSwapOpt || UseRemoveAtSwapOpt.value() == bMeshSupportsRemoveSwap);
		UseRemoveAtSwapOpt = bMeshSupportsRemoveSwap;
	}

	const bool bUseRemoveAtSwap = UseRemoveAtSwapOpt.value_or(false);

	if (ClippingActor)
	{
		// Second notification for the Clipping Tool.
		ClippingActor->OnClippingInstancesRemoved(objectType, InstanceIndices, bUseRemoveAtSwap);
	}

	std::vector<int32_t> indices;
	indices.reserve((size_t)InstanceIndices.Num());
	for (auto const& ind : InstanceIndices)
	{
		indices.push_back(ind);
	}

	Impl->instancesManager_->RemoveInstancesByObjectRef(decoObjectRef, Impl->GetGpId(),
		indices, bUseRemoveAtSwap);

	UpdateInstanceIndicesAfterRemoval(indices, Impl->GetGpId(), bUseRemoveAtSwap);
}

void AITwinPopulation::OnInstanceRestored(const AdvViz::SDK::RefID& restoredID)
{
	if (Impl->instancesManager_ && Impl->GetInstancesGroup())
	{
		Impl->instancesManager_->OnInstancesRestored(decoObjectRef, Impl->GetGpId(),
			{ restoredID });
	}
}

void AITwinPopulation::UpdateInstancesFromAVizToUE()
{
	const AdvViz::SDK::SharedInstVect& instances = Impl->instancesManager_->GetInstancesByObjectRef(decoObjectRef, Impl->GetGpId());

	AITwinClippingTool* ClippingTool = nullptr;
	if (IsClippingPrimitive())
	{
		ClippingTool = TWorldSingleton<AITwinClippingTool>().Get(GetWorld());
		if (ensure(ClippingTool) && !ClippingTool->AllowLoadingLegacyInstances())
		{
			// Skip legacy cutout instances if they were already converted to to Scene API.
			// No need to delete them from the data base: just remove them from the manager.
			Impl->instancesManager_->SetInstanceCountByObjectRef(decoObjectRef, Impl->GetGpId(), 0);
			return;
		}
	}

	const size_t numInst = instances.size();
	TArray<FTransform> instancesTM;
	instancesTM.SetNum(numInst);
	TArray<float> instancesColorVar;
	instancesColorVar.SetNum(numInst*3);

	for (size_t i = 0; i < numInst; ++i)
	{
		AdvViz::SDK::IInstancePtr instPtr = instances[i];
		auto instLock = instPtr->GetAutoLock();
		if (FITwinInstance* ueInst = AdvViz::SDK::Tools::DynamicCast<FITwinInstance>(instLock.GetPtr()))
		{
			ueInst->population_ = this;
			ueInst->instanceIndex_ = i;
		}

		UnrealInstanceInfo ueInstInfo;

		UpdateUnrealInstance(ueInstInfo, *instLock);
		instancesTM[i] = ueInstInfo.transform;

		instancesColorVar[i*3] = ueInstInfo.colorShift.X;
		instancesColorVar[i*3 + 1] = ueInstInfo.colorShift.Y;
		instancesColorVar[i*3 + 2] = ueInstInfo.colorShift.Z;
	}

	for (auto& FoliageComp : FoliageComponents)
	{
		auto* meshComp(FoliageComp.InstancedMeshComponent.Get());

		meshComp->AddInstances(instancesTM, false);

		// Set the custom data for color variations and selection
		CheckNumCustomDataFloats(*meshComp);
		for (size_t i = 0; i < numInst; ++i)
		{
			meshComp->SetCustomData(i, MakeArrayView(&instancesColorVar[i*3], 3));
			meshComp->SetCustomDataValue(i, CUSTOM_FLOAT_SELECTION_INDEX, 0.f);
			meshComp->SetCustomDataValue(i, CUSTOM_FLOAT_OPACITY_INDEX, 1.f);
		}

		meshComp->MarkRenderStateDirty();

		// Clear the selection to avoid an UE cash when removing instances
		meshComp->ClearInstanceSelection();
	}

	if (GetExtension<FITwinPopulationWithPathExt>())
	{
		SetActorTickEnabled(true);
	}
	else
	{
		SetActorTickEnabled(false);
	}

	if (IsClippingPrimitive())
	{
		// Cutout proxies are initially hidden (only made visible when the cutout tool is activated).
		SetHiddenInGame(true);

		// Notify the Clipping Tool.
		if (ensure(ClippingTool))
		{
			ClippingTool->OnClippingInstancesLoaded(this, true /*bUpdateEffectInfos*/);
		}
	}

	BE_ASSERT(CheckInstanceCount());
}

std::shared_ptr<AdvViz::SDK::IInstancesManager> const& AITwinPopulation::GetInstanceManager() const
{
	return Impl->instancesManager_;
}

void AITwinPopulation::SetInstancesManager(AVizInstancesManagerPtr const& instManager)
{
	Impl->instancesManager_ = instManager;
}

AdvViz::SDK::IInstancesGroupPtr const& AITwinPopulation::GetInstancesGroup() const
{
	return Impl->GetInstancesGroup();
}

void AITwinPopulation::SetInstancesGroup(AVizInstancesGroupPtr const& instGroup)
{
	Impl->SetInstancesGroup(instGroup);
}

void AITwinPopulation::SetObjectRef(const std::string& objRef)
{
	decoObjectRef = objRef;

	// Component Center names are user supplied and may contain category keywords.
	// Infer the type only from the asset path, retaining the full reference for loading.
	std::string_view assetRef(objRef);
	if (assetRef.starts_with("/CC/"))
	{
		const auto gamePos = assetRef.find("/Game/");
		if (gamePos != std::string_view::npos)
			assetRef.remove_prefix(gamePos);
	}

	if (assetRef.find("Character") != std::string_view::npos)
	{
		objectType = EITwinInstantiatedObjectType::Character;
	}
	else if (assetRef.find("Vehicle") != std::string_view::npos ||
			 assetRef.find("Construction") != std::string_view::npos)
	{
		if (assetRef.find("Crane") != std::string_view::npos)
		{
			objectType = EITwinInstantiatedObjectType::Crane;
		}
		else
		{
			objectType = EITwinInstantiatedObjectType::Vehicle;

			// For vehicles, color variations are fully applied, as they were
			// selected to be credible (we don't want intermediate values).
			// Material slots explicitly overriding ColorVariationIntensity to 0
			// (eg. converted 'carpaint' without 'colorvariation') are left untouched.
			SetColorVariationIntensity(1.f);
		}
	}
	else if (assetRef.find("Vegetation") != std::string_view::npos)
	{
		objectType = EITwinInstantiatedObjectType::Vegetation;
	}
	else if (assetRef.find("ClippingPlane") != std::string_view::npos)
	{
		objectType = EITwinInstantiatedObjectType::ClippingPlane;
		// To deal with rendering issues now that the material is two-sided, the plane uses now the same
		// geometry as the cube, just scaled differently.
		BaseTransform.MultiplyScale3D(FVector(100.0, 100.0, 0.1));
	}
	else if (assetRef.find("ClippingBox") != std::string_view::npos)
	{
		objectType = EITwinInstantiatedObjectType::ClippingBox;
		// The cube imported for this tool has a side of one meter, which is quite small for an
		// infrastructure project. Increase its size to start seeing something.
		BaseTransform.MultiplyScale3D(FVector(10.0));
	}


	// Build name for display purposes
	std::string shortName = objRef;
	auto const sepPos = objRef.find_last_of("/\\");
	if (sepPos != std::string::npos)
	{
		auto const nameStart = sepPos + 1;
		auto const dotPos = objRef.find('.', nameStart + 1);
		std::string::size_type shortNameSize = std::string::npos;
		if (dotPos != std::string::npos)
		{
			shortNameSize = dotPos - nameStart;
		}
		shortName = objRef.substr(nameStart, shortNameSize);
	}
	Impl->DisplayName = UTF8_TO_TCHAR(shortName.c_str());

#if WITH_EDITOR
	SetActorLabel(Impl->DisplayName);
#endif
}

const std::string& AITwinPopulation::GetObjectRef() const
{
	return decoObjectRef;
}

AdvViz::SDK::RefID AITwinPopulation::GetInstanceGroupId() const
{
	return Impl->GetGpId();
}

bool AITwinPopulation::IsRotationVariationEnabled() const
{
	return objectType == EITwinInstantiatedObjectType::Vegetation ||
		   objectType == EITwinInstantiatedObjectType::Character || bIsSplinePopulation;
}

bool AITwinPopulation::IsScaleVariationEnabled() const
{
	return objectType == EITwinInstantiatedObjectType::Vegetation;
}

bool AITwinPopulation::IsPerpendicularToSurface() const
{
	return objectType == EITwinInstantiatedObjectType::Vehicle;
}

FString AITwinPopulation::GetObjectTypeName() const
{
	switch (objectType)
	{
	case EITwinInstantiatedObjectType::Vehicle:			return TEXT("vehicle");
	case EITwinInstantiatedObjectType::Vegetation:		return TEXT("vegetation");
	case EITwinInstantiatedObjectType::Character:		return TEXT("character");
	case EITwinInstantiatedObjectType::ClippingPlane:	return TEXT("plane");
	case EITwinInstantiatedObjectType::ClippingBox:		return TEXT("cube");
	case EITwinInstantiatedObjectType::Crane:			return TEXT("crane");
	BE_UNCOVERED_ENUM_ASSERT_AND_FALLTHROUGH(case EITwinInstantiatedObjectType::Count:)
	case EITwinInstantiatedObjectType::Other:			return TEXT("object");
	}
}

namespace
{
	/// Returns true if the material slot is opted out of color variation, ie. its non-dynamic material
	/// instance chain explicitly overrides ColorVariationIntensity to 0 (converted content does this for
	/// e.g. 'carpaint' materials lacking the 'colorvariation' tag). The nearest explicit override wins.
	/// Dynamic instances are skipped, so that runtime values (eg. set by SetColorVariationIntensity)
	/// never change whether a slot is driven or not.
	bool IsColorVariationOptedOut(UMaterialInterface const* Material)
	{
		static const FName ParamName(TEXT("ColorVariationIntensity"));
		for (auto const* MatInst = Cast<UMaterialInstance const>(Material); MatInst;
			MatInst = Cast<UMaterialInstance const>(MatInst->Parent.Get()))
		{
			if (MatInst->IsA<UMaterialInstanceDynamic>())
				continue;
			for (FScalarParameterValue const& Value : MatInst->ScalarParameterValues)
			{
				if (Value.ParameterInfo.Name == ParamName
					&& Value.ParameterInfo.Association == EMaterialParameterAssociation::GlobalParameter)
				{
					return FMath::IsNearlyZero(Value.ParameterValue);
				}
			}
		}
		return false;
	}
}

float AITwinPopulation::GetColorVariationIntensity() const
{
	auto const* meshComp = FoliageComponents.IsEmpty()
		? nullptr
		: FoliageComponents[0].InstancedMeshComponent.Get();
	int32 const NumMats = meshComp ? meshComp->GetNumMaterials() : 0;
	for (int32 i = 0; i < NumMats; ++i)
	{
		UMaterialInterface const* mat = meshComp->GetMaterial(i);
		UMaterialInstance const* matInst = Cast<UMaterialInstance const>(mat);
		// editable parameters are only in material instances; opted-out slots are not driven
		if (matInst && !IsColorVariationOptedOut(matInst))
		{
			float colorVariationIntensity = 0.f;
			FHashedMaterialParameterInfo paramInfo(FName(TEXT("ColorVariationIntensity")));
			if (matInst->GetScalarParameterValue(paramInfo, colorVariationIntensity))
			{
				return colorVariationIntensity;
			}
		}
	}

	return 0.f;
}

void AITwinPopulation::SetColorVariationIntensity(const float& Intensity)
{
	for (auto const& FoliageComp : FoliageComponents)
	{
		auto* meshComp(FoliageComp.InstancedMeshComponent.Get());
		int32 const NumMats = meshComp->GetNumMaterials();
		for (int32 i = 0; i < NumMats; ++i)
		{
			UMaterialInterface* mat = meshComp->GetMaterial(i);
			UMaterialInstance* matInst = Cast<UMaterialInstance>(mat);

			// editable parameters are only in material instances; opted-out slots are left untouched
			if (matInst && !IsColorVariationOptedOut(matInst))
			{
				UMaterialInstanceDynamic* mtlInstDyn = Cast<UMaterialInstanceDynamic>(mat);
				if (!mtlInstDyn)
				{
					mtlInstDyn = meshComp->CreateDynamicMaterialInstance(i);
				}
				if (mtlInstDyn)
				{
					mtlInstDyn->SetScalarParameterValue(FName(TEXT("ColorVariationIntensity")), Intensity);
				}
			}
		}
	}
}

int32 AITwinPopulation::GetNumberOfInstances() const
{
	if (FoliageComponents.IsEmpty())
	{
		return 0;
	}
	else
	{
		return FoliageComponents[0].GetInstanceCount();
	}
}

void AITwinPopulation::SetNumberOfInstances(const int32& NewInstanceCount)
{
	if (!ensure(FoliageComponents.Num() > 0))
		return;
	const int32 DiffInstances = NewInstanceCount - GetNumberOfInstances();
	if (DiffInstances > 0)
	{
		AddInstances(DiffInstances);
	}
	else if (DiffInstances < 0)
	{
		RemoveInstances(-DiffInstances);
	}
}

int32 AITwinPopulation::GetSquareSideLength() const
{
	return SquareSideLength;
}

void AITwinPopulation::SetSquareSideLength(const int32& n)
{
	SquareSideLength = n;
}

void AITwinPopulation::SetInstancesZCoordinate(const float& maxDistToSquareCenter, const float& z)
{
	if (!ensure(FoliageComponents.Num() > 0))
		return;
	auto const& FoliageComp0 = FoliageComponents[0];
	const int32 totalNumInstances = FoliageComp0.GetInstanceCount();

	for (int32 i = 0; i < totalNumInstances; ++i)
	{
		FTransform tm;
		FoliageComp0.InstancedMeshComponent->GetInstanceTransform(i, tm);
		FMatrix mat = tm.ToMatrixWithScale();
		FVector pos = tm.GetTranslation();

		pos.Z = SquareCenter.Z;
		FVector instToCenter = SquareCenter - pos;
		if (instToCenter.Length() < maxDistToSquareCenter)
		{
			pos.Z = z;
			tm.SetTranslation(pos);
			SetInstanceTransform(i, tm);
		}
	}
}

void AITwinPopulation::BeginPlay()
{
	Super::BeginPlay();

	// Mesh component index is left to -1 if there is only one mesh component, otherwise it is set
	// to the index of the mesh component in the FoliageComponents array.
	int32 MeshCompIndex = FoliageComponents.Num() > 1 ? 0 : -1;
	for (auto& FoliageComp : FoliageComponents)
	{
		FoliageComp.BeginPlay(*this, MeshCompIndex);
		++MeshCompIndex;
	}

	if (FoliageComponents.Num() > 0 && InitialNumberOfInstances > 0)
	{
		AddInstances(InitialNumberOfInstances);
	}
}

void AITwinPopulation::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);

	Impl->instancesManager_.reset();
	Impl->SetInstancesGroup(nullptr);
}

void AITwinPopulation::AddInstances(int32 numInst)
{
	if (numInst <= 0)
		return;
	if (FoliageComponents.IsEmpty())
		return;

	double halfLength = static_cast<double>(SquareSideLength)*0.5;
	FVector initialPos = SquareCenter - FVector(halfLength, halfLength, 0.);

	TArray<FTransform> instancesTM;
	instancesTM.SetNum(numInst);
	TArray<float> instancesColorVar;
	instancesColorVar.SetNum(numInst*3);
	int32 oldNumInst = GetNumberOfInstances();
	static bool intersectWorld = true;

	const bool bSyncWithAdvVizSDK = (bool)Impl->instancesManager_;
	static const AdvViz::SDK::SharedInstVect NoSDKInstances;
	if (bSyncWithAdvVizSDK)
	{
		Impl->instancesManager_->SetInstanceCountByObjectRef(decoObjectRef, Impl->GetGpId(), oldNumInst + numInst);
	}
	const AdvViz::SDK::SharedInstVect& instances = bSyncWithAdvVizSDK
		? Impl->instancesManager_->GetInstancesByObjectRef(decoObjectRef, Impl->GetGpId())
		: NoSDKInstances;

	UnrealInstanceInfo ueInstInfo;
	ueInstInfo.name = TEXT("inst");

	// Place instances randomly in a square area
	for (int32 i = 0; i < numInst; ++i)
	{
		float ri = FMath::FRandRange(0.f, 1.f);
		float rj = FMath::FRandRange(0.f, 1.f);
		float rs = FMath::FRandRange(0.f, 1.f);

		FVector instPos = initialPos + FVector(ri* SquareSideLength, rj* SquareSideLength, 0.f);

		if (intersectWorld)
		{
			FVector traceStart, traceEnd, traceDir(-FVector::ZAxisVector);
			traceStart = instPos - traceDir * 1e5f;
			traceEnd = traceStart + traceDir * 1e8f;
			const TArray<AActor*> actorsToIgnore;
			FHitResult hitResult;
			UKismetSystemLibrary::LineTraceSingle(
				this, traceStart, traceEnd, ETraceTypeQuery::TraceTypeQuery1, false, actorsToIgnore,
				EDrawDebugTrace::None, hitResult, true);

			AActor* hitActor = hitResult.GetActor();
			if (hitActor)
			{
				instPos = hitResult.Location;
			}
		}

		ueInstInfo.transform.SetTranslation(instPos);
		ueInstInfo.transform.SetScale3D(FVector(0.5f+rs));
		ueInstInfo.transform = BaseTransform * ueInstInfo.transform;
		ueInstInfo.colorShift.X = FMath::FRandRange(-0.5f, 0.5f);
		ueInstInfo.colorShift.Y = FMath::FRandRange(-0.5f, 0.5f);
		ueInstInfo.colorShift.Z = FMath::FRandRange(-0.5f, 0.5f);

		instancesTM[i] = ueInstInfo.transform;
		instancesColorVar[i*3] = ueInstInfo.colorShift.X;
		instancesColorVar[i*3 + 1] = ueInstInfo.colorShift.Y;
		instancesColorVar[i*3 + 2] = ueInstInfo.colorShift.Z;

		if (bSyncWithAdvVizSDK)
		{
			// Update the instance in the AdvViz::SDK manager
			AdvViz::SDK::IInstancePtr instPtr = instances[oldNumInst + i];
			UpdateAVizInstance(instPtr, ueInstInfo, this);
			auto inst = instPtr->GetAutoLock();
			inst->SetShouldSave(true);
			BE_ASSERT(inst->GetObjectRef() == decoObjectRef && inst->GetGroup() == Impl->GetInstancesGroup());
		}
	}

	for (auto& FoliageComp : FoliageComponents)
	{
		auto* meshComp(FoliageComp.InstancedMeshComponent.Get());
		meshComp->AddInstances(instancesTM, false);

		// Set the custom data for color variations
		CheckNumCustomDataFloats(*meshComp);
		for (int32 i = 0; i < numInst; ++i)
		{
			meshComp->SetCustomData(oldNumInst + i, MakeArrayView(&instancesColorVar[i*3], 3));
			meshComp->SetCustomDataValue(oldNumInst + i, CUSTOM_FLOAT_SELECTION_INDEX, 0.f);
			meshComp->SetCustomDataValue(oldNumInst + i, CUSTOM_FLOAT_OPACITY_INDEX, 1.f);
		}

		// Clear the selection to avoid an UE cash when removing instances
		meshComp->ClearInstanceSelection();
	}

	BE_ASSERT(CheckInstanceCount());
}

void AITwinPopulation::RemoveInstances(int32 NumInst)
{
	const int32 TotalNumInstances = GetNumberOfInstances();

	if (NumInst == 1)
	{
		RemoveInstance(0);
	}
	else if (NumInst > 0 && NumInst <= TotalNumInstances)
	{
		TArray<int32> RemovedInst;
		RemovedInst.Reserve(NumInst);
		// Indices must be added in reverse order.
		double dIndex = static_cast<double>(TotalNumInstances - 1);
		const double dStep = static_cast<double>(TotalNumInstances) / static_cast<double>(NumInst);
		// By construction, this increment is >= 1, so we are sure not to add the same index twice in the
		// loop below...
		ensure(dStep >= 1.0);
		for ( ; dIndex >= 0.0 && RemovedInst.Num() < NumInst; dIndex -= dStep)
		{
			RemovedInst.Add(static_cast<int32>(dIndex));
		}
		RemoveInstances(RemovedInst);
	}
}

void AITwinPopulation::RemoveAllInstances()
{
	SetNumberOfInstances(0);
}

void AITwinPopulation::SetCollisionEnabled(ECollisionEnabled::Type NewType)
{
	for (auto& FoliageComp : FoliageComponents)
	{
		FoliageComp.InstancedMeshComponent->SetCollisionEnabled(NewType);
	}
}

void AITwinPopulation::SetHiddenInGame(bool bHiddenInGame)
{
	for (auto& FoliageComp : FoliageComponents)
	{
		FoliageComp.InstancedMeshComponent->SetHiddenInGame(bHiddenInGame, true);
	}
}

bool AITwinPopulation::IsHiddenInGame() const
{
	return !FoliageComponents.IsEmpty()
		&& FoliageComponents[0].InstancedMeshComponent->bHiddenInGame != 0;
}

void AITwinPopulation::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (auto ext = GetExtension<FITwinPopulationWithPathExt>())
	{
		ext->UpdatePopulationInstances();
	}

	static bool bDisplayAnimPathDebug = []()
	{
		// By default, we don't display the debug info for animation paths.
		// The user can enable it in the project settings.
		UITwinContentLibrarySettings const* ContentSettings = GetDefault<UITwinContentLibrarySettings>();
		return ContentSettings && ContentSettings->DisplayAnimPathDebug;
	}();

	if (bDisplayAnimPathDebug)
	{
		const int32 TotalNumInstances = GetNumberOfInstances();
		for (int32 i = 0; i < TotalNumInstances; ++i)
		{
			FTransform tm = GetInstanceTransform(i);
			FVector loc = tm.GetLocation();
			DrawDebugString(GetWorld(), loc, *FString::Printf(TEXT("%d: %0.1f, %0.1f, %0.1f"), i, loc.X, loc.Y, loc.Z), nullptr, FColor::White, 0.016f, false);
		}
	}
}

FITwinInstance::FITwinInstance()
{
}

AdvViz::expected<void, std::string> FITwinInstance::Update()
{
	using namespace AdvViz::SDK;
	if (population_.IsValid() && instanceIndex_ != NotSet)
	{
		if (auto animExt = population_->GetExtension<FITwinPopulationWithPathExt>())
		{
			//Only transformation for now
			dmat3x4 mat = GetTransform();
			FTransform transform = FITwinMathConversion::SDKtoUE(mat);
			animExt->InstanceToUpdateTransForm(instanceIndex_, transform);

			if (GetColorShift().has_value())
			{
				float3 color1 = GetColorShift().value();
				FVector color(color1[0] - 0.5f, color1[1] - 0.5f, color1[2] - 0.5f);
				if (!previousColor_.has_value() || previousColor_.value() != color)
				{
					animExt->InstanceToUpdateColor(instanceIndex_, color);
					previousColor_ = color;
				}
			}
		}
	}
	return AdvViz::expected<void, std::string>();
}

void FITwinInstance::OnIndexChanged(const int32_t newIndex)
{
	AdvViz::SDK::Instance::OnIndexChanged(newIndex);

	instanceIndex_ = (newIndex >= 0) ? static_cast<std::uint32_t>(newIndex) : NotSet;
}


#if ENABLE_DRAW_DEBUG

// Console command to draw bounding boxes
static FAutoConsoleCommandWithWorldAndArgs FCmd_ITwinDisplayFeaturesBBoxes(
	TEXT("cmd.ITwin_PopulationBoundingBox"),
	TEXT("Display populations as bounding boxes."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
{
	for (TActorIterator<AITwinPopulation> PopIter(World); PopIter; ++PopIter)
	{
		int32 NumInstances = PopIter->GetNumberOfInstances();
		for (int32 i(0); i < NumInstances; ++i)
		{
			FVector Center, Extent;
			PopIter->GetInstanceBoundingBox(i).GetCenterAndExtents(Center, Extent);
			DrawDebugBox(
				World,
				Center,
				Extent,
				FColor::Green,
				/*bool bPersistent =*/ false,
				/*float LifeTime =*/ 10.f);
		}
	}
})
);

#endif // ENABLE_DRAW_DEBUG
