#!/usr/bin/env python3
"""A stand-in for xdg-desktop-portal that only exists to notice print requests.

It owns org.freedesktop.portal.Desktop on the session bus ($DBUS_SESSION_BUS_ADDRESS), exports
org.freedesktop.portal.Print (PreparePrint / Print) and appends one line per call to the log file given as argv[1].
Every call fails, so an application that wrongly goes through the portal shows nothing instead of a dialog.
Used by scenarios_print.py to prove that printing stays in-process. Needs python3-gobject (Gio)."""
import sys

import gi

gi.require_version("Gio", "2.0")
from gi.repository import Gio, GLib  # noqa: E402

LOG = sys.argv[1]
XML = """<node>
  <interface name="org.freedesktop.portal.Print">
    <property name="version" type="u" access="read"/>
    <method name="PreparePrint">
      <arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="a{sv}" direction="in"/>
      <arg type="a{sv}" direction="in"/><arg type="a{sv}" direction="in"/><arg type="o" direction="out"/>
    </method>
    <method name="Print">
      <arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="h" direction="in"/>
      <arg type="a{sv}" direction="in"/><arg type="o" direction="out"/>
    </method>
  </interface>
</node>"""


def log(line):
    with open(LOG, "a") as f:
        f.write(line + "\n")


def on_call(conn, sender, path, iface, method, params, inv):
    log(f"{iface}.{method}")
    inv.return_dbus_error("org.freedesktop.portal.Error.NotAllowed", "fake portal: " + method)


def on_get(conn, sender, path, iface, prop):
    return GLib.Variant("u", 3)


def on_bus(conn, name):
    info = Gio.DBusNodeInfo.new_for_xml(XML)
    conn.register_object("/org/freedesktop/portal/desktop", info.interfaces[0], on_call, on_get, None)


loop = GLib.MainLoop()
Gio.bus_own_name(Gio.BusType.SESSION, "org.freedesktop.portal.Desktop", Gio.BusNameOwnerFlags.NONE, on_bus,
                 lambda c, n: (open(LOG, "a").close(), log("ready")), lambda c, n: loop.quit())
loop.run()
