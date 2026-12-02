"""Generate Andalusian Las Negras coastal village architecture & non-cyber mission props in Blender."""

import math
import os
import bpy
import bmesh
from mathutils import Vector, Matrix, Euler

PROPS_DIR = r"D:\3d moddeling\assets\props"
os.makedirs(PROPS_DIR, exist_ok=True)


def reset_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.unit_settings.system = 'METRIC'
    col = bpy.data.collections.new("LasNegrasProps")
    scene.collection.children.link(col)
    return scene, col


def link_obj(obj, col):
    for c in list(obj.users_collection):
        c.objects.unlink(obj)
    col.objects.link(obj)


def make_mat(name, color, metallic=0.0, roughness=0.5, emission=None, emission_strength=1.5):
    mat = bpy.data.materials.new(name=name)
    mat.use_nodes = True
    bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    bsdf.inputs["Base Color"].default_value = (*color, 1.0)
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = roughness
    if emission is not None and "Emission Color" in bsdf.inputs:
        bsdf.inputs["Emission Color"].default_value = (*emission, 1.0)
        bsdf.inputs["Emission Strength"].default_value = emission_strength
    return mat


def add_box(col, name, size, loc=(0, 0, 0), rot=(0, 0, 0), mat=None, bevel=0.0):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    bmesh.ops.transform(bm, matrix=Matrix.Diagonal((*size, 1.0)), verts=bm.verts)
    if bevel > 0.0:
        bmesh.ops.bevel(bm, geom=list(bm.edges), offset=bevel, segments=2, profile=0.5, affect='EDGES', clamp_overlap=True)
    m = Matrix.Translation(Vector(loc)) @ Euler(rot, 'XYZ').to_matrix().to_4x4()
    bmesh.ops.transform(bm, matrix=m, verts=bm.verts)
    mesh = bpy.data.meshes.new(name + "_Mesh")
    bm.to_mesh(mesh)
    bm.free()
    for p in mesh.polygons:
        p.use_smooth = bevel > 0.0
    obj = bpy.data.objects.new(name, mesh)
    if mat:
        obj.data.materials.append(mat)
    link_obj(obj, col)
    return obj


def add_cyl(col, name, r1, depth, r2=None, segs=20, loc=(0, 0, 0), rot=(0, 0, 0), mat=None):
    if r2 is None:
        r2 = r1
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, cap_tris=False, segments=segs, radius1=r1, radius2=r2, depth=depth)
    m = Matrix.Translation(Vector(loc)) @ Euler(rot, 'XYZ').to_matrix().to_4x4()
    bmesh.ops.transform(bm, matrix=m, verts=bm.verts)
    mesh = bpy.data.meshes.new(name + "_Mesh")
    bm.to_mesh(mesh)
    bm.free()
    for p in mesh.polygons:
        p.use_smooth = True
    obj = bpy.data.objects.new(name, mesh)
    if mat:
        obj.data.materials.append(mat)
    link_obj(obj, col)
    return obj


def export_glb(objs, filename):
    path = os.path.join(PROPS_DIR, filename)
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.export_scene.gltf(filepath=path, export_format="GLB", use_selection=True, export_yup=True, export_apply=True)
    print(f"LAS_NEGRAS_PROP_OK: {path} ({os.path.getsize(path)} bytes)")


