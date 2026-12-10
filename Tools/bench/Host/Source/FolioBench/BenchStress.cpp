#include "BenchModels.h"
#include "BenchShared.h"
#include "FolioDocumentHost.h"
#include "FolioThreading.h"

#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectArray.h"

#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>

DEFINE_LOG_CATEGORY_STATIC(LogFolioStress, Log, All);

/**
 * bench.Stress <label> <test,test,...>: tests that push one part of Folio well past screen size, looking for a cost that
 * grows with the document where it should not, and for anything that leaks or breaks. Each writes rows of
 * test,metric,value to <host>/Saved/Bench/<label>/stress.csv. Tests: incremental, openclose, glyphs, databind, extremes.
 */
namespace FolioBench::Stress
{
	constexpr float Frame = 1.0f / 60.0f;

	struct FResults
	{
		FString Csv = TEXT("test,metric,value\n");

		void Add(const TCHAR* Test, const FString& Metric, const double Value)
		{
			Csv += FString::Printf(TEXT("%s,%s,%.4f\n"), Test, *Metric, Value);
			UE_LOG(LogFolioStress, Display, TEXT("FOLIOBENCH stress %s %s = %.4f"), Test, *Metric, Value);
		}
	};

	/** A document on its own host, created, loaded and laid out once. */
	struct FDoc
	{
		TUniquePtr<FFolioDocumentHost> Host;

		FDoc(const FString& Path, UObject* Model = nullptr, const TCHAR* ModelName = nullptr, FIntPoint Size = FIntPoint(1920, 1080))
		{
			Host = MakeUnique<FFolioDocumentHost>();
			Host->Create(TEXT("stress"), Size);
			if (Model)
			{
				Host->BindObjectModel(ModelName, Model, /*bPollEveryFrame*/ true);
			}
			Host->LoadDocument(Path);
			Host->Update(Frame, 1.0f, 1.0f);
		}

		~FDoc()
		{
			Host->Destroy();
		}

		Rml::ElementDocument* Document() const { return Host->GetDocument(); }

		/** Milliseconds for one update, models read first as a frame reads them. */
		double TimeUpdate()
		{
			const double Start = FPlatformTime::Seconds();
			Host->TickDataModels();
			Host->Update(Frame, 1.0f, 1.0f);
			return (FPlatformTime::Seconds() - Start) * 1000.0;
		}

