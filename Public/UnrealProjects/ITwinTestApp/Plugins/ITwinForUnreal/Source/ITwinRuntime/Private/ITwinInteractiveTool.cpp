/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinInteractiveTool.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/


#include <ITwinInteractiveTool.h>

#include <Helpers/ITwinPickingActor.h>
#include <Helpers/ITwinTracingHelper.h>
#include <Helpers/ITwinTransform2DGizmoUtils.h>
#include <Helpers/WorldSingleton.h>
#include <Population/ITwinPopulation.h>
#include <Spline/ITwinSplineHelper.h>

// UE headers
#include <Blueprint/SlateBlueprintLibrary.h>
#include <EngineUtils.h> // for TActorIterator<>
#include <Framework/Application/SlateApplication.h>
#include <GameFramework/PlayerController.h>

#include <Compil/BeforeNonUnrealIncludes.h>
#	include <SDK/Core/Tools/Log.h>
#include <Compil/AfterNonUnrealIncludes.h>

AITwinInteractiveTool::AITwinInteractiveTool()
	: AActor()
{
	// The base class ticks to drive the generic gizmo drags (see TickGenericGizmoDrag); the body
	// early-outs when no drag is in progress.
	PrimaryActorTick.bCanEverTick = true;

	// Following commit h=d0d50d13, we use the PickingActor to deal with visibilities of elements.
	// By default, the trace extent of the picking actor is 1km, which can be too small when painting
	// from top view => restore the previous value of extent, before we find a more generic fix.
	// Note that in the case of the cutout polygon, we may adjust this value afterwards, see
	// U3DMapWidgetImpl::#OnOverviewCamera.
	// A corresponding task was added: AzDev#1616103
	SetCustomPickingExtentInMeters(1e6f);
}

void AITwinInteractiveTool::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	TickGenericGizmoDrag();
}

void AITwinInteractiveTool::SetEnabled(bool bValue)
{
	SetEnabledImpl(bValue);
}

bool AITwinInteractiveTool::IsEnabled() const
{
	return IsEnabledImpl();
}

/*static*/ void AITwinInteractiveTool::DisableAll(UWorld* World)
{
	for (TActorIterator<AITwinInteractiveTool> It(World); It; ++It)
	{
		AITwinInteractiveTool* ItTool = *It;
		if (ItTool->IsEnabled())
			ItTool->SetEnabled(false);
	}
}

/*static*/ AITwinInteractiveTool* AITwinInteractiveTool::GetActiveTool(UWorld* World)
{
	for (TActorIterator<AITwinInteractiveTool> It(World); It; ++It)
	{
		AITwinInteractiveTool* ItTool = *It;
		if (ItTool->IsEnabled())
			return ItTool;
	}
	return nullptr;
}

AITwinInteractiveTool::IActiveStateRecord::~IActiveStateRecord()
{

}

TUniquePtr<AITwinInteractiveTool::IActiveStateRecord> AITwinInteractiveTool::MakeStateRecord() const
{
	return MakeUnique<IActiveStateRecord>();
}

bool AITwinInteractiveTool::RestoreState(IActiveStateRecord const& /*State*/)
{
	ResetToDefault();
	return true;
}

/// Enable the tool, while deactivating the others if needed.
bool AITwinInteractiveTool::MakeActiveTool(IActiveStateRecord const& State)
{
	if (!this->IsEnabled())
	{
		AITwinInteractiveTool::DisableAll(GetWorld());
		// Some tools (spline tool...) also handle different states, and need to restore the good one upon
		// activation.
		if (this->RestoreState(State))
			this->SetEnabled(true);
	}
	return this->IsEnabled();
}


AITwinInteractiveTool::FToolDisabler::FToolDisabler(AITwinInteractiveTool* InTool)
	: Tool(InTool)
	, bEnabledBackup(InTool ? InTool->IsEnabled() : false)
{
	if (ensure(Tool.IsValid()))
		Tool->SetEnabled(false);
}

AITwinInteractiveTool::FToolDisabler::~FToolDisabler()
{
	if (Tool.IsValid())
		Tool->SetEnabled(bEnabledBackup);
}

TSharedPtr<AITwinInteractiveTool::FToolDisabler> AITwinInteractiveTool::MakeToolDisabler()
{
	return MakeShared<FToolDisabler>(this);
}


bool AITwinInteractiveTool::StartInteractiveCreation()
{
	return StartInteractiveCreationImpl();
}

