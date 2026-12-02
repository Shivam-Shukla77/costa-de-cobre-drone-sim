"""Generate multiple rigged animated quadcopter drones and game props in Blender 5.3 for Dynamic Model Loader."""

import math
import os
import shutil
import bpy
import bmesh
from mathutils import Vector, Matrix, Euler, Quaternion

ROOT_DIR = r"D:\3d moddeling"
DRONES_DIR = os.path.join(ROOT_DIR, "assets", "drones")
PROPS_DIR = os.path.join(ROOT_DIR, "assets", "props")
os.makedirs(DRONES_DIR, exist_ok=True)
os.makedirs(PROPS_DIR, exist_ok=True)


def reset_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.unit_settings.system = 'METRIC'
    col = bpy.data.collections.new("AssetRoot")
    scene.collection.children.link(col)
    return scene, col


def link_obj(obj, col):
    for c in list(obj.users_collection):
        c.objects.unlink(obj)
    col.objects.link(obj)


def make_mat(name, color, metallic=0.0, roughness=0.4, emission=None, emission_strength=2.0):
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


def _xform_bm(bm, loc=(0, 0, 0), rot=(0, 0, 0), scale=(1, 1, 1)):
    m = Matrix.Translation(Vector(loc)) @ Euler(rot, 'XYZ').to_matrix().to_4x4() @ Matrix.Diagonal((*scale, 1.0))
    bmesh.ops.transform(bm, matrix=m, verts=bm.verts)


def add_box(col, name, size, loc=(0, 0, 0), rot=(0, 0, 0), mat=None, bevel=0.0):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    bmesh.ops.transform(bm, matrix=Matrix.Diagonal((*size, 1.0)), verts=bm.verts)
    if bevel > 0.0:
        bmesh.ops.bevel(bm, geom=list(bm.edges), offset=bevel, segments=2, profile=0.5, affect='EDGES', clamp_overlap=True)
    _xform_bm(bm, loc, rot)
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


def add_cyl(col, name, r1, depth, r2=None, segs=24, loc=(0, 0, 0), rot=(0, 0, 0), mat=None):
    if r2 is None:
        r2 = r1
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, cap_tris=False, segments=segs, radius1=r1, radius2=r2, depth=depth)
    _xform_bm(bm, loc, rot)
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


def add_torus(col, name, major_r, minor_r, maj_seg=32, min_seg=12, loc=(0, 0, 0), rot=(0, 0, 0), mat=None):
    bm = bmesh.new()
    for i in range(maj_seg):
        theta0 = 2.0 * math.pi * i / maj_seg
        ring_verts = []
        for j in range(min_seg):
            phi = 2.0 * math.pi * j / min_seg
            r = major_r + minor_r * math.cos(phi)
            x = r * math.cos(theta0)
            y = r * math.sin(theta0)
            z = minor_r * math.sin(phi)
            ring_verts.append(bm.verts.new((x, y, z)))
    bm.verts.ensure_lookup_table()
    for i in range(maj_seg):
        ni = (i + 1) % maj_seg
        for j in range(min_seg):
            nj = (j + 1) % min_seg
            v00 = bm.verts[i * min_seg + j]
            v10 = bm.verts[ni * min_seg + j]
            v11 = bm.verts[ni * min_seg + nj]
            v01 = bm.verts[i * min_seg + nj]
            bm.faces.new((v00, v10, v11, v01))
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    _xform_bm(bm, loc, rot)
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


def add_ico(col, name, radius, subdiv=2, loc=(0, 0, 0), mat=None):
    bm = bmesh.new()
    bmesh.ops.create_icosphere(bm, subdivisions=subdiv, radius=radius)
    _xform_bm(bm, loc)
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


