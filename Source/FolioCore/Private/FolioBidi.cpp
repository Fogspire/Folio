#include "FolioBidi.h"

#include "FolioCore/FolioTrace.h"

#include <SheenBidi/SheenBidi.h>

#include <algorithm>
#include <cstring>

namespace Folio
{
	namespace
	{
		bool IsRtlTrigger(const SBBidiType Type)
		{
			return Type == SBBidiTypeR || Type == SBBidiTypeAL || Type == SBBidiTypeAN
				|| Type == SBBidiTypeRLE || Type == SBBidiTypeRLO || Type == SBBidiTypeRLI || Type == SBBidiTypeFSI;
		}

		/// Rule P2 with P3's default, over a sequence of codepoints from Next.
		template <typename FNext>
		int FirstStrongLevel(FNext&& Next)
		{
			int IsolateDepth = 0;
			char32_t Codepoint = 0;
			while (Next(Codepoint))
			{
				const SBBidiType Type = SBCodepointGetBidiType(SBCodepoint(Codepoint));
				if (Type == SBBidiTypeLRI || Type == SBBidiTypeRLI || Type == SBBidiTypeFSI)
				{
					++IsolateDepth;
				}
				else if (Type == SBBidiTypePDI)
				{
					IsolateDepth = std::max(IsolateDepth - 1, 0);
				}
				else if (Type == SBBidiTypeB)
				{
					IsolateDepth = 0;
				}
				else if (IsolateDepth == 0)
				{
					if (Type == SBBidiTypeL)
					{
						return 0;
					}
					if (Type == SBBidiTypeR || Type == SBBidiTypeAL)
					{
						return 1;
					}
				}
			}
			return -1;
		}
	}

	FBidiText::~FBidiText()
	{
		Release();
	}

	void FBidiText::Release()
	{
		for (FParagraph& Paragraph : Paragraphs)
		{
			SBParagraphRelease(static_cast<SBParagraphRef>(Paragraph.Paragraph));
		}
		Paragraphs.clear();

		if (Algorithm != nullptr)
		{
			SBAlgorithmRelease(static_cast<SBAlgorithmRef>(Algorithm));
			Algorithm = nullptr;
		}
	}

	void FBidiText::Analyse(const void* Text, const std::size_t Length, const EEncoding Encoding, const int InBaseLevel)
	{
		FOLIO_TRACE_SCOPE("Folio/BidiAnalyse");

		Release();
		Levels.clear();
		bLeftToRightOnly = true;

		const std::size_t UnitSize = Encoding == EEncoding::Utf8 ? 1 : sizeof(char32_t);
		Storage.resize(Length * UnitSize);
		if (Length > 0)
		{
			std::memcpy(Storage.data(), Text, Length * UnitSize);
		}

		BaseLevel = InBaseLevel;
		if (BaseLevel < 0)
		{
			BaseLevel = Encoding == EEncoding::Utf8
				? FindFirstStrongLevelUtf8(reinterpret_cast<const char*>(Storage.data()), Length)
				: FindFirstStrongLevel(reinterpret_cast<const char32_t*>(Storage.data()), Length);
			BaseLevel = BaseLevel < 0 ? 0 : BaseLevel;
		}

		if (Length == 0)
		{
			return;
		}

		SBCodepointSequence Sequence;
		Sequence.stringEncoding = Encoding == EEncoding::Utf8 ? SBStringEncodingUTF8 : SBStringEncodingUTF32;
		Sequence.stringBuffer = Storage.data();
		Sequence.stringLength = SBUInteger(Length);

		SBAlgorithmRef Created = SBAlgorithmCreate(&Sequence);
		if (Created == nullptr)
		{
			Levels.assign(Length, std::uint8_t(BaseLevel));
			bLeftToRightOnly = BaseLevel == 0;
			return;
		}
		Algorithm = Created;

		Levels.resize(Length, std::uint8_t(BaseLevel));

		// Every paragraph takes the same base level, the block's, rather than finding its own.
		for (std::size_t Offset = 0; Offset < Length;)
		{
			SBParagraphRef Paragraph = SBAlgorithmCreateParagraph(Created, SBUInteger(Offset),
				SBUInteger(Length - Offset), SBLevel(BaseLevel));
			if (Paragraph == nullptr)
			{
				break;
			}

			const std::size_t ParagraphLength = std::size_t(SBParagraphGetLength(Paragraph));
			const SBLevel* ParagraphLevels = SBParagraphGetLevelsPtr(Paragraph);
			for (std::size_t Index = 0; Index < ParagraphLength && Offset + Index < Length; ++Index)
			{
				Levels[Offset + Index] = std::uint8_t(ParagraphLevels[Index]);
				if (ParagraphLevels[Index] != 0)
				{
					bLeftToRightOnly = false;
				}
			}

			Paragraphs.push_back(FParagraph{ Paragraph, Offset, Offset + ParagraphLength });
			if (ParagraphLength == 0)
			{
				break;
			}
			Offset += ParagraphLength;
		}
	}

