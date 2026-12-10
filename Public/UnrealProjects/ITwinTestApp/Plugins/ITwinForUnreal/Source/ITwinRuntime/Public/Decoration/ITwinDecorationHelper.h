/*--------------------------------------------------------------------------------------+
|
|     $Source: ITwinDecorationHelper.h $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/


#pragma once

#include <ITwinServiceActor.h>
#include <Templates/Function.h>
#include <Templates/PimplPtr.h>

#include <ITwinLoadInfo.h>
#include <Content/ITwinComponentLoadState.h>

#include <functional>
#include <memory>
#include <string>
#include <optional>
#include <vector>
#include <ITwinRuntime/Private/Compil/BeforeNonUnrealIncludes.h>
#	include <SDK/Core/Tools/Error.h>
#	include <SDK/Core/Visualization/MaterialPersistence.h>
#	include <SDK/Core/Visualization/ScenePersistence.h>
#include <ITwinRuntime/Private/Compil/AfterNonUnrealIncludes.h>

#include <ITwinDecorationHelper.generated.h>

class FDecorationAsyncIOHelper;
class FDecorationWaitableLoadEvent;
class FViewport;
class AITwinDigitalTwinManager;
class AITwinIModel;
class AITwinPopulation;
class AITwinPopulationWithPath;
class AITwinKeyframePath;
class AITwinSplineTool;
class AITwinSplineHelper;
class UITwinContentManager;
class AITwinPathAnimTool;
class AITwinPopulationTool;
struct FITwinCartographicLocation;

namespace AdvViz::SDK {
	struct ITwinAtmosphereSettings;
	struct ITwinSceneSettings;
	struct ITwinHDRISettings;
	class RefID;
	class IScenePersistence;
	class IAnnotationsManager;
	class IInstancesManager;
	class ISpline;
}

struct ITwinSceneInfo
{
	std::optional<bool> Visibility;
	std::optional<double> Quality;
	std::optional<FTransform> Offset;
	std::optional<double> Fov; // in degrees
	std::optional<double> AspectRatio;
};

USTRUCT(BlueprintType)
struct FTwinSceneBasicInfo
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "iTwinInfo")
		FString Id;

	UPROPERTY(BlueprintReadOnly, Category = "iTwinInfo")
		FString ITwinId;

	UPROPERTY(BlueprintReadOnly, Category = "iTwinInfo", VisibleAnywhere)
		FString DisplayName;
};

USTRUCT(BlueprintType)
struct FTwinSceneBasicInfos
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "iTwinInfo")
		TArray<FTwinSceneBasicInfo> Scenes;
};

UENUM(BlueprintType)
enum class EITwinDecorationClientMode : uint8
{
	/**
	 * Unspecified client. Default behavior will be used.
	 */
	Unknown,
	/**
	 * Advanced Visualization Application.
	 */
	AdvVizApp,
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnDecorationIOStartStop, bool, bStart);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnDecorationIODone, bool, bSuccess);
DECLARE_DELEGATE_RetVal_OneParam(bool, FOnDownloadRequest, const FString&);

UCLASS()
class ITWINRUNTIME_API AITwinDecorationHelper : public AITwinServiceActor
{
	GENERATED_BODY()

public:

	class [[nodiscard]] SaveLocker
	{
	protected:
		SaveLocker();
	public:
		virtual ~SaveLocker();

	};

	/// Can be used to avoid refreshing links in a given scope.
	class [[nodiscard]] RefreshLinksDisabler
	{
	public:
		RefreshLinksDisabler(AITwinDecorationHelper& InHelper);
		~RefreshLinksDisabler();
	private:
		class FImpl;
		TPimplPtr<FImpl> Impl;
	};

	/// Sets whether the Component Center is used (must be called before InitContentManager, as it does
	/// condition some error messages when checking some paths that should exist if we don't use it).
	static void SetUseComponentCenter(bool bComponentCenter);
	/// Returns whether the Component Center is currently used.
	static bool UseComponentCenter();
	/// Returns the singleton instance of the decoration helper for a given world (or nullptr if not found).
	static AITwinDecorationHelper* GetInstance(const UWorld* InWorld);
	/// Returns the instance associated to the given iTwin ID for a given world (or nullptr if not found).
	static AITwinDecorationHelper* FindByITwinID(FString const& ITwinId, const UWorld* InWorld);

	AITwinDecorationHelper();

	// Callbacks for the different I/O operations

	UPROPERTY(BlueprintAssignable)
	FOnDecorationIODone OnSceneSaved;

	UPROPERTY(BlueprintAssignable)
	FOnDecorationIODone OnPopulationsLoaded;

