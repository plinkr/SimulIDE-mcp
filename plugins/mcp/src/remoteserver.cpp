/***************************************************************************
 *   SimulIDE 2 remote-control addon.                                      *
 *                                                                         *
 *   Everything runs in the GUI thread, so all calls are safe to make      *
 *   on the Circuit/Simulator singletons.                                  *
 *                                                                         *
 *   From https://github.com/JamesClarke7283/simulide2-mcp-server          *
 *   License: Apache-2.0, see LICENSES/Apache-2.0.txt                      *
 *   Changed for this fork: ported to SimulIDE 2.1 as a plugin.            *
 ***************************************************************************/

#include "remoteserver.h"
#include "exactrun.h"
#include "firmware.h"
#include "propvalue.h"
#include "textdisplay.h"

#include <QJsonDocument>
#include <QJsonArray>
#include <QCoreApplication>
#include <QApplication>
#include <QDialog>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QMessageBox>
#include <QTimer>
#include <QTreeWidgetItemIterator>
#include <QImage>
#include <QPainter>
#include <QBuffer>
#include <QClipboard>
#include <QTextEdit>
#include <QRegularExpression>

#include "circuitwidget.h"
#include "circuitview.h"
#include "circuit.h"
#include "mainwindow.h"
#include "simulator.h"
#include "component.h"
#include "connector.h"
#include "connectorline.h"
#include "pin.h"
#include "iopin.h"
#include "comproperty.h"
#include "componentlist.h"
#include "treeitem.h"
#include "mcu.h"
#include "qemudevice.h"
#include "push_base.h"
#include "switch.h"
#include "serialterm.h"
#include "serialport.h"

#include <QAbstractButton>
#include <QGraphicsProxyWidget>
#include <QEventLoop>
#include <QElapsedTimer>
#include <QThread>

#include "editorwindow.h"
#include "codeeditor.h"
#include "basedebugger.h"
#include "e_mcu.h"
#include "cpu8bits.h"

RemoteServer* RemoteServer::m_pSelf = nullptr;

RemoteServer::RemoteServer( QObject* parent )
    : QObject( parent )
    , m_exactRun( nullptr )
{
    m_pSelf = this;
}

RemoteServer::~RemoteServer() { m_pSelf = nullptr; }

QJsonObject RemoteServer::dispatch( const QJsonObject& req )
{
    static const QMap<QString, QJsonObject(RemoteServer::*)( const QJsonObject& )> handlers = {
        { "ping",               &RemoteServer::cmdPing },
        { "circuit.new",        &RemoteServer::cmdCircuitNew },
        { "circuit.open",       &RemoteServer::cmdCircuitOpen },
        { "circuit.save",       &RemoteServer::cmdCircuitSave },
        { "circuit.xml",        &RemoteServer::cmdCircuitXml },
        { "circuit.components", &RemoteServer::cmdCircuitComponents },
        { "circuit.wires",      &RemoteServer::cmdCircuitWires },
        { "library.list",       &RemoteServer::cmdLibraryList },
        { "comp.add",           &RemoteServer::cmdCompAdd },
        { "comp.remove",        &RemoteServer::cmdCompRemove },
        { "comp.set_prop",      &RemoteServer::cmdCompSetProp },
        { "comp.get_prop",      &RemoteServer::cmdCompGetProp },
        { "comp.props",         &RemoteServer::cmdCompProps },
        { "comp.move",          &RemoteServer::cmdCompMove },
        { "comp.rotate",        &RemoteServer::cmdCompRotate },
        { "comp.flip",          &RemoteServer::cmdCompFlip },
        { "comp.pins",          &RemoteServer::cmdCompPins },
        { "wire.add",           &RemoteServer::cmdWireAdd },
        { "wire.remove",        &RemoteServer::cmdWireRemove },
        { "sim.power",          &RemoteServer::cmdSimPower },
        { "sim.pause",          &RemoteServer::cmdSimPause },
        { "sim.state",          &RemoteServer::cmdSimState },
        { "sim.set_speed",      &RemoteServer::cmdSimSetSpeed },
        { "pin.voltage",        &RemoteServer::cmdPinVoltage },
        { "pin.state",          &RemoteServer::cmdPinState },
        { "mcu.load",           &RemoteServer::cmdMcuLoad },
        { "input.press",        &RemoteServer::cmdInputPress },
        { "input.release",      &RemoteServer::cmdInputRelease },
        { "input.set",          &RemoteServer::cmdInputSet },
        { "serialterm.send",    &RemoteServer::cmdSerialSend },
        { "serialterm.read",    &RemoteServer::cmdSerialRead },
        { "serialport.open",    &RemoteServer::cmdSerialPortOpen },
        { "display.read",       &RemoteServer::cmdDisplayRead },
        { "input.key",          &RemoteServer::cmdInputKey },
        { "view.screenshot",    &RemoteServer::cmdViewScreenshot },
        { "view.zoom_fit",      &RemoteServer::cmdViewZoomFit },
        { "app.screenshot",     &RemoteServer::cmdAppScreenshot },
        { "undo",               &RemoteServer::cmdUndo },
        { "redo",               &RemoteServer::cmdRedo },
        { "app.quit",           &RemoteServer::cmdAppQuit },
        // Analysis (v2)
        { "sim.display",        &RemoteServer::cmdSimDisplay },
        { "sim.run_for",        &RemoteServer::cmdSimRunFor },
        { "circuit.nets",       &RemoteServer::cmdCircuitNets },
        { "pin.current",        &RemoteServer::cmdPinCurrent },
        { "pin.bus",            &RemoteServer::cmdPinBus },
        { "pin.waveform",       &RemoteServer::cmdPinWaveform },
        // Debugging (v2)
        { "debug.start",        &RemoteServer::cmdDebugStart },
        { "debug.stop",         &RemoteServer::cmdDebugStop },
        { "debug.step",         &RemoteServer::cmdDebugStep },
        { "debug.run",          &RemoteServer::cmdDebugRun },
        { "debug.pause",        &RemoteServer::cmdDebugPause },
        { "debug.state",        &RemoteServer::cmdDebugState },
        { "debug.breakpoints",  &RemoteServer::cmdDebugBreak },
        { "mcu.ram_read",       &RemoteServer::cmdMcuRamRead },
        { "mcu.ram_write",      &RemoteServer::cmdMcuRamWrite },
        // Editing (v2)
        { "comp.duplicate",     &RemoteServer::cmdCompDuplicate },
        { "circuit.import",     &RemoteServer::cmdCircuitImport },
        { "wire.set_points",    &RemoteServer::cmdWireSetPoints },
        { "wire.set_bus",       &RemoteServer::cmdWireSetBus },
        { "circuit.settings",   &RemoteServer::cmdCircuitSettings },
        { "view.zoom_comp",     &RemoteServer::cmdViewZoomComp },
    };

    QJsonObject result;
    QString cmd = req.value( "cmd" ).toString();
    auto it = handlers.constFind( cmd );

    try {
        if( it == handlers.constEnd() ) throw QString( "unknown command: '%1'" ).arg( cmd );
        result = (this->*(it.value()))( req.value( "args" ).toObject() );
    }
    catch( const QString& err )
    {
        return QJsonObject{ { "ok", false }, { "error", err } };
    }
    catch( ... )
    {
        return QJsonObject{ { "ok", false }, { "error", "internal error" } };
    }
    return QJsonObject{ { "ok", true }, { "result", result } };
}

