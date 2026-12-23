/***************************************************************************
 *   SimulIDE 2 remote-control addon — MCP tool registry.                  *
 *                                                                         *
 *   Each tool maps to a RemoteServer command ("cmd"). The arguments are   *
 *   passed through unchanged.                                             *
 *                                                                         *
 *   From https://github.com/JamesClarke7283/simulide2-mcp-server          *
 *   License: Apache-2.0, see LICENSES/Apache-2.0.txt                      *
 *   Changed for this fork: ported to SimulIDE 2.1 as a plugin.            *
 ***************************************************************************/

#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>

// name, cmd, description, inputSchema (JSON Schema for the arguments object)
static const char* TOOLS_JSON = R"TOOLS([
{"name":"simulide_status","cmd":"ping",
 "description":"SimulIDE version, version of this MCP server, pid and currently open circuit.",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"quit_simulide","cmd":"app.quit",
 "description":"Quit the SimulIDE application. Unsaved changes in the circuit are discarded.",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"new_circuit","cmd":"circuit.new",
 "description":"Close the current circuit and start a new empty one. Unsaved changes are discarded unless save_first is true.",
 "inputSchema":{"type":"object","properties":{"save_first":{"type":"boolean"}}}},
{"name":"open_circuit","cmd":"circuit.open",
 "description":"Open a .sim2 circuit file (replaces the current circuit). Unsaved changes are discarded unless save_first is true.",
 "inputSchema":{"type":"object","properties":{"path":{"type":"string","description":"Absolute path to the .sim2 file"},"save_first":{"type":"boolean"}},"required":["path"]}},
{"name":"save_circuit","cmd":"circuit.save",
 "description":"Save the current circuit. Uses the current file path if none is given (.sim2 appended if missing). The simulation must be off if there is a firmware loaded and the folder changes.",
 "inputSchema":{"type":"object","properties":{"path":{"type":"string"}}}},
{"name":"get_circuit_xml","cmd":"circuit.xml",
 "description":"Return the whole circuit serialized as .sim2 XML text.",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"list_components","cmd":"circuit.components",
 "description":"List all components in the current circuit (id, type, label, position, rotation, flips).",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"list_wires","cmd":"circuit.wires",
 "description":"List all wires/connectors (id, start pin id, end pin id, points).",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"list_library","cmd":"library.list",
 "description":"List the components that can be added, as shown in the SimulIDE component panel, including the microcontrollers of every loaded plugin. Pass the returned type and name to add_component. Use filter to keep the answer short.",
 "inputSchema":{"type":"object","properties":{"filter":{"type":"string","description":"Only entries whose name or category contains this text, e.g. '16F87' or 'Leds'"}}}},
{"name":"add_component","cmd":"comp.add",
 "description":"Place a new component on the circuit (simulation must be off). For MCUs use type 'MCU' and name set to the device (e.g. 'mega328', 'p16F877'). STM32 and ESP32 use type 'QemuDevice', and boards 'Subcircuit'. Names and types come from list_library. The resulting CircId '<name>-<n>' is returned as 'id'.",
 "inputSchema":{"type":"object","properties":{
   "type":{"type":"string","description":"Library type, e.g. 'Resistor', 'Led', 'Probe'"},
   "x":{"type":"integer"},"y":{"type":"integer"},
   "name":{"type":"string","description":"Base for the component id; defaults to type"},
   "props":{"type":"object","description":"Optional {property: value} map, e.g. {\"Resistance\": \"4.7 kΩ\"}. Same values as set_property. If any of them is not valid, the component is not created"}},
  "required":["type"]}},
{"name":"remove_component","cmd":"comp.remove",
 "description":"Remove a component (and its connections) from the circuit (simulation must be off).",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string","description":"Component CircId, e.g. 'Resistor-1'"}},"required":["id"]}},
{"name":"set_property","cmd":"comp.set_prop",
 "description":"Set a component property. Numbers accept a prefix (p n u m k M G) and a unit: '4.7 kΩ', '1k', '10uF', '16 MHz'; without a prefix the value is in base units, so '4700' is 4700 Ω. Use 'true' or 'false' for switches. Anything unclear is an error. Returns the resulting value, also in base units (base_value).",
 "inputSchema":{"type":"object","properties":{
   "id":{"type":"string"},"prop":{"type":"string"},"value":{"type":"string"}},
  "required":["id","prop","value"]}},
{"name":"get_property","cmd":"comp.get_prop",
 "description":"Get one property value of a component. For numbers, base_value is the same value without prefixes.",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"},"prop":{"type":"string"}},"required":["id","prop"]}},
{"name":"get_properties","cmd":"comp.props",
 "description":"Get all properties (name: value) of a component - use to discover settable property names. For a board, it includes the ones of its chip.",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"}},"required":["id"]}},
{"name":"move_component","cmd":"comp.move",
 "description":"Move a component to a new canvas position.",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"},"x":{"type":"number"},"y":{"type":"number"}},"required":["id","x","y"]}},
{"name":"rotate_component","cmd":"comp.rotate",
 "description":"Set a component's rotation in degrees.",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"},"angle":{"type":"number"}},"required":["id","angle"]}},
{"name":"flip_component","cmd":"comp.flip",
 "description":"Set horizontal/vertical flip of a component (1 = normal, -1 = flipped).",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"},"h":{"type":"integer"},"v":{"type":"integer"}},"required":["id"]}},
{"name":"get_pins","cmd":"comp.pins",
 "description":"List a component's pins with full pin ids (for connect_pins), voltage and connection state.",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"}},"required":["id"]}},
{"name":"connect_pins","cmd":"wire.add",
 "description":"Connect two pins with a wire, e.g. connect_pins('Resistor-1-rPin', 'Led-2-lPin') (simulation must be off). Pin ids come from get_pins; MCU port pins also accept short names like PB1 or RB1. A pin can have several wires: a Node is added to the existing one.",
 "inputSchema":{"type":"object","properties":{"start":{"type":"string"},"end":{"type":"string"}},"required":["start","end"]}},
{"name":"remove_wire","cmd":"wire.remove",
 "description":"Remove a wire by its connector id (from list_wires; simulation must be off).",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"}},"required":["id"]}},
{"name":"set_power","cmd":"sim.power",
 "description":"Power the simulation on (start) or off (stop/reset) - the toolbar power button.",
 "inputSchema":{"type":"object","properties":{"on":{"type":"boolean"}},"required":["on"]}},
{"name":"set_pause","cmd":"sim.pause",
 "description":"Pause or resume the running simulation.",
 "inputSchema":{"type":"object","properties":{"on":{"type":"boolean"}},"required":["on"]}},
{"name":"get_sim_state","cmd":"sim.state",
 "description":"Simulation state: running/paused flags, state name, circuit time (ps), speed, real speed (%).",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"set_sim_speed","cmd":"sim.set_speed",
 "description":"Set simulation speed in picoseconds of circuit time per real second (1e12 = 100%).",
 "inputSchema":{"type":"object","properties":{"ps_per_sec":{"type":"number"}},"required":["ps_per_sec"]}},
{"name":"read_voltage","cmd":"pin.voltage",
 "description":"Read the voltage at a pin (e.g. 'Probe-1-inpin' or any pin id from get_pins). Pause the simulation first for a consistent value.",
 "inputSchema":{"type":"object","properties":{"pin":{"type":"string"}},"required":["pin"]}},
{"name":"read_pin_state","cmd":"pin.state",
 "description":"Read a pin's logic state (input/output high/low) plus voltage. Works for IO pins.",
 "inputSchema":{"type":"object","properties":{"pin":{"type":"string"}},"required":["pin"]}},
{"name":"load_firmware","cmd":"mcu.load",
 "description":"Load firmware (.hex/.bin) into an MCU component or a development board, like bluepill or DevkitC (simulation must be off). STM32 needs a raw .bin, and ESP32 a .bin with the complete flash (bootloader, partitions and application).",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"},"path":{"type":"string","description":"Absolute path to firmware file"}},"required":["id","path"]}},
{"name":"press_button","cmd":"input.press",
 "description":"Press and hold a Push button component. Release with release_button. The simulation must be on (it can be paused); then advance some time, since the change is applied while it runs.",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"}},"required":["id"]}},
{"name":"release_button","cmd":"input.release",
 "description":"Release a previously pressed Push button.",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"}},"required":["id"]}},
{"name":"set_switch","cmd":"input.set",
 "description":"Toggle a Switch component on or off.",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"},"on":{"type":"boolean"}},"required":["id","on"]}},
{"name":"send_key","cmd":"input.key",
 "description":"Send a key event to circuit components that react to keys (e.g. Push buttons with a shortcut). The simulation must be on.",
 "inputSchema":{"type":"object","properties":{"key":{"type":"string"},"pressed":{"type":"boolean"}},"required":["key"]}},
{"name":"serial_send","cmd":"serialterm.send",
 "description":"Send text bytes into a SerialTerm component (as if typed into its terminal).",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"},"text":{"type":"string"}},"required":["id","text"]}},
{"name":"serial_read","cmd":"serialterm.read",
 "description":"Read the text received by a SerialTerm component (everything the circuit transmitted to it). Optionally clears the log.",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"},"clear":{"type":"boolean"}},"required":["id"]}},
{"name":"read_display","cmd":"display.read",
 "description":"Read the text shown by a character LCD (Hd44780 or Aip31068_i2c), as a list of lines. 'on' is false while the program has it switched off, and then the lines are blank. Characters drawn by the program are shown as '□'. For graphic displays use screenshot.",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"}},"required":["id"]}},
{"name":"set_serial_port_open","cmd":"serialport.open",
 "description":"Open/close a SerialPort component's connection to its configured host serial port (set the port name first with set_property(id, 'Port', ...)).",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"},"on":{"type":"boolean"}},"required":["id","on"]}},
{"name":"screenshot","cmd":"view.screenshot",
 "description":"Render the circuit canvas to a PNG image. Whole circuit by default; pass 'component' to crop to one component or 'area' for a scene rectangle. Wire colours when set_display(animate_logic=true): red = net HIGH, blue = net LOW, dark green = bus; moving dots show current flow when animate_current is on.",
 "inputSchema":{"type":"object","properties":{
   "scale":{"type":"number"},
   "component":{"type":"string","description":"Crop to this component's bounding box"},
   "area":{"type":"object","description":"Crop to scene rect {x,y,w,h}"}}}},
{"name":"zoom_to_fit","cmd":"view.zoom_fit",
 "description":"Zoom the circuit view to fit all components.",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"zoom_to_component","cmd":"view.zoom_comp",
 "description":"Zoom the circuit view to a component (also selects it).",
 "inputSchema":{"type":"object","properties":{"id":{"type":"string"}},"required":["id"]}},
{"name":"app_screenshot","cmd":"app.screenshot",
 "description":"Capture the whole SimulIDE main window (toolbars, panels and circuit view) as a PNG image.",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"undo","cmd":"undo",
 "description":"Undo the last circuit change.",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"redo","cmd":"redo",
 "description":"Redo the last undone circuit change.",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"set_display","cmd":"sim.display",
 "description":"Switch the coloured-wire display modes: animate_logic colours wires by net state (red = HIGH > 2.5 V, blue = LOW, dark green = bus), animate_current adds moving dots for current flow and enables current computation for read_nets/read_current. These are per-circuit document settings: re-apply after new_circuit/open_circuit. Returns the current modes plus the colour legend.",
 "inputSchema":{"type":"object","properties":{
   "animate_logic":{"type":"boolean"},"animate_current":{"type":"boolean"}}}},
{"name":"read_nets","cmd":"circuit.nets",
 "description":"Analysis: dump every wire/net with voltage, current, logic state (high/low, only while running) and the wire colour the GUI shows (red = HIGH, blue = LOW, dark green = bus). Currents require set_display(animate_current=true). This is the structured form of the coloured lines.",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"read_current","cmd":"pin.current",
 "description":"Read the current (amps) through a pin (pass 'pin') or a wire (pass 'wire', id from list_wires). Requires set_display(animate_current=true) and the simulation running; values update each frame (~50 ms).",
 "inputSchema":{"type":"object","properties":{
   "pin":{"type":"string"},"wire":{"type":"string"}}}},
{"name":"read_bus","cmd":"pin.bus",
 "description":"Read several pins as a numeric value. pins is an array of pin ids, LSB first; a pin counts as 1 when its voltage > 2.5 V. Returns value as a string plus per-pin bits.",
 "inputSchema":{"type":"object","properties":{
   "pins":{"type":"array","items":{"type":"string"}}},"required":["pins"]}},
{"name":"sim_run_for","cmd":"sim.run_for",
 "description":"Run the simulation for exactly 'ps' picoseconds of circuit time, then pause (powers on and resumes as needed). Returns when paused at the target time. This is the way to step the simulation by a precise amount.",
 "inputSchema":{"type":"object","properties":{
   "ps":{"type":"number","description":"Picoseconds to advance (1e6 = 1 us)"},
   "timeout_ms":{"type":"integer","description":"Wall-clock cap, default 30000"}},"required":["ps"]}},
{"name":"capture_waveform","cmd":"pin.waveform",
 "description":"Sample a pin's voltage over time (mini-oscilloscope): 'samples' readings spaced 'interval_ps' apart, pausing between samples. Returns parallel times (ps) and voltages arrays.",
 "inputSchema":{"type":"object","properties":{
   "pin":{"type":"string"},
   "samples":{"type":"integer","description":"1-4096, default 100"},
   "interval_ps":{"type":"number","description":"Spacing, default 1e6 (1 us)"},
   "timeout_ms":{"type":"integer","description":"Wall-clock cap per step, default 60000"}},"required":["pin"]}},
{"name":"debug_start","cmd":"debug.start",
 "description":"Start a source-level debug session for the MCU: optionally open 'path' in the editor, compile it and upload to the MCU, then pause at the first line. Requires an MCU in the circuit (not STM32 or ESP32), and a toolchain configured in SimulIDE. Without a toolchain it works with an .asm that has its .hex and .lst (gpasm format) in the same folder.",
 "inputSchema":{"type":"object","properties":{
   "path":{"type":"string","description":"Source file to debug; omit to use the currently open editor document"},
   "timeout_ms":{"type":"integer","description":"Compile/start cap, default 90000"}}}},
{"name":"debug_stop","cmd":"debug.stop",
 "description":"Stop the current debug session (powers the simulation off).",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"debug_step","cmd":"debug.step",
 "description":"Step one source line (set over=true to step over calls). Returns when the debugger pauses at the next line, with pc/file/line.",
 "inputSchema":{"type":"object","properties":{
   "over":{"type":"boolean"},
   "timeout_ms":{"type":"integer","description":"Default 30000"}}}},
{"name":"debug_run","cmd":"debug.run",
 "description":"Continue execution until a breakpoint is hit (or debug_pause). Returns immediately; poll debug_state.",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"debug_pause","cmd":"debug.pause",
 "description":"Pause a running debug session.",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"debug_state","cmd":"debug.state",
 "description":"Debug session state: started, state (stopped/paused/stepping/running), current source file/line, MCU program counter and cycle.",
 "inputSchema":{"type":"object","properties":{}}},
{"name":"debug_breakpoints","cmd":"debug.breakpoints",
 "description":"Get or set source breakpoints for the debugged file. Pass 'lines' to replace the whole list (empty clears); omit to just read. Takes effect immediately.",
 "inputSchema":{"type":"object","properties":{
   "lines":{"type":"array","items":{"type":"integer"}}}}},
{"name":"read_ram","cmd":"mcu.ram_read",
 "description":"Read 'len' bytes (max 4096) of MCU data memory starting at 'addr'; returns data_hex. Uses the MCU monitor path (no CPU side effects).",
 "inputSchema":{"type":"object","properties":{
   "addr":{"type":"integer"},"len":{"type":"integer"}},"required":["addr"]}},
{"name":"write_ram","cmd":"mcu.ram_write",
 "description":"Write one byte ('value', 0-255) into MCU data memory at 'addr' (register watchers fire).",
 "inputSchema":{"type":"object","properties":{
   "addr":{"type":"integer"},"value":{"type":"integer"}},"required":["addr","value"]}},
{"name":"duplicate_component","cmd":"comp.duplicate",
 "description":"Clone a component (same properties, no wires) at an offset (dx, dy default 40,40). Returns the new component (simulation must be off).",
 "inputSchema":{"type":"object","properties":{
   "id":{"type":"string"},"dx":{"type":"number"},"dy":{"type":"number"}},"required":["id"]}},
{"name":"import_circuit","cmd":"circuit.import",
 "description":"Merge a .sim2 file INTO the current circuit (unlike open_circuit, which replaces). All its components get new ids, returned in the same order as in the file; use dx and dy to place them beside the current ones (simulation must be off).",
 "inputSchema":{"type":"object","properties":{"path":{"type":"string"},"dx":{"type":"number"},"dy":{"type":"number"}},"required":["path"]}},
{"name":"set_wire_points","cmd":"wire.set_points",
 "description":"Re-route a wire: replace its bend points with a flat [x1,y1,x2,y2,...] polyline (scene coords, snapped to grid), starting and ending at the connected pins (simulation must be off).",
 "inputSchema":{"type":"object","properties":{
   "id":{"type":"string"},
   "points":{"type":"array","items":{"type":"integer"}}},"required":["id","points"]}},
{"name":"set_wire_bus","cmd":"wire.set_bus",
 "description":"Mark/unmark a wire as a bus (drawn dark green) (simulation must be off).",
 "inputSchema":{"type":"object","properties":{
   "id":{"type":"string"},"bus":{"type":"boolean"}},"required":["id"]}},
{"name":"circuit_settings","cmd":"circuit.settings",
 "description":"Get/set canvas settings: grid (bool), scene_width/scene_height, undo_steps. Omit all to just read.",
 "inputSchema":{"type":"object","properties":{
   "grid":{"type":"boolean"},"scene_width":{"type":"integer"},
   "scene_height":{"type":"integer"},"undo_steps":{"type":"integer"}}}}
])TOOLS";

QJsonArray mcpToolList()
{
    static QJsonArray tools = []()
    {
        QJsonArray out;
        QJsonDocument doc = QJsonDocument::fromJson( TOOLS_JSON );
        for( const QJsonValue& v : doc.array() )
        {
            QJsonObject t = v.toObject();
            t.remove( "cmd" );
            out.append( t );
        }
        return out;
    }();
    return tools;
}

QString mcpToolCommand( const QString& name )
{
    static QJsonDocument doc = QJsonDocument::fromJson( TOOLS_JSON );
    for( const QJsonValue& v : doc.array() )
    {
        QJsonObject t = v.toObject();
        if( t.value( "name" ).toString() == name )
            return t.value( "cmd" ).toString();
    }
    return QString();
}