	UPROPERTY(BlueprintAssignable)
	FOnDecorationIODone OnMaterialsLoaded;

	UPROPERTY(BlueprintAssignable)
	FOnDecorationIODone OnAtmosphereLoaded;

	UPROPERTY(BlueprintAssignable)
	FOnDecorationIODone OnSceneLoaded;

	UPROPERTY(BlueprintAssignable)
	FOnDecorationIODone OnSplinesLoaded;

	UPROPERTY(BlueprintAssignable)
	FOnDecorationIODone OnAnnotationsLoaded;
	
	UPROPERTY(BlueprintAssignable)
	FOnDecorationIODone OnPathAnimationsLoaded;

	UPROPERTY(BlueprintAssignable)
	FOnDecorationIODone OnPopulationMetadataLoaded;

	FOnDownloadRequest OnDownloadRequest;

	/** Delegate when decoration is fully loaded. */
	FSimpleMulticastDelegate OnDecorationLoaded;

	UPROPERTY()
	UITwinContentManager* iTwinContentManager = nullptr;

	//! Associated iTwin Id. A decoration/scene is always linked to a specific iTwin.
	UPROPERTY(Category = "iTwin|Loading",
		meta = (DisplayName = "Loaded iTwin Id"),
		EditAnywhere,
		BlueprintSetter = SetLoadedITwinId)
	FString LoadedITwinId;

	//! Identifier of the scene to load.
	UPROPERTY(Category = "iTwin|Loading",
		meta = (DisplayName = "Loaded Scene Id"),
		EditAnywhere,
		BlueprintSetter = SetLoadedSceneId)
	FString LoadedSceneId;

	//! Whether the scene to load is new (not yet saved on the server).
	UPROPERTY(Category = "iTwin|Loading",
		meta = (DisplayName = "Is New Scene"),
		EditAnywhere,
		BlueprintSetter = SetNewScene)
	bool bIsNewScene = false;

	//! Sets whether the scene is in read-only mode (no edition allowed).
	void SetReadOnlyMode(bool value);

	//! Sets the decoration client mode. Can be used to customize the handling of decorations for specific
	//! usages.
	UFUNCTION(Category = "iTwin",
		BlueprintCallable)
	void SetDecorationClientMode(EITwinDecorationClientMode ClientMode);

	//! Returns the current decoration client mode.
	UFUNCTION(Category = "iTwin",
		BlueprintCallable)
	EITwinDecorationClientMode GetDecorationClientMode() const;


	//! Set information about the associated iTwin.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void SetLoadedITwinId(FString InLoadedITwinId);

	UFUNCTION(Category = "iTwin", BlueprintCallable)
	FString GetLoadedITwinId() const;

	//! Sets the associated AITwinDigitalTwinManager.
	void SetITwinManager(AITwinDigitalTwinManager* InITwinManager);

	//! Sets the identifier of the scene to load.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void SetLoadedSceneId(FString InLoadedSceneId);

	//! Sets whether the selected scene is new (not yet saved on the server). This is used to perform some
	//! required initialization in such case.
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void SetNewScene(bool bInNewScene);

	//! Start loading the scene selected by SetLoadedSceneId(asynchronous).
	UFUNCTION(Category = "iTwin",
		CallInEditor,
		BlueprintCallable)
	void LoadScene();

	/// overridden from AITwinServiceActor
	virtual void UpdateOnSuccessfulAuthorization() override;
	/// overridden from FITwinDefaultWebServicesObserver
	virtual const TCHAR* GetObserverName() const override;

	//! Returns the root directory path for the official content.
	FString GetContentRootPath() const;

	void LoadIModelMaterials(AITwinIModel& IModel);

	//! Returns true if the loading of a scene is in progress.
	bool IsLoadingScene() const;

	//! Returns true if a scene was loaded.
	bool HasLoadedScene() const;

	//! Returns true if we are allowed to initialize GCS (in practice, as soon as we have loaded
	//! the scene and its tags.
	bool AllowInitGCS() const;

#if WITH_TESTS
	//! Used in automated tests, to reset the state of the decoration helper between tests.
	void ResetLoadedScene();
#endif

	//! Registers an event to wait at the end of the scene loading, for synchronization between the loading
	//! of the scene and some iTwin requests.
	void RegisterWaitableLoadEvent(std::unique_ptr<FDecorationWaitableLoadEvent>&& LoadEventPtr);

	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool IsPopulationEnabled() const;

	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool IsMaterialEditionEnabled() const;