QJsonObject RemoteServer::call( const QString& cmd, const QJsonObject& args )
{
    if( QWidget* open = QApplication::activeModalWidget() )
        throw QString( "SimulIDE is waiting for the user in a dialog: '%1'" ).arg( open->windowTitle() );

    // A dialog opened by the command itself would block it forever, since nobody
    // is there to answer. Dismiss it and give its text to the client.
    QStringList dialogs;
    QTimer watch;
    connect( &watch, &QTimer::timeout, [&dialogs]()
    {
        QDialog* dialog = qobject_cast<QDialog*>( QApplication::activeModalWidget() );
        if( !dialog ) return;
        QMessageBox* box = qobject_cast<QMessageBox*>( dialog );
        dialogs.append( box ? box->text().trimmed() : dialog->windowTitle() );
        dialog->reject();
    } );
    watch.start( 200 );

    QJsonObject resp = dispatch( QJsonObject{ { "cmd", cmd }, { "args", args } } );
    if( !resp.value( "ok" ).toBool() )
    {
        QString error = resp.value( "error" ).toString( "unknown error" );
        if( !dialogs.isEmpty() ) error += " (" + dialogs.join( "; " ) + ")";
        throw error;
    }
    QJsonObject result = resp.value( "result" ).toObject();
    if( !dialogs.isEmpty() ) result["dialogs"] = QJsonArray::fromStringList( dialogs );
    return result;
}

// ---------------------------------------------------------------------------
// Helpers

Component* RemoteServer::getComp( const QJsonObject& args )
{
    QString id = args.value( "id" ).toString();
    if( id.isEmpty() ) throw QString( "missing 'id' argument" );
    Component* comp = Circuit::self()->getCompById( id );
    if( !comp ) throw QString( "component not found: '%1'" ).arg( id );
    return comp;
}

Pin* RemoteServer::getPinArg( const QJsonObject& args, const char* key )
{
    QString id = args.value( key ).toString();
    if( id.isEmpty() ) throw QString( "missing '%1' argument" ).arg( key );
    return findPin( id );
}

Pin* RemoteServer::findPin( const QString& id )
{
    Pin* pin = Circuit::self()->getPin( id );      // registry: works for all pin types
    if( !pin ) pin = Circuit::self()->findPin( id ); // fallback: split comp-pin lookup
    if( pin ) return pin;

    int dash = id.lastIndexOf( '-' );
    Component* comp = Circuit::self()->getCompById( id.left( dash ) );
    if( !comp ) throw QString( "pin not found: '%1' (no such component)" ).arg( id );

    // Port pins are called PORTB1, but the package shows B1, old circuits
    // use PB1 and PIC datasheets RB1
    QString name = id.mid( dash+1 );
    bool isMcu = dynamic_cast<Mcu*>( comp );
    QStringList available;
    for( Pin* p : comp->getPins() )
    {
        if( !p ) continue;
        QString shortId = p->pinId().mid( comp->getUid().size() );  // A few have no dash: Aip31068_i2c-1PinSDA
        if( shortId.startsWith( '-' ) ) shortId.remove( 0, 1 );
        if( shortId == name ) return p;

        QString label = p->getLabelText().trimmed();
        if( !label.isEmpty() )
        {
            if( !label.compare( name, Qt::CaseInsensitive ) ) return p;
            if( isMcu && ( !("P"+label).compare( name, Qt::CaseInsensitive )
                        || !("R"+label).compare( name, Qt::CaseInsensitive ) ) ) return p;
        }
        available.append( shortId );
    }
    throw QString( "pin not found: '%1'. Pins of this component: %2" ).arg( id, available.join( ", " ) );
}

void RemoteServer::requireStopped()
{
    if( Simulator::self() && Simulator::self()->isRunning() )
        throw QString( "simulation is running; power it off first with set_power {on: false}" );
}

static bool isChip( Component* comp )
{
    return dynamic_cast<Mcu*>( comp ) || dynamic_cast<QemuDevice*>( comp );
}

// Development boards are subcircuits, with the chip inside. It is the main
// Component of the board: SimulIDE shows its menu and saves its properties.
static Component* boardChip( Component* board )
{
    for( QGraphicsItem* item : board->childItems() )
    {
        Component* comp = dynamic_cast<Component*>( item );
        if( comp && comp->isMainComp() && isChip( comp ) ) return comp;
    }
    return nullptr;
}

// SimulIDE forgets that a button is pressed when it starts the simulation
static void requireStarted()
{
    if( !Simulator::self()->isRunning() )
        throw QString( "the simulation is off, so pressing would do nothing. Start it first, for example with"
                       " sim_run_for {ps: 0}" );
}

static ComProperty* findProp( Component* comp, const QString& name )
{
    ComProperty* found = nullptr;
    for( const propGroup& group : *comp->properties() )
        for( ComProperty* p : group.propList )
            if( p->name() == name ) found = p;      // The last one is the one that setPropStr() uses
    return found;
}

// The Component that has this property: itself or the chip of a board
static Component* propOwner( Component* comp, const QString& name )
{
    if( findProp( comp, name ) ) return comp;
    Component* chip = boardChip( comp );
    return chip && findProp( chip, name ) ? chip : comp;
}

// Properties of the chip that belong to a board. The others are about how it is drawn.
static QList<ComProperty*> chipProps( Component* board )
{
    QList<ComProperty*> props;
    if( Component* chip = boardChip( board ) )
        for( const propGroup& group : *chip->properties() )
            for( ComProperty* p : group.propList )
                if( !( group.flags & ( groupHidden | groupNoCopy ) ) && !( p->flags() & propHidden )
                 && !p->name().isEmpty() && !findProp( board, p->name() ) ) props.append( p );
    return props;
}

static QString unknownProp( Component* comp, const QString& name )
{
    QStringList names;
    for( const propGroup& group : *comp->properties() )
        for( ComProperty* p : group.propList )
            if( !( group.flags & groupHidden ) && !( p->flags() & propHidden ) && !p->name().isEmpty() )
                names.append( p->name() );
    for( ComProperty* p : chipProps( comp ) ) names.append( p->name() );
    return QString( "%1 has no property '%2'. Properties of this component: %3" )
            .arg( comp->getUid(), name, names.join( ", " ) );
}

static QJsonObject propToJson( Component* comp, const QString& name )
{
    ComProperty* prop = findProp( propOwner( comp, name ), name );
    if( !prop ) throw unknownProp( comp, name );

    QJsonObject res{ { "value", prop->getValStr() } };
    if( isNumeric( prop ) )
    {
        res["base_value"] = prop->getValue();
        res["base_unit"]  = baseUnit( prop );
    }
    return res;
}

static QJsonObject setProp( Component* comp, const QString& name, const QJsonValue& value )
{
    if( !value.isString() && !value.isDouble() && !value.isBool() )
        throw QString( "the value of property '%1' must be a string" ).arg( name );
    QString text = value.toVariant().toString();

    Component* owner = propOwner( comp, name );
    ComProperty* prop = findProp( owner, name );
    if( !prop )
    {
        // Some components still accept old names, but they don't understand units
        bool old = ( text == "true" || text == "false" ) && comp->setPropStr( name, text );
        if( !old ) throw unknownProp( comp, name );
        return QJsonObject{ { "value", text } };
    }
    text = normalizeValue( prop, text );

    QemuDevice* dev = dynamic_cast<QemuDevice*>( owner );
    if( dev && name == "Program" && !text.isEmpty() && !text.startsWith( ":/" ) )
        checkFirmware( dev->name(), QFileInfo( Circuit::self()->getFilePath() ).absoluteDir().absoluteFilePath( text ) );

    if( !owner->setPropStr( name, text ) )
        throw QString( "property '%1' of %2 can not be changed" ).arg( name, comp->getUid() );
    return propToJson( comp, name );
}

// Clearing the circuit pops a modal "save changes?" dialog when the title has
// the modified marker '*'; that would hang the remote call. Clear the marker
// first so the GUI proceeds without user interaction.
void RemoteServer::suppressModifiedDialog()
{
    QString title = MainWindow::self()->windowTitle();
    if( title.endsWith( "*" ) ) MainWindow::self()->setWindowTitle( title.chopped( 1 ) );
}

