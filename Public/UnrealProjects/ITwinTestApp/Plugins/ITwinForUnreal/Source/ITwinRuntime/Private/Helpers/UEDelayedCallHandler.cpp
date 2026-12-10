/*--------------------------------------------------------------------------------------+
|
|     $Source: UEDelayedCallHandler.cpp $
|
|  $Copyright: (c) 2026 Bentley Systems, Incorporated. All rights reserved. $
|
+--------------------------------------------------------------------------------------*/



#include "UEDelayedCallHandler.h"

#include <Containers/Ticker.h>
#include <HAL/CriticalSection.h>
#include <Misc/ScopeLock.h>
#include <cstdint>
#include <map>
#include <vector>


// UniqueDelayedCall can be called from any thread (eg. http retries scheduled from worker threads), hence
// the lock. FTSTicker::RemoveTicker spin-waits while the ticker is executing on another thread, and the
// executing ticker locks Mutex to clean up its entry: RemoveTicker must thus never be called with Mutex held.
class FUEDelayedCallHandler::FImpl
{
public:
	FImpl()
	{
	}

	~FImpl()
	{
		// Stop remaining timers
		std::vector<FTSTicker::FDelegateHandle> handlesToRemove;
		{
			FScopeLock Lock(&Mutex);
			handlesToRemove.reserve(tickerHandlesMap_.size());
			for (auto& [timerId, entry] : tickerHandlesMap_)
			{
				handlesToRemove.push_back(std::move(entry.Handle));
			}
			tickerHandlesMap_.clear();
		}
		for (auto& tickerHandle : handlesToRemove)
		{
			if (tickerHandle.IsValid())
				FTSTicker::GetCoreTicker().RemoveTicker(tickerHandle);
		}
	}

	void UniqueDelayedCall(std::string const& UniqueId,
		AdvViz::SDK::DelayedCallFunc&& Func, float DelayInSeconds)
	{
		FTSTicker::FDelegateHandle previousHandle;
		{
			FScopeLock Lock(&Mutex);
			uint64_t const generation = ++lastGeneration_;
			if (Func)
			{
				FEntry& entry = tickerHandlesMap_[UniqueId];
				previousHandle = std::move(entry.Handle);
				entry.Generation = generation;
				entry.Handle = FTSTicker::GetCoreTicker().AddTicker(
					FTickerDelegate::CreateLambda([this, UniqueId, generation, Func = std::move(Func)]
						(float Delta) -> bool
				{
					using namespace AdvViz::SDK;

					DelayedCall::EReturnedValue const ret = Func();
					bool const bRepeat = (ret == DelayedCall::EReturnedValue::Repeat);
					if (!bRepeat)
						OnCallDone(UniqueId, generation);
					// See FTSTicker documentation: return true to fire after another delay.
					return bRepeat;
				}), DelayInSeconds);
			}
			else
			{
				auto const it = tickerHandlesMap_.find(UniqueId);
				if (it != tickerHandlesMap_.end())
				{
					previousHandle = std::move(it->second.Handle);
					tickerHandlesMap_.erase(it);
				}
			}
		}
		if (previousHandle.IsValid())
			FTSTicker::GetCoreTicker().RemoveTicker(previousHandle);
	}

private:
	struct FEntry
	{
		FTSTicker::FDelegateHandle Handle;
		uint64_t Generation = 0;
	};

	void OnCallDone(std::string const& UniqueId, uint64_t const generation)
	{
		FScopeLock Lock(&Mutex);
		auto const it = tickerHandlesMap_.find(UniqueId);
		// The entry may have been replaced by a newer call for the same ID (possibly from within Func).
		if (it != tickerHandlesMap_.end() && it->second.Generation == generation)
			tickerHandlesMap_.erase(it);
	}

	FCriticalSection Mutex;
	std::map<std::string, FEntry> tickerHandlesMap_;
	uint64_t lastGeneration_ = 0;
};


FUEDelayedCallHandler::FUEDelayedCallHandler()
	: Impl(MakePimpl<FUEDelayedCallHandler::FImpl>())
{

}

void FUEDelayedCallHandler::UniqueDelayedCall(std::string const& UniqueId,
	AdvViz::SDK::DelayedCallFunc&& Func, float DelayInSeconds)
{
	Impl->UniqueDelayedCall(UniqueId, std::move(Func), DelayInSeconds);
}
