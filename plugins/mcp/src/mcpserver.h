/***************************************************************************
 *   SimulIDE 2 remote-control addon.                                      *
 *                                                                         *
 *   MCP (Model Context Protocol) server over HTTP (Streamable HTTP        *
 *   transport, single-endpoint JSON mode). Lets AI clients drive           *
 *   SimulIDE through the RemoteServer command dispatcher.                  *
 *                                                                         *
 *   - Binds to 127.0.0.1 only.                                            *
 *   - Stateless: no session management; every request is independent.     *
 *   - Endpoint: POST /mcp  (JSON-RPC 2.0 body, JSON response)             *
 *                                                                         *
 *   From https://github.com/JamesClarke7283/simulide2-mcp-server          *
 *   License: Apache-2.0, see LICENSES/Apache-2.0.txt                      *
 *   Changed for this fork: ported to SimulIDE 2.1 as a plugin.            *
 ***************************************************************************/

#pragma once

#include <QObject>
#include <QJsonObject>
#include <QPointer>
#include <QQueue>
#include <QTcpSocket>

class QTcpServer;

class McpServer : public QObject
{
    Q_OBJECT

    public:
        McpServer( QObject* parent=nullptr );
        ~McpServer();

        bool start( quint16 port );
        void stop();

        bool isActive();
        quint16 port() { return m_port; }
        QString url() { return QString( "http://127.0.0.1:%1/mcp" ).arg( m_port ); }

    private slots:
        void onConnection();
        void onSocketRead();

    private:
        struct request_t{
            QPointer<QTcpSocket> sock;   // The client can leave while its request is waiting
            QByteArray raw;
        };
        void processQueue();
        void handleRequest( QPointer<QTcpSocket> sock, const QByteArray& raw );
        QByteArray handleRpc( const QJsonValue& msg, bool& isNotification );
        QJsonObject callTool( const QString& name, const QJsonObject& args );
        void sendResponse( QTcpSocket* sock, int status, const QByteArray& body,
                           const QByteArray& contentType="application/json" );

        QTcpServer* m_server;
        quint16 m_port;

        // Commands like sim_run_for keep the event loop running, so new requests can
        // arrive before they finish. They wait here: commands never run nested.
        QQueue<request_t> m_queue;
        bool m_busy;
};
