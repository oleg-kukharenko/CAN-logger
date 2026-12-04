// CAN logger: black anodised aluminium extruded case 122 x 160 x 72 mm with
// two machined end panels, and the full assembly for renders.
//
//   openscad -D 'mat="alu"' -D 'show="closed"' -o alu.stl cl_logger.scad   (one material of the assembly)
//   openscad -D 'part="front"' -o front_panel.stl cl_logger.scad             (one machined part)
//
// World axes: X across (left/right seen from the front), Y front -> rear, Z up.
// Front panel outer face at y = 0, rear panel outer face at y = 160, case bottom at z = 0.
include <fp_common.scad>
include <fp_parts.scad>
include <cl_parts.scad>

mat  = "";          // material to export from the assembly ("" = none)
part = "";          // or a single machined part: base | cover | front | rear
show = "closed";    // closed | open (top cover removed)
lte  = false;       // option: LTE Cat-1 module (A7670E) + LTE antenna; false = port closed with a dust cap
$fn = 48;

W = 122; H = 72; L = 160;     // outer size
T = 3;                        // wall / panel thickness
PR = 6;                       // profile corner radius (rounded)
PF = 2.4;                     // fillet on the outer edge of the end panels
SEAM = 68;                    // top cover joint height
SCR = [[-53, 8], [53, 8], [-53, 62], [53, 62]];   // panel screw channels (x, z)

// panel feature positions (x, z) seen in world X
LED   = [-38, 52];
CAN1  = [18, 20];  CAN2 = [40, 20];
SMA_LTE = [-30, 50];   // LTE option port (dust cap without the option)
BTN = [47, 50];  PWR = [47, 26];

// ---------- extrusion profile ------------------------------------------
module outline2d() translate([-W/2, 0]) offset(r=PR) offset(delta=-PR) square([W, H]);
module inner2d()  translate([-W/2 + T, T]) square([W - 2*T, H - 2*T + 0.5]);
module channels2d(hole=true) for (s = SCR) translate(s) difference() {
    union() {
        circle(d=6.4, $fn=40);
        // web to the nearest corner
        hull() { circle(d=3.2, $fn=20); translate([sign(s[0]) * 4.6, (s[1] < H/2 ? -1 : 1) * 4.6]) square(3.2, center=true); }
    }
    if (hole) circle(d=2.5, $fn=24);
    if (hole) rotate(atan2(H/2 - s[1], -s[0])) translate([2.2, -0.5]) square([3, 1]);   // C-slot towards the inside
}
module rails2d() for (sx = [-1, 1], z = [12, 16.5]) translate([sx * (W/2 - T) - (sx > 0 ? 1.8 : 0), z - 0.6]) square([1.8, 1.2]);
module base2d() difference() {
    union() {
        difference() { intersection() { outline2d(); translate([-W, -1]) square([2*W, SEAM + 1]); } inner2d(); }
        channels2d(false); rails2d();
    }
    for (s = SCR) translate(s) circle(d=2.5, $fn=24);
    // shallow decorative grooves on the sides, like the real extrusion
    for (sx = [-1, 1], z = [SEAM - 0.15]) translate([sx * W/2, z]) rotate(45) square(0.6, center=true);
}
module cover2d() difference() {
    intersection() { outline2d(); translate([-W, SEAM + 0.3]) square([2*W, H]); }
    translate([-W/2 + T + 0.2, 0]) square([W - 2*T - 0.4, H - 2.5]);
}
module extrude_y(len) translate([0, T, 0]) rotate([90, 0, 0]) mirror([0, 0, 1]) linear_extrude(len) children();

module case_base() difference() {
    extrude_y(L - 2*T) base2d();
    // fillet-like chamfer on the long bottom edges is part of the outline radius; nothing else
}
module case_cover() extrude_y(L - 2*T) cover2d();

