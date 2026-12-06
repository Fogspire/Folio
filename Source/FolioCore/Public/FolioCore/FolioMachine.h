#pragma once

#include "FolioCore/FolioTrace.h"

#include <RmlUi/Core/ComputedValues.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/ElementText.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/EventListener.h>
#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/ID.h>
#include <RmlUi/Core/Log.h>
#include <RmlUi/Core/ObserverPtr.h>
#include <RmlUi/Core/SystemInterface.h>
#include <RmlUi/Core/Types.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

/**
 * UI state machines: states, inputs and transitions read from a text file, run against an element.
 *
 * A machine never animates anything itself. Entering a state writes `folio-state="<name>"` and the
 * state's classes onto the element it is attached to, and the stylesheet does the rest with
 * `transition` and `@keyframes`, so motion stays in RCSS where it is quick to write and to change.
 *
 * Header-only for the reason FolioBehaviours.h gives: selectors, properties and the file interface
 * resolve through RmlUi's globals, which only the module that ran `Rml::Initialise` has.
 */
namespace Folio::Machine
{
	enum class EInputType
	{
		Bool,
		Number,
		Trigger,
		Enum,
	};

	inline const char* InputTypeName(const EInputType Type)
	{
		switch (Type)
		{
		case EInputType::Bool: return "bool";
		case EInputType::Number: return "number";
		case EInputType::Trigger: return "trigger";
		default: return "enum";
		}
	}

	/** A value in a condition: a number (a bool is 0 or 1) or a word (an enum's value). */
	struct FValue
	{
		bool bText = false;
		double Number = 0.0;
		std::string Text;

		static FValue Of(const double InNumber) { FValue Out; Out.Number = InNumber; return Out; }
		static FValue Word(std::string InText) { FValue Out; Out.bText = true; Out.Text = std::move(InText); return Out; }

		bool Truthy() const { return bText ? !Text.empty() : Number != 0.0; }

		std::string ToString() const
		{
			if (bText)
			{
				return Text;
			}
			char Buffer[32];
			std::snprintf(Buffer, sizeof(Buffer), "%g", Number);
			return Buffer;
		}
	};

	/** A parsed condition. Leaves are inputs, numbers and words; the rest combine them. */
	struct FExpr
	{
		enum class EKind
		{
			Number,
			Word,
			Name,
			Not,
			And,
			Or,
			Compare,
		};

		EKind Kind = EKind::Number;
		double Number = 0.0;
		std::string Text;
		std::string Op;
		std::unique_ptr<FExpr> Left;
		std::unique_ptr<FExpr> Right;
	};

	struct FInput
	{
		std::string Name;
		EInputType Type = EInputType::Bool;
		FValue Default;
		std::vector<std::string> Options;
		int Line = 0;
	};

	struct FTransition
	{
		enum class EKind
		{
			/** `on <trigger> -> state` */
			Trigger,
			/** `on end [selector] -> state`: once the element's animations and transitions have run. */
			End,
			/** `after 2s -> state` */
			After,
			/** `when <condition> -> state` */
			When,
		};

		EKind Kind = EKind::Trigger;
		std::string Trigger;
		std::string Selector;
		double Delay = 0.0;
		std::string Target;
		std::string ConditionText;
		std::shared_ptr<FExpr> Condition;
		int Line = 0;
	};

	/** Classes for the elements under the host that a selector matches. */
	struct FClassSet
	{
		std::string Selector;
		std::vector<std::string> Classes;
	};

	struct FState
	{
		std::string Name;
		std::vector<std::string> Classes;
		std::vector<FClassSet> Descendants;
		std::string Announce;
		bool bAssertive = false;
		std::vector<FTransition> Transitions;
		int Line = 0;
	};

	struct FProblem
	{
		int Line = 0;
		std::string Message;
	};

	struct FDefinition
	{
		std::string Initial;
		std::vector<FInput> Inputs;
		std::vector<FState> States;
		/** `state * { }`: transitions any state takes once its own have been tried. */
		FState Any;
		std::vector<FProblem> Problems;

		const FInput* FindInput(const std::string& Name) const
		{
			for (const FInput& Input : Inputs)
			{
				if (Input.Name == Name)
				{
					return &Input;
				}
			}
			return nullptr;
		}

		const FState* FindState(const std::string& Name) const
		{
			for (const FState& State : States)
			{
				if (State.Name == Name)
				{
					return &State;
				}
			}
			return nullptr;
		}
	};

	namespace Detail
	{
		inline std::string Trim(const std::string& Text)
		{
			const size_t Begin = Text.find_first_not_of(" \t\r\n");
			if (Begin == std::string::npos)
			{
				return {};
			}
			const size_t End = Text.find_last_not_of(" \t\r\n");
			return Text.substr(Begin, End - Begin + 1);
		}

		inline bool IsNameChar(const char C)
		{
			return std::isalnum((unsigned char)C) || C == '_' || C == '-';
		}

		inline bool IsName(const std::string& Text)
		{
			if (Text.empty() || !(std::isalpha((unsigned char)Text[0]) || Text[0] == '_'))
			{
				return false;
			}
			return std::all_of(Text.begin(), Text.end(), IsNameChar);
		}

		inline std::vector<std::string> Words(const std::string& Text)
		{
			std::vector<std::string> Out;
			size_t At = 0;
			while (At < Text.size())
			{
				while (At < Text.size() && std::isspace((unsigned char)Text[At]))
				{
					++At;
				}
				const size_t Begin = At;
				while (At < Text.size() && !std::isspace((unsigned char)Text[At]))
				{
					++At;
				}
				if (At > Begin)
				{
					Out.push_back(Text.substr(Begin, At - Begin));
				}
			}
			return Out;
		}

		/** Seconds from `0.4s` or `400ms`, or a negative number when it is neither. */
		inline double ParseSeconds(const std::string& Text)
		{
			char* End = nullptr;
			const double Value = std::strtod(Text.c_str(), &End);
			if (End == Text.c_str())
			{
				return -1.0;
			}
			const std::string Unit = End;
			if (Unit == "s")
			{
				return Value;
			}
			if (Unit == "ms")
			{
				return Value / 1000.0;
			}
			return -1.0;
		}

		/** One `head;` or `head { body }` from a file or a state's body, with its line. */
		struct FItem
		{
			std::string Head;
			std::string Body;
			bool bBlock = false;
			int Line = 0;
			int BodyLine = 0;
		};

		inline int CountLines(const std::string& Text, const size_t From, const size_t To)
		{
			return (int)std::count(Text.begin() + (std::ptrdiff_t)From, Text.begin() + (std::ptrdiff_t)To, '\n');
		}

		/** Splits on `;` and `{ }`, stepping over comments and strings so neither can end a statement. */
		inline std::vector<FItem> SplitItems(const std::string& Text, const int FirstLine, std::vector<FProblem>& Problems)
		{
			std::vector<FItem> Items;
			std::string Head;
			int HeadLine = 0;
			int Line = FirstLine;
			size_t At = 0;

			const auto Flush = [&]() {
				if (!Trim(Head).empty())
				{
					Items.push_back({Trim(Head), {}, false, HeadLine, 0});
				}
				Head.clear();
				HeadLine = 0;
			};

			while (At < Text.size())
			{
				const char C = Text[At];
				if (C == '/' && At + 1 < Text.size() && Text[At + 1] == '*')
				{
					const size_t End = Text.find("*/", At + 2);
					const size_t Stop = End == std::string::npos ? Text.size() : End + 2;
					Line += CountLines(Text, At, Stop);
					Head += ' ';
					At = Stop;
					continue;
				}
				if (C == '"' || C == '\'')
				{
					size_t End = At + 1;
					while (End < Text.size() && Text[End] != C && Text[End] != '\n')
					{
						End += Text[End] == '\\' ? 2 : 1;
					}
					End = std::min(End + 1, Text.size());
					if (HeadLine == 0)
					{
						HeadLine = Line;
					}
					Head.append(Text, At, End - At);
					At = End;
					continue;
				}
				if (C == ';')
				{
					Flush();
					++At;
					continue;
				}
				if (C == '{')
				{
					size_t End = At + 1;
					int Depth = 1;
					while (End < Text.size() && Depth > 0)
					{
						if (Text[End] == '/' && End + 1 < Text.size() && Text[End + 1] == '*')
						{
							const size_t Close = Text.find("*/", End + 2);
							End = Close == std::string::npos ? Text.size() : Close + 2;
							continue;
						}
						if (Text[End] == '{')
						{
							++Depth;
						}
						else if (Text[End] == '}')
						{
							--Depth;
						}
						++End;
					}
					if (Depth > 0)
					{
						Problems.push_back({HeadLine ? HeadLine : Line, "a block is opened with { and never closed"});
					}
					FItem Item;
					Item.Head = Trim(Head);
					Item.bBlock = true;
					Item.Line = HeadLine ? HeadLine : Line;
					Item.BodyLine = Line;
					Item.Body = Text.substr(At + 1, (Depth > 0 ? End : End - 1) - (At + 1));
					Items.push_back(std::move(Item));
					Line += CountLines(Text, At, End);
					Head.clear();
					HeadLine = 0;
					At = End;
					continue;
				}
				if (C == '}')
				{
					Problems.push_back({Line, "a } closes nothing"});
					++At;
					continue;
				}
				if (C == '\n')
				{
					++Line;
				}
				else if (!std::isspace((unsigned char)C) && HeadLine == 0)
				{
					HeadLine = Line;
				}
				Head += C;
				++At;
			}
			Flush();
			return Items;
		}