def make_prop_mesh(name, radius=0.030, blade_count=2, chord_scale=1.0, mirror_x=False):
    bm = bmesh.new()
    profile = [
        (0.08 * radius, 0.07 * radius * chord_scale, 0.015 * radius, 24),
        (0.35 * radius, 0.12 * radius * chord_scale, 0.010 * radius, 18),
        (0.70 * radius, 0.13 * radius * chord_scale, 0.008 * radius, 13),
        (0.95 * radius, 0.07 * radius * chord_scale, 0.005 * radius, 8),
        (1.00 * radius, 0.03 * radius * chord_scale, 0.003 * radius, 6),
    ]
    for b in range(blade_count):
        base_ang = 2.0 * math.pi * b / blade_count
        rot_z = Matrix.Rotation(base_ang, 4, 'Z')
        prev_ring = None
        for r, chord, thick, deg in profile:
            pitch = math.radians(deg) * (-1.0 if mirror_x else 1.0)
            x = r
            pts = [
                Vector((x, -chord * math.cos(pitch),  thick + chord * math.sin(pitch))),
                Vector((x,  chord * math.cos(pitch),  thick - math.sin(pitch) * chord)),
                Vector((x,  chord * math.cos(pitch), -thick - math.sin(pitch) * chord)),
                Vector((x, -chord * math.cos(pitch), -thick + chord * math.sin(pitch))),
            ]
            ring = [bm.verts.new(rot_z @ p) for p in pts]
            if prev_ring:
                for i in range(4):
                    ni = (i + 1) % 4
                    bm.faces.new((prev_ring[i], prev_ring[ni], ring[ni], ring[i]))
            else:
                bm.faces.new(ring[::-1])
            prev_ring = ring
        bm.faces.new(prev_ring)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    for p in mesh.polygons:
        p.use_smooth = True
    return mesh


def assign_vg(obj, group_name):
    vg = obj.vertex_groups.new(name=group_name)
    verts = [v.index for v in obj.data.vertices]
    if verts:
        vg.add(verts, 1.0, 'REPLACE')


def rig_join_export_drone(scene, col, body_objs, rotor_dict, motor_positions, glb_path, cfg_data=None):
    all_objs = list(body_objs)
    for lst in rotor_dict.values():
        all_objs.extend(lst)

    min_z = min((obj.matrix_world @ Vector(c)).z for obj in all_objs for c in obj.bound_box)
    z_shift = -min_z
    for obj in all_objs:
        obj.location.z += z_shift

    for obj in body_objs:
        bpy.ops.object.select_all(action='DESELECT')
        obj.select_set(True)
        bpy.context.view_layer.objects.active = obj
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
        assign_vg(obj, "Root")

    for rid, lst in rotor_dict.items():
        for obj in lst:
            bpy.ops.object.select_all(action='DESELECT')
            obj.select_set(True)
            bpy.context.view_layer.objects.active = obj
            bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
            assign_vg(obj, f"Rotor_{rid}")

    bpy.ops.object.select_all(action='DESELECT')
    for obj in all_objs:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = all_objs[0]
    bpy.ops.object.join()
    mesh_obj = bpy.context.active_object
    mesh_obj.name = "Drone_Mesh"

    arm_data = bpy.data.armatures.new("Drone_Armature_Data")
    arm_obj = bpy.data.objects.new("Drone_Armature", arm_data)
    link_obj(arm_obj, col)

    bpy.ops.object.select_all(action='DESELECT')
    arm_obj.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.object.mode_set(mode='EDIT')

    eb_root = arm_data.edit_bones.new("Root")
    eb_root.head = (0.0, 0.0, 0.0)
    eb_root.tail = (0.0, 0.0, 0.015)

    for idx, (mx, my, rz) in enumerate(motor_positions):
        eb = arm_data.edit_bones.new(f"Rotor_{idx+1}")
        eb.head = (mx, my, rz + z_shift)
        eb.tail = (mx, my, rz + z_shift + 0.012)
        eb.parent = eb_root

    bpy.ops.object.mode_set(mode='OBJECT')
    mesh_obj.parent = arm_obj
    mod = mesh_obj.modifiers.new(name="Armature", type='ARMATURE')
    mod.object = arm_obj

    scene.render.fps = 24
    scene.frame_start = 1
    scene.frame_end = 25

    bpy.ops.object.select_all(action='DESELECT')
    arm_obj.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.object.mode_set(mode='POSE')

    arm_obj.animation_data_create()
    action = bpy.data.actions.new(name="Spin")
    arm_obj.animation_data.action = action

    steps = [(1, 0.0), (5, 60.0), (9, 120.0), (13, 180.0), (17, 240.0), (21, 300.0), (25, 360.0)]
    for idx in range(1, 5):
        pb = arm_obj.pose.bones[f"Rotor_{idx}"]
        pb.rotation_mode = 'QUATERNION'
        sign = -1.0 if idx % 2 == 1 else 1.0
        prev_q = None
        for f, deg in steps:
            q = Quaternion((0.0, 1.0, 0.0), math.radians(sign * deg))
            if prev_q is not None and q.dot(prev_q) < 0.0:
                q = -q
            prev_q = q
            pb.rotation_quaternion = q
            pb.keyframe_insert(data_path="rotation_quaternion", frame=f)

    bpy.ops.object.mode_set(mode='OBJECT')
    if hasattr(action, "layers"):
        for l in action.layers:
            for s in l.strips:
                for cb in s.channelbags:
                    for fc in cb.fcurves:
                        for kp in fc.keyframe_points:
                            kp.interpolation = 'LINEAR'

    bpy.ops.object.select_all(action='DESELECT')
    arm_obj.select_set(True)
    mesh_obj.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.export_scene.gltf(
        filepath=glb_path,
        export_format="GLB",
        use_selection=True,
        export_yup=True,
        export_animations=True,
        export_skins=True,
        export_apply=False,
    )

    if cfg_data:
        cfg_path = os.path.splitext(glb_path)[0] + ".cfg"
        with open(cfg_path, "w", encoding="utf-8") as f:
            for k, v in cfg_data.items():
                f.write(f"{k}={v}\n")

    print(f"DRONE_BUILT: {glb_path} ({os.path.getsize(glb_path)} bytes)")


