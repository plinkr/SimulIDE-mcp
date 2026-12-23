/***************************************************************************
 *   SimulIDE 2 remote-control addon.                                      *
 *                                                                         *
 *   License: Apache-2.0, see LICENSES/Apache-2.0.txt                      *
 ***************************************************************************/

#pragma once

#include <QString>

// The emulators accept any file, and then the simulation just does not advance.
// Throws a QString that explains what is wrong if this chip can't run the file.
void checkFirmware( const QString& chip, const QString& path );
