#!/usr/bin/env python3
"""Drive SimulIDE through its MCP server and check the results as text."""

import argparse
import functools
import hashlib
import json
import math
import re
import shutil
import socket
import sys
import threading
import time
import traceback
import urllib.error
import urllib.request
from pathlib import Path

from app import App, run_main

ROOT = Path(__file__).resolve().parents[2]
BLINK_HEX = Path(__file__).with_name("pic16f877_blink.hex")
STM32_ECHO = ROOT / "plugins/stm32/resources/STM32/examples/serial_echo/stm32_serial_echo.sim2"
PIC_EXAMPLES = ROOT / "plugins/pic/resources/PIC/examples"
AVR_COUNTER = ROOT / "plugins/avr/resources/AVR/examples/mega328/mega328_usart/avr_usart-sender.hex"
I51_BLINK = ROOT / "plugins/i51/resources/MCS51/examples/mcs-51_blink/mcs-51_blink.hex"
STM32_BIN = next(STM32_ECHO.parent.rglob("serial_echo.ino.bin"))
MICROPYTHON_URL = "https://micropython.org/resources/firmware/ESP32_GENERIC-20260824-v1.29.0.bin"
MICROPYTHON_SHA256 = "e67ad6015a0a504c1fec9aa9bbf589d0432ed28e62546f4f8dd8a147f8bd95f6"
MS = 10**9   # picoseconds


class ToolError(Exception):
    pass


class Client:
    def __init__(self, port: int):
        self.url = f"http://127.0.0.1:{port}/mcp"

    def post(self, message: dict, **headers) -> dict:
        request = urllib.request.Request(
            self.url, data=json.dumps(message).encode(),
            headers={"Content-Type": "application/json", **headers})
        with urllib.request.urlopen(request, timeout=180) as response:
            return json.loads(response.read())

    def rpc(self, method: str, **params):
        reply = self.post({"jsonrpc": "2.0", "id": 1, "method": method, "params": params})
        return reply["result"]

    def __call__(self, tool: str, **arguments):
        result = self.rpc("tools/call", name=tool, arguments=arguments)
        text = result["content"][0]["text"]
        if result["isError"]:
            raise ToolError(text)
        return text if text.startswith("<") else json.loads(text)

    def fails(self, tool: str, expected: str, **arguments):
        try:
            result = self(tool, **arguments)
        except ToolError as error:
            assert expected in str(error), f"{tool}: unexpected error {error}"
        else:
            raise AssertionError(f"{tool} should have failed, returned {result}")


def equal(actual, expected):
    assert actual == expected, f"expected {expected!r}, got {actual!r}"


def near(actual, expected, tolerance):
    assert abs(actual - expected) <= tolerance, f"expected {expected}, got {actual}"


def pins(mcp, component):
    return {p["pin"][len(component) + 1:]: p for p in mcp("get_pins", id=component)["pins"]}


# --- Tests -------------------------------------------------------------------

def test_protocol(mcp):
    info = mcp.rpc("initialize", protocolVersion="2025-06-18", capabilities={},
                   clientInfo={"name": "test", "version": "1"})
    equal(info["serverInfo"]["name"], "simulide2")
    assert info["serverInfo"]["version"].startswith("2.1.0"), info
    tools = mcp.rpc("tools/list")["tools"]
    equal(len(tools), 61)
    status = mcp("simulide_status")
    assert re.fullmatch(r"mcp\d+", status["mcp_version"]), status
    assert info["serverInfo"]["version"].endswith("-" + status["mcp_version"]), info
    assert all(t["description"] and t["inputSchema"] for t in tools)
    mcp.fails("no_such_tool", "unknown tool")


def test_only_local_clients(mcp):
    ping = {"jsonrpc": "2.0", "id": 1, "method": "ping"}
    mcp.post(ping, Origin="http://localhost:3000")
    for headers in ({"Origin": "https://example.com"}, {"Origin": "null"},
                    {"Origin": "http://127.0.0.1.example.com"}, {"Host": "example.com"}):
        try:
            mcp.post(ping, **headers)
        except urllib.error.HTTPError as error:
            equal(error.code, 403)
        else:
            raise AssertionError(f"accepted {headers}")


def test_library(mcp):
    found = {e["name"]: e["type"] for e in mcp("list_library", filter="16F877")["library"]}
    equal(found.get("p16F877"), "MCU")
    everything = {e["name"]: e["type"] for e in mcp("list_library")["library"]}
    for name, kind in (("mega328", "MCU"), ("STM32F103C8", "QemuDevice"), ("Esp32", "QemuDevice")):
        equal(everything.get(name), kind)
    for name in ("Resistor", "Led", "Fixed Voltage"):
        equal(everything.get(name), name)


def build_blink(mcp):
    """5 V to MCLR, and RB1 through a resistor to a grounded LED."""
    mcp("new_circuit")
    mcu = mcp("add_component", type="MCU", name="p16F877", x=-160, y=-160)["id"]
    res = mcp("add_component", type="Resistor", x=-72, y=-104, props={"Resistance": "330 Ω"})["id"]
    led = mcp("add_component", type="Led", x=-24, y=-104, props={"Grounded": "true"})["id"]
    volt = mcp("add_component", type="Fixed Voltage", x=-200, y=-152,
               props={"Voltage": "5 V", "Out": "true"})["id"]
    for start, end in ((f"{volt}-outnod", f"{mcu}-MCLR"), (f"{mcu}-PB1", f"{res}-lPin"),
                       (f"{res}-rPin", f"{led}-lPin")):
        mcp("connect_pins", start=start, end=end)
    return mcu, res, led


def test_build_circuit(mcp):
    mcu, res, led = build_blink(mcp)
    equal(len(mcp("list_components")["components"]), 4)
    ends = {frozenset((n["start"], n["end"])) for n in mcp("read_nets")["nets"]}
    equal(len(ends), 3)
    assert frozenset((f"{mcu}-PORTB1", f"{res}-lPin")) in ends, ends   # Real name of PB1
    assert {"MCLR", "PORTB1"} <= set(pins(mcp, mcu))
    for alias in ("PB1", "RB1", "B1"):
        equal(mcp("read_pin_state", pin=f"{mcu}-{alias}")["pin"], f"{mcu}-PORTB1")
    assert "330" in mcp("get_property", id=res, prop="Resistance")["value"]
    assert 'CircId="p16F877' in mcp("get_circuit_xml")
    mcp.fails("read_voltage", "no such component", pin="nothing-PB1")
    mcp.fails("read_voltage", "Pins of this component: ", pin=f"{mcu}-PB9")
    mcp.fails("load_firmware", "file not found", id=mcu, path="/no/such/file.hex")
    mcp.fails("load_firmware", "not an MCU", id=res, path=str(BLINK_HEX))


