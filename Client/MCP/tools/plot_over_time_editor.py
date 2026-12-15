"""PlotOverTimeEditorのMCPツール定義。"""

from typing import Annotated

from mcp.server.fastmcp import FastMCP
from mcp.types import ToolAnnotations
from pydantic import BaseModel, Field, StrictBool

from transport import FileTransport


TimeStepCount = Annotated[int, Field(strict=True, ge=0, le=2147483647)]
Coordinate = Annotated[float, Field(strict=True, ge=-1000000, le=1000000, allow_inf_nan=False)]


class PlotOverTimeSample(BaseModel):
    time_step: int
    values: list[float | None] = Field(description="q1、q2、… の順の全物理量。無効値は null")


class PlotOverTimeResult(BaseModel):
    requested_count: int
    returned_count: int
    samples: list[PlotOverTimeSample]


class PlotOverTimePointResult(BaseModel):
    enabled: StrictBool
    coords: tuple[Coordinate, Coordinate, Coordinate]


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """Plot Over Time の取得・設定ツールを共有サーバーとファイル通信経路に登録する。"""

    async def request(command: str, arguments: dict) -> dict:
        """要求 ID が一致する PBVR の結果を返し、失敗時はツールエラーを返す。"""
        response = await transport.request(command, arguments=arguments)
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return response["result"]

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=True))
    async def get_plot_over_time_result(time_step_count: TimeStepCount) -> PlotOverTimeResult:
        """
        処理内容：グラフの元データから蓄積済みの最新 time_step_count 件を、実ステップ番号の昇順で返す。
        件数は蓄積済みのステップの数。たとえば 10、20、30 のうち最新 2 件は 20、30。欠番は補完しない。
        各ステップには実際のステップ番号と、表示中の物理量にかかわらず全物理量を q1、q2、… の順で含める。
        要求件数と返却件数を示し、蓄積が足りない場合は取得できる分を、0 件の場合は空配列を即時に返す。
        LLM向け説明：Plot Over Time は観測点での物理量の時間変化をグラフで可視化する機能。
        ON にすると可視化ウィンドウに黄色の観測点マーカーが表示される。
        CS では set_plot_over_time_point で ON と観測点を Apply した後、別操作でタイムステップを更新すると、
        その点の全タイムステップの物理量が計算されてグラフに表示される。
        IS では Apply でシミュレーションが読み込む観測点情報が更新され、ON/OFF にかかわらず、
        シミュレーションの出力が各タイムステップで順次グラフに追加される。可視化側のステップ更新は不要。
        IS で指定件数をそろえたい場合は呼び出し側がシミュレーションの進行と蓄積を待って取得する。
        完了条件(同期)：今回の要求に対する PBVR の成功応答を受け取り、その結果を返す。
        R/W(副作用)：R。蓄積を待たず、再計算やタイムステップ更新を行わない。
        """
        result = await request("GetPlotOverTimeResult", {"TimeStepCount": time_step_count})
        return PlotOverTimeResult.model_validate(result)

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=False))
    async def set_plot_over_time_point(
        enabled: StrictBool, x: Coordinate, y: Coordinate, z: Coordinate
    ) -> PlotOverTimePointResult:
        """
        処理内容：Plot Over Time の ON/OFF と Coords 座標系の観測点 (x, y, z) を GUI と同じ処理で Apply する。
        LLM向け説明：Plot Over Time は観測点での物理量の時間変化をグラフで可視化する機能。
        Plot Over Line と異なり、enabled=false でも x、y、z は必須。観測点を維持して OFF にするには、
        get_state の result.plot_over_time.coords の 3 要素を順に x、y、z に指定する。
        ON にすると可視化ウィンドウに黄色の観測点マーカーが表示される。
        CS では ON と観測点を Apply した後、別操作でタイムステップを更新すると、
        その点の全タイムステップの物理量が計算されてグラフに表示される。
        IS では Apply でシミュレーションが読み込む観測点情報が更新され、ON/OFF にかかわらず、
        シミュレーションの出力が各タイムステップで順次グラフに追加される。可視化側のステップ更新は不要。
        IS で指定件数をそろえたい場合は呼び出し側がシミュレーションの進行と蓄積を待つ。
        get_plot_over_time_result はその時点での蓄積分を即時に返す。
        完了条件(同期)：今回の Apply の成功を確認し、適用済みの ON/OFF と Coords を返す。
        R/W(副作用)：W。設定を Apply する。タイムステップは更新しない。
        """
        result = await request("SetPlotOverTimePoint", {"Enable": enabled, "Coords": [x, y, z]})
        return PlotOverTimePointResult.model_validate(result)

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
