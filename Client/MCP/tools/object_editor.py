"""ObjectEditorのMCPツール定義。"""
from math import isclose
from typing import Annotated

from mcp.server.fastmcp import FastMCP
from mcp.types import ToolAnnotations
from pydantic import BaseModel, Field

from transport import FileTransport


class LoadObjectResult(BaseModel):
    registered: bool = Field(strict=True, description="指定したファイルの時系列が ObjectEditor に登録されているか")


class DeleteObjectResult(BaseModel):
    """ObjectEditor から削除したことを確認した対象と結果。"""

    uuid: str = Field(strict=True, description="削除を確認した ObjectEditor オブジェクトの UUID")
    deleted: bool = Field(strict=True, description="ObjectEditor からの削除を確認した場合は true")


class SetDisplayResult(BaseModel):
    applied: bool = Field(strict=True, description="ObjectEditor の対象行に指定した表示状態が反映されているか")


class SetKeepInitialResult(BaseModel):
    object_uuid: str = Field(strict=True, description="設定を確認した ObjectEditor の ID")
    keep_initial: bool = Field(strict=True, description="対象行に適用された Keep Initial の設定値")
    show_before_minimum: bool = Field(strict=True, description="現在のタイムステップが最小より前の場合に最小タイムステップを表示する設定か")


class SetKeepFinalResult(BaseModel):
    object_uuid: str = Field(strict=True, description="設定を確認した ObjectEditor の ID")
    keep_final: bool = Field(strict=True, description="対象行に適用された Keep Final の設定値")
    show_after_maximum: bool = Field(strict=True, description="現在のタイムステップが最大より後の場合に最大タイムステップを表示する設定か")


class SetFocusResult(BaseModel):
    object_uuid: str = Field(strict=True, description="設定を確認した ObjectEditor の ID")
    focus: bool = Field(strict=True, description="対象行に適用された Focus の設定値")


RGBComponent = Annotated[int, Field(strict=True, ge=0, le=255)]
PolygonColor = Annotated[list[RGBComponent], Field(strict=True, min_length=3, max_length=3)]


class SetObjectColorResult(BaseModel):
    uuid: str = Field(strict=True, description="色を確認した ObjectEditor オブジェクトの UUID")
    color: PolygonColor = Field(description="描画用ポリゴンから確認した赤・緑・青の値")


PolygonOpacity = Annotated[float, Field(strict=True, ge=0, le=1, allow_inf_nan=False)]


class SetObjectOpacityResult(BaseModel):
    id: str = Field(strict=True, description="不透明度を確認した ObjectEditor の ID")
    opacity: PolygonOpacity = Field(description="対象オブジェクトに適用された不透明度")


ParticleLimit = Annotated[int, Field(strict=True, ge=1000, le=900000000)]


class SetParticleLimitResult(BaseModel):
    particle_limit: ParticleLimit = Field(description="Server Point Object に適用された粒子数の上限")


class SetObjectCoordinateResult(BaseModel):
    object_uuid: str = Field(strict=True, min_length=1, description="座標式を確認した CS Server Point Object の UUID")
    x: str = Field(strict=True, description="X に適用された座標式")
    y: str = Field(strict=True, description="Y に適用された座標式")
    z: str = Field(strict=True, description="Z に適用された座標式")


class SetObjectExportResult(BaseModel):
    enabled: bool = Field(strict=True, description="CS Server Point Object に適用された Export の状態")


