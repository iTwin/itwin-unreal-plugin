/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinTransform2DGizmoUtils.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#pragma once

#include <CoreMinimal.h>

namespace ITwin::Transform2DGizmo
{
	inline TArray<FVector2D> GetScaleCornerLine(const FVector2D& Corner,
		const FVector2D& Previous, const FVector2D& Next, double HandleSize)
	{
		const auto PointOnSide = [&Corner, HandleSize](const FVector2D& Neighbor)
		{
			const FVector2D Side = Neighbor - Corner;
			const double Length = Side.Size();
			return Length > UE_SMALL_NUMBER
				? Corner + Side * FMath::Min(0.5, HandleSize / Length) : Corner;
		};
		return { PointOnSide(Previous), PointOnSide(Next) };
	}

	// Enclose all transformed box corners in a world-horizontal rectangle aligned with the yaw.
	inline bool GetBoundsFootprint(const FBox& Bounds, const FTransform& Transform,
		const FVector& Anchor, TArray<FVector>& OutCorners)
	{
		OutCorners.Reset();
		if (!Bounds.IsValid || Transform.ContainsNaN() || Anchor.ContainsNaN())
			return false;

		const FQuat Yaw(FVector::ZAxisVector, FMath::DegreesToRadians(Transform.Rotator().Yaw));
		FBox2D Footprint(ForceInit);
		for (int32 Index = 0; Index < 8; ++Index)
		{
			const FVector Corner(
				(Index & 1) ? Bounds.Max.X : Bounds.Min.X,
				(Index & 2) ? Bounds.Max.Y : Bounds.Min.Y,
				(Index & 4) ? Bounds.Max.Z : Bounds.Min.Z);
			const FVector Local = Yaw.UnrotateVector(Transform.TransformPosition(Corner) - Anchor);
			if (Local.ContainsNaN())
				return false;
			Footprint += FVector2D(Local.X, Local.Y);
		}
		const FVector2D Corners[] = {
			Footprint.Min, FVector2D(Footprint.Max.X, Footprint.Min.Y),
			Footprint.Max, FVector2D(Footprint.Min.X, Footprint.Max.Y) };
		for (const FVector2D& Corner : Corners)
			OutCorners.Add(Anchor + Yaw.RotateVector(FVector(Corner.X, Corner.Y, 0.)));
		return true;
	}

	// Point of one of the two crossed rotation arc arrows of the 2D gizmo (RotateXY mode), given
	// the orientation of the gizmo axes (identity: world axes; the cut-out plane passes its own
	// orientation so the arcs follow its local axes): arc 0 lies in the YZ plane of those axes
	// (rotation around their X axis), arc 1 in their XZ plane (rotation around their Y axis). The
	// angle is 0 on the axes' XY plane and PI/2 at the top of the arch, where both arcs cross
	// (along the axes' Z direction - the plane normal for the cut-out plane).
	inline FVector GetCrossedArcPoint(int32 ArcIndex, double AngleRad,
		const FVector& Anchor, double Radius, const FQuat& AxesRotation = FQuat::Identity)
	{
		const double Cos = FMath::Cos(AngleRad) * Radius;
		const double Sin = FMath::Sin(AngleRad) * Radius;
		return Anchor + AxesRotation.RotateVector(
			(ArcIndex == 0) ? FVector(0., Cos, Sin) : FVector(Cos, 0., Sin));
	}

	// Project cursor motion onto the original pivot-to-handle direction, preserving scale signs
	// and proportions. The factor cannot cross zero and invert the item.
	inline TOptional<double> GetUniformScaleFactor(const FVector2D& StartOffset,
		const FVector2D& CursorDelta)
	{
		const double LengthSquared = StartOffset.SizeSquared();
		if (!FMath::IsFinite(LengthSquared) || LengthSquared < 1.
			|| CursorDelta.ContainsNaN())
			return {};
		const double Factor = 1. + FVector2D::DotProduct(CursorDelta, StartOffset) / LengthSquared;
		if (!FMath::IsFinite(Factor))
			return {};
		return FMath::Max(0.01, Factor);
	}
}
