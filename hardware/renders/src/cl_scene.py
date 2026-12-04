# CAN logger render scene (Blender 4.0, Cycles).
# blender -b -P cl_scene.py -- OUT.png SAMPLES W H VIEW     VIEW = hero | rear | open
import bpy, json, math, sys, os
from mathutils import Vector, Matrix
from bpy_extras.object_utils import world_to_camera_view

argv = sys.argv[sys.argv.index("--") + 1:]
OUT = argv[0]; SAMPLES = int(argv[1]); RES = (int(argv[2]), int(argv[3])); VIEW = argv[4]
R = os.path.join(os.path.dirname(os.path.abspath(__file__)), "stl_true" if VIEW == "rear" else "stl_false") + "/"   # rear view shows the LTE option
FLOOR = -0.003

bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene

# ---------------- materials ----------------
def mat(name, base, rough=0.5, metal=0.0, emit=None, strength=0.0, coat=0.0, trans=0.0, brushed=False, aniso=0.0, layer=False):
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree; p = nt.nodes["Principled BSDF"]
    p.inputs["Base Color"].default_value = (*base, 1)
    p.inputs["Roughness"].default_value = rough
    p.inputs["Metallic"].default_value = metal
    if coat: p.inputs["Coat Weight"].default_value = coat
    if trans: p.inputs["Transmission Weight"].default_value = trans
    if emit:
        p.inputs["Emission Color"].default_value = (*emit, 1)
        p.inputs["Emission Strength"].default_value = strength
    if brushed:   # anodised extrusion: fine streaks along Y (extrusion direction), object space in mm
        tc = nt.nodes.new("ShaderNodeTexCoord")
        mp = nt.nodes.new("ShaderNodeMapping"); mp.inputs["Scale"].default_value = (6.0, 0.05, 6.0)
        nz = nt.nodes.new("ShaderNodeTexNoise"); nz.inputs["Scale"].default_value = 1.0; nz.inputs["Detail"].default_value = 8.0
        nt.links.new(tc.outputs["Object"], mp.inputs["Vector"]); nt.links.new(mp.outputs["Vector"], nz.inputs["Vector"])
        mr = nt.nodes.new("ShaderNodeMapRange"); mr.inputs["To Min"].default_value = rough - 0.07; mr.inputs["To Max"].default_value = rough + 0.07
        nt.links.new(nz.outputs["Fac"], mr.inputs["Value"]); nt.links.new(mr.outputs["Result"], p.inputs["Roughness"])
        bm = nt.nodes.new("ShaderNodeBump"); bm.inputs["Strength"].default_value = 0.05; bm.inputs["Distance"].default_value = 0.00002
        nt.links.new(nz.outputs["Fac"], bm.inputs["Height"]); nt.links.new(bm.outputs["Normal"], p.inputs["Normal"])
    if layer:   # FDM layer lines, 0.2 mm period along object Z
        tc = nt.nodes.new("ShaderNodeTexCoord")
        wv = nt.nodes.new("ShaderNodeTexWave"); wv.wave_type = "BANDS"; wv.bands_direction = "Z"
        wv.inputs["Scale"].default_value = 1.0; wv.inputs["Distortion"].default_value = 0.0; wv.inputs["Detail"].default_value = 0.0
        mp = nt.nodes.new("ShaderNodeMapping"); mp.inputs["Scale"].default_value = (5.0, 5.0, 5.0)
        nt.links.new(tc.outputs["Object"], mp.inputs["Vector"]); nt.links.new(mp.outputs["Vector"], wv.inputs["Vector"])
        bm = nt.nodes.new("ShaderNodeBump"); bm.inputs["Strength"].default_value = 0.08; bm.inputs["Distance"].default_value = 0.00004
        nt.links.new(wv.outputs["Fac"], bm.inputs["Height"]); nt.links.new(bm.outputs["Normal"], p.inputs["Normal"])
        nz = nt.nodes.new("ShaderNodeTexNoise"); nz.inputs["Scale"].default_value = 40.0
        nt.links.new(tc.outputs["Object"], nz.inputs["Vector"])
        mr = nt.nodes.new("ShaderNodeMapRange"); mr.inputs["To Min"].default_value = rough - 0.06; mr.inputs["To Max"].default_value = rough + 0.06
        nt.links.new(nz.outputs["Fac"], mr.inputs["Value"]); nt.links.new(mr.outputs["Result"], p.inputs["Roughness"])
    return m

