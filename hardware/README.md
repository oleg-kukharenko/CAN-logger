# Hardware: enclosure model and renders

Parametric 3D model of the dual-bus CAN logger on a Raspberry Pi Zero 2 W: enclosure,
end panels, connectors and the parts inside. Sources are OpenSCAD (2021 or later); renders
are made in Blender 4.0 (Cycles).

![Logger, front](../docs/img/hardware-hero.jpg)

**Enclosure.** The prototype is built into an off-the-shelf aluminium enclosure,
160 × 122 × 72 mm. The model reproduces its geometry (extruded profile with a slide-in
cover and two end panels) so that the panel drilling and the internal layout can be checked;
printing the enclosure was not a goal. The renders show it in grey plastic.

| File | Contents |
| --- | --- |
| `cl_logger.scad` | Enclosure (profile, cover, panels), internal layout and the render assembly; switch `lte` |
| `cl_parts.scad` | Bought parts: Raspberry Pi Zero 2 W, 2-channel CAN HAT, MCP2515 + TJA1050 module, LTE Cat-1 board A7670E (option), DC/DC 9–36 V → 5 V, 4S BMS, 4 × 18650 holder, terminal blocks, M12 connector (panel and cable), SAE J1939 9-pin plug (Deutsch HD16 type), SAE J1962 (OBD-II) plug, 16 mm illuminated push button, SMA cap, countersunk screw, foot |
| `fp_common.scad`, `fp_parts.scad` | Shared enclosure library: helpers, SMA, LTE antenna, LED holder, GX12 |
| `ends.scad` | The J1939 and J1962 plugs on their own |
| `mfg/` | STL of the profile, cover and panels; DXF drilling templates of the front and rear panels (outside view) |
| `renders/src/` | Blender scene, annotation script, STL export script |

Rendered images (reduced for the web) are in [`docs/img/`](../docs/img/); full-size PNG files
are attached to the GitHub release.

## Building

Requirements: OpenSCAD 2021.01 or later; for renders also Blender 4.0 and Python 3 with Pillow
and the DejaVu fonts (`/usr/share/fonts/truetype/dejavu/`).

```sh
cd hardware
# one part as STL: part = base | cover | front | rear
openscad -D 'part="front"' -o front.stl cl_logger.scad

# renders: export every material listed in the dictionary M of cl_scene.py, and the cover,
# for both versions, then render a view
renders/src/export_stl.sh <material> false      # base version -> renders/src/stl_false/
renders/src/export_stl.sh <material> true       # with the LTE option -> renders/src/stl_true/
renders/src/export_stl.sh cover false; renders/src/export_stl.sh cover true
blender -b -P renders/src/cl_scene.py -- renders/hero.png 160 1920 1200 hero
#   views: hero, open, ends (base version), rear (LTE option)
# the annotated overview uses the *_anchors.json files written next to each render
python3 renders/src/cl_annotate.py renders/hero.png renders/rear.png renders/open.png \
    renders/ends.png renders/src/cl_pos.json renders/annotated.png
```

Generated files (`renders/src/stl_*`, `renders/*.png`, `*_anchors.json`) are not kept in git.

## Versions

- **Base:** no modem. The phone connects over Wi-Fi through the Pi's on-board radio; the SMA
  port on the rear panel is closed with a cap and the space for the modem board is empty.
- **LTE option (`lte = true`):** LTE Cat-1 module A7670E on the left wall and an antenna on the
  SMA port. This variant exists only in the model: it is not built and the software does not
  use a modem.

## Layout

![Inside](../docs/img/hardware-open.jpg)

- **Enclosure:** 160 × 122 × 72 mm, 3 mm wall, R6 profile edges, R2.4 panel edges, slide-in top
  cover (seam 4 mm below the top), card rails along the side walls, screw channels for the
  panels (4 × M3 countersunk on each).
- **Front:** status LED in a chrome holder; CAN 1 and CAN 2 on M12 panel receptacles (A-coded,
  PG9) with mating cable plugs. Harnesses are twisted pairs: bus 1 ends in a SAE J1939 9-pin
  plug (trucks, buses: CAN-H pin C, CAN-L pin D), bus 2 in a SAE J1962 OBD-II plug (cars, vans:
  CAN-H pin 6, CAN-L pin 14).
- **Rear:** 16 mm illuminated push button for power, 9–36 V supply input on a locking GX12
  connector, SMA port for the LTE antenna (option).
- **Inside:** Raspberry Pi Zero 2 W with the 2-channel CAN HAT stacked on standoffs (front
  left), two MCP2515 modules next to it, a 4 × 18650 pack (4S, 16.8 V) at the rear on the floor
  with the 4S BMS and the 9–36 V → 5 V DC/DC on top, a lever terminal for power distribution.

![Connectors](../docs/img/hardware-connectors.jpg)

## Panel drilling (outside view, X from the centre, Z from the bottom of the enclosure, mm)

| Panel | Item | X | Z | Hole |
| --- | --- | --- | --- | --- |
| Front | Status LED | −38 | 52 | ⌀6.6 |
| | CAN 1 (M12, PG9) | 18 | 20 | ⌀15.6 |
| | CAN 2 (M12, PG9) | 40 | 20 | ⌀15.6 |
| Rear | SMA, LTE (option) | 30 | 50 | ⌀6.5 with a 5.8 mm flat |
| | Push button 16 mm | −47 | 50 | ⌀16.2 |
| | GX12 | −47 | 26 | ⌀12.2 |
| Both | M3 countersunk screws | ±53 | 8 / 62 | ⌀3.4, countersink ⌀6 |

The same positions are in the DXF templates in `mfg/`.

## Assumptions

| Item | In the model | Note |
| --- | --- | --- |
| LTE module | A7670E Cat-1, HAT-size board | option, not built |
| 2-channel CAN HAT | Zero-size board, 65 × 30 mm | dimensions of a typical board, check against yours |
| MCP2515 modules | MCP2515 + TJA1050 board outline | on the prototype the TJA1050 was replaced with a 3.3 V SN65HVD230; the outline is the same |
| CAN connectors | M12 on the panel; J1939 and J1962 plugs at the harness ends | plug dimensions follow typical drawings, not a specific vendor |

## Termination

On a vehicle the device must have no bus terminators fitted: it joins the vehicle's terminated
backbone as a stub. In the author's bench set-up both terminators sit on bus B (CAN 2) and must be
removed before CAN 2 is connected to a vehicle. Do not connect it to an unterminated bus. See
[../docs/safety.md](../docs/safety.md#termination).
