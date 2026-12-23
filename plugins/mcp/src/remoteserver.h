/***************************************************************************
 *   SimulIDE 2 remote-control addon.                                      *
 *                                                                         *
 *   Commands to drive SimulIDE the same way a user would: build           *
 *   circuits, set properties, wire pins, power the simulation, press      *
 *   buttons and read back voltages. McpServer exposes them as MCP tools.  *
 *                                                                         *
 *   From https://github.com/JamesClarke7283/simulide2-mcp-server          *
 *   License: Apache-2.0, see LICENSES/Apache-2.0.txt                      *
 *   Changed for this fork: ported to SimulIDE 2.1 as a plugin.            *
 ***************************************************************************/

#pragma once

#include <QObject>
#include <QJsonObject>
#include <QPointer>

class CodeEditor;
class Component;
class ExactRun;
class Pin;
class Connector;

class RemoteServer : public QObject
{
    Q_OBJECT

    public:
        RemoteServer( QObject* parent=nullptr );
        ~RemoteServer();

        // Execute a command; returns the result object or throws a QString
        // error message.
        QJsonObject call( const QString& cmd, const QJsonObject& args );

 static RemoteServer* self() { return m_pSelf; }

    private:
        QJsonObject dispatch( const QJsonObject& req );

        // Command handlers. Throw a QString with the error message on failure.
        QJsonObject cmdPing( const QJsonObject& args );
        QJsonObject cmdCircuitNew( const QJsonObject& args );
        QJsonObject cmdCircuitOpen( const QJsonObject& args );
        QJsonObject cmdCircuitSave( const QJsonObject& args );
        QJsonObject cmdCircuitXml( const QJsonObject& args );
        QJsonObject cmdCircuitComponents( const QJsonObject& args );
        QJsonObject cmdCircuitWires( const QJsonObject& args );
        QJsonObject cmdLibraryList( const QJsonObject& args );
        QJsonObject cmdCompAdd( const QJsonObject& args );
        QJsonObject cmdCompRemove( const QJsonObject& args );
        QJsonObject cmdCompSetProp( const QJsonObject& args );
        QJsonObject cmdCompGetProp( const QJsonObject& args );
        QJsonObject cmdCompProps( const QJsonObject& args );
        QJsonObject cmdCompMove( const QJsonObject& args );
        QJsonObject cmdCompRotate( const QJsonObject& args );
        QJsonObject cmdCompFlip( const QJsonObject& args );
        QJsonObject cmdCompPins( const QJsonObject& args );
        QJsonObject cmdWireAdd( const QJsonObject& args );
        QJsonObject cmdWireRemove( const QJsonObject& args );
        QJsonObject cmdSimPower( const QJsonObject& args );
        QJsonObject cmdSimPause( const QJsonObject& args );
        QJsonObject cmdSimState( const QJsonObject& args );
        QJsonObject cmdSimSetSpeed( const QJsonObject& args );
        QJsonObject cmdPinVoltage( const QJsonObject& args );
        QJsonObject cmdPinState( const QJsonObject& args );
        QJsonObject cmdMcuLoad( const QJsonObject& args );
        QJsonObject cmdInputPress( const QJsonObject& args );
        QJsonObject cmdInputRelease( const QJsonObject& args );
        QJsonObject cmdInputSet( const QJsonObject& args );
        QJsonObject cmdSerialSend( const QJsonObject& args );
        QJsonObject cmdSerialRead( const QJsonObject& args );
        QJsonObject cmdSerialPortOpen( const QJsonObject& args );
        QJsonObject cmdDisplayRead( const QJsonObject& args );
        QJsonObject cmdInputKey( const QJsonObject& args );
        QJsonObject cmdViewScreenshot( const QJsonObject& args );
        QJsonObject cmdViewZoomFit( const QJsonObject& args );
        QJsonObject cmdAppScreenshot( const QJsonObject& args );
        QJsonObject cmdUndo( const QJsonObject& args );
        QJsonObject cmdRedo( const QJsonObject& args );
        QJsonObject cmdAppQuit( const QJsonObject& args );

        // Analysis (v2)
        QJsonObject cmdSimDisplay( const QJsonObject& args );
        QJsonObject cmdSimRunFor( const QJsonObject& args );
        QJsonObject cmdCircuitNets( const QJsonObject& args );
        QJsonObject cmdPinCurrent( const QJsonObject& args );
        QJsonObject cmdPinBus( const QJsonObject& args );
        QJsonObject cmdPinWaveform( const QJsonObject& args );
        // Debugging (v2)
        QJsonObject cmdDebugStart( const QJsonObject& args );
        QJsonObject cmdDebugStop( const QJsonObject& args );
        QJsonObject cmdDebugStep( const QJsonObject& args );
        QJsonObject cmdDebugRun( const QJsonObject& args );
        QJsonObject cmdDebugPause( const QJsonObject& args );
        QJsonObject cmdDebugState( const QJsonObject& args );
        QJsonObject cmdDebugBreak( const QJsonObject& args );
        QJsonObject cmdMcuRamRead( const QJsonObject& args );
        QJsonObject cmdMcuRamWrite( const QJsonObject& args );
        // Editing (v2)
        QJsonObject cmdCompDuplicate( const QJsonObject& args );
        QJsonObject cmdCircuitImport( const QJsonObject& args );
        QJsonObject cmdWireSetPoints( const QJsonObject& args );
        QJsonObject cmdWireSetBus( const QJsonObject& args );
        QJsonObject cmdCircuitSettings( const QJsonObject& args );
        QJsonObject cmdViewZoomComp( const QJsonObject& args );

        // Helpers
        Component* getComp( const QJsonObject& args );          // throws if missing
        Pin*       findPin( const QString& id );                // throws if missing
        Pin*       getPinArg( const QJsonObject& args, const char* key );
        Connector* getConnector( const QJsonObject& args, const char* key );  // throws if missing
        void       requireStopped();                            // throws if sim running
        void setCircuitPath( const QString& path );
        void       runForPs( uint64_t ps, qint64 timeoutMs );   // precise timed run, then pause; throws on timeout/stop
        QJsonObject debugInfo();                                // debug session state (v2)
        void       suppressModifiedDialog();                    // avoid modal save dialog
        QJsonObject compToJson( Component* comp );

        ExactRun* m_exactRun;
        QPointer<CodeEditor> m_debugDoc;    // Source being debugged

 static RemoteServer* m_pSelf;
};
