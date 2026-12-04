// CAN logger: detailed models of bought parts, for renders and fit checks.
// include <fp_common.scad> and <fp_parts.scad> first.
// Panel parts: axis +Z out of the panel, z = 0 on the outer panel surface.
// Boards: PCB lower-left corner at the origin, PCB in XY, bottom face at z = 0.
// Every module takes `m` (material) and emits only the geometry of that material:
//   alu chrome steel gold ptfe rubber bplast print ledr ring pcbg pcbb pcbk pcbbl
//   ic shield header pins term_b term_g xtal cap holder cell spring heatsink wire

// ---------- small helpers ---------------------------------------------
module rbox(s, r=0.4) hull() for (x = [r, s[0] - r], y = [r, s[1] - r]) translate([x, y, 0]) cylinder(r=r, h=s[2], $fn=12);
module pcb(s, r=1.5, holes=[], hd=2.75) difference() {
    rbox([s[0], s[1], 1.6], r);
    for (h = holes) translate([h[0], h[1], -1]) cylinder(d=hd, h=4, $fn=24);
}
// tinned ring around mounting holes
module pads(holes, od=5.5, id=2.75, z=1.6) for (h = holes) translate([h[0], h[1], z]) ring(od, id, 0.04);
// SOIC / SSOP package: body + gull-wing legs
module soic(n, L, W=3.9, pitch=1.27, h=1.5, m="ic") {
    if (m == "ic") translate([-L/2, -W/2, 0.1]) {
        rbox([L, W, h], 0.2);
        translate([0.8, 0.8, h - 0.02]) cylinder(d=0.6, h=0.03, $fn=12);   // pin-1 dimple
    }
    if (m == "pins") for (s = [-1, 1], i = [0 : n/2 - 1]) translate([(i - (n/2 - 1)/2) * pitch - 0.2, s * (W/2 + 0.5) - 0.5, 0])
        cube([0.4, 1.0, 0.25]);
}
module smd(l, w, h, m, mm="ic") if (m == mm) translate([-l/2, -w/2, 0]) cube([l, w, h]);
// 2.54 pin header, n x rows, straight
module header_male(n, rows=1, m, pin_up=6, pin_dn=3) {
    if (m == "header") translate([0, -rows * 1.27, 0]) for (i = [0 : n - 1]) translate([i * 2.54 - 1.27, 0, 0])
        hull() { translate([0.2, 0, 0]) cube([2.14, rows * 2.54, 2.5]); translate([0, 0.2, 0]) cube([2.54, rows * 2.54 - 0.4, 2.5]); }
    if (m == "pins") for (i = [0 : n - 1], r = [0 : rows - 1]) translate([i * 2.54, (r - (rows - 1)/2) * 2.54, -pin_dn])
        hull() { translate([-0.32, -0.32, 0]) cube([0.64, 0.64, pin_dn + pin_up - 0.4]);
                 translate([-0.2, -0.2, 0]) cube([0.4, 0.4, pin_dn + pin_up]); }
}
module header_female(n, rows=2, h=8.5, m) {
    if (m == "header") difference() {
        translate([-1.27, -rows * 1.27, 0]) rbox([n * 2.54, rows * 2.54, h], 0.3);
        for (i = [0 : n - 1], r = [0 : rows - 1]) translate([i * 2.54, (r - (rows - 1)/2) * 2.54, h - 3])
            cylinder(d1=0.9, d2=1.5, h=3.1, $fn=4);
    }
}
// screw terminal block, pitch 5.08 (or 3.5), wire entries along -Y
module terminal(n, m, mm="term_b", p=5.08, h=10, d=7.6) {
    if (m == mm) difference() {
        translate([-p/2, -d/2, 0]) hull() {
            cube([n * p, d, h - 2.5]);
            translate([0, 1.2, 0]) cube([n * p, d - 1.2, h]);
        }
        for (i = [0 : n - 1]) {
            translate([i * p, 0.4, h - 3]) cylinder(d=3.6, h=4, $fn=24);                    // screw well
            translate([i * p - 1.6, -d/2 - 1, 1.2]) cube([3.2, 3.5, 3.4]);                  // wire entry
        }
        for (i = [0 : n - 2]) translate([(i + 0.5) * p - 0.2, -d/2 - 1, 1]) cube([0.4, d + 2, h]); // body split lines
    }
    if (m == "chrome") for (i = [0 : n - 1]) translate([i * p, 0.4, h - 2.8]) difference() {
        cylinder(d=3.2, h=2.2, $fn=24);
        translate([-0.3, -2, 1.5]) cube([0.6, 4, 1]);
    }
}
// HC-49S crystal
module xtal(m) if (m == "xtal") hull() for (x = [-3.2, 3.2]) translate([x, 0, 0]) {
    cylinder(d=4.6, h=3.3, $fn=24);
}
// electrolytic SMD cap (top view: can + plastic base)
module ecap(d, h, m) {
    if (m == "ic") translate([-d/2 - 0.3, -d/2 - 0.3, 0]) cube([d + 0.6, d + 0.6, 1.2]);
    if (m == "shield") translate([0, 0, 1.2]) difference() {
        cylinder(d=d, h=h - 1.2, $fn=40);
        translate([0, 0, h - 1.2 - 0.25]) for (a = [0, 90]) rotate([0, 0, a]) cube([d * 0.6, 0.35, 1], center=true);
    }
    if (m == "print") translate([0, 0, h - 0.01]) intersection() { cylinder(d=d - 0.6, h=0.02, $fn=40); translate([-d/2, d * 0.15, 0]) cube([d, d, 1]); }
}
// shielded SMD power inductor
module inductor(s, h, m) {
    if (m == "ic") translate([-s/2, -s/2, 0]) rbox([s, s, h], 1.2);
    if (m == "shield") translate([0, 0, h]) cylinder(d=s * 0.62, h=0.05, $fn=40);
}
// u.FL receptacle (+ mated plug, with coax going +X)
module ufl(m, mated=true) {
    if (m == "gold") translate([-1.3, -1.3, 0]) cube([2.6, 2.6, 0.6]);
    if (m == "chrome" && mated) translate([0, 0, 0.6]) { cylinder(d=2.0, h=1.4, $fn=24); translate([0, -0.9, 0.3]) cube([3.2, 1.8, 0.9]); }
}
// micro USB B and mini HDMI receptacles (opening along -Y)
module micro_usb(m) if (m == "shield") translate([-3.75, -1, 0]) difference() {
    hull() { translate([0.4, 0, 0]) cube([6.7, 5.6, 2.6]); translate([0, 0, 0.6]) cube([7.5, 5.6, 2.0]); }
    translate([0.6, -0.1, 0.4]) cube([6.3, 3, 1.8]);
}
module mini_hdmi(m) if (m == "shield") translate([-5.6, -1, 0]) difference() {
    cube([11.2, 7.5, 3.3]);
    translate([0.6, -0.1, 0.5]) cube([10, 4, 2.3]);
}

