// Enclosure library: detailed models of bought parts, for renders and fit checks.
// Dimensions follow common datasheets; all axes point OUT of the panel along +Z,
// with z = 0 on the outer panel surface.  include <fp_common.scad> first.

// ---------- primitives ------------------------------------------------
// single-start helical thread (cosmetic, true pitch)
module thread(d, pitch, L, depth=0.35) {
    linear_extrude(height=L, twist=-360 * L / pitch, slices=max(8, ceil(L / pitch * 12)), convexity=4)
        translate([depth/2, 0]) circle(d=d - depth, $fn=36);
}
// hex with 30° chamfers on both faces (like a real nut)
module hex_ch(af, h) {
    d = af / cos(30);
    intersection() {
        cylinder(d=d, h=h, $fn=6);
        cylinder(d1=af - 0.2 + 2*h*1.6, d2=af - 0.2, h=h*1.6 + eps);          // top chamfer cone
        translate([0, 0, h]) mirror([0, 0, 1]) cylinder(d1=af - 0.2 + 2*h*1.6, d2=af - 0.2, h=h*1.6);
    }
}
module knurled(d, h, n=30, groove=0.35) difference() {
    cylinder(d=d, h=h, $fn=n*2);
    for (i = [0 : n - 1]) rotate([0, 0, i * 360 / n]) translate([d/2, 0, -1]) rotate([0, 0, 45]) cube([groove, groove, h + 2], center=false);
    translate([0, 0, h - 0.3]) difference() { cylinder(d=d + 1, h=1); cylinder(d1=d, d2=d - 0.8, h=0.4); }
}
module ring(od, id, h) difference() { cylinder(d=od, h=h); translate([0, 0, -1]) cylinder(d=id, h=h + 2); }

// ---------- SMA female bulkhead jack (1/4-36 UNS, 5/16" hex nut) ------
// part = "metal" | "ptfe"  (so each material can be exported separately)
module sma_bulkhead(part="metal") {
    L = 9.0;                      // thread length outside the panel
    if (part == "metal") {
        // internal-tooth lock washer
        difference() {
            ring(9.6, 6.5, 0.5);
            for (i = [0 : 11]) rotate([0, 0, i * 30]) translate([3.2, -0.35, -1]) cube([1.2, 0.7, 3]);
        }
        translate([0, 0, 0.5]) difference() { hex_ch(7.94, 2.4); translate([0, 0, -1]) cylinder(d=6.35, h=5); }
        difference() {
            union() {
                thread(6.35, 0.706, L - 0.4);
                translate([0, 0, L - 0.4]) cylinder(d1=6.0, d2=5.6, h=0.4);
            }
            translate([0, 0, 1]) cylinder(d=4.6, h=L);
            translate([0, 0, L - 0.4]) cylinder(d1=4.6, d2=5.0, h=0.41);
        }
        // gold centre contact (female, slotted)
        translate([0, 0, L - 2.2]) difference() {
            union() { cylinder(d=1.27, h=1.7); translate([0, 0, 1.7]) cylinder(d1=1.27, d2=1.0, h=0.2); }
            translate([0, 0, 0.6]) cylinder(d=0.6, h=2);
            translate([-0.08, -1, 0.9]) cube([0.16, 2, 2]);
        }
    }
    if (part == "ptfe") translate([0, 0, 1]) difference() {
        cylinder(d=4.6, h=L - 1 - 0.6);
        translate([0, 0, L - 3]) cylinder(d=1.3, h=3);
    }
}

// ---------- SMA male plug coupling nut (on cable / antenna) -----------
module sma_plug_nut(hexnut=true) {
    if (hexnut) hex_ch(7.94, 4.6); else knurled(8.6, 5.2, 36);
}

