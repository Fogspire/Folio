#include "FolioDataModel.h"
#include "FolioCore/FolioPath.h"
#include "FolioCore/FolioRamp.h"

#include "FolioModule.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/DataVariable.h>

namespace Folio
{
#if !UE_BUILD_SHIPPING
	static TAutoConsoleVariable<bool> CVarMockData(
		TEXT("folio.MockData"),
		true,
		TEXT("Mount UI/mock/<model>.json for a document whose model nothing has bound. Off shows what "
			"a player sees when the game forgets to bind it."),
		ECVF_Default);
#endif

	bool MockDataEnabled()
	{
#if UE_BUILD_SHIPPING
		return false;
#else
		return CVarMockData.GetValueOnGameThread();
#endif
	}
}

/**
 * One definition per JSON kind, shared by every node of that kind. The pointer RmlUi holds is the slot
 * the node lives in, inside its parent or in Slots, so a write can replace the value and children
 * handed back from Child need no registration of their own.
 */
class FFolioDataModel::FDefinitions
{
public:
	using FSlot = TSharedPtr<FJsonValue>;

	Rml::DataVariable For(FSlot* Slot)
	{
		if (!Slot || !Slot->IsValid())
		{
			return Rml::DataVariable();
		}

		if ((*Slot)->Type == EJson::Object)
		{
			return Rml::DataVariable(&Structure, Slot);
		}

		if ((*Slot)->Type == EJson::Array)
		{
			return Rml::DataVariable(&Array, Slot);
		}

		return Rml::DataVariable(&Scalar, Slot);
	}

	static FJsonValue& Node(void* Ptr)
	{
		return **static_cast<FSlot*>(Ptr);
	}

	class FScalar final : public Rml::VariableDefinition
	{
	public:
		FScalar() : VariableDefinition(Rml::DataVariableType::Scalar) {}

		bool Get(void* Ptr, Rml::Variant& Variant) override
		{
			const FJsonValue& Node = FDefinitions::Node(Ptr);
			switch (Node.Type)
			{
			case EJson::String:
				Variant = Folio::ToRmlString(Node.AsString());
				break;

			case EJson::Boolean:
				Variant = Node.AsBool();
				break;

			case EJson::Number:
			{
				// Whole numbers bind as integers so a count reads "3" rather than "3.000000".
				const double Value = Node.AsNumber();
				if (FMath::IsNearlyEqual(Value, FMath::RoundToDouble(Value)) && FMath::Abs(Value) < double(MAX_int32))
				{
					Variant = int(FMath::RoundToDouble(Value));
				}
				else
				{
					Variant = float(Value);
				}
				break;
			}

			default:
				Variant = Rml::String();
				break;
			}

			return true;
		}

		bool Set(void* Ptr, const Rml::Variant& Variant) override
		{
			FSlot& Slot = *static_cast<FSlot*>(Ptr);
			Slot = Written(*Slot, Variant);
			return true;
		}

		/**
		 * The value a write leaves, in the JSON type the file already gave it.
		 *
		 * A checkbox writes a bool and a number field may write text, and stored as text either one comes back
		 * wrong: a "false" string is truthy, and `+` joins strings rather than adding them. Matches the preview
		 * tool's JsonDataModel, so a document behaves the same in both.
		 */
		static FSlot Written(const FJsonValue& Old, const Rml::Variant& Variant)
		{
			switch (Old.Type)
			{
			case EJson::Boolean:
				return MakeShared<FJsonValueBoolean>(Variant.Get<bool>());

			case EJson::Number:
			{
				double Number = 0.0;
				// Text that does not read as a number is kept as typed rather than becoming 0.
				if (Variant.GetInto(Number))
				{
					return MakeShared<FJsonValueNumber>(Number);
				}
				return MakeShared<FJsonValueString>(Folio::ToFString(Variant.Get<Rml::String>()));
			}

			case EJson::String:
				return MakeShared<FJsonValueString>(Folio::ToFString(Variant.Get<Rml::String>()));

			default:
				break;
			}

			switch (Variant.GetType())
			{
			case Rml::Variant::BOOL:
				return MakeShared<FJsonValueBoolean>(Variant.Get<bool>());
			case Rml::Variant::BYTE:
			case Rml::Variant::INT:
			case Rml::Variant::INT64:
			case Rml::Variant::UINT:
			case Rml::Variant::UINT64:
			case Rml::Variant::FLOAT:
			case Rml::Variant::DOUBLE:
				return MakeShared<FJsonValueNumber>(Variant.Get<double>());
			default:
				return MakeShared<FJsonValueString>(Folio::ToFString(Variant.Get<Rml::String>()));
			}
		}
	};

	/**
	 * How many entries an array has, as a scalar.
	 *
	 * RmlUi calls VariableDefinition::Size() from data-for and nowhere else, so nothing in a data
	 * expression can reach an array's length: `{{ Items.size }}` and `{{ Items | size }}` both
	 * fail, and a transform function cannot help because transforms take Variants and an array
	 * cannot produce one. Every screen that wants "3 items" or an empty-list message needs it.
	 *
	 * Must stay in step with the preview tool's copy, or a document counts differently in the
	 * editor than in the tool it was authored in.
	 */
	class FCount final : public Rml::VariableDefinition
	{
	public:
		FCount() : VariableDefinition(Rml::DataVariableType::Scalar) {}

		bool Get(void* Ptr, Rml::Variant& Variant) override
		{
			Variant = FDefinitions::Node(Ptr).AsArray().Num();
			return true;
		}
	};

