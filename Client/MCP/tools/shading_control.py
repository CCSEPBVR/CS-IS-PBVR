"""ShadingControlのMCPツール定義。"""
from typing import Annotated, Literal

from mcp.server.fastmcp import FastMCP
from mcp.types import ToolAnnotations
from pydantic import BaseModel, Field

from transport import FileTransport


ShadingType = Literal["None", "Lambert", "Phong", "Blinn-Phong"]
ShadingCoefficient = Annotated[
    float,
    Field(strict=True, allow_inf_nan=False, ge=0, le=1, multiple_of=0.01),
]
Shininess = Annotated[
    float,
    Field(strict=True, allow_inf_nan=False, ge=0, le=100, multiple_of=0.01),
]


class SetShadingResult(BaseModel):
    shading_type: ShadingType
    ambient: ShadingCoefficient
    diffuse: ShadingCoefficient
    specular: ShadingCoefficient
    shininess: Shininess


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """Shading の設定ツールを共有のサーバーと通信経路に登録する。"""
    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=False, idempotentHint=True))
    async def set_shading(
        shading_type: Annotated[ShadingType | None, Field(description="陰影の描画方式")] = None,
        ambient: Annotated[ShadingCoefficient | None, Field(description="環境光係数")] = None,
        diffuse: Annotated[ShadingCoefficient | None, Field(description="拡散反射係数")] = None,
        specular: Annotated[ShadingCoefficient | None, Field(description="鏡面反射係数")] = None,
        shininess: Annotated[Shininess | None, Field(description="光沢指数")] = None,
    ) -> SetShadingResult:
        """
        処理内容：1項目以上を指定して Shading を設定し、対象の描画に適用して再描画を要求する。
        完了条件(同期)：成功応答から、GUI で読み戻した方式と4つの係数を返す。
        R/W(副作用)：W

        LLM向け説明：Shading は立体感、表面形状、凹凸、境界構造を陰影で強調する。

        Shading Type
        - None：陰影と光沢をなくす。4つの係数は保持され、描画結果には影響しない。
        - Lambert：環境光と拡散反射で陰影を付ける。鏡面反射による光沢がなく、データの色を重視しながら立体構造を確認する場合に向く。
        - Phong：環境光、拡散反射、鏡面反射で陰影を付ける。光の反射方向と視点方向から光沢を求め、曲面や凹凸を強調できる。
        - Blinn-Phong：光源方向と視点方向のハーフベクトルから鏡面反射を求める。同じ Shininess では一般に Phong より光沢の範囲が広い。

        Shading Parameter
        - Ambient：光源の方向に依存しない明るさ。上げると暗部を含む全体が明るくなり、下げると暗部が暗くなって陰影が強まる。上げすぎると明暗差が弱まる。
        - Diffuse：光源に面した部分の明るさ。上げると陰影や立体感、凹凸が強まり、下げると光源方向による明暗差が弱まる。上げすぎると白飛びする場合がある。
        - Specular：鏡面反射の強さ。上げると光沢が強まり、0 では光沢がなくなる。上げすぎるとカラーマップの色を判別しにくくなる。Lambert では描画に影響しない。
        - Shininess：光沢の広がり。上げると狭く鋭くなり、下げると広く柔らかくなる。Lambert または Specular が 0 の場合、描画に影響しない。

        調整方針
        - 変更前に get_state の result.shading で方式と係数を確認する。ユーザーが指定した値を優先し、関係のない項目や現在の方式で無効な項目は省略する。
        - 具体値の指定がない場合は、極端な値を避け、現在値を基準に段階的に調整する。Ambient、Diffuse、Specular は 0〜1、Shininess は 0〜100 の範囲で、小数第2位まで指定できる。
        - 全体や暗部を明るくするには Ambient を上げ、全体を暗くするには下げる。陰影を強めるには Ambient を下げるか Diffuse を上げ、弱めるには逆に調整する。
        - 光沢を弱めてデータの色を見やすくするには Specular を下げる。陰影を保ったまま光沢をなくすには Lambert を選ぶか Specular を 0 にする。
        - Lambert で光沢の調整を求められた場合は、Phong または Blinn-Phong への変更を検討する。柔らかい質感には Specular と Shininess を下げ、強く鋭い光沢には両方を上げる。
        - get_screenshot が利用できる場合は描画結果を確認してから追加調整する。写実的な質感より、データの分布、形状、境界、特徴構造の視認性を優先し、過度な陰影や光沢でカラーマップや伝達関数の表現を損なわないようにする。
        """
        arguments = {
            key: value
            for key, value in {
                "shading_type": shading_type,
                "ambient": ambient,
                "diffuse": diffuse,
                "specular": specular,
                "shininess": shininess,
            }.items()
            if value is not None
        }
        if not arguments:
            raise ValueError("Specify at least one shading setting.")

        response = await transport.request("SetShading", arguments=arguments)
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return SetShadingResult.model_validate(response["result"])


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
