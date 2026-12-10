/*--------------------------------------------------------------------------------------+
|
|     $Source: DecorationAsyncIOHelper.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/


#include <Decoration/DecorationAsyncIOHelper.h>

#include <Decoration/DecorationWaitableLoadEvent.h>
#include <Decoration/ITwinDecorationServiceSettings.h>
#include <Decoration/UnrealDecorationGCSTransform.h>
#include <ITwinIModel.h>
#include <ITwinGeolocation.h>
#include <ITwinServerConnection.h>
#include <ITwinWebServices/ITwinWebServices.h>
#include <Material/ITwinMaterialLibrary.h>
#include <Material/ITwinTextureLoadingUtils.h>

#include <CesiumRuntime.h>
#include <CesiumAsync/IAssetAccessor.h>
#include <CesiumAsync/IAssetResponse.h>
#include <CesiumGltfReader/GltfReader.h>

#include <ImageUtils.h>
#include <Misc/FileHelper.h>
#include <Misc/Paths.h>
#include <Misc/MessageDialog.h>
#include <Population/ITwinPopulation.h>
#include <HttpManager.h>
#include <HttpModule.h>
#include <Math/UEMathConversion.h>
#include <Engine/World.h>

#include <ITwinRuntime/Private/Compil/BeforeNonUnrealIncludes.h>
#	include <SDK/Core/Visualization/AsyncHelpers.h>
#	include <SDK/Core/Visualization/Config.h>
#	include <SDK/Core/Visualization/MaterialPersistence.h>
#	include "SDK/Core/Visualization/Timeline.h"
#	include "SDK/Core/Visualization/ScenePersistenceAPI.h"
#	include <SDK/Core/Visualization/SplinesManager.h>
#	include <SDK/Core/Visualization/KeyframeAnimation.h>
#	include <SDK/Core/Visualization/PathAnimation.h>
#	include <SDK/Core/Visualization/PopulationPersistence.h>
#	include <BeHeaders/Util/CleanUpGuard.h>
#	include <BeUtils/Gltf/GltfMaterialHelper.h>
#	include <BeUtils/Gltf/GltfMaterialTuner.h>
#	include <BeUtils/Gltf/GltfTextureHelper.h>
#	include <BeUtils/Misc/RWLock.h>
#include <ITwinRuntime/Private/Compil/AfterNonUnrealIncludes.h>


static std::string defaultSceneName = ITWIN_DEFAULT_SCENE_NAME;
namespace ITwin
{
	void ConnectLoadTexture();
	
	bool DownloadOneDecorationTexture(AdvViz::SDK::TextureKey const& texKey, TArray64<uint8>& Buffer)
	{
		using namespace AdvViz::SDK;
		BE_ASSERT(texKey.eSource == ETextureSource::Decoration);

		if (!ensure(AdvViz::SDK::GetDefaultHttp()->GetAccessToken()
				&& AITwinIModel::GetMaterialPersistenceManager()))
		{
			return false;
		}
		const std::string textureURI = AITwinIModel::GetMaterialPersistenceManager()
			->GetTextureURL(texKey.id, ETextureSource::Decoration);
		return BeUtils::DownloadTexture(textureURI,
			AdvViz::SDK::GetDefaultHttp()->GetAccessToken()->Get(),
			getAssetAccessor(),
			getAsyncSystem(),
			[&Buffer](std::vector<uint8_t> const& TexBuffer)
		{
			if (!TexBuffer.empty()) {
				Buffer.Append(
					reinterpret_cast<const uint8*>(TexBuffer.data()),
					TexBuffer.size());
			}
			return !Buffer.IsEmpty();
		});
	}

	ITWINRUNTIME_API bool LoadTextureBuffer(AdvViz::SDK::TextureKey const& texKey,
		BeUtils::GltfMaterialHelper const& matHelper,
		BeUtils::RWLockBase const& lock,
		TArray64<uint8>& outBuffer,
		std::string& strError)
	{
		using namespace AdvViz::SDK;

		FString TexturePath;
		switch (texKey.eSource)
		{
		case ETextureSource::Library:
			TexturePath = FITwinMaterialLibrary::GetBentleyLibraryPath() / UTF8_TO_TCHAR(texKey.id.c_str());
			break;
		case ETextureSource::LocalDisk:
			TexturePath = UTF8_TO_TCHAR(texKey.id.c_str());
			break;
		case ETextureSource::ITwin:
		{
			// Textures coming from the iTwin model itself should be found in local cache.
			std::filesystem::path const& texLocalPath = matHelper.GetTextureLocalPath(texKey, lock);
			if (!texLocalPath.empty())
			{
				TexturePath = UTF8_TO_TCHAR(texLocalPath.generic_string().c_str());
			}
			break;
		}
		case ETextureSource::Decoration:
			if (!DownloadOneDecorationTexture(texKey, outBuffer))
			{
				strError = std::string("error downloading decoration texture ") + texKey.id;
				return false;
			}
			break;
		}

		if (!TexturePath.IsEmpty())
		{
			if (!FFileHelper::LoadFileToArray(outBuffer, *TexturePath))
			{
				strError = std::string("error loading file ") + TCHAR_TO_UTF8(*TexturePath);
				return false;
			}
		}
		return !outBuffer.IsEmpty();
	}

	void ConnectLoadTexture()
	{
		using namespace AdvViz::SDK;

		BeUtils::GltfMaterialTuner::ConnectLoadTextureBufferFunc(
			[](	TextureKey const& texKey,
				BeUtils::GltfMaterialHelper const& matHelper,
				BeUtils::RWLockBase const& lock,
				std::vector<std::byte>& cesiumBuffer,
				std::string& strError) -> bool
		{
			cesiumBuffer.clear();
			TArray64<uint8> Buffer;
			if (!LoadTextureBuffer(texKey, matHelper, lock, Buffer, strError))
			{
				return false;
			}
			if (!Buffer.IsEmpty())
			{
				cesiumBuffer.reserve(Buffer.Num());
				for (uint8 c : Buffer)
				{
					cesiumBuffer.push_back(static_cast<std::byte>(c));
				}
				return true;
			}
			else
			{
				return false;
			}
		});
	}
}


FDecorationAsyncIOHelper::~FDecorationAsyncIOHelper()
{
	*shouldStop = true;
	*isThisValid = false;
}

void FDecorationAsyncIOHelper::SetLoadedITwinId(const FString& ITwinId)
{
	AdvViz::SDK::Tools::GetCrashInfo()->AddInfo("ITwinId", TCHAR_TO_UTF8(*ITwinId));
	LoadedITwinId = ITwinId;
}

FString FDecorationAsyncIOHelper::GetLoadedITwinId() const
{
	return LoadedITwinId;
}

void FDecorationAsyncIOHelper::SetLoadedSceneId(const FString& InLoadedSceneId)
{
	LoadedSceneID = InLoadedSceneId;
}

void FDecorationAsyncIOHelper::SetNewScene(bool bInNewScene)
{
	bSceneIdIsForNewScene = bInNewScene;
}

void FDecorationAsyncIOHelper::RequestStop()
{
	*shouldStop = true;
}

bool FDecorationAsyncIOHelper::IsInitialized() const
{
	return (decoration && instancesManager_ && materialPersistenceMngr && splinesManager && annotationsManager && pathAnimManager && populationManager);
}

void FDecorationAsyncIOHelper::InitDecorationServiceConnection(const UWorld* WorldContextObject,
	bool bResetConfig /*= true*/,
	bool bPropagateToSceneAPI /*= false*/)
{
	using namespace AdvViz::SDK;
	// Initialize the connection to the decoration service
	if (bNeedInitConfig)
	{
		EITwinEnvironment Env = UITwinWebServices::GetDefaultEnvironment(WorldContextObject);

		// Deduce environment from current iTwin authorization, if any.
		// Note that we must use the same environment both in iTwin IMS and decoration service, as the
		// token will be validated on both sides. Therefore, it is much preferable to have a valid
		// authorization at this point...
		EITwinEnvironment const ActiveEnv = UITwinWebServices::GetActiveEnvironment();
		if (ActiveEnv != EITwinEnvironment::Invalid)
		{
			Env = ActiveEnv;
		}

		UITwinDecorationServiceSettings const* DecoSettings = GetDefault<UITwinDecorationServiceSettings>();

		Config::SConfig sconfig;

		if (DecoSettings->bUseLocalServer)
		{
			sconfig.server.server = "http://127.0.0.1";
			sconfig.server.port = DecoSettings->LocalServerPort;
			sconfig.server.urlapiprefix = "/advviz/v1";
		}
		else
		{
			if (Env == EITwinEnvironment::Prod)
			{
				sconfig.server.server = "https://itwindecoration-eus.bentley.com";
			}
			else if (Env == EITwinEnvironment::Dev)
			{
				sconfig.server.server = "https://dev-itwindecoration-eus.bentley.com";
			}
			else
			{
				sconfig.server.server = "https://qa-itwindecoration-eus.bentley.com";
			}
			sconfig.server.urlapiprefix = "/advviz/v1";

			//if (Env == EITwinEnvironment::Dev)
			//{
			//	sconfig.server.server = "https://dev-api.bentley.com";
			//}
			//else
			//{
			//	sconfig.server.server = "https://api.bentley.com";
			//}
			//sconfig.server.urlapiprefix = "/";
		}

		if (!DecoSettings->CustomServer.IsEmpty())
		{
			sconfig.server.server = TCHAR_TO_UTF8(*DecoSettings->CustomServer);
		}
		if (!DecoSettings->CustomUrlApiPrefix.IsEmpty())
		{
			sconfig.server.urlapiprefix = TCHAR_TO_UTF8(*DecoSettings->CustomUrlApiPrefix);
		}

#if WITH_TESTS
		if (MockServerPort > 0)
		{
			sconfig.server.server = "http://localhost";
			sconfig.server.port = MockServerPort;
			sconfig.server.urlapiprefix = "";
		}
#endif // WITH_TESTS

		Config::SConfig const ActualConfig = bResetConfig ? sconfig
			: Config::GetCurrent().value_or(sconfig);

		Tools::GetCrashInfo()->AddInfo("DecoService.Server", ActualConfig.server.server);
		Tools::GetCrashInfo()->AddInfo("DecoService.urlapiprefix", ActualConfig.server.urlapiprefix);

		if (bResetConfig || !Config::GetCurrent().has_value())
		{
			Config::Init(sconfig);
		}
		if (bPropagateToSceneAPI)
		{
			// Mostly used for unit tests, to ensure that Scene API requests are sent to the same server as
			// the decoration service.
			SetSceneAPIConfig(ActualConfig);
		}

		if (Env != EITwinEnvironment::Invalid)
		{
			// Share the same access token as the one used for iTwin IMS, if any.
			GetDefaultHttp()->SetAccessToken(
				AITwinServerConnection::GetAccessTokenPtrForEnv(Env));
		}
		ScenePersistenceAPI::SetDefaultHttp(GetDefaultHttp());

		// Connect the retrieval of cesium textures for Unreal packaged assets or decoration service.
		ITwin::ConnectLoadTexture();

		bNeedInitConfig = false;
	}
}

