# TakeCheck

[English](README.md) · 日本語

TakeCheck は、Apple Silicon 搭載の Mac で動画を確認するためのコマンドラインツールです。被写体が向きを変えた場面を探したり、カットの前後を見比べたり、指示どおりの動きかを確認したりできます。判定の根拠になったコマは、番号を指定して原寸で取り出せます。

macOS 15 以降で、H.264 と HEVC の SDR 動画に対応しています。フレームの抽出と動きの追跡には、モデルのダウンロードは不要です。映像の説明や指示の確認には、同じ Mac 上で Qwen3.5-4B を使います。説明と判定理由は日本語で出力します。指示は短い日本語の文に分けると、条件ごとに結果を確認できます。

|やりたいこと|コマンド|モデル|
|---|---|---|
|動画全体から動きを探す|`scan`|不要|
|コマ番号と時刻付きで画像を並べる|`scan --track`|不要|
|原寸の画像を取り出す|`frame` または `frames`|不要|
|短い区間の動きを詳しく調べる|`scan --range`|不要|
|1コマや一連の動作を説明する|`describe` または `analyze`|必要|
|指示を確認し、保留になった条件を調べ直す|`verify --auto`|必要|

## ビルドしてサンプル動画を試す

Apple の Command Line Tools と CMake 3.25 以降を用意します。初回の構成で、ビルドに必要なライブラリの指定バージョンを取得します。テストには Node.js 22 以降、libx264 と libx265 を含む FFmpeg、ffprobe も必要です。

```sh
git clone https://github.com/shinshin86/takecheck.git
cd takecheck
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64
cmake --build build --parallel 8
ctest --test-dir build --output-on-failure
./build/takecheck doctor --json
./build/takecheck info fixtures/turn.mp4 --json
./build/takecheck overview fixtures/turn.mp4 --json
```

CTest が `fixtures/` にサンプル動画と指示書を生成します。最後のコマンドが返す `data.path` の画像を開いてください。番号入りの動画では、74番と75番の間で背景が赤から青に変わります。次のコマンドで2枚を並べて確認できます。

```sh
./build/takecheck diff fixtures/turn.mp4 74 75 --out ./report --json
```

テストを省く場合は、CMake の構成時に `-DBUILD_TESTING=OFF` を追加し、`ctest` を実行せずに手元の動画で試してください。Node.js、FFmpeg、ffprobe はテストや開発用スクリプトで使います。モデルを使わない構成にするには `-DTAKECHECK_AI=OFF` を追加します。

### 別のプロジェクトで使う

ビルドした `takecheck` は作業ディレクトリを変えても実行できます。実行ファイル、モデルの情報、依存ライブラリのライセンスをまとめるには、次のコマンドを使います。

```sh
cmake --install build --component TakeCheck --prefix "$PWD/build/package"
export PATH="$PWD/build/package/bin:$PATH"
takecheck doctor --json
```

別のディレクトリに移動しても、同じユーザーの既定の保存先を使います。モデルを独自の場所に導入した場合は、移動する前に `TAKECHECK_HOME` をその保存先の絶対パスに設定してください。モデルを再取得せずに使えます。

## 原寸フレームの取得

表示順で最初のコマを0番とします。`doctor` の `data.frame_extraction_available` が `true` なら、モデルを導入する前でもフレームを抽出できます。一覧の各画像の下にある番号を指定すると、同じコマを原寸で取り出せます。

```sh
./build/takecheck frame fixtures/turn.mp4 121 --out ./report --json
./build/takecheck frame fixtures/turn.mp4 --time 4.84 --json
./build/takecheck frames fixtures/turn.mp4 --range 80:120 --out ./report --json
./build/takecheck keyframes fixtures/turn.mp4 --json
./build/takecheck diff fixtures/turn.mp4 74 75 --json
./build/takecheck scan fixtures/turn.mp4 --json
```

時刻は最初に表示されるコマからの秒数で、小数9桁まで指定できます。範囲は両端を含めて240コマまでです。上の例では、毎秒25コマのサンプル動画から、121番と4.84秒のどちらを指定しても同じ画像を取り出せます。差分量は画面の変化を表します。採否は原寸の画像で判断してください。

