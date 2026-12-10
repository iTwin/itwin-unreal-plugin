/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinCameraTargetActor.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#pragma once

#include "ITwinFollowOffsetCurve.h"

#include <AnimTimeline/ITwinInstanceTargetKey.h>
#include <AnimTimeline/ITwinTargetResolvePolicy.h>
#include <CoreMinimal.h>
#include <GameFramework/Actor.h>

#include "ITwinCameraTargetActor.generated.h"

class AITwinPopulation;
class ACineCameraActor;
struct FCameraLookatTrackingSettings;

namespace ITwinLookAt
{
	//! Mirrors ACineCameraActor::GetLookatLocation(), which is protected in the engine.
	//! Keep in sync with CineCameraActor.cpp.
	ITWINRUNTIME_API FVector GetLookatLocation(FCameraLookatTrackingSettings const& Settings);

	//! Mirrors the look-at block of ACineCameraActor::Tick(), but for an arbitrary viewer
	//! location (the player pawn) rather than the camera actor's own location, so that the
	//! manually-navigated view and the cine camera behave identically.
	//! Updates Settings.LastLookatTrackingRotation, like the engine does.
	ITWINRUNTIME_API FRotator ComputeLookAtRotation(FCameraLookatTrackingSettings& Settings,
		FVector const& ViewLocation, FRotator const& CurrentRotation,
		float DeltaTime, bool bResetInterpolation);
}

//! Invisible actor representing a camera target in the world.
//! It can either mirror one instance of an AITwinPopulation's instanced static mesh component
//! (ISM instances are not UObjects), or represent a fixed 3D world position.
//! Used as ACineCameraActor::LookatTrackingSettings::ActorToTrack by the timeline clips:
//!  - during playback/export the clip camera is the view target and ACineCameraActor::Tick
//!    does the look-at itself;
//!  - outside playback the view is the player pawn (see ScreenUtils::SetCurrentView), so
//!    this actor aims it directly, using the very same settings and formula.
UCLASS(NotPlaceable)
class ITWINRUNTIME_API AITwinCameraTargetActor : public AActor
{
	GENERATED_BODY()

public:
	AITwinCameraTargetActor();

	//! Spawns a proxy following the given instance, and makes CameraToDrive depend on it
	//! so the proxy is always ticked first (avoids a one-frame lag on the camera).
	//! \param CameraToDrive Camera whose LookatTrackingSettings this proxy applies to the view.
	//!		Pass nullptr for a proxy that only provides an instance pose (follow mode): a
	//!		non-null camera makes the proxy *aim* the view, which only the look-at proxy may do.
	static AITwinCameraTargetActor* Spawn(AITwinPopulation& Population, int32 InstanceIndex,
										  ACineCameraActor* CameraToDrive);
	static AITwinCameraTargetActor* Spawn(UWorld* World, FVector const& WorldPosition,
									  ACineCameraActor* CameraToDrive);

	//! Resets the target key: call SetTargetKey afterwards when the instance belongs to a path animation.
	void SetTarget(AITwinPopulation& Population, int32 InstanceIndex);
	void SetFixedWorldTarget(FVector const& WorldPosition);

	//! Describes the tracked instance (lane, asset, index in the lane) independently of its RefID, so
	//! that an equivalent instance can be selected if the animation is recomputed. Only meaningful for
	//! instance targets of a path animation. Not persisted yet.
	void SetTargetKey(FITwinInstanceTargetKey const& InKey) { TargetKey = InKey; }
	TOptional<FITwinInstanceTargetKey> const& GetTargetKey() const { return TargetKey; }

private:
	//! Spawns a transient proxy in World, initializes its target through InitTarget, and makes
	//! CameraToDrive depend on it. Returns nullptr when World is null or the spawn fails.
	static AITwinCameraTargetActor* SpawnImpl(UWorld* World, ACineCameraActor* CameraToDrive,
		TFunctionRef<void(AITwinCameraTargetActor&)> InitTarget);

public:

	//! Returns false when the population or the instance no longer exists.
	bool IsTargetValid() const;
	bool IsInstanceTarget() const { return TargetKind == ETargetKind::PopulationInstance; }
	bool IsFixedWorldTarget() const { return TargetKind == ETargetKind::FixedWorldPosition; }

	//! How the camera offset is anchored to the tracked instance.
	enum class EFollowSpace : uint8
	{
		FullRelative,  //!< offset follows location *and* rotation: fixed seat in the car
		LocationOnly,  //!< offset follows location only: camera trails, keeping its own heading
	};

	//! Camera placement, in the tracked instance's frame. Not persisted: follow mode is a
	//! runtime-only override for now (keyframes keep storing GCS world transforms).
	void SetFollowOffset(FTransform const& Offset, EFollowSpace Space);
	void ClearFollowOffset();
	bool HasFollowOffset() const { return bHasFollowOffset; }
	EFollowSpace GetFollowSpace() const { return FollowSpace; }
	//! Static offset last given to SetFollowOffset (ignores the animated offset keys).
	FTransform const& GetFollowOffset() const { return FollowOffset; }

	//! Editor mode: the view is no longer re-placed every frame outside playback, so that the user
	//! can move the camera freely (the offset is then captured by the next key-frame). The view is
	//! only placed explicitly, e.g. when scrubbing.
	void SetFreeView(bool bFree) { bFreeView = bFree; }
	bool IsFreeView() const { return bFreeView; }