// ---------- 4G "rubber duck" antenna with swivel ----------------------
// origin = antenna SMA nut face on the jack; antenna first goes along +Z,
// then bends 90° towards +Y' (local) after the knuckle.  part = "metal" | "rubber"
module lte_antenna(part="rubber", len=105) {
    if (part == "metal") translate([0, 0, 0]) sma_plug_nut(hexnut=true);
    if (part == "rubber") {
        // base ferrule with grip ribs
        translate([0, 0, 4.6]) difference() {
            cylinder(d=9.6, h=9, $fn=60);
            for (i = [0 : 17]) rotate([0, 0, i * 20]) translate([4.8, 0, 1]) cylinder(d=0.9, h=7, $fn=8);
        }
        // knuckle (hinge across X)
        translate([0, 0, 13.6 + 5]) rotate([0, 90, 0]) {
            cylinder(d=10.5, h=10, center=true, $fn=60);
            for (s = [-1, 1]) translate([0, 0, s * 5.1]) cylinder(d=6, h=0.6, center=true, $fn=30);
        }
        // whip, pointing +Y after the 90° bend
        translate([0, 0, 18.6]) rotate([-90, 0, 0]) {
            cylinder(d1=10.5, d2=10, h=8, $fn=60);
            for (k = [0 : 2]) translate([0, 0, 9 + k * 2.2]) cylinder(d=10.4, h=1.0, $fn=60);
            translate([0, 0, 8]) cylinder(d1=10, d2=7.6, h=len - 8, $fn=60);
            translate([0, 0, len]) scale([1, 1, 0.7]) sphere(d=7.6, $fn=48);
        }
    }
}

// ---------- SMA male cable plug with boot (GPS antenna lead) ----------
module sma_cable_plug(part="metal") {
    if (part == "metal") {
        sma_plug_nut(hexnut=true);
        translate([0, 0, 4.6]) cylinder(d=6.2, h=2.2, $fn=36);
        translate([0, 0, 6.8]) knurled(5.0, 5.0, 24, 0.25);     // crimp ferrule
    }
    if (part == "rubber") translate([0, 0, 10.5]) difference() {
        cylinder(d1=6.6, d2=3.6, h=12, $fn=40);
        for (k = [1 : 4]) translate([0, 0, k * 2.3]) ring(8, 6.6 - k * 0.6 - 0.3, 0.6);
    }
}

// ---------- 7 mm momentary push button (PBS-110 / R13-507 style) ------
// part = "metal" (nut + bushing thread) | "cap"
module push_button(part="cap", cap_d=6.4) {
    if (part == "metal") {
        difference() { hex_ch(9.0, 2.0); translate([0, 0, -1]) cylinder(d=7, h=4); }
        difference() {
            thread(7.0, 0.75, 2.8);
            translate([0, 0, -1]) cylinder(d=cap_d + 0.3, h=5);
        }
    }
    if (part == "cap") {
        cylinder(d=cap_d, h=4.2, $fn=60);
        translate([0, 0, 4.2]) intersection() {
            cylinder(d=cap_d, h=1.2, $fn=60);
            translate([0, 0, -9]) sphere(r=10.2, $fn=96);
        }
    }
}

// ---------- 5 mm LED in chrome panel bezel ----------------------------
// part = "chrome" | "lens"  (lens is the emissive part)
module led_bezel(part="lens") {
    if (part == "chrome") difference() {
        union() {
            cylinder(d=9.0, h=1.0, $fn=72);
            translate([0, 0, 1.0]) rotate_extrude($fn=72) translate([3.8, 0]) circle(r=0.7, $fn=24);
            translate([0, 0, 1.0]) cylinder(d=8.4, h=0.7, $fn=72);
            translate([0, 0, 1.0]) cylinder(d1=7.6, d2=6.2, h=2.0, $fn=72);     // polished collar
        }
        translate([0, 0, -1]) cylinder(d=5.05, h=6, $fn=48);
    }
    if (part == "lens") {
        translate([0, 0, -0.5]) cylinder(d=5.0, h=3.6, $fn=48);
        translate([0, 0, 3.1]) sphere(d=5.0, $fn=48);
    }
}

