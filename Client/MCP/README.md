# PBVR MCP

Codex、ChatGPT Work（デスクトップアプリ内）、Claude Desktopのいずれか → MCP stdio → `server.py` → `command.txt` → Client →
`structured.log` → Python → 接続元アプリの構成です。PythonはPBVRを起動しません。
PBVRは利用者が手動起動します。通信フォルダーごとにPBVR・Python各1インスタンスを前提とします。

`get_state` は Client の現在の状態を取得します。`result.total_particles` は直近のデータ要求完了時に Total Particles ツールバーへ反映された粒子数です。集計対象がなければ `0` を返します。

- `result.connection` の `connected`、`host`、`port` で接続先を、`initialized` で初期化の完了を確認できます。`initialization_pending` が `true` の間は、タイムアウト後も `initialize` を再実行しないでください。
- `result.connection.initialization` は成功した初期化要求の `mode`、`sampling_type`、`volume_data_file_path`、`transfer_function_file_path`（指定なしは `null`）です。初期化前や要求を特定できない場合は `initialization` が `null` になります。初期化後の伝達関数の編集は反映されません。
- `result.play_back_control` の `play`、`reverse`、`keep_last`、`loop` は各ボタンのチェック状態です。`operate_play_back_control_tool_bar` では目的の状態と異なるボタンだけを押します（`keep_last` の操作名は `keepLast`）。停止後も `data_request_pending` が `true` ならタイムステップのデータ要求が残っています。

- `set_glyph_parameter` は Glyph Editor の指定項目を Apply します。CS は表示中のステップを更新し、IS は Apply まで待ちます。`get_state` の `result.glyph` で Client の適用済み値と未 Apply の編集の有無を確認できます。
- `set_plot_over_line_points` は `enabled`、`resolution`、Coords の `start_point` と `end_point`（各 [x, y, z]）の変更分だけを Apply します。GUI に未適用の変更がある場合はエラーになります。OFF 時は省略した値を維持し、差分がなければ送信せずに適用済み設定を返します。CS では別操作でタイムステップを更新し、IS ではシミュレーションへの反映後のステップを表示してください。
- `set_plot_over_line_points` は、後から接続したクライアントでも初期化時に全設定を受信するまで使用できません。Apply がタイムアウトした場合は、`disconnect` → `connect` → `initialize` の順に再接続・再初期化してください。
  始点・終点の初期座標が GUI の入力範囲外の場合も設定変更はできません。Server 側の初期座標を範囲内に修正してから再接続・再初期化してください。
- `get_plot_over_line_result` は表示中の1物理量の全点を返します。OFF 時や設定変更後も以前のグラフが残っていればその結果を返します。受信した JSON の `null` は 0 として扱い、マスク外の縦軸値と内部の非有限値は `null` で返します。未描画の場合は `has_result=false` です。
- `get_state` の `result.plot_over_line` は Editor の ON/OFF、Resolution、選択中の物理量、始点・終点の Translation と Coords を未適用の編集も含めて返します。`has_unapplied_changes` は未適用の変更があれば `true`、なければ `false`、比較対象がなければ `null` です。Apply の応答と結果のステップ番号には更新後の PBVR Server が必要です。
- `get_plot_over_time_result` は `time_step_count` に指定した件数まで、蓄積済みの最新ステップから取得します。実ステップ番号の昇順で全物理量を返します。蓄積が足りない場合はその時点で取得できる分を返します。
- `set_plot_over_time_point` は `enabled` と Coords 座標系の `x`、`y`、`z` を Apply し、適用値を返します。CS では ON にしてから別操作でタイムステップを更新すると計算されます。IS ではシミュレーションが出力する結果が順次グラフに入ります。
- `get_state` の `result.plot_over_time` に適用済みの ON/OFF、物理量、Translation、Coords が入ります。

`set_repetition_level` はGUIのApplyと同じ経路でリピートレベルを設定し、適用後の値を返します。
`set_point_size` は登録済みの点群にポイントサイズを適用し、Point Size Control から読み戻した値を返します。
`set_shading` は指定した方式や係数を Shading Control に適用し、読み戻した設定一式を返します。現在値は `get_state` の `result.shading` で確認できます。方式は `None`、`Lambert`、`Phong`、`Blinn-Phong` を指定できます。
Preference は `set_color_map_bar`、`set_orientation_axis`、`set_back_ground_color`、`set_resolution`、`set_label`、`set_font_color` で操作できます。現在の適用値は `get_state` の `result.color_map_bar`、`result.orientation_axis`、`result.background_color`、`result.viewport`、`result.labels`、`result.font_color` に入ります。解像度は論理ピクセルです。
`set_volume_transform` は GUI の Volume Transform の Apply と同じ処理で表示の位置・大きさ・向きを設定し、適用後の `Translation`、`Scale`、`Rotation`（度）を返します。
`operate_play_back_control_tool_bar` は指定された GUI ボタンを押し、切り替え後の `checked` または適用済みの `time_step` を返します。
`operate_time_step_control_tool_bar` は `parameter`（`min`、`max`、`step_interval`）と整数の `value` を受け取り、GUI の設定値が変わったかどうかを `changed` で返します。
`load_object` は `file_path` に指定したオブジェクトを ObjectEditor に登録します。Local と LocalClientAndServer ではクライアント上、リモート CS とリモート IS ではサーバ上の絶対パスを指定します。登録を確認し、全行の未適用変更を適用した後に `registered` を返します。可視化するときは、続けて `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡します。
`delete_object` は `get_state` の `result.objects[].uuid` を `uuid` に指定し、対象を ObjectEditor と描画シーンから削除します。サーバ管理の対象はサーバからも削除され、他の接続クライアントに反映されます。削除後の Focus と表示座標範囲を更新した後に `{"uuid":"<対象のUUID>","deleted":true}` を返します。最後の1件を削除すると直前の表示座標範囲を保持します。
`set_display` は `get_state` の `result.objects[].uuid` を `object_uuid` に指定して、対象行の表示を `display` の真偽値で切り替えます。ObjectEditor への反映結果は `applied` に入ります。
`set_keep_initial` は同じ `object_uuid` を指定して、対象行の Keep Initial を `keep_initial` の真偽値で切り替えます。成功時は、設定を確認した `object_uuid` と `keep_initial`、最小タイムステップより前での表示動作を示す `show_before_minimum` を返します。ON にした対象の最小タイムステップのデータが未読み込みの場合は、現在のタイムステップで `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡して読み込みます。