#if WITH_TESTS
void FDecorationAsyncIOHelper::SetMockServerPort(const UWorld* WorldContextObject, int InPort)
{
	const bool bChangeTestMode = (MockServerPort > 0) != (InPort > 0);
	if (MockServerPort != InPort)
	{
		MockServerPort = InPort;

		bNeedInitConfig = true;
		InitDecorationServiceConnection(WorldContextObject, true, true);
	}
}
#endif // WITH_TESTS

void FDecorationAsyncIOHelper::InitDefaultInstancesGroup(AdvViz::SDK::IInstancesGroupPtr const& defaultGroupPtr)
{
	using namespace AdvViz::SDK;
	if (defaultGroupPtr)
	{
		staticInstancesGroup = defaultGroupPtr;
	}
	else
	{
		// Create a default group for static instances (i.e. not linked to splines or animation paths).
		// This group will be used by default for all instances created without specifying a group.
		IInstancesGroup* gp = IInstancesGroup::New();
		gp->SetName(InstancesManager::DEFAULT_GROUP_NAME);
		staticInstancesGroup = AdvViz::SDK::Tools::MakeSharedLockableDataPtr<IInstancesGroup>(gp);
		instancesManager_->AddInstancesGroup(staticInstancesGroup);
		BE_LOGI("ITwinDecoration", "Added default instances group: " << gp->GetName() << " (ID: " << gp->GetId().ID() << ")");
	}
}

void FDecorationAsyncIOHelper::InitScene()
{
	using namespace AdvViz::SDK;
	scene.reset(ScenePersistenceAPI::New());
}

void FDecorationAsyncIOHelper::InitDecorationService(UWorld* WorldContextObject, bool bResetConfig /*= true*/)
{
	using namespace AdvViz::SDK;
	if (decoration && instancesManager_ && materialPersistenceMngr && splinesManager && annotationsManager && pathAnimManager && populationManager)
	{
		// Already done.
		return;
	}
	InitDecorationServiceConnection(WorldContextObject, bResetConfig);

	decoration.reset(IDecoration::New());
	decorationITwin = std::make_shared<FString>();
	bFreezeDecoGCS = false;
	FITwinMathConversion::transform_.reset();
	ScenePersistenceAPI::ResetCameraHandedness();

	IInstance::SetNewFct([]() {
		return static_cast<IInstance*>(new FITwinInstance());
		});

	instancesManager_.reset(IInstancesManager::New());

	// Material persistence is managed by the decoration service, except for the (packaged) Material Library
	materialPersistenceMngr = std::make_shared<MaterialPersistenceManager>();
	FString const MaterialLibraryPath = FITwinMaterialLibrary::GetBentleyLibraryPath();
	materialPersistenceMngr->SetMaterialLibraryDirectory(TCHAR_TO_UTF8(*MaterialLibraryPath));
	AITwinIModel::SetMaterialPersistenceManager(materialPersistenceMngr);

	InitScene();
	scene.reset(ScenePersistenceAPI::New());
	splinesManager.reset(ISplinesManager::New());
	annotationsManager.reset(IAnnotationsManager::New());

	pathAnimManager.reset(AdvViz::SDK::IPathAnimManager::New());
	pathAnimManager->SetInstanceManager(instancesManager_);
	pathAnimManager->SetSplinesManager(splinesManager);

	populationManager.reset(AdvViz::SDK::IPopulationManager::New());
	populationManager->SetSplinesManager(splinesManager);

	// Connect the instance manager to the spline manager, in order to be able to reload instances groups
	// linked to splines correctly.
	instancesManager_->SetSplineManager(splinesManager);
	// Connect the instance manager to the animation path manager, in order to be able to save/reload animation paths associated with instances.
	instancesManager_->SetAnimPathManager(pathAnimManager);
}

bool FDecorationAsyncIOHelper::UseGCSForCameras() const
{
	// See if the scene has the ENGAGE tag to determine if we apply GCS or not.
	// Old scenes (created before the ENGAGE tag was added) will not have it, and thus will not
	// use GCS for camera links nor key-frames.
	// For scenes created outside of ENGAGE, we will rely on the creation date (less accurate...),
	// or an hypothetic "GCS" tag.
	BE_ASSERT(!bIsLoadingScene, "loading in progress, tag and creation time not available");
	bool bUseGCSForCameras = false;
	if (scene)
	{
		if (scene->HasTag(AdvViz::SDK::ENGAGE_TAG_DISPLAY_NAME)
			|| scene->HasTag("GCS") /* also test an hypothetic GCS tag */
			)
		{
			bUseGCSForCameras = true;
		}
		else
		{
			// The creation time is not a good indicator, as users could continue to use an
			// old version of Engage to create a scene, so we will take a reasonable date (June 2027).
			std::string const creationTime = scene->GetCreationTime();
			constexpr std::string_view kGcsCutoff = "2027-06"; // ISO-8601 YYYY-MM
			bUseGCSForCameras = creationTime.size() >= kGcsCutoff.size()
				&& std::string_view(creationTime).substr(0, kGcsCutoff.size()) >= kGcsCutoff;
		}
	}
	else
	{
		// We may pass here in the plugin or Editor, when no scene is loaded yet.
		// In such case, use the default value (true) for new scenes.
		bUseGCSForCameras = true;
	}
	return bUseGCSForCameras;
}

void FDecorationAsyncIOHelper::SetDecoGeoreference(const FITwinCartographicLocation& Location)
{
	using namespace AdvViz::SDK;
	if (decoration && (!decoration->GetGCS() || !bFreezeDecoGCS))
	{
		GCS WGS8gcs = GCSTransform::GetECEFWGS84WKT();
		WGS8gcs.center[0] = Location.Latitude;
		WGS8gcs.center[1] = Location.Longitude;
		WGS8gcs.center[2] = Location.Height.value_or(0.0);
		decoration->SetGCS(WGS8gcs);
		InitDecoGeoreference();
	}
}