bool AITwinInteractiveTool::IsInteractiveCreationMode() const
{
	return IsInteractiveCreationModeImpl();
}

void AITwinInteractiveTool::AbortInteractiveCreation(bool bTriggeredFromITS)
{
	AbortInteractiveCreationImpl(bTriggeredFromITS);
}

void AITwinInteractiveTool::ValidateInteractiveCreation(bool bTriggeredFromITS)
{
	ValidateInteractiveCreationImpl(bTriggeredFromITS);
}

bool AITwinInteractiveTool::DoMouseClickAction()
{
	return DoMouseClickActionImpl();
}

AITwinInteractiveTool::ISelectionRecord::~ISelectionRecord()
{
}

bool AITwinInteractiveTool::HasSelection() const
{
	return HasSelectionImpl();
}

FTransform AITwinInteractiveTool::GetSelectionTransform() const
{
	return GetSelectionTransformImpl();
}

void AITwinInteractiveTool::OnSelectionTransformStarted()
{
	OnSelectionTransformStartedImpl();
}

void AITwinInteractiveTool::OnSelectionTransformCompleted()
{
	OnSelectionTransformCompletedImpl();
}

void AITwinInteractiveTool::SetSelectionTransform(const FTransform& Transform)
{
	SetSelectionTransformImpl(Transform);
}

AITwinInteractiveTool::IItemBackup::~IItemBackup()
{
}

void AITwinInteractiveTool::DeleteSelection()
{
	DeleteSelectionImpl();
}

void AITwinInteractiveTool::ResetToDefault()
{
	ResetToDefaultImpl();
}

bool AITwinInteractiveTool::IsPopulationTool() const
{
	return IsPopulationToolImpl();
}

void AITwinInteractiveTool::SetUsedForPopulation(bool bForPopulation)
{
	SetUsedForPopulationImpl(bForPopulation);
}

bool AITwinInteractiveTool::IsUsedOnCutoutPrimitive() const
{
	return IsUsedOnCutoutPrimitiveImpl();
}

void AITwinInteractiveTool::SetUsedOnCutoutPrimitive(bool bForCutout)
{
	SetUsedOnCutoutPrimitiveImpl(bForCutout);
}

void AITwinInteractiveTool::SetUsedForPathAnim(bool bForPathAnim)
{
	SetUsedForPathAnimImpl(bForPathAnim);
}

bool AITwinInteractiveTool::IsUsedForPathAnim() const
{
	return IsUsedForPathAnimImpl();
}

bool AITwinInteractiveTool::IsCompatibleWithGizmo() const
{
	return IsCompatibleWithGizmoImpl();
}

bool AITwinInteractiveTool::ShowOnlyTranslationZGizmo() const
{
	return ShowOnlyTranslationZGizmoImpl();
}

bool AITwinInteractiveTool::ShowOnlyTranslationXYGizmo() const
{
	return ShowOnlyTranslationXYGizmoImpl();
}

bool AITwinInteractiveTool::bCanUse2DGizmo = true;
/* static */
void AITwinInteractiveTool::SetCanUse2DGizmo(bool bUse2DGizmo)
{
	bCanUse2DGizmo = bUse2DGizmo;
}

bool AITwinInteractiveTool::Uses2DGizmo() const
{
	return bCanUse2DGizmo && Uses2DGizmoImpl();
}

float AITwinInteractiveTool::GetGizmo2DSizeFactor() const
{
	return GetGizmo2DSizeFactorImpl();
}

FQuat AITwinInteractiveTool::GetGizmo2DAxesRotation() const
{
	FQuat AxesRotation = GetGizmo2DAxesRotationImpl();
	if (AxesRotation.ContainsNaN())
	{
		BE_LOGW("TransformGizmo", "Invalid 2D gizmo axes rotation, falling back to world axes");
		return FQuat::Identity;
	}
	return AxesRotation.GetNormalized();
}

bool AITwinInteractiveTool::StartMovingSelectionOnSurface(bool bChangeHeightOnly /*= false*/)
{
	return StartMovingSelectionOnSurfaceImpl(bChangeHeightOnly);
}

bool AITwinInteractiveTool::StartRotatingSelection()
{
	return StartRotatingSelectionImpl();
}

bool AITwinInteractiveTool::StartRotatingSelectionAroundAxis(EAxis::Type Axis)
{
	switch (Axis)
	{
	case EAxis::X:
		return StartGenericGizmoDrag(EGizmoDragMode::RotateX);
	case EAxis::Y:
		return StartGenericGizmoDrag(EGizmoDragMode::RotateY);
	case EAxis::Z:
		return StartRotatingSelection();
	default:
		BE_LOGW("TransformGizmo", "Invalid rotation axis for a gizmo rotation drag");
		return false;
	}
}