`set_keep_final` は同じ `object_uuid` を指定して、対象行の Keep Final を `keep_final` の真偽値で切り替えます。成功時は、設定を確認した `object_uuid` と `keep_final`、最大タイムステップより後での表示動作を示す `show_after_maximum` を返します。適用済みの設定は `get_state` の `result.objects[].keep_final` でも確認できます。ON にした対象の最大タイムステップのデータが未読み込みの場合は、現在のタイムステップで `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡して読み込みます。

`set_focus` は同じ `object_uuid` を指定して、対象行の Focus を `focus` の真偽値で切り替えます。Focus が ON のオブジェクトの座標範囲を基準に表示座標を更新します。フォーカス対象がなくなった場合は直前の表示座標範囲を保持します。成功時は適用を確認した `object_uuid` と `focus` を返します。適用済みの設定は `get_state` の `result.objects[].focus` でも確認できます。
`set_object_color` は `get_state` の `result.objects[].uuid` で描画用に読み込み済みの STL または KVSML ポリゴンを指定し、`color` に `[R, G, B]` の整数（各 0～255）を渡して単色を設定します。描画用ポリゴンで設定値を確認した後に `uuid` と `color` を返します。

`set_object_opacity` は STL またはポリゴン型 KVSML の不透明度を設定します。`id` には `get_state` の `result.objects[].uuid` を指定し、`opacity` には 0〜1 の数値を 0.01 刻みで指定します。0 は完全に透明、1 は完全に不透明です。対象への反映を確認した後に `id` と `opacity` を返します。

`set_particle_limit` は Object Editor に登録されている唯一の Server Point Object（CS または IS）の粒子数の上限を設定します。`particle_limit` に 1,000〜900,000,000 の整数を指定します。伝達関数の Opacity Map をすべて 1 に設定したとき、この値が粒子数の上限となります。サーバの成功応答と適用済みの値を確認した後に `particle_limit` を返します。

`set_object_coordinate` は、CS モードで Object Editor の Server Point Object が1件で、その型が CS の場合に座標式を設定します。`x`、`y`、`z` に文字列で定数または式を指定します。空文字列は元の座標を使う指定です。たとえば `{"x":"","y":"","z":"2*z"}` は Z 座標を原点基準で 2 倍にします。対象の UUID と3軸の確定値を返し、表示粒子には次のデータ要求で反映されます。

`set_object_export` は、CS モードで Object Editor に登録されている唯一の CS 型 Server Point Object の Export を切り替えます。`enabled: true` にする場合は、PBVR クライアント上の既存フォルダーを `output_directory` に指定します。設定反映を確認して `enabled` を返します。ON にした後、サーバから粒子データを受信して点群を登録・更新するタイミングで KVSML と外部バイナリを書き出します。Keep Initial／Keep Final で範囲外を要求した場合、ファイル名には要求したタイムステップが使われます。`enabled: false` で保存先の設定をクリアし、以降の書き出しを停止します。

`play`、`reverse`、`keepLast` を ON にすると、そのボタン自身と `loop` が操作できます。
`connect` は初回導通の前に PBVR サーバへ接続します。`ip_address` を省略すると Communication 画面の設定済みアドレスを使います。
IPv4 または IPv6 アドレスを指定すると、今回の接続だけホスト部分を置き換えます。両方の WebSocket の接続と User ID の割り当てを確認すると `connected: true` を返します。
`initialize` は接続後に初回導通を行います。モード、サンプリング、ボリューム、伝達関数は明示した引数を優先し、省略した項目には Communication 画面の設定を使います。ボリュームパスが引数にも画面にもない場合は、パスを指定するか画面で設定するよう案内します。

ファイル形式拡張対応サーバの CS モードで CAM・SLAC NetCDF を使う場合は、主ファイルと補助ファイルをサーバ側のパスで指定します。次の例の `*` はファイル名の数字列に一致し、単一ファイルのパスも指定できます。

- CAM の例　`{"mode":"CS","volume_data_file_path":"/data/main_*.nc","cam_connectivity_file_path":"/data/connectivity.nc"}`
- SLAC の例　`{"mode":"CS","volume_data_file_path":"/data/mesh.nc","slac_mode_file_pattern":"/data/mode_*.nc"}`
モード引数を省略したとき、画面で Local Viz が選択されている場合やモードが未選択の場合は `CS` を使います。サンプリングタイプも未選択なら `Uniform` を使います。伝達関数ファイルパスが引数にも画面にもない場合は、モードに応じた既定の伝達関数を使います。成功時は、Object Editor に登録された Server Point Object の確認結果と UUID を返します。
`disconnect` は引数なしで PBVR サーバとの接続を切断し、両方の WebSocket が未接続になると `disconnected: true` を返します。すでに切断済みの場合も同じ結果を返します。CS・ISモード、サンプリングタイプ、ボリュームデータファイルパス、伝達関数ファイルパスを変更する前に使用します。

`transfer_operator` は操作権限者が指定の利用者へ権限を移すときに使います。接続中の ID と操作権限者は `get_state` の `result.logged_in_user_ids` と `result.operator_id` で確認できます。自分の ID は `result.user_id` に入ります。
`send_chat` は Chat Log への追加を確認したチャットを返します。`get_chat_log` はチャットと入退室通知を表示順に返します。
`add_share_view` は現在の画面の視点を自分の ID で共有します。`get_share_list` は共有された視点を表示順に返します。`apply_share_view` は指定 ID に保存されている視点を自分の画面に適用し、Share List を返します。

`get_screenshot` は引数なしでPBVRの可視化領域を撮影し、PNG画像を1件返します。通信サイズに応じて画像を縮小し、
メニューやドックは画像の範囲外です。撮影は進行中のデータ読み込みやタイムステップ変更の完了を待ちません。
`list_color_map_presets` は引数なしで、Color Map Editor の Preset タブで選択できるカラーマップのプリセット名を `presets` に表示順で返します。PBVR サーバへの接続やデータの登録は不要です。
`set_color_map_preset` は `tf_index`（0 が GUI の C1）で指定した伝達関数のカラーマップを `name` のプリセットに置き換え、Transfer Function Editor の Apply を実行します。送信済みの設定への反映結果は `applied` に入ります。可視化に反映するときは、続けて `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡します。
`set_opacity_map_expression` は `tf_index`（0 が GUI の O1）で指定した伝達関数の不透明度マップを、`x`（値の範囲の下端が 0、上端が 1）の式 `expression` の評価結果に置き換え、Transfer Function Editor の Apply を実行します。送信済みの設定への反映結果は `applied`、不透明度の最小値と最大値は `min_opacity` と `max_opacity` に入ります。可視化に反映するときは、続けて `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡します。
`set_opacity_map_control_points` は `tf_index`（0 が GUI の O1）で指定した伝達関数の不透明度マップを、`points` の各点（`x` は値の範囲の下端が 0、上端が 1、`opacity` は 0〜1）を結んだ折れ線に置き換え、Transfer Function Editor の Apply を実行します。戻り値と反映の手順は `set_opacity_map_expression` と同じです。
`set_transfer_function_range` は `tf_index` で指定した伝達関数の色（`channel` が `color`）または不透明度（`opacity`）について、値の範囲を設定し、Transfer Function Editor の Apply を実行します。`mode` が `user` のときは `range_min` から `range_max` まで、`server` のときはサーバがデータから求めた最小・最大が範囲になります。送信済みの設定への反映結果は `applied`、範囲の決め方と値は `mode`、`user_min`、`user_max`、サーバから届いたデータの最小・最大は `server_min`、`server_max` に入ります。可視化に反映するときは、続けて `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡します。
`set_transfer_function_variable` は `tf_index` で指定した伝達関数の色（`channel` が `color`）または不透明度（`opacity`）の変数を、式 `variable`（例 `q2`、`z`、`sqrt(q1^2+q2^2+q3^2)`）に設定し、Transfer Function Editor の Apply を実行します。サーバは式を検査しないため、送信前に書き方とデータの成分数を確かめ、誤りがあればエラーを返します。送信済みの設定への反映結果は `applied`、設定された式は `variable` に入ります。可視化に反映するときは、続けて `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡します。
`set_color_map_selector_tool_bar` は、0 始まりの `index` でスクリーンの凡例バーに表示する項目を選択します。適用後の `selected_label` と `selected_index` は、`get_state` の `result.color_map_selector` でも確認できます。
要求・応答はUTF-8のJSON Linesで、`request_id`により照合します。自動再送は行いません。

Animation Control の設定と件数は `get_state` の `result.animation_control` に反映されます。

- `set_animation_image_capture` は `image_capture` と `image_file_name` を設定します。ON で再生を開始すると、補間フレームを含めた各フレームの画像を PBVR の実行ファイルと同じディレクトリに連番の BMP で保存します。
- `set_animation_interpolation` はキーフレーム間の補間に使う `interpolation` を 1～1000 に設定します。
- `get_animation_key_frame` は現在のビューをキーフレーム一覧の末尾に追加します。`delete_animation_key_frame` は末尾の 1 件、`delete_animation_all_key_frames` は全件を削除します。いずれも操作後の件数を返します。
- `play_animation` は再生を開始または停止し、切り替え直後の状態と件数を返します。再生には 2 件以上のキーフレームが必要です。
- `save_animation_key_frames` と `load_animation_key_frames` は `file_path` に指定した PBVR 側の .anim ファイルに保存または読み込みを行います。保存は出力先の絶対パスを、読み込みは置き換え後のキーフレーム数と総フレーム数を返します。

通常画面版のWindows・macOS Clientを対象とします。ローカル接続では接続元アプリとPBVRを同一端末で起動します。
s86のClaude Codeから接続する場合は、[s86からのリモート接続](#s86からのリモート接続)を参照してください。
WindowsはWin32 API、macOSはPOSIX APIでローカルファイルを読み書きします。
LinuxのPBVR側ファイル通信は未対応です。OpenXRも対象外です。
ローカル接続の設定は第1〜3節、`get_state`による状態取得の確認実績は[3.5節](#35-疎通確認)を参照してください。

## キャンセルと全データ削除

- 接続元アプリがキャンセルを通知すると、Pythonの要求管理処理はthreading.EventでPythonのファイル処理
  スレッドへ通知します。AnyIOのキャンセルから終了待ちを保護し、直接のasyncioキャンセルも
  繰り返し受け止め、ファイル処理スレッドの終了を確認してから要求ロックを解放します。
  ファイル処理スレッドはポーリング待ちから通知で起き、読み取りの区切りでも通知を確認します。
  通常は残りのタイムアウトいっぱいまで待ちません。実行中のOSファイルI/Oの即時中断は保証しません。
- ファイル処理スレッドが送信直前の確認でキャンセルを検知した場合、要求を追記しません。
  その確認とwrite/flushの間の通知は送信と競合し、要求が追記される可能性があります。
  送信済みの`set_repetition_level`はキャンセル後にPBVRで適用されることがあります。
  送信済みの`connect`もキャンセル後に接続が確立することがあります。
  送信済みの`initialize`はキャンセル後にも初回導通が完了することがあります。
  送信済みの`disconnect`はキャンセル後にも切断が完了することがあります。
  遅延応答はrequest_idで区別します。
- Object Editorの最後の行が削除されると、PBVRのGUI処理が読み込み世代を無効化し、
  TimeStepControlToolBarの保持ステップを値なしに戻し、Current Time Step表示を空にします。
  再生タイマーも停止するため、別データを登録しただけでは自動取得しません。
- PBVRのデータ読み込みスレッドからの結果には、開始時に捕捉した要求通番をGUI処理で照合します。
  全削除前の結果は適用せず、新規に生成されたオブジェクトを解放します。接続リセット前の
  コールバックも通番で区別します。全体完了は有効な世代の読み込みに限って記録します。
- ハイブリッドでは従来どおりローカル・サーバー両方の完了を待ちます。サーバーの既存バイナリ
  応答には要求IDがないため、無効化後も古い要求の完了フラグを保持し、その応答を回収するまで
  次の読み込み要求を開始しません。同じステップ番号を再指定しても古い完了と混同しません。
  サーバー応答が来なければ待機は継続します。接続を切り直すと既存のreset経路で解放されます。
  get_stateの取得自体はデータ読み込み完了を待ちません。

## ファイル構成

| ファイル | 役割 |
|---|---|
| server.py | 共有の通信経路を初期化し、MCPツールを登録してstdioで公開するFastMCPエントリーポイント |
| tools/ | メイン画面・機能ウィジェット・ツールバーごとのMCPツール定義と記入例 |
| transport.py | 一意ID付き要求の追記、応答追尾、排他、期限管理 |
| remote_mcp/ | Windows側のWebSocket中継と依存定義 |
| remote_mcp.windows.example.json | s86のClaude Codeから接続するためのWindows側中継設定例 |
| MCPFileChannel.h/.cpp | ワーカースレッド専用のファイル読み書き・履歴整合性確認 |
| MCPProtocol.h/.cpp | 要求形式の解析・検証、JSON応答生成 |
| MCPWorker.h/.cpp | ファイル監視、順次受付、GUIへの要求通知、スクリーンショットのPNG変換と応答 |
| ../App/MainWindow.h/.cpp | MCPコマンド名とGUIハンドラーの対応表、GUIスレッドでの要求処理 |
| MCPState.h/.cpp | GUIスレッドで適用済み状態をQt値型へコピー |
| ../Widgets/MCPWidget.h/.cpp/.ui | 最新10件の表示専用ドック |
| PROTOCOL.md | ファイル通信、状態取得とスクリーンショットの応答仕様 |
| chatgpt_mcp.windows.example.toml | Windows用のChatGPT MCP設定例 |
| chatgpt_mcp.macos.example.toml | macOS用のCodex MCP設定例 |

既存ファイルの変更箇所：

| ファイル | 変更 |
|---|---|
| ../App/MainWindow.h/.cpp | ドック・メニュー登録、起動時の監視開始、GUIコピーの接続、終了時停止 |
| ../Widgets/Widgets.pro | MCPWidgetとMCPのC++ソース・ヘッダー・UIの登録 |
| ../Widgets/ObjectEditor.h/.cpp | オブジェクト状態取得、登録済みステップ保持、読込結果のGUI反映 |
| ../Widgets/TimeStepControlToolBar.h/.cpp | 全体の最終要求完了ステップ保持 |
| ../Utils/Worker.h | モデルの直接更新を値の受け渡しへ変更 |

ほかにrequirements.txt、OS別の設定例、MCP専用.gitignore、ctrl/.gitkeepがあります。
`.gitkeep`はGitに空の通信ディレクトリを収録するためのファイルで、通信には使用しません。

## 状態取得とスレッドの役割

- Pythonのファイル処理スレッドとPBVRのMCPワーカーがファイル通信を担当します。
- PBVRのGUI処理が適用済み状態をコピーし、Qtの値型でMCPワーカーへ渡します。
  通信スレッドからGUI・描画オブジェクトを直接参照しません。
- ObjectEditorはシーンへの登録・置き換え時に各オブジェクトのステップを記録します。
  全体の現在ステップはTimeStepControlToolBarが最後に完了した要求の値を保持します。
  Next入力や処理中の要求とは区別します。
- PBVRのデータ読み込みスレッドは入力のコピーから読み込み結果を生成し、
  GUI処理が要求の有効性を判定してからモデルへ反映します。

## 1. 専用Python環境の準備

Python 3.11以上を使用します。以下のリポジトリパスは環境に合わせて置き換えてください。
仮想環境の有効化は不要です。`requirements.txt`はMCP SDK `mcp==1.27.2`を指定しています。

### Windows

Developer Command Prompt for VS 2022で実行します。`py -3.11`はインストール済みの3.11以上に合わせて変更できます。

```cmd
cd /d "C:\path\to\CS-IS-PBVR\Client\MCP"
py -3.11 -m venv .venv
.venv\Scripts\python.exe --version
```

Python 3.11以上と表示されたら依存をインストールします。

```cmd
.venv\Scripts\python.exe -m pip install -r requirements.txt
```

### macOS

Python 3.12を使う例です。Homebrewを使う場合は `brew install python@3.12` で用意できます。
以下ではHomebrewがインストール先を返します。別の方法でインストールした場合は、該当するPythonの絶対パスを指定してください。
[HomebrewのPython 3.12](https://formulae.brew.sh/formula/python@3.12)

```sh
cd '/Users/your-user/path/to/CS-IS-PBVR/Client/MCP'
"$(brew --prefix python@3.12)/bin/python3.12" -m venv .venv
.venv/bin/python --version
```

Python 3.11以上と表示されたら依存をインストールします。

```sh
.venv/bin/python -m pip install -r requirements.txt
.venv/bin/python -m pip show mcp
```

`Version: 1.27.2` と表示されれば準備完了です。

既存の `.venv` がXcode付属のPython 3.9で作成されていると、pipは `mcp==1.27.2` を候補から除外します。
pipを更新しても仮想環境のPythonのバージョンは変わりません。`Client/MCP` に移動して次のように既存環境を退避し、作成手順をやり直してください。
[PyPIの配布要件](https://pypi.org/project/mcp/1.27.2/)

```sh
mv .venv ".venv-py39-$(date +%Y%m%d-%H%M%S)"
```

## 2. 通信先とPBVR Clientの起動

PBVR Clientと接続元が起動するPythonの双方に、`PBVR_CTRL_DIR`で同じ既存ディレクトリの絶対パスを指定します。
リポジトリ内の `Client/MCP/ctrl` を使えます。別のディレクトリを使う場合は事前に作成してください。

### macOSでQt Creatorから起動する場合

1. **Projects** で使用中のKitの **Run** を開き、`pbvr_client` の実行構成を選びます。
2. **Environment** の **Add** で、名前に `PBVR_CTRL_DIR`、値に
   `/Users/your-user/path/to/CS-IS-PBVR/Client/MCP/ctrl` に相当する絶対パスを引用符なしで入力します。
3. 起動中のPBVR Clientを終了し、同じ実行構成で起動し直します。DebugとReleaseを切り替える場合は、使う実行構成ごとに設定します。

[Qt Creatorの実行環境の設定](https://doc.qt.io/qtcreator/creator-how-set-project-environment.html#specify-the-run-environment)

### macOSでターミナルから起動する場合

環境変数を設定したターミナルから、`.app` 内の実行ファイルを直接起動します。

```sh
export PBVR_CTRL_DIR='/Users/your-user/path/to/CS-IS-PBVR/Client/MCP/ctrl'
'/path/to/PBVR.app/Contents/MacOS/pbvr_client'
```

### Windowsでコマンドプロンプトから起動する場合

Developer Command Prompt for VS 2022で環境変数を設定し、同じウィンドウから起動します。

```cmd
set "PBVR_CTRL_DIR=C:\path\to\CS-IS-PBVR\Client\MCP\ctrl"
"C:\path\to\PBVR\pbvr_client.exe"
```

いずれの方法でも、PBVR Clientの **Tools → MCP** を開き、エラーが出ていないことを確認します。
PBVR Clientは起動時に不足している通信ファイルを作成し、既存の `structured.log` は保持します。
通信先の指定や権限にエラーがある場合は、修正してからPBVR Clientを再起動してください。

## 3. 接続元アプリの設定

第1節のPython環境と第2節で起動したPBVR Clientを使います。接続元では同じ端末上のローカルチャットを使います。
設定例のパスは実在する絶対パスに置き換え、`PBVR_CTRL_DIR`はPBVR Clientの起動設定と揃えてください。
接続元アプリが `server.py` を起動します。同じ通信フォルダーでは、接続元を1つだけ有効にしてください。
別の接続元を使っていた場合は[3.4節](#34-接続元の切り替え)の手順で切り替えます。

### 3.1 Codex（macOS）

1. Codexを完全終了し、既存の `~/.codex/config.toml` があればバックアップします。
   `CODEX_HOME` や信頼済みプロジェクトの `.codex/config.toml` を使う場合は、実際に参照される設定ファイルを編集します。
2. 次の設定を追加します。既存の `[mcp_servers.pbvr]` と `[mcp_servers.pbvr.env]` があれば、その項目を更新します。
   他のサーバーや設定は保持します。

   ```toml
   [mcp_servers.pbvr]
   command = "/Users/your-user/path/to/CS-IS-PBVR/Client/MCP/.venv/bin/python"
   args = ["/Users/your-user/path/to/CS-IS-PBVR/Client/MCP/server.py"]
   cwd = "/Users/your-user/path/to/CS-IS-PBVR/Client/MCP"
   tool_timeout_sec = 180
   enabled_tools = ["get_state", "get_screenshot", "list_color_map_presets", "set_color_map_selector_tool_bar", "set_color_map_preset", "set_opacity_map_expression", "set_opacity_map_control_points", "set_transfer_function_range", "set_transfer_function_variable", "set_repetition_level", "set_point_size", "set_shading", "set_color_map_bar", "set_orientation_axis", "set_back_ground_color", "set_resolution", "set_label", "set_font_color", "set_volume_transform", "operate_play_back_control_tool_bar", "operate_time_step_control_tool_bar", "load_object", "delete_object", "set_display", "set_keep_initial", "set_keep_final", "set_focus", "set_object_color", "set_object_opacity", "set_particle_limit", "set_object_coordinate", "set_object_export", "connect", "initialize", "disconnect", "set_animation_image_capture", "set_animation_interpolation", "get_animation_key_frame", "delete_animation_key_frame", "delete_animation_all_key_frames", "play_animation", "save_animation_key_frames", "load_animation_key_frames"]

   [mcp_servers.pbvr.env]
   PBVR_CTRL_DIR = "/Users/your-user/path/to/CS-IS-PBVR/Client/MCP/ctrl"
   PBVR_MCP_TIMEOUT_SECONDS = "120"
   ```

3. Codexを起動し、ローカルのチャットで `/mcp` を開いて `pbvr` が有効か確認します。[3.5節](#35-疎通確認)でツールを呼び出します。

[macOS用のTOML設定例](chatgpt_mcp.macos.example.toml) · [CodexのMCP設定](https://learn.chatgpt.com/docs/extend/mcp)

### 3.2 ChatGPT Work（Windowsのデスクトップアプリ）

1. **設定 → MCP servers → Add server** を開きます。画面によっては **設定 → プラグイン → MCP → 追加 → カスタムMCPに接続する** から登録します。
2. 下表の値を入力して保存します。UIの各欄には引用符なしで入力します。

   | 項目 | 入力例 |
   | --- | --- |
   | 名前 | `pbvr` |
   | タイプ | `STDIO` |
   | 起動用コマンド | `C:/path/to/CS-IS-PBVR/Client/MCP/.venv/Scripts/python.exe` |
   | 引数（1項目） | `C:/path/to/CS-IS-PBVR/Client/MCP/server.py` |
   | 環境変数 `PBVR_CTRL_DIR` | `C:/path/to/CS-IS-PBVR/Client/MCP/ctrl` |
   | 環境変数 `PBVR_MCP_TIMEOUT_SECONDS` | `120` |
   | 作業ディレクトリ | `C:/path/to/CS-IS-PBVR/Client/MCP` |

3. ChatGPTを完全終了し、設定をバックアップします。通常は `%USERPROFILE%/.codex/config.toml` を開き、
   [Windows用のTOML設定例](chatgpt_mcp.windows.example.toml)に従って、既存の `[mcp_servers.pbvr]` に
   `tool_timeout_sec` と `enabled_tools` を追加または更新します。UIの登録の代わりに、同じTOML設定例から直接登録することもできます。
4. ChatGPTを起動し、Workのローカルプロジェクトのチャットで `/mcp` を開いて `pbvr` が有効か確認します。
   [3.5節](#35-疎通確認)でツールを呼び出します。

CodexとChatGPT Workの設定例では、Pythonの応答待ちを120秒、ホストのツール実行期限を180秒としています。
Python側の値を増やす場合はホスト側も調整してください。初期のログ読み取り、I/O、要求ロック待ちはPythonの応答待ち時間とは別にかかります。
[ホストのMCP設定リファレンス](https://learn.chatgpt.com/docs/config-file/config-reference)

### 3.3 Claude Desktop

1. macOSでは `~/Library/Application Support/Claude/claude_desktop_config.json` を編集します。
   **Settings → Developer → Edit Config** がある場合は、そこから設定ファイルを表示できます。
   編集前にClaude Desktopを完全終了し、既存のファイルがあればバックアップします。
2. 新規ファイルには次の設定を保存します。既存ファイルに `mcpServers` がある場合は、その中の `pbvr` だけを追加または更新します。
   他のサーバーや設定は保持します。

   ```json
   {
     "mcpServers": {
       "pbvr": {
         "command": "/Users/your-user/path/to/CS-IS-PBVR/Client/MCP/.venv/bin/python",
         "args": ["/Users/your-user/path/to/CS-IS-PBVR/Client/MCP/server.py"],
         "env": {
           "PBVR_CTRL_DIR": "/Users/your-user/path/to/CS-IS-PBVR/Client/MCP/ctrl",
           "PBVR_MCP_TIMEOUT_SECONDS": "120"
         }
       }
     }
   }
   ```

3. Claude Desktopを起動し、チャット入力欄の **＋ → Connectors** で `pbvr` と `get_state` を確認します。
   [3.5節](#35-疎通確認)でツールを呼び出します。

| OS | 設定例 | 仮想環境内のPython |
| --- | --- | --- |
| macOS | [claude_desktop_config.macos.example.json](claude_desktop_config.macos.example.json) | `.venv/bin/python` |
| Windows | [claude_desktop_config.example.json](claude_desktop_config.example.json) | `.venv/Scripts/python.exe` |
| Linux（パス形式の参考） | [claude_desktop_config.linux.example.json](claude_desktop_config.linux.example.json) | `.venv/bin/python` |

[Claude DesktopのローカルMCP設定](https://modelcontextprotocol.io/docs/develop/connect-local-servers) · [接続状況の確認方法](https://support.claude.com/en/articles/10949351-getting-started-with-local-mcp-servers-on-claude-desktop)

### 3.4 接続元の切り替え

1. 実行中の要求が終わってから、使用中の接続元アプリを完全終了します。PBVR用のPythonプロセスが停止したことを確認します。
2. 同じ通信フォルダーを使う別の接続元も開く場合は、そちらで `pbvr` が自動起動しないように設定します。
   例えばCodexの `[mcp_servers.pbvr]` では `enabled = false` を指定できます。
3. 切り替え先で `pbvr` を有効にし、同じ `PBVR_CTRL_DIR` で接続します。

通信先が同じでファイルに異常がなければ、PBVR Clientは起動したままで構いません。
通常の切り替えでは `command.txt` と `structured.log` をそのまま使います。
複数のPythonプロセス間の排他制御は実装していないため、別名での登録や別チャットからの二重起動にも注意してください。

### 3.5 疎通確認

1. 接続元のチャットで次のように依頼します。ツール実行の承認が表示された場合は承認します。

   > `pbvr` の MCP ツール `get_state` を引数なしで1回呼び出して、結果を表示してください。

2. 応答に `ok: true` と `result` が含まれ、PBVR Clientの **Tools → MCP** に要求と応答が表示されれば疎通成功です。
   PBVR Serverへの接続やデータの登録は不要です。データ未登録時の `result.objects` は `[]`、`result.current_time_step` は `null` です。

`pbvr` が表示されない場合は、接続元の再起動と有効化、Python実行ファイルと `server.py` のパス、仮想環境の依存パッケージを確認します。
ツールが表示されても応答がない場合は、PBVR Clientが起動していること、双方の `PBVR_CTRL_DIR`、PBVRのMCPドックのエラーを確認します。
Pythonの診断は標準エラー出力に記録されます。

以下の組み合わせで、利用者がローカルのSTDIO接続と `get_state` による状態取得を確認しています。

| OS | 接続元 | 確認内容 |
| --- | --- | --- |
| macOS | Codex | `get_state` で状態を取得 |
| macOS | Claude Desktop | `get_state` で状態を取得 |
| Windows | ChatGPT Work（デスクトップアプリ） | `get_state` で状態を取得（2026-11-10） |

## 4. 運用

GUIが重い処理中であれば状態取得もGUIの順番を待ちます。タイムアウトの原因は特定しません。
自動再送はなく、遅れて届いた応答はrequest_idが異なる次の要求に採用しません。

MCPドックは起動時非表示で、未表示・閉じた状態でも監視・ログ更新を続けます。
コマンド・書き込み成功応答・エラーを合計最新10件保持します。スクリーンショットの成功応答は
要求ID、画像の寸法、PNGのバイト数を表示し、画像データを含むJSON応答は`structured.log`に残ります。
閉じる操作は非表示にするだけです。PBVR終了時は監視タイマーとファイルを閉じ、
スレッドの終了を待ってから描画オブジェクトを破棄します。
接続状態表示・ハートビート・接続監視は設けていません。

ファイル異常の検出後はPBVRのMCP受付を停止し、過去の要求を読み直しません。
Pythonの待機中のログ異常もその要求を失敗させ、自動再送しません。
復旧には両方を停止し、ファイルを整理してPBVR→使用する接続元アプリの順に起動します。

自動ローテーションはありません。保存量と表示10件は別です。ログを整理する場合は：

1. 使用中の接続元アプリを完全終了し、当該Pythonサーバーが停止したことを確認する。
2. PBVRを終了する。
3. command.txtとstructured.logを必要に応じバックアップし、削除または空ファイルにする。
   書きかけの最終行もこの停止中に整理する。
4. PBVRを手動起動してから使用する接続元アプリを起動する。

履歴の書き換えを検出するため、消費済みファイルのSHA-256を再確認します。
ディスク読み取り量は履歴量に比例するため、大きくなる前に停止して整理してください。
ネットワーク共有、敵対的な同時書き換え、電源断時の永続化保証は対象外です。
Windowsが開いているファイルの削除・置換を拒否する場合、失敗した操作はファイル変更になりません。

## 5. 利用者による実機確認（Windows・macOSそれぞれ）

ローカルのSTDIO接続と `get_state` による状態取得の確認実績は[3.5節](#35-疎通確認)を参照してください。
以下は対象OSでの追加の検証項目です。

1. 両プロセスに同じ既存の絶対通信パスを設定し、PBVR→接続元アプリの順で起動する。
   macOSではMCP受付がWindows専用エラーにならないこと、日本語・空白を含むパスでも接続できることを確認する。
2. 公開ツールに`get_state`、`set_glyph_parameter`、`get_screenshot`、`list_color_map_presets`、`set_color_map_selector_tool_bar`、`set_color_map_preset`、`set_opacity_map_expression`、`set_opacity_map_control_points`、`set_transfer_function_range`、`set_transfer_function_variable`、`set_repetition_level`、`set_point_size`、`set_shading`、`set_color_map_bar`、`set_orientation_axis`、`set_back_ground_color`、`set_resolution`、`set_label`、`set_font_color`、`set_volume_transform`、`operate_play_back_control_tool_bar`、`operate_time_step_control_tool_bar`、`load_object`、`delete_object`、`set_display`、`set_keep_initial`、`set_keep_final`、`set_focus`、`set_object_color`、`set_object_opacity`、`set_particle_limit`、`set_object_coordinate`、`set_object_export`、`connect`、`initialize`、`disconnect`、`transfer_operator`、`send_chat`、`get_chat_log`、`add_share_view`、`get_share_list`、`apply_share_view`、`set_animation_image_capture`、`set_animation_interpolation`、`get_animation_key_frame`、`delete_animation_key_frame`、`delete_animation_all_key_frames`、`play_animation`、`save_animation_key_frames`、`load_animation_key_frames`が表示されることを確認し、`get_state`を呼び出す。
   `ok:true`、空データでは`objects:[]`・`current_time_step:null`・`total_particles:0`を確認する。
   空データの状態で `operate_time_step_control_tool_bar` に `{"parameter":"min","value":0}` を渡し、`time_step_range_unavailable` が返り、Min 欄が変わらないことを確認する。
   データ登録後もGUIの適用済み状態と応答を照合し、取得が設定変更やデータ要求を起こさないことを確認する。
   現在のリピートレベルを控え、`set_repetition_level`に`{"repetition_level":8}`を渡す。
   応答の`repetition_level`、GUIの現在値、続けて呼んだ`get_state`の`result.repetition_level`が8で一致することを確認し、元の値に戻す。
   表示中の点群がある状態で Point Size Control の値を控え、`set_point_size` に `{"point_size":1.5}` を渡す。応答の `point_size` と GUI の値が 1.5 で一致し、登録済みの点群の表示サイズが変わることを確認する。
   Shading Control が適用されるオブジェクトを表示し、`get_state` の `result.shading` を控える。`set_shading` に `{"shading_type":"Phong","ambient":0.5}` を渡し、応答と GUI、続けて呼んだ `get_state` の値が一致し、省略した係数が維持されることを確認する。`None` に切り替えて係数を保持したまま陰影が消えることと、`{"ambient":1.01}` が拒否されることを確認し、最後に控えた設定を復元する。
   別の点群を新規登録し、設定が引き継がれないことを確認する。同じ値を再指定し、新規登録した点群にも適用されることを確認する。`1.505` や範囲外の値ではツールエラーが返り、設定が変わらないことを確認してから元の値に戻す。
   ボリュームデータを表示し、Volume Transform の適用値を控える。`set_volume_transform` に `{"Translation":{"XAxis":0.25,"YAxis":-0.5,"ZAxis":0},"Scale":0.75,"Rotation":{"XAxis":-30,"YAxis":0,"ZAxis":15}}` を渡し、応答、GUI の各入力欄、描画を確認する。タイムステップを切り替え、粒子表示に変換が引き継がれることを確認する。`Scale` を `0` にした要求と `Rotation` の軸を1つ欠いた要求でツールエラーが返り、設定が維持されることを確認してから元の値に戻す。
   `get_screenshot`を引数なしで呼び出し、ホストが受け取ったPNG画像とPBVRの可視化領域を照合する。
   大きな画像では必要に応じて縮小され、ドックに要求ID・寸法・PNGのバイト数、`structured.log`に画像データが記録されることを確認する。
   `list_color_map_presets`を引数なしで呼び出し、`presets`の件数と並びが Transfer Function Editor の「Edit Color Map」で開く Preset タブと一致することを確認する。PBVR サーバに未接続の状態でも成功することを確認する。
   Local と LocalClientAndServer ではクライアント上、リモート CS とリモート IS ではサーバ上に実在するファイルの絶対パスを `load_object` に渡す。`{"registered":true}` が返る時点で対象の行が登録され、他の行の未適用変更も反映されていることを確認する。同じパスを再指定しても行が増えないことを確認する。続けて `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡して表示を確認する。
   存在しないファイルや未対応形式を指定し、ツールエラーが返ることと ObjectEditor に行が追加されないことを確認する。
   最小タイムステップより前に移動できるオブジェクトを選び、Display を ON にして、元の Keep Initial の値を控える。現在のタイムステップを対象の最小より前に設定し、`set_keep_initial` を `keep_initial: true` と `keep_initial: false` で呼び出す。応答の UUID、`keep_initial` と `show_before_minimum`、GUI のチェック状態を照合する。ON で最小タイムステップの状態が表示され、OFF で非表示になり、現在のタイムステップが維持されることを確認する。最小タイムステップのデータが未読み込みの場合は ON の後に `jump` で読み込む。存在しない UUID に対しては `object_not_found` を確認し、確認後は元の設定に戻す。
   最大タイムステップより後に移動できるオブジェクトを選び、Display を ON にして、元の Keep Final の値を控える。対象の最大タイムステップのデータを読み込み、現在のタイムステップを対象の最大より後に移動する。`set_keep_final` を `keep_final: true` と `keep_final: false` で呼び出し、応答の UUID、`keep_final` と `show_after_maximum`、GUI のチェック状態を照合する。ON で最大タイムステップの状態が表示され、OFF で非表示になり、現在のタイムステップが維持されることを確認する。同じ値を再指定した場合も成功し、存在しない UUID では `object_not_found` が返ることを確認する。確認後は元の設定に戻す。
   座標範囲が異なる複数のオブジェクトで元の Focus 設定を控え、`set_focus` を `focus: true` と `focus: false` で呼び出す。応答の UUID と Focus を `get_state` と GUI のチェック状態に照合し、ON の対象を囲む範囲に表示座標が更新されることを確認する。最後の対象を OFF にした場合は直前の表示座標範囲が維持されること、同じ値の再指定は成功し、存在しない UUID では `object_not_found` が返ることを確認する。確認後は元の設定に戻す。
   STL と KVSML のポリゴンを読み込んで表示させ、`set_object_color` に対象の `uuid` と `color: [255, 128, 0]` を渡す。応答の UUID と RGB、対象の色見本と描画を確認し、元の色に戻す。対応外の形式、未読み込みの対象、範囲外の RGB でツールエラーを確認する。
   同じ対象を `set_object_opacity` の `id` に指定し、`opacity` を `0`、`0.25`、`1` の順で変更する。各応答の ID と不透明度、Object Editor の値と描画を確認する。同じ値の再指定で成功し、`0.255`、範囲外の値、対応外の形式でツールエラーになることを確認する。
   PBVR サーバを起動し、未接続の状態から`connect`を引数なしで呼び出して`{"connected":true}`を確認する。
   Communication 画面にサーバ側のボリュームデータファイルパスを設定し、`initialize`を引数なしで呼び出す。`server_point_object_registered: true`と`point_object_uuid`を確認する。Object Editor の Server Point Object と応答の UUID は、`get_state`の`result.objects`で照合する。
   CS と IS のそれぞれで Server Point Object が1件のときに `set_particle_limit` を `{"particle_limit":2000000}` で呼び出す。別の種類の行を選択していても対象の Particle Limit が更新され、同じ値の再指定も成功することを確認する。対象が0件または複数件の場合と、範囲外の値を指定した場合はエラーになることを確認する。
   SPX を CS モードで可視化し、`set_particle_limit` で `1000`、`2000000` の順に設定する。それぞれ `operate_play_back_control_tool_bar` に `{"button":"first"}` を渡し、読み込み完了後の `get_state` で同じ `current_time_step` と GUI の Total Particles に一致する `result.total_particles` を確認し、粒子数を比較する。
   CS モードで Server Point Object が1件のときに、`set_object_coordinate` を `{"x":"","y":"","z":"2*z"}` で呼び出し、応答の UUID と3軸を対象行の Coordinate 欄と照合する。同じ値で再度呼び出して成功を確認する。`jump` で表示を確認し、確認後に元の式を設定する。Server Point Object が0件または複数件の場合と、IS モードではエラーになることを確認する。
   CS の Server Point Object が1件のときに `set_object_export` を `enabled: true` とクライアント上の空の既存フォルダーで呼び出す。応答と GUI の Export が ON になり、呼び出し直後はフォルダーが空であることを確認する。粒子データを要求し、KVSML と外部バイナリが出力されることを確認する。`enabled: false` で応答と GUI の Export が OFF になり、別のステップを要求しても追加出力がないことを確認する。
   `operate_play_back_control_tool_bar` に `{"button":"jump"}` を渡し、応答の `time_step` を GUI の `Current Time Step` と照合する。
   初回導通と jump の後、`set_color_map_preset` に `{"tf_index":0,"name":"Viridis (matplotlib)"}` を渡し、`{"applied":true}` と Transfer Function Editor の C1 の Color Map 表示を照合する。続けて `{"button":"jump"}` を渡し、描画の色が変わることを `get_screenshot` で確認する。
   一覧にない名前、伝達関数の数以上の `tf_index`、初回導通の前、未接続のそれぞれでツールエラーが返り、伝達関数の設定が変わらないことを確認する。
   続けて `set_opacity_map_expression` に `{"tf_index":0,"expression":"exp(0-((x-0.6)/0.1)^2)"}` を渡し、`applied: true`、ほぼ 0 の `min_opacity`、`max_opacity: 1` と Transfer Function Editor の O1 の Opacity Map 表示を照合する。`{"button":"jump"}` を渡し、描画が変わることを `get_screenshot` で確認する。
   `abs(x)` のような誤った式、`sqrt(x-0.5)` のように値を計算できない点がある式、伝達関数の数以上の `tf_index` のそれぞれでツールエラーが返り、伝達関数の設定が変わらないことを確認する。
   Opacity Map Editor の Expression タブに `sqrt(x-0.5)` を入力し、入力欄が赤くなって Opacity Map Palette が変わらないことも確認する。確認後は `{"tf_index":0,"expression":"x"}` で線形の不透明度マップに戻す。
   `set_opacity_map_control_points` に `{"tf_index":0,"points":[{"x":0,"opacity":0},{"x":0.12,"opacity":0},{"x":0.15,"opacity":0.5},{"x":1,"opacity":0.5}]}` を渡し、`applied: true`、`min_opacity: 0`、`max_opacity: 0.5` と Transfer Function Editor の O1 の Opacity Map 表示を照合する。`{"button":"jump"}` を渡し、描画が変わることを `get_screenshot` で確認する。
   同じ `x` の点を含む指定、点が 1 個の指定、伝達関数の数以上の `tf_index` のそれぞれでツールエラーが返り、伝達関数の設定が変わらないことを確認する。
   Opacity Map Editor の Control Points タブで点を入力し、従来どおり Opacity Map Palette に折れ線が表示されることを確認する。Opacity の欄に `nan` と入力した行が無視されることも確認する。確認後は `set_opacity_map_expression` に `{"tf_index":0,"expression":"x"}` を渡して線形の不透明度マップに戻す。
   Transfer Function Editor の C1 と O1 の範囲の決め方と値を控える。jump の後、`set_transfer_function_range` に `{"tf_index":0,"channel":"color","mode":"server"}` を渡し、応答の `server_min`、`server_max` と Transfer Function Editor の C1 の Server Side Min Max 欄を照合する。
   その範囲の内側の値で `{"tf_index":0,"channel":"color","mode":"user","range_min":<下端>,"range_max":<上端>}` を渡し、`applied: true`、`mode: "user"`、`user_min`、`user_max` と C1 の User Defined Min Max の選択と値を照合する。`channel` を `opacity` にして O1 も同様に確認する。`{"button":"jump"}` を渡し、描画が変わることを `get_screenshot` で確認する。
   `range_min` が `range_max` 以上の指定、`mode` が `server` で `range_min` を付けた指定、伝達関数の数以上の `tf_index` のそれぞれでツールエラーが返り、伝達関数の設定が変わらないことを確認する。確認後は控えておいた範囲の決め方と値に戻す。
   Transfer Function Editor の C1 と O1 の変数と範囲を控える。`set_transfer_function_variable` に `{"tf_index":0,"channel":"color","variable":"z"}` を渡し、`applied: true`、`variable: "z"` と C1 の変数欄を照合する。`set_transfer_function_range` に `{"tf_index":0,"channel":"color","mode":"server"}` を渡してから `{"button":"jump"}` を渡し、Z 座標に沿って色が変わることを `get_screenshot` で確認する。
   データの成分数を超える成分（1 成分のデータなら `q2`）、`Q1`、`q1*-1`、空白だけの式のそれぞれでツールエラーが返り、エラーメッセージに理由が入り、伝達関数の設定が変わらないことを確認する。確認後は控えておいた変数と範囲に戻す。
   複数ステップを持つデータで Min・Max 欄と Step Interval 欄の現在値を控える。`operate_time_step_control_tool_bar` で有効な別の値を設定し、`changed: true` と GUI の値を照合する。同じ値を再指定して `changed: false` を確認する。
   `first` と `last` の `time_step` を設定した Min と Max に照合する。Min が Max を超える値や範囲外の値を指定して `invalid_arguments` が返り、GUI の値が変わらないことを確認する。確認後は控えた値に戻す。
   `play`、`reverse`、`keepLast` を順に ON にして、各モードで `checked: true` と GUI の状態を照合する。ON の間に `loop` を切り替えられ、`jump` は `button_disabled` になることを確認する。各モードは同じボタンで OFF にし、`loop` の設定も元に戻す。
   `disconnect`を引数なしで呼び出し、`{"disconnected":true}`が返り、Communication 画面で CS・ISモード、サンプリングタイプ、CS モードの両ファイルパスを編集できることを確認する。
   未接続のまま`disconnect`を再度呼び出し、同じ成功応答が返ることを確認する。
   同じサーバの IP を`connect`の`ip_address`で指定し、接続できることと画面のアドレス入力欄が保持されることを確認する。
   再接続後に Communication 画面で Apply を押し、変更した設定で初期化されることを確認する。
   `disconnect`後に接続できない IP を指定し、`connected: false`と理由が返り、再接続できることを確認する。