def register_tools(mcp: FastMCP, transport: FileTransport) -> None:
    """mcp に ObjectEditor のツールを登録し、transport で GUI に要求を送る。"""

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False))
    async def load_object(
        file_path: Annotated[str, Field(strict=True, min_length=1, description="可視化モードに応じたクライアントまたはサーバ上の絶対ファイルパス")],
    ) -> LoadObjectResult:
        """
        処理内容：オブジェクトを ObjectEditor に登録し、既に登録されていればその行を使う。
        登録を確認した後に ObjectEditor の全行の未適用変更をまとめて適用する。
        LLM向け説明：接頭辞_5桁のタイムステップ.拡張子という名前のファイルを指定する。
        Local と LocalClientAndServer ではクライアント上、リモート CS とリモート IS ではサーバ上の
        絶対パスを使う。既に可視化中のセッションにもオブジェクトを追加できる。
        手動では ObjectEditor の browsePushButton でファイルを選び、apply、jump の順に操作する。
        MCP で可視化するには、このツールの成功後に
        operate_play_back_control_tool_bar を button="jump" で呼び出す。
        完了条件(同期)：要求したオブジェクトの登録と全行の適用が完了した後に registered を返す。
        R/W(副作用)：W
        """
        response = await transport.request("LoadObject", arguments={"File": file_path})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return LoadObjectResult(registered=response["result"].get("ObjectRegistered"))

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, destructiveHint=True))
    async def delete_object(
        uuid: Annotated[str, Field(strict=True, min_length=1, description="get_state の result.objects[].uuid にある削除対象の UUID")],
    ) -> DeleteObjectResult:
        """
        処理内容：指定した UUID のオブジェクトを ObjectEditor と描画シーンから削除する。
        サーバ管理の対象はサーバ上の登録も削除し、他の接続クライアントに反映する。
        LLM向け説明：唯一のフォーカス対象を削除した場合、残っている先頭のオブジェクトにフォーカスが移る。
        表示座標範囲は残っているフォーカス対象の座標範囲を基準に更新する。
        フォーカス対象が残らない場合は直前の表示座標範囲を保持する。
        完了条件(同期)：要求に対応する成功応答を受け取り、ObjectEditor からの削除を確認した UUID と deleted を返す。
        R/W(副作用)：W
        """
        response = await transport.request("DeleteObject", arguments={"UUID": uuid})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")

        result = response["result"]
        if result.get("UUID") != uuid or result.get("Deleted") is not True:
            raise RuntimeError("object_delete_failed: PBVR did not confirm deletion of the requested object.")
        return DeleteObjectResult(uuid=uuid, deleted=True)

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, idempotentHint=True))
    async def set_display(
        object_uuid: Annotated[str, Field(strict=True, min_length=1, description="get_state の result.objects[].uuid にある ObjectEditor の ID")],
        display: Annotated[bool, Field(strict=True, description="true で表示、false で非表示")],
    ) -> SetDisplayResult:
        """
        処理内容：指定した ObjectEditor の行の表示設定を更新する。
        LLM向け説明：複数のオブジェクトを可視化していて、確認したいオブジェクトが他の
        オブジェクトに隠れている場合は、遮っているオブジェクトに display=false を指定する。
        非表示にしたオブジェクトを再表示するには display=true を指定する。
        表示対象のタイムステップのデータが未読み込みの場合は、設定後に jump で読み込む。
        完了条件(同期)：要求に対応する成功応答を受け取り、対象行の表示設定が指定値と一致するかを返す。
        R/W(副作用)：W
        """
        response = await transport.request("SetDisplay", arguments={"UUID": object_uuid, "IsDisplay": display})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")
        return SetDisplayResult(applied=response["result"].get("Applied"))

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, idempotentHint=True))
    async def set_keep_initial(
        object_uuid: Annotated[str, Field(strict=True, min_length=1, description="get_state の result.objects[].uuid にある ObjectEditor の ID")],
        keep_initial: Annotated[bool, Field(strict=True, description="true で ON、false で OFF")],
    ) -> SetKeepInitialResult:
        """
        処理内容：指定した ObjectEditor の行の Keep Initial を更新する。
        LLM向け説明：ON の場合、現在のタイムステップが対象の最小より前なら、
        最小タイムステップの状態を表示し続ける。OFF の場合、その範囲では対象を非表示にする。
        表示には Display が ON であることと、最小タイムステップのデータが読み込み済みであることが必要。
        完了条件(同期)：要求に対応する成功応答で対象の ID と適用値が一致することを確認し、
        適用値と最小タイムステップより前での表示動作を返す。
        R/W(副作用)：W
        """
        response = await transport.request(
            "SetKeepInitial", arguments={"UUID": object_uuid, "IsKeepInitial": keep_initial}
        )
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")

        result = response["result"]
        applied_uuid = result.get("UUID")
        applied_keep_initial = result.get("IsKeepInitial")
        if applied_uuid != object_uuid or applied_keep_initial is not keep_initial:
            raise RuntimeError("object_apply_failed: PBVR did not confirm the requested Keep Initial setting.")
        return SetKeepInitialResult(
            object_uuid=applied_uuid,
            keep_initial=applied_keep_initial,
            show_before_minimum=applied_keep_initial,
        )

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, idempotentHint=True))
    async def set_keep_final(
        object_uuid: Annotated[str, Field(strict=True, min_length=1, description="get_state の result.objects[].uuid にある ObjectEditor の ID")],
        keep_final: Annotated[bool, Field(strict=True, description="true で ON、false で OFF")],
    ) -> SetKeepFinalResult:
        """
        処理内容：指定した ObjectEditor の行の Keep Final を更新する。
        LLM向け説明：ON の場合、現在のタイムステップが対象の最大より後なら、
        最大タイムステップの状態を表示し続ける。OFF の場合、その範囲では対象を非表示にする。
        表示には Display が ON であることと、最大タイムステップのデータが読み込み済みであることが必要。
        完了条件(同期)：要求に対応する成功応答で対象の ID と適用値が一致することを確認し、
        適用値と最大タイムステップより後での表示動作を返す。
        R/W(副作用)：W
        """
        response = await transport.request(
            "SetKeepFinal", arguments={"UUID": object_uuid, "IsKeepFinal": keep_final}
        )
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")

        result = response["result"]
        applied_uuid = result.get("UUID")
        applied_keep_final = result.get("IsKeepFinal")
        if applied_uuid != object_uuid or applied_keep_final is not keep_final:
            raise RuntimeError("object_apply_failed: PBVR did not confirm the requested Keep Final setting.")
        return SetKeepFinalResult(
            object_uuid=applied_uuid,
            keep_final=applied_keep_final,
            show_after_maximum=applied_keep_final,
        )

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, idempotentHint=True))
    async def set_focus(
        object_uuid: Annotated[str, Field(strict=True, min_length=1, description="get_state の result.objects[].uuid にある ObjectEditor の ID")],
        focus: Annotated[bool, Field(strict=True, description="true で ON、false で OFF")],
    ) -> SetFocusResult:
        """
        処理内容：指定した ObjectEditor の行の Focus を設定する。
        LLM向け説明：Focus が ON のオブジェクトはフォーカス対象となる。
        フォーカス対象のオブジェクトの座標範囲を基準に表示座標を更新する。
        フォーカス対象がなくなった場合は直前の表示座標範囲を保持する。
        完了条件(同期)：要求に対応する成功応答で対象の ID と適用値が一致することを確認し、返す。
        R/W(副作用)：W
        """
        response = await transport.request("SetFocus", arguments={"UUID": object_uuid, "IsFocus": focus})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")

        result = response["result"]
        applied_uuid = result.get("UUID")
        applied_focus = result.get("IsFocus")
        if applied_uuid != object_uuid or applied_focus is not focus:
            raise RuntimeError("object_apply_failed: PBVR did not confirm the requested Focus setting.")
        return SetFocusResult(object_uuid=applied_uuid, focus=applied_focus)

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, idempotentHint=True))
    async def set_object_color(
        uuid: Annotated[str, Field(strict=True, min_length=1, description="get_state の result.objects[].uuid にある ObjectEditor の UUID")],
        color: Annotated[PolygonColor, Field(description="赤・緑・青の順に 0～255 の整数を3つ指定")],
    ) -> SetObjectColorResult:
        """
        処理内容：指定した UUID のポリゴン全体を指定の単色に設定する。
        LLM向け説明：対象は .stl ファイルと .kvsml ファイルのポリゴンオブジェクトに限る。
        色は [R, G, B] の3値で、各値は 0～255 の整数。対象は描画用に読み込み済みである必要がある。
        完了条件(同期)：要求に対応する成功応答を受け取り、描画用ポリゴンから確認した UUID と RGB を返す。
        R/W(副作用)：W
        """
        response = await transport.request("SetObjectColor", arguments={"UUID": uuid, "PolygonColor": color})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")

        result = response["result"]
        applied = SetObjectColorResult(uuid=result.get("UUID"), color=result.get("PolygonColor"))
        if applied.uuid != uuid or applied.color != color:
            raise RuntimeError("object_apply_failed: PBVR did not confirm the requested polygon color.")
        return applied

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, idempotentHint=True))
    async def set_object_opacity(
        id: Annotated[str, Field(strict=True, min_length=1, description="get_state の result.objects[].uuid にある ObjectEditor の ID")],
        opacity: Annotated[PolygonOpacity, Field(description="0〜1 の範囲で 0.01 刻みの不透明度")],
    ) -> SetObjectOpacityResult:
        """
        処理内容：指定した ObjectEditor のポリゴンオブジェクト全体の不透明度を設定する。
        LLM向け説明：対象は .stl ファイルと .kvsml ファイルのポリゴンオブジェクトに限る。
        不透明度は 0〜1 の範囲で 0.01 刻み。0 は完全に透明、1 は完全に不透明。
        完了条件(同期)：要求に対応する成功応答を受け取り、対象の ID と適用値を確認して返す。
        R/W(副作用)：W
        """
        requested = round(opacity, 2)
        if not isclose(opacity, requested, rel_tol=0, abs_tol=1e-9):
            raise ValueError("Opacity must be specified in increments of 0.01.")

        response = await transport.request("SetObjectOpacity", arguments={"UUID": id, "PolygonOpacity": requested})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")

        result = response["result"]
        applied = SetObjectOpacityResult(id=result.get("UUID"), opacity=result.get("PolygonOpacity"))
        if applied.id != id or applied.opacity != requested:
            raise RuntimeError("object_apply_failed: PBVR did not confirm the requested polygon opacity.")
        return applied

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, idempotentHint=True))
    async def set_particle_limit(
        particle_limit: Annotated[ParticleLimit, Field(description="粒子数の上限を 1,000〜900,000,000 の整数で指定")],
    ) -> SetParticleLimitResult:
        """
        処理内容：Object Editor に登録されている唯一の Server Point Object の Particle Limit を設定する。
        LLM向け説明：Server Point Object の粒子数の上限を設定する。
        伝達関数の Opacity Map をすべて 1 に設定したとき、この値が粒子数の上限となる。
        完了条件(同期)：要求に対応する成功応答を受け取り、Object Editor で確認した設定値を返す。
        R/W(副作用)：W
        """
        response = await transport.request("SetParticleLimit", arguments={"ParticleLimit": particle_limit})
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")

        applied = response["result"].get("ParticleLimit")
        if type(applied) is not int or applied != particle_limit:
            raise RuntimeError("object_apply_failed: PBVR did not confirm the requested particle limit.")
        return SetParticleLimitResult(particle_limit=applied)

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, idempotentHint=True))
    async def set_object_coordinate(
        x: Annotated[str, Field(strict=True, description="X 座標の定数または式。空文字列は元の X 座標を使用")],
        y: Annotated[str, Field(strict=True, description="Y 座標の定数または式。空文字列は元の Y 座標を使用")],
        z: Annotated[str, Field(strict=True, description="Z 座標の定数または式。空文字列は元の Z 座標を使用")],
    ) -> SetObjectCoordinateResult:
        """
        処理内容：Object Editor に登録された唯一の Server Point Object の Coordinate を3軸まとめて設定する。
        LLM向け説明：対象は CS モードの CS 型 Server Point Object のみ。対象が0件または複数件の場合はエラーになる。
        各軸の座標を定数または式で指定できる。
        式の x、y、z は変換前の粒子座標。空文字列はその軸に元の座標を使う指定。
        X 方向へ 10 移動するには x="x+10"、y=""、z="" を渡す。
        Z 座標を原点基準で 2 倍にするには x=""、y=""、z="2*z" を渡す。
        X 座標と Y 座標を入れ替えるには x="y"、y="x"、z="" を渡す。
        全粒子を Z 座標が 0 の平面に投影するには x=""、y=""、z="0" を渡す。
        ボリュームデータの第1成分 q1 に応じて Z 方向に変位させるには x=""、y=""、z="z+0.1*q1" を渡す。
        完了条件(同期)：要求に対応する成功応答を受け取り、対象の UUID と Object Editor に反映した座標式を返す。
        表示粒子には次のデータ要求で反映される。
        R/W(副作用)：W
        """
        response = await transport.request(
            "SetObjectCoordinate", arguments={"CoordinateX": x, "CoordinateY": y, "CoordinateZ": z}
        )
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")

        result = response["result"]
        applied = SetObjectCoordinateResult(
            object_uuid=result.get("UUID"),
            x=result.get("CoordinateX"),
            y=result.get("CoordinateY"),
            z=result.get("CoordinateZ"),
        )
        if (applied.x, applied.y, applied.z) != (x, y, z):
            raise RuntimeError("object_apply_failed: PBVR did not confirm the requested object coordinates.")
        return applied

    @mcp.tool(annotations=ToolAnnotations(readOnlyHint=False, idempotentHint=True))
    async def set_object_export(
        enabled: Annotated[bool, Field(strict=True, description="true で Export を ON、false で OFF")],
        output_directory: Annotated[str, Field(strict=True, description="ON のとき必須。PBVR クライアント側にある既存の出力フォルダー")] | None = None,
    ) -> SetObjectExportResult:
        """
        処理内容：Object Editor の Server Point Object の Export を切り替える。
        LLM向け説明：対象は CS モードの CS 型 Server Point Object のみ。Server Point Object が1件必要。
        ON にした時点では書き出されず、サーバーから粒子データを受信し、クライアントで点群を
        登録・更新するときに KVSML と外部バイナリを書き出す。OFF にすると保存先をクリアする。
        Keep Initial、Keep Final によって範囲外のタイムステップが要求された場合も、
        出力ファイル名には要求されたタイムステップが使われる。
        完了条件(同期)：要求に対応する成功応答を受け取り、Object Editor で確認した Export の状態を返す。
        R/W(副作用)：W
        """
        arguments: dict[str, bool | str] = {"IsExport": enabled}
        if output_directory is not None:
            arguments["ExportDirectory"] = output_directory
        response = await transport.request("SetObjectExport", arguments=arguments)
        if not response["ok"]:
            error = response["error"]
            raise RuntimeError(f"{error['code']}: {error['message']}")

        applied = response["result"].get("IsExport")
        if applied is not enabled:
            raise RuntimeError("object_apply_failed: PBVR did not confirm the requested export setting.")
        return SetObjectExportResult(enabled=applied)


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
