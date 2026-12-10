/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinSplineTool.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#include <Spline/ITwinSplineTool.h>

#include <Callouts/ITwinCallout.h>
#include <Spline/ITwinSplineGeometry.h>
#include <Spline/ITwinSplineHelper.h>
#include <CameraViewHelper.h>

#include <Math/UEMathConversion.h>
#include <IncludeCesium3DTileset.h>
#include <CesiumCartographicPolygon.h>
#include <CesiumPolygonRasterOverlay.h>
#include <Helpers/ITwinPickingResult.h>
#include <Helpers/WorldSingleton.h>
#include <ITwinGeolocation.h>
#include <ITwinIModel.h>
#include <ITwinTilesetAccess.h>
#include <Population/ITwinPopulationTool.h>


// UE headers
#include <Blueprint/SlateBlueprintLibrary.h>
#include <Blueprint/WidgetLayoutLibrary.h>
#include <Camera/CameraActor.h>
#include <Camera/CameraComponent.h>
#include <Components/SplineComponent.h>
#include <Components/SplineMeshComponent.h>
#include <Components/StaticMeshComponent.h>
#include <DrawDebugHelpers.h>
#include <EngineUtils.h>
#include <Engine/World.h>
#include <Framework/Application/SlateApplication.h>
#include <GameFramework/Pawn.h>
#include <GameFramework/PlayerController.h>
#include <Kismet/KismetSystemLibrary.h>
#include <Kismet/GameplayStatics.h>
#include <TimerManager.h>
#include <UObject/StrongObjectPtr.h>


#include <Compil/BeforeNonUnrealIncludes.h>
#	include <BeHeaders/Util/CleanUpGuard.h>
#	include <SDK/Core/Tools/Log.h>
#	include <SDK/Core/Visualization/SplinesManager.h>
#include <Compil/AfterNonUnrealIncludes.h>


namespace ITwin
{
	extern int32 GetLinkedTilesets(
		AITwinSplineTool::TilesetAccessArray& OutArray,
		AdvViz::SDK::ISplinePtr const& Spline,
		const UWorld* World);

	void TriggerCursorUpdate()
	{
		// Quick fix to make the new cursor appear.
		// from https://forums.unrealengine.com/t/mouse-cursor-not-changing-until-moved/290523/25
		auto& App = FSlateApplication::Get();
		App.SetAllUserFocusToGameViewport();
		App.QueryCursor();
	}
}

class AITwinSplineTool::FImpl
{
public:
	AITwinSplineTool& owner;

	bool bIsEnabled = false; // boolean used to switch on or off the spline tool

	AITwinSplineHelper* selectedSplineHelper = nullptr;
	bool duplicateWhenMovingPoint = false;
	int32 interactiveEditionStartPointIndex = 0;
	EITwinSplineToolMode ToolMode = EITwinSplineToolMode::Undefined;
	EITwinSplineUsage ToolUsage = EITwinSplineUsage::Undefined;
	std::shared_ptr<AdvViz::SDK::ISplinesManager> splinesManager;
	std::set<ITwin::ModelDecorationIdentifier> CutoutTargetIdentifiers;
	bool bAutoSelectCutoutTarget = false;
	bool bIsLoadingSpline = false;

	TArray<TWeakObjectPtr<const AActor>> ActorsExcludedFromPicking; // for interactive cut-out polygon creation
	TArray<TWeakObjectPtr<const AActor>> ActorsExcludedFromPicking_PointInsertion;

	//! True while the selected point is being dragged on the scene surface with the mouse.
	bool bMovingPointOnSurface = false;
	//! True if the current drag was initiated from the UI (2D gizmo press); in this case, the
	//! dedicated drag events are broadcast (see AITwinInteractiveTool::SelectionDragStartedEvent).
	bool bPointDragFromUI = false;
	//! Cursor position when the drag started; the point is only moved once the cursor has actually
	//! moved, so that a simple click just selects the point without snapping it to the surface.
	FVector2D DragStartCursorPos = FVector2D::ZeroVector;
	bool bDragCursorMoved = false;
	//! Offset (in viewport pixels) between the point's screen position and the cursor at drag start
	//! (the drag can be initiated by grabbing a gizmo arrow, which is offset from the point itself);
	//! preserved during the drag so that the point does not jump under the cursor.
	FVector2D DragPickOffsetPixels = FVector2D::ZeroVector;
	//! True while the drag only changes the height of the selection (vertical gizmo arrow).
	bool bDragHeightOnly = false;
	//! Selection location and cursor position (in viewport pixels) at the start of a height drag.
	FVector DragStartLocation = FVector::ZeroVector;
	FVector2D DragStartCursorPixel = FVector2D::ZeroVector;
	//! Actors ignored when projecting the dragged point onto the scene (all spline helpers).
	TArray<TWeakObjectPtr<const AActor>> ActorsExcludedFromPicking_PointDrag;

	FTimerHandle RefreshTimerHandle;

	bool bPreventDeletion = false; // workaround for duplicated events in iTS + shipping
	FTimerHandle PreventDeletionTimerHandle;

	// In interactive creation mode, avoid interference with the forms/annotations markers.
	TOptional<AITwinCallout::FInteractionDisablerScope> CalloutInteractionDisabler;

	static bool bAutomaticSplineVisibility;

	FImpl(AITwinSplineTool& inOwner);

	// Implementation of AITwinSplineTool functions
	AITwinSplineHelper* GetSelectedSpline() const;
	void SetSelectedSpline(AITwinSplineHelper* splineHelper, bool bHasJustDeletedSelectedSpline = false, bool bBroadcastSplineSelection = true);
	void SetSelectedPointIndex(int32 pointIndex, bool bBroadcastPointSelection = false);
	int32 GetSelectedPointIndex() const;
	bool HasSelection() const;
	void DeleteSelection();
	bool HasSelectedPoint() const;
	void DeleteSelectedSpline();
	void DeleteSpline(AITwinSplineHelper* SplineHelper, bool bTriggeredFromITS);
	bool CanDeletePoint() const;
	bool DeleteSelectedPoint();
	bool DuplicateSelectedPoint();
	bool InsertPointAt(AITwinSplineHelper* Spline, int32 PointIndex, FVector const& NewWorldPosition);
	void EnableDuplicationWhenMovingPoint(bool value);
	FTransform GetSelectionTransform() const;
	void OnSelectionTransformStarted();
	void OnSelectionTransformCompleted();
	void SetSelectionTransform(const FTransform& transform);

	//! Start moving the selected point on the scene surface.
	//! If bRequestedByUIWidget is false (viewport click), the move only starts if the mouse was
	//! actually pressed on the selected point's 3D mesh; if true (2D widget pin press), the pin press
	//! already proves it, and no verification is done.
	//! If bChangeHeightOnly is true, only the height of the selection follows the mouse motion.
	//! Returns true if the interactive move was started (or already in progress).
	bool StartMovingPointOnSurface(bool bRequestedByUIWidget = false, bool bChangeHeightOnly = false);
	//! Stop moving the selected point on the scene surface, if applicable.
	void StopMovingPointOnSurface();
	void SetEnabled(bool value);
	bool IsEnabled() const;
	void ResetToDefault();
	void BuildListOfActorsToExclude();
	void BuildListOfActorsToExcludeForPointInsertion();
	bool DoMouseClickAction();

	inline FHitResult DoPickingAtMousePosition(const TArray<TWeakObjectPtr<const AActor>>& ExcludedActors,
		FVector2D const* CustomMousePosition = nullptr) const;
	bool ActionOnTick(float DeltaTime);

	AITwinSplineHelper* AddSpline(FVector const& Position, TArray<FVector> const& CustomSplinePoints = {});

	bool LoadSpline(AdvViz::SDK::ISplinePtr const& Spline);

	bool GetSplineReferencePosition(FVector& RefLocation, FBox& OutBox,
		AITwinSplineHelper const* SpecificSpline = nullptr) const;
	bool GetOverviewCameraReferencePosition(FVector& RefLocation, FBox& OutBox,
		AITwinSplineHelper const* SpecificSpline = nullptr) const;

	EITwinSplineToolMode GetMode() const { return ToolMode; }
	void SetMode(EITwinSplineToolMode NewMode);

	//! Toggle interactive creation mode on/off. If the creation is toggled on for cut-out usage and
	//! \param bTriggeredFromITS Whether the event was triggered from iTwinStudio (as opposed to Unreal)
	//! \param bAutoSelectCutoutTarget If true, the cut-out target will be determined by the layer intersected
	//! upon the first click.
	//! Returns true if a new spline was finalized.
	bool ToggleInteractiveCreationMode(bool bTriggeredFromITS, bool bInAutoSelectCutoutTarget = false);
	void AbortInteractiveCreation(bool bTriggeredFromITS);

	//! Finalizes the interactive edition of an already existing spline.
	//! \param bTriggeredFromITS Whether the event was triggered from iTwinStudio (as opposed to Unreal)
	//! \param bValidateResult Whether to validate the result of the interactive edition
	//! \return Returns false if no interactive edition was in progress.
	bool FinishInteractiveSplineEdition(bool bTriggeredFromITS, bool bValidateResult);

	void SetAutoSelectCutoutTarget(bool bInAutoSelectCutoutTarget);

	EITwinSplineUsage GetUsage() const { return ToolUsage; }
	void SetUsage(EITwinSplineUsage NewUsage) { ToolUsage = NewUsage; }
	bool HasSameUsageAs(AITwinSplineHelper const* SplineHelper) const;

	EITwinTangentMode GetTangentMode() const;
	void SetTangentMode(EITwinTangentMode TangentMode);

	void RefreshScene(AITwinSplineHelper const* TargetSpline = nullptr);

	void TriggerDelayedRefresh();

	bool GetInvertSelectedSplineEffect() const;
	void SetInvertSelectedSplineEffect(bool bInvertEffect);

private:
	template <typename TFunc>
	void ForEachTargetTileset(TFunc const& Func) const;

	AITwinSplineHelper* CreateSpline(EITwinSplineUsage SplineUsage,
		std::optional<FVector> const& PositionOpt,
		AdvViz::SDK::ISplinePtr const& LoadedSpline,
		TArray<FVector> const& CustomSplinePoints = {});

	void RemoveCartographicPolygon(ACesiumCartographicPolygon* Polygon);
};

/*static*/ bool AITwinSplineTool::FImpl::bAutomaticSplineVisibility = true;

AITwinSplineTool::FImpl::FImpl(AITwinSplineTool& inOwner)
	: owner(inOwner)
{
}

void AITwinSplineTool::FImpl::SetMode(EITwinSplineToolMode NewMode)
{
	ToolMode = NewMode;

	// Manage callout interaction state.
	if (ToolMode == EITwinSplineToolMode::InteractiveCreation)
	{
		// During interactive creation, disable callout interactions.
		if (!CalloutInteractionDisabler.IsSet())
		{
			CalloutInteractionDisabler.Emplace(owner.GetWorld());
		}
	}
	else
	{
		CalloutInteractionDisabler.Reset();
	}
}

AITwinSplineHelper* AITwinSplineTool::FImpl::GetSelectedSpline() const
{
	return selectedSplineHelper;
}

void AITwinSplineTool::FImpl::SetSelectedSpline(AITwinSplineHelper* splineHelper,
	bool bHasJustDeletedSelectedSpline /*= false*/,
	bool bBroadcastSplineSelection /*= true*/)
{
	// While the selected point is being moved on the scene surface, re-selecting the same spline must
	// not reset the point selection (which would abort the move). This typically happens when iTwin
	// Studio echoes the selection back to Unreal during the drag (see UClippingItsProxy).
	if (bMovingPointOnSurface && splineHelper == selectedSplineHelper)
		return;

	AITwinSplineHelper* const previouslySelected = selectedSplineHelper;
	const bool bChangeSelection = (selectedSplineHelper != splineHelper);
	if (bChangeSelection)
	{
		// Only one spline selected at a time.
		if (selectedSplineHelper && !bHasJustDeletedSelectedSpline)
		{
			selectedSplineHelper->SetSelected(false);
		}
		selectedSplineHelper = splineHelper;
		if (selectedSplineHelper)
		{
			selectedSplineHelper->SetSelected(true);
		}
	}
	if (selectedSplineHelper)
	{
		if (bAutoSelectCutoutTarget && bChangeSelection)
		{
			// Gather the tilesets influenced by this cutout polygon.
			AITwinSplineTool::TilesetAccessArray Targets;
			ITwin::GetLinkedTilesets(Targets, selectedSplineHelper->GetAVizSpline(), owner.GetWorld());
			owner.SetCutoutTargets(std::move(Targets));
		}
		selectedSplineHelper->SetSelectedPointIndex(-1);
	}

	if (bChangeSelection)
	{
		// AzDev#1967146: when a polygon is selected, the other ones are all hidden:
		if (selectedSplineHelper)
		{
			for (TActorIterator<AITwinSplineHelper> SplineIter(owner.GetWorld()); SplineIter; ++SplineIter)
			{
				if (HasSameUsageAs(*SplineIter))
					SplineIter->SetActorHiddenInGame(!SplineIter->IsSelected());
			}
		}
		else
		{
			// Restore visibility
			bool bShowProxies = IsEnabled();
			if (previouslySelected && !bHasJustDeletedSelectedSpline)
			{
				bShowProxies = !previouslySelected->IsHidden();
			}
			for (TActorIterator<AITwinSplineHelper> SplineIter(owner.GetWorld()); SplineIter; ++SplineIter)
			{
				if (bHasJustDeletedSelectedSpline && previouslySelected == (*SplineIter))
					continue;
				if (HasSameUsageAs(*SplineIter))
					SplineIter->SetActorHiddenInGame(!bShowProxies);
			}
		}
	}

	// NB. Deletion event will be triggered differently.
	if (!bHasJustDeletedSelectedSpline && bBroadcastSplineSelection)
	{
		owner.SplineSelectionEvent.Broadcast();
	}
}

void AITwinSplineTool::FImpl::SetSelectedPointIndex(int32 PointIndex, bool bBroadcastPointSelection /*= false*/)
{
	// Do not let a selection reset abort an ongoing interactive point move (see SetSelectedSpline).
	if (bMovingPointOnSurface && PointIndex == INDEX_NONE)
		return;

	if (selectedSplineHelper)
	{
		selectedSplineHelper->SetSelectedPointIndex(PointIndex);

		if (bBroadcastPointSelection)
		{
			owner.SplinePointSelectedEvent.Broadcast();
		}
	}
}