// ---------- Raspberry Pi Zero 2 W (65 x 30) ----------------------------
pz_holes = [[3.5, 3.5], [61.5, 3.5], [3.5, 26.5], [61.5, 26.5]];
module rpi_zero2w(m) {
    if (m == "pcbg") difference() { pcb([65, 30], 3, pz_holes);
        for (i = [0 : 19], r = [0, 1]) translate([32.5 - 9.5 * 2.54 + i * 2.54, 26.5 - r * 2.54, -1]) cylinder(d=1.0, h=4, $fn=8); }
    if (m == "gold") pads(pz_holes);
    translate([0, 0, 1.6]) {
        // RP3A0 SiP under a metal can
        if (m == "shield") translate([24, 7.5, 0]) difference() { rbox([14.5, 13, 1.4], 0.5); translate([1, 1, 1.35]) cube([12.5, 11, 0.2]); }
        if (m == "print") translate([25.5, 9, 1.38]) linear_extrude(0.04) text("RP3A0", size=1.6, font="Inter:style=Medium");
        translate([12.4, 0, 0]) mini_hdmi(m);
        for (x = [41.4, 54.0]) translate([x, 0, 0]) micro_usb(m);
        if (m == "shield") translate([-1.5, 9.5, 0]) cube([12.5, 11.5, 1.4]);                              // micro SD socket
        if (m == "bplast") translate([1.2, 10.2, 1.4]) cube([2.2, 10, 0.15]);                              // card edge
        if (m == "bplast") translate([62.0, 6.5, 0]) cube([4.2, 17, 1.3]);                                 // CSI connector
        if (m == "ptfe") translate([63.0, 7.0, 1.3]) cube([2.8, 16, 0.4]);
        if (m == "ic") translate([42, 12, 0]) cube([5, 5, 0.9]);                                           // PMIC
        for (p = [[49, 14], [50, 18], [36, 4], [21, 18], [21, 12], [40, 20]]) translate(concat(p, [0])) smd(1.6, 0.8, 0.5, m, "cap");
        if (m == "gold") translate([7, 22, 0]) cube([2.2, 2.2, 0.05]);
        if (m == "print") translate([9, 22.5, 0]) linear_extrude(0.03) text("Raspberry Pi Zero 2 W", size=1.4, font="Inter:style=Medium");
        // 2x20 male GPIO header
        translate([32.5 - 9.5 * 2.54, 26.5 - 1.27, 0]) header_male(20, 2, m, 6.0, 1.6 + 1.5);
    }
}

