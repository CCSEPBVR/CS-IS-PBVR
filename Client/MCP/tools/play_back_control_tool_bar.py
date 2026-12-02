"""PlayBackControlToolBarのMCPツール定義。"""

import json
from typing import Annotated, Literal

from mcp.server.fastmcp import FastMCP
from mcp.types import CallToolResult, TextContent
from typing_extensions import NotRequired, TypedDict

from transport import FileTransport


PlayBackControlToolBarButton = Literal["first", "previous", "reverse", "play", "next", "last", "keepLast", "jump", "loop"]


class OperatePlayBackControlToolBarResult(TypedDict):
    button: PlayBackControlToolBarButton
    time_step: NotRequired[int]
    checked: NotRequired[bool]


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """mcp にタイムステップ操作を登録し、transport で GUI に要求を送る。"""

    @mcp.tool()
    async def operate_play_back_control_tool_bar(
        button: PlayBackControlToolBarButton,
    ) -> Annotated[CallToolResult, OperatePlayBackControlToolBarResult]:
        """
        処理内容：再生コントロールツールバーで指定された GUI ボタンを押す。
        LLM向け説明：
          first / last は Min 欄で選べる最小値 / Max 欄で選べる最大値を表示する。
          previous / next は Next Time Step を基準に 1 ステップ戻る / 進む。
          初回表示前の previous / next は Next Time Step に設定されたステップを表示する。
          jump は Next Time Step に設定されたステップを表示する。initialize 後の初回表示にも使える。
          reverse / play は Step Interval の時間間隔で 1 ステップずつ逆再生 / 再生する。
          keepLast は利用可能な最大ステップに Max 欄を更新し、そのステップを表示する。
          IS モードでは、シミュレーションの進行とともに更新される最新ステップに追従する。
          loop は折り返し設定を切り替える。ON のとき、再生は上端から下端、逆再生は下端から上端に戻る。
          reverse、play、keepLast、loop は押すたびに ON / OFF を切り替える。
          通常の GUI 操作で reverse、play、keepLast を ON にした後に操作できるのは、ON のボタン自身と loop。
          keepLast が ON の間も loop は切り替えられる。別のモードを開始したり単発操作を行ったりするには、
          先に ON のボタンをもう一度押して OFF にする。GUI で無効なボタンは操作できない。
          play / reverse の応答に含まれる checked は、切り替え後のボタンの状態を示す。
          停止後も、すでに要求済みのデータが適用されて current_time_step が変わる場合がある。
          再生方向を確認するときは、一方向ずつ実行し、get_state の result.current_time_step を間隔を空けて複数回確認する。
          loop を ON にして折り返しを確認するときは、正再生では last、逆再生では first で端に移動してから再生を開始する。
        完了条件(同期)：モード切り替えは適用後の checked を返す。単発操作は要求したデータの適用後に time_step を返す。
        R/W(副作用)：W
        """
        response = await transport.request("OperatePlayBackControlToolBar", arguments={"Button": button})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")

        payload = response["result"]
        if payload.get("Button") != button:
            raise RuntimeError("Invalid PBVR time step control response")

        result: OperatePlayBackControlToolBarResult = {"button": button}
        if button in ("reverse", "play", "keepLast", "loop"):
            checked = payload.get("Checked")
            if not isinstance(checked, bool):
                raise RuntimeError("Invalid PBVR time step control response")
            result["checked"] = checked
        else:
            time_step = payload.get("TimeStep")
            if not isinstance(time_step, int) or isinstance(time_step, bool):
                raise RuntimeError("Invalid PBVR time step control response")
            result["time_step"] = time_step

        return CallToolResult(
            content=[TextContent(type="text", text=json.dumps(result))],
            structuredContent=dict(result),
        )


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
