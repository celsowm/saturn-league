"""Run stadium_textures.py first, then run this script in Blender background mode."""
from math import pi
from pathlib import Path

import sys
import bpy
sys.path.insert(0, str(Path(__file__).resolve().parent))
from arena_profile import profile, HALF_LENGTH, HALF_WIDTH, HEIGHT, RADIUS
from mathutils import Vector

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "assets/stadium"
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.unit_settings.system = "METRIC"
bpy.context.preferences.filepaths.save_version = 0
materials = {}


def material(name, image, glow=0):
    mat = bpy.data.materials.new(name)
    nodes = mat.node_tree.nodes
    tex = nodes.new("ShaderNodeTexImage")
    tex.image = image
    tex.interpolation = "Closest"
    tex.location = (-450, 0)
    shader = nodes.get("Principled BSDF")
    shader.inputs["Roughness"].default_value = .9
    mat.node_tree.links.new(tex.outputs["Color"], shader.inputs["Base Color"])
    if glow:
        mat.node_tree.links.new(tex.outputs["Color"], shader.inputs["Emission Color"])
        shader.inputs["Emission Strength"].default_value = glow
    materials[name] = mat


def setup():
    for name in ("floor_blue", "floor_orange", "ramp_blue", "ramp_orange", "skyline", "lights", "crowd_blue", "crowd_orange", "sign_blue",
                 "sign_orange", "side_blue", "side_orange", "net_blue", "net_orange", "score_blue", "score_orange"):
        image = bpy.data.images.load(str(OUT / (name+".png")))
        image.pack()
        material(name, image, 3 if name == "lights" else .55 if name.startswith(("sign","side","score","ramp","skyline")) else 0)
    for name, opacity in [("glass",.2), ("canopy",.045)]:
        mat = bpy.data.materials.new(name)
        mat.diffuse_color = (.03,.45,1,opacity)
        mat.surface_render_method = "DITHERED"
        nodes = mat.node_tree.nodes
        shader = nodes.get("Principled BSDF")
        shader.inputs["Base Color"].default_value = (.015,.32,1,1)
        shader.inputs["Metallic"].default_value = .25
        shader.inputs["Roughness"].default_value = .19
        shader.inputs["Alpha"].default_value = opacity
        materials[name] = mat
    # A small shared palette for architectural parts.
    colors = {"steel":"203753","dark":"142440","shadow":"091124","blue":"21bbfa",
              "orange":"fe6824","white":"d7e7ff","silver":"839bc0","roof":"233550"}
    image = bpy.data.images.new("structure",width=64,height=8,alpha=False)
    pixels = []
    for _ in range(8):
        for color in colors.values():
            rgb = [val/255 for val in bytes.fromhex(color)]  # sRGB, stored as is
            pixels.extend([*rgb,1]*8)
    image.pixels[:] = pixels
    image.filepath_raw = str(OUT/"structure.png")
    image.file_format = "PNG"
    image.save()
    image.pack()
    for key in colors:
        material(key, image, .65 if key in ("blue","orange","white") else 0)
    return list(colors)


def mesh(name, vertices, faces, surface):
    data = bpy.data.meshes.new(name)
    data.from_pydata(vertices, [], faces)
    data.update()
    obj = bpy.data.objects.new(name, data)
    collection.objects.link(obj)
    data.materials.append(materials[surface])
    uv = data.uv_layers.new()
    if surface in solid:
        start = solid.index(surface)*8
        coords = [((start+u)/64,v/8) for u,v in [(1,1),(7,1),(7,7),(1,7)]]
    else:
        coords = [(0,0),(1,0),(1,1),(0,1)]
        if surface.startswith(("sign", "side", "score")):
            # The importer flips Z, which would mirror the lettering.
            coords = [(1-u,v) for u,v in coords]

    for face in data.polygons:
        for index, coord in zip(face.loop_indices, coords):
            uv.data[index].uv = coord
    return obj


def box(name, x,y,z,w,d,h,surface):
    vertices = [(x+dx*w/2,y+dy*d/2,z+dz*h/2) for dz in (-1,1)
                for dy in (-1,1) for dx in (-1,1)]
    return mesh(name, vertices, [(0,2,3,1),(4,5,7,6),(0,1,5,4),
                (3,2,6,7),(2,0,4,6),(1,3,7,5)], surface)


