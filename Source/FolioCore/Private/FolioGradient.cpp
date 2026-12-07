#include "FolioCore/FolioGradient.h"
#include "FolioCore/FolioTrace.h"

#include <RmlUi/Core/DecorationTypes.h>
#include <RmlUi/Core/Dictionary.h>
#include <RmlUi/Core/Variant.h>

#include <algorithm>
#include <cmath>

namespace
{
	constexpr float SmallNumber = 1.e-4f;
	constexpr float TwoPi = 6.28318530717958647692f;

	const Rml::Variant* Find(const Rml::Dictionary& Parameters, const char* Key)
	{
		const auto It = Parameters.find(Key);
		return It != Parameters.end() ? &It->second : nullptr;
	}

	template <typename T>
	bool Read(const Rml::Dictionary& Parameters, const char* Key, T& OutValue)
	{
		const Rml::Variant* Variant = Find(Parameters, Key);
		return Variant && Variant->GetInto(OutValue);
	}

	Rml::Vector2f ReadVector(const Rml::Dictionary& Parameters, const char* Key, const Rml::Vector2f Fallback)
	{
		Rml::Vector2f Value;
		return Read(Parameters, Key, Value) ? Value : Fallback;
	}

	float Wrap(const float Value, const float Span)
	{
		return std::fmod(std::fmod(Value, Span) + Span, Span);
	}
}

namespace Folio
{
	bool ParseGradient(const Rml::String& Name, const Rml::Dictionary& Parameters, FGradient& OutGradient)
	{
		if (Name == "linear-gradient")
		{
			OutGradient.Type = FGradient::EType::Linear;
			OutGradient.P0 = ReadVector(Parameters, "p0", Rml::Vector2f(0.0f, 0.0f));
			OutGradient.P1 = ReadVector(Parameters, "p1", Rml::Vector2f(1.0f, 0.0f));
			Read(Parameters, "length", OutGradient.Length);
		}
		else if (Name == "radial-gradient")
		{
			OutGradient.Type = FGradient::EType::Radial;
			OutGradient.Centre = ReadVector(Parameters, "center", Rml::Vector2f(0.0f, 0.0f));
			OutGradient.Radius = ReadVector(Parameters, "radius", Rml::Vector2f(1.0f, 1.0f));
		}
		else if (Name == "conic-gradient")
		{
			OutGradient.Type = FGradient::EType::Conic;
			OutGradient.Centre = ReadVector(Parameters, "center", Rml::Vector2f(0.0f, 0.0f));
			Read(Parameters, "angle", OutGradient.Angle);
		}
		else
		{
			return false;
		}

		Read(Parameters, "repeating", OutGradient.bRepeating);

		const Rml::Variant* Stops = Find(Parameters, "color_stop_list");
		if (!Stops)
		{
			return false;
		}

		Rml::ColorStopList StopList;
		if (!Stops->GetInto(StopList) || StopList.empty())
		{
			return false;
		}

		OutGradient.StopColours.reserve(StopList.size());
		OutGradient.StopPositions.reserve(StopList.size());
		for (const Rml::ColorStop& Stop : StopList)
		{
			OutGradient.StopColours.push_back(Stop.color);

			// Positions are resolved to the gradient's own space by the decorator before it
			// reaches here, so the number is already what the evaluator wants.
			OutGradient.StopPositions.push_back(Stop.position.number);
		}

		return OutGradient.IsValid();
	}