int32 AITwinSplineTool::FImpl::GetSelectedPointIndex() const
{
	if (selectedSplineHelper)
		return selectedSplineHelper->GetSelectedPointIndex();
	else
		return INDEX_NONE;
}

bool AITwinSplineTool::FImpl::HasSelection() const
{
	return IsValid(selectedSplineHelper);
}

void AITwinSplineTool::FImpl::DeleteSelection()
{
	if (HasSelection() && !bPreventDeletion)
	{
		// For some reason, at least on my machine, the DEL key event was triggered more than once, leading
		// to delete progressively the whole spline.
		// As I already experienced some strange behaviors specific to my machine, I prefer adding a basic
		// protection rather than modifying the blueprint managing those events.
		bPreventDeletion = true;

		BE_LOGI("ITwinAdvViz", "[SplineTool] Deleting selection (selected point: "
			<< GetSelectedPointIndex() << " / total number of points: "
			<< selectedSplineHelper->GetNumberOfSplinePoints()
			<< ")");

		if (CanDeletePoint())
		{
			DeleteSelectedPoint();
		}
		else
		{
			DeleteSelectedSpline();
		}
		owner.SplineEditionEvent.Broadcast();

		// Re-enable deletion after a short delay.
		AITwinSplineTool* SplineToolActor = &owner;
		owner.GetWorld()->GetTimerManager().SetTimer(PreventDeletionTimerHandle,
			FTimerDelegate::CreateLambda([this, SplineToolActor = TWeakObjectPtr<AITwinSplineTool>(SplineToolActor)]
		{
			if (SplineToolActor.IsValid())
				bPreventDeletion = false;
		}),
			0.5f /* in seconds*/, false);
	}
}

void AITwinSplineTool::FImpl::DeleteSpline(AITwinSplineHelper* SplineHelper, bool bTriggeredFromITS)
{
	const bool bIsSelectedSpline = (SplineHelper == selectedSplineHelper);

	owner.SplineBeforeRemovedEvent.Broadcast(SplineHelper, bTriggeredFromITS);

	SplineHelper->DeleteCartographicPolygons([this](ACesiumCartographicPolygon* Polygon)
	{
		RemoveCartographicPolygon(Polygon);
	});

	if (splinesManager)
	{
		splinesManager->RemoveSpline(SplineHelper->GetAVizSpline());
	}
	SplineHelper->Destroy();
	if (bIsSelectedSpline)
	{
		SetSelectedSpline(nullptr, /*bHasJustDeletedSelectedSpline*/true);
	}

	owner.SplineRemovedEvent.Broadcast();
	owner.SplineEditionEvent.Broadcast();
}

void AITwinSplineTool::FImpl::DeleteSelectedSpline()
{
	if (HasSelection())
	{
		DeleteSpline(selectedSplineHelper, /*bTriggeredFromITS*/false);
	}
}

bool AITwinSplineTool::FImpl::HasSelectedPoint() const
{
	return HasSelection() && GetSelectedPointIndex() >= 0;
}

bool AITwinSplineTool::FImpl::CanDeletePoint() const
{
	// The minimum number of spline points for a cut-out polygon is 3, because we can't cut anything
	// with a segment...
	return HasSelectedPoint() && selectedSplineHelper->CanDeletePoint();
}

bool AITwinSplineTool::FImpl::DeleteSelectedPoint()
{
	if (!CanDeletePoint())
		return false;

	int32 SelectedPoint = GetSelectedPointIndex();
	const bool bDeleted = selectedSplineHelper->DeletePoint(SelectedPoint);

	if (bDeleted)
	{
		// Select the next point in the spline (most of the time, we can just keep current index unchanged,
		// since the point was just removed. The only exception is when we deleted the last one => then we
		// loop...)
		if (SelectedPoint >= selectedSplineHelper->GetNumberOfSplinePoints())
		{
			SelectedPoint = 0;
		}
		if (ensure(SelectedPoint < selectedSplineHelper->GetNumberOfSplinePoints()))
		{
			SetSelectedPointIndex(SelectedPoint);

			owner.SplinePointRemovedEvent.Broadcast();
		}
		else
		{
			// Should not happen as we enforce keeping at least 3 points...
			SetSelectedPointIndex(-1);

			owner.SplinePointRemovedEvent.Broadcast();
			owner.SplineEditionEvent.Broadcast();
		}
		TriggerDelayedRefresh();
	}

	return bDeleted;
}

bool AITwinSplineTool::FImpl::DuplicateSelectedPoint()
{
	if (HasSelectedPoint())
	{
		return selectedSplineHelper->DuplicatePoint(GetSelectedPointIndex());
	}
	return false;
}

void AITwinSplineTool::FImpl::EnableDuplicationWhenMovingPoint(bool value)
{
	duplicateWhenMovingPoint = value;
}

FTransform AITwinSplineTool::FImpl::GetSelectionTransform() const
{
	if (IsValid(selectedSplineHelper))
	{
		const int32 selectedPointIndex = GetSelectedPointIndex();
		if (selectedPointIndex >= 0 &&
			selectedPointIndex < selectedSplineHelper->GetNumberOfSplinePoints())
		{
			FVector pos = selectedSplineHelper->GetLocationAtSplinePoint(selectedPointIndex);
			FTransform tm = selectedSplineHelper->GetActorTransform();
			tm.SetTranslation(pos);
			return tm;
		}
		else
		{
			return selectedSplineHelper->GetTransformForUserInteraction();
		}
	}

	return FTransform();
}

void AITwinSplineTool::FImpl::OnSelectionTransformStarted()
{
	if (IsValid(selectedSplineHelper))
	{
		if (HasSelectedPoint())
		{
			if (ToolMode != EITwinSplineToolMode::InteractiveCreation)
			{
				owner.SplinePointMovingStartedEvent.Broadcast();
				StartMovingPointOnSurface();
			}
		}
		else
		{
			owner.SplineMovingStartedEvent.Broadcast();
		}
	}
}

void AITwinSplineTool::FImpl::OnSelectionTransformCompleted()
{
	StopMovingPointOnSurface();
}

bool AITwinSplineTool::FImpl::StartMovingPointOnSurface(bool bRequestedByUIWidget /*= false*/,
	bool bChangeHeightOnly /*= false*/)
{
	if (bMovingPointOnSurface)
		return true;
	if (!IsEnabled() || GetMode() == EITwinSplineToolMode::InteractiveCreation)
		return false;
	if (!IsValid(selectedSplineHelper))
		return false;
	// The drag can concern the selected point, or the whole spline if no point is selected (the 2D
	// move gizmo is also shown for whole-spline selections).
	const bool bDraggingPoint = HasSelectedPoint();
	if (bDraggingPoint && !selectedSplineHelper->IsPointEditionAllowed())
		return false;
	if (!bRequestedByUIWidget)
	{
		// In 2D mode, the drag is initiated by grabbing the 2D move gizmo (see
		// StartMovingSelectionOnSurfaceImpl); dragging a whole spline is only started this way.
		if (AITwinSplineHelper::Is2DDrawingEnabled() || !bDraggingPoint)
			return false;
		// Only start the interactive move if the mouse was actually pressed on the selected point.
		// Tilesets are ignored, as done for point selection/insertion: the points lie on the scene
		// surface, so a raw trace would hit the ground before the point mesh.
		// NB: test USplineMeshComponent before UStaticMeshComponent, as the former inherits the latter.
		const FHitResult HitResult = DoPickingAtMousePosition(ActorsExcludedFromPicking_PointInsertion);
		if (HitResult.GetActor() != selectedSplineHelper
			|| !HitResult.GetComponent()
			|| HitResult.GetComponent()->IsA(USplineMeshComponent::StaticClass())
			|| !HitResult.GetComponent()->IsA(UStaticMeshComponent::StaticClass()))
		{
			return false;
		}
		const int32 HitPointIndex = selectedSplineHelper->FindPointIndexFromMeshComponent(
			Cast<UStaticMeshComponent>(HitResult.GetComponent()));
		if (HitPointIndex == INDEX_NONE || HitPointIndex != GetSelectedPointIndex())
			return false;
	}

	// While dragging, the spline meshes follow the cursor and would be picked themselves, so all
	// spline helpers are excluded when projecting the selection onto the scene surface.
	ActorsExcludedFromPicking_PointDrag.Reset();
	TArray<const AActor*> SplineHelperActors;
	ITwin::AppendSplineHelpers(SplineHelperActors, owner.GetWorld());
	for (const AActor* SplineActor : SplineHelperActors)
	{
		ActorsExcludedFromPicking_PointDrag.Push(SplineActor);
	}

	bMovingPointOnSurface = true;
	bPointDragFromUI = bRequestedByUIWidget;
	bDragHeightOnly = bChangeHeightOnly;
	bDragCursorMoved = false;
	DragStartCursorPos = FSlateApplication::IsInitialized()
		? FSlateApplication::Get().GetCursorPos() : FVector2D::ZeroVector;
	DragStartLocation = GetSelectionTransform().GetLocation();

	// Prevent the camera from moving while dragging the point (same pattern as the population
	// tool's brush mode).
	APlayerController* PlayerController = owner.GetWorld()->GetFirstPlayerController();
	if (ensure(PlayerController))
	{
		PlayerController->SetIgnoreLookInput(true);
	}

	// Record the offset between the selection's screen position and the cursor, so that it keeps its
	// relative position under the cursor during the drag (the drag may start on a gizmo arrow, which
	// is offset from the selection itself). For height drags, record the start cursor position (the
	// height then follows the vertical cursor motion).
	DragPickOffsetPixels = FVector2D::ZeroVector;
	DragStartCursorPixel = FVector2D::ZeroVector;
	if (PlayerController && FSlateApplication::IsInitialized())
	{
		FVector2D CursorPixel, CursorViewport;
		USlateBlueprintLibrary::AbsoluteToViewport(owner.GetWorld(),
			FSlateApplication::Get().GetCursorPos(), CursorPixel, CursorViewport);
		DragStartCursorPixel = CursorPixel;
		FVector2D SelectionScreen;
		if (PlayerController->ProjectWorldLocationToScreen(
				DragStartLocation,
				SelectionScreen, true /*bPlayerViewportRelative*/))
		{
			DragPickOffsetPixels = SelectionScreen - CursorPixel;
		}
	}

	if (bPointDragFromUI)
	{
		// Notify the listeners which are notified by the application upon viewport gestures (here the
		// mouse press was consumed at the Slate level, so the application mouse bindings did not fire).
		OnSelectionTransformStarted();
		// Dedicated event allowing the application to record the gesture (typically for undo/redo).
		owner.SelectionDragStartedEvent.Broadcast();
	}
	return true;
}

void AITwinSplineTool::FImpl::StopMovingPointOnSurface()
{
	if (!bMovingPointOnSurface)
		return;
	bMovingPointOnSurface = false;
	bDragHeightOnly = false;
	ActorsExcludedFromPicking_PointDrag.Reset();

	APlayerController* PlayerController = owner.GetWorld()->GetFirstPlayerController();
	if (PlayerController)
	{
		PlayerController->SetIgnoreLookInput(false);
	}

	if (bPointDragFromUI)
	{
		bPointDragFromUI = false;
		// Let the application finalize the gesture (typically create an undo entry).
		owner.SelectionDragCompletedEvent.Broadcast();
	}
}

void AITwinSplineTool::FImpl::SetSelectionTransform(const FTransform& transform)
{
	if (IsValid(selectedSplineHelper))
	{
		if (HasSelectedPoint())
		{
			const int32 selectedPointIndex_Cur = GetSelectedPointIndex();
			int32 selectedPointIndex = selectedPointIndex_Cur;

			FVector position = transform.GetLocation();

			if (selectedSplineHelper->GetLocationAtSplinePoint(selectedPointIndex) !=
				position)
			{
				if (duplicateWhenMovingPoint)
				{
					selectedSplineHelper->DuplicatePoint(selectedPointIndex, position);
					duplicateWhenMovingPoint = false;
				}

				selectedSplineHelper->SetLocationAtSplinePoint(selectedPointIndex, position);
			}

			// DuplicatePoint can modify selectedPointIndex...
			if (selectedPointIndex != selectedPointIndex_Cur)
			{
				SetSelectedPointIndex(selectedPointIndex);
			}
		}
		else
		{
			selectedSplineHelper->SetTransformFromUserInteraction(transform);
		}
		owner.SplinePointMovedEvent.Broadcast(false /*bMovedInITS*/);

		TriggerDelayedRefresh();
	}
}

void AITwinSplineTool::FImpl::SetEnabled(bool value)
{
	if (value != this->bIsEnabled)
	{
		this->bIsEnabled = value;

		if (FImpl::bAutomaticSplineVisibility)
		{
			// Show/hide splines helpers matching the current usage
			TArray<AActor*> splineHelpers;
			UGameplayStatics::GetAllActorsOfClass(
				owner.GetWorld(), AITwinSplineHelper::StaticClass(), splineHelpers);
			for (auto splineHelper : splineHelpers)
			{
				bool bHideSpline = !this->bIsEnabled;
				if (this->bIsEnabled)
				{
					// Only display splines of the selected usage, and linked to the current model, if any.
					auto const SplHelper = Cast<AITwinSplineHelper>(splineHelper);
					bHideSpline = SplHelper->GetUsage() != this->GetUsage()
						|| SplHelper->GetLinkedModels() != this->CutoutTargetIdentifiers;
				}
				splineHelper->SetActorHiddenInGame(bHideSpline);
			}
		}

		if (this->bIsEnabled)
		{
			BuildListOfActorsToExcludeForPointInsertion();
		}
		else
		{
			StopMovingPointOnSurface();
			SetSelectedSpline(nullptr);
		}
	}
}

bool AITwinSplineTool::FImpl::IsEnabled() const
{
	return bIsEnabled;
}

void AITwinSplineTool::FImpl::ResetToDefault()
{
}

void AITwinSplineTool::FImpl::BuildListOfActorsToExclude()
{
	ActorsExcludedFromPicking.Reset();
	if (GetUsage() == EITwinSplineUsage::MapCutout
		&& GetMode() == EITwinSplineToolMode::InteractiveCreation)
	{
		// Exclude all tilesets from picking, except those matching the selected layer.
		ITwin::IterateAllITwinTilesets([this](FITwinTilesetAccess const& TilesetAccess)
		{
			if (!CutoutTargetIdentifiers.contains(TilesetAccess.GetDecorationKey()))
			{
				const AActor* TilesetActor = TilesetAccess.GetTileset();
				if (TilesetActor)
				{
					ActorsExcludedFromPicking.Push(TilesetActor);
				}
			}
		}, owner.GetWorld());
	}
}

