<div align="center">

# lilToonUE-Unofficial

Unity 向けトゥーンシェーダー [lilToon](https://github.com/lilxyzw/lilToon) を Unreal Engine 5 で再現する非公式プラグイン

[![Unreal Engine 5.8 | 5.9](https://img.shields.io/badge/Unreal%20Engine-5.8%20%7C%205.9-313131?logo=unrealengine&logoColor=white)](#動作環境)
[![lilToon 2.3.4](https://img.shields.io/badge/lilToon-2.3.4-EC6A9B)](https://github.com/lilxyzw/lilToon)
[![Version 2.0.0-preview](https://img.shields.io/badge/version-2.0.0--preview-blue)](https://github.com/yeczrtu/lilToonUE-Unofficial/tree/Overhaul)
[![License: MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)

[**安定版 1.x**](https://github.com/yeczrtu/lilToonUE-Unofficial/tree/main) · [**1.x のドキュメント**](https://liltoonue-docs.pages.dev/) · [**不具合報告**](https://github.com/yeczrtu/lilToonUE-Unofficial/issues) · [**English**](README.en.md)

</div>

lilToon 2.3.4（Unity 2022.3）のキャラクター向けの基本機能だけを、できるだけ軽く Unreal Engine 5 で描きます。

> [!NOTE]
> ここは開発中の **2.0.0-preview**（`Overhaul` ブランチ）です。安定版は [1.x（`main` ブランチ）](https://github.com/yeczrtu/lilToonUE-Unofficial/tree/main)で、[Releases](https://github.com/yeczrtu/lilToonUE-Unofficial/releases) の ZIP と[ドキュメントサイト](https://liltoonue-docs.pages.dev/)も 1.x のものです。

> [!IMPORTANT]
> - lilToon の作者（lilxyzw 氏）とは無関係の非公式プロジェクトです。本家へ問い合わせないでください。
> - 1.x のアセットとは互換性がありません。元の `.unitypackage` から再インポートしてください。
> - インポートするモデルやアセットの利用可否は、各データの利用規約に従ってください。

## 1.x との違い

| | 1.x | 2.0.0-preview |
|---|---|---|
| 目的 | lilToon の表現を広く再現する | キャラクターの基本機能を軽く描く |
| 描画 | 専用コンポーネントと専用バッファに描き、UE の画面に合成 | 標準コンポーネントのまま、色だけを UE の画面に直接描く |
| マテリアル | 専用の lilToon Material Instance とエディター | 普通の Material Instance |
| 取り込み | `.unitypackage` と `.pmx`。アニメーション・揺れ物・シーンも変換 | `.unitypackage` のキャラクターだけ |
| 専用ポストプロセス・トーンマッパー | あり | なし（UE 標準のものを使う） |

ファーや宝石、屈折、揺れ物、専用ポストプロセスなどが必要な場合は、1.x を使ってください。

### 描画時間

lilToon の描画にかかる GPU 時間です。

| 条件 | 1.x | 2.0.0-preview |
|---|---:|---:|
| 1 体、影なし | 1.00 ms | **0.16 ms** |
| 1 体、CSM の影 | 1.49 ms | **0.16 ms** |
| 1 体、VSM の影 | 1.60 ms | **0.16 ms** |
| 1 体、追加ライト 8 個 | 2.37 ms | **0.18 ms** |
| 3 体、影なし | 2.24 ms | **0.26 ms** |
| 3 体、CSM の影 | 3.73 ms | **0.27 ms** |

UE が描く深度・影・ライティングなども含めると、キャラクター 1 体で増える GPU 時間は 0.40〜0.57 ms です（1.x は約 1.1〜1.8 ms）。

<sub>GeForce RTX 3070、1920×1080、UE 5.8、アンチエイリアスなし、9 フレームの中央値。1.x は 1.0.1 に修正 1 件を加えた `main`（8b0359c）。アバターやマテリアルの数で変わります。</sub>

## 仕組み

キャラクターは標準の Skeletal Mesh / Static Mesh コンポーネントのままです。UE には「黒い Unlit のメッシュ」として深度・速度・影を描かせ、その上からプラグインが色だけを塗ります。専用の全画面バッファは使いません（FakeShadow があるときだけ、その範囲の画面をコピーします）。Lumen・SSR・被写界深度・モーションブラー・TSR からは、最初から普通のメッシュとして見えます。

## 描けるもの

- メインカラー（色調補正・グラデーション）、1〜3 影、影の色テクスチャとマスク
- 輪郭線（幅マスク・ベクター・頂点カラー）、リムライト、MatCap、発光、ノーマルマップ（いずれも 1 枚目）
- 不透明・カットアウト・半透明、アルファマスク
- FakeShadow（前髪の影）と、ステンシルによる髪越しの目
- UE のディレクショナルライト（CSM / VSM の影を受ける）、ポイント・スポット・レクトライト（ビューごとに最大 8 個。影は VSM のみ）、Sky Light、Lumen GI、フォグ
- シーンの露出への追従と、UE のトーンマッパーで色がくすまないようにする補正

## 描かないもの

- **レイヤー**：メインカラー・ノーマルマップ・MatCap・発光の 2 枚目以降
- **質感**：反射・スペキュラ・異方性反射、逆光ライト、リムシェード、ラメ、MatCap 用のノーマルマップ、発光のグラデーション、影色の LUT
- **特殊な描画**：ファー、宝石、屈折、2 パスの半透明、ディザー、ディゾルブ、視差、テッセレーション、距離フェード
- **その他**：AudioLink、ID マスク、UDIM Discard

使っているマテリアルは、その効果を除いて取り込みます。何を除いたかは Import Report（`DA_<パッケージ名>_ImportReport`）の **Materials > Dropped Features** で確認できます。

## 動作環境

- **Unreal Engine**: 5.8 / 5.9（5.8.4、5.9.0 で確認。パッケージ化したゲームでの表示は 5.8 のみ確認）
- **OS / 描画 API**: Windows 64-bit、DirectX 12（SM6）
- **ビルド**: Visual Studio 2022 C++ ツールチェーン（ビルド済みパッケージはまだありません）

## インストール

### ソースからビルド（UE 5.8 / 5.9）

```powershell
cd <プロジェクト>\Plugins
git clone -b Overhaul https://github.com/yeczrtu/lilToonUE-Unofficial.git lilToonUE
```

C++ プロジェクトでは `<プロジェクト名>Editor` をビルドし、Blueprint プロジェクトでは起動時の確認で **はい** を選びます。

### 1.x から移る

1.x とはプラグイン名が同じなので、1 つのプロジェクトに両方は入れられません。プロジェクトのコピーを用意し、`Plugins\lilToonUE` フォルダーを置き換えてから、キャラクターを取り込み直してください。

## 使い方

### `.unitypackage` を取り込む

Content Browser へファイルをドラッグ＆ドロップすると、メッシュ・テクスチャ・マテリアル・Prefab ごとの Blueprint を生成します。`BP_<Prefab名>` をレベルに配置し、Directional Light を置いて確認してください。初期ポーズとブレンドシェイプは、Blueprint に割り当てた Animation Blueprint が再現します。

取り込みの対象はキャラクターだけです。アニメーション、Animator、揺れ物、パーティクル、シーン、lilToon 以外のシェーダーの機能は変換しません（lilToon 以外のマテリアルは基本の色とテクスチャだけになります）。

マテリアルが参照するシェーダーがパッケージにないときは、**Project Settings > Plugins > lilToon Import** で Unity プロジェクトのフォルダーを指定してください。

### マテリアルを調整する

生成されるのは普通の Material Instance です（親は `M_lilToon`）。値はそのまま編集でき、子の Material Instance、Dynamic Material Instance、Sequencer からも動かせます。

- 機能のオン・オフは `Use…` のスイッチです。オフの機能はシェーダーに含まれません。
- 描画順（Queue）、合成、ステンシル、輪郭線の有無は、グループ **10 - Render State** にあります。輪郭線は `OutlineState` の **Enabled** を 1 にすると出ます。

### 見え方を調整する

**Project Settings > Plugins > lilToon** で、プロジェクト全体の見え方を変えられます。同じ値はコンソール変数でも変えられます。

| 設定 | 既定値 | 効果 | コンソール変数 |
|---|---:|---|---|
| White Intensity | 3.5 | 白の明るさ。上げると白がより白くなり、ブルームも強くなる | `r.lilToon.Look.WhiteIntensity` |
| Punch | 0.5 | 暗い色の締まり。0 で元の色のまま | `r.lilToon.Look.Punch` |
| Vibrance | 0.2 | 彩度の持ち上げ | `r.lilToon.Look.Vibrance` |
| Exposure Follow | 1 | カメラの露出への追従。0 で露出によらず同じ色 | `r.lilToon.Look.ExposureFollow` |
| Reference Illuminance | 3.14 lux | 色が元のとおりに見える照度。物理単位の明るさで照らすシーンでは上げる | `r.lilToon.ReferenceIlluminance` |
| Max Local Lights | 8 | ビューごとの追加ライトの上限 | `r.lilToon.MaxLocalLights` |
| Cascade Shadow Bias | 1 | CSM の影を受けるときのバイアス | `r.lilToon.ShadowBias` |
| Virtual Shadow Map Pages | オン | VSM の影を細かく受ける。オフにすると軽くなるが、影が粗くなるか出なくなる | `r.lilToon.ShadowPages` |

## 既知の制限

- DirectX 11、モバイル、MSAA では描きません（キャラクターが黒いままになります）。
- 対応するのは Skeletal Mesh と Static Mesh（インスタンスを含む）です。Nanite を有効にしたメッシュには対応していません。
- Unity の Built-in Render Pipeline 相当の見え方だけです。Gamma カラースペースのプロジェクトも Linear として取り込みます。
- 半透明はシーンの明るさのまま混ざるので、Unity とは濃さが少し変わります。
- 輪郭線と、ステンシルで抜く髪は、Lumen や SSR が読む深度に入りません。
- MatCap とリムライトは、主光源にだけ反応します。
- ハードウェアレイトレースの反射には、メインカラーだけの簡易表示で映ります。
- Unity で最後のサブメッシュに重ねる追加マテリアルは、1 枚目だけを Overlay Material として描きます。

## 不具合の報告

[GitHub Issues](https://github.com/yeczrtu/lilToonUE-Unofficial/issues) へ報告してください（本家 lilToon へは報告しないでください）。プラグインのバージョンには `Overhaul` ブランチであることとコミットを書き、UE のバージョン、影の方式（CSM / VSM）、再現手順を添えてください。

> [!CAUTION]
> 有償のモデルやアセットなど、再配布できないデータは添付しないでください。

Pull Request も歓迎します。送る前に [CONTRIBUTING](.github/CONTRIBUTING.md) を読んでください。

## 開発履歴について

このリポジトリは、非公開の開発用リポジトリの公開時点のスナップショットを、新規リポジトリとして公開したものです。開発用リポジトリの履歴には公開できない内容が含まれていたため、それらを完全に排除したうえでスナップショットを作成しており、このリポジトリのファイルにもコミット履歴にも一切含まれていません。そのため、コミット履歴は公開時点から始まっています。

## ライセンス

本体は [MIT License](LICENSE) です。同梱・参照しているサードパーティ製コンポーネントのライセンスは [ThirdPartyNotices.md](ThirdPartyNotices.md) を参照してください。

lilToon は lilxyzw 氏の著作物です。Unity は Unity Technologies の、Unreal Engine は Epic Games, Inc. の商標または登録商標です。