def build_carbon_interceptor():
    scene, col = reset_scene()
    m_carbon = make_mat("CarbonFiber", (0.04, 0.045, 0.055), metallic=0.25, roughness=0.30)
    m_crimson = make_mat("CrimsonAnodized", (0.80, 0.06, 0.08), metallic=0.88, roughness=0.24)
    m_cyan_led = make_mat("CyanLED", (0.05, 0.85, 1.0), roughness=0.2, emission=(0.05, 0.85, 1.0), emission_strength=3.0)
    m_prop = make_mat("RaceProp", (0.95, 0.15, 0.05), roughness=0.25)
    m_prop_rear = make_mat("RacePropRear", (0.06, 0.07, 0.09), roughness=0.25)
    m_lens = make_mat("FPVLens", (0.02, 0.05, 0.14), metallic=0.2, roughness=0.05)

    body = []
    rotors = {1: [], 2: [], 3: [], 4: []}

    # Split-X carbon body + canopy + forward FPV camera pod + cyan tail LED
    body.append(add_box(col, "BottomPlate", (0.042, 0.076, 0.003), (0, 0, 0.012), mat=m_carbon, bevel=0.0005))
    body.append(add_box(col, "TopPlate", (0.036, 0.068, 0.0025), (0, 0, 0.028), mat=m_carbon, bevel=0.0005))
    body.append(add_box(col, "BatteryPod", (0.032, 0.056, 0.014), (0, 0, 0.006), mat=m_carbon, bevel=0.001))
    body.append(add_box(col, "CameraCage", (0.022, 0.024, 0.016), (0, 0.026, 0.021), (math.radians(-20), 0, 0), mat=m_crimson, bevel=0.001))
    body.append(add_cyl(col, "CameraBarrel", 0.0065, 0.012, segs=20, loc=(0, 0.036, 0.023), rot=(math.radians(70), 0, 0), mat=m_lens))
    body.append(add_box(col, "TailLED", (0.028, 0.005, 0.005), (0, -0.036, 0.021), mat=m_cyan_led))

    for sx in (-1, 1):
        for sy in (-1, 1):
            body.append(add_cyl(col, f"Standoff_{sx}_{sy}", 0.0022, 0.015, segs=10, loc=(sx * 0.014, sy * 0.026, 0.020), mat=m_crimson))

    arm_r = 0.088
    prop_z = 0.029
    angles = [45, 135, 225, 315]
    motors = []
    mesh_cw = make_prop_mesh("TriPropCW", radius=0.038, blade_count=3, chord_scale=1.05, mirror_x=False)
    mesh_ccw = make_prop_mesh("TriPropCCW", radius=0.038, blade_count=3, chord_scale=1.05, mirror_x=True)

    for i, deg in enumerate(angles):
        rad = math.radians(deg)
        dx, dy = math.cos(rad), math.sin(rad)
        mx, my = dx * arm_r, dy * arm_r
        motors.append((mx, my, prop_z))

        body.append(add_box(col, f"Arm_{i+1}", (0.082, 0.012, 0.0045), (dx * 0.048, dy * 0.048, 0.013), (0, 0, rad), mat=m_carbon, bevel=0.0006))
        body.append(add_cyl(col, f"MotorBase_{i+1}", 0.011, 0.004, segs=24, loc=(mx, my, 0.013), mat=m_carbon))
        body.append(add_cyl(col, f"MotorBell_{i+1}", 0.0105, 0.011, segs=24, loc=(mx, my, 0.0205), mat=m_crimson))
        body.append(add_cyl(col, f"SkidFoot_{i+1}", 0.004, 0.008, segs=12, loc=(mx, my, 0.006), mat=m_carbon))

        rid = i + 1
        rotors[rid].append(add_cyl(col, f"Shaft_{rid}", 0.0022, 0.008, segs=12, loc=(mx, my, prop_z), mat=m_crimson))
        p_mat = m_prop if dy > 0 else m_prop_rear
        p_obj = bpy.data.objects.new(f"TriBlades_{rid}", (mesh_ccw if i % 2 else mesh_cw).copy())
        p_obj.location = (mx, my, prop_z)
        p_obj.data.materials.append(p_mat)
        link_obj(p_obj, col)
        rotors[rid].append(p_obj)

    rig_join_export_drone(
        scene, col, body, rotors, motors,
        os.path.join(DRONES_DIR, "carbon_interceptor.glb"),
        {
            "name": "Carbon Interceptor X5",
            "description": "High-speed split-X carbon FPV racer with tri-blade props",
            "mass": "0.075",
            "thrust_ratio": "3.4",
            "max_speed": "24.0",
            "agility": "1.45",
            "drag": "0.38",
            "battery_drain": "0.88",
            "accent": "230,45,55",
        },
    )