def build_divider(mcp, lower, **props):
    """5 V through 1 kΩ to another component, that goes to ground."""
    mcp("new_circuit")
    volt = mcp("add_component", type="Fixed Voltage", x=-200, y=0,
               props={"Voltage": "5 V", "Out": "true"})["id"]
    upper = mcp("add_component", type="Resistor", x=-100, y=0, props={"Resistance": "1 kΩ"})["id"]
    lower = mcp("add_component", type=lower, x=0, y=0, props=props)["id"]
    ground = mcp("add_component", type="Ground", x=100, y=100)["id"]
    for start, end in ((f"{volt}-outnod", f"{upper}-lPin"), (f"{upper}-rPin", f"{lower}-lPin"),
                       (f"{lower}-rPin", f"{ground}-Gnd")):
        mcp("connect_pins", start=start, end=end)
    return lower


def test_resistance_formats(mcp):
    res = build_divider(mcp, "Resistor")
    for text, ohms in (
            ("330 Ω", 330), ("330Ω", 330), ("330", 330), ("330 ohm", 330), ("330 \u2126", 330),
            ("4.7 kΩ", 4700), ("4.7kΩ", 4700), ("4.7 k", 4700), ("4.7k", 4700), ("4.7K", 4700),
            ("4.7 K", 4700), ("4.7 KΩ", 4700), ("4700", 4700), ("4700 Ω", 4700), ("4.7e3", 4700),
            ("0.0047 MΩ", 4700), (" 4.7  kohms ", 4700), ("1M", 1e6), ("1 MΩ", 1e6),
            ("20000 mΩ", 20), ("4700", 4700), ("2200 ", 2200)):
        reply = mcp("set_property", id=res, prop="Resistance", value=text)
        near(reply["base_value"], ohms, ohms * 1e-6)
        equal(reply["base_unit"], "Ω")
        mcp("sim_run_for", ps=MS)
        expected = 5 * ohms / (1000 + ohms)
        near(mcp("read_voltage", pin=f"{res}-lPin")["voltage"], expected, expected * 0.001)
    names = mcp("get_properties", id=res)["props"]
    assert "Resistance" in names and "" not in names, names
    for text in ("", "abc", "2k2", "4R7", "1,5 kΩ", "10 V", "10 kV", "10 uF", "k", "1 kk", "1e999", "0x10"):
        mcp.fails("set_property", "invalid value", id=res, prop="Resistance", value=text)
        equal(mcp("get_property", id=res, prop="Resistance")["base_value"], 2200)
    mcp("set_power", on=False)


def test_capacitance_formats(mcp):
    cap = build_divider(mcp, "Capacitor")
    for text, farads in (
            ("10 µF", 1e-5), ("10uF", 1e-5), ("10 uF", 1e-5), ("10 \u03bcF", 1e-5), ("10u", 1e-5),
            ("0.01 mF", 1e-5), ("10000nF", 1e-5), ("1e-5 F", 1e-5), ("1e-5", 1e-5), ("100n", 1e-7)):
        reply = mcp("set_property", id=cap, prop="Capacitance", value=text)
        near(reply["base_value"], farads, farads * 1e-6)
        mcp("sim_run_for", ps=round(1000 * farads * 1e12))   # One time constant
        near(mcp("read_voltage", pin=f"{cap}-lPin")["voltage"], 5 * (1 - math.exp(-1)), 0.1)
        mcp("set_power", on=False)


def test_other_values(mcp, tmp):
    mcp("new_circuit")
    add = lambda kind, **props: mcp("add_component", type=kind, x=0, y=0, props=props)["id"]
    clock, terminal, led = add("Clock"), add("SerialTerm"), add("Led")
    for component, prop, text, value, unit in (
            (clock, "Freq", "16 MHz", 16e6, "Hz"), (clock, "Freq", "16MHz", 16e6, "Hz"),
            (clock, "Freq", "32768", 32768, "Hz"), (clock, "Voltage", "3300mV", 3.3, "V"),
            # These are always shown in the same unit
            (terminal, "Baudrate", "115200", 115200, "Bd"), (terminal, "Baudrate", "9600 _Bd", 9600, "Bd"),
            (terminal, "Baudrate", "19200 Bd", 19200, "Bd"), (terminal, "Baudrate", "57.6k", 57600, "Bd"),
            (terminal, "DataBits", "8 bits", 8, "bits")):
        reply = mcp("set_property", id=component, prop=prop, value=text)
        near(reply["base_value"], value, value * 1e-6)
        equal(reply["base_unit"], unit)
    mcp.fails("set_property", "must be an integer", id=terminal, prop="Baudrate", value="9600.5")
    mcp.fails("set_property", "'true' or 'false'", id=led, prop="Grounded", value="yes")
    mcp.fails("set_property", "Valid values: ", id=led, prop="Color", value="Pink")
    mcp.fails("set_property", "Properties of this component: ", id=led, prop="Colour", value="Red")
    mcp.fails("get_property", "Properties of this component: ", id=led, prop="Colour")
    equal(mcp("set_property", id=led, prop="Grounded", value=True)["value"], "true")   # Not only text
    equal(mcp("set_property", id=led, prop="Color", value="Red")["value"], "Red")

    sensor = add("DS18B20")
    for text in ("30 °C", "30 ºC", "30"):   # Two different characters
        equal(mcp("set_property", id=sensor, prop="Temp", value=text)["base_value"], 30)
        equal(mcp("get_properties", id=sensor)["props"]["Temp"], "30 °C")

    # A unit without base, as SimulIDE used to save it
    res = add("Resistor", Resistance="1 kΩ")
    path = tmp / "prefix.sim2"
    mcp("save_circuit", path=str(path))
    text = path.read_text(encoding="utf-8")
    assert 'Resistance="1 kΩ"' in text, text
    path.write_text(text.replace('Resistance="1 kΩ"', 'Resistance="1 k"'), encoding="utf-8")
    mcp("open_circuit", path=str(path))
    equal(mcp("get_property", id=res, prop="Resistance")["base_value"], 1000)
    equal(mcp("set_property", id=res, prop="Resistance", value="4700")["base_value"], 4700)