	//! Outside playback, the proxy only places/aims the view once armed: arming happens when the user
	//! scrubs the timeline or selects a key-frame, and is cancelled when the timeline is closed, so
	//! that a closed timeline never takes over the user's navigation.
	void SetEditArmed(bool bArmed) { bEditArmed = bArmed; if (!bArmed) FreeViewBase.Reset(); }

	//! To call right after the view was placed from GetFollowWorldTransform() by someone else (e.g.
	//! when scrubbing), so that free view then carries it along with the instance's later motion.
	void OnViewPlacedFromFollow();

	//! Animated offset: when keys are set, they replace the static offset, which is evaluated at the
	//! time given to SetFollowTime (clip time). Keys must be sorted by time. Empty keys restore the
	//! static offset.
	void SetFollowOffsetKeys(TArray<FITwinFollowOffsetKey>&& Keys) { FollowOffsetKeys = MoveTemp(Keys); }
	void SetFollowTime(float ClipTime) { FollowTime = ClipTime; }

	//! World transform the camera should have this frame, or unset when follow is inactive
	//! or the target is gone (in which case the caller must keep the keyframed transform).
	TOptional<FTransform> GetFollowWorldTransform() const;

	//! Builds the offset that reproduces the given world transform at the current instance
	//! pose - used to seed follow mode from wherever the user has placed the view.
	FTransform MakeFollowOffsetFromWorld(FTransform const& World, EFollowSpace Space) const;

	//! World <-> instance space conversions, for keyframe capture and for the manual view.
	//! Identity-safe: returns the input unchanged when the target is invalid.
	FTransform WorldToTargetSpace(FTransform const& World) const;
	FTransform TargetSpaceToWorld(FTransform const& Relative) const;

	//! When true, this proxy re-aims the player view every tick (manual navigation case).
	//! Only the proxy of the *current* clip may do so: otherwise the proxies of all tracking
	//! clips fight over the view rotation every frame. The instance transform, on the other
	//! hand, is always kept up to date, since the cine camera reads it during playback.
	void SetDrivesPlayerView(bool bInDrivesPlayerView);
	bool DrivesPlayerView() const { return bDrivesPlayerView; }

	//! Set by the timeline while this proxy's clip is being played back. Single source of truth
	//! with UITwinLookAtCameraModifier::bActiveForPlayback: during playback the modifier owns
	//! the POV, and this actor must not touch the view at all.
	void SetPlaybackActive(bool bActive);

	//! Returns whether the playback look-at must snap instead of interpolating, and clears the
	//! flag. Separate from the manual path's bResetInterp: the two aim from different locations
	//! (the pawn vs the cine camera) through the same shared LastLookatTrackingRotation, so each
	//! needs its own latch to avoid swinging in from the other's rotation.
	bool ConsumePlaybackInterpReset()
	{
		bool const bReset = bResetInterpPlayback;
		bResetInterpPlayback = false;
		return bReset;
	}

	virtual void Tick(float DeltaTime) override;

	// Force a sync from current ISM instance transform to this proxy actor.
	void RefreshFromInstance();

	bool GetInstanceTarget(AITwinPopulation*& OutPopulation, int32& OutInstanceIndex) const;

private:
	enum class ETargetKind : uint8
	{
		None,
		PopulationInstance,
		FixedWorldPosition,
	};

	void UpdateTransformFromInstance();

	double GetNowSeconds() const;

	//! Missing-target resolution policy:
	//! - Static populations: never scan every frame; during playback/export, retry at most once
	//!   per playback window, and outside playback retry at a low rate.
	//! - Path-animated populations: retry at a throttled rate, since runtime systems may move
	//!   ownership/state and we still want eventual recovery without per-frame O(N).
	FITwinTargetResolvePolicy ResolvePolicy;

	UPROPERTY(Transient)
	TWeakObjectPtr<AITwinPopulation> Population;
	ETargetKind TargetKind = ETargetKind::None;

	//! Index of the tracked instance in the population. Only a cache: it is revalidated
	//! against InstanceRefIdValue every update, and re-resolved when instances have shifted.
	int32 CachedInstanceIndex = INDEX_NONE;

	//! Stable identity of the instance, stored as the SDK RefID value.
	uint64 InstanceRefIdValue = 0;

	//! Lane/asset/index description of the instance, used to retarget after a recomputation.
	TOptional<FITwinInstanceTargetKey> TargetKey;

	TWeakObjectPtr<ACineCameraActor> CameraToDrive;
	bool bDrivesPlayerView = false;
	bool bPlaybackActive = false;
	bool bResetInterp = true;
	//! Set whenever we are not playing back (see Tick) so that each playback starts snapped.
	bool bResetInterpPlayback = true;

	FTransform FollowOffset = FTransform::Identity;
	EFollowSpace FollowSpace = EFollowSpace::FullRelative;
	bool bHasFollowOffset = false;
	bool bFreeView = false;
	bool bEditArmed = false;
	TOptional<FTransform> FreeViewBase; //!< follow base the view was last expressed against
	TArray<FITwinFollowOffsetKey> FollowOffsetKeys;
	float FollowTime = 0.f;
};
