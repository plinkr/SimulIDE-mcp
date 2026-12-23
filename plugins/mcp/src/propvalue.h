/***************************************************************************
 *   SimulIDE 2 remote-control addon.                                      *
 *                                                                         *
 *   License: Apache-2.0, see LICENSES/Apache-2.0.txt                      *
 ***************************************************************************/

#pragma once

#include <QString>

class ComProperty;

bool isNumeric( ComProperty* prop );

// Unit of ComProperty::getValue(), without prefix: "Ω" for a property shown in kΩ
QString baseUnit( ComProperty* prop );

// Returns text as ComProperty::setValStr() needs it. SimulIDE does not report
// values that it can't understand, it just sets something else: "1k" is 0 and
// "10 uF" is 10 F. Throws a QString if there is any doubt about the meaning.
QString normalizeValue( ComProperty* prop, const QString& text );