def test_wrong_component_is_not_created(mcp):
    mcp("new_circuit")
    first = mcp("add_component", type="Resistor", x=0, y=0, props={"Resistance": 470})
    equal(first["props"]["Resistance"]["base_value"], 470)
    for props, expected in (({"Resistence": "1 kΩ"}, "Properties of this component: "),
                            ({"Resistance": "2k2"}, "invalid value"),
                            ({"Resistance": "1 kΩ", "Show_id": "maybe"}, "'true' or 'false'"),
                            ({"Resistance": None}, "must be a string"), ("Resistance", "must be an object")):
        mcp.fails("add_component", expected, type="Resistor", x=80, y=0, props=props)
    # The emulators only allow one at a time, so nothing can be left behind
    mcp.fails("add_component", "file not found", type="QemuDevice", name="Esp32", x=0, y=0,
              props={"Program": "/no/such/file.bin"})
    esp = mcp("add_component", type="QemuDevice", name="Esp32", x=0, y=200)["id"]
    equal([c["id"] for c in mcp("list_components")["components"]], [first["id"], esp])
    mcp("undo")
    equal([c["id"] for c in mcp("list_components")["components"]], [first["id"]])
    mcp("undo")
    equal(mcp("list_components")["components"], [])
    mcp("redo")
    equal([c["id"] for c in mcp("list_components")["components"]], [first["id"]])


def test_every_component_can_be_read(mcp):
    """Reading the pins of an MCU that was never powered on used to crash."""
    count = 0
    for entry in mcp("list_library")["library"]:
        mcp("new_circuit")
        try:
            component = mcp("add_component", type=entry["type"], name=entry["name"], x=0, y=0)["id"]
        except ToolError:
            continue
        mcp("get_properties", id=component)
        for pin in mcp("get_pins", id=component)["pins"][:4]:
            mcp("read_pin_state", pin=pin["pin"])
        count += 1
    assert count > 260, count


def test_buttons_keys_and_current(mcp):
    res = build_divider(mcp, "Resistor", Resistance="4 kΩ")   # 1 mA
    volt = next(c["id"] for c in mcp("list_components")["components"] if c["type"] == "Fixed Voltage")
    push = mcp("add_component", type="Push", x=0, y=200, props={"Key": "a"})["id"]
    switch = mcp("add_component", type="Switch", x=200, y=200)["id"]
    load = mcp("add_component", type="Resistor", x=100, y=300, props={"Resistance": "1 kΩ"})["id"]
    ground = mcp("add_component", type="Ground", x=200, y=400)["id"]
    for start, end in ((f"{volt}-outnod", f"{push}-pinP0"), (f"{push}-switch0pinN", f"{switch}-pinP0"),
                       (f"{switch}-switch0pinN", f"{load}-lPin"), (f"{load}-rPin", f"{ground}-Gnd")):
        mcp("connect_pins", start=start, end=end)
    mcp("set_display", animate_current=True)

    def output():
        mcp("sim_run_for", ps=100 * MS)
        return round(mcp("read_voltage", pin=f"{load}-lPin")["voltage"], 1)

    mcp.fails("press_button", "simulation is off", id=push)
    mcp.fails("send_key", "simulation is off", key="a")
    equal(output(), 0)
    near(abs(mcp("read_current", pin=f"{res}-lPin")["current"]), 1e-3, 1e-5)
    mcp("press_button", id=push)
    equal(output(), 0)   # The switch is still open
    mcp("set_switch", id=switch, on=True)
    equal(output(), 5)
    near(abs(mcp("read_current", pin=f"{load}-lPin")["current"]), 5e-3, 5e-5)
    mcp("release_button", id=push)
    equal(output(), 0)
    mcp("send_key", key="a", pressed=True)
    equal(output(), 5)
    mcp("send_key", key="a", pressed=False)
    equal(output(), 0)
    mcp.fails("press_button", "not a push button", id=res)
    mcp.fails("set_switch", "not a switch", id=res, on=True)
    mcp("set_power", on=False)


def test_tunnel_duplicate_and_import(mcp, tmp):
    res = build_divider(mcp, "Resistor", Resistance="1 kΩ")
    path = tmp / "divider.sim2"
    mcp("save_circuit", path=str(path))
    copy = mcp("duplicate_component", id=res)["id"]
    equal(mcp("get_property", id=copy, prop="Resistance")["base_value"], 1000)
    ends = [mcp("add_component", type="Tunnel", x=x, y=200, props={"Name": "half"})["id"] for x in (0, 200)]
    mcp("connect_pins", start=f"{ends[0]}-pin", end=f"{res}-lPin")
    mcp("connect_pins", start=f"{ends[1]}-pin", end=f"{copy}-lPin")
    mcp("sim_run_for", ps=MS)
    near(mcp("read_voltage", pin=f"{copy}-rPin")["voltage"], 2.5, 0.01)
    mcp("set_power", on=False)
    before = {c["id"] for c in mcp("list_components")["components"]}
    added = mcp("import_circuit", path=str(path), dx=400, dy=80)["components"]
    equal([c["type"] for c in added], ["Fixed Voltage", "Resistor", "Resistor", "Ground"])
    equal((added[0]["x"], added[0]["y"]), (200, 80))
    ids = {c["id"] for c in added}
    assert len(ids) == 4 and not ids & before, (ids, before)
    equal({c["id"] for c in mcp("list_components")["components"]}, ids | before)
    mcp("sim_run_for", ps=MS)   # It is a separate circuit, and it works
    near(mcp("read_voltage", pin=f"{added[2]['id']}-lPin")["voltage"], 2.5, 0.01)
    mcp("set_power", on=False)
    mcp("undo")
    equal({c["id"] for c in mcp("list_components")["components"]}, before)