void AITwinSplineTool::FImpl::BuildListOfActorsToExcludeForPointInsertion()
{
	// For interactive point insertion, we exclude all tilesets
	ActorsExcludedFromPicking_PointInsertion.Reset();
	ITwin::IterateAllITwinTilesets([this](FITwinTilesetAccess const& TilesetAccess)
	{
		const AActor* TilesetActor = TilesetAccess.GetTileset();
		if (TilesetActor)
		{
			ActorsExcludedFromPicking_PointInsertion.Push(TilesetActor);
		}
	}, owner.GetWorld());
}

bool AITwinSplineTool::FImpl::InsertPointAt(AITwinSplineHelper* Spline, int32 PointIndex, FVector const& WorldPosition)
{
	if (!ensure(Spline != nullptr))
	{
		return false;
	}
	// Select the spline if not already selected, to make sure the new point gets properly selected and the
	// relevant events are triggered.
	if (Spline != selectedSplineHelper)
	{
		SetSelectedSpline(Spline);
	}
	const int32 NewPointIndex = Spline->InsertPointAt(PointIndex, WorldPosition);
	if (NewPointIndex != INDEX_NONE)
	{
		SetSelectedPointIndex(NewPointIndex, /*bBroadcastPointSelection*/true);
		owner.SplineSelectionEvent.Broadcast();
		owner.InteractiveCreationCompletedEvent.Broadcast(&owner, /*bTriggeredFromITS*/false);
		owner.SplinePointAddedEvent.Broadcast();
		return true;
	}
	else
	{
		return false;
	}
}

bool AITwinSplineTool::FImpl::HasSameUsageAs(AITwinSplineHelper const* SplineHelper) const
{
	return this->GetUsage() == SplineHelper->GetUsage()
		|| (owner.IsUsedForPathAnim() && SplineHelper->IsUsedForPathAnim()) 
		|| (owner.IsPopulationTool() && SplineHelper->IsUsedForPopulation());
}

bool AITwinSplineTool::FImpl::DoMouseClickAction()
{
	// During interactive creation, we should ignore the last point, which always follows the mouse and thus
	// could "hide" the last validated spline point, preventing us from stopping the polygon through a
	// double-click or click on last point.
	TArray<UPrimitiveComponent*> ComponentsToIgnore;
	if (GetMode() == EITwinSplineToolMode::InteractiveCreation && HasSelection())
	{
		UStaticMeshComponent* Last3DPoint = selectedSplineHelper->GetLastPointMeshComponent();
		if (Last3DPoint)
		{
			ComponentsToIgnore.Push(Last3DPoint);
		}
	}

	TArray<const AActor*> ActorsToToIgnore;
	// For point insertion, we should ignore tilesets (as done in Tick to change the cursor).
	if (GetMode() != EITwinSplineToolMode::InteractiveCreation)
	{
		for (auto const& Excluded : ActorsExcludedFromPicking_PointInsertion)
		{
			if (Excluded.IsValid())
				ActorsToToIgnore.Push(Excluded.Get());
		}
	}

	FITwinPickingResult PickingResult;
	FHitResult hitResult = owner.DoPickingAtMousePosition(&PickingResult, std::move(ActorsToToIgnore), std::move(ComponentsToIgnore));
	AActor* hitActor = hitResult.GetActor();

	if (GetMode() == EITwinSplineToolMode::InteractiveCreation)
	{
		BE_ASSERT(!selectedSplineHelper || selectedSplineHelper->IsInteractiveCreationInProgress());

		if (hitActor)
		{
			if (!HasSelection())
			{
				// Start a new spline.
				if (bAutoSelectCutoutTarget)
				{
					// Determine the cut-out target from the hit layer.
					TilesetAccessArray Targets;
					auto HitTileset = ITwin::GetTilesetAccess(hitActor);
					if (HitTileset)
					{
						// We now use per layer influence: only the picked tileset will be cut.
						Targets.Push(std::move(HitTileset));
					}
					owner.SetCutoutTargets(std::move(Targets));

					BuildListOfActorsToExclude();
				}
				AITwinSplineHelper* NewSplineHelper = CreateSpline(ToolUsage, hitResult.ImpactPoint, {});
				SetSelectedSpline(NewSplineHelper);
				if (NewSplineHelper)
				{
					// Mark the spline as being interactively created, so that it can adapt its behavior
					// accordingly (e.g. for point validation and selection, or display of control points).
					NewSplineHelper->SetInteractiveCreationInProgress(true);

					if (owner.IsUsedForPathAnim() || NewSplineHelper->GetUsage() == EITwinSplineUsage::PopulationPath)
					{
						NewSplineHelper->SetTangentMode(EITwinTangentMode::Smooth);
						NewSplineHelper->SetClosedLoop(false);
					}

					// Select the last point of the created spline
					SetSelectedPointIndex(NewSplineHelper->GetNumberOfSplinePoints() - 1);
				}
			}
			// If the user clicks on the 1st or last point of current polygon, stop the drawing.
			bool bStopDrawing = false;
			if (hitActor == selectedSplineHelper
				&& hitResult.GetComponent()
				&& hitResult.GetComponent()->IsA(UStaticMeshComponent::StaticClass()))
			{
				const int32 NumPoints = selectedSplineHelper->GetNumberOfSplinePoints();
				const int32 PointIndex = selectedSplineHelper->FindPointIndexFromMeshComponent(
					Cast<UStaticMeshComponent>(hitResult.GetComponent()));
				// NB: we test n-2 below, as this is the last point actually validated by the user ; the last
				// point, during interactive drawing, is always following the mouse...
				if (PointIndex != INDEX_NONE &&
					(PointIndex == 0 || PointIndex == NumPoints - 2))
				{
					bStopDrawing = true;
					ToggleInteractiveCreationMode(/*bTriggeredFromITS*/false);
				}
			}

			if (!bStopDrawing && HasSelectedPoint())
			{
				// Immediately duplicate the current point, so that the user can start moving the next one
				// interactively.
				DuplicateSelectedPoint();

				SetSelectedPointIndex(selectedSplineHelper->GetNumberOfSplinePoints() - 1);
			}
		}
	}
	else
	{
		AITwinSplineHelper* NewlySelectedSpline = nullptr;
		if (hitActor && hitActor->IsA(AITwinSplineHelper::StaticClass()))
		{
			NewlySelectedSpline = Cast<AITwinSplineHelper>(hitActor);
			// Note: in case of path animation, path spline and spline tool might have mismatching usages (in particular, in selection mode, when spline tool corresponds
			// to path animation in general and the spline - to a particular path type)
			if (NewlySelectedSpline && !HasSameUsageAs(NewlySelectedSpline))
			{
				NewlySelectedSpline = nullptr;
			}
		}

		if (NewlySelectedSpline)
		{
			AITwinSplineHelper* const splineHelper = NewlySelectedSpline;

			// AzDev#1967146: point selection/insertion is now only possible for the selected polygon.
			const bool bAllowPointSelectionOrInsertion = (splineHelper == GetSelectedSpline());

			SetSelectedSpline(splineHelper);

			if (bAllowPointSelectionOrInsertion && hitResult.GetComponent())
			{
				// NB test USplineMeshComponent *before* UStaticMeshComponent, as USplineMeshComponent
				// inherits UStaticMeshComponent...
				if (hitResult.GetComponent()->IsA(USplineMeshComponent::StaticClass()))
				{
					// Insert new point when clicking on an existing segment.
					// Same remark as in #ActionOnTick regarding 2D drawing.
					const int32 HitSegmentIndex = AITwinSplineHelper::Is2DDrawingEnabled()
						? INDEX_NONE
						: splineHelper->FindSegmentIndexFromSplineComponent(
							Cast<USplineMeshComponent>(hitResult.GetComponent()));
					if (HitSegmentIndex != INDEX_NONE)
					{
						InsertPointAt(splineHelper, HitSegmentIndex + 1, hitResult.ImpactPoint);
					}
				}
				else if (hitResult.GetComponent()->IsA(UStaticMeshComponent::StaticClass()))
				{
					int32 pointIndex = splineHelper->FindPointIndexFromMeshComponent(
						Cast<UStaticMeshComponent>(hitResult.GetComponent()));

					if (pointIndex != INDEX_NONE)
					{
						SetSelectedPointIndex(pointIndex, /*bBroadcastPointSelection*/true);

						// Allow moving the point on the scene surface in the same click-and-drag
						// gesture (if the mouse button was already released, the interactive move
						// will be stopped on the next tick).
						StartMovingPointOnSurface();
					}
				}
			}
			return true;
		}
		// Test if the line intersects the interior of one of the splines.
		// We use a coarse approximation (polygon composed of the control points), which is correct for
		// cartographic polygons...)
		for (TActorIterator<AITwinSplineHelper> SplineIter(owner.GetWorld()); SplineIter; ++SplineIter)
		{
			if (HasSameUsageAs(*SplineIter)	&& !SplineIter->IsHidden())
			{
				// For closed loops, we can use the polygon intersection test.
				if (SplineIter->IsClosedLoop()
					&& SplineIter->DoesLineIntersectSplinePolygon(PickingResult.TraceStart, PickingResult.TraceEnd))
				{
					SetSelectedSpline(*SplineIter);
					return true;
				}
			}
		}

		if (AITwinSplineHelper::Is2DDrawingEnabled())
		{
			// For open splines (or even closed ones, if they have a complex geometry), we work on their
			// 2D projection.
			const FVector2D MouseAbsolutePosition = UWidgetLayoutLibrary::GetMousePositionOnPlatform();
			double ClosestDistance_2D = -1.;
			AITwinSplineHelper* ClosestSpline = AITwinSplineHelper::FindClosestSplineToScreenPosition(
				MouseAbsolutePosition,
				ClosestDistance_2D,
				[](const AITwinSplineHelper& Spline) -> bool
			{
				// Ignore cube edges here.
				return Spline.GetUsage() == EITwinSplineUsage::EdgeDisplayHelper;
			});
			// Use an arbitrary threshold to avoid selecting a spline too far from the mouse position.
			if (ClosestSpline && ClosestDistance_2D < 18.)
			{
				SetSelectedSpline(ClosestSpline);
				return true;
			}
		}

		// No spline selected => reset selection.
		SetSelectedSpline(nullptr);
	}
	return false;
}

inline
FHitResult AITwinSplineTool::FImpl::DoPickingAtMousePosition(const TArray<TWeakObjectPtr<const AActor>>& ExcludedActors,
	FVector2D const* CustomMousePosition /*= nullptr*/) const
{
	TArray<const AActor*> ActorsToExclude;
	for (auto const& Excluded : ExcludedActors)
	{
		if (Excluded.IsValid())
			ActorsToExclude.Push(Excluded.Get());
	}
	return owner.DoPickingAtMousePosition(nullptr, std::move(ActorsToExclude), {}, CustomMousePosition);
}

bool AITwinSplineTool::FImpl::ActionOnTick(float DeltaTime)
{
	if (GetMode() != EITwinSplineToolMode::InteractiveCreation)
	{
		if (bMovingPointOnSurface)
		{
			// NB: the mouse state is queried at the Slate level: when the drag is initiated from the 2D
			// widget pins, the press/release are consumed by Slate and never reach the player input.
			const bool bLeftMouseButtonDown = FSlateApplication::IsInitialized()
				&& FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton);
			// Safety: stop the interactive move if the selection was lost or if the mouse button was
			// released without the tool being notified.
			if (!HasSelection() || !bLeftMouseButtonDown)
			{
				StopMovingPointOnSurface();
			}
			else
			{
				// Only move the point once the cursor has actually moved, so that a simple click just
				// selects the point without snapping it to the surface below the mouse.
				if (!bDragCursorMoved && FSlateApplication::IsInitialized())
				{
					constexpr double DragThresholdSquared = 9.0; // 3 pixels
					bDragCursorMoved = FVector2D::DistSquared(
						FSlateApplication::Get().GetCursorPos(), DragStartCursorPos) > DragThresholdSquared;
				}
				if (bDragCursorMoved)
				{
					// The cursor position is queried at the Slate level: when the drag is initiated from
					// UI widgets, the pressed button holds the Slate mouse capture, so the game viewport
					// does not receive mouse-move events and its cached cursor position (used by default
					// for picking) stays frozen at the press position.
					FVector2D PixelPos, ViewportPos;
					USlateBlueprintLibrary::AbsoluteToViewport(owner.GetWorld(),
						FSlateApplication::Get().GetCursorPos(), PixelPos, ViewportPos);
					if (bDragHeightOnly)
					{
						// Change the height of the selection, following the vertical cursor motion.
						APlayerController* PlayerController = owner.GetWorld()->GetFirstPlayerController();
						FVector2D BasePixel, UpPixel;
						constexpr double ProbeDist = 100.; // 1 meter
						if (PlayerController
							&& PlayerController->ProjectWorldLocationToScreen(DragStartLocation, BasePixel, true)
							&& PlayerController->ProjectWorldLocationToScreen(
								DragStartLocation + FVector(0., 0., ProbeDist), UpPixel, true)
							&& FMath::Abs(BasePixel.Y - UpPixel.Y) > UE_KINDA_SMALL_NUMBER)
						{
							const double PixelsPerProbe = BasePixel.Y - UpPixel.Y; // >0: world up is screen up
							const double DeltaZ =
								(DragStartCursorPixel.Y - PixelPos.Y) * ProbeDist / PixelsPerProbe;
							FTransform TM = GetSelectionTransform();
							TM.SetTranslation(owner.SnapGizmoLocationToGround(
								DragStartLocation + FVector(0., 0., DeltaZ)));
							SetSelectionTransform(TM);
						}
					}
					else
					{
						// Make the selection follow the scene surface under the mouse.
						// Keep the initial offset between the cursor and the selection (the drag may have
						// been started by grabbing a gizmo arrow, slightly offset from it).
						PixelPos += DragPickOffsetPixels;
						FHitResult HitResult = DoPickingAtMousePosition(ActorsExcludedFromPicking_PointDrag, &PixelPos);
						AActor* HitActor = HitResult.GetActor();
						if (HitActor && !HitActor->IsA(AITwinSplineHelper::StaticClass()))
						{
							// Use the selection transform as base, to also support whole-spline drags
							// (SetSelectionTransform then moves the whole spline to the new location).
							FTransform TM = GetSelectionTransform();
							TM.SetTranslation(HitResult.ImpactPoint);
							SetSelectionTransform(TM);
						}
					}
				}
				return true;
			}
		}

		// N.B. In 2D mode, point insertion is managed by the Unreal widget
		// (see UITwinSplineHelper2DWidgetImpl).
		if (IsEnabled() && !AITwinSplineHelper::Is2DDrawingEnabled())
		{
			// Change the cursor if the mouse is hovering one spline segment (in this case, a click will
			// insert a point).
			int32 HitSegmentIndex = INDEX_NONE;
			FHitResult HitResult = DoPickingAtMousePosition(ActorsExcludedFromPicking_PointInsertion);
			AActor* HitActor = HitResult.GetActor();
			if (HitActor && HitActor->IsA(AITwinSplineHelper::StaticClass())
				&& HitResult.GetComponent()
				&& HitResult.GetComponent()->IsA(USplineMeshComponent::StaticClass()))
			{
				// Check if point insertion is allowed for the spline.
				AITwinSplineHelper const* SplineHelper = Cast<AITwinSplineHelper const>(HitActor);
				if (SplineHelper->IsPointEditionAllowed())
				{
					HitSegmentIndex = SplineHelper->FindSegmentIndexFromSplineComponent(
						Cast<USplineMeshComponent>(HitResult.GetComponent()));
				}
			}
			APlayerController* PlayerController = owner.GetWorld()->GetFirstPlayerController();
			if (PlayerController)
			{
				auto const OldCursor(PlayerController->CurrentMouseCursor);
				if (HitSegmentIndex != INDEX_NONE)
				{
					PlayerController->CurrentMouseCursor = EMouseCursor::Crosshairs;
				}
				else
				{
					PlayerController->CurrentMouseCursor = PlayerController->DefaultMouseCursor;
				}
				if (OldCursor != PlayerController->CurrentMouseCursor)
				{
					// Make sure the new cursor appears.
					ITwin::TriggerCursorUpdate();
				}
			}
		}

		return false;
	}
	if (!HasSelectedPoint())
		return false;

	// Try to project the selected point on the object below it, under the mouse.
	// Note that we restrict the picking on the layer currently selected for polygon creation:
	FHitResult HitResult = DoPickingAtMousePosition(ActorsExcludedFromPicking);
	AActor* HitActor = HitResult.GetActor();
	if (HitActor && !HitActor->IsA(AITwinSplineHelper::StaticClass()))
	{
		FTransform TM = selectedSplineHelper->GetActorTransform();
		TM.SetTranslation(HitResult.ImpactPoint);
		SetSelectionTransform(TM);
		return true;
	}
	return false;
}


