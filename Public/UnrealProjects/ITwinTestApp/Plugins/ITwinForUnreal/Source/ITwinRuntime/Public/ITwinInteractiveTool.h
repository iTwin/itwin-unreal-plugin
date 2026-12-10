/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinInteractiveTool.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/


#pragma once

#include <Engine/HitResult.h>
#include <GameFramework/Actor.h>

#include "ITwinInteractiveTool.generated.h"

struct FITwinPickingResult;


/// Base class for interactive tools such as ITwin Population / Spline / Annotation Tool.

UCLASS()
class ITWINRUNTIME_API AITwinInteractiveTool : public AActor
{
	GENERATED_BODY()

public:
	AITwinInteractiveTool();

	virtual void Tick(float DeltaTime) override;

	/// Enable/Disable the tool.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void SetEnabled(bool bValue);

	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool IsEnabled() const;

	class ITWINRUNTIME_API IActiveStateRecord
	{
	public:
		virtual ~IActiveStateRecord();
	};
	virtual TUniquePtr<IActiveStateRecord> MakeStateRecord() const;
	virtual bool RestoreState(IActiveStateRecord const& State);

	/// Enable the tool, while deactivating the others if needed.
	bool MakeActiveTool(IActiveStateRecord const& State);


	/// Helper class to disable the tool in a given scope
	/// (typically during the export of a video).
	class [[nodiscard]] ITWINRUNTIME_API FToolDisabler
	{
	public:
		FToolDisabler(AITwinInteractiveTool* InTool);
		virtual ~FToolDisabler();
	protected:
		TWeakObjectPtr<AITwinInteractiveTool> Tool;
		const bool bEnabledBackup;
	};
	virtual TSharedPtr<FToolDisabler> MakeToolDisabler();


	/// Disable all existing tools.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	static void DisableAll(UWorld* World);

	/// Returns the active (=enabled) tool, if any.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	static AITwinInteractiveTool* GetActiveTool(UWorld* World);

	/// Initiates the interactive creation of a new item (its position following the mouse cursor).
	/// \return True if a new item could be created and is ready to be positioned.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool StartInteractiveCreation();

	/// Returns true if the tool is currently creating a new item interactively (its position following the mouse cursor).
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool IsInteractiveCreationMode() const;

	/// Aborts current interactive creation of a new item.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void AbortInteractiveCreation(bool bTriggeredFromITS);

	/// Validates current interactive creation of a new item.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void ValidateInteractiveCreation(bool bTriggeredFromITS);

	/// Function handling the click action (LMB) for the tool. Returns whether a significant action was done.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool DoMouseClickAction();

	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool HasSelection() const;

	// Record/restore selection (for undo/redo management).
	class ITWINRUNTIME_API ISelectionRecord
	{
	public:
		virtual ~ISelectionRecord();
	};
	virtual TUniquePtr<ISelectionRecord> MakeSelectionRecord() const PURE_VIRTUAL(AITwinInteractiveTool::MakeSelectionRecord, return {}; );
	virtual bool HasSameSelection(ISelectionRecord const& Selection) const PURE_VIRTUAL(AITwinInteractiveTool::HasSameSelection, return false; );
	virtual bool RestoreSelection(ISelectionRecord const& Selection) PURE_VIRTUAL(AITwinInteractiveTool::RestoreSelection, return false; );

	/// Returns the transformation of the selected element, if any.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	FTransform GetSelectionTransform() const;

	/// Called before the selection is modified (ie. when one clicks the mouse button on the interactive gizmo).
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void OnSelectionTransformStarted();

	/// Called at the end of an interactive modification (typically when one releases the mouse button).
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void OnSelectionTransformCompleted();

	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void SetSelectionTransform(const FTransform& Transform);

