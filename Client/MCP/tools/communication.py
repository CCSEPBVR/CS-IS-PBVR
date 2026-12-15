"""CommunicationのMCPツール定義。"""
import json
from typing import Annotated, Literal

from mcp.server.fastmcp import FastMCP
from mcp.types import CallToolResult, TextContent, ToolAnnotations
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


UserId = Annotated[int, Field(strict=True, ge=0, le=2147483647, description="Communication の User ID")]


class TransferOperatorResult(TypedDict):
    """移譲後の操作権限者の User ID。"""

    operator_id: UserId


class ChatResult(TypedDict):
    """Chat Log に追加されたチャットの送信者 ID と本文。"""

    user_id: UserId
    message: str


class ChatLogResult(TypedDict):
    """Chat Log に表示されたチャットと入退室通知。"""

    chat_log: list[str]


class View(TypedDict):
    """Translation と Scale の各3成分、および行順の3×3 Rotation 行列。"""

    translation: list[float]
    scale: list[float]
    rotation: list[list[float]]


class ShareViewEntry(TypedDict):
    """Share List の1行に保存された User ID と View。"""

    user_id: UserId
    view: View


class ShareListResult(TypedDict):
    """表示順に並べた Share List の全行。"""

    share_list: list[ShareViewEntry]


def share_view_entry(result: dict) -> ShareViewEntry:
    """ファイル応答の共有行を MCP の公開形式へ変換する。"""
    view = result["View"]
    return {
        "user_id": result["UserID"],
        "view": {"translation": view["Translation"], "scale": view["Scale"], "rotation": view["Rotation"]},
    }


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """mcp に Communication のツールを登録し、transport で PBVR に要求を送る。"""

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
        事前に get_state の result.connection で connected、host、port を確認し、目的のサーバに接続済みなら再接続は不要。
        完了条件(同期)：両方の WebSocket の接続と User ID の割り当てを確認する。接続できなかった場合は理由も返す。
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
        LLM向け説明：先にサーバへ接続する。モード、サンプリング、ボリュームは明示した値を優先し、省略時は Communication 画面の設定を使う。
        get_state の result.connection で initialized が true なら initialization で初期化時の指定を確認する。null の場合は指定内容が不明。
        タイムアウト後も initialization_pending が true の間は初期化要求が残っているため、重複して実行しない。
        mode を省略して画面が Local Viz または未選択なら CS（Remote Viz (Client & Server)）を使用する。sampling_type を省略して画面が未選択なら Uniform を使用する。
        volume_data_file_path を省略して画面も空欄の場合は、パスを指定するか画面で設定するようユーザーに案内する。IS は粒子をシミュレーション出力から取得し、ボリュームパスを登録情報に使う。
        transfer_function_file_path は、ユーザーが伝達関数ファイルを指定した場合、または指定されたデータセットの定義に伝達関数ファイルが含まれる場合に指定する。
        それ以外は引数を省略し、Communication 画面の Transfer Function File Path を空欄にして、モードに応じた既定の伝達関数を使う。
        引数の省略時は画面の値が使われるため、前回のパスが残っている場合は初期化前に欄を空にする。
        同じ接続で初回導通済みの場合はエラーを返す。
        ファイル形式拡張対応サーバの CS モードでは、CAM は volume_data_file_path に main.nc または main_*.nc、cam_connectivity_file_path に connectivity.nc を指定する。
        SLAC は volume_data_file_path に mesh.nc、slac_mode_file_pattern に mode.nc または mode_*.nc を指定する。* はファイル名の数字列に一致する。
        補助ファイルが必要というエラーが返った場合は、案内された引数を追加して同じ接続で再実行する。
        CS では初期化成功後に operate_play_back_control_tool_bar の jump で初回の粒子生成・表示を行う。
        初回表示前は get_state の result.current_time_step が null で、オブジェクトの座標範囲も null の場合がある。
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

    async def request_result(command: str, arguments: dict | None = None) -> dict:
        """PBVR に要求を送り、対応する成功結果を返す。失敗時はコードと理由をツールエラーにする。"""
        response = await transport.request(command, arguments=arguments)
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return response["result"]

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=False))
    async def transfer_operator(user_id: UserId) -> TransferOperatorResult:
        """
        処理内容：ログイン中の別の利用者に操作権限を移譲する。
        LLM向け説明：操作権限がない利用者はこのツールを実行できない。移譲先は get_state の result.logged_in_user_ids から選ぶ。
        操作権限がなくても共有された可視化結果の閲覧、自分の画面の調整、チャット、視点共有は可能。
        タイムステップの操作、オブジェクトの編集、可視化パラメータの変更には操作権限が必要。
        完了条件(同期)：今回の要求に対応する成功応答を受け、クライアントで更新された操作権限者の ID を返す。
        R/W(副作用)：W
        """
        result = await request_result("TransferOperator", {"UserID": user_id})
        return {"operator_id": result["NewOperatorID"]}

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=False))
    async def send_chat(
        message: Annotated[str, Field(strict=True, min_length=1, description="送信するチャット本文")],
    ) -> ChatResult:
        """
        処理内容：入力された本文をチャットとして送信する。
        LLM向け説明：送信したチャットは自分の Chat Log に表示される。操作権限の有無にかかわらず、ログイン中に送信できる。
        完了条件(同期)：今回の送信に対応する成功応答を受け、自分の Chat Log に追加されたチャットの送信者 ID と本文を返す。
        R/W(副作用)：W
        """
        if not message.strip():
            raise ValueError("Specify a nonempty chat message.")
        result = await request_result("SendChat", {"Text": message})
        return {"user_id": result["UserID"], "message": result["Text"]}

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=True))
    async def get_chat_log() -> ChatLogResult:
        """
        処理内容：自分の Chat Log に表示されているチャットと入退室メッセージを表示順に取得する。
        LLM向け説明：チャットが送信されたか確認するときにこのツールを呼び出す。
        完了条件(同期)：今回の取得要求に対する Chat Log の内容を返す。
        R/W(副作用)：R
        """
        result = await request_result("GetChatLog")
        return {"chat_log": result["ChatLog"]}

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=False))
    async def add_share_view() -> ShareViewEntry:
        """
        処理内容：呼び出した時点の自分の View を Share List に共有する。
        LLM向け説明：View は Translation、Scale、Rotation で構成される。自分の User ID で初めて共有するときは行を追加し、再共有すると既存行の View を上書きする。操作権限の有無にかかわらず、ログイン中に共有できる。
        完了条件(同期)：今回の共有に対応する成功応答を受け、Share List に反映された自分の User ID と View を返す。
        R/W(副作用)：W
        """
        return share_view_entry(await request_result("AddShareView"))

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=True))
    async def get_share_list() -> ShareListResult:
        """
        処理内容：Share List を画面の表示順で取得する。
        LLM向け説明：各行には User ID と View があり、View は Translation、Scale、Rotation を含む。
        完了条件(同期)：今回の取得要求に対する Share List の内容を返す。
        R/W(副作用)：R
        """
        result = await request_result("GetShareList")
        return {"share_list": [share_view_entry(row) for row in result["ShareList"]]}

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=False, idempotentHint=True))
    async def apply_share_view(user_id: UserId) -> ShareListResult:
        """
        処理内容：指定された User ID の行を Share List から選び、その View を自分の画面だけに適用する。
        LLM向け説明：View は Translation、Scale、Rotation を含む。自分の User ID を指定すると、最後に共有して行に保存されている View を適用する。操作権限のない利用者も実行できる。
        完了条件(同期)：今回の要求で View が適用されたことを確認して、Share List の内容を返す。該当行がなければエラーを返す。
        R/W(副作用)：W
        """
        result = await request_result("ApplyShareView", {"UserID": user_id})
        return {"share_list": [share_view_entry(row) for row in result["ShareList"]]}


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
