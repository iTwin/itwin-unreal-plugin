/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinSplineTool.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#pragma once

#include <Templates/PimplPtr.h>
#include <ITwinInteractiveTool.h>
#include <ITwinTilesetAccess.h>
#include <Math/MathFwd.h>
#include <Spline/ITwinSplineEnums.h>
#include <ITwinRuntime/Private/Compil/BeforeNonUnrealIncludes.h>
#	include <memory>
#	include <SDK/Core/Visualization/SplinesManager.h>
#include <ITwinRuntime/Private/Compil/AfterNonUnrealIncludes.h>
#include "ITwinSplineTool.generated.h"

class AITwinPopulationTool;
class AITwinSplineHelper;
class ACesium3DTileset;
class FITwinTilesetAccess;

UENUM(BlueprintType)
enum class EITwinSplineToolMode : uint8
{
	Undefined,

	/**
	 * A new point will be added to the active spline upon mouse click, by tracing a ray in the scene (if no
	 * impact is found, no point is created).
     */
	InteractiveCreation
};

//! This class is used to select and edit splines.
//! At the moment it works with splines contained in Cesium Cartographic polygons, but it could later be
//! used with other type of splines (for animation and population paths/zones).
UCLASS()
class ITWINRUNTIME_API AITwinSplineTool : public AITwinInteractiveTool
{
	GENERATED_BODY()

public:
	AITwinSplineTool();

	virtual void Tick(float DeltaTime) override;

	//! Returns true if the spline manager used by this tool contains splines.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool HasSplines() const;

	//! Returns the selected spline.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	AITwinSplineHelper* GetSelectedSpline() const;

	//! Sets the selected spline.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void SetSelectedSpline(AITwinSplineHelper* SplineHelper);

	//! Sets the selected point index (in the selected spline).
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void SetSelectedPointIndex(int32 PointIndex, bool bBroadcastPointSelection = false);

	//! Returns the selected point index (in the selected spline), if any. INDEX_NONE if no spline is
	//! selected, or no point is selected in the selected spline.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	int32 GetSelectedPointIndex() const;

	//! Returns true if there is a selected spline and a selected point.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool HasSelectedPoint() const;

	/// Overridden from AITwinInteractiveTool
	virtual TUniquePtr<IActiveStateRecord> MakeStateRecord() const override;
	virtual bool RestoreState(IActiveStateRecord const& State) override;
	virtual TUniquePtr<ISelectionRecord> MakeSelectionRecord() const override;
	virtual bool HasSameSelection(ISelectionRecord const& Selection) const override;
	virtual bool RestoreSelection(ISelectionRecord const& Selection) override;
	virtual TUniquePtr<IItemBackup> MakeSelectedItemBackup() const override;
	virtual bool RestoreItem(IItemBackup const& ItemBackup) override;

	//! Deletes the currently selected spline, and its associated cartographic polygon (if any).
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void DeleteSelectedSpline();

	//! Deletes the spline passed as parameter, and its associated cartographic polygon (if any).
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void DeleteSpline(AITwinSplineHelper* SplineHelper, bool bTriggeredFromITS);

	//! Deletes the spline passed as parameter at scene load time (without broadcasting any events).
	void DeleteSplineAtLoad(AITwinSplineHelper* SplineHelper);

	//! Returns true if the current point can be deleted (for the cutout feature, it prevents
	//! having less than 3 points to keep a non-empty area).
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool CanDeletePoint() const;

	//! Deletes the selected point.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool DeleteSelectedPoint();

	//! Duplicate the selected point.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool DuplicateSelectedPoint();

	//! Enables the automatic duplication of the currently selected point when the user starts moving it.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void EnableDuplicationWhenMovingPoint(bool value);

	//! Inserts a new point to the given spline, at the specified world position.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool InsertPointAt(AITwinSplineHelper* Spline, int32 PointIndex, FVector const& WorldPosition);

	//! Returns the reference position and extent of the selected spline, if any. If no spline is currently
	//! selected, and there are splines in the scene, an union of all splines will be considered.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool GetSplineReferencePosition(FVector& RefLocation, FBox& OutBox) const;

	//! Returns the current spline tool mode.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	EITwinSplineToolMode GetMode() const;

	//! Sets the spline tool mode.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void SetMode(EITwinSplineToolMode NewMode);

