/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinTransform2DGizmoWidget.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#include <Helpers/ITwinTransform2DGizmoWidget.h>
#include <Helpers/ITwinTransform2DGizmoUtils.h>

#include <Blueprint/WidgetBlueprintLibrary.h>
#include <Blueprint/WidgetLayoutLibrary.h>
#include <Blueprint/WidgetTree.h>
#include <Brushes/SlateNoResource.h>
#include <Components/Button.h>
#include <Components/CanvasPanel.h>
#include <Components/CanvasPanelSlot.h>
#include <Engine/World.h>
#include <Framework/Application/SlateApplication.h>
#include <GameFramework/PlayerController.h>

namespace
{
	// Arrow layout, in slate units relative to the gizmo center (compact size, see SizeFactor).
	constexpr float ArrowStart = 9.f;    // distance from the center to the arrow shaft start
	constexpr float ArrowTip = 18.f;     // distance from the center to the arrow tip (= arc radius)
	constexpr float ArrowHead = 6.f;     // size of the arrow head
	constexpr float ZArrowStart = 15.f;
	constexpr float ZArrowTip = 36.f;
	constexpr float ArrowThickness = 3.5f;
	constexpr float HitMargin = 3.f;     // extra margin around the arrows for hit-testing
	constexpr float ScaleHandleSize = 8.f;
	// Total size of the (square) gizmo widget.
	constexpr float GizmoExtent = ZArrowTip + ArrowHead + HitMargin;
	constexpr float GizmoSize = 2.f * GizmoExtent;

	// Rotation arc: incomplete circle, split in 4 sub-polylines matching the 4 horizontal hit regions.
	constexpr double ArcStartAngle = UE_DOUBLE_PI / 6.;       // 30 deg
	constexpr double ArcEndAngle = 2. * UE_DOUBLE_PI - ArcStartAngle; // 330 deg (300 deg sweep)
	constexpr int32 ArcNumParts = 4;
	constexpr int32 ArcSegmentsPerPart = 8;

	// Crossed rotation arcs (RotateXY): vertical arches over the anchor, each spanning
	// [XYArcStartAngle, PI - XYArcStartAngle] (0 is horizontal, PI/2 the top of the arch).
	constexpr double XYArcStartAngle = UE_DOUBLE_PI * 25. / 180.;
	// Tilt applied to the flat (degenerate-projection) fallback arches, so the 2 arcs stay distinct.
	constexpr double XYArcFlatTilt = UE_DOUBLE_PI * 20. / 180.;

	// Append a screen-space arrow head at the last point of the polyline, along its direction.
	void AddScreenSpaceArrowHead(TArray<FVector2D>& Polyline, float HeadSize)
	{
		if (Polyline.Num() < 2)
			return;
		const FVector2D Tip = Polyline.Last();
		const FVector2D Prev = Polyline[Polyline.Num() - 2];
		const FVector2D Dir2D = (Tip - Prev).GetSafeNormal();
		if (Dir2D.IsNearlyZero())
			return;
		const FVector2D Perp2D(-Dir2D.Y, Dir2D.X);
		const FVector2D Wing1 = Tip - Dir2D * HeadSize + Perp2D * HeadSize;
		const FVector2D Wing2 = Tip - Dir2D * HeadSize - Perp2D * HeadSize;
		Polyline.Append({ Wing1, Tip, Wing2 });
	}

	TWeakObjectPtr<UITwinTransform2DGizmoWidget> GSharedTransform2DGizmo;
}

/*static*/
UITwinTransform2DGizmoWidget* UITwinTransform2DGizmoWidget::Get(UWorld* World)
{
	if (!World)
		return nullptr;
	if (GSharedTransform2DGizmo.IsValid() && GSharedTransform2DGizmo->GetWorld() == World)
	{
		return GSharedTransform2DGizmo.Get();
	}
	UITwinTransform2DGizmoWidget* Gizmo = CreateWidget<UITwinTransform2DGizmoWidget>(
		World, UITwinTransform2DGizmoWidget::StaticClass());
	if (!ensure(Gizmo))
		return nullptr;
	// Above the master spline 2D widget (Z-order 10, see AITwinSplineHelper).
	Gizmo->AddToViewport(11);
	Gizmo->SetAlignmentInViewport(FVector2D(0.5, 0.5));
	Gizmo->SetDesiredSizeInViewport(FVector2D(GizmoSize, GizmoSize));
	Gizmo->SetVisibility(ESlateVisibility::Collapsed);
	GSharedTransform2DGizmo = Gizmo;
	return Gizmo;
}