// ---------- 2-channel CAN HAT, Zero size (65 x 30), dark blue ---------
module can_hat(m) {
    if (m == "pcbb") pcb([65, 30], 3, pz_holes);
    if (m == "gold") pads(pz_holes);
    // female 2x20 on the underside
    if (m == "header") translate([32.5 - 9.5 * 2.54, 26.5 - 1.27, -8.5]) header_female(20, 2, 8.5, m);
    translate([0, 0, 1.6]) {
        for (k = [0, 1]) translate([14 + k * 22, 13, 0]) {
            soic(18, 11.6, 7.5, 1.27, 2.3, m == "ic" ? "ic" : (m == "pins" ? "pins" : "x"));      // MCP2515
            translate([0, -8, 0]) soic(8, 4.9, 3.9, 1.27, 1.5, m == "ic" ? "ic" : (m == "pins" ? "pins" : "x")); // SN65HVD230
            if (m == "print") translate([-4.5, -1, 2.38]) linear_extrude(0.03) text("MCP2515", size=1.2, font="Inter:style=Medium");
        }
        translate([24.5, 20.5, 0]) xtal(m);
        for (p = [[8, 5], [30, 5], [52, 5], [24, 3], [46, 3], [8, 20], [49, 20], [57, 13]])
            translate(concat(p, [0])) smd(2.0, 1.25, 0.6, m, "cap");
        if (m == "ledr") for (y = [20, 23]) translate([57.5, y, 0]) cube([1.6, 0.8, 0.5]);
        // two 3-pin terminals (H L G) at the right short edge, entries facing +X
        for (k = [0, 1]) translate([60.5, 4.2 + k * 11 + 3.5, 0]) rotate([0, 0, 90]) terminal(3, m, "term_g", 3.5, 8.0, 6.6);
        if (m == "print") { translate([3.5, 9, 0]) linear_extrude(0.03) text("2-CH CAN HAT", size=1.8, font="Inter:style=SemiBold");
                            translate([55.5, 2.5, 0]) linear_extrude(0.03) text("CAN0", size=1.1, font="Inter:style=Medium");
                            translate([55.5, 13.5, 0]) linear_extrude(0.03) text("CAN1", size=1.1, font="Inter:style=Medium"); }
    }
}

// ---------- MCP2515 + TJA1050 module (44 x 28), blue ------------------
mcp_holes = [[2.6, 2.6], [41.4, 2.6], [2.6, 25.4], [41.4, 25.4]];
module mcp2515_module(m) {
    if (m == "pcbbl") pcb([44, 28], 1, mcp_holes, 3.1);
    if (m == "gold") pads(mcp_holes, 5.2, 3.1);
    translate([0, 0, 1.6]) {
        // 2-pin CAN terminal at x=0 edge, entries facing -X
        translate([5.5, 14 - 2.54, 0]) rotate([0, 0, -90]) terminal(2, m, "term_b", 5.08, 10, 7.6);
        translate([17, 9, 0]) soic(18, 11.6, 7.5, 1.27, 2.3, m == "ic" ? "ic" : (m == "pins" ? "pins" : "x"));
        translate([17, 20.5, 0]) rotate([0, 0, 0]) soic(8, 4.9, 3.9, 1.27, 1.5, m == "ic" ? "ic" : (m == "pins" ? "pins" : "x"));
        translate([29, 16, 0]) rotate([0, 0, 90]) xtal(m);
        for (p = [[24, 22], [24, 25], [33, 23], [12, 4], [35, 9], [35, 5], [29, 6]]) translate(concat(p, [0])) smd(1.6, 0.8, 0.5, m, "cap");
        if (m == "ledr") translate([35, 13, 0]) cube([1.6, 0.8, 0.5]);
        // 7-pin header (INT SCK SI SO CS GND VCC) at the far edge, crimped jumpers fitted
        translate([40.7, 14 - 3 * 2.54, 0]) rotate([0, 0, 90]) header_male(7, 1, m, 6, 3);
        if (m == "bplast") for (i = [0 : 6]) translate([39.4, 14 - 3 * 2.54 + i * 2.54 - 1.25, 6]) rbox([2.6, 2.5, 14], 0.2);
        // J1 termination header: jumper removed (bus stub, no termination)
        translate([10.5, 23.5, 0]) header_male(2, 1, m, 5, 3);
        if (m == "print") {
            translate([11, 3.2, 0]) linear_extrude(0.03) text("MCP2515", size=1.5, font="Inter:style=Medium");
            translate([36.4, 5, 0]) rotate([0, 0, 90]) linear_extrude(0.03) text("INT SCK SI SO CS GND VCC", size=0.9, font="Inter:style=Medium");
            translate([9.5, 6.8, 0]) linear_extrude(0.03) text("H  L", size=1.3, font="Inter:style=Medium");
        }
    }
}