M = {
    "alu":     mat("grey_pla", (0.11, 0.12, 0.13), 0.55, layer=True),   # grey plastic look; the prototype case is aluminium
    "print":   mat("panel_print", (0.025, 0.027, 0.03), 0.45),
    "chrome":  mat("nickel", (0.80, 0.80, 0.80), 0.16, 1.0),
    "gold":    mat("gold", (1.0, 0.76, 0.33), 0.22, 1.0),
    "steel":   mat("steel", (0.62, 0.62, 0.63), 0.3, 1.0),
    "brass":   mat("brass", (0.86, 0.66, 0.32), 0.3, 1.0),
    "ptfe":    mat("ptfe", (0.88, 0.88, 0.86), 0.45),
    "rubber":  mat("rubber", (0.018, 0.018, 0.02), 0.62),
    "bplast":  mat("black_pa", (0.025, 0.025, 0.028), 0.38),
    "ledr":    mat("led_red", (1.0, 0.1, 0.05), 0.1, emit=(1.0, 0.06, 0.02), strength=7.0),
    "ring":    mat("ring_led", (0.3, 0.7, 1.0), 0.1, emit=(0.1, 0.4, 1.0), strength=3.0),
    "pcbg":    mat("pcb_green", (0.03, 0.20, 0.08), 0.35, coat=0.5),
    "pcbb":    mat("pcb_navy", (0.02, 0.04, 0.12), 0.35, coat=0.5),
    "pcbbl":   mat("pcb_blue", (0.02, 0.12, 0.45), 0.32, coat=0.5),
    "pcbk":    mat("pcb_black", (0.015, 0.017, 0.02), 0.35, coat=0.5),
    "ic":      mat("ic_body", (0.02, 0.02, 0.022), 0.45),
    "shield":  mat("tin_shield", (0.75, 0.76, 0.77), 0.25, 1.0),
    "header":  mat("header", (0.02, 0.02, 0.022), 0.4),
    "pins":    mat("pins", (0.95, 0.78, 0.4), 0.25, 1.0),
    "term_b":  mat("terminal_blue", (0.02, 0.22, 0.75), 0.4),
    "term_g":  mat("terminal_green", (0.05, 0.35, 0.12), 0.4),
    "term_y":  mat("yellow", (0.9, 0.62, 0.02), 0.4),
    "term_o":  mat("lever_orange", (0.95, 0.35, 0.03), 0.4),
    "xtal":    mat("crystal", (0.8, 0.8, 0.8), 0.2, 1.0),
    "cap":     mat("ceramic", (0.55, 0.42, 0.25), 0.5),
    "holder":  mat("holder", (0.02, 0.02, 0.022), 0.5),
    "cell":    mat("cell_wrap", (0.06, 0.28, 0.55), 0.25, coat=0.6),
    "spring":  mat("spring", (0.7, 0.7, 0.7), 0.25, 1.0),
    "heatsink": mat("heatsink", (0.02, 0.02, 0.025), 0.45, 0.4),
    "floor":   mat("floor", (0.42, 0.43, 0.45), 0.5),
}
WIRE = {k: mat("w_" + k, c, 0.42) for k, c in {
    "orange": (0.85, 0.30, 0.02), "yellow": (0.9, 0.65, 0.03), "white": (0.8, 0.8, 0.78), "black": (0.02, 0.02, 0.02),
    "red": (0.6, 0.02, 0.01), "green": (0.03, 0.35, 0.08), "blue": (0.02, 0.12, 0.6), "brown": (0.22, 0.09, 0.03),
    "grey": (0.3, 0.3, 0.3), "coax": (0.03, 0.03, 0.03), "shrink": (0.65, 0.03, 0.02)}.items()}