AdvViz::expected<void, std::string> FDecorationAsyncIOHelper::InitDecoGeoreference()
{
	using namespace AdvViz::SDK;
	FITwinMathConversion::transform_.reset();

	// Camera placements are serialized as up/direction/position: the SDK needs the handedness
	// of the GCS to rebuild the 'right' column with the same convention it was decomposed with.
	// Set on every exit path, including the "unsupported georeference" one, which installs an
	// identity (orientation-preserving) transform.
	ON_SCOPE_EXIT
	{
		auto const gcsTransform = decoration ? decoration->GetGCSTransform() : nullptr;
		ScenePersistenceAPI::SetCameraHandedness(
			gcsTransform ? gcsTransform->GetHandedness() : 1.0);
		// Links parsed before the georeference existed may carry unresolved camera bases.
		if (scene)
			scene->ResolvePendingCameraBases();
	};

	if (decoration && decoration->GetGCS())
	{
		const std::string& wkt = decoration->GetGCS()->wkt;
		//Check if it is WGS84
		if (decoration->GetGCS()->wkt.find("WGS 84 (G2296)") == std::string::npos) // not WGS84
		{
			// use default identity transformation
			auto prevNew = IGCSTransform::GetNewFct();
			IGCSTransform::SetNewFct([]() {
				return static_cast<IGCSTransform*>(new GCSTransform()); //use default identity transform
				});
			IGCSTransformPtr UnrealDecorationGCSTransform(IGCSTransform::New());
			decoration->SetGCSTransform(UnrealDecorationGCSTransform);
			IGCSTransform::SetNewFct(prevNew);
			FITwinMathConversion::transform_ = decoration->GetGCSTransform();

			return AdvViz::make_unexpected("Only WGS84 georeference is supported for now.");
		}

		double3 latLonHeightDeg = decoration->GetGCS()->center;
		auto prevNew = IGCSTransform::GetNewFct();
		IGCSTransform::SetNewFct([]() {
			return static_cast<IGCSTransform*>(new FUnrealDecorationGCSTransform());
			});
		// Create the transform between Unreal coordinates (East, North, Up) and ECEF.
		IGCSTransformPtr UnrealDecorationGCSTransform(IGCSTransform::New());
		// Apply the fixed composition matrix to the transform, except for old scenes.
		static_cast<FUnrealDecorationGCSTransform*>(UnrealDecorationGCSTransform.get())
			->Init(latLonHeightDeg, UseFixedGCSCompositionMatrix());
		decoration->SetGCSTransform(UnrealDecorationGCSTransform);
		IGCSTransform::SetNewFct(prevNew);
		FITwinMathConversion::transform_ = decoration->GetGCSTransform();
	}

	return {};
}


void FDecorationAsyncIOHelper::AsyncRefreshLinks(LoadCallback&& InCallback)
{
	if (scene)
	{
		auto SThis = shared_from_this();
		scene->AsyncRefreshLinks([SThis, Callback = std::move(InCallback)](AdvViz::expected<void, std::string> const& exp)
		{
			SThis->PostLoadSceneFromServer();
			if (Callback)
				Callback(exp);
		});
	}
	else if (InCallback)
	{
		AdvViz::expected<void, std::string> ret;
		if (scene)
		{
			// No error here: the refresh has been skipped to optimize scene loading.
		}
		else
		{
			ret = AdvViz::make_unexpected("Refresh links error: scene not set");
		}
		InCallback(ret);
	}
}

bool FDecorationAsyncIOHelper::LoadITwinDecoration(std::string& OutError)
{
	static std::mutex loadDecorationMutex;
	std::lock_guard<std::mutex> lock(loadDecorationMutex);
	if (!decoration)
	{
		BE_ISSUE("InitDecorationService must be called before, in game thread");
		OutError = "missing initialization";
		return false;
	}
	if (LoadedITwinId.IsEmpty())
	{
		OutError = "missing iTwin ID";
		return false;
	}
	if (decoration
		&& !decoration->GetId().empty()
		&& decorationITwin
		&& *decorationITwin == LoadedITwinId)
	{
		// Decoration already loaded for current iTwin => nothing to do.
		return true;
	}

	decorationIsLinked = false;
	for (auto link : scene->GetLinks())
	{
		if (link->GetType() == "decoration")
		{
			decoration.reset(AdvViz::SDK::IDecoration::New());
			decoration->Get(link->GetRef());
			// If no georeference is defined in the decoration, we create a default one
			if (!decoration->GetGCS() || decoration->GetGCS()->wkt.empty()) // for compatibility with old decorations, we set a default local georeference
			{
				const char* unrealCrsWkt = "ENGCRS[\"Local Unreal 3D Cartesian CRS (cm)\","
					"DATUM[\"Local Datum\","
					"ELLIPSOID[\"Unit Sphere\", 1, 0, LENGTHUNIT[\"centimeter\", 0.01]]],"
					"CS[Cartesian, 3],"
					"AXIS[\"X\", forward],"
					"AXIS[\"Y\", right],"
					"AXIS[\"Z\", up],"
					"LENGTHUNIT[\"centimeter\", 0.01]]";
				AdvViz::SDK::GCS gcs;
				gcs.wkt = unrealCrsWkt;
				decoration->SetGCS(gcs);
			}
			auto decoGeoref = InitDecoGeoreference();
			if (!decoGeoref)
				BE_LOGW("ITwinDecoration", "Failed to init georeference: " << decoGeoref.error());
			decorationIsLinked = true;
			// If the loaded decoration has a georeference, we should not override it afterwards.
			bFreezeDecoGCS = decoGeoref.has_value();
			break;
		}
	}
	//else keep new default decoration and do not load a old one
	std::string itwinid = TCHAR_TO_UTF8(*(LoadedITwinId));
	if (decoration->GetId().empty())
	{
		return false;
	}
	*decorationITwin = LoadedITwinId;
	BE_LOGI("ITwinDecoration", "Selected decoration " << decoration->GetId() << " for itwin " << itwinid);
	AdvViz::SDK::Tools::GetCrashInfo()->AddInfo("decorationId", (std::string)decoration->GetId());

	return true;
}

bool FDecorationAsyncIOHelper::LoadDecorationOrFinish(std::function<void(AdvViz::expected<void, std::string> const&)> const& OnFinishCallback)
{
	std::string LoadDecoError;
	if (!LoadITwinDecoration(LoadDecoError))
	{
		// When we load a new scene, it is normal not to have any decoration: this should not end in an error
		// in the logs.
		if (LoadDecoError.empty())
		{
			OnFinishCallback(AdvViz::make_unexpected(""));
		}
		else
		{
			OnFinishCallback(AdvViz::make_unexpected("Failed to load iTwin decoration: " + LoadDecoError));
		}
		return false;
	}
	return true;
}


void FDecorationAsyncIOHelper::AsyncLoadPopulations(LoadCallback OnFinishCallback)
{
	if (!instancesManager_)
	{
		BE_ISSUE("InitDecorationService must be called before, in game thread");
		OnFinishCallback(AdvViz::make_unexpected("Missing initialization (no instance manager)"));
		return;
	}

	AdvViz::SDK::Tools::TaskFinishMonitor<AdvViz::expected<void, std::string>> taskFinishMonitor(OnFinishCallback);
	auto SThis = shared_from_this();
	AsyncLoadAnimationKeyframes([SThis, OnFinishCallback](AdvViz::expected<void, std::string> const& exp) 
	{
		// Make sure the default instances group is initialized even if loading decoration or populations
		// fails.
		Be::CleanUpGuard DefaultGroupGuard([SThis]
		{
			SThis->InitDefaultInstancesGroup({});
		});

		if (!exp)
		{
			OnFinishCallback(exp);
			return;
		}
		if (!SThis->LoadDecorationOrFinish(OnFinishCallback))
		{
			return;
		}

		DefaultGroupGuard.release();

		// Warning: callbacks are not run in game thread!
		SThis->instancesManager_->AsyncLoadDataFromServer(SThis->decoration->GetId(),
			[](AdvViz::SDK::IInstancePtr&) {},
			[](AdvViz::SDK::IInstancesGroupPtr&) {},
			OnFinishCallback,
			[SThis](AdvViz::SDK::IInstancesGroupPtr const& defaultGroupPtr) {
				SThis->InitDefaultInstancesGroup(defaultGroupPtr);
			}
		);
	});
}