bool AITwinInteractiveTool::StartScalingSelection()
{
	return StartScalingSelectionImpl();
}

bool AITwinInteractiveTool::StartMovingSelectionOnSurfaceImpl(bool bChangeHeightOnly)
{
	return StartGenericGizmoDrag(
		bChangeHeightOnly ? EGizmoDragMode::Height : EGizmoDragMode::TranslateXY);
}

bool AITwinInteractiveTool::StartRotatingSelectionImpl()
{
	return StartGenericGizmoDrag(EGizmoDragMode::RotateZ);
}

bool AITwinInteractiveTool::StartScalingSelectionImpl()
{
	return StartGenericGizmoDrag(EGizmoDragMode::ScaleUniform);
}

bool AITwinInteractiveTool::StartGenericGizmoDrag(EGizmoDragMode Mode)
{
	if (GizmoDragMode != EGizmoDragMode::None)
		return true;
	if (Mode == EGizmoDragMode::None
		|| !IsEnabled() || !HasSelection() || IsInteractiveCreationMode())
	{
		return false;
	}
	APlayerController* PlayerController = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!PlayerController || !FSlateApplication::IsInitialized())
		return false;

	GizmoDragStartTransform = GetSelectionTransform();
	GizmoDragStartCursorDesktop = FSlateApplication::Get().GetCursorPos();
	FVector2D CursorViewport;
	USlateBlueprintLibrary::AbsoluteToViewport(GetWorld(), GizmoDragStartCursorDesktop,
		GizmoDragStartCursorPixel, CursorViewport);
	GizmoDragGroundClearance.Reset();
	GizmoDragSurfacePickOffset = FVector2D::ZeroVector;
	if (Mode == EGizmoDragMode::TranslateXY)
	{
		const FVector StartLocation = GizmoDragStartTransform.GetLocation();
		FVector SurfaceLocation = StartLocation;
		double GroundHeight = 0.;
		if (FindGizmoGroundHeight(StartLocation, 10., GroundHeight))
		{
			GizmoDragGroundClearance = StartLocation.Z - GroundHeight;
			SurfaceLocation.Z = GroundHeight;
		}
		else
		{
			GizmoDragGroundClearance = 0.;
		}
		FVector2D SurfacePixel;
		if (PlayerController->ProjectWorldLocationToScreen(SurfaceLocation, SurfacePixel, true))
			GizmoDragSurfacePickOffset = SurfacePixel - GizmoDragStartCursorPixel;
	}
	bGizmoDragCursorMoved = false;

	// Orientation of the gizmo axes: identity by default (world axes); the cut-out plane supplies
	// its own orientation, so its drags operate in plane-local space (like the 3D gizmo). The axes
	// are captured at drag start, so the whole drag stays relative to the starting transform.
	const FQuat GizmoAxes = GetGizmo2DAxesRotation();
	if (Mode == EGizmoDragMode::Height)
	{
		GizmoDragHeightAxis = GizmoAxes.GetAxisZ();
	}

	if (Mode == EGizmoDragMode::ScaleUniform)
	{
		FVector2D AnchorPixel;
		if (!PlayerController->ProjectWorldLocationToScreen(
				GizmoDragStartTransform.GetLocation(), AnchorPixel, true))
			return false;
		GizmoDragScaleStartOffset = GizmoDragStartCursorPixel - AnchorPixel;
		if (!ITwin::Transform2DGizmo::GetUniformScaleFactor(
				GizmoDragScaleStartOffset, FVector2D::ZeroVector).IsSet())
			return false;
	}

	if (Mode == EGizmoDragMode::RotateZ || Mode == EGizmoDragMode::RotateX
		|| Mode == EGizmoDragMode::RotateY)
	{
		// Record the screen-space angle of the cursor around the selection, and measure the
		// on-screen direction of an increasing world angle around the rotation axis (which depends
		// on the camera orientation).
		const FVector AnchorLocation = GizmoDragStartTransform.GetLocation();
		FVector2D AnchorPixel;
		if (!PlayerController->ProjectWorldLocationToScreen(AnchorLocation, AnchorPixel, true))
			return false;
		const FVector2D ToCursor = GizmoDragStartCursorPixel - AnchorPixel;
		if (ToCursor.IsNearlyZero())
			return false;
		GizmoDragStartScreenAngle = FMath::Atan2(ToCursor.Y, ToCursor.X);

		const FVector RotationAxis = (Mode == EGizmoDragMode::RotateX) ? GizmoAxes.GetAxisX()
			: (Mode == EGizmoDragMode::RotateY) ? GizmoAxes.GetAxisY() : GizmoAxes.GetAxisZ();
		// Unit vector lying in the rotation plane, used to probe the on-screen spin direction.
		const FVector ProbeSeed = (Mode == EGizmoDragMode::RotateX)
			? GizmoAxes.GetAxisY() : GizmoAxes.GetAxisX();
		GizmoDragRotationAxis = RotationAxis;
		constexpr double ProbeRadius = 100.;
		constexpr double ProbeAngle = 0.1;
		FVector2D Probe0Pixel, Probe1Pixel;
		if (!PlayerController->ProjectWorldLocationToScreen(
				AnchorLocation + ProbeSeed * ProbeRadius, Probe0Pixel, true)
			|| !PlayerController->ProjectWorldLocationToScreen(
				AnchorLocation + FQuat(RotationAxis, ProbeAngle).RotateVector(ProbeSeed) * ProbeRadius,
				Probe1Pixel, true))
		{
			return false;
		}
		const FVector2D ToProbe0 = Probe0Pixel - AnchorPixel;
		const FVector2D ToProbe1 = Probe1Pixel - AnchorPixel;
		if (ToProbe0.IsNearlyZero() || ToProbe1.IsNearlyZero())
			return false;
		const double ScreenAngleDelta = FMath::FindDeltaAngleRadians(
			FMath::Atan2(ToProbe0.Y, ToProbe0.X), FMath::Atan2(ToProbe1.Y, ToProbe1.X));
		GizmoDragSpinSign = (ScreenAngleDelta >= 0.) ? 1. : -1.;
	}

	// Prevent the camera from moving during the drag.
	PlayerController->SetIgnoreLookInput(true);
	GizmoDragMode = Mode;

	// Notify the listeners which would be notified upon viewport gestures (here the mouse press was
	// consumed at the Slate level, so the application mouse bindings did not fire).
	OnSelectionTransformStarted();
	// Dedicated event allowing the application to record the gesture (typically for undo/redo).
	SelectionDragStartedEvent.Broadcast();
	return true;
}

