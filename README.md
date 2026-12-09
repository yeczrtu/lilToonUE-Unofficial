<div align="center">

# lilToonUE-Unofficial

Unity 向けトゥーンシェーダー [lilToon](https://github.com/lilxyzw/lilToon) を Unreal Engine 5 で再現する非公式プラグイン

[![Unreal Engine 5.8 | 5.9](https://img.shields.io/badge/Unreal%20Engine-5.8%20%7C%205.9-313131?logo=unrealengine&logoColor=white)](#動作環境)
[![lilToon 2.3.4](https://img.shields.io/badge/lilToon-2.3.4-EC6A9B)](https://github.com/lilxyzw/lilToon)
[![Version 1.0.0](https://img.shields.io/badge/version-1.0.0-blue)](https://github.com/yeczrtu/lilToonUE-Unofficial/releases)
[![License: MIT](https://img.shields.io/badge/license-MIT-green)](LICENSE)

[**ドキュメント**](https://liltoonue-docs.pages.dev/) · [**ダウンロード**](https://github.com/yeczrtu/lilToonUE-Unofficial/releases) · [**不具合報告**](https://github.com/yeczrtu/lilToonUE-Unofficial/issues) · [**English**](README.en.md)

</div>

lilToon 2.3.4（Unity 2022.3）のシェーダー表現を、専用レンダラーで Unreal Engine 5 上に再現します。

> [!IMPORTANT]
> - lilToon の作者（lilxyzw 氏）とは無関係の非公式プロジェクトです。本家へ問い合わせないでください。
> - バージョン間の互換性や移行処理はありません。更新時は元データから再インポートしてください。
> - インポートするモデルやアセットの利用可否は、各データの利用規約に従ってください。

## 主な機能

- **専用レンダラー** — 影、リムライト、MatCap、輪郭線、ファー、宝石、屈折などを再現（Built-in / URP / HDRP 切替対応）。
- **UE5 との統合** — TAA / TSR、モーションブラー、Lumen、シャドウマップ（CSM / VSM）、レイトレース影、MegaLights に対応。Static Mesh / Nanite / モバイル向けには UE 標準マテリアルへフォールバック。
- **専用ポストプロセス・トーンマッパー** — `lilToon Post Process Volume`（基準照度調整、カラーグレーディング、パラ、グロー、ライトラップ、ディフュージョン、ボケ、AO / キャビティ）とシーン全体の SDR トーンマッパー（Win64）。
- **`.unitypackage` / `.pmx` の直接インポート** — Unity なしでメッシュ・テクスチャ・マテリアル・Prefab・Scene・アニメーション・揺れ物などを変換。他トゥーンシェーダーからの近似変換や専用マテリアルエディター（日 / 英）も同梱。

## 動作環境

- **Unreal Engine**: 5.8 / 5.9（5.8.2〜5.8.4、5.9.0 で確認）
- **OS**: Windows 64-bit（Android arm64 / Vulkan は実験対応）
- **描画 API**: DirectX 12（SM6）または DirectX 11（SM5）。レイトレース影・AO は DX12 + ハードウェア RT が必要
- **ソースからビルドする場合**: Visual Studio 2022 C++ ツールチェーン

## インストール

### ビルド済みパッケージ（UE 5.8 / 5.9、Win64）

1. [Releases](https://github.com/yeczrtu/lilToonUE-Unofficial/releases) から、使う UE のバージョンに合った ZIP（`-UE5.8-Win64.zip` または `-UE5.9-Win64.zip`）をダウンロードします。
2. `<プロジェクト>\Plugins\lilToonUE\lilToonUE.uplugin` となるように展開します。
3. エディターを起動し、**Edit > Plugins** で有効になっていることを確認します。

### ソースからビルド（UE 5.8 / 5.9）

```powershell
cd <プロジェクト>\Plugins
git clone https://github.com/yeczrtu/lilToonUE-Unofficial.git lilToonUE
```

C++ プロジェクトでは `<プロジェクト名>Editor` をビルドし、Blueprint プロジェクトでは起動時の確認で **はい** を選びます。

## クイックスタート

### マテリアルを設定する

1. Content Browser で **lilToon > lilToon Material Instance** を作成します。
2. **lilToon Skeletal Mesh Actor**（または `lilToonSkeletalMeshComponent` / `lilToonStaticMeshComponent`）のスロットへ割り当てます。
3. レベルに Directional Light を置いて確認します。

> [!WARNING]
> スロットには `lilToon Material Instance` 自体を割り当ててください。子 Material Instance や Dynamic Material Instance を割り当てると UE 標準マテリアルで描画されます。Actor ごとに上書きするには **Create Dynamic Material Override** を使います。

### `.unitypackage` / `.pmx` を取り込む

Content Browser へファイルをドラッグ＆ドロップするとアセットを生成します。生成された `BP_<Prefab名>` をレベルに配置して確認してください。

## 既知の制限

- UE 5.8 / 5.9 以外のバージョンでは動作しません。
- 本家 lilToon との完全一致は保証しません（半透明、屈折、宝石、ファー、AudioLink、複雑な輪郭線などは比較継続中）。
- TAA / TSR・モーションブラー対応は、Scene Integrated の Opaque / Cutout のみです。
- Lumen Scene への遮蔽物・反射光源登録、デカール統合には対応していません。
- SingleLayerWater には対応していません。
- Android は実験対応です（Vulkan Mobile は UE 標準マテリアル描画、レイトレース影・ファー・テッセレーション・トーンマッパー切替は非対応、UE 5.9 は未確認）。

## ドキュメント

- **使い方・設定ガイド**: [ドキュメントサイト](https://liltoonue-docs.pages.dev/)

## 不具合の報告

[GitHub Issues](https://github.com/yeczrtu/lilToonUE-Unofficial/issues) へ報告してください（本家 lilToon へは報告しないでください）。UE とプラグインのバージョン、描画 API、Render Path / Composite Mode、再現手順を添えてください。

> [!CAUTION]
> 有償のモデルやアセットなど、再配布できないデータは添付しないでください。

Pull Request も歓迎します。送る前に [CONTRIBUTING](.github/CONTRIBUTING.md) を読んでください。

## 開発履歴について

このリポジトリは、非公開の開発用リポジトリの公開時点のスナップショットを、新規リポジトリとして公開したものです。開発用リポジトリの履歴には公開できない内容が含まれていたため、それらを完全に排除したうえでスナップショットを作成しており、このリポジトリのファイルにもコミット履歴にも一切含まれていません。そのため、コミット履歴は公開時点から始まっています。

## ライセンス

本体は [MIT License](LICENSE) です。同梱・参照しているサードパーティ製コンポーネントのライセンスは [ThirdPartyNotices.md](ThirdPartyNotices.md) を参照してください。

lilToon は lilxyzw 氏の著作物です。Unity は Unity Technologies の、Unreal Engine は Epic Games, Inc. の商標または登録商標です。
