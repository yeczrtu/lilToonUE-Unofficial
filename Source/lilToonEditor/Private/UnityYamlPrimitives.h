#pragma once

#include "CoreMinimal.h"
#include "UnityPackageImportContext.h"

// The same blocks as FString::ParseIntoArray(OutBlocks, TEXT("--- !u!"), true), as views into Text.
void SplitUnityYamlBlocks(FStringView Text, TArray<FStringView>& OutBlocks);
// The same lines as FString::ParseIntoArrayLines(OutLines, false), as views into Text.
void SplitUnityYamlLines(FStringView Text, TArray<FStringView>& OutLines);
/**
 * Folds YAML 1.1 continuation lines into logical lines: multi-line plain
 * scalars, single- and double-quoted scalars (with YAML line folding and the
 * escaped line break) and flow collections. A quoted scalar that spans lines is
 * re-emitted as one double-quoted scalar with the same value. A construct that
 * no more-indented line closes stays as physical lines; its first line index is
 * added to OutUnterminatedLineIndices and counted in the return value.
 */
int32 FoldUnityYamlLogicalLines(
	TArray<FString>& Lines,
	TArray<int32>* OutUnterminatedLineIndices = nullptr);
// Joined lines are appended to FoldedLines, which must outlive Lines.
int32 FoldUnityYamlLogicalLines(
	TArray<FStringView>& Lines,
	TArray<FString>& FoldedLines,
	TArray<int32>* OutUnterminatedLineIndices = nullptr);
// FString::ParseIntoArrayLines(OutLines, false) followed by FoldUnityYamlLogicalLines.
int32 SplitUnityYamlLogicalLines(
	const FString& Text,
	TArray<FString>& OutLines,
	TArray<int32>* OutUnterminatedLineIndices = nullptr);
// Older names of FoldUnityYamlLogicalLines.
void FoldUnityYamlPlainScalarLines(TArray<FString>& Lines);
void FoldUnityYamlPlainScalarLines(TArray<FStringView>& Lines, TArray<FString>& FoldedLines);

/** One "--- !u!<ClassId> &<FileId> [stripped]" document of a Unity YAML file. */
struct FUnityYamlDocument
{
	int32 ClassId = INDEX_NONE;
	int64 FileId = 0;
	bool bStripped = false;
	// The document text after its header line, as a view into the source text.
	FStringView Body;
};
void SplitUnityYamlDocuments(FStringView Text, TArray<FUnityYamlDocument>& OutDocuments);

/**
 * The value of one YAML scalar as Unity writes it: double-quoted (every YAML
 * escape), single-quoted ('' escapes) or plain (trimmed, no escapes).
 */
FString DecodeUnityYamlScalar(FStringView Text);

bool IsUnityFloatLiteral(FStringView Text);
bool TryParseUnityFloat(FStringView Text, float& OutValue);
float ParseFloatValue(FStringView Text, float DefaultValue = 0.0f);
int64 ParseInt64Value(FStringView Text, int64 DefaultValue = 0);
bool ExtractInlineValue(FStringView Line, FStringView Key, FString& OutValue);
// OutValue views Line.
bool ExtractInlineValue(FStringView Line, FStringView Key, FStringView& OutValue);
bool ExtractInlineMapValue(FStringView Line, FStringView Key, FString& OutValue);
// OutValue views Line.
bool ExtractInlineMapValue(FStringView Line, FStringView Key, FStringView& OutValue);
float ExtractInlineFloat(FStringView Line, FStringView Key, float DefaultValue = 0.0f);
FUnityObjectRefLite ParseUnityObjectRef(FStringView Line);
FVector2f ParseUnityVector2(const FString& Line, const FVector2f& DefaultValue);
FVector ParseUnityVector3(const FString& Line, const FVector& DefaultValue);
FVector4 ParseUnityQuaternion(const FString& Line, const FVector4& DefaultValue);
FLinearColor ParseUnityColor(const FString& Line);
FLinearColor ToST(const FVector2f& Scale, const FVector2f& Offset);
FString GetUnityScalarKey(const FString& Line);
FString NormalizeUnityShaderKeywordToken(FString Keyword);
void AddUnityShaderKeyword(TSet<FString>& Keywords, const FString& Keyword);
void ParseUnityShaderKeywordText(TSet<FString>& Keywords, FString Text);
FString NormalizeUnityMaterialToken(FString Token, bool bUppercase);
FString StripUnityYamlScalar(FString Value);
FString NormalizeUnityShaderPassToken(const FString& PassName);
void AddUnityDisabledShaderPass(FUnityMaterialData& Material, const FString& PassName);
void ParseUnityDisabledShaderPassText(FUnityMaterialData& Material, FString Text);
void AddUnityStringTag(FUnityMaterialData& Material, const FString& Key, const FString& Value);
bool ParseUnityStringTagLine(const FString& Line, FString& OutKey, FString& OutValue);
void ParseUnityStringTagText(FUnityMaterialData& Material, FString Text);
int64 ParseUnityBlockFileId(FStringView Block);
int32 ParseUnityArrayDataIndex(const FString& PropertyPath);
bool ParseUnityBoolValue(FStringView Line, FStringView Key, bool DefaultValue);
bool HasUnityYamlClass(FStringView Block, FStringView ClassName);

/** "<lower-case guid>:<fileID>", the identity of one Unity object. */
FString MakeUnityObjectKey(const FString& Guid, int64 FileId);
