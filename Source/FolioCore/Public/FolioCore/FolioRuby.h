#pragma once

#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/Factory.h>
#include <RmlUi/Core/StringUtilities.h>
#include <RmlUi/Core/XMLNodeHandler.h>
#include <RmlUi/Core/XMLParser.h>

#include <memory>

/**
 * `<ruby>`: a reading set above its base, for furigana, pinyin or any other annotation.
 *
 *     <ruby>漢字<rt>かんじ</rt></ruby>
 *
 * folio.rcss lays a ruby out as a column with the base on the line and the `<rt>` above it. A flex
 * column only lays out elements, so text written straight inside a `<ruby>` is wrapped in an `<rb>`
 * as it is parsed, which is the element the HTML form leaves implicit. `<text>` builds the same
 * three elements for `{ruby:}`, so both forms share one set of rules.
 *
 * Inline for the reason given in FolioBehaviours.h: the parser this registers with belongs to the
 * module that calls it.
 */
namespace Folio::Ruby
{
	namespace Detail
	{
		/// The default handler for everything inside a `<ruby>`, apart from where loose base text
		/// goes. A child element with a handler of its own still gets that handler.
		class FRubyNodeHandler final : public Rml::XMLNodeHandler
		{
		public:
			Rml::Element* ElementStart(Rml::XMLParser* Parser, const Rml::String& Name,
				const Rml::XMLAttributes& Attributes) override
			{
				Rml::Element* Parent = Parser->GetParseFrame()->element;
				Rml::ElementPtr Element = Rml::Factory::InstanceElement(Parent, Name, Name, Attributes);
				return Element ? Parent->AppendChild(std::move(Element)) : nullptr;
			}

			bool ElementEnd(Rml::XMLParser*, const Rml::String&) override { return true; }

			bool ElementData(Rml::XMLParser* Parser, const Rml::String& Data, Rml::XMLDataType Type) override
			{
				Rml::Element* Parent = Parser->GetParseFrame()->element;
				if (Parent == nullptr)
				{
					return false;
				}

				if (Type == Rml::XMLDataType::InnerXML)
				{
					// What a structural data view such as data-for reads, as the default handler stores it.
					Parent->SetAttribute("rmlui-inner-rml", Data);
					return true;
				}

				if (Parent->GetTagName() != "ruby")
				{
					return Rml::Factory::InstanceElementText(Parent, Data);
				}

				// The whitespace between `</rb>` and `<rt>` in indented markup is not a base.
				if (Rml::StringUtilities::StripWhitespace(Data).empty())
				{
					return true;
				}

				Rml::ElementPtr Base = Rml::Factory::InstanceElement(Parent, "rb", "rb", Rml::XMLAttributes());
				if (!Base)
				{
					return false;
				}
				Rml::Element* Added = Parent->AppendChild(std::move(Base));
				return Rml::Factory::InstanceElementText(Added, Data);
			}
		};
	}

	/// Adds the `<ruby>` parsing. Call from the module that called Rml::Initialise, after it.
	inline void RegisterFolioRuby()
	{
		Rml::XMLParser::RegisterNodeHandler("ruby", std::make_shared<Detail::FRubyNodeHandler>());
	}
}
