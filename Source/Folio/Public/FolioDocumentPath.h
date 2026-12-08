#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "FolioDocumentPath.generated.h"

class UActorComponent;

/**
 * A path to a `.rml`, as its own type so the editor can give it a picker.
 *
 * A document is a path rather than an asset, deliberately - markup is text a person edits, not
 * something to import - but a bare FString field takes anything, including an absolute path that
 * works only on the machine it was typed on. Wrapping it is what lets the editor show the documents
 * that exist, in the directories they live in, instead of an empty text box.
 *
 * It reads and writes as a string everywhere else: assignment, comparison and the Blueprint node all
 * take an FString, and a level saved when this was a plain FString still loads.
 */
USTRUCT(BlueprintType)
struct FOLIO_API FFolioDocumentPath
{
	GENERATED_BODY()

	FFolioDocumentPath() = default;
	FFolioDocumentPath(const FString& InPath) : Path(InPath) {}

	/** Relative to the project, or under a `/folio/` mount for something the plugin ships. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Folio")
	FString Path;

	operator const FString&() const { return Path; }

	/** So *DocumentPath is a TCHAR* in a format string, exactly as *FString is. */
	const TCHAR* operator*() const { return *Path; }

	bool IsEmpty() const { return Path.IsEmpty(); }
	bool operator==(const FFolioDocumentPath& Other) const { return Path == Other.Path; }

	/**
	 * Reads a value that was saved when this property was a plain FString.
	 *
	 * Without it every already-placed component silently loses its document, which is a worse failure
	 * than the one the picker exists to prevent.
	 */
	bool SerializeFromMismatchedTag(const struct FPropertyTag& Tag, FStructuredArchive::FSlot Slot);
};

template<>
struct TStructOpsTypeTraits<FFolioDocumentPath> : public TStructOpsTypeTraitsBase2<FFolioDocumentPath>
{
	enum { WithStructuredSerializeFromMismatchedTag = true, WithIdenticalViaEquality = true };
};

#if WITH_EDITOR
/** What is wrong with a component's document path. */
enum class EFolioDocumentPathIssue : uint8
{
	None,
	/** Placed in a level with nothing assigned, so it renders nothing and nobody said what it should. */
	Unassigned,
	/** A path that names no file, or one that only exists on the machine it was typed on. */
	Unresolved,
	/**
	 * A document that exists, in a directory packaging will not stage.
	 *
	 * A warning rather than an error: it is correct in the editor and in a standalone run, both of
	 * which read loose files, and only renders nothing once packaged. That is a long way to carry a
	 * mistake, which is why it is worth saying now.
	 */
	Unstaged,
};

/**
 * The Message Log listing Folio reports a missing document into.
 *
 * A TCHAR* rather than an FName, so nothing constructs an FName before the name table exists. The
 * editor module registers the listing; writing to an unregistered one works but shows up unlabelled.
 */
inline const TCHAR* const FolioMessageLogName = TEXT("Folio");
#endif

/**
 * Everything to do with naming a document, in one place.
 *
 * A document is a path rather than an asset, which is the point - markup is text a person edits, not
 * something to import. The cost is that a path field takes anything, including an absolute one that
 * only works on the machine it was typed on, so this exists to make the editor's version of that
 * field behave like a picker instead of a text box.
 */
