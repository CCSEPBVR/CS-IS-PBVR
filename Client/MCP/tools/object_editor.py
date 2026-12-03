"""ObjectEditorのMCPツール定義。"""
from typing import Annotated

from mcp.server.fastmcp import FastMCP
from mcp.types import ToolAnnotations
from pydantic import BaseModel, Field

from transport import FileTransport


class LoadObjectResult(BaseModel):
    registered: bool = Field(strict=True, description="指定したファイルの時系列が ObjectEditor に登録されているか")


class SetDisplayResult(BaseModel):
    applied: bool = Field(strict=True, description="ObjectEditor の対象行に指定した表示状態が反映されているか")


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """mcp に ObjectEditor のツールを登録し、transport で GUI に要求を送る。"""

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False))
    async def load_object(
        file_path: Annotated[str, Field(strict=True, min_length=1, description="可視化モードに応じたクライアントまたはサーバ上の絶対ファイルパス")],
    ) -> LoadObjectResult:
        """
        処理内容：オブジェクトを ObjectEditor に登録し、既に登録されていればその行を使う。
        登録を確認した後に ObjectEditor の全行の未適用変更をまとめて適用する。
        LLM向け説明：接頭辞_5桁のタイムステップ.拡張子という名前のファイルを指定する。
        Local と LocalClientAndServer ではクライアント上、リモート CS とリモート IS ではサーバ上の
        絶対パスを使う。既に可視化中のセッションにもオブジェクトを追加できる。
        手動では ObjectEditor の browsePushButton でファイルを選び、apply、jump の順に操作する。
        MCP で可視化するには、このツールの成功後に
        operate_play_back_control_tool_bar を button="jump" で呼び出す。
        完了条件(同期)：要求したオブジェクトの登録と全行の適用が完了した後に registered を返す。
        R/W(副作用)：W
        """
        response = await transport.request("LoadObject", arguments={"File": file_path})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return LoadObjectResult(registered=response["result"].get("ObjectRegistered"))

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, idempotentHint=True))
    async def set_display(
        object_uuid: Annotated[str, Field(strict=True, min_length=1, description="get_state の result.objects[].uuid にある ObjectEditor の ID")],
        display: Annotated[bool, Field(strict=True, description="true で表示、false で非表示")],
    ) -> SetDisplayResult:
        """
        処理内容：指定した ObjectEditor の行の表示設定を更新する。
        LLM向け説明：複数のオブジェクトを可視化していて、確認したいオブジェクトが他の
        オブジェクトに隠れている場合は、遮っているオブジェクトに display=false を指定する。
        非表示にしたオブジェクトを再表示するには display=true を指定する。
        表示対象のタイムステップのデータが未読み込みの場合は、設定後に jump で読み込む。
        完了条件(同期)：要求に対応する成功応答を受け取り、対象行の表示設定が指定値と一致するかを返す。
        R/W(副作用)：W
        """
        response = await transport.request("SetDisplay", arguments={"UUID": object_uuid, "IsDisplay": display})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return SetDisplayResult(applied=response["result"].get("Applied"))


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
