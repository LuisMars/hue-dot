// SPDX-License-Identifier: GPL-3.0-or-later
#include "color.h"
#include <math.h>

int clamp_white(int mirek, int coolest, int warmest)
{
    if (mirek < coolest) return coolest;
    return mirek > warmest ? warmest : mirek;
}

static float linear(float c)
{
    return c <= .04045f ? c / 12.92f : powf((c + .055f) / 1.055f, 2.4f);
}

static float gamma_channel(float c)
{
    if (c <= 0) return 0;
    return c <= .0031308f ? c * 12.92f : 1.055f * powf(c, 1.f / 2.4f) - .055f;
}

static float cross(PointXY a, PointXY b, PointXY p)
{
    return (b.x-a.x)*(p.y-a.y) - (b.y-a.y)*(p.x-a.x);
}

// Clip an out-of-gamut choice to the nearest point of the bulb's triangle.
// A group may have no shared gamut. Let its Bridge handle each member.
static PointXY clip(PointXY p, Gamut g)
{
    PointXY v[] = {g.red,g.green,g.blue,g.red};
    float area = cross(v[0],v[1],v[2]);
    if (fabsf(area) < .00001f) return p;
    PointXY best = p;
    int outside = 0;
    float distance = 3;
    for (int i=0; i<3; ++i) {
        PointXY a = v[i], b = v[i+1];
        if (cross(a,b,p)*area < 0) outside = 1;
        float dx = b.x-a.x, dy = b.y-a.y;
        float t = ((p.x-a.x)*dx + (p.y-a.y)*dy) / (dx*dx + dy*dy);
        t = fmaxf(0,fminf(1,t));
        PointXY q = {a.x+t*dx,a.y+t*dy};
        float d = (p.x-q.x)*(p.x-q.x) + (p.y-q.y)*(p.y-q.y);
        if (d < distance) { best=q; distance=d; }
    }
    return outside ? best : p;
}

// sRGB, D65. Brightness is an independent Hue resource property.
PointXY to_xy(Tone tone, Gamut gamut)
{
    float h = tone.hue/60.f, s = tone.saturation/100.f;
    float lo = 1-s, mid = 1-s*fabsf(fmodf(h,2)-1);
    float rgb[][3] = {{1,mid,lo},{mid,1,lo},{lo,1,mid},
                      {lo,mid,1},{mid,lo,1},{1,lo,mid}};
    const float *channels = rgb[(tone.hue % 360 + 360) % 360 / 60];
    float r=linear(channels[0]), g=linear(channels[1]), b=linear(channels[2]);
    float x = .4124564f*r + .3575761f*g + .1804375f*b;
    float y = .2126729f*r + .7151522f*g + .0721750f*b;
    float z = .0193339f*r + .1191920f*g + .9503041f*b;
    return clip((PointXY){x/(x+y+z),y/(x+y+z)},gamut);
}

Tone from_xy(PointXY p)
{
    if (!(p.x >= 0 && p.y > 0 && p.x+p.y <= 1.001f)) return (Tone){.hue=-1};
    float x=p.x, y=p.y, z=1-x-y;
    float r=3.2404542f*x - 1.5371385f*y - .4985314f*z;
    float g=-.9692660f*x + 1.8760108f*y + .0415560f*z;
    float b=.0556434f*x - .2040259f*y + 1.0572252f*z;
    float peak = fmaxf(r,fmaxf(g,b));
    if (peak <= 0) return (Tone){.hue=-1};
    r=gamma_channel(r/peak);
    g=gamma_channel(g/peak);
    b=gamma_channel(b/peak);
    float hi=fmaxf(r,fmaxf(g,b)), d=hi-fminf(r,fminf(g,b));
    if (d < .005f) return (Tone){0};
    float h = hi == r ? (g-b)/d : hi == g ? 2+(b-r)/d : 4+(r-g)/d;
    return (Tone){.hue=((int)lroundf(60*h)+360)%360, .saturation=(int)lroundf(100*d/hi)};
}