QJsonObject RemoteServer::compToJson( Component* comp )
{
    return QJsonObject{
        { "id",    comp->getUid() },
        { "type",  comp->itemType() },
        { "label", comp->idLabel() },
        { "x",     comp->pos().x() },
        { "y",     comp->pos().y() },
        { "rotation", comp->getAngle() },
        { "hflip", comp->hflip() },
        { "vflip", comp->vflip() },
    };
}

// ---------------------------------------------------------------------------
// Commands

QJsonObject RemoteServer::cmdPing( const QJsonObject& )
{
    return QJsonObject{
        { "app",     "SimulIDE" },
        { "version", QCoreApplication::applicationVersion() },
        { "mcp_version", MCP_VERSION },
        { "pid",     QCoreApplication::applicationPid() },
        { "circuit", Circuit::self() ? Circuit::self()->getFilePath() : "" },
    };
}

QJsonObject RemoteServer::cmdCircuitNew( const QJsonObject& args )
{
    // newCircuit()/loadCirc() power off themselves; no requireStopped here.
    if( args.value( "save_first" ).toBool( false ) ) cmdCircuitSave( args );
    suppressModifiedDialog();
    CircuitWidget::self()->newCircuit();
    return QJsonObject{ { "done", true } };
}

QJsonObject RemoteServer::cmdCircuitOpen( const QJsonObject& args )
{
    QString path = args.value( "path" ).toString();
    if( path.isEmpty() ) throw QString( "missing 'path' argument" );
    if( !QFile::exists( path ) ) throw QString( "file not found: " + path );
    if( args.value( "save_first" ).toBool( false ) ) cmdCircuitSave( args );
    suppressModifiedDialog();
    CircuitWidget::self()->loadCirc( path );
    return QJsonObject{ { "path", Circuit::self()->getFilePath() } };
}

static void setFirmware( Component* chip, const QString& path )
{
    if( QemuDevice* dev = dynamic_cast<QemuDevice*>( chip ) ) dev->setFirmware( path );
    else dynamic_cast<Mcu*>( chip )->load( path );
}

// Firmware paths are relative to the folder of the circuit, but SimulIDE does
// not update them when it changes: the firmware would be lost in the saved file.
void RemoteServer::setCircuitPath( const QString& path )
{
    Circuit* circ = Circuit::self();
    QDir from = QFileInfo( circ->getFilePath() ).absoluteDir();
    QDir to   = QFileInfo( path ).absoluteDir();

    QMap<Component*, QString> firmware;
    if( from != to )
        for( Component* comp : *circ->compList() )
        {
            Component* chip = isChip( comp ) ? comp : boardChip( comp );
            if( !chip ) continue;

            Mcu* mcu = dynamic_cast<Mcu*>( chip );
            if( mcu && mcu->savePGM() ) continue;               // The program is in the circuit
            QString file = mcu ? mcu->program() : dynamic_cast<QemuDevice*>( chip )->firmware();
            if( file.isEmpty() || file.startsWith( ":/" ) ) continue;

            file = QDir::cleanPath( from.absoluteFilePath( file ) );
            if( QFileInfo::exists( file ) ) firmware[chip] = file;
        }
    if( !firmware.isEmpty() ) requireStopped();                 // It is loaded again

    circ->setFilePath( path );
    for( auto it = firmware.constBegin(); it != firmware.constEnd(); ++it ) setFirmware( it.key(), it.value() );
}

QJsonObject RemoteServer::cmdCircuitSave( const QJsonObject& args )
{
    QString path = args.value( "path" ).toString();
    if( path.isEmpty() ) path = Circuit::self()->getFilePath();
    if( path.isEmpty() ) throw QString( "no file path; pass 'path' (circuit was never saved)" );
    if( !path.endsWith( ".sim2" ) ) path += ".sim2";

    QString oldPath = Circuit::self()->getFilePath();
    setCircuitPath( path );
    if( !Circuit::self()->saveCircuit( path ) )
    {
        setCircuitPath( oldPath );
        throw QString( "failed to save: " + path );
    }
    return QJsonObject{ { "path", path } };
}

QJsonObject RemoteServer::cmdCircuitXml( const QJsonObject& )
{
    return QJsonObject{ { "xml", Circuit::self()->circuitToString() } };
}

QJsonObject RemoteServer::cmdCircuitComponents( const QJsonObject& )
{
    QJsonArray list;
    for( Component* comp : *Circuit::self()->compList() )
        list.append( compToJson( comp ) );
    return QJsonObject{ { "components", list } };
}

QJsonObject RemoteServer::cmdCircuitWires( const QJsonObject& )
{
    QJsonArray list;
    for( Connector* conn : *Circuit::self()->conList() )
    {
        list.append( QJsonObject{
            { "id",     conn->getUid() },
            { "start",  conn->startPinId() },
            { "end",    conn->endPinId() },
            { "points", QJsonArray::fromStringList( conn->pointList() ) },
        } );
    }
    return QJsonObject{ { "wires", list } };
}

QJsonObject RemoteServer::cmdLibraryList( const QJsonObject& args )
{
    QString filter = args.value( "filter" ).toString();
    QJsonArray list;
    for( QTreeWidgetItemIterator it( ComponentList::self() ); *it; ++it )
    {
        TreeItem* item = static_cast<TreeItem*>( *it );
        if( item->childCount() || !item->parent() ) continue;   // Category

        QString category = item->parent()->text( 0 );
        if( !item->name().contains( filter, Qt::CaseInsensitive )
         && !category.contains( filter, Qt::CaseInsensitive ) ) continue;

        list.append( QJsonObject{
            { "name",     item->name() },
            { "category", category },
            { "type",     item->compType() },
        } );
    }
    return QJsonObject{ { "library", list } };
}

QJsonObject RemoteServer::cmdCompAdd( const QJsonObject& args )
{
    requireStopped();
    QString type = args.value( "type" ).toString();
    if( type.isEmpty() ) throw QString( "missing 'type' argument" );
    QString name = args.value( "name" ).toString();
    if( name.isEmpty() ) name = type;
    if( args.contains( "props" ) && !args.value( "props" ).isObject() )
        throw QString( "'props' must be an object, like {\"Resistance\": \"4.7 kΩ\"}" );
    int x = args.value( "x" ).toInt( 0 );
    int y = args.value( "y" ).toInt( 0 );

    Component* comp = Circuit::self()->createComponent( type, name, QPoint( x, y ) );
    if( !comp ) throw QString( "failed to create component of type '%1'" ).arg( type );

    QStringList errors;
    QJsonObject values;
    QJsonObject props = args.value( "props" ).toObject();
    for( auto it = props.constBegin(); it != props.constEnd(); ++it )
    {
        try { values[it.key()] = setProp( comp, it.key(), it.value() ); }
        catch( const QString& error ) { errors.append( error ); }
    }
    if( !errors.isEmpty() )     // Leave everything as it was: the client would not notice a wrong component
    {
        Circuit* circ = Circuit::self();
        circ->beginUndoStep();
        circ->removeComp( comp );
        circ->endUndoStep();
        circ->removeLastUndo();  // Removed
        circ->removeLastUndo();  // Created
        throw QString( "component not created: " + errors.join( "; " ) );
    }
    QJsonObject res = compToJson( comp );
    if( !values.isEmpty() ) res["props"] = values;
    return res;
}

QJsonObject RemoteServer::cmdCompRemove( const QJsonObject& args )
{
    requireStopped();
    Component* comp = getComp( args );
    Circuit::self()->beginUndoStep();
    Circuit::self()->removeComp( comp );
    Circuit::self()->endUndoStep();
    return QJsonObject{ { "done", true } };
}

