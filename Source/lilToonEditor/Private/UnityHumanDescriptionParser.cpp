#include "UnityHumanDescriptionParser.h"

#include "UnityYamlPrimitives.h"

void ParseUnityHumanDescription(const TArray<FString>& Lines, FUnityModelImportSettings& Settings)
{
	int32 DescriptionIndent = INDEX_NONE;
	FString Section;
	FString HumanName;
	FUnityHumanLimit Limit;
	FUnityHumanSkeletonBone Bone;
	bool bRow = false;
	auto Commit = [&]()
	{
		if (!bRow) { return; }
		if (Section == TEXT("human"))
		{
			if (HumanName.IsEmpty() || Settings.HumanLimits.Contains(HumanName)) { Settings.bInvalidHumanDescription = true; }
			else { Settings.HumanLimits.Add(HumanName, Limit); }
		}
		else if (Section == TEXT("skeleton"))
		{
			if (Bone.Name.IsEmpty() || Bone.Rotation.SizeSquared() < UE_SMALL_NUMBER ||
				Bone.Rotation.ContainsNaN() || Bone.Position.ContainsNaN() || Bone.Scale.ContainsNaN())
			{
				Settings.bInvalidHumanDescription = true;
			}
			else { Bone.Rotation.Normalize(); Settings.HumanSkeleton.Add(Bone); }
		}
		HumanName.Reset(); Limit = {}; Bone = {}; bRow = false;
	};
	for (const FString& Line : Lines)
	{
		FString Text = Line.TrimStartAndEnd();
		if (Text.IsEmpty()) { continue; }
		const int32 Depth = Line.Len() - Line.TrimStart().Len();
		if (Text.StartsWith(TEXT("lastHumanDescriptionAvatarSource:"))) { Settings.SourceAvatar = ParseUnityObjectRef(Text); }
		if (Text == TEXT("humanDescription:")) { DescriptionIndent = Depth; continue; }
		if (DescriptionIndent == INDEX_NONE) { continue; }
		if (Depth <= DescriptionIndent) { Commit(); Section.Reset(); DescriptionIndent = INDEX_NONE; continue; }
		if (Depth == DescriptionIndent + 2 && !Text.StartsWith(TEXT("- ")))
		{
			Commit(); Section = GetUnityScalarKey(TEXT("- ") + Text);
			FString Value;
			if (!ExtractInlineValue(Text, Section, Value)) { continue; }
			// Stretch and feet spacing are not converted, but a malformed value still marks the description invalid.
			double Unconverted = 0.0;
			double* Destination = Section == TEXT("armTwist") ? &Settings.UpperArmTwist :
				Section == TEXT("foreArmTwist") ? &Settings.LowerArmTwist :
				Section == TEXT("upperLegTwist") ? &Settings.UpperLegTwist :
				Section == TEXT("legTwist") ? &Settings.LowerLegTwist :
				(Section == TEXT("armStretch") || Section == TEXT("legStretch") || Section == TEXT("feetSpacing")) ? &Unconverted : nullptr;
			if (Destination && (!LexTryParseString(*Destination, *Value) || !FMath::IsFinite(*Destination))) { Settings.bInvalidHumanDescription = true; }
			if (Section == TEXT("hasTranslationDoF")) { Settings.bHasTranslationDoF = ParseInt64Value(Value) != 0; }
			continue;
		}
		if (Depth == DescriptionIndent + 2 && Text.RemoveFromStart(TEXT("- "))) { Commit(); bRow = true; }
		if (!bRow) { continue; }
		const FString Key = GetUnityScalarKey(TEXT("- ") + Text);
		FString Value;
		if (!ExtractInlineValue(Text, Key, Value)) { continue; }
		if (Section == TEXT("human"))
		{
			if (Key == TEXT("humanName")) { HumanName = StripUnityYamlScalar(Value); }
			else if (Key == TEXT("useDefaultValues")) { Limit.bUseDefaultValues = ParseInt64Value(Value, 1) != 0; }
			else if (Key == TEXT("modified")) { Limit.bUseDefaultValues = ParseInt64Value(Value) == 0; }
			else if (Key == TEXT("min")) { Limit.Min = ParseUnityVector3(Text, FVector::ZeroVector); }
			else if (Key == TEXT("max")) { Limit.Max = ParseUnityVector3(Text, FVector::ZeroVector); }
			else if (Key == TEXT("center") || Key == TEXT("value")) { Limit.Center = ParseUnityVector3(Text, FVector::ZeroVector); }
		}
		else if (Section == TEXT("skeleton"))
		{
			if (Key == TEXT("name")) { Bone.Name = StripUnityYamlScalar(Value); }
			else if (Key == TEXT("parentName")) { Bone.ParentName = StripUnityYamlScalar(Value); }
			else if (Key == TEXT("position")) { Bone.Position = ParseUnityVector3(Text, FVector::ZeroVector); }
			else if (Key == TEXT("scale")) { Bone.Scale = ParseUnityVector3(Text, FVector::OneVector); }
			else if (Key == TEXT("rotation"))
			{
				const FVector4 Q = ParseUnityQuaternion(Text, FVector4(0, 0, 0, 1));
				Bone.Rotation = FQuat(Q.X, Q.Y, Q.Z, Q.W);
			}
		}
	}
	Commit();
}
