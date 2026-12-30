# Dependencies and licenses

English · [日本語](dependencies.ja.md)

| Component | Pinned source | License or notice |
|---|---|---|
| llama.cpp, ggml, libmtmd | [7b923e60af99](https://github.com/ggml-org/llama.cpp/tree/7b923e60af99239b876f33c192b736623ab573cf) | [MIT](licenses/llama.cpp.txt) |
| nlohmann/json | [3.12.0](https://github.com/nlohmann/json/tree/v3.12.0) | [MIT](licenses/nlohmann-json.txt) |
| Wuffs and miniaudio | `vendor/` in the llama.cpp revision above | [Wuffs](licenses/wuffs.txt), [miniaudio](licenses/miniaudio.txt) |
| Bundled hash implementations | `vendor/hash/` in the same revision | [xxHash](licenses/xxhash.txt), [SHA-256](licenses/sha256.txt). The SHA-1 source carries a public domain notice. |
| Qwen3.5-4B GGUF and vision projector | [8d43d974efc4](https://huggingface.co/ggml-org/Qwen3.5-4B-GGUF/tree/8d43d974efc48399cb58957ad49c8b26bf5a109c) | The model page lists Apache-2.0. |

`CMakeLists.txt` records SHA-256 digests for the source archives. `models.json` lists the model filenames, sizes and SHA-256 digests.

TakeCheck uses Apple frameworks, CommonCrypto, SQLite, zlib and curl on macOS. Tests use FFmpeg, ffprobe and Node.js. The package excludes model weights and test tool binaries. Check the terms for each component before redistributing a build.