// ---------- LTE Cat-1 HAT (A7670E, Pi HAT size 65 x 56.5), black: OPTION ----------------------
hat_holes = [[3.5, 3.5], [61.5, 3.5], [3.5, 52.5], [61.5, 52.5]];
module lte_hat(m) {
    if (m == "pcbk") pcb([65, 56.5], 3, hat_holes);
    if (m == "gold") pads(hat_holes);
    if (m == "header") translate([32.5 - 9.5 * 2.54, 52.5 - 1.27, -8.5]) header_female(20, 2, 8.5, m);
    translate([0, 0, 1.6]) {
        // module under a shield can with a label
        if (m == "shield") translate([16, 10, 0]) difference() { rbox([30, 30, 2.6], 0.6); translate([2, 2, 2.55]) cube([26, 26, 0.2]); }
        if (m == "ptfe") translate([18.5, 12.5, 2.58]) cube([25, 25, 0.03]);                                   // white label
        if (m == "bplast") translate([20, 34, 2.62]) linear_extrude(0.03) text("A7670E", size=2.8, font="Inter:style=Bold");
        if (m == "ledr") translate([41.5, 13, 2.58]) cube([3, 25, 0.04]);                                     // red stripe
        for (p = [[24, 4.5], [36, 4.5], [52, 34]]) translate(concat(p, [0])) ufl(m, true);
        if (m == "print") { translate([20.5, 1.6, 0]) linear_extrude(0.03) text("MAIN", size=1.4, font="Inter:style=Medium");
                            translate([33, 1.6, 0]) linear_extrude(0.03) text("AUX", size=1.4, font="Inter:style=Medium");
                            translate([48.5, 37, 0]) linear_extrude(0.03) text("GNSS", size=1.4, font="Inter:style=Medium");
                            translate([12, 44, 0]) linear_extrude(0.03) text("A7670E Cat-1 HAT", size=2.6, font="Inter:style=Bold"); }
        translate([8, 35, 0]) ecap(6.3, 5.6, m);
        translate([7, 9, 0]) micro_usb(m);
        translate([7, 22, 0]) rotate([0, 0, 0]) micro_usb(m);
        if (m == "shield") translate([-1, 28, 0]) cube([4, 6, 1.6]);                                          // PWRKEY switch
        if (m == "bplast") translate([-1.6, 30, 0.4]) cube([1.2, 2, 1]);
        if (m == "ledr") for (y = [45, 48]) translate([3, y, 0]) cube([1.6, 0.8, 0.5]);
        // UART jumper block (yellow caps)
        translate([52, 14, 0]) header_male(3, 3, m, 5, 3);
        if (m == "term_y") for (i = [0 : 2]) translate([52 + i * 2.54 - 1.25, 14 - 1.27 - 2.6, 3]) rbox([2.5, 5.1, 6], 0.3);
        // yellow 1x12 side header
        translate([62.5, 7, 0]) rotate([0, 0, 90]) header_male(12, 1, m == "term_y" ? "header" : (m == "pins" ? "pins" : "none"), 6, 3);
        for (p = [[48, 10], [48, 44], [12, 30], [56, 40], [30, 46], [40, 46]]) translate(concat(p, [0])) smd(2.0, 1.25, 0.6, m, "cap");
        if (m == "ic") { translate([48, 24, 0]) cube([5, 5, 0.9]); translate([20, 47, 0]) cube([6, 4, 1.2]); }
    }
}

// ---------- DC/DC 9-36 V -> 5 V buck module (50 x 26), black ---------
dc_holes = [[3, 3], [47, 3], [3, 23], [47, 23]];
module dcdc(m) {
    if (m == "pcbk") pcb([50, 26], 1.5, dc_holes, 3.1);
    if (m == "gold") pads(dc_holes, 5, 3.1);
    translate([0, 0, 1.6]) {
        translate([6, 13 - 2.54, 0]) rotate([0, 0, -90]) terminal(2, m, "term_g", 5.08, 9, 7.2);    // IN at the left end
        translate([44, 13 + 2.54, 0]) rotate([0, 0, 90]) terminal(2, m, "term_g", 5.08, 9, 7.2);    // OUT at the right end
        translate([24, 8, 0]) inductor(11, 6.5, m);
        translate([16, 19.5, 0]) ecap(8, 10.2, m);
        translate([34, 19.5, 0]) ecap(6.3, 7.7, m);
        // regulator under a finned heatsink
        if (m == "heatsink") translate([31, 2.5, 0]) difference() {
            cube([10, 11, 8]);
            for (i = [0 : 3]) translate([1.15 + i * 2.35, -1, 2]) cube([1.2, 13, 7]);
        }
        if (m == "ledr") translate([24, 23.5, 0]) cube([1.6, 0.8, 0.5]);
        if (m == "print") { translate([3, 1, 0]) linear_extrude(0.03) text("IN 9-36V", size=1.3, font="Inter:style=Medium");
                            translate([40, 1, 0]) linear_extrude(0.03) text("5V 3A", size=1.3, font="Inter:style=Medium"); }
        for (p = [[24, 17], [27, 17], [43, 22], [12, 4]]) translate(concat(p, [0])) smd(2.0, 1.25, 0.6, m, "cap");
    }
}