def build_heavy_cargo():
    scene, col = reset_scene()
    m_yellow = make_mat("IndustrialYellow", (0.92, 0.65, 0.04), metallic=0.1, roughness=0.32)
    m_slate = make_mat("IndustrialSlate", (0.14, 0.16, 0.19), metallic=0.45, roughness=0.42)
    m_alu = make_mat("AluStrut", (0.72, 0.75, 0.78), metallic=0.88, roughness=0.28)
    m_amber = make_mat("BeaconAmber", (1.0, 0.55, 0.05), roughness=0.2, emission=(1.0, 0.55, 0.05), emission_strength=3.0)
    m_prop = make_mat("HeavyProp", (0.10, 0.11, 0.13), roughness=0.35)

    body = []
    rotors = {1: [], 2: [], 3: [], 4: []}

    # Rugged H-frame body + dual LiPo + cargo skid cage + top strobe beacon
    body.append(add_box(col, "MainChassis", (0.068, 0.092, 0.016), (0, 0, 0.022), mat=m_yellow, bevel=0.0015))
    body.append(add_box(col, "DualBattery", (0.052, 0.064, 0.018), (0, 0, 0.036), mat=m_slate, bevel=0.001))
    body.append(add_box(col, "CargoBox", (0.044, 0.044, 0.016), (0, 0, 0.010), mat=m_alu, bevel=0.001))
    body.append(add_cyl(col, "StrobeBeacon", 0.006, 0.009, segs=16, loc=(0, -0.024, 0.049), mat=m_amber))

    # Landing skids
    for sx in (-1, 1):
        body.append(add_cyl(col, f"SkidRail_{sx}", 0.003, 0.110, segs=12, loc=(sx * 0.042, 0, 0.003), rot=(math.radians(90), 0, 0), mat=m_slate))
        for sy in (-1, 1):
            body.append(add_cyl(col, f"SkidStrut_{sx}_{sy}", 0.0025, 0.020, segs=10, loc=(sx * 0.036, sy * 0.032, 0.012), rot=(0, sx * math.radians(-18), 0), mat=m_alu))

    arm_r = 0.105
    prop_z = 0.038
    angles = [42, 138, 222, 318]
    motors = []
    mesh_cw = make_prop_mesh("HeavyPropCW", radius=0.048, blade_count=2, chord_scale=1.35, mirror_x=False)
    mesh_ccw = make_prop_mesh("HeavyPropCCW", radius=0.048, blade_count=2, chord_scale=1.35, mirror_x=True)

    for i, deg in enumerate(angles):
        rad = math.radians(deg)
        dx, dy = math.cos(rad), math.sin(rad)
        mx, my = dx * arm_r, dy * arm_r
        motors.append((mx, my, prop_z))

        body.append(add_box(col, f"Boom_{i+1}", (0.095, 0.016, 0.007), (dx * 0.056, dy * 0.056, 0.022), (0, 0, rad), mat=m_slate, bevel=0.0008))
        body.append(add_cyl(col, f"MotorPod_{i+1}", 0.013, 0.016, segs=24, loc=(mx, my, 0.027), mat=m_alu))

        rid = i + 1
        rotors[rid].append(add_cyl(col, f"Cap_{rid}", 0.004, 0.007, segs=14, loc=(mx, my, prop_z), mat=m_yellow))
        p_obj = bpy.data.objects.new(f"HeavyBlades_{rid}", (mesh_ccw if i % 2 else mesh_cw).copy())
        p_obj.location = (mx, my, prop_z)
        p_obj.data.materials.append(m_prop)
        link_obj(p_obj, col)
        rotors[rid].append(p_obj)

    rig_join_export_drone(
        scene, col, body, rotors, motors,
        os.path.join(DRONES_DIR, "heavy_cargo.glb"),
        {
            "name": "Heavy Lifter H4",
            "description": "Dual-LiPo industrial carrier with long-endurance rotors",
            "mass": "0.145",
            "thrust_ratio": "2.4",
            "max_speed": "16.5",
            "agility": "0.82",
            "drag": "0.52",
            "battery_drain": "0.40",
            "accent": "240,175,20",
        },
    )


