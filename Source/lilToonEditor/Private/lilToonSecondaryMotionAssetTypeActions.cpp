#include "lilToonSecondaryMotionAssetTypeActions.h"

#include "ControlRigRuntimeAsset.h"
#include "Engine/SkeletalMesh.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Animation/AnimBlueprint.h"
#include "Framework/Notifications/NotificationManager.h"
#include "lilToonKawaiiPhysicsSchema.h"
#include "lilToonMaterialEditorLayout.h"
#include "lilToonSecondaryMotion.h"
#include "lilToonSecondaryMotionEditorOperations.h"
#include "Misc/MessageDialog.h"
#include "Styling/AppStyle.h"
#include "Widgets/Notifications/SNotificationList.h"

DEFINE_LOG_CATEGORY_STATIC(LoglilToonSecondaryMotion, Log, All);

namespace
{
using lilToon::Editor::MaterialEditorLayout::Localize;

TArray<UlilToonSecondaryMotionAsset*> Resolve(const TArray<TWeakObjectPtr<UlilToonSecondaryMotionAsset>>& Assets)
{
	TArray<UlilToonSecondaryMotionAsset*> Resolved;
	for (const TWeakObjectPtr<UlilToonSecondaryMotionAsset>& Asset : Assets) { if (Asset.IsValid()) { Resolved.Add(Asset.Get()); } }
	return Resolved;
}

/** Logs every message, shows warnings and errors in a dialog, and confirms success with a notification. */
void Report(const FText& Done, const TArray<TPair<FString, FlilToonSecondaryMotionOperationResult>>& Results)
{
	TArray<FString> Problems;
	int32 Succeeded = 0;
	for (const TPair<FString, FlilToonSecondaryMotionOperationResult>& Pair : Results)
	{
		Succeeded += Pair.Value.bSucceeded ? 1 : 0;
		for (const FlilToonSecondaryMotionConversionMessage& Message : Pair.Value.Messages)
		{
			const FString Line = FString::Printf(TEXT("%s: [%s] %s"), *Pair.Key, *Message.Code, *Message.Text);
			if (Message.Severity == EMessageSeverity::Info) { UE_LOG(LoglilToonSecondaryMotion, Display, TEXT("%s"), *Line); continue; }
			UE_LOG(LoglilToonSecondaryMotion, Warning, TEXT("%s"), *Line);
			Problems.Add(Line);
		}
	}
	if (!Problems.IsEmpty())
	{
		FMessageDialog::Open(EAppMsgType::Ok, FText::Format(
			Localize(TEXT("{0} of {1} asset(s) succeeded. Warnings and errors:\n\n{2}"), TEXT("{1} 件中 {0} 件が成功しました。警告とエラー:\n\n{2}")),
			FText::AsNumber(Succeeded), FText::AsNumber(Results.Num()), FText::FromString(FString::Join(Problems, TEXT("\n")))));
	}
	if (Succeeded > 0)
	{
		FNotificationInfo Info(FText::Format(Done, FText::AsNumber(Succeeded)));
		Info.ExpireDuration = 5.f;
		FSlateNotificationManager::Get().AddNotification(Info);
	}
}
}

FText FlilToonSecondaryMotionAssetTypeActions::GetName() const
{
	return NSLOCTEXT("lilToonUE", "lilToonSecondaryMotionAssetName", "lilToon Secondary Motion");
}

UClass* FlilToonSecondaryMotionAssetTypeActions::GetSupportedClass() const
{
	return UlilToonSecondaryMotionAsset::StaticClass();
}

FColor FlilToonSecondaryMotionAssetTypeActions::GetTypeColor() const
{
	return FColor(255, 170, 60);
}

uint32 FlilToonSecondaryMotionAssetTypeActions::GetCategories()
{
	return AssetCategory;
}

const TArray<FText>& FlilToonSecondaryMotionAssetTypeActions::GetSubMenus() const
{
	static const TArray<FText> SubMenus
	{
		NSLOCTEXT("lilToonUE", "lilToonAssetSubMenu", "lilToon")
	};
	return SubMenus;
}

