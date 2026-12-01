"""PBVRのMCPツールをstdioで公開する。"""
from base64 import b64decode
import logging
from typing import Annotated

from mcp.server.fastmcp import FastMCP
from mcp.types import ImageContent, ToolAnnotations
from pydantic import BaseModel, Field

from transport import FileTransport


logging.basicConfig(level=logging.INFO)  # MCPのstdioを保つためログは標準エラーに出す。
mcp = FastMCP("PBVR")
transport = FileTransport.from_environment()

# 値の型と制約をまとめた定義
RepetitionLevel = Annotated[int, Field(strict=True, ge=1, le=1024)]

# MCP ツールが成功時にデータを返す前に値を検証するためのクラス
class SetRepetitionLevelResult(BaseModel):
    repetition_level: RepetitionLevel = Field(description="適用後のリピートレベル")

@mcp.tool()
async def get_state() -> dict:
    """
    処理内容：クライアントのすべてのパラメータの取得を目指す。現時点では、取得に対応している項目をまとめて返す。
    LLM向け説明：現在の取得対象はカメラ、ビューポートの寸法、リピートレベル、適用済みタイムステップ、登録済みオブジェクトの情報など。
    完了条件(同期)：要求に対応する成功応答を受け取り、応答に現時点で取得対象としている情報が含まれていること。
    R/W(副作用)：R
    """

    # NOTE: 今後の取得候補はカラーマップ、不透明度マップ、フレーム数、
    # ボリュームデータのパス、伝達関数ファイルのパス。
    return await transport.request("GetState")

@mcp.tool(annotations=ToolAnnotations(readOnlyHint=True), structured_output=False)
async def get_screenshot() -> ImageContent:
    """
    処理内容：クライアントの可視化領域を撮影し画像を返す。
    LLM向け説明：現在の描画結果を目視で確認するときに使う。画像は応答サイズに応じて縮小される場合がある。
    完了条件(同期)：要求に対応する成功応答を受け取り、画像データを確認してMCPクライアントに返す。
    R/W(副作用)：R
    """
    response = await transport.request("GetScreenshot")
    if not response["ok"]:
        error = response["error"]
        raise RuntimeError(f"{error['code']}: {error['message']}")

    data = response["result"].get("ImageData")
    if not isinstance(data, str):
        raise RuntimeError("Screenshot response is missing image data")
    try:
        png = b64decode(data, validate=True)
    except ValueError as error:
        raise RuntimeError("Screenshot response contains invalid Base64 image data") from error
    if not png.startswith(b"\x89PNG\r\n\x1a\n"):
        raise RuntimeError("Screenshot response does not contain a PNG image")
    return ImageContent(type="image", data=data, mimeType="image/png")

@mcp.tool()
async def set_repetition_level(repetition_level: RepetitionLevel) -> SetRepetitionLevelResult:
    """
    処理内容：リピートレベルを適用し、再描画を要求する。
    LLM向け説明：可視化画像のノイズを低減するためのパラメータ。値が大きいほど画質が滑らかになる。
    完了条件(同期)：要求に対応する成功応答を受け取り、応答に適用後のリピートレベルが含まれていること。
    描画完了は待たず、適用後の値を返す。
    R/W(副作用)：W
    """
    response = await transport.request("SetRepetitionLevel", arguments={"RepetitionLevel": repetition_level})
    if not response["ok"]:
        error = response["error"]
        raise RuntimeError(f"{error['code']}: {error['message']}")
    return SetRepetitionLevelResult(repetition_level=response["result"].get("RepetitionLevel"))

# MCPツールの記入例。
# 公開名、説明、型・制約、ファイル通信のコマンド名とキーを実際の仕様に置き換える。
#
# 値の型と制約をまとめた定義
# ExampleValue = Annotated[int, Field(strict=True, ge=1, le=100, description="設定値")]
#
# MCP ツールが成功時にデータを返す前に値を検証するためのクラス
# class SetExampleValueResult(BaseModel):
#     example_value: ExampleValue = Field(description="適用後の値") # メンバ変数
#
# @mcp.tool()
# async def set_example_value(example_value: ExampleValue) -> SetExampleValueResult:
#     """
#     処理内容：
#     LLM向け説明：
#     完了条件(同期)：
#     R/W(副作用)：
#     """
#
#     SetExampleValue:コマンド名、command.txtに記述されるもの
#     arguments:引数の辞書
#     ExampleValue:辞書のキー
#     example_value:辞書の値
#     response = await transport.request("SetExampleValue", arguments={"ExampleValue": example_value})
#
#     if not response["ok"]:
#         error = response["error"]
#         raise RuntimeError(f"{error['code']}: {error['message']}")
#
#     return SetExampleValueResult(example_value=response["result"].get("ExampleValue"))


if __name__ == "__main__":
    mcp.run(transport="stdio")
