"""Build, rig, animate, and export the 5 Almeria Costa de Cobre hero animated props for r3d 0.11.0."""

import math
import os
import bpy
import bmesh
from mathutils import Vector, Matrix, Euler, Quaternion

PROPS_DIR = r"D:\3d moddeling\assets\props"
os.makedirs(PROPS_DIR, exist_ok=True)
FPS = 20  # Exact integer frame counts for 4.8s, 0.9s, 2.4s, 6.0s, 3.6s, 1.8s, 4.0s, 2.0s, 0.6s


def reset_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.unit_settings.system = 'METRIC'
    scene.render.fps = FPS
    col = bpy.data.collections.new("HeroPropRoot")
    scene.collection.children.link(col)
    return scene, col


def link_obj(obj, col):
    for c in list(obj.users_collection):
        c.objects.unlink(obj)
    col.objects.link(obj)


def make_mat(name, color, metallic=0.0, roughness=0.55, emission=None, emission_strength=1.5):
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


def _bm_to_obj(bm, name, col, mat=None, smooth=False):
    bmesh.ops.triangulate(bm, faces=bm.faces)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new(name + "_Mesh")
    bm.to_mesh(mesh)
    bm.free()
    for p in mesh.polygons:
        p.use_smooth = smooth
    obj = bpy.data.objects.new(name, mesh)
    if mat:
        obj.data.materials.append(mat)
    link_obj(obj, col)
    return obj


def _xform_bm(bm, loc=(0, 0, 0), rot=(0, 0, 0), scale=(1, 1, 1)):
    m = (
        Matrix.Translation(Vector(loc))
        @ Euler(rot, 'XYZ').to_matrix().to_4x4()
        @ Matrix.Diagonal((*scale, 1.0))
    )
    bmesh.ops.transform(bm, matrix=m, verts=bm.verts)


def add_box(col, name, size, loc=(0, 0, 0), rot=(0, 0, 0), mat=None, bevel=0.0):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    bmesh.ops.transform(bm, matrix=Matrix.Diagonal((*size, 1.0)), verts=bm.verts)
    if bevel > 0.0:
        bmesh.ops.bevel(bm, geom=list(bm.edges), offset=bevel, segments=1, profile=0.5, affect='EDGES', clamp_overlap=True)
    _xform_bm(bm, loc, rot)
    return _bm_to_obj(bm, name, col, mat=mat, smooth=bevel > 0.0)


def add_cyl(col, name, r1, depth, r2=None, segs=12, loc=(0, 0, 0), rot=(0, 0, 0), mat=None, cap=True, smooth=True):
    if r2 is None:
        r2 = r1
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=cap, cap_tris=False, segments=segs, radius1=r1, radius2=r2, depth=depth)
    _xform_bm(bm, loc, rot)
    return _bm_to_obj(bm, name, col, mat=mat, smooth=smooth)


def add_torus(col, name, major_r, minor_r, maj_seg=18, min_seg=6, loc=(0, 0, 0), rot=(0, 0, 0), mat=None):
    bm = bmesh.new()
    for i in range(maj_seg):
        t = 2.0 * math.pi * i / maj_seg
        for j in range(min_seg):
            p = 2.0 * math.pi * j / min_seg
            r = major_r + minor_r * math.cos(p)
            bm.verts.new((r * math.cos(t), r * math.sin(t), minor_r * math.sin(p)))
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
    _xform_bm(bm, loc, rot)
    return _bm_to_obj(bm, name, col, mat=mat, smooth=True)


def add_ico(col, name, radius, subdiv=1, loc=(0, 0, 0), scale=(1, 1, 1), mat=None):
    bm = bmesh.new()
    bmesh.ops.create_icosphere(bm, subdivisions=subdiv, radius=radius)
    _xform_bm(bm, loc=loc, scale=scale)
    return _bm_to_obj(bm, name, col, mat=mat, smooth=True)


def apply_and_weight_rigid(parts_by_bone):
    """Apply transforms, assign 1.0 vertex weight per bone, and join into one skinned multi-material mesh."""
    all_objs = []
    for bone_name, objs in parts_by_bone.items():
        for obj in objs:
            bpy.ops.object.select_all(action='DESELECT')
            obj.select_set(True)
            bpy.context.view_layer.objects.active = obj
            bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
            vg = obj.vertex_groups.new(name=bone_name)
            verts = [v.index for v in obj.data.vertices]
            if verts:
                vg.add(verts, 1.0, 'REPLACE')
            all_objs.append(obj)

    bpy.ops.object.select_all(action='DESELECT')
    for obj in all_objs:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = all_objs[0]
    bpy.ops.object.join()
    mesh_obj = bpy.context.active_object
    mesh_obj.name = "Prop_Mesh"
    return mesh_obj


def build_armature(col, arm_name, bone_specs):
    """bone_specs = [(name, parent_name_or_None, head_xyz, tail_xyz), ...]"""
    arm_data = bpy.data.armatures.new(arm_name + "_Data")
    arm_obj = bpy.data.objects.new(arm_name, arm_data)
    link_obj(arm_obj, col)

    bpy.ops.object.select_all(action='DESELECT')
    arm_obj.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.object.mode_set(mode='EDIT')

    eb_map = {}
    for bname, pname, head, tail in bone_specs:
        eb = arm_data.edit_bones.new(bname)
        eb.head = head
        eb.tail = tail
        eb.roll = 0.0
        if pname is not None:
            eb.parent = eb_map[pname]
        eb_map[bname] = eb

    bpy.ops.object.mode_set(mode='OBJECT')
    return arm_obj


def bind_mesh_to_armature(mesh_obj, arm_obj):
    mesh_obj.parent = arm_obj
    mod = mesh_obj.modifiers.new(name="Armature", type='ARMATURE')
    mod.object = arm_obj


def set_action_linear(action):
    if hasattr(action, "layers"):
        for layer in action.layers:
            for strip in layer.strips:
                for cb in strip.channelbags:
                    for fc in cb.fcurves:
                        for kp in fc.keyframe_points:
                            kp.interpolation = 'LINEAR'


def create_clip(arm_obj, clip_name, duration_sec, key_fn):
    """Build a named Blender Action using pose keyframes from frame 0 to round(duration_sec * FPS)."""
    end_frame = int(round(duration_sec * FPS))
    action = bpy.data.actions.new(name=clip_name)
    if not arm_obj.animation_data:
        arm_obj.animation_data_create()
    arm_obj.animation_data.action = action

    bpy.ops.object.select_all(action='DESELECT')
    arm_obj.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.object.mode_set(mode='POSE')

    for pb in arm_obj.pose.bones:
        pb.rotation_mode = 'QUATERNION'
        pb.location = (0.0, 0.0, 0.0)
        pb.rotation_quaternion = Quaternion((1.0, 0.0, 0.0, 0.0))
        pb.scale = (1.0, 1.0, 1.0)

    key_fn(arm_obj, end_frame)

    # Reset pose to rest after authoring keys
    for pb in arm_obj.pose.bones:
        pb.location = (0.0, 0.0, 0.0)
        pb.rotation_quaternion = Quaternion((1.0, 0.0, 0.0, 0.0))
        pb.scale = (1.0, 1.0, 1.0)

    bpy.ops.object.mode_set(mode='OBJECT')
    set_action_linear(action)
    return action