namespace ITwin
{
	// Deactivate a given polygon, either by deactivating the raster overlay if it contains just this
	// polygon and bForceRemoveIt is false, or by removing it.
	bool DeactivateCutoutPolygon(FITwinTilesetAccess const& TilesetAccess,
		ACesiumCartographicPolygon* Polygon,
		bool bForceRemoveIt)
	{
		if (!ensure(Polygon))
			return false;
		if (!TilesetAccess.HasTileset())
			return false;
		ACesium3DTileset& Tileset = *TilesetAccess.GetMutableTileset();
		bool bRemoved = false;
		bool bDeactivated = false;
		UCesiumPolygonRasterOverlay* RasterOverlay = GetCutoutOverlay(Tileset);
		if (RasterOverlay)
		{
			const int32 index = RasterOverlay->Polygons.Find(Polygon);
			if (index != INDEX_NONE)
			{
				if (bForceRemoveIt || RasterOverlay->Polygons.Num() > 1)
				{
					RasterOverlay->Polygons.RemoveAt(index);
					bRemoved = true;

					if (RasterOverlay->InvertSelection &&
						RasterOverlay->Polygons.IsEmpty())
					{
						// If no more polygons are left in an inverted raster overlay, reset the inversion
						// or the tileset will be totally invisible (all tiles being excluded...)
						RasterOverlay->InvertSelection = false;
					}
				}
				else
				{
					// Optimization: instead of removing the polygon, which implies to refresh the whole
					// tileset, just deactivate the overlay.
					// This improves usual cases for AzDev#1995643 - however, as soon as a tileset has more
					// than one cutout polygon, we can no longer do this because a Cesium raster overlay
					// bakes all polygon effects in one texture (one texture per tile of course).
					RasterOverlay->Deactivate();
					bDeactivated = true;
				}
			}
		}
		if (bRemoved)
		{
			TilesetAccess.RefreshTileset();
		}
		return bRemoved || bDeactivated;
	}

	bool RemoveCutoutPolygon(FITwinTilesetAccess const& TilesetAccess, ACesiumCartographicPolygon* Polygon)
	{
		return DeactivateCutoutPolygon(TilesetAccess, Polygon, true /*bForceRemoveIt*/);
	}

	inline bool AddCutoutPolygonToOverlay(UCesiumPolygonRasterOverlay& RasterOverlay, ACesiumCartographicPolygon* Polygon)
	{
		if (RasterOverlay.Polygons.Find(Polygon) != INDEX_NONE)
			return false;

		RasterOverlay.Polygons.Push(Polygon);
		// If we have previously flipped this polygon effect, we may have deactivated the raster overlay
		// (see #RemoveCutoutPolygon above) which contained it before => ensure we always reactivate overlays
		// with active polygons:
		RasterOverlay.ExcludeSelectedTiles = true;

		return true;
	}

	bool AddCutoutPolygon(FITwinTilesetAccess const& TilesetAccess, ACesiumCartographicPolygon* Polygon)
	{
		if (!ensure(Polygon))
			return false;
		ACesium3DTileset* Tileset = TilesetAccess.GetMutableTileset();
		if (!Tileset)
			return false;
		bool bAdded = false;
		UCesiumPolygonRasterOverlay* RasterOverlay = GetCutoutOverlay(*Tileset);
		if (!RasterOverlay)
		{
			TilesetAccess.InitCutoutOverlay();
			RasterOverlay = GetCutoutOverlay(*Tileset);
		}
		if (ensure(RasterOverlay))
		{
			bAdded = AddCutoutPolygonToOverlay(*RasterOverlay, Polygon);

			// Reactivate the raster overlay if needed (cf optimized case in #DeactivateCutoutPolygon).
			if (RasterOverlay->Polygons.Num() > 0 && !RasterOverlay->IsActive())
			{
				RasterOverlay->Activate(true);
			}
		}
		if (bAdded)
		{
			TilesetAccess.RefreshTileset();
		}
		return bAdded;
	}

	bool ActivateCutoutPolygon(FITwinTilesetAccess const& TilesetAccess, ACesiumCartographicPolygon* Polygon, bool bActivate)
	{
		if (bActivate)
		{
			return AddCutoutPolygon(TilesetAccess, Polygon);
		}
		else
		{
			// Optimization: if the raster overlay contains just this polygon, deactivate the overlay instead
			// of refreshing the whole tileset:
			return DeactivateCutoutPolygon(TilesetAccess, Polygon, false /*bForceRemoveIt*/);
		}
	}

	void InvertCutoutPolygonEffect(FITwinTilesetAccess const& TilesetAccess, ACesiumCartographicPolygon* Polygon, bool bInvertEffect)
	{
		ACesium3DTileset* Tileset = TilesetAccess.GetMutableTileset();
		if (!Tileset)
			return;
		bool bModified = false;
		// We cannot just invert an individual polygon, as it quickly hides everything (having an overlay
		// that hides all but the polygon and a second one that shows only other polygons it contain).
		UCesiumPolygonRasterOverlay* RasterOverlay = GetCutoutOverlay(*Tileset);
		if (!RasterOverlay)
		{
			TilesetAccess.InitCutoutOverlay();
			RasterOverlay = GetCutoutOverlay(*Tileset);
			if (ensure(RasterOverlay))
			{
				bModified = AddCutoutPolygonToOverlay(*RasterOverlay, Polygon);
			}
		}
		if (ensure(RasterOverlay))
		{
			bModified |= (RasterOverlay->InvertSelection != bInvertEffect);
			bModified |= !RasterOverlay->ExcludeSelectedTiles;
			RasterOverlay->InvertSelection = bInvertEffect;
			RasterOverlay->ExcludeSelectedTiles = true;
		}
		if (bModified)
		{
			TilesetAccess.RefreshTileset();
		}
	}
}

namespace
{
	/// Helper class to instantiate AITwinSplineHelper, either from a spline loaded from the decoration
	/// service, or from scratch, with a new reference position.
	/// This class is abstract, as the implementation will depend on the specific spline usage.
	class ISplineHelperMaker
	{
	public:
		virtual ~ISplineHelperMaker();

		using ModelIdentifier = ITwin::ModelDecorationIdentifier;

		AITwinSplineHelper* MakeSplineHelper(UWorld& World, bool bCreateAsHidden,
			AdvViz::SDK::ISplinesManager& SplineManager,
			std::set<ModelIdentifier> const& LinkedModels);

		bool IsLoadingFromAdvViz() const { return (bool)LoadedSpline; }

	protected:
		ISplineHelperMaker(
			TSoftObjectPtr<ACesiumGeoreference> const InGeoreference,
			EITwinSplineToolMode InToolMode,
			std::optional<FVector> const& InPositionOpt,
			AdvViz::SDK::ISplinePtr const& InLoadedSpline,
			EITwinSplineUsage const InUsage,
			TArray<FVector> const& InSplinePoints = {});

		virtual USplineComponent* GetSplineComponent(UWorld& World,
			ACesiumCartographicPolygon*& OutCartographicPolygon) = 0;

		virtual void OnSplineCreated(AITwinSplineHelper& SplineHelper) {}


		TSoftObjectPtr<ACesiumGeoreference> const Georeference;
		EITwinSplineToolMode const ToolMode;
		std::optional<FVector> const PositionOpt;
		AdvViz::SDK::ISplinePtr const LoadedSpline;
		EITwinSplineUsage const SplineUsage;
		TArray<FVector> const CustomSplinePoints;

		EITwinTangentMode TangentMode = EITwinTangentMode::Custom;
	};

	ISplineHelperMaker::ISplineHelperMaker(
		TSoftObjectPtr<ACesiumGeoreference> const InGeoreference,
		EITwinSplineToolMode InToolMode,
		std::optional<FVector> const& InPositionOpt,
		AdvViz::SDK::ISplinePtr const& InLoadedSpline,
		EITwinSplineUsage const InUsage,
		TArray<FVector> const& InSplinePoints /*= {}*/)
		: Georeference(InGeoreference)
		, ToolMode(InToolMode)
		, PositionOpt(InPositionOpt)
		, LoadedSpline(InLoadedSpline)
		, SplineUsage(InUsage)
		, CustomSplinePoints(InSplinePoints)
	{}

	ISplineHelperMaker::~ISplineHelperMaker()
	{

	}

	AITwinSplineHelper* ISplineHelperMaker::MakeSplineHelper(UWorld& World, bool bCreateAsHidden,
		AdvViz::SDK::ISplinesManager& SplineManager,
		std::set<ModelIdentifier> const& LinkedModels)
	{
		ACesiumCartographicPolygon* CartographicPolygon = nullptr;
		USplineComponent* SplineComp = GetSplineComponent(World, CartographicPolygon);

		const bool bUseCartographicSplineComponent = (SplineUsage == EITwinSplineUsage::MapCutout);
		if (bUseCartographicSplineComponent && !ensure(SplineComp))
		{
			return nullptr;
		}

		AITwinSplineHelper* SplineHelper = nullptr;
		{
			const AITwinSplineHelper::FSpawnContext UsageContext(SplineUsage);

			SplineHelper = World.SpawnActor<AITwinSplineHelper>();
		}

		// For a generic spline, the spline component should have been created during the spawning of the
		// helper (thanks to the FSpawnContext above).
		if (!bUseCartographicSplineComponent)
		{
			SplineComp = SplineHelper->GetSplineComponent();
		}
		if (!ensure(SplineComp))
		{
			return nullptr;
		}
		const bool bCreateDefaultSpline = !LoadedSpline;
		if (bCreateDefaultSpline)
		{
			// Reduce the area of the default polygon
			for (int32 i = 0; i < SplineComp->GetNumberOfSplinePoints(); ++i)
			{
				FVector pos = SplineComp->GetLocationAtSplinePoint(i, ESplineCoordinateSpace::Local);
				SplineComp->SetLocationAtSplinePoint(i, pos * 0.25, ESplineCoordinateSpace::Local);
			}
		}
		else
		{
			// Set number of points to 0, it will be synced with the loaded spline later
			// (The default 1 point "breaks" the sync - see AITwinSplineHelper::Initialize())
			SplineComp->SetSplinePoints(TArray<FVector>{}, ESplineCoordinateSpace::Local);
		}
		if (CustomSplinePoints.Num() > 0)
		{
			SplineComp->SetSplinePoints(CustomSplinePoints, ESplineCoordinateSpace::Local);
		}

		SplineHelper->GlobeAnchor->SetGeoreference(Georeference);
		if (PositionOpt)
		{
			SplineHelper->SetActorLocation(*PositionOpt);
		}
		else
		{
			// Disable automatic orientation, as we want to impose the transformation from the points just
			// loaded from the decoration service.
			SplineHelper->GlobeAnchor->SetAdjustOrientationForGlobeWhenMoving(false);
		}

		if (CartographicPolygon)
		{
			SplineHelper->SetCartographicPolygonForGeoref(CartographicPolygon, Georeference);
		}

		AdvViz::SDK::ISplinePtr Spline = LoadedSpline;
		if (!Spline)
		{
			// Instantiate the AdvViz spline for this new polygon.
			Spline = SplineManager.AddSpline();
			auto spline = Spline->GetAutoLock();
			spline->SetUsage(static_cast<AdvViz::SDK::ESplineUsage>(SplineUsage));

			std::vector<AdvViz::SDK::SplineLinkedModel> AdvVizLinkedModels;
			for (auto const& LinkedModel : LinkedModels)
			{
				AdvVizLinkedModels.push_back({
					ITwin::ModelTypeToString(LinkedModel.first),
					TCHAR_TO_UTF8(*LinkedModel.second)
				});
			}
			spline->SetLinkedModels(AdvVizLinkedModels);
		}
		SplineHelper->Initialize(SplineComp, Spline);

		if (bCreateDefaultSpline)
		{
			SplineHelper->SetTangentMode(this->TangentMode);
		}
		else
		{
			SplineHelper->SetActorHiddenInGame(bCreateAsHidden);

			// After the initialization, since the transformation of the AdvViz::SDK spline has been
			// applied to UE actors, the automatic orientation can be re-enabled.
			if (CartographicPolygon)
			{
				CartographicPolygon->GlobeAnchor->SetAdjustOrientationForGlobeWhenMoving(true);
			}
			SplineHelper->GlobeAnchor->SetAdjustOrientationForGlobeWhenMoving(true);
		}

		OnSplineCreated(*SplineHelper);

		return SplineHelper;
	}