static const FVector g_basedPos(-14.98, 221.96, -30.0);
//Vector basedPos(-99.40f, 30.35f, -13.28);
void GeneratePaths(const std::string& itwinid, auto& animationKeyframes)
{
#if 0 //D-O-NOTC
	// Temporary
	// create animation test
	using namespace AdvViz::SDK;
	using namespace AdvViz::SDK::Tools;
	auto res = CreateAnimationKeyframe(itwinid, "animTest");

	if (res)
	{
		IAnimationKeyframePtr animationKeyframePtr = res.value();
		auto lockanimationKeyframe(animationKeyframePtr->GetAutoLock());
		auto& animationKeyframe = lockanimationKeyframe.Get();
		std::string animationKeyframeId(animationKeyframe.GetId());
		BE_ASSERT(animationKeyframeId != "");
		std::atomic<int> taskFinishedCounter = 0;
		// add characters
		if (true)
		{
			for (int k = 0; k < 1000; ++k)
			{
				auto animationKeyframeInfoPtr = animationKeyframe.AddAnimationKeyframeInfo("obj1");
				BE_ASSERT((bool)animationKeyframeInfoPtr);
				if (animationKeyframeInfoPtr)
				{
					GetTaskManager().AddTask([animationKeyframeInfoPtr, k, animationKeyframeId, &taskFinishedCounter]() {
						auto lock(animationKeyframeInfoPtr->GetAutoLock());
						auto& animationKeyframeInfo = lock.Get();
						animationKeyframeInfo.SetType("baked");
						animationKeyframeInfo.SetKeyframeInterval(0.6f);
						animationKeyframeInfo.SetStartTime(0.0f);
						animationKeyframeInfo.SetKeyframeCount(60 * 4);
						animationKeyframeInfo.SetChunkSize(60);
						std::vector<std::string> tags = { "character" };
						animationKeyframeInfo.SetTags(tags);
						animationKeyframeInfo.AsyncSave(GetDefaultHttp(),
							[animationKeyframeInfoPtr, k, animationKeyframeId, &taskFinishedCounter](const IAnimationKeyframeInfo::Id animationKeyframeInfoId)
							{
								auto lock(animationKeyframeInfoPtr->GetAutoLock());
								auto& animationKeyframeInfo = lock.Get();
								BE_ASSERT(animationKeyframeInfoId != "");
								for (int j = 0; j < 4; ++j)
								{
									auto chunkPtr = animationKeyframeInfo.CreateChunk();
									BE_ASSERT((bool)chunkPtr);
									if (chunkPtr)
									{
										GetTaskManager().AddTask([chunkPtr, j, k, animationKeyframeId, animationKeyframeInfoId, &taskFinishedCounter]() {
											auto lockChunk(chunkPtr->GetAutoLock());
											auto& chunck = lockChunk.Get();
											std::vector<float> translations; translations.reserve(3 * 60);
											std::vector<float> quats; quats.reserve(4 * 60);
											FQuat quat;
											for (unsigned i = 0; i < 60; ++i)
											{
												translations.push_back(g_basedPos.X + float(i + j * 60)); // in meters
												translations.push_back(g_basedPos.Y + k);
												translations.push_back(g_basedPos.Z);
												FVector v(0, 0, i * 6);
												quat = quat.MakeFromEuler(v);
												quats.push_back(quat.X);
												quats.push_back(quat.Y);
												quats.push_back(quat.Z);
												quats.push_back(quat.W);
											}

											chunck.SetTranslations(translations);
											chunck.SetQuaternions(quats);
											chunck.AsyncSave(GetDefaultHttp(), (const std::string&)animationKeyframeId, (const std::string&)animationKeyframeInfoId, [&taskFinishedCounter](long) {
												taskFinishedCounter++;
												});

											}, ITaskManager::EType::background);
									}
								}
							});
						});
				}
			}
		while (taskFinishedCounter != 4000)
			Sleep(10);
		}

		taskFinishedCounter = 0;
		// add vehicles
		{
			for (int k = 0; k < 1000; ++k)
			{
				auto animationKeyframeInfoPtr = animationKeyframe.AddAnimationKeyframeInfo("obj2");
				BE_ASSERT((bool)animationKeyframeInfoPtr);
				if (animationKeyframeInfoPtr)
				{
					GetTaskManager().AddTask([animationKeyframeInfoPtr, k, animationKeyframeId, &taskFinishedCounter]() {
						auto lock(animationKeyframeInfoPtr->GetAutoLock());
						auto& animationKeyframeInfo = lock.Get();
						animationKeyframeInfo.SetType("baked");
						animationKeyframeInfo.SetKeyframeInterval(0.03333f);
						animationKeyframeInfo.SetStartTime(0.0f);
						animationKeyframeInfo.SetKeyframeCount(60 * 60);
						animationKeyframeInfo.SetChunkSize(60);
						std::vector<std::string> tags = { "car" };
						animationKeyframeInfo.SetTags(tags);
						animationKeyframeInfo.AsyncSave(GetDefaultHttp(),
							[animationKeyframeInfoPtr, k, animationKeyframeId, &taskFinishedCounter](const IAnimationKeyframeInfo::Id& animationKeyframeInfoId)
							{
								auto lock(animationKeyframeInfoPtr->GetAutoLock());
								auto& animationKeyframeInfo = lock.Get();
								BE_ASSERT(animationKeyframeInfoId != "");
								float directionAngle = 2.0f * 3.1415926535898f / 1000.f;
								float sinDir = sin(directionAngle * k);
								float cosDir = cos(directionAngle * k);
								for (int j = 0; j < 60; ++j)
								{
									auto chunkPtr = animationKeyframeInfo.CreateChunk();
									BE_ASSERT((bool)chunkPtr);
									if (chunkPtr)
										GetTaskManager().AddTask([chunkPtr, j, k, cosDir, sinDir, animationKeyframeId, animationKeyframeInfoId, &taskFinishedCounter]() 
										{
											auto lockChunk(chunkPtr->GetAutoLock());
											auto& chunck = lockChunk.Get();
											std::vector<float> translations; translations.reserve(3 * 60);
											std::vector<float> quats; quats.reserve(4 * 60);
											FQuat quat;
											const float distStep = 60.0f /*km/h speed*/ * 0.277777778 /*km/h => m/s*/ * 0.03333f /*s frame delta time */; //in meters
											for (unsigned i = 0; i < 60; ++i)
											{
												translations.push_back(g_basedPos.X + float(i + j * 60) * distStep * cosDir); // in meters
												translations.push_back(g_basedPos.Y + 5.f + float(i + j * 60) * distStep * sinDir); // in meters
												translations.push_back(g_basedPos.Z + 2.0f); // in meters
												FVector v(0, 0, i * 6);
												quat = quat.MakeFromEuler(v);
												quats.push_back(quat.X);
												quats.push_back(quat.Y);
												quats.push_back(quat.Z);
												quats.push_back(quat.W);
											}

											chunck.SetTranslations(translations);
											chunck.SetQuaternions(quats);
											chunck.AsyncSave(GetDefaultHttp(), (const std::string&)animationKeyframeId, (const std::string&)animationKeyframeInfoId, [&taskFinishedCounter](long) {
												taskFinishedCounter++;
												});
										}, ITaskManager::EType::background);
								}
							});
						});
				}
			}
		}
		while (taskFinishedCounter != 60000)
		{
			//FHttpModule::Get().GetHttpManager().Flush(EHttpFlushReason::Default);
			FPlatformProcess::Sleep(0.001);
		}

		animationKeyframe.Save(AdvViz::SDK::GetDefaultHttp());
		animationKeyframes.insert(std::make_pair(animationKeyframe.GetId(), animationKeyframePtr));
	}
#endif
}

void FDecorationAsyncIOHelper::AsyncLoadAnimationKeyframes(const LoadCallback &onFinish)
{
	using namespace AdvViz::SDK;
	animationKeyframesPtr = Tools::MakeSharedLockableDataPtr<std::map<AdvViz::SDK::IAnimationKeyframe::Id, AdvViz::SDK::IAnimationKeyframePtr>>(
		new std::map<AdvViz::SDK::IAnimationKeyframe::Id, AdvViz::SDK::IAnimationKeyframePtr>());
	
	decltype(animationKeyframesPtr) animationKeyframesPtrLocal = animationKeyframesPtr;
	auto finishMonitorPtr = std::make_shared<Tools::TaskFinishMonitor<AdvViz::expected<void, std::string>>>(onFinish);

	std::string itwinid = TCHAR_TO_UTF8(*(LoadedITwinId));
	finishMonitorPtr->AddTask();
	AsyncGetITwinAnimationKeyframes(itwinid,
		[animationKeyframesPtrLocal, finishMonitorPtr](IAnimationKeyframePtr& p)
		{
			auto animationKeyframe(p->GetAutoLock());
			finishMonitorPtr->AddTask();
			animationKeyframe->AsyncLoadAnimationKeyFrameInfos(
				[](IAnimationKeyframeInfoPtr&p) {},
				[finishMonitorPtr](AdvViz::expected<void, std::string> const& ret) {
					finishMonitorPtr->TaskFinished(ret);
				});
			auto lockAnimationKeyframesPtrLocal = animationKeyframesPtrLocal->GetAutoLock();
			auto lockInfo(p->GetRAutoLock());
			lockAnimationKeyframesPtrLocal->insert(std::make_pair(lockInfo->GetId(), p));
		},
		[finishMonitorPtr](AdvViz::expected<void, std::string> const& ret)
		{
			finishMonitorPtr->TaskFinished(ret);
		}
	);

#if 0 //D-O-NOTC
	// Temporary
	// create animation test
	if (animationKeyframes.empty())
		GeneratePaths(itwinid, animationKeyframes);
#endif
}

