/***************************************************************************
 *   MCP plugin for SimulIDE: lets AI agents drive the simulator.          *
 *                                                                         *
 *   License: AGPL-3.0                                                     *
 ***************************************************************************/

#pragma once

#include <QObject>

#include "appiface.h"

class QAction;
class McpServer;

// The server runs only if the user asks for it:
//   - SIMULIDE_MCP=1 in the environment, or
//   - the "MCP Server" toolbar button, which is remembered between sessions.
// SIMULIDE_MCP=0 keeps it off whatever the saved setting says.
// Port: SIMULIDE_MCP_PORT, or "mcpServer/port" in simulide.ini, or 8723.
class McpPlugin : public QObject, public AppIface
{
    Q_OBJECT
    Q_PLUGIN_METADATA( IID "com.SimulIDE.Plugin.AppIface/1.0" )
    Q_INTERFACES( AppIface )

    public:
        void initialize() override;
        void terminate() override;

    private slots:
        void setup();
        void buttonClicked( bool on );

    private:
        bool startServer();
        void updateButton();
        void setAsideBackup();

        McpServer* m_server = nullptr;
        QAction*   m_button = nullptr;
        bool m_requested = false;   // SIMULIDE_MCP=1
};
