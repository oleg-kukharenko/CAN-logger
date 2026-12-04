// Enclosure library: shared helpers (include <fp_common.scad>).
eps = 0.01;

// One rounded corner column: vertical radius r, bottom edge fillet rb, top edge fillet rt.
module _corner(r, h, rb0, rt0) {
    rb = min(rb0, r * 0.45); rt = min(rt0, r * 0.45);
    if (rb > 0) translate([0, 0, rb]) rotate_extrude() translate([r - rb, 0]) circle(r=rb);
    else cylinder(r=r, h=eps);
    if (rt > 0) translate([0, 0, h - rt]) rotate_extrude() translate([r - rt, 0]) circle(r=rt);
    else translate([0, 0, h - eps]) cylinder(r=r, h=eps);
}

// Box with rounded vertical corners and filleted bottom/top edges.
module fbox(s, r, rb=0, rt=0) {
    hull() for (x = [r, s[0] - r], y = [r, s[1] - r]) translate([x, y, 0]) _corner(r, s[2], rb, rt);
}

// Rounded slot through a wall, axis along +X, centred on Y/Z.
module rslot(w, h, d) {
    r = min(w, h) / 2;
    rotate([0, 90, 0]) hull() for (o = [-(w/2 - r), (w/2 - r)])
        translate([0, o, 0]) cylinder(r=r, h=d);
}

// The same slot with a 45° chamfer c at the x=0 face (cut it from the outside face).
module rslot_ch(w, h, d, c=0.6) {
    rslot(w, h, d);
    hull() {
        translate([-eps, 0, 0]) rslot(w + 2*c, h + 2*c, eps);
        translate([c, 0, 0]) rslot(w, h, eps);
    }
}

// Round hole along +Z with a chamfer c at z=0 face (for holes cut from a top surface,
// mirror it).
module hole_ch(d, h, c=0.5) {
    cylinder(d=d, h=h);
    translate([0, 0, -eps]) cylinder(d1=d + 2*c, d2=d, h=c + eps);
}

// Screw boss with a fillet cone at its foot and a chamfered pilot.
module boss(d, h, pilot, pilot_depth, foot=1.2) {
    difference() {
        union() {
            cylinder(d=d, h=h);
            cylinder(d1=d + 2*foot, d2=d, h=foot);
        }
        translate([0, 0, h - pilot_depth]) cylinder(d=pilot, h=pilot_depth + 1);
        translate([0, 0, h - 0.5]) cylinder(d1=pilot, d2=pilot + 1.2, h=0.51);
    }
}

// Smooth tube along a polyline of points (for cables in renders).
module tube(pts, d) {
    for (i = [0 : len(pts) - 2]) hull() {
        translate(pts[i]) sphere(d=d, $fn=16);
        translate(pts[i + 1]) sphere(d=d, $fn=16);
    }
}

// Quadratic Bezier sampled into n points.
function bez(p0, p1, p2, n=16) = [for (i = [0 : n]) let(t = i / n)
    (1-t)*(1-t)*p0 + 2*(1-t)*t*p1 + t*t*p2];

// Hexagon nut (across flats af), axis +Z.
module hexnut(af, h, hole) difference() {
    cylinder(d=af / cos(30), h=h, $fn=6);
    translate([0, 0, -1]) cylinder(d=hole, h=h + 2);
}
