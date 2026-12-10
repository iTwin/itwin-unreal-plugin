/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinTransform2DGizmoWidget.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#pragma once

#include "CoreMinimal.h"
#include <Blueprint/UserWidget.h>
#include <Templates/Function.h>

#include "ITwinTransform2DGizmoWidget.generated.h"

class UButton;
class UCanvasPanel;

//! Horizontal part of the 2D transform gizmo.
UENUM()
enum class EITwinGizmo2DHorizontalMode : uint8
{
	//! No horizontal part (vertical arrow only).
	None,
	//! 4 flat arrows lying on the surface plane (move the selection on the surface).
	TranslateXY,
	//! Incomplete flat circular arrow lying on the surface plane (rotate the selection around the
	//! vertical axis).
	RotateZ,
	//! Bounds-sized horizontal frame with uniform scale handles.
	ScaleXY,
	//! Two crossed vertical arc arrows over the anchor, oriented along the gizmo axes (world axes
	//! by default, the selection's local axes for the cut-out plane - see the orientation provider
	//! passed to Show): one lying in the YZ plane of those axes (rotate the selection around their
	//! X axis), one in their XZ plane (rotate around their Y axis). Used for the cut-out plane,
	//! whose rotation around its own normal is meaningless.
	RotateXY
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnITwinTransform2DGizmoPressed, bool, bHeightDrag);

//! Generic screen-space transform gizmo, drawn around a world-space anchor (a spline point, an
//! object...): depending on the mode, a horizontal part laid flat on the surface plane (4 arrows to
//! move the selection, or a circular arrow to rotate it around the vertical axis), optionally
//! combined with a vertical (up) arrow to change the height.
//! The gizmo owns its hover/press detection: the arrow regions are hit-testable (the center area is
//! not, so the underlying UI - e.g. a spline point pin - remains clickable), hovering them highlights
//! the corresponding part, and pressing them broadcasts OnGizmoPressed so that the client can start
//! an interactive transformation of the anchored item.
//! A single shared instance is used (only one item is edited at a time); see Get().
UCLASS()
class ITWINRUNTIME_API UITwinTransform2DGizmoWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	//! Returns the shared gizmo instance for the given world, creating it if needed.
	static UITwinTransform2DGizmoWidget* Get(UWorld* World);

	//! Returns the world position of the anchored item, or false if it is no longer valid (in which
	//! case the gizmo hides itself).
	using FAnchorProvider = TFunction<bool(FVector& OutWorldPosition)>;
	using FRadiusProvider = TFunction<double()>;
	using FHeightProvider = TFunction<TOptional<double>()>;
	//! Four world-space corners of the selection's horizontal footprint, in perimeter order.
	using FFootprintProvider = TFunction<bool(TArray<FVector>&)>;
	//! World-space orientation of the gizmo axes (see AITwinInteractiveTool::GetGizmo2DAxesRotation):
	//! orients the crossed rotation arcs (RotateXY) and the vertical arrow, so the visuals match the
	//! local-axis drags of the cut-out plane. World axes (identity) when not provided.
	using FOrientationProvider = TFunction<FQuat()>;

	//! Show the gizmo around the given anchor. The anchor is re-projected every frame, so the gizmo
	//! follows the item when it moves (or when the camera moves).
	//! \param InHorizontalMode Horizontal part to show (translation arrows, rotation arc, or none).
	//! \param bInShowZArrow Show the vertical (up) arrow (change the height).
	//! \param InSizeFactor Scale factor applied to the on-screen size of the gizmo (1 is the compact
	//!        size used for spline points).
	//! \param InOrientationProvider Optional orientation of the gizmo axes (default: world axes).
	void Show(FAnchorProvider InAnchorProvider,
		EITwinGizmo2DHorizontalMode InHorizontalMode = EITwinGizmo2DHorizontalMode::TranslateXY,
		bool bInShowZArrow = false,
		float InSizeFactor = 1.f,
		FRadiusProvider InRadiusProvider = {},
		FHeightProvider InHeightProvider = {},
		FFootprintProvider InFootprintProvider = {},
		FOrientationProvider InOrientationProvider = {});

	//! Hide the gizmo (and reset the external highlight).
	void Hide();

	bool IsShown() const;

	//! Highlight the arrows independently of the hover state (typically while the anchored item is
	//! being moved interactively, as the cursor is then over the item, not over the arrows).
	void SetExternallyHighlighted(bool bHighlighted);

	//! Set the normal/highlighted colors of the arrows.
	void SetColors(const FLinearColor& InNormalColor, const FLinearColor& InHighlightColor);

	//! Rotation axis matching the arc grabbed last in RotateXY mode: EAxis::X for the arc lying in
	//! the YZ plane of the gizmo axes, EAxis::Y for the arc in their XZ plane (the gizmo axes are
	//! the cut-out plane's local axes, see FOrientationProvider); EAxis::None when the current mode
	//! has no per-axis regions (or nothing was pressed). Meant to be queried from an OnGizmoPressed
	//! handler, to start the rotation around the right axis.
	EAxis::Type GetPressedRotationAxis() const;

	//! Broadcast when one of the arrows is pressed with the left mouse button. The parameter is true
	//! if the vertical (up) arrow was pressed (height change), false for the horizontal part (move on
	//! the surface or rotate, depending on the mode passed to Show).
	UPROPERTY()
	FOnITwinTransform2DGizmoPressed OnGizmoPressed;

