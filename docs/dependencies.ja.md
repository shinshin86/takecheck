# 依存関係とライセンス

[English](dependencies.md) · 日本語

|依存物|参照先|ライセンス表記|
|---|---|---|
|llama.cpp、ggml、libmtmd|[7b923e60af99](https://github.com/ggml-org/llama.cpp/tree/7b923e60af99239b876f33c192b736623ab573cf)|[MIT](licenses/llama.cpp.txt)|
|nlohmann/json|[3.12.0](https://github.com/nlohmann/json/tree/v3.12.0)|[MIT](licenses/nlohmann-json.txt)|
|llama.cpp 内の Wuffs、miniaudio|上記コミットの vendor 配下|[Wuffs](licenses/wuffs.txt)、[miniaudio](licenses/miniaudio.txt)|
|同梱ハッシュ実装|同じ vendor/hash 配下|[xxHash](licenses/xxhash.txt)、[SHA-256](licenses/sha256.txt)、SHA-1 はソースに Public Domain 表記|
|Qwen3.5-4B GGUF と視覚投影モデル|[8d43d974efc4](https://huggingface.co/ggml-org/Qwen3.5-4B-GGUF/tree/8d43d974efc48399cb58957ad49c8b26bf5a109c)|配布ページの Apache-2.0 表記|

依存ソースのSHA-256は CMakeLists.txt、モデルのファイル名・サイズ・SHA-256は models.json に記載。macOS付属のAppleフレームワーク、CommonCrypto、SQLite、zlib、curlを使用します。FFmpeg、ffprobe、Node.jsはテスト用です。モデルやテスト用ツールのバイナリは同梱しません。第三者への再配布条件は配布形態が決まった時点で別途確認してください。
