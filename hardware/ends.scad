include <fp_common.scad>
include <fp_parts.scad>
include <cl_parts.scad>
which = "j1939"; mat = "bplast"; $fn = 48;
if (which == "j1939") j1939_plug(mat); else if (which == "j1962") j1962_cable_plug(mat);