		/** Tokens of a condition: names, numbers, quoted words and operators. */
		class FConditionParser
		{
		public:
			explicit FConditionParser(const std::string& InText) : Text(InText) { Tokenise(); }

			std::unique_ptr<FExpr> Parse(std::string& Error)
			{
				std::unique_ptr<FExpr> Out = ParseOr();
				if (!Out && Error.empty())
				{
					Error = Failure.empty() ? "the condition is empty" : Failure;
				}
				else if (Index < Tokens.size())
				{
					Error = "unexpected '" + Tokens[Index].Text + "' in the condition";
					Out.reset();
				}
				return Out;
			}

		private:
			struct FToken
			{
				enum class EKind { Name, Number, Word, Op };
				EKind Kind;
				std::string Text;
				double Number = 0.0;
			};

			void Tokenise()
			{
				size_t At = 0;
				while (At < Text.size())
				{
					const char C = Text[At];
					if (std::isspace((unsigned char)C))
					{
						++At;
						continue;
					}
					if (std::isdigit((unsigned char)C) || (C == '.' && At + 1 < Text.size() && std::isdigit((unsigned char)Text[At + 1]))
						|| (C == '-' && At + 1 < Text.size() && std::isdigit((unsigned char)Text[At + 1])))
					{
						char* End = nullptr;
						const double Value = std::strtod(Text.c_str() + At, &End);
						const size_t Length = (size_t)(End - (Text.c_str() + At));
						Tokens.push_back({FToken::EKind::Number, Text.substr(At, Length), Value});
						At += Length;
						continue;
					}
					if (std::isalpha((unsigned char)C) || C == '_')
					{
						size_t End = At;
						while (End < Text.size() && IsNameChar(Text[End]))
						{
							++End;
						}
						const std::string Name = Text.substr(At, End - At);
						if (Name == "and")
						{
							Tokens.push_back({FToken::EKind::Op, "&&"});
						}
						else if (Name == "or")
						{
							Tokens.push_back({FToken::EKind::Op, "||"});
						}
						else if (Name == "not")
						{
							Tokens.push_back({FToken::EKind::Op, "!"});
						}
						else
						{
							Tokens.push_back({FToken::EKind::Name, Name});
						}
						At = End;
						continue;
					}
					if (C == '"' || C == '\'')
					{
						size_t End = At + 1;
						while (End < Text.size() && Text[End] != C)
						{
							++End;
						}
						Tokens.push_back({FToken::EKind::Word, Text.substr(At + 1, End - At - 1)});
						At = std::min(End + 1, Text.size());
						continue;
					}
					static const char* const Operators[] = {"&&", "||", "==", "!=", "<=", ">=", "<", ">", "!", "(", ")", "="};
					bool bMatched = false;
					for (const char* Op : Operators)
					{
						const size_t Length = std::char_traits<char>::length(Op);
						if (Text.compare(At, Length, Op) == 0)
						{
							Tokens.push_back({FToken::EKind::Op, std::string(Op) == "=" ? "==" : Op});
							At += Length;
							bMatched = true;
							break;
						}
					}
					if (!bMatched)
					{
						Failure = std::string("'") + C + "' is not part of a condition";
						Tokens.clear();
						return;
					}
				}
			}

			bool Peek(const char* Op) const
			{
				return Index < Tokens.size() && Tokens[Index].Kind == FToken::EKind::Op && Tokens[Index].Text == Op;
			}

			static std::unique_ptr<FExpr> Binary(FExpr::EKind Kind, std::unique_ptr<FExpr> Left, std::unique_ptr<FExpr> Right, std::string Op = {})
			{
				auto Out = std::make_unique<FExpr>();
				Out->Kind = Kind;
				Out->Op = std::move(Op);
				Out->Left = std::move(Left);
				Out->Right = std::move(Right);
				return Out;
			}

			std::unique_ptr<FExpr> ParseOr()
			{
				std::unique_ptr<FExpr> Left = ParseAnd();
				while (Left && Peek("||"))
				{
					++Index;
					std::unique_ptr<FExpr> Right = ParseAnd();
					if (!Right)
					{
						return nullptr;
					}
					Left = Binary(FExpr::EKind::Or, std::move(Left), std::move(Right));
				}
				return Left;
			}

			std::unique_ptr<FExpr> ParseAnd()
			{
				std::unique_ptr<FExpr> Left = ParseNot();
				while (Left && Peek("&&"))
				{
					++Index;
					std::unique_ptr<FExpr> Right = ParseNot();
					if (!Right)
					{
						return nullptr;
					}
					Left = Binary(FExpr::EKind::And, std::move(Left), std::move(Right));
				}
				return Left;
			}

			std::unique_ptr<FExpr> ParseNot()
			{
				if (Peek("!"))
				{
					++Index;
					std::unique_ptr<FExpr> Inner = ParseNot();
					return Inner ? Binary(FExpr::EKind::Not, std::move(Inner), nullptr) : nullptr;
				}
				return ParseCompare();
			}

			std::unique_ptr<FExpr> ParseCompare()
			{
				std::unique_ptr<FExpr> Left = ParseAtom();
				if (!Left)
				{
					return nullptr;
				}
				for (const char* Op : {"==", "!=", "<=", ">=", "<", ">"})
				{
					if (Peek(Op))
					{
						++Index;
						std::unique_ptr<FExpr> Right = ParseAtom();
						return Right ? Binary(FExpr::EKind::Compare, std::move(Left), std::move(Right), Op) : nullptr;
					}
				}
				return Left;
			}

			std::unique_ptr<FExpr> ParseAtom()
			{
				if (Index >= Tokens.size())
				{
					return nullptr;
				}
				const FToken& Token = Tokens[Index];
				if (Token.Kind == FToken::EKind::Op)
				{
					if (Token.Text != "(")
					{
						return nullptr;
					}
					++Index;
					std::unique_ptr<FExpr> Inner = ParseOr();
					if (!Inner || !Peek(")"))
					{
						Failure = "a ( is never closed";
						return nullptr;
					}
					++Index;
					return Inner;
				}
				++Index;
				auto Out = std::make_unique<FExpr>();
				switch (Token.Kind)
				{
				case FToken::EKind::Number:
					Out->Kind = FExpr::EKind::Number;
					Out->Number = Token.Number;
					break;
				case FToken::EKind::Word:
					Out->Kind = FExpr::EKind::Word;
					Out->Text = Token.Text;
					break;
				default:
					Out->Kind = FExpr::EKind::Name;
					Out->Text = Token.Text;
					break;
				}
				return Out;
			}

			const std::string& Text;
			std::vector<FToken> Tokens;
			size_t Index = 0;
			std::string Failure;
		};

		inline void CollectNames(const FExpr* Expr, std::vector<std::string>& Out)
		{
			if (!Expr)
			{
				return;
			}
			if (Expr->Kind == FExpr::EKind::Name)
			{
				Out.push_back(Expr->Text);
			}
			CollectNames(Expr->Left.get(), Out);
			CollectNames(Expr->Right.get(), Out);
		}

