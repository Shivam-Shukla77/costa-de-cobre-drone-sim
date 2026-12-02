"""Build DIY Quadcopter V2 in Blender, rig 4 rotors with Spin animation, and export quadcopter.glb for r3d."""

import math
import os
import tempfile
import bpy
import bmesh
from mathutils import Vector, Matrix, Euler, Quaternion

OUTPUT_GLB = r"D:\3d moddeling\quadcopter.glb"
OUTPUT_BLEND = r"D:\3d moddeling\quadcopter_v2.blend"

# =========================================================
# TOGGLE PARTS (Set True/False to build in parts)
# =========================================================
BUILD_FRAME = True
BUILD_MOTORS_AND_PROPS = True
BUILD_ELECTRONICS = True
BUILD_WIRES_AND_SCENE = True

# =========================================================
# 0. Scene & Collection Setup
# =========================================================
bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.unit_settings.system = 'METRIC'

root_col = bpy.data.collections.new("DIY_Quadcopter_V2")
scene.collection.children.link(root_col)

drone_body_objects = []
rotor_objects = {1: [], 2: [], 3: [], 4: []}
studio_objects = []


def link_obj(obj, col=root_col):
    for c in list(obj.users_collection):
        c.objects.unlink(obj)
    col.objects.link(obj)


def register_drone_part(obj, rotor_idx=None):
    if rotor_idx is None:
        drone_body_objects.append(obj)
    else:
        rotor_objects[rotor_idx].append(obj)
    return obj


def transform_bmesh(bm, location=(0.0, 0.0, 0.0), rotation=(0.0, 0.0, 0.0), scale=(1.0, 1.0, 1.0)):
    s_mat = Matrix.Diagonal((scale[0], scale[1], scale[2], 1.0))
    r_mat = Euler(rotation, 'XYZ').to_matrix().to_4x4()
    t_mat = Matrix.Translation(Vector(location))
    bmesh.ops.transform(bm, matrix=t_mat @ r_mat @ s_mat, verts=bm.verts)


def assign_planar_perfboard_uvs(mesh, pitch_per_meter=393.7):
    """Assign world-scale UV coordinates for 2.54mm perfboard tiling across XY faces."""
    uv_layer = mesh.uv_layers.new(name="UVMap")
    for poly in mesh.polygons:
        n = poly.normal
        for loop_idx in poly.loop_indices:
            v = mesh.vertices[mesh.loops[loop_idx].vertex_index].co
            if abs(n.z) >= 0.5:
                uv_layer.data[loop_idx].uv = (v.x * pitch_per_meter, v.y * pitch_per_meter)
            elif abs(n.x) >= abs(n.y):
                uv_layer.data[loop_idx].uv = (v.y * pitch_per_meter, v.z * pitch_per_meter)
            else:
                uv_layer.data[loop_idx].uv = (v.x * pitch_per_meter, v.z * pitch_per_meter)


def create_box(
    name,
    size,
    location=(0, 0, 0),
    rotation=(0, 0, 0),
    mat=None,
    col=root_col,
    bevel=0.0,
    segs=2,
    smooth=False,
    planar_uv=False,
):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    bmesh.ops.transform(bm, matrix=Matrix.Diagonal((size[0], size[1], size[2], 1.0)), verts=bm.verts)
    if bevel > 0.0:
        bmesh.ops.bevel(bm, geom=list(bm.edges), offset=bevel, segments=segs, profile=0.5, affect='EDGES', clamp_overlap=True)
    transform_bmesh(bm, location=location, rotation=rotation)
    mesh = bpy.data.meshes.new(name + "_Mesh")
    bm.to_mesh(mesh)
    bm.free()
    for p in mesh.polygons:
        p.use_smooth = smooth or (bevel > 0.0)
    if planar_uv:
        assign_planar_perfboard_uvs(mesh)
    obj = bpy.data.objects.new(name, mesh)
    if mat:
        obj.data.materials.append(mat)
    link_obj(obj, col)
    return obj


def create_cyl(name, r1, depth, r2=None, segs=28, location=(0, 0, 0), rotation=(0, 0, 0), mat=None, col=root_col, smooth=True):
    if r2 is None:
        r2 = r1
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, cap_tris=False, segments=segs, radius1=r1, radius2=r2, depth=depth)
    transform_bmesh(bm, location=location, rotation=rotation)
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


def create_sphere(name, radius, scale=(1, 1, 1), location=(0, 0, 0), rotation=(0, 0, 0), mat=None, col=root_col):
    bm = bmesh.new()
    bmesh.ops.create_uvsphere(bm, u_segments=20, v_segments=14, radius=radius)
    transform_bmesh(bm, location=location, rotation=rotation, scale=scale)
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


