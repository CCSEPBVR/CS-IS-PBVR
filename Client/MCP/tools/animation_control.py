"""AnimationControlのMCPツール定義。"""
from typing import Annotated

from mcp.server.fastmcp import FastMCP
from mcp.types import ToolAnnotations
from pydantic import BaseModel, Field, StrictBool, StrictStr

from transport import FileTransport


Interpolation = Annotated[int, Field(strict=True, ge=1, le=1000)]
FrameCount = Annotated[int, Field(strict=True, ge=0)]
FilePath = Annotated[str, Field(strict=True, min_length=1, description="PBVR 側の .anim ファイルのパス")]


class ImageCaptureResult(BaseModel):
    image_capture: StrictBool
    image_file_name: StrictStr


class InterpolationResult(BaseModel):
    interpolation: Interpolation


class KeyFrameCountResult(BaseModel):
    total_key_frames: FrameCount


class PlaybackResult(KeyFrameCountResult):
    playing: StrictBool


class SaveKeyFramesResult(BaseModel):
    file_path: FilePath


class LoadKeyFramesResult(KeyFrameCountResult):
    total_animation_frames: FrameCount


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """Animation Control の書き込みツールを共有サーバーとファイル通信経路に登録する。"""

    async def request(command: str, arguments: dict | None = None) -> dict:
        """要求 ID が一致する PBVR の応答から結果を返す。失敗時はツールエラーを返す。"""
        response = await transport.request(command, arguments=arguments)
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return response["result"]

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=False, idempotentHint=True))
    async def set_animation_image_capture(
        image_capture: Annotated[bool, Field(strict=True, description="Image Capture の ON/OFF")],
        image_file_name: Annotated[str, Field(strict=True, description="画像ファイルのベース名。ディレクトリは指定しない")],
    ) -> ImageCaptureResult:
        """
        処理内容：Image Capture の ON/OFF と画像ファイルのベース名を設定する。
        LLM向け説明：Capture が ON の状態で play_animation を開始すると、補間フレームを含む
        各フレームの変換を適用した直後に、その変換後の表示を1枚ずつ連番の BMP として保存する。
        保存先は PBVR の実行ファイルと同じディレクトリ。get_animation_key_frame を呼んだ時点では画像を保存しない。
        完了条件(同期)：今回の要求に対する PBVR の成功応答で適用後の両方の値を返す。
        R/W(副作用)：W
        """
        result = await request("SetAnimationImageCapture", {
            "image_capture": image_capture,
            "image_file_name": image_file_name,
        })
        return ImageCaptureResult.model_validate(result)

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=False, idempotentHint=True))
    async def set_animation_interpolation(interpolation: Interpolation) -> InterpolationResult:
        """
        処理内容：Interpolation を 1～1000 の整数で設定する。
        LLM向け説明：キーフレーム間の補間フレーム数を設定する。値を大きくすると変化が滑らかになる。
        完了条件(同期)：今回の要求に対する PBVR の成功応答で適用後の値を返す。
        R/W(副作用)：W
        """
        result = await request("SetAnimationInterpolation", {"interpolation": interpolation})
        return InterpolationResult.model_validate(result)

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=False, idempotentHint=False))
    async def get_animation_key_frame() -> KeyFrameCountResult:
        """
        処理内容：現在のビューの Translation、Scale、Rotation を含む Xform をキーフレーム一覧の末尾に登録する。
        LLM向け説明：登録した回転は再生時に Quaternion の球面線形補間に使われる。登録時点では画像を保存しない。
        完了条件(同期)：今回の要求に対する PBVR の成功応答で、登録によって 1 増えた Total Key Frames を返す。
        R/W(副作用)：W
        """
        return KeyFrameCountResult.model_validate(await request("GetAnimationKeyFrame"))

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=True, idempotentHint=False))
    async def delete_animation_key_frame() -> KeyFrameCountResult:
        """
        処理内容：キーフレーム一覧の末尾の 1 件を削除する。
        LLM向け説明：登録済みキーフレームが 0 件の場合はエラーになる。
        完了条件(同期)：今回の要求に対する PBVR の成功応答で、削除によって 1 減った Total Key Frames を返す。
        R/W(副作用)：W
        """
        return KeyFrameCountResult.model_validate(await request("DeleteAnimationKeyFrame"))

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=True, idempotentHint=True))
    async def delete_animation_all_key_frames() -> KeyFrameCountResult:
        """
        処理内容：キーフレーム一覧を空にする。
        LLM向け説明：すでに空の一覧に対しても成功する。
        完了条件(同期)：今回の要求に対する PBVR の成功応答で、Total Key Frames が 0 であることを返す。
        R/W(副作用)：W
        """
        return KeyFrameCountResult.model_validate(await request("DeleteAnimationAllKeyFrames"))

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=True, idempotentHint=False))
    async def play_animation() -> PlaybackResult:
        """
        処理内容：停止中は再生を開始し、再生中は停止する。どちらの場合もキーフレーム一覧を保持する。
        LLM向け説明：再生には 2 件以上のキーフレームが必要。各キーフレーム間を補間し、画面を逐次更新する。
        Image Capture が ON なら各フレームの変換後の画面を PBVR の実行ファイルと同じディレクトリに保存する。
        再生には開始時点のキーフレーム一覧と設定を使用する。
        完了条件(同期)：今回の要求に対する PBVR の成功応答で再生状態と Total Key Frames を返す。
        開始要求は切り替え時点で完了し、再生の終了を待たない。
        R/W(副作用)：W
        """
        return PlaybackResult.model_validate(await request("PlayAnimation"))

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=True, idempotentHint=True))
    async def save_animation_key_frames(file_path: FilePath) -> SaveKeyFramesResult:
        """
        処理内容：指定先にメモリ上の全キーフレームを既存の .anim 形式で保存する。
        LLM向け説明：保存先をファイル名まで指定する。末尾に .anim がなければ補う。同名ファイルは上書きする。
        完了条件(同期)：今回の書き込みの完了と出力を確認した PBVR の成功応答で、保存先の絶対パスを返す。
        R/W(副作用)：W
        """
        return SaveKeyFramesResult.model_validate(await request("SaveAnimationKeyFrames", {"file_path": file_path}))

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=True, idempotentHint=True))
    async def load_animation_key_frames(file_path: FilePath) -> LoadKeyFramesResult:
        """
        処理内容：指定の .anim ファイルを全件読み込み、ファイル内の順序でキーフレーム一覧を置き換える。
        LLM向け説明：読み込みに失敗した場合は元の一覧を保持する。読み込み前後の一覧が同じ場合も成功する。
        完了条件(同期)：今回の置き換えと画面表示の更新を完了した PBVR の成功応答で、
        Total Key Frames と Total Animation Frames を返す。
        R/W(副作用)：W
        """
        return LoadKeyFramesResult.model_validate(await request("LoadAnimationKeyFrames", {"file_path": file_path}))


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