		/** `-> target [if condition]`, the half every transition shares. */
		inline bool ParseArrowTail(const std::string& Tail, FTransition& Out, std::string& Error)
		{
			std::string Rest = Trim(Tail);
			const size_t Space = Rest.find_first_of(" \t\r\n");
			Out.Target = Rest.substr(0, Space);
			Rest = Space == std::string::npos ? std::string() : Trim(Rest.substr(Space));
			if (!IsName(Out.Target))
			{
				Error = "a transition needs a state to go to after ->";
				return false;
			}
			if (Rest.empty())
			{
				return true;
			}
			if (Rest.rfind("if", 0) != 0 || (Rest.size() > 2 && !std::isspace((unsigned char)Rest[2])))
			{
				Error = "expected 'if <condition>' after the state, found '" + Rest + "'";
				return false;
			}
			Out.ConditionText = Trim(Rest.substr(2));
			FConditionParser Parser(Out.ConditionText);
			std::unique_ptr<FExpr> Condition = Parser.Parse(Error);
			if (!Condition)
			{
				return false;
			}
			Out.Condition = std::shared_ptr<FExpr>(std::move(Condition));
			return true;
		}

		inline bool ParseTransition(const std::string& Head, FTransition& Out, std::string& Error)
		{
			const size_t Arrow = Head.find("->");
			if (Arrow == std::string::npos)
			{
				Error = "'" + Head + "' is not a transition: write 'on <trigger> -> <state>'";
				return false;
			}
			const std::string Left = Trim(Head.substr(0, Arrow));
			const std::string Right = Head.substr(Arrow + 2);

			if (Left.rfind("when", 0) == 0)
			{
				Out.Kind = FTransition::EKind::When;
				Out.ConditionText = Trim(Left.substr(4));
				FConditionParser Parser(Out.ConditionText);
				std::unique_ptr<FExpr> Condition = Parser.Parse(Error);
				if (!Condition)
				{
					return false;
				}
				Out.Condition = std::shared_ptr<FExpr>(std::move(Condition));
				std::string TailError;
				const std::string Tail = Trim(Right);
				Out.Target = Tail;
				if (!IsName(Tail))
				{
					Error = "a 'when' transition takes its condition before the arrow: 'when <condition> -> <state>'";
					return false;
				}
				return true;
			}

			const std::vector<std::string> Parts = Words(Left);
			if (Parts.size() >= 2 && Parts[0] == "after")
			{
				Out.Kind = FTransition::EKind::After;
				Out.Delay = ParseSeconds(Parts[1]);
				if (Out.Delay < 0.0 || Parts.size() > 2)
				{
					Error = "'after' takes a time in seconds, such as 'after 1.5s'";
					return false;
				}
			}
			else if (Parts.size() >= 2 && Parts[0] == "on" && Parts[1] == "end")
			{
				Out.Kind = FTransition::EKind::End;
				const size_t At = Left.find("end");
				Out.Selector = Trim(Left.substr(At + 3));
			}
			else if (Parts.size() == 2 && Parts[0] == "on" && IsName(Parts[1]))
			{
				Out.Kind = FTransition::EKind::Trigger;
				Out.Trigger = Parts[1];
			}
			else
			{
				Error = "'" + Left + "' is not a transition: start it with 'on <trigger>', 'on end', 'after <time>' or 'when <condition>'";
				return false;
			}
			return ParseArrowTail(Right, Out, Error);
		}

		/** `input name: type [default]` */
		inline bool ParseInput(const std::string& Head, FInput& Out, std::string& Error)
		{
			const size_t Colon = Head.find(':');
			if (Colon == std::string::npos)
			{
				Error = "an input needs a type: 'input <name>: bool'";
				return false;
			}
			Out.Name = Trim(Head.substr(5, Colon - 5));
			if (!IsName(Out.Name))
			{
				Error = "'" + Out.Name + "' is not a name an input can have";
				return false;
			}
			std::string Rest = Trim(Head.substr(Colon + 1));

			if (Rest.rfind("enum", 0) == 0)
			{
				Out.Type = EInputType::Enum;
				const size_t Open = Rest.find('(');
				const size_t Close = Rest.find(')');
				if (Open == std::string::npos || Close == std::string::npos || Close < Open)
				{
					Error = "an enum lists its values in brackets: 'enum(calm, angry)'";
					return false;
				}
				std::string List = Rest.substr(Open + 1, Close - Open - 1);
				std::replace(List.begin(), List.end(), ',', ' ');
				Out.Options = Words(List);
				if (Out.Options.empty())
				{
					Error = "an enum needs at least one value";
					return false;
				}
				const std::string Default = Trim(Rest.substr(Close + 1));
				if (!Default.empty() && std::find(Out.Options.begin(), Out.Options.end(), Default) == Out.Options.end())
				{
					Error = "'" + Default + "' is not one of the enum's values";
					return false;
				}
				Out.Default = FValue::Word(Default.empty() ? Out.Options.front() : Default);
				return true;
			}

			const std::vector<std::string> Parts = Words(Rest);
			if (Parts.empty())
			{
				Error = "an input needs a type: bool, number, trigger or enum(...)";
				return false;
			}
			if (Parts[0] == "bool")
			{
				Out.Type = EInputType::Bool;
				if (Parts.size() > 1 && Parts[1] != "true" && Parts[1] != "false")
				{
					Error = "a bool starts as true or false";
					return false;
				}
				Out.Default = FValue::Of(Parts.size() > 1 && Parts[1] == "true" ? 1.0 : 0.0);
			}
			else if (Parts[0] == "number")
			{
				Out.Type = EInputType::Number;
				if (Parts.size() > 1)
				{
					char* End = nullptr;
					Out.Default = FValue::Of(std::strtod(Parts[1].c_str(), &End));
					if (*End != '\0')
					{
						Error = "'" + Parts[1] + "' is not a number";
						return false;
					}
				}
			}
			else if (Parts[0] == "trigger")
			{
				Out.Type = EInputType::Trigger;
			}
			else
			{
				Error = "'" + Parts[0] + "' is not an input type: use bool, number, trigger or enum(...)";
				return false;
			}
			if (Parts.size() > 2 || (Out.Type == EInputType::Trigger && Parts.size() > 1))
			{
				Error = "unexpected '" + Parts.back() + "' after the input's type";
				return false;
			}
			return true;
		}

		/** Unquotes a string written in a machine, or returns it as it is when it is not quoted. */
		inline std::string Unquote(const std::string& Text, size_t& End)
		{
			if (Text.empty() || (Text[0] != '"' && Text[0] != '\''))
			{
				End = Text.size();
				return Text;
			}
			std::string Out;
			size_t At = 1;
			while (At < Text.size() && Text[At] != Text[0])
			{
				if (Text[At] == '\\' && At + 1 < Text.size())
				{
					++At;
				}
				Out += Text[At++];
			}
			End = std::min(At + 1, Text.size());
			return Out;
		}

		inline void ParseState(FState& State, const std::string& Body, const int BodyLine, std::vector<FProblem>& Problems)
		{
			for (const FItem& Item : SplitItems(Body, BodyLine, Problems))
			{
				if (Item.bBlock)
				{
					Problems.push_back({Item.Line, "a state cannot hold another block"});
					continue;
				}
				const std::string& Head = Item.Head;
				const std::string First = Words(Head).front();

				if (First == "on" || First == "after" || First == "when")
				{
					FTransition Transition;
					Transition.Line = Item.Line;
					std::string Error;
					if (ParseTransition(Head, Transition, Error))
					{
						State.Transitions.push_back(std::move(Transition));
					}
					else
					{
						Problems.push_back({Item.Line, Error});
					}
					continue;
				}

				const size_t Colon = Head.rfind(':');
				if (Colon == std::string::npos)
				{
					Problems.push_back({Item.Line, "'" + Head + "' is not something a state can hold"});
					continue;
				}
				const std::string Name = Trim(Head.substr(0, Colon));
				const std::string Value = Trim(Head.substr(Colon + 1));

				if (Name == "class")
				{
					const std::vector<std::string> Classes = Words(Value);
					State.Classes.insert(State.Classes.end(), Classes.begin(), Classes.end());
				}
				else if (Name.rfind("class", 0) == 0 && std::isspace((unsigned char)Name[5]))
				{
					State.Descendants.push_back({Trim(Name.substr(5)), Words(Value)});
				}
				else if (Name == "announce")
				{
					size_t End = 0;
					State.Announce = Unquote(Value, End);
					const std::string After = Trim(Value.substr(End));
					State.bAssertive = After == "assertive";
					if (!After.empty() && !State.bAssertive)
					{
						Problems.push_back({Item.Line, "announce takes a quoted line and optionally 'assertive'"});
					}
				}
				else if (Name == "at")
				{
					// Where Studio draws the state. Nothing at run time reads it.
				}
				else
				{
					Problems.push_back({Item.Line, "'" + Name + "' is not something a state can hold: use class, announce or a transition"});
				}
			}
		}

