"""PreferenceのMCPツール定義。"""
from typing import Annotated

from mcp.server.fastmcp import FastMCP
from mcp.types import ToolAnnotations
from pydantic import BaseModel, Field

from transport import FileTransport


Display = Annotated[bool, Field(strict=True, description="表示する場合は true、非表示にする場合は false")]
Caption = Annotated[str, Field(strict=True, max_length=32767, description="凡例バーの上に表示する文字列")]
OrientationType = Annotated[int, Field(strict=True, ge=0, le=1, description="0 = Horizontal、1 = Vertical")]
AxisType = Annotated[int, Field(strict=True, ge=0, le=2, description="0 = CorneredAxis、1 = CenteredAxis、2 = NoneAxis")]
BoxType = Annotated[int, Field(strict=True, ge=0, le=1, description="0 = WiredBox、1 = SolidBox")]
RGBComponent = Annotated[int, Field(strict=True, ge=0, le=255)]
RGBColor = Annotated[
    list[RGBComponent],
    Field(strict=True, min_length=3, max_length=3, description="赤・緑・青の順に 0～255 の整数を3つ指定"),
]
Width = Annotated[int, Field(strict=True, ge=310, le=3840, description="可視化スクリーンの幅（論理ピクセル）")]
Height = Annotated[int, Field(strict=True, ge=310, le=2160, description="可視化スクリーンの高さ（論理ピクセル）")]
ShowFps = Annotated[bool, Field(strict=True, description="FPS を表示する場合は true")]
ShowTimeStep = Annotated[bool, Field(strict=True, description="現在のタイムステップを表示する場合は true")]


class SetColorMapBarResult(BaseModel):
    display: Display
    caption: Caption
    orientation_type: OrientationType


class SetOrientationAxisResult(BaseModel):
    display: Display
    axis_type: AxisType
    box_type: BoxType


class SetColorResult(BaseModel):
    color: RGBColor


class SetResolutionResult(BaseModel):
    width: Width
    height: Height