def imp(path, m, parent=None, loc=None, rot=None):
    bpy.ops.wm.stl_import(filepath=path) if hasattr(bpy.ops.wm, "stl_import") else bpy.ops.import_mesh.stl(filepath=path)
    o = bpy.context.selected_objects[0]
    o.scale = (0.001, 0.001, 0.001)
    o.data.materials.clear(); o.data.materials.append(m)
    for poly in o.data.polygons: poly.use_smooth = True
    o.data.use_auto_smooth = True; o.data.auto_smooth_angle = math.radians(35)
    if loc is not None: o.location = loc
    if rot is not None: o.rotation_euler = rot
    if parent: o.parent = parent
    return o

# ---------------- assembly ----------------
for k in M:
    if os.path.exists(R + f"X_{k}.stl"): imp(R + f"X_{k}.stl", M[k])
if VIEW != "open": imp(R + "X_cover.stl", M["alu"])

def mm(*v): return Vector(v) * 0.001

# ---------------- curves: wires, twisted pairs, cables ----------------
def catmull(ctrl, step=1.5):
    P = [Vector(c) for c in ctrl]; P = [P[0] * 2 - P[1]] + P + [P[-1] * 2 - P[-2]]
    out = []
    for i in range(1, len(P) - 2):
        p0, p1, p2, p3 = P[i - 1], P[i], P[i + 1], P[i + 2]
        n = max(4, int((p2 - p1).length / step))
        for j in range(n):
            t = j / n
            out.append(0.5 * ((2 * p1) + (-p0 + p2) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t + (-p0 + 3 * p1 - 3 * p2 + p3) * t ** 3))
    out.append(P[-2]); return out

def curve(pts_mm, d_mm, m, name="wire"):
    cu = bpy.data.curves.new(name, "CURVE"); cu.dimensions = "3D"
    cu.bevel_depth = d_mm / 2 * 0.001; cu.bevel_resolution = 4; cu.use_fill_caps = True
    sp = cu.splines.new("POLY"); sp.points.add(len(pts_mm) - 1)
    for i, p in enumerate(pts_mm): sp.points[i].co = (p[0] * 0.001, p[1] * 0.001, p[2] * 0.001, 1)
    o = bpy.data.objects.new(name, cu); sc.collection.objects.link(o); o.data.materials.append(m)
    return o

def frames(pts):
    T = [(pts[min(i + 1, len(pts) - 1)] - pts[max(i - 1, 0)]).normalized() for i in range(len(pts))]
    a = Vector((0, 0, 1)) if abs(T[0].z) < 0.9 else Vector((1, 0, 0))
    N = [T[0].cross(a).normalized()]
    for i in range(1, len(pts)):
        n = N[-1] - T[i] * N[-1].dot(T[i]); N.append(n.normalized())
    return T, N

def twisted(ctrl, colors, d=1.25, pitch=14.0, phase=0.0):
    pts = catmull(ctrl, 0.8); T, N = frames(pts)
    r = d * (0.5 if len(colors) == 2 else 0.72)
    s = 0.0; acc = []
    for i in range(len(pts)):
        if i: s += (pts[i] - pts[i - 1]).length
        acc.append(s)
    for k, c in enumerate(colors):
        out = []
        for i, p in enumerate(pts):
            a = phase + 2 * math.pi * (acc[i] / pitch + k / len(colors))
            B = T[i].cross(N[i])
            out.append(p + (N[i] * math.cos(a) + B * math.sin(a)) * r)
        curve(out, d, WIRE[c], "strand")
    return pts, T