	// Record/restore full copy of selected item (for undo/redo management).
	class ITWINRUNTIME_API IItemBackup
	{
	public:
		virtual ~IItemBackup();
		virtual FString GetGenericName() const = 0;
	};
	virtual TUniquePtr<IItemBackup> MakeSelectedItemBackup() const PURE_VIRTUAL(AITwinInteractiveTool::MakeSelectedItemBackup, return {}; );
	virtual bool RestoreItem(IItemBackup const& ItemBackup) PURE_VIRTUAL(AITwinInteractiveTool::RestoreItem, return false; );

	// Function deleting the selection, if any.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void DeleteSelection();

	// Reset the tool to its default state.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void ResetToDefault();

	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool IsPopulationTool() const;
	
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void SetUsedForPopulation(bool bForPopulation);

	/// Returns true if the tool is currently used on a cutout primitive.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool IsUsedOnCutoutPrimitive() const;

	/// Switch the tool usage to cutout mode on or off.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void SetUsedOnCutoutPrimitive(bool bForCutout);

	/// Switch the tool usage to animation path mode on or off.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void SetUsedForPathAnim(bool bForPathAnim);

	/// Returns true if the tool is currently used for creating an animation path.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool IsUsedForPathAnim() const;

	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool IsCompatibleWithGizmo() const;

	/// In some specific cases (cut-out plane), only the Z axis of the translation gizmo should be displayed.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool ShowOnlyTranslationZGizmo() const;

	/// In some specific cases (cut-out plane), only the Z axis of the translation gizmo should be displayed.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool ShowOnlyTranslationXYGizmo() const;

	/// New 2D gizmo.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool Uses2DGizmo() const;

	/// Scale factor applied to the on-screen size of the 2D gizmo (see Uses2DGizmo): 1 is the compact
	/// size used for spline points, other selections (whole splines, population instances...) use a
	/// bigger gizmo.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	float GetGizmo2DSizeFactor() const;

	/// World-space orientation of the 2D gizmo axes for the current selection: identity by default
	/// (the gizmo operates along the world axes), but tools may return the selection's own
	/// orientation so that the vertical arrow, the crossed rotation arcs and the matching drags
	/// operate along the selection's local axes (cut-out plane: translation along the plane normal
	/// - the local Z axis - and rotations around the two in-plane tangent axes).
	FQuat GetGizmo2DAxesRotation() const;

	/// Starts moving the current selection on the scene surface: the selection follows the surface
	/// under the mouse (through SetSelectionTransform) until the left mouse button is released.
	/// If bChangeHeightOnly is true, only the height (Z) of the selection is changed, following the
	/// vertical mouse motion.
	/// Triggered when the user grabs the 2D move gizmo (see Uses2DGizmo).
	/// Returns true if the interactive move was started (or was already in progress).
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool StartMovingSelectionOnSurface(bool bChangeHeightOnly = false);

	/// Starts rotating the current selection around the vertical axis, following the mouse motion
	/// (through SetSelectionTransform), until the left mouse button is released.
	/// Triggered when the user grabs the rotation arc of the 2D gizmo (see Uses2DGizmo).
	/// Returns true if the interactive rotation was started (or was already in progress).
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool StartRotatingSelection();

	/// Starts rotating the current selection around the given gizmo axis (X or Y, as oriented by
	/// GetGizmo2DAxesRotation - the cut-out plane's local in-plane axes; Z routes to
	/// StartRotatingSelection, honoring tool overrides), following the mouse motion (through
	/// SetSelectionTransform), until the left mouse button is released.
	/// Triggered when the user grabs one of the crossed rotation arcs of the 2D gizmo (cut-out
	/// plane; see Uses2DGizmo).
	/// Returns true if the interactive rotation was started (or was already in progress).
	bool StartRotatingSelectionAroundAxis(EAxis::Type Axis);

	/// Starts uniformly scaling the selection using the 2D gizmo until mouse release.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool StartScalingSelection();

	void SetCustomPickingExtentInMeters(float PickingExtent);
	float GetCustomPickingExtentInMeters() const;

	FHitResult DoPickingAtMousePosition(FITwinPickingResult* OutPickingResult = nullptr,
		TArray<const AActor*>&& IgnoredActors = {},
		TArray<UPrimitiveComponent*>&& IgnoredComponents = {},
		FVector2D const* CustomMousePosition = nullptr) const;

