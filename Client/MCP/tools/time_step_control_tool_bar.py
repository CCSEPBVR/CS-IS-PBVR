"""TimeStepControlToolBarのMCPツール定義。"""
from typing import Annotated, Literal

from mcp.server.fastmcp import FastMCP
from mcp.types import ToolAnnotations
from pydantic import BaseModel, Field

from transport import FileTransport


TimeStepParameter = Literal["min", "max", "step_interval"]
TimeStepValue = Annotated[int, Field(strict=True, ge=-2147483648, le=2147483647)]


class OperateTimeStepControlToolBarResult(BaseModel):
    changed: bool = Field(strict=True, description="指定した GUI 設定欄の値が変わったかどうか")


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """mcp に設定ツールを登録し、transport で GUI に要求を送る。"""

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False))
    async def operate_time_step_control_tool_bar(
        parameter: TimeStepParameter,
        value: TimeStepValue,
    ) -> OperateTimeStepControlToolBarResult:
        """
        処理内容：Time Step Control Tool Bar の指定した設定欄に整数値を設定する。
        LLM向け説明：
          min は下限タイムステップで、再生コントロールの First が参照する。
          max は上限タイムステップで、再生コントロールの Last が参照する。
          min と max は登録済みオブジェクトのタイムステップ範囲内で指定し、min は max 以下にする。
          タイムステップ範囲を確定できない場合の min・max の指定や、各設定欄の範囲外の指定はエラーになる。
          min・max の変更で Next Time Step が新しい範囲の外に出る場合は、範囲内に調整される。
          step_interval は Play と Reverse のタイムステップ更新周期で、0〜60000 ミリ秒で指定する。
        完了条件(同期)：対応する GUI の成功応答を受け取り、指定欄の値が変わったかどうかを changed で返す。
        R/W(副作用)：W
        """
        response = await transport.request(
            "OperateTimeStepControlToolBar",
            arguments={"Parameter": parameter, "Value": value},
        )
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return OperateTimeStepControlToolBarResult(changed=response["result"].get("Changed"))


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