def key_root_static(arm_obj, root_name, end_frame):
    pb = arm_obj.pose.bones[root_name]
    for f in (0, end_frame):
        pb.location = (0.0, 0.0, 0.0)
        pb.rotation_quaternion = Quaternion((1.0, 0.0, 0.0, 0.0))
        pb.scale = (1.0, 1.0, 1.0)
        pb.keyframe_insert(data_path="location", frame=f)
        pb.keyframe_insert(data_path="rotation_quaternion", frame=f)
        pb.keyframe_insert(data_path="scale", frame=f)


def key_spin_bone(arm_obj, bone_name, end_frame, revolutions=1.0, axis=(0.0, 1.0, 0.0)):
    """Keyframe continuous multi-step quaternion rotation so SLERP never flips."""
    pb = arm_obj.pose.bones[bone_name]
    total_deg = 360.0 * revolutions
    steps = max(6, int(math.ceil(abs(total_deg) / 45.0)))
    prev_q = None
    ax = Vector(axis).normalized()
    for i in range(steps + 1):
        frac = i / float(steps)
        frame = int(round(frac * end_frame))
        q = Quaternion(ax, math.radians(total_deg * frac))
        if prev_q is not None and q.dot(prev_q) < 0.0:
            q = -q
        prev_q = q
        pb.rotation_quaternion = q
        pb.keyframe_insert(data_path="rotation_quaternion", frame=frame)


def key_sampled_euler_bone(arm_obj, bone_name, end_frame, fn_loc_rot, step_frames=2):
    """Sample smooth procedural motion (loc, (rx_deg, ry_deg, rz_deg)) in bone local space."""
    pb = arm_obj.pose.bones[bone_name]
    frames = list(range(0, end_frame, step_frames))
    if frames[-1] != end_frame:
        frames.append(end_frame)
    samples = []
    has_loc = False
    for f in frames:
        u = f / float(end_frame) if end_frame > 0 else 0.0
        loc, rot_deg = fn_loc_rot(u)
        if abs(loc[0]) > 1e-6 or abs(loc[1]) > 1e-6 or abs(loc[2]) > 1e-6:
            has_loc = True
        samples.append((f, loc, rot_deg))

    prev_q = None
    for f, loc, (rx, ry, rz) in samples:
        q = Euler((math.radians(rx), math.radians(ry), math.radians(rz)), 'XYZ').to_quaternion()
        if prev_q is not None and q.dot(prev_q) < 0.0:
            q = -q
        prev_q = q
        if has_loc:
            pb.location = Vector(loc)
            pb.keyframe_insert(data_path="location", frame=f)
        pb.rotation_quaternion = q
        pb.keyframe_insert(data_path="rotation_quaternion", frame=f)


def push_nla_and_export(scene, arm_obj, mesh_obj, actions, filename):
    arm_obj.animation_data.action = None
    for act in actions:
        tr = arm_obj.animation_data.nla_tracks.new()
        tr.name = act.name
        st = tr.strips.new(act.name, 0, act)
        st.name = act.name

    scene.frame_start = 0
    scene.frame_end = max(int(round(act.frame_range[1])) for act in actions)

    out_path = os.path.join(PROPS_DIR, filename)
    bpy.ops.object.select_all(action='DESELECT')
    arm_obj.select_set(True)
    mesh_obj.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj

    bpy.ops.export_scene.gltf(
        filepath=out_path,
        export_format="GLB",
        use_selection=True,
        export_yup=True,
        export_animations=True,
        export_animation_mode='NLA_TRACKS',
        export_nla_strips=True,
        export_anim_slide_to_zero=True,
        export_force_sampling=True,
        export_frame_step=1,
        export_optimize_animation_size=True,
        export_optimize_animation_keep_anim_armature=False,
        export_rest_position_armature=True,
        export_shared_accessors=True,
        export_skins=True,
        export_apply=False,
    )
    tris = len(mesh_obj.data.polygons)
    kb = os.path.getsize(out_path) / 1024.0
    print(f"HERO_PROP_BUILT: {filename} | tris={tris} | size={kb:.2f} KB | clips={[a.name for a in actions]}")


