"""TransferFunctionEditorのMCPツール定義。"""
from typing import Annotated

from mcp.server.fastmcp import FastMCP
from mcp.types import ToolAnnotations
from pydantic import BaseModel, Field

from transport import FileTransport


# MCP ツールが成功時にデータを返す前に値を検証するためのクラス
class ListColorMapPresetsResult(BaseModel):
    presets: list[str] = Field(min_length=1, description="カラーマップのプリセット名。Color Map Editor の Preset タブの表示順")


class SetColorMapPresetResult(BaseModel):
    applied: bool = Field(strict=True, description="サーバへ送信済みの設定で、指定した伝達関数のカラーマップが指定のプリセットと一致しているか")


class SetOpacityMapExpressionResult(BaseModel):
    applied: bool = Field(strict=True, description="サーバへ送信済みの設定で、指定した伝達関数の不透明度マップが式の評価結果と一致しているか")
    min_opacity: float = Field(strict=True, ge=0, le=1, allow_inf_nan=False, description="サーバへ送信済みの不透明度マップの最小値。0 が透明、1 が不透明")
    max_opacity: float = Field(strict=True, ge=0, le=1, allow_inf_nan=False, description="サーバへ送信済みの不透明度マップの最大値。0 が透明、1 が不透明")


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """mcp に TransferFunctionEditor のツールを登録し、transport で GUI に要求を送る。"""

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=True))
    async def list_color_map_presets() -> ListColorMapPresetsResult:
        """
        処理内容：Color Map Editor の Preset タブで選択できるカラーマップのプリセット名の一覧を返す。
        LLM向け説明：Transfer Function Editor の「Edit Color Map」で選べるプリセットの名前を確認するときに使う。
        名前は Preset タブの表示順に並ぶ。set_color_map_preset の name には、ここで返る名前をそのまま指定する。
        完了条件(同期)：要求に対応する成功応答を受け取り、応答にプリセット名の一覧が含まれていること。PBVR サーバへの接続やデータの登録は不要。
        R/W(副作用)：R
        """
        response = await transport.request("ListColorMapPresets")
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return ListColorMapPresetsResult(presets=response["result"].get("ColorMapPresets"))

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, idempotentHint=True))
    async def set_color_map_preset(
        tf_index: Annotated[int, Field(strict=True, ge=0, le=15, description="0 始まりの伝達関数の番号。0 が GUI の C1")],
        name: Annotated[str, Field(strict=True, min_length=1, description="list_color_map_presets が返すプリセット名")],
    ) -> SetColorMapPresetResult:
        """
        処理内容：指定した伝達関数のカラーマップをプリセットに置き換え、Transfer Function Editor の Apply を実行する。
        LLM向け説明：色の付け方を変えるときに使う。tf_index は 0 始まりで、0 が GUI の C1 に対応する。
        name には list_color_map_presets が返す名前をそのまま指定する。不透明度、変数、値の範囲は変更しない。
        rainbow のように一覧と一致しない名前で指示されたときは、list_color_map_presets で候補を確認して最も近いものを選び、選んだ名前をユーザーに伝える。
        先に connect と initialize を済ませておく。Transfer Function Editor に Apply 前の変更が残っている場合は、それらもまとめて送信される。
        手動では Color Function で C1 などを選び、Edit Color Map の Preset タブでプリセットを選んで Apply、Transfer Function Editor の Apply、jump の順に操作する。
        画面に反映するには、このツールの成功後に operate_play_back_control_tool_bar を button="jump" で呼び出す。
        完了条件(同期)：要求に対応する成功応答を受け取り、サーバへ送信済みの設定で対象のカラーマップが指定のプリセットと一致するかを applied で返す。描画の更新は待たない。
        R/W(副作用)：W
        """
        response = await transport.request("SetColorMapPreset", arguments={"Index": tf_index, "ColorMapPreset": name})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return SetColorMapPresetResult(applied=response["result"].get("Applied"))

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, idempotentHint=True))
    async def set_opacity_map_expression(
        tf_index: Annotated[int, Field(strict=True, ge=0, le=15, description="0 始まりの伝達関数の番号。0 が GUI の O1")],
        expression: Annotated[str, Field(strict=True, min_length=1, max_length=500, pattern=r"^[0-9A-Za-z+\-*/^(). ]+$", description="x の式。半角の英数字、空白、+ - * / ^ ( ) . だけを使う")],
    ) -> SetOpacityMapExpressionResult:
        """
        処理内容：指定した伝達関数の不透明度マップを式の評価結果に置き換え、Transfer Function Editor の Apply を実行する。
        LLM向け説明：どの値を濃く、どの値を薄く見せるかを式で変えるときに使う。tf_index は 0 始まりで、0 が GUI の O1 に対応する。
        式の変数は x だけで、不透明度の値の範囲の下端が 0、上端が 1 になる。x が 0 から 1 までの 256 点で式を評価し、結果を 0（透明）から 1（不透明）の範囲に丸める。
        使えるのは数値、x、+ - * / ^ ( )、関数 sin cos tan sqrt log exp だけで、log は自然対数。pi、e、abs、max、min、比較は使えない。円周率は 3.14159265 と書き、絶対値は sqrt(a^2) で代用する。
        数値は 0.5 のように書き、.5 とは書かない。先頭のマイナスは累乗より先に計算され、-a^2 は (-a)^2 になるので、負にするときは 0-a^2 と書く。
        ひな形：線形は x、逆向きは 1-x、一定は 0.3、中心 0.6・幅 0.1 のガウス型は exp(0-((x-0.6)/0.1)^2)、その高さを半分にするなら 0.5*exp(0-((x-0.6)/0.1)^2)。
        sqrt(x-0.5) のように、x の一部で値を計算できない式はエラーになる。色、変数、値の範囲は変更しない。
        応答の min_opacity と max_opacity で結果を確かめる。両方が同じなら全体が一定で、max_opacity が 0 ならこの伝達関数では何も表示されない。意図と違う場合は式を直して呼び直す。
        先に connect と initialize を済ませておく。Transfer Function Editor に Apply 前の変更が残っている場合は、それらもまとめて送信される。
        手動では Opacity Function で O1 などを選び、Edit Opacity Map の Expression タブに式を入力して Apply、Transfer Function Editor の Apply、jump の順に操作する。
        画面に反映するには、このツールの成功後に operate_play_back_control_tool_bar を button="jump" で呼び出す。
        完了条件(同期)：要求に対応する成功応答を受け取り、サーバへ送信済みの設定で対象の不透明度マップが式の評価結果と一致するかを applied で、その最小値と最大値を min_opacity と max_opacity で返す。描画の更新は待たない。
        R/W(副作用)：W
        """
        response = await transport.request("SetOpacityMapExpression", arguments={"Index": tf_index, "Expression": expression})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        result = response["result"]
        return SetOpacityMapExpressionResult(
            applied=result.get("Applied"),
            min_opacity=result.get("MinOpacity"),
            max_opacity=result.get("MaxOpacity"),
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
