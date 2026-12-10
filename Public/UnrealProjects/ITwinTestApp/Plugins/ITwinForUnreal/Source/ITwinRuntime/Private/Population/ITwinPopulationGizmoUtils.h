/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinPopulationGizmoUtils.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#pragma once

#include <CoreMinimal.h>

namespace ITwin::PopulationGizmo
{
	TOptional<double> GetBoundsGizmoTopOffset(const FBox& Bounds, const FTransform& Transform, const FVector& Anchor);
	double GetBoundsGizmoRadius(const FBox& Bounds, const FTransform& Transform, const FVector& Anchor);
	double GetPlacementRotationDelta(const FVector2D& CursorDelta);
}