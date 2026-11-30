"""PBVRのMCPツールをstdioで公開する。"""
import logging
from typing import Annotated

from mcp.server.fastmcp import FastMCP
from pydantic import BaseModel, Field

from transport import FileTransport


logging.basicConfig(level=logging.INFO)  # MCPのstdioを保つためログは標準エラーに出す。
mcp = FastMCP("PBVR")
transport = FileTransport.from_environment()


RepetitionLevel = Annotated[int, Field(strict=True, ge=1, le=1024)]


class SetRepetitionLevelResult(BaseModel):
    """リピートレベルの設定結果。"""

    repetition_level: RepetitionLevel = Field(description="PBVRが実際に適用したリピートレベル")


@mcp.tool()
async def get_state() -> dict:
    """適用済みの状態を取得し、PBVRの応答を返す。

    データ要求や描画待機は行わない。GUIの処理状況によって応答は遅れる。
    """
    return await transport.request("GetState")


@mcp.tool()
async def set_repetition_level(repetition_level: RepetitionLevel) -> SetRepetitionLevelResult:
    """指定したリピートレベルを適用し、再描画を要求して適用後の値を返す。"""
    response = await transport.request("SetRepetitionLevel", arguments={"RepetitionLevel": repetition_level})
    if not response["ok"]:
        error = response["error"]
        raise RuntimeError(f"{error['code']}: {error['message']}")
    return SetRepetitionLevelResult(repetition_level=response["result"].get("RepetitionLevel"))


if __name__ == "__main__":
    mcp.run(transport="stdio")
