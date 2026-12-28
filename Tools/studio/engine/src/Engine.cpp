#include "AccessibilityReport.h"
#include "App.h"
#include "Bake.h"
#include "ColourVision.h"
#include "Diagnostics.h"
#include "Options.h"
#include "ElementPath.h"
#include "PerformanceReport.h"
#include "ProvenanceReport.h"
#include "backend/UipreviewBackendGLFW.h"

#include "FolioCore/FolioCoreVersion.h"
#include "FolioCore/FolioSemantics.h"

#include <RmlUi/Core/Animation.h>
#include <RmlUi/Core/ComputedValues.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/ElementText.h>
#include <RmlUi/Core/Property.h>
#include <RmlUi/Core/StringUtilities.h>
#include <RmlUi/Core/StyleSheetSpecification.h>

#include <GLFW/glfw3.h>
#include <emscripten/bind.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

using json = nlohmann::ordered_json;

namespace {

/** What an id resolves to when the element is one RmlUi generated, such as a scrollbar. */
const char* const kNoId = "?";

double Round2(float value)
{
	return std::round((double)value * 100.0) / 100.0;
}

json BoxRect(Rml::Element* element, Rml::BoxArea area)
{
	const Rml::Vector2f offset = element->GetAbsoluteOffset(area);
	const Rml::Vector2f size = element->GetBox().GetSize(area);
	return json::array({Round2(offset.x), Round2(offset.y), Round2(size.x), Round2(size.y)});
}

bool IsText(Rml::Element* element)
{
	return rmlui_dynamic_cast<Rml::ElementText*>(element) != nullptr;
}

/** Position among the parent's element children, text nodes not counted, or -1 for a generated child. */
int ElementIndex(Rml::Element* element)
{
	Rml::Element* parent = element->GetParentNode();
	if (!parent)
		return -1;

	int index = 0;
	for (int i = 0; i < parent->GetNumChildren(); ++i)
	{
		Rml::Element* child = parent->GetChild(i);
		if (child == element)
			return index;
		if (!IsText(child))
			++index;
	}
	return -1;
}

/**
 * Names an element by where it sits: element-child indices from the document down, as "0/2/1", and
 * the empty string for the document itself.
 *
 * Structural rather than the id-preferring selector the reports use, because the editor matches
 * elements against its own parse of the markup, and position is the one thing both sides can count.
 */
std::string StructuralId(Rml::Element* element, Rml::ElementDocument* document)
{
	std::vector<int> indices;
	for (Rml::Element* current = element; current && current != document; current = current->GetParentNode())
	{
		const int index = ElementIndex(current);
		if (index < 0)
			return kNoId;
		indices.push_back(index);
	}

	std::string id;
	for (auto it = indices.rbegin(); it != indices.rend(); ++it)
	{
		if (!id.empty())
			id += '/';
		id += std::to_string(*it);
	}
	return id;
}

/** Attributes that bind to a data model, so the element changes when its data does. Events and keys are not. */
bool IsBinding(const std::string& name)
{
	if (name.rfind("data-", 0) != 0)
		return false;
	return name != "data-model" && name != "data-loc" && name != "data-noloc" && name.rfind("data-event-", 0) != 0
		&& name.rfind("data-alias-", 0) != 0;
}

/** The binding on this element or an ancestor that sets a class, or empty when the class is written in the markup. */
std::string ClassBinding(Rml::Element* element, Rml::ElementDocument* document, const std::string& name)
{
	for (Rml::Element* current = element; current && current != document; current = current->GetParentNode())
	{
		const std::string binding = current->GetAttribute<Rml::String>("data-class-" + name, "");
		if (!binding.empty())
			return binding;
	}
	return {};
}

/**
 * What has to be true for this element's animation to run, as a person would say it.
 *
 * Empty means nothing can stop it: the rule applies from the markup alone. Otherwise each entry is one
 * thing that switches it on - a data-if or data-visible over it, a class the data sets, or hover or
 * focus in the selector - and the animation stops whenever any of them is false, because a hidden
 * element asks for no updates.
 */
json AnimationConditions(Rml::Element* element, Rml::ElementDocument* document)
{
	json conditions = json::array();
	const auto add = [&conditions](const std::string& text) {
		if (std::find(conditions.begin(), conditions.end(), text) == conditions.end())
			conditions.push_back(text);
	};

	for (Rml::Element* current = element; current && current != document; current = current->GetParentNode())
	{
		for (const char* name : {"data-if", "data-visible"})
		{
			const std::string expression = current->GetAttribute<Rml::String>(name, "");
			if (!expression.empty())
				add(expression);
		}
	}

	const Rml::Property* animation = element->GetProperty("animation");
	if (!animation || !animation->source)
	{
		if (element->HasAttribute("data-style-animation"))
			add(element->GetAttribute<Rml::String>("data-style-animation", ""));
		return conditions;
	}

	// The selector's classes and states, read off its text: a class the data sets, or a state the player
	// causes, is what the rule waits on. A class written in the markup is no condition at all.
	const std::string& selector = animation->source->rule_name;
	for (size_t at = 0; at < selector.size(); ++at)
	{
		const char mark = selector[at];
		if (mark != '.' && mark != ':')
			continue;
		size_t end = at + 1;
		while (end < selector.size() && (std::isalnum((unsigned char)selector[end]) || selector[end] == '-' || selector[end] == '_'))
			++end;
		const std::string name = selector.substr(at + 1, end - at - 1);
		if (mark == '.')
		{
			if (std::string binding = ClassBinding(element, document, name); !binding.empty())
				add(binding);
		}
		else if (name == "hover")
			add("hovered");
		else if (name == "focus" || name == "focus-visible")
			add("focused");
		else if (name == "active")
			add("pressed");
		else if (name == "checked")
			add("checked");
		at = end - 1;
	}
	return conditions;
}

/**
 * What about one element can make the document update: animations that never end, ones that end,
 * transitions waiting for a change, data bindings, and the layer effects whose cost rides on all of it.
 * Null when there is nothing.
 */
json DescribeActivity(Rml::Element* element, Rml::ElementDocument* document, const Rml::Vector2f viewport)
{
	const Rml::ComputedValues& computed = element->GetComputedValues();

	json forever = json::array();
	json finite = json::array();
	if (const Rml::AnimationList* animations = computed.animation())
	{
		for (const Rml::Animation& animation : *animations)
		{
			if (animation.paused)
				continue;
			if (animation.num_iterations < 0)
				forever.push_back(animation.name);
			else
				finite.push_back({{"name", animation.name}, {"times", animation.num_iterations}});
		}
	}

	json transitions = json::array();
	if (const Rml::TransitionList* list = computed.transition(); list && !list->none)
	{
		if (list->all)
			transitions.push_back("all");
		for (const Rml::Transition& transition : list->transitions)
			transitions.push_back(Rml::StyleSheetSpecification::GetPropertyName(transition.id));
	}

	json bindings = json::array();
	for (const auto& [name, value] : element->GetAttributes())
	{
		if (IsBinding(name))
			bindings.push_back(name);
	}

	std::string layer;
	const auto add = [&layer](const char* name) { layer += (layer.empty() ? "" : ", ") + std::string(name); };
	if (computed.has_box_shadow())
		add("box-shadow");
	if (computed.has_filter())
		add("filter");
	if (computed.has_backdrop_filter())
		add("backdrop-filter");
	if (computed.has_mask_image())
		add("mask-image");

	if (forever.empty() && finite.empty() && transitions.empty() && bindings.empty() && layer.empty())
		return nullptr;

	const Rml::Vector2f size = element->GetBox().GetSize(Rml::BoxArea::Border);
	json out;
	out["id"] = StructuralId(element, document);
	out["path"] = uipreview::ComputeElementPath(element);

	// What a person would call it: the tag, its id and its classes. The path is exact but unreadable
	// once nothing on the way has an id.
	std::string label = element->GetTagName();
	if (!element->GetId().empty())
		label += "#" + element->GetId();
	Rml::StringList classes;
	Rml::StringUtilities::ExpandString(classes, element->GetClassNames(), ' ');
	for (const std::string& name : classes)
	{
		if (!name.empty())
			label += "." + name;
	}
	out["label"] = label;
	out["visible"] = element->IsVisible();
	out["conditions"] = forever.empty() ? json::array() : AnimationConditions(element, document);
	out["forever"] = std::move(forever);
	out["finite"] = std::move(finite);
	out["transitions"] = std::move(transitions);
	out["bindings"] = std::move(bindings);
	out["layer"] = layer;
	out["coverage"] = viewport.x > 0.0f && viewport.y > 0.0f ? Round2(size.x * size.y / (viewport.x * viewport.y)) : 0.0;
	return out;
}

void CollectActivity(Rml::Element* element, Rml::ElementDocument* document, const Rml::Vector2f viewport, json& out)
{
	if (!element || IsText(element))
		return;

	if (element != document)
	{
		json entry = DescribeActivity(element, document, viewport);
		if (!entry.is_null() && entry["id"] != kNoId)
			out.push_back(std::move(entry));
	}

	for (int i = 0; i < element->GetNumChildren(); ++i)
		CollectActivity(element->GetChild(i), document, viewport, out);
}

Rml::Element* ResolveStructuralId(Rml::ElementDocument* document, const std::string& id)
{
	Rml::Element* current = document;
	size_t position = 0;

	while (current && position < id.size())
	{
		const size_t slash = id.find('/', position);
		const std::string segment = id.substr(position, slash == std::string::npos ? std::string::npos : slash - position);
		position = slash == std::string::npos ? id.size() : slash + 1;

		int wanted = 0;
		for (const char c : segment)
		{
			if (c < '0' || c > '9')
				return nullptr;
			wanted = wanted * 10 + (c - '0');
		}

		Rml::Element* found = nullptr;
		int index = 0;
		for (int i = 0; i < current->GetNumChildren() && !found; ++i)
		{
			Rml::Element* child = current->GetChild(i);
			if (IsText(child))
				continue;
			if (index++ == wanted)
				found = child;
		}
		current = found;
	}

	return current;
}

json Attributes(Rml::Element* element)
{
	json out = json::object();
	for (const auto& [name, value] : element->GetAttributes())
		out[name] = value.Get<Rml::String>();
	return out;
}

std::string OwnText(Rml::Element* element)
{
	std::string out;
	for (int i = 0; i < element->GetNumChildren(); ++i)
	{
		if (Rml::ElementText* text = rmlui_dynamic_cast<Rml::ElementText*>(element->GetChild(i)))
			out += text->GetText();
	}
	return out;
}

json DescribeTree(Rml::Element* element, const std::string& id)
{
	json node;
	node["id"] = id;
	node["tag"] = element->GetTagName();
	node["attributes"] = Attributes(element);
	node["rect"] = BoxRect(element, Rml::BoxArea::Border);
	node["visible"] = element->IsVisible(true);
	node["text"] = OwnText(element);

	json children = json::array();
	int index = 0;
	for (int i = 0; i < element->GetNumChildren(); ++i)
	{
		Rml::Element* child = element->GetChild(i);
		if (IsText(child))
			continue;
		children.push_back(DescribeTree(child, id.empty() ? std::to_string(index) : id + "/" + std::to_string(index)));
		++index;
	}
	node["children"] = std::move(children);
	return node;
}

const char* SeverityName(uipreview::Severity severity)
{
	switch (severity)
	{
	case uipreview::Severity::Error: return "error";
	case uipreview::Severity::Warning: return "warning";
	default: return "info";
	}
}

json RecordJson(const uipreview::Record& record)
{
	json out = {
		{"severity", SeverityName(record.severity)},
		{"code", record.code},
		{"file", record.file},
		{"line", record.line},
		{"message", record.message},
	};
	if (!record.data.empty())
		out["data"] = record.data;
	return out;
}

json RecordsJson(const uipreview::Diagnostics& diagnostics)
{
	json out = json::array();
	for (const uipreview::Record& record : diagnostics.Records())
		out.push_back(RecordJson(record));
	return out;
}

/** One node of what a screen reader reads, named by the same structural id the rest of the page uses. */
json SemanticJson(const Folio::FSemanticNode& node, Rml::ElementDocument* document)
{
	json out;
	out["role"] = Folio::RoleName(node.Role);
	out["id"] = node.Element && node.Element != document ? StructuralId(node.Element, document) : std::string();
	out["name"] = node.Name;
	if (!node.Description.empty())
		out["description"] = node.Description;
	if (!node.Value.empty())
		out["value"] = node.Value;
	if (node.SetSize > 1)
	{
		out["position"] = node.Position;
		out["setSize"] = node.SetSize;
	}
	if (!node.Column.empty())
		out["column"] = node.Column;
	if (node.Interactive)
		out["interactive"] = true;
	if (node.Disabled)
		out["disabled"] = true;
	if (node.Checkable)
		out["checked"] = node.Checked;

	json children = json::array();
	for (const Folio::FSemanticNode& child : node.Children)
		children.push_back(SemanticJson(child, document));
	out["children"] = std::move(children);
	return out;
}

Folio::EInputDevice ParseDevice(const std::string& name)
{
	if (name == "gamepad")
		return Folio::EInputDevice::Gamepad;
	return name == "mouse" ? Folio::EInputDevice::Mouse : Folio::EInputDevice::Keyboard;
}

/** One document open on one canvas, driven a frame at a time by the page. */
class Engine {
public:
	/** Opens a document. Settings are JSON: root, document, width, height, and the optional dpRatio,
	    themes, culture, textScale, reducedMotion, data, time (the clock's reading as it loads) and the
	    player's settings: inputDevice, confirmButton, simulate, textSpeed, instantText,
	    noScreenEffects and contrast. */
	bool Open(const std::string& settings_text)
	{
		const json settings = json::parse(settings_text, nullptr, false);

		// The same document opened again, as a mock edit or the timeline does, draws the same images.
		uipreview::CachedImages images;
		if (app && settings.is_object() && settings.value("document", std::string()) == options.document
			&& settings.value("root", std::string()) == options.root)
			app->LeaveImagesTo(images);

		Close();
		if (!settings.is_object())
			return false;

		options = uipreview::Options();
		options.host_driven = true;
		options.watch = false;
		options.write_assets_wanted = false;
		options.root = settings.value("root", std::string());
		options.document = settings.value("document", std::string());
		options.width = settings.value("width", 1920);
		options.height = settings.value("height", 1080);
		options.culture = settings.value("culture", std::string());
		options.data_path = settings.value("data", std::string());
		options.text_scale = settings.value("textScale", 1.0f);
		options.reduced_motion = settings.value("reducedMotion", false);
		options.start_time = settings.value("time", 0.0);
		// The markup lint checks, which the command line only runs under --strict.
		options.strict = true;
		options.input_device = ParseDevice(settings.value("inputDevice", std::string("keyboard")));
		options.confirm_button = settings.value("confirmButton", std::string("south")) == "east"
			? Folio::EConfirmButton::East : Folio::EConfirmButton::South;
		if (!uipreview::ParseColourVision(settings.value("simulate", std::string("none")), options.simulate))
			options.simulate = uipreview::ColourVision::Normal;
		options.text_speed = settings.value("textSpeed", 1.0f);
		options.instant_text = settings.value("instantText", false);
		options.no_screen_effects = settings.value("noScreenEffects", false);
		options.a11y_contrast = settings.value("contrast", 4.5f);
		if (settings.contains("dpRatio") && settings["dpRatio"].is_number())
		{
			options.dp_ratio = settings["dpRatio"].get<float>();
			options.dp_ratio_fixed = options.dp_ratio > 0.0f;
		}
		if (settings.contains("themes") && settings["themes"].is_array())
		{
			for (const json& theme : settings["themes"])
				options.themes.push_back(theme.get<std::string>());
		}

		diagnostics.Reset();
		app = std::make_unique<uipreview::App>(options, diagnostics);
		app->AdoptImages(std::move(images));

		if (!app->Initialise() || !app->GetDocument())
		{
			// The records outlive the app, so the page can still say why.
			app.reset();
			return false;
		}

		// Latches the context into the backend's input callbacks, which the browser calls between frames.
		Backend::ProcessEvents(app->GetContext());
		// The backend is made by the app, so it starts with the default clear.
		Backend::SetTransparentClear(transparent);
		return true;
	}