	//! Toggle the interactive creation mode.
	//! If bAutoSelectCutoutTarget is true, and the spline tool usage is Cutout, the cut-out target will be
	//! determined by the layer intersected upon the first click.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void ToggleInteractiveCreationMode(bool bTriggeredFromITS = false, bool bAutoSelectCutoutTarget = false);

	//! Toggle the interactive edition mode for the selected spline.
	//! Currently this feature is only used for animation paths.
	void ToggleInteractiveEditionMode();

	//! Returns the current spline tool destination usage.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	EITwinSplineUsage GetUsage() const;

	//! Sets the spline tool destination usage.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void SetUsage(EITwinSplineUsage NewUsage);

	using TilesetAccessUniquePtr = TUniquePtr<FITwinTilesetAccess>;
	using TilesetAccessArray = TArray<TilesetAccessUniquePtr>;
	//! Sets the target 3D tilesets for cut-out polygons.
	void SetCutoutTargets(TilesetAccessArray&& CutoutTargets);
	//! Return the target 3D tilesets for cut-out polygons.
	TilesetAccessArray const& GetCutoutTargets() const;

	class [[nodiscard]] FAutomaticVisibilityDisabler
	{
	public:
		FAutomaticVisibilityDisabler();
		~FAutomaticVisibilityDisabler();
	private:
		const bool bAutomaticVisibility_Old;
	};
	//! Set whether the cutout target should be determined upon next click.
	void SetAutoSelectCutoutTarget(bool bInAutoSelectCutoutTarget);

	//! Returns whether the visibility of the splines in the viewport is automatically deduced from the
	//! activation/deactivation of this tool.
	static bool AutomaticSplineVisibility();
	//! Turn the automatic visibility of the splines on/off.
	static void SetAutomaticSplineVisibility(bool bAutomatic);

	virtual TSharedPtr<FToolDisabler> MakeToolDisabler() override;

	//! Returns whether the effect of the selected spline (if any) is inverted.
	bool GetInvertSelectedSplineEffect() const;
	//! Inverts (or not, depending on bInvertEffect) the effect of the selected spline, if any.
	void SetInvertSelectedSplineEffect(bool bInvertEffect);

	//! Sets the population tool associated to current context, if applicable.
	void SetPopulationTool(AITwinPopulationTool* InPopulationTool);

	//! Returns the selected spline's tangent mode.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	EITwinTangentMode GetTangentMode() const;

	//! Sets the selected spline's tangent mode.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void SetTangentMode(EITwinTangentMode TangentMode);

	//! Refresh the scene to apply the latest spline modifications.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void RefreshScene();

	//! Change the view camera so that the edited splines can be edited from top.
	//! If SpecificSpline is provided, only the corresponding polygon will be framed.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void OnOverviewCamera(AITwinSplineHelper const* SpecificSpline = nullptr, bool bInUndoRedoContext = false);

	//! Modify the view camera in an animated way.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void StartBlendedCameraMovement(FTransform const& NewCameraTransform);

	//! Adds a new spline at specified position, for the usage currently defined for this tool.
	AITwinSplineHelper* AddSpline(FVector const& Position, TArray<FVector> const& CustomSplinePoints = {});

	//! Adds a spline loaded from the decoration service.
	bool LoadSpline(const AdvViz::SDK::ISplinePtr& spline,
		TilesetAccessArray&& InCutoutTargets = {});

	//! Returns true if the tool is currently loading a spline (from the decoration service or Scene API).
	bool IsLoadingSpline() const;

	//! Sets the AdvViz::SDK spline manager (which stores the data for splines and saves it on the decoration service).
	void SetSplinesManager(const std::shared_ptr<AdvViz::SDK::ISplinesManager>& splinesManager);