	namespace
	{
		Rml::ColourbPremultiplied SampleStops(const FGradient& Gradient, float T)
		{
			const size_t Count = Gradient.StopColours.size();
			if (Count == 1)
			{
				return Gradient.StopColours[0];
			}

			const float First = Gradient.StopPositions[0];
			const float Last = Gradient.StopPositions[Count - 1];
			const float Span = Last - First;

			if (Gradient.bRepeating && Span > SmallNumber)
			{
				T = First + Wrap(T - First, Span);
			}

			if (T <= First) { return Gradient.StopColours[0]; }
			if (T >= Last)  { return Gradient.StopColours[Count - 1]; }

			for (size_t Index = 1; Index < Count; ++Index)
			{
				const float Position = Gradient.StopPositions[Index];
				if (T > Position)
				{
					continue;
				}

				const float Previous = Gradient.StopPositions[Index - 1];
				const float Range = Position - Previous;
				const float Alpha = Range > SmallNumber ? (T - Previous) / Range : 0.0f;

				// Premultiplied colours interpolate linearly, which is the whole reason
				// RmlUi hands them over premultiplied.
				const Rml::ColourbPremultiplied& A = Gradient.StopColours[Index - 1];
				const Rml::ColourbPremultiplied& B = Gradient.StopColours[Index];
				const auto Mix = [Alpha](const Rml::byte From, const Rml::byte To)
				{
					return static_cast<Rml::byte>(std::lround(float(From) + (float(To) - float(From)) * Alpha));
				};
				return Rml::ColourbPremultiplied(Mix(A.red, B.red), Mix(A.green, B.green), Mix(A.blue, B.blue),
					Mix(A.alpha, B.alpha));
			}

			return Gradient.StopColours[Count - 1];
		}

		float EvaluateT(const FGradient& Gradient, const Rml::Vector2f Point)
		{
			switch (Gradient.Type)
			{
			case FGradient::EType::Linear:
			{
				const Rml::Vector2f Axis = Gradient.P1 - Gradient.P0;
				const float LengthSquared = Axis.SquaredMagnitude();
				if (LengthSquared <= SmallNumber)
				{
					return 0.0f;
				}
				return (Point - Gradient.P0).DotProduct(Axis) / LengthSquared;
			}

			case FGradient::EType::Radial:
			{
				const Rml::Vector2f Radius(std::max(Gradient.Radius.x, SmallNumber),
					std::max(Gradient.Radius.y, SmallNumber));
				const Rml::Vector2f Offset = (Point - Gradient.Centre) / Radius;
				return Offset.Magnitude();
			}

			case FGradient::EType::Conic:
			{
				const Rml::Vector2f Offset = Point - Gradient.Centre;

				// Zero is straight up and the sweep is clockwise, matching CSS rather than
				// atan2's mathematical convention.
				const float Angle = Wrap(std::atan2(Offset.x, -Offset.y) - Gradient.Angle, TwoPi);
				return Angle / TwoPi;
			}
			}

			return 0.0f;
		}
	}

	void RasterizeGradient(const FGradient& Gradient, const Rml::Vector2f BoxOrigin, const Rml::Vector2f BoxSize,
		const int TextureWidth, const int TextureHeight, const EGradientPixels Order, std::vector<unsigned char>& OutPixels)
	{
		FOLIO_TRACE_SCOPE("Folio::RasterizeGradient");

		OutPixels.resize(size_t(std::max(TextureWidth, 0)) * size_t(std::max(TextureHeight, 0)) * 4);

		const Rml::Vector2f Step(
			TextureWidth > 1 ? BoxSize.x / float(TextureWidth - 1) : 0.0f,
			TextureHeight > 1 ? BoxSize.y / float(TextureHeight - 1) : 0.0f);

		const int First = Order == EGradientPixels::Bgra ? 2 : 0;
		const int Third = Order == EGradientPixels::Bgra ? 0 : 2;

		for (int Y = 0; Y < TextureHeight; ++Y)
		{
			for (int X = 0; X < TextureWidth; ++X)
			{
				const Rml::Vector2f Point = BoxOrigin + Rml::Vector2f(float(X) * Step.x, float(Y) * Step.y);
				const Rml::ColourbPremultiplied Colour = SampleStops(Gradient, EvaluateT(Gradient, Point));

				const size_t Index = (size_t(Y) * size_t(TextureWidth) + size_t(X)) * 4;
				OutPixels[Index + First] = Colour.red;
				OutPixels[Index + 1] = Colour.green;
				OutPixels[Index + Third] = Colour.blue;
				OutPixels[Index + 3] = Colour.alpha;
			}
		}
	}
}