// ---------- end panels ---------------------------------------------------
module panel_blank() {
    // 3 mm plate, outer edge filleted with radius PF; panel local: X world, Y = Z world, z = 0 outer face
    hull() {
        translate([0, 0, PF]) linear_extrude(T - PF) outline2d();
        for (a = [0 : 15 : 75]) translate([0, 0, PF - PF * sin(90 - a)])
            linear_extrude(0.01) offset(delta=-(PF - PF * cos(90 - a))) outline2d();
    }
}
module cs_hole() { translate([0, 0, -1]) cylinder(d=3.4, h=T + 2, $fn=24); translate([0, 0, -0.01]) cylinder(d1=6.0, d2=3.0, h=1.5, $fn=40); }
module front_panel_local() difference() {
    panel_blank();
    for (s = SCR) translate(s) cs_hole();
    translate(LED) translate([0, 0, -1]) cylinder(d=6.6, h=T + 2, $fn=40);
    for (c = [CAN1, CAN2]) translate(c) translate([0, 0, -1]) cylinder(d=15.6, h=T + 2, $fn=60);
}
module rear_panel_local() difference() {
    panel_blank();
    for (s = SCR) translate([-s[0], s[1]]) cs_hole();
    for (c = [SMA_LTE]) translate([-c[0], c[1], -1]) difference() {
        cylinder(d=6.5, h=T + 2, $fn=40); translate([2.9, -5, -1]) cube([4, 10, T + 4]);       // D-hole, anti-rotation flat
    }
    translate([-BTN[0], BTN[1], -1]) cylinder(d=16.2, h=T + 2, $fn=60);
    translate([-PWR[0], PWR[1], -1]) cylinder(d=12.2, h=T + 2, $fn=48);
}
// place local panel coordinates: z = 0 on the outer face, +z out of the case
module on_front(p) translate([p[0], 0, p[1]]) rotate([90, 0, 0]) children();
module on_rear(p)  translate([p[0], L, p[1]]) rotate([0, 0, 180]) rotate([90, 0, 0]) children();
module front_panel() translate([0, T, 0]) rotate([90, 0, 0]) translate([0, 0, 0]) front_panel_local();
module rear_panel()  translate([0, L - T, 0]) rotate([0, 0, 180]) rotate([90, 0, 0]) rear_panel_local();

// ---------- panel print (white, 0.05 mm) --------------------------------
module ptext(t, sz=3.0, st="SemiBold", ha="center") linear_extrude(0.05) text(t, size=sz, font=str("Inter:style=", st), halign=ha, valign="center");
module front_print() {
    on_front([LED[0], LED[1] - 9.5]) ptext("STATUS", 2.6);
    on_front([CAN1[0], CAN1[1] + 14]) ptext("CAN 1", 3.0);
    on_front([CAN2[0], CAN2[1] + 14]) ptext("CAN 2", 3.0);
    on_front([29, 57]) ptext("DUAL-BUS CAN LOGGER", 3.0, "Bold");
    on_front([29, 51.5]) ptext("2 x CAN 2.0B  ·  J1939  ·  OBD-II", 2.3, "Medium");
    on_front([29, 47.5]) linear_extrude(0.05) square([50, 0.35], center=true);
}
module rear_print() {
    on_rear([SMA_LTE[0], SMA_LTE[1] - 9]) ptext("LTE", 2.8);
    on_rear([BTN[0], BTN[1] + 14]) ptext("POWER", 2.8);
    on_rear([PWR[0], PWR[1] - 13]) ptext("9–36 V DC", 2.8);
}

// ---------- internals ------------------------------------------------------
module standoff(h, m) if (m == "brass") difference() {
    cylinder(d=5.0 / cos(30), h=h, $fn=6);
    translate([0, 0, -1]) cylinder(d=2.5, h=h + 2, $fn=16);
}
module at_board(pos, rot, z) translate([pos[0], pos[1], z]) rotate([0, 0, rot]) children();