def test_import_keeps_the_firmware(mcp, tmp):
    mcu, _, _ = build_blink(mcp)
    mcp("load_firmware", id=mcu, path=str(BLINK_HEX))
    path = tmp / "folder" / "blink.sim2"
    path.parent.mkdir()
    mcp("save_circuit", path=str(path))
    mcp("new_circuit")
    added = mcp("import_circuit", path=str(path))["components"]
    mcu = next(c["id"] for c in added if c["type"] == "MCU")
    mcp("sim_run_for", ps=250 * MS, timeout_ms=120000)
    equal(mcp("read_pin_state", pin=f"{mcu}-PB1")["output_state"], True)
    mcp("set_power", on=False)


def test_avr_counts(mcp):
    """Sends a counter by the serial port and to PORTB, every 500 ms."""
    mcp("new_circuit")
    mcu = mcp("add_component", type="MCU", name="mega328", x=0, y=0)["id"]
    terminal = mcp("add_component", type="SerialTerm", x=-300, y=0, props={"Baudrate": "9600"})["id"]
    mcp("connect_pins", start=f"{mcu}-PD1", end=f"{terminal}-pin1")
    mcp("load_firmware", id=mcu, path=str(AVR_COUNTER))
    mcp("sim_run_for", ps=250 * MS, timeout_ms=60000)
    for count in range(4):
        equal(int(mcp("read_bus", pins=[f"{mcu}-PB{i}" for i in range(6)])["value"]), count)
        equal(mcp("read_ram", addr=0x25, len=1)["data_hex"], f"{count:02x}")   # PORTB
        mcp("sim_run_for", ps=500 * MS, timeout_ms=60000)
    equal(mcp("serial_read", id=terminal)["text"], "\x00\x01\x02\x03\x04")
    mcp("set_power", on=False)


def test_8051_blinks(mcp):
    mcp("new_circuit")
    mcu = mcp("add_component", type="MCU", name="8051", x=0, y=0)["id"]
    volt = mcp("add_component", type="Fixed Voltage", x=-200, y=0,
               props={"Voltage": "5 V", "Out": "true"})["id"]
    mcp("connect_pins", start=f"{volt}-outnod", end=f"{mcu}-PORTEEA")   # Use the internal memory
    mcp("load_firmware", id=mcu, path=str(I51_BLINK))
    wave = mcp("capture_waveform", pin=f"{mcu}-PORT10", samples=60, interval_ps=20 * MS)
    levels = "".join("1" if v > 2.5 else "0" for v in wave["voltages"])
    changes = [m.start() for m in re.finditer("(?<=0)1|(?<=1)0", levels)]
    halves = [b - a for a, b in zip(changes, changes[1:])]   # 260 ms each
    assert len(halves) >= 3 and all(12 <= h <= 14 for h in halves), levels
    mcp("set_power", on=False)


def test_text_displays(mcp):
    mcp("open_circuit", path=str(PIC_EXAMPLES / "16f690/lcd_test-p16f690/lcd_test-p16f690.sim1"))
    lcd = next(c["id"] for c in mcp("list_components")["components"] if c["type"] == "Hd44780")
    equal(mcp("read_display", id=lcd)["on"], False)
    seen = []
    for _ in range(60):
        mcp("sim_run_for", ps=200 * MS, timeout_ms=60000)
        lines = [line.rstrip() for line in mcp("read_display", id=lcd)["lines"]]
        if not seen or seen[-1] != lines:
            seen.append(lines)
        if lines[0] == "Cursor OFF":
            break
    print("   ", seen)
    for expected in (["START TEST", "DISPLAY ON"], ["Cursor ON", ""], ["Cursor OFF", ""]):
        assert expected in seen, seen
    mcp("set_power", on=False)

    mcp("new_circuit")
    add = lambda kind, x, y, name=None, **props: mcp(
        "add_component", type=kind, name=name or kind, x=x, y=y, props=props)["id"]
    mcu, lcd = add("QemuDevice", 0, 0, "STM32F103C8"), add("Aip31068_i2c", 300, 0)
    volt = add("Fixed Voltage", -300, 0, Voltage="3.3 V", Out="true")
    for y, mcu_pin, lcd_pin in ((-80, "PB6", "PinSCL"), (-120, "PB7", "PinSDA")):
        pull_up = add("Resistor", 200, y, Resistance="4.7k")
        mcp("connect_pins", start=f"{volt}-outnod", end=f"{pull_up}-lPin")
        mcp("connect_pins", start=f"{pull_up}-rPin", end=f"{lcd}-{lcd_pin}")
        mcp("connect_pins", start=f"{mcu}-{mcu_pin}", end=f"{lcd}-{lcd_pin}")
    mcp("load_firmware", id=mcu, path=str(next((ROOT / "plugins/stm32").rglob("i2c_lcd.ino.bin"))))
    mcp("sim_run_for", ps=600 * MS, timeout_ms=60000)
    equal(mcp("read_display", id=lcd)["lines"], ["   Hello, world!", " " * 16])
    mcp.fails("read_display", "not a text display", id=mcu)
    mcp("set_power", on=False)


def test_debugger(mcp, tmp):
    """The firmware is already compiled, so no compiler is needed."""
    example = PIC_EXAMPLES / "12F683/PWM_switch_Pic12F683/PWM_Switch_Pic12F683"
    source = tmp / "pwm.asm"
    for suffix in (".asm", ".hex", ".lst"):
        shutil.copy(example.with_suffix(suffix), source.with_suffix(suffix))
    code = source.read_text(errors="replace").splitlines()
    mcp("new_circuit")
    mcp.fails("debug_start", "debugger failed to start", path=str(source))   # No MCU
    mcp("add_component", type="MCU", name="p12F683", x=0, y=0)
    mcp("debug_start", path=str(source))
    lines = [mcp("debug_step") for _ in range(6)]
    equal([line["state"] for line in lines], ["paused"] * 6)
    text = [code[line["line"] - 1].split(";")[0].split() for line in lines]
    print("   ", text)
    assert ["MOVLW", "b'01100001'"] in text and ["MOVWF", "OSCCON"] in text, text
    target = next(i for i, line in enumerate(code, 1) if re.match(r"\s+CLRF\s+GPIO\b", line))
    equal(mcp("debug_breakpoints", lines=[target])["breakpoints"], [target])
    mcp("debug_run")
    for _ in range(50):
        state = mcp("debug_state")
        if state["state"] == "paused":
            break
        time.sleep(0.1)
    equal((state["state"], state["line"]), ("paused", target))
    mcp("debug_breakpoints", lines=[])
    mcp("debug_run")
    equal(mcp("debug_state")["state"], "running")
    equal(mcp("debug_pause")["state"], "paused")
    mcp("debug_stop")
    equal(mcp("debug_state")["started"], False)
    equal(mcp("get_sim_state")["state"], "stopped")
    # This listing has other format: it used to start, and then every step timed out
    i51 = tmp / "i51"
    i51.mkdir()
    for suffix in (".asm", ".hex", ".lst"):
        shutil.copy(I51_BLINK.with_suffix(suffix), i51)
    mcp("new_circuit")
    mcp("add_component", type="MCU", name="8051", x=0, y=0)
    mcp.fails("debug_start", "no line of the source", path=str(i51 / "mcs-51_blink.asm"))
    equal(mcp("debug_state")["started"], False)
    equal(mcp("get_sim_state")["state"], "stopped")