def panel(name, x0,x1, y0,z0,y1,z1, surface):
    # Local +Y points out of the pitch, local -Y faces the players.
    return mesh(name, [(x0,y0,z0),(x1,y0,z0),(x1,y1,z1),(x0,y1,z1)], [(0,1,2,3)], surface)


def group(name, angle=0):
    global collection
    collection = bpy.data.collections.new(name)
    scene.collection.children.link(collection)
    anchor = bpy.data.objects.new(name, None)
    collection.objects.link(anchor)
    anchor.rotation_euler.z = angle
    anchor.empty_display_size = .15
    return anchor


def shell():
    group("Glass enclosure")
    points = profile()
    flat = HALF_WIDTH - RADIUS
    for (x0,h0,a0),(x1,h1,a1) in zip(points,points[1:]):
        if h0 == h1 == 0:
            continue
        for y0 in range(-HALF_LENGTH, HALF_LENGTH, 47):
            y1 = y0 + 47
            team = "orange" if y0 >= 0 else "blue"
            if h0 == h1:
                for x in range(-flat,flat,91):
                    panel("Canopy",x+91,x,y0,HEIGHT,y1,HEIGHT,"canopy")
            elif x0 == x1:
                for h in (RADIUS, HEIGHT/2):
                    vertices = [(x0,y0,h),(x0,y1,h),(x0,y1,h+22),(x0,y0,h+22)]
                    if x0 > 0:
                        vertices.reverse()
                    mesh("Glass",vertices,[(0,1,2,3)],"glass")
            else:
                surface = "glass" if min(h0,h1) >= HEIGHT-RADIUS else "ramp_"+team
                vertices = [(x0,y0,h0),(x1,y0,h1),(x1,y1,h1),(x0,y1,h0)]
                obj = mesh("Curve",vertices,[(0,1,2,3)],surface)
                if surface.startswith("ramp"):
                    for loop, uv in zip(obj.data.uv_layers.active.data,[(0,0),(0,1),(1,1),(1,0)]):
                        loop.uv = uv
    group("Exterior")
    for side in (-1,1):
        for y in range(-HALF_LENGTH, HALF_LENGTH+1, 47):
            x = side*(HALF_WIDTH+.3)
            v = [(x,y-.24,27),(x,y+.24,27),(x,y+.24,62),(x,y-.24,62)]
            mesh("Rib",v[::-1] if side > 0 else v,[(0,1,2,3)],"steel")
        for y in range(-HALF_LENGTH, HALF_LENGTH, 47):
            x = side*(HALF_WIDTH+.4)
            v = [(x,y+.5,60.75),(x,y+46.5,60.75),(x,y+46.5,61.25),(x,y+.5,61.25)]
            mesh("Light",v[::-1] if side > 0 else v,[(0,1,2,3)],"white")
    for y in range(-HALF_LENGTH, HALF_LENGTH+1, 47):
        panel("Roof support",flat,-flat,y-.3,HEIGHT+.3,y+.3,HEIGHT+.3,"steel")
        for x in (-60,60):
            panel("Roof light",x+16,x-16,y-.4,HEIGHT+.1,y+.4,HEIGHT+.1,"white")
    for i in range(4):
        anchor = group("City",i*pi/2)
        skyline = panel("Skyline",-330,330,285,-30,285,215,"skyline")
        skyline.parent = anchor
    # Boards stand on the lip of the ramps, just outside the glass.
    group("Boards")
    for side in (-1,1):
        x = side*(HALF_WIDTH+.2)
        for y in range(-HALF_LENGTH, HALF_LENGTH, 94):
            team = "orange" if y >= 0 else "blue"
            # Counterclockwise from the lower left, as a player sees it.
            a, b = (y+94,y) if side > 0 else (y,y+94)
            mesh("Board",[(x,a,18),(x,b,18),(x,b,33),(x,a,33)],[(0,1,2,3)],"side_"+team)
    group("Flat floor")
    for y in range(-HALF_LENGTH, HALF_LENGTH, 47):
        for column in range(4):
            x = -flat + column*45.5
            team = "blue" if y < 0 else "orange"
            floor = mesh("Floor",[(x,y,0),(x+45.5,y,0),(x+45.5,y+47,0),(x,y+47,0)],
                         [(0,1,2,3)],"floor_"+team)
            for loop in floor.data.uv_layers.active.data:
                loop.uv = ((column+loop.uv.x)/4, (y%HALF_LENGTH)/HALF_LENGTH+loop.uv.y/4)


