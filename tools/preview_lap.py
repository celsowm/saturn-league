"""Animate the host test trace in Blender. Input coordinates are Saturn Q16.16."""
from pathlib import Path
from math import atan2, pi
import bpy

root = Path(__file__).resolve().parents[1]
out = root / "build/stadium"
bpy.ops.wm.open_mainfile(filepath=str(root/"assets/stadium/stadium.blend"))
scene = bpy.context.scene
with bpy.data.libraries.load(str(root/"assets/cars/raio.blend")) as (src, dst):
    dst.objects = src.objects
car = bpy.data.objects.new("Raio", None)
scene.collection.objects.link(car)
car.scale.x = .715
for obj in dst.objects:
    scene.collection.objects.link(obj)
    obj.parent = car

bpy.ops.object.camera_add(location=(0,-185,40), rotation=(pi/2,0,0))
scene.camera = bpy.context.object
scene.camera.data.lens = 24
scene.camera.data.clip_end = 600
scene.camera.data.sensor_fit = "HORIZONTAL"
scene.world = bpy.data.worlds.new("Ambient")
scene.world.node_tree.nodes["Background"].inputs[0].default_value = (.42,.48,.6,1)
for z in (10,70):
    bpy.ops.object.light_add(type="POINT",location=(0,-90,z))
    light = bpy.context.object
    light.data.energy = 220000
    light.data.shadow_soft_size = 25
scene.render.engine = "CYCLES"
scene.cycles.samples = 2
scene.cycles.use_denoising = True
scene.render.resolution_x = 640
scene.render.resolution_y = 360
scene.render.resolution_percentage = 100
scene.render.image_settings.file_format = "JPEG"
scene.render.image_settings.quality = 93
scene.view_settings.view_transform = "AgX"
scene.view_settings.look = "AgX - Medium High Contrast"
scene.view_settings.exposure = 1
wheels = sorted((obj for obj in dst.objects if "axle" in obj),
                key=lambda obj: (-obj["axle"],obj["side"]))
for i, row in enumerate((out/"lap.csv").read_text().splitlines()[::3]):
    x, y, dx, dy, *suspension = [int(v)/65536 for v in row.split(",")]
    compression = sum(suspension[1::2])/4
    for index, wheel in enumerate(wheels):
        wheel.rotation_euler.x = -suspension[index*2]
        wheel.location.z = .32 + suspension[index*2+1] - compression
    car.location = (x,0,y)
    car.rotation_euler = (0,-atan2(dy,dx),-pi/2)
    scene.render.filepath = str(out/f"lap_{i:03}.jpg")
    bpy.ops.render.render(write_still=True)
