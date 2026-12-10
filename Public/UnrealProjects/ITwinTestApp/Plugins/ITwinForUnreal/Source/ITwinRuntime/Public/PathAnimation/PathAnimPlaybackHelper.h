/*--------------------------------------------------------------------------------------+
|
|     $Source: PathAnimPlaybackHelper.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/


#pragma once

#include <PathAnimation/ITwinAnimPathHelper.h>

class UBakedAnimKeyFrames;

// Class responsible for animation playback and speed variation control.

namespace {

	struct SpeedVarInfo
	{
		float startTime = 0.f;
		float duration = 0.f;
		float speedDelta = 0.f;
	};

	struct SpeedController
	{
		// Vector of speed changes for the given object (applied in a loop).
		std::vector<SpeedVarInfo> speedVarInfo;
		float laneSpeed = 0.f;
		float repeatAfter = 0.f;
	};
}

struct PathAnimPlaybackSettings
{
	EITwinAnimPathRepeatMode repeatMode = EITwinAnimPathRepeatMode::Loop;
	bool bReverse = false;
	float Delay = 0.f;
	bool bNeedAlignmentFix = false; // currently required for all non-articulated vehicles of our library

	PathAnimPlaybackSettings(UITwinAnimPathHelper* PathHelper, int32 Lane, bool NeedAlignmentFix = false)
	{
		repeatMode = PathHelper->GetRepeatMode();
		Delay = PathHelper->GetDelay();
		bReverse = PathHelper->IsInvDirLane(Lane);
		bNeedAlignmentFix = NeedAlignmentFix;
	}
};

class ITWINRUNTIME_API PathAnimPlaybackHelper
{
public:
	FTransform GetTransform(float DeltaTime, bool bTimelineMode, PathAnimPlaybackSettings Settings);

	/** Side-effect-free equivalent of GetTransform(TimelineTime, /*bTimelineMode*=/true, Settings): does not
	 *  write curTime_/lastTransform_, so it can safely be called concurrently for the same instance
	 *  (e.g. from several Mass worker threads animating sections of one articulated vehicle). */
	FTransform ComputeTransformAtTime(float TimelineTime, const PathAnimPlaybackSettings& Settings) const;

	/** Side-effect-free pose of one point of an extended object (e.g. a section, axle or coupling of an
	 *  articulated vehicle) whose reference point is at ReferenceTimelineTime, while the point itself is at
	 *  TimelineTime (same time base as ComputeTransformAtTime). Unlike evaluating each point on its own:
	 *  - the repeat cycle (loop/ping-pong lap) is the reference's one, so the object never spans a lap
	 *    boundary (front part already wrapped to the start, rear part still at the end);
	 *  - points before the start or after the end of that cycle are extrapolated linearly along the path
	 *    start/end tangent at SpeedCmPerSec (rotation = that endpoint's), instead of being clamped;
	 *  - while the reference is waiting at the start (delay) or, without repeat, is stopped at the end,
	 *    the whole object waits rigidly with its reference there.
	 *  When TimelineTime == ReferenceTimelineTime and the point lies on the path, this equals ComputeTransformAtTime. */
	FTransform ComputeTransformAtTimeForObject(float TimelineTime, float ReferenceTimelineTime, float SpeedCmPerSec,
		const PathAnimPlaybackSettings& Settings) const;

	/** Side-effect-free progress of the instance along its lane at the given timeline time (same time base as
	 *  ComputeTransformAtTime), expressed as the baked animation time in [0, total time] in the direction of
	 *  travel of the lane: repeat mode and speed variation are taken into account, and the value is mirrored
	 *  on the backward laps of a ping-pong. Larger values are further from the start of the lane, so it can
	 *  be used to sort the instances of a lane. Returns 0 when the instance has not started yet (delay) or
	 *  when the key frames are not ready. */
	float ComputeLaneProgressAtTime(float TimelineTime, const PathAnimPlaybackSettings& Settings) const;

	void SetKeyFrames(UBakedAnimKeyFrames* keyFramesPtr);
	void SetStartTransform(FTransform StartTransform);

	void ResetAnimation(float Delay,
		std::optional<float> StartTime = std::nullopt,
		std::optional<FTransform> StartTransform = std::nullopt);
	int32 GetLaneIndex() const;

	// Speed variation for the object along the path. It is defined by a set of time intervals
	// where the object speed will be different from the lane speed.
	// Here maxDeltaDist is the maximum distance that the object can cover when accelerating or decelerating 
	// without coming too close to the object in front of him or behind him.
	void InitSpeedVariation(float laneSpeed, float maxDeltaDist);
	void RemoveSpeedVariation();

protected:
	FTransform EvaluateAtCurTime(float curTime, const PathAnimPlaybackSettings& Settings) const;
	// Reduces a time already offset by startTime_ and delay to one cycle ([0, duration]), taking the repeat mode
	// into account. bOutReverse tells whether the direction of travel is reversed (lane direction, flipped on
	// the backward laps of a ping-pong).
	float ComputeCycleAnimTime(float curTime, const PathAnimPlaybackSettings& Settings, bool& bOutReverse) const;
	// Modulates a time within one cycle with the speed variation of the object, if any.
	float ModulateTimeWithSpeedVariation(float animTime) const;
	// Evaluates at a time already reduced to one cycle ([0, duration]), applying speed variation.
	FTransform EvaluateInCycle(float animTime, bool bReverse, const PathAnimPlaybackSettings& Settings) const;

	FTransform initTransform_;
	FTransform lastTransform_;
	TWeakObjectPtr<UBakedAnimKeyFrames> keyFrames_;
	SpeedController speedController_;
	float curTime_ = 0.f;
	float startTime_ = 0.f; // per instance start time (used to distribute objects on the path, for example)
};
