"""Export the open scene as the runtime GLB. Run inside Blender; generate_lounge.py calls export()."""
import bpy


def export(path):
    bpy.ops.export_scene.gltf(
        filepath=str(path), export_format="GLB", export_yup=True, export_apply=True, export_extras=True,
        export_tangents=True, export_normals=True, export_texcoords=True, export_materials="EXPORT",
        export_image_format="AUTO", export_cameras=False, export_lights=False, export_animations=False,
        use_selection=False)


if __name__ == "__main__":
    import sys
    from pathlib import Path
    sys.path.insert(0, str(Path(__file__).parent))
    import common
    a = common.args()
    common.run(a["done"], lambda: export(a["glb"]))
