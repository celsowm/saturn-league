"""Run with Blender in background mode. Local axes: +Y forward, +Z up."""
from math import cos, sin, tau
from pathlib import Path
import sys

import bpy
import bmesh
from mathutils import Vector

OUT = Path(__file__).resolve().parents[1] / "assets/cars"
OUT.mkdir(parents=True, exist_ok=True)
GAME_ONLY = "--game-only" in sys.argv
COLORS = {
    "blue": "148ffa", "navy": "1340a1", "sky": "49d9ff", "gold": "ffca32",
    "red": "f13924", "wine": "99222b", "coral": "ff6941", "cream": "fff1cd",
    "glass": "17253c", "reflection": "3d6481", "rubber": "161c28",
    "tread": "282f3a", "metal": "697990", "silver": "bfcbdc",
    "lamp": "deffff", "tail": "ff493b", "dark": "0b1120", "fire": "ff9521",
}


PAINT_HEIGHT = 72    # 64 x 72 stays within the 8192 texels the game recolours


def color(hex_value):
    # Blender stores the pixels of an sRGB image as they are, without converting.
    return tuple(int(hex_value[i:i+2], 16) / 255 for i in (0, 2, 4))


SHADES = (.44, .55, .66, .76, .86, .95, 1, 1)
GLOSS = (0, 0, 0, 0, 0, 0, .16, .38)    # how far the top levels go to white


def palette():
    # Each 8x4 tile holds one painted surface at one of eight light levels.
    image = bpy.data.images.new("Paint", width=64, height=PAINT_HEIGHT, alpha=False)
    pixels = []
    for y in range(PAINT_HEIGHT):
        for x in range(64):
            row, shade = y // 4, x // 8
            base = color(list(COLORS.values())[row]) if row < len(COLORS) else (0, 0, 0)
            pixels.extend([*(c*SHADES[shade]*(1-GLOSS[shade]) + GLOSS[shade] for c in base), 1])
    image.pixels[:] = pixels
    image.filepath_raw = str(OUT / "paint.png")
    image.file_format = "PNG"
    image.save()
    image.pack()
    material = bpy.data.materials.new("Paint")
    nodes = material.node_tree.nodes
    tex = nodes.new("ShaderNodeTexImage")
    tex.image = image
    tex.interpolation = "Closest"
    tex.location = (-500, 200)
    shader = nodes.get("Principled BSDF")
    shader.inputs["Roughness"].default_value = .62
    material.node_tree.links.new(tex.outputs["Color"], shader.inputs["Base Color"])
    return material


def part(name, vertices, faces, paints, facing=None):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(vertices, [], faces)
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
    if facing:
        # A lone face has no inside for Blender to find. The game culls the back.
        bm.normal_update()
        for face in bm.faces:
            if face.normal.dot(Vector(facing)) < 0:
                face.normal_flip()
    bm.to_mesh(mesh)
    bm.free()
    mesh.update()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    obj.data.materials.append(paint)
    uv = mesh.uv_layers.new(name="Paint")
    for face, pigment in zip(mesh.polygons, paints, strict=True):
        normal = face.normal
        light = normal.dot(Vector((-.44, -.32, .84)))
        shade = 5 if pigment in ("lamp", "tail", "fire") else max(0, min(7, int(3.9 + light * 3.4)))
        row = list(COLORS).index(pigment)
        for loop, (u, v) in zip(face.loop_indices, [(1,1), (7,1), (7,7), (1,7)]):
            uv.data[loop].uv = ((shade * 8 + u) / 64, (row * 4 + (1 if v == 1 else 3)) / PAINT_HEIGHT)
    return obj


def hull(name, sections, sides, caps):
    # Cross sections run from rear to nose. Each ring has a flat bottom and bevelled shoulders.
    vertices = []
    for y, width, bottom, shoulder, top, bevel in sections:
        vertices.extend([(-width,y,bottom), (width,y,bottom), (width,y,shoulder),
                         (width-bevel,y,top), (-width+bevel,y,top), (-width,y,shoulder)])
    faces, colors = [], []
    for i, palette in enumerate(sides):
        for j, pigment in enumerate(palette):
            a, b = 6*i+j, 6*i+(j+1)%6
            faces.append((a, b, b+6, a+6))
            colors.append(pigment)
    for offset, pigment in [(0, caps[0]), (len(vertices)-6, caps[1])]:
        faces.extend([(offset, offset+1, offset+2, offset+5),
                      (offset+2, offset+3, offset+4, offset+5)])
        colors.extend([pigment, pigment])
    part(name, vertices, faces, colors)