protected:
	virtual bool Initialize() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId,
		const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

private:
	UFUNCTION()
	void HandleHorizontalArrowPressed();

	UFUNCTION()
	void HandleZArrowPressed();

	//! Project the anchor and move the widget accordingly. Returns false if the anchor is gone.
	bool UpdateScreenPosition();

	//! Rebuild the arrow polylines for the current frame: the horizontal part is laid flat on the
	//! surface plane at the anchor, the vertical arrow points up, and all are projected to the screen
	//! per-vertex, so that they appear anchored in the 3D scene; their world size is normalized to
	//! keep a constant apparent size.
	void UpdateProjectedArrows(class APlayerController& PlayerController,
		const FVector& AnchorWorldPosition, const FVector2D& CenterPixel);

	//! Build the rotation arc (4 sub-polylines matching the 4 horizontal hit regions, with an arrow
	//! head at one extremity), given a function providing the on-screen position of the arc point
	//! at a given angle.
	void BuildArcPolylines(const TFunction<bool(double AngleRad, FVector2D& OutLocal)>& PointAtAngle);

	//! Build the two crossed rotation arcs of the RotateXY mode (4 sub-polylines: each arc is split
	//! at its top into two halves matching the hit regions - 0-1 for the first arc, 2-3 for the
	//! second one - with a screen-space arrow head at each lower extremity), given a function
	//! providing the on-screen position of the point of an arc at a given angle (0 is horizontal,
	//! PI/2 is the top of the arch).
	void BuildCrossedArcPolylines(
		const TFunction<bool(int32 ArcIndex, double AngleRad, FVector2D& OutLocal)>& PointAtAngle);

	//! Fallback: screen-space (flat) geometry, used when the perspective projection is degenerate.
	void BuildFlatArrows();
	void BuildScaleFrame(const TArray<FVector2D>& Corners);

	//! Move the transparent hit-test buttons over the projected arrows.
	void UpdateArrowHitRegions();

	//! Update the mouse cursor of the horizontal hit regions depending on the current mode.
	void UpdateHorizontalCursors();

	bool IsAnyHorizontalArrowHovered() const;
	bool IsZArrowHovered() const;


	UPROPERTY()
	TObjectPtr<UCanvasPanel> RootCanvas;

	//! Transparent hit-test regions: 4 for the horizontal part (one per arrow in translation mode,
	//! one per arc quarter in rotation mode), then one for the vertical arrow.
	UPROPERTY()
	TArray<TObjectPtr<UButton>> ArrowButtons;

	//! Arrow polylines to draw, in widget-local slate units (recomputed every frame); same indexing
	//! as ArrowButtons - an empty polyline means the arrow is not displayed.
	TArray<TArray<FVector2D>> ProjectedArrows;
	TArray<FVector2D> ProjectedScaleFrame;

	FAnchorProvider AnchorProvider;
	FRadiusProvider RadiusProvider;
	FHeightProvider HeightProvider;
	FFootprintProvider FootprintProvider;
	FOrientationProvider OrientationProvider;

	EITwinGizmo2DHorizontalMode HorizontalMode = EITwinGizmo2DHorizontalMode::TranslateXY;
	bool bShowZArrow = false;
	//! On-screen size multiplier (see Show): all the arrow/arc dimensions are scaled by this factor.
	float SizeFactor = 1.f;

	FLinearColor NormalColor = FLinearColor::White;
	FLinearColor HighlightColor = FLinearColor(1.0f, 0.85f, 0.0f);

	bool bExternallyHighlighted = false;
	//! True from the press on an arrow until the left mouse button is released (the cursor is usually
	//! over the moved item during the drag, not over the arrows, so the hover state is not enough).
	//! Tracked separately for the horizontal part and the vertical arrow.
	bool bPressedHighlightHorizontal = false;
	bool bPressedHighlightZ = false;
	//! Index (0-3) of the horizontal hit region pressed last (see GetPressedRotationAxis).
	int32 LastPressedHorizontalRegion = INDEX_NONE;
};
