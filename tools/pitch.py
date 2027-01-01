"""The painted pitch, shared by the VDP2 map and the VDP1 floor panels."""
from math import cos, pi, sin

HALF_WIDTH, HALF_LENGTH = 91, 188  # flat ground, in world units
STRIPE = 11.75
DARK, LIGHT, DARK_BLADE, LIGHT_BLADE, WHITE, BLUE, ORANGE, AMBER, BLUE_TURF, ORANGE_TURF = range(10)
COLORS = ["#176b45", "#22895a", "#135d3c", "#2b9866", "#f4f7e4", "#29ccff", "#ff762c",
          "#ffc23c", "#1c7a78", "#6f7a3c"]


def stripe(z):
    return int(z // STRIPE) % 2


def paint(draw, scale_x, scale_z, origin_x, origin_z, lines=True):
    """Draw everything above the grass. The VDP1 panels are too coarse for
    lines: src/field_lines.c draws those as polygons."""
    def at(x, z):
        return origin_x + x*scale_x, origin_z + z*scale_z

    def rect(x0, z0, x1, z1, color):
        xs, zs = zip(at(x0, z0), at(x1, z1))
        draw.rectangle((round(min(xs)), round(min(zs)), round(max(xs)) - 1, round(max(zs)) - 1), fill=color)

    def hexagon(radius, color):
        draw.polygon([at(radius*cos(k*pi/3), radius*sin(k*pi/3)) for k in range(6)], fill=color)

    # The goal area has a tint of its team, which reads from far away.
    for side, tint in ((-1, BLUE_TURF), (1, ORANGE_TURF)):
        rect(-32.7, side*166.5, 32.7, side*HALF_LENGTH, tint)
    if lines:
        w = 1
        rect(-HALF_WIDTH, -w, HALF_WIDTH, w, WHITE)
        draw.ellipse((*at(-24.5, -24.5), *at(24.5, 24.5)), outline=WHITE, width=round(scale_x))
        for side, team in ((-1, BLUE), (1, ORANGE)):
            end = side*HALF_LENGTH
            for x in (-1, 1):
                rect(x*HALF_WIDTH, 0, x*(HALF_WIDTH - w), end, team)
                rect(x*44.5, side*141, x*(44.5 - w), end, WHITE)
                rect(x*32.7, side*166.5, x*(32.7 - w), end, team)
            rect(-HALF_WIDTH, side*186, HALF_WIDTH, end, team)
            rect(-44.5, side*141, 44.5, side*142, WHITE)
            rect(-32.7, side*166.5, 32.7, side*167.5, team)
    hexagon(13, AMBER)
    hexagon(9.5, LIGHT)
    hexagon(2.5, WHITE)