		/** Warns about what parses but cannot work: a state that is not there, a trigger never declared. */
		inline void Validate(FDefinition& Definition)
		{
			std::vector<FProblem>& Problems = Definition.Problems;
			if (Definition.States.empty())
			{
				Problems.push_back({1, "the machine has no states"});
				return;
			}
			if (Definition.Initial.empty())
			{
				Definition.Initial = Definition.States.front().Name;
			}
			else if (!Definition.FindState(Definition.Initial))
			{
				Problems.push_back({1, "initial state '" + Definition.Initial + "' does not exist; starting in '" + Definition.States.front().Name + "'"});
				Definition.Initial = Definition.States.front().Name;
			}

			std::set<std::string> Known = {"true", "false"};
			for (const FInput& Input : Definition.Inputs)
			{
				Known.insert(Input.Name);
				Known.insert(Input.Options.begin(), Input.Options.end());
			}

			const auto Check = [&](const FState& State) {
				for (const FTransition& Transition : State.Transitions)
				{
					if (!Definition.FindState(Transition.Target))
					{
						Problems.push_back({Transition.Line, "there is no state '" + Transition.Target + "' to go to"});
					}
					if (Transition.Kind == FTransition::EKind::Trigger)
					{
						const FInput* Input = Definition.FindInput(Transition.Trigger);
						if (!Input)
						{
							Problems.push_back({Transition.Line, "'" + Transition.Trigger + "' is not a declared input: add 'input " + Transition.Trigger + ": trigger;'"});
						}
						else if (Input->Type != EInputType::Trigger)
						{
							Problems.push_back({Transition.Line, "'" + Transition.Trigger + "' is a " + InputTypeName(Input->Type) + ", and only a trigger can be waited for with 'on'; use 'when'"});
						}
					}
					std::vector<std::string> Names;
					CollectNames(Transition.Condition.get(), Names);
					for (const std::string& Name : Names)
					{
						if (!Known.count(Name))
						{
							Problems.push_back({Transition.Line, "'" + Name + "' is neither an input nor a value of one"});
						}
					}
				}
			};
			for (const FState& State : Definition.States)
			{
				Check(State);
			}
			Check(Definition.Any);
		}
	}

	/** Reads a machine. Problems are collected rather than fatal: whatever parsed still runs. */
	inline FDefinition Parse(const std::string& Text, const int FirstLine = 1)
	{
		FDefinition Out;
		Out.Any.Name = "*";

		for (const Detail::FItem& Item : Detail::SplitItems(Text, FirstLine, Out.Problems))
		{
			const std::vector<std::string> Head = Detail::Words(Item.Head);
			if (Item.bBlock)
			{
				if (Head.size() != 2 || Head[0] != "state" || (!Detail::IsName(Head[1]) && Head[1] != "*"))
				{
					Out.Problems.push_back({Item.Line, "a block must be 'state <name> { ... }'"});
					continue;
				}
				if (Head[1] == "*")
				{
					Detail::ParseState(Out.Any, Item.Body, Item.BodyLine, Out.Problems);
					continue;
				}
				if (Out.FindState(Head[1]))
				{
					Out.Problems.push_back({Item.Line, "state '" + Head[1] + "' is declared twice"});
					continue;
				}
				FState State;
				State.Name = Head[1];
				State.Line = Item.Line;
				Detail::ParseState(State, Item.Body, Item.BodyLine, Out.Problems);
				Out.States.push_back(std::move(State));
				continue;
			}

			if (Head[0] == "input")
			{
				FInput Input;
				Input.Line = Item.Line;
				std::string Error;
				if (Detail::ParseInput(Item.Head, Input, Error))
				{
					if (Out.FindInput(Input.Name))
					{
						Out.Problems.push_back({Item.Line, "input '" + Input.Name + "' is declared twice"});
					}
					else
					{
						Out.Inputs.push_back(std::move(Input));
					}
				}
				else
				{
					Out.Problems.push_back({Item.Line, Error});
				}
			}
			else if (Item.Head.rfind("initial", 0) == 0 && Item.Head.find(':') != std::string::npos)
			{
				Out.Initial = Detail::Trim(Item.Head.substr(Item.Head.find(':') + 1));
			}
			else
			{
				Out.Problems.push_back({Item.Line, "'" + Item.Head + "' is not part of a machine: expected initial, input or state"});
			}
		}

		Detail::Validate(Out);
		return Out;
	}

	/** The value an input takes from text, as an attribute or a host's API hands it over. */
	inline bool ParseInputValue(const FInput& Input, const std::string& RawText, FValue& Out)
	{
		const std::string Text = Detail::Trim(RawText);
		switch (Input.Type)
		{
		case EInputType::Bool:
			// A bound bool reaches an attribute as 1 or 0, a written one as true or false.
			Out = FValue::Of(Text == "true" || Text == "1" || (Text != "false" && Text != "0" && !Text.empty() && std::strtod(Text.c_str(), nullptr) != 0.0) ? 1.0 : 0.0);
			return true;
		case EInputType::Number:
		{
			char* End = nullptr;
			const double Value = std::strtod(Text.c_str(), &End);
			if (End == Text.c_str())
			{
				return false;
			}
			Out = FValue::Of(Value);
			return true;
		}
		case EInputType::Enum:
			if (std::find(Input.Options.begin(), Input.Options.end(), Text) == Input.Options.end())
			{
				return false;
			}
			Out = FValue::Word(Text);
			return true;
		default:
			return false;
		}
	}

	inline FValue Evaluate(const FExpr* Expr, const std::map<std::string, FValue>& Values)
	{
		if (!Expr)
		{
			return FValue::Of(1.0);
		}
		switch (Expr->Kind)
		{
		case FExpr::EKind::Number: return FValue::Of(Expr->Number);
		case FExpr::EKind::Word: return FValue::Word(Expr->Text);
		case FExpr::EKind::Name:
		{
			if (Expr->Text == "true" || Expr->Text == "false")
			{
				return FValue::Of(Expr->Text == "true" ? 1.0 : 0.0);
			}
			const auto Found = Values.find(Expr->Text);
			// A name that is not an input is one of an enum's values, compared as a word.
			return Found != Values.end() ? Found->second : FValue::Word(Expr->Text);
		}
		case FExpr::EKind::Not: return FValue::Of(Evaluate(Expr->Left.get(), Values).Truthy() ? 0.0 : 1.0);
		case FExpr::EKind::And: return FValue::Of(Evaluate(Expr->Left.get(), Values).Truthy() && Evaluate(Expr->Right.get(), Values).Truthy() ? 1.0 : 0.0);
		case FExpr::EKind::Or: return FValue::Of(Evaluate(Expr->Left.get(), Values).Truthy() || Evaluate(Expr->Right.get(), Values).Truthy() ? 1.0 : 0.0);
		case FExpr::EKind::Compare:
		{
			const FValue Left = Evaluate(Expr->Left.get(), Values);
			const FValue Right = Evaluate(Expr->Right.get(), Values);
			if (Left.bText || Right.bText)
			{
				const bool bEqual = Left.ToString() == Right.ToString();
				return FValue::Of((Expr->Op == "==" ? bEqual : Expr->Op == "!=" ? !bEqual : false) ? 1.0 : 0.0);
			}
			const double A = Left.Number;
			const double B = Right.Number;
			bool bResult = false;
			if (Expr->Op == "==") bResult = A == B;
			else if (Expr->Op == "!=") bResult = A != B;
			else if (Expr->Op == "<") bResult = A < B;
			else if (Expr->Op == "<=") bResult = A <= B;
			else if (Expr->Op == ">") bResult = A > B;
			else if (Expr->Op == ">=") bResult = A >= B;
			return FValue::Of(bResult ? 1.0 : 0.0);
		}
		}
		return FValue::Of(0.0);
	}

