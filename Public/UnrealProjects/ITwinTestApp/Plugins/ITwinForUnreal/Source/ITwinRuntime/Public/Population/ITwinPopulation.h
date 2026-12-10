/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinPopulation.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"

#include <Population/ITwinPopulationEnums.h>

#include <ITwinRuntime/Private/Compil/BeforeNonUnrealIncludes.h>
#	include <SDK/Core/Tools/Tools.h>
#	include <SDK/Core/Visualization/Instance.h>
#include <ITwinRuntime/Private/Compil/AfterNonUnrealIncludes.h>

#include <memory>
#include <optional>
#include <string>

#include "ITwinPopulation.generated.h"

namespace AdvViz::SDK
{
	class IInstancesManager;
	class IInstancesGroup;
	class RefID;
}
class AITwinPopulation;
class FITwinPopulationWithPathExt;
class UInstancedStaticMeshComponent;
class UHierarchicalInstancedStaticMeshComponent;
class UFoliageInstancedStaticMeshComponent;

namespace ECollisionEnabled { enum Type : int; }
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FInteractiveInstancePlacementEvent, FString, ObjectRef);

USTRUCT()
struct FITwinFoliageComponentHolder
{
	GENERATED_BODY()

	UPROPERTY(Category = "iTwin", EditAnywhere)
	TObjectPtr<UStaticMesh> MasterMesh;

	UPROPERTY(Category = "iTwin", EditAnywhere)
	TObjectPtr<UInstancedStaticMeshComponent> InstancedMeshComponent; //Is a UInstancedStaticMeshComponent for clipping primitve and UITwinInstancedStaticMeshComponent (derive from UHierarchicalInstancedStaticMeshComponent) for the rest of the instances.

	UPROPERTY(Category = "iTwin", VisibleAnywhere)
	bool bIsFoliageComponent = false;


	//! Initializes the holder with the given master mesh and creates an instanced mesh component for it.
	//! MeshIndex is used in case of multiple meshes in the same population, to identify which mesh failed
	//! to initialize for this holder.
	//! Returns true if the initialization was successful, false otherwise.
	bool InitWithMasterMesh(AITwinPopulation& PopulationActor, UStaticMesh* Mesh,
		const FString& AssetPath, int32 MeshIndex = -1);

	//! Initializes the foliage mesh component for the holder.
	//! //! MeshIndex is used in case of multiple meshes in the same population, to identify which mesh failed
	//! to initialize for this holder.
	//! Returns true if the initialization was successful, false otherwise.
	bool InitFoliageMeshComponent(AITwinPopulation& PopulationActor,
		const FString& AssetPath, int32 MeshIndex = -1);

	void BeginPlay(AITwinPopulation& PopulationActor, int32 MeshIndex = -1);

	int32 GetInstanceCount() const;

	FBox GetMasterMeshBoundingBox() const;
	FBoxSphereBounds GetMasterMeshBounds() const;

	bool IsTreeFullyBuilt() const;
};

UCLASS()
class ITWINRUNTIME_API AITwinPopulation : public AActor, public AdvViz::SDK::Tools::ExtensionSupport
{
	GENERATED_BODY()
	
public:
	using AVizInstancesManagerPtr = std::shared_ptr<AdvViz::SDK::IInstancesManager>;
	using AVizInstancesGroupPtr = AdvViz::SDK::IInstancesGroupPtr;


	static AITwinPopulation* CreatePopulation(const UObject* WorldContextObject, const FString& AssetPath,
		const FString& ObjectPath,
		AVizInstancesManagerPtr const& AvizInstanceManager,
		AVizInstancesGroupPtr const& AvizInstanceGroup);

	//! Enables or disables collisions for all existing populations. This allows or disables
	//! intersecting with the population instances using ray tracing.
	static void EnableCollisions(UWorld* InWorld,
		std::optional<bool> EnableForObjectsOpt,
		std::optional<bool> EnableForClippingOpt);

	AITwinPopulation();

	/// Returns the bounding box of the master mesh object.
	FBox GetMasterMeshBoundingBox() const;
	FBoxSphereBounds GetMasterMeshBounds() const;

	//! Returns the path of the asset used to create this population.
	UFUNCTION(Category = "iTwin",
		BlueprintCallable)
	FString GetAssetPath() const;