bool UITwinTransform2DGizmoWidget::Initialize()
{
	if (!Super::Initialize())
		return false;
	if (IsDesignTime() || !WidgetTree || WidgetTree->RootWidget)
		return true;

	// Build the widget hierarchy in C++ (this widget has no Blueprint): a canvas (not hit-testable
	// itself, so the center area lets clicks go through) with one transparent, hit-testable button
	// over each arrow (or arc quarter).
	RootCanvas = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("RootCanvas"));
	WidgetTree->RootWidget = RootCanvas;
	RootCanvas->SetVisibility(ESlateVisibility::SelfHitTestInvisible);

	FButtonStyle TransparentStyle;
	TransparentStyle.Normal = FSlateNoResource();
	TransparentStyle.Hovered = FSlateNoResource();
	TransparentStyle.Pressed = FSlateNoResource();
	TransparentStyle.NormalPadding = FMargin(0.f);
	TransparentStyle.PressedPadding = FMargin(0.f);

	// 4 regions for the horizontal part, 1 for the vertical arrow. The regions are re-laid every
	// frame over the projected arrows anyway (see UpdateArrowHitRegions), so only the count and order
	// matter here.
	constexpr int32 NumButtons = 5;
	for (int32 ButtonIndex = 0; ButtonIndex < NumButtons; ++ButtonIndex)
	{
		UButton* ArrowButton = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass());
		ArrowButton->SetStyle(TransparentStyle);
		const bool bIsZArrow = (ButtonIndex == NumButtons - 1);
		ArrowButton->SetCursor(bIsZArrow ? EMouseCursor::ResizeUpDown : EMouseCursor::CardinalCross);
		if (bIsZArrow)
		{
			ArrowButton->OnPressed.AddDynamic(this, &UITwinTransform2DGizmoWidget::HandleZArrowPressed);
		}
		else
		{
			ArrowButton->OnPressed.AddDynamic(this, &UITwinTransform2DGizmoWidget::HandleHorizontalArrowPressed);
		}
		UCanvasPanelSlot* ButtonSlot = RootCanvas->AddChildToCanvas(ArrowButton);
		if (ensure(ButtonSlot))
		{
			ButtonSlot->SetPosition(FVector2D(GizmoExtent, GizmoExtent));
			ButtonSlot->SetSize(FVector2D(1., 1.));
		}
		ArrowButtons.Add(ArrowButton);
	}
	return true;
}

void UITwinTransform2DGizmoWidget::UpdateHorizontalCursors()
{
	const EMouseCursor::Type HorizontalCursor =
		(HorizontalMode == EITwinGizmo2DHorizontalMode::RotateZ
			|| HorizontalMode == EITwinGizmo2DHorizontalMode::RotateXY)
		? EMouseCursor::GrabHand
		: (HorizontalMode == EITwinGizmo2DHorizontalMode::ScaleXY
			? EMouseCursor::ResizeSouthEast : EMouseCursor::CardinalCross);
	for (int32 ArrowIndex = 0; ArrowIndex < 4 && ArrowIndex < ArrowButtons.Num(); ++ArrowIndex)
	{
		if (ArrowButtons[ArrowIndex])
		{
			ArrowButtons[ArrowIndex]->SetCursor(HorizontalCursor);
		}
	}
}

void UITwinTransform2DGizmoWidget::Show(FAnchorProvider InAnchorProvider,
	EITwinGizmo2DHorizontalMode InHorizontalMode /*= EITwinGizmo2DHorizontalMode::TranslateXY*/,
	bool bInShowZArrow /*= false*/,
	float InSizeFactor /*= 1.f*/,
	FRadiusProvider InRadiusProvider /*= {}*/,
	FHeightProvider InHeightProvider /*= {}*/,
	FFootprintProvider InFootprintProvider /*= {}*/,
	FOrientationProvider InOrientationProvider /*= {}*/)
{
	AnchorProvider = MoveTemp(InAnchorProvider);
	RadiusProvider = MoveTemp(InRadiusProvider);
	HeightProvider = MoveTemp(InHeightProvider);
	FootprintProvider = MoveTemp(InFootprintProvider);
	OrientationProvider = MoveTemp(InOrientationProvider);
	HorizontalMode = InHorizontalMode;
	bShowZArrow = bInShowZArrow;
	SizeFactor = FMath::Max(InSizeFactor, 0.25f);
	SetDesiredSizeInViewport(FVector2D(GizmoSize * SizeFactor, GizmoSize * SizeFactor));
	UpdateHorizontalCursors();
	// Update the position immediately, to avoid a 1-frame glitch at the previous location.
	if (!UpdateScreenPosition())
	{
		Hide();
		return;
	}
	SetVisibility(ESlateVisibility::SelfHitTestInvisible);
}

void UITwinTransform2DGizmoWidget::Hide()
{
	AnchorProvider = nullptr;
	RadiusProvider = nullptr;
	HeightProvider = nullptr;
	FootprintProvider = nullptr;
	OrientationProvider = nullptr;
	bExternallyHighlighted = false;
	bPressedHighlightHorizontal = false;
	bPressedHighlightZ = false;
	LastPressedHorizontalRegion = INDEX_NONE;
	SetVisibility(ESlateVisibility::Collapsed);
}

