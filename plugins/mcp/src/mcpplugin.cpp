/***************************************************************************
 *   MCP plugin for SimulIDE: lets AI agents drive the simulator.          *
 *                                                                         *
 *   License: AGPL-3.0                                                     *
 ***************************************************************************/

#include <QAction>
#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QSettings>
#include <QTimer>
#include <QToolBar>
#include <cstdio>

#include "mcpplugin.h"
#include "mcpserver.h"
#include "remoteserver.h"
#include "circuitwidget.h"
#include "mainwindow.h"

static const quint16 DEFAULT_PORT = 8723;

void McpPlugin::initialize()
{
    m_requested = qgetenv( "SIMULIDE_MCP" ) == "1";
    if( m_requested ) setAsideBackup();

    // Plugins are loaded while the main window is still being created
    QTimer::singleShot( 0, this, &McpPlugin::setup );
}

void McpPlugin::terminate()
{
    if( m_server ) m_server->stop();
}

// After a crash SimulIDE asks at startup what to do with the backup, and nobody
// is there to answer. Keep the file under another name, so nothing is lost.
void McpPlugin::setAsideBackup()
{
    QString backup = MainWindow::self()->getConfigPath( "backup.sim2" );
    if( !QFile::exists( backup ) ) return;

    QString stamp = QDateTime::currentDateTime().toString( "yyyyMMdd-HHmmss" );
    QString saved = MainWindow::self()->getConfigPath( "backup-"+stamp+".sim2" );
    if( QFile::rename( backup, saved ) )
        fprintf( stderr, "McpServer: circuit backup kept at %s\n", saved.toLocal8Bit().constData() );
}

void McpPlugin::setup()
{
    if( !MainWindow::self()->isVisible() )
    {
        QTimer::singleShot( 50, this, &McpPlugin::setup );
        return;
    }
    new RemoteServer( this );
    m_server = new McpServer( this );

    if( QToolBar* bar = CircuitWidget::self()->findChild<QToolBar*>( "m_circToolBar" ) )
    {
        m_button = new QAction( QIcon(":/serialport.png"), tr("MCP Server"), this );
        m_button->setCheckable( true );
        connect( m_button, &QAction::triggered, this, &McpPlugin::buttonClicked );

        QAction* before = nullptr;  // Last separator: end of the simulation buttons
        for( QAction* act : bar->actions() ) if( act->isSeparator() ) before = act;
        bar->insertAction( before, m_button );
    }

    bool disabled = qgetenv( "SIMULIDE_MCP" ) == "0";
    bool saved = MainWindow::self()->settings()->value( "mcpServer/enabled", false ).toBool();

    if( m_requested || (saved && !disabled) )
    {
        bool started = startServer();
        if( !started && m_requested )
        {
            // The client would be talking to another instance, or to nobody
            fprintf( stderr, "McpServer: SIMULIDE_MCP=1 but the port is not available, exiting\n" );
            QCoreApplication::exit( 2 );
            return;
        }
    }
    updateButton();
}

bool McpPlugin::startServer()
{
    uint port = qgetenv( "SIMULIDE_MCP_PORT" ).toUInt();
    if( !port ) port = MainWindow::self()->settings()->value( "mcpServer/port", DEFAULT_PORT ).toUInt();
    if( !port || port > 65535 ) port = DEFAULT_PORT;

    return m_server->start( port );
}

void McpPlugin::buttonClicked( bool on )
{
    if( on ){
        if( !startServer() ) CircuitWidget::self()->setMsg( " "+tr("MCP: port not available")+" ", 1 );
    }
    else m_server->stop();

    MainWindow::self()->settings()->setValue( "mcpServer/enabled", m_server->isActive() );
    updateButton();
}

void McpPlugin::updateButton()
{
    if( !m_button ) return;

    bool on = m_server->isActive();
    m_button->setChecked( on );
    m_button->setToolTip( on ? tr("MCP Server: %1").arg( m_server->url() )
                             : tr("MCP Server (off)") );
}
