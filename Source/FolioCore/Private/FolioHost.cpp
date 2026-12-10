#include "FolioCore/FolioHost.h"

#include <algorithm>
#include <atomic>
#include <thread>

namespace Folio
{
	namespace
	{
		IFolioHost* GFolioHost = nullptr;
	}

	void IFolioHost::ParallelFor(const int Count, const std::function<void(int)>& Body)
	{
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
		// No threads to start: std::thread throws on a WebAssembly build without them.
		const int Threads = 1;
#else
		const int Threads = std::min(Count, int(std::max(1u, std::thread::hardware_concurrency())));
#endif
		if (Threads <= 1)
		{
			for (int Index = 0; Index < Count; ++Index)
			{
				Body(Index);
			}
			return;
		}

		std::atomic<int> Next{ 0 };
		const auto Work = [&]()
		{
			for (int Index = Next++; Index < Count; Index = Next++)
			{
				Body(Index);
			}
		};

		std::vector<std::thread> Workers;
		Workers.reserve(std::size_t(Threads - 1));
		for (int Thread = 1; Thread < Threads; ++Thread)
		{
			Workers.emplace_back(Work);
		}
		Work();
		for (std::thread& Worker : Workers)
		{
			Worker.join();
		}
	}

	void SetHost(IFolioHost* Host)
	{
		GFolioHost = Host;
	}

	IFolioHost* GetHost()
	{
		return GFolioHost;
	}

	void LogError(const std::string& Message)
	{
		if (GFolioHost != nullptr)
		{
			GFolioHost->LogError(Message);
		}
	}

	void LogWarning(const std::string& Message)
	{
		if (GFolioHost != nullptr)
		{
			GFolioHost->LogWarning(Message);
		}
	}
}