bool UITwinTransform2DGizmoWidget::IsShown() const
{
	return GetVisibility() != ESlateVisibility::Collapsed;
}

void UITwinTransform2DGizmoWidget::SetExternallyHighlighted(bool bHighlighted)
{
	bExternallyHighlighted = bHighlighted;
}

void UITwinTransform2DGizmoWidget::SetColors(const FLinearColor& InNormalColor, const FLinearColor& InHighlightColor)
{
	NormalColor = InNormalColor;
	HighlightColor = InHighlightColor;
}

void UITwinTransform2DGizmoWidget::HandleHorizontalArrowPressed()
{
	// Remember which region was pressed (the pressed button is the hovered one: overlapping
	// regions - the crossed arcs cross at their top - are disambiguated by Slate, which routes
	// both hover and press to the topmost widget).
	LastPressedHorizontalRegion = INDEX_NONE;
	for (int32 ArrowIndex = 0; ArrowIndex < 4 && ArrowIndex < ArrowButtons.Num(); ++ArrowIndex)
	{
		if (ArrowButtons[ArrowIndex] && ArrowButtons[ArrowIndex]->IsHovered())
		{
			LastPressedHorizontalRegion = ArrowIndex;
			break;
		}
	}
	// Keep the arrows highlighted until the mouse button is released (see NativeTick).
	bPressedHighlightHorizontal = true;
	OnGizmoPressed.Broadcast(false /*bHeightDrag*/);
}

void UITwinTransform2DGizmoWidget::HandleZArrowPressed()
{
	bPressedHighlightZ = true;
	OnGizmoPressed.Broadcast(true /*bHeightDrag*/);
}

bool UITwinTransform2DGizmoWidget::IsAnyHorizontalArrowHovered() const
{
	for (int32 ArrowIndex = 0; ArrowIndex < 4 && ArrowIndex < ArrowButtons.Num(); ++ArrowIndex)
	{
		if (ArrowButtons[ArrowIndex] && ArrowButtons[ArrowIndex]->IsHovered())
			return true;
	}
	return false;
}

bool UITwinTransform2DGizmoWidget::IsZArrowHovered() const
{
	return ArrowButtons.Num() > 4 && ArrowButtons[4] && ArrowButtons[4]->IsHovered();
}

EAxis::Type UITwinTransform2DGizmoWidget::GetPressedRotationAxis() const
{
	if (HorizontalMode != EITwinGizmo2DHorizontalMode::RotateXY
		|| LastPressedHorizontalRegion < 0 || LastPressedHorizontalRegion > 3)
	{
		return EAxis::None;
	}
	// Regions 0-1: arc lying in the YZ plane of the gizmo axes (rotation around their X axis);
	// regions 2-3: arc in their XZ plane (rotation around their Y axis). The gizmo axes are the
	// cut-out plane's local axes, see FOrientationProvider and BuildCrossedArcPolylines.
	return (LastPressedHorizontalRegion < 2) ? EAxis::X : EAxis::Y;
}

bool UITwinTransform2DGizmoWidget::UpdateScreenPosition()
{
	if (!AnchorProvider)
		return false;
	FVector WorldPosition = FVector::ZeroVector;
	if (!AnchorProvider(WorldPosition))
		return false;
	APlayerController* PlayerController = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	FVector2D ScreenPosition = FVector2D::ZeroVector;
	if (PlayerController && PlayerController->ProjectWorldLocationToScreen(
			WorldPosition, ScreenPosition, true /*bPlayerViewportRelative*/))
	{
		SetPositionInViewport(ScreenPosition, true /*bRemoveDPIScale*/);
		UpdateProjectedArrows(*PlayerController, WorldPosition, ScreenPosition);
	}
	else
	{
		// Anchor behind the camera: move the gizmo out of sight (but keep it shown, as the anchor
		// is still valid and may come back into view).
		SetPositionInViewport(FVector2D(-10000., -10000.), true);
	}
	return true;
}