	/** What a machine is doing, for a tool or a host's API to show. */
	struct FReport
	{
		std::string Key;
		std::string Source;
		std::string State;
		/** Every class the machine has put on the host and its descendants right now. */
		std::vector<std::string> Classes;
		std::vector<std::pair<const FInput*, FValue>> Inputs;
		std::shared_ptr<const FDefinition> Definition;
		Rml::Element* Element = nullptr;
	};
}

/**
 * Every machine in one document: finds them, runs them, and lets markup and code poke them.
 *
 * Markup attaches one with `folio-machine="machines/door.fsm"` (a file next to the document, joined
 * the way a `<link href>` is), `folio-machine="door"` (a `<machine name="door">` in the document), or
 * an empty `folio-machine` around a `<machine>` child. Inputs come from `folio-input-<name>`
 * attributes, so `data-attr-folio-input-open="bOpen"` binds one to a model. `folio-fire="open"` fires
 * a trigger on click, and `folio-set="locked=true"` sets an input.
 *
 * Tick runs after each context update. A machine with nothing pending asks for no update, so a
 * settled screen idles; one waiting out an `after` or `on end` asks for an update at that moment.
 */
class FFolioMachines final : public Rml::EventListener
{
public:
	~FFolioMachines() { Detach(); }

	/** Finds the machines in a document and puts each in its initial state. Safe to repeat. */
	void Attach(Rml::ElementDocument* InDocument)
	{
		if (Document.get() == InDocument && InDocument)
		{
			return;
		}
		Detach();
		if (!InDocument)
		{
			return;
		}
		Document = InDocument->GetObserverPtr();
		if (RememberedSource != InDocument->GetSourceURL())
		{
			Remembered.clear();
		}
		for (const Rml::EventId Id : Events())
		{
			// Capture, so an element's own handler stopping propagation cannot hide a folio-fire.
			Document->AddEventListener(Id, this, true);
		}
		Scan();
	}

	/**
	 * Stops listening and drops every machine. Each machine's state and inputs are kept by key, so a
	 * document rebuilt from changed markup carries on where it was rather than starting over.
	 */
	void Detach()
	{
		for (const std::unique_ptr<FInstance>& Instance : Instances)
		{
			Remembered[Instance->Key] = {Instance->State, Instance->Values};
		}
		if (Document)
		{
			RememberedSource = static_cast<Rml::ElementDocument*>(Document.get())->GetSourceURL();
			for (const Rml::EventId Id : Events())
			{
				Document->RemoveEventListener(Id, this, true);
			}
		}
		Instances.clear();
		Document.reset();
	}

	/** Forgets what Detach remembered, so the next Attach starts every machine from its initial state. */
	void ForgetStates() { Remembered.clear(); }

	bool IsEmpty() const { return Instances.empty(); }

	/**
	 * Steps every machine: reads changed inputs, takes transitions and applies the state reached.
	 * Call after the context updates. Returns whether any machine changed state.
	 */
	bool Tick()
	{
		if (Instances.empty() || !Document)
		{
			return false;
		}
		FOLIO_TRACE_SCOPE("Folio/MachineTick");

		const double Now = Clock();
		bool bChanged = false;
		for (const std::unique_ptr<FInstance>& Instance : Instances)
		{
			if (Instance->Host)
			{
				bChanged |= Step(*Instance, Now);
			}
		}

		if (bChanged)
		{
			// The new classes are resolved now rather than next update, so this frame draws the state it
			// reached and the `on end` timing below reads the animations that state asked for.
			static_cast<Rml::ElementDocument*>(Document.get())->UpdateDocument();
			for (const std::unique_ptr<FInstance>& Instance : Instances)
			{
				if (Instance->bMeasureEnd)
				{
					MeasureEnd(*Instance, Now);
				}
			}
		}

		ScheduleWake(Now);
		return bChanged;
	}

	/** Sets an input by its text form. False when there is no such machine or input, or the value does not fit. */
	bool SetInput(const std::string& Key, const std::string& Input, const std::string& Value)
	{
		FInstance* Instance = Find(Key);
		return Instance && SetInputOn(*Instance, Input, Value, true);
	}

	/** Queues a trigger for the next Tick. */
	bool Fire(const std::string& Key, const std::string& Trigger)
	{
		FInstance* Instance = Find(Key);
		if (!Instance)
		{
			return false;
		}
		const Folio::Machine::FInput* Input = Instance->Definition->FindInput(Trigger);
		if (!Input || Input->Type != Folio::Machine::EInputType::Trigger)
		{
			Rml::Log::Message(Rml::Log::LT_WARNING, "machine '%s' has no trigger '%s'", Key.c_str(), Trigger.c_str());
			return false;
		}
		Instance->Pending.push_back(Trigger);
		Wake();
		return true;
	}

	/** The state a machine is in, or empty when there is no such machine. */
	std::string GetState(const std::string& Key) const
	{
		const FInstance* Instance = Find(Key);
		return Instance ? Instance->State : std::string();
	}

	/** Every machine in the document, in document order. */
	std::vector<Folio::Machine::FReport> Describe() const
	{
		std::vector<Folio::Machine::FReport> Out;
		for (const std::unique_ptr<FInstance>& Instance : Instances)
		{
			Folio::Machine::FReport Report;
			Report.Key = Instance->Key;
			Report.Source = Instance->Source;
			Report.State = Instance->State;
			Report.Definition = Instance->Definition;
			Report.Element = Instance->Host.get();
			for (const std::string& Name : Instance->HostClasses)
			{
				Report.Classes.push_back(Name);
			}
			for (const FApplied& Applied : Instance->DescendantClasses)
			{
				for (const std::string& Name : Applied.Classes)
				{
					Report.Classes.push_back(Applied.Selector + " ." + Name);
				}
			}
			for (const Folio::Machine::FInput& Input : Instance->Definition->Inputs)
			{
				const auto Found = Instance->Values.find(Input.Name);
				Report.Inputs.emplace_back(&Input, Found != Instance->Values.end() ? Found->second : Input.Default);
			}
			Out.push_back(std::move(Report));
		}
		return Out;
	}

	/**
	 * Re-reads every machine's definition, keeping each one's state where that state still exists.
	 * What a changed `.fsm`, or a document whose inline `<machine>` changed, needs.
	 */
	void Reload()
	{
		if (!Document)
		{
			return;
		}
		Rml::ElementDocument* Current = static_cast<Rml::ElementDocument*>(Document.get());
		Detach();
		Attach(Current);
	}

	/** Whether any machine in the document was read from this file, as the file interface named it. */
	bool UsesFile(const std::string& Path) const
	{
		for (const std::unique_ptr<FInstance>& Instance : Instances)
		{
			if (Instance->Source == Path)
			{
				return true;
			}
		}
		return false;
	}

	/** Called after a machine changes state, with its key and the states it left and entered. */
	std::function<void(const std::string& Key, const std::string& From, const std::string& To)> OnStateChanged;

	/** Called when a state with `announce:` is entered. The host passes it to the screen reader. */
	std::function<void(const std::string& Text, bool bAssertive)> OnAnnounce;

	/** Called whenever a machine has something to do outside an update: an input or a trigger from code. */
	std::function<void()> OnWake;