void AITwinInteractiveTool::StopGenericGizmoDrag()
{
	if (GizmoDragMode == EGizmoDragMode::None)
		return;
	GizmoDragMode = EGizmoDragMode::None;

	APlayerController* PlayerController = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (PlayerController)
	{
		PlayerController->SetIgnoreLookInput(false);
	}
	OnSelectionTransformCompleted();
	// Let the application finalize the gesture (typically create an undo entry).
	SelectionDragCompletedEvent.Broadcast();
}

void AITwinInteractiveTool::TickGenericGizmoDrag()
{
	if (GizmoDragMode == EGizmoDragMode::None)
		return;
	// NB: the mouse state is queried at the Slate level: the press/release are consumed by the gizmo
	// widget and never reach the player input.
	const bool bLeftMouseButtonDown = FSlateApplication::IsInitialized()
		&& FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton);
	if (!HasSelection() || !bLeftMouseButtonDown)
	{
		StopGenericGizmoDrag();
		return;
	}
	// Only modify the selection once the cursor has actually moved, so that a simple click on the
	// gizmo does not alter it.
	if (!bGizmoDragCursorMoved)
	{
		constexpr double DragThresholdSquared = 9.0; // 3 pixels
		bGizmoDragCursorMoved = FVector2D::DistSquared(
			FSlateApplication::Get().GetCursorPos(), GizmoDragStartCursorDesktop) > DragThresholdSquared;
		if (!bGizmoDragCursorMoved)
			return;
	}
	APlayerController* PlayerController = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!PlayerController)
		return;
	FVector2D CursorPixel, CursorViewport;
	USlateBlueprintLibrary::AbsoluteToViewport(GetWorld(), FSlateApplication::Get().GetCursorPos(),
		CursorPixel, CursorViewport);

	if (GizmoDragMode == EGizmoDragMode::Height)
	{
		// Translate the selection along the drag's translation axis - the gizmo Z axis: world up by
		// default, the plane normal for the cut-out plane - by projecting the cursor motion onto
		// the on-screen direction of that axis.
		const FVector StartLocation = GizmoDragStartTransform.GetLocation();
		constexpr double ProbeDist = 100.; // 1 meter
		FVector2D BasePixel, ProbePixel;
		if (PlayerController->ProjectWorldLocationToScreen(StartLocation, BasePixel, true)
			&& PlayerController->ProjectWorldLocationToScreen(
				StartLocation + GizmoDragHeightAxis * ProbeDist, ProbePixel, true)
			&& (ProbePixel - BasePixel).SizeSquared() > UE_KINDA_SMALL_NUMBER)
		{
			// Screen direction and length of a 1-meter step along the axis.
			const FVector2D ProbeDir = ProbePixel - BasePixel;
			const double DeltaDist = ProbeDist
				* FVector2D::DotProduct(CursorPixel - GizmoDragStartCursorPixel, ProbeDir)
				/ ProbeDir.SizeSquared();
			FVector NewLocation = StartLocation + GizmoDragHeightAxis * DeltaDist;
			// The 10 cm ground snap only makes sense when translating vertically (it would pull a
			// tilted cut-out plane off its normal axis).
			if (FMath::IsNearlyEqual(FMath::Abs(GizmoDragHeightAxis.Z), 1., UE_KINDA_SMALL_NUMBER))
			{
				NewLocation = SnapGizmoLocationToGround(NewLocation);
			}
			FTransform NewTransform = GizmoDragStartTransform;
			NewTransform.SetTranslation(NewLocation);
			SetSelectionTransform(NewTransform);
		}
	}
	else if (GizmoDragMode == EGizmoDragMode::TranslateXY)
	{
		const FVector2D SurfacePixel = CursorPixel + GizmoDragSurfacePickOffset;
		FVector RayOrigin, RayDirection;
		if (PlayerController->DeprojectScreenPositionToWorld(
			SurfacePixel.X, SurfacePixel.Y, RayOrigin, RayDirection))
		{
			constexpr double TraceExtent = 1.e8;
			FHitResult Hit;
			if (FindGizmoGroundImpact(RayOrigin, RayOrigin + RayDirection * TraceExtent, Hit))
			{
				FTransform NewTransform = GizmoDragStartTransform;
				NewTransform.SetTranslation(Hit.ImpactPoint + FVector(0., 0., GizmoDragGroundClearance.GetValue()));
				SetSelectionTransform(NewTransform);
			}
		}
	}
	else if (GizmoDragMode == EGizmoDragMode::ScaleUniform)
	{
		const TOptional<double> Factor = ITwin::Transform2DGizmo::GetUniformScaleFactor(
			GizmoDragScaleStartOffset, CursorPixel - GizmoDragStartCursorPixel);
		if (!Factor.IsSet())
		{
			BE_LOGW("TransformGizmo", "Stopping scale drag due to invalid cursor coordinates");
			StopGenericGizmoDrag();
			return;
		}
		const FVector NewScale = GizmoDragStartTransform.GetScale3D() * Factor.GetValue();
		if (NewScale.ContainsNaN())
		{
			BE_LOGW("TransformGizmo", "Stopping scale drag because the scale is not finite");
			StopGenericGizmoDrag();
			return;
		}
		FTransform NewTransform = GizmoDragStartTransform;
		NewTransform.SetScale3D(NewScale);
		SetSelectionTransform(NewTransform);
	}
	else if (GizmoDragMode == EGizmoDragMode::RotateZ || GizmoDragMode == EGizmoDragMode::RotateX
		|| GizmoDragMode == EGizmoDragMode::RotateY)
	{
		// Rotate the selection around the drag's axis (one of the gizmo axes, captured at drag
		// start - see StartGenericGizmoDrag), following the cursor around the projected anchor.
		FVector2D AnchorPixel;
		if (PlayerController->ProjectWorldLocationToScreen(
				GizmoDragStartTransform.GetLocation(), AnchorPixel, true))
		{
			const FVector2D ToCursor = CursorPixel - AnchorPixel;
			if (!ToCursor.IsNearlyZero())
			{
				const double CursorAngle = FMath::Atan2(ToCursor.Y, ToCursor.X);
				const double DeltaAngleRad = GizmoDragSpinSign
					* FMath::FindDeltaAngleRadians(GizmoDragStartScreenAngle, CursorAngle);
				FTransform NewTransform = GizmoDragStartTransform;
				NewTransform.SetRotation(
					FQuat(GizmoDragRotationAxis, DeltaAngleRad) * GizmoDragStartTransform.GetRotation());
				SetSelectionTransform(NewTransform);
			}
		}
	}
}

