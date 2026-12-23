/***************************************************************************
 *   SimulIDE 2 remote-control addon — MCP over HTTP.                      *
 *                                                                         *
 *   From https://github.com/JamesClarke7283/simulide2-mcp-server          *
 *   License: Apache-2.0, see LICENSES/Apache-2.0.txt                      *
 *   Changed for this fork: ported to SimulIDE 2.1 as a plugin.            *
 ***************************************************************************/

#include "mcpserver.h"
#include "remoteserver.h"

#include <QCoreApplication>
#include <QTcpServer>
#include <QTcpSocket>
#include <QJsonDocument>
#include <QJsonArray>
#include <QHostAddress>
#include <QUrl>
#include <cstdio>

static const int MAX_BODY = 16*1024*1024;

static bool isLocalUrl( const QByteArray& url )
{
    QString host = QUrl( QString::fromLatin1( url ) ).host();
    return host == "127.0.0.1" || host == "localhost" || host == "::1";
}

static QByteArray headerValue( const QByteArray& head, const QByteArray& name ) // name in lower case
{
    for( const QByteArray& line : head.split( '\n' ) )
    {
        int colon = line.indexOf( ':' );
        if( colon > 0 && line.left( colon ).trimmed().toLower() == name )
            return line.mid( colon+1 ).trimmed();
    }
    return QByteArray();
}

McpServer::McpServer( QObject* parent )
    : QObject( parent )
    , m_server( nullptr )
    , m_port( 0 )
    , m_busy( false )
{
}

McpServer::~McpServer() { stop(); }

bool McpServer::start( quint16 port )
{
    if( m_server ) return true;
    m_server = new QTcpServer( this );
    if( !m_server->listen( QHostAddress::LocalHost, port ) )
    {
        fprintf( stderr, "McpServer: failed to listen on 127.0.0.1:%u: %s\n"
               , port, m_server->errorString().toUtf8().constData() );
        delete m_server;
        m_server = nullptr;
        return false;
    }
    m_port = port;
    connect( m_server, &QTcpServer::newConnection, this, &McpServer::onConnection );
    fprintf( stderr, "McpServer: MCP endpoint at http://127.0.0.1:%u/mcp\n", port );
    return true;
}

void McpServer::stop()
{
    if( !m_server ) return;
    m_server->close();
    m_server->deleteLater();
    m_server = nullptr;
    fprintf( stderr, "McpServer: stopped\n" );
}

bool McpServer::isActive() { return m_server && m_server->isListening(); }

// ---------------------------------------------------------------------------
// Minimal HTTP/1.1 handling (one request per connection)

void McpServer::onConnection()
{
    while( QTcpSocket* sock = m_server->nextPendingConnection() )
    {
        sock->setProperty( "buffer", QByteArray() );
        connect( sock, &QTcpSocket::readyRead, this, &McpServer::onSocketRead );
        connect( sock, &QTcpSocket::disconnected, sock, &QTcpSocket::deleteLater );
    }
}

void McpServer::onSocketRead()
{
    QTcpSocket* sock = qobject_cast<QTcpSocket*>( sender() );
    if( !sock ) return;

    QByteArray buf = sock->property( "buffer" ).toByteArray() + sock->readAll();

    int headerEnd = buf.indexOf( "\r\n\r\n" );
    if( headerEnd < 0 ){ sock->setProperty( "buffer", buf ); return; }

    int contentLength = headerValue( buf.left( headerEnd ), "content-length" ).toInt();
    if( contentLength < 0 || contentLength > MAX_BODY )
    {
        sendResponse( sock, 400, R"({"error":"invalid Content-Length"})" );
        return;
    }
    if( buf.size() < headerEnd + 4 + contentLength )
    {
        sock->setProperty( "buffer", buf );   // wait for the rest of the body
        return;
    }
    disconnect( sock, &QTcpSocket::readyRead, this, &McpServer::onSocketRead ); // One request per connection
    m_queue.enqueue( { sock, buf.left( headerEnd + 4 + contentLength ) } );
    processQueue();
}

