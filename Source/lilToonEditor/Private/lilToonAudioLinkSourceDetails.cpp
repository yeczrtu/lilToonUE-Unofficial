#include "lilToonAudioLinkSourceDetails.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/Text/STextBlock.h"
#include "lilToonAudioLinkSource.h"

TSharedRef<IDetailCustomization> FlilToonAudioLinkSourceDetails::MakeInstance()
{
	return MakeShared<FlilToonAudioLinkSourceDetails>();
}

void FlilToonAudioLinkSourceDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailBuilder.GetObjectsBeingCustomized(Objects);
	if (Objects.Num() != 1) return;
	TWeakObjectPtr<AlilToonAudioLinkSource> Source = Cast<AlilToonAudioLinkSource>(Objects[0].Get());
	if (!Source.IsValid()) return;
	DetailBuilder.HideProperty(GET_MEMBER_NAME_CHECKED(AlilToonAudioLinkSource, BandValues));
	IDetailCategoryBuilder& Category = DetailBuilder.EditCategory(TEXT("lilToon|AudioLink"));
	const FText Labels[] = {
		NSLOCTEXT("lilToonUE", "AudioLinkBass", "Bass"),
		NSLOCTEXT("lilToonUE", "AudioLinkLowMid", "Low Mid"),
		NSLOCTEXT("lilToonUE", "AudioLinkHighMid", "High Mid"),
		NSLOCTEXT("lilToonUE", "AudioLinkTreble", "Treble")
	};
	for (int32 Band = 0; Band < 4; ++Band)
	{
		Category.AddCustomRow(Labels[Band])
		.NameContent()[SNew(STextBlock).Text(Labels[Band]).Font(IDetailLayoutBuilder::GetDetailFont())]
		.ValueContent().MinDesiredWidth(160)
		[
			SNew(SProgressBar).Percent_Lambda([Source, Band]() -> TOptional<float>
			{
				return Source.IsValid() ? FMath::Clamp(static_cast<float>(Source->BandValues[Band]), 0.0f, 1.0f) : 0.0f;
			})
		];
	}
}