void FDecorationAsyncIOHelper::AsyncLoadMaterials(
	TMap<FString, TWeakObjectPtr<AITwinIModel>> && idToIModel,
	LoadCallback OnFinishCallback,
	std::set<std::string> const& specificModels /*= {}*/)
{
	if (!materialPersistenceMngr)
	{
		BE_ISSUE("InitDecorationService must be called before, in game thread");
		OnFinishCallback(AdvViz::make_unexpected("Missing initialization (no material manager)"));
		return;
	}

	for (auto const& [strIModelId, _] : idToIModel)
	{
		std::string const iModelId = TCHAR_TO_UTF8(*strIModelId);
		materialPersistenceMngr->SetLoadedModel(iModelId, false);
	}

	// Load material customizations from the Decoration Service
	if (!LoadDecorationOrFinish(OnFinishCallback))
	{
		return;
	}

	auto materialPersistenceMngrPtr = materialPersistenceMngr;
	materialPersistenceMngr->AsyncLoadDataFromServer(decoration->GetId(), 
		[OnFinishCallback,
		 materialPersistenceMngrPtr,
		 idToIModel = std::move(idToIModel)](AdvViz::expected<void, std::string> const& exp, AdvViz::SDK::TextureUsageMap const& TextureUsageMap)
		{
			if (!exp)
			{
				OnFinishCallback(exp);
				return;
			}
			std::map<std::string, AITwinIModel::GltfMaterialHelperPtr> imodelToMatHelper;
			for (auto const& [strIModelId, pImodel] : idToIModel)
			{
				if (pImodel.IsValid())
				{
					auto MaterialHelperPtr = pImodel->GetGltfMaterialHelper();
					if (ensure(MaterialHelperPtr))
					{
						// Dispatch texture usage for the imodel.
						BeUtils::WLock Lock(MaterialHelperPtr->GetMutex());
						MaterialHelperPtr->AppendTextureUsageMap(TextureUsageMap, Lock);
					}
					imodelToMatHelper.emplace(TCHAR_TO_UTF8(*strIModelId), MaterialHelperPtr);
				}
			}

			if (!ITwin::ResolveDecorationTextures(*materialPersistenceMngrPtr,
				materialPersistenceMngrPtr->GetDecorationTexturesByIModel(),
				imodelToMatHelper))
			{
				OnFinishCallback(AdvViz::make_unexpected("Failed to resolve decoration textures"));
				return;
			}

			// Mark iModels just loaded in the manager, now that the *whole* process (including texture resolution)
			// is done.
			for (auto const& [iModelId, _] : imodelToMatHelper)
			{
				materialPersistenceMngrPtr->SetLoadedModel(iModelId, true);
			}

			OnFinishCallback(exp);
		}, specificModels);
}

namespace Detail
{

// Scoped W-Lock doing nothing if a lock is provided from outside
struct [[nodiscard]] OptionalWLock
{
	OptionalWLock(BeUtils::GltfMaterialHelper& MatHelper, BeUtils::WLock const* pLock = nullptr)
		: ExternalLock(pLock)
	{
		if (ExternalLock)
		{
			BE_ASSERT(ExternalLock->mutex() == &MatHelper.GetMutex());
		}
		else
		{
			LocalLock.emplace(MatHelper.GetMutex());
		}
	}

	BeUtils::WLock const& GetLock() const {
		BE_ASSERT(ExternalLock || LocalLock);
		return ExternalLock ? *ExternalLock : *LocalLock;
	}

	BeUtils::WLock const* const ExternalLock = nullptr;
	std::optional<BeUtils::WLock> LocalLock;
};


void ResolveTexturesMatchingSource(
	AdvViz::SDK::ETextureSource TexSource,
	AdvViz::SDK::MaterialPersistenceManager& matPersistenceMngr,
	AdvViz::SDK::PerIModelTextureSet const& perModelTextures,
	std::map<std::string, AITwinIModel::GltfMaterialHelperPtr> const& imodelToMatHelper,
	BeUtils::WLock const* pLock = nullptr)
{
	if (!ensure(AdvViz::SDK::GetDefaultHttp()->GetAccessToken()))
	{
		return;
	}
	return BeUtils::ResolveTexturesMatchingSource(
		TexSource, matPersistenceMngr, perModelTextures, imodelToMatHelper,
		AdvViz::SDK::GetDefaultHttp()->GetAccessToken()->Get(),
		getAssetAccessor(), getAsyncSystem(), pLock);
}

size_t ResolveTexturesLocatedOnDisk(
	std::unordered_map<AdvViz::SDK::TextureKey, std::string> const& LocalTextures,
	AITwinIModel::GltfMaterialHelperPtr gltfMatHelper,
	std::filesystem::path const& textureDir,
	BeUtils::WLock const* pLock = nullptr)
{
	size_t numResolvedTextures = 0;
	// Remark: following merge with Cesium 2.14.1, we no longer use #resolveExternalData for local textures
	// (using the file:/// protocol): it does not work at all in packaged version...
	std::vector<CesiumGltf::Image> cesiumImages;
	cesiumImages.resize(LocalTextures.size());
	size_t imgIndex = 0;
	TArray64<uint8> Buffer;
	std::vector<std::byte> cesiumBuffer;
	for (auto const& [_, basename] : LocalTextures)
	{
		auto const StrFSPath = (textureDir / basename).generic_string();
		FString const TexturePath = UTF8_TO_TCHAR(StrFSPath.c_str());
		Buffer.Empty();
		cesiumBuffer.clear();
		if (FFileHelper::LoadFileToArray(Buffer, *TexturePath))
		{
			std::byte const* srcAsByte = reinterpret_cast<std::byte const*>(Buffer.GetData());
			cesiumBuffer.insert(cesiumBuffer.end(), srcAsByte, srcAsByte + Buffer.Num());

			auto loadResult = BeUtils::GltfMaterialTuner::LoadImageCesium(cesiumImages[imgIndex],
				cesiumBuffer, basename);
			if (!loadResult)
			{
				BE_LOGE("ITwinDecoration", "Could not load Cesium image '" << basename
					<< "' - error: " << loadResult.error().message);
			}
			else
			{
				numResolvedTextures++;
			}
		}
		imgIndex++;
	}
	// Dispatch the read images.
	{
		OptionalWLock OptLock(*gltfMatHelper, pLock);
		auto const& lock = OptLock.GetLock();

		imgIndex = 0;

		// for custom material library, we will also store the full path of textures so that the image widget
		// can handle them without having to make a special case.
		const bool bStoreLocalPaths = textureDir.empty();
		std::optional<std::filesystem::path> pathOnDiskOpt;

		for (auto const& [texKey, texPath] : LocalTextures)
		{
			if (bStoreLocalPaths) // in this context, the paths are absolute
				pathOnDiskOpt = texPath;
			gltfMatHelper->StoreCesiumImage(texKey,
				std::move(cesiumImages[imgIndex]),
				lock,
				std::nullopt,
				pathOnDiskOpt);
			imgIndex++;
		}
	}
	return numResolvedTextures;
}

}

bool ITwin::ResolveDecorationTextures(
	AdvViz::SDK::MaterialPersistenceManager& matPersistenceMngr,
	AdvViz::SDK::PerIModelTextureSet const& perModelTextures,
	std::map<std::string, AITwinIModel::GltfMaterialHelperPtr> const& imodelToMatHelper,
	bool bResolveLocalDiskTextures /*= false*/,
	BeUtils::WLock const* pLock /*= nullptr*/)
{
	// Following merge with cesium-unreal v2.14.1, we need to provide a valid base URL to
	// #resolveExternalData, so as a quick fix I am now downloading Decoration and Library textures
	// separately (and will ask cesium team whether the new behavior of
	// Uri::resolve("", "https://toto.com", true) should really be just "toto.com" as it is now...)
	Detail::ResolveTexturesMatchingSource(AdvViz::SDK::ETextureSource::Decoration,
		matPersistenceMngr,
		perModelTextures,
		imodelToMatHelper,
		pLock);

	// For the Material Library (local files which are packaged in Carrot context), we no longer use
	// #resolveExternalData - also since v2.14.1, which broke this case as well, but only in packaged mode.
	FString const MaterialLibraryPath = FITwinMaterialLibrary::GetBentleyLibraryPath();
	std::filesystem::path const MatLibraryDir = TCHAR_TO_UTF8(*MaterialLibraryPath);
	for (auto const& [imodelid, textureSet] : perModelTextures)
	{
		auto itMatHelper = imodelToMatHelper.find(imodelid);
		if (itMatHelper == imodelToMatHelper.end())
			continue;
		auto glTFMatHelper = itMatHelper->second;
		if (!glTFMatHelper)
			continue;
		std::unordered_map<AdvViz::SDK::TextureKey, std::string> MatLibraryTexMap;
		std::unordered_map<AdvViz::SDK::TextureKey, std::string> LocalDiskTexMap;
		for (auto const& texKey : textureSet)
		{
			if (texKey.eSource == AdvViz::SDK::ETextureSource::Library)
			{
				MatLibraryTexMap.emplace(texKey, texKey.id);
			}
			else if (bResolveLocalDiskTextures
				&& texKey.eSource == AdvViz::SDK::ETextureSource::LocalDisk)
			{
#ifndef RELEASE_CONFIG
				const std::filesystem::path texPath(texKey.id);
				BE_ASSERT(texPath.is_absolute(), texPath);
#endif
				LocalDiskTexMap.emplace(texKey, texKey.id);
			}
		}
		Detail::ResolveTexturesLocatedOnDisk(MatLibraryTexMap, glTFMatHelper,
			MatLibraryDir, pLock);

		if (bResolveLocalDiskTextures)
		{
			Detail::ResolveTexturesLocatedOnDisk(LocalDiskTexMap, glTFMatHelper,
				{}, pLock);
		}
	}
	return true;
}

