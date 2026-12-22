# SPDX-License-Identifier: GPL-3.0-or-later
"""Only the glass and physical buttons live here. LVGL renders the actual app."""
from ctypes import CDLL, c_void_p, string_at
from pathlib import Path
import sys
import time

device = CDLL(str(Path(__file__).resolve().parents[1] / "build-sim/device.so"))
device.tick.restype = c_void_p
device.touch.restype = device.ui_key.restype = device.device_start.restype = None
device.device_start("--setup" in sys.argv)
keys = {"Left": 0, "Right": 1, "Up": 2, "Down": 3, "Return": 4, "space": 4, "BackSpace": 5}


def image(ms):
    data = device.tick(ms)
    if data:
        return b"P6\n410 502\n255\n" + string_at(data, 410 * 502 * 3)


if "--smoke" in sys.argv:
    image(40)
    first = image(180)
    assert first and b"\xff\xc6\x53" in first
    device.touch(150, 139, 1)
    device.touch(150, 139, 0)
    first = image(50)
    device.touch(205, 283, 1)
    device.touch(205, 283, 0)
    image(50)
    off = image(180)

    def pixel(frame, x, y):
        at = len(frame) - 410*502*3 + (y*410+x)*3
        return frame[at:at+3]

    panel = bytes.fromhex("242b32")
    assert pixel(first, 154, 265) != panel and pixel(off, 154, 265) == panel
    assert pixel(first, 126, 265) != pixel(first, 283, 265)
    for x in (126, 283):
        assert pixel(off, x, 265) == pixel(first, x, 265)
    device.ui_key(keys["Right"])
    other = image(50)
    assert other and other != off
    print("Desktop renderer, touch and keyboard simulation passed")
    sys.exit()

import tkinter as tk

try:
    root = tk.Tk()
except tk.TclError as exc:
    sys.exit(f"Cannot open the simulator window ({exc}). Run from a desktop terminal or use --smoke.")
root.title("Light Remote   /   Simulator")
root.resizable(False, False)
root.configure(bg="black")
screen = tk.Label(root, bg="black", borderwidth=0, highlightthickness=0)
screen.pack(padx=18, pady=(16, 8))
screen.bind("<ButtonPress-1>", lambda e: device.touch(e.x, e.y, 1))
screen.bind("<B1-Motion>", lambda e: device.touch(e.x, e.y, 1))
screen.bind("<ButtonRelease-1>", lambda e: device.touch(e.x, e.y, 0))
root.bind("<KeyPress>", lambda e: device.ui_key(keys[e.keysym]) if e.keysym in keys else None)
root.bind("<Escape>", lambda e: root.destroy())
controls = tk.Canvas(root, width=410, height=152, bg="black", highlightthickness=0)
controls.pack()


def button(x, y, label, key, color="#242b32", radius=23):
    controls.create_oval(x-radius, y-radius, x+radius, y+radius, fill=color, outline="", tags=key)
    controls.create_text(x, y, text=label, font=("sans", 16, "bold"), fill="white", tags=key)
    controls.tag_bind(key, "<Button-1>", lambda event: device.ui_key(keys[key]))


button(110, 30, "↑", "Up")
button(110, 120, "↓", "Down")
button(65, 75, "←", "Left")
button(155, 75, "→", "Right")
button(320, 42, "A", "Return", "#1466d7", 30)
button(277, 106, "B", "BackSpace", "#bc3933", 30)
tk.Label(root, text="Arrows to navigate     Space for A     Backspace for B",
         bg="black", fg="#adb9c2", font=("sans", 10)).pack(pady=(8, 20))
last = time.monotonic()


def update():
    global last
    now = time.monotonic()
    data = image(max(1, int(1000 * (now-last))))
    last = now
    if data:
        screen.photo = tk.PhotoImage(data=data, format="PPM")
        screen.configure(image=screen.photo)
    root.after(16, update)


update()
root.mainloop()