	/// Special implementation for Cutout polygon
	class FCutoutPolygonMaker : public ISplineHelperMaker
	{
	public:
		struct FTilesetData
		{
			FITwinTilesetAccess const* TilesetAccess = nullptr;
			UCesiumPolygonRasterOverlay* const RasterOverlay = nullptr;

			bool HasTileset() const {
				return TilesetAccess && TilesetAccess->HasTileset();
			}
		};
		FCutoutPolygonMaker(
			TArray<FTilesetData> const& InTilesetData,
			EITwinSplineToolMode InToolMode,
			std::optional<FVector> const& InPositionOpt,
			AdvViz::SDK::ISplinePtr const& InSpline);

	protected:
		virtual USplineComponent* GetSplineComponent(UWorld& World,
			ACesiumCartographicPolygon*& OutCartographicPolygon) override;

		virtual void OnSplineCreated(AITwinSplineHelper& SplineHelper) override;

		static std::vector<ACesiumGeoreference*> GetUniqueGeoRefs(TArray<FTilesetData> const& InTilesetData);
		static TSoftObjectPtr<ACesiumGeoreference> GetGeoRef(FTilesetData const& InTilesetData);
		static TSoftObjectPtr<ACesiumGeoreference> GetFirstGeoRef(TArray<FTilesetData> const& InTilesetData);

	private:
		TArray<FTilesetData> TilesetData;
		ACesiumCartographicPolygon* CartographicPolygon = nullptr;
	};

	/*static*/
	TSoftObjectPtr<ACesiumGeoreference> FCutoutPolygonMaker::GetGeoRef(FTilesetData const& InData)
	{
		if (InData.HasTileset())
		{
			return InData.TilesetAccess->GetTileset()->GetGeoreference();
		}
		return nullptr;
	}

	/*static*/
	std::vector<ACesiumGeoreference*> FCutoutPolygonMaker::GetUniqueGeoRefs(TArray<FTilesetData> const& InTilesetData)
	{
		std::vector<ACesiumGeoreference*> UniqueGeorefs;
		std::set<ACesiumGeoreference*> GeorefsSet;
		for (auto const& Data : InTilesetData)
		{
			auto const GeoRef = GetGeoRef(Data);
			if (GeoRef && GeorefsSet.insert(GeoRef.Get()).second)
			{
				UniqueGeorefs.push_back(GeoRef.Get());
			}
		}
		return UniqueGeorefs;
	}

	/*static*/
	TSoftObjectPtr<ACesiumGeoreference> FCutoutPolygonMaker::GetFirstGeoRef(TArray<FTilesetData> const& InTilesetData)
	{
		auto const Georefs = GetUniqueGeoRefs(InTilesetData);
		if (!Georefs.empty())
		{
			return *Georefs.begin();
		}
		else
		{
			return nullptr;
		}
	}

	FCutoutPolygonMaker::FCutoutPolygonMaker(TArray<FTilesetData> const& InTilesetData,
		EITwinSplineToolMode InToolMode,
		std::optional<FVector> const& InPositionOpt,
		AdvViz::SDK::ISplinePtr const& InSpline)
		: ISplineHelperMaker(GetFirstGeoRef(InTilesetData), InToolMode, InPositionOpt, InSpline,
			EITwinSplineUsage::MapCutout)
		, TilesetData(InTilesetData)
	{
		// Cesium cutout polygons only support linear tangent mode.
		TangentMode = EITwinTangentMode::Linear;
	}

	USplineComponent* FCutoutPolygonMaker::GetSplineComponent(UWorld& World,
		ACesiumCartographicPolygon*& OutCartographicPolygon)
	{
		if (TilesetData.IsEmpty())
		{
			return nullptr;
		}

		// Create a Cesium cartographic polygon
		CartographicPolygon = World.SpawnActor<ACesiumCartographicPolygon>();
		CartographicPolygon->GlobeAnchor->SetGeoreference(Georeference);
		if (PositionOpt)
		{
			CartographicPolygon->SetActorLocation(*PositionOpt);
		}
		if (!PositionOpt || ToolMode == EITwinSplineToolMode::InteractiveCreation)
		{
			CartographicPolygon->GlobeAnchor->SetAdjustOrientationForGlobeWhenMoving(false);
			// We will replace the default spline points by those defined by the AdvViz spline.
			CartographicPolygon->Polygon->ClearSplinePoints();
		}
		if (ToolMode == EITwinSplineToolMode::InteractiveCreation)
		{
			// Interactive creation mode starts with just one point.
			CartographicPolygon->Polygon->SetSplinePoints(
				TArray<FVector>{
					FVector(0.0f, 0.0f, 0.0f)},
				ESplineCoordinateSpace::Local);
		}
		// Add the new polygon to all target tilesets sharing the master geo-ref
		for (auto const& Data: TilesetData)
		{
			if (GetGeoRef(Data) == Georeference)
				ITwin::AddCutoutPolygonToOverlay(*Data.RasterOverlay, CartographicPolygon);
		}
		OutCartographicPolygon = CartographicPolygon;
		return CartographicPolygon->Polygon;
	}

	void FCutoutPolygonMaker::OnSplineCreated(AITwinSplineHelper& SplineHelper)
	{
		// Clone the cartographic polygon (as many times as the number of differing geo-references).
		for (auto const& Data : TilesetData)
		{
			auto const Georef = GetGeoRef(Data);
			if (Georef && Georef != Georeference && ensure(Data.TilesetAccess))
			{
				SplineHelper.ActivateCutoutEffect(*Data.TilesetAccess, true, /*bIsCreatingSpline*/true);
			}
		}

		// In interactive creation mode, the polygon is created with only one point => no need to refresh the
		// tileset now, as this will have no effect but showing the tileset off then on...
		if (ToolMode != EITwinSplineToolMode::InteractiveCreation)
		{
			for (auto const& Data: TilesetData)
			{
				Data.TilesetAccess->RefreshTileset();
			}
		}
	}


	/// Generic implementation for all other usages
	class FGenericSplineHelperMaker : public ISplineHelperMaker
	{
	public:
		FGenericSplineHelperMaker(
			TSoftObjectPtr<ACesiumGeoreference> const InGeoreference,
			EITwinSplineToolMode InToolMode,
			std::optional<FVector> const& InPositionOpt,
			AdvViz::SDK::ISplinePtr const& InLoadedSpline,
			EITwinSplineUsage const InUsage,
			TArray<FVector> const& InSplinePoints = {});

	protected:
		virtual USplineComponent* GetSplineComponent(UWorld& World,
			ACesiumCartographicPolygon*& OutCartographicPolygon) override {
			OutCartographicPolygon = nullptr;
			return nullptr;
		}
	};

	FGenericSplineHelperMaker::FGenericSplineHelperMaker(
		TSoftObjectPtr<ACesiumGeoreference> const InGeoreference,
		EITwinSplineToolMode InToolMode,
		std::optional<FVector> const& InPositionOpt,
		AdvViz::SDK::ISplinePtr const& InLoadedSpline,
		EITwinSplineUsage const InUsage,
		TArray<FVector> const& InSplinePoints /*= {}*/)
		: ISplineHelperMaker(InGeoreference, InToolMode, InPositionOpt, InLoadedSpline, InUsage, InSplinePoints)
	{
		ensureMsgf(SplineUsage != EITwinSplineUsage::MapCutout,
			TEXT("use FCutoutPolygonMaker for cutout polygon"));
		if (InUsage == EITwinSplineUsage::EdgeDisplayHelper)
		{
			// Edge display mode should of course activate linear tangent mode.
			this->TangentMode = EITwinTangentMode::Linear;
		}
	}
}

template <typename TFunc>
void AITwinSplineTool::FImpl::ForEachTargetTileset(TFunc const& Func) const
{
	for (auto const& AccesstPtr : owner.CutoutTargets)
	{
		if (AccesstPtr && AccesstPtr->IsValid())
		{
			Func(*AccesstPtr);
		}
	}
}

AITwinSplineHelper* AITwinSplineTool::FImpl::CreateSpline(EITwinSplineUsage SplineUsage,
	std::optional<FVector> const& PositionOpt,
	AdvViz::SDK::ISplinePtr const& LoadedSpline,
	TArray<FVector> const& CustomSplinePoints /*= {}*/)
{
	if ((!PositionOpt) == (!LoadedSpline))
	{
		ensureMsgf(false, TEXT("coding mistake: provide either a position or an AdvViz spline"));
		return nullptr;
	}
	if (!splinesManager)
	{
		ensureMsgf(false, TEXT("no spline manager"));
		return nullptr;
	}
	UWorld* World = owner.GetWorld();
	if (!World)
	{
		ensureMsgf(false, TEXT("no world to instantiate spline"));
		return nullptr;
	}
	ensure(SplineUsage != EITwinSplineUsage::Undefined);

	std::unique_ptr<ISplineHelperMaker> SplineMaker;

	if (SplineUsage == EITwinSplineUsage::MapCutout)
	{
		TArray<FCutoutPolygonMaker::FTilesetData> LinkedTilesets;
		ForEachTargetTileset([&LinkedTilesets](FITwinTilesetAccess const& TilesetAccess)
		{
			if (TilesetAccess.HasTileset())
			{
				ACesium3DTileset& Tileset = *TilesetAccess.GetMutableTileset();
				TilesetAccess.InitCutoutOverlay();
				auto* RasterOverlay = ITwin::GetCutoutOverlay(Tileset);
				if (ensure(RasterOverlay))
				{
					LinkedTilesets.Add({ &TilesetAccess, RasterOverlay });
				}
			}
		});
		if (!LinkedTilesets.IsEmpty())
		{
			SplineMaker = std::make_unique<FCutoutPolygonMaker>(
				LinkedTilesets, owner.GetMode(), PositionOpt, LoadedSpline);
		}
		ensureMsgf(SplineMaker.get() != nullptr, TEXT("no tileset ready for cut-out polygon creation"));
		ensureMsgf(CustomSplinePoints.IsEmpty(), TEXT("custom spline points ignored for cut-out polygons"));
	}
	else
	{
		// Generic spline creation.
		auto&& Geoloc = FITwinGeolocation::Get(*World);
		SplineMaker = std::make_unique<FGenericSplineHelperMaker>(
			Geoloc->GeoReference.Get(),
			owner.GetMode(),
			PositionOpt,
			LoadedSpline,
			SplineUsage,
			CustomSplinePoints);
	}

	AITwinSplineHelper* const CreatedSpline = SplineMaker
		 ? SplineMaker->MakeSplineHelper(*World, !bIsEnabled, *splinesManager, CutoutTargetIdentifiers)
		 : nullptr;

	if (CreatedSpline)
	{
		auto const HasUndefinedTangent = [](AdvViz::SDK::ISplinePtr const& AvizSpline) -> bool
		{
			if (!AvizSpline)
				return false;
			auto Spline = AvizSpline->GetRAutoLock();
			if (Spline->GetNumberOfPoints() < 1)
				return false;
			auto const& FirstPointPtr = Spline->GetPoints().front();
			auto Point = FirstPointPtr->GetRAutoLock();
			return Point->HasUndefinedTangent();
		};

		// Recompute linear tangents if needed (note that they are not persisted for cutouts polygons saved
		// on the Scene API).
		// Of course, non linear tangents should always be persisted, as they cannot be guessed from the
		// control points.
		BE_ASSERT(CreatedSpline->GetTangentMode() == EITwinTangentMode::Linear
			|| !HasUndefinedTangent(LoadedSpline));

		if (CreatedSpline->GetTangentMode() == EITwinTangentMode::Linear
			&& HasUndefinedTangent(LoadedSpline))
		{
			CreatedSpline->SetTangentMode(EITwinTangentMode::Linear);
		}
		// In interactive creation mode, do not broadcast the creation event until the spline is fully
		// created.
		if (ToolMode != EITwinSplineToolMode::InteractiveCreation)
		{
			owner.SplineAddedEvent.Broadcast(CreatedSpline);
			owner.SplineEditionEvent.Broadcast();
		}
	}
	else
	{
		ensureMsgf(false, TEXT("no spline created for usage %d"), static_cast<int>(SplineUsage));
	}
	return CreatedSpline;
}

AITwinSplineHelper* AITwinSplineTool::FImpl::AddSpline(FVector const& Position,
	TArray<FVector> const& CustomSplinePoints /*= {}*/)
{
	return CreateSpline(ToolUsage, Position, {}, CustomSplinePoints);
}

bool AITwinSplineTool::FImpl::LoadSpline(const AdvViz::SDK::ISplinePtr& Spline)
{
	if (!Spline)
	{
		ensureMsgf(false, TEXT("no spline in input!"));
		return false;
	}
	auto const spline = Spline->GetRAutoLock();
	return CreateSpline(static_cast<EITwinSplineUsage>(spline->GetUsage()), {}, Spline) != nullptr;
}

void AITwinSplineTool::FImpl::RemoveCartographicPolygon(ACesiumCartographicPolygon* Polygon)
{
	// Here we iterate on all tilesets in scene (in case we are deleting a spline which is not currently
	// edited...)
	ITwin::IterateAllITwinTilesets([Polygon](FITwinTilesetAccess const& TilesetAccess)
	{
		ITwin::RemoveCutoutPolygon(TilesetAccess, Polygon);
	}, owner.GetWorld());
}

bool AITwinSplineTool::FImpl::GetInvertSelectedSplineEffect() const
{
	if (!selectedSplineHelper)
		return false;
	auto const AvizSpline = selectedSplineHelper->GetAVizSpline();
	if (!AvizSpline)
		return false;
	auto spline = AvizSpline->GetAutoLock();
	return spline->GetInvertEffect();
}

void AITwinSplineTool::FImpl::SetInvertSelectedSplineEffect(bool bInvertEffect)
{
	if (!selectedSplineHelper)
		return;
	auto const AVizSpline = selectedSplineHelper->GetAVizSpline();
	if (!AVizSpline)
		return;
	auto spline = AVizSpline->GetAutoLock();
	if (spline->GetInvertEffect() == bInvertEffect)
		return;
	if (spline->GetUsage() == AdvViz::SDK::ESplineUsage::MapCutout)
	{
		ForEachTargetTileset([this, bInvertEffect](FITwinTilesetAccess const& TilesetAccess)
		{
			selectedSplineHelper->InvertCutoutEffect(TilesetAccess, bInvertEffect);
		});
	}
	// Notify persistence manager.
	spline->SetInvertEffect(bInvertEffect);
}