# =====================================================================
# 1. rf_relay_dish.glb (<=950 tris, <=38 KB, 3 bones, 3 clips)
# =====================================================================
def build_rf_relay_dish():
    scene, col = reset_scene()
    m_concrete = make_mat("BasaltFooting", (0.28, 0.25, 0.22), roughness=0.90)
    m_steel = make_mat("GalvanizedMast", (0.56, 0.58, 0.59), metallic=0.82, roughness=0.38)
    m_olive = make_mat("FieldOliveBox", (0.27, 0.34, 0.22), metallic=0.15, roughness=0.62)
    m_copper = make_mat("WeatheredCopper", (0.80, 0.45, 0.20), metallic=0.86, roughness=0.28)
    m_gold = make_mat("BrassFeed", (0.86, 0.64, 0.20), metallic=0.90, roughness=0.24)
    m_amber = make_mat("RelayAmber", (0.98, 0.56, 0.12), roughness=0.20, emission=(0.98, 0.56, 0.12), emission_strength=2.2)

    root_parts = [
        add_cyl(col, "FootPad", 0.72, 0.16, r2=0.62, segs=8, loc=(0, 0, 0.08), mat=m_concrete, smooth=False),
        add_cyl(col, "MastMain", 0.11, 2.20, r2=0.085, segs=8, loc=(0, 0, 1.20), mat=m_steel, cap=False),
        add_cyl(col, "MastCollar", 0.14, 0.14, segs=8, loc=(0, 0, 0.58), mat=m_copper, cap=False),
        add_box(col, "FieldBox", (0.34, 0.24, 0.46), loc=(0.18, 0.0, 1.15), mat=m_olive, bevel=0.02),
        add_box(col, "BoxLatch", (0.04, 0.08, 0.14), loc=(0.35, 0.0, 1.15), mat=m_copper),
    ]
    for i in range(3):
        ang = math.radians(i * 120.0 + 30.0)
        dx, dy = math.cos(ang), math.sin(ang)
        # Tripod leg angled from mast collar (r=0.12, z=0.60) down to foot pad (r=0.56, z=0.12)
        p_top = Vector((dx * 0.12, dy * 0.12, 0.60))
        p_bot = Vector((dx * 0.56, dy * 0.56, 0.12))
        mid = (p_top + p_bot) * 0.5
        vec = p_top - p_bot
        rot_e = vec.to_track_quat('Z', 'Y').to_euler('XYZ')
        root_parts.append(add_cyl(col, f"TripodLeg_{i}", 0.042, vec.length, segs=5, loc=mid, rot=rot_e, mat=m_steel, cap=False))

    turret_parts = [
        add_cyl(col, "TurretBase", 0.15, 0.22, segs=10, loc=(0, 0, 2.38), mat=m_copper, cap=False),
        add_box(col, "YokeCross", (0.48, 0.16, 0.12), loc=(0, 0, 2.52), mat=m_steel),
        add_box(col, "YokeArmL", (0.08, 0.14, 0.36), loc=(-0.22, 0, 2.70), mat=m_steel),
        add_box(col, "YokeArmR", (0.08, 0.14, 0.36), loc=( 0.22, 0, 2.70), mat=m_steel),
        add_cyl(col, "GimbalPin", 0.045, 0.54, segs=6, loc=(0, 0, 2.76), rot=(0, math.radians(90), 0), mat=m_gold),
    ]

    # Parabolic dish mesh built around local dish_pitch pivot (0, 0, 2.76), pointing forward-up (-Y, +Z)
    bm = bmesh.new()
    segs = 14
    rings = [(0.02, 0.0), (0.38, 0.055), (0.76, 0.18), (1.12, 0.38)]
    ring_verts = []
    for r, depth in rings:
        rv = []
        for s in range(segs):
            a = 2.0 * math.pi * s / segs
            rv.append(bm.verts.new((r * math.cos(a), r * math.sin(a), depth)))
        ring_verts.append(rv)
    # Front inner cap
    bm.faces.new(ring_verts[0])
    for ri in range(len(rings) - 1):
        for s in range(segs):
            ns = (s + 1) % segs
            bm.faces.new((ring_verts[ri][s], ring_verts[ri][ns], ring_verts[ri + 1][ns], ring_verts[ri + 1][s]))
    # Thin back shell offset so dish is double-walled solid
    back_rings = []
    for r, depth in rings:
        bv = []
        for s in range(segs):
            a = 2.0 * math.pi * s / segs
            bv.append(bm.verts.new((r * math.cos(a), r * math.sin(a), depth - 0.045)))
        back_rings.append(bv)
    bm.faces.new(back_rings[0][::-1])
    for ri in range(len(rings) - 1):
        for s in range(segs):
            ns = (s + 1) % segs
            bm.faces.new((back_rings[ri][s], back_rings[ri + 1][s], back_rings[ri + 1][ns], back_rings[ri][ns]))
    # Rim stitch
    for s in range(segs):
        ns = (s + 1) % segs
        bm.faces.new((ring_verts[-1][s], back_rings[-1][s], back_rings[-1][ns], ring_verts[-1][ns]))
    # Tilt dish +55 deg around X so concavity faces forward (-Y) and upward (+Z)
    _xform_bm(bm, loc=(0, -0.06, 2.76), rot=(math.radians(55), 0, 0))
    dish_obj = _bm_to_obj(bm, "ParabolicDish", col, mat=m_copper, smooth=True)

    # Feed horn & struts in same tilted frame
    tilt_m = Matrix.Translation(Vector((0, -0.06, 2.76))) @ Euler((math.radians(55), 0, 0), 'XYZ').to_matrix().to_4x4()
    horn_loc = tilt_m @ Vector((0, 0, 0.72))
    lamp_loc = tilt_m @ Vector((0, 0, 0.80))
    pitch_parts = [
        dish_obj,
        add_cyl(col, "BackPod", 0.24, 0.18, r2=0.16, segs=8, loc=tilt_m @ Vector((0, 0, -0.10)), rot=(math.radians(55), 0, 0), mat=m_steel, cap=False),
        add_cyl(col, "FeedHorn", 0.08, 0.16, r2=0.045, segs=8, loc=horn_loc, rot=(math.radians(55), 0, 0), mat=m_gold),
        add_ico(col, "StatusLamp", 0.055, subdiv=0, loc=lamp_loc, mat=m_amber),
    ]
    for i in range(3):
        ang = math.radians(i * 120.0 + 90.0)
        p0 = tilt_m @ Vector((math.cos(ang) * 0.92, math.sin(ang) * 0.92, 0.26))
        p1 = horn_loc
        mid = (p0 + p1) * 0.5
        vec = p1 - p0
        rot_e = vec.to_track_quat('Z', 'Y').to_euler('XYZ')
        pitch_parts.append(add_cyl(col, f"FeedStrut_{i}", 0.016, vec.length, segs=4, loc=mid, rot=rot_e, mat=m_steel, cap=False))

    mesh_obj = apply_and_weight_rigid({
        "root_mast": root_parts,
        "yaw_turret": turret_parts,
        "dish_pitch": pitch_parts,
    })

    arm_obj = build_armature(col, "RelayDish_Armature", [
        ("root_mast", None, (0.0, 0.0, 0.0), (0.0, 0.0, 0.45)),
        ("yaw_turret", "root_mast", (0.0, 0.0, 2.28), (0.0, 0.0, 2.68)),
        ("dish_pitch", "yaw_turret", (0.0, 0.0, 2.76), (0.0, 0.0, 3.16)),
    ])
    bind_mesh_to_armature(mesh_obj, arm_obj)

    def anim_scan(arm, end_f):
        key_root_static(arm, "root_mast", end_f)
        # Sweep -72 deg to +72 deg smoothly, plus gentle pitch nod
        key_sampled_euler_bone(arm, "yaw_turret", end_f, lambda u: ((0, 0, 0), (0.0, 72.0 * math.sin(2.0 * math.pi * u), 0.0)), step_frames=3)
        key_sampled_euler_bone(arm, "dish_pitch", end_f, lambda u: ((0, 0, 0), (10.0 * math.sin(4.0 * math.pi * u) - 4.0, 0.0, 0.0)), step_frames=3)

    def anim_lock(arm, end_f):
        key_root_static(arm, "root_mast", end_f)
        # Crisp snap onto target with damped overshoot settle
        def lock_yaw(u):
            ang = 32.0 * math.exp(-5.0 * u) * math.cos(2.5 * math.pi * u)
            return ((0, 0, 0), (0.0, ang, 0.0))
        def lock_pitch(u):
            ang = -16.0 * (1.0 - math.exp(-6.0 * u)) - 6.0 * math.exp(-5.0 * u) * math.sin(3.0 * math.pi * u)
            return ((0, 0, 0), (ang, 0.0, 0.0))
        key_sampled_euler_bone(arm, "yaw_turret", end_f, lock_yaw, step_frames=1)
        key_sampled_euler_bone(arm, "dish_pitch", end_f, lock_pitch, step_frames=1)

    def anim_hacked(arm, end_f):
        key_root_static(arm, "root_mast", end_f)
        key_sampled_euler_bone(arm, "yaw_turret", end_f, lambda u: ((0, 0, 0), (0.0, 18.0 * math.sin(2.0 * math.pi * u) + 3.0 * math.sin(10.0 * math.pi * u), 0.0)), step_frames=2)
        key_sampled_euler_bone(arm, "dish_pitch", end_f, lambda u: ((0, 0, 0), (34.0 + 5.0 * math.sin(4.0 * math.pi * u), 0.0, 0.0)), step_frames=2)

    actions = [
        create_clip(arm_obj, "relay_scan", 4.8, anim_scan),
        create_clip(arm_obj, "relay_lock", 0.9, anim_lock),
        create_clip(arm_obj, "relay_hacked", 2.4, anim_hacked),
    ]
    push_nla_and_export(scene, arm_obj, mesh_obj, actions, "rf_relay_dish.glb")