def build_village_houses():
    # Whitewashed Andalusian house A (flat roof terrace + pergola + terracotta trim + blue/olive shutters)
    _, col = reset_scene()
    m_stucco = make_mat("AndalusianStucco", (0.91, 0.87, 0.80), roughness=0.82)
    m_terracotta = make_mat("TerracottaClay", (0.72, 0.31, 0.19), roughness=0.72)
    m_timber = make_mat("WeatheredTimber", (0.34, 0.22, 0.13), roughness=0.78)
    m_window = make_mat("SageShutter", (0.26, 0.42, 0.36), roughness=0.55)
    m_glass = make_mat("WarmWindow", (0.14, 0.16, 0.19), metallic=0.2, roughness=0.15)

    objs = [
        add_box(col, "BaseWalls", (6.4, 5.2, 3.6), (0, 0, 1.8), mat=m_stucco, bevel=0.05),
        add_box(col, "RoofParapet", (6.6, 5.4, 0.45), (0, 0, 3.75), mat=m_stucco, bevel=0.03),
        add_box(col, "TerraceDeck", (6.1, 4.9, 0.12), (0, 0, 3.62), mat=m_terracotta),
        add_box(col, "UpperRoom", (3.2, 3.0, 2.4), (-1.2, 0.4, 4.8), mat=m_stucco, bevel=0.04),
        add_box(col, "UpperCap", (3.5, 3.3, 0.30), (-1.2, 0.4, 6.1), mat=m_terracotta, bevel=0.03),
        # Pergola beams (fly-through gap!)
        add_box(col, "PostL", (0.22, 0.22, 2.5), (1.7, -1.8, 4.85), mat=m_timber),
        add_box(col, "PostR", (0.22, 0.22, 2.5), (1.7,  1.8, 4.85), mat=m_timber),
        add_box(col, "BeamMain", (2.6, 4.0, 0.18), (1.2, 0.0, 6.1), mat=m_timber),
        # Windows & Door
        add_box(col, "Door", (0.15, 1.1, 2.2), (3.22, 0.0, 1.1), mat=m_timber),
        add_box(col, "Win1", (0.15, 1.1, 1.1), (3.22, 1.6, 2.1), mat=m_window),
        add_box(col, "Win2", (0.15, 1.1, 1.1), (3.22,-1.6, 2.1), mat=m_window),
        add_box(col, "Win3", (1.2, 0.15, 1.1), (0.0, 2.62, 2.1), mat=m_glass),
    ]
    export_glb(objs, "villa_house_a.glb")

    # Whitewashed Coastal House B (pitched terracotta roof + balcony)
    _, col = reset_scene()
    m_stucco = make_mat("StuccoWarm", (0.89, 0.84, 0.76), roughness=0.84)
    m_terra = make_mat("TerraRoof", (0.68, 0.28, 0.16), roughness=0.70)
    m_wood = make_mat("TimberBeam", (0.30, 0.19, 0.11), roughness=0.76)
    m_door = make_mat("CobaltDoor", (0.16, 0.34, 0.48), roughness=0.52)

    objs = [
        add_box(col, "MainBody", (7.2, 4.8, 4.0), (0, 0, 2.0), mat=m_stucco, bevel=0.05),
        add_box(col, "RoofSlopeA", (7.6, 2.9, 0.32), (0, -1.25, 4.35), (math.radians(20), 0, 0), mat=m_terra, bevel=0.03),
        add_box(col, "RoofSlopeB", (7.6, 2.9, 0.32), (0,  1.25, 4.35), (math.radians(-20), 0, 0), mat=m_terra, bevel=0.03),
        add_box(col, "RidgeCap", (7.65, 0.42, 0.28), (0, 0, 4.82), mat=m_terra),
        add_box(col, "BalconySlab", (2.8, 1.4, 0.22), (0, -2.9, 2.4), mat=m_stucco),
        add_box(col, "BalconyRail", (2.8, 0.12, 0.85), (0, -3.55, 2.85), mat=m_wood),
        add_box(col, "FrontDoor", (1.2, 0.16, 2.2), (0, -2.42, 1.1), mat=m_door),
    ]
    export_glb(objs, "villa_house_b.glb")


def build_lighthouse_and_pier():
    # Cerro Negro Coastal Stone Watchtower / Lighthouse (gap arch + lantern top)
    _, col = reset_scene()
    m_stone = make_mat("VolcanicStone", (0.32, 0.28, 0.25), roughness=0.88)
    m_plaster = make_mat("TowerWhite", (0.90, 0.86, 0.78), roughness=0.75)
    m_copper = make_mat("WeatheredCopper", (0.45, 0.56, 0.48), metallic=0.65, roughness=0.45)
    m_beacon = make_mat("WarmBeacon", (1.0, 0.75, 0.25), roughness=0.2, emission=(1.0, 0.75, 0.25), emission_strength=2.5)

    objs = [
        add_cyl(col, "Plinth", 3.2, 2.4, r2=2.8, segs=12, loc=(0, 0, 1.2), mat=m_stone),
        add_cyl(col, "Shaft", 2.4, 9.5, r2=1.8, segs=16, loc=(0, 0, 7.1), mat=m_plaster),
        add_cyl(col, "Gallery", 2.4, 0.45, segs=16, loc=(0, 0, 12.0), mat=m_stone),
        add_cyl(col, "Lantern", 1.35, 1.8, segs=12, loc=(0, 0, 13.1), mat=m_beacon),
        add_cyl(col, "Dome", 1.65, 1.4, r2=0.1, segs=16, loc=(0, 0, 14.6), mat=m_copper),
    ]
    export_glb(objs, "lighthouse_tower.glb")