	FVector SnapGizmoLocationToGround(const FVector& Location) const;
	bool FindGizmoGroundImpact(const FVector& TraceStart, const FVector& TraceEnd, FHitResult& OutHit) const;
	bool FindGizmoGroundHeight(const FVector& Location, double SearchAbove, double& OutHeight) const;
	FVector MaintainGizmoGroundClearance(const FVector& Location, const FVector& PreviousLocation,
		double GroundClearance) const;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FInteractiveCreationCompletedEvent, const AITwinInteractiveTool*, Tool, bool, bEventTriggeredFromITS);
	UPROPERTY()
	FInteractiveCreationCompletedEvent InteractiveCreationCompletedEvent;

	DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FInteractiveCreationAbortedEvent, const AITwinInteractiveTool*, Tool, bool, bEventTriggeredFromITS);
	UPROPERTY()
	FInteractiveCreationAbortedEvent InteractiveCreationAbortedEvent;

	/// Events surrounding a drag of the selection initiated from the 2D gizmo: the mouse press is
	/// consumed at the Slate level in this case, so the application cannot rely on its own mouse
	/// bindings to detect the gesture (typically to record an undo entry); these events are broadcast
	/// instead.
	DECLARE_DYNAMIC_MULTICAST_DELEGATE(FSelectionDragEvent);
	UPROPERTY()
	FSelectionDragEvent SelectionDragStartedEvent;
	UPROPERTY()
	FSelectionDragEvent SelectionDragCompletedEvent;

	/// Activates/deactivates 2D gizmo feature.
	static void SetCanUse2DGizmo(bool bUse2DGizmo);

