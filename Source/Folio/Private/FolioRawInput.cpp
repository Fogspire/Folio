#include "FolioRawInput.h"

#include "FolioRmlUi.h"

#include "Input/Events.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>

namespace Folio
{
	namespace
	{
		TMap<const Rml::Element*, IRawInputElement*>& RawElements()
		{
			static TMap<const Rml::Element*, IRawInputElement*> Elements;
			return Elements;
		}

		TArray<FRawInputRouter*>& Routers()
		{
			static TArray<FRawInputRouter*> Live;
			return Live;
		}
	}

	void RegisterRawInputElement(Rml::Element* Element, IRawInputElement* Target)
	{
		if (Element && Target)
		{
			RawElements().Add(Element, Target);
		}
	}

	void UnregisterRawInputElement(Rml::Element* Element)
	{
		RawElements().Remove(Element);
		ForgetRawInputElement(Element);
	}

	IRawInputElement* FindRawInputElement(const Rml::Element* Element)
	{
		if (!Element || RawElements().IsEmpty())
		{
			return nullptr;
		}
		IRawInputElement* const* Found = RawElements().Find(Element);
		return Found ? *Found : nullptr;
	}

	void ForgetRawInputElement(const Rml::Element* Element)
	{
		for (FRawInputRouter* Router : Routers())
		{
			Router->Forget(Element);
		}
	}

	bool ToElementLocal(Rml::Element& Element, const FVector2f ContextPoint, FVector2f& OutLocal)
	{
		Rml::Vector2f Point(ContextPoint.X, ContextPoint.Y);
		if (!Element.Project(Point))
		{
			return false;
		}
		const Rml::Vector2f Origin = Element.GetAbsoluteOffset(Rml::BoxArea::Content);
		OutLocal = FVector2f(Point.x - Origin.x, Point.y - Origin.y);
		return true;
	}

	FRawInputRouter::FRawInputRouter()
	{
		Routers().Add(this);
	}

	FRawInputRouter::~FRawInputRouter()
	{
		Routers().RemoveSingleSwap(this);
	}

	IRawInputElement* FRawInputRouter::Resolve(Rml::Context& Context, Rml::Element*& OutElement) const
	{
		OutElement = Captured ? Captured : Context.GetHoverElement();
		IRawInputElement* Target = FindRawInputElement(OutElement);
		if (!Target)
		{
			OutElement = nullptr;
		}
		return Target;
	}

	bool FRawInputRouter::PointerMove(Rml::Context& Context, const FVector2f ContextPoint,
		const FModifierKeysState& Modifiers)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioRawInput::PointerMove);

		LastPoint = ContextPoint;

		Rml::Element* Element = nullptr;
		IRawInputElement* Target = Resolve(Context, Element);

		if (Hovered && Hovered != Element && !Captured)
		{
			if (IRawInputElement* Left = FindRawInputElement(Hovered))
			{
				Left->OnRawPointerLeave();
			}
		}
		Hovered = Element;

		FVector2f Local;
		if (!Target || !ToElementLocal(*Element, ContextPoint, Local))
		{
			return false;
		}
		Target->OnRawPointerMove(Local, Modifiers);
		return true;
	}

	bool FRawInputRouter::PointerButton(Rml::Context& Context, const FVector2f ContextPoint, const FKey Button,
		const bool bDown, const bool bDoubleClick, const FModifierKeysState& Modifiers)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FolioRawInput::PointerButton);

		LastPoint = ContextPoint;

		Rml::Element* Element = nullptr;
		IRawInputElement* Target = Resolve(Context, Element);
		if (!Target)
		{
			if (!bDown)
			{
				Captured = nullptr;
			}
			return false;
		}

		FVector2f Local;
		ToElementLocal(*Element, ContextPoint, Local);
		Target->OnRawPointerButton(Local, Button, bDown, bDoubleClick, Modifiers);

		Captured = bDown ? Element : nullptr;
		return true;
	}

	bool FRawInputRouter::PointerWheel(Rml::Context& Context, const FVector2f ContextPoint, const float Delta,
		const FModifierKeysState& Modifiers)
	{
		Rml::Element* Element = Context.GetHoverElement();
		IRawInputElement* Target = FindRawInputElement(Element);
		FVector2f Local;
		if (!Target || !ToElementLocal(*Element, ContextPoint, Local))
		{
			return false;
		}
		Target->OnRawPointerWheel(Local, Delta, Modifiers);
		return true;
	}

	void FRawInputRouter::PointerLeave()
	{
		if (Captured)
		{
			return;
		}
		if (IRawInputElement* Left = FindRawInputElement(Hovered))
		{
			Left->OnRawPointerLeave();
		}
		Hovered = nullptr;
	}

	bool FRawInputRouter::Key(Rml::Context& Context, const FKeyEvent& KeyEvent, const bool bDown)
	{
		IRawInputElement* Target = FindRawInputElement(Context.GetFocusElement());
		return Target && Target->OnRawKey(KeyEvent, bDown);
	}

	bool FRawInputRouter::Char(Rml::Context& Context, const FCharacterEvent& CharacterEvent)
	{
		IRawInputElement* Target = FindRawInputElement(Context.GetFocusElement());
		return Target && Target->OnRawChar(CharacterEvent);
	}

	bool FRawInputRouter::Analog(Rml::Context& Context, const FKey Key, const float Value)
	{
		IRawInputElement* Target = FindRawInputElement(Context.GetFocusElement());
		return Target && Target->OnRawAnalog(Key, Value);
	}

	TOptional<EMouseCursor::Type> FRawInputRouter::GetCursor(Rml::Context& Context) const
	{
		Rml::Element* Element = nullptr;
		if (const IRawInputElement* Target = Resolve(Context, Element))
		{
			return Target->GetRawCursor();
		}
		return {};
	}

	void FRawInputRouter::Forget(const Rml::Element* Element)
	{
		if (Hovered == Element)
		{
			Hovered = nullptr;
		}
		if (Captured == Element)
		{
			Captured = nullptr;
		}
	}
}
