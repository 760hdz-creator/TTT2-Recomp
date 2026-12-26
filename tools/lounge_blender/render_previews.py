"""Render the six preview images from the saved .blend, through its CAM_ markers.

blender -b <file.blend> --python render_previews.py -- --out <dir> --done <file>
"""
import math
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))

import bpy
from mathutils import Vector

import common
import layout as L


def work(a):
    out = Path(a["out"])
    out.mkdir(parents=True, exist_ok=True)
    scene = bpy.context.scene
    engines = [e.identifier for e in bpy.types.RenderSettings.bl_rna.properties["engine"].enum_items]
    scene.render.engine = next((e for e in ("BLENDER_EEVEE_NEXT", "BLENDER_EEVEE", "BLENDER_WORKBENCH") if e in engines), engines[0])
    scene.render.resolution_x, scene.render.resolution_y = 1600, 900
    scene.render.image_settings.file_format = "PNG"
    world = bpy.data.worlds.new("blue_hour")
    world.use_nodes = True
    background = world.node_tree.nodes["Background"]
    background.inputs["Color"].default_value = (0.05, 0.09, 0.22, 1)
    background.inputs["Strength"].default_value = 1.2
    scene.world = world
    for obj in list(bpy.data.objects):
        if obj.name.startswith("LIGHT_"):
            light = bpy.data.lights.new(obj.name, "POINT")
            light.color = tuple(obj["color"])
            light.energy = float(obj["intensity"]) * 60
            light.shadow_soft_size = 0.3
            lamp = bpy.data.objects.new(obj.name + ".lamp", light)
            lamp.matrix_world = obj.matrix_world
            scene.collection.objects.link(lamp)
        elif obj.name.startswith("SUN_"):
            light = bpy.data.lights.new(obj.name, "SUN")
            light.color = tuple(obj["color"])
            light.energy = float(obj["intensity"])
            lamp = bpy.data.objects.new(obj.name + ".lamp", light)
            forward = obj.matrix_world.to_3x3() @ Vector((0, 1, 0))
            lamp.rotation_euler = forward.to_track_quat("-Z", "Y").to_euler()
            scene.collection.objects.link(lamp)
    written = []
    for preview in L.PREVIEWS:
        name = preview[3:]
        source = bpy.data.objects["CAM_" + name]
        data = bpy.data.cameras.new(name)
        cam = bpy.data.objects.new("preview_" + name, data)
        scene.collection.objects.link(cam)
        forward = (source.matrix_world.to_3x3() @ Vector((0, 1, 0))).normalized()
        cam.location = source.matrix_world.translation
        cam.rotation_euler = forward.to_track_quat("-Z", "Y").to_euler()
        data.clip_start, data.clip_end = 0.1, 500
        if name == "top_down":
            data.type = "ORTHO"
            data.ortho_scale = 80
        else:
            data.sensor_fit = "VERTICAL"
            data.angle_y = math.radians(float(source["fov"]))
        scene.camera = cam
        scene.render.filepath = str(out / (preview + ".png"))
        bpy.ops.render.render(write_still=True)
        written.append(scene.render.filepath)
    return {"engine": scene.render.engine, "previews": written}


if __name__ == "__main__":
    a = common.args()
    common.run(a["done"], lambda: work(a))