def build_micro_whoop():
    scene, col = reset_scene()
    m_lime = make_mat("NeonLimeDuct", (0.20, 0.92, 0.28), metallic=0.05, roughness=0.28)
    m_purple = make_mat("PurpleCanopy", (0.45, 0.12, 0.85), metallic=0.3, roughness=0.25)
    m_dark = make_mat("WhoopDark", (0.04, 0.04, 0.05), roughness=0.4)
    m_prop = make_mat("WhoopProp", (0.95, 0.95, 0.98), roughness=0.22)
    m_led = make_mat("WhoopLED", (0.35, 1.0, 0.45), roughness=0.2, emission=(0.35, 1.0, 0.45), emission_strength=3.0)

    body = []
    rotors = {1: [], 2: [], 3: [], 4: []}

    body.append(add_box(col, "WhoopCore", (0.036, 0.044, 0.005), (0, 0, 0.008), mat=m_dark, bevel=0.0008))
    body.append(add_ico(col, "WhoopCanopy", 0.017, subdiv=2, loc=(0, 0.004, 0.020), mat=m_purple))
    body.append(add_cyl(col, "WhoopCam", 0.0055, 0.009, segs=16, loc=(0, 0.018, 0.022), rot=(math.radians(72), 0, 0), mat=m_dark))
    body.append(add_box(col, "RearStrip", (0.022, 0.004, 0.004), (0, -0.020, 0.013), mat=m_led))

    arm_r = 0.054
    prop_z = 0.014
    angles = [45, 135, 225, 315]
    motors = []
    mesh_cw = make_prop_mesh("WhoopPropCW", radius=0.024, blade_count=3, chord_scale=1.15, mirror_x=False)
    mesh_ccw = make_prop_mesh("WhoopPropCCW", radius=0.024, blade_count=3, chord_scale=1.15, mirror_x=True)

    for i, deg in enumerate(angles):
        rad = math.radians(deg)
        dx, dy = math.cos(rad), math.sin(rad)
        mx, my = dx * arm_r, dy * arm_r
        motors.append((mx, my, prop_z))

        body.append(add_box(col, f"Strut_{i+1}", (0.048, 0.008, 0.003), (dx * 0.027, dy * 0.027, 0.007), (0, 0, rad), mat=m_dark))
        body.append(add_torus(col, f"PropDuct_{i+1}", 0.028, 0.0028, maj_seg=28, min_seg=10, loc=(mx, my, 0.011), mat=m_lime))
        body.append(add_cyl(col, f"Motor_{i+1}", 0.0055, 0.010, segs=18, loc=(mx, my, 0.008), mat=m_purple))

        rid = i + 1
        rotors[rid].append(add_cyl(col, f"Hub_{rid}", 0.0022, 0.005, segs=12, loc=(mx, my, prop_z), mat=m_purple))
        p_obj = bpy.data.objects.new(f"WhoopBlades_{rid}", (mesh_ccw if i % 2 else mesh_cw).copy())
        p_obj.location = (mx, my, prop_z)
        p_obj.data.materials.append(m_prop)
        link_obj(p_obj, col)
        rotors[rid].append(p_obj)

    rig_join_export_drone(
        scene, col, body, rotors, motors,
        os.path.join(DRONES_DIR, "micro_whoop.glb"),
        {
            "name": "CineWhoop Mini-G",
            "description": "Ducted agile cinewhoop built for tight FPV race gates",
            "mass": "0.060",
            "thrust_ratio": "2.9",
            "max_speed": "19.5",
            "agility": "1.35",
            "drag": "0.46",
            "battery_drain": "0.58",
            "accent": "60,235,90",
        },
    )