# =====================================================================
# 2. lighthouse_tower.glb (<=1100 tris, <=42 KB, 2 bones, 1 clip)
# =====================================================================
def build_lighthouse_tower():
    scene, col = reset_scene()
    m_stone = make_mat("VolcanicStone", (0.30, 0.26, 0.23), roughness=0.90)
    m_plaster = make_mat("TowerWhite", (0.91, 0.87, 0.79), roughness=0.76)
    m_terra = make_mat("TerracottaBand", (0.76, 0.30, 0.17), roughness=0.68)
    m_timber = make_mat("DoorTimber", (0.34, 0.21, 0.12), roughness=0.78)
    m_copper = make_mat("WeatheredCopper", (0.42, 0.56, 0.47), metallic=0.68, roughness=0.42)
    m_iron = make_mat("WroughtIron", (0.18, 0.19, 0.21), metallic=0.75, roughness=0.45)
    m_brass = make_mat("FresnelBrass", (0.88, 0.68, 0.22), metallic=0.92, roughness=0.22)
    m_beacon = make_mat("WarmBeacon", (1.0, 0.78, 0.28), roughness=0.18, emission=(1.0, 0.76, 0.24), emission_strength=3.2)

    tower_parts = [
        add_cyl(col, "Plinth", 3.15, 2.40, r2=2.70, segs=10, loc=(0, 0, 1.20), mat=m_stone, smooth=False),
        add_box(col, "EntrySill", (0.70, 1.35, 2.10), loc=(2.60, 0.0, 1.05), mat=m_stone),
        add_box(col, "EntryDoor", (0.14, 0.90, 1.85), loc=(2.92, 0.0, 0.95), mat=m_timber),
        add_cyl(col, "ShaftLower", 2.38, 6.40, r2=1.98, segs=12, loc=(0, 0, 5.60), mat=m_plaster, cap=False),
        add_cyl(col, "TerraBand", 2.00, 0.95, r2=1.92, segs=12, loc=(0, 0, 9.25), mat=m_terra, cap=False),
        add_cyl(col, "ShaftUpper", 1.92, 2.15, r2=1.80, segs=12, loc=(0, 0, 10.78), mat=m_plaster, cap=False),
        add_cyl(col, "CorbelRing", 2.15, 0.45, r2=2.48, segs=12, loc=(0, 0, 11.98), mat=m_stone),
        add_cyl(col, "GalleryDeck", 2.52, 0.22, segs=12, loc=(0, 0, 12.25), mat=m_stone),
        add_torus(col, "RailTop", 2.38, 0.045, maj_seg=12, min_seg=4, loc=(0, 0, 13.05), mat=m_iron),
        add_cyl(col, "LanternBase", 1.48, 0.35, segs=10, loc=(0, 0, 12.48), mat=m_iron),
        add_cyl(col, "LanternRing", 1.48, 0.22, segs=10, loc=(0, 0, 14.12), mat=m_iron),
        add_cyl(col, "CupolaDome", 1.66, 1.35, r2=0.22, segs=12, loc=(0, 0, 14.88), mat=m_copper),
        add_cyl(col, "CupolaFinial", 0.16, 0.90, r2=0.03, segs=6, loc=(0, 0, 15.85), mat=m_brass, cap=False),
    ]
    for i in range(7):
        ang = 2.0 * math.pi * i / 7.0
        tower_parts.append(add_cyl(col, f"RailPost_{i}", 0.035, 0.72, segs=4, loc=(math.cos(ang) * 2.38, math.sin(ang) * 2.38, 12.68), mat=m_iron, cap=False))
    for i in range(6):
        ang = 2.0 * math.pi * i / 6.0 + math.pi / 6.0
        tower_parts.append(add_cyl(col, f"Mullion_{i}", 0.045, 1.48, segs=4, loc=(math.cos(ang) * 1.40, math.sin(ang) * 1.40, 13.34), mat=m_iron, cap=False))

    # Fresnel Rotor inside the lantern room (high-contrast dual opposing optical drums + brass frame + warm beacon core)
    rotor_parts = [
        add_cyl(col, "RotorPedestal", 0.55, 0.22, segs=8, loc=(0, 0, 12.74), mat=m_brass, cap=False),
        add_cyl(col, "BeaconCore", 0.44, 0.78, segs=8, loc=(0, 0, 13.32), mat=m_beacon, cap=False),
        add_box(col, "BrassYoke", (1.28, 0.18, 0.92), loc=(0, 0, 13.32), mat=m_brass),
        # Dual opposing bullseye Fresnel lens rings & emitter faces along +/-Y
        add_cyl(col, "LensDrumA", 0.42, 0.34, r2=0.28, segs=8, loc=(0,  0.42, 13.32), rot=(math.radians(-90), 0, 0), mat=m_beacon),
        add_cyl(col, "LensDrumB", 0.42, 0.34, r2=0.28, segs=8, loc=(0, -0.42, 13.32), rot=(math.radians(90), 0, 0), mat=m_beacon),
        add_cyl(col, "HoodA", 0.46, 0.16, r2=0.46, segs=8, loc=(0,  0.24, 13.32), rot=(math.radians(90), 0, 0), mat=m_brass, cap=False),
        add_cyl(col, "HoodB", 0.46, 0.16, r2=0.46, segs=8, loc=(0, -0.24, 13.32), rot=(math.radians(90), 0, 0), mat=m_brass, cap=False),
    ]

    mesh_obj = apply_and_weight_rigid({
        "root_tower": tower_parts,
        "fresnel_rotor": rotor_parts,
    })

    arm_obj = build_armature(col, "Lighthouse_Armature", [
        ("root_tower", None, (0.0, 0.0, 0.0), (0.0, 0.0, 1.0)),
        ("fresnel_rotor", "root_tower", (0.0, 0.0, 12.74), (0.0, 0.0, 13.80)),
    ])
    bind_mesh_to_armature(mesh_obj, arm_obj)

    def anim_beacon(arm, end_f):
        key_root_static(arm, "root_tower", end_f)
        key_spin_bone(arm, "fresnel_rotor", end_f, revolutions=1.0, axis=(0.0, 1.0, 0.0))

    actions = [create_clip(arm_obj, "beacon_sweep", 6.0, anim_beacon)]
    push_nla_and_export(scene, arm_obj, mesh_obj, actions, "lighthouse_tower.glb")