def end_wall(name,angle,team):
    anchor = group(name,angle)
    flat = HALF_WIDTH - RADIUS
    # Boards at the same height as the side ones, so they meet at the corners.
    for lo,hi,base in [(-109,-33,(-flat,-33)),(33,109,(33,flat))]:
        # Stacked, not layered: the painter cannot order coplanar panels.
        panel("Wall",base[0],base[1],188,0,188,RADIUS,"steel")
        panel("LED",lo,hi,188,RADIUS,188,33,"sign_"+team)
    # Below the boards the wall follows the curve of the side ramps, point by
    # point, so nothing sticks out behind them.
    ramp = [(x,h) for x,h,_ in profile() if x >= flat and h <= RADIUS]
    ramp = sorted(set(ramp), key=lambda point: point[1])
    for side in (-1,1):
        for i in range(0,len(ramp)-1,2):
            corners = [(flat,RADIUS)] + ramp[i:i+3]
            vertices = [(side*x,188,h) for x,h in corners]
            mesh("Corner",vertices if side > 0 else vertices[::-1],[(0,1,2,3)],"steel")
    panel("End wall",-109,109,188,33,188,36,"roof")
    for x in range(-109,109,109):
        for h in (36,58):
            panel("End glass",x,x+109,188,h,188,h+22,"glass")
    for x in (-65,0,65):
        panel("Lamps",x-24,x+24,189,57,189,62,"lights")
    goal(team)
    for obj in collection.objects:
        if obj != anchor:
            obj.parent = anchor


def goal(team):
    box("Crossbar",0,188.4,33.4,68,1.2,.8,team)
    for side in (-1,1):
        box("Post",side*33.4,188.4,16.5,.8,1.2,33,team)
        box("Goal wall",side*33.3,199.5,16.5,.6,23,33,"dark")
        box("Top rail",side*33.4,199.5,33.1,.7,23,.4,team)
    panel("Net",-33,33,211,0,211,33,"net_"+team)
    panel("Goal roof",-33,33,189,33,211,33,"shadow")
    panel("Goal floor",-33,33,188,0,211,0,"dark")
    panel("Goal marker",-28,28,187.8,34,187.8,36,"score_"+team)


def export():
    for obj in scene.objects:
        obj.select_set(obj.type=="MESH" and not obj.name.startswith(("Floor","Skyline","Terrace","Upper tier")) and obj.active_material.name not in ("glass","canopy"))
    path = OUT / "stadium.obj"
    bpy.ops.wm.obj_export(filepath=str(path),export_selected_objects=True,
                          forward_axis="NEGATIVE_Z",up_axis="Y",export_uv=True,
                          export_normals=False,export_materials=True)
    # Use local texture paths so the OBJ bundle can move with the project.
    mtl = []
    for key in materials:
        image = "structure" if key in solid else key
        mtl.append(f"newmtl {key}\nKd 1 1 1\nmap_Kd {image}.png\n")
    path.with_suffix(".mtl").write_text("\n".join(mtl))
    for obj in scene.objects:
        obj.select_set(obj.type=="MESH" and obj.active_material.name in ("glass","canopy"))
    bpy.ops.wm.obj_export(filepath=str(OUT/"glass.obj"),export_selected_objects=True,
                          forward_axis="NEGATIVE_Z",up_axis="Y",export_uv=True,
                          export_normals=False,export_materials=True)
    (OUT/"glass.mtl").write_text("newmtl glass\nmap_Kd glass.png\nnewmtl canopy\nmap_Kd canopy.png\n")
    for obj in scene.objects:
        obj.select_set(obj.name.startswith("Floor"))
    bpy.ops.wm.obj_export(filepath=str(OUT/"floor.obj"),export_selected_objects=True,
                          forward_axis="NEGATIVE_Z",up_axis="Y",export_uv=True,
                          export_normals=False,export_materials=True)
    (OUT/"floor.mtl").write_text("newmtl floor_blue\nmap_Kd floor_blue.png\nnewmtl floor_orange\nmap_Kd floor_orange.png\n")
    for area in bpy.context.screen.areas:
        if area.type == "VIEW_3D":
            view = area.spaces.active
            view.shading.color_type = "TEXTURE"
            view.shading.show_xray = False
            view.region_3d.view_distance = 480
            view.region_3d.view_location = (0,0,25)
    bpy.ops.wm.save_as_mainfile(filepath=str(OUT/"stadium.blend"),compress=True)