def box(name, x, y, z, w, length, height, pigment):
    vertices = [(x + dx*w/2, y + dy*length/2, z + dz*height/2)
                for dz in (-1,1) for dy in (-1,1) for dx in (-1,1)]
    faces = [(0,1,3,2),(4,5,7,6),(0,1,5,4),(2,3,7,6),(0,2,6,4),(1,3,7,5)]
    part(name, vertices, faces, [pigment]*6)


def decal(name, x, y, z, width, height, pigment, axis):
    # Flush trim has a single visible face. Its winding points away from the car.
    direction = 1 if (x if axis == "side" else y) > 0 else -1
    points = []
    for u, v in [(-1,-1), (1,-1), (1,1), (-1,1)]:
        offset = u * width / 2 * direction
        points.append((x, y+offset, z+v*height/2) if axis == "side"
                      else (x-offset, y, z+v*height/2))
    part(name, points, [(0,1,2,3)], [pigment],
         (direction,0,0) if axis == "side" else (0,direction,0))


def stripe_on(name, x, width, back, front, pigment):
    # Flat paint just above a horizontal or sloping panel: (y, z) at both ends.
    part(name, [(x-width/2,*back),(x+width/2,*back),(x+width/2,*front),(x-width/2,*front)],
         [(0,1,2,3)], [pigment], (0,0,1))


RAIO_WHEEL, BRASA_WHEEL = .42, .45


def wheel(side, y, radius, accent, compact, distant=False):
    # An eight-sided tyre with one hubcap. Wheels are small on screen, so they
    # stay cheap.
    segments = 8
    hub = radius*cos(tau/20)

    def ring(x, r, count=segments, turn=0):
        return [(side*x, y + radius*r*cos(tau*k/count + turn), hub + radius*r*sin(tau*k/count + turn))
                for k in range(count)]

    vertices = ring(.68, 1) + ring(1.03, 1)
    faces = [(k, (k+1)%segments, (k+1)%segments+segments, k+segments) for k in range(segments)]
    colors = ["rubber" if distant else "tread"]*segments
    for k in range(1, segments-1, 2):
        faces.append((segments, segments+k, segments+k+1, segments+k+2))
        colors.append("metal" if distant else "rubber")
    objects = [part("Wheel", vertices, faces, colors)]
    if not distant:
        objects.append(part("Wheel cap", ring(1.05, .62, 4, tau/8), [(0,1,2,3)], ["silver"], (side,0,0)))
    for item in objects:
        item["axle"] = y
        item["side"] = side


def arch(side, y, radius, top, pigment, edge, lod=False):
    # A flare hugging the top of one wheel. The game turns whatever is in the
    # wheel's space, so it stays above the tyre.
    near, far = radius + .045, radius + .12
    inner, outer = .62, 1.07
    low = top - .34
    outline = [(-far, low), (-near*.62, top), (near*.62, top), (far, low)]
    points = [(side*x, y+dy, z) for dy, z in outline for x in (inner, outer)]
    part("Fender", points, [(0,1,3,2), (2,3,5,4), (4,5,7,6)], [pigment]*3, (0,0,1))
    if lod:
        return
    under = [(-far+.09, low), (-near*.58, top-.10), (near*.58, top-.10), (far-.09, low)]
    band = [(side*outer, y+dy, z) for dy, z in outline] + [(side*outer, y+dy, z) for dy, z in under]
    part("Fender lip", band, [(i, i+1, i+5, i+4) for i in range(3)], [edge]*3, (side,0,0))


def check_wheel_space(radius):
    # Must match the test in animate_wheels (src/main.c).
    hub = radius*cos(tau/20)
    for obj in bpy.context.scene.collection.objects:
        if obj.name.startswith("Wheel"):
            continue
        for vertex in obj.data.vertices:
            x, y, z = obj.matrix_world @ vertex.co
            if abs(x) >= .67 and abs(abs(y) - .94) <= hub + .02 and z <= 2*hub + .02:
                raise SystemExit(f"{obj.name} reaches into a wheel: {x:.2f} {y:.2f} {z:.2f}")