def sleeve(pts, at, length, od, m):
    s = 0.0; seg = []
    for i in range(1, len(pts)):
        s += (pts[i] - pts[i - 1]).length
        if at <= s <= at + length: seg.append(pts[i])
    if len(seg) > 1: curve(seg, od, m, "shrink")

PLUGS = {}
def end_plug(prefix, end, tang, back):
    # plug origin = mating face; its local +Z points back towards the cable
    tang = Vector((tang.x, tang.y, 0)).normalized()
    z = -tang; o = end + tang * back
    PLUGS[prefix] = o
    x = z.cross(Vector((0, 0, 1))).normalized(); y = z.cross(x)
    mw = Matrix((x, y, z)).transposed().to_4x4()
    for m in ("chrome", "bplast", "gold", "rubber", "print"):
        p = R + f"E_{prefix}_{m}.stl"
        if os.path.exists(p):
            ob = imp(p, M[m]); ob.matrix_world = Matrix.Translation(o * 0.001) @ mw @ Matrix.Scale(0.001, 4)

# bus harnesses: 4 conductors (CAN-H, CAN-L, GND, shield/V) twisted, as on the real unit
if VIEW in ("hero", "rear", "ends"):
    # bus 1 -> SAE J1939 9-pin (Deutsch HD16 style), bus 2 -> SAE J1962 (OBD-II)
    fz1 = -3.0 + 16.9; fz2 = -3.0 + 11.3
    p1, t1 = twisted([(18, -50.0, 20), (16, -66, 15), (6, -92, 5), (-8, -114, 0.0), (-22, -132, 0.3), (-31, -146, 5), (-36, -156, fz1)],
                     ["orange", "yellow", "white", "black"], 1.25, 13.0)
    sleeve(p1, 95, 9, 5.6, WIRE["shrink"])
    end_plug("j1939", p1[-1], p1[-1] - p1[-6], 64.0)
    p2, t2 = twisted([(40, -50.0, 20), (43, -66, 15), (52, -90, 5), (72, -110, 0.0), (94, -124, 0.4), (108, -132, 4), (118, -138, fz2)],
                     ["orange", "yellow", "white", "black"], 1.25, 13.0, 1.1)
    sleeve(p2, 60, 9, 5.6, WIRE["shrink"])
    end_plug("j1962", p2[-1], p2[-1] - p2[-6], 48.0)
    print("PLUGS", {k: [round(x, 1) for x in v] for k, v in PLUGS.items()})
    # power cable from the GX12 plug
    curve(catmull([(47, 191, 26), (47, 205, 22), (52, 230, 0.5), (75, 270, -0.5), (120, 320, -0.5), (200, 380, -0.5)], 2), 5.0, M["rubber"], "pwr")

