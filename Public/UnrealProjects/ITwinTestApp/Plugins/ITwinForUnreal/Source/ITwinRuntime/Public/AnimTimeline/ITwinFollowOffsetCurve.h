/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinFollowOffsetCurve.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#pragma once

#include <CoreMinimal.h>

//! One camera offset (relative to the followed instance) recorded at a given clip time.
struct FITwinFollowOffsetKey
{
	float Time = 0.f;
	//! Translation and rotation in the instance frame. Scale is ignored.
	FTransform Offset = FTransform::Identity;
};

namespace ITwinFollowOffsetCurve
{
	//! Offset to apply at the given time, interpolated between the surrounding keys: linear for the
	//! translation, spherical for the rotation. Before the first key and after the last one, the
	//! nearest key is held. Only the key-frames that recorded an offset are part of the curve.
	//! \param SortedKeys Keys sorted by increasing Time.
	//! \return Unset when there is no key at all: the caller then keeps its static offset.
	inline TOptional<FTransform> Evaluate(TArray<FITwinFollowOffsetKey> const& SortedKeys, float Time)
	{
		if (SortedKeys.IsEmpty())
			return {};
		if (Time <= SortedKeys[0].Time)
			return SortedKeys[0].Offset;
		if (Time >= SortedKeys.Last().Time)
			return SortedKeys.Last().Offset;

		// First key strictly after Time: exists, as Time < last key time.
		int32 Next = 1;
		while (SortedKeys[Next].Time <= Time)
			++Next;
		FITwinFollowOffsetKey const& A = SortedKeys[Next - 1];
		FITwinFollowOffsetKey const& B = SortedKeys[Next];
		const float Span = B.Time - A.Time;
		const double Alpha = Span > UE_SMALL_NUMBER ? (double)(Time - A.Time) / Span : 1.;

		return FTransform(
			FQuat::Slerp(A.Offset.GetRotation(), B.Offset.GetRotation(), Alpha).GetNormalized(),
			FMath::Lerp(A.Offset.GetTranslation(), B.Offset.GetTranslation(), Alpha));
	}

	//! Offset to use at the given time: the animated one when there are keys, else the static one.
	inline FTransform Resolve(TArray<FITwinFollowOffsetKey> const& SortedKeys, float Time,
							  FTransform const& StaticOffset)
	{
		return Evaluate(SortedKeys, Time).Get(StaticOffset);
	}

	//! Free view: re-expresses the view (which keeps its pose relative to the instance) against the
	//! instance's new base transform.
	inline FTransform CarryView(FTransform const& View, FTransform const& OldBase, FTransform const& NewBase)
	{
		return View.GetRelativeTransform(OldBase) * NewBase;
	}

	//! Conversion from/to the raw values stored in the SDK key-frame (translation xyz, quaternion xyzw).
	inline FTransform FromRaw(double const (&T)[3], double const (&Q)[4])
	{
		return FTransform(FQuat(Q[0], Q[1], Q[2], Q[3]), FVector(T[0], T[1], T[2]));
	}
	inline void ToRaw(FTransform const& Offset, double (&T)[3], double (&Q)[4])
	{
		FVector const Pos = Offset.GetTranslation();
		FQuat const Rot = Offset.GetRotation();
		T[0] = Pos.X; T[1] = Pos.Y; T[2] = Pos.Z;
		Q[0] = Rot.X; Q[1] = Rot.Y; Q[2] = Rot.Z; Q[3] = Rot.W;
	}

	//! Rotation to use for the given follow space: in "location only" mode the camera keeps its own
	//! heading, so the recorded offset rotation is ignored.
	inline FTransform ApplyLocationOnly(FTransform const& Offset, bool bLocationOnly)
	{
		return bLocationOnly ? FTransform(FQuat::Identity, Offset.GetTranslation()) : Offset;
	}
}
