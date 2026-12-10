/*--------------------------------------------------------------------------------------+
|
|     $Source: DecorationAsyncIOHelper.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/


#pragma once


#include <CoreMinimal.h>
#include <Containers/Map.h>
#include <ITwinLoadInfo.h>

#include <ITwinRuntime/Private/Compil/BeforeNonUnrealIncludes.h>
#	include "SDK/Core/Visualization/Decoration.h"
#	include "SDK/Core/Visualization/InstancesManager.h"
#	include "SDK/Core/Visualization/SplinesManager.h"
#	include "SDK/Core/Visualization/AnnotationsManager.h"
#	include "SDK/Core/Visualization/ScenePersistence.h"
#	include "SDK/Core/Visualization/KeyframeAnimation.h"
#	include "SDK/Core/Visualization/PathAnimation.h"
#	include "SDK/Core/Visualization/PopulationPersistence.h"
#include <ITwinRuntime/Private/Compil/AfterNonUnrealIncludes.h>

#include <atomic>
#include <functional>
#include <memory>
#include <set>
#include <shared_mutex>

namespace AdvViz::SDK
{
	class MaterialPersistenceManager;
	class ITimeline;
	class ILink;
	class AsyncRequestGroupCallback;
}

class FDecorationWaitableLoadEvent;
class AITwinDecorationHelper;
class AITwinIModel;
struct FITwinCartographicLocation;

class FDecorationAsyncIOHelper : public std::enable_shared_from_this<FDecorationAsyncIOHelper>
{
public:
	using LinkSharedPtr = std::shared_ptr<AdvViz::SDK::ILink>;
	using ModelIdentifier = ITwin::ModelDecorationIdentifier;
	using WaitableLoadEventUPtr = std::unique_ptr<FDecorationWaitableLoadEvent>;

	FDecorationAsyncIOHelper() = default;
	~FDecorationAsyncIOHelper();

	void RequestStop();
	bool IsInitialized() const;

	void InitScene();
	void InitDecorationService(UWorld* WorldContextObject, bool bResetConfig = true);

	void SetLoadedITwinId(const FString& ITwinId);	
	FString GetLoadedITwinId() const;
	void SetLoadedSceneId(const FString& InLoadedSceneId);
	//! Sets whether the selected scene is new (not yet saved on the server). This is used to perform some
	//! required initialization in such case.
	void SetNewScene(bool bInNewScene);

	void RegisterWaitableLoadEvent(WaitableLoadEventUPtr&& LoadEventPtr);
	void WaitForExternalLoadEvents(int MaxSecondsToWait);

	using CallbackWithBool = std::function<void(AdvViz::expected<bool, std::string> const&)>;
	using LoadCallback = std::function<void(AdvViz::expected<void, std::string> const&)>;

	void AsyncLoadScene(CallbackWithBool callback);

	void AsyncLoadMaterials(TMap<FString, TWeakObjectPtr<AITwinIModel>> && idToIModel,
		LoadCallback OnFinishCallback,
		std::set<std::string> const& specificModels = {});
	void AsyncLoadPopulations(LoadCallback OnFinishCallback);
	void AsyncLoadAnimationKeyframes(const LoadCallback& onFinish);
	void AsyncLoadAnnotations(LoadCallback Callback);
	void AsyncLoadSplines(LoadCallback Callback);
	void AsyncLoadPathAnimations(LoadCallback Callback);
	void AsyncLoadPopulationMetadata(LoadCallback Callback);

	/// Called just before the async save of the scene.
	void OnStartSave();
	/// Asynchronous save methods: return true if some requests were actually started.
	bool AsyncSaveSceneToServer(std::shared_ptr<AdvViz::SDK::AsyncRequestGroupCallback> CallbackPtr);
	bool AsyncSaveDecorationToServer(std::shared_ptr<AdvViz::SDK::AsyncRequestGroupCallback> CallbackPtr);
	/// Initiate the asynchronous saving of both scene and decoration.
	bool AsyncSave(std::function<void(bool)>&& OnDataSavedFunc = {});

	std::shared_ptr<AdvViz::SDK::ISplinesManager> const& GetSplinesManager();
	std::shared_ptr<AdvViz::SDK::IPathAnimManager> const& GetPathAnimManager();
	std::shared_ptr<AdvViz::SDK::IPopulationManager> const& GetPopulationManager();

	using ScenePtrVector = AdvViz::SDK::ScenePtrVector;
	AdvViz::expected<ScenePtrVector, AdvViz::SDK::HttpError> GetITwinScenes(const FString& itwinid);

	using SceneInfoVec = AdvViz::SDK::SceneInfoVec;
	void AsyncGetITwinSceneInfos(const FString& itwinid,
		std::function<void(AdvViz::expected<SceneInfoVec, AdvViz::SDK::HttpError> const&)>&& Callback,
		bool bExecuteCallbackInGameThread);

	void SetDecoGeoreference(const FITwinCartographicLocation& Location);
	AdvViz::expected<void, std::string> InitDecoGeoreference();

	//! Returns true if the scene is configured to use GCS for camera links, which is the default behavior.
	//! for all new scenes.
	[[nodiscard]] bool UseGCSForCameras() const;
	//! Whether we use the fixed version of FUnrealDecorationGCSTransform. Old scenes (created before the
	//! ENGAGE tag was added) were using a wrong GCS conversion, for which we maintain a backward
	//! compatibility.
	[[nodiscard]] bool UseFixedGCSCompositionMatrix() const { return UseGCSForCameras(); }

	LinkSharedPtr CreateLink(ModelIdentifier const& Key);
	void CreateLinkIfNeeded(ModelIdentifier const& Key, std::function<void(LinkSharedPtr)> const& linkInitor);

	void AsyncRefreshLinks(LoadCallback&& InCallback);

#if WITH_TESTS
	//! Used in automated tests, to enable mocking of decoration / scene API services.
	//! \param Port The port of the local mock server to use.
	//! The url of the server will be "http://localhost:<port>". Pass -1 as port to deactivate the test mode.
	void SetMockServerPort(const UWorld* WorldContextObject, int InPort);
#endif


private:
	bool LoadITwinDecoration(std::string& OutError);
	bool LoadDecorationOrFinish(std::function<void(AdvViz::expected<void, std::string> const&)> const& OnFinishCallback);
	bool ShouldWaitForLoadEvent(bool bLogInfo = false) const;
	void ResetWaitableLoadEvents();

	struct SDecorationPartsToSave;
	SDecorationPartsToSave GetDecorationPartsToSave() const;
	bool DoAsyncSaveDecorationToServer(SDecorationPartsToSave const& WhatToSave,
		std::shared_ptr<AdvViz::SDK::AsyncRequestGroupCallback> CallbackPtr);

	bool AsyncCreateDecorationThen(
		std::shared_ptr<AdvViz::SDK::AsyncRequestGroupCallback> CallbackPtr,
		std::function<void(bool)>&& OnDecorationCreatedFunc);

	void InitDefaultInstancesGroup(AdvViz::SDK::IInstancesGroupPtr const& defaultGroupPtr);

	void LoadDefaultSceneForITwin(CallbackWithBool OnFinishCallback);
	void PostLoadSceneFromServer(bool bCreateTimelineIfNeeded = false);
	void InitDecorationServiceConnection(const UWorld* WorldContextObject, bool bResetConfig = true,
		bool bPropagateToSceneAPI = false);

private:
	FString LoadedITwinId;
	FString LoadedSceneID;
	bool bSceneIdIsForNewScene = false;
	std::atomic_bool bIsLoadingScene = false;
	//! Once the scene/decoration has been saved, or it it was reloaded with a specific GCS, we can
	//! no longer change the GCS used for all conversion SDK <-> UE. (However, when creating a new
	//! scene, we may improve the default geo-location using an elevation request, and this should
	//! apply to the internal GCS as well).
	//! Beware that it is used both in the decoration and the camera/timeline links, in scene API.
	//! The name "Deco" was kept because of the existing SetDecoGeoreference / InitDecoGeoreference
	//! methods, but it is actually used for all GCS conversions.
	bool bFreezeDecoGCS = false;

	std::shared_ptr<AdvViz::SDK::IDecoration> decoration;
	std::shared_ptr<AdvViz::SDK::IInstancesManager> instancesManager_;
	AdvViz::SDK::Tools::TSharedLockableDataPtr<std::map<AdvViz::SDK::IAnimationKeyframe::Id, AdvViz::SDK::IAnimationKeyframePtr>> animationKeyframesPtr;
	AdvViz::SDK::IInstancesGroupPtr staticInstancesGroup;
	std::shared_ptr<AdvViz::SDK::MaterialPersistenceManager> materialPersistenceMngr;
	std::shared_ptr<FString> decorationITwin; // iTwin ID corresponded to loaded decoration, if any.
	std::shared_ptr<AdvViz::SDK::IScenePersistence> scene;
	std::shared_ptr<AdvViz::SDK::ISplinesManager> splinesManager;
	std::shared_ptr<AdvViz::SDK::IAnnotationsManager> annotationsManager;
	std::shared_ptr<AdvViz::SDK::IPathAnimManager> pathAnimManager;
	std::shared_ptr<AdvViz::SDK::IPopulationManager> populationManager;

	std::shared_ptr<std::atomic_bool> shouldStop = std::make_shared<std::atomic_bool>(false);
	std::shared_ptr<std::atomic_bool> isThisValid = std::make_shared<std::atomic_bool>(true);
	bool decorationIsLinked = false;
	typedef AdvViz::SDK::Tools::TLockableRWData<std::map<ModelIdentifier, LinkSharedPtr>> TLinksMap;
	TLinksMap links;
	bool bNeedInitConfig = true;

	mutable std::shared_mutex WaitableLoadEventsMutex;
	std::vector<WaitableLoadEventUPtr> WaitableLoadEvents;

#if WITH_TESTS
	int MockServerPort = -1;
#endif // WITH_TESTS

	friend class AITwinDecorationHelper;
};
