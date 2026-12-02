import os
import shutil
import bpy
import bmesh
from mathutils import Vector, Euler, Matrix

PROPS_DIR = r"D:\3d moddeling\assets\props"
TEX_DIR = r"D:\3d moddeling\assets\textures\coast_sand_rocks_02"

TARGETS = [
    ("coastal_cliff_01/coastal_cliff_01_1k.gltf", "coastal_cliff_01.glb", 2600, 512),
    ("coast_land_rocks_02/coast_land_rocks_02_1k.gltf", "coast_land_rocks_02.glb", 2800, 512),
    ("boulder_01/boulder_01_1k.gltf", "boulder_01.glb", 900, 512),
    ("concrete_road_barrier/concrete_road_barrier_1k.gltf", "concrete_road_barrier.glb", 800, 512),
    ("ammo_box/ammo_box_1k.gltf", "ammo_box.glb", 900, 256),
    ("Barrel_01/Barrel_01_1k.gltf", "barrel_01.glb", 700, 256),
    ("wooden_crate_01/wooden_crate_01_1k.gltf", "wooden_crate_01.glb", 800, 256),
]

def reset_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)

def optimize_one(rel_in, out_name, target_tris, tex_size):
    in_path = os.path.join(PROPS_DIR, rel_in)
    out_path = os.path.join(PROPS_DIR, out_name)
    if not os.path.exists(in_path):
        print(f"SKIP_MISSING: {in_path}")
        return False

    reset_scene()
    bpy.ops.import_scene.gltf(filepath=in_path)

    meshes = [o for o in bpy.context.scene.objects if o.type == 'MESH']
    if not meshes:
        print(f"SKIP_NOMESH: {in_path}")
        return False

    total_tris = sum(len(o.data.polygons) for o in meshes)
    ratio = 1.0
    if total_tris > target_tris:
        ratio = max(0.004, min(1.0, float(target_tris) / float(max(1, total_tris))))

    for o in meshes:
        if ratio < 0.99:
            bpy.context.view_layer.objects.active = o
            bpy.ops.object.select_all(action='DESELECT')
            o.select_set(True)
            mod = o.modifiers.new(name="DecimateRAGE", type='DECIMATE')
            mod.decimate_type = 'COLLAPSE'
            mod.ratio = ratio
            mod.use_collapse_triangulate = True
            bpy.ops.object.modifier_apply(modifier=mod.name)

    # Downscale all textures to save RAM for Raspberry Pi 3A+
    for img in bpy.data.images:
        if img.size[0] > tex_size or img.size[1] > tex_size:
            img.scale(tex_size, tex_size)
        try:
            img.pack()
        except Exception:
            pass

    bpy.ops.export_scene.gltf(
        filepath=out_path,
        export_format='GLB',
        export_image_format='JPEG',
        export_jpeg_quality=72,
        export_materials='EXPORT',
        export_yup=True,
    )
    out_tris = sum(len(o.data.polygons) for o in meshes)
    out_kb = os.path.getsize(out_path) // 1024
    print(f"OPTIMIZED {out_name}: {total_tris} -> {out_tris} tris | {out_kb} KB")
    return True

def resize_ground_textures():
    if not os.path.isdir(TEX_DIR):
        return
    reset_scene()
    bpy.context.scene.render.image_settings.file_format = 'JPEG'
    bpy.context.scene.render.image_settings.quality = 78
    for fname in ("coast_sand_rocks_02_Diffuse.jpg", "coast_sand_rocks_02_arm.jpg", "coast_sand_rocks_02_nor_gl.jpg"):
        src = os.path.join(TEX_DIR, fname)
        if not os.path.exists(src):
            continue
        img = bpy.data.images.load(src)
        if img.size[0] > 512 or img.size[1] > 512:
            img.scale(512, 512)
        out_name = fname.replace(".jpg", "_512.jpg")
        img.save_render(os.path.join(TEX_DIR, out_name))
        print(f"TEX_512: {out_name}")