		/** Median over Count updates, each after Change. */
		template <typename F>
		double MedianOf(const int32 Count, F&& Change)
		{
			TArray<double> Times;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Change(Index);
				Host->MarkDirty(TEXT("stress"));
				Times.Add(TimeUpdate());
			}
			return Median(MoveTemp(Times));
		}
	};

	FString Write(const FString& Name, const FString& Rml)
	{
		const FString Path = GeneratedDir() / Name;
		FFileHelper::SaveStringToFile(Rml, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		return Path;
	}

	double UsedMB()
	{
		return double(FPlatformMemory::GetStats().UsedPhysical) / (1024.0 * 1024.0);
	}

	/**
	 * Rows bound to the party model with a data-for, as a game shows a list: name, health text and state, with the hot
	 * class on the targeted member and every other row shaded by :nth-child. Every change the stress tests make goes
	 * through the model, so Folio's own RmlUi does it: the bench links a copy of its own that is never set up.
	 */
	FString WriteBoundRows()
	{
		return Write(TEXT("stress_rows.rml"), TEXT(
			"<rml>\n<head>\n<link type=\"text/template\" href=\"/folio/lib/lib.rml\"/>\n<style>\n"
			"#list { width: 100%; height: 100%; overflow-y: auto; }\n.m { display: flex; padding: 2dp 8dp; }\n"
			".m:nth-child(odd) { background-color: #ffffff08; }\n.m.hot { background-color: #f0c67433; }\n.m span { width: 200dp; }\n"
			"</style>\n</head>\n<body class=\"screen\" data-model=\"party\">\n<div id=\"list\">\n"
			"<div class=\"m\" data-for=\"m : Members\" data-class-hot=\"m.bTarget\"><span>{{m.Name}}</span><span>{{m.HealthText}}</span>"
			"<span>{{m.State}}</span></div>\n"
			"</div>\n</body>\n</rml>\n"));
	}

	TStrongObjectPtr<UBenchPartyModel> MakeRows(const int32 Count)
	{
		TStrongObjectPtr<UBenchPartyModel> Model(NewObject<UBenchPartyModel>());
		Model->Populate(Count);
		for (FBenchPartyMember& Member : Model->Members)
		{
			Member.HealthText = TEXT("100%");
		}
		return Model;
	}

	/**
	 * One small change in 1,000 and 7,000 bound rows: nothing, the class of one row, the text of one row. The two sizes
	 * should cost about the same apart from polling the model; a ratio near 7 means the change reached every row.
	 */
	void Incremental(FResults& Out)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBenchStress::Incremental);

		const FString Path = WriteBoundRows();
		for (const int32 Rows : { 1000, 7000 })
		{
			TStrongObjectPtr<UBenchPartyModel> Model = MakeRows(Rows);
			FDoc Doc(Path, Model.Get(), TEXT("party"));
			Doc.TimeUpdate();
			FBenchPartyMember& Middle = Model->Members[Rows / 2];
			const FString Suffix = FString::Printf(TEXT("_%d_ms"), Rows);

			Out.Add(TEXT("incremental"), TEXT("idle") + Suffix, Doc.MedianOf(15, [](int32) {}));
			Out.Add(TEXT("incremental"), TEXT("one_class") + Suffix,
				Doc.MedianOf(15, [&Middle](const int32 Index) { Middle.bTarget = Index % 2 == 0; }));
			Out.Add(TEXT("incremental"), TEXT("one_text") + Suffix,
				Doc.MedianOf(15, [&Middle](const int32 Index) { Middle.HealthText = FString::Printf(TEXT("%d%%"), Index); }));
		}
	}

	/** Opens and closes a 1,000-row document 500 times. Memory after the first 50 should stay where it is. */
	void OpenClose(FResults& Out)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBenchStress::OpenClose);

		const FString Path = WriteLarge(1000, false);
		double At50 = 0.0;
		int32 ObjectsAt50 = 0;
		TArray<double> Times;
		double At200 = 0.0;
		for (int32 Index = 1; Index <= 500; ++Index)
		{
			const double Start = FPlatformTime::Seconds();
			{
				FOLIO_RML_SCOPE();
				FDoc Doc(Path);
			}
			Times.Add((FPlatformTime::Seconds() - Start) * 1000.0);
			if (Index == 50)
			{
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
				At50 = UsedMB();
				ObjectsAt50 = GUObjectArray.GetObjectArrayNumMinusAvailable();
			}
			if (Index == 200)
			{
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
				At200 = UsedMB();
			}
		}
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
		Out.Add(TEXT("openclose"), TEXT("open_close_ms"), Median(Times));
		Out.Add(TEXT("openclose"), TEXT("memory_growth_50_to_200_mb"), At200 - At50);
		Out.Add(TEXT("openclose"), TEXT("memory_growth_200_to_500_mb"), UsedMB() - At200);
		Out.Add(TEXT("openclose"), TEXT("uobject_growth_50_to_500"), GUObjectArray.GetObjectArrayNumMinusAvailable() - ObjectsAt50);
	}

	/**
	 * Every glyph Inter has from Latin to Cyrillic, at every size from 8 to 72 and at nine weights: each weight is a face
	 * of its own and each hinted size a bitmap of its own, so this is how far the atlases grow.
	 */
	void Glyphs(FResults& Out)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBenchStress::Glyphs);

		FString Text;
		for (int32 Codepoint = 0x21; Codepoint <= 0x52F; ++Codepoint)
		{
			// Markup characters would end the paragraph.
			if ((Codepoint < 0x7F || Codepoint >= 0xA1) && Codepoint != '<' && Codepoint != '>' && Codepoint != '&')
			{
				Text.AppendChar(TCHAR(Codepoint));
			}
		}

		// From least to most, in one process, so each step costs only what it adds: one weight at one size, nine weights
		// at that size, then the one weight at every size from 8 to 72, then everything.
		struct FStep { const TCHAR* Name; int32 WeightFrom, WeightTo, SizeFrom, SizeTo; };
		const FStep Steps[] = {
			{ TEXT("one_weight_one_size"), 400, 400, 24, 24 },
			{ TEXT("nine_weights_one_size"), 100, 900, 24, 24 },
			{ TEXT("one_weight_large_sizes"), 400, 400, 19, 72 },
			{ TEXT("one_weight_hinted_sizes"), 400, 400, 8, 18 },
			{ TEXT("everything"), 100, 900, 8, 72 },
		};
		Out.Add(TEXT("glyphs"), TEXT("characters"), Text.Len());
		for (const FStep& Step : Steps)
		{
			FString Rml = TEXT("<rml>\n<head>\n<link type=\"text/template\" href=\"/folio/lib/lib.rml\"/>\n<style>\n"
				"body { overflow: hidden; } p { margin: 0; white-space: normal; }\n</style>\n</head>\n<body class=\"screen\">\n");
			for (int32 Weight = Step.WeightFrom; Weight <= Step.WeightTo; Weight += 100)
			{
				for (int32 Size = Step.SizeFrom; Size <= Step.SizeTo; ++Size)
				{
					Rml += FString::Printf(TEXT("<p style=\"font-size: %dpx; font-weight: %d\">%s</p>\n"), Size, Weight, *Text);
				}
			}
			Rml += TEXT("</body>\n</rml>\n");
			const FString Path = Write(FString::Printf(TEXT("stress_glyphs_%s.rml"), Step.Name), Rml);

			const double Before = UsedMB();
			const double Start = FPlatformTime::Seconds();
			{
				FOLIO_RML_SCOPE();
				FDoc Doc(Path);
			}
			Out.Add(TEXT("glyphs"), FString::Printf(TEXT("%s_open_ms"), Step.Name), (FPlatformTime::Seconds() - Start) * 1000.0);
			Out.Add(TEXT("glyphs"), FString::Printf(TEXT("%s_memory_growth_mb"), Step.Name), UsedMB() - Before);
		}
	}

	/**
	 * A data-for over 10,000 rows, polled every frame as a game's model is. Idle is what polling costs with nothing
	 * changed; then one row changed, one row appended and every row changed.
	 */
	void DataBind(FResults& Out)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBenchStress::DataBind);

		const FString Path = WriteBoundRows();
		TStrongObjectPtr<UBenchPartyModel> Model = MakeRows(10000);

		FDoc Doc(Path, Model.Get(), TEXT("party"));
		Rml::Element* List = Doc.Document() ? Doc.Document()->GetElementById("list") : nullptr;
		Out.Add(TEXT("databind"), TEXT("rows_bound"), List ? List->GetNumChildren() : 0);

		const double Start = FPlatformTime::Seconds();
		Doc.TimeUpdate();
		Out.Add(TEXT("databind"), TEXT("first_update_ms"), (FPlatformTime::Seconds() - Start) * 1000.0);

		TArray<FBenchPartyMember>& Members = Model->Members;
		Out.Add(TEXT("databind"), TEXT("idle_ms"), Doc.MedianOf(15, [](int32) {}));
		Out.Add(TEXT("databind"), TEXT("one_row_ms"), Doc.MedianOf(15, [&Members](const int32 Index)
		{
			Members[5000].HealthText = FString::Printf(TEXT("%d%%"), Index);
		}));
		Out.Add(TEXT("databind"), TEXT("append_ms"), Doc.MedianOf(9, [&Members](const int32 Index)
		{
			if (Index % 2 == 0)
			{
				FBenchPartyMember& Added = Members.AddDefaulted_GetRef();
				Added.Name = TEXT("Added");
				Added.HealthText = TEXT("1%");
				Added.State = TEXT("alive");
			}
			else
			{
				Members.Pop();
			}
		}));
		Out.Add(TEXT("databind"), TEXT("every_row_ms"), Doc.MedianOf(9, [&Members](const int32 Index)
		{
			for (FBenchPartyMember& Member : Members)
			{
				Member.HealthText = FString::Printf(TEXT("%d%%"), Index);
			}
		}));
		Out.Add(TEXT("databind"), TEXT("rows_after"), List ? List->GetNumChildren() : 0);
	}

	FString Nested(const int32 Depth)
	{
		FString Rml = TEXT("<rml>\n<head>\n<style>\ndiv { padding-left: 1px; }\n</style>\n</head>\n<body>\n");
		for (int32 Index = 0; Index < Depth; ++Index)
		{
			Rml += TEXT("<div>");
		}
		Rml += TEXT("deep");
		for (int32 Index = 0; Index < Depth; ++Index)
		{
			Rml += TEXT("</div>");
		}
		Rml += TEXT("\n</body>\n</rml>\n");
		return Write(FString::Printf(TEXT("stress_nested_%d.rml"), Depth), Rml);
	}

	FString LongText(const int32 Words)
	{
		FString Rml = TEXT("<rml>\n<head>\n<link type=\"text/template\" href=\"/folio/lib/lib.rml\"/>\n<style>\n"
			"p { width: 800dp; }\n</style>\n</head>\n<body class=\"screen\">\n<p>");
		static const TCHAR* const Vocabulary[] = { TEXT("folio"), TEXT("lays"), TEXT("out"), TEXT("long"), TEXT("text"),
			TEXT("in"), TEXT("lines"), TEXT("without"), TEXT("quadratic"), TEXT("cost") };
		for (int32 Index = 0; Index < Words; ++Index)
		{
			Rml += Vocabulary[(Index * 7) % UE_ARRAY_COUNT(Vocabulary)];
			Rml += TEXT(" ");
		}
		Rml += TEXT("</p>\n</body>\n</rml>\n");
		return Write(FString::Printf(TEXT("stress_text_%d.rml"), Words), Rml);
	}

	double TimeOpen(const FString& Path)
	{
		FOLIO_RML_SCOPE();
		const double Start = FPlatformTime::Seconds();
		FDoc Doc(Path);
		return (FPlatformTime::Seconds() - Start) * 1000.0;
	}

	/** Nesting 500, 1,000 and 2,000 deep, and one paragraph of 16,000 and 32,000 words. Doubling should about double. */
	void Extremes(FResults& Out)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBenchStress::Extremes);

		for (const int32 Depth : { 500, 1000, 2000 })
		{
			Out.Add(TEXT("extremes"), FString::Printf(TEXT("nested_%d_open_ms"), Depth), TimeOpen(Nested(Depth)));
		}
		for (const int32 Words : { 16000, 32000 })
		{
			Out.Add(TEXT("extremes"), FString::Printf(TEXT("text_%d_words_open_ms"), Words), TimeOpen(LongText(Words)));
		}
	}

	void Run(const TArray<FString>& Args)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioBenchStress::Run);

		const FString Label = Args.Num() > 0 ? Args[0] : TEXT("stress");
		TArray<FString> Tests;
		(Args.Num() > 1 ? Args[1] : FString(TEXT("incremental,openclose,glyphs,databind,extremes"))).ParseIntoArray(Tests, TEXT(","));

		const FString OutDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Bench") / Label);
		IFileManager::Get().MakeDirectory(*OutDir, true);

		FResults Out;
		for (const FString& Test : Tests)
		{
			UE_LOG(LogFolioStress, Display, TEXT("FOLIOBENCH stress begin %s"), *Test);
			if (Test == TEXT("incremental")) { Incremental(Out); }
			else if (Test == TEXT("openclose")) { OpenClose(Out); }
			else if (Test == TEXT("glyphs")) { Glyphs(Out); }
			else if (Test == TEXT("databind")) { DataBind(Out); }
			else if (Test == TEXT("extremes")) { Extremes(Out); }
			else { UE_LOG(LogFolioStress, Error, TEXT("unknown stress test '%s'"), *Test); }
		}

		FFileHelper::SaveStringToFile(Out.Csv, *(OutDir / TEXT("stress.csv")));
		UE_LOG(LogFolioStress, Display, TEXT("FOLIOBENCH stress written to %s"), *(OutDir / TEXT("stress.csv")));
	}

	FAutoConsoleCommand Command(TEXT("bench.Stress"),
		TEXT("bench.Stress <label> [test,test,...]. incremental, openclose, glyphs, databind, extremes."),
		FConsoleCommandWithArgsDelegate::CreateStatic(&Run));
}
