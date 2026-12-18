#!/usr/bin/env python3
"""A stand-in for xdg-desktop-portal that reports a system accent color (org.freedesktop.appearance).

Usage: accent_portal.py <log file> <state file>. The state file holds "<r> <g> <b>" (0..1 floats); it is read at start
and re-read twice a second: a change is announced with SettingChanged, like a desktop does when the user picks another
accent. The color scheme is reported as "no preference" (the application forces its own variant).
Owns org.freedesktop.portal.Desktop on the session bus ($DBUS_SESSION_BUS_ADDRESS). Needs python3-gobject (Gio)."""
import importlib
import sys
from typing import Any

# PyGObject ships no type stubs; load it dynamically so that the strict type check does not depend on it being installed.
gi: Any = importlib.import_module("gi")
gi.require_version("Gio", "2.0")
Gio: Any = importlib.import_module("gi.repository.Gio")
GLib: Any = importlib.import_module("gi.repository.GLib")

LOG = sys.argv[1]
STATE = sys.argv[2]
NS = "org.freedesktop.appearance"
XML = """<node>
  <interface name="org.freedesktop.portal.Settings">
    <property name="version" type="u" access="read"/>
    <method name="ReadAll">
      <arg type="as" direction="in"/><arg type="a{sa{sv}}" direction="out"/>
    </method>
    <method name="Read">
      <arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/>
    </method>
    <signal name="SettingChanged"><arg type="s"/><arg type="s"/><arg type="v"/></signal>
  </interface>
</node>"""

conn_ref: list[Any] = []
current: list[tuple[float, float, float]] = [(0.0, 0.0, 0.0)]


def log(line: str) -> None:
    with open(LOG, "a") as f:
        f.write(line + "\n")


def read_state() -> tuple[float, float, float]:
    try:
        with open(STATE) as f:
            r, g, b = (float(v) for v in f.read().split())
            return r, g, b
    except (OSError, ValueError):
        return current[0]


def accent_variant() -> Any:
    return GLib.Variant("(ddd)", current[0])


def values() -> dict[str, Any]:
    return {"color-scheme": GLib.Variant("u", 0), "accent-color": accent_variant()}


def on_call(conn: Any, sender: str, path: str, iface: str, method: str, params: Any, inv: Any) -> None:
    log(method)
    if method == "ReadAll":
        wanted = params.unpack()[0]
        out = {NS: values()} if (not wanted or NS in wanted or NS + ".*" in wanted) else {}
        inv.return_value(GLib.Variant("(a{sa{sv}})", (out,)))
    elif method == "Read":
        ns, key = params.unpack()
        if ns == NS and key in values():
            # The original Read wraps the value in a second variant (the portal's own quirk, kept by clients)
            inv.return_value(GLib.Variant("(v)", (GLib.Variant("v", values()[key]),)))
        else:
            inv.return_dbus_error("org.freedesktop.portal.Error.NotFound", "no such setting")
    else:
        inv.return_dbus_error("org.freedesktop.portal.Error.NotAllowed", method)


def on_get(conn: Any, sender: str, path: str, iface: str, prop: str) -> Any:
    return GLib.Variant("u", 2)


def poll() -> bool:
    new = read_state()
    if new != current[0] and conn_ref:
        current[0] = new
        conn_ref[0].emit_signal(None, "/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings",
                                "SettingChanged", GLib.Variant("(ssv)", (NS, "accent-color", accent_variant())))
        log("changed")
    return True


def on_bus(conn: Any, name: str) -> None:
    conn_ref.append(conn)
    current[0] = read_state()
    info = Gio.DBusNodeInfo.new_for_xml(XML)
    conn.register_object("/org/freedesktop/portal/desktop", info.interfaces[0], on_call, on_get, None)


def on_acquired(conn: Any, name: str) -> None:
    open(LOG, "a").close()
    log("ready")


def on_lost(conn: Any, name: str) -> None:
    loop.quit()


loop: Any = GLib.MainLoop()
Gio.bus_own_name(Gio.BusType.SESSION, "org.freedesktop.portal.Desktop", Gio.BusNameOwnerFlags.NONE, on_bus,
                 on_acquired, on_lost)
GLib.timeout_add(500, poll)
loop.run()
