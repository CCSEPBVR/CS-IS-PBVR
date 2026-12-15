"""ColorMapSelectorToolBarのMCPツール定義。"""
from typing import Annotated

from mcp.server.fastmcp import FastMCP
from pydantic import BaseModel, Field

from transport import FileTransport


class SetColorMapSelectorToolBarResult(BaseModel):
    selected_label: str = Field(description="コンボボックスから読み戻した表示名")
    selected_index: int = Field(strict=True, ge=0, description="コンボボックスから読み戻した 0 始まりの選択インデックス")


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """ColorMapSelectorToolBar の操作ツールを共有のサーバーと通信経路に登録する。"""
    @mcp.tool()
    async def set_color_map_selector_tool_bar(
        index: Annotated[int, Field(strict=True, ge=0, description="現在のコンボボックスの 0 始まりのインデックス")],
    ) -> SetColorMapSelectorToolBarResult:
        """
        処理内容：ColorMapSelectorToolBar のコンボボックスで指定した項目を選択する。
        LLM向け説明：
          スクリーンに表示する凡例バーのカラーマップと MinMax を選択する。
          C1 を選ぶと C1 のカラーマップと、範囲設定に応じた Server Side MinMax または User Defined MinMax が表示される。
          通常モードの表示名は C に「インデックス + 1」を付けたもの。項目数は伝達関数の項目数による。
          アンサンブルモードは 0 が Average、1 が Variance、2 が Coefficient of Variation。
          インデックスは現在の選択肢の範囲内で指定する。選択肢が空の場合や範囲外の場合はエラーを返す。
        完了条件(同期)：成功応答から、指定したインデックスと一致する選択インデックスおよび表示名を返す。
        R/W(副作用)：W
        """
        response = await transport.request("SetColorMapSelectorToolBar", arguments={"Index": index})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return SetColorMapSelectorToolBarResult.model_validate(response["result"])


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