# =========================================================
# Materials (Baked glTF-Ready Perfboard + PBR)
# =========================================================
def make_pbr(name, color, metallic=0.0, roughness=0.4, coat=0.0, transmission=0.0):
    mat = bpy.data.materials.new(name=name)
    mat.use_nodes = True
    bsdf = next(n for n in mat.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    bsdf.inputs["Base Color"].default_value = (*color, 1.0)
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = roughness
    if coat > 0.0:
        if "Coat Weight" in bsdf.inputs:
            bsdf.inputs["Coat Weight"].default_value = coat
        elif "Clearcoat" in bsdf.inputs:
            bsdf.inputs["Clearcoat"].default_value = coat
    if transmission > 0.0:
        if "Transmission Weight" in bsdf.inputs:
            bsdf.inputs["Transmission Weight"].default_value = transmission
        elif "Transmission" in bsdf.inputs:
            bsdf.inputs["Transmission"].default_value = transmission
    return mat


def _smoothstep(edge0, edge1, x):
    t = max(0.0, min(1.0, (x - edge0) / (edge1 - edge0)))
    return t * t * (3.0 - 2.0 * t)


def _lerp(a, b, t):
    return a + (b - a) * t


def _save_and_pack_image(name, width, height, rgba_floats, colorspace="sRGB", tmp_dir=None):
    img = bpy.data.images.new(name=name, width=width, height=height, alpha=True)
    img.colorspace_settings.name = colorspace
    img.pixels.foreach_set(rgba_floats)
    img.file_format = 'PNG'
    path = os.path.join(tmp_dir, f"{name}.png")
    img.filepath_raw = path
    img.save()
    img.pack()
    return img


def create_perfboard_material():
    """Generate a tileable 2.54mm perfboard cell (albedo, metallic-roughness, normal) for glTF."""
    res = 128
    albedo = [0.0] * (res * res * 4)
    orm = [0.0] * (res * res * 4)
    normal = [0.0] * (res * res * 4)
    heights = [0.0] * (res * res)

    board_col = (0.28, 0.09, 0.015)
    hole_col = (0.015, 0.008, 0.004)
    copper_col = (0.76, 0.42, 0.16)

    for y in range(res):
        fy = (y + 0.5) / res - 0.5
        for x in range(res):
            fx = (x + 0.5) / res - 0.5
            d = math.hypot(fx, fy) * 2.0  # 0 at center, 1 at edge midpoint

            t_pad_col = _smoothstep(0.19, 0.23, d)
            pad_r = _lerp(hole_col[0], copper_col[0], t_pad_col)
            pad_g = _lerp(hole_col[1], copper_col[1], t_pad_col)
            pad_b = _lerp(hole_col[2], copper_col[2], t_pad_col)

            # Mask: 1 inside copper pad/hole, 0 on phenolic board
            mask = 1.0 - _smoothstep(0.34, 0.38, d)
            r = _lerp(board_col[0], pad_r, mask)
            g = _lerp(board_col[1], pad_g, mask)
            b = _lerp(board_col[2], pad_b, mask)

            # Metallic: copper ring only (0.20..0.38)
            metal = _smoothstep(0.20, 0.24, d) * (1.0 - _smoothstep(0.34, 0.38, d)) * 0.88
            rough = _lerp(0.34, 0.20, metal)
            if d < 0.20:
                rough = 0.85

            # Height for normal map: recessed hole, slightly raised copper ring, flat board
            if d < 0.21:
                h = -0.8 * (1.0 - _smoothstep(0.16, 0.21, d))
            elif d < 0.38:
                h = 0.35 * (1.0 - _smoothstep(0.33, 0.38, d))
            else:
                h = 0.0
            heights[y * res + x] = h

            idx = (y * res + x) * 4
            albedo[idx : idx + 4] = [r, g, b, 1.0]
            # glTF metallicRoughnessTexture: G = roughness, B = metallic
            orm[idx : idx + 4] = [1.0, rough, metal, 1.0]

    # Compute tangent-space normal map from heightfield
    strength = 1.8
    for y in range(res):
        ym = (y - 1) % res
        yp = (y + 1) % res
        for x in range(res):
            xm = (x - 1) % res
            xp = (x + 1) % res
            dhdx = (heights[y * res + xp] - heights[y * res + xm]) * 0.5 * strength
            dhdy = (heights[yp * res + x] - heights[ym * res + x]) * 0.5 * strength
            nv = Vector((-dhdx, -dhdy, 1.0)).normalized()
            idx = (y * res + x) * 4
            normal[idx : idx + 4] = [nv.x * 0.5 + 0.5, nv.y * 0.5 + 0.5, nv.z * 0.5 + 0.5, 1.0]

    with tempfile.TemporaryDirectory() as tmp_dir:
        img_albedo = _save_and_pack_image("Perf_Albedo", res, res, albedo, "sRGB", tmp_dir)
        img_orm = _save_and_pack_image("Perf_ORM", res, res, orm, "Non-Color", tmp_dir)
        img_normal = _save_and_pack_image("Perf_Normal", res, res, normal, "Non-Color", tmp_dir)

    mat = bpy.data.materials.new(name="Perfboard_Deep_Amber_V2")
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()

    out = nt.nodes.new("ShaderNodeOutputMaterial")
    bsdf = nt.nodes.new("ShaderNodeBsdfPrincipled")
    nt.links.new(bsdf.outputs["BSDF"], out.inputs["Surface"])

    tex_albedo = nt.nodes.new("ShaderNodeTexImage")
    tex_albedo.image = img_albedo
    nt.links.new(tex_albedo.outputs["Color"], bsdf.inputs["Base Color"])

    tex_orm = nt.nodes.new("ShaderNodeTexImage")
    tex_orm.image = img_orm
    sep = nt.nodes.new("ShaderNodeSeparateColor")
    nt.links.new(tex_orm.outputs["Color"], sep.inputs["Color"])
    nt.links.new(sep.outputs["Green"], bsdf.inputs["Roughness"])
    nt.links.new(sep.outputs["Blue"], bsdf.inputs["Metallic"])

    tex_norm = nt.nodes.new("ShaderNodeTexImage")
    tex_norm.image = img_normal
    nmap = nt.nodes.new("ShaderNodeNormalMap")
    nmap.inputs["Strength"].default_value = 0.75
    nt.links.new(tex_norm.outputs["Color"], nmap.inputs["Color"])
    nt.links.new(nmap.outputs["Normal"], bsdf.inputs["Normal"])

    if "Coat Weight" in bsdf.inputs:
        bsdf.inputs["Coat Weight"].default_value = 0.35
    return mat


def create_deskmat_material():
    mat = bpy.data.materials.new(name="DeskMat_Fabric_Dark")
    mat.use_nodes = True
    nt = mat.node_tree
    bsdf = next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED")
    bsdf.inputs["Base Color"].default_value = (0.02, 0.02, 0.024, 1.0)
    bsdf.inputs["Roughness"].default_value = 0.88
    return mat


mat_perf = create_perfboard_material()
mat_deskmat = create_deskmat_material()
mat_silver = make_pbr("Motor_Brushed_Steel", (0.76, 0.78, 0.82), metallic=0.95, roughness=0.20)
mat_solder = make_pbr("Solder_Tin", (0.82, 0.83, 0.85), metallic=0.96, roughness=0.16)
mat_prop_black = make_pbr("Prop_Gloss_Black", (0.025, 0.028, 0.034), metallic=0.05, roughness=0.22, coat=0.35)
mat_prop_tip = make_pbr("Prop_Front_Accent", (0.95, 0.32, 0.05), metallic=0.0, roughness=0.25, coat=0.35)
mat_pcb_blue = make_pbr("MPU6050_Royal_Blue", (0.015, 0.09, 0.42), metallic=0.05, roughness=0.28, coat=0.3)
mat_pcb_black = make_pbr("Controller_Matte_Black", (0.02, 0.02, 0.024), metallic=0.05, roughness=0.35)
mat_rf_shield = make_pbr("Metal_RF_Shield", (0.72, 0.74, 0.76), metallic=0.92, roughness=0.26)
mat_gold = make_pbr("Gold_Pads", (0.90, 0.68, 0.18), metallic=0.96, roughness=0.20)
mat_fpc_orange = make_pbr("FPC_Kapton_Orange", (0.58, 0.24, 0.03), metallic=0.15, roughness=0.30)
mat_white_plastic = make_pbr("Connector_White", (0.86, 0.85, 0.82), metallic=0.0, roughness=0.40)
mat_hotglue = make_pbr("HotGlue_Clear", (0.90, 0.88, 0.84), metallic=0.0, roughness=0.18, transmission=0.45)
mat_wire_red = make_pbr("Wire_Red", (0.68, 0.03, 0.03), roughness=0.38)
mat_wire_black = make_pbr("Wire_Black", (0.015, 0.015, 0.015), roughness=0.40)
mat_wire_blue = make_pbr("Wire_Blue", (0.04, 0.18, 0.68), roughness=0.38)
mat_lens = make_pbr("Lens_Dark_Optic", (0.01, 0.03, 0.08), metallic=0.1, roughness=0.04, coat=0.8)
mat_smd_tan = make_pbr("SMD_Cap_Tan", (0.55, 0.36, 0.18), roughness=0.35)

# Front-left (+X/+Y rotated heading), Front-right, Rear-left, Rear-right
ARM_SPECS = [
    {"angle": math.radians(38),  "length": 0.078, "width": 0.019, "dist": 0.050},
    {"angle": math.radians(132), "length": 0.080, "width": 0.019, "dist": 0.051},
    {"angle": math.radians(222), "length": 0.077, "width": 0.019, "dist": 0.049},
    {"angle": math.radians(318), "length": 0.079, "width": 0.019, "dist": 0.050},
]


# =========================================================
# PART 1: Perfboard Cross Frame, Solder Blobs & Hot Glue
# =========================================================
def build_frame():
    col = bpy.data.collections.new("Part1_Perfboard_Frame")
    root_col.children.link(col)

    thick = 0.0018
    deck_z = 0.0135

    register_drone_part(
        create_box("Center_Perfboard_Deck", (0.046, 0.046, thick), (0.0, 0.0, deck_z), (0, 0, math.radians(6)), mat_perf, col, planar_uv=True)
    )

    for idx, spec in enumerate(ARM_SPECS):
        ang = spec["angle"]
        cx = math.cos(ang) * spec["dist"]
        cy = math.sin(ang) * spec["dist"]
        register_drone_part(
            create_box(f"Perfboard_Arm_{idx+1}", (spec["length"], spec["width"], thick), (cx, cy, deck_z - 0.0003), (0, 0, ang), mat_perf, col, planar_uv=True)
        )

        # Translucent hot-glue bead tucked right at the arm-to-center seam
        gx = math.cos(ang) * 0.023
        gy = math.sin(ang) * 0.023
        register_drone_part(
            create_sphere(f"HotGlue_Joint_{idx+1}", 0.0042, (1.4, 1.8, 0.32), (gx, gy, deck_z + 0.0004), (0, 0, ang), mat_hotglue, col)
        )

        # Tiny MOSFET/diode driver component + solder blobs near each arm root
        dx = math.cos(ang) * 0.033
        dy = math.sin(ang) * 0.033
        register_drone_part(
            create_box(f"Driver_FET_{idx+1}", (0.0030, 0.0018, 0.0011), (dx, dy, deck_z + 0.0012), (0, 0, ang), mat_pcb_black, col)
        )
        register_drone_part(
            create_sphere(
                f"Solder_Blob_{idx+1}",
                0.0011,
                (1.0, 1.0, 0.55),
                (dx + 0.0022 * math.cos(ang), dy + 0.0022 * math.sin(ang), deck_z + 0.0009),
                mat=mat_solder,
                col=col,
            )
        )


# =========================================================
# PART 2: 8520 Coreless Motors & Sleek Micro-Propellers
# =========================================================
def create_sleek_prop_mesh(name="Sleek_Micro_Prop_Mesh", mirror_x=False):
    bm = bmesh.new()
    # Thin, realistic 55mm-diameter micro-drone propeller blades
    profile = [
        (0.0015, 0.0016, 0.00040, 22),
        (0.0075, 0.0029, 0.00028, 18),
        (0.0165, 0.0033, 0.00020, 14),
        (0.0240, 0.0024, 0.00014, 11),
        (0.0275, 0.0008, 0.00010,  9),
    ]
    for side in (-1, 1):
        prev_ring = None
        for r, chord, thick, deg in profile:
            pitch = math.radians(deg) * side
            x = side * r * (-1.0 if mirror_x else 1.0)
            pts = [
                Vector((x, -chord * math.cos(pitch),  thick + chord * math.sin(pitch))),
                Vector((x,  chord * math.cos(pitch),  thick - chord * math.sin(pitch))),
                Vector((x,  chord * math.cos(pitch), -thick - chord * math.sin(pitch))),
                Vector((x, -chord * math.cos(pitch), -thick + chord * math.sin(pitch))),
            ]
            ring = [bm.verts.new(p) for p in pts]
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


def get_motor_positions():
    positions = []
    for spec in ARM_SPECS:
        ang = spec["angle"]
        mdist = spec["dist"] + spec["length"] * 0.43
        positions.append((math.cos(ang) * mdist, math.sin(ang) * mdist, 0.0254))
    return positions


def build_motors_and_props():
    col = bpy.data.collections.new("Part2_Motors_Propellers")
    root_col.children.link(col)

    prop_mesh_cw = create_sleek_prop_mesh("Sleek_Micro_Prop_CW_Mesh", mirror_x=False)
    prop_mesh_ccw = create_sleek_prop_mesh("Sleek_Micro_Prop_CCW_Mesh", mirror_x=True)

    for idx, (mx, my, prop_z) in enumerate(get_motor_positions()):
        rotor_id = idx + 1

        # 8.5mm x 20mm brushed silver motor can + bottom end-cap (fixed to frame)
        register_drone_part(create_cyl(f"Coreless_Motor_{rotor_id}", 0.00425, 0.019, segs=32, location=(mx, my, 0.0125), mat=mat_silver, col=col))
        register_drone_part(create_cyl(f"Motor_EndCap_{rotor_id}", 0.0041, 0.0018, segs=24, location=(mx, my, 0.0025), mat=mat_pcb_black, col=col))

        # Rotating assembly: motor shaft + tapered prop hub + propeller blades
        register_drone_part(
            create_cyl(f"Motor_Shaft_{rotor_id}", 0.00055, 0.0062, segs=14, location=(mx, my, 0.0242), mat=mat_silver, col=col),
            rotor_idx=rotor_id,
        )
        # Front props (arms 1 & 2, +Y side) get an orange/accent hub cap for clear forward orientation
        hub_mat = mat_prop_tip if my > 0.0 else mat_prop_black
        register_drone_part(
            create_cyl(f"Prop_Hub_{rotor_id}", 0.0021, 0.0034, r2=0.0016, segs=22, location=(mx, my, 0.0252), mat=hub_mat, col=col),
            rotor_idx=rotor_id,
        )

        mesh_copy = (prop_mesh_ccw if idx % 2 == 1 else prop_mesh_cw).copy()
        blades = bpy.data.objects.new(f"Prop_Blades_{rotor_id}", mesh_copy)
        blades.location = (mx, my, prop_z)
        blades.rotation_euler = (0.0, 0.0, math.radians(18 + idx * 46))
        blades.data.materials.append(mat_prop_black)
        link_obj(blades, col)
        register_drone_part(blades, rotor_idx=rotor_id)


# =========================================================
# PART 3: Detailed Blue MPU-6050 & XIAO/Camera Stack
# =========================================================
def build_electronics():
    col = bpy.data.collections.new("Part3_Electronics")
    root_col.children.link(col)

    # --- 1. Blue MPU-6050 Breakout Board ---
    mpu_loc = Vector((-0.016, -0.013, 0.0156))
    mpu_rot = (0.0, 0.0, math.radians(40))
    mpu_rmat = Euler(mpu_rot, 'XYZ').to_matrix()

    register_drone_part(create_box("MPU6050_PCB", (0.020, 0.0155, 0.0015), mpu_loc, mpu_rot, mat_pcb_blue, col))
    register_drone_part(create_box("MPU6050_QFN_Chip", (0.0040, 0.0040, 0.0009), mpu_loc + mpu_rmat @ Vector((-0.001, 0.0, 0.0011)), mpu_rot, mat_pcb_black, col))

    for j, off in enumerate([(-0.005, 0.003), (-0.005, -0.002), (0.002, 0.004), (0.002, -0.004)]):
        register_drone_part(create_box(f"MPU_SMD_{j+1}", (0.0016, 0.0009, 0.0006), mpu_loc + mpu_rmat @ Vector((off[0], off[1], 0.0010)), mpu_rot, mat_smd_tan, col))

    register_drone_part(create_box("MPU_Header_Shroud", (0.0022, 0.0145, 0.0016), mpu_loc + mpu_rmat @ Vector((0.0076, 0.0, 0.0014)), mpu_rot, mat_pcb_black, col))
    for i in range(8):
        p_pos = mpu_loc + mpu_rmat @ Vector((0.0076, -0.0060 + i * 0.00172, 0.0023))
        register_drone_part(create_cyl(f"MPU_Pin_{i+1}", 0.00035, 0.0016, segs=10, location=p_pos, mat=mat_gold, col=col))

    # --- 2. Central Controller + Camera Stack ---
    cam_loc = Vector((0.004, 0.004, 0.0168))
    cam_rot = (0.0, 0.0, math.radians(40))
    cam_rmat = Euler(cam_rot, 'XYZ').to_matrix()

    register_drone_part(create_box("Controller_PCB", (0.024, 0.019, 0.0016), cam_loc, cam_rot, mat_pcb_black, col))
    register_drone_part(create_box("USB_C_Port", (0.0065, 0.0085, 0.0030), cam_loc + cam_rmat @ Vector((0.0095, 0.0, 0.0020)), cam_rot, mat_rf_shield, col, bevel=0.0004))
    for side in (-1, 1):
        for k in range(7):
            pad_p = cam_loc + cam_rmat @ Vector((-0.0075 + k * 0.0025, side * 0.0090, 0.0009))
            register_drone_part(create_cyl(f"Castellated_Pad_{side}_{k}", 0.0006, 0.0005, segs=10, location=pad_p, mat=mat_gold, col=col))

    register_drone_part(create_box("FPC_ZIF_Connector", (0.0038, 0.0135, 0.0015), cam_loc + cam_rmat @ Vector((-0.0085, 0.0, 0.0015)), cam_rot, mat_white_plastic, col))
    register_drone_part(create_box("FPC_Ribbon_Cable", (0.011, 0.0075, 0.00035), cam_loc + cam_rmat @ Vector((-0.0025, 0.0, 0.0025)), cam_rot, mat_fpc_orange, col))

    lens_base = cam_loc + cam_rmat @ Vector((0.0025, 0.0, 0.0052))
    register_drone_part(create_box("Camera_Module_Body", (0.0082, 0.0082, 0.0052), lens_base, cam_rot, mat_pcb_black, col, bevel=0.00035))
    register_drone_part(create_cyl("Camera_Lens_Ring", 0.0034, 0.0024, segs=28, location=cam_loc + cam_rmat @ Vector((0.0025, 0.0, 0.0084)), mat=mat_pcb_black, col=col))
    register_drone_part(create_cyl("Camera_Lens_Optic", 0.0022, 0.0004, segs=28, location=cam_loc + cam_rmat @ Vector((0.0025, 0.0, 0.0095)), mat=mat_lens, col=col))


# =========================================================
# PART 4: Wires, JST Plug, Textured Mat & Moody Lighting
# =========================================================
def create_wire_mesh(name, points, radius, mat, col):
    curve_data = bpy.data.curves.new(name=name + "_Curve", type='CURVE')
    curve_data.dimensions = '3D'
    curve_data.bevel_depth = radius
    curve_data.bevel_resolution = 4
    spline = curve_data.splines.new('NURBS')
    spline.points.add(len(points) - 1)
    for i, pt in enumerate(points):
        spline.points[i].co = (pt[0], pt[1], pt[2], 1.0)
    spline.use_endpoint_u = True
    obj = bpy.data.objects.new(name, curve_data)
    obj.data.materials.append(mat)
    link_obj(obj, col)

    # Convert curve to mesh so it can be cleanly weighted to the Root bone for glTF skinning
    bpy.ops.object.select_all(action='DESELECT')
    obj.select_set(True)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.convert(target='MESH')
    return bpy.context.active_object


def build_wires_and_scene():
    col = bpy.data.collections.new("Part4_Wires_And_Studio")
    root_col.children.link(col)

    # Blue I2C jumper wire
    register_drone_part(
        create_wire_mesh("Blue_Jumper_Wire", [(-0.011, -0.008, 0.017), (-0.015, 0.006, 0.022), (-0.009, 0.015, 0.018), (-0.002, 0.008, 0.017)], 0.00038, mat_wire_blue, col)
    )

    # Motor leads tucked under arms
    for idx, spec in enumerate(ARM_SPECS):
        ang = spec["angle"]
        p1 = (math.cos(ang) * 0.020, math.sin(ang) * 0.020, 0.0120)
        p2 = (math.cos(ang) * 0.050, math.sin(ang) * 0.050, 0.0115)
        p3 = (math.cos(ang) * 0.078, math.sin(ang) * 0.078, 0.0120)
        register_drone_part(create_wire_mesh(f"Motor_Lead_{idx+1}", [p1, p2, p3], 0.00035, mat_wire_black, col))

    # Red & Black battery pigtail + white 2-pin JST plug
    register_drone_part(create_wire_mesh("Battery_Wire_Red", [(-0.018, 0.014, 0.012), (-0.042, 0.046, 0.004), (-0.052, 0.086, 0.0032)], 0.00065, mat_wire_red, col))
    register_drone_part(create_wire_mesh("Battery_Wire_Black", [(-0.016, 0.016, 0.012), (-0.039, 0.048, 0.004), (-0.049, 0.087, 0.0032)], 0.00065, mat_wire_black, col))
    register_drone_part(create_box("JST_Connector", (0.0052, 0.0072, 0.0040), (-0.0505, 0.089, 0.0038), (0, 0, math.radians(15)), mat_white_plastic, col, bevel=0.0003))

    # Studio scene objects (kept separate from exported quadcopter.glb)
    studio_objects.append(
        create_box("Workbench_Table", (0.90, 0.90, 0.002), (0.0, 0.0, -0.001), mat=make_pbr("Table_OffWhite", (0.72, 0.71, 0.68), roughness=0.42), col=col)
    )
    studio_objects.append(
        create_box("Desk_Mat", (0.24, 0.18, 0.0016), (-0.01, 0.025, 0.0008), (0, 0, math.radians(10)), mat=mat_deskmat, col=col, bevel=0.0003)
    )

    world = bpy.data.worlds.new("Workbench_World")
    scene.world = world
    world.use_nodes = True
    bg = next(n for n in world.node_tree.nodes if n.type == "BACKGROUND")
    bg.inputs["Color"].default_value = (0.02, 0.022, 0.026, 1.0)
    bg.inputs["Strength"].default_value = 0.35

    key_data = bpy.data.lights.new(name="Flash_Key_Data", type='AREA')
    key_data.energy = 2.6
    key_data.size = 0.07
    key_obj = bpy.data.objects.new(name="Flash_Key_Light", object_data=key_data)
    key_obj.location = (0.06, -0.10, 0.22)
    key_obj.rotation_euler = (Vector((0, 0, 0.015)) - key_obj.location).to_track_quat('-Z', 'Y').to_euler()
    link_obj(key_obj, col)
    studio_objects.append(key_obj)

    rim_data = bpy.data.lights.new(name="Rim_Light_Data", type='AREA')
    rim_data.energy = 0.8
    rim_data.size = 0.15
    rim_data.color = (0.75, 0.85, 1.0)
    rim_obj = bpy.data.objects.new(name="Rim_Light", object_data=rim_data)
    rim_obj.location = (-0.12, 0.12, 0.16)
    rim_obj.rotation_euler = (Vector((0, 0, 0.015)) - rim_obj.location).to_track_quat('-Z', 'Y').to_euler()
    link_obj(rim_obj, col)
    studio_objects.append(rim_obj)

    cam_data = bpy.data.cameras.new(name="Quad_Camera_Data")
    cam_data.lens = 42.0
    cam_obj = bpy.data.objects.new(name="Quad_Camera", object_data=cam_data)
    cam_obj.location = (0.03, -0.135, 0.195)
    cam_obj.rotation_euler = (Vector((0, 0, 0.015)) - cam_obj.location).to_track_quat('-Z', 'Y').to_euler()
    scene.camera = cam_obj
    link_obj(cam_obj, col)
    studio_objects.append(cam_obj)


# =========================================================
# Rigging, Rotor Animation & GLB Export
# =========================================================
def assign_all_verts_to_group(obj, group_name):
    vg = obj.vertex_groups.new(name=group_name)
    verts = [v.index for v in obj.data.vertices]
    if verts:
        vg.add(verts, 1.0, 'REPLACE')


def rig_and_export_glb():
    all_drone_objs = list(drone_body_objects)
    for rlist in rotor_objects.values():
        all_drone_objs.extend(rlist)

    # Shift drone so lowest point sits exactly at Z = 0.0
    min_z = float("inf")
    for obj in all_drone_objs:
        for corner in obj.bound_box:
            wc = obj.matrix_world @ Vector(corner)
            min_z = min(min_z, wc.z)
    z_shift = -min_z if min_z != float("inf") else 0.0
    for obj in all_drone_objs:
        obj.location.z += z_shift

    # Apply transforms on all drone meshes and assign vertex groups
    for obj in drone_body_objects:
        bpy.ops.object.select_all(action='DESELECT')
        obj.select_set(True)
        bpy.context.view_layer.objects.active = obj
        bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
        assign_all_verts_to_group(obj, "Root")

    for rotor_id, rlist in rotor_objects.items():
        for obj in rlist:
            bpy.ops.object.select_all(action='DESELECT')
            obj.select_set(True)
            bpy.context.view_layer.objects.active = obj
            bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
            assign_all_verts_to_group(obj, f"Rotor_{rotor_id}")

    # Join all drone meshes into one multi-material rigged mesh so every glTF primitive shares all 5 skin joints
    bpy.ops.object.select_all(action='DESELECT')
    for obj in all_drone_objs:
        obj.select_set(True)
    bpy.context.view_layer.objects.active = all_drone_objs[0]
    bpy.ops.object.join()
    drone_mesh_obj = bpy.context.active_object
    drone_mesh_obj.name = "Quadcopter_Mesh"

    # Build 5-bone Armature (Root + Rotor_1..4)
    arm_data = bpy.data.armatures.new("Quadcopter_Armature_Data")
    arm_obj = bpy.data.objects.new("Quadcopter_Armature", arm_data)
    link_obj(arm_obj, root_col)

    bpy.ops.object.select_all(action='DESELECT')
    arm_obj.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.object.mode_set(mode='EDIT')

    eb_root = arm_data.edit_bones.new("Root")
    eb_root.head = (0.0, 0.0, 0.0)
    eb_root.tail = (0.0, 0.0, 0.015)

    for idx, (mx, my, prop_z) in enumerate(get_motor_positions()):
        rz = prop_z + z_shift
        eb = arm_data.edit_bones.new(f"Rotor_{idx+1}")
        eb.head = (mx, my, rz)
        eb.tail = (mx, my, rz + 0.012)
        eb.parent = eb_root

    bpy.ops.object.mode_set(mode='OBJECT')

    # Parent mesh to Armature and bind via Armature modifier
    drone_mesh_obj.parent = arm_obj
    mod = drone_mesh_obj.modifiers.new(name="Armature", type='ARMATURE')
    mod.object = arm_obj

    # Animate all 4 rotors with full 360-degree continuous linear quaternion spin (1 rev per 24 frames = 1 sec)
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

    steps = [
        (1, 0.0),
        (5, 60.0),
        (9, 120.0),
        (13, 180.0),
        (17, 240.0),
        (21, 300.0),
        (25, 360.0),
    ]

    for idx in range(1, 5):
        pb = arm_obj.pose.bones[f"Rotor_{idx}"]
        pb.rotation_mode = 'QUATERNION'
        # Alternating CW / CCW spin per quadcopter motor pair
        sign = -1.0 if idx % 2 == 1 else 1.0
        prev_q = None
        for frame, deg in steps:
            q = Quaternion((0.0, 1.0, 0.0), math.radians(sign * deg))
            if prev_q is not None and q.dot(prev_q) < 0.0:
                q = -q
            prev_q = q
            pb.rotation_quaternion = q
            pb.keyframe_insert(data_path="rotation_quaternion", frame=frame)

    bpy.ops.object.mode_set(mode='OBJECT')

    # Force LINEAR interpolation across all rotor keyframes (Blender 5.3 channelbag API)
    if hasattr(action, "layers"):
        for layer in action.layers:
            for strip in layer.strips:
                for cb in strip.channelbags:
                    for fc in cb.fcurves:
                        for kp in fc.keyframe_points:
                            kp.interpolation = 'LINEAR'

    # Save full Blender V2 scene (for inspection in Blender)
    bpy.ops.wm.save_as_mainfile(filepath=OUTPUT_BLEND)

    # Export ONLY the rigged quadcopter (Armature + Mesh) to quadcopter.glb
    bpy.ops.object.select_all(action='DESELECT')
    arm_obj.select_set(True)
    drone_mesh_obj.select_set(True)
    bpy.context.view_layer.objects.active = arm_obj

    bpy.ops.export_scene.gltf(
        filepath=OUTPUT_GLB,
        export_format="GLB",
        use_selection=True,
        export_yup=True,
        export_animations=True,
        export_skins=True,
        export_apply=False,
    )

    # World AABB report
    mins = Vector((float("inf"), float("inf"), float("inf")))
    maxs = Vector((float("-inf"), float("-inf"), float("-inf")))
    for corner in drone_mesh_obj.bound_box:
        wc = drone_mesh_obj.matrix_world @ Vector(corner)
        mins.x = min(mins.x, wc.x)
        mins.y = min(mins.y, wc.y)
        mins.z = min(mins.z, wc.z)
        maxs.x = max(maxs.x, wc.x)
        maxs.y = max(maxs.y, wc.y)
        maxs.z = max(maxs.z, wc.z)
    dims = maxs - mins

    print(f"EXPORTED: {OUTPUT_GLB} ({os.path.getsize(OUTPUT_GLB)} bytes)")
    print(f"BLEND_SAVED: {OUTPUT_BLEND} ({os.path.getsize(OUTPUT_BLEND)} bytes)")
    print(f"MATERIALS: {len(drone_mesh_obj.data.materials)} | BONES: {len(arm_data.bones)}")
    print(f"BBOX_MIN: ({mins.x:.4f}, {mins.y:.4f}, {mins.z:.4f})")
    print(f"BBOX_MAX: ({maxs.x:.4f}, {maxs.y:.4f}, {maxs.z:.4f})")
    print(f"DIMENSIONS_M: ({dims.x:.4f}, {dims.y:.4f}, {dims.z:.4f})")


# =========================================================
# Execute
# =========================================================
if BUILD_FRAME:
    build_frame()
if BUILD_MOTORS_AND_PROPS:
    build_motors_and_props()
if BUILD_ELECTRONICS:
    build_electronics()
if BUILD_WIRES_AND_SCENE:
    build_wires_and_scene()

rig_and_export_glb()
print("DIY Quadcopter V2 Overhaul built, rigged, and exported successfully!")