	void Close() { app.reset(); }

	bool IsOpen() const { return app != nullptr; }

	void Frame(double seconds)
	{
		if (app)
			app->StepLive(seconds);
	}

	/** A ratio of zero or less derives it from the size, the way a resized game window does. */
	void Resize(int width, int height, double dp_ratio)
	{
		if (!app || width <= 0 || height <= 0)
			return;

		options.width = width;
		options.height = height;
		options.dp_ratio_fixed = dp_ratio > 0.0;
		if (options.dp_ratio_fixed)
			options.dp_ratio = (float)dp_ratio;

		glfwSetWindowSize(Backend::GetWindow(), width, height);
		app->ApplyViewportSize(width, height);
	}

	/** Takes a JSON array of absolute paths and reloads as little as they require. */
	void FilesChanged(const std::string& paths_text)
	{
		const json paths = json::parse(paths_text, nullptr, false);
		if (!app || !paths.is_array())
			return;

		std::vector<std::string> changed;
		for (const json& path : paths)
		{
			std::string value = path.get<std::string>();
			std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return (char)std::tolower(c); });
			changed.push_back(std::move(value));
		}
		app->HandleFileChanges(changed);
	}

	/** The elements under a point, innermost first, as a JSON array of ids ending at the document. */
	std::string HitTest(double x, double y) const
	{
		json chain = json::array();
		if (!app)
			return chain.dump();

		Rml::ElementDocument* document = app->GetDocument();
		for (Rml::Element* element = app->GetContext()->GetElementAtPoint(Rml::Vector2f((float)x, (float)y));
			element && element != document; element = element->GetParentNode())
		{
			if (element->GetOwnerDocument() != document)
				break;

			const std::string id = StructuralId(element, document);
			if (id != kNoId)
				chain.push_back(id);
		}
		chain.push_back("");
		return chain.dump();
	}

	std::string Tree() const
	{
		return app ? DescribeTree(app->GetDocument(), std::string()).dump() : std::string("null");
	}

	/**
	 * Boxes, rule-set properties with their sources, inline properties and attributes of one element.
	 * `names_text` is a JSON array of further properties to resolve whether or not a rule set them.
	 */
	std::string Inspect(const std::string& id, const std::string& names_text) const
	{
		Rml::Element* element = app ? ResolveStructuralId(app->GetDocument(), id) : nullptr;
		if (!element)
			return "null";

		json out;
		out["id"] = id;
		out["tag"] = element->GetTagName();
		out["attributes"] = Attributes(element);
		out["boxes"] = {
			{"margin", BoxRect(element, Rml::BoxArea::Margin)},
			{"border", BoxRect(element, Rml::BoxArea::Border)},
			{"padding", BoxRect(element, Rml::BoxArea::Padding)},
			{"content", BoxRect(element, Rml::BoxArea::Content)},
		};
		out["rules"] = uipreview::DescribeRuleProperties(element);
		// A property can reach an element from a rule that matched an ancestor. That rule is not one
		// an edit to this element should land on, so the two are told apart here.
		for (json& rule : out["rules"])
			rule["inherited"] = element->GetLocalProperty(rule["name"].get<std::string>()) == nullptr;

		json inline_properties = json::object();
		for (const auto& [property_id, property] : element->GetLocalStyleProperties())
			inline_properties[Rml::StyleSheetSpecification::GetPropertyName(property_id)] = property.ToString();
		out["inline"] = std::move(inline_properties);

		json computed = json::object();
		const json names = json::parse(names_text, nullptr, false);
		if (names.is_array())
		{
			for (const json& name : names)
			{
				const std::string property_name = name.get<std::string>();
				if (const Rml::Property* property = element->GetProperty(property_name))
					computed[property_name] = property->ToString();
			}
		}
		out["computed"] = std::move(computed);

		return out.dump();
	}

	std::string Diagnostics() const { return RecordsJson(diagnostics).dump(); }

	/**
	 * The accessibility and performance checks `uipreview --a11y` runs, against the document as it
	 * stands. Kept apart from Diagnostics, which accumulate while the document is open, so running
	 * them again after an edit replaces the last findings rather than adding to them.
	 */
	std::string Checks()
	{
		uipreview::Diagnostics found;
		found.SetRoot(options.root);
		if (app && app->GetDocument())
		{
			uipreview::CheckAccessibility(options, *app, found);
			uipreview::CheckPerformance(options, *app, found);
		}
		return RecordsJson(found).dump();
	}

	/** What a screen reader reads out, in the order it reads it. */
	std::string AccessibilityTree() const
	{
		if (!app || !app->GetDocument())
			return "null";
		Rml::ElementDocument* document = app->GetDocument();
		return SemanticJson(Folio::BuildSemanticTree(document), document).dump();
	}

	/**
	 * Renders `frames` frames from where the clock stands and reports flashing over the WCAG limit, as
	 * `uipreview --flash-check` does. Moves the clock on, so the page reopens the document after.
	 */
	std::string CheckFlashing(int frames)
	{
		if (!app)
			return "null";

		options.filmstrip_frames = std::max(2, frames);
		const size_t before = diagnostics.Records().size();
		app->CheckFlashing();

		json result = nullptr;
		const std::vector<uipreview::Record>& records = diagnostics.Records();
		for (size_t i = before; i < records.size(); ++i)
		{
			if (records[i].code.find("A11Y-FLASH") != std::string::npos)
				result = RecordJson(records[i]);
		}
		return result.dump();
	}

	/**
	 * When the document would next update in the game, and every element that can make it.
	 *
	 * `next` is what RmlUi asked for after the last frame: 0 for every frame, a number of seconds for a
	 * timer such as a caret blink, and null for not until something changes. Folio skips every frame
	 * until then, so null is a document that costs nothing while it sits there.
	 */
	std::string Activity() const
	{
		if (!app || !app->GetDocument())
			return "null";

		Rml::Context* context = app->GetContext();
		const double next = context->GetNextUpdateDelay();
		const Rml::Vector2i dimensions = context->GetDimensions();

		json elements = json::array();
		CollectActivity(app->GetDocument(), app->GetDocument(), Rml::Vector2f(float(dimensions.x), float(dimensions.y)), elements);

		json out;
		out["next"] = std::isfinite(next) ? json(Round2(float(next))) : json(nullptr);
		out["elements"] = std::move(elements);
		return out.dump();
	}

	/** Sets a property on the live element only, for previewing a gesture before it is written to source. */
	bool SetInlineProperty(const std::string& id, const std::string& name, const std::string& value)
	{
		Rml::Element* element = app ? ResolveStructuralId(app->GetDocument(), id) : nullptr;
		return element && element->SetProperty(name, value);
	}

	void RemoveInlineProperty(const std::string& id, const std::string& name)
	{
		if (Rml::Element* element = app ? ResolveStructuralId(app->GetDocument(), id) : nullptr)
			element->RemoveProperty(name);
	}

	bool Screenshot(const std::string& path) { return app && app->CaptureTo(path); }

	/** Updates the document at a time without drawing it, so a later time can be reached in steps. */
	void Step(double seconds)
	{
		if (app)
			app->Advance(seconds);
	}

	/**
	 * Renders one element alone to a PNG, as `uipreview --bake` does. The element is named by a
	 * temporary id, since the bake finds it by selector and the page names elements by position.
	 * Diagnostics say why when it returns false.
	 */
	bool Bake(const std::string& id, const std::string& path, int margin)
	{
		Rml::Element* element = app ? ResolveStructuralId(app->GetDocument(), id) : nullptr;
		if (!element)
			return false;

		const std::string own_id = element->GetId();
		element->SetId("folio-studio-bake");
		options.bakes = {"#folio-studio-bake=" + path};
		options.bake_margin = margin;
		const bool ok = uipreview::RunBakes(options, *app, diagnostics);
		// A bake turns the transparent clear off when it finishes, whatever the canvas had.
		Backend::SetTransparentClear(transparent);
		options.bakes.clear();
		element->SetId(own_id);
		if (own_id.empty())
			element->RemoveAttribute("id");
		return ok;
	}

	/**
	 * Every state machine in the document: its key, source, current state, the classes it has put on,
	 * its inputs with their values, and the structural id of the element it runs on.
	 */
	std::string Machines() const
	{
		json out = json::array();
		if (!app || !app->GetDocument())
			return out.dump();

		for (const Folio::Machine::FReport& report : app->GetMachines().Describe())
		{
			json inputs = json::array();
			for (const auto& [input, value] : report.Inputs)
			{
				json entry = {{"name", input->Name}, {"type", Folio::Machine::InputTypeName(input->Type)}};
				if (input->Type == Folio::Machine::EInputType::Enum)
				{
					entry["options"] = input->Options;
					entry["value"] = value.Text;
				}
				else if (input->Type == Folio::Machine::EInputType::Bool)
					entry["value"] = value.Number != 0.0;
				else if (input->Type == Folio::Machine::EInputType::Number)
					entry["value"] = value.Number;
				inputs.push_back(std::move(entry));
			}
			out.push_back({
				{"key", report.Key},
				{"source", report.Source},
				{"state", report.State},
				{"classes", report.Classes},
				{"inputs", std::move(inputs)},
				{"element", report.Element ? StructuralId(report.Element, app->GetDocument()) : std::string(kNoId)},
			});
		}
		return out.dump();
	}

	/** Sets an input from its text form, as an attribute would. The next frame steps the machine. */
	bool SetMachineInput(const std::string& key, const std::string& input, const std::string& value)
	{
		return app && app->GetMachines().SetInput(key, input, value);
	}

	bool FireMachineTrigger(const std::string& key, const std::string& trigger)
	{
		return app && app->GetMachines().Fire(key, trigger);
	}

	/** Clears to nothing rather than black, so whatever is behind the canvas shows through. */
	void SetTransparent(bool value)
	{
		transparent = value;
		if (app)
			Backend::SetTransparentClear(value);
	}

