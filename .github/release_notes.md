SimulIDE with a built in MCP server, so AI agents can build circuits, load firmware and read the results as text.

| File | System |
|---|---|
| `*-x86_64.AppImage` | Linux with glibc 2.35 or newer. Make it executable and run it |
| `*-Win64.zip` | Windows 10 or 11. Unzip it and run `simulide.exe` |
| `SHA256SUMS` | Checksums |

## What is new

* Development boards can be programmed: `bluepill`, `Nucleo_F103RB`, `DevkitC`, `Esp32C3_SuperMini` and the rest.
* Values such as `4.7k` or `10uF` work, and unclear ones are an error instead of a different value.
* `read_display` returns the text of character LCDs, without screenshots.
* Firmware is checked when it is loaded, and it is not lost when the circuit is saved in another folder.
* Reading the pins of an AVR that is off no longer closes SimulIDE, and imported circuits get their own ids.
* SimulIDE updated with 21 fixes by its author.

Changes for existing clients: a number without a prefix is now in base units (`16` is 16 Hz), `add_component` fails if a property is wrong, `import_circuit` returns the new components, and buttons can only be pressed with the simulation on.

## Use

All the microcontroller plugins and the MCP plugin are included. Start it with `SIMULIDE_MCP=1`, or press the MCP button in the toolbar, and see the README to connect a client.

This is an unofficial build of a development version of [SimulIDE](https://github.com/Arcachofo/SimulIDE-dev), so please report problems in this repository. Licensed under AGPL 3.0; see `THIRD_PARTY_NOTICES.md` for the rest.