	//~ Begin Rml::EventListener
	virtual void ProcessEvent(Rml::Event& Event) override
	{
		Rml::Element* Target = Event.GetTargetElement();
		if (!Target || Event.GetPhase() != Rml::EventPhase::Capture)
		{
			return;
		}

		if (Event.GetId() == Rml::EventId::Click)
		{
			for (Rml::Element* Element = Target; Element; Element = Element->GetParentNode())
			{
				if (Element->HasAttribute("folio-fire") || Element->HasAttribute("folio-set"))
				{
					Act(*Element, Element->GetAttribute<Rml::String>("folio-fire", ""), Element->GetAttribute<Rml::String>("folio-set", ""));
					break;
				}
			}
			return;
		}

		// The other events fire only from the element that carries the attribute: a mouseover reaches
		// every element the pointer enters, and an ancestor would fire again for each child.
		const char* Attribute = Event.GetId() == Rml::EventId::Mouseover ? "folio-fire-mouseover"
			: Event.GetId() == Rml::EventId::Mouseout ? "folio-fire-mouseout"
			: Event.GetId() == Rml::EventId::Focus ? "folio-fire-focus"
			: "folio-fire-blur";
		if (Target->HasAttribute(Attribute))
		{
			Act(*Target, Target->GetAttribute<Rml::String>(Attribute, ""), {});
		}
	}
	//~ End Rml::EventListener

private:
	using FDefinitionPtr = std::shared_ptr<const Folio::Machine::FDefinition>;

	struct FApplied
	{
		std::string Selector;
		std::vector<std::string> Classes;
		std::vector<Rml::ObserverPtr<Rml::Element>> Elements;
	};

	struct FInstance
	{
		std::string Key;
		std::string Source;
		FDefinitionPtr Definition;
		Rml::ObserverPtr<Rml::Element> Host;
		std::string State;
		double EnteredAt = 0.0;
		std::map<std::string, Folio::Machine::FValue> Values;
		/** What each `folio-input-*` attribute said last time, so only a change is read. */
		std::map<std::string, std::string> SeenAttributes;
		std::vector<std::string> Pending;
		std::vector<std::string> HostClasses;
		std::vector<FApplied> DescendantClasses;
		/** When each of the current state's `on end` transitions is due, measured once its styles resolve. */
		std::vector<double> EndDue;
		bool bMeasureEnd = false;
		bool bNeedsApply = true;
	};

	static Rml::Vector<Rml::EventId> Events()
	{
		return {Rml::EventId::Click, Rml::EventId::Mouseover, Rml::EventId::Mouseout, Rml::EventId::Focus, Rml::EventId::Blur};
	}

	static double Clock()
	{
		Rml::SystemInterface* System = Rml::GetSystemInterface();
		return System ? System->GetElapsedTime() : 0.0;
	}

	void Wake()
	{
		if (Document)
		{
			if (Rml::Context* Context = Document->GetContext())
			{
				Context->RequestNextUpdate(0.0);
			}
		}
		if (OnWake)
		{
			OnWake();
		}
	}

	FInstance* Find(const std::string& Key) const
	{
		for (const std::unique_ptr<FInstance>& Instance : Instances)
		{
			if (Instance->Key == Key)
			{
				return Instance.get();
			}
		}
		// A key that names no machine by id may still name one by its source, such as the file stem.
		for (const std::unique_ptr<FInstance>& Instance : Instances)
		{
			if (Instance->Host && Instance->Host->GetId() == Key)
			{
				return Instance.get();
			}
		}
		return nullptr;
	}

	/** The machine a `folio-fire` or `folio-set` acts on: `#id` first, else the nearest one up the tree. */
	FInstance* Resolve(Rml::Element& From, std::string& Spec) const
	{
		Spec = Folio::Machine::Detail::Trim(Spec);
		Rml::Element* Host = nullptr;
		if (!Spec.empty() && Spec[0] == '#')
		{
			const size_t Space = Spec.find_first_of(" \t");
			const std::string Id = Spec.substr(1, Space == std::string::npos ? std::string::npos : Space - 1);
			Spec = Space == std::string::npos ? std::string() : Folio::Machine::Detail::Trim(Spec.substr(Space));
			Host = Document ? Document->GetElementById(Id) : nullptr;
			if (!Host)
			{
				Rml::Log::Message(Rml::Log::LT_WARNING, "'#%s' names no element in this document", Id.c_str());
				return nullptr;
			}
		}
		else
		{
			for (Rml::Element* Element = &From; Element; Element = Element->GetParentNode())
			{
				if (Element->HasAttribute("folio-machine"))
				{
					Host = Element;
					break;
				}
			}
		}
		for (const std::unique_ptr<FInstance>& Instance : Instances)
		{
			if (Instance->Host.get() == Host && Host)
			{
				return Instance.get();
			}
		}
		Rml::Log::Message(Rml::Log::LT_WARNING, "'%s' on %s has no machine to act on: put it inside an element with folio-machine, or start it with #id",
			Spec.c_str(), From.GetAddress().c_str());
		return nullptr;
	}

	void Act(Rml::Element& Element, std::string FireSpec, std::string SetSpec)
	{
		if (!Folio::Machine::Detail::Trim(FireSpec).empty())
		{
			if (FInstance* Instance = Resolve(Element, FireSpec))
			{
				for (const std::string& Trigger : Folio::Machine::Detail::Words(FireSpec))
				{
					Fire(Instance->Key, Trigger);
				}
			}
		}
		if (!Folio::Machine::Detail::Trim(SetSpec).empty())
		{
			if (FInstance* Instance = Resolve(Element, SetSpec))
			{
				for (const std::string& Assignment : Folio::Machine::Detail::Words(SetSpec))
				{
					const size_t Equals = Assignment.find('=');
					if (Equals == std::string::npos)
					{
						Rml::Log::Message(Rml::Log::LT_WARNING, "folio-set='%s' needs name=value", Assignment.c_str());
						continue;
					}
					const std::string Name = Assignment.substr(0, Equals);
					std::string Value = Assignment.substr(Equals + 1);
					if (Value == "toggle")
					{
						const auto Found = Instance->Values.find(Name);
						Value = Found != Instance->Values.end() && Found->second.Truthy() ? "false" : "true";
					}
					SetInputOn(*Instance, Name, Value, true);
				}
			}
		}
	}

	bool SetInputOn(FInstance& Instance, const std::string& Name, const std::string& Text, const bool bWake)
	{
		const Folio::Machine::FInput* Input = Instance.Definition->FindInput(Name);
		if (!Input)
		{
			Rml::Log::Message(Rml::Log::LT_WARNING, "machine '%s' has no input '%s'", Instance.Key.c_str(), Name.c_str());
			return false;
		}
		if (Input->Type == Folio::Machine::EInputType::Trigger)
		{
			// A trigger set from an attribute fires once per change of the attribute.
			Instance.Pending.push_back(Name);
			if (bWake)
			{
				Wake();
			}
			return true;
		}
		Folio::Machine::FValue Value;
		if (!Folio::Machine::ParseInputValue(*Input, Text, Value))
		{
			Rml::Log::Message(Rml::Log::LT_WARNING, "'%s' is not a value machine '%s' input '%s' can take", Text.c_str(), Instance.Key.c_str(), Name.c_str());
			return false;
		}
		Instance.Values[Name] = Value;
		if (bWake)
		{
			Wake();
		}
		return true;
	}

	/** Reads every `folio-input-*` attribute that changed since the last step. */
	void ReadAttributes(FInstance& Instance)
	{
		static const std::string Prefix = "folio-input-";
		for (const auto& [Name, Value] : Instance.Host->GetAttributes())
		{
			if (Name.compare(0, Prefix.size(), Prefix) != 0)
			{
				continue;
			}
			const std::string Text = Value.Get<Rml::String>();
			const auto Seen = Instance.SeenAttributes.find(Name);
			if (Seen != Instance.SeenAttributes.end() && Seen->second == Text)
			{
				continue;
			}
			const bool bFirst = Seen == Instance.SeenAttributes.end();
			Instance.SeenAttributes[Name] = Text;
			const std::string Input = Name.substr(Prefix.size());
			const Folio::Machine::FInput* Declared = Instance.Definition->FindInput(Input);
			// A trigger attribute fires when its value changes, never for the value it was written with.
			if (Declared && Declared->Type == Folio::Machine::EInputType::Trigger && bFirst)
			{
				continue;
			}
			SetInputOn(Instance, Input, Text, false);
		}
	}