void UITwinTransform2DGizmoWidget::BuildArcPolylines(
	const TFunction<bool(double AngleRad, FVector2D& OutLocal)>& PointAtAngle)
{
	constexpr double PartSweep = (ArcEndAngle - ArcStartAngle) / ArcNumParts;
	bool bAllProjected = true;
	TArray<TArray<FVector2D>> ArcParts;
	ArcParts.Reserve(ArcNumParts);
	for (int32 PartIndex = 0; PartIndex < ArcNumParts && bAllProjected; ++PartIndex)
	{
		TArray<FVector2D> Polyline;
		Polyline.Reserve(ArcSegmentsPerPart + 1);
		for (int32 PointIndex = 0; PointIndex <= ArcSegmentsPerPart; ++PointIndex)
		{
			const double Angle = ArcStartAngle
				+ PartSweep * (PartIndex + static_cast<double>(PointIndex) / ArcSegmentsPerPart);
			FVector2D PointLocal;
			if (!PointAtAngle(Angle, PointLocal))
			{
				bAllProjected = false;
				break;
			}
			Polyline.Add(PointLocal);
		}
		if (bAllProjected)
		{
			ArcParts.Add(MoveTemp(Polyline));
		}
	}
	if (!bAllProjected || ArcParts.Num() != ArcNumParts)
	{
		// Degenerate projection: no horizontal part this frame.
		for (int32 PartIndex = 0; PartIndex < ArcNumParts; ++PartIndex)
		{
			ProjectedArrows.AddDefaulted();
		}
		return;
	}
	// Add an arrow head at one extremity of the arc (in screen space, pointing along the arc).
	AddScreenSpaceArrowHead(ArcParts[ArcNumParts - 1], ArrowHead * SizeFactor);
	for (TArray<FVector2D>& Part : ArcParts)
	{
		ProjectedArrows.Add(MoveTemp(Part));
	}
}

void UITwinTransform2DGizmoWidget::BuildCrossedArcPolylines(
	const TFunction<bool(int32 ArcIndex, double AngleRad, FVector2D& OutLocal)>& PointAtAngle)
{
	// Two crossed arc arrows, each split at its top into two halves matching the hit regions (same
	// indexing as ArrowButtons: 0-1 for the first arc, 2-3 for the second one). Each half starts at
	// the top of the arch, so that the arrow head appended at its last point sits at the lower
	// extremity of the arc (one head at each end of each arc arrow).
	constexpr double HalfSweep = UE_DOUBLE_PI / 2. - XYArcStartAngle;
	constexpr int32 NumParts = 4;
	bool bAllProjected = true;
	TArray<TArray<FVector2D>> ArcParts;
	ArcParts.Reserve(NumParts);
	for (int32 PartIndex = 0; PartIndex < NumParts && bAllProjected; ++PartIndex)
	{
		const int32 ArcIndex = PartIndex / 2;
		const double SweepSign = (PartIndex % 2 == 0) ? -1. : 1.;
		TArray<FVector2D> Polyline;
		Polyline.Reserve(ArcSegmentsPerPart + 1);
		for (int32 PointIndex = 0; PointIndex <= ArcSegmentsPerPart; ++PointIndex)
		{
			const double Angle = UE_DOUBLE_PI / 2.
				+ SweepSign * HalfSweep * PointIndex / ArcSegmentsPerPart;
			FVector2D PointLocal;
			if (!PointAtAngle(ArcIndex, Angle, PointLocal))
			{
				bAllProjected = false;
				break;
			}
			Polyline.Add(PointLocal);
		}
		if (bAllProjected)
		{
			AddScreenSpaceArrowHead(Polyline, ArrowHead * SizeFactor);
			ArcParts.Add(MoveTemp(Polyline));
		}
	}
	if (!bAllProjected || ArcParts.Num() != NumParts)
	{
		// Degenerate projection: no crossed arcs this frame.
		for (int32 PartIndex = 0; PartIndex < NumParts; ++PartIndex)
		{
			ProjectedArrows.AddDefaulted();
		}
		return;
	}
	for (TArray<FVector2D>& Part : ArcParts)
	{
		ProjectedArrows.Add(MoveTemp(Part));
	}
}

void UITwinTransform2DGizmoWidget::BuildScaleFrame(const TArray<FVector2D>& Corners)
{
	if (Corners.Num() != 4)
		return;
	ProjectedScaleFrame = Corners;
	ProjectedScaleFrame.Add(Corners[0]);
	for (int32 Index = 0; Index < 4; ++Index)
	{
		ProjectedArrows.Add(ITwin::Transform2DGizmo::GetScaleCornerLine(
			Corners[Index], Corners[(Index + 3) % 4], Corners[(Index + 1) % 4],
			ScaleHandleSize * SizeFactor));
	}
}

