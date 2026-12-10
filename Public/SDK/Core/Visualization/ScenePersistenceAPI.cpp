/*--------------------------------------------------------------------------------------+
|
|     $Source: ScenePersistenceAPI.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

#include "ScenePersistenceAPI.h"
#include "SceneAPICameraUtils.h"
#include "Config.h"
#include "Core/Singleton/singleton.h"
#include "Core/Network/HttpGetWithLink.h"
#include "AsyncHelpers.h"
#include "AsyncHttp.inl"
#include <regex>
#include <chrono>

namespace AdvViz::SDK {

	static std::string SceneAPIGuidtoDSID(const std::string& guid)
	{
		if (guid.size() < 28)
		{
			BE_ISSUE("Unexpected size from SceneAPI Guid", guid);
			return "";
		}
		return guid.substr(0, 8) + guid.substr(9, 4) + guid.substr(14, 4) + guid.substr(19, 4) + guid.substr(24, 4);
	}
	static std::string toLower(std::string data)
	{
		 std::transform(data.begin(), data.end(), data.begin(),
			[](unsigned char c) { return std::tolower(c); });
		 return data;
	}

	namespace SceneAPIDetails
	{
		struct SJsonTag
		{
			std::string id;
			std::string displayName;
		};

		// Known as scene in apis/scenes/operations/get-scene/
		struct SJsonScene
		{
			std::string id;
			std::string displayName;
			std::string iTwinId;
			std::optional<std::string> creationTime;
			std::optional<std::string> lastModified;
			std::optional<std::vector<SJsonTag>> tags;
		};

		struct SJsonScheduleSimulation
		{
			std::string timelineId;
			int64_t timePoint = 0;
		};
		struct SJSonAtmosphere
		{
			double sunAzimuth = 0;
			double sunPitch = 0;
			double heliodonLongitude = 0;
			double heliodonLatitude = 0;
			std::string heliodonDate;
			double weather = 0;
			double windOrientation = 0;
			double windForce = 0;
			double fog = 0;
			double exposure = 0;
			bool useHeliodon = true;
			std::optional<std::string> HDRIImage;
			std::optional<double> HDRIZRotation;
			std::optional<double> sunIntensity;
		};
		struct SJsonSettings
		{
			SJSonAtmosphere atmosphere;
		};
		struct SJsonFrameData
		{
			SJsonCamera camera;
			std::optional <SJsonSettings> settings;
			std::optional<SJsonScheduleSimulation> schedule;
		};
		struct SJsonFrameCameraData
		{
			std::vector<double> input;
			std::vector<SJsonFrameData> output;
			std::optional< std::string> name;
		};

		struct SJsonClippingPolygon
		{
			std::vector<JsonVector> positions;
		};
		struct SJsonClippingPlane
		{
			JsonVector normal;
			double distance = 0.;
		};
		struct SJsonClippingBox
		{
			JsonVector center;
			JsonVector halfExtents;
			std::optional<SJsonQuaternion> rotation;
		};
		struct SJsonCutout
		{
			std::string cutoutType;
			std::optional<bool> enabled;
			std::optional<bool> inverse;
			std::optional< std::array<double, 16> > transformFromClip;
			std::optional< std::array<double, 16> > transformToClip;
			std::optional<std::vector<SJsonClippingPolygon>> polygons;
			std::optional<SJsonClippingPlane> plane;
			std::optional<SJsonClippingBox> box;
		};
		struct SJsonCutoutInfo
		{
			SJsonCutout cutout;
			std::vector<std::string> appliesTo;
		};

		struct ObjectData
		{
			std::optional<bool> visible; //obsolete
			rfl::Rename<"class", std::optional<std::string>> type;
			std::optional<std::string> repositoryId;
			std::optional<std::string> id;
			std::optional<std::string> name;
			std::optional<double> quality;
			std::optional<JsonVector> up;
			std::optional<JsonVector> direction;
			std::optional<JsonVector> position;
			std::optional< std::array<double, 16> > ecefTransform;
			std::optional< std::vector<double> > adjustment;
			std::optional<SJSonAtmosphere> atmosphere;
			std::optional<std::string> decorationId;
			std::optional<std::vector<std::string>> animations;
			std::optional< std::vector<double>> input;
			std::optional< std::vector<SJsonFrameData>> output;
			std::optional<SJsonCutout> cutout;
			std::optional<std::vector<std::string>> appliesTo;
		};
		struct JsonObjectWithId
		{
			std::string id;
			std::string kind;
			std::optional<ObjectData> data;
			std::optional<std::string> displayName;
			std::optional<std::string> relatedId;
			std::optional<bool> visible;
		};
		using SceneAPILinks = ITwinAPI::SLinks;
		struct SJsonOut
		{
			std::optional<std::vector<JsonObjectWithId>> objects;
			std::optional<SceneAPILinks> _links;
		};

		struct SJSonGCS
		{
			std::string wkt;
			std::array<float, 3> center = { 0.f, 0.f, 0.f };
		};

		struct LinkData
		{
			std::string type;
			std::string ref;
			std::optional < std::string > name;
			std::optional<SJSonGCS> gcs;
			std::optional<bool> visibility;
			std::optional<double> quality;
			std::optional< std::array<double, 12> > transform;
			//! Camera links loaded from a View3d whose ecefTransform is identity/absent carry
			//! their placement as vectors. The 'right' column cannot be rebuilt at parse time,
			//! because the georeference (and thus the handedness) is not known yet: it is
			//! resolved on first access to the transform.
			std::optional<CameraBasis> pendingCameraBasis;

			std::optional<double> fov; // in radians
			std::optional<double> aspectRatio;
			// Set for links that are resources in the repository (iModels, reality data, etc.).
			// Those links are sometimes excluded from saving here, when the are saved by the
			// iTwin Studio typically (see boolean enableExportOfResources).
			std::optional<LinkAPI::RepositoryResourceInfo> repositoryResourceInfo;
		};

		static std::atomic<double> defaultCameraAspectRatio{ 16.0 / 9.0 };

		//! Handedness of the client -> ECEF map currently in use (see
		//! IGCSTransform::GetHandedness). Camera placements are serialized as
		//! up/direction/position, so the 'right' column must be rebuilt with the same
		//! convention it was decomposed with.
		//! 0 means "not initialized yet" (see ScenePersistenceAPI::SetCameraHandedness).
		static std::atomic<double> cameraHandedness{ 0.0 };

	} // SceneAPIDetails


	//! Returns the default heliodon date in ISO 8601 format (UTC) with the hour set to 12:00.
	static std::string GetDefaultHeliodonDate()
	{
		// Format today time as ISO 8601 (UTC)
		// For the hour, we use 12:00 to avoid having a too dark scene at night when loading
		// a new scene.
		using namespace std::chrono;
		zoned_time local_now{ current_zone(), system_clock::now() };

		return std::format("{:%Y-%m-%dT12:00:00Z}", local_now);
	}


	struct LinkAPI::Impl final : SavableItemWithID
	{
		using SJSonGCS = SceneAPIDetails::SJSonGCS;
		using Link = SceneAPIDetails::LinkData;

		bool shouldDelete_ = false;
		Link link_;
		std::string sublinkId_ = "";
		std::shared_ptr<AdvViz::SDK::LinkAPI> parentLink_;


		void SetType(const std::string& value)
		{
			if (link_.type != value)
			{
				link_.type = value;
				// Set the respository resource flag for iModel and RealityData types, which are
				// typically managed by the iTwin Studio. Note that we do *not* reset this flag for
				// other types, because we don't know the exhaustive list (we found "Cesium" and
				// "Google" in some scenes, and this will probably evolve in the future).
				if (!link_.repositoryResourceInfo.has_value()
					&& (value == "iModel" || value == "RealityData"))
				{
					// Set the repository resource info for the types we know are repository
					// resources.
					RepositoryResourceInfo info;
					if (value == "iModel")
					{
						info.repositoryId = "imodels";
						info.strClass = "iModels";
					}
					else if (value == "RealityData")
					{
						info.repositoryId = "realitydata";
						info.strClass = "RealityData";
					}
					SetRepositoryResourceInfo(info);
				}

				InvalidateDB();
			}
		}

		void SetRepositoryResourceInfo(RepositoryResourceInfo const& value)
		{
			link_.repositoryResourceInfo = value;
			// Do not invalidate the DB here, as this property is constant.
		}

		void SetRef(const std::string& value)
		{
			if (link_.ref != value)
			{
				link_.ref = value;
				InvalidateDB();
			}
		}

		void SetName(const std::string& value)
		{
			if (!link_.name.has_value() || link_.name.value() != value)
			{
				link_.name = value;
				InvalidateDB();
			}
		}

		void SetGCS(const std::string& v1, const std::array<float, 3>& v2)
		{
			SJSonGCS value{ .wkt = v1, .center = v2 };
			if (!link_.gcs.has_value() || value.wkt != link_.gcs->wkt || value.center != link_.gcs->center)
			{
				link_.gcs = value;
				InvalidateDB();
			}
		}

		void SetVisibility(bool v)
		{
			if (!link_.visibility.has_value() || link_.visibility.value() != v)
			{
				link_.visibility = v;
				InvalidateDB();
			}
		}

		void SetQuality(double v)
		{
			if (!link_.quality.has_value() || link_.quality.value() != v)
			{
				link_.quality = v;
				InvalidateDB();
			}
		}

		void SetFov(double v)
		{
			if (!link_.fov.has_value() || link_.fov.value() != v)
			{
				link_.fov = v;
				InvalidateDB();
			}
		}

		void SetAspectRatio(double v)
		{
			if (!link_.aspectRatio.has_value() || link_.aspectRatio.value() != v)
			{
				link_.aspectRatio = v;
				InvalidateDB();
			}
		}

		void SetTransform(const dmat4x3& v)
		{
			if (!link_.transform.has_value() || link_.transform.value() != v)
			{
				link_.transform = v;
				InvalidateDB();
			}
		}

		void Delete(bool value)
		{
			shouldDelete_ = value;
			if (value)
				InvalidateDB();
		}
	};

	class Credential
	{
	public:
		std::shared_ptr<AdvViz::SDK::Http> Http_;
		std::shared_ptr<AdvViz::SDK::Http> const& GetHttp() { return Http_; }


		Credential()
		{
		}

		void SetDefaultHttp(const std::shared_ptr<AdvViz::SDK::Http>& http)
		{
			Http_.reset(AdvViz::SDK::Http::New());
			Http_->SetAccessToken(http->GetAccessToken());
			auto base = http->GetBaseUrlStr();
			if (base.starts_with("https://dev-"))
			{
				envPrefix = "https://dev-";
			}
			else if (base.starts_with("https://qa-"))
			{
				envPrefix = "https://qa-";
			}
			else
			{
				envPrefix = "https://";
			}
			if (customServerConfig.server.port != -1 || !customServerConfig.server.server.empty())
			{
				std::string baseUrl = customServerConfig.server.server;
				if (customServerConfig.server.port >= 0)
				{
					baseUrl += ":" + std::to_string(customServerConfig.server.port);
				}
				baseUrl += customServerConfig.server.urlapiprefix;
				Http_->SetBaseUrl(baseUrl.c_str());
			}
			else
			{
				Http_->SetBaseUrl((envPrefix + server).c_str());
			}
		}

		Config::SConfig customServerConfig;

	private:
		std::string envPrefix;
		static std::string server;
	};
	std::string Credential::server = "api.bentley.com";
	static Credential creds;
	static bool enableExportOfResources = true;


	class ScenePersistenceAPI::Impl : public std::enable_shared_from_this<ScenePersistenceAPI::Impl>
	{
	public:
		struct SJsonInEmpty {};

		using SJSonAtmosphere = SceneAPIDetails::SJSonAtmosphere;
		using SJsonCutout = SceneAPIDetails::SJsonCutout;
		using SJsonCutoutInfo = SceneAPIDetails::SJsonCutoutInfo;
		using SJsonTag = SceneAPIDetails::SJsonTag;
		using SJsonScene = SceneAPIDetails::SJsonScene;

		struct SJSonSceneSettings
		{
			bool displayGoogleTiles = true;
			double qualityGoogleTiles = 0.30;
			std::optional<double3> geoLocation;
		};
		struct SJSonEnvironment
		{
			SJSonAtmosphere atmosphere;
			SJSonSceneSettings sceneSettings;
		};
		struct SJSonHDRI
		{
			std::string	hdriName;
			double		sunPitch = 0.0;
			double		sunYaw = 0.0;
			double		sunIntensity = 1.0;
			double		rotation = 0.0;
		};

	public:
		struct SThreadSafeData : public SavableItemWithID
		{
			SJsonScene jsonScene_;
			SJSonAtmosphere jsonAtmo_;
			SJSonSceneSettings jsonSS_;
			std::unordered_map<RefID, SJsonCutoutInfo> jsonCutoutsMap_;
			LinkAPIPtrVec links_;
		};
		Tools::RWLockableObject<SThreadSafeData> thdata_;


		std::shared_ptr<AdvViz::SDK::ITimeline> timeline_;
		std::shared_ptr<Http> http_;
		std::shared_ptr< std::atomic_bool > isThisValid_;

		Impl()
		{
			isThisValid_ = std::make_shared<std::atomic_bool>(true);
		}

		~Impl()
		{
			*isThisValid_ = false;
		}

		bool AddLink(const std::shared_ptr<AdvViz::SDK::LinkAPI > &newlink)
		{
			auto thdata = thdata_.GetAutoLock();
			std::string id = newlink->GetImpl().GetDBIdentifier();
			if (id.empty())
			{
				thdata->links_.push_back(newlink);
				return true;;
			}
			for (auto& link : thdata->links_)
			{
				if (link->GetImpl().GetDBIdentifier() == id)
				{
					if (link->ShouldSave())
					{
						return true;
					}
					else
					{
						link = newlink;
						return false;
					}
				}
			}

			thdata->links_.push_back(newlink);
			return true;
		}

		LinkAPIPtr FindLinkByID(RefID const& refID) const
		{
			auto thdata = thdata_.GetRAutoLock();
			for (auto& link : thdata->links_)
			{
				if (link->GetImpl().GetId() == refID)
				{
					return link;
				}
			}
			return {};
		}

		std::shared_ptr<Http> const& GetHttp() const
		{
			if (http_)
				return http_;
			if (!creds.Http_)
				creds.SetDefaultHttp(GetDefaultHttp());
			return creds.GetHttp();
		}
		void SetHttp(const std::shared_ptr<Http>& http)
		{
			http_ = http;
		}

		void AsyncCreate(
			const std::string& name,
			const std::string& iTwinId,
			std::function<void(bool)>&& onCreationDoneFunc,
			bool keepCurrentValues = false)
		{
			auto thdata = thdata_.GetAutoLock();
			struct SJsonIn
			{
				std::string displayName;
			};
			SJsonIn const jIn{ name };

			struct SJsonOutData
			{
				std::string displayName;
				std::string id;
			};
			struct SJsonOut
			{
				SJsonOutData scene;
			};

			std::shared_ptr<AsyncRequestGroupCallback> callbackPtr =
				std::make_shared<AsyncRequestGroupCallback>(
					std::move(onCreationDoneFunc), isThisValid_);

			AsyncPostJsonJBody<SJsonOut>(GetHttp(), callbackPtr,
				[this, iTwinId, keepCurrentValues](long httpCode,
												   const Tools::TSharedLockableData<SJsonOut>& joutPtr)
			{
				const bool bSuccess = (httpCode == 200 || httpCode == 201);
				if (bSuccess)
				{
					auto unlockedJout = joutPtr->GetAutoLock();
					auto thdata = thdata_.GetAutoLock();
					SJsonOut const& jOut = unlockedJout.Get();
					if (!keepCurrentValues)
					{
						thdata->jsonScene_.iTwinId = iTwinId;
						thdata->jsonScene_.displayName = jOut.scene.displayName;
					}
					// Update DB identifier now that the scene has been created.
					thdata->SetDBIdentifier(jOut.scene.id);

					BE_LOGI("ITwinScene", "Created scene in Scene API for itwin " << iTwinId
						<< " (ID: " << thdata->GetDBIdentifier() << ")");

					// Add atmo and scene settings links
					std::shared_ptr<AdvViz::SDK::LinkAPI> link(AdvViz::SDK::LinkAPI::New());
					link->GetImpl().link_.type = "atmosphere";
					thdata->links_.push_back(link);

					std::shared_ptr<AdvViz::SDK::LinkAPI> link2(AdvViz::SDK::LinkAPI::New());
					link2->GetImpl().link_.type = "SceneSettings";
					thdata->links_.push_back(link2);
				}
				else
				{
					BE_LOGW("ITwinScene", "Could not create scene in Scene API for itwin " << iTwinId
						<< ". Http status: " << httpCode);
				}
				return bSuccess;
			},
				"scenes?iTwinId="+iTwinId,
				jIn);

			callbackPtr->OnFirstLevelRequestsRegistered();
		}

		void AsyncSave(std::shared_ptr<AsyncRequestGroupCallback> callbackPtr)
		{
			auto thdata = thdata_.GetAutoLock();

			if (!thdata->HasDBIdentifier())
			{
				BE_LOGE("ITwinScene", "Cannot save scene with no ID!"
					<< " (from itwin " << thdata->jsonScene_.iTwinId << ")");
				return;
			}
			thdata->OnStartSave();

			struct SJsonIn { std::string displayName; };
			SJsonIn jIn;
			jIn.displayName = thdata->jsonScene_.displayName;
			struct SJsonOutData
			{
				std::string displayName;
				std::string id;
				std::string iTwinId;
			};
			struct SJsonOut
			{
				SJsonOutData scene;
			};
			AsyncPatchJsonJBody<SJsonOut>(GetHttp(), callbackPtr,
				[this](long httpCode, const Tools::TSharedLockableData<SJsonOut>& /*joutPtr*/)
			{
				auto thdata = thdata_.GetAutoLock();
				const bool bSuccess = (httpCode == 200);
				if (bSuccess)
				{
					BE_LOGI("ITwinScene", "Saved scene in Scene API with ID " << thdata->GetDBIdentifier()
						<< " itwin " << thdata->jsonScene_.iTwinId);
					thdata->OnSaved();
				}
				else
				{
					BE_LOGW("ITwinScene", "Failed saving scene with ID " << thdata->GetDBIdentifier()
						<< " in Scene API from itwin " << thdata->jsonScene_.iTwinId
						<< " Http status: " << httpCode);
				}
				return bSuccess;
			},
				"scenes/" + thdata->GetDBIdentifier() + "?iTwinId=" + thdata->jsonScene_.iTwinId,
				jIn);
		}

		bool Get(const std::string& iTwinId, const std::string& id)
		{
			auto thdata = thdata_.GetAutoLock();
			struct SJsonOut
			{
				SceneAPIDetails::SJsonScene scene;
			};
			SJsonOut jOut;
			long status = GetHttp()->GetJson(jOut, "scenes/" + id + "?iTwinId=" + iTwinId);
			if (status == 200)
			{
				thdata->jsonScene_ = jOut.scene;
				thdata->SetDBIdentifier(jOut.scene.id);
				BE_LOGI("ITwinScene", "Loaded Scene in Scene API with ID " << thdata->GetDBIdentifier() << " from itwin "<< iTwinId);
				return true;
			}
			else
			{
				BE_LOGW("ITwinScene", "Load scene in Scene API failed. Http status: " << status);
				return false;
			}
		}

		void AsyncGet(const std::string& iTwinId, const std::string& id,
			std::function<void(expected<void, std::string> const&)> onFinishCallback)
		{
			auto SThis = shared_from_this();
			struct SJsonOut
			{
				SceneAPIDetails::SJsonScene scene;
			};
			typedef Tools::TSharedLockableDataPtr<SJsonOut> TJsonOutPtr;
			TJsonOutPtr jOut = MakeSharedLockableDataPtr<SJsonOut>(new SJsonOut());
			GetHttp()->AsyncGetJson(jOut, 
				[SThis, onFinishCallback](const Http::Response &,expected<TJsonOutPtr, std::string>& exp1) {
					expected<void, std::string> exp;
					if (exp1)
					{
						{
							auto jOut = (*exp1)->GetAutoLock();
							auto thdata = SThis->thdata_.GetAutoLock();
							thdata->jsonScene_ = jOut->scene;
							thdata->SetDBIdentifier(jOut->scene.id);
						}
						onFinishCallback(exp);
					}
					else
					{
						exp = make_unexpected(exp1.error());
						onFinishCallback(exp);
					}
				},
				"scenes/" + id + "?iTwinId=" + iTwinId);
		}

		/// Load links from server (synchronous version).
		void LoadLinks();

		/// Load links from server (asynchronous version).
		void AsyncLoadLinks(std::function<void(expected<void, std::string> const&)> inCallback);

		bool Delete()
		{
			auto thdata = thdata_.GetAutoLock();
			if (!thdata->HasDBIdentifier())
			{
				BE_LOGE("ITwinScene", "Cannot delete scene with no ID!"
					<< " (from itwin " << thdata->jsonScene_.iTwinId << ")");
				return false;
			}
			std::string s("scenes/" + thdata->GetDBIdentifier() + "?iTwinId=" + thdata->jsonScene_.iTwinId);
			auto status = GetHttp()->Delete(s, {});
			if (status.first != 200 && status.first != 204)
			{
				BE_LOGW("ITwinScene", "Delete scene in Scene API failed. Http status: " << status.first);
				return false;
			}
			else
			{
				BE_LOGI("ITwinScene", "Deleted scene in Scene API with ID " << thdata->GetDBIdentifier());
				thdata->SetDBIdentifier("");
				thdata->jsonScene_ = SJsonScene();
				return true;
			}
		}

		inline void HDRIToJson(ITwinHDRISettings const& hdri, SJSonHDRI& jsonHdri) const
		{
			jsonHdri.hdriName = hdri.hdriName;
			jsonHdri.sunPitch = hdri.sunPitch;
			jsonHdri.sunYaw = hdri.sunYaw;
			jsonHdri.sunIntensity = hdri.sunIntensity;
			jsonHdri.rotation = hdri.rotation;
		}

		std::string ExportHDRIAsJson(ITwinHDRISettings const& hdri) const
		{
			SJSonHDRI jsonHdri;
			HDRIToJson(hdri, jsonHdri);
			return rfl::json::write(jsonHdri, YYJSON_WRITE_PRETTY);
		}

		bool ConvertHDRIJsonFileToKeyValueMap(std::filesystem::path const& jsonPath, KeyValueStringMap& outMap) const
		{
			SJSonHDRI jsonHdri;
			std::ifstream ifs(jsonPath);
			std::string parseError;
			if (!Json::FromStream(jsonHdri, ifs, parseError))
			{
				return false;
			}

			outMap["hdriName"] = jsonHdri.hdriName;
			outMap["sunPitch"] = std::to_string(jsonHdri.sunPitch);
			outMap["sunYaw"] = std::to_string(jsonHdri.sunYaw);
			outMap["sunIntensity"] = std::to_string(jsonHdri.sunIntensity);
			outMap["rotation"] = std::to_string(jsonHdri.rotation);

			return true;
		}

	private:
		bool StartLoadingLinks(std::function<void(expected<void, std::string> const&)> const& callback);
		expected<void, HttpError> HandleLoadLinksResponse(std::vector<SceneAPIDetails::JsonObjectWithId> const& objects);
		void OnLoadLinksFinished(expected<void, HttpError> const& exp);

		struct SLinkData
		{
			std::string ref;
			std::vector<double> adjusts;
			std::string id;
		};
		/// For multi-page loading of links
		struct SLoadedLinksData
		{
			bool isLoading = false;

			bool atmosphereFound = false;
			bool sceneSettingsFound = false;
			bool timelineFound = false;
			std::vector<SLinkData> sublinks;
			std::vector<std::string> animations;
			std::map<std::string, SceneAPIDetails::SJsonFrameCameraData> cameraDatas;

			std::function<void(expected<void, std::string> const&)> onFinished;

			// Only one request can should be active at the same time: if we request a refresh while the
			// previous request is running, we'll just restart a request when the current one completes.
			bool shouldRelaunchRequest = false;
			std::function<void(expected<void, std::string> const&)> onFinished_NextRequest;

			bool StartLoading(std::function<void(expected<void, std::string> const&)> const& onFinishedCallback)
			{
				if (isLoading && onFinishedCallback)
				{
					// Previous asynchronous request still in progress, and we should not mix them...
					shouldRelaunchRequest = true;
					onFinished_NextRequest = onFinishedCallback;
					return false;
				}
				BE_ASSERT(!isLoading, "multi-page loading of links already in progress!");
				isLoading = true;
				shouldRelaunchRequest = false;
				onFinished = onFinishedCallback;

				atmosphereFound = false;
				sceneSettingsFound = false;
				timelineFound = false;
				sublinks.clear();
				animations.clear();
				cameraDatas.clear();
				return true;
			}
			void OnLoadingFinished() {
				BE_ASSERT(isLoading, "multi-page loading of links not started!");
				isLoading = false;
			}
		};
		Tools::RWLockableObject<SLoadedLinksData> thLoadedLinksData_;
	};

	template <typename TCameraSourceData>
	struct TCameraTraits
	{

	};

	template <>
	struct TCameraTraits<LinkAPI>
	{
		static bool HasTransform(const LinkAPI& sourceData) { return sourceData.HasTransform(); }
		static dmat3x4 GetTransform(const LinkAPI& sourceData) { return sourceData.GetTransform(); }

		static bool HasFov(const LinkAPI& sourceData) { return sourceData.HasFov(); }
		static double GetFov(const LinkAPI& sourceData) { return sourceData.GetFov(); }

		static bool HasAspectRatio(const LinkAPI& sourceData) { return sourceData.HasAspectRatio(); }
		static double GetAspectRatio(const LinkAPI& sourceData) { return sourceData.GetAspectRatio(); }
	};

	using TimelineCameraData = ITimelineKeyframe::CameraData;

	template <>
	struct TCameraTraits<TimelineCameraData>
	{
		static bool HasTransform(const TimelineCameraData& /*sourceData*/) { return true; }
		static dmat3x4 GetTransform(const TimelineCameraData& sourceData) { return sourceData.transform; }

		static bool HasFov(const TimelineCameraData& sourceData) { return sourceData.fov.has_value(); }
		static double GetFov(const TimelineCameraData& sourceData) { return sourceData.fov.value(); }

		static bool HasAspectRatio(const TimelineCameraData& sourceData) { return sourceData.aspectRatio.has_value(); }
		static double GetAspectRatio(const TimelineCameraData& sourceData) { return sourceData.aspectRatio.value(); }
	};

	template <typename TCameraSourceData>
	void TCameraToJson(const TCameraSourceData& sourceData, SceneAPIDetails::SJsonCamera& data)
	{
		using namespace SceneAPIDetails;

		using CameraTraits = TCameraTraits<TCameraSourceData>;
		if (CameraTraits::HasTransform(sourceData))
		{
			data.ecefTransform = Identity44;
			std::memcpy(data.ecefTransform->data(), CameraTraits::GetTransform(sourceData).data(), 12 * sizeof(double));
			// If a scene without georeference at all is saved, do not try to build the camera
			// vectors, just keep the transform matrix. The camera view won't be recognized in the
			// BIC viewer, but at least the transform will be preserved and Engage will be able to
			// reload the scene correctly.
			if (ScenePersistenceAPI::IsCameraHandednessInitialized())
			{
				FillCameraVectorsFromTransform(data, ScenePersistenceAPI::GetCameraHandedness());
				// The View3d vectors are expressed in the frame given by ecefTransform;
				// ours are already ECEF, so that frame must be the identity.
				*data.ecefTransform = Identity44;
			}
		}
		if (CameraTraits::HasFov(sourceData))
		{
			data.fov = CameraTraits::GetFov(sourceData);
		}
		data.aspectRatio = CameraTraits::HasAspectRatio(sourceData)
			? CameraTraits::GetAspectRatio(sourceData)
			: ScenePersistenceAPI::GetDefaultCameraAspectRatio();
	}

	template <typename TCameraSDKData>
	struct TCameraPropertiesAccessor
	{

	};

	template <>
	struct TCameraPropertiesAccessor<SceneAPIDetails::LinkData>
	{
		static dmat3x4& GetMutableTransform(SceneAPIDetails::LinkData& link)
		{
			link.transform.emplace();
			return link.transform.value();
		}
		static void SetPendingCameraBasis(SceneAPIDetails::LinkData& link,
			SceneAPIDetails::CameraBasis const& basis)
		{
			link.pendingCameraBasis = basis;
		}
		static void OnMissingTransform(SceneAPIDetails::LinkData& /*link*/) {}
		static std::string GetLogName(const SceneAPIDetails::LinkData& link) { return std::string("link ") + link.ref; }
	};

	template <>
	struct TCameraPropertiesAccessor<TimelineCameraData>
	{
		static dmat3x4& GetMutableTransform(TimelineCameraData& camera) { return camera.transform; }
		static void SetPendingCameraBasis(TimelineCameraData& camera,
			SceneAPIDetails::CameraBasis const& basis)
		{
			camera.pendingCameraBasis = basis;
		}
		static void OnMissingTransform(TimelineCameraData& camera)
		{
			// Mark the camera as paused if it has no transform.
			camera.isPause = true;
		}
		static std::string GetLogName(const TimelineCameraData& /*camera*/) { return "key-frame camera "; }
	};


	template <typename TCameraJsonData>
	struct TJsonCameraTraits
	{

	};

	template <>
	struct TJsonCameraTraits<SceneAPIDetails::ObjectData>
	{
		using JsonVector = SceneAPIDetails::JsonVector;

		static bool HasVectors(const SceneAPIDetails::ObjectData& data)
		{
			return data.direction && data.up && data.position
				// Both direction and up vectors must be non-zero (otherwise the camera is invalid).
				&& !IsNullVector(*data.direction) && !IsNullVector(*data.up);
		}
		static const JsonVector& GetDirection(const SceneAPIDetails::ObjectData& data) { return data.direction.value(); }
		static const JsonVector& GetUp(const SceneAPIDetails::ObjectData& data) { return data.up.value(); }
		static const JsonVector& GetPosition(const SceneAPIDetails::ObjectData& data) { return data.position.value(); }

		static bool HasFov(const SceneAPIDetails::ObjectData& /*data*/) { return false; }
		static double GetFov(const SceneAPIDetails::ObjectData& /*data*/) { BE_ISSUE("no fov in ObjectData"); return 1.0; }

		static bool HasAspectRatio(const SceneAPIDetails::ObjectData& /*data*/) { return false; }
		static double GetAspectRatio(const SceneAPIDetails::ObjectData& /*data*/) { BE_ISSUE("no aspect ratio in ObjectData"); return 1.0; }
	};

	template <>
	struct TJsonCameraTraits<SceneAPIDetails::SJsonCamera>
	{
		using JsonVector = SceneAPIDetails::JsonVector;

		static bool HasVectors(const SceneAPIDetails::SJsonCamera& c)
		{
			// Both direction and up vectors must be non-zero (otherwise the camera is invalid).
			return !IsNullVector(c.direction) && !IsNullVector(c.up);
		}
		static const JsonVector& GetDirection(const SceneAPIDetails::SJsonCamera& data) { return data.direction; }
		static const JsonVector& GetUp(const SceneAPIDetails::SJsonCamera& data) { return data.up; }
		static const JsonVector& GetPosition(const SceneAPIDetails::SJsonCamera& data) { return data.position; }

		static bool HasFov(const SceneAPIDetails::SJsonCamera& data) { return data.fov.has_value(); }
		static double GetFov(const SceneAPIDetails::SJsonCamera& data) { return data.fov.value(); }

		static bool HasAspectRatio(const SceneAPIDetails::SJsonCamera& data) { return data.aspectRatio > 0.; }
		static double GetAspectRatio(const SceneAPIDetails::SJsonCamera& data) { return data.aspectRatio; }
	};


	template <typename TCameraJsonData, typename TCameraSDKData>
	void TJsonCameraToSDK(const TCameraJsonData& jsonCameraData, TCameraSDKData& data)
	{
		using namespace SceneAPIDetails;
		using CameraPropertiesAccessor = TCameraPropertiesAccessor<TCameraSDKData>;
		using JsonCameraTraits = TJsonCameraTraits<TCameraJsonData>;

		bool bHasSetTransform = false;
		bool bTransformFromVectors = !jsonCameraData.ecefTransform.has_value();
		if (jsonCameraData.ecefTransform)
		{
			// An identity frame means the vectors are expressed directly in ECEF.
			bTransformFromVectors = IsIdentity44(*jsonCameraData.ecefTransform);
			if (!bTransformFromVectors)
			{
				auto& dstTransform = CameraPropertiesAccessor::GetMutableTransform(data);
				dstTransform = Identity34;
				std::memcpy(dstTransform.data(), jsonCameraData.ecefTransform->data(), 12 * sizeof(double));
				bHasSetTransform = true;
			}
		}
		if (bTransformFromVectors && JsonCameraTraits::HasVectors(jsonCameraData))
		{
			// We cannot resolve the transform directly, as the geo-reference may not be known at
			// this point => store the pending camera basis, which will be resolved afterwards.
			CameraPropertiesAccessor::SetPendingCameraBasis(data, CameraBasis{
					JsonCameraTraits::GetDirection(jsonCameraData),
					JsonCameraTraits::GetUp(jsonCameraData),
					JsonCameraTraits::GetPosition(jsonCameraData) });
			bHasSetTransform = true; // not missing: merely deferred
		}
		if (!bHasSetTransform)
		{
			// In some cases, we handle a missing transform in a specific way (for example, for
			// timeline key-frame cameras, we mark the camera as paused).
			CameraPropertiesAccessor::OnMissingTransform(data);
		}
		if (JsonCameraTraits::HasFov(jsonCameraData))
		{
			data.fov = JsonCameraTraits::GetFov(jsonCameraData);
		}
		if (JsonCameraTraits::HasAspectRatio(jsonCameraData))
		{
			data.aspectRatio = JsonCameraTraits::GetAspectRatio(jsonCameraData);
		}
	}

	bool ScenePersistenceAPI::Impl::StartLoadingLinks(std::function<void(expected<void, std::string> const&)> const& callback)
	{
		auto thLoadedLinksData = thLoadedLinksData_.GetAutoLock();
		return thLoadedLinksData->StartLoading(callback);
	}

	expected<void, HttpError> ScenePersistenceAPI::Impl::HandleLoadLinksResponse(
		std::vector<SceneAPIDetails::JsonObjectWithId> const& objects)
	{
		using namespace SceneAPIDetails;

		auto thLoadedLinksData = thLoadedLinksData_.GetAutoLock();
		if (!thLoadedLinksData->isLoading)
		{
			BE_ISSUE("internal error: loading links has not started");
			return make_unexpected(HttpError{
				.message = "Internal error while loading links",
				.httpCode = -501
				});
		}

		for (auto const& row : objects)
		{
			std::shared_ptr<LinkAPI> link(LinkAPI::New());
			link->GetImpl().SetDBIdentifier(row.id);
			if (row.kind == "RepositoryResource")
			{
				// This is a resource in the repository (iModel, reality data, etc.). Not saved by
				// us if enableExportOfResources is false.

				LinkAPI::RepositoryResourceInfo repoInfo;

				std::string& linkType = link->GetImpl().link_.type;
				std::optional<std::string> ttype;
				if (row.data)
				{
					ttype = row.data->type.get();

					// Store the repository resource info received from the server (important for
					// types that we do not support, so avoid losing the information when saving
					// the scene).
					repoInfo.strClass = ttype.value_or("");
					repoInfo.repositoryId = row.data->repositoryId.value_or("");
				}
				if (ttype.has_value())
				{
					auto const lowerType = toLower(*ttype);
					if (lowerType == "imodels" || lowerType.starts_with("imodel"))
					{
						linkType = "iModel";
					}
					else if (lowerType == "realitydata")
					{
						linkType = "RealityData";
					}
					else
					{
						// In some scenes (see ADO#2175129), we can find other types of layers,
						// such as Cesium ("Cesium World Terrain") or Google ("Google satellite").
						// Those layers are not handled here for now, but there is no reason to
						// flag them as iModel, so we just use the type from the row.
						linkType = *ttype;
					}
				}
				link->GetImpl().SetRepositoryResourceInfo(repoInfo);
				link->SetType(linkType.empty() ? "iModel" : linkType); // check row class
				if (row.visible)
				{
					link->GetImpl().link_.visibility = *row.visible;
				}
				else if (row.data && row.data->visible)
					link->GetImpl().link_.visibility = *row.data->visible;
				if (row.data && row.data->id)
					link->GetImpl().link_.ref = *row.data->id;

				if (!enableExportOfResources)
				{
					// if we do not save such layers, ensure the links are not invalidated (through
					// the SetType call above...)
					link->SetShouldSave(false);
				}

				AddLink(link);
			}
			else if (row.kind == "View3d")
			{
				link->GetImpl().link_.type = "camera";
				if (row.displayName)
					link->GetImpl().link_.ref = *row.displayName;
				else if (row.data && row.data->name)
					link->GetImpl().link_.ref = *row.data->name;
				else
					link->GetImpl().link_.ref = HOME_CAMERA_REF;

				if (row.data)
				{
					TJsonCameraToSDK(*row.data, link->GetImpl().link_);
				}

				AddLink(link);
			}
			else if (row.kind == "UnrealAtmosphericStyling")
			{
				link->GetImpl().link_.type = "atmosphere";
				if (row.data && row.data->atmosphere)
				{
					auto thdata = thdata_.GetAutoLock();
					thdata->jsonAtmo_ = *row.data->atmosphere;
				}
				AddLink(link);

				thLoadedLinksData->atmosphereFound = true;
			}
			else if (row.kind == "GoogleTilesStyling")
			{
				link->GetImpl().link_.type = "SceneSettings"; // check row class
				if (row.data && row.data->quality)
				{
					auto thdata = thdata_.GetAutoLock();
					thdata->jsonSS_.qualityGoogleTiles = *row.data->quality * 100;
				}
				if (row.data && row.data->adjustment)
				{
					auto& sldata = *row.data->adjustment;
					int geolocid = -4;
					int qualityId = -1;
					if (sldata.size() == 1)
					{
						qualityId = 0;
					}
					else if (sldata.size() == 3)
					{
						geolocid = 0;
					}
					else if (sldata.size() == 4)
					{
						qualityId = 0;
						geolocid = 1;
					}
					if (qualityId >= 0)
					{
						auto thdata = thdata_.GetAutoLock();
						if (sldata[qualityId] < -1e-7)
						{
							thdata->jsonSS_.qualityGoogleTiles = -sldata[qualityId];
							thdata->jsonSS_.displayGoogleTiles = false;
						}
						else
						{
							thdata->jsonSS_.qualityGoogleTiles = sldata[qualityId];
							thdata->jsonSS_.displayGoogleTiles = true;
						}
					}
					if (geolocid >= 0)
					{
						auto thdata = thdata_.GetAutoLock();
						const double3 geoloc =
						{
							sldata[geolocid],
							sldata[geolocid + 1],
							sldata[geolocid + 2]
						};
						thdata->jsonSS_.geoLocation = geoloc;
					}
				}
				AddLink(link);
				thLoadedLinksData->sceneSettingsFound = true;
			}
			else if (row.kind == "MaterialDecoration")
			{
				if (row.displayName)
					link->GetImpl().link_.type = *row.displayName;
				else
					link->GetImpl().link_.type = "decoration";
				if (row.data && row.data->id)
					link->GetImpl().link_.ref = *row.data->id;
				if (row.data && row.data->decorationId)
				{
					link->GetImpl().link_.ref = SceneAPIGuidtoDSID(*row.data->decorationId);
					AddLink(link);
				}
			}
			else if (row.kind == "iModelVisibility")
			{
				if (row.displayName && *row.displayName != "adjustment")
				{
					continue;
				}
				else if (row.data && row.data->id && row.data->adjustment)
				{
					SLinkData sl;
					sl.id = row.id;
					sl.ref = *row.data->id;
					sl.adjusts = *row.data->adjustment;
					thLoadedLinksData->sublinks.push_back(std::move(sl));
				}
				else if (row.relatedId && row.data && row.data->adjustment)
				{
					SLinkData sl;
					sl.id = row.id;
					sl.ref = *row.relatedId;
					sl.adjusts = *row.data->adjustment;
					thLoadedLinksData->sublinks.push_back(std::move(sl));
				}
			}
			else if (row.kind == "Movie")
			{
				link->GetImpl().link_.type = "timeline";
				if (row.data && row.data->animations)
				{
					thLoadedLinksData->animations = *row.data->animations;
				}
				AddLink(link);
				thLoadedLinksData->timelineFound = true;
			}
			else if (row.kind == "CameraAnimation")
			{
				if (row.data && row.data->input && row.data->output)
				{
					SJsonFrameCameraData data;
					data.input = *row.data->input;
					data.output = *row.data->output;
					if (row.displayName)
						data.name = *row.displayName;
					thLoadedLinksData->cameraDatas[row.id] = data;
				}
			}
			else if (row.kind == "Cutout")
			{
				link->GetImpl().link_.type = "cutout";
				if (row.data && row.data->cutout)
				{
					auto thdata = thdata_.GetAutoLock();
					RefID const& linkID = link->GetImpl().GetId();
					SJsonCutoutInfo cutoutInfo;
					cutoutInfo.cutout = *row.data->cutout;
					if (row.data->appliesTo)
						cutoutInfo.appliesTo = *row.data->appliesTo;

					thdata->jsonCutoutsMap_.emplace(linkID, cutoutInfo);
				}
				AddLink(link);
			}
		}
		return {};
	}

	void ScenePersistenceAPI::Impl::OnLoadLinksFinished(expected<void, HttpError> const& exp)
	{
		auto thLoadedLinksData = thLoadedLinksData_.GetAutoLock();
		if (!thLoadedLinksData->isLoading)
		{
			BE_ISSUE("internal error: loading links has not started");
			return;
		}

		if (exp)
		{
			{
				auto thdata = thdata_.GetRAutoLock();
				for (auto sldata : thLoadedLinksData->sublinks)
				{
					for (auto mainlink : thdata->links_)
					{
						if (sldata.ref == mainlink->GetImpl().GetDBIdentifier())
						{
							mainlink->GetImpl().sublinkId_ = sldata.id;
							int qualityId = -1;
							int geolocid = -4;
							if (sldata.adjusts.size() == 1)
							{
								qualityId = 0;
							}
							else if (sldata.adjusts.size() == 3)
							{
								geolocid = 0;
							}
							else if (sldata.adjusts.size() == 4)
							{
								qualityId = 0;
								geolocid = 1;
							}
							else  if (sldata.adjusts.size() == 13)
							{
								qualityId = 12;
							}
							else if (sldata.adjusts.size() == 5)
							{
								geolocid = 12;
							}
							else  if (sldata.adjusts.size() == 16)
							{
								qualityId = 12;
								geolocid = 13;
							}

							if (qualityId >= 0)
							{
								if (sldata.adjusts[qualityId] < -1e-7)
								{
									mainlink->GetImpl().link_.quality = -sldata.adjusts[qualityId];
									mainlink->GetImpl().link_.visibility = false;
								}
								else
								{
									mainlink->GetImpl().link_.quality = sldata.adjusts[qualityId];
									mainlink->GetImpl().link_.visibility = true;
								}
							}

							if (sldata.adjusts.size() > 11)
							{
								mainlink->GetImpl().link_.transform = std::array<double, 12>();
								for (int i = 0; i < 12; ++i)
								{
									(*mainlink->GetImpl().link_.transform)[i] = sldata.adjusts[i];
								}
							}

							break;
						}
					}
				}
				BE_LOGI("ITwinScene", "Found " << thdata->links_.size() << " Link(s) for scene " << thdata->GetDBIdentifier());
			}

			bool atmosphereFound = thLoadedLinksData->atmosphereFound;
			if (!atmosphereFound)
			{
				{
					auto thdata = thdata_.GetRAutoLock();
					for (auto link : thdata->links_)
					{
						if (link->GetImpl().link_.type == "atmosphere")
						{
							atmosphereFound = true;
							break;
						}
					}
				}
				if (!atmosphereFound)
				{
					std::shared_ptr<AdvViz::SDK::LinkAPI> link(AdvViz::SDK::LinkAPI::New());
					link->GetImpl().link_.type = "atmosphere";
					AddLink(link);
					{
						auto thdata = thdata_.GetAutoLock();

						thdata->jsonAtmo_.heliodonDate = GetDefaultHeliodonDate();
						thdata->jsonAtmo_.useHeliodon = true;
						thdata->jsonAtmo_.heliodonLongitude = -77.90736389160156;
						thdata->jsonAtmo_.heliodonLatitude = 35.857818603515625;
						thdata->jsonAtmo_.sunPitch = -10;
					}
				}
			}

			bool sceneSettingsFound = thLoadedLinksData->sceneSettingsFound;
			if (!sceneSettingsFound)
			{
				{
					auto thdata = thdata_.GetRAutoLock();
					for (auto link : thdata->links_)
					{
						if (link->GetImpl().link_.type == "SceneSettings")
						{
							sceneSettingsFound = true;
							break;
						}
					}
				}
				if (!sceneSettingsFound)
				{
					std::shared_ptr<AdvViz::SDK::LinkAPI> link(AdvViz::SDK::LinkAPI::New());
					link->GetImpl().link_.type = "SceneSettings";
					AddLink(link);
					{
						auto thdata = thdata_.GetAutoLock();
						thdata->jsonSS_.displayGoogleTiles = true;
						thdata->jsonSS_.qualityGoogleTiles = 0.3;
					}
				}
			}

			bool timelineFound = thLoadedLinksData->timelineFound;
			if (!timelineFound)
			{
				{
					auto thdata = thdata_.GetRAutoLock();
					for (auto link : thdata->links_)
					{
						if (link->GetImpl().link_.type == "timeline")
						{
							timelineFound = true;
							break;
						}
					}
				}
				if (!timelineFound)
				{
					std::shared_ptr<AdvViz::SDK::LinkAPI> link(AdvViz::SDK::LinkAPI::New());
					link->GetImpl().link_.type = "timeline";
					AddLink(link);
				}
			}
			else //build timeline
			{
				auto tl = timeline_;
				if (!tl)
				{
					timeline_ = std::shared_ptr<AdvViz::SDK::ITimeline>(AdvViz::SDK::ITimeline::New());
					tl = timeline_;
				}

				for (auto id : thLoadedLinksData->animations)
				{
					auto scam = thLoadedLinksData->cameraDatas.find(id);
					if (scam != thLoadedLinksData->cameraDatas.end())
					{
						std::string name;
						if (scam->second.name)
							name = *scam->second.name;
						else
							name = "unamed clip " + std::to_string(tl->GetClipCount());
						std::shared_ptr<ITimelineClip> clipp;
						for (size_t i(0); i < tl->GetClipCount(); i++)
						{
							auto clip = tl->GetClipByIndex(i);
							if (!clip)
								continue;
							if ((*clip)->GetDBIdentifier() == scam->first)
							{
								clipp = *clip;
								break;
							}
						}
						if (!clipp)
							clipp = tl->AddClip(name);
						clipp->SetDBIdentifier(scam->first);
						auto maxid = std::min(scam->second.input.size(), scam->second.output.size());
						for (auto i = 0; i < maxid; ++i)
						{
							auto& output = scam->second.output[i];
							ITimelineKeyframe::KeyframeData kd;
							kd.time = scam->second.input[i];

							if (output.settings)
							{
								kd.atmo = ITimelineKeyframe::AtmoData();
								kd.atmo->time = output.settings->atmosphere.heliodonDate;
								kd.atmo->cloudCoverage = (float)output.settings->atmosphere.weather;
								kd.atmo->fog = (float)output.settings->atmosphere.fog;
								kd.atmo->sunPitch = output.settings->atmosphere.sunPitch;
								kd.atmo->sunAzimuth = output.settings->atmosphere.sunAzimuth;
								if (output.settings->atmosphere.sunIntensity)
									kd.atmo->sunIntensity = *output.settings->atmosphere.sunIntensity;
								if (output.settings->atmosphere.HDRIZRotation)
									kd.atmo->HDRIZRotation = *output.settings->atmosphere.HDRIZRotation;
								kd.atmo->heliodonLatitude = output.settings->atmosphere.heliodonLatitude;
								kd.atmo->heliodonLongitude = output.settings->atmosphere.heliodonLongitude;
								kd.atmo->useHeliodon = output.settings->atmosphere.useHeliodon;
								if (output.settings->atmosphere.HDRIImage)
									kd.atmo->HDRIImage = *output.settings->atmosphere.HDRIImage;
								kd.atmo->exposure = output.settings->atmosphere.exposure;
							}

							if (output.schedule)
							{
								std::chrono::sys_time<std::chrono::milliseconds> datetime{ std::chrono::milliseconds{ output.schedule->timePoint } };
								kd.synchro = ITimelineKeyframe::SynchroData();
								kd.synchro->date = std::format("{:%FT%T}Z", datetime);
								kd.synchro->scheduleId = output.schedule->timelineId;
							}
							else if (output.settings)
							{
								kd.synchro = ITimelineKeyframe::SynchroData();
								kd.synchro->date = kd.atmo->time;
							}
							kd.camera = ITimelineKeyframe::CameraData();
							TJsonCameraToSDK(output.camera, *kd.camera);

							auto kfResult = clipp->AddKeyframe(kd);
							if (kfResult)
							{
								(*kfResult)->SetShouldSave(false);
							}
						}
						clipp->SetShouldSave(false);
					}
				}
				// A timeline just loaded is up-to-date.
				tl->SetShouldSave(false);
			}

			if (thLoadedLinksData->onFinished)
			{
				thLoadedLinksData->onFinished({});
			}
		}
		else
		{
			BE_LOGW("ITwinScene", "Load Links error: " << exp.error().message
				<< " (status: " << exp.error().httpCode << ")");

			if (thLoadedLinksData->onFinished)
			{
				thLoadedLinksData->onFinished(make_unexpected(exp.error().message));
			}
		}
		thLoadedLinksData->OnLoadingFinished();

		// Start a new request if needed (ie. if we requested a new refresh while another one was running).
		if (thLoadedLinksData->shouldRelaunchRequest)
		{
			AsyncLoadLinks(thLoadedLinksData->onFinished_NextRequest);
			thLoadedLinksData->shouldRelaunchRequest = false;
			thLoadedLinksData->onFinished_NextRequest = {};
		}
	}

	void ScenePersistenceAPI::Impl::LoadLinks()
	{
		using namespace SceneAPIDetails;

		std::shared_ptr<Http> const& http = GetHttp();
		if (!http)
		{
			return;
		}
		auto thdata = thdata_.GetRAutoLock();
		if (!thdata->HasDBIdentifier())
		{
			BE_ISSUE("missing DB identifier - cannot fetch links");
			return;
		}
		// Synchronous, with multi-page support
		StartLoadingLinks({});
		auto exp = ITwinAPI::GetPagedDataVector<"objects", JsonObjectWithId>(http,
			"scenes/" + thdata->GetDBIdentifier() + "/objects?iTwinId=" + thdata->jsonScene_.iTwinId,
			{} /*headers*/,
			[this](std::vector<JsonObjectWithId> const& objects) { return HandleLoadLinksResponse(objects); }
		);
		OnLoadLinksFinished(exp);
	}

	void ScenePersistenceAPI::Impl::AsyncLoadLinks(std::function<void(expected<void, std::string> const&)> inCallback)
	{
		using namespace SceneAPIDetails;

		std::shared_ptr<Http> const& http = GetHttp();
		if (!http)
		{
			if (inCallback)
			{
				inCallback(make_unexpected("No Http support to retrieve links"));
			}
			return;
		}
		auto thdata = thdata_.GetRAutoLock();
		if (!thdata->HasDBIdentifier())
		{
			BE_ISSUE("missing DB identifier - cannot fetch links");
			if (inCallback)
			{
				inCallback(make_unexpected("Unknown scene ID - cannot retrieve links"));
			}
			return;
		}
		auto SThis = shared_from_this();

		// Synchronous, with multi-page support
		if (!StartLoadingLinks(inCallback))
		{
			// Another request is in progress => we will start a ne one when it is completed.
			return;
		}
		ITwinAPI::AsyncGetPagedDataVector<"objects", JsonObjectWithId>(http,
			"scenes/" + thdata->GetDBIdentifier() + "/objects?iTwinId=" + thdata->jsonScene_.iTwinId,
			{} /*headers*/,
			[SThis](std::vector<SceneAPIDetails::JsonObjectWithId> const& objects) ->expected<void, HttpError>
		{
			return SThis->HandleLoadLinksResponse(objects);
		},
			[SThis](expected<void, HttpError> const& exp)
		{
			SThis->OnLoadLinksFinished(exp);
		});
	}

	static std::string DSIDtoSceneAPIGuid(const std::string& dsi)
	{
		if (dsi.size() < 24)
		{
			BE_ISSUE("Unexpected size from DSId ", dsi);
			return "";
		}
		return dsi.substr(0, 8) + "-" + dsi.substr(8, 4) + "-" + dsi.substr(12, 4) + "-" + dsi.substr(16, 4) + "-" + dsi.substr(20, 4) + "00000000";
	}

	template<>
	Tools::Factory<ScenePersistenceAPI>::Globals::Globals()
	{
		newFct_ = []() {return static_cast<ScenePersistenceAPI*>(new ScenePersistenceAPI()); };
	}


	template<>
	Tools::Factory<ScenePersistenceAPI>::Globals& Tools::Factory<ScenePersistenceAPI>::GetGlobals()
	{
		return singleton<Tools::Factory<ScenePersistenceAPI>::Globals>();
	}

	template<>
	Tools::Factory<LinkAPI>::Globals::Globals()
	{
		newFct_ = []() {return new LinkAPI(); };
	}


	template<>
	Tools::Factory<LinkAPI>::Globals& Tools::Factory<LinkAPI>::GetGlobals()
	{
		return singleton<Tools::Factory<LinkAPI>::Globals>();
	}

	void ScenePersistenceAPI::SetHttp(std::shared_ptr<Http> http)
	{
		GetImpl().SetHttp(http);
	}

	void ScenePersistenceAPI::AsyncCreate(const std::string& name, const std::string& iTwinId,
		std::function<void(bool)>&& onCreationDoneFunc /*= {}*/)
	{
		GetImpl().AsyncCreate(name, iTwinId, std::move(onCreationDoneFunc), false);
	}

	bool ScenePersistenceAPI::Get(const std::string& itwinId, const std::string& id)
	{
		bool res = GetImpl().Get(itwinId, id);
		LoadLinks();
		return res;
	}

	void ScenePersistenceAPI::AsyncGet(const std::string& iTwinId, const std::string& id,
		std::function<void(expected<void, std::string> const&)> onFinish)
	{
		auto implPtr = GetImpl().shared_from_this();
		GetImpl().AsyncGet(iTwinId, id,
			[implPtr, onFinish](expected<void, std::string> const& exp)
			{
				if (exp)
				{
					implPtr->AsyncLoadLinks(onFinish);
				}
				else
				{
					onFinish(exp);
				}
			});
	}
	
	bool ScenePersistenceAPI::Delete()
	{
		return GetImpl().Delete();
	}

	const std::string& ScenePersistenceAPI::GetId() const
	{
		auto thdata = GetImpl().thdata_.GetRAutoLock();
		return thdata->GetDBIdentifier();
	}

	const std::string& ScenePersistenceAPI::GetName() const
	{
		auto thdata = GetImpl().thdata_.GetRAutoLock();
		return thdata->jsonScene_.displayName;
	}

	std::string ScenePersistenceAPI::GetLastModified() const
	{
		auto thdata = GetImpl().thdata_.GetRAutoLock();
		return thdata->jsonScene_.lastModified.value_or("");
	}

	std::string ScenePersistenceAPI::GetCreationTime() const
	{
		auto thdata = GetImpl().thdata_.GetRAutoLock();
		return thdata->jsonScene_.creationTime.value_or("");
	}

	const std::string& ScenePersistenceAPI::GetITwinId() const
	{
		auto thdata = GetImpl().thdata_.GetRAutoLock();
		return thdata->jsonScene_.iTwinId;
	}

	ScenePersistenceAPI::~ScenePersistenceAPI()
	{
	}

	ScenePersistenceAPI::ScenePersistenceAPI() :impl_(new Impl)
	{
	}

	ScenePersistenceAPI::Impl& ScenePersistenceAPI::GetImpl() const {
		return *impl_;
	}

	bool ScenePersistenceAPI::HasTag(const std::string_view& tag) const
	{
		auto thdata = GetImpl().thdata_.GetRAutoLock();
		if (!thdata->jsonScene_.tags.has_value())
			return false;
		for (const auto& t : thdata->jsonScene_.tags.value())
		{
			if (t.displayName == tag)
				return true;
		}
		return false;
	}

	void ScenePersistenceAPI::SetAtmosphere(const ITwinAtmosphereSettings& atmo)
	{
		auto thdata = GetImpl().thdata_.GetAutoLock();
		auto& jsonatmo = thdata->jsonAtmo_;
		jsonatmo.sunAzimuth = std::fmod(atmo.sunAzimuth,360);
		jsonatmo.sunPitch = std::fmod(atmo.sunPitch, 360);
		if(jsonatmo.sunPitch >180)
			jsonatmo.sunPitch-=360;
		jsonatmo.heliodonLongitude = atmo.heliodonLongitude;
		jsonatmo.heliodonLatitude = atmo.heliodonLatitude;
		jsonatmo.heliodonDate = atmo.heliodonDate;
		jsonatmo.weather = atmo.weather;
		jsonatmo.windOrientation = atmo.windOrientation;
		jsonatmo.windForce = atmo.windForce;
		jsonatmo.fog = atmo.fog;
		jsonatmo.exposure = atmo.exposure;
		jsonatmo.useHeliodon = atmo.useHeliodon;
		jsonatmo.HDRIImage = atmo.HDRIImage;
		jsonatmo.HDRIZRotation = atmo.HDRIZRotation;
		jsonatmo.sunIntensity = atmo.sunIntensity;
		//wait until scene API support those values 
		thdata->InvalidateDB();
	}

	AdvViz::SDK::ITwinAtmosphereSettings ScenePersistenceAPI::GetAtmosphere() const
	{
		auto thdata = GetImpl().thdata_.GetRAutoLock();
		AdvViz::SDK::ITwinAtmosphereSettings atmo;
		const auto& jsonatmo = thdata->jsonAtmo_;
		atmo.sunAzimuth = jsonatmo.sunAzimuth;
		atmo.sunPitch = jsonatmo.sunPitch;
		atmo.heliodonLongitude = jsonatmo.heliodonLongitude;
		atmo.heliodonLatitude = jsonatmo.heliodonLatitude;
		atmo.heliodonDate = jsonatmo.heliodonDate;
		atmo.weather = jsonatmo.weather;
		atmo.windOrientation = jsonatmo.windOrientation;
		atmo.windForce = jsonatmo.windForce;
		atmo.fog = jsonatmo.fog;
		atmo.exposure = jsonatmo.exposure;
		atmo.useHeliodon = jsonatmo.useHeliodon;
		atmo.HDRIImage = jsonatmo.HDRIImage;
		atmo.sunIntensity = jsonatmo.sunIntensity;
		atmo.HDRIZRotation = jsonatmo.HDRIZRotation;
		return atmo;
	}

	void ScenePersistenceAPI::SetSceneSettings(const ITwinSceneSettings& ss)
	{
		auto thdata = GetImpl().thdata_.GetAutoLock();
		auto& jsonss = thdata->jsonSS_;
		jsonss.displayGoogleTiles = ss.displayGoogleTiles;
		jsonss.qualityGoogleTiles = ss.qualityGoogleTiles;
		jsonss.geoLocation = ss.geoLocation;
		thdata->InvalidateDB();
	}

	AdvViz::SDK::ITwinSceneSettings ScenePersistenceAPI::GetSceneSettings() const
	{
		auto thdata = GetImpl().thdata_.GetRAutoLock();
		const auto& jsonss = thdata->jsonSS_;
		AdvViz::SDK::ITwinSceneSettings ss;
		ss.displayGoogleTiles = jsonss.displayGoogleTiles;
		ss.qualityGoogleTiles = jsonss.qualityGoogleTiles;
		ss.geoLocation = jsonss.geoLocation;
		return ss;
	}


	namespace SceneAPIDetails
	{
		inline ECutoutType StrToCutoutType(const std::string& str)
		{
			if (str == "box")
			{
				return ECutoutType::Box;
			}
			else if (str == "plane")
			{
				return ECutoutType::Plane;
			}
			else if (str == "polygonSet")
			{
				return ECutoutType::Polygons;
			}
			else
			{
				BE_ISSUE("Unknown cutout type", str);
				return ECutoutType::ENUM_END;
			}
		}

		inline void JsonVectorToDouble3(const JsonVector& jsonVec, double3& doubleVec)
		{
			doubleVec[0] = jsonVec.x;
			doubleVec[1] = jsonVec.y;
			doubleVec[2] = jsonVec.z;
		}

		inline void Double3ToJsonVector(const double3& doubleVec, JsonVector& jsonVec)
		{
			jsonVec.x = doubleVec[0];
			jsonVec.y = doubleVec[1];
			jsonVec.z = doubleVec[2];
		}

		inline void JsonQuatToDouble4(const SJsonQuaternion& jsonQuat, double4& doubleQuat)
		{
			doubleQuat[0] = jsonQuat.x;
			doubleQuat[1] = jsonQuat.y;
			doubleQuat[2] = jsonQuat.z;
			doubleQuat[3] = jsonQuat.w;
		}

		inline void Double4ToJsonQuat(const double4& doubleQuat, SJsonQuaternion& jsonQuat)
		{
			jsonQuat.x = doubleQuat[0];
			jsonQuat.y = doubleQuat[1];
			jsonQuat.z = doubleQuat[2];
			jsonQuat.w = doubleQuat[3];
		}

		inline bool IsIdentityRotation(const double4& quat)
		{
			// Identity quaternion is (0,0,0,1)
			return std::abs(quat[0]) < 1e-7
				&& std::abs(quat[1]) < 1e-7
				&& std::abs(quat[2]) < 1e-7
				&& std::abs(quat[3] - 1.0) < 1e-7;
		}

		void CutoutBaseToJson(const CutoutBase& cutoutBase, SJsonCutoutInfo& jsonCutoutInfo)
		{
			jsonCutoutInfo.appliesTo = cutoutBase.appliesTo;

			SJsonCutout& jsonCutout(jsonCutoutInfo.cutout);
			jsonCutout.enabled = cutoutBase.enabled;

			// N.B. No inversion boolean exists for plane cutouts in scene API, nor transformation.
			if (cutoutBase.cutoutType != ECutoutType::Plane)
			{
				jsonCutout.inverse = cutoutBase.inverse;
			}
		}

		void CutoutBoxToJson(const CutoutBox& cutoutBox, SJsonClippingBox& jsonCutoutBox)
		{
			Double3ToJsonVector(cutoutBox.center, jsonCutoutBox.center);
			Double3ToJsonVector(cutoutBox.halfExtents, jsonCutoutBox.halfExtents);
			if (!IsIdentityRotation(cutoutBox.rotation))
			{
				jsonCutoutBox.rotation = SJsonQuaternion();
				Double4ToJsonQuat(cutoutBox.rotation, *jsonCutoutBox.rotation);
			}
			else
			{
				// Clear any rotation previously stored, otherwise resetting a box to an identity
				// rotation would silently keep the former one.
				jsonCutoutBox.rotation.reset();
			}
		}

		void CutoutPlaneToJson(const CutoutPlane& cutoutPlane, SJsonClippingPlane& jsonCutoutPlane, bool inverse)
		{
			Double3ToJsonVector(cutoutPlane.normal, jsonCutoutPlane.normal);
			jsonCutoutPlane.distance = cutoutPlane.distance;

			if (inverse)
			{
				// No inversion boolean exists for plane cutouts in scene API, so we apply the inversion
				// directly to the plane data.
				jsonCutoutPlane.normal.x = -jsonCutoutPlane.normal.x;
				jsonCutoutPlane.normal.y = -jsonCutoutPlane.normal.y;
				jsonCutoutPlane.normal.z = -jsonCutoutPlane.normal.z;

				jsonCutoutPlane.distance = -jsonCutoutPlane.distance;
			}
		}
	}

	void ScenePersistenceAPI::SetCutout(RefID const& refID, Cutout const& cutout)
	{
		using namespace SceneAPIDetails;

		auto thdata = GetImpl().thdata_.GetAutoLock();

		// Convert to internal JSON structure for storage
		SJsonCutoutInfo jsonCutoutInfo;

		CutoutBaseToJson(cutout, jsonCutoutInfo);

		SJsonCutout& jsonCutout(jsonCutoutInfo.cutout);
		switch (cutout.cutoutType)
		{
		case ECutoutType::Box:
			jsonCutout.cutoutType = "box";
			if (std::holds_alternative<CutoutBox>(cutout.cutoutData))
			{
				const auto& cutoutBox = std::get<CutoutBox>(cutout.cutoutData);
				jsonCutout.transformFromClip = cutoutBox.transformFromClip;
				jsonCutout.box = SJsonClippingBox();
				CutoutBoxToJson(cutoutBox, *jsonCutout.box);
			}
			else
			{
				BE_ISSUE("Invalid cutout data for box type");
				return;
			}
			break;
		case ECutoutType::Plane:
			jsonCutout.cutoutType = "plane";
			if (std::holds_alternative<CutoutPlane>(cutout.cutoutData))
			{
				const auto& cutoutPlane = std::get<CutoutPlane>(cutout.cutoutData);
				jsonCutout.plane = SJsonClippingPlane();
				CutoutPlaneToJson(cutoutPlane, *jsonCutout.plane, cutout.inverse);
			}
			else
			{
				BE_ISSUE("Invalid cutout data for plane type");
				return;
			}
			break;
		case ECutoutType::Polygons:
			jsonCutout.cutoutType = "polygonSet";
			if (std::holds_alternative<CutoutPolygonSet>(cutout.cutoutData))
			{
				const auto& polygonSet = std::get<CutoutPolygonSet>(cutout.cutoutData);
				jsonCutout.transformFromClip = polygonSet.transformFromClip;
				jsonCutout.polygons = std::vector<SJsonClippingPolygon>();
				jsonCutout.polygons->reserve(polygonSet.polygons.size());
				for (const auto& polygon : polygonSet.polygons)
				{
					SJsonClippingPolygon jsonPolygon;
					jsonPolygon.positions.reserve(polygon.positions.size());
					for (const auto& point : polygon.positions)
					{
						JsonVector jsonPoint;
						Double3ToJsonVector(point, jsonPoint);
						jsonPolygon.positions.push_back(jsonPoint);
					}
					jsonCutout.polygons->push_back(std::move(jsonPolygon));
				}
			}
			else
			{
				BE_ISSUE("Invalid cutout data for polygons type");
				return;
			}
			break;
		}

		thdata->jsonCutoutsMap_[refID] = jsonCutoutInfo;

		// Create a new link for this cutout if needed.
		LinkAPIPtr link = GetImpl().FindLinkByID(refID);
		if (!link)
		{
			link.reset(LinkAPI::New());
			link->SetId(refID);
			link->GetImpl().link_.type = "cutout";
			GetImpl().AddLink(link);
		}
		link->InvalidateDB();
	}

	void ScenePersistenceAPI::InvalidateCutoutLink(RefID const& refID)
	{
		LinkAPIPtr link = GetImpl().FindLinkByID(refID);
		if (link)
		{
			link->InvalidateDB();
		}
		else
		{
			BE_ISSUE("No cutout link found for refID ", refID.ID());
		}
	}

	void ScenePersistenceAPI::UpdateCutoutBaseInfo(RefID const& refID, const CutoutBase& cutoutBase)
	{
		using namespace SceneAPIDetails;

		auto thdata = GetImpl().thdata_.GetAutoLock();
		auto it = thdata->jsonCutoutsMap_.find(refID);
		if (it != thdata->jsonCutoutsMap_.end())
		{
			SJsonCutoutInfo& jsonCutoutInfo = it->second;
			CutoutBaseToJson(cutoutBase, jsonCutoutInfo);
			InvalidateCutoutLink(refID);
		}
		else
		{
			BE_ISSUE("No Json cutout found for refID ", refID.ID(), " while updating cutout base info");
		}
	}

	void ScenePersistenceAPI::UpdateCutoutBox(RefID const& refID, const CutoutBox& boxInfo)
	{
		using namespace SceneAPIDetails;

		auto thdata = GetImpl().thdata_.GetAutoLock();
		auto it = thdata->jsonCutoutsMap_.find(refID);
		if (it != thdata->jsonCutoutsMap_.end())
		{
			SJsonCutoutInfo& jsonCutoutInfo = it->second;
			jsonCutoutInfo.cutout.transformFromClip = boxInfo.transformFromClip;
			BE_ASSERT(jsonCutoutInfo.cutout.box.has_value());
			if (jsonCutoutInfo.cutout.box)
			{
				CutoutBoxToJson(boxInfo, *jsonCutoutInfo.cutout.box);
				InvalidateCutoutLink(refID);
			}
		}
		else
		{
			BE_ISSUE("No Json cutout found for refID ", refID.ID(), " while updating cutout box info");
		}
	}

	void ScenePersistenceAPI::UpdateCutoutPlane(RefID const& refID, const CutoutPlane& planeInfo, bool inverse)
	{
		using namespace SceneAPIDetails;

		auto thdata = GetImpl().thdata_.GetAutoLock();
		auto it = thdata->jsonCutoutsMap_.find(refID);
		if (it != thdata->jsonCutoutsMap_.end())
		{
			SJsonCutoutInfo& jsonCutoutInfo = it->second;
			BE_ASSERT(jsonCutoutInfo.cutout.plane.has_value());
			if (jsonCutoutInfo.cutout.plane)
			{
				CutoutPlaneToJson(planeInfo, *jsonCutoutInfo.cutout.plane, inverse);
				InvalidateCutoutLink(refID);
			}
		}
		else
		{
			BE_ISSUE("No Json cutout found for refID ", refID.ID(), " while updating cutout plane info");
		}
	}

	void ScenePersistenceAPI::UpdateCutoutPolygonTransform(RefID const& refID, const std::array<double, 16>& transform)
	{
		using namespace SceneAPIDetails;
		auto thdata = GetImpl().thdata_.GetAutoLock();
		auto it = thdata->jsonCutoutsMap_.find(refID);
		if (it != thdata->jsonCutoutsMap_.end())
		{
			SJsonCutoutInfo& jsonCutoutInfo = it->second;
			jsonCutoutInfo.cutout.transformFromClip = transform;
			InvalidateCutoutLink(refID);
		}
		else
		{
			BE_ISSUE("No Json cutout found for refID ", refID.ID(), " while updating cutout polygon transform");
		}
	}

	void ScenePersistenceAPI::UpdateCutoutPolygonPoint(RefID const& refID, size_t polygonIndex, size_t pointIndex, double3 const& position)
	{
		using namespace SceneAPIDetails;

		auto thdata = GetImpl().thdata_.GetAutoLock();
		auto it = thdata->jsonCutoutsMap_.find(refID);
		if (it != thdata->jsonCutoutsMap_.end())
		{
			SJsonCutoutInfo& jsonCutoutInfo = it->second;
			BE_ASSERT(jsonCutoutInfo.cutout.polygons.has_value());
			if (jsonCutoutInfo.cutout.polygons
				&& polygonIndex < jsonCutoutInfo.cutout.polygons->size()
				&& pointIndex < jsonCutoutInfo.cutout.polygons->at(polygonIndex).positions.size())
			{
				Double3ToJsonVector(position,
					jsonCutoutInfo.cutout.polygons->at(polygonIndex).positions.at(pointIndex));
				InvalidateCutoutLink(refID);
			}
			else
			{
				BE_ISSUE("Invalid polygon or point index for refID ", refID.ID(), " while updating cutout polygon point");
			}
		}
		else
		{
			BE_ISSUE("No Json cutout found for refID ", refID.ID(), " while updating cutout polygon");
		}
	}

	void ScenePersistenceAPI::RemoveCutout(RefID const& refID)
	{
		LinkAPIPtr link = GetImpl().FindLinkByID(refID);
		if (link)
		{
			link->Delete();
		}
	}

	bool ScenePersistenceAPI::HasCutouts() const
	{
		auto thdata = GetImpl().thdata_.GetRAutoLock();
		return !thdata->jsonCutoutsMap_.empty();
	}

	ECutoutType ScenePersistenceAPI::FindCutoutType(RefID const& refID) const
	{
		auto thdata = GetImpl().thdata_.GetRAutoLock();
		auto it = thdata->jsonCutoutsMap_.find(refID);
		if (it != thdata->jsonCutoutsMap_.end())
		{
			return SceneAPIDetails::StrToCutoutType(it->second.cutout.cutoutType);
		}
		return ECutoutType::ENUM_END;
	}

	std::map<RefID, Cutout> ScenePersistenceAPI::GetCutouts(std::set<ECutoutType> const& filteredTypes /*= {}*/) const
	{
		using namespace SceneAPIDetails;

		auto thdata = GetImpl().thdata_.GetRAutoLock();

		std::map<RefID, Cutout> res;

		const bool bFilterType = !filteredTypes.empty();
		for (auto const& [refId, jsonCutoutInfo] : thdata->jsonCutoutsMap_)
		{
			// Skip removed cutouts.
			LinkAPIPtr link = GetImpl().FindLinkByID(refId);
			if (!link || link->ShouldDelete())
				continue;
			auto const& jsonCutout = jsonCutoutInfo.cutout;
			const ECutoutType cutoutType = StrToCutoutType(jsonCutout.cutoutType);
			if (cutoutType == ECutoutType::ENUM_END)
				continue;
			if (bFilterType && !filteredTypes.contains(cutoutType))
				continue;

			Cutout cutout;
			cutout.cutoutType = cutoutType;
			cutout.appliesTo = jsonCutoutInfo.appliesTo;
			cutout.enabled = jsonCutout.enabled.value_or(true);
			cutout.inverse = jsonCutout.inverse.value_or(false);

			bool hasValidData = false;
			switch (cutoutType)
			{
			case ECutoutType::Box:
				if (jsonCutout.box)
				{
					CutoutBox cutoutBox;
					cutoutBox.transformFromClip = jsonCutout.transformFromClip;
					JsonVectorToDouble3(jsonCutout.box->center, cutoutBox.center);
					JsonVectorToDouble3(jsonCutout.box->halfExtents, cutoutBox.halfExtents);
					if (jsonCutout.box->rotation)
					{
						JsonQuatToDouble4(*jsonCutout.box->rotation, cutoutBox.rotation);
					}
					cutout.cutoutData = cutoutBox;
					hasValidData = true;
				}
				break;
			case ECutoutType::Plane:
				if (jsonCutout.plane)
				{
					CutoutPlane cutoutPlane;
					JsonVectorToDouble3(jsonCutout.plane->normal, cutoutPlane.normal);
					cutoutPlane.distance = jsonCutout.plane->distance;
					cutout.cutoutData = cutoutPlane;
					hasValidData = true;
				}
				break;
			case ECutoutType::Polygons:
				if (jsonCutout.polygons)
				{
					CutoutPolygonSet polygonSet;
					polygonSet.transformFromClip = jsonCutout.transformFromClip;
					polygonSet.polygons.reserve(jsonCutout.polygons->size());
					for (const auto& jsonPolygon : *jsonCutout.polygons)
					{
						CutoutPolygon polygon;
						polygon.positions.reserve(jsonPolygon.positions.size());
						for (const auto& jsonPoint : jsonPolygon.positions)
						{
							double3 point;
							JsonVectorToDouble3(jsonPoint, point);
							polygon.positions.push_back(point);
						}
						polygonSet.polygons.push_back(std::move(polygon));
					}
					cutout.cutoutData = std::move(polygonSet);
					hasValidData = true;
				}
				break;
			default:
				break;
			}
			if (!hasValidData)
			{
				BE_ISSUE("Invalid cutout data for refID ", refId.ID());
				continue;
			}
			res.emplace(refId, cutout);
		}
		return res;
	}

	bool ScenePersistenceAPI::ShouldSave() const
	{
		auto thdata = GetImpl().thdata_.GetRAutoLock();
		if (thdata->ShouldSave())
		{
			return true;
		}
		for (auto const& link : thdata->links_)
		{
			if (link->ShouldSave())
			{
				return true;
			}
		}
		// Timeline is now stored in the scene API (using links), so we need to check if it has unsaved
		// changes (was the root cause of ADO#2174600 for instance).
		if (GetImpl().timeline_
			&& GetImpl().timeline_->HasSomethingToSave())
		{
			return true;
		}
		return false;
	}

	void ScenePersistenceAPI::AsyncSave(std::function<void(bool)>&& onDataSavedFunc /*= {}*/)
	{
		std::function<void(bool)> onSceneSavedFunc = [onSaveCallback = std::move(onDataSavedFunc)](bool bSuccess)
		{
			BE_LOGI("ITwinScene", "Save Scene end");
			if (onSaveCallback)
				onSaveCallback(bSuccess);
		};

		std::shared_ptr<AsyncRequestGroupCallback> callbackPtr =
			std::make_shared<AsyncRequestGroupCallback>(
				std::move(onSceneSavedFunc), GetImpl().isThisValid_);

		auto actualSaveFunc = [this, callbackPtr](bool bCreationSuccess)
		{
			if (callbackPtr->IsValid() && bCreationSuccess && ShouldSave())
			{
				GetImpl().AsyncSave(callbackPtr);
				AsyncSaveLinks(callbackPtr);

				callbackPtr->OnFirstLevelRequestsRegistered();
			}
		};

		bool hasDBId(false);
		std::string name;
		std::string iTwinId;
		{
			auto thdata = GetImpl().thdata_.GetRAutoLock();
			hasDBId = thdata->HasDBIdentifier();
			name = thdata->jsonScene_.displayName;
			iTwinId = thdata->jsonScene_.iTwinId;
		}

		if (!hasDBId && !name.empty() && !iTwinId.empty())
		{
			GetImpl().AsyncCreate(name, iTwinId, std::move(actualSaveFunc), true);
		}
		else
		{
			actualSaveFunc(true);
		}
	}

	void ScenePersistenceAPI::SetShouldSave(bool shouldSave) const
	{
		auto thdata = GetImpl().thdata_.GetAutoLock();
		thdata->SetShouldSave(shouldSave);
	}

	void ScenePersistenceAPI::PrepareCreation(const std::string& name, const std::string& iTwinId)
	{
		auto thdata = GetImpl().thdata_.GetAutoLock();
		thdata->jsonScene_.displayName = name;
		thdata->jsonScene_.iTwinId = iTwinId;
		ITwinAtmosphereSettings defaultAtmo;
		defaultAtmo.heliodonDate = GetDefaultHeliodonDate();
		defaultAtmo.useHeliodon = true;
		defaultAtmo.heliodonLongitude = -77.90736389160156;
		defaultAtmo.heliodonLatitude= 35.857818603515625;
		SetAtmosphere(defaultAtmo);
		SetSceneSettings(ITwinSceneSettings());
		SetShouldSave(false);
		SetTimeline(std::shared_ptr<AdvViz::SDK::ITimeline>(AdvViz::SDK::ITimeline::New()));
	}

	std::vector<std::shared_ptr<AdvViz::SDK::ILink>> ScenePersistenceAPI::GetLinks() const
	{
		std::vector<std::shared_ptr<AdvViz::SDK::ILink>> res;
		auto thdata = GetImpl().thdata_.GetRAutoLock();
		res.reserve(thdata->links_.size());
		for (auto l : thdata->links_)
			res.push_back(l);
		return res;
	}


	void ScenePersistenceAPI::LoadLinks()
	{
		GetImpl().LoadLinks();
	}

	void ScenePersistenceAPI::AddLink(std::shared_ptr<ILink> v)
	{
		auto rv = std::dynamic_pointer_cast<LinkAPI>(v);

		GetImpl().AddLink(rv);

		auto thdata = GetImpl().thdata_.GetAutoLock();
		thdata->InvalidateDB();
	}


	void ScenePersistenceAPI::OnLinkSaved(LinkAPIPtr link, std::string const& idOnServer)
	{
		RefID linkId = link->GetId();
		linkId.SetDBIdentifier(idOnServer);
		if (link->GetSaveStatus() == ESaveStatus::InProgress)
		{
			// Update link ID now that it contains the DB identifier.
			link->SetId(linkId);
			BE_LOGI("ITwinScene", "Add Link for scene " << GetId() << " new link " << (*link));
			if (link->GetImpl().parentLink_)
			{
				link->GetImpl().parentLink_->GetImpl().sublinkId_ = linkId.GetDBIdentifier();
			}
			link->OnSaved();
		}
	}

	void ScenePersistenceAPI::AsyncSaveLinksVec(LinkAPIPtrVec links,
		[[maybe_unused]] bool bSubLink,
		std::shared_ptr<AsyncRequestGroupCallback> callbackPtr_global,
		std::function<void(bool)>&& onLinksSavedFunc)
	{
		std::shared_ptr<Http> const& http = GetImpl().GetHttp();

		// This whole set of requests will count for one
		callbackPtr_global->AddRequestToWait();

		std::function<void(bool)> onLinksVecSavedFunc =
			[onLinksSavedFunc = std::move(onLinksSavedFunc),
			 callbackPtr_global](bool bSuccess)
		{
			if (!callbackPtr_global->IsValid())
				return;

			if (onLinksSavedFunc)
				onLinksSavedFunc(bSuccess);

			callbackPtr_global->OnRequestDone(bSuccess);
		};

		// Use a distinct callback to handle the termination of the saving of this individual vector of
		// links.
		std::shared_ptr<AsyncRequestGroupCallback> callbackPtr =
			std::make_shared<AsyncRequestGroupCallback>(
				std::move(onLinksVecSavedFunc), GetImpl().isThisValid_);

		auto thdata = GetImpl().thdata_.GetRAutoLock();
		const std::string sceneId = thdata->GetDBIdentifier();
		const std::string iTwinId = thdata->jsonScene_.iTwinId;

		for (auto link : links)
		{
			// RealityData and iModel links are saved separately, in iTwin Engage TS. We don't want to save
			// them here as well.
			if (!enableExportOfResources && link->IsRepositoryResource())
			{
				continue;
			}

			RefID const linkId = link->GetId();
			BE_ASSERT(bSubLink || !link->GetImpl().parentLink_);

			// Do not save cutout links if the related cutout has not changed since last save, or if we
			// cannot find the related cutout info (which should not happen, but just in case).
			if (link->GetType() == "cutout")
			{
				if (!link->ShouldSave())
					continue; // cutout has not changed, skip it
				auto itCutout = thdata->jsonCutoutsMap_.find(linkId);
				if (itCutout == thdata->jsonCutoutsMap_.end())
				{
					BE_ASSERT(link->ShouldDelete(), "No cutout info found for cutout link with id ", linkId.ID());
					continue;
				}
			}

			if (!linkId.HasDBIdentifier() && !link->ShouldDelete())
			{
				// New link - use POST request
				link->OnStartSave();

				struct SJsonO2
				{
					std::string id;
				};

				if (link->GetImpl().parentLink_)
				{
					if (!link->GetImpl().parentLink_->HasDBIdentifier())
					{
						continue; //parent post failed, do not post child
					}
					link->SetRef(link->GetImpl().parentLink_->GetDBIdentifier());
				}
				const Http::BodyParams bodyParams(GenerateBody(link, false));

				struct SJsonOut
				{
					std::vector<SJsonO2> objects;
				};
				AsyncPostJson<SJsonOut>(http, callbackPtr,
					[this, link, callbackPtr, sceneId, iTwinId](long httpCode, const Tools::TSharedLockableData<SJsonOut>& joutPtr)
				{
					auto thdata = GetImpl().thdata_.GetRAutoLock();
					auto unlockedJout = joutPtr->GetAutoLock();
					SJsonOut const& jOut = unlockedJout.Get();

					bool bSuccess = (httpCode == 200 || httpCode == 201) && jOut.objects.size() == 1;
					if (bSuccess)
					{
						OnLinkSaved(link, jOut.objects[0].id);
					}
					else
					{
						BE_LOGW("ITwinScene", "Add Link for scene " << sceneId << " failed. Http status: " << httpCode
							<< " with link " << (*link));
					}
					return bSuccess;
				},
					"scenes/" + sceneId + "/objects?iTwinId=" + iTwinId,
					bodyParams);
			}
			else if (link->ShouldDelete() && linkId.HasDBIdentifier())
			{
				if (link->GetImpl().parentLink_)
				{
					if (link->GetImpl().parentLink_->HasDBIdentifier())
					{
						continue; //parent delete failed, do not delete child
					}
				}
				Impl::SJsonInEmpty Jin;
				std::string url("scenes/" + sceneId + "/objects/" + linkId.GetDBIdentifier() + "?iTwinId=" + iTwinId);
				AsyncDeleteJsonNoOutput(http, callbackPtr,
					[this, link, sceneId](long httpCode)
				{
					RefID linkId = link->GetId();
					const bool bSuccess = (httpCode == 200 || httpCode == 204 /* No-Content*/);
					if (bSuccess)
					{
						BE_LOGI("ITwinScene", "Deleted Link with scene ID " << sceneId << " link " << (*link));
						linkId.SetDBIdentifier(""); // reset DB identifier to notify deletion
						link->SetId(linkId);
					}
					else
					{
						BE_LOGW("ITwinScene", "Delete Link failed. Http status: " << httpCode
							<< " scene id: " << sceneId << " link " << (*link));
					}
					return bSuccess;
				},
					url, Jin);
			}
			else if (linkId.HasDBIdentifier() && !link->ShouldDelete())
			{
				// Update link existing on the server (using PATCH request).
				// Note that we don't test ShouldSave here, to avoid missing the saving of "dummy" links.

				link->OnStartSave();

				struct SJsonO2
				{
					std::string id;
				};
				struct SJsonOut
				{
					SJsonO2 object;
				};
				SJsonOut jOut;
				if (link->GetImpl().parentLink_
					&& link->GetImpl().parentLink_->HasDBIdentifier())
				{
					link->SetRef(link->GetImpl().parentLink_->GetDBIdentifier());
				}
				const Http::BodyParams bodyParams(GenerateBody(link, true));
				AsyncPatchJson<SJsonOut>(http, callbackPtr,
					[this, link, callbackPtr, sceneId, iTwinId](long httpCode, const Tools::TSharedLockableData<SJsonOut>& /*joutPtr*/)
				{
					RefID linkId = link->GetId();
					bool bSuccess = (httpCode == 200);
					if (bSuccess)
					{
						BE_LOGI("ITwinScene", "Update Link for scene " << sceneId
							<< " with link " << (*link));
						link->OnSaved();
					}
					else
					{
						BE_LOGW("ITwinScene", "Update Link for scene " << sceneId << " failed. Http status: " << httpCode
							<< " with link " << (*link));
					}
					return bSuccess;
				},
					"scenes/" + sceneId + "/objects/" + linkId.GetDBIdentifier() + "?iTwinId=" + iTwinId,
					bodyParams);
			}
			//else nothing to do, id is empty so the link is not on the server
		}

		callbackPtr->OnFirstLevelRequestsRegistered();
	}

	void ScenePersistenceAPI::AsyncSaveLinks(std::shared_ptr<AsyncRequestGroupCallback> callbackPtr)
	{
		auto sublinks = GenerateSubLinks();
		auto prelinks = GeneratePreLinks();

		// The order matters: pre-links must be saved before main links, which themselves must be saved
		// before sub-links!

		// 1. Pre-links (for timeline)
		AsyncSaveLinksVec(prelinks, false, callbackPtr,
			[prelinks, sublinks, this, callbackPtr](bool bSuccess)
		{
			if (!callbackPtr->IsValid())
				return;
			auto timeline = GetTimeline();
			for (auto link : prelinks)
			{
				auto clipp = timeline->GetClipByRefID(link->GetImpl().GetId());
				if (!clipp)
					continue;
				if (link->HasDBIdentifier())
				{
					clipp->SetDBIdentifier(link->GetDBIdentifier());
					if (!link->ShouldSave())
					{
						clipp->OnSaved();
						// For SceneAPI, keyframes are saved together with clips
						clipp->OnKeyframesSaved();
					}
				}
			}
			if (timeline)
			{
				bool bDeleteSuccess = true;
				for (auto clipp : timeline->GetObsoleteClips())
				{
					bool deletionFailed = false;
					for (auto link : prelinks)
					{
						if (clipp->GetId() == link->GetId())
						{
							// Upon deletion notification, we reset the DB identifier (see AsyncSaveLinksVec
							// above, part 'link->ShouldDelete()') so we test the DB identifier to know if
							// the opeation was successful.
							deletionFailed = link->HasDBIdentifier();
							break;
						}
					}
					if (deletionFailed)
					{
						bDeleteSuccess = false;
					}
					else
					{
						timeline->RemoveObsoleteClip(clipp);
					}
				}
				if (bSuccess && bDeleteSuccess)
				{
					timeline->OnSaved();
				}
			}
		

			// 2. Main links (must be saved *after* pre-links).
			auto thdata = GetImpl().thdata_.GetRAutoLock();
			AsyncSaveLinksVec(thdata->links_, false, callbackPtr,
				[sublinks, this, callbackPtr](bool /*bSuccess*/)
			{
				if (!callbackPtr->IsValid())
					return;

				// Actually remove links which were deleted on the server
				auto thdata = GetImpl().thdata_.GetAutoLock();
				std::erase_if(thdata->links_, [](const std::shared_ptr<LinkAPI>& l)
				{
					return l->ShouldDelete() && !l->HasDBIdentifier();
				});

				// 3. Sub-links (must be saved *after* the main links).
				AsyncSaveLinksVec(sublinks, true, callbackPtr, {});
			});
		});
	}

	std::shared_ptr<AdvViz::SDK::ILink> ScenePersistenceAPI::MakeLink()
	{
		return std::shared_ptr<AdvViz::SDK::ILink>(LinkAPI::New());
	}

	template <typename T>
	std::string ToPostString(const T& t)
	{
		struct SJSONObjects
		{
			std::vector<T> objects;
		};
		SJSONObjects jobs;
		jobs.objects.push_back(t);
		return Json::ToString(jobs);
	}

	template <typename TData>
	struct SJsonLinkDataHolder
	{
		// only for POST:
		std::optional<std::string> version;
		std::optional<std::string> kind;
		// common to POST and PATCH:
		TData data;
		std::optional<std::string> displayName;
	};

	std::string ScenePersistenceAPI::GenerateBody(const std::shared_ptr<LinkAPI>& link, bool forPatch, bool ignoreTimelineID)
	{
		using namespace SceneAPIDetails;

		if (link->IsRepositoryResource())
		{
			auto const repositoryInfo = link->GetRepositoryResourceInfo();
			BE_ASSERT(repositoryInfo.has_value()
				&& !repositoryInfo->strClass.empty()
				&& !repositoryInfo->repositoryId.empty(),
				"Repository resource link must have valid repository info");

			std::string iTwinId;
			{
				auto thdata = GetImpl().thdata_.GetRAutoLock();
				iTwinId = thdata->jsonScene_.iTwinId;
			}

			struct SJsonRepositoryResourceData
			{
				std::string id;
				rfl::Rename<"class", std::string> type;
				std::string repositoryId;
				std::string iTwinId;
			};
			struct SJsonRepositoryResource
			{
				// only for POST:
				std::optional<std::string> version;
				std::optional<std::string> kind;
				// common to POST and PATCH:
				SJsonRepositoryResourceData data;
				std::optional<bool> visible;
			};

			SJsonRepositoryResource Jin;
			if (link->HasVisibility())
			{
				Jin.visible = link->GetVisibility();
			}
			else
			{
				Jin.visible = true;
			}
			Jin.data.id = link->GetRef();
			Jin.data.iTwinId = iTwinId;
			Jin.data.repositoryId = repositoryInfo->repositoryId;
			Jin.data.type = repositoryInfo->strClass;

			if (forPatch)
			{
				return Json::ToString(Jin);
			}
			else
			{
				Jin.version = "1.0.0";
				Jin.kind = "RepositoryResource";
				return ToPostString(Jin);
			}
		}
		else if (link->GetType() == "camera")
		{
			using SJsonCameraHolder = SJsonLinkDataHolder<SJsonCamera>;
			SJsonCameraHolder Jin;
			Jin.displayName = link->GetRef();
			TCameraToJson(*link, Jin.data);

			if (forPatch)
			{
				return Json::ToString(Jin);
			}
			else
			{
				Jin.version = "1.0.0";
				Jin.kind = "View3d";
				return ToPostString(Jin);
			}
		}
		else if (link->GetType() == "atmosphere")
		{
			struct SJsonAtmosphereData
			{
				Impl::SJSonAtmosphere atmosphere;
			};
			using SJSonAtmosphereHolder = SJsonLinkDataHolder<SJsonAtmosphereData>;
			SJSonAtmosphereHolder Jin;

			{
				auto thdata = GetImpl().thdata_.GetRAutoLock();
				Jin.data.atmosphere = thdata->jsonAtmo_;
			}

			if (forPatch)
			{
				return Json::ToString(Jin);
			}
			else
			{
				Jin.version = "1.0.0";
				Jin.kind = "UnrealAtmosphericStyling";
				return ToPostString(Jin);
			}
		}
		else if (link->GetType() == "SceneSettings")
		{
			struct SJsonSceneSettingsData
			{
				double quality = 0.5;
				std::vector<double> adjustment;
			};
			using SJsonSceneSettings = SJsonLinkDataHolder<SJsonSceneSettingsData>;
			SJsonSceneSettings Jin;

			auto thdata = GetImpl().thdata_.GetRAutoLock();
			SJsonSceneSettingsData& inData = Jin.data;
			inData.quality = thdata->jsonSS_.qualityGoogleTiles / 100;
			double ql = thdata->jsonSS_.qualityGoogleTiles;
			if (fabs(ql) < 1e-6)
			{
				ql = 1e-6;
			}
			if (!thdata->jsonSS_.displayGoogleTiles)
			{
				ql = -ql;
			}
			inData.adjustment.push_back(ql);

			if (thdata->jsonSS_.geoLocation)
			{
				inData.adjustment.push_back((*thdata->jsonSS_.geoLocation)[0]);
				inData.adjustment.push_back((*thdata->jsonSS_.geoLocation)[1]);
				inData.adjustment.push_back((*thdata->jsonSS_.geoLocation)[2]);
			}

			if (forPatch)
			{
				return Json::ToString(Jin);
			}
			else
			{
				Jin.version = "1.0.0";
				Jin.kind = "GoogleTilesStyling";
				return ToPostString(Jin);
			}
		}
		else if (link->GetType() == "timeline")
		{
			struct SJsonTimelineData
			{
				std::vector<std::string> animations;
			};

			using SJsonTimeline = SJsonLinkDataHolder<SJsonTimelineData>;
			SJsonTimeline Jin;
			SJsonTimelineData& inData = Jin.data;

			auto tl = GetTimeline();
			if (tl)
			{
				inData.animations.reserve(tl->GetClipCount());
				for (size_t i(0); i < tl->GetClipCount(); i++)
				{
					auto clipp = tl->GetClipByIndex(i);
					if (!clipp)
						continue;
					if ((*clipp)->HasDBIdentifier())
						inData.animations.push_back((*clipp)->GetDBIdentifier());
				}
			}

			if (forPatch)
			{
				return Json::ToString(Jin);
			}
			else
			{
				Jin.version = "1.0.0";
				Jin.kind = "Movie";
				return ToPostString(Jin);
			}
		}
		else if (link->GetType() == "clip")
		{
			auto tl = GetTimeline();
			auto clipp = tl->GetClipByRefID(link->GetImpl().GetId());
			if (!clipp)
				return "";

			struct SJsonScheduleSimulation
			{
				std::string timelineId;
				int64_t timePoint = 0;
			};
			struct SJsonSettings
			{
				Impl::SJSonAtmosphere atmosphere;
			};
			struct SJsonFrameData
			{
				SJsonCamera camera;
				std::optional<SJsonSettings> settings;
				std::optional<SJsonScheduleSimulation> schedule;
			};
			struct SJsonClipData
			{
				std::vector<double> input;
				std::vector<SJsonFrameData> output;
			};

			using SJsonClip = SJsonLinkDataHolder<SJsonClipData>;
			SJsonClip Jin;
			Jin.displayName = clipp->GetName();

			SJsonClipData& inData = Jin.data;
			inData.input.reserve(clipp->GetKeyframeCount());
			inData.output.reserve(clipp->GetKeyframeCount());
			for (size_t idx(0); idx < clipp->GetKeyframeCount(); ++idx)
			{
				auto kf = clipp->GetKeyframeByIndex(idx);
				if (!*kf) continue;
				auto kdata = (*kf)->GetData();
				if (!kdata.camera)
				{
					continue;
				}
				inData.input.push_back(kdata.time);

				SJsonFrameData o;
				TCameraToJson(*kdata.camera, o.camera);
				if (kdata.atmo)
				{
					o.settings = SJsonSettings();
					o.settings->atmosphere.fog = kdata.atmo->fog;
					o.settings->atmosphere.weather = kdata.atmo->cloudCoverage;
					o.settings->atmosphere.heliodonDate = kdata.atmo->time;
					o.settings->atmosphere.heliodonLatitude = kdata.atmo->heliodonLatitude.get();
					o.settings->atmosphere.heliodonLongitude = kdata.atmo->heliodonLongitude.get();
					o.settings->atmosphere.sunAzimuth = kdata.atmo->sunAzimuth.get();
					o.settings->atmosphere.sunPitch = kdata.atmo->sunPitch.get();
					if(o.settings->atmosphere.sunPitch>180)
						o.settings->atmosphere.sunPitch -= 360;
					o.settings->atmosphere.HDRIZRotation = kdata.atmo->HDRIZRotation.get();
					o.settings->atmosphere.sunIntensity = kdata.atmo->sunIntensity.get();
					o.settings->atmosphere.HDRIImage = kdata.atmo->HDRIImage.get();
					o.settings->atmosphere.useHeliodon = kdata.atmo->useHeliodon.get();
					o.settings->atmosphere.exposure = kdata.atmo->exposure.get();
				}
				if (kdata.synchro && !kdata.synchro->date.empty() && !kdata.synchro->scheduleId().empty())
				{
					std::chrono::sys_time<std::chrono::milliseconds> tp;
					std::istringstream is{ kdata.synchro->date };
					is >> std::chrono::parse("%FT%TZ", tp);
					if (is.fail())
					{
						BE_ISSUE("unable to parse string");
					}
					else
					{
						o.schedule = SJsonScheduleSimulation();
						o.schedule->timePoint = tp.time_since_epoch().count();
						if (ignoreTimelineID)
							o.schedule->timelineId ="0x30";
						else
							o.schedule->timelineId = kdata.synchro->scheduleId();
					}
				}
				inData.output.push_back(o);
			}

			if (forPatch)
			{
				return Json::ToString(Jin);
			}
			else
			{
				Jin.version = "1.0.0";
				Jin.kind = "CameraAnimation";
				return ToPostString(Jin);
			}
		}
		else if (link->GetType() == "decoration" || link->GetType() == "DecorationScene")
		{
			struct SJsonDecorationData
			{
				std::string decorationId;
			};
			using SJsonDecoration = SJsonLinkDataHolder<SJsonDecorationData>;
			SJsonDecoration Jin;
			Jin.data.decorationId = DSIDtoSceneAPIGuid(link->GetRef());
			Jin.displayName = link->GetType();

			if (forPatch)
			{
				return Json::ToString(Jin);
			}
			else
			{
				Jin.version = "1.0.0";
				Jin.kind = "MaterialDecoration";
				return ToPostString(Jin);
			}
		}
		else if (link->GetType() == "adjustment")
		{
			struct SJsonInDataList
			{
				std::string shownList = "";
				std::string hiddenList = "";
			};
			struct SJsonAdjustmentData
			{
				std::vector<double> adjustment;
				SJsonInDataList categories; //temp until it comes optional
				SJsonInDataList models;//temp until it comes optional
				//std::optional<std::string> displayName;
			};
			struct SJsonAdjustment
			{
				// only for POST:
				std::optional<std::string> version;
				std::optional<std::string> kind;
				// common to POST and PATCH:
				SJsonAdjustmentData data;
				std::optional<std::string> displayName;
				std::optional<std::string> relatedId;
			};

			SJsonAdjustment Jin;

			SJsonAdjustmentData& data = Jin.data;
			data.adjustment.reserve(
				(link->HasTransform() ? 12 : 0) + (link->HasQuality() ? 1 : 0));
			if (link->HasTransform())
			{
				auto tr = link->GetTransform();
				for (int i = 0; i < 12; ++i)
				{
					data.adjustment.push_back(tr[i]);
				}
			}
			if (link->HasQuality())
			{
				double ql = link->GetQuality();
				if (fabs(ql) < 1e-6)
				{
					ql = 1e-6;
				}
				if (link->HasVisibility() && !link->GetVisibility())
					data.adjustment.push_back(-ql);
				else
					data.adjustment.push_back(ql);
			}
			Jin.displayName = link->GetType();

			if (forPatch)
			{
				//Jin.relatedId = link->GetRef();
				return Json::ToString(Jin);
			}
			else
			{
				Jin.version = "1.0.0";
				Jin.kind = "iModelVisibility";
				Jin.relatedId = link->GetRef();
				return ToPostString(Jin);
			}
		}
		else if (link->GetType() == "cutout")
		{
			// Find the cutout info related to this link.
			auto thdata = GetImpl().thdata_.GetRAutoLock();
			auto itCutout = thdata->jsonCutoutsMap_.find(link->GetId());
			if (itCutout == thdata->jsonCutoutsMap_.end())
			{
				BE_ISSUE("No cutout info found for cutout link with id ", link->GetId().ID());
				return "";
			}
			using SJsonCutoutIn = SJsonLinkDataHolder<SJsonCutoutInfo>;
			SJsonCutoutIn Jin;
			Jin.data = itCutout->second;

			if (forPatch)
			{
				return Json::ToString(Jin);
			}
			else
			{
				Jin.version = "2.0.0";
				Jin.kind = "Cutout";
				return ToPostString(Jin);
			}
		}
		BE_ISSUE("Unknown Link Type", link->GetType());
		return "";
	}

	ScenePersistenceAPI::LinkAPIPtrVec ScenePersistenceAPI::GenerateSubLinks()
	{
		LinkAPIPtrVec res;
		// Disable saving of adjustments if they are currently saved in the TypeScript side of iTwin Engage.
		if (!enableExportOfResources)
		{
			return res;
		}
		auto thdata = GetImpl().thdata_.GetRAutoLock();
		for (auto link : thdata->links_)
		{
			BE_ASSERT(!link->GetImpl().parentLink_, "main links should not have parents");

			if (link->IsRepositoryResource())
			{
				if (link->HasTransform() || link->HasQuality())
				{
					std::shared_ptr<AdvViz::SDK::LinkAPI> nulink(AdvViz::SDK::LinkAPI::New());
					if (link->HasTransform())
					{
						nulink->SetTransform(link->GetTransform());
					}
					if (link->HasQuality())
					{
						nulink->SetQuality(link->GetQuality());
					}
					if (link->HasVisibility())
					{
						nulink->SetVisibility(link->GetVisibility());
					}
					nulink->SetType("adjustment");
					nulink->SetRef(link->GetDBIdentifier());
					nulink->SetShouldSave(link->ShouldSave());
					nulink->Delete(link->ShouldDelete());
					nulink->GetImpl().parentLink_ = link;
					nulink->GetImpl().SetDBIdentifier(link->GetImpl().sublinkId_);
					res.push_back(nulink);
				}
			}
		}
		return res;
	}

	void ScenePersistenceAPI::SetTimeline(const std::shared_ptr<AdvViz::SDK::ITimeline>& timeline)
	{
		GetImpl().timeline_ = timeline;
	}

	std::shared_ptr<AdvViz::SDK::ITimeline> ScenePersistenceAPI::GetTimeline()
	{
		return GetImpl().timeline_;
	}

	ScenePersistenceAPI::LinkAPIPtrVec ScenePersistenceAPI::GeneratePreLinks()
	{
		LinkAPIPtrVec res;
		auto timeline = GetTimeline();
		if (!timeline)
			return res;
		timeline->OnStartSave();
		res.reserve(timeline->GetClipCount() + timeline->GetObsoleteClips().size());
		for (size_t i(0); i < timeline->GetClipCount(); i++)
		{
			auto clipp = timeline->GetClipByIndex(i);
			if (!clipp)
				continue;
			(*clipp)->OnStartSave();
			// Here keyframes will be saved together with clips:
			(*clipp)->OnStartSaveKeyframes();
			std::shared_ptr<AdvViz::SDK::LinkAPI> nulink(AdvViz::SDK::LinkAPI::New());
			nulink->SetType("clip");
			nulink->SetName((*clipp)->GetName());
			nulink->SetId((*clipp)->GetId());
			nulink->SetShouldSave(true);
			res.push_back(nulink);
		}
		for (auto clipp : timeline->GetObsoleteClips())
		{
			std::shared_ptr<AdvViz::SDK::LinkAPI> nulink(AdvViz::SDK::LinkAPI::New());
			nulink->SetType("clip");
			nulink->SetName(clipp->GetName());
			nulink->SetId(clipp->GetId());
			nulink->Delete(true);
			res.push_back(nulink);
		}
		return res;

	}

	void ScenePersistenceAPI::SetDefaultHttp(std::shared_ptr<Http> http)
	{
		creds.SetDefaultHttp(http);
	}

	/*static*/ double ScenePersistenceAPI::GetDefaultCameraAspectRatio()
	{
		return SceneAPIDetails::defaultCameraAspectRatio.load();
	}

	/*static*/ void ScenePersistenceAPI::SetDefaultCameraAspectRatio(double aspectRatio)
	{
		SceneAPIDetails::defaultCameraAspectRatio.store(aspectRatio);
	}

	/*static*/ void ScenePersistenceAPI::ResetCameraHandedness()
	{
		SceneAPIDetails::cameraHandedness = 0.0;
	}

	/*static*/ void ScenePersistenceAPI::SetCameraHandedness(double value)
	{
		BE_ASSERT(value == 1.0 || value == -1.0, "handedness must be +1 or -1");
		SceneAPIDetails::cameraHandedness = (value < 0.) ? -1.0 : 1.0;
	}

	/*static*/ double ScenePersistenceAPI::GetCameraHandedness()
	{
		double const value = SceneAPIDetails::cameraHandedness;
		// Camera placements cannot be (de)serialized correctly before the georeference has
		// been initialized: see IGCSTransform::GetHandedness.
		BE_ASSERT(value != 0.0, "camera handedness was not initialized");
		return (value < 0.) ? -1. : 1.; // fall back to the orientation-preserving convention
	}

	/*static*/ bool ScenePersistenceAPI::IsCameraHandednessInitialized()
	{
		return SceneAPIDetails::cameraHandedness != 0.0;
	}

	namespace
	{
		//! Rebuilds a deferred camera placement. Returns true if the basis was resolved
		//! (or if there was nothing to do).
		template <typename TCameraSDKData>
		bool ResolveCameraBasis(TCameraSDKData& data, double handedness, std::string const& logName)
		{
			if (!data.pendingCameraBasis)
				return true;
			auto const& basis = *data.pendingCameraBasis;
			dmat3x4 m{};
			bool const ok = TransformFromCameraVectors(
				basis.direction, basis.up, basis.position, handedness, m);
			if (ok)
				data.transform = m;
			else
				BE_LOGW("ITwinScene", "Invalid camera vectors for " << logName);
			data.pendingCameraBasis.reset();
			return ok;
		}
	}

	void ScenePersistenceAPI::ResolvePendingCameraBases()
	{
		using namespace SceneAPIDetails;

		double const handedness = GetCameraHandedness();
		for (auto const& link : GetLinks())
		{
			auto const linkAPI = std::dynamic_pointer_cast<LinkAPI>(link);
			if (!linkAPI)
				continue;
			auto& linkData = linkAPI->GetImpl().link_;
			ResolveCameraBasis(linkData, handedness, "link " + linkData.ref);
		}

		// Key-frame cameras are parsed from the same response as the links, so they are
		// deferred as well.
		if (auto const timeline = GetTimeline())
			timeline->ResolvePendingCameraBases(handedness);
	}

	std::string ScenePersistenceAPI::ExportHDRIAsJson(ITwinHDRISettings const& hdri) const
	{
		return GetImpl().ExportHDRIAsJson(hdri);
	}

	bool ScenePersistenceAPI::ConvertHDRIJsonFileToKeyValueMap(std::filesystem::path const& jsonPath, KeyValueStringMap& outMap) const {
		return GetImpl().ConvertHDRIJsonFileToKeyValueMap(jsonPath, outMap);
	}

	void ScenePersistenceAPI::AsyncRefreshLinks(std::function<void(expected<void, std::string> const&)> callback)
	{
		auto thdata = GetImpl().thdata_.GetRAutoLock();
		if (thdata->HasDBIdentifier())
		{
			GetImpl().AsyncLoadLinks(callback);
		}
		else if (callback)
		{
			callback(make_unexpected("No ID set"));
		}
	}

	void ScenePersistenceAPI::EnableExportOfResources(bool bEnable)
	{
		enableExportOfResources = bEnable;
	}

	namespace
	{
		struct JsonSceneWithId
		{
			std::string displayName;
			std::string iTwinId;
			std::string id;
		};
	}

	AdvViz::expected<ScenePtrVector, HttpError> GetITwinScenesAPI(
		const std::string& iTwinId)
	{
		std::shared_ptr<Http> const& http = creds.GetHttp();
		if (!http)
		{
			return make_unexpected(HttpError{
				.message = "No Http support to retrieve scenes",
				.httpCode = -2});
		}
		ScenePtrVector scenes;
		auto ret = ITwinAPI::GetPagedData<"scenes", JsonSceneWithId>(http,
			"scenes?iTwinId=" + iTwinId,
			{} /* extra headers*/,
			[&scenes, iTwinId](JsonSceneWithId const& row) -> expected<void, HttpError>
		{
			std::shared_ptr<ScenePersistenceAPI> scene(ScenePersistenceAPI::New());
			if (scene->Get(iTwinId, row.id))
			{
				scenes.push_back(scene);
			}
			return {};
		});
		if (!ret)
		{
			return make_unexpected(ret.error());
		}
		return scenes;
	}

	void AsyncGetITwinSceneInfosAPI(const std::string& iTwinId,
		std::function<void(expected<SceneInfoVec, HttpError>)>&& inCallback,
		Http::EAsyncCallbackExecutionMode asyncCBExecMode /*= Default*/)
	{
		std::shared_ptr<Http> http = creds.GetHttp();
		if (!http)
		{
			inCallback(make_unexpected(HttpError{
					.message = "No Http support to retrieve scene infos",
					.httpCode = -2
				})
			);
			return;
		}

		std::shared_ptr<std::mutex> scenesMutex = std::make_shared<std::mutex>();
		std::shared_ptr<SceneInfoVec> sceneInfos = std::make_shared<SceneInfoVec>();

		ITwinAPI::AsyncGetPagedDataVector<"scenes", JsonSceneWithId>(http,
			"scenes?iTwinId=" + iTwinId,
			{} /*headers*/,
			/* Receive-Vector callback */
			[scenesMutex, sceneInfos](std::vector<JsonSceneWithId> const& rows) -> expected<void, HttpError>
		{
			std::lock_guard<std::mutex> lock(*scenesMutex);

			sceneInfos->reserve(sceneInfos->size() + rows.size());
			for (JsonSceneWithId const& row : rows)
			{
				sceneInfos->emplace_back(SceneInfo{
					.id = row.id,
					.iTwinId = row.iTwinId,
					.displayName = row.displayName
				});
			}
			return {};
		},
			/* OnFinish callback */
			[iTwinId, callback = std::move(inCallback), scenesMutex, sceneInfos](expected<void, HttpError> const& exp)
		{
			if (exp)
			{
				std::lock_guard<std::mutex> lock(*scenesMutex);
				BE_LOGI("ITwinScene", "[SceneAPI] Found " << sceneInfos->size() << " Scenes(s) for iTwin " << iTwinId);
				callback(*sceneInfos);
			}
			else
			{
				BE_LOGW("ITwinScene", "Fetching scene infos from SceneAPI failed for iTwin " << iTwinId
					<< ". " << exp.error().message
					<< " (status: " << exp.error().httpCode << ")");
				callback(make_unexpected(exp.error()));
			}
		},
			asyncCBExecMode);
	}

	LinkAPI::Impl& LinkAPI::GetImpl() const
	{
		return *impl_;
	}

	const std::string& LinkAPI::GetType() const
	{
		return GetImpl().link_.type;
	}

	const std::string& LinkAPI::GetRef() const
	{
		return GetImpl().link_.ref;
	}

	std::string LinkAPI::GetName() const
	{
		if (GetImpl().link_.name.has_value())
			return GetImpl().link_.name.value();
		return "";

	}

	std::pair<std::string, std::array<float, 3>> LinkAPI::GetGCS() const
	{
		std::pair<std::string, std::array<float, 3>> res("", { 0.f, 0.f, 0.f });
		if (HasGCS())
		{
			res = std::make_pair(GetImpl().link_.gcs->wkt, GetImpl().link_.gcs->center);
		}
		return res;
	}


	bool LinkAPI::GetVisibility() const
	{
		return GetImpl().link_.visibility.value_or(true);
	}

	double LinkAPI::GetQuality() const
	{
		return GetImpl().link_.quality.value_or(1.0);
	}

	double LinkAPI::GetFov() const
	{
		return GetImpl().link_.fov.value_or(1.0);
	}

	double LinkAPI::GetAspectRatio() const
	{
		return GetImpl().link_.aspectRatio.value_or(1.0);
	}

	dmat3x4 LinkAPI::GetTransform() const
	{
		if (GetImpl().link_.transform.has_value())
		{
			dmat3x4 mat;
			std::memcpy(&mat[0], GetImpl().link_.transform->data(), 12 * sizeof(double));
			return mat;
		}
		return Identity34;
	}

	void LinkAPI::SetType(const std::string& value)
	{
		GetImpl().SetType(value);
	}

	void LinkAPI::SetRef(const std::string& value)
	{
		GetImpl().SetRef(value);
	}

	void LinkAPI::SetName(const std::string& value)
	{
		GetImpl().SetName(value);
	}

	void LinkAPI::SetGCS(const std::string& v1, const std::array<float, 3>& v2)
	{
		GetImpl().SetGCS(v1, v2);
	}

	void LinkAPI::SetVisibility(bool v)
	{
		GetImpl().SetVisibility(v);
	}

	void LinkAPI::SetQuality(double v)
	{
		GetImpl().SetQuality(v);
	}

	void LinkAPI::SetFov(double v)
	{
		GetImpl().SetFov(v);
	}

	void LinkAPI::SetAspectRatio(double v)
	{
		GetImpl().SetAspectRatio(v);
	}

	void LinkAPI::SetTransform(const dmat4x3& v)
	{
		GetImpl().SetTransform(v);
	}

	bool LinkAPI::HasName() const
	{
		return GetImpl().link_.name.has_value();
	}

	bool LinkAPI::HasGCS() const
	{
		return GetImpl().link_.gcs.has_value();
	}

	bool LinkAPI::HasVisibility() const
	{
		return GetImpl().link_.visibility.has_value();
	}

	bool LinkAPI::HasQuality() const
	{
		return GetImpl().link_.quality.has_value();
	}

	bool LinkAPI::HasFov() const
	{
		return GetImpl().link_.fov.has_value();
	}

	bool LinkAPI::HasAspectRatio() const
	{
		return GetImpl().link_.aspectRatio.has_value();
	}

	bool LinkAPI::HasTransform() const
	{
		return GetImpl().link_.transform.has_value();
	}


	LinkAPI::LinkAPI() : impl_(new Impl)
	{

	}

	LinkAPI::~LinkAPI() {}


	const RefID& LinkAPI::GetId() const
	{
		return GetImpl().GetId();
	}
	void LinkAPI::SetId(const RefID& id)
	{
		GetImpl().SetId(id);
	}

	ESaveStatus LinkAPI::GetSaveStatus() const
	{
		return GetImpl().GetSaveStatus();
	}
	void LinkAPI::SetSaveStatus(ESaveStatus status)
	{
		GetImpl().SetSaveStatus(status);
	}

	void LinkAPI::Delete(bool value)
	{
		GetImpl().Delete(value);
	}

	bool LinkAPI::ShouldDelete() const
	{
		return GetImpl().shouldDelete_;
	}

	bool LinkAPI::IsRepositoryResource() const
	{
		return GetImpl().link_.repositoryResourceInfo.has_value();
	}

	std::optional<LinkAPI::RepositoryResourceInfo> LinkAPI::GetRepositoryResourceInfo() const
	{
		return GetImpl().link_.repositoryResourceInfo;
	}

	void SetSceneAPIConfig(const Config::SConfig& c)
	{
		creds.customServerConfig = c;
	}

}