	const Folio::Machine::FTransition* Choose(const FInstance& Instance, const Folio::Machine::FState* State, const std::string* Trigger,
		const double Now, const bool bEnd) const
	{
		const Folio::Machine::FState* Lists[] = {State, &Instance.Definition->Any};
		int EndIndex = 0;
		for (const Folio::Machine::FState* List : Lists)
		{
			if (!List)
			{
				continue;
			}
			for (const Folio::Machine::FTransition& Transition : List->Transitions)
			{
				bool bMatches = false;
				switch (Transition.Kind)
				{
				case Folio::Machine::FTransition::EKind::Trigger:
					bMatches = Trigger && Transition.Trigger == *Trigger;
					break;
				case Folio::Machine::FTransition::EKind::After:
					bMatches = !Trigger && Now - Instance.EnteredAt >= Transition.Delay - 1e-6;
					break;
				case Folio::Machine::FTransition::EKind::When:
					bMatches = !Trigger;
					break;
				case Folio::Machine::FTransition::EKind::End:
					bMatches = !Trigger && bEnd && List == State && EndIndex < (int)Instance.EndDue.size() && Now >= Instance.EndDue[EndIndex] - 1e-6;
					++EndIndex;
					break;
				}
				if (bMatches && Folio::Machine::Evaluate(Transition.Condition.get(), Instance.Values).Truthy()
					&& Instance.Definition->FindState(Transition.Target))
				{
					return &Transition;
				}
			}
		}
		return nullptr;
	}

	bool Step(FInstance& Instance, const double Now)
	{
		ReadAttributes(Instance);

		bool bChanged = false;
		if (Instance.bNeedsApply)
		{
			Instance.bNeedsApply = false;
			Apply(Instance, std::string(), Now);
			bChanged = true;
		}

		// Triggers in the order they arrived; one that the current state does not wait for is dropped,
		// as a button pressed at the wrong moment is.
		std::vector<std::string> Pending;
		Pending.swap(Instance.Pending);
		for (const std::string& Trigger : Pending)
		{
			const Folio::Machine::FState* State = Instance.Definition->FindState(Instance.State);
			if (const Folio::Machine::FTransition* Transition = Choose(Instance, State, &Trigger, Now, false))
			{
				Enter(Instance, Transition->Target, Now);
				bChanged = true;
			}
		}

		// Conditions and timers can chain, but a loop of `when` transitions must not hang the frame.
		for (int Guard = 0; Guard < 32; ++Guard)
		{
			const Folio::Machine::FState* State = Instance.Definition->FindState(Instance.State);
			const Folio::Machine::FTransition* Transition = Choose(Instance, State, nullptr, Now, !Instance.bMeasureEnd);
			if (!Transition)
			{
				break;
			}
			if (Guard == 31)
			{
				Rml::Log::Message(Rml::Log::LT_WARNING, "machine '%s' went round its transitions 32 times in one frame; check for two 'when' that undo each other",
					Instance.Key.c_str());
			}
			Enter(Instance, Transition->Target, Now);
			bChanged = true;
		}
		return bChanged;
	}

	void Enter(FInstance& Instance, const std::string& Target, const double Now)
	{
		const std::string From = Instance.State;
		Instance.State = Target;
		Apply(Instance, From, Now);
	}

	/** Puts the current state's attribute and classes on, taking the last state's classes off first. */
	void Apply(FInstance& Instance, const std::string& From, const double Now)
	{
		Rml::Element* Host = Instance.Host.get();
		if (!Host)
		{
			return;
		}
		Instance.EnteredAt = Now;

		for (const std::string& Name : Instance.HostClasses)
		{
			Host->SetClass(Name, false);
		}
		for (FApplied& Applied : Instance.DescendantClasses)
		{
			for (Rml::ObserverPtr<Rml::Element>& Element : Applied.Elements)
			{
				if (Element)
				{
					for (const std::string& Name : Applied.Classes)
					{
						Element->SetClass(Name, false);
					}
				}
			}
		}
		Instance.HostClasses.clear();
		Instance.DescendantClasses.clear();

		const Folio::Machine::FState* State = Instance.Definition->FindState(Instance.State);
		Host->SetAttribute("folio-state", Instance.State);
		if (State)
		{
			for (const std::string& Name : State->Classes)
			{
				Host->SetClass(Name, true);
				Instance.HostClasses.push_back(Name);
			}
			for (const Folio::Machine::FClassSet& Set : State->Descendants)
			{
				FApplied Applied;
				Applied.Selector = Set.Selector;
				Applied.Classes = Set.Classes;
				Rml::ElementList Found;
				Host->QuerySelectorAll(Found, Set.Selector);
				for (Rml::Element* Element : Found)
				{
					for (const std::string& Name : Set.Classes)
					{
						Element->SetClass(Name, true);
					}
					Applied.Elements.push_back(Element->GetObserverPtr());
				}
				Instance.DescendantClasses.push_back(std::move(Applied));
			}
		}

		Instance.EndDue.clear();
		Instance.bMeasureEnd = State && std::any_of(State->Transitions.begin(), State->Transitions.end(),
			[](const Folio::Machine::FTransition& Transition) { return Transition.Kind == Folio::Machine::FTransition::EKind::End; });

		if (From != Instance.State || From.empty())
		{
			if (OnStateChanged)
			{
				OnStateChanged(Instance.Key, From, Instance.State);
			}
			if (State && !State->Announce.empty() && OnAnnounce && !From.empty())
			{
				OnAnnounce(State->Announce, State->bAssertive);
			}
		}
	}

	/** Seconds until an element's own animations and transitions have all run once, or zero when it has none. */
	static double MotionLength(Rml::Element& Element)
	{
		const Rml::ComputedValues& Computed = Element.GetComputedValues();
		double Longest = 0.0;
		if (const Rml::AnimationList* Animations = Computed.animation())
		{
			for (const Rml::Animation& Animation : *Animations)
			{
				// One that loops forever never ends, so it is not what a state waits on.
				if (!Animation.paused && Animation.num_iterations > 0)
				{
					Longest = std::max(Longest, double(Animation.delay) + double(Animation.duration) * Animation.num_iterations);
				}
			}
		}
		if (const Rml::TransitionList* Transitions = Computed.transition(); Transitions && !Transitions->none)
		{
			for (const Rml::Transition& Transition : Transitions->transitions)
			{
				Longest = std::max(Longest, double(Transition.delay) + double(Transition.duration));
			}
		}
		return Longest;
	}

	/**
	 * Works out when each `on end` is due, from the animations and transitions the state's styles ask
	 * for. Measured rather than heard: transitionend arrives once per property, and never at all for a
	 * transition whose property did not change, or under reduced motion, which turns them all off.
	 */
	void MeasureEnd(FInstance& Instance, const double Now)
	{
		Instance.bMeasureEnd = false;
		const Folio::Machine::FState* State = Instance.Definition->FindState(Instance.State);
		Rml::Element* Host = Instance.Host.get();
		if (!State || !Host)
		{
			return;
		}
		const bool bReduced = Document && Document->GetContext() && Document->GetContext()->IsThemeActive("reduced-motion");
		for (const Folio::Machine::FTransition& Transition : State->Transitions)
		{
			if (Transition.Kind != Folio::Machine::FTransition::EKind::End)
			{
				continue;
			}
			double Length = 0.0;
			if (!bReduced)
			{
				if (Transition.Selector.empty())
				{
					Length = MotionLength(*Host);
				}
				else
				{
					Rml::ElementList Found;
					Host->QuerySelectorAll(Found, Transition.Selector);
					for (Rml::Element* Element : Found)
					{
						Length = std::max(Length, MotionLength(*Element));
					}
				}
			}
			Instance.EndDue.push_back(Now + Length);
		}

		// Nothing to wait for is due now, which the next step takes.
		if (std::any_of(Instance.EndDue.begin(), Instance.EndDue.end(), [Now](double Due) { return Due <= Now; }))
		{
			Wake();
		}
	}

