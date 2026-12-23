# SimulIDE 

> **Unofficial fork with an MCP server.** AI agents can build circuits, load firmware, run the
> simulation and read voltages, pin states, serial text and character displays.
> It follows [Arcachofo/SimulIDE-dev](https://github.com/Arcachofo/SimulIDE-dev) from a pinned
> development commit. Please report problems with these builds here, not upstream.

## Using it from an AI agent

1. Download the AppImage (Linux, glibc 2.35 or newer) or the zip (Windows) from
   [Releases](https://github.com/plinkr/SimulIDE-mcp/releases). All the microcontroller plugins are included.
2. Start it with the MCP server on:

   ```bash
   chmod +x SimulIDE-*.AppImage
   SIMULIDE_MCP=1 ./SimulIDE-*.AppImage
   ```

   ```powershell
   $env:SIMULIDE_MCP = 1; .\simulide.exe
   ```

   The **MCP Server** button in the toolbar does the same and is remembered.
3. Add it to your MCP client. The server speaks streamable HTTP:

   ```json
   {
     "mcpServers": {
       "simulide2": { "url": "http://127.0.0.1:8723/mcp" }
     }
   }
   ```

Then ask for something like *"build a PIC16F877 circuit with an LED on RB1, load blink.hex and check that it blinks"*.

| Variable | Meaning |
|---|---|
| `SIMULIDE_MCP` | `1` starts the server, and SimulIDE exits if the port is taken. `0` keeps it off |
| `SIMULIDE_MCP_PORT` | Port, 8723 by default |
| `QT_QPA_PLATFORM=offscreen` | Run without a window, for example on a server |

The server only accepts connections from the same machine, and it has no password: any local program
can use it to open and save files with your permissions.

### Tools

| Group | Tools |
|---|---|
| Circuit | `new_circuit`, `open_circuit`, `save_circuit`, `import_circuit`, `get_circuit_xml`, `circuit_settings`, `undo`, `redo` |
| Components | `list_library`, `add_component`, `remove_component`, `duplicate_component`, `list_components`, `get_properties`, `get_property`, `set_property`, `move_component`, `rotate_component`, `flip_component` |
| Wiring | `get_pins`, `connect_pins`, `list_wires`, `remove_wire`, `set_wire_points`, `set_wire_bus` |
| Simulation | `set_power`, `set_pause`, `sim_run_for`, `get_sim_state`, `set_sim_speed` |
| Measuring | `read_voltage`, `read_pin_state`, `read_current`, `read_bus`, `read_nets`, `capture_waveform`, `set_display` |
| Firmware and memory | `load_firmware`, `read_ram`, `write_ram` |
| Interaction | `press_button`, `release_button`, `set_switch`, `send_key`, `serial_send`, `serial_read`, `read_display`, `set_serial_port_open` |
| Debugging | `debug_start`, `debug_stop`, `debug_step`, `debug_run`, `debug_pause`, `debug_state`, `debug_breakpoints` |
| Application | `simulide_status`, `quit_simulide`, `screenshot`, `app_screenshot`, `zoom_to_fit`, `zoom_to_component` |

Some useful details:

- `sim_run_for` advances an exact amount of circuit time and pauses, so readings are repeatable. Times
  are in picoseconds: 1 ms is `1000000000`.
- `list_library` with a `filter` finds the type and name that `add_component` needs.
- Values accept the usual formats: `4.7 kΩ`, `4.7k`, `10uF`, `16 MHz`. Without a prefix they are in base units,
  so a frequency of `16` is 16 Hz. Anything unclear, like `2k2`, is an error, and the component is not created.
- Development boards such as `bluepill`, `DevkitC` or `Nucleo_F103RB` are of type `Subcircuit`, and take firmware
  like a bare chip. ESP8266 boards also need the ROM mentioned below.
- MCU pins accept their usual names: `PORTB1`, `PB1` and `RB1` are the same pin.
- STM32 needs a raw `.bin`, and ESP32 a full flash image (2, 4, 8 or 16 MB). Both are checked when loading. ESP8266 needs a ROM dump that is not distributed.

### Development

Builds and tests run on GitHub Actions, see `.github/workflows`. The plugin is in `plugins/mcp`, and
`tests/ci/test_mcp.py --exe <SimulIDE>` runs the tests against any build. Pushing a tag such as
`v2.1.0-rc1-mcp2` publishes a release; its last part must be the `MCP_VERSION` of `plugins/mcp/mcp.pro`.

The changes to SimulIDE itself are only bug fixes and, for Windows, exported classes. Running the Linux workflow
with the `original` option builds the plugin for an unmodified SimulIDE and shows what depends on them. Licenses are listed in `THIRD_PARTY_NOTICES.md`.

---

## About SimulIDE

Electronic Circuit Simulator

**SimulIDE is a simple real time electronic circuit simulator**, intended for hobbyist or students to learn and experiment with analog and digital electronic circuits and microcontrollers.
It supports PIC, AVR, Arduino and other MCUs and MPUs.

**Simplicity, speed and ease of use** are the key features of this simulator.
You can create, simulate and interact with your circuits within minutes, just drag components from the list, drop into the circuit, connect them and push the “power button” to see how it works.

Simulation speed is one of the most relevant characteristics of this simulator.
It has been deeply optimized to achieve excellent speeds and low cpu usage.

SimulIDE also features a code Editor and Debugger for Arduino, GcBasic, PIC asm, AVR asm and others. It is possible to write, compile and do basic debugging with breakpoints, watch registers and global variables.


## Building SimulIDE:

Build dependencies:

 - Qt5 dev packages
 - Qt5Core
 - Qt5Gui
 - Qt5Xml
 - Qt5Widgets
 - Qt5Concurrent
 - Qt5svg dev
 - Qt5 Multimedia dev
 - Qt5 Serialport dev
 - Qt5 qmake

 
Once installed go to build_XX folder, then:

```
$ qmake
$ make
```

In folder build_XX/executables/SimulIDE_x.x.x you will find executable and all files needed to run SimulIDE.



## Running SimulIDE:

Run time dependencies:

 - Qt5Core
 - Qt5Gui
 - Qt5Xml
 - Qt5svg
 - Qt5Widgets
 - Qt5Concurrent
 - Qt5 Multimedia
 - Qt5 Multimedia Plugins
 - Qt5 Serialport


No need for installation, place SimulIDE folder wherever you want and run the executable.