private:
	bool transparent = false;
	uipreview::Options options;
	/** Declared before the app, which holds a reference to it. */
	uipreview::Diagnostics diagnostics;
	std::unique_ptr<uipreview::App> app;
};

std::string Version()
{
	return Folio::GetCoreVersionString();
}

} // namespace

EMSCRIPTEN_BINDINGS(folio_engine)
{
	emscripten::function("version", &Version);

	emscripten::class_<Engine>("Engine")
		.constructor<>()
		.function("open", &Engine::Open)
		.function("close", &Engine::Close)
		.function("isOpen", &Engine::IsOpen)
		.function("frame", &Engine::Frame)
		.function("resize", &Engine::Resize)
		.function("filesChanged", &Engine::FilesChanged)
		.function("hitTest", &Engine::HitTest)
		.function("tree", &Engine::Tree)
		.function("inspect", &Engine::Inspect)
		.function("diagnostics", &Engine::Diagnostics)
		.function("checks", &Engine::Checks)
		.function("accessibilityTree", &Engine::AccessibilityTree)
		.function("checkFlashing", &Engine::CheckFlashing)
		.function("activity", &Engine::Activity)
		.function("setInlineProperty", &Engine::SetInlineProperty)
		.function("removeInlineProperty", &Engine::RemoveInlineProperty)
		.function("screenshot", &Engine::Screenshot)
		.function("step", &Engine::Step)
		.function("bake", &Engine::Bake)
		.function("setTransparent", &Engine::SetTransparent)
		.function("machines", &Engine::Machines)
		.function("setMachineInput", &Engine::SetMachineInput)
		.function("fireMachineTrigger", &Engine::FireMachineTrigger);
}
