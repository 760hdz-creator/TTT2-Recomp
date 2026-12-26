"""Build the temple courtyard blockout, save the editable .blend and export the runtime GLB.

blender -b --factory-startup --python generate_lounge.py -- --blend <file> --glb <file> --done <file>
"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).parent))

import bpy

import common
import export_lounge
import generate_architecture
import generate_cabinets
import generate_collision
import generate_jacuzzi


def work(a):
    common.reset()
    generate_architecture.build()
    generate_cabinets.build()
    generate_jacuzzi.build()
    generate_collision.build()
    bpy.context.view_layer.update()
    Path(a["blend"]).parent.mkdir(parents=True, exist_ok=True)
    bpy.ops.wm.save_as_mainfile(filepath=a["blend"], check_existing=False)
    export_lounge.export(a["glb"])
    return {"objects": len(bpy.data.objects), "meshes": len(bpy.data.meshes), "blender": bpy.app.version_string}


if __name__ == "__main__":
    a = common.args()
    common.run(a["done"], lambda: work(a))
