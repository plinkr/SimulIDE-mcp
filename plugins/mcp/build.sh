#!/bin/bash
# Builds the mcp plugin for Linux: plugins/mcp/build/bin/libmcp.so
# Wrapper around plugins/build_plugin.sh (pass --clean for a fresh build).
exec "$(dirname "$0")/../build_plugin.sh" mcp linux "$@"
