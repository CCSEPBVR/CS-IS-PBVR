"""TransferFunctionEditorのMCPツール定義。"""
from mcp.server.fastmcp import FastMCP
from mcp.types import ToolAnnotations
from pydantic import BaseModel, Field

from transport import FileTransport


# MCP ツールが成功時にデータを返す前に値を検証するためのクラス
class ListColorMapPresetsResult(BaseModel):
    presets: list[str] = Field(min_length=1, description="カラーマップのプリセット名。Color Map Editor の Preset タブの表示順")


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """mcp に TransferFunctionEditor のツールを登録し、transport で GUI に要求を送る。"""

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=True))
    async def list_color_map_presets() -> ListColorMapPresetsResult:
        """
        処理内容：Color Map Editor の Preset タブで選択できるカラーマップのプリセット名の一覧を返す。
        LLM向け説明：Transfer Function Editor の「Edit Color Map」で選べるプリセットの名前を確認するときに使う。
        名前は Preset タブの表示順に並ぶ。カラーマップをプリセットで指定するときは、ここで返る名前をそのまま使う。
        完了条件(同期)：要求に対応する成功応答を受け取り、応答にプリセット名の一覧が含まれていること。PBVR サーバへの接続やデータの登録は不要。
        R/W(副作用)：R
        """
        response = await transport.request("ListColorMapPresets")
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return ListColorMapPresetsResult(presets=response["result"].get("ColorMapPresets"))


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