# =====================================================================
# 3. trawler_boat.glb (<=1350 tris, <=48 KB, 4 bones, 2 clips)
# =====================================================================
def build_trawler_boat():
    scene, col = reset_scene()
    m_hull = make_mat("BoatHull", (0.16, 0.30, 0.39), roughness=0.55)
    m_red = make_mat("BoatTerracotta", (0.76, 0.25, 0.16), roughness=0.54)
    m_deck = make_mat("BoatTeakDeck", (0.52, 0.36, 0.22), roughness=0.74)
    m_cabin = make_mat("BoatWhiteCabin", (0.90, 0.86, 0.78), roughness=0.62)
    m_glass = make_mat("BridgeGlass", (0.10, 0.16, 0.22), metallic=0.25, roughness=0.12)
    m_steel = make_mat("MarineSteel", (0.48, 0.50, 0.52), metallic=0.80, roughness=0.35)
    m_brass = make_mat("MarineBrass", (0.85, 0.62, 0.22), metallic=0.88, roughness=0.26)
    m_amber = make_mat("MastBeacon", (1.0, 0.66, 0.16), roughness=0.22, emission=(1.0, 0.66, 0.16), emission_strength=2.2)

    # Tiny static keel bar sitting at Z=0..0.16 so root_keel anchors cleanly at Z=0
    keel_parts = [
        add_box(col, "KeelFoot", (0.30, 4.60, 0.16), loc=(0, -0.2, 0.08), mat=m_red),
    ]

    # Shaped Mediterranean hull mesh via lofted cross-sections (bow at +Y=3.95, stern at -Y=-3.65)
    bm = bmesh.new()
    # (y_pos, half_beam_bot, half_beam_top, z_bot, z_top)
    hull_secs = [
        (-3.65, 0.92, 1.18, 0.28, 1.32),
        (-2.20, 1.12, 1.42, 0.16, 1.34),
        ( 0.00, 1.22, 1.50, 0.14, 1.38),
        ( 2.00, 0.95, 1.32, 0.18, 1.52),
        ( 3.25, 0.38, 0.72, 0.28, 1.68),
        ( 3.95, 0.04, 0.08, 0.45, 1.82),
    ]
    rings = []
    for y, wb, wt, zb, zt in hull_secs:
        pts = [
            (-wt, y, zt),
            (-wb, y, zb),
            ( wb, y, zb),
            ( wt, y, zt),
        ]
        rings.append([bm.verts.new(p) for p in pts])
    # Transom stern cap
    bm.faces.new(rings[0])
    # Hull sides & bottom
    for i in range(len(rings) - 1):
        r0, r1 = rings[i], rings[i + 1]
        for k in range(3):
            bm.faces.new((r0[k], r1[k], r1[k + 1], r0[k + 1]))
        # Deck strip between starboard & port gunwale
        bm.faces.new((r0[3], r1[3], r1[0], r0[0]))
    # Bow stem cap
    bm.faces.new(rings[-1][::-1])
    hull_obj = _bm_to_obj(bm, "ShapedHull", col, mat=m_hull, smooth=False)

    hull_parts = [
        hull_obj,
        add_box(col, "GunwaleL", (0.14, 5.80, 0.18), loc=(-1.38, -0.60, 1.40), mat=m_red),
        add_box(col, "GunwaleR", (0.14, 5.80, 0.18), loc=( 1.38, -0.60, 1.40), mat=m_red),
        add_box(col, "GunwaleStern", (2.82, 0.14, 0.18), loc=(0.0, -3.55, 1.38), mat=m_red),
        add_box(col, "TeakDeck", (2.40, 5.40, 0.08), loc=(0.0, -0.60, 1.36), mat=m_deck),
        add_box(col, "CargoHatch", (1.30, 1.60, 0.28), loc=(0.0, 0.85, 1.52), mat=m_red),
        add_box(col, "WheelhouseBase", (1.92, 2.25, 1.85), loc=(0.0, -1.25, 2.30), mat=m_cabin, bevel=0.04),
        add_box(col, "BridgeVisor", (2.12, 2.55, 0.16), loc=(0.0, -1.20, 3.28), mat=m_red),
        add_box(col, "BridgeWindowF", (1.64, 0.08, 0.62), loc=(0.0, -0.10, 2.78), mat=m_glass),
        add_box(col, "BridgeWindowL", (0.08, 1.45, 0.56), loc=(-0.97, -1.25, 2.78), mat=m_glass),
        add_box(col, "BridgeWindowR", (0.08, 1.45, 0.56), loc=( 0.97, -1.25, 2.78), mat=m_glass),
        add_cyl(col, "ExhaustStack", 0.16, 1.45, r2=0.14, segs=8, loc=(-0.55, -2.05, 3.85), mat=m_steel, cap=False),
        add_cyl(col, "StackBand", 0.17, 0.25, segs=8, loc=(-0.55, -2.05, 4.28), mat=m_red, cap=False),
        add_cyl(col, "MainMast", 0.10, 3.55, r2=0.07, segs=8, loc=(0.0, 1.85, 3.15), mat=m_deck, cap=False),
        add_cyl(col, "RadarPost", 0.07, 1.50, segs=6, loc=(0.0, -1.05, 4.10), mat=m_steel, cap=False),
        add_ico(col, "MastLight", 0.11, subdiv=0, loc=(0.0, 1.85, 4.98), mat=m_amber),
        add_torus(col, "LifeBuoy", 0.22, 0.06, maj_seg=8, min_seg=4, loc=(0.99, -1.25, 2.10), rot=(0, math.radians(90), 0), mat=m_red),
    ]

    radar_parts = [
        add_cyl(col, "RadarHub", 0.12, 0.16, segs=8, loc=(0.0, -1.05, 4.90), mat=m_brass, cap=False),
        add_box(col, "RadarScanner", (1.35, 0.14, 0.12), loc=(0.0, -1.05, 5.02), mat=m_cabin),
        add_box(col, "RadarStripe", (0.22, 0.16, 0.13), loc=(0.56, -1.05, 5.02), mat=m_red),
    ]

    boom_parts = [
        add_cyl(col, "BoomCollar", 0.14, 0.22, segs=6, loc=(0.0, 1.85, 3.45), mat=m_brass, cap=False),
        add_box(col, "BoomSpar", (0.11, 2.45, 0.11), loc=(0.0, 0.72, 3.88), rot=(math.radians(-20), 0, 0), mat=m_deck),
        add_cyl(col, "WinchLine", 0.02, 0.85, segs=4, loc=(0.0, -0.35, 3.88), mat=m_steel, cap=False),
        add_ico(col, "TackleHook", 0.12, subdiv=0, loc=(0.0, -0.35, 3.42), mat=m_brass),
    ]

    mesh_obj = apply_and_weight_rigid({
        "root_keel": keel_parts,
        "hull_rock": hull_parts,
        "mast_radar": radar_parts,
        "cargo_boom": boom_parts,
    })

    arm_obj = build_armature(col, "Trawler_Armature", [
        ("root_keel", None, (0.0, 0.0, 0.0), (0.0, 0.0, 0.45)),
        ("hull_rock", "root_keel", (0.0, 0.0, 0.45), (0.0, 0.0, 1.45)),
        ("mast_radar", "hull_rock", (0.0, -1.05, 4.86), (0.0, -1.05, 5.36)),
        ("cargo_boom", "hull_rock", (0.0, 1.85, 3.45), (0.0, 1.85, 4.25)),
    ])
    bind_mesh_to_armature(mesh_obj, arm_obj)

    def anim_cruise(arm, end_f):
        key_root_static(arm, "root_keel", end_f)
        def rock_fn(u):
            roll_z = 4.2 * math.sin(2.0 * math.pi * u)
            pitch_x = 2.0 * math.cos(4.0 * math.pi * u)
            heave_y = 0.07 * math.sin(4.0 * math.pi * u)
            return ((0.0, heave_y, 0.0), (pitch_x, 0.0, roll_z))
        key_sampled_euler_bone(arm, "hull_rock", end_f, rock_fn, step_frames=2)
        key_spin_bone(arm, "mast_radar", end_f, revolutions=2.0, axis=(0.0, 1.0, 0.0))
        def boom_fn(u):
            yaw_y = 4.5 * math.sin(2.0 * math.pi * u - 0.5)
            pitch_x = 2.2 * math.sin(4.0 * math.pi * u - 0.4)
            return ((0.0, 0.0, 0.0), (pitch_x, yaw_y, 0.0))
        key_sampled_euler_bone(arm, "cargo_boom", end_f, boom_fn, step_frames=3)

    def anim_evade(arm, end_f):
        key_root_static(arm, "root_keel", end_f)
        def evade_rock(u):
            roll_z = 11.5 * math.sin(2.0 * math.pi * u)
            pitch_x = 5.5 * math.sin(4.0 * math.pi * u + 0.4)
            heave_y = 0.14 * math.sin(4.0 * math.pi * u)
            return ((0.0, heave_y, 0.0), (pitch_x, 0.0, roll_z))
        key_sampled_euler_bone(arm, "hull_rock", end_f, evade_rock, step_frames=2)
        key_spin_bone(arm, "mast_radar", end_f, revolutions=2.0, axis=(0.0, 1.0, 0.0))
        def evade_boom(u):
            yaw_y = 11.0 * math.sin(2.0 * math.pi * u - 0.6)
            pitch_x = 5.0 * math.cos(4.0 * math.pi * u)
            return ((0.0, 0.0, 0.0), (pitch_x, yaw_y, 0.0))
        key_sampled_euler_bone(arm, "cargo_boom", end_f, evade_boom, step_frames=2)

    actions = [
        create_clip(arm_obj, "sea_cruise", 3.6, anim_cruise),
        create_clip(arm_obj, "alert_evade", 1.8, anim_evade),
    ]
    push_nla_and_export(scene, arm_obj, mesh_obj, actions, "trawler_boat.glb")


