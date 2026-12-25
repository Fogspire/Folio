#pragma once

#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/DataTypeRegister.h>
#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/Log.h>
#include <RmlUi/Core/Math.h>
#include <RmlUi/Core/Property.h>
#include <RmlUi/Core/PropertyParser.h>
#include <RmlUi/Core/StringUtilities.h>
#include <RmlUi/Core/StyleSheetSpecification.h>
#include <RmlUi/Core/Types.h>
#include <RmlUi/Core/Variant.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

namespace Folio
{
	namespace Detail
	{
		struct FRampStop
		{
			Rml::Colourb Colour;
			float Position = 0.0f;
			bool bPlaced = false;
		};

		/// Reads a stop written as in a gradient: a colour, then optionally where it sits, such as `#f0c832 30%`.
		inline bool ParseRampStop(const Rml::String& Text, FRampStop& Out)
		{
			Rml::String Colour = Rml::StringUtilities::StripWhitespace(Text);
			if (!Colour.empty() && Colour.back() == '%')
			{
				const size_t Space = Colour.find_last_of(" \t\r\n");
				if (Space == Rml::String::npos)
				{
					return false;
				}
				const Rml::String Number = Colour.substr(Space + 1, Colour.size() - Space - 2);
				char* End = nullptr;
				Out.Position = float(std::strtod(Number.c_str(), &End)) / 100.0f;
				if (Number.empty() || *End != '\0')
				{
					return false;
				}
				Out.bPlaced = true;
				Colour = Rml::StringUtilities::StripWhitespace(Colour.substr(0, Space));
			}

			Rml::PropertyParser* Parser = Rml::StyleSheetSpecification::GetParser("color");
			Rml::Property Parsed;
			if (!Parser || !Parser->ParseValue(Parsed, Colour, Rml::ParameterMap()))
			{
				return false;
			}
			Out.Colour = Parsed.Get<Rml::Colourb>();
			return true;
		}

		/// Positions the stops that name none, by the rules a CSS gradient follows: the ends at 0 and 1, the rest spread
		/// evenly between their placed neighbours, and none before the stop ahead of it.
		inline void PlaceRampStops(std::vector<FRampStop>& Stops)
		{
			if (!Stops.front().bPlaced)
			{
				Stops.front().Position = 0.0f;
				Stops.front().bPlaced = true;
			}
			if (!Stops.back().bPlaced)
			{
				Stops.back().Position = 1.0f;
				Stops.back().bPlaced = true;
			}

			float Furthest = Stops.front().Position;
			for (FRampStop& Stop : Stops)
			{
				if (Stop.bPlaced)
				{
					Furthest = std::max(Furthest, Stop.Position);
					Stop.Position = Furthest;
				}
			}

			size_t Previous = 0;
			for (size_t Index = 1; Index < Stops.size(); ++Index)
			{
				if (!Stops[Index].bPlaced)
				{
					continue;
				}
				const float Step = (Stops[Index].Position - Stops[Previous].Position) / float(Index - Previous);
				for (size_t Between = Previous + 1; Between < Index; ++Between)
				{
					Stops[Between].Position = Stops[Previous].Position + Step * float(Between - Previous);
				}
				Previous = Index;
			}
		}

		/// The colour at Value, blended premultiplied in sRGB so that it matches a linear-gradient of the same stops.
		inline Rml::Colourb SampleRamp(const std::vector<FRampStop>& Stops, float Value)
		{
			// Written so that NaN takes the first colour.
			if (!(Value > Stops.front().Position))
			{
				return Stops.front().Colour;
			}
			for (size_t Index = 1; Index < Stops.size(); ++Index)
			{
				const FRampStop& To = Stops[Index];
				if (Value >= To.Position)
				{
					continue;
				}
				const FRampStop& From = Stops[Index - 1];
				const float Alpha = (Value - From.Position) / (To.Position - From.Position);
				const float FromWeight = float(From.Colour.alpha) * (1.0f - Alpha);
				const float ToWeight = float(To.Colour.alpha) * Alpha;
				const float Opacity = FromWeight + ToWeight;

				Rml::Colourb Result(0, 0, 0, 0);
				if (Opacity > 0.0f)
				{
					for (int Channel = 0; Channel < 3; ++Channel)
					{
						const float Mixed = float(From.Colour[Channel]) * FromWeight + float(To.Colour[Channel]) * ToWeight;
						Result[Channel] = Rml::byte(Mixed / Opacity + 0.5f);
					}
					Result.alpha = Rml::byte(Opacity + 0.5f);
				}
				return Result;
			}
			return Stops.back().Colour;
		}

		/// The colour at Value as text, for a style or for part of a longer value such as a filter.
		inline Rml::String RampColour(const std::vector<FRampStop>& Stops, float Value)
		{
			const Rml::Colourb Colour = SampleRamp(Stops, Value);
			char Buffer[16];
			std::snprintf(Buffer, sizeof(Buffer), "#%02x%02x%02x%02x", unsigned(Colour.red), unsigned(Colour.green),
				unsigned(Colour.blue), unsigned(Colour.alpha));
			return Buffer;
		}

		/// The ramps read so far, by name. One that could not be read is held empty, so it is reported once.
		inline std::map<Rml::String, std::vector<FRampStop>>& RampFiles()
		{
			static std::map<Rml::String, std::vector<FRampStop>> Files;
			return Files;
		}