// ---------- 4S BMS (60 x 45), green, 10 DPAK MOSFETs -----------------
module bms4s(m) {
    if (m == "pcbg") pcb([60, 45], 1.5, [[3, 3], [57, 3], [3, 42], [57, 42]], 3.1);
    translate([0, 0, 1.6]) {
        for (r = [0, 1], i = [0 : 4]) translate([16 + i * 8.6, 8 + r * 10, 0]) {
            if (m == "ic") translate([-3.3, -3.1, 0]) rbox([6.6, 6.2, 2.3], 0.2);
            if (m == "gold") translate([-2.7, 2.4, 0]) cube([5.4, 2.4, 0.4]);
        }
        if (m == "gold") for (p = [[3.5, 40], [3.5, 30], [3.5, 20], [3.5, 10], [56.5, 40], [56.5, 5]])
            translate(concat(p, [0])) cylinder(d=4.4, h=0.05, $fn=24);
        for (k = [0, 1]) translate([22 + k * 14, 34, 0]) soic(8, 4.9, 3.9, 1.27, 1.5, m == "ic" ? "ic" : (m == "pins" ? "pins" : "x"));
        translate([47, 30, 0]) soic(16, 9.9, 3.9, 1.27, 1.5, m == "ic" ? "ic" : (m == "pins" ? "pins" : "x"));
        for (i = [0 : 7]) translate([12 + i * 4, 28, 0]) smd(2.0, 1.25, 0.6, m, "cap");
        // 3-pin output/charge terminal
        translate([55, 13, 0]) rotate([0, 0, 90]) terminal(3, m, "term_g", 5.08, 9, 7.2);
        if (m == "print") { translate([7, 40, 0]) linear_extrude(0.03) text("4S 40A", size=2.4, font="Inter:style=Bold");
                            translate([7, 33, 0]) linear_extrude(0.03) text("16.8V", size=1.5, font="Inter:style=Medium");
                            translate([7, 1, 0]) linear_extrude(0.03) text("B-          P-", size=1.4, font="Inter:style=Medium"); }
    }
}

// ---------- 4 x 18650 battery holder with cells (cells along Y) ------
// footprint 77.6 x 80 x 21; cell axes along Y
bh = [77.6, 80, 21];
module battery_holder(m) {
    c = 18.6; wall = 1.6;
    if (m == "holder") difference() {
        rbox([bh[0], bh[1], 12], 1.2);
        for (i = [0 : 3]) translate([wall + c/2 + i * c, 3.2, c/2 + 1.6]) rotate([-90, 0, 0]) cylinder(d=c + 0.4, h=bh[1] - 6.4, $fn=64);
        for (i = [0 : 3]) translate([wall + c/2 + i * c - 4, 20, -1]) cube([8, 40, 3]);        // floor windows
        translate([-1, 18, 8]) cube([bh[0] + 2, 44, 10]);                                       // lower side walls in the middle
    }
    if (m == "cell") for (i = [0 : 3]) translate([wall + c/2 + i * c, 7.5, c/2 + 1.6]) rotate([-90, 0, 0]) {
        cylinder(d=18.3, h=64.4, $fn=72);
    }
    if (m == "chrome") for (i = [0 : 3]) translate([wall + c/2 + i * c, 7.5, c/2 + 1.6]) rotate([-90, 0, 0]) {
        translate([0, 0, -0.6]) cylinder(d=14, h=0.7, $fn=48);                     // cell ends
        translate([0, 0, 64.3]) { cylinder(d=14, h=0.4, $fn=48); cylinder(d=5.6, h=1.3, $fn=32); }
    }
    if (m == "print") for (i = [0 : 3]) translate([wall + c/2 + i * c, 7.5, c/2 + 1.6]) rotate([-90, 0, 0])
        translate([0, 0, 10]) rotate([0, 0, 180]) for (k = [0 : 1]) translate([0, 0, k * 36]) cylinder(d=18.36, h=1.2, $fn=72);
    // springs and contact tabs at both ends
    if (m == "spring") for (i = [0 : 3]) {
        translate([wall + c/2 + i * c, 1.6, c/2 + 1.6]) rotate([-90, 0, 0])
            linear_extrude(height=5.6, twist=-360 * 4, slices=64) translate([3.6, 0]) circle(d=0.9, $fn=10);
        translate([wall + c/2 + i * c - 4, bh[1] - 2.6, 4]) cube([8, 0.4, 11]);
    }
}

// ---------- WAGO-style 3-way lever connector (20 x 13 x 8) ------------
module lever_conn(m) {
    if (m == "ptfe") translate([0, 0, 0]) rbox([18.7, 13, 8.2], 1.0);
    if (m == "term_o") for (i = [0 : 2]) translate([1.1 + i * 6.2, -0.4, 6.6]) rotate([-6, 0, 0]) rbox([4.4, 12.2, 2.6], 0.8);
}

