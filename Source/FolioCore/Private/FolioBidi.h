#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace Folio
{
	/// A stretch of text at one embedding level. Offsets count code units of whatever the text was
	/// analysed as: bytes for UTF-8, codepoints for UTF-32.
	struct FBidiRun
	{
		std::size_t Begin = 0;
		std::size_t End = 0;
		std::uint8_t Level = 0;

		bool IsRtl() const { return (Level & 1) != 0; }
	};

	/// The Unicode Bidirectional Algorithm (UAX #9) over one string, through SheenBidi.
	///
	/// The string may hold several paragraphs; each is resolved on its own against the one base
	/// level, which is how CSS treats a block whose text contains paragraph separators.
	class FBidiText
	{
	public:
		enum class EEncoding : std::uint8_t
		{
			Utf8,
			Utf32,
		};

		FBidiText() = default;
		~FBidiText();

		FBidiText(const FBidiText&) = delete;
		FBidiText& operator=(const FBidiText&) = delete;

		/// BaseLevel is 0 for left to right, 1 for right to left, or -1 to take it from the first
		/// strong character outside any isolate, left to right when there is none. The text is
		/// copied, so the caller's buffer need not outlive this.
		void Analyse(const void* Text, std::size_t Length, EEncoding Encoding, int BaseLevel);

		int GetBaseLevel() const { return BaseLevel; }

		/// The resolved level of one code unit, before the per-line rules.
		std::uint8_t GetLevel(std::size_t Index) const
		{
			return Index < Levels.size() ? Levels[Index] : std::uint8_t(BaseLevel);
		}

		/// True when every code unit resolved to level 0, so nothing on any line moves.
		bool IsLeftToRightOnly() const { return bLeftToRightOnly; }

		/// The runs of one line, left to right on screen. Rules L1 and L2 are applied, so
		/// trailing whitespace takes the paragraph's level and runs are already reordered. A line
		/// crossing a paragraph separator gets each paragraph's runs in turn.
		void GetVisualRuns(std::size_t Begin, std::size_t End, std::vector<FBidiRun>& OutRuns) const;

	private:
		struct FParagraph
		{
			void* Paragraph = nullptr;
			std::size_t Begin = 0;
			std::size_t End = 0;
		};

		void Release();

		std::vector<std::uint8_t> Storage;
		std::vector<std::uint8_t> Levels;
		std::vector<FParagraph> Paragraphs;
		void* Algorithm = nullptr;
		int BaseLevel = 0;
		bool bLeftToRightOnly = true;
	};

	/// Whether a string could need the algorithm at all: true for anything right to left, an
	/// Arabic digit or an explicit right-to-left control. A string that is false here and has a
	/// left-to-right base resolves entirely to level 0, so callers skip the analysis.
	bool MayNeedBidi(const char32_t* Text, std::size_t Count);

	/// The same question of UTF-8.
	bool MayNeedBidiUtf8(const char* Text, std::size_t Length);

	/// The base level the first strong character gives, skipping isolates, or -1 for none.
	int FindFirstStrongLevel(const char32_t* Text, std::size_t Count);
	int FindFirstStrongLevelUtf8(const char* Text, std::size_t Length);

	/// The Bidi_Mirroring_Glyph of a character, or the character itself when it has none. Rule L4
	/// for a shaper that does not mirror on its own.
	char32_t GetBidiMirror(char32_t Codepoint);

	/// The ISO 15924 tag of each character's resolved script, with common and inherited
	/// characters given the script of the text around them and paired brackets kept together
	/// (UAX #24 as SheenBidi applies it). 0 where nothing resolves, such as a string of digits.
	void ResolveScripts(const char32_t* Text, std::size_t Count, std::vector<std::uint32_t>& OutTags);

	/// True for a combining mark, a joiner or a variation selector: a character that belongs to
	/// whatever precedes it rather than starting anything of its own.
	bool IsClusterExtender(char32_t Codepoint);
}
