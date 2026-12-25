#include "DataModel.h"
#include "FolioCore/FolioPath.h"
#include "FolioCore/FolioRamp.h"

#include "Diagnostics.h"

#include <RmlUi/Core/Context.h>

#include <cmath>
#include <fstream>

using ordered_json = nlohmann::ordered_json;

namespace uipreview {

namespace {

class JsonScalarDefinition;
class JsonArrayDefinition;
class JsonStructDefinition;

/** Matches MaxLeafDepth in the engine's FolioObjectModel.cpp: how far below a bound property a view model is mirrored. */
constexpr int kViewModelDepth = 4;

/**
 * Finds what a mock holds that no view model can: an array directly inside an array, which has no UPROPERTY
 * form, and members deeper than the engine mirrors. Both render here from the mock and are empty in the game.
 */
void FindUnbindable(const ordered_json& node, const std::string& path, int depth, bool in_array, std::vector<std::string>& out)
{
	if (out.size() >= 4)
		return;

	if (node.is_array())
	{
		if (in_array)
		{
			out.push_back("'" + path + "' is an array inside an array, which a view model cannot hold (TArray<TArray<>> is not a UPROPERTY)");
			return;
		}

		// An element sits at its array's depth; its members are one below.
		if (depth < kViewModelDepth)
		{
			for (size_t index = 0; index < node.size(); ++index)
				FindUnbindable(node[index], path + "[" + std::to_string(index) + "]", depth, true, out);
			return;
		}
	}

	if (depth > kViewModelDepth || (node.is_array() && depth >= kViewModelDepth))
	{
		out.push_back("'" + path + "' is nested deeper than the engine binds a view model (" + std::to_string(kViewModelDepth)
			+ " levels of structs and lists below a property)");
		return;
	}

	if (node.is_object())
	{
		for (const auto& entry : node.items())
			FindUnbindable(entry.value(), path.empty() ? entry.key() : path + "." + entry.key(), path.empty() ? 0 : depth + 1, false, out);
	}
}

} // namespace

/**
 * One definition per JSON kind, shared by every node of that kind. The node pointer carries
 * all the state, so children returned from Child() need no registration of their own.
 */
class JsonDataModel::Definitions {
public:
	Rml::DataVariable For(ordered_json& node)
	{
		if (node.is_object())
			return Rml::DataVariable(&structure, &node);
		if (node.is_array())
			return Rml::DataVariable(&array, &node);
		return Rml::DataVariable(&scalar, &node);
	}

	class Scalar final : public Rml::VariableDefinition {
	public:
		Scalar() : VariableDefinition(Rml::DataVariableType::Scalar) {}

		bool Get(void* ptr, Rml::Variant& variant) override
		{
			const ordered_json& node = *static_cast<ordered_json*>(ptr);
			if (node.is_string())
				variant = node.get<std::string>();
			else if (node.is_boolean())
				variant = node.get<bool>();
			else if (node.is_number_integer())
				variant = node.get<int>();
			else if (node.is_number_float())
				variant = (float)node.get<double>();
			else if (node.is_null())
				variant = Rml::String();
			else
				variant = node.dump();
			return true;
		}

		bool Set(void* ptr, const Rml::Variant& variant) override
		{
			ordered_json& node = *static_cast<ordered_json*>(ptr);
			node = Written(node, variant);
			return true;
		}

		/**
		 * The value a write leaves, in the JSON type the mock already gave it.
		 *
		 * A checkbox writes a bool and a number field may write text, and stored as text either one comes back
		 * wrong: a "false" string is truthy, and `+` joins strings rather than adding them. A node with no type
		 * yet takes the variant's.
		 */
		static ordered_json Written(const ordered_json& node, const Rml::Variant& variant)
		{
			if (node.is_boolean())
				return variant.Get<bool>();

			if (node.is_number())
			{
				double number = 0.0;
				// Text that does not read as a number is kept as typed rather than becoming 0.
				if (variant.GetInto(number))
					return Number(number);
				return variant.Get<Rml::String>();
			}

			if (node.is_string())
				return variant.Get<Rml::String>();

			switch (variant.GetType())
			{
			case Rml::Variant::BOOL: return variant.Get<bool>();
			case Rml::Variant::BYTE:
			case Rml::Variant::INT:
			case Rml::Variant::INT64:
			case Rml::Variant::UINT:
			case Rml::Variant::UINT64:
			case Rml::Variant::FLOAT:
			case Rml::Variant::DOUBLE: return Number(variant.Get<double>());
			default: return variant.Get<Rml::String>();
			}
		}

