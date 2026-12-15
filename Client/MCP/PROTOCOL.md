# PBVR file protocol version 1

## 通信と寿命

`PBVR_CTRL_DIR`は双方必須、既存ディレクトリの絶対パスです。未指定時の代替先はありません。
PBVRとPython MCPサーバーは同じPCで動作し、ローカルファイルを使います。通信ディレクトリごとに各1インスタンスを前提とします。
Python MCPサーバーがcommand.txtへ追記し、PBVRがstructured.logへ追記します。
[s86から接続する場合](README.md#s86からのリモート接続)も、PC内のファイル通信には同じプロトコルを使います。
UTF-8（BOMなし）JSON Linesで、LFまでが1レコードです。CRLFもJSONの末尾空白として許容します。
空行は不正JSONです。改行のない断片は保留します。

要求例（UUIDは毎回新しく作成）：

```json
{"version":1,"request_id":"c7909ee0-56e0-4de6-b07c-00f4777cabd3","Command":"GetState"}
```

成功例（resultの完全仕様は後述）：

```json
{"version":1,"request_id":"c7909ee0-56e0-4de6-b07c-00f4777cabd3","session_id":"6b9b4189-f3eb-44b8-b783-fbc44c862443","ok":true,"result":{}}
```

失敗例：

```json
{"version":1,"request_id":"bad-command-1","session_id":"6b9b4189-f3eb-44b8-b783-fbc44c862443","ok":false,"error":{"code":"unsupported_command","message":"Unknown MCP command"}}
```

| キー | 型・意味 |
|---|---|
| version | 数値1（Pythonは整数1を送信、PBVRは数値として1との一致を確認） |
| request_id | 空でない文字列。PythonはUUID v4。照合にはこのIDだけを使う |
| Command | 文字列。`GetState`、`SetGlyphParameter`、`GetPlotOverLineResult`、`SetPlotOverLinePoints`、`GetPlotOverTimeResult`、`SetPlotOverTimePoint`、`GetScreenshot`、`ListColorMapPresets`、`SetColorMapSelectorToolBar`、`SetColorMapPreset`、`SetOpacityMapExpression`、`SetOpacityMapControlPoints`、`SetTransferFunctionRange`、`SetTransferFunctionVariable`、`SetRepetitionLevel`、`SetPointSize`、`SetColorMapBar`、`SetOrientationAxis`、`SetBackGroundColor`、`SetResolution`、`SetLabel`、`SetFontColor`、`SetShading`、`SetVolumeTransform`、`OperatePlayBackControlToolBar`、`OperateTimeStepControlToolBar`、`LoadObject`、`DeleteObject`、`SetDisplay`、`SetKeepInitial`、`SetKeepFinal`、`SetFocus`、`SetObjectColor`、`SetObjectOpacity`、`SetParticleLimit`、`SetObjectCoordinate`、`SetObjectExport`、`Connect`、`Initialize`、`Disconnect`、`SetAnimationImageCapture`、`SetAnimationInterpolation`、`GetAnimationKeyFrame`、`DeleteAnimationKeyFrame`、`DeleteAnimationAllKeyFrames`、`PlayAnimation`、`SaveAnimationKeyFrames`、`LoadAnimationKeyFrames` のいずれか |
| Arguments | `GetState`と`SetGlyphParameter`では省略可。`GetScreenshot`、`ListColorMapPresets`、`Disconnect`では省略するか空のオブジェクトを指定。`SetColorMapSelectorToolBar` では 0 始まりの整数 `Index` のみを指定。`SetRepetitionLevel`ではリピートレベルを含むオブジェクト（例 `{"RepetitionLevel":8}`）。`SetPointSize` では数値の `PointSize` のみを指定。`SetShading` では方式または係数を1項目以上指定。Preference の6コマンドでは下表の引数をすべて指定。`SetVolumeTransform` では `Translation`、`Scale`、`Rotation` をすべて指定。`OperatePlayBackControlToolBar`では `Button`、`OperateTimeStepControlToolBar`では `Parameter` と `Value`、`LoadObject`では `File`、`DeleteObject` では `UUID`、`SetDisplay`では `UUID` と `IsDisplay`、`SetKeepInitial`では `UUID` と `IsKeepInitial`、`SetKeepFinal`では `UUID` と `IsKeepFinal`、`SetFocus`では `UUID` と `IsFocus`、`SetObjectColor`では `UUID` と `PolygonColor`、`SetObjectOpacity`では `UUID` と `PolygonOpacity`、`SetColorMapPreset`では `Index` と `ColorMapPreset`、`SetOpacityMapExpression`では `Index` と `Expression`、`SetOpacityMapControlPoints`では `Index` と `ControlPoints`、`SetTransferFunctionRange`では `Index` と `ColorRangeMode` または `OpacityRangeMode`、`SetTransferFunctionVariable`では `Index` と `ColorVariable` または `OpacityVariable`、`SetParticleLimit`では `ParticleLimit` が必須。`SetObjectCoordinate` では文字列の `CoordinateX`、`CoordinateY`、`CoordinateZ` が必須。`SetObjectExport` では真偽値の `IsExport` が必須で、ON のときは文字列の `ExportDirectory` も必須。`Connect`と`Initialize`では省略可。指定方法は下記を参照 |
| session_id | PBVRのMCPWorker生成ごとに一意なUUID文字列（通常PBVR起動1回に1つ） |
| ok | boolean |
| result / error | 成功時result object、失敗時error objectのいずれか |

PBVRがIDを取り出せない不正JSON/要求のエラーではrequest_idはnullです。
共通および設定系のエラーコードはinvalid_json、invalid_request、unsupported_version、unsupported_command、
duplicate_request、invalid_arguments、permission_deniedです。同一PBVRセッション中のID再利用は処理せずエラーとします。
同一セッションで`request_id`が重複した場合、`invalid_request`より`duplicate_request`が優先されます。
初回の要求が`invalid_request`でも、PBVRが空でない文字列の`request_id`を読み取れた場合は、そのIDを記録します。
重複IDの集合はセッション終了まで保持します。再起動をまたぐ永続ID台帳は設けません。
プロトコルバージョンは引き続き`1`です。未使用の`request_id`を持つ旧形式のファイル要求で、
`command`キーが使われ、必須の`Command`キーがない場合、PBVRは`invalid_request`を返します。

### Plot Over Time

| Command | 必須の Arguments | 成功時の result |
|---|---|---|
| `GetPlotOverLineResult` | なし | `{"has_result":true,"time_step":10,"x_axis":[0.0,0.5,1.0],"value_on_line":[1.2,null,3.4]}` |
| `SetPlotOverLinePoints` | `Enable`（真偽値）、`Resolution`（整数）、`StartCoords`、`EndCoords`（各 XYZ の有限値配列）。OFF 時は Enable 以外を省略可能 | `GetState` の `plot_over_line` から `has_unapplied_changes` を除いた形式 |
| `GetPlotOverTimeResult` | `TimeStepCount`（0～2147483647 の整数） | `{"requested_count":2,"returned_count":2,"samples":[{"time_step":20,"values":[1.2,3.4]},{"time_step":30,"values":[1.5,null]}]}` |
| `SetPlotOverTimePoint` | `Enable`（真偽値）、`Coords`（-1000000～1000000 の有限値を X、Y、Z 順に並べた配列） | `{"enabled":true,"coords":[1.0,2.0,3.0]}` |

取得はその時点で蓄積済みの最新ステップから指定件数までを選び、実ステップ番号の昇順で返します。欠番は補完せず、各ステップの `values` には q1、q2、… の順で全物理量を含めます。無効な値は `null`、該当ステップが0件の場合は `samples: []` です。既存の 1 MiB のファイル応答上限を超える要求は `response_too_large` を返します。

設定は操作権限を必要とし、Editor の Apply を経由します。ファイル要求の `request_id` に対応する WebSocket の `ApplyId` を照合し、CS では設定の受理、IS では観測点ファイルの保存を確認して結果を返します。返す座標はサーバが保持する単精度の適用値です。いずれのコマンドもタイムステップを更新しません。

`GetState` の `result.plot_over_line` は `enabled`、`resolution`、`variable`（未選択時は `null`）、`start_point` と `end_point`（各 `translation` と `coords`）を含みます。
現在の GUI 入力値と適用済みスナップショットの差分を `has_unapplied_changes` で示します。比較対象は Enable、Resolution、Target、始点・終点の Coords です。Translation だけの変化は含みません。`false` でも Server 設定の確定や操作権限は保証されません。

`SetPlotOverLinePoints` は GUI に未適用の変更がある場合はエラーを返します。GUI の範囲と精度を適用し、差分がなければ送信せずに適用済み設定を返します。変更がある場合は差分だけを送信し、ApplyId が一致する成功応答を待ちます。待機中は GUI と VR からの設定変更を制限します。物理量とタイムステップは変更しません。

`SetPlotOverLinePoints` は、`Initialize` で `Enable`、`Resolution`、`Target`、`StartCoords`、`EndCoords` をすべて受信するまで `plot_over_line_apply_failed` を返します。後から接続したクライアントも同様です。Apply がタイムアウトすると `plot_over_line_apply_timeout` を返し、自動再送は行いません。再接続・再初期化で全設定を受信するまで、差分の有無にかかわらず設定変更を拒否します。通常の差分通知や遅延した Apply 応答では解除しません。

`Initialize` で受信した `StartCoords` または `EndCoords` のいずれかの成分が対応する GUI 入力欄の範囲外の場合も、`SetPlotOverLinePoints` は `plot_over_line_apply_failed` を返します。最小値と最大値は範囲に含み、範囲内での小数桁の丸めは許容します。

`GetPlotOverLineResult` は描画時のステップと1系列の全点を返します。Server から受信した JSON の `null` は 0 として扱います。マスク外の点も残し、その `value_on_line` は `null` とします。内部の非有限値は両軸とも `null` で返します。未描画時は `has_result=false`、現在のステップと空配列を返します。

`GetState` の `result.plot_over_time` は `enabled`、`variable`（例 `"q1"`。未選択時は `null`）、`translation`、`coords` を含みます。初回 Apply 前は有効な初期設定、以降は最後に適用された値を返します。MCP から観測点を設定しても物理量の選択は確定しません。

### その他のコマンド

PythonのMCPツール`get_state`は`GetState`を送り、上記の**応答エンベロープ全体**をdictとして返します。

### Glyph Editor

`SetGlyphParameter` の `Arguments` は省略可能です。各引数はキーごと省略できます。明示的な `null` は `invalid_arguments` です。指定値と適用済みの保持値を合成し、変更後のモードで検証します。

| ファイル通信キー | 型・範囲 |
| --- | --- |
| `Type` | `Arrow`、`Diamond`、`Sphere` |
| `ScaleFactor` | 0～99.99 の有限数、小数点以下 2 桁まで |
| `Direction1`、`Direction2`、`Direction3` | `q1`～`qN`。省略値も含めて 3 成分が互いに異なること |
| `SizeMode`、`ColorDataMode` | `Constant`、`Variable Array` |
| `SizeVariables`、`ColorDataVariables` | 対応するモードが `Variable Array` の場合に指定できる物理量名の配列。長さは 1～N、順序を維持し、重複可。配列長を Number of Variables に使用 |
| `DistributionMode` | `Uniform`、`All Points`、`Every Nth Point` |
| `NumberOfSamplePoints`、`Seed` | `Uniform` の場合のみ指定可能な整数。順に 1～10000000、0～9999999 |
| `Stride` | `Every Nth Point` の場合のみ指定可能な 1～99 の整数 |
| `ColorMapPreset` | `ListColorMapPresets` が返す名前と完全一致する文字列。Color Data Mode を問わず指定可能 |

N は現在のデータセットの物理量数です。全 14 項目が任意です。`All Points` ではサンプル点数、シード、Stride を指定できません。

```json
{"version":1,"request_id":"7d0c2f0e-3b1a-4c58-9e6f-2a4b1c7d9e30","Command":"SetGlyphParameter","Arguments":{"Type":"Sphere","ScaleFactor":1.5,"SizeMode":"Variable Array","SizeVariables":["q1","q2"],"ColorMapPreset":"Viridis (matplotlib)"}}
```

成功時の `result` は設定差分の有無を示す `Changed`、更新したステップ番号または `null` を示す `TimeStep`、および `glyph` を含みます。Python 側では `Changed` と `TimeStep` を `changed` と `time_step` に変換します。

```json
{"Changed":true,"TimeStep":10,"glyph":{"type":"Sphere","scale_factor":1.5,"direction1":"q1","direction2":"q2","direction3":"q3","size_mode":"Variable Array","size_variables":["q1","q2"],"distribution_mode":"Uniform","number_of_sample_points":1000,"seed":1,"stride":3,"color_map":"Viridis (matplotlib)","color_map_rgb":null,"color_mode":"Constant","color_variables":["q1"],"has_unapplied_changes":false}}
```

`GetState` の `result.glyph` は同じ形式です。Client が最後に受信または Apply した値を返し、手動 Apply の値は Client のスナップショットに基づきます。`has_unapplied_changes` は GUI の編集中の値との差を示します。未接続、初期値未取得、物理量数が 3 未満など、取得できないときは `glyph:null` です。プリセットと完全一致する場合は `color_map` に名前を返し、それ以外は `color_map_rgb` にすべての RGB 整数三つ組を元の順序で返します。使わない方の項目は `null` です。

変更時は差分だけを WebSocket で送り、同じ ApplyId を持つ Server 応答と適用値を確認します。CS では同一タイムステップの置換を通知し、今回の RequestId と一致する現在ステップのデータが適用されるまで待ちます。IS は Server が Glyph パラメータファイルを書き終えた時点で Apply を確認でき、タイムステップ更新は省略します。GPU 描画および IS のシミュレーション側のデータ生成は同期完了条件の対象外です。CS は既存の単発データ要求を使うため、Plot Over Line などの有効な更新処理も実行されます。変更なしの場合は通常、送信せず `Changed:false`、`TimeStep:null` を返します。CS で Apply に成功してデータ更新だけが失敗した場合は、差分なしの要求で現在ステップの更新を再試行できます。

| エラー | 条件 |
| --- | --- |
| `invalid_arguments` | 未定義の引数、型、値、物理量、配列、モードの組み合わせが不正 |
| `not_connected`、`permission_denied`、`glyph_unavailable` | 未接続、権限なし、または利用可能な初期設定がない |
| `glyph_unapplied_changes` | Glyph Editor に未 Apply の編集がある |
| `color_map_presets_unavailable` | プリセット定義を取得できない |
| `glyph_apply_failed`、`glyph_apply_timeout` | GUI・送信・Server で失敗、または応答期限内に適用を確認できない |
| `glyph_refresh_unsupported` | CS の更新が必要で、Server が RequestId 付き Glyph 更新に対応していない |
| `button_disabled`、`data_request_in_progress`、`time_step_unavailable` | CS で単発更新不可、別のデータ要求中、または表示中のステップがない |
| `server_disconnected`、`data_request_discarded`、`time_step_timeout`、`time_step_mismatch` | 処理中の切断、データの破棄、適用待ちの期限切れ、または要求ステップとの不一致 |

Apply 応答の待機は 10 秒、CS のデータ適用の待機は 100 秒です。Apply 応答がタイムアウトした場合は Server の適用状態が不明です。再接続・再初期化して設定を確認してください。Apply 確認後の更新エラーでは適用済みの設定を維持します。更新のタイムアウト後は遅い応答を待たずに、空の引数で現在ステップの更新だけを新しい RequestId で再試行できます。期限切れの ID は、再試行中や通常再生中に届いても使用しません。通常の配信はこの更新の完了確認に使用しません。

WebSocket では、対応 Server が CS の初期化通知に `GlyphRefreshProtocolVersion: 1` を付けます。CS の Glyph 更新は、置換通知の直後に `RequestDataAt` へ新しい小文字 UUID の `RequestId` を付けて送ります。要求元の `/text` への BINARY メッセージは `PBGF`（4バイト）、版（1バイト）、RequestId（ASCII 36バイト）、本体長（符号なし64ビット、ビッグエンディアン）、既存のバイナリ本体の順です。他クライアントへは既存の `/binary` 配信を使用します。失敗時は要求元に `Event: RequestDataAt`、`RequestId`、`Status: false`、`Message` を返します。


PBVRからの失敗はok:false、Pythonの設定・I/O・不正応答・期限超過はMCPツールの例外として返ります。
`result` の `user_id`、`logged_in_user_ids`、`operator_id` は Communication が認識している自分の ID、ログイン中の ID 一覧、操作権限者の ID です。ID は整数で、一覧は昇順です。未接続時は ID が `null`、一覧が `[]` になります。操作権限者がいないときは `operator_id` が `null` になります。
MCPツール`set_repetition_level`は公開引数`repetition_level`を`Arguments.RepetitionLevel`に変換して`SetRepetitionLevel`を送ります。
GUIスレッドがRepetition Level Controlの入力範囲と操作可否を確認し、Applyを実行します。
リピートレベルは、描画結果を平均化してノイズを低減するための描画の繰り返し回数を指す。
ファイル応答の`result.RepetitionLevel`にはコンポジタから読み戻した値が入ります。Pythonはこの値を
`{"repetition_level":8}`の形式でMCPへ返し、PBVRが拒否した場合はエラーコードとメッセージをツールエラーとして返します。
タイムアウトは応答が期限までに観測できなかったことだけを意味します。
ロック取得後の送信から待機終了までを1要求として直列化し、待ち行列の待ち時間は期限に含みません。
キャンセル時も実行中のファイル処理の終了を待ってからロックを解放します。

## Preference

| Command | Arguments | 成功時の result |
|---|---|---|
| `SetColorMapBar` | `IsDisplay`（真偽値）、`Caption`（文字列）、`OrientationType`（0 = Horizontal、1 = Vertical） | `display`、`caption`、`orientation_type` |
| `SetOrientationAxis` | `IsDisplay`（真偽値）、`AxisType`（0 = CorneredAxis、1 = CenteredAxis、2 = NoneAxis）、`BoxType`（0 = WiredBox、1 = SolidBox） | `display`、`axis_type`、`box_type` |
| `SetBackGroundColor` | `Color`（RGB 配列） | `color` |
| `SetResolution` | `Width`（310～3840）、`Height`（310～2160）。どちらも論理ピクセル単位の整数 | `width`、`height` |
| `SetLabel` | `ShowFps`（FPS 表示の真偽値）、`ShowTimeStep`（現在のタイムステップ表示の真偽値） | `show_fps`、`show_time_step` |
| `SetFontColor` | `Color`（RGB 配列） | `color` |

各引数は必須です。RGB は赤・緑・青の順で各 0～255 の整数を指定します。ファイル要求の全引数を検証してから GUI スレッドで適用します。凡例バーとオリエンテーションボックスは非表示時もキャプションや向き、形式を適用します。Python は対応する要求の成功応答を待ち、描画側で確認した値を返します。入力が不正な場合は `invalid_arguments`、読み戻し値が要求に一致しない場合は `preference_apply_failed` を返します。寸法が一致しない場合は `resolution_mismatch` とし、エラーメッセージに実寸の幅と高さを含めます。

`GetState` の `result.color_map_bar`、`result.orientation_axis`、`result.labels` は対応する成功応答と同じ項目を持ちます。`result.background_color` と `result.font_color` は RGB 配列です。実寸は `result.viewport.width` と `result.viewport.height` で確認できます。

## Animation Control

| Command | Arguments | 成功時の result |
|---|---|---|
| `SetAnimationImageCapture` | `image_capture`（真偽値）、`image_file_name`（ベース名の文字列） | 適用後の `image_capture`、`image_file_name` |
| `SetAnimationInterpolation` | `interpolation`（1～1000 の整数） | 適用後の `interpolation` |
| `GetAnimationKeyFrame` | 省略または空オブジェクト | 末尾への登録後の `total_key_frames` |
| `DeleteAnimationKeyFrame` | 省略または空オブジェクト | 末尾の 1 件を削除した後の `total_key_frames` |
| `DeleteAnimationAllKeyFrames` | 省略または空オブジェクト | `total_key_frames` が 0 |
| `PlayAnimation` | 省略または空オブジェクト | 切り替え直後の `playing`（真偽値）と `total_key_frames` |
| `SaveAnimationKeyFrames` | `file_path`（PBVR 側の保存先） | 書き込み確定後の絶対パス `file_path` |
| `LoadAnimationKeyFrames` | `file_path`（PBVR 側の読み込み元） | 置き換え後の `total_key_frames`、`total_animation_frames` |

8 コマンドとも書き込み操作です。Python は今回の `request_id` に対する PBVR の成功応答から結果を返します。失敗時は PBVR のエラーコードとメッセージをツールエラーにします。

末尾削除の対象がない場合は `no_key_frames`、ファイル操作に失敗した場合は `animation_save_failed` または `animation_load_failed` を返します。読み込みに失敗した場合は元の一覧を保持します。再生開始には 2 件以上のキーフレームが必要です。再生開始と停止は切り替え時点で応答します。

`GetState` の `result.animation_control` には `image_capture`、`image_file_name`、`interpolation`、`total_key_frames`、`total_animation_frames` が入ります。総フレーム数はキーフレームが 0 件または 1 件の場合は 0、2 件以上の場合は `1 + (total_key_frames - 1) * interpolation` です。

## 要求のキャンセル

Pythonの要求管理処理はキャンセル時にスレッド安全なEventを通知し、AnyIOのshield付き
CancelScope内でファイル処理タスクをasyncio.shieldで待ちます。繰り返しの直接キャンセルも
受け止め、実際のファイル処理が終了するまでロックを保持します。ファイル処理スレッドは
送信前・読み取りの区切り・応答待ちで通知を確認し、通常は期限を待たず終了します。
ただし、実行中のOSファイルI/Oを即時に中断する保証はありません。
送信直前の確認で通知を検知すれば要求は書き込みません。その確認とwrite/flushとの間に
通知が届く競合では送信され得ます。送信済み要求の削除・取り消し・再送はしません。
送信済みの`set_repetition_level`は、MCPホストでのキャンセル後にもPBVRで実行されることがあります。
送信済みの`connect`も、MCPホストでのキャンセル後に接続が確立することがあります。
送信済みの`initialize`は、MCPホストでのキャンセル後にも初回導通が完了することがあります。
送信済みの`disconnect`は、MCPホストでのキャンセル後にも切断が完了することがあります。
キャンセルした要求の遅延応答も、後続要求とはrequest_idで区別します。

PBVRは監視開始時のcommand.txt末尾を読み取り開始位置とします。
既存の最終行が未完なら、その続きも次のLFまで破棄し、開始前の要求を実行しません。
Pythonは要求前のstructured.log末尾から追尾し、IDの異なる応答を無視します。
自動再送はありません。PBVR再起動時に取り逃がした要求はタイムアウトします。
次に利用者が明示的に呼び出すget_stateは新しいIDになり、新セッションの応答を受け取れます。

## `SetPointSize`

MCPツール `set_point_size` は、公開引数 `point_size` をファイル要求の `Arguments.PointSize` に変換します。値は 0.01～99.99 の範囲で小数第2位まで指定できます。PBVR は GUI スレッドで Point Size Control の範囲と精度を検証し、不正なファイル要求には `invalid_arguments` を返します。

要求処理時点でシーンに登録済みの Server Point Object（CS／IS）、KVSML の Point Object、LAS・PTS の点群に適用します。後から新規登録する点群には引き継ぎません。同じ値を再指定すると、その時点の対象に再適用します。対象が0件でもウィジェットへの設定は成功します。

適用と再描画要求の発行後、ファイル応答の `result.PointSize` にウィジェットから読み戻した値を格納します。MCP クライアントには `{"point_size":1.5}` のように返します。

## `SetShading`

MCP ツール `set_shading` は、指定された項目を同名の `Arguments` キーとして送ります。少なくとも1項目が必要です。PBVR は GUI スレッドで全引数を検証し、省略された項目は現在値を維持します。

| キー | 許容値 |
|---|---|
| shading_type | 文字列。値は `None`、`Lambert`、`Phong`、`Blinn-Phong` |
| ambient、diffuse、specular | 0～1 の数値。小数第2位まで |
| shininess | 0～100 の数値。小数第2位まで |

対象のレンダラーへ適用して再描画を要求し、Shading Control から読み戻した設定一式を返します。ファイル応答の `result`、MCP ツールの成功応答、`get_state` の `result.shading` は同じ項目を持ちます。`None` で保持される係数と、Lambert で保持される Specular および Shininess は、現在の描画には影響しません。

要求例

```json
{"version":1,"request_id":"cd1a7ca5-d353-4489-ad1a-3451037329fe","Command":"SetShading","Arguments":{"shading_type":"None","ambient":0.5}}
```

成功時の `result` の例

```json
{"shading_type":"None","ambient":0.5,"diffuse":0.6,"specular":0.6,"shininess":30}
```

引数が空の場合や、キー、型、範囲、桁数が不正な場合は、設定を変更せず `invalid_arguments` を返します。適用後の設定が要求値と一致しない場合は `shading_apply_failed` を返します。

## `SetVolumeTransform`

MCP ツール `set_volume_transform` は、3項目を同名の `Arguments` キーとして送ります。すべての値は有限の数値で、小数第2位まで指定できます。

| キー | 許容値 |
|---|---|
| Translation | `XAxis`、`YAxis`、`ZAxis` を含むオブジェクト。各軸は −50000～50000 |
| Scale | 0.01～99.99 の倍率。全軸に同じ倍率を適用 |
| Rotation | `XAxis`、`YAxis`、`ZAxis` を含むオブジェクト。各軸は −360～360 度 |

PBVR は GUI スレッドで全引数を検証し、既存の Apply と同じくシーンをリセットして、平行移動、等方拡大・縮小、回転を適用します。回転の正方向は右手系で、固定座標軸の X、Y、Z の順に回転します。再描画を要求した後、GUI から読み戻した設定をファイル応答の `result` と MCP ツールの成功応答に返します。キーの不足や型・範囲・精度の不正がある要求には、設定を変更せず `invalid_arguments` を返します。

要求例

```json
{"version":1,"request_id":"0a8e2427-c923-4688-9c8d-d91ba621ee08","Command":"SetVolumeTransform","Arguments":{"Translation":{"XAxis":0.25,"YAxis":-0.5,"ZAxis":0},"Scale":0.75,"Rotation":{"XAxis":-30,"YAxis":0,"ZAxis":15}}}
```

成功時の `result` の例

```json
{"Translation":{"XAxis":0.25,"YAxis":-0.5,"ZAxis":0},"Scale":0.75,"Rotation":{"XAxis":-30,"YAxis":0,"ZAxis":15}}
```

## `GetScreenshot`

```json
{"version":1,"request_id":"61a7a5b9-f746-469e-92cb-a96a371ea369","Command":"GetScreenshot"}
```

GUIスレッドで可視化領域を撮影し、MCPワーカーでPNGへの変換とBase64化を行います。成功応答の`result`には次の値が入ります。

| キー | 型・意味 |
|---|---|
| `ImageData` | 標準Base64の文字列。PNG画像のバイト列をエンコードしたもの |
| `Width` | 画像の横幅（ピクセル単位の正の整数） |
| `Height` | 画像の高さ（ピクセル単位の正の整数） |

応答全体が1 MiB（末尾のLFを除く）を超える場合は、縦横比を保って段階的に縮小します。寸法は返した画像の値です。
画像データを含む成功応答を`structured.log`へ追記します。MCPドックには要求ID、寸法、PNGのバイト数を表示します。
送信済みの要求は、MCPホストでのキャンセル後にも撮影とログへの追記が行われることがあります。
Pythonの`get_screenshot`は要求IDが一致する成功応答からBase64とPNGのシグネチャを確認し、
MCPの`content`に`type: "image"`、`mimeType: "image/png"`の要素を1件返します。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | `Arguments`に空のオブジェクト以外の値を指定した |
| `screen_unavailable` | 可視化領域のOpenGLが未初期化、または利用できない |
| `screenshot_capture_failed` | 可視化領域の撮影に失敗した |
| `screenshot_encode_failed` | PNGへの変換、または画像の縮小に失敗した |
| `screenshot_too_large` | 縮小しても応答が1 MiBに収まらない |

PBVRの失敗応答は、エラーコードとメッセージを含むMCPツールエラーとして返ります。

## `ListColorMapPresets`

```json
{"version":1,"request_id":"7d0c2f0e-3b1a-4c58-9e6f-2a4b1c7d9e30","Command":"ListColorMapPresets"}
```

MCP ツール `list_color_map_presets` は引数なしで `ListColorMapPresets` を送ります。
GUI スレッドで Color Map Editor の Preset タブと同じ定義（`DefaultColorMap.json`）を読み、プリセット名の配列を Preset タブの表示順で `result.ColorMapPresets` に返します。
PBVR サーバへの接続やデータの登録は不要で、GUI の状態は変更しません。
Python の `list_color_map_presets` は成功応答を `{"presets":["KVS Default","Cool to Warm"]}` のような形式に変換します（例は先頭の2件）。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | `Arguments` に空のオブジェクト以外を指定した |
| `color_map_presets_unavailable` | プリセットの定義を読み込めなかった |

PBVR の失敗応答は、エラーコードとメッセージを含む MCP ツールエラーとして返ります。

## `SetColorMapPreset`

```json
{"version":1,"request_id":"2f6a9c14-8b3d-4e57-a1c2-6d9e0f4b7a85","Command":"SetColorMapPreset","Arguments":{"Index":0,"ColorMapPreset":"Viridis (matplotlib)"}}
```

MCP ツール `set_color_map_preset` は `tf_index` を `Arguments.Index` に、`name` を `Arguments.ColorMapPreset` に変換します。`Index` は 0 始まりで、0 が GUI の C1 に対応します。`ColorMapPreset` には `ListColorMapPresets` が返す名前を指定します。

GUI スレッドで対象の伝達関数のカラーマップをプリセットの色に置き換え、Transfer Function Editor の Apply と同じ処理を実行します。Color Map Editor のダイアログは開きません。
Apply は前回の送信からの差分をまとめて送るため、Transfer Function Editor に未適用の変更があれば同時に送信します。
送信済みの設定で対象のカラーマップが指定のプリセットと一致するかを boolean の `result.Applied` で返します。MCP の公開応答は `{"applied":true}` または `{"applied":false}` です。既に同じプリセットが適用済みの場合も `applied` は `true` になります。

Apply だけでは描画は変わりません。反映するには、成功応答を受け取った後で `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡します。
GUI の Apply と同様に、データ要求の処理中でも受け付けます。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | 引数の不足・型違い、伝達関数の数以上の `Index`、または一覧にないプリセット名 |
| `not_connected` | PBVR サーバに接続していない |
| `transfer_function_unavailable` | 初回導通の前で、サーバから伝達関数を受信していない |
| `permission_denied` | Transfer Function Editor を操作できない |

エラー時は伝達関数の設定を変更しません。PBVR のエラーコードとメッセージは MCP ツールエラーとして返ります。

## `SetOpacityMapExpression`

```json
{"version":1,"request_id":"7c1e5a92-3f48-4b6d-9a07-e2d4c8b1f563","Command":"SetOpacityMapExpression","Arguments":{"Index":0,"Expression":"exp(0-((x-0.6)/0.1)^2)"}}
```

MCP ツール `set_opacity_map_expression` は `tf_index` を `Arguments.Index` に、`expression` を `Arguments.Expression` に変換します。`Index` は 0 始まりで、0 が GUI の O1 に対応します。
`Expression` は 1〜500 文字で、半角の英数字、空白、`+ - * / ^ ( ) .` だけを受け付けます。この制限は Python と PBVR の両方で確認します。

式は Opacity Map Editor の Expression タブと同じ手順で評価します。変数は `x` だけで、`x` が 0 から 1 までの 256 点で計算し、結果を 0〜1 に丸めます。
使える関数は `sin`、`cos`、`tan`、`sqrt`、`log`（自然対数）、`exp` です。先頭のマイナスは累乗より先に計算されるため、`-a^2` は `(-a)^2` になります。
GUI スレッドで対象の伝達関数の不透明度マップを評価結果に置き換え、Transfer Function Editor の Apply と同じ処理を実行します。Opacity Map Editor のダイアログは開きません。
Apply は前回の送信からの差分をまとめて送るため、Transfer Function Editor に未適用の変更があれば同時に送信します。

送信済みの設定で対象の不透明度マップが評価結果と一致するかを boolean の `result.Applied` で、その最小値と最大値を数値の `result.MinOpacity` と `result.MaxOpacity` で返します。
MCP の公開応答は `{"applied":true,"min_opacity":0.0,"max_opacity":1.0}` の形です。既に同じ不透明度マップが適用済みの場合も `applied` は `true` になります。

Apply だけでは描画は変わりません。反映するには、成功応答を受け取った後で `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡します。
GUI の Apply と同様に、データ要求の処理中でも受け付けます。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | 引数の不足・型違い、使えない文字を含む式や 500 文字を超える式、伝達関数の数以上の `Index`、式の誤り、または `sqrt(x-0.5)` のように値を計算できない点がある式 |
| `not_connected` | PBVR サーバに接続していない |
| `transfer_function_unavailable` | 初回導通の前で、サーバから伝達関数を受信していない |
| `permission_denied` | Transfer Function Editor を操作できない |

エラー時は伝達関数の設定を変更しません。PBVR のエラーコードとメッセージは MCP ツールエラーとして返ります。
値を計算できない点がある式は、GUI の Expression タブでも入力欄が赤くなり、Opacity Map Palette に反映されません。

## `SetOpacityMapControlPoints`

```json
{"version":1,"request_id":"4e9b7c21-6a05-4d38-b1f2-9c3e8a7d5046","Command":"SetOpacityMapControlPoints","Arguments":{"Index":0,"ControlPoints":[[0,0],[0.12,0],[0.15,0.5],[1,0.5]]}}
```

MCP ツール `set_opacity_map_control_points` は `tf_index` を `Arguments.Index` に、`points` の各点を `[x, opacity]` の組にして `Arguments.ControlPoints` に変換します。`Index` は 0 始まりで、0 が GUI の O1 に対応します。
`ControlPoints` は 2〜256 個で、`x` と `opacity` はどちらも 0〜1 の数値です。同じ `x` の点は、並べ方で結果が変わるので受け付けません。Control Points タブは単精度で計算するため、単精度で同じ値になる `x` も同じ点として扱います。

不透明度マップは Opacity Map Editor の Control Points タブと同じ手順で作ります。点を `x` の昇順に並べて直線で結び、`x` が 0 から 1 までの 256 点の値にします。最初の点より左は最初の点の値、最後の点より右は最後の点の値になります。
GUI スレッドで対象の伝達関数の不透明度マップをこの結果に置き換え、Transfer Function Editor の Apply と同じ処理を実行します。Opacity Map Editor のダイアログは開かず、Control Points タブの表も変更しません。
Apply は前回の送信からの差分をまとめて送るため、Transfer Function Editor に未適用の変更があれば同時に送信します。

送信済みの設定で対象の不透明度マップが制御点を結んだ折れ線と一致するかを boolean の `result.Applied` で、その最小値と最大値を数値の `result.MinOpacity` と `result.MaxOpacity` で返します。
MCP の公開応答は `{"applied":true,"min_opacity":0.0,"max_opacity":0.5}` の形です。既に同じ不透明度マップが適用済みの場合も `applied` は `true` になります。

Apply だけでは描画は変わりません。反映するには、成功応答を受け取った後で `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡します。
GUI の Apply と同様に、データ要求の処理中でも受け付けます。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | 引数の不足・型違い、伝達関数の数以上の `Index`、2〜256 個でない点数、0〜1 の外の値、または同じ `x` の点 |
| `not_connected` | PBVR サーバに接続していない |
| `transfer_function_unavailable` | 初回導通の前で、サーバから伝達関数を受信していない |
| `permission_denied` | Transfer Function Editor を操作できない |

エラー時は伝達関数の設定を変更しません。PBVR のエラーコードとメッセージは MCP ツールエラーとして返ります。
GUI の Control Points タブでは、`nan` や `inf` と入力した行を、数値でない行と同じく無視します。

## `SetTransferFunctionRange`

```json
{"version":1,"request_id":"b83d2f6e-1c47-4a95-8e30-5f9a7d2c4b16","Command":"SetTransferFunctionRange","Arguments":{"Index":0,"ColorRangeMode":1,"ColorUserRangeMin":0.2,"ColorUserRangeMax":0.8}}
```

MCP ツール `set_transfer_function_range` は `tf_index` を `Arguments.Index` に変換します。`Index` は 0 始まりで、0 が GUI の C1 と O1 に対応します。
範囲の指定には、Transfer Function Editor がサーバへ送るキーをそのまま使います。`channel` が `color` のときは `ColorRangeMode`、`ColorUserRangeMin`、`ColorUserRangeMax`、`opacity` のときは `OpacityRangeMode`、`OpacityUserRangeMin`、`OpacityUserRangeMax` です。1回の要求で指定できるのは色と不透明度のどちらか一方です。

`ColorRangeMode` と `OpacityRangeMode` は、1 が User Defined Min Max（`mode` の `user`）、2 が Server Side Min Max（`mode` の `server`）です。
1 のときは `UserRangeMin` と `UserRangeMax` が必須で、`range_min` と `range_max` を渡します。2 のときはどちらも指定しません。
`UserRangeMin` と `UserRangeMax` は、User Defined Min Max の入力欄と同じ上下限（-1e17〜1e17）と桁数（小数第8位への丸め）で扱います。丸めた後の最小が最大以上の場合と、サーバが扱う単精度で最小と最大を区別できない場合は受け付けません。

GUI スレッドで対象の伝達関数の範囲の決め方と値を置き換え、Transfer Function Editor の Apply と同じ処理を実行します。カラーマップ、不透明度マップ、変数は変更しません。
Apply は前回の送信からの差分をまとめて送るため、Transfer Function Editor に未適用の変更があれば同時に送信します。

成功応答の例です。色を指定した場合は `Color` で始まるキー、不透明度を指定した場合は `Opacity` で始まるキーが入ります。

```json
{"Applied":true,"ColorRangeMode":1,"ColorUserRangeMin":0.2,"ColorUserRangeMax":0.8,"ColorServerRangeMin":0,"ColorServerRangeMax":1}
```

`Applied` は、送信済みの設定が指定した範囲の決め方と値に一致するかを表す boolean です。`RangeMode`、`UserRangeMin`、`UserRangeMax` は送信済みの設定、`ServerRangeMin` と `ServerRangeMax` は直近のデータ要求でサーバから届いたデータの最小・最大です。
MCP の公開応答は `{"applied":true,"mode":"user","user_min":0.2,"user_max":0.8,"server_min":0.0,"server_max":1.0}` の形です。既に同じ範囲が適用済みの場合も `applied` は `true` になります。

Apply だけでは描画は変わりません。反映するには、成功応答を受け取った後で `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡します。
GUI の Apply と同様に、データ要求の処理中でも受け付けます。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | 引数の不足・型違い、色と不透明度の両方を含む指定やどちらも含まない指定、伝達関数の数以上の `Index`、上下限を超える値、または最小が最大以上の範囲 |
| `not_connected` | PBVR サーバに接続していない |
| `transfer_function_unavailable` | 初回導通の前で、サーバから伝達関数を受信していない |
| `permission_denied` | Transfer Function Editor を操作できない |

エラー時は伝達関数の設定を変更しません。PBVR のエラーコードとメッセージは MCP ツールエラーとして返ります。
最小と最大の大小は MCP の要求でだけ確認します。GUI の入力欄の動作は変わりません。

## `SetTransferFunctionVariable`

```json
{"version":1,"request_id":"b3d2f6a1-58c4-4e07-9a6b-2f1e7c9d4a35","Command":"SetTransferFunctionVariable","Arguments":{"Index":0,"ColorVariable":"sqrt(q1^2+q2^2+q3^2)"}}
```

MCP ツール `set_transfer_function_variable` は `tf_index` を `Arguments.Index` に変換します。`Index` は 0 始まりで、0 が GUI の C1 と O1 に対応します。
変数の式 `variable` は、Transfer Function Editor がサーバへ送るキーをそのまま使い、`channel` が `color` のときは `ColorVariable`、`opacity` のときは `OpacityVariable` で渡します。1回の要求で指定できるのは色と不透明度のどちらか一方です。

サーバは変数の式を検査せずに読み取り、誤った式では異常終了したり、別の式として計算したりします。このため PBVR は、送る前に次の決まりで式を確かめます。

- 使える名前は、座標の `x`、`y`、`z`（大文字でもよい）、データの成分の `q1`〜`qN`（N はサーバから届いたデータの成分数。最大 23）、勾配の `dq1x`、`dq1y`、`dq1z`（`q2` 以降も同じ）です。
- 演算子は `+ - * / ^` と括弧です。関数は `sqrt`、`cbrt`、`log`、`log10`、`exp`、`abs`、`floor`、`ceil`、`sin`、`cos`、`tan`、`asin`、`acos`、`atan`、`sinh`、`cosh`、`tanh`、`asinh`、`acosh`、`atanh`、`heavi`、`rect`（`rectfunc` とも書けます）と、引数が 2 つの `sigmoid`、`gauss`、`min`、`max` です。
- マイナスの符号は、式の先頭と `(` の直後にだけ書けます。それ以外は `q1*(-1)` のように括弧を使います。
- 数値は `0.5` や `1e3` のように数字から始めます。単精度で表せない大きさの数値は使えません。
- 式の長さは、括弧を除いた語（数値、名前、演算子、関数、カンマ）が 127 個まで、括弧を含めて 255 個までです（サーバの上限）。

MCP ツールは、使える文字（半角の英数字、`+ - * / ^ ( ) , .`、空白）と 500 文字までの長さを送信前に確かめます。名前や関数に英大文字を使った式（`x`、`y`、`z` の大文字を除く）は、PBVR が理由を付けて返します。

GUI スレッドで対象の伝達関数の変数を置き換え、Transfer Function Editor の Apply と同じ処理を実行します。式は書かれたとおりに設定し、Transfer Function Editor の変数欄にも表示されます。値の範囲、カラーマップ、不透明度マップは変更しません。
Apply は前回の送信からの差分をまとめて送るため、Transfer Function Editor に未適用の変更があれば同時に送信します。GUI の変数欄に入力された式は、この確認の対象ではありません。

送信済みの設定で対象の変数が指定した式と一致するかを boolean の `result.Applied` で、送信済みの設定に入っている式を、要求と同じキー（`result.ColorVariable` または `result.OpacityVariable`）の文字列で返します。
MCP の公開応答は `{"applied":true,"variable":"sqrt(q1^2+q2^2+q3^2)"}` の形です。既に同じ式が適用済みの場合も `applied` は `true` になります。

Apply だけでは描画は変わりません。反映するには、成功応答を受け取った後で `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡します。
値の範囲は変わらないので、変数に合わせて `SetTransferFunctionRange` で設定します。Server Side Min Max にしておくと、次のデータ要求でサーバが新しい変数の最小・最大を求めて範囲にします。
GUI の Apply と同様に、データ要求の処理中でも受け付けます。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | 引数の不足・型違い、色と不透明度の両方を含む指定やどちらも含まない指定、伝達関数の数以上の `Index`、または式の誤り（空の式、使えない名前や文字、データにない成分、式の形の誤り、大きすぎる数値、長すぎる式）。式の誤りでは、該当する名前や語をメッセージに入れる |
| `not_connected` | PBVR サーバに接続していない |
| `transfer_function_unavailable` | 初回導通の前で、サーバから伝達関数またはデータの成分数を受信していない |
| `permission_denied` | Transfer Function Editor を操作できない |

エラー時は伝達関数の設定を変更しません。PBVR のエラーコードとメッセージは MCP ツールエラーとして返ります。

## `SetColorMapSelectorToolBar`

MCP ツール `set_color_map_selector_tool_bar` は、公開引数 `index` を `Arguments.Index` に変換します。値は現在の ColorMapSelectorToolBar の選択肢を指す 0 始まりの整数です。

GUI スレッドで選択し、既存の選択変更処理で凡例のカラーマップと、範囲設定に応じた Server Side MinMax または User Defined MinMax を更新します。選択済みの項目を再指定した場合も成功します。ファイル応答の `result` と MCP ツールの成功応答は、コンボボックスから読み戻した `selected_label` と `selected_index` を返します。たとえば通常モードの `index: 1` では `{"selected_label":"C2","selected_index":1}` を返します。描画完了は待ちません。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | `Index` が不足、整数でない、または現在の選択肢の範囲外。選択肢が空の場合や余分な引数がある場合も含む |
| `selection_failed` | 適用後に読み戻したインデックスが指定値と異なる |

## `OperatePlayBackControlToolBar`

```json
{"version":1,"request_id":"154f29bd-e0a8-4046-9e73-455c9999d1e8","Command":"OperatePlayBackControlToolBar","Arguments":{"Button":"jump"}}
```

MCP ツール `operate_play_back_control_tool_bar` は公開引数 `button` を `Arguments.Button` に変換し、現行 GUI のボタン操作を実行します。
`first` と `last` は、それぞれ Min 欄と Max 欄に設定されたステップのデータを要求します。

| `Button` | 完了条件 | ファイル応答の `result` 例 | MCP 応答例 |
|---|---|---|---|
| `first`、`previous`、`next`、`last`、`jump` | その操作で要求したデータを適用した時点 | `{"Button":"jump","TimeStep":8}` | `{"button":"jump","time_step":8}` |
| `reverse`、`play`、`keepLast`、`loop` | ボタンの切り替えを適用した時点 | `{"Button":"keepLast","Checked":true}` | `{"button":"keepLast","checked":true}` |

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | `Button` が未指定、文字列以外、または定義外の値 |
| `button_disabled` | 指定したボタンが GUI で無効 |
| `data_request_in_progress` | 先行するデータ要求の処理中に単発操作を要求した |
| `data_request_discarded` | データが存在しないなどの理由で要求が破棄された |
| `time_step_timeout` | GUI が110秒以内に単発操作の適用を確認できなかった。データ要求は引き続き完了する場合がある |

## `OperateTimeStepControlToolBar`

```json
{"version":1,"request_id":"02b87acf-b271-4a4d-9a65-e5b019a1cad9","Command":"OperateTimeStepControlToolBar","Arguments":{"Parameter":"step_interval","Value":250}}
```

MCP ツール `operate_time_step_control_tool_bar` は、公開引数 `parameter` と `value` をそれぞれ `Arguments.Parameter` と `Arguments.Value` に変換します。
`Value` は符号付き 32 ビット整数です。GUI スレッドで指定値を検証して適用し、同じ `request_id` に `{"Changed":true}` または `{"Changed":false}` を `result` として返します。
MCP 応答は `{"changed":true}` または `{"changed":false}` です。有効な現在値を再指定した場合は成功し、`changed` は `false` になります。
Min・Max の変更で Next Time Step が新しい範囲の外に出た場合は、既存の GUI 操作と同様に範囲内に調整されます。

| `Parameter` | 設定する値 |
|---|---|
| `min`、`max` | 登録済みオブジェクトのタイムステップ範囲内で、設定後に Min が Max 以下となる値 |
| `step_interval` | Play と Reverse の更新周期（0〜60000 ミリ秒） |

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | 引数の不足・型違い・定義外の種別、許容範囲外の値、または Min が Max を超える指定 |
| `time_step_range_unavailable` | タイムステップ範囲を確定できない状態での `min` または `max` の指定 |
| `permission_denied` | 指定した設定欄が GUI で無効 |

エラー時は設定欄の値を維持します。PBVR のエラーコードとメッセージは MCP ツールエラーとして返ります。

## `LoadObject`

MCP ツール `load_object` は `file_path` を `Arguments.File` に変換します。Local と LocalClientAndServer では PBVR クライアント上、リモート CS とリモート IS では PBVR サーバ上の絶対パスを1件指定します。ファイル名は `<接頭辞>_<5桁のタイムステップ>.<拡張子>` 形式です。

ObjectEditor に時系列を登録し、登録済みの場合は既存の行を使います。リモートでは要求に対応する `SelectedFile` 応答を受信し、返された UUID が ObjectEditor に登録されたことを確認します。全モードで登録確認後に全行の未適用変更を適用し、完了後に `result.ObjectRegistered` を `true` で返します。MCP の公開応答は `{"registered":true}` です。サーバ接続中は、適用メッセージを送信キューに追加した後にクライアント側の変更を確定します。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | 引数の個数・型、またはローカルパスの形式が不正 |
| `permission_denied` | ObjectEditor の Browse または Apply が無効 |
| `unsupported_viz_mode` | 現在の可視化モードが登録に対応していない |
| `local_object_load_failed` | ローカルファイルが存在しない、形式が未対応、または読み込みに失敗 |
| `remote_object_load_failed` | サーバがリモートファイルを登録できなかった |
| `not_connected` | リモート登録に必要なサーバ接続がない |
| `object_load_in_progress` | 先行するリモート登録応答を待機中 |
| `object_load_send_failed` | リモート登録要求を送信キューに追加できなかった |
| `server_disconnected` | リモート登録または適用の完了前にサーバが切断された |
| `object_load_timeout` | リモート登録応答を期限までに確認できなかった |
| `object_not_registered` | 対象オブジェクトの登録を確認できなかった |
| `object_apply_failed` | サーバ向けメッセージを送信キューに追加できず、編集が未適用のまま残った。追加した行は再試行で再利用する |

可視化するには、成功応答を受け取った後で `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡します。

## `DeleteObject`

MCP ツール `delete_object` は、`get_state` の `result.objects[].uuid` から取得した `uuid` を `Arguments.UUID` に変換します。GUI スレッドで対象を ObjectEditor と描画シーンから削除します。対象が唯一の適用済み Focus であれば残った先頭行へ移します。適用済み Focus の全行を含む表示座標範囲を使い、該当行がなければ直前の範囲を保持します。

サーバ管理の対象では、WebSocket の `ObjectDelete` に `RequestId` と `UUID` を指定します。共有オブジェクトに Focus を移す場合は `FocusUUID` も指定し、サーバは移行先を検証した上で削除と Focus 更新を行います。成功応答の `RequestId`、`UUID`、`Status: true`、`Deleted: true` を照合します。サーバは削除通知を購読クライアントに配信します。要求元は ObjectEditor に対象行が残っていないことと削除後の表示状態を確定し、`result.UUID` と `result.Deleted: true` を返します。MCP の公開応答は `{"uuid":"<対象のUUID>","deleted":true}` です。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | 引数の個数・型が不正、UUID が空、またはヌル文字を含む |
| `permission_denied` | ObjectEditor の Delete が無効 |
| `object_not_found` | 指定 UUID の行が存在しない |
| `object_delete_busy` | 先行するサーバ削除応答を待機中 |
| `server_disconnected` | 削除に必要なサーバ接続がない、または応答待ちの間に切断された |
| `object_delete_send_failed` | 削除要求または共有 Focus 更新を送信キューに追加できなかった |
| `remote_object_delete_failed` | サーバが削除成功を返さなかった |
| `object_delete_timeout` | サーバの削除応答を期限までに確認できなかった |
| `object_delete_failed` | 応答の UUID が一致しない、または ObjectEditor で削除を確認できなかった |

## `SetDisplay`

MCP ツール `set_display` は `object_uuid` を `Arguments.UUID` に、boolean の `display` を `Arguments.IsDisplay` に変換します。`object_uuid` には `get_state` の `result.objects[].uuid` を指定します。

GUI スレッドで指定行の表示設定を適用し、モデルと表示列のチェック状態が指定値と一致するかを boolean の `result.Applied` で返します。MCP の公開応答は `{"applied":true}` または `{"applied":false}` です。既に指定値と一致している場合も `applied` は `true` になります。サーバ管理オブジェクトの表示設定を変更する場合は、クライアントでの適用前に既存の ObjectEditor メッセージを送信キューに追加します。

非表示にすると、読み込み済みの描画オブジェクトも非表示になります。表示時は現在のタイムステップと Keep Initial / Keep Final の設定に対応する読み込み済みデータを描画します。対応するデータが未読み込みの場合は、`operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡して読み込みます。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | UUID または boolean の表示設定が不足している、もしくは引数の形式が不正 |
| `permission_denied` | ObjectEditor の表示設定を操作できない |
| `object_not_found` | 指定した UUID に対応する行が存在しない |
| `object_apply_failed` | サーバ向けの表示設定を送信キューに追加できない |

## `SetKeepInitial`

MCP ツール `set_keep_initial` は、`get_state` の `result.objects[].uuid` から取得した `object_uuid` を `Arguments.UUID` に、boolean の `keep_initial` を `Arguments.IsKeepInitial` に変換します。

GUI スレッドで対象行のモデルとチェック状態の一致を確認し、同じ `request_id` の成功応答に `result.UUID` と `result.IsKeepInitial` を返します。値がすでに一致している場合も成功します。サーバ管理オブジェクトの設定を変更する場合は、既存の更新メッセージを送信キューに追加してからクライアントの設定を適用します。

MCP の公開応答は `{"object_uuid":"<対象の UUID>","keep_initial":true,"show_before_minimum":true}` の形式です。`show_before_minimum` は、最小タイムステップより前で最小タイムステップの状態を表示する設定なら `true`、対象を非表示にする設定なら `false` です。実際の表示には Display の有効化と対象データの読み込みが必要です。現在のタイムステップは維持されます。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | UUID または boolean の設定が不足している、もしくは引数の形式が不正 |
| `permission_denied` | ObjectEditor の Keep Initial を操作できない |
| `object_not_found` | 指定した UUID に対応する行が存在しない |
| `object_apply_failed` | サーバへの送信をキューに追加できない、もしくは対象行への適用を確認できない |

## `SetKeepFinal`

MCP ツール `set_keep_final` は、`get_state` の `result.objects[].uuid` から取得した `object_uuid` を `Arguments.UUID` に、boolean の `keep_final` を `Arguments.IsKeepFinal` に変換します。

GUI スレッドで対象行のモデルとチェック状態の一致を確認し、同じ `request_id` の成功応答に `result.UUID` と `result.IsKeepFinal` を返します。値がすでに一致している場合も成功します。サーバ管理オブジェクトの設定を変更する場合は、既存の更新メッセージを送信キューに追加してからクライアントの設定を適用します。

MCP の公開応答は `{"object_uuid":"<対象の UUID>","keep_final":true,"show_after_maximum":true}` の形式です。`show_after_maximum` は、最大タイムステップより後で最大タイムステップの状態を表示する設定なら `true`、対象を非表示にする設定なら `false` です。実際の表示には Display の有効化と対象データの読み込みが必要です。現在のタイムステップは維持されます。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | UUID または boolean の設定が不足している、もしくは引数の形式が不正 |
| `permission_denied` | ObjectEditor の Keep Final を操作できない |
| `object_not_found` | 指定した UUID に対応する行が存在しない |
| `object_apply_failed` | サーバへの送信をキューに追加できない、もしくは対象行への適用を確認できない |

## `SetFocus`

MCP ツール `set_focus` は、`get_state` の `result.objects[].uuid` から取得した `object_uuid` を `Arguments.UUID` に、boolean の `focus` を `Arguments.IsFocus` に変換します。

GUI スレッドで対象行の Focus を適用し、Focus が ON のオブジェクトの座標範囲を基準に表示座標を更新します。フォーカス対象がなくなった場合は直前の表示座標範囲を保持します。サーバと設定を共有する場合は、Focus と座標範囲を既存の更新メッセージで送信キューに追加してからクライアントで適用します。

適用を確認すると、同じ `request_id` の成功応答に `result.UUID` と `result.IsFocus` を返します。値がすでに一致している場合も成功します。MCP の公開応答は `{"object_uuid":"<対象の UUID>","focus":true}` の形式です。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | UUID または boolean の設定が不足している、もしくは引数の形式が不正 |
| `permission_denied` | ObjectEditor の Focus を操作できない |
| `object_not_found` | 指定した UUID に対応する行が存在しない |
| `object_apply_failed` | サーバへの送信をキューに追加できない、もしくは対象行への適用を確認できない |

## `SetObjectColor`

MCP ツール `set_object_color` は、`get_state` の `result.objects[].uuid` から取得した `uuid` を `Arguments.UUID` に、`color` を `Arguments.PolygonColor` に変換します。色は赤・緑・青の順で、それぞれ 0～255 の整数です。対象形式は STL（`.stl`）と KVSML（`.kvsml`）のポリゴンです。

リモート CS・IS では同じ要求 ID のサーバ応答を確認します。クライアントのシーンに登録されている対象ポリゴンから単色 RGB を読み戻し、要求値と一致してから、同じ `request_id` の成功応答に `result.UUID` と `result.PolygonColor` を返します。MCP の公開応答は `{"uuid":"<対象の UUID>","color":[255,128,0]}` の形式です。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | UUID または RGB の形式が不正 |
| `permission_denied` | ObjectEditor の色設定を操作できない |
| `object_not_found` | 指定した UUID に対応する行が存在しない |
| `unsupported_object_format` | 対象が STL または KVSML のポリゴンでない |
| `object_not_loaded` | 対象の描画用ポリゴンがシーンに登録されていない |
| `object_apply_failed` | サーバに送信できない、応答が一致しない、後から色変更が適用された、または描画用ポリゴンの色を確認できない |
| `remote_object_color_failed` | サーバが色更新を拒否した |
| `server_disconnected` | 色変更の送信前または応答待ちに接続が切れた |
| `object_color_timeout` | サーバ応答を 110 秒以内に受信できなかった |
| `object_color_busy` | 先行する色変更のサーバ応答を待っている |

## `SetObjectOpacity`

MCP ツール `set_object_opacity` は `get_state` の `result.objects[].uuid` から取得した `id` を `Arguments.UUID` に、`opacity` を `Arguments.PolygonOpacity` に変換します。対象は STL（`.stl`）と KVSML（`.kvsml`）のポリゴンです。不透明度は 0〜1 の範囲で 0.01 刻みです。0 は完全に透明、1 は完全に不透明です。

リモート CS・IS では、サーバに対象の UUID と不透明度だけを送り、同じ要求 ID の成功応答に含まれる UUID と適用値を照合します。Object Editor の対象行で適用値を確認し、対象が描画用に読み込み済みの場合は描画用ポリゴンの値も確認します。成功応答には `result.UUID` と `result.PolygonOpacity` が含まれ、MCP の公開応答は `{"id":"<対象の UUID>","opacity":0.25}` の形式です。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | UUID または不透明度が不正 |
| `permission_denied` | Object Editor の不透明度設定を操作できない |
| `object_not_found` | 指定した UUID に対応する行が存在しない |
| `unsupported_object_format` | 対象形式が STL またはポリゴン型 KVSML 以外 |
| `object_apply_failed` | 送信に失敗した、応答が一致しない、後続の変更が適用された、または適用値を確認できない |
| `remote_object_opacity_failed` | サーバが不透明度の更新を拒否した |
| `server_disconnected` | 送信前または応答待ちにサーバとの接続が切れた |
| `object_opacity_timeout` | サーバ応答を 110 秒以内に受信できなかった |
| `object_opacity_busy` | 先行する不透明度変更のサーバ応答を待っている |

## `SetParticleLimit`

MCP ツール `set_particle_limit` は `particle_limit` を `Arguments.ParticleLimit` に変換します。指定できる値は 1,000〜900,000,000 の整数です。Object Editor に登録されている CS・IS の Server Point Object が合計1件のときに、その UUID を使ってサーバに更新を要求します。サーバ側でも対象が1件であることを確認してから、共有の粒子生成設定を更新します。

サーバの成功応答の要求 ID、UUID、値を照合し、Object Editor が保持する適用済みの値を確認します。成功応答は `result.ParticleLimit` を含み、MCP では `{"particle_limit":2000000}` の形式で返します。現在値と同じ値を指定したときもサーバ応答を確認します。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | 値の型または範囲が不正 |
| `server_point_object_not_found` | Object Editor に対象の Server Point Object が存在しない |
| `multiple_server_point_objects` | Object Editor に複数の Server Point Object がある |
| `permission_denied` | Object Editor の Particle Limit を操作できない |
| `server_disconnected` | サーバに接続していない、または応答待ちに切断した |
| `particle_limit_busy` | 先行する Particle Limit 更新のサーバ応答を待っている |
| `particle_limit_timeout` | サーバ応答を 110 秒以内に受信できなかった |
| `remote_particle_limit_failed` | サーバが更新要求を拒否した、または更新に失敗した |
| `object_apply_failed` | 送信、応答の照合、または適用値の確認に失敗した |

## `SetObjectCoordinate`

MCP ツール `set_object_coordinate` は必須文字列の `x`、`y`、`z` を `Arguments.CoordinateX`、`Arguments.CoordinateY`、`Arguments.CoordinateZ` に変換します。空文字列は元の座標を使う指定です。Particle Limit と同様に Object Editor の CS・IS の Server Point Object を数えます。CS モードで、その合計が1件かつ対象が CS 型の場合に、その UUID を使って更新を要求します。サーバ側でも同じモード・型・件数を確認します。

サーバの成功応答の要求 ID、UUID、3軸の値を照合し、Object Editor の適用値を確認します。同じ値を指定した場合も成功応答を確認します。ファイル応答の `result` には `UUID` と `CoordinateX`、`CoordinateY`、`CoordinateZ` が含まれ、MCP では `object_uuid`、`x`、`y`、`z` を返します。式の評価と表示粒子の更新は次のデータ要求時に行われます。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | 3軸の文字列が揃っていないか、NUL 文字を含む |
| `unsupported_visualization_mode` | CS モード以外で呼び出したか、唯一の対象が IS 型 |
| `server_point_object_not_found` | Server Point Object が存在しないか、応答待ちに対象が削除された |
| `multiple_server_point_objects` | Object Editor に複数の Server Point Object がある |
| `permission_denied` | Object Editor の Coordinate を操作できない |
| `server_disconnected` | サーバに接続していないか、応答待ちに切断した |
| `object_coordinate_busy` | 先行する Coordinate 更新のサーバ応答を待っている |
| `object_coordinate_timeout` | サーバ応答を 110 秒以内に受信できなかった |
| `remote_object_coordinate_failed` | サーバが更新要求を拒否した |
| `object_apply_failed` | 送信、応答の照合、または適用値の確認に失敗した |

## `SetObjectExport`

MCP ツール `set_object_export` は `enabled` を `Arguments.IsExport` に、`output_directory` を `Arguments.ExportDirectory` に変換します。対象は CS モードで Object Editor に登録されている唯一の CS 型 Server Point Object です。ON のときは PBVR クライアント上に存在する出力フォルダーを指定します。OFF のときは保存先をクリアします。

クライアントは適用値を確認し、同じ `request_id` の成功応答に `result.IsExport` を入れます。MCP ツールはこれを `enabled` として返します。ファイルは ON の状態で粒子データを受信し、点群を登録・更新するタイミングで書き出します。Keep Initial／Keep Final で範囲外を要求した場合も、出力ファイル名には要求したタイムステップが使われます。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | `IsExport` が真偽値でない、ON に必要なパスがない、パスが文字列でない、パスに NUL 文字がある、または未知の引数がある |
| `invalid_export_directory` | ON のときに指定したパスが、クライアント上の既存フォルダーを指していない |
| `unsupported_visualization_mode` | CS モード以外で呼び出したか、唯一の対象が CS 型でない |
| `server_point_object_not_found` | Server Point Object が存在しない |
| `multiple_server_point_objects` | Object Editor に複数の Server Point Object がある |
| `object_apply_failed` | Object Editor で適用値を確認できなかった |

## `Connect`

```json
{"version":1,"request_id":"a64848bb-376a-4836-a817-66f85c9a3209","Command":"Connect","Arguments":{"IpAddress":"192.0.2.10"}}
```

`Arguments`の省略または空のオブジェクトを指定すると、Communication 画面に設定済みのアドレスを使います。
`IpAddress`には IPv4 または IPv6 アドレスを指定でき、今回の接続に使う URL のホスト部分を置き換えます。
すでに接続済みの場合は、IP の省略または指定先が同一なら現在の接続状態を返します。

接続試行は GUI スレッドで行います。バイナリ用とテキスト用の WebSocket が両方接続済みになり、サーバから User ID を受け取った時点で、同じ `request_id` に `ok:true` と `result.Connected:true` を返します。
接続できない場合は `ok:true` と `result.Connected:false`、理由を示す `result.Reason`（文字列）を返します。
接続待ちのタイムアウトは GUI での試行開始から 15 秒です。失敗時は今回の試行で開いたソケットを中断します。
Python の `connect` は `Connected` を `connected` に、失敗時は `Reason` を `reason` に変換します。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | 引数の構造または IP アドレスが不正 |
| `already_connected` | 接続済みの状態で別の接続先を指定した |
| `connection_in_progress` | GUI で開始した接続試行が進行中 |
| `disconnection_in_progress` | GUI で開始した切断が進行中 |

## `Initialize`

接続済みの PBVR サーバで初回導通を行います。`Arguments` の各キーは省略でき、明示した値が Communication 画面の設定に優先します。`Arguments` を省略するか空のオブジェクトにすると、すべての項目に省略時の動作が適用されます。

| 引数 | 指定できる値 | 省略時の動作 |
|---|---|---|
| `VizMode` | `CS`（Remote Viz (Client & Server)）または `IS` | 画面で IS を選択していれば `IS`。画面で CS、Local Viz を選択している場合や未選択の場合は `CS` |
| `SamplingType` | `Uniform`、`Metropolis`、`Rejection` | 画面の選択を使う。未選択の場合は `Uniform` |
| `VolumeDataFilePath` | CS ではサーバ側で読み込むファイルのパス。IS では Object Editor に登録するデータのパス。粒子はシミュレーション出力から取得する | 画面のパスを使う。画面も空欄の場合は、パスを指定するか画面で設定するよう案内する |
| `TransferFunctionFilePath` | サーバ側の伝達関数 JSON のパス | 画面のパスを使う。画面も空欄の場合は、CS では成分数に応じた伝達関数を生成し、IS では既存のシミュレーション側の設定ファイルとフォールバックを使う |
| `CamConnectivityFilePath` | CAM main file に対応する単一の connectivity file のパス | CAM で必要な場合は `cam_connectivity_file_path` を指定して再実行するよう案内する |
| `SlacModeFilePattern` | SLAC mesh file に対応する mode file のパスまたは連番パターン | SLAC で必要な場合は `slac_mode_file_pattern` を指定して再実行するよう案内する |

CAM・SLAC の入力はファイル形式拡張対応サーバの CS モードで使用します。CAM は `VolumeDataFilePath` に main file、SLAC は mesh file を指定します。CAM main と SLAC mode はファイル名の数字列を `*` に置き換えて連番を指定できます。補助パスはサーバ側で解決します。

パスを引数で指定する場合は、空白以外の文字を含む文字列を渡してください。

要求に対応するサーバの成功応答を受け、Object Editor に今回の UUID の Server Point Object が登録されたことを確認すると、`result.ServerPointObjectRegistered:true` と `result.UUID` を返します。Python の `initialize` はそれぞれ `server_point_object_registered` と `point_object_uuid` に変換します。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | ボリュームデータファイルパスが引数にも画面にもない、または引数が不正 |
| `not_connected` | 接続が完了していない、または切断処理中 |
| `already_initialized` | この接続で初回導通済み |
| `initialization_in_progress` | 初回導通の要求が進行中 |
| `initialization_send_failed` | 要求を送信できなかった |
| `initialization_failed` | サーバがエラーを返した、または追加ファイルが必要と応答した |
| `point_object_not_registered` | サーバは成功を返したが、今回の Server Point Object が Object Editor に見つからなかった |
| `server_disconnected` | 初回導通を待機中に接続が切れた |
| `initialization_timeout` | GUI 側で要求送信開始から 110 秒以内に応答を受け取れなかった |

タイムアウト後もサーバで処理が続く場合があります。GUI は応答または切断まで同じ接続での重複送信を防ぎます。

## `Disconnect`

```json
{"version":1,"request_id":"39c3944c-f8d8-4137-a177-b8a48e433a90","Command":"Disconnect"}
```

GUI の Disconnect ボタンと同じ処理で切断します。バイナリ用とテキスト用の WebSocket が両方未接続で、GUI 側の切断後処理が済んだ時点で、同じ `request_id` に `ok:true` と `result.Disconnected:true` を返します。すでに切断済みの場合も成功します。GUI から開始された接続試行が進行中なら取り消し、切断が進行中ならその完了を待ちます。

Python の `disconnect` は成功応答を `{"disconnected":true}` に変換します。

| エラーコード | 条件 |
|---|---|
| `invalid_arguments` | `Arguments` に空のオブジェクト以外を指定した |
| `disconnection_timeout` | 切断開始から 15 秒以内に完了を確認できなかった。タイムアウト時は両方のソケットを中断する |

## Communication

| MCP ツール | R/W | `Command` | `Arguments` | ファイル応答の `result` |
|---|---|---|---|---|
| `transfer_operator` | W | `TransferOperator` | `UserID`（移譲先の整数 ID） | `NewOperatorID` |
| `send_chat` | W | `SendChat` | `Text`（空白のみを除く、空でない文字列） | `UserID`、`Text` |
| `get_chat_log` | R | `GetChatLog` | 省略または `{}` | `ChatLog` |
| `add_share_view` | W | `AddShareView` | 省略または `{}` | `UserID`、`View` |
| `get_share_list` | R | `GetShareList` | 省略または `{}` | `ShareList` |
| `apply_share_view` | W | `ApplyShareView` | `UserID`（適用する行の整数 ID） | `ShareList` |

`ChatLog` はチャットと入退室通知の表示文字列を順に並べた配列です。`ShareList` は `{UserID, View}` の行を表示順に並べた配列です。`View` の `Translation` と `Scale` は3要素の配列で、`Rotation` は行順の3×3行列です。Python の公開応答では `NewOperatorID` が `operator_id`、`Text` が `message` になり、他の項目名もスネークケースになります。

移譲・送信・共有では、クライアントが WebSocket 用の `RequestId` を発行します。サーバは `TransferOperator`、`Chat`、`ShareView` の既存イベントで、要求元へ `RequestId` と `Status:true` を付けた更新を1回送信し、他の利用者へは通常の更新通知を配信します。拒否は要求元に `Status:false` と `Message` で返します。クライアントは該当イベントと `RequestId` を照合し、要求した値を GUI 側で確認した後に元のファイル `request_id` へ応答します。

移譲にはサーバ側で現在の操作権限を持つことと、移譲先のテキスト WebSocket が接続中であることが必要です。サーバはログイン時の `ID` イベントで `LoggedInUserIDs` と `OperatorID` を通知し、クライアントはその後の `Join`、`Left`、`Operator`、`TransferOperator` で状態を更新します。チャットと視点共有は操作権限がなくても使えます。視点共有は自分の行を追加または上書きします。視点適用は GUI 操作と同じく保存済みの行列を呼び出し元の画面に適用します。自分の ID でも同じ手順で行を選択します。

主なエラーは `invalid_arguments`、`not_connected`、`permission_denied`、`communication_rejected`、`communication_timeout`、`communication_apply_failed`、`share_view_not_found` です。応答がファイル通信の上限である 1 MiB を超えた場合は `response_too_large` を返します。

## ファイル異常

- PBVR起動時にないファイルは作成。既存structured.logは維持。
- PBVRはcommand.txt読み取り時、およびstructured.log書き込み前にファイルID
  （Windowsはボリューム・ファイルインデックス、macOSはdevice・inode）、
  サイズ、消費済み全バイトのSHA-256を確認。観測した削除・置換・短縮・既読部分変更で
  MCP受付を停止し、ドックへエラーを保持。読み取り位置を巻き戻さず再実行しない。
- structured.logの別ライターによる追記もPBVR側でエラー。未完の末尾が起動時にある場合も停止。
- Pythonは送信前、command.txtに未完末尾があれば送信しない。
  追尾開始前からあるstructured.logの未完末尾は、続きのLFまで保留後に破棄する。
  待機中はログのファイルID・サイズ・既読部分を確認し、異常、不正UTF-8/JSONでその要求を失敗させる。
  次の要求は改めて現在のログ末尾から開始する。command.txt送信後の異常はPBVRが検出し、
  Python側は応答エラーまたはタイムアウトとなる。
- I/O/書き込み/flush失敗はドックでエラー。成功応答として表示しない。応答を保存できなければ
  Pythonはタイムアウトし得る。保存途中の行は両プロセス停止中に整理する。
- 要求行上限64 KiB（LF除く）。超過時はメモリ保護のため受付停止、応答なし。
  Pythonの応答行上限1 MiB。巨大なオブジェクト一覧で超えた場合はツールエラー。
- 監視で観測できる変更を対象とする。観測の間に完全に同一内容へ復元した変更の検出や、
  確認直後の敵対的な同時置換に対するトランザクション保証はない。
- 自動ローテーションなし。両プロセスを停止して整理する。詳細はREADME。

## GUIスナップショット

ファイルI/O、要求解析、JSON応答化は専用QThreadです。
ワーカーは起動時にGUIの対応表からコマンド名を受け取り、未登録コマンドには`unsupported_command`を返します。
登録済みの要求はcommandRequestedでGUIへキュー渡しし、GUIでコマンド名に対応するハンドラーを実行します。
`GetState`のハンドラーは下記をまとめてQVariantMap/Listへコピーします。
GUIのmcpCommandCompletedをワーカーのcompleteへキュー接続します。GUI/シーンのポインターは渡しません。
GUIが重い処理中なら取得も待ちます。取得後の描画完了は待ちません。
Plot Over Line は GUI 入力欄の未適用値も読みます。データ要求や設定変更を起こしません。

数値はJSON number、整数と記したものは整数値。存在しない値、非有限浮動小数点はnull。
ベクトルは[x,y,z]、行列は4×4の行配列です。行優先に列挙し、列ベクトルに左から掛けるKVSの行列です。
距離・位置はKVSのシーン/データ座標単位で、メートル等の物理単位へ換算しません。

| resultキー | 型・単位 | 取得元・意味 |
|---|---|---|
| captured_at | string、UTC ISO 8601ミリ秒付き | GUIコピー時の時刻（描画完了時刻ではない） |
| visualization_mode | string/null | MainWindow.m_viz_mode。local / local_client_server / remote_client_server / remote_in_situ。不明値null |
| connection.connected | boolean | Binary と Text の両 WebSocket が接続済み |
| connection.initialized | boolean | 接続中で Client が初期化済み。初回表示前でも true になり得る |
| connection.initialization_pending | boolean | 接続中で初期化要求を保持中。タイムアウト後も応答待ちなら true |
| connection.host | string/null | 接続先ホスト。未接続時は null |
| connection.port | integer/null | 接続先ポート。未接続時は null |
| connection.initialization | object/null | 現在の接続で成功した GUI または MCP の初期化要求。未初期化、切断後、対応する要求が不明の場合は null。以下の4項目は要求時の値 |
| connection.initialization.mode | string | CS / IS / LocalCS。LocalCS は GUI の LocalClientAndServer を示す応答専用値 |
| connection.initialization.sampling_type | string | Uniform / Metropolis / Rejection |
| connection.initialization.volume_data_file_path | string | 初期化に指定したボリュームデータのパス |
| connection.initialization.transfer_function_file_path | string/null | 初期化に指定した伝達関数のパス。指定なしは null。初期化後の編集は反映しない |
| plot_over_line.has_unapplied_changes | boolean/null | GUI に未適用の変更があれば true、なければ false。スナップショットがなければ null |
| play_back_control.play, reverse, keep_last, loop | 各 boolean | 再生ツールバーの各チェック状態。keep_last は操作名 keepLast に対応 |
| play_back_control.data_request_pending | boolean | タイムステップのデータ要求中。false でも描画やグラフ更新の完了は保証しない |
| viewport.width, height | integer、Qt論理pixel | 既存Screen.width()/height()。ドックを除く描画ウィジェット領域 |
| viewport.device_pixel_ratio | number | Screen.devicePixelRatioF()。物理pixelとの比率 |
| camera | object | scene.camera()。データ未読み込みでもカメラは存在 |
| object_manager_xform | matrix | scene.objectManager().xform()。全体の表示操作用変換。cameraとは別 |
| repetition_level | integer、無次元 | StochasticRenderingCompositor.repetitionLevel()の適用済み値。LODの一時描画回数ではない |
| current_time_step | integer/null、ステップ番号 | TimeStepControlToolBar.onDataRequestCompletedで記録した最後の全体完了値。Next入力/pendingではない。完了前・登録データなしではnull |
| shading | object | Shading Control の現在値。項目名と範囲は `SetShading` の結果と同じ |
| color_map_selector.selected_label | string/null | ColorMapSelectorToolBar で選択中の項目の表示名（`C2`、`Variance` など）。未選択の場合は null |
| color_map_selector.selected_index | integer/null、0 始まり | ColorMapSelectorToolBar で選択中の項目のインデックス。未選択の場合は null |
| total_particles | integer、粒子数 | Total Particles ツールバーが直近のデータ要求完了時に集計した値。表示中の粒子描画用 PointObject の頂点数を合計する。起動直後、全データ削除後、切断後、集計対象がない場合は 0 |
| objects | array of object | ObjectEditorのモデルに登録された全データ。データ登録なしは[]。内部Dummy、補助図形は含めない |

cameraのキー：

| キー | 型・単位 | 取得元 |
|---|---|---|
| position | vector、シーン座標 | Camera.position() = camera.xform().translation() |
| look_at | vector、シーン座標 | Camera.lookAt()（KVSのtransform center） |
| up | vector、無次元 | Camera.upVector()（xformのY軸の正規化） |
| xform | matrix | カメラ座標からシーン座標への変換 |
| view_matrix | matrix | Camera.viewingMatrix()、camera.xform().inverse() |
| projection_type | integer | Camera.projectionType()。0=Perspective、1=Orthogonal、2=Frustum |
| field_of_view_degrees | number、度 | Camera.fieldOfView() |
| near, far | number、シーン距離 | Camera.front()/back() |
| left, right, bottom, top | number、投影範囲のシーン座標 | Cameraの同名getter。投影種別により利用箇所が異なる |
| projection_matrix | matrix | Camera.projectionMatrix()の現在の内部値 |

objectsの各要素：

| キー | 型 | 取得元・意味 |
|---|---|---|
| uuid, name | string | ObjectInfo.uuid/name。空なら空文字列 |
| format | integer | ObjectInfo.format。Shared/ObjectInfoExtractor.hのFormat enum（0〜11） |
| format_name | string | ObjectInfoExtractor.formatToString(format)の既存表示名 |
| loaded | boolean | objectIDで参照できるシーンオブジェクトが存在する。登録前/未読み込みはfalse |
| visible | boolean | loadedかつ実際のObjectBase.isVisible()。レンダリング完了や画面内に映る保証ではない |
| display_enabled | boolean | ObjectInfo.isDisplay、適用済み表示設定（tmpIsDisplayではない）。時刻範囲外等でvisibleと異なり得る |
| keep_initial | boolean | 適用済みの Keep Initial 設定 |
| keep_final | boolean | 適用済みの Keep Final 設定 |
| focus | boolean | 適用済みの Focus 設定 |
| object_id | integer/null | 読み込み済みシーンオブジェクトのobjectID.first。なければnull |
| current_time_step | integer/null | ObjectEditor.registerObject/replaceObjectで確定したcurrentImportedTimeStep。シーン未登録/値なしはnull |
| time_step_min, time_step_max | integer/null | ObjectInfo.timeStepのデータ範囲。-1はnull |
| xform | matrix/null | 登録済みObjectBase.xform()。未読み込みnull |
| min_object_coord, max_object_coord | vector/null | 登録済みObjectBaseのオブジェクト座標範囲。未読み込み/hasMinMaxObjectCoords()がfalseならnull |
| min_external_coord, max_external_coord | vector/null | 登録済みObjectBaseの外部座標範囲。未読み込み/hasMinMaxExternalCoords()がfalseならnull |

カメラ変換、ObjectManagerの変換、個別オブジェクトの変換は**別々**に返します。
KVSでは全体操作が個別xformにも反映されるため、object_manager_xformとobjects[].xformを
常に掛け合わせる仕様ではありません。描画時の正規化・センタリングも別です。
個別xformは取得時の実値であり、カメラ操作をオブジェクト変換として代用しません。
複数オブジェクトのステップはKeep Initial/Finalや途中の受信等で異なり得ます。
全体current_time_stepは同期完了の基準値、objects[].current_time_stepは実データの値です。

データ未読み込みでモデルも空ならobjects:[]、current_time_step:nullとなり成功です。
メタデータだけ登録されている場合は、その要素をloaded:false、visible:false、
object_id/current_time_step/xform/座標範囲:nullとして返します。
カメラ、描画領域、リピートレベルは空データでも返します。転送関数詳細は含みません。

最後の登録データの削除時、PBVRのGUI処理は保持中の全体ステップとCurrent Time Step表示を
クリアし、読み込み世代を無効化します。別データの登録だけではcurrent_time_stepはnullのままです。
有効な世代の読み込みが完了した時点で更新します。全削除前の読み込み結果は適用しません。
ローカル読み込みのGUIコールバックは要求通番も照合し、reset前後の同一番号を区別します。
ハイブリッドは両側の完了を回収してから次の読み込みへ進みます。既存サーバー応答はステップ
番号だけなので、無効化した要求も回収まで保持して直列化します。応答が来ない場合は次の
読み込みも待機し、接続resetで解除します。MCPの要求・応答形式や公開ツールは変わりません。