	class FArray final : public Rml::VariableDefinition
	{
	public:
		explicit FArray(FDefinitions& InOwner) : VariableDefinition(Rml::DataVariableType::Array), Owner(InOwner) {}

		int Size(void* Ptr) override
		{
			return FDefinitions::Node(Ptr).AsArray().Num();
		}

		Rml::DataVariable Child(void* Ptr, const Rml::DataAddressEntry& Address) override
		{
			// An array has no named members of its own, so this shadows nothing.
			if (Address.index < 0 && Address.name == "size")
			{
				return Rml::DataVariable(&Owner.Count, Ptr);
			}

			const TArray<FSlot>& Values = FDefinitions::Node(Ptr).AsArray();
			if (!Values.IsValidIndex(Address.index))
			{
				return Rml::DataVariable();
			}

			// FJsonValueArray hands out its elements read-only, but the tree is this model's own and a write
			// replaces one element in place without changing the array's length.
			return Owner.For(const_cast<FSlot*>(&Values[Address.index]));
		}

	private:
		FDefinitions& Owner;
	};

	class FStruct final : public Rml::VariableDefinition
	{
	public:
		explicit FStruct(FDefinitions& InOwner) : VariableDefinition(Rml::DataVariableType::Struct), Owner(InOwner) {}

		Rml::DataVariable Child(void* Ptr, const Rml::DataAddressEntry& Address) override
		{
			const TSharedPtr<FJsonObject>& Object = FDefinitions::Node(Ptr).AsObject();
			if (!Object.IsValid())
			{
				return Rml::DataVariable();
			}

			const FString Name = Folio::ToFString(Address.name);
			return Owner.For(Object->Values.Find(FJsonObject::FStringType(FStringView(Name))));
		}

	private:
		FDefinitions& Owner;
	};

	FScalar Scalar;
	FCount Count;
	FArray Array {*this};
	FStruct Structure {*this};
};

FFolioDataModel::FFolioDataModel()
	: Definitions(MakeUnique<FDefinitions>())
{
}

FFolioDataModel::~FFolioDataModel() = default;

TArray<FString> FFolioDataModel::DiscoverModelNames(const FString& DocumentText)
{
	TArray<FString> Names;
	FRegexMatcher Matcher(FRegexPattern(TEXT("data-model\\s*=\\s*\"([^\"]+)\"")), DocumentText);
	while (Matcher.FindNext())
	{
		Names.AddUnique(Matcher.GetCaptureGroup(1));
	}
	return Names;
}

TArray<FString> FFolioDataModel::DiscoverEventNames(const FString& DocumentText)
{
	TArray<FString> Names;
	FRegexMatcher Attributes(FRegexPattern(TEXT("data-event-[\\w-]+\\s*=\\s*\"([^\"]*)\"")), DocumentText);
	while (Attributes.FindNext())
	{
		// An identifier followed by "(" in an event expression can only be a callback
		FRegexMatcher Calls(FRegexPattern(TEXT("([A-Za-z_]\\w*)\\s*\\(")), Attributes.GetCaptureGroup(1));
		while (Calls.FindNext())
		{
			Names.AddUnique(Calls.GetCaptureGroup(1));
		}
	}
	return Names;
}

FString FFolioDataModel::FindMockFile(const FString& ModelName)
{
	const FString Candidate = FFolioModule::Get().GetUiRoot() / TEXT("mock") / (ModelName + TEXT(".json"));
	return FPaths::FileExists(Candidate) ? Candidate : FString();
}

bool FFolioDataModel::Mount(Rml::Context* Context, const FString& ModelName, const FString& JsonPath,
	const TArray<FString>& EventNames)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FolioDataModel::Mount);

	if (!Context || ModelName.IsEmpty())
	{
		return false;
	}

	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *JsonPath))
	{
		UE_LOG(LogFolio, Warning, TEXT("could not read '%s'"), *JsonPath);
		return false;
	}

	TSharedPtr<FJsonObject> Parsed;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Parsed) || !Parsed.IsValid())
	{
		UE_LOG(LogFolio, Warning, TEXT("could not parse '%s'"), *JsonPath);
		return false;
	}

	// A file may hold the model directly, or several models keyed by name.
	if (const TSharedPtr<FJsonObject>* Nested = nullptr;
		Parsed->TryGetObjectField(ModelName, Nested) && Nested && Nested->IsValid())
	{
		Parsed = *Nested;
	}

	Rml::DataModelConstructor Constructor = Context->CreateDataModel(Folio::ToRmlString(ModelName));
	if (!Constructor)
	{
		UE_LOG(LogFolio, Warning, TEXT("could not create data model '%s'"), *ModelName);
		return false;
	}
	Folio::RegisterPathTransforms(Constructor);
	Folio::RegisterRampTransform(Constructor);

	for (const auto& Entry : Parsed->Values)
	{
		if (!Entry.Value.IsValid())
		{
			continue;
		}

		// Held before binding: RmlUi keeps the address, so the slot has to outlive this loop.
		TSharedPtr<FJsonValue>& Slot = *Slots.Add_GetRef(MakeUnique<TSharedPtr<FJsonValue>>(Entry.Value));
		Constructor.BindCustomDataVariable(Folio::ToRmlString(*Entry.Key), Definitions->For(&Slot));
	}

	for (const FString& Name : EventNames)
	{
		if (!Parsed->HasField(Name))
		{
			Constructor.BindEventCallback(Folio::ToRmlString(Name),
				[](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {});
		}
	}

	Handle = Constructor.GetModelHandle();
	bMounted = true;

	UE_LOG(LogFolio, Log, TEXT("mounted data model '%s' from '%s'"), *ModelName, *JsonPath);
	return true;
}