def preview():
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 8
    scene.cycles.use_denoising = True
    scene.render.resolution_x = 1200
    scene.render.resolution_y = 720
    scene.render.resolution_percentage = 100
    scene.view_settings.view_transform = "AgX"
    scene.view_settings.look = "AgX - Medium High Contrast"
    scene.world = bpy.data.worlds.new("Dusk")
    world = scene.world.node_tree
    sky = world.nodes.new("ShaderNodeTexCoord")
    axis = world.nodes.new("ShaderNodeSeparateXYZ")
    ramp = world.nodes.new("ShaderNodeValToRGB")
    ramp.color_ramp.elements[0].color = (.022,.04,.12,1)
    ramp.color_ramp.elements[1].position = .35
    ramp.color_ramp.elements[1].color = (.23,.10,.34,1)
    world.links.new(sky.outputs["Normal"],axis.inputs[0])
    world.links.new(axis.outputs["Z"],ramp.inputs[0])
    world.links.new(ramp.outputs[0],world.nodes["Background"].inputs[0])
    scene.view_settings.exposure = .15
    cars = []
    for side,name in [(-1,"raio"),(1,"brasa")]:
        with bpy.data.libraries.load(str(ROOT/"assets/cars"/(name+".blend"))) as (source, target):
            target.objects = source.objects
        anchor = group("Preview "+name,0 if side<0 else pi)
        anchor.location = (0,side*70,0)
        anchor.scale.x = .715
        cars.append(anchor)
        for obj in target.objects:
            collection.objects.link(obj)
            obj.parent = anchor
    bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=2,radius=2,location=(0,0,2))
    ball = bpy.context.object
    ball.data.materials.append(materials["white"])
    ball.data.materials.append(materials["shadow"])
    for face in ball.data.polygons:
        face.material_index = int(face.index%5==0)
    ball.rotation_euler = (.6,.3,.5)
    ball.data.materials[0].node_tree.nodes["Principled BSDF"].inputs["Emission Strength"].default_value = 1.4
    for x in (-60,60):
        for y in (-120,120):
            bpy.ops.object.light_add(type="AREA",location=(x,y,75))
            light = bpy.context.object
            light.data.energy = 150000
            light.data.size = 65
            light.rotation_euler = (-light.location).to_track_quat("-Z","Y").to_euler()
    bpy.ops.object.camera_add()
    camera = scene.camera = bpy.context.object
    for name,pos,target,lens in [
        ("pitch",(2.5,-17,3.8),(0,8,2.4),21),
        ("goal",(-65,75,30),(0,188,18),26),
        ("ceiling",(3,-17,72),(3,0,78),18),
        ("overview",(270,-330,440),(0,0,24),26)]:
        if name == "ceiling":
            cars[0].location = (0,-5,80)
            cars[0].rotation_euler = (0,pi,0)
            cars[1].location = (109,-3,40)
            cars[1].rotation_euler = (0,-pi/2,pi)
        if name == "overview":
            cars[0].location = (0,-9,0)
            cars[0].rotation_euler = (0,0,0)
            cars[1].location = (0,9,0)
            cars[1].rotation_euler = (0,0,pi)
            for obj in scene.objects:
                if obj.name.startswith(("Skyline","Roof support","Roof light","Canopy","Canopy seam")) or (obj.name.startswith("Curve") and max(v.co.z for v in obj.data.vertices)>62):
                    obj.hide_render = True
        camera.data.clip_end = 1200
        camera.location = pos
        camera.rotation_euler = (Vector(target)-camera.location).to_track_quat("-Z","Y").to_euler()
        camera.data.lens = lens
        scene.render.filepath = str(OUT/(name+".png"))
        bpy.ops.render.render(write_still=True)


solid = setup()
shell()
end_wall("Orange end",0,"orange")
end_wall("Blue end",pi,"blue")
export()
if "--preview" in sys.argv:
    preview()