QJsonObject RemoteServer::cmdCompSetProp( const QJsonObject& args )
{
    Component* comp = getComp( args );
    QString prop = args.value( "prop" ).toString();
    if( prop.isEmpty() ) throw QString( "missing 'prop' argument" );
    if( !args.contains( "value" ) ) throw QString( "missing 'value' argument" );

    QJsonObject res = setProp( comp, prop, args.value( "value" ) );
    res["id"]   = comp->getUid();
    res["prop"] = prop;
    return res;
}

QJsonObject RemoteServer::cmdCompGetProp( const QJsonObject& args )
{
    Component* comp = getComp( args );
    QString prop = args.value( "prop" ).toString();
    if( prop.isEmpty() ) throw QString( "missing 'prop' argument" );
    QJsonObject res = propToJson( comp, prop );
    res["id"]   = comp->getUid();
    res["prop"] = prop;
    return res;
}

QJsonObject RemoteServer::cmdCompProps( const QJsonObject& args )
{
    Component* comp = getComp( args );
    QJsonObject props;
    for( const propGroup& group : *comp->properties() )
        for( ComProperty* p : group.propList )
            if( !p->name().isEmpty() ) props[p->name()] = p->getValStr();   // Not the separators
    for( ComProperty* p : chipProps( comp ) ) props[p->name()] = p->getValStr();
    return QJsonObject{ { "id", comp->getUid() }, { "props", props } };
}

QJsonObject RemoteServer::cmdCompMove( const QJsonObject& args )
{
    Component* comp = getComp( args );
    double x = args.value( "x" ).toDouble();
    double y = args.value( "y" ).toDouble();
    comp->moveTo( QPointF( x, y ) );
    return compToJson( comp );
}

QJsonObject RemoteServer::cmdCompRotate( const QJsonObject& args )
{
    Component* comp = getComp( args );
    comp->setAngle( args.value( "angle" ).toDouble() );
    return compToJson( comp );
}

QJsonObject RemoteServer::cmdCompFlip( const QJsonObject& args )
{
    Component* comp = getComp( args );
    if( args.contains( "h" ) ) comp->setHflip( args.value( "h" ).toInt() );
    if( args.contains( "v" ) ) comp->setVflip( args.value( "v" ).toInt() );
    return compToJson( comp );
}

// Not the one of McuPin: it raises interrupts, and crashes if the MCU was never powered on
static bool inputState( IoPin* pin ) { return pin->IoPin::getInpState(); }

QJsonObject RemoteServer::cmdCompPins( const QJsonObject& args )
{
    Component* comp = getComp( args );
    QJsonArray pins;
    for( Pin* pin : comp->getPins() )
    {
        if( !pin ) continue;
        QJsonObject pj{
            { "pin",       pin->pinId() },
            { "voltage",   pin->getVoltage() },
            { "connected", pin->connector() != nullptr },
            { "label",     pin->getLabelText().trimmed() },
        };
        if( IoPin* io = dynamic_cast<IoPin*>( pin ) )   // v2: logic states for IO pins
        {
            pj["input_state"]  = inputState( io );
            pj["output_state"] = io->getOutState();
        }
        pins.append( pj );
    }
    return QJsonObject{ { "id", comp->getUid() }, { "pins", pins } };
}

// Same as clicking on a wire: adds a Node there. If a wire is being drawn it
// ends in the Node, otherwise a new one starts from it.
static bool joinWire( Connector* conn )
{
    ConnectorLine* longest = nullptr;
    int size = -1;
    for( ConnectorLine* line : *conn->lineList() )
    {
        int s = qMax( qAbs( line->dx() ), qAbs( line->dy() ) );
        if( s > size ){ longest = line; size = s; }
    }
    if( !longest ) return false;

    const int grid = 8;
    QPoint middle = longest->p1() + QPoint( longest->dx()/2/grid*grid, longest->dy()/2/grid*grid );
    return longest->connectToWire( middle );
}

QJsonObject RemoteServer::cmdWireAdd( const QJsonObject& args )
{
    requireStopped();
    Pin* start = getPinArg( args, "start" );
    Pin* end   = getPinArg( args, "end" );
    if( start == end ) throw QString( "start and end are the same pin" );
    if( start->connector() && start->connector() == end->connector() )
        throw QString( "these pins are already connected by %1" ).arg( start->connector()->getUid() );

    // A pin holds one wire. To add another, join the existing one in a Node
    Circuit* circ = Circuit::self();
    bool ok = true;
    if( start->connector() ) ok = joinWire( start->connector() );
    else                     circ->newconnector( start, true );

    if( ok ){
        if( end->connector() ) ok = joinWire( end->connector() );
        else                   circ->closeconnector( end, true );
    }
    if( !ok )
    {
        circ->deleteNewConnector();
        throw QString( "connection failed" );
    }
    Connector* conn = circ->getNewConnector();
    return QJsonObject{ { "id", conn->getUid() },
                        { "start", conn->startPinId() },
                        { "end",   conn->endPinId() } };
}

QJsonObject RemoteServer::cmdWireRemove( const QJsonObject& args )
{
    requireStopped();
    QString id = args.value( "id" ).toString();
    for( Connector* conn : *Circuit::self()->conList() )
        if( conn->getUid() == id )
        {
            Circuit::self()->beginUndoStep();
            Circuit::self()->removeConnector( conn );
            Circuit::self()->endUndoStep();
            return QJsonObject{ { "done", true } };
        }
    throw QString( "wire not found: '%1'" ).arg( id );
}

QJsonObject RemoteServer::cmdSimPower( const QJsonObject& args )
{
    bool on = args.value( "on" ).toBool( true );
    if( !on ) CircuitWidget::self()->powerCircOff();
    else if( Simulator::self()->isPaused() ) Simulator::self()->resumeSim();
    else if( !Simulator::self()->isRunning() ) CircuitWidget::self()->powerCircOn();
    return cmdSimState( QJsonObject() );
}

QJsonObject RemoteServer::cmdSimPause( const QJsonObject& args )
{
    bool pause = args.value( "on" ).toBool( true );
    Simulator* sim = Simulator::self();
    if( !pause ) sim->resumeSim();
    else if( sim->isRunning() && !sim->isPaused() ) runForPs( 0, 10000 ); // Pause with everything solved
    return cmdSimState( QJsonObject() );
}

QJsonObject RemoteServer::cmdSimState( const QJsonObject& )
{
    Simulator* sim = Simulator::self();
    static const QMap<int, QString> stateNames = {
        { SIM_STOPPED, "stopped" }, { SIM_ERROR,   "error" },
        { SIM_STARTING,"starting" },{ SIM_PAUSED,  "paused" },
        { SIM_WAITING, "waiting" }, { SIM_RUNNING, "running" },
        { SIM_DEBUG,   "debug" },
    };
    return QJsonObject{
        { "running",    sim->isRunning() },
        { "paused",     sim->isPaused() },
        { "state",      stateNames.value( (int)sim->simState(), "unknown" ) },
        { "time_ps",    QString::number( sim->circTime() ) },   // u64 as string: JSON doubles lose precision
        { "ps_per_sec", QString::number( sim->psPerSec() ) },
        { "real_speed", sim->realSpeed() },
    };
}

QJsonObject RemoteServer::cmdSimSetSpeed( const QJsonObject& args )
{
    double ps = args.value( "ps_per_sec" ).toDouble( 1e12 );
    Simulator::self()->setPsPerSec( (uint64_t)ps );
    return cmdSimState( QJsonObject() );
}

QJsonObject RemoteServer::cmdPinVoltage( const QJsonObject& args )
{
    Pin* pin = getPinArg( args, "pin" );
    return QJsonObject{ { "pin", pin->pinId() }, { "voltage", pin->getVoltage() } };
}

