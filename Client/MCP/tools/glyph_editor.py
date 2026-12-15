"""Glyph Editor の MCP ツール定義。"""

from typing import Annotated, Literal

from mcp.server.fastmcp import FastMCP
from mcp.types import ToolAnnotations
from pydantic import AfterValidator, BaseModel, Field, StrictBool, StrictInt, StrictStr
from pydantic.json_schema import SkipJsonSchema

from transport import FileTransport


def validate_scale_factor(value: float) -> float:
    """GUI が丸めずに保持できる小数点以下 2 桁の値かを確認する。"""
    cents = value * 100
    if abs(cents - round(cents)) > 1e-10:
        raise ValueError("invalid_arguments: Scale factor must have at most two decimal places.")
    return value


GlyphType = Literal["Arrow", "Diamond", "Sphere"]
DataMode = Literal["Constant", "Variable Array"]
DistributionMode = Literal["Uniform", "All Points", "Every Nth Point"]
VariableName = Annotated[str, Field(strict=True, pattern=r"^q[1-9][0-9]*$")]
Variables = Annotated[list[VariableName], Field(min_length=1, strict=True)]
ScaleFactor = Annotated[
    float,
    Field(strict=True, ge=0, le=99.99, allow_inf_nan=False, multiple_of=0.01),
    AfterValidator(validate_scale_factor),
]
SamplePoints = Annotated[int, Field(strict=True, ge=1, le=10_000_000)]
Seed = Annotated[int, Field(strict=True, ge=0, le=9_999_999)]
Stride = Annotated[int, Field(strict=True, ge=1, le=99)]
PresetName = Annotated[str, Field(strict=True, min_length=1)]
Channel = Annotated[int, Field(strict=True, ge=0, le=255)]
Rgb = Annotated[list[Channel], Field(min_length=3, max_length=3, strict=True)]


class GlyphSettings(BaseModel):
    type: GlyphType
    scale_factor: ScaleFactor
    direction1: VariableName
    direction2: VariableName
    direction3: VariableName
    size_mode: DataMode
    size_variables: list[StrictStr]
    distribution_mode: DistributionMode
    number_of_sample_points: StrictInt
    seed: StrictInt
    stride: StrictInt
    color_map: PresetName | None
    color_map_rgb: list[Rgb] | None
    color_mode: DataMode
    color_variables: list[StrictStr]
    has_unapplied_changes: StrictBool


class SetGlyphParameterResult(BaseModel):
    changed: StrictBool
    time_step: Annotated[int, Field(strict=True, ge=0)] | None
    glyph: GlyphSettings


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """Glyph Editor の設定ツールを登録する。"""

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=False))
    async def set_glyph_parameter(
        type: GlyphType | SkipJsonSchema[None] = None,
        scale_factor: ScaleFactor | SkipJsonSchema[None] = None,
        direction1: VariableName | SkipJsonSchema[None] = None,
        direction2: VariableName | SkipJsonSchema[None] = None,
        direction3: VariableName | SkipJsonSchema[None] = None,
        size_mode: DataMode | SkipJsonSchema[None] = None,
        size_variables: Variables | SkipJsonSchema[None] = None,
        distribution_mode: DistributionMode | SkipJsonSchema[None] = None,
        number_of_sample_points: SamplePoints | SkipJsonSchema[None] = None,
        seed: Seed | SkipJsonSchema[None] = None,
        stride: Stride | SkipJsonSchema[None] = None,
        color_map: PresetName | SkipJsonSchema[None] = None,
        color_mode: DataMode | SkipJsonSchema[None] = None,
        color_variables: Variables | SkipJsonSchema[None] = None,
    ) -> SetGlyphParameterResult:
        """
        処理内容：Glyph Editor の変更分を Apply し、適用済み設定を返す。CS では表示中のタイムステップのデータも更新する。
        LLM向け説明：type はグリフの形状（Arrow、Diamond、Sphere）。scale_factor はグリフ全体の倍率で、
        大きくするとグリフが大きく表示される。direction1～3 は方向ベクトルの成分に使う互いに異なる物理量。
        物理量は q1、q2、q3 のように指定する。size_mode は Constant（一定のサイズ）または Variable Array
        （size_variables の物理量からサイズを計算）。Size の Number of Variables は配列長で設定する。
        distribution_mode は Uniform（一様分布でサンプル点を選ぶ）、All Points（全点）、Every Nth Point（間引き）。
        Uniform でのみ number_of_sample_points（サンプル点数）と seed（乱数シード）を指定でき、
        Every Nth Point でのみ stride（間引き間隔）を指定できる。全点や多数のサンプル点は生成・描画の負荷を増やすことがある。
        color_map はグリフ表示用のプリセット名。list_color_map_presets() で指定できる名前を取得する。
        color_mode は Constant（一定の色）または Variable Array（color_variables の物理量から色を計算）。
        Color の Number of Variables は配列長で設定する。配列は Variable Array の場合だけ指定できる。
        省略項目は適用済み設定を維持する。明示的な null は指定不可。未 Apply の手動編集がある場合は変更できない。
        CS は Current Time Step を維持して更新する。IS は Apply までを行い、シミュレーションへの反映後に生成される
        データに新設定が使われる。変更なしなら通常は Apply と更新を省略する。CS の前回の Apply に成功し更新だけ
        失敗した場合、全引数を省略するか同じ値を指定すると、遅い応答を待たずに現在ステップの更新だけを再試行できる。
        CS のデータ更新には RequestId 付き更新に対応した Server が必要。
        Apply の応答がタイムアウトした場合は自動再送されない。再接続・再初期化してから使用する。
        完了条件(同期)：変更時は今回の Server Apply 成功応答を照合し、CS では要求した現在ステップのデータ適用を待つ。
        changed は設定変更の有無。time_step は更新したステップで、更新を省略した場合は null。
        R/W(副作用)：W。Glyph 設定を変更する。Glyph の表示・非表示は変更しない。
        """
        args = {
            "Type": type,
            "ScaleFactor": scale_factor,
            "Direction1": direction1,
            "Direction2": direction2,
            "Direction3": direction3,
            "SizeMode": size_mode,
            "SizeVariables": size_variables,
            "DistributionMode": distribution_mode,
            "NumberOfSamplePoints": number_of_sample_points,
            "Seed": seed,
            "Stride": stride,
            "ColorMapPreset": color_map,
            "ColorDataMode": color_mode,
            "ColorDataVariables": color_variables,
        }
        response = await transport.request("SetGlyphParameter", arguments={k: v for k, v in args.items() if v is not None})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        result = response["result"]
        return SetGlyphParameterResult.model_validate(
            {"changed": result["Changed"], "time_step": result["TimeStep"], "glyph": result["glyph"]}
        )
