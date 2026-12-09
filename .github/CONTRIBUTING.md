# コントリビューションについて / Contributing

[日本語](#日本語) · [English](#english)

## 日本語

lilToonUE-Unofficial への不具合報告、要望、Pull Request を歓迎します。lilToon の作者（lilxyzw 氏）とは無関係の非公式プロジェクトなので、このプラグインについて本家 lilToon へ問い合わせないでください。

### Issue

- 不具合と要望は [Issues](https://github.com/yeczrtu/lilToonUE-Unofficial/issues/new/choose) のテンプレートから送ってください。
- 使い方は、まず [ドキュメントサイト](https://liltoonue-docs.pages.dev/) を参照してください。
- 有償のモデルやアセットなど、再配布できないデータは添付しないでください。

### Pull Request

- 大きな変更や挙動を変える変更は、先に Issue で相談してください。相談なしの Pull Request は、方針が合わずマージできないことがあります。
- 1つの Pull Request には1つの目的だけを含めてください。
- ソースからのビルド方法は [README](../README.md#ソースからビルドue-58--59) を参照してください。UE 5.8 / 5.9 と Visual Studio 2022 の C++ ツールチェーンが必要です。
- 確認した UE バージョン、描画 API、Render Path / Composite Mode を書き、見た目が変わる場合は変更前後のスクリーンショットを添えてください。
- このリポジトリには自動テストを置いていません。テストの追加は不要です。確認した手順を説明に書いてください。

### コードとアセットの決まり

- **Unreal Engine のソースコードをコピーしないでください。** UE のライセンス（EULA）により、エンジンのコードはこのリポジトリで再配布できません。必要な処理は、エンジンのヘッダーを include して呼び出す形にしてください。
- 他のプロジェクトのコードやデータを持ち込む場合は、ライセンスが MIT License と両立することを確かめ、[ThirdPartyNotices.md](../ThirdPartyNotices.md) に追記してください。
- 有償のモデルやアセットなど、再配布できないデータを含めないでください。

### ライセンス

Pull Request を送った時点で、その内容が本プロジェクトと同じ [MIT License](../LICENSE) で提供されることに同意したものとします。

## English

Bug reports, feature requests and pull requests for lilToonUE-Unofficial are welcome. This is an unofficial project with no affiliation to lilToon's author (lilxyzw), so do not contact the lilToon project about this plugin.

### Issues

- Use the templates under [Issues](https://github.com/yeczrtu/lilToonUE-Unofficial/issues/new/choose) for bugs and feature requests.
- For usage questions, check the [documentation site](https://liltoonue-docs.pages.dev/) (Japanese) first.
- Do not attach data that may not be redistributed, such as paid models or assets.

### Pull requests

- Open an issue to discuss large changes or changes in behavior first. A pull request without prior discussion may not be merged if it does not fit the project's direction.
- Keep each pull request to a single purpose.
- See the [README](../README.en.md#building-from-source-ue-58--59) for building from source. You need UE 5.8 / 5.9 and the Visual Studio 2022 C++ toolchain.
- State the UE version, graphics API and Render Path / Composite Mode you tested, and attach before / after screenshots for visual changes.
- This repository has no automated tests, so you do not need to add any. Describe how you checked the change instead.

### Code and asset rules

- **Do not copy Unreal Engine source code.** The Unreal Engine EULA does not allow engine code to be redistributed in this repository. Include the engine headers and call the engine instead.
- When bringing in code or data from another project, check that its license is compatible with the MIT License and add it to [ThirdPartyNotices.md](../ThirdPartyNotices.md).
- Do not include data that may not be redistributed, such as paid models or assets.

### License

By submitting a pull request, you agree that your contribution is provided under the same [MIT License](../LICENSE) as this project.