void UITwinTransform2DGizmoWidget::BuildFlatArrows()
{
	const float ScaledStart = ArrowStart * SizeFactor;
	const float ScaledTip = ArrowTip * SizeFactor;
	const float ScaledHead = ArrowHead * SizeFactor;
	const FVector2D Center(GizmoExtent * SizeFactor, GizmoExtent * SizeFactor);
	if (HorizontalMode == EITwinGizmo2DHorizontalMode::TranslateXY)
	{
		static const FVector2D Directions[4] = {
			FVector2D(1., 0.), FVector2D(-1., 0.), FVector2D(0., 1.), FVector2D(0., -1.) };
		for (const FVector2D& Dir : Directions)
		{
			const FVector2D Perp(-Dir.Y, Dir.X);
			const FVector2D Tip = Center + Dir * ScaledTip;
			ProjectedArrows.Add({
				Center + Dir * ScaledStart,                       // shaft start
				Tip,                                              // tip
				Tip - Dir * ScaledHead + Perp * ScaledHead,       // head side 1
				Tip,                                              // back to tip
				Tip - Dir * ScaledHead - Perp * ScaledHead        // head side 2
			});
		}
	}
	else if (HorizontalMode == EITwinGizmo2DHorizontalMode::RotateZ)
	{
		// Flat (screen-space) circle.
		BuildArcPolylines([&Center, ScaledTip](double AngleRad, FVector2D& OutLocal) -> bool
		{
			OutLocal = Center + FVector2D(FMath::Cos(AngleRad), FMath::Sin(AngleRad)) * ScaledTip;
			return true;
		});
	}
	else if (HorizontalMode == EITwinGizmo2DHorizontalMode::RotateXY)
	{
		// Flat (screen-space) crossed arc arrows, tilted in opposite directions so both stay
		// distinct in this degenerate fallback.
		BuildCrossedArcPolylines(
			[&Center, ScaledTip](int32 ArcIndex, double AngleRad, FVector2D& OutLocal) -> bool
		{
			const double Angle = AngleRad + (ArcIndex == 0 ? -XYArcFlatTilt : XYArcFlatTilt);
			// NB: the screen Y axis points down, hence the -sin for an upward arch.
			OutLocal = Center + FVector2D(FMath::Cos(Angle), -FMath::Sin(Angle)) * ScaledTip;
			return true;
		});
	}
	else if (HorizontalMode == EITwinGizmo2DHorizontalMode::ScaleXY)
	{
		BuildScaleFrame({
			Center + FVector2D(-ScaledTip, -ScaledTip),
			Center + FVector2D(ScaledTip, -ScaledTip),
			Center + FVector2D(ScaledTip, ScaledTip),
			Center + FVector2D(-ScaledTip, ScaledTip) });
	}
	else
	{
		for (int32 PartIndex = 0; PartIndex < 4; ++PartIndex)
		{
			ProjectedArrows.AddDefaulted();
		}
	}
	// Vertical arrow: in this degenerate fallback, draw it pointing up on screen.
	if (bShowZArrow)
	{
		const FVector2D Dir(0., -1.);
		const FVector2D Perp(1., 0.);
		const FVector2D Tip = Center + Dir * (ZArrowTip * SizeFactor);
		ProjectedArrows.Add({
			Center + Dir * (ZArrowStart * SizeFactor),
			Tip,
			Tip - Dir * ScaledHead + Perp * ScaledHead,
			Tip,
			Tip - Dir * ScaledHead - Perp * ScaledHead
		});
	}
	else
	{
		ProjectedArrows.AddDefaulted();
	}
}