void McpServer::processQueue()
{
    if( m_busy ) return;   // Called from inside a command: the loop below will get to it
    m_busy = true;
    while( !m_queue.isEmpty() )
    {
        request_t req = m_queue.dequeue();
        if( req.sock ) handleRequest( req.sock, req.raw );
    }
    m_busy = false;
}

void McpServer::sendResponse( QTcpSocket* sock, int status, const QByteArray& body,
                              const QByteArray& contentType )
{
    if( !sock ) return;

    static const QMap<int, QByteArray> reasons = {
        { 200, "OK" }, { 202, "Accepted" }, { 400, "Bad Request" },
        { 403, "Forbidden" },
        { 404, "Not Found" }, { 405, "Method Not Allowed" },
    };
    QByteArray resp = "HTTP/1.1 " + QByteArray::number( status ) + " "
                    + reasons.value( status, "OK" ) + "\r\n"
                    + "Content-Type: " + contentType + "\r\n"
                    + "Content-Length: " + QByteArray::number( body.size() ) + "\r\n"
                    + "Connection: close\r\n\r\n" + body;
    sock->write( resp );
    sock->flush();
    sock->disconnectFromHost();
}

void McpServer::handleRequest( QPointer<QTcpSocket> sock, const QByteArray& raw )
{
    int headerEnd = raw.indexOf( "\r\n\r\n" );
    QByteArray head = raw.left( headerEnd );
    QByteArray body = raw.mid( headerEnd + 4 );

    QByteArray requestLine = head.left( head.indexOf( '\n' ) ).trimmed();
    QList<QByteArray> parts = requestLine.split( ' ' );
    QByteArray method = parts.value( 0 ).toUpper();
    QByteArray path   = parts.value( 1 );

    // Any web page can send requests to localhost, and these tools open and write files.
    // Browsers always tell where the request comes from; the Host check stops DNS rebinding.
    QByteArray origin = headerValue( head, "origin" );
    QByteArray host   = headerValue( head, "host" );
    if( (!origin.isEmpty() && !isLocalUrl( origin )) || (!host.isEmpty() && !isLocalUrl( "http://"+host )) )
    {
        sendResponse( sock, 403, R"({"error":"only local clients are allowed"})" );
        return;
    }

    if( method == "OPTIONS" ){ sendResponse( sock, 202, "" ); return; }

    if( method == "GET" )   // No SSE stream: inform the client politely
    {
        sendResponse( sock, 405, R"({"jsonrpc":"2.0","error":{"code":-32000,"message":"SSE not supported; use POST with JSON responses"}})" );
        return;
    }
    if( method != "POST" || (path != "/mcp" && path != "/mcp/" && path != "/") )
    {
        sendResponse( sock, 404, R"({"error":"not found"})" );
        return;
    }

    QJsonParseError perr;
    QJsonDocument doc = QJsonDocument::fromJson( body, &perr );
    if( perr.error != QJsonParseError::NoError )
    {
        QJsonObject err{ { "jsonrpc", "2.0" }, { "id", QJsonValue() },
                         { "error", QJsonObject{ { "code", -32700 },
                                                 { "message", "Parse error" } } } };
        sendResponse( sock, 400, QJsonDocument( err ).toJson( QJsonDocument::Compact ) );
        return;
    }

    if( doc.isArray() )   // JSON-RPC batch
    {
        QJsonArray out;
        for( const QJsonValue& v : doc.array() )
        {
            bool isNotif = false;
            QByteArray r = handleRpc( v, isNotif );
            if( !isNotif ) out.append( QJsonDocument::fromJson( r ).object() );
        }
        if( out.isEmpty() ){ sendResponse( sock, 202, "" ); return; }
        sendResponse( sock, 200, QJsonDocument( out ).toJson( QJsonDocument::Compact ) );
        return;
    }

    bool isNotif = false;
    QByteArray resp = handleRpc( doc.object(), isNotif );
    if( isNotif ){ sendResponse( sock, 202, "" ); return; }
    sendResponse( sock, 200, resp );
}

// ---------------------------------------------------------------------------
// MCP protocol