	//! Start saving the Scene attached to current model
	//! If bPromptUser is true, a message box will be displayed to confirm he wants to save his editions.
	UFUNCTION(Category = "iTwin",
		CallInEditor,
		BlueprintCallable)
	void SaveScene(bool bPromptUser = true);

	UFUNCTION(Category = "iTwin", BlueprintCallable)
	bool ShouldSaveScene() const;

	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void SaveSceneOnExit(bool bPromptUser = true);

	struct FSaveRequestOptions
	{
		bool bPromptUser = true;
		bool bUponExit = false;
		bool bUponCustomMaterialsDeletion = false;
		std::function<void(bool)> OnSceneSavedCallback;
	};
	void SaveSceneWithOptions(FSaveRequestOptions const& Options);

	//! Returns true if the saving of a scene is in progress.
	bool IsSavingScene() const;
	//! Returns the save session index for the current save operation (or the last save operation
	//! if no save is in progress). This is used to identify which camera snapshots can be uploaded
	//! at a given time.
	int32 GetSaveSessionIndex() const;


	bool IsVREnabled() const;

	//! Permanently deletes all material customizations for current model (cannot be undone!)
	UFUNCTION(Category = "iTwin", BlueprintCallable)
	void DeleteAllCustomMaterials();

	AITwinPopulation* GetPopulation(FString assetPath, const AdvViz::SDK::RefID& groupId) const;
	TArray<AITwinPopulation*> GetPopulations(const AdvViz::SDK::RefID& groupId) const;
	AITwinKeyframePath* CreateKeyframePath() const;
	bool MountPak(const std::string & file, const std::string& id) const;
	/// Returns true if the component with the given id still needs to be downloaded/mounted.
	bool IsComponentDownloadPending(const FString& componentId) const;
	/// All component attempt methods must be called on the game thread. Bare IDs and asset
	/// paths are both accepted. A successful registration is never invalidated by a failure.
	EITwinComponentLoadState GetComponentLoadState(const FString& idOrPath) const;
	FString GetComponentLoadFailureReason(const FString& idOrPath) const;
	uint64 GetComponentLoadGeneration(const FString& idOrPath) const;
	bool IsCurrentComponentLoad(const FString& idOrPath, uint64 generation) const;
	/// A failed attempt is restarted only when bRetry is explicitly true.
	bool RequestComponentDownload(const FString& idOrPath, bool bRetry = false) const;
	/// Removes a transient attempt without marking the component ready. Stale generations are ignored.
	bool ClearComponentLoadAttempt(const FString& idOrPath, uint64 generation) const;
	void ReportComponentLoadFailure(const FString& idOrPath, uint64 generation,
		EITwinComponentLoadFailure failure, const FString& reason) const;
	/// A failure is reported only after other in-flight attempts in the set have settled.
	/// This says nothing about population actors or their instances.
	EITwinComponentLoadWait GetComponentLoadWait(const TArray<FString>& assetPaths) const;
	/// Registers the resolved object path produced when a component is added, keyed by the component id
	/// (the download token returned by ShouldDownloadComponent). It is later used to create the population.
	void SetComponentObjectPath(const FString& componentId, const FString& objectPath) const;
	AITwinPopulation* CreatePopulation(FString assetPath, const AdvViz::SDK::RefID& groupId) const;
	AITwinPopulation* GetOrCreatePopulation(FString assetPath, const AdvViz::SDK::RefID& groupId) const;
	int32 GetPopulationInstanceCount(FString assetPath, const AdvViz::SDK::RefID& groupId) const;
	AdvViz::SDK::RefID GetStaticInstancesGroupId() const;
	AdvViz::SDK::RefID GetInstancesGroupIdForSpline(const AITwinSplineHelper& Spline) const;
	AdvViz::SDK::RefID GetInstancesGroupIdFromName(const std::string& groupName) const;
	AdvViz::SDK::RefID AddNewCustomInstancesGroup(const std::string& groupName);

	AdvViz::SDK::ITwinAtmosphereSettings GetAtmosphereSettings() const;
	void SetAtmosphereSettings(const AdvViz::SDK::ITwinAtmosphereSettings&) const;

	AdvViz::SDK::ITwinSceneSettings GetSceneSettings() const;
	void SetSceneSettings(const AdvViz::SDK::ITwinSceneSettings& as) const;

	//! Returns true if the links in the scene should be automatically updated to use GCS (Geographic
	//! Coordinate System) coordinates instead of local (Unreal) coordinates.
	//! New scenes should enable this, but we need to handle legacy scenes appropriately.
	bool UseGCSForLinks() const;

	using ModelIdentifier = ITwin::ModelDecorationIdentifier;

