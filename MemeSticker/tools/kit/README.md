# MemeSticker プラグイン開発キット（SDK {{SDK}}）

MemeSticker（メメステ）は、デスクトップの上に透明な層を重ね、その上でプラグイン（DLL）を動かす基盤です。
このキットで、自分のプラグインを作って動かし、人に渡すところまでできます。

## 中身

| フォルダ | 中身 |
|---|---|
| `runtime\` | 基盤（実行環境）{{VERSION}}。普通の利用者が使う物と同じです。作ったプラグインはここの `plugins\` に入ります |
| `sdk\` | ヘッダ一式。基盤との窓口は `Plugin.h`（説明はすべてコメントにあります） |
| `template\` | 雛形のプロジェクト（`MyPlugin.sln`）。開いて F5 で動きます |
| `利用規約_プラグイン作者.txt` | **作る前に読んでください。** 作った物の権利・配り方・してはいけないこと |
| `samples\` | 見本のソース（読む用。ビルドはしません）。`ShieldGuard`（キー・パッド・音・保存のあるミニゲーム） |

## 要る物

- Windows 10 / 11（64bit）
- Visual Studio 2022 以降（「C++ によるデスクトップ開発」）

## 1. 動かしてみる（5分）

1. 普段 MemeSticker を使っている人は、先に終了する（2つは同時に動かせません）。
2. `template\MyPlugin.sln` を開く。構成は `Debug` / `x64`。
   - 「プラットフォーム ツールセットを更新しますか」と聞かれたら「OK」。
3. **F5**。ビルドされて `runtime\MemeSticker.exe` が起動し、画面の真ん中に窓が出ます。
   - 「押す」を押すと数が増えます。窓はドラッグで動かせます。止めて起動し直しても数は残ります。
   - `MyPlugin.cpp` にブレークポイントを置くと止まります。
4. 止めるのは Visual Studio の「デバッグの停止」（Shift+F5）。基盤ごと閉じます。

直したら、もう一度 F5。**基盤が動いている間は DLL を上書きできないので、ビルドの前に必ず止めてください。**

## 2. 自分のプラグインにする

1. `template\MyPlugin\data\plugin.json` を書き換える。
   - `name`：**英数字の ID。他の人と重ならない名前に**（例 `TaroBlockGame`）。保存データのフォルダ名にもなり、後から変えると別のプラグイン扱いになります。
   - `displayName`：画面に出す名前（日本語でよい）。`author`・`version`・`description` も。
2. `MyPlugin.cpp` を書き換える。中のコメントに、基盤から呼ばれる関数の役目が書いてあります。
3. 素材（画像・音）は `data\assets\` に置く。読む時は `"assets\\xxx.png"` のように、DLL のフォルダからの相対パスで。

プロジェクトやフォルダの名前（MyPlugin）は、そのままでも動きます（区別は `plugin.json` の `name` で付きます）。

## 3. 人に渡す

1. 構成を `Release` にしてビルド。テンプレートの Release は、受け取った人の PC に何も入れなくても動く設定（/MT）になっています。
2. `runtime\plugins\MyPlugin\` フォルダを右クリック →「圧縮先」→「ZIP ファイル」。
3. その zip を渡す。受け取った人は、MemeSticker のランチャーの右下「**更新…**」でその zip を選ぶだけで入ります（再起動はしません。新しい版を渡した時も同じ）。

開発版（開発用のキーが使える版）を渡したい時は、構成を `DevRelease` にして同じようにします。受け取った人の所では、**そのプラグインだけ**が開発版になります（他のプラグインは普通のまま）。開発用のキーで遊びが壊れる物を入れているなら、渡す相手は選んでください。普通の版を入れ直せば戻ります。
`Debug` のDLLは渡さないでください（Visual Studio の無い PC では読み込めません）。

## よく使う物

### 基盤から呼ばれる関数（`IPlugin`）

| 関数 | いつ |
|---|---|
| `OnInit(self, host)` | 起動した時。窓（サーフェス）を作る。`host` は取っておく |
| `OnUpdate(self, deltaMs)` | 毎フレーム。**時間で動く物は deltaMs で計算する**（1秒に120px なら `120 * deltaMs / 1000`）。フレームを数えると、モニターによって速さが変わります |
| `OnDraw(self, surfaceId, dc)` | 窓ごとに描く。座標はその窓の左上が (0,0) |
| `OnHitTest(self, surfaceId, hc)` | その点でクリックを拾うか。1＝拾う／0＝下のアプリへ素通し（透明な所を素通しにできる） |
| `OnKey(self, vk, down)` | キーとマウスのボタン。キーの宛先（フォーカス）を持っている時だけ届く。`InputState.h` に渡すと「押した瞬間」が取れる |
| `OnHotkey(self, id)` | `hotkey.json` に書いたキー。どこにいても届く |
| `OnShutdown(self)` | 止まる時。保存はここで |

### 基盤の機能（`host->…`）

| 表 | 主な物 |
|---|---|
| `surface` | `CreateSurface`（窓を作る）・`MoveSurface`・`GetScreenSize`・`SetDraggable` |
| `input` | `GetCursorLocal`・`GetWheel`・`TakeKeyboardFocus`（キーを受け取る）・`IsKeyboardFocused`・`GetPad`（ゲームパッド） |
| `asset` | `LoadImage` / `LoadImageAsync`（PNG・GIF）・`LoadFont` |
| `audio` | `LoadSound`・`PlaySE`（WAV） |
| `time` | `RequestUpdateAfter`・`SetContinuous`（眠らせたい時だけ。普段は気にしなくてよい） |
| `system` | `RequestStop`（自分を止める）・`GetPluginDir`・`GetDataDir`（保存データの置き場所）・`AddHotkey`・`OpenSettings` / `OpenHotkeySettings`（基盤の設定・キー設定を、自分の項目の所で開く） |

`dc`（描く）：`FillRect`・`DrawImage`・`DrawText` / `DrawTextColor`・`TextWidth`・`SetFont`・`SetClip`

### 便利なヘッダ（`sdk\`）

| ヘッダ | 中身 |
|---|---|
| `InputState.h` | キーの押した瞬間・押している間・離した瞬間 |
| `UiWidgets.h` | ボタン・一覧・テキスト欄など（基盤の画面と同じ見た目） |
| `Json.h` / `JsonWriter.h` | 設定ファイルの読み書き |
| `BinaryData.h` | セーブを型付きのバイナリで（壊れた・書き換えられたら分かる） |
| `PluginData.h` | 保存データの置き場所（`MsDataDir`） |
| `AnimationPlayer.h` | GIF のコマ送り |

### plugin.json

```json
{
  "name": "TaroBlockGame",
  "displayName": "ブロック崩し",
  "author": "太郎",
  "version": "0.1.0",
  "description": "ランチャーの詳細に出る説明",
  "icon": "assets/icon.png",
  "permissions": { "showcase": true, "bundle": true, "modify": false, "video": true },
  "contentTags": [],
  "updateRate": 60,
  "defaults": {
    "autoStart": false,
    "focusOnStart": true,
    "keepUpdating": { "value": false, "locked": true }
  }
}
```

| 項目 | 意味 |
|---|---|
| `name` | **必須**。英数字の ID。他と重ならない名前に。キー設定・保存データのフォルダ名・更新の見分けに使う（後から変えると別のプラグイン扱い） |
| `displayName` | ランチャー・設定・キー設定に出す名前 |
| `author` / `version` / `description` | ランチャーの詳細に出る。`version` は更新の確認画面にも出る（直したら上げる） |
| `icon` | ランチャーの一覧のアイコン（DLL のフォルダからの相対パス） |
| `permissions` | 開発者・利用者にしてよいこと。`showcase`（紹介に使う）・`bundle`（基盤に同梱して配る）・`modify`（他の人が直して配る）・`video`（動画の投稿・配信。収益化を含む）を true / false で。書かない物は false。ランチャーの詳細には、利用者に関係する動画・改変だけ「動画○ 改変×」のように出る。詳しくは `利用規約_プラグイン作者.txt` |
| `contentTags` | **当てはまる時は必須。** 中身の注意：`"sexual"`（性的表現） `"violence"`（暴力・流血） `"politics_religion"`（政治・宗教） `"intense"`（激しい演出：強い光の点滅・大きな音など）。苦手な人が避けられるようにするため（中身そのものは禁止しない）。ランチャーの詳細と更新の確認画面に出て、利用者が設定の「中身の注意」で「読み込まない」にしたタグ（既定は性的表現）のプラグインは読み込まれない |
| `updateRate` | 書くと、その回数（例 60）で決まった間隔ごとに OnUpdate が呼ばれる。deltaMs はいつも 1000/60。昔ながらの「1回で1フレーム進める」書き方ができる。60・30 など、モニター（60・120・240Hz）で割り切れる数がよい。書かなければ描画の枠ごと（deltaMs で動かす） |
| `interpolate` | `updateRate` と一緒に `true`。描く時に `host->time->GetUpdateAlpha` で刻みの間を描ける（滑らかにしたい時だけ） |
| `updatePolicy` | 触っていない間は眠りたい時だけ。`"onEvent"`＝起こされた時だけ OnUpdate（カーソル・キー・ホットキー・`RequestUpdateAfter`）、`"manual"`＝描き直しも `RequestRedraw` で頼む。書かなければ表示中は毎フレーム（普通のゲームループ）。迷ったら書かない |

`defaults`（利用者が設定画面で変えられる。作者が決めるのは最初の値）

| 項目 | 意味 |
|---|---|
| `autoStart` | 基盤の起動と一緒に起動する |
| `focusOnStart` | 起動したらキーの宛先（フォーカス）を取る |
| `keepUpdating` | 退避（隠す）中・基盤のスリープ中も OnUpdate を呼ぶ。止まっていた分の時間は、起きた時にまとめて deltaMs で届く（オフライン報酬と同じ。上限を付けること） |
| `forceContinuous` | `updatePolicy` を書いた物を、毎フレーム描く（表示が変わらない時の切り分け用） |

値の代わりに `{ "value": false, "locked": true }` と書くと、作者が固定して設定画面で変えられなくなる。

### hotkey.json

```json
{ "hotkeys": [
  { "id": "toggle", "name": "ブロック崩し 出す／消す", "key": "Ctrl+Alt+B", "whileStopped": true, "deliverOnStart": true,
    "desc": "止まっている時に押すと起動して開き、動いている時に押すと閉じます" },
  { "id": "pause", "name": "ブロック崩し 一時停止", "key": "", "exclusive": true },
  { "id": "debug_clear", "name": "（開発）ブロック崩し 全部消す", "key": "Ctrl+Alt+F9", "debug": true }
] }
```
押されると `OnHotkey(self, id)` が届く（キーの宛先を持っていなくても、どこにいても届く）。

| 項目 | 意味 |
|---|---|
| `id` | **必須**。プラグインの中で一意。利用者が付けたキーを覚える鍵なので、後から変えない |
| `name` | キー設定の一覧に出す名前。プラグインの名前から始めると探しやすい |
| `key` | 既定のキー。`""` なら割り当て無し（一覧には出て、利用者が付けられる・「実行」で呼べる）。よく使う物以外は空がおすすめ |
| `desc` | キー設定の詳細欄に出す説明 |
| `whileStopped` | 止まっている時に押すと**起動する**。無ければ、止まっている間は何も起きない |
| `deliverOnStart` | `whileStopped` で起動した直後にも `OnHotkey` を届ける（「押したら立ち上がって、そのまま開く」）。無ければ起動するだけ（OnInit と二重に効かせない） |
| `exclusive` | 同じキーを持つ他の項目（後ろのプラグイン）へ流さない。同時に動くと困る時だけ。基盤のキーは止められない |
| `debug` | 開発用。そのプラグインを**開発版**（構成 `Debug` か `DevRelease`）でビルドした時だけ一覧に入る。`Release` では出ない。開発版のDLLは、ランチャーの一覧に `DEV` と出る（雛形の `MEMESTICKER_DEV_MARK` の1行で付く。消すと開発版にならない） |

キーの書き方：`Ctrl` `Alt` `Shift` と主キーを `+` でつなぐ（例 `Ctrl+Alt+Shift+B`）。
主キーは `A`〜`Z`・`0`〜`9`・`F1`〜`F12`・`Space` `Enter` `Esc` `Tab` `Back` `Delete` `Insert` `Home` `End` `PageUp` `PageDown` `Left` `Up` `Right` `Down`。
記号キーは配列（日本語・英語）で刻印が変わるので、物理キーの名前で書く：`OEM1`（:*）`OEMPlus`（;+）`OEMComma`（,）`OEMMinus`（-）`OEMPeriod`（.）`OEM2`（/）`OEM3`（@）`OEM4`（[）`OEM5`（\）`OEM6`（]）`OEM7`（^）`OEM102`（\_）。キー設定には今の配列の刻印で出る。

実行中に数が変わるキー（作った物ごとのキーなど）は、hotkey.json ではなく `host->system->AddHotkey` / `RemoveHotkey` で足し・消しする（同じ性質を `MS_HOTKEY_WHILE_STOPPED` などのフラグで渡す）。
`GetHotkeyText` で、利用者が変えた後の今のキーを文字で取れる（操作説明に「○○キーで閉じる」と出す時に）。

### 入力の受け取り

| したいこと | 方法 |
|---|---|
| キーを受け取る | キーは**キーの宛先（フォーカス）を持つプラグインだけ**に `OnKey` で届く。利用者が窓をクリックすると移る。自分から取るなら `input->TakeKeyboardFocus`（クリックの直後など、利用者が操作した直後に呼ぶ。Windows は操作の直後でないと前面にさせない） |
| 他のアプリを触っている間は止める | 基盤はキーを横取りせず、前面のアプリにも流している。キーで遊ぶ物は `input->IsKeyboardFocused` が 0 の間はポーズする（毎フレーム聞いてよい） |
| マウスのボタン | 左ボタンは `OnKey` に `VK_LBUTTON` で届く。位置は `input->GetCursorLocal`（窓の左上が 0,0。窓の外でも書き込む） |
| 右・中ボタンを**専有**する | `input->ClaimMouseButton(VK_RBUTTON, 1)`。専有している間、そのボタンは画面のどこで押しても他のアプリへ届かず、自分の `OnKey` に届く（右ボタンで構える、など）。左ボタンは専有できない（逃げ道を残すため）。止まった・隠れたプラグインの専有は効かない |
| カーソルを消す | `input->SetCursorVisible(0)`（自前の照準を描く時）。止まったら基盤が戻す |
| ホイール | `input->GetWheel`（このフレームに回った量。奥が正） |
| ゲームパッド | `input->GetPad(host, -1, &state)`（-1＝どのパッドでも）。キーと同じく、キーの宛先を持ちオーバーレイが前面の時だけ受け取れる。押した瞬間は前回と比べて作る |
| 文字入力（IME） | `text->BeginTextInput` から。`UiWidgets.h` の `UiTextInput` を使うと点滅・描き直しまで済む |

### 窓（サーフェス）の層

`surface->SetSurfaceLayer(host, id, layer)` で、他のアプリとの重なり方を変えられる（描画・入力は同じ）。

| 層 | 重なり方 |
|---|---|
| `MS_LAYER_OVERLAY`（作った直後） | いつも手前。他のアプリの上に出る |
| `MS_LAYER_DESKTOP` | デスクトップ（アイコンのすぐ上）。他のアプリの奥に隠れる（ウィジェット向け） |
| `MS_LAYER_FULLSCREEN` | 普通のアプリと同じ重なり方をする画面全体の窓。Alt+Tab で行き来できる（全画面のゲーム向け。透明な所は黒） |

## 決まり

`利用規約_プラグイン作者.txt` が正式な約束です。作る時に気をつけることだけ抜き出すと：

- **保存データ（セーブ・利用者が作った物）は `GetDataDir` の場所に置く。** プラグインのフォルダは更新で上書きされます。
- 時間で動く物は deltaMs で計算する。
- ほかの人の素材を使う時は、その素材の決まりを守り、クレジット（素材の名前・作った人・入手先・ライセンス）を `data\credits.txt` に書いて一緒に配る（DLL の隣に置くと、ランチャーの詳細に「クレジット」ボタンが出て開ける）。
- 中身に当てはまる物があれば `contentTags` を書く。`permissions` も書く。
- 基盤の SDK の大きい版が違うと読み込まれません。小さい版は、基盤が同じか新しければ動きます（ランチャーの詳細に「SDK x.y」が出ます）。

## 困った時

- **F5 しても何も出ない**：ランチャー（Ctrl+Alt+A）で一覧を見る。「読込失敗も出す」に入れると、読めなかった理由が出ます。
- **ビルドで「書き込めません」**：基盤が動いたまま。Shift+F5 で止めてから。
- **キーが効かない**：窓を一度クリックする（キーの宛先になる）。他のアプリを触っている間は届きません。