bool AITwinSplineTool::FImpl::GetSplineReferencePosition(FVector& RefLocation, FBox& OutBox,
	AITwinSplineHelper const* SpecificSpline /*= nullptr*/) const
{
	AITwinSplineHelper const* SplineToFrame = SpecificSpline ? SpecificSpline
		: (HasSelection() ? selectedSplineHelper : nullptr);
	if (SplineToFrame)
	{
		RefLocation = SplineToFrame->GetActorLocation();
		return SplineToFrame->IncludeInWorldBox(OutBox);
	}
	else
	{
		int NumValidSplines = 0;
		for (TActorIterator<AITwinSplineHelper> SplineIter(owner.GetWorld()); SplineIter; ++SplineIter)
		{
			if (SplineIter->GetUsage() == this->GetUsage()
				&& SplineIter->IncludeInWorldBox(OutBox))
			{
				NumValidSplines++;
			}
		}
		if (NumValidSplines > 0)
		{
			RefLocation = OutBox.GetCenter();
		}
		return (NumValidSplines > 0);
	}
}

namespace ITwin
{
	ITWINRUNTIME_API TOptional<FVector> GetNewObjectDefaultPosition(const UObject* WorldContextObject,
		EITwinSplineUsage SplineUsage,
		FHitResult& OutHitResult);
}

bool AITwinSplineTool::FImpl::GetOverviewCameraReferencePosition(FVector& RefLocation, FBox& OutBox,
	AITwinSplineHelper const* SpecificSpline /*= nullptr*/) const
{
	// First use existing splines as reference, if any.
	if (GetSplineReferencePosition(RefLocation, OutBox, SpecificSpline))
	{
		return true;
	}

	// Launch a ray to determine a reference position depending on what the user sees.
	FHitResult HitResult;
	TOptional<FVector> SplineRefPos = ITwin::GetNewObjectDefaultPosition(&owner, GetUsage(), HitResult);

	// If there are no cutout polygons yet, use the bounding box enclosing all the existing iModels
	// in scene (this could end in a very distant camera in some cases - see AzDev#1943798).
	FBox AllIModelsBox;
	for (TActorIterator<AITwinIModel> IModelIter(owner.GetWorld()); IModelIter; ++IModelIter)
	{
		FBox IModelBBox;
		// To avoid using a much too large bounding box, we only consider the glTF meshes currently
		// allocated.
		if (IModelIter->GetBoundingBox(IModelBBox, true, AITwinIModel::EBBoxMethod::UnrealMeshes))
		{
			AllIModelsBox += IModelBBox;
		}
	}
	if (AllIModelsBox.IsValid)
	{
#if ENABLE_DRAW_DEBUG
		FVector Center, Extent;
		AllIModelsBox.GetCenterAndExtents(Center, Extent);
		DrawDebugBox(owner.GetWorld(), Center, Extent, FColor::Green, /*bool bPersistent =*/ false,
			/*float LifeTime =*/ 20.f);
#endif

		// If possible, use the impact under mouse location as reference point to avoid moving too far away.
		if (SplineRefPos && AllIModelsBox.IsInside(*SplineRefPos))
		{
			RefLocation = *SplineRefPos;
		}
		else
		{
			RefLocation = AllIModelsBox.GetCenter();
			RefLocation.Z = AllIModelsBox.Max.Z;
		}

		// To avoid moving the camera too far away in many cases, we arbitrarily reduce the box.
		auto Ext = 0.5f * AllIModelsBox.GetExtent();
		OutBox = FBox();
		OutBox += (RefLocation + Ext);
		OutBox += (RefLocation - Ext);

#if ENABLE_DRAW_DEBUG
		OutBox.GetCenterAndExtents(Center, Extent);
		DrawDebugBox(owner.GetWorld(), Center, Extent, FColor::Blue, /*bool bPersistent =*/ false,
			/*float LifeTime =*/ 20.f);
#endif
		return true;
	}

	// If no iModel is loaded, use previous impact as reference position, and use a default extent.
	if (SplineRefPos)
	{
		RefLocation = *SplineRefPos;
		OutBox = FBox();
		OutBox += RefLocation;
		const float dRefExtent = 1000.f;
		OutBox += RefLocation + (dRefExtent * FVector::XAxisVector);
		OutBox += RefLocation - (dRefExtent * FVector::XAxisVector);
		OutBox += RefLocation + (dRefExtent * FVector::YAxisVector);
		OutBox += RefLocation - (dRefExtent * FVector::YAxisVector);
		OutBox += RefLocation + (dRefExtent * FVector::ZAxisVector);
		OutBox += RefLocation - (dRefExtent * FVector::ZAxisVector);
		return true;
	}

	// No reference position found - don't try to move the camera.
	return false;
}

void AITwinSplineTool::FImpl::SetAutoSelectCutoutTarget(bool bInAutoSelectCutoutTarget)
{
	bAutoSelectCutoutTarget = bInAutoSelectCutoutTarget;
}

void AITwinSplineTool::FImpl::RefreshScene(AITwinSplineHelper const* TargetSpline /*= nullptr*/)
{
	if (GetUsage() == EITwinSplineUsage::MapCutout)
	{
		// Refresh the target tilesets.
		ForEachTargetTileset([](FITwinTilesetAccess const& TilesetAccess)
		{
			TilesetAccess.RefreshTileset();
		});
	}
	else if ((GetUsage() == EITwinSplineUsage::PopulationPath
		   || GetUsage() == EITwinSplineUsage::PopulationZone)
		&& owner.PopulationTool.IsValid())
	{
		// (Re-)populate the active spline.
		AITwinSplineHelper const* SplineToPopulate = TargetSpline
			? TargetSpline
			: (HasSelection() ? selectedSplineHelper : nullptr);
		if (SplineToPopulate)
		{
			owner.PopulationTool->PopulateSpline(*SplineToPopulate);
		}
	}
}

void AITwinSplineTool::FImpl::TriggerDelayedRefresh()
{
	if (ToolMode == EITwinSplineToolMode::InteractiveCreation)
	{
		// Forbid (costly) tileset refreshes while creating a new polygon.
		return;
	}
	AITwinSplineTool* SplineToolActor = &owner;
	// If the user makes no modification in the interval, the refresh will occur in 3 seconds.
	const float RefreshDelay = 3.f;
	// Note that this does replace the callback, so if a pending refresh was already there, it will be
	// discarded, which is exactly what we want here.
	owner.GetWorld()->GetTimerManager().SetTimer(RefreshTimerHandle,
		FTimerDelegate::CreateLambda([this, SplineToolActor = TWeakObjectPtr<AITwinSplineTool>(&owner)]
	{
		if (SplineToolActor.IsValid())
			RefreshScene();
	}),
		RefreshDelay, false);
}

EITwinTangentMode AITwinSplineTool::FImpl::GetTangentMode() const
{
	if (HasSelection())
	{
		return selectedSplineHelper->GetTangentMode();
	}
	else
	{
		return EITwinTangentMode::Custom;
	}
}

void AITwinSplineTool::FImpl::SetTangentMode(EITwinTangentMode TangentMode)
{
	if (HasSelection())
	{
		selectedSplineHelper->SetTangentMode(TangentMode);
	}
}

// -----------------------------------------------------------------------------
//                              AITwinSplineTool

AITwinSplineTool::AITwinSplineTool()
	: AITwinInteractiveTool(), Impl(MakePimpl<FImpl>(*this))
{
	// Set this actor to call Tick() every frame.
	PrimaryActorTick.bCanEverTick = true;
}

void AITwinSplineTool::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	Impl->ActionOnTick(DeltaTime);
}

AITwinSplineHelper* AITwinSplineTool::GetSelectedSpline() const
{
	return Impl->GetSelectedSpline();
}

void AITwinSplineTool::SetSelectedSpline(AITwinSplineHelper* splineHelper)
{
	Impl->SetSelectedSpline(splineHelper);
}

void AITwinSplineTool::SetSelectedPointIndex(int32 PointIndex, bool bBroadcastPointSelection /*= false*/)
{
	Impl->SetSelectedPointIndex(PointIndex, bBroadcastPointSelection);
}

int32 AITwinSplineTool::GetSelectedPointIndex() const
{
	return Impl->GetSelectedPointIndex();
}

bool AITwinSplineTool::HasSelectionImpl() const
{
	return Impl->HasSelection();
}

bool AITwinSplineTool::HasSelectedPoint() const
{
	return Impl->HasSelectedPoint();
}

bool AITwinSplineTool::HasSplines() const
{
	return Impl->splinesManager && Impl->splinesManager->HasSplines();
}

void AITwinSplineTool::DeleteSelectionImpl()
{
	Impl->DeleteSelection();
}

void AITwinSplineTool::DeleteSelectedSpline()
{
	Impl->DeleteSelectedSpline();
}

void AITwinSplineTool::DeleteSpline(AITwinSplineHelper* SplineHelper, bool bTriggeredFromITS)
{
	Impl->DeleteSpline(SplineHelper, bTriggeredFromITS);
}

void AITwinSplineTool::DeleteSplineAtLoad(AITwinSplineHelper* SplineHelper)
{
	if (Impl->splinesManager)
	{
		Impl->splinesManager->RemoveSpline(SplineHelper->GetAVizSpline());
	}
	SplineHelper->Destroy();
}

bool AITwinSplineTool::CanDeletePoint() const
{
	return Impl->CanDeletePoint();
}

bool AITwinSplineTool::DeleteSelectedPoint()
{
	return Impl->DeleteSelectedPoint();
}

bool AITwinSplineTool::DuplicateSelectedPoint()
{
	return Impl->DuplicateSelectedPoint();
}

void AITwinSplineTool::EnableDuplicationWhenMovingPoint(bool value)
{
	Impl->EnableDuplicationWhenMovingPoint(value);
}

bool AITwinSplineTool::InsertPointAt(AITwinSplineHelper* Spline, int32 PointIndex, FVector const& WorldPosition)
{
	return Impl->InsertPointAt(Spline, PointIndex, WorldPosition);
}

FTransform AITwinSplineTool::GetSelectionTransformImpl() const
{
	return Impl->GetSelectionTransform();
}

void AITwinSplineTool::OnSelectionTransformStartedImpl()
{
	Impl->OnSelectionTransformStarted();
}

void AITwinSplineTool::OnSelectionTransformCompletedImpl()
{
	Impl->OnSelectionTransformCompleted();
}

bool AITwinSplineTool::StartMovingSelectionOnSurfaceImpl(bool bChangeHeightOnly)
{
	return Impl->StartMovingPointOnSurface(true /*bRequestedByUIWidget*/, bChangeHeightOnly);
}

void AITwinSplineTool::SetSelectionTransformImpl(const FTransform& transform)
{
	Impl->SetSelectionTransform(transform);
}

void AITwinSplineTool::SetEnabledImpl(bool bValue)
{
	Impl->SetEnabled(bValue);
}

bool AITwinSplineTool::IsEnabledImpl() const
{
	return Impl->IsEnabled();
}

bool AITwinSplineTool::IsPopulationToolImpl() const
{
	return GetUsage() == EITwinSplineUsage::PopulationZone 
		   || GetUsage() == EITwinSplineUsage::PopulationPath 
		   || GetUsage() == EITwinSplineUsage::SplinePopulation;
}

void AITwinSplineTool::SetUsedForPopulationImpl(bool bForPopulation)
{
	if (bForPopulation)
	{
		SetUsage(EITwinSplineUsage::SplinePopulation);
	}
	else if (IsPopulationTool())
	{
		SetUsage(EITwinSplineUsage::Undefined);
	}
}

void AITwinSplineTool::ResetToDefaultImpl()
{
	Impl->ResetToDefault();
}

bool AITwinSplineTool::DoMouseClickActionImpl()
{
	return Impl->DoMouseClickAction();
}

void AITwinSplineTool::SetUsedOnCutoutPrimitiveImpl(bool bForCutout)
{
	if (bForCutout)
	{
		SetUsage(EITwinSplineUsage::MapCutout);
	}
	else if (GetUsage() == EITwinSplineUsage::MapCutout)
	{
		SetUsage(EITwinSplineUsage::Undefined);
	}
}

bool AITwinSplineTool::IsUsedOnCutoutPrimitiveImpl() const
{
	return GetUsage() == EITwinSplineUsage::MapCutout;
}

void AITwinSplineTool::SetUsedForPathAnimImpl(bool bForPathAnim)
{
	if (bForPathAnim)
	{
		SetUsage(EITwinSplineUsage::AnimPath);
	}
	else if (IsUsedForPathAnim())
	{
		SetUsage(EITwinSplineUsage::Undefined);
	}
}

bool AITwinSplineTool::IsUsedForPathAnimImpl() const
{
	return ITwinSpline::IsPathAnim(GetUsage());
}

AITwinSplineHelper* AITwinSplineTool::AddSpline(FVector const& Position,
	TArray<FVector> const& CustomSplinePoints /*= {}*/)
{
	return Impl->AddSpline(Position, CustomSplinePoints);
}

bool AITwinSplineTool::LoadSpline(const AdvViz::SDK::ISplinePtr& spline,
	TilesetAccessArray&& InCutoutTargets /*= {}*/)
{
	Be::CleanUpGuard restoreGuard([this, bIsLoadingSplineOld = Impl->bIsLoadingSpline]
	{
		Impl->bIsLoadingSpline = bIsLoadingSplineOld;
	});
	Impl->bIsLoadingSpline = true;
	SetCutoutTargets(std::move(InCutoutTargets));
	return Impl->LoadSpline(spline);
}

bool AITwinSplineTool::IsLoadingSpline() const
{
	return Impl->bIsLoadingSpline;
}

void AITwinSplineTool::SetSplinesManager(const std::shared_ptr<AdvViz::SDK::ISplinesManager>& splinesManager)
{
	Impl->splinesManager = splinesManager;
}

bool AITwinSplineTool::GetSplineReferencePosition(FVector& RefLocation, FBox& OutBox) const
{
	return Impl->GetSplineReferencePosition(RefLocation, OutBox);
}

EITwinSplineToolMode AITwinSplineTool::GetMode() const
{
	return Impl->GetMode();
}

void AITwinSplineTool::SetMode(EITwinSplineToolMode NewMode)
{
	Impl->SetMode(NewMode);
}