		inline bool IsRampName(const Rml::String& Text)
		{
			return !Text.empty() && std::all_of(Text.begin(), Text.end(), [](const char Character)
			{
				return std::isalnum(static_cast<unsigned char>(Character)) || Character == '_' || Character == '-';
			});
		}

		/// Reads `/UI/ramps/<Name>.ramp`: one stop per line, blank lines ignored. Empty if it cannot be read.
		inline std::vector<FRampStop> ReadRampFile(const Rml::String& Name)
		{
			const Rml::String Path = "/UI/ramps/" + Name + ".ramp";
			Rml::FileInterface* FileInterface = Rml::GetFileInterface();
			Rml::String Text;
			if (!FileInterface || !FileInterface->LoadFile(Path, Text))
			{
				Rml::Log::Message(Rml::Log::LT_WARNING, "'ramp' found no colour or ramp file named '%s' (looked for %s).",
					Name.c_str(), Path.c_str());
				return {};
			}

			std::vector<FRampStop> Stops;
			Rml::StringList Lines;
			Rml::StringUtilities::ExpandString(Lines, Text, '\n');
			for (const Rml::String& Line : Lines)
			{
				const Rml::String Trimmed = Rml::StringUtilities::StripWhitespace(Line);
				if (Trimmed.empty())
				{
					continue;
				}
				FRampStop Stop;
				if (!ParseRampStop(Trimmed, Stop))
				{
					Rml::Log::Message(Rml::Log::LT_WARNING, "%s: could not read the stop '%s'.", Path.c_str(), Trimmed.c_str());
					return {};
				}
				Stops.push_back(Stop);
			}
			if (Stops.empty())
			{
				Rml::Log::Message(Rml::Log::LT_WARNING, "%s has no colours in it.", Path.c_str());
				return {};
			}
			PlaceRampStops(Stops);
			return Stops;
		}

		inline const std::vector<FRampStop>& FindRamp(const Rml::String& Name)
		{
			std::map<Rml::String, std::vector<FRampStop>>& Files = RampFiles();
			auto Found = Files.find(Name);
			if (Found == Files.end())
			{
				Found = Files.emplace(Name, ReadRampFile(Name)).first;
			}
			return Found->second;
		}
	}

	/// Forgets every ramp file, so the next expression to name one reads it again. What a changed `.ramp` needs, along
	/// with rebuilding the documents, since an expression only runs again when its data changes.
	inline void ClearRamps()
	{
		Detail::RampFiles().clear();
	}

	/// Adds `ramp` to a data model, which picks a colour off a gradient by a value:
	///
	///  - `Fraction | ramp('#dc3232', '#f0c832 30%', '#3cc850')`: the colour at Fraction, as `#rrggbbaa`. Takes one or
	///    more stops, placed as a linear-gradient places them. Fraction outside the stops takes the nearest end.
	///  - `Fraction | ramp('health')`: the same, with the stops in `/UI/ramps/health.ramp`, one to a line.
	///
	/// Folio calls this for every data model it creates; call it on a model the game creates itself.
	inline void RegisterRampTransform(Rml::DataModelConstructor& Constructor)
	{
		// Every model in a context shares one register, and registering a name twice is an error.
		Rml::Variant Probe;
		if (Constructor.GetDataTypeRegister() == nullptr
			|| Constructor.GetDataTypeRegister()->GetTransformFuncRegister()->Call("ramp", Rml::VariantList(), Probe))
		{
			return;
		}
		Constructor.RegisterTransformFunc("ramp", [](const Rml::VariantList& Arguments) -> Rml::Variant
		{
			// No arguments at all is the probe above, not a mistake.
			if (Arguments.empty())
			{
				return Rml::Variant(Rml::String());
			}
			if (Arguments.size() < 2)
			{
				Rml::Log::Message(Rml::Log::LT_WARNING, "'ramp' needs at least one colour in brackets.");
				return Rml::Variant(Rml::String("transparent"));
			}

			std::vector<Detail::FRampStop> Stops(Arguments.size() - 1);
			const Rml::String First = Arguments[1].Get<Rml::String>();
			if (Stops.size() == 1 && Detail::IsRampName(First) && !Detail::ParseRampStop(First, Stops[0]))
			{
				const std::vector<Detail::FRampStop>& Named = Detail::FindRamp(First);
				return Named.empty() ? Rml::Variant(Rml::String("transparent"))
					: Rml::Variant(Detail::RampColour(Named, Arguments[0].Get<float>()));
			}
			for (size_t Index = 0; Index < Stops.size(); ++Index)
			{
				const Rml::String Text = Arguments[Index + 1].Get<Rml::String>();
				if (!Detail::ParseRampStop(Text, Stops[Index]))
				{
					Rml::Log::Message(Rml::Log::LT_WARNING,
						"'ramp' could not read the stop '%s'. Write a colour, then optionally a percentage: '#f0c832 30%%'.", Text.c_str());
					return Rml::Variant(Rml::String("transparent"));
				}
			}
			Detail::PlaceRampStops(Stops);
			return Rml::Variant(Detail::RampColour(Stops, Arguments[0].Get<float>()));
		});
	}
}