void UITwinTransform2DGizmoWidget::UpdateProjectedArrows(APlayerController& PlayerController,
	const FVector& AnchorWorldPosition, const FVector2D& CenterPixel)
{
	ProjectedArrows.Reset();
	ProjectedScaleFrame.Reset();

	const float ViewportScale = FMath::Max(UWidgetLayoutLibrary::GetViewportScale(this), UE_SMALL_NUMBER);
	const FVector2D LocalCenter(GizmoExtent * SizeFactor, GizmoExtent * SizeFactor);

	// Measure how many pixels one meter covers on screen along the world axes, in order to keep a
	// constant apparent size while preserving the perspective foreshortening.
	constexpr double ProbeDist = 100.; // 1 meter
	FVector2D ProbeX = FVector2D::ZeroVector, ProbeY = FVector2D::ZeroVector, ProbeZ = FVector2D::ZeroVector;
	const bool bProbesProjected =
		PlayerController.ProjectWorldLocationToScreen(
			AnchorWorldPosition + FVector(ProbeDist, 0., 0.), ProbeX, true)
		&& PlayerController.ProjectWorldLocationToScreen(
			AnchorWorldPosition + FVector(0., ProbeDist, 0.), ProbeY, true)
		&& PlayerController.ProjectWorldLocationToScreen(
			AnchorWorldPosition + FVector(0., 0., ProbeDist), ProbeZ, true);
	const double PixelsPerProbe = bProbesProjected
		? FMath::Max3(
			FVector2D::Distance(ProbeX, CenterPixel),
			FVector2D::Distance(ProbeY, CenterPixel),
			FVector2D::Distance(ProbeZ, CenterPixel))
		: 0.;
	if (PixelsPerProbe < UE_KINDA_SMALL_NUMBER)
	{
		// Degenerate projection: fall back to flat (screen-space) geometry.
		BuildFlatArrows();
		UpdateArrowHitRegions();
		return;
	}
	// World length of the longest arm, so that it covers ArrowTip (scaled) slate units on screen.
	const double ArmWorld = ProbeDist * (ArrowTip * SizeFactor * ViewportScale) / PixelsPerProbe;
	const double RadiusWorld = RadiusProvider ? RadiusProvider() : 0.;
	const double ArcRadiusWorld = FMath::IsFinite(RadiusWorld) && RadiusWorld > UE_KINDA_SMALL_NUMBER
		? RadiusWorld : ArmWorld;

	auto const ProjectToLocal = [&](const FVector& Point3D, FVector2D& OutLocal) -> bool
	{
		FVector2D PointPixel;
		if (!PlayerController.ProjectWorldLocationToScreen(Point3D, PointPixel, true))
			return false;
		OutLocal = LocalCenter + (PointPixel - CenterPixel) / ViewportScale;
		return true;
	};

	// Orientation of the gizmo axes: world-aligned by default; the cut-out plane supplies its own
	// orientation, so the crossed rotation arcs and the vertical arrow follow its local axes and
	// match the plane-local drags.
	FQuat AxesRotation = OrientationProvider ? OrientationProvider() : FQuat::Identity;
	if (AxesRotation.ContainsNaN())
		AxesRotation = FQuat::Identity;
	else
		AxesRotation.Normalize();

	const double StartRatio = ArrowStart / ArrowTip;
	const double HeadRatio = ArrowHead / ArrowTip;

	bool bAllProjected = true;
	if (HorizontalMode == EITwinGizmo2DHorizontalMode::TranslateXY)
	{
		// The translation arrows lie on the horizontal plane at the anchor position (axes +X, -X,
		// +Y, -Y, matching the order of ArrowButtons).
		static const FVector Dirs[4] = {
			FVector(1., 0., 0.), FVector(-1., 0., 0.), FVector(0., 1., 0.), FVector(0., -1., 0.) };
		static const FVector Perps[4] = {
			FVector(0., 1., 0.), FVector(0., -1., 0.), FVector(-1., 0., 0.), FVector(1., 0., 0.) };
		for (int32 ArrowIndex = 0; ArrowIndex < 4 && bAllProjected; ++ArrowIndex)
		{
			const FVector Tip3D = AnchorWorldPosition + Dirs[ArrowIndex] * ArmWorld;
			const FVector HeadBase3D = Tip3D - Dirs[ArrowIndex] * (ArmWorld * HeadRatio);
			const FVector Points3D[5] = {
				AnchorWorldPosition + Dirs[ArrowIndex] * (ArmWorld * StartRatio),  // shaft start
				Tip3D,                                                             // tip
				HeadBase3D + Perps[ArrowIndex] * (ArmWorld * HeadRatio),           // head side 1
				Tip3D,                                                             // back to tip
				HeadBase3D - Perps[ArrowIndex] * (ArmWorld * HeadRatio)            // head side 2
			};
			TArray<FVector2D> Polyline;
			Polyline.Reserve(5);
			for (const FVector& Point3D : Points3D)
			{
				FVector2D PointLocal;
				if (!ProjectToLocal(Point3D, PointLocal))
				{
					bAllProjected = false;
					break;
				}
				Polyline.Add(PointLocal);
			}
			if (bAllProjected)
			{
				ProjectedArrows.Add(MoveTemp(Polyline));
			}
		}
	}
	else if (HorizontalMode == EITwinGizmo2DHorizontalMode::RotateZ)
	{
		// The rotation arc lies on the horizontal plane at the anchor position.
		BuildArcPolylines([&](double AngleRad, FVector2D& OutLocal) -> bool
		{
			return ProjectToLocal(
				AnchorWorldPosition
					+ FVector(FMath::Cos(AngleRad) * ArcRadiusWorld, FMath::Sin(AngleRad) * ArcRadiusWorld, 0.),
				OutLocal);
		});
		// NB: BuildArcPolylines adds 4 (possibly empty) polylines in all cases.
	}
	else if (HorizontalMode == EITwinGizmo2DHorizontalMode::RotateXY)
	{
		// Two crossed arc arrows arching over the anchor along the gizmo axes (the cut-out plane's
		// local axes): the arc lying in the YZ plane of those axes rotates the selection around
		// their X axis (hit regions 0-1), the arc in their XZ plane around their Y axis (hit
		// regions 2-3). The arcs keep a constant apparent size: the bounds-based radius provider is
		// not used here (the cut-out plane bounds are meaningless for the gizmo size).
		BuildCrossedArcPolylines([&](int32 ArcIndex, double AngleRad, FVector2D& OutLocal) -> bool
		{
			return ProjectToLocal(ITwin::Transform2DGizmo::GetCrossedArcPoint(
				ArcIndex, AngleRad, AnchorWorldPosition, ArmWorld, AxesRotation), OutLocal);
		});
		// NB: BuildCrossedArcPolylines adds 4 (possibly empty) polylines in all cases.
	}
	else if (HorizontalMode == EITwinGizmo2DHorizontalMode::ScaleXY)
	{
		TArray<FVector> WorldCorners;
		TArray<FVector2D> Corners;
		if (FootprintProvider && FootprintProvider(WorldCorners) && WorldCorners.Num() == 4)
		{
			for (const FVector& Corner : WorldCorners)
			{
				FVector2D Local;
				if (!ProjectToLocal(Corner, Local))
				{
					Corners.Reset();
					break;
				}
				Corners.Add(Local);
			}
		}
		if (Corners.Num() == 4)
			BuildScaleFrame(Corners);
		else
		{
			ProjectedArrows.Reset();
			BuildFlatArrows();
			UpdateArrowHitRegions();
			return;
		}
	}
	else
	{
		for (int32 PartIndex = 0; PartIndex < 4; ++PartIndex)
		{
			ProjectedArrows.AddDefaulted();
		}
	}
	// Vertical (up) arrow: project the shaft in 3D along the gizmo Z axis (world up by default, the
	// cut-out plane's normal when an orientation provider is set), but build the arrow head in
	// screen space (a 3D head on that axis has no privileged plane facing the camera).
	if (bAllProjected)
	{
		if (!bShowZArrow)
		{
			ProjectedArrows.AddDefaulted();
		}
		else
		{
			const FVector UpAxis = AxesRotation.GetAxisZ();
			const TOptional<double> HeightOffset = HeightProvider ? HeightProvider() : TOptional<double>();
			const bool bHasHeightOffset = HeightOffset.IsSet() && FMath::IsFinite(HeightOffset.GetValue());
			const double ZStart = bHasHeightOffset
				? HeightOffset.GetValue() + ArmWorld * HitMargin / ArrowTip
				: ArmWorld * ZArrowStart / ArrowTip;
			const double ZTip = ZStart + ArmWorld * (ZArrowTip - ZArrowStart) / ArrowTip;
			FVector2D StartLocal, TipLocal;
			if (ProjectToLocal(AnchorWorldPosition + UpAxis * ZStart, StartLocal)
				&& ProjectToLocal(AnchorWorldPosition + UpAxis * ZTip, TipLocal)
				&& !(TipLocal - StartLocal).IsNearlyZero())
			{
				const float ScaledHead = ArrowHead * SizeFactor;
				const FVector2D Dir2D = (TipLocal - StartLocal).GetSafeNormal();
				const FVector2D Perp2D(-Dir2D.Y, Dir2D.X);
				ProjectedArrows.Add({
					StartLocal,
					TipLocal,
					TipLocal - Dir2D * ScaledHead + Perp2D * ScaledHead,
					TipLocal,
					TipLocal - Dir2D * ScaledHead - Perp2D * ScaledHead
				});
			}
			else
			{
				// Looking straight along the arrow axis: the arrow degenerates to a point, don't
				// show it.
				ProjectedArrows.AddDefaulted();
			}
		}
	}
	if (!bAllProjected)
	{
		ProjectedArrows.Reset();
		ProjectedScaleFrame.Reset();
		BuildFlatArrows();
	}
	UpdateArrowHitRegions();
}