UTexture2D* ITwin::ResolveAsUnrealTexture(
	BeUtils::GltfMaterialHelper& GltfMatHelper,
	std::string const& TextureId,
	AdvViz::SDK::ETextureSource eSource)
{
	TArray64<uint8> Buffer;
	std::string strError;
	BeUtils::RLock lock(GltfMatHelper.GetMutex());
	if (!LoadTextureBuffer(AdvViz::SDK::TextureKey{ TextureId, eSource },
		GltfMatHelper, lock, Buffer, strError))
	{
		BE_LOGE("ITwinDecoration", "Could not load buffer for texture " << TextureId << ": " << strError);
		return nullptr;
	}
	return FImageUtils::ImportBufferAsTexture2D(Buffer);
}

size_t ITwin::ResolveITwinTextures(
	std::unordered_map<AdvViz::SDK::TextureKey,
	std::string> const& iTwinTextures,
	AITwinIModel::GltfMaterialHelperPtr GltfMatHelper,
	std::filesystem::path const& TextureDir,
	BeUtils::WLock const* pLock /*= nullptr*/)
{
	return Detail::ResolveTexturesLocatedOnDisk(iTwinTextures, GltfMatHelper, TextureDir, pLock);
}

namespace
{
	template <class TManager>
	inline void TAsyncSaveDecorationPart(
		std::shared_ptr<TManager> const& Manager,
		std::string const& DecorationId,
		std::shared_ptr<AdvViz::SDK::AsyncRequestGroupCallback> CallbackPtr)
	{
		CallbackPtr->AddRequestToWait();

		Manager->AsyncSaveDataOnServer(DecorationId,
			[CallbackPtr](bool bSuccess) { CallbackPtr->OnRequestDone(bSuccess); });
	}

	// Save a first data type if needed, and *then* save something else (depending on 1st one)
	template <class TManager>
	inline void TAsyncSaveDecorationPartThen(
		std::shared_ptr<TManager> const& Manager,
		bool bNeedSave,
		std::string const& DecorationId,
		std::shared_ptr<AdvViz::SDK::AsyncRequestGroupCallback> CallbackPtr,
		std::function<void(bool)>&& OnDataSavedFunc)
	{
		if (bNeedSave)
		{
			CallbackPtr->AddRequestToWait();
			Manager->AsyncSaveDataOnServer(DecorationId,
				[CallbackPtr, NextSaveFunc = std::move(OnDataSavedFunc)](bool bSuccess)
			{
				if (!CallbackPtr->IsValid())
					return;
				NextSaveFunc(bSuccess);
				CallbackPtr->OnRequestDone(bSuccess);
			});
		}
		else
		{
			// Directly save next data type.
			OnDataSavedFunc(true);
		}
	}

}

struct FDecorationAsyncIOHelper::SDecorationPartsToSave
{
	bool bSaveInstances = false;
	bool bSaveMaterials = false;
	bool bSaveSplines = false;
	bool bSaveAnnotations = false;
	bool bSaveAnimPaths = false;
	bool bSavePopulations = false;

	inline bool IsEmpty() const {
		return !bSaveInstances
			&& !bSaveMaterials
			&& !bSaveSplines
			&& !bSaveAnnotations
			&& !bSaveAnimPaths
			&& !bSavePopulations;
	}
};

FDecorationAsyncIOHelper::SDecorationPartsToSave
FDecorationAsyncIOHelper::GetDecorationPartsToSave() const
{
	return SDecorationPartsToSave {
		.bSaveInstances = instancesManager_ && instancesManager_->HasInstancesToSave(),
		.bSaveMaterials = materialPersistenceMngr && materialPersistenceMngr->NeedUpdateDB(),
		.bSaveSplines = splinesManager && splinesManager->HasSplinesToSave(),
		.bSaveAnnotations = annotationsManager && annotationsManager->HasAnnotationToSave(),
		.bSaveAnimPaths = pathAnimManager && pathAnimManager->HasAnimPathsToSave(),
		.bSavePopulations = populationManager && populationManager->HasPopulationsToSave()
	};
}

bool FDecorationAsyncIOHelper::AsyncCreateDecorationThen(
	std::shared_ptr<AdvViz::SDK::AsyncRequestGroupCallback> CallbackPtr,
	std::function<void(bool)>&& OnDecorationCreatedFunc)
{
	if (LoadedITwinId.IsEmpty() || !decoration)
	{
		OnDecorationCreatedFunc(false);
		return false;
	}
	std::string const ITwinid = TCHAR_TO_UTF8(*(LoadedITwinId));

	// Create decoration if needed (asynchronous)
	if (decoration->GetId().empty())
	{
		CallbackPtr->AddRequestToWait();
		decoration->AsyncCreate("Decoration", ITwinid,
			[ptrStop = this->shouldStop, this,
			 ITwinid, CallbackPtr,
			 NextSaveFunc = std::move(OnDecorationCreatedFunc)](bool bSuccess)
		{
			if (!CallbackPtr->IsValid())
				return;

			if (*ptrStop)
			{
				BE_LOGI("ITwinDecoration", "aborted save decoration task for iTwin " << ITwinid);
				return;
			}

			if (decoration->GetId().empty())
			{
				BE_LOGE("ITwinDecoration", "No decoration created for iTwin " << ITwinid);
				bSuccess = false;
			}

			NextSaveFunc(bSuccess);

			CallbackPtr->OnRequestDone(bSuccess);
		});
	}
	else
	{
		// Decoration already existing => save decoration data at once.
		OnDecorationCreatedFunc(true);
	}
	return true;
}

bool FDecorationAsyncIOHelper::AsyncSaveDecorationToServer(
	std::shared_ptr<AdvViz::SDK::AsyncRequestGroupCallback> CallbackPtr)
{
	SDecorationPartsToSave const PartsToSave = GetDecorationPartsToSave();
	if (PartsToSave.IsEmpty())
	{
		// Nothing to save.
		return false;
	}
	return AsyncCreateDecorationThen(CallbackPtr,
		[=,this, ptrStop = this->shouldStop](bool bSuccess)
	{
		if (*ptrStop || !CallbackPtr->IsValid())
			return;
		if (bSuccess)
			DoAsyncSaveDecorationToServer(PartsToSave, CallbackPtr);
	});
}

bool FDecorationAsyncIOHelper::DoAsyncSaveDecorationToServer(
	SDecorationPartsToSave const& WhatToSave,
	std::shared_ptr<AdvViz::SDK::AsyncRequestGroupCallback> CallbackPtr)
{
	if (!decoration)
	{
		BE_ISSUE("no decoration");
		return false;
	}

	std::string const DecorationId = decoration->GetId();
	std::string const ITwinid = TCHAR_TO_UTF8(*(LoadedITwinId));

	BE_LOGI("ITwinDecoration", "Saving decoration " << DecorationId
		<< " for itwin " << ITwinid << "...");

	using namespace AdvViz::SDK;

	// Splines should now be saved *before* instances, as some instance groups may reference the spline
	// they were created from, and thus they need to know their identifier on the server to save the
	// information correctly.
	// For the same reason, animation paths should be saved *after* the splines and *before* the instances.
	TAsyncSaveDecorationPartThen(splinesManager, WhatToSave.bSaveSplines, DecorationId, CallbackPtr,
		[=, this, ptrStop = this->shouldStop](bool bSuccess) {
		if (*ptrStop)
			return;
		TAsyncSaveDecorationPartThen(pathAnimManager, WhatToSave.bSaveAnimPaths, DecorationId, CallbackPtr,
			[=, this, ptrStop = this->shouldStop](bool bSuccess) {
			if (*ptrStop)
				return;
			TAsyncSaveDecorationPartThen(populationManager, WhatToSave.bSavePopulations, DecorationId, CallbackPtr,
				[=, this, ptrStop = ptrStop](bool bSuccess) {
				if (*ptrStop)
					return;
				TAsyncSaveDecorationPartThen(instancesManager_, WhatToSave.bSaveInstances, DecorationId, CallbackPtr,
					[](bool /*bSuccess*/) {});
				});
			});
		}
	);

	// the other data types (materials, annotations), are totally independent one another.

	if (WhatToSave.bSaveMaterials)
	{
		TAsyncSaveDecorationPart(materialPersistenceMngr, DecorationId, CallbackPtr);
	}

	if (WhatToSave.bSaveAnnotations)
	{
		TAsyncSaveDecorationPart(annotationsManager, DecorationId, CallbackPtr);
	}

	return true;
}