UCLASS()
class FOLIO_API UFolioDocumentPathLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/**
	 * Every `.rml` under the project and the plugin, as the paths Folio resolves.
	 *
	 * Named by `meta = (GetOptions = ...)` on every document path property, which turns the field into
	 * a searchable dropdown with no editor module and no customisation class.
	 *
	 * Scanned rather than cached: a document added while the editor is open should appear in the list
	 * without a restart, and the scan is a directory walk over a handful of files.
	 */
	UFUNCTION()
	static TArray<FString> GetDocumentOptions();

	/**
	 * Every model name a game document declares with `data-model="..."`, sorted and unique.
	 *
	 * Named by `GetOptions` on each BindViewModel's ModelName pin. The documents are the only place a
	 * model name is defined, so the list is read from them rather than kept anywhere else. Folio's own
	 * examples and the reserved input model are left out.
	 */
	UFUNCTION()
	static TArray<FString> GetModelOptions();

	/**
	 * The path Folio will actually open, or empty if it resolves to nothing.
	 *
	 * The same resolution the file interface does, exposed so the editor can answer "is this right"
	 * before anything tries to load it.
	 */
	UFUNCTION(BlueprintPure, Category = "Folio")
	static FString ResolveDocumentPath(const FString& DocumentPath);

	/** Whether a document path names a file that exists. */
	UFUNCTION(BlueprintPure, Category = "Folio")
	static bool DocumentExists(const FString& DocumentPath);

	/**
	 * Turns an absolute path into the portable form, and leaves anything already portable alone.
	 *
	 * A path typed or dragged in is absolute, and an absolute path is wrong the moment anyone else
	 * opens the level. Under the project it becomes `UI/screens/x.rml`; under the plugin it becomes
	 * `/folio/...`, which resolves from any content root.
	 */
	UFUNCTION(BlueprintCallable, Category = "Folio")
	static FString MakeDocumentPathPortable(const FString& DocumentPath);

	/**
	 * The size a document says it wants, from `<meta name="folio-size" content="WxH">` in its head.
	 *
	 * Declared rather than measured. A document has no intrinsic size - RCSS is written against
	 * whatever box it is given, and `body` is almost always `100%` - so there is nothing to read off a
	 * laid-out document that would not just be the size it was already laid out at. Asking the markup
	 * is the only answer that is not a guess, and a document that does not say gets left alone.
	 *
	 * In pixels, which is what the document is laid out in whatever it is eventually drawn on.
	 *
	 * Returns false when the document has no such tag, does not exist, or gives a size that is not two
	 * positive numbers.
	 */
	UFUNCTION(BlueprintPure, Category = "Folio")
	static bool GetDeclaredDocumentSize(const FString& DocumentPath, FVector2D& OutSize);

	/**
	 * The trimmed `content` of `<meta name="<Name>" content="...">` in the document's head.
	 *
	 * Read from the file, because RmlUi keeps nothing of a head but its title, links and styles.
	 * Returns false when the document does not exist or has no such tag with a non-empty content.
	 */
	UFUNCTION(BlueprintPure, Category = "Folio")
	static bool GetDocumentMeta(const FString& DocumentPath, const FString& Name, FString& OutContent);

	/**
	 * Logs why a document did not load, naming what was tried.
	 *
	 * A path that resolves to nothing renders nothing, which is indistinguishable from a document that
	 * loaded and is laid out wrong - so the two have to be told apart here rather than by guessing.
	 * Lists what is available, because the answer is almost always a typo against something in the list.
	 */
	static void ReportMissingDocument(const FString& DocumentPath, const TCHAR* Context,
		const UObject* Referencer = nullptr);

#if WITH_EDITOR
	/**
	 * Reports a component's document path to Map Check and to asset validation.
	 *
	 * A path naming nothing renders nothing, which looks exactly like a document that loaded and is
	 * laid out wrong, and the error only arrives when the level is played. Both checks run before that
	 * - Map Check on demand, validation on save - so the mistake is found where it was made.
	 *
	 * An empty path is an error only for a component placed in a level, since one on a Blueprint may be
	 * given its document from code before it ever registers.
	 *
	 * Returns what was reported, so a caller can fold it into its own result. Only an error makes an
	 * asset invalid: a document packaging will not stage is correct everywhere it is being looked at.
	 */
	static EFolioDocumentPathIssue ValidateDocumentPath(const UActorComponent& Component,
		const FString& DocumentPath, class FDataValidationContext* Validation);

	/**
	 * What is wrong with a component's document path, without reporting it anywhere.
	 *
	 * The same rules the two checks above apply, so a sweep over a level and a validation pass never
	 * disagree about which components are broken. Returns false when nothing is wrong.
	 */
	static EFolioDocumentPathIssue DescribeDocumentPathIssue(const UActorComponent& Component,
		const FString& DocumentPath, FText& OutMessage);
#endif
};