void UITwinTransform2DGizmoWidget::UpdateArrowHitRegions()
{
	const double BaseExtent = GizmoExtent * SizeFactor;
	double RequiredExtent = BaseExtent;
	for (const TArray<FVector2D>& Arrow : ProjectedArrows)
	{
		for (const FVector2D& Point : Arrow)
		{
			RequiredExtent = FMath::Max(RequiredExtent, FMath::Max(
				FMath::Abs(Point.X - BaseExtent), FMath::Abs(Point.Y - BaseExtent)) + HitMargin);
		}
	}
	const FVector2D CenterOffset(RequiredExtent - BaseExtent, RequiredExtent - BaseExtent);
	for (TArray<FVector2D>& Arrow : ProjectedArrows)
	{
		for (FVector2D& Point : Arrow)
			Point += CenterOffset;
	}
	for (FVector2D& Point : ProjectedScaleFrame)
		Point += CenterOffset;
	SetDesiredSizeInViewport(FVector2D(2. * RequiredExtent, 2. * RequiredExtent));
	const int32 NumRegions = FMath::Min(ArrowButtons.Num(), ProjectedArrows.Num());
	for (int32 ArrowIndex = 0; ArrowIndex < NumRegions; ++ArrowIndex)
	{
		UButton* ArrowButton = ArrowButtons[ArrowIndex];
		UCanvasPanelSlot* ButtonSlot = ArrowButton ? Cast<UCanvasPanelSlot>(ArrowButton->Slot) : nullptr;
		if (!ButtonSlot)
			continue;
		// Hidden arrows have an empty polyline: collapse their hit region.
		if (ProjectedArrows[ArrowIndex].IsEmpty())
		{
			ArrowButton->SetVisibility(ESlateVisibility::Collapsed);
			continue;
		}
		ArrowButton->SetVisibility(ESlateVisibility::Visible);
		FBox2D Bounds(ForceInit);
		for (const FVector2D& Point : ProjectedArrows[ArrowIndex])
		{
			Bounds += Point;
		}
		ButtonSlot->SetPosition(Bounds.Min - FVector2D(HitMargin, HitMargin));
		ButtonSlot->SetSize(Bounds.GetSize() + 2. * FVector2D(HitMargin, HitMargin));
		if (HorizontalMode == EITwinGizmo2DHorizontalMode::ScaleXY
			&& ArrowIndex < 4 && ProjectedScaleFrame.Num() == 5)
		{
			const FVector2D FrameCenter = (ProjectedScaleFrame[0] + ProjectedScaleFrame[1]
				+ ProjectedScaleFrame[2] + ProjectedScaleFrame[3]) * 0.25;
			const FVector2D Direction = ProjectedScaleFrame[ArrowIndex] - FrameCenter;
			ArrowButton->SetCursor(Direction.X * Direction.Y >= 0.
				? EMouseCursor::ResizeSouthEast : EMouseCursor::ResizeSouthWest);
		}
	}
}