QJsonObject RemoteServer::cmdPinState( const QJsonObject& args )
{
    Pin* pin = getPinArg( args, "pin" );
    QJsonObject res{ { "pin", pin->pinId() }, { "voltage", pin->getVoltage() } };
    if( IoPin* io = dynamic_cast<IoPin*>( pin ) )
    {
        res["input_state"]  = inputState( io );
        res["output_state"] = io->getOutState();
    }
    return res;
}

QJsonObject RemoteServer::cmdMcuLoad( const QJsonObject& args )
{
    requireStopped();
    Component* comp = getComp( args );
    QString path = args.value( "path" ).toString();
    if( path.isEmpty() ) throw QString( "missing 'path' argument" );
    if( !QFileInfo( path ).isFile() ) throw QString( "file not found: " + path );

    Component* chip = isChip( comp ) ? comp : boardChip( comp );
    if( !chip ) throw QString( "component '%1' is not an MCU, or a board with one" ).arg( comp->getUid() );

    if( QemuDevice* dev = dynamic_cast<QemuDevice*>( chip ) )   // STM32, ESP32...
    {
        checkFirmware( dev->name(), path );
        dev->setFirmware( path );
        return QJsonObject{ { "id", comp->getUid() }, { "program", dev->firmware() } };
    }
    Mcu* mcu = dynamic_cast<Mcu*>( chip );
    if( !mcu->load( path ) ) throw QString( "failed to load firmware: " + path );
    return QJsonObject{ { "id", comp->getUid() }, { "program", mcu->program() } };
}

QJsonObject RemoteServer::cmdInputPress( const QJsonObject& args )
{
    Component* comp = getComp( args );
    PushBase* pb = dynamic_cast<PushBase*>( comp );
    if( !pb ) throw QString( "component '%1' is not a push button" ).arg( comp->getUid() );
    requireStarted();
    pb->onbuttonPressed();
    return QJsonObject{ { "done", true } };
}

QJsonObject RemoteServer::cmdInputRelease( const QJsonObject& args )
{
    Component* comp = getComp( args );
    PushBase* pb = dynamic_cast<PushBase*>( comp );
    if( !pb ) throw QString( "component '%1' is not a push button" ).arg( comp->getUid() );
    pb->onbuttonReleased();
    return QJsonObject{ { "done", true } };
}

QJsonObject RemoteServer::cmdInputSet( const QJsonObject& args )
{
    Component* comp = getComp( args );
    Switch* sw = dynamic_cast<Switch*>( comp );
    if( !sw ) throw QString( "component '%1' is not a switch" ).arg( comp->getUid() );
    sw->setChecked( args.value( "on" ).toBool( true ) );
    return QJsonObject{ { "id", comp->getUid() }, { "on", sw->checked() } };
}

QJsonObject RemoteServer::cmdSerialSend( const QJsonObject& args )
{
    Component* comp = getComp( args );
    SerialTerm* st = dynamic_cast<SerialTerm*>( comp );
    if( !st ) throw QString( "component '%1' is not a SerialTerm" ).arg( comp->getUid() );
    QString text = args.value( "text" ).toString();
    st->sendByteArray( text.toUtf8() );
    return QJsonObject{ { "id", comp->getUid() }, { "sent", text.size() } };
}

QJsonObject RemoteServer::cmdSerialRead( const QJsonObject& args )
{
    Component* comp = getComp( args );
    SerialTerm* st = dynamic_cast<SerialTerm*>( comp );
    if( !st ) throw QString( "component '%1' is not a SerialTerm" ).arg( comp->getUid() );

    // The text is only in its Terminal, a dialog that can be hidden. The last one with this title is the good
    // one: the others are from deleted Components.
    QDialog* terminal = nullptr;
    for( QDialog* dialog : MainWindow::self()->findChildren<QDialog*>( QString(), Qt::FindDirectChildrenOnly ) )
        if( dialog->inherits( "Terminal" ) && dialog->windowTitle() == st->idLabel() ) terminal = dialog;
    QTextEdit* received = terminal ? terminal->findChild<QTextEdit*>( "dataTextEdit" ) : nullptr;
    if( !received ) throw QString( "terminal of '%1' not found" ).arg( comp->getUid() );

    QString text = received->toPlainText();
    if( args.value( "clear" ).toBool( false ) ) received->clear();
    return QJsonObject{ { "id", comp->getUid() }, { "text", text } };
}

QJsonObject RemoteServer::cmdDisplayRead( const QJsonObject& args )
{
    Component* comp = getComp( args );
    QJsonObject res = readTextDisplay( comp );
    res["id"] = comp->getUid();
    return res;
}

QJsonObject RemoteServer::cmdSerialPortOpen( const QJsonObject& args )
{
    Component* comp = getComp( args );
    SerialPort* sp = dynamic_cast<SerialPort*>( comp );
    if( !sp ) throw QString( "component '%1' is not a SerialPort" ).arg( comp->getUid() );
    bool on = args.value( "on" ).toBool( true );

    QAbstractButton* btn = nullptr;
    for( QGraphicsItem* child : comp->childItems() )
    {
        QGraphicsProxyWidget* proxy = dynamic_cast<QGraphicsProxyWidget*>( child );
        if( !proxy || !proxy->widget() ) continue;
        btn = qobject_cast<QAbstractButton*>( proxy->widget() );   // widget may be the button itself
        if( !btn ) btn = proxy->widget()->findChild<QAbstractButton*>();
        if( btn ) break;
    }
    if( !btn ) throw QString( "open/close button not found on '%1'" ).arg( comp->getUid() );

    btn->setChecked( on );
    sp->onbuttonclicked();
    return QJsonObject{ { "id", comp->getUid() }, { "open", btn->isChecked() },
                        { "port", sp->port() } };
}

QJsonObject RemoteServer::cmdInputKey( const QJsonObject& args )
{
    QString key = args.value( "key" ).toString();
    if( key.isEmpty() ) throw QString( "missing 'key' argument" );
    bool pressed = args.value( "pressed" ).toBool( true );
    if( pressed ) requireStarted();
    emit Circuit::self()->keyEvent( key, pressed );
    return QJsonObject{ { "done", true } };
}

QJsonObject RemoteServer::cmdViewScreenshot( const QJsonObject& args )
{
    Circuit* circ = Circuit::self();
    QRectF rect;
    if( args.contains( "component" ) )          // v2: crop to one component
    {
        QString cid = args.value( "component" ).toString();
        Component* comp = Circuit::self()->getCompById( cid );
        if( !comp ) throw QString( "component not found: '%1'" ).arg( cid );
        rect = comp->sceneBoundingRect().adjusted( -40, -40, 40, 40 );
    }
    else if( args.contains( "area" ) )          // v2: crop to scene rect {x,y,w,h}
    {
        QJsonObject a = args.value( "area" ).toObject();
        rect = QRectF( a.value("x").toDouble(), a.value("y").toDouble(),
                       a.value("w").toDouble( 100 ), a.value("h").toDouble( 100 ) );
    }
    else{
        rect = circ->itemsBoundingRect().adjusted( -60, -60, 60, 60 );
        if( rect.width() < 100 || rect.height() < 100 ) rect = QRectF( -400, -300, 800, 600 );
    }

    double scale = args.value( "scale" ).toDouble( 2.0 );
    double maxDim = 4096.0;
    if( rect.width() * scale > maxDim ) scale = maxDim / rect.width();
    if( rect.height() * scale > maxDim ) scale = maxDim / rect.height();

    QImage img( ( rect.size() * scale ).toSize(), QImage::Format_ARGB32 );
    img.fill( QColor( "#202020" ) );
    QPainter painter( &img );
    painter.setRenderHint( QPainter::Antialiasing );
    circ->render( &painter, QRectF( QPointF( 0, 0 ), rect.size() * scale ), rect );
    painter.end();

    QByteArray bytes;
    QBuffer buffer( &bytes );
    buffer.open( QIODevice::WriteOnly );
    img.save( &buffer, "PNG" );

    return QJsonObject{ { "png_base64", QString::fromLatin1( bytes.toBase64() ) },
                        { "width", img.width() }, { "height", img.height() } };
}

