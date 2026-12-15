"""PBVRのMCPツールをstdioで公開する。"""
import logging
from collections.abc import Sequence
from typing import Any

from mcp.server.fastmcp import FastMCP
from mcp.server.fastmcp.exceptions import ToolError
from mcp.types import ContentBlock, Tool

from tools import (
    animation_control,
    color_map_selector_tool_bar,
    communication,
    glyph_editor,
    main_window,
    object_editor,
    play_back_control_tool_bar,
    plot_over_line_editor,
    plot_over_time_editor,
    point_size_control,
    preference,
    repetition_level_control,
    shading_control,
    time_step_control_tool_bar,
    transfer_function_editor,
    volume_transform,
)
from transport import FileTransport


class PBVRFastMCP(FastMCP):
    async def list_tools(self) -> list[Tool]:
        """全ツールの公開入力スキーマでトップレベルの未定義引数を禁止する。"""
        tools = await super().list_tools()
        for tool in tools:
            tool.inputSchema["additionalProperties"] = False
            if tool.name == "set_glyph_parameter":
                for field in tool.inputSchema.get("properties", {}).values():
                    if field.get("default") is None:
                        field.pop("default", None)
        return tools

    async def call_tool(self, name: str, arguments: dict[str, Any]) -> Sequence[ContentBlock] | dict[str, Any]:
        """FastMCPの引数変換前に未定義引数とGlyph設定の明示的なnullを拒否する。"""
        tool = self._tool_manager.get_tool(name)
        if tool is not None:
            unexpected = arguments.keys() - tool.parameters.get("properties", {})
            if unexpected:
                raise ToolError(f"Unexpected argument(s) for {name}: {', '.join(sorted(unexpected))}.")
        if name == "set_glyph_parameter":
            null_arguments = sorted(key for key, value in arguments.items() if value is None)
            if null_arguments:
                raise ToolError(f"invalid_arguments: Glyph arguments cannot be null: {', '.join(null_arguments)}.")
        return await super().call_tool(name, arguments)


logging.basicConfig(level=logging.INFO)  # MCPのstdioを保つためログは標準エラーに出す。
mcp = PBVRFastMCP("PBVR")
transport = FileTransport.from_environment()

main_window.register_tools(mcp, transport)
animation_control.register_tools(mcp, transport)
color_map_selector_tool_bar.register_tools(mcp, transport)
repetition_level_control.register_tools(mcp, transport)
point_size_control.register_tools(mcp, transport)
preference.register_tools(mcp, transport)
shading_control.register_tools(mcp, transport)
volume_transform.register_tools(mcp, transport)
communication.register_tools(mcp, transport)
glyph_editor.register_tools(mcp, transport)
play_back_control_tool_bar.register_tools(mcp, transport)
plot_over_line_editor.register_tools(mcp, transport)
plot_over_time_editor.register_tools(mcp, transport)
time_step_control_tool_bar.register_tools(mcp, transport)
object_editor.register_tools(mcp, transport)
transfer_function_editor.register_tools(mcp, transport)


if __name__ == "__main__":
    mcp.run(transport="stdio")