void FlilToonSecondaryMotionAssetTypeActions::GetActions(const TArray<UObject*>& InObjects, FMenuBuilder& MenuBuilder)
{
	const TArray<TWeakObjectPtr<UlilToonSecondaryMotionAsset>> Assets = GetTypedWeakObjectPtrs<UlilToonSecondaryMotionAsset>(InObjects);
	MenuBuilder.AddMenuEntry(
		Localize(TEXT("Convert to Control Rig Dynamics"), TEXT("Control Rig Dynamics に変換")),
		Localize(
			TEXT("Rebuilds the generated Control Rig from this asset (or creates CR_ and ABP_ next to it). Asks first when the rig was edited by hand."),
			TEXT("このアセットから生成済みの Control Rig を作り直します（なければ CR_ と ABP_ を隣に作ります）。Control Rig が手で編集されている場合は、先に確認します。")),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Refresh"),
		FUIAction(FExecuteAction::CreateSP(this, &FlilToonSecondaryMotionAssetTypeActions::ExecuteConvert, Assets)));
	FString Unavailable;
	const bool bKawaiiPhysics = lilToon::KawaiiPhysics::IsAvailable(&Unavailable);
	FText KawaiiPhysicsTooltip = Localize(
		TEXT("Rebuilds the generated KawaiiPhysics AnimBP from this asset (or creates ABP_..._KawaiiPhysics next to it). Asks first when the AnimBP was edited by hand."),
		TEXT("このアセットから生成済みの KawaiiPhysics の AnimBP を作り直します（なければ ABP_..._KawaiiPhysics を隣に作ります）。AnimBP が手で編集されている場合は、先に確認します。"));
	if (!bKawaiiPhysics)
	{
		KawaiiPhysicsTooltip = FText::Format(INVTEXT("{0}\n\n{1}"), KawaiiPhysicsTooltip, FText::FromString(Unavailable));
	}
	MenuBuilder.AddMenuEntry(
		Localize(TEXT("Convert to KawaiiPhysics"), TEXT("KawaiiPhysics に変換")),
		KawaiiPhysicsTooltip,
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Refresh"),
		FUIAction(FExecuteAction::CreateSP(this, &FlilToonSecondaryMotionAssetTypeActions::ExecuteConvertToKawaiiPhysics, Assets),
			FCanExecuteAction::CreateLambda([bKawaiiPhysics]() { return bKawaiiPhysics; })));
	MenuBuilder.AddSubMenu(
		Localize(TEXT("Assign Post-Process AnimBP to Meshes"), TEXT("Post Process AnimBP をメッシュに割り当て")),
		Localize(
			TEXT("Sets a generated post-process AnimBP on every target mesh this asset moves, with the sockets they need. Asks before replacing a post-process AnimBP that was not generated."),
			TEXT("このアセットが動かす対象メッシュすべてに、生成済みの Post Process AnimBP と必要なソケットを設定します。生成物でない Post Process AnimBP を置き換える前に確認します。")),
		FNewMenuDelegate::CreateLambda([this, Assets](FMenuBuilder& SubMenu)
		{
			auto AddEntry = [this, &SubMenu, &Assets](ElilToonSecondaryMotionConverter Converter, const FText& Label)
			{
				SubMenu.AddMenuEntry(Label, FText::GetEmpty(), FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Plus"),
					FUIAction(FExecuteAction::CreateSP(this, &FlilToonSecondaryMotionAssetTypeActions::ExecuteAssign, Assets, Converter),
						FCanExecuteAction::CreateLambda([Assets, Converter]()
						{
							return Assets.ContainsByPredicate([Converter](const TWeakObjectPtr<UlilToonSecondaryMotionAsset>& Asset)
							{
								return Asset.IsValid() && !Asset->GetGeneratedPostProcess(Converter).IsNull();
							});
						})));
			};
			AddEntry(ElilToonSecondaryMotionConverter::ControlRigDynamics, Localize(TEXT("Control Rig Dynamics"), TEXT("Control Rig Dynamics")));
			AddEntry(ElilToonSecondaryMotionConverter::KawaiiPhysics, Localize(TEXT("KawaiiPhysics"), TEXT("KawaiiPhysics")));
		}),
		false,
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Plus"));
}

void FlilToonSecondaryMotionAssetTypeActions::ExecuteConvert(TArray<TWeakObjectPtr<UlilToonSecondaryMotionAsset>> Assets) const
{
	TArray<UlilToonSecondaryMotionAsset*> Targets = Resolve(Assets);
	TArray<FString> EditedRigs;
	TSet<UlilToonSecondaryMotionAsset*> Edited;
	for (UlilToonSecondaryMotionAsset* Asset : Targets)
	{
		if (const UControlRigRuntimeAsset* Rig = FindEditedSecondaryMotionControlRig(*Asset)) { EditedRigs.Add(Rig->GetName()); Edited.Add(Asset); }
	}
	if (!EditedRigs.IsEmpty())
	{
		const EAppReturnType::Type Answer = FMessageDialog::Open(EAppMsgType::YesNoCancel, FText::Format(Localize(
			TEXT("These Control Rigs were edited after they were generated:\n{0}\n\nConverting replaces their graphs and helper elements, so the edits are lost.\nYes: replace them. No: skip them. Cancel: convert nothing."),
			TEXT("次の Control Rig は生成後に編集されています:\n{0}\n\n変換するとグラフと補助要素が置き換わり、編集内容は失われます。\nはい: 置き換える　いいえ: これらを飛ばす　キャンセル: 何も変換しない")),
			FText::FromString(FString::Join(EditedRigs, TEXT("\n")))));
		if (Answer == EAppReturnType::Cancel) { return; }
		if (Answer == EAppReturnType::No) { Targets.RemoveAll([&Edited](UlilToonSecondaryMotionAsset* Asset) { return Edited.Contains(Asset); }); }
	}
	TArray<TPair<FString, FlilToonSecondaryMotionOperationResult>> Results;
	for (UlilToonSecondaryMotionAsset* Asset : Targets) { Results.Emplace(Asset->GetName(), ConvertSecondaryMotionAsset(*Asset)); }
	Report(Localize(TEXT("Converted {0} secondary motion asset(s) to Control Rig Dynamics."), TEXT("{0} 件の揺れ物アセットを Control Rig Dynamics に変換しました。")), Results);
}

void FlilToonSecondaryMotionAssetTypeActions::ExecuteConvertToKawaiiPhysics(TArray<TWeakObjectPtr<UlilToonSecondaryMotionAsset>> Assets) const
{
	TArray<UlilToonSecondaryMotionAsset*> Targets = Resolve(Assets);
	TArray<FString> EditedBlueprints;
	TSet<UlilToonSecondaryMotionAsset*> Edited;
	for (UlilToonSecondaryMotionAsset* Asset : Targets)
	{
		if (const UAnimBlueprint* Blueprint = FindEditedSecondaryMotionKawaiiPhysicsBlueprint(*Asset)) { EditedBlueprints.Add(Blueprint->GetName()); Edited.Add(Asset); }
	}
	if (!EditedBlueprints.IsEmpty())
	{
		const EAppReturnType::Type Answer = FMessageDialog::Open(EAppMsgType::YesNoCancel, FText::Format(Localize(
			TEXT("These KawaiiPhysics AnimBPs were edited after they were generated:\n{0}\n\nConverting replaces their AnimGraph, so the edits are lost.\nYes: replace them. No: skip them. Cancel: convert nothing."),
			TEXT("次の KawaiiPhysics の AnimBP は生成後に編集されています:\n{0}\n\n変換すると AnimGraph が置き換わり、編集内容は失われます。\nはい: 置き換える　いいえ: これらを飛ばす　キャンセル: 何も変換しない")),
			FText::FromString(FString::Join(EditedBlueprints, TEXT("\n")))));
		if (Answer == EAppReturnType::Cancel) { return; }
		if (Answer == EAppReturnType::No) { Targets.RemoveAll([&Edited](UlilToonSecondaryMotionAsset* Asset) { return Edited.Contains(Asset); }); }
	}
	TArray<TPair<FString, FlilToonSecondaryMotionOperationResult>> Results;
	for (UlilToonSecondaryMotionAsset* Asset : Targets) { Results.Emplace(Asset->GetName(), ConvertSecondaryMotionAssetToKawaiiPhysics(*Asset)); }
	Report(Localize(TEXT("Converted {0} secondary motion asset(s) to KawaiiPhysics."), TEXT("{0} 件の揺れ物アセットを KawaiiPhysics に変換しました。")), Results);
}

void FlilToonSecondaryMotionAssetTypeActions::ExecuteAssign(TArray<TWeakObjectPtr<UlilToonSecondaryMotionAsset>> Assets, ElilToonSecondaryMotionConverter Converter) const
{
	const TArray<UlilToonSecondaryMotionAsset*> Targets = Resolve(Assets);
	TArray<FString> Foreign;
	for (const UlilToonSecondaryMotionAsset* Asset : Targets)
	{
		for (const USkeletalMesh* Mesh : FindForeignPostProcessMeshes(*Asset, Converter))
		{
			Foreign.AddUnique(FString::Printf(TEXT("%s (%s)"), *Mesh->GetName(), *Mesh->GetPostProcessAnimBlueprint()->GetName()));
		}
	}
	bool bReplaceForeign = false;
	if (!Foreign.IsEmpty())
	{
		const EAppReturnType::Type Answer = FMessageDialog::Open(EAppMsgType::YesNoCancel, FText::Format(Localize(
			TEXT("These meshes already use a post-process AnimBP that was not generated from secondary motion:\n{0}\n\nYes: replace it. No: keep it on those meshes. Cancel: assign nothing."),
			TEXT("次のメッシュには、揺れ物から生成したものではない Post Process AnimBP が設定されています:\n{0}\n\nはい: 置き換える　いいえ: これらのメッシュはそのままにする　キャンセル: 何も割り当てない")),
			FText::FromString(FString::Join(Foreign, TEXT("\n")))));
		if (Answer == EAppReturnType::Cancel) { return; }
		bReplaceForeign = Answer == EAppReturnType::Yes;
	}
	TArray<TPair<FString, FlilToonSecondaryMotionOperationResult>> Results;
	for (UlilToonSecondaryMotionAsset* Asset : Targets) { Results.Emplace(Asset->GetName(), AssignSecondaryMotionAsset(*Asset, bReplaceForeign, Converter)); }
	Report(Localize(TEXT("Assigned secondary motion from {0} asset(s) to their meshes."), TEXT("{0} 件の揺れ物アセットをメッシュに割り当てました。")), Results);
}
