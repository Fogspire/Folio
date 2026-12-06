#pragma once

#include "CoreMinimal.h"
#include "GenericPlatform/ICursor.h"
#include "InputCoreTypes.h"

namespace Rml
{
	class Context;
	class Element;
}

class FModifierKeysState;
struct FKeyEvent;
struct FCharacterEvent;

namespace Folio
{
	/**
	 * An element that takes the pointer and keyboard as Unreal reports them rather than as RmlUi keys.
	 *
	 * For content RmlUi does not draw itself, such as an embedded web page: it needs every key with its
	 * character and modifiers, and the pointer in its own pixels, and none of that survives the trip
	 * through RmlUi's key identifiers.
	 *
	 * The pointer goes to the element under it, so its own children (a menu drawn over it) still take
	 * clicks through RmlUi. Keys go to it only while it holds focus and says it wants them.
	 *
	 * Positions are in the element's content box, in context pixels, after any `transform` on it or
	 * its ancestors. Register with RegisterRawInputElement; every host checks the registry.
	 */
	class FOLIO_API IRawInputElement
	{
	public:
		virtual ~IRawInputElement() = default;

		virtual void OnRawPointerMove(FVector2f Local, const FModifierKeysState& Modifiers) = 0;
		virtual void OnRawPointerButton(FVector2f Local, FKey Button, bool bDown, bool bDoubleClick,
			const FModifierKeysState& Modifiers) = 0;
		/** Lines, positive up, as Slate reports them. */
		virtual void OnRawPointerWheel(FVector2f Local, float Delta, const FModifierKeysState& Modifiers) = 0;
		virtual void OnRawPointerLeave() = 0;

		/** Keys and characters, offered only while the element is focused. True when consumed. */
		virtual bool OnRawKey(const FKeyEvent& KeyEvent, bool bDown) = 0;
		virtual bool OnRawChar(const FCharacterEvent& CharacterEvent) = 0;
		/** Stick and trigger values while focused. True when consumed. */
		virtual bool OnRawAnalog(FKey Key, float Value) { return false; }

		virtual EMouseCursor::Type GetRawCursor() const { return EMouseCursor::Default; }
	};

	FOLIO_API void RegisterRawInputElement(Rml::Element* Element, IRawInputElement* Target);
	FOLIO_API void UnregisterRawInputElement(Rml::Element* Element);
	FOLIO_API IRawInputElement* FindRawInputElement(const Rml::Element* Element);

	/**
	 * Delivers a document's input to its raw-input elements. One per document host.
	 *
	 * Each host calls the pointer functions after giving RmlUi the same event, because RmlUi's hover
	 * is what says which element is under the pointer. A pressed raw element keeps the pointer until
	 * the release, so a drag that leaves it still ends inside it.
	 */
	class FOLIO_API FRawInputRouter
	{
	public:
		FRawInputRouter();
		~FRawInputRouter();
		FRawInputRouter(const FRawInputRouter&) = delete;
		FRawInputRouter& operator=(const FRawInputRouter&) = delete;

		/** True when a raw element took the move. */
		bool PointerMove(Rml::Context& Context, FVector2f ContextPoint, const FModifierKeysState& Modifiers);

		/** True when a raw element took the press or release. RmlUi has already seen it. */
		bool PointerButton(Rml::Context& Context, FVector2f ContextPoint, FKey Button, bool bDown, bool bDoubleClick,
			const FModifierKeysState& Modifiers);

		/** True when a raw element is under the pointer and took the wheel, so RmlUi must not scroll. */
		bool PointerWheel(Rml::Context& Context, FVector2f ContextPoint, float Delta, const FModifierKeysState& Modifiers);

		void PointerLeave();

		/** Offered to the focused element first. False to carry on with the document's own handling. */
		bool Key(Rml::Context& Context, const FKeyEvent& KeyEvent, bool bDown);
		bool Char(Rml::Context& Context, const FCharacterEvent& CharacterEvent);
		bool Analog(Rml::Context& Context, FKey Key, float Value);

		/** The cursor the element under the pointer asks for, if one is. */
		TOptional<EMouseCursor::Type> GetCursor(Rml::Context& Context) const;

		/** Whether the pointer is over a raw element or one holds it. */
		bool HasPointer() const { return Hovered != nullptr || Captured != nullptr; }

		/** Drops any reference to an element that is going away. */
		void Forget(const Rml::Element* Element);

	private:
		IRawInputElement* Resolve(Rml::Context& Context, Rml::Element*& OutElement) const;

		Rml::Element* Hovered = nullptr;
		Rml::Element* Captured = nullptr;
		FVector2f LastPoint = FVector2f::ZeroVector;
	};

	/** Every router, so an element going away can be forgotten by all of them. */
	FOLIO_API void ForgetRawInputElement(const Rml::Element* Element);

	/**
	 * A point in context pixels as a position in an element's content box, honouring transforms.
	 * False when the element's plane cannot be projected onto, such as one turned edge-on.
	 */
	FOLIO_API bool ToElementLocal(Rml::Element& Element, FVector2f ContextPoint, FVector2f& OutLocal);
}
