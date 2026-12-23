/***************************************************************************
 *   SimulIDE 2 remote-control addon.                                      *
 *                                                                         *
 *   License: Apache-2.0, see LICENSES/Apache-2.0.txt                      *
 ***************************************************************************/

#include "textdisplay.h"

#include <QJsonArray>

#include "hd44780_base.h"

namespace {

// Same characters as font2.png
QChar toUnicode( int code )
{
    static const QMap<int, QChar> special = {
        { 0x5C, u'¥' }, { 0x7E, u'→' }, { 0x7F, u'←' }, { 0xA5, u'·' }, { 0xB0, u'-' }, { 0xDF, u'°' },
        { 0xE0, u'α' }, { 0xE1, u'ä' }, { 0xE2, u'β' }, { 0xE4, u'µ' }, { 0xE8, u'√' }, { 0xEE, u'ñ' },
        { 0xEF, u'ö' }, { 0xF4, u'Ω' }, { 0xF5, u'ü' }, { 0xF6, u'Σ' }, { 0xF7, u'π' }, { 0xFD, u'÷' },
        { 0xFF, u'█' },
    };
    if( special.contains( code ) ) return special.value( code );
    if( code < 8 )     return u'□';     // Drawn by the program
    if( code < 0x20 )  return u' ';
    if( code < 0x7F )  return QChar( code );
    if( code <= 0xA0 ) return u' ';
    return u'�';                        // Japanese
}

// The memory is protected, but a derived class can name it
class LcdMemory : public Hd44780_Base
{
    public:
        static QJsonObject read( Hd44780_Base* lcd )
        {
            const int (&ram)[80] = lcd->*( &LcdMemory::m_DDram );
            int lineLength = lcd->*( &LcdMemory::m_lineLength );
            int shift      = lcd->*( &LcdMemory::m_shiftPos );
            bool on        = lcd->*( &LcdMemory::m_dispOn );

            QJsonArray lines;
            for( int row=0; row<lcd->rows(); ++row )
            {
                QString line;
                for( int col=0; col<lcd->cols(); ++col )    // As in Hd44780_Base::paint()
                {
                    int pos   = row < 2 ? row*40+col : (row-2)*40+20+col;
                    int start = lineLength == 40 && pos >= 40 ? 40 : 0;
                    pos = start + ( pos-start+shift )%lineLength;
                    line.append( on ? toUnicode( ram[pos] ) : QChar( ' ' ) );
                }
                lines.append( line );
            }
            return QJsonObject{ { "on", on }, { "lines", lines } };
        }
};

} // namespace

QJsonObject readTextDisplay( Component* comp )
{
    if( comp->itemType() != "Hd44780" && comp->itemType() != "Aip31068_i2c" )
        throw QString( "'%1' is not a text display (Hd44780 or Aip31068_i2c). Use screenshot for graphic displays" )
                .arg( comp->getUid() );
    return LcdMemory::read( static_cast<Hd44780_Base*>( comp ) );
}