	/** Asks for an update when the soonest `after` or `on end` is due, so an idle machine still keeps time. */
	void ScheduleWake(const double Now)
	{
		double Soonest = std::numeric_limits<double>::infinity();
		for (const std::unique_ptr<FInstance>& Instance : Instances)
		{
			if (!Instance->Pending.empty() || Instance->bMeasureEnd)
			{
				Soonest = 0.0;
				break;
			}
			const Folio::Machine::FState* State = Instance->Definition->FindState(Instance->State);
			const Folio::Machine::FState* Lists[] = {State, &Instance->Definition->Any};
			for (const Folio::Machine::FState* List : Lists)
			{
				if (!List)
				{
					continue;
				}
				for (const Folio::Machine::FTransition& Transition : List->Transitions)
				{
					if (Transition.Kind == Folio::Machine::FTransition::EKind::After)
					{
						Soonest = std::min(Soonest, Instance->EnteredAt + Transition.Delay - Now);
					}
				}
			}
			for (const double Due : Instance->EndDue)
			{
				Soonest = std::min(Soonest, Due - Now);
			}
		}
		if (std::isfinite(Soonest) && Document && Document->GetContext())
		{
			Document->GetContext()->RequestNextUpdate(std::max(0.0, Soonest));
		}
	}

	/** The text of an inline `<machine>`, read back out of the text nodes RmlUi made of it. */
	static std::string InlineText(Rml::Element& Element)
	{
		std::string Out;
		for (int Index = 0; Index < Element.GetNumChildren(); ++Index)
		{
			if (Rml::ElementText* Text = rmlui_dynamic_cast<Rml::ElementText*>(Element.GetChild(Index)))
			{
				Out += Text->GetText();
			}
		}
		return Out;
	}

	FDefinitionPtr Load(const std::string& Path)
	{
		const auto Cached = Files.find(Path);
		if (Cached != Files.end())
		{
			return Cached->second;
		}
		Rml::FileInterface* FileInterface = Rml::GetFileInterface();
		Rml::String Text;
		if (!FileInterface || !FileInterface->LoadFile(Path, Text))
		{
			Rml::Log::Message(Rml::Log::LT_WARNING, "could not open machine '%s'", Path.c_str());
			return nullptr;
		}
		FDefinitionPtr Definition = LogProblems(std::make_shared<Folio::Machine::FDefinition>(Folio::Machine::Parse(Text)), Path, 0);
		Files[Path] = Definition;
		return Definition;
	}

	/** Logs a definition's problems as `file:line:` warnings, which every host's diagnostics can place. */
	static FDefinitionPtr LogProblems(std::shared_ptr<Folio::Machine::FDefinition> Definition, const std::string& Path, const int LineOffset)
	{
		for (const Folio::Machine::FProblem& Problem : Definition->Problems)
		{
			Rml::Log::Message(Rml::Log::LT_WARNING, "%s:%d: %s", Path.c_str(), Problem.Line + LineOffset, Problem.Message.c_str());
		}
		return Definition;
	}

	/** The line the nth `<machine>` element's text starts on in its document, found by reading the document's source. */
	int InlineLine(const int Occurrence)
	{
		if (DocumentSource.empty())
		{
			Rml::FileInterface* FileInterface = Rml::GetFileInterface();
			if (!FileInterface || !FileInterface->LoadFile(Document->GetOwnerDocument()->GetSourceURL(), DocumentSource))
			{
				DocumentSource = " ";
			}
		}
		size_t At = 0;
		for (int Index = 0; Index <= Occurrence; ++Index)
		{
			At = DocumentSource.find("<machine", At);
			if (At == std::string::npos)
			{
				return 0;
			}
			if (Index < Occurrence)
			{
				At += 8;
			}
		}
		const size_t Close = DocumentSource.find('>', At);
		return 1 + (int)std::count(DocumentSource.begin(), DocumentSource.begin() + (std::ptrdiff_t)(Close == std::string::npos ? At : Close), '\n');
	}

	void Scan()
	{
		FOLIO_TRACE_SCOPE("Folio/MachineScan");
		Files.clear();
		DocumentSource.clear();

		const std::string DocumentPath = Document->GetOwnerDocument()->GetSourceURL();
		std::map<std::string, FDefinitionPtr> Inline;
		std::map<Rml::Element*, FDefinitionPtr> InlineByElement;

		Rml::ElementList Declared;
		Document->QuerySelectorAll(Declared, "machine");
		int Occurrence = 0;
		for (Rml::Element* Element : Declared)
		{
			// Hidden from the element itself as well, so a document without folio.rcss does not print it.
			Element->SetProperty("display", "none");
			const int Line = InlineLine(Occurrence++);
			FDefinitionPtr Definition = LogProblems(std::make_shared<Folio::Machine::FDefinition>(Folio::Machine::Parse(InlineText(*Element), 1)),
				DocumentPath, Line > 0 ? Line - 1 : 0);
			InlineByElement[Element] = Definition;
			const std::string Name = Element->GetAttribute<Rml::String>("name", "");
			if (!Name.empty())
			{
				Inline[Name] = Definition;
			}
		}

		Rml::ElementList Hosts;
		Document->QuerySelectorAll(Hosts, "[folio-machine]");
		for (Rml::Element* Host : Hosts)
		{
			const std::string Spec = Folio::Machine::Detail::Trim(Host->GetAttribute<Rml::String>("folio-machine", ""));
			auto Instance = std::make_unique<FInstance>();
			Instance->Host = Host->GetObserverPtr();

			if (Spec.empty())
			{
				for (int Index = 0; Index < Host->GetNumChildren() && !Instance->Definition; ++Index)
				{
					const auto Found = InlineByElement.find(Host->GetChild(Index));
					if (Found != InlineByElement.end())
					{
						Instance->Definition = Found->second;
						Instance->Source = DocumentPath;
					}
				}
				if (!Instance->Definition)
				{
					Rml::Log::Message(Rml::Log::LT_WARNING, "an empty folio-machine on %s needs a <machine> inside it", Host->GetAddress().c_str());
					continue;
				}
			}
			else if (Spec.find('/') == std::string::npos && Spec.find('.') == std::string::npos)
			{
				const auto Found = Inline.find(Spec);
				if (Found == Inline.end())
				{
					Rml::Log::Message(Rml::Log::LT_WARNING, "folio-machine='%s' names no <machine name=\"%s\"> in this document", Spec.c_str(), Spec.c_str());
					continue;
				}
				Instance->Definition = Found->second;
				Instance->Source = DocumentPath;
			}
			else
			{
				Rml::String Joined;
				Rml::GetSystemInterface()->JoinPath(Joined, DocumentPath, Spec);
				Instance->Definition = Load(Joined);
				Instance->Source = Joined;
				if (!Instance->Definition)
				{
					continue;
				}
			}

			const std::string Stem = [&]() {
				const size_t Slash = Spec.find_last_of('/');
				const std::string Name = Spec.substr(Slash == std::string::npos ? 0 : Slash + 1);
				return Name.substr(0, Name.find('.'));
			}();
			Instance->Key = !Host->GetId().empty() ? Host->GetId() : !Stem.empty() ? Stem : "machine";

			for (const Folio::Machine::FInput& Input : Instance->Definition->Inputs)
			{
				if (Input.Type != Folio::Machine::EInputType::Trigger)
				{
					Instance->Values[Input.Name] = Input.Default;
				}
			}
			Instance->State = Instance->Definition->Initial;

			const auto Kept = Remembered.find(Instance->Key);
			if (Kept != Remembered.end())
			{
				if (Instance->Definition->FindState(Kept->second.first))
				{
					Instance->State = Kept->second.first;
				}
				for (const auto& [Name, Value] : Kept->second.second)
				{
					const Folio::Machine::FInput* Input = Instance->Definition->FindInput(Name);
					// Kept only when the input still exists with the same type, so a changed enum cannot hold a stale value.
					if (Input && Input->Type == (Value.bText ? Folio::Machine::EInputType::Enum : Input->Type)
						&& (Input->Type != Folio::Machine::EInputType::Enum || std::count(Input->Options.begin(), Input->Options.end(), Value.Text)))
					{
						Instance->Values[Name] = Value;
					}
				}
			}
			Instances.push_back(std::move(Instance));
		}
		Remembered.clear();

		if (!Instances.empty())
		{
			Wake();
		}
	}

	Rml::ObserverPtr<Rml::Element> Document;
	std::vector<std::unique_ptr<FInstance>> Instances;
	std::map<std::string, FDefinitionPtr> Files;
	std::string DocumentSource;
	std::map<std::string, std::pair<std::string, std::map<std::string, Folio::Machine::FValue>>> Remembered;
	/** The document Remembered came from, so a different document's machines never pick it up. */
	std::string RememberedSource;
};