QJsonObject RemoteServer::cmdViewZoomFit( const QJsonObject& )
{
    CircuitView::self()->zoomToFit();
    return QJsonObject{ { "done", true } };
}

QJsonObject RemoteServer::cmdAppScreenshot( const QJsonObject& )
{
    QPixmap pm = MainWindow::self()->grab();   // whole main window incl. toolbars
    QByteArray bytes;
    QBuffer buffer( &bytes );
    buffer.open( QIODevice::WriteOnly );
    pm.toImage().save( &buffer, "PNG" );
    return QJsonObject{ { "png_base64", QString::fromLatin1( bytes.toBase64() ) },
                        { "width", pm.width() }, { "height", pm.height() } };
}

QJsonObject RemoteServer::cmdUndo( const QJsonObject& )
{
    Circuit::self()->undo();
    return QJsonObject{ { "done", true } };
}

QJsonObject RemoteServer::cmdRedo( const QJsonObject& )
{
    Circuit::self()->redo();
    return QJsonObject{ { "done", true } };
}

QJsonObject RemoteServer::cmdAppQuit( const QJsonObject& )
{
    // Same as closing the window: the circuit must be cleared before the application is destroyed
    QTimer::singleShot( 100, this, [this]()
    {
        suppressModifiedDialog();
        if( MainWindow::self()->close() ) qApp->quit();
    } );
    return QJsonObject{ { "done", true } };
}

// ===========================================================================
// v2: analysis helpers

Connector* RemoteServer::getConnector( const QJsonObject& args, const char* key )
{
    QString id = args.value( key ).toString();
    if( id.isEmpty() ) throw QString( "missing '%1' argument" ).arg( key );
    for( Connector* conn : *Circuit::self()->conList() )
        if( conn->getUid() == id ) return conn;
    throw QString( "wire not found: '%1'" ).arg( id );
}

static QJsonObject netLegend()
{
    return QJsonObject{
        { "red",         "net HIGH (voltage > 2.5 V): only when animate_logic is on" },
        { "blue",        "net LOW (voltage <= 2.5 V): only when animate_logic is on" },
        { "dark_green",  "bus wire" },
        { "default",     "theme wire colour (animate_logic off)" },
        { "moving_dots", "current flow direction & relative magnitude: only when animate_current is on" },
    };
}

QJsonObject RemoteServer::cmdSimDisplay( const QJsonObject& args )
{
    Circuit* circ = Circuit::self();
    if( args.contains( "animate_logic" ) )
        circ->setAnimateLogic( args.value( "animate_logic" ).toBool() );
    if( args.contains( "animate_current" ) )
        circ->setAnimateCurr( args.value( "animate_current" ).toBool() );
    return QJsonObject{
        { "animate_logic",   circ->animateLogic() },
        { "animate_current", circ->animateCurr() },
        { "legend",          netLegend() },
    };
}

QJsonObject RemoteServer::cmdCircuitNets( const QJsonObject& )
{
    Circuit* circ = Circuit::self();
    bool anim = circ->animateLogic();
    bool running = Simulator::self()->isRunning();

    QJsonArray nets;
    for( Connector* conn : *circ->conList() )
    {
        double volt = conn->getVoltage();
        QString color;
        if( conn->isBus() )   color = "dark_green";
        else if( anim )       color = volt > 2.5 ? "red" : "blue";
        else                  color = "default";

        QJsonObject net{
            { "id",      conn->getUid() },
            { "start",   conn->startPinId() },
            { "end",     conn->endPinId() },
            { "points",  QJsonArray::fromStringList( conn->pointList() ) },
            { "bus",     conn->isBus() },
            { "voltage", volt },
            { "current", conn->getCurrent() },
            { "color",   color },              // colour the GUI shows for this wire
        };
        if( running ) net["logic"] = volt > 2.5 ? "high" : "low";
        nets.append( net );
    }
    return QJsonObject{
        { "nets",            nets },
        { "running",         running },
        { "animate_logic",   anim },
        { "animate_current", circ->animateCurr() },
        { "legend",          netLegend() },
    };
}

QJsonObject RemoteServer::cmdPinCurrent( const QJsonObject& args )
{
    if( args.contains( "wire" ) )
    {
        Connector* conn = getConnector( args, "wire" );
        return QJsonObject{ { "wire", conn->getUid() }, { "current", conn->getCurrent() } };
    }
    Pin* pin = getPinArg( args, "pin" );
    return QJsonObject{ { "pin", pin->pinId() }, { "current", pin->getCurrent() } };
}

QJsonObject RemoteServer::cmdPinBus( const QJsonObject& args )
{
    QJsonArray pins = args.value( "pins" ).toArray();
    if( pins.isEmpty() ) throw QString( "missing 'pins' argument (array of pin ids, LSB first)" );

    uint64_t value = 0;
    QJsonArray bits;
    int i = 0;
    for( const QJsonValue& v : pins )
    {
        QString id = v.toString();
        Pin* pin = findPin( id );
        double volt = pin->getVoltage();
        bool high = volt > 2.5;
        if( high && i < 64 ) value |= ( 1ULL << i );
        bits.append( QJsonObject{ { "pin", id }, { "voltage", volt }, { "high", high } } );
        i++;
    }
    return QJsonObject{ { "value", QString::number( value ) },   // string: >2^53 safe
                        { "bits", bits } };
}

// ---------------------------------------------------------------------------
// v2: precise timed run / waveform

void RemoteServer::runForPs( uint64_t ps, qint64 timeoutMs )
{
    Simulator* sim = Simulator::self();
    if( !m_exactRun ) m_exactRun = new ExactRun();   // Never deleted: at exit, the Simulator is deleted first
    m_exactRun->start( ps );
    if( !sim->isRunning() ) CircuitWidget::self()->powerCircOn();

    // Wait (GUI thread, nested loop) until it gets there
    QEventLoop loop;
    QTimer tick;
    tick.setInterval( 2 );
    QObject::connect( &tick, &QTimer::timeout, &loop, &QEventLoop::quit );
    QElapsedTimer wall;
    wall.start();
    QElapsedTimer stalled;
    stalled.start();
    uint64_t lastTime = sim->circTime();
    while( !m_exactRun->finished() )
    {
        if( sim->circTime() > lastTime+1000000 )         // Without its emulator it still advances 1 ps per frame
        {
            lastTime = sim->circTime();
            stalled.restart();
        }
        else if( stalled.elapsed() > 10000 )             // Not even 1 us in 10 s
        {
            m_exactRun->start( 0 );
            throw QString( "circuit time is stuck at %1 ps. If there is an STM32 or ESP32, its emulator"
                           " did not start: check that the firmware is a valid image for that chip"
                           " (ESP32 needs a full flash image)" ).arg( lastTime );
        }
        if( !sim->isRunning() )                          // stopped or error
        {
            if( sim->simState() == SIM_ERROR )
                throw QString( "simulation error while running" );
            throw QString( "simulation stopped while running" );
        }
        if( wall.elapsed() > timeoutMs )
        {
            uint64_t target = m_exactRun->target();
            m_exactRun->start( 0 );                       // Forget the target and pause as soon as possible
            throw QString( "sim_run_for timed out after %1 ms (circuit time %2 ps, target %3 ps)"
                          ": simulation is slower than requested wall time" )
                    .arg( timeoutMs ).arg( sim->circTime() ).arg( target );
        }
        tick.start();
        if( loop.exec() == -1 ) throw QString( "SimulIDE is closing" );
    }
}