// ---------- USB-C cable plug ------------------------------------------
// axis +Z out of the device; part = "shell" | "overmold"
module usbc_plug(part="overmold") {
    if (part == "shell") translate([0, 0, -6.5]) hull() for (o = [-2.9, 2.9]) translate([o, 0, 0]) cylinder(d=2.5, h=7.0, $fn=24);
    if (part == "overmold") translate([0, 0, 0.5]) {
        hull() for (o = [-3.4, 3.4]) translate([o, 0, 0]) {
            cylinder(d=6.2, h=0.01, $fn=32);
            translate([0, 0, 1.0]) cylinder(d=7.0, h=18, $fn=32);
            translate([0, 0, 19.5]) cylinder(d=6.0, h=0.01, $fn=32);
        }
        translate([0, 0, 19.5]) cylinder(d1=5.0, d2=3.6, h=8, $fn=32);
    }
}

// ---------- J1962 (OBD-II) male plug face -----------------------------
// mating shroud along +Z from the panel; part = "body" | "pins"
module j1962_plug(wt, wb, h, out, part="body") {
    module tr(a, b, hh) polygon([[-b/2, -hh/2], [b/2, -hh/2], [a/2, hh/2], [-a/2, hh/2]]);
    pitch = 3.8; row = 4.6;                      // approx contact grid (2 x 8)
    if (part == "body") difference() {
        union() {
            linear_extrude(out - 0.8) tr(wt, wb, h);
            translate([0, 0, out - 0.8]) hull() {
                linear_extrude(eps) tr(wt, wb, h);
                translate([0, 0, 0.8]) linear_extrude(eps) offset(delta=-0.6) tr(wt, wb, h);
            }
            // latch on the wide side
            translate([-4, h/2 - 0.2, 4]) cube([8, 1.6, out - 8]);
            translate([-4, h/2 + 0.6, out - 6]) rotate([0, 90, 0]) linear_extrude(8) polygon([[0, 0], [-3, 0], [0, 1.4]]);
        }
        // contact cavities
        for (r = [0, 1], i = [0 : 7]) translate([(i - 3.5) * pitch, (r - 0.5) * row, out - 14])
            linear_extrude(15) offset(r=0.3) square([2.0, 2.4], center=true);
        // keying slot on the narrow side
        translate([-2, -h/2 - 1, out - 10]) cube([4, 2.2, 11]);
    }
    if (part == "pins") for (r = [0, 1], i = [0 : 7]) translate([(i - 3.5) * pitch, (r - 0.5) * row, out - 12])
        cube([0.8, 1.6, 9], center=true);
}

// ---------- GX12-2 locking power connector (panel socket + cable plug) --
// axis +Z out of the panel; part = "metal" | "rubber"
module gx12_pair(part="metal") {
    if (part == "metal") {
        ring(14.6, 12.2, 0.6);                                   // washer
        translate([0, 0, 0.6]) difference() { hex_ch(14.0, 2.2); translate([0, 0, -1]) cylinder(d=12, h=5); }   // panel nut
        cylinder(d=11.8, h=6.0, $fn=60);                         // socket thread (covered by the plug)
        translate([0, 0, 3.0]) knurled(15.0, 9.0, 40, 0.45);     // plug coupling ring
        translate([0, 0, 12.0]) cylinder(d1=13.0, d2=11.0, h=4.0, $fn=60);
        translate([0, 0, 16.0]) cylinder(d=10.6, h=6.0, $fn=60);  // plug body
    }
    if (part == "rubber") translate([0, 0, 22.0]) difference() {
        cylinder(d1=9.6, d2=4.6, h=9, $fn=48);                   // strain relief boot
        for (k = [1 : 3]) translate([0, 0, k * 2.2]) ring(11, 9.6 - k * 1.2 - 0.6, 0.6);
    }
}