def test_messages_use_tool_names(mcp):
    """Clients only know the tools, not the commands behind them."""
    source = ROOT / "plugins/mcp/src"
    commands = set(re.findall(r'"cmd":"(\w+\.\w+)"', (source / "mcptools.cpp").read_text(encoding="utf-8")))
    assert len(commands) > 50, commands
    texts = [re.sub(r'"cmd":"[^"]*"', "", (source / "mcptools.cpp").read_text(encoding="utf-8"))]
    for path in source.glob("*.cpp"):
        texts += re.findall(r'throw(?:"(?:\\.|[^"\\])*"|[^;"])*;', path.read_text(encoding="utf-8"))
    assert len(texts) > 80, len(texts)
    for text in texts:
        assert not [c for c in commands if c in text], text


def test_several_wires_on_a_pin(mcp):
    """5 V feeding three resistors to ground, all wired to the same two pins."""
    mcp("new_circuit")
    volt = mcp("add_component", type="Fixed Voltage", x=-200, y=0,
               props={"Voltage": "5 V", "Out": "true"})["id"]
    ground = mcp("add_component", type="Ground", x=200, y=200)["id"]
    gnd_pin = mcp("get_pins", id=ground)["pins"][0]["pin"]
    resistors = [mcp("add_component", type="Resistor", x=0, y=60 * i,
                     props={"Resistance": "1 kΩ"})["id"] for i in range(3)]
    for res in resistors:
        mcp("connect_pins", start=f"{volt}-outnod", end=f"{res}-lPin")
        mcp("connect_pins", start=f"{res}-rPin", end=gnd_pin)
    mcp.fails("connect_pins", "same pin", start=gnd_pin, end=gnd_pin)
    mcp("sim_run_for", ps=MS)
    for res in resistors:
        near(mcp("read_voltage", pin=f"{res}-lPin")["voltage"], 5, 0.05)
        near(mcp("read_voltage", pin=f"{res}-rPin")["voltage"], 0, 0.05)
    mcp("set_power", on=False)
    # Both ends already wired: join two separate nets
    a, b = (mcp("add_component", type="Resistor", x=400, y=y)["id"] for y in (0, 80))
    mcp("connect_pins", start=f"{a}-lPin", end=f"{b}-lPin")
    mcp("connect_pins", start=f"{a}-lPin", end=f"{volt}-outnod")
    mcp("sim_run_for", ps=MS)
    near(mcp("read_voltage", pin=f"{b}-rPin")["voltage"], 5, 0.05)
    mcp("set_power", on=False)


def test_pic_blinks(mcp):
    mcu, res, led = build_blink(mcp)
    mcp("load_firmware", id=mcu, path=str(BLINK_HEX))
    mcp("set_display", animate_current=True)
    readings = []
    for step in (250, 500, 500, 500):   # The pin toggles every 500 ms
        mcp("sim_run_for", ps=step * MS, timeout_ms=120000)
        readings.append((mcp("read_pin_state", pin=f"{mcu}-PB1"),
                         mcp("read_voltage", pin=f"{led}-lPin")["voltage"]))
    print("   ", [(r["output_state"], round(r["voltage"], 3), round(v, 3)) for r, v in readings])
    equal([r["output_state"] for r, _ in readings], [True, False, True, False])
    for state, led_volts in readings:
        if state["output_state"]:
            assert state["voltage"] > 4, state
            assert 1.5 < led_volts < 3, led_volts
        else:
            near(state["voltage"], 0, 0.1)
    mcp.fails("load_firmware", "simulation is running", id=mcu, path=str(BLINK_HEX))
    mcp("set_power", on=False)


def test_run_for_is_exact(mcp):
    build_blink(mcp)
    equal(int(mcp("sim_run_for", ps=0)["time_ps"]), 1)   # Circuit time starts at 1
    expected = 1
    for step in [1, 999, 1234567, 50 * MS, 50 * MS + 1, 123456789] * 5:
        state = mcp("sim_run_for", ps=step)
        expected += step
        equal(int(state["time_ps"]), expected)
        equal(state["state"], "paused")
    # Also while it is running freely
    mcp("set_pause", on=False)
    time.sleep(0.3)
    mcp("sim_run_for", ps=MS)
    before = int(mcp("get_sim_state")["time_ps"])
    time.sleep(0.3)
    equal(int(mcp("get_sim_state")["time_ps"]), before)
    wave = mcp("capture_waveform", pin=mcp("list_wires")["wires"][0]["start"],
               samples=5, interval_ps=1000)
    equal([int(b - a) for a, b in zip(wave["times"], wave["times"][1:])], [1000] * 4)
    mcp("set_power", on=False)


def test_requests_wait_their_turn(mcp):
    build_blink(mcp)
    result = {}
    thread = threading.Thread(
        target=lambda: result.update(mcp("sim_run_for", ps=1000 * MS, timeout_ms=60000)))
    thread.start()
    time.sleep(0.3)
    mcp("new_circuit")   # Would destroy the circuit in the middle of the run
    thread.join(60)
    equal(int(result["time_ps"]), 1000 * MS + 1)
    equal(mcp("list_components")["components"], [])