		/** A whole number stays an integer, so a count still reads "3" rather than "3.000000". */
		static ordered_json Number(const double number)
		{
			if (std::floor(number) == number && std::fabs(number) < 9.0e15)
				return (long long)number;
			return number;
		}
	};

	/**
	 * How many entries an array has, as a scalar.
	 *
	 * RmlUi calls VariableDefinition::Size() from data-for and nowhere else, so nothing in a data
	 * expression can reach an array's length: `{{ items.size }}` and `{{ items | size }}` both
	 * fail, and a transform function cannot help because transforms take Variants and an array
	 * cannot produce one. Every screen that wants "3 items" or an empty-list message needs it.
	 */
	class Count final : public Rml::VariableDefinition {
	public:
		Count() : VariableDefinition(Rml::DataVariableType::Scalar) {}

		bool Get(void* ptr, Rml::Variant& variant) override
		{
			variant = (int)static_cast<ordered_json*>(ptr)->size();
			return true;
		}
	};

	class Array final : public Rml::VariableDefinition {
	public:
		explicit Array(Definitions& owner) : VariableDefinition(Rml::DataVariableType::Array), owner(owner) {}

		int Size(void* ptr) override { return (int)static_cast<ordered_json*>(ptr)->size(); }

		Rml::DataVariable Child(void* ptr, const Rml::DataAddressEntry& address) override
		{
			ordered_json& node = *static_cast<ordered_json*>(ptr);

			// An array has no named members of its own, so this shadows nothing.
			if (address.index < 0 && address.name == "size")
				return Rml::DataVariable(&owner.count, ptr);

			if (address.index < 0 || address.index >= (int)node.size())
				return Rml::DataVariable();
			return owner.For(node[(size_t)address.index]);
		}

	private:
		Definitions& owner;
	};

	class Struct final : public Rml::VariableDefinition {
	public:
		explicit Struct(Definitions& owner) : VariableDefinition(Rml::DataVariableType::Struct), owner(owner) {}

		Rml::DataVariable Child(void* ptr, const Rml::DataAddressEntry& address) override
		{
			ordered_json& node = *static_cast<ordered_json*>(ptr);
			const auto it = node.find(address.name);
			if (it == node.end())
				return Rml::DataVariable();
			return owner.For(*it);
		}

	private:
		Definitions& owner;
	};

