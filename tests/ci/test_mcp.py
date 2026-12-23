#!/usr/bin/env python3
"""Drive SimulIDE through its MCP server and check the results as text."""

import argparse
import hashlib
import json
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
    equal(len(tools), 60)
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


def test_esp32_runs_micropython(mcp, tmp):
    try:
        request = urllib.request.Request(MICROPYTHON_URL, headers={"User-Agent": "Mozilla/5.0"})
        with urllib.request.urlopen(request, timeout=60) as response:
            data = response.read()
    except OSError as error:
        print("    SKIPPED, no download:", error)
        return
    equal(hashlib.sha256(data).hexdigest(), MICROPYTHON_SHA256)
    firmware = tmp / "micropython.bin"
    firmware.write_bytes((b"\xff" * 0x1000 + data).ljust(4 * 2**20, b"\xff"))   # Full flash image
    terminal = build_esp(mcp, "Esp32", firmware, "G01", "G03")
    wait_for_text(mcp, terminal, ">>>")
    mcp("serial_send", id=terminal, text="print(1234*5678)\r\n")
    wait_for_text(mcp, terminal, "7006652")
    mcp("set_power", on=False)


def test_esp32c3_boots(mcp, tmp):
    """The chip's own ROM reports on the serial port that there is no program."""
    image = bytearray(b"\xff" * 4 * 2**20)
    for offset in (0, 0x10000):   # Bootloader and application headers
        image[offset:offset + 8] = b"\xe9\x00\x02\x20\x00\x00\x00\x00"   # No segments
    firmware = tmp / "empty.bin"
    firmware.write_bytes(image)
    for _ in range(60):   # A new device each time: starting must not depend on luck
        terminal = build_esp(mcp, "Esp32C3", firmware, "G21", "G20")
        equal(mcp("serial_read", id=terminal)["text"], "")   # Nothing from the previous circuit
        wait_for_text(mcp, terminal, "rst:0x", step=5 * MS)
        mcp("set_power", on=False)


def test_quit(mcp, app):
    mcp("add_component", type="SerialTerm", x=0, y=0)
    mcp("quit_simulide")
    equal(app.proc.wait(timeout=20), 0)


def test_bad_firmware_is_reported(mcp, tmp):
    path = tmp / "bad.bin"
    path.write_bytes(b"not a flash image")
    mcp("new_circuit")
    esp = mcp("add_component", type="QemuDevice", name="Esp32", x=0, y=0)["id"]
    mcp("load_firmware", id=esp, path=str(path))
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
