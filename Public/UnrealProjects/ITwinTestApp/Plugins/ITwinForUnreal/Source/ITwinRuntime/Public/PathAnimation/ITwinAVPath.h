/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinAVPath.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#pragma once

#include <GameFramework/Actor.h>
#include "ITwinAVPath.generated.h"


UCLASS()
class ITWINRUNTIME_API AITwinAVPath : public AActor
{
	GENERATED_BODY()

public:
	virtual FTransform GetPathPosition(int32 /*HandleIndex*/, float /*DistanceCm*/) const { return FTransform(); }
	/** Pose at DistanceCm of one point (section, coupling, axle...) of the vehicle whose reference point is at
	 *  VehicleDistanceCm. Paths with ends override this so that all points of one vehicle lie on one continuous
	 *  curve: same lap as the reference, linear extrapolation along the end tangents beyond the path ends.
	 *  Must stay side-effect free (called concurrently from worker threads). Default: GetPathPosition. */
	virtual FTransform GetPathPositionForVehicle(int32 HandleIndex, float DistanceCm, float /*VehicleDistanceCm*/) const
	{
		return GetPathPosition(HandleIndex, DistanceCm);
	}
	virtual float GetDistanceFromTime(int32 /*HandleIndex*/, float DeltaTime) const { return SpeedCmPerSec*DeltaTime; }
	virtual float GetSpeed(int32 /*HandleIndex*/) const { return SpeedCmPerSec; }

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test")
	float SpeedCmPerSec = 500.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test")
	float WheelRadiusCm = 45.f;

	/** Distance along path between consecutive section reference pivots (e.g. V0_Pivot to V0_V1_Pivot). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Test")
	float HitchDistanceCm = 225.f;
};