def build_rival_drone():
    scene, col = reset_scene()
    m_stealth = make_mat("StealthBody", (0.05, 0.05, 0.07), metallic=0.6, roughness=0.25)
    m_red_eye = make_mat("RivalEye", (1.0, 0.08, 0.12), roughness=0.2, emission=(1.0, 0.08, 0.12), emission_strength=3.5)
    m_prop = make_mat("RivalProp", (0.95, 0.10, 0.15), roughness=0.25)

    body = []
    rotors = {1: [], 2: [], 3: [], 4: []}

    body.append(add_box(col, "StealthCore", (0.048, 0.072, 0.014), (0, 0, 0.014), mat=m_stealth, bevel=0.002))
    body.append(add_ico(col, "SensorEye", 0.008, subdiv=2, loc=(0, 0.036, 0.016), mat=m_red_eye))

    arm_r = 0.082
    prop_z = 0.026
    motors = []
    mesh_cw = make_prop_mesh("RivalCW", radius=0.036, blade_count=2, mirror_x=False)
    mesh_ccw = make_prop_mesh("RivalCCW", radius=0.036, blade_count=2, mirror_x=True)

    for i, deg in enumerate([45, 135, 225, 315]):
        rad = math.radians(deg)
        dx, dy = math.cos(rad), math.sin(rad)
        mx, my = dx * arm_r, dy * arm_r
        motors.append((mx, my, prop_z))
        body.append(add_box(col, f"Wing_{i+1}", (0.076, 0.014, 0.004), (dx * 0.045, dy * 0.045, 0.014), (0, 0, rad), mat=m_stealth))
        body.append(add_cyl(col, f"Pod_{i+1}", 0.009, 0.014, segs=18, loc=(mx, my, 0.017), mat=m_stealth))

        rid = i + 1
        rotors[rid].append(add_cyl(col, f"Cap_{rid}", 0.003, 0.006, segs=12, loc=(mx, my, prop_z), mat=m_red_eye))
        p_obj = bpy.data.objects.new(f"RivalBlades_{rid}", (mesh_ccw if i % 2 else mesh_cw).copy())
        p_obj.location = (mx, my, prop_z)
        p_obj.data.materials.append(m_prop)
        link_obj(p_obj, col)
        rotors[rid].append(p_obj)

    rig_join_export_drone(scene, col, body, rotors, motors, os.path.join(PROPS_DIR, "rival_drone.glb"))