	//! Returns the display name of the asset used to create this population.
	UFUNCTION(Category = "iTwin",
		BlueprintCallable)
	const FString& GetAssetDisplayName() const;

	//! Returns the list of errors that occurred during the loading of the population. If the list is empty,
	//! the population was loaded successfully.
	UFUNCTION(Category = "iTwin",
		BlueprintCallable)
	const TArray<FString>& GetLoadingErrors() const;

	//! Adds an error message to the list of loading errors.
	void AddLoadingError(const FString& ErrorMessage);

		
	AdvViz::SDK::IInstancePtr GetAVizInstance(int32 instanceIndex) const;

	//! Returns whether the internal tree (UE internal structure to optimize the hierarchy of instances) is
	//! fully built.
	bool IsTreeFullyBuilt() const;

	/// Toggle the automatic rebuild of the internal tree (UE internal structure to optimize the
	/// hierarchy of instances).
	/// \param bSuspendAutoRebuildOpt If provided, enforce the new value - if not, the property is toggled
	/// \return Previous value of the property.
	bool ToggleAutoRebuildTree(std::optional<bool> const& bSuspendAutoRebuildOpt = std::nullopt);

	/// Utility object to disable the automatic rebuild of the internal UE tree during a scope.
	class [[nodiscard]] FAutoRebuildTreeDisabler
	{
	public:
		FAutoRebuildTreeDisabler(AITwinPopulation& InPopulation);
		~FAutoRebuildTreeDisabler();
	protected:
		TWeakObjectPtr<AITwinPopulation> Population;
	private:
		bool bAutoRebuildTreeOnInstanceChanges_Old = false;
	};

	/// Utility object to manage the interactive transformation of an instance.
	/// During its lifetime, the automatic rebuild of the internal UE tree is disabled.
	class [[nodiscard]] FInteractiveTransformationScope : public FAutoRebuildTreeDisabler
	{
	public:
		FInteractiveTransformationScope(AITwinPopulation& InPopulation);
		~FInteractiveTransformationScope();
	private:
		bool const bBeingTransformed_Old = false;
	};

	FTransform GetInstanceTransform(int32 instanceIndex) const;
	/// Set the transformation of the given instance.
	/// \param bMarkRenderStateDirty If true, the change should be visible immediately. If you are updating
	///                              many instances you should only set this to true for the last instance.
	/// (Same meaning as in #UInstancedStaticMeshComponent::UpdateInstanceTransform).
	inline bool SetInstanceTransformUEOnly(int32 instanceIndex, const FTransform& tm, bool bMarkRenderStateDirty = true);
	/// Mark render state dirty for all foliage components. Can be used when SetInstanceTransformUEOnly is
	/// called on a batch of instances with bMarkRenderStateDirty as false, to invalidate the render state
	/// only once for the ISM.
	void MarkFoliageRenderStateDirty();
	/// Notifies the clipping tool in case the transformation of a clipping primitive has changed.
	void NotifyClippingToolOfTransform(int32 instanceIndex, bool bTriggeredFromITS = false);

	void SetInstanceTransform(int32 instanceIndex, const FTransform& tm, bool bTriggeredFromITS = false);

	const FTransform& GetBaseTransform() const { return BaseTransform; }

	/// Returns whether an interactive transformation is currently happening on this population.
	bool IsBeingInteractivelyTransformed() const;

	/// Set whether an interactive transformation is currently happening on this population.
	void SetBeingInteractivelyTransformed(bool bBeingTransformed);

	/// Returns the bounding box of the given instance.
	FBox GetInstanceBoundingBox(int32 instanceIndex) const;

	FVector GetInstanceColorVariation(int32 instanceIndex) const;
	void SetInstanceColorVariation(int32 instanceIndex, const FVector& v);
	inline bool SetInstanceColorVariationUEOnly(int32 instanceIndex, const FVector& v, bool bMarkRenderStateDirty = true);


	// Selection management

	UFUNCTION(Category = "iTwin",
		BlueprintCallable)
	void SetSelectedInstanceIndex(int32 InstanceIndex);

	UFUNCTION(Category = "iTwin",
		BlueprintCallable)
	int32 GetSelectedInstanceIndex() const {
		return SelectedInstanceIndex;
	}