	void FBidiText::GetVisualRuns(const std::size_t Begin, const std::size_t End, std::vector<FBidiRun>& OutRuns) const
	{
		OutRuns.clear();
		if (End <= Begin)
		{
			return;
		}

		if (Paragraphs.empty())
		{
			OutRuns.push_back(FBidiRun{ Begin, End, std::uint8_t(BaseLevel) });
			return;
		}

		for (const FParagraph& Paragraph : Paragraphs)
		{
			const std::size_t LineBegin = std::max(Begin, Paragraph.Begin);
			const std::size_t LineEnd = std::min(End, Paragraph.End);
			if (LineEnd <= LineBegin)
			{
				continue;
			}

			SBLineRef Line = SBParagraphCreateLine(static_cast<SBParagraphRef>(Paragraph.Paragraph),
				SBUInteger(LineBegin), SBUInteger(LineEnd - LineBegin));
			if (Line == nullptr)
			{
				OutRuns.push_back(FBidiRun{ LineBegin, LineEnd, std::uint8_t(BaseLevel) });
				continue;
			}

			const SBUInteger Count = SBLineGetRunCount(Line);
			const SBRun* Runs = SBLineGetRunsPtr(Line);
			for (SBUInteger Index = 0; Index < Count; ++Index)
			{
				OutRuns.push_back(FBidiRun{ std::size_t(Runs[Index].offset),
					std::size_t(Runs[Index].offset + Runs[Index].length), std::uint8_t(Runs[Index].level) });
			}
			SBLineRelease(Line);
		}
	}

	bool MayNeedBidi(const char32_t* Text, const std::size_t Count)
	{
		for (std::size_t Index = 0; Index < Count; ++Index)
		{
			// Everything below the Hebrew block is left to right or neutral.
			if (Text[Index] >= 0x0590 && IsRtlTrigger(SBCodepointGetBidiType(SBCodepoint(Text[Index]))))
			{
				return true;
			}
		}
		return false;
	}

	bool MayNeedBidiUtf8(const char* Text, const std::size_t Length)
	{
		const SBUInt8* Bytes = reinterpret_cast<const SBUInt8*>(Text);
		for (SBUInteger Index = 0; Index < SBUInteger(Length);)
		{
			if (Bytes[Index] < 0x80)
			{
				++Index;
				continue;
			}
			const SBCodepoint Codepoint = SBCodepointDecodeNextFromUTF8(Bytes, SBUInteger(Length), &Index);
			if (Codepoint >= 0x0590 && IsRtlTrigger(SBCodepointGetBidiType(Codepoint)))
			{
				return true;
			}
		}
		return false;
	}

	int FindFirstStrongLevel(const char32_t* Text, const std::size_t Count)
	{
		std::size_t Index = 0;
		return FirstStrongLevel([&](char32_t& Out)
		{
			if (Index >= Count)
			{
				return false;
			}
			Out = Text[Index++];
			return true;
		});
	}

	int FindFirstStrongLevelUtf8(const char* Text, const std::size_t Length)
	{
		const SBUInt8* Bytes = reinterpret_cast<const SBUInt8*>(Text);
		SBUInteger Index = 0;
		return FirstStrongLevel([&](char32_t& Out)
		{
			if (Index >= SBUInteger(Length))
			{
				return false;
			}
			Out = char32_t(SBCodepointDecodeNextFromUTF8(Bytes, SBUInteger(Length), &Index));
			return true;
		});
	}

	char32_t GetBidiMirror(const char32_t Codepoint)
	{
		const SBCodepoint Mirror = SBCodepointGetMirror(SBCodepoint(Codepoint));
		return Mirror != 0 ? char32_t(Mirror) : Codepoint;
	}

	void ResolveScripts(const char32_t* Text, const std::size_t Count, std::vector<std::uint32_t>& OutTags)
	{
		FOLIO_TRACE_SCOPE("Folio/ResolveScripts");

		OutTags.assign(Count, 0);
		if (Count == 0)
		{
			return;
		}

		SBCodepointSequence Sequence;
		Sequence.stringEncoding = SBStringEncodingUTF32;
		Sequence.stringBuffer = Text;
		Sequence.stringLength = SBUInteger(Count);

		SBScriptLocatorRef Locator = SBScriptLocatorCreate();
		if (Locator == nullptr)
		{
			return;
		}

		SBScriptLocatorLoadCodepoints(Locator, &Sequence);
		while (SBScriptLocatorMoveNext(Locator))
		{
			const SBScriptAgent* Agent = SBScriptLocatorGetAgent(Locator);
			const std::uint32_t Tag = (Agent->script == SBScriptZYYY || Agent->script == SBScriptZINH
				|| Agent->script == SBScriptZZZZ) ? 0 : std::uint32_t(SBScriptGetUnicodeTag(Agent->script));

			const std::size_t End = std::min(Count, std::size_t(Agent->offset + Agent->length));
			for (std::size_t Index = std::size_t(Agent->offset); Index < End; ++Index)
			{
				OutTags[Index] = Tag;
			}
		}

		SBScriptLocatorRelease(Locator);
	}

	bool IsClusterExtender(const char32_t Codepoint)
	{
		if (Codepoint == 0x200C || Codepoint == 0x200D || (Codepoint >= 0xFE00 && Codepoint <= 0xFE0F)
			|| (Codepoint >= 0xE0100 && Codepoint <= 0xE01EF))
		{
			return true;
		}
		return SBGeneralCategoryIsMark(SBCodepointGetGeneralCategory(SBCodepoint(Codepoint)));
	}
}