// ---------- M12 A-coded panel receptacle (male) + mated cable plug ----
// part split: chrome (nuts, coupling ring, thread), rubber (O-ring, body), inside parts below z<0
module m12_mated(m, body_len=34) {
    if (m == "rubber") ring(18.5, 12.2, 1.0);                                          // O-ring / gasket
    if (m == "chrome") {
        translate([0, 0, 1.0]) difference() { hex_ch(17, 2.6); translate([0, 0, -1]) cylinder(d=12, h=5); }
        translate([0, 0, 3.6]) cylinder(d=12.6, h=2.0, $fn=60);
        translate([0, 0, 5.6]) knurled(15.2, 10.5, 40, 0.5);                            // coupling nut
        translate([0, 0, 15.8]) cylinder(d1=15.2, d2=14.0, h=0.8, $fn=60);
    }
    if (m == "rubber") translate([0, 0, 16.6]) difference() {                        // overmold with grip flats
        union() {
            cylinder(d1=14.6, d2=14.0, h=body_len - 12, $fn=60);
            translate([0, 0, body_len - 12]) cylinder(d1=14.0, d2=8.6, h=12, $fn=60);
        }
        for (a = [0, 180]) rotate([0, 0, a]) translate([6.6, -6, 4]) cube([3, 12, body_len - 20]);
        for (k = [0 : 4]) translate([0, 0, body_len - 10 + k * 2]) ring(16, 14.2 - k * 1.25, 0.6);
    }
    // inside the panel (z < 0): PG9 thread + nut + solder cups
    if (m == "chrome") translate([0, 0, -3]) mirror([0, 0, 1]) {
        thread(15.2, 1.4, 7, 0.4);
        translate([0, 0, 1.0]) difference() { hex_ch(19, 3.0); translate([0, 0, -1]) cylinder(d=15, h=6); }
    }
    if (m == "bplast") translate([0, 0, -13]) cylinder(d=11, h=3, $fn=48);
    if (m == "gold") for (a = [0 : 3]) rotate([0, 0, a * 90 + 45]) translate([3.5, 0, -18]) cylinder(d=1.2, h=5.2, $fn=10);
}

// ---------- GX16-4 cable plug (free end of the bus 1 harness) ---------
// axis +Z = towards the cable
module gx16_plug(m) {
    if (m == "chrome") {
        difference() { cylinder(d=15.8, h=7, $fn=60); translate([0, 0, -1]) cylinder(d=13, h=5, $fn=48); }   // shell, mating end
        translate([0, 0, 4]) knurled(19.2, 10, 44, 0.5);
        translate([0, 0, 14]) cylinder(d1=17, d2=14, h=3, $fn=60);
        translate([0, 0, 17]) thread(14, 1.0, 4, 0.3);
        translate([0, 0, 21]) knurled(15, 6, 30, 0.4);                                   // rear gland nut
    }
    if (m == "bplast") translate([0, 0, 1]) difference() {
        cylinder(d=12.6, h=4, $fn=48);
        for (a = [0 : 3]) rotate([0, 0, a * 90 + 45]) translate([3.6, 0, 1]) cylinder(d=1.8, h=4, $fn=12);
        translate([5.6, -1, 1]) cube([2, 2, 4]);
    }
    if (m == "rubber") translate([0, 0, 27]) difference() {
        cylinder(d1=11, d2=6.6, h=14, $fn=48);
        for (k = [0 : 3]) translate([0, 0, 3 + k * 2.6]) ring(12, 10.4 - k * 1.2, 0.6);
    }
}
// ---------- M12 male cable plug (free end of the bus 2 harness) -------
module m12_plug_male(m) {
    if (m == "chrome") {
        difference() { knurled(15.2, 10.5, 40, 0.5); translate([0, 0, -1]) cylinder(d=12.4, h=8, $fn=48); }
        translate([0, 0, 0.6]) difference() { thread(12, 1.0, 7, 0.3); translate([0, 0, -1]) cylinder(d=10.4, h=10, $fn=48); }
    }
    if (m == "bplast") translate([0, 0, 2]) difference() { cylinder(d=10.4, h=4, $fn=48); translate([4.8, -0.8, 2]) cube([2, 1.6, 4]); }
    if (m == "gold") for (a = [0 : 3]) rotate([0, 0, a * 90 + 45]) translate([2.5, 0, 0.6]) cylinder(d=1.0, h=4.6, $fn=10);
    if (m == "gold") translate([0, 0, 0.6]) cylinder(d=1.0, h=4.6, $fn=10);
    if (m == "rubber") translate([0, 0, 10.5]) difference() {
        union() { cylinder(d1=14.6, d2=14.0, h=18, $fn=60); translate([0, 0, 18]) cylinder(d1=14.0, d2=8.6, h=12, $fn=60); }
        for (a = [0, 180]) rotate([0, 0, a]) translate([6.6, -6, 4]) cube([3, 12, 12]);
        for (k = [0 : 4]) translate([0, 0, 20 + k * 2]) ring(16, 14.2 - k * 1.25, 0.6);
    }
}