## 動画全体から動きを探す

`scan` は動画全体から、近くの模様が同じ向きに動く区間を探します。人物以外の動きも対象です。モデルの導入は不要です。

```sh
./build/takecheck scan scene.mp4 --json
```

`data.regions` に、移動量と対応点の数から選んだ最大24区間を開始順に返します。たとえば、物が右へ進んでから左に戻ると、往路と復路が別々に出ることがあります。

|項目|読み方|
|---|---|
|`frames` / `interval_s`|動き始め、速度が最大の時点、終わりの3コマと、区間の開始・終了時刻（秒）|
|`direction`|背景を基準にした主な向き。背景を追えない場合は画面上の向き|
|`screen_delta` / `relative_delta`|画面上の移動量と、背景の移動・回転・拡大縮小を差し引いた移動量。背景を追えない場合は後者が `null`|
|`start` / `end` / `path`|動いている領域の中心の始点、終点、途中の位置を含む最大10個の `[コマ番号, [横位置, 縦位置]]`|
|`steps` / `support`|動きを追えた回数と、移動方向がそろった画像パッチの延べ数|

位置は表示した画像の左上を原点とし、幅と高さをそれぞれ1とします。右と下が正です。カメラが被写体を追っていると、画面上ではほぼ止まっていても、背景に対しては動いていることがあります。

96×54に縮小した画像で模様を照合するため、小さな動きや短い動きを見落とすことがあります。水面や影も拾います。物が変形したり一部が隠れたりすると、追える模様が変わり、領域の中心と模様の移動方向がずれることがあります。物体の名前や同一性はこの結果だけでは分かりません。空の配列でも静止しているとは限りません。

## 短い動画を見比べる

まず `scan --track` で、動きの前後を並べた画像を作ります。モデルの導入は不要です。`data.overview` の画像でコマ番号と時刻を確認し、気になる部分だけ原寸で取り出せます。

```sh
./build/takecheck scan fixtures/turn.mp4 --track --out ./report --json
```

全コマの明るさや色、背景の動きを測ります。顔の角度、体の関節、手指の位置は Apple Vision で約0.32秒おきに調べます。長い動画では間隔を広げます。初回は Vision の準備に時間がかかることがあります。

- `data.events` に顔の向きや手の動き、画面が大きく変わった箇所をコマ番号と時刻付きで記録します。カメラの動きも含むため、接触や衝突を確かめるときは画像を見てください。
- `data.keyframes` が一覧に使った最大9コマです。`data.sampled_frames` は Vision で調べたコマです。`data.complete` は予定したコマの処理が終わったかを表します。全員や全動作を検出できたかは表しません。
- `--out` で書き出した `data.tracking_path` の JSON には、`samples` に各コマの検出結果が入ります。関節は画面左上を原点とする `[横位置, 縦位置, 信頼度]` で、幅と高さをそれぞれ1とします。体と手の番号は対応が途切れると振り直します。`wrist_links` は手首の位置が連続して一致した体と手の組です。

顔の向きの判定は画面内の顔が1〜2人で、位置や角度を安定して測れる場合に限ります。手は1コマ最大4つです。重なり、短い仕草、画面外の動きは見落とすことがあります。

## 短い区間の動きを調べる

動いた位置や急な変化を探すときは `scan --range` を使います。モデルの導入は不要です。指定した範囲の全コマを縮小して比較し、`data.keyframes` に確認候補の番号を返します。範囲は両端を含めて最大240コマです。

```sh
./build/takecheck scan fixtures/turn.mp4 --range 60:89 --json
```

`data.motion.vectors` には、隣り合う2コマで模様を追えた部分の移動量が最大4か所分入ります。画面の左上を原点、幅と高さをそれぞれ1とします。`dx` が正なら右、`dy` が正なら下への移動です。背景の動きを推定できたときは、背景との差を `relative` に記録します。ベクトルが空でも、動画が静止しているとは限りません。

