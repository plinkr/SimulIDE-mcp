/***************************************************************************
 *   SimulIDE 2 remote-control addon.                                      *
 *                                                                         *
 *   License: Apache-2.0, see LICENSES/Apache-2.0.txt                      *
 ***************************************************************************/

#include "firmware.h"

#include <QFile>
#include <QtEndian>

#include "qemudevice.h"

static void checkStm32( const QString& chip, const QString& path )
{
    QFile file( path );
    QByteArray vectors;
    if( file.open( QIODevice::ReadOnly ) ) vectors = file.read( 8 );

    bool valid = vectors.size() == 8;
    if( valid )
    {
        quint32 stack = qFromLittleEndian<quint32>( vectors.constData() );
        quint32 reset = qFromLittleEndian<quint32>( vectors.constData()+4 );
        quint32 start = reset & 0x07FFFFFF;             // Flash is at 0x08000000 and also at 0
        valid = stack > 0x20000000 && stack <= 0x20000000+96*1024 && stack%4 == 0
             && ( reset>>27 ) <= 1 && reset%2 == 1 && start < file.size();
    }
    if( !valid )
        throw QString( "'%1' is not a firmware for %2: a raw binary image linked at 0x08000000 is needed,"
                       " and it must start with the vector table. ELF and HEX files are not accepted, convert"
                       " them with: arm-none-eabi-objcopy -O binary firmware.elf firmware.bin" ).arg( path, chip );
}

static void checkEspressif( const QString& chip, const QString& path )
{
    // Same rules as createArgs() in each device
    bool esp32 = chip == "ESP32";
    const qint64 MB = 1024*1024;
    if( isFullFlashImage( path, esp32 ? 0x1000 : 0, { 2*MB, 4*MB, 8*MB, 16*MB } ) ) return;

    throw QString( "'%1' (%2 bytes) is not a complete flash image for %3: a .bin file of exactly 2, 4, 8 or 16 MB"
                   " is needed, with the bootloader at %4 and the application at 0x10000. Create it with:"
                   " esptool.py --chip %5 merge_bin --fill-flash-size 4MB -o full.bin"
                   " %4 bootloader.bin 0x8000 partitions.bin 0x10000 app.bin" )
            .arg( path ).arg( QFileInfo( path ).size() )
            .arg( chip, esp32 ? "0x1000" : "0x0", chip.toLower().remove( "-" ) );
}

void checkFirmware( const QString& chip, const QString& path )
{
    if( !QFileInfo( path ).isFile() ) throw QString( "file not found: " + path );

    if( chip.startsWith( "STM32" ) ) checkStm32( chip, path );
    else if( chip == "ESP32" || chip == "ESP32-S3" || chip == "ESP32-C3" ) checkEspressif( chip, path );
}
