"""Build the arena's 16-color RBG0 floor and the VDP1 surface textures."""
from pathlib import Path
from random import Random
from PIL import Image, ImageDraw

import pitch

OUT = Path(__file__).resolve().parents[1] / "assets/stadium"
BLUE = "#29ccff"
ORANGE = "#ff762c"
WHITE = "#e4fff7"
DARK = "#101d35"
TEAMS = {"blue": BLUE, "orange": ORANGE}


def field():
    # 8 dots per unit, map center at (256,256), positive world Z down the bitmap.
    palette = ["#0b1424", "#153744", "#136657", "#147460", "#18806a", "#1b8b74",
               "#29997d", "#51b7a1", WHITE, BLUE, ORANGE, "#1b607e", "#963f25",
               "#1d354d", "#43647a", "#8bdfcf"]
    turf = Image.new("P", (512, 512), 1)
    turf.putpalette(bytes.fromhex("".join(c[1:] for c in palette)))
    draw = ImageDraw.Draw(turf)
    rng = Random(42)
    for y in range(64,448):
        for x in range(128,384):
            tone = 3 + (y//32)%2
            if rng.randrange(6) == 0:
                tone += rng.choice((-1,1))
            turf.putpixel((x,y), tone)
    for side, team, shade in [(-1,9,11),(1,10,12)]:
        line = 256 + 192*side
        draw.rectangle((216,min(line,line+24*side),295,max(line,line+24*side)),fill=shade)
        draw.rectangle((128,min(line,line-5*side),383,max(line,line-5*side)),fill=team)
        draw.rectangle((176,min(line,line-44*side),336,max(line,line-44*side)),outline=8,width=2)
        draw.rectangle((216,min(line,line-24*side),296,max(line,line-24*side)),outline=8,width=2)
        for x in (144,352):
            for k in range(3):
                y = 256+side*(118+k*10)
                draw.line([(x,y),(x+8,y-5*side),(x+16,y)],fill=team,width=3)
    for x in (160,352):
        for y in (160,352):
            draw.ellipse((x-6,y-6,x+6,y+6),fill=13,outline=15,width=2)
            draw.ellipse((x-2,y-2,x+2,y+2),fill=8)
    draw.rectangle((128,64,383,447),outline=8,width=2)
    draw.line((128,256,383,256),fill=8,width=2)
    draw.ellipse((216,216,296,296),outline=8,width=3)
    draw.ellipse((249,249,263,263),fill=8)
    turf.save(OUT/"field.png")
    # The four-by-four panels on each half share the same texel density.
    for team in TEAMS:
        # Turf only. src/field_lines.c draws the markings: a painted line one
        # texel wide stretches into a white slab next to the camera.
        floor = Image.new("P", (256,192))
        floor.putpalette(bytes.fromhex("".join(c[1:] for c in pitch.COLORS)))
        for y in range(192):
            for x in range(256):
                tone = pitch.DARK if (y//12)%2 else pitch.LIGHT
                if rng.randrange(14) == 0:
                    tone = rng.choice((pitch.DARK, pitch.LIGHT_BLADE) if tone == pitch.LIGHT
                                      else (pitch.DARK_BLADE, pitch.LIGHT))
                floor.putpixel((x,y), tone)
        # Blue covers z = 0 to -188 from the top down, orange 188 to 0.
        pitch.paint(ImageDraw.Draw(floor), 256/182, -192/188, 128, 0 if team == "blue" else 192, lines=False)
        floor.convert("RGB").save(OUT/f"floor_{team}.png")
    # The first pixel occupies the high nibble of a VDP2 bitmap byte.
    pixels = turf.tobytes()
    assert max(pixels) < 16
    (OUT/"field.bin").write_bytes(bytes(a<<4 | b for a,b in zip(pixels[::2],pixels[1::2])))
    words = []
    for shade in palette:
        r,g,b = bytes.fromhex(shade[1:])
        words.append((r>>3) | (g>>3)<<5 | (b>>3)<<10)
    (OUT/"field.pal").write_bytes(b"".join(word.to_bytes(2,"big") for word in words))


def stands():
    rng = Random(88)
    for name, color in TEAMS.items():
        audience = Image.new("RGB",(128,32),DARK)
        draw = ImageDraw.Draw(audience)
        for row in range(4):
            for col in range(32):
                x,y = 4*col, row*8+rng.randrange(2)
                shirt = rng.choice([color,color,WHITE,"#506287","#22416c","#994066","#1a3659"])
                draw.rectangle((x+1,y+2,x+2,y+3),fill=rng.choice(["#fbd4ad","#a96f5e","#dc9a78"]))
                draw.rectangle((x,y+4,x+3,y+6),fill=shirt)
                if rng.randrange(9)==0:
                    draw.line((x,y+4,x,y+1),fill=shirt)
        audience.save(OUT/f"crowd_{name}.png")
        sign = Image.new("RGB",(128,16),DARK)
        draw = ImageDraw.Draw(sign)
        draw.rectangle((0,0,127,1),fill=color)
        draw.rectangle((0,14,127,15),fill=color)
        for x in range(0,128,32):
            for offset in (0,8,16):
                a = x+offset
                draw.polygon([(a+2,4),(a+7,4),(a+13,8),(a+7,12),(a+2,12),(a+8,8)],fill=color)
        sign.save(OUT/f"sign_{name}.png")
        banner = Image.new("RGB",(128,16),DARK)
        draw = ImageDraw.Draw(banner)
        glyphs = {
            "S":"111100111001111", "A":"010101111101101", "T":"111010010010010",
            "U":"101101101101111", "R":"110101110101101", "N":"101111111111101",
        }
        for index,letter in enumerate("SATURN"):
            for bit, value in enumerate(glyphs[letter]):
                if value == "1":
                    x,y = 41+index*8+bit%3*2,3+bit//3*2
                    draw.rectangle((x,y,x+1,y+1),fill=WHITE)
        for x in (10,96):
            draw.polygon([(x,3),(x+16,3),(x+22,8),(x+16,13),(x,13),(x+6,8)],fill=color)
        banner.save(OUT/f"score_{name}.png")
        net = Image.new("RGB",(64,32),"#091326")
        draw = ImageDraw.Draw(net)
        for x in range(0,64,4):
            draw.line((x,0,x,31),fill="#2d4057")
        for y in range(0,32,4):
            draw.line((0,y,63,y),fill="#2d4057")
        draw.rectangle((0,0,63,31),outline=color)
        net.save(OUT/f"net_{name}.png")
    for name, color in TEAMS.items():
        ramp = Image.new("RGB", (128,16), "#203753")
        draw = ImageDraw.Draw(ramp)
        draw.line((0,1,127,1), fill="#557693")
        for x in range(0,128,16):
            draw.line((x,0,x,15), fill=DARK)
            draw.line((x+1,14,x+14,14), fill=color)
        ramp.resize((128,32), Image.Resampling.NEAREST).save(OUT/f"ramp_{name}.png")
    # The VDP2 blends the entire pane with the NBG0 backdrop. Paint a soft
    # highlight across the pane and a thin bright edge at the joints.
    for name, base in [("glass", (30,108,164)), ("canopy", (36,88,148))]:
        pane = Image.new("RGB", (64,64))
        for y in range(64):
            for x in range(64):
                diagonal = abs(x + y//2 - 42)
                light = max(0, 16-diagonal) * 3 + max(0, 5-abs(diagonal-19))*3
                pane.putpixel((x,y), tuple(min(c+light,255) for c in base))
        draw = ImageDraw.Draw(pane)
        draw.rectangle((0,0,63,63), outline="#b5eaff")
        draw.line((1,1,62,1),fill="#80dfff")
        draw.line((1,1,1,62),fill="#80dfff")
        pane.save(OUT/f"{name}.png")
    # Far city panorama. The four sides share this repeating skyline.
    # Thin, isolated lights disappear at grazing angles, so group windows
    # by floor and keep the contrast with the building face modest.
    sky = Image.new("RGB", (256,128))
    draw = ImageDraw.Draw(sky)
    for y in range(128):
        t = min(y/96, 1)
        draw.line((0,y,255,y), fill=(int(14+32*t),int(33+55*t),int(73+66*t)))
    city = Random(971)
    for layer in range(2):
        x = 0
        while x < 252:
            width = city.randrange(10,21)
            top = city.randrange(67,95) + 15*layer
            if x == 0 or x+width >= 250:
                top = 89 + 15*layer
            end = min(x+width,255)
            facade = "#263a61" if not layer else "#162442"
            draw.rectangle((x,top,end,127),fill=facade)
            draw.rectangle((x+2,top-2,end-2,top),fill=facade)
            draw.rectangle((x,top,min(x+2,end),127),fill="#1c2f52")
            if not layer and end-x >= 14:
                draw.rectangle((x+4,top-5,end-5,top-3),fill="#25365a")
                draw.line((x+5,top-5,end-6,top-5),fill="#50779e")
            for y in range(top+4,128,5):
                color = city.choice(["#43658c","#537fa0","#6086a5","#897d77"])
                if city.random() < .22:
                    continue
                for col in range(x+4,end-3,6):
                    if city.random() < .8:
                        draw.rectangle((col,y,min(col+3,end-2),y+2),fill=color)
            x += width+city.randrange(2,6)
    sky.save(OUT/"skyline.png")
    lights = Image.new("RGB",(64,16),DARK)
    draw = ImageDraw.Draw(lights)
    for x in range(0,64,8):
        for y in range(0,16,8):
            draw.rectangle((x+1,y+1,x+6,y+6),fill="#94cbff")
            draw.rectangle((x+2,y+2,x+5,y+5),fill=WHITE)
    lights.save(OUT/"lights.png")


if __name__ == "__main__":
    field()
    stands()
