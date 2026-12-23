/***************************************************************************
 *   SimulIDE 2 remote-control addon.                                      *
 *                                                                         *
 *   License: Apache-2.0, see LICENSES/Apache-2.0.txt                      *
 ***************************************************************************/

#pragma once

#include <QJsonObject>

class Component;

// What a character LCD shows: { on, lines }. Throws a QString for other Components.
QJsonObject readTextDisplay( Component* comp );