protected:
	virtual void SetEnabledImpl(bool bValue) PURE_VIRTUAL(AITwinInteractiveTool::SetEnabledImpl);
	virtual bool IsEnabledImpl() const PURE_VIRTUAL(AITwinInteractiveTool::IsEnabledImpl, return false; );

	virtual bool DoMouseClickActionImpl() PURE_VIRTUAL(AITwinInteractiveTool::DoMouseClickActionImpl, return false; );

	virtual bool HasSelectionImpl() const PURE_VIRTUAL(AITwinInteractiveTool::HasSelectionImpl, return false; );
	virtual FTransform GetSelectionTransformImpl() const PURE_VIRTUAL(AITwinInteractiveTool::GetSelectionTransformImpl, return {}; );

	virtual void OnSelectionTransformStartedImpl() {}
	virtual void OnSelectionTransformCompletedImpl() {}
	virtual void SetSelectionTransformImpl(const FTransform& Transform) PURE_VIRTUAL(AITwinInteractiveTool::SetSelectionTransformImpl);

	virtual void DeleteSelectionImpl() PURE_VIRTUAL(AITwinInteractiveTool::DeleteSelectionImpl);

	virtual void ResetToDefaultImpl() PURE_VIRTUAL(AITwinInteractiveTool::ResetToDefaultImpl);

	virtual bool IsPopulationToolImpl() const { return false; }
	virtual void SetUsedForPopulationImpl(bool /*bForPopulation*/) { }

	virtual void SetUsedOnCutoutPrimitiveImpl(bool /*bForCutout*/) { }
	virtual bool IsUsedOnCutoutPrimitiveImpl() const { return false; }

	virtual void SetUsedForPathAnimImpl(bool /*bForPathAnim*/) { }
	virtual bool IsUsedForPathAnimImpl() const { return false; }

	virtual bool IsCompatibleWithGizmoImpl() const { return true; }
	virtual bool ShowOnlyTranslationZGizmoImpl() const { return false; }
	virtual bool ShowOnlyTranslationXYGizmoImpl() const { return false; }
	virtual bool Uses2DGizmoImpl() const { return false; }
	/// Default implementation: the 2D gizmo is drawn twice as big as the compact size used for spline
	/// points (see AITwinSplineTool override).
	virtual float GetGizmo2DSizeFactorImpl() const { return 2.f; }
	/// Default implementation: the 2D gizmo axes are world-aligned (see GetGizmo2DAxesRotation and
	/// the AITwinPopulationTool override for the cut-out plane).
	virtual FQuat GetGizmo2DAxesRotationImpl() const { return FQuat::Identity; }
	/// Default implementation: both drags are provided generically (see StartGenericGizmoDrag) -
	/// height-only drags follow the vertical cursor motion, while horizontal moves preserve the
	/// initial ground clearance when a visible surface can be traced beneath the selection.
	virtual bool StartMovingSelectionOnSurfaceImpl(bool bChangeHeightOnly);
	/// Default implementation: rotation drags are provided generically (see StartGenericGizmoDrag).
	virtual bool StartRotatingSelectionImpl();
	virtual bool StartScalingSelectionImpl();

	/// Tool-agnostic interactive drags of the selection (only based on GetSelectionTransform /
	/// SetSelectionTransform), driven by the base class Tick until the mouse button is released.
	enum class EGizmoDragMode : uint8
	{
		None,
		//! Translate along the gizmo Z axis (world up by default, the plane normal for the cut-out
		//! plane - see GetGizmo2DAxesRotation), following the cursor motion.
		Height,
		TranslateXY, //!< move horizontally while preserving the initial ground clearance
		RotateZ,     //!< rotate the selection around the gizmo Z axis (vertical by default), following the cursor around it
		RotateX,     //!< rotate the selection around the gizmo X axis (cut-out plane: in-plane tangent)
		RotateY,     //!< rotate the selection around the gizmo Y axis (cut-out plane: in-plane tangent)
		ScaleUniform //!< scale all axes by the same factor
	};
	/// Starts a generic drag of the selection. Returns true if started (or already in progress).
	bool StartGenericGizmoDrag(EGizmoDragMode Mode);
	/// Stops the current generic drag, if any.
	void StopGenericGizmoDrag();

	virtual bool StartInteractiveCreationImpl() { return false; }
	virtual bool IsInteractiveCreationModeImpl() const { return false; }
	virtual void AbortInteractiveCreationImpl(bool bTriggeredFromITS);
	virtual void ValidateInteractiveCreationImpl(bool bTriggeredFromITS);

private:
	static bool bCanUse2DGizmo;
	void TickGenericGizmoDrag();

	TOptional<float> CustomPickingExtentInMeters = {};

	EGizmoDragMode GizmoDragMode = EGizmoDragMode::None;
	FTransform GizmoDragStartTransform;
	TOptional<double> GizmoDragGroundClearance;
	//! Cursor position at drag start, in Slate desktop coordinates (for the small-move latch).
	FVector2D GizmoDragStartCursorDesktop = FVector2D::ZeroVector;
	//! Cursor position at drag start, in viewport pixels.
	FVector2D GizmoDragStartCursorPixel = FVector2D::ZeroVector;
	FVector2D GizmoDragSurfacePickOffset = FVector2D::ZeroVector;
	//! World-space translation axis of a Height drag (the gizmo Z axis, captured at drag start).
	FVector GizmoDragHeightAxis = FVector::ZAxisVector;
	//! World-space axis of a rotation drag (one of the gizmo axes, captured at drag start so the
	//! drag stays relative to the starting transform).
	FVector GizmoDragRotationAxis = FVector::ZAxisVector;
	//! Screen-space angle of the cursor around the selection at rotation-drag start.
	double GizmoDragStartScreenAngle = 0.;
	//! On-screen direction (+1/-1) of an increasing world angle around the rotation axis, measured
	//! at rotation-drag start.
	double GizmoDragSpinSign = 1.;
	FVector2D GizmoDragScaleStartOffset = FVector2D::ZeroVector;
	//! The drag only modifies the selection once the cursor has actually moved, so that a simple
	//! click on the gizmo does not alter the selection.
	bool bGizmoDragCursorMoved = false;
};
