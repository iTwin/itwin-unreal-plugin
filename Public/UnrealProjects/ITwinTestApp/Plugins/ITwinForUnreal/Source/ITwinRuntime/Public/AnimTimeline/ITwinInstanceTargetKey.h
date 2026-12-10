/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinInstanceTargetKey.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#pragma once

#include <CoreMinimal.h>

enum class EITwinAnimPathType : uint8;

//! Describes a camera target picked among the instances animated by a path (object, crowd or
//! traffic), in a way that survives the recomputation of the animation (the instances can then be
//! recreated, reused in another lane, or removed).
//!
//! Plain value type on purpose (no UObject pointer, no SDK type): it is meant to be persisted with
//! the camera tracking data at some point.
//!
//! When the animation is recomputed, the new instance is selected with the following priorities:
//!  1. the lane (highest priority),
//!  2. the asset,
//!  3. the index in the lane.
struct FITwinInstanceTargetKey
{
	//! Value of the SDK RefID of the animation path. 0 when unknown.
	uint64 AnimPathRefIdValue = 0;

	//! Type of the animation path (object, crowd or traffic).
	EITwinAnimPathType PathType = EITwinAnimPathType{};

	//! Index of the lane in the path (0 for single objects).
	int32 Lane = INDEX_NONE;

	//! Asset path of the picked instance (population asset).
	FString AssetPath;

	//! Rank of the instance among all the instances of its lane, sorted by distance along the lane
	//! at CaptureTime. 0 is the instance closest to the start of the lane.
	int32 IndexInLane = INDEX_NONE;

	//! Timeline time (in seconds) at which IndexInLane was measured. The timeline freezes the
	//! animations at an arbitrary time when the user picks an instance, so the index is only
	//! meaningful for that time.
	double CaptureTime = 0.;

	bool IsValid() const
	{
		return AnimPathRefIdValue != 0 && Lane != INDEX_NONE && IndexInLane != INDEX_NONE;
	}
};

//! An instance animated by a path, as seen by the target matching.
struct FITwinInstanceCandidate
{
	int32 Lane = 0;
	FString AssetPath;
	//! Distance travelled along the lane at the key capture time (see PathAnimPlaybackHelper).
	float Progress = 0.f;
};

namespace ITwinInstanceTargetKey
{
	//! Rank (0-based) of the candidate among the candidates of its lane, sorted by Progress.
	//! Ties are broken by array order.
	inline int32 RankInLane(TArray<FITwinInstanceCandidate> const& Candidates, int32 CandidateIdx)
	{
		FITwinInstanceCandidate const& Self = Candidates[CandidateIdx];
		int32 Rank = 0;
		for (int32 i = 0; i < Candidates.Num(); ++i)
		{
			FITwinInstanceCandidate const& C = Candidates[i];
			if (i != CandidateIdx && C.Lane == Self.Lane
				&& (C.Progress < Self.Progress || (C.Progress == Self.Progress && i < CandidateIdx)))
			{
				++Rank;
			}
		}
		return Rank;
	}

	//! Selects the lane matching the key: the requested one, or the closest one if it no longer exists.
	//! Only reads Candidates[].Lane, so Progress need not be computed yet.
	//! \return INDEX_NONE if there is no candidate.
	inline int32 FindClosestLane(int32 KeyLane, TArray<FITwinInstanceCandidate> const& Candidates)
	{
		int32 Lane = INDEX_NONE;
		for (FITwinInstanceCandidate const& C : Candidates)
		{
			if (Lane == INDEX_NONE || FMath::Abs(C.Lane - KeyLane) < FMath::Abs(Lane - KeyLane))
				Lane = C.Lane;
		}
		return Lane;
	}

	//! Selects the candidate matching the key: the lane first (the closest one if it no longer exists),
	//! then the asset (when the lane has at least one instance of it), then the closest rank in the lane.
	//! Progress is only read for the candidates of the selected lane (see FindClosestLane).
	//! \return Index in Candidates, or INDEX_NONE if there is none.
	inline int32 FindBestCandidate(FITwinInstanceTargetKey const& Key,
		TArray<FITwinInstanceCandidate> const& Candidates)
	{
		const int32 Lane = FindClosestLane(Key.Lane, Candidates);
		if (Lane == INDEX_NONE)
			return INDEX_NONE;

		// Candidates of the lane, ranked by Progress (stable: ties keep the array order).
		TArray<int32> LaneOrder;
		bool bHasAsset = false;
		for (int32 i = 0; i < Candidates.Num(); ++i)
		{
			if (Candidates[i].Lane == Lane)
			{
				LaneOrder.Add(i);
				bHasAsset |= (Candidates[i].AssetPath == Key.AssetPath);
			}
		}
		LaneOrder.StableSort([&Candidates](int32 A, int32 B)
			{ return Candidates[A].Progress < Candidates[B].Progress; });

		int32 Best = INDEX_NONE;
		int32 BestDist = MAX_int32;
		for (int32 Rank = 0; Rank < LaneOrder.Num(); ++Rank)
		{
			if (bHasAsset && Candidates[LaneOrder[Rank]].AssetPath != Key.AssetPath)
				continue;
			const int32 Dist = FMath::Abs(Rank - Key.IndexInLane);
			if (Dist < BestDist)
			{
				BestDist = Dist;
				Best = LaneOrder[Rank];
			}
		}
		return Best;
	}
}
