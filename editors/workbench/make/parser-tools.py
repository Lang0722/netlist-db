# What the tools of the parser of simulation results are, from its server itself (tools.json beside srp-mcp)
import asyncio
import json

from spice_result_parser.mcp_server import server

tools = asyncio.run(server.list_tools())
print(json.dumps([tool.model_dump(exclude_none=True, by_alias=True) for tool in tools], indent=1))
