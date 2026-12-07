#include "FolioInsights.h"

#include "FolioCore/FolioTrace.h"

#include "HAL/IConsoleManager.h"
#include "HAL/LowLevelMemTracker.h"
#include "ProfilingDebugging/CountersTrace.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <RmlUi/Core/Profiling.h>

DEFINE_STAT(STAT_FolioUpdate);
DEFINE_STAT(STAT_FolioRender);
DEFINE_STAT(STAT_FolioCompileGeometry);
DEFINE_STAT(STAT_FolioDrawGeometry);
DEFINE_STAT(STAT_FolioLoadTexture);
DEFINE_STAT(STAT_FolioResolveLayers);
DEFINE_STAT(STAT_FolioAccessibility);
DEFINE_STAT(STAT_FolioDeferredText);
DEFINE_STAT(STAT_FolioBakeDecorator);
DEFINE_STAT(STAT_FolioAllocateTarget);
DEFINE_STAT(STAT_FolioLayerReplay);
DEFINE_STAT(STAT_FolioLayerGraph);
DEFINE_STAT(STAT_FolioLayerBuffers);
DEFINE_STAT(STAT_FolioLayerState);
DEFINE_STAT(STAT_FolioBlur);
DEFINE_STAT(STAT_FolioColourFilter);
DEFINE_STAT(STAT_FolioLayerPasses);
DEFINE_STAT(STAT_FolioMaskFilter);
DEFINE_STAT(STAT_FolioSupersample);
DEFINE_STAT(STAT_FolioWorldSurfaces);
DEFINE_STAT(STAT_FolioDraws);
DEFINE_STAT(STAT_FolioBatches);
DEFINE_STAT(STAT_FolioLayersDrawn);
DEFINE_STAT(STAT_FolioLayersReused);
DEFINE_STAT(STAT_FolioLayerMemory);

UE_TRACE_CHANNEL_DEFINE(FolioChannel);

DEFINE_GPU_STAT(FolioLayers);
DEFINE_GPU_STAT(FolioEffects);
DEFINE_GPU_STAT(FolioSupersample);

CSV_DEFINE_CATEGORY(Folio, false);

LLM_DEFINE_TAG(Folio);

namespace FolioInsights
{
	namespace
	{
#if COUNTERSTRACE_ENABLED
		/// What the core's HostId slot holds for a counter: the Insights id, plus the running
		/// total, because the core can ask to add to a counter and Insights only takes absolutes.
		struct FCounter
		{
			uint16 Id = 0;
			int64 Value = 0;
		};

		/// Indexed by HostId - 1. Never shrinks: a counter is declared once per call site and
		/// lives for the process.
		TArray<FCounter>& Counters()
		{
			static TArray<FCounter> Storage;
			return Storage;
		}
#endif

		// Shipping compiles the trace machinery out entirely, so FCpuProfilerTrace and
		// FCountersTrace do not exist there. The hooks still have to, because the core calls them
		// unconditionally, so they become empty rather than absent.
#if CPUPROFILERTRACE_ENABLED
		void BeginScope(Folio::Trace::FScopeSpec& Spec)
		{
			if (Spec.HostId == 0)
			{
				// Resolving a name is the expensive part of a dynamic event, so it happens once
				// per call site and the id lives in the slot the core carries.
				Spec.HostId = FCpuProfilerTrace::OutputDynamicEventType(Spec.Name);
			}
			FCpuProfilerTrace::OutputBeginEvent(Spec.HostId);
		}

		void EndScope()
		{
			FCpuProfilerTrace::OutputEndEvent();
		}
#else
		void BeginScope(Folio::Trace::FScopeSpec&) {}
		void EndScope() {}
#endif

#if COUNTERSTRACE_ENABLED
		FCounter& Resolve(Folio::Trace::FCounterSpec& Spec)
		{
			if (Spec.HostId == 0)
			{
				FCounter Counter;
				Counter.Id = FCountersTrace::OutputInitCounter(
					ANSI_TO_TCHAR(Spec.Name),
					TraceCounterType_Int,
					Spec.bMemory ? TraceCounterDisplayHint_Memory : TraceCounterDisplayHint_None);

				Counters().Add(Counter);
				Spec.HostId = uint32(Counters().Num());
			}
			return Counters()[int32(Spec.HostId) - 1];
		}

		void SetCounter(Folio::Trace::FCounterSpec& Spec, std::int64_t Value)
		{
			FCounter& Counter = Resolve(Spec);
			Counter.Value = Value;
			FCountersTrace::OutputSetValue(Counter.Id, Counter.Value);
		}

		void AddCounter(Folio::Trace::FCounterSpec& Spec, std::int64_t Delta)
		{
			FCounter& Counter = Resolve(Spec);
			Counter.Value += Delta;
			FCountersTrace::OutputSetValue(Counter.Id, Counter.Value);
		}
#else
		void SetCounter(Folio::Trace::FCounterSpec&, std::int64_t) {}
		void AddCounter(Folio::Trace::FCounterSpec&, std::int64_t) {}
#endif
	}

	static TAutoConsoleVariable<bool> CVarRmlUiZones(
		TEXT("folio.Trace.RmlUi"),
		false,
		TEXT("Shows RmlUi's own zones in Insights: data views, style, layout and render. Some open once per ")
		TEXT("element, so leave it off when timing anything."),
		ECVF_Default);

#if CPUPROFILERTRACE_ENABLED
	void BeginRmlUiZone(Rml::Profiling::ZoneSite& Site)
	{
		if (Site.host_id == 0)
		{
			Site.host_id = FCpuProfilerTrace::OutputDynamicEventType(Site.name);
		}
		FCpuProfilerTrace::OutputBeginEvent(Site.host_id);
	}

	void EndRmlUiZone()
	{
		FCpuProfilerTrace::OutputEndEvent();
	}

	// RmlUi is linked into each Folio module separately, so these are the copy this module updates and
	// draws documents with.
	static FAutoConsoleVariableSink GRmlUiZonesSink(FConsoleCommandDelegate::CreateLambda([]
	{
		const bool bOn = CVarRmlUiZones.GetValueOnGameThread();
		Rml::Profiling::begin_zone = bOn ? &BeginRmlUiZone : nullptr;
		Rml::Profiling::end_zone = bOn ? &EndRmlUiZone : nullptr;
	}));
#endif

	void Install()
	{
		Folio::Trace::FHooks Hooks;
		Hooks.BeginScope = &BeginScope;
		Hooks.EndScope = &EndScope;
		Hooks.SetCounter = &SetCounter;
		Hooks.AddCounter = &AddCounter;
		Folio::Trace::SetHooks(Hooks);
	}
}