	void GetSceneInfoThen(const ModelIdentifier& Key, std::function<void(ITwinSceneInfo)>&& Callback) const;
	std::shared_ptr<AdvViz::SDK::ILink> GetRawSceneInfoSynchronous(const ModelIdentifier& Key) const;

	inline void GetSceneInfoThen(EITwinModelType ct, const FString& id, std::function<void(ITwinSceneInfo)>&& Callback) const {
		GetSceneInfoThen(std::make_pair(ct, id), std::move(Callback));
	}
	void SetSceneInfo(const ModelIdentifier& Key, const ITwinSceneInfo&) const;

	inline void SetSceneInfo(EITwinModelType ct, const FString& id, const ITwinSceneInfo& InInfo) const {
		SetSceneInfo(std::make_pair(ct, id), InInfo);
	}
	void CreateLinkIfNeeded(EITwinModelType ct, const FString& id) const;
	bool DeleteLoadedScene(); //if false, abort 
	void RemoveComponent(EITwinModelType ct, const FString& id) const;

	void ConnectSplineToolToSplinesManager(AITwinSplineTool* splineTool);
	void ConnectPathAnimToolToPathManager(AITwinPathAnimTool* pathAnimTool);
	void ConnectPopulationToolToPopulationManager(AITwinPopulationTool* populationTool);

	// return link identifiers found in scene
	std::vector<ITwin::ModelLink> GetLinkedElements() const;

	[[nodiscard]] std::shared_ptr<SaveLocker> LockSave();
	bool IsSaveLocked() const;

	void OverrideOnSceneClose(bool bOverride) { bOverrideOnSceneClose_ = bOverride; }

	void SetHomeCamera(const FTransform&);
	FTransform GetHomeCamera() const;
	virtual std::optional<FTransform> GetMainCameraTransform() const;
	virtual void TriggerCameraThumbnailUpdate(std::shared_ptr<AdvViz::SDK::ILink> const& CameraLink);

	void FillCameraLink(std::shared_ptr<AdvViz::SDK::ILink>& CameraLink, const FTransform& CameraTransform) const;
	FTransform GetCameraTransformFromLink(std::shared_ptr<AdvViz::SDK::ILink> const& CameraLink) const;

	std::shared_ptr<AdvViz::SDK::IScenePersistence> GetScenePersistence() const;
	FString GetSceneID() const;
	void InitDecorationService(bool bResetConfig = true);

	void SetDecoGeoreference(const FITwinCartographicLocation& Location);
	AdvViz::expected<void, std::string> InitDecoGeoreference();

	AdvViz::expected<std::vector<std::shared_ptr< AdvViz::SDK::IScenePersistence>>, AdvViz::SDK::HttpError> GetITwinScenes(const FString& itwinid);

	void AsyncGetITwinSceneInfos(const FString& itwinid,
		std::function<void(AdvViz::expected<FTwinSceneBasicInfos, AdvViz::SDK::HttpError> const&)>&& Callback,
		bool bExecuteCallbackInGameThread);


	std::shared_ptr<AdvViz::SDK::IAnnotationsManager> GetAnnotationManager() const;
	std::shared_ptr<AdvViz::SDK::IInstancesManager> GetInstancesManager() const;

	//allow disable export of resources (IModels/RealityData) when saving the scene API. Scene API is not responsible for managing these resources in Itwin Engage and want to avoid sending them to the server when saving the scene 
	static void EnableExportOfResourcesInSceneApI(bool bEnable);

#if WITH_TESTS
	//! Used in automated tests, to enable mocking of decoration / scene API services.
	//! \param Port The port of the local mock server to use.
	//! The url of the server will be "http://localhost:<port>". Pass -1 as port to deactivate the test mode.
	void SetMockServerPort(int Port);
#endif


protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	UFUNCTION()
	void OnIModelLoaded(bool bSuccess, FString StringId);
	UFUNCTION()
	void OnRealityDataLoaded(bool bSuccess, FString StringId);
	void OnCloseRequested(FViewport* Viewport);
	void InitContentManager();
	virtual std::optional<bool> QuerySceneThumbnailOnServer(FString const& ITwinId, FString const& SceneId) const;
	virtual void OnSceneSaved_GameThread(bool bSaved);


	static std::optional<bool> bHasComponentCenterOpt;

	// Enabled/disables windows system FMessageDialog so that it can be replaced with an Unreal widget
	bool bOverrideOnSceneClose_ = false;

	class FImpl;
	TPimplPtr<FImpl> Impl;

	// save lock
	class SaveLockerImpl;

	void Lock(SaveLockerImpl&);
	void Unlock(SaveLockerImpl const&);
};
