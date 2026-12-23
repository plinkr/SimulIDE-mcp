/***************************************************************************
 *   SimulIDE 2 remote-control addon.                                      *
 *                                                                         *
 *   License: Apache-2.0, see LICENSES/Apache-2.0.txt                      *
 ***************************************************************************/

#include "propvalue.h"

#include <cmath>

#include <QMap>
#include <QRegularExpression>
#include <QStringList>

#include "comproperty.h"

namespace {

const QMap<QString, int> exponents = {
    { "p", -12 }, { "n", -9 }, { "µ", -6 }, { "m", -3 }, { "", 0 },
    { "k", 3 }, { "M", 6 }, { "G", 9 }, { "T", 12 },
};

struct Unit
{
    QString prefix;
    QString base;
};

// "kΩ" is k + Ω, but "px" or "bits" have no prefix. A prefix alone is valid.
Unit splitUnit( QString unit )
{
    static const QStringList withPrefix = { "", "V", "A", "Ω", "F", "H", "Hz", "s", "N", "Lux", "ºC", "Bd" };

    unit.replace( QChar( 0x2126 ), QChar( 0x03A9 ) );   // Ohm sign -> Omega
    unit.replace( QChar( 0x03BC ), QChar( 0x00B5 ) );   // Greek mu -> micro sign
    unit.replace( QChar( 0x00B0 ), QChar( 0x00BA ) );   // Degree   -> what most properties use
    unit.remove( '_' ).remove( '\\' );
    unit.replace( QRegularExpression( "[Oo]hms?$" ), "Ω" );

    if( withPrefix.contains( unit ) ) return { "", unit };
    QString prefix = unit.left( 1 );
    if( prefix == "u" ) prefix = "µ";
    if( prefix == "K" ) prefix = "k";
    if( exponents.contains( prefix ) && withPrefix.contains( unit.mid( 1 ) ) ) return { prefix, unit.mid( 1 ) };
    return { "", unit };
}

bool isFixed( ComProperty* prop ) { return prop->unit().startsWith( "_" ); } // Can't be shown in other unit

QString example( ComProperty* prop )
{
    Unit unit = splitUnit( prop->unit() );
    if( isFixed( prop ) ) return "'10 " + unit.prefix + unit.base + "'";
    if( unit.base.isEmpty() ) return "'10'";
    if( unit.base == "F" ) return "'100 nF' or '10 µF'";
    if( unit.base == "H" ) return "'10 mH'";
    if( unit.base == "s" ) return "'10 ns'";
    if( unit.base == "V" || unit.base == "A" ) return "'5 " + unit.base + "' or '20 m" + unit.base + "'";
    if( unit.base == "Ω" || unit.base == "Hz" ) return "'4.7 k" + unit.base + "' or '1 M" + unit.base + "'";
    return "'10 " + unit.base + "'";
}

QString normalizeNumber( ComProperty* prop, const QString& text )
{
    auto invalid = [&]( const QString& why )
    {
        return QString( "invalid value '%1' for property '%2': %3. Valid example: %4" )
                .arg( text, prop->name(), why, example( prop ) );
    };
    static const QRegularExpression format( "^([+-]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][+-]?\\d+)?)(\\D.*)?$" );

    QString compact = text;
    compact.remove( QRegularExpression( "\\s", QRegularExpression::UseUnicodePropertiesOption ) );
    QRegularExpressionMatch match = format.match( compact );
    bool ok = false;
    double number = match.captured( 1 ).toDouble( &ok );
    if( !ok || !std::isfinite( number ) ) throw invalid( "it is not a number followed by a unit" );

    Unit given = splitUnit( match.captured( 2 ) );
    Unit own   = splitUnit( prop->unit() );
    if( !given.base.isEmpty() && given.base != own.base )
    {
        // Without a base unit in the property, it can be a plain number or
        // one that was loaded from a file as "1 k"
        bool lost = own.base.isEmpty() && !splitUnit( "k"+given.base ).prefix.isEmpty();
        if( !lost ) throw invalid( own.base.isEmpty() ? QString( "it has no unit" )
                                                      : "the unit must be " + own.base );
    }

    int exponent = exponents.value( given.prefix );
    if( isFixed( prop ) )   // The value is in this unit, prefix included
    {
        if( given.base.isEmpty() )
        {
            if( !given.prefix.isEmpty() && !own.prefix.isEmpty() )
                throw invalid( "write the complete unit" );
        }
        else exponent -= exponents.value( own.prefix );
    }

    double value = QString( "%1e%2" ).arg( match.captured( 1 ) ).arg( exponent ).toDouble( &ok );
    if( !ok ) value = number*std::pow( 10, exponent );      // It already had an exponent

    bool integer = prop->type() == "int" || prop->type() == "uint";
    if( integer )
    {
        if( std::fabs( value-std::round( value ) ) > 1e-9*std::fabs( value ) ) throw invalid( "it must be an integer" );
        if( prop->type() == "uint" && value < 0 ) throw invalid( "it can not be negative" );
        if( std::fabs( value ) > 2147483647 ) throw invalid( "it is too big" );
    }

    if( isFixed( prop ) ) return QString::number( value, integer ? 'f' : 'g', integer ? 0 : 15 ) + " " + prop->unit();

    QString base = own.base.isEmpty() ? given.base : prop->unit().mid( own.prefix.size() );

    // Integers in scripted components can't have decimals or exponents
    if( integer ) return QString::number( value, 'f', 0 ) + " " + base;

    return match.captured( 1 ) + " " + given.prefix + base;
}

} // namespace

bool isNumeric( ComProperty* prop )
{
    return prop->type() == "double" || prop->type() == "int" || prop->type() == "uint";
}

QString baseUnit( ComProperty* prop )
{
    Unit unit = splitUnit( prop->unit() );
    return isFixed( prop ) ? unit.prefix + unit.base : unit.base;
}

QString normalizeValue( ComProperty* prop, const QString& text )
{
    if( isNumeric( prop ) ) return normalizeNumber( prop, text );

    if( prop->type() == "bool" )
    {
        QString value = text.trimmed().toLower();
        if( value != "true" && value != "false" )
            throw QString( "invalid value '%1' for property '%2': it must be 'true' or 'false'" )
                    .arg( text, prop->name() );
        return value;
    }
    if( prop->type() == "enum" )
    {
        QStringList values = prop->unit().split( ";" ).first().split( ",", Qt::SkipEmptyParts ); // As in EnumVal
        if( !values.isEmpty() && !values.contains( text ) )
            throw QString( "invalid value '%1' for property '%2'. Valid values: %3" )
                    .arg( text, prop->name(), values.join( ", " ) );
    }
    return text;
}
