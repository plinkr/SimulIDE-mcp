include( ../commonplugin.pri )
include( ../hostbuild.pri )

TARGET = mcp

QT += gui widgets
QT += network
QT += serialport

SOURCES = $$files( src/*.cpp, true )
HEADERS = $$files( src/*.h, true )