// ---------- 16 mm anti-vandal latching push button, ring LED ----------
module av_button(m) {
    if (m == "chrome") {
        difference() {
            union() {
                cylinder(d=19.0, h=0.9, $fn=96);
                translate([0, 0, 0.9]) rotate_extrude($fn=96) translate([8.6, 0]) circle(r=0.9, $fn=24);
                translate([0, 0, 0.9]) cylinder(d=17.2, h=0.9, $fn=96);
            }
            translate([0, 0, -1]) cylinder(d=15.4, h=4, $fn=96);
        }
        // actuator, brushed flat face, sits 0.2 below the bezel top
        translate([0, 0, -2]) cylinder(d=12.6, h=3.6, $fn=96);
        translate([0, 0, 1.6]) cylinder(d1=12.6, d2=12.0, h=0.3, $fn=96);
        // body behind the panel: M16 thread, nut, lugs housing
        translate([0, 0, -3]) mirror([0, 0, 1]) {
            thread(16, 1.0, 15, 0.4);
            translate([0, 0, 2]) difference() { hex_ch(19, 3.2); translate([0, 0, -1]) cylinder(d=16, h=6); }
        }
    }
    if (m == "ring") translate([0, 0, 0.1]) ring(15.3, 12.8, 1.5);
    if (m == "bplast") translate([0, 0, -26]) cylinder(d=15, h=8, $fn=60);
    if (m == "gold") for (i = [-2 : 2]) translate([i * 2.6 - 0.4, -0.15, -31]) cube([0.8, 0.3, 5.2]);
}

// ---------- 2.4 GHz dipole antenna (Wi-Fi / BLE), swivel, shorter -----
module ble_antenna(m, len=78) {
    if (m == "chrome") knurled(8.4, 5.0, 36);
    if (m == "rubber") {
        translate([0, 0, 5.0]) cylinder(d1=8.6, d2=8.0, h=6, $fn=60);
        translate([0, 0, 11 + 4]) rotate([0, 90, 0]) {
            cylinder(d=8.6, h=8.4, center=true, $fn=60);
            for (s = [-1, 1]) translate([0, 0, s * 4.2]) cylinder(d=5, h=0.5, center=true, $fn=30);
        }
        translate([0, 0, 15]) rotate([-90, 0, 0]) {
            cylinder(d=8.6, h=6, $fn=60);
            translate([0, 0, 6]) cylinder(d1=8.6, d2=6.4, h=len - 6, $fn=60);
            translate([0, 0, len]) scale([1, 1, 0.8]) sphere(d=6.4, $fn=40);
        }
    }
    if (m == "print") translate([0, 0, 15]) rotate([-90, 0, 0]) translate([0, 0, len - 14]) ring(7.3, 6.0, 1.4);
}

// ---------- countersunk M3 Phillips panel screw ------------------------
module cs_screw(m="steel") if (m == "steel") difference() {
    union() { cylinder(d1=3.0, d2=5.6, h=1.6, $fn=40); translate([0, 0, 1.6]) cylinder(d=5.6, h=0.1, $fn=40); }
    for (a = [0, 90]) rotate([0, 0, a]) translate([0, 0, 1.75]) hull() {
        translate([-1.6, -0.35, 0]) cube([3.2, 0.7, 0.01]);
        translate([-0.4, -0.2, -1.2]) cube([0.8, 0.4, 0.01]);
    }
    translate([0, 0, 0.6]) cylinder(d1=0, d2=1.6, h=1.15, $fn=16);
}

// ---------- rubber foot ------------------------------------------------
module foot(m) if (m == "rubber") {
    cylinder(d=12.7, h=2.4, $fn=60);
    translate([0, 0, 2.4]) cylinder(d1=12.7, d2=11.5, h=0.6, $fn=60);
}

