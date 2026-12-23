<div align="center">

# lilToonUE-Unofficial

Unity 向けトゥーンシェーダー [lilToon](https://github.com/lilxyzw/lilToon) を Unreal Engine 5 で再現する非公式プラグイン

[![Unreal Engine 5.8 | 5.9](https://img.shields.io/badge/Unreal%20Engine-5.8%20%7C%205.9-313131?logo=unrealengine&logoColor=white)](#動作環境)
[![lilToon 2.3.4](https://img.shields.io/badge/lilToon-2.3.4-EC6A9B)](https://github.com/lilxyzw/lilToon)
[![Version 2.0.0-preview](https://img.shields.io/badge/version-2.0.0--preview-blue)](https://github.com/yeczrtu/lilToonUE-Unofficial/releases)
[![License: MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)

[**ドキュメント**](https://liltoonue-docs.pages.dev/) · [**ダウンロード**](https://github.com/yeczrtu/lilToonUE-Unofficial/releases) · [**不具合報告**](https://github.com/yeczrtu/lilToonUE-Unofficial/issues) · [**English**](README.en.md)

</div>

lilToon 2.3.4（Unity 2022.3）のキャラクター向けの基本機能だけを、できるだけ軽く Unreal Engine 5 で描きます。

> [!IMPORTANT]
> - lilToon の作者（lilxyzw 氏）とは無関係の非公式プロジェクトです。本家へ問い合わせないでください。
> - 1.x のアセットとは互換性がありません。更新時は元データから再インポートしてください。
> - インポートするモデルやアセットの利用可否は、各データの利用規約に従ってください。

## 仕組み

キャラクターは標準の Skeletal Mesh / Static Mesh コンポーネントのままです。UE には「黒い Unlit のメッシュ」として深度・速度・影を描かせ、その上からプラグインが色だけを 1 パスで塗ります。専用の全画面バッファは使いません。Lumen・SSR・被写界深度・モーションブラー・TSR からは、最初から普通のメッシュとして見えます。

## 描けるもの

- メインカラー（色調補正・グラデーション）、1〜3 影、影の色テクスチャとマスク
- 輪郭線（幅マスク・ベクター・頂点カラー）、リムライト、MatCap、発光、ノーマルマップ（いずれも 1 枚目）
- 不透明・カットアウト・半透明、アルファマスク
- FakeShadow（前髪の影）と、ステンシルによる髪越しの目
- UE のディレクショナルライト（CSM / VSM の影を受ける）、ポイント・スポット・レクトライト（ビューごとに最大 8 個。影は VSM のみ）、Sky Light、Lumen GI、フォグ
- シーンの露出への追従と、UE のトーンマッパーで色がくすまないようにする補正

## 描かないもの

2nd / 3rd レイヤー、2 枚目のノーマル・MatCap・発光、反射・スペキュラ、逆光ライト、リムシェード、ファー、宝石、屈折、AudioLink、ラメ、ディゾルブ、視差、ID マスク、UDIM Discard、テッセレーション、距離フェード。使っているマテリアルは、その効果を除いて取り込み、Import Report に一覧を残します。

## 動作環境

- **Unreal Engine**: 5.8 / 5.9
- **OS / 描画 API**: Windows 64-bit、DirectX 12（SM6）
- **ソースからビルドする場合**: Visual Studio 2022 C++ ツールチェーン

## インストール

```powershell
cd <プロジェクト>\Plugins
git clone -b Overhaul https://github.com/yeczrtu/lilToonUE-Unofficial.git lilToonUE
```

C++ プロジェクトでは `<プロジェクト名>Editor` をビルドし、Blueprint プロジェクトでは起動時の確認で **はい** を選びます。

## 使い方

### `.unitypackage` を取り込む

Content Browser へファイルをドラッグ＆ドロップすると、メッシュ・テクスチャ・マテリアル・Prefab ごとの Blueprint を生成します。`BP_<Prefab名>` をレベルに配置して確認してください。初期ポーズとブレンドシェイプは、Blueprint に割り当てた Animation Blueprint が再現します。

取り込みの対象はキャラクターだけです。アニメーション、Animator、揺れ物、パーティクル、シーン、lilToon 以外のシェーダーの機能は変換しません（lilToon 以外のマテリアルは基本の色とテクスチャだけになります）。

マテリアルが参照するシェーダーがパッケージにないときは、**Project Settings > Plugins > lilToon Import** で Unity プロジェクトのフォルダーを指定してください。

### マテリアルを調整する

生成されるのは普通の Material Instance です（親は `M_lilToon`）。値はそのまま編集でき、子の Material Instance、Dynamic Material Instance、Sequencer からも動かせます。機能のオン・オフは `Use…` のスイッチで、オフの機能はシェーダーに含まれません。

### 見え方を調整する

**Project Settings > Plugins > lilToon** に、白の明るさ、コントラスト、彩度、露出への追従、基準の照度（既定は 3.14 lux。物理単位の明るさで照らすシーンでは上げてください）があります。

## 既知の制限

- MSAA とモバイル、DirectX 11 では描きません（黒いままになります）。
- 半透明はシーンの明るさのまま混ざるので、Unity とは濃さが少し変わります。
- 輪郭線と、ステンシルで抜く髪は、Lumen や SSR が読む深度に入りません。
- MatCap とリムライトは、主光源にだけ反応します。
- ハードウェアレイトレースの反射には、メインカラーだけの簡易表示で映ります。
- Unity で最後のサブメッシュに重ねる追加マテリアルは、1 枚目だけを Overlay Material として描きます。

## 不具合の報告

[GitHub Issues](https://github.com/yeczrtu/lilToonUE-Unofficial/issues) へ報告してください（本家 lilToon へは報告しないでください）。UE とプラグインのバージョン、影の方式（CSM / VSM）、再現手順を添えてください。

> [!CAUTION]
> 有償のモデルやアセットなど、再配布できないデータは添付しないでください。

Pull Request も歓迎します。送る前に [CONTRIBUTING](.github/CONTRIBUTING.md) を読んでください。

## 開発履歴について

このリポジトリは、非公開の開発用リポジトリの公開時点のスナップショットを、新規リポジトリとして公開したものです。開発用リポジトリの履歴には公開できない内容が含まれていたため、それらを完全に排除したうえでスナップショットを作成しており、このリポジトリのファイルにもコミット履歴にも一切含まれていません。そのため、コミット履歴は公開時点から始まっています。

## ライセンス

本体は [MIT License](LICENSE) です。同梱・参照しているサードパーティ製コンポーネントのライセンスは [ThirdPartyNotices.md](ThirdPartyNotices.md) を参照してください。

lilToon は lilxyzw 氏の著作物です。Unity は Unity Technologies の、Unreal Engine は Epic Games, Inc. の商標または登録商標です。
