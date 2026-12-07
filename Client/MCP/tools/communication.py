"""CommunicationのMCPツール定義。"""
import json
from typing import Annotated, Literal

from mcp.server.fastmcp import FastMCP
from mcp.types import CallToolResult, TextContent
from pydantic import Field
from typing_extensions import NotRequired, TypedDict

from transport import FileTransport


class ConnectResult(TypedDict):
    """サーバへの接続状態と、接続に失敗した場合の理由。"""

    connected: bool
    reason: NotRequired[str]


class InitializeResult(TypedDict):
    """Object Editor に登録された Server Point Object の確認結果と UUID。"""

    server_point_object_registered: Literal[True]
    point_object_uuid: str


class DisconnectResult(TypedDict):
    """PBVR サーバとの切断が完了したことを示す。"""

    disconnected: Literal[True]


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """mcp に接続・初回導通・切断ツールを登録し、transport で PBVR に要求を送る。"""

    @mcp.tool()
    async def connect(
        ip_address: Annotated[
            str,
            Field(strict=True, min_length=1, description="接続先の IPv4 または IPv6 アドレス"),
        ] | None = None,
    ) -> Annotated[CallToolResult, ConnectResult]:
        """
        処理内容：PBVR サーバに接続する。ip_address を省略すると Communication 画面の設定済みアドレスを使用する。
        LLM向け説明：初回導通の前にサーバに接続する必要がある。IP を指定した場合は設定済みアドレスのホスト部分を今回の接続だけで置き換える。
        完了条件(同期)：要求に対応する応答を受け取り、バイナリ用とテキスト用の WebSocket が両方接続済みかを返す。接続できなかった場合は理由も返す。
        R/W(副作用)：W
        """
        arguments = {} if ip_address is None else {"IpAddress": ip_address}
        response = await transport.request("Connect", arguments=arguments)
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")

        connected = response["result"].get("Connected")
        reason = response["result"].get("Reason")
        result: ConnectResult
        if connected is True:
            result = {"connected": True}
        elif connected is False and isinstance(reason, str) and reason:
            result = {"connected": False, "reason": reason}
        else:
            raise RuntimeError("Invalid PBVR connection response")

        # FastMCP の既定の変換で省略した reason が null になるため、応答を直接組み立てる。
        return CallToolResult(
            content=[TextContent(type="text", text=json.dumps(result, ensure_ascii=False))],
            structuredContent=dict(result),
        )

    @mcp.tool()
    async def initialize(
        volume_data_file_path: Annotated[
            str,
            Field(strict=True, min_length=1, description="サーバ側のボリュームデータファイルパス。省略時は画面の設定を使う"),
        ] | None = None,
        mode: Literal["CS", "IS"] | None = None,
        sampling_type: Literal["Uniform", "Metropolis", "Rejection"] | None = None,
        transfer_function_file_path: Annotated[
            str,
            Field(strict=True, min_length=1, description="サーバ側の伝達関数 JSON ファイルパス"),
        ] | None = None,
        cam_connectivity_file_path: Annotated[
            str,
            Field(strict=True, min_length=1, description="CAM main file に対応するサーバ側の単一の connectivity file"),
        ] | None = None,
        slac_mode_file_pattern: Annotated[
            str,
            Field(strict=True, min_length=1, description="SLAC mesh file に対応するサーバ側の mode file または連番パターン"),
        ] | None = None,
    ) -> InitializeResult:
        """
        処理内容：接続済みの PBVR サーバで初回導通を行う。
        LLM向け説明：先にサーバへ接続する。モード、サンプリング、ボリューム、伝達関数は明示した値を優先し、省略時は Communication 画面の設定を使う。
        mode を省略して画面が Local Viz または未選択なら CS（Remote Viz (Client & Server)）を使用する。sampling_type を省略して画面が未選択なら Uniform を使用する。
        volume_data_file_path を省略して画面も空欄の場合は、パスを指定するか画面で設定するようユーザーに案内する。IS は粒子をシミュレーション出力から取得し、ボリュームパスを登録情報に使う。
        transfer_function_file_path を省略して画面も空欄なら、モードに応じた既定の伝達関数を使う。同じ接続で初回導通済みの場合はエラーを返す。
        ファイル形式拡張対応サーバの CS モードでは、CAM は volume_data_file_path に main.nc または main_*.nc、cam_connectivity_file_path に connectivity.nc を指定する。
        SLAC は volume_data_file_path に mesh.nc、slac_mode_file_pattern に mode.nc または mode_*.nc を指定する。* はファイル名の数字列に一致する。
        補助ファイルが必要というエラーが返った場合は、案内された引数を追加して同じ接続で再実行する。
        完了条件(同期)：要求に対応する成功応答を受け取り、Object Editor に今回の Server Point Object が登録されていることと、その UUID を返す。
        R/W(副作用)：W
        """
        arguments = {
            "VizMode": mode,
            "SamplingType": sampling_type,
            "VolumeDataFilePath": volume_data_file_path,
            "TransferFunctionFilePath": transfer_function_file_path,
            "CamConnectivityFilePath": cam_connectivity_file_path,
            "SlacModeFilePattern": slac_mode_file_pattern,
        }
        response = await transport.request(
            "Initialize", arguments={key: value for key, value in arguments.items() if value is not None}
        )
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")

        result = response["result"]
        point_object_uuid = result.get("UUID")
        if (
            result.get("ServerPointObjectRegistered") is not True
            or not isinstance(point_object_uuid, str)
            or not point_object_uuid
        ):
            raise RuntimeError("Invalid PBVR initialization response")
        return {"server_point_object_registered": True, "point_object_uuid": point_object_uuid}

    @mcp.tool()
    async def disconnect() -> DisconnectResult:
        """
        処理内容：PBVR サーバとの接続を切断する。すでに切断済みの場合も成功する。
        LLM向け説明：CS・ISモード、サンプリングタイプ、ボリュームデータファイルパス、伝達関数ファイルパスを変更する前に使用する。
        完了条件(同期)：要求に対応する成功応答を受け取り、両方の WebSocket が切断済みであることを返す。
        R/W(副作用)：W
        """
        response = await transport.request("Disconnect")
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")

        if response["result"].get("Disconnected") is not True:
            raise RuntimeError("Invalid PBVR disconnection response")
        return {"disconnected": True}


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