	UFUNCTION(Category = "iTwin",
		BlueprintCallable)
	bool HasSelectedInstance() const {	return SelectedInstanceIndex != INDEX_NONE; }

	// Hovering management

	UFUNCTION(Category = "iTwin",
		BlueprintCallable)
	void SetHoveredInstanceIndex(int32 InstanceIndex);

	UFUNCTION(Category = "iTwin",
		BlueprintCallable)
	int32 GetHoveredInstanceIndex() const {
		return HoveredInstanceIndex;
	}

	UFUNCTION(Category = "iTwin",
		BlueprintCallable)
	bool HasHoveredInstance() const { return HoveredInstanceIndex != INDEX_NONE; }


	AdvViz::SDK::RefID GetInstanceRefId(int32 instanceIndex) const;
	int32 GetInstanceIndexFromRefId(const AdvViz::SDK::RefID& refId) const;

	float GetColorVariationIntensity() const;
	void SetColorVariationIntensity(const float& Intensity);

	int32 GetNumberOfInstances() const;
	void SetNumberOfInstances(const int32& n);

	int32 GetSquareSideLength() const;
	void SetSquareSideLength(const int32& n);

	void SetInstancesZCoordinate(const float& maxDistToSquareCenter, const float& z);

	enum class EAddInstanceContext : uint8
	{
		Default = 0,
		InteractivePlacement,
		UndoRedo,
		LoadScene,
		Copy,
	};

	//! Add a new instance with given transformation, and return its index.
	int32 AddInstance(const FTransform& Transform, EAddInstanceContext Context = EAddInstanceContext::Default);
	//! Called when the instance is added (in case of non interactive placement) or once its position is
	//! validated (in case of interactive placement mode).
	void FinalizeAddedInstance(int32 instIndex, const FTransform* FinalTransform = nullptr,
		const AdvViz::SDK::RefID* EnforcedRefID = nullptr);

	//! Remove the given instance, and invalidates the decoration for saving.
	void RemoveInstance(int32 instanceIndex);
	//! Remove the given instances, and invalidates the decoration for saving. The indices provided will be
	//! sorted in reversed order (from higher to lower).
	void RemoveInstances(TArray<int32>& instanceIndices);

	//! Remove all instances belonging to this population, and invalidates the decoration for saving.
	UFUNCTION(Category = "iTwin",
		CallInEditor,
		BlueprintCallable)
	void RemoveAllInstances();

	void OnInstanceRestored(const AdvViz::SDK::RefID& restoredID);

	//! Enable/disable collisions.
	void SetCollisionEnabled(ECollisionEnabled::Type NewType);

	//! Hide/show all instances.
	void SetHiddenInGame(bool bHiddenInGame);
	//! Returns whether instances are currently hidden in game.
	bool IsHiddenInGame() const;

	void UpdateInstancesFromAVizToUE();

	AVizInstancesManagerPtr const& GetInstanceManager() const;
	void SetInstancesManager(AVizInstancesManagerPtr const& instManager);

	AdvViz::SDK::IInstancesGroupPtr const& GetInstancesGroup() const;
	void SetInstancesGroup(AVizInstancesGroupPtr const& instGroup);

	void SetObjectRef(const std::string& objRef);
	const std::string& GetObjectRef() const;
	AdvViz::SDK::RefID GetInstanceGroupId() const;
	
	bool IsRotationVariationEnabled() const;
	bool IsScaleVariationEnabled() const;
	bool IsPerpendicularToSurface() const;

	EITwinInstantiatedObjectType GetObjectType() const { return objectType; }

	//! Returns whether this population corresponds to a clipping primitive (thus synchronized with the
	//! clipping tool).
	bool IsClippingPrimitive() const {
		return (objectType == EITwinInstantiatedObjectType::ClippingPlane
			|| objectType == EITwinInstantiatedObjectType::ClippingBox);
	}
	bool IsSplinePopulation() const {
		return bIsSplinePopulation;
	}
	void SetSplinePopulation(bool bIsSpline) {
		bIsSplinePopulation = bIsSpline;
	}
	bool IsPartOfPathAnimation() const {
		return bIsPartOfPathAnimation;
	}
	void SetPartOfPathAnimation(bool bIsPartOfPathAnim) {
		bIsPartOfPathAnimation = bIsPartOfPathAnim;
	}
	FString GetObjectTypeName() const;

