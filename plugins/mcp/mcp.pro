include( ../commonplugin.pri )
include( ../hostbuild.pri )

TARGET = mcp

QT += gui widgets
QT += network
QT += serialport

SOURCES = $$files( src/*.cpp, true )
HEADERS = $$files( src/*.h, true )

# Same as the end of the release tag: v2.1.0-rc1-mcp2
DEFINES += MCP_VERSION=\\\"mcp2\\\"