def shell(name, sections, panels, caps):
    # A lofted body, rear to nose. Each section is (y, floor, [(x, z) x 3]):
    # the side at the sill, at the shoulder and the edge of the top.
    vertices = []
    for y, floor, (sill, shoulder, top) in sections:
        half = [(sill[0], floor), sill, shoulder, top]
        vertices.extend((x, y, z) for x, z in half)
        vertices.extend((-x, y, z) for x, z in reversed(half))
    ring = 8
    pigments = [panels[1], panels[2], panels[3], panels[4], panels[3], panels[2], panels[1], panels[0]]
    faces, colors = [], []
    for i in range(len(sections)-1):
        for j in range(ring):
            a, b = ring*i+j, ring*i+(j+1)%ring
            faces.append((a, b, b+ring, a+ring))
            colors.append(pigments[j])
    for offset, pigment in [(0, caps[0]), (ring*(len(sections)-1), caps[1])]:
        faces.extend([(offset+0, offset+1, offset+6, offset+7), (offset+1, offset+2, offset+5, offset+6),
                      (offset+2, offset+3, offset+4, offset+5)])
        colors.extend([pigment]*3)
    part(name, vertices, faces, colors)


def canopy(sections, roof, pillar):
    # The greenhouse, rear to nose: (y, z of the base, half width at the base,
    # z of the top, half width of the top).
    vertices = []
    for y, low, wide, high, narrow in sections:
        vertices.extend([(wide, y, low), (narrow, y, high), (-narrow, y, high), (-wide, y, low)])
    faces, colors = [], []
    last = len(sections)-2
    for i in range(len(sections)-1):
        a, b = 4*i, 4*i+4
        faces.extend([(a, a+1, b+1, b), (a+1, a+2, b+2, b+1), (a+2, a+3, b+3, b+2)])
        top = "reflection" if i == last else "glass" if i == 0 else roof
        colors.extend(["glass", top, "glass"])
    part("Cabin", vertices, faces, colors)
    # Painted pillars over the corners of the windscreen.
    (y0, low0, wide0, high0, narrow0), (y1, low1, wide1, high1, narrow1) = sections[-2], sections[-1]
    for side in (-1,1):
        part("Pillar", [(side*(narrow0+.004), y0, high0+.006), (side*(narrow0-.07), y0, high0+.006),
                        (side*(wide1-.08), y1, low1+.006), (side*(wide1+.004), y1, low1+.006)],
             [(0,1,2,3)], [pillar], (0,0,1))


# The game's painter sorts faces in coarse depth steps, and the later face wins
# a tie. Build the body first and the trim that sits on it afterwards.
def car(truck, compact=False):
    (truck_body if truck else sports_body)()
    radius = BRASA_WHEEL if truck else RAIO_WHEEL
    for side in (-1,1):
        for y in (-.94,.94):
            wheel(side,y,radius,"cream" if truck else "gold",compact)
        for y in (-.94,.94):
            if truck:
                arch(side,y,radius,1.04,"red","dark")
            else:
                arch(side,y,radius,.95,"blue","navy")
    check_wheel_space(radius)


def sports_body():
    # A low wedge: the nose dips between the front arches and the tail kicks up.
    shell("Body", [
        (-1.46, .30, ((.60,.40), (.62,.70), (.46,.80))),
        (-1.00, .24, ((.62,.38), (.64,.76), (.48,.84))),
        (-.52, .17, ((.64,.34), (.66,.68), (.50,.76))),
        (-.46, .15, ((.86,.30), (.84,.54), (.54,.70))),
        (.40, .15, ((.86,.30), (.82,.50), (.52,.66))),
        (.52, .17, ((.64,.34), (.66,.58), (.48,.66))),
        (1.00, .20, ((.64,.34), (.64,.50), (.44,.58))),
        (1.56, .17, ((.60,.24), (.56,.32), (.38,.36))),
    ], ["dark","navy","blue","sky","blue"], ["navy","blue"])
    canopy([(-1.00, .80, .46, .83, .34), (-.52, .74, .54, 1.12, .36), (.02, .68, .54, 1.12, .36),
            (.66, .61, .50, .63, .40)], "blue", "navy")
    stripe_on("Roof stripe",0,.26,(-.50,1.126),(.00,1.126),"cream")
    stripe_on("Hood stripe",0,.30,(.70,.655),(1.00,.595),"cream")
    stripe_on("Nose stripe",0,.30,(1.00,.595),(1.53,.382),"cream")
    for side in (-1,1):
        decal("Side stripe",side*.868,-.03,.39,.80,.09,"gold","side")
        box("Splitter tip",side*.66,1.53,.17,.40,.20,.06,"gold")
        box("Wing support",side*.34,-1.30,.92,.08,.14,.30,"dark")
        box("Wing tip",side*.94,-1.40,1.08,.07,.38,.26,"gold")
    box("Splitter",0,1.52,.15,.96,.16,.06,"dark")
    box("Diffuser",0,-1.48,.28,1.16,.10,.10,"dark")
    box("Wing",0,-1.40,1.08,1.84,.34,.075,"sky")
    for side in (-1,1):
        decal("Headlight",side*.34,1.562,.30,.28,.09,"lamp","front")
        box("Thruster",side*.32,-1.50,.47,.40,.12,.26,"silver")
        decal("Nozzle",side*.32,-1.562,.47,.30,.18,"dark","rear")
        decal("Core",side*.32,-1.565,.47,.19,.11,"fire","rear")
    decal("Tail light",0,-1.466,.69,1.04,.09,"tail","rear")