bool AITwinSplineTool::FImpl::ToggleInteractiveCreationMode(bool bTriggeredFromITS, bool bInAutoSelectCutoutTarget /*= false*/)
{
	const EITwinSplineToolMode PreviousMode = ToolMode;
	bool isEditingExistingSpline = (interactiveEditionStartPointIndex > 0);

	bool bHasNewSpline = false;
	TWeakObjectPtr<AITwinSplineHelper> NewSpline = nullptr;
	if (PreviousMode == EITwinSplineToolMode::InteractiveCreation
		&& HasSelectedPoint())
	{
		// Discard the last duplicated point.
		// If the newly create spline has not enough points, remove it at once.
		if (CanDeletePoint())
		{
			NewSpline = selectedSplineHelper; // Store value before it is reset in DeleteSelectedPoint
			DeleteSelectedPoint();
			bHasNewSpline = true;
		}
		else
		{
			DeleteSelectedSpline();
		}
	}

	if (bHasNewSpline)
	{
		// Deselect point so that the new polygon appears as "globally" selected once created.
		// (AzDev#1943807)
		SetSelectedPointIndex(-1);

		// The new spline is now fully created, we can exit the interactive creation mode.
		ensure(NewSpline->IsInteractiveCreationInProgress());
		NewSpline->SetInteractiveCreationInProgress(false);

		// End of the creation of a spline in interactive mode => refresh scene and broadcast creation event.
		RefreshScene(NewSpline.Get());

		if (!isEditingExistingSpline)
		{
			owner.SplineAddedEvent.Broadcast(NewSpline.Get());
			owner.SplineEditionEvent.Broadcast();
			owner.InteractiveCreationCompletedEvent.Broadcast(&owner, bTriggeredFromITS);
			owner.SplineSelectionEvent.Broadcast();
		}
	}

	ActorsExcludedFromPicking.Reset();
	interactiveEditionStartPointIndex = 0;

	EITwinSplineToolMode const NewToolMode = (PreviousMode == EITwinSplineToolMode::InteractiveCreation)
		? EITwinSplineToolMode::Undefined
		: EITwinSplineToolMode::InteractiveCreation;
	SetMode(NewToolMode);
	if (NewToolMode == EITwinSplineToolMode::InteractiveCreation)
	{
		// Deselect any spline before creating a new one.
		SetSelectedSpline(nullptr);

		// Avoid conflict with slightly similar feature...
		EnableDuplicationWhenMovingPoint(false);

		SetAutoSelectCutoutTarget(bInAutoSelectCutoutTarget);
	}
	else if (isEditingExistingSpline)
	{
		owner.SplineEditionEvent.Broadcast();
	}

	return bHasNewSpline;
}

void AITwinSplineTool::ToggleInteractiveCreationMode(bool bTriggeredFromITS, bool bAutoSelectCutoutTarget /*= false*/)
{
	Impl->ToggleInteractiveCreationMode(bTriggeredFromITS, bAutoSelectCutoutTarget);
}

bool AITwinSplineTool::FImpl::FinishInteractiveSplineEdition(bool bTriggeredFromITS, bool bValidateResult)
{
	auto SelectedSpline = GetSelectedSpline();
	if (!SelectedSpline || !SelectedSpline->IsInteractiveCreationInProgress() || interactiveEditionStartPointIndex == 0)
		return false;

	ToggleInteractiveCreationMode(bTriggeredFromITS, false);
	SetEnabled(false);
	SetSelectedSpline(SelectedSpline);
	owner.SplineEditionEvent.Broadcast();

	return true;
}

void AITwinSplineTool::ToggleInteractiveEditionMode()
{
	// This function can only be triggered from iTwin Studio UI.
	// For cancel/validate from Unreal viewport using Esc/Enter keys
	// see AbortInteractiveCreation() and ValidateInteractiveCreation().
	auto SelectedSpline = GetSelectedSpline();
	if (!SelectedSpline)
		return;

	if (SelectedSpline->IsInteractiveCreationInProgress())
	{
		Impl->FinishInteractiveSplineEdition(true, true);
	}
	else
	{
		SelectedSpline->DuplicatePoint(SelectedSpline->GetNumberOfSplinePoints() - 1);
		SelectedSpline->SetSelectedPointIndex(SelectedSpline->GetNumberOfSplinePoints() - 1);
		SelectedSpline->SetInteractiveCreationInProgress(true);
		SetMode(EITwinSplineToolMode::InteractiveCreation);
		SetEnabled(true);
		Impl->interactiveEditionStartPointIndex = SelectedSpline->GetNumberOfSplinePoints() - 1;
	}
}

bool AITwinSplineTool::StartInteractiveCreationImpl()
{
	// Consider the event comes from iTwin Studio, since the interactive creation is triggered from ITS.
	constexpr bool bTriggeredFromITS = true;

	if (GetMode() == EITwinSplineToolMode::InteractiveCreation)
	{
		// Abort previous creation.
		// Consider the event comes from iTwin Studio, since the interactive creation is triggered from ITS.
		Impl->AbortInteractiveCreation(bTriggeredFromITS);
	}
	const bool bAutoSelectCutoutTarget = GetUsage() == EITwinSplineUsage::MapCutout
		&& CutoutTargets.IsEmpty();

	Impl->ToggleInteractiveCreationMode(bTriggeredFromITS, bAutoSelectCutoutTarget);
	return IsInteractiveCreationModeImpl();
}

bool AITwinSplineTool::IsInteractiveCreationModeImpl() const
{
	return GetMode() == EITwinSplineToolMode::InteractiveCreation;
}

void AITwinSplineTool::FImpl::AbortInteractiveCreation(bool bTriggeredFromITS)
{
	if (ToolMode != EITwinSplineToolMode::InteractiveCreation)
		return;

	if (!bTriggeredFromITS && interactiveEditionStartPointIndex > 0)
	{
		// We are editing existing spline, so we can just exit the interactive
		// creation mode and keep the spline selected. Perhaps we should also remove
		// all the points that were added during this interactive edition
		// session (to be discussed).
		auto SelectedSpline = GetSelectedSpline();
		if (SelectedSpline)
		{
			ToggleInteractiveCreationMode(false, false);
			SetEnabled(false);
			SetSelectedSpline(SelectedSpline);
			owner.SplineEditionEvent.Broadcast();
			return;
		}
	}
	DeleteSelectedSpline();
	SetMode(EITwinSplineToolMode::Undefined);

	// AzDev#1968067:
	// When the event is triggered from Unreal (ie. bTriggeredFromITS is false) through the escape key, we
	// prefer to keep the drawing mode active, so we won't notify iTwin Studio here, and we toggle the
	// creation mode on at once:
	const bool bTriggeredFromUnreal = !bTriggeredFromITS;
	if (bTriggeredFromUnreal)
	{
		const bool AutoSelectCutoutTarget = GetUsage() == EITwinSplineUsage::MapCutout
			&& owner.GetCutoutTargets().IsEmpty();
		ToggleInteractiveCreationMode(bTriggeredFromITS, AutoSelectCutoutTarget);
	}
	else
	{
		owner.InteractiveCreationAbortedEvent.Broadcast(&owner, bTriggeredFromITS);
	}
}

void AITwinSplineTool::AbortInteractiveCreationImpl(bool bTriggeredFromITS)
{
	Impl->AbortInteractiveCreation(bTriggeredFromITS);
}

void AITwinSplineTool::ValidateInteractiveCreationImpl(bool bTriggeredFromITS)
{
	if (!IsInteractiveCreationMode())
		return;
	const bool bHasNewSpline = Impl->ToggleInteractiveCreationMode(bTriggeredFromITS);
	if (!bHasNewSpline)
	{
		// No polygon could be created (probably not enough points) => just broadcast the cancelation of the
		// interactive creation.
		InteractiveCreationAbortedEvent.Broadcast(this, bTriggeredFromITS);
	}
}

EITwinSplineUsage AITwinSplineTool::GetUsage() const
{
	return Impl->GetUsage();
}

void AITwinSplineTool::SetUsage(EITwinSplineUsage NewUsage)
{
	Impl->SetUsage(NewUsage);
}

bool AITwinSplineTool::Uses2DGizmoImpl() const
{
	// NB: the Gizmo2D feature flag is checked by the base class (see SetCanUse2DGizmo).
	return Impl->HasSelection() && !IsInteractiveCreationMode();
}

float AITwinSplineTool::GetGizmo2DSizeFactorImpl() const
{
	// Compact gizmo around a single spline point (it sits right on the point pin); bigger gizmo
	// (base-class default) when the whole spline is selected.
	return HasSelectedPoint() ? 1.f : Super::GetGizmo2DSizeFactorImpl();
}

bool AITwinSplineTool::ShowOnlyTranslationXYGizmoImpl() const
{
	return true;
}

void AITwinSplineTool::SetCutoutTargets(TilesetAccessArray&& CutoutTargetAccesses)
{
	ensure(CutoutTargetAccesses.IsEmpty()
		|| GetUsage() == EITwinSplineUsage::MapCutout
		|| (GetUsage() == EITwinSplineUsage::Undefined && Impl->bIsLoadingSpline));

	this->CutoutTargets.Reset();
	this->CutoutTargets = std::move(CutoutTargetAccesses);
	Impl->CutoutTargetIdentifiers.clear();

	for (auto const& TilesetAccess : CutoutTargets)
	{
		if (ensure(TilesetAccess))
		{
			auto* Tileset = TilesetAccess->GetMutableTileset();
			if (Tileset)
			{
				// Store identifier used for persistence in the decoration service.
				Impl->CutoutTargetIdentifiers.insert(TilesetAccess->GetDecorationKey());

				// Create the cut-out overlay now, to avoid letting the iModel or reality data disappear when
				// we start drawing the first cut-out polygon.
				TilesetAccess->InitCutoutOverlay();
			}
		}
	}
}

AITwinSplineTool::TilesetAccessArray const& AITwinSplineTool::GetCutoutTargets() const
{
	return this->CutoutTargets;
}

void AITwinSplineTool::SetAutoSelectCutoutTarget(bool bInAutoSelectCutoutTarget)
{
	Impl->SetAutoSelectCutoutTarget(bInAutoSelectCutoutTarget);
}

AITwinSplineTool::FAutomaticVisibilityDisabler::FAutomaticVisibilityDisabler()
	: bAutomaticVisibility_Old(AutomaticSplineVisibility())
{
	SetAutomaticSplineVisibility(false);
}
AITwinSplineTool::FAutomaticVisibilityDisabler::~FAutomaticVisibilityDisabler()
{
	SetAutomaticSplineVisibility(bAutomaticVisibility_Old);
}

/* static */
bool AITwinSplineTool::AutomaticSplineVisibility()
{
	return FImpl::bAutomaticSplineVisibility;
}
/* static */
void AITwinSplineTool::SetAutomaticSplineVisibility(bool bAutomatic)
{
	FImpl::bAutomaticSplineVisibility = bAutomatic;
}

bool AITwinSplineTool::GetInvertSelectedSplineEffect() const
{
	return Impl->GetInvertSelectedSplineEffect();
}
void AITwinSplineTool::SetInvertSelectedSplineEffect(bool bInvertEffect)
{
	Impl->SetInvertSelectedSplineEffect(bInvertEffect);
}

EITwinTangentMode AITwinSplineTool::GetTangentMode() const
{
	return Impl->GetTangentMode();
}

void AITwinSplineTool::SetTangentMode(EITwinTangentMode TangentMode)
{
	Impl->SetTangentMode(TangentMode);
}

void AITwinSplineTool::RefreshScene()
{
	Impl->RefreshScene();
}

void AITwinSplineTool::OnOverviewCamera(
	AITwinSplineHelper const* SpecificSpline /*= nullptr*/, bool bInUndoRedoContext /*= false*/)
{
	// Compute a top view camera transformation, centered on current spline
	FVector RefLocation = FVector::ZeroVector;
	FBox BBox;
	if (!Impl->GetOverviewCameraReferencePosition(RefLocation, BBox, SpecificSpline))
	{
		return;
	}
	const UWorld* World = GetWorld();
	const APlayerController* PlayerController = World ? World->GetFirstPlayerController() : nullptr;
	if (!ensure(PlayerController))
		return;

	auto BBoxSize = BBox.GetSize().Length();
	float FOVInDegrees = 60.f;
	FRotator Rot(0.0f, 0.0f, 0.0f);
	FTransform CurrentCameraTsf;

	// Get current camera transformation
	APawn const* Pawn = PlayerController->GetPawnOrSpectator();
	if (ensure(Pawn))
	{
		Rot = Pawn->GetActorRotation();
		CurrentCameraTsf = Pawn->GetActorTransform();

		TInlineComponentArray<UCameraComponent*> cameras;
		Pawn->GetComponents<UCameraComponent>(cameras);
		for (UCameraComponent const* cameraComponent : cameras)
		{
			FOVInDegrees = cameraComponent->FieldOfView;
			BBoxSize *= std::max(1.f, cameraComponent->AspectRatio);
			break;
		}
	}

	// Frame the bounding box
	const float HalfFov = FMath::DegreesToRadians(FOVInDegrees) / 2.f;
	float Dist = 0.5 * BBoxSize / FMath::Tan(HalfFov);

	// Adjust the trace extent used in picking, so that one can always select the spline or its points from
	// the new camera view.
	float TraceExtentInMeters = 2.f * Dist * 0.01f;
	if (this->GetCustomPickingExtentInMeters() < TraceExtentInMeters)
	{
		this->SetCustomPickingExtentInMeters(TraceExtentInMeters);
	}

	FTransform NewCameraTsf;
	NewCameraTsf.SetTranslation(RefLocation + (1.2 * Dist * FVector::UpVector));

	// Make camera look down.
	bool bHasSetRotation = false;
	FVector CurCameraDir = Rot.Vector();

	FVector TargetCameraDir(FVector::DownVector);
	// Avoid using strictly DownVector, as it leads to degenerated cases...
	TargetCameraDir += 0.01 * CurCameraDir;
	TargetCameraDir.Normalize();

	if ((CurCameraDir | TargetCameraDir) < 0.9)
	{
		const FQuat DeltaRotationQuat = FQuat::FindBetween(CurCameraDir, TargetCameraDir);
		if (!DeltaRotationQuat.ContainsNaN())
		{
			NewCameraTsf.SetRotation(DeltaRotationQuat * CurrentCameraTsf.GetRotation());
			NewCameraTsf.NormalizeRotation();
			bHasSetRotation = true;
		}
	}
	if (!bHasSetRotation)
	{
		NewCameraTsf.SetRotation(CurrentCameraTsf.GetRotation());
	}

	// When calling this in the undo/redo system, we should not broadcast the event, or else a new undo
	// entry will be created...
	if (!bInUndoRedoContext)
	{
		OverviewCameraEvent.Broadcast(CurrentCameraTsf);
	}

	StartBlendedCameraMovement(NewCameraTsf);
}