	// For a generic UI refresh
	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FSplineEditionEvent);
	UPROPERTY()
	FSplineEditionEvent SplineEditionEvent;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FSplineOrPointRemovedEvent);
	UPROPERTY()
	FSplineOrPointRemovedEvent SplinePointRemovedEvent;
	UPROPERTY()
	FSplineOrPointRemovedEvent SplineRemovedEvent;
	DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FSplineBeforeRemoveEvent, AITwinSplineHelper*, SplineBeingRemoved, bool, bTriggeredFromITS);
	UPROPERTY()
	FSplineBeforeRemoveEvent SplineBeforeRemovedEvent;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FSplineSelectionEvent);
	UPROPERTY()
	FSplineSelectionEvent SplineSelectionEvent;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FSplineMovingStartedEvent);
	UPROPERTY()
	FSplineMovingStartedEvent SplineMovingStartedEvent;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FSplinePointSelectedEvent);
	UPROPERTY()
	FSplinePointSelectedEvent SplinePointSelectedEvent;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FSplineSelectedEvent);
	UPROPERTY()
	FSplineSelectedEvent SplineSelectedEvent;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FSplinePointMovedEvent, bool, bMovedInITS);
	UPROPERTY()
	FSplinePointMovedEvent SplinePointMovedEvent;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FSplinePointMovingStartedEvent);
	UPROPERTY()
	FSplinePointMovingStartedEvent SplinePointMovingStartedEvent;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FSplinePointAddedEvent);
	UPROPERTY()
	FSplinePointAddedEvent SplinePointAddedEvent;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FSplineAddedEvent, AITwinSplineHelper*, NewSpline);
	UPROPERTY()
	FSplineAddedEvent SplineAddedEvent;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOverviewCameraEvent, FTransform, InitialCameraTransform);
	UPROPERTY()
	FOverviewCameraEvent OverviewCameraEvent;

protected:
	virtual void SetEnabledImpl(bool bValue) override;
	virtual bool IsEnabledImpl() const override;
	virtual bool IsPopulationToolImpl() const override;
	virtual void SetUsedForPopulationImpl(bool bForPopulation) override;
	virtual void SetUsedOnCutoutPrimitiveImpl(bool bForCutout) override;
	virtual bool IsUsedOnCutoutPrimitiveImpl() const override;
	virtual void SetUsedForPathAnimImpl(bool bForPathAnim) override;
	virtual bool IsUsedForPathAnimImpl() const override;
	virtual bool DoMouseClickActionImpl() override;
	virtual bool HasSelectionImpl() const override;
	virtual FTransform GetSelectionTransformImpl() const override;
	virtual void OnSelectionTransformStartedImpl() override;
	virtual void OnSelectionTransformCompletedImpl() override;
	virtual void SetSelectionTransformImpl(const FTransform & Transform) override;
	virtual void DeleteSelectionImpl() override;
	virtual void ResetToDefaultImpl() override;
	virtual bool StartInteractiveCreationImpl() override;
	virtual bool IsInteractiveCreationModeImpl() const override;
	virtual void AbortInteractiveCreationImpl(bool bTriggeredFromITS) override;
	virtual void ValidateInteractiveCreationImpl(bool bTriggeredFromITS) override;
	virtual bool Uses2DGizmoImpl() const override;
	virtual float GetGizmo2DSizeFactorImpl() const override;
	virtual bool ShowOnlyTranslationXYGizmoImpl() const override;
	virtual bool StartMovingSelectionOnSurfaceImpl(bool bChangeHeightOnly) override;

private:
	class FImpl;
	TPimplPtr<FImpl> Impl;

	/// Target 3D Tileset(s) for cut-out polygons.
	TilesetAccessArray CutoutTargets;

	/// Population tool, if applicable.
	UPROPERTY()
	TWeakObjectPtr<AITwinPopulationTool> PopulationTool = nullptr;
};

namespace ITwin
{
	ITWINRUNTIME_API AITwinSplineTool* GetSplineTool(const UWorld* World);

	ITWINRUNTIME_API void EnableSplineTool(UObject* WorldContextObject,
		bool bEnable,
		EITwinSplineUsage Usage,
		AITwinSplineTool::TilesetAccessArray&& CutoutTargetAccess = {},
		bool bAutomaticCutoutTarget = false);

	ITWINRUNTIME_API TWeakObjectPtr<AITwinSplineTool> ActivateSplineTool(UWorld* World,
		EITwinSplineUsage Usage,
		TWeakObjectPtr<AITwinSplineTool> const& InSplineTool = {});

	ITWINRUNTIME_API void SelectSpline(AITwinSplineHelper* SplineHelper,
		int32 SelectedPointIndex,
		UWorld* World,
		TWeakObjectPtr<AITwinSplineTool> const& InSplineTool = {});
}