# =====================================================================
# 4. coastal_palm.glb (<=650 tris, <=28 KB, 4 bones, 1 clip)
# =====================================================================
def build_coastal_palm():
    scene, col = reset_scene()
    m_bark = make_mat("PalmBark", (0.34, 0.25, 0.18), roughness=0.92)
    m_crown = make_mat("PalmCrownFiber", (0.44, 0.34, 0.20), roughness=0.88)
    m_frond = make_mat("PalmFrond", (0.24, 0.38, 0.17), roughness=0.76)

    bone_names = ("root_trunk", "trunk_mid", "crown_bend", "fronds_flutter")

    # Organic skinned palm trunk + 9 arched 3D V-section fronds built in bmesh with per-vertex weight layers
    bm = bmesh.new()
    w_layers = [bm.verts.layers.float.new(bn) for bn in bone_names]

    def add_weighted_vert(co, w):
        v = bm.verts.new(co)
        for bi, w_val in enumerate(w):
            v[w_layers[bi]] = w_val
        return v

    # 1. Segmented curved palm trunk (9 rings x 7 radial segs -> 122 tris)
    trunk_rings_spec = [
        (0.00, 0.00, 0.32, (1.00, 0.00, 0.00, 0.00)),
        (0.65, 0.02, 0.27, (0.90, 0.10, 0.00, 0.00)),
        (1.30, 0.06, 0.25, (0.60, 0.40, 0.00, 0.00)),
        (1.95, 0.11, 0.24, (0.25, 0.75, 0.00, 0.00)),
        (2.60, 0.16, 0.22, (0.00, 0.85, 0.15, 0.00)),
        (3.25, 0.20, 0.20, (0.00, 0.50, 0.50, 0.00)),
        (3.90, 0.23, 0.18, (0.00, 0.15, 0.85, 0.00)),
        (4.55, 0.25, 0.17, (0.00, 0.00, 0.90, 0.10)),
        (4.92, 0.26, 0.22, (0.00, 0.00, 0.60, 0.40)),
    ]
    segs = 7
    trunk_rings = []
    for z, y_off, rad, w in trunk_rings_spec:
        rv = []
        for s in range(segs):
            a = 2.0 * math.pi * s / segs
            rv.append(add_weighted_vert((rad * math.cos(a), y_off + rad * math.sin(a), z), w))
        trunk_rings.append(rv)

    for ri in range(len(trunk_rings) - 1):
        m_slot = 1 if ri == len(trunk_rings) - 2 else 0
        for s in range(segs):
            ns = (s + 1) % segs
            f = bm.faces.new((trunk_rings[ri][s], trunk_rings[ri][ns], trunk_rings[ri + 1][ns], trunk_rings[ri + 1][s]))
            f.material_index = m_slot
    # Cap top & bottom
    f_bot = bm.faces.new(trunk_rings[0][::-1]); f_bot.material_index = 0
    f_top = bm.faces.new(trunk_rings[-1]); f_top.material_index = 1

    # 2. 9 arched 3D V-section fronds radiating from crown (0.0, 0.26, 4.92)
    # Closed kite cross-section (left, mid-top, right, mid-bottom) -> tip vertex: visible from above & below with zero duplicate faces
    crown_origin = Vector((0.0, 0.26, 4.92))
    frond_profile = [
        # (radial_dist, z_arc, half_width, droop_edge_z, keel_thick, (root_w, mid_w, crown_w, frond_w))
        (0.05,  0.04, 0.07, -0.02, 0.036, (0.0, 0.0, 0.70, 0.30)),
        (0.65,  0.32, 0.28, -0.10, 0.030, (0.0, 0.0, 0.25, 0.75)),
        (1.35,  0.28, 0.34, -0.14, 0.024, (0.0, 0.0, 0.00, 1.00)),
        (2.05, -0.06, 0.22, -0.10, 0.016, (0.0, 0.0, 0.00, 1.00)),
        (2.55, -0.48, 0.00,  0.00, 0.000, (0.0, 0.0, 0.00, 1.00)),
    ]
    for fi in range(9):
        az = 2.0 * math.pi * fi / 9.0
        tilt_scale = 0.85 if fi % 2 == 0 else 1.18
        z_scale = 1.2 if fi % 2 == 1 else 0.9
        rot_z = Matrix.Rotation(az, 4, 'Z')
        sections = []
        v_tip = None
        for si, (dist, z_arc, hw, dz, keel, w) in enumerate(frond_profile):
            x_d = dist * tilt_scale
            z_c = z_arc * z_scale
            if si == len(frond_profile) - 1:
                v_tip = add_weighted_vert(crown_origin + rot_z @ Vector((x_d, 0.0, z_c)), w)
            else:
                v_l  = add_weighted_vert(crown_origin + rot_z @ Vector((x_d,  hw, z_c + dz)), w)
                v_mt = add_weighted_vert(crown_origin + rot_z @ Vector((x_d, 0.0, z_c)), w)
                v_r  = add_weighted_vert(crown_origin + rot_z @ Vector((x_d, -hw, z_c + dz)), w)
                v_mb = add_weighted_vert(crown_origin + rot_z @ Vector((x_d, 0.0, z_c - keel)), w)
                sections.append((v_l, v_mt, v_r, v_mb))

        # Base cap
        l0, mt0, r0, mb0 = sections[0]
        f_base = bm.faces.new((l0, mb0, r0, mt0)); f_base.material_index = 2

        for si in range(len(sections) - 1):
            l0, mt0, r0, mb0 = sections[si]
            l1, mt1, r1, mb1 = sections[si + 1]
            for verts in ((l0, mt0, mt1, l1), (mt0, r0, r1, mt1), (r0, mb0, mb1, r1), (mb0, l0, l1, mb1)):
                f = bm.faces.new(verts)
                f.material_index = 2

        # Taper cleanly to single frond tip
        l3, mt3, r3, mb3 = sections[-1]
        for verts in ((l3, mt3, v_tip), (mt3, r3, v_tip), (r3, mb3, v_tip), (mb3, l3, v_tip)):
            f = bm.faces.new(verts)
            f.material_index = 2

    bmesh.ops.triangulate(bm, faces=bm.faces)
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)

    bm.verts.ensure_lookup_table()
    vert_weights = [
        tuple(v[w_layers[bi]] for bi in range(len(bone_names)))
        for v in bm.verts
    ]

    mesh = bpy.data.meshes.new("CoastalPalm_Mesh")
    bm.to_mesh(mesh)
    bm.free()
    for p in mesh.polygons:
        p.use_smooth = True

    mesh_obj = bpy.data.objects.new("Prop_Mesh", mesh)
    mesh_obj.data.materials.append(m_bark)
    mesh_obj.data.materials.append(m_crown)
    mesh_obj.data.materials.append(m_frond)
    link_obj(mesh_obj, col)

    vgs = [mesh_obj.vertex_groups.new(name=bn) for bn in bone_names]
    for vi, w_tuple in enumerate(vert_weights):
        for bi, w_val in enumerate(w_tuple):
            if w_val > 0.001:
                vgs[bi].add([vi], w_val, 'REPLACE')

    arm_obj = build_armature(col, "Palm_Armature", [
        ("root_trunk", None, (0.0, 0.0, 0.0), (0.0, 0.0, 1.55)),
        ("trunk_mid", "root_trunk", (0.0, 0.08, 1.55), (0.0, 0.18, 3.25)),
        ("crown_bend", "trunk_mid", (0.0, 0.18, 3.25), (0.0, 0.25, 4.75)),
        ("fronds_flutter", "crown_bend", (0.0, 0.25, 4.75), (0.0, 0.26, 5.45)),
    ])
    bind_mesh_to_armature(mesh_obj, arm_obj)

    def anim_sway(arm, end_f):
        key_root_static(arm, "root_trunk", end_f)
        key_sampled_euler_bone(arm, "trunk_mid", end_f, lambda u: ((0, 0, 0), (1.8 * math.sin(2.0 * math.pi * u), 0.0, 3.4 * math.cos(2.0 * math.pi * u))), step_frames=4)
        key_sampled_euler_bone(arm, "crown_bend", end_f, lambda u: ((0, 0, 0), (2.8 * math.sin(2.0 * math.pi * u - 0.6), 0.0, 5.0 * math.cos(2.0 * math.pi * u - 0.6))), step_frames=4)
        key_sampled_euler_bone(arm, "fronds_flutter", end_f, lambda u: ((0, 0, 0), (4.5 * math.sin(4.0 * math.pi * u), 3.2 * math.sin(2.0 * math.pi * u), 4.0 * math.sin(4.0 * math.pi * u + 0.8))), step_frames=3)

    actions = [create_clip(arm_obj, "breeze_sway", 4.0, anim_sway)]
    push_nla_and_export(scene, arm_obj, mesh_obj, actions, "coastal_palm.glb")