3. [3.4節](#34-接続元の切り替え)の手順で接続元を切り替え、それぞれから状態を取得できることを確認する。
4. PBVRを停止して状態取得を要求し、Pythonの応答待ち期限で失敗し、自動再送しないことを確認する。
   PBVRを再起動してから新しい要求を1回送り、古い応答と混同しないことを確認する。
5. 応答待ちをキャンセルし、次の要求が開始できること、要求が自動再送されないことを確認する。
6. 専用の検証用通信フォルダーで、監視中の削除・置換・短縮・既読部分変更を各ファイルへ個別に行う。
   command.txtは次の監視時、structured.logは次の応答書き込み時に異常を検出し、受付を停止することを確認する。
   structured.logへの別ライターの追記、起動時の未完末尾、書き込み権限・同期エラーも確認する。
   OSが操作を拒否した場合は、変更が成功したケースとは区別する。各ケース後は両プロセスを停止して復旧する。
7. 削除の確認専用に座標範囲が異なる2件を登録し、一方だけを Focus にする。その UUID を `delete_object` に渡し、成功応答、一覧とシーンからの削除、残った先頭行への Focus の移行、表示座標の更新を確認する。最後の1件の削除では直前の表示座標範囲が維持され、同じ UUID を再指定すると `object_not_found` になることを確認する。サーバ管理の対象は、別の接続クライアントの一覧からも消えることを確認する。

macOSもWindowsと同様にファイルID・消費済み部分のハッシュで履歴を検証します。
macOSではデバイス番号とinodeで同一性を判定し、書き込み後に`fsync`します。
短い書き込みは未書き込み部分を続け、open/read/write/fsyncの中断（EINTR）は再試行します。
要求や応答全体の再送はしません。seekやファイル情報取得などの失敗はエラーとして扱います。
途中の失敗は受付停止として扱い、部分行を成功応答として表示しません。

### Glyph Editor の実機確認

確認前に `get_state().result.glyph` と Display、Current Time Step、Next Time Step、Min、Max、Step Interval を控えます。未 Apply の編集があれば先に GUI で確認してください。以下は物理量が 3 つ以上あり、初期の方向が q1、q2、q3 の場合の例です。

| 確認 | 代表的な MCP 入力と期待結果 |
| --- | --- |
| 正常系・部分指定 | `{"type":"Sphere","scale_factor":1.5,"color_map":"Viridis (matplotlib)"}`。指定項目だけが変わり、`glyph` を GUI と `get_state().result.glyph` に照合できる |
| Direction の入れ替え | 初期の方向から `{"direction1":"q2"}` は拒否、`{"direction1":"q2","direction2":"q1"}` は成功 |
| モード変更 | `{"size_mode":"Variable Array","size_variables":["q1","q2","q1"],"color_mode":"Variable Array","color_variables":["q3"]}`。配列の順序・重複と個数を確認。`{"distribution_mode":"Every Nth Point","stride":3}` で間引きを設定 |
| 不正な入力 | `{"distribution_mode":"All Points","seed":1}`、`{"distribution_mode":"Every Nth Point","stride":0}`、`{"scale_factor":1.234}`、`{"type":"Sphere","stride":null}`、存在しない物理量やプリセットを拒否し、設定値を維持 |
| 未 Apply の編集 | GUI で設定を編集したまま `{"type":"Diamond"}` を送ると拒否。編集中の値を GUI に維持し、`get_state` は適用済み値と `has_unapplied_changes:true` を返す |
| 変更なし | `{}` または適用済みと同じ値で通常は `changed:false,time_step:null`。Apply と更新の送信も発生しない |
| CS | Current と Next を異なる値にして変更。返る `time_step` は Current と一致し、Current、Next、Min、Max、Step Interval、Display は確認前の値を維持する。Glyph を非表示にした場合も同様 |
| IS | 初回表示前または表示中に変更。Apply 成功で `time_step:null` を返し、表示ステップと Display を維持する。シミュレーションへの反映とデータ生成は別途確認 |
| CS の応答照合 | 2 クライアントで同じステップを要求し、別クライアントの応答だけでは Glyph 更新が完了しないことと、そのクライアントは従来形式でデータを受け取ることを確認 |
| CS の更新再試行 | Apply 後の更新だけがタイムアウトした場合、`get_state` で適用済み値を確認する。遅い応答を待たずに `{}` を送り、Apply を再送せず、新しい応答で `changed:false` と更新した Current が返ることを確認 |
| 旧Server | RequestId 付き更新に未対応の Server では、CS の更新を伴う操作が Apply 前に `glyph_refresh_unsupported` で拒否されることを確認 |

確認後は控えた値を `set_glyph_parameter` で戻します。Variable Array の配列、Uniform のサンプル点数とシード、Every Nth Point の Stride は対応モードで指定してください。元のモードで使わない保持値も復元する場合は、先にその値を使用するモードで設定し、最後に元のモードへ戻します。手動編集された Color Map は `color_map_rgb` として取得できますが、MCP の `color_map` はプリセット名のみを受け付けるため、元の色配列は GUI で復元してください。

## 未対応事項

リピートレベル以外の設定変更、転送関数詳細、OpenXR、Windows・macOS以外のPBVR側ファイル通信、
複数インスタンス、自動ローテーションには対応していません。
データ読み込み中の色・不透明度Applyによる設定と描画データの混在は、別途対応が必要です。

操作コマンドを追加するときは、`Shared/JsonKeys.h` の `Protocol::Events` にコマンド名を定義し、
`MainWindow` にGUIハンドラーを実装して `mcpCommandHandlers()` の対応表に登録します。
ワーカーは起動時に対応表からコマンド名を受け取り、未登録コマンドの判定に使います。
MCPホストに公開するツールは、`tools/` 内で操作対象に対応するファイルの `register_tools(mcp, transport)` 内に `@mcp.tool()` で定義します。画面全体に関わるツールの定義先は `tools/main_window.py` です。
各ファイルのコメントアウトされた記入例を使えます。そのファイルに最初のツールを追加するときは、`server.py` にモジュールのインポートと `register_tools(mcp, transport)` の呼び出しを追加します。
公開説明の記入欄と実装・確認手順は [MCPツール追加テンプレート](TOOL_ADDITION_TEMPLATE.md) を参照してください。

## MCPツール定義表の更新

公開仕様は [`tools/`](tools/) の定義で管理します。ツールを追加・変更・削除したときは、
[`server.py`](server.py) の登録先と各ツールの型注釈、戻り値モデル、docstring を確認し、
必要に応じて Excel の一覧を手動で更新します。通信仕様の詳細は [`PROTOCOL.md`](PROTOCOL.md) を参照してください。
Excel は `MCPツール定義表_yyyymmddhhmm.xlsx` というファイル名で `generated/` に保存し、ローカルで管理します。
`yyyymmddhhmm` には、保存時の日本時間の年月日と時分を12桁で記入します。時刻は24時間表記です。
一覧シートの上部には、参照した Git ブランチ名とコミットの完全な SHA を記載します。
作成・更新時に `git branch --show-current` と `git rev-parse HEAD` で確認し、表に反映した定義に
未コミットの変更が含まれる場合は、その旨も併記します。

## s86からのリモート接続

WebSocket中継を使います。Claude Codeはs86側の中継にstdioで接続し、Windows側の中継がSSHローカルポート転送を経由して接続します。Windows側の中継は、このリポジトリの`server.py`をstdioの子プロセスとして起動します。通信ファイルはWindows上のPBVRと`server.py`の間で使います。

### Windows側の準備

第1節のMCP用Python環境を準備します。Windows側の中継コードと依存定義は、このリポジトリの`Client/MCP/remote_mcp`にあります。Developer Command Prompt for VS 2022で`Client\MCP`に移動し、依存ライブラリを追加します。`remote_mcp.windows.json`を既に作成している場合は、その設定を使用できます。

```cmd
cd /d "C:\path\to\CS-IS-PBVR\Client\MCP"
.venv\Scripts\python.exe -m pip install -r remote_mcp\requirements.txt
if not exist remote_mcp.windows.json copy /-Y remote_mcp.windows.example.json remote_mcp.windows.json
```

`remote_mcp.windows.json`の`C:/path/to/CS-IS-PBVR`を実際のリポジトリの絶対パスに置き換えます。`mcp_server.env.PBVR_CTRL_DIR`を第2節でPBVR Clientに指定する値と揃え、PBVR Clientを起動します。接続確認に使うデータを開き、同じ通信ディレクトリを使用するローカルのMCPサーバーは終了しておきます。

### 接続と確認

1. s86のログインノードで次を実行します。Phase 4と同じ中継ソースと依存ライブラリを配備済みの環境を使います。`~/claude-sandbox/remote-mcp`はPhase 4の配備先です。別の場所に配備している場合は`run.sh`のパスを置き換えます。

   ```sh
   bash ~/claude-sandbox/remote-mcp/run.sh --remote-mcp ~/work
   ```

2. `Remote MCP endpoint`が表示されたら、Windowsの別のDeveloper Command Prompt for VS 2022で`ComputeHost`と`ComputePort`を表示値に置き換えてSSH転送を開始し、その端末を開いたままにします。

   ```cmd
   ssh -N -o ExitOnForwardFailure=yes -L 127.0.0.1:28080:ComputeHost:ComputePort s86
   ```

3. s86側の待機プロンプトでEnterを押し、Windows側の準備で使った端末ですぐに中継を起動します。

   ```cmd
   .venv\Scripts\python.exe remote_mcp\websocket_client.py --config remote_mcp.windows.json
   ```

4. Claude Codeの`/mcp`で`pbvr-remote`の接続を確認します。`get_state`を呼び出し、`ok: true`と`result.objects`の内容がWindows側で開いたデータと一致することを確認します。
5. Claude CodeとWindows側のSSH転送を終了し、中継とその子プロセスのMCPサーバーが終了することを確認します。