bool AITwinInteractiveTool::FindGizmoGroundImpact(
	const FVector& TraceStart, const FVector& TraceEnd, FHitResult& OutHit) const
{
	UWorld* World = GetWorld();
	if (!World)
		return false;

	TArray<const AActor*> IgnoredActors;
	ITwin::AppendSplineHelpers(IgnoredActors, World);
	IgnoredActors.Add(this);
	for (TActorIterator<AITwinPopulation> Population(World); Population; ++Population)
	{
		IgnoredActors.Add(*Population);
	}
	FITwinTracingHelper TracingHelper;
	TracingHelper.AddIgnoredActors(IgnoredActors);
	return TracingHelper.FindNearestImpact(OutHit, World, TraceStart, TraceEnd);
}

bool AITwinInteractiveTool::FindGizmoGroundHeight(
	const FVector& Location, double SearchAbove, double& OutHeight) const
{
	constexpr double TraceBelow = 1.e8;
	FHitResult Hit;
	if (!FindGizmoGroundImpact(Location + FVector(0., 0., SearchAbove),
		Location - FVector(0., 0., TraceBelow), Hit))
		return false;
	OutHeight = Hit.ImpactPoint.Z;
	return true;
}

FVector AITwinInteractiveTool::MaintainGizmoGroundClearance(const FVector& Location,
	const FVector& PreviousLocation, double GroundClearance) const
{
	FVector Result(Location.X, Location.Y, PreviousLocation.Z);
	const double PreviousGroundHeight = PreviousLocation.Z - GroundClearance;
	const double HorizontalDistance = FVector2D::Distance(
		FVector2D(PreviousLocation.X, PreviousLocation.Y), FVector2D(Location.X, Location.Y));
	double GroundHeight = 0.;
	if (FindGizmoGroundHeight(FVector(Location.X, Location.Y, PreviousGroundHeight),
		FMath::Max(100., HorizontalDistance * 2.), GroundHeight))
	{
		Result.Z = GroundHeight + GroundClearance;
	}
	return Result;
}