# wiring inside (visible in the open view)
if VIEW == "open":
    # SPI jumpers MCP2515 -> GPIO (dupont wires leave the housings upwards)
    cols = ["brown", "red", "orange", "yellow", "green", "blue", "grey"]
    for X, bend in ((22, 0.0), (55, 6.0)):
        for i in range(7):
            x = X - (14 - 3 * 2.54 + i * 2.54); y = 24 + 40.7
            curve(catmull([(x, y, 30.0), (x, y + 1, 34 + i * 0.6), (x - 8 - bend, y + 4, 38 + i * 0.5 + bend * 0.3),
                           (-22 - i * 0.6, 50 + i * 0.4, 34), (-30 - i * 0.4, 58 - i * 1.2, 26)], 1.2), 1.1, WIRE[cols[i]], "spi")
    # CAN twisted pairs: MCP terminal -> receptacle, HAT terminal -> receptacle (two nodes per bus)
    for X, sx in ((22, 18), (55, 40)):
        tx = X - 14
        twisted([(tx, 27.5, 13.5), (tx, 24, 15), ((tx + sx) / 2, 22, 18), (sx, 19.5, 20)], ["orange", "yellow"], 0.9, 8)
    twisted([(-27.5, 70.5, 25.5), (-20, 76, 32), (-2, 60, 36), (12, 30, 30), (18, 20, 22)], ["orange", "yellow"], 0.9, 8)
    twisted([(-16.5, 70.5, 25.5), (-6, 74, 34), (20, 60, 38), (36, 30, 30), (40, 20, 22)], ["white", "black"], 0.9, 8, 0.6)
    # power: GX12 -> lever connector -> BMS ; BMS -> button -> DC/DC ; DC/DC -> Pi 5 V
    curve(catmull([(45, 144, 26), (42, 136, 28), (30, 110, 30), (20, 82, 33), (12, 78, 30)], 1.5), 1.6, WIRE["red"])
    curve(catmull([(49, 144, 26), (46, 135, 28), (34, 108, 31), (24, 84, 34), (16, 78, 30)], 1.5), 1.6, WIRE["black"])
    curve(catmull([(22, 89, 31), (32, 100, 38), (42, 118, 48), (46, 127, 50)], 1.5), 1.6, WIRE["red"])
    curve(catmull([(48, 127, 48), (40, 132, 44), (20, 138, 40), (-6, 142, 36), (-26, 141, 34)], 1.5), 1.6, WIRE["red"])
    curve(catmull([(24, 95, 31), (20, 120, 37), (0, 136, 39), (-26, 136, 34)], 1.5), 1.6, WIRE["black"])
    curve(catmull([(12, 143, 34), (16, 126, 42), (6, 100, 44), (-14, 75, 38), (-30, 68, 30)], 1.5), 1.4, WIRE["red"])
    curve(catmull([(12, 138, 34), (14, 122, 41), (2, 98, 43), (-17, 74, 37), (-33, 67, 30)], 1.5), 1.4, WIRE["black"])
    # battery leads to the BMS
    curve(catmull([(-30, 153, 14), (-34, 150, 26), (-31, 120, 30), (-31, 100, 30)], 1.5), 2.0, WIRE["red"])
    curve(catmull([(30, 74, 14), (30, 76, 26), (24, 82, 30)], 1.5), 2.0, WIRE["black"])


# ---------------- glows for lit LEDs ----------------
def glow(loc, col, power):
    l = bpy.data.lights.new("glow", "POINT"); l.color = col; l.energy = power; l.shadow_soft_size = 0.002
    o = bpy.data.objects.new("glow", l); sc.collection.objects.link(o); o.location = loc
glow(mm(-38, -6, 52), (1.0, 0.1, 0.05), 0.05)
glow(mm(47, 163, 50), (0.25, 0.55, 1.0), 0.04)

# ---------------- floor, world, lights (studio) ----------------
bpy.ops.mesh.primitive_plane_add(size=12, location=(0.0, 0.0, FLOOR))
fl = bpy.context.object; fl.data.materials.append(M["floor"])
w = bpy.data.worlds.new("w"); sc.world = w; w.use_nodes = True
w.node_tree.nodes["Background"].inputs["Color"].default_value = (0.80, 0.82, 0.85, 1)
w.node_tree.nodes["Background"].inputs["Strength"].default_value = 0.08

def area(loc, target, size, power, col=(1, 1, 1)):
    l = bpy.data.lights.new("a", "AREA"); l.size = size; l.energy = power; l.color = col
    o = bpy.data.objects.new("a", l); sc.collection.objects.link(o); o.location = loc
    o.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat("-Z", "Y").to_euler()

cam = bpy.data.cameras.new("cam"); cam.sensor_width = 36
co = bpy.data.objects.new("cam", cam); sc.collection.objects.link(co); sc.camera = co
C = Vector((0.0, 0.08, 0.035))
if VIEW == "hero":
    cam.lens = 46; target = Vector((0.025, -0.05, 0.03)); co.location = Vector((-0.30, -0.64, 0.46))
elif VIEW == "rear":
    cam.lens = 52; target = Vector((0.0, 0.11, 0.055)); co.location = Vector((0.40, 0.68, 0.40))