// ---------- SAE J1939 9-pin diagnostic plug (Deutsch HD16-9-1939S style) ----
// cable side, mating face at z = 0, cable along +Z. m: bplast | rubber | gold | print
module j1939_plug(m) {
    // 9 socket contacts: A in the centre, B..J on a circle
    cav = concat([[0, 0]], [for (i = [0 : 7]) [7.2 * sin(i * 45 + 22.5), 7.2 * cos(i * 45 + 22.5)]]);
    if (m == "bplast") {
        // insert shell inside the coupling ring, face recessed 3 mm
        difference() {
            translate([0, 0, 3]) cylinder(d=24.4, h=14, $fn=72);
            for (c = cav) translate([c[0], c[1], 2]) { cylinder(d=2.6, h=6, $fn=20); cylinder(d1=3.6, d2=2.6, h=1.5, $fn=20); }
        }
        // keys on the insert
        for (a = [0, 150, 210]) rotate([0, 0, a]) translate([-1.4, 11.6, 3]) cube([2.8, 1.6, 12]);
        // coupling ring: knurled grip with 24 ribs and a front chamfer
        difference() {
            union() {
                translate([0, 0, 0.6]) cylinder(d=33.6, h=19.4, $fn=96);
                cylinder(d1=32.4, d2=33.6, h=0.6, $fn=96);
                for (i = [0 : 23]) rotate([0, 0, i * 15]) translate([16.8, 0, 2.5]) scale([1, 1.4, 1]) cylinder(d=1.6, h=15, $fn=12);
            }
            translate([0, 0, -1]) cylinder(d=27.6, h=18, $fn=96);
            translate([0, 0, -0.01]) cylinder(d1=29.0, d2=27.6, h=0.7, $fn=96);
        }
        // rear housing with a shoulder, then a taper to the boot
        translate([0, 0, 20]) cylinder(d1=30.0, d2=28.6, h=8, $fn=96);
        translate([0, 0, 28]) cylinder(d1=28.6, d2=20.0, h=12, $fn=96);
    }
    if (m == "rubber") {
        translate([0, 0, 0.6]) difference() { cylinder(d=27.4, h=2.4, $fn=72); translate([0, 0, -1]) cylinder(d=24.6, h=5, $fn=72); }   // face seal
        translate([0, 0, 40]) difference() {                                                         // ribbed strain relief
            cylinder(d1=19.6, d2=8.0, h=24, $fn=60);
            for (k = [0 : 6]) translate([0, 0, 2 + k * 2.9]) ring(22, 18.0 - k * 1.55, 1.0);
        }
    }
    if (m == "gold") for (c = cav) translate([c[0], c[1], 5]) difference() { cylinder(d=2.0, h=1, $fn=16); translate([0, 0, -1]) cylinder(d=1.1, h=3, $fn=12); }
    if (m == "print") for (i = [0 : 7]) translate([10.2 * sin(i * 45 + 22.5), 10.2 * cos(i * 45 + 22.5), 2.98])
        rotate([0, 180, 0]) linear_extrude(0.03) text(["B", "C", "D", "E", "F", "G", "H", "J"][i], size=1.4, font="Inter:style=Bold", halign="center", valign="center");
}

// ---------- SAE J1962 (OBD-II) 16-pin male cable plug -----------------
// mating face at z = 0, cable along +Z. m: bplast | rubber | gold
module j1962_cable_plug(m) {
    wt = 38.5; wb = 32; h = 16.5; out = 18;
    module tr(a, b, hh) polygon([[-b/2, -hh/2], [b/2, -hh/2], [a/2, hh/2], [-a/2, hh/2]]);
    if (m == "bplast") translate([0, 0, out]) mirror([0, 0, 1]) j1962_plug(wt, wb, h, out, "body");
    if (m == "gold")   translate([0, 0, out]) mirror([0, 0, 1]) j1962_plug(wt, wb, h, out, "pins");
    if (m == "rubber") translate([0, 0, out]) {
        // overmoulded grip housing: trapezoid flange, then a filleted body with finger recesses
        hull() {
            linear_extrude(0.01) offset(r=2.4) tr(wt, wb, h);
            translate([0, 0, 3]) linear_extrude(0.01) offset(r=3.0) tr(wt, wb, h);
        }
        difference() {
            hull() {
                translate([0, 0, 3]) linear_extrude(0.01) offset(r=3.0) tr(wt, wb, h);
                translate([0, 0, 22]) linear_extrude(0.01) offset(r=2.6) tr(wt - 3, wb - 3, h - 1);
                translate([0, 0, 32]) linear_extrude(0.01) offset(r=2) scale([0.5, 0.7]) tr(wt, wb, h);
            }
            for (s = [-1, 1]) translate([s * (wt/2 + 5.2), 0, 15]) scale([1, 2.4, 1.6]) sphere(r=5, $fn=40);   // finger grips
            for (k = [0 : 5]) translate([-12, h/2 + 2.3, 7 + k * 2.4]) cube([24, 2, 0.8]);                      // grip ribs (top)
        }
        translate([0, 0, 32]) difference() {
            cylinder(d1=13, d2=7.6, h=16, $fn=48);
            for (k = [0 : 4]) translate([0, 0, 2 + k * 2.6]) ring(15, 12.0 - k * 1.0, 0.9);
        }
    }
}

// ---------- SMA dust cap (port without the LTE option) -----------------
module sma_dust_cap(m) if (m == "rubber") difference() {
    union() {
        cylinder(d=8.6, h=8.4, $fn=48);
        translate([0, 0, 8.4]) cylinder(d1=8.6, d2=7.6, h=0.6, $fn=48);
        for (i = [0 : 11]) rotate([0, 0, i * 30]) translate([4.3, 0, 1]) cylinder(d=0.8, h=6.4, $fn=8);   // grip ribs
    }
    translate([0, 0, -1]) cylinder(d=6.2, h=7, $fn=36);
}