QByteArray McpServer::handleRpc( const QJsonValue& msg, bool& isNotification )
{
    isNotification = false;
    QJsonObject req = msg.toObject();
    QJsonValue id = req.value( "id" );
    QString method  = req.value( "method" ).toString();

    if( id.isUndefined() ){ isNotification = true; return {}; }   // notification: no reply

    QJsonObject result;
    QJsonObject error;

    if( method == "initialize" )
    {
        QString clientVer = req.value( "params" ).toObject()
                            .value( "protocolVersion" ).toString();
        if( clientVer.isEmpty() ) clientVer = "2025-06-18";
        result = QJsonObject{
            { "protocolVersion", clientVer },
            { "capabilities", QJsonObject{ { "tools", QJsonObject{ { "listChanged", false } } } } },
            { "serverInfo", QJsonObject{ { "name", "simulide2" }, { "version", QCoreApplication::applicationVersion() + "-" + MCP_VERSION } } },
            { "instructions",
              "Remote control for the SimulIDE 2 circuit simulator. Build circuits "
              "(add_component, connect_pins, set_property), load MCU firmware, power "
              "the simulation (set_power), read voltages (read_voltage), interact with "
              "buttons/switches (press_button, set_switch, send_key), use serial "
              "terminals (serial_send/serial_read). To step time use sim_run_for: it "
              "advances an exact amount and pauses, so readings are consistent. Everything "
              "can be read as text, screenshots are not needed. Components "
              "are addressed by CircId (e.g. 'Resistor-1'); pins by full pin id "
              "('Resistor-1-rPin') from get_pins. Structural edits require the "
              "simulation to be powered off (set_power on=false)." },
        };
    }
    else if( method == "ping" ) result = QJsonObject();
    else if( method == "tools/list" )
    {
        extern QJsonArray mcpToolList();              // mcptools.cpp
        result = QJsonObject{ { "tools", mcpToolList() } };
    }
    else if( method == "tools/call" )
    {
        QJsonObject params = req.value( "params" ).toObject();
        QString name = params.value( "name" ).toString();
        QJsonObject args = params.value( "arguments" ).toObject();
        try {
            result = callTool( name, args );
        }
        catch( const QString& err ) {
            result = QJsonObject{
                { "isError", true },
                { "content", QJsonArray{ QJsonObject{
                    { "type", "text" }, { "text", err } } } },
            };
        }
    }
    else{
        error = QJsonObject{ { "code", -32601 },
                             { "message", "Method not found: " + method } };
    }

    QJsonObject resp{ { "jsonrpc", "2.0" }, { "id", id } };
    if( error.isEmpty() ) resp["result"] = result;
    else                  resp["error"]  = error;
    return QJsonDocument( resp ).toJson( QJsonDocument::Compact );
}

// ---------------------------------------------------------------------------
// Tool execution: map MCP tool names to RemoteServer commands

QJsonObject McpServer::callTool( const QString& name, const QJsonObject& args )
{
    extern QString mcpToolCommand( const QString& name );   // mcptools.cpp
    QString cmd = mcpToolCommand( name );
    if( cmd.isEmpty() ) throw QString( "unknown tool: '%1'" ).arg( name );
    if( !RemoteServer::self() ) throw QString( "remote server not initialized" );

    QJsonObject res = RemoteServer::self()->call( cmd, args );

    QJsonArray content;
    if( res.contains( "png_base64" ) )   // screenshot: return as image block
    {
        content.append( QJsonObject{ { "type", "image" },
                                     { "data", res.value( "png_base64" ).toString() },
                                     { "mimeType", "image/png" } } );
    }
    else if( res.contains( "xml" ) )     // circuit.xml: return bare XML text
    {
        content.append( QJsonObject{ { "type", "text" },
                                     { "text", res.value( "xml" ).toString() } } );
    }
    else{
        content.append( QJsonObject{ { "type", "text" },
            { "text", QString::fromUtf8( QJsonDocument( res ).toJson( QJsonDocument::Compact ) ) } } );
    }
    return QJsonObject{ { "content", content }, { "isError", false } };
}
