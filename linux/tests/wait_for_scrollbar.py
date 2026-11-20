"""Wait for the active file-list thumb on the smoke test's 24-bit Xvfb screen."""

import ctypes as c
import sys
import time


window, x, y, height = map(int, sys.argv[1:])
x11 = c.CDLL("libX11.so.6")


def bind(name, result, *arguments):
    function = getattr(x11, name)
    function.restype = result
    function.argtypes = arguments
    return function


open_display = bind("XOpenDisplay", c.c_void_p, c.c_char_p)
get_image = bind("XGetImage", c.c_void_p, c.c_void_p, c.c_ulong, c.c_int, c.c_int,
                 c.c_uint, c.c_uint, c.c_ulong, c.c_int)
get_pixel = bind("XGetPixel", c.c_ulong, c.c_void_p, c.c_int, c.c_int)
destroy_image = bind("XDestroyImage", c.c_int, c.c_void_p)
close_display = bind("XCloseDisplay", c.c_int, c.c_void_p)

display = open_display(None)
if not display:
    sys.exit("UI smoke test: cannot open X display to check the file listing")
try:
    deadline = time.monotonic() + 5
    while time.monotonic() < deadline:
        # The selected file can place the thumb anywhere along this strip.
        image = get_image(display, window, x, y, 1, height, 0xffffff, 2)  # ZPixmap
        if image:
            try:
                if any(get_pixel(image, 0, row) in (0x808080, 0x9e9e9e, 0xb9b9b9)
                       for row in range(height)):
                    break
            finally:
                destroy_image(image)
        time.sleep(0.025)
    else:
        sys.exit("UI smoke test: timed out waiting for the scrollable file listing")
finally:
    close_display(display)