# =====================================================================
# 5. race_gate.glb (<=800 tris, <=32 KB, 4 bones, 2 clips, ZERO neon cyan)
# =====================================================================
def build_race_gate():
    scene, col = reset_scene()
    m_alu = make_mat("BleachedAluminum", (0.83, 0.82, 0.79), metallic=0.78, roughness=0.34)
    m_terra = make_mat("TerracottaCanvas", (0.81, 0.30, 0.16), roughness=0.66)
    m_gold = make_mat("AnodizedGold", (0.89, 0.66, 0.20), metallic=0.88, roughness=0.26)
    m_sand = make_mat("SandStripe", (0.93, 0.86, 0.74), roughness=0.72)

    frame_parts = [
        # Ground skids & gold corner brackets
        add_box(col, "SkidL", (0.52, 0.88, 0.14), loc=(-2.10, 0.0, 0.07), mat=m_alu, bevel=0.015),
        add_box(col, "SkidR", (0.52, 0.88, 0.14), loc=( 2.10, 0.0, 0.07), mat=m_alu, bevel=0.015),
        add_cyl(col, "CollarL", 0.15, 0.18, segs=8, loc=(-2.10, 0.0, 0.22), mat=m_gold, cap=False),
        add_cyl(col, "CollarR", 0.15, 0.18, segs=8, loc=( 2.10, 0.0, 0.22), mat=m_gold, cap=False),
        # Tubular bleached aluminum uprights
        add_cyl(col, "PostL", 0.10, 3.50, segs=8, loc=(-2.10, 0.0, 1.95), mat=m_alu, cap=False),
        add_cyl(col, "PostR", 0.10, 3.50, segs=8, loc=( 2.10, 0.0, 1.95), mat=m_alu, cap=False),
        # Upper gold shoulder joints & crossbar truss
        add_box(col, "CornerL", (0.30, 0.28, 0.30), loc=(-2.10, 0.0, 3.74), mat=m_gold, bevel=0.02),
        add_box(col, "CornerR", (0.30, 0.28, 0.30), loc=( 2.10, 0.0, 3.74), mat=m_gold, bevel=0.02),
        add_box(col, "TopBanner", (4.10, 0.14, 0.44), loc=(0.0, 0.0, 3.74), mat=m_terra),
        add_box(col, "BannerSandBand", (4.12, 0.16, 0.12), loc=(0.0, 0.0, 3.74), mat=m_sand),
        add_box(col, "TopRail", (4.40, 0.18, 0.08), loc=(0.0, 0.0, 3.98), mat=m_alu),
        # Center anemometer mast & pennant horizontal booms
        add_cyl(col, "AnemMast", 0.045, 0.26, segs=6, loc=(0.0, 0.0, 4.10), mat=m_gold, cap=False),
        add_cyl(col, "PennantArmL", 0.03, 0.34, segs=6, loc=(-1.92, 0.0, 3.28), rot=(0, math.radians(90), 0), mat=m_alu, cap=False),
        add_cyl(col, "PennantArmR", 0.03, 0.34, segs=6, loc=( 1.92, 0.0, 3.28), rot=(0, math.radians(90), 0), mat=m_alu, cap=False),
    ]

    # 3-cup gold & terracotta anemometer rotor at top center (0, 0, 4.24)
    anem_parts = [
        add_cyl(col, "AnemHub", 0.075, 0.12, segs=6, loc=(0.0, 0.0, 4.24), mat=m_alu),
    ]
    for i in range(3):
        ang = 2.0 * math.pi * i / 3.0
        dx, dy = math.cos(ang), math.sin(ang)
        anem_parts.append(add_cyl(col, f"AnemArm_{i}", 0.018, 0.34, segs=4, loc=(dx * 0.17, dy * 0.17, 4.25), rot=(0, math.radians(90), ang), mat=m_alu, cap=False))
        anem_parts.append(add_cyl(col, f"AnemCup_{i}", 0.075, 0.065, r2=0.025, segs=6, loc=(dx * 0.35, dy * 0.35, 4.25), rot=(math.radians(90), 0, ang), mat=m_gold if i < 2 else m_terra))

    def make_pennant(side_sign, x_center):
        # Tapered double-sided swallowtail survey pennant built from 3 clean convex quads (crisp concave notch)
        bm = bmesh.new()
        y_f, y_b = -0.02, 0.02
        top_l = (x_center - 0.11, y_f, 3.28)
        top_r = (x_center + 0.11, y_f, 3.28)
        mid_r = (x_center + 0.09, y_f, 2.55)
        mid_c = (x_center,        y_f, 2.55)
        mid_l = (x_center - 0.09, y_f, 2.55)
        tip_r = (x_center + 0.07, y_f, 1.95)
        notch = (x_center,        y_f, 2.18)
        tip_l = (x_center - 0.07, y_f, 1.95)

        def add_fb(p):
            return bm.verts.new(p), bm.verts.new((p[0], y_b, p[2]))

        f_tl, b_tl = add_fb(top_l)
        f_tr, b_tr = add_fb(top_r)
        f_mr, b_mr = add_fb(mid_r)
        f_mc, b_mc = add_fb(mid_c)
        f_ml, b_ml = add_fb(mid_l)
        f_br, b_br = add_fb(tip_r)
        f_nt, b_nt = add_fb(notch)
        f_bl, b_bl = add_fb(tip_l)

        # Front faces
        bm.faces.new((f_tl, f_tr, f_mr, f_ml))
        bm.faces.new((f_ml, f_mc, f_nt, f_bl))
        bm.faces.new((f_mc, f_mr, f_br, f_nt))
        # Back faces
        bm.faces.new((b_ml, b_mr, b_tr, b_tl))
        bm.faces.new((b_bl, b_nt, b_mc, b_ml))
        bm.faces.new((b_nt, b_br, b_mr, b_mc))
        # Perimeter rim
        rim = [
            (f_tl, b_tl), (f_tr, b_tr), (f_mr, b_mr),
            (f_br, b_br), (f_nt, b_nt), (f_bl, b_bl), (f_ml, b_ml),
        ]
        for i in range(len(rim)):
            ni = (i + 1) % len(rim)
            bm.faces.new((rim[i][0], rim[i][1], rim[ni][1], rim[ni][0]))

        tag = "L" if side_sign < 0 else "R"
        p_main = _bm_to_obj(bm, f"Pennant_{tag}", col, mat=m_terra, smooth=False)
        p_gold = add_box(col, f"PennantTrim_{tag}", (0.24, 0.06, 0.10), loc=(x_center, 0.0, 3.25), mat=m_gold)
        return [p_main, p_gold]

    pennant_l_parts = make_pennant(-1.0, -1.80)
    pennant_r_parts = make_pennant( 1.0,  1.80)

    mesh_obj = apply_and_weight_rigid({
        "root_frame": frame_parts,
        "anemometer_spin": anem_parts,
        "pennant_left": pennant_l_parts,
        "pennant_right": pennant_r_parts,
    })

    arm_obj = build_armature(col, "RaceGate_Armature", [
        ("root_frame", None, (0.0, 0.0, 0.0), (0.0, 0.0, 1.0)),
        ("anemometer_spin", "root_frame", (0.0, 0.0, 4.18), (0.0, 0.0, 4.55)),
        ("pennant_left", "root_frame", (-1.80, 0.0, 3.28), (-1.80, 0.0, 3.60)),
        ("pennant_right", "root_frame", ( 1.80, 0.0, 3.28), ( 1.80, 0.0, 3.60)),
    ])
    bind_mesh_to_armature(mesh_obj, arm_obj)

    def anim_idle(arm, end_f):
        key_root_static(arm, "root_frame", end_f)
        key_spin_bone(arm, "anemometer_spin", end_f, revolutions=1.0, axis=(0.0, 1.0, 0.0))
        key_sampled_euler_bone(arm, "pennant_left", end_f, lambda u: ((0, 0, 0), (14.0 + 7.0 * math.sin(2.0 * math.pi * u), 6.0 * math.sin(4.0 * math.pi * u), 5.0 * math.cos(2.0 * math.pi * u))), step_frames=2)
        key_sampled_euler_bone(arm, "pennant_right", end_f, lambda u: ((0, 0, 0), (14.0 + 7.0 * math.sin(2.0 * math.pi * u + 1.1), -6.0 * math.sin(4.0 * math.pi * u + 0.7), -5.0 * math.cos(2.0 * math.pi * u + 1.1))), step_frames=2)

    def anim_cleared(arm, end_f):
        key_root_static(arm, "root_frame", end_f)
        key_spin_bone(arm, "anemometer_spin", end_f, revolutions=2.0, axis=(0.0, 1.0, 0.0))
        def kick(u, sign):
            # Wake-blast snap aft + damped oscillation settle
            ang_x = 42.0 * math.sin(math.pi * u) * math.cos(2.5 * math.pi * u)
            ang_z = sign * 12.0 * math.sin(2.0 * math.pi * u) * (1.0 - u)
            return ((0, 0, 0), (ang_x, sign * 14.0 * math.sin(3.0 * math.pi * u) * (1.0 - u), ang_z))
        key_sampled_euler_bone(arm, "pennant_left", end_f, lambda u: kick(u, -1.0), step_frames=1)
        key_sampled_euler_bone(arm, "pennant_right", end_f, lambda u: kick(u,  1.0), step_frames=1)

    actions = [
        create_clip(arm_obj, "gate_idle_wind", 2.0, anim_idle),
        create_clip(arm_obj, "gate_cleared", 0.6, anim_cleared),
    ]
    push_nla_and_export(scene, arm_obj, mesh_obj, actions, "race_gate.glb")


def main():
    build_rf_relay_dish()
    build_lighthouse_tower()
    build_trawler_boat()
    build_coastal_palm()
    build_race_gate()
    print("ALL_5_HERO_ANIMATED_PROPS_BUILT")


if __name__ == "__main__":
    main()