def test_timeout_leaves_it_paused(mcp):
    build_blink(mcp)
    mcp.fails("sim_run_for", "timed out", ps=10**15, timeout_ms=300)
    time.sleep(0.3)
    equal(mcp("get_sim_state")["state"], "paused")
    mcp("set_power", on=False)


def test_rebuild_many_times(mcp):
    for _ in range(40):
        mcu, res, _ = build_blink(mcp)
        # A node in the middle: two wires on the same pin
        extra = mcp("add_component", type="Resistor", x=0, y=0)["id"]
        mcp("connect_pins", start=f"{extra}-lPin", end=f"{extra}-rPin")
        mcp("remove_component", id=res)
        mcp("undo")
    mcp("new_circuit")
    equal(mcp("list_components")["components"], [])
    equal(mcp("list_wires")["wires"], [])


def test_save_and_open(mcp, tmp):
    build_blink(mcp)
    path = tmp / "saved.sim2"
    mcp("save_circuit", path=str(path))
    mcp("new_circuit")
    mcp("open_circuit", path=str(path))
    equal(len(mcp("list_components")["components"]), 4)
    equal(len(mcp("list_wires")["wires"]), 3)


def wait_for_text(mcp, terminal, expected, tries=40, step=100 * MS):
    text = ""
    for _ in range(tries):
        mcp("sim_run_for", ps=step, timeout_ms=60000)
        text = mcp("serial_read", id=terminal)["text"]
        if expected in text:
            return text
    raise AssertionError(f"{expected!r} not received, got {text!r}")


def test_stm32_runs_firmware(mcp):
    mcp("open_circuit", path=str(STM32_ECHO))
    terminal = next(c["id"] for c in mcp("list_components")["components"]
                    if c["type"] == "SerialTerm")
    wait_for_text(mcp, terminal, "Serial echo Test")
    text = "if( a<b && c>d )  <b>&amp;</b>"   # The terminal used to read this as HTML
    mcp("serial_send", id=terminal, text=text)
    wait_for_text(mcp, terminal, text)
    time.sleep(13)   # The emulator used to exit when paused for more than 10 s
    mcp("serial_send", id=terminal, text="still here")
    wait_for_text(mcp, terminal, "still here")
    mcp("set_power", on=False)


def test_stm32_starts_every_time(mcp):
    for _ in range(40):
        mcp("open_circuit", path=str(STM32_ECHO))
        mcp("sim_run_for", ps=MS)
        mcp("set_power", on=False)


def build_esp(mcp, device, firmware, tx, rx):
    """An ESP32 out of reset with a serial terminal."""
    mcp("new_circuit")
    esp = mcp("add_component", type="QemuDevice", name=device, x=0, y=0)["id"]
    terminal = mcp("add_component", type="SerialTerm", x=-300, y=0,
                   props={"Baudrate": "115200 _Bd"})["id"]
    volt = mcp("add_component", type="Fixed Voltage", x=0, y=-300,
               props={"Voltage": "3.3 V", "Out": "true"})["id"]
    mcp("load_firmware", id=esp, path=str(firmware))
    for start, end in ((f"{volt}-outnod", f"{esp}-Rst"), (f"{esp}-{tx}", f"{terminal}-pin1"),
                       (f"{esp}-{rx}", f"{terminal}-pin0")):
        mcp("connect_pins", start=start, end=end)
    return terminal


@functools.lru_cache(maxsize=None)
def micropython_image():
    """Full flash image, or None if it can't be downloaded."""
    try:
        request = urllib.request.Request(MICROPYTHON_URL, headers={"User-Agent": "Mozilla/5.0"})
        with urllib.request.urlopen(request, timeout=60) as response:
            data = response.read()
    except OSError as error:
        print("    SKIPPED, no download:", error)
        return None
    equal(hashlib.sha256(data).hexdigest(), MICROPYTHON_SHA256)
    return (b"\xff" * 0x1000 + data).ljust(4 * 2**20, b"\xff")


def check_micropython(mcp, terminal):
    wait_for_text(mcp, terminal, ">>>")
    mcp("serial_send", id=terminal, text="print(1234*5678)\r\n")
    wait_for_text(mcp, terminal, "7006652")
    mcp("set_power", on=False)


def test_esp32_runs_micropython(mcp, tmp):
    if not micropython_image():
        return
    firmware = tmp / "micropython.bin"
    firmware.write_bytes(micropython_image())
    check_micropython(mcp, build_esp(mcp, "Esp32", firmware, "G01", "G03"))


def build_board(mcp, name, tx, rx, baudrate):
    """A development board with a serial terminal. It does not need anything else."""
    mcp("new_circuit")
    board = mcp("add_component", type="Subcircuit", name=name, x=0, y=0)["id"]
    terminal = mcp("add_component", type="SerialTerm", x=-300, y=0, props={"Baudrate": baudrate})["id"]
    mcp("connect_pins", start=f"{board}-{tx}", end=f"{terminal}-pin1")
    mcp("connect_pins", start=f"{board}-{rx}", end=f"{terminal}-pin0")
    return board, terminal


def test_esp32_board(mcp, tmp):
    if not micropython_image():
        return
    firmware = tmp / "micropython.bin"
    firmware.write_bytes(micropython_image())
    board, terminal = build_board(mcp, "DevkitC", "TX", "RX", "115200")
    mcp("load_firmware", id=board, path=str(firmware))
    check_micropython(mcp, terminal)


def test_board_pins_are_connected(mcp):
    """Each pin of a board is a tunnel with the same name inside. Without it, the pin does nothing."""
    not_used = {   # In the original: modules without supply, or pins that the chip does not have
        "Wroom32": {"3v3", "GND1", "GND2", "GND3", "NC"}, "D1_mini": {"A0"},
        "NodeMCU": {"DSV0", "DSV1", "En", "Vin"}, "Nucleo_F103RB": {"AREF", "NC"},
    }
    files = [f for folder in ("stm32/resources/STM32", "espressif/resources/ESP")
             for f in (ROOT / "plugins" / folder).rglob("*.sim2") if "examples" not in f.parts]
    assert len(files) == 11, files
    for file in files:
        text = file.read_text(encoding="utf-8", errors="replace")
        tunnels = dict(re.findall(r'<item itemtype="Tunnel" CircId="([^"]+)"[^>]*? Name="([^"]*)"', text))
        pins = set(re.findall(r"Pin; [^\n]*?id=([^;]+);", text)) or set(re.findall(r'<pin [^>]*id="([^"]*)"', text))
        assert pins, file
        equal((file.stem, pins - set(tunnels.values())), (file.stem, not_used.get(file.stem, set())))
        # Tunnels directly on a port of an STM32 must have its name
        for tunnel, port in re.findall(r'startpinid="(Tunnel-\d+)-pin" endpinid="STM32\w+-\d+-(P[A-D]\d+)"', text):
            name = tunnels[tunnel]
            if re.fullmatch(r"P[A-D]\d+", name):
                equal((file.stem, name[:2] + str(int(name[2:]))), (file.stem, port))


