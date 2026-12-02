"""ObjectEditorのMCPツール定義。"""
from typing import Annotated

from mcp.server.fastmcp import FastMCP
from mcp.types import ToolAnnotations
from pydantic import BaseModel, Field

from transport import FileTransport


class LoadLocalObjectResult(BaseModel):
    registered: bool = Field(strict=True, description="指定したファイルの時系列が ObjectEditor に登録されているか")


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """mcp に ObjectEditor のツールを登録し、transport で GUI に要求を送る。"""

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False))
    async def load_local_object(
        file_path: Annotated[str, Field(strict=True, min_length=1, description="PBVR クライアント上の絶対ファイルパス")],
    ) -> LoadLocalObjectResult:
        """
        処理内容：ローカルオブジェクトを ObjectEditor に登録し、既に登録されていればその行を使う。
        ObjectEditor の apply を実行して、他の未適用の変更もまとめて反映する。
        LLM向け説明：Local または LocalClientAndServer モードで、接頭辞_5桁のタイムステップ.拡張子
        という名前のローカルオブジェクトファイルを指定する。
        手動では ObjectEditor の browsePushButton でファイルを選び、apply、jump の順に操作する。
        MCP で可視化するには、このツールの成功後に
        operate_play_back_control_tool_bar を button="jump" で呼び出す。
        完了条件(同期)：要求に対応する成功応答を受け取り、apply 後の ObjectEditor の登録状態を返す。
        R/W(副作用)：W
        """
        response = await transport.request("LoadLocalObject", arguments={"File": file_path})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return LoadLocalObjectResult(registered=response["result"].get("LocalObjectRegistered"))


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