elif VIEW == "ends":
    cam.lens = 48; target = Vector((0.03, -0.17, 0.012)); co.location = Vector((0.0, -0.50, 0.17))
else:
    cam.lens = 52; target = Vector((-0.008, 0.08, 0.02)); co.location = Vector((0.27, -0.03, 0.56))
cl = co.location
# key from the camera's upper left, fill from the right, rim from behind
side = Vector((-(target - cl).y, (target - cl).x, 0)).normalized()
area(tuple(target + (cl - target) * 0.9 + side * 0.35 + Vector((0, 0, 0.35))), target, 0.6, 5.5, (1.0, 0.97, 0.93))
area(tuple(target + (cl - target) * 0.8 - side * 0.45 + Vector((0, 0, 0.05))), target, 0.5, 1.8, (0.9, 0.95, 1.0))
area(tuple(target - (cl - target).normalized() * 0.9 + Vector((0, 0, 0.9))), target, 0.8, 14)
if VIEW == "open":   # extra soft top light into the case
    area((0.0, 0.08, 0.40), (0.0, 0.08, 0.0), 0.35, 5)

d = target - co.location
co.rotation_euler = d.to_track_quat("-Z", "Y").to_euler()
cam.dof.use_dof = True; cam.dof.focus_distance = d.length; cam.dof.aperture_fstop = 11 if VIEW != "open" else 16

# ---------------- render settings ----------------
sc.render.engine = "CYCLES"; sc.cycles.device = "CPU"; sc.cycles.samples = SAMPLES
sc.cycles.use_denoising = False
try: sc.cycles.denoiser = "OPENIMAGEDENOISE"
except Exception: pass
sc.render.resolution_x, sc.render.resolution_y = RES; sc.render.resolution_percentage = 100
sc.view_settings.view_transform = "AgX" if "AgX" in [v.identifier for v in type(sc.view_settings).bl_rna.properties["view_transform"].enum_items] else "Filmic"
sc.view_settings.look = "None"
sc.use_nodes = True; nt = sc.node_tree
rl = nt.nodes["Render Layers"]; comp = nt.nodes["Composite"]
g = nt.nodes.new("CompositorNodeGlare"); g.glare_type = "FOG_GLOW"; g.threshold = 2.0; g.size = 6; g.mix = -0.6
nt.links.new(rl.outputs["Image"], g.inputs["Image"]); nt.links.new(g.outputs["Image"], comp.inputs["Image"])
sc.render.filepath = OUT
bpy.ops.render.render(write_still=True)

# ---------------- anchors -> pixels ----------------
A = {
 "hero": {"led": (-38, -4, 52), "can1": (18, -14, 20), "can2": (40, -14, 20), "h1": (-30, -143, 2), "h2": (90, -122, 2),
          "case": (-61, 80, 40), "print": (29, 0, 57)},
 "rear": {"lte": (-30, 190, 120), "btn": (47, 161, 50), "pwr": (47, 175, 26), "sma": (-30, 163, 50)},
 "ends": {"j39": (-62, -190, 30), "j62": (138, -148, 19)},
 "open": {"pi": (-30, 30, 22), "hat": (-14, 55, 24), "mcp": (8, 45, 12), "mcp2": (41, 45, 12), "lte": (-57, 112, 44), "dcdc": (0, 140, 38),
          "bms": (-14, 100, 30), "bat": (29, 112, 23), "btn": (47, 140, 50), "gx": (45, 150, 26), "lever": (13, 78, 32), "rail": (-57, 30, 14)},
}[VIEW]
anch = {}
bpy.context.view_layer.update()
for k, v in A.items():
    p = world_to_camera_view(sc, co, Vector(v) * 0.001)
    anch[k] = [round(p.x * RES[0]), round((1 - p.y) * RES[1])]
json.dump(anch, open(OUT.rsplit(".", 1)[0] + "_anchors.json", "w"), indent=1)
print("ANCHORS", anch)
