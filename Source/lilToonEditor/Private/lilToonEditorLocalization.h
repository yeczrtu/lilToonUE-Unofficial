#pragma once

#include "CoreMinimal.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"

namespace lilToon::Editor
{
/** The Japanese text when the editor runs in Japanese, the English one otherwise. */
inline FText Localize(const TCHAR* English, const TCHAR* Japanese)
{
	const bool bJapanese = FInternationalization::Get().GetCurrentLanguage()->GetTwoLetterISOLanguageName().Equals(TEXT("ja"), ESearchCase::IgnoreCase);
	return FText::FromString(bJapanese ? Japanese : English);
}
}
