/*--------------------------------------------------------------------------------------+
|
|     $Source: AuthorizationSecurityTest.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/

// Regression tests for the hardening of the loopback OAuth flow:
//  - 'state' and PKCE verifier come from the OS CSPRNG, independently from each other,
//  - they cannot be reproduced by enumerating timestamps (the former implementation seeded a
//    std::mt19937 with the current time),
//  - a loopback listener that cannot be started aborts the authorization *before* the
//    authorization request is created / the browser is launched.

#if WITH_DEV_AUTOMATION_TESTS && WITH_TESTS

#include <ITwinWebServices/ITwinAuthorizationManager.h>

#include <Tests/ITwinAutomationTestBaseNoLogs.h>

#include <EncryptionContextOpenSSL.h>
#include <Containers/Set.h>
#include <Misc/AutomationTest.h>
#include <Misc/LowLevelTestAdapter.h>
#include <Misc/Base64.h>
#include <Misc/Parse.h>
#include <Misc/ScopeExit.h>
#include <HAL/PlatformProcess.h>
#include <IPAddress.h>
#include <SocketSubsystem.h>
#include <Sockets.h>

#include <Compil/BeforeNonUnrealIncludes.h>
#	include <Core/ITwinAPI/ITwinAuthObserver.h>
#	include <Core/Network/IHttpRouter.h>
#	include <Core/Tools/SecureRandom.h>
#	include <chrono>
#	include <cstring>
#	include <random>
#include <Compil/AfterNonUnrealIncludes.h>


namespace
{
	constexpr AdvViz::SDK::EITwinEnvironment SecTestEnv = AdvViz::SDK::EITwinEnvironment::Dev;

	/// Shared between a test and the router mock it installs.
	struct FSecRouteSpy
	{
		int BindCount = 0;
		int Port = 0;
		bool bAllowBind = true;
	};
	using FSecRouteSpyPtr = std::shared_ptr<FSecRouteSpy>;

	/// Fake IHttpRouter: never opens a socket, and can be told to fail to bind.
	class FSecHttpRouterMock : public AdvViz::SDK::IHttpRouter
	{
	public:
		explicit FSecHttpRouterMock(FSecRouteSpyPtr const& InSpy) : Spy(InSpy) {}

		struct FHandle : public AdvViz::SDK::IHttpRouter::RouteHandle
		{
			bool bBound = false;
			virtual bool IsValid() const override { return bBound; }
		};

		virtual RouteHandlePtr MakeRouteHandler() const override
		{
			return std::make_shared<FHandle>();
		}

		virtual bool BindRoute(
			RouteHandlePtr& RouteHandle,
			int Port, std::string const& /*RedirectUriEndpoint*/, AdvViz::SDK::EVerb /*Verb*/,
			RequestHandlerCallback const& /*RequestHandlerCB*/) const override
		{
			Spy->BindCount++;
			Spy->Port = Port;
			if (!Spy->bAllowBind)
			{
				return false;
			}
			if (!RouteHandle)
			{
				RouteHandle = MakeRouteHandler();
			}
			std::static_pointer_cast<FHandle>(RouteHandle)->bBound = true;
			return true;
		}

		virtual bool UnbindRoute(RouteHandlePtr const& RouteHandle) const override
		{
			auto const Handle = std::static_pointer_cast<FHandle>(RouteHandle);
			if (!Handle || !Handle->bBound)
			{
				return false;
			}
			Handle->bBound = false;
			return true;
		}

	private:
		FSecRouteSpyPtr Spy;
	};

	/// Installs the router mock, and restores the production factory on destruction.
	class [[nodiscard]] FSecScopedRouterMock
	{
	public:
		explicit FSecScopedRouterMock(FSecRouteSpyPtr const& InSpy)
		{
			AdvViz::SDK::IHttpRouter::SetNewFct([Spy = InSpy]() {
				AdvViz::SDK::IHttpRouter* p(
					static_cast<AdvViz::SDK::IHttpRouter*>(new FSecHttpRouterMock(Spy)));
				return p;
			});
		}
		~FSecScopedRouterMock()
		{
			FITwinAuthorizationManager::RestoreHttpRouterFactory();
		}
		FSecScopedRouterMock(FSecScopedRouterMock const&) = delete;
		FSecScopedRouterMock& operator=(FSecScopedRouterMock const&) = delete;
	};

	class FSecAuthObserver : public AdvViz::SDK::ITwinAuthObserver
	{
	public:
		bool bDone = false;
		bool bSuccess = false;
		std::string Error;
		std::shared_ptr<std::atomic_bool> IsThisValid = std::make_shared<std::atomic_bool>(true);

		~FSecAuthObserver() { *IsThisValid = false; }

		virtual void OnAuthorizationDone(bool bInSuccess, std::string const& InError) override
		{
			bSuccess = bInSuccess;
			Error = InError;
			bDone = true;
		}
	};

	/// Starts from a pristine manager for SecTestEnv, isolated from the real application's files.
	AdvViz::SDK::ITwinAuthManager::SharedInstance MakePristineManager(TCHAR const* FileSuffixPrefix)
	{
		AdvViz::SDK::ITwinAuthManager::ResetInstanceForTesting(SecTestEnv);
		FITwinAuthorizationManager::SetupTestMode(SecTestEnv,
			FString::Printf(TEXT("%s_%d"), FileSuffixPrefix, FPlatformProcess::GetCurrentProcessId()));
		FITwinAuthorizationManager::DeleteTokenFile(SecTestEnv);
		return AdvViz::SDK::ITwinAuthManager::GetInstance(SecTestEnv);
	}

	void ReleaseManager()
	{
		if (auto const Mngr = AdvViz::SDK::ITwinAuthManager::GetInstance(SecTestEnv))
		{
			Mngr->Logout();
		}
		AdvViz::SDK::ITwinAuthManager::ResetInstanceForTesting(SecTestEnv);
		FITwinAuthorizationManager::DeleteTokenFile(SecTestEnv);
	}

	bool ExtractUrlParam(FString const& Url, TCHAR const* Key, FString& Out)
	{
		return FParse::Value(*Url.Replace(TEXT("&"), TEXT(" ")), Key, Out) && !Out.IsEmpty();
	}

	/// RFC 7636 unreserved characters.
	bool IsUnreservedOnly(std::string const& Str)
	{
		for (char const c : Str)
		{
			bool const bOk = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
				|| c == '-' || c == '.' || c == '_' || c == '~';
			if (!bOk)
			{
				return false;
			}
		}
		return true;
	}

	/// Re-implementation of the former generator (std::mt19937 seeded with the time), including its
	/// bug: nbValues was sizeof(const char*), ie 8, instead of the alphabet size.
	std::string LegacyGenerate(std::time_t Seed, size_t NbChars, size_t NbValues)
	{
		char const* Values = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
		std::mt19937 Rng;
		Rng.seed(static_cast<int>(Seed));
		std::string Result;
		for (size_t i = 0; i < NbChars; ++i)
		{
			Result.append(1u, Values[Rng() % NbValues]);
		}
		return Result;
	}

	FString CodeChallengeFor(std::string const& Verifier)
	{
		TArray<uint8> Sha;
		FEncryptionContextOpenSSL().CalcSHA256(TArrayView<const uint8>(
			(const uint8*)Verifier.c_str(), Verifier.length()), Sha);
		return FBase64::Encode(Sha, EBase64Mode::UrlSafe).Replace(TEXT("="), TEXT(""));
	}
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FITwinAuthSecureTokenTest,
	"Bentley.ITwinForUnreal.ITwinRuntime.AuthorizationSecurity.SecureToken",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinAuthSecureTokenTest::RunTest(const FString& /*Parameters*/)
{
	namespace Tools = AdvViz::SDK::Tools;

	SECTION("Base64Url encoding (RFC 4648 test vectors, no padding)")
	{
		auto const Encode = [](std::string const& Src) {
			return Tools::Base64UrlEncode(std::span<const std::uint8_t>(
				reinterpret_cast<std::uint8_t const*>(Src.data()), Src.size()));
		};
		UTEST_TRUE("empty", Encode("").empty());
		UTEST_TRUE("f", Encode("f") == "Zg");
		UTEST_TRUE("fo", Encode("fo") == "Zm8");
		UTEST_TRUE("foo", Encode("foo") == "Zm9v");
		UTEST_TRUE("foob", Encode("foob") == "Zm9vYg");
		UTEST_TRUE("fooba", Encode("fooba") == "Zm9vYmE");
		UTEST_TRUE("foobar", Encode("foobar") == "Zm9vYmFy");
		// URL-safe alphabet: 0xFB 0xFF must give "-_8" instead of "+/8".
		std::uint8_t const Special[] = { 0xFB, 0xFF };
		UTEST_TRUE("url-safe alphabet", Tools::Base64UrlEncode(Special) == "-_8");
	}

	SECTION("Token format")
	{
		// 'state': at least 128 bits => 16 bytes => 22 characters.
		auto const State = Tools::GenerateSecureToken(32);
		UTEST_TRUE("state generated", State.has_value());
		UTEST_TRUE("state has at least 128 bits of entropy", State->size() >= 22);

		// PKCE verifier: 43..128 characters (RFC 7636 section 4.1).
		auto const Verifier = Tools::GenerateSecureToken(64);
		UTEST_TRUE("verifier generated", Verifier.has_value());
		UTEST_TRUE("verifier length is RFC 7636 compliant", Verifier->size() >= 43 && Verifier->size() <= 128);

		for (auto const* Token : { &*State, &*Verifier })
		{
			UTEST_TRUE("only unreserved characters", IsUnreservedOnly(*Token));
			UTEST_TRUE("no embedded NUL", Token->find('\0') == std::string::npos);
			UTEST_EQUAL("no embedded NUL (length)", Token->size(), std::strlen(Token->c_str()));
		}
	}

	SECTION("Independence")
	{
		constexpr int NbTokens = 200;
		TSet<FString> Seen;
		TSet<TCHAR> Chars;
		std::string Previous;
		for (int i = 0; i < NbTokens; ++i)
		{
			auto const Token = Tools::GenerateSecureToken(32);
			UTEST_TRUE("token generated", Token.has_value());
			Seen.Add(UTF8_TO_TCHAR(Token->c_str()));
			for (char const c : *Token)
			{
				Chars.Add(static_cast<TCHAR>(c));
			}
			// Successive values must not be related (the former code produced a verifier that
			// began with the 'state').
			if (!Previous.empty())
			{
				UTEST_TRUE("successive tokens differ", Previous != *Token);
				UTEST_TRUE("no prefix relation", Token->compare(0, 10, Previous, 0, 10) != 0);
			}
			Previous = *Token;
		}
		UTEST_EQUAL("all tokens are unique", Seen.Num(), NbTokens);
		// The former alphabet was in practice 8 characters wide (sizeof(pointer)).
		UTEST_TRUE("the whole base64url alphabet is used", Chars.Num() > 40);
	}

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FITwinAuthStateVerifierTest,
	"Bentley.ITwinForUnreal.ITwinRuntime.AuthorizationSecurity.StateAndVerifier",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinAuthStateVerifierTest::RunTest(const FString& /*Parameters*/)
{
	auto const Spy = std::make_shared<FSecRouteSpy>();
	FSecScopedRouterMock const ScopedRouterMock(Spy);
	// No external browser: StartAuthorizationInstance will only build the URL.
	FITwinAuthorizationManager::FExternalBrowserDisabler const NoBrowser;

	auto const AuthMngr = MakePristineManager(TEXT("_AuthSecSV"));
	ON_SCOPE_EXIT{ ReleaseManager(); };
	UTEST_TRUE("AuthManager instance", (bool)AuthMngr);
	AuthMngr->ResetOverrideAccessToken();

	// Several independent authorizations, each one cancelled before the next one starts.
	constexpr int NbAttempts = 50;
	TArray<FString> States, Challenges;
	std::time_t const FirstTime = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
	for (int i = 0; i < NbAttempts; ++i)
	{
		UTEST_EQUAL("CheckAuthorization result",
			AuthMngr->CheckAuthorization(), AdvViz::SDK::EITwinAuthStatus::InProgress);
		FString const Url(AuthMngr->GetCurrentAuthorizationURL().c_str());
		FString State, Challenge;
		UTEST_TRUE("URL contains state", ExtractUrlParam(Url, TEXT("state="), State));
		UTEST_TRUE("URL contains code_challenge", ExtractUrlParam(Url, TEXT("code_challenge="), Challenge));
		States.Add(State);
		Challenges.Add(Challenge);
		UTEST_TRUE("Cancel", AuthMngr->CancelAuthorization());
	}
	std::time_t const LastTime = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());

	//-------------------------------------------------------------------------
	// Independent values, with enough entropy and a valid format.
	//-------------------------------------------------------------------------
	UTEST_EQUAL("states are unique", TSet<FString>(States).Num(), NbAttempts);
	UTEST_EQUAL("challenges (thus verifiers) are unique", TSet<FString>(Challenges).Num(), NbAttempts);
	for (FString const& State : States)
	{
		UTEST_TRUE("state has at least 128 bits of entropy", State.Len() >= 22);
		UTEST_TRUE("state only contains unreserved characters", IsUnreservedOnly(TCHAR_TO_UTF8(*State)));
	}
	TSet<TCHAR> UsedChars;
	for (FString const& State : States)
	{
		for (TCHAR const c : State)
		{
			UsedChars.Add(c);
		}
	}
	UTEST_TRUE("state alphabet is not degenerated", UsedChars.Num() > 40);

	//-------------------------------------------------------------------------
	// Timestamp enumeration cannot reproduce the values.
	// Try every seed in a window around the test run, with both the buggy (8) and the intended
	// (62) alphabet size of the former implementation.
	//-------------------------------------------------------------------------
	TSet<FString> LegacyStates, LegacyChallenges;
	constexpr std::time_t SeedWindow = 600;
	for (std::time_t Seed = FirstTime - SeedWindow; Seed <= LastTime + SeedWindow; ++Seed)
	{
		for (size_t const NbValues : { size_t(8), size_t(62) })
		{
			LegacyStates.Add(UTF8_TO_TCHAR(LegacyGenerate(Seed, 10, NbValues).c_str()));
			LegacyChallenges.Add(CodeChallengeFor(LegacyGenerate(Seed, 128, NbValues)));
		}
	}
	for (int i = 0; i < NbAttempts; ++i)
	{
		UTEST_FALSE("state cannot be reproduced from a timestamp", LegacyStates.Contains(States[i]));
		UTEST_FALSE("verifier cannot be reproduced from a timestamp", LegacyChallenges.Contains(Challenges[i]));
	}

	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FITwinAuthPreBoundPortTest,
	"Bentley.ITwinForUnreal.ITwinRuntime.AuthorizationSecurity.PreBoundPort",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FITwinAuthPreBoundPortTest::RunTest(const FString& /*Parameters*/)
{
	// No external browser, so that a regression cannot open one on a CI machine. The proof that the
	// authorization was not started is that the authorization URL is never built (it is built by
	// StartAuthorizationInstance, right before the browser is launched).
	FITwinAuthorizationManager::FExternalBrowserDisabler const NoBrowser;

	SECTION("Listener start failure reported by the router")
	{
		auto const Spy = std::make_shared<FSecRouteSpy>();
		Spy->bAllowBind = false;
		FSecScopedRouterMock const ScopedRouterMock(Spy);

		auto const AuthMngr = MakePristineManager(TEXT("_AuthSecBind"));
		ON_SCOPE_EXIT{ ReleaseManager(); };
		UTEST_TRUE("AuthManager instance", (bool)AuthMngr);
		AuthMngr->ResetOverrideAccessToken();

		FSecAuthObserver Observer;
		AuthMngr->AddObserver(&Observer, Observer.IsThisValid);
		ON_SCOPE_EXIT{ AuthMngr->RemoveObserver(&Observer); };

		AddExpectedError(TEXT("Could not listen on port"), EAutomationExpectedErrorFlags::Contains, 0);

		UTEST_EQUAL("CheckAuthorization fails when the port cannot be bound",
			AuthMngr->CheckAuthorization(), AdvViz::SDK::EITwinAuthStatus::Failed);
		UTEST_EQUAL("a bind was attempted", Spy->BindCount, 1);
		UTEST_TRUE("observer was notified", Observer.bDone);
		UTEST_FALSE("observer was notified of a failure", Observer.bSuccess);
		UTEST_TRUE("error mentions the port", Observer.Error.find("port") != std::string::npos);
		UTEST_TRUE("no authorization request was created (browser not launched)",
			AuthMngr->GetCurrentAuthorizationURL().empty());
		UTEST_FALSE("no authorization in progress", AuthMngr->IsAuthorizationInProgress());

		// Once the port is available again, a new attempt succeeds.
		Spy->bAllowBind = true;
		UTEST_EQUAL("CheckAuthorization succeeds once the port is free",
			AuthMngr->CheckAuthorization(), AdvViz::SDK::EITwinAuthStatus::InProgress);
		UTEST_FALSE("authorization request is now created", AuthMngr->GetCurrentAuthorizationURL().empty());
		AuthMngr->CancelAuthorization();
	}

	SECTION("Redirect port really owned by another socket")
	{
		// Use the production router: this checks the actual UE listener behavior.
		FITwinAuthorizationManager::RestoreHttpRouterFactory();

		ISocketSubsystem* const SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
		UTEST_TRUE("socket subsystem", SocketSubsystem != nullptr);

		// Another application grabbing a port first (no address reuse).
		FSocket* const Blocker = SocketSubsystem->CreateSocket(NAME_Stream, TEXT("AuthSecurityBlocker"));
		UTEST_TRUE("blocker socket", Blocker != nullptr);
		ON_SCOPE_EXIT{ Blocker->Close(); SocketSubsystem->DestroySocket(Blocker); };
		Blocker->SetReuseAddr(false);
		TSharedRef<FInternetAddr> Addr = SocketSubsystem->CreateInternetAddr();
		// Same interface as the UE HTTP listener (localhost): on Windows, a specific address can
		// be bound even if another socket owns the wildcard address on the same port.
		Addr->SetLoopbackAddress();
		Addr->SetPort(0);
		UTEST_TRUE("blocker bound", Blocker->Bind(*Addr));
		UTEST_TRUE("blocker listening", Blocker->Listen(1));
		Blocker->GetAddress(*Addr);
		int const BlockedPort = Addr->GetPort();
		UTEST_TRUE("blocked port", BlockedPort > 0);

		int const PreviousPort = AdvViz::SDK::ITwinAuthManager::GetRedirectUriPort();
		AdvViz::SDK::ITwinAuthManager::SetRedirectUriPort(BlockedPort);
		ON_SCOPE_EXIT{ AdvViz::SDK::ITwinAuthManager::SetRedirectUriPort(PreviousPort); };

		auto const AuthMngr = MakePristineManager(TEXT("_AuthSecSock"));
		ON_SCOPE_EXIT{ ReleaseManager(); };
		UTEST_TRUE("AuthManager instance", (bool)AuthMngr);
		AuthMngr->ResetOverrideAccessToken();

		FSecAuthObserver Observer;
		AuthMngr->AddObserver(&Observer, Observer.IsThisValid);
		ON_SCOPE_EXIT{ AuthMngr->RemoveObserver(&Observer); };

		// UE's listener and our adapter log errors for the expected bind failure.
		AddExpectedError(TEXT("unable to bind"), EAutomationExpectedErrorFlags::Contains, 0);
		AddExpectedError(TEXT("Could not listen on port"), EAutomationExpectedErrorFlags::Contains, 0);
		AddExpectedError(TEXT("failed to start listening on port"), EAutomationExpectedErrorFlags::Contains, 0);

		UTEST_EQUAL("CheckAuthorization fails when the port is already in use",
			AuthMngr->CheckAuthorization(), AdvViz::SDK::EITwinAuthStatus::Failed);
		UTEST_TRUE("observer was notified of a failure", Observer.bDone && !Observer.bSuccess);
		UTEST_TRUE("no authorization request was created (browser not launched)",
			AuthMngr->GetCurrentAuthorizationURL().empty());
		UTEST_FALSE("no authorization in progress", AuthMngr->IsAuthorizationInProgress());
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_TESTS