module pi_stack(m) {
    z0 = T + 5;                                   // 5 mm standoffs
    hz = z0 + 1.6 + 2.5 + 8.5;                    // HAT bottom
    translate([-10, 6, 0]) rotate([0, 0, 90]) {
        for (h = pz_holes) translate([h[0], h[1], T]) standoff(5, m);
        for (h = pz_holes) translate([h[0], h[1], z0 + 1.6]) standoff(hz - z0 - 1.6, m);
        if (m == "steel") for (h = pz_holes) translate([h[0], h[1], hz + 1.6]) cylinder(d=4.4, h=1.6, $fn=24);
        translate([0, 0, z0]) rpi_zero2w(m);
        translate([0, 0, hz]) can_hat(m);
    }
}
module mcp_at(x, m) translate([x, 24, 0]) rotate([0, 0, 90]) {
    for (h = mcp_holes) translate([h[0], h[1], T]) standoff(6, m);
    if (m == "steel") for (h = mcp_holes) translate([h[0], h[1], T + 6 + 1.6]) cylinder(d=4.4, h=1.6, $fn=24);
    translate([0, 0, T + 6]) mcp2515_module(m);
}
module lte_hat_on_wall(m) translate([-48, 78, 10]) rotate([90, 0, 90]) {
    lte_hat(m);
    for (h = hat_holes) translate([h[0], h[1], -10]) standoff(10, m);       // to the side wall
    if (m == "steel") for (h = hat_holes) translate([h[0], h[1], 1.6]) cylinder(d=4.4, h=1.6, $fn=24);
}
module internals(m) {
    pi_stack(m);
    mcp_at(22, m); mcp_at(55, m);
    translate([-38, 72, T]) battery_holder(m);
    translate([-34, 78, T + 21]) { for (h = [[3, 3], [57, 3], [3, 42], [57, 42]]) translate([h[0], h[1], 0]) standoff(3, m);
                                   translate([0, 0, 3]) bms4s(m); }
    translate([-34, 128, T + 21]) { for (h = dc_holes) translate([h[0], h[1], 0]) standoff(3, m);
                                    translate([0, 0, 3]) dcdc(m); }
    if (lte) lte_hat_on_wall(m);
    translate([4, 74, T]) rotate([0, 0, 0]) translate([0, -2, 21]) lever_conn(m);   // power distribution (on the holder)
    // inner nuts of the SMA jacks
    if (m == "gold") for (c = [SMA_LTE]) translate([c[0], L - T, c[1]]) rotate([-90, 0, 0]) {
        translate([0, 0, 0]) difference() { hex_ch(7.94, 2.4); translate([0, 0, -1]) cylinder(d=6.35, h=5); }
        translate([0, 0, 2.4]) cylinder(d=6.0, h=4.5, $fn=32);
        translate([0, 0, 6.9]) cylinder(d=2.5, h=2.0, $fn=16);
    }
    // GX12 inside: nut + insert + solder cups
    if (m == "chrome") translate([PWR[0], L - T, PWR[1]]) rotate([-90, 0, 0]) {
        difference() { hex_ch(14.0, 2.2); translate([0, 0, -1]) cylinder(d=12, h=5); }
        translate([0, 0, 2.2]) cylinder(d=11.6, h=5, $fn=48);
    }
    if (m == "bplast") translate([PWR[0], L - T, PWR[1]]) rotate([-90, 0, 0]) translate([0, 0, 7.2]) cylinder(d=9, h=3, $fn=40);
    if (m == "gold") translate([PWR[0], L - T, PWR[1]]) rotate([-90, 0, 0]) for (s = [-1, 1]) translate([s * 2.5, 0, 10.2]) cylinder(d=1.6, h=4, $fn=12);
    // LED body behind the front panel
    if (m == "ledr") translate([LED[0], T, LED[1]]) rotate([-90, 0, 0]) cylinder(d=5.8, h=1.0, $fn=32);
    if (m == "gold") translate([LED[0], T, LED[1]]) rotate([-90, 0, 0]) for (s = [-1, 1]) translate([s * 1.27, 0, 1]) cylinder(d=0.5, h=8, $fn=8);
}

// ---------- outside parts on the panels --------------------------------
module panel_parts(m) {
    // front
    on_front(LED) translate([0, 0, 0]) led_bezel(m == "chrome" ? "chrome" : (m == "ledr" ? "lens" : "none"));
    on_front(CAN1) m12_mated(m, 34);
    on_front(CAN2) m12_mated(m, 34);
    // rear
    for (c = [SMA_LTE]) on_rear(c) sma_bulkhead(m == "gold" ? "metal" : (m == "ptfe" ? "ptfe" : "none"));
    if (!lte) on_rear(SMA_LTE) translate([0, 0, 3.4]) sma_dust_cap(m);
    if (lte) on_rear(SMA_LTE) translate([0, 0, 3.4]) {
        if (m == "gold") lte_antenna("metal");
        if (m == "rubber") lte_antenna("rubber", 108);
    }
    on_rear(BTN) av_button(m);
    on_rear(PWR) gx12_pair(m == "chrome" ? "metal" : (m == "rubber" ? "rubber" : "none"));
    // panel screws
    for (s = SCR) { on_front(s) translate([0, 0, -1.7]) cs_screw(m); on_rear([-s[0], s[1]]) translate([0, 0, -1.7]) cs_screw(m); }
    // feet
    if (m == "rubber") for (x = [-48, 48], y = [16, 144]) translate([x, y, 0]) mirror([0, 0, 1]) foot("rubber");
}

module assembly(m) {
    if (m == "alu") { case_base(); if (show != "open") case_cover(); front_panel(); rear_panel(); }
    if (m == "print") { front_print(); rear_print(); }
    panel_parts(m);
    internals(m);
}

if (part == "base") case_base();
else if (part == "cover") case_cover();
else if (part == "front") front_panel_local();
else if (part == "rear") rear_panel_local();
else if (mat != "") assembly(mat);
else { color("#222") assembly("alu"); }