def test_stm32_board_supply_and_reset(mcp):
    board, terminal = build_board(mcp, "bluepill", "PA09", "PA10", "9600")
    mcp("load_firmware", id=board, path=str(STM32_BIN))
    load = mcp("add_component", type="Resistor", x=300, y=0, props={"Resistance": "1 kΩ"})["id"]
    push = mcp("add_component", type="Push", x=300, y=200)["id"]
    for start, end in ((f"{board}-3V31", f"{load}-lPin"), (f"{load}-rPin", f"{board}-GND2"),
                       (f"{board}-RST", f"{push}-pinP0"), (f"{push}-switch0pinN", f"{board}-GND0")):
        mcp("connect_pins", start=start, end=end)
    mcp("sim_run_for", ps=0)
    mcp("press_button", id=push)
    mcp("sim_run_for", ps=500 * MS, timeout_ms=60000)
    for pin, volts in (("3V30", 3.3), ("3V31", 3.3), ("3V32", 3.3), ("5V0", 5), ("GND0", 0), ("RST", 0)):
        near(mcp("read_voltage", pin=f"{board}-{pin}")["voltage"], volts, 0.05)
    near(mcp("read_voltage", pin=f"{load}-rPin")["voltage"], 0, 0.01)
    equal(mcp("serial_read", id=terminal)["text"].strip("\0"), "")   # In reset
    # The emulators do not start again when the reset is released, only with the simulation
    mcp("set_power", on=False)
    wait_for_text(mcp, terminal, "Serial echo Test")
    mcp("set_power", on=False)


def test_stm32_board(mcp, tmp):
    board, terminal = build_board(mcp, "bluepill", "PA09", "PA10", "9600")
    assert "Program" in mcp("get_properties", id=board)["props"]
    mcp.fails("set_property", "Program", id=board, prop="Programm", value="x")
    mcp.fails("load_firmware", "objcopy", id=board, path=str(BLINK_HEX))
    mcp("load_firmware", id=board, path=str(STM32_BIN))
    # Saving in another folder must not lose the firmware
    path = tmp / "some" / "folder" / "board.sim2"
    path.parent.mkdir(parents=True)
    mcp("save_circuit", path=str(path))
    mcp("new_circuit")
    mcp("open_circuit", path=str(path))
    wait_for_text(mcp, terminal, "Serial echo Test")
    mcp("serial_send", id=terminal, text="hello board")
    wait_for_text(mcp, terminal, "hello board")
    mcp("set_power", on=False)


def test_every_board_accepts_firmware(mcp, tmp):
    esp32, others = tmp / "esp32.bin", tmp / "others.bin"
    others.write_bytes(empty_esp32c3_image())
    image = bytearray(empty_esp32c3_image())
    image[0:8], image[0x1000:0x1008] = b"\xff" * 8, image[0:8]
    esp32.write_bytes(image)
    boards = [e for e in mcp("list_library")["library"] if e["type"] == "Subcircuit"]
    assert len(boards) >= 11, boards
    for board in boards:
        name, category = board["name"], board["category"]
        firmware = STM32_BIN if category == "STM32" else esp32 if category == "Esp32" else others
        mcp("new_circuit")
        chip = mcp("add_component", type="Subcircuit", name=name, x=0, y=0)["id"]
        factory = "factory_WROOM-02.bin" if name == "Esp01_AT" else ""
        assert mcp("get_property", id=chip, prop="Program")["value"].endswith(factory)
        mcp("load_firmware", id=chip, path=str(firmware))
        path = tmp / name / "saved.sim2"
        path.parent.mkdir()
        mcp("save_circuit", path=str(path))
        mcp("new_circuit")
        mcp("open_circuit", path=str(path))
        program = mcp("get_property", id=chip, prop="Program")["value"]
        equal((path.parent / program).resolve(), firmware.resolve())


def test_saving_elsewhere_keeps_the_firmware(mcp, tmp):
    mcu, _, _ = build_blink(mcp)
    mcp("load_firmware", id=mcu, path=str(BLINK_HEX))
    for folder in ("one", "two/three"):
        path = tmp / folder / "blink.sim2"
        path.parent.mkdir(parents=True)
        mcp("sim_run_for", ps=MS)
        mcp.fails("save_circuit", "simulation is running", path=str(path))
        mcp("set_power", on=False)
        mcp("save_circuit", path=str(path))
        mcp("sim_run_for", ps=MS)
        mcp("save_circuit")   # Same folder
        mcp("set_power", on=False)
    mcp("new_circuit")
    mcp("open_circuit", path=str(path))
    mcp("sim_run_for", ps=250 * MS, timeout_ms=120000)
    equal(mcp("read_pin_state", pin=f"{mcu}-PB1")["output_state"], True)
    mcp("set_power", on=False)


def empty_esp32c3_image() -> bytes:
    image = bytearray(b"\xff" * 4 * 2**20)
    for offset in (0, 0x10000):   # Bootloader and application headers
        image[offset:offset + 8] = b"\xe9\x00\x02\x20\x00\x00\x00\x00"   # No segments
    return bytes(image)


def test_esp32c3_boots(mcp, tmp):
    """The chip's own ROM reports on the serial port that there is no program."""
    firmware = tmp / "empty.bin"
    firmware.write_bytes(empty_esp32c3_image())
    for _ in range(60):   # A new device each time: starting must not depend on luck
        terminal = build_esp(mcp, "Esp32C3", firmware, "G21", "G20")
        equal(mcp("serial_read", id=terminal)["text"], "")   # Nothing from the previous circuit
        wait_for_text(mcp, terminal, "rst:0x", step=5 * MS)
        mcp("set_power", on=False)