FVector AITwinInteractiveTool::SnapGizmoLocationToGround(const FVector& Location) const
{
	constexpr double SnapDistance = 10.;
	const FVector Offset(0., 0., SnapDistance);
	FHitResult Hit;
	if (FindGizmoGroundImpact(Location + Offset, Location - Offset, Hit)
		&& FMath::Abs(Hit.ImpactPoint.Z - Location.Z) < SnapDistance)
	{
		return FVector(Location.X, Location.Y, Hit.ImpactPoint.Z);
	}
	return Location;
}

void AITwinInteractiveTool::SetCustomPickingExtentInMeters(float PickingExtent)
{
	CustomPickingExtentInMeters = PickingExtent;
}

float AITwinInteractiveTool::GetCustomPickingExtentInMeters() const
{
	return (CustomPickingExtentInMeters ? *CustomPickingExtentInMeters : -1.f);
}

FHitResult AITwinInteractiveTool::DoPickingAtMousePosition(FITwinPickingResult* OutPickingResult /*= nullptr*/,
	TArray<const AActor*>&& IgnoredActors /*= {}*/,
	TArray<UPrimitiveComponent*>&& IgnoredComponents /*= {}*/,
	FVector2D const* CustomMousePosition /*= nullptr*/) const
{
	auto PickingActor = TWorldSingleton<AITwinPickingActor>().Get(GetWorld());
	FITwinPickingResult PickingResult;
	PickingActor->PickUnderCursorWithOptions(PickingResult, nullptr,
		FITwinPickingOptions{
			.bSelectElement = false,
			.bSelectMaterial = false,
			.CustomTraceExtentInMeters = GetCustomPickingExtentInMeters(),
			.CustomMousePosition = CustomMousePosition,
			.ActorsToIgnore = std::move(IgnoredActors),
			.ComponentsToIgnore = std::move(IgnoredComponents)
		});
	if (OutPickingResult)
	{
		*OutPickingResult = MoveTemp(PickingResult);
		return OutPickingResult->HitResult;
	}
	else
	{
		return MoveTemp(PickingResult.HitResult);
	}
}

void AITwinInteractiveTool::AbortInteractiveCreationImpl(bool /*bTriggeredFromITS*/)
{
}

void AITwinInteractiveTool::ValidateInteractiveCreationImpl(bool /*bTriggeredFromITS*/)
{
}