void FDecorationAsyncIOHelper::LoadDefaultSceneForITwin(CallbackWithBool OnFinishCallback)
{
	using namespace AdvViz::SDK;

	BE_ASSERT(bIsLoadingScene.load());

	if (LoadedITwinId.IsEmpty())
	{
		bIsLoadingScene.store(false);
		OnFinishCallback(AdvViz::make_unexpected("LoadDefaultSceneForITwin: LoadedITwinId.IsEmpty"));
		return;
	}

	std::string const itwinid = TCHAR_TO_UTF8(*(LoadedITwinId));
	std::string const sceneid = TCHAR_TO_UTF8(*(LoadedSceneID));

	auto SThis = shared_from_this();

	// Load the list of scenes for this iTwin, and pick the default one (or create a new one if none exists)
	AsyncGetITwinSceneInfos(LoadedITwinId,
		[SThis, OnFinishCallback, itwinid, sceneid](AdvViz::expected<SceneInfoVec, AdvViz::SDK::HttpError> const& ret)
	{
		ON_SCOPE_EXIT
		{
			// All treatments in this callback are synchronous, so in all paths we can mark the
			// loading as finished at the end of this callback.
			// However, we also reset this flag before calling the OnFinishCallback in some paths
			// below.
			SThis->bIsLoadingScene.store(false);
		};

		if (ret)
		{
			SceneInfoVec const& SceneInfos(*ret);

			if (SceneInfos.empty())
			{
				BE_LOGI("ITwinScene", "No scene found for iTwin " << itwinid);
				if (!sceneid.empty())
				{
					if (SThis->bSceneIdIsForNewScene)
					{
						SThis->scene->PrepareCreation(sceneid, itwinid);
					}
					else
					{
						//FMessageDialog::Open(EAppMsgCategory::Error, EAppMsgType::Ok,
						//	FText::FromString("Cannot find scene with ID " + sceneid + ", Create empty scene"),
						//	FText::FromString(""));
						BE_LOGE("ITwinScene", "Cannot find scene with ID " + sceneid + ", Create empty scene");

						SThis->scene->PrepareCreation(defaultSceneName, itwinid);
					}
				}
				else
				{
					SThis->scene->PrepareCreation(defaultSceneName, itwinid);
				}
				SThis->bIsLoadingScene.store(false);
				OnFinishCallback(false);
				return;
			}
			else
			{
				SceneInfo SelectedSceneInfo;

				if (!sceneid.empty())
				{
					if (SThis->bSceneIdIsForNewScene)
					{
						SThis->scene->PrepareCreation(sceneid, itwinid);
						SThis->bIsLoadingScene.store(false);
						OnFinishCallback(false);
						return;
					}
					else
					{
						bool found = false;
						for (auto const& Info : SceneInfos)
						{
							if (Info.id == sceneid)
							{
								SelectedSceneInfo = Info;
								found = true;
								break;
							}
						}
						if (!found)
						{
							std::string const ErrorMsg = "Cannot find scene with ID " + sceneid + ", first scene found loaded";
							FMessageDialog::Open(EAppMsgCategory::Error, EAppMsgType::Ok,
								FText::FromString(FString(ErrorMsg.c_str())),
								FText::FromString(""));
							BE_LOGE("ITwinScene", ErrorMsg);
							SelectedSceneInfo = SceneInfos[0];
						}
					}
				}
				else
				{
					bool found = false;
					// Take default scene and not a developer's scene by default
					for (auto const& Info : SceneInfos)
					{
						if (Info.displayName == defaultSceneName)
						{
							SelectedSceneInfo = Info;
							found = true;
						}
					}
					if (!found)
					{
						SelectedSceneInfo = SceneInfos[0];
					}
				}

				if (!SelectedSceneInfo.id.empty())
				{
					BE_LOGI("ITwinScene", "Loading scene '" << SelectedSceneInfo.displayName
						<< "' (ID: " << SelectedSceneInfo.id << ") for iTwin " << itwinid);

					// Make a (synchronous) request to load the scene from the server.
					bool const bSuccess = SThis->scene->Get(itwinid, SelectedSceneInfo.id);
					SThis->bIsLoadingScene.store(false);
					if (bSuccess)
					{
						SThis->PostLoadSceneFromServer(true);
					}
					OnFinishCallback(bSuccess);
				}
			}
		}
		else
		{
			SThis->bIsLoadingScene.store(false);
			int const status = ret.error().httpCode;
			if (status == 404 || status == 400)
			{
				//FMessageDialog::Open(EAppMsgCategory::Error, EAppMsgType::Ok,
				//	FText::FromString("You don't seem to have access to scene API for this ITwin. You will not be able to save the scene."),
				//	FText::FromString(""));
				BE_LOGE("ITwinScene", "No access to empty scene, Create empty scene");
				SThis->scene->PrepareCreation(defaultSceneName, itwinid);
				OnFinishCallback(AdvViz::make_unexpected("No access to scene API for this ITwin"));
				return;
			}
		}
	}, false /*executeCallbackInMainthread*/);

}

void FDecorationAsyncIOHelper::AsyncLoadScene(CallbackWithBool onFinishcallback)
{
	BE_ASSERT(!bIsLoadingScene.load(), "do not nest AsyncLoadScene");
	if (!scene)
	{
		BE_ISSUE("InitDecorationService must be called before, in game thread");
		onFinishcallback(AdvViz::make_unexpected("InitDecorationService must be called before, in game thread"));
		return;
	}
	if (LoadedITwinId.IsEmpty())
	{
		onFinishcallback(AdvViz::make_unexpected("LoadScene: LoadedITwinId.IsEmpty"));
		return;
	}
	std::string const itwinid = TCHAR_TO_UTF8(*(LoadedITwinId));

	if (scene
		&& !scene->GetId().empty()
		&& scene->GetITwinId() == itwinid)
	{
		// scene already loaded for current iTwin => nothing to do.
		onFinishcallback(true);
		return;
	}
	auto SThis = shared_from_this();
	bIsLoadingScene.store(true);
	if (LoadedSceneID.IsEmpty())
	{
		// No scene provided (happens in plugin, when decoration loading is activated).
		LoadDefaultSceneForITwin(onFinishcallback);
	}
	else
	{
		// Optimization for the (probably nominal) case when user wants to load an existing scene:
		// In this case, we first try to simply retrieve this scene from the server.
		// If it succeeds, we can skip retrieving the entire list of scenes for this iTwin, which can be
		// quite slow (depends on how many scenes exist).
		scene->AsyncGet(itwinid, TCHAR_TO_UTF8(*(LoadedSceneID)),
			[SThis, itwinid, onFinishcallback](AdvViz::expected<void, std::string> const& exp1)
			{
				bool const bIsLoadExistingSceneOK = !SThis->LoadedSceneID.IsEmpty()
					&& !SThis->bSceneIdIsForNewScene
					&& (bool)exp1;

				if (bIsLoadExistingSceneOK)
				{
					SThis->bIsLoadingScene.store(false);

					SThis->PostLoadSceneFromServer(true);

					onFinishcallback(true);
				}
				else
				{
					// The selected scene failed to load (or was not found).
					// In this case, we fallback to the default behavior of loading the default
					// scene for this iTwin.
					SThis->LoadDefaultSceneForITwin(onFinishcallback);
				}
			});
	}
}

void FDecorationAsyncIOHelper::PostLoadSceneFromServer(bool bCreateTimelineIfNeeded /*= false*/)
{
	using namespace AdvViz::SDK;

	if (!ensure(scene))
		return;

	// Resolving requires the georeference; if it is not ready yet, InitDecoGeoreference()
	// will do it. Both call sites are idempotent.
	if (ScenePersistenceAPI::IsCameraHandednessInitialized())
		scene->ResolvePendingCameraBases();

	auto linkslock = links.GetAutoLock();
	linkslock->clear();
	for (auto l : scene->GetLinks())
	{
		ITwin::ModelLink key;
		if (!ITwin::GetModelType(l->GetType(), key.first))
			continue;
		key.second = UTF8_TO_TCHAR(l->GetRef().c_str());
		(*linkslock)[key] = l;
	}
	if (bCreateTimelineIfNeeded && !scene->GetTimeline())
	{
		scene->SetTimeline(std::shared_ptr<AdvViz::SDK::ITimeline>(AdvViz::SDK::ITimeline::New()));
	}
}

void FDecorationAsyncIOHelper::OnStartSave()
{
	BE_ASSERT(!bIsLoadingScene.load());
	// Cameras, cutout, etc. are about to be saved with the current GCS used for conversions.
	// Therefore we should no longer change the GCS.
	bFreezeDecoGCS = true;
}

bool FDecorationAsyncIOHelper::AsyncSaveSceneToServer(
	std::shared_ptr<AdvViz::SDK::AsyncRequestGroupCallback> CallbackPtr)
{
	if (LoadedITwinId.IsEmpty() || !scene)
	{
		return false;
	}
	std::string const itwinid = TCHAR_TO_UTF8(*(LoadedITwinId));

	if (!decorationIsLinked && decoration && !decoration->GetId().empty())
	{
		auto nulink = scene->MakeLink();
		nulink->SetType("decoration");
		nulink->SetRef(decoration->GetId());
		scene->AddLink(nulink);
		decorationIsLinked = true;
	}
	if (scene->ShouldSave() || scene->GetId().empty())
	{
		CallbackPtr->AddRequestToWait();

		scene->SetShouldSave(true);
		scene->AsyncSave([this, CallbackPtr](bool bSuccess)
		{
			if (!CallbackPtr->IsValid())
				return;
			BE_ASSERT(IsInGameThread());
			if (!bSuccess)
			{
				FMessageDialog::Open(EAppMsgCategory::Error, EAppMsgType::Ok,
					FText::FromString("The Scene failed to save"),
					FText::FromString(""));
				BE_LOGE("ITwinScene", "The Scene failed to save");
			}
			// Clean links actually removed on the server
			auto linkslock = links.GetAutoLock();
			const auto count = std::erase_if(*linkslock, [](const auto& item) {
				auto const& [key, value] = item;
				return !value->HasDBIdentifier() && value->ShouldDelete();
			});
			CallbackPtr->OnRequestDone(bSuccess);
		});
	}

	return true;
}