def test_esp32s3_boots(mcp, tmp):
    firmware = tmp / "empty.bin"
    firmware.write_bytes(empty_esp32c3_image())   # The chip number is not checked before the message
    wait_for_text(mcp, build_esp(mcp, "Esp32S3", firmware, "G43", "G44"), "rst:0x")
    mcp("set_power", on=False)
    board, terminal = build_board(mcp, "Esp32S3_devkitC", "TX", "RX", "115200")
    mcp("load_firmware", id=board, path=str(firmware))
    wait_for_text(mcp, terminal, "rst:0x")
    mcp("set_power", on=False)


def test_quit(mcp, app):
    mcp("add_component", type="SerialTerm", x=0, y=0)
    mcp("quit_simulide")
    equal(app.proc.wait(timeout=20), 0)


def test_bad_firmware_is_reported(mcp, tmp):
    bad = tmp / "bad.bin"
    bad.write_bytes(b"not a firmware image")
    mcp("new_circuit")
    for device, expected in (("Esp32", "0x1000 bootloader.bin"), ("Esp32C3", "0x0 bootloader.bin"),
                             ("Esp32S3", "0x0 bootloader.bin"), ("STM32F103C8", "objcopy")):
        chip = mcp("add_component", type="QemuDevice", name=device, x=0, y=0)["id"]
        mcp.fails("load_firmware", expected, id=chip, path=str(bad))
        mcp.fails("load_firmware", expected, id=chip, path=str(BLINK_HEX))
        mcp.fails("set_property", expected, id=chip, prop="Program", value=str(bad))
        equal(mcp("get_property", id=chip, prop="Program")["value"], "")
        mcp("remove_component", id=chip)


def test_firmware_that_does_not_start(mcp, tmp):
    firmware = tmp / "empty.bin"
    firmware.write_bytes(empty_esp32c3_image())
    mcp("new_circuit")
    esp = mcp("add_component", type="QemuDevice", name="Esp32C3", x=0, y=0)["id"]
    mcp("load_firmware", id=esp, path=str(firmware))
    firmware.write_bytes(b"not a flash image")   # Changed after it was checked
    mcp.fails("sim_run_for", "did not start", ps=MS, timeout_ms=60000)
    mcp("set_power", on=False)
    equal(mcp("get_sim_state")["state"], "stopped")


def test_dialogs_do_not_block(mcp):
    """The ESP8266 ROM is not distributed, and SimulIDE says so in a dialog."""
    mcp("new_circuit")
    mcp("add_component", type="Subcircuit", name="Esp01_AT", x=0, y=0)
    mcp.fails("sim_run_for", "ESP8266 ROM not installed", ps=MS, timeout_ms=5000)
    equal(len(mcp("list_components")["components"]), 1)


# --- Runner ------------------------------------------------------------------

def free_port() -> int:
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def is_listening(port: int) -> bool:
    try:
        socket.create_connection(("127.0.0.1", port), timeout=1).close()
        return True
    except OSError:
        return False


def wait_for(condition, app, seconds, what):
    deadline = time.monotonic() + seconds
    while not condition():
        assert app.running(), f"SimulIDE exited with code {app.proc.returncode}"
        assert time.monotonic() < deadline, f"timeout: {what}"
        time.sleep(0.2)


def check_off_by_default(exe):
    port = free_port()
    with App(exe, env={"SIMULIDE_MCP": "", "SIMULIDE_MCP_PORT": str(port)}) as app:
        wait_for(lambda: "NEW CIRCUIT" in app.log(), app, 60, "start")
        time.sleep(4)
        assert app.running()
        assert not is_listening(port), "the server must be off unless requested"


def check_port_in_use(exe):
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        sock.listen()
        env = {"SIMULIDE_MCP": "1", "SIMULIDE_MCP_PORT": str(sock.getsockname()[1])}
        with App(exe, env=env) as app:
            equal(app.proc.wait(timeout=60), 2)


def check_leftover_backup(exe):
    port = free_port()
    app = App(exe, env={"SIMULIDE_MCP": "1", "SIMULIDE_MCP_PORT": str(port)})
    (app.config / "backup.sim2").write_text("<circuit>\n</circuit>")
    with app:
        wait_for(lambda: is_listening(port), app, 60, "MCP port")
        Client(port)("list_components")
        equal(len(list(app.config.glob("backup-*.sim2"))), 1)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--only", default="", help="run the tests whose name contains this")
    args = parser.parse_args()
    failed = []

    def attempt(name, function, *arguments):
        if args.only not in name:
            return
        start = time.monotonic()
        try:
            function(*arguments)
            print(f"ok    {name} ({time.monotonic() - start:.1f} s)", flush=True)
        except Exception as error:   # Report every failure, not only the first
            failed.append(name)
            print(f"FAIL  {name}: {type(error).__name__}: {error}", flush=True)
            if not isinstance(error, (AssertionError, ToolError)):
                traceback.print_exc(file=sys.stdout)

    for check in (check_off_by_default, check_port_in_use, check_leftover_backup):
        attempt(check.__name__, check, args.exe)

    for name, test in [(n, f) for n, f in globals().items() if n.startswith("test_")]:
        # A new process each time, so a crash is blamed on the right test
        port = free_port()
        env = {"SIMULIDE_MCP": "1", "SIMULIDE_MCP_PORT": str(port)}
        before = len(failed)
        with App(args.exe, env=env) as app:
            def run():
                wait_for(lambda: is_listening(port), app, 60, "MCP port")
                names = test.__code__.co_varnames[1:test.__code__.co_argcount]
                extra = [{"tmp": app.tmp, "app": app}[n] for n in names]
                try:
                    test(Client(port), *extra)
                finally:
                    time.sleep(0.2)
                    if not app.running() and test is not test_quit:
                        raise AssertionError(f"SimulIDE died with code {app.proc.returncode}")
            attempt(name, run)
            if len(failed) > before:
                print("----- last log lines -----", *app.log().splitlines()[-40:],
                      "--------------------------", sep="\n", flush=True)

    print("MCP tests:", f"{len(failed)} FAILED: {', '.join(failed)}" if failed else "all passed")
    return 1 if failed else 0


if __name__ == "__main__":
    run_main(main)
