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


def color(hex_value):
    # Blender stores the pixels of an sRGB image as they are, without converting.
    return tuple(int(hex_value[i:i+2], 16) / 255 for i in (0, 2, 4))


def palette():
    # Each 8x8 tile holds one painted surface at one of four light levels.
    image = bpy.data.images.new("Paint", width=64, height=128, alpha=False)
    pixels = []
    for y in range(128):
        for x in range(64):
            slot = y // 8 * 8 + x // 8
            base = color(list(COLORS.values())[slot // 4]) if slot < len(COLORS)*4 else (0, 0, 0)
            shade = (.5, .7, .87, 1)[slot % 4]
            pixels.extend([*(c * shade for c in base), 1])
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


def part(name, vertices, faces, paints):
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(vertices, [], faces)
    bm = bmesh.new()
    bm.from_mesh(mesh)
    bmesh.ops.recalc_face_normals(bm, faces=list(bm.faces))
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
        shade = 3 if pigment in ("lamp", "tail", "fire") else max(0, min(3, int(2.3 + light * 1.7)))
        slot = list(COLORS).index(pigment) * 4 + shade
        for loop, (u, v) in zip(face.loop_indices, [(1,1), (7,1), (7,7), (1,7)]):
            uv.data[loop].uv = ((slot % 8 * 8 + u) / 64, (slot // 8 * 8 + v) / 128)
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
    part(name, points, [(0,1,2,3)], [pigment])


def stripe_on(name, x, width, back, front, pigment):
    # Flat paint just above a horizontal or sloping panel: (y, z) at both ends.
    part(name, [(x-width/2,*back),(x+width/2,*back),(x+width/2,*front),(x-width/2,*front)],
         [(0,1,2,3)], [pigment])


def wheel(side, y, radius, accent, compact, distant=False):
    # Keep the tire outline and the contrast at the rim in the game mesh.
    # The distant wheel is an open drum: tread plus one disc in a colour between
    # the rubber and the rim.
    profile = [(.68, 1, "tread"), (1, 1, "metal")] if distant else [(.68, 1, "tread"), (.995, 1, "rubber"), (1, .55, accent)] if compact else [
        (.68, .91, "rubber"), (.75, 1, "tread"), (.94, 1, "rubber"),
        (.995, .80, "rubber"), (.995, .55, accent), (1, .42, "metal")]
    segments = 8 if compact or distant else 10
    hub = radius*cos(tau/20)
    vertices = []
    for x, r, _ in profile:
        for k in range(segments):
            angle = tau * k / segments
            vertices.append((side*x, y + radius*r*cos(angle), hub+radius*r*sin(angle)))
    faces, colors = [], []
    for i, (_, _, pigment) in enumerate(profile[:-1]):
        for k in range(segments):
            a, b = segments*i+k, segments*i+(k+1)%segments
            faces.append((a,b,b+segments,a+segments))
            colors.append(pigment)
    outer = (segments*(len(profile)-1), "metal")
    for offset, pigment in [outer] if distant else [(0, "rubber"), outer]:
        for k in range(1, segments-1, 2):
            faces.append((offset,offset+k,offset+k+1,offset+k+2))
            colors.append(pigment)
    obj = part("Wheel", vertices, faces, colors)
    obj.location = (side*.84, y, hub)
    for vertex in obj.data.vertices:
        vertex.co -= obj.location
    obj["axle"] = y
    obj["side"] = side


def cabin(back, front, roof_back, roof_front, base, top, width, roof_width, pigment, pillars=True):
    vertices = [(x, y, z) for z, w, rear, nose in [
        (base, width, back, front), (top, roof_width, roof_back, roof_front)]
        for y in (rear, nose) for x in (-w,w)]
    faces = [(0,1,5,4),(2,3,7,6),(0,2,6,4),(1,3,7,5),(4,5,7,6),(0,1,3,2)]
    part("Cabin", vertices, faces, ["glass","reflection","glass","glass",pigment,"dark"])
    if not pillars:
        return
    for side in (-1,1):
        for lower, upper in [(back,roof_back), (front,roof_front)]:
            points = [(side*width,lower,base),(side*(width-.055),lower,base),
                      (side*(roof_width-.055),upper,top),(side*roof_width,upper,top)]
            shift = .045 if lower == back else -.045
            part("Pillar", points+[(x,y+shift,z) for x,y,z in points],
                 [(0,1,2,3),(4,5,6,7),(0,1,5,4),(1,2,6,5),(2,3,7,6),(3,0,4,7)], [pigment]*6)


# The game's painter sorts faces in coarse depth steps, and the later face wins
# a tie. Build the body first and the trim that sits on it afterwards.
def car(truck, compact=False):
    main, lower, edge, stripe = ("red","wine","coral","cream") if truck else ("blue","navy","sky","gold")
    panels = ["dark", lower, edge, main, edge, lower]
    if truck:
        sections = [(-1.43,.75,.19,.52,.65,.12),(-.78,.79,.17,.59,.72,.12),
                    (.48,.79,.17,.62,.75,.12),(1.4,.75,.2,.56,.69,.12)]
        hull("Body", sections, [panels]*3, [lower, main])
        cabin(-.87,.49,-.77,.22,.69,1.28,.63,.56,"cream")
        box("Roof",0,-.27,1.29,1.17,1.06,.065,"cream")
        box("Bonnet vent",0,.91,.75,.64,.48,.08,"dark")
        stripe_on("Roof stripe",0,.3,(-.78,1.328),(.24,1.328),"coral")
        box("Intake",0,1.16,.78,.66,.07,.11,"metal")
        box("Grille",0,1.425,.48,.83,.06,.32,"dark")
        for x in (-.27,-.09,.09,.27):
            decal("Grille bar",x,1.457,.48,.05,.28,"silver","front")
        box("Bed",0,-1.13,.685,1.17,.46,.055,"dark")
        for side in (-1,1):
            box("Bed rail",side*.65,-1.12,.74,.12,.53,.14,"red")
            box("Roof light",side*.4,.15,1.36,.26,.14,.09,"lamp")
    else:
        sections = [(-1.42,.73,.16,.48,.63,.14),(-.75,.78,.14,.5,.65,.14),
                    (.49,.77,.14,.44,.59,.14),(1.43,.72,.14,.26,.41,.14)]
        hull("Body", sections, [panels]*3, [lower, main])
        cabin(-.89,.53,-.53,.035,.59,.99,.61,.46,"navy")
        box("Roof",0,-.25,1,.97,.61,.05,"blue")
        stripe_on("Roof stripe",0,.34,(-.55,1.032),(.05,1.032),"cream")
        box("Splitter",0,1.4,.15,1.56,.2,.065,"dark")
        box("Grille",0,1.445,.24,.76,.035,.11,"dark")
        for side in (-1,1):
            box("Wing support",side*.47,-1.3,.73,.065,.12,.22,"metal")
            box("Wing tip",side*.90,-1.33,.87,.055,.30,.16,"gold")
            x = side*.16
            part("Racing stripe", [(x-.07,.54,.59),(x+.07,.54,.59),
                  (x+.07,1.42,.422),(x-.07,1.42,.422)], [(0,1,2,3)], ["gold"])
        box("Wing",0,-1.33,.85,1.83,.26,.065,"sky")
    box("Rear fascia",0,-1.44,.42,1.39,.07,.32,lower)
    box("Bumper",0,1.43,.20,1.57,.12,.105,"metal" if truck else "navy")
    for side in (-1,1):
        for y in (-.94,.94):
            wheel(side,y,.395 if truck else .32,stripe,compact)
        decal("Headlight",side*.55,1.402 if truck else 1.432,.53 if truck else .33,.28,.15 if truck else .09,"lamp","front")
        decal("Tail light",side*.5,-1.477,.5,.34,.1,"tail","rear")
        box("Side trim",side*.783,0,.35,.035,1.2,.12,"dark")
        decal("Side stripe",side*.803,0,.38,.79,.06,stripe,"side")
        box("Thruster",side*.31,-1.467,.275,.35,.06,.19,"metal")
        decal("Nozzle",side*.31,-1.498,.275,.27,.13,"dark","rear")
        decal("Core",side*.31,-1.5,.275,.16,.07,"fire","rear")


def distant(truck):
    # Same silhouette and paint as the game mesh in about a third of the faces.
    # The glass shows the car from below, so the dark underside has to stay.
    main, lower, edge, stripe = ("red","wine","coral","cream") if truck else ("blue","navy","sky","gold")
    panels = ["dark", lower, edge, main, edge, lower]
    if truck:
        sections = [(-1.46,.75,.19,.52,.65,.12),(.48,.79,.17,.62,.75,.12),(1.45,.75,.2,.56,.69,.12)]
        hull("Body", sections, [panels]*2, ["dark", main])
        cabin(-.87,.49,-.77,.22,.69,1.28,.63,.56,"cream",pillars=False)
        box("Roof",0,-.27,1.29,1.17,1.06,.065,"cream")
        decal("Grille",0,1.47,.44,.83,.24,"dark","front")
    else:
        sections = [(-1.46,.73,.16,.48,.63,.14),(.49,.77,.14,.44,.59,.14),(1.45,.72,.14,.26,.41,.14)]
        hull("Body", sections, [panels]*2, ["dark", main])
        cabin(-.89,.53,-.53,.035,.59,1.02,.61,.46,"blue",pillars=False)
        box("Wing",0,-1.33,.85,1.83,.26,.065,"sky")
        for side in (-1,1):
            decal("Wing tip",side*.93,-1.33,.87,.30,.16,"gold","side")
    for side in (-1,1):
        for y in (-.94,.94):
            wheel(side,y,.395 if truck else .32,stripe,False,distant=True)
        decal("Headlight",side*.55,1.48,.53 if truck else .33,.28,.15 if truck else .09,"lamp","front")
        decal("Tail light",side*.5,-1.49,.5,.34,.1,"tail","rear")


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