bool FDecorationAsyncIOHelper::AsyncSave(std::function<void(bool)>&& onDataSavedFunc /*= {}*/)
{
	using namespace AdvViz::SDK;

	std::shared_ptr<AsyncRequestGroupCallback> CallbackPtr =
		std::make_shared<AsyncRequestGroupCallback>(
			std::move(onDataSavedFunc), isThisValid);

	bool bRequestStarted = false;
	// If the decoration does not exist yet but is to be created now, we should ensure we link it to the
	// scene, and thus the saving of the scene must be started only *after* the decoration has been created:
	if (!decorationIsLinked && decoration && decoration->GetId().empty()
		&& !GetDecorationPartsToSave().IsEmpty())
	{
		bRequestStarted = AsyncCreateDecorationThen(CallbackPtr,
			[=, this, ptrStop = this->shouldStop,
			PartsToSave = GetDecorationPartsToSave()](bool bSuccess)
		{
			if (bSuccess && !*ptrStop)
			{
				DoAsyncSaveDecorationToServer(PartsToSave, CallbackPtr);
				AsyncSaveSceneToServer(CallbackPtr);
			}
		});
	}
	else
	{
		bRequestStarted |= AsyncSaveDecorationToServer(CallbackPtr);
		bRequestStarted |= AsyncSaveSceneToServer(CallbackPtr);
	}

	CallbackPtr->OnFirstLevelRequestsRegistered();
	return bRequestStarted;
}

void FDecorationAsyncIOHelper::AsyncLoadAnnotations(LoadCallback Callback)
{
	if (!annotationsManager)
	{
		BE_ISSUE("InitDecorationService must be called before, in game thread");
		Callback(AdvViz::make_unexpected("Missing initialization (no annotation manager)"));
		return;
	}
	if (!LoadDecorationOrFinish(Callback))
	{
		return;
	}
	annotationsManager->AsyncLoadDataFromServer(decoration->GetId(),
		[](AdvViz::SDK::AnnotationPtr&){},
		Callback);
}

void FDecorationAsyncIOHelper::AsyncLoadSplines(LoadCallback Callback)
{
	if (!splinesManager)
	{
		BE_ISSUE("InitDecorationService must be called before, in game thread");
		Callback(AdvViz::make_unexpected("Missing initialization (no spline manager)"));
		return;
	}
	if (!LoadDecorationOrFinish(Callback))
	{
		return;
	}
	splinesManager->AsyncLoadDataFromServer(decoration->GetId(),
		[](AdvViz::SDK::ISplinePtr&) {},
		[](AdvViz::SDK::ISplinePointPtr&) {},
		Callback);
}

void FDecorationAsyncIOHelper::AsyncLoadPathAnimations(LoadCallback Callback)
{
	if (!pathAnimManager)
	{
		BE_ISSUE("InitDecorationService must be called before, in game thread");
		Callback(AdvViz::make_unexpected("Missing initialization (no path animator)"));
		return;
	}
	if (!LoadDecorationOrFinish(Callback))
	{
		return;
	}
	pathAnimManager->AsyncLoadDataFromServer(decoration->GetId(),
		[](AdvViz::SDK::IAnimationPathInfoPtr&) {},
		Callback);
}

FDecorationAsyncIOHelper::LinkSharedPtr FDecorationAsyncIOHelper::CreateLink(ModelIdentifier const& Key)
{
	BE_LOGI("ITwinScene", "CreateLink for model " << TCHAR_TO_UTF8(*Key.second));
	auto linkslock = links.GetAutoLock();
	auto iter = linkslock->find(Key);
	if (iter == linkslock->end())
	{
		auto link = scene->MakeLink();
		link->SetType(ITwin::ModelTypeToString(Key.first));
		link->SetRef(TCHAR_TO_UTF8(*Key.second));
		scene->AddLink(link);
		(*linkslock)[Key] = link;
		return link;
	}
	else
	{
		return iter->second;
	}
}

void FDecorationAsyncIOHelper::CreateLinkIfNeeded(ModelIdentifier const& Key,
	std::function<void(LinkSharedPtr)> const& linkInitor)
{
	auto linkslock = links.GetRAutoLock();
	auto iter = linkslock->find(Key);
	if (iter == linkslock->end())
	{
		auto sp = CreateLink(Key);
		if (sp && linkInitor)
		{
			linkInitor(sp);
		}
	}

}


std::shared_ptr<AdvViz::SDK::ISplinesManager> const& FDecorationAsyncIOHelper::GetSplinesManager()
{
	return splinesManager;
}

std::shared_ptr<AdvViz::SDK::IPathAnimManager> const& FDecorationAsyncIOHelper::GetPathAnimManager()
{
	return pathAnimManager;
}

std::shared_ptr<AdvViz::SDK::IPopulationManager> const& FDecorationAsyncIOHelper::GetPopulationManager()
{
	return populationManager;
}

void FDecorationAsyncIOHelper::AsyncLoadPopulationMetadata(LoadCallback Callback)
{
	if (!populationManager)
	{
		BE_ISSUE("InitDecorationService must be called before, in game thread");
		Callback(AdvViz::make_unexpected("Missing initialization (no population manager)"));
		return;
	}
	if (!LoadDecorationOrFinish(Callback))
	{
		return;
	}
	populationManager->AsyncLoadDataFromServer(decoration->GetId(),
		[](AdvViz::SDK::IPopulationInfoPtr&) {},
		Callback);
}

AdvViz::expected<AdvViz::SDK::ScenePtrVector, AdvViz::SDK::HttpError> FDecorationAsyncIOHelper::GetITwinScenes(const FString& iTwinid)
{
	std::string itwinid = TCHAR_TO_UTF8(*(iTwinid));
	return AdvViz::SDK::GetITwinScenesAPI(itwinid);
}

void FDecorationAsyncIOHelper::AsyncGetITwinSceneInfos(const FString& ITwinid,
	std::function<void(AdvViz::expected<SceneInfoVec, AdvViz::SDK::HttpError> const&)>&& InCallback,
	bool bExecuteCallbackInGameThread)
{
	const std::string itwinid = TCHAR_TO_UTF8(*ITwinid);

	AdvViz::SDK::Http::EAsyncCallbackExecutionMode AsyncCBExecMode =
		bExecuteCallbackInGameThread ? AdvViz::SDK::Http::EAsyncCallbackExecutionMode::GameThread
		: AdvViz::SDK::Http::EAsyncCallbackExecutionMode::Default;
	AdvViz::SDK::AsyncGetITwinSceneInfosAPI(itwinid, std::move(InCallback), AsyncCBExecMode);
}


void FDecorationAsyncIOHelper::RegisterWaitableLoadEvent(WaitableLoadEventUPtr&& LoadEventPtr)
{
	BeUtils::WLock WLock(WaitableLoadEventsMutex);
	WaitableLoadEvents.emplace_back(std::move(LoadEventPtr));
}

bool FDecorationAsyncIOHelper::ShouldWaitForLoadEvent(bool bLogInfo /*= false*/) const
{
	BeUtils::RLock RLock(WaitableLoadEventsMutex);
	for (auto const& EventPtr : WaitableLoadEvents)
	{
		if (EventPtr->ShouldWait())
		{
			if (bLogInfo)
			{
				BE_LOGI("ITwinDecoration", "Waiting for load event: " << EventPtr->Describe() << "...");
			}
			return true;
		}
	}
	return false;
}

void FDecorationAsyncIOHelper::ResetWaitableLoadEvents()
{
	BeUtils::WLock WLock(WaitableLoadEventsMutex);
	WaitableLoadEvents.clear();
}

void FDecorationAsyncIOHelper::WaitForExternalLoadEvents(int MaxSecondsToWait)
{
	int32 ElapsedSec = 0;
	while (ShouldWaitForLoadEvent() && ElapsedSec < MaxSecondsToWait)
	{
		FPlatformProcess::Sleep(1.f);
		ElapsedSec++;
	}
	if (ShouldWaitForLoadEvent(/*bLogInfo*/true))
	{
		BE_LOGW("ITwinDecoration", "Additional requests taking more than "
			<< MaxSecondsToWait << " seconds - continue scene loading");
	}
	ResetWaitableLoadEvents();
}