QJsonObject RemoteServer::cmdSimRunFor( const QJsonObject& args )
{
    if( !args.contains( "ps" ) ) throw QString( "missing 'ps' argument (picoseconds to run)" );
    double ps = args.value( "ps" ).toDouble( -1 );
    if( ps < 0 ) throw QString( "invalid 'ps': %1" ).arg( args.value( "ps" ).toDouble() );
    qint64 timeout = args.value( "timeout_ms" ).toInt( 30000 );

    runForPs( (uint64_t)ps, timeout );
    return cmdSimState( QJsonObject() );
}

QJsonObject RemoteServer::cmdPinWaveform( const QJsonObject& args )
{
    Pin* pin = getPinArg( args, "pin" );
    int samples = args.value( "samples" ).toInt( 100 );
    if( samples < 1 ) samples = 1;
    if( samples > 4096 ) samples = 4096;
    double interval = args.value( "interval_ps" ).toDouble( 1e6 );
    if( interval <= 0 ) interval = 1e6;
    qint64 timeout = args.value( "timeout_ms" ).toInt( 60000 );

    Simulator* sim = Simulator::self();
    runForPs( 0, timeout );   // Paused and solved, so the first sample is exact too

    QJsonArray times, volts;
    for( int i=0; i<samples; i++ )
    {
        times.append( (double)sim->circTime() );
        volts.append( pin->getVoltage() );
        if( i < samples-1 ) runForPs( (uint64_t)interval, timeout );
    }
    return QJsonObject{
        { "pin",      pin->pinId() },
        { "times",    times },      // ps, circuit time of each sample
        { "voltages", volts },
    };
}

// ---------------------------------------------------------------------------
// v2: MCU source-level debugging (drives the editor debugger)

// Line of the source at each address of the program. It is protected, but a derived class can name it
class SourceMap : public BaseDebugger
{
    public:
        static const QMap<int, codeLine_t>& of( BaseDebugger* debugger )
        { return debugger->*( &SourceMap::m_flashToSource ); }
};

QJsonObject RemoteServer::debugInfo()
{
    EditorWindow* ew = EditorWindow::self();
    static const QMap<int, QString> stateNames = {
        { DBG_STOPPED, "stopped" }, { DBG_PAUSED,  "paused" },
        { DBG_STEPING, "stepping" },{ DBG_RUNNING, "running" },
    };
    QJsonObject res{
        { "started", ew->debugStarted() },
        { "state",   stateNames.value( (int)ew->debugState(), "unknown" ) },
    };
    if( eMcu::self() )
    {
        uint pc = eMcu::self()->cpu()->getPC();
        res["pc"]    = (int)pc;
        res["cycle"] = QString::number( eMcu::self()->cycle() );
        if( ew->debugStarted() )
        {
            codeLine_t line = SourceMap::of( ew->debugger() ).value( (int)pc );   // None in code without source
            if( !line.file.isEmpty() )
            {
                res["line"]      = line.lineNumber;
                res["line_file"] = line.file;
            }
        }
    }
    return res;
}

QJsonObject RemoteServer::cmdDebugStart( const QJsonObject& args )
{
    EditorWindow* ew = EditorWindow::self();
    if( ew->debugStarted() ) throw QString( "debug session already running; call debug_stop first" );

    QString path = args.value( "path" ).toString();
    if( !path.isEmpty() )
    {
        if( !QFile::exists( path ) ) throw QString( "file not found: " + path );
        // With "/" also in Windows: with other path, breakpoints would never be reached
        EditorWindow::self()->loadFile( QFileInfo( path ).absoluteFilePath() );
    }
    qint64 timeout = args.value( "timeout_ms" ).toInt( 90000 );

    QMetaObject::invokeMethod( ew, "debug", Qt::DirectConnection );   // compiles + uploads (synchronous)

    QElapsedTimer wall;
    wall.start();
    while( !ew->debugStarted() )
    {
        ew->outPane()->updateStep();   // flush buffered output text
        QString log = ew->outPane()->toPlainText();
        if( log.contains( "Error Starting Debugger" ) )
        {
            QStringList lines = log.split( "\n", Qt::SkipEmptyParts );
            throw QString( "debugger failed to start: %1" )
                    .arg( lines.size() > 4 ? lines.mid( lines.size()-4 ).join( " | " )
                                           : log.trimmed() );
        }
        if( wall.elapsed() > timeout )
            throw QString( "debugger did not start: compile failed, no MCU in circuit,"
                           " or no toolchain installed (check the app's output pane)" );
        QThread::msleep( 5 );
        QCoreApplication::processEvents();
    }
    m_debugDoc = ew->getCodeEditor();
    if( ew->debugger()->flashToSourceSize() == 0 && !m_debugDoc->getFile().endsWith( ".as" ) ) // Scripts don't need it
    {
        ew->stop();
        throw QString( "can not debug: no line of the source is related to the firmware. Without a compiler"
                       " configured in SimulIDE, an .asm needs its .hex and its .lst, in the format of gpasm,"
                       " in the same folder" );
    }
    return debugInfo();
}

QJsonObject RemoteServer::cmdDebugStop( const QJsonObject& )
{
    EditorWindow* ew = EditorWindow::self();
    if( !ew->debugStarted() ) throw QString( "no debug session running" );
    ew->stop();
    m_debugDoc = nullptr;
    return QJsonObject{ { "done", true }, { "started", ew->debugStarted() } };
}

QJsonObject RemoteServer::cmdDebugStep( const QJsonObject& args )
{
    EditorWindow* ew = EditorWindow::self();
    if( !ew->debugStarted() ) throw QString( "no debug session running; call debug_start first" );
    if( ew->debugState() == DBG_RUNNING ) throw QString( "debugger is running; call debug_pause first" );

    bool over = args.value( "over" ).toBool( false );
    qint64 timeout = args.value( "timeout_ms" ).toInt( 30000 );

    QMetaObject::invokeMethod( ew, over ? "stepOver" : "step", Qt::DirectConnection );

    QElapsedTimer wall;
    wall.start();
    while( ew->debugStarted() && ew->debugState() != DBG_PAUSED )
    {
        if( wall.elapsed() > timeout )
        {
            ew->pause();
            throw QString( "no other source line was reached in %1 ms, the debugger is now paused. It can be"
                           " a long delay, or code that is not in the source file" ).arg( timeout );
        }
        QThread::msleep( 2 );
        QCoreApplication::processEvents();
    }
    return debugInfo();
}

QJsonObject RemoteServer::cmdDebugRun( const QJsonObject& )
{
    EditorWindow* ew = EditorWindow::self();
    if( !ew->debugStarted() ) throw QString( "no debug session running; call debug_start first" );
    ew->run();                                  // runs until a breakpoint or debug_pause
    return debugInfo();
}

QJsonObject RemoteServer::cmdDebugPause( const QJsonObject& )
{
    EditorWindow* ew = EditorWindow::self();
    if( !ew->debugStarted() ) throw QString( "no debug session running" );
    ew->pause();
    return debugInfo();
}

QJsonObject RemoteServer::cmdDebugState( const QJsonObject& )
{
    return debugInfo();
}