`tracks` は位置と方向が連続した短い動きです。人物の同一性までは判定できません。`abrupt_changes` には明るさや色の構成が大きく変わったコマが入ります。変化の直前と似た絵に0.25秒以内に戻った場合は、開始と終了のコマ番号、変化が大きいコマ、継続時間を `brief_changes` に記録します。

## モデルを導入する

`model install` は [ggml-org/Qwen3.5-4B-GGUF](https://huggingface.co/ggml-org/Qwen3.5-4B-GGUF/tree/8d43d974efc48399cb58957ad49c8b26bf5a109c) から約3.40GBのファイルを取得し、SHA-256を照合します。`doctor` の `data.model.verified` が `true` なら再取得は不要です。

```sh
./build/takecheck model install --json
./build/takecheck daemon start --json
./build/takecheck daemon status --json
```

AIを使うコマンドを実行すると、ローカルの Unix ドメインソケットで通信するワーカーが自動で起動します。`daemon start` でモデルを先に読み込むこともできます。60秒間要求がなければ終了します。すぐに終了するには `./build/takecheck daemon stop --json` を使います。

### 1コマや一連の動作を説明する

```sh
./build/takecheck describe fixtures/turn.mp4 --time 3.0 --json
./build/takecheck describe fixtures/turn.mp4 --range 72:78 --json
```

`--time` はその時刻に表示される1コマを選びます。動く向きを知りたいときは `--range` で前後を含めます。同じ範囲の `scan --range` と共通の基準で、先頭と末尾を含む最大5コマを選びます。短い変化を1件だけ検出したときは、その瞬間と前後の絵を優先します。複数の変化が続くと、一部を見落とすことがあります。

`data.summary` に説明、`data.frames` に確認用画像のパスと時刻が入ります。原寸で見たいときは `frames[].frame` の番号を `frame` に渡してください。1コマから動きの順序や因果関係は判断できません。

無彩色でほぼ均一な背景では、色の異なる領域を最大2つまで追い、重心と面積から移動方向や拡大・縮小を説明します。`data.method` は `color_track` です。2領域なら `data.motion.color_track.regions` にそれぞれの軌跡が入ります。途中で重なったり画面からはみ出したりして追えない場合は、画像をモデルに渡します。このとき `data.method` は `vision` です。

## 指示どおりに動いたかを確認する

指示書は UTF-8 のテキストファイルで、画面で確認できる条件を1文に1つずつ書きます。サンプルの `fixtures/turn.txt` には、背景が赤から青に変わることと、黄色の四角が右に動くことが書かれています。

```sh
./build/takecheck verify fixtures/turn.mp4 --prompt fixtures/turn.txt --auto --out ./report --json
```

`data.summary` に主な動作、`data.checks` に条件ごとの判定と根拠画像が入ります。`data.artifacts.overview` で前後の流れを確認し、`evidence[].frame` のコマ番号を指定して原寸で見比べてください。

|判定|意味|
|---|---|
|`match`|条件に合う根拠が見つかった|
|`mismatch`|条件と矛盾する根拠が見つかった|
|`review`|根拠が足りない、または人の判断が必要|
|`unknown`|音声など、映像から判断できない内容|

赤から青に変わるテストでは、同順が `match`、逆順が `mismatch`、印象が `review`、音声が `unknown` です。動きの方向や画面外の情報をモデルが誤ることがあります。必ず根拠画像を確認してください。

複数の動画を確認するには `verify` にディレクトリを指定します。直下の MP4 と MOV を順に処理します。終了コードが7でも、成功分は `data.results` に残ります。

### 要約から保留条件の再確認までを一度に実行する

`verify --auto` は、動画を追跡して主な動作を一文にまとめ、指示書の条件を高速照合します。続いて、判定が `review` で、画像を追加すれば判断できそうな条件だけを調べ直します。`match`、`mismatch`、`unknown` は最初の判定を保ちます。

```sh
./build/takecheck verify scene.mp4 --prompt checks.txt --auto --json
```

`data.automation` の次の4項目には、条件のIDが入ります。

|項目|対象|
|---|---|
|`pending`|高速照合で保留になった条件|
|`retried`|画像や追跡結果を使って調べ直した条件|
|`resolved`|再確認で判定がついた条件|
|`remaining`|確認が必要なまま残った条件|

`analyze --track`、`verify --fast`、`verify --auto` でも、`data.tracking.regions` から同じ移動区間を参照できます。「箱が右へ移動する」のような条件で、動きを切り分けられるときは `motion_window` に候補の開始・終了コマを記録します。`--auto` は再確認が必要なときにその区間を優先します。追えた動きが逆向きだけの場合や縮小画像にほぼ変化がない場合は、判定を保留して再確認を省くことがあります。移動方向が合うだけで `match` にはしません。

再確認では通常、動きの前後から最大4コマを選びます。「人物が目を閉じる」なら、前後の画像で目の開閉を比較します。`checks[].initial` に最初の判定と根拠のコマ番号、`rechecked_frames` に再確認したコマ番号を残します。追加の画像で動作が見つからなくても、それだけで不一致とは判定しません。

「人物が目を細める」「人物が目を見開く」といった条件では、同じカットから最大22コマを選び、左右の目でまぶたの開きがどう変わったかを調べます。`eye_change.before` と `after` は、目の横幅に対する開きの比率です。途中で別の人物に切り替わったり、片目しか見えなかったりして、変化を追えない場合は保留します。

「人物が右に目をやる」では、顔の向きが変わる前後のコマで両目の瞳の位置を調べます。「人物が視線を左に戻す」には、最初に左を見ていたコマも必要です。左右は画面を基準にしています。顔を動かさずに目だけを動かした場合は見落とすことがあります。

「人物が立ち止まる」「人物が歩き出す」では、背景が安定した区間で腰と両足首を追い、左右の足が交互に動く様子と、0.5秒以上の静止を確認します。足元を追えないときは保留します。`gait.screen_hint.pivot` があれば、画面上で顔の横移動が変わったコマです。歩行の変化を目視で確認する際の目安にしてください。

「身を低くする」「床に落ちる」などの短い動作は、同じショット内で最大40コマを続けて調べます。人物の姿勢は顔の高さから推定するため、腰や膝の曲がり方までは分かりません。落下の判定では背景が安定している区間を使い、動いた領域の下端が下がって止まる様子と、画像に写った物体と接触先を確認します。`checks[].vertical_track` がある場合、各コマの位置は画像の左上を原点とし、幅と高さをそれぞれ1として表します。

顔の向きが左右に大きく変わり、ほかの動きや場面の切り替わりを検出しなかった場合は、人物の位置と顔の角度から要約を作ります。この場合、`data.summary_source` は `head_pose` です。

全編にわたる条件や動作の不在、印象、指定時刻が範囲外の条件などは、数枚の画像を追加しても判断できないため保留を維持します。再確認を省いた理由は `refinement_skip` に入ります。最初に誤って一致と判定した条件もそのまま残るため、採否を決めるときは根拠画像を確認してください。

要約と初回の照合に同じコマを使う場合、`--auto` は画像を一度だけ送り、1回のモデル呼び出しで両方の回答を生成できます。指示書の内容を渡すのは照合だけです。メモリに余裕がないときなどは別々に処理します。

先に `analyze --track` や `verify --fast` を実行していれば、同じ動画の要約や、同じ指示書での高速照合結果を再利用します。`--auto` と `--fast` は同時に指定できません。保留が多いと、通常の `verify` より時間がかかることがあります。

### 操作を個別に実行する

```sh
./build/takecheck analyze fixtures/turn.mp4 --track --json
./build/takecheck verify fixtures/turn.mp4 --prompt fixtures/turn.txt --fast --json
./build/takecheck analyze fixtures/turn.mp4 --fast --json
./build/takecheck analyze fixtures/turn.mp4 --json
./build/takecheck verify fixtures/turn.mp4 --prompt fixtures/turn.txt --out ./report --json
./build/takecheck verify fixtures/red-blue.mp4 --prompt fixtures/checks.txt --json
./build/takecheck verify fixtures/red-blue.mp4 --prompt fixtures/blue.txt --json
```

`analyze --track` は、一覧に選んだコマと動きの候補を使い、主な動作を日本語で短く説明します。`data.summary` がモデルの説明、`data.tracking.events` が計測結果です。画像は `data.artifacts.overview` から開けます。

確認したい条件が決まっていれば、直接 `verify --fast` を実行できます。動画全体の説明生成と、判定保留時の追加の読み直しを省きます。`data.summary` には計測した動き、`data.checks` には条件ごとの判定と根拠画像が入ります。通常の `verify` とは判定が異なる場合があります。`review` が出たら、根拠の前後を `describe --range` で確認してください。

この2つの操作と `scan --track` は同じ動画の追跡結果を再利用します。短いカットの比較に向いています。長い動画では、一覧に入らない場面が増えます。

### 動画全体を解析する

`analyze --fast` は全編を走査し、最長30秒の区間ごとに最大12コマを使って、主な動作を一文で説明します。`data.sampling` は `preview` です。人物の区別、細かい仕草、瞬間的な動きは見落としやすいため、気になる箇所を `describe --range` で確認してください。

通常の `analyze` は最長10秒ずつ、動きの大きい箇所とその前後を含めて最大16コマを選びます。概要と詳細は別々に保存します。どちらのモードでも、0.5秒を超えて離れた2コマや、途中で画面が大きく変わった2コマは、モデルに別々の画像として渡します。

詳細解析では、全コマの明るさと背景の動きから `timeline[].lighting` と `camera` を求めます。光源の種類やカメラの操作そのものは特定できません。背景が安定していて、まとまって動く領域を一つ追えた場合は、選択した画像で測った重心とコマ番号を `timeline[].foreground.path` に記録します。無彩色の背景で異なる2色の領域を追えた場合は、`foreground.regions` にそれぞれの軌跡が入ります。どちらも動作説明には領域の移動方向を使います。手足の動きや表情などは `describe --range` で確認してください。

どちらのモードでも `data.change_candidates` に明るさや色が大きく変わったコマの一覧が入ります。場面転換のほか、短い発光や被写体の動きも含みます。`observed` が `false` なら、そのコマをモデルは見ていません。

### 時刻や動作の順序を確認する

`verify` は指示を含めずに作った観察結果を再利用し、照合に必要な画像をモデルに渡します。「3.0秒に背景が青い」「最後のフレームは青い」のように指定すると、該当コマを直接確認します。時刻が範囲外の場合は判定を保留します。間引いた画像だけでは、動作が一度も起きなかったことや、ある状態が全編にわたって続いたことは保証できません。

通常の `verify` で動作の順序を確認できない場合は、冒頭と末尾に加え、観察したコマの間隔が広いところを優先して再確認します。途中の動作が見つからないだけなら、判定は `review` です。

10秒以内の動画で「人物が右に振り向く」などの短い指示を照合するときは、Apple Vision で顔の角度を測り、動作の前後で対象の位置をモデルに確認します。`evidence_source` が `head_pose` なら、`head_pose` に根拠となるコマ番号と角度を記録します。左右は画面を基準にしています。顔の向きから視線の先は特定できません。顔が重なる、途中でカットが変わるなど、同じ顔を追えない場合は判定を保留します。

## 保存先と削除

- `~/Library/Application Support/TakeCheck/` にモデル、SQLite索引、観察と照合のJSONを保存します。
- `~/Library/Caches/TakeCheck/` に再生成できる画像とフレーム索引を保存します。既定上限は50億バイトです。使用中の項目がある間は上限を超えることがあります。
- `analyze` と `verify` の推論用画像はメモリ経由で渡します。一覧と根拠画像はファイルに保存します。ワーカーは同じ画素と並びの画像に限って特徴量を再利用し、通常時の保持量を16 MiBまでに制限します。`--refresh` を付けると、前回の結果や特徴量を使わずに処理します。`verify --auto` は同じ実行内で、要約と照合に共通する画像の処理結果を再利用します。
- `--out DIR` では毎回専用サブディレクトリを作ります。自動整理の対象に含めません。保存済みの一覧や照合の根拠画像は、対応するファイルシステムではコピーオンライトで複製します。出力した画像を編集してもキャッシュには影響しません。
- `TAKECHECK_HOME` に専用の保存先を指定すると、その直下の `support/` と `cache/` を使います。

```sh
./build/takecheck cache stats --json
./build/takecheck cache prune --json
```

使用中の項目を除き、管理キャッシュをすべて削除する場合に限り、次のコマンドを実行してください。

```sh
TAKECHECK_CACHE_BYTES=0 ./build/takecheck cache prune --json
```

モデルだけを削除するには、`daemon stop` 後に保存先の `models/` をFinderでゴミ箱に移します。完全に削除する場合は保存しておきたいJSONと画像を退避し、上記の専用保存先と実行ファイルを削除してください。明示した出力先は別途管理します。

## エラーと再実行

`--json` の標準出力は1行のJSONです。エラー時は `error.code` と `error.recovery` を参照してください。キャッシュに疑いがあれば `--refresh` を追加します。

実行結果には入力や出力の絶対パスが含まれます。ほかの人に共有する前に、パスや端末の診断情報を確認してください。[応答例](schemas/examples/) ではパスを `/work/` 配下に置き換え、`doctor` のメモリと空き容量、`cache` の使用量には例示用の 0 を入れています。

|終了値|対応|
|---|---|
|0|正常完了。不一致の判定を含みます。|
|2|引数、範囲、時刻を確認してください。|
|3|入力の権限、破損、SDRかどうか、指示書の文字コードを確認してください。|
|4|モデルを導入し、`doctor` で検証状態を確認してください。|
|5|Metal、メモリの余裕、入力の長さを確認してください。|
|6|書き込み権限と空き容量を確認してください。|
|7|一括処理の一覧から失敗した動画を確認してください。|
|130|割り込み後に同じコマンドを再実行できます。|

## 実測と制約

```sh
./build/takecheck bench fixtures --json
./build/takecheck bench fixtures --prompt fixtures/red.txt --json
./build/takecheck daemon stop
node bench/batch.mjs build/takecheck
```

`bench` は指定ディレクトリの `reference.mp4` または指定した動画ファイルを測ります。指示書を渡すとAI計測を追加します。連続処理試験は専用の保存先を使い、開始時にワーカーを停止してください。

指示の分割は句読点と改行、対象・順序・否定・指定時刻の抽出は主に日本語の規則を使います。複雑な複文や比喩には限界があります。観察したコマは `observed_frames`、間引きによる時刻幅は `timeline[].time_uncertainty_s` に残ります。背景移動の値は符号化された向きの96×54平面での推定です。特徴が不足するときは移動を断定しません。画面の大部分が単色で一度だけ切り替わる場合は、色の順序に全コマの計測も使います。特定の色の物体の左右移動は、色領域の重心と判定の矛盾を検出した場合に保留します。

## 追加の検証

モデルを導入したら、AIの動作を検証できます。2つ目のコマンドは縦長のHEVC動画を生成し、色の順序と切り替わるコマ番号を確認します。

```sh
node tests/ai.mjs build/takecheck
node tests/holdout.mjs build/takecheck
```

JSONの応答が[スキーマ](schemas/)に合うかを検証するには、次の手順を実行します。

```sh
npm install --prefix build/schema --ignore-scripts --no-audit --no-fund ajv@8.17.1
./build/takecheck model install --json > build/model.json
./build/takecheck bench fixtures --json > build/bench.json
node tests/schema.mjs build/takecheck build/schema build/model.json build/bench.json
```

## 関連資料

[動画の確認手順](docs/codex.ja.md) · [処理時間と精度](docs/benchmarks.ja.md) · [依存関係とライセンス](docs/dependencies.ja.md) · [JSONの応答例](schemas/examples/)
