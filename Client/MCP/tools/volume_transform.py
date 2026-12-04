"""VolumeTransformのMCPツール定義。"""
from typing import Annotated

from mcp.server.fastmcp import FastMCP
from mcp.types import ToolAnnotations
from pydantic import BaseModel, ConfigDict, Field

from transport import FileTransport


TranslationDistance = Annotated[
    float, Field(strict=True, allow_inf_nan=False, ge=-50000, le=50000, multiple_of=0.01)
]
UniformScale = Annotated[
    float, Field(strict=True, allow_inf_nan=False, ge=0.01, le=99.99, multiple_of=0.01)
]
RotationAngle = Annotated[
    float, Field(strict=True, allow_inf_nan=False, ge=-360, le=360, multiple_of=0.01)
]


class TranslationAxes(BaseModel):
    model_config = ConfigDict(extra="forbid")

    XAxis: TranslationDistance = Field(description="X軸方向の移動量")
    YAxis: TranslationDistance = Field(description="Y軸方向の移動量")
    ZAxis: TranslationDistance = Field(description="Z軸方向の移動量")


class RotationAxes(BaseModel):
    model_config = ConfigDict(extra="forbid")

    XAxis: RotationAngle = Field(description="X軸周り（Y-Z平面）の回転角度（度）")
    YAxis: RotationAngle = Field(description="Y軸周り（X-Z平面）の回転角度（度）")
    ZAxis: RotationAngle = Field(description="Z軸周り（X-Y平面）の回転角度（度）")


class VolumeTransformSettings(BaseModel):
    Translation: TranslationAxes
    Scale: UniformScale
    Rotation: RotationAxes


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """Volume Transform の設定ツールを共有のサーバーと通信経路に登録する。"""
    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=False, idempotentHint=True))
    async def set_volume_transform(
        Translation: Annotated[TranslationAxes, Field(description="各座標軸方向の平行移動量")],
        Scale: Annotated[UniformScale, Field(description="全軸に適用する共通の拡大・縮小倍率")],
        Rotation: Annotated[RotationAxes, Field(description="各座標軸周りの回転角度（度）")],
    ) -> VolumeTransformSettings:
        """
        処理内容：GUI の Volume Transform の Apply と同じ処理で変換を設定し、再描画を要求する。
        完了条件(同期)：PBVR から成功応答を受け取り、適用後に GUI から読み戻した設定一式を返す。
        R/W(副作用)：W

        LLM向け説明：可視化空間におけるボリュームデータの位置、大きさ、向きを調整する。
        変換は表示に適用し、元のシミュレーションデータや物理量は保持する。
        GUI の Apply と同様に、それまでのシーン操作による変換をリセットして指定値を適用する。
        画角をリセットして初期表示に戻すには、Translation と Rotation の XAxis、YAxis、ZAxis を
        すべて 0、Scale を 1.0 に指定して set_volume_transform を呼び出す。

        - Translation：XAxis、YAxis、ZAxis はそれぞれ対応する座標軸方向の移動量。
          正の値は正方向、負の値は負方向、0 は移動なし。注目する領域を画面中央に寄せるときに使う。
        - Scale：X、Y、Z の全軸に同じ倍率を適用し、形状の比率を保つ。
          1.0 は元の大きさ、1.0 より大きい値は拡大、0 より大きく 1.0 未満の値は縮小。
          詳細を観察するために拡大したり、全体を画面内に収めるために縮小したりする。
        - Rotation：XAxis、YAxis、ZAxis は各軸周りの角度を度で指定し、0 はその軸の回転なし。
          正の角度は右手系の正方向。固定座標軸で X、Y、Z の順に回転する（合成行列は Rz × Ry × Rx）。
          異なる方向から内部構造を観察したり、他の構造物に隠れた領域を確認したりするときに使う。

        すべての項目を必ず指定し、各値は小数第2位までとする。位置、大きさ、向きを組み合わせ、
        注目する領域や物理現象が観察しやすい表示状態を設定する。
        """
        settings = VolumeTransformSettings(Translation=Translation, Scale=Scale, Rotation=Rotation)
        response = await transport.request("SetVolumeTransform", arguments=settings.model_dump())
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return VolumeTransformSettings.model_validate(response["result"])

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