def build_mission_props():
    # 1. Non-Cyber Copper Parabolic RF Relay Dish
    _, col = reset_scene()
    m_steel = make_mat("GalvanizedMast", (0.45, 0.47, 0.48), metallic=0.8, roughness=0.42)
    m_copper = make_mat("CopperMesh", (0.82, 0.47, 0.22), metallic=0.88, roughness=0.28)
    m_amber = make_mat("RelayLamp", (0.95, 0.58, 0.12), roughness=0.2, emission=(0.95, 0.58, 0.12), emission_strength=2.2)
    objs = [
        add_box(col, "TripodBase", (1.4, 1.4, 0.22), (0, 0, 0.11), mat=m_steel, bevel=0.02),
        add_cyl(col, "Mast", 0.14, 2.4, segs=12, loc=(0, 0, 1.3), mat=m_steel),
        add_cyl(col, "DishBowl", 1.1, 0.45, r2=0.35, segs=20, loc=(0, 0, 2.65), rot=(math.radians(45), 0, 0), mat=m_copper),
        add_cyl(col, "FeedHorn", 0.10, 0.65, segs=10, loc=(0, -0.45, 3.05), rot=(math.radians(45), 0, 0), mat=m_amber),
    ]
    export_glb(objs, "rf_relay_dish.glb")

    # 2. Wooden & Terracotta Canvas Survey Arch (replaces neon race_gate!)
    _, col = reset_scene()
    m_wood = make_mat("SurveyTimber", (0.38, 0.25, 0.15), roughness=0.78)
    m_canvas = make_mat("TerracottaCanvas", (0.82, 0.30, 0.16), roughness=0.68)
    m_sand = make_mat("SandStripe", (0.92, 0.85, 0.72), roughness=0.72)
    objs = [
        add_box(col, "BaseL", (0.55, 0.90, 0.16), (-2.1, 0, 0.08), mat=m_wood, bevel=0.02),
        add_box(col, "BaseR", (0.55, 0.90, 0.16), ( 2.1, 0, 0.08), mat=m_wood, bevel=0.02),
        add_cyl(col, "PostL", 0.11, 3.8, segs=10, loc=(-2.1, 0, 1.95), mat=m_wood),
        add_cyl(col, "PostR", 0.11, 3.8, segs=10, loc=( 2.1, 0, 1.95), mat=m_wood),
        add_box(col, "BannerTop", (4.5, 0.14, 0.55), (0, 0, 3.75), mat=m_canvas),
        add_box(col, "BannerTrim", (4.52, 0.16, 0.14), (0, 0, 3.75), mat=m_sand),
        add_box(col, "FlagL", (0.14, 0.40, 1.4), (-1.92, 0, 2.7), mat=m_canvas),
        add_box(col, "FlagR", (0.14, 0.40, 1.4), ( 1.92, 0, 2.7), mat=m_canvas),
    ]
    export_glb(objs, "race_gate.glb")

    # 3. Mediterranean Coastal Trawler Boat (moving target / recon target!)
    _, col = reset_scene()
    m_hull = make_mat("BoatHull", (0.18, 0.32, 0.40), roughness=0.58)
    m_deck = make_mat("BoatDeck", (0.55, 0.38, 0.24), roughness=0.72)
    m_cabin = make_mat("BoatCabin", (0.90, 0.86, 0.79), roughness=0.65)
    m_trim = make_mat("BoatRed", (0.76, 0.24, 0.16), roughness=0.55)
    objs = [
        add_box(col, "HullBody", (2.8, 7.6, 1.3), (0, 0, 0.55), mat=m_hull, bevel=0.22),
        add_box(col, "Gunwale", (2.95, 7.7, 0.22), (0, 0, 1.25), mat=m_trim, bevel=0.05),
        add_box(col, "Deck", (2.5, 6.8, 0.12), (0, 0, 1.18), mat=m_deck),
        add_box(col, "Wheelhouse", (1.9, 2.4, 2.0), (0, -0.8, 2.2), mat=m_cabin, bevel=0.05),
        add_cyl(col, "Mast", 0.09, 4.2, segs=10, loc=(0, 1.8, 3.2), mat=m_deck),
        add_box(col, "Boom", (0.10, 3.2, 0.10), (0, 0.6, 4.4), (math.radians(15), 0, 0), mat=m_deck),
    ]
    export_glb(objs, "trawler_boat.glb")

    # 4. Re-skin Helipad -> Olive & Copper Field Workbench Landing Pad
    _, col = reset_scene()
    m_pad = make_mat("ConcretePad", (0.28, 0.26, 0.24), roughness=0.84)
    m_olive = make_mat("OlivePCB", (0.29, 0.50, 0.32), roughness=0.58)
    m_copper = make_mat("CopperMark", (0.85, 0.47, 0.21), metallic=0.82, roughness=0.30)
    m_amber = make_mat("PadStrobe", (0.94, 0.62, 0.12), roughness=0.25, emission=(0.94, 0.62, 0.12), emission_strength=1.8)
    objs = [
        add_cyl(col, "PadDisk", 2.4, 0.14, segs=8, loc=(0, 0, -0.07), mat=m_pad),
        add_cyl(col, "InnerPlate", 1.9, 0.04, segs=8, loc=(0, 0, 0.02), mat=m_olive),
        add_box(col, "H_L", (0.20, 1.5, 0.04), (-0.52, 0, 0.03), mat=m_copper),
        add_box(col, "H_R", (0.20, 1.5, 0.04), ( 0.52, 0, 0.03), mat=m_copper),
        add_box(col, "H_C", (1.04, 0.20, 0.04), (0, 0, 0.03), mat=m_copper),
    ]
    for idx, (bx, by) in enumerate([(1.7, 1.7), (-1.7, 1.7), (-1.7, -1.7), (1.7, -1.7)]):
        objs.append(add_cyl(col, f"Strobe_{idx}", 0.11, 0.10, segs=10, loc=(bx, by, 0.05), mat=m_amber))
    export_glb(objs, "helipad.glb")


def main():
    build_village_houses()
    build_lighthouse_and_pier()
    build_mission_props()
    print("ALL_LAS_NEGRAS_PROPS_BUILT")


if __name__ == "__main__":
    main()