def build_mediterranean_foliage():
    import math
    # Lightweight Almeria coastal agave / rosemary scrub (< 300 tris)
    reset_scene()
    mat_leaf = bpy.data.materials.new("DryOliveScrub")
    mat_leaf.use_nodes = True
    bsdf = mat_leaf.node_tree.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = (0.28, 0.34, 0.19, 1.0)
    bsdf.inputs["Roughness"].default_value = 0.85

    objs = []
    for i in range(10):
        ang = (2.0 * math.pi * i) / 10.0
        tilt = 0.42 + (i % 3) * 0.25
        bm = bmesh.new()
        bmesh.ops.create_cone(bm, cap_ends=True, segments=5, radius1=0.18, radius2=0.02, depth=1.25)
        bmesh.ops.transform(bm, matrix=Matrix.Translation((0, 0, 0.55)), verts=bm.verts)
        bmesh.ops.transform(bm, matrix=Euler((tilt, 0.0, ang), 'XYZ').to_matrix().to_4x4(), verts=bm.verts)
        m = bpy.data.meshes.new(f"leaf_{i}")
        bm.to_mesh(m)
        bm.free()
        o = bpy.data.objects.new(f"leaf_{i}", m)
        o.data.materials.append(mat_leaf)
        bpy.context.scene.collection.objects.link(o)
        objs.append(o)
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.object.join()
    bpy.ops.export_scene.gltf(filepath=os.path.join(PROPS_DIR, "mediterranean_scrub.glb"), export_format='GLB', export_yup=True)
    print("BUILT: mediterranean_scrub.glb")

    # Coastal Palm Tree (~1.8m trunk radius, ~4.5m tall)
    reset_scene()
    mat_trunk = bpy.data.materials.new("PalmBark")
    mat_trunk.use_nodes = True
    mat_trunk.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.32, 0.24, 0.17, 1.0)
    mat_trunk.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.92

    mat_frond = bpy.data.materials.new("PalmFrond")
    mat_frond.use_nodes = True
    mat_frond.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (0.22, 0.36, 0.16, 1.0)
    mat_frond.node_tree.nodes["Principled BSDF"].inputs["Roughness"].default_value = 0.78

    parts = []
    # Trunk segments
    for seg in range(5):
        bm = bmesh.new()
        r1 = 0.28 - seg * 0.03
        r2 = 0.25 - seg * 0.03
        bmesh.ops.create_cone(bm, cap_ends=True, segments=7, radius1=r1, radius2=r2, depth=1.05)
        bmesh.ops.transform(bm, matrix=Matrix.Translation((0, 0.06 * seg, 0.5 + seg * 0.95)), verts=bm.verts)
        m = bpy.data.meshes.new(f"trunk_{seg}")
        bm.to_mesh(m)
        bm.free()
        o = bpy.data.objects.new(f"trunk_{seg}", m)
        o.data.materials.append(mat_trunk)
        bpy.context.scene.collection.objects.link(o)
        parts.append(o)

    # 8 fronds
    for i in range(8):
        ang = (2.0 * math.pi * i) / 8.0
        bm = bmesh.new()
        bmesh.ops.create_cone(bm, cap_ends=True, segments=4, radius1=0.34, radius2=0.03, depth=2.6)
        bmesh.ops.transform(bm, matrix=Matrix.Diagonal((1.0, 0.22, 1.0, 1.0)), verts=bm.verts)
        bmesh.ops.transform(bm, matrix=Matrix.Translation((0, 0, 1.2)), verts=bm.verts)
        bmesh.ops.transform(bm, matrix=Euler((1.15, 0.0, ang), 'XYZ').to_matrix().to_4x4(), verts=bm.verts)
        bmesh.ops.transform(bm, matrix=Matrix.Translation((0, 0.24, 5.05)), verts=bm.verts)
        m = bpy.data.meshes.new(f"frond_{i}")
        bm.to_mesh(m)
        bm.free()
        o = bpy.data.objects.new(f"frond_{i}", m)
        o.data.materials.append(mat_frond)
        bpy.context.scene.collection.objects.link(o)
        parts.append(o)

    bpy.ops.object.select_all(action='DESELECT')
    for o in parts:
        o.select_set(True)
    bpy.context.view_layer.objects.active = parts[0]
    bpy.ops.object.join()
    bpy.ops.export_scene.gltf(filepath=os.path.join(PROPS_DIR, "coastal_palm.glb"), export_format='GLB', export_yup=True)
    print("BUILT: coastal_palm.glb")

if __name__ == "__main__":
    cleanup_folders = []
    for rel_in, out_name, tris, tex_sz in TARGETS:
        if optimize_one(rel_in, out_name, tris, tex_sz):
            cleanup_folders.append(os.path.join(PROPS_DIR, os.path.dirname(rel_in)))
    resize_ground_textures()
    build_mediterranean_foliage()
    for folder in cleanup_folders:
        if os.path.isdir(folder):
            shutil.rmtree(folder, ignore_errors=True)
            print(f"REMOVED_RAW_DIR: {folder}")
    print("ALL_PROPS_OPTIMIZED")