void AITwinSplineTool::StartBlendedCameraMovement(const FTransform& NewCameraTransform)
{
	ITwin::StartBlendedCameraMovement(GetWorld(), NewCameraTransform);
}

void AITwinSplineTool::SetPopulationTool(AITwinPopulationTool* InPopulationTool)
{
	PopulationTool = InPopulationTool;
}


namespace
{
	class FSplineStateRecord : public AITwinInteractiveTool::IActiveStateRecord
	{
	public:
		FSplineStateRecord(AITwinSplineTool const& InTool)
			: Usage(InTool.GetUsage())
		{
			for (auto const& TilesetAcc : InTool.GetCutoutTargets())
			{
				CutoutTargets.Push(TilesetAcc->Clone());
			}
		}

		EITwinSplineUsage Usage = EITwinSplineUsage::Undefined;
		AITwinSplineTool::TilesetAccessArray CutoutTargets;
	};
}

TUniquePtr<AITwinInteractiveTool::IActiveStateRecord> AITwinSplineTool::MakeStateRecord() const
{
	return MakeUnique<FSplineStateRecord>(*this);
}

bool AITwinSplineTool::RestoreState(IActiveStateRecord const& State)
{
	FSplineStateRecord const* SplineState = static_cast<FSplineStateRecord const*>(&State);

	AITwinSplineTool::TilesetAccessArray Targets;
	for (auto const& TilesetAcc : SplineState->CutoutTargets)
	{
		Targets.Push(TilesetAcc->Clone());
	}
	ITwin::EnableSplineTool(GetWorld(), true, SplineState->Usage, std::move(Targets));
	return IsEnabled();
}

namespace
{
	AITwinSplineHelper* FindSplineByRefID(UWorld* World, AdvViz::SDK::RefID const& RefId)
	{
		for (TActorIterator<AITwinSplineHelper> SplineIter(World); SplineIter; ++SplineIter)
		{
			if (SplineIter->GetAVizSplineId() == RefId)
				return *SplineIter;
		}
		return nullptr;
	}

	class FSplineSelectionRecord : public AITwinInteractiveTool::ISelectionRecord
	{
	public:
		FSplineSelectionRecord(AITwinSplineHelper* InSpline, int32 InPointIndex)
			: SelectedPointIndex(InPointIndex)
		{
			if (ensure(InSpline))
				SelectedSplineID = InSpline->GetAVizSplineId();
		}

		AdvViz::SDK::RefID SelectedSplineID = AdvViz::SDK::RefID::Invalid();
		int32 SelectedPointIndex = INDEX_NONE;
	};
}

TUniquePtr<AITwinInteractiveTool::ISelectionRecord> AITwinSplineTool::MakeSelectionRecord() const
{
	if (ensure(Impl->HasSelection()))
	{
		return MakeUnique<FSplineSelectionRecord>(
			Impl->GetSelectedSpline(), Impl->GetSelectedPointIndex());
	}
	return {};
}

bool AITwinSplineTool::HasSameSelection(ISelectionRecord const& Selection) const
{
	FSplineSelectionRecord const* SplineSelection = static_cast<FSplineSelectionRecord const*>(&Selection);
	return Impl->GetSelectedSpline()
		&& Impl->GetSelectedSpline()->GetAVizSplineId() == SplineSelection->SelectedSplineID
		&& Impl->GetSelectedPointIndex() == SplineSelection->SelectedPointIndex;
}

bool AITwinSplineTool::RestoreSelection(ISelectionRecord const& Selection)
{
	FSplineSelectionRecord const* SplineSelection = static_cast<FSplineSelectionRecord const*>(&Selection);
	if (SplineSelection->SelectedSplineID.IsValid())
	{
		AITwinSplineHelper* SplineToSelect = FindSplineByRefID(GetWorld(), SplineSelection->SelectedSplineID);
		if (!ensure(SplineToSelect))
			return false;
		if (Impl->GetSelectedSpline() != SplineToSelect)
			Impl->SetSelectedSpline(SplineToSelect);
		if (Impl->GetSelectedPointIndex() != SplineSelection->SelectedPointIndex)
			Impl->SetSelectedPointIndex(SplineSelection->SelectedPointIndex);
		return true;
	}
	else
	{
		return false;
	}
}


namespace
{
	class FSplineItemBackup : public AITwinInteractiveTool::IItemBackup
	{
	public:
		FSplineItemBackup(AITwinSplineHelper const& InSpline, bool bInIsPointDeletion)
			: bIsPointDeletion(bInIsPointDeletion)
		{
			auto const AVizSpline = InSpline.GetAVizSpline();
			if (AVizSpline)
			{
				auto spline = AVizSpline->GetRAutoLock();
				AVizSplineBackup = spline->Clone();
				auto splineBackup = AVizSplineBackup->GetRAutoLock();
				ensure(splineBackup->GetId() == spline->GetId());
				ensure(splineBackup->GetId().IsValid());
			}
		}

		virtual FString GetGenericName() const override
		{
			FString ItemName;
			if (AVizSplineBackup)
			{
				auto splineBackup = AVizSplineBackup->GetRAutoLock();
				if (splineBackup->GetUsage() == AdvViz::SDK::ESplineUsage::MapCutout)
					ItemName = TEXT("polygon");
				else
					ItemName = TEXT("spline");
			}
			else
			{
				ItemName = TEXT("spline");
			}
			if (bIsPointDeletion)
				ItemName += TEXT(" point");
			return ItemName;
		}

		const bool bIsPointDeletion;
		AdvViz::SDK::ISplinePtr AVizSplineBackup;
	};
}

TUniquePtr<AITwinInteractiveTool::IItemBackup> AITwinSplineTool::MakeSelectedItemBackup() const
{
	if (ensure(Impl->HasSelection()))
	{
		return MakeUnique<FSplineItemBackup>(
			*Impl->GetSelectedSpline(), Impl->CanDeletePoint());
	}
	return {};
}

bool AITwinSplineTool::RestoreItem(IItemBackup const& ItemBackup)
{
	FSplineItemBackup const* SplineBackup = static_cast<FSplineItemBackup const*>(&ItemBackup);
	if (SplineBackup->AVizSplineBackup)
	{
		// Depending on whether we deleted a point or a full spline, we may have to instantiate a new spline
		// here.
		auto splineBackup = SplineBackup->AVizSplineBackup->GetRAutoLock();
		AITwinSplineHelper* ExistingSpline = FindSplineByRefID(GetWorld(),
			splineBackup->GetId());
		ensure((ExistingSpline != nullptr) == SplineBackup->bIsPointDeletion);

		bool bRestored = false;
		if (ExistingSpline)
		{
			ExistingSpline->SetAVizSpline(splineBackup->Clone());
			ensure(ExistingSpline->GetAVizSplineId() == splineBackup->GetId());
			bRestored = true;
		}
		else if (!SplineBackup->bIsPointDeletion)
		{
			// Recreate spline helper from the backup.
			TilesetAccessArray LinkedTilesets;
			ITwin::GetLinkedTilesets(LinkedTilesets, SplineBackup->AVizSplineBackup, GetWorld());
			AdvViz::SDK::ISplinePtr const RestoredSpline = splineBackup->Clone();
			bRestored = LoadSpline(RestoredSpline, std::move(LinkedTilesets));
			// Notify the manager
			if (Impl->splinesManager)
			{
				Impl->splinesManager->RestoreSpline(RestoredSpline);
			}
		}
		if (bRestored)
		{
			Impl->TriggerDelayedRefresh();
		}
		return bRestored;
	}
	return false;
}


namespace
{
	static std::optional<AITwinSplineTool::FAutomaticVisibilityDisabler> AutoVizDisabler;

	class [[nodiscard]] FSplineToolDisabler : public AITwinInteractiveTool::FToolDisabler
	{
		using Super = AITwinInteractiveTool::FToolDisabler;
	public:
		FSplineToolDisabler(AITwinInteractiveTool* InTool);
		virtual ~FSplineToolDisabler();
	private:
		TArray<TWeakObjectPtr<AITwinSplineHelper>> HiddenSplines;
	};

	FSplineToolDisabler::FSplineToolDisabler(AITwinInteractiveTool* InTool)
		: Super(InTool)
	{
		if (InTool && InTool->GetWorld())
		{
			// Hide all splines.
			for (TActorIterator<AITwinSplineHelper> SplineIter(InTool->GetWorld()); SplineIter; ++SplineIter)
			{
				AITwinSplineHelper* Spline = *SplineIter;
				if (!Spline->IsHidden())
				{
					Spline->SetActorHiddenInGame(true);
					HiddenSplines.Add(Spline);
				}
			}
		}
	}

	FSplineToolDisabler::~FSplineToolDisabler()
	{
		// Restore hidden splines visibility.
		for (auto const& SplinePtr : HiddenSplines)
		{
			if (SplinePtr.IsValid())
			{
				SplinePtr->SetActorHiddenInGame(false);
			}
		}
		if (ensure(AutoVizDisabler.has_value()))
		{
			AutoVizDisabler.reset();
		}
	}
}

TSharedPtr<AITwinInteractiveTool::FToolDisabler> AITwinSplineTool::MakeToolDisabler()
{
	// Disable automatic visibility toggle: FSplineToolDisabler will hide and restore all splines,
	// independently of their usage.
	ensure(!AutoVizDisabler.has_value());
	AutoVizDisabler.emplace();
	return MakeShared<FSplineToolDisabler>(this);
}


namespace ITwin
{
	AITwinSplineTool* GetSplineTool(const UWorld* World)
	{
		AActor* Tool = UGameplayStatics::GetActorOfClass(World, AITwinSplineTool::StaticClass());
		if (IsValid(Tool))
		{
			return Cast<AITwinSplineTool>(Tool);
		}
		return nullptr;
	}

	void EnableSplineTool(UObject* WorldContextObject, bool bEnable, EITwinSplineUsage Usage,
		AITwinSplineTool::TilesetAccessArray&& CutoutTargets /*= {}*/,
		bool bAutomaticCutoutTarget /*= false*/)
	{
		ensureMsgf(!bEnable || Usage != EITwinSplineUsage::MapCutout || !CutoutTargets.IsEmpty() || bAutomaticCutoutTarget,
			TEXT("Cut-out mode requires to provide target tileset(s)"));

		AITwinSplineTool* SplineTool = GetSplineTool(WorldContextObject->GetWorld());
		if (SplineTool)
		{
			if (bEnable && Usage != EITwinSplineUsage::Undefined)
			{
				// Usage must be filled before enabling the tool, in order to show only the splines matching the
				// active usage.
				SplineTool->SetUsage(Usage);
			}
			SplineTool->SetCutoutTargets(std::move(CutoutTargets));
			SplineTool->SetAutoSelectCutoutTarget(bAutomaticCutoutTarget);

			// Connect the spline tool to the population tool if applicable.
			SplineTool->SetPopulationTool(Cast<AITwinPopulationTool>(WorldContextObject));

			SplineTool->SetEnabled(bEnable);

			if (bEnable)
			{
				SplineTool->ResetToDefault();
			}
		}
	}

	TWeakObjectPtr<AITwinSplineTool> ActivateSplineTool(UWorld* World,
														EITwinSplineUsage Usage,
														TWeakObjectPtr<AITwinSplineTool> const& InSplineTool /*= {}*/)
	{
		TWeakObjectPtr<AITwinSplineTool> SplineTool = InSplineTool;
		if (!SplineTool.IsValid())
		{
			SplineTool = GetSplineTool(World);
		}
		if (ensure(SplineTool.IsValid()))
		{
			bool bNeedEnableSplineTool = false;
			if (SplineTool->IsEnabled())
			{
				bNeedEnableSplineTool = SplineTool->GetUsage() != Usage;
			}
			else
			{
				AITwinInteractiveTool::DisableAll(World);
				bNeedEnableSplineTool = true;
			}
			if (bNeedEnableSplineTool)
			{
				EnableSplineTool(World, true, Usage, {},
					Usage == EITwinSplineUsage::MapCutout/*bAutomaticCutoutTarget*/);
			}
		}
		return SplineTool;
	}

	void SelectSpline(AITwinSplineHelper* SplineHelper,
					  int32 SelectedPointIndex,
					  UWorld* World,
					  TWeakObjectPtr<AITwinSplineTool> const& InSplineTool /*= {}*/)
	{
		TWeakObjectPtr<AITwinSplineTool> SplineTool = InSplineTool;
		if (!SplineTool.IsValid())
		{
			SplineTool = GetSplineTool(World);
		}
		if (!ensure(SplineTool.IsValid()))
		{
			return;
		}
		if (SplineTool->IsInteractiveCreationMode())
		{
			// Don't change selection while creating a new spline, as it would interfere with the creation
			// process.
			return;
		}
		if (SplineHelper)
		{
			if (!SplineTool->IsEnabled())
			{
				AITwinInteractiveTool::DisableAll(World);
			}
			AITwinSplineTool::TilesetAccessArray CutoutTargets;
			if (SplineHelper->GetUsage() == EITwinSplineUsage::MapCutout)
			{
				GetLinkedTilesets(CutoutTargets, SplineHelper->GetAVizSpline(), World);
			}
			EnableSplineTool(World, true, SplineHelper->GetUsage(), std::move(CutoutTargets));
			SplineTool->SetSelectedSpline(SplineHelper);
			SplineTool->SetSelectedPointIndex(SelectedPointIndex, true/*bBroadcastPointSelection*/);

			// Make sure the selection gizmo will point at the newly selected point.
			SplineTool->SplineSelectionEvent.Broadcast();

			if (SelectedPointIndex != INDEX_NONE)
			{
				SplineTool->SplineSelectedEvent.Broadcast();
			}
		}
		else
		{
			// Deselect
			SplineTool->SetSelectedSpline(nullptr);
		}
	}
}


#if ENABLE_DRAW_DEBUG

// Console command to flip the selected cutout polygon
static FAutoConsoleCommandWithWorldAndArgs FCmd_ITwinFlipSelectedCutoutPolygon(
	TEXT("cmd.ITwinFlipSelectedCutoutPolygon"),
	TEXT("Flip selected cutout polygon effect."),
	FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
{
	auto SplineToolActor = TWorldSingleton<AITwinSplineTool>().Get(World);
	if (ensure(SplineToolActor) && SplineToolActor->GetSelectedSpline())
	{
		SplineToolActor->SetInvertSelectedSplineEffect(!SplineToolActor->GetInvertSelectedSplineEffect());
	}
}));

#endif // ENABLE_DRAW_DEBUG
