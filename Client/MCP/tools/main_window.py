"""MainWindowのMCPツール定義。"""
from base64 import b64decode

from mcp.server.fastmcp import FastMCP
from mcp.types import ImageContent, ToolAnnotations

from transport import FileTransport


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """MCPツールを登録する。mcp は公開先、transport は共有のファイル通信経路。"""

    @mcp.tool()
    async def get_state() -> dict:
        """
        処理内容：クライアントのすべてのパラメータの取得を目指す。現時点では、取得に対応している項目をまとめて返す。
        LLM向け説明：現在の取得対象はカメラ、ビューポートの寸法、リピートレベル、適用済みタイムステップ、Total Particles、登録済みオブジェクトの情報など。
        result.current_time_step は適用済みのステップ。初回表示前は null で、オブジェクトの座標範囲も
        null の場合がある。CS で座標範囲が必要なら operate_play_back_control_tool_bar の jump で初回表示後に再取得する。
        result.glyph は Client が最後に受信または Apply した Glyph 設定。手動 Apply は Client の適用済み値を基準とする。
        has_unapplied_changes は GUI に未 Apply の編集があるかを示す。利用できない状態では result.glyph は null。
        カラーマップがプリセットと完全一致する場合は color_map に名前、それ以外は color_map_rgb に全 RGB 値を返す。
        result.plot_over_line は GUI の現在の入力値（ON/OFF、Resolution、選択中の物理量、始点・終点）を返す。
        未適用の編集値も含むため、Server の適用済み設定や表示中のグラフを生成した設定と一致するとは限らない。
        result.plot_over_line.has_unapplied_changes は GUI の未適用変更の有無。比較対象がなければ null。
        各点の coords はデータ座標、translation は表示上の移動量。set_plot_over_line_points には coords を使う。
        result.total_particles は Total Particles に反映済みの粒子数。集計対象がなければ 0 を返す。
        result.user_id は自分の User ID、result.logged_in_user_ids はログイン中の User ID 一覧、result.operator_id は現在の操作権限者の User ID。
        User ID は整数。未接続時は ID に null、一覧に空配列が入り、操作権限者がいないときは operator_id に null が入る。
        result.connection の connected は両 WebSocket の接続状態、host と port は接続先、initialized は Client の初期化完了状態。
        initialization_pending が true の間は initialize を再実行しない。初期化前は接続済みでも visualization_mode が local の場合がある。
        result.connection.initialization は成功した要求の mode、sampling_type、volume_data_file_path、
        transfer_function_file_path（未指定時は null）を返す。要求情報が不明なら initialization は null。初期化後の編集は反映しない。
        オブジェクトの登録状況は result.objects で確認する。
        result.play_back_control の play、reverse、keep_last、loop はボタンのチェック状態。切り替え前に確認する。
        data_request_pending はタイムステップのデータ要求中を示す。停止後も要求済みのデータが適用される場合がある。
        result.shading には現在の方式 (shading_type) と ambient、diffuse、specular、shininess が入る。
        result.color_map_selector には ColorMapSelectorToolBar の現在の表示名 (selected_label) と
        0 始まりの選択インデックス (selected_index) が入る。未選択の場合は両方とも null を返す。
        result.animation_control には Image Capture の ON/OFF (image_capture)、ベース名 (image_file_name)、
        interpolation、total_key_frames、total_animation_frames が入る。
        Preference の適用値は color_map_bar、orientation_axis、background_color、labels、font_color に入る。
        viewport.width と viewport.height は可視化スクリーンの論理ピクセル単位の実寸。
        Particle Limit を変更した前後の粒子数は、同じタイムステップの読み込みが完了してから比較する。
        完了条件(同期)：要求に対応する成功応答を受け取り、応答に現時点で取得対象としている情報が含まれていること。
        R/W(副作用)：R
        """

        # NOTE: 今後の取得候補はカラーマップ、不透明度マップ。
        return await transport.request("GetState")

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=True), structured_output=False)
    async def get_screenshot() -> ImageContent:
        """
        処理内容：クライアントの可視化領域を撮影し画像を返す。
        LLM向け説明：可視化スクリーン上のオブジェクト、マーカー、ライン、カラーマップバー、座標軸などを確認する。
        Qt の Editor、ダイアログ、ツールバー、入力欄、Plot Over Line / Plot Over Time のグラフは写らない。
        マーカーなどが見えない場合は、他のオブジェクトに隠れている可能性がある。get_state で表示状態を確認し、
        必要に応じて set_display や set_volume_transform で見え方を調整する。画像は応答サイズに応じて縮小される場合がある。
        完了条件(同期)：要求に対応する成功応答を受け取り、画像データを確認してMCPクライアントに返す。
        R/W(副作用)：R
        """
        response = await transport.request("GetScreenshot")
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")

        data = response["result"].get("ImageData")
        if not isinstance(data, str):
            raise RuntimeError("Screenshot response is missing image data")
        try:
            png = b64decode(data, validate=True)
        except ValueError as error:
            raise RuntimeError("Screenshot response contains invalid Base64 image data") from error
        if not png.startswith(b"\x89PNG\r\n\x1a\n"):
            raise RuntimeError("Screenshot response does not contain a PNG image")
        return ImageContent(type="image", data=data, mimeType="image/png")


# MCPツールの記入例。
# 公開名、説明、型・制約、ファイル通信のコマンド名とキーを実際の仕様に置き換える。
#
# すでに register_tools がある場合は、ツール定義を既存の関数内に追加する。
#
# from typing import Annotated
#
# from mcp.server.fastmcp import FastMCP
# from pydantic import BaseModel, Field
#
# from transport import FileTransport
#
# 値の型と制約をまとめた定義
# ExampleValue = Annotated[int, Field(strict=True, ge=1, le=100, description="設定値")]
#
# MCP ツールが成功時にデータを返す前に値を検証するためのクラス
# class SetExampleValueResult(BaseModel):
#     example_value: ExampleValue = Field(description="適用後の値") # メンバ変数
#
# def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
#     """MCPツールを共有のサーバーと通信経路に登録する。"""
#     @mcp.tool()
#     async def set_example_value(example_value: ExampleValue) -> SetExampleValueResult:
#         """
#         処理内容：
#         LLM向け説明：
#         完了条件(同期)：
#         R/W(副作用)：
#         """
#
#         # SetExampleValue:コマンド名、command.txtに記述されるもの
#         # arguments:引数の辞書
#         # ExampleValue:辞書のキー
#         # example_value:辞書の値
#         response = await transport.request("SetExampleValue", arguments={"ExampleValue": example_value})
#
#         if not response["ok"]:
#             error = response["error"]
#             raise RuntimeError(f"{error['code']}: {error['message']}")
#
#         return SetExampleValueResult(example_value=response["result"].get("ExampleValue"))