def truck_body():
    # A short, tall muscle pickup: blunt nose, upright cab and an open bed.
    shell("Body", [
        (-1.46, .32, ((.60,.44), (.64,.82), (.54,.90))),
        (-.52, .24, ((.64,.38), (.66,.80), (.56,.90))),
        (-.46, .20, ((.88,.34), (.86,.66), (.62,.86))),
        (.46, .20, ((.88,.34), (.86,.66), (.62,.86))),
        (.54, .24, ((.64,.38), (.66,.76), (.54,.88))),
        (1.20, .26, ((.64,.40), (.66,.70), (.52,.84))),
        (1.52, .30, ((.60,.38), (.60,.62), (.48,.70))),
    ], ["dark","wine","red","coral","red"], ["wine","red"])
    canopy([(-.56, .88, .58, .90, .50), (-.46, .88, .60, 1.46, .48), (.18, .88, .60, 1.46, .48),
            (.62, .86, .58, .88, .52)], "cream", "cream")
    stripe_on("Roof stripe",0,.32,(-.44,1.468),(.16,1.468),"red")
    stripe_on("Hood stripe",0,.32,(.68,.884),(1.18,.848),"cream")
    stripe_on("Bed",0,.96,(-1.40,.905),(-.62,.912),"dark")
    for side in (-1,1):
        decal("Side stripe",side*.874,0,.50,.86,.11,"cream","side")
        box("Bed rail",side*.52,-1.02,.94,.13,.84,.12,"red")
        box("Stack",side*.46,-.70,1.16,.14,.14,.58,"silver")
        box("Roof light",side*.34,.14,1.53,.28,.14,.11,"lamp")
        box("Roll post",side*.52,-1.34,1.02,.10,.10,.24,"silver")
    box("Roll bar",0,-1.34,1.16,1.14,.10,.10,"silver")
    box("Intake",0,.92,.93,.52,.44,.14,"dark")
    box("Grille",0,1.54,.48,.86,.06,.26,"dark")
    for x in (-.28,-.09,.09,.28):
        decal("Grille bar",x,1.572,.48,.06,.22,"silver","front")
    box("Bumper",0,1.56,.28,1.30,.14,.14,"metal")
    box("Rear bumper",0,-1.52,.40,1.30,.12,.15,"metal")
    for side in (-1,1):
        decal("Headlight",side*.44,1.524,.62,.20,.12,"lamp","front")
        decal("Tail light",side*.44,-1.466,.70,.28,.16,"tail","rear")
        box("Thruster",side*.28,-1.58,.40,.30,.08,.20,"dark")
        decal("Core",side*.28,-1.625,.40,.18,.10,"fire","rear")


