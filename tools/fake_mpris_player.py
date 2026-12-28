#!/usr/bin/env python3
"""Fake MPRIS player for end-to-end testing of the rebuild.

Serves org.mpris.MediaPlayer2.fakeplayer with a track list; cycles tracks
every 20 s so cover lookup + presence updates can be observed.

Usage: python3 fake_mpris_player.py [--bus-suffix fakeplayer] [--art-url URL]
"""
import sys, time, argparse
import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

DBusGMainLoop(set_as_default=True)

TRACKS = [
    {
        "title": "Dance Monkey",
        "artist": ["Tones And I"],
        "album": "Dance Monkey - Single",
        "length_us": 210_000_000,
    },
    {
        "title": "Faded",
        "artist": ["Alan Walker"],
        "album": "Different World",
        "length_us": 212_000_000,
    },
]

class FakePlayer(dbus.service.Object):
    def __init__(self, bus, path, art_url, source_url=""):
        super().__init__(bus, path)
        self.source_url = source_url
        self.idx = 0
        self.status = "Playing"
        self.position_us = 0
        self.last_tick = time.monotonic()
        self.rate = 1.0
        self.art_url = art_url

    @dbus.service.method(dbus.PROPERTIES_IFACE, in_signature="ss", out_signature="v")
    def Get(self, interface, prop):
        return self.GetAll(interface)[prop]

    @dbus.service.method(dbus.PROPERTIES_IFACE, in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        now = time.monotonic()
        self.position_us += int((now - self.last_tick) * 1e6 * self.rate)
        self.last_tick = now
        t = TRACKS[self.idx % len(TRACKS)]
        if interface == "org.mpris.MediaPlayer2":
            return {
                "Identity": dbus.String(IDENTITY),
                "DesktopEntry": dbus.String("fakeplayer"),
            }
        md = {
            "xesam:title": dbus.String(t["title"]),
            "xesam:artist": dbus.Array(t["artist"], signature="s"),
            "xesam:album": dbus.String(t["album"]),
            "mpris:length": dbus.Int64(t["length_us"]),
        }
        if self.art_url:
            md["mpris:artUrl"] = dbus.String(self.art_url)
        if self.source_url:
            md["xesam:url"] = dbus.String(self.source_url)
        return {
            "Metadata": dbus.Dictionary(md, signature="sv"),
            "PlaybackStatus": dbus.String(self.status),
            "Rate": dbus.Double(self.rate),
            "Position": dbus.Int64(self.position_us),
            "CanControl": dbus.Boolean(True),
        }

    @dbus.service.method(dbus.PROPERTIES_IFACE, in_signature="ssv")
    def Set(self, interface, prop, value):
        if prop == "Rate":
            self.rate = float(value)

    @dbus.service.signal(dbus.PROPERTIES_IFACE, signature="sa{sv}as")
    def PropertiesChanged(self, interface, changed, invalidated):
        pass

    def cycle(self):
        self.idx += 1
        self.position_us = 0
        self.PropertiesChanged("org.mpris.MediaPlayer2.Player",
                               {"Metadata": dbus.Dictionary({}, signature="sv")}, [])
        GLib.idle_add(self.emit_state)

    def emit_state(self):
        self.PropertiesChanged("org.mpris.MediaPlayer2.Player",
                               self.GetAll("org.mpris.MediaPlayer2.Player"), [])
        return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--bus-suffix", default="fakeplayer")
    ap.add_argument("--art-url", default="https://is1-ssl.mzstatic.com/image/thumb/Music115/v4/7d/6b/d8/7d6bd825-5a6f-2ba4-7cba-a0a40a2d1e28/19UMGIM84985.rgb.jpg/100x100bb.jpg")
    ap.add_argument("--cycle-seconds", type=int, default=20)
    ap.add_argument("--title", default=None)
    ap.add_argument("--artist", default=None)
    ap.add_argument("--album", default=None)
    ap.add_argument("--identity", default="FakePlayer")
    ap.add_argument("--url", default="", help="xesam:url (web player source)")
    args = ap.parse_args()
    if args.title:
        TRACKS[0]["title"] = args.title
        TRACKS[0]["artist"] = [args.artist or "Unknown Artist"]
        TRACKS[0]["album"] = args.album or ""

    bus = dbus.SessionBus()
    name = f"org.mpris.MediaPlayer2.{args.bus_suffix}"
    bus.request_name(name, dbus.bus.NAME_FLAG_REPLACE_EXISTING)
    global IDENTITY
    IDENTITY = args.identity
    player = FakePlayer(bus, "/org/mpris/MediaPlayer2", args.art_url, args.url)
    print(f"serving {name} (Ctrl+C to stop)", flush=True)

    def cycle():
        player.cycle()
        return True

    GLib.timeout_add_seconds(args.cycle_seconds, cycle)
    loop = GLib.MainLoop()
    try:
        loop.run()
    except KeyboardInterrupt:
        pass

if __name__ == "__main__":
    main()
