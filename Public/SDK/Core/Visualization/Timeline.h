/*--------------------------------------------------------------------------------------+
|
|     $Source: Timeline.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#pragma once

#include <cmath>
#include <string>
#include <type_traits>

#include "Core/Network/Network.h"
#include "Core/Tools/Tools.h"
#include "Core/Visualization/SavableItem.h"
#include "Core/Visualization/SceneAPIJsonTypes.h"

namespace AdvViz::SDK
{
	class AsyncRequestGroupCallback;

	class ADVVIZ_LINK ITimelineKeyframe : public Tools::Factory<ITimelineKeyframe>, public ISavableItem
	{
	public:
		// note: the data are directly streamed to/from decoration server 
		//! Camera placement relative to the instance followed by the clip, when the key-frame was
		//! created while following one. Stored next to the world transform (which is always kept),
		//! so that breaking the follow link does not lose the camera motion.
		//! Expressed in the instance frame, in Unreal units (cm) and axes, since it is only used at runtime.
		//! TODO: not persisted yet (ignored by the scene persistence), convert to SDK conventions when it is.
		struct FollowOffsetData
		{
			double translation[3] = { 0., 0., 0. };
			//! Quaternion (x, y, z, w).
			double rotation[4] = { 0., 0., 0., 1. };
		};
		struct CameraData
		{
			dmat3x4 transform = { 1., 0., 0., 0.,
								  0., 1., 0., 0.,
								  0., 0., 1., 0. };
			std::optional<double> fov; // in radians
			std::optional<double> aspectRatio;
			bool isPause = false;
			//! See FollowOffsetData. Not set when the key-frame was not created while following.
			std::optional<FollowOffsetData> followOffset;
			//! Set when the key-frame was loaded from a View3d carrying only
			//! up/direction/position: the 'right' column depends on the georeference
			//! handedness, which is unknown at parse time. Resolved by
			//! ScenePersistenceAPI::ResolvePendingCameraBases().
			std::optional<SceneAPIDetails::CameraBasis> pendingCameraBasis;
		};
		struct AtmoData
		{
			std::string time; // heliodon date
			float cloudCoverage = 0.0f;
			float fog = 0.0f;
			rfl::Skip<float> sunPitch = 0.f;
			rfl::Skip<float> sunAzimuth = 0.f;
			rfl::Skip<bool> useHeliodon = true;
			rfl::Skip<float> heliodonLongitude = 0;
			rfl::Skip<float> heliodonLatitude = 0;
			rfl::Skip<float> HDRIZRotation = 0;
			rfl::Skip<float> sunIntensity = 0;
			rfl::Skip<float> exposure = 0;
			rfl::Skip<std::string> HDRIImage = "";
		};

		struct SynchroData
		{
			std::string date;
			rfl::Skip<std::string> scheduleId; //for sceneAPI only
		};
		// note: the data are directly streamed to/from decoration server 
		struct KeyframeData
		{
			double time = 0.0;
			std::optional<CameraData> camera;
			std::optional<AtmoData> atmo;
			std::optional<SynchroData> synchro;
			std::optional<std::string> id; // is set by decoration service, optional not set when not already saved
		};
		// keyframe should be sorted by time first
		virtual bool CompareForOrder(const ITimelineKeyframe*) const = 0;
		virtual const KeyframeData& GetData() const = 0;
		// note: time and id are immutable, changes on these properties will be ignored. If you need to change them recreate a new keyframe in ITimelineClip.
		virtual void Update(const KeyframeData& data) = 0;
		virtual void ResolvePendingCameraBasis(double handedness) = 0;
		virtual void SetSnapshotId(const std::string& Id) = 0;
		virtual std::string GetSnapshotId() const = 0;

		// should be use only by ITimelineClip
		virtual void InternalCreate(const KeyframeData& data, bool markAsChanged = true) = 0;

	private:
		// Change the time of the key-frame. Should be use only by TimelineClip, because the ordering of the
		// key-frames must be preserved.
		virtual void SetTime(double time) = 0;

		friend class TimelineClip;
	};

	class ADVVIZ_LINK TimelineKeyframe : public ITimelineKeyframe, public Tools::TypeId<TimelineKeyframe>
	{
	public:
		 TimelineKeyframe();
		 virtual ~TimelineKeyframe();

		 bool CompareForOrder(const ITimelineKeyframe*) const override;
		 void InternalCreate(const KeyframeData& data, bool markAsChanged = true) override;
		 const KeyframeData& GetData() const override;
		 void Update(const KeyframeData& data) override;
		 void ResolvePendingCameraBasis(double handedness) override;

		 void SetSnapshotId(const std::string& Id);
		 std::string GetSnapshotId() const;

		 /// overridden from ISavableItem
		 ESaveStatus GetSaveStatus() const override;
		 void SetSaveStatus(ESaveStatus status) override;
		 const RefID& GetId() const override;
		 void SetId(const RefID& id) override;

		 using Tools::TypeId<TimelineKeyframe>::GetTypeId;
		 std::uint64_t GetDynTypeId() const override { return GetTypeId(); }
		 bool IsTypeOf(std::uint64_t i) const override { return (i == GetTypeId()); }

	private:
		void SetTime(double time) override;

	protected:
		struct Impl;
		const std::unique_ptr<Impl> impl_;
		Impl& GetImpl();
		const Impl& GetImpl() const;
	};


	class ADVVIZ_LINK ITimelineClip : public Tools::Factory<ITimelineClip>, public ISavableItem
	{
	public:
		virtual expected<std::shared_ptr<ITimelineKeyframe>, std::string> GetKeyframe(double time) const = 0;
		virtual expected<std::shared_ptr<ITimelineKeyframe>, std::string> GetKeyframeByIndex(size_t index) const = 0;
		virtual expected<size_t, std::string > GetKeyframeIndex(double time) const = 0;
		virtual size_t GetKeyframeCount() const = 0;
		virtual expected<std::shared_ptr<ITimelineKeyframe>, std::string> AddKeyframe(const ITimelineKeyframe::KeyframeData& data) = 0;
		virtual expected<void, std::string> RemoveKeyframe(std::shared_ptr<ITimelineKeyframe>& k) = 0;
		virtual bool HasSomethingToSave() const = 0;
		virtual void OnStartSaveKeyframes() = 0;
		virtual void OnKeyframesSaved() = 0;
		virtual const std::string& GetName() const = 0;
		virtual void SetName(const std::string& name) = 0;
		virtual bool IsEnabled() const = 0;
		virtual void SetEnable(bool e) = 0;
		virtual void SetSnapshotId(const std::string& Id) = 0;
		virtual std::string GetSnapshotId() const = 0;
		virtual void GetKeyFrameSnapshotIds(std::vector<std::string>& Ids) const = 0;
		//! See ScenePersistenceAPI::ResolvePendingCameraBases().
		virtual void ResolvePendingCameraBases(double handedness) = 0;

		friend class ITimelineKeyframe;
	};

	class ADVVIZ_LINK TimelineClip : public ITimelineClip, public Tools::TypeId<TimelineClip>
	{
	public:
		TimelineClip();
		~TimelineClip();
		expected<std::shared_ptr<ITimelineKeyframe>, std::string> GetKeyframe(double time) const override;
		expected<std::shared_ptr<ITimelineKeyframe>, std::string> GetKeyframeByIndex(size_t index) const override;
		expected<size_t, std::string > GetKeyframeIndex(double time) const override;
		size_t GetKeyframeCount() const override;
		expected<std::shared_ptr<ITimelineKeyframe>, std::string> AddKeyframe(const ITimelineKeyframe::KeyframeData& data) override;
		expected<void, std::string> RemoveKeyframe(std::shared_ptr<ITimelineKeyframe>& k) override;
		bool HasSomethingToSave() const override;
		void OnStartSaveKeyframes() override;
		void OnKeyframesSaved() override;

		const std::string& GetName() const override;
		void SetName(const std::string& name)override;
		bool IsEnabled() const override;
		void SetEnable(bool e)override;

		void SetSnapshotId(const std::string& Id);
		std::string GetSnapshotId() const;
		void GetKeyFrameSnapshotIds(std::vector<std::string>& Ids) const;

		//! Set the key-frame times in sorted order. The input vector must be strictly increasing
		//! (once rounded to the millisecond) and have exactly one entry per existing key-frame.
		//! Returns an error and leaves the clip untouched if those preconditions are not met.
		expected<void, std::string> SetKeyFrameTimes(const std::vector<float>& sortedTimes);

		void ResolvePendingCameraBases(double handedness) override;

		//------------------------------------------------------------------------------
		/// overridden from ISavableItem
		ESaveStatus GetSaveStatus() const override;
		void SetSaveStatus(ESaveStatus status) override;

		const RefID& GetId() const override;
		void SetId(const RefID& id) override;
		//------------------------------------------------------------------------------

		using Tools::TypeId<TimelineClip>::GetTypeId;
		std::uint64_t GetDynTypeId() const override { return GetTypeId(); }
		bool IsTypeOf(std::uint64_t i) const override { return (i == GetTypeId()); }
	protected:
		struct Impl;
		const std::shared_ptr<Impl> impl_;
		Impl& GetImpl();
		const Impl& GetImpl() const;
	};

	class ADVVIZ_LINK ITimeline : public Tools::Factory<ITimeline>, public ISavableItem
	{
	public:
		virtual expected<std::shared_ptr<ITimelineClip>, std::string> GetClipByIndex(size_t index) const = 0;
		virtual std::shared_ptr<ITimelineClip> GetClipByRefID(RefID const& id) const = 0;
		virtual std::shared_ptr<ITimelineClip> AddClip(const std::string &name) = 0;
		virtual expected<void, std::string> RemoveClip(size_t index) = 0;
		virtual void MoveClip(size_t indexSrc, size_t indexDst) = 0;
		virtual size_t GetClipCount() const = 0;
		virtual bool HasSomethingToSave() const = 0;
		virtual void SetShouldSaveRecursive(bool bshouldSave) = 0;

		//sceneAPI functions
		virtual std::vector<std::shared_ptr<ITimelineClip>> GetObsoleteClips() const = 0;
		virtual void RemoveObsoleteClip(const std::shared_ptr<ITimelineClip>&) = 0;
		virtual void ResolvePendingCameraBases(double handedness) = 0;
	};

	class ADVVIZ_LINK Timeline : public ITimeline, public Tools::TypeId<Timeline>
	{
	public:
		Timeline();
		~Timeline();
		expected<std::shared_ptr<ITimelineClip>, std::string> GetClipByIndex(size_t index) const override;
		std::shared_ptr<ITimelineClip> GetClipByRefID(RefID const& id) const override;
		std::shared_ptr<ITimelineClip> AddClip(const std::string& name) override;
		expected<void, std::string> RemoveClip(size_t index) override;
		void MoveClip(size_t indexSrc, size_t indexDst) override;
		size_t GetClipCount() const override;

		/// overridden from ISavableItem
		ESaveStatus GetSaveStatus() const override;
		void SetSaveStatus(ESaveStatus status) override;
		const RefID& GetId() const override;
		void SetId(const RefID& id) override;


		using Tools::TypeId<Timeline>::GetTypeId;
		std::uint64_t GetDynTypeId() const override { return GetTypeId(); }
		bool IsTypeOf(std::uint64_t i) const override { return (i == GetTypeId()); }


		//decoration service function
		bool HasSomethingToSave() const override;
		void SetShouldSaveRecursive(bool bshouldSave) override;


		//sceneAPI functions
		std::vector<std::shared_ptr<ITimelineClip>> GetObsoleteClips() const override;
		void RemoveObsoleteClip(const std::shared_ptr<ITimelineClip>&) override;
		void ResolvePendingCameraBases(double handedness) override;

	protected:
		struct Impl;
		const std::shared_ptr<Impl> impl_;
		Impl& GetImpl();
		const Impl& GetImpl() const;
	};
	
	struct SSceneTimelineInfo
	{
		std::string name;
		std::string id;
	};
	ADVVIZ_LINK expected<std::vector<SSceneTimelineInfo>, std::string> GetSceneTimelines(const std::string& sceneId);
	ADVVIZ_LINK expected<std::string, std::string> AddSceneTimeline(const std::string& sceneId, const std::string& sceneName);
	/// Round times to ms, to enable equality comparisons
	template<typename T> T RoundTime(T d)
	{
		static_assert(std::is_floating_point_v<T>);
		return std::round(d * T(1000.)) / T(1000.);
	}
}
