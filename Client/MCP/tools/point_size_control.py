"""PointSizeControlのMCPツール定義。"""
from typing import Annotated

from mcp.server.fastmcp import FastMCP
from pydantic import BaseModel, Field

from transport import FileTransport


PointSize = Annotated[
    float,
    Field(strict=True, allow_inf_nan=False, ge=0.01, le=99.99, multiple_of=0.01),
]


class SetPointSizeResult(BaseModel):
    point_size: PointSize = Field(description="ウィジェットから読み戻したポイントサイズ")


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """MCPツールを共有のサーバーと通信経路に登録する。"""
    @mcp.tool()
    async def set_point_size(point_size: PointSize) -> SetPointSizeResult:
        """
        処理内容：ポイントサイズを設定し、登録済みの対象に適用して再描画を要求する。
        LLM向け説明：対象はServer Point Object（CS/IS）、KVSMLのPoint Object、LAS・PTSの点群。
        呼び出し時に登録済みの点群に適用し、後から新規登録する点群には引き継がない。
        完了条件(同期)：対応する成功応答から、ウィジェットで読み戻したポイントサイズを返す。
        R/W(副作用)：W
        """
        response = await transport.request("SetPointSize", arguments={"PointSize": point_size})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return SetPointSizeResult(point_size=response["result"].get("PointSize"))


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
