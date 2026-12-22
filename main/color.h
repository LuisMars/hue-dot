// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// A positive mirek selects the Bridge's white-temperature mode. Otherwise
// hue is in degrees, saturation in percent, with hue -1 for no reading.
typedef struct { int hue, saturation, mirek; } Tone;
typedef struct { float x, y; } PointXY;
typedef struct { PointXY red, green, blue; } Gamut;

Tone from_xy(PointXY p);
PointXY to_xy(Tone tone, Gamut gamut);
int clamp_white(int mirek, int coolest, int warmest);