def distant(truck):
    # The same silhouette and paint in about a third of the faces.
    radius = BRASA_WHEEL if truck else RAIO_WHEEL
    if truck:
        shell("Body", [
            (-1.46, .32, ((.60,.44), (.64,.82), (.54,.90))),
            (0, .20, ((.66,.34), (.66,.72), (.58,.88))),
            (1.52, .30, ((.60,.38), (.60,.62), (.48,.70))),
        ], ["dark","wine","red","coral","red"], ["wine","red"])
        canopy([(-.56, .88, .58, .90, .50), (-.46, .88, .60, 1.46, .48), (.18, .88, .60, 1.46, .48),
                (.62, .86, .58, .88, .52)], "cream", "cream")
        box("Roll bar",0,-1.34,1.08,1.14,.10,.22,"silver")
    else:
        shell("Body", [
            (-1.46, .30, ((.60,.40), (.62,.70), (.46,.80))),
            (0, .15, ((.66,.30), (.66,.52), (.50,.68))),
            (1.56, .17, ((.60,.24), (.56,.32), (.38,.36))),
        ], ["dark","navy","blue","sky","blue"], ["navy","blue"])
        canopy([(-1.00, .80, .46, .83, .34), (-.52, .74, .54, 1.12, .36), (.02, .68, .54, 1.12, .36),
                (.66, .61, .50, .63, .40)], "blue", "navy")
        box("Wing",0,-1.40,1.08,1.84,.34,.075,"sky")
        for side in (-1,1):
            decal("Wing tip",side*.975,-1.40,1.08,.38,.26,"gold","side")
    for side in (-1,1):
        for y in (-.94,.94):
            wheel(side,y,radius,"cream" if truck else "gold",False,distant=True)
        for y in (-.94,.94):
            if truck:
                arch(side,y,radius,1.04,"red","dark",lod=True)
            else:
                arch(side,y,radius,.95,"blue","navy",lod=True)
        decal("Headlight",side*(.44 if truck else .34),1.58,.62 if truck else .30,.26,.12,"lamp","front")
        decal("Tail light",side*.40,-1.48,.70 if truck else .64,.40,.12,"tail","rear")
    check_wheel_space(radius)


def export(name, compact=False):
    scene = bpy.context.scene
    scene.unit_settings.system = "METRIC"
    for area in bpy.context.screen.areas:
        if area.type == "VIEW_3D":
            view = area.spaces.active
            view.shading.color_type = "TEXTURE"
            view.region_3d.view_distance = 5
            view.region_3d.view_location = (0, 0, .6)
    bpy.context.preferences.filepaths.save_version = 0
    bpy.context.view_layer.update()
    for obj in scene.objects:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = scene.objects["Body"]
    if not compact:
        bpy.ops.wm.save_as_mainfile(filepath=str(OUT / (name+".blend")), compress=True)
        return
    bpy.ops.wm.obj_export(filepath=str(OUT / (name+".obj")), export_selected_objects=True,
                          forward_axis="NEGATIVE_Z", up_axis="Y", export_normals=False,
                          export_materials=False, export_uv=True)
    path = OUT / (name+".obj")
    path.write_text("mtllib paint.mtl\nusemtl Paint\n"+path.read_text())


def preview():
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 12
    scene.cycles.use_denoising = True
    scene.render.resolution_x = 900
    scene.render.resolution_y = 560
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.exposure = 1.25
    scene.view_settings.look = "AgX - Medium High Contrast"
    scene.world = bpy.data.worlds.new("Studio")
    scene.world.node_tree.nodes["Background"].inputs[0].default_value = (.13,.17,.24,1)
    bpy.ops.mesh.primitive_plane_add(size=200)
    floor = bpy.data.materials.new("Floor")
    floor.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (.035,.055,.09,1)
    bpy.context.object.data.materials.append(floor)
    for location, energy, size in [((-3,4,6),260,5),((4,-3,5),320,4)]:
        bpy.ops.object.light_add(type="AREA", location=location)
        light = bpy.context.object
        light.data.energy = energy
        light.data.size = size
        light.rotation_euler = (-light.location).to_track_quat("-Z","Y").to_euler()
    bpy.ops.object.camera_add()
    scene.camera = bpy.context.object
    scene.camera.data.type = "ORTHO"
    scene.camera.data.ortho_scale = 4.6
    for index, pos in enumerate([(-5,7,4.3),(5,-7,4.3)]):
        scene.camera.location = pos
        scene.camera.rotation_euler = (Vector((0,0,.55))-scene.camera.location).to_track_quat("-Z","Y").to_euler()
        scene.render.filepath = str(OUT / f"{name}_{index}.png")
        bpy.ops.render.render(write_still=True)


(OUT / "paint.mtl").write_text("newmtl Paint\nKd 1 1 1\nmap_Kd paint.png\n")
for name in ("raio","brasa"):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    paint = palette()
    if not GAME_ONLY:
        car(name == "brasa")
        export(name)
        preview()
        bpy.ops.wm.read_factory_settings(use_empty=True)
        paint = palette()
    car(name == "brasa", compact=True)
    export(name, compact=True)

for name in ("raio","brasa"):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    paint = palette()
    distant(name == "brasa")
    export(name+"_lod", compact=True)