	static FVector GetRandomColorShift(const EITwinInstantiatedObjectType type);


	static FInteractiveInstancePlacementEvent InteractiveInstancePlacementEvent;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaTime) override;


private:
	// 3 floats for color variations
	// 1 float for selection
	// 1 float for opacity factor
	//
	// Selection and opacity were introduced for cutout (see material graph in
	// Content/Clipping/Clipping/M_TranslucentWithEdges)
	static constexpr int32 NUM_CUSTOM_FLOATS_PER_INSTANCE = 5;

	// The selection float will be used for both selection and hovering: hovering will be indicated by
	// a value of 0.5, selection by a value of 1.0, and no selection/hovering by a value of 0.0.
	static constexpr int32 CUSTOM_FLOAT_SELECTION_INDEX =	3;
	static constexpr int32 CUSTOM_FLOAT_OPACITY_INDEX =		4;


	void AddInstances(int32 numInst);
	void RemoveInstances(int32 numInst);
	void ResetSelectionAndHovering();

	inline bool CheckInstanceCount() const;

	FORCEINLINE void CheckNumCustomDataFloats(UInstancedStaticMeshComponent& MeshComponent);

	inline bool SetInstanceSelectedUEOnly(int32 InstanceIndex, bool bSelected, bool bMarkRenderStateDirty = true);
	inline bool SetInstanceSelectionFloatValue(int32 InstanceIndex, float Value, bool bMarkRenderStateDirty = true);

	void UpdateInstanceIndicesAfterRemoval(std::vector<int32_t> const& IndicesInReversedOrder,
		AdvViz::SDK::RefID const& GroupId, bool bHasUsedRemoveAtSwap);
	bool CheckInstanceIndices(AdvViz::SDK::RefID const& GroupId) const;

	//signal
	static void SignalInstanceCreation(const FString& decoObjectRef);
private:
	UPROPERTY(Category = "iTwin", EditAnywhere)
	TArray<FITwinFoliageComponentHolder> FoliageComponents;

	UPROPERTY(Category = "iTwin", EditAnywhere)
	int32 InitialNumberOfInstances = 0;

	UPROPERTY(Category = "iTwin", EditAnywhere)
	int32 SquareSideLength = 1;

	UPROPERTY(EditAnywhere, Transient, Category = "Debug")
	bool bDisplayInfo = false;

	UPROPERTY(Category = "iTwin", EditAnywhere)
	FVector SquareCenter = FVector::Zero();

	UPROPERTY(Category = "iTwin", EditAnywhere)
	FTransform BaseTransform = FTransform::Identity;

	int32 SelectedInstanceIndex = INDEX_NONE;
	int32 HoveredInstanceIndex = INDEX_NONE;

	bool bIsSplinePopulation = false;
	bool bIsPartOfPathAnimation = false;

	struct FImpl;
	TPimplPtr<FImpl> Impl;

	std::string decoObjectRef; // decoration service reference (url, id...) of the instantiated object

	EITwinInstantiatedObjectType objectType = EITwinInstantiatedObjectType::Other;

	friend class FITwinPopulationWithPathExt;

};

class FITwinInstance : public AdvViz::SDK::Instance, AdvViz::SDK::Tools::TypeId<FITwinInstance>
{
public:
	FITwinInstance();

	virtual AdvViz::expected<void, std::string> Update() override;
	virtual void OnIndexChanged(const int32_t newIndex) override;

	using AdvViz::SDK::Tools::TypeId<FITwinInstance>::GetTypeId;
	virtual std::uint64_t GetDynTypeId() const override { return GetTypeId(); }
	virtual bool IsTypeOf(std::uint64_t i) const override { return (i == GetTypeId()) || AdvViz::SDK::Instance::IsTypeOf(i); }

	TWeakObjectPtr<AITwinPopulation> population_;
	static const std::uint32_t NotSet = std::numeric_limits<std::uint32_t>::max();
	std::uint32_t instanceIndex_ = NotSet;
	std::optional<FVector> previousColor_;
};