	Scalar scalar;
	Count count;
	Array array {*this};
	Struct structure {*this};
};

JsonDataModel::JsonDataModel(Diagnostics& in_diagnostics)
	: diagnostics(in_diagnostics), definitions(std::make_unique<Definitions>())
{}

JsonDataModel::~JsonDataModel() = default;

bool JsonDataModel::MountEmpty(Rml::Context* context, const std::string& model_name)
{
	name = model_name;
	Rml::DataModelConstructor constructor = context->CreateDataModel(model_name);
	if (!constructor)
	{
		diagnostics.Report(Severity::Error, "E-DATA-MODEL", "could not create data model '" + model_name + "'");
		return false;
	}
	Folio::RegisterPathTransforms(constructor);
	Folio::RegisterRampTransform(constructor);

	auto slot = std::make_unique<ordered_json>(ordered_json::object());
	constructor.BindCustomDataVariable("preview", definitions->For(*slot));
	slots["preview"] = std::move(slot);
	BindEventStubs(constructor);

	handle = constructor.GetModelHandle();
	mounted = true;
	return true;
}

bool JsonDataModel::Mount(Rml::Context* context, const std::string& model_name, const std::string& path)
{
	json_path = path;
	name = model_name;

	std::ifstream file(path);
	if (!file)
	{
		diagnostics.Report(Severity::Error, "E-DATA-NOTFOUND", "could not open data file: " + path);
		return false;
	}

	ordered_json parsed;
	try
	{
		file >> parsed;
	}
	catch (const std::exception& e)
	{
		diagnostics.Report(Severity::Error, "E-DATA-PARSE", std::string("could not parse ") + path + ": " + e.what());
		return false;
	}

	if (!parsed.is_object())
	{
		diagnostics.Report(Severity::Error, "E-DATA-SHAPE", "the data file must contain a JSON object at the top level");
		return false;
	}

	// A file may either hold the model directly, or hold several models keyed by name.
	if (const auto it = parsed.find(model_name); it != parsed.end() && it->is_object())
		parsed = *it;

	Rml::DataModelConstructor constructor = context->CreateDataModel(model_name);
	if (!constructor)
	{
		diagnostics.Report(Severity::Error, "E-DATA-MODEL", "could not create data model '" + model_name + "'");
		return false;
	}
	Folio::RegisterPathTransforms(constructor);
	Folio::RegisterRampTransform(constructor);

	std::vector<std::string> unbindable;
	FindUnbindable(parsed, "", 0, false, unbindable);
	for (const std::string& problem : unbindable)
		diagnostics.Report(Severity::Warning, "W-DATA-SHAPE", problem + ": it shows here from the mock and is empty in the game");

	// Documents are expected to be able to bind run information regardless of what the mock
	// file happens to contain, and a slot cannot be added once the model is built.
	if (!parsed.contains("preview"))
		parsed["preview"] = ordered_json::object();

	for (auto& entry : parsed.items())
	{
		auto slot = std::make_unique<ordered_json>(entry.value());
		if (!constructor.BindCustomDataVariable(entry.key(), definitions->For(*slot)))
			diagnostics.Report(Severity::Warning, "W-DATA-BIND", "could not bind '" + entry.key() + "'");
		slots[entry.key()] = std::move(slot);
	}
	BindEventStubs(constructor);

	handle = constructor.GetModelHandle();
	mounted = true;
	return true;
}

void JsonDataModel::BindEventStubs(Rml::DataModelConstructor& constructor)
{
	for (const std::string& name : event_stubs)
	{
		// A mock key of the same name is a variable, and the document means that instead.
		if (slots.find(name) == slots.end())
			constructor.BindEventCallback(name, [](Rml::DataModelHandle, Rml::Event&, const Rml::VariantList&) {});
	}
}

bool JsonDataModel::Assign(const ordered_json& source, bool warn_about_new_keys, bool blank_missing)
{
	for (auto& entry : source.items())
	{
		const auto it = slots.find(entry.key());
		if (it == slots.end())
		{
			if (warn_about_new_keys)
			{
				// The constructor is gone once the model exists, so a name that was not
				// present at mount time cannot be bound without rebuilding the document.
				diagnostics.Report(Severity::Warning, "W-DATA-NEWKEY",
					"'" + entry.key() + "' appeared after the model was built and cannot be bound; reload the document");
			}
			continue;
		}
		*it->second = entry.value();
	}

	// Names that disappeared keep their slot, blanked, so bindings resolve rather than break.
	for (auto& [name, slot] : slots)
	{
		if (blank_missing && source.find(name) == source.end())
			*slot = nullptr;
	}

	if (handle)
		handle.DirtyAllVariables();
	return true;
}

bool JsonDataModel::Reload()
{
	if (json_path.empty())
		return false;

	return AssignFrom(json_path);
}

bool JsonDataModel::AssignFrom(const std::string& path)
{
	std::ifstream file(path);
	if (!file)
	{
		diagnostics.Report(Severity::Warning, "W-DATA-REREAD", "could not open " + path);
		return false;
	}

	ordered_json parsed;
	try
	{
		file >> parsed;
	}
	catch (const std::exception& e)
	{
		diagnostics.Report(Severity::Error, "E-DATA-PARSE", std::string("could not parse ") + path + ": " + e.what());
		return false;
	}

	return Assign(parsed, true);
}

void JsonDataModel::TransformStrings(const std::function<std::string(const std::string&)>& transform)
{
	// Data-bound text never passes through the document's data-loc pass, so HUD strings would
	// otherwise escape pseudo-localization entirely, which is where overflow actually bites.
	const std::function<void(ordered_json&)> visit = [&](ordered_json& node) {
		if (node.is_string())
			node = transform(node.get<std::string>());
		else if (node.is_object() || node.is_array())
		{
			for (auto& child : node)
				visit(child);
		}
	};

	for (auto& [name, slot] : slots)
		visit(*slot);

	if (handle)
		handle.DirtyAllVariables();
}

void JsonDataModel::SetPreviewInfo(const std::string& culture, int width, int height, float dp_ratio)
{
	const auto it = slots.find("preview");
	if (it == slots.end())
		return;

	ordered_json& preview = *it->second;
	if (!preview.is_object())
		preview = ordered_json::object();

	// Only fill what the file did not, so a mock can override any of it.
	if (!preview.contains("culture"))
		preview["culture"] = culture;
	if (!preview.contains("width"))
		preview["width"] = width;
	if (!preview.contains("height"))
		preview["height"] = height;
	if (!preview.contains("dp_ratio"))
		preview["dp_ratio"] = dp_ratio;
	if (!preview.contains("device"))
		preview["device"] = "keyboard";

	if (handle)
		handle.DirtyAllVariables();
}

} // namespace uipreview
