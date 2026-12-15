"""PlotOverLineEditorのMCPツール定義。"""

from typing import Annotated

from mcp.server.fastmcp import FastMCP
from mcp.types import ToolAnnotations
from pydantic import BaseModel, Field, StrictBool, StrictInt

from transport import FileTransport


Coordinate = Annotated[float, Field(strict=True, allow_inf_nan=False)]
Point = tuple[Coordinate, Coordinate, Coordinate]


class PlotOverLineResult(BaseModel):
    has_result: bool
    time_step: int | None
    x_axis: list[float | None]
    value_on_line: list[float | None]


class LinePoint(BaseModel):
    coords: Point
    translation: Point


class PlotOverLineSettings(BaseModel):
    enabled: StrictBool
    resolution: int
    variable: str | None
    start_point: LinePoint
    end_point: LinePoint


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """Plot Over Line の取得・設定ツールを登録する。"""

    async def request(command: str, arguments: dict) -> dict:
        """要求 ID が一致する成功応答の結果を返し、失敗時はエラーを通知する。"""
        response = await transport.request(command, arguments=arguments)
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return response["result"]

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=True))
    async def get_plot_over_line_result() -> PlotOverLineResult:
        """
        処理内容：Plot Over Line の表示中の1物理量について、横軸 XAxis と縦軸 ValueOnLine の全点を返す。
        LLM向け説明：x_axis は始点から直線に沿って測った距離を表す。X 座標とは異なる。
        value_on_line の同じインデックスに、その位置の物理量の値が入る。
        time_step は表示結果のステップ。OFF 時や設定変更直後は以前の結果が残るため、
        get_state の現在の設定とグラフ生成時の設定が一致するとは限らない。
        CS で新しい結果を得るには、set_plot_over_line_points で ON にして Apply 後、
        operate_play_back_control_tool_bar の jump などでタイムステップを更新してから取得する。
        IS では設定がシミュレーションに反映されるまで数ステップ待ち、反映後のステップを表示して取得する。
        受信した JSON の null は 0 として扱う。マスク外の縦軸値と内部の非有限値は null で返す。
        マスク外の点も配列に残る。統計処理では null を除外し、数値の 0 は含める。
        has_result=false のときは両配列が空で、time_step は現在のステップ（初回表示前は -1）となる。
        完了条件(同期)：要求に対応する成功応答から結果を返す。グラフが空なら has_result=false。
        R/W(副作用)：R。タイムステップ更新や再計算は行わない。
        """
        return PlotOverLineResult.model_validate(await request("GetPlotOverLineResult", {}))

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=False))
    async def set_plot_over_line_points(
        enabled: StrictBool,
        resolution: StrictInt | None = None,
        start_point: Point | None = None,
        end_point: Point | None = None,
    ) -> PlotOverLineSettings:
        """
        処理内容：Plot Over Line の ON/OFF、Resolution、始点・終点を Apply する。
        LLM向け説明：start_point（赤）と end_point（青）は get_state の result.plot_over_line にある
        各点の coords と同じ座標系で、数値配列 [X, Y, Z] を指定する。translation は使わない。
        各座標は -1000000～1000000、小数点以下 5 桁。データ領域外など有効なセルがない点の縦軸値は null になり得る。
        resolution は両端を含むサンプリング点数（2～4096）。点の間隔の目安は線分長 / (resolution - 1)。
        入力範囲や精度に合わせて GUI と同様に補正されるため、応答で適用値を確認する。
        ON 時は全引数が必須。OFF 時は resolution、start_point、end_point を個別に省略でき、
        enabled=false だけを指定すると他の設定を維持する。Target は指定できず、選択中の物理量を維持する。
        事前に get_state の result.plot_over_line.has_unapplied_changes を確認する。true の場合はエラーになるため、
        ユーザーに GUI の編集内容を確認する。null は比較対象がない状態で、false でも操作権限や Server 設定の確認は必要。
        後から接続した場合も、初期化時に全設定を受信するまで変更できない。
        初期座標が GUI の入力範囲外の場合は、Server 側の初期座標を範囲内に修正してから再接続・再初期化する。
        Apply がタイムアウトした場合は自動再送せず、再接続・再初期化してから使用する。
        Apply の成功はグラフの更新完了を含まない。CS では Apply 後に
        operate_play_back_control_tool_bar の jump などでタイムステップを更新する。
        IS ではシミュレーションが読み込む設定を更新する。数ステップ待って反映後のステップを表示する。
        結果は get_plot_over_line_result で取得する。
        完了条件(同期)：変更があれば今回の Apply の成功応答を待ち、差分がなければ送信せずに適用済み設定を返す。
        R/W(副作用)：W。タイムステップ更新やシミュレーションへの反映待ちは行わない。
        """
        if enabled and (resolution is None or start_point is None or end_point is None):
            raise ValueError("Enabling Plot Over Line requires resolution, start_point and end_point.")
        args = {"Enable": enabled, "Resolution": resolution, "StartCoords": start_point, "EndCoords": end_point}
        result = await request("SetPlotOverLinePoints", {k: v for k, v in args.items() if v is not None})
        return PlotOverLineSettings.model_validate(result)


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