void UITwinTransform2DGizmoWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);

	if (!IsShown())
		return;
	if ((bPressedHighlightHorizontal || bPressedHighlightZ) && FSlateApplication::IsInitialized()
		&& !FSlateApplication::Get().GetPressedMouseButtons().Contains(EKeys::LeftMouseButton))
	{
		bPressedHighlightHorizontal = false;
		bPressedHighlightZ = false;
	}
	if (!UpdateScreenPosition())
	{
		// The anchored item no longer exists.
		Hide();
	}
}

int32 UITwinTransform2DGizmoWidget::NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
	const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId,
	const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	FPaintContext Context = FPaintContext(AllottedGeometry, MyCullingRect, OutDrawElements, LayerId,
		InWidgetStyle, bParentEnabled);

	// Draw the arrows, as projected around the anchor (see UpdateProjectedArrows). The horizontal
	// part and the vertical arrow are highlighted independently (and in RotateXY mode, each of the
	// two crossed arcs highlights independently too).
	const FLinearColor HorizontalColor =
		(bExternallyHighlighted || bPressedHighlightHorizontal || IsAnyHorizontalArrowHovered())
		? HighlightColor : NormalColor;
	const FLinearColor ZColor = (bExternallyHighlighted || bPressedHighlightZ || IsZArrowHovered())
		? HighlightColor : NormalColor;
	auto const ColorForArrow = [this, &HorizontalColor, &ZColor](int32 ArrowIndex) -> FLinearColor
	{
		if (ArrowIndex >= 4)
			return ZColor;
		if (HorizontalMode != EITwinGizmo2DHorizontalMode::RotateXY)
			return HorizontalColor;
		// Highlight the grabbed/hovered arc only (regions 0-1: first arc, 2-3: second arc).
		const int32 PairStart = (ArrowIndex / 2) * 2;
		const auto IsRegionHovered = [this](int32 RegionIndex)
		{
			return RegionIndex < ArrowButtons.Num() && ArrowButtons[RegionIndex]
				&& ArrowButtons[RegionIndex]->IsHovered();
		};
		const bool bPairPressed = bPressedHighlightHorizontal
			&& LastPressedHorizontalRegion >= PairStart && LastPressedHorizontalRegion < PairStart + 2;
		return (bExternallyHighlighted || bPairPressed
				|| IsRegionHovered(PairStart) || IsRegionHovered(PairStart + 1))
			? HighlightColor : NormalColor;
	};
	if (!ProjectedScaleFrame.IsEmpty())
		UWidgetBlueprintLibrary::DrawLines(Context, ProjectedScaleFrame, HorizontalColor,
			true /*bAntiAlias*/, ArrowThickness);
	for (int32 ArrowIndex = 0; ArrowIndex < ProjectedArrows.Num(); ++ArrowIndex)
	{
		if (ProjectedArrows[ArrowIndex].IsEmpty())
			continue;
		UWidgetBlueprintLibrary::DrawLines(Context, ProjectedArrows[ArrowIndex],
			ColorForArrow(ArrowIndex),
			true /*bAntiAlias*/, ArrowThickness);
	}
	const int32 NewLayerId = FMath::Max(LayerId, Context.MaxLayer);
	return Super::NativePaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, NewLayerId,
		InWidgetStyle, bParentEnabled);
}