def export_static_prop(objs, filepath):
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]
    bpy.ops.export_scene.gltf(filepath=filepath, export_format="GLB", use_selection=True, export_yup=True, export_apply=True)
    print(f"PROP_BUILT: {filepath} ({os.path.getsize(filepath)} bytes)")


def build_game_props():
    # 1. FPV Race Gate (standing ~3.4m tall, 3.6m wide)
    _, col = reset_scene()
    m_steel = make_mat("GateSteel", (0.14, 0.16, 0.20), metallic=0.85, roughness=0.32)
    m_banner = make_mat("GateBanner", (0.95, 0.35, 0.06), roughness=0.35)
    m_glow = make_mat("GateGlow", (0.0, 0.85, 1.0), roughness=0.2, emission=(0.0, 0.85, 1.0), emission_strength=3.0)
    objs = [
        add_box(col, "FootL", (0.45, 0.80, 0.12), (-1.9, 0, 0.06), mat=m_steel, bevel=0.02),
        add_box(col, "FootR", (0.45, 0.80, 0.12), (1.9, 0, 0.06), mat=m_steel, bevel=0.02),
        add_box(col, "PillarL", (0.16, 0.16, 3.2), (-1.85, 0, 1.66), mat=m_steel, bevel=0.015),
        add_box(col, "PillarR", (0.16, 0.16, 3.2), (1.85, 0, 1.66), mat=m_steel, bevel=0.015),
        add_box(col, "TopBanner", (3.95, 0.24, 0.42), (0, 0, 3.35), mat=m_banner, bevel=0.02),
        add_box(col, "NeonL", (0.06, 0.10, 3.0), (-1.74, 0, 1.62), mat=m_glow),
        add_box(col, "NeonR", (0.06, 0.10, 3.0), (1.74, 0, 1.62), mat=m_glow),
        add_box(col, "NeonTop", (3.54, 0.10, 0.06), (0, 0, 3.12), mat=m_glow),
    ]
    export_static_prop(objs, os.path.join(PROPS_DIR, "race_gate.glb"))

    # 2. Battery Cell Pickup
    _, col = reset_scene()
    m_wrap = make_mat("CellGreen", (0.10, 0.88, 0.32), metallic=0.2, roughness=0.25, emission=(0.10, 0.88, 0.32), emission_strength=0.9)
    m_plug = make_mat("XT60Yellow", (0.95, 0.78, 0.05), roughness=0.3)
    m_term = make_mat("CellMetal", (0.82, 0.84, 0.88), metallic=0.95, roughness=0.18)
    objs = [
        add_box(col, "CellBody", (0.55, 0.32, 0.28), (0, 0, 0.14), mat=m_wrap, bevel=0.03),
        add_box(col, "XT60", (0.14, 0.16, 0.12), (0.32, 0, 0.14), mat=m_plug, bevel=0.01),
        add_cyl(col, "TermA", 0.03, 0.10, segs=12, loc=(-0.22, 0.06, 0.31), mat=m_term),
        add_cyl(col, "TermB", 0.03, 0.10, segs=12, loc=(-0.22, -0.06, 0.31), mat=m_term),
    ]
    export_static_prop(objs, os.path.join(PROPS_DIR, "battery_cell.glb"))

    # 3. Data Orb Pickup
    _, col = reset_scene()
    m_core = make_mat("OrbCore", (1.0, 0.82, 0.12), metallic=0.2, roughness=0.15, emission=(1.0, 0.78, 0.10), emission_strength=2.5)
    m_ring = make_mat("OrbRing", (0.18, 0.22, 0.28), metallic=0.92, roughness=0.22)
    objs = [
        add_ico(col, "Core", 0.22, subdiv=2, loc=(0, 0, 0.35), mat=m_core),
        add_torus(col, "RingA", 0.36, 0.035, maj_seg=28, min_seg=10, loc=(0, 0, 0.35), rot=(math.radians(55), 0, 0), mat=m_ring),
        add_torus(col, "RingB", 0.32, 0.028, maj_seg=28, min_seg=10, loc=(0, 0, 0.35), rot=(0, math.radians(65), math.radians(30)), mat=m_ring),
    ]
    export_static_prop(objs, os.path.join(PROPS_DIR, "data_orb.glb"))

    # 4. Helipad Launch Base
    _, col = reset_scene()
    m_pad = make_mat("HelipadBase", (0.12, 0.13, 0.16), metallic=0.3, roughness=0.65)
    m_paint = make_mat("HelipadYellow", (0.95, 0.72, 0.08), roughness=0.45)
    m_beacon = make_mat("HelipadGlow", (0.05, 0.90, 0.55), roughness=0.2, emission=(0.05, 0.90, 0.55), emission_strength=2.5)
    objs = [
        add_cyl(col, "PadDisk", 2.0, 0.10, segs=8, loc=(0, 0, -0.05), mat=m_pad),
        add_torus(col, "PadRim", 1.82, 0.05, maj_seg=24, min_seg=8, loc=(0, 0, 0.01), mat=m_paint),
        add_box(col, "H_Left", (0.18, 1.40, 0.02), (-0.48, 0, 0.005), mat=m_paint),
        add_box(col, "H_Right", (0.18, 1.40, 0.02), (0.48, 0, 0.005), mat=m_paint),
        add_box(col, "H_Cross", (0.96, 0.18, 0.02), (0, 0, 0.005), mat=m_paint),
    ]
    for idx, (bx, by) in enumerate([(1.45, 1.45), (-1.45, 1.45), (-1.45, -1.45), (1.45, -1.45)]):
        objs.append(add_cyl(col, f"Beacon_{idx}", 0.09, 0.08, segs=12, loc=(bx, by, 0.04), mat=m_beacon))
    export_static_prop(objs, os.path.join(PROPS_DIR, "helipad.glb"))


def main():
    # Copy existing DIY Perfboard V2 drone into assets/drones/ and write its cfg sidecar
    perf_src = os.path.join(ROOT_DIR, "quadcopter.glb")
    perf_dst = os.path.join(DRONES_DIR, "perfboard_v2.glb")
    if os.path.exists(perf_src):
        shutil.copy2(perf_src, perf_dst)
        with open(os.path.join(DRONES_DIR, "perfboard_v2.cfg"), "w", encoding="utf-8") as f:
            f.write(
                "name=DIY Perfboard V2\n"
                "description=Hand-soldered 2.54mm perfboard quad with MPU-6050 & XIAO cam\n"
                "mass=0.085\n"
                "thrust_ratio=2.7\n"
                "max_speed=19.0\n"
                "agility=1.05\n"
                "drag=0.45\n"
                "battery_drain=0.62\n"
                "accent=255,140,30\n"
            )
        print(f"DRONE_COPIED: {perf_dst}")

    build_carbon_interceptor()
    build_heavy_cargo()
    build_micro_whoop()
    build_rival_drone()
    build_game_props()
    print("ALL_BLENDER_ASSETS_BUILT")


if __name__ == "__main__":
    main()
