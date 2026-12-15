"""RepetitionLevelControlのMCPツール定義。"""
from typing import Annotated

from mcp.server.fastmcp import FastMCP
from pydantic import BaseModel, Field

from transport import FileTransport


# 値の型と制約をまとめた定義
RepetitionLevel = Annotated[int, Field(strict=True, ge=1, le=1024)]

# MCP ツールが成功時にデータを返す前に値を検証するためのクラス
class SetRepetitionLevelResult(BaseModel):
    repetition_level: RepetitionLevel = Field(description="適用後のリピートレベル")


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """MCPツールを登録する。mcp は公開先、transport は共有のファイル通信経路。"""

    @mcp.tool()
    async def set_repetition_level(repetition_level: RepetitionLevel) -> SetRepetitionLevelResult:
        """
        処理内容：リピートレベルを適用し、再描画を要求する。
        LLM向け説明：可視化画像のノイズを低減するためのパラメータ。値が大きいほど画質が滑らかになる。
        完了条件(同期)：要求に対応する成功応答を受け取り、応答に適用後のリピートレベルが含まれていること。描画完了は待たず、適用後の値を返す。
        R/W(副作用)：W
        """
        response = await transport.request("SetRepetitionLevel", arguments={"RepetitionLevel": repetition_level})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return SetRepetitionLevelResult(repetition_level=response["result"].get("RepetitionLevel"))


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