QJsonObject RemoteServer::cmdDebugBreak( const QJsonObject& args )
{
    EditorWindow* ew = EditorWindow::self();
    if( !ew->debugStarted() ) throw QString( "no debug session running; call debug_start first" );
    CodeEditor* doc = m_debugDoc ? m_debugDoc.data() : ew->getCodeEditor();   // Started from the window
    if( !doc ) throw QString( "no debug document" );

    QList<int>* bps = doc->getBreakPoints();
    if( args.contains( "lines" ) )              // set (replace) the breakpoint list
    {
        bps->clear();
        for( const QJsonValue& v : args.value( "lines" ).toArray() )
        {
            int line = v.toInt( 0 );
            if( line > 0 && !bps->contains( line ) ) bps->append( line );
        }
    }
    QJsonArray lines;
    for( int line : *bps ) lines.append( line );
    return QJsonObject{ { "breakpoints", lines }, { "file", doc->getFile() } };
}

QJsonObject RemoteServer::cmdMcuRamRead( const QJsonObject& args )
{
    eMcu* mcu = eMcu::self();
    if( !mcu ) throw QString( "no MCU in circuit" );
    if( !args.contains( "addr" ) ) throw QString( "missing 'addr' argument" );
    int addr = args.value( "addr" ).toInt( -1 );
    int len  = args.value( "len" ).toInt( 16 );
    if( addr < 0 ) throw QString( "invalid 'addr'" );
    if( len < 1 ) len = 1;
    if( len > 4096 ) len = 4096;

    QByteArray data;
    data.reserve( len );
    for( int i=0; i<len; i++ ) data.append( (char)mcu->getRamValue( addr+i ) );
    return QJsonObject{ { "addr", addr }, { "len", len },
                        { "data_hex", QString::fromLatin1( data.toHex() ) } };
}

QJsonObject RemoteServer::cmdMcuRamWrite( const QJsonObject& args )
{
    eMcu* mcu = eMcu::self();
    if( !mcu ) throw QString( "no MCU in circuit" );
    if( !args.contains( "addr" ) ) throw QString( "missing 'addr' argument" );
    int addr = args.value( "addr" ).toInt( -1 );
    int value = args.value( "value" ).toInt( -1 );
    if( addr < 0 ) throw QString( "invalid 'addr'" );
    if( value < 0 || value > 255 ) throw QString( "invalid 'value' (0-255)" );

    mcu->writeReg( (uint16_t)addr, (uint8_t)value );   // goes through watchers
    return QJsonObject{ { "addr", addr }, { "value", (int)mcu->getRamValue( addr ) } };
}

// ---------------------------------------------------------------------------
// v2: editing

// Copying and pasting is the only way to add Components with new ids. This
// leaves the clipboard of the user as it was.
class ClipboardKeeper
{
    public:
        ClipboardKeeper() : m_text( QApplication::clipboard()->text() ) {}
        ~ClipboardKeeper() { QApplication::clipboard()->setText( m_text ); }

    private:
        QString m_text;
};

QJsonObject RemoteServer::cmdCompDuplicate( const QJsonObject& args )
{
    requireStopped();
    Component* comp = getComp( args );
    double dx = args.value( "dx" ).toDouble( 40 );
    double dy = args.value( "dy" ).toDouble( 40 );

    Circuit* circ = Circuit::self();
    for( QGraphicsItem* item : circ->selectedItems() ) item->setSelected( false );
    comp->setSelected( true );

    ClipboardKeeper keeper;
    circ->copy( comp->pos() );
    circ->paste( comp->pos() + QPointF( dx, dy ) );   // pasted items become the selection

    for( QGraphicsItem* item : circ->selectedItems() )
        if( Component* dup = qgraphicsitem_cast<Component*>( item ) )
            if( !dup->parentItem() ) return compToJson( dup );

    throw QString( "duplicate failed for '%1'" ).arg( comp->getUid() );
}

QJsonObject RemoteServer::cmdCircuitImport( const QJsonObject& args )
{
    requireStopped();
    QString path = args.value( "path" ).toString();
    if( path.isEmpty() ) throw QString( "missing 'path' argument" );
    if( !path.endsWith( ".sim2" ) && !path.endsWith( ".sim1" ) ) throw QString( "not a .sim2 file: " + path );
    QFile file( path );
    if( !file.open( QIODevice::ReadOnly | QIODevice::Text ) )
        throw QString( "cannot read: " + path );
    QString doc = QString::fromUtf8( file.readAll() );

    // Firmware is relative to that file, but it would be searched from the current circuit
    static const QRegularExpression program( " Program=\"([^\":][^\"]*)\"" );
    QDir folder = QFileInfo( path ).absoluteDir();
    for( int from = 0; ; )
    {
        QRegularExpressionMatch match = program.match( doc, from );
        if( !match.hasMatch() ) break;
        QString absolute = QDir::cleanPath( folder.absoluteFilePath( match.captured( 1 ) ) );
        if( QFileInfo::exists( absolute ) )
            doc.replace( match.capturedStart( 1 ), match.capturedLength( 1 ), absolute );
        from = match.capturedStart( 1 );
    }

    Circuit* circ = Circuit::self();
    QList<Component*> before = *circ->compList();
    for( QGraphicsItem* item : circ->selectedItems() ) item->setSelected( false );

    ClipboardKeeper keeper;
    circ->copy( QPointF( 0, 0 ) );             // Nothing is selected: it just sets the origin
    QApplication::clipboard()->setText( doc );
    circ->paste( QPointF( args.value( "dx" ).toDouble(), args.value( "dy" ).toDouble() ) );

    QJsonArray added;
    for( Component* comp : *circ->compList() )
        if( !before.contains( comp ) ) added.append( compToJson( comp ) );
    return QJsonObject{ { "path", path }, { "components", added } };
}

QJsonObject RemoteServer::cmdWireSetPoints( const QJsonObject& args )
{
    requireStopped();
    Connector* conn = getConnector( args, "id" );
    QJsonArray pts = args.value( "points" ).toArray();
    if( pts.size() < 4 || pts.size() % 2 )
        throw QString( "'points' must be a flat [x1,y1,x2,y2,...] array (>= 2 points),"
                       " starting and ending at the connected pins" );

    QStringList pl;
    for( const QJsonValue& v : pts ) pl << QString::number( v.toInt() );
    conn->setPointList( pl );
    return QJsonObject{ { "id", conn->getUid() },
                        { "points", QJsonArray::fromStringList( conn->pointList() ) } };
}

QJsonObject RemoteServer::cmdWireSetBus( const QJsonObject& args )
{
    requireStopped();
    Connector* conn = getConnector( args, "id" );
    conn->setIsBus( args.value( "bus" ).toBool( true ) );
    return QJsonObject{ { "id", conn->getUid() }, { "bus", conn->isBus() } };
}

QJsonObject RemoteServer::cmdCircuitSettings( const QJsonObject& args )
{
    Circuit* circ = Circuit::self();
    if( args.contains( "grid" ) )
        circ->setGridType( args.value( "grid" ).toBool() ? Circuit::gridLines : Circuit::gridNone );
    if( args.contains( "scene_width" )  ) circ->setSceneWidth(  args.value( "scene_width"  ).toInt( circ->sceneWidth() ) );
    if( args.contains( "scene_height" ) ) circ->setSceneHeight( args.value( "scene_height" ).toInt( circ->sceneHeight() ) );
    if( args.contains( "undo_steps" ) ) circ->setUndoSteps( args.value( "undo_steps" ).toInt() );

    return QJsonObject{ { "grid",         circ->gridType() != Circuit::gridNone },
                        { "scene_width",  circ->sceneWidth() },
                        { "scene_height", circ->sceneHeight() },
                        { "undo_steps",   circ->undoSteps() } };
}

QJsonObject RemoteServer::cmdViewZoomComp( const QJsonObject& args )
{
    Component* comp = getComp( args );
    Circuit* circ = Circuit::self();
    for( QGraphicsItem* item : circ->selectedItems() ) item->setSelected( false );
    comp->setSelected( true );
    CircuitView::self()->zoomSelected();
    return QJsonObject{ { "id", comp->getUid() }, { "done", true } };
}