class SetLabelResult(BaseModel):
    show_fps: ShowFps
    show_time_step: ShowTimeStep


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """Preference の書き込みツールを MCP サーバーに登録する。"""
    write_annotations = ToolAnnotations(readOnlyHint=False, idempotentHint=True)

    async def request_preference(command: str, arguments: dict) -> dict:
        """要求に対応する適用結果を返し、PBVR の失敗をツールエラーとして伝える。"""
        response = await transport.request(command, arguments=arguments)
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return response["result"]

    @mcp.tool(annotations=write_annotations)
    async def set_color_map_bar(display: Display, caption: Caption, orientation_type: OrientationType) -> SetColorMapBarResult:
        """
        処理内容：可視化ウィンドウの左上にある凡例バーの表示、キャプション、向きを設定する。
        LLM向け説明：caption はバーの上に表示する文字列。orientation_type は 0 = Horizontal（横）、
        1 = Vertical（縦）。display が false の場合もキャプションと向きは適用する。
        caption に空文字列を指定すると見出しが消え、バーと範囲の数値は表示できる。
        範囲の数値は横向きではバーの下、縦向きではバーの右に表示される。
        現在の表示、キャプション、向きは get_state の result.color_map_bar で確認できる。
        完了条件(同期)：対応する成功応答から、描画側で確認した表示、キャプション、向きを返す。
        R/W(副作用)：W
        """
        result = await request_preference(
            "SetColorMapBar", {"IsDisplay": display, "Caption": caption, "OrientationType": orientation_type},
        )
        return SetColorMapBarResult.model_validate(result)

    @mcp.tool(annotations=write_annotations)
    async def set_orientation_axis(display: Display, axis_type: AxisType, box_type: BoxType) -> SetOrientationAxisResult:
        """
        処理内容：オリエンテーションボックスの表示、軸の形式、ボックスの形式を設定する。
        LLM向け説明：axis_type は 0 = CorneredAxis、1 = CenteredAxis、2 = NoneAxis。
        box_type は 0 = WiredBox、1 = SolidBox。display が false の場合も両方の形式を適用する。
        ボックスは可視化スクリーンの右下に表示される。CorneredAxis は角を基点に、CenteredAxis は中心を基点に XYZ 軸を描く。
        NoneAxis は軸と軸名を消し、display が true ならボックスを残す。WiredBox は枠線、SolidBox は面を描く。
        ボックス全体を隠すには display を false にする。現在の設定は get_state の result.orientation_axis で確認できる。
        完了条件(同期)：対応する成功応答から、描画側で確認した表示と両方の形式を返す。
        R/W(副作用)：W
        """
        result = await request_preference(
            "SetOrientationAxis", {"IsDisplay": display, "AxisType": axis_type, "BoxType": box_type},
        )
        return SetOrientationAxisResult.model_validate(result)

    @mcp.tool(annotations=write_annotations)
    async def set_back_ground_color(color: RGBColor) -> SetColorResult:
        """
        処理内容：可視化スクリーンの背景色を設定する。
        LLM向け説明：color は [R, G, B] の順で、各成分は 0～255 の整数。
        色は描画シーンの単色の背景として画面全体に適用される。凡例やラベルの読みやすさを保つには文字色との明暗差を考慮する。
        適用済みの RGB は get_state の result.background_color で確認できる。
        完了条件(同期)：対応する成功応答から、シーンで確認した背景色を返す。
        R/W(副作用)：W
        """
        result = await request_preference("SetBackGroundColor", {"Color": color})
        return SetColorResult.model_validate(result)

    @mcp.tool(annotations=write_annotations)
    async def set_resolution(width: Width, height: Height) -> SetResolutionResult:
        """
        処理内容：可視化スクリーンの幅と高さを設定する。
        LLM向け説明：単位は論理ピクセル。width は 310～3840、height は 310～2160 の整数。
        現在の論理寸法は get_state の result.viewport.width と result.viewport.height で確認できる。
        get_screenshot の PNG 寸法は、画面の device_pixel_ratio や応答サイズに合わせた縮小で論理寸法と異なることがある。
        完了条件(同期)：対応する成功応答からスクリーンの実寸を返す。指定と異なる場合は実寸を含むエラーを返す。
        R/W(副作用)：W
        """
        result = await request_preference("SetResolution", {"Width": width, "Height": height})
        actual_width = result.get("width")
        actual_height = result.get("height")
        if type(actual_width) is int and type(actual_height) is int and (actual_width, actual_height) != (width, height):
            raise RuntimeError(
                f"resolution_mismatch: Actual screen size in logical pixels: width={actual_width}, height={actual_height}."
            )
        return SetResolutionResult.model_validate(result)

    @mcp.tool(annotations=write_annotations)
    async def set_label(show_fps: ShowFps, show_time_step: ShowTimeStep) -> SetLabelResult:
        """
        処理内容：FPS と現在のタイムステップの表示を個別に設定する。
        LLM向け説明：show_fps は描画のフレームレート、show_time_step は現在のタイムステップ番号の表示。
        各引数で true は表示、false は非表示を意味する。
        画面の左下に FPS、その右に Time step が表示される。タイムステップがまだ適用されていない初期状態では
        画面に Time step: -1 と表示されることがあり、get_state の result.current_time_step は null を返す。
        ラベルの表示状態は get_state の result.labels で確認できる。
        完了条件(同期)：対応する成功応答から、描画側で確認した両方の表示状態を返す。
        R/W(副作用)：W
        """
        result = await request_preference("SetLabel", {"ShowFps": show_fps, "ShowTimeStep": show_time_step})
        return SetLabelResult.model_validate(result)

    @mcp.tool(annotations=write_annotations)
    async def set_font_color(color: RGBColor) -> SetColorResult:
        """
        処理内容：凡例バーと FPS・タイムステップラベルの文字色を設定する。
        LLM向け説明：color は [R, G, B] の順で、各成分は 0～255 の整数。
        凡例のキャプションと範囲の数値、および左下の FPS と Time step の文字に同じ色が適用される。
        凡例バーのグラデーションと右下の XYZ 軸にはそれぞれ固有の配色が使われる。
        適用済みの RGB は get_state の result.font_color で確認できる。
        完了条件(同期)：対応する成功応答から、対象すべてで確認した文字色を返す。
        R/W(副作用)：W
        """
        result = await request_preference("SetFontColor", {"Color": color})
        return SetColorResult.model_validate(result)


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
